#include "pinter_controller.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <limits>
#include <string_view>

#include "cold_crash_weather.h"
#include "console_controller_internal.h"
#include "date_time_math.h"
#include "pinter_store.h"
#include "pinter_sync.h"
#include "softkey_builders.h"
#include "text_case.h"

namespace pinter_controller
{

namespace cci = console_controller::console_controller_internal;

namespace
{

/// @brief Room for a vessel key's stage value, for example
/// "Cond 45d, ready 30 Sep".
constexpr size_t kPinterSlotStageCapacity = 32U;

// The runtime catalogue stores only scheduling data for actual brew packs.
// Shop-only fields and glass/bundle products are deliberately omitted here.
constexpr std::array<PinterBrewTiming, kPinterBrewCatalogueCount> kPinterBrewCatalogue = {{
    {"Adnams Ghost Ship Remixed", 8U, 5U, 6U, 3U, 0U},
    {"After Midnight", 10U, 7U, 7U, 3U, 0U},
    {"Ancestor's", 8U, 5U, 6U, 3U, 0U},
    {"Appalachian Mountain Brewery", 9U, 5U, 7U, 3U, 0U},
    {"Black Magic Hour", 8U, 7U, 7U, 5U, 0U},
    {"BrewDog Elvis Juice Remixed", 9U, 5U, 7U, 3U, 0U},
    {"BrewDog Hazy Jane Remixed", 9U, 5U, 7U, 3U, 0U},
    {"BrewDog Punk IPA Remixed", 9U, 5U, 7U, 3U, 0U},
    {"Brewgooder Hazy IPA Remixed", 7U, 5U, 6U, 3U, 0U},
    {"Dark Matter", 5U, 7U, 4U, 3U, 0U},
    {"Deep Shade", 13U, 9U, 11U, 7U, 0U},
    {"En Casa", 10U, 10U, 7U, 5U, 0U},
    {"En Casa Lime", 10U, 10U, 7U, 5U, 0U},
    {"Fourpure Citrus IPA Remixed", 8U, 6U, 6U, 4U, 0U},
    {"Golden Grove", 5U, 7U, 4U, 3U, 0U},
    {"Great Lakes Burning River Remixed", 9U, 5U, 7U, 3U, 0U},
    {"Guinness 'Dublin Porter, Brewers Edition'", 6U, 4U, 4U, 3U, 0U},
    {"Hopewell", 10U, 10U, 8U, 7U, 0U},
    {"Inner Circle", 7U, 7U, 5U, 3U, 0U},
    {"Iron Maiden's Trooper Remixed", 7U, 5U, 5U, 3U, 0U},
    {"Lagunitas Sumpin' Easy Remixed", 9U, 7U, 8U, 5U, 0U},
    {"Lemon & Lime Hard Seltzer", 7U, 7U, 5U, 5U, 0U},
    {"Pear With Me", 9U, 5U, 7U, 3U, 0U},
    {"Public House", 5U, 7U, 4U, 3U, 0U},
    {"Razz", 7U, 5U, 5U, 3U, 0U},
    {"Shadow & Cream", 5U, 7U, 4U, 3U, 0U},
    {"Snap", 10U, 10U, 8U, 4U, 0U},
    {"Space Hopper", 7U, 7U, 5U, 3U, 0U},
    {"Space Hopper West Coast Edition", 7U, 7U, 5U, 3U, 0U},
    {"Stars & Stripes", 5U, 7U, 4U, 3U, 0U},
    {"Summer Haze", 9U, 5U, 7U, 3U, 0U},
    {"Sunlit", 10U, 15U, 8U, 4U, 0U},
    {"Waltham Forest", 8U, 3U, 6U, 2U, 0U},
    {"Whole Nine Yards", 8U, 3U, 6U, 2U, 0U},
    {"Yeastie Boys Bigmouth Remixed", 7U, 5U, 6U, 3U, 0U},
}};

static_assert(kPinterBrewCatalogue.size() <= 255U,
              "Pinter brew catalogue indices must fit in ConsoleState");

// Set by Pinter mutations, consumed by flush_pending_save(). The actual flash
// write is deferred out of the button-event call chain -- see
// console_controller.h's flush_pending_pinter_save() doc comment for why.
// g_pinter_changed marks a change made on this panel, which takes a new
// shared revision (#235); a list adopted from another panel is only saved.
bool g_pinter_save_pending = false;
bool g_pinter_changed = false;

/// @brief Records a change made on this panel, to be stamped and saved.
void mark_changed()
{
    g_pinter_changed = true;
    g_pinter_save_pending = true;
}

/// @brief Returns a valid catalogue index even if older state contains stale data.
size_t brew_catalogue_index(uint8_t brew_index)
{
    if (brew_index >= kPinterBrewCatalogue.size())
    {
        return kDefaultPinterBrewIndex;
    }

    return brew_index;
}

} // namespace

const PinterBrewTiming& brew_timing(uint8_t brew_index)
{
    return kPinterBrewCatalogue[brew_catalogue_index(brew_index)];
}

size_t brew_catalogue_count()
{
    return kPinterBrewCatalogue.size();
}

uint8_t recommended_total_days(const PinterBrewTiming& brew)
{
    return static_cast<uint8_t>(brew.recommended_brewing_days + brew.recommended_conditioning_days);
}

uint8_t minimum_total_days(const PinterBrewTiming& brew)
{
    return static_cast<uint8_t>(brew.minimum_brewing_days + brew.minimum_conditioning_days);
}

uint8_t list_page_count(size_t item_count)
{
    return ::list_page_count(item_count, kPinterBrewListVisibleCount);
}

void clamp_list_page(uint8_t& page_index, size_t item_count)
{
    const uint8_t page_count = list_page_count(item_count);
    if (page_index >= page_count)
    {
        page_index = static_cast<uint8_t>(page_count - 1U);
    }
}

const char* state_selection_text(PinterState state)
{
    switch (state)
    {
    case PinterState::Idle:
        return "Idle";
    case PinterState::Brewing:
        return "Brew";
    case PinterState::ColdCrash:
        return "Crash";
    case PinterState::Conditioning:
        return "Cond";
    case PinterState::Ready:
        return "Ready";
    case PinterState::Consumed:
        return "Done";
    }

    return "-";
}

const char* stage_text(PinterState state)
{
    switch (state)
    {
    case PinterState::Idle:
        return "Idle";
    case PinterState::Brewing:
        return "Brewing";
    case PinterState::ColdCrash:
        return "Cold crash";
    case PinterState::Conditioning:
        return "Conditioning";
    case PinterState::Ready:
        return "Ready";
    case PinterState::Consumed:
        return "Consumed";
    }

    return "-";
}

uint8_t brew_dock_count(const ConsoleState& console_state)
{
    return pinter_scheduling::brew_dock_count(console_state.pinters);
}

uint8_t fridge_count(const ConsoleState& console_state)
{
    return pinter_scheduling::fridge_count(console_state.pinters);
}

pinter_scheduling::SummaryCounts summary_counts(const ConsoleState& console_state)
{
    return pinter_scheduling::summarize(console_state.pinters);
}

PinterStatus& selected(ConsoleState& console_state)
{
    if (console_state.selected_pinter_index >= console_state.pinters.size())
    {
        console_state.selected_pinter_index = 0U;
    }
    return console_state.pinters[console_state.selected_pinter_index];
}

const PinterStatus& selected_const(const ConsoleState& console_state)
{
    const uint8_t index = console_state.selected_pinter_index < console_state.pinters.size()
                              ? console_state.selected_pinter_index
                              : 0U;
    return console_state.pinters[index];
}

bool has_pending_cold_crash(const ConsoleState& console_state)
{
    return pinter_scheduling::has_pending_cold_crash(selected_const(console_state));
}

uint32_t current_event_day(const ConsoleState& console_state)
{
    if (!console_state.time_status.synced || console_state.time_status.local_epoch_day == 0U)
    {
        return 0U;
    }

    return console_state.time_status.local_epoch_day;
}

/// @details Stage advancement is a manual event the user triggers, not
/// something the firmware does automatically at the target day -- this is
/// advisory anticipation for the user, not a deadline being enforced, so an
/// overdue stage just clamps to "0d" rather than showing a negative count.
void format_countdown_text(const ConsoleState& console_state, const PinterStatus& pinter, char* out,
                           size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }
    out[0] = '\0';

    const uint32_t today = current_event_day(console_state);
    const uint32_t target_day = pinter_scheduling::current_stage_target_day(pinter);
    if (today == 0U || target_day == 0U)
    {
        return;
    }

    const uint32_t days_remaining = (target_day > today) ? (target_day - today) : 0U;
    const date_time_math::DateTimeParts target = date_time_math::civil_from_epoch_day(target_day);
    // Mixed-case month, for example "Jul" (LBL-4).
    char month[4] = "---";
    if (target.month >= 1 && target.month <= 12)
    {
        const char* source =
            date_time_math::kMonthAbbreviations[static_cast<size_t>(target.month - 1)];
        for (size_t i = 0U; i < 3U && source[i] != '\0'; ++i)
        {
            const unsigned char c = static_cast<unsigned char>(source[i]);
            month[i] = static_cast<char>(i == 0U ? std::toupper(c) : std::tolower(c));
        }
    }
    std::snprintf(out, out_size, "%ud, ready %d %s", static_cast<unsigned>(days_remaining),
                  target.day, month);
}

/// @details A vessel in use shows three parts: its name, the recipe, and the
/// stage with its countdown. The recipe has its own value so a long name can
/// wrap over up to three lines inside one bracket pair without pushing the
/// stage and countdown off the key (LBL-1, LBL-6).
const char* build_slot_softkey_label(const ConsoleState& console_state, SoftKeyId key,
                                     const PinterStatus& pinter)
{
    const char* state_text = state_selection_text(pinter.state);
    if (pinter.state == PinterState::Idle || pinter.state == PinterState::Consumed)
    {
        return cci::build_selection_softkey_label(key, pinter.label.data(), state_text);
    }

    char countdown_text[24] = {};
    format_countdown_text(console_state, pinter, countdown_text, sizeof(countdown_text));
    char stage[kPinterSlotStageCapacity] = {};
    const uint32_t today = current_event_day(console_state);
    const uint32_t target_day = pinter_scheduling::current_stage_target_day(pinter);
    const unsigned days_left =
        static_cast<unsigned>(target_day > today ? target_day - today : 0U);
    const float offset = static_cast<float>(console_state.outhouse_offset_celsius);
    // Cold crashing outside, or about to (#232): how the forecast suits it
    // matters more than a ready date days away, so it takes the date's place.
    // A cold crash still to come is rated once the forecast reaches it.
    cold_crash_weather::Rating outhouse = cold_crash_weather::Rating::Unknown;
    if (pinter_scheduling::cold_crashing_outside(pinter))
    {
        outhouse = cold_crash_weather::outlook(console_state.home_assistant_status, today,
                                               today, target_day, offset)
                       .rating;
    }
    cold_crash_weather::Rating coming = cold_crash_weather::Rating::Unknown;
    if (pinter_scheduling::has_pending_cold_crash(pinter) && target_day != 0U)
    {
        coming = cold_crash_weather::outlook(console_state.home_assistant_status, today,
                                             target_day,
                                             target_day + pinter.planned_cold_crash_days, offset)
                     .rating;
    }
    if (today == 0U || target_day == 0U)
    {
        std::snprintf(stage, sizeof(stage), "%s", state_text);
    }
    else if (pinter.state == PinterState::ColdCrash && pinter.cold_crash_in_fridge)
    {
        std::snprintf(stage, sizeof(stage), "%s %ud, Fridge", state_text, days_left);
    }
    else if (outhouse != cold_crash_weather::Rating::Unknown)
    {
        std::snprintf(stage, sizeof(stage), "%s %ud, %s", state_text, days_left,
                      cold_crash_weather::rating_text(outhouse));
    }
    else if (coming != cold_crash_weather::Rating::Unknown)
    {
        std::snprintf(stage, sizeof(stage), "%s %ud, Crash %s", state_text, days_left,
                      cold_crash_weather::rating_text(coming));
    }
    else if (countdown_text[0] == '\0')
    {
        std::snprintf(stage, sizeof(stage), "%s", state_text);
    }
    else
    {
        std::snprintf(stage, sizeof(stage), "%s %s", state_text, countdown_text);
    }

    size_t buffer_capacity = 0U;
    char* buffer = cci::dynamic_softkey_label_buffer(key, buffer_capacity);
    char title_upper[24] = {};
    text_case::copy_uppercase(pinter.label.data(), title_upper, sizeof(title_upper));
    std::snprintf(buffer, buffer_capacity, "%s\n[%s]\n[%s]", title_upper,
                  brew_timing(pinter.brew_index).name, stage);
    return buffer;
}

const char* build_home_softkey_label(SoftKeyId key, const ConsoleState& console_state)
{
    size_t buffer_capacity = 0U;
    char* buffer = cci::dynamic_softkey_label_buffer(key, buffer_capacity);
    // One stage in words (LBL-4), the one most worth acting on: beer that is
    // ready, then conditioning, then cold crashing, then brewing. The Pinter
    // page has the rest.
    const pinter_scheduling::SummaryCounts counts = summary_counts(console_state);
    if (counts.ready > 0U)
    {
        std::snprintf(buffer, buffer_capacity, "PINTER\n[%u ready]",
                      static_cast<unsigned>(counts.ready));
    }
    else if (counts.conditioning > 0U)
    {
        std::snprintf(buffer, buffer_capacity, "PINTER\n[%u conditioning]",
                      static_cast<unsigned>(counts.conditioning));
    }
    else if (counts.cold_crash > 0U)
    {
        std::snprintf(buffer, buffer_capacity, "PINTER\n[%u cold crash]",
                      static_cast<unsigned>(counts.cold_crash));
    }
    else if (counts.brewing > 0U)
    {
        std::snprintf(buffer, buffer_capacity, "PINTER\n[%u brewing]",
                      static_cast<unsigned>(counts.brewing));
    }
    else
    {
        std::snprintf(buffer, buffer_capacity, "PINTER\n[All idle]");
    }
    return buffer;
}

const char* build_catalogue_item_label(SoftKeyId key, uint8_t brew_index)
{
    const PinterBrewTiming& brew = brew_timing(brew_index);
    char timing_text[16] = {};
    std::snprintf(timing_text, sizeof(timing_text), "R%u M%u",
                  static_cast<unsigned>(recommended_total_days(brew)),
                  static_cast<unsigned>(minimum_total_days(brew)));
    return cci::build_selection_softkey_label(key, brew.name, timing_text);
}

const char* build_days_label(SoftKeyId key, const char* title, uint8_t days)
{
    char day_text[8] = {};
    std::snprintf(day_text, sizeof(day_text), "%ud", static_cast<unsigned>(days));
    return cci::build_selection_softkey_label(key, title, day_text);
}

bool can_start(const ConsoleState& console_state)
{
    const PinterStatus& pinter = selected_const(console_state);
    return pinter.state == PinterState::Idle &&
           pinter_scheduling::can_start(brew_dock_count(console_state));
}

bool primary_action_enabled(const ConsoleState& console_state)
{
    return pinter_scheduling::primary_action_enabled(
        selected_const(console_state), brew_dock_count(console_state), fridge_count(console_state));
}

const char* build_primary_action_label(SoftKeyId key, const ConsoleState& console_state)
{
    size_t buffer_capacity = 0U;
    char* buffer = cci::dynamic_softkey_label_buffer(key, buffer_capacity);
    const PinterStatus& pinter = selected_const(console_state);

    switch (pinter.state)
    {
    case PinterState::Idle:
        if (brew_dock_count(console_state) >= kPinterBrewDockCapacity)
        {
            std::snprintf(buffer, buffer_capacity, "START\n[No dock]");
            return buffer;
        }
        std::snprintf(buffer, buffer_capacity, "START");
        return buffer;
    case PinterState::Brewing:
        if (has_pending_cold_crash(console_state))
        {
            std::snprintf(buffer, buffer_capacity, "COLD\nCRASH");
            return buffer;
        }
        if (fridge_count(console_state) >= kPinterFridgeCapacity)
        {
            std::snprintf(buffer, buffer_capacity, "FRIDGE\n[Full]");
            return buffer;
        }
        std::snprintf(buffer, buffer_capacity, "FRIDGE");
        return buffer;
    case PinterState::ColdCrash:
        if (pinter.cold_crash_in_fridge)
        {
            // Already in the fridge (#232): it conditions where it is.
            std::snprintf(buffer, buffer_capacity, "CONDITION");
            return buffer;
        }
        if (fridge_count(console_state) >= kPinterFridgeCapacity)
        {
            std::snprintf(buffer, buffer_capacity, "FRIDGE\n[Full]");
            return buffer;
        }
        std::snprintf(buffer, buffer_capacity, "FRIDGE");
        return buffer;
    case PinterState::Conditioning:
        std::snprintf(buffer, buffer_capacity, "READY");
        return buffer;
    case PinterState::Ready:
        std::snprintf(buffer, buffer_capacity, "DRINK");
        return buffer;
    case PinterState::Consumed:
        std::snprintf(buffer, buffer_capacity, "CLEAN");
        return buffer;
    }

    std::snprintf(buffer, buffer_capacity, "-");
    return buffer;
}

/// @details The R1 softkey label only has room for a two-line hint (e.g.
/// "FRIDGE\n[Full]"), which is easy to press past without registering why
/// nothing happened. This puts the same reason somewhere unmissable: the
/// page footer, which is otherwise unused on the main Pinter page.
void update_block_reason(ConsoleState& console_state)
{
    auto& reason = console_state.pinter_block_reason;
    reason.fill('\0');

    const PinterStatus& pinter = selected_const(console_state);
    const uint8_t dock_count = brew_dock_count(console_state);
    const uint8_t fridge_slots_used = fridge_count(console_state);

    switch (pinter.state)
    {
    case PinterState::Idle:
        if (dock_count >= kPinterBrewDockCapacity)
        {
            std::snprintf(reason.data(), reason.size(), "DOCK FULL (%u/%u) - FREE A SLOT TO START",
                          static_cast<unsigned>(dock_count),
                          static_cast<unsigned>(kPinterBrewDockCapacity));
        }
        break;
    case PinterState::Brewing:
        if (!has_pending_cold_crash(console_state) && fridge_slots_used >= kPinterFridgeCapacity)
        {
            std::snprintf(reason.data(), reason.size(), "FRIDGE FULL (%u/%u) - FREE A SLOT",
                          static_cast<unsigned>(fridge_slots_used),
                          static_cast<unsigned>(kPinterFridgeCapacity));
        }
        break;
    case PinterState::ColdCrash:
        if (!pinter.cold_crash_in_fridge && fridge_slots_used >= kPinterFridgeCapacity)
        {
            std::snprintf(reason.data(), reason.size(), "FRIDGE FULL (%u/%u) - FREE A SLOT",
                          static_cast<unsigned>(fridge_slots_used),
                          static_cast<unsigned>(kPinterFridgeCapacity));
        }
        break;
    case PinterState::Conditioning:
    case PinterState::Ready:
    case PinterState::Consumed:
        break;
    }
}

bool select_slot(ConsoleState& console_state, uint8_t index)
{
    if (index >= console_state.pinters.size())
    {
        return false;
    }

    if (console_state.selected_pinter_index == index)
    {
        return false;
    }

    console_state.selected_pinter_index = index;
    return true;
}

/// @details Picking is on the fly: whatever recipe you have a pack for in hand
/// right now, chosen from the full catalogue, with no pre-planned reservation
/// step in between.
bool prepare_start(ConsoleState& console_state, uint8_t brew_index)
{
    if (!can_start(console_state) || brew_index >= kPinterBrewCatalogue.size())
    {
        return false;
    }

    const PinterBrewTiming& brew = brew_timing(brew_index);
    console_state.pinter_pending_brew_index = brew_index;
    console_state.pinter_pending_brewing_days = brew.recommended_brewing_days;
    console_state.pinter_pending_cold_crash_days = 0U;
    console_state.pinter_pending_conditioning_days = brew.recommended_conditioning_days;
    console_state.active_page = MenuPage::PinterStartTiming;
    return true;
}

bool select_list_item(ConsoleState& console_state, uint8_t visible_index)
{
    if (visible_index >= kPinterBrewListVisibleCount ||
        console_state.active_page != MenuPage::PinterSelectBrew)
    {
        return false;
    }

    const size_t brew_index = (static_cast<size_t>(console_state.pinter_catalogue_page_index) *
                               kPinterBrewListVisibleCount) +
                              visible_index;
    if (brew_index >= kPinterBrewCatalogue.size())
    {
        return false;
    }

    return prepare_start(console_state, static_cast<uint8_t>(brew_index));
}

bool set_pending_timing(ConsoleState& console_state, bool minimum)
{
    const PinterBrewTiming& brew = brew_timing(console_state.pinter_pending_brew_index);
    console_state.pinter_pending_brewing_days =
        minimum ? brew.minimum_brewing_days : brew.recommended_brewing_days;
    console_state.pinter_pending_conditioning_days =
        minimum ? brew.minimum_conditioning_days : brew.recommended_conditioning_days;
    return true;
}

bool adjust_pending_days(uint8_t& value, int direction, uint8_t minimum, uint8_t maximum)
{
    const int next_value = static_cast<int>(value) + direction;
    if (next_value < static_cast<int>(minimum) || next_value > static_cast<int>(maximum))
    {
        return false;
    }

    value = static_cast<uint8_t>(next_value);
    return true;
}

bool confirm_start(ConsoleState& console_state)
{
    if (!can_start(console_state))
    {
        return false;
    }

    PinterStatus& pinter = selected(console_state);
    pinter.state = PinterState::Brewing;
    pinter.brew_index = static_cast<uint8_t>(brew_catalogue_index(console_state.pinter_pending_brew_index));
    pinter.brew_start_day = current_event_day(console_state);
    pinter.cold_crash_start_day = 0U;
    pinter.conditioning_start_day = 0U;
    pinter.ready_day = 0U;
    pinter.planned_brewing_days = console_state.pinter_pending_brewing_days;
    pinter.planned_cold_crash_days = console_state.pinter_pending_cold_crash_days;
    pinter.planned_conditioning_days = console_state.pinter_pending_conditioning_days;
    pinter.cold_crash_used = false;

    console_state.active_page = MenuPage::Pinter;
    mark_changed();
    return true;
}

/// @details Idle is not handled here: R1 navigates straight to the recipe
/// catalogue (MenuPage::PinterSelectBrew) instead of calling this,
/// since starting needs a recipe choice made on the fly first.
bool apply_primary_action(ConsoleState& console_state)
{
    PinterStatus& pinter = selected(console_state);
    if (pinter.state == PinterState::Idle || !primary_action_enabled(console_state))
    {
        return false;
    }

    const bool advanced = pinter_scheduling::advance_non_idle(
        pinter, current_event_day(console_state), fridge_count(console_state));
    if (advanced)
    {
        mark_changed();
    }
    return advanced;
}

bool reset_selected(ConsoleState& console_state)
{
    const bool did_reset = pinter_scheduling::reset(selected(console_state), kDefaultPinterBrewIndex);
    if (did_reset)
    {
        mark_changed();
    }
    return did_reset;
}

bool nudge_selected_day(ConsoleState& console_state, int delta)
{
    const bool nudged = pinter_scheduling::nudge_current_stage_days(selected(console_state), delta);
    if (nudged)
    {
        mark_changed();
    }
    return nudged;
}

bool set_selected_stage(ConsoleState& console_state, PinterState target)
{
    PinterStatus& pinter = selected(console_state);
    const PinterState from = pinter.state;
    if (!pinter_scheduling::set_stage(pinter, target, current_event_day(console_state),
                                      brew_dock_count(console_state), fridge_count(console_state)))
    {
        return false;
    }
    std::printf("Pinter %s: stage set from %s to %s\n", pinter.label.data(), stage_text(from),
                stage_text(target));
    mark_changed();
    return true;
}

bool toggle_selected_crash_place(ConsoleState& console_state)
{
    PinterStatus& pinter = selected(console_state);
    if (!pinter_scheduling::toggle_crash_place(
            pinter, fridge_count(console_state),
            pinter_scheduling::fridge_cold_crash_count(console_state.pinters)))
    {
        return false;
    }
    std::printf("Pinter %s: cold crashing %s\n", pinter.label.data(),
                pinter.cold_crash_in_fridge ? "in the fridge" : "outside");
    mark_changed();
    return true;
}

bool set_outhouse_offset(ConsoleState& console_state, int8_t celsius)
{
    const int8_t clamped =
        std::clamp(celsius, kMinOuthouseOffsetCelsius, kMaxOuthouseOffsetCelsius);
    if (clamped == console_state.outhouse_offset_celsius)
    {
        return false;
    }
    console_state.outhouse_offset_celsius = clamped;
    mark_changed();
    return true;
}

bool flush_pending_save(ConsoleState& console_state, uint32_t now_utc)
{
    if (!g_pinter_save_pending)
    {
        return false;
    }

    g_pinter_save_pending = false;
    if (g_pinter_changed)
    {
        g_pinter_changed = false;
        const uint32_t highest =
            std::max(console_state.pinter_highest_seen_rev, console_state.pinter_stamp.rev);
        console_state.pinter_stamp = pinter_sync::next_stamp(
            highest, now_utc, std::string_view(console_state.wifi_status.host_name.data()));
        console_state.pinter_highest_seen_rev = console_state.pinter_stamp.rev;
    }
    return pinter_store::save(console_state.pinters, console_state.pinter_stamp,
                              console_state.outhouse_offset_celsius);
}

bool apply_shared(ConsoleState& console_state, const pinter_sync::Shared& shared)
{
    console_state.pinter_highest_seen_rev =
        std::max(console_state.pinter_highest_seen_rev, shared.stamp.rev);
    // A change made here and not yet stamped wins: its stamp is taken above
    // every revision seen, this one included.
    if (g_pinter_changed || !pinter_sync::newer(shared.stamp, console_state.pinter_stamp))
    {
        return false;
    }
    console_state.pinter_stamp = shared.stamp;
    const bool same_offset = console_state.outhouse_offset_celsius == shared.outhouse_offset_celsius;
    console_state.outhouse_offset_celsius = shared.outhouse_offset_celsius;
    if (same_offset && pinter_sync::same_records(console_state.pinters, shared.pinters))
    {
        // Same list, newer stamp (a panel that changed and changed back):
        // keep the stamp so this panel agrees, but nothing to redraw.
        g_pinter_save_pending = true;
        return false;
    }
    pinter_sync::adopt_records(console_state.pinters, shared.pinters);
    console_state.pinter_reset_confirming = false;
    g_pinter_save_pending = true;
    return true;
}

void enter_select_brew(ConsoleState& console_state)
{
    clamp_list_page(console_state.pinter_catalogue_page_index, brew_catalogue_count());
}

void build_pinter_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys)
{
    for (size_t i = 0U; i < console_state.pinters.size(); ++i)
    {
        const SoftKeyId slot = softkey::kListSlots[i];
        softkey::set(softkeys, slot,
                     softkey::item(build_slot_softkey_label(console_state, slot,
                                                            console_state.pinters[i]),
                                   SoftKeyRoute::SelectPinterSlot, static_cast<uint8_t>(i),
                                   i == console_state.selected_pinter_index));
    }

    // R1 starts a brew on an idle vessel (opening Select Brew) or applies the
    // selected vessel's next event. When it cannot act, it becomes a status
    // key showing why (SK-5), and the footer repeats the reason.
    const bool selected_idle = selected_const(console_state).state == PinterState::Idle;
    const bool primary_can_act = selected_idle
                                     ? brew_dock_count(console_state) < kPinterBrewDockCapacity
                                     : primary_action_enabled(console_state);
    const char* primary_label = build_primary_action_label(SoftKeyId::Right1, console_state);
    if (!primary_can_act)
    {
        softkey::set(softkeys, SoftKeyId::Right1, softkey::status(primary_label));
    }
    else if (selected_idle)
    {
        softkey::set(softkeys, SoftKeyId::Right1,
                     softkey::navigate(primary_label, MenuPage::PinterSelectBrew));
    }
    else
    {
        softkey::set(softkeys, SoftKeyId::Right1,
                     softkey::action(primary_label, SoftKeyRoute::ApplyPinterPrimaryAction));
    }
    update_block_reason(console_state);

    // Keys that cannot act are left blank rather than shown as bare labels
    // that do nothing (SK-5).
    // STAGE opens the stage choices, which correct a mistaken press and hold
    // RESET (#236).
    if (!selected_idle)
    {
        softkey::set(softkeys, SoftKeyId::Right3,
                     softkey::select(SoftKeyId::Right3, "STAGE",
                                     stage_text(selected_const(console_state).state),
                                     MenuPage::PinterStage));
    }
    const uint8_t stage_days =
        pinter_scheduling::current_stage_planned_days(selected_const(console_state));
    if (stage_days > 1U)
    {
        softkey::set(softkeys, SoftKeyId::Right2,
                     softkey::step("-1 DAY", SoftKeyRoute::DecreaseSelectedPinterDay));
    }
    if (stage_days > 0U && stage_days < std::numeric_limits<uint8_t>::max())
    {
        softkey::set(softkeys, SoftKeyId::Right4,
                     softkey::step("+1 DAY", SoftKeyRoute::IncreaseSelectedPinterDay));
    }
}

void build_stage_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys)
{
    if (console_state.pinter_reset_confirming)
    {
        // Decision state: only decline (L5) and confirm (R5) (NAV-3).
        softkey::set(softkeys, SoftKeyId::Left5,
                     softkey::action("CANCEL", SoftKeyRoute::CancelPinterReset));
        softkey::set(softkeys, SoftKeyId::Right5,
                     softkey::action("RESET", SoftKeyRoute::ConfirmPinterReset));
        return;
    }

    const PinterStatus& pinter = selected_const(console_state);
    if (pinter.state == PinterState::Idle)
    {
        // Reset (or changed on another panel) while open: nothing to change.
        return;
    }

    // The four stages a vessel can be put into, in brewing order, the current
    // one inverse (SK-7). One the fridge or dock cannot take is a status key
    // saying why (SK-5).
    struct StageOption
    {
        SoftKeyId key;
        PinterState state;
        const char* caption;
    };
    constexpr std::array<StageOption, 4> kOptions = {{
        {SoftKeyId::Left1, PinterState::Brewing, "BREWING"},
        {SoftKeyId::Left2, PinterState::ColdCrash, "COLD CRASH"},
        {SoftKeyId::Left3, PinterState::Conditioning, "CONDITIONING"},
        {SoftKeyId::Left4, PinterState::Ready, "READY"},
    }};
    for (const StageOption& option : kOptions)
    {
        const pinter_scheduling::StageBlock block = pinter_scheduling::stage_block(
            pinter, option.state, brew_dock_count(console_state), fridge_count(console_state));
        if (block == pinter_scheduling::StageBlock::FridgeFull ||
            block == pinter_scheduling::StageBlock::DockFull)
        {
            softkey::set(softkeys, option.key,
                         softkey::status(option.key, option.caption,
                                         block == pinter_scheduling::StageBlock::FridgeFull
                                             ? "Fridge full"
                                             : "Docks full"));
            continue;
        }
        softkey::set(softkeys, option.key,
                     softkey::option(option.caption, SoftKeyRoute::SetPinterStage,
                                     static_cast<uint8_t>(option.state),
                                     pinter.state == option.state));
    }

    // Where a cold crash is happening (#232): it starts outside; the fridge
    // has room for one. A move the fridge cannot take is a status key (SK-5).
    const pinter_scheduling::PlaceBlock place = pinter_scheduling::place_block(
        pinter, fridge_count(console_state),
        pinter_scheduling::fridge_cold_crash_count(console_state.pinters));
    if (place == pinter_scheduling::PlaceBlock::FridgeFull)
    {
        softkey::set(softkeys, SoftKeyId::Right1,
                     softkey::status(SoftKeyId::Right1, "CRASH IN", "Fridge full"));
    }
    else if (place == pinter_scheduling::PlaceBlock::None)
    {
        softkey::set(softkeys, SoftKeyId::Right1,
                     softkey::toggle(SoftKeyId::Right1, "CRASH IN",
                                     pinter.cold_crash_in_fridge ? "Fridge" : "Outside",
                                     SoftKeyRoute::TogglePinterCrashPlace,
                                     console_state.selected_pinter_index));
    }
    softkey::set(softkeys, SoftKeyId::Right4,
                 softkey::action("RESET", SoftKeyRoute::RequestPinterReset));
}

void build_select_brew_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys)
{
    // On-the-fly recipe pick: whichever pack is in hand right now, straight
    // from the full catalogue -- no pre-planned reservation step. R4 carries
    // the eighth item; BACK STEP returns to Pinter (NAV-5).
    const size_t base_index =
        static_cast<size_t>(console_state.pinter_catalogue_page_index) * kPinterBrewListVisibleCount;
    for (uint8_t i = 0U; i < kPinterBrewListVisibleCount; ++i)
    {
        const size_t brew_index = base_index + i;
        if (brew_index >= brew_catalogue_count())
        {
            break;
        }
        const SoftKeyId key = softkey::kListSlots[i];
        softkey::set(softkeys, key,
                     softkey::item(build_catalogue_item_label(key, static_cast<uint8_t>(brew_index)),
                                   SoftKeyRoute::SelectPinterListItem, i));
    }
}

void build_start_timing_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys)
{
    // Decision state for a brew start: presets on row 1, one duration per row
    // with -/+ on opposite sides, CANCEL at L5 and START at R5 (NAV-3). A step
    // key is blank when its value is at the limit, so every labelled key acts
    // (SK-5).
    softkey::set(softkeys, SoftKeyId::Left1,
                 softkey::action("MINIMUM", SoftKeyRoute::SelectPinterMinimumTiming));
    softkey::set(softkeys, SoftKeyId::Right1,
                 softkey::action("RECOMMENDED", SoftKeyRoute::SelectPinterRecommendedTiming));

    struct DurationRow
    {
        SoftKeyId minus_key;
        SoftKeyId plus_key;
        const char* minus_caption;
        const char* plus_caption;
        uint8_t days;
        uint8_t min_days;
        uint8_t max_days;
        SoftKeyRoute minus_route;
        SoftKeyRoute plus_route;
    };
    const std::array<DurationRow, 3> rows = {{
        {SoftKeyId::Left2, SoftKeyId::Right2, "CRASH -", "CRASH +",
         console_state.pinter_pending_cold_crash_days, kMinColdCrashDays, kMaxColdCrashDays,
         SoftKeyRoute::DecreasePinterColdCrashDays, SoftKeyRoute::IncreasePinterColdCrashDays},
        {SoftKeyId::Left3, SoftKeyId::Right3, "BREW -", "BREW +",
         console_state.pinter_pending_brewing_days, kMinBrewDays, kMaxBrewDays,
         SoftKeyRoute::DecreasePinterBrewDays, SoftKeyRoute::IncreasePinterBrewDays},
        {SoftKeyId::Left4, SoftKeyId::Right4, "COND -", "COND +",
         console_state.pinter_pending_conditioning_days, kMinConditioningDays,
         kMaxConditioningDays, SoftKeyRoute::DecreasePinterConditioningDays,
         SoftKeyRoute::IncreasePinterConditioningDays},
    }};
    for (const DurationRow& row : rows)
    {
        if (row.days > row.min_days)
        {
            softkey::set(softkeys, row.minus_key,
                         softkey::step(build_days_label(row.minus_key, row.minus_caption, row.days),
                                       row.minus_route));
        }
        if (row.days < row.max_days)
        {
            softkey::set(softkeys, row.plus_key,
                         softkey::step(build_days_label(row.plus_key, row.plus_caption, row.days),
                                       row.plus_route));
        }
    }

    softkey::set(softkeys, SoftKeyId::Left5, softkey::action("CANCEL", MenuPage::PinterSelectBrew));
    if (can_start(console_state))
    {
        softkey::set(softkeys, SoftKeyId::Right5,
                     softkey::action(SoftKeyId::Right5, "START",
                                     selected_const(console_state).label.data(),
                                     SoftKeyRoute::ConfirmPinterStart));
    }
}

} // namespace pinter_controller

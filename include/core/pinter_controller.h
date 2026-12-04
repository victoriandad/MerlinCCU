#pragma once

#include <cstdint>

#include "console_controller.h"
#include "console_model.h"
#include "input.h"
#include "pinter_scheduling.h"
#include "pinter_sync.h"

/// @brief Pinter (home-brewing vessel) workflow rules, split out of
/// console_controller.cpp -- issue #44.
/// @details Every function here takes the console's ConsoleState explicitly
/// rather than reaching for a hidden global, matching the pattern already
/// used across the display split (issue #45): callers in console_controller.cpp
/// own the state and pass it in.
namespace pinter_controller
{

using console_controller::PinterBrewTiming;

/// @brief Brew Timing duration limits, in days, for a brew started from the panel.
inline constexpr uint8_t kMinBrewDays = 1U;
inline constexpr uint8_t kMaxBrewDays = 30U;
inline constexpr uint8_t kMinConditioningDays = 1U;
inline constexpr uint8_t kMaxConditioningDays = 45U;
inline constexpr uint8_t kMinColdCrashDays = 0U;
inline constexpr uint8_t kMaxColdCrashDays = 3U;

/// @brief Returns the static scheduling metadata for one Pinter brew pack.
const PinterBrewTiming& brew_timing(uint8_t brew_index);

/// @brief Returns the number of brew packs in the runtime catalogue.
size_t brew_catalogue_count();

/// @brief Returns the recommended start-to-ready duration for one brew pack.
uint8_t recommended_total_days(const PinterBrewTiming& brew);

/// @brief Returns the shortest supported start-to-ready duration for one brew pack.
uint8_t minimum_total_days(const PinterBrewTiming& brew);

/// @brief Returns the number of pages needed to show a Pinter list of
/// `item_count` entries, via the shared list_page_count() rule.
uint8_t list_page_count(size_t item_count);

/// @brief Clamps a Pinter list page index after the catalogue page size changes.
void clamp_list_page(uint8_t& page_index, size_t item_count);

/// @brief Returns a concise state label for Pinter softkeys.
const char* state_selection_text(PinterState state);

/// @brief Returns a stage's name in full, mixed case, as a bracketed value
/// (`Cold crash`), for the STAGE key and the log.
const char* stage_text(PinterState state);

/// @brief Counts Pinters currently occupying a brew dock.
uint8_t brew_dock_count(const ConsoleState& console_state);

/// @brief Counts Pinters currently occupying fridge space.
uint8_t fridge_count(const ConsoleState& console_state);

/// @brief Counts the user-facing Pinter workflow buckets used on Home.
pinter_scheduling::SummaryCounts summary_counts(const ConsoleState& console_state);

/// @brief Returns the currently selected Pinter record.
PinterStatus& selected(ConsoleState& console_state);

/// @brief Returns the currently selected Pinter record.
const PinterStatus& selected_const(const ConsoleState& console_state);

/// @brief Returns whether the selected Pinter still has a planned cold crash transition.
bool has_pending_cold_crash(const ConsoleState& console_state);

/// @brief Returns today's local epoch day for Pinter event stamping.
uint32_t current_event_day(const ConsoleState& console_state);

/// @brief Formats one Pinter selector softkey using the current lifecycle state.
const char* build_slot_softkey_label(const ConsoleState& console_state, SoftKeyId key,
                                     const PinterStatus& pinter);

/// @brief Formats the Home-page Pinter summary as brewing/conditioning/ready.
const char* build_home_softkey_label(SoftKeyId key, const ConsoleState& console_state);

/// @brief Formats one catalogue brew item with recommended and minimum totals.
const char* build_catalogue_item_label(SoftKeyId key, uint8_t brew_index);

/// @brief Formats one timing-adjustment label in the pending Pinter start flow.
const char* build_days_label(SoftKeyId key, const char* title, uint8_t days);

/// @brief Returns true when the selected Pinter can be started now.
bool can_start(const ConsoleState& console_state);

/// @brief Returns whether the context-sensitive Pinter action can be applied.
bool primary_action_enabled(const ConsoleState& console_state);

/// @brief Formats the context-sensitive Pinter event action and any block reason.
const char* build_primary_action_label(SoftKeyId key, const ConsoleState& console_state);

/// @brief Updates the on-screen reason the Pinter primary action is blocked, if any.
void update_block_reason(ConsoleState& console_state);

/// @brief Selects one physical Pinter vessel for subsequent event actions.
bool select_slot(ConsoleState& console_state, uint8_t index);

/// @brief Loads default recommended timing values for starting the selected Pinter.
bool prepare_start(ConsoleState& console_state, uint8_t brew_index);

/// @brief Handles picking one recipe from the catalogue to start the selected Pinter.
bool select_list_item(ConsoleState& console_state, uint8_t visible_index);

/// @brief Sets pending start timings from one of the catalogue-provided presets.
bool set_pending_timing(ConsoleState& console_state, bool minimum);

/// @brief Adjusts one pending Pinter duration while keeping it in a sensible range.
bool adjust_pending_days(uint8_t& value, int direction, uint8_t minimum, uint8_t maximum);

/// @brief Commits the pending start flow to the selected idle Pinter.
bool confirm_start(ConsoleState& console_state);

/// @brief Applies the normal next real-world event for the selected Pinter.
bool apply_primary_action(ConsoleState& console_state);

/// @brief Clears the selected Pinter back to idle after a mistaken manual event.
bool reset_selected(ConsoleState& console_state);

/// @brief Puts the selected Pinter straight into `target` (#236); see
/// pinter_scheduling::set_stage(). Saved and shared like any other change.
bool set_selected_stage(ConsoleState& console_state, PinterState target);

/// @brief Nudges the selected Pinter's current stage target date by one day.
bool nudge_selected_day(ConsoleState& console_state, int delta);

/// @brief Writes any pending Pinter state to flash, if a save is due.
/// @details Callers must invoke this from a point that is not nested inside
/// network request handling: the underlying flash write disables all
/// interrupts for its duration. See console_controller.h's
/// flush_pending_pinter_save() for the full rationale. A change made on this
/// panel is first given the next shared revision (#235), stamped `now_utc`
/// (0 without a synced clock) and this panel's name.
bool flush_pending_save(ConsoleState& console_state, uint32_t now_utc = 0U);

/// @brief Adopts the household's Pinter list from another panel if it is
/// newer than this panel's (#235).
/// @details Keeps this panel's labels and saves the list on the next flush.
/// A change made here and not yet flushed wins over it. Returns true when
/// the records changed, so the page needs redrawing.
bool apply_shared(ConsoleState& console_state, const pinter_sync::Shared& shared);

/// @brief Moves the selected Pinter's cold crash between outside and the
/// fridge (#232), shared and saved like any Pinter change. Returns false when
/// it is not cold crashing or the fridge cannot take it.
bool toggle_selected_crash_place(ConsoleState& console_state);

/// @brief Sets the household's outhouse offset (#232), clamped to its range;
/// shared and saved with the Pinters. Returns false when unchanged.
bool set_outhouse_offset(ConsoleState& console_state, int8_t celsius);

/// @name Page hooks and softkey maps (page_table.h)
/// @{
/// @brief Select Brew opens on a catalogue page that still exists.
void enter_select_brew(ConsoleState& console_state);
void build_pinter_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_select_brew_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_start_timing_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
/// @brief Pinter Stage: the four stages as option keys, RESET at R4.
void build_stage_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
/// @}

} // namespace pinter_controller

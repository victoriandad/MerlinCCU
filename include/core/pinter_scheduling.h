#pragma once

#include <array>
#include <cstdint>

#include "console_model.h"

/// @brief Pure Pinter brew-scheduling rules shared between the firmware and
/// host tests (issue #48). Covers dock/fridge capacity accounting and the
/// per-vessel stage-transition rules that gate the CCU's context-sensitive
/// "primary action" softkey. Recipe selection is deliberately on-the-fly (pick
/// a recipe at the moment you start a vessel, from the full catalogue) rather
/// than a pre-planned queue -- there is no brew-pack inventory/reservation
/// concept here, by explicit choice: starting a vessel just asks which recipe
/// you have in hand right now.
namespace pinter_scheduling
{

/// @brief Counts vessels currently occupying a brew dock slot (Brewing only).
uint8_t brew_dock_count(const std::array<PinterStatus, kPinterCount>& pinters);

/// @brief Returns whether a state occupies one of the shared fridge slots.
bool uses_fridge(PinterState state);

/// @brief Returns whether a vessel takes a fridge slot: Conditioning,
/// Ready, or cold crashing in the fridge (#232).
bool occupies_fridge(const PinterStatus& pinter);

/// @brief Counts vessels currently occupying fridge space.
uint8_t fridge_count(const std::array<PinterStatus, kPinterCount>& pinters);

/// @brief Counts vessels cold crashing in the fridge (#232).
uint8_t fridge_cold_crash_count(const std::array<PinterStatus, kPinterCount>& pinters);

/// @brief Whether a vessel is cold crashing outside the fridge, so the
/// forecast matters to it (#232).
bool cold_crashing_outside(const PinterStatus& pinter);

/// @brief Returns whether this vessel still has a planned cold-crash step pending.
bool has_pending_cold_crash(const PinterStatus& pinter);

/// @brief Returns true when a vessel can start brewing now.
/// @details A vessel frees its dock slot the moment it leaves Brewing. Cold
/// crash starts outside the fridge; one may be moved into it (#232).
bool can_start(uint8_t dock_count);

/// @brief Returns true when a vessel can move into fridge space now.
bool can_enter_fridge(const PinterStatus& pinter, uint8_t fridge_count);

/// @brief Returns whether the context-sensitive primary action is currently allowed.
/// @details This is the single source of truth for why the CCU's one Pinter
/// action button is enabled or blocked; the UI is responsible for explaining
/// *why* when this returns false rather than silently doing nothing.
bool primary_action_enabled(const PinterStatus& pinter, uint8_t dock_count, uint8_t fridge_count);

/// @brief Summarised Pinter workflow bucket counts used on the Home page.
struct SummaryCounts
{
    uint8_t brewing;
    uint8_t cold_crash;
    uint8_t conditioning;
    uint8_t ready;
};

/// @brief Counts the user-facing Pinter workflow buckets used on Home.
/// @details Cold crash has its own count: a vessel cold crashing is out of
/// the dock, often outside, and needs moving on soon.
SummaryCounts summarize(const std::array<PinterStatus, kPinterCount>& pinters);

/// @brief Advances one non-Idle vessel to its next real-world stage in place.
/// @details Does not handle the Idle -> Brewing transition (see the header
/// note above). Returns false without modifying `pinter` if the vessel is
/// Idle or the action is currently blocked by dock/fridge capacity -- callers
/// should check `primary_action_enabled` first if they need to distinguish
/// "blocked" from "nothing to do" for user-facing messaging.
bool advance_non_idle(PinterStatus& pinter, uint32_t today_epoch_day, uint8_t fridge_count);

/// @brief Clears a vessel back to Idle after a mistaken manual event.
/// @details `default_brew_index` seeds the vessel's next brew selection so it
/// doesn't default back to catalogue entry zero. Returns false (no-op) if the
/// vessel is already Idle with no cold-crash history to clear.
bool reset(PinterStatus& pinter, uint8_t default_brew_index);

/// @brief Returns the epoch day the vessel's current timed stage is aiming to
/// finish (Brewing, ColdCrash, or Conditioning), or 0 when the state has no
/// such target (Idle, Ready, Consumed).
/// @details Stage advancement is a manual event, not automatic on this day --
/// this is advisory information for the UI, not a scheduling deadline the
/// firmware enforces.
uint32_t current_stage_target_day(const PinterStatus& pinter);

/// @brief Returns the current timed stage's planned duration in days (Brewing,
/// ColdCrash, or Conditioning), or 0 when the state has no timed stage.
uint8_t current_stage_planned_days(const PinterStatus& pinter);

/// @brief Nudges the current timed stage's planned duration by `delta` days,
/// pushing its target/ready date later or earlier without altering when the
/// stage actually began.
/// @details A no-op (returns false, `pinter` unchanged) when the state has no
/// timed stage (Idle, Ready, Consumed), or when applying `delta` would take
/// the planned duration below 1 day or above the `uint8_t` storage range.
bool nudge_current_stage_days(PinterStatus& pinter, int delta);

/// @brief Why a vessel cannot be put straight into a stage (#236).
enum class StageBlock : uint8_t
{
    None = 0,
    /// The vessel is Idle, already at that stage, or the stage is not one a
    /// vessel can be put into (Idle and Consumed are not).
    NotAllowed,
    /// Conditioning or Ready, and the fridge is full.
    FridgeFull,
    /// Brewing, and every brew dock is taken.
    DockFull,
};

/// @brief Whether set_stage() would put `pinter` into `target`.
/// @details `dock_count` and `fridge_count` include `pinter` itself, so a
/// vessel already in the fridge can move between Conditioning and Ready.
StageBlock stage_block(const PinterStatus& pinter, PinterState target, uint8_t dock_count,
                       uint8_t fridge_count);

/// @brief Puts a vessel straight into Brewing, ColdCrash, Conditioning or
/// Ready, backwards or forwards, to correct a mistaken press (#236).
/// @details Later stages' dates are cleared. The chosen stage keeps a start
/// date already recorded (going back) or takes `today_epoch_day` (skipping
/// ahead); earlier stages keep theirs. ColdCrash marks the cold crash used,
/// with at least one planned day; Brewing marks it unused, so the next
/// advance offers it again. Returns false, changing nothing, when
/// stage_block() is not None.
bool set_stage(PinterStatus& pinter, PinterState target, uint32_t today_epoch_day,
               uint8_t dock_count, uint8_t fridge_count);

/// @brief Why a cold crash cannot move between outside and the fridge (#232).
enum class PlaceBlock : uint8_t
{
    None = 0,
    /// The vessel is not cold crashing.
    NotCrashing,
    /// Outside, and the fridge has no slot, or already holds the one cold
    /// crash it has room for (kPinterFridgeColdCrashCapacity).
    FridgeFull,
};

/// @brief Whether toggle_crash_place() would move `pinter`.
/// @details The counts include `pinter` itself.
PlaceBlock place_block(const PinterStatus& pinter, uint8_t fridge_count,
                       uint8_t fridge_cold_crash_count);

/// @brief Moves a cold crash from outside into the fridge, or back out.
/// Returns false, changing nothing, when place_block() is not None.
bool toggle_crash_place(PinterStatus& pinter, uint8_t fridge_count,
                        uint8_t fridge_cold_crash_count);

} // namespace pinter_scheduling

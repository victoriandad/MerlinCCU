#include "pinter_scheduling.h"

#include "test_framework.h"

namespace
{

PinterStatus make_pinter(PinterState state, uint8_t planned_cold_crash_days = 0U,
                         bool cold_crash_used = false)
{
    PinterStatus pinter = {};
    pinter.state = state;
    pinter.planned_cold_crash_days = planned_cold_crash_days;
    pinter.cold_crash_used = cold_crash_used;
    return pinter;
}

std::array<PinterStatus, kPinterCount> make_fleet(PinterState a, PinterState b, PinterState c,
                                                  PinterState d)
{
    return {make_pinter(a), make_pinter(b), make_pinter(c), make_pinter(d)};
}

} // namespace

HOST_TEST(brew_dock_count_only_counts_brewing)
{
    const auto fleet = make_fleet(PinterState::Brewing, PinterState::ColdCrash,
                                  PinterState::Conditioning, PinterState::Idle);
    EXPECT_EQ(pinter_scheduling::brew_dock_count(fleet), 1U);
}

HOST_TEST(fridge_count_only_counts_conditioning_and_ready)
{
    const auto fleet = make_fleet(PinterState::Conditioning, PinterState::Ready,
                                  PinterState::ColdCrash, PinterState::Brewing);
    EXPECT_EQ(pinter_scheduling::fridge_count(fleet), 2U);
    EXPECT_TRUE(pinter_scheduling::uses_fridge(PinterState::Conditioning));
    EXPECT_TRUE(pinter_scheduling::uses_fridge(PinterState::Ready));
    EXPECT_FALSE(pinter_scheduling::uses_fridge(PinterState::ColdCrash));
    EXPECT_FALSE(pinter_scheduling::uses_fridge(PinterState::Brewing));
}

HOST_TEST(has_pending_cold_crash_requires_brewing_days_and_not_yet_used)
{
    EXPECT_TRUE(
        pinter_scheduling::has_pending_cold_crash(make_pinter(PinterState::Brewing, 3U, false)));
    EXPECT_FALSE(
        pinter_scheduling::has_pending_cold_crash(make_pinter(PinterState::Brewing, 0U, false)));
    EXPECT_FALSE(
        pinter_scheduling::has_pending_cold_crash(make_pinter(PinterState::Brewing, 3U, true)));
    EXPECT_FALSE(
        pinter_scheduling::has_pending_cold_crash(make_pinter(PinterState::ColdCrash, 3U, false)));
}

HOST_TEST(can_start_requires_dock_space)
{
    EXPECT_TRUE(pinter_scheduling::can_start(0U));
    EXPECT_TRUE(pinter_scheduling::can_start(kPinterBrewDockCapacity - 1U));
    EXPECT_FALSE(pinter_scheduling::can_start(kPinterBrewDockCapacity)); // dock full
}

HOST_TEST(can_enter_fridge_pending_cold_crash_bypasses_fridge_capacity)
{
    // A vessel with a pending cold crash goes to ColdCrash next, which does not
    // use fridge space -- so it must be allowed regardless of fridge occupancy.
    const PinterStatus pinter = make_pinter(PinterState::Brewing, 3U, false);
    EXPECT_TRUE(pinter_scheduling::can_enter_fridge(pinter, kPinterFridgeCapacity));
}

HOST_TEST(can_enter_fridge_is_gated_by_capacity_once_no_cold_crash_pending)
{
    const PinterStatus brewing_done_crashing = make_pinter(PinterState::Brewing, 0U, false);
    EXPECT_TRUE(pinter_scheduling::can_enter_fridge(brewing_done_crashing, 0U));
    EXPECT_FALSE(
        pinter_scheduling::can_enter_fridge(brewing_done_crashing, kPinterFridgeCapacity));

    const PinterStatus cold_crashing = make_pinter(PinterState::ColdCrash, 3U, true);
    EXPECT_TRUE(pinter_scheduling::can_enter_fridge(cold_crashing, kPinterFridgeCapacity - 1U));
    EXPECT_FALSE(pinter_scheduling::can_enter_fridge(cold_crashing, kPinterFridgeCapacity));
}

HOST_TEST(can_enter_fridge_is_false_for_states_that_never_move_to_the_fridge)
{
    EXPECT_FALSE(pinter_scheduling::can_enter_fridge(make_pinter(PinterState::Idle), 0U));
    EXPECT_FALSE(pinter_scheduling::can_enter_fridge(make_pinter(PinterState::Conditioning), 0U));
    EXPECT_FALSE(pinter_scheduling::can_enter_fridge(make_pinter(PinterState::Ready), 0U));
    EXPECT_FALSE(pinter_scheduling::can_enter_fridge(make_pinter(PinterState::Consumed), 0U));
}

HOST_TEST(primary_action_enabled_blocks_start_with_no_dock_space)
{
    const PinterStatus idle = make_pinter(PinterState::Idle);
    EXPECT_FALSE(pinter_scheduling::primary_action_enabled(idle, kPinterBrewDockCapacity, 0U));
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(idle, 0U, 0U));
}

HOST_TEST(primary_action_enabled_blocks_fridge_entry_when_full_but_not_cold_crash_entry)
{
    const PinterStatus pending_crash = make_pinter(PinterState::Brewing, 3U, false);
    EXPECT_TRUE(
        pinter_scheduling::primary_action_enabled(pending_crash, 0U, kPinterFridgeCapacity));

    const PinterStatus done_crashing = make_pinter(PinterState::Brewing, 0U, false);
    EXPECT_FALSE(
        pinter_scheduling::primary_action_enabled(done_crashing, 0U, kPinterFridgeCapacity));
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(done_crashing, 0U, 0U));
}

HOST_TEST(primary_action_enabled_is_always_true_past_the_fridge_stage)
{
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(make_pinter(PinterState::Conditioning),
                                                          0U, kPinterFridgeCapacity));
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(make_pinter(PinterState::Ready), 0U,
                                                          kPinterFridgeCapacity));
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(make_pinter(PinterState::Consumed), 0U,
                                                          kPinterFridgeCapacity));
}

HOST_TEST(summarize_counts_cold_crash_apart_and_excludes_idle_and_consumed)
{
    const auto fleet = make_fleet(PinterState::Brewing, PinterState::ColdCrash,
                                  PinterState::Conditioning, PinterState::Ready);
    const pinter_scheduling::SummaryCounts counts = pinter_scheduling::summarize(fleet);
    EXPECT_EQ(counts.brewing, 1U);
    EXPECT_EQ(counts.cold_crash, 1U);
    EXPECT_EQ(counts.conditioning, 1U);
    EXPECT_EQ(counts.ready, 1U);
}

HOST_TEST(advance_non_idle_does_nothing_for_an_idle_vessel)
{
    PinterStatus pinter = make_pinter(PinterState::Idle);
    EXPECT_FALSE(pinter_scheduling::advance_non_idle(pinter, 100U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Idle);
}

HOST_TEST(advance_non_idle_brewing_with_pending_cold_crash_moves_to_cold_crash)
{
    PinterStatus pinter = make_pinter(PinterState::Brewing, 3U, false);
    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 100U, kPinterFridgeCapacity));
    EXPECT_TRUE(pinter.state == PinterState::ColdCrash);
    EXPECT_EQ(pinter.cold_crash_start_day, 100U);
    EXPECT_TRUE(pinter.cold_crash_used);
}

HOST_TEST(advance_non_idle_brewing_without_cold_crash_moves_to_conditioning_when_fridge_has_room)
{
    PinterStatus pinter = make_pinter(PinterState::Brewing, 0U, false);
    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 101U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Conditioning);
    EXPECT_EQ(pinter.conditioning_start_day, 101U);
}

HOST_TEST(advance_non_idle_is_blocked_when_the_fridge_is_full)
{
    PinterStatus pinter = make_pinter(PinterState::Brewing, 0U, false);
    EXPECT_FALSE(
        pinter_scheduling::advance_non_idle(pinter, 101U, kPinterFridgeCapacity));
    EXPECT_TRUE(pinter.state == PinterState::Brewing); // unchanged, not silently corrupted

    PinterStatus crashing = make_pinter(PinterState::ColdCrash, 3U, true);
    EXPECT_FALSE(
        pinter_scheduling::advance_non_idle(crashing, 101U, kPinterFridgeCapacity));
    EXPECT_TRUE(crashing.state == PinterState::ColdCrash);
}

HOST_TEST(advance_non_idle_walks_conditioning_through_ready_to_consumed_to_idle)
{
    PinterStatus pinter = make_pinter(PinterState::Conditioning);
    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 200U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Ready);
    EXPECT_EQ(pinter.ready_day, 200U);

    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 201U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Consumed);

    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 202U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Idle);
    EXPECT_EQ(pinter.brew_start_day, 0U);
    EXPECT_EQ(pinter.planned_cold_crash_days, 0U);
    EXPECT_FALSE(pinter.cold_crash_used);
}

HOST_TEST(reset_is_a_no_op_for_an_already_idle_vessel_with_no_history)
{
    PinterStatus pinter = make_pinter(PinterState::Idle, 0U, false);
    EXPECT_FALSE(pinter_scheduling::reset(pinter, 7U));
}

HOST_TEST(reset_clears_an_idle_vessel_that_still_has_cold_crash_history)
{
    PinterStatus pinter = make_pinter(PinterState::Idle, 3U, true);
    EXPECT_TRUE(pinter_scheduling::reset(pinter, 7U));
    EXPECT_FALSE(pinter.cold_crash_used);
}

HOST_TEST(current_stage_target_day_is_zero_for_states_with_no_timed_target)
{
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(make_pinter(PinterState::Idle)), 0U);
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(make_pinter(PinterState::Ready)), 0U);
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(make_pinter(PinterState::Consumed)), 0U);
}

HOST_TEST(current_stage_target_day_sums_stage_start_and_planned_days)
{
    PinterStatus brewing = make_pinter(PinterState::Brewing);
    brewing.brew_start_day = 100U;
    brewing.planned_brewing_days = 7U;
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(brewing), 107U);

    PinterStatus crashing = make_pinter(PinterState::ColdCrash, 3U, true);
    crashing.cold_crash_start_day = 200U;
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(crashing), 203U);

    PinterStatus conditioning = make_pinter(PinterState::Conditioning);
    conditioning.conditioning_start_day = 300U;
    conditioning.planned_conditioning_days = 14U;
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(conditioning), 314U);
}

HOST_TEST(reset_clears_an_in_progress_vessel_back_to_idle_with_the_given_default_brew)
{
    PinterStatus pinter = make_pinter(PinterState::Conditioning, 3U, true);
    pinter.brew_start_day = 50U;
    pinter.conditioning_start_day = 55U;
    pinter.planned_brewing_days = 14U;

    EXPECT_TRUE(pinter_scheduling::reset(pinter, 9U));

    EXPECT_TRUE(pinter.state == PinterState::Idle);
    EXPECT_EQ(pinter.brew_index, 9U);
    EXPECT_EQ(pinter.brew_start_day, 0U);
    EXPECT_EQ(pinter.conditioning_start_day, 0U);
    EXPECT_EQ(pinter.planned_brewing_days, 0U);
    EXPECT_FALSE(pinter.cold_crash_used);
}

HOST_TEST(current_stage_planned_days_is_zero_for_states_with_no_timed_stage)
{
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(make_pinter(PinterState::Idle)), 0U);
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(make_pinter(PinterState::Ready)), 0U);
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(make_pinter(PinterState::Consumed)),
             0U);
}

HOST_TEST(current_stage_planned_days_reads_the_field_matching_the_active_stage)
{
    PinterStatus brewing = make_pinter(PinterState::Brewing);
    brewing.planned_brewing_days = 7U;
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(brewing), 7U);

    PinterStatus crashing = make_pinter(PinterState::ColdCrash, 3U, true);
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(crashing), 3U);

    PinterStatus conditioning = make_pinter(PinterState::Conditioning);
    conditioning.planned_conditioning_days = 14U;
    EXPECT_EQ(pinter_scheduling::current_stage_planned_days(conditioning), 14U);
}

HOST_TEST(nudge_current_stage_days_is_a_no_op_for_states_with_no_timed_stage)
{
    PinterStatus idle = make_pinter(PinterState::Idle);
    EXPECT_FALSE(pinter_scheduling::nudge_current_stage_days(idle, 1));

    PinterStatus ready = make_pinter(PinterState::Ready);
    EXPECT_FALSE(pinter_scheduling::nudge_current_stage_days(ready, 1));

    PinterStatus consumed = make_pinter(PinterState::Consumed);
    EXPECT_FALSE(pinter_scheduling::nudge_current_stage_days(consumed, -1));
}

HOST_TEST(nudge_current_stage_days_adjusts_the_field_matching_the_active_stage)
{
    PinterStatus brewing = make_pinter(PinterState::Brewing);
    brewing.brew_start_day = 100U;
    brewing.planned_brewing_days = 7U;
    EXPECT_TRUE(pinter_scheduling::nudge_current_stage_days(brewing, 1));
    EXPECT_EQ(brewing.planned_brewing_days, 8U);
    EXPECT_EQ(pinter_scheduling::current_stage_target_day(brewing), 108U);

    PinterStatus crashing = make_pinter(PinterState::ColdCrash, 3U, true);
    EXPECT_TRUE(pinter_scheduling::nudge_current_stage_days(crashing, -1));
    EXPECT_EQ(crashing.planned_cold_crash_days, 2U);

    PinterStatus conditioning = make_pinter(PinterState::Conditioning);
    conditioning.planned_conditioning_days = 14U;
    EXPECT_TRUE(pinter_scheduling::nudge_current_stage_days(conditioning, -1));
    EXPECT_EQ(conditioning.planned_conditioning_days, 13U);
}

HOST_TEST(nudge_current_stage_days_will_not_take_the_planned_duration_below_one)
{
    PinterStatus brewing = make_pinter(PinterState::Brewing);
    brewing.planned_brewing_days = 1U;
    EXPECT_FALSE(pinter_scheduling::nudge_current_stage_days(brewing, -1));
    EXPECT_EQ(brewing.planned_brewing_days, 1U);
}

HOST_TEST(nudge_current_stage_days_will_not_overflow_the_uint8_storage_range)
{
    PinterStatus brewing = make_pinter(PinterState::Brewing);
    brewing.planned_brewing_days = 255U;
    EXPECT_FALSE(pinter_scheduling::nudge_current_stage_days(brewing, 1));
    EXPECT_EQ(brewing.planned_brewing_days, 255U);
}

namespace
{

/// @brief A vessel pressed on from cold crash into conditioning (#236).
PinterStatus conditioning_after_cold_crash()
{
    PinterStatus pinter = {};
    pinter.state = PinterState::Conditioning;
    pinter.brew_start_day = 100U;
    pinter.cold_crash_start_day = 108U;
    pinter.conditioning_start_day = 109U;
    pinter.planned_brewing_days = 8U;
    pinter.planned_cold_crash_days = 1U;
    pinter.planned_conditioning_days = 5U;
    pinter.cold_crash_used = true;
    return pinter;
}

} // namespace

HOST_TEST(set_stage_back_one_keeps_the_stage_date_and_clears_later_ones)
{
    PinterStatus pinter = conditioning_after_cold_crash();
    EXPECT_TRUE(pinter_scheduling::set_stage(pinter, PinterState::ColdCrash, 110U, 0U, 1U));
    EXPECT_TRUE(pinter.state == PinterState::ColdCrash);
    EXPECT_EQ(pinter.cold_crash_start_day, 108U);
    EXPECT_EQ(pinter.conditioning_start_day, 0U);
    EXPECT_TRUE(pinter.cold_crash_used);
    EXPECT_EQ(pinter.brew_start_day, 100U);
}

HOST_TEST(set_stage_back_to_brewing_offers_the_cold_crash_again)
{
    PinterStatus pinter = conditioning_after_cold_crash();
    EXPECT_TRUE(pinter_scheduling::set_stage(pinter, PinterState::Brewing, 110U, 0U, 1U));
    EXPECT_TRUE(pinter.state == PinterState::Brewing);
    EXPECT_EQ(pinter.brew_start_day, 100U);
    EXPECT_EQ(pinter.cold_crash_start_day, 0U);
    EXPECT_FALSE(pinter.cold_crash_used);
    EXPECT_TRUE(pinter_scheduling::has_pending_cold_crash(pinter));
}

HOST_TEST(set_stage_ahead_starts_the_stage_today)
{
    PinterStatus pinter = {};
    pinter.state = PinterState::Brewing;
    pinter.brew_start_day = 100U;
    EXPECT_TRUE(pinter_scheduling::set_stage(pinter, PinterState::Ready, 110U, 1U, 0U));
    EXPECT_TRUE(pinter.state == PinterState::Ready);
    EXPECT_EQ(pinter.ready_day, 110U);
}

HOST_TEST(set_stage_to_cold_crash_plans_at_least_a_day)
{
    PinterStatus pinter = {};
    pinter.state = PinterState::Brewing;
    pinter.brew_start_day = 100U;
    EXPECT_TRUE(pinter_scheduling::set_stage(pinter, PinterState::ColdCrash, 110U, 1U, 0U));
    EXPECT_EQ(pinter.cold_crash_start_day, 110U);
    EXPECT_EQ(pinter.planned_cold_crash_days, 1U);
    EXPECT_TRUE(pinter.cold_crash_used);
}

HOST_TEST(set_stage_respects_the_fridge_and_the_docks)
{
    PinterStatus brewing = {};
    brewing.state = PinterState::Brewing;
    EXPECT_TRUE(pinter_scheduling::stage_block(brewing, PinterState::Conditioning, 1U,
                                               kPinterFridgeCapacity) ==
                pinter_scheduling::StageBlock::FridgeFull);
    EXPECT_FALSE(pinter_scheduling::set_stage(brewing, PinterState::Conditioning, 110U, 1U,
                                              kPinterFridgeCapacity));
    EXPECT_TRUE(brewing.state == PinterState::Brewing);

    // Already in the fridge: moving between its stages needs no more room.
    PinterStatus conditioning = conditioning_after_cold_crash();
    EXPECT_TRUE(pinter_scheduling::set_stage(conditioning, PinterState::Ready, 110U, 0U,
                                             kPinterFridgeCapacity));

    PinterStatus crashing = conditioning_after_cold_crash();
    crashing.state = PinterState::ColdCrash;
    EXPECT_TRUE(pinter_scheduling::stage_block(crashing, PinterState::Brewing,
                                               kPinterBrewDockCapacity, 0U) ==
                pinter_scheduling::StageBlock::DockFull);
}

HOST_TEST(set_stage_refuses_idle_the_same_stage_and_unsettable_stages)
{
    PinterStatus idle = {};
    EXPECT_FALSE(pinter_scheduling::set_stage(idle, PinterState::Brewing, 110U, 0U, 0U));
    PinterStatus pinter = conditioning_after_cold_crash();
    EXPECT_FALSE(pinter_scheduling::set_stage(pinter, PinterState::Conditioning, 110U, 0U, 1U));
    EXPECT_FALSE(pinter_scheduling::set_stage(pinter, PinterState::Idle, 110U, 0U, 1U));
    EXPECT_FALSE(pinter_scheduling::set_stage(pinter, PinterState::Consumed, 110U, 0U, 1U));
    EXPECT_EQ(pinter.conditioning_start_day, 109U);
}

HOST_TEST(cold_crash_starts_outside_and_takes_no_fridge_slot)
{
    PinterStatus pinter = make_pinter(PinterState::Brewing, 2U);
    pinter.cold_crash_in_fridge = true; // stale, from an earlier brew
    EXPECT_TRUE(pinter_scheduling::advance_non_idle(pinter, 100U, kPinterFridgeCapacity));
    EXPECT_TRUE(pinter.state == PinterState::ColdCrash);
    EXPECT_FALSE(pinter.cold_crash_in_fridge);
    EXPECT_TRUE(pinter_scheduling::cold_crashing_outside(pinter));
    EXPECT_FALSE(pinter_scheduling::occupies_fridge(pinter));
}

HOST_TEST(one_cold_crash_fits_in_the_fridge_and_takes_a_slot)
{
    auto fleet = make_fleet(PinterState::ColdCrash, PinterState::ColdCrash,
                            PinterState::Conditioning, PinterState::Idle);
    EXPECT_TRUE(pinter_scheduling::place_block(fleet[0], pinter_scheduling::fridge_count(fleet),
                                               pinter_scheduling::fridge_cold_crash_count(fleet)) ==
                pinter_scheduling::PlaceBlock::None);
    EXPECT_TRUE(pinter_scheduling::toggle_crash_place(
        fleet[0], pinter_scheduling::fridge_count(fleet),
        pinter_scheduling::fridge_cold_crash_count(fleet)));
    EXPECT_TRUE(fleet[0].cold_crash_in_fridge);
    EXPECT_EQ(pinter_scheduling::fridge_count(fleet), 2U);
    EXPECT_FALSE(pinter_scheduling::cold_crashing_outside(fleet[0]));

    // The second cannot follow: the fridge has room for one cold crash.
    EXPECT_TRUE(pinter_scheduling::place_block(fleet[1], pinter_scheduling::fridge_count(fleet),
                                               pinter_scheduling::fridge_cold_crash_count(fleet)) ==
                pinter_scheduling::PlaceBlock::FridgeFull);
    // Out again is always allowed.
    EXPECT_TRUE(pinter_scheduling::toggle_crash_place(
        fleet[0], pinter_scheduling::fridge_count(fleet),
        pinter_scheduling::fridge_cold_crash_count(fleet)));
    EXPECT_FALSE(fleet[0].cold_crash_in_fridge);
    // Not cold crashing: nothing to move.
    EXPECT_TRUE(pinter_scheduling::place_block(fleet[2], 1U, 0U) ==
                pinter_scheduling::PlaceBlock::NotCrashing);
}

HOST_TEST(a_cold_crash_cannot_move_into_a_full_fridge)
{
    auto fleet = make_fleet(PinterState::ColdCrash, PinterState::Conditioning,
                            PinterState::Ready, PinterState::Idle);
    EXPECT_FALSE(pinter_scheduling::toggle_crash_place(
        fleet[0], pinter_scheduling::fridge_count(fleet),
        pinter_scheduling::fridge_cold_crash_count(fleet)));
    EXPECT_FALSE(fleet[0].cold_crash_in_fridge);
}

HOST_TEST(a_cold_crash_in_the_fridge_conditions_where_it_is)
{
    auto fleet = make_fleet(PinterState::ColdCrash, PinterState::Conditioning,
                            PinterState::Idle, PinterState::Idle);
    fleet[0].cold_crash_in_fridge = true;
    // The fridge is full, but one of the two slots is its own.
    const uint8_t used = pinter_scheduling::fridge_count(fleet);
    EXPECT_EQ(used, kPinterFridgeCapacity);
    EXPECT_TRUE(pinter_scheduling::primary_action_enabled(fleet[0], 0U, used));
    EXPECT_TRUE(pinter_scheduling::advance_non_idle(fleet[0], 105U, used));
    EXPECT_TRUE(fleet[0].state == PinterState::Conditioning);
    EXPECT_FALSE(fleet[0].cold_crash_in_fridge);
    EXPECT_EQ(pinter_scheduling::fridge_count(fleet), kPinterFridgeCapacity);
    // And a stage change within the fridge is not blocked by itself.
    fleet[0].state = PinterState::ColdCrash;
    fleet[0].cold_crash_in_fridge = true;
    EXPECT_TRUE(pinter_scheduling::stage_block(fleet[0], PinterState::Ready, 0U, used) ==
                pinter_scheduling::StageBlock::None);
}

HOST_TEST(set_stage_back_to_cold_crash_puts_it_outside)
{
    PinterStatus pinter = make_pinter(PinterState::Conditioning, 1U, true);
    pinter.cold_crash_start_day = 100U;
    EXPECT_TRUE(pinter_scheduling::set_stage(pinter, PinterState::ColdCrash, 110U, 0U, 1U));
    EXPECT_FALSE(pinter.cold_crash_in_fridge);
}

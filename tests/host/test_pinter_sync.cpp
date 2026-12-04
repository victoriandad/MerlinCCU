#include "pinter_sync.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "pinter_controller.h"
#include "test_framework.h"

namespace
{

PinterSyncStamp make_stamp(uint32_t rev, uint32_t ts, const char* unit)
{
    return pinter_sync::next_stamp(rev - 1U, ts, unit);
}

std::array<PinterStatus, kPinterCount> make_pinters()
{
    std::array<PinterStatus, kPinterCount> pinters = {};
    pinters[0].state = PinterState::Conditioning;
    pinters[0].brew_index = 22U;
    pinters[0].brew_start_day = 20422U;
    pinters[0].conditioning_start_day = 20425U;
    pinters[0].planned_brewing_days = 2U;
    pinters[0].planned_cold_crash_days = 1U;
    pinters[0].planned_conditioning_days = 5U;
    pinters[0].cold_crash_used = true;
    pinters[1].state = PinterState::ColdCrash;
    pinters[1].brew_index = 34U;
    pinters[1].cold_crash_start_day = 20425U;
    pinters[1].cold_crash_in_fridge = true;
    return pinters;
}

/// @brief A console state as a panel holds it, with labels and a stamp.
ConsoleState make_console(uint32_t rev, const char* host)
{
    ConsoleState state = {};
    for (size_t i = 0U; i < kPinterCount; ++i)
    {
        std::snprintf(state.pinters[i].label.data(), state.pinters[i].label.size(), "Pinter %u",
                      static_cast<unsigned>(i + 1U));
    }
    state.pinter_stamp.rev = rev;
    state.pinter_highest_seen_rev = rev;
    std::snprintf(state.wifi_status.host_name.data(), state.wifi_status.host_name.size(), "%s",
                  host);
    // pinter_controller's pending flags are file-scope statics shared by
    // every test in this binary: drain any an earlier test left.
    ConsoleState scratch = {};
    (void)pinter_controller::flush_pending_save(scratch);
    return state;
}

} // namespace

HOST_TEST(pinter_sync_newer_orders_by_revision_then_time_then_unit)
{
    EXPECT_TRUE(pinter_sync::newer(make_stamp(3U, 10U, "a"), make_stamp(2U, 99U, "z")));
    EXPECT_FALSE(pinter_sync::newer(make_stamp(2U, 99U, "z"), make_stamp(3U, 10U, "a")));
    EXPECT_TRUE(pinter_sync::newer(make_stamp(3U, 11U, "a"), make_stamp(3U, 10U, "z")));
    EXPECT_TRUE(pinter_sync::newer(make_stamp(3U, 10U, "merlinccu2"),
                                   make_stamp(3U, 10U, "merlinccu1")));
    // A stamp is never newer than itself, so a panel ignores its own echo.
    EXPECT_FALSE(pinter_sync::newer(make_stamp(3U, 10U, "a"), make_stamp(3U, 10U, "a")));
}

HOST_TEST(pinter_sync_round_trips_a_list)
{
    const PinterSyncStamp stamp = make_stamp(12U, 1764790000U, "merlinccu1");
    const auto pinters = make_pinters();
    char payload[pinter_sync::kMaxPayloadBytes + 1U] = {};
    EXPECT_TRUE(pinter_sync::format(stamp, pinters, 3, payload, sizeof(payload)));

    const std::optional<pinter_sync::Shared> shared = pinter_sync::parse(payload);
    EXPECT_TRUE(shared.has_value());
    EXPECT_EQ(shared->stamp.rev, 12U);
    EXPECT_EQ(shared->stamp.ts, 1764790000U);
    EXPECT_TRUE(std::strcmp(shared->stamp.unit.data(), "merlinccu1") == 0);
    EXPECT_TRUE(pinter_sync::same_records(shared->pinters, pinters));
    EXPECT_EQ(shared->outhouse_offset_celsius, 3);
    EXPECT_TRUE(shared->pinters[1].cold_crash_in_fridge);
}

HOST_TEST(pinter_sync_format_matches_the_documented_payload)
{
    std::array<PinterStatus, kPinterCount> pinters = {};
    pinters[0].state = PinterState::Brewing;
    pinters[0].brew_index = 3U;
    pinters[0].brew_start_day = 20425U;
    pinters[0].planned_brewing_days = 8U;
    pinters[0].planned_conditioning_days = 5U;
    char payload[pinter_sync::kMaxPayloadBytes + 1U] = {};
    EXPECT_TRUE(pinter_sync::format(make_stamp(7U, 1764790000U, "merlinccu2"), pinters, -2,
                                    payload, sizeof(payload)));
    EXPECT_TRUE(std::string(payload) ==
                "{\"v\":2,\"rev\":7,\"ts\":1764790000,\"unit\":\"merlinccu2\",\"o\":-2,"
                "\"p\":[[1,3,20425,0,0,0,8,0,5,0,0],[0,0,0,0,0,0,0,0,0,0,0],"
                "[0,0,0,0,0,0,0,0,0,0,0],[0,0,0,0,0,0,0,0,0,0,0]]}");
}

HOST_TEST(pinter_sync_format_refuses_a_buffer_too_small)
{
    char payload[40] = {};
    EXPECT_FALSE(pinter_sync::format(make_stamp(1U, 0U, "a"), make_pinters(), 0, payload,
                                     sizeof(payload)));
    EXPECT_EQ(payload[0], '\0');
}

HOST_TEST(pinter_sync_parse_refuses_bad_payloads)
{
    char good[pinter_sync::kMaxPayloadBytes + 1U] = {};
    EXPECT_TRUE(pinter_sync::format(make_stamp(4U, 5U, "merlinccu1"), make_pinters(), 1, good,
                                    sizeof(good)));
    const std::string base(good);
    const auto replaced = [&](const std::string& from, const std::string& to)
    {
        std::string text = base;
        text.replace(text.find(from), from.size(), to);
        return text;
    };

    EXPECT_FALSE(pinter_sync::parse("").has_value());
    // Version 1, from a panel not yet updated, is not read.
    EXPECT_FALSE(pinter_sync::parse(replaced("\"v\":2", "\"v\":1")).has_value());
    // An offset missing or out of range, and a place that is not 0 or 1.
    EXPECT_FALSE(pinter_sync::parse(replaced("\"o\":1,", "")).has_value());
    EXPECT_FALSE(pinter_sync::parse(replaced("\"o\":1", "\"o\":11")).has_value());
    EXPECT_FALSE(pinter_sync::parse(replaced("\"o\":1", "\"o\":-6")).has_value());
    EXPECT_TRUE(pinter_sync::parse(replaced("\"o\":1", "\"o\":-5")).has_value());
    EXPECT_FALSE(pinter_sync::parse(replaced(",0,1]", ",0,2]")).has_value());
    EXPECT_FALSE(pinter_sync::parse(replaced("\"rev\":4", "\"rev\":0")).has_value());
    // A state past Consumed, and a brew past the catalogue.
    EXPECT_FALSE(pinter_sync::parse(replaced("[3,22,", "[9,22,")).has_value());
    EXPECT_FALSE(pinter_sync::parse(replaced("[3,22,", "[3,35,")).has_value());
    // A record one number short, and a list one record short.
    EXPECT_FALSE(pinter_sync::parse(replaced(",5,1,0]", ",5,1]")).has_value());
    EXPECT_FALSE(
        pinter_sync::parse(replaced(",[0,0,0,0,0,0,0,0,0,0,0]]}", "]}")).has_value());
    // A unit name that would need escaping.
    EXPECT_FALSE(pinter_sync::parse(replaced("merlinccu1", "merlin\\\"x")).has_value());
    // Truncated in transit.
    EXPECT_FALSE(pinter_sync::parse(base.substr(0U, base.size() - 2U)).has_value());
}

HOST_TEST(pinter_sync_migrated_stamp_is_1_only_for_a_list_in_use)
{
    EXPECT_EQ(pinter_sync::migrated_stamp({}).rev, 0U);
    EXPECT_EQ(pinter_sync::migrated_stamp(make_pinters()).rev, 1U);
}

HOST_TEST(pinter_sync_adopt_keeps_the_panels_labels)
{
    ConsoleState state = make_console(1U, "merlinccu2");
    pinter_sync::Shared shared = {};
    shared.stamp = make_stamp(2U, 100U, "merlinccu1");
    shared.pinters = make_pinters();

    EXPECT_TRUE(pinter_controller::apply_shared(state, shared));
    EXPECT_TRUE(pinter_sync::same_records(state.pinters, shared.pinters));
    EXPECT_TRUE(std::strcmp(state.pinters[0].label.data(), "Pinter 1") == 0);
    EXPECT_EQ(state.pinter_stamp.rev, 2U);
    // Saved on the next flush, without a new revision.
    EXPECT_TRUE(pinter_controller::flush_pending_save(state, 200U));
    EXPECT_EQ(state.pinter_stamp.rev, 2U);
}

HOST_TEST(pinter_sync_an_older_or_equal_list_is_not_adopted)
{
    ConsoleState state = make_console(5U, "merlinccu2");
    state.pinter_stamp = make_stamp(5U, 100U, "merlinccu2");
    pinter_sync::Shared shared = {};
    shared.pinters = make_pinters();

    shared.stamp = make_stamp(4U, 999U, "merlinccu3");
    EXPECT_FALSE(pinter_controller::apply_shared(state, shared));
    shared.stamp = state.pinter_stamp;
    EXPECT_FALSE(pinter_controller::apply_shared(state, shared));
    EXPECT_FALSE(pinter_controller::flush_pending_save(state));
}

HOST_TEST(pinter_sync_a_change_here_takes_a_revision_above_any_seen)
{
    ConsoleState state = make_console(2U, "merlinccu3");
    state.time_status.synced = true;
    state.time_status.local_epoch_day = 20425U;
    // Another panel's list was seen (rev 9) but a local change was pending,
    // so it was not adopted; the local change must still win.
    (void)pinter_controller::confirm_start(state);
    pinter_sync::Shared shared = {};
    shared.stamp = make_stamp(9U, 100U, "merlinccu1");
    EXPECT_FALSE(pinter_controller::apply_shared(state, shared));

    EXPECT_TRUE(pinter_controller::flush_pending_save(state, 1764790000U));
    EXPECT_EQ(state.pinter_stamp.rev, 10U);
    EXPECT_EQ(state.pinter_stamp.ts, 1764790000U);
    EXPECT_TRUE(std::strcmp(state.pinter_stamp.unit.data(), "merlinccu3") == 0);
    EXPECT_TRUE(pinter_sync::newer(state.pinter_stamp, shared.stamp));
}

HOST_TEST(pinter_sync_two_offline_changes_settle_on_one_list)
{
    // Both panels were at rev 4 and each changed its list while apart.
    const PinterSyncStamp a = make_stamp(5U, 1000U, "merlinccu1");
    const PinterSyncStamp b = make_stamp(5U, 2000U, "merlinccu2");
    // Each sees the other's: exactly one adopts, so both end on b.
    EXPECT_TRUE(pinter_sync::newer(b, a));
    EXPECT_FALSE(pinter_sync::newer(a, b));
}

HOST_TEST(pinter_sync_a_new_offset_alone_is_adopted)
{
    ConsoleState state = make_console(1U, "merlinccu2");
    pinter_sync::Shared shared = {};
    shared.stamp = make_stamp(2U, 100U, "merlinccu1");
    shared.outhouse_offset_celsius = 2;
    // Same (empty) records, new offset: adopted, so the ratings agree.
    EXPECT_TRUE(pinter_controller::apply_shared(state, shared));
    EXPECT_EQ(state.outhouse_offset_celsius, 2);
}

HOST_TEST(pinter_sync_setting_the_offset_takes_a_new_revision)
{
    ConsoleState state = make_console(4U, "merlinccu1");
    EXPECT_TRUE(pinter_controller::set_outhouse_offset(state, 3));
    EXPECT_FALSE(pinter_controller::set_outhouse_offset(state, 3));
    EXPECT_TRUE(pinter_controller::set_outhouse_offset(state, 40));
    EXPECT_EQ(state.outhouse_offset_celsius, kMaxOuthouseOffsetCelsius);
    EXPECT_TRUE(pinter_controller::flush_pending_save(state, 100U));
    EXPECT_EQ(state.pinter_stamp.rev, 5U);
}

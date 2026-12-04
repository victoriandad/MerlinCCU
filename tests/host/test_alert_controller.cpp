#include "alert_controller.h"

#include <cstring>

#include "alert_history.h"
#include "test_framework.h"

namespace
{

// A fully "healthy" baseline: nothing configured/enabled, so none of
// sync()'s threshold- or config-gated conditions can fire. Individual tests
// perturb only the fields their alert cares about, keeping the rest
// deliberately inert so a test can't accidentally trip an unrelated alert.
ConsoleState make_healthy_state()
{
    // Alert counters and history are module state; start each test from a
    // reset so tests do not depend on what ran before them.
    alert_controller::reset();
    ConsoleState state = {};
    state.wifi_status.state = WifiConnectionState::Connected;
    state.time_status.synced = true;
    // Seen connected once, as after boot, so a drop is raised at once.
    alert_controller::sync(state);
    return state;
}

/// One-second samples a lost connection must last (alert_controller.cpp).
constexpr int kGraceSamples = 30;

/// @brief Runs `times` one-second samples, as the main loop does.
void sample(ConsoleState& state, int times)
{
    for (int i = 0; i < times; ++i)
    {
        alert_controller::mark_sample_due();
        alert_controller::sync(state);
    }
}

} // namespace

HOST_TEST(ventilate_is_raised_after_ten_minutes_of_poor_air_and_clears_after)
{
    ConsoleState state = make_healthy_state();
    auto& sensor = state.environment_sensor_status;
    sensor.enabled = true;
    sensor.health = environment_sensor_manager::EnvironmentSensorHealth::BoardDetected;
    sensor.air_quality_raw_valid = true;
    sensor.voc_index_valid = true;
    sensor.voc_index = 251U;

    sample(state, 599);
    EXPECT_EQ(state.alert_count, 0U);
    sample(state, 1);
    EXPECT_EQ(state.alert_count, 1U);
    EXPECT_EQ(state.active_alerts[0].code, static_cast<uint8_t>(AlertCode::AirQualityPoor));

    sensor.voc_index = 250U;
    sample(state, 1);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_reports_no_alerts_for_a_fully_healthy_state)
{
    ConsoleState state = make_healthy_state();
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_raises_wifi_disconnected_immediately_no_threshold)
{
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);
}

HOST_TEST(network_waits_thirty_seconds_for_the_first_connection_after_boot)
{
    alert_controller::reset();
    ConsoleState state = {};
    state.wifi_status.state = WifiConnectionState::Connecting;
    sample(state, kGraceSamples - 1);
    EXPECT_EQ(state.alert_count, 0U);

    // Joining within the grace leaves nothing, not even in History.
    state.wifi_status.state = WifiConnectionState::Connected;
    alert_controller::sync(state);
    state.wifi_status.state = WifiConnectionState::Connecting;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);

    // A unit that never joins is still told after 30 seconds.
    alert_controller::reset();
    ConsoleState never = {};
    never.wifi_status.state = WifiConnectionState::NoNetwork;
    sample(never, kGraceSamples);
    EXPECT_EQ(never.alert_count, 1U);
    EXPECT_EQ(never.active_alerts[0].code, static_cast<uint8_t>(AlertCode::WifiDisconnected));
}

HOST_TEST(sync_clears_wifi_disconnected_once_reconnected)
{
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);

    state.wifi_status.state = WifiConnectionState::Connected;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_raises_wifi_auth_failed_immediately)
{
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::AuthFailed;
    alert_controller::sync(state);
    // AuthFailed is also not Connected, so WifiDisconnected fires alongside
    // WifiAuthFailed -- both conditions are genuinely true at once.
    EXPECT_EQ(state.alert_count, 2U);
}

HOST_TEST(sync_time_not_synced_needs_thirty_one_second_samples)
{
    ConsoleState state = make_healthy_state();
    state.time_status.synced = false;
    sample(state, kGraceSamples - 1);
    EXPECT_EQ(state.alert_count, 0U); // below the grace period

    sample(state, 1);
    EXPECT_EQ(state.alert_count, 1U);
}

HOST_TEST(syncs_between_samples_do_not_count_towards_the_grace_period)
{
    // sync() runs on every state change and twice per key press; only the
    // main loop's one-second samples count (they once counted every call).
    ConsoleState state = make_healthy_state();
    state.time_status.synced = false;
    for (int i = 0; i < kGraceSamples * 4; ++i)
    {
        alert_controller::sync(state);
    }
    EXPECT_EQ(state.alert_count, 0U);

    sample(state, kGraceSamples - 1);
    for (int i = 0; i < 10; ++i)
    {
        alert_controller::sync(state);
    }
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_time_not_synced_counter_resets_once_synced_again)
{
    ConsoleState state = make_healthy_state();
    state.time_status.synced = false;
    sample(state, kGraceSamples);
    EXPECT_EQ(state.alert_count, 1U);

    // Clears on the next sync, sample or not.
    state.time_status.synced = true;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);

    // Confirms the failure counter itself was reset, not just the alert:
    // fewer samples than the grace period should not re-raise it.
    state.time_status.synced = false;
    sample(state, kGraceSamples - 1);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_raises_share_data_unavailable_when_configured_but_invalid_with_an_error)
{
    ConsoleState state = make_healthy_state();
    state.share_data_configured = true;
    state.share_data_valid = false;
    state.share_data_last_error = -1;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);
}

HOST_TEST(sync_does_not_raise_share_data_unavailable_when_not_configured)
{
    ConsoleState state = make_healthy_state();
    state.share_data_configured = false;
    state.share_data_valid = false;
    state.share_data_last_error = -1;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(page_count_rounds_up_by_eight_per_page)
{
    ConsoleState state = make_healthy_state();
    state.alert_count = 0U;
    EXPECT_EQ(alert_controller::page_count(state), 1U);
    state.alert_count = 8U;
    EXPECT_EQ(alert_controller::page_count(state), 1U);
    state.alert_count = 9U;
    EXPECT_EQ(alert_controller::page_count(state), 2U);
}

HOST_TEST(erase_active_alert_compacts_trailing_entries)
{
    ConsoleState state = make_healthy_state();
    state.alert_count = 3U;
    state.active_alerts[0].code = 10U;
    state.active_alerts[1].code = 20U;
    state.active_alerts[2].code = 30U;

    alert_controller::erase_active_alert(state, 0U);

    EXPECT_EQ(state.alert_count, 2U);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].code), 20U);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[1].code), 30U);
}

HOST_TEST(erase_active_alert_out_of_range_index_is_a_no_op)
{
    ConsoleState state = make_healthy_state();
    state.alert_count = 1U;
    state.active_alerts[0].code = 5U;
    alert_controller::erase_active_alert(state, 3U);
    EXPECT_EQ(state.alert_count, 1U);
}

HOST_TEST(suppress_alert_code_prevents_the_condition_reappearing_until_it_clears)
{
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);

    const uint8_t code = state.active_alerts[0].code;
    alert_controller::suppress_alert_code(code);
    alert_controller::erase_active_alert(state, 0U);
    EXPECT_EQ(state.alert_count, 0U);

    // Condition is still active: without suppression this would re-add the
    // alert, but suppression holds until the condition itself clears.
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);

    // Once the underlying condition clears and re-triggers, suppression lifts.
    state.wifi_status.state = WifiConnectionState::Connected;
    alert_controller::sync(state);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);
}

HOST_TEST(reset_clears_failure_counters_so_a_fresh_threshold_run_is_needed)
{
    ConsoleState state = make_healthy_state();
    state.time_status.synced = false;
    sample(state, kGraceSamples);
    EXPECT_EQ(state.alert_count, 1U);

    alert_controller::reset();
    state.alert_count = 0U;
    state.active_alerts = {};

    // Still unsynced, but the failure counter was reset -- needs another
    // full grace period before the alert reappears.
    sample(state, kGraceSamples - 1);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(open_list_page_remembers_the_caller_page_for_ignore_to_return_to)
{
    ConsoleState state = make_healthy_state();
    state.active_page = MenuPage::Weather;
    EXPECT_TRUE(alert_controller::open_list_page(state));
    EXPECT_TRUE(state.active_page == MenuPage::AlertList);
    EXPECT_TRUE(state.alert_parent_page == MenuPage::Weather);
}

HOST_TEST(open_detail_from_slot_rejects_a_slot_past_the_active_alert_count)
{
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state); // exactly one active alert
    EXPECT_EQ(state.alert_count, 1U);

    EXPECT_TRUE(alert_controller::open_detail_from_slot(state, 0U));
    EXPECT_TRUE(state.active_page == MenuPage::AlertDetail);

    state.active_page = MenuPage::AlertList;
    EXPECT_FALSE(alert_controller::open_detail_from_slot(state, 5U));
}


HOST_TEST(sync_raises_weather_unavailable_when_open_meteo_keeps_failing)
{
    alert_controller::reset();
    ConsoleState state = make_healthy_state();
    state.weather_source = WeatherSource::OpenMeteo;
    state.wifi_status.internet_reachable = true;
    state.home_assistant_status.weather_state = HomeAssistantConnectionState::Error;
    state.home_assistant_status.last_error = -5;

    // One failed sample is not enough to raise it.
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);

    sample(state, kGraceSamples);
    EXPECT_EQ(state.alert_count, 1U);
    EXPECT_TRUE(std::strcmp(state.active_alerts[0].summary.data(), "WEATHER") == 0);

    // A good fetch clears it.
    std::strncpy(state.home_assistant_status.weather_condition.data(), "cloudy",
                 state.home_assistant_status.weather_condition.size());
    state.home_assistant_status.weather_state = HomeAssistantConnectionState::Connected;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);
}

HOST_TEST(sync_raises_restarted_only_for_a_restart_nobody_asked_for)
{
    for (const ResetReason reason : {ResetReason::Watchdog, ResetReason::CpuFault,
                                     ResetReason::Brownout})
    {
        ConsoleState state = make_healthy_state();
        state.boot_status.reset_reason = reason;
        alert_controller::sync(state);
        EXPECT_EQ(state.alert_count, 1U);
        EXPECT_TRUE(std::strcmp(state.active_alerts[0].summary.data(), "RESTARTED") == 0);
    }
    for (const ResetReason reason :
         {ResetReason::Unknown, ResetReason::PowerOn, ResetReason::ResetPin, ResetReason::Restart,
          ResetReason::Update, ResetReason::Rollback, ResetReason::StackOverflow})
    {
        ConsoleState state = make_healthy_state();
        state.boot_status.reset_reason = reason;
        alert_controller::sync(state);
        EXPECT_EQ(state.alert_count, 0U);
    }
}

HOST_TEST(sync_raises_weather_unavailable_when_ha_sends_no_weather_over_mqtt)
{
    // HA's weather comes over MQTT (#153): the REST connection does not
    // matter, the MQTT link does.
    ConsoleState state = make_healthy_state();
    state.weather_source = WeatherSource::HomeAssistant;
    state.home_assistant_status.state = HomeAssistantConnectionState::Disabled;
    state.home_assistant_status.weather_state = HomeAssistantConnectionState::Connected;
    sample(state, kGraceSamples);
    EXPECT_EQ(state.alert_count, 1U);
    EXPECT_TRUE(std::strcmp(state.active_alerts[0].summary.data(), "WEATHER") == 0);

    // Weather arriving clears it.
    std::strncpy(state.home_assistant_status.weather_condition.data(), "rainy",
                 state.home_assistant_status.weather_condition.size());
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);

    // With the MQTT link down there is no WEATHER alert, however long.
    state = make_healthy_state();
    state.weather_source = WeatherSource::HomeAssistant;
    state.home_assistant_status.weather_state = HomeAssistantConnectionState::Error;
    sample(state, kGraceSamples * 2);
    EXPECT_EQ(state.alert_count, 0U);
}

namespace
{

/// @brief Drops Wi-Fi and syncs, then restores it and syncs, `times` times.
void flap_wifi(ConsoleState& state, int times)
{
    for (int i = 0; i < times; ++i)
    {
        state.wifi_status.state = WifiConnectionState::Disabled;
        alert_controller::sync(state);
        state.wifi_status.state = WifiConnectionState::Connected;
        alert_controller::sync(state);
    }
}

} // namespace

HOST_TEST(a_recurring_alert_raises_its_count_on_one_entry)
{
    alert_controller::reset();
    ConsoleState state = make_healthy_state();
    flap_wifi(state, 2);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    alert_controller::sync(state); // staying down is not a new occurrence

    EXPECT_EQ(state.alert_count, 1U);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count), 3U);
    EXPECT_TRUE(std::strstr(alert_controller::build_softkey_label(SoftKeyId::Left1,
                                                                  state.active_alerts[0]),
                            " x3]") != nullptr);
}

HOST_TEST(a_first_occurrence_shows_no_count)
{
    alert_controller::reset();
    ConsoleState state = make_healthy_state();
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);

    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count), 1U);
    EXPECT_TRUE(std::strcmp(alert_controller::build_softkey_label(SoftKeyId::Left1,
                                                                  state.active_alerts[0]),
                            "NETWORK\n[--:--]") == 0);
}

HOST_TEST(accept_restarts_the_occurrence_count)
{
    alert_controller::reset();
    ConsoleState state = make_healthy_state();
    flap_wifi(state, 3);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count), 4U);

    alert_controller::accept_alert(state, 0U);
    EXPECT_EQ(state.alert_count, 0U);
    alert_controller::sync(state); // still down: accepted alerts stay hidden
    EXPECT_EQ(state.alert_count, 0U);

    // The accepted episode ends and a new one starts: the first since ACCEPT.
    flap_wifi(state, 1);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 1U);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count), 1U);

    flap_wifi(state, 1);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count), 2U);
}

HOST_TEST(the_occurrence_count_stops_at_its_display_limit)
{
    alert_controller::reset();
    ConsoleState state = make_healthy_state();
    flap_wifi(state, 150);
    state.wifi_status.state = WifiConnectionState::Disabled;
    alert_controller::sync(state);
    EXPECT_EQ(static_cast<unsigned>(state.active_alerts[0].occurrence_count),
              static_cast<unsigned>(kMaxAlertOccurrenceCount));
}

HOST_TEST(the_alert_list_holds_every_alert_code_at_once)
{
    ConsoleState state = make_healthy_state();
    state.alert_count = 0U;
    for (size_t code = 0U; code < kAlertCodeCount; ++code)
    {
        ActiveAlert& alert = state.active_alerts[state.alert_count++];
        alert.code = static_cast<uint8_t>(code);
    }
    EXPECT_EQ(static_cast<size_t>(state.alert_count), kActiveAlertCapacity);
    EXPECT_EQ(alert_controller::page_count(state),
              static_cast<uint8_t>((kAlertCodeCount + kAlertsPerPage - 1U) / kAlertsPerPage));
}

namespace
{

// Bench figures from a Pico 2 W at 150 MHz, clkdiv 2.51 (issue #144).
constexpr uint16_t kBenchNominalFrameRateHz = 297U;
constexpr uint16_t kBenchSlowFrameRateHz = 150U;

/// Delivers one new one-second display timing sample, as the main loop does.
void feed_display_timing(ConsoleState& state, uint16_t frame_rate_hz)
{
    state.display_timing_status.valid = true;
    state.display_timing_status.frame_rate_hz = frame_rate_hz;
    state.display_timing_status.nominal_frame_rate_hz = kBenchNominalFrameRateHz;
    ++state.display_timing_status.sample_sequence;
    alert_controller::sync(state);
}

bool has_alert(const ConsoleState& state, AlertCode code)
{
    for (uint8_t i = 0U; i < state.alert_count; ++i)
    {
        if (state.active_alerts[i].code == static_cast<uint8_t>(code))
        {
            return true;
        }
    }
    return false;
}

} // namespace

HOST_TEST(display_lag_needs_five_consecutive_slow_samples)
{
    ConsoleState state = make_healthy_state();
    for (int i = 0; i < 4; ++i)
    {
        feed_display_timing(state, kBenchSlowFrameRateHz);
    }
    EXPECT_FALSE(has_alert(state, AlertCode::DisplayPipelineLag));

    feed_display_timing(state, kBenchSlowFrameRateHz);
    EXPECT_TRUE(has_alert(state, AlertCode::DisplayPipelineLag));
    // Display speed only, so a Message: a steady lamp (#233).
    for (uint8_t i = 0U; i < state.alert_count; ++i)
    {
        if (state.active_alerts[i].code == static_cast<uint8_t>(AlertCode::DisplayPipelineLag))
        {
            EXPECT_TRUE(state.active_alerts[i].severity == AlertSeverity::Message);
        }
    }
}

HOST_TEST(display_lag_ignores_a_single_slow_sample)
{
    ConsoleState state = make_healthy_state();
    feed_display_timing(state, kBenchSlowFrameRateHz);
    // Many state changes inside one sample window must not count as more samples.
    for (int i = 0; i < 10; ++i)
    {
        alert_controller::sync(state);
    }
    feed_display_timing(state, kBenchNominalFrameRateHz);
    for (int i = 0; i < 4; ++i)
    {
        feed_display_timing(state, kBenchSlowFrameRateHz);
    }
    EXPECT_FALSE(has_alert(state, AlertCode::DisplayPipelineLag));
}

HOST_TEST(display_lag_clears_once_the_frame_rate_recovers)
{
    ConsoleState state = make_healthy_state();
    for (int i = 0; i < 5; ++i)
    {
        feed_display_timing(state, kBenchSlowFrameRateHz);
    }
    EXPECT_TRUE(has_alert(state, AlertCode::DisplayPipelineLag));
    const ActiveAlert& alert = state.active_alerts[0];
    EXPECT_TRUE(std::strstr(alert.detail.data(), "150 Hz, expected 297 Hz") != nullptr);

    feed_display_timing(state, kBenchNominalFrameRateHz);
    EXPECT_FALSE(has_alert(state, AlertCode::DisplayPipelineLag));
}

HOST_TEST(display_lag_needs_a_valid_sample_with_a_known_nominal_rate)
{
    ConsoleState state = make_healthy_state();
    for (int i = 0; i < 5; ++i)
    {
        state.display_timing_status.nominal_frame_rate_hz = 0U;
        state.display_timing_status.frame_rate_hz = 0U;
        state.display_timing_status.valid = true;
        ++state.display_timing_status.sample_sequence;
        alert_controller::sync(state);
    }
    EXPECT_FALSE(has_alert(state, AlertCode::DisplayPipelineLag));
}

HOST_TEST(stack_low_raises_below_the_free_byte_threshold)
{
    ConsoleState state = make_healthy_state();
    state.stack_status = {.valid = true, .free_bytes = 1024U, .overflow_reset = false};
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::StackLow));

    state.stack_status.free_bytes = 1020U;
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::StackLow));
    const ActiveAlert& alert = state.active_alerts[0];
    EXPECT_TRUE(std::strstr(alert.detail.data(), "Only 1020 bytes") != nullptr);
}

HOST_TEST(stack_low_raises_after_an_overflow_reset_even_with_free_stack)
{
    ConsoleState state = make_healthy_state();
    state.stack_status = {.valid = true, .free_bytes = 6000U, .overflow_reset = true};
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::StackLow));
    EXPECT_TRUE(std::strstr(state.active_alerts[0].detail.data(), "stack overflowed") != nullptr);
}

namespace
{

/// @brief A Pico 2 W-sized heap: 28,000 bytes between the image and the stack.
ConsoleState make_heap_state(uint32_t peak_arena_bytes)
{
    ConsoleState state = make_healthy_state();
    state.image_footprint_status = {.valid = true,
                                    .program_flash_bytes = 0U,
                                    .flash_budget_bytes = 0U,
                                    .reserved_flash_bytes = 0U,
                                    .static_ram_bytes = 496288U,
                                    .total_ram_bytes = 524288U};
    state.heap_status = {.valid = true,
                         .used_bytes = 1000U,
                         .arena_bytes = 2000U,
                         .peak_arena_bytes = peak_arena_bytes};
    return state;
}

} // namespace

HOST_TEST(heap_low_raises_when_the_peak_left_under_8_kb)
{
    ConsoleState state = make_heap_state(28000U - 8192U);
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::HeapLow));

    state.heap_status.peak_arena_bytes = 28000U - 8191U;
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::HeapLow));
    const ActiveAlert& alert = state.active_alerts[0];
    EXPECT_TRUE(alert.severity == AlertSeverity::Warning);
    EXPECT_TRUE(std::strstr(alert.detail.data(), "only 8191 of 28000 bytes") != nullptr);
}

HOST_TEST(heap_low_counts_a_peak_after_the_heap_has_been_freed)
{
    // The current figures look healthy; the peak since boot is what counts.
    ConsoleState state = make_heap_state(27000U);
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::HeapLow));
}

HOST_TEST(heap_low_stays_accepted_for_the_boot)
{
    ConsoleState state = make_heap_state(27000U);
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::HeapLow));

    alert_controller::accept_alert(state, 0U);
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::HeapLow));
}

HOST_TEST(heap_low_ignores_figures_not_yet_sampled)
{
    ConsoleState state = make_heap_state(27000U);
    state.heap_status.valid = false;
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::HeapLow));

    state = make_heap_state(27000U);
    state.image_footprint_status.valid = false;
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::HeapLow));
}

HOST_TEST(firmware_rollback_raises_update_failed)
{
    ConsoleState state = make_healthy_state();
    state.firmware_status = {.valid = true,
                             .partitioned = true,
                             .slot = 0,
                             .trial = false,
                             .rolled_back = false,
                             .version = {}};
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::FirmwareUpdateRolledBack));

    state.firmware_status.rolled_back = true;
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::FirmwareUpdateRolledBack));
    EXPECT_TRUE(std::strstr(state.active_alerts[0].detail.data(), "previous firmware") !=
                nullptr);
}

HOST_TEST(stack_low_ignores_a_status_not_yet_sampled)
{
    ConsoleState state = make_healthy_state();
    state.stack_status = {.valid = false, .free_bytes = 0U, .overflow_reset = false};
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::StackLow));
}

HOST_TEST(list_page_count_rounds_up_and_never_returns_zero)
{
    EXPECT_EQ(list_page_count(0U, 8U), 1U);
    EXPECT_EQ(list_page_count(1U, 8U), 1U);
    EXPECT_EQ(list_page_count(8U, 8U), 1U);
    EXPECT_EQ(list_page_count(9U, 8U), 2U);
    EXPECT_EQ(list_page_count(35U, 8U), 5U);
    EXPECT_EQ(list_page_count(5U, 0U), 1U);
    EXPECT_EQ(kTimeZonePageCount,
              list_page_count(kTimeZoneSelectionCount, kTimeZoneOptionsPerPage));
}

HOST_TEST(a_run_time_detail_buffer_is_freed_when_its_alert_clears)
{
    // Stack and heap figures both build their detail at run time, so they
    // take shared buffers; clearing one gives its buffer back.
    ConsoleState state = make_healthy_state();
    state.stack_status = {.valid = true, .free_bytes = 1000U, .overflow_reset = false};
    alert_controller::sync(state);
    EXPECT_TRUE(std::strstr(state.active_alerts[0].detail.data(), "Only 1000 bytes") != nullptr);

    state.stack_status.free_bytes = 4000U;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 0U);

    // A fixed detail points at its text and needs no buffer.
    state.wifi_status.state = WifiConnectionState::Disabled;
    state.stack_status.free_bytes = 900U;
    alert_controller::sync(state);
    EXPECT_EQ(state.alert_count, 2U);
    for (uint8_t i = 0U; i < state.alert_count; ++i)
    {
        const ActiveAlert& alert = state.active_alerts[i];
        EXPECT_TRUE(alert.code == static_cast<uint8_t>(AlertCode::StackLow)
                        ? std::strstr(alert.detail.data(), "Only 900 bytes") != nullptr
                        : std::strstr(alert.detail.data(), "Wi-Fi link is down") != nullptr);
    }
}

HOST_TEST(accepting_env_sensor_keeps_it_quiet_across_restarts_until_the_board_is_seen)
{
    alert_history::reset();
    ConsoleState state = make_healthy_state();
    state.environment_sensor_status.enabled = true;
    state.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BoardMissing;
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::EnvironmentSensorFault));
    alert_controller::accept_alert(state, 0U);

    // A restart: alert state is new, the history (and its latch) is kept.
    ConsoleState restarted = make_healthy_state();
    restarted.environment_sensor_status = state.environment_sensor_status;
    alert_controller::sync(restarted);
    EXPECT_FALSE(has_alert(restarted, AlertCode::EnvironmentSensorFault));

    // Not yet probed at start-up does not unlatch it.
    restarted.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BusReady;
    alert_controller::sync(restarted);
    restarted.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BoardMissing;
    alert_controller::sync(restarted);
    EXPECT_FALSE(has_alert(restarted, AlertCode::EnvironmentSensorFault));

    // A board seen working unlatches it, so its next fault is raised.
    restarted.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BoardDetected;
    alert_controller::sync(restarted);
    restarted.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BoardMissing;
    alert_controller::sync(restarted);
    EXPECT_TRUE(has_alert(restarted, AlertCode::EnvironmentSensorFault));
    alert_history::reset();
}

HOST_TEST(a_motion_sensor_that_fails_raises_env_sensor)
{
    alert_history::reset();
    ConsoleState state = make_healthy_state();
    state.environment_sensor_status.enabled = true;
    state.environment_sensor_status.health =
        environment_sensor_manager::EnvironmentSensorHealth::BoardDetected;
    alert_controller::sync(state);
    EXPECT_FALSE(has_alert(state, AlertCode::EnvironmentSensorFault));

    state.environment_sensor_status.tap_error = -1;
    alert_controller::sync(state);
    EXPECT_TRUE(has_alert(state, AlertCode::EnvironmentSensorFault));
    alert_history::reset();
}

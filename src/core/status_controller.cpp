#include "status_controller.h"

#include <array>
#include <cstdio>

#include "config_manager.h"
#include "console_controller_internal.h"
#include "settings_controller.h"
#include "softkey_builders.h"
#include "tap_to_wake.h"

namespace status_controller
{

namespace
{

/// @brief Compares environment sensor snapshots without relying on structure padding.
bool environment_sensor_status_matches(
    const environment_sensor_manager::EnvironmentSensorStatus& lhs,
    const environment_sensor_manager::EnvironmentSensorStatus& rhs)
{
    if (lhs.enabled !=                                  rhs.enabled ||
        lhs.board !=                                    rhs.board ||
        lhs.health !=                                   rhs.health ||
        lhs.detected_device_count !=                    rhs.detected_device_count ||
        lhs.last_scan_ms !=                             rhs.last_scan_ms ||
        lhs.successful_scan_count !=                    rhs.successful_scan_count ||
        lhs.failed_scan_count !=                        rhs.failed_scan_count ||
        lhs.last_error !=                               rhs.last_error ||
        lhs.i2c_bus !=                                  rhs.i2c_bus ||
        lhs.sda_gpio !=                                 rhs.sda_gpio ||
        lhs.scl_gpio !=                                 rhs.scl_gpio ||
        lhs.baudrate_hz !=                              rhs.baudrate_hz ||
        lhs.bme_variant !=                              rhs.bme_variant ||
        lhs.bme_chip_id !=                              rhs.bme_chip_id ||
        lhs.bme_last_error !=                           rhs.bme_last_error ||
        lhs.bme_reading_valid !=                        rhs.bme_reading_valid ||
        lhs.bme_temperature_centi_celsius !=            rhs.bme_temperature_centi_celsius ||
        lhs.bme_pressure_pa !=                          rhs.bme_pressure_pa ||
        lhs.bme_humidity_milli_percent !=               rhs.bme_humidity_milli_percent ||
        lhs.bme_raw_temperature_centi_celsius !=        rhs.bme_raw_temperature_centi_celsius ||
        lhs.bme_raw_pressure_pa !=                      rhs.bme_raw_pressure_pa ||
        lhs.bme_raw_humidity_milli_percent !=           rhs.bme_raw_humidity_milli_percent ||
        lhs.temperature_offset_deci_celsius !=          rhs.temperature_offset_deci_celsius ||
        lhs.height_m !=                                 rhs.height_m ||
        lhs.bme_last_read_ms !=                         rhs.bme_last_read_ms ||
        lhs.bme_read_error !=                           rhs.bme_read_error ||
        lhs.bme_history_count !=                        rhs.bme_history_count ||
        lhs.bme_temperature_history_centi_celsius !=    rhs.bme_temperature_history_centi_celsius ||
        lhs.bme_pressure_history_deci_hpa !=            rhs.bme_pressure_history_deci_hpa ||
        lhs.bme_humidity_history_centi_percent !=       rhs.bme_humidity_history_centi_percent ||
        lhs.air_quality_raw_valid !=                    rhs.air_quality_raw_valid ||
        lhs.air_quality_raw_signal !=                   rhs.air_quality_raw_signal ||
        lhs.voc_index_valid !=                          rhs.voc_index_valid ||
        lhs.voc_index !=                                rhs.voc_index ||
        lhs.air_quality_last_read_ms !=                 rhs.air_quality_last_read_ms ||
        lhs.air_quality_read_error !=                   rhs.air_quality_read_error ||
        lhs.air_quality_history_count !=                rhs.air_quality_history_count ||
        lhs.voc_index_history !=                        rhs.voc_index_history ||
        lhs.tap_threshold_milli_g !=                    rhs.tap_threshold_milli_g ||
        lhs.tap_listening !=                            rhs.tap_listening ||
        lhs.tap_error !=                                rhs.tap_error ||
        lhs.last_tap_ms !=                              rhs.last_tap_ms)
    {
        return false;
    }

    for (size_t index = 0; index < lhs.devices.size(); ++index)
    {
        if (lhs.devices[index].device !=        rhs.devices[index].device ||
            lhs.devices[index].i2c_address !=   rhs.devices[index].i2c_address ||
            lhs.devices[index].detected !=      rhs.devices[index].detected)
        {
            return false;
        }
    }

    return true;
}

/// @brief Formats the list of currently active keypad panel pins.
void build_active_panel_pin_text(const KeypadMonitorStatus& keypad_status,
                                 std::array<char, 48>& out_text)
{
    out_text.fill('\0');
    size_t used = 0;

    // These helpers flatten the electrical keypad snapshot into compact text so
    // the debug page can show bench-oriented panel-pin numbers directly.
    for (const auto& line : keypad_status.lines)
    {
        if (!line.configured || !line.active)
        {
            continue;
        }

        const int kWritten = std::snprintf(
            out_text.data() + used,
            out_text.size() - used,
            "%s%u",
            (used == 0) ? "" : " ",
            static_cast<unsigned>(line.panel_pin));

        if (kWritten <= 0)
        {
            break;
        }

        const size_t kWriteSize = static_cast<size_t>(kWritten);
        if (kWriteSize >= (out_text.size() - used))
        {
            used = out_text.size() - 1;
            break;
        }
        used += kWriteSize;
    }
}

/// @brief Formats the panel-pin list for the current probe hit mask.
void build_probe_hit_panel_pin_text(const KeypadMonitorStatus& keypad_status,
                                    std::array<char, 48>& out_text)
{
    out_text.fill('\0');
    size_t used = 0;
    for (size_t i = 0; i < keypad_status.lines.size(); ++i)
    {
        if ((keypad_status.probe_hit_mask & (1U << i)) == 0)
        {
            continue;
        }

        const int kWritten = std::snprintf(out_text.data() + used, out_text.size() - used, "%s%u",
                                           (used == 0) ? "" : " ",
                                           static_cast<unsigned>(keypad_status.lines[i].panel_pin));
        if (kWritten <= 0)
        {
            break;
        }

        const size_t kWriteSize = static_cast<size_t>(kWritten);
        if (kWriteSize >= (out_text.size() - used))
        {
            used = out_text.size() - 1;
            break;
        }
        used += kWriteSize;
    }
}

} // namespace

bool set_wifi_status(ConsoleState& console_state, const WifiStatus& wifi_status)
{
    // These setters short-circuit unchanged snapshots so the UI does not redraw
    // every loop when the subsystem state is stable.
    const bool kChanged =
        console_state.wifi_status.state != wifi_status.state ||
        console_state.wifi_status.credentials_present != wifi_status.credentials_present ||
        console_state.wifi_status.internet_reachable != wifi_status.internet_reachable ||
        console_state.wifi_status.internet_probe_pending != wifi_status.internet_probe_pending ||
        console_state.wifi_status.last_error != wifi_status.last_error ||
        console_state.wifi_status.link_status != wifi_status.link_status ||
        console_state.wifi_status.internet_rtt_ms != wifi_status.internet_rtt_ms ||
        console_state.wifi_status.auth_mode != wifi_status.auth_mode ||
        console_state.wifi_status.mac_address != wifi_status.mac_address ||
        console_state.wifi_status.ssid != wifi_status.ssid ||
        console_state.wifi_status.ip_address != wifi_status.ip_address ||
        console_state.wifi_status.host_name != wifi_status.host_name;

    if (!kChanged)
    {
        return false;
    }

    console_state.wifi_status = wifi_status;
    return true;
}

bool set_time_status(ConsoleState& console_state, const TimeStatus& time_status)
{
    const bool kChanged = console_state.time_status.synced != time_status.synced ||
                          console_state.time_status.time_text != time_status.time_text ||
                          console_state.time_status.date_text != time_status.date_text ||
                          console_state.time_status.local_epoch_day !=
                              time_status.local_epoch_day ||
                          console_state.time_status.weekday_index != time_status.weekday_index;

    if (!kChanged)
    {
        return false;
    }

    console_state.time_status = time_status;
    return true;
}

bool set_home_assistant_status(ConsoleState& console_state,
                               const HomeAssistantStatus& home_assistant_status)
{
    // operator== deliberately excludes weather_last_success_ms (see its
    // declaration) so that field alone doesn't count as a UI-visible change --
    // but it must still be copied into console_state every call, or it would
    // never reach the page that reads it on ticks where nothing else changed.
    const bool changed = !(console_state.home_assistant_status == home_assistant_status);
    console_state.home_assistant_status = home_assistant_status;
    return changed;
}

bool set_weather_warnings(ConsoleState& console_state, const WeatherWarnings& weather_warnings)
{
    if (console_state.weather_warnings == weather_warnings)
    {
        return false;
    }

    console_state.weather_warnings = weather_warnings;
    return true;
}

bool set_unit_fleet(ConsoleState& console_state, const UnitFleet& unit_fleet)
{
    if (console_state.unit_fleet == unit_fleet)
    {
        return false;
    }

    console_state.unit_fleet = unit_fleet;
    return true;
}

bool set_mqtt_status(ConsoleState& console_state, const MqttStatus& mqtt_status)
{
    if (console_state.mqtt_status == mqtt_status)
    {
        return false;
    }

    console_state.mqtt_status = mqtt_status;
    return true;
}

bool set_share_market_status(ConsoleState& console_state,
                             const ShareMarketStatus& share_market_status)
{
    const bool kChanged =
        console_state.share_data_configured != share_market_status.configured ||
        console_state.share_data_valid != share_market_status.data_valid ||
        console_state.share_data_last_error != share_market_status.last_error ||
        console_state.share_data_last_http_status != share_market_status.last_http_status ||
        console_state.share_count != share_market_status.share_count ||
        console_state.watched_shares != share_market_status.watched_shares;

    // last_success_ms is deliberately excluded from kChanged above (see its
    // declaration) but must still always be copied through, or it would never
    // reach the page that reads it on ticks where nothing else changed.
    console_state.share_data_last_success_ms = share_market_status.last_success_ms;

    if (!kChanged)
    {
        return false;
    }

    console_state.share_data_configured = share_market_status.configured;
    console_state.share_data_valid = share_market_status.data_valid;
    console_state.share_data_last_error = share_market_status.last_error;
    console_state.share_data_last_http_status = share_market_status.last_http_status;
    console_state.share_count = share_market_status.share_count;
    console_state.watched_shares = share_market_status.watched_shares;
    if (console_state.selected_share_index >= console_state.share_count)
    {
        console_state.selected_share_index = 0U;
    }
    return true;
}

bool set_environment_sensor_status(
    ConsoleState& console_state,
    const environment_sensor_manager::EnvironmentSensorStatus& environment_sensor_status)
{
    if (environment_sensor_status_matches(console_state.environment_sensor_status,
                                          environment_sensor_status))
    {
        return false;
    }

    console_state.environment_sensor_status = environment_sensor_status;
    return true;
}

bool set_keypad_monitor_status(ConsoleState& console_state, const KeypadMonitorStatus& keypad_status)
{
    std::array<char, 48> active_panel_pins = {};
    std::array<char, 48> probe_hit_panel_pins = {};
    std::array<char, 24> pressed_key_name = {};

    // Build the display strings up front so the change detection compares the
    // exact text the diagnostics page will eventually render.
    build_active_panel_pin_text(keypad_status, active_panel_pins);
    build_probe_hit_panel_pin_text(keypad_status, probe_hit_panel_pins);
    std::snprintf(pressed_key_name.data(), pressed_key_name.size(), "%s",
                  settings_controller::decoded_pressed_key(keypad_status));

    const bool kChanged =
        console_state.keypad_debug_status.active_mask != keypad_status.active_mask ||
        console_state.keypad_debug_status.configured_count != keypad_status.configured_count ||
        console_state.keypad_debug_status.active_count != keypad_status.active_count ||
        console_state.keypad_debug_status.pressed_key_name != pressed_key_name ||
        console_state.keypad_debug_status.active_panel_pins != active_panel_pins ||
        console_state.keypad_debug_status.probe_drive_panel_pin !=
            keypad_status.probe_drive_panel_pin ||
        console_state.keypad_debug_status.probe_hit_mask != keypad_status.probe_hit_mask ||
        console_state.keypad_debug_status.probe_hit_count != keypad_status.probe_hit_count ||
        console_state.keypad_debug_status.probe_hit_panel_pins != probe_hit_panel_pins;

    if (!kChanged)
    {
        return false;
    }

    console_state.keypad_debug_status.active_mask = keypad_status.active_mask;
    console_state.keypad_debug_status.configured_count = keypad_status.configured_count;
    console_state.keypad_debug_status.active_count = keypad_status.active_count;
    console_state.keypad_debug_status.pressed_key_name = pressed_key_name;
    console_state.keypad_debug_status.active_panel_pins = active_panel_pins;
    console_state.keypad_debug_status.probe_drive_panel_pin = keypad_status.probe_drive_panel_pin;
    console_state.keypad_debug_status.probe_hit_mask = keypad_status.probe_hit_mask;
    console_state.keypad_debug_status.probe_hit_count = keypad_status.probe_hit_count;
    console_state.keypad_debug_status.probe_hit_panel_pins = probe_hit_panel_pins;
    return true;
}

bool set_main_loop_load_status(ConsoleState& console_state, const MainLoopLoadStatus& status)
{
    if (console_state.main_loop_load_status.valid == status.valid &&
        console_state.main_loop_load_status.load_percent == status.load_percent &&
        console_state.main_loop_load_status.sample_ms == status.sample_ms)
    {
        return false;
    }

    console_state.main_loop_load_status = status;
    return true;
}

bool set_heap_status(ConsoleState& console_state, const HeapStatus& status)
{
    if (console_state.heap_status.valid == status.valid &&
        console_state.heap_status.used_bytes == status.used_bytes &&
        console_state.heap_status.arena_bytes == status.arena_bytes &&
        console_state.heap_status.peak_arena_bytes == status.peak_arena_bytes)
    {
        return false;
    }

    console_state.heap_status = status;
    return true;
}

bool set_stack_status(ConsoleState& console_state, const StackStatus& status)
{
    if (console_state.stack_status.valid == status.valid &&
        console_state.stack_status.free_bytes == status.free_bytes &&
        console_state.stack_status.overflow_reset == status.overflow_reset)
    {
        return false;
    }

    console_state.stack_status = status;
    return true;
}

bool set_boot_status(ConsoleState& console_state, const BootStatus& status)
{
    if (console_state.boot_status.reset_reason == status.reset_reason &&
        console_state.boot_status.uptime_minutes == status.uptime_minutes)
    {
        return false;
    }

    console_state.boot_status = status;
    return true;
}

bool set_firmware_status(ConsoleState& console_state, const FirmwareStatus& status)
{
    const FirmwareStatus& current = console_state.firmware_status;
    if (current.valid == status.valid && current.partitioned == status.partitioned &&
        current.slot == status.slot && current.trial == status.trial &&
        current.rolled_back == status.rolled_back && current.version == status.version)
    {
        return false;
    }

    console_state.firmware_status = status;
    return true;
}

bool set_display_timing_status(ConsoleState& console_state, const DisplayTimingStatus& status)
{
    if (console_state.display_timing_status.valid == status.valid &&
        console_state.display_timing_status.frame_rate_hz == status.frame_rate_hz &&
        console_state.display_timing_status.last_rebuild_us == status.last_rebuild_us &&
        console_state.display_timing_status.nominal_frame_rate_hz ==
            status.nominal_frame_rate_hz &&
        console_state.display_timing_status.sample_sequence == status.sample_sequence)
    {
        return false;
    }

    console_state.display_timing_status = status;
    return true;
}

void build_status_softkeys(ConsoleState& /*console_state*/, SoftKeyMap& softkeys)
{
    softkey::set(softkeys, SoftKeyId::Left1,
                 softkey::navigate("OVERVIEW", MenuPage::StatusOverview));
    softkey::set(softkeys, SoftKeyId::Left2,
                 softkey::navigate("CONNECT", MenuPage::StatusConnectivity));
    softkey::set(softkeys, SoftKeyId::Left3,
                 softkey::navigate("RESOURCES", MenuPage::StatusResources));
    softkey::set(softkeys, SoftKeyId::Left4, softkey::navigate("SENSORS", MenuPage::StatusSensors));
    softkey::set(softkeys, SoftKeyId::Right1,
                 softkey::navigate("INTEGRATIONS", MenuPage::StatusIntegrations));
    softkey::set(softkeys, SoftKeyId::Right2, softkey::navigate("UNITS", MenuPage::StatusUnits));
    softkey::set(softkeys, SoftKeyId::Right3,
                 softkey::navigate("GREYSCALE", MenuPage::GreyscaleTest));
    softkey::set(softkeys, SoftKeyId::Right4, softkey::navigate("KEYPAD", MenuPage::KeypadDebug));
}

bool set_tap_trace(ConsoleState& console_state, const environment_sensor_manager::TapTrace& trace)
{
    const environment_sensor_manager::TapTrace& current = console_state.tap_trace;
    if (current.active == trace.active && current.point_count == trace.point_count &&
        current.peak_milli_g == trace.peak_milli_g && current.tap_count == trace.tap_count &&
        current.overrun_count == trace.overrun_count)
    {
        return false;
    }
    console_state.tap_trace = trace;
    return true;
}

void build_sensors_softkeys(ConsoleState& /*console_state*/, SoftKeyMap& softkeys)
{
    softkey::set(softkeys, SoftKeyId::Left5, softkey::navigate("TAP TEST", MenuPage::TapTest));
}

void enter_tap_test(ConsoleState& console_state)
{
    const uint16_t saved = config_manager::settings().tap_threshold_milli_g;
    console_state.tap_test_threshold_milli_g =
        saved == tap_to_wake::kOff ? tap_to_wake::kDefaultMilliG : saved;
}

bool step_tap_threshold(ConsoleState& console_state, int direction)
{
    const uint16_t next = tap_to_wake::step(console_state.tap_test_threshold_milli_g, direction);
    if (next == console_state.tap_test_threshold_milli_g)
    {
        return false;
    }
    console_state.tap_test_threshold_milli_g = next;
    return true;
}

void build_tap_test_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys)
{
    namespace cci = console_controller::console_controller_internal;
    // Without a live graph there is nothing to tune against, so the keys stay
    // blank (SK-5) and the page shows why.
    if (!console_state.tap_trace.active)
    {
        return;
    }
    const uint16_t trying = console_state.tap_test_threshold_milli_g;
    char trying_text[12] = {};
    tap_to_wake::format(trying, trying_text, sizeof(trying_text));

    // Each step key shows the value it moves (SK-3), and is blank at the end
    // of the range, where it cannot act (SK-5).
    if (tap_to_wake::step(trying, -1) != trying)
    {
        softkey::set(softkeys, SoftKeyId::Left3,
                     softkey::step(cci::build_selection_softkey_label(SoftKeyId::Left3,
                                                                      "THRESHOLD -", trying_text),
                                   SoftKeyRoute::DecreaseTapThreshold));
    }
    if (tap_to_wake::step(trying, 1) != trying)
    {
        softkey::set(softkeys, SoftKeyId::Right3,
                     softkey::step(cci::build_selection_softkey_label(SoftKeyId::Right3,
                                                                      "THRESHOLD +", trying_text),
                                   SoftKeyRoute::IncreaseTapThreshold));
    }

    const uint16_t saved = config_manager::settings().tap_threshold_milli_g;
    if (saved != trying)
    {
        softkey::set(softkeys, SoftKeyId::Left4,
                     softkey::action("SAVE", SoftKeyRoute::SaveTapThreshold));
    }
    char saved_text[12] = {};
    tap_to_wake::format(saved, saved_text, sizeof(saved_text));
    softkey::set(softkeys, SoftKeyId::Right4, softkey::status(SoftKeyId::Right4, "SAVED", saved_text));
}

} // namespace status_controller

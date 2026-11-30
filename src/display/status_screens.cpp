#include "status_screens.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>

#include "config_manager.h"
#include "console_model.h"
#include "environment_calibration.h"
#include "framebuffer.h"
#include "home_assistant_manager.h"
#include "local_conditions.h"
#include "panel_config.h"
#include "screens_shared.h"
#include "share_price_manager.h"
#include "tap_to_wake.h"
#include "ui_layout.h"

namespace status_screens
{

namespace
{

using screens::TextStyle;

/// @brief Top of the Status pages' compact rows.
constexpr int kStatusRowsTopY = ui_layout::kContentTopY;

/// @brief Pitch of the Status pages' compact rows.
int status_row_pitch()
{
    return ui_layout::row_pitch(TextStyle::CompactRow);
}

/// @brief Returns the terse test-state label shown on status-oriented screens.
const char* test_state_text(SystemTestState state)
{
    switch (state)
    {
    case SystemTestState::Idle:
        return "IDLE";
    case SystemTestState::Running:
        return "RUN";
    case SystemTestState::Passed:
        return "PASS";
    case SystemTestState::Failed:
        return "FAIL";
    }

    return "?";
}

/// @brief Returns the Wi-Fi state label sized to fit the one-line status panel.
const char* wifi_state_text(WifiConnectionState state)
{
    switch (state)
    {
    case WifiConnectionState::Disabled:
        return "Disabled";
    case WifiConnectionState::Unconfigured:
        return "Unconfig";
    case WifiConnectionState::Initializing:
        return "Init";
    case WifiConnectionState::Scanning:
        return "Scan";
    case WifiConnectionState::Connecting:
        return "Connect";
    case WifiConnectionState::WaitingForIp:
        return "DHCP";
    case WifiConnectionState::Connected:
        return "Up";
    case WifiConnectionState::AuthFailed:
        return "Bad auth";
    case WifiConnectionState::NoNetwork:
        return "No net";
    case WifiConnectionState::ConnectFailed:
        return "Fail";
    case WifiConnectionState::Error:
        return "Error";
    }

    return "?";
}

/// @brief Returns the MQTT state label used on the condensed status page.
const char* mqtt_state_text(MqttConnectionState state)
{
    switch (state)
    {
    case MqttConnectionState::Disabled:
        return "Disabled";
    case MqttConnectionState::Unconfigured:
        return "Unconfig";
    case MqttConnectionState::WaitingForWifi:
        return "Wait wifi";
    case MqttConnectionState::Resolving:
        return "Resolve";
    case MqttConnectionState::Connecting:
        return "Connect";
    case MqttConnectionState::Connected:
        return "Up";
    case MqttConnectionState::AuthFailed:
        return "Auth";
    case MqttConnectionState::Error:
        return "Error";
    }

    return "?";
}

/// @brief Returns the optional environment-board health label for diagnostics.
const char* environment_sensor_health_text(
    environment_sensor_manager::EnvironmentSensorHealth health)
{
    switch (health)
    {
    case environment_sensor_manager::EnvironmentSensorHealth::Disabled:
        return "Disabled";
    case environment_sensor_manager::EnvironmentSensorHealth::BusReady:
        return "Bus ready";
    case environment_sensor_manager::EnvironmentSensorHealth::BoardMissing:
        return "Missing";
    case environment_sensor_manager::EnvironmentSensorHealth::Partial:
        return "Partial";
    case environment_sensor_manager::EnvironmentSensorHealth::BoardDetected:
        return "Detected";
    case environment_sensor_manager::EnvironmentSensorHealth::Fault:
        return "Fault";
    }

    return "?";
}

/// @brief Formats configured I2C pins into one compact status-page value.
void build_environment_bus_text(const environment_sensor_manager::EnvironmentSensorStatus& status,
                                char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }

    if (!status.enabled)
    {
        std::snprintf(out, out_size, "-");
        return;
    }

    std::snprintf(out, out_size, "I2C%d SDA%d SCL%d", static_cast<int>(status.i2c_bus),
                  static_cast<int>(status.sda_gpio), static_cast<int>(status.scl_gpio));
}

/// @brief Formats the detected Waveshare device addresses without overflowing the row.
void build_environment_address_text(
    const environment_sensor_manager::EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }

    out[0] = '\0';
    if (!status.enabled || status.detected_device_count == 0U)
    {
        std::snprintf(out, out_size, "-");
        return;
    }

    size_t used = 0U;
    for (const environment_sensor_manager::EnvironmentSensorPresence& presence : status.devices)
    {
        if (!presence.detected)
        {
            continue;
        }

        const int written =
            std::snprintf(out + used, out_size - used, "%s%s%02X", used == 0U ? "" : ",",
                          used == 0U ? "0x" : "", static_cast<unsigned>(presence.i2c_address));
        if (written <= 0)
        {
            break;
        }

        const size_t write_size = static_cast<size_t>(written);
        if (write_size >= (out_size - used))
        {
            out[out_size - 1U] = '\0';
            break;
        }
        used += write_size;
    }
}

/// @brief Returns the detected BME pressure-sensor variant for the status page.
const char* environment_bme_text(
    const environment_sensor_manager::EnvironmentSensorStatus& status)
{
    if (!status.enabled)
    {
        return "-";
    }

    switch (status.bme_variant)
    {
    case environment_sensor_manager::EnvironmentBmeVariant::NotChecked:
        return "UNKNOWN";
    case environment_sensor_manager::EnvironmentBmeVariant::Missing:
        return "MISSING";
    case environment_sensor_manager::EnvironmentBmeVariant::Bme280:
        return "BME280";
    case environment_sensor_manager::EnvironmentBmeVariant::Bme680:
        return "BME680";
    case environment_sensor_manager::EnvironmentBmeVariant::Unknown:
        return "UNKNOWN";
    case environment_sensor_manager::EnvironmentBmeVariant::Fault:
        return "FAULT";
    }

    return "UNKNOWN";
}

/// @brief Draws one proportional resource bar with a label and compact value.
void draw_resource_bar(uint8_t* fb, int x, int y, int width, int height, size_t used_bytes,
                       size_t total_bytes, const char* label, const char* value_text)
{
    framebuffer::draw_rect(fb, x, y, width, height, true);
    const size_t clamped_total = (total_bytes == 0U) ? 1U : total_bytes;
    const size_t clamped_used = std::min(used_bytes, clamped_total);
    const int inner_width = std::max(0, width - 2);
    const int inner_height = std::max(0, height - 2);
    const int fill_width = static_cast<int>((clamped_used * static_cast<size_t>(inner_width)) /
                                            clamped_total);
    if (fill_width > 0 && inner_height > 0)
    {
        framebuffer::fill_rect(fb, x + 1, y + 1, fill_width, inner_height, true);
    }
    // The label line sits just above the bar.
    constexpr int kLabelGapY = 3;
    constexpr int kLabelInsetX = 2;
    const int kLabelY = y - kLabelGapY - text_styles::line_height(TextStyle::Annotation);
    screens::draw_text(fb, x + kLabelInsetX, kLabelY, label, TextStyle::Annotation);
    screens::draw_right_aligned_text(fb, x + width, kLabelY, value_text, TextStyle::Annotation);
}

/// @brief Resources page geometry: two usage bars, then compact rows.
constexpr int kResourceBarX = 54;
constexpr int kResourceBarWidth = 160;
constexpr int kResourceBarHeight = 20;
constexpr int kFlashBarY = 46;
constexpr int kRamBarY = 96;
constexpr int kResourceRowsTopY = 136;

/// @brief Formats byte counts as rounded-up KiB for compact resource rows.
void build_kib_text(size_t bytes, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }

    const size_t kib = (bytes + 1023U) / 1024U;
    std::snprintf(out, out_size, "%zuK", kib);
}

/// @brief Returns the REST status label used by status subpages.
const char* home_assistant_rest_state_text(const ConsoleState& console_state,
                                           const RuntimeConfig& config)
{
    if (!config.home_assistant_enabled)
    {
        return "Disabled";
    }
    // The REST link runs whatever the weather source is (#165).
    return screens::home_assistant_state_text(console_state.home_assistant_status.state);
}

/// @brief Formats uptime compactly: "12m", "5h 03m", then "3d 05h".
void format_uptime(uint32_t minutes, char* out, size_t out_size)
{
    constexpr uint32_t kMinutesPerHour = 60U;
    constexpr uint32_t kMinutesPerDay = 24U * kMinutesPerHour;
    const uint32_t days = minutes / kMinutesPerDay;
    const uint32_t hours = (minutes % kMinutesPerDay) / kMinutesPerHour;
    const uint32_t mins = minutes % kMinutesPerHour;
    if (days > 0U)
    {
        std::snprintf(out, out_size, "%lud %02luh", static_cast<unsigned long>(days),
                      static_cast<unsigned long>(hours));
    }
    else if (hours > 0U)
    {
        std::snprintf(out, out_size, "%luh %02lum", static_cast<unsigned long>(hours),
                      static_cast<unsigned long>(mins));
    }
    else
    {
        std::snprintf(out, out_size, "%lum", static_cast<unsigned long>(mins));
    }
}

/// @brief Draws the high-level system overview status page.
void draw_status_overview_page(uint8_t* fb, const ConsoleState& console_state)
{
    char alert_count_text[8] = {};
    std::snprintf(alert_count_text, sizeof(alert_count_text), "%u",
                  static_cast<unsigned>(console_state.alert_count));

    // Which unit this is, when several share a network (#149).
    const RuntimeConfig& config = config_manager::settings();
    const char* unit_text =
        config.device_label[0] != '\0' ? config.device_label.data() : config.device_name.data();

    // Firmware commit and slot (#154), e.g. "2bf47da (A)", so a unit's build
    // can be read off the panel after an update.
    const FirmwareStatus& firmware = console_state.firmware_status;
    char firmware_text[32] = {};
    if (firmware.version[0] == '\0')
    {
        std::snprintf(firmware_text, sizeof(firmware_text), "-");
    }
    else if (firmware.slot == 0 || firmware.slot == 1)
    {
        std::snprintf(firmware_text, sizeof(firmware_text), "%s (%c)", firmware.version.data(),
                      firmware.slot == 0 ? 'A' : 'B');
    }
    else
    {
        std::snprintf(firmware_text, sizeof(firmware_text), "%s", firmware.version.data());
    }

    const config_manager::ChangeRecord last_change = config_manager::last_change();

    // Uptime and why the unit last started (#155), so a restart during an
    // outage shows on the panel without the serial log.
    char uptime_text[16] = {};
    format_uptime(console_state.boot_status.uptime_minutes, uptime_text, sizeof(uptime_text));

    const screens::DetailRow rows[] = {
        {"UNIT", unit_text},
        {"FIRMWARE", firmware_text},
        {"UPTIME", uptime_text},
        {"LAST RESET", reset_reason::text(console_state.boot_status.reset_reason)},
        {"TIME",
         console_state.time_status.synced ? console_state.time_status.time_text.data() : "--:--"},
        {"WIFI", wifi_state_text(console_state.wifi_status.state)},
        {"IP ADDRESS", console_state.wifi_status.ip_address[0]
                           ? console_state.wifi_status.ip_address.data()
                           : "-"},
        {"HA MQTT", mqtt_state_text(console_state.mqtt_status.state)},
        {"ENV SENSOR",
         environment_sensor_health_text(console_state.environment_sensor_status.health)},
        {"ALERTS", alert_count_text},
        {"TEST", test_state_text(console_state.test_state)},
        // Last settings save since start-up and where it came from (#158).
        {"SETTINGS", last_change.valid ? last_change.text.data() : "-"},
    };

    screens::draw_compact_detail_rows(fb, rows, sizeof(rows) / sizeof(rows[0]), kStatusRowsTopY,
                                      status_row_pitch());
}

/// @brief Draws network and Home Assistant connectivity state.
void draw_status_connectivity_page(uint8_t* fb, const ConsoleState& console_state)
{
    const RuntimeConfig& config = config_manager::settings();
    char rtt_text[16] = {};
    if (console_state.wifi_status.internet_rtt_ms >= 0)
    {
        std::snprintf(rtt_text, sizeof(rtt_text), "%dms",
                      console_state.wifi_status.internet_rtt_ms);
    }
    else
    {
        std::snprintf(rtt_text, sizeof(rtt_text), "-");
    }

    const char* internet_text = console_state.wifi_status.internet_reachable ? "Up" : "Down";
    if (console_state.wifi_status.internet_probe_pending)
    {
        internet_text = "Probe";
    }

    const screens::DetailRow rows[] = {
        {"TIME SYNC", console_state.time_status.synced ? "Synced" : "No sync"},
        {"WIFI", wifi_state_text(console_state.wifi_status.state)},
        {"SSID", console_state.wifi_status.credentials_present
                     ? console_state.wifi_status.ssid.data()
                     : "-"},
        {"IP ADDRESS", console_state.wifi_status.ip_address[0]
                           ? console_state.wifi_status.ip_address.data()
                           : "-"},
        {"INTERNET", internet_text},
        {"RTT", rtt_text},
        {"HA REST", home_assistant_rest_state_text(console_state, config)},
        {"HA MQTT", mqtt_state_text(console_state.mqtt_status.state)},
    };

    screens::draw_compact_detail_rows(fb, rows, sizeof(rows) / sizeof(rows[0]), kStatusRowsTopY,
                                      status_row_pitch());
}

/// @brief Draws fixed-memory and foreground-loop resource usage.
void draw_status_resources_page(uint8_t* fb, const ConsoleState& console_state)
{
    constexpr size_t kConsoleStateBytes = sizeof(ConsoleState);
    constexpr size_t kUiFramebufferBytes = static_cast<size_t>(kUiFbSize) * 2U;
    const ImageFootprintStatus& footprint = console_state.image_footprint_status;
    const size_t static_ram = footprint.static_ram_bytes;
    const size_t total_ram = footprint.total_ram_bytes;
    const size_t program_flash = footprint.program_flash_bytes;
    const size_t flash_budget = footprint.flash_budget_bytes;
    const size_t reserved_flash = footprint.reserved_flash_bytes;

    char flash_value_text[24] = {};
    char ram_value_text[24] = {};
    char program_flash_text[16] = {};
    char flash_budget_text[16] = {};
    char reserved_flash_text[16] = {};
    char static_ram_text[16] = {};
    char ram_budget_text[16] = {};
    char console_text[16] = {};
    char framebuffer_text[16] = {};
    char loop_load_text[16] = {};
    char loop_sample_text[16] = {};
    char frame_rate_text[16] = {};
    char rebuild_time_text[16] = {};
    char heap_text[16] = {};
    char stack_text[16] = {};
    build_kib_text(program_flash, program_flash_text, sizeof(program_flash_text));
    build_kib_text(flash_budget, flash_budget_text, sizeof(flash_budget_text));
    build_kib_text(reserved_flash, reserved_flash_text, sizeof(reserved_flash_text));
    build_kib_text(static_ram, static_ram_text, sizeof(static_ram_text));
    build_kib_text(total_ram, ram_budget_text, sizeof(ram_budget_text));
    build_kib_text(kConsoleStateBytes, console_text, sizeof(console_text));
    build_kib_text(kUiFramebufferBytes, framebuffer_text, sizeof(framebuffer_text));
    std::snprintf(flash_value_text, sizeof(flash_value_text), "%s/%s", program_flash_text,
                  flash_budget_text);
    std::snprintf(ram_value_text, sizeof(ram_value_text), "%s/%s", static_ram_text,
                  ram_budget_text);
    if (console_state.heap_status.valid)
    {
        char heap_used_text[16] = {};
        build_kib_text(console_state.heap_status.used_bytes, heap_used_text,
                       sizeof(heap_used_text));
        if (console_state.heap_status.arena_bytes > 0U)
        {
            char heap_arena_text[16] = {};
            build_kib_text(console_state.heap_status.arena_bytes, heap_arena_text,
                           sizeof(heap_arena_text));
            std::snprintf(heap_text, sizeof(heap_text), "%s/%s", heap_used_text, heap_arena_text);
        }
        else
        {
            std::snprintf(heap_text, sizeof(heap_text), "%s", heap_used_text);
        }
    }
    else
    {
        std::snprintf(heap_text, sizeof(heap_text), "-");
    }
    if (console_state.stack_status.valid)
    {
        // Core-0's stack is only 8 KB (stack_guard.h) -- shown as exact
        // bytes, not KiB-rounded, since build_kib_text's ceiling rounding
        // would mask a near-overflow (e.g. 100 bytes free rounding up to a
        // reassuring-looking "1K").
        std::snprintf(stack_text, sizeof(stack_text), "%luB",
                      static_cast<unsigned long>(console_state.stack_status.free_bytes));
    }
    else
    {
        std::snprintf(stack_text, sizeof(stack_text), "-");
    }
    if (console_state.main_loop_load_status.valid)
    {
        std::snprintf(loop_load_text, sizeof(loop_load_text), "%u%%",
                      static_cast<unsigned>(console_state.main_loop_load_status.load_percent));
        std::snprintf(loop_sample_text, sizeof(loop_sample_text), "%ums",
                      static_cast<unsigned>(console_state.main_loop_load_status.sample_ms));
    }
    else
    {
        std::snprintf(loop_load_text, sizeof(loop_load_text), "-");
        std::snprintf(loop_sample_text, sizeof(loop_sample_text), "-");
    }
    if (console_state.display_timing_status.valid)
    {
        std::snprintf(frame_rate_text, sizeof(frame_rate_text), "%uHz",
                      static_cast<unsigned>(console_state.display_timing_status.frame_rate_hz));
        std::snprintf(rebuild_time_text, sizeof(rebuild_time_text), "%luus",
                      static_cast<unsigned long>(console_state.display_timing_status.last_rebuild_us));
    }
    else
    {
        std::snprintf(frame_rate_text, sizeof(frame_rate_text), "-");
        std::snprintf(rebuild_time_text, sizeof(rebuild_time_text), "-");
    }

    draw_resource_bar(fb, kResourceBarX, kFlashBarY, kResourceBarWidth, kResourceBarHeight,
                      program_flash, flash_budget, "PROGRAM FLASH", flash_value_text);
    draw_resource_bar(fb, kResourceBarX, kRamBarY, kResourceBarWidth, kResourceBarHeight,
                      static_ram, total_ram, "STATIC RAM", ram_value_text);

    const screens::DetailRow rows[] = {
        {"PROG FLASH", flash_value_text},
        {"RESERVED", reserved_flash_text},
        {"STATIC RAM", ram_value_text},
        {"CONSOLE", console_text},
        {"UI BUFFERS", framebuffer_text},
        {"LOOP LOAD", loop_load_text},
        {"LOOP SAMPLE", loop_sample_text},
        {"FRAME RATE", frame_rate_text},
        {"RASTER BUILD", rebuild_time_text},
        {"HEAP LIVE", heap_text},
        {"STACK FREE", stack_text},
    };

    screens::draw_compact_detail_rows(fb, rows, sizeof(rows) / sizeof(rows[0]), kResourceRowsTopY,
                                      status_row_pitch());
}

/// @brief Tap to wake for Status Sensors (#223): `Off`, or the threshold and
/// then the age of the last tap (`0.12g 2m`), `none` before one, `ERR` when
/// the motion sensor fails, or `-` while it is not listening yet.
void build_tap_to_wake_text(const environment_sensor_manager::EnvironmentSensorStatus& sensor,
                            uint32_t now_ms, char* out, size_t out_size)
{
    char setting[12] = {};
    tap_to_wake::format(sensor.tap_threshold_milli_g, setting, sizeof(setting));
    if (!sensor.enabled || sensor.tap_threshold_milli_g == tap_to_wake::kOff)
    {
        std::snprintf(out, out_size, "%s", sensor.enabled ? setting : "-");
        return;
    }
    if (sensor.tap_error != 0)
    {
        std::snprintf(out, out_size, "%s ERR", setting);
        return;
    }
    if (!sensor.tap_listening)
    {
        std::snprintf(out, out_size, "%s -", setting);
        return;
    }
    if (sensor.last_tap_ms == 0U)
    {
        std::snprintf(out, out_size, "%s none", setting);
        return;
    }
    char age_text[12] = {};
    screens::build_elapsed_time_text(now_ms > sensor.last_tap_ms ? now_ms - sensor.last_tap_ms : 0U,
                                     age_text, sizeof(age_text));
    std::snprintf(out, out_size, "%s %s", setting, age_text);
}

/// @brief Draws local sensor health and readings.
void draw_status_sensors_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms)
{
    char sensor_bus_text[24] = {};
    build_environment_bus_text(console_state.environment_sensor_status, sensor_bus_text,
                               sizeof(sensor_bus_text));
    char sensor_addresses_text[24] = {};
    build_environment_address_text(console_state.environment_sensor_status, sensor_addresses_text,
                                   sizeof(sensor_addresses_text));
    // The sensor's own readings: this page diagnoses the hardware, and the
    // raw values are what a calibration is worked out from (#157).
    const environment_sensor_manager::EnvironmentSensorStatus& sensor =
        console_state.environment_sensor_status;
    char sensor_temperature_text[16] = {};
    local_conditions::format_raw_temperature(sensor, sensor_temperature_text,
                                             sizeof(sensor_temperature_text));
    char sensor_humidity_text[16] = {};
    local_conditions::format_raw_humidity(sensor, sensor_humidity_text,
                                          sizeof(sensor_humidity_text));
    char sensor_pressure_text[16] = {};
    local_conditions::format_raw_pressure(sensor, sensor_pressure_text,
                                          sizeof(sensor_pressure_text));
    char offset_value_text[12] = {};
    environment_calibration::format_temperature_offset(sensor.temperature_offset_deci_celsius,
                                                       offset_value_text,
                                                       sizeof(offset_value_text));
    char sensor_offset_text[16] = {};
    std::snprintf(sensor_offset_text, sizeof(sensor_offset_text), "%sC", offset_value_text);
    char sensor_voc_text[16] = {};
    local_conditions::format_voc_index(sensor, sensor_voc_text, sizeof(sensor_voc_text));
    char sensor_height_text[16] = {};
    if (sensor.height_m == 0)
    {
        std::snprintf(sensor_height_text, sizeof(sensor_height_text), "Not set");
    }
    else
    {
        std::snprintf(sensor_height_text, sizeof(sensor_height_text), "%dm",
                      static_cast<int>(sensor.height_m));
    }
    char sensor_scan_text[16] = {};
    if (console_state.environment_sensor_status.enabled &&
        console_state.environment_sensor_status.last_scan_ms > 0U)
    {
        // True elapsed age (issue #16's stale-data display policy), not the
        // raw boot-uptime timestamp this used to show -- that read like an
        // ever-growing "age" even seconds after a fresh scan.
        const uint32_t scan_ms = console_state.environment_sensor_status.last_scan_ms;
        screens::build_elapsed_time_text(now_ms > scan_ms ? now_ms - scan_ms : 0U, sensor_scan_text,
                                         sizeof(sensor_scan_text));
    }
    else
    {
        std::snprintf(sensor_scan_text, sizeof(sensor_scan_text), "-");
    }
    char sensor_tap_text[24] = {};
    build_tap_to_wake_text(sensor, now_ms, sensor_tap_text, sizeof(sensor_tap_text));
    char sensor_error_text[16] = {};
    if (console_state.environment_sensor_status.enabled)
    {
        std::snprintf(sensor_error_text, sizeof(sensor_error_text), "%d",
                      console_state.environment_sensor_status.last_error);
    }
    else
    {
        std::snprintf(sensor_error_text, sizeof(sensor_error_text), "-");
    }

    const screens::DetailRow rows[] = {
        {"ENV SENSOR", environment_sensor_health_text(console_state.environment_sensor_status.health)},
        {"ENV BUS", sensor_bus_text},
        {"ENV BME", environment_bme_text(console_state.environment_sensor_status)},
        {"ENV TEMP", sensor_temperature_text},
        {"ENV HUM", sensor_humidity_text},
        {"ENV PRESS", sensor_pressure_text},
        {"ENV VOC", sensor_voc_text},
        {"ENV OFFSET", sensor_offset_text},
        {"ENV HEIGHT", sensor_height_text},
        {"ENV ADDR", sensor_addresses_text},
        {"ENV SCAN", sensor_scan_text},
        {"ENV TAP", sensor_tap_text},
        {"ENV ERR", sensor_error_text},
    };

    screens::draw_compact_detail_rows(fb, rows, sizeof(rows) / sizeof(rows[0]), kStatusRowsTopY,
                                      status_row_pitch());
}

/// @brief Draws external integration state.
void draw_status_integrations_page(uint8_t* fb, const ConsoleState& console_state,
                                   uint32_t now_ms)
{
    const RuntimeConfig& config = config_manager::settings();
    char http_text[12] = {};
    if (console_state.home_assistant_status.last_http_status > 0)
    {
        std::snprintf(http_text, sizeof(http_text), "%d",
                      console_state.home_assistant_status.last_http_status);
    }
    else
    {
        std::snprintf(http_text, sizeof(http_text), "-");
    }

    char share_http_text[12] = {};
    if (console_state.share_data_last_http_status > 0)
    {
        std::snprintf(share_http_text, sizeof(share_http_text), "%d",
                      console_state.share_data_last_http_status);
    }
    else
    {
        std::snprintf(share_http_text, sizeof(share_http_text), "-");
    }

    // Issue #16's stale-data display policy: same helper and "DEMO vs
    // freshness" split used by the Weather/Shares pages, so this
    // summary page reads consistently with the pages it's summarizing.
    char weather_data_text[16] = {};
    screens::build_data_freshness_text(
        home_assistant_manager::weather_fetch_ok(console_state.home_assistant_status.weather_state),
        console_state.home_assistant_status.weather_last_success_ms, now_ms,
        home_assistant_manager::kWeatherStaleAfterMs, weather_data_text, sizeof(weather_data_text));

    char share_data_text[16] = {};
    if (console_state.share_data_last_success_ms == 0U)
    {
        std::snprintf(share_data_text, sizeof(share_data_text), "DEMO");
    }
    else
    {
        screens::build_data_freshness_text(
            console_state.share_data_valid, console_state.share_data_last_success_ms, now_ms,
            share_price_manager::kShareStaleAfterMs, share_data_text, sizeof(share_data_text));
    }

    const screens::DetailRow rows[] = {
        {"HA REST", home_assistant_rest_state_text(console_state, config)},
        {"HA HOST", config.home_assistant_host[0] != '\0' ? config.home_assistant_host.data() : "-"},
        {"WX FETCH", screens::weather_fetch_state_text(console_state.home_assistant_status.weather_state)},
        {"WX HOST", console_state.home_assistant_status.weather_host[0]
                        ? console_state.home_assistant_status.weather_host.data()
                        : "-"},
        {"WX DATA", weather_data_text},
        {"HTTP", http_text},
        {"SHARES", console_state.share_data_configured ? "Configured" : "Unconfig"},
        {"SHARE DATA", share_data_text},
        {"SHARE HTTP", share_http_text},
    };

    screens::draw_compact_detail_rows(fb, rows, sizeof(rows) / sizeof(rows[0]), kStatusRowsTopY,
                                      status_row_pitch());
}

/// @brief Upper-cases a unit's name for its row label (TXT-4).
void upper_case_label(const char* name, char* out, size_t out_size)
{
    std::snprintf(out, out_size, "%s", name);
    for (size_t i = 0U; out[i] != '\0'; ++i)
    {
        out[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[i])));
    }
}

/// @brief Formats one other unit's row value: whether it is online (and for
/// how long it has not been), its firmware, and its own most serious alert.
void build_peer_value(const PeerUnit& peer, uint32_t now_ms, char* out, size_t out_size)
{
    char state[24] = {};
    if (!peer.availability_known)
    {
        std::snprintf(state, sizeof(state), "-");
    }
    else if (peer.online)
    {
        std::snprintf(state, sizeof(state), "Online");
    }
    else
    {
        char age[12] = {};
        screens::build_elapsed_time_text(now_ms - peer.offline_since_ms, age, sizeof(age));
        std::snprintf(state, sizeof(state), "Offline %s%s", age,
                      peer.offline_acknowledged ? " (accepted)" : "");
    }

    char alerts[unit_fleet::kAlertLength + 8U] = {};
    if (peer.alert_count == 0U)
    {
        std::snprintf(alerts, sizeof(alerts), "no alerts");
    }
    else if (peer.alert_count == 1U)
    {
        std::snprintf(alerts, sizeof(alerts), "%s", peer.top_alert.data());
    }
    else
    {
        std::snprintf(alerts, sizeof(alerts), "%s +%u", peer.top_alert.data(),
                      static_cast<unsigned>(peer.alert_count - 1U));
    }

    if (peer.version[0] == '\0')
    {
        std::snprintf(out, out_size, "%s", state);
    }
    else if (peer.availability_known && !peer.online)
    {
        // Its alerts are as it last reported them, so they are not shown.
        std::snprintf(out, out_size, "%s, %s", state, peer.version.data());
    }
    else
    {
        std::snprintf(out, out_size, "%s, %s, %s", state, peer.version.data(), alerts);
    }
}

/// @brief Draws the other CCUs on the broker and their state (#210): this
/// unit first, then one row per other unit, in the order they appeared.
void draw_status_units_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms)
{
    const UnitFleet& fleet = console_state.unit_fleet;
    if (!console_state.mqtt_status.configured)
    {
        screens::draw_empty_state(fb, "MQTT NOT SET", "Set it up in Settings > MQTT discovery.");
        return;
    }
    if (!fleet.listening)
    {
        screens::draw_empty_state(fb, "WAITING FOR MQTT",
                                  "The other units show once MQTT connects.");
        return;
    }
    if (fleet.count == 0U)
    {
        screens::draw_empty_state(fb, "NO OTHER UNITS",
                                  "Units on the same MQTT broker and base topic show here.");
        return;
    }

    constexpr size_t kRows = unit_fleet::kMaxPeers + 1U;
    constexpr size_t kLabelSize = unit_fleet::kNameLength + 8U;
    constexpr size_t kValueSize = 64U;
    char labels[kRows][kLabelSize] = {};
    char values[kRows][kValueSize] = {};
    screens::DetailRow rows[kRows] = {};

    const char* own_name = console_state.wifi_status.host_name[0] != '\0'
                               ? console_state.wifi_status.host_name.data()
                               : config_manager::settings().device_name.data();
    upper_case_label(own_name, labels[0], kLabelSize);
    std::snprintf(values[0], kValueSize, "This unit, %s",
                  console_state.firmware_status.version[0] != '\0'
                      ? console_state.firmware_status.version.data()
                      : "-");
    rows[0] = {labels[0], values[0]};

    size_t count = 1U;
    for (size_t i = 0U; i < fleet.count && count < kRows; ++i, ++count)
    {
        char name[kLabelSize] = {};
        unit_fleet::display_name(fleet.peers[i], name, sizeof(name));
        upper_case_label(name, labels[count], kLabelSize);
        build_peer_value(fleet.peers[i], now_ms, values[count], kValueSize);
        rows[count] = {labels[count], values[count]};
    }

    screens::draw_compact_detail_rows(fb, rows, count, kStatusRowsTopY, status_row_pitch());
}

} // namespace

void draw_status_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms)
{
    switch (console_state.active_page)
    {
    case MenuPage::StatusOverview:
        draw_status_overview_page(fb, console_state);
        break;
    case MenuPage::StatusConnectivity:
        draw_status_connectivity_page(fb, console_state);
        break;
    case MenuPage::StatusResources:
        draw_status_resources_page(fb, console_state);
        break;
    case MenuPage::StatusSensors:
        draw_status_sensors_page(fb, console_state, now_ms);
        break;
    case MenuPage::StatusIntegrations:
        draw_status_integrations_page(fb, console_state, now_ms);
        break;
    case MenuPage::StatusUnits:
        draw_status_units_page(fb, console_state, now_ms);
        break;
    default:
        break;
    }
}

namespace
{

/// @brief Top of the Tap Test graph's scale, in thousandths of g: the
/// smallest of these that holds both twice the threshold and the biggest
/// jolt shown, so the threshold line sits low enough to see what clears it.
uint16_t tap_graph_scale_milli_g(uint16_t threshold_milli_g, uint16_t peak_milli_g)
{
    constexpr std::array<uint16_t, 5> kScales = {100U, 200U, 500U, 1000U, 2000U};
    const uint32_t needed =
        std::max<uint32_t>(2U * static_cast<uint32_t>(threshold_milli_g), peak_milli_g);
    for (const uint16_t scale : kScales)
    {
        if (needed <= scale)
        {
            return scale;
        }
    }
    return kScales.back();
}

/// @brief True when the board's motion sensor was found by the last scan.
bool motion_sensor_found(const environment_sensor_manager::EnvironmentSensorStatus& sensor)
{
    return std::any_of(sensor.devices.begin(), sensor.devices.end(),
                       [](const environment_sensor_manager::EnvironmentSensorPresence& presence)
                       {
                           return presence.device ==
                                      environment_sensor_manager::EnvironmentSensorDevice::Icm20948 &&
                                  presence.detected;
                       });
}

} // namespace

void draw_tap_test_page(uint8_t* fb, const ConsoleState& console_state, uint32_t /*now_ms*/)
{
    const environment_sensor_manager::EnvironmentSensorStatus& sensor =
        console_state.environment_sensor_status;
    const environment_sensor_manager::TapTrace& trace = console_state.tap_trace;
    if (!trace.active)
    {
        if (!sensor.enabled || !motion_sensor_found(sensor))
        {
            screens::draw_empty_state(fb, "NO MOTION SENSOR", "Details in Status > Sensors");
        }
        else if (sensor.tap_error != 0)
        {
            screens::draw_empty_state(fb, "MOTION SENSOR FAULT", "Details in Status > Sensors");
        }
        else
        {
            screens::draw_empty_state(fb, "WAITING FOR SENSOR", "The graph starts in a moment");
        }
        return;
    }

    uint16_t peak_milli_g = 0U;
    for (size_t i = 0U; i < trace.point_count; ++i)
    {
        peak_milli_g = std::max(peak_milli_g, trace.peak_milli_g[i]);
    }
    const uint16_t threshold = console_state.tap_test_threshold_milli_g;
    const uint16_t scale = tap_graph_scale_milli_g(threshold, peak_milli_g);

    // The graph and its caption fill softkey rows 1 and 2, whose keys are
    // blank, and end above the row 3 labels (PAGE-6, SCR-5).
    constexpr TextStyle kCaptionStyle = TextStyle::Annotation;
    constexpr int kLabelClearance = 4;
    const int kPlotHeight =
        ui_layout::softkey_two_line_label_top_y(2, TextStyle::Softkey) - kLabelClearance -
        text_styles::line_height(kCaptionStyle) - screens::history_graph_caption_y(0);
    char maximum_text[12] = {};
    tap_to_wake::format(scale, maximum_text, sizeof(maximum_text));
    char middle_text[12] = {};
    tap_to_wake::format(static_cast<uint16_t>(scale / 2U), middle_text, sizeof(middle_text));
    const screens::GraphPlotArea area = screens::draw_history_graph_frame(
        fb, kPlotHeight, {maximum_text, middle_text, "0", "10S AGO", "NOW"});

    // One bar per 125 ms, the newest at the right edge.
    const int kPoints = static_cast<int>(environment_sensor_manager::kTapTracePointCount);
    const int kFirst = kPoints - static_cast<int>(trace.point_count);
    const int kBottomY = screens::graph_plot_y(area, 0, 0, scale);
    for (size_t i = 0U; i < trace.point_count; ++i)
    {
        const int x = screens::graph_plot_x(area, kFirst + static_cast<int>(i), kPoints);
        const int y = screens::graph_plot_y(area, trace.peak_milli_g[i], 0, scale);
        framebuffer::draw_line(fb, x, kBottomY, x, y, true);
    }

    // The threshold being tried, dashed so a bar crossing it stays visible.
    constexpr int kDashLength = 3;
    const int kThresholdY = screens::graph_plot_y(area, threshold, 0, scale);
    const int kPlotLeftX = area.x + area.inset;
    const int kPlotRightX = area.x + area.width - 1 - area.inset;
    for (int x = kPlotLeftX; x <= kPlotRightX; x += 2 * kDashLength)
    {
        framebuffer::draw_hline(fb, x, std::min(x + kDashLength - 1, kPlotRightX), kThresholdY,
                                true);
    }

    char peak_text[12] = {};
    tap_to_wake::format(peak_milli_g, peak_text, sizeof(peak_text));
    char caption[40] = {};
    std::snprintf(caption, sizeof(caption), "Peak %s   Taps %u", peak_milli_g == 0U ? "0g" : peak_text,
                  static_cast<unsigned>(trace.tap_count));
    screens::draw_text(fb, area.x, screens::history_graph_caption_y(kPlotHeight), caption,
                       kCaptionStyle);
}

} // namespace status_screens

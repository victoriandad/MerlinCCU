#pragma once

#include "config_manager.h"
#include "console_model.h"
#include "input.h"
#include "mqtt_commands.h"
#include "pinter_sync.h"

namespace console_controller
{

/// @brief Initializes the front-panel state model.
void init();

/// @brief Returns the current logical front-panel state.
const ConsoleState& state();

/// @brief Applies persisted runtime preferences to the visible console state.
bool apply_runtime_config(const RuntimeConfig& settings);

/// @brief Overwrites Pinter vessel state with previously persisted data.
/// @details Meant to be called once during startup, before the first frame is
/// drawn, so unlike apply_runtime_config() there is no redraw signalling here.
void apply_persisted_pinters(const std::array<PinterStatus, kPinterCount>& pinters,
                             const PinterSyncStamp& stamp, int8_t outhouse_offset_celsius = 0);

/// @brief Adopts the household's Pinter list from another panel when it is
/// newer (#235), and redraws if it changed anything.
/// @details Main loop only: the list is saved on the next flush.
bool apply_shared_pinters(const pinter_sync::Shared& shared);

/// @brief Persists Pinter state to flash if a Pinter event since the last
/// call left a save pending.
/// @details Must be called from a point in the main loop that is not nested
/// inside network request handling: the underlying flash write disables all
/// interrupts for its duration, and doing that while a web request is still
/// on the call stack has caused visible multi-second UI stalls in practice.
/// `now_utc` stamps a change made on this panel (0 without a synced clock).
bool flush_pending_pinter_save(uint32_t now_utc = 0U);

/// @brief Requests a menu redraw after an out-of-band state change.
/// @details This is used by flows such as the embedded web server where the
/// shared configuration can change outside the button-driven menu loop.
void request_redraw();

/// @brief Returns and clears any pending redraw request.
bool consume_redraw_request();

/// @brief Records user activity that originated outside the hardware input scanner.
/// @details Browser preview key presses use this so the main loop can wake or
/// defer the screensaver through the same activity path as physical keys.
void request_user_activity();

/// @brief Returns and clears any pending out-of-band user activity request.
bool consume_user_activity_request();

/// @brief Returns and clears a Home Assistant request to start the screen
/// saver (#150). The main loop owns the screen saver.
bool consume_screen_saver_request();

/// @brief The main loop reports whether the screen saver is showing.
void set_screen_saver_active(bool active);

/// @brief Whether the screen saver is showing, for MQTT state.
bool screen_saver_active();

/// @brief "none", "active" or "acknowledged" for Home Assistant's message.
const char* ha_message_state();

/// @brief Takes the oldest HA key press waiting for MQTT (#151).
std::optional<ButtonId> pop_ha_key_press();

/// @brief Applies a Controls list or press result from Home Assistant (#152).
/// @return true when the Controls page changed.
bool apply_home_controls(home_controls::Topic topic, const char* json);

/// @brief Takes a Controls key press waiting to go to HA as its MQTT payload.
/// @return false when there is none.
bool take_home_control_press(char* out, size_t out_size);

/// @brief Tells the Controls page whether HA can be reached, and times out a
/// press HA has not answered. Called every main-loop pass by mqtt_manager.
/// @return true when the Controls page changed.
bool update_home_controls(bool link_up, uint32_t now_ms);

/// @brief Applies one checked Home Assistant command (#150) to the UI state.
/// @return true when it was applied.
bool apply_mqtt_command(const mqtt_commands::Command& command);

/// @brief Copies the latest Wi-Fi status into the logical front-panel state.
bool set_wifi_status(const WifiStatus& wifi_status);

/// @brief Copies the latest time status into the logical front-panel state.
bool set_time_status(const TimeStatus& time_status);

/// @brief Copies the latest Home Assistant status into the logical front-panel state.
bool set_home_assistant_status(const HomeAssistantStatus& home_assistant_status);

/// @brief Copies the latest official weather warnings into the logical front-panel state.
bool set_weather_warnings(const WeatherWarnings& weather_warnings);

/// @brief Copies the latest MQTT status into the logical front-panel state.
bool set_mqtt_status(const MqttStatus& mqtt_status);

/// @brief Copies the latest view of the other units into the logical
/// front-panel state (#210).
bool set_unit_fleet(const UnitFleet& unit_fleet);

/// @brief Copies the latest share market-data snapshot into the UI state.
bool set_share_market_status(const ShareMarketStatus& share_market_status);

/// @brief Copies the latest environment sensor discovery snapshot into the UI state.
bool set_environment_sensor_status(
    const environment_sensor_manager::EnvironmentSensorStatus& environment_sensor_status);

/// @brief Copies what the motion sensor felt during a Tap Test (#223) into
/// the UI state.
/// @return True when the graph or its counts changed.
bool set_tap_trace(const environment_sensor_manager::TapTrace& trace);

/// @brief Copies the latest raw keypad monitor snapshot into the UI state.
bool set_keypad_monitor_status(const KeypadMonitorStatus& keypad_status);

/// @brief Copies foreground main-loop load telemetry into the UI state.
bool set_main_loop_load_status(const MainLoopLoadStatus& status);

/// @brief Copies live newlib heap usage telemetry into the UI state.
bool set_heap_status(const HeapStatus& status);

/// @brief Takes the debounced alerts' one-second sample: syncs the alerts
/// with one sample due (alert_controller::mark_sample_due()).
/// @details Called once a second by the main loop, so a lost connection is
/// raised after its grace period even when nothing else changes, and the
/// lamps follow: an alert raised with no key pressed lights ALRT.
void sample_alerts();

/// @brief Copies worst-case core-0 stack headroom telemetry into the UI state.
bool set_stack_status(const StackStatus& status);

/// @brief Copies the last reset reason and uptime into the UI state (#155).
bool set_boot_status(const BootStatus& status);

/// @brief Copies the running firmware slot and update outcome into the UI state.
bool set_firmware_status(const FirmwareStatus& status);

/// @brief Updates the panel scanout timing telemetry snapshot.
bool set_display_timing_status(const DisplayTimingStatus& status);

/// @brief Overrides the displayed text for one softkey using controller-owned storage.
/// @details Pass `nullptr` or an empty string to clear the override and restore
/// the page-default label. Rendering will wrap to two lines when needed and
/// truncate any content that would exceed two lines on screen.
bool set_softkey_label(SoftKeyId key, const char* label);

/// @brief Scheduling data for one selectable Pinter brew pack.
struct PinterBrewTiming
{
    const char* name;
    uint8_t recommended_brewing_days;
    uint8_t recommended_conditioning_days;
    uint8_t minimum_brewing_days;
    uint8_t minimum_conditioning_days;
    uint8_t optional_cold_crashing_days;
};

/// @brief Returns timing metadata for a Pinter brew-pack catalogue index.
const PinterBrewTiming& pinter_brew_timing(uint8_t brew_index);

/// @brief Applies one button event to the logical front-panel state.
/// @details For now this is a pure software state machine. It does not require
/// the keypad hardware to exist yet.
bool handle_button_event(const ButtonEvent& event);

/// @brief Cycles test lamp state for web-preview testing when TEST key wiring is absent.
bool cycle_test_lamp_preview();

/// @brief Opens the live alert list page.
bool open_alert_page();

} // namespace console_controller

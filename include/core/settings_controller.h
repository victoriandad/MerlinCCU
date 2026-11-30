#pragma once

#include <cstdint>

#include "console_model.h"
#include "input.h"

struct RuntimeConfig;

/// @brief Settings route handling and softkey-caption formatting, split out
/// of console_controller.cpp -- issue #44 (staged, following the
/// pinter_controller.h/alert_controller.h/calendar_controller.h precedent).
/// @details Every function here takes the console's ConsoleState explicitly
/// (where it needs one) rather than reaching for a hidden global, matching
/// the pattern already used by the display split (issue #45). A few small
/// state toggles that aren't strictly "Settings" (share-slot selection) are
/// bundled in here too: none of them warranted a module of their own, and
/// they share this module's shape --
/// a small state mutation plus an optional softkey caption.
namespace settings_controller
{

/// @brief Static metadata for one selectable weather source.
struct WeatherSourceDefinition
{
    WeatherSource source;
    const char* selection_label;
    const char* option_label;
};

/// @brief Static metadata for one selectable time-zone preset.
struct TimeZoneDefinition
{
    TimeZoneSelection zone;
    const char* selection_label;
    const char* option_label;
};

/// @brief Static metadata for one selectable screen saver.
struct ScreenSaverDefinition
{
    ScreenSaverSelection selection;
    const char* selection_label;
    const char* option_label;
};

/// @brief Returns a short on/off label for selection-style softkeys.
const char* enabled_selection_text(bool enabled);

/// @brief Returns whether a saved secret has a non-empty persisted value.
const char* secret_selection_text(bool present);

/// @brief Returns the operator-facing identity label used on the settings menu.
const char* device_identity_selection_text();

/// @brief Formats a numeric port for bracketed softkey labels.
const char* port_selection_text(SoftKeyId key, uint16_t port);


/// @brief Decodes the currently observed matrix closure set into one key legend.
const char* decoded_pressed_key(const KeypadMonitorStatus& keypad_status);

/// @brief Returns the static metadata for one selectable weather source.
const WeatherSourceDefinition& weather_source_definition(WeatherSource source);

/// @brief Returns the static metadata for one selectable time-zone preset.
const TimeZoneDefinition& time_zone_definition(TimeZoneSelection zone);

/// @brief Returns the static metadata for one selectable screen saver.
const ScreenSaverDefinition& screen_saver_definition(ScreenSaverSelection selection);

/// @brief Returns the time zone shown in `slot` (0-7) of the current Time
/// Zone list page, or nullptr past the end of the list.
/// @details The list order is fixed (west to east), so a zone keeps the same
/// key position whichever zone is selected (NAV-11).
const TimeZoneDefinition* time_zone_for_slot(const ConsoleState& console_state, uint8_t slot);

/// @brief Returns the Time Zone list page that contains the current zone.
uint8_t time_zone_page_of_current(const ConsoleState& console_state);

/// @brief Returns the configured or connected Wi-Fi name for the settings menu.
const char* wifi_selection_text(const ConsoleState& console_state);

/// @brief Returns the currently selected weather-source label for menu softkeys.
const char* weather_source_selection_text(const ConsoleState& console_state);

/// @brief Returns the currently selected weather period label for menu softkeys.
const char* weather_period_selection_text(const ConsoleState& console_state);

/// @brief Returns the mixed-case name of one share history period, such
/// as "All-time".
const char* share_period_name(SharePeriod period);

/// @brief Returns the currently selected share history period label.
const char* share_period_selection_text(const ConsoleState& console_state);

/// @brief Returns the currently selected screen-saver label for menu softkeys.
const char* screen_saver_selection_text(const ConsoleState& console_state);

/// @brief Returns the currently selected time-zone label for menu softkeys.
const char* time_zone_selection_text(const ConsoleState& console_state);

/// @brief Returns the saved location as `N50 13.80' W002 23.40'`, or empty
/// when none is set.
const char* location_selection_text();

/// @brief Returns a Home Assistant entity id without its domain, e.g.
/// `forecast_home` for `weather.forecast_home`.
/// @details The key's caption already says what kind of entity it is, and
/// the domain would push most ids past one 8x12 line (#115, #181).
const char* entity_selection_text(const char* entity_id);

/// @brief Returns the currently configured screen-saver timeout label.
const char* screen_saver_timeout_selection_text(const ConsoleState& console_state);

/// @brief Updates the selected weather source when a new provider is chosen.
bool select_weather_source(WeatherSource source);

/// @brief Gives each text style the font stored for it (#123).
/// @return True when any style's font changed, so the screen needs redrawing.
bool apply_font_choices(const RuntimeConfig& settings);

/// @brief The Fonts key's value: "Default", or "Custom" once any style differs.
const char* fonts_selection_text();

/// @brief Fonts page: one select key per text style, then ALL DEFAULTS.
void build_font_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);

/// @brief Font options page: the four faces for the chosen style.
void build_font_options_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);

/// @brief Opens the font options for the style in key `slot` of the current
/// Fonts page.
bool select_font_style_slot(ConsoleState& console_state, uint8_t slot);

/// @brief Saves font `face` for the style being changed; it shows at once.
bool select_font_face(const ConsoleState& console_state, uint8_t face);

/// @brief Saves every style back to its default font.
bool reset_font_choices();

/// @brief Advances the active weather page range without touching persisted config.
bool cycle_weather_period(ConsoleState& console_state);

/// @brief Advances the active share detail period without touching persisted config.
bool cycle_share_period(ConsoleState& console_state);

/// @brief Opens the requested share detail page from the current watchlist.
bool select_share_slot(ConsoleState& console_state, uint8_t slot);

/// @brief Selects the time zone shown in `slot` (0-7) of the current list page.
bool select_time_zone_slot(ConsoleState& console_state, uint8_t slot);

/// @brief Updates the selected screen saver when the user chooses a new stub.
bool select_screen_saver(ScreenSaverSelection selection);

/// @brief Stores `milli_g` as this unit's tap-to-wake threshold (#223).
/// @return True when it was saved.
bool save_tap_threshold(uint16_t milli_g);

/// @brief Toggles whether the local web configuration server may run.
bool toggle_remote_config_enabled();

/// @brief Toggles the Home Assistant REST integration enable flag.
bool toggle_home_assistant_enabled();

/// @brief Removes the web config PIN (#158), from the front panel only.
bool clear_web_pin();

/// @brief Toggles the MQTT discovery integration enable flag.
bool toggle_mqtt_enabled();

/// @brief Leaves the timeout scratchpad and restores normal page navigation.
bool stop_timeout_editing(ConsoleState& console_state);

/// @brief Enters the timeout scratchpad using the currently saved timeout.
bool start_timeout_editing(ConsoleState& console_state);

/// @brief Handles digit-only timeout entry while the scratchpad is visible.
bool handle_timeout_edit_event(ConsoleState& console_state, const ButtonEvent& event);

/// @brief Persists the scratchpad timeout value when the user presses Enter.
bool confirm_timeout_edit(ConsoleState& console_state);

/// @name Page hooks and softkey maps (page_table.h)
/// @{
/// @brief Settings always opens on its first section page.
void enter_settings(ConsoleState& console_state);
/// @brief Time Zone opens on the list page holding the current zone.
void enter_time_zone_settings(ConsoleState& console_state);
void build_weather_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_shares_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_share_detail_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_settings_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_device_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_wifi_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_home_assistant_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_mqtt_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_screen_saver_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_screen_saver_options_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_weather_sources_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
void build_time_zone_softkeys(ConsoleState& console_state, SoftKeyMap& softkeys);
/// @}

} // namespace settings_controller

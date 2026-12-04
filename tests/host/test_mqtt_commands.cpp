#include "mqtt_commands.h"

#include <cstring>
#include <string>

#include "alert_controller.h"
#include "config_manager.h"
#include "console_controller.h"
#include "test_framework.h"

namespace
{

using mqtt_commands::Target;

constexpr std::string_view kPrefix = "merlinccu/28cdc11a896c";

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

HOST_TEST(mqtt_command_topics_map_to_targets)
{
    EXPECT_TRUE(mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/page/set", kPrefix) ==
                Target::Page);
    EXPECT_TRUE(mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/alert_lamp/set", kPrefix) ==
                Target::AlertLamp);
    EXPECT_TRUE(mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/message/set", kPrefix) ==
                Target::Message);
    // Wrong unit, wrong suffix, unknown or nested slug.
    EXPECT_FALSE(
        mqtt_commands::target_for_topic("merlinccu/aaaaaaaaaaaa/page/set", kPrefix).has_value());
    EXPECT_FALSE(
        mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/page/state", kPrefix).has_value());
    EXPECT_FALSE(
        mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/oven/set", kPrefix).has_value());
    EXPECT_FALSE(
        mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/x/page/set", kPrefix).has_value());
    EXPECT_FALSE(
        mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/set", kPrefix).has_value());
}

HOST_TEST(mqtt_select_commands_accept_only_their_options)
{
    auto lamp = mqtt_commands::parse(Target::AlertLamp, "flash_fast");
    EXPECT_TRUE(lamp.has_value());
    EXPECT_TRUE(static_cast<LampOverride>(lamp->value) == LampOverride::FlashFast);
    EXPECT_TRUE(mqtt_commands::parse(Target::TestLamp, " auto\n").has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::AlertLamp, "blink").has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::AlertLamp, "").has_value());

    auto brightness = mqtt_commands::parse(Target::PanelBrightness, "medium");
    EXPECT_TRUE(brightness.has_value());
    EXPECT_TRUE(static_cast<BrightnessLevel>(brightness->value) == BrightnessLevel::Medium);

    auto page = mqtt_commands::parse(Target::Page, "weather");
    EXPECT_TRUE(page.has_value());
    EXPECT_TRUE(mqtt_commands::page_for(page->value) == MenuPage::Weather);
    EXPECT_FALSE(mqtt_commands::parse(Target::Page, "settings").has_value());

    EXPECT_TRUE(mqtt_commands::parse(Target::Display, "screen_saver").has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::Display, "off").has_value());
}

HOST_TEST(mqtt_option_names_round_trip)
{
    for (uint8_t i = 0U; i < 5U; ++i)
    {
        const char* name = mqtt_commands::option_name(Target::AlertLamp, i);
        EXPECT_TRUE(name != nullptr);
        EXPECT_TRUE(mqtt_commands::parse(Target::AlertLamp, name)->value == i);
    }
    EXPECT_TRUE(mqtt_commands::option_name(Target::AlertLamp, 5U) == nullptr);
    EXPECT_TRUE(mqtt_commands::page_option(MenuPage::Shares).has_value());
    EXPECT_FALSE(mqtt_commands::page_option(MenuPage::WifiSettings).has_value());
}

HOST_TEST(mqtt_message_takes_plain_text_or_json)
{
    auto plain = mqtt_commands::parse(Target::Message, "Washing is done");
    EXPECT_TRUE(plain.has_value());
    EXPECT_TRUE(std::strcmp(plain->message.text.data(), "Washing is done") == 0);
    EXPECT_TRUE(plain->message.severity == AlertSeverity::Message);

    auto json = mqtt_commands::parse(
        Target::Message,
        R"({"title":"Doorbell","message":"Someone is at the door","severity":"alert"})");
    EXPECT_TRUE(json.has_value());
    EXPECT_TRUE(std::strcmp(json->message.title.data(), "Doorbell") == 0);
    EXPECT_TRUE(std::strcmp(json->message.text.data(), "Someone is at the door") == 0);
    EXPECT_TRUE(json->message.severity == AlertSeverity::Alert);

    // Empty text clears the message.
    auto clear = mqtt_commands::parse(Target::Message, "");
    EXPECT_TRUE(clear.has_value());
    EXPECT_TRUE(clear->message.text[0] == '\0');

    EXPECT_FALSE(mqtt_commands::parse(Target::Message, R"({"title":"No text"})").has_value());
    EXPECT_FALSE(
        mqtt_commands::parse(Target::Message, R"({"message":"x","severity":"panic"})").has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::Message, std::string(301U, 'a')).has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::Message,
                                      R"({"title":"An overly long message title","message":"x"})")
                     .has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::Message, std::string(600U, 'a')).has_value());
}

HOST_TEST(mqtt_commands_drive_lamps_pages_and_messages)
{
    console_controller::init();
    alert_controller::reset();

    auto lamp = mqtt_commands::parse(Target::TestLamp, "on");
    EXPECT_TRUE(console_controller::apply_mqtt_command(*lamp));
    EXPECT_TRUE(console_controller::state().lamps[static_cast<size_t>(LampId::TestLamp)] ==
                LampMode::On);
    auto lamp_auto = mqtt_commands::parse(Target::TestLamp, "auto");
    EXPECT_TRUE(console_controller::apply_mqtt_command(*lamp_auto));
    EXPECT_TRUE(console_controller::state().lamps[static_cast<size_t>(LampId::TestLamp)] ==
                LampMode::Off);

    auto page = mqtt_commands::parse(Target::Page, "shares");
    EXPECT_TRUE(console_controller::apply_mqtt_command(*page));
    EXPECT_TRUE(console_controller::state().active_page == MenuPage::Shares);

    EXPECT_TRUE(std::strcmp(console_controller::ha_message_state(), "none") == 0);
    auto message = mqtt_commands::parse(Target::Message,
                                        R"({"title":"Washing","message":"Machine finished"})");
    EXPECT_TRUE(console_controller::apply_mqtt_command(*message));
    EXPECT_TRUE(has_alert(console_controller::state(), AlertCode::HomeAssistantMessage));
    EXPECT_TRUE(std::strcmp(console_controller::ha_message_state(), "active") == 0);

    // Accepting it on the panel is reported back as acknowledged.
    ConsoleState& state = const_cast<ConsoleState&>(console_controller::state());
    for (uint8_t i = 0U; i < state.alert_count; ++i)
    {
        if (state.active_alerts[i].code == static_cast<uint8_t>(AlertCode::HomeAssistantMessage))
        {
            EXPECT_TRUE(std::strcmp(state.active_alerts[i].summary.data(), "WASHING") == 0);
            alert_controller::accept_alert(state, i);
            break;
        }
    }
    EXPECT_TRUE(std::strcmp(console_controller::ha_message_state(), "acknowledged") == 0);

    // A new message shows again.
    EXPECT_TRUE(console_controller::apply_mqtt_command(*message));
    EXPECT_TRUE(has_alert(console_controller::state(), AlertCode::HomeAssistantMessage));
    EXPECT_TRUE(std::strcmp(console_controller::ha_message_state(), "active") == 0);

    auto clear = mqtt_commands::parse(Target::Message, "");
    EXPECT_TRUE(console_controller::apply_mqtt_command(*clear));
    EXPECT_FALSE(has_alert(console_controller::state(), AlertCode::HomeAssistantMessage));
    EXPECT_TRUE(std::strcmp(console_controller::ha_message_state(), "none") == 0);

    auto home = mqtt_commands::parse(Target::Page, "home");
    (void)console_controller::apply_mqtt_command(*home);
}

HOST_TEST(mqtt_web_config_turns_the_panels_web_page_on_and_off)
{
    // HA's way back in when the panel's REMOTE CONFIG was turned off and
    // nobody can reach its keys.
    EXPECT_TRUE(mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/web_config/set", kPrefix) ==
                Target::WebConfig);
    EXPECT_FALSE(mqtt_commands::parse(Target::WebConfig, "on").has_value());
    console_controller::init();
    const bool saved = config_manager::settings().remote_config_enabled;

    auto off = mqtt_commands::parse(Target::WebConfig, "disabled");
    EXPECT_TRUE(off.has_value());
    (void)console_controller::apply_mqtt_command(*off);
    EXPECT_FALSE(config_manager::settings().remote_config_enabled);

    auto on = mqtt_commands::parse(Target::WebConfig, "enabled");
    (void)console_controller::apply_mqtt_command(*on);
    EXPECT_TRUE(config_manager::settings().remote_config_enabled);
    // Already on: nothing changes.
    (void)console_controller::apply_mqtt_command(*on);
    EXPECT_TRUE(config_manager::settings().remote_config_enabled);
    EXPECT_TRUE(std::string(mqtt_commands::option_name(Target::WebConfig, 1U)) == "enabled");

    if (!saved)
    {
        (void)console_controller::apply_mqtt_command(*off);
    }
}

HOST_TEST(mqtt_outhouse_offset_sets_the_households_offset)
{
    EXPECT_TRUE(mqtt_commands::target_for_topic("merlinccu/28cdc11a896c/outhouse_offset/set",
                                                kPrefix) == Target::OuthouseOffset);
    EXPECT_FALSE(mqtt_commands::parse(Target::OuthouseOffset, "+11 C").has_value());
    EXPECT_FALSE(mqtt_commands::parse(Target::OuthouseOffset, "2").has_value());
    console_controller::init();

    auto warmer = mqtt_commands::parse(Target::OuthouseOffset, "+2 C");
    EXPECT_TRUE(warmer.has_value());
    (void)console_controller::apply_mqtt_command(*warmer);
    EXPECT_EQ(console_controller::state().outhouse_offset_celsius, 2);
    auto colder = mqtt_commands::parse(Target::OuthouseOffset, "-5 C");
    (void)console_controller::apply_mqtt_command(*colder);
    EXPECT_EQ(console_controller::state().outhouse_offset_celsius, -5);

    // Every option round-trips, and the JSON lists the same names.
    const std::string options = mqtt_commands::options_json(Target::OuthouseOffset);
    for (int celsius = kMinOuthouseOffsetCelsius; celsius <= kMaxOuthouseOffsetCelsius; ++celsius)
    {
        const uint8_t value = mqtt_commands::outhouse_offset_option(static_cast<int8_t>(celsius));
        EXPECT_EQ(mqtt_commands::outhouse_offset_celsius(value), celsius);
        const char* name = mqtt_commands::option_name(Target::OuthouseOffset, value);
        EXPECT_TRUE(options.find(std::string("\"") + name + "\"") != std::string::npos);
    }

    auto zero = mqtt_commands::parse(Target::OuthouseOffset, "0 C");
    (void)console_controller::apply_mqtt_command(*zero);
}

namespace
{

LampMode lamp(LampId id)
{
    return console_controller::state().lamps[static_cast<size_t>(id)];
}

/// @brief Starts from a lit key backlight and no alerts; earlier tests may
/// have left either changed.
void reset_lamps()
{
    console_controller::init();
    alert_controller::reset();
    auto lit = mqtt_commands::parse(Target::KeyBacklight, "medium");
    (void)console_controller::apply_mqtt_command(*lit);
    auto automatic = mqtt_commands::parse(Target::AlertLamp, "auto");
    (void)console_controller::apply_mqtt_command(*automatic);
}

/// @brief Raises (or, with empty text, clears) HA's message at a severity.
void send_message(const char* json)
{
    auto message = mqtt_commands::parse(Target::Message, json);
    EXPECT_TRUE(message.has_value());
    (void)console_controller::apply_mqtt_command(*message);
}

} // namespace

HOST_TEST(alert_lamp_pattern_follows_the_severity)
{
    // Steady for a Message, slow for a Warning, fast for an Alert (#233).
    console_controller::init();
    alert_controller::reset();
    send_message(R"({"message":"x","severity":"message"})");
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::On);
    send_message(R"({"message":"x","severity":"warning"})");
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::FlashSlow);
    send_message(R"({"message":"x","severity":"alert"})");
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::FlashFast);
    send_message("");
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::Off);
    alert_controller::reset();
}

HOST_TEST(an_alert_flashes_the_key_backlight_until_seen)
{
    reset_lamps();
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::On);
    send_message(R"({"message":"x","severity":"warning"})");
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::On);
    send_message(R"({"message":"x","severity":"alert"})");
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::FlashFast);

    // Opening the alert list quiets it, as it does the ALRT lamp.
    (void)console_controller::handle_button_event({ButtonId::Alert, ButtonEventType::Pressed});
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::On);
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::Off);
    send_message("");
    alert_controller::reset();
}

HOST_TEST(key_backlight_stays_still_when_off_or_held_by_home_assistant)
{
    reset_lamps();
    send_message(R"({"message":"x","severity":"alert"})");
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::FlashFast);

    // HA holding the ALRT lamp (a quiet night) keeps the keys still.
    auto quiet = mqtt_commands::parse(Target::AlertLamp, "off");
    (void)console_controller::apply_mqtt_command(*quiet);
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::On);
    auto automatic = mqtt_commands::parse(Target::AlertLamp, "auto");
    (void)console_controller::apply_mqtt_command(*automatic);
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::FlashFast);

    // A backlight set Off stays dark.
    auto dark = mqtt_commands::parse(Target::KeyBacklight, "off");
    (void)console_controller::apply_mqtt_command(*dark);
    EXPECT_TRUE(lamp(LampId::KeyBacklight) == LampMode::Off);
    EXPECT_TRUE(lamp(LampId::AlertLamp) == LampMode::FlashFast);

    auto bright = mqtt_commands::parse(Target::KeyBacklight, "high");
    (void)console_controller::apply_mqtt_command(*bright);
    send_message("");
    alert_controller::reset();
    console_controller::init();
}

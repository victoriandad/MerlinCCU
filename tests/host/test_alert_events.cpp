#include "alert_events.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "alert_controller.h"
#include "test_framework.h"

namespace
{

alert_events::Event make_event(AlertCode code, alert_events::Kind kind, const char* summary)
{
    alert_events::Event event;
    event.code = code;
    event.kind = kind;
    event.severity = AlertSeverity::Alert;
    event.count = 1U;
    std::snprintf(event.summary.data(), event.summary.size(), "%s", summary);
    return event;
}

/// @brief Drains the controller's queue, returning the events in order.
std::string drain_kinds()
{
    std::string kinds;
    while (const std::optional<alert_events::Event> event = alert_controller::pop_event())
    {
        kinds += std::string(alert_events::kind_name(event->kind)) + ":" +
                 alert_events::code_slug(event->code) + ";";
    }
    return kinds;
}

} // namespace

HOST_TEST(alert_event_payload_starts_with_the_event_type_and_escapes_text)
{
    alert_events::Context context;
    context.unit = "merlinccu1";
    context.detail = "Frost: -2 C.\nSay \"bring them in\".";
    context.shared = true;
    char out[512] = {};
    EXPECT_TRUE(alert_events::format(
        make_event(AlertCode::PinterColdCrashWeather, alert_events::Kind::Raised, "PINTER FROST"),
        context, out, sizeof(out)));
    EXPECT_TRUE(std::string(out) ==
                "{\"event_type\":\"raised\",\"unit\":\"merlinccu1\","
                "\"code\":\"pinter_cold_crash_weather\",\"summary\":\"PINTER FROST\","
                "\"severity\":\"alert\",\"count\":1,\"shared\":true,\"at_start\":false,"
                "\"detail\":\"Frost: -2 C.\\nSay \\\"bring them in\\\".\"}");
}

HOST_TEST(alert_event_payload_shortens_a_long_detail_but_stays_valid)
{
    std::string detail(400U, 'x');
    alert_events::Context context;
    context.unit = "merlinccu1";
    context.detail = detail.c_str();
    char out[256] = {};
    EXPECT_TRUE(alert_events::format(
        make_event(AlertCode::StackLow, alert_events::Kind::Raised, "STACK LOW"), context, out,
        sizeof(out)));
    const std::string text(out);
    EXPECT_TRUE(text.size() < sizeof(out));
    EXPECT_TRUE(text.substr(text.size() - 2U) == "\"}");

    char tiny[40] = {};
    EXPECT_FALSE(alert_events::format(
        make_event(AlertCode::StackLow, alert_events::Kind::Raised, "STACK LOW"), context, tiny,
        sizeof(tiny)));
}

HOST_TEST(alert_event_queue_keeps_order_and_drops_the_oldest_when_full)
{
    alert_events::Queue queue;
    for (size_t i = 0U; i < alert_events::Queue::kCapacity + 2U; ++i)
    {
        alert_events::Event event = make_event(AlertCode::StackLow, alert_events::Kind::Raised, "");
        event.count = static_cast<uint8_t>(i);
        queue.push(event);
    }
    EXPECT_EQ(queue.size(), alert_events::Queue::kCapacity);
    EXPECT_EQ(queue.pop()->count, 2U);
    queue.clear();
    EXPECT_FALSE(queue.pop().has_value());
}

HOST_TEST(alert_event_codes_all_have_a_slug)
{
    for (size_t i = 0U; i < kAlertCodeCount; ++i)
    {
        EXPECT_TRUE(std::strcmp(alert_events::code_slug(static_cast<AlertCode>(i)), "unknown") != 0);
    }
    EXPECT_TRUE(alert_events::household(AlertCode::PinterColdCrashWeather));
    EXPECT_TRUE(alert_events::household(AlertCode::OfficialWeatherWarning));
    EXPECT_FALSE(alert_events::household(AlertCode::StackLow));
}

HOST_TEST(alert_controller_queues_raised_accepted_and_cleared)
{
    alert_controller::reset();
    ConsoleState state = {};
    state.firmware_status.valid = true;
    state.firmware_status.rolled_back = true;
    alert_controller::sync(state);
    EXPECT_TRUE(drain_kinds().find("raised:firmware_update_rolled_back;") != std::string::npos);

    // Still active: a second sync sends nothing more.
    alert_controller::sync(state);
    EXPECT_TRUE(drain_kinds().find("firmware_update_rolled_back") == std::string::npos);

    int index = -1;
    for (uint8_t i = 0U; i < state.alert_count; ++i)
    {
        if (state.active_alerts[i].code == static_cast<uint8_t>(AlertCode::FirmwareUpdateRolledBack))
        {
            index = i;
        }
    }
    EXPECT_TRUE(index >= 0);
    alert_controller::accept_alert(state, static_cast<uint8_t>(index));
    EXPECT_TRUE(drain_kinds().find("accepted:firmware_update_rolled_back;") != std::string::npos);

    state.firmware_status.rolled_back = false;
    alert_controller::sync(state);
    // Accepted alerts are no longer listed, so clearing sends nothing.
    EXPECT_TRUE(drain_kinds().find("cleared:firmware_update_rolled_back") == std::string::npos);

    state.firmware_status.valid = true;
    state.firmware_status.rolled_back = true;
    alert_controller::sync(state);
    (void)drain_kinds();
    state.firmware_status.rolled_back = false;
    alert_controller::sync(state);
    EXPECT_TRUE(drain_kinds().find("cleared:firmware_update_rolled_back;") != std::string::npos);
}

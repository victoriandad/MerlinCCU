#include "alert_events.h"

#include <cstdio>
#include <cstring>

namespace alert_events
{

namespace
{

/// @brief Appends `text` JSON-escaped, stopping (cleanly, never mid-escape)
/// when fewer than `reserve` bytes would be left.
size_t append_escaped(char* out, size_t out_size, size_t used, const char* text, size_t reserve)
{
    for (const char* c = text; *c != '\0'; ++c)
    {
        char escaped[8] = {};
        const auto byte = static_cast<unsigned char>(*c);
        if (*c == '"' || *c == '\\')
        {
            escaped[0] = '\\';
            escaped[1] = *c;
        }
        else if (*c == '\n')
        {
            std::memcpy(escaped, "\\n", 3U);
        }
        else if (byte < 0x20U)
        {
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(byte));
        }
        else
        {
            escaped[0] = *c;
        }
        const size_t length = std::strlen(escaped);
        if (used + length + reserve >= out_size)
        {
            break;
        }
        std::memcpy(out + used, escaped, length);
        used += length;
    }
    out[used] = '\0';
    return used;
}

} // namespace

void Queue::push(const Event& event)
{
    if (count_ == kCapacity)
    {
        head_ = (head_ + 1U) % kCapacity;
        --count_;
    }
    events_[(head_ + count_) % kCapacity] = event;
    ++count_;
}

std::optional<Event> Queue::pop()
{
    if (count_ == 0U)
    {
        return std::nullopt;
    }
    const Event event = events_[head_];
    head_ = (head_ + 1U) % kCapacity;
    --count_;
    return event;
}

void Queue::clear()
{
    head_ = 0U;
    count_ = 0U;
}

const char* kind_name(Kind kind)
{
    switch (kind)
    {
    case Kind::Raised:
        return "raised";
    case Kind::Cleared:
        return "cleared";
    case Kind::Accepted:
        return "accepted";
    }
    return "raised";
}

const char* severity_name(AlertSeverity severity)
{
    switch (severity)
    {
    case AlertSeverity::Message:
        return "message";
    case AlertSeverity::Warning:
        return "warning";
    case AlertSeverity::Alert:
        return "alert";
    case AlertSeverity::None:
        break;
    }
    return "none";
}

const char* code_slug(AlertCode code)
{
    switch (code)
    {
    case AlertCode::WifiDisconnected:
        return "wifi_disconnected";
    case AlertCode::WifiAuthFailed:
        return "wifi_auth_failed";
    case AlertCode::TimeNotSynced:
        return "time_not_synced";
    case AlertCode::HomeAssistantOffline:
        return "home_assistant_offline";
    case AlertCode::HomeAssistantUnauthorized:
        return "home_assistant_unauthorized";
    case AlertCode::HomeAssistantEntityMissing:
        return "home_assistant_entity_missing";
    case AlertCode::WeatherUnavailable:
        return "weather_unavailable";
    case AlertCode::WeatherProviderWarning:
        return "weather_provider_warning";
    case AlertCode::WeatherTemperatureWarning:
        return "weather_temperature_warning";
    case AlertCode::WeatherWindWarning:
        return "weather_wind_warning";
    case AlertCode::MqttOffline:
        return "mqtt_offline";
    case AlertCode::KeypadLineFault:
        return "keypad_line_fault";
    case AlertCode::EnvironmentSensorFault:
        return "environment_sensor_fault";
    case AlertCode::LocalPressureStormWarning:
        return "local_pressure_storm_warning";
    case AlertCode::DisplayPipelineLag:
        return "display_pipeline_lag";
    case AlertCode::StackLow:
        return "stack_low";
    case AlertCode::ShareDataUnavailable:
        return "share_data_unavailable";
    case AlertCode::PinterScheduleConflict:
        return "pinter_schedule_conflict";
    case AlertCode::FirmwareUpdateRolledBack:
        return "firmware_update_rolled_back";
    case AlertCode::HomeAssistantMessage:
        return "home_assistant_message";
    case AlertCode::UnexpectedRestart:
        return "unexpected_restart";
    case AlertCode::ControlFailed:
        return "control_failed";
    case AlertCode::OfficialWeatherWarning:
        return "official_weather_warning";
    case AlertCode::HeapLow:
        return "heap_low";
    case AlertCode::UnitOffline:
        return "unit_offline";
    case AlertCode::MixedFirmware:
        return "mixed_firmware";
    case AlertCode::AirQualityPoor:
        return "air_quality_poor";
    case AlertCode::PinterColdCrashWeather:
        return "pinter_cold_crash_weather";
    case AlertCode::Count:
        break;
    }
    return "unknown";
}

bool household(AlertCode code)
{
    switch (code)
    {
    case AlertCode::WeatherProviderWarning:
    case AlertCode::WeatherTemperatureWarning:
    case AlertCode::WeatherWindWarning:
    case AlertCode::OfficialWeatherWarning:
    case AlertCode::UnitOffline:
    case AlertCode::MixedFirmware:
    case AlertCode::PinterColdCrashWeather:
        return true;
    default:
        return false;
    }
}

bool format(const Event& event, const Context& context, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return false;
    }
    out[0] = '\0';
    std::array<char, sizeof(event.summary) * 2U> summary = {};
    (void)append_escaped(summary.data(), summary.size(), 0U, event.summary.data(), 1U);

    const int head = std::snprintf(
        out, out_size,
        "{\"event_type\":\"%s\",\"unit\":\"%s\",\"code\":\"%s\",\"summary\":\"%s\","
        "\"severity\":\"%s\",\"count\":%u,\"shared\":%s,\"at_start\":%s,\"detail\":\"",
        kind_name(event.kind), context.unit != nullptr ? context.unit : "",
        code_slug(event.code), summary.data(), severity_name(event.severity),
        static_cast<unsigned>(event.count), context.shared ? "true" : "false",
        context.at_start ? "true" : "false");
    constexpr size_t kTail = 3U; // "\"}" and the terminator.
    if (head <= 0 || static_cast<size_t>(head) + kTail > out_size)
    {
        out[0] = '\0';
        return false;
    }
    size_t used = static_cast<size_t>(head);
    used = append_escaped(out, out_size, used, context.detail != nullptr ? context.detail : "",
                          kTail);
    std::memcpy(out + used, "\"}", kTail);
    return true;
}

} // namespace alert_events

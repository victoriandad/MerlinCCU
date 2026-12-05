#include "local_conditions.h"

#include <algorithm>
#include <cstdio>

namespace local_conditions
{

namespace
{

using environment_sensor_manager::EnvironmentSensorHealth;
using environment_sensor_manager::EnvironmentSensorStatus;

// PICO_ERROR_NONE is stably 0 across the Pico SDK; named here rather than
// including pico/error.h so this file stays host-testable.
constexpr int kNoErrorCode = 0;

constexpr const char* kNoValueText = "-";

/// @brief True when the BME temperature, humidity and pressure reading is usable.
bool bme_reading_present(const EnvironmentSensorStatus& status)
{
    return status.enabled && status.bme_reading_valid;
}

/// @brief True when the VOC Index is usable.
bool voc_reading_present(const EnvironmentSensorStatus& status)
{
    return status.enabled && status.voc_index_valid;
}

} // namespace

BoardState board_state(const EnvironmentSensorStatus& status)
{
    if (!status.enabled)
    {
        return BoardState::SensorOff;
    }

    constexpr LocalConditionMetric kMetrics[] = {
        LocalConditionMetric::Temperature, LocalConditionMetric::Humidity,
        LocalConditionMetric::AirPressure, LocalConditionMetric::AirQuality};
    if (std::any_of(std::begin(kMetrics), std::end(kMetrics),
                    [&status](LocalConditionMetric metric)
                    { return metric_has_data(metric, status); }))
    {
        return BoardState::Reading;
    }

    switch (status.health)
    {
    case EnvironmentSensorHealth::BoardMissing:
        return BoardState::NoBoard;
    case EnvironmentSensorHealth::Fault:
        return BoardState::Fault;
    case EnvironmentSensorHealth::Disabled:
        return BoardState::SensorOff;
    case EnvironmentSensorHealth::BusReady:
    case EnvironmentSensorHealth::Partial:
    case EnvironmentSensorHealth::BoardDetected:
        break;
    }
    return BoardState::Waiting;
}

bool metric_has_data(LocalConditionMetric metric, const EnvironmentSensorStatus& status)
{
    if (!status.enabled)
    {
        return false;
    }
    switch (metric)
    {
    case LocalConditionMetric::Temperature:
    case LocalConditionMetric::Humidity:
    case LocalConditionMetric::AirPressure:
        return status.bme_reading_valid || status.bme_history_count > 0U;
    case LocalConditionMetric::AirQuality:
        // A raw reading counts, so the hour of `Learning` shows as such.
        return status.voc_index_valid || status.air_quality_raw_valid ||
               status.air_quality_history_count > 0U;
    }
    return false;
}

uint32_t last_reading_ms(const EnvironmentSensorStatus& status)
{
    if (!status.enabled)
    {
        return 0U;
    }
    return std::max(status.bme_reading_valid ? status.bme_last_read_ms : 0U,
                    status.voc_index_valid ? status.air_quality_last_read_ms : 0U);
}

bool reading_current(const EnvironmentSensorStatus& status)
{
    return bme_reading_present(status) || voc_reading_present(status);
}

const char* empty_state_headline(BoardState state)
{
    switch (state)
    {
    case BoardState::SensorOff:
        return "SENSOR BOARD OFF";
    case BoardState::NoBoard:
        return "NO SENSOR BOARD";
    case BoardState::Fault:
        return "SENSOR BOARD FAULT";
    case BoardState::Waiting:
        return "WAITING FOR SENSOR";
    case BoardState::Reading:
        break;
    }
    return "";
}

const char* empty_state_hint(BoardState state)
{
    switch (state)
    {
    case BoardState::SensorOff:
        return "Turned off in this firmware build";
    case BoardState::NoBoard:
    case BoardState::Fault:
        return "Details in Status > Sensors";
    case BoardState::Waiting:
        return "The first reading is due shortly";
    case BoardState::Reading:
        break;
    }
    return "";
}

namespace
{

/// @brief Writes `-` and returns false when there is no usable BME reading.
bool bme_value_ready(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return false;
    }
    if (!bme_reading_present(status))
    {
        std::snprintf(out, out_size, "%s", kNoValueText);
        return false;
    }
    return true;
}

void write_temperature(int32_t centi_celsius, char* out, size_t out_size)
{
    const int64_t value = centi_celsius;
    const bool negative = value < 0;
    const uint32_t absolute_value = static_cast<uint32_t>(negative ? -value : value);
    std::snprintf(out, out_size, "%s%lu.%02luC", negative ? "-" : "",
                  static_cast<unsigned long>(absolute_value / 100U),
                  static_cast<unsigned long>(absolute_value % 100U));
}

void write_humidity(uint32_t milli_percent, char* out, size_t out_size)
{
    const uint32_t tenths_percent = (milli_percent + 50U) / 100U;
    std::snprintf(out, out_size, "%lu.%lu%%", static_cast<unsigned long>(tenths_percent / 10U),
                  static_cast<unsigned long>(tenths_percent % 10U));
}

void write_pressure(uint32_t pressure_pa, char* out, size_t out_size)
{
    const uint32_t tenths_hpa = (pressure_pa + 5U) / 10U;
    std::snprintf(out, out_size, "%lu.%luhPa", static_cast<unsigned long>(tenths_hpa / 10U),
                  static_cast<unsigned long>(tenths_hpa % 10U));
}

} // namespace

void format_temperature(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_temperature(status.bme_temperature_centi_celsius, out, out_size);
    }
}

void format_humidity(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_humidity(status.bme_humidity_milli_percent, out, out_size);
    }
}

void format_pressure(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_pressure(status.bme_pressure_pa, out, out_size);
    }
}

void format_raw_temperature(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_temperature(status.bme_raw_temperature_centi_celsius, out, out_size);
    }
}

void format_raw_humidity(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_humidity(status.bme_raw_humidity_milli_percent, out, out_size);
    }
}

void format_raw_pressure(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (bme_value_ready(status, out, out_size))
    {
        write_pressure(status.bme_raw_pressure_pa, out, out_size);
    }
}

const char* voc_band_text(uint16_t voc_index)
{
    if (voc_index <= kVocFreshMaxIndex)
    {
        return "Fresh";
    }
    if (voc_index <= kVocNormalMaxIndex)
    {
        return "Normal";
    }
    if (voc_index <= kVocStaleMaxIndex)
    {
        return "Stale";
    }
    return "Poor";
}

namespace
{

/// @brief Writes the no-index text and returns false when there is no
/// VOC Index to show: `Learning` while the sensor reads but the algorithm
/// is starting up, `ERR` after a failed read, otherwise `-`.
bool voc_value_ready(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return false;
    }
    if (voc_reading_present(status))
    {
        return true;
    }
    const char* text = kNoValueText;
    if (status.enabled && status.air_quality_raw_valid)
    {
        text = "Learning";
    }
    else if (status.air_quality_read_error != kNoErrorCode)
    {
        text = "ERR";
    }
    std::snprintf(out, out_size, "%s", text);
    return false;
}

} // namespace

void format_air_quality(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (voc_value_ready(status, out, out_size))
    {
        std::snprintf(out, out_size, "%s", voc_band_text(status.voc_index));
    }
}

void format_voc_index(const EnvironmentSensorStatus& status, char* out, size_t out_size)
{
    if (voc_value_ready(status, out, out_size))
    {
        std::snprintf(out, out_size, "%u", static_cast<unsigned>(status.voc_index));
    }
}

void format_metric(LocalConditionMetric metric, const EnvironmentSensorStatus& status, char* out,
                   size_t out_size)
{
    switch (metric)
    {
    case LocalConditionMetric::Temperature:
        format_temperature(status, out, out_size);
        return;
    case LocalConditionMetric::Humidity:
        format_humidity(status, out, out_size);
        return;
    case LocalConditionMetric::AirPressure:
        format_pressure(status, out, out_size);
        return;
    case LocalConditionMetric::AirQuality:
        format_air_quality(status, out, out_size);
        return;
    }
    if (out != nullptr && out_size > 0U)
    {
        std::snprintf(out, out_size, "%s", kNoValueText);
    }
}

namespace
{

/// @brief Writes a value held in tenths, such as 214 as `21.4`.
void write_tenths(int32_t tenths, char* out, size_t out_size)
{
    const bool negative = tenths < 0;
    const uint32_t magnitude =
        negative ? static_cast<uint32_t>(-static_cast<int64_t>(tenths)) : static_cast<uint32_t>(tenths);
    std::snprintf(out, out_size, "%s%lu.%lu", negative ? "-" : "",
                  static_cast<unsigned long>(magnitude / 10U),
                  static_cast<unsigned long>(magnitude % 10U));
}

/// @brief Rounds `value` to the nearest multiple of `divisor`, halves away
/// from zero, and returns the quotient.
int32_t round_div(int32_t value, int32_t divisor)
{
    const int32_t half = divisor / 2;
    return value < 0 ? (value - half) / divisor : (value + half) / divisor;
}

/// @brief Lower-case air-quality state for Home Assistant's enum sensor.
const char* home_assistant_band(uint16_t voc_index)
{
    if (voc_index <= kVocFreshMaxIndex)
    {
        return "fresh";
    }
    if (voc_index <= kVocNormalMaxIndex)
    {
        return "normal";
    }
    if (voc_index <= kVocStaleMaxIndex)
    {
        return "stale";
    }
    return "poor";
}

} // namespace

void format_home_assistant_state(RoomReading reading, const EnvironmentSensorStatus& status,
                                 char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }
    std::snprintf(out, out_size, "%s", kHomeAssistantUnknownPayload);

    switch (reading)
    {
    case RoomReading::Temperature:
    case RoomReading::Humidity:
    case RoomReading::Pressure:
        if (const std::optional<int32_t> tenths = room_reading_tenths(reading, status))
        {
            write_tenths(*tenths, out, out_size);
        }
        return;
    case RoomReading::VocIndex:
        if (voc_reading_present(status))
        {
            std::snprintf(out, out_size, "%u", static_cast<unsigned>(status.voc_index));
        }
        return;
    case RoomReading::AirQuality:
        if (const char* state = air_quality_state(status))
        {
            std::snprintf(out, out_size, "%s", state);
        }
        return;
    }
}

std::optional<int32_t> room_reading_tenths(RoomReading reading,
                                           const EnvironmentSensorStatus& status)
{
    if (!bme_reading_present(status))
    {
        return std::nullopt;
    }
    constexpr int32_t kCentiPerTenth = 10;
    constexpr int32_t kMilliPercentPerTenth = 100;
    constexpr int32_t kPascalsPerTenthHpa = 10;
    switch (reading)
    {
    case RoomReading::Temperature:
        return round_div(status.bme_temperature_centi_celsius, kCentiPerTenth);
    case RoomReading::Humidity:
        return round_div(static_cast<int32_t>(status.bme_humidity_milli_percent),
                         kMilliPercentPerTenth);
    case RoomReading::Pressure:
        return round_div(static_cast<int32_t>(status.bme_pressure_pa), kPascalsPerTenthHpa);
    case RoomReading::VocIndex:
    case RoomReading::AirQuality:
        break;
    }
    return std::nullopt;
}

const char* air_quality_state(const EnvironmentSensorStatus& status)
{
    if (voc_reading_present(status))
    {
        return home_assistant_band(status.voc_index);
    }
    if (status.enabled && status.air_quality_raw_valid)
    {
        return "learning";
    }
    return nullptr;
}

bool air_quality_sensor_fitted(const EnvironmentSensorStatus& status)
{
    return status.enabled &&
           std::any_of(status.devices.begin(), status.devices.end(),
                       [](const environment_sensor_manager::EnvironmentSensorPresence& presence)
                       {
                           return presence.device ==
                                      environment_sensor_manager::EnvironmentSensorDevice::Sgp40 &&
                                  presence.detected;
                       });
}

} // namespace local_conditions

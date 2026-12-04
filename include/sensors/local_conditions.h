#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "console_model.h"
#include "environment_sensor_manager.h"

/// @brief What the Local Conditions pages can show from the environment
/// sensor board, and the one formatter for each reading.
/// @details Pure functions of an `EnvironmentSensorStatus` snapshot, with no
/// hardware dependency, so the softkey builder, the page renderers, Status
/// Sensors and the host tests all read the board the same way (BODY-5,
/// STATE-1).
namespace local_conditions
{

/// @brief What the board can offer the Local Conditions pages.
enum class BoardState : uint8_t
{
    /// The sensor board is turned off in this firmware build.
    SensorOff,
    /// The board was looked for and not found.
    NoBoard,
    /// The board was found but cannot be read.
    Fault,
    /// The board is there but has not produced a reading yet.
    Waiting,
    /// At least one quantity has a reading or history.
    Reading,
};

/// @brief Decides what the board can offer from `status`.
BoardState board_state(const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief True when `metric` has a current reading or any history, so its
/// graph has something to show.
bool metric_has_data(LocalConditionMetric metric,
                     const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief Uptime of the newest successful reading, or 0 when there is none.
uint32_t last_reading_ms(const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief True when the latest read of any quantity succeeded.
bool reading_current(const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief Empty-state headline for a board state other than `Reading`.
const char* empty_state_headline(BoardState state);

/// @brief Empty-state hint for a board state other than `Reading`: where to
/// look, or what happens next.
const char* empty_state_hint(BoardState state);

/// @brief Formats the calibrated room temperature, for example `21.50C`, or
/// `-` with no reading.
void format_temperature(const environment_sensor_manager::EnvironmentSensorStatus& status,
                        char* out, size_t out_size);

/// @brief Formats the room's relative humidity, for example `45.2%`, or `-`.
void format_humidity(const environment_sensor_manager::EnvironmentSensorStatus& status, char* out,
                     size_t out_size);

/// @brief Formats pressure in hPa, for example `1013.2hPa`, or `-`: sea-level
/// pressure once the unit's height is set, station pressure until then.
void format_pressure(const environment_sensor_manager::EnvironmentSensorStatus& status, char* out,
                     size_t out_size);

/// @brief As `format_temperature()`, but the sensor's own reading before
/// calibration, for Status Sensors.
void format_raw_temperature(const environment_sensor_manager::EnvironmentSensorStatus& status,
                            char* out, size_t out_size);

/// @brief As `format_humidity()`, before calibration.
void format_raw_humidity(const environment_sensor_manager::EnvironmentSensorStatus& status,
                         char* out, size_t out_size);

/// @brief As `format_pressure()`, before reduction to sea level.
void format_raw_pressure(const environment_sensor_manager::EnvironmentSensorStatus& status,
                         char* out, size_t out_size);

/// @brief Upper bounds of the air-quality bands on Sensirion's VOC Index,
/// where 100 is the room's usual air (#157). Above `kVocStaleMaxIndex` is
/// Poor, and the VENTILATE alert watches for it.
inline constexpr uint16_t kVocFreshMaxIndex = 79U;
inline constexpr uint16_t kVocNormalMaxIndex = 150U;
inline constexpr uint16_t kVocStaleMaxIndex = 250U;

/// @brief The plain-words band for a VOC Index: `Fresh`, `Normal`, `Stale`
/// or `Poor`.
const char* voc_band_text(uint16_t voc_index);

/// @brief Formats air quality as its band, for example `Normal`; `Learning`
/// while the sensor reads but the index is still starting up, `-` with no
/// reading, or `ERR` after a failed read.
void format_air_quality(const environment_sensor_manager::EnvironmentSensorStatus& status,
                        char* out, size_t out_size);

/// @brief Formats the VOC Index number, for example `112`, for Status
/// Sensors; `Learning`, `-` or `ERR` as `format_air_quality()`.
void format_voc_index(const environment_sensor_manager::EnvironmentSensorStatus& status,
                      char* out, size_t out_size);

/// @brief Formats `metric` with its own formatter above.
void format_metric(LocalConditionMetric metric,
                   const environment_sensor_manager::EnvironmentSensorStatus& status, char* out,
                   size_t out_size);

/// @brief A room reading published to Home Assistant (#157).
enum class RoomReading : uint8_t
{
    Temperature,
    Humidity,
    Pressure,
    VocIndex,
    AirQuality,
};

/// @brief The MQTT payload Home Assistant reads `None` as unknown.
inline constexpr char kHomeAssistantUnknownPayload[] = "None";

/// @brief Formats `reading` as the MQTT state Home Assistant takes: a bare
/// number in °C, % or hPa to one decimal, the whole VOC Index, or the air
/// quality as `learning`, `fresh`, `normal`, `stale` or `poor`.
/// @details Calibrated room values, as Local Conditions shows. With no
/// reading it writes `None`, so HA shows unknown instead of keeping an old
/// value.
void format_home_assistant_state(RoomReading reading,
                                 const environment_sensor_manager::EnvironmentSensorStatus& status,
                                 char* out, size_t out_size);

/// @brief The calibrated temperature (°C), humidity (%) or pressure (hPa) in
/// tenths, rounded as published to Home Assistant, for example 214 for 21.4.
/// @return Empty with no reading, or for `VocIndex` and `AirQuality`.
std::optional<int32_t>
room_reading_tenths(RoomReading reading,
                    const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief The air quality as published to Home Assistant: `learning`,
/// `fresh`, `normal`, `stale` or `poor`.
/// @return Null with no reading.
const char*
air_quality_state(const environment_sensor_manager::EnvironmentSensorStatus& status);

/// @brief True when the sensor board is on and its SGP40 air-quality sensor
/// was found.
bool air_quality_sensor_fitted(const environment_sensor_manager::EnvironmentSensorStatus& status);

} // namespace local_conditions

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

/// @brief Per-unit correction of the BME280's readings to the room's.
/// @details The sensor sits beside the Pico, whose processor and Wi-Fi warm it
/// by a few degrees, and it measures pressure at the unit's own height. Two
/// saved settings correct for that: a temperature offset, measured against a
/// trusted thermometer, and the unit's height above sea level. Humidity needs
/// no setting of its own: a warm sensor reads it low, and it is recomputed for
/// the corrected temperature. Pure functions, so the host tests cover them.
namespace environment_calibration
{

/// @brief Temperature offset range, tenths of a degree: +/-10.0 C covers any
/// self-heating seen so far with room to spare.
inline constexpr int16_t kMinTemperatureOffsetDeciCelsius = -100;
inline constexpr int16_t kMaxTemperatureOffsetDeciCelsius = 100;

/// @brief Height range in metres: the lowest UK land is a few metres below
/// sea level, and 3,000 m is well above anywhere a unit will live.
inline constexpr int16_t kMinHeightMetres = -100;
inline constexpr int16_t kMaxHeightMetres = 3000;

/// @brief The unit's saved calibration.
struct Calibration
{
    /// @brief Added to the sensor's temperature, tenths of a degree C.
    int16_t temperature_offset_deci_celsius;
    /// @brief Height above sea level in metres; 0 leaves pressure as measured.
    int16_t height_m;
};

/// @brief One BME280 reading, in the sensor driver's fixed-point units.
struct Reading
{
    int32_t temperature_centi_celsius;
    uint32_t humidity_milli_percent;
    uint32_t pressure_pa;
};

/// @brief Corrects a raw sensor reading to the room's conditions.
/// @details Temperature gets the offset. Humidity keeps the air's water
/// content and is re-expressed for the corrected temperature (Magnus
/// formula), clamped to 0-100 %. Pressure is reduced to sea level with the
/// standard-atmosphere formula, as forecasts quote it. A zero offset or
/// height leaves its reading exactly as measured.
Reading apply(const Reading& raw, const Calibration& calibration);

/// @brief Parses a temperature offset such as `-3.3`, `+1` or `0.5`, in
/// degrees with at most one decimal place, within the allowed range.
/// @return False, leaving `out` alone, for anything else.
bool parse_temperature_offset(const char* text, int16_t* out_deci_celsius);

/// @brief Range of a reference thermometer reading, tenths of a degree: any
/// room a unit could be in.
inline constexpr int16_t kMinReferenceDeciCelsius = -300;
inline constexpr int16_t kMaxReferenceDeciCelsius = 500;

/// @brief Parses a trusted thermometer's reading such as `19.5`, in degrees
/// with at most one decimal place, within the reference range.
/// @return False, leaving `out` alone, for anything else.
bool parse_reference_temperature(const char* text, int16_t* out_deci_celsius);

/// @brief Works out the offset that makes the sensor read the reference, so
/// the user enters the thermometer's reading rather than a difference.
/// @param reference_deci_celsius The thermometer, tenths of a degree.
/// @param sensor_centi_celsius The sensor's own reading now, hundredths.
/// @return The offset in tenths, rounded to the nearest; none when it would
/// fall outside the allowed offset range (a wrong reading, or a sensor fault).
std::optional<int16_t> offset_from_reference(int16_t reference_deci_celsius,
                                             int32_t sensor_centi_celsius);

/// @brief Parses a whole-metre height such as `95` or `-2`, within range.
/// @return False, leaving `out` alone, for anything else.
bool parse_height(const char* text, int16_t* out_metres);

/// @brief Formats an offset as degrees with one decimal, e.g. `-3.3` or `0.0`.
void format_temperature_offset(int16_t deci_celsius, char* out, size_t out_size);

} // namespace environment_calibration

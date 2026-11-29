#include "environment_calibration.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace environment_calibration
{

namespace
{

/// @brief Magnus formula coefficients over water (Sonntag 1990), good to
/// about 0.1 % from -45 C to 60 C.
constexpr float kMagnusA = 17.62F;
constexpr float kMagnusBCelsius = 243.12F;

/// @brief International Standard Atmosphere reduction to sea level:
/// p0 = p / (1 - h / 44330 m) ^ 5.255.
constexpr float kIsaScaleHeightMetres = 44330.0F;
constexpr float kIsaExponent = 5.255F;

constexpr uint32_t kMaxHumidityMilliPercent = 100000U;
constexpr int32_t kCentiPerDeci = 10;
constexpr float kCentiPerDegree = 100.0F;

/// @brief The exponent of the Magnus formula at `celsius`, so the ratio of
/// two saturation pressures is one `exp` of a difference.
float magnus_exponent(float celsius)
{
    return (kMagnusA * celsius) / (kMagnusBCelsius + celsius);
}

/// @brief Reads an optional sign and decimal digits, at most `max_digits`.
/// @return Characters consumed, or 0 when there are no digits.
size_t read_signed_whole(const char* text, size_t max_digits, bool* negative, int32_t* value)
{
    size_t i = 0U;
    *negative = false;
    if (text[i] == '+' || text[i] == '-')
    {
        *negative = text[i] == '-';
        ++i;
    }
    const size_t digits_start = i;
    int32_t whole = 0;
    while (text[i] >= '0' && text[i] <= '9')
    {
        if (i - digits_start >= max_digits)
        {
            return 0U;
        }
        whole = (whole * 10) + (text[i] - '0');
        ++i;
    }
    if (i == digits_start)
    {
        return 0U;
    }
    *value = whole;
    return i;
}

/// @brief Parses signed degrees with at most one decimal into tenths within
/// [min_value, max_value], leaving out alone on failure.
bool parse_tenths(const char* text, int16_t min_value, int16_t max_value, int16_t* out)
{
    if (text == nullptr || out == nullptr)
    {
        return false;
    }

    constexpr size_t kMaxWholeDigits = 3U;
    bool negative = false;
    int32_t whole = 0;
    size_t i = read_signed_whole(text, kMaxWholeDigits, &negative, &whole);
    if (i == 0U)
    {
        return false;
    }

    int32_t tenths = 0;
    if (text[i] == '.')
    {
        ++i;
        if (text[i] >= '0' && text[i] <= '9')
        {
            tenths = text[i] - '0';
            ++i;
        }
    }
    if (text[i] != '\0')
    {
        return false;
    }

    const int32_t magnitude = (whole * 10) + tenths;
    const int32_t value = negative ? -magnitude : magnitude;
    if (value < min_value || value > max_value)
    {
        return false;
    }
    *out = static_cast<int16_t>(value);
    return true;
}

} // namespace

Reading apply(const Reading& raw, const Calibration& calibration)
{
    Reading room = raw;

    if (calibration.temperature_offset_deci_celsius != 0)
    {
        room.temperature_centi_celsius =
            raw.temperature_centi_celsius +
            (static_cast<int32_t>(calibration.temperature_offset_deci_celsius) * kCentiPerDeci);

        // Same water vapour, different temperature: RH scales with the ratio
        // of saturation vapour pressures at the sensor and in the room.
        const float sensor_c = static_cast<float>(raw.temperature_centi_celsius) / kCentiPerDegree;
        const float room_c = static_cast<float>(room.temperature_centi_celsius) / kCentiPerDegree;
        const float ratio = std::exp(magnus_exponent(sensor_c) - magnus_exponent(room_c));
        const float humidity = static_cast<float>(raw.humidity_milli_percent) * ratio;
        room.humidity_milli_percent = static_cast<uint32_t>(
            std::clamp(std::lround(humidity), 0L, static_cast<long>(kMaxHumidityMilliPercent)));
    }

    if (calibration.height_m != 0)
    {
        const float factor = std::pow(
            1.0F - (static_cast<float>(calibration.height_m) / kIsaScaleHeightMetres), kIsaExponent);
        room.pressure_pa =
            static_cast<uint32_t>(std::lround(static_cast<float>(raw.pressure_pa) / factor));
    }

    return room;
}

bool parse_temperature_offset(const char* text, int16_t* out_deci_celsius)
{
    return parse_tenths(text, kMinTemperatureOffsetDeciCelsius, kMaxTemperatureOffsetDeciCelsius,
                        out_deci_celsius);
}

bool parse_reference_temperature(const char* text, int16_t* out_deci_celsius)
{
    return parse_tenths(text, kMinReferenceDeciCelsius, kMaxReferenceDeciCelsius,
                        out_deci_celsius);
}

std::optional<int16_t> offset_from_reference(int16_t reference_deci_celsius,
                                             int32_t sensor_centi_celsius)
{
    // Rounded half away from zero to the tenth the offset is stored in.
    const int32_t difference_centi =
        (static_cast<int32_t>(reference_deci_celsius) * kCentiPerDeci) - sensor_centi_celsius;
    const int32_t half = kCentiPerDeci / 2;
    const int32_t offset = (difference_centi >= 0 ? difference_centi + half
                                                  : difference_centi - half) /
                           kCentiPerDeci;
    if (offset < kMinTemperatureOffsetDeciCelsius || offset > kMaxTemperatureOffsetDeciCelsius)
    {
        return std::nullopt;
    }
    return static_cast<int16_t>(offset);
}

bool parse_height(const char* text, int16_t* out_metres)
{
    if (text == nullptr || out_metres == nullptr)
    {
        return false;
    }

    constexpr size_t kMaxDigits = 5U;
    bool negative = false;
    int32_t whole = 0;
    const size_t i = read_signed_whole(text, kMaxDigits, &negative, &whole);
    if (i == 0U || text[i] != '\0')
    {
        return false;
    }

    const int32_t value = negative ? -whole : whole;
    if (value < kMinHeightMetres || value > kMaxHeightMetres)
    {
        return false;
    }
    *out_metres = static_cast<int16_t>(value);
    return true;
}

void format_temperature_offset(int16_t deci_celsius, char* out, size_t out_size)
{
    if (out == nullptr || out_size == 0U)
    {
        return;
    }
    const int magnitude = std::abs(static_cast<int>(deci_celsius));
    std::snprintf(out, out_size, "%s%d.%d", deci_celsius < 0 ? "-" : "", magnitude / 10,
                  magnitude % 10);
}

} // namespace environment_calibration

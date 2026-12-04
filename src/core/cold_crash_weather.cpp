#include "cold_crash_weather.h"

#include <algorithm>

#include "date_time_math.h"

namespace cold_crash_weather
{

namespace
{

/// @brief A row's stored temperature in degrees C, if it has one.
std::optional<float> celsius(int16_t deci_celsius)
{
    if (deci_celsius == kNoForecastTemperature)
    {
        return std::nullopt;
    }
    return static_cast<float>(deci_celsius) / 10.0F;
}

/// @brief Reads `count` digits at `text`, or -1.
int read_digits(const char* text, size_t count)
{
    int value = 0;
    for (size_t i = 0U; i < count; ++i)
    {
        if (text[i] < '0' || text[i] > '9')
        {
            return -1;
        }
        value = (value * 10) + (text[i] - '0');
    }
    return value;
}

/// @brief Keeps the lower of a running minimum and a new value.
void keep_lowest(std::optional<float>& lowest, std::optional<float> value)
{
    if (value.has_value() && (!lowest.has_value() || *value < *lowest))
    {
        lowest = value;
    }
}

} // namespace

const char* rating_text(Rating rating)
{
    switch (rating)
    {
    case Rating::Good:
        return "Good";
    case Rating::Fair:
        return "Fair";
    case Rating::Warm:
        return "Warm";
    case Rating::Frost:
        return "Frost";
    case Rating::Unknown:
        break;
    }
    return "-";
}

Rating rate_day(float low_celsius, float high_celsius, float offset_celsius)
{
    const float low = low_celsius + offset_celsius;
    const float mean = ((low_celsius + high_celsius) / 2.0F) + offset_celsius;
    if (low <= kFrostMaxCelsius)
    {
        return Rating::Frost;
    }
    if (mean <= kGoodMaxCelsius)
    {
        return Rating::Good;
    }
    return mean <= kFairMaxCelsius ? Rating::Fair : Rating::Warm;
}

std::optional<uint32_t> row_day(const WeatherDailyForecastEntry& row)
{
    const char* text = row.date_text.data();
    const int year = read_digits(text, 4U);
    const int month = text[4] == '-' ? read_digits(text + 5, 2U) : -1;
    const int day = text[7] == '-' ? read_digits(text + 8, 2U) : -1;
    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
    {
        return std::nullopt;
    }
    return static_cast<uint32_t>(
        date_time_math::days_from_civil(year, static_cast<unsigned>(month),
                                        static_cast<unsigned>(day)));
}

Outlook outlook(const HomeAssistantStatus& weather, uint32_t today, uint32_t first_day,
                uint32_t last_day, float offset_celsius)
{
    Outlook result = {};
    if (today == 0U)
    {
        return result;
    }
    const bool running = first_day <= today;
    first_day = std::max(first_day, today);
    last_day = std::max(last_day, first_day);

    // Frost tonight, for a cold crash already running: the hourly rows if
    // the provider gives them, else the lows of today and tomorrow.
    std::optional<float> coldest;
    const size_t hours =
        running ? std::min<size_t>(weather.weather_forecast_count, kFrostLookaheadHours) : 0U;
    for (size_t i = 0U; i < hours; ++i)
    {
        keep_lowest(coldest, celsius(weather.weather_forecast[i].deci_celsius));
    }

    size_t days_rated = 0U;
    size_t days_warm = 0U;
    float warm_sum = 0.0F;
    Rating worst = Rating::Unknown;
    for (size_t i = 0U; i < weather.weather_daily_forecast_count; ++i)
    {
        const WeatherDailyForecastEntry& row = weather.weather_daily_forecast[i];
        const std::optional<uint32_t> day = row_day(row);
        const std::optional<float> low = celsius(row.low_deci_celsius);
        const std::optional<float> high = celsius(row.high_deci_celsius);
        if (!day.has_value() || !low.has_value() || !high.has_value())
        {
            continue;
        }
        if (running && hours == 0U && *day >= today && *day <= today + 1U)
        {
            keep_lowest(coldest, low);
        }
        if (*day < first_day || *day > last_day)
        {
            continue;
        }
        const Rating rating = rate_day(*low, *high, offset_celsius);
        worst = std::max(worst, rating);
        ++days_rated;
        if (rating == Rating::Warm)
        {
            ++days_warm;
            warm_sum += ((*low + *high) / 2.0F) + offset_celsius;
        }
    }

    if (coldest.has_value() && *coldest + offset_celsius <= kFrostMaxCelsius)
    {
        result.frost_celsius = *coldest + offset_celsius;
        worst = Rating::Frost;
    }
    if (days_rated > 0U && days_warm * 2U > days_rated)
    {
        result.warm = true;
        result.warm_celsius = warm_sum / static_cast<float>(days_warm);
    }
    result.rating = worst;
    return result;
}

} // namespace cold_crash_weather

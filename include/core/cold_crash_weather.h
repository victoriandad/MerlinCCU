#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "console_model.h"

/// @brief Whether the weather suits cold crashing a Pinter outside the
/// fridge (#232).
/// @details A cold crash starts outside (an outhouse or shed); the fridge
/// has room for one, moved there on the STAGE page. For one outside, the
/// forecast's lows and highs, plus the household's outhouse offset (how much
/// warmer the outhouse runs than the open air), rate each day of the cold
/// crash and warn of frost. Pure, so host tests cover it; the thresholds live
/// here, beside the alert that uses them.
namespace cold_crash_weather
{

/// @brief At or below this the beer may freeze (a 4-5% beer freezes at about
/// -2 C) and a sustained frost can split the pack.
inline constexpr float kFrostMaxCelsius = -1.0F;
/// @brief A day averaging at or below this is a good cold crash (about 0-4 C).
inline constexpr float kGoodMaxCelsius = 4.0F;
/// @brief A day averaging at or below this still works, more slowly; above
/// it is too warm.
inline constexpr float kFairMaxCelsius = 8.0F;
/// @brief The hours ahead in which frost raises the alert: tonight, while
/// there is time to bring the Pinters in.
inline constexpr size_t kFrostLookaheadHours = 24U;

/// @brief One day's suitability, from best to worst.
enum class Rating : uint8_t
{
    Unknown = 0,
    Good,
    Fair,
    Warm,
    Frost,
};

/// @brief The rating as a bracketed value: `Good`, `Fair`, `Warm`, `Frost`,
/// or `-` when unknown (LBL-4, LBL-10).
const char* rating_text(Rating rating);

/// @brief Rates one day from its forecast low and high (degrees C), with
/// `offset_celsius` (the outhouse offset, ConsoleState) added.
/// @details A sheltered outhouse usually runs a degree or two warmer than
/// the open air at night; the offset defaults to 0, erring towards warning of
/// frost.
Rating rate_day(float low_celsius, float high_celsius, float offset_celsius);

/// @brief What the forecast holds for a cold crash running from `first_day`
/// to `last_day` (local days since 1970).
struct Outlook
{
    /// The worst rating over the cold crash's days, frost in the next 24
    /// hours included once it has started; Unknown without a forecast
    /// covering any of them.
    Rating rating = Rating::Unknown;
    /// The coldest forecast for the outhouse in the next kFrostLookaheadHours
    /// (hourly rows, else today's and tomorrow's lows), when it is a frost.
    std::optional<float> frost_celsius;
    /// More than half the cold crash's days rated Warm; their mean is
    /// `warm_celsius`.
    bool warm = false;
    float warm_celsius = 0.0F;
};

/// @brief The outlook for a cold crash from `first_day` to `last_day`, from
/// the hourly and daily forecast rows, the outhouse `offset_celsius` added.
/// @details Days before today are skipped. Frost in the next 24 hours counts
/// only for a cold crash already running (`first_day` <= `today`): a planned
/// one is rated on its own days. `today` 0 (no clock) gives Unknown.
Outlook outlook(const HomeAssistantStatus& weather, uint32_t today, uint32_t first_day,
                uint32_t last_day, float offset_celsius);

/// @brief The local day a daily row covers, from its `YYYY-MM-DD` date, or
/// nothing if the date does not read.
std::optional<uint32_t> row_day(const WeatherDailyForecastEntry& row);

} // namespace cold_crash_weather

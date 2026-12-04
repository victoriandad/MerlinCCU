#include "cold_crash_weather.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "alert_controller.h"
#include "date_time_math.h"
#include "pinter_controller.h"
#include "test_framework.h"
#include "weather_extremes.h"

namespace
{

using cold_crash_weather::Rating;

/// @brief 3 Dec 2026, the day three Pinters went into the outhouse.
const uint32_t kToday = static_cast<uint32_t>(date_time_math::days_from_civil(2026, 12U, 3U));

/// @brief Adds a daily row for `day` (days after kToday) with its low and high.
void add_day(HomeAssistantStatus& weather, uint32_t day, float low, float high)
{
    WeatherDailyForecastEntry& row = weather.weather_daily_forecast[weather.weather_daily_forecast_count++];
    const date_time_math::DateTimeParts date = date_time_math::civil_from_epoch_day(kToday + day);
    std::snprintf(row.date_text.data(), row.date_text.size(), "%04d-%02d-%02d", date.year,
                  date.month, date.day);
    row.low_deci_celsius = weather_extremes::to_deci_celsius(low);
    row.high_deci_celsius = weather_extremes::to_deci_celsius(high);
}

/// @brief Adds `count` hourly rows at `celsius`.
void add_hours(HomeAssistantStatus& weather, size_t count, float celsius)
{
    for (size_t i = 0U; i < count; ++i)
    {
        weather.weather_forecast[weather.weather_forecast_count++].deci_celsius =
            weather_extremes::to_deci_celsius(celsius);
    }
}

} // namespace

HOST_TEST(cold_crash_rate_day_follows_the_documented_bands)
{
    EXPECT_TRUE(cold_crash_weather::rate_day(1.0F, 5.0F, 0.0F) == Rating::Good);   // mean 3
    EXPECT_TRUE(cold_crash_weather::rate_day(4.0F, 10.0F, 0.0F) == Rating::Fair);  // mean 7
    EXPECT_TRUE(cold_crash_weather::rate_day(7.0F, 12.0F, 0.0F) == Rating::Warm);  // mean 9.5
    EXPECT_TRUE(cold_crash_weather::rate_day(-1.0F, 6.0F, 0.0F) == Rating::Frost); // low at the line
    EXPECT_TRUE(cold_crash_weather::rate_day(-0.9F, 3.0F, 0.0F) == Rating::Good);
}

HOST_TEST(cold_crash_row_day_reads_the_date_and_refuses_a_bad_one)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 2U, 1.0F, 2.0F);
    EXPECT_EQ(*cold_crash_weather::row_day(weather.weather_daily_forecast[0]), kToday + 2U);
    WeatherDailyForecastEntry bad = {};
    std::snprintf(bad.date_text.data(), bad.date_text.size(), "Thu 03");
    EXPECT_FALSE(cold_crash_weather::row_day(bad).has_value());
}

HOST_TEST(cold_crash_outlook_is_unknown_without_a_clock_or_forecast)
{
    HomeAssistantStatus weather = {};
    EXPECT_TRUE(cold_crash_weather::outlook(weather, kToday, kToday, kToday + 1U, 0.0F).rating == Rating::Unknown);
    add_day(weather, 0U, 2.0F, 5.0F);
    EXPECT_TRUE(cold_crash_weather::outlook(weather, 0U, 0U, 0U, 0.0F).rating == Rating::Unknown);
}

HOST_TEST(cold_crash_outlook_rates_only_the_days_of_the_cold_crash)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, 1.0F, 6.0F);   // Good
    add_day(weather, 1U, 5.0F, 9.0F);   // Fair
    add_day(weather, 3U, 9.0F, 14.0F);  // Warm, after the cold crash ends
    const cold_crash_weather::Outlook outlook =
        cold_crash_weather::outlook(weather, kToday, kToday, kToday + 1U, 0.0F);
    EXPECT_TRUE(outlook.rating == Rating::Fair);
    EXPECT_FALSE(outlook.warm);
    EXPECT_FALSE(outlook.frost_celsius.has_value());
}

HOST_TEST(cold_crash_outlook_warns_of_frost_tonight_from_the_hourly_rows)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, 2.0F, 6.0F);
    add_hours(weather, 10U, 3.0F);
    add_hours(weather, 4U, -2.4F);
    add_hours(weather, 10U, 1.0F);
    const cold_crash_weather::Outlook outlook = cold_crash_weather::outlook(weather, kToday, kToday, kToday, 0.0F);
    EXPECT_TRUE(outlook.rating == Rating::Frost);
    EXPECT_TRUE(outlook.frost_celsius.has_value());
    EXPECT_TRUE(*outlook.frost_celsius < -2.3F && *outlook.frost_celsius > -2.5F);
}

HOST_TEST(cold_crash_outlook_uses_tomorrows_low_without_hourly_rows)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, 2.0F, 6.0F);
    add_day(weather, 1U, -3.0F, 4.0F);
    // The cold crash ends today, but the frost tonight still matters.
    const cold_crash_weather::Outlook outlook = cold_crash_weather::outlook(weather, kToday, kToday, kToday, 0.0F);
    EXPECT_TRUE(outlook.frost_celsius.has_value());
}

HOST_TEST(cold_crash_outlook_is_warm_when_most_days_are)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, 7.0F, 12.0F); // Warm, mean 9.5
    add_day(weather, 1U, 8.0F, 13.0F); // Warm, mean 10.5
    add_day(weather, 2U, 1.0F, 5.0F);  // Good
    const cold_crash_weather::Outlook outlook =
        cold_crash_weather::outlook(weather, kToday, kToday, kToday + 2U, 0.0F);
    EXPECT_TRUE(outlook.warm);
    EXPECT_TRUE(outlook.warm_celsius > 9.9F && outlook.warm_celsius < 10.1F);
    EXPECT_TRUE(outlook.rating == Rating::Warm);
}

HOST_TEST(cold_crash_vessel_key_shows_the_rating_in_place_of_the_ready_date)
{
    ConsoleState state = {};
    state.time_status.synced = true;
    state.time_status.local_epoch_day = kToday;
    std::snprintf(state.pinters[0].label.data(), state.pinters[0].label.size(), "Pinter 1");
    state.pinters[0].state = PinterState::ColdCrash;
    state.pinters[0].cold_crash_start_day = kToday;
    state.pinters[0].planned_cold_crash_days = 1U;
    add_day(state.home_assistant_status, 0U, -3.0F, 4.0F);

    const std::string label =
        pinter_controller::build_slot_softkey_label(state, SoftKeyId::Left1, state.pinters[0]);
    EXPECT_TRUE(label.find("[Crash 1d, Frost]") != std::string::npos);

    // Brewing vessels keep their ready date.
    state.pinters[0].state = PinterState::Brewing;
    state.pinters[0].brew_start_day = kToday;
    state.pinters[0].planned_brewing_days = 5U;
    const std::string brewing =
        pinter_controller::build_slot_softkey_label(state, SoftKeyId::Left1, state.pinters[0]);
    EXPECT_TRUE(brewing.find("ready") != std::string::npos);
}

HOST_TEST(cold_crash_outhouse_offset_warms_the_rating)
{
    // A low of -2 C is frost in the open, not in an outhouse 2 C warmer.
    EXPECT_TRUE(cold_crash_weather::rate_day(-2.0F, 4.0F, 0.0F) == Rating::Frost);
    EXPECT_TRUE(cold_crash_weather::rate_day(-2.0F, 4.0F, 2.0F) == Rating::Good);
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, 2.0F, 6.0F);
    add_hours(weather, 24U, -2.0F);
    EXPECT_TRUE(cold_crash_weather::outlook(weather, kToday, kToday, kToday, 0.0F)
                    .frost_celsius.has_value());
    EXPECT_FALSE(cold_crash_weather::outlook(weather, kToday, kToday, kToday, 2.0F)
                     .frost_celsius.has_value());
}

HOST_TEST(cold_crash_outlook_rates_a_planned_cold_crash_on_its_own_days)
{
    HomeAssistantStatus weather = {};
    add_day(weather, 0U, -4.0F, 2.0F); // Frost today, before it starts
    add_day(weather, 2U, 5.0F, 9.0F);  // Fair
    add_day(weather, 3U, 1.0F, 5.0F);  // Good
    add_hours(weather, 24U, -4.0F);
    const cold_crash_weather::Outlook outlook =
        cold_crash_weather::outlook(weather, kToday, kToday + 2U, kToday + 3U, 0.0F);
    EXPECT_TRUE(outlook.rating == Rating::Fair);
    EXPECT_FALSE(outlook.frost_celsius.has_value());
    // Beyond the forecast: unknown.
    EXPECT_TRUE(cold_crash_weather::outlook(weather, kToday, kToday + 8U, kToday + 9U, 0.0F)
                    .rating == Rating::Unknown);
}

HOST_TEST(cold_crash_vessel_key_shows_fridge_or_the_coming_rating)
{
    ConsoleState state = {};
    state.time_status.synced = true;
    state.time_status.local_epoch_day = kToday;
    std::snprintf(state.pinters[0].label.data(), state.pinters[0].label.size(), "Pinter 1");
    state.pinters[0].state = PinterState::ColdCrash;
    state.pinters[0].cold_crash_start_day = kToday;
    state.pinters[0].planned_cold_crash_days = 2U;
    state.pinters[0].cold_crash_in_fridge = true;
    add_day(state.home_assistant_status, 0U, -3.0F, 4.0F);
    add_day(state.home_assistant_status, 2U, 5.0F, 9.0F);
    add_day(state.home_assistant_status, 3U, 5.0F, 9.0F);
    const std::string fridge =
        pinter_controller::build_slot_softkey_label(state, SoftKeyId::Left1, state.pinters[0]);
    EXPECT_TRUE(fridge.find("[Crash 2d, Fridge]") != std::string::npos);

    // Brewing two more days, then a cold crash the forecast reaches.
    state.pinters[0] = {};
    std::snprintf(state.pinters[0].label.data(), state.pinters[0].label.size(), "Pinter 1");
    state.pinters[0].state = PinterState::Brewing;
    state.pinters[0].brew_start_day = kToday - 5U;
    state.pinters[0].planned_brewing_days = 7U;
    state.pinters[0].planned_cold_crash_days = 1U;
    const std::string coming =
        pinter_controller::build_slot_softkey_label(state, SoftKeyId::Left1, state.pinters[0]);
    EXPECT_TRUE(coming.find("[Brew 2d, Crash Fair]") != std::string::npos);
}

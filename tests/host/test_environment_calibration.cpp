#include "environment_calibration.h"

#include <cstring>

#include "local_conditions.h"
#include "tap_to_wake.h"
#include "test_framework.h"

using environment_calibration::apply;
using environment_calibration::Calibration;
using environment_calibration::Reading;

namespace
{

// merlinccu1 on the bench, 2026-11-29: the sensor read 22.77 C and 44.5 %
// beside a thermostat showing 19.5 C.
constexpr Reading kBenchReading = {
    .temperature_centi_celsius = 2277,
    .humidity_milli_percent = 44500U,
    .pressure_pa = 101250U,
};

} // namespace

HOST_TEST(calibration_of_zero_leaves_the_reading_as_measured)
{
    const Reading room = apply(kBenchReading, {.temperature_offset_deci_celsius = 0, .height_m = 0});
    EXPECT_EQ(room.temperature_centi_celsius, kBenchReading.temperature_centi_celsius);
    EXPECT_EQ(room.humidity_milli_percent, kBenchReading.humidity_milli_percent);
    EXPECT_EQ(room.pressure_pa, kBenchReading.pressure_pa);
}

HOST_TEST(temperature_offset_cools_the_reading_and_raises_humidity)
{
    const Reading room =
        apply(kBenchReading, {.temperature_offset_deci_celsius = -33, .height_m = 0});
    EXPECT_EQ(room.temperature_centi_celsius, 1947);
    // Same water vapour in cooler air: 44.5 % at 22.77 C is 54.4 % at 19.47 C.
    EXPECT_TRUE(room.humidity_milli_percent > 54200U && room.humidity_milli_percent < 54600U);
    EXPECT_EQ(room.pressure_pa, kBenchReading.pressure_pa);
}

HOST_TEST(corrected_humidity_never_passes_saturation)
{
    const Reading damp = {.temperature_centi_celsius = 2500,
                          .humidity_milli_percent = 95000U,
                          .pressure_pa = 101325U};
    const Reading room = apply(damp, {.temperature_offset_deci_celsius = -100, .height_m = 0});
    EXPECT_EQ(room.humidity_milli_percent, 100000U);
}

HOST_TEST(height_reduces_pressure_to_sea_level)
{
    // About 12 hPa per 100 m near sea level.
    const Reading room =
        apply(kBenchReading, {.temperature_offset_deci_celsius = 0, .height_m = 100});
    EXPECT_TRUE(room.pressure_pa > 102440U && room.pressure_pa < 102480U);
    EXPECT_EQ(room.temperature_centi_celsius, kBenchReading.temperature_centi_celsius);
}

HOST_TEST(temperature_offset_parses_signed_tenths)
{
    int16_t value = 99;
    EXPECT_TRUE(environment_calibration::parse_temperature_offset("-3.3", &value));
    EXPECT_EQ(value, -33);
    EXPECT_TRUE(environment_calibration::parse_temperature_offset("+1", &value));
    EXPECT_EQ(value, 10);
    EXPECT_TRUE(environment_calibration::parse_temperature_offset("0.5", &value));
    EXPECT_EQ(value, 5);
    EXPECT_TRUE(environment_calibration::parse_temperature_offset("-10.0", &value));
    EXPECT_EQ(value, -100);
    EXPECT_TRUE(environment_calibration::parse_temperature_offset("2.", &value));
    EXPECT_EQ(value, 20);
}

HOST_TEST(temperature_offset_rejects_bad_text_and_keeps_the_old_value)
{
    int16_t value = 7;
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("", &value));
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("-", &value));
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("3.25", &value));
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("10.1", &value));
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("abc", &value));
    EXPECT_FALSE(environment_calibration::parse_temperature_offset("1 C", &value));
    EXPECT_EQ(value, 7);
}

HOST_TEST(offset_is_worked_out_from_a_thermometer_reading)
{
    // The bench case: thermostat 19.5 C, sensor 22.77 C.
    EXPECT_TRUE(environment_calibration::offset_from_reference(195, 2277) == int16_t{-33});
    EXPECT_TRUE(environment_calibration::offset_from_reference(200, 1950) == int16_t{5});
    EXPECT_TRUE(environment_calibration::offset_from_reference(195, 2274) == int16_t{-32});
    // A 12 C difference is a wrong reading or a fault, not self-heating.
    EXPECT_FALSE(environment_calibration::offset_from_reference(100, 2277).has_value());
}

HOST_TEST(reference_temperature_parses_a_room_reading)
{
    int16_t value = 0;
    EXPECT_TRUE(environment_calibration::parse_reference_temperature("19.5", &value));
    EXPECT_EQ(value, 195);
    EXPECT_TRUE(environment_calibration::parse_reference_temperature("-5", &value));
    EXPECT_EQ(value, -50);
    EXPECT_FALSE(environment_calibration::parse_reference_temperature("51", &value));
    EXPECT_FALSE(environment_calibration::parse_reference_temperature("19.55", &value));
    EXPECT_EQ(value, -50);
}

HOST_TEST(height_parses_whole_metres_in_range)
{
    int16_t value = 0;
    EXPECT_TRUE(environment_calibration::parse_height("95", &value));
    EXPECT_EQ(value, 95);
    EXPECT_TRUE(environment_calibration::parse_height("-2", &value));
    EXPECT_EQ(value, -2);
    EXPECT_FALSE(environment_calibration::parse_height("3001", &value));
    EXPECT_FALSE(environment_calibration::parse_height("95.5", &value));
    EXPECT_FALSE(environment_calibration::parse_height("", &value));
    EXPECT_EQ(value, -2);
}

HOST_TEST(voc_index_bands_read_in_plain_words)
{
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(1U), "Fresh") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(79U), "Fresh") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(80U), "Normal") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(150U), "Normal") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(151U), "Stale") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(250U), "Stale") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(251U), "Poor") == 0);
    EXPECT_TRUE(std::strcmp(local_conditions::voc_band_text(500U), "Poor") == 0);
}

HOST_TEST(air_quality_shows_learning_until_the_index_starts)
{
    environment_sensor_manager::EnvironmentSensorStatus sensor = {};
    sensor.enabled = true;
    char text[16] = {};

    local_conditions::format_air_quality(sensor, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "-") == 0);

    sensor.air_quality_raw_valid = true;
    local_conditions::format_air_quality(sensor, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "Learning") == 0);
    EXPECT_TRUE(local_conditions::metric_has_data(LocalConditionMetric::AirQuality, sensor));

    sensor.voc_index_valid = true;
    sensor.voc_index = 112U;
    local_conditions::format_air_quality(sensor, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "Normal") == 0);
    local_conditions::format_voc_index(sensor, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "112") == 0);
}

HOST_TEST(home_assistant_states_are_bare_numbers_or_none)
{
    using local_conditions::RoomReading;
    environment_sensor_manager::EnvironmentSensorStatus sensor = {};
    sensor.enabled = true;
    char text[16] = {};
    const auto state = [&](RoomReading reading)
    {
        local_conditions::format_home_assistant_state(reading, sensor, text, sizeof(text));
        return text;
    };

    // No reading yet: HA shows unknown.
    EXPECT_TRUE(std::strcmp(state(RoomReading::Temperature), "None") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::VocIndex), "None") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::AirQuality), "None") == 0);

    sensor.bme_reading_valid = true;
    sensor.bme_temperature_centi_celsius = 2146;
    sensor.bme_humidity_milli_percent = 47349U;
    sensor.bme_pressure_pa = 101155U;
    EXPECT_TRUE(std::strcmp(state(RoomReading::Temperature), "21.5") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::Humidity), "47.3") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::Pressure), "1011.6") == 0);
    sensor.bme_temperature_centi_celsius = -255;
    EXPECT_TRUE(std::strcmp(state(RoomReading::Temperature), "-2.6") == 0);
    sensor.bme_temperature_centi_celsius = -4;
    EXPECT_TRUE(std::strcmp(state(RoomReading::Temperature), "0.0") == 0);

    sensor.air_quality_raw_valid = true;
    EXPECT_TRUE(std::strcmp(state(RoomReading::AirQuality), "learning") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::VocIndex), "None") == 0);
    sensor.voc_index_valid = true;
    sensor.voc_index = 251U;
    EXPECT_TRUE(std::strcmp(state(RoomReading::AirQuality), "poor") == 0);
    EXPECT_TRUE(std::strcmp(state(RoomReading::VocIndex), "251") == 0);

    sensor.enabled = false;
    EXPECT_TRUE(std::strcmp(state(RoomReading::Humidity), "None") == 0);
}

HOST_TEST(tap_to_wake_settings_round_trip_through_the_form)
{
    for (const TapToWake setting : tap_to_wake::kSettings)
    {
        const std::optional<TapToWake> parsed = tap_to_wake::parse(tap_to_wake::token(setting));
        EXPECT_TRUE(parsed.has_value() && *parsed == setting);
    }
    EXPECT_FALSE(tap_to_wake::parse("Medium").has_value());
    EXPECT_FALSE(tap_to_wake::parse("").has_value());
    EXPECT_TRUE(std::strcmp(tap_to_wake::name(TapToWake::Medium), "Medium") == 0);
}

HOST_TEST(tap_to_wake_high_needs_the_lightest_tap)
{
    EXPECT_EQ(tap_to_wake::threshold_milli_g(TapToWake::Off), 0U);
    EXPECT_TRUE(tap_to_wake::threshold_milli_g(TapToWake::High) <
                tap_to_wake::threshold_milli_g(TapToWake::Medium));
    EXPECT_TRUE(tap_to_wake::threshold_milli_g(TapToWake::Medium) <
                tap_to_wake::threshold_milli_g(TapToWake::Low));
    // The chip's comparator tops out at 1020 mg.
    EXPECT_TRUE(tap_to_wake::threshold_milli_g(TapToWake::Low) <= 1020U);
}

HOST_TEST(temperature_offset_formats_with_one_decimal)
{
    char text[12] = {};
    environment_calibration::format_temperature_offset(-33, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "-3.3") == 0);
    environment_calibration::format_temperature_offset(-5, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "-0.5") == 0);
    environment_calibration::format_temperature_offset(0, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "0.0") == 0);
    environment_calibration::format_temperature_offset(12, text, sizeof(text));
    EXPECT_TRUE(std::strcmp(text, "1.2") == 0);
}

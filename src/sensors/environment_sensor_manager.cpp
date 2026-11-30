#include "environment_sensor_manager.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <tuple>

#include "bme_environmental_sensor.h"
#include "config_manager.h"
#include "environment_calibration.h"
#include "hardware/i2c.h"
#include "i2c_bus.h"
#include "icm20948_motion_sensor.h"
#include "pico/error.h"
#include "pico/stdlib.h"
#include "sgp40_air_quality_sensor.h"
#include "tap_to_wake.h"

// A C library whose header declares no C linkage of its own.
extern "C"
{
#include "sensirion_gas_index_algorithm.h"
}

#if __has_include("environment_sensor_config.h")
#include "environment_sensor_config.h"
#else
inline constexpr bool ENVIRONMENT_SENSOR_ENABLED = false;
inline constexpr int ENVIRONMENT_SENSOR_I2C_BUS = 0;
inline constexpr int ENVIRONMENT_SENSOR_I2C_SDA_GPIO = 20;
inline constexpr int ENVIRONMENT_SENSOR_I2C_SCL_GPIO = 21;
inline constexpr uint32_t ENVIRONMENT_SENSOR_I2C_BAUDRATE_HZ = 100000U;
#endif

namespace environment_sensor_manager
{
namespace
{

struct ExpectedDevice
{
    EnvironmentSensorDevice device;
    uint8_t address;
    const char* label;
};

inline constexpr uint8_t kBmeI2cAddress = 0x76U;
inline constexpr uint8_t kSgp40I2cAddress = 0x59U;
inline constexpr uint8_t kIcmI2cAddress = 0x68U;

constexpr std::array<ExpectedDevice, kEnvironmentSensorDeviceCount> kWaveshareDevices = {{
    {EnvironmentSensorDevice::Tsl2591, 0x29U, "TSL2591"},
    {EnvironmentSensorDevice::Bme280OrBme680, kBmeI2cAddress, "BME280/BME680"},
    {EnvironmentSensorDevice::Icm20948, kIcmI2cAddress, "ICM20948"},
    {EnvironmentSensorDevice::Ltr390, 0x53U, "LTR390"},
    {EnvironmentSensorDevice::Sgp40, kSgp40I2cAddress, "SGP40"},
}};

inline constexpr uint32_t kInitialScanDelayMs = 10000U;
inline constexpr uint32_t kDiscoveryScanIntervalMs = 30000U;
inline constexpr uint32_t kLocalConditionHistoryBucketIntervalMs = 5U * 60U * 1000U;
inline constexpr uint32_t kProbeTimeoutUs = 1000U;
inline constexpr uint32_t kSensorRegisterTimeoutUs = 5000U;
inline constexpr uint32_t kSgp40RegisterTimeoutUs = 10000U;
// A Tap Test stream read moves 96 bytes, about 2.2 ms at 400 kHz, but the
// timeout runs on the clock while Wi-Fi interrupts can hold the core, and
// 5 ms timed out on merlinccu1 (#223).
inline constexpr uint32_t kMotionRegisterTimeoutUs = 20000U;
inline constexpr uint32_t kMillisecondsPerSecond = 1000U;

sensors::I2cBus g_bus;
sensors::BmeEnvironmentalSensor g_bme_sensor;
sensors::Sgp40AirQualitySensor g_sgp40_sensor;
sensors::Icm20948MotionSensor g_motion_sensor;

// Tap to wake (#223). The tap latch is read every 40 ms: a tap wakes the
// screen within about that. Each read took 0.12 ms on merlinccu1 at 400 kHz
// I2C (2026-11-30), about 0.3% of the main loop's time.
inline constexpr uint32_t kTapPollIntervalMs = 40U;
// Taps in the first moments after a start are the filter settling.
inline constexpr uint32_t kTapSettleMs = 200U;
// A chip that would not start or stopped answering is tried again this often.
inline constexpr uint32_t kTapRetryIntervalMs = 30000U;
bool g_motion_started = false;
// The threshold the chip is set to; differs from the saved one during a
// Tap Test.
uint16_t g_motion_threshold_milli_g = tap_to_wake::kOff;
absolute_time_t g_next_tap_poll_time{};
absolute_time_t g_tap_settled_time{};
absolute_time_t g_next_motion_start_time{};
bool g_tap_pending = false;

// Tap Test (#223): what the page asked for, and the stream it is shown.
bool g_tap_test_requested = false;
uint16_t g_tap_test_threshold_milli_g = tap_to_wake::kDefaultMilliG;
bool g_stream_started = false;
TapTrace g_tap_trace{};
// The sample before the next one read, for the sample-to-sample jolt.
sensors::Icm20948MotionSensor::Sample g_previous_sample{};
bool g_previous_sample_valid = false;
// The bucket being filled: its largest jolt so far, and when it closes.
uint16_t g_bucket_peak_milli_g = 0U;
absolute_time_t g_bucket_end_time{};
// Room for 90 ms of samples at 1125 Hz, more than the loop leaves between
// reads; the rest stays queued in the chip until the next loop. Reading
// them took about 6 ms of each 30 ms loop on merlinccu1 (2026-11-30), so
// only the Tap Test page streams.
inline constexpr size_t kStreamReadCapacity = 100U;
std::array<sensors::Icm20948MotionSensor::Sample, kStreamReadCapacity> g_stream_samples{};
// Sensirion's VOC Index algorithm (#157), fed one raw SGP40 reading per
// sample. Sensirion tested it at 1 s and 10 s intervals; ours is 10 s.
GasIndexAlgorithmParams g_voc_algorithm{};
static_assert(kLocalConditionSampleIntervalMs == 10000U,
              "the VOC Index algorithm is only tested at 1 s and 10 s samples");
EnvironmentSensorStatus g_status{};
absolute_time_t g_next_scan_time{};
absolute_time_t g_next_local_condition_sample_time{};
absolute_time_t g_next_local_condition_history_bucket_time{};
bool g_scan_requested = false;
bool g_initialised = false;
uint16_t g_bme_bucket_sample_count = 0U;
int64_t g_bme_temperature_bucket_sum = 0;
uint64_t g_bme_pressure_bucket_sum_pa = 0U;
uint64_t g_bme_humidity_bucket_sum_milli_percent = 0U;
uint16_t g_air_quality_bucket_sample_count = 0U;
uint32_t g_voc_index_bucket_sum = 0U;
// Bumped on every history append, so change detection can see a new point
// without keeping a copy of the history arrays to compare against.
uint32_t g_history_revision = 0U;

/// @brief Returns the Pico SDK I2C instance selected by local configuration.
i2c_inst_t* selected_i2c_instance()
{
    if (ENVIRONMENT_SENSOR_I2C_BUS == 0)
    {
        return i2c0;
    }
    if (ENVIRONMENT_SENSOR_I2C_BUS == 1)
    {
        return i2c1;
    }
    return nullptr;
}

/// @brief Clears in-progress five-minute average buckets without touching history.
void reset_history_buckets()
{
    g_bme_bucket_sample_count = 0U;
    g_bme_temperature_bucket_sum = 0;
    g_bme_pressure_bucket_sum_pa = 0U;
    g_bme_humidity_bucket_sum_milli_percent = 0U;
    g_air_quality_bucket_sample_count = 0U;
    g_voc_index_bucket_sum = 0U;
}

/// @brief Rebuilds the static parts of the public discovery snapshot.
void reset_status()
{
    g_status = {};
    g_status.enabled = ENVIRONMENT_SENSOR_ENABLED;
    g_status.board = ENVIRONMENT_SENSOR_ENABLED
                         ? EnvironmentSensorBoard::WavesharePicoEnvironmentSensor
                         : EnvironmentSensorBoard::None;
    g_status.health = ENVIRONMENT_SENSOR_ENABLED ? EnvironmentSensorHealth::BusReady
                                                 : EnvironmentSensorHealth::Disabled;
    g_status.i2c_bus = static_cast<int8_t>(ENVIRONMENT_SENSOR_I2C_BUS);
    g_status.sda_gpio = static_cast<int8_t>(ENVIRONMENT_SENSOR_I2C_SDA_GPIO);
    g_status.scl_gpio = static_cast<int8_t>(ENVIRONMENT_SENSOR_I2C_SCL_GPIO);
    g_status.baudrate_hz = ENVIRONMENT_SENSOR_I2C_BAUDRATE_HZ;
    g_status.bme_variant = EnvironmentBmeVariant::NotChecked;
    g_status.bme_chip_id = 0U;
    g_status.bme_last_error = PICO_ERROR_NONE;
    g_status.bme_reading_valid = false;
    g_status.bme_temperature_centi_celsius = 0;
    g_status.bme_pressure_pa = 0U;
    g_status.bme_humidity_milli_percent = 0U;
    g_status.bme_raw_temperature_centi_celsius = 0;
    g_status.bme_raw_pressure_pa = 0U;
    g_status.bme_raw_humidity_milli_percent = 0U;
    g_status.temperature_offset_deci_celsius = 0;
    g_status.height_m = 0;
    g_status.bme_last_read_ms = 0U;
    g_status.bme_read_error = PICO_ERROR_NONE;
    g_status.bme_history_count = 0U;
    g_status.bme_temperature_history_centi_celsius.fill(0);
    g_status.bme_pressure_history_deci_hpa.fill(0U);
    g_status.bme_humidity_history_centi_percent.fill(0U);
    g_status.air_quality_raw_valid = false;
    g_status.air_quality_raw_signal = 0U;
    g_status.voc_index_valid = false;
    g_status.voc_index = 0U;
    g_status.air_quality_last_read_ms = 0U;
    g_status.air_quality_read_error = PICO_ERROR_NONE;
    g_status.air_quality_history_count = 0U;
    g_status.voc_index_history.fill(0U);
    reset_history_buckets();

    for (std::size_t index = 0; index < kWaveshareDevices.size(); ++index)
    {
        g_status.devices[index] = {
            .device = kWaveshareDevices[index].device,
            .i2c_address = kWaveshareDevices[index].address,
            .detected = false,
        };
    }
}

/// @brief Returns a bitmask of which expected devices are detected.
uint32_t detected_device_mask(const EnvironmentSensorStatus& status)
{
    uint32_t mask = 0U;
    for (std::size_t index = 0; index < status.devices.size(); ++index)
    {
        if (status.devices[index].detected)
        {
            mask |= 1UL << index;
        }
    }
    return mask;
}

/// @brief Returns the fields that matter to consumers of `update()`.
/// @details Compared before and after each step instead of copying the whole
/// status. The status carries the 24-hour histories (about 2 KB), and two
/// copies in one call chain overflowed the 4 KB core-0 stack (#164). The
/// history contents are stood in for by `g_history_revision`.
auto visible_state(const EnvironmentSensorStatus& status)
{
    return std::make_tuple(
        status.enabled, status.board, status.health, status.detected_device_count,
        status.last_error, status.bme_variant, status.bme_chip_id, status.bme_last_error,
        status.bme_reading_valid, status.bme_temperature_centi_celsius, status.bme_pressure_pa,
        status.bme_humidity_milli_percent, status.bme_raw_temperature_centi_celsius,
        status.bme_raw_pressure_pa, status.bme_raw_humidity_milli_percent,
        status.temperature_offset_deci_celsius, status.height_m, status.bme_last_read_ms,
        status.bme_read_error,
        status.bme_history_count, status.air_quality_raw_valid, status.air_quality_raw_signal,
        status.voc_index_valid, status.voc_index, status.air_quality_last_read_ms,
        status.air_quality_read_error,
        status.air_quality_history_count, g_history_revision, detected_device_mask(status),
        status.tap_threshold_milli_g, status.tap_listening, status.tap_error, status.last_tap_ms);
}

/// @brief Converts the concrete BME probe result into the public manager status enum.
EnvironmentBmeVariant bme_variant_from_status(
    const sensors::BmeEnvironmentalSensorStatus& bme_status)
{
    switch (bme_status.state)
    {
    case sensors::BmeEnvironmentalSensorState::Unprobed:
        return EnvironmentBmeVariant::NotChecked;
    case sensors::BmeEnvironmentalSensorState::Missing:
        return EnvironmentBmeVariant::Missing;
    case sensors::BmeEnvironmentalSensorState::Present:
        if (bme_status.kind == sensors::BmeEnvironmentalSensorKind::Bme280)
        {
            return EnvironmentBmeVariant::Bme280;
        }
        if (bme_status.kind == sensors::BmeEnvironmentalSensorKind::Bme680)
        {
            return EnvironmentBmeVariant::Bme680;
        }
        return EnvironmentBmeVariant::Unknown;
    case sensors::BmeEnvironmentalSensorState::Unsupported:
        return EnvironmentBmeVariant::Unknown;
    case sensors::BmeEnvironmentalSensorState::Fault:
        return EnvironmentBmeVariant::Fault;
    }

    return EnvironmentBmeVariant::Unknown;
}

/// @brief Converts pascals to the compact tenths-of-hPa history unit.
uint16_t pressure_pa_to_deci_hpa(uint32_t pressure_pa)
{
    return static_cast<uint16_t>(std::min<uint32_t>((pressure_pa + 5U) / 10U, 65535U));
}

/// @brief Converts milli-percent relative humidity to the compact centi-percent unit.
uint16_t humidity_milli_percent_to_centi_percent(uint32_t humidity_milli_percent)
{
    return static_cast<uint16_t>(std::min<uint32_t>((humidity_milli_percent + 5U) / 10U, 10000U));
}

/// @brief Appends one five-minute BME280 average to the compact rolling history arrays.
void append_bme_history(EnvironmentSensorStatus& status, int16_t temperature_centi_celsius,
                        uint16_t pressure_deci_hpa, uint16_t humidity_centi_percent)
{
    ++g_history_revision;
    if (status.bme_history_count < kLocalConditionHistoryPointCount)
    {
        const std::size_t index = status.bme_history_count;
        status.bme_temperature_history_centi_celsius[index] = temperature_centi_celsius;
        status.bme_pressure_history_deci_hpa[index] = pressure_deci_hpa;
        status.bme_humidity_history_centi_percent[index] = humidity_centi_percent;
        ++status.bme_history_count;
        return;
    }

    for (std::size_t index = 1U; index < kLocalConditionHistoryPointCount; ++index)
    {
        status.bme_temperature_history_centi_celsius[index - 1U] =
            status.bme_temperature_history_centi_celsius[index];
        status.bme_pressure_history_deci_hpa[index - 1U] =
            status.bme_pressure_history_deci_hpa[index];
        status.bme_humidity_history_centi_percent[index - 1U] =
            status.bme_humidity_history_centi_percent[index];
    }

    const std::size_t last_index = kLocalConditionHistoryPointCount - 1U;
    status.bme_temperature_history_centi_celsius[last_index] = temperature_centi_celsius;
    status.bme_pressure_history_deci_hpa[last_index] = pressure_deci_hpa;
    status.bme_humidity_history_centi_percent[last_index] = humidity_centi_percent;
}

/// @brief Adds the latest calibrated BME280 reading to the in-progress
/// five-minute average, so the graphs show the room, not the sensor.
void accumulate_bme_history_sample(const EnvironmentSensorStatus& status)
{
    ++g_bme_bucket_sample_count;
    g_bme_temperature_bucket_sum += status.bme_temperature_centi_celsius;
    g_bme_pressure_bucket_sum_pa += status.bme_pressure_pa;
    g_bme_humidity_bucket_sum_milli_percent += status.bme_humidity_milli_percent;
}

/// @brief Appends one five-minute average VOC Index to graph history.
void append_air_quality_history(EnvironmentSensorStatus& status, uint16_t voc_index)
{
    ++g_history_revision;
    if (status.air_quality_history_count < kLocalConditionHistoryPointCount)
    {
        status.voc_index_history[status.air_quality_history_count] = voc_index;
        ++status.air_quality_history_count;
        return;
    }

    for (std::size_t index = 1U; index < kLocalConditionHistoryPointCount; ++index)
    {
        status.voc_index_history[index - 1U] = status.voc_index_history[index];
    }

    status.voc_index_history[kLocalConditionHistoryPointCount - 1U] = voc_index;
}

/// @brief Adds one VOC Index to the in-progress five-minute average.
void accumulate_air_quality_history_sample(uint16_t voc_index)
{
    ++g_air_quality_bucket_sample_count;
    g_voc_index_bucket_sum += voc_index;
}

/// @brief Commits due five-minute averages into the 24-hour graph history.
/// @details The UI keeps live values separately. Histories are intentionally
/// averaged into compact buckets to avoid noisy spot checks and to keep memory
/// use bounded as the visible time range grows.
bool append_due_history_buckets(EnvironmentSensorStatus& status)
{
    if (absolute_time_diff_us(get_absolute_time(), g_next_local_condition_history_bucket_time) > 0)
    {
        return false;
    }

    const auto previous = visible_state(status);
    if (g_bme_bucket_sample_count > 0U)
    {
        const int32_t average_temperature = static_cast<int32_t>(
            g_bme_temperature_bucket_sum / static_cast<int64_t>(g_bme_bucket_sample_count));
        const uint32_t average_pressure = static_cast<uint32_t>(
            g_bme_pressure_bucket_sum_pa / static_cast<uint64_t>(g_bme_bucket_sample_count));
        const uint32_t average_humidity = static_cast<uint32_t>(
            g_bme_humidity_bucket_sum_milli_percent /
            static_cast<uint64_t>(g_bme_bucket_sample_count));
        append_bme_history(status,
                           static_cast<int16_t>(
                               std::clamp<int32_t>(average_temperature, -32768, 32767)),
                           pressure_pa_to_deci_hpa(average_pressure),
                           humidity_milli_percent_to_centi_percent(average_humidity));
    }

    if (g_air_quality_bucket_sample_count > 0U)
    {
        const auto average_index =
            static_cast<uint16_t>(g_voc_index_bucket_sum / g_air_quality_bucket_sample_count);
        append_air_quality_history(status, average_index);
    }

    reset_history_buckets();
    g_next_local_condition_history_bucket_time =
        make_timeout_time_ms(kLocalConditionHistoryBucketIntervalMs);
    return visible_state(status) != previous;
}

/// @brief Samples only the BME280 once discovery has confirmed it is present.
/// @details This keeps graph data fresh without re-probing every board address
/// on each sample tick.
void sample_bme280(EnvironmentSensorStatus& status, uint32_t sample_time_ms)
{
    if (status.bme_variant != EnvironmentBmeVariant::Bme280)
    {
        return;
    }

    const sensors::BmeEnvironmentalReading reading = g_bme_sensor.read_environment();
    status.bme_reading_valid = reading.valid;
    status.bme_raw_temperature_centi_celsius = reading.temperature_centi_celsius;
    status.bme_raw_pressure_pa = reading.pressure_pa;
    status.bme_raw_humidity_milli_percent = reading.humidity_milli_percent;
    status.bme_read_error = reading.last_error;

    // Read every sample, so a calibration saved on the web page applies at
    // the next reading without a restart (#157).
    const RuntimeConfig& settings = config_manager::settings();
    const environment_calibration::Calibration calibration = {
        .temperature_offset_deci_celsius = settings.environment_temperature_offset_deci_celsius,
        .height_m = settings.environment_height_m,
    };
    status.temperature_offset_deci_celsius = calibration.temperature_offset_deci_celsius;
    status.height_m = calibration.height_m;
    const environment_calibration::Reading room = environment_calibration::apply(
        {
            .temperature_centi_celsius = reading.temperature_centi_celsius,
            .humidity_milli_percent = reading.humidity_milli_percent,
            .pressure_pa = reading.pressure_pa,
        },
        calibration);
    status.bme_temperature_centi_celsius = room.temperature_centi_celsius;
    status.bme_pressure_pa = room.pressure_pa;
    status.bme_humidity_milli_percent = room.humidity_milli_percent;

    if (reading.valid)
    {
        status.bme_last_read_ms = sample_time_ms;
        accumulate_bme_history_sample(status);
    }
    else if (status.last_error == PICO_ERROR_NONE)
    {
        status.last_error = reading.last_error;
    }
}

/// @brief Samples the SGP40 raw VOC signal after discovery has found the sensor.
void sample_sgp40(EnvironmentSensorStatus& status, uint32_t sample_time_ms)
{
    // The SGP40 shares the BME280's warm air, so it is compensated with the
    // sensor's own readings, not the calibrated room values.
    const sensors::Sgp40AirQualityReading reading = g_sgp40_sensor.read_raw_signal(
        status.bme_raw_temperature_centi_celsius, status.bme_raw_humidity_milli_percent,
        status.bme_reading_valid);
    status.air_quality_raw_valid = reading.valid;
    status.air_quality_raw_signal = reading.raw_signal;
    status.air_quality_read_error = reading.last_error;

    if (reading.valid)
    {
        // Index 0 means the algorithm is still in its start-up blackout.
        int32_t voc_index = 0;
        GasIndexAlgorithm_process(&g_voc_algorithm, static_cast<int32_t>(reading.raw_signal),
                                  &voc_index);
        status.voc_index = static_cast<uint16_t>(std::clamp<int32_t>(voc_index, 0, 500));
        status.voc_index_valid = status.voc_index > 0U;
        status.air_quality_last_read_ms = sample_time_ms;
        if (status.voc_index_valid)
        {
            accumulate_air_quality_history_sample(status.voc_index);
        }
    }
    else
    {
        status.voc_index_valid = false;
        if (status.last_error == PICO_ERROR_NONE)
        {
            status.last_error = reading.last_error;
        }
    }
}

/// @brief Samples all local-condition sensors that are ready for periodic data.
bool sample_local_conditions(EnvironmentSensorStatus& status, uint32_t sample_time_ms)
{
    const auto previous = visible_state(status);
    sample_bme280(status, sample_time_ms);
    sample_sgp40(status, sample_time_ms);
    (void)append_due_history_buckets(status);
    return visible_state(status) != previous;
}

/// @brief Probes the expected Waveshare board addresses and updates status.
bool scan_expected_devices()
{
    // Updated in place: a working copy of the status (about 2 KB with its
    // histories) does not fit on the core-0 stack (#164).
    const auto previous = visible_state(g_status);
    EnvironmentSensorStatus& next = g_status;
    next.detected_device_count = 0;
    next.last_error = PICO_ERROR_NONE;
    next.last_scan_ms = to_ms_since_boot(get_absolute_time());
    std::array<int, kWaveshareDevices.size()> probe_errors = {};

    for (std::size_t index = 0; index < kWaveshareDevices.size(); ++index)
    {
        int result = PICO_ERROR_NONE;
        bool detected = false;
        if (kWaveshareDevices[index].device == EnvironmentSensorDevice::Bme280OrBme680)
        {
            const sensors::BmeEnvironmentalSensorStatus bme_status = g_bme_sensor.probe();
            next.bme_variant = bme_variant_from_status(bme_status);
            next.bme_chip_id = bme_status.chip_id;
            next.bme_last_error = bme_status.last_error;
            result = bme_status.last_error;
            detected = bme_status.state == sensors::BmeEnvironmentalSensorState::Present;
            next.bme_reading_valid = false;
            next.bme_read_error = PICO_ERROR_NONE;
        }
        else
        {
            detected =
                g_bus.probe_read(kWaveshareDevices[index].address, kProbeTimeoutUs, result);
        }
        next.devices[index].detected = detected;
        probe_errors[index] = result;
    }

    (void)sample_local_conditions(next, next.last_scan_ms);
    for (EnvironmentSensorPresence& presence : next.devices)
    {
        if (presence.device == EnvironmentSensorDevice::Sgp40 && next.air_quality_raw_valid)
        {
            presence.detected = true;
        }
    }

    // The SGP40 does not ACK a bare one-byte read, so its probe fails even
    // when it is fitted; a valid raw signal above proves it is there. Take
    // the error only from devices still missing, so a working board shows
    // no error. A missing device's probe error outranks a read error.
    for (std::size_t index = 0; index < next.devices.size(); ++index)
    {
        if (!next.devices[index].detected && probe_errors[index] != PICO_ERROR_NONE)
        {
            next.last_error = probe_errors[index];
            break;
        }
    }

    next.detected_device_count = 0U;
    for (const EnvironmentSensorPresence& presence : next.devices)
    {
        if (presence.detected)
        {
            ++next.detected_device_count;
        }
    }

    if (next.detected_device_count == kEnvironmentSensorDeviceCount)
    {
        next.health = EnvironmentSensorHealth::BoardDetected;
        ++next.successful_scan_count;
    }
    else if (next.detected_device_count > 0U)
    {
        next.health = EnvironmentSensorHealth::Partial;
        ++next.failed_scan_count;
    }
    else
    {
        next.health = EnvironmentSensorHealth::BoardMissing;
        ++next.failed_scan_count;
    }

    const bool changed = visible_state(g_status) != previous;
    g_next_scan_time = make_timeout_time_ms(kDiscoveryScanIntervalMs);
    g_next_local_condition_sample_time = make_timeout_time_ms(kLocalConditionSampleIntervalMs);
    if (absolute_time_diff_us(get_absolute_time(), g_next_local_condition_history_bucket_time) <= 0)
    {
        g_next_local_condition_history_bucket_time =
            make_timeout_time_ms(kLocalConditionHistoryBucketIntervalMs);
    }

    if (changed)
    {
        std::printf("Environment sensor discovery: %u/%u devices present, health=%u, err=%d\n",
                    static_cast<unsigned int>(g_status.detected_device_count),
                    static_cast<unsigned int>(kEnvironmentSensorDeviceCount),
                    static_cast<unsigned int>(g_status.health), g_status.last_error);
    }

    return changed;
}

/// @brief True once `deadline` has passed.
bool reached(absolute_time_t now, absolute_time_t deadline)
{
    return absolute_time_diff_us(now, deadline) <= 0;
}

/// @brief True when the last discovery scan found `device`.
bool device_detected(EnvironmentSensorDevice device)
{
    return std::any_of(g_status.devices.begin(), g_status.devices.end(),
                       [device](const EnvironmentSensorPresence& presence)
                       { return presence.device == device && presence.detected; });
}

/// @brief Ends the Tap Test stream, if one is running.
void stop_tap_stream()
{
    if (g_stream_started)
    {
        (void)g_motion_sensor.stop_stream();
        g_stream_started = false;
    }
    g_tap_trace.active = false;
}

/// @brief Stops listening after `error` in `step`, and tries again later.
void motion_failed(int error, const char* step, absolute_time_t now)
{
    std::printf("Tap to wake: motion sensor error %d (%s)\n", error, step);
    g_motion_started = false;
    g_stream_started = false;
    g_tap_trace.active = false;
    g_status.tap_listening = false;
    g_status.tap_error = error;
    g_next_motion_start_time = delayed_by_ms(now, kTapRetryIntervalMs);
}

/// @brief Adds one point to the Tap Test graph, dropping the oldest when full.
void push_tap_trace_point(uint16_t peak_milli_g)
{
    if (g_tap_trace.point_count < kTapTracePointCount)
    {
        g_tap_trace.peak_milli_g[g_tap_trace.point_count] = peak_milli_g;
        ++g_tap_trace.point_count;
        return;
    }
    std::copy(g_tap_trace.peak_milli_g.begin() + 1, g_tap_trace.peak_milli_g.end(),
              g_tap_trace.peak_milli_g.begin());
    g_tap_trace.peak_milli_g.back() = peak_milli_g;
}

/// @brief Largest change on any axis from `before` to `after`, in
/// thousandths of g: what the chip's tap comparator measures.
uint16_t jolt_milli_g(const sensors::Icm20948MotionSensor::Sample& before,
                      const sensors::Icm20948MotionSensor::Sample& after)
{
    const auto axis = [](int16_t from, int16_t to)
    { return std::abs(static_cast<int32_t>(to) - static_cast<int32_t>(from)); };
    const int32_t counts = std::max({axis(before.x, after.x), axis(before.y, after.y),
                                     axis(before.z, after.z)});
    constexpr int32_t kMilliGPerG = 1000;
    return static_cast<uint16_t>(
        std::min<int32_t>((counts * kMilliGPerG) / sensors::Icm20948MotionSensor::kCountsPerG,
                          UINT16_MAX));
}

/// @brief Reads the queued samples into the Tap Test graph.
/// @return True when a point was added, so the page should redraw.
bool drain_tap_stream(absolute_time_t now)
{
    bool overrun = false;
    const int count =
        g_motion_sensor.read_stream(g_stream_samples.data(), g_stream_samples.size(), overrun);
    if (count < 0)
    {
        motion_failed(count, "stream read", now);
        return true;
    }
    if (overrun)
    {
        ++g_tap_trace.overrun_count;
        g_previous_sample_valid = false;
    }
    for (int i = 0; i < count; ++i)
    {
        const sensors::Icm20948MotionSensor::Sample& sample = g_stream_samples[i];
        if (g_previous_sample_valid)
        {
            g_bucket_peak_milli_g =
                std::max(g_bucket_peak_milli_g, jolt_milli_g(g_previous_sample, sample));
        }
        g_previous_sample = sample;
        g_previous_sample_valid = true;
    }

    // Close every bucket whose time is up. After a stall longer than the
    // whole graph, start the buckets afresh from now.
    bool added = false;
    for (size_t closed = 0U; reached(now, g_bucket_end_time); ++closed)
    {
        if (closed == kTapTracePointCount)
        {
            g_bucket_end_time = delayed_by_ms(now, kTapTraceBucketMs);
            break;
        }
        push_tap_trace_point(g_bucket_peak_milli_g);
        g_bucket_peak_milli_g = 0U;
        g_bucket_end_time = delayed_by_ms(g_bucket_end_time, kTapTraceBucketMs);
        added = true;
    }
    return added;
}

/// @brief Starts the Tap Test stream with an empty graph.
void start_tap_stream(absolute_time_t now)
{
    const int result = g_motion_sensor.start_stream();
    if (result != PICO_ERROR_NONE)
    {
        motion_failed(result, "stream start", now);
        return;
    }
    g_stream_started = true;
    g_tap_trace = {};
    g_tap_trace.active = true;
    g_previous_sample_valid = false;
    g_bucket_peak_milli_g = 0U;
    g_bucket_end_time = delayed_by_ms(now, kTapTraceBucketMs);
}

/// @brief Starts, retunes, stops and polls the motion sensor for taps (#223).
/// @details Follows the saved threshold at every call, so a change on the web
/// page applies without a restart; during a Tap Test it follows the page's
/// threshold instead and streams samples for its graph. With tap to wake off
/// and no test running, or no motion sensor found, the chip is not read.
/// @return True when the tap state on Status Sensors or the Tap Test graph
/// changed.
bool update_tap_to_wake(absolute_time_t now)
{
    const auto before = std::make_tuple(g_status.tap_threshold_milli_g, g_status.tap_listening,
                                        g_status.tap_error, g_status.last_tap_ms);
    const uint16_t saved = config_manager::settings().tap_threshold_milli_g;
    g_status.tap_threshold_milli_g = saved;
    const uint16_t wanted = g_tap_test_requested ? g_tap_test_threshold_milli_g : saved;
    bool trace_changed = false;

    if (wanted == tap_to_wake::kOff || !device_detected(EnvironmentSensorDevice::Icm20948))
    {
        trace_changed = g_tap_trace.active;
        stop_tap_stream();
        if (g_motion_started)
        {
            // Asleep, it draws almost nothing; a failure here only means the
            // chip is gone, which the scan reports.
            (void)g_motion_sensor.stop();
            g_motion_started = false;
        }
        g_status.tap_listening = false;
        g_status.tap_error = PICO_ERROR_NONE;
        g_tap_pending = false;
    }
    else if (!g_motion_started)
    {
        if (reached(now, g_next_motion_start_time))
        {
            const int result = g_motion_sensor.start(wanted);
            if (result != PICO_ERROR_NONE)
            {
                motion_failed(result, "start", now);
            }
            else
            {
                std::printf("Tap to wake: listening at %u mg\n", static_cast<unsigned>(wanted));
                g_motion_started = true;
                g_motion_threshold_milli_g = wanted;
                g_status.tap_listening = true;
                g_status.tap_error = PICO_ERROR_NONE;
                g_tap_settled_time = delayed_by_ms(now, kTapSettleMs);
                g_next_tap_poll_time = now;
            }
        }
    }
    else
    {
        if (wanted != g_motion_threshold_milli_g)
        {
            const int result = g_motion_sensor.set_threshold(wanted);
            if (result != PICO_ERROR_NONE)
            {
                motion_failed(result, "threshold", now);
            }
            else
            {
                g_motion_threshold_milli_g = wanted;
                g_tap_trace.tap_count = 0U;
                trace_changed = true;
            }
        }
        if (g_motion_started && g_tap_test_requested && !g_stream_started)
        {
            start_tap_stream(now);
            trace_changed = true;
        }
        else if (g_motion_started && !g_tap_test_requested && g_stream_started)
        {
            stop_tap_stream();
            trace_changed = true;
        }
        if (g_motion_started && g_stream_started)
        {
            trace_changed = drain_tap_stream(now) || trace_changed;
        }
        if (g_motion_started && reached(now, g_next_tap_poll_time))
        {
            g_next_tap_poll_time = delayed_by_ms(now, kTapPollIntervalMs);
            const int result = g_motion_sensor.poll_tap();
            if (result < 0)
            {
                motion_failed(result, "poll", now);
            }
            else if (result == 1 && reached(now, g_tap_settled_time))
            {
                g_tap_pending = true;
                // 0 means no tap yet, so a tap in the first millisecond reads 1.
                g_status.last_tap_ms = std::max<uint32_t>(to_ms_since_boot(now), 1U);
                if (g_stream_started)
                {
                    ++g_tap_trace.tap_count;
                    trace_changed = true;
                }
            }
        }
    }

    return trace_changed ||
           before != std::make_tuple(g_status.tap_threshold_milli_g, g_status.tap_listening,
                                     g_status.tap_error, g_status.last_tap_ms);
}

} // namespace

void init()
{
    reset_status();

    if (!ENVIRONMENT_SENSOR_ENABLED)
    {
        return;
    }

    g_bus.configure(selected_i2c_instance(), ENVIRONMENT_SENSOR_I2C_SDA_GPIO,
                    ENVIRONMENT_SENSOR_I2C_SCL_GPIO, ENVIRONMENT_SENSOR_I2C_BAUDRATE_HZ);
    // The generic probes only read one byte, but BME280 calibration is read in
    // longer bursts. At 100 kHz I2C, the 26-byte trimming block needs more than
    // the one-byte probe timeout.
    g_bme_sensor.configure(&g_bus, kBmeI2cAddress, kSensorRegisterTimeoutUs);
    g_sgp40_sensor.configure(&g_bus, kSgp40I2cAddress, kSgp40RegisterTimeoutUs);
    g_motion_sensor.configure(&g_bus, kIcmI2cAddress, kMotionRegisterTimeoutUs);
    GasIndexAlgorithm_init_with_sampling_interval(
        &g_voc_algorithm, GasIndexAlgorithm_ALGORITHM_TYPE_VOC,
        static_cast<float>(kLocalConditionSampleIntervalMs / kMillisecondsPerSecond));

    const int init_result = g_bus.init();
    if (init_result != PICO_ERROR_NONE)
    {
        g_status.health = EnvironmentSensorHealth::Fault;
        g_status.last_error = init_result;
        std::printf("Environment sensor I2C init failed: bus=%d sda=%d scl=%d err=%d\n",
                    ENVIRONMENT_SENSOR_I2C_BUS, ENVIRONMENT_SENSOR_I2C_SDA_GPIO,
                    ENVIRONMENT_SENSOR_I2C_SCL_GPIO, init_result);
        return;
    }

    g_initialised = true;
    g_next_scan_time = make_timeout_time_ms(kInitialScanDelayMs);
    g_next_local_condition_sample_time = g_next_scan_time;
    g_next_local_condition_history_bucket_time =
        make_timeout_time_ms(kLocalConditionHistoryBucketIntervalMs);
    g_scan_requested = false;
    std::printf("Environment sensor I2C ready: bus=%d sda=%d scl=%d baud=%lu\n",
                ENVIRONMENT_SENSOR_I2C_BUS, ENVIRONMENT_SENSOR_I2C_SDA_GPIO,
                ENVIRONMENT_SENSOR_I2C_SCL_GPIO,
                static_cast<unsigned long>(ENVIRONMENT_SENSOR_I2C_BAUDRATE_HZ));
}

bool update()
{
    if (!ENVIRONMENT_SENSOR_ENABLED || !g_initialised)
    {
        return false;
    }

    const absolute_time_t now = get_absolute_time();
    const bool tap_changed = update_tap_to_wake(now);
    const bool scan_due = reached(now, g_next_scan_time);
    const bool local_condition_sample_due = reached(now, g_next_local_condition_sample_time);
    if (!g_scan_requested && !scan_due && !local_condition_sample_due)
    {
        return tap_changed;
    }

    if (g_scan_requested || scan_due)
    {
        g_scan_requested = false;
        return scan_expected_devices() || tap_changed;
    }

    const bool changed = sample_local_conditions(g_status, to_ms_since_boot(now));
    g_next_local_condition_sample_time = make_timeout_time_ms(kLocalConditionSampleIntervalMs);
    return changed || tap_changed;
}

bool consume_tap()
{
    const bool tapped = g_tap_pending;
    g_tap_pending = false;
    return tapped;
}

void set_tap_test(bool active, uint16_t threshold_milli_g)
{
    g_tap_test_requested = active;
    const uint16_t threshold = tap_to_wake::sanitize(threshold_milli_g);
    g_tap_test_threshold_milli_g =
        threshold == tap_to_wake::kOff ? tap_to_wake::kDefaultMilliG : threshold;
}

const TapTrace& tap_trace()
{
    return g_tap_trace;
}

void request_scan()
{
    g_scan_requested = true;
}

const EnvironmentSensorStatus& status()
{
    return g_status;
}

const char* device_name(EnvironmentSensorDevice device)
{
    for (const ExpectedDevice& expected : kWaveshareDevices)
    {
        if (expected.device == device)
        {
            return expected.label;
        }
    }

    return "UNKNOWN";
}

} // namespace environment_sensor_manager

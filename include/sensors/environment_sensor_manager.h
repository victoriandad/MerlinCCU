#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/// @brief Owns discovery state for the optional Waveshare Pico environment board.
/// @details Full sensor drivers will stay behind this manager. The UI should
/// consume compact snapshots from here rather than storing raw histories or
/// driver-private state in `ConsoleState`.
namespace environment_sensor_manager
{

/// @brief Known sensor positions on the Waveshare Pico Environment Sensor board.
enum class EnvironmentSensorDevice : uint8_t
{
    Tsl2591 = 0,
    Bme280OrBme680,
    Icm20948,
    Ltr390,
    Sgp40,
    Count,
};

inline constexpr std::size_t kEnvironmentSensorDeviceCount =
    static_cast<std::size_t>(EnvironmentSensorDevice::Count);
inline constexpr std::size_t kLocalConditionHistoryPointCount = 288U;

/// @brief How often the board's sensors are read.
inline constexpr uint32_t kLocalConditionSampleIntervalMs = 10000U;

/// @brief Age at which a local reading counts as stale: four missed reads.
/// @details Owned here, by the subsystem that takes the readings, so every
/// page that shows their freshness uses the same threshold (STATE-4).
inline constexpr uint32_t kLocalConditionStaleAfterMs = 4U * kLocalConditionSampleIntervalMs;

/// @brief High-level board identity detected by this manager.
enum class EnvironmentSensorBoard : uint8_t
{
    None = 0,
    WavesharePicoEnvironmentSensor,
};

/// @brief Coarse health state for diagnostics and future CCU alerts.
enum class EnvironmentSensorHealth : uint8_t
{
    Disabled = 0,
    BusReady,
    BoardMissing,
    Partial,
    BoardDetected,
    Fault,
};

/// @brief BME-family device variant detected at the Waveshare pressure sensor address.
enum class EnvironmentBmeVariant : uint8_t
{
    NotChecked = 0,
    Missing,
    Bme280,
    Bme680,
    Unknown,
    Fault,
};

/// @brief Discovery result for one expected I2C device.
struct EnvironmentSensorPresence
{
    EnvironmentSensorDevice device;
    uint8_t i2c_address;
    bool detected;
};

/// @brief Compact status snapshot exposed by the environment subsystem.
struct EnvironmentSensorStatus
{
    bool enabled;
    EnvironmentSensorBoard board;
    EnvironmentSensorHealth health;
    std::array<EnvironmentSensorPresence, kEnvironmentSensorDeviceCount> devices;
    uint8_t detected_device_count;
    uint32_t last_scan_ms;
    uint32_t successful_scan_count;
    uint32_t failed_scan_count;
    int last_error;
    int8_t i2c_bus;
    int8_t sda_gpio;
    int8_t scl_gpio;
    uint32_t baudrate_hz;
    EnvironmentBmeVariant bme_variant;
    uint8_t bme_chip_id;
    int bme_last_error;
    /// @brief True when BME280 fixed-point readings below contain a successful sample.
    bool bme_reading_valid;
    /// @brief Room temperature in hundredths of a degree Celsius: the sensor's
    /// reading with the unit's calibration applied (#157).
    int32_t bme_temperature_centi_celsius;
    /// @brief Pressure in pascals, reduced to sea level when the unit's
    /// height is set.
    uint32_t bme_pressure_pa;
    /// @brief Room relative humidity in thousandths of a percent.
    uint32_t bme_humidity_milli_percent;
    /// @brief The sensor's own readings before calibration, for Status
    /// Sensors and the SGP40's compensation (it sits in the sensor's air).
    int32_t bme_raw_temperature_centi_celsius;
    uint32_t bme_raw_pressure_pa;
    uint32_t bme_raw_humidity_milli_percent;
    /// @brief The calibration applied above, as saved in the settings.
    int16_t temperature_offset_deci_celsius;
    int16_t height_m;
    /// @brief System uptime timestamp for the last successful BME280 sample.
    uint32_t bme_last_read_ms;
    /// @brief Pico SDK style status code for the latest BME280 read attempt.
    int bme_read_error;
    /// @brief Number of valid five-minute average BME entries in each rolling history array.
    uint16_t bme_history_count;
    /// @brief Rolling BME280 temperature history in hundredths of a degree Celsius.
    std::array<int16_t, kLocalConditionHistoryPointCount> bme_temperature_history_centi_celsius;
    /// @brief Rolling BME280 pressure history in tenths of a hectopascal.
    std::array<uint16_t, kLocalConditionHistoryPointCount> bme_pressure_history_deci_hpa;
    /// @brief Rolling BME280 relative-humidity history in hundredths of a percent.
    std::array<uint16_t, kLocalConditionHistoryPointCount> bme_humidity_history_centi_percent;
    /// @brief True when the latest SGP40 raw VOC reading is valid.
    bool air_quality_raw_valid;
    /// @brief Latest compensated SGP40 SRAW_VOC value.
    uint16_t air_quality_raw_signal;
    /// @brief True when `voc_index` below holds an index, i.e. the raw
    /// signal is valid and Sensirion's algorithm is past its start-up blackout.
    bool voc_index_valid;
    /// @brief Sensirion VOC Index, 1-500: 100 is this room's average over
    /// about the last day, above means more VOCs than usual (#157).
    uint16_t voc_index;
    /// @brief System uptime timestamp for the last successful SGP40 sample.
    uint32_t air_quality_last_read_ms;
    /// @brief Pico SDK style status code for the latest SGP40 read attempt.
    int air_quality_read_error;
    /// @brief Number of valid five-minute average VOC Index entries in the rolling history.
    uint16_t air_quality_history_count;
    /// @brief Rolling five-minute average VOC Index history.
    std::array<uint16_t, kLocalConditionHistoryPointCount> voc_index_history;
    /// @brief Tap to wake (#223): the threshold in force in thousandths of g
    /// (0 when off), whether the motion sensor is listening for taps, the
    /// error that stopped it starting or reading (0 for none), and the uptime
    /// of the last tap (0 for none).
    uint16_t tap_threshold_milli_g;
    bool tap_listening;
    int tap_error;
    uint32_t last_tap_ms;
};

/// @brief Points on the Tap Test graph, and the time each one covers: ten
/// seconds in all (#223).
inline constexpr std::size_t kTapTracePointCount = 80U;
inline constexpr uint32_t kTapTraceBucketMs = 125U;

/// @brief What the motion sensor felt while the Tap Test page is open.
/// @details Each point is the largest jolt in its 125 ms, measured the way
/// the chip's tap comparator measures it: the biggest change on any axis
/// between two samples at 1125 Hz.
struct TapTrace
{
    /// True while the sensor is streaming samples for the page.
    bool active;
    /// Points filled so far, up to kTapTracePointCount; the newest is last.
    uint8_t point_count;
    std::array<uint16_t, kTapTracePointCount> peak_milli_g;
    /// Taps the chip reported at the threshold being tried, since the page
    /// opened or the threshold last changed.
    uint16_t tap_count;
    /// Times the sample stream fell behind and was restarted; points around
    /// one may miss a jolt.
    uint16_t overrun_count;
};

/// @brief Initialises the optional I2C environment sensor bus.
void init();

/// @brief Advances deferred discovery work.
/// @return `true` when the externally visible discovery state changed.
bool update();

/// @brief Returns and clears whether the unit was tapped since the last call.
/// @details Only taps at the saved tap-to-wake setting count (#223).
bool consume_tap();

/// @brief Starts or stops the Tap Test stream (#223).
/// @details While `active`, taps are judged at `threshold_milli_g` instead
/// of the saved setting, and every sample is read to fill `tap_trace()`.
/// That costs I2C time every loop, so only the Tap Test page turns it on.
void set_tap_test(bool active, uint16_t threshold_milli_g);

/// @brief What the motion sensor felt during the current Tap Test.
const TapTrace& tap_trace();

/// @brief Requests a scan on the next call to `update()`.
void request_scan();

/// @brief Returns the latest compact discovery snapshot.
const EnvironmentSensorStatus& status();

/// @brief Returns a stable diagnostic label for an expected sensor device.
const char* device_name(EnvironmentSensorDevice device);

} // namespace environment_sensor_manager

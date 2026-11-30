#include "icm20948_motion_sensor.h"

#include <algorithm>

#include "pico/error.h"
#include "pico/stdlib.h"

namespace sensors
{
namespace
{

// Register map, ICM-20948 datasheet DS-000189 section 7. Bank 0 unless noted.
constexpr uint8_t kWhoAmIRegister = 0x00U;
constexpr uint8_t kWhoAmIValue = 0xEAU;
constexpr uint8_t kPowerManagement1Register = 0x06U;
constexpr uint8_t kPowerManagement2Register = 0x07U;
constexpr uint8_t kInterruptEnableRegister = 0x10U;
constexpr uint8_t kInterruptStatusRegister = 0x19U;
constexpr uint8_t kBankSelectRegister = 0x7FU;
// Bank 2.
constexpr uint8_t kAccelSampleRateDivider1Register = 0x10U;
constexpr uint8_t kAccelSampleRateDivider2Register = 0x11U;
constexpr uint8_t kAccelIntelligenceControlRegister = 0x12U;
constexpr uint8_t kAccelWakeOnMotionThresholdRegister = 0x13U;
constexpr uint8_t kAccelConfigRegister = 0x14U;

constexpr uint8_t kUserBank0 = 0U;
constexpr uint8_t kUserBank2 = 2U;
constexpr uint8_t kBankShift = 4U;

constexpr uint8_t kDeviceReset = 0x80U;
constexpr uint8_t kSleep = 0x40U;
// Awake, clock chosen automatically.
constexpr uint8_t kClockAuto = 0x01U;
// Accelerometer on, all three gyro axes off.
constexpr uint8_t kGyroDisabled = 0x07U;
// 1125 Hz / (1 + 10) = about 102 Hz: fast enough to catch a tap's leading
// edge between two samples.
constexpr uint8_t kAccelSampleRateDivider = 10U;
// Low-pass filter on (FCHOICE) at DLPFCFG 1, about 246 Hz, so a tap's edge
// survives; +-2 g full scale.
constexpr uint8_t kAccelConfig = static_cast<uint8_t>((1U << 3U) | 1U);
// Wake-on-motion logic on, comparing each sample with the previous one.
constexpr uint8_t kWakeOnMotionCompareWithPrevious = 0x03U;
constexpr uint8_t kWakeOnMotionInterruptEnable = 0x08U;
constexpr uint8_t kWakeOnMotionInterruptBit = 0x08U;
// Threshold register step and range.
constexpr uint16_t kThresholdStepMilliG = 4U;
constexpr uint16_t kMaxThresholdMilliG = 255U * kThresholdStepMilliG;
// Time from DEVICE_RESET until the chip answers again.
constexpr uint32_t kResetDelayMs = 10U;

/// @brief Turns a byte-count result into 0, or a negative error code.
int write_result(int result)
{
    if (result == 2)
    {
        return PICO_ERROR_NONE;
    }
    return result < 0 ? result : PICO_ERROR_GENERIC;
}

/// @brief Threshold register value for `threshold_milli_g`, at least one step.
uint8_t threshold_register(uint16_t threshold_milli_g)
{
    const uint16_t clamped =
        std::clamp(threshold_milli_g, kThresholdStepMilliG, kMaxThresholdMilliG);
    return static_cast<uint8_t>(clamped / kThresholdStepMilliG);
}

} // namespace

void Icm20948MotionSensor::configure(const I2cBus* bus, uint8_t address, uint32_t timeout_us)
{
    registers_.configure(bus, address, timeout_us);
}

int Icm20948MotionSensor::select_bank(uint8_t bank)
{
    return write_result(
        registers_.write_register(kBankSelectRegister, static_cast<uint8_t>(bank << kBankShift)));
}

int Icm20948MotionSensor::start(uint16_t threshold_milli_g)
{
    int result = select_bank(kUserBank0);
    if (result != PICO_ERROR_NONE)
    {
        return result;
    }
    uint8_t who_am_i = 0U;
    result = registers_.read_register(kWhoAmIRegister, who_am_i);
    if (result != 1)
    {
        return result < 0 ? result : PICO_ERROR_GENERIC;
    }
    if (who_am_i != kWhoAmIValue)
    {
        return PICO_ERROR_GENERIC;
    }

    // A reset first, so a chip left in any state by an earlier run starts
    // from its defaults; it leaves bank 0 selected.
    result = write_result(registers_.write_register(kPowerManagement1Register, kDeviceReset));
    if (result != PICO_ERROR_NONE)
    {
        return result;
    }
    sleep_ms(kResetDelayMs);

    const struct
    {
        bool bank2;
        uint8_t reg;
        uint8_t value;
    } kSteps[] = {
        {false, kPowerManagement1Register, kClockAuto},
        {false, kPowerManagement2Register, kGyroDisabled},
        {true, kAccelSampleRateDivider1Register, 0U},
        {true, kAccelSampleRateDivider2Register, kAccelSampleRateDivider},
        {true, kAccelConfigRegister, kAccelConfig},
        {true, kAccelWakeOnMotionThresholdRegister, threshold_register(threshold_milli_g)},
        {true, kAccelIntelligenceControlRegister, kWakeOnMotionCompareWithPrevious},
        {false, kInterruptEnableRegister, kWakeOnMotionInterruptEnable},
    };
    bool in_bank2 = false;
    for (const auto& step : kSteps)
    {
        if (step.bank2 != in_bank2)
        {
            result = select_bank(step.bank2 ? kUserBank2 : kUserBank0);
            if (result != PICO_ERROR_NONE)
            {
                return result;
            }
            in_bank2 = step.bank2;
        }
        result = write_result(registers_.write_register(step.reg, step.value));
        if (result != PICO_ERROR_NONE)
        {
            return result;
        }
    }

    // Drop anything latched while the filter settled.
    return std::min(poll_tap(), 0);
}

int Icm20948MotionSensor::set_threshold(uint16_t threshold_milli_g)
{
    int result = select_bank(kUserBank2);
    if (result == PICO_ERROR_NONE)
    {
        result = write_result(registers_.write_register(kAccelWakeOnMotionThresholdRegister,
                                                        threshold_register(threshold_milli_g)));
    }
    const int bank_result = select_bank(kUserBank0);
    return result != PICO_ERROR_NONE ? result : bank_result;
}

int Icm20948MotionSensor::stop()
{
    int result = select_bank(kUserBank0);
    if (result == PICO_ERROR_NONE)
    {
        result = write_result(
            registers_.write_register(kPowerManagement1Register, kSleep | kClockAuto));
    }
    return result;
}

int Icm20948MotionSensor::poll_tap()
{
    uint8_t status = 0U;
    const int result = registers_.read_register(kInterruptStatusRegister, status);
    if (result != 1)
    {
        return result < 0 ? result : PICO_ERROR_GENERIC;
    }
    return (status & kWakeOnMotionInterruptBit) != 0U ? 1 : 0;
}

} // namespace sensors

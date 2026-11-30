#pragma once

#include <cstddef>
#include <cstdint>

#include "i2c_bus.h"
#include "i2c_register_device.h"

namespace sensors
{

/// @brief Minimal TDK ICM-20948 driver that reports taps (#223).
/// @details Uses only the accelerometer and its wake-on-motion comparator, in
/// the mode that compares each sample with the one before. A jolt above the
/// threshold latches WOM_INT in INT_STATUS, which reading clears, so a tap is
/// held until the next poll however late it comes. The gyro and the
/// magnetometer stay off. The status register is polled over I2C, so no
/// interrupt pin is needed.
class Icm20948MotionSensor final
{
public:
    /// @brief Binds the driver to the shared I2C bus without performing I/O.
    void configure(const I2cBus* bus, uint8_t address, uint32_t timeout_us);

    /// @brief Resets the chip and starts tap detection at `threshold_milli_g`.
    /// @details Blocks for the chip's reset time, about 10 ms.
    /// @return 0, or a negative Pico SDK error code; `PICO_ERROR_GENERIC` when
    /// the chip does not identify itself as an ICM-20948.
    int start(uint16_t threshold_milli_g);

    /// @brief Changes the tap threshold of a started chip.
    /// @return 0, or a negative Pico SDK error code.
    int set_threshold(uint16_t threshold_milli_g);

    /// @brief Puts the chip to sleep, so it stops sensing.
    /// @return 0, or a negative Pico SDK error code.
    int stop();

    /// @brief Reads and clears the tap latch.
    /// @return 1 after a tap, 0 without one, or a negative Pico SDK error code.
    int poll_tap();

    /// @brief One accelerometer sample in raw counts, 16384 to the g.
    struct Sample
    {
        int16_t x;
        int16_t y;
        int16_t z;
    };

    /// @brief Raw counts per g at the driver's +-2 g full scale.
    static constexpr int32_t kCountsPerG = 16384;

    /// @brief Starts queueing every accelerometer sample in the chip's FIFO,
    /// for the Tap Test page; tap detection carries on alongside.
    /// @return 0, or a negative Pico SDK error code.
    int start_stream();

    /// @brief Stops and empties the sample FIFO.
    /// @return 0, or a negative Pico SDK error code.
    int stop_stream();

    /// @brief Reads up to `capacity` queued samples into `out`, oldest first.
    /// @details When the FIFO filled up and dropped samples, it is emptied and
    /// restarted, `overrun` is set and no samples are returned, since the
    /// stream has a gap.
    /// @return Samples read, or a negative Pico SDK error code.
    int read_stream(Sample* out, size_t capacity, bool& overrun);

private:
    /// @brief Selects register bank 0-3; the driver leaves bank 0 selected.
    int select_bank(uint8_t bank);

    /// @brief Empties the sample FIFO.
    int reset_fifo();

    I2cRegisterDevice registers_;
};

} // namespace sensors

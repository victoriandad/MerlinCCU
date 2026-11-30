#include "display.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "pico/time.h"

#include "el320_raster.pio.h"
#include "panel_config.h"
#include "raster_builder.h"

namespace display
{

namespace
{

/// @brief PIO cycles spent on each packed raster step.
/// @details `el320_raster.pio` is a single `out pins, 4` instruction, so the
/// state machine emits one step per cycle. A bench reading of 297 Hz on a
/// Pico 2 W (150 MHz, clkdiv 2.51) matches the frame rate this predicts.
constexpr uint32_t kPioCyclesPerRasterStep = 1U;
using RasterBuffer = std::array<uint32_t, kRasterWords>;

// The one raster DMA scans out, forever, from a fixed address. It used to be
// double-buffered, but that cost a second 98 KiB (issue #213). present()
// now rewrites only the VID bits in place, one whole word at a time, so the
// sync timing DMA streams never changes and a frame can at worst show the
// old screen above and the new one below for a single 3.4 ms scan.
RasterBuffer g_raster = {};
bool g_raster_timing_built = false;

// The control DMA channel rewrites the data channel's read pointer from this
// slot once per frame, which is what makes the one-shot frame transfer loop.
const void* g_dma_read_addr = g_raster.data();

int g_dma_chan_data = -1;
int g_dma_chan_ctrl = -1;
PIO g_active_pio = pio0;
uint g_active_sm = 0;
float g_configured_clkdiv = kPanel.clkdiv;

// Diagnostic-only counters. Word-aligned reads/writes are atomic on
// Cortex-M33, so these are safe to read from the main loop without extra
// locking; at worst a reader sees a value that is one increment stale.
volatile uint32_t g_frame_count = 0;
volatile uint32_t g_last_rebuild_us = 0;

/// @brief Counts frames at the DMA frame boundary.
/// @details The data channel streams one whole frame into the PIO TX FIFO,
/// then the control channel reloads its read address and raises this IRQ.
void dma_ctrl_irq_handler()
{
    const uint32_t kMask = 1U << g_dma_chan_ctrl;
    dma_hw->ints0 = kMask;
    ++g_frame_count;
}

/// @brief Fills in the raster's fixed sync and blanking bits once.
/// @details `present()` can run before `init()` (the boot splash), so either
/// may be first; both call this.
void ensure_raster_timing()
{
    if (!g_raster_timing_built)
    {
        raster::build_timing(g_raster.data());
        g_raster_timing_built = true;
    }
}

/// @brief Configures the PIO state machine that outputs the prepared raster.
/// @details The PIO program itself is intentionally minimal; almost all timing
/// complexity is precomputed into the raster buffer so scanout stays predictable
/// and easy to reason about during panel bring-up.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void el320_raster_program_init(PIO pio, uint sm, uint offset, uint pin_base)
{
    for (uint pin = pin_base; pin < pin_base + 4; ++pin)
    {
        pio_gpio_init(pio, pin);
    }

    pio_sm_set_consecutive_pindirs(pio, sm, pin_base, 4, true);

    pio_sm_config c = el320_raster_program_get_default_config(offset);
    sm_config_set_out_pins(&c, pin_base, 4);
    sm_config_set_out_shift(&c, true, true, 32);

    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_clkdiv(pio, sm, g_configured_clkdiv);
    pio_sm_set_enabled(pio, sm, true);
}

/// @brief Starts the repeating two-channel DMA scanout loop.
/// @details A second control channel is used here because the Pico DMA can
/// cheaply self-reload the data channel once per frame. That avoids CPU work in
/// the steady-state scanout path and keeps display timing stable.
void start_dma(PIO pio, uint sm)
{
    g_active_pio = pio;
    g_active_sm = sm;

    // The scanout loop uses two DMA channels: one streams the frame data into
    // the PIO TX FIFO, and the second re-arms that data channel once the frame
    // completes. Claiming them together keeps the relationship explicit.
    g_dma_chan_data = dma_claim_unused_channel(true);
    g_dma_chan_ctrl = dma_claim_unused_channel(true);

    // The data channel is the steady-state worker. It walks the packed raster
    // buffer word by word and writes each word into the PIO FIFO whenever the
    // state machine asserts its transmit DREQ.
    dma_channel_config c_data = dma_channel_get_default_config(g_dma_chan_data);
    channel_config_set_transfer_data_size(&c_data, DMA_SIZE_32);
    channel_config_set_read_increment(&c_data, true);
    channel_config_set_write_increment(&c_data, false);
    channel_config_set_dreq(&c_data, pio_get_dreq(pio, sm, true));
    channel_config_set_chain_to(&c_data, g_dma_chan_ctrl);

    dma_channel_configure(g_dma_chan_data, &c_data, &pio->txf[sm], g_raster.data(), kRasterWords,
                          false);

    // The control channel performs a one-word transfer into the data channel's
    // read-address register. That is what turns the one-shot frame transfer
    // above into a repeating loop without the CPU having to restart DMA every
    // frame.
    dma_channel_config c_ctrl = dma_channel_get_default_config(g_dma_chan_ctrl);
    channel_config_set_transfer_data_size(&c_ctrl, DMA_SIZE_32);
    channel_config_set_read_increment(&c_ctrl, false);
    channel_config_set_write_increment(&c_ctrl, false);
    channel_config_set_chain_to(&c_ctrl, g_dma_chan_data);

    // DMA expects a pointer to the read-address source slot itself so the
    // control channel can copy that stored pointer value into the data channel.
    const void* const* dma_read_addr_slot = &g_dma_read_addr;
    dma_channel_configure(g_dma_chan_ctrl, &c_ctrl, &dma_hw->ch[g_dma_chan_data].read_addr,
                          reinterpret_cast<const volatile void*>(dma_read_addr_slot), 1, false);

    // The control channel's IRQ marks each frame boundary for frame_count().
    dma_channel_set_irq0_enabled(g_dma_chan_ctrl, true);
    irq_set_exclusive_handler(DMA_IRQ_0, dma_ctrl_irq_handler);
    irq_set_enabled(DMA_IRQ_0, true);

    // Starting only the data channel is enough: once it completes, the chain
    // relationship hands control to the reload channel, which in turn hands
    // back to the data channel for the next frame.
    const uint32_t kDataChannelMask = 1UL << static_cast<uint32_t>(g_dma_chan_data);
    dma_start_channel_mask(kDataChannelMask);
}

} // namespace

/// @brief Initializes the display scanout path and starts continuous refresh.
void init(PIO pio, uint sm, uint offset, uint pin_base)
{
    ensure_raster_timing();
    el320_raster_program_init(pio, sm, offset, pin_base);
    start_dma(pio, sm);
}

/// @brief Applies a new PIO clock divider to the active display state machine.
void set_clkdiv(float clkdiv)
{
    g_configured_clkdiv = clkdiv;
    pio_sm_set_clkdiv(g_active_pio, g_active_sm, g_configured_clkdiv);
}

/// @brief Writes the supplied UI framebuffer's pixels into the live raster.
void present(const uint8_t* ui_fb)
{
    ensure_raster_timing();

    const absolute_time_t kRebuildStart = get_absolute_time();
    raster::write_video(ui_fb, g_raster.data());
    g_last_rebuild_us =
        static_cast<uint32_t>(absolute_time_diff_us(kRebuildStart, get_absolute_time()));
}

/// @brief Returns the number of physical frame-boundary interrupts observed.
uint32_t frame_count()
{
    return g_frame_count;
}

/// @brief Returns how long the most recent raster rebuild took, in microseconds.
uint32_t last_rebuild_us()
{
    return g_last_rebuild_us;
}

/// @brief Returns the frame rate the current clocks and raster size should give.
uint16_t nominal_frame_rate_hz()
{
    const float pio_hz = static_cast<float>(clock_get_hz(clk_sys)) / g_configured_clkdiv;
    const float cycles_per_frame = static_cast<float>(kRasterWords) *
                                   static_cast<float>(kStepsPerWord) *
                                   static_cast<float>(kPioCyclesPerRasterStep);
    const float frame_rate_hz = pio_hz / cycles_per_frame;
    return static_cast<uint16_t>(
        std::lround(std::clamp(frame_rate_hz, 0.0F, static_cast<float>(UINT16_MAX))));
}

} // namespace display

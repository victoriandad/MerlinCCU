#pragma once

#include <cstdint>

#include "hardware/pio.h"

namespace display
{

/// @brief Initializes the panel scanout engine.
/// @details This sets up the PIO state machine and the DMA loop that repeatedly
/// streams the prepared raster buffer to the display.
void init(PIO pio, uint sm, uint offset, uint pin_base);

/// @brief Updates the active PIO clock divider at runtime.
/// @details This is useful for timing sweeps while keeping the display content static.
void set_clkdiv(float clkdiv);

/// @brief Shows one UI framebuffer on the panel.
/// @details The caller supplies a portrait-oriented UI framebuffer. Its pixels
/// are written straight into the single raster DMA is scanning, in the panel's
/// native scan order, leaving the sync bits untouched (see
/// `raster::write_video()`). The screen changes within one scan, about 3.4 ms.
void present(const uint8_t* ui_fb);

/// @brief Returns the number of physical frame-boundary interrupts observed.
/// @details Increments once per real panel frame, driven by the DMA control
/// channel's IRQ. Exists to measure actual scanout frame rate on hardware
/// rather than assume it — see docs/greyscale-investigation.md's open
/// questions and docs/multicore-raster-regen-design.md.
uint32_t frame_count();

/// @brief Returns how long the most recent raster rebuild took, in microseconds.
/// @details Measures `raster::write_video()` inside `present()`. Used to
/// estimate whether a per-frame raster regeneration scheme (temporal
/// dithering, dirty-line redraw) could fit inside one physical frame period.
uint32_t last_rebuild_us();

/// @brief Returns the scanout frame rate the current clocks should produce.
/// @details Derived from `clk_sys`, the active PIO clock divider and the raster
/// size, so it follows live `set_clkdiv()` changes. `frame_count()` measured
/// against this tells whether scanout or its frame-boundary interrupt is
/// falling behind, without hard-coding a rate that #55 may still retune.
uint16_t nominal_frame_rate_hz();

} // namespace display

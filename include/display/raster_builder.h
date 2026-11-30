#pragma once

#include <cstdint>

namespace display::raster
{

/// @brief Fills a whole raster with the panel's fixed timing and blank video.
/// @details Every word gets its VCLK, HS and VS bits, and every VID bit is
/// cleared. Those timing bits never change afterwards, so this runs once,
/// before scanout starts; `write_video()` then only touches VID bits.
/// @param raster `kRasterWords` words of packed four-bit steps.
void build_timing(uint32_t* raster);

/// @brief Writes the UI framebuffer's pixels into a raster built by `build_timing()`.
/// @details Safe while DMA is scanning the same raster out (issue #213): each
/// active word is composed in a register and stored once, as a single aligned
/// 32-bit write. DMA therefore reads either the old or the new word, never a
/// mix, and since only VID bits differ between them the panel's sync timing
/// cannot glitch. The worst a viewer can get is one scan (about 3.4 ms) with
/// the top part of the panel new and the rest old.
/// @param ui_fb Portrait UI framebuffer (`kUiFbSize` bytes).
/// @param raster Raster previously filled by `build_timing()`.
void write_video(const uint8_t* ui_fb, uint32_t* raster);

} // namespace display::raster

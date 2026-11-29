#include "raster_builder.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#include "framebuffer.h"
#include "panel_config.h"
#include "test_framework.h"

namespace
{

// The step-by-step builder display.cpp used before issue #213, kept here as
// the reference: the word-at-a-time builder must produce the same raster.
constexpr uint8_t kRefVid = 1U << 0;
constexpr uint8_t kRefVclk = 1U << 1;
constexpr uint8_t kRefHs = 1U << 2;
constexpr uint8_t kRefVs = 1U << 3;

void ref_emit_step(uint32_t* buf, int& step_index, uint8_t nibble)
{
    buf[step_index / 8] |= static_cast<uint32_t>(nibble & 0x0FU) << ((step_index % 8) * 4);
    ++step_index;
}

void ref_emit_pixel(uint32_t* buf, int& step_index, bool vid, bool hs, bool vs)
{
    uint8_t base = 0U;
    if (vid)
    {
        base |= kRefVid;
    }
    if (hs)
    {
        base |= kRefHs;
    }
    if (vs)
    {
        base |= kRefVs;
    }
    ref_emit_step(buf, step_index, base);
    ref_emit_step(buf, step_index, static_cast<uint8_t>(base | kRefVclk));
}

void ref_build_line(uint32_t* line_buf, const uint8_t* fb, int y, bool active, bool vs_high)
{
    std::memset(line_buf, 0, kWordsPerLine * sizeof(uint32_t));
    int step = 0;
    const int max_ui_source_y = kFbHeight - 1 + kPanel.native_row_offset;
    const int ui_x = std::clamp(max_ui_source_y - y, 0, kUiWidth - 1);

    for (int i = 0; i < kPanel.h_pre_blank; ++i)
    {
        ref_emit_pixel(line_buf, step, false, true, vs_high);
    }
    for (int x = 0; x < kFbWidth; ++x)
    {
        const bool vid = active && (x < kUiHeight) && (y <= max_ui_source_y) &&
                         framebuffer::get_pixel(fb, ui_x, x);
        ref_emit_pixel(line_buf, step, vid, true, vs_high);
    }
    for (int i = 0; i < kPanel.h_post_blank; ++i)
    {
        ref_emit_pixel(line_buf, step, false, false, vs_high);
    }
}

std::vector<uint32_t> ref_build_raster(const uint8_t* fb)
{
    std::vector<uint32_t> raster(kRasterWords);
    int line = 0;
    for (int i = 0; i < kPanel.v_sync_pulse; ++i, ++line)
    {
        ref_build_line(&raster[line * kWordsPerLine], fb, 0, false, true);
    }
    for (int i = 0; i < kPanel.v_pre_blank; ++i, ++line)
    {
        ref_build_line(&raster[line * kWordsPerLine], fb, 0, false, false);
    }
    for (int y = 0; y < kFbHeight; ++y, ++line)
    {
        ref_build_line(&raster[line * kWordsPerLine], fb, y, true, false);
    }
    for (int i = 0; i < kPanel.v_post_blank; ++i, ++line)
    {
        ref_build_line(&raster[line * kWordsPerLine], fb, 0, false, false);
    }
    return raster;
}

std::vector<uint32_t> build_raster(const uint8_t* fb)
{
    std::vector<uint32_t> raster(kRasterWords, 0xDEADBEEFU);
    display::raster::build_timing(raster.data());
    display::raster::write_video(fb, raster.data());
    return raster;
}

/// @brief A framebuffer with every corner, edge and a diagonal lit, so a
/// misplaced row, column or bit order shows up as a mismatch.
std::array<uint8_t, kUiFbSize> patterned_fb()
{
    std::array<uint8_t, kUiFbSize> fb = {};
    framebuffer::draw_rect(fb.data(), 0, 0, kUiWidth, kUiHeight, true);
    for (int i = 0; i < std::min(kUiWidth, kUiHeight); ++i)
    {
        framebuffer::set_pixel(fb.data(), i, i, true);
    }
    framebuffer::fill_rect(fb.data(), 37, 101, 13, 7, true);
    return fb;
}

} // namespace

HOST_TEST(raster_builder_matches_the_reference_for_a_blank_screen)
{
    const std::array<uint8_t, kUiFbSize> fb = {};
    EXPECT_TRUE(build_raster(fb.data()) == ref_build_raster(fb.data()));
}

HOST_TEST(raster_builder_matches_the_reference_for_a_full_screen)
{
    std::array<uint8_t, kUiFbSize> fb = {};
    fb.fill(0xFFU);
    EXPECT_TRUE(build_raster(fb.data()) == ref_build_raster(fb.data()));
}

HOST_TEST(raster_builder_matches_the_reference_for_a_pattern)
{
    const std::array<uint8_t, kUiFbSize> fb = patterned_fb();
    EXPECT_TRUE(build_raster(fb.data()) == ref_build_raster(fb.data()));
}

HOST_TEST(raster_builder_rewrites_video_without_touching_timing)
{
    // A second present over a live raster must clear old pixels, not OR them in.
    std::array<uint8_t, kUiFbSize> full = {};
    full.fill(0xFFU);
    const std::array<uint8_t, kUiFbSize> fb = patterned_fb();

    std::vector<uint32_t> raster(kRasterWords);
    display::raster::build_timing(raster.data());
    display::raster::write_video(full.data(), raster.data());
    display::raster::write_video(fb.data(), raster.data());

    EXPECT_TRUE(raster == ref_build_raster(fb.data()));
}

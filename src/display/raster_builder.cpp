#include "raster_builder.h"

#include <algorithm>

#include "panel_config.h"

namespace display::raster
{

namespace
{

/// @brief Bit positions within one packed raster nibble, in PIO pin order.
constexpr uint32_t kBitVid = 1U << 0;
constexpr uint32_t kBitVclk = 1U << 1;
constexpr uint32_t kBitHs = 1U << 2;
constexpr uint32_t kBitVs = 1U << 3;

/// @brief Each pixel is two steps, VCLK low then high, so a word holds four.
constexpr int kStepsPerPixel = 2;
constexpr int kPixelsPerWord = kStepsPerWord / kStepsPerPixel;
constexpr int kBitsPerStep = 4;
constexpr int kBitsPerPixel = kStepsPerPixel * kBitsPerStep;

/// @brief VID set in both steps of one pixel: the low nibble pair of a byte.
constexpr uint32_t kPixelVidBits = kBitVid | (kBitVid << kBitsPerStep);

/// @brief Word ranges of each line's regions. Whole words, so a word never
/// mixes blanking with video and its timing bits are uniform.
constexpr int kActiveFirstWord = kPanel.h_pre_blank / kPixelsPerWord;
constexpr int kActiveWords = kFbWidth / kPixelsPerWord;
constexpr int kPostBlankFirstWord = kActiveFirstWord + kActiveWords;
static_assert(kPanel.h_pre_blank % kPixelsPerWord == 0, "Pre-blank must fill whole words");
static_assert(kFbWidth % kPixelsPerWord == 0, "Active video must fill whole words");

/// @brief First raster line carrying framebuffer video; VS is low from here on.
constexpr int kActiveFirstLine = kPanel.v_sync_pulse + kPanel.v_pre_blank;

/// @brief Native columns map onto UI rows; every column must have a UI row.
static_assert(kFbWidth <= kUiHeight, "Each native column needs a UI row");

/// @brief The last native line with a UI column behind it; lines below are blank.
constexpr int kMaxUiSourceY = kFbHeight - 1 + kPanel.native_row_offset;

/// @brief Builds one word of four identical pixels with VID clear.
/// @details Each pixel is the step pair (base, base | VCLK), so the panel
/// samples VID on every VCLK rising edge.
constexpr uint32_t timing_word(bool hs, bool vs)
{
    uint32_t base = 0U;
    if (hs)
    {
        base |= kBitHs;
    }
    if (vs)
    {
        base |= kBitVs;
    }
    const uint32_t pixel = base | ((base | kBitVclk) << kBitsPerStep);
    uint32_t word = 0U;
    for (int p = 0; p < kPixelsPerWord; ++p)
    {
        word |= pixel << (p * kBitsPerPixel);
    }
    return word;
}

/// @brief Timing bits of an active-video word: HS high, VS low.
constexpr uint32_t kActiveTimingWord = timing_word(true, false);

} // namespace

void build_timing(uint32_t* raster)
{
    for (int line = 0; line < kTotalLines; ++line)
    {
        const bool vs = line < kPanel.v_sync_pulse;
        uint32_t* words = &raster[line * kWordsPerLine];
        // HS stays high through pre-blank and video, then drops for post-blank.
        std::fill(words, words + kPostBlankFirstWord, timing_word(true, vs));
        std::fill(words + kPostBlankFirstWord, words + kWordsPerLine, timing_word(false, vs));
    }
}

void write_video(const uint8_t* ui_fb, uint32_t* raster)
{
    for (int y = 0; y < kFbHeight; ++y)
    {
        uint32_t* words = &raster[(kActiveFirstLine + y) * kWordsPerLine + kActiveFirstWord];

        if (y > kMaxUiSourceY)
        {
            std::fill(words, words + kActiveWords, kActiveTimingWord);
            continue;
        }

        // The panel is scanned in landscape while the UI is portrait: native
        // line y is one UI column, read top to bottom as native x advances.
        const int ui_x = std::clamp(kMaxUiSourceY - y, 0, kUiWidth - 1);
        const uint8_t* column = ui_fb + (ui_x >> 3);
        const uint8_t mask = static_cast<uint8_t>(0x80U >> (ui_x & 7));

        for (int w = 0; w < kActiveWords; ++w)
        {
            uint32_t word = kActiveTimingWord;
            for (int p = 0; p < kPixelsPerWord; ++p)
            {
                const int ui_y = w * kPixelsPerWord + p;
                if ((column[ui_y * kUiStride] & mask) != 0U)
                {
                    word |= kPixelVidBits << (p * kBitsPerPixel);
                }
            }
            // One aligned store per word: DMA may be reading this raster.
            words[w] = word;
        }
    }
}

} // namespace display::raster

#include "tap_to_wake.h"

#include <algorithm>
#include <cstdio>

namespace tap_to_wake
{
namespace
{

constexpr uint16_t kMilliGPerG = 1000U;
constexpr uint16_t kMilliGPerHundredth = 10U;
constexpr int kMaxDecimalPlaces = 2;

} // namespace

uint16_t sanitize(uint16_t milli_g)
{
    if (milli_g == kOff)
    {
        return kOff;
    }
    // Nothing ever stores a value under the minimum, so one is not a real
    // threshold; the default is safer than the most sensitive setting.
    if (milli_g < kMinMilliG)
    {
        return kDefaultMilliG;
    }
    return std::min(milli_g, kMaxMilliG);
}

uint16_t step(uint16_t milli_g, int direction)
{
    // Snap onto the step grid first, so an odd value typed on the web page
    // moves to the neighbouring step rather than keeping its offset.
    const int snapped = (static_cast<int>(sanitize(milli_g == kOff ? kDefaultMilliG : milli_g)) /
                         kStepMilliG) *
                        kStepMilliG;
    int next = snapped;
    if (direction > 0)
    {
        next = snapped + kStepMilliG;
    }
    else if (direction < 0)
    {
        next = snapped == milli_g ? snapped - kStepMilliG : snapped;
    }
    return static_cast<uint16_t>(std::clamp(next, static_cast<int>(kMinMilliG),
                                            static_cast<int>(kMaxMilliG)));
}

void format(uint16_t milli_g, char* out, size_t out_size)
{
    if (milli_g == kOff)
    {
        std::snprintf(out, out_size, "Off");
        return;
    }
    const unsigned hundredths = (milli_g + (kMilliGPerHundredth / 2U)) / kMilliGPerHundredth;
    std::snprintf(out, out_size, "%u.%02ug", hundredths / 100U, hundredths % 100U);
}

void format_form_value(uint16_t milli_g, char* out, size_t out_size)
{
    if (milli_g == kOff)
    {
        std::snprintf(out, out_size, "0");
        return;
    }
    const unsigned hundredths = (milli_g + (kMilliGPerHundredth / 2U)) / kMilliGPerHundredth;
    std::snprintf(out, out_size, "%u.%02u", hundredths / 100U, hundredths % 100U);
}

bool parse(const char* text, uint16_t* out)
{
    if (text == nullptr || out == nullptr)
    {
        return false;
    }
    unsigned whole = 0U;
    unsigned hundredths = 0U;
    bool any_digit = false;
    const char* cursor = text;
    for (; *cursor >= '0' && *cursor <= '9'; ++cursor)
    {
        whole = (whole * 10U) + static_cast<unsigned>(*cursor - '0');
        any_digit = true;
        if (whole > 1U)
        {
            return false;
        }
    }
    if (*cursor == '.')
    {
        ++cursor;
        int places = 0;
        for (; *cursor >= '0' && *cursor <= '9'; ++cursor)
        {
            if (++places > kMaxDecimalPlaces)
            {
                return false;
            }
            hundredths = (hundredths * 10U) + static_cast<unsigned>(*cursor - '0');
            any_digit = true;
        }
        if (places == 1)
        {
            hundredths *= 10U;
        }
    }
    if (*cursor != '\0' || !any_digit)
    {
        return false;
    }
    const unsigned milli_g = (whole * kMilliGPerG) + (hundredths * kMilliGPerHundredth);
    if (milli_g != kOff && (milli_g < kMinMilliG || milli_g > kMaxMilliG))
    {
        return false;
    }
    *out = static_cast<uint16_t>(milli_g);
    return true;
}

} // namespace tap_to_wake

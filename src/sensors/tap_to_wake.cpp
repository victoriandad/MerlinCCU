#include "tap_to_wake.h"

namespace tap_to_wake
{
namespace
{

// The jolt between successive 100 Hz samples. Starting values, each level
// double the one above; see docs/tap-to-wake.md for how they were checked.
constexpr uint16_t kHighThresholdMilliG = 120U;
constexpr uint16_t kMediumThresholdMilliG = 240U;
constexpr uint16_t kLowThresholdMilliG = 480U;

} // namespace

uint16_t threshold_milli_g(TapToWake setting)
{
    switch (setting)
    {
    case TapToWake::High:
        return kHighThresholdMilliG;
    case TapToWake::Medium:
        return kMediumThresholdMilliG;
    case TapToWake::Low:
        return kLowThresholdMilliG;
    case TapToWake::Off:
        break;
    }
    return 0U;
}

const char* name(TapToWake setting)
{
    switch (setting)
    {
    case TapToWake::High:
        return "High";
    case TapToWake::Medium:
        return "Medium";
    case TapToWake::Low:
        return "Low";
    case TapToWake::Off:
        break;
    }
    return "Off";
}

const char* token(TapToWake setting)
{
    switch (setting)
    {
    case TapToWake::High:
        return "high";
    case TapToWake::Medium:
        return "medium";
    case TapToWake::Low:
        return "low";
    case TapToWake::Off:
        break;
    }
    return "off";
}

std::optional<TapToWake> parse(std::string_view text)
{
    for (const TapToWake setting : kSettings)
    {
        if (text == token(setting))
        {
            return setting;
        }
    }
    return std::nullopt;
}

} // namespace tap_to_wake

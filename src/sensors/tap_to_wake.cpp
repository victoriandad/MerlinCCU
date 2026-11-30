#include "tap_to_wake.h"

namespace tap_to_wake
{
namespace
{

// The jolt between successive 100 Hz samples, each level double the one
// above. On the bench (board loose on a table, 2026-11-30) a knuckle knock
// cleared 0.24 g but a finger tap did not, so Medium is 0.12 g; see
// docs/tap-to-wake.md.
constexpr uint16_t kHighThresholdMilliG = 60U;
constexpr uint16_t kMediumThresholdMilliG = 120U;
constexpr uint16_t kLowThresholdMilliG = 240U;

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

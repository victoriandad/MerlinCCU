#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "environment_sensor_manager.h"

/// @brief The tap-to-wake setting (#223): its names, its form tokens and the
/// jolt each level needs.
/// @details Pure functions, so the web form, Status Sensors and the host
/// tests agree on them. The motion sensor driver turns the jolt into its
/// wake-on-motion threshold.
namespace tap_to_wake
{

/// @brief Jolt, in thousandths of g between two accelerometer samples, that
/// counts as a tap at `setting`; 0 for Off.
/// @details A higher sensitivity needs a lighter tap. The values were set on
/// the bench; a wall-mounted unit may need them moved.
uint16_t threshold_milli_g(TapToWake setting);

/// @brief Mixed-case name for the panel and the web form: `Off`, `Low`,
/// `Medium` or `High`.
const char* name(TapToWake setting);

/// @brief Form token: `off`, `low`, `medium` or `high`.
const char* token(TapToWake setting);

/// @brief Reads a form token; empty for anything else.
std::optional<TapToWake> parse(std::string_view token);

/// @brief Every setting, in the order the web form lists them.
inline constexpr TapToWake kSettings[] = {TapToWake::Off, TapToWake::Low, TapToWake::Medium,
                                          TapToWake::High};

} // namespace tap_to_wake

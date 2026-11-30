#pragma once

#include <cstddef>
#include <cstdint>

/// @brief The tap-to-wake threshold (#223): its range, steps, text and
/// form parsing.
/// @details Each unit stores its own threshold, since every wall passes a tap
/// on differently: the jolt, in thousandths of g between two accelerometer
/// samples, that counts as a tap. 0 turns tap to wake off. Pure functions,
/// so the web form, the panel and the host tests agree on them.
namespace tap_to_wake
{

/// @brief The stored value that turns tap to wake off.
inline constexpr uint16_t kOff = 0U;

/// @brief Threshold for a new unit: a finger tap on the bench table at
/// 1125 Hz sampling (2026-11-30, docs/tap-to-wake.md).
inline constexpr uint16_t kDefaultMilliG = 120U;

/// @brief Lightest and heaviest thresholds. Below about 0.02 g the sensor's
/// own noise trips it; the chip's comparator tops out at 1.02 g.
inline constexpr uint16_t kMinMilliG = 20U;
inline constexpr uint16_t kMaxMilliG = 1000U;

/// @brief One press of THRESHOLD - or + on the Tap Test page.
inline constexpr uint16_t kStepMilliG = 20U;

/// @brief Puts a stored threshold in range: 0 stays Off, a value under
/// kMinMilliG becomes the default and one over kMaxMilliG the maximum.
uint16_t sanitize(uint16_t milli_g);

/// @brief Moves `milli_g` one step down (`direction` < 0) or up, onto the
/// step grid and within range.
uint16_t step(uint16_t milli_g, int direction);

/// @brief Formats a threshold for the panel: `0.12g`, or `Off`.
void format(uint16_t milli_g, char* out, size_t out_size);

/// @brief Formats a threshold for the web form: `0.12`, or `0` for Off.
void format_form_value(uint16_t milli_g, char* out, size_t out_size);

/// @brief Reads a threshold in g from the web form, with up to two decimal
/// places: `0` (Off) or `0.02` to `1.00`.
/// @return False, leaving `out` alone, for anything else.
bool parse(const char* text, uint16_t* out);

} // namespace tap_to_wake

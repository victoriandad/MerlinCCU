#pragma once

#include <cstdint>

#include "console_model.h"

/// @brief Renders the Status root and status readout pages (issue #45).
/// @details Split out of `screens.cpp` -- shared drawing primitives (detail
/// rows, centred text, graph helpers) stay there; this file owns only the
/// Status-page-specific formatting and layout.
namespace status_screens
{

/// @brief Draws whichever Status page is currently active.
/// @details `now_ms` is the caller's boot-uptime sample (`to_ms_since_boot`)
/// used for the Sensors/Integrations pages' data-freshness text -- passed in
/// rather than read here so this file has no Pico SDK dependency (issue
/// #71).
void draw_status_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms);

/// @brief Draws the Tap Test page (#223): the last ten seconds of jolts as
/// bars against a dashed line at the threshold being tried, in softkey rows
/// 1 and 2, with the peak and the tap count beneath.
/// @details Without a live stream it shows why instead: no motion sensor, a
/// sensor fault, or the stream starting.
void draw_tap_test_page(uint8_t* fb, const ConsoleState& console_state, uint32_t now_ms);

} // namespace status_screens

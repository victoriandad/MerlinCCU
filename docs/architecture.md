# Architecture

## Why This Exists

Capture the stable firmware architecture so future changes do not rely on
README history, chat context, or incidental source-code discovery.

## What Belongs Here

- Runtime ownership boundaries between core, display, input, network, config,
  and sensor modules.
- Data-flow rules for `ConsoleState`, framebuffer ownership, manager snapshots,
  and persistent configuration.
- Constraints specific to Raspberry Pi Pico, Pico SDK, lwIP/CYW43, flash
  writes, PIO, DMA, and multicore work.
- Architecture decisions that affect how new features should be integrated.

## Current Runtime Shape

- `src/core/MerlinCCU.cpp`: startup, main loop, screen saver decisions, display
  present scheduling.
- `src/core/console_controller.cpp`: menu routing, softkey dispatch, and
  input-event coordination; delegates page-family logic to the split
  controller modules below (issue #44).
- `src/core/pinter_controller.cpp`, `src/core/alert_controller.cpp`,
  `src/core/calendar_controller.cpp`, `src/core/settings_controller.cpp`,
  `src/core/status_controller.cpp`: page-family logic split out of
  `console_controller.cpp` (issue #44) -- Pinter brew workflow, system alert
  generation/ack/clear (`alert_controller::sync()`), calendar filtering, the
  Settings page and runtime-config selection helpers, and manager-status
  ingestion (`set_*_status()`), respectively. `include/core/
  console_controller_internal.h` exposes the small set of controller-owned
  softkey-label scratch buffers and helpers these modules need without making
  them public API.
- `src/display/screens.cpp`: shared drawing primitives (detail rows, centred
  text, label wrapping, graph plotting) and the `draw_menu_screen()` dispatch.
  All page families have been split into their own files (issue #45,
  complete): `status_screens.cpp`, `weather_screens.cpp`,
  `calendar_screens.cpp`, `shares_screens.cpp`,
  `pinter_screens.cpp`, `settings_screens.cpp`, `alert_screens.cpp`,
  `local_conditions_screens.cpp` (Local Conditions page and history graph),
  and `screen_banners.cpp` (top status banner).
- `include/display/ui_layout.h`: the screen zones, softkey rows, margins,
  content-top line, row pitch, table frame, graph frame, footer line and
  empty-state position (SCR-2, BODY-2, BODY-3). Page renderers take positions
  from here. Positions that depend on a font are functions measured from a text
  style, so they follow a font change. A few pages still use their own
  positions for a concept defined here; each is a named constant marked "to be
  aligned".
- `include/display/text_styles.h` / `src/display/text_styles.cpp`: every piece
  of UI text is drawn in a named `TextStyle` (header title, softkey, compact
  row, table header, headline, hint, footer, and so on). Each style's font is
  held in one table that can be changed at run time (`set_font`), ready for a
  Settings page that tries fonts on the panel (#123). Page renderers never name
  a `fonts::FontFace`. They draw through `screens::draw_text`,
  `draw_centered_text`, `draw_right_aligned_text` and `text_width`, which take
  a style (TXT-1 to TXT-3).
- `src/display/status_screens.cpp`: Status root/overview/connectivity/
  resources/sensors/integrations pages.
- `src/display/weather_screens.cpp`: the live Weather page, its Hourly/Next
  24 Hours/Daily forecast periods, and forecast-timeline reconstruction.
- `include/display/screens_shared.h`: primitives split-out page-family files
  need from `screens.cpp` (`DetailRow`, `draw_compact_detail_rows`,
  `draw_centered_text`, `text_width`, `WrappedSoftkeyLabel`/`wrap_label_lines`,
  `draw_cursor_arrows`, a few state-label lookups) that aren't part
  of the public `screens.h` API.
- `src/display/display.cpp`: framebuffer-to-panel raster composition and DMA/PIO
  presentation.
- `src/core/input.cpp`: physical/provisional keypad polling and logical button
  events.
- `src/network/*`: Wi-Fi, HTTP preview/config, Home Assistant, MQTT, time,
  and share-price state machines. (The ADS-B air-traffic feature was removed
  in #166 to free about 22 KB of SRAM.)
- `src/sensors/*`: optional environment sensor board discovery and sensor
  drivers.

## Ownership Rules

- `console_controller` owns user-facing aggregate state.
- Managers expose compact status snapshots; they do not mutate UI state
  directly.
- `ConsoleState` stays display-facing and should not accumulate raw protocol
  buffers, large histories, calibration tables, or driver internals.
- Draw complete back framebuffers before presenting frames.
- Display state, framebuffer memory, and UI routing remain on the UI owner.

## Memory and Timing Rules

- Prefer bounded arrays and static lifetime where practical.
- Keep rolling histories in the manager that owns the data.
- Sequence or reuse large network buffers before adding new static storage.
- Document new timing assumptions, interrupt/DMA expectations, and flash-write
  constraints.
- Any new large static buffer (roughly 1KB+) is a deliberate review point, not
  a drive-by addition: check it against the Resources status page's tracked
  totals (program flash, static RAM, live heap) before merging.

### Memory budget tracking

The Resources status page (`MenuPage::StatusResources`) is the live source of
truth for size/RAM budget, not this document:

- **Program flash** — linked binary size against `kProgramFlashBudgetBytes`.
- **Static RAM** — real `.data`+`.bss` usage, read directly from the linked
  image via the Pico SDK linker script's `__end__` symbol (end of `.bss`,
  i.e. heap start) against `__StackLimit` (top of the linker's usable RAM
  region), both resolved in `status_screens.cpp`'s `static_ram_bytes()`/
  `total_ram_bytes()`. The usable RAM region is **512KiB, not the RP2350's
  520KB physical SRAM total** -- SRAM8/SRAM9 (8KiB) sit outside the
  contiguous `RAM` output section the default linker script maps, so they're
  never linked into and don't count as usable static+heap+stack space.
  (Previously this row only summed `sizeof(ConsoleState)` plus the double UI
  framebuffer against a hardcoded "520KB" -- ~48KB against ~495KB actually
  used, a nearly 10x undercount that made the page look like it had far more
  headroom than it did. Fixed under issue #15; the `CONSOLE`/`UI BUFFERS`
  rows still show that sub-breakdown, they just no longer stand in for the
  total.) `tools/check_size_budget.py` reproduces the same figures from a
  built `.elf`/`.map` outside the device, for a pre-flash/pre-merge check.
- **Live heap** — `mallinfo()`'s `uordblks`/`arena`, sampled once a second in
  the main loop alongside the loop-load telemetry (`MerlinCCU.cpp`). Most of
  the firmware avoids the heap deliberately (static arrays throughout), so
  this mainly reflects lwIP/mbedtls allocations from Wi-Fi, MQTT, and the
  (currently disabled) TLS share fetch. Now shown on the Resources page
  (`HEAP LIVE` row) instead of only over serial.
- **PSRAM** — `psram` (`src/core/psram.cpp`, #162). Boards whose SDK header
  names a PSRAM chip select (the Pimoroni Pico Plus 2 W: 8 MB APS6404L on
  GPIO 47, build with `-DPICO_BOARD=pimoroni_pico_plus2_w_rp2350`) get it set
  up at boot on QMI chip select 1, mapped cached at `0x11000000`. The SDK has
  no PSRAM driver, so `psram::init()` probes it in QMI direct mode from RAM
  with interrupts off, then sets quad-mode read/write and timing from
  `clk_sys`. A destructive self-test then checks size and a pattern and logs
  speed over serial. Bench (2026-11-21, 150 MHz): 8 MB verified, about
  8.7 MB/s write and 23 MB/s read through the cache. On the Pico 2 W
  `init()` reports no PSRAM and touches nothing.
  - Placement: `MERLIN_PSRAM_BSS` (`psram.h`) puts a zero-initialised object
    in `.psram_bss`, a NOLOAD section that `firmware/psram.ld` adds to the
    SDK memmap with `INSERT` (linked only for PSRAM boards). `init()` zeroes
    it after the self-test, and panics if the chip is missing or fails,
    since tagged objects would be unusable. On other boards the tag is empty
    and the object stays in SRAM.
  - Placed: the HA, web server and shares HTTP response buffers and the Life
    screensaver grids, 85,376 B in all. Static SRAM 484K to 401K on the
    Pico Plus 2 W.
  - Never place: DMA, PIO or ISR-critical data (the display rasters), flash
    programming buffers, or anything read while flash is written (the QMI
    serves both chips; the SDK cleans the XIP cache and restores the PSRAM
    timing around flash operations). Objects with constructors cannot go
    there either: those run before `main()`, when PSRAM is not mapped.
- **Stack headroom** — `stack_guard` (`src/core/stack_guard.cpp`, #164).
  The SDK reserves SCRATCH_Y (4 KB) for the core-0 stack. Core 1 is never
  started, so SCRATCH_X below it is empty, and `stack_guard::init()` (first
  call in `main()`) lets the stack grow into it: 8 KB in all, at no cost to
  main SRAM. It panics at boot if anything is ever linked into SCRATCH_X.
  - Guard: the Cortex-M33 stack limit register (MSPLIM) is set to the bottom
    of the 8 KB, so an overflow faults instead of overwriting memory. The
    HardFault handler resets SP, saves the fault status in a watchdog scratch
    register and reboots. The next boot logs it and raises `StackLow`.
  - Measurement: the unused stack is filled with a canary at boot, and the
    worst-case free space since boot is shown on the Resources page
    (`STACK FREE`, exact bytes) and sampled once a second. `StackLow` fires
    below 1 KB free.
  - Bench (Pico 2 W, 2026-11-21): about 2.8 KB used after boot, web config
    page, preview and page navigation, so about 5.4 KB free.
  - The main loop and the lwIP callbacks share this one stack (callbacks run
    on top of whatever the loop is doing), so large locals go in static
    storage. `-Wstack-usage=1600` in `CMakeLists.txt` warns on any frame
    bigger than that.

#### Major static buffers

Read from the Pico 2 W build (`build/MerlinCCU.elf`, 2026-11-27), largest
first, everything 2 KB and over. This is a snapshot for orientation, not a
live figure -- re-derive it with `arm-none-eabi-nm -S --size-sort` if it
matters for a specific decision. Static RAM was 430,092 of 524,288 bytes.

| Buffer | Size | Notes |
| --- | --- | --- |
| `display::g_raster` | 98.3 KiB | The one panel scan-out raster (#213 dropped the second, 2026-11-29: static RAM now 330,772 bytes). `present()` rewrites only its VID bits in place. |
| `ram_heap` (lwIP `MEM_SIZE`) | 40.0 KiB | Sized from `lwip_mem_peak` in `/api/firmware`: 19.8 KB at peak with HA, MQTT and the web server busy. |
| `memp_memory_PBUF_POOL_base` | 23.9 KiB | 16 receive buffers (`PBUF_POOL_SIZE`): one in normal use, up to a receive window during an upload. |
| `web_config_server::g_response` | 24.0 KiB | Whole rendered page; the largest (`/preview`) is 22.8 KB. |
| `home_assistant_manager::g_response` | 16.0 KiB | HA responses; the largest measured is 10.9 KB (weather). |
| `console_controller::g_console_state` | 11.0 KiB | The `ConsoleState` instance itself -- see the review rule below. |
| `framebuffer::g_fb_a` + `g_fb_b` | 20.0 KiB (2 x 10.0 KiB) | Double UI framebuffer, 252x320 1bpp. |
| `alert_history::g_image` | 5.9 KiB | The newest 16 ended alerts with their text, as written to flash. |
| `screensaver_arena::g_block` | 4.9 KiB | Shared by the screen savers; sized for Life's two grids. |
| `config_manager::g_sector_buffer` | 4.0 KiB | Shared by the settings and Pinter flash writes. |
| `share_price_manager::g_response`, `g_house_hourly`, `g_session`, `g_publish_buffer` | 3.5 to 4.0 KiB each | Share feed, HA hourly forecast, web request, MQTT discovery and panel picture. |

Several of these sit in PSRAM on the Pimoroni (see PSRAM above).

Memory review (#104, 2026-11-27) took the Pico 2 W from 499,728 to 430,092
bytes: the Calendar holds only the day on screen (9.2 KB); alerts point at
their detail, with run-time text in six shared buffers (6.3 KB); MQTT topic
names are built as they are sent (6.9 KB); a duplicate HA status, a second
flash sector buffer and per-saver state went (10.3 KB); and lwIP's heap and
receive pool were sized from measurement (36.9 KB).

Numbers are load-bearing, not aspirational: check this page (or run
`tools/check_size_budget.py` against a fresh build) after any change that
adds meaningful static or dynamic memory, rather than assuming headroom
exists. Any new large static buffer (roughly 1KB+) is a deliberate review
point per the rule above -- with the static-RAM figure now accurate, that
check actually reflects reality.

## Multicore Notes

- Current firmware is single application core.
- Do not move work to core 1 until ownership, stack use, flash-write safety,
  and lwIP/CYW43 callback rules are reviewed.
- Safe early candidates are sensor polling, compensation maths, payload
  parsing, and data reduction.
- A narrower, display-only candidate is also under design: dedicating core 1
  to per-frame raster regeneration for temporal dithering (see
  `docs/multicore-raster-regen-design.md`). This is a different shape of
  multicore work than the network-offload direction above — core 1 would own
  a small, mechanical task (rebuild dirty raster lines from a per-pixel level
  buffer, once per physical frame) rather than sharing in UI or network
  logic. It is a candidate specifically because its interface is narrow (one
  small input buffer, one output buffer) compared to migrating any part of
  lwIP/CYW43. See the admission-checklist exception below before treating
  this as precedent for other display-state work.

## Environment Sensor Direction

- The Waveshare Pico Environment Sensor board is treated as an optional
  subsystem behind `environment_sensor_manager`.
- I2C configuration is local-machine or harness-specific and lives in
  `config/environment_sensor_config.h`, copied from the example file.
- Sensor drivers should be concrete, allocation-free classes with static
  lifetime where practical.
- The first hardware milestone is bus discovery and a diagnostic snapshot. The
  BME280/BME680 path starts with chip-ID probing before calibration loading and
  compensation maths are added. Full readings should follow as separate
  drivers for BME280/BME680, SGP40, TSL2591, LTR390, and ICM20948.
- SGP40 compensation should consume temperature and humidity from the BME
  sensor when that driver exists.
- Future CCU alerts should be based on compact signals: board missing, stale
  readings, failed compensation, or operator-relevant thresholds.

## Stale-Data Display Policy

Every data-backed page (Weather, Shares, the Status Integrations and Sensors
pages) shows freshness the same way, through one shared helper -- issue #16.
Before this, each page had invented its own vocabulary: shares said
"Live"/"Demo", the Integrations page said "Valid"/"-", and Weather showed no
staleness indicator at all -- a silently-stuck feed looked identical to a live one.

- **`screens::build_data_freshness_text(currently_valid, last_success_ms,
  now_ms, stale_after_ms, out, out_size)`** (`screens.cpp`, declared in
  `screens_shared.h`) is the one place this vocabulary lives: `"LIVE"`,
  `"STALE 12m"`, or `"NO DATA"`. `last_success_ms`/`now_ms` are boot-uptime
  milliseconds (`to_ms_since_boot`), matching the pre-existing
  `EnvironmentSensorStatus::bme_last_read_ms` idiom -- not wall-clock, so it
  works before time sync. `stale_after_ms` is each subsystem's own threshold,
  four missed refreshes, published by the subsystem that fetches the data
  (`home_assistant_manager::kWeatherStaleAfterMs`,
  `share_price_manager::kShareStaleAfterMs`,
  `environment_sensor_manager::kLocalConditionStaleAfterMs`) so no renderer
  holds its own copy (STATE-4).
  A companion `screens::build_elapsed_time_text(elapsed_ms, out, out_size)`
  formats the compact "Xs"/"Xm"/"Xh" age text on its own, reused by the
  Sensors page's `ENV SCAN` row (previously showed a raw uptime timestamp,
  not an actual age -- fixed as part of the same pass).
- Each of `HomeAssistantStatus` (`weather_last_success_ms`) and
  `ShareMarketStatus` (`last_success_ms`) gained a boot-uptime timestamp, stamped at the genuine
  success point in each manager (e.g. only once weather condition JSON
  actually parses, not on every HTTP 200). MQTT was deliberately left out --
  it is a publish target with a connection-state concept, not a
  freshness/data-received one, so its existing Connected/Disconnected state
  already covers "unavailability" per the issue's requirement.
- **Deliberate placeholder data does not use this helper.** Shares before
  issue #42's local feed lands always show `"DEMO"` (detected by
  `last_success_ms == 0`, i.e. the live path has never run since
  `kEnableLiveShareFetch` is `false`) -- that's an intentional deployment
  state, not an outage, and conflating it with "NO DATA" would be misleading
  in the other direction.
- **Timestamp fields are excluded from every status struct's change
  comparator** (`operator==` in `console_model.h`, or the equivalent
  hand-written comparator in `share_price_manager.cpp`) so a timestamp
  advancing alone doesn't force a redraw on every single main-loop tick.
  That means the setters that mirror manager status into `ConsoleState`
  (`console_controller.cpp`'s `set_home_assistant_status()`,
  `set_share_market_status()`) must copy the
  timestamp field through unconditionally, *before* the change-detection
  early return -- otherwise it would never reach `ConsoleState` on ticks
  where nothing else changed. Follow that same shape for any future status
  struct that adds a freshness timestamp.
- Since freshness pages can go stale with zero other field changes, they
  need a redraw even when nothing else moved. `MerlinCCU.cpp` has a 30-second
  `next_freshness_redraw` tick (matching the existing 30s heartbeat's
  granularity) that requests a redraw while the active page is one of
  Weather/Shares/ShareDetail/StatusIntegrations/StatusSensors/StatusUnits --
  coarse enough to add no meaningful redraw churn, fine enough that the age
  label doesn't look frozen.

## Network Helper Ownership Boundary

Issue #46 extracted `include/network/http_response.h` /
`src/network/http_response.cpp` from what used to be independently-converged
copies of the same HTTP response parsing in `home_assistant_manager.cpp`,
`share_price_manager.cpp` and the since-removed ADS-B manager (#166). The
boundary is deliberately narrow:

- **In `http_response`:** status-line parsing (`partial_status`), header
  block detection (`headers_end`/`body`), named-header lookup
  (`find_header_value`/`header_has_token`), `Content-Length` parsing
  (`parse_content_length`), chunked-transfer decoding (`decode_chunked_body`),
  and buffered-completion detection (`is_complete`, letting a manager act as
  soon as `Content-Length` or a terminated chunked body is present instead of
  waiting for the connection to close). Every function takes an explicit
  buffer and length rather than reading a manager's own global response
  buffer -- host-tested in `tests/host/test_http_response.cpp`, no lwIP/Pico
  SDK dependency.
- **Explicitly NOT here, and why:**
  - **TLS trust policy** -- covered by issue #17, not this one.
  - **Provider-specific JSON body parsing** (`extract_json_string`-style
    functions, and the bounded array-scanning helpers, which later moved to
    `bounded_json` under #72) -- deliberately left alone here.
  - **The socket/DNS/retry state machine and completion-handling shape** --
    each manager keeps its own. `home_assistant_manager.cpp` processes a
    completed response **inline** from within its `on_tcp_recv` callback
    (calling `handle_http_status()` directly, including the PCB
    teardown/reset that implies); `share_price_manager.cpp` instead
    **defers** completion
    (`defer_completion()`/`g_completion_pending`) to the next `update()`
    tick, with an explicit comment (predating this issue) that lwIP
    callbacks must not close or replace the active PCB while lwIP is still
    unwinding the callback -- a hard-won fix applied after the original
    Yahoo-fetch lockup (#19). Unifying these two shapes was considered and
    rejected for this pass: it isn't clear whether HA's inline path is safe
    because HA's specific request sequencing never exercises the reentrancy
    window, or whether it's a latent version of the same bug that just
    hasn't been hit yet -- not something to resolve as a side effect of a
    parsing-helper extraction. Each manager now gets more correct, shared
    *parsing* (in particular, `share_price_manager.cpp` gained early
    buffered-completion detection via `is_complete()`) without touching
    *when* or *how* each one decides a fetch is done.

## Weather Parsing Ownership Boundary

Issue #47 split `home_assistant_manager.cpp` (previously ~3550 lines mixing
Home Assistant REST sequencing, direct Open-Meteo fetching, HTTP framing
(already extracted per #46), JSON extraction, unit/condition normalisation,
and forecast/alert-metric aggregation) into five pure, host-testable modules
plus the transport file itself:

- **`weather_json_scan.h`/`.cpp`** -- generic-shaped JSON scanning primitives
  used by both weather providers: quoted-string/scalar field extraction,
  brace-matching (string-aware, so descriptive text containing `{`/`}`
  doesn't confuse it), and array element lookup by index. Not a JSON library
  -- it scans a flat or lightly-nested payload for one named field/array at a
  time, matching what these providers' responses actually look like.
- **`weather_normalisation.h`/`.cpp`** -- provider-neutral unit conversion
  (temperature C/F, wind speed km/h-m/s-ft/s-kn-Beaufort all to mph),
  condition-code-to-label mapping for *both* providers
  (`friendly_weather_condition` for Home Assistant's string codes,
  `open_meteo_condition_from_code` for Open-Meteo's numeric ones -- kept as
  two functions since the vocabularies don't overlap), and display text
  formatting (compass bearings, compact wind/temperature-range strings, hour/
  date extraction from ISO datetimes).
- **`weather_forecast_parser.h`/`.cpp`** -- forecast/alert-metric aggregation
  operating on an explicit `HomeAssistantStatus&`: the `WeatherMetrics`/
  `WeatherAlertStatus` side-channel used by threshold alerts (min/max
  temperature, max wind speed, severe-condition warnings), plus Home
  Assistant's own `forecast` attribute-array parsing (hourly and daily
  variants -- Open-Meteo's forecast parsing is separate, see below).
- **`home_assistant_weather_parser.h`/`.cpp`** -- Home Assistant-specific:
  weather-source-hint derivation (attribution/friendly_name), sun entity
  parsing, and `parse_current_weather_entity()`. That last one is notable:
  unlike Open-Meteo's parsing (which was already a dedicated function), HA's
  current-weather-entity parsing had no function of its own at all -- it was
  ~90 lines inlined directly inside `handle_http_status()`, the transport
  file's lwIP receive-completion callback. Issue #47 pulled it out into a
  real function; `handle_http_status()` now just calls it and stamps
  `weather_last_success_ms` (a hardware-clock read, deliberately kept in the
  transport file so the parser itself stays host-testable) based on its
  return value.
- **`open_meteo_parser.h`/`.cpp`** -- `open_meteo::parse_weather()`, the
  combined current+hourly+daily Open-Meteo response parser. Kept as its own
  module rather than merged with the Home Assistant parser (issue #47's own
  scoping) since the two providers' payload shapes and unit-handling only
  partially overlap; both share the primitives above instead.

All five take explicit parameters (`HomeAssistantStatus&`, unit-marker
chars/buffers) instead of reading `home_assistant_manager.cpp`'s file-static
globals, and none depend on lwIP/Pico SDK headers -- host-tested in
`tests/host/test_weather_*.cpp`. One exception worth noting:
`weather_normalisation::format_hour_text()` calls
`time_manager::format_local_time_from_iso8601()` to preserve the original
local-time-conversion-first behaviour exactly; `time_manager.cpp` itself
isn't host-buildable (it includes `pico/stdlib.h`), so
`tests/host/stubs/time_manager_stub.cpp` provides a host-only stand-in that
always reports "not converted," which exercises `format_hour_text()`'s real
documented UTC-fallback path rather than faking anything.

`home_assistant_manager.cpp` itself kept: the connect/send/recv/retry state
machine, HTTP status-line/header wrappers (from #46), endpoint configuration, and `clear_runtime_data()` (an
orchestration function that clears connection-lifecycle state alongside
calling into the parsing modules' own clear functions -- it stayed here
since it's fundamentally about *when* to forget stale data on disconnect, not
about parsing). After the split, roughly 30 of the ~50 wrapper-style
functions this file used to define were themselves deleted rather than kept
as unused pass-throughs, once their only callers turned out to be the code
that moved into the new modules -- see the 2026-08-13 (#47) Decision Log
entry for why that's a larger diff than issue #46's all-wrappers-kept
precedent.

## Share Parser Ownership Boundary

Issue #72 extracted `share_price_manager.cpp`'s local shares-feed parsing
(issue #42's `{"shares":[...]}` contract) into host-testable modules,
following the same pattern as #46 (HTTP framing) and #47 (weather/HA
parsing). (It also extracted an ADS-B parser, removed with that feature in
#166.)

- **`bounded_json.h`/`.cpp`** -- the bounded-range JSON scanning primitives
  (`find_bounded`, `extract_bounded_string`, `extract_bounded_number`,
  `find_object_end`). `extract_bounded_number` explicitly rejects a quoted
  value rather than relying on `strtod` failing on the opening `"`.
- **`share_feed_parser.h`/`.cpp`** -- `share_feed::parse_shares_feed_response()`,
  operating on an explicit `std::array<ShareWatchEntry, kMaxWatchedShares>&`
  and share count instead of `share_price_manager.cpp`'s file-static
  `g_status`. The 256-entry history-downsampling scratch buffer
  (`g_history_parse_values`) moved from a static global into a local
  variable in the process, since nothing needed it to persist between calls
  -- a small incidental static-RAM win (~512 bytes).

The manager's HTTP-completion/transport code did not move -- same reasoning
as #46/#47's ownership boundary. The pure functions are host-tested in
`tests/host/test_bounded_json.cpp` and `test_share_feed_parser.cpp`,
including a realistic full-response fixture (matching
`docs/share-feed-design.md`'s documented contract) plus malformed/edge-case
fixtures (missing required field, quoted-vs-numeric
mismatches, a truncated final object, an empty array), per issue #72's
acceptance criteria. The weather/HA and HTTP-framing parsers already had
this kind of coverage from #46/#47 and weren't revisited.

## Golden-Image Rendering Tests

Issue #71 made `screens.cpp` and its page-family files
(`status_screens.cpp`, `weather_screens.cpp`, `calendar_screens.cpp`,
`shares_screens.cpp`, `pinter_screens.cpp`, `settings_screens.cpp`,
`alert_screens.cpp`) host-testable, and added
pixel-snapshot regression tests so a layout bug (a softkey label overlapping
content, a margin collision) fails a test run instead of needing a human to
spot it on a screenshot -- the project's actual bug history per the issue.

**Whole-UI coverage (#112).** `tests/host/test_page_coverage.cpp` drives the
real `console_controller` from Home with the presses an operator would use:
softkeys, the cursor keys and ALERT. It starts from a fixture with data:
Wi-Fi, shares, a live sensor board and one active alert. It
visits every reachable page state and checks each one in three ways:

- It compares a golden image rendered with the real softkey map
  (`page_<name>.pbm`).
- It checks that every label lays out within its page's line limit without
  dropping text (LBL-1, LBL-6).
- It checks that no body pixel falls inside the cell of a labelled key
  (SCR-5).
- It checks that every key's role agrees with its label, route, inverse
  state and position (SK-1, SK-5, SK-9, LBL-5, NAV-4).
- It checks the navigation rules by pressing keys: R5 is `HOME` unless the
  page is Home or asking for a decision (NAV-2, NAV-3), each footer arrow
  shows exactly when its cursor key acts (NAV-8), and no key other than
  `HOME` leads where `BACK STEP` does (NAV-5).

**Cursor keys (#116).** `include/core/cursor_navigation.h` is the one
definition of what cursor left and right do on each page: the position
and bounds of a list page, the calendar day or a scrolled line. The key
handling in `console_controller.cpp`, the footer arrows drawn by
`draw_menu_screen()` and the header's `TITLE n/m` all read it, so they
cannot disagree. Which pages keep R5 for a decision is
`page_is_asking_for_decision()` in `console_model.h`.

**Softkey roles (#114).** Every softkey is built by one builder per role in
`include/core/softkey_builders.h` (`navigate`, `select`, `action`, `toggle`,
`view`, `step`, `status`, `option`, `item`, `blank`), and the role is kept on
`SoftKeyAction::role`. The builder owns the label form and the enabled and
inverse flags, so a page cannot, for example, draw a toggle inverse or
label a key that does nothing as if it acts.

**Page table (#120).** Each `MenuPage` has one entry in
`src/core/page_table.cpp`: title, parent, page type, softkey label style
and line limit, softkey builder, body renderer, `on_enter` hook, cursor
behaviour, redraw policy and share fetch. The header title, BACK STEP,
label font, body dispatch, cursor keys, footer arrows, data-age redraw and
share polling all read the entry, and a `static_assert` fails the build if
a page has no entry or the entries are out of order. Each family's softkey
builder lives in its controller (`settings_controller`, `pinter_controller`,
`alert_controller`, `calendar_controller`, `status_controller`, and
`home_controller` for Home and Local Conditions);
`update_softkeys_from_state()` only calls the builder and adds R5 HOME.
Routes that act on one of several things take it from `SoftKeyAction::slot`:
`GoPage` opens the page in `slot`, and list and option routes select entry
`slot`, so a new page or list entry needs no new route. Adding a page is one
table entry, one softkey builder and one renderer.

Existing fit or overlap problems are listed in the test, each with the issue
that fixes it. The test fails on a problem that is not listed, and also on a
listed one that has been fixed, so the list stays accurate. A page that no key
reaches fails the completeness check, unless it is listed with a reason. At
present the only such page is Calendar detail, because nothing feeds calendar
events to the controller until #8.

**What was blocking host-compilation, and how each was resolved:**

- **`program_flash_bytes()`/`static_ram_bytes()`/`total_ram_bytes()`**
  (`status_screens.cpp`, reading `hardware/flash.h`'s `PICO_FLASH_SIZE_BYTES`
  and linker symbols `__flash_binary_start/end`, `__end__`, `__StackLimit`
  directly during render) -- moved into a new `ImageFootprintStatus` field on
  `ConsoleState`, computed exactly once in `make_default_console_state()`
  (`console_model.cpp`, not itself host-compiled). Unlike `HeapStatus`/
  `StackStatus`, these figures are fixed at link time, so a single
  construction-time read is correct, not a periodic re-sample.
- **`display::present_skipped_count()`** (`status_screens.cpp`, and
  transitively `display.h`'s `hardware/pio.h`) -- added as a third field on
  the existing `DisplayTimingStatus` (which already periodically samples
  `frame_count()`/`last_rebuild_us()` in `MerlinCCU.cpp`), so
  `status_screens.cpp` no longer includes `display.h` at all.
- **`to_ms_since_boot(get_absolute_time())`** (call sites across
  `status_screens.cpp`, `weather_screens.cpp` and `shares_screens.cpp`,
  each computing "now" for data-freshness text) --
  threaded as an explicit `now_ms` parameter from `screens::draw_menu_screen()`
  down through each page family's public entry point, matching
  `build_data_freshness_text()`'s own existing `now_ms` parameter. The one
  real caller (`MerlinCCU.cpp`) now passes `to_ms_since_boot(get_absolute_time())`
  at the call site instead of each renderer reading it independently -- and
  golden tests get a deterministic, caller-chosen timestamp instead of real
  wall-clock time, which pixel-snapshot tests need to be reproducible at all.
- **`PICO_ERROR_NONE`** (`screens.cpp`, one comparison in the Local
  Conditions air-quality metric) -- replaced with a locally named
  `kNoErrorCode = 0`; that constant is stable across the Pico SDK, so this
  isn't a behaviour change, just removing a header dependency for one literal.
- **`uint` in `panel_config.h`** (`kPinBase`, needing `pico/stdlib.h` purely
  for that typedef) -- changed to `unsigned int` (the same type). This let
  `panel_config.h` -- and therefore `kUiWidth`/`kUiHeight`/`kUiStride`/
  `kUiFbSize`, which every rendering file depends on -- drop its Pico SDK
  include entirely.
- **`config_manager::settings()`** (called by `screen_banners.cpp`, which
  every page renders through, plus two Status subpages) and
  **`environment_sensor_manager::air_quality_band_text()`** (a pure
  score-to-label mapping embedded in the I2C-driving sensor manager, linked
  in via `screens.cpp`'s Local Conditions renderer even though no golden test
  exercises that page) -- both have real implementations that pull in
  `hardware/*`/`pico/*` headers with no small pure slice worth extracting for
  this issue alone, so both got host-only stub implementations in
  `tests/host/stubs/`, matching the `time_manager_stub.cpp` precedent from
  issue #47. The `config_manager` stub returns a default-constructed
  `RuntimeConfig`; the `environment_sensor_manager` stub is a byte-for-byte
  copy of the real banding thresholds/labels (kept in sync by hand, not a
  fake, since it's small and rarely changes).
- **A stray `#include "display.h"`** in `calendar_screens.cpp` (unused --
  left over from issue #45's split) and **`screens.cpp`'s own unused
  `#include "display.h"`** were both just deleted.

**The golden-image harness itself** (`tests/host/golden_test_support.h/.cpp`,
`tests/host/test_golden_screens.cpp`): a golden is a `P4` (binary) PBM file
under `tests/host/golden/<name>.pbm` -- the UI framebuffer's own row-major,
MSB-first 1bpp packing (`panel_config.h`'s `kUiStride`) is already a valid
PBM bitplane, so a golden file is just that raw buffer with a `P4\n<width>
<height>\n` text header prepended, making it directly openable in any
PBM-aware image viewer. `golden_test::check_golden(name, fb)` compares
byte-for-byte; on mismatch it reports the first differing pixel's (x, y) and
writes the actual render alongside the golden as `<name>.actual.pbm`
(git-ignored) for inspection. **Regenerating goldens after a deliberate
layout change** is one command: `MERLINCCU_REGENERATE_GOLDEN=1` (any
non-empty value) in the environment before running `host_tests` rewrites
every golden the run touches -- inspect the diff before committing it, same
as any other generated-file review.

Covers the issue's named pages (Calendar, Calendar Detail, Status Resources,
Share Detail, Settings, Keypad Debug) -- 6 `HOST_TEST` cases, each building a
minimal but deterministic `ConsoleState` fixture and rendering through the
real `screens::draw_menu_screen()` dispatch, not a shortcut. Verified the
harness actually catches a regression (not just a pass-through) by
temporarily shifting `shares_screens.cpp`'s detail-row `start_y` by 16px --
it failed at the exact expected pixel, then was reverted before committing.

## Multicore Admission Checklist

Do not move work to core 1 until these are true:

- The work has a single owner and communicates with core 0 through a queue or
  immutable snapshot.
- The work does not write `ConsoleState`, framebuffer memory, display state,
  or Pico SDK flash state directly.
- Stack usage has been estimated for the background task.
- Flash writes are protected so the second core is not executing from flash
  during erase/program operations.
- lwIP/CYW43 calls remain on their current owner unless explicit locking and
  callback-context rules have been reviewed.

**Exception under design:** the raster-regeneration candidate above
necessarily writes display state (the raster back-buffer) from core 1,
which the second checklist item forbids in general. This is treated as a
deliberate, narrow exception rather than a relaxation of the rule: core 1
would own *only* the raster buffer's dirty-line contents, under the same
producer/consumer discipline the DMA control-channel IRQ already uses today
for content-change adoption, and would not touch `ConsoleState`, softkeys, or
any other UI/display state. This exception applies to that specific design
only, not to display-state work in general, until it has been implemented
and reviewed on hardware.

## Host-Testable Logic

Some pure, data-only logic is deliberately factored into small headers/TUs
that pull in no Pico SDK headers, so `tests/host/` can exercise it with a
native compiler instead of requiring hardware:

- `include/core/alert_ordering.h` — alert list sort order and
  annunciation/acknowledgement rules, extracted from `console_controller.cpp`.
- `include/core/keypad_matrix_decode.h` — the ribbon-pin-pair-to-button
  table and hit-mask closure test, extracted from `input.cpp`. GPIO wiring
  and the "is this line configured" guard stay in `input.cpp`, since that
  depends on per-board config; `input.cpp` static_asserts that its
  hardware-facing `kObservedLines` pin order matches this header's
  `kObservedPanelPins` so the two tables cannot silently desync.
- `include/core/pinter_scheduling.h` — Pinter brew-pack dock/fridge capacity
  accounting and stage-transition rules, extracted from
  `console_controller.cpp` (#48). `console_controller.cpp` still owns the live
  `PinterStatus` array, softkey labels, and routing; this header only decides
  whether a transition is currently allowed and what it changes.
- `include/core/pinter_sync.h` — the household's shared Pinter list (#235):
  its MQTT payload, and which of two versions wins. `pinter_controller`
  stamps a change made on the panel and adopts a newer list;
  `mqtt_manager` carries it.
- `include/core/calendar_navigation.h` — Calendar owner-filter cycling,
  day-offset bounds, and visible-softkey-slot-to-event-index lookup, extracted
  from `console_controller.cpp` (#49). Calendar identity labels
  (`calendar_identity_label`/`calendar_owner_definition`) stay in
  `console_controller.cpp` since they're a configuration concern (reading the
  optional `calendar_identities.h`), not navigation logic. Live Home Assistant
  calendar ingestion (#8, blocked on #33/#34) is out of scope here and will
  fill `ConsoleState.calendar_events` one day at a time, as `calendar_demo::load_day()` does now (only the day on screen is held),
  without needing to change this header.

When adding new pure logic to `console_controller.cpp` or `input.cpp`, prefer
extracting it the same way over adding to files that already require Pico
hardware headers to compile.

## Decision Log

| Date | Decision | Reason | Follow-up |
| --- | --- | --- | --- |
| 2026-07-04 | Use a Home Assistant/local proxy feed for share market data instead of direct provider scraping on the Pico. | Google has no supported Pico-friendly Finance REST API, and direct Yahoo chart fetching caused share-page lockup risk. A local feed keeps third-party API keys, large JSON, and provider churn off the device. | Implement #42 before re-enabling live share values. |
| 2026-07-05 | Added a narrow multicore exception for a dedicated raster-regeneration core (core 1), instead of storing multiple pre-built native raster buffers, to make limited temporal dithering RAM-feasible. | Static RAM is already at ~467 KB of 520 KB (measured via `arm-none-eabi-size` on the compiled firmware), so storing 2+ additional ~98 KB raster buffers for temporal-dithering phases is not viable; regenerating on the fly from a small per-pixel level buffer avoids that cost but needs a core dedicated to it so it doesn't compete with Wi-Fi/HTTP/keypad work on core 0. | Measure actual frame rate and raster-rebuild time on hardware (new instrumentation on the Resources status page) before implementing; see `docs/multicore-raster-regen-design.md`. |
| 2026-07-06 | Add `tests/host/`, a native-compiler CMake project covering keypad matrix decode and alert ordering/acknowledgement, extracted into hardware-independent headers. | Closes issue #14; both areas were previously only reachable through hand testing on real hardware. | Extend the same pattern to other pure logic (e.g. Pinter scheduling, #48) as it's identified. |
| 2026-07-08 | Extract Calendar owner-filter/day-navigation/slot-selection logic into `calendar_navigation.h`, following the #48 Pinter-scheduling split. | Closes issue #49; keeps this logic reviewable and host-testable ahead of the #8/#33/#34 Home Assistant calendar ingestion work landing in the same area. | Split `console_controller.cpp` further per #44 (softkey label construction, status ingestion remain inline). |
| 2026-07-08 | Split the Status page family (root/overview/connectivity/resources/sensors/integrations) out of `screens.cpp` into `status_screens.cpp`, with cross-family primitives promoted into `screens_shared.h`. | Progresses issue #45 as a staged refactor (per the #3 housekeeping notes) rather than one large rewrite; `screens.cpp` dropped from 3319 to 2817 lines with no rendering change. | Repeat the same split for Weather, Calendar, Shares, Pinter, Settings, and Alerts page families. |
| 2026-07-08 | Simplified `set_home_assistant_status`/`set_mqtt_status` in `console_controller.cpp` to use the `operator!=` added for issue #67, instead of re-deriving the same field-by-field comparison inline; did not further split `console_controller.cpp` (#44) beyond this. | The remaining candidates (softkey label construction, status-snapshot ingestion, settings routing) all read/write `g_console_state` directly (463 references in the file) and call private helpers like `update_softkeys_from_state()` -- unlike the #48/#49 splits, which extracted logic that already took explicit parameters instead of touching the global, these would need to either accept a much bigger `ConsoleState&`-threading refactor or expose more of the controller's private surface across a TU boundary. Neither is a small staged step. | Revisit #44 only alongside a deliberate decision on whether `ConsoleState` should be passed explicitly through more of the call chain -- forcing a module split before that decision would just relocate tightly-coupled code, not separate concerns. |
| 2026-07-09 | Split the Weather page family (live weather page, forecast periods, forecast-timeline reconstruction) out of `screens.cpp` into `weather_screens.cpp`; promoted `text_width`, `draw_centered_text`, `WrappedSoftkeyLabel`/`wrap_label_lines`, and `draw_info_page_rows` into `screens_shared.h` since Weather needed them too. | Continues issue #45's staged split. `screens.cpp` dropped from 2817 to 2052 lines with no rendering change (verified via clean firmware rebuild). | Repeat the same split for Calendar, Shares, Pinter, Settings, and Alerts page families. |
| 2026-07-09 | Implemented the list-view milestone of the local air-traffic (ADS-B) feature: `air_traffic_manager.cpp` (plain-TCP altcp state machine against adsb.lol's `/v2/point/...` endpoint, bounded JSON parsing, top-N-by-distance selection) and `air_traffic_screens.cpp` (compact callsign/distance/altitude/bearing table), gated to its own `MenuPage::AirTraffic` page for both display and network fetch (page-isolated, same as share-price fetches). | Closes out the first milestone of issue #74's pre-existing design doc, which explicitly deferred the radar-style visualization in favour of a compact list page built on the established non-blocking manager shape. | Consider the radar-style visualization as a follow-up milestone if the list view proves useful; open question remains whether the `Api-Auth` header name used for private ADS-B feeds is correct (unconfirmed against a real key). |
| 2026-07-09 | Removed the local web config page's admin-password gate entirely (`admin_password`/`require_admin_password` fields, the `SecuritySettings` on-device page, and the per-save password check in `web_config_server.cpp`); promoted the still-needed "Remote Config" (whether the web server runs at all) toggle directly onto the main Settings page. | User request: on a home-network device the per-save password prompt was pure friction with no real threat model behind it, and it was actively causing confusing silent-looking save failures (a wrong/blank password rejects the *entire* form, not just the field being changed). `LegacyRuntimeConfigV1`'s admin_password/require_admin_password fields are kept as-is since that struct is a frozen historical migration snapshot. | If remote (outside-LAN) access is ever wanted, access control will need to be reconsidered from scratch -- there is now no gate at all beyond the Remote Config on/off toggle. |
| 2026-07-09 | Widened the ADS-B response buffer 8KB to 16KB; raised tracked/displayed aircraft from 10 to 24 with an 8-per-page Tabular view (paged via the cursor keys, mirroring the Alert list/`kAlertsPerPage` pattern, including the header's "ADS-B TRAFFIC N/M" convention borrowed from Settings/Alerts); added a Plot view (PPI-style range rings, compass tick, per-aircraft blips with a 10-refresh snail trail) toggled from the page's own `L5` softkey (`AirTrafficViewMode`, `ToggleAirTrafficViewMode`). Trail history is tracked in `air_traffic_manager.cpp` keyed by ICAO24 hex (`g_tracked`), independent of the display-facing top-N selection, and cleared whenever an aircraft drops out of a fetch cycle rather than decayed gradually. | User request, following on from the radius/truncation bug fix -- a wider radius is only useful if there's a way to see and page through more than 10 aircraft, and a spatial "where are they" view was requested as a second presentation alongside the existing table. | Total static RAM (`.bss`) is now ~498.5KB of the 520KB budget (~33.9KB free, down from ~45.6KB before this session) -- worth checking against the Resources page after future additions; the radar view has no aircraft-label decluttering (dense airspace + 24 blips can overlap), which is an accepted simplification for now. |
| 2026-07-10 | Fixed a stack-overflow bug found via live hardware debugging: `console_controller::init()`'s `g_console_state = make_default_console_state();` returned the ~27KB `ConsoleState` by value into an *assignment* (not a direct-initialization the compiler can elide), which required materializing the full struct as a stack temporary -- disassembly confirmed a 27,636-byte stack frame against a 2KB (`PICO_STACK_SIZE`) stack. Converted `make_default_console_state()` to write into a `ConsoleState&` out-parameter instead; also doubled the core-0 stack (`PICO_STACK_SIZE=0x1000` in `CMakeLists.txt`, set before `pico_sdk_init()`) since the live stack-depth canary read exactly 0 bytes free even after the fix. | The CCU stopped booting entirely (silent hang, no serial output past config load) after the ADS-B Tabular/Plot session further grew `ConsoleState`, tipping a pre-existing latent bug into an actual failure. Root-caused via targeted `BOOT:`/`stdio_flush()` checkpoints added temporarily to MerlinCCU.cpp/config_manager.cpp (removed once the call site was found) and confirmed with `arm-none-eabi-objdump` disassembly, not guesswork. | The core-0 stack lives in a dedicated 4KB RP2350 scratch bank (`SCRATCH_Y`), not the general SRAM pool, so 0x1000 is the practical ceiling without custom linker-script surgery; re-check the stack-depth canary after any future change that adds deep call chains or large locals. Grep for other `= some_large_struct_by_value_function();` assignment patterns if a similar hang recurs elsewhere. |
| 2026-08-12 | Made the shares watchlist user-configurable (issue #9): `WatchedShareConfig` (symbol + display name) and `watched_share_count` added to `RuntimeConfig`, edited via a new "Watched Shares" section on the web config form (up to `kMaxWatchedShares` = 6 rows, blank symbol removes a row); `share_price_manager` now seeds its placeholder rows from `config_manager::settings()` every tick instead of a hardcoded `BA.L`/"BAE SYSTEMS" single entry, and the on-device Shares page now builds one `SelectShareSlotN` softkey per configured share (was hardcoded to slot 0 only), matching the existing Pinter/Alert multi-slot softkey pattern. Config version bumped 2->3 with a new `LegacyRuntimeConfigV2`/`migrate_legacy_settings_v2` snapshot of the pre-#9 `RuntimeConfig` shape, since the struct had grown in place since v2 without a version bump (undocumented gap found while implementing this). | Share watching was previously hard-coded to a single stock with no add/remove path anywhere, and the Shares page's per-share softkey wiring only ever addressed slot 0 even though the underlying data model was already a 6-entry array. On-device text entry for arbitrary stock symbols was judged out of scope (no generic alpha keypad text-entry subsystem exists yet -- `LetterMode` only drives a header icon, it isn't wired to any editable buffer), so add/remove goes through the web form, consistent with how Wi-Fi/HA/MQTT/ADS-B config is already edited today. | Live multi-symbol fetching stays out of scope (tracked by #42's local-feed replacement); only watched_shares[0] is ever live-fetched if `kEnableLiveShareFetch` is turned back on. If an on-device add/remove flow is wanted later, it needs a generic keypad text-entry state machine first (the coordinate_editor.cpp pattern from #87 only handles numeric lat/long, not arbitrary alpha symbols). |
| 2026-08-12 | Added RAM/size budget tracking (issue #15): the Resources status page's "STATIC RAM" figure now reads real linked `.data`+`.bss` usage from Pico SDK linker symbols (`__end__`, `__StackLimit`) instead of just `sizeof(ConsoleState)` plus the double UI framebuffer; the "HEAP LIVE" row (previously hardcoded `-` despite `HeapStatus` already being tracked) and a new "STACK FREE" row (from the existing `stack_high_water_free_bytes()` canary scan, now also sampled into `ConsoleState` alongside heap/loop-load) are both wired up; added `tools/check_size_budget.py` to reproduce the same flash/RAM figures from a built `.map` file outside the device, replacing the ad hoc `arm-none-eabi-size` runs previously pasted into this log by hand (see the 2026-07-05 and 2026-07-09 entries above). | The old static-RAM figure was a proxy that had drifted badly from reality: it showed ~48KB against a hardcoded "520KB" budget (implying ~91% free) when real `.data`+`.bss` usage was ~495KB -- a ~10x undercount that made the documented review rule ("check any new 1KB+ static buffer against the Resources page's tracked totals") check a number disconnected from the real constraint. Also found in the process: the RP2350's usable linked `RAM` region is 512KiB, not the chip's 520KB physical SRAM total -- SRAM8/SRAM9 (8KiB) sit outside the linker's contiguous `RAM` output section, so the long-used "520KB" budget denominator was never quite right either. | Real headroom as of this change is ~17.5KB free (506.7KB of 512KB, 96.7%) -- run `tools/check_size_budget.py` before adding any further static storage; several open issues (#10 weather icons, #56 core-1 raster regen buffers) plan meaningful new static allocation and will need to budget against this real number, not the old proxy. Stack headroom is now visible on-device too but still per-core-0 only; no equivalent exists for a future core-1 stack if #56 proceeds. |
| 2026-08-13 | Added a consistent stale-data display policy across Weather, Shares, Air Traffic, and the Status Integrations/Sensors pages (issue #16): one shared `screens::build_data_freshness_text()` helper producing "LIVE"/"STALE Xm"/"NO DATA"; new boot-uptime `last_success_ms`-style timestamp fields on `HomeAssistantStatus`/`ShareMarketStatus`/`AirTrafficStatus`, stamped at each manager's genuine success point; a new 30s `next_freshness_redraw` tick in `MerlinCCU.cpp` so the age text keeps advancing even when no other field changes. See the new "Stale-Data Display Policy" doc section above for the full contract. | Before this, four different pages used four different vocabularies for the same underlying problem ("Live"/"Demo", "Valid"/"-", "WAITING FOR DATA"/"NO AIRCRAFT NEARBY", and Weather showing no staleness indicator at all -- a silently-stuck feed looked identical to a live one). Scoped as the "full policy" option rather than a smaller MVP after user confirmation, since a partial fix would have left the same inconsistency for whichever subsystem was skipped. | MQTT was deliberately left out (connection-state concept, not a data-freshness one). Shares' freshness plumbing is currently inert in practice -- `last_success_ms` only advances once `kEnableLiveShareFetch` is re-enabled (#42) -- but the wiring is in place so that transition doesn't need a second pass through every display page. |
| 2026-08-13 | Implemented the local Home Assistant share-price feed (issue #42), replacing the dead Yahoo TLS fetch path in `share_price_manager.cpp` with a plain-TCP local-endpoint client modeled on `air_traffic_manager.cpp`'s connect/request/parse skeleton (no TLS needed for a local fetch). Reuses `home_assistant_host`/`home_assistant_port` per the issue's proposed contract, gated by a new independent `shares_feed_enabled`/`shares_feed_token` config pair (mirroring how `air_traffic_enabled`/`air_traffic_api_key` stay independent of the HA section). Parses `{"shares":[...]}` with the same bounded, string-aware JSON-array approach `air_traffic_manager.cpp` already uses for `{"ac":[...]}`, matching by `symbol` against the issue #9 watchlist so every configured share updates from one request, not just index 0 as the old Yahoo path did. `ShareMarketStatus::last_success_ms` (added for issue #16) now becomes live once a fetch actually succeeds, so the Weather/Shares/Integrations freshness UI needed no further changes. Config version bumped 3->4 with a `LegacyRuntimeConfigV3` snapshot. See `docs/share-feed-design.md` for the full endpoint contract, Home Assistant setup sketch, and provider recommendations. | Direct third-party fetching (the original Yahoo path) caused a share-detail lockup (#19) and was disabled pending exactly this replacement -- see the 2026-07-04 decision entry above. `air_traffic_manager.cpp` was the better template than `home_assistant_manager.cpp` for a NEW plain-HTTP client: no TLS complexity, no dual-mode (HA-entity vs direct-provider) branching to thread through, and it already had the exact bounded-JSON-array parsing shape (`find_object_end`, bounded `extract_bounded_string`/`extract_bounded_number`) this needed for a `{"shares":[...]}` array instead of the old single-object Yahoo response. | Duplicates the bounded-JSON helpers `air_traffic_manager.cpp` already has rather than sharing them -- deliberate, since issue #46 ("Extract Shared Bounded HTTP Client And Response Parser") is the tracked follow-up for that consolidation, and doing it as a drive-by here would have coupled two otherwise-independent changes. Also shrunk `share_price_manager.cpp`'s response buffer 16KB->4KB (the old Yahoo chart payload needed the headroom, the new compact multi-share JSON doesn't) to help the tight RAM budget from #15, but total static RAM still grew ~5.7KB net on this branch (new config/manager fields elsewhere) -- not fully root-caused per-symbol, but `tools/check_size_budget.py` confirms it stays within budget (~11.9KB free of 512KB). Freshness is tracked per-fetch-cycle, not per-share (see share-feed-design.md's Known Limitations) -- a share the feed silently stops reporting on will still show "LIVE" alongside shares that are genuinely fresh, until a future change adds per-share timestamps if that proves to matter in practice. |
| 2026-08-13 | Extracted shared HTTP response parsing (issue #46) into `http_response.h`/`.cpp` from three independently-converged copies in `home_assistant_manager.cpp`, `air_traffic_manager.cpp`, and `share_price_manager.cpp`, standardizing on Home Assistant's implementation (the most mature: proper case-insensitive header lookup, `Content-Length` parsing, buffered-completion detection) rather than the other two managers' simpler raw-substring versions. `air_traffic_manager.cpp` gained chunked-body dechunking it didn't previously have at all, and both `air_traffic_manager.cpp`/`share_price_manager.cpp` gained early completion detection via `Content-Length` (previously only chunked responses could complete before connection close). New pure functions are host-tested (`tests/host/test_http_response.cpp`). See the new "Network Helper Ownership Boundary" section above for exactly what did and didn't move. | User explicitly chose the fuller-risk option after being asked: a partial extraction (pure functions only, one manager's behavior unchanged) was on the table given all three managers involved have a real lockup incident in their history (#19) and none of this could be verified on real hardware in this session. Discovered mid-implementation that the three managers' HTTP handling wasn't just duplicated but different in quality and in completion-handling *shape* (HA processes inline from the recv callback; the other two defer to `update()` specifically to avoid PCB-reentrancy issues) -- unifying the parsing was judged safe and valuable; unifying the completion-handling architecture was judged out of scope for this pass (see the ownership-boundary doc's reasoning). | JSON body parsing remains duplicated between `air_traffic_manager.cpp` and `share_price_manager.cpp` (`find_object_end`/`extract_bounded_string`/`extract_bounded_number`) -- deliberately deferred, not forgotten; a future pass can fold it into `http_response` or a sibling module if it's still worth doing. The inline-vs-deferred completion-handling question above is unresolved, not just deferred -- worth a dedicated look if HA's manager is ever extended in a way that makes its reentrancy window realistic (e.g. adding an in-flight period/parameter change the way shares has). None of this was exercised against a real HTTP server in this session; verify on hardware before trusting the early-completion behavior change under real network conditions. |
| 2026-08-13 | Split weather/Home Assistant parsing out of `home_assistant_manager.cpp`'s network transport (issue #47) into five pure modules -- `weather_json_scan`, `weather_normalisation`, `weather_forecast_parser`, `home_assistant_weather_parser`, `open_meteo_parser` -- taking the "full split" scope the issue itself proposed rather than a narrower first slice. Notably pulled Home Assistant's current-weather-entity parsing out of `handle_http_status()` (the transport file's lwIP receive callback), where it had been inlined with no dedicated function at all, unlike Open-Meteo's equivalent. New pure functions are host-tested (37 new cases across `tests/host/test_weather_*.cpp`). See the new "Weather Parsing Ownership Boundary" section above. | User was asked whether to take the full issue-scoped split or a safer slice (JSON primitives + Open-Meteo only, leaving the trickier inline-HA-entity extraction for a follow-up issue) given the file's size (3546 lines) and complete lack of existing host coverage; chose the full split. | Once the inline HA-entity block was extracted, ~30 of this file's own wrapper-style functions (kept in #46's extraction as thin pass-throughs) turned out to have no remaining caller in this file and were deleted rather than left as dead code -- a larger diff than #46's "every wrapper stays" precedent, but correct once the only call site moved into a module. `time_manager.cpp` is still not host-buildable (Pico SDK dependency), papered over for this one call site via a host-only stub (see the ownership-boundary section); a real fix would need `time_manager`'s own ISO-datetime-to-local-time conversion extracted into something host-testable, out of scope here. None of this was exercised against a real Home Assistant or Open-Meteo server in this session -- verify on hardware before trusting the extracted HA-entity parsing (previously untested even implicitly, since it lived inline in a callback) against real API responses. |
| 2026-08-13 | Added fixture-based regression tests for the share-price and air-traffic response parsers (issue #72), extracting `share_price_manager.cpp`'s shares-feed parsing and `air_traffic_manager.cpp`'s aircraft-list parsing into pure modules (`share_feed_parser`, `air_traffic_response_parser`) first, since neither was host-testable as-is -- same situation `home_assistant_manager.cpp` was in before #46/#47. Also consolidated the two managers' independently-converged bounded-JSON helper set into one shared `bounded_json` module, fixing a small behavioral divergence found in the process (`extract_bounded_number`'s quoted-value handling). 24 new host tests, each provider with a realistic full-response fixture plus malformed/edge-case ones, closing the last gap #72's acceptance criteria named. See the new "Share/Air-Traffic Parser Ownership Boundary" section above. | User chose the full scope (extract + consolidate + fixture-test both providers) over a shares-only slice or a tests-only pass, given both managers needed the same #46/#47-style extraction before fixture tests could mean anything, and the duplicated-helper divergence was worth fixing once found rather than working around. | Static RAM dropped ~512 bytes and flash ~1.8KB versus the pre-#72 baseline -- a genuine (if small) improvement from de-duplicating the bounded-JSON helpers and turning a 512-byte scratch global into a local variable, not measurement noise (verified via full clean rebuild). None of this was exercised against a real adsb.lol feed or local HA shares endpoint in this session -- the fixtures are built from the documented contracts (`docs/share-feed-design.md`, `docs/adsb-air-traffic-feature-design.md`), not captured real traffic. |
| 2026-08-13 | Fixed a two-part proportions regression in the web Display Preview page (`web_config_server.cpp`'s `build_preview_page()`) left over from issue #79's pixel-for-pixel canvas fix. Part one: `--rect-key-w`/`--rect-key-h`/`--font-small`/`--font-large` (top-row and A-Z keypad matrix buttons) were never scaled down when the display panel shrank ~25% (358x450 -> 270x338) to render at native resolution, so the keys read as oversized; `.display-shell` also had no `justify-content`, so the now-narrower display+softkey column left-aligned within `.display-bay` while the (justify-content:center) top-row/keypad stayed centered, reading as the whole preview shifted left -- fixed by scaling the four CSS variables by the same ~0.75 factor (78/56/12/18px -> 59/42/9/14px) and adding `justify-content:center` to `.display-shell`. Part two, found from a follow-up screenshot after part one shipped: with the keypad/display now genuinely smaller, the outer `.ccu`/`.ccu-fixed` panel (still hardcoded to the original 560px) and the `.display-bay`/`.keybed` background boxes (both stretching to fill their block-level parent's full width by default) left a large empty margin around the shrunk content -- fixed by shrinking `.ccu`/`.ccu-fixed` to 472px (keeping the same ~18px slack around the widest row, `.display-shell` at 426px, that the original 560px/514px pairing had) and giving `.display-bay`/`.keybed` `width:fit-content;margin:...auto 0` so they hug their content instead of stretching. | User reported the regression with a screenshot after this session's #72 work merged, then reported a second, related regression ("now the ccu is too wide") from a follow-up screenshot once part one was pushed -- both root-caused via reading the actual CSS box model rather than guesswork, tracing the underlying cause to the same commit `02eb726` (#79) leaving several sibling elements unscaled/unstretched when it shrank the display panel. | Not visually verified in a browser this session -- no way to run the Pico's actual HTTP server or a dev-server equivalent for this embedded page locally; both fixes are CSS-only, worked out by hand from the exact box-model math and verified by clean firmware rebuilds only. Ask the user to confirm the preview looks right before considering issue #79 fully closed -- a third round of adjustment wouldn't be surprising given the first two both missed a sibling element. |
| 2026-08-13 | Split the Calendar page family (shared calendar overview, event-detail page) out of `screens.cpp` into `calendar_screens.cpp`, continuing issue #45's staged split (Status: 2026-07-08, Weather: 2026-07-09). Owner-label lookup, weekday/relative-day text formatting, and the footer arrow drawing all moved together since they're Calendar-only; the shared `screens_shared.h` primitives (`DetailRow`/`draw_compact_detail_rows`/`draw_centered_text`) stayed put and are called through the `screens::` qualifier, matching the Status/Weather precedent. `screens.cpp` dropped from 2195 to 1950 lines with no rendering change (verified via clean firmware rebuild). | Continues the staged `screens.cpp` split rather than attempting Shares/Pinter/Settings/Alerts in the same pass -- picked Calendar as the next candidate since it was fully self-contained (no helpers shared with any other still-in-file page family, unlike Shares' graph-plotting helpers which Local Conditions Graph also needs). | Shares, Pinter, Settings, and Alerts remain in `screens.cpp`. Settings in particular bundles 11 `MenuPage` sub-pages (Device/Wifi/HomeAssistant/Mqtt/AirTraffic/ScreenSaver/WeatherSources/TimeZone/Alignment/KeypadDebug/GreyscaleTest) behind mostly-stub bodies and is a worse first pick than the others -- likely worth its own scoped follow-up rather than one more "move everything" pass. Local Conditions/Local Conditions Graph also still live in `screens.cpp`, sharing graph-plotting helpers with the not-yet-split Shares detail page; whichever of the two moves first will need to promote those helpers into `screens_shared.h`. |
| 2026-08-13 | Finished issue #45's staged `screens.cpp` split: Pinter, Shares, Settings, and Alert pages moved into `pinter_screens.cpp`, `shares_screens.cpp`, `settings_screens.cpp`, and `alert_screens.cpp` respectively, following the same pattern as the earlier Status/Weather/Calendar splits. Two helper groups needed promoting into `screens_shared.h` first since code on both sides of a split needed them: the graph-plotting primitives (`GraphPlotArea`/`draw_graph_plot_border`/`graph_plot_x`/`graph_plot_y`, needed by both the moved Shares history graph and the still-in-file Local Conditions history graph) and the softkey-bracket-drawing primitive (`draw_softkey_selection_brackets`, needed by both the core softkey-label renderer that stays in `screens.cpp` and Settings' screen-saver timeout scratchpad that moved out). `screens.cpp`: 1950 -> 1455 lines (3319 -> 1455 across the whole staged effort since 2026-07-08, a 56% reduction). No rendering change -- pure code motion, verified via full clean firmware rebuild. Closes #45. | User explicitly asked to keep splitting until the issue could be closed, after the Calendar-only PR left it open. Settings had been flagged as the worst next candidate (11 mostly-stub sub-pages) in the prior entry, but turned out mechanically straightforward once actually attempted -- the placeholder bodies meant most of its bulk was `(void)fb; (void)console_state;` pairs, not real logic to untangle. | Local Conditions and Local Conditions Graph remain in `screens.cpp` -- deliberately, since the issue's own scope list never named them, and they share the newly-promoted graph-plotting helpers with Shares rather than needing their own split. `screens.cpp` is now down to: shared/exposed primitives, `menu_page_title`, the Home page, `draw_demo_screen`/`draw_calibration_screen` (non-menu diagnostic screens), and `draw_menu_screen`'s dispatch -- a reasonable long-term shape per the issue's acceptance criteria ("reduced to shared helpers and dispatch, or otherwise materially smaller"). |
| 2026-08-13 | Added golden-image (pixel snapshot) regression tests for `screens.cpp` rendering (issue #71). Made the whole render layer host-testable first: moved `program_flash_bytes`/`static_ram_bytes`/`total_ram_bytes` (previously read live from linker symbols during every Resources-page render) into a new `ImageFootprintStatus` field on `ConsoleState`, sampled once at construction; added `present_skipped_count` to the existing `DisplayTimingStatus`; threaded an explicit `now_ms` parameter through `screens::draw_menu_screen()` and the 5 call sites that previously called `to_ms_since_boot(get_absolute_time())` directly; dropped `panel_config.h`'s `pico/stdlib.h` dependency (one `uint` typedef, changed to `unsigned int`); stubbed `config_manager::settings()` and `environment_sensor_manager::air_quality_band_text()` for the host build (both have real implementations with real hardware dependencies not worth extracting for this issue alone). Added `tests/host/golden_test_support.h/.cpp` (PBM-based goldens, byte-compare with pixel-coordinate diagnostics on mismatch, `MERLINCCU_REGENERATE_GOLDEN=1` to regenerate) and `test_golden_screens.cpp` covering Calendar, Calendar Detail, Status Resources, Share Detail, Settings, and Keypad Debug. Bumped `tests/host/`'s C++ standard to 20 (MSVC has no GNU-extensions mode, and the firmware's `-std=gnu++17` accepts designated initializers -- several `ConsoleState`-adjacent structs use them -- that strict C++17 doesn't). See the new "Golden-Image Rendering Tests" section above for the full list of what was blocking host-compilation and how each was resolved. | User asked to look closer at the exact blocking call sites before choosing between a clean refactor (inject dependencies, sample linker-symbol reads once) and host-only stub headers; the closer look found more blockers than the issue's own text described (3 linker-symbol-reading functions, not 1, plus `present_skipped_count`, `config_manager::settings()`, and a stray unused `#include "display.h"` inherited from issue #45's split) -- proceeded with the clean-refactor approach throughout except where the real implementation was itself hardware-bound (`config_manager`, `environment_sensor_manager`), which got stubs matching the issue #47 precedent instead. | Verified the harness catches real regressions, not just passes trivially, by deliberately shifting a coordinate in `shares_screens.cpp` and confirming the golden test failed at the exact expected pixel before reverting. Local Conditions/Local Conditions Graph and the remaining ~19 renderer functions have no golden coverage yet -- the issue's acceptance criteria named 4 pages as the minimum ("at least"), not full coverage; extending to more pages is straightforward now that the host-compilation blockers are cleared, just needs fixture data per page. None of this was run against real hardware -- the goldens are pixel-exact captures of *this session's* render output, not independently verified against a physical panel photograph. |
| 2026-08-13 | Started issue #44's staged `console_controller.cpp` split: extracted the Pinter workflow (brew catalogue metadata, dock/fridge capacity accounting, softkey label construction, start/advance/reset state machine, flash-save deferral) into `pinter_controller.h`/`.cpp`. Every extracted function takes `ConsoleState&`/`const ConsoleState&` explicitly rather than reaching for a hidden global, matching the #45 display-split pattern. The generic softkey-label scratch-buffer helpers (`build_selection_softkey_label`, `build_uppercase_title`, plus a new `dynamic_softkey_label_buffer` accessor) moved from the file's anonymous namespace into an exposed `console_controller::console_controller_internal` namespace (declared in a new `console_controller_internal.h`, not part of the public `console_controller.h` API) so `pinter_controller.cpp` can share them; the rest of `console_controller.cpp` keeps using them unqualified via a `using` declaration. `console_controller.cpp`: 4817 -> 4290 lines (11% reduction), no behavioural change (verified via clean firmware rebuild, all 206 host tests, and identical `.bss`/`.data` size against a stashed pre-change baseline build). | 2026-07-08's Decision Log entry flagged this file's remaining candidates (softkey construction, alert sync, Pinter, calendar, settings routing, status ingestion) as too entangled via a 463-reference global for a small staged step. A closer read this session found the entanglement worse than that entry described -- `update_softkeys_from_state()`/`apply_softkey_route()` are 800+/370+-line dispatchers every candidate module needs to call back into, and there is no golden-image-style regression coverage for controller logic the way #71 gave the display layer. User was offered a staged-first-cut vs. full-one-PR choice with that risk stated; chose staged, picking Pinter as the cleanest-bounded candidate to prove the explicit-`ConsoleState&`-parameter pattern actually works here before committing to the rest. | Alert synchronisation, calendar filtering/navigation, settings route handling, and softkey construction/dispatch remain in `console_controller.cpp`. Alert sync (`sync_system_alerts()`, ~275 lines) looks like the next-cleanest candidate on the same read-only-state-plus-own-counters shape Pinter had; softkey construction/dispatch (`update_softkeys_from_state()`/`apply_softkey_route()`) should stay last, as the top-level orchestrator every other split calls into, mirroring how `screens.cpp` kept `draw_menu_screen()` after #45. |
| 2026-08-13 | Continued issue #44's staged `console_controller.cpp` split: extracted alert state synchronisation (the `AlertCode` enum, failure-sample counters, active-alert queue mutation, `sync_system_alerts()`, and the alert list/detail-page open flows) into `alert_controller.h`/`.cpp`, following the same `ConsoleState&`-parameter pattern as the Pinter extraction earlier this session. `AlertCode` itself stayed a private implementation detail of `alert_controller.cpp` -- the one place `console_controller.cpp` needs to touch a specific alert's suppression state (the `AlertAccept` route) does so through a new `suppress_alert_code(uint8_t)` taking the raw `ActiveAlert::code` index, not the enum. A new `annunciation_summary()` accessor was added (not a mechanical move) so `update_lamps_from_state()` can read the annunciation summary for lamp state without `console_controller.cpp` needing direct access to the now-private `g_alert_acknowledged_sequence` counter. `console_controller.cpp`: 4290 -> 3615 lines (4817 -> 3615 across both staged steps this session, 25% reduction). No behavioural change intended (verified via clean firmware rebuild, all 206 host tests, and unchanged flash/RAM growth pattern -- +168 bytes flash, RAM unchanged). | Alert sync was identified as the next-cleanest candidate in the prior entry: like Pinter, it reads broadly from `ConsoleState` but writes back only to its own queue/counters, with no dependency on the still-in-file softkey dispatcher beyond the shared label-buffer primitives already exposed via `console_controller_internal`. | Calendar filtering/navigation, settings route handling, and softkey construction/dispatch (`update_softkeys_from_state()`/`apply_softkey_route()`) remain in `console_controller.cpp`. Softkey dispatch should still stay last, as the top-level orchestrator every split module is called from -- extracting it before the others would mean threading `ConsoleState&` through a function that calls back into every other module, the reverse of the dependency direction this staged approach has relied on so far. |
| 2026-08-13 | Finished issue #44's staged `console_controller.cpp` split: extracted calendar owner filtering/day navigation into `calendar_controller.h`/`.cpp`, then settings route handling, softkey-caption formatting, weather/time-zone/screen-saver static definition tables, and the screen-saver timeout scratchpad into `settings_controller.h`/`.cpp` (bundling in a few small state toggles -- share-slot selection, air-traffic view mode/paging -- that shared its shape but fit no other module). `console_controller.cpp`: 3615 -> 3448 -> 2508 lines across these two steps (4817 -> 2508 total this session, a 48% reduction). Core keypad text-entry primitives (`letter_mode_text`, `button_digit_value`, `alpha_character_from_button`, `text_character_from_button`) stayed in `console_controller.cpp` rather than moving to `settings_controller.cpp`, since they're used broadly by `handle_button_event`'s general text entry, not just the screen-saver timeout scratchpad -- `button_digit_value` is reachable from `settings_controller.cpp` via a new `console_controller_internal::keypad_digit_value()` accessor. Closes #44: the file now holds what the #45 display-split precedent left in `screens.cpp` -- shared primitives, status ingestion, and the `update_softkeys_from_state()`/`apply_softkey_route()` dispatch every extracted module is called from -- deliberately left as the dispatcher rather than split further, matching how `screens.cpp` kept `draw_menu_screen()`. No behavioural change intended across any of the four staged commits (verified via clean firmware rebuild after each step, 206/206 host tests, and flash/RAM tracked against a stashed pre-session baseline build throughout -- final numbers flat to slightly improved, not regressed). | Continued the staged approach from the prior two entries once the Pinter and alert extractions proved the `ConsoleState&`-parameter pattern held up cleanly against this file's heavier entanglement. Calendar was next-cleanest (small, self-contained, like Pinter/alert); Settings was tackled last and largest since it was the true "everything else" bucket the issue's own candidate list named, and the interleaving with core input-handling primitives (letter mode, digit/character decoding) needed to be read carefully rather than assumed extractable. | The staged, multi-PR path this issue took (rather than one large rewrite) is itself worth noting for future large-file splits: reconnaissance underestimated the entanglement twice (this file's dispatcher size, then the settings/core-input interleaving) and course-correcting after each staged PR caught both before they became a problem, versus discovering them mid-way through a single unreviewable diff. `update_softkeys_from_state()` and `apply_softkey_route()` remain 800+/370+ line dispatch functions with no golden-image-style regression coverage the way `screens.cpp` has since #71 -- a natural next step if this area sees heavy churn, though not required by #44's own acceptance criteria. |
| 2026-08-13 | Follow-up to #44 (already closed): extracted the last named-but-skipped candidate, status snapshot ingestion, into `status_controller.h`/`.cpp` -- the `set_*_status()` change-detection/copy logic for Wi-Fi, time, Home Assistant, MQTT, air traffic, share market, environment sensor, keypad monitor, main-loop load, heap, stack, and display-timing snapshots. Unlike the other three modules, these functions are part of the public `console_controller.h` API, so `console_controller.cpp`'s `set_*_status()` bodies became thin forwarders (`if (!status_controller::set_wifi_status(g_console_state, wifi_status)) return false; update_softkeys_from_state(); return true;`) rather than disappearing outright -- `update_softkeys_from_state()` is private dispatch a split-out module can't reach, so the "trigger a redraw" side effect had to stay behind in the forwarder while the change-detection/copy logic moved. `console_controller.cpp`: 2508 -> 2280 lines (4817 -> 2280 across all five staged steps this session, a 53% reduction). | User asked whether anything from the original candidate list had been missed after #44 was already closed; status ingestion was the one area explicitly named in the issue text that hadn't been touched, so it was worth finishing even though the issue's acceptance bar had already been met without it. | This is very likely the natural stopping point: what remains in `console_controller.cpp` (shared softkey/lamp-index primitives, keypad LTRS text-entry decode, the `update_softkeys_from_state()`/`apply_softkey_route()`/`handle_button_event()` dispatch chain, and the public API surface) has no more self-contained, independently-reusable chunks left to pull out without fragmenting the dispatcher itself -- which would just relocate tightly-coupled code, not separate concerns, the same reasoning the 2026-07-08 entry used to defer this file's split in the first place. |
| 2026-08-14 | Investigated issue #104 (static RAM at 97.6%, ~12KB free) with `arm-none-eabi-nm --print-size --size-sort` against the linked `.elf`. Found the biggest reducible items were not what the Resources page's aggregate figure suggested: the two display raster buffers (38% of all static RAM) are load-bearing display pipeline, not a quick win; `ram_heap` (65KB) turned out to be lwIP's internal `MEM_SIZE` pool, not newlib's heap; `memp_memory_PBUF_POOL_base` (37KB) is lwIP's `PBUF_POOL_SIZE`; and the three ~16-24KB HTTP response buffers (`home_assistant_manager`, `air_traffic_manager`, `web_config_server`) have no sizing rationale in code, with `air_traffic_manager`'s already documented as having been *widened* once after a real overflow. None of these four had real usage data to size against (lwIP's `MEM_STATS`/`MEMP_STATS` were off), unlike `share_price_manager`'s prior 16KB->4KB reduction (#42), which was justified by a provable bound from a known-compact JSON contract. Rather than guess -- this project's incident history includes both #19's network lockup and the ADS-B buffer's own prior overflow -- added instrumentation instead: enabled `MEM_STATS`/`MEMP_STATS` in `lwipopts.h` (+276 bytes RAM) and added high-water-mark tracking (`g_response_peak_len` / `g_response_ever_truncated`) to all four response buffers, all reported via the existing `PERIODIC_LOG`/`debug_logging::kEnablePeriodicSerialOutput` gate (zero cost when disabled, as today). | User asked whether the Resources page's static-RAM WARN was worth worrying about; it is (2.4% headroom, two open issues planning new allocation), but the obvious-looking reduction targets turned out to have documented reasons they're sized the way they are, or no way to verify a smaller size is safe without hardware. Guessing wrong risks reintroducing a failure mode this project has already hit twice. | Real numbers now require one real-hardware bring-up session: flip `kEnablePeriodicSerialOutput` on, run the device through its normal network-heavy paths (weather/calendar fetch, ADS-B fetch, share fetch, web config page loads) for a while, and read back `lwip_mem`/`pbuf_pool` peaks and each buffer's `peak`/`ever_truncated` line over serial. Only then does shrinking any of these four numbers move from a guess to a measured decision. If `air_traffic_manager`'s `g_response_ever_truncated` comes back true even at 16KB, that buffer needs widening again, not shrinking. |
| 2026-08-14 | Added host-test coverage for the five `console_controller.cpp`-split modules (`pinter_controller`, `alert_controller`, `calendar_controller`, `settings_controller`, `status_controller`) that had none since #44 (issue #78). None were host-buildable as-is: `pico/error.h` usage in two files was replaced with a local `kNoErrorCode` constant (same pattern #71 used); `console_controller.cpp`, `pinter_controller.cpp`, and the rest link-required three symbols with no host-safe implementation -- `make_default_console_state()` (real one reads flash linker symbols, #71), `pinter_store::save()`, and `config_manager::save()` (only `settings()` was stubbed before). Added `tests/host/stubs/console_model_stub.cpp` (bare zero-initialized `ConsoleState`, since real test fixtures are built by hand, not via this function) and `stubs/pinter_store_stub.cpp` (no-op success); extended `stubs/config_manager_stub.cpp` with a stateful `save()` that mirrors the real implementation's observable contract (updates in-memory settings immediately via the same `config_persistence::sanitize_settings()`, omitting only the flash write) rather than a fixed default. 70 new test cases across 5 new files. | User asked whether anything had been missed on a prior "increase test scope" pass (#78); an earlier audit comment on that issue had scoped it down to #71/#72 (both now closed), but the five new controller modules this session's #44 work created had no coverage of their own -- a genuine, currently-uncovered gap achievable without hardware, unlike the issue's original "automate via the web preview" framing. | Found and fixed three real test-authoring bugs the new tests caught by actually running: two status_controller change-detection tests whose "before" value coincidentally matched `ConsoleState`'s zero-initialized default (so the first call was never actually a change); a Pinter flush test not accounting for `g_pinter_save_pending` being a file-scope static shared across every test in the binary; and `settings_controller::handle_timeout_edit_event()`'s digit decoding depending on `console_controller.cpp`'s private `g_console_state.letter_mode` rather than the `ConsoleState&` parameter the function nominally takes -- undetectable from a unit test without going through the full public button-event API, so that path stays untested and is called out in the test file. `select_weather_source()`/`select_relative_time_zone()`/`select_screen_saver()`/`toggle_*_enabled()` have the same hidden-global characteristic (they mutate through `persist_runtime_config_change()` into `g_console_state`, not the passed state) and are also not covered, noted in `test_settings_controller.cpp`. |
| 2026-08-14 | Restored the above Decision Log entry after it was silently dropped by a merge-conflict resolution ("take incoming") when PR #107 was merged into `main` -- PR #105's and #106's entries had been added at the same insertion point (immediately before this table's blank template row) after PR #107's branch was created, so the conflict was a same-location table insert. All of PR #107's actual code (5 new test files, 3 stub files, `CMakeLists.txt` entries) landed correctly; only this prose paragraph was lost. | User reported resolving a merge conflict by taking the incoming change; given that phrase alone doesn't say which side "incoming" was or which file, checked `origin/main` directly rather than assuming the resolution was safe. | Worth remembering for any file multiple concurrently-open PRs append to at a fixed location (this Decision Log table, changelogs, etc.): a same-spot conflict is likely, and "take incoming" during a *branch* update (merging `main` into a PR branch, as opposed to merging the PR into `main`) can discard the PR's own not-yet-merged addition at that spot without it being obvious from the resolution alone. Diffing the merged result against each source side (not just trusting the conflict resolution) is the reliable check. |
| 2026-08-14 | Documentation audit pass for issue #3 (recurring repository hygiene review). Fixed staleness accumulated from this session's #44/#45 controller/screen splits and #9/#42 share-feed work: this file's own "Current Runtime Shape" section still described `console_controller.cpp` as owning alert state and `screens.cpp` as having Calendar/Shares/Pinter/Settings/Alerts "pending" a split that finished weeks ago; `README.md` still described an admin-password web-config gate that had been removed, a "pending" share feed that issue #42 implemented, non-configurable watched shares that issue #9 made configurable, and a "Host Tests" section describing only keypad/alert coverage against a suite that has since grown to include golden-image rendering and the five split controller modules; `docs/alerts.md` still referenced the now-nonexistent `console_controller::sync_system_alerts()` and had its Alert Catalogue and Missing Telemetry tables empty since the doc was created -- filled both from `alert_controller.cpp`'s current 17-code `AlertCode` enum and `sync()` body. AGENTS.md was read in full and found to need no changes -- healthy, within the issue's own target size, no stale references found. | User picked issue #3 explicitly, with an explicit "do not close it" instruction reinforcing the issue's own documented history (it was previously closed by mistake and had to be reopened over a missed 2026-07-04 "keep open" note). This pass targeted concrete, verifiable staleness only, per the issue's stated preference to avoid recommending change for its own sake. | Issue #3 remains open by design as a recurring item; this is one pass, not a closing one. Not yet done from the issue's own five-pass list: a README "deflation" pass (trimming rather than just correcting), a hardware-docs reconciliation pass, and a documentation-map pass. `alert_controller.cpp`'s `DisplayPipelineLag` alert has a stale-in-a-different-sense placeholder: its comment says frame-timing telemetry isn't available, but `DisplayTimingStatus.present_skipped_count` was added under issue #71 and the alert still hardcodes `false` -- flagged in the new Missing Telemetry table rather than fixed here, since wiring it up is a behavioural change, not a documentation one. |
| 2026-08-14 | Audited issue #18 (Complete Pinter Scheduling Assistant) against its own acceptance criteria: full-flow state machine (`pinter_scheduling.cpp`), dock/fridge capacity gating with an on-screen block-reason message (not just a squeezed softkey hint), bounds-checked day-adjustment validation, wear-leveled/CRC-validated flash persistence (`pinter_store.cpp`/`pinter_persistence.cpp`), a read-only web `/pinter` activity timeline, and existing host test coverage (issue #78) -- no missing steps, validation gaps, or placeholder behaviour found in the Pinter-specific code. Fixed one narrowing-conversion compiler warning found during the review (`pinter_controller.cpp`'s `confirm_start()`, `size_t`->`uint8_t` via an explicit `static_cast`, since `brew_catalogue_index()`'s return is already bounds-checked against the `uint8_t`-sized catalogue). Closed #18 as already complete. | User picked #18 expecting real completion/hardening work; a full read against the issue's own acceptance criteria found nothing to harden, so reported that back rather than inventing unnecessary changes, and the user confirmed closing it. | One adjacent, genuine placeholder was found but intentionally left alone since it's outside #18's Pinter-only scope: the `Shares` page's "REMOVE" softkey is permanently wired to `SoftKeyRoute::None, false` (dead, unimplemented). Worth its own issue if useful. |
| 2026-08-14 | Fixed a gap in #106's #104 RAM instrumentation: `home_assistant_manager::g_response`'s peak-usage tracking was only ever surfaced through the pre-existing `direct_weather_log()` helper, which is gated behind its own `kEnableDirectWeatherSerialDiagnostics` flag *and* explicitly skips logging whenever `g_active_weather_source == WeatherSource::HomeAssistant` -- so a user actually running HA as their weather/entity source (the most fully-integrated path) would get zero peak-size data for this buffer no matter what, since every `RequestKind` (`ProbeApi`/`FetchTrackedEntity`/`FetchWeatherEntity`/`FetchWeatherForecast`/`FetchWeatherDailyForecast`/`FetchSunEntity`/`PublishSelfEntity`) cycles through this one shared buffer via `advance_request_kind()`. Added an unconditional `PERIODIC_LOG` at the top of `handle_http_status()` (the single dispatch point every request kind's response passes through) reporting `g_response_peak_len` regardless of weather source or request kind. | User picked up issue #104 to actually run the real-hardware session PR #106 was left waiting on; before sending them off to collect data, re-read the instrumentation and found this buffer's logging would silently produce nothing useful for their setup, which uses Home Assistant. Better to catch an instrumentation gap before a hardware session than have them come back with a suspiciously-missing number. | Not yet verified on hardware -- same caveat as the rest of this issue's work. `air_traffic_manager`'s and `share_price_manager`'s peak logging were re-checked and don't have the same gap (their `PERIODIC_LOG` calls are unconditional already). |
| 2026-11-20 | Removed the ADS-B air-traffic feature (manager, parser, page, settings, alert, config fields; config version 6). | Static RAM was ~97.6% used (#104) and the feature was not needed; it held ~22 KB of SRAM (16 KB response buffer, aircraft status and its console copy). | None; #166. |
| 2026-11-21 | Core-0 stack: moved the big stack locals to static storage or removed them, extended the stack into the unused SCRATCH_X bank (8 KB in all) and armed the M33 stack limit with a fault-and-reboot handler and a `StackLow` alert (`stack_guard`). | `STACK FREE` read 0 B on every boot. `-fstack-usage` showed single frames of 6 KB (`config_manager::init`), 4 KB (`get_form_value` copying the POST body) and about 2 KB each (`HomeAssistantStatus`, `EnvironmentSensorStatus` and `RuntimeConfig` copies), and the lwIP callbacks run on the same stack. A web save alone needed about 7 KB. | The statics cost about 7 KB of .bss (479,772 to 486,768 B); main SRAM headroom is still about 25 KB, and #162 (PSRAM) is the longer-term fix. Using SCRATCH_X rules out starting core 1 without revisiting this (#56); `stack_guard::init()` panics if anything is linked there. #164. |
| 2026-11-21 | Page table (#120): one `page_table.cpp` entry per page drives title, parent, label font, softkey builder, renderer, cursor, redraw and share fetch; slot routes replace the per-slot and per-page routes (109 routes down to 37). | Adding a page meant editing about eight switches across three files, with only compiler warnings to catch a miss. | Function-pointer table with a `static_assert` on entry order; the Alert list's dynamic parent stays a special case in `parent_page()`. |
| 2026-11-21 | Location (#87): `geo_coordinates` reads a position typed in any common form (signed decimal, hemisphere letters, degrees-minutes-seconds) and is the one parser for the web form and the Open-Meteo fetch. Stored as `lat,lon` decimal; shown as `N50°13.80' W002°23.40'` (the panel uses a space for °). The web page's Location card finds a place with Open-Meteo's geocoding API, called from the browser. | Typed coordinates were ambiguous and unchecked; the web UI is the main place to configure a CCU. | Lookup runs in the browser, so the CCU needs no TLS geocoding client or JSON parsing for it. |
| 2026-11-21 | HA side kept in the repo (#160): `docs/home-assistant-setup.md` walks a fresh HA to every CCU feature; `ha/custom_components/merlinccu` serves `/api/merlinccu/shares` from Yahoo's chart API with a per-period cache, its own feed token and compact JSON. | Rebuilding HA lost the token, broker and share feed, and nothing in the repo said how to recreate them. | A custom integration rather than a webhook automation or separate proxy: HA can serve the exact path, and the reshaping is plain Python with tests. Yahoo needs no key; Twelve Data's free tier lacks LSE. |
| 2026-11-22 | HA and weather run independently (#165): `ha_request_plan` splits the shared HTTP client's requests into an HA chain (probe, tracked entity, HA weather, self entity) and an Open-Meteo chain, each with its own schedule. `HomeAssistantStatus` gains `weather_state`, `weather_http_status` and `weather_host`; `state`/`last_http_status`/`host` are now HA only. | With Open-Meteo weather the CCU never contacted HA, so presence and the tracked entity silently stopped. | One client and the 16 KB response buffer stay shared, one request at a time, so RAM is unchanged; the sequencing is pure logic with host tests. |
| 2026-11-22 | Multi-unit identity (#149): a factory-fresh unit names itself from the board's unique id (`merlin-3a4b5c`, label `Merlin CCU 3A4B5C`, self entity `sensor.merlin_3a4b5c_status`); the display label is the HA device name and the Status overview's first row. Device name stays the unit id and network name. | Several CCUs share one LAN, HA and broker; fresh units all answered to `MerlinCCU` and posted to `sensor.merlinccu_status`. | MQTT topics, client id and discovery unique ids stay keyed on the Wi-Fi MAC rather than the unit id: already unique, and renaming a unit keeps its HA entities and history. No new config fields, so no config version bump; saved configs are untouched. |
| 2026-11-22 | 8x12 softkey labels everywhere but the Pinter page (#115). The caption-and-value builder shortens an over-long value with `..`; entity ids drop their domain; panel coordinates show 0.1'; time-zone values are short names; the brew catalogue's item keys get three lines. | 8x12 is closer to the original CCU display; 19 pages had used 5x7 only because their labels were written for it. | Shortening in the builder keeps LBL-6 (the renderer never cuts text) without per-page rewording. A real-world-values test and a line-pitch test guard the audit. |
| 2026-11-22 | OTA flash layout (#154, `docs/ota.md`): RP2350 boot-ROM A/B partitions, two 1.5 MB firmware slots from 8 KB, settings and Pinter stores left at the top of flash in unpartitioned space (`tools/ota_partition_table.json`). | Wall-mounted units in cases can't be updated over USB, and a failed update must leave a bootable unit. | Boot-ROM A/B with try-before-you-buy rather than a separate bootloader (picowota): nothing extra to maintain, and rollback is built in. Sized to fit a 4 MB Pico 2 W; the 16 MB Pimoroni keeps the spare space for data. |
| 2026-11-22 | OTA upload and rollback (#154): `POST /api/ota` streams the `.bin` into the spare slot a sector per loop pass (held pbufs give TCP back-pressure); images are TBYB with an embedded hash; `ota_manager` confirms after 15 s with Wi-Fi up, else reboots back by 90 s; settings and Pinter stores read through the untranslated XIP alias. | Wall units need updates without USB, and a bad image must not brick one. | Shared build-time token until #158. No image versions: after confirming, the old image's first sector is erased so the boot ROM's later choice is unambiguous; rolling back after that means re-uploading. Update record in POWMAN scratch, because the boot ROM's flash-update reboot clears watchdog scratch. |
| 2026-11-22 | Firmware version and rollout (#154): each build stamps its git commit (`tools/firmware_version.cmake`, run every build) shown on Status > Overview, the Firmware page, `/api/firmware` and MQTT (`Firmware`, `Firmware update` sensors, device `sw_version`); `tools/ota_update.py` updates units one at a time and stops at the first failure. | Three wall units need to show which build they run and be updated together without one bad build reaching all. | Commit hash rather than a semantic version: no release process to keep in step. MQTT sensors rather than HA's `update` entity, which needs a "latest version" feed we don't have. |
| 2026-11-22 | Web access control (#158, docs/web-access.md): optional web PIN stored as salted SHA-256 (config version 7); with a PIN every page but `/login`, `/ping` and `/api/firmware` needs a 12 h `HttpOnly`/`SameSite=Strict` session cookie; 5 wrong PINs lock logins for 60 s; the PIN is cleared only from the front panel; each settings save is recorded (time, panel/web and address) on Status > Overview and over MQTT. | The units hold HA and MQTT credentials, and anyone on the LAN could change settings or replace them. | No TLS (no certificate story on a LAN appliance), so the PIN guards against casual change, not a network sniffer; documented, along with never port-forwarding. Pure logic (`web_auth`) is host-tested; hashing and randomness stay in the firmware. |
| 2026-11-23 | HA controls the CCU over MQTT (#150): the unit subscribes to `<base>/<mac>/+/set`; `mqtt_commands` checks each command (host-tested), the lwIP callback only copies it, and the main loop applies it through `console_controller`. Entities: lamp, brightness, display and page `select`s, a `notify` Message that becomes the HA MESSAGE alert, and a Message state sensor. | HA automations need to drive the panel: lamps, wake, page, messages. | `select` rather than `light` for lamps and brightness: the CCU has fixed modes and levels, and a select states them exactly. One pending command at a time; extras are dropped and logged, since HA commands are one-off user actions. |
| 2026-11-23 | HA weather over MQTT (#153): HA's MerlinCCU integration publishes one weather entity, with sun times, as retained `<base>/house/weather/{now,hourly,daily}`; every CCU subscribes and `house_weather` (host-tested) feeds the existing HA weather parsers. The HA REST weather, forecast and sun requests, the weather and sun entity settings and `weather_display_config.h` are gone; HA as the weather source now means MQTT, and the weather state follows the MQTT link. Open-Meteo stays as a per-unit fallback. | Three units meant three copies of every fetch and large REST responses on each Pico; HA can fetch once and send small, display-ready payloads. | Payloads keep HA's own weather field names, so the proven parsers read them unchanged. Each topic has its own receive buffer (512 + 3584 + 1536 bytes, PSRAM where fitted) so the three retained messages that arrive on subscribe are all kept. Each payload's `ts` sets the data age, so retained data shows its true age and goes stale when HA stops publishing. `weather_entity_id`/`sun_entity_id` stay in `RuntimeConfig` unused, to keep the settings layout. Shares stay on the on-demand HA feed: publishing every period for every share would cost CCU RAM for little gain. |
| 2026-11-23 | HA keys (#151): `ha_key_mask` (config version 8) names keys that skip local handling; `console_controller` queues their presses (8 deep) and `mqtt_manager` publishes each as a non-retained `press` on `<base>/<mac>/key/<slug>`, with a retained `device_automation` trigger per key. | Physical keys should start house actions chosen in HA, not hard-coded per floor. | Device triggers rather than `event` entities: they appear in the automation editor's Device picker by name. Edited as legends on the config page. Presses while MQTT is down are dropped, not replayed. |
| 2026-11-23 | Reconnect with back-off (#155): `RetryBackoff` (`include/core/retry_backoff.h`, host-tested) doubles each retry delay to a cap and takes up to a quarter off at random; a success resets it. Wi-Fi 10 s to 2 min between credential passes, MQTT 5 s to 5 min, HA REST 10 s to 5 min, Open-Meteo 5 to 30 min, shares 1 to 30 min. A failed or dropped MQTT session is now torn down and restarted (full republish); before, only a Wi-Fi drop restarted it. | An HA or broker restart left MQTT offline until a reboot or Wi-Fi drop. Fixed retry intervals hammer a server that is down for hours, and jitter keeps several CCUs from retrying in step after a shared outage. | Reboot reason, memory diagnostics and the soak test (#155). |
| 2026-11-23 | Reset reason and uptime (#155): `reset_reason::classify()` (host-tested) picks the most specific cause from the stack-guard fault record, the OTA update record, the watchdog flags and POWMAN's chip-reset flags, in that order. Status > Overview shows `UPTIME` and `LAST RESET`; MQTT adds Last reset, Uptime, Stack free and Heap arena diagnostics. Uptime is whole minutes from the 64-bit timer. | The CCUs run unattended for months; a restart during an outage, and slow memory growth, must be visible without the serial log. A fault and an update both restart through the watchdog, and a core-only watchdog reset leaves the POWMAN flags set, hence the order. A `RESTARTED` alert (`UnexpectedRestart`) holds for the boot after a watchdog, fault or brown-out reset. | None. |
| 2026-11-24 | The panel as a PNG (#159): `png_encoder` (host-tested, checked against zlib) writes the 1 bpp framebuffer as a two-colour PNG, compressed with deflate's fixed codes and two matches (a run of the last byte, the same bytes one row up), or stored when that does not shrink it. `mqtt_manager` publishes it, retained, to an HA `image` entity (`Screen`) when the frame's CRC changes, at most every 5 s; `GET /api/framebuffer.png` serves it too, low priority. | Golden pages are 0.5 to 1.6 KB, against 10 KB raw. MQTT means HA dashboards never poll the single-session web server, so keys stay responsive, and the broker's login covers it when a web PIN is set. Real zlib would need about 256 KB of window and tables. | The MQTT ring is now 4 KB of the lwIP heap and the publish buffer 3.5 KB; a larger page is skipped and logged. |
| 2026-11-24 | Controls page (#152): HA's integration (`controls.py`, `controls_publisher.py`, Python-tested) publishes each unit's list, retained, to `<base>/<mac>/controls/list` with a list id, and republishes on every state change of its entities; the CCU sends `<list id>:<index>` on `controls/press` and HA answers on `controls/result`. `home_controls` (host-tested) holds the list in `ConsoleState`, one press at a time, with a 5 s reply timeout. Keys are toggles (`[On]`/`[Off]`) or actions; a key waiting or offline is a status key. | The list lives in HA so each floor's list changes without a reflash. Retained list plus push on change keeps the panel current within a second without polling, and the list id stops a press landing on the wrong entity after an edit. | A failed press shows on the page for 10 s and raises `CONTROL FAILED` until a press works. The list buffer is 2 KB in PSRAM (SRAM on a Pico 2 W). |
| 2026-11-24 | Fonts page (#123): Settings > Fonts lists every `TextStyle` with its font; each opens the four faces as options, and ALL DEFAULTS resets them. Choices are saved as `RuntimeConfig::font_choices` (config version 9; 0 = default, else face + 1, so a zeroed or migrated config means all defaults) and applied by `apply_runtime_config()`; the web page's Fonts card edits the same field. | Font sizes have to be judged by eye on the panel; this makes each try a key press rather than a rebuild and flash. | Styles rather than the nine categories in ui_requirements section 6, since styles are what the renderer reads. Labels already shorten a long value, so no choice drops a key; a page may still look cramped at 8x14, which is what the page is for finding out. |
| 2026-11-24 | Web config field limits (#185): `config_fields` (host-tested) holds one entry per text setting: form name, label, length limit, whether it is required and its characters. The form's `maxlength`, any limit in its hints and the save check all read it. Each limit is the smallest of its `RuntimeConfig` array and every downstream buffer: device name 15 (NetBIOS), MQTT base topic 40 (the HA integration's limit), hosts 63 (the HA, MQTT and feed host buffers, grown from 47 to match). `static_assert`s in `config_fields.h`, `wifi_manager.cpp` and `mqtt_manager.cpp` fail the build if a side changes. | A 21-character device name boot-looped a unit (#184): the form allowed 31 but NetBIOS asserts past 15. Hand-written limits per field had no link to the buffers behind them. | The form handler itself still needs lwIP, so the host test checks every field through `config_fields::validate`, one character over and at the limit. Values saved by older firmware are still cut by `snprintf` in the consumers, never asserted on. The panel edits no text settings. |
| 2026-11-24 | Readable share graphs (#178): history points are `float` (fractions kept), the feed sends a `base` price (previous close for Today, first close otherwise), and the graph plots percent change from it: bars rise or fall from a dotted base line, the axis reads `+x.xx%`, the scale always includes the base and spans at least 1%, the timeline starts at `OPEN`/`5 DAYS AGO`/`1 MONTH AGO`/`1 YEAR AGO`/`FIRST TRADE`, and GBX prices read in pounds. The parser downsamples in two passes over the text, so it needs no buffer for the whole array. | Whole-unit points flattened shares under 100, and a min-to-max scale made a 1% wobble look like a crash. | The extra RAM overflowed the Pico 2 W, which had about 60 bytes spare; packing the Life screen saver to one bit per cell then freed 35 KB there (see the next row). |
| 2026-11-24 | Pico 2 W SRAM headroom: the Life screen saver's two grids hold one bit per cell (2.5 KB each) instead of one byte (20 KB each). | The Pico 2 W has no PSRAM, so every `MERLIN_PSRAM_BSS` buffer is SRAM there; #159, #152 and #178 had used the last of it, and #178 briefly forced a smaller MQTT publish buffer. This frees 35 KB with no change in behaviour. | Shift-and-mask per cell costs a little simulation time; Life still steps far inside its frame. Other candidates if SRAM runs short again: one shared 4 KB flash-write sector for the config and Pinter stores. |
| 2026-11-24 | Readable share graphs (#178): history points are `float` (fractions kept), the feed sends a `base` price (previous close for Today, first close otherwise), and the graph plots percent change from it: bars rise or fall from a dotted base line, the axis reads `+x.xx%`, the scale always includes the base and spans at least 1%, the timeline starts at `OPEN`/`5 DAYS AGO`/`1 MONTH AGO`/`1 YEAR AGO`/`FIRST TRADE`, and GBX prices read in pounds. The parser downsamples in two passes over the text, so it needs no buffer for the whole array. | Whole-unit points flattened shares under 100, and a min-to-max scale made a 1% wobble look like a crash. | The Pico 2 W build had about 60 bytes of SRAM to spare; the extra 340 bytes per share list overflowed it. Its MQTT publish buffer (no PSRAM there) drops from 3.5 KB to 1.5 KB (`kBoardHasPsram` in `psram.h`), so it skips the screen picture for the busiest pages. SRAM on the Pico 2 W needs a look of its own. |
| 2026-11-25 | HA certificate pinning (#17): an `https://` HA endpoint is trusted only when its server certificate's SHA-256 matches `RuntimeConfig::home_assistant_cert_sha256` (config version 10). An mbedtls verify callback (`check_pinned_certificate`) fails the handshake on a mismatch or no pin, logging the fingerprint seen, and the connected callback refuses any TLS session the callback did not match, before the token is sent. `cert_pin` (host-tested) reads and prints fingerprints for the web config field. | `https://` was encrypted but accepted any certificate. Pinning suits HA's usual self-signed certificate, needs no CA store and works without a set clock. | A renewed HA certificate needs its new fingerprint saved. Chain certificates are not checked: the pin alone decides. Config loading now builds settings in place (`build_in_place`), as the larger `RuntimeConfig` pushed `read_candidate` past the 1.6 KB stack-usage warning. |
| 2026-11-25 | Exceptional UK weather (#202): one threshold table (`weather_extremes.h`) marks each forecast row's hazards at parse time, the Weather page inverts only the exceptional cell (new rule BODY-7), and WX TEMP/WX WIND use the same figures (heat now 28 C, wind 39 mph or 50 mph gusts). HA publishes Met Office and Environment Agency warnings retained on `<base>/house/weather/warnings`, raised as `OfficialWeatherWarning` with Yellow/Amber/Red as Message/Warning/Alert. | Hazards are judged once, where the numbers and units are known, so the renderer and alerts never re-parse text and cannot disagree. Warnings ride the existing weather subscription and HA fetch, so the CCU needs no internet, CA store or new topic plumbing, and they work with either weather source. Warnings live outside `HomeAssistantStatus` because pages copy that onto the stack. | Wales/Scotland flood warnings (NRW, SEPA); confirm the Met Office RSS item format against a live warning. |
| 2026-11-25 | Patched lwIP MQTT client: the firmware builds `third_party/lwip/mqtt.c` (SDK 2.2.0's copy with two fixes in `mqtt_parse_incoming()`) instead of `pico_lwip_mqtt`. | Found when #202's larger retained payloads arrived. A topic split between TCP segments made lwIP drop the connection on every reconnect, and a later part of a message spread over several pbufs could stop the parser advancing, which hung the whole CCU in lwIP's interrupt. | Drop the copy when upstream lwIP fixes both (third_party/lwip/README.md). |
| 2026-11-25 | Alert history (#203): `alert_history` keeps the newest 16 ended alerts with their full text as one flash image (PSRAM on the Pimoroni), folding repeats within the hour; `alert_history_store` saves it as two alternating two-sector copies below the Pinter store, rate-limited. History is its own page off the Alert list's L5, with CLEAR ALL at its own L5; the Alert list drops its ninth (L5) slot. | Past alerts matter most after a restart, so they persist. Keeping the whole image in RAM keeps one code path and lets a save stream straight from it; a flash-only detail store would save about 5 KB on a Pico 2 W at the cost of a second format. Compression was measured at about 4% on these short texts, so none. | Detail kept in flash only on boards without PSRAM, if a Pico 2 W runs short of SRAM. |
| 2026-11-27 | Units that see each other (#210): each CCU publishes, retained, a `key=value` summary (name, version, board, count and most serious of its own alerts) beside its availability topic, and subscribes to `<base>/+/+`. `unit_fleet` (host-tested) keeps up to four other units, raises UNIT OFFLINE after 30 minutes and MIXED FIRMWARE after 10, and shares an acceptance of UNIT OFFLINE through a retained `offline_ack` topic that the returning unit empties. Status > Units shows them. | Peer to peer over the broker the units already use, so it needs no setup and works without HA; the retained acceptance makes "accept once, clear everywhere, until it is back" hold across restarts. | HA as the hub (an automation per unit) puts the alert rules outside the firmware and stops working with HA down; polling each other's web API needs a list of addresses and costs a connection each. |
| 2026-11-29 | One display raster (#213): DMA scans a single raster; its sync and blanking bits are built once (`raster::build_timing()`), and `present()` rewrites only the VID bits in place (`raster::write_video()`), each word composed in a register and stored once. The second raster, the frame-boundary swap and the `PRESENT SKIP` count went. | Frees 100,608 bytes (431,400 to 330,772 on the Pico 2 W). A 32-bit store is atomic against DMA reads, and only VID bits differ between old and new words, so the panel's timing never sees a half-written word. A frame can show the new screen above and the old one below for at most one 3.4 ms scan. | Confirm on the panel with `docs/display-test-checklist.md`. A core-1 line ring (#56) could free the remaining raster if temporal dithering needs one. |
| 2026-12-03 | Shared Pinter list (#235): every panel publishes its whole Pinter list, retained, on `<base>/house/pinters` when it changes it, and adopts a newer one it hears (`pinter_sync.h`). A revision, then the change's UTC time, then the unit name decide which version wins. The Pinter flash image goes to version 2 to keep the stamp; a version 1 image loads at revision 1 if a Pinter is in use, else 0, and a panel at revision 0 never publishes. | The Pinters are the household's, but each panel kept its own list, so a brew started on one panel was Idle on the others. Panels already share retained topics (#210), so no HA code is needed, and each keeps its flash copy to work without MQTT. | Two panels changed while apart: the later change wins whole; the other's is lost. Firmware from before #235 cannot read a version 2 image, so a rollback starts with an older list. |
| YYYY-MM-DD |  |  |  |

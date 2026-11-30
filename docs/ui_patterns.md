# UI Patterns

## Why This Exists

Capture reusable UI patterns found in the current firmware so new pages extend
the existing interface instead of creating new one-off presentation styles.

The rules these patterns implement are numbered in `docs/ui_requirements.md`.
Where a pattern and a rule disagree, the rule wins and this document should be
corrected.

## What Belongs Here

- Named UI patterns with intent, usage rules, and source references.
- Softkey label formats and route conventions.
- Row, table, graph, footer, and empty-state patterns.
- Anti-patterns that have caused inconsistent presentation.

## Pattern Template

### Pattern Name

- Intent:
- Use When:
- Avoid When:
- Source:
- Rules:
- Example:

## Current Patterns

### Standard Page Chrome

- Intent: give every normal page the same title/status frame.
- Use When: drawing any menu page under `screens::draw_menu_screen()`.
- Source: `src/display/screen_banners.cpp`, `src/display/screens.cpp`.
- Rules: call `screen_banners::draw_standard_banners()`, then draw softkeys,
  then draw page-specific content.

### Softkey Selection Label

- Intent: show action and selected value around the bezel.
- Use When: a softkey changes or selects a state.
- Source: `build_selection_softkey_label()` in
  `src/core/console_controller.cpp`; drawn by `draw_softkey_label()` in
  `src/display/screens.cpp`.
- Rules: uppercase caption on the first line, bracketed mixed-case value on the
  second line. Brackets mean "current value" and nothing else (LBL-1 to
  LBL-10).

### Sparse Settings Body

- Intent: avoid duplicating settings values in the centre of the page.
- Use When: the softkeys already show all relevant editable state.
- Source: the "key pages with no body" case list in `draw_menu_screen()`
  (`src/display/screens.cpp`); pages that draw only an edit control or page
  arrows have their own function in `src/display/settings_screens.cpp`.
- Rules: leave the centre clear except for active edit controls or page arrows.

### Compact Detail Rows

- Intent: show many status fields in a scan-friendly layout.
- Use When: status and dense diagnostics pages.
- Source: `draw_compact_detail_rows()` in `src/display/screens.cpp`
  (declared in `include/display/screens_shared.h`), used by
  `draw_status_page()` in `src/display/status_screens.cpp`.
- Rules: uppercase labels, concise mixed-case values, stable row pitch, no
  right-edge clipping. Long values follow the Long Detail Values policy below.

### Info Page Rows

- Intent: show a smaller set of diagnostic fields with stronger separation.
- Use When: focused diagnostics such as keypad debug.
- Source: `draw_info_page_rows()` in `src/display/screens.cpp` (declared in
  `include/display/screens_shared.h`); keypad debug is
  `draw_keypad_debug_page()` in `src/display/settings_screens.cpp`.
- Rules: use shared row rendering rather than bespoke boxes. Long values
  follow the Long Detail Values policy below.

### Long Detail Values

- Intent: never lose a value off the screen edge (SCR-6), and never cut one
  that there is room to show.
- Use When: any detail row whose value can be wider than its column, such as
  calendar text, host names, SSIDs, and share names.
- Source: `draw_detail_value()` in `src/display/screens.cpp`, used by both
  `draw_compact_detail_rows()` and `draw_info_page_rows()`.
- Rules: a value runs from its column to 12 pixels short of the right edge,
  the same margin as the Text block. A wider value wraps under itself (on
  spaces, hard-breaking a long word such as a host name) and later rows move
  down. A block may grow by wrapping only down to the top of the row 5
  softkey cell; once that room is used up, a value is cut at the last
  character that fits and ends with `...`. Earlier rows take the room first.
  A block whose unwrapped rows already reach row 5 gets no extra lines. The
  stored value is never shortened.

### Paged Arrows

- Intent: show that cursor left or right will change the page: another
  list page, or more scrolled text.
- Use When: always drawn for the page by `draw_menu_screen()`; a page does
  not draw its own.
- Source: `draw_cursor_arrows()` in `src/display/screens.cpp`, which asks
  `cursor_navigation::can_move()` (`include/core/cursor_navigation.h`).
- Rules: a page that uses the cursor keys adds its range to
  `cursor_navigation::cursor_range()`. The key handling, these arrows and
  the header's `TITLE n/m` all read that one range, so an arrow shows
  exactly when its key would act (NAV-7 to NAV-9). Calendar is the one
  page that draws its own arrows, either side of the day they step, and
  takes their visibility from the same range.

### Alert List And Detail

- Intent: separate triage from detailed operator text.
- Use When: presenting active CCU alerts.
- Source: `draw_alert_list_page()` and `draw_alert_detail_page()` in
  `src/display/alert_screens.cpp`; alert softkeys in
  `src/core/console_controller.cpp`.
- Rules: list entries show summary and time; detail pages provide accept,
  ignore, and scroll behaviour. L5 on the list opens History (#203): past
  alerts newest first, keyed `SUMMARY` over `[06:12-07:40]` (`[06:12 x3]`
  when it recurred within the hour, the date instead of the end when it is
  not today), L5 `CLEAR ALL` with a confirm step, and a read-only detail page
  (`draw_alert_history_page()`, `draw_alert_history_detail_page()`).

### Text Block

- Intent: show free text that may be longer than one line or one screen.
- Use When: alert detail, and any future page body that is prose rather
  than label/value rows.
- Source: `screens::wrap_text()` in `src/display/screens.cpp` (declared in
  `include/display/screens_shared.h`); used by `draw_alert_detail_page()` in
  `src/display/alert_screens.cpp`.
- Rules: wrap to the body width on spaces, keep `\n` as a forced break, and
  hard-break a word wider than the line. Scroll with the cursor keys and
  show only the arrows for directions that move (NAV-7, NAV-8). Compute the
  scroll range from the wrapped line count in one function shared by the
  renderer and the key handling (`alert_screens::detail_max_scroll()`).

### Empty State

- Intent: make absence of data explicit without adding synthetic rows.
- Use When: no alerts, shares, events, or selected records exist.
- Source: `screens::draw_empty_state()` in `src/display/screens.cpp`
  (declared in `include/display/screens_shared.h`). Every page with an empty,
  waiting or failed body uses it: Weather, Local Conditions and its graph,
  Alerts, Shares and Share detail, Calendar detail, and the
  Pinter reset confirmation.
- Rules: one uppercase headline at `ui_layout::kEmptyStateHeadlineY` and an
  optional mixed-case hint at `ui_layout::kEmptyStateHintY`, both centred.
  The headline and the first hint line sit between the row 2 and row 3
  softkey cells, so they never meet a label. The hint wraps to the content
  width over at most three lines. Use more than one line only on a page whose
  row 3 keys are blank, as on the Pinter reset confirmation (SCR-5). The hint
  says what the operator can do; a not-configured hint names where to
  configure (STATE-2, STATE-5).

### History Graph

- Intent: give every history graph the same position, border, scaling and
  labels (BODY-4).
- Use When: drawing a value-over-time plot.
- Source: `screens::draw_history_graph_frame()` and
  `history_graph_caption_y()`, with `GraphPlotArea`, `graph_plot_x()` and
  `graph_plot_y()` for the points, in `include/display/screens_shared.h`.
  Used by the Share detail graph, the Local Conditions graph and the Tap
  Test page.
- Rules: the plot starts at the content-top line and spans
  `ui_layout::kGraphLeftX` to the same margin on the right. The maximum,
  middle and minimum axis values are right-aligned to its left, with a tick
  at the middle. The start and end of the period sit beneath it, for example
  `24H AGO` and `NOW`, or the share period and `NOW`. Only the plot height
  varies: a page with rows beneath its graph uses a shorter plot, and a
  tuning page (PAGE-6) sizes it to end, caption included, above the row 3
  labels. An optional caption line goes at `history_graph_caption_y()`. Map
  points through the shared helpers rather than page-local arithmetic. Tap
  Test draws bars rather than a line, with a dashed line at the threshold.

### Table

- Intent: line up repeated records in columns the same way on every page
  (BODY-3).
- Use When: showing several records with the same fields, such as forecast
  rows.
- Source: `ui_layout::table_frame()` in `include/display/ui_layout.h`, which
  gives the header line, divider, first row, row pitch and margins. Used by
  the Weather forecast tables.
- Rules: a page defines only its columns (x and header text). Headers use the
  `TableHeader` style and may be mixed case (TXT-5). Cells use `TableCell`.
  The divider runs margin to margin under the headers.

### Exceptional Value Highlight

- Intent: make an exceptional value stand out without an alert (#202).
- Use When: one cell's value crosses a threshold defined beside the alert that
  shares it (BODY-7), such as a gale in a forecast row.
- Source: `draw_cell_highlight()` and `draw_cell_text()` in
  `src/display/weather_screens.cpp`; hazards per row from
  `weather_extremes::classify()`.
- Rules: only the exceptional cell is inverse, never the row; a one-pixel pad
  on every side; the box is as tall as a weather icon so a row's highlights
  line up; an icon inside it is drawn dark. A warning leading a footer uses
  the same pad.

### Weather Icon

- Intent: let a forecast row be read at a glance (#10).
- Use When: a cell names a weather condition.
- Source: `weather_icons::classify()` and `weather_icons::draw()` in
  `include/display/weather_icons.h`: one 9x9 bitmap per kind of weather, and a
  short name of at most 12 characters for each condition word either source
  sends. `weather_icons_sheet.pbm` shows every icon at 1x and 4x.
- Rules: the icon sits one pixel above the 7-pixel cell text, then a
  2-pixel gap, then the short name. An unrecognised condition gets no icon
  and shows the provider's words. Keep the set small: a new icon must stay
  legible at one pixel per dot.

## Anti-Patterns

- Duplicating the same value in the centre body and on a softkey.
- Creating page-local row geometry where a shared row helper fits.
- Mixing uppercase labels and mixed-case values inconsistently.
- Allowing long values to clip at the right edge.
- Adding new navigation behaviour without updating parent-page/back-step rules.

## Candidates For New Shared Helpers

- Standard graph footer/min/max labelling.
- Shared table column definitions for weather/share-like data.


# Display Test Checklist

This branch uses a repeatable display test flow so UI changes can be checked
quickly without relying only on photographs of the physical panel.

## Test Setup

1. Flash firmware from the VS Code Pico extension.
2. Open `http://merlinccu3/preview`.
3. Keep serial logs open for network/weather status diagnostics.

## Global UI Consistency Rules

- Labels, headings, and softkey captions: uppercase.
- Data values: mixed case.
- No clipped text at the right edge.
- No overlap between rows, footer text, and softkeys.

## Physical Panel Scanout

Checked on the real EL panel, not the web preview. The panel is scanned from
one raster that `present()` rewrites in place (#213).

- Page changes, the screen savers and the temporal-dither test page show no
  tearing, split frames or stray lines.
- The panel's sync stays stable: no rolling, jitter or blank flashes while
  pages change rapidly.
- `RASTER BUILD` on the Resources page stays below one scan (about 3,400 us).
- The `DISPLAY LAG` alert stays quiet.

## Page Checks

## Home Assistant Status Page

- `HA REST`, `HA REST ST`, `HA REST HOST`, `WX FETCH`, `WX HOST`, `HA MQTT`
  labels are uppercase.
- Values use mixed case consistently (for example `Disabled`, `Error`, `Up`).
- Hostnames and IP values are fully visible.

## Status Overview Page

- `UPTIME` reads `12m`, then `5h 03m`, then `3d 05h`, and moves on each
  minute while the page is open.
- `LAST RESET` names why the unit started: `Power on` after a power cycle,
  `Reset pin` after the reset button, `Update` after an OTA upload
  or a USB (picotool / VS Code Run) load,
  `Restart` after a requested restart, `Watchdog` after a hang.

## Status Resources Page

- `PROGRAM FLASH` and `STATIC RAM` bars are visible and readable.
- Flash usage shows firmware image use against flash available after reserved
  sectors (`RESERVED` row) -- settings plus Pinter tracking state.
- RAM usage still shows fixed static display/model allocation.
- `LOOP LOAD` shows foreground main-loop active time versus intentional sleep
  over a recent sample; it is not whole-chip CPU usage.
- Unknown live heap telemetry remains an explicit placeholder, `HEAP LIVE -`.

## Weather Page

- `PERIOD` softkey cycles `Hourly` -> `Next 24 Hours` -> `Daily` and wraps
  back to `Hourly`.
- Forecast table columns align (`Time`, `Temp`, `Wind mph`, `Conditions`).
- Each recognised condition has its 9x9 icon before a short name (`Part cloudy`,
  `Rain`, `Thunder`); icons are crisp on the panel and match `/preview`,
  and no name runs past the right margin.
- `Next 24 Hours` period represents the next 24 hours using the same single-line
  table columns, including `Conditions`.
- `Daily` period shows the provider's daily rows, up to 10 (about 8 from Met
  Office), labelled `Today`, `Tomorrow`, then weekday and day of the month
  (`Mon 30`, `Tue 1`), in the same table frame and row pitch as the hourly
  tables. With the clock set, a day that has already ended is left out and
  `Today` is today's date.
- Times are local-time oriented and progress sensibly from the current period.
- Sunrise and sunset are both present when provider data is available.
- Source footer is one line under `PERIOD`, never touching it: a long
  provider credit ends in `..` and `met.no` shows as `MET Norway` (#186).
- Source footer is visible and readable, and reads `LIVE` through a refresh
  rather than flicking to `STALE` while the fetch is in progress.
- With each source not set up (MQTT off; no or bad coordinates), the
  page shows `WEATHER NOT SET UP` with a hint naming the web config page.
- Before the first fetch the page shows `WAITING FOR WEATHER`; after a failed
  fetch it shows `WEATHER UNAVAILABLE` with the same wording for both sources.
- Exceptional weather (#202, thresholds in `docs/alerts.md`): only the cell
  that crosses a threshold is inverse (Temp for cold or heat, Wind for gales or
  gusts, Conditions for heavy rain, heavy snow or dense fog), with its icon
  dark on the highlight. A row with a gale and heavy rain shows two inverse
  cells. Highlights do not touch the next column or row, and the text inside
  is fully readable on the panel.
- On `Next 24 Hours`, an exceptional hour between two sampled rows takes the
  later row's place rather than being skipped.
- With an official warning in force, the footer starts with it inverse (e.g.
  `AMBER WIND`), the source and freshness after it on the same line, and the
  ALRT page lists it at the matching severity. With none, the footer is as
  before.

## Local Conditions

- With no sensor board fitted, the page shows `NO SENSOR BOARD` with a hint
  pointing to Status > Sensors, all four reading keys are blank, and the
  `ENV SENSOR` alert is raised.
- Before the first reading, the page shows `WAITING FOR SENSOR`.
- `AIR QUALITY` reads `Learning` for about the first hour after a start, then
  `Fresh`, `Normal`, `Stale` or `Poor` from the VOC Index (`ENV VOC` on
  Status > Sensors: up to 79, 150, 250, above). Its graph runs 0-500.
- With the board, `TEMP`, `HUMIDITY`, `AIR PRESSURE` and `AIR QUALITY` show the
  same values as the graph's current value, and the footer reads
  `Sensor board - LIVE`; unplugging the board turns it to `STALE` after about
  40 seconds.
- With no calibration saved, the values match Status > Sensors. With an
  offset and height set (`docs/environment-sensor-calibration.md`), `TEMP` is
  `ENV TEMP` plus `ENV OFFSET`, `HUMIDITY` rises for a negative offset, and
  `AIR PRESSURE` is above `ENV PRESS` by about 12 hPa per 100 m of
  `ENV HEIGHT`. A new offset shows within a few seconds, without a restart.
- A graph with fewer than two history points shows `NO HISTORY YET` and the
  current reading. The graph page has only `HOME`; BACK STEP returns to Local
  Conditions.

## Tap to Wake

- With the screen saver running, a firm tap on the unit wakes it to the page
  it left, without acting on that page. `ENV TAP` on Status > Sensors shows
  the tap's age.
- A tap on an awake screen changes nothing on the panel.
- With **Tap to wake threshold** set to 0 on `/config`, a tap does not wake
  the screen saver and `ENV TAP` reads `Off`.
- Status > Sensors > TAP TEST: at rest the bars sit near the bottom; a tap
  draws a spike within a moment and, if it clears the dashed line, `Taps`
  counts it. THRESHOLD - and + move the line and both labels' value by
  0.02 g, and each is blank at its end of the range (0.02 g, 1.00 g). SAVE
  appears while the value differs from `SAVED`; pressing it updates `SAVED`
  and `ENV TAP`. Nothing in the graph or caption touches the row 3 labels.
- With no sensor board, Tap Test shows `NO MOTION SENSOR` and only `HOME`.
- See `docs/tap-to-wake.md`.

## Pinter Page

Recipe selection is on-the-fly: there is no pre-planned brew queue or pack
inventory. Starting an idle vessel goes straight to picking a recipe from the
full 35-item catalogue, right when you actually have a pack in hand.

- Home `L4` summarises the Pinters in words, naming the stage most worth
  acting on: `[n ready]`, else `[n conditioning]`, else `[n cold crash]`, else
  `[n brewing]`, else `[All idle]`. It opens the Pinter scheduler page.
- `L1` to `L4` select `P1`, `P3 A`, `P3 B`, and `P3 C`; the selected Pinter is
  inverted on the softkey.
- Each vessel slot key shows a third line once it's Brewing, Cold Crashing, or
  Conditioning: a countdown plus the target date for that stage, for example
  `3D - RDY 12 JUL`. This is advisory only -- stages only actually advance when
  `R1` is pressed, so an overdue stage just shows `0D` rather than going
  negative. The line is absent for `Idle`/`Ready`/`Consumed` vessels, or if the
  clock isn't synced yet.
- A vessel cold crashing shows how the forecast suits the outhouse in place of
  its ready date, for example `[Crash 1d, Frost]`: `Good` (days averaging
  0-4 C), `Fair` (up to 8 C), `Warm` (above), or `Frost` (a low of -1 C or
  below, or frost in the next 24 hours), after HA's outhouse offset is added.
  With no forecast it shows the ready date as before. Frost raises
  `PINTER FROST` (fast flash) and a mostly warm cold crash `PINTER WARM`
  (#232).
- A vessel cold crashing in the fridge shows `[Crash 2d, Fridge]` and never
  raises those alerts.
- A vessel brewing with a cold crash planned shows the forecast for that cold
  crash once the forecast reaches it, for example `[Brew 2d, Crash Fair]`.
- `R1` is context-sensitive:
  - Selected Pinter `Idle`: labelled `START`, opens the recipe catalogue
    (`SELECT BREW` page). Shows `START\n[NO DOCK]` and is disabled when the
    brew dock is full (3 vessels already `Brewing`).
  - Selected Pinter not idle: applies the normal next event (move to cold
    crash or fridge, ready, drink, or clean), depending on state.
- Pinter centre data is intentionally blank. When `R1` is disabled by a full
  dock or fridge, a block-reason line appears in the footer, below the row 5
  softkeys, and never overlaps a vessel label.
- Moving to the fridge is blocked once two Pinters are in it: conditioning,
  ready, or cold crashing in it. A cold crash starts outside, so `COLD CRASH`
  is never blocked; one cold crashing in the fridge shows `R1=CONDITION` and
  keeps its slot.
- `R3=STAGE [Conditioning]` names the selected vessel's stage in full and opens
  the `STAGE` page (#236):
  - `L1-L4` are `BREWING`, `COLD CRASH`, `CONDITIONING`, `READY`, the current
    one inverse. Choosing one moves the vessel there at once, backwards or
    forwards, and the inverse follows. Going back keeps that stage's start
    date (the countdown picks up from it); skipping ahead starts it today.
  - With the fridge full, `CONDITIONING` and `READY` show `[Fridge full]` and
    do nothing for a vessel not already in the fridge; with every dock taken,
    `BREWING` shows `[Docks full]`.
  - While the vessel cold crashes, `R1=CRASH IN [Outside]` moves it into the
    fridge and `[Fridge]` back out (#232). The fridge has room for one cold
    crash, and it takes one of the two slots: with no room, `R1` shows
    `CRASH IN [Fridge full]` and does nothing. Choosing `COLD CRASH` from
    another stage puts it outside.
  - The footer names the vessel. `R5=HOME`; `BACK STEP` returns to Pinter.
  - Every panel follows the change within seconds (#235).
- `R4=RESET` on the `STAGE` page asks for confirmation: the body names the
  vessel and brew, and only `L5=CANCEL` and `R5=RESET` are labelled. `R5`
  clears the vessel back to idle and returns to the Pinter page; `CANCEL` or
  `BACK STEP` leaves it unchanged.
- `STAGE`, `-1 DAY` and `+1 DAY` are blank when the selected vessel cannot use
  them (for example an idle vessel).
- Vessel state survives a power cycle: start a brew, advance a stage, or reset
  a vessel, then power-cycle the board -- the vessel should come back showing
  the same state, recipe, and days rather than resetting to `Idle`. Each of
  those three actions saves to flash immediately.
- Recipe catalogue (`SELECT BREW`) page:
  - Softkeys list up to 8 recipes per page (35 total), each showing the name
    plus recommended/minimum total days, for example `Public House / R12 M7`.
  - `<`/`>` cursor keys page through the catalogue; page arrows only show
    when there is a previous/next page.
  - All eight slots, `L1`-`L4` and `R1`-`R4`, carry recipes; the header shows
    `SELECT BREW n/m`. `BACK STEP` returns to the main Pinter page;
    `R5=HOME` returns to Home.
  - Picking a recipe opens the `BREW TIMING` page.
- `BREW TIMING` page:
  - `L1=MINIMUM` / `R1=RECOMMENDED` snap brewing/cold-crash/conditioning days to
    the recipe's minimum or recommended totals.
  - `L2`/`R2` adjust cold-crash days down/up (0 by default, since cold crash
    is optional, up to 3); `L3`/`R3` adjust brew days (1-30); `L4`/`R4`
    adjust conditioning days (1-45). A `-` or `+` key is blank at its limit.
  - The footer names the recipe being started.
  - `L5=CANCEL` returns to the recipe catalogue without starting anything;
    `BACK STEP` does the same.
  - `R5=START [vessel]` confirms and starts the vessel brewing now; blank if
    the dock filled up while adjusting timing. There is no `HOME` key here.
  - A brew started with cold crash days above 0 offers `COLD CRASH` as the
    Pinter page's primary action while brewing.
- `http://merlinccu3/pinter` shows one row per Pinter, real date ticks, and a
  vertical today marker, plus summary tiles for brewing/conditioning/ready
  counts. Starting, moving to fridge, and marking ready stamp event dates
  from the CCU clock.

## Shares Pages

- Home `L2` opens the shares watchlist.
- Shares list shows `BAE SYSTEMS` with a bracketed price value on `L1` and no
  duplicated share data in the display body.
- Share keys fill `L1`-`L4`, then `R1`-`R2`; row 5 carries only `R5=HOME`.
  There are no `HISTORY` or `REMOVE` keys, and the cursor keys do nothing on
  this page.
- Pressing the BAE Systems softkey opens the share detail page.
- Share detail page shows a full-width graph in the upper display region with
  no graph bounding box and no overlap with softkey labels.
- The graph's scale is percent change from the period's base (yesterday's
  close for `Today`): `+x.xx%` at the top, the middle and `-y.yy%` at the
  bottom, with a dotted base line. Bars rise above it for a gain and hang
  below it for a loss; a move under 1% fills only part of the height (#178).
- The timeline reads `OPEN`, `5 DAYS AGO`, `1 MONTH AGO`, `1 YEAR AGO` or
  `FIRST TRADE` on the left and `NOW` on the right, by period.
- `PRICE` shows its currency; GBX (pence) shares read in pounds, e.g.
  `13.46 GBP`.
- `PERIOD` softkey at `L5` cycles `Today` -> `Week` -> `Month` -> `Year` ->
  `All-time` and wraps back to `Today`.
- `R5=HOME` remains available from the shares pages.
- Until the Home Assistant/local share feed is implemented, share detail shows
  explicit demo data (`DATA Demo`, `PRICE Demo`, `CHANGE No live`) and period
  cycling uses placeholder history only.
- Future live share data should come from a bounded local feed, not direct
  provider scraping on the Pico, and must not block navigation.

## Controls Page

Needs HA's `controls:` list for the unit (docs/home-assistant-setup.md,
step 7).

- Home `R4` opens `CONTROLS`; `R5=HOME`, and BACK STEP returns to Home.
- Entities fill `L1`-`L4`, then `R1`-`R4`. Lights and switches show
  `[On]`/`[Off]`; scenes and scripts show their name only. An unavailable
  entity shows `[Offline]` and does nothing when pressed.
- Names are uppercase on one line; a long one ends in `..` and never crosses
  the centre line.
- More than eight entities: the header shows `CONTROLS 1/2` and the footer
  arrows page with cursor left/right.
- Pressing a light shows `[Switching]`, then the new state within a second;
  the light changes. Switching it from a phone updates the key within a
  second.
- Pressing a scene shows `[Running]`, then its name again.
- With HA refusing (e.g. a script that errors) or not answering, the notice
  `NAME: HA REFUSED` or `NAME: NO REPLY FROM HA` shows between rows 4 and 5
  for 10 seconds, clear of the row 4 labels and `HOME`, and `CONTROL FAILED`
  joins the alert list until a press works.
- Stop Mosquitto: the keys go and the page says `HA NOT CONNECTED`. They
  return when MQTT reconnects. With MQTT not set up it says `MQTT NOT SET UP`;
  with no list in HA, `NO CONTROLS`.

## Settings Pages

- Softkey top-line captions are uppercase.
- Bracketed selected values remain mixed case.
- On/off settings (`REMOTE CONFIG`, `REST API`, `MQTT`) show
  `[Enabled]` or `[Disabled]` and are never drawn inverse, whichever state
  they are in.
- Selection changes update visible values immediately.
- `SCREEN SAVER` page: `L1=TIMEOUT [n mins]`, `L2=SAVER [name]`, `R5=HOME`,
  everything else blank.
  - `TIMEOUT` starts entry: `L1` turns inverse, the scratchpad appears in the
    footer, and only `L5=CANCEL` and `R5=ENTER` remain. Type a value with the
    keypad in `123` mode; `ENTER` saves it, `CANCEL` or `BACK STEP` restores
    the previous value. `CLR` resets the scratchpad to `0 mins`.
  - `SAVER` opens the `SAVER` option page: the eight savers on `L1`-`L4`,
    `R1`-`R4`, the current one inverse, `R5=HOME`. Picking one takes effect at
    once and stays on the page; `BACK STEP` returns to `SCREEN SAVER`.
- Settings 2/2 `R1=FONTS [Default]` opens `FONTS 1/3`: one key per text
  style showing its font (`PAGE TITLE [Title 8x12]`), eight to a page, with
  `ALL DEFAULTS` last on page 3; the cursor keys page.
  - A style key opens `FONT`: `5X7`, `TITLE 8X12`, `8X12`, `8X14` on
    `L1`-`L4`, the current one inverse. Picking one changes that text on
    every page at once and survives a restart; `FONTS` then reads `[Custom]`.
  - Try sizes by eye on the panel; no page may lose keys under any choice.
  - `ALL DEFAULTS` puts every style back and `FONTS` reads `[Default]`.
  - The web page's Fonts card shows the same choices and saves them.

## Alert Workflow Pages

- Pressing `ALERT` opens the alert list immediately.
- With no active alerts, the list shows `NO ACTIVE ALERTS` and does not create
  synthetic entries.
- ALRT lamp stops flashing when `ALERT` is pressed and re-flashes only when a
  newer alert arrives.
- ALRT lamp pattern follows the most severe unseen alert (#233): steady for a
  Message, slow flash for a Warning, fast flash for an Alert. Check with HA's
  Message entity at each severity (on `/preview` until the lamp is wired).
- An Alert also fast-flashes the key backlight, back to its level once
  `ALERT` is pressed; not when the backlight is Off or HA's ALRT lamp is not
  `auto`. Hardware check once the backlight is driven (#229, #80).
- Alert list ordering is newest-first and oldest-last.
- Alert list labels show summary on line 1 and occurrence time as `[HH:MM]` on
  line 2.
- Cursor arrows show when additional alert pages exist and are positioned
  consistently with settings-page arrows.
- `R5=HOME` from alert list returns to home.
- Alert detail page:
  - `R5=ACCEPT` removes selected alert and returns to list.
  - `L5=IGNORE` returns to list without removing selected alert.
  - Cursor arrows scroll additional detail text.
- The alert list shows eight alerts to a page (L1-L4, R1-R4) and `L5=HISTORY`.
- History page (#203):
  - Shows `NO PAST ALERTS` when empty, with no `CLEAR ALL` key.
  - An alert that clears, or is accepted, appears at L1; L4 is newer than R1,
    and R4 is the oldest on the page. `HISTORY n/m` and arrows page through
    up to 16 entries.
  - The same alert ending again within an hour shows `[HH:MM x2]` on one key.
  - An entry from an earlier day shows its date, e.g. `[12 Nov 23:50]`.
  - The detail page shows raised, ignored (if `IGNORE` was pressed), and
    cleared or accepted times, then the alert text; cursor keys scroll it.
  - `L5=CLEAR ALL` asks first: `CANCEL` and `BACK STEP` keep the history,
    `R5=CLEAR ALL` empties it. Active alerts are not touched.
  - History survives a restart: note an entry, power-cycle a minute later,
    and it is still there.
  - `http://<unit>/alerts` lists the same active and past alerts with their
    full text; `/api/alerts` gives one tab-separated line per alert.

## Failure Capture

When a check fails, capture:

1. One `/preview` screenshot.
2. One panel photo if behaviour differs from preview.
3. Relevant serial lines around the failure.

## Automated Regression (PBM Compare)

Use the host tool to compare `/api/framebuffer.pbm` with a saved baseline:

```bash
python tools/framebuffer_regression.py capture --host merlinccu3 --out baselines/status_page.pbm
python tools/framebuffer_regression.py compare --host merlinccu3 --baseline baselines/status_page.pbm --mask 190,0,62,20
```

Notes:

- Use `--mask x,y,width,height` for dynamic regions (for example clock/time).
- Repeat `--mask` for multiple dynamic regions.
- Exit code `0` means pass, `1` means visual regression, `2` means setup/file error.

## Automated Regression Suite

Run a set of checks from one suite file:

```bash
python tools/framebuffer_suite.py capture-all
python tools/framebuffer_suite.py compare-all
```

Default suite file: `tools/framebuffer_suite.json`.
`capture-all` is guided and prompts you page-by-page before each baseline is saved.

Override host or suite:

```bash
python tools/framebuffer_suite.py --host 192.168.1.163 compare-all
python tools/framebuffer_suite.py --suite tools/framebuffer_suite.json compare-all
```

Recommended first-run sequence:

1. Navigate to each requested page when prompted by `capture-all`.
2. Save the baseline set.
3. Re-run `compare-all` without changing pages to confirm a clean pass.
4. Use `compare-all` after UI changes to detect regressions.


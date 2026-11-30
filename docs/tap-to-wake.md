# Tap to Wake

A tap on the unit wakes the screen saver, as a key press does (#223). The
Waveshare Pico Environment Sensor board's ICM-20948 motion sensor feels the
jolt. The Pico itself never sleeps, so "wake" means the display.

## Behaviour

- A tap wakes the screen saver and does nothing else: it is not a key press
  on the page underneath. A tap on an awake screen is ignored.
- Each unit has its own **threshold**: how big a jolt, in g, counts as a tap.
  Walls pass a tap on differently, so each unit is tuned where it hangs.
  0.12 g is the default; 0 turns tap to wake off and stops the motion sensor
  being read.
- Set it on the panel's **Tap Test** page (below), or as **Tap to wake
  threshold (g)** on `/config` (Screen Saver card), 0.02 to 1.00. A change
  applies at once, without a restart.
- **STATUS > SENSORS** shows `ENV TAP`: the threshold and the age of the last
  tap (`0.12g 2m`), `none` before one, `-` while the sensor is not listening
  yet (it starts after the first board scan, about 10 s after a start), `ERR`,
  or `Off`.
- A motion sensor that will not start or stops answering raises the
  `ENV SENSOR` alert (`docs/alerts.md`) and is retried every 30 s.

## Tuning a unit

**STATUS > SENSORS > TAP TEST** shows the last ten seconds of jolts as bars,
one per 125 ms, against a dashed line at the threshold being tried. Under the
graph: the biggest jolt shown (`Peak`) and how many taps the chip has
reported at that threshold (`Taps`, counted from opening the page or the
last change).

| Key | Does |
| --- | --- |
| THRESHOLD - / + (L3, R3) | Try a threshold 0.02 g lower or higher. Taps are judged at it while the page is open. |
| SAVE (L4) | Store the threshold being tried; shown only while it differs from the stored one. |
| SAVED (R4) | The stored threshold. |

Tap the unit as you would to wake it, and do what should not wake it: walk
past, close a door, put something down nearby. Choose a threshold that every
deliberate tap clears and nothing else reaches, then SAVE. At rest the bars
sit at about 0.02 g.

With no motion sensor, a sensor fault, or the stream still starting, the page
says so and the tuning keys are blank.

## How it works

- The accelerometer samples at 1125 Hz behind its widest filter (about
  473 Hz), with the gyro and magnetometer off. A finger tap is a jolt of a
  millisecond or two: at about 100 Hz behind a 246 Hz filter it fell between
  samples, and only a knuckle knock registered (bench, 2026-11-30).
- The chip's wake-on-motion comparator compares each sample with the one
  before; a change on any axis above the threshold latches a flag. The
  firmware reads that flag over I2C every 40 ms, so no interrupt pin is
  needed and a tap is never missed between reads. A read takes 0.12 ms at
  400 kHz (merlinccu1, 2026-11-30): about 0.3% of the main loop.
- Taps in the first 200 ms after the sensor starts are ignored while its
  filter settles.
- The Tap Test graph measures the jolt the same way as the comparator, from
  every sample queued in the chip's FIFO. Reading them took about 6 ms of
  each 30 ms main-loop pass on merlinccu1, so only that page streams them.
  The sensor board's I2C runs at 400 kHz for it (every chip on the board
  supports fast mode); at 100 kHz the stream would take most of the loop.

The code is in `src/sensors/icm20948_motion_sensor.cpp` (the chip),
`src/sensors/environment_sensor_manager.cpp` (polling and the stream),
`src/sensors/tap_to_wake.cpp` (the threshold) and `draw_tap_test_page()` in
`src/display/status_screens.cpp` (the page).

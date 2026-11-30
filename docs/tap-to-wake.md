# Tap to Wake

A tap on the unit wakes the screen saver, as a key press does (#223). The
Waveshare Pico Environment Sensor board's ICM-20948 motion sensor feels the
jolt. The Pico itself never sleeps, so "wake" means the display.

## Behaviour

- A tap wakes the screen saver and does nothing else: it is not a key press
  on the page underneath. A tap on an awake screen is ignored.
- **Tap to wake** on `/config` (Screen Saver card) sets how light a tap
  counts: `Off`, `Low`, `Medium` (the default) or `High`. A change applies
  within a moment, without a restart.
- `Off` puts the motion sensor to sleep and stops reading it.
- **STATUS > SENSORS** shows `ENV TAP`: the setting and the age of the last
  tap (`Medium 2m`), `none` before one, `-` while the sensor is not
  listening yet (it starts after the first board scan, about 10 s after a
  start), or `ERR`.
- A motion sensor that will not start or stops answering raises the
  `ENV SENSOR` alert (`docs/alerts.md`) and is retried every 30 s.

## How it works

- The accelerometer samples at about 100 Hz, with the gyro and magnetometer
  off. Its wake-on-motion comparator compares each sample with the one
  before; a change above the threshold latches a flag in the chip.
- The firmware reads that flag over I2C every 40 ms, so no interrupt pin is
  needed and a tap is never missed between reads. A read takes 0.44 ms at
  100 kHz (measured on merlinccu1, 2026-11-30): about 1% of the main loop.
- Taps in the first 200 ms after the sensor starts are ignored while its
  filter settles.

| Setting | Jolt between two samples |
| --- | --- |
| High | 0.06 g |
| Medium | 0.12 g |
| Low | 0.24 g |

These were set on the bench, with the sensor board loose on a table: at
0.24 g a knuckle knock on the table woke the screen but a finger tap did
not (2026-11-30), so the levels were halved. A wall-mounted unit couples to the wall differently: a firm tap on the
case should wake it every time and footsteps or a closing door should not.
Move the values in `src/sensors/tap_to_wake.cpp` once a unit is mounted.

The code is in `src/sensors/icm20948_motion_sensor.cpp` (the chip),
`src/sensors/environment_sensor_manager.cpp` (polling) and
`src/sensors/tap_to_wake.cpp` (the setting).

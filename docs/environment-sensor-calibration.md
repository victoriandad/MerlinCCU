# Environment Sensor Calibration

Each CCU reads temperature, humidity and pressure from the BME280 on its
Waveshare Pico Environment Sensor board. Two settings on the unit's `/config`
page, under **Room Sensor**, correct those readings to the room's (#157).

## Why the readings need correcting

- **Temperature reads high.** The sensor board sits on the Pico, whose
  processor runs at 150 MHz without sleeping and whose Wi-Fi stays on. That
  warms the board by a few degrees. On the bench (merlinccu1, sensor board on
  the Pico, no case, 2026-11-29) the sensor read 22.77 C beside a thermostat
  showing 19.5 C: 3.3 C high. The BME280 itself is read in forced mode once
  per sample, so its own heating is negligible.
- **Humidity reads low**, because the same warm air holds the room's water
  at a lower relative humidity. It needs no setting of its own: the firmware
  keeps the water content and re-expresses it for the corrected temperature
  (Magnus formula). On the bench, 44.5 % at the sensor is about 54 % in the
  room.
- **Pressure** is measured at the unit's height, while forecasts and Home
  Assistant quote sea-level pressure, about 12 hPa higher per 100 m.

## Settings

| Setting | Range | Effect |
| --- | --- | --- |
| Temperature offset | -10.0 to 10.0 C, one decimal | Added to the sensor's temperature. Humidity is recomputed from it. |
| Height above sea level | -100 to 3000 m | Reduces pressure to sea level (standard atmosphere). 0 leaves it as measured. |

Both apply at the next reading, without a restart.

## How to calibrate

1. Put a thermometer you trust beside the unit, where it will live, and
   leave both for at least an hour so the board reaches a steady
   temperature.
2. Read the sensor's own value on **STATUS > SENSORS** (`ENV TEMP`).
3. Enter the thermometer's reading minus `ENV TEMP` as the offset, e.g.
   19.5 - 22.8 = -3.3.
4. Enter the unit's height above sea level, from a map or a postcode
   elevation lookup. Check: **LOCAL CONDITIONS** pressure should now be
   within a hPa or two of the Met Office figure for the area.

Recheck the offset whenever the build changes: a case, the panel's heat, or
moving the sensor away from the Pico all change it. Moving the sensor board
10 cm or more from the Pico on wires removes most of the error.

## Where each value shows

- **STATUS > SENSORS** shows the sensor's own readings (`ENV TEMP`,
  `ENV HUM`, `ENV PRESS`) and the calibration (`ENV OFFSET`, `ENV HEIGHT`),
  so the hardware can be checked and the offset worked out.
- **LOCAL CONDITIONS**, its graphs and the local pressure alert use the
  corrected room values. Graph points recorded before a change keep the
  calibration they were recorded with.
- The SGP40 air-quality sensor is compensated with the sensor's own
  temperature and humidity, because it sits in the same warm air. Its VOC
  index adjusts itself and needs no calibration.

The arithmetic is in `src/sensors/environment_calibration.cpp`, covered by
`tests/host/test_environment_calibration.cpp`.

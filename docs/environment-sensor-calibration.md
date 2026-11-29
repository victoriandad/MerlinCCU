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
| Thermometer reads | -30.0 to 50.0 C, one decimal | Not stored: on save, the unit sets the offset that makes its sensor read this. |
| Temperature offset | -10.0 to 10.0 C, one decimal | Added to the sensor's temperature. Humidity is recomputed from it. |
| Height above sea level | -100 to 3000 m | Reduces pressure to sea level (standard atmosphere). 0 leaves it as measured. |

Both stored settings apply at the next reading, without a restart.

## How to calibrate

1. Put a thermometer you trust beside the unit, where it will live, and
   leave both for at least an hour so the board reaches a steady
   temperature.
2. On `/config`, enter the thermometer's reading in **Thermometer reads**
   and save. The unit compares it with its sensor's reading at that moment
   and stores the offset, which then shows in **Temperature offset**. It
   refuses a reading more than 10 degrees from the sensor's. The offset can
   also be typed in directly; leave Thermometer reads blank to keep it.
3. For the height, pick the place in **Location** (the height fills itself
   in) or press **Find from location**, then save. The browser looks the
   height up in Open-Meteo's elevation model for the saved coordinates, as
   it does for the place search; the unit itself needs no internet. Check:
   **LOCAL CONDITIONS** pressure should be within a hPa or two of the Met
   Office figure for the area.

The Location holds town-level coordinates, so the height is the ground
there, give or take; 10 m is about 1 hPa. A house on a hill well away from
the town centre may want the height typed in.

Recheck the offset whenever the build changes: a case, the panel's heat, or
moving the sensor away from the Pico all change it. Moving the sensor board
10 cm or more from the Pico on wires removes most of the error.

## Where each value shows

- **STATUS > SENSORS** shows the sensor's own readings (`ENV TEMP`,
  `ENV HUM`, `ENV PRESS`) and the calibration (`ENV OFFSET`, `ENV HEIGHT`),
  so the hardware can be checked.
- **LOCAL CONDITIONS**, its graphs and the local pressure alert use the
  corrected room values. Graph points recorded before a change keep the
  calibration they were recorded with.
- The SGP40 air-quality sensor is compensated with the sensor's own
  temperature and humidity, because it sits in the same warm air. Its VOC
  index adjusts itself and needs no calibration.

## Air quality (VOC Index)

The SGP40 senses volatile organic compounds: what comes off cooking,
cleaning products, paint, new furniture, air fresheners and people. It
cannot say how much of any one gas there is, only whether the mix is more
or less than usual. Sensirion's own algorithm
(`third_party/sensirion_gas_index`) turns its signal into the **VOC Index**,
1 to 500, where 100 is this room's average over about the last day. It
learns each room by itself, and reads `Learning` for about an hour after a
start.

| VOC Index | AIR QUALITY shows |
| --- | --- |
| up to 79 | Fresh |
| 80 to 150 | Normal |
| 151 to 250 | Stale |
| above 250 | Poor |

Poor for 10 minutes raises the `VENTILATE` alert (`docs/alerts.md`), which
clears once the air recovers. The number itself is `ENV VOC` on
**STATUS > SENSORS** and the AIR QUALITY graph.

It does not measure CO2, so a stuffy room full of people may read Normal. A
CO2 sensor (such as a Sensirion SCD40) would be needed for that.

The arithmetic is in `src/sensors/environment_calibration.cpp`, covered by
`tests/host/test_environment_calibration.cpp`.

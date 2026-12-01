# MerlinCCU Schematic Pinout Draft

This is the connection list the carrier board (`hardware/carrier/`) is built
from. The keypad GPIOs are the carrier's wiring, which is also the firmware's
default (`src/core/input.cpp`); their order lets the tracks reach the Pico's
pins without crossing. The original bench harness used GPIO6-19 and 22 in
keypad-pin order and keeps that through a local `config/keypad_matrix_config.h`.

Treat this as a draft netlist, not a finished PCB design. Unknown front-panel
pins must be measured before they are connected to Pico GPIO.

## Pico 2 W Signals

| Pico signal | Current use | Schematic net |
| --- | --- | --- |
| `GPIO0` | Display `_ENABLE` (carrier board) | `DISP_ENABLE` |
| `GPIO1` | Display `_LOWPOW` (carrier board) | `DISP_LOWPOW` |
| `GPIO2` | Display video data | `DISP_VID` |
| `GPIO3` | Display video clock | `DISP_VCLK` |
| `GPIO4` | Display horizontal sync | `DISP_HS` |
| `GPIO5` | Display vertical sync | `DISP_VS` |
| `GPIO6` | Keypad connector pin 17 | `KP_P17` |
| `GPIO7` | Keypad connector pin 16 | `KP_P16` |
| `GPIO8` | Keypad connector pin 15 | `KP_P15` |
| `GPIO9` | Keypad connector pin 11 | `KP_P11` |
| `GPIO10` | Keypad connector pin 10 | `KP_P10` |
| `GPIO11` | Keypad connector pin 9 | `KP_P09` |
| `GPIO12` | Keypad connector pin 8 | `KP_P08` |
| `GPIO13` | Keypad connector pin 7 | `KP_P07` |
| `GPIO14` | Keypad connector pin 6 | `KP_P06` |
| `GPIO15` | Keypad connector pin 5 | `KP_P05` |
| `GPIO16` | Keypad connector pin 22 | `KP_P22` |
| `GPIO17` | Keypad connector pin 21 | `KP_P21` |
| `GPIO18` | Keypad connector pin 20 | `KP_P20` |
| `GPIO19` | Keypad connector pin 19 | `KP_P19` |
| `GPIO20` | Waveshare sensor HAT I2C0 SDA | `ENV_I2C0_SDA` |
| `GPIO21` | Waveshare sensor HAT I2C0 SCL | `ENV_I2C0_SCL` |
| `GPIO22` | Keypad connector pin 18 | `KP_P18` |
| `GPIO26` | Supply voltage sense (VIN / 11) | `VIN_SENSE` |
| `GPIO27` | Lamp driver 1 | `LAMP1_ON` |
| `GPIO28` | Lamp driver 2 | `LAMP2_ON` |

## Display Connectors

The carrier board (`hardware/carrier/`, #230) implements this. Pin functions
are from the Planar EL320.256-F6/-FD6 Operations Manual (020-0352-00A),
table 1. The firmware expects the scanout signals on four contiguous Pico
GPIOs starting at `GPIO2`. The inputs are HCT with 100 Ω series resistors,
so 3.3 V logic is a valid high (VIH 2.0 V).

Display J1 (16-way, ODU 511.066.003.016; 2.54 mm ribbon):

| J1 pin | Signal | Carrier net | Pico signal |
| --- | --- | --- | --- |
| 1, 2 | Vcc2, +11 to +30 V (0.3 A typ, 0.6 A max at 12 V) | `V15` | — |
| 3, 4 | Vcc1, +5 V logic (0.1 A typ, 0.2 A max) | `+5V` | — |
| 5 | `_ENABLE`: display on when low or open | `DISP_EN_N` | `GPIO0` |
| 7 | TVID, second data line for two-bit mode (unused) | `DISP_TVID` | held low |
| 9 | VS | `DISP_VS` | `GPIO5` |
| 11 | HS | `DISP_HS` | `GPIO4` |
| 13 | VCLK | `DISP_VCLK` | `GPIO3` |
| 15 | VID | `DISP_VID` | `GPIO2` |
| 6, 8, 10, 12, 14, 16 | GND | `GND` | `GND` |

Display J2 (4-way, Hirose DF1-4P-2.5DSA; mates with DF1-4S-2.5R):

| J2 pin | Signal | Carrier net | Pico signal |
| --- | --- | --- | --- |
| 1 | LCa, brightness (5 V when open) | `DISP_LCA` | MCP45HV51 terminal A |
| 2 | LCb, brightness (0 V when open) | `DISP_LCB` | MCP45HV51 wiper |
| 3 | GND | `GND` | `GND` |
| 4 | `_LOWPOW`: low-power mode when low | `DISP_LOWPOW_N` | `GPIO1` via a MOSFET |

Brightness runs from below 10 % to full with 50 kΩ between LCa and LCb;
open is full brightness.

## Keypad Connector Draft

The keypad's own connector is 30-way at 0.05" along each row and 0.1"
between rows; it mates with a TE 1-111196-9 IDC receptacle on 0.635 mm
ribbon. The carrier takes the other end of that ribbon on a 1.27 × 1.27 mm
header, pin for pin. The current firmware only treats confirmed matrix pins
as GPIO-safe; the unidentified pins are tracked in #229.

| Keypad connector pin | Schematic net | Pico signal | Matrix role / note |
| --- | --- | --- | --- |
| 1 | `KP_P01_TBD` | No connect | Unknown non-matrix line |
| 2 | `KP_P02_TBD` | No connect | Unknown non-matrix line |
| 3 | `KP_P03_TBD` | No connect | Unknown non-matrix line |
| 4 | `KP_P04_TBD` | No connect | Unknown non-matrix line |
| 5 | `KP_P05` | `GPIO15` | Matrix drive line; `ALERT`, `TEST`, `BRT`, `DIM` group |
| 6 | `KP_P06` | `GPIO14` | Matrix drive line; navigation row |
| 7 | `KP_P07` | `GPIO13` | Matrix drive line; `A..F`, plus `R1` via pin 15 |
| 8 | `KP_P08` | `GPIO12` | Matrix drive line; `G..L`, plus `R2` via pin 15 |
| 9 | `KP_P09` | `GPIO11` | Matrix drive line; `M..R`, plus `R3` via pin 15 |
| 10 | `KP_P10` | `GPIO10` | Matrix drive line; `S..X`, plus `R4` via pin 15 |
| 11 | `KP_P11` | `GPIO9` | Matrix drive line; `Y`, `Z`, `T FUNC`, `.`, `0`, `SPC`, plus `R5` |
| 12 | `KP_P12_TBD` | No connect | Unknown non-matrix line |
| 13 | `KP_P13_TBD` | No connect | Unknown non-matrix line |
| 14 | `KP_P14_TBD` | No connect | Unknown non-matrix line; not currently wired in firmware |
| 15 | `KP_P15` | `GPIO8` | Matrix sense line; right softkeys and `DIM` |
| 16 | `KP_P16` | `GPIO7` | Matrix sense line; `BRT`, `CLR`, `F`, `L`, `R`, `X`, `SPC` |
| 17 | `KP_P17` | `GPIO6` | Matrix sense line; `TEST`, `/`, `E`, `K`, `Q`, `W`, `0` |
| 18 | `KP_P18` | `GPIO22` | Matrix sense line; right arrow, `D`, `J`, `P`, `V`, `.` |
| 19 | `KP_P19` | `GPIO19` | Matrix sense line; left arrow, `C`, `I`, `O`, `U`, `T FUNC` |
| 20 | `KP_P20` | `GPIO18` | Matrix sense line; `ALERT`, `BACK STEP`, `B`, `H`, `N`, `T`, `Z` |
| 21 | `KP_P21` | `GPIO17` | Matrix sense line; `LTRS`, `A`, `G`, `M`, `S`, `Y` |
| 22 | `KP_P22` | `GPIO16` | Matrix sense line; left softkeys `L1..L5` |
| 23 | `KP_P23_TBD` | No connect | Unknown non-matrix line |
| 24 | `KP_P24_TBD` | No connect | Unknown non-matrix line |
| 25 | `KP_P25_TBD` | No connect | Unknown non-matrix line |
| 26 | `KP_P26_TBD` | No connect | Unknown non-matrix line |
| 27 | `KP_P27_TBD` | No connect | Unknown non-matrix line |
| 28 | `KP_P28_TBD` | No connect | Unknown non-matrix line |
| 29 | `KP_P29_TBD` | No connect | Unknown non-matrix line |
| 30 | `KP_P30_TBD` | No connect | Unknown non-matrix line |

## Confirmed Key Closures

| Closure | Key group |
| --- | --- |
| `KP_P05 x KP_P20` | `ALERT` |
| `KP_P05 x KP_P17`, `KP_P05 x KP_P16`, `KP_P05 x KP_P15` | `TEST`, `BRT`, `DIM` |
| `KP_P06 x KP_P21..KP_P16` | `LTRS`, `BACK STEP`, left arrow, right arrow, `/`, `CLR` |
| `KP_P07 x KP_P21..KP_P16` | `A..F` |
| `KP_P08 x KP_P21..KP_P16` | `G..L` |
| `KP_P09 x KP_P21..KP_P16` | `M..R` |
| `KP_P10 x KP_P21..KP_P16` | `S..X` |
| `KP_P11 x KP_P21..KP_P16` | `Y`, `Z`, `T FUNC`, `.`, `0`, `SPC` |
| `KP_P07..KP_P11 x KP_P22` | `L1..L5` |
| `KP_P07..KP_P11 x KP_P15` | `R1..R5` |

## Schematic Notes

- Add series resistors or resistor-array footprints on keypad GPIO nets if the
  PCB has space. They provide useful protection during front-panel bring-up.
- Keep the Waveshare sensor HAT I2C nets on `GPIO20` and `GPIO21`; do not route
  keypad pin 20 to `GPIO20`.
- The carrier allocates the last free pins: `GPIO0`/`GPIO1` to the display
  controls, `GPIO26` to supply sensing, `GPIO27`/`GPIO28` to the lamp drivers.
  Anything further, such as a light sensor, goes on the I2C bus.
- Tie Pico `GND`, display logic ground, keypad/front-panel ground, and any
  external display supply ground together at the schematic level.
- Unknown keypad connector pins should remain labelled and unconnected until
  continuity and powered-voltage tests prove their function.

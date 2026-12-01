# Carrier Board

The board that replaces the bench wiring (#230). The Pico 2 W and the Waveshare
environment board plug into it; ribbons and a short lead go to the front
panel's three connectors; one USB-C charger powers everything.

[carrier-schematic.pdf](carrier-schematic.pdf) is the schematic to read. Open
`carrier.kicad_pro` in KiCad 10 to explore it and the board; in the PCB editor,
View → 3D Viewer (Alt+3) shows the assembled board.

![Carrier board, top](carrier-top.png)

## How the files fit together

| File | What it is |
| --- | --- |
| `design.py` | Every part and every connection. **Edit this**, not the schematic. |
| `generate_schematic.py` | Writes `carrier.kicad_sch` from `design.py`. |
| `generate_board.py` | Places the parts, routes the board with Freerouting, pours ground: writes `carrier.kicad_pcb`. **Part positions live here.** |
| `make_jlcpcb.py` | Writes `jlcpcb/`: the Gerber zip, parts list (BOM) and placement file (CPL) for ordering. |
| `check_footprints.py` | Checks each part's symbol pins match its footprint pads. |
| `sexpr.py` | Reads and writes KiCad's file format. |
| `carrier.kicad_dru` | One custom design rule (ground pin thermal spokes). |
| `carrier.kicad_sch`, `carrier.kicad_pcb`, `carrier-schematic.pdf`, `carrier-top.png` | Generated; do not edit by hand. |

Routing needs Java 25 or newer (`winget install EclipseAdoptium.Temurin.25.JRE`)
and the Freerouting jar, which is not committed:

```powershell
gh release download v2.6.0 --repo freerouting/freerouting --pattern 'freerouting-2.6.0.jar' --dir ..\tools
```

After changing `design.py`:

```powershell
$py = 'C:\Program Files\KiCad\10.0\bin\python.exe'
$cli = 'C:\Program Files\KiCad\10.0\bin\kicad-cli.exe'
& $py generate_schematic.py
& $py check_footprints.py
& $cli sch erc --severity-all -o erc.rpt carrier.kicad_sch   # expect 0 violations
& $cli sch export pdf -o carrier-schematic.pdf carrier.kicad_sch
& $py generate_board.py            # about two minutes; --reuse-routes skips routing
& $cli pcb drc --schematic-parity --severity-all -o drc.rpt carrier.kicad_pcb
& $cli pcb render --side top --width 1600 --height 1200 --quality high --zoom 1.3 -o carrier-top.png carrier.kicad_pcb
& $py make_jlcpcb.py
```

Expect DRC to report only two warnings: the USB-C footprint's own outline
crosses the board edge, which is where the socket's mouth belongs. Close the
project in KiCad before regenerating, or KiCad will offer to overwrite the new
files with its open copy.

Moving a part means editing `PLACEMENT` in `generate_board.py` and rerunning
it; Freerouting then reroutes everything. Hand-editing the board in KiCad is
fine too, but the next regeneration replaces it.

Each pin ends in a net label rather than a drawn wire. Pins whose labels share
a name are connected: `GND` here is the same wire as every other `GND`.

## The circuit, block by block

### Power in

- **J1**, a USB-C socket, takes power from a USB PD charger of 27 W or more.
- **U2**, a WCH CH224A, talks to the charger over the CC lines and asks for
  15 V. **R1** (56 kΩ) picks 15 V (WCH CH224 datasheet V2.0, section 5.2.1).
  The display's high-voltage input takes 11–30 V, and 15 V is the level almost
  every larger charger offers; many do not offer 12 V. The CH224A sits on the
  CH224K's footprint (the KiCad symbol is the CH224K's), which WCH now
  recommends for new designs because its supply pin takes the full 32 V
  without a dropping resistor.
- **F1** (resettable fuse) and **D2** (surge clamp) protect against a short and
  against spikes on the cable. **C1** and **C2** smooth the supply.

`VBUS` is the raw socket supply; `VIN` is the same after the fuse.

### 15 V to the display

**Q1** is a P-channel transistor that only connects `VIN` to the display's
`V15` rail once U2 pulls `PD_GOOD_N` low, meaning the charger has agreed to
15 V. Before that, and with a charger that cannot give 15 V, the display sees
nothing rather than 5 V. **R2/R3** set the gate to half of VIN, inside the
transistor's ±12 V gate rating. **C3** is the display's local reservoir.

### 5 V and the Pico

- **U3**, a RECOM R-78E5.0-1.0, is a drop-in switching regulator: 15 V in,
  5 V out at up to 1 A. It feeds the display logic (J2 pins 3–4) and the Pico.
- **D1** feeds the Pico's `VSYS` through a Schottky diode, as the Pico
  datasheet recommends, so the Pico's own USB can be plugged in at the same
  time without the two supplies fighting.
- **R4/R5** divide `VIN` by 11 into GPIO26 so the firmware can tell when the
  charger has not given 15 V (1.36 V at 15 V, 0.45 V at 5 V) and raise an
  alert.

### Pico 2 W and the sensor board

**U1** is a pair of 20-way sockets at the Pico's pin positions. The Waveshare
board plugs into them and the Pico plugs on top, as on the bench. GPIO use:

| GPIO | Use |
| --- | --- |
| 0 | Display on/off (`_ENABLE`) |
| 1 | Display low-power mode (`_LOWPOW`) |
| 2–5 | Display video: VID, VCLK, HS, VS |
| 6–19, 22 | Keypad matrix, in the order of `docs/schematic-pinout.md` |
| 20, 21 | I2C: the sensor board and the brightness control |
| 26 | Supply voltage sense |
| 27, 28 | Lamp drivers |

**R15/R16** are I2C pull-up positions left empty (DNP): the sensor board
already has pull-ups. Fit them only if the sensor board is ever left out.

### Display J1

**J2** is a 16-way keyed header; a straight ribbon runs pin for pin to the
display's J1 (Planar manual table 1). The display's inputs accept 3.3 V
logic (2.0 V is a valid high).

- **R7–R10** (33 Ω) soften the edges of the four video signals on the ribbon.
- **R6** holds the unused second data input (TVID) low.
- **R11/R12**: GPIO0 drives `_ENABLE` through R11. The display runs while it is
  low or unconnected, and R12 keeps it low while the Pico starts, so the
  display comes on by default and the firmware turns it off for the screen
  saver.

### Display J2: brightness and low power

**J3** is a 4-way JST XH header; a lead with a Hirose DF1-4S-2.5R at the other
end runs pin for pin to the display's J2.

- **U4**, a Microchip MCP45HV51 (50 kΩ, 256 steps), stands in for the 50 kΩ
  brightness knob the display manual expects between LCa and LCb. The Pico
  sets it over I2C at address 0x3C. It can also disconnect itself, which the
  display reads as full brightness. Its analogue side runs from `VIN` and its
  logic from the Pico's 3.3 V (MCP45HVX1 datasheet: V+ must be at least VL).
- **Q2** pulls `_LOWPOW` low when GPIO1 goes high, putting the display in its
  3 W low-power mode. **R13** keeps it off while the Pico starts.

### Keypad

**J4** is a 30-way 1.27 × 1.27 mm header. The cable is 0.635 mm ribbon with
the TE 1-111196-9 receptacle at the keypad end and a 1.27 mm IDC socket at
this end, so wire *n* reaches pin *n* at both ends.

- **R20–R34** (220 Ω) sit in each keypad matrix line, matching
  `docs/schematic-pinout.md`. They limit the current if a pin is ever driven
  the wrong way while experimenting.
- **J5** brings out the 15 keypad pins not yet identified (#229), so they can
  be measured and linked to the lamp drivers with jumper wires.

### Lamp drivers

**Q3/Q4** switch a lamp's return to ground from GPIO27/28, up to 1 A each.
**JP1** chooses their supply: link 1–2 for 5 V, 2–3 for 15 V. **J6** carries
the supply and the two switched returns. These wait for #229 to say what the
lamps need; fit the jumper only then.

### Test points

A row of labelled pads along the bottom edge, TP1–TP9: GND, VBUS, VIN, PDG
(`PD_GOOD_N`), V15, 5V, VSYS, 3V3, GND. The supplies are otherwise reachable
only inside the shrouded display header or the Pico socket, and `PD_GOOD_N`
nowhere else. The two GND pads are plated holes: solder in a loop of wire
for a meter clip. None of these are fitted parts.

## Bring-up

Before the Pico, the sensor board or the CCU is connected. Black meter lead
on a GND loop throughout.

1. **No Pico, no CCU.** Plug in the USB-C charger.
   - VBUS and VIN: 15 V (VIN a hair lower). VIN at 0 V with VBUS present
     means F1 has tripped.
   - PDG: near 0 V. At several volts the charger has not agreed 15 V; V15
     will then be 0 V and the display stays off by design.
   - V15: 15 V, and **never 20 V**: this rail goes straight to the display's
     high-voltage input. Stop if it reads anything over 16 V.
   - 5V: 4.9–5.1 V. VSYS: about 4.7 V (5 V less D1's drop).
   - 3V3: 0 V, since the Pico makes it.
2. **Fit the sensor board and Pico.** Power again.
   - 3V3: 3.3 V. VSYS and 5V as before.
   - GPIO26 (VIN_SENSE) reads VIN divided by 11: about 1.36 V at 15 V.
3. **Connect the CCU**, power off: the display ribbon to J2, the brightness
   lead to J3, the keypad ribbon to J4. Power again and check the display
   lights and the keys respond.

## The board

Two layers, 111 × 72 mm, with an M3 hole in each corner, 4 mm in from each
edge. The board hangs upright behind the keypad (see `../enclosure`), so
its top edge faces the display and the keypad's own connector: the keypad
header J4 (right under the keypad's connector) and the display ribbon J2
sit there. The spare keypad pins J5 stand upright at the left edge, outside
the channel the keypad tracks run down. The USB-C socket's mouth is flush with
the bottom edge. Tracks keep 0.5 mm from every edge.

The layout follows the Pico's pinout. Its left pins (display, then keypad)
face the connectors at top left; its right pins (keypad, I2C, supply sense,
lamps, power) face the power section down the right edge. Every series
resistor sits in a column beside the Pico pin it serves, and the keypad
GPIOs are ordered (`design.KEYPAD_PIN_GPIO`) so the tracks fan out from J4
to their pins without crossing. The firmware's default keypad table
matches.

The Pico stands upright in the middle, USB end up, for airflow. Room air
enters at the bottom of the box and meets the Pico and sensor board end
on; the socket rows run vertically, so the gaps between the carrier, the
sensor board and the Pico act as chimneys. The sensor board's light sensor
is at the bottom end, facing light from the bottom vent. The warm parts
(the regulator U3, U2, Q1) sit to the right and above, so their heat rises
away from the sensors rather than through them. The Pico lies across the middle, its own USB
socket to the right and its antenna to the left, where the copper is kept
clear. Power nets are 0.6 mm wide, signals 0.25 mm; both layers are
otherwise filled with ground.

Tallest parts above the board: the Pico and sensor board stack on their
sockets (about 27 mm), then the regulator U3 (about 10 mm).

## Ordering from JLCPCB

1. Upload `jlcpcb/carrier-gerbers.zip`. Defaults are fine: 2 layers, 1.6 mm,
   HASL lead-free.
2. Turn on PCB Assembly, top side. Upload `carrier-bom.csv` and
   `carrier-cpl.csv`.
3. Check every part shows as matched and in stock. Each line's LCSC number is
   in `design.LCSC_PARTS`; swap any that are out of stock there and rerun.
4. In the placement preview, check each part's pin 1 and orientation, and in
   the bottom view that through-hole legs come through their holes. KiCad and
   JLCPCB disagree on the zero angle of some footprints and on where
   through-hole parts are measured from; `make_jlcpcb.py` corrects those found
   on this board (`JLC_ROTATION_OFFSETS`). Add to it if a new part looks wrong.
   The 3D view's perspective can make parts look shifted; the bottom view and
   the 2D view are the reliable checks.
5. Through-hole parts (J2–J6, JP1, U3) can be fitted by JLCPCB at extra cost,
   or left out and soldered by hand.

Not on the order: two 20-way 2.54 mm female headers for the Pico (U1), which
you solder in; R15/R16 (DNP); the Pico and the sensor board.

U4 is fed from the Pico's 3.3 V while its high-voltage side comes from VIN, so
on the Pico's own USB alone it has logic power with V+ at 0 V. The MCP45HVX1
datasheet (section 4.1) allows either supply to come up first, so this is safe;
the wiper takes its default when V+ arrives.

## Still to do

- Confirm the board size and the connector positions against the panel.
- Confirm the keypad lamp circuits (#229) before fitting JP1.
- Check the stock of each part at JLCPCB when ordering.

"""Lay out the carrier board from design.py and route it with Freerouting.

Run with KiCad's Python, which provides pcbnew:

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" generate_board.py

Steps:
1. Place every footprint at the position in PLACEMENT, give each pad its net,
   and draw the board outline, mounting holes and silkscreen labels.
2. Export the board to Freerouting's Specctra format (carrier.dsn), run
   Freerouting (Java 25 or newer, hardware/tools/freerouting-*.jar), and
   import the routed session (carrier.ses).
3. Pour ground on both copper layers and save carrier.kicad_pcb.

Board coordinates are millimetres from the top-left corner; y grows down.
The top edge faces the display, the bottom edge holds the USB-C socket.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pcbnew

import design
from generate_schematic import (flattened_symbol, resolve_pins, schematic_value, symbol_fields,
                                symbol_pins, uid)

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
FOOTPRINTS = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", r"C:\Program Files\KiCad\10.0\share\kicad\footprints"))
BOARD_FILE = HERE / "carrier.kicad_pcb"
DSN_FILE = HERE / "carrier.dsn"
SES_FILE = HERE / "carrier.ses"

# Board size: fits behind the keypad, below the display (enclosure fit
# check). Wide enough for the Pico to stand upright between its resistor
# columns, tall enough for it to clear the top-edge connectors.
BOARD_WIDTH = 111.0
BOARD_HEIGHT = 72.0
MOUNTING_INSET = 4.0  # M3 hole centres from each edge.
EDGE_CLEARANCE = 0.5  # Ground pour keeps this far from the board edge.

# Freerouting passes; it stops early once every connection is routed.
ROUTING_PASSES = 40

# Net classes. Power nets carry up to 1 A; 0.6 mm on 1 oz copper stays cool.
NET_CLASSES = {
    "Default": {"track_width": 0.25, "via_diameter": 0.6, "via_drill": 0.3},
    "Power": {"track_width": 0.6, "via_diameter": 0.8, "via_drill": 0.4},
}
CLEARANCE = 0.2  # Well inside JLCPCB's 2-layer limits.
ROUTING_CLEARANCE = 0.21
# Freerouting narrows tracks to reach fine-pitch pads (TSSOP, SSOP).
MIN_TRACK_WIDTH = 0.15
# The schematic's nets are local labels on the root sheet, which KiCad names
# "/<label>"; the board uses the same names so "Update PCB" finds no changes.
SCHEMATIC_NET_PREFIX = "/"
POWER_NETS = ("GND", "VBUS", "VIN", "V15", "+5V", "VSYS", "LAMP_V", "LAMP1_N", "LAMP2_N")

# The layout follows the Pico's pinout. The Pico stands upright in the
# middle, USB end up: pins 1-20 (display controls and data, then keypad) run
# down its left side and face the keypad and display connectors along the
# top-left; pins 21-40 (keypad, I2C, supply sense, lamps, power) run up its
# right side and face the power section on the right. Each series resistor
# sits beside the Pico pin it serves, in a column, so every track runs
# straight across to its resistor and the buses run up the channels either
# side of the Pico without crossing each other. design.KEYPAD_GPIO is
# ordered to match.
#
# Upright also suits the airflow: the board hangs on the wall, so air drawn
# in at the box's bottom meets the Pico/sensor-board stack end on and rises
# through the gaps between the boards, whose socket rows run vertically like
# chimney walls. The sensor board's light sensor, at the end opposite the
# USB socket, faces the light coming in at the bottom. The warm parts sit to
# the right, beside the intake rather than below it.
PICO_X = 36.0
PICO_Y = BOARD_HEIGHT - 0.5 - 26.97  # courtyard centre: lower end at the bottom edge
PICO_ROW_OFFSET = 8.89  # each pin row from the Pico's centre line
PICO_PIN1_OFFSET = 23.75  # pins 1 and 40 above the courtyard centre
PICO_PIN_PITCH = 2.54
# Resistor columns, this far out from each pin row.
RESISTOR_COLUMN_OFFSET = 7.0
LEFT_COLUMN_X = PICO_X - PICO_ROW_OFFSET - RESISTOR_COLUMN_OFFSET
RIGHT_COLUMN_X = PICO_X + PICO_ROW_OFFSET + RESISTOR_COLUMN_OFFSET

# Pico pin for each GPIO (Raspberry Pi Pico 2 W datasheet pinout).
PICO_GPIO_PIN = {0: 1, 1: 2, 2: 4, 3: 5, 4: 6, 5: 7, 6: 9, 7: 10, 8: 11, 9: 12,
                 10: 14, 11: 15, 12: 16, 13: 17, 14: 19, 15: 20, 16: 21, 17: 22,
                 18: 24, 19: 25, 20: 26, 21: 27, 22: 29, 26: 31, 27: 32, 28: 34}


def pico_pin_y(pin: int) -> float:
    """Height on the board of a Pico pin: 1-20 down the left, 21-40 up the right."""
    row_index = pin - 1 if pin <= 20 else 40 - pin
    return PICO_Y - PICO_PIN1_OFFSET + row_index * PICO_PIN_PITCH


# Parts stacked at pin pitch have no room for a reference above them, so
# their reference goes beside them, on the side away from the Pico: -1 left,
# +1 right. Filled in by beside_gpio() and for the parts listed below.
SIDE_LABELS: dict[str, int] = {}
SIDE_LABEL_GAP = 2.8  # reference centre from the part's centre


def beside_gpio(gpio: int) -> tuple[float, float, float]:
    """A horizontal 0603 in the resistor column beside a GPIO's pin."""
    pin = PICO_GPIO_PIN[gpio]
    column = LEFT_COLUMN_X if pin <= 20 else RIGHT_COLUMN_X
    return (column, pico_pin_y(pin), 0)


def side_of(x: float) -> int:
    return -1 if x < PICO_X else 1


# Where each footprint goes: courtyard centre (x, y) and rotation in degrees
# (counter-clockwise, as KiCad shows it).
PLACEMENT: dict[str, tuple[float, float, float]] = {
    "U1": (PICO_X, PICO_Y, 0),
    # Top edge, under the panel's connectors (enclosure fit check): the
    # keypad header right under the keypad's own connector, then the
    # display ribbon. The spare keypad pins stand upright at the left edge,
    # outside the channel the keypad tracks run down, to keep the board
    # narrow.
    "J5": (7.0, 21.0, 0),
    "J4": (55.5, 4.5, 90),
    "J2": (82.0, 7.0, 90),
    "R6": (66.0, 14.5, 0),
    # Display series resistors beside GPIO0 and GPIO2-5; R12 holds the
    # display on while the Pico boots.
    "R11": beside_gpio(0),
    "R12": (LEFT_COLUMN_X, PICO_Y - PICO_PIN1_OFFSET - 3.3, 0),
    "R7": beside_gpio(2), "R8": beside_gpio(3), "R9": beside_gpio(4), "R10": beside_gpio(5),
    # I2C pull-up positions beside GPIO20/21.
    "R15": beside_gpio(20), "R16": beside_gpio(21),
    # Supply sense beside GPIO26.
    "R4": beside_gpio(26),
    "R5": (61.0, pico_pin_y(31), 0),
    "C6": (61.0, pico_pin_y(31) + 2.6, 0),
    # Lamp drivers beside GPIO27/28, their jumpers below.
    "Q4": (64.0, pico_pin_y(34), 0),
    "Q3": (64.0, pico_pin_y(32), 0),
    "R18": (70.0, pico_pin_y(34), 0),
    "R17": (70.0, pico_pin_y(32), 0),
    "JP1": (66.0, 58.0, 90),
    "J6": (66.0, 63.0, 90),
    # Display J2 lead and the brightness pot, top right by the display ribbon.
    "J3": (105.0, 19.0, 90),
    "U4": (94.0, 17.0, 0),
    "C7": (91.5, 22.5, 0),
    "C8": (96.5, 22.5, 0),
    "Q2": (87.0, 16.0, 0),
    "R13": (87.0, 20.0, 0),
    # Power, one column down the right edge from the 5 V regulator under the
    # display ribbon to the USB-C socket; J1 is placed by its own rule below.
    "U3": (78.0, 27.0, 0),
    "C4": (74.0, 34.0, 0),
    "C5": (82.0, 34.0, 0),
    "D1": (78.0, 38.0, 180),
    "C3": (96.0, 30.0, 0),
    "Q1": (96.0, 38.0, 0),
    "R2": (92.0, 42.5, 0),
    "R3": (100.0, 42.5, 0),
    "U2": (92.0, 52.0, 0),
    "C2": (85.0, 50.0, 0),
    "R1": (85.0, 54.0, 0),
    "C1": (103.0, 50.0, 0),
    "F1": (103.0, 55.0, 0),
    "D2": (103.0, 61.0, 0),
}
# Keypad resistors R20-R34, each beside the GPIO it protects (design.py
# numbers them in keypad-pin order).
for _index, (_pin, _gpio) in enumerate(sorted(design.KEYPAD_GPIO.items())):
    PLACEMENT[f"R{20 + _index}"] = beside_gpio(_gpio)
for _ref, (_x, _y, _rotation) in PLACEMENT.items():
    if _ref.startswith("R") and _x in (LEFT_COLUMN_X, RIGHT_COLUMN_X):
        SIDE_LABELS[_ref] = side_of(_x)
SIDE_LABELS.update({"R5": 1, "C6": 1})

# Test points in a row along the bottom between the Pico and the USB-C
# socket, in design.TEST_POINTS order (a GND loop at each end), each
# labelled with its net underneath.
TEST_POINT_X = 58.0
TEST_POINT_PITCH = 3.45
TEST_POINT_Y = 67.5
TEST_POINT_LABEL_Y = 70.2
TEST_POINT_LABEL_SIZE = 0.8  # The board's minimum silkscreen text height.
TEST_POINT_LABELS = {"PD_GOOD_N": "PDG", "+5V": "5V", "+3V3": "3V3"}
for _index, (_ref, _net, _footprint) in enumerate(design.TEST_POINTS):
    PLACEMENT[_ref] = (TEST_POINT_X + _index * TEST_POINT_PITCH, TEST_POINT_Y, 0)

# The USB-C socket's mouth sits flush with the bottom edge. Its footprint
# origin is the body centre and the body runs 3.65 mm either side.
USB_X = 93.0
USB_BODY_HALF_DEPTH = 3.65

MOUNTING_HOLES = {
    "H1": (MOUNTING_INSET, MOUNTING_INSET),
    "H2": (BOARD_WIDTH - MOUNTING_INSET, MOUNTING_INSET),
    "H3": (MOUNTING_INSET, BOARD_HEIGHT - MOUNTING_INSET),
    "H4": (BOARD_WIDTH - MOUNTING_INSET, BOARD_HEIGHT - MOUNTING_INSET),
}

SILKSCREEN = [
    # (text, x, y, size)
    ("MerlinCCU", 7.0, 50.0, 1.0),
    ("carrier", 7.0, 51.8, 1.0),
    ("DISPLAY J1", 79.5, 13.0, 1.0),
    ("DISPLAY J2", 105.0, 27.5, 1.0),
    ("KEYPAD", 55.5, 9.0, 1.0),
    ("KEYPAD", 7.0, 33.6, 0.8),
    ("SPARE", 7.0, 35.0, 0.8),
    ("LAMPS", 76.5, 57.5, 1.0),
    ("1-2 5V  2-3 15V", 77.5, 59.5, 0.8),
    ("USB-C PD 27W+", 93.0, 59.0, 1.0),
]
SILKSCREEN += [(TEST_POINT_LABELS.get(_net, _net), TEST_POINT_X + _index * TEST_POINT_PITCH,
                TEST_POINT_LABEL_Y, TEST_POINT_LABEL_SIZE)
               for _index, (_ref, _net, _footprint) in enumerate(design.TEST_POINTS)]


def mm(value: float) -> int:
    return pcbnew.FromMM(value)


def point(x: float, y: float) -> pcbnew.VECTOR2I:
    return pcbnew.VECTOR2I(mm(x), mm(y))


def apply_rules(board: pcbnew.BOARD, clearance: float) -> None:
    """Set the net classes and minimum sizes; SaveBoard stores them in carrier.kicad_pro.

    Freerouting rounds to the micrometre and can land a hair inside the
    clearance it was given, so routing uses ROUTING_CLEARANCE and the saved
    board is checked against CLEARANCE.
    """
    settings = board.GetDesignSettings()
    settings.m_TrackMinWidth = mm(MIN_TRACK_WIDTH)
    net_settings = settings.m_NetSettings
    for name, rules in NET_CLASSES.items():
        if name == "Default":
            netclass = net_settings.GetDefaultNetclass()
        elif net_settings.HasNetclass(name):
            netclass = net_settings.GetNetClassByName(name)
        else:
            netclass = pcbnew.NETCLASS(name)
            netclass.thisown = False  # The board's net settings own it now.
            net_settings.SetNetclass(name, netclass)
        netclass.SetTrackWidth(mm(rules["track_width"]))
        netclass.SetClearance(mm(clearance))
        netclass.SetViaDiameter(mm(rules["via_diameter"]))
        netclass.SetViaDrill(mm(rules["via_drill"]))
    for net in POWER_NETS:
        net_settings.SetNetclassPatternAssignment(SCHEMATIC_NET_PREFIX + net, "Power")
    net_settings.RecomputeEffectiveNetclasses()
    board.SynchronizeNetsAndNetClasses(True)


def load_footprint(part: design.Part) -> pcbnew.FOOTPRINT:
    lib, name = part.footprint.split(":")
    footprint = pcbnew.FootprintLoad(str(FOOTPRINTS / f"{lib}.pretty"), name)
    if footprint is None:
        raise FileNotFoundError(part.footprint)
    return footprint


def courtyard_centre(footprint: pcbnew.FOOTPRINT) -> tuple[int, int]:
    footprint.BuildCourtyardCaches()
    outline = footprint.GetCourtyard(pcbnew.F_Cu)
    box = outline.BBox() if not outline.IsEmpty() else footprint.GetBoundingBox(False)
    return box.Centre().x, box.Centre().y


def place(footprint: pcbnew.FOOTPRINT, x: float, y: float, rotation: float) -> None:
    """Rotate the footprint, then move it so its courtyard centre lands on (x, y)."""
    footprint.SetOrientationDegrees(rotation)
    footprint.SetPosition(pcbnew.VECTOR2I(0, 0))
    cx, cy = courtyard_centre(footprint)
    footprint.SetPosition(pcbnew.VECTOR2I(mm(x) - cx, mm(y) - cy))


def add_footprints(board: pcbnew.BOARD) -> None:
    nets: dict[str, pcbnew.NETINFO_ITEM] = {}

    def net(name: str) -> pcbnew.NETINFO_ITEM:
        if name not in nets:
            nets[name] = pcbnew.NETINFO_ITEM(board, name)
            board.Add(nets[name])
        return nets[name]

    for part in design.PARTS:
        if not part.footprint:
            continue
        footprint = load_footprint(part)
        footprint.SetFPID(pcbnew.LIB_ID(*part.footprint.split(":")))
        footprint.SetReference(part.ref)
        footprint.SetValue(schematic_value(part))
        footprint.SetPath(pcbnew.KIID_PATH(f"/{uid('symbol', part.ref)}"))
        if part.dnp:
            footprint.SetDNP(True)
        symbol = flattened_symbol(part.lib_id)
        for name, value in symbol_fields(part, symbol).items():
            footprint.SetField(name, value)
            footprint.GetField(name).SetVisible(False)
        pins = symbol_pins(symbol)
        pad_nets = {number: SCHEMATIC_NET_PREFIX + name
                    for number, name in resolve_pins(part, pins).items()}
        for pin in pins:
            if pin["name"] in part.no_connect or pin["number"] in part.no_connect:
                # KiCad's netlist gives each no-connect pin a net of its own.
                pad_nets[pin["number"]] = (
                    f"unconnected-({part.ref}-{pin['name']}-Pad{pin['number']})")
        for pad in footprint.Pads():
            if pad.GetNumber() in pad_nets:
                pad.SetNet(net(pad_nets[pad.GetNumber()]))
        board.Add(footprint)

        if part.ref in MOUNTING_HOLES:
            footprint.SetPosition(point(*MOUNTING_HOLES[part.ref]))
            footprint.Reference().SetVisible(False)
        elif part.ref == "J1":
            footprint.SetPosition(point(USB_X, BOARD_HEIGHT - USB_BODY_HALF_DEPTH))
        elif part.ref in PLACEMENT:
            place(footprint, *PLACEMENT[part.ref])
            if part.ref in SIDE_LABELS:
                centre = footprint.GetPosition()
                reference = footprint.Reference()
                reference.SetTextAngleDegrees(0)
                reference.SetPosition(pcbnew.VECTOR2I(
                    centre.x + mm(SIDE_LABELS[part.ref] * SIDE_LABEL_GAP), centre.y))
            if part.lib_id.startswith(design.BARE_FOOTPRINT_SYMBOLS):
                # Labelled by net in the silkscreen instead.
                footprint.Reference().SetVisible(False)
                footprint.Value().SetVisible(False)
        else:
            raise KeyError(f"{part.ref} has no placement")


def add_outline(board: pcbnew.BOARD) -> None:
    corners = [(0, 0), (BOARD_WIDTH, 0), (BOARD_WIDTH, BOARD_HEIGHT), (0, BOARD_HEIGHT)]
    for start, end in zip(corners, corners[1:] + corners[:1]):
        line = pcbnew.PCB_SHAPE(board)
        line.SetShape(pcbnew.SHAPE_T_SEGMENT)
        line.SetLayer(pcbnew.Edge_Cuts)
        line.SetWidth(mm(0.1))
        line.SetStart(point(*start))
        line.SetEnd(point(*end))
        board.Add(line)


def add_silkscreen(board: pcbnew.BOARD) -> None:
    for text, x, y, size in SILKSCREEN:
        item = pcbnew.PCB_TEXT(board)
        item.SetText(text)
        item.SetLayer(pcbnew.F_SilkS)
        item.SetPosition(point(x, y))
        item.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
        item.SetTextThickness(mm(size * 0.15))
        board.Add(item)


def add_edge_keepouts(board: pcbnew.BOARD) -> None:
    """Keep tracks and vias EDGE_CLEARANCE from the board edge.

    Freerouting only knows its own clearance to the outline, which is less
    than the edge clearance DRC checks, so a strip along each edge is made
    a rule area that it routes around. The ground pour may still fill it up
    to its own inset.
    """
    strips = ((0.0, 0.0, BOARD_WIDTH, EDGE_CLEARANCE),
              (0.0, BOARD_HEIGHT - EDGE_CLEARANCE, BOARD_WIDTH, BOARD_HEIGHT),
              (0.0, 0.0, EDGE_CLEARANCE, BOARD_HEIGHT),
              (BOARD_WIDTH - EDGE_CLEARANCE, 0.0, BOARD_WIDTH, BOARD_HEIGHT))
    layers = pcbnew.LSET()
    layers.AddLayer(pcbnew.F_Cu)
    layers.AddLayer(pcbnew.B_Cu)
    for x0, y0, x1, y1 in strips:
        zone = pcbnew.ZONE(board)
        zone.SetIsRuleArea(True)
        zone.SetLayerSet(layers)
        zone.SetDoNotAllowTracks(True)
        zone.SetDoNotAllowVias(True)
        zone.SetDoNotAllowPads(False)
        zone.SetDoNotAllowFootprints(False)
        zone.SetDoNotAllowZoneFills(False)
        outline = zone.Outline()
        outline.NewOutline()
        for x, y in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
            outline.Append(mm(x), mm(y))
        board.Add(zone)


def add_ground_pours(board: pcbnew.BOARD) -> None:
    ground = board.FindNet(SCHEMATIC_NET_PREFIX + "GND")
    inset = EDGE_CLEARANCE
    for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
        zone = pcbnew.ZONE(board)
        zone.SetLayer(layer)
        zone.SetNet(ground)
        zone.SetMinThickness(mm(0.25))
        zone.SetLocalClearance(mm(0.3))
        zone.SetThermalReliefGap(mm(0.5))
        zone.SetThermalReliefSpokeWidth(mm(0.5))
        # Thermal spokes on through-hole pads so they solder; SMD pads join solid.
        zone.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)
        outline = zone.Outline()
        outline.NewOutline()
        for x, y in ((inset, inset), (BOARD_WIDTH - inset, inset),
                     (BOARD_WIDTH - inset, BOARD_HEIGHT - inset), (inset, BOARD_HEIGHT - inset)):
            outline.Append(mm(x), mm(y))
        board.Add(zone)
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())


def widen_neckdowns(board: pcbnew.BOARD) -> None:
    """Freerouting sometimes necks a track to 0.125 mm at a crowded pad.

    That is under JLCPCB's 0.127 mm minimum, so widen such stubs to
    MIN_TRACK_WIDTH; the DRC run afterwards confirms they still clear.
    """
    for track in board.GetTracks():
        if track.GetClass() == "PCB_TRACK" and track.GetWidth() < mm(MIN_TRACK_WIDTH):
            track.SetWidth(mm(MIN_TRACK_WIDTH))


def find_java() -> str:
    """Freerouting 2.6 needs Java 25; prefer an Adoptium 25 install over PATH."""
    adoptium = Path(r"C:\Program Files\Eclipse Adoptium")
    for home in sorted(adoptium.glob("jre-2[5-9]*")) + sorted(adoptium.glob("jdk-2[5-9]*")):
        java = home / "bin" / "java.exe"
        if java.exists():
            return str(java)
    found = shutil.which("java")
    if not found:
        raise FileNotFoundError("Java 25 or newer is needed to run Freerouting")
    return found


def route() -> None:
    jars = sorted(TOOLS.glob("freerouting-*.jar"))
    if not jars:
        raise FileNotFoundError(f"put freerouting-<version>.jar in {TOOLS}")
    SES_FILE.unlink(missing_ok=True)
    subprocess.run([find_java(), "-jar", str(jars[-1]), "-de", str(DSN_FILE), "-do", str(SES_FILE),
                    "-mp", str(ROUTING_PASSES), "--gui.enabled=false"], check=True)
    if not SES_FILE.exists():
        raise RuntimeError("Freerouting did not write a session file")


def main() -> int:
    board = pcbnew.BOARD()
    add_footprints(board)
    add_outline(board)
    add_edge_keepouts(board)
    add_silkscreen(board)
    if "--place-only" not in sys.argv:
        apply_rules(board, ROUTING_CLEARANCE)
        if not pcbnew.ExportSpecctraDSN(board, str(DSN_FILE)):
            raise RuntimeError("DSN export failed")
        if "--reuse-routes" not in sys.argv:
            route()
        if not pcbnew.ImportSpecctraSES(board, str(SES_FILE)):
            raise RuntimeError("SES import failed")
        widen_neckdowns(board)
    apply_rules(board, CLEARANCE)
    pcbnew.SaveBoard(str(BOARD_FILE), board)

    # The zone filler needs a board loaded from disk (it crashes on one built
    # in memory), so pour the ground planes on a reloaded copy.
    board = pcbnew.LoadBoard(str(BOARD_FILE))
    add_ground_pours(board)
    pcbnew.SaveBoard(str(BOARD_FILE), board)
    print(f"wrote {BOARD_FILE.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

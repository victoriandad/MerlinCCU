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
# check). Wide enough for the Pico to stand upright beside the connectors.
BOARD_WIDTH = 115.0
BOARD_HEIGHT = 70.0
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

# Where each footprint goes: courtyard centre (x, y) and rotation in degrees
# (counter-clockwise, as KiCad shows it).
PLACEMENT: dict[str, tuple[float, float, float]] = {
    # Pico upright at the left, USB end up. The board hangs on the wall, so
    # air drawn in at the box's bottom meets the Pico/sensor-board stack end
    # on and rises through the gaps between the boards, whose socket rows now
    # run vertically like chimney walls. The sensor board's light sensor is
    # at the end opposite the USB socket, so it faces the light coming in at
    # the bottom too. Pins 1-20 run down the left side, 21-40 up the right.
    "U1": (20.0, 42.5, 0),
    "R15": (37.0, 30.0, 0),
    "R16": (37.0, 33.0, 0),
    # Keypad ribbon, top middle: the keypad's own connector sits just above
    # this edge when the board is fitted behind the panel (enclosure fit
    # check), so the ribbon drops straight onto it.
    "J4": (57.5, 4.5, 90),
    # Display J1 ribbon, top right, under the display's connectors.
    "J2": (88.0, 7.0, 90),
    "R7": (78.0, 16.0, 90), "R8": (81.2, 16.0, 90), "R9": (84.4, 16.0, 90),
    "R10": (87.6, 16.0, 90), "R6": (90.8, 16.0, 90), "R11": (94.0, 16.0, 90),
    "R12": (97.2, 16.0, 90),
    # Display J2 lead, brightness and low power, top left above the Pico.
    "J3": (20.0, 5.5, 0),
    "Q2": (29.5, 6.0, 0),
    "R13": (29.5, 10.5, 0),
    "U4": (39.5, 6.0, 0),
    "C7": (37.0, 11.5, 0),
    "C8": (42.0, 11.5, 0),
    # Lamp drivers, middle, right of the Pico.
    "JP1": (44.0, 38.0, 90),
    "J6": (44.0, 43.0, 90),
    "Q3": (55.0, 38.0, 0),
    "Q4": (61.0, 38.0, 0),
    "R17": (55.0, 42.5, 0),
    "R18": (61.0, 42.5, 0),
    # 5 V regulator, 15 V switch, supply sense, right: the warm parts sit
    # beside and above the Pico's air intake, never below it.
    "U3": (93.0, 28.0, 0),
    "C4": (89.0, 35.0, 0),
    "C5": (97.0, 35.0, 0),
    "D1": (93.0, 39.0, 180),
    "C3": (107.0, 28.0, 0),
    "Q1": (107.0, 36.0, 0),
    "R2": (104.0, 40.5, 0),
    "R3": (110.0, 40.5, 0),
    "R4": (83.0, 50.0, 0),
    "R5": (83.0, 53.0, 0),
    "C6": (83.0, 56.0, 0),
    # Power in, bottom right; J1 is placed by its own rule below.
    "U2": (95.0, 50.0, 0),
    "C2": (89.0, 48.0, 0),
    "R1": (89.0, 52.0, 0),
    "C1": (105.0, 50.0, 0),
    "F1": (105.0, 54.5, 0),
    "D2": (105.0, 60.5, 0),
    # Keypad spare pins, bottom middle.
    "J5": (57.0, 63.0, 90),
}
# Keypad resistors R20-R34 in two rows between the keypad header and the
# test points, centred under J4.
KEYPAD_RESISTOR_X = 46.3
KEYPAD_RESISTOR_PITCH = 3.2
KEYPAD_RESISTOR_ROWS = (12.5, 16.5)
KEYPAD_RESISTORS_PER_ROW = 8
for _index in range(15):
    _row, _column = divmod(_index, KEYPAD_RESISTORS_PER_ROW)
    PLACEMENT[f"R{20 + _index}"] = (KEYPAD_RESISTOR_X + _column * KEYPAD_RESISTOR_PITCH,
                                    KEYPAD_RESISTOR_ROWS[_row], 90)

# Test points in a row below the keypad resistors, in design.TEST_POINTS
# order (a GND loop at each end), each labelled with its net underneath.
TEST_POINT_X = 40.0
TEST_POINT_PITCH = 4.0
TEST_POINT_Y = 23.0
TEST_POINT_LABEL_Y = 25.8
TEST_POINT_LABEL_SIZE = 0.8  # The board's minimum silkscreen text height.
TEST_POINT_LABELS = {"PD_GOOD_N": "PDG", "+5V": "5V", "+3V3": "3V3"}
for _index, (_ref, _net, _footprint) in enumerate(design.TEST_POINTS):
    PLACEMENT[_ref] = (TEST_POINT_X + _index * TEST_POINT_PITCH, TEST_POINT_Y, 0)

# The USB-C socket's mouth sits flush with the bottom edge. Its footprint
# origin is the body centre and the body runs 3.65 mm either side.
USB_X = 95.0
USB_BODY_HALF_DEPTH = 3.65

MOUNTING_HOLES = {
    "H1": (MOUNTING_INSET, MOUNTING_INSET),
    "H2": (BOARD_WIDTH - MOUNTING_INSET, MOUNTING_INSET),
    "H3": (MOUNTING_INSET, BOARD_HEIGHT - MOUNTING_INSET),
    "H4": (BOARD_WIDTH - MOUNTING_INSET, BOARD_HEIGHT - MOUNTING_INSET),
}

SILKSCREEN = [
    # (text, x, y, size)
    ("MerlinCCU carrier", 57.0, 68.0, 1.2),
    ("DISPLAY J1", 88.0, 13.0, 1.0),
    ("DISPLAY J2", 20.0, 9.8, 1.0),
    ("KEYPAD", 57.5, 9.0, 1.0),
    ("KEYPAD SPARE", 57.0, 58.5, 1.0),
    ("LAMPS", 44.0, 47.0, 1.0),
    ("1-2 5V  2-3 15V", 44.0, 48.8, 0.8),
    ("USB-C PD 27W+", 95.0, 59.5, 1.0),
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

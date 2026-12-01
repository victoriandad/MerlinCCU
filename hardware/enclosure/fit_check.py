"""Place the carrier behind the panel and check it fits.

Run with FreeCAD's command-line Python after carrier_mockup.py:

    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" fit_check.py

Coordinates are as seen from behind the panel, in mm: x from the panel's
left edge, y down from its top edge, z back from its front face towards
the wall. The carrier's component side faces the wall, so KiCad's top view
of it is this rear view and it needs no rotation.

The panel's back is modelled as blocks, measured from photographs taken on
2026-11-30 (reference/photos/enclosure-2026-11-30, not committed) and
accurate to a few millimetres. Each block is named below.

Writes:
- fit-check.step: panel, display, keypad and carrier together.
- mount-plate.stl: a test print that rests on the keypad's back and holds
  the carrier mock-up on standoffs at its planned position.
- fit-check.png: rear and side views.
and prints the clearances and the box depth.
"""

from __future__ import annotations

import json
from pathlib import Path

import FreeCAD
import matplotlib
import Mesh
import Part

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.patches import Rectangle  # noqa: E402

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build"

# Panel (bezel), photos 66, 67, 69, 70.
PANEL_WIDTH = 144.0
PANEL_HEIGHT = 251.0
PANEL_THICKNESS = 16.0
# The display's metal chassis and its high-voltage board, photos 69, 71:
# the chassis walls end 43 mm behind the front face, parts on the board
# reach about 47 mm.
DISPLAY = (5.0, 7.0, 139.0, 152.0, PANEL_THICKNESS, 47.0)  # x0, y0, x1, y1, z0, z1
# The keypad's back plate, below the display, photos 70, 71.
KEYPAD = (5.0, 152.0, 139.0, 248.0, PANEL_THICKNESS, 20.0)
# The keypad's 30-way connector near the top of its back, with room for
# the mated socket and its ribbon to turn, photo 71.
KEYPAD_PLUG = (58.0, 157.0, 86.0, 173.0, 20.0, 32.0)
# Display connectors on the high-voltage board, photo 71: J1 is the
# 16-way header the carrier's J2 ribbon reaches, J2 the 4-way brightness
# header the carrier's J3 lead reaches.
DISPLAY_J1 = (101.0, 71.0, 111.0, 101.0)
DISPLAY_J2 = (104.0, 53.0, 109.0, 66.0)

# Where the carrier goes: centred across the keypad, its bottom edge (the
# USB-C socket's mouth) against the inside of the box's bottom wall so a
# plug reaches it through the wall.
BOX_WALL = 3.0
CARRIER_WIDTH = 100.0
CARRIER_HEIGHT = 70.0
CARRIER_X = (PANEL_WIDTH - CARRIER_WIDTH) / 2.0
CARRIER_Y = PANEL_HEIGHT - BOX_WALL - CARRIER_HEIGHT
# Standoffs lift the board clear of its own pins, and of the keypad plug
# if the board ends up over it.
PIN_CLEARANCE = 2.0
MOUNTING_INSET = 4.0

# Test-print mount plate.
PLATE_THICKNESS = 2.0
STANDOFF_DIAMETER = 6.0
STANDOFF_HOLE = 2.5  # M3 self-tapping into the print.

# Room to leave behind the tallest part for air and the box's back wall.
REAR_CLEARANCE = 3.0


def box(x0: float, y0: float, x1: float, y1: float, z0: float, z1: float) -> Part.Shape:
    """A box in rear-view coordinates (y down)."""
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, FreeCAD.Vector(x0, -y1, z0))


def carrier_holes() -> list[tuple[float, float]]:
    return [(CARRIER_X + x, CARRIER_Y + y)
            for x in (MOUNTING_INSET, CARRIER_WIDTH - MOUNTING_INSET)
            for y in (MOUNTING_INSET, CARRIER_HEIGHT - MOUNTING_INSET)]


def standoff_height(pins_below: float) -> float:
    """Shortest standoff that clears the pins and, if under the board, the keypad plug."""
    height = pins_below + PIN_CLEARANCE
    plug_y0, plug_y1 = KEYPAD_PLUG[1], KEYPAD_PLUG[3]
    if plug_y1 > CARRIER_Y and plug_y0 < CARRIER_Y + CARRIER_HEIGHT:
        height = max(height, KEYPAD_PLUG[5] - KEYPAD[5])
    return float(round(height + 0.49))


def mount_plate(carrier_z: float) -> Part.Shape:
    """A plate over the keypad's back with the carrier's standoffs on it.

    A window lets the keypad plug through. Printed flat, it rests on the
    keypad and the carrier mock-up screws onto it.
    """
    x0, y0, x1, y1, _, z = KEYPAD
    plate = box(x0, y0, x1, y1, z, z + PLATE_THICKNESS)
    px0, py0, px1, py1, _, _ = KEYPAD_PLUG
    plate = plate.cut(box(px0, py0, px1, py1, z, z + PLATE_THICKNESS))
    for x, y in carrier_holes():
        post = Part.makeCylinder(STANDOFF_DIAMETER / 2.0, carrier_z - z,
                                 FreeCAD.Vector(x, -y, z))
        hole = Part.makeCylinder(STANDOFF_HOLE / 2.0, carrier_z - z,
                                 FreeCAD.Vector(x, -y, z))
        plate = plate.fuse(post).cut(hole)
    return plate.removeSplitter()


def main() -> None:
    carrier = json.loads((BUILD / "carrier-blocks.json").read_text(encoding="utf-8"))
    standoff = standoff_height(carrier["pins_below"])
    carrier_z = KEYPAD[5] + standoff  # the board's underside
    board_top = carrier_z + carrier["thickness"]
    blocks = {ref: (CARRIER_X + x0, CARRIER_Y + y0, CARRIER_X + x1, CARRIER_Y + y1,
                    board_top, board_top + height)
              for ref, (x0, y0, x1, y1, height) in carrier["blocks"].items()}

    # Clearances.
    pins_clear = standoff - carrier["pins_below"]
    display_gap = CARRIER_Y - DISPLAY[3]
    plug_gap = CARRIER_Y - KEYPAD_PLUG[3]
    tallest = max(b[5] for b in blocks.values())
    depth = max(tallest, DISPLAY[5]) + REAR_CLEARANCE
    print(f"Carrier at x {CARRIER_X:.0f}-{CARRIER_X + CARRIER_WIDTH:.0f},"
          f" y {CARRIER_Y:.0f}-{CARRIER_Y + CARRIER_HEIGHT:.0f} mm;"
          f" board {carrier_z:.0f}-{board_top:.1f} mm behind the front face.")
    print(f"Standoffs {standoff:.0f} mm above the keypad; pins clear by {pins_clear:.1f} mm.")
    print(f"Gap to display chassis: {display_gap:.0f} mm; to keypad plug: {plug_gap:.0f} mm.")
    print(f"Tallest part reaches {tallest:.1f} mm; display {DISPLAY[5]:.0f} mm.")
    print(f"Box depth behind the panel's front face: {depth:.0f} mm"
          f" ({depth - PANEL_THICKNESS:.0f} mm behind the bezel).")

    # 3D: panel parts plus the carrier mock-up moved into place.
    shapes = [box(0, 0, PANEL_WIDTH, PANEL_HEIGHT, 0, PANEL_THICKNESS),
              box(*DISPLAY), box(*KEYPAD), box(*KEYPAD_PLUG)]
    mockup = Part.read(str(HERE / "carrier-mockup.step"))
    mockup.translate(FreeCAD.Vector(CARRIER_X, -CARRIER_Y, carrier_z))
    plate = mount_plate(carrier_z)
    Part.makeCompound(shapes + [mockup, plate]).exportStep(str(HERE / "fit-check.step"))
    mesh = Mesh.Mesh()
    mesh.addFacets(plate.tessellate(0.05))
    mesh.write(str(HERE / "mount-plate.stl"))

    draw(blocks, carrier_z, board_top)


def draw(blocks: dict, carrier_z: float, board_top: float) -> None:
    """Rear view and side view, each part as its outline."""
    figure, (rear, side) = plt.subplots(1, 2, figsize=(11, 9),
                                        gridspec_kw={"width_ratios": [PANEL_WIDTH, 80]})
    panel_style = {"facecolor": "#d8d8d8", "edgecolor": "#555555"}
    rear.add_patch(Rectangle((0, 0), PANEL_WIDTH, PANEL_HEIGHT, **panel_style))
    for (x0, y0, x1, y1, *_), colour, label in (
            (DISPLAY, "#b9c7d9", "display chassis"), (KEYPAD, "#c9c0b0", "keypad back"),
            (KEYPAD_PLUG, "#e0a060", "keypad plug")):
        rear.add_patch(Rectangle((x0, y0), x1 - x0, y1 - y0, facecolor=colour,
                                 edgecolor="#555555", label=label))
    for (x0, y0, x1, y1), label in ((DISPLAY_J1, "J1"), (DISPLAY_J2, "J2")):
        rear.add_patch(Rectangle((x0, y0), x1 - x0, y1 - y0, facecolor="#333333"))
        rear.annotate(f"display {label}", (x0, y0), xytext=(-62, 0),
                      textcoords="offset points", fontsize=8)
    rear.add_patch(Rectangle((CARRIER_X, CARRIER_Y), CARRIER_WIDTH, CARRIER_HEIGHT,
                             facecolor="#4f9a5a", edgecolor="#1f4f2a", alpha=0.85, label="carrier"))
    for ref, (x0, y0, x1, y1, _, _) in blocks.items():
        rear.add_patch(Rectangle((x0, y0), x1 - x0, y1 - y0, fill=False, edgecolor="#103010"))
        if ref in ("U1", "J2", "J3", "J4", "J1", "U3"):
            rear.text((x0 + x1) / 2, (y0 + y1) / 2, ref, ha="center", va="center", fontsize=7)
    rear.set_xlim(-5, PANEL_WIDTH + 5)
    rear.set_ylim(PANEL_HEIGHT + 5, -5)
    rear.set_aspect("equal")
    rear.set_title("From behind (mm)")
    rear.legend(loc="upper left", fontsize=7)

    side.add_patch(Rectangle((0, 0), PANEL_THICKNESS, PANEL_HEIGHT, **panel_style))
    for x0, y0, x1, y1, z0, z1 in (DISPLAY, KEYPAD, KEYPAD_PLUG):
        side.add_patch(Rectangle((z0, y0), z1 - z0, y1 - y0, facecolor="#c9c0b0",
                                 edgecolor="#555555"))
    side.add_patch(Rectangle((carrier_z, CARRIER_Y), board_top - carrier_z, CARRIER_HEIGHT,
                             facecolor="#4f9a5a"))
    for x0, y0, x1, y1, z0, z1 in blocks.values():
        side.add_patch(Rectangle((z0, y0), z1 - z0, y1 - y0, facecolor="#7fc28a",
                                 edgecolor="#1f4f2a", alpha=0.6))
    side.set_xlim(-2, 75)
    side.set_ylim(PANEL_HEIGHT + 5, -5)
    side.set_aspect("equal")
    side.set_title("From the side: front face left")
    side.set_xlabel("depth behind the front face (mm)")
    figure.tight_layout()
    figure.savefig(HERE / "fit-check.png", dpi=100)


main()

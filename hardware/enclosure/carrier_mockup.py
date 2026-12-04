"""Build a printable stand-in for the populated carrier board.

Run with FreeCAD's command-line Python after export_carrier.py:

    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" carrier_mockup.py

The mock-up is the real board outline and mounting holes with one solid
block per part, as tall as the part's 3D model, plus blocks for what the
models leave out: the Pico and sensor-board stack, the cable plugs and
their bend room, and the two parts KiCad has no model for. It is meant to
be printed and held against the panel, so every block is a plain box: it
shows the space a part claims, not its shape.

Writes into the committed files beside this script:
- carrier-mockup.stl: to print, board side down.
- carrier-mockup.step: the same, for the enclosure model.
and build/carrier-blocks.json for fit_check.py, and prints the heights that
set the box depth.
"""

from __future__ import annotations

import json
from pathlib import Path

import FreeCAD
import Mesh
import Part

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build"

# The board's size and hole positions come from carrier-parts.json.
MOUNTING_HOLE_DIAMETER = 3.2  # M3 clearance.

# Below this height a part is left off the print: it cannot clash with
# anything and would only slow printing.
MIN_PRINTED_HEIGHT = 1.2

# Heights above the board's top face, mm, for space the 3D models do not
# show. The Pico stack is the carrier's sockets (8.5) plus the sensor board
# and Pico as photographed on 2026-11-30: the Pico's tallest part stands
# about 17 mm above the sensor board, which is 1.6 mm thick. The Pico
# itself is 51 x 21 mm, inside the socket courtyard.
PICO_STACK_HEIGHT = 27.0
# A mated plug and the room its cable needs to bend away, above the top of
# the header it plugs into.
CABLE_ALLOWANCE = {
    "J2": 12.0,  # 16-way IDC ribbon plug: plug body plus ribbon fold.
    "J3": 10.0,  # JST XH 4-way housing plus wire bend.
    "J4": 8.0,   # 1.27 mm IDC socket plus 0.635 mm ribbon fold.
}
# Heights of parts with no KiCad 3D model; their block is their courtyard.
UNMODELLED_HEIGHT = {
    "J1": 3.26,  # HRO TYPE-C-31-M-12 body.
    "F1": 1.1,   # 1812 polyfuse, at most.
}


def box(x0: float, y0: float, x1: float, y1: float, z0: float, z1: float) -> Part.Shape:
    """A box in board coordinates (KiCad: y down), z up from the board's back."""
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, FreeCAD.Vector(x0, -y1, z0))


def board_slab(data: dict) -> Part.Shape:
    thickness = data["thickness"]
    slab = box(0.0, 0.0, data["width"], data["height"], 0.0, thickness)
    for x, y in data["holes"]:
        hole = Part.makeCylinder(MOUNTING_HOLE_DIAMETER / 2.0, thickness,
                                 FreeCAD.Vector(x, -y, 0.0))
        slab = slab.cut(hole)
    return slab


def part_heights(step: Part.Shape, data: dict) -> tuple[dict, float]:
    """Height of each part's model above the board, and the deepest pin below it.

    Each solid in the STEP is given to the part whose courtyard holds the
    centre of the solid's footprint on the board.
    """
    heights: dict[str, float] = {}
    deepest = 0.0
    for solid in step.Solids:
        bounds = solid.BoundBox
        if bounds.XLength > data["width"] - 1.0 and bounds.YLength > data["height"] - 1.0:
            continue  # the board itself
        deepest = max(deepest, -bounds.ZMin)
        x, y = bounds.Center.x, -bounds.Center.y
        for ref, (x0, y0, x1, y1) in data["parts"].items():
            if x0 <= x <= x1 and y0 <= y <= y1:
                heights[ref] = max(heights.get(ref, 0.0), bounds.ZMax - data["thickness"])
                break
    return heights, deepest


def main() -> None:
    data = json.loads((BUILD / "carrier-parts.json").read_text(encoding="utf-8"))
    thickness = data["thickness"]
    parts = data["parts"]
    step = Part.read(str(BUILD / "carrier.step"))
    heights, deepest = part_heights(step, data)

    heights["U1"] = PICO_STACK_HEIGHT
    for ref, allowance in CABLE_ALLOWANCE.items():
        heights[ref] = heights[ref] + allowance
    heights.update(UNMODELLED_HEIGHT)
    blocks = {ref: (*parts[ref], height) for ref, height in heights.items()}

    mockup = board_slab(data)
    for ref, (x0, y0, x1, y1, height) in sorted(blocks.items()):
        if height < MIN_PRINTED_HEIGHT:
            continue
        # Clip to the board so the USB-C mouth and courtyard margins do not
        # overhang the print.
        x0, x1 = max(x0, 0.0), min(x1, data["width"])
        y0, y1 = max(y0, 0.0), min(y1, data["height"])
        mockup = mockup.fuse(box(x0, y0, x1, y1, thickness, thickness + height))
    mockup = mockup.removeSplitter()

    mockup.exportStep(str(HERE / "carrier-mockup.step"))
    printed = {ref: block for ref, block in blocks.items() if block[4] >= MIN_PRINTED_HEIGHT}
    (BUILD / "carrier-blocks.json").write_text(
        json.dumps({"width": data["width"], "height": data["height"], "holes": data["holes"],
                    "thickness": thickness, "pins_below": deepest, "blocks": printed}, indent=1),
        encoding="utf-8")
    mesh = Mesh.Mesh()
    mesh.addFacets(mockup.tessellate(0.05))
    mesh.write(str(HERE / "carrier-mockup.stl"))

    print("Height above the board's top face (mm):")
    for ref, (*_, height) in sorted(blocks.items(), key=lambda b: -b[1][4]):
        if height >= MIN_PRINTED_HEIGHT:
            print(f"  {ref:4s} {height:5.1f}")
    tallest = max(b[4] for b in blocks.values())
    print(f"Board {thickness} mm; pins reach {deepest:.1f} mm below it.")
    print(f"Space needed: {deepest:.1f} below + {thickness} board + {tallest:.1f} above"
          f" = {deepest + thickness + tallest:.1f} mm")


main()

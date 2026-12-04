"""Print the box's rim alone, to test its fit against the panel quickly.

Run with FreeCAD's command-line Python:

    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" gasket.py

The rim is where the box meets the panel's back, so a thin frame of the
panel's outline, as wide as the box wall, shows how well the outline and
the edge recesses match, and whether the wall clears the display chassis,
in a short print rather than the whole box.

The panel is 251 mm tall and the bed 220 mm, so the frame is printed in
two halves joined by a half-lap across the middle. The lower half is
written upside down so both print with their lap on the bed.

Writes gasket-top.stl, gasket-bottom.stl and gasket.png.
Coordinates are as seen from behind the panel: x from its left edge,
y down from its top edge, in mm.
"""

from __future__ import annotations

from pathlib import Path

import FreeCAD
import matplotlib
import Mesh
import Part

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

HERE = Path(__file__).resolve().parent

# Panel outline, from the 2026-11-30 photographs (66, 67), to a few mm.
PANEL_WIDTH = 144.0
PANEL_HEIGHT = 251.0
CORNER_RADIUS = 3.0
# Six U-shaped recesses, three down each side edge: their centres' distance
# down from the top, their radius and how far they cut in.
RECESS_CENTRES = (29.0, 139.0, 224.0)
RECESS_RADIUS = 4.75
RECESS_DEPTH = 5.0

# The rim: as wide as the box wall, which must stay outside the display
# chassis 5 mm in from each side edge (fit_check.py).
RIM_WIDTH = 4.0
THICKNESS = 3.0

# Half-lap joint between the two printed halves.
SPLIT_Y = PANEL_HEIGHT / 2.0
LAP_LENGTH = 10.0


def rounded_rectangle(x0: float, y0: float, x1: float, y1: float, radius: float,
                      height: float) -> Part.Shape:
    """A plate with rounded corners, in rear-view coordinates (y down)."""
    core = Part.makeBox(x1 - x0 - 2 * radius, y1 - y0, height,
                        FreeCAD.Vector(x0 + radius, -y1, 0))
    core = core.fuse(Part.makeBox(x1 - x0, y1 - y0 - 2 * radius, height,
                                  FreeCAD.Vector(x0, -y1 + radius, 0)))
    for x in (x0 + radius, x1 - radius):
        for y in (y0 + radius, y1 - radius):
            core = core.fuse(Part.makeCylinder(radius, height, FreeCAD.Vector(x, -y, 0)))
    return core.removeSplitter()


def frame() -> Part.Shape:
    outer = rounded_rectangle(0, 0, PANEL_WIDTH, PANEL_HEIGHT, CORNER_RADIUS, THICKNESS)
    inner = Part.makeBox(PANEL_WIDTH - 2 * RIM_WIDTH, PANEL_HEIGHT - 2 * RIM_WIDTH, THICKNESS,
                         FreeCAD.Vector(RIM_WIDTH, -(PANEL_HEIGHT - RIM_WIDTH), 0))
    shape = outer.cut(inner)
    # The wall follows the outline round each recess, so the rim curves
    # inwards there and stays whole.
    centre_inset = RECESS_DEPTH - RECESS_RADIUS  # centre's distance in from the edge
    centres = [FreeCAD.Vector(x, -y, 0) for y in RECESS_CENTRES
               for x in (centre_inset, PANEL_WIDTH - centre_inset)]
    for centre in centres:
        boss = Part.makeCylinder(RECESS_RADIUS + RIM_WIDTH, THICKNESS, centre)
        shape = shape.fuse(boss.common(outer))
    for centre in centres:
        shape = shape.cut(Part.makeCylinder(RECESS_RADIUS, THICKNESS, centre))
    return shape.removeSplitter()


def band(y0: float, y1: float, z0: float, z1: float) -> Part.Shape:
    """Everything between two heights down the panel and two layers."""
    margin = 1.0
    return Part.makeBox(PANEL_WIDTH + 2 * margin, y1 - y0, z1 - z0,
                        FreeCAD.Vector(-margin, -y1, z0))


def halves(shape: Part.Shape) -> tuple[Part.Shape, Part.Shape]:
    """Split across the middle with a half-lap: the top half keeps the lower
    layer through the lap, the bottom half the upper layer."""
    lap0, lap1 = SPLIT_Y - LAP_LENGTH / 2.0, SPLIT_Y + LAP_LENGTH / 2.0
    half = THICKNESS / 2.0
    top = shape.common(band(-1.0, lap0, 0.0, THICKNESS).fuse(band(lap0, lap1, 0.0, half)))
    bottom = shape.common(band(lap1, PANEL_HEIGHT + 1.0, 0.0, THICKNESS)
                          .fuse(band(lap0, lap1, half, THICKNESS)))
    # Upside down, so its lap layer prints on the bed.
    bottom.rotate(FreeCAD.Vector(PANEL_WIDTH / 2.0, -SPLIT_Y, THICKNESS / 2.0),
                  FreeCAD.Vector(1, 0, 0), 180)
    return top.removeSplitter(), bottom.removeSplitter()


def write_stl(shape: Part.Shape, name: str) -> None:
    mesh = Mesh.Mesh()
    mesh.addFacets(shape.tessellate(0.05))
    mesh.write(str(HERE / name))


def draw(shape: Part.Shape) -> None:
    figure, axes = plt.subplots(figsize=(4.5, 7.5))
    for face in shape.Faces:
        if abs(face.normalAt(0, 0).z - 1.0) < 1e-6 and abs(face.CenterOfMass.z - THICKNESS) < 1e-6:
            for wire in face.Wires:
                points = wire.discretize(Deflection=0.1)
                axes.fill([p.x for p in points], [-p.y for p in points],
                          facecolor="#4f7fbf" if wire.isSame(face.OuterWire) else "white",
                          edgecolor="#1f3f6f", linewidth=0.6)
    axes.axhline(SPLIT_Y, color="#bf4f4f", linestyle="--", linewidth=0.8)
    axes.text(PANEL_WIDTH / 2.0, SPLIT_Y - 3, "half-lap joint", ha="center", fontsize=8,
              color="#bf4f4f")
    axes.set_xlim(-5, PANEL_WIDTH + 5)
    axes.set_ylim(PANEL_HEIGHT + 5, -5)
    axes.set_aspect("equal")
    axes.set_title("Rim gasket, from behind (mm)")
    figure.tight_layout()
    figure.savefig(HERE / "gasket.png", dpi=100)


def main() -> None:
    shape = frame()
    top, bottom = halves(shape)
    write_stl(top, "gasket-top.stl")
    write_stl(bottom, "gasket-bottom.stl")
    draw(shape)
    for name, part in (("top", top), ("bottom", bottom)):
        bounds = part.BoundBox
        print(f"gasket-{name}.stl: {bounds.XLength:.0f} x {bounds.YLength:.0f}"
              f" x {bounds.ZLength:.0f} mm")


main()

"""Draw carrier-mockup.stl as a picture for the README.

Run with FreeCAD's command-line Python after carrier_mockup.py:

    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" render_mockup.py
"""

from __future__ import annotations

from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import FreeCAD  # noqa: E402
import Mesh  # noqa: E402
from mpl_toolkits.mplot3d.art3d import Poly3DCollection  # noqa: E402

HERE = Path(__file__).resolve().parent
VIEW_ELEVATION = 30.0
VIEW_AZIMUTH = -60.0
LIGHT = FreeCAD.Vector(-0.4, -0.6, 1.0).normalize()


def main() -> None:
    mesh = Mesh.Mesh(str(HERE / "carrier-mockup.stl"))
    triangles = [[tuple(point) for point in facet.Points] for facet in mesh.Facets]
    # Shade each face by how squarely it faces the light, so the blocks read
    # as solids without drawing the triangle edges.
    shades = [0.35 + 0.65 * max(0.0, facet.Normal.dot(LIGHT)) for facet in mesh.Facets]
    colours = [(0.30 * s, 0.62 * s, 0.35 * s) for s in shades]
    figure = plt.figure(figsize=(10, 7))
    axes = figure.add_subplot(projection="3d")
    surface = Poly3DCollection(triangles, facecolors=colours, edgecolor="none")
    axes.add_collection3d(surface)
    bounds = mesh.BoundBox
    axes.set_xlim(0, bounds.XMax)
    axes.set_ylim(bounds.YMin, 0)
    axes.set_zlim(0, bounds.ZMax)
    axes.set_box_aspect((bounds.XMax, -bounds.YMin, bounds.ZMax))
    axes.view_init(VIEW_ELEVATION, VIEW_AZIMUTH)
    axes.set_xlabel("mm")
    figure.tight_layout()
    figure.savefig(HERE / "carrier-mockup.png", dpi=110)


main()

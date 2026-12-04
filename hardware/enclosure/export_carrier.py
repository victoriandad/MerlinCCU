"""Export the carrier board for the enclosure fit check.

Run with KiCad's Python:

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" export_carrier.py

Writes into build/ (not committed):
- carrier.step: the board with every fitted part's 3D model.
- carrier-parts.json: the board's size and mounting holes, and each part's
  courtyard on the top side, so carrier_mockup.py can tell which solid in
  the STEP belongs to which part.

Coordinates in the JSON are KiCad's: millimetres from the board's top-left
corner, y down.
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pcbnew

HERE = Path(__file__).resolve().parent
BUILD = HERE / "build"
CARRIER = HERE.parent / "carrier"
BOARD_FILE = CARRIER / "carrier.kicad_pcb"
sys.path.insert(0, str(CARRIER))
import generate_board as layout  # noqa: E402  (the board's size and holes)
KICAD_CLI = Path(r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe")


def courtyard(footprint: pcbnew.FOOTPRINT) -> list[float]:
    """Top courtyard bounds [x0, y0, x1, y1] in mm."""
    box = footprint.GetCourtyard(pcbnew.F_CrtYd).BBox()
    return [round(pcbnew.ToMM(v), 3) for v in (box.GetLeft(), box.GetTop(),
                                               box.GetRight(), box.GetBottom())]


def main() -> int:
    BUILD.mkdir(exist_ok=True)
    subprocess.run([str(KICAD_CLI), "pcb", "export", "step", "--subst-models", "--no-dnp",
                    "-f", "-o", str(BUILD / "carrier.step"), str(BOARD_FILE)], check=True)
    board = pcbnew.LoadBoard(str(BOARD_FILE))
    parts = {fp.GetReference(): courtyard(fp) for fp in board.GetFootprints()
             if fp.GetReference() not in layout.MOUNTING_HOLES}
    data = {
        "width": layout.BOARD_WIDTH,
        "height": layout.BOARD_HEIGHT,
        "holes": list(layout.MOUNTING_HOLES.values()),
        "thickness": pcbnew.ToMM(board.GetDesignSettings().GetBoardThickness()),
        "parts": parts,
    }
    (BUILD / "carrier-parts.json").write_text(json.dumps(data, indent=1), encoding="utf-8")
    print(f"wrote {BUILD.name}/carrier.step and carrier-parts.json ({len(parts)} parts)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

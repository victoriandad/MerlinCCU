"""Check that every symbol pin has a pad in its footprint, and the reverse.

Run with KiCad's Python, which provides pcbnew:

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" check_footprints.py
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

import pcbnew

import design
from generate_schematic import flattened_symbol, symbol_pins

FOOTPRINTS = Path(os.environ.get(
    "KICAD10_FOOTPRINT_DIR", r"C:\Program Files\KiCad\10.0\share\kicad\footprints"))

# Pads that carry no signal: mounting lugs and the like.
UNNUMBERED_PADS = {"", "MP"}


def main() -> int:
    problems = 0
    for part in design.PARTS:
        if not part.footprint:
            continue
        lib, name = part.footprint.split(":")
        footprint = pcbnew.FootprintLoad(str(FOOTPRINTS / f"{lib}.pretty"), name)
        if footprint is None:
            print(f"{part.ref}: footprint {part.footprint} not found")
            problems += 1
            continue
        pads = {pad.GetNumber() for pad in footprint.Pads()} - UNNUMBERED_PADS
        pins = {pin["number"] for pin in symbol_pins(flattened_symbol(part.lib_id))}
        if pads != pins:
            print(f"{part.ref} ({part.footprint}): pins without pads {sorted(pins - pads)}, "
                  f"pads without pins {sorted(pads - pins)}")
            problems += 1
    print("footprints OK" if problems == 0 else f"{problems} footprint problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

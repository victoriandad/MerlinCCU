"""Write the files JLCPCB needs to make and assemble the carrier board.

Run with KiCad's Python after generate_board.py:

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" make_jlcpcb.py

Writes into jlcpcb/:
- carrier-gerbers.zip: copper, mask, paste, silkscreen, outline and drills.
  Upload this first.
- carrier-bom.csv: one line per part type with its LCSC number.
- carrier-cpl.csv: where each part sits and which way it turns.

Parts marked DNP, the mounting holes and design.NOT_ASSEMBLED (the Pico
sockets) are left out of the BOM and CPL.
"""

from __future__ import annotations

import csv
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

import pcbnew

import design

HERE = Path(__file__).resolve().parent
OUT = HERE / "jlcpcb"
BOARD_FILE = HERE / "carrier.kicad_pcb"
KICAD_CLI = Path(r"C:\Program Files\KiCad\10.0\bin\kicad-cli.exe")

GERBER_LAYERS = ("F.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,"
                 "F.Mask,B.Mask,Edge.Cuts")


def assembled_parts() -> list[design.Part]:
    """Parts JLCPCB fits; stops if any of them lacks an LCSC number."""
    parts = [p for p in design.PARTS
             if p.footprint and not p.dnp and p.ref not in design.NOT_ASSEMBLED
             and not p.lib_id.startswith("Mechanical:")]
    missing = [p.ref for p in parts if "LCSC" not in p.fields]
    if missing:
        sys.exit(f"no LCSC number for {', '.join(missing)}: add it to design.LCSC_PARTS")
    return parts


def write_bom(parts: list[design.Part]) -> None:
    groups: dict[tuple[str, str, str], list[str]] = {}
    for part in parts:
        key = (part.value, part.footprint.split(":")[1], part.fields["LCSC"])
        groups.setdefault(key, []).append(part.ref)
    with open(OUT / "carrier-bom.csv", "w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle)
        writer.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (value, footprint, lcsc), refs in sorted(groups.items(), key=lambda g: g[1][0]):
            writer.writerow([value, ",".join(refs), footprint, lcsc])


def write_cpl(parts: list[design.Part]) -> None:
    """Placement in the Gerbers' frame: millimetres, y up (KiCad's y negated)."""
    board = pcbnew.LoadBoard(str(BOARD_FILE))
    wanted = {p.ref for p in parts}
    with open(OUT / "carrier-cpl.csv", "w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle)
        writer.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for footprint in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
            if footprint.GetReference() not in wanted:
                continue
            position = footprint.GetPosition()
            rotation = footprint.GetOrientationDegrees() % 360
            writer.writerow([footprint.GetReference(),
                             f"{pcbnew.ToMM(position.x):.3f}",
                             f"{-pcbnew.ToMM(position.y):.3f}",
                             "Top" if footprint.GetLayer() == pcbnew.F_Cu else "Bottom",
                             f"{rotation:g}"])


def write_gerbers() -> None:
    with tempfile.TemporaryDirectory() as scratch:
        subprocess.run([str(KICAD_CLI), "pcb", "export", "gerbers", "--layers", GERBER_LAYERS,
                        "--subtract-soldermask", "-o", scratch, str(BOARD_FILE)], check=True)
        subprocess.run([str(KICAD_CLI), "pcb", "export", "drill", "--excellon-separate-th",
                        "-o", scratch, str(BOARD_FILE)], check=True)
        with zipfile.ZipFile(OUT / "carrier-gerbers.zip", "w", zipfile.ZIP_DEFLATED) as archive:
            for path in sorted(Path(scratch).iterdir()):
                archive.write(path, path.name)


def main() -> int:
    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir()
    parts = assembled_parts()
    write_bom(parts)
    write_cpl(parts)
    write_gerbers()
    print(f"wrote {OUT.name}/: {len(parts)} parts to fit")
    return 0


if __name__ == "__main__":
    sys.exit(main())

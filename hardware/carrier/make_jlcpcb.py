"""Write the files JLCPCB needs to make and assemble the carrier board.

Run with KiCad's Python after generate_board.py:

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" make_jlcpcb.py

Writes into jlcpcb/:
- carrier-gerbers.zip: copper, mask, paste, silkscreen, outline and drills.
  Upload this first.
- carrier-bom.csv: one line per part type with its LCSC number.
- carrier-cpl.csv: where each part sits and which way it turns.

Parts marked DNP, the mounting holes, the test points and
design.NOT_ASSEMBLED (the Pico sockets) are left out of the BOM and CPL.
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

# Footprints whose JLCPCB model sits differently from KiCad's, checked in
# JLCPCB's placement preview: name prefix -> degrees to add.
JLC_ROTATION_OFFSETS = {
    "PinHeader_": -90.0,
    "IDC-Header_": -90.0,
    "SOT-23": 180.0,
    "TSSOP-": -90.0,
    "SSOP-": -90.0,
}
# Footprints whose JLCPCB model sits off its pads: name -> (x, y) mm to move,
# in KiCad's frame (y down). The USB-C model sat about 1.4 mm towards the
# board edge, its leads short of their pads; set by lining its locating pegs
# up with their holes in the preview's bottom view.
JLC_POSITION_OFFSETS = {
    "USB_C_Receptacle_HRO_TYPE-C-31-M-12": (0.0, -1.4),
}


def assembled_parts() -> list[design.Part]:
    """Parts JLCPCB fits; stops if any of them lacks an LCSC number."""
    parts = [p for p in design.PARTS
             if p.footprint and not p.dnp and p.ref not in design.NOT_ASSEMBLED
             and not p.lib_id.startswith(design.BARE_FOOTPRINT_SYMBOLS)]
    missing = [p.ref for p in parts if "LCSC" not in p.fields]
    if missing:
        sys.exit(f"no LCSC number for {', '.join(missing)}: add it to design.LCSC_PARTS")
    return parts


def write_bom(parts: list[design.Part]) -> None:
    """One line per LCSC part, so parts sharing a number share a line."""
    groups: dict[tuple[str, str], list[design.Part]] = {}
    for part in parts:
        key = (part.footprint.split(":")[1], part.fields["LCSC"])
        groups.setdefault(key, []).append(part)
    with open(OUT / "carrier-bom.csv", "w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle)
        writer.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (footprint, lcsc), group in sorted(groups.items(), key=lambda g: g[1][0].ref):
            writer.writerow([group[0].value, ",".join(p.ref for p in group), footprint, lcsc])


def pad_centre(footprint: pcbnew.FOOTPRINT) -> pcbnew.VECTOR2I:
    """Centre of the footprint's pads, which is where JLCPCB centres its model."""
    box = pcbnew.BOX2I()
    for pad in footprint.Pads():
        box.Merge(pad.GetBoundingBox())
    return box.GetCenter()


def footprint_name(footprint: pcbnew.FOOTPRINT) -> str:
    return footprint.GetFPID().GetLibItemName().wx_str()


def rotation_offset(footprint: pcbnew.FOOTPRINT) -> float:
    name = footprint_name(footprint)
    return next((offset for prefix, offset in JLC_ROTATION_OFFSETS.items()
                 if name.startswith(prefix)), 0.0)


def write_cpl(parts: list[design.Part]) -> None:
    """Placement in the Gerbers' frame: millimetres, y up (KiCad's y negated).

    JLCPCB's models do not always share KiCad's zero angle (pin headers lie
    flat rather than upright, SOT-23 faces the other way, TSSOP/SSOP are a
    quarter turn round), so JLC_ROTATION_OFFSETS corrects them. KiCad's
    through-hole parts also have their origin at pin 1 where JLCPCB's models
    are centred on their pins, so those are given their pad centre.
    """
    board = pcbnew.LoadBoard(str(BOARD_FILE))
    wanted = {p.ref for p in parts}
    with open(OUT / "carrier-cpl.csv", "w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle)
        writer.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for footprint in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
            if footprint.GetReference() not in wanted:
                continue
            position = footprint.GetPosition()
            rotation = (footprint.GetOrientationDegrees() + rotation_offset(footprint)) % 360
            if footprint.GetAttributes() & pcbnew.FP_THROUGH_HOLE:
                position = pad_centre(footprint)
            dx, dy = JLC_POSITION_OFFSETS.get(footprint_name(footprint), (0.0, 0.0))
            position = position + pcbnew.VECTOR2I(pcbnew.FromMM(dx), pcbnew.FromMM(dy))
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

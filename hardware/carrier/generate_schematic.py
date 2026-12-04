"""Write carrier.kicad_sch from design.py.

Run with KiCad's Python (or any Python 3.10+):

    "C:\\Program Files\\KiCad\\10.0\\bin\\python.exe" generate_schematic.py

Every pin gets a net label at its end instead of a drawn wire: pins that
share a label name are connected. That keeps the generator simple and makes
each connection readable by name, which suits a board whose job is mostly
routing named signals between connectors.
"""

from __future__ import annotations

import copy
import math
import os
import sys
import uuid
from pathlib import Path

import design
import sexpr
from sexpr import q

HERE = Path(__file__).resolve().parent
KICAD_SYMBOLS = Path(os.environ.get(
    "KICAD10_SYMBOL_DIR", r"C:\Program Files\KiCad\10.0\share\kicad\symbols"))
PROJECT = "carrier"
NAMESPACE = uuid.UUID("6f1d9a52-0c4e-4d8e-9a57-6a3c7b1e2d40")
ROOT_UUID = str(uuid.uuid5(NAMESPACE, "root-sheet"))
FONT = ["effects", ["font", ["size", 1.27, 1.27]]]

# The library marks both Pico GND and AGND as power outputs, so ERC objects
# when they are joined. The Pico datasheet says AGND may go to digital ground
# when ADC accuracy is not critical (GPIO26 only watches the supply), so AGND
# is embedded as passive.
PIN_TYPE_OVERRIDES = {("MCU_Module:RaspberryPi_Pico", "33"): "passive"}

_libraries: dict[str, list] = {}


def uid(*parts: str) -> str:
    """A stable UUID, so regenerating does not churn the file."""
    return str(uuid.uuid5(NAMESPACE, "/".join(parts)))


def library(name: str) -> list:
    if name not in _libraries:
        text = (KICAD_SYMBOLS / f"{name}.kicad_sym").read_text(encoding="utf-8")
        _libraries[name] = sexpr.parse(text)
    return _libraries[name]


def raw_symbol(lib: str, name: str) -> list:
    for node in sexpr.find_all(library(lib), "symbol"):
        if node[1] == name:
            return node
    raise KeyError(f"{lib}:{name}")


def flattened_symbol(lib_id: str) -> list:
    """The library symbol with any 'extends' parent merged in, named lib:name."""
    lib, name = lib_id.split(":")
    child = copy.deepcopy(raw_symbol(lib, name))
    parent_ref = sexpr.find(child, "extends")
    if parent_ref is None:
        result = child
    else:
        parent = copy.deepcopy(raw_symbol(lib, parent_ref[1]))
        child_props = {p[1]: p for p in sexpr.find_all(child, "property")}
        result = [parent[0], parent[1]]
        for node in parent[2:]:
            if isinstance(node, list) and node[0] == "property" and node[1] in child_props:
                result.append(child_props.pop(node[1]))
            elif isinstance(node, list) and node[0] == "symbol":
                node[1] = q(str(node[1]).replace(str(parent[1]), name, 1))
                result.append(node)
            else:
                result.append(node)
        insert_at = max(i for i, n in enumerate(result) if isinstance(n, list) and n[0] == "property") + 1
        for prop in child_props.values():
            result.insert(insert_at, prop)
            insert_at += 1
    result[1] = q(lib_id)
    for unit in sexpr.find_all(result, "symbol"):
        for pin in sexpr.find_all(unit, "pin"):
            override = PIN_TYPE_OVERRIDES.get((lib_id, str(sexpr.find(pin, "number")[1])))
            if override:
                pin[1] = override
    return result


def symbol_pins(flat: list) -> list[dict]:
    pins = []
    for unit in sexpr.find_all(flat, "symbol"):
        for pin in sexpr.find_all(unit, "pin"):
            at = sexpr.find(pin, "at")
            pins.append({
                "number": str(sexpr.find(pin, "number")[1]),
                "name": str(sexpr.find(pin, "name")[1]),
                "type": str(pin[1]),
                "x": float(at[1]), "y": float(at[2]), "angle": int(float(at[3])),
            })
    return pins


def transform(x: float, y: float, rotation: int) -> tuple[float, float]:
    """Library coordinates (y up) rotated counter-clockwise, as sheet offsets (y down)."""
    theta = math.radians(rotation)
    rx = x * math.cos(theta) - y * math.sin(theta)
    ry = x * math.sin(theta) + y * math.cos(theta)
    return round(rx, 4), round(-ry, 4)


def resolve_pins(part: design.Part, pins: list[dict]) -> dict[str, str]:
    """Map each pin number to its net, accepting names or numbers in design.py."""
    by_number = {p["number"]: p for p in pins}
    nets: dict[str, str] = {}
    for key, net in part.pins.items():
        if key in by_number:
            nets[key] = net
            continue
        matches = [p for p in pins if p["name"] == key]
        if not matches:
            raise KeyError(f"{part.ref}: no pin named or numbered {key!r}")
        for match in matches:
            nets[match["number"]] = net
    return nets


def label(net: str, x: float, y: float, pin_angle: int, key: str) -> list:
    """A net label at a pin end, pointing away from the symbol."""
    angle = {0: 180, 180: 0, 90: 270, 270: 90}[pin_angle % 360]
    justify = "right" if angle in (180, 270) else "left"
    return ["label", q(net), ["at", x, y, angle],
            ["effects", ["font", ["size", 1.27, 1.27]], ["justify", justify, "bottom"]],
            ["uuid", q(uid("label", key))]]


def prop(name: str, value: str, x: float, y: float, hide: bool = False, angle: int = 0) -> list:
    node = ["property", q(name), q(value), ["at", x, y, angle]]
    if hide:
        node.append(["hide", "yes"])
    node.append(copy.deepcopy(FONT))
    return node


def schematic_value(part: design.Part) -> str:
    """The Value field as shown on the sheet; the board copies it so they match."""
    return part.value + (" (DNP)" if part.dnp else "")


def in_bom(part: design.Part) -> bool:
    """Power flags, mounting holes and test points are not parts anyone buys."""
    return not part.ref.startswith("#") and not part.lib_id.startswith(design.BARE_FOOTPRINT_SYMBOLS)


def symbol_fields(part: design.Part, flat: list) -> dict[str, str]:
    """The hidden fields the symbol carries: its datasheet, description and extras."""
    lib_props = {str(p[1]): str(p[2]) for p in sexpr.find_all(flat, "property")}
    fields = {name: lib_props.get(name, "") for name in ("Datasheet", "Description")}
    fields.update(part.fields)
    return fields


def instance(part: design.Part, flat: list, pins: list[dict]) -> list:
    x, y = part.at
    lib_props = {p[1]: p for p in sexpr.find_all(flat, "property")}
    is_flag = part.ref.startswith("#")

    def placed(name: str, default: tuple[float, float]) -> tuple[float, float]:
        if part.rotation == 90:
            return default
        at = sexpr.find(lib_props[name], "at") if name in lib_props else None
        if at is None:
            return default
        dx, dy = transform(float(at[1]), float(at[2]), part.rotation)
        return x + dx, y + dy

    ref_at = placed("Reference", (x, y - 2.54))
    value_at = placed("Value", (x, y + 2.54))
    # A field turns with its symbol; giving it the symbol's angle keeps it level.
    text_angle = part.rotation if part.rotation == 90 else 0
    node = ["symbol", ["lib_id", q(part.lib_id)], ["at", x, y, part.rotation], ["unit", 1],
            ["exclude_from_sim", "no"], ["in_bom", "yes" if in_bom(part) else "no"],
            ["on_board", "no" if is_flag else "yes"], ["dnp", "yes" if part.dnp else "no"],
            ["uuid", q(uid("symbol", part.ref))],
            prop("Reference", part.ref, *ref_at, hide=is_flag, angle=text_angle),
            prop("Value", schematic_value(part), *value_at, angle=text_angle),
            prop("Footprint", part.footprint, x, y, hide=True)]
    for name, value in symbol_fields(part, flat).items():
        node.append(prop(name, value, x, y, hide=True))
    for pin in pins:
        node.append(["pin", q(pin["number"]), ["uuid", q(uid("pin", part.ref, pin["number"]))]])
    node.append(["instances", ["project", q(PROJECT),
                               ["path", q("/" + ROOT_UUID), ["reference", q(part.ref)], ["unit", 1]]]])
    return node


def text_note(x: float, y: float, text: str, index: int) -> list:
    return ["text", q(text), ["exclude_from_sim", "no"], ["at", x, y, 0],
            ["effects", ["font", ["size", 2.0, 2.0]], ["justify", "left", "bottom"]],
            ["uuid", q(uid("note", str(index)))]]


def build() -> list:
    lib_symbols = ["lib_symbols"]
    flats: dict[str, list] = {}
    for part in design.PARTS:
        if part.lib_id not in flats:
            flats[part.lib_id] = flattened_symbol(part.lib_id)
            lib_symbols.append(flats[part.lib_id])

    body: list = []
    for part in design.PARTS:
        flat = flats[part.lib_id]
        pins = symbol_pins(flat)
        nets = resolve_pins(part, pins)
        unconnected = set()
        for key in part.no_connect:
            unconnected |= {p["number"] for p in pins if p["name"] == key or p["number"] == key}
        missing = [p for p in pins if p["number"] not in nets and p["number"] not in unconnected]
        if missing and part.pins:
            raise ValueError(f"{part.ref}: pins without a net: "
                             + ", ".join(f"{p['number']}:{p['name']}" for p in missing))
        body.append(instance(part, flat, pins))
        seen: set[tuple[float, float]] = set()
        for pin in pins:
            dx, dy = transform(pin["x"], pin["y"], part.rotation)
            px, py = round(part.at[0] + dx, 4), round(part.at[1] + dy, 4)
            if (px, py) in seen:
                continue  # Stacked pins (several GND) share one end and one label.
            seen.add((px, py))
            angle = (pin["angle"] + part.rotation) % 360
            if pin["number"] in nets:
                body.append(label(nets[pin["number"]], px, py, angle, f"{part.ref}.{pin['number']}"))
            elif pin["number"] in unconnected:
                body.append(["no_connect", ["at", px, py],
                             ["uuid", q(uid("nc", part.ref, pin["number"]))]])

    for index, (x, y, text) in enumerate(design.NOTES):
        body.append(text_note(x, y, text, index))

    return ["kicad_sch", ["version", 20250610], ["generator", q("merlinccu_generate")],
            ["generator_version", q("10.0")], ["uuid", q(ROOT_UUID)], ["paper", q("A2")],
            ["title_block", ["title", q("MerlinCCU carrier board")], ["rev", q("A")],
             ["company", q("MerlinCCU")],
             ["comment", 1, q("Generated by hardware/carrier/generate_schematic.py from design.py")]],
            lib_symbols, *body,
            ["sheet_instances", ["path", q("/"), ["page", q("1")]]],
            ["embedded_fonts", "no"]]


def main() -> int:
    tree = build()
    out = HERE / f"{PROJECT}.kicad_sch"
    out.write_text(sexpr.dump(tree) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {out.name}: {len(design.PARTS)} parts")
    return 0


if __name__ == "__main__":
    sys.exit(main())

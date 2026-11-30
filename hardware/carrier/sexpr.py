"""Minimal S-expression reader and writer for KiCad files.

KiCad stores schematics, symbol libraries and boards as S-expressions. The
generator only needs to read library symbols and write a schematic, so this
keeps to lists of strings and nested lists: no external dependency.
"""

from __future__ import annotations

import re
from typing import Union

Node = Union[str, list]

_TOKEN = re.compile(r'\s*(?:(\()|(\))|("(?:[^"\\]|\\.)*")|([^\s()"]+))', re.S)


class Quoted(str):
    """A string that was quoted in the source and must be quoted on output."""


def _unescape(text: str) -> str:
    return re.sub(r"\\(.)", lambda m: "\n" if m.group(1) == "n" else m.group(1), text)


def parse(text: str) -> Node:
    """Parse one S-expression from text."""
    stack: list[list] = [[]]
    for match in _TOKEN.finditer(text):
        opening, closing, quoted, atom = match.groups()
        if opening:
            stack.append([])
        elif closing:
            done = stack.pop()
            stack[-1].append(done)
        elif quoted is not None:
            stack[-1].append(Quoted(_unescape(quoted[1:-1])))
        elif atom is not None:
            stack[-1].append(atom)
    return stack[0][0]


def _atom(value: object) -> str:
    if isinstance(value, Quoted):
        escaped = str(value).replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
        return f'"{escaped}"'
    if isinstance(value, float):
        text = f"{value:.4f}".rstrip("0").rstrip(".")
        return "0" if text in ("-0", "") else text
    return str(value)


def dump(node: Node, indent: int = 0) -> str:
    """Write a node back out, one list per line once it holds other lists."""
    if not isinstance(node, list):
        return _atom(node)
    pad = "\t" * indent
    if not any(isinstance(child, list) for child in node):
        return pad + "(" + " ".join(_atom(child) for child in node) + ")"
    head = [child for child in node if not isinstance(child, list)]
    lines = [pad + "(" + " ".join(_atom(child) for child in head)]
    for child in node:
        if isinstance(child, list):
            lines.append(dump(child, indent + 1))
    lines[-1] += ""
    return "\n".join(lines) + "\n" + pad + ")"


def find(node: list, key: str) -> list | None:
    """First child list whose head is key."""
    for child in node:
        if isinstance(child, list) and child and child[0] == key:
            return child
    return None


def find_all(node: list, key: str) -> list[list]:
    """Every child list whose head is key."""
    return [child for child in node if isinstance(child, list) and child and child[0] == key]


def q(text: str) -> Quoted:
    """Mark text for quoting."""
    return Quoted(text)

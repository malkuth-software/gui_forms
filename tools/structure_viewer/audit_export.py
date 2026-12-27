#!/usr/bin/env python3
"""Exports the audit's symbol graph for the structure viewer.

Runs where the audit database is (on the M4, ~/Developer/work/audit/out),
reads it read-only and writes gzip JSON. Python 3.9, standard library only:
the M4's system Python runs it.

  python3 tools/structure_viewer/audit_export.py --database audit.db
      --checkout ../gui_forms --output export.json.gz

--checkout names the gui_forms checkout the audit read; its HEAD commit is
recorded as meta.gui_forms, and structure_viewer.py reads the layer manifest
and the control registry at that commit.

The output, format 3:
- nodes: one row per tree node, [kind, name, parent, file, line0, line1,
  flags, component, namespace]. Kinds are module, component, then the entity
  kinds below. parent is a row index or -1. A file is where code is read,
  never a node: file indexes files; line0..line1 is the definition (or the
  declaration line). component and namespace index strings.
- adj: per row, [target, packed, target, packed, ...] with packed = count *
  64 + kind bit, or 0 for a row that names nothing. A pair named in several
  ways has one entry per kind.
- strings, files, counts, meta.
"""
from __future__ import annotations

import argparse
import gzip
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
from typing import Dict, List, Optional, Set, Tuple

ROOTS: Tuple[str, ...] = ("gui_forms", "stxlib", "stx", "build")
NODE_KINDS: Set[str] = {
    "function", "method", "ctor", "dtor", "conversion", "objc-method", "class", "struct", "union",
    "objc-class", "enum", "variable", "alias", "concept"}
EDGE_BITS: Dict[str, int] = {
    "call": 1, "vcall": 1, "type": 2, "ref": 4, "base:public": 8, "base:private": 8, "override": 16,
    "friend": 32}
FLAG_BITS: Dict[str, int] = {
    "public": 1, "private": 2, "virtual": 4, "static": 8, "template": 16, "inline": 32, "def": 64,
    "protected": 128}
COUNT_LIMIT: int = 4095
TYPE_KINDS: Set[str] = {"class", "struct", "union", "enum", "alias", "objc-class", "variable"}

# Columns of the entity table, in the select's order.
ID, KIND, NAME, FILE, LINE, DEF_FILE, DEF_LINE, DEF_END, FLAGS, PARENT, MODULE, COMPONENT, NAMESPACE = range(13)


class Export:
    """The rows being built, with their lookup tables."""

    def __init__(self) -> None:
        self.files: List[str] = []
        self.file_numbers: Dict[str, int] = {}
        self.strings: List[str] = []
        self.string_numbers: Dict[str, int] = {}
        self.nodes: List[list] = []
        self.index: Dict[tuple, int] = {}

    def file_number(self, path: str) -> int:
        if path not in self.file_numbers:
            self.file_numbers[path] = len(self.files)
            self.files.append(path)
        return self.file_numbers[path]

    def string_number(self, text: Optional[str]) -> int:
        text = text or ""
        if text not in self.string_numbers:
            self.string_numbers[text] = len(self.strings)
            self.strings.append(text)
        return self.string_numbers[text]

    def add(self, key: tuple, row: list) -> int:
        self.index[key] = len(self.nodes)
        self.nodes.append(row)
        return self.index[key]


def is_kept(row: tuple) -> bool:
    if row[KIND] not in NODE_KINDS:
        return False
    if row[KIND] == "alias" and not row[DEF_FILE]:
        return False
    return bool(row[MODULE])


def flags_of(text: Optional[str]) -> int:
    bits: int = 0
    for word in (text or "").split(","):
        bits |= FLAG_BITS.get(word, 0)
    return bits


def placement_file(row: tuple) -> str:
    if row[KIND] in TYPE_KINDS:
        return row[DEF_FILE] or row[FILE] or ""
    return row[FILE] or row[DEF_FILE] or ""


def checkout_commit(checkout: Optional[Path]) -> str:
    if checkout is None:
        return ""
    completed = subprocess.run(["git", "-C", str(checkout), "rev-parse", "HEAD"],
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
    return completed.stdout.decode("ascii").strip()


def export(database: Path, checkout: Optional[Path]) -> dict:
    connection = sqlite3.connect("file:" + str(database) + "?mode=ro", uri=True)
    marks: str = ",".join("?" * len(ROOTS))
    rows = connection.execute(
        "select id, kind, name, file, line, def_file, def_line, def_end, flags, parent, module, component, ns "
        "from entity where root in (" + marks + ")", ROOTS).fetchall()
    entities: Dict[int, tuple] = {row[ID]: row for row in rows}
    kept: Set[int] = {number for number, row in entities.items() if is_kept(row)}

    # The kept entity an entity stands under: itself, or its nearest kept ancestor.
    representative: Dict[int, Optional[int]] = {}

    def represent(number: Optional[int]) -> Optional[int]:
        seen: List[int] = []
        current: Optional[int] = number
        while current is not None and current not in representative:
            if current in kept:
                representative[current] = current
                break
            seen.append(current)
            row: Optional[tuple] = entities.get(current)
            current = row[PARENT] if row else None
        found: Optional[int] = representative.get(current) if current is not None else None
        for number_seen in seen:
            representative[number_seen] = found
        return found

    out: Export = Export()
    # Only modules with more than one named component get component nodes.
    components: Dict[str, Set[str]] = {}
    for number in kept:
        row = entities[number]
        if represent(row[PARENT]) is None:
            components.setdefault(row[MODULE], set()).add(row[COMPONENT] or "")

    def container_for(row: tuple) -> int:
        module: str = row[MODULE]
        component: str = row[COMPONENT] or ""
        module_row: Optional[int] = out.index.get(("m", module))
        if module_row is None:
            module_row = out.add(("m", module), [
                "module", module, -1, -1, 0, 0, 0, out.string_number(""), out.string_number("")])
        if component and len(components.get(module, ())) > 1:
            component_row: Optional[int] = out.index.get(("c", module, component))
            if component_row is None:
                component_row = out.add(("c", module, component), [
                    "component", component, module_row, -1, 0, 0, 0, out.string_number(component),
                    out.string_number("")])
            return component_row
        return module_row

    order: List[int] = sorted(kept, key=lambda number: (
        entities[number][MODULE], entities[number][COMPONENT] or "", placement_file(entities[number]),
        entities[number][LINE] or 0, number))
    pending: List[Tuple[int, int]] = []
    for number in order:
        row = entities[number]
        up: Optional[int] = represent(row[PARENT]) if row[PARENT] is not None else None
        if up is None:
            parent: int = container_for(row)
            name: str = row[NAME]
        else:
            parent = -1  # set once every entity has a row
            parent_name: str = entities[up][NAME]
            name = row[NAME][len(parent_name) + 2:] if row[NAME].startswith(parent_name + "::") else row[NAME]
        definition, line0, line1 = row[DEF_FILE], row[DEF_LINE], row[DEF_END]
        if not definition:
            definition, line0, line1 = row[FILE], row[LINE], row[LINE]
        node: list = [row[KIND], name, parent, out.file_number(definition) if definition else -1, line0 or 0,
                      line1 or line0 or 0, flags_of(row[FLAGS]), out.string_number(row[COMPONENT]),
                      out.string_number(row[NAMESPACE])]
        added: int = out.add(("e", number), node)
        if up is not None:
            pending.append((added, up))
    for added, up in pending:
        out.nodes[added][2] = out.index[("e", up)]

    references: Dict[int, Dict[int, Dict[int, int]]] = {}
    kind_marks: str = ",".join("?" * len(EDGE_BITS))
    query = connection.execute(
        "select src, dst, kind, n from edge where kind in (" + kind_marks + ")", tuple(EDGE_BITS))
    for source, target, kind, count in query:
        if source not in entities or target not in entities:
            continue
        a, b = represent(source), represent(target)
        if a is None or b is None or a == b:
            continue
        row_a, row_b = out.index[("e", a)], out.index[("e", b)]
        slot: Dict[int, int] = references.setdefault(row_a, {}).setdefault(row_b, {})
        bit: int = EDGE_BITS[kind]
        slot[bit] = slot.get(bit, 0) + (count or 1)
    adjacency: list = [0] * len(out.nodes)
    pairs: int = 0
    for row_a, targets in references.items():
        flat: List[int] = []
        for row_b in sorted(targets):
            for bit in sorted(targets[row_b]):
                flat += [row_b, min(targets[row_b][bit], COUNT_LIMIT) * 64 + bit]
        adjacency[row_a] = flat
        pairs += len(targets)
    return {
        "format": 3, "strings": out.strings,
        "counts": {"nodes": len(out.nodes), "entities": len(kept), "edges": pairs, "files": len(out.files)},
        "meta": {"gui_forms": checkout_commit(checkout)},
        "files": out.files, "nodes": out.nodes, "adj": adjacency}


def main(arguments: List[str]) -> int:
    parser = argparse.ArgumentParser(description="Export the audit's symbol graph for the structure viewer.")
    parser.add_argument("--database", type=Path, default=Path("audit.db"))
    parser.add_argument("--checkout", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    options = parser.parse_args(arguments)
    data: dict = export(options.database, options.checkout)
    options.output.write_bytes(gzip.compress(json.dumps(data, separators=(",", ":")).encode("utf-8"), 9, mtime=0))
    print("%d nodes, %d symbols, %d pairs, %d files; gui_forms %s" % (
        data["counts"]["nodes"], data["counts"]["entities"], data["counts"]["edges"], data["counts"]["files"],
        data["meta"]["gui_forms"][:9] or "(no checkout given)"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

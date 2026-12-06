#!/usr/bin/env python3
"""Scans a GUI.Forms checkout with its own tools/check_layers.py and writes who names
whom among the ranked areas, with the names each exception covers.

    python3 make_layer_matrix.py <checkout> <out.json>

layer_matrix.json beside this file holds two such scans (before and after a
cleanup) joined by hand; make_diagrams.py draws layer-matrix.svg from it.
No compiler and no build tree are needed: the checker reads sources.
"""
import importlib.util, json, sys
from pathlib import Path
root, out = Path(sys.argv[1]), sys.argv[2]
spec = importlib.util.spec_from_file_location("check_layers", root / "tools/check_layers.py")
cl = importlib.util.module_from_spec(spec); sys.modules["check_layers"] = cl; spec.loader.exec_module(cl)
table = cl.load_table(root / "manifests/layers.toml")
scan = cl.scan(root, table)
areas = ["core/" + a for a in table.core_order] + ["controls", "render"]
cells = {}
for key, names in scan.mentions.items():
    src, dst = key.split(" -> ")
    if src in areas and dst in areas and src != dst:
        exempt = sorted(n for n in names if cl.exempt_name(table, src, dst, n))
        cells[key] = {"names": len(names), "exempt": exempt, "sample": sorted(names)[:8]}
for key, pair in scan.upward.items():
    src, dst = key.split(" -> ")
    c = cells.setdefault(key, {"names": 0, "exempt": [], "sample": []})
    c["upward_names"] = sorted(pair.names); c["upward_includes"] = pair.include_edges
exceptions = [{"id": e.identifier, "from": e.source, "to": e.target, "names": sorted(e.names), "include": e.include, "reason": e.reason} for e in table.exceptions]
json.dump({"areas": areas, "cells": cells, "exceptions": exceptions, "files": scan.files, "upward": {k: {"names": sorted(p.names), "includes": p.include_edges} for k, p in scan.upward.items()}}, open(out, "w"), indent=1)
print(out, len(cells), "cells;", "upward pairs:", {k: (len(p.names), p.include_edges) for k, p in scan.upward.items()})

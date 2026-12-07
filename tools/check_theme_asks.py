#!/usr/bin/env python3
"""Controls read their look from the resolved product, never from the theme (structure refactor stage B, 2.9).

Fails when a code line under src/controls/ or src/core/control/ calls
`effective_theme()`, comments skipped, other than Control's own definition
and its walk to the parent's (the lines manifests/theme_ask_allowance.json
names, by file and exact text). A control reads its look through
gui_forms::product (include/gui_forms/control/product/resolved_product.hpp).
The allowance only shrinks: a line it names that is gone fails too, so the
list is lowered when the code is.

Commands:
- check [--root PATH] [--allowance PATH]: exit 1 on any finding.
- scan [--root PATH]: print every effective_theme() line found.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
AREAS: tuple[str, ...] = ("src/controls", "src/core/control")
SUFFIXES: tuple[str, ...] = (".cpp", ".hpp", ".h", ".inc")
ASK = re.compile(r"\beffective_theme\(\)")
COMMENT = re.compile(r"//.*$")


def code_text(line: str) -> str:
    """The line without its // comment."""
    return COMMENT.sub("", line)


def scan(root: Path) -> list[tuple[str, int, str]]:
    found: list[tuple[str, int, str]] = []
    for area in AREAS:
        base = root / area
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix not in SUFFIXES or not path.is_file():
                continue
            in_block = False
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                stripped = line.strip()
                if in_block:
                    if "*/" in stripped:
                        in_block = False
                    continue
                if stripped.startswith("/*"):
                    in_block = "*/" not in stripped
                    continue
                if ASK.search(code_text(line)):
                    found.append((path.relative_to(root).as_posix(), number, stripped))
    return found


def load_allowance(path: Path) -> list[dict[str, str]]:
    if not path.is_file():
        return []
    data = json.loads(path.read_text(encoding="utf-8"))
    return list(data.get("allowed", []))


def check(root: Path, allowance_path: Path) -> int:
    found = scan(root)
    allowed = load_allowance(allowance_path)
    problems: list[str] = []
    used: set[int] = set()
    for file, number, text in found:
        match = None
        for index, entry in enumerate(allowed):
            if index not in used and entry.get("file") == file and entry.get("text") == text:
                match = index
                break
        if match is None:
            problems.append(f"{file}:{number}: asks the theme directly; read the product (gui_forms::product): {text}")
        else:
            used.add(match)
    for index, entry in enumerate(allowed):
        if index not in used:
            problems.append(f"{entry.get('file')}: the allowance names a line that is gone; lower the allowance: "
                            f"{entry.get('text')}")
    for problem in problems:
        print("check_theme_asks: " + problem)
    print(f"check_theme_asks: {len(found)} line(s), {len(allowed)} allowed, {len(problems)} problem(s)")
    return 1 if problems else 0


def main(arguments: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=("check", "scan"))
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--allowance", type=Path, default=None)
    options = parser.parse_args(arguments)
    allowance = options.allowance or options.root / "manifests" / "theme_ask_allowance.json"
    if options.command == "scan":
        for file, number, text in scan(options.root):
            print(f"{file}:{number}: {text}")
        return 0
    return check(options.root, allowance)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

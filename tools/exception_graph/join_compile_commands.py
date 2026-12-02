#!/usr/bin/env python3
"""Adds to a compile database the units only a second build's database has (gate G-EXC-1).

CI's exception-graph workflow builds the build-time tools (the form
compilers, the stock icon generator, the theme check) in their own
unoptimised tree and configures the checked tree with
GUI_FORMS_HOST_TOOLS_DIR naming it (cmake/HostTools.cmake), so the checked
tree compiles none of them before its headers are generated. A tree with
host tools leaves out the units of a tool it no longer builds (the stock
icon generator's, CMakeLists.txt); the graph must still cover them, as a
tree that builds its own tools does. This script appends each unit of the
tools tree's database whose file the checked tree's database lacks,
rewritten by the given replacements (the tools tree's paths and flags to
the checked tree's), and names each one it adds.

Usage:
  python3 -B tools/exception_graph/join_compile_commands.py --into build/compile_commands.json \\
      --from tools-build/compile_commands.json [--replace OLD=NEW]...
A replacement that starts with a dash is given as --replace=OLD=NEW.
Replacements apply in order to each added entry's directory, file, output,
command and arguments.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import sys
from typing import Any


def unit_path(entry: dict[str, Any]) -> str:
    """The entry's source file, absolute and normalised."""
    path: str = os.path.normpath(os.path.join(str(entry.get('directory', '')), str(entry['file'])))
    return path


def rewrite(value: Any, replacements: list[tuple[str, str]]) -> Any:
    """value with each replacement applied, in order, to every string in it."""
    if isinstance(value, list):
        return [rewrite(item, replacements) for item in value]
    if not isinstance(value, str):
        return value
    old: str
    new: str
    for old, new in replacements:
        value = value.replace(old, new)
    return value


def join(into: list[dict[str, Any]], source: list[dict[str, Any]],
         replacements: list[tuple[str, str]]) -> list[dict[str, Any]]:
    """The entries of source whose file into lacks, rewritten, in source's order."""
    present: set[str] = {unit_path(entry) for entry in into}
    added: list[dict[str, Any]] = []
    entry: dict[str, Any]
    for entry in source:
        rewritten: dict[str, Any] = {key: rewrite(value, replacements) for key, value in entry.items()}
        path: str = unit_path(rewritten)
        if path in present:
            continue
        present.add(path)
        added.append(rewritten)
    return added


def parse_replacement(text: str) -> tuple[str, str]:
    if '=' not in text or text.startswith('='):
        raise argparse.ArgumentTypeError(f'{text!r} is not OLD=NEW')
    old: str
    new: str
    old, new = text.split('=', 1)
    return old, new


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--into', required=True, type=Path, help='the checked tree\'s compile_commands.json (rewritten)')
    parser.add_argument('--from', dest='source', required=True, type=Path, help='the tools tree\'s compile_commands.json')
    parser.add_argument('--replace', action='append', default=[], type=parse_replacement, metavar='OLD=NEW')
    arguments: argparse.Namespace = parser.parse_args()
    into: list[dict[str, Any]] = json.loads(arguments.into.read_text(encoding='utf-8'))
    source: list[dict[str, Any]] = json.loads(arguments.source.read_text(encoding='utf-8'))
    added: list[dict[str, Any]] = join(into, source, arguments.replace)
    arguments.into.write_text(json.dumps(into + added, indent=2) + '\n', encoding='utf-8')
    print(f'join_compile_commands: {len(added)} unit(s) added to {arguments.into}')
    entry: dict[str, Any]
    for entry in added:
        print('  ' + unit_path(entry))
    return 0


if __name__ == '__main__':
    sys.exit(main())

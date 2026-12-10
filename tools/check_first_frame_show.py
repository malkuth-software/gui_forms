#!/usr/bin/env python3
"""The first-frame show gate (owner, 2026-12-05: paint first, then display;
every host paints a window's first frame before showing it).

A host shows a window through a few native calls: Win32's ShowWindow,
ShowWindowAsync and SetWindowPos with SWP_SHOWWINDOW; AppKit's orderFront:,
orderFrontRegardless, makeKeyAndOrderFront:, orderWindow:relativeTo:,
setIsVisible:YES and addChildWindow:ordered: (which orders the child in);
Xlib's XMapWindow, XMapRaised and XMapSubwindows. Each
call that can show a window is a place where the class of defect lives: a
window displayed before its first frame is on it (Windows showed before its
first WM_PAINT; the macOS and Linux splashscreens were ordered in empty,
found 2026-12-06).

This tool finds every such call in the hosts (src/surface, src/host) and
fails on each one that does not say how it keeps the rule, in a comment on
its line or within the three lines above:

    // first-frame-show: <how the first frame is on the window first>

The reason names the mechanism: the first-frame gate
(first_frame_show.hpp), a frame painted into the window before the call, a
cloak held until the first paint, a background set to the frame, or that
the window is shown already (a re-show, a restore, an ordering) or is never
drawn (an input-only window). A hide (SW_HIDE) is not a show.

There are no exceptions (coordinator ruling, 2026-12-06: popups too). A
reason that claims one ("not gated", "never gated", "ungated", "exempt",
"exception") does not register the call, and a first-frame gate given a
zero ceiling (FrameInterval::zero() near set_ceiling or
setFirstFrameShowCeiling:, which turns the gate off: the way macOS and Linux
popups had been shown before their first frame) is a finding that no
comment registers.

The reader is lexical: comments and string literals are skipped when
finding calls, and both sides of an #if are read.

Usage:
  python3 -B tools/check_first_frame_show.py [--root DIR] [--list] [PATH...]
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
AREAS: tuple[str, ...] = ("src/surface", "src/host")
SUFFIXES: tuple[str, ...] = (".c", ".cc", ".cpp", ".h", ".hpp", ".inc", ".mm", ".m")
WINDOW: int = 3

SHOWS: tuple[tuple[str, re.Pattern[str]], ...] = (
    ("ShowWindow", re.compile(r"\bShowWindow(?:Async)?\s*\((?![^;]*\bSW_HIDE\b)")),
    ("SetWindowPos/SWP_SHOWWINDOW", re.compile(r"\bSWP_SHOWWINDOW\b")),
    ("XMap", re.compile(r"\bXMap(?:Window|Raised|Subwindows)\s*\(")),
    ("orderFront", re.compile(r"\borderFront(?:Regardless)?\b|\bmakeKeyAndOrderFront\s*:|\borderWindow\s*:")),
    ("setIsVisible", re.compile(r"\bsetIsVisible\s*:\s*YES\b")),
    ("addChildWindow", re.compile(r"\baddChildWindow\s*:[^\]]*\bordered\s*:")),
)

REGISTRATION = re.compile(r"//\s*first-frame-show:\s*(?P<reason>\S.*)$")
EXEMPTION = re.compile(r"\b(?:not|never)\s+gated\b|\bungated\b|\bexempt|\bexception", re.IGNORECASE)
CEILING = re.compile(r"\bset_ceiling\s*\(|\bsetFirstFrameShowCeiling\s*:")
ZERO = re.compile(r"\bFrameInterval::zero\s*\(")


def code_lines(text: str) -> list[str]:
    """Each line with comments and string or character literals blanked."""
    lines: list[str] = []
    in_block = False
    for raw in text.splitlines():
        out: list[str] = []
        index = 0
        while index < len(raw):
            if in_block:
                end = raw.find("*/", index)
                if end < 0:
                    index = len(raw)
                    continue
                in_block = False
                index = end + 2
                continue
            character = raw[index]
            if raw.startswith("//", index):
                break
            if raw.startswith("/*", index):
                in_block = True
                index += 2
                continue
            if character in "\"'":
                quote = character
                index += 1
                while index < len(raw) and raw[index] != quote:
                    index += 2 if raw[index] == "\\" else 1
                index += 1
                out.append(" ")
                continue
            out.append(character)
            index += 1
        lines.append("".join(out))
    return lines


def registers(line: str) -> bool:
    """Whether `line` holds a registration whose reason claims no exemption."""
    match = REGISTRATION.search(line)
    return match is not None and EXEMPTION.search(match.group("reason")) is None


def scan_text(path: str, text: str) -> list[tuple[str, int, str, bool]]:
    """(path, line, kind, registered) for every show call and every
    zero-ceiling gate in `text`; a zero ceiling is never registered."""
    found: list[tuple[str, int, str, bool]] = []
    raw = text.splitlines()
    code = code_lines(text)
    for number, line in enumerate(code, 1):
        first = max(0, number - 1 - WINDOW)
        if CEILING.search(line) and any(ZERO.search(code[index]) for index in range(first, number)):
            found.append((path, number, "zero first-show ceiling", False))
            continue
        for kind, pattern in SHOWS:
            if not pattern.search(line):
                continue
            registered = any(registers(raw[index]) for index in range(first, number))
            found.append((path, number, kind, registered))
            break
    return found


def scan(root: Path, paths: list[str]) -> list[tuple[str, int, str, bool]]:
    found: list[tuple[str, int, str, bool]] = []
    bases = [root / path for path in paths] if paths else [root / area for area in AREAS]
    for base in bases:
        files = [base] if base.is_file() else sorted(base.rglob("*")) if base.is_dir() else []
        for path in files:
            if path.suffix not in SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            found.extend(scan_text(relative, path.read_text(encoding="utf-8", errors="replace")))
    return found


def main(arguments: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--list", action="store_true", help="print every show call, registered or not")
    parser.add_argument("paths", nargs="*")
    options = parser.parse_args(arguments)
    found = scan(options.root.resolve(), options.paths)
    problems = [entry for entry in found if not entry[3]]
    for path, line, kind, registered in found if options.list else problems:
        state = "registered" if registered else "unregistered"
        print(f"{path}:{line}: {kind}: {state} show; say how the first frame is on the window first "
              f"(// first-frame-show: <reason>)" if not registered else f"{path}:{line}: {kind}: {state}")
    print(f"check_first_frame_show: {len(found)} show call(s), {len(problems)} unregistered")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""The example placement lint (layout study, stage C; decision 3a): no example
places a control by absolute coordinates unless its container says so.

Docs, examples, templates and mockups teach the default, which is flow: a
control's place comes from a FlexPanel, GridPanel or BlockPanel and its size
from its content. Absolute placement is the opt-out, and an example that uses
it writes it where a reader sees it:

- in a form document (a `.form` file, or an `xml` code block of a Markdown
  page), a `bounds` attribute is admitted only on a direct child of an
  element that writes `placement="absolute"` (a panel, group box, their
  scaled kinds, a tab page, a user control: form_model.hpp, Placement),
  or of a container whose own layout engine reads each child's bounds for
  its size and places it itself (SIZED_BY_BOUNDS: the Windows Forms
  compatibility panels and the responsive panels);
- in C++ (a `.cpp` or `.hpp` file, or a `cpp` code block), a call of
  `set_bounds` or `set_requested_bounds` with literal coordinates is
  admitted only where its line carries the comment `placement: absolute`,
  or a comment above it does with only comments and other such calls
  between.

Everything else is a finding, printed as `path:line: message`; the exit
status is 1 when there is one. The form compiler refuses `bounds` inside a
CSS container on its own (E822); this lint is what makes the opt-out
visible in teaching material, which the compiler cannot tell from an
application.

    python3 -B tools/check_example_placement.py                 # docs/, examples/, demo/pages/
    python3 -B tools/check_example_placement.py PATH [PATH...]  # files or directories

The M4 also runs it over the devkit's templates and mockups. Reads only;
writes nothing.
"""
from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Iterator

ROOT: Path = Path(__file__).resolve().parents[1]
DEFAULT_PATHS: tuple[str, ...] = ("docs", "examples", "demo/pages")

# One start, end or empty-element tag; attribute values may hold '>'.
TAG: re.Pattern[str] = re.compile(r"<(/?)([A-Za-z][A-Za-z0-9_.:-]*)((?:[^>\"']|\"[^\"]*\"|'[^']*')*?)(/?)>", re.S)
COMMENT: re.Pattern[str] = re.compile(r"<!--.*?-->", re.S)
ATTRIBUTE: re.Pattern[str] = re.compile(r"([A-Za-z_:][A-Za-z0-9_.:-]*)\s*=\s*(\"[^\"]*\"|'[^']*')")
# A literal-coordinate bounds call: set_bounds({20, ... or
# set_requested_bounds(gf::Rect{0.0, ...
BOUNDS_CALL: re.Pattern[str] = re.compile(
    r"\bset(?:_requested)?_bounds\s*\(\s*(?:[A-Za-z_:]*Rect\s*)?\{\s*-?\.?[0-9]")
MARK: str = "placement: absolute"

# Containers that place their children themselves and read only the size of
# each child's bounds, as Windows Forms' FlowLayoutPanel and
# TableLayoutPanel do: bounds there are no absolute placement.
SIZED_BY_BOUNDS: frozenset[str] = frozenset({
    "flow-layout-panel-compat",
    "table-layout-panel-compat",
    "responsive-track-panel",
    "command-overflow-panel",
})
FENCE: re.Pattern[str] = re.compile(r"^(\s*)(```+|~~~+)\s*([A-Za-z0-9_+-]*)")


@dataclass(frozen=True)
class Finding:
    path: str
    line: int
    message: str

    def text(self) -> str:
        return f"{self.path}:{self.line}: {self.message}"


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def blank_comments(text: str) -> str:
    """The text with each XML comment replaced by spaces and its line breaks,
    so offsets and lines stay where they were."""
    def blank(match: re.Match[str]) -> str:
        return re.sub(r"[^\n]", " ", match.group(0))
    return COMMENT.sub(blank, text)


def attributes_of(text: str) -> dict[str, str]:
    found: dict[str, str] = {}
    for match in ATTRIBUTE.finditer(text):
        found[match.group(1)] = match.group(2)[1:-1]
    return found


def check_form_text(text: str, path: str, first_line: int = 1) -> list[Finding]:
    """Findings in one form document or fragment, whose first line is
    `first_line` of `path`."""
    findings: list[Finding] = []
    # The open elements: (name, marked absolute).
    open_elements: list[tuple[str, bool]] = []
    cleaned: str = blank_comments(text)
    for match in TAG.finditer(cleaned):
        closing, name, attribute_text, empty = match.groups()
        if name.startswith("?") or name.startswith("!"):
            continue
        if closing:
            while open_elements and open_elements[-1][0] != name:
                open_elements.pop()
            if open_elements:
                open_elements.pop()
            continue
        attributes: dict[str, str] = attributes_of(attribute_text)
        if "bounds" in attributes:
            line: int = first_line + line_of(cleaned, match.start()) - 1
            if not open_elements:
                pass  # a fragment's own root: its parent is not in the example
            elif not open_elements[-1][1]:
                parent: str = open_elements[-1][0]
                findings.append(Finding(path, line, f"<{name}> has bounds inside <{parent}>, which does not write "
                                                    f"placement=\"absolute\": let the container place it, or mark "
                                                    f"the container"))
        if not empty:
            marked: bool = attributes.get("placement", "").strip() == "absolute" or name in SIZED_BY_BOUNDS
            open_elements.append((name, marked))
    return findings


def marked(lines: list[str], index: int) -> bool:
    """Whether the bounds call on `lines[index]` is marked: the mark is on
    its line, or above it with only comments and other bounds calls between
    (one mark covers a block of calls)."""
    if MARK in lines[index]:
        return True
    above: int = index - 1
    while above >= 0:
        line: str = lines[above].strip()
        if MARK in line:
            return True
        if not (line.startswith("//") or BOUNDS_CALL.search(line)):
            return False
        above -= 1
    return False


def check_cpp_text(text: str, path: str, first_line: int = 1) -> list[Finding]:
    findings: list[Finding] = []
    lines: list[str] = text.split("\n")
    for index, line in enumerate(lines):
        if not BOUNDS_CALL.search(line):
            continue
        if marked(lines, index):
            continue
        findings.append(Finding(path, first_line + index,
                                "literal coordinates in a bounds call: put the control in a layout panel, or mark "
                                "the placement with a `// placement: absolute` comment"))
    return findings


def markdown_blocks(text: str) -> Iterator[tuple[str, int, str]]:
    """Each fenced code block: its language, the line its body starts on and
    its body."""
    lines: list[str] = text.split("\n")
    index: int = 0
    while index < len(lines):
        opening = FENCE.match(lines[index])
        if not opening:
            index += 1
            continue
        fence: str = opening.group(2)
        language: str = opening.group(3).lower()
        body: list[str] = []
        start: int = index + 2
        index += 1
        while index < len(lines) and not lines[index].strip().startswith(fence):
            body.append(lines[index])
            index += 1
        index += 1
        yield language, start, "\n".join(body)


def check_markdown_text(text: str, path: str) -> list[Finding]:
    findings: list[Finding] = []
    for language, start, body in markdown_blocks(text):
        if language == "xml":
            findings.extend(check_form_text(body, path, start))
        elif language in ("cpp", "c++", "cxx"):
            findings.extend(check_cpp_text(body, path, start))
    return findings


def check_file(path: Path, shown: str) -> list[Finding]:
    text: str = path.read_text(encoding="utf-8", errors="replace")
    suffix: str = path.suffix.lower()
    if suffix == ".form":
        return check_form_text(text, shown)
    if suffix == ".md":
        return check_markdown_text(text, shown)
    if suffix in (".cpp", ".hpp", ".cc", ".h"):
        return check_cpp_text(text, shown)
    return []


def files_under(paths: Iterable[Path]) -> Iterator[Path]:
    for path in paths:
        if path.is_file():
            yield path
            continue
        for found in sorted(path.rglob("*")):
            if found.is_file() and found.suffix.lower() in (".form", ".md", ".cpp", ".hpp", ".cc", ".h"):
                yield found


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("paths", nargs="*", help="files or directories (default: docs and examples)")
    arguments = parser.parse_args(argv)
    given: list[Path] = [Path(text) for text in arguments.paths] or [ROOT / name for name in DEFAULT_PATHS]
    missing: list[Path] = [path for path in given if not path.exists()]
    if missing:
        print(f"check_example_placement: no such path: {missing[0]}", file=sys.stderr)
        return 2
    findings: list[Finding] = []
    count: int = 0
    for path in files_under(given):
        count += 1
        findings.extend(check_file(path, str(path)))
    for finding in findings:
        print(finding.text())
    print(f"check_example_placement: {count} files, {len(findings)} findings")
    return 1 if findings else 0


if __name__ == "__main__":
    raise SystemExit(main())

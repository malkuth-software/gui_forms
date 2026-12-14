#!/usr/bin/env python3
"""The index-arithmetic gate (roadmap item 12(f); the 2026-12-10 sanitizer
audit's class D, findings 5 and 6).

Positions belong to the container that mints them. Outside the containers
(src/core/collections: stx::Vector's generation-checked Position, the
View's take, peek, split_at, rest_after, neighbours and blocks), code
neither computes an index nor offsets a pointer into a container's storage:

- a subscript whose index is arithmetic, `values[i + 1]`, `taps[offset - 1U]`,
  `cells[row * columns + column]`: each is an extent the code asserts in its
  head (finding 6 indexed by SIZE_MAX), or a parallel sequence indexed by
  another's position (finding 5);
- a pointer offset from a container's storage, `items.data() + start`,
  `bytes.begin() + offset`, `text.end() - 1`.

Walk with the View's cursors instead, or name the position the container
gave. A site whose extent is established where the gate cannot see it (a
kernel past its boundary check, a fixed table) says so on its line or the
line before: `// index: <reason>`. The counts that stood when the gate came
are in manifests/index_arithmetic_baseline.txt (shrink-only, per file;
seeded with --write-baseline on the build host): a file may lose sites,
never gain them.

A heuristic over source text; review still required.

Usage:
  python3 -B tools/check_index_arithmetic.py [--baseline FILE] [--write-baseline] [paths...]
Exit status: 0 when no file holds more sites than its baseline and every
baseline count is current; 1 otherwise.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

EXTENSIONS: tuple[str, ...] = (".cpp", ".hpp", ".mm", ".inc", ".h")
BASELINE: str = "manifests/index_arithmetic_baseline.txt"
# The containers themselves: the one place positions are computed.
OWNERS: tuple[str, ...] = ("src/core/collections/",)
LEXEMES: re.Pattern[str] = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|'
    r"\b[0-9][0-9A-Fa-fxXbB]*(?:'[0-9A-Fa-f]+)+(?:[uUlLfF]*)|"
    r'(?:u8|u|U|L)?R"([^\s()\\]{0,16})\([\s\S]*?\)\1"|'
    r'(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*"|'
    r"(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*'"
)
# A subscript: an operand (a name, a call's or a subscript's close) then `[`.
SUBSCRIPT: re.Pattern[str] = re.compile(r"(?:[A-Za-z_]\w*|[)\]])\s*\[(?!\[)")
# A binary + - * at the top level of an index with a name among its operands.
ARITHMETIC: re.Pattern[str] = re.compile(r"(?:[\w)\]]\s*[-+*]\s*[\w(])")
POINTER_OFFSET: re.Pattern[str] = re.compile(r"\.\s*(?:data|begin|end|cbegin|cend)\s*\(\s*\)\s*[-+](?![-+=])")
# A declaration's extent (`T name[rows * columns];`) and an allocation's
# (`new T[count * 2]`) are sizes, not positions.
DECLARED: re.Pattern[str] = re.compile(r"(?:\bnew\s+[\w:<>]+|\b(?P<type>[\w:<>]+)[&*]?\s+[A-Za-z_]\w*)\s*$")
# Words that read as `type name` before a subscript but begin a statement or
# an expression: `return taps[offset - 1U]` indexes, it declares nothing.
STATEMENT_WORDS: frozenset[str] = frozenset({
    "return", "co_return", "co_yield", "co_await", "throw", "case", "else", "do", "delete", "goto", "sizeof",
    "alignof", "typeid", "not", "and", "or", "xor", "compl", "bitand", "bitor",
})
EXEMPTION: re.Pattern[str] = re.compile(r"//\s*index:")


def blank(match: re.Match[str]) -> str:
    return re.sub(r"[^\n]", " ", match.group(0))


def mask(source: str) -> str:
    return LEXEMES.sub(blank, source)


def bracket_close(text: str, opening: int) -> int:
    depth: int = 0
    index: int
    for index in range(opening, len(text)):
        if text[index] in "([{":
            depth += 1
        elif text[index] in ")]}":
            depth -= 1
            if depth == 0:
                return index
    return -1


def top_level(text: str) -> str:
    """`text` with every parenthesised or bracketed part blanked: a call's
    arguments are not the index's own arithmetic."""
    result: list[str] = []
    depth: int = 0
    character: str
    for character in text:
        if character in "([{":
            depth += 1
            result.append(" ")
        elif character in ")]}":
            depth -= 1
            result.append(" " if depth > 0 else "_")
        else:
            result.append(character if depth == 0 else " ")
    return "".join(result)


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def findings_of(source: str) -> list[tuple[int, str]]:
    """(line, what) for each computed subscript and storage pointer offset."""
    text: str = mask(source)
    lines: list[str] = source.split("\n")
    found: list[tuple[int, str]] = []

    def exempt(number: int) -> bool:
        own: str = lines[number - 1] if number - 1 < len(lines) else ""
        before: str = lines[number - 2] if number >= 2 else ""
        return EXEMPTION.search(own) is not None or EXEMPTION.search(before) is not None

    match: re.Match[str]
    for match in SUBSCRIPT.finditer(text):
        opening: int = match.end() - 1
        close: int = bracket_close(text, opening)
        if close < 0:
            continue
        index: str = text[opening + 1:close]
        if not ARITHMETIC.search(top_level(index)):
            continue
        declared: re.Match[str] | None = DECLARED.search(text[max(0, match.start() - 80):opening])
        if declared is not None and declared.group("type") not in STATEMENT_WORDS:
            continue
        number: int = line_of(text, match.start())
        if not exempt(number):
            found.append((number, "computed index [" + " ".join(index.split()) + "]"))
    for match in POINTER_OFFSET.finditer(text):
        number = line_of(text, match.start())
        if not exempt(number):
            found.append((number, "storage pointer offset " + " ".join(match.group(0).split())))
    return found


def sources(arguments: list[str]) -> list[Path]:
    selected: list[Path] = []
    argument: str
    for argument in arguments:
        path: Path = Path(argument)
        candidates: list[Path] = sorted(path.rglob("*")) if path.is_dir() else [path]
        found: Path
        for found in candidates:
            if found.suffix in EXTENSIONS and found.is_file() and \
                    not any(found.as_posix().startswith(owner) or f"/{owner}" in found.as_posix()
                            for owner in OWNERS):
                selected.append(found)
    return selected


def read_baseline(path: Path) -> dict[str, int] | None:
    if not path.exists():
        return None
    counts: dict[str, int] = {}
    raw: str
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        fields: list[str] = raw.split("\t")
        if len(fields) >= 2 and fields[1].isdigit():
            counts[fields[0]] = int(fields[1])
    return counts


def write_baseline(path: Path, counts: dict[str, int]) -> None:
    header: str = ("# The index-arithmetic gate's baseline (tools/check_index_arithmetic.py; roadmap item 12(f), "
                   "the 2026-12-10 audit's class D): computed subscripts and storage pointer offsets per file, as "
                   "they stood when the gate came. Shrink-only: lower a count when its sites go (walk with the "
                   "View's cursors or a minted position); never raise one or add a file.\n")
    rows: list[str] = [f"{file}\t{count}\n" for file, count in sorted(counts.items()) if count > 0]
    path.write_text(header + "".join(rows), encoding="utf-8")


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--baseline", type=Path, default=Path(BASELINE))
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("paths", nargs="*", default=["src", "include", "demo", "examples"])
    options: argparse.Namespace = parser.parse_args(arguments)
    per_file: dict[str, list[tuple[int, str]]] = {}
    path: Path
    for path in sources(options.paths):
        sites: list[tuple[int, str]] = findings_of(path.read_text(encoding="utf-8-sig", errors="replace"))
        if sites:
            per_file[path.as_posix()] = sites
    counts: dict[str, int] = {file: len(sites) for file, sites in per_file.items()}
    if options.write_baseline:
        write_baseline(options.baseline, counts)
    known: dict[str, int] | None = read_baseline(options.baseline)
    if known is None:
        print(f"{options.baseline}: missing; seed it with --write-baseline")
        return 1
    problems: int = 0
    file: str
    for file in sorted(set(counts) | set(known)):
        have: int = counts.get(file, 0)
        allowed: int = known.get(file, 0)
        if have > allowed:
            number: int
            what: str
            for number, what in per_file[file]:
                print(f"{file}:{number}: index-arithmetic: {what}")
            print(f"{file}: {have} computed positions, the baseline allows {allowed}; walk with the View's "
                  "cursors or a minted position, or say `// index: <reason>`")
            problems += 1
        elif have < allowed:
            print(f"{options.baseline}: {file} now has {have}, the baseline says {allowed}; lower it (shrink-only)")
            problems += 1
    print(f"check_index_arithmetic: {problems} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

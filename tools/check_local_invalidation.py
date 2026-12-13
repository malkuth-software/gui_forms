#!/usr/bin/env python3
"""The local-invalidation gate (roadmap item 12; the 2026-12-10 sanitizer
audit's finding 2, class B).

A local view, reference or pointer taken from a container's element or data
dangles when the same function then changes the container's structure and
uses the local after:

    const std::string_view built_in = languages[0].tag;
    languages.push_back(entry);      // may reallocate
    use(built_in);                   // reads freed memory

The checked borrows catch this only for Lending storage; a plain
std::vector and a plain string_view never enter them, and the compiler's
lifetime analysis does not model push_back as invalidating. This gate does,
over source text, one function at a time:

- a local declared as a std::string_view, std::span, BorrowedSpan,
  BorrowedText, a reference or a pointer, initialized from `C[...]`,
  `C.front()`, `C.back()`, `C.data()`, `C.begin()`, `&C[...]`, `C.view()` or
  plain `C` (a span or view of the whole container), where C is a name or
  a member path (`items_`, `(*model).rows`, `model.rows`);
- then, later in the same function, a structure-changing call on the same
  C: push_back, emplace_back, push, push_copy, emplace, insert, resize,
  erase, assign, clear, reserve, shrink_to_fit, append, append_or_throw,
  append_copies, pop_back, take_last, remove_last, truncate, release, swap,
  or an assignment `C =`;
- then, after that call, a use of the local by name.

A site whose container cannot reallocate for a reason the gate cannot see
(reserved ahead, a fixed array) says so on the declaration's line or the
line before: `// invalidation: <reason>`. The sites that stood when the gate
came are in manifests/local_invalidation_baseline.txt (shrink-only, by file,
local and container; seeded with --write-baseline on the build host).

A heuristic over source text, intraprocedural; review still required.

Usage:
  python3 -B tools/check_local_invalidation.py [--baseline FILE] [--write-baseline] [paths...]
Exit status: 0 when every finding is in the baseline and every baseline line
still matches; 1 otherwise.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

EXTENSIONS: tuple[str, ...] = (".cpp", ".hpp", ".mm", ".inc", ".h")
BASELINE: str = "manifests/local_invalidation_baseline.txt"
LEXEMES: re.Pattern[str] = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|'
    r"\b[0-9][0-9A-Fa-fxXbB]*(?:'[0-9A-Fa-f]+)+(?:[uUlLfF]*)|"
    r'(?:u8|u|U|L)?R"([^\s()\\]{0,16})\([\s\S]*?\)\1"|'
    r'(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*"|'
    r"(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*'"
)
CONTAINER: str = r"(?:\(\*[A-Za-z_]\w*\)\.)?[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*"
VIEW_TYPE: str = (r"(?:const\s+)?(?:std::(?:u8)?string_view|std::span\s*<[^;=]*?>|"
                  r"(?:gui_forms::)?Borrowed(?:Mutable)?Span\s*<[^;=]*?>|(?:gui_forms::)?BorrowedText|"
                  r"[A-Za-z_][\w:]*(?:\s*<[^;=]*?>)?\s*(?:const\s*)?[&*])")
# `TYPE name = SOURCE` where SOURCE starts with the container.
DECLARATION: re.Pattern[str] = re.compile(
    r"(?<![\w.>])(?P<type>" + VIEW_TYPE + r")\s*(?P<local>[A-Za-z_]\w*)\s*(?:=|\{|\()\s*&?\s*(?P<container>" + CONTAINER +
    r")\s*(?P<access>\[|\.\s*(?:front|back|data|begin|view|mutable_view)\s*\(|[;)}])")
CHANGES: tuple[str, ...] = (
    "push_back", "emplace_back", "push", "push_copy", "emplace", "insert", "resize", "erase", "assign", "clear",
    "reserve", "shrink_to_fit", "append", "append_or_throw", "append_copies", "pop_back", "take_last",
    "remove_last", "truncate", "release", "swap")
EXEMPTION: re.Pattern[str] = re.compile(r"//\s*invalidation:")
FUNCTION_HEAD: re.Pattern[str] = re.compile(
    r"\)\s*(?:const\s*)?(?:&&?\s*)?(?:noexcept(?:\s*\([^()]*\))?\s*)?(?:override\s*)?(?:final\s*)?"
    r"(?:->\s*[^{;]+)?$")


def blank(match: re.Match[str]) -> str:
    return re.sub(r"[^\n]", " ", match.group(0))


def mask(source: str) -> str:
    return LEXEMES.sub(blank, source)


def closing_brace(text: str, opening: int) -> int:
    depth: int = 0
    index: int
    for index in range(opening, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    return len(text) - 1


def function_bodies(text: str) -> list[tuple[int, int]]:
    """(open, close) brace offsets of each outermost function body."""
    bodies: list[tuple[int, int]] = []
    index: int = 0
    while index < len(text):
        brace: int = text.find("{", index)
        if brace < 0:
            break
        head_start: int = max(text.rfind(";", 0, brace), text.rfind("}", 0, brace), text.rfind("{", 0, brace))
        head: str = text[head_start + 1:brace].rstrip()
        # A constructor's initializer list ends in `)` or `}` of its last member.
        if FUNCTION_HEAD.search(head) and not re.search(r"\b(?:if|for|while|switch|catch)\s*\(", head):
            end: int = closing_brace(text, brace)
            bodies.append((brace, end))
            index = end + 1
        else:
            index = brace + 1
    return bodies


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def findings_of(source: str) -> list[tuple[str, str, int]]:
    """(local, container, line) for each local used after its container changed."""
    text: str = mask(source)
    lines: list[str] = source.split("\n")
    found: list[tuple[str, str, int]] = []
    opening: int
    close: int
    for opening, close in function_bodies(text):
        body: str = text[opening:close]
        match: re.Match[str]
        for match in DECLARATION.finditer(body):
            local: str = match.group("local")
            container: str = re.sub(r"\s+", "", match.group("container"))
            if container in ("std", "this", "nullptr", "true", "false") or container == local:
                continue
            # A reference or pointer to a whole member is an alias, not a
            # borrow of storage that moves; only a view of a whole
            # container is held to the rule.
            if match.group("access") in ";)}" and match.group("type").rstrip().endswith(("&", "*")):
                continue
            number: int = line_of(text, opening + match.start())
            own_line: str = lines[number - 1] if number - 1 < len(lines) else ""
            before: str = lines[number - 2] if number >= 2 else ""
            if EXEMPTION.search(own_line) or EXEMPTION.search(before):
                continue
            rest: str = body[match.end():]
            change: re.Match[str] | None = re.search(
                r"(?<![\w.])" + re.escape(container).replace(r"\.", r"\s*\.\s*") +
                r"\s*(?:\.\s*(?:" + "|".join(CHANGES) + r")\s*\(|=(?!=))", rest)
            if change is None:
                continue
            after: str = rest[change.end():]
            # The local declared again (a new scope's own) ends the search.
            if re.search(r"(?<![\w.])" + re.escape(local) + r"\b(?!\s*=(?!=))", after) is None:
                continue
            found.append((local, container, number))
    return found


def sources(arguments: list[str]) -> list[Path]:
    selected: list[Path] = []
    argument: str
    for argument in arguments:
        path: Path = Path(argument)
        if path.is_dir():
            found: Path
            for found in sorted(path.rglob("*")):
                if found.suffix in EXTENSIONS and found.is_file():
                    selected.append(found)
        elif path.is_file():
            selected.append(path)
    return selected


def scan(paths: list[Path]) -> list[tuple[str, str, str, int]]:
    result: list[tuple[str, str, str, int]] = []
    path: Path
    for path in paths:
        source: str = path.read_text(encoding="utf-8-sig", errors="replace")
        local: str
        container: str
        number: int
        for local, container, number in findings_of(source):
            result.append((path.as_posix(), local, container, number))
    return result


def read_baseline(path: Path) -> set[tuple[str, str, str]] | None:
    if not path.exists():
        return None
    known: set[tuple[str, str, str]] = set()
    raw: str
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        fields: list[str] = raw.split("\t")
        if len(fields) >= 3:
            known.add((fields[0], fields[1], fields[2]))
    return known


def write_baseline(path: Path, found: list[tuple[str, str, str, int]]) -> None:
    rows: list[str] = sorted({f"{file}\t{local}\t{container}" for file, local, container, _ in found})
    header: str = ("# The local-invalidation gate's baseline (tools/check_local_invalidation.py; the 2026-12-10 "
                   "audit's finding 2): locals taken from a container and used after the container changed, as "
                   "they stood when the gate came. Shrink-only: drop a line when its site holds a copy, takes the "
                   "local after the change, or says why the container cannot move (`// invalidation: <reason>`); "
                   "never add one for new code.\n")
    path.write_text(header + "".join(row + "\n" for row in rows), encoding="utf-8")


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--baseline", type=Path, default=Path(BASELINE))
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("paths", nargs="*", default=["src", "include"])
    options: argparse.Namespace = parser.parse_args(arguments)
    found: list[tuple[str, str, str, int]] = scan(sources(options.paths))
    if options.write_baseline:
        write_baseline(options.baseline, found)
    known: set[tuple[str, str, str]] | None = read_baseline(options.baseline)
    if known is None:
        print(f"{options.baseline}: missing; seed it with --write-baseline")
        return 1
    problems: int = 0
    seen: set[tuple[str, str, str]] = set()
    file: str
    local: str
    container: str
    number: int
    for file, local, container, number in found:
        seen.add((file, local, container))
        if (file, local, container) not in known:
            print(f"{file}:{number}: local-invalidation: '{local}' is taken from '{container}' and used after "
                  f"'{container}' changes; hold a copy, take it after the change, or say "
                  "`// invalidation: <reason>`")
            problems += 1
    entry: tuple[str, str, str]
    for entry in sorted(known - seen):
        print(f"{options.baseline}: baseline line {entry[0]} {entry[1]} {entry[2]} no longer matches; "
              "remove it (shrink-only)")
        problems += 1
    print(f"check_local_invalidation: {problems} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

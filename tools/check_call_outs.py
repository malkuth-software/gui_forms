#!/usr/bin/env python3
"""call-outs: application code runs only through the one call-out primitive.

The rule (callback lifetimes, owner decision 2026-12-05, option c): every
place GUI.Forms runs application code goes through
include/gui_forms/event/call_out/call_out.hpp (detail::call_out,
call_out_delivering, call_out_to, call_out_for, and the tail forms
call_out_last, call_out_last_delivering, call_out_last_to), which holds
the caller's lifetime token and returns whether the caller survived.

Findings, over src/ and include/ with comments and literals masked:
- raw: a raw invocation of application code outside the primitive:
  `.emit(` and `.emit_delivering(` (an Event's handlers),
  `call_object_failing_fast(` and `call_object_delivering(` (the handler
  gate, which only the event, delegate and primitive internals call), and
  `ControlTreeAccess::on_<name>(` (a control's overridable handler called
  by the window), and `emit_failing_fast(` (an event raised behind the
  library's fail-fast gate). The primitive's own header, the Event, Delegate and
  fail-fast gate internals, and the property adapter and Value internals
  that implement an emission, are exempt (EXEMPT below).
- tail: a tail form (`call_out_last...(`) not in tail position. After its
  statement only closing braces and a return of nothing the caller owns
  (`return;`, or a literal: true, false, nullptr, a number, `{}`) may
  follow before the end of
  the function, and none of the blocks closed may be a loop (the body would
  run again) or be followed by `else` (another branch of the same statement
  does not run, but the rule keeps the form simple: write the guarded form
  there).
- stale: a baseline line naming no site.

Sites not yet converted are listed in tools/call_out_baseline.txt, one per
line: `path<TAB>kind<TAB>the site's line, stripped`, the same text once
per occurrence. The baseline only shrinks: a new raw site fails, and a
converted one must leave the baseline (--write-baseline rewrites it from
the tree, for the conversion passes that remove lines; never to admit a
new site).

A heuristic over source text; review still required.
"""
from __future__ import annotations

import argparse
import re
import sys
from collections import Counter
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parent.parent
BASELINE: Path = ROOT / "tools" / "call_out_baseline.txt"
SCANNED: tuple[str, ...] = ("src", "include")
EXTENSIONS: tuple[str, ...] = (".cpp", ".hpp", ".mm", ".inc", ".h")
EXEMPT: frozenset[str] = frozenset(
    {
        "include/gui_forms/event/call_out/call_out.hpp",
        "include/gui_forms/event/event/event.hpp",
        "include/gui_forms/event/delegate/delegate.hpp",
        "include/gui_forms/detail/fail_fast_gate.hpp",
        "include/gui_forms/detail/property_binding_adapters.hpp",
        "include/gui_forms/value/value.hpp",
        "src/core/failure/fail_fast.hpp",
        "tools/check_call_outs.py",
    }
)
LEXEMES: re.Pattern[str] = re.compile(
    r'//[^\n]*|/\*[\s\S]*?\*/|'
    r"\b[0-9][0-9A-Fa-fxXbB]*(?:'[0-9A-Fa-f]+)+(?:[uUlLfF]*)|"
    r'(?:u8|u|U|L)?R"([^\s()\\]{0,16})\([\s\S]*?\)\1"|'
    r'(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*"|'
    r"(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*'"
)
RAW: re.Pattern[str] = re.compile(
    r"\.emit\s*\(|\.emit_delivering\s*\(|\bcall_object_failing_fast\s*\(|\bcall_object_delivering\s*\(|"
    r"\bemit_failing_fast\s*\(|"
    r"\bControlTreeAccess::on_[a-z_0-9]+\s*\("
)
TAIL: re.Pattern[str] = re.compile(r"\bcall_out_last(?:_delivering|_to|_gated)?\s*\(")
# A return of nothing the caller owns: no value, or a literal.
RETURN_NOTHING_OWNED: re.Pattern[str] = re.compile(
    r"return\s*(?:true|false|nullptr|[0-9][0-9A-Za-z']*|\{\s*\})?\s*;")
CONTROL_HEAD: re.Pattern[str] = re.compile(r"\b(if|else|for|while|do|switch|try|catch)\b")
LOOP_HEAD: re.Pattern[str] = re.compile(r"\b(for|while|do)\b")
SCOPE_HEAD: re.Pattern[str] = re.compile(r"\b(namespace|class|struct|union|enum)\b")


def blank(match: re.Match[str]) -> str:
    result: str = re.sub(r"[^\n]", " ", match.group(0))
    return result


def mask(source: str) -> str:
    masked: str = LEXEMES.sub(blank, source)
    return masked


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def block_kind(masked: str, brace: int) -> str:
    """What the block opened at `brace` is: function, loop, control or other."""
    # The head runs back to the previous statement's end, past parentheses
    # (a for header's own semicolons are not one).
    start: int = brace - 1
    depth: int = 0
    while start >= 0:
        character: str = masked[start]
        if character == ")":
            depth += 1
        elif character == "(":
            depth -= 1
        elif depth == 0 and character in ";{}":
            break
        start -= 1
    head: str = masked[start + 1:brace].strip()
    if LOOP_HEAD.search(head):
        return "loop"
    if CONTROL_HEAD.search(head):
        return "control"
    if SCOPE_HEAD.search(head) or head.endswith("=") or not head:
        return "other"
    if re.search(r"\)\s*(?:const\s*)?(?:noexcept(?:\([^)]*\))?\s*)?(?:override\s*)?(?:final\s*)?$", head) or \
            re.search(r"\)\s*:\s*[\s\S]*$", head):
        return "function"
    return "other"


def statement_end(masked: str, start: int) -> int:
    depth: int = 0
    index: int = start
    while index < len(masked):
        character: str = masked[index]
        if character in "([{":
            depth += 1
        elif character in ")]}":
            depth -= 1
        elif character == ";" and depth == 0:
            return index + 1
        index += 1
    return len(masked)


def opened_blocks(masked: str, offset: int) -> list[int]:
    """The offsets of the braces open at `offset`, outermost first."""
    stack: list[int] = []
    index: int = 0
    for index in range(offset):
        character: str = masked[index]
        if character == "{":
            stack.append(index)
        elif character == "}" and stack:
            stack.pop()
    return stack


def tail_ok(masked: str, offset: int) -> bool:
    stack: list[int] = opened_blocks(masked, offset)
    kinds: list[str] = [block_kind(masked, brace) for brace in stack]
    if "function" not in kinds:
        return False
    function_level: int = len(kinds) - 1 - kinds[::-1].index("function")
    index: int = statement_end(masked, offset)
    level: int = len(stack) - 1
    while index < len(masked):
        rest: str = masked[index:]
        stripped: str = rest.lstrip()
        index += len(rest) - len(stripped)
        if RETURN_NOTHING_OWNED.match(stripped):
            return True
        if not stripped.startswith("}"):
            return False
        if kinds[level] == "loop":
            return False
        if level == function_level:
            return True
        after: str = masked[index + 1:].lstrip()
        if after.startswith("else") or after.startswith("while"):
            return False
        index += 1
        level -= 1
    return False


def findings_of(path: Path, relative: str) -> tuple[list[tuple[str, str]], list[str]]:
    source: str = path.read_text(encoding="utf-8-sig", errors="replace")
    masked: str = mask(source)
    lines: list[str] = source.split("\n")
    raws: list[tuple[str, str]] = []
    tails: list[str] = []
    match: re.Match[str]
    for match in RAW.finditer(masked):
        number: int = line_of(masked, match.start())
        raws.append(("raw", lines[number - 1].strip()))
    for match in TAIL.finditer(masked):
        prefix: str = masked[max(0, match.start() - 40):match.start()]
        # The forms' own declarations (`void call_out_last(`), not calls.
        if re.search(r"\b(void|bool)\s+$", prefix):
            continue
        if not tail_ok(masked, match.start()):
            number = line_of(masked, match.start())
            tails.append(f"{relative}:{number}: tail: call_out_last not in tail position: {lines[number - 1].strip()}")
    return raws, tails


def scan(root: Path) -> tuple[Counter[str], list[str]]:
    sites: Counter[str] = Counter()
    problems: list[str] = []
    top: str
    for top in SCANNED:
        base: Path = root / top
        if not base.exists():
            continue
        path: Path
        for path in sorted(base.rglob("*")):
            if path.suffix not in EXTENSIONS or not path.is_file():
                continue
            relative: str = path.relative_to(root).as_posix()
            if relative in EXEMPT:
                continue
            raws, tails = findings_of(path, relative)
            kind: str
            text: str
            for kind, text in raws:
                sites[f"{relative}\t{kind}\t{text}"] += 1
            problems.extend(tails)
    return sites, problems


def read_baseline(path: Path) -> Counter[str]:
    admitted: Counter[str] = Counter()
    if not path.exists():
        return admitted
    line: str
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        admitted[line] += 1
    return admitted


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--baseline", type=Path, default=BASELINE)
    parser.add_argument("--write-baseline", action="store_true",
                        help="rewrite the baseline from the tree (conversion passes only)")
    arguments: argparse.Namespace = parser.parse_args()
    sites, problems = scan(arguments.root)
    if arguments.write_baseline:
        header: str = ("# Raw invocations of application code not yet converted to the call-out primitive\n"
                       "# (tools/check_call_outs.py). Only shrinks.\n")
        body: list[str] = sorted(sites.elements())
        arguments.baseline.write_text(header + "".join(entry + "\n" for entry in body), encoding="utf-8")
        print(f"check_call_outs: baseline written, {len(body)} site(s)")
        return 0
    admitted: Counter[str] = read_baseline(arguments.baseline)
    key: str
    for key, count in sorted(sites.items()):
        extra: int = count - admitted.get(key, 0)
        if extra > 0:
            relative, kind, text = key.split("\t", 2)
            problems.append(f"{relative}: {kind}: application code invoked outside the call-out primitive "
                            f"({extra} new): {text}")
    for key, count in sorted(admitted.items()):
        if count > sites.get(key, 0):
            problems.append(f"stale: baseline line names no site: {key.replace(chr(9), ' | ')}")
    for problem in problems:
        print(problem)
    total: int = sum(sites.values())
    print(f"check_call_outs: {total} raw site(s) in the baseline's keeping, {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

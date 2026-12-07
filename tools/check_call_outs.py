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
  `Control...Access::on_<name>(`, `::measure...(` and `::arrange(` (a
  control's overridable handler called through an access shim),
  `emit_failing_fast(` (an event raised behind the library's fail-fast
  gate). A delegate needs no rule: its call is itself the call-out and
  returns, [[nodiscard]], whether the caller survived, so the compiler
  holds every raise to the check. The primitive's
  own header, the Event, Delegate and fail-fast gate internals, and the
  property adapter and Value internals that implement an emission, are
  exempt (EXEMPT below).
- override: an overridable handler of Control called directly: a member
  or unqualified call of a name Control's header declares virtual among
  on_*, arrange and measure* (read from the header, so a new handler is
  covered), with an argument count that handler takes. A qualified call
  (`Base::measure(`) names one implementation and is not dispatch; the
  access shims (OVERRIDE_SHIMS) are where the raw rule above takes over.
- tail: a tail form (`call_out_last...(`) not in tail position. After its
  statement only closing braces and a return of nothing the caller owns
  (`return;`, a literal: true, false, nullptr, a number, `{}`, or a local
  or parameter by name: house style ends every member's name with `_`)
  may follow before the end of
  the function, and none of the blocks closed may be a loop (the body would
  run again) or be followed by `else` (another branch of the same statement
  does not run, but the rule keeps the form simple: write the guarded form
  there).
  A tail form inside the condition of an if, while, for or switch is not
  in tail position either: the statement it heads goes on to run.

There is no baseline: every raw site fails. Code that runs no application
code calls detail::call_library_failing_fast (fail_fast_gate.hpp); code
whose caller cannot be destroyed by the code it runs uses a held form
(call_out_held...), with a comment saying who holds the caller.

A heuristic over source text; review still required.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parent.parent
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
    r"\bemit_failing_fast\s*\(|\bcall_object_relaying\s*\(|"
    r"\bControl\w*Access::(?:on_\w+|arrange|measure\w*)\s*\("
)
# The overridable handlers: Control's virtual on_*, arrange and measure*
# members, read from its header, with the argument counts they take.
CONTROL_HEADER: str = "include/gui_forms/control/control/control.hpp"
VIRTUAL: re.Pattern[str] = re.compile(r"\bvirtual\b[^;{}()]*?\b(on_\w+|arrange|measure\w*)\s*\(")
# The access shims that call those handlers for the window: each call of a
# shim is a raw finding above, so the shims' own bodies are not scanned for
# overridable calls.
OVERRIDE_SHIMS: frozenset[str] = frozenset(
    {
        CONTROL_HEADER,
        "src/core/control/control/control_tree_access.hpp",
        "src/core/control/control/control_input_access.hpp",
        "src/core/control/control/control_provider_access.hpp",
    }
)
CALL_KEYWORDS: frozenset[str] = frozenset(
    {"return", "else", "case", "throw", "co_return", "co_await", "and", "or", "not", "new", "delete", "do"})
TAIL: re.Pattern[str] = re.compile(r"\bcall_out_last\w*\s*\(")
# A return of nothing the caller owns: no value, or a literal.
RETURN_NOTHING_OWNED: re.Pattern[str] = re.compile(
    r"return\s*(?:true|false|nullptr|[0-9][0-9A-Za-z']*|\{\s*\}|(?!this\b)[a-z][A-Za-z0-9]*(?:_[A-Za-z0-9]+)*)?\s*;")
CONDITION_HEAD: re.Pattern[str] = re.compile(r"\b(?:if|while|for|switch)\s*$")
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


def closing(masked: str, opening: int) -> int:
    """The offset of the parenthesis that closes the one at `opening`."""
    depth: int = 0
    index: int = opening
    while index < len(masked):
        if masked[index] in "([{":
            depth += 1
        elif masked[index] in ")]}":
            depth -= 1
            if depth == 0:
                return index
        index += 1
    return len(masked)


def argument_count(text: str) -> int:
    """How many arguments or parameters the parenthesised list `text` holds."""
    if not text.strip() or text.strip() == "void":
        return 0
    depth: int = 0
    count: int = 1
    character: str
    for character in text:
        if character in "([{<":
            depth += 1
        elif character in ")]}>":
            depth -= 1
        elif character == "," and depth == 0:
            count += 1
    return count


def overridable_handlers(root: Path) -> dict[str, frozenset[int]]:
    """Control's overridable handlers and the argument counts each takes."""
    header: Path = root / CONTROL_HEADER
    if not header.exists():
        return {}
    masked: str = mask(header.read_text(encoding="utf-8-sig", errors="replace"))
    found: dict[str, set[int]] = {}
    match: re.Match[str]
    for match in VIRTUAL.finditer(masked):
        opening: int = match.end() - 1
        parameters: str = masked[opening + 1:closing(masked, opening)]
        # A defaulted parameter may be left out.
        total: int = argument_count(parameters)
        defaulted: int = sum(1 for part in re.split(r",(?![^<]*>)", parameters) if "=" in part)
        found.setdefault(match.group(1), set()).update(range(total - defaulted, total + 1))
    return {name: frozenset(counts) for name, counts in found.items()}


def is_declaration(before: str) -> bool:
    """Whether a name after `before` is declared (a type precedes it), not called."""
    if before.endswith("&&") or before.endswith("::"):
        return before.endswith("::")
    token: re.Match[str] | None = re.search(r"([A-Za-z_]\w*|>)(?:\s*[&*])?$", before)
    if token is None:
        return False
    return token.group(1) not in CALL_KEYWORDS


def overridable_calls(masked: str, handlers: dict[str, frozenset[int]]) -> list[int]:
    """Offsets of direct calls of an overridable handler: a member or an
    unqualified call with an argument count the handler takes. A qualified
    call (`Base::measure(`) names one implementation and is not dispatch."""
    if not handlers:
        return []
    pattern: re.Pattern[str] = re.compile(r"(?<![\w~])(" + "|".join(sorted(handlers)) + r")\s*\(")
    offsets: list[int] = []
    match: re.Match[str]
    for match in pattern.finditer(masked):
        before: str = masked[max(0, match.start() - 80):match.start()].rstrip()
        member: bool = before.endswith(".") or before.endswith("->")
        if not member and is_declaration(before):
            continue
        opening: int = match.end() - 1
        count: int = argument_count(masked[opening + 1:closing(masked, opening)])
        if count in handlers[match.group(1)]:
            offsets.append(match.start())
    return offsets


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
        elif character == ";" and depth <= 0:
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


def in_condition(masked: str, offset: int) -> bool:
    """Whether `offset` lies inside the parenthesised head of an if, while, for or switch."""
    depth: int = 0
    index: int = offset - 1
    while index >= 0:
        character: str = masked[index]
        if character in ";{}" and depth == 0:
            return False
        if character == ")":
            depth += 1
        elif character == "(":
            if depth == 0 and CONDITION_HEAD.search(masked[max(0, index - 16):index]):
                return True
            depth = max(0, depth - 1)
        index -= 1
    return False


def tail_ok(masked: str, offset: int) -> bool:
    if in_condition(masked, offset):
        return False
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


def findings_of(path: Path, relative: str,
                handlers: dict[str, frozenset[int]] | None = None) -> tuple[list[tuple[str, str]], list[str]]:
    source: str = path.read_text(encoding="utf-8-sig", errors="replace")
    masked: str = mask(source)
    lines: list[str] = source.split("\n")
    raws: list[tuple[str, str]] = []
    tails: list[str] = []
    match: re.Match[str]
    for match in RAW.finditer(masked):
        number: int = line_of(masked, match.start())
        raws.append(("raw", lines[number - 1].strip()))
    if handlers and relative not in OVERRIDE_SHIMS:
        offset: int
        for offset in overridable_calls(masked, handlers):
            number = line_of(masked, offset)
            raws.append(("override", lines[number - 1].strip()))
    for match in TAIL.finditer(masked):
        prefix: str = masked[max(0, match.start() - 40):match.start()]
        # The forms' own declarations (`void call_out_last(`), not calls.
        if re.search(r"\b(void|bool)\s+$", prefix):
            continue
        if not tail_ok(masked, match.start()):
            number = line_of(masked, match.start())
            tails.append(f"{relative}:{number}: tail: call_out_last not in tail position: {lines[number - 1].strip()}")
    return raws, tails


def scan(root: Path) -> list[str]:
    problems: list[str] = []
    handlers: dict[str, frozenset[int]] = overridable_handlers(root)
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
            raws, tails = findings_of(path, relative, handlers)
            kind: str
            text: str
            for kind, text in raws:
                what: str = "an overridable handler called directly" if kind == "override" else \
                    "application code invoked outside the call-out primitive"
                problems.append(f"{relative}: {kind}: {what}: {text}")
            problems.extend(tails)
    return problems


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT)
    arguments: argparse.Namespace = parser.parse_args()
    problems: list[str] = scan(arguments.root)
    problem: str
    for problem in problems:
        print(problem)
    print(f"check_call_outs: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

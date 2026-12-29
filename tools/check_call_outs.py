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
  `call_object_failing_fast(`, `call_object_refusing(` and
  `call_object_delivering(` (the handler gate, which only the event,
  delegate and primitive internals call), and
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

- own: a call-out from a member function of class X that passes a caller
  other than X's own (the audit's finding 1, 2026-12-10: set_theme ran a
  handler under a window's token while its own frame belonged to the
  ApplicationResources the handler could destroy, and read `this` after).
  The caller must be X's: `CallOutCaller::of(*this)`, a `.with(*this)`,
  the window's own cell (`CallOutCaller::of_window(`), or a held form. A
  member that forwards another object's caller says why X cannot be
  destroyed by the code it runs, on the line or the line before:
  `// own token: <reason>`. Free functions have no `this` and are not
  held to it. The sites that stood when the rule came are in
  manifests/call_out_own_token_baseline.txt (shrink-only, by file, member
  and caller; seeded with --write-baseline).

A name the raw rule reads that is not application code (a D-Bus signal's
`Bus::emit`, which sends a message and runs no handler of ours) says so on
the line or the line before: `// not a call-out: <reason>`.

There is no baseline for raw and tail: every site fails. Code that runs no application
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
    r"\bcall_object_refusing\s*\(|"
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
# The forms that take a caller (the tail and held forms take none).
CALLER_FORMS: re.Pattern[str] = re.compile(
    r"\bcall_out(?:_delivering|_to|_for|_gated|_gated_for|_relaying|_relaying_for)?\s*\(")
# A caller that is the member's own object, the window's own lifetime cell,
# or a held form.
OWN_CALLER: re.Pattern[str] = re.compile(r"\bthis\b|\bof_window\s*\(|\bheld_by_caller\s*\(")
OWN_EXEMPTION: re.Pattern[str] = re.compile(r"//\s*own token:")
NOT_A_CALL_OUT: re.Pattern[str] = re.compile(r"//\s*not a call-out:\s*\S")
BASELINE: str = "manifests/call_out_own_token_baseline.txt"
MEMBER_HEAD: re.Pattern[str] = re.compile(r"\b([A-Za-z_]\w*)\s*::\s*(~?[A-Za-z_]\w*)\s*\(")
CLASS_HEAD: re.Pattern[str] = re.compile(r"\b(?:class|struct)\b(?:\s+[A-Z_]{4,})*\s+([A-Za-z_]\w*)")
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


def first_argument(masked: str, opening: int) -> str:
    """The first argument of the call whose parenthesis opens at `opening`."""
    depth: int = 0
    index: int = opening + 1
    while index < len(masked):
        character: str = masked[index]
        if character in "([{":
            depth += 1
        elif character in ")]}":
            if depth == 0:
                break
            depth -= 1
        elif character == "," and depth == 0:
            break
        index += 1
    return " ".join(masked[opening + 1:index].split())


def head_of(masked: str, brace: int) -> str:
    """The text of the head before the block opened at `brace`."""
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
    return masked[start + 1:brace]


def enclosing_member(masked: str, offset: int) -> str | None:
    """`Class::member` for the member function around `offset`, or None in a
    free function (or outside any function)."""
    stack: list[int] = opened_blocks(masked, offset)
    kinds: list[str] = [block_kind(masked, brace) for brace in stack]
    if "function" not in kinds:
        return None
    level: int = len(kinds) - 1 - kinds[::-1].index("function")
    head: str = head_of(masked, stack[level])
    qualified: list[re.Match[str]] = list(MEMBER_HEAD.finditer(head))
    if qualified:
        return f"{qualified[-1].group(1)}::{qualified[-1].group(2)}"
    outer: int
    for outer in reversed(range(level)):
        found: re.Match[str] | None = CLASS_HEAD.search(head_of(masked, stack[outer]))
        if found is not None:
            name: re.Match[str] | None = re.search(r"(~?[A-Za-z_]\w*)\s*\([^()]*(?:\([^()]*\)[^()]*)*\)[^()]*$", head)
            member: str = name.group(1) if name is not None else "?"
            return f"{found.group(1)}::{member}"
    return None


def own_token_findings(masked: str, lines: list[str]) -> list[tuple[str, str, int]]:
    """(Class::member, caller, line) for each call-out from a member function
    that passes a caller not its own and carries no `// own token:` reason."""
    found: list[tuple[str, str, int]] = []
    match: re.Match[str]
    for match in CALLER_FORMS.finditer(masked):
        prefix: str = masked[max(0, match.start() - 40):match.start()]
        # The forms' own declarations (`bool call_out_to(`), not calls.
        if re.search(r"\b(void|bool)\s+$", prefix):
            continue
        caller: str = first_argument(masked, match.end() - 1)
        if OWN_CALLER.search(caller):
            continue
        number: int = line_of(masked, match.start())
        own_line: str = lines[number - 1] if number - 1 < len(lines) else ""
        before: str = lines[number - 2] if number >= 2 else ""
        if OWN_EXEMPTION.search(own_line) or OWN_EXEMPTION.search(before):
            continue
        member: str | None = enclosing_member(masked, match.start())
        if member is None:
            continue
        found.append((member, caller, number))
    return found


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
        before: str = lines[number - 2] if number >= 2 else ""
        if NOT_A_CALL_OUT.search(lines[number - 1]) or NOT_A_CALL_OUT.search(before):
            continue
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


def own_token_scan(root: Path) -> list[tuple[str, str, str, int]]:
    """(file, Class::member, caller, line) for every own-token finding."""
    found: list[tuple[str, str, str, int]] = []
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
            source: str = path.read_text(encoding="utf-8-sig", errors="replace")
            member: str
            caller: str
            number: int
            for member, caller, number in own_token_findings(mask(source), source.split("\n")):
                found.append((relative, member, caller, number))
    return found


def read_baseline(path: Path) -> set[tuple[str, str, str]] | None:
    """The baseline's (file, Class::member, caller) entries; None when it is missing."""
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
    rows: list[str] = sorted({f"{file}\t{member}\t{caller}" for file, member, caller, _ in found})
    header: str = ("# The call-out own-token baseline (tools/check_call_outs.py, rule own; the 2026-12-10 audit's "
                   "finding 1): member functions that call out under a caller not their own, as they stood when "
                   "the rule came. Shrink-only: drop a line when its site passes its own token or says why it "
                   "need not (`// own token: <reason>`); never add one for new code.\n")
    path.write_text(header + "".join(row + "\n" for row in rows), encoding="utf-8")


def own_token_problems(root: Path, baseline: Path) -> list[str]:
    known: set[tuple[str, str, str]] | None = read_baseline(baseline)
    if known is None:
        return [f"{baseline}: missing; seed it with --write-baseline (rule own)"]
    found: list[tuple[str, str, str, int]] = own_token_scan(root)
    problems: list[str] = []
    seen: set[tuple[str, str, str]] = set()
    file: str
    member: str
    caller: str
    number: int
    for file, member, caller, number in found:
        seen.add((file, member, caller))
        if (file, member, caller) not in known:
            problems.append(f"{file}:{number}: own: {member} calls out under a caller not its own ({caller}); "
                            "pass CallOutCaller::of(*this), or say `// own token: <reason>`")
    entry: tuple[str, str, str]
    for entry in sorted(known - seen):
        problems.append(f"{baseline}: baseline line {entry[0]} {entry[1]} {entry[2]} no longer matches; "
                        "remove it (shrink-only)")
    return problems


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
    parser.add_argument("--baseline", type=Path, help=f"the own-token baseline (default {BASELINE} under the root)")
    parser.add_argument("--write-baseline", action="store_true",
                        help="write the own-token baseline from the tree as it is, then check")
    arguments: argparse.Namespace = parser.parse_args()
    baseline: Path = arguments.baseline if arguments.baseline is not None else arguments.root / BASELINE
    if arguments.write_baseline:
        write_baseline(baseline, own_token_scan(arguments.root))
    problems: list[str] = scan(arguments.root) + own_token_problems(arguments.root, baseline)
    problem: str
    for problem in problems:
        print(problem)
    print(f"check_call_outs: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

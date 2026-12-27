#!/usr/bin/env python3
"""The ABI handle gate (the class of security audit H6, 2026-12-05): every
handle the stable C ABI hands a client is a generation-checked identity, so
a stale or forged one is refused instead of dereferenced.

H6 was a reply token that was the address of a stack object: a client that
kept it past its call wrote through a dangling pointer. The rules, read
lexically from the C headers and src/abi:

1. Every `void*` in include/gui_forms/c/*.h is classified in KINDS below:
   a client's own pointer the library hands back unread (`context`,
   `instance`, a parked failure's `owner` and `exception`), a caller's buffer the library fills (`table`), or a token
   the library issues. An unclassified one fails, so a new pointer in the
   ABI is a decision, not a default.
2. No handle typedef in those headers is a pointer: handles are integers
   (gf_object, gf_subscription and the like), each an identity with a
   generation.
3. Every function in src/abi that takes an issued token as a parameter
   either passes it to the token table's generation-checked lookup
   (`live_entry`) or forwards it, in one statement, to a function in the
   same file that does (called, or handed to a slot guard such as
   call_slot).
4. No issued token is cast to a pointer type anywhere in src/abi.

python3 -B tools/check_abi_handles.py [--root DIR]
"""

import argparse
import re
import sys
from pathlib import Path

# What each named `void*` in the C headers is.
CLIENT_POINTER = "client pointer"
CALLER_BUFFER = "caller buffer"
ISSUED_TOKEN = "issued token"
KINDS = {
    "context": CLIENT_POINTER,
    "instance": CLIENT_POINTER,
    "owner": CLIENT_POINTER,
    "exception": CLIENT_POINTER,
    "table": CALLER_BUFFER,
    "reply": ISSUED_TOKEN,
    "text": ISSUED_TOKEN,
}
# The token table's generation-checked lookup.
LOOKUP = "live_entry"

VOID_POINTER = re.compile(r"\bvoid\s*\*\s*(?:const\s+)?([A-Za-z_]\w*)")
POINTER_TYPEDEF = re.compile(r"\btypedef\s+(?:const\s+)?(?:struct\s+)?\w+\s*\*\s*(gf_\w+)\s*;")
FUNCTION_HEAD = re.compile(r"\b([A-Za-z_]\w*)\s*\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*(?:const\s*)?(?:noexcept\s*)?\{")


def strip_comments(text):
    """The text with comments and string literals blanked, line numbers kept."""
    def blank(match):
        return re.sub(r"[^\n]", " ", match.group(0))
    pattern = r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\''
    return re.sub(pattern, blank, text, flags=re.S)


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def header_findings(path, text):
    """Rules 1 and 2 over one C header."""
    findings = []
    code = strip_comments(text)
    for match in VOID_POINTER.finditer(code):
        name = match.group(1)
        if name not in KINDS:
            findings.append(f"{path}:{line_of(code, match.start())}: void* {name} is not classified in "
                            "check_abi_handles.KINDS (client pointer, caller buffer or issued token)")
    for match in POINTER_TYPEDEF.finditer(code):
        findings.append(f"{path}:{line_of(code, match.start())}: handle {match.group(1)} is a pointer; "
                        "ABI handles are generation-checked integers")
    return findings


def body_end(code, open_brace):
    """The offset just past the brace matching the one at `open_brace`."""
    depth = 0
    for at in range(open_brace, len(code)):
        if code[at] == "{":
            depth += 1
        elif code[at] == "}":
            depth -= 1
            if depth == 0:
                return at + 1
    return len(code)


def token_functions(code):
    """(name, token, body, line) for each function taking an issued token."""
    found = []
    tokens = [name for name, kind in KINDS.items() if kind == ISSUED_TOKEN]
    for match in FUNCTION_HEAD.finditer(code):
        parameters = match.group(2)
        for token in tokens:
            if re.search(r"\bvoid\s*\*\s*(?:const\s+)?" + token + r"\b", parameters):
                start = match.end() - 1
                found.append((match.group(1), token, code[start:body_end(code, start)], line_of(code, match.start())))
    return found


def source_findings(path, text):
    """Rules 3 and 4 over one source file."""
    findings = []
    code = strip_comments(text)
    for token in (name for name, kind in KINDS.items() if kind == ISSUED_TOKEN):
        for match in re.finditer(r"_cast\s*<[^<>;]*\*\s*>\s*\(\s*" + token + r"\s*\)", code):
            findings.append(f"{path}:{line_of(code, match.start())}: issued token {token} is cast to a pointer; "
                            f"look it up with {LOOKUP}")
    functions = token_functions(code)
    checked = set()
    for name, token, body, _ in functions:
        if re.search(r"\b" + LOOKUP + r"\s*\([^;]*\b" + token + r"\b", body):
            checked.add(name)
    grew = True
    while grew:
        grew = False
        for name, token, body, _ in functions:
            if name in checked:
                continue
            statements = body.split(";")
            for callee in list(checked):
                if any(re.search(r"\b" + callee + r"\b", statement) and re.search(r"\b" + token + r"\b", statement)
                       for statement in statements):
                    checked.add(name)
                    grew = True
                    break
    for name, token, _, line in functions:
        if name not in checked:
            findings.append(f"{path}:{line}: {name} takes issued token {token} without {LOOKUP} "
                            "(directly or through a function that calls it)")
    return findings


def check(root):
    findings = []
    for header in sorted((root / "include" / "gui_forms" / "c").glob("*.h")):
        findings += header_findings(header.relative_to(root), header.read_text(encoding="utf-8"))
    for source in sorted((root / "src" / "abi").rglob("*")):
        if source.suffix in (".cpp", ".hpp", ".h", ".inc") and source.is_file():
            findings += source_findings(source.relative_to(root), source.read_text(encoding="utf-8"))
    return findings


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    arguments = parser.parse_args()
    findings = check(arguments.root)
    for finding in findings:
        print(finding)
    if findings:
        print(f"check_abi_handles: {len(findings)} finding(s)", file=sys.stderr)
        return 1
    print("check_abi_handles: every ABI handle is generation-checked")
    return 0


if __name__ == "__main__":
    sys.exit(main())

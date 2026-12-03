#!/usr/bin/env python3
"""The generated code of two Release builds is the same, function by function (restructure check P3).

Run by the integrator on the M4 after building BEFORE and AFTER with identical flags. It runs llvm-objdump
and llvm-nm only; it compiles nothing:

  compare_codegen.py --objdump $(brew --prefix llvm@22)/bin/llvm-objdump \\
      BEFORE/libgui_forms_core.a AFTER/libgui_forms_core.a [more pairs: BEFORE/x.a AFTER/x.a ...]
  compare_codegen.py --full ...      lists every name (default: the first 40 of each kind)

Each archive is disassembled (-d -r --no-show-raw-insn). Every defined function's body is normalised
(addresses, local labels, and relocations to string literals and anonymous constants are blanked) and
hashed. Reported:
- functions whose normalised body differs (the failure the stage must explain or fix);
- functions present on one side only (an access-class helper that was not inlined shows up here);
- the instruction byte totals of both sides.
Exit 0 when every common function is identical and nothing new appeared, 1 otherwise.

Functions are matched by mangled name across the whole archive, so code moving between archive members
(a restructure moves code between translation units) does not matter. Bodies are kept per archive member,
which removes two artefacts of that matching (build 1 of the restructure, 2026-12-02):
- a linkonce function (an inline function, a template instantiation, an anonymous-namespace name used in
  several files) has one copy per member that emits it. Its hash is over the set of its distinct copies,
  not their concatenation in archive order, so how many members emit it, and in which order, is not a
  difference; a copy that changed still is;
- Mach-O puts a local section-start label (ltmp0) at the address of a member's first function, and objdump
  may print the body under that label, which hid the function (it showed as only-before or only-after
  when a split made it first in its file). A body under a local label is given to the global name
  objdump printed at the same address, else to the one llvm-nm reports there in the same member.
"""
from __future__ import annotations

import argparse
import collections
import hashlib
import os
import re
import subprocess
import sys

ADDRESS: re.Pattern[str] = re.compile(r"\b0x[0-9a-f]+\b|\b[0-9a-f]{6,}\b")
LOCAL: re.Pattern[str] = re.compile(r"\b(?:ltmp|Ltmp|LBB|LJTI|lCPI|LCPI|l_\.str|L\.str|\.L)[A-Za-z0-9_.$]*")
STRING_RELOCATION: re.Pattern[str] = re.compile(
    r"(R_[A-Z0-9_]+|ARM64_RELOC_[A-Z0-9_]+)\s+\S*(?:\.str|__cstring|l_\.|\.rodata)\S*")
NEAR_SYMBOL: re.Pattern[str] = re.compile(r"<[^<>]*\+[^<>]*>")
ADRP_SYMBOL: re.Pattern[str] = re.compile(r"^(adrp\s+\S+,\s+\S+\s+)<[^<>]+>")
MEMBER: re.Pattern[str] = re.compile(r"^(?:.*\()?([^()]+?)\)?:\s+file format\b")
LABEL: re.Pattern[str] = re.compile(r"^([0-9a-f]+) <(.+)>:\s*$")
LEADING_ADDRESS: re.Pattern[str] = re.compile(r"^\s*[0-9a-f]+:\s*")
NM_MEMBER: re.Pattern[str] = re.compile(r"^(?:.*\()?([^()]+?)\)?:\s*$")
NM_SYMBOL: re.Pattern[str] = re.compile(r"^([0-9a-f]+) ([TtWw]) (\S+)$")
SHOWN: int = 40

Bodies = dict[str, dict[str, list[str]]]


def is_local(name: str) -> bool:
    return LOCAL.fullmatch(name) is not None


def global_symbols(nm_text: str) -> dict[tuple[str, int], list[str]]:
    """(member, address) -> the named text symbols there, from `llvm-nm --defined-only -n` output."""
    table: dict[tuple[str, int], list[str]] = collections.defaultdict(list)
    member = ""
    for raw in nm_text.split("\n"):
        line = raw.rstrip()
        symbol = NM_SYMBOL.match(line)
        if symbol:
            if not is_local(symbol.group(3)):
                table[(member, int(symbol.group(1), 16))].append(symbol.group(3))
            continue
        heading = NM_MEMBER.match(line)
        if heading and line:
            member = heading.group(1)
    return table


def normalised(line: str) -> str:
    text = LEADING_ADDRESS.sub("", line)
    text = STRING_RELOCATION.sub(r"\1 <data>", text)
    # llvm-objdump annotates an adrp or branch target with the nearest symbol and an offset
    # (`<neighbour+0x40>`); when the neighbour moves in the layout the body reads as changed. Blanking
    # the annotation loses nothing: its hex is blanked anyway, a call to another function has no offset
    # and keeps its name, and a target inside the same function names that function on both sides.
    text = NEAR_SYMBOL.sub("<near>", text)
    # An adrp whose page starts exactly at a symbol is annotated with the bare name (`<_g>`, no offset).
    # Blanking it on adrp lines is safe: an adrp operand is a page, not a target, and the relocation
    # line that follows carries the real target.
    text = ADRP_SYMBOL.sub(r"\1<near>", text)
    text = LOCAL.sub("<local>", text)
    text = ADDRESS.sub("<addr>", text)
    return text.strip()


def parse(objdump_text: str, symbols: dict[tuple[str, int], list[str]]) -> tuple[Bodies, int]:
    """name -> {member: normalised body lines}, and the instruction byte count (4 bytes a line)."""
    bodies: Bodies = collections.defaultdict(dict)
    member = ""
    current: tuple[str, str] | None = None   # (name, member) receiving lines
    pending: list[tuple[int, str]] = []      # the labels at the current address, before any line
    text_bytes = 0
    for line in objdump_text.split("\n"):
        heading = MEMBER.match(line)
        if heading:
            member = heading.group(1)
            current = None
            pending = []
            continue
        if line.startswith("Disassembly of section"):
            current = None
            pending = []
            continue
        label = LABEL.match(line)
        if label:
            address, name = int(label.group(1), 16), label.group(2)
            if current is None or bodies[current[0]].get(current[1]):
                pending = []
            pending.append((address, name))
            named = [label_name for label_address, label_name in pending
                     if label_address == address and not is_local(label_name)]
            if not named:
                named = symbols.get((member, address), [])
            target = named[-1] if named else name
            current = (target, member)
            bodies[target].setdefault(member, [])
            continue
        if current is not None and line.strip():
            bodies[current[0]][current[1]].append(normalised(line))
            text_bytes += 4
    return bodies, text_bytes


def digests(bodies: Bodies) -> dict[str, str]:
    """name -> a hash over the set of its distinct non-empty copies; local labels are left out."""
    result: dict[str, str] = {}
    for name, copies in bodies.items():
        if is_local(name):
            continue
        distinct = sorted({hashlib.sha256("\n".join(lines).encode()).hexdigest()
                           for lines in copies.values() if lines})
        if distinct:
            result[name] = hashlib.sha256("\n".join(distinct).encode()).hexdigest()
    return result


def functions(objdump: str, nm: str, archive: str) -> tuple[dict[str, str], int]:
    disassembly = subprocess.run([objdump, "-d", "-r", "--no-show-raw-insn", archive],
                                 capture_output=True, text=True, check=True).stdout
    listing = subprocess.run([nm, "--defined-only", "-n", archive],
                             capture_output=True, text=True, check=True).stdout
    bodies, text_bytes = parse(disassembly, global_symbols(listing))
    return digests(bodies), text_bytes


def nm_beside(objdump: str, nm: str | None) -> str:
    """The llvm-nm to run: `nm` when given, else the one beside `objdump`, else llvm-nm on the path."""
    if nm:
        return nm
    folder = os.path.dirname(objdump)
    return os.path.join(folder, "llvm-nm") if folder else "llvm-nm"


def compare(before: dict[str, str], after: dict[str, str]) -> tuple[list[str], list[str], list[str]]:
    """The names whose bodies differ, the names only before, and the names only after."""
    differ = sorted(name for name in before.keys() & after.keys() if before[name] != after[name])
    return differ, sorted(before.keys() - after.keys()), sorted(after.keys() - before.keys())


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--objdump", default="llvm-objdump")
    parser.add_argument("--nm", default=None, help="llvm-nm (default: beside --objdump)")
    parser.add_argument("--full", action="store_true", help=f"list every name, not the first {SHOWN} of each kind")
    parser.add_argument("pairs", nargs="+")
    arguments = parser.parse_args(argv)
    if len(arguments.pairs) % 2:
        parser.error("give BEFORE AFTER pairs")
    nm = nm_beside(arguments.objdump, arguments.nm)
    bad = 0
    for before, after in zip(arguments.pairs[0::2], arguments.pairs[1::2]):
        functions_before, bytes_before = functions(arguments.objdump, nm, before)
        functions_after, bytes_after = functions(arguments.objdump, nm, after)
        differ, gone, new = compare(functions_before, functions_after)
        print(f"{before} -> {after}: {len(functions_before)} / {len(functions_after)} functions, "
              f"~{bytes_before} / ~{bytes_after} instruction bytes")
        print(f"  differ {len(differ)}  only-before {len(gone)}  only-after {len(new)}")
        for title, names in (("differ", differ), ("only-before", gone), ("only-after", new)):
            for name in names if arguments.full else names[:SHOWN]:
                print(f"    {title}: {name}")
        bad += len(differ) + len(new)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

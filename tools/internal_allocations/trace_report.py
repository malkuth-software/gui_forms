#!/usr/bin/env python3
"""The internal-allocation gate, runtime leg: judges the records of
tools/internal_allocation_trace (gui_forms_internal_allocation_trace) by
the static leg's rule (rules.py).

Each record is one call of the trace program's own global operator new,
with its call stack, innermost first. The frames of the trace program's
recording (internal_allocation_trace::, operator new) are dropped; the
innermost first-party frame F is the function that allocated; the frame
just inside it says through what (a standard owner, or 'direct' when F
called operator new itself). A record with no first-party frame is not
ours (libc++'s own start-up, the program's main). A record whose frames
inside F include our runtime is allowed, as are the static leg's
membrane and os_contract allowances.

    gui_forms_internal_allocation_trace trace.txt
    python3 -B tools/internal_allocations/trace_report.py trace.txt [--symbolizer <llvm-symbolizer>] [--report]

Prints one line per distinct violation with its count and bytes, and
exits 1 when there is any (0 with --report). It needs the program's
symbols, so run it on the unstripped build tree's program.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from internal_allocations import rules  # noqa: E402

RECORDING_FRAMES: tuple[str, ...] = ('internal_allocation_trace::', 'operator new', 'stxlib::capture_stack_trace')


@dataclass
class Trace:
    """A trace file's program, slide and records."""
    program: str = ''
    slide: int = 0
    records: list[tuple[int, list[int]]] = field(default_factory=list)
    dropped: int = 0


def read_trace(path: Path) -> Trace:
    """Parses the trace program's output."""
    trace: Trace = Trace()
    line: str
    for line in path.read_text(encoding='utf-8').splitlines():
        parts: list[str] = line.split()
        if not parts:
            continue
        if parts[0] == 'exe':
            trace.program = line[4:].strip()
        elif parts[0] == 'slide':
            trace.slide = int(parts[1], 16)
        elif parts[0] == 'alloc':
            trace.records.append((int(parts[1]), [int(text, 16) for text in parts[2:]]))
        elif parts[0] == 'dropped':
            trace.dropped = int(parts[1])
    return trace


def symbolize(program: str, addresses: list[int], symbolizer: str) -> dict[int, str]:
    """Each unslid return address's function, demangled, through
    llvm-symbolizer (a return address names the instruction after the
    call, so the address before it is asked)."""
    names: dict[int, str] = {}
    if not addresses:
        return names
    request: str = ''.join(f'0x{address - 1:x}\n' for address in addresses)
    process: subprocess.CompletedProcess[str] = subprocess.run(
        [symbolizer, f'--obj={program}', '--functions=linkage', '--demangle', '--no-inlines'],
        input=request, stdout=subprocess.PIPE, text=True, check=True)
    blocks: list[str] = [block for block in process.stdout.split('\n\n') if block.strip()]
    address: int
    block: str
    for address, block in zip(addresses, blocks):
        names[address] = block.strip().splitlines()[0]
    return names


def judge(config: rules.Config, frames: list[str]) -> tuple[str, str] | None:
    """(function, via) of a record that breaks the rule, else None."""
    kept: list[str] = [frame for frame in frames if not frame.startswith(RECORDING_FRAMES)]
    index: int
    frame: str
    for index, frame in enumerate(kept):
        if rules.is_runtime(config, frame, ''):
            return None
        name: str = rules.qualified_name(frame)
        first_party: bool = (rules.any_match(config.first_party_names, name) and
                             not any_match_foreign(config, name))
        if not first_party:
            continue
        via: str = 'direct' if index == 0 else rules.owner_of(kept[index - 1])
        if rules.allowed(config, frame, via, '_Znwm'):
            return None
        return frame, via
    return None


def any_match_foreign(config: rules.Config, name: str) -> bool:
    """Whether a name is foreign whatever its scope."""
    foreign: bool = rules.any_match(config.foreign_names, name)
    return foreign


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('trace', type=Path)
    parser.add_argument('--symbolizer', default=os.environ.get('LLVM_SYMBOLIZER', '') or
                        shutil.which('llvm-symbolizer') or '')
    parser.add_argument('--report', action='store_true')
    parser.add_argument('--membrane-types', type=Path)
    parser.add_argument('--membrane-functions', type=Path)
    options: argparse.Namespace = parser.parse_args(arguments)
    if not options.symbolizer:
        print('trace_report: llvm-symbolizer not found (--symbolizer or LLVM_SYMBOLIZER)', file=sys.stderr)
        return 2
    config: rules.Config = rules.load_config(rules.HERE, options.membrane_types, options.membrane_functions)
    trace: Trace = read_trace(options.trace)
    addresses: list[int] = sorted({address - trace.slide for _, frames in trace.records for address in frames})
    names: dict[int, str] = symbolize(trace.program, addresses, options.symbolizer)
    tally: dict[tuple[str, str], list[int]] = {}
    bytes_asked: int
    frames: list[int]
    for bytes_asked, frames in trace.records:
        spelled: list[str] = [names.get(address - trace.slide, '??') for address in frames]
        found: tuple[str, str] | None = judge(config, spelled)
        if found is not None:
            entry: list[int] = tally.setdefault(found, [0, 0])
            entry[0] += 1
            entry[1] += bytes_asked
    key: tuple[str, str]
    for key in sorted(tally):
        print(f'{key[0]}  ->  {key[1]}  ->  operator new  ({tally[key][0]} calls, {tally[key][1]} bytes)')
    print(f'internal allocation trace: {len(trace.records)} records, {trace.dropped} dropped, '
          f'{len(tally)} violations')
    if tally and not options.report:
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

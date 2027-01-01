#!/usr/bin/env python3
"""Optimization lint over AArch64 Mach-O objects (macOS arm64 builds).

Three passes over `llvm-objdump --disassemble` output, one finding list:

  spill     a load or store relative to the stack inside an innermost loop,
            outside the prologue and epilogue. The stack base is `sp`; `x29`
            counts as a stack base only when the function's prologue makes it
            the frame pointer (`add x29, sp, #n` or `mov x29, sp`). An address
            built from sp in another register (`add x8, sp, #8`) is not
            followed, so the pass undercounts rather than guesses. Not
            reported (counted instead): loops that call out, where stack
            traffic is mostly address-taken locals kept for the callee; byte
            stores and loads sharing one slot (a small string's size byte,
            an optional's engaged flag); objects of the localizable plugin,
            a build-time tool (DEFAULT_EXCLUDES).
  reload    a load whose base register the loop never writes and whose offset
            is constant (the same address every iteration), flagged only when
            the loop also stores through a different base register: the
            aliasing case, where the compiler reloads because the store might
            have changed the value. A load from an address the loop also
            stores to (a counter kept in memory) is not flagged. Loops that
            call out are skipped (a call forces the reload on its own) and
            counted; acquire and exclusive
            loads are never candidates; stores to the stack do not count as
            the aliasing store.
  unwind    inside a function the exception facts mark noexcept: calls to
            `___cxa_*`, `__Unwind_Resume` and the standard library's
            `__throw_*` helpers, and a compact-unwind entry with a personality
            and an LSDA. A noexcept function's implicit terminate pad
            (`___clang_call_terminate`, std::terminate, `___cxa_begin_catch`
            directly followed by terminate) is expected compiler output and
            is classified `terminate` apart from real machinery (`throw`,
            `catch`, `resume`). Static-init guards and atexit are not
            unwind machinery and are ignored.

Loops are natural loops on the function's control-flow graph: basic blocks
split at branches (b, b.cond, cbz, cbnz, tbz, tbnz; a relocated b is a tail
call) and their targets, a back edge being an edge whose target dominates its
source. Backward branches alone are not loops: block placement lays loop
exits and inlined cleanup chains out as branches to lower addresses, and on
a sample object half the [target, branch] regions overlapped. A retreating
edge whose target does not dominate its source is an irreducible cycle; it is
counted, and a loop holding one of its blocks is skipped. Innermost means the
loop holds no other loop header.

The exception facts (tools/exception_graph, N records) name functions by USR
and qualified name, without mangled names or parameters. A symbol maps to a
fact when its demangled qualified name (return type, parameters, template
arguments of the function itself, `std::__1::` and ABI tags removed) equals a
fact's qualified name; a second key drops every template argument list. A
key maps only when every fact with that key agrees on noexcept, so an
overload set that mixes noexcept and throwing functions maps nothing (counted
as ambiguous) instead of guessing.

Usage:
  python3 -B tools/opt_lint/opt_lint.py run --build DIR [--facts DIR] --out DIR
      [--scope all|library] [--jobs N] [--objdump PATH] [--cxxfilt PATH]
      [--exclude REGEX]...
Writes DIR/opt_lint.json (every finding, the objects read, and the unwind
evidence of every function, so `check --facts` can run the unwind pass later
without the objects) and DIR/opt_lint_summary.txt. `--scope library` skips
the objects of programs, labs, the Gallery model and test kits
(LIBRARY_EXCLUDES); CI and the baseline use it.
  python3 -B tools/opt_lint/opt_lint.py check --json FILE
      [--baseline FILE] [--passes spill,reload,unwind] [--facts DIR|FILE]
      [--write-baseline [--reason TEXT]]
The gate (README.md): compares the findings of the chosen passes with the
reviewed baseline (tools/opt_lint/baseline.txt). A finding without a line
fails (NEW), a line without a finding fails (STALE: the baseline only
shrinks), a line whose reason is TODO or empty fails (UNREVIEWED). With
--facts it first recomputes the unwind findings from the stored evidence.
--write-baseline drops stale lines and adds new findings with --reason (TODO
when none, which still fails). Exit status: 0 clean, 1 findings, 2 usage.
  python3 -B tools/opt_lint/opt_lint.py resummarise --json FILE --out DIR
      [--facts DIR|FILE --symbols FILE] [--cxxfilt PATH]
Reclassifies an earlier result's unwind findings and, given the facts and a
symbol list, recomputes the mapping coverage, without reading objects.
"""

from __future__ import annotations

import argparse
import collections
import concurrent.futures
import gzip
import json
import os
import re
import subprocess
import sys
import time

LLVM_BIN = '/opt/homebrew/opt/llvm@23/bin'

# ---------------------------------------------------------------------------
# Parsing llvm-objdump output

FUNCTION_RE = re.compile(r'^([0-9a-f]+) <(.+)>:\s*$')
LABEL_RE = re.compile(r'^<(L\d+)>:\s*$')
INSN_RE = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')
RELOC_RE = re.compile(r'^\s*([0-9a-f]+):\s+((?:ARM64|X86_64|GENERIC)_RELOC_\w+)\s+(\S+)')
TARGET_RE = re.compile(r'<(L\d+)>\s*$')
MEM_RE = re.compile(r'\[([a-z][a-z0-9]*)(?:,\s*([^\]]+))?\](!)?(?:,\s*(#-?(?:0x)?[0-9a-f]+|x\d+))?')


class Insn:
    __slots__ = ('addr', 'mnem', 'ops', 'reloc', 'target')

    def __init__(self, addr: int, mnem: str, ops: str) -> None:
        self.addr = addr
        self.mnem = mnem
        self.ops = ops
        self.reloc = None   # symbol of a relocation on this instruction
        self.target = None  # branch target address (resolved label)

    def line(self) -> str:
        text = '%x: %s %s' % (self.addr, self.mnem, self.ops)
        if self.reloc:
            text += ' -> ' + self.reloc
        return text.rstrip()


class Function:
    def __init__(self, name: str, addr: int) -> None:
        self.name = name
        self.addr = addr
        self.insns: list[Insn] = []


def parse_disassembly(text: str) -> list[Function]:
    """Functions of `llvm-objdump -d -r --symbolize-operands
    --no-show-raw-insn` output, with relocations and branch labels resolved."""
    functions: list[Function] = []
    current = None
    pending: list[str] = []
    labels: dict[str, int] = {}
    wanted: list[tuple[Insn, str]] = []
    by_addr: dict[int, Insn] = {}

    def finish() -> None:
        for insn, label in wanted:
            if label in labels:
                insn.target = labels[label]

    for raw in text.splitlines():
        match = FUNCTION_RE.match(raw)
        if match:
            if current is not None:
                finish()
            current = Function(match.group(2), int(match.group(1), 16))
            functions.append(current)
            pending, labels, wanted, by_addr = [], {}, [], {}
            continue
        if current is None:
            continue
        match = LABEL_RE.match(raw)
        if match:
            pending.append(match.group(1))
            continue
        match = RELOC_RE.match(raw)
        if match:
            insn = by_addr.get(int(match.group(1), 16))
            if insn is not None and insn.reloc is None:
                insn.reloc = match.group(3)
            continue
        match = INSN_RE.match(raw)
        if not match:
            continue
        ops = match.group(3).split(';', 1)[0].strip()
        insn = Insn(int(match.group(1), 16), match.group(2), ops)
        for label in pending:
            labels[label] = insn.addr
        pending = []
        target = TARGET_RE.search(ops)
        if target:
            wanted.append((insn, target.group(1)))
        by_addr[insn.addr] = insn
        current.insns.append(insn)
    if current is not None:
        finish()
    return functions


SYMBOL_RE = re.compile(r'^([0-9a-f]+)\s+(.{7})\s+(\S+)\s+(\S+)\s*$')


def parse_symbols(text: str) -> dict[int, str]:
    """Best symbol name per text address from `llvm-objdump -t`: a real name
    beats the assembler's ltmpN and lN/LN locals that objdump may print."""
    best: dict[int, str] = {}
    for raw in text.splitlines():
        match = SYMBOL_RE.match(raw)
        if not match or not match.group(3).startswith('__TEXT,__text'):
            continue
        addr, name = int(match.group(1), 16), match.group(4)
        if _is_local_label(name):
            best.setdefault(addr, name)
        elif addr not in best or _is_local_label(best[addr]):
            best[addr] = name
    return best


def _is_local_label(name: str) -> bool:
    return name.startswith(('ltmp', 'l_', 'L', 'lCPI', 'lJTI'))


def parse_unwind(text: str) -> dict[int, dict]:
    """Compact-unwind entries with a personality: start address -> details."""
    entries: dict[int, dict] = {}
    start = None
    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith('start:'):
            start = int(line.split()[1], 16)
        elif start is not None and line.startswith('personality function:'):
            entries.setdefault(start, {})['personality'] = line.split()[-1]
        elif start is not None and line.startswith('LSDA:'):
            entries.setdefault(start, {})['lsda'] = line.split()[-1]
    return {addr: entry for addr, entry in entries.items() if 'lsda' in entry}


# ---------------------------------------------------------------------------
# Instruction classes

def base_mnem(mnem: str) -> str:
    """`ld1.4s` -> `ld1`; branch conditions keep their suffix (`b.ne`)."""
    if mnem.startswith('b.'):
        return mnem
    return mnem.split('.', 1)[0]


LOADS = {'ldr', 'ldur', 'ldp', 'ldnp', 'ldrb', 'ldrh', 'ldrsb', 'ldrsh', 'ldrsw', 'ldurb', 'ldurh', 'ldursb',
         'ldursh', 'ldursw', 'ldpsw', 'ld1', 'ld2', 'ld3', 'ld4', 'ld1r', 'ld2r', 'ld3r', 'ld4r'}
ORDERED_LOADS = {'ldar', 'ldarb', 'ldarh', 'ldapr', 'ldaprb', 'ldaprh', 'ldapur', 'ldapurb', 'ldapurh',
                 'ldxr', 'ldxrb', 'ldxrh', 'ldaxr', 'ldaxrb', 'ldaxrh', 'ldxp', 'ldaxp'}
STORES = {'str', 'stur', 'stp', 'stnp', 'strb', 'strh', 'sturb', 'sturh', 'st1', 'st2', 'st3', 'st4',
          'stlr', 'stlrb', 'stlrh', 'stlur', 'stlurb', 'stlurh'}
EXCLUSIVE_STORES = {'stxr', 'stxrb', 'stxrh', 'stlxr', 'stlxrb', 'stlxrh', 'stxp', 'stlxp'}
PAIR_LOADS = {'ldp', 'ldnp', 'ldpsw', 'ldxp', 'ldaxp'}
BACK_BRANCHES = {'b', 'cbz', 'cbnz', 'tbz', 'tbnz'}
UNCONDITIONAL = {'b', 'br', 'ret', 'retaa', 'retab', 'braa', 'brab', 'braaz', 'brabz'}
RETURNS = {'ret', 'retaa', 'retab'}
CALLS = {'bl', 'blr', 'blraa', 'blrab', 'blraaz', 'blrabz'}
NO_WRITE = {'cmp', 'cmn', 'tst', 'ccmp', 'ccmn', 'fcmp', 'fcmpe', 'fccmp', 'fccmpe', 'prfm', 'prfum', 'nop',
            'dmb', 'dsb', 'isb', 'hint', 'brk', 'udf', 'yield', 'msr', 'bti', 'pacibsp', 'paciasp', 'autibsp',
            'autiasp', 'cbz', 'cbnz', 'tbz', 'tbnz', 'b', 'br', 'ret', 'retaa', 'retab', 'clrex', 'sev', 'wfe',
            'wfi', 'csdb'}
ATOMIC_SECOND = re.compile(r'^(swp|ld(add|clr|eor|set|smax|smin|umax|umin))(a|l|al)?(b|h)?$')
STORE_ATOMIC = re.compile(r'^st(add|clr|eor|set|smax|smin|umax|umin)(l)?(b|h)?$')
CALLER_SAVED = {'x%d' % n for n in range(19)} | {'x30'}
GPR_RE = re.compile(r'^[wx](\d+)$')


def is_branch(mnem: str) -> bool:
    return mnem.startswith('b.') or base_mnem(mnem) in BACK_BRANCHES


def gpr(token: str) -> str | None:
    """`w8` and `x8` -> `x8`; fp/lr -> x29/x30; anything else -> None."""
    token = token.strip().lstrip('{').rstrip('}')
    if token in ('fp',):
        return 'x29'
    if token in ('lr',):
        return 'x30'
    match = GPR_RE.match(token)
    return 'x' + match.group(1) if match else None


def operands(ops: str) -> list[str]:
    """Top-level comma-separated operands (brackets and braces kept whole)."""
    parts, depth, current = [], 0, ''
    for char in ops:
        if char in '[{':
            depth += 1
        elif char in ']}':
            depth -= 1
        if char == ',' and depth == 0:
            parts.append(current.strip())
            current = ''
        else:
            current += char
    if current.strip():
        parts.append(current.strip())
    return parts


class Mem:
    __slots__ = ('base', 'offset', 'writeback', 'constant')

    def __init__(self, base: str, offset: str | None, writeback: bool, constant: bool) -> None:
        self.base = base
        self.offset = offset
        self.writeback = writeback
        self.constant = constant


def memory(insn: Insn) -> Mem | None:
    match = MEM_RE.search(insn.ops)
    if not match:
        return None
    base = match.group(1)
    base = 'sp' if base == 'sp' else (gpr(base) or base)
    offset = match.group(2)
    writeback = bool(match.group(3)) or match.group(4) is not None
    constant = offset is None or offset.strip().startswith('#')
    return Mem(base, offset, writeback, constant)


def writes(insn: Insn) -> set[str]:
    """General-purpose registers an instruction writes (x-normalised)."""
    mnem = base_mnem(insn.mnem)
    out: set[str] = set()
    if mnem in CALLS:
        return set(CALLER_SAVED)
    mem = memory(insn) if '[' in insn.ops else None
    if mem is not None and mem.writeback and mem.base != 'sp':
        out.add(mem.base)
    if mnem.startswith('b.') or mnem in NO_WRITE or STORE_ATOMIC.match(mnem):
        return out
    parts = operands(insn.ops)
    if not parts:
        return out
    if mnem in STORES:
        return out
    if mnem in EXCLUSIVE_STORES:
        first = gpr(parts[0])
        if first:
            out.add(first)
        return out
    if ATOMIC_SECOND.match(mnem):
        if len(parts) > 1 and gpr(parts[1]):
            out.add(gpr(parts[1]))
        return out
    if mnem in PAIR_LOADS or mnem.startswith('casp'):
        for part in parts[:2]:
            if gpr(part):
                out.add(gpr(part))
        return out
    if mnem in ('ld1', 'ld2', 'ld3', 'ld4', 'st1', 'st2', 'st3', 'st4'):
        return out
    first = gpr(parts[0])
    if first:
        out.add(first)
    return out


# ---------------------------------------------------------------------------
# Prologue, epilogue, loops

def _prologue_insn(insn: Insn) -> bool:
    mnem, ops = base_mnem(insn.mnem), insn.ops.replace(' ', '')
    if mnem in ('pacibsp', 'paciasp', 'bti'):
        return True
    if mnem == 'sub' and ops.startswith('sp,sp,'):
        return True
    if mnem in ('stp', 'str', 'stur') and '[sp' in ops:
        return True
    if mnem == 'add' and ops.startswith('x29,sp'):
        return True
    if mnem == 'mov' and ops == 'x29,sp':
        return True
    return False


def _epilogue_insn(insn: Insn) -> bool:
    mnem, ops = base_mnem(insn.mnem), insn.ops.replace(' ', '')
    if mnem in ('autibsp', 'autiasp'):
        return True
    if mnem == 'add' and ops.startswith('sp,sp,'):
        return True
    if mnem in ('ldp', 'ldr', 'ldur') and '[sp' in ops:
        return True
    if mnem in ('mov', 'sub') and ops.startswith('sp,x29'):
        return True
    return False


def frame(function: Function) -> tuple[set[int], bool]:
    """Indexes of prologue and epilogue instructions; whether x29 is the
    frame base."""
    excluded: set[int] = set()
    fp_base = False
    insns = function.insns
    index = 0
    while index < len(insns) and _prologue_insn(insns[index]):
        ops = insns[index].ops.replace(' ', '')
        if ops.startswith('x29,sp'):
            fp_base = True
        excluded.add(index)
        index += 1
    for end, insn in enumerate(insns):
        mnem = base_mnem(insn.mnem)
        if mnem in RETURNS or (mnem == 'b' and insn.reloc):
            back = end - 1
            while back >= 0 and back not in excluded and _epilogue_insn(insns[back]):
                excluded.add(back)
                back -= 1
    return excluded, fp_base


class Loop:
    __slots__ = ('header', 'latches', 'indexes')

    def __init__(self, header: int, latches: list[int], indexes: list[int]) -> None:
        self.header = header    # address of the loop header
        self.latches = latches  # addresses of the back-edge branches
        self.indexes = indexes  # instruction indexes of the body, in order

    def name(self) -> str:
        return '%x<-%s' % (self.header, ','.join('%x' % a for a in self.latches))


def blocks(function: Function) -> tuple[list[tuple[int, int]], list[list[int]]]:
    """Basic blocks as (first, last) instruction indexes and their successor
    lists. A relocated b is a tail call (no successor); bl falls through; an
    indirect br (a jump table) gets every block nothing else reaches, which
    over-approximates the table and keeps the dominators sound."""
    insns = function.insns
    if not insns:
        return [], []
    index_of = {insn.addr: i for i, insn in enumerate(insns)}
    leaders = {0}
    for i, insn in enumerate(insns):
        mnem = base_mnem(insn.mnem)
        ends = is_branch(insn.mnem) or mnem in UNCONDITIONAL
        if ends and i + 1 < len(insns):
            leaders.add(i + 1)
        if is_branch(insn.mnem) and insn.reloc is None and insn.target in index_of:
            leaders.add(index_of[insn.target])
    starts = sorted(leaders)
    spans = [(start, (starts[n + 1] - 1) if n + 1 < len(starts) else len(insns) - 1)
             for n, start in enumerate(starts)]
    block_of = {start: n for n, (start, _end) in enumerate(spans)}
    succ: list[list[int]] = []
    indirect = []
    for n, (_start, end) in enumerate(spans):
        insn = insns[end]
        mnem = base_mnem(insn.mnem)
        out = []
        if is_branch(insn.mnem) and insn.reloc is None and insn.target in index_of:
            out.append(block_of[index_of[insn.target]])
        if mnem == 'br' or mnem.startswith('bra'):
            indirect.append(n)
        falls = not (mnem in UNCONDITIONAL or (mnem == 'b'))
        if falls and n + 1 < len(spans):
            out.append(n + 1)
        succ.append(sorted(set(out)))
    if indirect:
        has_pred = {t for out in succ for t in out}
        orphans = [n for n in range(1, len(spans)) if n not in has_pred]
        for n in indirect:
            succ[n] = sorted(set(succ[n]) | set(orphans))
    return spans, succ


def dominators(succ: list[list[int]]) -> tuple[list[int], list[int]]:
    """Immediate dominators (Cooper, Harvey, Kennedy) and the reverse
    postorder; unreachable blocks get idom -1."""
    count = len(succ)
    order, seen = [], [False] * count
    stack = [(0, iter(succ[0]))] if count else []
    if count:
        seen[0] = True
    while stack:
        node, children = stack[-1]
        for child in children:
            if not seen[child]:
                seen[child] = True
                stack.append((child, iter(succ[child])))
                break
        else:
            stack.pop()
            order.append(node)
    rpo = order[::-1]
    position = {node: n for n, node in enumerate(rpo)}
    preds: list[list[int]] = [[] for _ in range(count)]
    for node in rpo:
        for child in succ[node]:
            preds[child].append(node)
    idom = [-1] * count
    if count:
        idom[0] = 0
    changed = True
    while changed:
        changed = False
        for node in rpo[1:]:
            new = -1
            for pred in preds[node]:
                if idom[pred] == -1:
                    continue
                if new == -1:
                    new = pred
                    continue
                a, b = pred, new
                while a != b:
                    while position[a] > position[b]:
                        a = idom[a]
                    while position[b] > position[a]:
                        b = idom[b]
                new = a
            if new != idom[node]:
                idom[node] = new
                changed = True
    return idom, rpo


def _dominates(idom: list[int], a: int, b: int) -> bool:
    while True:
        if a == b:
            return True
        if b == 0 or idom[b] == -1:
            return False
        b = idom[b]


def loops(function: Function) -> tuple[list[Loop], dict[str, int]]:
    """Innermost natural loops and the counts of what was skipped.

    A back edge is an edge u -> h where h dominates u; the loop of h is every
    block that reaches a latch without passing h. A retreating edge (to a
    block still on the depth-first stack) whose target does not dominate its
    source is an irreducible cycle: counted, and any loop holding one of its
    blocks is skipped. A loop is innermost when it holds no other header."""
    spans, succ = blocks(function)
    stats = {'loops': 0, 'innermost': 0, 'irreducible': 0, 'outer': 0}
    if not spans:
        return [], stats
    idom, _rpo = dominators(succ)
    # Retreating edges by an explicit depth-first walk.
    on_stack, seen = [False] * len(spans), [False] * len(spans)
    retreating = []
    stack = [(0, iter(succ[0]))]
    seen[0] = on_stack[0] = True
    while stack:
        node, children = stack[-1]
        for child in children:
            if on_stack[child]:
                retreating.append((node, child))
            elif not seen[child]:
                seen[child] = on_stack[child] = True
                stack.append((child, iter(succ[child])))
                break
        else:
            on_stack[node] = False
            stack.pop()
    preds: list[list[int]] = [[] for _ in spans]
    for node, out in enumerate(succ):
        for child in out:
            preds[child].append(node)
    latches: dict[int, list[int]] = collections.defaultdict(list)
    irreducible_blocks: set[int] = set()
    for source, target in retreating:
        if _dominates(idom, target, source):
            latches[target].append(source)
        else:
            stats['irreducible'] += 1
            irreducible_blocks.update((source, target))
    bodies = {}
    for header, sources in latches.items():
        body = {header}
        work = [s for s in sources if s != header]
        body.update(work)
        while work:
            node = work.pop()
            for pred in preds[node]:
                if pred not in body and idom[pred] != -1:
                    body.add(pred)
                    work.append(pred)
        bodies[header] = body
    stats['loops'] = len(bodies)
    result = []
    for header, body in sorted(bodies.items(), key=lambda item: spans[item[0]][0]):
        if any(other != header and other in body for other in bodies):
            stats['outer'] += 1
            continue
        if body & irreducible_blocks:
            stats['irreducible_skipped'] = stats.get('irreducible_skipped', 0) + 1
            continue
        stats['innermost'] += 1
        indexes = [i for n in sorted(body) for i in range(spans[n][0], spans[n][1] + 1)]
        result.append(Loop(function.insns[spans[header][0]].addr,
                           sorted(function.insns[spans[s][1]].addr for s in latches[header]), indexes))
    return result, stats


# ---------------------------------------------------------------------------
# Passes

def stack_access(insn: Insn, fp_base: bool) -> bool:
    mnem = base_mnem(insn.mnem)
    if mnem not in LOADS and mnem not in STORES:
        return False
    mem = memory(insn)
    return mem is not None and (mem.base == 'sp' or (fp_base and mem.base == 'x29'))


BYTE_STORES = {'strb', 'sturb'}
BYTE_LOADS = {'ldrb', 'ldrsb', 'ldurb', 'ldursb'}
# Object files of build-time tools that are not shipped code.
DEFAULT_EXCLUDES = [r'/localizable_plugin/']
# `--scope library`: the shipped libraries only. Programs (the form compiler,
# the icon generator, the probes and checkers), labs, the Gallery model (a
# demonstration consumer), the demo controls and the ABI conformance kit (a
# test kit) are skipped, and so are fetched or packaged dependencies. It keeps
# the CI step inside its one-minute budget (README.md, "CI").
LIBRARY_EXCLUDE_TARGETS = ['gui_forms_gallery_shell', 'gui_forms_gallery_controls', 'gui_forms_gallery_graphics',
                           'gui_forms_demo_controls', 'gui_forms_abi_conformance_kit',
                           'gui_forms_lab', 'gui_forms_form_compiler', 'gui_forms_stock_icon_generator',
                           'gui_forms_lamp_keys', 'gui_forms_theme_check', 'gui_forms_preview_capture',
                           'gui_forms_attach']
LIBRARY_EXCLUDES = [r'/_deps/', r'/stx-package-build/',
                    r'/CMakeFiles/(%s)\.dir/' % '|'.join(LIBRARY_EXCLUDE_TARGETS),
                    r'/CMakeFiles/\w+_lab(_model)?\.dir/', r'/CMakeFiles/\w+_probe\w*\.dir/']


def without_byte_slots(hits: list[Insn]) -> list[Insn]:
    """Drops byte stores and byte loads that share a stack slot with each
    other: a local object's flag byte (a small string's size byte, an
    optional's engaged flag) written and read in place, not a spill."""
    slots: dict[tuple, set[str]] = collections.defaultdict(set)
    for insn in hits:
        mnem = base_mnem(insn.mnem)
        mem = memory(insn)
        if mem is not None and (mnem in BYTE_STORES or mnem in BYTE_LOADS):
            slots[(mem.base, (mem.offset or '').replace(' ', ''))].add('store' if mnem in BYTE_STORES else 'load')
    paired = {slot for slot, kinds in slots.items() if kinds == {'store', 'load'}}
    out = []
    for insn in hits:
        mnem = base_mnem(insn.mnem)
        mem = memory(insn)
        if (mem is not None and (mnem in BYTE_STORES or mnem in BYTE_LOADS)
                and (mem.base, (mem.offset or '').replace(' ', '')) in paired):
            continue
        out.append(insn)
    return out


def insn_from_line(line: str) -> Insn:
    """The inverse of Insn.line() (relocation dropped)."""
    addr, rest = line.split(': ', 1)
    rest = rest.split(' -> ', 1)[0]
    mnem, _space, ops = rest.partition(' ')
    return Insn(int(addr, 16), mnem, ops)


def pass_spill(function: Function, found_loops: list[Loop], excluded: set[int], fp_base: bool,
               stats: dict) -> list[dict]:
    """Stack traffic in innermost loops that make no call. A loop that calls
    out keeps address-taken locals in memory for the callee, so its stack
    traffic is mostly not spilling: such loops are counted, not reported."""
    findings = []
    for loop in found_loops:
        hits = [function.insns[i] for i in loop.indexes
                if i not in excluded and stack_access(function.insns[i], fp_base)]
        if not hits:
            continue
        if any(base_mnem(function.insns[i].mnem) in CALLS for i in loop.indexes):
            stats['spill_loops_with_call'] += 1
            continue
        kept = without_byte_slots(hits)
        if not kept:
            stats['spill_loops_byte_slots_only'] += 1
            continue
        loads = sum(1 for insn in kept if base_mnem(insn.mnem) in LOADS)
        findings.append({
            'pass': 'spill', 'loop': loop.name(), 'loop_has_call': False,
            'loads': loads, 'stores': len(kept) - loads, 'count': len(kept),
            'instructions': [insn.line() for insn in kept]})
    return findings


def refilter_spills(result: dict) -> None:
    """Applies the spill filters (no calls, no paired byte slots, no
    excluded objects) to an earlier result's spill findings."""
    stats = result['stats']
    patterns = [re.compile(p) for p in DEFAULT_EXCLUDES]
    kept = []
    for finding in result['findings']:
        if finding['pass'] != 'spill':
            kept.append(finding)
            continue
        if any(p.search('/' + finding['file']) for p in patterns):
            stats['spill_loops_excluded_objects'] = stats.get('spill_loops_excluded_objects', 0) + 1
            continue
        if finding.get('loop_has_call'):
            stats['spill_loops_with_call'] = stats.get('spill_loops_with_call', 0) + 1
            continue
        insns = without_byte_slots([insn_from_line(line) for line in finding['instructions']])
        lines = set(insn.line() for insn in insns)
        finding['instructions'] = [line for line in finding['instructions']
                                   if insn_from_line(line).line() in lines]
        if not finding['instructions']:
            stats['spill_loops_byte_slots_only'] = stats.get('spill_loops_byte_slots_only', 0) + 1
            continue
        finding['count'] = len(finding['instructions'])
        finding['loads'] = sum(1 for insn in insns if base_mnem(insn.mnem) in LOADS)
        finding['stores'] = finding['count'] - finding['loads']
        kept.append(finding)
    result['findings'] = kept


def pass_reload(function: Function, found_loops: list[Loop], excluded: set[int], fp_base: bool,
                stats: dict) -> list[dict]:
    findings = []
    for loop in found_loops:
        body = [function.insns[i] for i in loop.indexes if i not in excluded]
        if any(base_mnem(insn.mnem) in CALLS for insn in body):
            stats['reload_loops_with_call'] += 1
            continue
        written: set[str] = set()
        for insn in body:
            written |= writes(insn)
        stores = []
        for insn in body:
            if base_mnem(insn.mnem) in STORES:
                mem = memory(insn)
                if mem is not None and mem.base != 'sp' and not (fp_base and mem.base == 'x29'):
                    stores.append((insn, mem))
        if not stores:
            continue
        for insn in body:
            mnem = base_mnem(insn.mnem)
            if mnem not in LOADS or mnem in ORDERED_LOADS:
                continue
            mem = memory(insn)
            if mem is None or not mem.constant or mem.writeback or mem.base == 'sp':
                continue
            if (fp_base and mem.base == 'x29') or mem.base in written or not mem.base.startswith('x'):
                continue
            slot = (mem.base, (mem.offset or '').replace(' ', ''))
            if any((m.base, (m.offset or '').replace(' ', '')) == slot for _s, m in stores):
                # The loop writes this address itself (a counter kept in
                # memory): the reload is needed, not an aliasing artefact.
                stats['reload_same_address_stored'] += 1
                continue
            other = [(s, m) for s, m in stores if m.base != mem.base]
            if not other:
                continue
            store, store_mem = other[0]
            findings.append({
                'pass': 'reload', 'loop': loop.name(),
                'load': insn.line(), 'load_base': mem.base,
                'store': store.line(), 'store_base': store_mem.base, 'other_stores': len(other) - 1,
                'instructions': [insn.line(), store.line()]})
    return findings


TERMINATE = {'___clang_call_terminate', '__ZSt9terminatev'}
THROW = {'___cxa_throw', '___cxa_rethrow', '___cxa_allocate_exception', '___cxa_free_exception',
         '___cxa_bad_cast', '___cxa_bad_typeid', '___cxa_throw_bad_array_new_length',
         '___cxa_rethrow_primary_exception'}
CATCH = {'___cxa_begin_catch', '___cxa_end_catch', '___cxa_get_exception_ptr', '___cxa_current_exception_type',
         '___cxa_call_unexpected'}
RESUME = {'__Unwind_Resume', '___cxa_guard_abort', '___cxa_end_cleanup'}


def eh_calls(function: Function) -> list[tuple[str, Insn]]:
    """(class, instruction) for every unwind-related call or tail call."""
    out = []
    insns = function.insns
    for i, insn in enumerate(insns):
        if base_mnem(insn.mnem) not in ('bl', 'b') or not insn.reloc:
            continue
        sym = insn.reloc
        if sym in TERMINATE:
            out.append(('terminate', insn))
        elif sym == '___cxa_begin_catch':
            following = [n.reloc for n in insns[i + 1:i + 4] if base_mnem(n.mnem) in ('bl', 'b')]
            out.append(('terminate' if following[:1] and following[0] in TERMINATE else 'catch', insn))
        elif sym in THROW or '__throw_' in sym:
            out.append(('throw', insn))
        elif sym in CATCH:
            out.append(('catch', insn))
        elif sym in RESUME:
            out.append(('resume', insn))
    return out


def analyse_function(function: Function, unwind: dict[int, dict], stats: dict) -> tuple[list[dict], dict | None]:
    excluded, fp_base = frame(function)
    found, loop_stats = loops(function)
    for key, value in loop_stats.items():
        stats[key] += value
    findings = pass_spill(function, found, excluded, fp_base, stats)
    findings += pass_reload(function, found, excluded, fp_base, stats)
    calls = eh_calls(function)
    entry = unwind.get(function.addr)
    eh = None
    if calls or entry:
        eh = {'calls': [(kind, insn.line()) for kind, insn in calls]}
        if entry:
            eh['lsda'] = entry.get('lsda')
            eh['personality'] = entry.get('personality')
    return findings, eh


def new_stats() -> dict:
    return collections.Counter()


def analyse_text(disassembly: str, symbols: str = '', unwind: str = '') -> tuple[list[dict], dict, dict]:
    """Findings (passes spill and reload), unwind evidence per function and
    loop counts for one object's objdump output. stats['symbols'] lists the
    object's function names."""
    names = parse_symbols(symbols) if symbols else {}
    entries = parse_unwind(unwind) if unwind else {}
    stats = new_stats()
    findings, eh, symbols_seen = [], {}, []
    for function in parse_disassembly(disassembly):
        if function.addr in names:
            function.name = names[function.addr]
        if function.name == '___clang_call_terminate':
            continue
        stats['functions'] += 1
        if not _is_local_label(function.name):
            symbols_seen.append(function.name)
        found, evidence = analyse_function(function, entries, stats)
        for finding in found:
            finding['mangled'] = function.name
        findings += found
        if evidence is not None:
            eh[function.name] = evidence
    result = dict(stats)
    result['symbols'] = symbols_seen
    return findings, eh, result


# ---------------------------------------------------------------------------
# Unwind pass: noexcept facts and names

def strip_abi(name: str) -> str:
    name = re.sub(r'\[abi:[^\]]*\]', '', name)
    return name.replace('std::__1::', 'std::').replace('::__1::', '::')


OPERATOR_TOKENS = ['operator<<=', 'operator>>=', 'operator<=>', 'operator<<', 'operator>>', 'operator<=',
                   'operator>=', 'operator->*', 'operator->', 'operator<', 'operator>', 'operator()']


def qualified_name(demangled: str) -> str | None:
    """`void ns::f<int>(int) const` -> `ns::f`; None when not a function."""
    text = strip_abi(demangled)
    saved = {}
    for n, token in enumerate(OPERATOR_TOKENS):
        mark = '\x01%d\x02' % n
        if token in text:
            saved[mark] = token
            text = text.replace(token, mark)
    if not text.endswith((')', 'const', '&', 'volatile', 'noexcept')):
        return None
    text = re.sub(r'(\s+(const|volatile|&&|&|noexcept))+$', '', text)
    if not text.endswith(')'):
        return None
    depth = 0
    open_at = -1
    for i in range(len(text) - 1, -1, -1):
        if text[i] == ')':
            depth += 1
        elif text[i] == '(':
            depth -= 1
            if depth == 0:
                open_at = i
                break
    if open_at <= 0:
        return None
    name = text[:open_at]
    # Drop the function's own template arguments.
    if name.endswith('>'):
        depth = 0
        for i in range(len(name) - 1, -1, -1):
            if name[i] == '>':
                depth += 1
            elif name[i] == '<':
                depth -= 1
                if depth == 0:
                    name = name[:i]
                    break
    # Drop a return type: the last space outside brackets, unless it belongs
    # to `operator <type>` or `(anonymous namespace)`.
    depth = 0
    cut = -1
    for i, char in enumerate(name):
        if char in '<([':
            depth += 1
        elif char in '>)]':
            depth -= 1
        elif char == ' ' and depth == 0 and not name[:i].endswith('operator'):
            cut = i
    if cut >= 0:
        name = name[cut + 1:]
    for mark, token in saved.items():
        name = name.replace(mark, token)
    return name or None


def drop_templates(name: str) -> str:
    out, depth = '', 0
    i = 0
    while i < len(name):
        if name.startswith('operator', i):
            for token in OPERATOR_TOKENS:
                if name.startswith(token, i):
                    out += token
                    i += len(token)
                    break
            else:
                out += name[i]
                i += 1
            continue
        char = name[i]
        if char == '<':
            depth += 1
        elif char == '>':
            depth -= 1
        elif depth == 0:
            out += char
        i += 1
    return out


def load_facts(directory: str) -> dict:
    """USR -> (spec, file, qualified name) from every N record of a facts
    directory, or of one facts file (gzip or plain)."""
    facts = {}
    if os.path.isdir(directory):
        paths = [os.path.join(directory, entry) for entry in sorted(os.listdir(directory))
                 if entry.endswith('.facts.gz') or entry.endswith('.facts')]
    else:
        paths = [directory]
    for path in paths:
        entry = path
        opener = gzip.open if entry.endswith('.gz') else open
        with opener(path, 'rt', encoding='utf-8', errors='replace') as stream:
            for line in stream:
                if not line.startswith('N\t'):
                    continue
                parts = line.rstrip('\n').split('\t')
                if len(parts) >= 6:
                    facts.setdefault(parts[1], (parts[2], parts[3], parts[5]))
    return facts


class NoexceptMap:
    """Which symbols the facts mark noexcept (spec 1, or d: a destructor
    whose implicit specification was not evaluated, normally noexcept)."""

    def __init__(self, facts: dict) -> None:
        self.facts = facts
        exact = collections.defaultdict(set)
        loose = collections.defaultdict(set)
        overloads = collections.defaultdict(list)
        for usr, (spec, _file, name) in facts.items():
            name = strip_abi(name)
            exact[name].add(spec in ('1', 'd'))
            loose[drop_templates(name)].add(spec in ('1', 'd'))
            overloads[name].append((usr, spec in ('1', 'd')))
        self.exact = exact
        self.loose = loose
        self.overloads = overloads
        self.matched_names: set[str] = set()
        self.matched_loose: set[str] = set()

    def lookup(self, demangled: str) -> str:
        """'noexcept', 'throwing', 'ambiguous' or 'unmapped'."""
        name = qualified_name(demangled)
        if name is None:
            return 'unmapped'
        # A copy or move constructor or assignment shares its name with the
        # class's other constructors or assignments, and the implicit move
        # and default members are noexcept where the copy is not (a string
        # member): by name alone a copy took the move's fact and its unwind
        # code read as an escape (gui_forms #501: SemanticNode::operator=,
        # HostMessageDialogRequest's copy constructor). Such a member is
        # mapped only by the facts of its own overload (the USR's parameter).
        special = special_member(demangled, name)
        if special is not None:
            flags = {flag for usr, flag in self.overloads.get(name, []) if usr_special_member(usr) == special}
            if not flags:
                return 'unmapped'
            self.matched_names.add(name)
            if len(flags) > 1:
                return 'ambiguous'
            return 'noexcept' if True in flags else 'throwing'
        for key, table, seen in ((name, self.exact, self.matched_names),
                                 (drop_templates(name), self.loose, self.matched_loose)):
            flags = table.get(key)
            if flags:
                seen.add(key)
                if len(flags) > 1:
                    return 'ambiguous'
                return 'noexcept' if True in flags else 'throwing'
        return 'unmapped'

    def coverage(self, first_party_root: str | None) -> dict:
        total = mapped = fp_total = fp_mapped = 0
        for usr, (spec, path, name) in self.facts.items():
            if spec not in ('1', 'd'):
                continue
            name = strip_abi(name)
            hit = name in self.matched_names or drop_templates(name) in self.matched_loose
            total += 1
            mapped += hit
            # The facts write first-party files relative to the source root.
            if not path.startswith('/') or (first_party_root and path.startswith(first_party_root)):
                fp_total += 1
                fp_mapped += hit
        return {'noexcept_facts': total, 'noexcept_mapped': mapped,
                'first_party_noexcept_facts': fp_total, 'first_party_noexcept_mapped': fp_mapped}


def parameter_list(demangled: str) -> str | None:
    """The text inside a demangled function's outermost parameter parentheses."""
    text = re.sub(r'(\s+(const|volatile|&&|&|noexcept))+$', '', strip_abi(demangled))
    if not text.endswith(')'):
        return None
    depth = 0
    for i in range(len(text) - 1, -1, -1):
        if text[i] == ')':
            depth += 1
        elif text[i] == '(':
            depth -= 1
            if depth == 0:
                return text[i + 1:-1]
    return None


def special_member(demangled: str, name: str) -> str | None:
    """'copy' or 'move' for a copy or move constructor or assignment operator, else None."""
    parts = name.rsplit('::', 1)
    if len(parts) != 2:
        return None
    owner, member = parts
    owner_last = drop_templates(owner).rsplit('::', 1)[-1]
    if member != 'operator=' and member != owner_last:
        return None
    parameters = parameter_list(demangled)
    if parameters is None:
        return None
    parameters = parameters.strip()
    if parameters in (owner + ' const&', 'const ' + owner + '&'):
        return 'copy'
    if parameters == owner + '&&':
        return 'move'
    return None


def usr_special_member(usr: str) -> str | None:
    """'copy' or 'move' when a function USR's only parameter is a const
    lvalue or an rvalue reference to its own class, else None. Clang writes a
    method `c:@N@ns@S@T@F@name#<parameter>#...#<qualifiers>`, each parameter
    after a `#`: `&1$@N@ns@S@T` for `const T&`, `&&$@N@ns@S@T` for `T&&`."""
    match = re.match(r'^(?P<owner>.*)@F@[^#]+#(?P<parameters>[^#]*)#[^#]*$', usr)
    if match is None:
        return None
    owner = match.group('owner')
    owner = owner[2:] if owner.startswith('c:') else owner
    parameters = match.group('parameters')
    if parameters == '&1$' + owner:
        return 'copy'
    if parameters == '&&$' + owner:
        return 'move'
    return None


# The declared fail-fast gates (the ruling of 2027-01-01): each catches by
# design, so a noexcept instance of one that catches is the gate itself, not
# a finding to review. Their declarations: call_failing_fast and
# call_refusing_fast in src/core/failure/fail_fast.hpp;
# call_object_failing_fast, call_object_delivering and call_object_refusing
# in include/gui_forms/detail/fail_fast_gate.hpp;
# Delegate::call_gated in include/gui_forms/event/delegate/delegate.hpp;
# Event's Slot and MemberSlot invoke in include/gui_forms/event/event/event.hpp.
GATE_TEMPLATES = (
    ('gui_forms', 'detail', 'call_failing_fast'),
    ('gui_forms', 'detail', 'call_object_failing_fast'),
    ('gui_forms', 'detail', 'call_object_delivering'),
    ('gui_forms', 'detail', 'call_refusing_fast'),
    ('gui_forms', 'detail', 'call_object_refusing'),
    ('gui_forms', 'Delegate', 'call_gated'),
    ('gui_forms', 'Event', 'Slot', 'invoke'),
    ('gui_forms', 'Event', 'MemberSlot', 'invoke'),
)


def gate_name_parts(demangled: str) -> tuple[str, ...]:
    """The scopes and name of a demangled function, template arguments and
    the return type left out: `std::__1::X<...>::type gui_forms::detail::
    f<A, B>(A&)` gives ('gui_forms', 'detail', 'f'). () when the name cannot
    be read (an operator, an unbalanced bracket): never a gate."""
    text = demangled
    if 'operator' in text:
        return ()
    flat: list[str] = []
    depth = 0
    for character in text:
        if character == '<':
            depth += 1
        elif character == '>':
            depth -= 1
            if depth < 0:
                return ()
        elif depth == 0:
            if character == '(':
                break
            flat.append(character)
    if depth != 0:
        return ()
    name = ''.join(flat).strip().split(' ')[-1]
    return tuple(part for part in name.split('::') if part)


def is_gate_instance(demangled: str) -> bool:
    return gate_name_parts(demangled) in GATE_TEMPLATES


def gate_class(classification: str, function: str) -> str:
    """`gate` for a contained instance of a declared gate; an escape through
    one stays an escape, the case that contradicts the facts."""
    return 'gate' if classification == 'contained' and is_gate_instance(function) else classification


def unwind_findings(eh_by_object: dict, demangled: dict, noexcept: NoexceptMap, stats: dict) -> list[dict]:
    findings = []
    for path, functions in eh_by_object.items():
        for mangled, evidence in functions.items():
            if noexcept.lookup(demangled.get(mangled, mangled)) != 'noexcept':
                continue
            calls = terminate_paths(evidence['calls'])
            classification, kinds = classify(calls)
            classification = gate_class(classification, demangled.get(mangled, mangled))
            stats['unwind_' + classification] = stats.get('unwind_' + classification, 0) + 1
            finding = {
                'pass': 'unwind', 'file': path, 'mangled': mangled, 'function': demangled.get(mangled, mangled),
                'class': classification, 'kinds': kinds, 'lsda': evidence.get('lsda'),
                'instructions': [kind + ': ' + line for kind, line in calls]}
            findings.append(finding)
    return findings


def terminate_paths(calls: list) -> list:
    """A `___cxa_guard_abort` whose next unwind call is terminate belongs to
    the terminate pad (a static's initialiser threw inside noexcept)."""
    out = []
    for n, (kind, line) in enumerate(calls):
        following = calls[n + 1][0] if n + 1 < len(calls) else None
        if kind == 'resume' and line.endswith('___cxa_guard_abort') and following == 'terminate':
            kind = 'terminate'
        out.append((kind, line))
    return out


def classify(calls: list) -> tuple[str, dict]:
    """terminate: only the implicit terminate pad (expected for noexcept).
    contained: the function catches, so its throws end inside it (a gate,
    a delivering slot, a destructor that swallows). escape: a throw or a
    resume with no catch in the function, so the exception reaches the
    noexcept boundary and terminates: the case that contradicts the facts."""
    kinds = dict(collections.Counter(kind for kind, _line in calls))
    if 'catch' in kinds:
        return 'contained', kinds
    if 'throw' in kinds or 'resume' in kinds:
        return 'escape', kinds
    return 'terminate', kinds


def reclassify(result: dict) -> None:
    """Applies the current classification to an existing result's unwind
    findings (no objdump needed)."""
    for key in [k for k in result['stats'] if k.startswith('unwind_')]:
        del result['stats'][key]
    for finding in result['findings']:
        if finding['pass'] != 'unwind':
            continue
        calls = [tuple(line.split(': ', 1)) for line in finding['instructions']]
        calls = terminate_paths(calls)
        finding['class'], finding['kinds'] = classify(calls)
        finding['class'] = gate_class(finding['class'], finding.get('function', ''))
        finding['instructions'] = [kind + ': ' + line for kind, line in calls]
        key = 'unwind_' + finding['class']
        result['stats'][key] = result['stats'].get(key, 0) + 1


# ---------------------------------------------------------------------------
# Running over a build tree

def objdump_object(path: str, objdump: str) -> tuple[str, str, str]:
    def run(*args: str) -> str:
        done = subprocess.run([objdump, *args, path], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                              universal_newlines=True, errors='replace')
        return done.stdout
    return (run('-d', '-r', '--symbolize-operands', '--no-show-raw-insn'), run('-t'), run('--unwind-info'))


def analyse_object(job: tuple[str, str, str]) -> tuple[str, list[dict], dict, dict]:
    path, relative, objdump = job
    try:
        disassembly, symbols, unwind = objdump_object(path, objdump)
        findings, eh, stats = analyse_text(disassembly, symbols, unwind)
    except Exception as error:  # an object rewritten while we read it
        return relative, [], {}, {'object_errors': 1, 'error': str(error)}
    for finding in findings:
        finding['file'] = relative
    return relative, findings, eh, stats


def demangle(names: list[str], cxxfilt: str) -> dict:
    if not names:
        return {}
    done = subprocess.run([cxxfilt, '--strip-underscore'], input='\n'.join(names) + '\n',
                          stdout=subprocess.PIPE, universal_newlines=True, errors='replace')
    out = done.stdout.split('\n')
    return {name: (out[i] if i < len(out) and out[i] else name) for i, name in enumerate(names)}


def find_objects(build: str, excludes: list[str]) -> list[str]:
    patterns = [re.compile(p) for p in excludes]
    found = []
    for root, dirs, files in os.walk(build):
        dirs.sort()
        for name in sorted(files):
            if name.endswith('.o'):
                path = os.path.join(root, name)
                if not any(p.search(path) for p in patterns):
                    found.append(path)
    return found


def summarise(result: dict) -> str:
    stats, findings = result['stats'], result['findings']
    lines = ['opt_lint: %d objects, %d functions, %d loops (%d innermost analysed)' % (
        stats.get('objects', 0), stats.get('functions', 0), stats.get('loops', 0), stats.get('innermost', 0)),
        'irreducible cycles: %d (loops skipped for holding one: %d); outer loops not checked: %d; '
        'object errors: %d' % (stats.get('irreducible', 0), stats.get('irreducible_skipped', 0),
                               stats.get('outer', 0), stats.get('object_errors', 0))]
    by_pass = collections.Counter(f['pass'] for f in findings)
    spills = [f for f in findings if f['pass'] == 'spill']
    lines.append('spill:  %d call-free innermost loops with stack traffic (%d instructions); not reported: '
                 '%d loops that call out, %d with only paired byte slots, %d in excluded objects' % (
                     by_pass['spill'], sum(f['count'] for f in spills), stats.get('spill_loops_with_call', 0),
                     stats.get('spill_loops_byte_slots_only', 0), stats.get('spill_loops_excluded_objects', 0)))
    lines.append('reload: %d loads (loops with a call skipped: %d)' % (
        by_pass['reload'], stats.get('reload_loops_with_call', 0)))
    lines.append('unwind: noexcept functions with unwind code: %d escape (throw or resume, no catch), '
                 '%d contained (catch inside), %d declared gate instances, %d only the terminate pad' % (
                     stats.get('unwind_escape', 0), stats.get('unwind_contained', 0),
                     stats.get('unwind_gate', 0), stats.get('unwind_terminate', 0)))
    cov = result.get('coverage', {})
    if cov:
        lines.append('noexcept facts mapped to symbols: %d of %d (first party %d of %d); symbols: %s' % (
            cov['noexcept_mapped'], cov['noexcept_facts'], cov['first_party_noexcept_mapped'],
            cov['first_party_noexcept_facts'], json.dumps(result.get('symbol_mapping', {}), sort_keys=True)))
    for name in ('spill', 'reload', 'unwind'):
        weight = collections.Counter()
        for f in findings:
            if f['pass'] != name or (name == 'unwind' and f['class'] in UNGATED_CLASSES):
                continue
            weight[(f['function'], f['file'])] += f.get('count', 1)
        lines.append('top %s functions%s:' % (name, ' (escape and contained)' if name == 'unwind' else ''))
        for (function, path), count in weight.most_common(10):
            lines.append('  %4d  %s  [%s]' % (count, function[:140], path))
    return '\n'.join(lines) + '\n'


def run(args: argparse.Namespace) -> int:
    started = time.time()
    objdump = args.objdump or os.path.join(LLVM_BIN, 'llvm-objdump')
    cxxfilt = args.cxxfilt or os.path.join(LLVM_BIN, 'llvm-cxxfilt')
    build = os.path.realpath(args.build)
    scope_excludes = LIBRARY_EXCLUDES if args.scope == 'library' else []
    objects = find_objects(build, DEFAULT_EXCLUDES + scope_excludes + args.exclude)
    jobs = [(path, os.path.relpath(path, build), objdump) for path in objects]
    stats = collections.Counter(objects=len(objects))
    findings, eh_by_object, errors, all_symbols = [], {}, [], set()
    with concurrent.futures.ProcessPoolExecutor(max_workers=args.jobs) as pool:
        for relative, found, eh, counts in pool.map(analyse_object, jobs, chunksize=4):
            findings += found
            if eh:
                eh_by_object[relative] = eh
            if 'error' in counts:
                errors.append((relative, counts.pop('error')))
            all_symbols.update(counts.pop('symbols', []))
            stats.update(counts)
    names = sorted({f['mangled'] for f in findings} | {m for eh in eh_by_object.values() for m in eh})
    demangled = demangle(names, cxxfilt)
    for finding in findings:
        finding['function'] = demangled.get(finding['mangled'], finding['mangled'])
    coverage = {}
    symbol_mapping = collections.Counter()
    if args.facts:
        noexcept = NoexceptMap(load_facts(args.facts))
        # Map every defined function symbol once, for the coverage figure.
        all_names = sorted(all_symbols)
        all_demangled = demangle(all_names, cxxfilt)
        for name in all_names:
            symbol_mapping[noexcept.lookup(all_demangled[name])] += 1
        demangled.update(all_demangled)
        findings += unwind_findings(eh_by_object, demangled, noexcept, stats)
        coverage = noexcept.coverage(args.first_party_root)
    # The unwind evidence and its demangled names are kept so that `check
    # --facts` can run the unwind pass where the facts are, without objects.
    evidence_names = {mangled: demangled.get(mangled, mangled)
                      for functions in eh_by_object.values() for mangled in functions}
    result = {
        'meta': {'build': build, 'facts': args.facts, 'objdump': objdump, 'jobs': args.jobs,
                 'scope': args.scope, 'excludes': args.exclude, 'seconds': round(time.time() - started, 1)},
        'stats': dict(stats), 'coverage': coverage, 'symbol_mapping': dict(symbol_mapping),
        'object_errors': errors, 'objects': [relative for _path, relative, _objdump in jobs],
        'unwind_evidence': eh_by_object, 'demangled': evidence_names, 'findings': findings}
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, 'opt_lint.json'), 'w', encoding='utf-8') as stream:
        json.dump(result, stream, indent=1)
    summary = summarise(result)
    with open(os.path.join(args.out, 'opt_lint_summary.txt'), 'w', encoding='utf-8') as stream:
        stream.write(summary)
    sys.stdout.write(summary)
    return 0


# ---------------------------------------------------------------------------
# The gate: findings against a reviewed, shrink-only baseline

PASSES = ('spill', 'reload', 'unwind')
DEFAULT_BASELINE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'baseline.txt')
BASELINE_HEADER = [
    '# opt_lint baseline (tools/opt_lint/opt_lint.py check; README.md has the key and the rules).',
    '# Shrink-only: a finding without a line fails (NEW), a line whose finding no longer fires',
    '# fails (STALE), a line whose reason is TODO or empty fails (UNREVIEWED).',
    '# <pass> | <object> | <mangled symbol> | <site> | <reason>',
]
UNREVIEWED = ('', 'TODO')


class BaselineError(Exception):
    pass


def finding_site(finding: dict) -> str:
    """The site of a finding inside its function, without addresses: `loop`
    for a spill, the load's mnemonic and constant offset for a reload
    (`ldr #0x18`; registers are left out, they follow register allocation),
    the class for an unwind finding (`contained`; a contained finding that
    turns into an escape is a new finding)."""
    if finding['pass'] == 'spill':
        return 'loop'
    if finding['pass'] == 'reload':
        load = insn_from_line(finding['load'])
        mem = memory(load)
        offset = mem.offset.replace(' ', '') if mem is not None and mem.offset else '#0'
        return '%s %s' % (base_mnem(load.mnem), offset)
    return finding['class']


def finding_order(finding: dict) -> int:
    """Address order inside a function, used only to number equal sites."""
    if finding['pass'] == 'reload':
        return int(finding['load'].split(':', 1)[0], 16)
    if finding['pass'] == 'spill':
        return int(finding['loop'].split('<-', 1)[0], 16)
    return 0


def finding_keys(findings: list[dict]) -> list[tuple[tuple[str, str, str, str], dict]]:
    """(pass, object, mangled symbol, site) per finding. Equal sites in one
    function are numbered in address order: `loop`, `loop #2`, ..."""
    groups: dict[tuple[str, str, str, str], list[dict]] = collections.defaultdict(list)
    for finding in findings:
        groups[(finding['pass'], finding['file'], finding['mangled'], finding_site(finding))].append(finding)
    keyed = []
    for base in sorted(groups):
        members = sorted(groups[base], key=finding_order)
        for number, finding in enumerate(members, 1):
            site = base[3] if number == 1 else '%s #%d' % (base[3], number)
            keyed.append(((base[0], base[1], base[2], site), finding))
    return keyed


UNGATED_CLASSES = ('terminate', 'gate')


def gated(finding: dict, passes: set[str]) -> bool:
    """A finding the gate compares: its pass is checked, and it is neither the
    implicit terminate pad of a noexcept function (expected compiler output)
    nor a declared gate's own catch (GATE_TEMPLATES); both are counted only."""
    if finding['pass'] not in passes:
        return False
    return not (finding['pass'] == 'unwind' and finding.get('class') in UNGATED_CLASSES)


def read_baseline(path: str) -> tuple[list[str], dict[tuple[str, str, str, str], str]]:
    """Header comment lines and key -> reason. A malformed or repeated line is
    a BaselineError: the gate never guesses what a line meant."""
    header: list[str] = []
    entries: dict[tuple[str, str, str, str], str] = {}
    if not os.path.isfile(path):
        return header, entries
    with open(path, encoding='utf-8') as stream:
        lines = stream.read().splitlines()
    for number, line in enumerate(lines, 1):
        if not line.strip():
            continue
        if line.startswith('#'):
            if not entries:
                header.append(line)
            continue
        parts = [part.strip() for part in line.split(' | ', 4)]
        if len(parts) != 5 or parts[0] not in PASSES:
            raise BaselineError('%s:%d: expected `<pass> | <object> | <symbol> | <site> | <reason>`' % (path, number))
        key = (parts[0], parts[1], parts[2], parts[3])
        if key in entries:
            raise BaselineError('%s:%d: repeated line for %s' % (path, number, ' | '.join(key)))
        entries[key] = parts[4]
    return header, entries


def write_baseline(path: str, header: list[str], entries: dict[tuple[str, str, str, str], str]) -> None:
    rows = ['%s | %s | %s | %s | %s' % (key + (reason,)) for key, reason in sorted(entries.items())]
    with open(path, 'w', encoding='utf-8') as stream:
        stream.write('\n'.join((header or BASELINE_HEADER) + rows) + '\n')


def compare(result: dict, baseline: dict[tuple[str, str, str, str], str], passes: set[str]) -> dict:
    """The gate's verdict, without side effects.

    Only baseline lines of a checked pass and of an object this run read are
    in scope: a run over fewer objects (another --scope) or without the unwind
    pass neither matches nor stales the others (`out_of_scope`). A result
    without its object list (older runs) puts every object in scope."""
    objects = set(result['objects']) if 'objects' in result else None
    keyed = finding_keys([f for f in result['findings'] if gated(f, passes)])
    found = {key for key, _finding in keyed}
    verdict = {'findings': len(keyed), 'new': [], 'unreviewed': [], 'stale': [], 'matched': 0,
               'out_of_scope': 0, 'terminate': sum(1 for f in result['findings']
                                                   if f['pass'] == 'unwind' and 'unwind' in passes
                                                   and f.get('class') == 'terminate'),
               'gate': sum(1 for f in result['findings']
                           if f['pass'] == 'unwind' and 'unwind' in passes and f.get('class') == 'gate')}
    for key, _finding in keyed:
        reason = baseline.get(key)
        if reason is None:
            verdict['new'].append(key)
        elif reason in UNREVIEWED:
            verdict['unreviewed'].append(key)
        else:
            verdict['matched'] += 1
    for key in sorted(baseline):
        if key[0] not in passes or (objects is not None and key[1] not in objects):
            verdict['out_of_scope'] += 1
        elif key not in found:
            verdict['stale'].append(key)
    return verdict


def rewrite_baseline(baseline: dict[tuple[str, str, str, str], str], verdict: dict,
                     reason: str | None) -> dict[tuple[str, str, str, str], str]:
    """--write-baseline: stale lines dropped, new findings added with the
    given reason (TODO without one), every other line and reason kept."""
    stale = set(verdict['stale'])
    out = {key: value for key, value in baseline.items() if key not in stale}
    for key in verdict['new']:
        out[key] = reason.strip() if reason and reason.strip() else 'TODO'
    return out


def unwind_from_evidence(result: dict, facts: str) -> None:
    """Replaces the result's unwind findings with those the facts give for
    the evidence `run` stored (no objects or demangler needed)."""
    if 'unwind_evidence' not in result:
        raise BaselineError('the result holds no unwind evidence: write it again with this opt_lint run')
    noexcept = NoexceptMap(load_facts(facts))
    for key in [k for k in result['stats'] if k.startswith('unwind_')]:
        del result['stats'][key]
    kept = [f for f in result['findings'] if f['pass'] != 'unwind']
    kept += unwind_findings(result['unwind_evidence'], result.get('demangled', {}), noexcept, result['stats'])
    result['findings'] = kept
    result['meta']['facts'] = facts


def check_passes(text: str | None, result: dict) -> set[str]:
    if text:
        passes = {name.strip() for name in text.split(',') if name.strip()}
        unknown = passes - set(PASSES)
        if unknown:
            raise BaselineError('unknown pass: %s' % ', '.join(sorted(unknown)))
        return passes
    passes = {'spill', 'reload'}
    if result['meta'].get('facts'):
        passes.add('unwind')
    return passes


def check_command(args: argparse.Namespace) -> int:
    try:
        with open(args.json, encoding='utf-8') as stream:
            result = json.load(stream)
        if args.facts:
            unwind_from_evidence(result, args.facts)
        passes = check_passes(args.passes, result)
        if 'unwind' in passes and not result['meta'].get('facts'):
            raise BaselineError('the unwind pass needs the exception facts (--facts, or a run with --facts)')
        header, baseline = read_baseline(args.baseline)
    except (OSError, ValueError, BaselineError) as error:
        print('opt_lint check: %s' % error, file=sys.stderr)
        return 2
    verdict = compare(result, baseline, passes)
    if args.write_baseline:
        baseline = rewrite_baseline(baseline, verdict, args.reason)
        write_baseline(args.baseline, header, baseline)
        verdict = compare(result, baseline, passes)
    for key in verdict['new']:
        print('NEW %s' % ' | '.join(key))
    for key in verdict['unreviewed']:
        print('UNREVIEWED %s' % ' | '.join(key))
    for key in verdict['stale']:
        print('STALE %s' % ' | '.join(key))
    print('opt_lint check (%s; %s objects, run took %ss): %d findings, %d baselined, %d new, %d unreviewed, '
          '%d stale; %d baseline lines out of scope; %d terminate pads and %d gate instances not gated' % (
              ', '.join(sorted(passes)), len(result.get('objects', [])) or '?', result['meta'].get('seconds', '?'),
              verdict['findings'], verdict['matched'], len(verdict['new']), len(verdict['unreviewed']),
              len(verdict['stale']), verdict['out_of_scope'], verdict['terminate'], verdict['gate']))
    failed = verdict['new'] or verdict['unreviewed'] or verdict['stale']
    return 1 if failed else 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command')
    go = sub.add_parser('run', help='lint every object under a build tree')
    go.add_argument('--build', required=True)
    go.add_argument('--facts', help='exception facts directory (N records); enables the unwind pass')
    go.add_argument('--out', required=True)
    go.add_argument('--jobs', type=int, default=3)
    go.add_argument('--objdump')
    go.add_argument('--cxxfilt')
    go.add_argument('--exclude', action='append', default=[], help='regex of object paths to skip')
    go.add_argument('--first-party-root', help='source root that marks a fact as first party')
    go.add_argument('--scope', choices=('all', 'library'), default='all',
                    help='library: skip programs, labs, the Gallery model and test kits (LIBRARY_EXCLUDES)')
    again = sub.add_parser('resummarise', help='reclassify an existing opt_lint.json and recompute coverage')
    again.add_argument('--json', required=True)
    again.add_argument('--out', required=True)
    again.add_argument('--facts', help='facts directory or file of N records')
    again.add_argument('--symbols', help='file of mangled function symbols, one per line (gzip or plain)')
    again.add_argument('--cxxfilt', default=os.path.join(LLVM_BIN, 'llvm-cxxfilt'))
    again.add_argument('--first-party-root')
    gate = sub.add_parser('check', help='compare an opt_lint.json with the reviewed baseline (shrink-only)')
    gate.add_argument('--json', required=True, help='opt_lint.json written by run')
    gate.add_argument('--baseline', default=DEFAULT_BASELINE)
    gate.add_argument('--passes', help='comma-separated passes to gate (default: spill and reload, and unwind '
                                       'when the result has unwind findings or --facts is given)')
    gate.add_argument('--facts', help='facts directory or file of N records: recompute the unwind findings')
    gate.add_argument('--write-baseline', action='store_true',
                      help='drop stale lines and add new findings (with --reason, or TODO)')
    gate.add_argument('--reason', help='the reason written for new lines by --write-baseline')
    args = parser.parse_args(argv)
    if args.command == 'run':
        return run(args)
    if args.command == 'resummarise':
        return resummarise(args)
    if args.command == 'check':
        return check_command(args)
    parser.print_help()
    return 2


def resummarise(args: argparse.Namespace) -> int:
    with open(args.json, encoding='utf-8') as stream:
        result = json.load(stream)
    reclassify(result)
    refilter_spills(result)
    if args.facts and args.symbols:
        opener = gzip.open if args.symbols.endswith('.gz') else open
        with opener(args.symbols, 'rt', encoding='utf-8', errors='replace') as stream:
            names = sorted({line.strip() for line in stream if line.strip()})
        noexcept = NoexceptMap(load_facts(args.facts))
        demangled = demangle(names, args.cxxfilt)
        # A symbol list from nm also holds data (vtables, typeinfo, guards):
        # only names that demangle to a function count.
        mapping = collections.Counter(noexcept.lookup(demangled[name]) for name in names
                                      if qualified_name(demangled[name]) is not None)
        result['symbol_mapping'] = dict(mapping)
        result['coverage'] = noexcept.coverage(args.first_party_root)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, 'opt_lint.json'), 'w', encoding='utf-8') as stream:
        json.dump(result, stream, indent=1)
    summary = summarise(result)
    with open(os.path.join(args.out, 'opt_lint_summary.txt'), 'w', encoding='utf-8') as stream:
        stream.write(summary)
    sys.stdout.write(summary)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

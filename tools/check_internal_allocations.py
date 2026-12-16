#!/usr/bin/env python3
"""The internal-allocation gate, static leg (owner, 2026-12-15: "anything
internal is on our allocator- how else do we ensure it is safe?").

Fails on any first-party function that reaches the global operator new or
the C library's allocation calls through code that is not ours, except a
value of the public surface (the program's to free), our own runtime, or an
operating-system contract (tools/internal_allocations/rules.py states the
rule; sinks.toml, scope.toml and allow.toml beside it configure it).

It reads a call graph from ThinLTO bitcode, so it checks every path the
code has, run or not: the first-party archives of a GUI_FORMS_LTO=ON
Release tree (the CMake target gui_forms_check_internal_allocations passes
them), or stx's and STXlib's archives the same way. It runs on the M4,
never on the laptop. The runtime leg (tools/internal_allocation_trace and
tools/internal_allocations/trace_report.py) checks the paths the Gallery
runs; the source lint (tools/check_membrane_lint.py) is the cheap early
warning on touched files.

    python3 -B tools/check_internal_allocations.py [--report] [--json out.json]
        [--llvm-bin <dir>] [--cache <dir>] [--baseline <toml>] [--write-baseline]
        [--membrane-types <txt>] [--membrane-functions <txt>] <archive|.bc|.ll> ...

Output: one line per violation, sorted,

    <library>  <module source>  <function>  ->  <standard owner or direct>  ->  <sink>

then a count per library. The gate passes when no library has more
violations than tools/internal_allocations/baseline.toml allows (a
shrink-only ratchet while the edit plan lands; once the plan is done the
file is deleted and any violation fails). With report_only = true in the
baseline, or --report, it prints and exits 0. Exit 1 on a failed gate, 2
when an input holds no bitcode (a tree built without GUI_FORMS_LTO).

The membrane lists come from tools/internal_allocations/membrane.py, run
over the public headers on the M4.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from internal_allocations import ir  # noqa: E402
from internal_allocations import rules  # noqa: E402

HERE: Path = Path(__file__).resolve().parent / 'internal_allocations'


def find_tool(name: str, directory: str) -> str:
    """An LLVM tool from `directory`, LLVM_BIN, or PATH; '' when absent."""
    candidate: str
    for candidate in (directory, os.environ.get('LLVM_BIN', '')):
        if candidate:
            path: Path = Path(candidate) / name
            if path.is_file():
                return str(path)
    found: str | None = shutil.which(name)
    return found if found is not None else ''


def demangle_all(names: list[str], cxxfilt: str) -> dict[str, str]:
    """Each name demangled with llvm-cxxfilt (one process for all); names
    unchanged when it is absent or a name is not mangled."""
    demangled: dict[str, str] = {name: name for name in names}
    mangled: list[str] = [name for name in names if name.startswith(('_Z', '__Z', '?'))]
    if not cxxfilt or not mangled:
        return demangled
    process: subprocess.CompletedProcess[str] = subprocess.run([cxxfilt], input='\n'.join(mangled) + '\n',
                                                               stdout=subprocess.PIPE, text=True, check=True)
    lines: list[str] = process.stdout.splitlines()
    name: str
    text: str
    for name, text in zip(mangled, lines):
        demangled[name] = text
    return demangled


class Graph:
    """The merged call graph of every input module."""

    def __init__(self) -> None:
        self.edges: dict[str, set[str]] = {}
        self.defined_plain: set[str] = set()
        self.instantiated: set[str] = set()
        self.functions: set[str] = set()
        self.declared: set[str] = set()
        self.source: dict[str, str] = {}
        self.library: dict[str, str] = {}

    def add(self, library: str, index: int, module: ir.Module) -> None:
        """Merges one module; its internal symbols are renamed apart."""
        local: set[str] = {name for name, node in module.defined.items() if node.local}
        suffix: str = f'@@{library}.{index}'
        name: str
        node: ir.Node
        for name, node in module.defined.items():
            key: str = name + suffix if name in local else name
            targets: set[str] = self.edges.setdefault(key, set())
            referenced: str
            for referenced in node.names:
                targets.add(referenced + suffix if referenced in local else referenced)
            if node.instantiated:
                self.instantiated.add(key)
            else:
                self.defined_plain.add(key)
            if node.is_function:
                self.functions.add(key)
            self.source.setdefault(key, module.source)
            self.library.setdefault(key, library)
        for name in module.declared:
            if name not in local:
                self.declared.add(name)


def bare(name: str) -> str:
    """A symbol's name without the module suffix of an internal symbol."""
    cut: int = name.find('@@')
    return name if cut < 0 else name[:cut]


def classify(graph: Graph, config: rules.Config, demangled: dict[str, str]) -> dict[str, str]:
    """Each node's kind: first, foreign, runtime, sink or opaque."""
    kinds: dict[str, str] = {}
    names: set[str] = set(graph.edges) | graph.declared
    key: str
    for key in names:
        raw: str = bare(key)
        text: str = demangled.get(raw, raw)
        source: str = graph.source.get(key, '')
        if rules.any_match(config.direct_sinks, raw):
            kinds[key] = 'sink'
        elif rules.is_runtime(config, text, source):
            kinds[key] = 'runtime'
        elif key not in graph.edges:
            kinds[key] = 'sink' if rules.any_match(config.extern_sinks, text) else 'opaque'
        elif key in graph.defined_plain:
            foreign: bool = rules.any_match(config.foreign_names, rules.qualified_name(text))
            kinds[key] = 'foreign' if foreign else 'first'
        else:
            kinds[key] = 'first' if rules.is_first_party_name(config, text) else 'foreign'
    return kinds


def foreign_reach(graph: Graph, kinds: dict[str, str]) -> dict[str, str]:
    """For each foreign node, a sink it reaches through foreign nodes only
    ('' when none): Tarjan's components over the foreign subgraph, each
    component taking a sink of any member or successor."""
    reach: dict[str, str] = {}
    index_of: dict[str, int] = {}
    low: dict[str, int] = {}
    on_stack: set[str] = set()
    stack: list[str] = []
    counter: int = 0
    start: str
    for start in graph.edges:
        if kinds.get(start) != 'foreign' or start in index_of:
            continue
        work: list[tuple[str, list[str]]] = [(start, sorted(graph.edges.get(start, ())))]
        index_of[start] = low[start] = counter
        counter += 1
        stack.append(start)
        on_stack.add(start)
        while work:
            node: str
            pending: list[str]
            node, pending = work[-1]
            if pending:
                target: str = pending.pop()
                kind: str = kinds.get(target, 'opaque')
                if kind == 'sink':
                    if not reach.get(node):
                        reach[node] = bare(target)
                elif kind == 'foreign':
                    if target not in index_of:
                        index_of[target] = low[target] = counter
                        counter += 1
                        stack.append(target)
                        on_stack.add(target)
                        work.append((target, sorted(graph.edges.get(target, ()))))
                    elif target in on_stack:
                        low[node] = min(low[node], index_of[target])
                    elif reach.get(target) and not reach.get(node):
                        reach[node] = reach[target]
                continue
            work.pop()
            if work:
                parent: str = work[-1][0]
                low[parent] = min(low[parent], low[node])
                if reach.get(node) and not reach.get(parent):
                    reach[parent] = reach[node]
            if low[node] == index_of[node]:
                component: list[str] = []
                while True:
                    member: str = stack.pop()
                    on_stack.discard(member)
                    component.append(member)
                    if member == node:
                        break
                sink: str = ''
                for member in component:
                    if reach.get(member):
                        sink = reach[member]
                        break
                for member in component:
                    reach[member] = sink
                if work and sink and not reach.get(work[-1][0]):
                    reach[work[-1][0]] = sink
    return reach


def violations(graph: Graph, config: rules.Config, demangled: dict[str, str]) -> list[rules.Violation]:
    """Every first-party function reaching a sink outside the allowances."""
    kinds: dict[str, str] = classify(graph, config, demangled)
    reach: dict[str, str] = foreign_reach(graph, kinds)
    found: set[rules.Violation] = set()
    key: str
    for key in graph.functions:
        if kinds.get(key) != 'first':
            continue
        function: str = demangled.get(bare(key), bare(key))
        target: str
        for target in graph.edges.get(key, ()):
            kind: str = kinds.get(target, 'opaque')
            via: str
            sink: str
            if kind == 'sink':
                via = 'direct' if rules.any_match(config.direct_sinks, bare(target)) else \
                    rules.owner_of(demangled.get(bare(target), bare(target)))
                sink = bare(target)
            elif kind == 'foreign' and reach.get(target):
                via = rules.owner_of(demangled.get(bare(target), bare(target)))
                sink = reach[target]
            else:
                continue
            sink_text: str = demangled.get(sink, sink)
            if rules.allowed(config, function, via, sink_text) or rules.allowed(config, function, via, sink):
                continue
            found.add(rules.Violation(graph.library.get(key, ''), graph.source.get(key, ''), function, via, sink_text))
    ordered: list[rules.Violation] = sorted(found, key=rules.Violation.line)
    return ordered


def read_baseline(path: Path) -> tuple[bool, dict[str, int] | None]:
    """(report_only, counts per library) from the baseline; (False, None) without one."""
    if not path.is_file():
        return False, None
    data: dict = tomllib.loads(path.read_text(encoding='utf-8'))
    counts: dict[str, int] = {str(name): int(count) for name, count in data.get('libraries', {}).items()}
    return bool(data.get('report_only', False)), counts


def write_baseline(path: Path, counts: dict[str, int]) -> None:
    """Writes the ratchet's counts, report mode off."""
    lines: list[str] = [
        '# The internal-allocation gate\'s ratchet (tools/check_internal_allocations.py):',
        '# violations each library may still have. Shrink-only; deleted when the',
        '# edit plan has landed. Written with --write-baseline on the M4.',
        'report_only = false', '', '[libraries]']
    name: str
    for name in sorted(counts):
        lines.append(f'{name} = {counts[name]}')
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('inputs', nargs='+', type=Path)
    parser.add_argument('--report', action='store_true', help='print and exit 0')
    parser.add_argument('--json', type=Path)
    parser.add_argument('--llvm-bin', default='')
    parser.add_argument('--cache', type=Path)
    parser.add_argument('--root', type=Path, help='accepted for the CMake target; unused')
    parser.add_argument('--baseline', type=Path, default=HERE / 'baseline.toml')
    parser.add_argument('--write-baseline', action='store_true')
    parser.add_argument('--membrane-types', type=Path)
    parser.add_argument('--membrane-functions', type=Path)
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    options: argparse.Namespace = parser.parse_args(arguments)
    config: rules.Config = rules.load_config(HERE, options.membrane_types, options.membrane_functions)
    llvm_dis: str = find_tool('llvm-dis', options.llvm_bin)
    cxxfilt: str = find_tool('llvm-cxxfilt', options.llvm_bin)
    graph: Graph = Graph()
    libraries: list[str] = []
    no_bitcode: list[str] = []
    path: Path
    for path in options.inputs:
        if path.suffix != '.ll' and not llvm_dis:
            print('check_internal_allocations: llvm-dis not found (--llvm-bin or LLVM_BIN)', file=sys.stderr)
            return 2
        library: ir.Library = ir.read_library(path, llvm_dis, options.cache, options.jobs)
        libraries.append(library.name)
        if not library.modules:
            no_bitcode.append(f'{path} ({len(library.native_members)} native members)')
        index: int
        module: ir.Module
        for index, module in enumerate(library.modules):
            graph.add(library.name, index, module)
    names: list[str] = sorted({bare(key) for key in graph.edges} | graph.declared)
    demangled: dict[str, str] = demangle_all(names, cxxfilt)
    found: list[rules.Violation] = violations(graph, config, demangled)
    counts: dict[str, int] = {name: 0 for name in libraries}
    violation: rules.Violation
    for violation in found:
        print(violation.line())
        counts[violation.library] = counts.get(violation.library, 0) + 1
    name: str
    for name in sorted(counts):
        print(f'internal allocations: {name}: {counts[name]}')
    if options.json is not None:
        options.json.parent.mkdir(parents=True, exist_ok=True)
        options.json.write_text(json.dumps({
            'counts': counts,
            'violations': [violation.__dict__ for violation in found],
            'no_bitcode': no_bitcode}, indent=1) + '\n', encoding='utf-8')
    if options.write_baseline:
        write_baseline(options.baseline, counts)
        return 0
    report_only: bool
    allowed_counts: dict[str, int] | None
    report_only, allowed_counts = read_baseline(options.baseline)
    if no_bitcode:
        print('check_internal_allocations: no bitcode in ' + '; '.join(no_bitcode) +
              ': build the tree with GUI_FORMS_LTO=ON (Release)', file=sys.stderr)
        if not (options.report or report_only):
            return 2
    if options.report or report_only:
        return 0
    over: list[str] = []
    for name, count in sorted(counts.items()):
        limit: int = 0 if allowed_counts is None else allowed_counts.get(name, 0)
        if count > limit:
            over.append(f'{name}: {count} > {limit}')
    if over:
        print('check_internal_allocations: over the baseline: ' + ', '.join(over), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

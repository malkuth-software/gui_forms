#!/usr/bin/env python3
"""The exception gates (STXC-EXC; STXC A9 and E4).

GUI.Forms uses exceptions (there is no no-exceptions conversion; STXlib keeps
-fno-exceptions). An exception must end at a declared edge: a C ABI entry
point, an MCP handler, event dispatch, a host callback, a thread's entry
function, a program's main, or one of STXlib's fail-fast gates. The edges
are listed in tools/exception_edges.toml. Three checks:

  catch-all  (E4) a `catch (...)` outside a declared edge. Inside GUI.Forms
             a handler names what it catches ("typed try blocks where
             efficient and correct", owner); only an edge may catch
             everything, because only an edge has nowhere further to send it.
  handlers   (G-EXC-2) every handler in a declared edge ends in a failure
             result, a refusal, or fail_fast: its body matches one of the
             endings in tools/exception_edges.toml ([endings]). An empty
             handler, or one that only logs and falls through to success,
             is a finding.
  graph      (G-EXC-1) on the call graph (tools/exception_graph: the facts
             exception_facts writes per unit from a compile database), every
             throw is caught or reaches a declared edge: no exception type
             leaves a noexcept function, a destructor or a declared edge.
             Indirect calls are followed from where a function's name is
             taken at run time; a name in a constant initializer (a static
             or constexpr table) is not a call from the function holding
             the table: a call through a pointer reaches every table entry
             of the pointer's signature instead (P and X facts); a name
             passed to a declared boundary ([[boundary]]: a gate that calls
             what it is handed behind a handler that catches everything,
             such as the C ABI's call_slot) is called there, not by the
             function passing it (G facts); a call
             through std::function is an edge of its own (its
             site must be in a handler that catches everything, or in a
             declared edge).

catch-all and handlers read the sources lexically (tools/exception_scan.py)
and need no build; graph needs the facts. Each check has a shrink-only
baseline of the sites known and being fixed: a run fails on a finding not in
it, and on a baseline line that no longer matches (stale: remove it, or run
with --write-baseline, which only ever drops or lowers lines).

Usage:
  python3 -B tools/check_exception_edges.py catch-all [--baseline FILE] [--write-baseline] PATH...
  python3 -B tools/check_exception_edges.py handlers [--baseline FILE] [--write-baseline] PATH...
  python3 -B tools/check_exception_edges.py graph --facts DIR [--baseline FILE] [--write-baseline]
Common options: --edges FILE (default tools/exception_edges.toml), --root DIR.

Exit status: 0 no finding and no stale line; 1 findings or stale lines; 2 usage.
Output: one `FINDING <check> <path> <function>: <detail>` per finding,
`STALE <check> <path> <function>` per stale baseline line, then a SUMMARY.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from collections.abc import Iterable, Iterator
from dataclasses import dataclass, field
import fnmatch
import gzip
from pathlib import Path
import re
import sys
import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exception_scan  # noqa: E402

SOURCE_SUFFIXES = {'.cpp', '.hpp', '.h', '.cc', '.inc', '.mm', '.ipp'}
DEFAULT_BASELINES = {
    'catch-all': 'tools/catch_all_baseline.txt',
    'handlers': 'tools/edge_handler_baseline.txt',
    'graph': 'tools/exception_graph_baseline.txt',
}
# The types std::exception's hierarchy gives, for facts without B lines.
STANDARD_BASES = {
    'std::logic_error': 'std::exception', 'std::runtime_error': 'std::exception',
    'std::bad_alloc': 'std::exception', 'std::bad_array_new_length': 'std::bad_alloc',
    'std::length_error': 'std::logic_error', 'std::out_of_range': 'std::logic_error',
    'std::invalid_argument': 'std::logic_error', 'std::domain_error': 'std::logic_error',
    'std::system_error': 'std::runtime_error', 'std::range_error': 'std::runtime_error',
    'std::overflow_error': 'std::runtime_error', 'std::underflow_error': 'std::runtime_error',
    'std::bad_variant_access': 'std::exception', 'std::bad_optional_access': 'std::exception',
    'std::bad_function_call': 'std::exception', 'std::bad_cast': 'std::exception',
    'std::bad_any_cast': 'std::bad_cast', 'std::bad_weak_ptr': 'std::exception',
    'std::future_error': 'std::logic_error', 'std::format_error': 'std::runtime_error',
    'std::filesystem::filesystem_error': 'std::system_error', 'std::ios_base::failure': 'std::system_error',
}
ANY = '...'
TYPE_CAP = 24


@dataclass(frozen=True)
class Edge:
    path: str
    function: re.Pattern[str]
    kind: str
    # When set, the function's declaration must also contain a match (a
    # mark only entry points carry, such as GF_CALL).
    signature: re.Pattern[str] | None = None


@dataclass
class Config:
    edges: list[Edge]
    endings: list[re.Pattern[str]]
    exclude: list[str]
    exempt: list[Edge]
    # The boundaries: gates that call the functions or callable objects
    # passed to them behind a handler that catches everything (graph check,
    # G and H facts).
    boundaries: list[Edge] = field(default_factory=list)


def load_config(path: Path) -> Config:
    data = tomllib.loads(path.read_text())
    edges = [Edge(entry['path'], re.compile(entry['function']), entry['kind'],
                  re.compile(entry['signature']) if 'signature' in entry else None)
             for entry in data.get('edge', [])]
    exempt = [Edge(entry['path'], re.compile(entry['function']), entry.get('reason', 'exempt'))
              for entry in data.get('exempt', [])]
    endings = [re.compile(pattern) for pattern in data.get('endings', {}).get('patterns', [])]
    exclude = list(data.get('exclude', {}).get('paths', []))
    boundaries = [Edge(entry['path'], re.compile(entry['function']), entry.get('kind', 'boundary'))
                  for entry in data.get('boundary', [])]
    return Config(edges, endings, exclude, exempt, boundaries)


def path_matches(path: str, pattern: str) -> bool:
    if pattern.endswith('/**'):
        return path.startswith(pattern[:-3] + '/') or fnmatch.fnmatchcase(path, pattern)
    return fnmatch.fnmatchcase(path, pattern)


def function_matches(entries: list[Edge], path: str, name: str, heads: Iterable[str] = ()) -> Edge | None:
    """The entry declaring `name` in `path`: its pattern matches the qualified
    name or its last component, and, for an entry with a signature, one of
    the function's declarations (`heads`) contains a match."""
    last = name.split('::')[-1]
    for entry in entries:
        if not path_matches(path, entry.path):
            continue
        if not (entry.function.fullmatch(name) or entry.function.fullmatch(last)):
            continue
        if entry.signature is not None and not any(entry.signature.search(head) for head in heads):
            continue
        return entry
    return None


class LazyHeads:
    """A function's declarations, read only when an edge with a signature asks."""

    def __init__(self, index: 'HeadIndex', path: str, name: str) -> None:
        self.index, self.path, self.name = index, path, name

    def __iter__(self) -> Iterator[str]:
        return iter(self.index.heads(self.path, self.name))


class HeadIndex:
    """The declarations of each function in a source file, read lexically on
    first use, for edges declared by a signature (the graph's facts carry
    names, not the macros a declaration was spelled with)."""

    def __init__(self, root: Path) -> None:
        self.root = root
        self.files: dict[str, dict[str, list[str]]] = {}

    def heads(self, path: str, name: str) -> list[str]:
        if path not in self.files:
            by_name: dict[str, list[str]] = defaultdict(list)
            source = self.root / path
            if source.is_file():
                for function in exception_scan.scan(source.read_text(errors='replace')).functions:
                    by_name[function.name.split('::')[-1]].append(function.head)
            self.files[path] = by_name
        return self.files[path].get(name.split('::')[-1], [])


# -- baselines ---------------------------------------------------------------


def read_baseline(path: Path) -> Counter[tuple[str, str]]:
    counts: Counter[tuple[str, str]] = Counter()
    if not path.exists():
        return counts
    for raw in path.read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith('#'):
            continue
        fields = line.split()
        count = int(fields[-1]) if len(fields) >= 3 and fields[-1].isdigit() else 1
        name = ' '.join(fields[1:-1]) if len(fields) >= 3 and fields[-1].isdigit() else ' '.join(fields[1:])
        counts[(fields[0], name)] += count
    return counts


def write_baseline(path: Path, check: str, found: Counter[tuple[str, str]], kept: Counter[tuple[str, str]]) -> None:
    """Writes the baseline, never above what it held: lines drop or lower."""
    header = [line for line in (path.read_text().splitlines() if path.exists() else []) if line.startswith('#')]
    if not header:
        header = [f'# The {check} gate\'s baseline (tools/check_exception_edges.py {check}).',
                  '# <path> <function> <count>. This list may only shrink.']
    lines = list(header)
    for key in sorted(kept):
        count = min(kept[key], found.get(key, 0))
        if count > 0:
            lines.append(f'{key[0]} {key[1]} {count}')
    path.write_text('\n'.join(lines) + '\n')


def within(targets: list[str], baseline: Counter[tuple[str, str]]) -> Counter[tuple[str, str]]:
    """The baseline's lines for files under the targets: the others were not read, so they are not stale."""
    kept: Counter[tuple[str, str]] = Counter()
    for key, count in baseline.items():
        if any(target in ('', '.') or key[0] == target or key[0].startswith(target.rstrip('/') + '/')
               for target in targets):
            kept[key] = count
    return kept


def judge(check: str, findings: list[tuple[str, str, str]], baseline: Counter[tuple[str, str]],
          baseline_path: Path, rewrite: bool, initial: bool) -> int:
    found: Counter[tuple[str, str]] = Counter((path, name) for path, name, _ in findings)
    if initial:
        write_baseline(baseline_path, check, found, found)
        print(f'SUMMARY {check}: baseline written with {sum(found.values())} sites')
        return 0
    allowed: Counter[tuple[str, str]] = Counter()
    failures = 0
    for path, name, detail in findings:
        key = (path, name)
        if allowed[key] < baseline.get(key, 0):
            allowed[key] += 1
            continue
        print(f'FINDING {check} {path} {name}: {detail}')
        failures += 1
    stale = 0
    for key, count in sorted(baseline.items()):
        if found.get(key, 0) < count:
            print(f'STALE {check} {key[0]} {key[1]} (baseline {count}, found {found.get(key, 0)})')
            stale += 1
    if rewrite:
        write_baseline(baseline_path, check, found, baseline)
    print(f'SUMMARY {check}: {len(findings)} sites, {failures} findings, {stale} stale baseline lines')
    return 1 if failures or (stale and not rewrite) else 0


# -- the lexical checks --------------------------------------------------------


def sources(root: Path, targets: list[str], config: Config) -> list[tuple[str, Path]]:
    files: list[tuple[str, Path]] = []
    for target in targets:
        base = root / target
        candidates = [base] if base.is_file() else sorted(base.rglob('*'))
        for path in candidates:
            if path.suffix not in SOURCE_SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            if any(path_matches(relative, pattern) for pattern in config.exclude):
                continue
            files.append((relative, path))
    return files


def handler_body(scan: exception_scan.Scan, handler: exception_scan.Handler) -> str:
    end = handler.end if handler.end >= 0 else len(scan.text)
    return scan.text[handler.start + 1:end]


def catch_all_findings(root: Path, targets: list[str], config: Config) -> list[tuple[str, str, str]]:
    findings: list[tuple[str, str, str]] = []
    for relative, path in sources(root, targets, config):
        scan = exception_scan.scan(path.read_text(errors='replace'))
        for handler in scan.handlers:
            if not handler.catch_all:
                continue
            name = handler.function.name if handler.function is not None else '<namespace>'
            if function_matches(config.exempt, relative, name):
                continue
            if handler.function is not None and function_matches(config.edges, relative, name,
                                                                 [handler.function.head]):
                continue
            empty = not handler_body(scan, handler).strip()
            detail = f'line {handler.line}: catch (...) outside a declared edge' + (', empty' if empty else '')
            findings.append((relative, name, detail))
    return findings


def handler_findings(root: Path, targets: list[str], config: Config) -> list[tuple[str, str, str]]:
    findings: list[tuple[str, str, str]] = []
    for relative, path in sources(root, targets, config):
        scan = exception_scan.scan(path.read_text(errors='replace'))
        for handler in scan.handlers:
            if handler.function is None:
                continue
            edge = function_matches(config.edges, relative, handler.function.name, [handler.function.head])
            if edge is None or function_matches(config.exempt, relative, handler.function.name):
                continue
            body = handler_body(scan, handler)
            if body.strip() and any(pattern.search(body) for pattern in config.endings):
                continue
            what = 'empty' if not body.strip() else 'no failure result, refusal or fail_fast'
            findings.append((relative, handler.function.name,
                             f'line {handler.line}: {edge.kind} edge handler catch ({handler.caught}): {what}'))
    return findings


# -- the graph check -----------------------------------------------------------


def normal_type(name: str) -> str:
    name = name.replace('std::__1::', 'std::').replace('std::__2::', 'std::')
    return ' '.join(name.split())


# The callable each I fact's kind names, as findings print it. The message
# for std_function is the one the baseline already holds.
INDIRECT_DISPATCH: dict[str, str] = {
    'std_function': 'std::function',
    'unique_callback': 'UniqueCallback',
}


@dataclass
class Graph:
    names: dict[str, tuple[str, str, int]]
    noexcept: dict[str, str]
    sites: dict[str, list[tuple[int, str, str]]]
    regions: dict[str, dict[int, tuple[int, list[str]]]]
    # Indirect calls (I): function -> (region, kind), kind std_function or
    # unique_callback.
    indirect: dict[str, list[tuple[int, str]]]
    overrides: dict[str, set[str]]
    bases: dict[str, set[str]]
    # Names passed to a direct call (G): function -> (region, target, callee).
    passed: dict[str, list[tuple[int, str, str]]] = field(default_factory=lambda: defaultdict(list))
    # Callable objects passed to a direct call (H): the call operators
    # handed to each callee, as (target, callee).
    handed: list[tuple[str, str]] = field(default_factory=list)


def read_facts(directory: Path) -> Graph:
    graph = Graph({}, {}, defaultdict(list), defaultdict(dict), defaultdict(list), defaultdict(set),
                  defaultdict(set))
    for name, base in STANDARD_BASES.items():
        graph.bases[name].add(base)
    defined: set[str] = set()
    # Calls through pointers (X) reach every table entry (P) of the same
    # signature, wherever the table is: linked once every unit is read.
    table_entries: dict[str, set[str]] = defaultdict(set)
    pointer_calls: list[tuple[str, int, str]] = []
    for path in sorted(directory.glob('*.facts*')):
        opener = gzip.open if path.suffix == '.gz' else open
        with opener(path, 'rt', errors='replace') as stream:
            unit_defined: set[str] = set()
            for raw in stream:
                fields = raw.rstrip('\n').split('\t')
                tag = fields[0]
                if tag == 'N' and len(fields) >= 6:
                    function = fields[1]
                    if function in defined:
                        continue  # written by an earlier unit: its body facts are the same
                    unit_defined.add(function)
                    graph.noexcept[function] = fields[2]
                    graph.names[function] = (fields[5], fields[3], int(fields[4]) if fields[4].isdigit() else 0)
                elif tag in ('T', 'C', 'A') and len(fields) >= 4 and fields[1] in unit_defined:
                    target = normal_type(fields[3]) if tag == 'T' else fields[3]
                    graph.sites[fields[1]].append((int(fields[2]), tag, target))
                elif tag == 'K' and len(fields) >= 5 and fields[1] in unit_defined:
                    types = [normal_type(kind) for kind in fields[4].split('|') if kind]
                    graph.regions[fields[1]][int(fields[2])] = (int(fields[3]), types)
                elif tag == 'G' and len(fields) >= 5 and fields[1] in unit_defined:
                    graph.passed[fields[1]].append((int(fields[2]), fields[3], fields[4]))
                elif tag == 'H' and len(fields) >= 5 and fields[1] in unit_defined:
                    graph.handed.append((fields[3], fields[4]))
                elif tag == 'I' and len(fields) >= 4 and fields[1] in unit_defined:
                    graph.indirect[fields[1]].append((int(fields[2]), fields[3]))
                elif tag == 'P' and len(fields) >= 3:
                    table_entries[fields[2]].add(fields[1])
                elif tag == 'X' and len(fields) >= 4 and fields[1] in unit_defined:
                    pointer_calls.append((fields[1], int(fields[2]), fields[3]))
                elif tag == 'O' and len(fields) >= 3:
                    graph.overrides[fields[1]].add(fields[2])
                elif tag == 'B' and len(fields) >= 3:
                    graph.bases[normal_type(fields[1])].add(normal_type(fields[2]))
            defined |= unit_defined
    for function, region, signature in pointer_calls:
        for target in sorted(table_entries.get(signature, ())):
            graph.sites[function].append((region, 'C', target))
    return graph


def catches(graph: Graph, handler: str, thrown: str) -> bool:
    if handler == ANY:
        return True
    if thrown == ANY:
        return False
    seen: set[str] = set()
    pending = [thrown]
    while pending:
        current = pending.pop()
        if current == handler:
            return True
        if current in seen:
            continue
        seen.add(current)
        pending.extend(graph.bases.get(current, ()))
    return False


def surviving(graph: Graph, function: str, region: int, types: set[str]) -> set[str]:
    """The types that leave `function` from a site in `region`."""
    regions = graph.regions.get(function, {})
    left = set(types)
    while region and left:
        parent, handlers = regions.get(region, (0, []))
        left = {kind for kind in left if not any(catches(graph, handler, kind) for handler in handlers)}
        region = parent
    return left


def inside(graph: Graph, function: str, region: int, outer: int) -> bool:
    """Whether try region `region` is `outer` or nested in it."""
    regions = graph.regions.get(function, {})
    while region:
        if region == outer:
            return True
        region = regions.get(region, (0, []))[0]
    return False


def reaching(graph: Graph, function: str, outer: int, leaving: dict[str, set[str]]) -> set[str]:
    """The types that reach the handlers of try region `outer`: what its
    sites throw, less what the regions nested in it catch first. A bare
    `throw;` in a catch (...) rethrows exactly these (the facts' ^R)."""
    regions = graph.regions.get(function, {})
    found: set[str] = set()
    for region, tag, target in graph.sites.get(function, ()):
        if not inside(graph, function, region, outer):
            continue
        if tag == 'T' and target.startswith('^'):
            inner = int(target[1:]) if target[1:].isdigit() else 0
            # A rethrow of a region nested in this one (its handler sits in
            # the region around it); never of `outer` itself, which encloses it.
            thrown = reaching(graph, function, inner, leaving) if inner and inner != outer else {ANY}
        else:
            thrown = site_types(graph, tag, target, leaving)
        current = region
        while current and current != outer and thrown:
            parent, handlers = regions.get(current, (0, []))
            thrown = {kind for kind in thrown if not any(catches(graph, handler, kind) for handler in handlers)}
            current = parent
        found |= thrown
    return found


def site_types(graph: Graph, tag: str, target: str, leaving: dict[str, set[str]]) -> set[str]:
    """What one site may throw: a throw's type, or what its callees pass on
    (nothing from a noexcept callee). A rethrow (^R) is resolved by the caller."""
    if tag == 'T':
        return set() if target.startswith('^') else {target}
    thrown: set[str] = set()
    for callee in [target, *graph.overrides.get(target, ())]:
        if not is_noexcept(graph, callee):
            thrown |= leaving.get(callee, set())
    return thrown


def covered_by_catch_all(graph: Graph, function: str, region: int) -> bool:
    regions = graph.regions.get(function, {})
    while region:
        parent, handlers = regions.get(region, (0, []))
        if ANY in handlers or 'std::exception' in handlers:
            return True
        region = parent
    return False


def is_noexcept(graph: Graph, function: str) -> bool:
    return graph.noexcept.get(function) in ('1', 'd')


def escapes(graph: Graph) -> dict[str, set[str]]:
    """The exception types that may leave each function, to a fixed point.
    A noexcept function passes nothing to its callers (std::terminate ends
    the process there instead); a call to a virtual method may reach any
    override; a name taken counts as a call from where it is taken."""
    callers: dict[str, set[str]] = defaultdict(set)
    for function, sites in graph.sites.items():
        for _, tag, target in sites:
            if tag in ('C', 'A'):
                callers[target].add(function)
                for override in graph.overrides.get(target, ()):
                    callers[override].add(function)
    leaving: dict[str, set[str]] = defaultdict(set)
    pending = list(graph.sites)
    queued = set(pending)
    while pending:
        function = pending.pop()
        queued.discard(function)
        found: set[str] = set()
        for region, tag, target in graph.sites.get(function, ()):
            if tag == 'T' and target.startswith('^'):
                outer = int(target[1:]) if target[1:].isdigit() else 0
                thrown = reaching(graph, function, outer, leaving) if outer else {ANY}
            else:
                thrown = site_types(graph, tag, target, leaving)
            if thrown:
                found |= surviving(graph, function, region, thrown)
        if len(found) > TYPE_CAP:
            found = {ANY}
        if found - leaving[function]:
            leaving[function] |= found
            for caller in callers.get(function, ()):
                if caller not in queued:
                    queued.add(caller)
                    pending.append(caller)
    return leaving


def resolve_passed(graph: Graph, config: Config) -> None:
    """Each name passed to a direct call (G) becomes a name taken (A) by the
    function passing it, unless the callee is a declared boundary: that gate
    calls it behind a handler that catches everything, so nothing it throws
    reaches the function passing it (or the gate's own callers)."""
    for function, entries in graph.passed.items():
        for region, target, callee in entries:
            name, path, _ = graph.names.get(callee, ('', '', 0))
            if name and function_matches(config.boundaries, path, name) is not None:
                continue
            graph.sites[function].append((region, 'A', target))
    graph.passed = defaultdict(list)


def behind_boundaries(graph: Graph, config: Config) -> set[str]:
    """The call operators handed (H) to a declared boundary: the boundary
    calls them inside its own handler that catches everything, so their
    std::function calls are made behind it. What they throw is followed
    through the boundary's body as usual."""
    covered: set[str] = set()
    for target, callee in graph.handed:
        name, path, _ = graph.names.get(callee, ('', '', 0))
        if name and function_matches(config.boundaries, path, name) is not None:
            covered.add(target)
    return covered


def graph_findings(graph: Graph, config: Config, root: Path | None = None) -> list[tuple[str, str, str]]:
    resolve_passed(graph, config)
    gated = behind_boundaries(graph, config)
    leaving = escapes(graph)
    index = HeadIndex(root if root is not None else Path('.'))
    findings: list[tuple[str, str, str]] = []
    for function, (name, path, line) in sorted(graph.names.items(), key=lambda item: item[1]):
        if not path or path.startswith('/') or any(path_matches(path, pattern) for pattern in config.exclude):
            continue  # not first-party
        if function_matches(config.exempt, path, name):
            continue
        edge = function_matches(config.edges, path, name, LazyHeads(index, path, name))
        types = sorted(leaving.get(function, set()))
        if types and (is_noexcept(graph, function) or edge is not None):
            where = f'{edge.kind} edge' if edge is not None else 'noexcept function'
            findings.append((path, name, f'line {line}: {", ".join(types)} may leave this {where}'))
        if edge is None and function not in gated:
            for region, kind in graph.indirect.get(function, ()):
                if not covered_by_catch_all(graph, function, region):
                    dispatch: str = INDIRECT_DISPATCH.get(kind, 'std::function')
                    findings.append((path, name, f'line {line}: a {dispatch} call outside a handler that '
                                                 f'catches everything ({dispatch} dispatch is an edge)'))
    return findings


# -- main ------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description='The exception gates (E4, G-EXC-1, G-EXC-2).')
    parser.add_argument('check', choices=['catch-all', 'handlers', 'graph'])
    parser.add_argument('paths', nargs='*')
    parser.add_argument('--root', default='.')
    parser.add_argument('--edges', default='tools/exception_edges.toml')
    parser.add_argument('--baseline')
    parser.add_argument('--write-baseline', action='store_true',
                        help='drop or lower the baseline lines no longer found (never adds)')
    parser.add_argument('--initial-baseline', action='store_true',
                        help='write the baseline from every site found (once, when a gate lands)')
    parser.add_argument('--facts', help='the directory of exception_facts output (graph)')
    arguments = parser.parse_args(argv)
    root = Path(arguments.root).resolve()
    config = load_config(root / arguments.edges)
    baseline_path = root / (arguments.baseline or DEFAULT_BASELINES[arguments.check])
    baseline = read_baseline(baseline_path)
    if arguments.check == 'graph':
        if not arguments.facts:
            parser.error('graph needs --facts')
        facts = Path(arguments.facts)
        if not any(facts.glob('*.facts*')):
            print(f'check_exception_edges: no facts in {facts}', file=sys.stderr)
            return 2
        findings = graph_findings(read_facts(facts), config, root)
    else:
        if not arguments.paths:
            parser.error(f'{arguments.check} needs at least one path')
        collect = catch_all_findings if arguments.check == 'catch-all' else handler_findings
        findings = collect(root, arguments.paths, config)
        if not arguments.write_baseline:
            baseline = within(arguments.paths, baseline)
    return judge(arguments.check, findings, baseline, baseline_path,
                 arguments.write_baseline, arguments.initial_baseline)


if __name__ == '__main__':
    sys.exit(main())

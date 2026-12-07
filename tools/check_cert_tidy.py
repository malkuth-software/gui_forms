#!/usr/bin/env python3
"""The CERT checks clang-tidy runs as a gate (STXC A6, A7; audit B1).

    check_cert_tidy.py --build BUILD_DIR [--jobs N] [--clang-tidy PATH]
                       [--changed-from REF [--ninja PATH]]
                       [--shard K/N --report FILE]

Runs clang-tidy with three checks over every first-party translation unit of a
built tree's compilation database (BUILD_DIR/compile_commands.json; configure
with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON and build first, so generated headers
exist), and fails on any finding:

- cert-err58-cpp: a static or thread-local object whose initialisation can
  throw. An allocation failure before main cannot be caught; static tables
  are constexpr (string_view, fixed arrays) instead.
- cert-err33-c: a discarded result of a C library call whose failure matters
  (fprintf, fflush, snprintf, fclose and the rest of the CERT ERR33-C table).
  A result discarded on purpose is static_cast<void>(...) ((void) in C),
  with the reason beside it.
- bugprone-exception-escape: an exception that can leave a function that
  must not throw: a noexcept function, a destructor, a move constructor or
  assignment, swap, or main (CERT DCL57-CPP, ERR55-CPP; STXC-CPP-1, audit
  A5 / G-EXC-3). A precondition that rules the throw out is asserted
  through a non-throwing helper (src/core/failure/proven_calls.hpp), never
  left implicit. The check runs with its defaults.

First-party means a source under include, src, demo, examples, lab or tools
of this checkout, and not under third_party; headers are reported from the
same directories. A finding in a header is reported once, however many
units include it. The tidy is the one next to the database's compiler (the
same LLVM), else the one on PATH; none found is a failure, never a skip.

With --changed-from REF (a pull request: its base) only the units the
change can affect are checked: the first-party units changed since the
merge base of REF and HEAD, and the units whose recorded header
dependencies (ninja -t deps in BUILD_DIR) name a changed header. A change
to the build's configuration (CMakeLists.txt, cmake/) or to this gate, or a
tree without ninja's dependency records, checks every unit; a change that
reaches no unit checks none and passes. Without --changed-from (a push to
main) every unit is checked.

With --shard K/N --report FILE it checks only shard K of N of the selected
units (tools/stxc_passes/gate_shards.py: a deterministic partition balanced
by each unit's dependency count) and writes the shard's report instead of judging:
tools/collect_source_gates.py joins the N reports and fails on any finding
or unchecked unit. native.yml runs it so, after the Linux x64 build.

Exit status: 0 clean (with --report: the report is written), 1 findings,
2 the gate could not run (no database, no tidy, a unit that did not parse,
or git unable to compare with REF).
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'stxc_passes'))
import gate_shards  # noqa: E402

ROOT: Path = Path(__file__).resolve().parent.parent
CHECKS: tuple[str, ...] = ('cert-err33-c', 'cert-err58-cpp', 'bugprone-exception-escape')
FIRST_PARTY: tuple[str, ...] = ('include', 'src', 'demo', 'examples', 'lab', 'tools')
SOURCE_SUFFIXES: frozenset[str] = frozenset(('.c', '.cc', '.cpp', '.cxx', '.m', '.mm'))
# Changed paths that can change every unit's findings: the whole pass runs.
FULL_PASS_PATHS: tuple[str, ...] = ('CMakeLists.txt', 'cmake/', 'tools/check_cert_tidy.py', '.clang-tidy')
FINDING: re.Pattern[str] = re.compile(r'^(.+?):(\d+):(\d+): (?:warning|error): (.*?) \[([\w.,-]+)\]$')


def first_party(path: Path, root: Path) -> bool:
    """Whether `path` is one of this checkout's own sources or headers."""
    try:
        relative: Path = path.resolve().relative_to(root)
    except ValueError:
        return False
    parts: tuple[str, ...] = relative.parts
    return len(parts) > 1 and parts[0] in FIRST_PARTY and 'third_party' not in parts


def unit_path(entry: dict[str, object]) -> Path:
    """The source a compilation-database entry compiles, absolute."""
    file_text: str = str(entry['file'])
    directory: Path = Path(str(entry.get('directory', '.')))
    path: Path = Path(file_text)
    if not path.is_absolute():
        path = directory / path
    return path


def units(database: list[dict[str, object]], root: Path) -> list[Path]:
    """The first-party sources of the database, each once, in order."""
    seen: set[Path] = set()
    chosen: list[Path] = []
    entry: dict[str, object]
    for entry in database:
        path: Path = unit_path(entry)
        if path.suffix not in SOURCE_SUFFIXES or not first_party(path, root) or path in seen:
            continue
        seen.add(path)
        chosen.append(path)
    return chosen


def compiler_of(entry: dict[str, object]) -> str:
    """The first word of an entry's command: its compiler."""
    arguments: object = entry.get('arguments')
    if isinstance(arguments, list) and arguments:
        return str(arguments[0])
    words: list[str] = shlex.split(str(entry.get('command', '')))
    return words[0] if words else ''


def find_tidy(given: str, database: list[dict[str, object]]) -> str:
    """clang-tidy: the one given, the one beside the compiler, or PATH's; '' when none."""
    if given:
        return given if shutil.which(given) else ''
    if database:
        compiler: str = compiler_of(database[0])
        if os.path.isabs(compiler):
            beside: Path = Path(compiler).resolve().parent / 'clang-tidy'
            if beside.is_file() and os.access(beside, os.X_OK):
                return str(beside)
    found: str | None = shutil.which('clang-tidy')
    return found or ''


def git_lines(root: Path, *arguments: str) -> list[str] | None:
    """The non-empty output lines of a git command in `root`, or None when it fails."""
    completed: subprocess.CompletedProcess[str] = subprocess.run(
        ['git', '-C', str(root), *arguments], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        check=False)
    if completed.returncode != 0:
        return None
    return [line.strip() for line in completed.stdout.splitlines() if line.strip()]


def changed_paths(root: Path, base: str) -> list[str] | None:
    """The paths (relative to `root`) changed between the merge base of `base` and HEAD, or None."""
    merge_base: list[str] | None = git_lines(root, 'merge-base', base, 'HEAD')
    if not merge_base:
        return None
    return git_lines(root, 'diff', '--name-only', '--no-renames', merge_base[0], 'HEAD')


def entry_output(entry: dict[str, object]) -> Path | None:
    """The object file a compilation-database entry writes, absolute, or None."""
    directory: Path = Path(str(entry.get('directory', '.')))
    output: object = entry.get('output')
    if output is None:
        arguments: object = entry.get('arguments')
        words: list[str] = ([str(word) for word in arguments] if isinstance(arguments, list)
                            else shlex.split(str(entry.get('command', ''))))
        index: int
        for index in range(len(words) - 1):
            if words[index] == '-o':
                output = words[index + 1]
                break
    if output is None:
        return None
    path: Path = Path(str(output))
    if not path.is_absolute():
        path = directory / path
    return Path(os.path.normpath(path))


def parse_ninja_deps(text: str, build: Path) -> dict[Path, set[Path]]:
    """`ninja -t deps` output as each object's recorded dependencies, all absolute."""
    dependencies: dict[Path, set[Path]] = {}
    current: set[Path] | None = None
    line: str
    for line in text.splitlines():
        if not line.strip():
            current = None
            continue
        if not line[0].isspace():
            target: str = line.split(': #deps', 1)[0] if ': #deps' in line else ''
            if not target:
                current = None
                continue
            path: Path = Path(target)
            if not path.is_absolute():
                path = build / path
            current = dependencies.setdefault(Path(os.path.normpath(path)), set())
            continue
        if current is not None:
            dependency: Path = Path(line.strip())
            if not dependency.is_absolute():
                dependency = build / dependency
            current.add(Path(os.path.normpath(dependency)))
    return dependencies


def ninja_dependencies(ninja: str, build: Path) -> dict[Path, set[Path]] | None:
    """The build's recorded header dependencies by object, or None when ninja has none."""
    if not shutil.which(ninja):
        return None
    completed: subprocess.CompletedProcess[str] = subprocess.run(
        [ninja, '-C', str(build), '-t', 'deps'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
        check=False)
    if completed.returncode != 0:
        return None
    dependencies: dict[Path, set[Path]] = parse_ninja_deps(completed.stdout, build)
    return dependencies or None


def affected_units(chosen: list[Path], database: list[dict[str, object]], root: Path, changed: list[str],
                   dependencies: dict[Path, set[Path]] | None) -> list[Path]:
    """The units of `chosen` that `changed` (paths relative to `root`) can affect, in order."""
    path_text: str
    for path_text in changed:
        if any(path_text == name or (name.endswith('/') and path_text.startswith(name)) for name in FULL_PASS_PATHS):
            return chosen
    if dependencies is None:
        return chosen
    changed_set: set[Path] = {Path(os.path.normpath(root / path_text)) for path_text in changed}
    objects: dict[Path, Path] = {}
    entry: dict[str, object]
    for entry in database:
        output: Path | None = entry_output(entry)
        if output is not None:
            objects[Path(os.path.normpath(unit_path(entry)))] = output
    affected: list[Path] = []
    unit: Path
    for unit in chosen:
        normal: Path = Path(os.path.normpath(unit))
        if normal in changed_set:
            affected.append(unit)
            continue
        output = objects.get(normal)
        if output is not None and dependencies.get(output, set()) & changed_set:
            affected.append(unit)
    return affected


def header_filter(root: Path) -> str:
    """The regular expression of the first-party headers clang-tidy reports from."""
    directories: str = '|'.join(FIRST_PARTY)
    return '^' + re.escape(root.as_posix()) + '/(' + directories + ')/'


def parse_findings(output: str, root: Path) -> set[tuple[str, int, int, str, str]]:
    """The first-party findings in clang-tidy's output: (path, line, column, check, message)."""
    findings: set[tuple[str, int, int, str, str]] = set()
    line: str
    for line in output.splitlines():
        match: re.Match[str] | None = FINDING.match(line.strip())
        if match is None:
            continue
        path: Path = Path(match.group(1))
        checks: list[str] = [check for check in match.group(5).split(',') if check in CHECKS]
        if not checks or not first_party(path, root):
            continue
        relative: str = path.resolve().relative_to(root).as_posix()
        findings.add((relative, int(match.group(2)), int(match.group(3)), checks[0], match.group(4)))
    return findings


def run_unit(tidy: str, build: Path, root: Path, path: Path) -> tuple[Path, int, str]:
    command: list[str] = [tidy, '-p', str(build), '--quiet', '--use-color=0',
                          '--checks=-*,' + ','.join(CHECKS), '--header-filter=' + header_filter(root),
                          str(path)]
    completed: subprocess.CompletedProcess[str] = subprocess.run(
        command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
    return path, completed.returncode, completed.stdout


def main(argv: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--build', type=Path, required=True, help='a built tree with compile_commands.json')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--clang-tidy', dest='clang_tidy', default='', help='the clang-tidy to run')
    parser.add_argument('--root', type=Path, default=ROOT, help='the checkout (default: this one)')
    parser.add_argument('--changed-from', dest='changed_from', default='',
                        help='check only the units changed since the merge base with this ref')
    parser.add_argument('--ninja', default='ninja', help='the ninja whose dependency records name the includers')
    parser.add_argument('--shard', default='', help='K/N: check only shard K of N of the selected units')
    parser.add_argument('--report', type=Path, default=None,
                        help='with --shard: write the shard\'s report here (tools/stxc_passes/gate_shards.py) '
                             'instead of judging')
    arguments: argparse.Namespace = parser.parse_args(argv)
    shard: tuple[int, int] | None = None
    if arguments.shard or arguments.report:
        if not (arguments.shard and arguments.report):
            parser.error('--shard and --report go together')
        try:
            shard = gate_shards.parse_shard(arguments.shard)
        except ValueError as error:
            parser.error(str(error))
    root: Path = arguments.root.resolve()
    database_path: Path = arguments.build / 'compile_commands.json'
    if not database_path.is_file():
        print(f'check_cert_tidy: no {database_path}; configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
              file=sys.stderr)
        return 2
    database: list[dict[str, object]] = json.loads(database_path.read_text(encoding='utf-8'))
    tidy: str = find_tidy(arguments.clang_tidy, database)
    if not tidy:
        print('check_cert_tidy: no clang-tidy beside the compiler or on PATH (Linux CI: clang-tidy-23)',
              file=sys.stderr)
        return 2
    chosen: list[Path] = units(database, root)
    if not chosen:
        print(f'check_cert_tidy: {database_path} lists no first-party unit under {root}', file=sys.stderr)
        return 2
    every: int = len(chosen)
    if arguments.changed_from:
        changed: list[str] | None = changed_paths(root, arguments.changed_from)
        if changed is None:
            print(f'check_cert_tidy: git cannot compare {arguments.changed_from} with HEAD in {root}',
                  file=sys.stderr)
            return 2
        chosen = affected_units(chosen, database, root, changed,
                                ninja_dependencies(arguments.ninja, arguments.build.resolve()))
        print(f'check_cert_tidy: {len(changed)} path(s) changed since {arguments.changed_from}; '
              f'{len(chosen)} of {every} unit(s) affected')
    affected: list[Path] = chosen
    if shard is not None:
        chosen = gate_shards.shard_by_cost(affected, shard[0], shard[1],
                                           gate_shards.unit_costs(database, arguments.build, arguments.ninja))
        print(f'check_cert_tidy: shard {shard[0]}/{shard[1]}: {len(chosen)} of {len(affected)} unit(s)')
    findings: set[tuple[str, int, int, str, str]] = set()
    broken: list[tuple[Path, str]] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, arguments.jobs)) as pool:
        futures: list[concurrent.futures.Future[tuple[Path, int, str]]] = [
            pool.submit(run_unit, tidy, arguments.build, root, path) for path in chosen]
        future: concurrent.futures.Future[tuple[Path, int, str]]
        for future in futures:
            path, status, output = future.result()
            found: set[tuple[str, int, int, str, str]] = parse_findings(output, root)
            findings |= found
            # A unit that did not parse is no proof of anything.
            if status != 0 and not found:
                broken.append((path, output))
    finding: tuple[str, int, int, str, str]
    for finding in sorted(findings):
        print(f'{finding[0]}:{finding[1]}:{finding[2]}: [{finding[3]}] {finding[4]}')
    for path, output in broken:
        print(f'check_cert_tidy: clang-tidy failed on {path}:\n{output}', file=sys.stderr)
    print(f'check_cert_tidy: {len(chosen)} unit(s), checks {", ".join(CHECKS)}; '
          f'{len(findings)} finding(s), {len(broken)} unit(s) not checked')
    if shard is not None and arguments.report is not None:
        gate_shards.write_report(arguments.report, 'tidy', shard, len(affected) == every,
                                 [gate_shards.relative(unit, root) for unit in affected],
                                 [gate_shards.relative(unit, root) for unit in chosen],
                                 [gate_shards.relative(path, root) for path, _ in broken],
                                 [list(each) for each in sorted(findings)])
        return 2 if broken else 0
    if broken:
        return 2
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""The CERT checks clang-tidy runs as a gate (STXC A6, A7; audit B1).

    check_cert_tidy.py --build BUILD_DIR [--jobs N] [--clang-tidy PATH]

Runs clang-tidy with two checks over every first-party translation unit of a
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

First-party means a source under include, src, demo, examples, lab or tools
of this checkout, and not under third_party; headers are reported from the
same directories. A finding in a header is reported once, however many
units include it. The tidy is the one next to the database's compiler (the
same LLVM), else the one on PATH; none found is a failure, never a skip.

tools/ci_build.py runs it after the Linux x64 build. Exit status: 0 clean,
1 findings, 2 the gate could not run.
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

ROOT: Path = Path(__file__).resolve().parent.parent
CHECKS: tuple[str, ...] = ('cert-err33-c', 'cert-err58-cpp')
FIRST_PARTY: tuple[str, ...] = ('include', 'src', 'demo', 'examples', 'lab', 'tools')
SOURCE_SUFFIXES: frozenset[str] = frozenset(('.c', '.cc', '.cpp', '.cxx', '.m', '.mm'))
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
    arguments: argparse.Namespace = parser.parse_args(argv)
    root: Path = arguments.root.resolve()
    database_path: Path = arguments.build / 'compile_commands.json'
    if not database_path.is_file():
        print(f'check_cert_tidy: no {database_path}; configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
              file=sys.stderr)
        return 2
    database: list[dict[str, object]] = json.loads(database_path.read_text(encoding='utf-8'))
    tidy: str = find_tidy(arguments.clang_tidy, database)
    if not tidy:
        print('check_cert_tidy: no clang-tidy beside the compiler or on PATH (Linux CI: clang-tidy-22)',
              file=sys.stderr)
        return 2
    chosen: list[Path] = units(database, root)
    if not chosen:
        print(f'check_cert_tidy: {database_path} lists no first-party unit under {root}', file=sys.stderr)
        return 2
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
    if broken:
        return 2
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

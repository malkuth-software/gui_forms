#!/usr/bin/env python3
"""Regression fixtures of exception_facts (gate G-EXC-1).

Each tools/exception_graph/fixtures/<name>.<cpp|mm|c>.in is a crash shape the
tool once failed on, or a shape it must handle (catch (...) handlers, whose
caught type is null; dependent types before instantiation; lambdas;
structured bindings; a C unit). The files end in .in so the source gates
(house style, std rules, casts) leave them alone. For each fixture this runs
the tool on a copy with its real suffix, with a fixed compile command, and
checks that the tool exits 0, that the facts end with END, that every
`expect:` line of the fixture (tab-separated fields, each a glob: `*` for any field)
matches a facts line, and that no `expect-none:` line does. `expect-only:
END` means the facts are END alone.

Usage:
  python3 -B tools/exception_graph/check_fixtures.py [--tool PATH]
The tool defaults to build/exception_graph/exception_facts (run.sh builds
it). Exit status 0 when every fixture passes, 1 otherwise, 2 without a tool.
"""
from __future__ import annotations

import argparse
import fnmatch
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE: Path = Path(__file__).resolve().parent
ROOT: Path = HERE.parent.parent


def expectations(text: str) -> tuple[list[list[str]], bool, list[list[str]]]:
    """The fixture's expected facts lines, whether END must be alone, and the
    lines that must not appear (`expect-none:`)."""
    expected: list[list[str]] = []
    absent: list[list[str]] = []
    only_end: bool = False
    line: str
    for line in text.splitlines():
        stripped: str = line.strip().lstrip('/*').strip()
        if stripped.endswith('*/'):
            stripped = stripped[:-2].strip()
        if stripped.startswith('expect:'):
            expected.append(stripped[len('expect:'):].strip().split('\t'))
        elif stripped.startswith('expect-none:'):
            absent.append(stripped[len('expect-none:'):].strip().split('\t'))
        elif stripped.startswith('expect-only:') and stripped.endswith('END'):
            only_end = True
    return expected, only_end, absent


def matches(pattern: list[str], fields: list[str]) -> bool:
    if len(pattern) != len(fields):
        return False
    return all(fnmatch.fnmatchcase(got, want) for want, got in zip(pattern, fields))


def check(tool: Path, fixture: Path, scratch: Path) -> list[str]:
    name: str = fixture.name[:-len('.in')]
    source: Path = scratch / name
    shutil.copyfile(fixture, source)
    out: Path = scratch / (name + '.facts')
    language: list[str] = ['-xc'] if name.endswith('.c') else ['-xc++', '-std=c++20']
    if name.endswith('.mm'):
        language = ['-xobjective-c++', '-std=c++20', '-fobjc-runtime=macosx-14.0']
    completed = subprocess.run([str(tool), '--root', str(scratch), '--out', str(out), str(source), '--',
                                *language], capture_output=True, text=True, check=False)
    problems: list[str] = []
    if completed.returncode != 0:
        tail: str = ' '.join((completed.stdout + completed.stderr).splitlines()[-3:])
        problems.append(f'{name}: exit {completed.returncode}: {tail}')
        return problems
    lines: list[str] = out.read_text(encoding='utf-8', errors='replace').splitlines() if out.is_file() else []
    if not lines or lines[-1] != 'END':
        problems.append(f'{name}: the facts do not end with END')
        return problems
    expected, only_end, absent = expectations(fixture.read_text(encoding='utf-8'))
    if only_end and lines != ['END']:
        problems.append(f'{name}: expected END alone, got {len(lines)} lines')
    rows: list[list[str]] = [line.split('\t') for line in lines]
    pattern: list[str]
    for pattern in expected:
        if not any(matches(pattern, row) for row in rows):
            wanted: str = ' | '.join(pattern)
            problems.append(f'{name}: no facts line matches [{wanted}]')
    for pattern in absent:
        if any(matches(pattern, row) for row in rows):
            unwanted: str = ' | '.join(pattern)
            problems.append(f'{name}: a facts line matches [{unwanted}], which must not appear')
    return problems


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--tool', type=Path, default=ROOT / 'build' / 'exception_graph' / 'exception_facts')
    arguments = parser.parse_args(argv)
    if not arguments.tool.is_file():
        print(f'check_fixtures: no tool at {arguments.tool} (sh tools/exception_graph/build.sh builds it)',
              file=sys.stderr)
        return 2
    fixtures: list[Path] = sorted((HERE / 'fixtures').glob('*.in'))
    problems: list[str] = []
    with tempfile.TemporaryDirectory() as directory:
        fixture: Path
        for fixture in fixtures:
            problems.extend(check(arguments.tool, fixture, Path(directory)))
    for problem in problems:
        print(problem)
    print(f'check_fixtures: {len(fixtures)} fixture(s), {len(problems)} problem(s)')
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

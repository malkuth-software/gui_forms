#!/usr/bin/env python3
"""Run the house-style checks that apply to the files you touched.

    python3 tools/preflight.py                  files changed since the last commit, new ones included
    python3 tools/preflight.py --since COMMIT   files changed since COMMIT as well
    python3 tools/preflight.py --all            every first-party directory, as docs/dev/contributing.md lists

The checks that read single files get only the touched files. The checks
that compare generated files with the headers read the whole tree, so they
run only when a public header or a manifest changed. Exit status 1 when any
check fails; every check runs, so one run shows every finding.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import subprocess
import sys

ROOT: Path = Path(__file__).resolve().parents[1]
SOURCE_DIRECTORIES: tuple[str, ...] = ('include', 'src', 'lab', 'demo', 'examples', 'tools', 'fuzz')
LIFETIME_DIRECTORIES: tuple[str, ...] = ('include', 'src', 'lab', 'demo', 'examples', 'tools')
SOURCE_SUFFIXES: tuple[str, ...] = ('.c', '.cc', '.cpp', '.h', '.hpp', '.m', '.mm')
EXAMPLE_PLACES: tuple[str, ...] = ('docs', 'examples', 'demo/pages')
EXAMPLE_SUFFIXES: tuple[str, ...] = ('.form', '.md', '.cpp', '.hpp', '.cc', '.h')
STD_RULES: tuple[str, ...] = ('-I', 'tools/check_std_rules.py', '--config', 'tools/std_rules.toml')
GENERATED_CHECKS: tuple[tuple[str, ...], ...] = (
    ('-B', 'tools/export_annotations.py', 'check'),
    ('-B', 'tools/control_registry.py', 'members', '--check'),
    ('-B', 'tools/abi_class_tables.py', '--check'))


def git_paths(arguments: tuple[str, ...]) -> set[str]:
    """The paths a git command prints, separated by NUL."""
    answer: subprocess.CompletedProcess[str] = subprocess.run(
        ('git', '-C', str(ROOT)) + arguments, check=True, capture_output=True, text=True)
    return {path for path in answer.stdout.split('\0') if path != ''}


def touched_files(since: str) -> list[str]:
    """The files that differ from since, and new files, without the deleted ones."""
    changed: set[str] = git_paths(('diff', '--name-only', '--no-renames', '--diff-filter=d', '-z', since, '--'))
    created: set[str] = git_paths(('ls-files', '--others', '--exclude-standard', '-z'))
    return sorted(changed | created)


def is_under(path: str, directories: tuple[str, ...]) -> bool:
    return any(path.startswith(directory + '/') for directory in directories)


def checks_for(files: list[str]) -> list[tuple[str, ...]]:
    """The checks for the touched files, each as python3's arguments."""
    sources: list[str] = [path for path in files if path.endswith(SOURCE_SUFFIXES)]
    styled: list[str] = [path for path in sources if is_under(path, SOURCE_DIRECTORIES)]
    lifetimes: list[str] = [path for path in sources if is_under(path, LIFETIME_DIRECTORIES)]
    examples: list[str] = [path for path in files
                           if path.endswith(EXAMPLE_SUFFIXES) and is_under(path, EXAMPLE_PLACES)]
    checks: list[tuple[str, ...]] = []
    if styled:
        checks.append(('-B', 'tools/check_house_style.py', *styled))
    if lifetimes:
        checks.append(('-B', 'tools/check_lifetime_rules.py', *lifetimes))
    if examples:
        checks.append(('-B', 'tools/check_example_placement.py', *examples))
    if any(is_under(path, ('include', 'manifests')) for path in files):
        checks.extend(GENERATED_CHECKS)
    return checks


def all_checks() -> list[tuple[str, ...]]:
    return [
        ('-B', 'tools/check_house_style.py', *SOURCE_DIRECTORIES),
        ('-B', 'tools/check_lifetime_rules.py', *LIFETIME_DIRECTORIES),
        *GENERATED_CHECKS,
        STD_RULES,
        ('-I', 'tools/std_surface_census.py', 'check'),
        ('-B', 'tools/check_stxc_smells.py'),
        ('-B', 'tools/check_example_placement.py', *EXAMPLE_PLACES)]


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    scope: argparse._MutuallyExclusiveGroup = parser.add_mutually_exclusive_group()
    scope.add_argument('--since', metavar='COMMIT', default='HEAD')
    scope.add_argument('--all', action='store_true')
    options: argparse.Namespace = parser.parse_args()
    checks: list[tuple[str, ...]] = all_checks() if options.all else checks_for(touched_files(options.since))
    if not checks:
        print('preflight: no touched file has a check')
        return 0
    failed: list[str] = []
    for check in checks:
        name: str = Path(check[1]).name
        print('preflight: ' + name, flush=True)
        if subprocess.run((sys.executable, *check), cwd=ROOT).returncode != 0:
            failed.append(name)
    if failed:
        print('preflight: failed: ' + ', '.join(failed))
        return 1
    print('preflight: ' + str(len(checks)) + ' checks passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())

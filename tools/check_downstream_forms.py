#!/usr/bin/env python3
"""Runs this commit's form compiler over the forms of the projects that pin GUI.Forms.

A language rule the form compiler gains (E822 form_bounds_in_flow, say) refuses a form of
a project that pins GUI.Forms, and that project's build then stops when its pin moves. Here
the refusal stops this commit's CI instead. The check reads each project's tree at the head
of its default branch, the commit that pins GUI.Forms. It never configures or builds a
project.

Each form is compiled on its own, without the project's build options. So the refusals
that only those options settle are not findings:
- E802 form_type_unknown: the project's own types and composites (TYPES, COMPOSITES);
- E812 form_generation_refused: a binding without its MODEL, or a class name the
  project's CLASS settles.
A mockup (a form beside a .fixture of its own name, or in a mockups directory) is read
by FormMockup, not the form compiler, and its `on-<interaction>` handlers record
themselves (docs/user/mockups.md). So a mockup's E816 form_handler_removed is not a
finding either.

Every other refusal is a finding: the document breaks a rule of the language as this
commit has it.

Every check run also checks itself, as its negative control. A copy of
examples/reference/forms/bound_values.form, with `bounds` on a child of its flex-panel,
must come back as an E822 finding. If it does not, the run fails.

Usage:
  python3 -B tools/check_downstream_forms.py fetch --into DIR
  python3 -B tools/check_downstream_forms.py check --compiler PATH --root DIR --scratch DIR

fetch clones each project of PINNING_PROJECTS into DIR/<name>, shallow, at its default
branch and without credentials: they are public. A project that cannot be fetched is
reported and skipped, never failed (census rule).
check compiles every *.form under DIR's projects. It prints one line per finding and
exits 1 when there is any, or when the negative control is not found.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
from typing import NamedTuple

CHECKOUT: Path = Path(__file__).resolve().parents[1]

# The public projects that pin GUI.Forms, as (name, repository). The head of each
# one's default branch is the commit that pins this tree. Pocket Reference is the
# devkit's pocket_reference/, so the devkit covers it; the standalone repository is
# being retired. The site (malkuth-software/malkuthsoft.com) and Pocket Bible
# (falseywinchnet/pocket-bible) are private, so no anonymous clone reaches them, and
# they are not checked here.
PINNING_PROJECTS: tuple[tuple[str, str], ...] = (
    ('gui_forms_devkit', 'malkuth-software/gui_forms_devkit'),
    ('plan-paint', 'malkuth-software/plan-paint'),
    ('swiftedit', 'malkuth-software/swiftedit'),
)

# Refusals that only a project's own build options settle (see the module text).
PROJECT_CODES: frozenset[str] = frozenset({'E802', 'E812'})

# Refusals a mockup's loader accepts: its handlers record themselves (see the module text).
MOCKUP_CODES: frozenset[str] = frozenset({'E816'})

# Directories of a project's tree that hold no first-party forms.
SKIPPED_DIRECTORIES: frozenset[str] = frozenset({'.git', '.build', 'build', 'third_party', 'node_modules',
                                                  'generated', '_deps'})

# The negative control: a copy of a reference form with bounds on a flex-panel's child.
CONTROL_SOURCE: Path = CHECKOUT / 'examples/reference/forms/bound_values.form'
CONTROL_FROM: str = '<button id="back" text="Back"'
CONTROL_TO: str = '<button id="back" text="Back" bounds="10 10 100 30"'
CONTROL_CODE: str = 'E822'

DIAGNOSTIC: re.Pattern[str] = re.compile(r': (error|warning): (E\d{3}) (\w+):')


class Finding(NamedTuple):
    """One refusal of one form that the project's options would not settle."""
    form: str
    code: str
    line: str


def diagnostic_findings(form: str, status: int, errors: str, mockup: bool = False) -> list[Finding]:
    """The findings in one compiler run over `form`: its exit status and standard error.
    A refusal with no diagnostic in a code we know (exit 2, or a crash) is a finding too.
    For a mockup, MOCKUP_CODES are not findings."""
    settled: frozenset[str] = PROJECT_CODES | MOCKUP_CODES if mockup else PROJECT_CODES
    findings: list[Finding] = []
    recognised: bool = False
    line: str
    for line in errors.splitlines():
        match: re.Match[str] | None = DIAGNOSTIC.search(line)
        if match is None:
            continue
        recognised = True
        if match.group(1) == 'error' and match.group(2) not in settled:
            findings.append(Finding(form, match.group(2), line.strip()))
    if status != 0 and not recognised:
        first: str = errors.strip().splitlines()[0] if errors.strip() else f'exit status {status}'
        findings.append(Finding(form, 'status', first))
    return findings


def project_forms(root: Path) -> list[Path]:
    """Every *.form under root, outside SKIPPED_DIRECTORIES, in a stable order."""
    forms: list[Path] = []
    directory: str
    names: list[str]
    files: list[str]
    for directory, names, files in os.walk(root):
        names[:] = sorted(name for name in names if name not in SKIPPED_DIRECTORIES)
        name: str
        for name in sorted(files):
            if name.endswith('.form'):
                forms.append(Path(directory) / name)
    return forms


def is_mockup(form: Path) -> bool:
    """Whether FormMockup reads `form`: a .fixture of its name beside it, or a mockups directory."""
    return form.with_suffix('.fixture').is_file() or form.parent.name == 'mockups'


def control_form_text(source: str) -> str:
    """The negative control's document: the reference form with bounds in its flex-panel."""
    if CONTROL_FROM not in source:
        raise SystemExit(f'check_downstream_forms.py: {CONTROL_SOURCE} no longer has {CONTROL_FROM!r}; '
                         'the negative control needs another flex-panel child')
    changed: str = source.replace(CONTROL_FROM, CONTROL_TO, 1)
    return changed


def compile_form(compiler: Path, form: Path, scratch: Path) -> tuple[int, str]:
    """Runs the form compiler over one form into scratch; its exit status and standard error."""
    output: Path = scratch / 'downstream_check_form.hpp'
    completed: subprocess.CompletedProcess[str] = subprocess.run(
        [str(compiler), str(form), '--class', 'DownstreamCheck', '--output', str(output)],
        capture_output=True, text=True, check=False)
    return completed.returncode, completed.stderr


def check(compiler: Path, root: Path, scratch: Path) -> int:
    scratch.mkdir(parents=True, exist_ok=True)
    control: Path = scratch / 'negative_control.form'
    control.write_text(control_form_text(CONTROL_SOURCE.read_text(encoding='utf-8')), encoding='utf-8')
    status: int
    errors: str
    status, errors = compile_form(compiler, control, scratch)
    control_codes: list[str] = [finding.code for finding in diagnostic_findings(str(control), status, errors)]
    if CONTROL_CODE not in control_codes:
        print(f'check_downstream_forms.py: the negative control (bounds in a flex-panel) gave {control_codes}, '
              f'not {CONTROL_CODE}: the check no longer sees a refusal', flush=True)
        return 1
    findings: list[Finding] = []
    checked: int = 0
    name: str
    repository: str
    for name, repository in PINNING_PROJECTS:
        project: Path = root / name
        if not project.is_dir():
            print(f'::notice::check_downstream_forms.py: {name} ({repository}) is not fetched; not checked',
                  flush=True)
            continue
        form: Path
        for form in project_forms(project):
            checked += 1
            status, errors = compile_form(compiler, form, scratch)
            findings.extend(diagnostic_findings(str(form.relative_to(root)), status, errors, is_mockup(form)))
    finding: Finding
    for finding in findings:
        print(f'{finding.form}: {finding.line}', flush=True)
    print(f'check_downstream_forms.py: {checked} forms, {len(findings)} findings', flush=True)
    return 1 if findings else 0


def fetch(into: Path) -> int:
    into.mkdir(parents=True, exist_ok=True)
    name: str
    repository: str
    for name, repository in PINNING_PROJECTS:
        target: Path = into / name
        if target.exists():
            continue
        url: str = f'https://github.com/{repository}.git'
        environment: dict[str, str] = dict(os.environ, GIT_TERMINAL_PROMPT='0')
        completed: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', 'clone', '--quiet', '--depth', '1', url, str(target)],
            capture_output=True, text=True, check=False, env=environment)
        if completed.returncode != 0:
            print(f'::notice::check_downstream_forms.py: {repository} could not be fetched; reported, '
                  'not checked', flush=True)
            continue
        head: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', '-C', str(target), 'rev-parse', 'HEAD'], capture_output=True, text=True, check=False)
        print(f'check_downstream_forms.py: {repository} at {head.stdout.strip()}', flush=True)
    return 0


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest='command', required=True)
    fetching: argparse.ArgumentParser = commands.add_parser('fetch')
    fetching.add_argument('--into', type=Path, required=True)
    checking: argparse.ArgumentParser = commands.add_parser('check')
    checking.add_argument('--compiler', type=Path, required=True)
    checking.add_argument('--root', type=Path, required=True)
    checking.add_argument('--scratch', type=Path, required=True)
    arguments: argparse.Namespace = parser.parse_args()
    if arguments.command == 'fetch':
        return fetch(arguments.into)
    return check(arguments.compiler, arguments.root, arguments.scratch)


if __name__ == '__main__':
    sys.exit(main())

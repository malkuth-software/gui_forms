#!/usr/bin/env python3
"""Check that a program's library allocator opt-in is live, without MCP.

    python3 tools/check_allocator_startup.py <program> [<program> ...] [--seconds 5]

Each program is started in its own directory with
GUI_FORMS_DIAGNOSTICS=allocator and no arguments. Application::run then says
on standard error, before its window opens, whether the program's operator
new is STXlib's allocator: "GUI.Forms: allocator: library" or "GUI.Forms:
allocator: program" (gui_forms_use_library_allocator,
gui_forms::detail::program_allocator). The switch only reports; no
environment ends a program. The check passes when the program said
"library" and is still running after the given seconds, and stops it; it
fails when it said "program", said nothing, or exited before then. Prints
one line per program and exits 1 when any program fails.

For programs that do not take --mcp (Plan Paint, Pocket Reference);
tools/check_mcp_launch.py --require-library-allocator checks the ones that
do. A windowed program needs a window server: on Linux CI run this under
xvfb-run.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys

ALLOCATOR_LINE: str = 'GUI.Forms: allocator: '


def allocator_said(errors: str) -> str:
    """What the program's allocator line said ('library', 'program'), or '' without one."""
    for line in errors.splitlines():
        if line.startswith(ALLOCATOR_LINE):
            return line[len(ALLOCATOR_LINE):].split(' ', 1)[0]
    return ''


def check(program: Path, seconds: float) -> str:
    """Runs program for seconds; returns an empty string when it was still
    running, otherwise what went wrong."""
    environment: dict[str, str] = dict(os.environ)
    environment['GUI_FORMS_DIAGNOSTICS'] = (environment.get('GUI_FORMS_DIAGNOSTICS', '') + ',allocator').lstrip(',')
    process: subprocess.Popen[bytes] = subprocess.Popen(
        [str(program)], cwd=str(program.parent), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE, env=environment)
    try:
        status: int = process.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        process.kill()
        errors_after: str = process.communicate()[1].decode('utf-8', 'replace')
        said: str = allocator_said(errors_after)
        if said == 'library':
            return ''
        if said == 'program':
            return 'its operator new is not STXlib\'s allocator (gui_forms_use_library_allocator)'
        return 'it never said which allocator it runs on (GUI_FORMS_DIAGNOSTICS=allocator)'
    errors: str = process.communicate()[1].decode('utf-8', 'replace').strip()
    return f'exited with status {status} within {seconds:g} s ({errors})'


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('programs', nargs='+', type=Path)
    parser.add_argument('--seconds', type=float, default=5.0,
                        help='how long each program must keep running (default 5)')
    arguments: argparse.Namespace = parser.parse_args()
    failures: int = 0
    program: Path
    for program in arguments.programs:
        program = program.resolve()
        failure: str = check(program, arguments.seconds)
        if failure:
            failures += 1
            print(f'FAIL {program.name}: {failure}')
        else:
            print(f'ok {program.name}: the library allocator is live')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())

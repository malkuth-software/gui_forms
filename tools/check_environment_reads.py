#!/usr/bin/env python3
"""Check that GUI.Forms reads the environment only through its one intake.

The launch configuration (include/gui_forms/detail/environment.hpp) is the
one place GUI.Forms reads an environment variable: each variable is declared
there once, with how it is read and what it means, and the documentation's
list is that list (audit ENV, 2026-12-20). A read anywhere else is a
variable nobody declared, read in its own way, and the rule "read once at
start" or "a guest build reads nothing" cannot hold for it. This check holds
the class: no getenv, secure_getenv, _wgetenv, _wgetenv_s, _dupenv_s,
GetEnvironmentVariable(A|W) or stxlib::read_variable in any C, C++ or
Objective-C source under src/ and include/, except the intake itself and the
files tools/environment_reads.txt allows, each with its reason.

    python3 tools/check_environment_reads.py

The allowlist names one repository-relative path per line, then ` -- ` and
the reason. Blank lines and lines starting with # are ignored. An entry with
no reason, or for a file that no longer exists or reads nothing, fails too.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
INTAKE: str = "include/gui_forms/detail/environment.hpp"
ALLOWLIST: str = "tools/environment_reads.txt"
SEPARATOR: str = " -- "
SCANNED: tuple[str, ...] = ("src", "include")
SUFFIXES: frozenset[str] = frozenset({".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".ipp", ".inc", ".m", ".mm"})
# A call of a host's environment reader, or of STXlib's.
READ: re.Pattern[str] = re.compile(
    r"(?<![A-Za-z0-9_])(?:std::|::)?(?:secure_getenv|getenv|_wgetenv_s|_wgetenv|_dupenv_s|_wdupenv_s|"
    r"GetEnvironmentVariable[AW]?|GetEnvironmentStrings[AW]?)\s*\("
    r"|stxlib::read_variable\s*\(")
LINE_COMMENT: re.Pattern[str] = re.compile(r"//.*$")
BLOCK_COMMENT: re.Pattern[str] = re.compile(r"/\*.*?\*/", re.DOTALL)
STRING: re.Pattern[str] = re.compile(r'"(?:\\.|[^"\\\n])*"')


def code_of(text: str) -> str:
    """`text` without comments and string literals, line breaks kept."""
    text = BLOCK_COMMENT.sub(lambda match: "\n" * match.group(0).count("\n"), text)
    text = STRING.sub('""', text)
    return "\n".join(LINE_COMMENT.sub("", line) for line in text.split("\n"))


def reads_in(path: Path) -> list[int]:
    """The line numbers of `path` that read the environment."""
    code = code_of(path.read_text(encoding="utf-8", errors="replace"))
    return [number for number, line in enumerate(code.split("\n"), start=1) if READ.search(line)]


def sources(root: Path) -> list[Path]:
    found: list[Path] = []
    for top in SCANNED:
        base = root / top
        if base.is_dir():
            found.extend(path for path in base.rglob("*") if path.is_file() and path.suffix in SUFFIXES)
    return sorted(found)


def read_allowlist(path: Path) -> tuple[dict[str, str], list[str]]:
    allowed: dict[str, str] = {}
    problems: list[str] = []
    if not path.is_file():
        return allowed, [f"{ALLOWLIST}: the allowlist is missing"]
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        name, separator, reason = line.partition(SEPARATOR)
        name = name.strip()
        if not separator or not reason.strip():
            problems.append(f"{ALLOWLIST}:{number}: {name} has no reason")
            continue
        allowed[name] = reason.strip()
    return allowed, problems


def check(root: Path) -> list[str]:
    allowed, problems = read_allowlist(root / ALLOWLIST)
    reading: set[str] = set()
    for path in sources(root):
        relative = path.relative_to(root).as_posix()
        lines = reads_in(path)
        if not lines:
            continue
        reading.add(relative)
        if relative == INTAKE or relative in allowed:
            continue
        for number in lines:
            problems.append(f"{relative}:{number}: reads the environment outside the launch configuration; "
                            f"declare the variable in {INTAKE} and read it there")
    for name in sorted(allowed):
        if name not in reading:
            problems.append(f"{ALLOWLIST}: {name} is allowed but reads nothing; remove the entry")
    if INTAKE not in reading and (root / INTAKE).is_file():
        problems.append(f"{INTAKE}: the intake reads nothing; the check no longer sees its reads")
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="GUI.Forms reads the environment only through its intake.")
    parser.add_argument("--root", type=Path, default=ROOT, help="the repository (default: this one)")
    arguments = parser.parse_args(argv)
    problems = check(arguments.root.resolve())
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

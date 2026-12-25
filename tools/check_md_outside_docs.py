#!/usr/bin/env python3
"""Check that no .md file lives outside docs/ unless tools/md_outside_docs.txt allows it.

The documentation (docs/, built by Sphinx) is canon. A note kept beside the
code can drift from it, and no tool can tell when it contradicts the docs, so
this check holds the class instead: every .md outside docs/ is on the
allowlist with the reason it stays (a file GitHub or a licence requires, a
tool's own input, a note that only adds detail the docs lack). Anything else
belongs in docs/, where tools/docs_query.py finds it.

    python3 tools/check_md_outside_docs.py

The allowlist names one repository-relative path per line, then ` -- ` and
the reason. Blank lines and lines starting with # are ignored. An entry with
no reason, or for a file that no longer exists, fails the check too.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
ALLOWLIST: str = "tools/md_outside_docs.txt"
SEPARATOR: str = " -- "
# Never walked when the tree is not a git checkout.
SKIPPED_DIRECTORIES: frozenset[str] = frozenset({".git", "build", "_build", "node_modules", ".claude"})


def tracked_markdown(root: Path) -> list[str]:
    """Every .md under `root`, repository-relative: git's index when `root` is a checkout, else a walk."""
    try:
        listed = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--", "*.md"], check=True,
                                capture_output=True)
        if (root / ".git").exists():
            return sorted(name for name in listed.stdout.decode("utf-8").split("\0") if name)
    except (OSError, subprocess.CalledProcessError):
        pass
    found: list[str] = []
    for directory, subdirectories, files in os.walk(root):
        subdirectories[:] = [name for name in subdirectories if name not in SKIPPED_DIRECTORIES]
        for name in files:
            if name.endswith(".md"):
                found.append(Path(directory, name).relative_to(root).as_posix())
    return sorted(found)


def read_allowlist(path: Path) -> tuple[dict[str, str], list[str]]:
    """The allowed paths with their reasons, and the problems in the list itself."""
    allowed: dict[str, str] = {}
    problems: list[str] = []
    if not path.is_file():
        return allowed, [f"{path.name}: the allowlist is missing"]
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        name, separator, reason = line.partition(SEPARATOR)
        name = name.strip()
        if not separator or not reason.strip():
            problems.append(f"{ALLOWLIST}:{number}: {name} has no reason")
            continue
        if name in allowed:
            problems.append(f"{ALLOWLIST}:{number}: {name} is listed twice")
            continue
        allowed[name] = reason.strip()
    return allowed, problems


def check(root: Path) -> list[str]:
    allowed, problems = read_allowlist(root / ALLOWLIST)
    present = [name for name in tracked_markdown(root) if not name.startswith("docs/")]
    for name in present:
        if name not in allowed:
            problems.append(f"{name}: a .md outside docs/; move what it says into docs/, "
                            f"or add it to {ALLOWLIST} with its reason")
    present_set = set(present)
    for name in sorted(allowed):
        if name not in present_set:
            problems.append(f"{ALLOWLIST}: {name} is allowed but does not exist; remove the entry")
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="No .md outside docs/ except the allowlisted ones.")
    parser.add_argument("--root", type=Path, default=ROOT, help="the repository (default: this one)")
    arguments = parser.parse_args(argv)
    problems = check(arguments.root.resolve())
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

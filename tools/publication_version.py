#!/usr/bin/env python3
"""Select one numeric publication version before any native build.

The baseline is `project(GUIForms VERSION major.minor.patch)` in CMakeLists.txt.
A push to main publishes major.minor.(patch + run number), so reruns of one
workflow run keep one version and consecutive patch numbers are not promised.
Any publish (push or dispatch) also lands above every release already published
in the series: the run number belongs to one workflow (native.yml's push runs
and release.yml's dispatches count separately), so a dispatched publish once
came out as 1.0.515 after 1.0.1744. The published tags come from
`git ls-remote --tags origin`; a rerun whose own tag already exists keeps it.
A `v*` tag must name the baseline series (same major.minor) and may not predate
the baseline patch. Manual dispatch is a dry build unless publish=true, and
publishing by dispatch is restricted to main. Pull requests build the baseline.
Every component fits a 16-bit installer field (Windows VIProductVersion).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
from pathlib import Path

ROOT: Path = Path(__file__).resolve().parents[1]
MAIN_REF: str = "refs/heads/main"
TAG_PREFIX: str = "refs/tags/v"
COMPONENT_LIMIT: int = 65535


def validate(value: str) -> tuple[int, int, int]:
    """Return the three numeric components of a canonical major.minor.patch."""
    if not re.fullmatch(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)", value):
        raise ValueError("Release version must be a canonical numeric major.minor.patch: " + repr(value))
    major, minor, patch = (int(part) for part in value.split("."))
    if max(major, minor, patch) > COMPONENT_LIMIT:
        raise ValueError("Release version exceeds the installer component range: " + value)
    return major, minor, patch


def baseline_from_text(source: str) -> str:
    match = re.search(r"^\s*project\(\s*\w+\s+VERSION\s+([0-9][0-9.]*)", source, re.MULTILINE)
    if match is None:
        raise ValueError("CMakeLists.txt has no project(... VERSION ...) baseline")
    version: str = match.group(1)
    validate(version)
    return version


def baseline(root: Path = ROOT) -> str:
    return baseline_from_text((root / "CMakeLists.txt").read_text(encoding="utf-8"))


def published_patches(base: str, tags: list[str]) -> set[int]:
    """The patch numbers of the v<major>.<minor>.* tags in the baseline's series."""
    major, minor, _ = validate(base)
    patches: set[int] = set()
    for tag in tags:
        name: str = tag.rsplit("/", 1)[-1]
        match = re.fullmatch(r"v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", name)
        if match is not None and (int(match.group(1)), int(match.group(2))) == (major, minor):
            patches.add(int(match.group(3)))
    return patches


def remote_tags(root: Path = ROOT) -> list[str]:
    """The repository's v* tag names, from the remote the checkout came from."""
    completed = subprocess.run(["git", "-C", str(root), "ls-remote", "--tags", "--refs", "origin", "refs/tags/v*"],
                               capture_output=True, text=True, check=False)
    if completed.returncode != 0:
        raise RuntimeError("git ls-remote --tags origin failed: " + completed.stderr.strip())
    return [line.split("\t", 1)[1] for line in completed.stdout.splitlines() if "\t" in line]


def select(base: str, event: str, ref: str, run_number: int, requested: bool = False,
           published: set[int] | None = None) -> dict[str, str]:
    major, minor, patch = validate(base)
    publish: bool = event == "push" and (ref == MAIN_REF or ref.startswith(TAG_PREFIX))
    if event == "workflow_dispatch" and requested:
        if ref != MAIN_REF:
            raise ValueError("Manual publication is restricted to main")
        publish = True
    if ref.startswith("refs/tags/"):
        if not ref.startswith(TAG_PREFIX):
            raise ValueError("Expected a v-prefixed release tag, got " + ref)
        version: str = ref[len(TAG_PREFIX):]
        tagged = validate(version)
        if tagged[:2] != (major, minor) or tagged[2] < patch:
            raise ValueError(
                f"Release tag v{version} must match the baseline series {major}.{minor}.x "
                f"and not predate patch {patch}")
    elif publish:
        if run_number <= 0:
            raise ValueError("Publication requires a positive workflow run number")
        candidate: int = patch + run_number
        existing: set[int] = published if published is not None else set()
        if candidate not in existing and existing and candidate <= max(existing):
            candidate = max(existing) + 1
        version = f"{major}.{minor}.{candidate}"
    else:
        version = base
    validate(version)
    return {"version": version, "tag": "v" + version, "publish": str(publish).lower()}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args()
    base: str = baseline(args.root)
    event: str = os.environ.get("GITHUB_EVENT_NAME", "local")
    ref: str = os.environ.get("GITHUB_REF", "")
    requested: bool = os.environ.get("PUBLISH_REQUESTED") == "true"
    publishing: bool = (event == "push" and ref == MAIN_REF) or (event == "workflow_dispatch" and requested)
    data: dict[str, str] = select(
        base, event, ref,
        int(os.environ.get("GITHUB_RUN_NUMBER", "0")),
        requested,
        published_patches(base, remote_tags(args.root)) if publishing else None,
    )
    output: str | None = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as stream:
            for key, value in data.items():
                stream.write(f"{key}={value}\n")
    print(json.dumps(data))


if __name__ == "__main__":
    main()

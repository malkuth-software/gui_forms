#!/usr/bin/env python3
"""Whether an installed GUI.Forms SDK carries every component its consumers request.

    python3 -B sdk_components.py check --sdk <prefix> [--complete] [<consumer> ...]

A consumer names the components it links in find_package(GUIForms ...
COMPONENTS ...), and the package's config fails its configure when one is
not installed ("Requested GUIForms component '...' is not installed"). That
failure arrives in the consumer's own CI, after the SDK was published. This
check reads the same two things without CMake, so the SDK's producer and the
consumer's CI can both refuse the mismatch before anything is configured:

- the installed components: the GUIForms:: targets the SDK's exported
  target files (lib*/cmake/GUIForms/*.cmake) define, which is what the
  config's TARGET test finds;
- the requested components: each find_package(GUIForms ...) call in the
  consumers' CMakeLists.txt and *.cmake files (a file, or a directory walked
  without its build trees, SDKs and hidden folders). A component named after
  COMPONENTS, or after REQUIRED, is required; one after OPTIONAL_COMPONENTS
  is not, since the config accepts its absence.

--complete also requires every component the installed config knows (its
own component list, cmake/GUIFormsConfig.cmake.in), so an SDK published
without one fails whether or not a consumer here asks for it: there is one
tapeout, and it serves every application (tools/toolkit_configure.py
FEATURE_OPTIONS).

The SDK installs this file as share/GUIForms/tools/sdk_components.py, so a
consumer runs the copy of the SDK it checks. It uses the standard library
only.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass
import os
from pathlib import Path
import re
import sys

PACKAGE: str = "GUIForms"
# The keywords of find_package's signature; a component list ends at any.
KEYWORDS: frozenset[str] = frozenset({
    "EXACT", "QUIET", "MODULE", "CONFIG", "NO_MODULE", "REQUIRED", "COMPONENTS", "OPTIONAL_COMPONENTS",
    "GLOBAL", "NO_POLICY_SCOPE", "BYPASS_PROVIDER", "NAMES", "CONFIGS", "HINTS", "PATHS", "REGISTRY_VIEW",
    "PATH_SUFFIXES", "NO_DEFAULT_PATH", "NO_PACKAGE_ROOT_PATH", "NO_CMAKE_PATH", "NO_CMAKE_ENVIRONMENT_PATH",
    "NO_SYSTEM_ENVIRONMENT_PATH", "NO_CMAKE_PACKAGE_REGISTRY", "NO_CMAKE_BUILDS_PATH",
    "NO_CMAKE_SYSTEM_PATH", "NO_CMAKE_INSTALL_PREFIX", "NO_CMAKE_SYSTEM_PACKAGE_REGISTRY",
    "CMAKE_FIND_ROOT_PATH_BOTH", "ONLY_CMAKE_FIND_ROOT_PATH", "NO_CMAKE_FIND_ROOT_PATH"})
# Folders a consumer walk leaves out: build trees, fetched SDKs and
# dependencies, and hidden folders (.sdk, .devkit, .git, .ci).
SKIPPED_FOLDERS: frozenset[str] = frozenset({"build", "_deps", "node_modules", "out"})
TARGET_DEFINITION: re.Pattern[str] = re.compile(r"add_library\(\s*" + PACKAGE + r"::(\w+)\s")
COMPONENT_LIST: re.Pattern[str] = re.compile(
    r"foreach\(\s*_gui_forms_component\s+IN\s+ITEMS\s+([^)]*)\)")
FIND_PACKAGE: re.Pattern[str] = re.compile(r"\bfind_package\s*\(\s*" + PACKAGE + r"\b([^)]*)\)", re.IGNORECASE)


@dataclass(frozen=True)
class Request:
    """One find_package(GUIForms ...) call: where it is and what it names."""
    path: Path
    line: int
    required: tuple[str, ...]
    optional: tuple[str, ...]


def strip_comments(text: str) -> str:
    """text without its CMake line comments, keeping every line break (quoted # is rare in a
    find_package call, and a component name holds none)."""
    kept: list[str] = []
    line: str
    for line in text.split("\n"):
        kept.append(line.split("#", 1)[0])
    return "\n".join(kept)


def requests(path: Path, text: str) -> list[Request]:
    """Each find_package(GUIForms ...) call in text, the CMake source at path."""
    source: str = strip_comments(text)
    found: list[Request] = []
    match: re.Match[str]
    for match in FIND_PACKAGE.finditer(source):
        required: list[str] = []
        optional: list[str] = []
        # The words after the package name: a version, keywords, and the
        # component lists, which REQUIRED, COMPONENTS and OPTIONAL_COMPONENTS
        # open and any other keyword closes.
        into: list[str] | None = None
        word: str
        for word in match.group(1).split():
            if word in ("REQUIRED", "COMPONENTS"):
                into = required
            elif word == "OPTIONAL_COMPONENTS":
                into = optional
            elif word in KEYWORDS:
                into = None
            elif into is not None:
                into.append(word)
        found.append(Request(path, source.count("\n", 0, match.start()) + 1, tuple(required), tuple(optional)))
    return found


def consumer_files(root: Path) -> list[Path]:
    """The CMake sources of a consumer: root itself when it is a file, else its CMakeLists.txt
    and *.cmake files, without build trees, fetched SDKs and hidden folders."""
    if root.is_file():
        return [root]
    files: list[Path] = []
    folder: str
    folders: list[str]
    names: list[str]
    for folder, folders, names in os.walk(root):
        folders[:] = sorted(name for name in folders
                            if not name.startswith(".") and name not in SKIPPED_FOLDERS
                            and not name.startswith(("build-", "cmake-build-")))
        name: str
        for name in sorted(names):
            if name == "CMakeLists.txt" or name.endswith(".cmake"):
                files.append(Path(folder) / name)
    return files


def package_files(prefix: Path) -> list[Path]:
    """The installed package's CMake files: lib*/cmake/GUIForms/*.cmake under prefix."""
    return sorted(path for path in prefix.glob("lib*/cmake/" + PACKAGE + "/*.cmake") if path.is_file())


def installed(prefix: Path) -> set[str]:
    """The components the SDK at prefix installs: the GUIForms:: targets its exported files define."""
    names: set[str] = set()
    path: Path
    for path in package_files(prefix):
        names.update(TARGET_DEFINITION.findall(path.read_text(encoding="utf-8", errors="replace")))
    return names


def known(prefix: Path) -> list[str]:
    """The components the SDK's own config knows (its component list), or none when it has no config."""
    path: Path
    for path in package_files(prefix):
        if path.name != PACKAGE + "Config.cmake":
            continue
        match: re.Match[str] | None = COMPONENT_LIST.search(path.read_text(encoding="utf-8", errors="replace"))
        if match is not None:
            return match.group(1).split()
    return []


def problems(prefix: Path, consumers: list[Path], complete: bool) -> list[str]:
    """Each way the SDK at prefix fails its consumers, one line each; none when it serves them all."""
    if not package_files(prefix):
        return [f"{prefix} holds no {PACKAGE} package (lib*/cmake/{PACKAGE}/*.cmake)"]
    present: set[str] = installed(prefix)
    found: list[str] = []
    if complete:
        listed: list[str] = known(prefix)
        if not listed:
            found.append(f"{prefix}: the {PACKAGE} config names no component list")
        name: str
        for name in listed:
            if name not in present:
                found.append(f"{prefix}: the SDK does not install {PACKAGE}::{name}, a component its config knows")
    root: Path
    for root in consumers:
        if not root.exists():
            found.append(f"{root}: no such consumer")
            continue
        path: Path
        for path in consumer_files(root):
            request: Request
            for request in requests(path, path.read_text(encoding="utf-8", errors="replace")):
                component: str
                for component in request.required:
                    if "${" in component:
                        found.append(f"{path}:{request.line}: the component {component} is a variable; "
                                     "name components literally so the SDK can be checked against them")
                    elif component not in present:
                        found.append(f"{path}:{request.line}: requests {PACKAGE}::{component}, "
                                     "which the SDK does not install")
    return found


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands: argparse._SubParsersAction[argparse.ArgumentParser] = parser.add_subparsers(dest="command",
                                                                                          required=True)
    check: argparse.ArgumentParser = commands.add_parser("check", help="check an installed SDK")
    check.add_argument("--sdk", type=Path, required=True, help="the installed SDK's prefix")
    check.add_argument("--complete", action="store_true",
                       help="also require every component the SDK's config knows")
    check.add_argument("consumers", nargs="*", type=Path, help="consumer CMake files or source trees")
    options: argparse.Namespace = parser.parse_args(arguments)
    found: list[str] = problems(options.sdk, list(options.consumers), options.complete)
    line: str
    for line in found:
        print(line, file=sys.stderr)
    if found:
        return 1
    print(f"{options.sdk}: installs {', '.join(sorted(installed(options.sdk)))}; "
          f"{len(options.consumers)} consumer root(s) served")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

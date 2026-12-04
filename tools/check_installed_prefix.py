#!/usr/bin/env python3
"""Fails when an installed GUI.Forms prefix names the tree it was built from.

Usage:
  python3 -B tools/check_installed_prefix.py PREFIX --build-dir DIR --source-dir DIR

An installed SDK is relocatable: every file a consumer's build reads (the
CMake package and exported target files under lib/cmake and share/cmake, the
module interface units under lib/cxx, the pkg-config files) names the prefix
relatively (${PACKAGE_PREFIX_DIR}, ${_IMPORT_PREFIX}) or by the prefix
itself, never by the build or source tree. A build-tree path that reaches
them works where that tree still exists (the M4) and fails everywhere else:
gui_forms_tests#12 compiled the installed gui_forms.cppm with
-fplugin=<gui_forms build tree>/localizable_plugin/gui_forms_localizable.so,
which the cast pass's directory-wide compile options had put into the module
target's IMPORTED_CXX_MODULES_COMPILE_OPTIONS (cmake/LocalizablePlugin.cmake).

So this check reports, in those files:
- the build directory and the source directory, as given and resolved (the
  prefix itself is masked first, so a prefix inside either tree is fine);
- every -fplugin option, apart from the one the package configuration adds
  on purpose (cmake/GUIFormsConfig.cmake.in: the installed plugin, named
  from ${PACKAGE_PREFIX_DIR}, with a root from the consumer's own tree).
  GUI.Forms' own checks (the cast pass, the literal pass on its programs)
  run in its build only and never reach a consumer;
- every --ld-path with an absolute path: the linker of the machine that
  built the SDK (gui_forms_tests#12: the pinned ld64.lld under gui_forms
  CI's workspace, which gui_forms_tests' runner does not have). The
  installed toolchain file names the linker it finds on the consumer's
  machine (--ld-path=${GUI_FORMS_LLD}, through the pinned_lld.py beside it).

ci_build.py runs it after installing the SDK, and test_cache.py after
installing the test cache's prefix.
"""
from __future__ import annotations
import argparse
from dataclasses import dataclass
import os
from pathlib import Path
import re
import sys

# Files a consumer's build reads from the prefix.
SCANNED_SUFFIXES: frozenset[str] = frozenset({'.cmake', '.pc', '.cppm', '.ixx', '.mpp', '.cxxm', '.ccm', '.c++m'})

# The package configuration's own plugin options: their values are CMake
# variables that the configuration sets from the prefix and the consumer's tree.
CONFIG_FILE: str = 'GUIFormsConfig.cmake'
ALLOWED_CONFIG_PLUGIN: re.Pattern[str] = re.compile(
    r'-fplugin(?:-arg-gui_forms_localizable-root)?=\$\{_gui_forms_(?:plugin|root)\}')

PLUGIN: re.Pattern[str] = re.compile(r'-fplugin[\w-]*(?:=[^\s"\';>)]*)?')

# A linker named by absolute path (POSIX or a Windows drive); a CMake
# variable (--ld-path=${GUI_FORMS_LLD}) is the consumer's own.
LINKER_PATH: re.Pattern[str] = re.compile(r'--ld-path=(?:/|[A-Za-z]:[\\/])[^\s"\';)]*')

MASK: str = '<prefix>'


@dataclass(frozen=True)
class Finding:
    path: Path
    line: int
    what: str
    text: str

    def render(self, prefix: Path) -> str:
        return f'{self.path.relative_to(prefix).as_posix()}:{self.line}: {self.what}: {self.text.strip()[:240]}'


def spellings(directory: Path) -> list[str]:
    """The ways a file may spell `directory`: as given and resolved, with
    forward slashes and, on Windows, backslashes; longest first, so a masked
    longer spelling is not split by a shorter one."""
    forms: set[str] = set()
    candidate: Path
    for candidate in (directory.absolute(), directory.resolve()):
        posix: str = candidate.as_posix().rstrip('/')
        if len(posix) > 1:
            forms.add(posix)
            forms.add(str(candidate).rstrip('\\/'))
    return sorted(forms, key=len, reverse=True)


def path_pattern(forms: list[str]) -> re.Pattern[str] | None:
    """Matches any of `forms` as a whole path or a path's leading part."""
    if not forms:
        return None
    flags: int = re.IGNORECASE if os.name == 'nt' else 0
    return re.compile('(?:' + '|'.join(re.escape(form) for form in forms) + r')(?![\w.+-])', flags)


def scanned_files(prefix: Path) -> list[Path]:
    """The consumer-facing text files under `prefix`."""
    found: list[Path] = []
    path: Path
    for path in sorted(prefix.rglob('*')):
        if path.is_file() and not path.is_symlink() and path.suffix.lower() in SCANNED_SUFFIXES:
            found.append(path)
    return found


def check_prefix(prefix: Path, build_dir: Path, source_dir: Path) -> list[Finding]:
    """Every build-tree path, source-tree path, stray -fplugin and linker path under `prefix`."""
    prefix_pattern: re.Pattern[str] | None = path_pattern(spellings(prefix))
    trees: list[tuple[str, re.Pattern[str] | None]] = [
        ('build directory', path_pattern(spellings(build_dir))),
        ('source directory', path_pattern(spellings(source_dir))),
    ]
    findings: list[Finding] = []
    path: Path
    for path in scanned_files(prefix):
        text: str = path.read_text(encoding='utf-8', errors='replace')
        number: int
        line: str
        for number, line in enumerate(text.splitlines(), start=1):
            masked: str = prefix_pattern.sub(MASK, line) if prefix_pattern else line
            name: str
            pattern: re.Pattern[str] | None
            for name, pattern in trees:
                if pattern and pattern.search(masked):
                    findings.append(Finding(path, number, f'names the {name}', line))
            match: re.Match[str]
            for match in PLUGIN.finditer(masked):
                if path.name == CONFIG_FILE and ALLOWED_CONFIG_PLUGIN.fullmatch(match.group(0)):
                    continue
                findings.append(Finding(path, number, f'loads a Clang plugin ({match.group(0)})', line))
            for match in LINKER_PATH.finditer(masked):
                findings.append(Finding(path, number, f'names a linker by path ({match.group(0)})', line))
    return findings


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('prefix', type=Path, help='the installed prefix')
    parser.add_argument('--build-dir', type=Path, required=True, help='the build tree it was installed from')
    parser.add_argument('--source-dir', type=Path, required=True, help='the gui_forms source tree')
    arguments: argparse.Namespace = parser.parse_args(argv)
    prefix: Path = arguments.prefix.resolve()
    if not prefix.is_dir():
        print(f'check_installed_prefix: {prefix} is not a directory', file=sys.stderr)
        return 2
    findings: list[Finding] = check_prefix(prefix, arguments.build_dir, arguments.source_dir)
    if findings:
        print(f'check_installed_prefix: {len(findings)} build-tree reference(s) in {prefix}:', file=sys.stderr)
        finding: Finding
        for finding in findings:
            print('  ' + finding.render(prefix), file=sys.stderr)
        return 1
    print(f'installed prefix checked: {len(scanned_files(prefix))} files, no build-tree path, plugin or linker path', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""Packs a built tree without what it compiled, for a job that reads only sources.

native-platform.yml's static-gates job runs the source gates (the CERT
clang-tidy gate, the analyser, the STXC passes; tools/ci_build.py
--gates-only) over the tree the build job built: they read its compilation
database, generated headers, fetched sources and ninja's records, never an
object, archive or program. This packs the given paths (relative to the
working directory, unpacked at the same place) into one zstd tar, leaving
out every object, archive, shared library and program: files with those
suffixes, and files that start with an ELF, Mach-O or PE header whatever
their name (a Linux program has no suffix). --exclude-dir leaves out a
directory (a package's own build tree). --keep keeps one built file a gate
loads (the localizable-literal Clang plugin, which the compilation database's
-fplugin names, so clang-tidy cannot parse a unit without it).

Usage:
  python3 -B tools/pack_source_tree.py --out TREE.tar.zst [--exclude-dir DIR]... [--keep FILE]... PATH...
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

BUILT_SUFFIXES: tuple[str, ...] = ('.o', '.obj', '.a', '.lib', '.so', '.dylib', '.dll', '.exe', '.pdb', '.ilk')
# ELF; Mach-O 32/64 either byte order and universal; PE (MZ).
BINARY_MAGIC: tuple[bytes, ...] = (b'\x7fELF', b'\xfe\xed\xfa\xce', b'\xfe\xed\xfa\xcf', b'\xce\xfa\xed\xfe',
                                   b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe', b'MZ')


def built(path: Path) -> bool:
    """Whether path is an object, archive, shared library or program."""
    name: str = path.name
    if name.endswith(BUILT_SUFFIXES) or '.so.' in name:
        return True
    try:
        with path.open('rb') as stream:
            head: bytes = stream.read(4)
    except OSError:
        return False
    return any(head.startswith(magic) for magic in BINARY_MAGIC)


def members(paths: list[Path], excluded: list[Path], kept: list[Path]) -> list[Path]:
    """The files under paths to pack, in walk order, without built files (other than kept ones) or excluded
    directories."""
    skipped: set[Path] = {directory.resolve() for directory in excluded}
    keep: set[Path] = {file.resolve() for file in kept}
    found: list[Path] = []
    path: Path
    for path in paths:
        if path.is_file() or path.is_symlink():
            if not built(path) or path.resolve() in keep:
                found.append(path)
            continue
        directory: str
        names: list[str]
        files: list[str]
        for directory, names, files in os.walk(path):
            names[:] = sorted(name for name in names if (Path(directory) / name).resolve() not in skipped)
            name: str
            for name in sorted(files):
                member: Path = Path(directory) / name
                if member.is_symlink() or not built(member) or member.resolve() in keep:
                    found.append(member)
    return found


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--out', required=True, type=Path, help='the .tar.zst to write')
    parser.add_argument('--exclude-dir', action='append', default=[], type=Path, help='a directory to leave out')
    parser.add_argument('--keep', action='append', default=[], type=Path,
                        help='a built file under the paths to pack anyway (a plugin a gate loads)')
    parser.add_argument('paths', nargs='+', type=Path, help='files and directories, relative to the working directory')
    arguments: argparse.Namespace = parser.parse_args()
    missing: list[str] = [str(path) for path in [*arguments.paths, *arguments.keep] if not path.exists()]
    if missing:
        print('pack_source_tree: no such path: ' + ', '.join(missing), file=sys.stderr)
        return 2
    found: list[Path] = members(arguments.paths, arguments.exclude_dir, arguments.keep)
    with tempfile.NamedTemporaryFile('wb', suffix='.list', delete=False) as listing:
        listing.write(b''.join(os.fsencode(str(member)) + b'\0' for member in found))
    try:
        subprocess.run(['tar', '--zstd', '-cf', str(arguments.out), '--no-recursion', '--null', '-T', listing.name],
                       check=True)
    finally:
        os.unlink(listing.name)
    print(f'pack_source_tree: {len(found)} files in {arguments.out} ({arguments.out.stat().st_size // (1 << 20)} MiB)')
    return 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""Compares two builds of one program, made on two hosts, section by section.

    tools/compare_builds.py <a> <b> [--path <text>]...

Prints "identical" and exits 0 when the bytes are the same. Otherwise it
names each part of the file (ELF64 sections; Mach-O 64 sections and the
load commands' own tables) that differs, how many bytes, and the first
difference with its bytes, and exits 1. --path names a folder of either
build (its work folder): the number of times each file holds it is printed,
since a path in the output is the usual cause.
"""
from __future__ import annotations
import argparse
import hashlib
import struct
import sys
from pathlib import Path

LC_SEGMENT_64: int = 0x19
LC_NAMES: dict[int, str] = {0x1B: 'LC_UUID', 0x32: 'LC_BUILD_VERSION', 0x2A: 'LC_SOURCE_VERSION'}
LC_LINKEDIT: dict[int, str] = {0x1D: 'code signature', 0x26: 'function starts', 0x29: 'data in code',
                               0x80000033: 'exports trie', 0x80000034: 'chained fixups'}


def elf_parts(data: bytes) -> list[tuple[str, int, int]]:
    """(name, offset, size) of every section with bytes in the file."""
    table, = struct.unpack_from('<Q', data, 0x28)
    size, count, names = struct.unpack_from('<HHH', data, 0x3A)
    headers: list[tuple] = [struct.unpack_from('<IIQQQQIIQQ', data, table + size * index) for index in range(count)]
    strings: int = headers[names][4]
    parts: list[tuple[str, int, int]] = [('ELF header', 0, 64), ('section headers', table, size * count)]
    for header in headers:
        end: int = data.index(b'\0', strings + header[0])
        if header[1] not in (0, 8):
            parts.append((data[strings + header[0]:end].decode(), header[4], header[5]))
    return parts


def macho_parts(data: bytes) -> list[tuple[str, int, int]]:
    """The same for a thin Mach-O: its header, load commands, sections and link-edit tables."""
    count, commands = struct.unpack_from('<II', data, 16)
    parts: list[tuple[str, int, int]] = [('Mach-O header', 0, 32)]
    offset: int = 32
    for _ in range(count):
        command, size = struct.unpack_from('<II', data, offset)
        name: str = LC_NAMES.get(command, 'load command %#x' % command)
        parts.append((name, offset, size))
        if command == LC_SEGMENT_64:
            for index in range(struct.unpack_from('<I', data, offset + 64)[0]):
                at: int = offset + 72 + 80 * index
                section, segment, _, length, start = struct.unpack_from('<16s16sQQI', data, at)
                if start:
                    label: str = segment.rstrip(b'\0').decode() + ',' + section.rstrip(b'\0').decode()
                    parts.append((label, start, length))
        elif command == 0x2:
            symbols, number, strings, length = struct.unpack_from('<IIII', data, offset + 8)
            parts += [('symbol table', symbols, number * 16), ('string table', strings, length)]
        elif command in LC_LINKEDIT:
            start, length = struct.unpack_from('<II', data, offset + 8)
            parts.append((LC_LINKEDIT[command], start, length))
        offset += size
    return parts


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=(__doc__ or '').split('\n')[0])
    parser.add_argument('a', type=Path)
    parser.add_argument('b', type=Path)
    parser.add_argument('--path', action='append', default=[])
    args: argparse.Namespace = parser.parse_args()
    files: list[bytes] = [args.a.read_bytes(), args.b.read_bytes()]
    for path, data in zip((args.a, args.b), files):
        print(f'{hashlib.sha256(data).hexdigest()}  {len(data)}  {path}')
        for text in args.path:
            print(f'    holds {text!r} {data.count(text.encode())} times')
    if files[0] == files[1]:
        print('identical')
        return 0
    layouts: list[dict[str, tuple[int, int]]] = []
    for data in files:
        parts: list[tuple[str, int, int]] = elf_parts(data) if data[:4] == b'\x7fELF' else macho_parts(data)
        layouts.append({name: (offset, size) for name, offset, size in parts})
    for name in sorted(layouts[0].keys() | layouts[1].keys()):
        if name not in layouts[0] or name not in layouts[1]:
            print(f'{name}: only in {"b" if name not in layouts[0] else "a"}')
    for name, (offset, size) in layouts[0].items():
        if name not in layouts[1]:
            continue
        other, length = layouts[1][name]
        one, two = files[0][offset:offset + size], files[1][other:other + length]
        if one == two:
            continue
        differing: int = sum(x != y for x, y in zip(one, two)) + abs(size - length)
        first: int = next((index for index, (x, y) in enumerate(zip(one, two)) if x != y), min(size, length))
        print(f'{name}: {differing} bytes differ of {size} and {length}, first at {first:#x}: '
              f'{one[max(first - 16, 0):first + 32]!r} | {two[max(first - 16, 0):first + 32]!r}')
    return 1


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""The internal-allocation gate's source lint: a cheap early warning on the
files a change touches (owner, 2026-12-15: "anything internal is on our
allocator"). The gate itself is tools/check_internal_allocations.py (every
path, from the bitcode) and tools/internal_allocations/trace_report.py
(the paths the Gallery runs); this lint only reads spelling, so it runs
anywhere, the laptop included, on touched files.

In a source under src/, every line is internal; in a public header under
include/, only the declarations of private members (a name ending in _).
Each such line is flagged when it spells an allocation off STXlib's
allocator:

- a standard container, string, stream or std::function by its std name
  (std::vector<, std::string, std::map<, ...) without LibraryAllocator on
  the line: use LibraryVector, LibraryString, LibraryMap, ...
  (gui_forms/allocation/library_memory/library_containers.hpp), a
  stxlib::Vector, Buffer or Utf8String, or stxlib::UniqueCallback;
- std::to_string( (detail::library_to_string), std::make_unique< and a
  non-placement new (a LibraryAllocated class, or make_library_unique),
  std::make_shared< (detail::make_library_shared), and the malloc family.

In a public header, a const member function that returns a const
std::string& or a const std::vector<T>& is flagged too: it lends a member
by reference, so the member must stay a std type and outside. A getter
returns std::string_view or std::span<const T> instead, and its member
is a LibraryString or LibraryVector (owner, D2 option 1, 2026-12-15).

A line that is the public surface's edge (a public function's parameter or
return, a value the program receives), or a new of a LibraryAllocated
class, says so on the line or the line above:

    // membrane: <the public declaration, or LibraryAllocated>

    python3 -B tools/check_membrane_lint.py <files> [--report]

Exit 1 when any line is flagged (0 with --report).
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

CONTAINERS: list[tuple[re.Pattern[str], str]] = [
    (re.compile(r'\bstd::vector\s*<'), 'std::vector: LibraryVector or stxlib::Vector/Buffer'),
    (re.compile(r'\bstd::(?:basic_|w|u8|u16|u32)?string\b(?!_view)'), 'std::string: LibraryString'),
    (re.compile(r'\bstd::(?:unordered_)?(?:multi)?(?:map|set)\s*<'), 'std map or set: LibraryMap/LibrarySet/...'),
    (re.compile(r'\bstd::(?:deque|list|forward_list)\s*<'), 'std sequence: LibraryDeque/LibraryList'),
    (re.compile(r'\bstd::(?:o|i)?stringstream\b'), 'string stream: LibraryOStringStream (library_streams.hpp)'),
    (re.compile(r'\bstd::function\s*<'), 'std::function: stxlib::UniqueCallback or CallbackTarget'),
]
CALLS: list[tuple[re.Pattern[str], str]] = [
    (re.compile(r'\bstd::to_string\s*\('), 'std::to_string: detail::library_to_string'),
    (re.compile(r'\bstd::make_unique\s*<'), 'std::make_unique: a LibraryAllocated class, or make_library_unique'),
    (re.compile(r'\bstd::make_shared\s*<'), 'std::make_shared: detail::make_library_shared'),
    (re.compile(r'(?<![\w.>:])new\s+(?!\()[A-Za-z_:]'), 'new: a LibraryAllocated class, or make_library_unique'),
    (re.compile(r'\b(?:std::)?(?:malloc|calloc|realloc|strdup|aligned_alloc|posix_memalign)\s*\('),
     'malloc family: stxlib::memory::allocate or a Buffer'),
]
GETTER: re.Pattern[str] = re.compile(
    r'\bconst\s+std::(?:string|vector\s*<[^;]*>)\s*&\s*[A-Za-z_]\w*\s*\([^()]*\)\s*const\b(?![^;{]*=\s*delete)')
GETTER_MESSAGE: str = 'a public getter lends a member by reference: std::string_view or std::span<const T>'
MARK: re.Pattern[str] = re.compile(r'//\s*membrane:\s*\S')
PRIVATE_MEMBER: re.Pattern[str] = re.compile(r'\b[A-Za-z_]\w*_\s*(?:\{[^;]*\}|=[^;]*)?;\s*(?://.*)?$')


def code_of(line: str) -> str:
    """A line without its string literals and // comment."""
    code: str = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
    code = re.sub(r"'(?:\\.|[^'\\])*'", "''", code)
    code = code.split('//', 1)[0]
    return code


def findings_in(path: Path) -> list[str]:
    """The flagged lines of one file."""
    text: str = path.read_text(encoding='utf-8', errors='replace')
    posix: str = path.as_posix()
    header_scope: bool = '/include/' in f'/{posix}' and not re.search(r'(?:^|/)(?:src|tests?)/', posix)
    found: list[str] = []
    lines: list[str] = text.splitlines()
    in_block_comment: bool = False
    number: int
    line: str
    for number, line in enumerate(lines, 1):
        stripped: str = line.strip()
        if in_block_comment:
            if '*/' in stripped:
                in_block_comment = False
            continue
        if stripped.startswith('/*') and '*/' not in stripped:
            in_block_comment = True
            continue
        if stripped.startswith(('//', '*', '#include')):
            continue
        code: str = code_of(line)
        if not code.strip():
            continue
        marked: bool = bool(MARK.search(line)) or (number > 1 and bool(MARK.search(lines[number - 2])))
        if header_scope and GETTER.search(code) and not marked:
            found.append(f'{path}:{number}: {GETTER_MESSAGE}')
            continue
        if header_scope and not PRIVATE_MEMBER.search(code):
            continue
        if marked:
            continue
        pattern: re.Pattern[str]
        message: str
        if 'LibraryAllocator<' not in code:
            for pattern, message in CONTAINERS:
                if pattern.search(code):
                    found.append(f'{path}:{number}: {message}')
                    break
        if header_scope:
            continue
        for pattern, message in CALLS:
            if pattern.search(code):
                found.append(f'{path}:{number}: {message}')
                break
    return found


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('files', nargs='+', type=Path)
    parser.add_argument('--report', action='store_true')
    options: argparse.Namespace = parser.parse_args(arguments)
    found: list[str] = []
    path: Path
    for path in options.files:
        if path.suffix in ('.cpp', '.hpp', '.h', '.cc', '.mm', '.inc') and path.is_file():
            found.extend(findings_in(path))
    line: str
    for line in found:
        print(line)
    print(f'membrane lint: {len(found)} lines')
    if found and not options.report:
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

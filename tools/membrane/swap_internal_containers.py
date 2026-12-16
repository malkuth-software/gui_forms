#!/usr/bin/env python3
"""Moves GUI.Forms' internal standard containers onto STXlib's allocator by
spelling: the mechanical part of the internal-allocation plan's groups F1
and F2 (~/Developer/work/membrane-audit/PLAN.md, section 5).

    python3 -B tools/membrane/swap_internal_containers.py (--members-only | --internal)
        [--public-index tools/internal_allocations/membrane_functions.txt] [--dry-run] <files>

--members-only (a public header): only private members' declarations (a
name ending in _) change. --internal (a source): every code line changes
except
- a line of a function definition's head whose function is declared in a
  public header (its key is in the public index, membrane.py's
  membrane_functions.txt): its parameters and return stay std;
- a line marked `// membrane: <why>`, on it or the line above;
- a line that already names LibraryAllocator.

The changes, each a whole token:
  std::vector<             LibraryVector<
  std::string              LibraryString (u16string, u32string, wstring alike)
  std::map< multimap< set< multiset< unordered_map< unordered_set<
                           LibraryMap< LibraryMultimap< LibrarySet< ...
  std::deque< std::list<   LibraryDeque< LibraryList<
  std::ostringstream ...   LibraryOStringStream ... (library_streams.hpp)
  std::to_string(          detail::library_to_string(        (--internal only)
and the header include, once. A file with no `namespace gui_forms` gets
the qualified names (gui_forms::LibraryVector, ...).

It reads and writes only the files it is given, one group's list, so it
is touched-file work. The compiler then finds the edges (a LibraryString
where a public std::string is wanted): those take to_public(...) and
to_library(...) by hand, as the plan's Sonnet step says. --dry-run prints
`file:line: before => after` for each change and writes nothing.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from internal_allocations import rules  # noqa: E402

CONTAINERS: str = '#include "gui_forms/allocation/library_memory/library_containers.hpp"'
STREAMS: str = '#include "gui_forms/allocation/library_memory/library_streams.hpp"'
SWAPS: list[tuple[re.Pattern[str], str, bool]] = [
    (re.compile(r'\bstd::vector\s*<'), 'LibraryVector<', False),
    (re.compile(r'\bstd::string\b(?!_view)'), 'LibraryString', False),
    (re.compile(r'\bstd::u16string\b(?!_view)'), 'LibraryU16String', False),
    (re.compile(r'\bstd::u32string\b(?!_view)'), 'LibraryU32String', False),
    (re.compile(r'\bstd::wstring\b(?!_view)'), 'LibraryWString', False),
    (re.compile(r'\bstd::unordered_map\s*<'), 'LibraryUnorderedMap<', False),
    (re.compile(r'\bstd::unordered_set\s*<'), 'LibraryUnorderedSet<', False),
    (re.compile(r'\bstd::multimap\s*<'), 'LibraryMultimap<', False),
    (re.compile(r'\bstd::multiset\s*<'), 'LibraryMultiset<', False),
    (re.compile(r'\bstd::map\s*<'), 'LibraryMap<', False),
    (re.compile(r'\bstd::set\s*<'), 'LibrarySet<', False),
    (re.compile(r'\bstd::deque\s*<'), 'LibraryDeque<', False),
    (re.compile(r'\bstd::list\s*<'), 'LibraryList<', False),
    (re.compile(r'\bstd::ostringstream\b'), 'LibraryOStringStream', True),
    (re.compile(r'\bstd::istringstream\b'), 'LibraryIStringStream', True),
    (re.compile(r'\bstd::stringstream\b'), 'LibraryStringStream', True),
]
TO_STRING: re.Pattern[str] = re.compile(r'\bstd::to_string\s*\(')
MARK: re.Pattern[str] = re.compile(r'//\s*membrane:\s*\S')
PRIVATE_MEMBER: re.Pattern[str] = re.compile(r'\b[A-Za-z_]\w*_\s*(?:\{[^;]*\}|=[^;]*)?;\s*(?://.*)?$')
DEFINITION_HEAD: re.Pattern[str] = re.compile(r'((?:[A-Za-z_]\w*(?:<[^;{}()]*>)?::)+~?[A-Za-z_]\w*)\s*\(')


def protected_heads(lines: list[str], public: set[str]) -> set[int]:
    """Line indexes of definition heads of public functions: from the line
    naming Class::function( to the line that opens its body."""
    protected: set[int] = set()
    index: int = 0
    while index < len(lines):
        code: str = lines[index].split('//', 1)[0]
        match: re.Match[str] | None = DEFINITION_HEAD.search(code)
        if match is not None and not code.lstrip().startswith(('return', 'if', 'for', 'while')):
            spelled: str = rules.function_key(match.group(1))
            if any(key == spelled or key.endswith('::' + spelled) for key in public):
                end: int = index
                while end < len(lines) and '{' not in lines[end] and ';' not in lines[end]:
                    end += 1
                protected.update(range(index, min(end, len(lines) - 1) + 1))
                index = end + 1
                continue
        index += 1
    return protected


def swap_line(code: str, qualify: bool, internal: bool) -> tuple[str, bool]:
    """A code line with its containers swapped, and whether it needs the streams header."""
    prefix: str = 'gui_forms::' if qualify else ''
    streams: bool = False
    pattern: re.Pattern[str]
    replacement: str
    is_stream: bool
    for pattern, replacement, is_stream in SWAPS:
        if pattern.search(code):
            code = pattern.sub(prefix + replacement, code)
            streams = streams or is_stream
    if internal:
        code = TO_STRING.sub(('gui_forms::' if qualify else '') + 'detail::library_to_string(', code)
    return code, streams


def add_include(lines: list[str], include: str) -> None:
    """The include after the file's last #include, once."""
    if any(line.strip() == include for line in lines):
        return
    last: int = -1
    index: int
    for index, line in enumerate(lines):
        if line.startswith('#include'):
            last = index
    lines.insert(last + 1 if last >= 0 else 0, include)


def swap_file(path: Path, internal: bool, public: set[str], dry_run: bool) -> int:
    """Swaps one file; returns how many lines changed."""
    text: str = path.read_text(encoding='utf-8')
    lines: list[str] = text.split('\n')
    qualify: bool = 'namespace gui_forms' not in text
    protected: set[int] = protected_heads(lines, public) if internal else set()
    changed: int = 0
    needs_streams: bool = False
    in_comment: bool = False
    index: int
    line: str
    for index, line in enumerate(lines):
        stripped: str = line.strip()
        if in_comment:
            in_comment = '*/' not in stripped
            continue
        if stripped.startswith('/*') and '*/' not in stripped:
            in_comment = True
            continue
        if stripped.startswith(('//', '*', '#')) or index in protected:
            continue
        if MARK.search(line) or (index > 0 and MARK.search(lines[index - 1])) or 'LibraryAllocator<' in line:
            continue
        head: str = line
        tail: str = ''
        if '//' in line:
            cut: int = line.index('//')
            head, tail = line[:cut], line[cut:]
        if not internal and not PRIVATE_MEMBER.search(head):
            continue
        swapped: str
        streams: bool
        swapped, streams = swap_line(head, qualify, internal)
        if swapped != head:
            if dry_run:
                print(f'{path}:{index + 1}: {line.strip()} => {(swapped + tail).strip()}')
            lines[index] = swapped + tail
            changed += 1
            needs_streams = needs_streams or streams
    if changed and not dry_run:
        add_include(lines, STREAMS if needs_streams else CONTAINERS)
        path.write_text('\n'.join(lines), encoding='utf-8')
    return changed


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--members-only', action='store_true')
    mode.add_argument('--internal', action='store_true')
    parser.add_argument('--public-index', type=Path,
                        default=Path(__file__).resolve().parents[1] / 'internal_allocations' / 'membrane_functions.txt')
    parser.add_argument('--dry-run', action='store_true')
    parser.add_argument('files', nargs='+', type=Path)
    options: argparse.Namespace = parser.parse_args(arguments)
    public: set[str] = {rules.function_key(text) for text in rules.read_lines(options.public_index)}
    if options.internal and not public:
        print(f'swap_internal_containers: {options.public_index} is empty or missing; generate it with '
              'tools/internal_allocations/membrane.py first', file=sys.stderr)
        return 2
    total: int = 0
    path: Path
    for path in options.files:
        count: int = swap_file(path, options.internal, public, options.dry_run)
        print(f'{path}: {count} lines')
        total += count
    print(f'swap_internal_containers: {total} lines in {len(options.files)} files')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
"""Draws the GUI.Forms stack in one display: a treemap of every code file,
with the include graph traced on hover.

Each tracked code file is a rectangle whose area is its line count;
directories are outlined blocks named in their top band, and each repository
is a top-level block with the heaviest outline. Color gives the file's kind.
Hovering (or tapping) a file draws marching-ants curves to every file it
includes; Shift, or the "Whole closure" switch, follows includes of includes.

This script reads the repositories and writes the data; the widget
(widget.js beside it) lays the treemap out for its container's size and draws
it in the browser. None of the outputs makes a network request. In the --output directory:
- one-display.js: the widget with the data inlined. It mounts into every
  element marked data-one-display; its CSS is scoped under .od-root.
- index.html: a full page, "GUI.Forms in one display", with the same script
  inline, so the one file stands alone.
- embed-demo.html: a host page that loads one-display.js in a column of text.
In the documentation directory named by --docs:
- _static/code_map/one-display.js: the same widget, which the page
  dev/code-map.md mounts.
- dev/code-map-statistics.md: files, lines and include edges per repository
  and per area, and the largest files, for the scanned commits only.
--data FILE writes the widget's data alone, the compact JSON page_data
describes, for a program that draws the display itself (the malkuthsoft.com
page built with GUI.Forms fetches it as one-display.json).
--summary FILE writes the counts the statistics page is made from as JSON;
a summary of an earlier tree is what --baseline reads. --exhibit FILE writes
the release exhibit, the current counts beside those of the --baseline
summary, as Markdown for release notes; it is not a documentation page
(tools/one_display/release_exhibit.md holds the last one).

Areas: a file's area is its directory cut to three components under src/ and
include/ (src/core/engine, include/gui_forms/controls) and to two elsewhere
(stx_skia/skia, runtime/supervisor); a file at the repository root is in the
area named "(root)". A file's include edges are its resolved includes, so an
area's edges are those leaving its files.

Inputs: the repositories named on the command line, each read at a commit
through git ls-tree and git cat-file, so no checkout's working tree, index or
branch is read or changed. A repository argument is NAME=PATH[@REVISION];
the revision defaults to HEAD. With --locked, a repository given without a
revision is read at the commit that a file NAME.lock pins in an earlier
repository's tree (its line commit = "..."), so gui_forms at HEAD gives stx
at the commit stx.lock pins and stx gives STXlib at the commit its
stxlib.lock pins. The first repository is the one the display is
named after; order sets the order of the top-level blocks.

Code files: .c .cc .cpp .cppm .cxx .h .hh .hpp .hxx .inc .ipp .ixx .m .mm.

Kinds:
- C header: a .h that tools/code_statistics.py counts as C (the sources
  nearest to it are mostly .c, or it uses no C++ and sits in a directory with
  a C interface header); every other .h is a C++ header, as are .hh .hpp .hxx.
- C source: .c. C++ source: .cc .cpp .cxx, and the module units .cppm .ixx.
- Objective-C/C++: .m and .mm.
- Fragment: .inc and .ipp, text meant to be included into another file.

Include resolution, for each #include, #include_next or #import line whose
target is written in quotes or angle brackets (comments and raw strings
removed first; macro includes such as #include FT_FREETYPE_H are counted and
skipped):
1. A quoted include is first looked up in the including file's directory.
2. Then the include roots of the including file's repository, in order: the
   directories named by include_directories and target_include_directories
   in its CMake files (build-tree directories left out), every directory
   named include, then src/ and the repository root.
3. Then the include roots of the other repositories, in argument order, so
   <stxlib/...> from gui_forms reaches STXlib.
4. A quoted include still unresolved is matched by path suffix: the one file
   in the including repository that ends with it, or failing any there, the
   one file in all other repositories together.
Anything else stays unresolved: angle-bracket targets are counted as system
or toolchain headers, quoted ones as not found (generated headers mostly).
Both are listed in the hover card and never drawn.

Usage:
  python3 -B tools/one_display/one_display.py
      [--output DIRECTORY] [--docs DOCS_DIRECTORY] [--data FILE]
      [--summary FILE] [--exhibit FILE] [--baseline FILE] [--locked]
      NAME=PATH[@REVISION] [NAME=PATH[@REVISION] ...]
      [--exclude GLOB ...] [--list-unresolved]

At least one of --output, --docs, --data, --summary and --exhibit is given. --baseline defaults
to before_restructure.json beside this script. The documentation pages are
rebuilt, from a gui_forms checkout with stx and STXlib clones beside it, by
  python3 -B tools/one_display/one_display.py --docs docs --locked
      gui_forms=. stx=../stx stxlib=../stxlib

--exclude leaves out files whose NAME/PATH matches the glob (fnmatch; may be
given several times). Prints a short summary to standard output; exit status
0, or 2 when a repository cannot be read.
"""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import fnmatch
import json
from pathlib import Path
import posixpath
import re
import sys

TOOLS_DIRECTORY: Path = Path(__file__).resolve().parents[1]
TEMPLATE_DIRECTORY: Path = Path(__file__).resolve().parent
WIDGET_TEMPLATE: str = 'widget.js'
PAGE_TEMPLATE: str = 'page.html'
DEMO_TEMPLATE: str = 'embed_demo.html'
DATA_MARKER: str = '/*@@DATA@@*/null'
SCRIPT_MARKER: str = '/*@@WIDGET@@*/'
sys.path.insert(0, str(TOOLS_DIRECTORY))
import code_statistics  # noqa: E402  (the header language rule is kept there)

CODE_EXTENSIONS: frozenset[str] = frozenset((
    '.c', '.cc', '.cpp', '.cppm', '.cxx', '.h', '.hh', '.hpp', '.hxx', '.inc', '.ipp', '.ixx',
    '.m', '.mm'))
CMAKE_NAMES: frozenset[str] = frozenset(('CMakeLists.txt',))
CMAKE_SUFFIX: str = '.cmake'

# File kinds, in legend order. The page's CSS classes k0..k5 follow these
# indices.
KIND_C_HEADER: int = 0
KIND_CPP_HEADER: int = 1
KIND_C_SOURCE: int = 2
KIND_CPP_SOURCE: int = 3
KIND_OBJC: int = 4
KIND_FRAGMENT: int = 5
KIND_NAMES: tuple[str, ...] = (
    'C header', 'C++ header', 'C source', 'C++ source', 'Objective-C/C++', 'Fragment (.inc, .ipp)')
KIND_BY_EXTENSION: dict[str, int] = {
    '.hh': KIND_CPP_HEADER, '.hpp': KIND_CPP_HEADER, '.hxx': KIND_CPP_HEADER,
    '.c': KIND_C_SOURCE,
    '.cc': KIND_CPP_SOURCE, '.cpp': KIND_CPP_SOURCE, '.cxx': KIND_CPP_SOURCE,
    '.cppm': KIND_CPP_SOURCE, '.ixx': KIND_CPP_SOURCE,
    '.m': KIND_OBJC, '.mm': KIND_OBJC,
    '.inc': KIND_FRAGMENT, '.ipp': KIND_FRAGMENT,
}

INCLUDE_LINE: re.Pattern[str] = re.compile(
    r'^[ \t]*#[ \t]*(?:include|include_next|import)[ \t]*(?:([<"])([^>"\n]+)[>"]|([A-Za-z_]\w*))',
    re.MULTILINE)
# Raw strings, comments, and ordinary string and character literals, in the
# order a scanner meets them. Raw strings and comments are blanked (their line
# breaks kept) so example code inside them is not read as includes; ordinary
# literals are kept because a quoted include is one.
BLANKED_TEXT: re.Pattern[str] = re.compile(
    r'(?:u8|u|U|L)?R"([^()\\\s]{0,16})\((?:.|\n)*?\)\1"'
    r'|//[^\n]*'
    r'|/\*(?:.|\n)*?\*/'
    r'|"(?:\\.|[^"\\\n])*"'
    r"|'(?:\\.|[^'\\\n])*'")
CMAKE_INCLUDE_CALL: re.Pattern[str] = re.compile(
    r'\b(?:target_)?include_directories\s*\(([^)]*)\)', re.IGNORECASE)
CMAKE_KEYWORDS: frozenset[str] = frozenset((
    'PUBLIC', 'PRIVATE', 'INTERFACE', 'SYSTEM', 'BEFORE', 'AFTER'))
LOCK_COMMIT_LINE: re.Pattern[str] = re.compile(r'^\s*commit\s*=\s*"([0-9a-f]{40})"', re.MULTILINE)

BASELINE_DEFAULT: Path = TEMPLATE_DIRECTORY / 'before_restructure.json'
DOCS_WIDGET: str = '_static/code_map/one-display.js'
DOCS_STATISTICS: str = 'dev/code-map-statistics.md'
SUMMARY_SCHEMA: int = 1
# Directory components that make a file's area, by its first component.
AREA_DEPTH_DEEP: int = 3
AREA_DEPTH: int = 2
AREA_DEEP_PREFIXES: frozenset[str] = frozenset(('src', 'include'))
ROOT_AREA: str = '(root)'
# Rows of the statistics page: areas per repository, largest files.
PAGE_AREA_ROWS: int = 20
PAGE_LARGEST_FILES: int = 20

@dataclass
class RepositoryArgument:
    name: str
    root: Path
    # None when the argument names no revision.
    revision: str | None


@dataclass
class Repository:
    """One repository read at one commit."""
    name: str
    root: Path
    revision: str
    commit: str
    # Every tracked regular file's path, for directory lookups.
    paths: list[str] = field(default_factory=list)
    # Directories (no trailing slash; '' for the root) that hold any tracked
    # file, at any depth.
    directories: set[str] = field(default_factory=set)
    # Include roots in lookup order, directory paths within this repository.
    include_roots: list[str] = field(default_factory=list)


@dataclass
class CodeFile:
    repository: int
    path: str
    lines: int
    kind: int
    # Resolved include targets: indices into the file list, first occurrence
    # order, no duplicates, no self-include.
    includes: list[int] = field(default_factory=list)
    # Unresolved targets, as written: '<name>' or '"name"'.
    outside: list[str] = field(default_factory=list)
    macro_includes: int = 0


@dataclass
class ResolutionCounts:
    by_directory: int = 0
    by_root_same: int = 0
    by_root_other: int = 0
    by_suffix: int = 0
    system: int = 0
    not_found: int = 0
    macro: int = 0
    cross_repository_edges: int = 0


# Reading repositories --------------------------------------------------------

def parse_repository_argument(argument: str) -> RepositoryArgument:
    if '=' not in argument:
        raise ValueError('repository argument must be NAME=PATH[@REVISION]: ' + argument)
    name, rest = argument.split('=', 1)
    revision: str | None = None
    if '@' in rest:
        rest, revision = rest.rsplit('@', 1)
    root: Path = Path(rest).expanduser().resolve()
    return RepositoryArgument(name, root, revision)


def locked_revision(name: str, earlier: list[Repository]) -> str | None:
    """The commit a file NAME.lock pins in the tree of the nearest earlier
    repository that has one, or None when none does."""
    lock_name: str = name + '.lock'
    for repository in reversed(earlier):
        if lock_name not in repository.paths:
            continue
        text: str = code_statistics.run_git(
            repository.root, ['show', repository.commit + ':' + lock_name]).decode('utf-8', 'replace')
        match: re.Match[str] | None = LOCK_COMMIT_LINE.search(text)
        if match is None:
            raise RuntimeError(repository.name + ':' + lock_name + ' has no commit line')
        return match.group(1)
    return None


def read_repository(argument: RepositoryArgument, revision: str) -> tuple[Repository, dict[str, bytes]]:
    """The repository's tracked paths at the revision, and the contents of its
    code and CMake files (path to bytes)."""
    commit_bytes: bytes = code_statistics.run_git(
        argument.root, ['rev-parse', '--verify', revision + '^{commit}'])
    commit: str = commit_bytes.decode('ascii').strip()
    listing: bytes = code_statistics.run_git(
        argument.root, ['ls-tree', '-r', '-z', '--full-tree', commit])
    repository: Repository = Repository(argument.name, argument.root, revision, commit)
    wanted: dict[str, str] = {}
    for entry in listing.split(b'\0'):
        if entry == b'':
            continue
        header, path_bytes = entry.split(b'\t', 1)
        fields: list[bytes] = header.split(b' ')
        if fields[0] not in (b'100644', b'100755') or fields[1] != b'blob':
            continue
        path: str = path_bytes.decode('utf-8', 'surrogateescape')
        repository.paths.append(path)
        name: str = posixpath.basename(path)
        suffix: str = posixpath.splitext(name)[1]
        if suffix in CODE_EXTENSIONS or name in CMAKE_NAMES or suffix == CMAKE_SUFFIX:
            wanted[path] = fields[2].decode('ascii')
    for path in repository.paths:
        for directory in code_statistics.parent_directories(path):
            repository.directories.add(directory)
    identities: list[str] = list(wanted.values())
    blobs: dict[str, bytes] = code_statistics.read_blobs(argument.root, identities)
    contents: dict[str, bytes] = {}
    for path, identity in wanted.items():
        contents[path] = blobs[identity]
    return repository, contents


def cmake_directory_tokens(text: str) -> list[str]:
    """The arguments of every include_directories call in a CMake file,
    comments removed."""
    lines: list[str] = []
    for line in text.split('\n'):
        hash_index: int = line.find('#')
        if hash_index >= 0:
            line = line[:hash_index]
        lines.append(line)
    tokens: list[str] = []
    for match in CMAKE_INCLUDE_CALL.finditer('\n'.join(lines)):
        tokens.extend(match.group(1).split())
    return tokens


def cmake_token_directory(token: str, list_directory: str) -> str | None:
    """The source directory a CMake include token names, relative to the
    repository root, or None for build-tree, installed or unknown paths."""
    token = token.strip('"')
    if token.startswith('$<BUILD_INTERFACE:') and token.endswith('>'):
        token = token[len('$<BUILD_INTERFACE:'):-1]
    if token in CMAKE_KEYWORDS or token == '' or 'BINARY_DIR' in token or 'INSTALL' in token:
        return None
    token = token.replace('${CMAKE_CURRENT_SOURCE_DIR}', '/' + list_directory)
    token = token.replace('${CMAKE_CURRENT_LIST_DIR}', '/' + list_directory)
    token = token.replace('${PROJECT_SOURCE_DIR}', '/')
    token = token.replace('${CMAKE_SOURCE_DIR}', '/')
    if '$' in token:
        return None
    if not token.startswith('/'):
        token = '/' + list_directory + '/' + token
    normal: str = posixpath.normpath(token).lstrip('/')
    if normal == '.':
        normal = ''
    return normal


def find_include_roots(repository: Repository, contents: dict[str, bytes]) -> None:
    """Fills repository.include_roots: CMake-named directories, then every
    directory named include, then src and the root; each once."""
    roots: list[str] = []
    seen: set[str] = set()
    cmake_paths: list[str] = []
    for path in contents:
        name: str = posixpath.basename(path)
        if name in CMAKE_NAMES or name.endswith(CMAKE_SUFFIX):
            cmake_paths.append(path)
    cmake_paths.sort()
    for path in cmake_paths:
        # A .cmake module runs with CMAKE_CURRENT_SOURCE_DIR of the file that
        # includes it, usually the root; a CMakeLists.txt runs in its own.
        list_directory: str = posixpath.dirname(path)
        source_directory: str = list_directory
        if path.endswith(CMAKE_SUFFIX):
            source_directory = ''
        text: str = contents[path].decode('utf-8', 'replace')
        for token in cmake_directory_tokens(text):
            directory: str | None = cmake_token_directory(token, source_directory)
            if directory is None and path.endswith(CMAKE_SUFFIX):
                directory = cmake_token_directory(token, list_directory)
            if directory is None or directory not in repository.directories or directory in seen:
                continue
            seen.add(directory)
            roots.append(directory)
    named_include: list[str] = []
    for directory in repository.directories:
        if posixpath.basename(directory) == 'include':
            named_include.append(directory)
    named_include.sort(key=len)
    obvious: list[str] = named_include + ['src', '']
    for directory in obvious:
        if directory in repository.directories and directory not in seen:
            seen.add(directory)
            roots.append(directory)
    repository.include_roots = roots


# Classifying files -------------------------------------------------------------

def blank_match(match: re.Match[str]) -> str:
    """Replacement for BLANKED_TEXT: keeps ordinary literals, blanks raw
    strings and comments down to their line breaks."""
    text: str = match.group(0)
    if text.startswith('"') or text.startswith("'"):
        return text
    return '\n' * text.count('\n')


def file_kind(path: str, scan: code_statistics.SourceScan, census: code_statistics.SourceCensus) -> int:
    suffix: str = posixpath.splitext(path)[1]
    if suffix != '.h':
        return KIND_BY_EXTENSION[suffix]
    language: str = code_statistics.language_of(path, scan, census)
    if language == code_statistics.LANGUAGE_C:
        return KIND_C_HEADER
    return KIND_CPP_HEADER


def is_excluded(qualified_path: str, patterns: list[str]) -> bool:
    for pattern in patterns:
        if fnmatch.fnmatchcase(qualified_path, pattern):
            return True
    return False


# Resolving includes ------------------------------------------------------------

@dataclass
class FileIndex:
    """Lookups over the code files of every repository."""
    by_location: dict[tuple[int, str], int] = field(default_factory=dict)
    # Per repository: path suffix (one or more trailing components) to the
    # files ending with it; -1 marks a suffix shared by several files.
    by_suffix: list[dict[str, int]] = field(default_factory=list)


def build_index(files: list[CodeFile], repository_count: int) -> FileIndex:
    index: FileIndex = FileIndex()
    for number in range(repository_count):
        index.by_suffix.append({})
    for number, code_file in enumerate(files):
        index.by_location[(code_file.repository, code_file.path)] = number
        parts: list[str] = code_file.path.split('/')
        table: dict[str, int] = index.by_suffix[code_file.repository]
        for start in range(len(parts)):
            suffix: str = '/'.join(parts[start:])
            if suffix in table and table[suffix] != number:
                table[suffix] = -1
            else:
                table[suffix] = number
    return index


def joined(directory: str, target: str) -> str | None:
    """directory/target normalized, or None when it leaves the repository."""
    if directory == '':
        combined: str = target
    else:
        combined = directory + '/' + target
    normal: str = posixpath.normpath(combined)
    if normal.startswith('..') or normal.startswith('/'):
        return None
    return normal


def look_up_in_roots(repository_number: int, repository: Repository, target: str, index: FileIndex) -> int:
    for root in repository.include_roots:
        candidate: str | None = joined(root, target)
        if candidate is None:
            continue
        found: int | None = index.by_location.get((repository_number, candidate))
        if found is not None:
            return found
    return -1


def look_up_by_suffix(own: int, target: str, index: FileIndex) -> int:
    """The one file in the including repository whose path ends with target;
    failing that, the one file in all other repositories together."""
    found: int = index.by_suffix[own].get(target, -1)
    if found >= 0 or target in index.by_suffix[own]:
        return found
    found = -1
    for repository in range(len(index.by_suffix)):
        if repository == own:
            continue
        candidate: int = index.by_suffix[repository].get(target, -2)
        if candidate == -2:
            continue
        if candidate == -1 or found >= 0:
            return -1
        found = candidate
    return found


def resolve_includes(files: list[CodeFile], texts: list[str], repositories: list[Repository],
                     index: FileIndex) -> ResolutionCounts:
    """Fills each file's includes and outside lists."""
    counts: ResolutionCounts = ResolutionCounts()
    for number, code_file in enumerate(files):
        own: int = code_file.repository
        directory: str = posixpath.dirname(code_file.path)
        cleaned: str = BLANKED_TEXT.sub(blank_match, texts[number])
        seen: set[int] = set()
        seen_outside: set[str] = set()
        for match in INCLUDE_LINE.finditer(cleaned):
            if match.group(3) is not None:
                code_file.macro_includes += 1
                counts.macro += 1
                continue
            quote: str = match.group(1)
            target: str = match.group(2).strip()
            found: int = -1
            if quote == '"':
                candidate: str | None = joined(directory, target)
                if candidate is not None:
                    found = index.by_location.get((own, candidate), -1)
                if found >= 0:
                    counts.by_directory += 1
            if found < 0:
                found = look_up_in_roots(own, repositories[own], target, index)
                if found >= 0:
                    counts.by_root_same += 1
            if found < 0:
                for other in range(len(repositories)):
                    if other == own:
                        continue
                    found = look_up_in_roots(other, repositories[other], target, index)
                    if found >= 0:
                        counts.by_root_other += 1
                        break
            if found < 0 and quote == '"':
                found = look_up_by_suffix(own, posixpath.normpath(target), index)
                if found >= 0:
                    counts.by_suffix += 1
            if found < 0:
                written: str = '<' + target + '>' if quote == '<' else '"' + target + '"'
                if quote == '<':
                    counts.system += 1
                else:
                    counts.not_found += 1
                if written not in seen_outside:
                    seen_outside.add(written)
                    code_file.outside.append(written)
                continue
            if found == number or found in seen:
                continue
            seen.add(found)
            code_file.includes.append(found)
            if files[found].repository != own:
                counts.cross_repository_edges += 1
    return counts


# Output ------------------------------------------------------------------------

@dataclass
class DirectoryTable:
    """Every directory holding a code file, parents before children. Entry 0
    of each repository is its root, named after the repository, parent -1."""
    parents: list[int] = field(default_factory=list)
    names: list[str] = field(default_factory=list)
    numbers: dict[tuple[int, str], int] = field(default_factory=dict)


def directory_number(table: DirectoryTable, repository: int, repository_name: str, directory: str) -> int:
    """The table entry for a directory, adding it and its missing ancestors
    (root first, so parents keep lower numbers)."""
    found: int | None = table.numbers.get((repository, directory))
    if found is not None:
        return found
    chain: list[str] = []
    current: str = directory
    while (repository, current) not in table.numbers:
        chain.append(current)
        if current == '':
            break
        current = posixpath.dirname(current)
    for missing in reversed(chain):
        if missing == '':
            parent: int = -1
            name: str = repository_name
        else:
            parent = table.numbers[(repository, posixpath.dirname(missing))]
            name = posixpath.basename(missing)
        table.numbers[(repository, missing)] = len(table.parents)
        table.parents.append(parent)
        table.names.append(name)
    return table.numbers[(repository, directory)]


def page_data(files: list[CodeFile], repositories: list[Repository], statistics: str) -> dict[str, object]:
    """The compact JSON the widget reads. Keys:
    r  repositories: [name, commit (9 digits), root directory number]
    dp, dn  directory parent numbers and names (parents first)
    fd, fn, fl  per file: directory number, file name, line count
    fk  per file kind, one digit each, as a string (KIND_NAMES order)
    ec, e  per file the count of resolved includes, then all targets
           (file numbers) concatenated in file order
    oc, o, on  per file the count of unresolved includes, their numbers in
           the name table on, concatenated in file order
    s  the resolution summary sentence."""
    table: DirectoryTable = DirectoryTable()
    repository_rows: list[list[object]] = []
    for number, repository in enumerate(repositories):
        root: int = directory_number(table, number, repository.name, '')
        repository_rows.append([repository.name, repository.commit[:9], root])
    file_directories: list[int] = []
    file_names: list[str] = []
    file_lines: list[int] = []
    kinds: list[str] = []
    include_counts: list[int] = []
    include_targets: list[int] = []
    outside_counts: list[int] = []
    outside_numbers: list[int] = []
    outside_names: list[str] = []
    outside_index: dict[str, int] = {}
    for code_file in files:
        name: str = repositories[code_file.repository].name
        directory: int = directory_number(table, code_file.repository, name, posixpath.dirname(code_file.path))
        file_directories.append(directory)
        file_names.append(posixpath.basename(code_file.path))
        file_lines.append(code_file.lines)
        kinds.append(str(code_file.kind))
        include_counts.append(len(code_file.includes))
        include_targets.extend(code_file.includes)
        outside_counts.append(len(code_file.outside))
        for written in code_file.outside:
            number: int | None = outside_index.get(written)
            if number is None:
                number = len(outside_names)
                outside_index[written] = number
                outside_names.append(written)
            outside_numbers.append(number)
    return {
        'r': repository_rows,
        'dp': table.parents, 'dn': table.names,
        'fd': file_directories, 'fn': file_names, 'fl': file_lines, 'fk': ''.join(kinds),
        'ec': include_counts, 'e': include_targets,
        'oc': outside_counts, 'o': outside_numbers, 'on': outside_names,
        's': statistics,
    }


def filled_template(template_name: str, replacements: list[tuple[str, str]]) -> str:
    """A template beside this script with each marker replaced once; a
    missing marker is an error, so a renamed marker cannot pass silently."""
    text: str = (TEMPLATE_DIRECTORY / template_name).read_text(encoding='utf-8')
    for marker, value in replacements:
        if marker not in text:
            raise RuntimeError(template_name + ' lacks ' + marker)
        text = text.replace(marker, value, 1)
    return text


def widget_text(data: dict[str, object]) -> str:
    """The widget script with its data inlined."""
    # "</" would end an inline script element early.
    data_text: str = json.dumps(data, separators=(',', ':'), ensure_ascii=False).replace('</', '<\\/')
    return filled_template(WIDGET_TEMPLATE, [(DATA_MARKER, data_text)])


def write_text(destination: Path, text: str) -> Path:
    """Writes text with LF line ends, making the parent directories."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    with destination.open('w', encoding='utf-8', newline='\n') as stream:
        stream.write(text)
    return destination


def write_outputs(directory: Path, widget: str) -> list[Path]:
    """Writes one-display.js (the widget with its data inlined), index.html
    (a full page with the same script inline) and embed-demo.html (a host
    page loading one-display.js beside ordinary text)."""
    page: str = filled_template(PAGE_TEMPLATE, [(SCRIPT_MARKER, widget)])
    demo: str = filled_template(DEMO_TEMPLATE, [])
    directory.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    outputs: list[tuple[str, str]] = [
        ('one-display.js', widget), ('index.html', page), ('embed-demo.html', demo)]
    for name, text in outputs:
        written.append(write_text(directory / name, text))
    return written


# Statistics --------------------------------------------------------------------

def area_of(path: str) -> str:
    """The area a file is counted in (see Areas in the module text)."""
    directories: list[str] = path.split('/')[:-1]
    if not directories:
        return ROOT_AREA
    depth: int = AREA_DEPTH
    if directories[0] in AREA_DEEP_PREFIXES:
        depth = AREA_DEPTH_DEEP
    return '/'.join(directories[:depth])


def new_totals() -> dict[str, int]:
    return {'files': 0, 'lines': 0, 'edges': 0, 'cross_edges': 0}


def add_file(totals: dict[str, int], files: list[CodeFile], code_file: CodeFile) -> None:
    totals['files'] += 1
    totals['lines'] += code_file.lines
    totals['edges'] += len(code_file.includes)
    for target in code_file.includes:
        if files[target].repository != code_file.repository:
            totals['cross_edges'] += 1


def summarize(files: list[CodeFile], repositories: list[Repository],
              counts: ResolutionCounts) -> dict[str, object]:
    """The counts the statistics page shows, as JSON-ready values: per
    repository its commit and totals, per area of each repository its totals,
    the largest files, and the resolution counts."""
    repository_rows: list[dict[str, object]] = []
    for repository in repositories:
        row: dict[str, object] = {'name': repository.name, 'commit': repository.commit, 'areas': {}}
        row.update(new_totals())
        repository_rows.append(row)
    for code_file in files:
        row = repository_rows[code_file.repository]
        areas: dict[str, dict[str, int]] = row['areas']  # type: ignore[assignment]
        area: str = area_of(code_file.path)
        if area not in areas:
            areas[area] = new_totals()
        add_file(areas[area], files, code_file)
        add_file(row, files, code_file)  # type: ignore[arg-type]
    ordered: list[int] = sorted(range(len(files)), key=lambda number: (-files[number].lines, number))
    largest: list[dict[str, object]] = []
    for number in ordered[:PAGE_LARGEST_FILES]:
        code_file: CodeFile = files[number]
        largest.append({
            'repository': repositories[code_file.repository].name, 'path': code_file.path,
            'lines': code_file.lines, 'edges': len(code_file.includes)})
    return {
        'schema': SUMMARY_SCHEMA,
        'repositories': repository_rows,
        'largest': largest,
        'unresolved': {'system': counts.system, 'not_found': counts.not_found, 'macro': counts.macro},
    }


def number_text(value: int) -> str:
    return format(value, ',')


def change_text(after: int, before: int | None) -> str:
    if before is None:
        return 'new'
    difference: int = after - before
    if difference == 0:
        return '0'
    sign: str = '+' if difference > 0 else '-'
    text: str = sign + number_text(abs(difference))
    if before > 0:
        text += ' (%s%.0f%%)' % (sign, abs(difference) * 100.0 / before)
    return text


def table(header: list[str], rows: list[list[str]], right_from: int) -> list[str]:
    """A Markdown table; columns from right_from on are right-aligned."""
    alignment: list[str] = []
    for column in range(len(header)):
        alignment.append('---:' if column >= right_from else '---')
    lines: list[str] = ['| ' + ' | '.join(header) + ' |', '|' + '|'.join(alignment) + '|']
    for row in rows:
        lines.append('| ' + ' | '.join(row) + ' |')
    return lines


def area_names(names: list[str]) -> str:
    if not names:
        return 'none'
    quoted: list[str] = []
    for name in names:
        quoted.append('`' + name + '`')
    return ', '.join(quoted)


def commit_list(summary: dict[str, object]) -> str:
    names: list[str] = []
    for row in summary['repositories']:  # type: ignore[union-attr]
        names.append('%s `%s`' % (row['name'], str(row['commit'])[:9]))
    return ', '.join(names)


COUNT_LABELS: tuple[tuple[str, str], ...] = (
    ('files', 'Files'), ('lines', 'Lines'), ('edges', 'Include edges'), ('cross_edges', 'Across repositories'))
# Rows of the release exhibit's table of areas that grew most.
EXHIBIT_AREA_ROWS: int = 12


def statistics_page(summary: dict[str, object]) -> str:
    """The Markdown of dev/code-map-statistics.md: the current counts only."""
    rows: list[dict[str, object]] = summary['repositories']  # type: ignore[assignment]
    lines: list[str] = [
        '<!-- Generated by tools/one_display/one_display.py --docs; do not edit. -->',
        '',
        '# Code map statistics',
        '',
        'These counts come from the same scan as the [code map](code-map.md): every',
        'C, C++ and Objective-C++ file git tracks in GUI.Forms, stx and STXlib, with',
        'stx at the commit `stx.lock` pins and STXlib at the commit stx\'s',
        '`stxlib.lock` pins. Lines are all lines of a file, blank and comment lines',
        'included; an include edge is an `#include` resolved to another file of the',
        'three repositories. [Code statistics](../user/code-statistics.md) splits the',
        'same code by language, provenance and kind of line.',
        '',
        'Scanned: ' + commit_list(summary) + '.',
        '',
        '## Per repository',
        '',
    ]
    header: list[str] = ['Repository', 'Files', 'Lines', 'Include edges', 'Across repositories']
    body: list[list[str]] = []
    total: dict[str, int] = new_totals()
    for row in rows:
        body.append([str(row['name']), number_text(int(row['files'])), number_text(int(row['lines'])),
                     number_text(int(row['edges'])), number_text(int(row['cross_edges']))])
        for key in total:
            total[key] += int(row[key])
    body.append(['All', number_text(total['files']), number_text(total['lines']),
                 number_text(total['edges']), number_text(total['cross_edges'])])
    lines.extend(table(header, body, 1))
    lines.extend([
        '',
        '## Per area',
        '',
        'An area is a file\'s directory cut to three components under `src/` and',
        '`include/` and to two elsewhere. Each table lists the %d largest areas by' % PAGE_AREA_ROWS,
        'lines.',
    ])
    for row in rows:
        areas: dict[str, dict[str, int]] = row['areas']  # type: ignore[assignment]
        ordered: list[str] = sorted(areas, key=lambda name: (-areas[name]['lines'], name))
        lines.extend(['', '### ' + str(row['name']), ''])
        body = []
        for name in ordered[:PAGE_AREA_ROWS]:
            values: dict[str, int] = areas[name]
            body.append(['`' + name + '`', number_text(values['files']), number_text(values['lines']),
                         number_text(values['edges'])])
        rest: list[str] = ordered[PAGE_AREA_ROWS:]
        if rest:
            rest_totals: dict[str, int] = new_totals()
            for name in rest:
                for key in rest_totals:
                    rest_totals[key] += areas[name][key]
            body.append(['%d other areas' % len(rest), number_text(rest_totals['files']),
                         number_text(rest_totals['lines']), number_text(rest_totals['edges'])])
        lines.extend(table(['Area', 'Files', 'Lines', 'Include edges'], body, 1))
    lines.extend([
        '',
        '## Largest files',
        '',
    ])
    body = []
    for entry in summary['largest']:  # type: ignore[union-attr]
        body.append([str(entry['repository']), '`' + str(entry['path']) + '`',
                     number_text(int(entry['lines'])), number_text(int(entry['edges']))])
    lines.extend(table(['Repository', 'File', 'Lines', 'Include edges'], body, 2))
    unresolved: dict[str, int] = summary['unresolved']  # type: ignore[assignment]
    lines.extend([
        '',
        '## Includes not drawn',
        '',
        '%s include lines name system or toolchain headers, %s name files not in the' % (
            number_text(unresolved['system']), number_text(unresolved['not_found'])),
        'three trees (generated headers mostly, and the LLVM headers of the clang',
        'tools), and %s include a macro; none of them is an edge.' % number_text(unresolved['macro']),
        '',
        'The [code map](code-map.md) says how this page is made and how to rebuild it.',
    ])
    return '\n'.join(lines) + '\n'


def release_exhibit(summary: dict[str, object], baseline: dict[str, object]) -> str:
    """The Markdown of the release exhibit: the current counts beside those
    of the --baseline summary, for release notes. It is not a documentation
    page, and it assumes no knowledge of the project's history."""
    rows: list[dict[str, object]] = summary['repositories']  # type: ignore[assignment]
    before_rows: dict[str, dict[str, object]] = {}
    for row in baseline['repositories']:  # type: ignore[union-attr]
        before_rows[str(row['name'])] = row
    lines: list[str] = [
        '<!-- Generated by tools/one_display/one_display.py --exhibit; not a documentation page. -->',
        '',
        '# GUI.Forms in numbers',
        '',
        'GUI.Forms, with the stx and STXlib libraries it builds with, counted at two',
        'commits: earlier (' + commit_list(baseline) + ') and now',
        '(' + commit_list(summary) + '). The counts cover every C, C++ and',
        'Objective-C++ file git tracks; lines include blank and comment lines, and an',
        'include edge is an `#include` that resolves to another file of the three',
        'repositories.',
        '',
        '## Per repository',
        '',
    ]
    body: list[list[str]] = []
    total: dict[str, int] = new_totals()
    before_total: dict[str, int] = new_totals()
    for row in rows:
        before: dict[str, object] | None = before_rows.get(str(row['name']))
        for key, label in COUNT_LABELS:
            before_value: int | None = None if before is None else int(before[key])  # type: ignore[arg-type]
            total[key] += int(row[key])
            if before_value is not None:
                before_total[key] += before_value
            body.append([str(row['name']), label, '-' if before_value is None else number_text(before_value),
                         number_text(int(row[key])), change_text(int(row[key]), before_value)])
    for key, label in COUNT_LABELS:
        body.append(['All', label, number_text(before_total[key]), number_text(total[key]),
                     change_text(total[key], before_total[key])])
    lines.extend(table(['Repository', 'Count', 'Earlier', 'Now', 'Change'], body, 2))
    lines.extend([
        '',
        '## Areas that grew most',
        '',
        'An area is a file\'s directory cut to three components under `src/` and',
        '`include/` and to two elsewhere; "new" marks an area that the earlier commit',
        'did not have.',
        '',
    ])
    growth: list[tuple[int, str, str, int, int | None]] = []
    for row in rows:
        before_row: dict[str, object] | None = before_rows.get(str(row['name']))
        before_areas: dict[str, dict[str, int]] = {} if before_row is None else before_row['areas']  # type: ignore[assignment]
        areas: dict[str, dict[str, int]] = row['areas']  # type: ignore[assignment]
        for name, values in areas.items():
            previous: dict[str, int] | None = before_areas.get(name)
            earlier: int | None = None if previous is None else previous['lines']
            growth.append((values['lines'] - (earlier or 0), str(row['name']), name, values['lines'], earlier))
    growth.sort(key=lambda entry: (-entry[0], entry[1], entry[2]))
    body = []
    for gain, repository, name, now, earlier in growth[:EXHIBIT_AREA_ROWS]:
        body.append([repository, '`' + name + '`', '-' if earlier is None else number_text(earlier),
                     number_text(now), change_text(now, earlier)])
    lines.extend(table(['Repository', 'Area', 'Lines earlier', 'Lines now', 'Change'], body, 2))
    lines.extend([
        '',
        'Rebuilt by',
        '',
        '```sh',
        'python3 -B tools/one_display/one_display.py --exhibit tools/one_display/release_exhibit.md \\',
        '    --locked gui_forms=. stx=../stx stxlib=../stxlib',
        '```',
        '',
        'with `--baseline FILE` naming the earlier commit\'s summary (written by',
        '`--summary`); the default is `before_restructure.json` beside the script.',
    ])
    return '\n'.join(lines) + '\n'


def write_docs(directory: Path, widget: str, page: str) -> list[Path]:
    """Writes the code map's widget and the statistics page into the
    documentation directory."""
    return [write_text(directory / DOCS_WIDGET, widget), write_text(directory / DOCS_STATISTICS, page)]


# Main sequence -----------------------------------------------------------------

def collect_files(repositories: list[Repository], all_contents: list[dict[str, bytes]],
                  excluded: list[str]) -> tuple[list[CodeFile], list[str]]:
    """The code files of every repository, in repository then path order, and
    their decoded texts in the same order."""
    files: list[CodeFile] = []
    texts: list[str] = []
    for number, repository in enumerate(repositories):
        contents: dict[str, bytes] = all_contents[number]
        code_paths: list[str] = []
        for path in contents:
            if posixpath.splitext(path)[1] not in CODE_EXTENSIONS:
                continue
            if is_excluded(repository.name + '/' + path, excluded):
                continue
            code_paths.append(path)
        code_paths.sort()
        census: code_statistics.SourceCensus = code_statistics.take_census(code_paths)
        scans: dict[str, code_statistics.SourceScan] = {}
        decoded: dict[str, str] = {}
        for path in code_paths:
            text: str = contents[path].decode('utf-8', 'replace')
            decoded[path] = text
            scan: code_statistics.SourceScan = code_statistics.scan_source(text)
            scans[path] = scan
            if posixpath.splitext(path)[1] == '.h' and scan.tests_cplusplus and not scan.uses_cxx:
                census.c_interfaces.add(posixpath.dirname(path))
        for path in code_paths:
            scan = scans[path]
            kind: int = file_kind(path, scan, census)
            # A file of no lines still gets one, so it has an area to hover.
            lines: int = max(1, scan.lines)
            files.append(CodeFile(number, path, lines, kind))
            texts.append(decoded[path])
    return files, texts


def statistics_text(files: list[CodeFile], counts: ResolutionCounts) -> str:
    edges: int = 0
    for code_file in files:
        edges += len(code_file.includes)
    resolved: int = counts.by_directory + counts.by_root_same + counts.by_root_other + counts.by_suffix
    return ('%s include lines resolved to files in the stack (%s distinct edges, %s across repositories); '
            '%s name system or toolchain headers and %s were not found (generated headers mostly); '
            '%s macro includes are not followed.') % (
        format(resolved, ','), format(edges, ','), format(counts.cross_repository_edges, ','),
        format(counts.system, ','), format(counts.not_found, ','), format(counts.macro, ','))


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(
        description='Draw the GUI.Forms stack as one treemap page with include traces.')
    parser.add_argument('repositories', nargs='+', metavar='NAME=PATH[@REVISION]')
    parser.add_argument('--output', type=Path, metavar='DIRECTORY')
    parser.add_argument('--docs', type=Path, metavar='DOCS_DIRECTORY')
    parser.add_argument('--data', type=Path, metavar='FILE')
    parser.add_argument('--summary', type=Path, metavar='FILE')
    parser.add_argument('--baseline', type=Path, default=BASELINE_DEFAULT, metavar='FILE')
    parser.add_argument('--exhibit', type=Path, metavar='FILE')
    parser.add_argument('--locked', action='store_true')
    parser.add_argument('--exclude', action='append', default=[], metavar='GLOB')
    parser.add_argument('--list-unresolved', action='store_true')
    options: argparse.Namespace = parser.parse_args(arguments)
    if (options.output is None and options.docs is None and options.data is None and options.summary is None
            and options.exhibit is None):
        parser.error('give --output, --docs, --data, --summary or --exhibit')

    repository_arguments: list[RepositoryArgument] = []
    names: set[str] = set()
    for argument in options.repositories:
        parsed: RepositoryArgument = parse_repository_argument(argument)
        if parsed.name in names:
            parser.error('repository named twice: ' + parsed.name)
        names.add(parsed.name)
        repository_arguments.append(parsed)

    repositories: list[Repository] = []
    all_contents: list[dict[str, bytes]] = []
    for parsed in repository_arguments:
        try:
            revision: str | None = parsed.revision
            if revision is None and options.locked:
                revision = locked_revision(parsed.name, repositories)
            if revision is None:
                revision = 'HEAD'
            repository, contents = read_repository(parsed, revision)
        except RuntimeError as failure:
            print('cannot read ' + parsed.name + ': ' + str(failure), file=sys.stderr)
            return 2
        find_include_roots(repository, contents)
        repositories.append(repository)
        all_contents.append(contents)

    files, texts = collect_files(repositories, all_contents, options.exclude)
    index: FileIndex = build_index(files, len(repositories))
    counts: ResolutionCounts = resolve_includes(files, texts, repositories, index)
    statistics: str = statistics_text(files, counts)
    data: dict[str, object] = page_data(files, repositories, statistics)
    widget: str = widget_text(data)
    summary: dict[str, object] = summarize(files, repositories, counts)
    output_paths: list[Path] = []
    if options.output is not None:
        output_paths.extend(write_outputs(options.output, widget))
    if options.data is not None:
        output_paths.append(write_text(
            options.data, json.dumps(data, separators=(',', ':'), ensure_ascii=False) + '\n'))
    if options.docs is not None:
        output_paths.extend(write_docs(options.docs, widget, statistics_page(summary)))
    if options.exhibit is not None:
        if not options.baseline.is_file():
            print('no baseline summary at %s' % options.baseline, file=sys.stderr)
            return 2
        baseline: dict[str, object] = json.loads(options.baseline.read_text(encoding='utf-8'))
        if baseline.get('schema') != SUMMARY_SCHEMA:
            print('baseline %s has another schema' % options.baseline, file=sys.stderr)
            return 2
        output_paths.append(write_text(options.exhibit, release_exhibit(summary, baseline)))
    if options.summary is not None:
        output_paths.append(write_text(
            options.summary, json.dumps(summary, indent=1, sort_keys=True, ensure_ascii=False) + '\n'))

    for number, repository in enumerate(repositories):
        file_count: int = 0
        for code_file in files:
            if code_file.repository == number:
                file_count += 1
        print('%-10s %s (%s)  %d code files, %d include roots' % (
            repository.name, repository.commit[:9], repository.revision, file_count,
            len(repository.include_roots)))
    print('resolved: %d by directory, %d by own roots, %d by other repositories\' roots, %d by suffix' % (
        counts.by_directory, counts.by_root_same, counts.by_root_other, counts.by_suffix))
    print(statistics)
    not_found: dict[str, int] = {}
    system: dict[str, int] = {}
    for code_file in files:
        for written in code_file.outside:
            table: dict[str, int] = not_found if written.startswith('"') else system
            table[written] = table.get(written, 0) + 1
    print('distinct unresolved: %d system or toolchain, %d not found' % (len(system), len(not_found)))
    if options.list_unresolved:
        for written, count in sorted(not_found.items()):
            print('  not found %5d  %s' % (count, written))
        for written, count in sorted(system.items()):
            print('  system    %5d  %s' % (count, written))
    for destination in output_paths:
        print('wrote %s (%s bytes)' % (destination, format(destination.stat().st_size, ',')))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

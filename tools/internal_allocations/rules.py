"""The internal-allocation rule, shared by the static leg
(tools/check_internal_allocations.py) and the runtime leg (trace_report.py).

Owner, 2026-12-15: "anything internal is on our allocator- how else do we
ensure it is safe?" Inside means STXlib, every stx_* library and GUI.Forms.
A first-party function F breaks the rule when it reaches a sink (the global
operator new, or the C library's allocation calls) along a path of nodes
that are not first-party (standard-library instantiations, libc++'s
extern templates), unless one of these holds:

- membrane: F is declared in a public header (membrane_functions.txt) or is
  an `edge` entry of allow.toml, and what it reaches through is the
  operator new family directly or a standard type of the public surface
  (membrane_types.txt). Those values cross to the program, which made them
  with its allocator and frees them with its delete.
- runtime: the path runs through our own libc, libc++ runtime or STXlib
  backend (scope.toml `runtime_names`, `runtime_sources`).
- os_contract: F is named in allow.toml with the sink an operating-system
  contract requires (a COM out-parameter's CoTaskMemAlloc, a GLib string).

A path that reaches LibraryAllocator, detail::library_allocate,
stxlib::memory or a LibraryAllocated class's operator new ends at a
first-party node and so never reaches a sink.

Configuration (beside this file), each TOML with inline tables on one line:
- sinks.toml: the direct sinks (mangled names) and the extern-template
  sinks (demangled patterns of libc++ members compiled into libc++, which
  allocate where our bitcode cannot see).
- scope.toml: which names and sources are first-party, and which are our
  runtime.
- allow.toml: `edge` and `os_contract` entries, shrink-only, each with its
  reason. No other waiver exists.
"""
from __future__ import annotations

import re
import tomllib
from dataclasses import dataclass, field
from pathlib import Path

HERE: Path = Path(__file__).resolve().parent


@dataclass
class Config:
    """The gate's configuration, read from sinks.toml, scope.toml and allow.toml."""
    direct_sinks: list[re.Pattern[str]] = field(default_factory=list)
    new_family: list[re.Pattern[str]] = field(default_factory=list)
    extern_sinks: list[re.Pattern[str]] = field(default_factory=list)
    first_party_names: list[re.Pattern[str]] = field(default_factory=list)
    foreign_names: list[re.Pattern[str]] = field(default_factory=list)
    runtime_names: list[re.Pattern[str]] = field(default_factory=list)
    runtime_sources: list[re.Pattern[str]] = field(default_factory=list)
    edges: list[re.Pattern[str]] = field(default_factory=list)
    os_contracts: list[tuple[re.Pattern[str], re.Pattern[str]]] = field(default_factory=list)
    membrane_types: set[str] = field(default_factory=set)
    membrane_functions: set[str] = field(default_factory=set)


def compile_all(patterns: list[str]) -> list[re.Pattern[str]]:
    """Each pattern compiled."""
    compiled: list[re.Pattern[str]] = [re.compile(pattern) for pattern in patterns]
    return compiled


def read_lines(path: Path) -> set[str]:
    """The non-empty, non-comment lines of a text file; empty when it is missing."""
    found: set[str] = set()
    if not path.is_file():
        return found
    line: str
    for line in path.read_text(encoding='utf-8').splitlines():
        stripped: str = line.strip()
        if stripped and not stripped.startswith('#'):
            found.add(stripped)
    return found


def load_config(directory: Path = HERE, membrane_types: Path | None = None,
                membrane_functions: Path | None = None) -> Config:
    """Reads the configuration files of `directory` and the generated membrane lists."""
    sinks: dict = tomllib.loads((directory / 'sinks.toml').read_text(encoding='utf-8'))
    scope: dict = tomllib.loads((directory / 'scope.toml').read_text(encoding='utf-8'))
    allow: dict = tomllib.loads((directory / 'allow.toml').read_text(encoding='utf-8'))
    config: Config = Config()
    config.direct_sinks = compile_all(sinks['direct'])
    config.new_family = compile_all(sinks['new_family'])
    config.extern_sinks = compile_all(sinks['extern'])
    config.first_party_names = compile_all(scope['first_party_names'])
    config.foreign_names = compile_all(scope['foreign_names'])
    config.runtime_names = compile_all(scope['runtime_names'])
    config.runtime_sources = compile_all(scope['runtime_sources'])
    entry: dict
    for entry in allow.get('edge', []):
        config.edges.append(re.compile(entry['function']))
    for entry in allow.get('os_contract', []):
        config.os_contracts.append((re.compile(entry['function']), re.compile(entry['sink'])))
    types_path: Path = membrane_types if membrane_types is not None else directory / 'membrane_types.txt'
    functions_path: Path = membrane_functions if membrane_functions is not None else directory / 'membrane_functions.txt'
    config.membrane_types = {loose_type(text) for text in read_lines(types_path)}
    config.membrane_functions = {function_key(text) for text in read_lines(functions_path)}
    return config


def any_match(patterns: list[re.Pattern[str]], text: str) -> bool:
    """Whether any pattern matches `text` (re.search)."""
    pattern: re.Pattern[str]
    for pattern in patterns:
        if pattern.search(text):
            return True
    return False


# Spelling of a type or demangled name.

INLINE_NAMESPACE: re.Pattern[str] = re.compile(r'\bstd::(?:__1|__2|__cxx11|__fs)::')


def normalize_spelling(text: str) -> str:
    """One spelling for one name: no inline namespace, no space before & or *,
    no space inside angle brackets, ", " between arguments, "const X" for
    "X const"."""
    spelled: str = INLINE_NAMESPACE.sub('std::', text)
    spelled = INLINE_NAMESPACE.sub('std::', spelled)
    spelled = re.sub(r'\s+([&*>,])', r'\1', spelled)
    spelled = re.sub(r'([<,])\s+', r'\1', spelled)
    spelled = spelled.replace(',', ', ')
    spelled = re.sub(r'\b([A-Za-z_][\w:]*(?:<[^<>]*>)?) const\b', r'const \1', spelled)
    spelled = re.sub(r'\s+', ' ', spelled).strip()
    return spelled


def split_arguments(text: str) -> list[str]:
    """The top-level comma-separated parts of a template argument list."""
    parts: list[str] = []
    depth: int = 0
    start: int = 0
    index: int
    character: str
    for index, character in enumerate(text):
        if character in '<([':
            depth += 1
        elif character in '>)]':
            depth -= 1
        elif character == ',' and depth == 0:
            parts.append(text[start:index].strip())
            start = index + 1
    tail: str = text[start:].strip()
    if tail:
        parts.append(tail)
    return parts


def split_template(text: str) -> tuple[str, list[str]] | None:
    """(name, arguments) when `text` is one template-id name<...>, else None."""
    opening: int = text.find('<')
    if opening <= 0 or not text.endswith('>'):
        return None
    depth: int = 0
    index: int
    character: str
    for index, character in enumerate(text):
        if character == '<':
            depth += 1
        elif character == '>':
            depth -= 1
            if depth == 0 and index != len(text) - 1:
                return None
    name: str = text[:opening].strip()
    arguments: list[str] = split_arguments(text[opening + 1:-1])
    return name, arguments


STRING_NAMES: dict[str, str] = {
    'char': 'std::string', 'wchar_t': 'std::wstring', 'char8_t': 'std::u8string',
    'char16_t': 'std::u16string', 'char32_t': 'std::u32string'}
SEQUENCES: frozenset[str] = frozenset({'std::vector', 'std::deque', 'std::list', 'std::forward_list'})
ORDERED: frozenset[str] = frozenset({'std::map', 'std::multimap', 'std::set', 'std::multiset'})
UNORDERED: frozenset[str] = frozenset({'std::unordered_map', 'std::unordered_multimap', 'std::unordered_set',
                                       'std::unordered_multiset'})


def canonical_type(text: str) -> str:
    """A standard type in one spelling: default template arguments dropped
    (allocators, comparators, hashes, traits, default_delete) and
    basic_string<char> as std::string, recursively."""
    spelled: str = normalize_spelling(text)
    parts: tuple[str, list[str]] | None = split_template(spelled)
    if parts is None:
        return spelled
    name: str
    arguments: list[str]
    name, arguments = parts
    arguments = [canonical_type(argument) for argument in arguments]
    if not arguments:
        return spelled
    first: str = arguments[0]
    if name == 'std::basic_string' and first in STRING_NAMES:
        if arguments[1:2] in ([], [f'std::char_traits<{first}>']) and \
                arguments[2:3] in ([], [f'std::allocator<{first}>']):
            return STRING_NAMES[first]
    if name in SEQUENCES and len(arguments) == 2 and arguments[1] == f'std::allocator<{first}>':
        arguments = arguments[:1]
    if name in ORDERED:
        is_map: bool = name.endswith('map')
        value: str = f'std::pair<const {first}, {arguments[1]}>' if is_map and len(arguments) > 1 else first
        allocator_at: int = 3 if is_map else 2
        comparer_at: int = 2 if is_map else 1
        if len(arguments) > allocator_at and arguments[allocator_at] == f'std::allocator<{value}>':
            arguments = arguments[:allocator_at]
        if len(arguments) == comparer_at + 1 and arguments[comparer_at] == f'std::less<{first}>':
            arguments = arguments[:comparer_at]
    if name in UNORDERED:
        is_map = name.endswith('map')
        value = f'std::pair<const {first}, {arguments[1]}>' if is_map and len(arguments) > 1 else first
        base: int = 2 if is_map else 1
        defaults: list[str] = [f'std::hash<{first}>', f'std::equal_to<{first}>', f'std::allocator<{value}>']
        while len(arguments) > base and arguments[-1] == defaults[len(arguments) - base - 1]:
            arguments = arguments[:-1]
    if name == 'std::unique_ptr' and len(arguments) == 2 and arguments[1] == f'std::default_delete<{first}>':
        arguments = arguments[:1]
    canonical: str = f"{name}<{', '.join(arguments)}>"
    return canonical


def loose_type(text: str) -> str:
    """canonical_type with every namespace and class qualifier dropped, so a
    type written inside its namespace (std::vector<MenuItem>) and its
    demangled spelling (std::vector<gui_forms::MenuItem>) compare equal."""
    canonical: str = canonical_type(text)
    loose: str = re.sub(r'\b(?:[A-Za-z_]\w*::)+', '', canonical)
    return loose


STD_NAME: re.Pattern[str] = re.compile(r'\bstd::(?:[A-Za-z_]\w*::)*[A-Za-z_]\w*')


def standard_types_in(text: str) -> set[str]:
    """Every standard type spelled in a type string, nested ones included, canonical."""
    spelled: str = normalize_spelling(text)
    found: set[str] = set()
    match: re.Match[str]
    for match in STD_NAME.finditer(spelled):
        end: int = match.end()
        if end < len(spelled) and spelled[end] == '<':
            depth: int = 0
            index: int = end
            while index < len(spelled):
                if spelled[index] == '<':
                    depth += 1
                elif spelled[index] == '>':
                    depth -= 1
                    if depth == 0:
                        break
                index += 1
            found.add(canonical_type(spelled[match.start():index + 1]))
        else:
            found.add(canonical_type(match.group(0)))
    return found


# Demangled function names.

OPERATOR_SYMBOLS: str = '<>=!+-*/%^&|~[],'


def qualified_name(demangled: str) -> str:
    """The qualified name of a demangled function, without its return type,
    parameters and qualifiers: `void std::vector<int>::push_back(int&&)`
    gives `std::vector<int>::push_back`. A name that is not a function (a
    global, a vtable) is returned without its parameters, if any."""
    text: str = normalize_spelling(demangled)
    text = re.sub(r'^(?:vtable|typeinfo|typeinfo name|VTT|construction vtable) for ', '', text)
    depth: int = 0
    index: int = 0
    paren: int = -1
    while index < len(text):
        if text.startswith('operator', index) and (index == 0 or not (text[index - 1].isalnum()
                                                                      or text[index - 1] == '_')):
            index += len('operator')
            if text.startswith('()', index):
                index += 2
                continue
            while index < len(text) and text[index] in OPERATOR_SYMBOLS + ' ':
                if text[index] == '(':
                    break
                index += 1
            continue
        character: str = text[index]
        if character == '<':
            depth += 1
        elif character == '>':
            depth -= 1
        elif character == '(' and depth == 0:
            paren = index
            break
        index += 1
    head: str = text if paren < 0 else text[:paren]
    depth = 0
    cut: int = 0
    position: int
    for position, character in enumerate(head):
        if character == '<':
            depth += 1
        elif character == '>':
            depth -= 1
        elif character == ' ' and depth == 0 and not head[position + 1:].startswith(('const', '&', '*')):
            if not head[:position].endswith('operator'):
                cut = position + 1
    name: str = head[cut:].strip()
    return name


def split_scope(name: str) -> list[str]:
    """The top-level components of a qualified name (split at :: outside <>)."""
    parts: list[str] = []
    depth: int = 0
    start: int = 0
    index: int = 0
    while index < len(name):
        character: str = name[index]
        if character == '<':
            depth += 1
        elif character == '>':
            depth -= 1
        elif depth == 0 and name.startswith('::', index):
            parts.append(name[start:index])
            index += 2
            start = index
            continue
        index += 1
    parts.append(name[start:])
    return parts


def owner_of(demangled: str) -> str:
    """What a call into a standard node allocates for: the class whose member
    it is (`std::vector<int>` for its push_back), or the function itself
    when it is a free function (`std::to_string`)."""
    name: str = qualified_name(demangled)
    parts: list[str] = split_scope(name)
    index: int
    for index in range(len(parts) - 1, 0, -1):
        if '<' in parts[index - 1] or parts[index - 1][:1].isupper():
            owner: str = '::'.join(parts[:index])
            return canonical_type(owner)
    if len(parts) > 1 and parts[-2] in ('basic_string', 'function', 'vector', 'map', 'set', 'path'):
        return canonical_type('::'.join(parts[:-1]))
    return canonical_type(name)


def function_key(name: str) -> str:
    """A function's key for the membrane list: its qualified name with every
    template argument list and inline namespace dropped, so overloads and
    instantiations share it (`gui_forms::Property<int>::set` and the
    header's `gui_forms::Property::set` match)."""
    qualified: str = qualified_name(name) if '(' in name else normalize_spelling(name)
    stripped: str = qualified
    previous: str = ''
    while stripped != previous:
        previous = stripped
        stripped = re.sub(r'<[^<>]*>', '', stripped)
    stripped = stripped.replace('(anonymous namespace)::', '')
    return stripped


# Classification.

def is_first_party_name(config: Config, demangled: str) -> bool:
    """Whether a name belongs to first-party code by its scope."""
    name: str = qualified_name(demangled)
    first_party: bool = any_match(config.first_party_names, name) and not any_match(config.foreign_names, name)
    return first_party


def is_runtime(config: Config, demangled: str, source: str) -> bool:
    """Whether a node is our own runtime (libc, libc++ runtime, STXlib backends)."""
    runtime: bool = any_match(config.runtime_names, demangled) or (bool(source) and any_match(config.runtime_sources,
                                                                                            source))
    return runtime


@dataclass(frozen=True)
class Violation:
    """One first-party function reaching a sink."""
    library: str
    source: str
    function: str
    via: str
    sink: str

    def line(self) -> str:
        """The report line."""
        text: str = f'{self.library}  {self.source}  {self.function}  ->  {self.via}  ->  {self.sink}'
        return text


def allowed(config: Config, function: str, via: str, sink: str) -> bool:
    """Whether `function` reaching `sink` through `via` ('direct' or a standard
    owner) is one of the allowances; the runtime allowance is applied while
    walking, not here."""
    pattern: re.Pattern[str]
    sink_pattern: re.Pattern[str]
    for pattern, sink_pattern in config.os_contracts:
        if pattern.search(function) and sink_pattern.search(sink):
            return True
    membrane: bool = function_key(function) in config.membrane_functions or any_match(config.edges, function)
    if not membrane:
        return False
    if via == 'direct':
        crossing: bool = any_match(config.new_family, sink)
        return crossing
    crossing = loose_type(via) in config.membrane_types
    return crossing

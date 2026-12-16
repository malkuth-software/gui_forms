"""Reading LLVM IR into a call graph for the internal-allocation gate.

Input is ThinLTO bitcode: the members of a GUI_FORMS_LTO=ON Release tree's
static archives. Each member is disassembled with llvm-dis and read line by
line; only the shape the gate needs is kept:

- each defined function or global: its linkage (linkonce and weak are
  header instantiations), the module's source_filename, and every symbol
  its body or initializer names (a call, an invoke, a stored function
  address, a vtable's slots);
- each declared function (no body), by name.

Naming a symbol counts as an edge whether or not it is called: a function
that takes another's address may call it, and a constructor that names a
vtable reaches every slot of it (std::function's __clone among them).

A member's parsed shape is cached by the SHA-256 of its bytes, so a second
run over unchanged archives reads JSON instead of disassembling.
"""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

SYMBOL: re.Pattern[str] = re.compile(r'@("(?:[^"\\]|\\.)*"|[-A-Za-z$._][-A-Za-z$._0-9]*)')
DEFINE: re.Pattern[str] = re.compile(r'^define\b([^@]*)@("(?:[^"\\]|\\.)*"|[-A-Za-z$._][-A-Za-z$._0-9]*)')
DECLARE: re.Pattern[str] = re.compile(r'^declare\b[^@]*@("(?:[^"\\]|\\.)*"|[-A-Za-z$._][-A-Za-z$._0-9]*)')
GLOBAL: re.Pattern[str] = re.compile(r'^@("(?:[^"\\]|\\.)*"|[-A-Za-z$._][-A-Za-z$._0-9]*)\s*=\s*(.*)$')
SOURCE: re.Pattern[str] = re.compile(r'^source_filename\s*=\s*"(.*)"')
INSTANTIATED: re.Pattern[str] = re.compile(r'\b(?:linkonce_odr|linkonce|weak_odr|weak|available_externally)\b')
LOCAL_LINKAGE: re.Pattern[str] = re.compile(r'\b(?:internal|private)\b')
BITCODE_MAGIC: tuple[bytes, ...] = (b'BC\xc0\xde', b'\xde\xc0\x17\x0b')


def unquote(name: str) -> str:
    """A symbol's name without IR quoting."""
    if name.startswith('"') and name.endswith('"'):
        return name[1:-1]
    return name


@dataclass
class Node:
    """A defined symbol of one module."""
    name: str
    source: str
    instantiated: bool
    local: bool
    is_function: bool
    names: set[str] = field(default_factory=set)


@dataclass
class Module:
    """One module's defined and declared symbols."""
    source: str = ''
    defined: dict[str, Node] = field(default_factory=dict)
    declared: set[str] = field(default_factory=set)


def parse_lines(lines) -> Module:
    """Reads an IR module's text, line by line."""
    module: Module = Module()
    current: Node | None = None
    line: str
    for line in lines:
        if current is not None:
            if line.startswith('}'):
                current = None
                continue
            if '@' in line:
                match: re.Match[str]
                for match in SYMBOL.finditer(line):
                    current.names.add(unquote(match.group(1)))
            continue
        if line.startswith('source_filename'):
            source: re.Match[str] | None = SOURCE.match(line)
            if source is not None:
                module.source = source.group(1)
            continue
        if line.startswith('define'):
            defined: re.Match[str] | None = DEFINE.match(line)
            if defined is None:
                continue
            prefix: str = defined.group(1)
            name: str = unquote(defined.group(2))
            current = Node(name, module.source, bool(INSTANTIATED.search(prefix)), bool(LOCAL_LINKAGE.search(prefix)),
                           True)
            rest: str = line[defined.end():]
            for match in SYMBOL.finditer(rest):
                current.names.add(unquote(match.group(1)))
            module.defined[name] = current
            if line.rstrip().endswith('}'):
                current = None
            continue
        if line.startswith('declare'):
            declared: re.Match[str] | None = DECLARE.match(line)
            if declared is not None:
                module.declared.add(unquote(declared.group(1)))
            continue
        if line.startswith('@'):
            global_match: re.Match[str] | None = GLOBAL.match(line)
            if global_match is None:
                continue
            name = unquote(global_match.group(1))
            body: str = global_match.group(2)
            head: str = re.split(r'\b(?:global|constant|alias|ifunc)\b', body, maxsplit=1)[0]
            if re.match(r'(?:external|extern_weak)\b', head):
                module.declared.add(name)
                continue
            node: Node = Node(name, module.source, bool(INSTANTIATED.search(head)), bool(LOCAL_LINKAGE.search(head)),
                              False)
            for match in SYMBOL.finditer(body):
                referenced: str = unquote(match.group(1))
                if referenced != name:
                    node.names.add(referenced)
            module.defined[name] = node
    return module


def module_to_json(module: Module) -> dict:
    """A module as cached JSON."""
    encoded: dict = {
        'source': module.source,
        'declared': sorted(module.declared),
        'defined': [[node.name, node.instantiated, node.local, node.is_function, sorted(node.names)]
                    for node in module.defined.values()]}
    return encoded


def module_from_json(encoded: dict) -> Module:
    """A cached module."""
    module: Module = Module(encoded['source'])
    module.declared = set(encoded['declared'])
    row: list
    for row in encoded['defined']:
        module.defined[row[0]] = Node(row[0], module.source, row[1], row[2], row[3], set(row[4]))
    return module


def archive_members(path: Path) -> list[tuple[str, bytes]]:
    """The members of a static archive (GNU and BSD formats, the symbol
    tables and the long-name table left out); a single object or bitcode
    file is its own one member."""
    data: bytes = path.read_bytes()
    if not data.startswith(b'!<arch>\n'):
        return [(path.name, data)]
    members: list[tuple[str, bytes]] = []
    long_names: bytes = b''
    offset: int = 8
    while offset + 60 <= len(data):
        header: bytes = data[offset:offset + 60]
        raw_name: str = header[0:16].decode('ascii', 'replace').rstrip()
        size: int = int(header[48:58].decode('ascii').strip() or '0')
        body_start: int = offset + 60
        body: bytes = data[body_start:body_start + size]
        name: str = raw_name
        if raw_name.startswith('#1/'):
            name_length: int = int(raw_name[3:])
            name = body[:name_length].rstrip(b'\0').decode('utf-8', 'replace')
            body = body[name_length:]
        elif raw_name == '//':
            long_names = body
            name = ''
        elif raw_name.startswith('/') and raw_name[1:].isdigit():
            start: int = int(raw_name[1:])
            end: int = long_names.find(b'/\n', start)
            name = long_names[start:end].decode('utf-8', 'replace')
        elif raw_name.endswith('/'):
            name = raw_name[:-1]
        symbol_table: bool = raw_name in ('/', '/SYM64/') or name.startswith('__.SYMDEF')
        if name and not symbol_table:
            members.append((name, body))
        offset = body_start + size + (size & 1)
    return members


def is_bitcode(data: bytes) -> bool:
    """Whether a member is LLVM bitcode (plain or wrapped)."""
    bitcode: bool = data[:4] in BITCODE_MAGIC
    return bitcode


def disassemble(data: bytes, llvm_dis: str) -> Module:
    """A bitcode member's module, through llvm-dis."""
    process: subprocess.CompletedProcess[bytes] = subprocess.run([llvm_dis, '-o', '-', '-'], input=data,
                                                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                                                 check=True)
    text: str = process.stdout.decode('utf-8', 'replace')
    module: Module = parse_lines(text.splitlines())
    return module


@dataclass
class Library:
    """One archive's modules, and the members that were not bitcode."""
    name: str
    modules: list[Module] = field(default_factory=list)
    native_members: list[str] = field(default_factory=list)


def library_name(path: Path) -> str:
    """An archive's library name: its file name without lib and the extension."""
    name: str = path.name
    for suffix in ('.a', '.lib', '.bc', '.ll', '.o', '.obj'):
        if name.endswith(suffix):
            name = name[:-len(suffix)]
            break
    if name.startswith('lib'):
        name = name[3:]
    return name


def read_library(path: Path, llvm_dis: str, cache: Path | None, jobs: int) -> Library:
    """An archive, a bitcode file or an IR text file, as a Library."""
    library: Library = Library(library_name(path))
    if path.suffix == '.ll':
        library.modules.append(parse_lines(path.read_text(encoding='utf-8').splitlines()))
        return library
    members: list[tuple[str, bytes]] = archive_members(path)
    work: list[tuple[str, bytes]] = []
    member: tuple[str, bytes]
    for member in members:
        if is_bitcode(member[1]):
            work.append(member)
        else:
            library.native_members.append(member[0])
    datas: list[bytes] = [item[1] for item in work]
    with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        library.modules = list(pool.map(cached_module, datas, [llvm_dis] * len(datas), [cache] * len(datas)))
    return library


def cached_module(data: bytes, llvm_dis: str, cache: Path | None) -> Module:
    """A member's module from the cache, or disassembled and cached."""
    if cache is None:
        return disassemble(data, llvm_dis)
    digest: str = hashlib.sha256(data).hexdigest()
    entry: Path = cache / digest[:2] / (digest + '.json')
    if entry.is_file():
        return module_from_json(json.loads(entry.read_text(encoding='utf-8')))
    module: Module = disassemble(data, llvm_dis)
    entry.parent.mkdir(parents=True, exist_ok=True)
    entry.write_text(json.dumps(module_to_json(module)), encoding='utf-8')
    return module

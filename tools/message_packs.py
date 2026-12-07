#!/usr/bin/env python3
"""Message packs: give a program's messages names, and move text-keyed packs to the locale XML.

GUI.Forms' message packs are the `<terms>` of the locale XML
(`locales-<tag>.xml`, include/gui_forms/text/messages/messages.hpp), keyed by
message name. Programs that kept flat JSON packs keyed by their English text
(Plan Paint until 2026-12-06) move across with this tool, in two steps:

  assign   gives every message in the source a name where it is declared:
           `tr("Open…")` becomes `tr("open", "Open…")`, and the pack keys that
           reach the program as values (tables of names, exceptions, form
           labels) are written as `{"name", "text"},` lines for the program to
           declare to its catalog (MessageCatalog::declare).
  convert  writes each JSON pack as `locales-<tag>.xml`, mapping each English
           key to the one name the source declares for it, and writes the
           source pack (`locales-<built-in>.xml`: every declared message with
           its built-in text, the template a translator starts from). A key
           it cannot map is reported and left out, never guessed: no
           declaration, a text declared under several names, a name declared
           with several texts.

Afterwards:

  template rewrites the source pack from the source, after messages are
           added or their built-in text edited.
  check    proves the class: every message the source declares has its name
           and text in the source pack, every pack's terms name declared
           messages with the same placeholders, every pack is well formed,
           and every value declaration's text still appears in the source.
  reverse  writes XML packs back as text-keyed JSON (the round trip).

Declarations the scanner reads (C++ sources, comments masked):
  CALL("name", "text" ...)      for each --call name (default tr, tr_format)
  Message{"name", "text"}       any qualifier (gf::Message, paint::Message), named or not
  {"name", "text"}              in a --declarations file

Runs are repeatable: the same sources and packs give the same files, byte for
byte (`--check` exits 1 when a written file would change). Scans trees, so it
runs on the M4 (or CI), not the laptop. Lessons from the first conversion:
docs/user/message-packs-tool.md.
"""
from __future__ import annotations

import argparse
import ast
from collections import defaultdict
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import sys
import unicodedata
from typing import Dict, Iterable, List, Optional, Sequence, Set, Tuple
import xml.etree.ElementTree as ElementTree

NAME = re.compile(r'[a-z0-9]+(?:-[a-z0-9]+)*\Z')
MAXIMUM_NAME_BYTES = 128
LITERAL = r'(?:u8|u|U|L)?"(?:\\.|[^"\\\n])*"'
GROUP = LITERAL + r'(?:\s*' + LITERAL + r')*'
PLACEHOLDER = re.compile(r'\{[A-Za-z0-9_]+\}')
SOURCE_SUFFIXES = ('.cpp', '.hpp', '.h', '.cc', '.cxx', '.mm', '.inc', '.ipp')
DEFAULT_CALLS = ('tr', 'tr_format')
SLUG_WORDS = 6
SLUG_BYTES = 48


def valid_name(name: str) -> bool:
    return len(name.encode('utf-8')) <= MAXIMUM_NAME_BYTES and NAME.match(name) is not None


def placeholders(text: str) -> List[str]:
    return sorted(PLACEHOLDER.findall(text))


# --- C++ source scanning -----------------------------------------------------------


def mask_comments(source: str) -> str:
    """The source with comments replaced by spaces (line ends kept) and string
    literals left as written, so offsets stay the source's."""
    out: List[str] = []
    index = 0
    length = len(source)
    while index < length:
        character = source[index]
        if source.startswith('//', index):
            end = source.find('\n', index)
            end = length if end < 0 else end
            out.append(' ' * (end - index))
            index = end
        elif source.startswith('/*', index):
            end = source.find('*/', index + 2)
            end = length if end < 0 else end + 2
            out.append(''.join('\n' if c == '\n' else ' ' for c in source[index:end]))
            index = end
        elif source.startswith('R"', index) and (index == 0 or not (source[index - 1].isalnum() or source[index - 1] == '_')):
            open_paren = source.find('(', index)
            delimiter = source[index + 2:open_paren] if open_paren > 0 else ''
            end = source.find(')' + delimiter + '"', open_paren)
            end = length if end < 0 or open_paren < 0 else end + len(delimiter) + 2
            # A raw string is masked too: its text is not a declaration.
            out.append(''.join('\n' if c == '\n' else ' ' for c in source[index:end]))
            index = end
        elif character == '"' or character == "'":
            end = index + 1
            while end < length and source[end] != character and source[end] != '\n':
                end += 2 if source[end] == '\\' else 1
            end = min(end + 1, length)
            out.append(source[index:end])
            index = end
        else:
            out.append(character)
            index += 1
    return ''.join(out)


def decode_group(group: str) -> Optional[str]:
    """The text of adjacent C++ string literals, or None when one cannot be
    read the way the compiler reads it."""
    parts: List[str] = []
    for token in re.findall(LITERAL, group):
        body = token[token.index('"'):]
        # C++ reads every hex digit after \x, Python two: such a literal is
        # left to the compiler.
        if re.search(r'\\x[0-9A-Fa-f]{3}', body):
            return None
        try:
            parts.append(ast.literal_eval(body))
        except (SyntaxError, ValueError):
            return None
    return ''.join(parts)


def cpp_literal(text: str) -> str:
    out: List[str] = ['"']
    for character in text:
        if character == '\\':
            out.append('\\\\')
        elif character == '"':
            out.append('\\"')
        elif character == '\n':
            out.append('\\n')
        elif character == '\t':
            out.append('\\t')
        elif ord(character) < 0x20 or ord(character) == 0x7F:
            out.append('\\x%02x' % ord(character))
        else:
            out.append(character)
    out.append('"')
    return ''.join(out)


@dataclass(frozen=True)
class Site:
    path: str
    line: int


@dataclass
class Declarations:
    # name -> texts declared under it (one, unless the source contradicts itself)
    texts: Dict[str, Set[str]] = field(default_factory=lambda: defaultdict(set))
    # text -> names declared for it
    names: Dict[str, Set[str]] = field(default_factory=lambda: defaultdict(set))
    sites: Dict[str, List[Site]] = field(default_factory=lambda: defaultdict(list))
    # declarations whose name is not a message name
    invalid: List[Tuple[Site, str]] = field(default_factory=list)

    def add(self, name: str, text: str, site: Site) -> None:
        if not valid_name(name):
            self.invalid.append((site, name))
            return
        self.texts[name].add(text)
        self.names[text].add(name)
        self.sites[name].append(site)


def source_files(roots: Sequence[Path]) -> List[Path]:
    files: List[Path] = []
    for root in roots:
        if root.is_file():
            files.append(root)
        elif root.is_dir():
            files.extend(path for path in root.rglob('*') if path.is_file() and path.suffix in SOURCE_SUFFIXES)
    return sorted(set(files))


def line_of(source: str, offset: int) -> int:
    return source.count('\n', 0, offset) + 1


def call_declaration(calls: Sequence[str]) -> re.Pattern:
    names = '|'.join(re.escape(call) for call in calls)
    return re.compile(r'\b(?:' + names + r')\s*\(\s*"([^"\\\n]*)"\s*,\s*(' + GROUP + r')\s*[,)]')


MESSAGE_DECLARATION = re.compile(r'\bMessage\s*(?:[A-Za-z_]\w*\s*)?(?:=\s*)?[{(]\s*"([^"\\\n]*)"\s*,\s*(' + GROUP + r')\s*[})]')
LIST_DECLARATION = re.compile(r'\{\s*"([^"\\\n]*)"\s*,\s*(' + GROUP + r')\s*\}')


def scan(roots: Sequence[Path], calls: Sequence[str], declaration_files: Sequence[Path], base: Path) -> Declarations:
    found = Declarations()
    pattern = call_declaration(calls)
    lists = set(path.resolve() for path in declaration_files)
    for path in source_files(list(roots) + list(declaration_files)):
        source = mask_comments(path.read_text(encoding='utf-8'))
        relative = relative_name(path, base)
        patterns = [pattern, MESSAGE_DECLARATION]
        if path.resolve() in lists:
            patterns.append(LIST_DECLARATION)
        seen: Set[int] = set()
        for each in patterns:
            for match in each.finditer(source):
                if match.start() in seen:
                    continue
                seen.add(match.start())
                text = decode_group(match.group(2))
                if text is None:
                    continue
                found.add(match.group(1), text, Site(relative, line_of(source, match.start())))
    return found


def relative_name(path: Path, base: Path) -> str:
    try:
        return path.resolve().relative_to(base.resolve()).as_posix()
    except ValueError:
        return path.as_posix()


# --- assign: names where messages are declared ------------------------------------


def slug(text: str) -> str:
    """A message name read from its text: its first words, ASCII, lower case."""
    spelled = PLACEHOLDER.sub(lambda match: ' ' + match.group(0)[1:-1].replace('_', ' ') + ' ', text)
    ascii_text = unicodedata.normalize('NFKD', spelled).encode('ascii', 'ignore').decode('ascii').lower()
    words = re.findall(r'[a-z0-9]+', ascii_text)[:SLUG_WORDS]
    name = ''
    for word in words:
        candidate = word if not name else name + '-' + word
        if len(candidate) > SLUG_BYTES and name:
            break
        name = candidate[:SLUG_BYTES]
    return name.strip('-')


def fnv1a32(text: str) -> str:
    value = 0x811C9DC5
    for byte in text.encode('utf-8'):
        value = ((value ^ byte) * 0x01000193) & 0xFFFFFFFF
    return '%08x' % value


@dataclass
class Assignment:
    names: Dict[str, str]
    # base name -> texts that shared it and were numbered
    collisions: Dict[str, List[str]]
    # texts with no word to name them by
    wordless: List[str]


def decorations(text: str) -> List[str]:
    """Words for what tells a text from another with the same words: the
    shapes UI text takes (an ellipsis for a command that asks more, a label's
    colon, a fragment's edge spaces, units, line breaks, title case)."""
    found: List[str] = []
    stripped = text.strip()
    if stripped != text or stripped[:1] in '·,;.-–—' and stripped[:1] != '':
        found.append('fragment')
    if stripped.endswith(('…', '...')):
        found.append('ellipsis')
    if stripped.endswith(':'):
        found.append('label')
    if '%' in text:
        found.append('percent')
    if '°' in text:
        found.append('degrees')
    if '\n' in stripped:
        found.append('lines')
    words = re.findall(r'[A-Za-z]+', text)
    if len(words) > 1 and all(word[0].isupper() for word in words):
        found.append('title')
    return found


def assign_names(texts: Iterable[str], existing: Declarations) -> Assignment:
    """One name per text, deterministic: a name the source already declares
    for the text is kept; otherwise the text's slug. Texts that share a slug
    are told apart by their shape (decorations), then numbered -2, -3... in
    text order."""
    names: Dict[str, str] = {}
    taken: Set[str] = set(existing.texts)
    for text, declared in existing.names.items():
        if len(declared) == 1:
            names[text] = next(iter(declared))
    pending = sorted(set(texts) - set(names))
    groups: Dict[str, List[str]] = defaultdict(list)
    wordless: List[str] = []
    for text in pending:
        base = slug(text)
        if not base:
            wordless.append(text)
            base = 'text-' + fnv1a32(text)
        groups[base].append(text)
    collisions: Dict[str, List[str]] = {}
    for base in sorted(groups):
        members = groups[base]
        shared = len(members) > 1 or base in taken
        for text in members:
            stem = base
            if shared:
                extra = decorations(text)
                if extra:
                    stem = (base + '-' + '-'.join(extra))[:MAXIMUM_NAME_BYTES].strip('-')
            name = stem
            number = 2
            while name in taken:
                name = stem + '-' + str(number)
                number += 1
            names[text] = name
            taken.add(name)
        if shared:
            collisions[base] = [names[text] + ' = ' + repr(text) for text in members]
    return Assignment(names, collisions, wordless)


def single_literal_calls(calls: Sequence[str]) -> re.Pattern:
    names = '|'.join(re.escape(call) for call in calls)
    return re.compile(r'\b(' + names + r')(\s*\(\s*)(' + GROUP + r')(\s*[,)])')


def is_declared_call(source: str, match: re.Match) -> bool:
    """Whether the call already names its message: a first argument that is
    one literal spelling a name, followed by another literal."""
    group = match.group(3)
    if len(re.findall(LITERAL, group)) != 1 or match.group(4).strip() != ',':
        return False
    text = decode_group(group)
    rest = source[match.end():].lstrip()
    return text is not None and valid_name(text) and rest.startswith(('"', 'u8"', 'u"', 'U"', 'L"'))


def literal_values(paths: Sequence[Path], calls: Sequence[str]) -> Set[str]:
    """Every string literal in the sources outside a call's message argument,
    and every quoted value in other files (form documents), decoded."""
    values: Set[str] = set()
    call_pattern = single_literal_calls(calls)
    declared_pattern = call_declaration(calls)
    for path in paths:
        text = path.read_text(encoding='utf-8')
        if path.suffix in SOURCE_SUFFIXES:
            source = mask_comments(text)
            in_calls: Set[int] = set()
            for match in call_pattern.finditer(source):
                in_calls.add(match.start(3))
            for match in declared_pattern.finditer(source):
                in_calls.add(match.start(2))
            for match in re.finditer(GROUP, source):
                if match.start() in in_calls:
                    continue
                decoded = decode_group(match.group(0))
                if decoded is not None:
                    values.add(decoded)
        else:
            for match in re.finditer(r'"([^"]*)"', text):
                values.add(xml_unescape(match.group(1)))
            for match in re.finditer(r'>([^<>]+)<', text):
                values.add(xml_unescape(match.group(1)))
    return values


def xml_unescape(text: str) -> str:
    text = re.sub(r'&#x([0-9A-Fa-f]+);', lambda m: chr(int(m.group(1), 16)), text)
    text = re.sub(r'&#([0-9]+);', lambda m: chr(int(m.group(1))), text)
    for entity, character in (('&lt;', '<'), ('&gt;', '>'), ('&quot;', '"'), ('&apos;', "'"), ('&amp;', '&')):
        text = text.replace(entity, character)
    return text


def command_assign(arguments: argparse.Namespace) -> int:
    base = Path(arguments.base)
    roots = [Path(root) for root in arguments.source]
    calls = arguments.call or list(DEFAULT_CALLS)
    declaration_files = [Path(arguments.declarations_out)] if arguments.declarations_out and Path(arguments.declarations_out).exists() else []
    existing = scan(roots, calls, declaration_files, base)
    pattern = single_literal_calls(calls)
    files = source_files(roots)
    rewrites: Dict[Path, List[Tuple[int, int, str]]] = defaultdict(list)
    texts: Set[str] = set()
    undecodable: List[Site] = []
    for path in files:
        original = path.read_text(encoding='utf-8')
        source = mask_comments(original)
        for match in pattern.finditer(source):
            if is_declared_call(source, match):
                continue
            text = decode_group(match.group(3))
            if text is None:
                undecodable.append(Site(relative_name(path, base), line_of(source, match.start())))
                continue
            texts.add(text)
            rewrites[path].append((match.start(3), match.end(3), text))
    values: Set[str] = set()
    if arguments.packs:
        keys = pack_keys(Path(arguments.packs))
        others = literal_values(files + [Path(extra) for extra in arguments.value_file or []], calls)
        values = keys & others
    assignment = assign_names(texts | values, existing)
    changed = 0
    for path, edits in sorted(rewrites.items()):
        original = path.read_text(encoding='utf-8')
        out: List[str] = []
        last = 0
        for start, end, text in edits:
            out.append(original[last:start])
            out.append('"' + assignment.names[text] + '", ' + original[start:end])
            last = end
        out.append(original[last:])
        rewritten = ''.join(out)
        if rewritten != original:
            changed += 1
            if not arguments.check:
                path.write_text(rewritten, encoding='utf-8')
    declarations_changed = False
    if arguments.declarations_out and arguments.packs:
        lines = [arguments.declarations_header.rstrip('\n') + '\n'] if arguments.declarations_header else []
        for text in sorted(values, key=lambda value: assignment.names[value]):
            lines.append('{' + cpp_literal(assignment.names[text]) + ', ' + cpp_literal(text) + '},\n')
        written = ''.join(lines)
        target = Path(arguments.declarations_out)
        declarations_changed = not target.exists() or target.read_text(encoding='utf-8') != written
        if declarations_changed and not arguments.check:
            target.write_text(written, encoding='utf-8')
    report = {
        'calls_named': sum(len(edits) for edits in rewrites.values()),
        'files_rewritten': changed,
        'value_messages': len(values),
        'numbered_names': {base: members for base, members in sorted(assignment.collisions.items())},
        'wordless_texts': sorted(assignment.wordless),
        'undecodable_calls': ['%s:%d' % (site.path, site.line) for site in undecodable],
    }
    emit_report(report, arguments.report)
    if arguments.check and (changed or declarations_changed):
        return 1
    return 0


# --- packs -----------------------------------------------------------------------


def unique_pairs(pairs: List[Tuple[str, object]]) -> Dict[str, object]:
    result: Dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('repeated key: ' + key)
        result[key] = value
    return result


@dataclass
class JsonPack:
    path: Path
    language: str
    name: str
    direction: str
    entries: Dict[str, str]


def read_json_pack(path: Path) -> JsonPack:
    data = json.loads(path.read_text(encoding='utf-8-sig'), object_pairs_hook=unique_pairs)
    if not isinstance(data, dict):
        raise ValueError(path.name + ': not an object')
    entries = {key: value for key, value in data.items() if not key.startswith('@')}
    for key, value in entries.items():
        if not isinstance(value, str):
            raise ValueError(path.name + ': ' + key + ' is not a string')
    language = str(data.get('@language', path.stem))
    return JsonPack(path, language, str(data.get('@name', language)), str(data.get('@direction', 'ltr')), entries)


def json_packs(folder: Path) -> List[JsonPack]:
    return [read_json_pack(path) for path in sorted(folder.glob('*.json'))]


def pack_keys(folder: Path) -> Set[str]:
    keys: Set[str] = set()
    for pack in json_packs(folder):
        keys.update(pack.entries)
    return keys


XML_INVALID = re.compile('[\x00-\x08\x0b\x0c\x0e-\x1f￾￿]')


def xml_text(text: str) -> str:
    return text.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;').replace('\r', '&#13;')


def xml_attribute(text: str) -> str:
    return xml_text(text).replace('"', '&quot;').replace('\n', '&#10;').replace('\t', '&#9;')


def write_xml_pack(language: str, name: str, direction: str, terms: Sequence[Tuple[str, str]]) -> str:
    lines = ['<?xml version="1.0" encoding="UTF-8"?>\n']
    head = '<locale xml:lang="' + xml_attribute(language) + '" name="' + xml_attribute(name) + '"'
    if direction == 'rtl':
        head += ' direction="rtl"'
    lines.append(head + '>\n')
    lines.append('  <terms>\n')
    for term_name, text in terms:
        lines.append('    <term name="' + term_name + '">' + xml_text(text) + '</term>\n')
    lines.append('  </terms>\n')
    lines.append('</locale>\n')
    return ''.join(lines)


@dataclass
class XmlPack:
    path: Path
    language: str
    name: str
    direction: str
    terms: Dict[str, str]
    faults: List[str]


def read_xml_pack(path: Path) -> XmlPack:
    source = path.read_text(encoding='utf-8-sig')
    faults: List[str] = []
    if '<!DOCTYPE' in source or '<!ENTITY' in source:
        return XmlPack(path, '', '', 'ltr', {}, ['a DOCTYPE is refused'])
    root = ElementTree.fromstring(source)
    if root.tag != 'locale':
        return XmlPack(path, '', '', 'ltr', {}, ['the root is not <locale>'])
    language = root.get('{http://www.w3.org/XML/1998/namespace}lang', '')
    terms: Dict[str, str] = {}
    for section in root:
        if section.tag != 'terms':
            continue
        for term in section:
            if term.tag != 'term':
                continue
            name = term.get('name', '')
            if name in terms:
                faults.append('repeated term ' + name)
            if not valid_name(name):
                faults.append('invalid term name ' + repr(name))
            if len(term):
                faults.append(name + ': plural or nested terms are not read yet')
            terms[name] = term.text or ''
    return XmlPack(path, language, root.get('name', ''), root.get('direction', 'ltr'), terms, faults)


def emit_report(report: Dict[str, object], path: Optional[str]) -> None:
    text = json.dumps(report, ensure_ascii=False, indent=2, sort_keys=False) + '\n'
    if path:
        Path(path).write_text(text, encoding='utf-8')
    summary = {key: (len(value) if isinstance(value, (list, dict)) else value) for key, value in report.items()}
    print(json.dumps(summary, ensure_ascii=False, sort_keys=False))


def declared_messages(declarations: Declarations) -> List[Tuple[str, str]]:
    return sorted((name, next(iter(texts))) for name, texts in declarations.texts.items() if len(texts) == 1)


# --- convert ------------------------------------------------------------------------


def command_convert(arguments: argparse.Namespace) -> int:
    base = Path(arguments.base)
    declarations = scan([Path(root) for root in arguments.source], arguments.call or list(DEFAULT_CALLS),
                        [Path(path) for path in arguments.declarations or []], base)
    conflicting = {name: sorted(texts) for name, texts in declarations.texts.items() if len(texts) > 1}
    ambiguous = {text: sorted(names) for text, names in declarations.names.items() if len(names) > 1}
    output = Path(arguments.output)
    written: Dict[Path, str] = {}
    unmapped: Dict[str, Dict[str, List[str]]] = {}
    unwritable: Dict[str, List[str]] = {}
    for pack in json_packs(Path(arguments.packs)):
        terms: List[Tuple[str, str]] = []
        no_declaration: List[str] = []
        shared: List[str] = []
        bad_text: List[str] = []
        for text, translation in pack.entries.items():
            names = declarations.names.get(text, set())
            if not names:
                no_declaration.append(text)
                continue
            if len(names) > 1:
                shared.append(text)
                continue
            name = next(iter(names))
            if name in conflicting:
                shared.append(text)
                continue
            if XML_INVALID.search(translation):
                bad_text.append(name)
                continue
            terms.append((name, translation))
        terms.sort()
        language = pack.language.lower().replace('_', '-')
        written[output / ('locales-' + language + '.xml')] = write_xml_pack(language, pack.name, pack.direction, terms)
        unmapped[language] = {'no_declaration': sorted(no_declaration), 'ambiguous': sorted(shared)}
        if bad_text:
            unwritable[language] = sorted(bad_text)
    if arguments.built_in:
        source_terms = [(name, text) for name, text in declared_messages(declarations) if name not in conflicting]
        written[output / ('locales-' + arguments.built_in + '.xml')] = write_xml_pack(
            arguments.built_in, arguments.built_in_name or arguments.built_in, 'ltr', source_terms)
    changed = [path for path, text in sorted(written.items())
               if not path.exists() or path.read_text(encoding='utf-8') != text]
    if not arguments.check:
        output.mkdir(parents=True, exist_ok=True)
        for path in changed:
            path.write_text(written[path], encoding='utf-8')
    no_declaration_all = sorted({text for each in unmapped.values() for text in each['no_declaration']})
    ambiguous_all = sorted({text for each in unmapped.values() for text in each['ambiguous']})
    report = {
        'packs': len(written) - (1 if arguments.built_in else 0),
        'declared_messages': len(declarations.texts),
        'files_changed': [relative_name(path, base) for path in changed],
        'no_declaration': no_declaration_all,
        'ambiguous_texts': {text: ambiguous.get(text, []) for text in ambiguous_all},
        'conflicting_names': conflicting,
        'invalid_names': ['%s:%d %s' % (site.path, site.line, name) for site, name in declarations.invalid],
        'unwritable_translations': unwritable,
    }
    emit_report(report, arguments.report)
    if arguments.check and changed:
        return 1
    return 0


# --- template ------------------------------------------------------------------------


def command_template(arguments: argparse.Namespace) -> int:
    declarations = scan([Path(root) for root in arguments.source], arguments.call or list(DEFAULT_CALLS),
                        [Path(path) for path in arguments.declarations or []], Path(arguments.base))
    conflicting = {name for name, texts in declarations.texts.items() if len(texts) > 1}
    terms = [(name, text) for name, text in declared_messages(declarations) if name not in conflicting]
    text = write_xml_pack(arguments.built_in, arguments.built_in_name or arguments.built_in, 'ltr', terms)
    target = Path(arguments.packs) / ('locales-' + arguments.built_in + '.xml')
    changed = not target.exists() or target.read_text(encoding='utf-8') != text
    if changed and not arguments.check:
        target.write_text(text, encoding='utf-8')
    print(json.dumps({'messages': len(terms), 'conflicting_names': sorted(conflicting), 'changed': changed}))
    return 1 if (changed and arguments.check) or conflicting else 0


# --- check ---------------------------------------------------------------------------


def stale_value_declarations(roots: Sequence[Path], declaration_files: Sequence[Path], value_files: Sequence[Path],
                             calls: Sequence[str]) -> List[str]:
    """The texts a declarations file declares that no longer appear anywhere
    else as a literal (or a value file's quoted value): a value lookup of the
    edited text would miss its translation silently."""
    lists = set(path.resolve() for path in declaration_files)
    sources = [path for path in source_files(roots) if path.resolve() not in lists]
    values = literal_values(sources + list(value_files), calls)
    stale: List[str] = []
    for path in declaration_files:
        source = mask_comments(path.read_text(encoding='utf-8'))
        for match in LIST_DECLARATION.finditer(source):
            text = decode_group(match.group(2))
            if text is not None and text not in values:
                stale.append('%s: %s is declared as a value but %r appears nowhere else'
                             % (path.name, match.group(1), text[:60]))
    return stale


def check_packs(declarations: Declarations, folder: Path, built_in: str) -> List[str]:
    problems: List[str] = []
    for site, name in declarations.invalid:
        problems.append('%s:%d: %r is not a message name' % (site.path, site.line, name))
    for name, texts in sorted(declarations.texts.items()):
        if len(texts) > 1:
            sites = ', '.join('%s:%d' % (site.path, site.line) for site in declarations.sites[name])
            problems.append('%s is declared with %d texts (%s)' % (name, len(texts), sites))
    for text, names in sorted(declarations.names.items()):
        if len(names) > 1:
            problems.append('%r is declared under %s: a value lookup cannot choose' % (text[:60], ', '.join(sorted(names))))
    declared = dict(declared_messages(declarations))
    source_path = folder / ('locales-' + built_in + '.xml')
    if not source_path.exists():
        problems.append(source_path.name + ': the source pack is missing')
        return problems
    packs = sorted(folder.glob('locales-*.xml'))
    for path in packs:
        try:
            pack = read_xml_pack(path)
        except ElementTree.ParseError as error:
            problems.append('%s: not well formed (%s)' % (path.name, error))
            continue
        problems.extend(path.name + ': ' + fault for fault in pack.faults)
        stem = path.name[len('locales-'):-len('.xml')]
        if pack.language != stem:
            problems.append('%s: xml:lang is %r' % (path.name, pack.language))
        if not pack.name:
            problems.append(path.name + ': no name')
        if pack.direction not in ('ltr', 'rtl'):
            problems.append(path.name + ': direction ' + pack.direction)
        if path == source_path:
            for name, text in sorted(declared.items()):
                if name not in pack.terms:
                    problems.append('%s: the declared message %s is missing' % (path.name, name))
                elif pack.terms[name] != text:
                    problems.append('%s: %s has another text than the source declares' % (path.name, name))
            for name in sorted(set(pack.terms) - set(declared)):
                problems.append('%s: %s is declared nowhere in the source' % (path.name, name))
            continue
        for name, translation in sorted(pack.terms.items()):
            if name not in declared:
                problems.append('%s: %s is declared nowhere in the source' % (path.name, name))
            elif placeholders(translation) != placeholders(declared[name]):
                problems.append('%s: %s placeholders differ from the message' % (path.name, name))
            elif not translation:
                problems.append('%s: %s is empty' % (path.name, name))
    return problems


def command_check(arguments: argparse.Namespace) -> int:
    declarations = scan([Path(root) for root in arguments.source], arguments.call or list(DEFAULT_CALLS),
                        [Path(path) for path in arguments.declarations or []], Path(arguments.base))
    problems = check_packs(declarations, Path(arguments.packs), arguments.built_in)
    problems.extend(stale_value_declarations([Path(root) for root in arguments.source],
                                             [Path(path) for path in arguments.declarations or []],
                                             [Path(path) for path in arguments.value_file or []],
                                             arguments.call or list(DEFAULT_CALLS)))
    for problem in problems:
        print(problem)
    packs = len(list(Path(arguments.packs).glob('locales-*.xml')))
    print('%d packs, %d declared messages: %s' % (packs, len(declarations.texts),
                                                    'pass' if not problems else '%d problems' % len(problems)))
    return 1 if problems else 0


# --- reverse ---------------------------------------------------------------------------


def reverse_pack(pack: XmlPack, declared: Dict[str, str]) -> str:
    entries: List[Tuple[str, str]] = [('@language', pack.language), ('@name', pack.name), ('@direction', pack.direction)]
    for name, translation in sorted(pack.terms.items(), key=lambda item: declared.get(item[0], '')):
        if name in declared:
            entries.append((declared[name], translation))
    body = ',\n'.join('  ' + json.dumps(key, ensure_ascii=False) + ': ' + json.dumps(value, ensure_ascii=False)
                      for key, value in entries)
    return '{\n' + body + '\n}\n'


def command_reverse(arguments: argparse.Namespace) -> int:
    declarations = scan([Path(root) for root in arguments.source], arguments.call or list(DEFAULT_CALLS),
                        [Path(path) for path in arguments.declarations or []], Path(arguments.base))
    declared = dict(declared_messages(declarations))
    output = Path(arguments.output)
    output.mkdir(parents=True, exist_ok=True)
    for path in sorted(Path(arguments.packs).glob('locales-*.xml')):
        pack = read_xml_pack(path)
        if pack.language == arguments.built_in:
            continue
        (output / (pack.language + '.json')).write_text(reverse_pack(pack, declared), encoding='utf-8')
    return 0


# --- command line ------------------------------------------------------------------------


def add_source_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument('--source', action='append', required=True, help='a source file or folder (repeatable)')
    parser.add_argument('--call', action='append', help='a call that declares a message (default tr, tr_format)')
    parser.add_argument('--base', default='.', help='paths in reports are relative to this folder')


def parser() -> argparse.ArgumentParser:
    top = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    commands = top.add_subparsers(dest='command', required=True)
    assign = commands.add_parser('assign', help='name every message where the source declares it')
    add_source_arguments(assign)
    assign.add_argument('--packs', help='the JSON packs, to find the keys that reach the program as values')
    assign.add_argument('--value-file', action='append', help='a non-C++ file whose quoted values are texts (forms)')
    assign.add_argument('--declarations-out', help='where the value messages are written as {"name", "text"}, lines')
    assign.add_argument('--declarations-header', default='', help='a comment written at the top of that file')
    assign.add_argument('--report', help='the full report, as JSON')
    assign.add_argument('--check', action='store_true', help='write nothing; exit 1 when a file would change')
    convert = commands.add_parser('convert', help='JSON packs keyed by text to XML packs keyed by name')
    add_source_arguments(convert)
    convert.add_argument('--declarations', action='append', help='a file of {"name", "text"}, declarations')
    convert.add_argument('--packs', required=True)
    convert.add_argument('--output', required=True)
    convert.add_argument('--built-in', help='the built-in language: also write its source pack')
    convert.add_argument('--built-in-name', help="the built-in language's own name")
    convert.add_argument('--report', help='the full report, as JSON')
    convert.add_argument('--check', action='store_true', help='write nothing; exit 1 when a file would change')
    check = commands.add_parser('check', help='every declared message is in the source pack; every pack agrees')
    add_source_arguments(check)
    check.add_argument('--declarations', action='append')
    check.add_argument('--value-file', action='append', help='a non-C++ file whose quoted values are texts (forms)')
    check.add_argument('--packs', required=True)
    check.add_argument('--built-in', required=True)
    template = commands.add_parser('template', help="write the built-in language's source pack from the source")
    add_source_arguments(template)
    template.add_argument('--declarations', action='append')
    template.add_argument('--packs', required=True, help='the folder the source pack is written to')
    template.add_argument('--built-in', required=True)
    template.add_argument('--built-in-name', help="the built-in language's own name")
    template.add_argument('--check', action='store_true', help='write nothing; exit 1 when the file would change')
    reverse = commands.add_parser('reverse', help='XML packs back to JSON keyed by text')
    add_source_arguments(reverse)
    reverse.add_argument('--declarations', action='append')
    reverse.add_argument('--packs', required=True)
    reverse.add_argument('--output', required=True)
    reverse.add_argument('--built-in', required=True)
    return top


def main(argv: Optional[Sequence[str]] = None) -> int:
    arguments = parser().parse_args(argv)
    if arguments.command == 'assign':
        return command_assign(arguments)
    if arguments.command == 'convert':
        return command_convert(arguments)
    if arguments.command == 'check':
        return command_check(arguments)
    if arguments.command == 'template':
        return command_template(arguments)
    return command_reverse(arguments)


if __name__ == '__main__':
    sys.exit(main())

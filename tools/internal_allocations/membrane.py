#!/usr/bin/env python3
"""Generates the internal-allocation gate's membrane lists from the public
headers (rules.py: membrane_types.txt and membrane_functions.txt).

The membrane is GUI.Forms' public surface: the standard types spelled in
public declarations (public functions' parameters and returns, public
fields of public classes, public aliases) and the functions so declared.
Private members are not the membrane, even in a public header; nor is
anything in a namespace or class named detail, impl or internal.

Input is clang's JSON AST of one translation unit that includes every
public header, filtered to the first-party namespaces (clang prints one
JSON document per matching declaration, concatenated):

    printf '#include "%s"\\n' $(cd include && find gui_forms -name '*.hpp') > /tmp/public.cpp
    clang++ -std=c++20 -fsyntax-only -Iinclude <the tree's include flags> \\
        -Xclang -ast-dump=json -Xclang -ast-dump-filter=gui_forms /tmp/public.cpp > ast.json
    python3 -B tools/internal_allocations/membrane.py ast.json \\
        --headers '/include/gui_forms/' --out tools/internal_allocations

It runs on the M4 (a compile of every public header), never on the
laptop; its two outputs are committed beside rules.py and regenerated when
the public headers change. Several AST files may be given (one per
namespace filter: stx_* and their include/ roots for stx).
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from internal_allocations import rules  # noqa: E402

HIDDEN_SCOPES: frozenset[str] = frozenset({'detail', 'impl', 'internal', ''})
RECORD_KINDS: frozenset[str] = frozenset({'CXXRecordDecl', 'ClassTemplateSpecializationDecl'})
FUNCTION_KINDS: frozenset[str] = frozenset({'FunctionDecl', 'CXXMethodDecl', 'CXXConstructorDecl',
                                            'CXXDestructorDecl', 'CXXConversionDecl'})


def documents(text: str):
    """Each JSON document of clang's concatenated filtered dump."""
    decoder: json.JSONDecoder = json.JSONDecoder()
    index: int = 0
    while True:
        while index < len(text) and text[index] not in '{[':
            index += 1
        if index >= len(text):
            return
        document: object
        document, index = decoder.raw_decode(text, index)
        yield document


class Walker:
    """Walks the AST in order, keeping the current file (clang writes a
    location's file only when it changes) and the enclosing scopes."""

    def __init__(self, headers: re.Pattern[str]) -> None:
        self.headers: re.Pattern[str] = headers
        self.file: str = ''
        self.types: set[str] = set()
        self.functions: set[str] = set()

    def note_location(self, node: dict) -> None:
        location: dict
        for location in (node.get('loc', {}), node.get('range', {}).get('begin', {})):
            spelled: dict = location.get('expansionLoc', location)
            if 'file' in spelled:
                self.file = spelled['file']
                return

    def in_public_header(self) -> bool:
        public: bool = bool(self.headers.search(self.file))
        return public

    def note_type(self, node: dict) -> None:
        kind: dict = node.get('type', {})
        text: str = kind.get('desugaredQualType') or kind.get('qualType') or ''
        if text:
            self.types |= rules.standard_types_in(text)
        if kind.get('desugaredQualType') and kind.get('qualType'):
            self.types |= rules.standard_types_in(kind['qualType'])

    def walk(self, node: dict, scope: list[str], visible: bool) -> None:
        self.note_location(node)
        kind: str = node.get('kind', '')
        if node.get('isImplicit'):
            return
        name: str = node.get('name', '')
        if kind == 'NamespaceDecl':
            child_visible: bool = visible and name not in HIDDEN_SCOPES
            self.walk_children(node, scope + [name], child_visible)
            return
        if kind in ('ClassTemplateDecl', 'FunctionTemplateDecl', 'LinkageSpecDecl'):
            self.walk_children(node, scope, visible)
            return
        if kind in RECORD_KINDS:
            record_visible: bool = visible and name.lower() not in HIDDEN_SCOPES and \
                node.get('access', 'public') == 'public'
            self.walk_record(node, scope + [name], record_visible)
            return
        if not visible or not self.in_public_header():
            return
        if kind in FUNCTION_KINDS:
            self.functions.add(rules.function_key('::'.join(scope + [name])))
            self.note_type(node)
            child: dict
            for child in node.get('inner', []):
                if child.get('kind') == 'ParmVarDecl':
                    self.note_type(child)
        elif kind in ('TypeAliasDecl', 'TypedefDecl', 'VarDecl'):
            self.note_type(node)

    def walk_children(self, node: dict, scope: list[str], visible: bool) -> None:
        child: dict
        for child in node.get('inner', []):
            self.walk(child, scope, visible)

    def walk_record(self, node: dict, scope: list[str], visible: bool) -> None:
        access: str = 'private' if node.get('tagUsed') == 'class' else 'public'
        child: dict
        for child in node.get('inner', []):
            self.note_location(child)
            kind: str = child.get('kind', '')
            if kind == 'AccessSpecDecl':
                access = child.get('access', access)
                continue
            member_access: str = child.get('access', access)
            member_visible: bool = visible and member_access in ('public', 'protected')
            if kind == 'FieldDecl':
                if member_visible and self.in_public_header():
                    self.note_type(child)
                continue
            self.walk(child, scope, member_visible)


def main(arguments: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('asts', nargs='+', type=Path)
    parser.add_argument('--headers', default=r'/include/(?:gui_forms|stx_[a-z0-9_]+)/',
                        help='regular expression a public header path matches')
    parser.add_argument('--out', type=Path, default=Path(__file__).resolve().parent)
    options: argparse.Namespace = parser.parse_args(arguments)
    walker: Walker = Walker(re.compile(options.headers))
    path: Path
    for path in options.asts:
        document: object
        for document in documents(path.read_text(encoding='utf-8', errors='replace')):
            if isinstance(document, dict):
                walker.walk(document, [], True)
    header: str = '# Generated by tools/internal_allocations/membrane.py; do not edit.\n'
    (options.out / 'membrane_types.txt').write_text(header + ''.join(f'{text}\n' for text in sorted(walker.types)),
                                                    encoding='utf-8')
    (options.out / 'membrane_functions.txt').write_text(
        header + ''.join(f'{text}\n' for text in sorted(walker.functions)), encoding='utf-8')
    print(f'membrane: {len(walker.types)} types, {len(walker.functions)} functions')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

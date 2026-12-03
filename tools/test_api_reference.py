#!/usr/bin/env python3
"""Tests for api_reference.py's declaration text: Clang's offsets are UTF-8
byte offsets, and a header with multibyte characters before a declaration
(a comment's em dash, a name in another script) must give the exact
declaration, never a UnicodeDecodeError (build 1 of the restructure,
2026-12-02: tools/api_reference.py sliced a decoded prefix)."""
from __future__ import annotations

from pathlib import Path
import tempfile
import unittest

import api_reference

HEADER: str = ('// Größe — the size, in “points”.\n'
               '[[nodiscard]] int größe_of(int value) noexcept;\n'
               '// Ω\n'
               'void reset();\n')


def located(source: bytes, text: str, token_length: int) -> dict[str, object]:
    """A FunctionDecl node whose range runs from `text` to its last token."""
    first: int = source.index(text.encode('utf-8'))
    last: int = first + len(text.encode('utf-8')) - token_length
    return {'kind': 'FunctionDecl', 'range': {'begin': {'offset': first},
                                              'end': {'offset': last, 'tokLen': token_length}}}


class DeclarationTests(unittest.TestCase):
    def builder(self, directory: Path) -> tuple[api_reference.InventoryBuilder, bytes]:
        (directory / 'header.hpp').write_text(HEADER, encoding='utf-8')
        builder: api_reference.InventoryBuilder = api_reference.InventoryBuilder(directory)
        return builder, builder.source_bytes('header.hpp')

    def test_multibyte_text_before_the_declaration(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            builder, source = self.builder(Path(root))
            node: dict[str, object] = located(source, 'void reset()', 1)
            self.assertEqual(builder.declaration(node, 'header.hpp'), 'void reset()')

    def test_attributes_before_a_multibyte_name_are_kept(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            builder, source = self.builder(Path(root))
            node: dict[str, object] = located(source, 'int größe_of(int value) noexcept', len('noexcept'))
            self.assertEqual(builder.declaration(node, 'header.hpp'),
                             '[[nodiscard]] int größe_of(int value) noexcept')

    def test_an_offset_inside_a_character_does_not_raise(self) -> None:
        with tempfile.TemporaryDirectory() as root:
            builder, source = self.builder(Path(root))
            inside: int = source.index('ö'.encode('utf-8')) + 1
            node: dict[str, object] = {'kind': 'FunctionDecl', 'range': {'begin': {'offset': inside},
                                                                         'end': {'offset': inside + 4, 'tokLen': 1}}}
            text: str = builder.declaration(node, 'header.hpp')
            self.assertIsInstance(text, str)

    def test_character_start(self) -> None:
        data: bytes = 'aö'.encode('utf-8')
        self.assertEqual(api_reference.character_start(data, 2), 3)
        self.assertEqual(api_reference.character_start(data, 1), 1)
        self.assertEqual(api_reference.character_start(data, 9), 3)


if __name__ == '__main__':
    unittest.main()

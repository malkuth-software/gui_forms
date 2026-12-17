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


class ReferenceCommandTests(unittest.TestCase):
    """The reference compile takes the build's own flags (no include path is
    guessed): every flag that decides how a header parses is kept, everything
    naming the unit's outputs, dependency files, precompiled header or
    diagnostics-as-errors is dropped, and another copy of GUI.Forms' headers
    never answers before this checkout's (2026-12-16: the M4 could not
    regenerate the inventory with flags of the script's own)."""

    def tree(self, root: Path) -> tuple[Path, Path]:
        include_root: Path = root / 'checkout/include'
        (include_root / 'gui_forms').mkdir(parents=True)
        other: Path = root / 'cache/include'
        (other / 'gui_forms').mkdir(parents=True)
        return include_root, other

    def test_parse_flags_kept_and_outputs_dropped(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            include_root, other = self.tree(root)
            build: Path = root / 'build'
            build.mkdir()
            entry: dict[str, object] = {
                'directory': str(build), 'file': str(root / 'checkout/src/a.cpp'),
                'output': 'CMakeFiles/gui_forms_core.dir/src/a.cpp.o',
                'arguments': ['/usr/bin/ccache', '/llvm/bin/clang++', '--target=arm64-apple-macos13',
                              '-isysroot', '/sdk', '-nostdinc++', '-isystem', '/llvm/include/c++/v1',
                              '-DGUI_FORMS_X=1', '-I' + str(other), '-I', str(include_root), '-Isrc',
                              '-std=c++20', '-fno-rtti', '-Werror', '-Wall', '-fcolor-diagnostics',
                              '-Xclang', '-include-pch', '-Xclang', 'cmake_pch.hxx.pch',
                              '-Xclang', '-include', '-Xclang', 'cmake_pch.hxx',
                              '-MD', '-MT', 'a.o', '-MF', 'a.o.d', '-o', 'a.o', '-c',
                              str(root / 'checkout/src/a.cpp')]}
            translation: Path = root / 'public.cpp'
            command: list[str] = api_reference.reference_command(entry, include_root, translation, None)
            self.assertEqual(command[0], '/llvm/bin/clang++')
            self.assertEqual(command[1:4], ['-x', 'c++', '-I' + str(include_root)])
            joined: str = ' '.join(command)
            for kept in ('--target=arm64-apple-macos13', '-isysroot /sdk', '-nostdinc++',
                         '-isystem /llvm/include/c++/v1', '-DGUI_FORMS_X=1', '-std=c++20', '-fno-rtti',
                         '-Wall', '-I ' + str(build / 'src')):
                self.assertIn(kept, joined)
            for dropped in ('ccache', '-Werror', 'cmake_pch', '-MD', 'a.o', ' -c ', 'a.cpp', str(other),
                            '-fcolor-diagnostics'):
                self.assertNotIn(dropped, joined)
            self.assertEqual(command[-1], str(translation))

    def test_command_strings_split_and_compiler_override(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            include_root, _ = self.tree(root)
            entry: dict[str, object] = {'directory': str(root), 'file': 'x.cpp',
                                        'command': "clang++ -DNAME='a b' -std=c++20 -c x.cpp -o x.o"}
            command: list[str] = api_reference.reference_command(entry, include_root, root / 't.cpp', 'my-clang')
            self.assertEqual(command[0], 'my-clang')
            self.assertIn('-DNAME=a b', command)
            self.assertNotIn('x.cpp', command)

    def test_the_toolkit_unit_is_chosen_before_a_consumer(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch)
            _, other = self.tree(root)
            consumer: dict[str, object] = {'directory': str(root), 'file': 'a_test.cpp',
                                           'arguments': ['clang++', '-I' + str(other), '-c', 'a_test.cpp']}
            plain: dict[str, object] = {'directory': str(root), 'file': 'b.cpp',
                                        'arguments': ['clang++', '-c', 'b.cpp']}
            core: dict[str, object] = {'directory': str(root), 'file': 'z.cpp',
                                       'output': 'CMakeFiles/gui_forms_core.dir/z.cpp.o',
                                       'arguments': ['clang++', '-c', 'z.cpp']}
            c_unit: dict[str, object] = {'directory': str(root), 'file': 'c.c',
                                         'output': 'CMakeFiles/gui_forms_core.dir/c.c.o',
                                         'arguments': ['clang', '-c', 'c.c']}
            mark: str = api_reference.TOOLKIT_UNIT_MARK
            self.assertIs(api_reference.representative_unit([consumer, plain, c_unit, core], mark), core)
            self.assertIs(api_reference.representative_unit([plain, consumer], mark), consumer)
            with self.assertRaises(SystemExit):
                api_reference.representative_unit([plain], mark)


if __name__ == '__main__':
    unittest.main()

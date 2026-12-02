"""Tests for tools/test_cache.py's staging of a cross build's toolchain wrapper."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import test_cache


class StageToolchainTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.directory.name).resolve()
        self.source: Path = self.root / 'gui_forms'
        (self.source / 'cmake').mkdir(parents=True)
        (self.source / 'cmake/llvm22-windows-msvc.cmake').write_text('# toolchain\n', encoding='utf-8')
        self.staging: Path = self.root / 'staging'
        self.staging.mkdir()

    def tearDown(self) -> None:
        self.directory.cleanup()

    def test_a_wrapper_outside_the_tree_is_staged_and_named_in_the_cache(self) -> None:
        wrapper: Path = self.root / 'own-runtime/gui-forms-cross.cmake'
        wrapper.parent.mkdir()
        wrapper.write_text('set(CMAKE_SYSTEM_NAME Windows)\n'
                           'set(_gf_lld_link "/opt/homebrew/opt/lld@22/bin/lld-link" CACHE FILEPATH "LLVM COFF linker")\n'
                           f'include("{(self.source / "cmake/llvm22-windows-msvc.cmake").as_posix()}")\n',
                           encoding='utf-8')
        settings: dict[str, str] = {'CMAKE_TOOLCHAIN_FILE': wrapper.as_posix(), 'CMAKE_BUILD_TYPE': 'Release'}
        self.assertIsNone(test_cache.stage_toolchain(settings, self.source, self.staging))
        self.assertEqual(settings['CMAKE_TOOLCHAIN_FILE'], '${CMAKE_CURRENT_LIST_DIR}/toolchain/gui-forms-cross.cmake')
        staged: str = (self.staging / 'toolchain/gui-forms-cross.cmake').read_text(encoding='utf-8')
        self.assertIn('include("${CMAKE_CURRENT_LIST_DIR}/../source/cmake/llvm22-windows-msvc.cmake")', staged)
        self.assertIn('set(CMAKE_SYSTEM_NAME Windows)', staged)
        self.assertIn('/opt/homebrew/opt/lld@22/bin/lld-link', staged)
        self.assertIn('set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/toolchain/gui-forms-cross.cmake" CACHE FILEPATH',
                      test_cache.settings_text(settings))

    def test_an_include_outside_the_tree_is_kept_and_reported(self) -> None:
        wrapper: Path = self.root / 'w.cmake'
        wrapper.write_text('include("/elsewhere/t.cmake")\n', encoding='utf-8')
        settings: dict[str, str] = {'CMAKE_TOOLCHAIN_FILE': wrapper.as_posix()}
        note: str | None = test_cache.stage_toolchain(settings, self.source, self.staging)
        self.assertIn('/elsewhere/t.cmake', note or '')
        self.assertIn('include("/elsewhere/t.cmake")', (self.staging / 'toolchain/w.cmake').read_text(encoding='utf-8'))

    def test_a_toolchain_in_the_tree_is_left_alone(self) -> None:
        settings: dict[str, str] = {'CMAKE_TOOLCHAIN_FILE': test_cache.SOURCE_TOKEN + '/cmake/llvm22.cmake'}
        self.assertIsNone(test_cache.stage_toolchain(settings, self.source, self.staging))
        self.assertEqual(settings['CMAKE_TOOLCHAIN_FILE'], test_cache.SOURCE_TOKEN + '/cmake/llvm22.cmake')
        self.assertFalse((self.staging / 'toolchain').exists())
        self.assertIsNone(test_cache.stage_toolchain({}, self.source, self.staging))

    def test_a_missing_wrapper_is_named_as_is(self) -> None:
        settings: dict[str, str] = {'CMAKE_TOOLCHAIN_FILE': '/gone/w.cmake'}
        self.assertIn('/gone/w.cmake', test_cache.stage_toolchain(settings, self.source, self.staging) or '')
        self.assertEqual(settings['CMAKE_TOOLCHAIN_FILE'], '/gone/w.cmake')


if __name__ == '__main__':
    unittest.main()

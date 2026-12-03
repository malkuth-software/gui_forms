"""Tests for tools/test_cache.py: staging a cross build's toolchain wrapper, and the linker by identity."""
from __future__ import annotations

import hashlib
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


CI_LLD: str = '/Users/runner/work/gui_forms/gui_forms/.toolchain/lld/4929db7/ld64.lld'


class LinkerIdentityTests(unittest.TestCase):
    """gui_forms_tests#12: the settings named gui_forms CI's pinned ld64.lld by
    its absolute path, which gui_forms_tests' runner does not have."""

    def setUp(self) -> None:
        self.directory: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.directory.name).resolve()
        self.source: Path = self.root / 'gui_forms'
        self.source.mkdir()
        self.program: Path = self.root / '.toolchain/lld/abc/ld64.lld'
        self.program.parent.mkdir(parents=True)
        self.program.write_bytes(b'patched lld')
        self.program_sha256: str = hashlib.sha256(b'patched lld').hexdigest()

    def tearDown(self) -> None:
        self.directory.cleanup()

    def write_lock(self, program_sha256: str) -> None:
        lock: Path = self.root / 'template_harness/harness/toolchain.lock'
        lock.parent.mkdir(parents=True)
        lock.write_text('schema = 1\n\n[lld]\nrepository = "malkuth-software/toolchain-cache"\n'
                        'tag = "lld-22.1.8-gf1"\nasset = "lld.tar.xz"\nsha256 = "' + 'a' * 64 + '"\n'
                        f'member = "bin/ld64.lld"\nprogram_sha256 = "{program_sha256}"\nrelease = "22.1.8"\n',
                        encoding='utf-8')

    def test_the_lld_flags_leave_the_link_settings(self) -> None:
        settings: dict[str, str] = {
            'CMAKE_EXE_LINKER_FLAGS': f'-fuse-ld=lld "--ld-path={CI_LLD}" -Wl,-adhoc_codesign -nostdlib++',
            'CMAKE_SHARED_LINKER_FLAGS': f'-fsanitize=address -fuse-ld=lld --ld-path={CI_LLD}',
            'CMAKE_MODULE_LINKER_FLAGS': '-Wl,-adhoc_codesign',
            'CMAKE_CXX_FLAGS': '-fuse-ld=lld',
        }
        self.assertEqual(test_cache.without_linker_path(settings),
                         ['CMAKE_EXE_LINKER_FLAGS', 'CMAKE_SHARED_LINKER_FLAGS'])
        self.assertEqual(settings['CMAKE_EXE_LINKER_FLAGS'], '-Wl,-adhoc_codesign -nostdlib++')
        self.assertEqual(settings['CMAKE_SHARED_LINKER_FLAGS'], '-fsanitize=address')
        self.assertEqual(settings['CMAKE_MODULE_LINKER_FLAGS'], '-Wl,-adhoc_codesign')
        self.assertEqual(settings['CMAKE_CXX_FLAGS'], '-fuse-ld=lld')
        self.assertNotIn('ld-path', test_cache.settings_text(settings))

    def test_a_flag_that_only_resembles_the_lld_flags_stays(self) -> None:
        settings: dict[str, str] = {'CMAKE_EXE_LINKER_FLAGS': '-fuse-ld=lld-link-extra -Wl,--ld-path-note'}
        self.assertEqual(test_cache.without_linker_path(settings), [])

    def test_the_pinned_linker_is_recorded_by_its_pin(self) -> None:
        self.write_lock(self.program_sha256)
        identity: dict[str, str] | None = test_cache.linker_identity(self.program.as_posix(), self.source)
        self.assertEqual(identity, {'name': 'ld64.lld', 'program_sha256': self.program_sha256,
                                    'tag': 'lld-22.1.8-gf1', 'sha256': 'a' * 64, 'release': '22.1.8'})
        self.assertNotIn(self.program.as_posix(), repr(identity))

    def test_another_linker_is_recorded_by_its_digest_only(self) -> None:
        self.write_lock('b' * 64)
        identity: dict[str, str] | None = test_cache.linker_identity(self.program.as_posix(), self.source)
        self.assertEqual(identity, {'name': 'ld64.lld', 'program_sha256': self.program_sha256})

    def test_no_linker_records_nothing(self) -> None:
        self.assertIsNone(test_cache.linker_identity('', self.source))
        self.assertIsNone(test_cache.linker_identity('/gone/ld.lld', self.source))

    def test_a_cache_file_naming_the_linker_is_reported(self) -> None:
        texts: dict[str, str] = {'settings.cmake': 'set(CMAKE_EXE_LINKER_FLAGS "-Wl,-x" CACHE STRING "")\n',
                                 'GUIFormsTestCache.cmake': f'_gf_tc_set(_gf_use_lld [==[--ld-path={CI_LLD}]==])\n'}
        self.assertEqual(test_cache.linker_path_named(CI_LLD, texts), ['GUIFormsTestCache.cmake'])
        texts['GUIFormsTestCache.cmake'] = '_gf_tc_set(x [==[/Users/runner/work/gui_forms/gui_forms/.toolchain/lld/4929db7]==])\n'
        self.assertEqual(test_cache.linker_path_named(CI_LLD, texts), ['GUIFormsTestCache.cmake'])
        self.assertEqual(test_cache.linker_path_named('', texts), [])

    def test_a_system_linker_directory_is_not_a_finding(self) -> None:
        texts: dict[str, str] = {'settings.cmake': 'set(X "/usr/lib/llvm-22/bin/clang")\n'}
        self.assertEqual(test_cache.linker_path_named('/usr/lib/llvm-22/bin/ld.lld', texts), [])


if __name__ == '__main__':
    unittest.main()

"""Tests for tools/own_runtime.py's cross toolchain wrappers and tool lookup."""
from __future__ import annotations

import os
import stat
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import own_runtime


def executable(path: Path) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text('#!/bin/sh\n', encoding='utf-8')
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return path


class CrossToolchainTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.directory.name).resolve()

    def tearDown(self) -> None:
        self.directory.cleanup()

    def test_wrapper_sets_the_tools_as_cache_entries_before_the_toolchain(self) -> None:
        tools: dict[str, Path] = {'clang': Path('/llvm/bin/clang'), 'clang++': Path('/llvm/bin/clang++'),
                                  'lld-link': Path('/lld/bin/lld-link')}
        path: Path = own_runtime.cross_toolchain(self.root / 'w.cmake', Path('/s/toolchain.cmake'), '_stx', tools)
        lines: list[str] = path.read_text(encoding='utf-8').splitlines()
        self.assertEqual(lines[0], 'set(CMAKE_SYSTEM_NAME Windows)')
        self.assertIn('set(_stx_clang "/llvm/bin/clang" CACHE FILEPATH "LLVM C driver")', lines)
        self.assertIn('set(_stx_clangxx "/llvm/bin/clang++" CACHE FILEPATH "LLVM C++ driver")', lines)
        self.assertIn('set(_stx_lld_link "/lld/bin/lld-link" CACHE FILEPATH "LLVM COFF linker")', lines)
        self.assertEqual(lines[-1], 'include("/s/toolchain.cmake")')
        self.assertNotIn('FORCE', path.read_text(encoding='utf-8'))

    def test_wrapper_leaves_out_a_tool_not_found(self) -> None:
        path: Path = own_runtime.cross_toolchain(self.root / 'w.cmake', Path('/g/t.cmake'), '_gf',
                                                 {'clang': Path('/llvm/bin/clang')})
        text: str = path.read_text(encoding='utf-8')
        self.assertIn('set(_gf_clang "/llvm/bin/clang"', text)
        self.assertNotIn('_gf_lld_link', text)

    def homebrew(self) -> tuple[Path, Path]:
        """A Homebrew prefix with llvm@23 (opt/ links to Cellar/) and lld@23 apart."""
        prefix: Path = self.root / 'homebrew'
        cellar_bin: Path = prefix / 'Cellar/llvm@23/23.1.7/bin'
        executable(cellar_bin / 'clang')
        executable(cellar_bin / 'clang++')
        (prefix / 'opt').mkdir(parents=True)
        (prefix / 'opt/llvm@23').symlink_to(prefix / 'Cellar/llvm@23/23.1.7')
        lld: Path = executable(prefix / 'Cellar/lld@23/23.1.7/bin/lld-link')
        (prefix / 'opt/lld@23').symlink_to(prefix / 'Cellar/lld@23/23.1.7')
        return prefix, lld

    def test_lld_link_found_in_the_sibling_homebrew_keg(self) -> None:
        prefix, _ = self.homebrew()
        with mock.patch.dict(os.environ, {'PATH': (prefix / 'opt/llvm@23/bin').as_posix()}):
            os.environ.pop('GUI_FORMS_LLD_LINK', None)
            tools: dict[str, Path] = own_runtime.windows_tools()
        self.assertEqual(tools['clang'], prefix / 'opt/llvm@23/bin/clang')
        self.assertEqual(tools['lld-link'], prefix / 'opt/lld@23/bin/lld-link')

    def test_lld_link_found_from_the_cellar_path(self) -> None:
        prefix, _ = self.homebrew()
        candidates: list[Path] = own_runtime.lld_link_candidates(prefix / 'Cellar/llvm@23/23.1.7/bin/clang')
        self.assertIn(prefix / 'opt/lld@23/bin/lld-link', candidates)

    def test_lld_link_beside_clang_comes_first(self) -> None:
        bin_directory: Path = self.root / 'llvm/bin'
        executable(bin_directory / 'clang')
        executable(bin_directory / 'clang++')
        lld: Path = executable(bin_directory / 'lld-link')
        executable(self.root / 'other/lld-link')
        path: str = os.pathsep.join([bin_directory.as_posix(), (self.root / 'other').as_posix()])
        with mock.patch.dict(os.environ, {'PATH': path}):
            os.environ.pop('GUI_FORMS_LLD_LINK', None)
            self.assertEqual(own_runtime.windows_tools()['lld-link'], lld)

    def test_environment_override_wins_and_path_is_last(self) -> None:
        prefix, _ = self.homebrew()
        given: Path = executable(self.root / 'mine/lld-link')
        with mock.patch.dict(os.environ, {'PATH': (prefix / 'opt/llvm@23/bin').as_posix(),
                                          'GUI_FORMS_LLD_LINK': given.as_posix()}):
            self.assertEqual(own_runtime.windows_tools()['lld-link'], given)
        bare: Path = self.root / 'bare/bin'
        executable(bare / 'clang')
        on_path: Path = executable(self.root / 'path/lld-link')
        with mock.patch.dict(os.environ, {'PATH': os.pathsep.join([bare.as_posix(), on_path.parent.as_posix()])}):
            os.environ.pop('GUI_FORMS_LLD_LINK', None)
            self.assertEqual(own_runtime.windows_tools()['lld-link'], on_path)


class CacheKeyTests(unittest.TestCase):
    """The cache key is the build stamp's digest: the STXlib commit, not stx's."""

    def test_the_key_follows_the_stxlib_commit_and_the_recipe(self) -> None:
        first: str = own_runtime.stamp_digest(own_runtime.stamp_of('a' * 40))
        self.assertEqual(first, own_runtime.stamp_digest(own_runtime.stamp_of('a' * 40)))
        self.assertNotEqual(first, own_runtime.stamp_digest(own_runtime.stamp_of('b' * 40)))
        stamp: dict[str, str] = own_runtime.stamp_of('a' * 40)
        stamp['tools/own_runtime.py'] = '0' * 64
        self.assertNotEqual(first, own_runtime.stamp_digest(stamp))

    def test_the_key_command_writes_the_github_output(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            output: Path = Path(scratch) / 'output'
            output.write_text('', encoding='utf-8')
            with mock.patch.object(own_runtime, 'stxlib_pin', return_value=('malkuth-software/stxlib', 'c' * 40)), \
                    mock.patch.dict(os.environ, {'GITHUB_OUTPUT': str(output)}), mock.patch('builtins.print'):
                own_runtime.command_key(mock.Mock(github_output=True, arch='x64'))
            expected: str = own_runtime.stamp_digest(own_runtime.stamp_of('c' * 40))
            self.assertEqual(output.read_text(encoding='utf-8'), f'key={expected}\n')



class ArchitectureTests(unittest.TestCase):
    """windows-arm64 (owner, 2026-12-05): --arch names the target of a build."""

    def test_the_stamp_names_the_architecture(self) -> None:
        x64: str = own_runtime.stamp_digest(own_runtime.stamp_of('a' * 40, 'x64'))
        arm64: str = own_runtime.stamp_digest(own_runtime.stamp_of('a' * 40, 'arm64'))
        self.assertNotEqual(x64, arm64)
        self.assertEqual(own_runtime.stamp_of('a' * 40)['arch'], 'x64')

    def test_the_cross_wrapper_names_the_processor(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            path: Path = own_runtime.cross_toolchain(Path(scratch) / 'w.cmake', Path('/g/t.cmake'), '_gf', {},
                                                     arch='arm64')
            lines: list[str] = path.read_text(encoding='utf-8').splitlines()
        self.assertEqual(lines[:2], ['set(CMAKE_SYSTEM_NAME Windows)', 'set(CMAKE_SYSTEM_PROCESSOR ARM64)'])

    def test_the_default_comes_from_the_environment(self) -> None:
        with mock.patch.dict(os.environ, {'GUI_FORMS_WINDOWS_ARCH': '', 'HARNESS_WINDOWS_ARCH': ''}):
            self.assertEqual(own_runtime.default_arch(), 'x64')
        with mock.patch.dict(os.environ, {'GUI_FORMS_WINDOWS_ARCH': '', 'HARNESS_WINDOWS_ARCH': 'arm64'}):
            self.assertEqual(own_runtime.default_arch(), 'arm64')
        with mock.patch.dict(os.environ, {'GUI_FORMS_WINDOWS_ARCH': 'ARM64', 'HARNESS_WINDOWS_ARCH': 'x64'}):
            self.assertEqual(own_runtime.default_arch(), 'arm64')
        with mock.patch.dict(os.environ, {'GUI_FORMS_WINDOWS_ARCH': 'ia64'}), self.assertRaises(SystemExit):
            own_runtime.default_arch()

    def test_the_settings_name_the_architecture(self) -> None:
        values: dict[str, str] = own_runtime.settings(Path('/o'), 'arm64')
        self.assertEqual(values['GUI_FORMS_WINDOWS_ARCH'], 'arm64')


class LinkCommandTests(unittest.TestCase):
    """TC-5's link half: a link that names Microsoft's C runtime, or lacks STXlib's, is refused."""

    def problems(self, line: str) -> list[str]:
        listing: mock.Mock = mock.Mock(stdout=line + '\n')
        with mock.patch.object(own_runtime.subprocess, 'run', return_value=listing), \
                mock.patch('builtins.print'):
            return own_runtime.check_link_commands(Path('/tree'))

    def test_an_own_runtime_link_passes(self) -> None:
        self.assertEqual(self.problems('clang++ -fuse-ld=lld a.obj -o a.exe /r/lib/stxlib_libc.lib '
                                       '/l/lib/libc++.lib /r/lib/kernel32.lib'), [])

    def test_a_link_naming_ucrtbase_is_refused(self) -> None:
        found: list[str] = self.problems('clang++ -fuse-ld=lld a.obj /r/lib/stxlib_libc.lib /l/lib/libc++.lib '
                                         '/r/lib/ucrtbase.lib')
        self.assertEqual(len(found), 1)
        self.assertIn('ucrtbase.lib', found[0])

    def test_a_link_without_the_c_library_is_refused(self) -> None:
        found: list[str] = self.problems('clang++ -fuse-ld=lld a.obj /l/lib/libc++.lib /r/lib/kernel32.lib')
        self.assertEqual(len(found), 1)
        self.assertIn('stxlib_libc.lib', found[0])

    def in_tree(self, line: str, build_ninja: str) -> list[str]:
        with tempfile.TemporaryDirectory() as folder:
            tree: Path = Path(folder)
            (tree / 'build.ninja').write_text(build_ninja, encoding='utf-8')
            listing: mock.Mock = mock.Mock(stdout=line + '\n')
            with mock.patch.object(own_runtime.subprocess, 'run', return_value=listing), \
                    mock.patch('builtins.print'):
                return own_runtime.check_link_commands(tree)

    def test_a_link_through_a_response_file_is_read_from_build_ninja(self) -> None:
        build: str = ('build app.exe: CXX_EXECUTABLE_LINKER__app_Release a.obj\n'
                      '  LINK_LIBRARIES = "C:/r/lib/stxlib_libc.lib" C:/l/lib/libc++.lib C:/r/lib/kernel32.lib\n'
                      '  LINK_PATH = -Xlinker "/LIBPATH:C$:/r/lib"\n'
                      '  RSP_FILE = CMakeFiles/app.rsp\n')
        self.assertEqual(self.in_tree('clang++ -fuse-ld=lld @CMakeFiles/app.rsp -o app.exe', build), [])

    def test_a_response_file_build_ninja_does_not_describe_is_refused(self) -> None:
        found: list[str] = self.in_tree('clang++ -fuse-ld=lld @CMakeFiles/other.rsp -o app.exe', '')
        self.assertTrue(any('CMakeFiles/other.rsp' in problem for problem in found))


if __name__ == '__main__':
    unittest.main()

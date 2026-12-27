"""sdk_cross.py: why a host cannot build a target, the inputs a route names, and what counts as generated."""
from __future__ import annotations

import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import build_sdk
import cross_runtime
import own_runtime
import sdk_cross

NOTHING: sdk_cross.Inputs = sdk_cross.Inputs(None, None, None, None, None)


class TargetTests(unittest.TestCase):
    def test_every_target_has_one_route(self) -> None:
        routes: list[str] = [*sdk_cross.LINUX_TARGETS, *sdk_cross.MACOS_TARGETS, *sdk_cross.WINDOWS_TARGETS]
        self.assertEqual(sorted(routes), sorted(build_sdk.TARGETS))

    def test_a_linux_host_or_a_mac_builds_every_target(self) -> None:
        host: str
        target: str
        for host in ('linux-x64', 'linux-arm64', 'macos-arm64'):
            for target in build_sdk.TARGETS:
                with self.subTest(host=host, target=target):
                    self.assertEqual(build_sdk.check_target(target, host), target != host)
                    self.assertTrue(build_sdk.check_target(target, host, cross=True))

    def test_a_windows_host_says_why_it_builds_no_linux_target(self) -> None:
        with self.assertRaisesRegex(ValueError, 'linux-x64 on this windows-x64 host: .*pkg-config'):
            build_sdk.check_target('linux-x64', 'windows-x64')
        self.assertTrue(build_sdk.check_target('macos-arm64', 'windows-arm64'))


class InputTests(unittest.TestCase):
    def test_every_missing_input_is_named(self) -> None:
        with self.assertRaises(ValueError) as raised:
            sdk_cross.check_inputs('linux-arm64', NOTHING)
        option: str
        for option in ('--llvm-bin', '--host-tools', '--stxlib', '--sysroot', '--runtime'):
            self.assertIn(option, str(raised.exception))

    def test_only_linux_reads_a_sysroot_and_a_given_runtime(self) -> None:
        target: str
        for target in ('macos-arm64', 'windows-x64'):
            with self.assertRaises(ValueError) as raised:
                sdk_cross.check_inputs(target, NOTHING)
            self.assertNotIn('--sysroot', str(raised.exception))
            self.assertNotIn('--runtime', str(raised.exception))


class RuntimeTests(unittest.TestCase):
    def test_a_given_runtime_is_linked_and_never_built(self) -> None:
        with tempfile.TemporaryDirectory() as directory, mock.patch.dict(os.environ), \
                mock.patch.object(own_runtime, 'run') as ran, \
                mock.patch.object(own_runtime, 'windows_tools', return_value={}):
            root: Path = Path(directory)
            target: str
            for target in (*sdk_cross.MACOS_TARGETS, *sdk_cross.WINDOWS_TARGETS):
                with self.subTest(target=target):
                    work: Path = root / target
                    runtime: Path = work / 'runtime'
                    required: Path = runtime / cross_runtime.required_file(target)
                    inputs: sdk_cross.Inputs = sdk_cross.Inputs(root, root, root, None, None, runtime)
                    with self.assertRaisesRegex(ValueError, '--target-runtime with ' + required.relative_to(runtime).as_posix()):
                        sdk_cross.check_inputs(target, inputs)
                    required.parent.mkdir(parents=True)
                    required.write_bytes(b'')
                    options: list[str] = sdk_cross.prepare(target, root, work, inputs, 1)
                    self.assertTrue(any(option.endswith(('=' + runtime.as_posix(), '=' + runtime.as_posix() + '/own-runtime'))
                                        for option in options), options)
        ran.assert_not_called()

    def test_an_installed_windows_runtime_leaves_its_build_trees_behind(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            runtime: Path = Path(directory) / 'runtime'
            name: str
            for name in ('own-runtime/lib/x.lib', 'own-runtime/CMakeCache.txt', 'libcxx/lib/libc++.lib', 'libcxx-tree/x'):
                (runtime / name).parent.mkdir(parents=True, exist_ok=True)
                (runtime / name).write_bytes(b'')
            prefix: Path = Path(directory) / 'prefix'
            cross_runtime.install('windows-x64', runtime, prefix)
            self.assertEqual(sorted(path.relative_to(prefix).as_posix() for path in prefix.rglob('*') if path.is_file()),
                             ['libcxx/lib/libc++.lib', 'own-runtime/lib/x.lib'])


class SourceArchiveTests(unittest.TestCase):
    def test_a_kept_archive_with_other_bytes_is_refused_and_not_removed(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            archive: Path = Path(directory) / 'kept.tar.xz'
            archive.write_bytes(b'not the release')
            with mock.patch.dict(os.environ, {own_runtime.LLVM_SOURCE_VARIABLE: str(archive)}), \
                    self.assertRaisesRegex(RuntimeError, 'sha256'):
                own_runtime.fetch_llvm_source(Path(directory))
            self.assertTrue(archive.is_file())

    def test_a_named_archive_that_is_missing_is_an_error_not_a_download(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.dict(os.environ, {own_runtime.LLVM_SOURCE_VARIABLE: directory + '/none'}), \
                    self.assertRaisesRegex(RuntimeError, 'is not a file'):
                own_runtime.fetch_llvm_source(Path(directory))


class GeneratedTests(unittest.TestCase):
    def test_generated_text_and_data_are_hashed_and_programs_are_not(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            tree: Path = Path(directory)
            (tree / 'generated').mkdir()
            (tree / 'CMakeFiles').mkdir()
            name: str
            for name in ('generated/form.hpp', 'generated/fonts.pack', 'tool.exe', 'CMakeFiles/x.txt', 'object.hpp'):
                (tree / name).write_text(name, encoding='utf-8')
            listing: str = '\n'.join(('generated/form.hpp: CUSTOM_COMMAND', 'generated/fonts.pack: CUSTOM_COMMAND',
                                      'tool.exe: CUSTOM_COMMAND', 'CMakeFiles/x.txt: CUSTOM_COMMAND',
                                      'object.hpp: CXX_COMPILER__x', 'generated/absent.hpp: CUSTOM_COMMAND',
                                      'all: phony'))
            found: dict[str, str] = sdk_cross.generated_outputs(tree, listing)
        self.assertEqual(list(found), ['generated/fonts.pack', 'generated/form.hpp'])

    def test_a_native_builds_record_names_its_tools(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            tree: Path = Path(directory)
            (tree / 'gui_forms_host_tools.cmake').write_text(
                '# Generated\nset(GUI_FORMS_HOST_TOOL_gui_forms_icon_tool [==[/b/a b/gui_forms_icon_tool]==])\n',
                encoding='utf-8')
            self.assertEqual(sdk_cross.recorded_tools(tree), {'gui_forms_icon_tool': Path('/b/a b/gui_forms_icon_tool')})


if __name__ == '__main__':
    unittest.main()

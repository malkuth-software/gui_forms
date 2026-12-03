"""Unit tests of tools/check_installed_prefix.py: build-tree paths and plugins in an installed prefix."""
from __future__ import annotations
from pathlib import Path
import tempfile
import unittest

import check_installed_prefix

CONFIG_PLUGIN: str = (
    'set_property(TARGET GUIForms::Core APPEND PROPERTY INTERFACE_COMPILE_OPTIONS\n'
    '    "$<${_gui_forms_clang22}:${_gui_forms_driver}-fplugin=${_gui_forms_plugin}>"\n'
    '    "$<${_gui_forms_clang22}:${_gui_forms_driver}-fplugin-arg-gui_forms_localizable-root=${_gui_forms_root}>")\n')


class CheckPrefixTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        root: Path = Path(self.directory.name).resolve()
        self.source: Path = root / 'gui_forms'
        self.build: Path = self.source / '.build' / 'native-linux-x64' / 'gui-forms'
        # Inside the build tree, as test_cache.py's staging prefix may be.
        self.prefix: Path = self.build / 'stage' / 'prefix'
        self.cmake: Path = self.prefix / 'lib' / 'cmake' / 'GUIForms'
        self.cmake.mkdir(parents=True)
        (self.prefix / 'lib' / 'cxx' / 'gui_forms').mkdir(parents=True)
        (self.prefix / 'lib' / 'pkgconfig').mkdir(parents=True)

    def tearDown(self) -> None:
        self.directory.cleanup()

    def write(self, relative: str, text: str) -> None:
        path: Path = self.prefix / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')

    def findings(self) -> list[check_installed_prefix.Finding]:
        return check_installed_prefix.check_prefix(self.prefix, self.build, self.source)

    def test_clean_prefix_passes(self) -> None:
        self.write('lib/cmake/GUIForms/GUIFormsConfig.cmake', CONFIG_PLUGIN)
        self.write('lib/cmake/GUIForms/GUIFormsTargets.cmake',
                   'set_target_properties(GUIForms::Core PROPERTIES\n'
                   '  INTERFACE_INCLUDE_DIRECTORIES "${_IMPORT_PREFIX}/include")\n')
        self.write('lib/pkgconfig/gui_forms_abi.pc', f'prefix={self.prefix.as_posix()}\nlibdir=${{prefix}}/lib\n')
        self.write('lib/cxx/gui_forms/gui_forms.cppm', 'export module gui_forms;\n')
        self.assertEqual(self.findings(), [])

    def test_exported_module_plugin_fails(self) -> None:
        # The leak of gui_forms_tests#12: the cast pass in the module's options.
        plugin: str = (self.build / 'localizable_plugin' / 'gui_forms_localizable.so').as_posix()
        self.write('lib/cmake/GUIForms/cxx-modules/target-Module-Release.cmake',
                   f'set_property(TARGET "GUIForms::Module" PROPERTY IMPORTED_CXX_MODULES_COMPILE_OPTIONS\n'
                   f'  "-fplugin={plugin};-fplugin-arg-gui_forms_casts-root=../../../gui_forms")\n')
        whats: list[str] = [finding.what for finding in self.findings()]
        self.assertIn('names the build directory', whats)
        self.assertIn('names the source directory', whats)
        self.assertTrue(any('-fplugin-arg-gui_forms_casts-root' in what for what in whats), whats)

    def test_relative_plugin_outside_config_fails(self) -> None:
        # A plugin named from the prefix is still the consumer's to choose,
        # except for the package configuration's own opt-in.
        self.write('lib/cmake/GUIForms/GUIFormsModuleTargets.cmake',
                   'set(options "-fplugin=${_IMPORT_PREFIX}/lib/gui_forms/gui_forms_localizable.so")\n')
        self.assertEqual(len(self.findings()), 1)

    def test_config_with_other_plugin_value_fails(self) -> None:
        self.write('lib/cmake/GUIForms/GUIFormsConfig.cmake', CONFIG_PLUGIN + 'set(x -fplugin=/opt/elsewhere.so)\n')
        findings: list[check_installed_prefix.Finding] = self.findings()
        self.assertEqual(len(findings), 1)
        self.assertEqual(findings[0].line, 4)

    def test_source_path_in_module_unit_fails(self) -> None:
        self.write('lib/cxx/gui_forms/gui_forms.cppm', f'#include "{self.source.as_posix()}/include/gui_forms/a.hpp"\n')
        self.assertEqual([finding.what for finding in self.findings()], ['names the source directory'])

    def test_sibling_tree_is_not_the_source(self) -> None:
        # gui_forms_tests beside gui_forms shares its leading characters only.
        self.write('lib/cmake/GUIForms/GUIFormsTargets.cmake', f'# {self.source.as_posix()}_tests/x\n')
        self.assertEqual(self.findings(), [])

    def test_other_files_are_not_scanned(self) -> None:
        self.write('lib/libgui_forms.a', f'{self.build.as_posix()} -fplugin=x\n')
        self.write('share/doc/GUIForms/notes.txt', f'{self.source.as_posix()}\n')
        self.assertEqual(self.findings(), [])

    def test_linker_by_absolute_path_fails(self) -> None:
        # gui_forms_tests#12: the pinned ld64.lld under gui_forms CI's workspace.
        self.write('lib/cmake/GUIForms/GUIFormsTargets.cmake',
                   'set_target_properties(GUIForms::Core PROPERTIES INTERFACE_LINK_OPTIONS\n'
                   '  "-fuse-ld=lld;--ld-path=/Users/runner/work/gui_forms/gui_forms/.toolchain/lld/4929/ld64.lld")\n')
        whats: list[str] = [finding.what for finding in self.findings()]
        self.assertEqual(len(whats), 1, whats)
        self.assertIn('names a linker by path', whats[0])

    def test_installed_toolchain_file_names_the_linker_by_variable(self) -> None:
        # cmake/llvm22.cmake as installed: the linker found on the consumer's machine.
        self.write('lib/cmake/GUIForms/llvm22.cmake',
                   'set(_gf_use_lld "-fuse-ld=lld \\"--ld-path=${GUI_FORMS_LLD}\\"")\n'
                   '# --ld-path names the program\n'
                   'string(REGEX MATCHALL "--ld-path=[^\\" ]+" _gf_lld_named "${_gf_lld_flags}")\n')
        self.assertEqual(self.findings(), [])

    def test_windows_linker_path_fails(self) -> None:
        self.write('lib/cmake/GUIForms/GUIFormsTargets.cmake', 'set(x "--ld-path=C:/a/b/ld.lld")\n')
        self.assertEqual(len(self.findings()), 1)

    def test_main_reports_and_fails(self) -> None:
        self.write('lib/pkgconfig/gui_forms_abi.pc', f'includedir={self.source.as_posix()}/include\n')
        self.assertEqual(check_installed_prefix.main(
            [str(self.prefix), '--build-dir', str(self.build), '--source-dir', str(self.source)]), 1)


if __name__ == '__main__':
    unittest.main()

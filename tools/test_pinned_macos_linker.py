"""GUI.Forms' macOS linker is template_harness's pinned, patched ld64.lld, wired end to end.

The pin, the download and its checks are template_harness's (harness/pinned_lld.py and its
test_pinned_lld.py); these checks hold GUI.Forms' side of it in place:
  L1  cmake/llvm.cmake runs pinned_lld.py on a macOS host outside try_compile, from the
      installed SDK's pinned_lld/ or the template_harness checkout beside this one, stops
      the configure when it fails, by default with no environment variable; refuses
      GUI_FORMS_LLD and HARNESS_LLD in the environment there, passes GUI_FORMS_LLD_OVERRIDE
      or HARNESS_LLD_OVERRIDE as --override, and no longer looks in Homebrew's lld@23 keg;
      off macOS, HARNESS_LLD in the environment names ld.lld when GUI_FORMS_LLD is not given;
  L5  the release check accepts the pinned build's vendor prefix ("gf1 LLD 23.1.7");
  L2  the SDK installs pinned_lld.py and toolchain.lock beside the toolchain file on macOS;
  L3  the macOS CI builds (on the Linux build host since 2026-12-23) install no lld@23, take the
      gf1 ld64.lld for linux-x64 through tools/macos_cross.py, and run the unwind gate
      (check_unwind_unique.py) on what they linked;
  L4  harness.lock pins a harness that has pinned_lld.py (when the harness is beside).
"""
from __future__ import annotations

from pathlib import Path
import re
import subprocess
import unittest

ROOT: Path = Path(__file__).resolve().parents[1]
TOOLCHAIN: str = (ROOT / 'cmake' / 'llvm.cmake').read_text(encoding='utf-8')
WORKFLOWS: Path = ROOT / '.github' / 'workflows'


class ToolchainTests(unittest.TestCase):
    def test_l1_macos_runs_the_pinned_linker(self) -> None:
        self.assertIn('if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT _gf_in_try_compile)', TOOLCHAIN)
        self.assertIn('"${CMAKE_CURRENT_LIST_DIR}/pinned_lld/pinned_lld.py"', TOOLCHAIN)
        self.assertIn('"${_gf_workspace}/template_harness/harness/pinned_lld.py"', TOOLCHAIN)
        self.assertIn('execute_process(COMMAND "${_gf_python}" ${_gf_pinned_lld_command}', TOOLCHAIN)
        self.assertIn('could not provide it', TOOLCHAIN)
        self.assertIn('foreach(_gf_lld_variable GUI_FORMS_LLD HARNESS_LLD)', TOOLCHAIN)
        self.assertIn('foreach(_gf_lld_variable GUI_FORMS_LLD_OVERRIDE HARNESS_LLD_OVERRIDE)', TOOLCHAIN)
        self.assertIn('list(APPEND _gf_pinned_lld_command --override "${_gf_lld_override}")', TOOLCHAIN)
        self.assertNotIn('lld@23/bin', TOOLCHAIN)

    def test_l1_the_pin_applies_by_default(self) -> None:
        # The macOS branch is entered on the host alone: no variable decides whether the pin applies.
        darwin: int = TOOLCHAIN.index('if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT _gf_in_try_compile)')
        branch: str = TOOLCHAIN[darwin:TOOLCHAIN.index('\nelseif(', darwin)]
        self.assertIn('file(TO_CMAKE_PATH "${_gf_pinned_lld_path}" GUI_FORMS_LLD)', branch)
        self.assertNotIn('ENV{GUI_FORMS_LLD})\n    file(', branch)
        self.assertIn('elseif(NOT GUI_FORMS_LLD AND NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND '
                      'DEFINED ENV{HARNESS_LLD})', TOOLCHAIN)

    def test_l5_the_release_check_takes_a_vendor_prefix(self) -> None:
        found: re.Match[str] | None = re.search(r'string\(REGEX MATCH "(LLD [^"]+)" _gf_matched '
                                                r'"\$\{_gf_lld_version_text\}"\)', TOOLCHAIN)
        self.assertIsNotNone(found)
        assert found is not None
        # CMake's regular expression, unanchored, reads the same in Python for this pattern.
        pattern: str = found.group(1).replace('\\\\', '\\')
        text: str
        for text in ('gf1 LLD 23.1.7\n', 'LLD 23.1.7 (compatible with GNU linkers)\n', 'Homebrew LLD 23.1.7\n'):
            with self.subTest(text=text):
                matched: re.Match[str] | None = re.search(pattern, text)
                self.assertIsNotNone(matched)
                assert matched is not None
                self.assertEqual(matched.group(1), '23.1.7')


class InstallTests(unittest.TestCase):
    def test_l2_the_sdk_carries_the_pin(self) -> None:
        cmake: str = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        self.assertRegex(cmake, r'install\(FILES "\$\{_gf_install_harness\}/pinned_lld\.py" '
                                r'"\$\{_gf_install_harness\}/toolchain\.lock"\s+DESTINATION '
                                r'\$\{CMAKE_INSTALL_LIBDIR\}/cmake/GUIForms/pinned_lld\)')


class WorkflowTests(unittest.TestCase):
    def test_l3_macos_jobs(self) -> None:
        name: str
        for name in ('native-platform.yml', 'release.yml'):
            with self.subTest(workflow=name):
                text: str = (WORKFLOWS / name).read_text(encoding='utf-8')
                self.assertIsNone(re.search(r'brew install[^\n]*lld@23', text))
                self.assertRegex(text, r'gui_forms/tools/macos_cross\.py prepare|\./gui_forms/\.github/actions/macos-cross')
                self.assertIn('template_harness/harness/check_unwind_unique.py', text)
        cross: str = (ROOT / 'tools' / 'macos_cross.py').read_text(encoding='utf-8')
        self.assertIn("'path', '--host', LLD_HOST", cross)
        self.assertIn("LLD_HOST: str = 'linux-x64'", cross)
        self.assertIn("'gf1 LLD 23.1.7' not in version", cross)


class LockTests(unittest.TestCase):
    def test_l4_the_pinned_harness_has_the_tool(self) -> None:
        harness: Path = ROOT.parent / 'template_harness'
        lock: str = (ROOT / 'harness.lock').read_text(encoding='utf-8')
        pinned: re.Match[str] | None = re.search(r'^commit = "([0-9a-f]{40})"', lock, re.MULTILINE)
        self.assertIsNotNone(pinned)
        if not (harness / '.git').exists():
            self.skipTest('no template_harness beside this checkout')
        assert pinned is not None
        commit: str = pinned.group(1)
        present: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', '-C', str(harness), 'cat-file', '-e', commit + '^{commit}'], capture_output=True, text=True,
            check=False)
        if present.returncode != 0:
            self.skipTest('the pinned commit is not in the harness checkout beside this one')
        listed: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', '-C', str(harness), 'cat-file', '-e', commit + ':harness/pinned_lld.py'],
            capture_output=True, text=True, check=False)
        self.assertEqual(listed.returncode, 0, 'harness.lock pins a template_harness without harness/pinned_lld.py')

if __name__ == '__main__':
    unittest.main()

"""GUI.Forms' macOS linker is template_harness's pinned, patched ld64.lld, wired end to end.

The pin, the download and its checks are template_harness's (harness/pinned_lld.py and its
test_pinned_lld.py); these checks hold GUI.Forms' side of it in place:
  L1  cmake/llvm22.cmake runs pinned_lld.py on a macOS host outside try_compile, from the
      installed SDK's pinned_lld/ or the template_harness checkout beside this one, stops
      the configure when it fails, refuses GUI_FORMS_LLD in the environment there, passes
      GUI_FORMS_LLD_OVERRIDE as --override, and no longer looks in Homebrew's lld@22 keg;
  L2  the SDK installs pinned_lld.py and toolchain.lock beside the toolchain file on macOS;
  L3  the macOS CI jobs install no lld@22, cache the linker by its SHA-256, and run the
      unwind gate (check_unwind_unique.py) on what they linked;
  L4  harness.lock pins a harness that has pinned_lld.py (when the harness is beside).
"""
from __future__ import annotations

from pathlib import Path
import re
import subprocess
import unittest

ROOT: Path = Path(__file__).resolve().parents[1]
TOOLCHAIN: str = (ROOT / 'cmake' / 'llvm22.cmake').read_text(encoding='utf-8')
WORKFLOWS: Path = ROOT / '.github' / 'workflows'


class ToolchainTests(unittest.TestCase):
    def test_l1_macos_runs_the_pinned_linker(self) -> None:
        self.assertIn('if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT _gf_in_try_compile)', TOOLCHAIN)
        self.assertIn('"${CMAKE_CURRENT_LIST_DIR}/pinned_lld/pinned_lld.py"', TOOLCHAIN)
        self.assertIn('"${_gf_workspace}/template_harness/harness/pinned_lld.py"', TOOLCHAIN)
        self.assertIn('execute_process(COMMAND "${_gf_python}" ${_gf_pinned_lld_command}', TOOLCHAIN)
        self.assertIn('could not provide it', TOOLCHAIN)
        self.assertIn('if(DEFINED ENV{GUI_FORMS_LLD})', TOOLCHAIN)
        self.assertIn('list(APPEND _gf_pinned_lld_command --override "${_gf_lld_override}")', TOOLCHAIN)
        self.assertNotIn('lld@22/bin', TOOLCHAIN)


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
                self.assertIsNone(re.search(r'brew install[^\n]*lld@22', text))
                self.assertIn('template_harness/harness/pinned_lld.py ci-outputs', text)
                self.assertIn('key: gui-pinned-lld-${{ steps.pinned-lld.outputs.sha256 }}', text)
                self.assertIn('template_harness/harness/pinned_lld.py path', text)
                self.assertIn('template_harness/harness/check_unwind_unique.py', text)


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

"""GUI.Forms' macOS builds use the macOS 15 SDK by template_harness's rule (owner ruling, 2026-12-04).

The rule, its stop and its override are template_harness's (harness/cmake/llvm-macos-sdk.cmake and
harness/test_macos_sdk.py); these checks hold GUI.Forms' side of it in place:
  S1  cmake/llvm.cmake includes the harness's module, from the installed SDK's harness/ or the
      template_harness checkout beside this one, stops when there is none, passes HARNESS_MACOS_SDK
      (cache, then environment) as the override, forces CMAKE_OSX_SYSROOT and never asks xcrun;
  S2  the SDK installs the module beside the toolchain file on macOS;
  S3  no CI job builds against an Apple SDK any more (owner ruling, 2026-12-23: the Linux build host
      builds every macOS target from STXlib's declarations; test_macos_cross.py holds that wiring), so
      no workflow names an Xcode in DEVELOPER_DIR;
  S4  harness.lock pins a harness that has the module (when the harness is beside);
  S5  the module beside this checkout picks the newest MacOSX15.x.sdk and never 26 (cmake -P).
"""
from __future__ import annotations

from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT: Path = Path(__file__).resolve().parents[1]
TOOLCHAIN: str = (ROOT / 'cmake' / 'llvm.cmake').read_text(encoding='utf-8')
WORKFLOWS: Path = ROOT / '.github' / 'workflows'
HARNESS: Path = ROOT.parent / 'template_harness'
MODULE: str = 'harness/cmake/llvm-macos-sdk.cmake'
XCODE: str = '/Applications/Xcode_16.4.app/Contents/Developer'


class ToolchainTests(unittest.TestCase):
    def test_s1_the_harness_rule_chooses_the_sdk(self) -> None:
        self.assertIn('"${CMAKE_CURRENT_LIST_DIR}/harness/llvm-macos-sdk.cmake"', TOOLCHAIN)
        self.assertIn('"${_gf_sdk_workspace}/template_harness/harness/cmake/llvm-macos-sdk.cmake"', TOOLCHAIN)
        self.assertIn('include("${_gf_sdk_module}")', TOOLCHAIN)
        self.assertIn('harness_macos_sdk(_gf_sdk "${_gf_sdk_override}" ${_gf_sdk_folders})', TOOLCHAIN)
        self.assertIn('set(_gf_sdk_override "${HARNESS_MACOS_SDK}")', TOOLCHAIN)
        self.assertIn('set(_gf_sdk_override "$ENV{HARNESS_MACOS_SDK}")', TOOLCHAIN)
        # The harness's pin when the locked harness has it (it also drops another
        # SDK's cached paths from an existing build tree), else the sysroot alone.
        self.assertIn('if(COMMAND harness_macos_sdk_pin)', TOOLCHAIN)
        self.assertRegex(TOOLCHAIN, r'harness_macos_sdk_pin\("\$\{_gf_sdk\}" "[^"]*"\)')
        self.assertRegex(TOOLCHAIN, r'set\(CMAKE_OSX_SYSROOT "\$\{_gf_sdk\}" CACHE PATH\s+"[^"]*" FORCE\)')
        self.assertIn('list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES HARNESS_MACOS_SDK)', TOOLCHAIN)
        self.assertNotIn('--show-sdk-path', TOOLCHAIN)
        self.assertIn('set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING', TOOLCHAIN)


class InstallTests(unittest.TestCase):
    def test_s2_the_sdk_carries_the_rule(self) -> None:
        cmake: str = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        self.assertRegex(cmake, r'install\(FILES "\$\{_gf_install_harness\}/cmake/llvm-macos-sdk\.cmake"\s+'
                                r'DESTINATION \$\{CMAKE_INSTALL_LIBDIR\}/cmake/GUIForms/harness\)')


class WorkflowTests(unittest.TestCase):
    def test_s3_no_ci_job_builds_against_an_apple_sdk(self) -> None:
        name: str
        for name in ('native-platform.yml', 'release.yml', 'native.yml'):
            with self.subTest(workflow=name):
                text: str = (WORKFLOWS / name).read_text(encoding='utf-8')
                self.assertNotIn('DEVELOPER_DIR: ', text)
                self.assertNotIn(XCODE, text)
                self.assertNotIn('xcrun --sdk macosx', text)


class LockTests(unittest.TestCase):
    def test_s4_the_pinned_harness_has_the_rule(self) -> None:
        lock: str = (ROOT / 'harness.lock').read_text(encoding='utf-8')
        pinned: re.Match[str] | None = re.search(r'^commit = "([0-9a-f]{40})"', lock, re.MULTILINE)
        self.assertIsNotNone(pinned)
        if not (HARNESS / '.git').exists():
            self.skipTest('no template_harness beside this checkout')
        assert pinned is not None
        commit: str = pinned.group(1)
        present: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', '-C', str(HARNESS), 'cat-file', '-e', commit + '^{commit}'], capture_output=True, text=True,
            check=False)
        if present.returncode != 0:
            self.skipTest('the pinned commit is not in the harness checkout beside this one')
        listed: subprocess.CompletedProcess[str] = subprocess.run(
            ['git', '-C', str(HARNESS), 'cat-file', '-e', commit + ':' + MODULE], capture_output=True, text=True,
            check=False)
        self.assertEqual(listed.returncode, 0, 'harness.lock pins a template_harness without ' + MODULE)


class RuleTests(unittest.TestCase):
    def test_s5_newest_15_never_26(self) -> None:
        module: Path = HARNESS / MODULE
        if not module.is_file() or shutil.which('cmake') is None:
            self.skipTest('no ' + MODULE + ' beside this checkout, or no cmake')
        with tempfile.TemporaryDirectory() as directory:
            folder: Path = Path(directory)
            name: str
            for name in ('MacOSX15.sdk', 'MacOSX15.2.sdk', 'MacOSX15.5.sdk', 'MacOSX26.2.sdk', 'MacOSX.sdk'):
                (folder / name).mkdir()
            script: Path = folder / 'pick.cmake'
            script.write_text('include("' + module.as_posix() + '")\nharness_macos_sdk(found "" "'
                              + folder.as_posix() + '")\nmessage(STATUS "picked ${found}")\n', encoding='utf-8')
            completed: subprocess.CompletedProcess[str] = subprocess.run(['cmake', '-P', str(script)],
                                                                         capture_output=True, text=True, check=False)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertIn('picked ' + (folder / 'MacOSX15.5.sdk').as_posix(), completed.stdout)


if __name__ == '__main__':
    unittest.main()

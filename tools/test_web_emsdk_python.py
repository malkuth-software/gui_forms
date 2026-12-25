#!/usr/bin/env python3
"""Every emcc a web build starts is given its Python by full path.

Emscripten makes EMSDK_PYTHON absolute against each emcc's working directory
(tools/config.py), so a bare or relative value names a file in the build
folder, and the nested emcc that fills an empty system-library cache fails.
Two guards keep that from happening, and each test here runs one of them and
then a copy without it (the negative control), which must fail the same check:

- tools/web_ci.sh resolves a bare name through PATH and a relative path
  against the working directory, before any step runs emcc;
- cmake/emscripten.cmake refuses a relative value with the reason.

The web_ci.sh test gives it a stand-in emsdk whose emcc records the
EMSDK_PYTHON it was started with. The toolchain test configures an empty
project against a stand-in emsdk. Neither needs Emscripten; the toolchain
test needs CMake.

    python3 -B -m unittest discover -s tools -p test_web_emsdk_python.py
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
SOURCE = TOOLS.parent
WEB_CI = TOOLS / "web_ci.sh"
TOOLCHAIN = SOURCE / "cmake" / "emscripten.cmake"


def pinned_version() -> str:
    match = re.search(r'set\(GUI_FORMS_EMSDK_VERSION "([0-9.]+)"', TOOLCHAIN.read_text())
    assert match, "cmake/emscripten.cmake names no GUI_FORMS_EMSDK_VERSION"
    return match.group(1)


def stand_in_emsdk(root: Path) -> tuple[Path, Path]:
    """An emsdk of the pinned version whose emcc writes $EMSDK_PYTHON to a file."""
    emsdk = root / "emsdk"
    emscripten = emsdk / "upstream" / "emscripten"
    emscripten.mkdir(parents=True)
    (emscripten / "emscripten-version.txt").write_text(f'"{pinned_version()}"\n')
    record = root / "emcc-python.txt"
    emcc = emscripten / "emcc"
    emcc.write_text(f'#!/bin/sh\nprintf "%s" "$EMSDK_PYTHON" > "{record}"\nexit 1\n')
    emcc.chmod(0o755)
    return emsdk, record


def without_resolution(script: str) -> str:
    """web_ci.sh with its EMSDK_PYTHON block removed."""
    pattern = re.compile(r'^if \[ -n "\$\{EMSDK_PYTHON:-\}" \]; then\n.*?^fi\n', re.S | re.M)
    stripped, count = pattern.subn("", script)
    assert count == 1, "web_ci.sh no longer holds the EMSDK_PYTHON block this test removes"
    return stripped


class WebCiResolvesPython(unittest.TestCase):
    def run_web_step(self, script: Path, python: str) -> str:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            emsdk, record = stand_in_emsdk(root)
            (root / "tools").mkdir()
            copy = root / "tools" / "web_ci.sh"
            shutil.copy(script, copy)
            (root / "cmake").mkdir()
            shutil.copy(TOOLCHAIN, root / "cmake" / "emscripten.cmake")
            build = root / "build"
            build.mkdir()
            environment = dict(os.environ, EMSDK_PYTHON=python)
            environment.pop("EM_CACHE", None)
            # The step stops at its first emcc (the stand-in fails); what
            # matters is what that emcc was given.
            subprocess.run(["sh", str(copy), "web", str(emsdk), str(build), str(build)],
                           cwd=build, env=environment, capture_output=True, text=True, check=False)
            self.assertTrue(record.exists(), "the web step never started emcc")
            return record.read_text()

    def test_bare_name_reaches_emcc_as_full_path(self) -> None:
        given = self.run_web_step(WEB_CI, "python3")
        self.assertTrue(os.path.isabs(given), given)
        self.assertTrue(os.access(given, os.X_OK), given)

    def test_negative_control_without_resolution(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            stripped = Path(directory) / "web_ci.sh"
            stripped.write_text(without_resolution(WEB_CI.read_text()))
            given = self.run_web_step(stripped, "python3")
        self.assertFalse(os.path.isabs(given), "without the block a bare name must reach emcc as given")


@unittest.skipUnless(shutil.which("cmake"), "needs CMake")
class ToolchainRefusesRelativePython(unittest.TestCase):
    def configure(self, toolchain_text: str, python: str) -> subprocess.CompletedProcess[str]:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            emsdk, _ = stand_in_emsdk(root)
            toolchain = root / "emscripten.cmake"
            toolchain.write_text(toolchain_text)
            project = root / "project"
            project.mkdir()
            (project / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.25)\nproject(probe NONE)\n")
            environment = dict(os.environ, EMSDK_PYTHON=python)
            return subprocess.run(
                ["cmake", "-S", str(project), "-B", str(root / "build"),
                 f"-DCMAKE_TOOLCHAIN_FILE={toolchain}", f"-DGUI_FORMS_EMSDK={emsdk}"],
                env=environment, capture_output=True, text=True, check=False)

    def test_relative_value_is_refused_with_its_reason(self) -> None:
        result = self.configure(TOOLCHAIN.read_text(), "python3")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("give its full path", result.stderr)

    def test_full_path_passes_the_check(self) -> None:
        result = self.configure(TOOLCHAIN.read_text(), "/usr/bin/python3")
        self.assertNotIn("give its full path", result.stderr)

    def test_negative_control_without_the_check(self) -> None:
        text = TOOLCHAIN.read_text()
        pattern = re.compile(r'^if\(DEFINED ENV\{EMSDK_PYTHON\}.*?^endif\(\)\n', re.S | re.M)
        stripped, count = pattern.subn("", text)
        self.assertEqual(count, 1, "cmake/emscripten.cmake no longer holds the check this test removes")
        result = self.configure(stripped, "python3")
        self.assertNotIn("give its full path", result.stderr)


if __name__ == "__main__":
    unittest.main()

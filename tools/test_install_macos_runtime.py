#!/usr/bin/env python3
"""Tests for tools/install_macos_runtime.sh: the pinned macOS runtime, else a build, never both."""
from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT: Path = Path(__file__).resolve().parent / 'install_macos_runtime.sh'
WORKFLOWS: Path = Path(__file__).resolve().parents[1] / '.github' / 'workflows'
STUB: str = '''import os, sys
from pathlib import Path
Path(os.environ['STUB_LOG']).open('a').write(Path(sys.argv[0]).name + ' ' + ' '.join(sys.argv[1:]) + '\\n')
sys.exit(int(os.environ.get('STUB_STATUS', '0')) if 'pinned' in sys.argv[0] else 0)
'''


class InstallMacosRuntimeTests(unittest.TestCase):
    def run_script(self, workspace: Path, status: int, with_pin_tool: bool = True) -> tuple[int, list[str]]:
        harness: Path = workspace / 'template_harness' / 'harness'
        harness.mkdir(parents=True, exist_ok=True)
        (harness / 'build_macos_runtimes.py').write_text(STUB, encoding='utf-8')
        if with_pin_tool:
            (harness / 'pinned_runtime.py').write_text(STUB, encoding='utf-8')
        log: Path = workspace / 'log.txt'
        log.write_text('', encoding='utf-8')
        completed: subprocess.CompletedProcess[str] = subprocess.run(
            ['sh', str(SCRIPT), str(workspace / '.build/toolchain/llvm-23.1.7-macos14'), str(workspace / 'work')],
            cwd=workspace, capture_output=True, text=True,
            env={**os.environ, 'PYTHON': sys.executable, 'STUB_LOG': str(log), 'STUB_STATUS': str(status)})
        calls: list[str] = [line.split(' ', 1)[0] for line in log.read_text(encoding='utf-8').splitlines()]
        return completed.returncode, calls

    def test_a_pinned_runtime_is_installed_and_not_built(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            status, calls = self.run_script(Path(scratch), 0)
            self.assertEqual((status, calls), (0, ['pinned_runtime.py']))

    def test_an_unpinned_runtime_is_built(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            status, calls = self.run_script(Path(scratch), 3)
            self.assertEqual((status, calls), (0, ['pinned_runtime.py', 'build_macos_runtimes.py']))

    def test_a_pin_that_fails_is_not_replaced_by_a_build(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            status, calls = self.run_script(Path(scratch), 1)
            self.assertEqual((status, calls), (1, ['pinned_runtime.py']))

    def test_an_older_harness_builds_and_a_present_runtime_is_kept(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            status, calls = self.run_script(Path(scratch), 0, with_pin_tool=False)
            self.assertEqual((status, calls), (0, ['build_macos_runtimes.py']))
            prefix: Path = Path(scratch) / '.build/toolchain/llvm-23.1.7-macos14'
            prefix.mkdir(parents=True)
            (prefix / 'runtime-manifest.json').write_text('{}', encoding='utf-8')
            self.assertEqual(self.run_script(Path(scratch), 0), (0, []))

    def test_no_workflow_builds_the_mac_built_runtime(self) -> None:
        """CI's macOS runtime is STXlib's, built from its declarations on the Linux build host
        (tools/macos_cross.py prepare; owner ruling, 2026-12-23); this script serves a Mac by hand."""
        name: str
        for name in ('native-platform.yml', 'release.yml', 'native.yml'):
            text: str = (WORKFLOWS / name).read_text(encoding='utf-8')
            self.assertNotIn('build_macos_runtimes.py --work', text, name)
            self.assertNotIn('install_macos_runtime.sh', text, name)


if __name__ == '__main__':
    unittest.main()

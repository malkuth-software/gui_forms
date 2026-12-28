#!/usr/bin/env python3
"""The macOS build on the Linux build host (owner ruling, 2026-12-23: the NUC builds every macOS
target, GitHub's Macs only run what it built; tools/macos_cross.py).

  X1  no job on a Mac runner compiles: each one names /usr/bin/false for CC and CXX and runs no
      cmake, ninja, ci_build.py or compiler install; every job that builds macos-arm64 runs on the
      Linux build host;
  X2  the cross build links only with the gf1 ld64.lld for linux-x64: another linker stops it;
  X3  GUI_FORMS_MACOS_TARGET makes a build a macOS one (host, label, STXlib's toolchain file) and
      only on Linux, with every setting tools/macos_cross.py prepare writes;
  X4  the Mac job names only paths under the fixed root, packs paths relative to the workspace,
      and packs a bundled program with its whole bundle.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

HERE: Path = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import macos_cross  # noqa: E402
import toolkit_configure  # noqa: E402

WORKFLOWS: Path = HERE.parent / '.github' / 'workflows'
COMPILING: re.Pattern[str] = re.compile(r'cmake --build|cmake -S|ninja |ci_build\.py|brew install|'
                                        r'install_macos_runtime|pinned_toolchain\.py')


def jobs_of(text: str) -> dict[str, str]:
    """Each job of a workflow by its key: its text up to the next job."""
    body: str = text.split('\njobs:\n', 1)[1]
    starts: list[re.Match[str]] = list(re.finditer(r'^  ([A-Za-z0-9_-]+):\s*$', body, re.MULTILINE))
    result: dict[str, str] = {}
    for index, start in enumerate(starts):
        end: int = starts[index + 1].start() if index + 1 < len(starts) else len(body)
        result[start.group(1)] = body[start.start():end]
    return result


class MacJobsCompileNothingTests(unittest.TestCase):
    def test_x1_no_mac_job_compiles(self) -> None:
        found: int = 0
        path: Path
        for path in sorted(WORKFLOWS.glob('*.yml')):
            for name, job in jobs_of(path.read_text(encoding='utf-8')).items():
                runs_on: re.Match[str] | None = re.search(r'^    runs-on:\s*(.+)$', job, re.MULTILINE)
                # A Mac runner's label (macos-15), not the platform name macos-arm64 that
                # routes a job to the Linux build host.
                if runs_on is None or re.search(r'macos-\d', runs_on.group(1)) is None:
                    continue
                found += 1
                with self.subTest(workflow=path.name, job=name):
                    self.assertRegex(job, r'\n      CC: /usr/bin/false\n')
                    self.assertRegex(job, r'\n      CXX: /usr/bin/false\n')
                    self.assertIsNone(COMPILING.search(job), COMPILING.search(job))
        self.assertGreater(found, 0, 'no job runs what the Linux build host built on a Mac')

    def test_x1_macos_builds_run_on_the_linux_build_host(self) -> None:
        platform: str = (WORKFLOWS / 'native-platform.yml').read_text(encoding='utf-8')
        self.assertIn("(inputs.runner == 'ubuntu-24.04' || inputs.platform == 'macos-arm64')", platform)
        release: str = (WORKFLOWS / 'release.yml').read_text(encoding='utf-8')
        self.assertIn('{"runner": os.environ["MACOS_BUILD_RUNNER"], "platform": "macos-arm64"', release)
        native: dict[str, str] = jobs_of((WORKFLOWS / 'native.yml').read_text(encoding='utf-8'))
        self.assertIn('vars.LINUX_X64_RUNNER', native['deployment-shards-macos-arm64'])
        self.assertIn('needs.native-macos-arm64.outputs.mac-job', native['macos-run-arm64'])


class LinkerTests(unittest.TestCase):
    def test_x2_only_the_gf1_linker(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            program: Path = Path(scratch) / 'ld64.lld'
            program.write_text('', encoding='utf-8')
            reports: dict[str, bool] = {'LLD 23.1.7 (compatible with GNU linkers)': False,
                                        'gf1 LLD 23.1.7 (compatible with GNU linkers)': True}
            for report, accepted in reports.items():
                answers: list[mock.Mock] = [mock.Mock(stdout=str(program) + '\n'), mock.Mock(stdout=report)]
                with self.subTest(report=report), mock.patch('macos_cross.subprocess.run', side_effect=answers) as run:
                    if accepted:
                        self.assertEqual(macos_cross.pinned_lld(), program)
                    else:
                        with self.assertRaises(SystemExit):
                            macos_cross.pinned_lld()
                    self.assertIn('--host', run.call_args_list[0].args[0])
                    self.assertIn('linux-x64', run.call_args_list[0].args[0])


class TargetTests(unittest.TestCase):
    SETTINGS: dict[str, str] = {'GUI_FORMS_MACOS_TARGET': 'arm64', 'STXLIB_SOURCE': '/s',
                                'STXMAC_RUNTIMES_PREFIX': '/r', 'STXMAC_LLVM_BIN': '/b'}

    def test_x3_the_target_names_the_host(self) -> None:
        self.assertEqual(toolkit_configure.host_name(self.SETTINGS), 'macos')
        self.assertEqual(toolkit_configure.host_label(self.SETTINGS), 'macos-arm64')
        with self.assertRaises(RuntimeError):
            toolkit_configure.macos_target({'GUI_FORMS_MACOS_TARGET': 'x64'})

    def test_x3_the_toolchain_is_stxlibs_with_every_setting(self) -> None:
        with mock.patch.dict(os.environ, self.SETTINGS, clear=False), \
                mock.patch('toolkit_configure.platform.system', return_value='Linux'):
            options: list[str] = toolkit_configure.toolchain_options(Path('/g'))
            self.assertIn('-DCMAKE_TOOLCHAIN_FILE=/s/cmake/macos-from-linux.cmake', options)
            self.assertIn('-DSTXMAC_RUNTIMES_PREFIX=/r', options)
            self.assertIn('-DSTXMAC_LLVM_BIN=/b', options)
            name: str
            for name in toolkit_configure.MACOS_CROSS_SETTINGS:
                with self.subTest(unset=name), mock.patch.dict(os.environ, {name: ''}):
                    with self.assertRaises(RuntimeError):
                        toolkit_configure.toolchain_options(Path('/g'))
        with mock.patch.dict(os.environ, self.SETTINGS, clear=False), \
                mock.patch('toolkit_configure.platform.system', return_value='Darwin'):
            with self.assertRaises(RuntimeError):
                toolkit_configure.toolchain_options(Path('/g'))


class MacJobTests(unittest.TestCase):
    def test_x4_paths_under_the_fixed_root(self) -> None:
        import ci_build
        with tempfile.TemporaryDirectory() as scratch:
            workspace: Path = Path(scratch).resolve()
            build: Path = workspace / '.build/native-macos-arm64'
            toolkit: Path = build / 'gui-forms'
            sdk: Path = build / 'gui-forms-sdk'
            examples: Path = build / 'installed-reference-examples'
            probe: Path = build / 'subdirectory-consumer/subdirectory_consumer_probe'
            program: Path = toolkit / 'demo/Demo.app/Contents/MacOS/Demo'
            for path in (toolkit / 'gui_forms_allocator_probe', toolkit / 'gui_forms_allocator_probe_control',
                         program, probe):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('', encoding='utf-8')
            (toolkit / 'demonstrators.txt').write_text(str(program) + '\n', encoding='utf-8')
            job: Path = workspace / '.ci/mac-job'
            with mock.patch.object(ci_build, 'ROOT', workspace), \
                    mock.patch.dict(os.environ, {'GUI_FORMS_MACOS_TARGET': 'arm64'}):
                ci_build.write_mac_job(job, build, toolkit, sdk, examples, probe, build / 'installed-gate')
            steps: list[dict[str, object]] = json.loads((job / 'job.json').read_text(encoding='utf-8'))['steps']
            root: str = macos_cross.ROOT_LINK.as_posix()
            for step in steps:
                for part in step['argv']:  # type: ignore[union-attr]
                    text: str = str(part)
                    if text.startswith('/'):
                        with self.subTest(step=step['name'], path=text):
                            self.assertTrue(text.startswith(root + '/'), text)
            packed: list[str] = (job / 'pack.txt').read_text(encoding='utf-8').split()
            self.assertIn('.build/native-macos-arm64/gui-forms/demo/Demo.app', packed)
            self.assertIn('.build/native-macos-arm64/installed-gate', packed)
            self.assertIn('gate tier', [step['name'] for step in steps])
            self.assertTrue(all(not entry.startswith('/') for entry in packed))


if __name__ == '__main__':
    unittest.main()

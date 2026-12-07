#!/usr/bin/env python3
"""Tests for tools/ci_compile_shard.py: the shards of the build-time tools' objects."""
from __future__ import annotations
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import ci_compile_shard

WORKFLOWS: Path = Path(__file__).resolve().parents[1] / '.github' / 'workflows'
COMMANDS: str = (
    "/usr/bin/ccache /usr/bin/clang++ -DX=1 -I../src -O3 -MD -MT CMakeFiles/gui_forms_core.dir/src/a.cpp.o "
    "-MF CMakeFiles/gui_forms_core.dir/src/a.cpp.o.d -o CMakeFiles/gui_forms_core.dir/src/a.cpp.o -c ../src/a.cpp\n"
    "/usr/bin/ccache /usr/bin/clang++ -O3 -o CMakeFiles/gui_forms_controls.dir/src/b.cpp.o -c ../src/b.cpp\n"
    "/usr/bin/ccache /usr/bin/clang++ -O3 -o 'CMakeFiles/gui_forms_controls.dir/src/c d.cpp.o' -c '../src/c d.cpp'\n"
    "cd /tree && /usr/bin/cmake -E make_directory generated/bundled_fonts\n"
    "/usr/bin/llvm-ar qc libgui_forms_core.a CMakeFiles/gui_forms_core.dir/src/a.cpp.o\n"
    "/usr/bin/clang++ -O3 CMakeFiles/gui_forms_form_compiler.dir/tools/main.cpp.o -o gui_forms_form_compiler "
    "libgui_forms_controls.a libgui_forms_core.a\n"
    "/usr/bin/ccache /usr/bin/clang++ -O3 -o CMakeFiles/gui_forms_form_compiler.dir/tools/main.cpp.o -c main.cpp\n"
    "clang-cl /nologo -o CMakeFiles/win.dir/w.cpp.obj -c w.cpp\n"
    "echo 'unbalanced\n")


class ShardTests(unittest.TestCase):
    def test_a_shard_is_k_of_n(self) -> None:
        self.assertEqual(ci_compile_shard.parse_shard('1/2'), (1, 2))
        self.assertEqual(ci_compile_shard.parse_shard('3/3'), (3, 3))
        text: str
        for text in ('0/2', '3/2', '1/0', '1', '1/2/3', 'a/b', '-1/2', ''):
            with self.assertRaises(ValueError, msg=text):
                ci_compile_shard.parse_shard(text)

    def test_the_objects_are_the_compile_outputs_only(self) -> None:
        self.assertEqual(ci_compile_shard.command_objects(COMMANDS), [
            'CMakeFiles/gui_forms_controls.dir/src/b.cpp.o',
            'CMakeFiles/gui_forms_controls.dir/src/c d.cpp.o',
            'CMakeFiles/gui_forms_core.dir/src/a.cpp.o',
            'CMakeFiles/gui_forms_form_compiler.dir/tools/main.cpp.o',
            'CMakeFiles/win.dir/w.cpp.obj'])

    def test_the_shards_cover_every_object_once_and_evenly(self) -> None:
        objects: list[str] = ['o' + str(number).zfill(3) + '.o' for number in range(101)]
        count: int
        for count in (1, 2, 3, 7):
            seen: list[str] = []
            sizes: list[int] = []
            index: int
            for index in range(1, count + 1):
                shard: list[str] = ci_compile_shard.shard_objects(list(reversed(objects)), index, count)
                seen.extend(shard)
                sizes.append(len(shard))
            self.assertEqual(sorted(seen), objects, count)
            self.assertLessEqual(max(sizes) - min(sizes), 1, count)
        self.assertEqual(ci_compile_shard.shard_objects([], 1, 2), [])

    def test_only_the_targets_the_tree_defines_are_asked_for(self) -> None:
        listing: str = ('gui_forms_form_compiler: phony\nCMakeFiles/x.dir/a.cpp.o: CXX_COMPILER__x_Release\n'
                        'all: phony\n')
        self.assertEqual(ci_compile_shard.defined_targets(listing),
                         {'gui_forms_form_compiler', 'CMakeFiles/x.dir/a.cpp.o', 'all'})
        calls: list[list[str]] = []

        def ninja(command: list[str], **keywords: object) -> str:
            calls.append(command)
            if command[3:5] == ['-t', 'targets']:
                return listing
            return COMMANDS

        built: list[list[str]] = []

        def run(command: list[str], **keywords: object) -> mock.Mock:
            built.append(command)
            return mock.Mock(returncode=0)

        with mock.patch.object(ci_compile_shard.subprocess, 'check_output', side_effect=ninja), \
                mock.patch.object(ci_compile_shard.subprocess, 'run', side_effect=run), \
                mock.patch('sys.stdout'):
            status: int = ci_compile_shard.compile_shard(Path('tree'), 2, 2, 3)
        self.assertEqual(status, 0)
        self.assertEqual(calls[1], ['ninja', '-C', 'tree', '-t', 'commands', 'gui_forms_form_compiler'])
        self.assertEqual(built, [['ninja', '-C', 'tree', '-k', '0', '-j', '3',
                                  'CMakeFiles/gui_forms_controls.dir/src/c d.cpp.o',
                                  'CMakeFiles/gui_forms_form_compiler.dir/tools/main.cpp.o']])

    def test_a_tree_without_the_tools_compiles_nothing_and_passes(self) -> None:
        with mock.patch.object(ci_compile_shard.subprocess, 'check_output', return_value='all: phony\n'), \
                mock.patch.object(ci_compile_shard.subprocess, 'run') as run, mock.patch('sys.stdout'):
            self.assertEqual(ci_compile_shard.compile_shard(Path('tree'), 1, 2, 4), 0)
        run.assert_not_called()

    def test_the_command_line_refuses_a_bad_shard(self) -> None:
        arguments: list[str]
        for arguments in (['--build-dir', 'x', '--shard', '3/2'], ['--build-dir', 'x', '--shard', '1/2', '--jobs', '0']):
            with mock.patch('sys.stderr'), self.assertRaises(SystemExit):
                ci_compile_shard.main(arguments)


def job_text(workflow: str, name: str) -> str:
    """The text of the job `name` under `jobs:` (two-space indented ids)."""
    start: int = workflow.index('\n  ' + name + ':\n')
    following: re.Match[str] | None = re.compile(r'^  [A-Za-z0-9_-]+:\s*$', re.MULTILINE).search(workflow, start + 2)
    end: int = following.start() if following is not None else len(workflow)
    return workflow[start:end]


class ShardWiringTests(unittest.TestCase):
    """The shards compile what the build job would: the same compiler setup and cache keys.

    A shard whose compile commands differ from the build job's in one flag
    leaves only misses, silently; these pin the copies to their originals."""

    def setUp(self) -> None:
        self.shards: str = job_text((WORKFLOWS / 'native.yml').read_text(encoding='utf-8'), 'compile-shards-linux-x64')
        self.build: str = job_text((WORKFLOWS / 'native-platform.yml').read_text(encoding='utf-8'), 'build')

    def test_the_compiler_environment_is_the_build_jobs(self) -> None:
        name: str
        for name in ('OBJCXX', 'CC', 'CXX', 'CMAKE_C_COMPILER_LAUNCHER', 'CMAKE_CXX_COMPILER_LAUNCHER',
                     'CMAKE_OBJCXX_COMPILER_LAUNCHER'):
            line: re.Pattern[str] = re.compile(r'^\s+' + name + r':\s*(\S+)\s*$', re.MULTILINE)
            shard_value: re.Match[str] | None = line.search(self.shards)
            build_value: re.Match[str] | None = line.search(self.build)
            self.assertIsNotNone(shard_value, name)
            self.assertIsNotNone(build_value, name)
            self.assertEqual(shard_value.group(1), build_value.group(1), name)

    def test_the_compiler_cache_settings_are_the_build_jobs(self) -> None:
        setting: str
        for setting in ('CCACHE_COMPILERCHECK=content', 'CCACHE_SLOPPINESS=pch_defines,time_macros,locale'):
            self.assertIn(setting, self.shards)
            self.assertIn(setting, self.build)

    def test_the_stx_package_key_is_the_build_jobs_outside_windows(self) -> None:
        inputs: re.Pattern[str] = re.compile(r"\|\| hashFiles\(([^)]*)\) }}")
        build_inputs: re.Match[str] | None = inputs.search(self.build)
        self.assertIsNotNone(build_inputs)
        self.assertIn('key: gui-stx-package-v1-linux-x64-${{ steps.compiler.outputs.identity }}-${{ hashFiles('
                      + build_inputs.group(1) + ') }}', self.shards)

    def test_the_shards_build_with_the_build_jobs_driver_and_hand_over_their_caches(self) -> None:
        self.assertIn('python gui_forms/tools/ci_build.py --jobs 4 --compile-shard', self.shards)
        self.assertIn('xvfb-run -a -s "-screen 0 1280x1024x24 -noreset" python gui_forms/tools/ci_build.py --jobs 4 ',
                      self.build)
        self.assertIn('name: gui-forms-shard-objects-linux-x64-${{ matrix.shard }}', self.shards)
        self.assertIn('pattern: gui-forms-shard-objects-${{ inputs.platform }}-*', self.build)
        self.assertIn('continue-on-error: true', self.shards)


class DeploymentShardWiringTests(unittest.TestCase):
    """The macOS deployment shards compile what release.yml's deployment job would."""

    def setUp(self) -> None:
        self.shards: str = job_text((WORKFLOWS / 'native.yml').read_text(encoding='utf-8'),
                                    'deployment-shards-macos-arm64')
        deployment: str = job_text((WORKFLOWS / 'release.yml').read_text(encoding='utf-8'), 'deployment')
        # The deployment job is a matrix job; the shards are its macOS entry.
        self.deployment: str = deployment.replace('${{ matrix.platform }}', 'macos-arm64')

    def test_the_compiler_environment_is_the_deployment_jobs(self) -> None:
        name: str
        for name in ('BUILD_DIR', 'OBJCXX', 'CC', 'CXX', 'CMAKE_C_COMPILER_LAUNCHER', 'CMAKE_CXX_COMPILER_LAUNCHER',
                     'CMAKE_OBJCXX_COMPILER_LAUNCHER'):
            line: re.Pattern[str] = re.compile(r'^\s+' + name + r':\s*(\S+)\s*$', re.MULTILINE)
            shard_value: re.Match[str] | None = line.search(self.shards)
            deployment_value: re.Match[str] | None = line.search(self.deployment)
            self.assertIsNotNone(shard_value, name)
            self.assertIsNotNone(deployment_value, name)
            self.assertEqual(shard_value.group(1), deployment_value.group(1), name)

    def test_the_compiler_cache_settings_are_the_deployment_jobs(self) -> None:
        setting: str
        for setting in ('CCACHE_COMPILERCHECK=content', 'CCACHE_SLOPPINESS=pch_defines,time_macros,locale',
                        'CCACHE_MAXSIZE=500M', 'run: python gui_forms/tools/compiler_identity.py',
                        'brew install cmake ninja ccache llvm@23'):
            self.assertIn(setting, self.shards)
            self.assertIn(setting, self.deployment)

    def test_the_keys_are_the_deployment_jobs(self) -> None:
        package: re.Match[str] | None = re.search(r'key: (gui-stx-package-v1-macos-arm64-.* }})\s*$',
                                                  self.deployment, re.MULTILINE)
        self.assertIsNotNone(package)
        self.assertEqual(self.shards.count('key: ' + package.group(1)), 2)
        family: str = 'gui-deployment-objects-v1-macos-arm64-${{ steps.compiler.outputs.identity }}-'
        self.assertIn('\n            ' + family + '\n', self.deployment)
        self.assertEqual(self.shards.count('\n            ' + family + '\n'), 2)
        self.assertIn('lookup-only: true', self.shards)

    def test_both_configure_with_the_shared_script_and_hand_over_the_caches(self) -> None:
        self.assertIn('run: bash gui_forms/tools/configure_deployment.sh "${{ matrix.host }}"', self.deployment)
        self.assertIn('run: bash gui_forms/tools/configure_deployment.sh MACOS', self.shards)
        self.assertNotIn('cmake -S gui_forms', self.deployment)
        self.assertIn('name: gui-forms-deployment-shard-objects-macos-arm64-${{ matrix.shard }}', self.shards)
        self.assertIn('pattern: gui-forms-deployment-shard-objects-macos-arm64-*', self.deployment)
        self.assertIn('continue-on-error: true', self.shards)
        self.assertIn("if: steps.cold.outputs.cold == 'true'", self.shards)


class DeploymentShardSaveTests(unittest.TestCase):
    """A pull request whose deployment shards compiled keeps its own objects.

    The shards compile only on a cold cache and hand their objects to the
    deployment job, which then hits; so its "mostly missed" measure never
    saved the pull request's entry, and gui_forms #501's macOS shards
    compiled again on every push (2fc2eccf9: 655 hits, 212 misses, no save)."""

    def test_the_pull_request_save_follows_the_shards_too(self) -> None:
        deployment: str = job_text((WORKFLOWS / 'release.yml').read_text(encoding='utf-8'), 'deployment')
        self.assertIn("id: shard-objects", deployment)
        self.assertIn('echo "added=$added" >> "$GITHUB_OUTPUT"', deployment)
        condition: str = ("github.event_name == 'pull_request' && (steps.hits.outputs.mostly-missed == 'true' || "
                          "(steps.shard-objects.outputs.added != '' && steps.shard-objects.outputs.added != '0'))")
        self.assertEqual(deployment.count(condition), 2)
        self.assertIn('-pr${{ github.event.pull_request.number }}-${{ github.sha }}', deployment)


class WindowsDeploymentShardWiringTests(unittest.TestCase):
    """The Windows deployment shards compile what release.yml's deployment job would."""

    def setUp(self) -> None:
        native: str = (WORKFLOWS / 'native.yml').read_text(encoding='utf-8')
        self.shards: str = job_text(native, 'deployment-shards-windows-x64')
        self.caller: str = job_text(native, 'deployment-windows-x64')
        deployment: str = job_text((WORKFLOWS / 'release.yml').read_text(encoding='utf-8'), 'deployment')
        self.deployment: str = deployment.replace('${{ matrix.platform }}', 'windows-x64')

    def test_the_compiler_environment_is_the_deployment_jobs(self) -> None:
        name: str
        for name in ('BUILD_DIR', 'OBJCXX', 'CC', 'CXX', 'CMAKE_C_COMPILER_LAUNCHER', 'CMAKE_CXX_COMPILER_LAUNCHER',
                     'CMAKE_OBJCXX_COMPILER_LAUNCHER'):
            line: re.Pattern[str] = re.compile(r'^\s+' + name + r':\s*(\S+)\s*$', re.MULTILINE)
            shard_value: re.Match[str] | None = line.search(self.shards)
            deployment_value: re.Match[str] | None = line.search(self.deployment)
            self.assertIsNotNone(shard_value, name)
            self.assertIsNotNone(deployment_value, name)
            self.assertEqual(shard_value.group(1), deployment_value.group(1), name)
        self.assertIn("{\"runner\": \"windows-2022\", \"platform\": \"windows-x64\", \"host\": \"WINDOWS\", "
                      "\"shell\": \"msys2 {0}\"}", (WORKFLOWS / 'release.yml').read_text(encoding='utf-8'))
        self.assertIn('runs-on: windows-2022', self.shards)
        self.assertIn('shell: msys2 {0}', self.shards)

    def test_the_toolchain_and_compiler_cache_settings_are_the_deployment_jobs(self) -> None:
        setting: str
        for setting in ('CCACHE_COMPILERCHECK=content', 'CCACHE_SLOPPINESS=pch_defines,time_macros,locale',
                        'CCACHE_MAXSIZE=500M', 'cache_dir="$(cygpath -m "$cache_dir")"',
                        'cache_base="$(cygpath -m "$cache_base")"',
                        'run: python gui_forms/tools/compiler_identity.py',
                        'run: \'"$TOOLCHAIN_PYTHON" gui_forms/tools/windows_toolchain.py restore\'',
                        "python-version: '3.14'", 'msystem: CLANG64',
                        'install: ${{ steps.toolchain.outputs.packages }}',
                        'run: python gui_forms/tools/own_runtime.py build --out .ci/own-runtime --jobs 4 --github-env'):
            self.assertIn(setting, self.shards)
            self.assertIn(setting, self.deployment)

    def test_the_keys_are_the_deployment_jobs(self) -> None:
        key: str
        prefix: str
        for prefix in ('gui-stx-package-v1-windows-x64-', 'gui-own-runtime-v1-'):
            found: re.Match[str] | None = re.search(r'key: (' + re.escape(prefix) + r'.* }})\s*$',
                                                    self.deployment, re.MULTILINE)
            self.assertIsNotNone(found, prefix)
            key = 'key: ' + found.group(1)
            self.assertGreaterEqual(self.shards.count(key), 1, prefix)
        family: str = 'gui-deployment-objects-v1-windows-x64-${{ steps.compiler.outputs.identity }}-'
        self.assertIn('\n            ' + family + '\n', self.deployment)
        self.assertEqual(self.shards.count('\n            ' + family + '\n'), 2)
        self.assertIn('lookup-only: true', self.shards)

    def test_both_configure_with_the_shared_script_and_hand_over_the_caches(self) -> None:
        self.assertIn('run: bash gui_forms/tools/configure_deployment.sh WINDOWS', self.shards)
        self.assertIn('name: gui-forms-deployment-shard-objects-windows-x64-${{ matrix.shard }}', self.shards)
        self.assertIn('pattern: gui-forms-deployment-shard-objects-windows-x64-*', self.deployment)
        self.assertIn('continue-on-error: true', self.shards)
        self.assertIn("if: steps.cold.outputs.cold == 'true'", self.shards)
        self.assertIn('deployment-shards-windows-x64]', self.caller)
        self.assertIn("shard_caches: ${{ github.event_name == 'pull_request' }}", self.caller)
        self.assertIn('!cancelled()', self.caller)


class ShardTimeoutTests(unittest.TestCase):
    """A slow shard's compile step ends before its job does, so the packing still runs."""

    def test_every_shard_compile_step_stops_before_its_job(self) -> None:
        native: str = (WORKFLOWS / 'native.yml').read_text(encoding='utf-8')
        name: str
        for name in ('compile-shards-linux-x64', 'deployment-shards-macos-arm64', 'deployment-shards-windows-x64'):
            job: str = job_text(native, name)
            job_limit: re.Match[str] | None = re.search(r'^    timeout-minutes: (\d+)$', job, re.MULTILINE)
            step: re.Match[str] | None = re.search(
                r"- name: Compile this shard of the build-time tools' objects\n(?:        .*\n)*?"
                r'        timeout-minutes: (\d+)\n', job)
            self.assertIsNotNone(job_limit, name)
            self.assertIsNotNone(step, name)
            self.assertLessEqual(int(step.group(1)) + 10, int(job_limit.group(1)), name)
            self.assertIn("if: ${{ !cancelled()", job.split("Pack the shard's compiler cache", 1)[1][:200], name)


class ConfigureDeploymentTests(unittest.TestCase):
    """tools/configure_deployment.sh passes the deployment options, with the host's switches."""

    def configure(self, host: str) -> tuple[int, str]:
        bash: str | None = shutil.which('bash')
        if bash is None:
            self.skipTest('no bash on PATH')
        with tempfile.TemporaryDirectory() as directory:
            root: Path = Path(directory)
            tools: Path = root / 'bin'
            tools.mkdir()
            record: Path = root / 'cmake-arguments.txt'
            (tools / 'cmake').write_text('#!/bin/sh\nprintf \'%s\\n\' "$@" > "' + record.as_posix() + '"\n',
                                         encoding='utf-8')
            (tools / 'python').write_text('#!/bin/sh\necho -DCMAKE_TOOLCHAIN_FILE=toolchain.cmake\n', encoding='utf-8')
            os.chmod(tools / 'cmake', 0o755)
            os.chmod(tools / 'python', 0o755)
            environment: dict[str, str] = dict(os.environ)
            environment['PATH'] = str(tools) + os.pathsep + environment.get('PATH', '')
            environment['BUILD_DIR'] = 'tree'
            script: Path = Path(__file__).resolve().parent / 'configure_deployment.sh'
            completed: subprocess.CompletedProcess[str] = subprocess.run(
                [bash, str(script), host], cwd=root, env=environment, capture_output=True, text=True,
                encoding='utf-8', check=False)
            arguments: str = record.read_text(encoding='utf-8') if record.is_file() else ''
        return completed.returncode, arguments

    def test_the_deployment_options_and_the_host_switches(self) -> None:
        status: int
        arguments: str
        status, arguments = self.configure('MACOS')
        self.assertEqual(status, 0)
        lines: list[str] = arguments.splitlines()
        expected: str
        for expected in ('-DGUI_FORMS_REFERENCE_ARITHMETIC=OFF', '-DGUI_FORMS_TEST_CACHE=ON',
                         '-DCMAKE_POSITION_INDEPENDENT_CODE=ON', '-DGUI_FORMS_ENABLE_SKIA=ON',
                         '-DGUI_FORMS_ENABLE_MACOS_HOST=ON', '-DGUI_FORMS_ENABLE_WINDOWS_HOST=OFF',
                         '-DGUI_FORMS_ENABLE_LINUX_HOST=OFF', '-DCMAKE_TOOLCHAIN_FILE=toolchain.cmake',
                         '-DGUI_FORMS_AUDIO_VORBIS_BACKEND=stx'):
            self.assertIn(expected, lines)
        self.assertEqual(lines[lines.index('-B') + 1], 'tree')
        status, arguments = self.configure('LINUX')
        self.assertIn('-DGUI_FORMS_ENABLE_LINUX_HOST=ON', arguments.splitlines())
        self.assertNotEqual(self.configure('BEOS')[0], 0)


if __name__ == '__main__':
    sys.exit(unittest.main())

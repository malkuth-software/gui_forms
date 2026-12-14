"""Unit tests of GUI.Forms' own parts of ci_build.py (no build is run).

The product-independent steps it imports (sanitizer options, configure
records) are tested with them in template_harness
(harness/test_ci_build_steps.py)."""
from __future__ import annotations
import io
import json
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

import ci_build
import ci_build_steps


CHECKOUT: Path = Path(__file__).resolve().parents[1]
FIRST_PARTY_DIRECTORIES: tuple[str, ...] = ('include', 'src', 'demo', 'examples', 'lab')
SOURCE_SUFFIXES: tuple[str, ...] = ('.c', '.cc', '.cpp', '.h', '.hpp', '.inc', '.m', '.mm')


def is_module_rule(pattern: str) -> bool:
    """Whether a suppression names a library (a path or a library file) rather than a function."""
    return (pattern.startswith('/') or '.so' in pattern or pattern.endswith('.dylib')
            or '.framework' in pattern)


def function_rules(suppressions: str) -> list[str]:
    """The function-name patterns among a LeakSanitizer suppression file's leak: rules."""
    rules: list[str] = []
    line: str
    for line in suppressions.splitlines():
        stripped: str = line.strip()
        if not stripped.startswith('leak:'):
            continue
        pattern: str = stripped[len('leak:'):]
        if not is_module_rule(pattern):
            rules.append(pattern)
    return rules


def rule_expression(pattern: str) -> re.Pattern[str]:
    """LeakSanitizer matches a pattern anywhere in a frame's name, with * as a wildcard."""
    pieces: list[str] = []
    piece: str
    for piece in pattern.split('*'):
        pieces.append(re.escape(piece))
    return re.compile('.*'.join(pieces))


class CheckoutFileTests(unittest.TestCase):
    """The GUI.Forms file the shared steps read: the sanitizer job."""

    def test_the_sanitizer_job_sets_the_variable_this_tool_reads(self) -> None:
        workflow: str = (CHECKOUT / '.github/workflows/native.yml').read_text(encoding='utf-8')
        self.assertIn(ci_build.DEBUG_INFO_VARIABLE + '=$mode', workflow)
        self.assertIn('gui-sanitize-v1-${{ steps.debug-info.outputs.mode }}-', workflow)


class LeakSuppressionTests(unittest.TestCase):
    def test_no_function_rule_can_match_a_first_party_frame(self) -> None:
        # A rule suppresses a leak when it matches any frame of the allocation
        # stack, so a system function pattern that also occurs in first-party
        # source would hide our leaks there (house style section 1: never
        # suppress a GUI.Forms leak). Comments count too: the check is textual.
        suppressions: str = (CHECKOUT / 'tools/sanitizer/lsan.supp').read_text(encoding='utf-8')
        rules: list[str] = function_rules(suppressions)
        self.assertTrue(rules)
        expressions: list[tuple[str, re.Pattern[str]]] = []
        rule: str
        for rule in rules:
            expressions.append((rule, rule_expression(rule)))
        collisions: list[str] = []
        directory: str
        for directory in FIRST_PARTY_DIRECTORIES:
            source: Path
            for source in sorted((CHECKOUT / directory).rglob('*')):
                if source.suffix not in SOURCE_SUFFIXES or not source.is_file():
                    continue
                text: str = source.read_text(encoding='utf-8', errors='replace')
                expression: tuple[str, re.Pattern[str]]
                for expression in expressions:
                    if expression[1].search(text) is not None:
                        collisions.append(f'{source.relative_to(CHECKOUT)}: {expression[0]}')
        self.assertEqual(collisions, [])

    def test_module_and_function_rules_are_told_apart(self) -> None:
        lines: list[str] = ['# note', 'leak:libX11.so', 'leak:/ColorSync.framework/',
                            'leak:/libxpc.dylib', 'leak:fetch_cache', 'leak:-[NSThread init]']
        rules: list[str] = function_rules('\n'.join(lines))
        self.assertEqual(rules, ['fetch_cache', '-[NSThread init]'])
        self.assertIsNotNone(rule_expression('CA::Transaction::create').search('x CA::Transaction::create y'))
        self.assertIsNotNone(rule_expression('a*b').search('xa1by'))



class BuildRecordTests(unittest.TestCase):
    """The record beside the tree says what a call built (tools/stack_frames.py reads it)."""

    def test_a_call_that_fails_leaves_no_earlier_record(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            tree: Path = build / 'gui-forms-sanitize'
            ci_build.write_build_record(tree, ci_build.BUILT_EVERYTHING, 'an earlier run')
            with mock.patch.object(ci_build, 'prepare_host'), \
                    mock.patch.object(ci_build, 'sanitizer_options', return_value=([], {})), \
                    mock.patch.object(ci_build, 'configure_tree', side_effect=RuntimeError('configure failed')):
                with self.assertRaises(RuntimeError):
                    ci_build.build_toolkit('linux', build, build / 'sdk', 1, sanitize=True)
            self.assertFalse(ci_build.build_record_path(tree).exists())


def recorder_of_builds(commands: list[list[str]]):
    """A stand-in for ci_build.build_logged that records the build it would
    run as the same `cmake --build` command, so the tests see builds and
    other commands in one list."""

    def record_build(toolkit: Path, sanitize: bool, *arguments: object) -> None:
        commands.append(['cmake', '--build', str(toolkit), *[str(argument) for argument in arguments]])

    return record_build


class InstallOnlyTests(unittest.TestCase):
    """The tree is built, installed and smoke-checked; the test cache is packed
    unless --install-only. No test of the toolkit runs here (gui_forms_tests)."""

    def commands_of(self, install_only: bool, test_cache: Path | None, defer_gates: bool = False) -> list[list[str]]:
        commands: list[list[str]] = []

        def record(*arguments: object, **keywords: object) -> None:
            commands.append([str(argument) for argument in arguments])

        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            with mock.patch.object(ci_build, 'run', side_effect=record), \
                    mock.patch.object(ci_build, 'build_logged', side_effect=recorder_of_builds(commands)), \
                    mock.patch.object(ci_build, 'configure_tree'), \
                    mock.patch.object(ci_build, 'prepare_host'), \
                    mock.patch.object(ci_build, 'check_installed_notices'), \
                    mock.patch.object(ci_build, 'check_windows_sdk_imports'):
                ci_build.build_toolkit('linux', build, build / 'sdk', 1, install_only=install_only,
                                       test_cache=test_cache, platform_label='linux-x64', defer_gates=defer_gates)
            toolkit: str = str(build / 'gui-forms')
            self.assertIn(['cmake', '--install', toolkit], commands)
        return commands

    def packs(self, commands: list[list[str]]) -> list[list[str]]:
        found: list[list[str]] = []
        command: list[str]
        for command in commands:
            if len(command) > 3 and command[2].endswith('test_cache.py') and command[3] == 'pack':
                found.append(command)
        return found

    def test_the_installed_prefix_is_checked_for_build_tree_paths(self) -> None:
        commands: list[list[str]] = self.commands_of(False, Path('cache'))
        checks: list[int] = [index for index, command in enumerate(commands)
                             if len(command) > 2 and command[2].endswith('check_installed_prefix.py')]
        self.assertEqual(len(checks), 1)
        check: list[str] = commands[checks[0]]
        self.assertTrue(check[3].endswith('sdk'))
        self.assertEqual(Path(check[check.index('--build-dir') + 1]).name, 'gui-forms')
        self.assertEqual(Path(check[check.index('--source-dir') + 1]).name, 'gui_forms')
        installs: list[int] = [index for index, command in enumerate(commands) if command[:2] == ['cmake', '--install']]
        self.assertLess(installs[0], checks[0])

    def test_no_toolkit_test_runs_and_the_examples_do(self) -> None:
        commands: list[list[str]] = self.commands_of(False, Path('cache'))
        ctests: list[list[str]] = []
        command: list[str]
        for command in commands:
            if command[:1] == ['ctest']:
                ctests.append(command)
        self.assertEqual(len(ctests), 1)
        self.assertTrue(ctests[0][2].endswith('installed-reference-examples'))

    def test_the_cert_tidy_gate_runs_on_the_plain_linux_x64_tree_in_ci(self) -> None:
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'push'}):
            self.assertTrue(ci_build.cert_tidy_wanted('linux', False, 'linux-x64'))
            self.assertFalse(ci_build.cert_tidy_wanted('linux', True, 'linux-x64'))
            self.assertFalse(ci_build.cert_tidy_wanted('linux', False, 'linux-arm64'))
            self.assertFalse(ci_build.cert_tidy_wanted('macos', False, 'macos-arm64'))
            commands: list[list[str]] = self.commands_of(False, Path('cache'))
        gates: list[list[str]] = [command for command in commands
                                  if len(command) > 2 and command[2].endswith('check_cert_tidy.py')]
        self.assertEqual(len(gates), 1)
        self.assertIn('--build', gates[0])
        self.assertNotIn('--changed-from', gates[0])
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_ACTIONS': ''}):
            self.assertFalse(ci_build.cert_tidy_wanted('linux', False, 'linux-x64'))

    def test_a_pull_request_tidies_only_the_units_it_changes(self) -> None:
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'pull_request'}):
            commands: list[list[str]] = self.commands_of(False, Path('cache'))
        gates: list[list[str]] = [command for command in commands
                                  if len(command) > 2 and command[2].endswith('check_cert_tidy.py')]
        self.assertEqual(len(gates), 1)
        self.assertEqual(gates[0][gates[0].index('--changed-from') + 1], 'HEAD^1')
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_EVENT_NAME': 'push'}):
            self.assertEqual(ci_build.cert_tidy_base(), '')

    def test_the_analyzer_gate_follows_the_cert_gate_narrowed_except_daily(self) -> None:
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'push'}):
            commands: list[list[str]] = self.commands_of(False, Path('cache'))
        names: list[str] = [Path(command[2]).name for command in commands
                            if len(command) > 2 and command[2].endswith(('check_cert_tidy.py', 'check_analyzer.py'))]
        self.assertEqual(names, ['check_cert_tidy.py', 'check_analyzer.py'])
        gates: list[list[str]] = [command for command in commands
                                  if len(command) > 2 and command[2].endswith('check_analyzer.py')]
        self.assertEqual(gates[0][gates[0].index('--changed-from') + 1], 'HEAD^1')
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_EVENT_NAME': 'schedule'}):
            self.assertEqual(ci_build.analyzer_base(), '')
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_EVENT_NAME': 'merge_group'}):
            self.assertEqual(ci_build.analyzer_base(), 'HEAD^1')

    def test_deferred_gates_leave_the_build_and_run_over_the_unpacked_tree(self) -> None:
        gate_names: tuple[str, ...] = ('check_cert_tidy.py', 'check_analyzer.py', 'stxc_passes.py')
        with mock.patch.dict(ci_build.os.environ, {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'pull_request'}):
            commands: list[list[str]] = self.commands_of(False, Path('cache'), defer_gates=True)
            self.assertEqual([command for command in commands
                              if len(command) > 2 and command[2].endswith(gate_names)], [])
            self.assertEqual(len(self.packs(commands)), 1)
            gates: list[list[str]] = []

            def record(*arguments: object, **keywords: object) -> None:
                gates.append([str(argument) for argument in arguments])

            with tempfile.TemporaryDirectory() as scratch:
                build: Path = Path(scratch)
                with self.assertRaises(SystemExit):
                    ci_build.gates_only('linux', build, 2, 'linux-x64')
                toolkit: Path = build / 'gui-forms'
                toolkit.mkdir()
                (toolkit / 'compile_commands.json').write_text('[]', encoding='utf-8')
                (toolkit / '.ninja_deps').write_bytes(b'')
                with self.assertRaises(SystemExit):
                    ci_build.gates_only('macos', build, 2, 'macos-arm64')
                with mock.patch.object(ci_build, 'run', side_effect=record):
                    ci_build.gates_only('linux', build, 2, 'linux-x64')
        names: list[str] = [Path(command[2]).name for command in gates
                            if len(command) > 2 and command[2].endswith(gate_names)]
        self.assertEqual(names, ['check_cert_tidy.py', 'check_analyzer.py', 'stxc_passes.py', 'stxc_passes.py'])
        tidy: list[str] = next(command for command in gates if command[2].endswith('check_cert_tidy.py'))
        self.assertEqual(tidy[tidy.index('--changed-from') + 1], 'HEAD^1')

    def test_the_gate_options_refuse_the_other_trees(self) -> None:
        options: list[str]
        for options in (['--gates-only', '--sanitize'], ['--gates-only', '--test-cache', 'x'],
                        ['--gates-only', '--defer-gates'], ['--defer-gates', '--high-integrity']):
            with mock.patch.object(sys, 'argv', ['ci_build.py', *options]), mock.patch('sys.stderr'):
                with self.assertRaises(SystemExit):
                    ci_build.main()

    def test_the_test_cache_is_packed_unless_install_only(self) -> None:
        packed: list[list[str]] = self.packs(self.commands_of(False, Path('cache')))
        self.assertEqual(len(packed), 1)
        self.assertIn('linux-x64', packed[0])
        self.assertEqual(self.packs(self.commands_of(True, Path('cache'))), [])
        self.assertEqual(self.packs(self.commands_of(False, None)), [])

    def test_a_compile_shard_configures_the_same_tree_and_only_compiles_its_share(self) -> None:
        commands: list[list[str]] = []
        configures: list[list[str]] = []

        def record(*arguments: object, **keywords: object) -> None:
            commands.append([str(argument) for argument in arguments])

        def configure(toolkit: Path, command: list[str]) -> None:
            configures.append(command)

        shards: list[tuple[Path, int, int, int]] = []

        def compile_shard(toolkit: Path, index: int, count: int, jobs: int) -> int:
            shards.append((toolkit, index, count, jobs))
            return 0

        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            with mock.patch.object(ci_build, 'run', side_effect=record), \
                    mock.patch.object(ci_build, 'build_logged', side_effect=recorder_of_builds(commands)), \
                    mock.patch.object(ci_build, 'configure_tree', side_effect=configure), \
                    mock.patch.object(ci_build, 'prepare_host'), \
                    mock.patch.object(ci_build, 'check_installed_notices'), \
                    mock.patch.object(ci_build, 'check_windows_sdk_imports'), \
                    mock.patch.object(ci_build, 'compile_shard_objects', side_effect=compile_shard):
                ci_build.build_toolkit('linux', build, build / 'sdk', 3, platform_label='linux-x64',
                                       defer_gates=True)
                whole: list[str] = configures[-1]
                ci_build.build_toolkit('linux', build, build / 'sdk', 3, platform_label='linux-x64',
                                       compile_shard=(2, 2))
                self.assertEqual(configures[-1], whole)
                self.assertEqual(shards, [(build / 'gui-forms', 2, 2, 3)])
                commands.clear()
                with self.assertRaises(SystemExit):
                    with mock.patch.object(ci_build, 'compile_shard_objects', return_value=1):
                        ci_build.build_toolkit('linux', build, build / 'sdk', 3, platform_label='linux-x64',
                                               compile_shard=(1, 2))
        self.assertEqual([command for command in commands if command[:2] == ['cmake', '--install']], [])
        self.assertEqual(self.packs(commands), [])

    def test_a_compile_shard_takes_only_jobs(self) -> None:
        options: list[str]
        for options in (['--compile-shard', '1/2', '--test-cache', 'x'], ['--compile-shard', '1/2', '--sanitize'],
                        ['--compile-shard', '1/2', '--defer-gates'], ['--compile-shard', '3/2'],
                        ['--compile-shard', '1/2', '--gates-only']):
            with mock.patch.object(sys, 'argv', ['ci_build.py', *options]), mock.patch('sys.stderr'):
                with self.assertRaises(SystemExit):
                    ci_build.main()

    def test_a_cross_build_compiles_the_whole_tree_and_runs_nothing(self) -> None:
        """--compile-only (native.yml's windows-arm64 cross job): the plain tree is configured with the
        host tools' folders and built whole; nothing it built runs, installs or packs."""
        commands: list[list[str]] = []
        configures: list[list[str]] = []

        def record(*arguments: object, **keywords: object) -> None:
            commands.append([str(argument) for argument in arguments])

        def configure(toolkit: Path, command: list[str]) -> None:
            configures.append(command)

        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            with mock.patch.object(ci_build, 'run', side_effect=record), \
                    mock.patch.object(ci_build, 'build_logged', side_effect=recorder_of_builds(commands)), \
                    mock.patch.object(ci_build, 'configure_tree', side_effect=configure), \
                    mock.patch.object(ci_build, 'prepare_host'), \
                    mock.patch.object(ci_build, 'check_allocator_probes') as probes, \
                    mock.patch.object(ci_build, 'check_installed_notices'), \
                    mock.patch.object(ci_build, 'check_windows_sdk_imports'):
                ci_build.build_toolkit('windows', build, build / 'sdk', 2, platform_label='windows-arm64',
                                       test_cache=None, compile_only=True, host_tools='C:/a;C:/b')
            probes.assert_not_called()
        self.assertIn('-DGUI_FORMS_HOST_TOOLS_DIR=C:/a;C:/b', configures[-1])
        self.assertEqual([command for command in commands if command[:2] == ['cmake', '--install']], [])
        self.assertEqual([command for command in commands if command[:1] == ['ctest']], [])
        self.assertEqual(self.packs(commands), [])
        self.assertTrue(any(command[:1] == ['cmake'] and '--build' in command for command in commands))

    def test_without_host_tools_no_host_tools_option_is_given(self) -> None:
        configures: list[list[str]] = []

        def configure(toolkit: Path, command: list[str]) -> None:
            configures.append(command)

        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            with mock.patch.object(ci_build, 'run'), \
                    mock.patch.object(ci_build, 'build_logged'), \
                    mock.patch.object(ci_build, 'configure_tree', side_effect=configure), \
                    mock.patch.object(ci_build, 'prepare_host'), \
                    mock.patch.object(ci_build, 'check_installed_notices'), \
                    mock.patch.object(ci_build, 'check_windows_sdk_imports'):
                ci_build.build_toolkit('linux', build, build / 'sdk', 1, platform_label='linux-x64')
        self.assertFalse([option for option in configures[-1] if option.startswith('-DGUI_FORMS_HOST_TOOLS_DIR')])

    def test_compile_only_takes_no_packing_or_other_tree(self) -> None:
        options: list[str]
        for options in (['--compile-only', '--test-cache', 'x'], ['--compile-only', '--sanitize'],
                        ['--compile-only', '--install-only'], ['--compile-only', '--gates-only'],
                        ['--compile-only', '--compile-shard', '1/2'], ['--compile-only', '--high-integrity'],
                        ['--host-tools', 'x', '--gates-only']):
            with mock.patch.object(sys, 'argv', ['ci_build.py', *options]), mock.patch('sys.stderr'):
                with self.assertRaises(SystemExit):
                    ci_build.main()

    def test_install_only_packs_nothing(self) -> None:
        option: list[str]
        for option in (['--sanitize'], ['--test-cache', 'x']):
            with mock.patch.object(sys, 'argv', ['ci_build.py', '--install-only', *option]), \
                    mock.patch('sys.stderr'):
                with self.assertRaises(SystemExit):
                    ci_build.main()


class KeepGoingBuildTests(unittest.TestCase):
    """A build keeps going past a failed command (ninja -k 0) and a failed
    one ends with its distinct error lines, so one CI run reports every
    compile error (#483: one miss per run before)."""

    def test_a_failed_build_keeps_going_and_lists_each_error_once(self) -> None:
        output: str = ('[1/3] Building a.cpp\n'
                       'src/a.cpp:3:1: error: one\n'
                       'src/a.cpp:3:1: error: one\n'
                       'src/b.cpp:9:2: error: two\n'
                       'ninja: build stopped: cannot make progress due to previous errors.\n')
        commands: list[list[str]] = []

        class FailedBuild:
            def __init__(self, command: list[str], **unused: object) -> None:
                commands.append(command)
                self.stdout = io.StringIO(output)

            def wait(self) -> int:
                return 1

        printed: io.StringIO = io.StringIO()
        with tempfile.TemporaryDirectory() as scratch:
            with mock.patch.object(ci_build.subprocess, 'Popen', FailedBuild), \
                    mock.patch.object(sys, 'stdout', printed):
                with self.assertRaises(ci_build.subprocess.CalledProcessError):
                    ci_build.build_logged(Path(scratch), False, '--parallel', '4')
        self.assertEqual(commands[0][-3:], ['--', '-k', '0'])
        summary: str = printed.getvalue().split('build failed: ')[1]
        self.assertTrue(summary.startswith('2 distinct error lines'))
        self.assertEqual(summary.count('src/a.cpp:3:1: error: one'), 1)
        self.assertIn('src/b.cpp:9:2: error: two', summary)

    def test_a_logged_build_records_its_clock_even_when_it_fails(self) -> None:
        class FailedBuild:
            def __init__(self, command: list[str], **unused: object) -> None:
                self.stdout = io.StringIO('[1/1] Building CXX object a.cpp.obj\nsrc/a.cpp:1:1: error: one\n')

            def wait(self) -> int:
                return 1

        printed: io.StringIO = io.StringIO()
        with tempfile.TemporaryDirectory() as scratch:
            with mock.patch.object(ci_build.subprocess, 'Popen', FailedBuild), \
                    mock.patch.object(sys, 'stdout', printed):
                with self.assertRaises(ci_build.subprocess.CalledProcessError):
                    ci_build.build_logged(Path(scratch), False, '--parallel', '4')
            clock: dict = json.loads((Path(scratch) / ci_build.BUILD_CLOCK_NAME).read_text(encoding='utf-8'))
        self.assertGreater(clock['started_ms'], 1700000000000)
        self.assertGreaterEqual(clock['finished_ms'], clock['started_ms'])



class StxcPassesTests(unittest.TestCase):
    """The STXC passes' clang gates run once per CI run: the plain Linux x64 tree."""

    def test_only_the_plain_linux_x64_tree_in_ci_runs_the_gates(self) -> None:
        with mock.patch.dict('os.environ', {'GITHUB_ACTIONS': 'true'}):
            self.assertTrue(ci_build.stxc_passes_wanted('linux', False, 'linux-x64'))
            self.assertFalse(ci_build.stxc_passes_wanted('linux', True, 'linux-x64'))
            self.assertFalse(ci_build.stxc_passes_wanted('linux', False, 'linux-arm64'))
            self.assertFalse(ci_build.stxc_passes_wanted('macos', False, 'macos-arm64'))
        with mock.patch.dict('os.environ', {'GITHUB_ACTIONS': ''}):
            self.assertFalse(ci_build.stxc_passes_wanted('linux', False, 'linux-x64'))

    def test_a_pull_request_checks_only_what_it_can_affect(self) -> None:
        calls: list[tuple[object, ...]] = []
        with mock.patch.dict('os.environ', {'GITHUB_EVENT_NAME': 'pull_request'}), \
                mock.patch.object(ci_build, 'run', side_effect=lambda *arguments: calls.append(arguments)):
            ci_build.check_stxc_passes(Path('/build/gui-forms'), 8)
        self.assertEqual(calls[0][2:4], (ci_build.ROOT / 'gui_forms/tools/stxc_passes/stxc_passes.py', 'build-tool'))
        self.assertEqual(calls[1][3:], ('check', '--build', Path('/build/gui-forms'), '--jobs', 8,
                                        '--changed-from', 'HEAD^1'))


class RunPackTests(unittest.TestCase):
    """A cross build's run pack carries every path its run reads (run_inputs is
    the one list both sides use), lands at the same workspace paths, and runs
    only on its own platform and revision."""

    def make_tree(self, root: Path) -> tuple[Path, Path]:
        build: Path = root / '.build/native-linux-arm64'
        toolkit: Path = build / 'gui-forms'
        relative: str
        for relative in ('gui_forms_allocator_probe', 'gui_forms_allocator_probe_control', 'libgui_forms_abi.so.1',
                         'stx-package/lib/libstx_x.so', 'demo/gallery', 'CMakeFiles/skip.so', 'demo/gallery.o'):
            path: Path = toolkit / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(relative)
        (toolkit / 'demonstrators.txt').write_text(str(toolkit / 'demo/gallery') + '\n')
        examples: Path = build / 'installed-reference-examples'
        (examples / 'CMakeFiles').mkdir(parents=True)
        (examples / 'CTestTestfile.cmake').write_text('add_test(a a)')
        (examples / 'hello').write_text('x')
        (examples / 'hello.o').write_text('o')
        (build / 'gui-forms-sdk/lib').mkdir(parents=True)
        (build / 'gui-forms-sdk/lib/libgui_forms_abi.so').write_text('x')
        (build / 'subdirectory-consumer').mkdir(parents=True)
        (build / 'subdirectory-consumer/subdirectory_consumer_probe').write_text('x')
        return build, toolkit

    def test_every_run_input_lands_at_its_workspace_path(self) -> None:
        with tempfile.TemporaryDirectory() as producer_dir, tempfile.TemporaryDirectory() as consumer_dir:
            producer: Path = Path(producer_dir).resolve()
            consumer: Path = Path(consumer_dir).resolve()
            build: Path
            toolkit: Path
            build, toolkit = self.make_tree(producer)
            pack: Path = producer / 'pack.tar.gz'
            with mock.patch.object(ci_build, 'ROOT', producer), \
                    mock.patch.object(ci_build, 'checkout_revision', return_value='abc'), \
                    mock.patch('builtins.print'):
                ci_build.write_run_pack(build, toolkit, 'linux-arm64', pack)
                names: list[str] = [ci_build.relative_to_root(path) for path in ci_build.run_inputs(build, toolkit)]
            self.assertIn('.build/native-linux-arm64/gui-forms/stx-package/lib/libstx_x.so', names)
            self.assertNotIn('.build/native-linux-arm64/gui-forms/CMakeFiles/skip.so', names)
            with mock.patch.object(ci_build, 'ROOT', consumer), \
                    mock.patch.object(ci_build, 'checkout_revision', return_value='abc'), \
                    mock.patch.object(ci_build, 'check_allocator_probes') as probes, \
                    mock.patch.object(ci_build, 'run_examples') as examples, \
                    mock.patch.object(ci_build, 'run') as ran, mock.patch('builtins.print'):
                ci_build.run_packed(pack, 'linux', 'linux-arm64')
            self.assertEqual((probes.call_count, examples.call_count, ran.call_count), (1, 1, 1))
            name: str
            for name in names:
                self.assertTrue((consumer / name).exists(), name)
            self.assertFalse((consumer / '.build/native-linux-arm64/installed-reference-examples/hello.o').exists())

    def test_a_pack_runs_only_on_its_platform_and_revision(self) -> None:
        with tempfile.TemporaryDirectory() as producer_dir, tempfile.TemporaryDirectory() as consumer_dir:
            producer: Path = Path(producer_dir).resolve()
            consumer: Path = Path(consumer_dir).resolve()
            build: Path
            toolkit: Path
            build, toolkit = self.make_tree(producer)
            pack: Path = producer / 'pack.tar.gz'
            with mock.patch.object(ci_build, 'ROOT', producer), \
                    mock.patch.object(ci_build, 'checkout_revision', return_value='abc'), \
                    mock.patch('builtins.print'):
                ci_build.write_run_pack(build, toolkit, 'linux-arm64', pack)
            cases: tuple[tuple[str, str], ...] = (('linux-x64', 'abc'), ('linux-arm64', 'other'))
            label: str
            revision: str
            for label, revision in cases:
                with self.subTest(label=label, revision=revision), \
                        mock.patch.object(ci_build, 'ROOT', consumer), \
                        mock.patch.object(ci_build, 'checkout_revision', return_value=revision), \
                        mock.patch.object(ci_build, 'check_allocator_probes') as probes, \
                        mock.patch.object(ci_build, 'run_examples'), mock.patch.object(ci_build, 'run'):
                    with self.assertRaises(SystemExit):
                        ci_build.run_packed(pack, 'linux', label)
                    self.assertEqual(probes.call_count, 0)


class LinuxTargetTests(unittest.TestCase):
    """Every Linux target names its label and its toolchain together: a cross
    target selects the cross toolchain file, the machine's own the native one."""

    def test_label_and_toolchain_follow_the_target(self) -> None:
        import toolkit_configure
        machine: str
        target: str
        for machine in ('x86_64', 'aarch64'):
            for target in ('', 'x64', 'arm64'):
                with self.subTest(machine=machine, target=target), \
                        mock.patch('platform.system', return_value='Linux'), \
                        mock.patch('platform.machine', return_value=machine), \
                        mock.patch.dict('os.environ', {'GUI_FORMS_LINUX_TARGET': target, 'HARNESS_LINUX_TARGET': ''},
                                        clear=False):
                    own: str = 'arm64' if machine == 'aarch64' else 'x64'
                    expected: str = target or own
                    self.assertEqual(toolkit_configure.host_label(), 'linux-' + expected)
                    options: list[str] = toolkit_configure.toolchain_options(CHECKOUT)
                    if expected == own:
                        self.assertEqual(options, ['-DCMAKE_TOOLCHAIN_FILE=' + str(CHECKOUT / 'cmake/llvm.cmake')])
                    else:
                        self.assertEqual(options[0], '-DCMAKE_TOOLCHAIN_FILE=' + str(CHECKOUT / 'cmake/llvm-linux-target.cmake'))
                        self.assertIn('-DGUI_FORMS_LINUX_TARGET=' + expected, options)
                        self.assertTrue((CHECKOUT / 'cmake/llvm-linux-target.cmake').is_file())

    def test_an_unknown_target_is_refused(self) -> None:
        import toolkit_configure
        with mock.patch('platform.system', return_value='Linux'), \
                mock.patch.dict('os.environ', {'GUI_FORMS_LINUX_TARGET': 'riscv64', 'HARNESS_LINUX_TARGET': ''},
                                clear=False):
            with self.assertRaises(RuntimeError):
                toolkit_configure.host_label()


if __name__ == '__main__':
    unittest.main()

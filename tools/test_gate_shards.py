#!/usr/bin/env python3
"""Tests for the source gates' shards (tools/gate_shards.py) and their judge
(tools/collect_source_gates.py): the partition, whole reports, and the
verdicts over joined shards."""
from __future__ import annotations

import json
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'stxc_passes'))
import ci_build  # noqa: E402
import collect_source_gates  # noqa: E402
import gate_shards  # noqa: E402
import stxc_passes  # noqa: E402
import test_check_cert_tidy  # noqa: E402

NINJA_DEPS: str = (
    'CMakeFiles/a.dir/src/a.cpp.o: #deps 3, deps mtime 1 (VALID)\n'
    '    ../src/a.cpp\n'
    '    ../include/x.hpp\n'
    '    ../include/y.hpp\n'
    '\n'
    'CMakeFiles/b.dir/src/b.cpp.o: #deps 1, deps mtime 1 (VALID)\n'
    '    ../src/b.cpp\n')


class PartitionTests(unittest.TestCase):
    def test_every_unit_goes_to_exactly_one_shard_in_its_listed_order(self) -> None:
        units: list[Path] = [Path(f'/r/src/u{number:03}.cpp') for number in range(61)]
        costs: dict[Path, int] = {unit: 1 + (index * 7) % 13 for index, unit in enumerate(units)}
        count: int
        for count in (1, 2, 3, 4):
            seen: list[Path] = []
            index: int
            for index in range(1, count + 1):
                shard: list[Path] = gate_shards.shard_units(units, index, count, costs)
                self.assertEqual(shard, [unit for unit in units if unit in shard])
                self.assertEqual(shard, gate_shards.shard_units(list(units), index, count, dict(costs)))
                seen.extend(shard)
            self.assertEqual(sorted(seen), units, count)

    def test_the_shares_are_balanced_by_cost(self) -> None:
        heavy: list[Path] = [Path(f'/r/src/heavy{number}.cpp') for number in range(3)]
        light: list[Path] = [Path(f'/r/src/light{number:02}.cpp') for number in range(30)]
        costs: dict[Path, int] = {**{unit: 30 for unit in heavy}, **{unit: 1 for unit in light}}
        loads: list[int] = [sum(costs[unit] for unit in gate_shards.shard_units(heavy + light, index, 3, costs))
                            for index in (1, 2, 3)]
        self.assertEqual(loads, [40, 40, 40])
        uncosted: list[int] = [len(gate_shards.shard_units(light, index, 4, {})) for index in (1, 2, 3, 4)]
        self.assertLessEqual(max(uncosted) - min(uncosted), 1)

    def test_a_units_cost_is_what_ninja_records_it_reading(self) -> None:
        build: Path = Path('/r/build')
        counts: dict[Path, int] = gate_shards.dependency_counts(NINJA_DEPS, build)
        self.assertEqual(counts, {Path('/r/build/CMakeFiles/a.dir/src/a.cpp.o'): 3,
                                  Path('/r/build/CMakeFiles/b.dir/src/b.cpp.o'): 1})
        entry: dict[str, object] = {'directory': '/r/build', 'file': '../src/a.cpp',
                                    'command': 'clang++ -o CMakeFiles/a.dir/src/a.cpp.o -c ../src/a.cpp'}
        self.assertEqual(gate_shards.entry_unit(entry), Path('/r/src/a.cpp'))
        self.assertEqual(gate_shards.entry_object(entry), Path('/r/build/CMakeFiles/a.dir/src/a.cpp.o'))

    def test_a_shard_is_k_of_n(self) -> None:
        self.assertEqual(gate_shards.parse_shard('2/3'), (2, 3))
        text: str
        for text in ('0/2', '3/2', '1', 'a/b', '1/0'):
            with self.assertRaises(ValueError):
                gate_shards.parse_shard(text)


def report(gate: str, shard: int, count: int, affected: list[str], checked: list[str],
           findings: list[object] | None = None, broken: list[str] | None = None,
           every: bool = True) -> dict[str, object]:
    return {'version': gate_shards.REPORT_VERSION, 'gate': gate, 'shard': [shard, count], 'every': every,
            'affected': affected, 'checked': checked, 'broken': broken or [], 'findings': findings or []}


class WholeReportTests(unittest.TestCase):
    def test_whole_reports_have_no_problem(self) -> None:
        reports: list[dict[str, object]] = [report('tidy', 1, 2, ['a', 'b'], ['a']),
                                            report('tidy', 2, 2, ['a', 'b'], ['b'])]
        self.assertEqual(gate_shards.shard_problems('tidy', reports, 2), [])

    def test_a_missing_shard_an_unchecked_or_broken_unit_and_a_disagreement_are_problems(self) -> None:
        self.assertTrue(gate_shards.shard_problems('tidy', [report('tidy', 1, 2, ['a', 'b'], ['a'])], 2))
        self.assertTrue(gate_shards.shard_problems('tidy', [], 2))
        unchecked: list[str] = gate_shards.shard_problems(
            'tidy', [report('tidy', 1, 2, ['a', 'b', 'c'], ['a']), report('tidy', 2, 2, ['a', 'b', 'c'], ['b'])], 2)
        self.assertEqual(unchecked, ['tidy: unit not checked by any shard: c'])
        broken: list[str] = gate_shards.shard_problems(
            'tidy', [report('tidy', 1, 2, ['a', 'b'], ['a'], broken=['a']), report('tidy', 2, 2, ['a', 'b'], ['b'])],
            2)
        self.assertEqual(broken, ['tidy: shard 1: unit did not parse: a'])
        disagreeing: list[str] = gate_shards.shard_problems(
            'tidy', [report('tidy', 1, 2, ['a', 'b'], ['a', 'b']), report('tidy', 2, 2, ['a'], [])], 2)
        self.assertEqual(len(disagreeing), 1)


class CollectTests(unittest.TestCase):
    def write(self, directory: Path, reports: list[dict[str, object]]) -> None:
        each: dict[str, object]
        for each in reports:
            path: Path = directory / f'{each["gate"]}-{each["shard"][0]}.json'
            path.write_text(json.dumps(each), encoding='utf-8')

    def test_the_tidy_shards_of_the_real_gate_join_and_fail_on_a_finding(self) -> None:
        checkout = test_check_cert_tidy.Checkout(['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
        try:
            root: str = checkout.root.as_posix()
            reports: Path = checkout.root / 'reports'
            arguments: list[str] = ['--build', str(checkout.build), '--root', str(checkout.root), '--jobs', '1',
                                    '--ninja', str(checkout.root / 'no-such-ninja')]
            checked: list[str] = []
            tidy: str = checkout.tidy(f'{root}/src/b.cpp:1:1: warning: discarded [cert-err33-c]\n')
            index: int
            for index in (1, 2):
                path: Path = reports / f'tidy-{index}.json'
                self.assertEqual(test_check_cert_tidy.gate.main(
                    [*arguments, '--clang-tidy', tidy, '--shard', f'{index}/2', '--report', str(path)]), 0)
                written: dict[str, object] = json.loads(path.read_text(encoding='utf-8'))
                self.assertEqual(written['affected'], ['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
                checked.extend(written['checked'])
            self.assertEqual(sorted(checked), ['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
            expect: list[str] = ['--reports', str(reports), '--root', str(checkout.root), '--expect', 'tidy=2']
            self.assertEqual(collect_source_gates.main(expect), 1)
            clean: str = checkout.tidy('')
            for index in (1, 2):
                test_check_cert_tidy.gate.main([*arguments, '--clang-tidy', clean, '--shard', f'{index}/2',
                                                '--report', str(reports / f'tidy-{index}.json')])
            self.assertEqual(collect_source_gates.main(expect), 0)
            (reports / 'tidy-2.json').unlink()
            self.assertEqual(collect_source_gates.main(expect), 2)
            self.assertEqual(collect_source_gates.main([*expect[:4], '--expect', 'tidy=3']), 2)
        finally:
            checkout.close()

    def test_the_analyzer_judges_the_joined_findings_against_its_baseline(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            root: Path = Path(scratch).resolve()
            (root / 'src').mkdir()
            (root / 'src/a.cpp').write_text('int a = g(  1 );\nint a = g(  1 );\n', encoding='utf-8')
            reports: Path = root / 'reports'
            reports.mkdir()
            first: list[object] = ['src/a.cpp', 1, 9, 'clang-analyzer-core.NullDereference', 'null']
            second: list[object] = ['src/a.cpp', 2, 9, 'clang-analyzer-core.NullDereference', 'null']
            self.write(reports, [report('analyzer', 1, 2, ['src/a.cpp', 'src/b.cpp'], ['src/a.cpp'], [first]),
                                 report('analyzer', 2, 2, ['src/a.cpp', 'src/b.cpp'], ['src/b.cpp'], [second])])
            baseline: Path = root / 'baseline.txt'
            expect: list[str] = ['--reports', str(reports), '--root', str(root), '--expect', 'analyzer=2',
                                 '--analyzer-baseline', str(baseline)]
            baseline.write_text('src/a.cpp | clang-analyzer-core.NullDereference | int a = g( 1 ); | proved\n',
                                encoding='utf-8')
            # The second site's key is numbered over the whole file, which no single shard saw.
            self.assertEqual(collect_source_gates.main(expect), 1)
            baseline.write_text('src/a.cpp | clang-analyzer-core.NullDereference | int a = g( 1 ); | proved\n'
                                'src/a.cpp | clang-analyzer-core.NullDereference | int a = g( 1 ); #2 | proved\n',
                                encoding='utf-8')
            self.assertEqual(collect_source_gates.main(expect), 0)

    def test_reports_of_an_unexpected_gate_or_no_expectation_fail(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            reports: Path = Path(scratch)
            self.write(reports, [report('tidy', 1, 1, ['a'], ['a'])])
            self.assertEqual(collect_source_gates.main(['--reports', scratch, '--expect', 'analyzer=1']), 2)
            with mock.patch('sys.stderr'), self.assertRaises(SystemExit):
                collect_source_gates.main(['--reports', scratch])
            with mock.patch('sys.stderr'), self.assertRaises(SystemExit):
                collect_source_gates.main(['--reports', scratch, '--expect', 'lint=2'])


class StxcShardTests(unittest.TestCase):
    def test_joined_shards_drop_repeated_header_findings_and_read_everything_on_a_whole_pass(self) -> None:
        config: stxc_passes.Config = stxc_passes.load_config(stxc_passes.DEFAULT_CONFIG)
        chosen: list[stxc_passes.Pass] = [each for each in config.passes if each.kind != 'text'][:1]
        self.assertTrue(chosen)
        identifier: str = chosen[0].identifier
        site: dict[str, object] = {'identifier': identifier, 'path': 'include/x.hpp', 'line': 3, 'column': 1,
                                   'rule': 'r', 'message': 'm', 'text': 'int x;'}
        other: dict[str, object] = dict(site, path='src/b.cpp', line=1)
        reports: list[dict[str, object]] = [
            dict(report('stxc', 1, 2, ['src/a.cpp', 'src/b.cpp'], ['src/a.cpp'], [site]), read=['src/a.cpp']),
            dict(report('stxc', 2, 2, ['src/a.cpp', 'src/b.cpp'], ['src/b.cpp'], [site, other]), read=['src/b.cpp'])]
        findings, read = stxc_passes.joined_shards(reports, chosen)
        self.assertEqual(sorted((each.path, each.line) for each in findings[identifier]),
                         [('include/x.hpp', 3), ('src/b.cpp', 1)])
        self.assertIsNone(read[identifier])
        narrowed: list[dict[str, object]] = [dict(each, every=False) for each in reports]
        findings, read = stxc_passes.joined_shards(narrowed, chosen)
        self.assertEqual(read[identifier], {'src/a.cpp', 'src/b.cpp', 'include/x.hpp'})

    def test_check_shards_refuses_an_incomplete_set(self) -> None:
        with tempfile.TemporaryDirectory() as scratch:
            path: Path = Path(scratch) / 'stxc-1.json'
            path.write_text(json.dumps(dict(report('stxc', 1, 2, ['a'], ['a']), passes=[], read=[])),
                            encoding='utf-8')
            with mock.patch('sys.stderr'):
                self.assertEqual(stxc_passes.main(['check-shards', str(path)]), 2)


class CiBuildGateTests(unittest.TestCase):
    def test_one_gate_runs_one_shard_and_writes_its_report(self) -> None:
        commands: list[list[str]] = []

        def record(*arguments: object, **keywords: object) -> None:
            commands.append([str(argument) for argument in arguments])

        with tempfile.TemporaryDirectory() as scratch:
            build: Path = Path(scratch)
            toolkit: Path = build / 'gui-forms'
            toolkit.mkdir()
            (toolkit / 'compile_commands.json').write_text('[]', encoding='utf-8')
            (toolkit / '.ninja_deps').write_bytes(b'')
            environment: dict[str, str] = {'GITHUB_ACTIONS': 'true', 'GITHUB_EVENT_NAME': 'pull_request'}
            gate: str
            script: str
            for gate, script in (('tidy', 'check_cert_tidy.py'), ('analyzer', 'check_analyzer.py'),
                                 ('stxc', 'stxc_passes.py')):
                commands.clear()
                with mock.patch.dict(ci_build.os.environ, environment), \
                        mock.patch.object(ci_build, 'run', side_effect=record):
                    ci_build.gates_only('linux', build, 4, 'linux-x64', gate, (2, 3), Path('/r/report.json'))
                gates: list[list[str]] = [command for command in commands
                                          if len(command) > 2 and command[2].endswith(('check_cert_tidy.py',
                                                                                       'check_analyzer.py',
                                                                                       'stxc_passes.py'))]
                self.assertEqual({Path(command[2]).name for command in gates}, {script}, gate)
                checking: list[str] = gates[-1]
                self.assertEqual(checking[checking.index('--shard') + 1], '2/3', gate)
                self.assertEqual(checking[checking.index('--report') + 1], '/r/report.json', gate)
                self.assertEqual(checking[checking.index('--changed-from') + 1], 'HEAD^1', gate)


class WorkflowTests(unittest.TestCase):
    def test_the_shard_matrix_is_what_the_required_check_expects(self) -> None:
        workflow: str = (Path(__file__).resolve().parents[1] / '.github' / 'workflows' / 'native.yml').read_text(
            encoding='utf-8')
        rows: list[tuple[str, int, int]] = [(gate, int(shard), int(count)) for gate, shard, count in re.findall(
            r'- \{gate: (\w+), shard: (\d+), count: (\d+)\}', workflow)]
        counts: dict[str, int] = {}
        gate: str
        shard: int
        count: int
        for gate, shard, count in rows:
            counts.setdefault(gate, count)
            self.assertEqual(counts[gate], count, gate)
        for gate, count in counts.items():
            self.assertEqual(sorted(shard for each, shard, _ in rows if each == gate), list(range(1, count + 1)))
        expected: list[str] = re.findall(r'--expect (\w+=\d+)', workflow)
        self.assertEqual(sorted(expected), sorted(f'{gate}={count}' for gate, count in counts.items()))
        self.assertEqual(set(counts), {'tidy', 'analyzer', 'stxc'})
        self.assertIn('name: source-gates (linux-x64)\n    needs: [native-linux-x64, source-gate-shards-linux-x64]',
                      workflow)


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Joins the source gates' shard reports and judges them: native.yml's
"source-gates (linux-x64)", the required check.

    collect_source_gates.py --reports DIR --expect tidy=2 --expect analyzer=4 --expect stxc=3

Each gate ran in shards (tools/stxc_passes/gate_shards.py; tools/ci_build.py
--gates-only --gate G --gate-shard K/N --gate-report FILE). This fails, for each gate:

- when its reports are not whole: a shard missing or repeated (a shard job
  that failed or was cancelled leaves none), shards that selected different
  units, a selected unit no shard checked, a unit that did not parse;
- tidy (tools/check_cert_tidy.py): on any finding;
- analyzer (tools/check_analyzer.py): on a finding missing from
  tools/analyzer_baseline.txt or marked TODO, keyed over the joined
  findings; stale lines are reported on a run that selected every unit;
- stxc (tools/stxc_passes): on a new finding or a stale baseline entry, as
  `stxc_passes.py check` does (`check-shards`).

Exit status: 0 every gate passed, 1 a finding, 2 incomplete reports.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'stxc_passes'))
import check_analyzer  # noqa: E402
import gate_shards  # noqa: E402

ROOT: Path = Path(__file__).resolve().parent.parent
GATES: tuple[str, ...] = ('tidy', 'analyzer', 'stxc')


def parse_expect(texts: list[str]) -> dict[str, int]:
    """{gate: shard count} from GATE=N texts; ValueError on an unknown gate or a bad count."""
    expected: dict[str, int] = {}
    text: str
    for text in texts:
        gate, _, count = text.partition('=')
        if gate not in GATES or not count.isdigit() or int(count) < 1:
            raise ValueError(f'--expect is GATE=N with GATE one of {", ".join(GATES)}, not {text!r}')
        expected[gate] = int(count)
    return expected


def judge_tidy(reports: list[dict[str, object]]) -> int:
    """Any CERT finding fails."""
    findings: set[tuple[object, ...]] = {tuple(finding) for report in reports for finding in report['findings']}
    finding: tuple[object, ...]
    for finding in sorted(findings, key=str):
        print(f'{finding[0]}:{finding[1]}:{finding[2]}: [{finding[3]}] {finding[4]}')
    affected: int = len(reports[0]['affected'])
    print(f'check_cert_tidy: {affected} unit(s) in {len(reports)} shard(s); {len(findings)} finding(s)')
    return 1 if findings else 0


def judge_analyzer(reports: list[dict[str, object]], root: Path, baseline: Path) -> int:
    """The joined findings keyed and judged against the analyser's baseline."""
    findings: set[check_analyzer.Finding] = set()
    report: dict[str, object]
    for report in reports:
        fields: list[object]
        for fields in report['findings']:
            findings.add((str(fields[0]), int(fields[1]), int(fields[2]), str(fields[3]), str(fields[4])))
    return check_analyzer.report_judgement(findings, [], baseline, root, len(reports[0]['affected']),
                                           bool(reports[0]['every']))


def judge_stxc(paths: list[Path]) -> int:
    """stxc_passes.py check-shards over the reports (it reads the stxc gate's)."""
    sys.path.insert(0, str(Path(__file__).resolve().parent / 'stxc_passes'))
    import stxc_passes  # noqa: PLC0415
    return stxc_passes.main(['check-shards', *[str(path) for path in paths]])


def main(argv: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--reports', type=Path, required=True, help='the directory holding the shard reports')
    parser.add_argument('--expect', action='append', default=[], help='GATE=N: the gate ran in N shards')
    parser.add_argument('--root', type=Path, default=ROOT, help='the checkout (default: this one)')
    parser.add_argument('--analyzer-baseline', type=Path, default=None,
                        help='default: tools/analyzer_baseline.txt in the checkout')
    arguments: argparse.Namespace = parser.parse_args(argv)
    try:
        expected: dict[str, int] = parse_expect(arguments.expect)
    except ValueError as error:
        parser.error(str(error))
    if not expected:
        parser.error('name the gates and their shard counts with --expect')
    root: Path = arguments.root.resolve()
    paths: list[Path] = sorted(arguments.reports.rglob('*.json')) if arguments.reports.is_dir() else []
    try:
        by_gate: dict[str, list[dict[str, object]]] = gate_shards.read_reports(paths)
    except (OSError, ValueError, KeyError) as error:
        print(f'collect_source_gates: {error}', file=sys.stderr)
        return 2
    problems: list[str] = []
    gate: str
    for gate in by_gate:
        if gate not in expected:
            problems.append(f'{gate}: reports of a gate not expected here')
    for gate, count in expected.items():
        problems.extend(gate_shards.shard_problems(gate, by_gate.get(gate, []), count))
    if problems:
        print('\n'.join(problems), file=sys.stderr)
        print(f'collect_source_gates: {len(problems)} problem(s) with the shard reports; nothing judged',
              file=sys.stderr)
        return 2
    statuses: list[int] = []
    if 'tidy' in expected:
        statuses.append(judge_tidy(by_gate['tidy']))
    if 'analyzer' in expected:
        statuses.append(judge_analyzer(by_gate['analyzer'], root,
                                       arguments.analyzer_baseline or root / 'tools' / 'analyzer_baseline.txt'))
    if 'stxc' in expected:
        statuses.append(judge_stxc(paths))
    status: int = max(statuses) if statuses else 0
    print(f'collect_source_gates: {", ".join(f"{gate} {count} shard(s)" for gate, count in expected.items())}; '
          f'{"passed" if status == 0 else "failed"}')
    return status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

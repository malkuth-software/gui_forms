#!/usr/bin/env python3
"""The path-sensitive analyser as a gate (STXC F6; audit K1).

    check_analyzer.py --build BUILD_DIR [--jobs N] [--clang-tidy PATH]
                      [--changed-from REF [--ninja PATH]] [--baseline FILE] [--list]
                      [--shard K/N --report FILE]

Runs clang-tidy with the clang-analyzer checks the audit runs (CHECKS) over
the first-party translation units of a built tree's compilation database,
as tools/check_cert_tidy.py runs its checks (the same unit selection, tidy
and --changed-from narrowing; this script imports them). Unlike that gate it
has a baseline: tools/analyzer_baseline.txt holds every finding proved false
with the reason, and only a finding missing from it fails.

Baseline lines are `<path> | <check> | <key> | <verdict>`. The key is the
reported line's text with its spaces collapsed, plus ` #<n>` for the n-th
identical (check, text) pair in a file, so an edit elsewhere in the file
does not move it. A verdict of TODO fails as a new finding does. A baseline
line no finding matches is reported as stale on a run that checked every
unit (it fails nothing: the line goes when someone tidies the file; a
narrowed run cannot tell a stale line from an unchecked unit).

Left out of CHECKS, with the reason:
- clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling:
  it asks for C11 Annex K (fprintf_s and the rest), which glibc and Apple's
  libc do not provide; the C sources' discarded results are cert-err33-c's
  (tools/check_cert_tidy.py). Its five audit findings were all fprintf with
  a literal format in src/abi/conformance.

With --shard K/N --report FILE it analyses only shard K of N of the
selected units (tools/stxc_passes/gate_shards.py) and writes the shard's raw findings
instead of judging: the keys number repeated lines across a whole file, so
tools/collect_source_gates.py keys and judges the joined findings.

tools/ci_build.py runs it after the CERT gate on the plain Linux x64 tree:
a pull request, a merge group and a push to main check the units their
change can affect (HEAD^1); the daily scheduled run checks every unit. The
macOS sources (.mm) are in the baseline from the audit's macOS run and are
not analysed in CI today. Exit status: 0 no new finding, 1 new findings,
2 the gate could not run (as check_cert_tidy.py).
"""
from __future__ import annotations

import argparse
from collections import defaultdict
import concurrent.futures
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent / 'stxc_passes'))
import check_cert_tidy as tidy_gate  # noqa: E402
import gate_shards  # noqa: E402

ROOT: Path = tidy_gate.ROOT
BASELINE: Path = ROOT / 'tools' / 'analyzer_baseline.txt'
CHECKS: tuple[str, ...] = (
    'clang-analyzer-core.*', 'clang-analyzer-cplusplus.*', 'clang-analyzer-optin.cplusplus.*',
    'clang-analyzer-security.*', 'clang-analyzer-unix.*', 'clang-analyzer-deadcode.*',
    'clang-analyzer-nullability.*',
    '-clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling')
# Changed paths that can change every unit's findings, beyond the CERT gate's.
FULL_PASS_PATHS: tuple[str, ...] = ('tools/check_analyzer.py',)

Finding = tuple[str, int, int, str, str]  # path, line, column, check, message


def parse_findings(output: str, root: Path) -> set[Finding]:
    """The first-party clang-analyzer findings in clang-tidy's output."""
    findings: set[Finding] = set()
    line: str
    for line in output.splitlines():
        match = tidy_gate.FINDING.match(line.strip())
        if match is None:
            continue
        path: Path = Path(match.group(1))
        checks: list[str] = [check for check in match.group(5).split(',') if check.startswith('clang-analyzer-')]
        if not checks or not tidy_gate.first_party(path, root):
            continue
        relative: str = path.resolve().relative_to(root).as_posix()
        findings.add((relative, int(match.group(2)), int(match.group(3)), checks[0], match.group(4)))
    return findings


def keyed(findings: set[Finding], root: Path) -> list[tuple[Finding, str]]:
    """Each finding with its baseline key (the line's text, numbered when repeated)."""
    texts: dict[str, list[str]] = {}
    seen: dict[tuple[str, str, str], int] = defaultdict(int)
    out: list[tuple[Finding, str]] = []
    finding: Finding
    for finding in sorted(findings):
        path, line, _, check, _ = finding
        if path not in texts:
            try:
                texts[path] = (root / path).read_text(encoding='utf-8', errors='replace').split('\n')
            except OSError:
                texts[path] = []
        lines: list[str] = texts[path]
        text: str = ' '.join(lines[line - 1].split()) if 0 < line <= len(lines) else f'line {line}'
        seen[(path, check, text)] += 1
        count: int = seen[(path, check, text)]
        out.append((finding, text if count == 1 else f'{text} #{count}'))
    return out


def read_baseline(path: Path) -> dict[tuple[str, str, str], str]:
    """The baseline's verdicts by (path, check, key)."""
    entries: dict[tuple[str, str, str], str] = {}
    if not path.is_file():
        return entries
    line: str
    for line in path.read_text(encoding='utf-8').splitlines():
        if not line.strip() or line.startswith('#'):
            continue
        parts: list[str] = line.split(' | ')
        if len(parts) < 4:
            print(f'check_analyzer: malformed line in {path}: {line}', file=sys.stderr)
            continue
        entries[(parts[0], parts[1], ' | '.join(parts[2:-1]))] = parts[-1].strip()
    return entries


def run_unit(tidy: str, build: Path, root: Path, path: Path) -> tuple[Path, int, str]:
    command: list[str] = [tidy, '-p', str(build), '--quiet', '--use-color=0',
                          '--checks=-*,' + ','.join(CHECKS), '--header-filter=' + tidy_gate.header_filter(root),
                          str(path)]
    completed: subprocess.CompletedProcess[str] = subprocess.run(
        command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
    return path, completed.returncode, completed.stdout


def judge(found: list[tuple[Finding, str]], baseline: dict[tuple[str, str, str], str],
          every_unit: bool) -> tuple[list[tuple[Finding, str]], list[tuple[str, str, str]]]:
    """The findings that fail (missing from the baseline, or TODO) and, on a whole pass, the stale lines."""
    failing: list[tuple[Finding, str]] = []
    matched: set[tuple[str, str, str]] = set()
    finding: Finding
    for finding, key in found:
        entry: tuple[str, str, str] = (finding[0], finding[3], key)
        verdict: str | None = baseline.get(entry)
        if verdict is None or not verdict or verdict == 'TODO':
            failing.append((finding, key))
        else:
            matched.add(entry)
    stale: list[tuple[str, str, str]] = sorted(set(baseline) - matched) if every_unit else []
    return failing, stale


def main(argv: list[str]) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--build', type=Path, required=True, help='a built tree with compile_commands.json')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--clang-tidy', dest='clang_tidy', default='', help='the clang-tidy to run')
    parser.add_argument('--root', type=Path, default=ROOT, help='the checkout (default: this one)')
    parser.add_argument('--baseline', type=Path, default=None, help='default: tools/analyzer_baseline.txt')
    parser.add_argument('--changed-from', dest='changed_from', default='',
                        help='check only the units changed since the merge base with this ref')
    parser.add_argument('--ninja', default='ninja', help='the ninja whose dependency records name the includers')
    parser.add_argument('--list', action='store_true', help='print every finding with its verdict')
    parser.add_argument('--shard', default='', help='K/N: analyse only shard K of N of the selected units')
    parser.add_argument('--report', type=Path, default=None,
                        help='with --shard: write the shard\'s findings here (tools/stxc_passes/gate_shards.py) '
                             'instead of judging')
    arguments: argparse.Namespace = parser.parse_args(argv)
    shard: tuple[int, int] | None = None
    if arguments.shard or arguments.report:
        if not (arguments.shard and arguments.report):
            parser.error('--shard and --report go together')
        try:
            shard = gate_shards.parse_shard(arguments.shard)
        except ValueError as error:
            parser.error(str(error))
    root: Path = arguments.root.resolve()
    baseline_path: Path = arguments.baseline or root / 'tools' / 'analyzer_baseline.txt'
    database_path: Path = arguments.build / 'compile_commands.json'
    if not database_path.is_file():
        print(f'check_analyzer: no {database_path}; configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
              file=sys.stderr)
        return 2
    database: list[dict[str, object]] = json.loads(database_path.read_text(encoding='utf-8'))
    tidy: str = tidy_gate.find_tidy(arguments.clang_tidy, database)
    if not tidy:
        print('check_analyzer: no clang-tidy beside the compiler or on PATH (Linux CI: clang-tidy-22)',
              file=sys.stderr)
        return 2
    chosen: list[Path] = tidy_gate.units(database, root)
    if not chosen:
        print(f'check_analyzer: {database_path} lists no first-party unit under {root}', file=sys.stderr)
        return 2
    every: int = len(chosen)
    if arguments.changed_from:
        changed: list[str] | None = tidy_gate.changed_paths(root, arguments.changed_from)
        if changed is None:
            print(f'check_analyzer: git cannot compare {arguments.changed_from} with HEAD in {root}',
                  file=sys.stderr)
            return 2
        if not any(path in FULL_PASS_PATHS for path in changed):
            chosen = tidy_gate.affected_units(chosen, database, root, changed,
                                              tidy_gate.ninja_dependencies(arguments.ninja,
                                                                           arguments.build.resolve()))
        print(f'check_analyzer: {len(changed)} path(s) changed since {arguments.changed_from}; '
              f'{len(chosen)} of {every} unit(s) affected')
    affected: list[Path] = chosen
    if shard is not None:
        chosen = gate_shards.shard_by_cost(affected, shard[0], shard[1],
                                           gate_shards.unit_costs(database, arguments.build, arguments.ninja))
        print(f'check_analyzer: shard {shard[0]}/{shard[1]}: {len(chosen)} of {len(affected)} unit(s)')
    findings: set[Finding] = set()
    broken: list[tuple[Path, str]] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, arguments.jobs)) as pool:
        futures = [pool.submit(run_unit, tidy, arguments.build, root, path) for path in chosen]
        for future in futures:
            path, status, output = future.result()
            found: set[Finding] = parse_findings(output, root)
            findings |= found
            # A unit that did not parse is no proof of anything.
            if status != 0 and not found:
                broken.append((path, output))
    if shard is not None and arguments.report is not None:
        for path, output in broken:
            print(f'check_analyzer: clang-tidy failed on {path}:\n{output}', file=sys.stderr)
        print(f'check_analyzer: {len(chosen)} unit(s); {len(findings)} finding(s) reported for judging, '
              f'{len(broken)} unit(s) not checked')
        gate_shards.write_report(arguments.report, 'analyzer', shard, len(affected) == every,
                                 [gate_shards.relative(unit, root) for unit in affected],
                                 [gate_shards.relative(unit, root) for unit in chosen],
                                 [gate_shards.relative(path, root) for path, _ in broken],
                                 [list(each) for each in sorted(findings)])
        return 2 if broken else 0
    return report_judgement(findings, broken, baseline_path, root, len(chosen), len(chosen) == every,
                            arguments.list)


def report_judgement(findings: set[Finding], broken: list[tuple[Path, str]], baseline_path: Path, root: Path,
                     checked: int, every_unit: bool, listing: bool = False) -> int:
    """Judges findings against the baseline, prints the verdicts, and returns the exit status."""
    baseline: dict[tuple[str, str, str], str] = read_baseline(baseline_path)
    found_keyed: list[tuple[Finding, str]] = keyed(findings, root)
    failing, stale = judge(found_keyed, baseline, every_unit)
    if listing:
        for finding, key in found_keyed:
            verdict = baseline.get((finding[0], finding[3], key), '-')
            print(f'{finding[0]}:{finding[1]}: [{finding[3]}] {key} => {verdict}')
    for finding, key in failing:
        print(f'{finding[0]}:{finding[1]}:{finding[2]}: [{finding[3]}] {finding[4]}')
        print(f'    baseline key: {finding[0]} | {finding[3]} | {key}')
    for path_text, check, key in stale:
        print(f'check_analyzer: stale baseline line (fails nothing): {path_text} | {check} | {key}')
    for path, output in broken:
        print(f'check_analyzer: clang-tidy failed on {path}:\n{output}', file=sys.stderr)
    print(f'check_analyzer: {checked} unit(s); {len(findings)} finding(s), {len(failing)} new, '
          f'{len(stale)} stale, {len(broken)} unit(s) not checked')
    if broken:
        return 2
    return 1 if failing else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

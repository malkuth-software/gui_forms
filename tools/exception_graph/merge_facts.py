#!/usr/bin/env python3
"""Joins the exception facts of run.sh's shards into one directory (gate G-EXC-1).

CI's exception-graph workflow writes the facts in N matrix jobs, each running
`run.sh <build> <facts> <jobs> K/N`. Every shard lists the same units
(units.txt, c_units.txt) from the same compile database and writes the facts
of its own units under their global numbers (<n>.facts.gz, gzip -n), so the
union of the N directories is, file for file and byte for byte, the
directory an unsharded run writes. This script makes that union and refuses
anything that would make it differ:

- the shards' units.txt and c_units.txt differ (another compile database),
  or their count is not the N their names say;
- a unit's facts appear in two shards, or in a shard that does not own it;
- a unit has neither facts nor a failed.txt line (a shard missing or cut
  off).

failed.txt is joined in units.txt's order and log/ is joined; a unit named in
failed.txt keeps the gate failing, as in an unsharded run (exit 1 after the
merge, so the graph check can still show every other unit's findings).

Usage:
  python3 -B tools/exception_graph/merge_facts.py --out DIR SHARD_DIR...
Each SHARD_DIR holds one shard's facts and a `shard` file "K/N" (run.sh
writes it). Exit 0 when every unit has facts, 1 when some failed, 2 when the
shards do not join.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import shutil
import sys

FACTS_NAME: re.Pattern[str] = re.compile(r'^([1-9][0-9]*)\.facts\.gz$')
LISTS: tuple[str, ...] = ('units.txt', 'c_units.txt')


class MergeError(RuntimeError):
    """The shards do not join into one run's facts."""


def read_shard(directory: Path) -> tuple[int, int]:
    """The (K, N) a shard directory's `shard` file records."""
    text: str = (directory / 'shard').read_text(encoding='utf-8').strip()
    match: re.Match[str] | None = re.fullmatch(r'([0-9]+)/([1-9][0-9]*)', text)
    if match is None or int(match.group(1)) >= int(match.group(2)):
        raise MergeError(f'{directory}: shard file says {text!r}, not K/N')
    return int(match.group(1)), int(match.group(2))


def merge(shards: list[Path], out: Path) -> list[str]:
    """Join the shard directories into out; return failed.txt's lines (empty when every unit has facts)."""
    if not shards:
        raise MergeError('no shard directories')
    identities: list[tuple[int, int]] = [read_shard(directory) for directory in shards]
    count: int = identities[0][1]
    if sorted(identities) != [(index, count) for index in range(count)]:
        raise MergeError('the shards are not 0/N to N-1/N exactly once each: '
                         + ' '.join(f'{index}/{total}' for index, total in identities))
    lists: dict[str, bytes] = {}
    name: str
    for name in LISTS:
        texts: set[bytes] = {(directory / name).read_bytes() for directory in shards}
        if len(texts) != 1:
            raise MergeError(f'the shards list different units ({name} differs): another compile database')
        lists[name] = texts.pop()
    units: list[str] = lists['units.txt'].decode('utf-8').splitlines()
    if out.exists():
        shutil.rmtree(out)
    (out / 'log').mkdir(parents=True)
    for name, data in lists.items():
        (out / name).write_bytes(data)
    # As an unsharded run records itself.
    (out / 'shard').write_text('0/1\n', encoding='utf-8')
    written: set[int] = set()
    failed: dict[str, str] = {}
    directory: Path
    for directory, (index, total) in zip(shards, identities):
        path: Path
        for path in sorted(directory.iterdir()):
            match: re.Match[str] | None = FACTS_NAME.match(path.name)
            if match is None:
                continue
            number: int = int(match.group(1))
            if number > len(units) or (number - 1) % total != index:
                raise MergeError(f'{path}: unit {number} is not shard {index}/{total}\'s')
            if number in written:
                raise MergeError(f'{path}: unit {number} written twice')
            written.add(number)
            shutil.copyfile(path, out / path.name)
        failures: Path = directory / 'failed.txt'
        if failures.is_file():
            line: str
            for line in failures.read_text(encoding='utf-8').splitlines():
                failed[line.split('\t', 1)[0]] = line
        log: Path
        for log in sorted((directory / 'log').glob('*')) if (directory / 'log').is_dir() else []:
            shutil.copyfile(log, out / 'log' / log.name)
    missing: list[str] = [f'{number}\t{unit}' for number, unit in enumerate(units, start=1)
                          if number not in written and unit not in failed]
    if missing:
        raise MergeError(f'{len(missing)} unit(s) with neither facts nor a failure (a shard missing or cut off): '
                         + '; '.join(missing[:5]))
    ordered: list[str] = [failed[unit] for unit in units if unit in failed]
    if ordered:
        (out / 'failed.txt').write_text(''.join(line + '\n' for line in ordered), encoding='utf-8')
    return ordered


def main() -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__,
                                                              formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--out', required=True, type=Path, help='the joined facts directory (replaced)')
    parser.add_argument('shards', nargs='+', type=Path, help="each shard's facts directory")
    arguments: argparse.Namespace = parser.parse_args()
    try:
        failed: list[str] = merge(arguments.shards, arguments.out)
    except (MergeError, OSError) as error:
        print(f'merge_facts: {error}', file=sys.stderr)
        return 2
    units: int = len((arguments.out / 'units.txt').read_text(encoding='utf-8').splitlines())
    print(f'merge_facts: {len(arguments.shards)} shard(s), {units - len(failed)} of {units} C++ units with facts '
          f'in {arguments.out}')
    if failed:
        print(f'merge_facts: {len(failed)} C++ unit(s) without facts (failed.txt):', file=sys.stderr)
        line: str
        for line in failed:
            print('  ' + line, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""The sharded exception facts join into exactly what one unsharded run writes (gate G-EXC-1).

run.sh runs here with a stand-in for exception_facts (a shell script that
writes facts derived from the unit's path, then END), over a made-up compile
database: unsharded, and in 1, 3 and 7 shards joined by merge_facts.py. The
joined directory must equal the unsharded one file for file and byte for
byte. merge_facts.py's refusals are checked too: a missing shard, a shard of
another database, a unit written twice. POSIX sh, gzip and xargs; skipped
without them (the Linux CI job and the M4 have them).
"""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

HERE: Path = Path(__file__).resolve().parent
ROOT: Path = HERE.parents[1]
sys.path.insert(0, str(HERE))
import merge_facts  # noqa: E402

# The stand-in tool: `tool -p BUILD --root ROOT --out OUT FILE`; a unit whose
# name holds "broken" fails, as a unit the real tool cannot read.
STAND_IN: str = '''#!/bin/sh
out="$6"
file="$7"
case "$file" in *broken*) echo "cannot read $file" >&2; exit 1 ;; esac
{ printf 'N\\t%s\\tnoexcept\\t%s\\t1\\tf\\n' "$(basename "$file")" "$file"; printf 'END\\n'; } > "$out"
'''


def tree(directory: Path) -> dict[str, bytes]:
    """Every file under directory but the logs, by relative path."""
    files: dict[str, bytes] = {}
    path: Path
    for path in sorted(directory.rglob('*')):
        relative: str = path.relative_to(directory).as_posix()
        if path.is_file() and not relative.startswith('log/'):
            files[relative] = path.read_bytes()
    return files


@unittest.skipUnless(all(shutil.which(name) for name in ('sh', 'gzip', 'xargs', 'awk')), 'needs sh, gzip, xargs, awk')
class ShardedFactsTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory: tempfile.TemporaryDirectory[str] = tempfile.TemporaryDirectory()
        self.work: Path = Path(self.directory.name)
        self.tool: Path = self.work / 'exception_facts'
        self.tool.write_text(STAND_IN, encoding='utf-8')
        self.tool.chmod(self.tool.stat().st_mode | stat.S_IXUSR)
        self.build: Path = self.work / 'build'
        self.build.mkdir()
        self.write_database(['src/a.cpp', 'src/b.cpp', 'src/c.c', 'src/d.cpp', 'third_party/x/y.cpp', 'src/e.cpp',
                             'src/f.cpp', 'src/g.cpp', 'src/a.cpp', 'src/h.m', 'src/i.cpp', 'src/j.cpp'])

    def tearDown(self) -> None:
        self.directory.cleanup()

    def write_database(self, files: list[str]) -> None:
        # Paths under this checkout, as run.sh keeps only first-party units of its own root.
        entries: list[dict[str, str]] = [{'directory': str(self.build), 'file': str(ROOT / name),
                                          'command': 'c++ -c ' + name} for name in files]
        (self.build / 'compile_commands.json').write_text(json.dumps(entries), encoding='utf-8')

    def run_facts(self, out: Path, shard: str) -> subprocess.CompletedProcess[str]:
        environment: dict[str, str] = dict(os.environ, EXCEPTION_FACTS=str(self.tool), EXCEPTION_FACTS_FIXTURES='0')
        result: subprocess.CompletedProcess[str] = subprocess.run(
            ['sh', str(HERE / 'run.sh'), str(self.build), str(out), '2', shard], env=environment,
            capture_output=True, text=True, check=False)
        return result

    def shards(self, count: int) -> list[Path]:
        directories: list[Path] = []
        index: int
        for index in range(count):
            out: Path = self.work / f'shard-{count}-{index}'
            result: subprocess.CompletedProcess[str] = self.run_facts(out, f'{index}/{count}')
            self.assertEqual(result.returncode, 0, result.stderr)
            directories.append(out)
        return directories

    def test_joined_shards_equal_an_unsharded_run(self) -> None:
        whole: Path = self.work / 'whole'
        result: subprocess.CompletedProcess[str] = self.run_facts(whole, '0/1')
        self.assertEqual(result.returncode, 0, result.stderr)
        expected: dict[str, bytes] = tree(whole)
        self.assertEqual(len([name for name in expected if name.endswith('.facts.gz')]), 8)
        count: int
        for count in (1, 3, 7):
            joined: Path = self.work / f'joined-{count}'
            self.assertEqual(merge_facts.merge(self.shards(count), joined), [])
            self.assertEqual(tree(joined), expected, f'{count} shards')

    def test_a_missing_shard_or_another_database_is_refused(self) -> None:
        directories: list[Path] = self.shards(3)
        with self.assertRaisesRegex(merge_facts.MergeError, 'exactly once'):
            merge_facts.merge(directories[:2], self.work / 'joined')
        (directories[1] / 'units.txt').write_text('other\n', encoding='utf-8')
        with self.assertRaisesRegex(merge_facts.MergeError, 'different units'):
            merge_facts.merge(directories, self.work / 'joined')

    def test_a_cut_off_shard_or_a_unit_written_twice_is_refused(self) -> None:
        directories: list[Path] = self.shards(3)
        next(directories[2].glob('*.facts.gz')).unlink()
        with self.assertRaisesRegex(merge_facts.MergeError, 'neither facts nor a failure'):
            merge_facts.merge(directories, self.work / 'joined')
        directories = self.shards(3)
        shutil.copyfile(directories[0] / '1.facts.gz', directories[1] / '1.facts.gz')
        with self.assertRaisesRegex(merge_facts.MergeError, "not shard 1/3's"):
            merge_facts.merge(directories, self.work / 'joined')

    def test_a_failed_unit_stays_failed_after_the_join(self) -> None:
        self.write_database(['src/a.cpp', 'src/broken.cpp', 'src/c.cpp', 'src/d.cpp', 'src/broken_too.cpp'])
        directories: list[Path] = []
        index: int
        for index in range(2):
            out: Path = self.work / f'failing-{index}'
            result: subprocess.CompletedProcess[str] = self.run_facts(out, f'{index}/2')
            directories.append(out)
            self.assertEqual(result.returncode, 1, result.stderr)
        failed: list[str] = merge_facts.merge(directories, self.work / 'joined')
        self.assertEqual([line.split('\t')[0] for line in failed],
                         [str(ROOT / 'src/broken.cpp'), str(ROOT / 'src/broken_too.cpp')])
        whole: Path = self.work / 'whole'
        self.assertEqual(self.run_facts(whole, '0/1').returncode, 1)
        self.assertEqual(tree(self.work / 'joined'), tree(whole))
        self.assertIn(b'broken.cpp', tree(whole)['failed.txt'])

    def test_a_malformed_shard_is_refused_by_run_sh(self) -> None:
        shard: str
        for shard in ('3/3', 'a/2', '1/0', '1'):
            result: subprocess.CompletedProcess[str] = self.run_facts(self.work / 'bad', shard)
            self.assertEqual(result.returncode, 2, shard)


if __name__ == '__main__':
    unittest.main()

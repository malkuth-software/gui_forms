#!/usr/bin/env python3
"""join_compile_commands.py adds only the units the checked tree lacks, rewritten (gate G-EXC-1)."""
from __future__ import annotations

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE: Path = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import join_compile_commands  # noqa: E402


class JoinCompileCommandsTests(unittest.TestCase):
    def test_only_missing_units_are_added_and_rewritten(self) -> None:
        into: list[dict[str, str]] = [
            {'directory': '/w/build', 'file': '/w/src/a.cpp', 'command': 'c++ -O3 -I/w/build/gen -c /w/src/a.cpp'}]
        source: list[dict[str, object]] = [
            {'directory': '/w/tools-build', 'file': '/w/src/a.cpp', 'command': 'c++ -O0 -c /w/src/a.cpp'},
            {'directory': '/w/tools-build', 'file': '../src/icons.cpp',
             'arguments': ['c++', '-O0', '-I/w/.ci/stx-package-tools/include', '-c', '../src/icons.cpp']},
            {'directory': '/w/tools-build', 'file': '/w/src/icons.cpp', 'command': 'c++ -c /w/src/icons.cpp'}]
        replacements: list[tuple[str, str]] = [('/w/tools-build', '/w/build'), ('stx-package-tools', 'stx-package'),
                                               ('-O0', '-O3')]
        added: list[dict[str, object]] = join_compile_commands.join(into, source, replacements)
        self.assertEqual(added, [{'directory': '/w/build', 'file': '../src/icons.cpp',
                                  'arguments': ['c++', '-O3', '-I/w/.ci/stx-package/include', '-c',
                                                '../src/icons.cpp']}])

    def test_the_command_line_rewrites_the_database(self) -> None:
        with tempfile.TemporaryDirectory() as name:
            work: Path = Path(name)
            (work / 'into.json').write_text(json.dumps([{'directory': '/w/b', 'file': '/w/a.cpp', 'command': 'x'}]),
                                            encoding='utf-8')
            (work / 'from.json').write_text(json.dumps([{'directory': '/w/t', 'file': '/w/g.cpp', 'command': '-O0'}]),
                                            encoding='utf-8')
            result: subprocess.CompletedProcess[str] = subprocess.run(
                [sys.executable, '-B', str(HERE / 'join_compile_commands.py'), '--into', str(work / 'into.json'),
                 '--from', str(work / 'from.json'), '--replace', '/w/t=/w/b', '--replace=-O0=-O3'],
                capture_output=True, text=True, check=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('1 unit(s) added', result.stdout)
            joined: list[dict[str, str]] = json.loads((work / 'into.json').read_text(encoding='utf-8'))
            self.assertEqual(joined[1], {'directory': '/w/b', 'file': '/w/g.cpp', 'command': '-O3'})


if __name__ == '__main__':
    unittest.main()

"""Tests for check_analyzer.py: what it reports, how it keys findings, and when it fails.

A stand-in clang-tidy (a small script) plays the tool, so no compiler runs.
"""
from __future__ import annotations

import importlib.util
import io
import json
from pathlib import Path
import stat
import sys
import tempfile
import unittest
import unittest.mock

TOOL: Path = Path(__file__).resolve().parent / 'check_analyzer.py'


def load_tool():
    specification = importlib.util.spec_from_file_location('check_analyzer_under_test', TOOL)
    module = importlib.util.module_from_spec(specification)
    sys.modules['check_analyzer_under_test'] = module
    specification.loader.exec_module(module)
    return module


gate = load_tool()


class Checkout:
    """A temporary checkout with one source, a build directory and a compilation database."""

    def __init__(self, text: str) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.directory.name).resolve()
        self.build: Path = self.root / 'build'
        self.build.mkdir()
        self.source: Path = self.root / 'src/a.cpp'
        self.source.parent.mkdir(parents=True)
        self.source.write_text(text, encoding='utf-8')
        entry = {'directory': str(self.build), 'file': str(self.source),
                 'command': 'clang++ -o src/a.cpp.o -c ' + str(self.source)}
        (self.build / 'compile_commands.json').write_text(json.dumps([entry]), encoding='utf-8')

    def tidy(self, body: str) -> str:
        script: Path = self.root / 'fake-clang-tidy'
        script.write_text('#!/bin/sh\ncat <<\'EOF\'\n' + body + 'EOF\n', encoding='utf-8')
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        return str(script)

    def run(self, body: str, baseline: str) -> tuple[int, str]:
        (self.root / 'baseline.txt').write_text(baseline, encoding='utf-8')
        output = io.StringIO()
        with unittest.mock.patch('sys.stdout', output):
            status = gate.main(['--build', str(self.build), '--root', str(self.root), '--clang-tidy',
                                self.tidy(body), '--baseline', str(self.root / 'baseline.txt'), '--jobs', '1'])
        return status, output.getvalue()

    def close(self) -> None:
        self.directory.cleanup()


SOURCE = 'int f(int d) {\n    int x = 0;\n    x = 1;\n    return 10 / d;\n}\n'


class ParseTests(unittest.TestCase):
    def test_only_first_party_analyzer_findings_count(self) -> None:
        checkout = Checkout(SOURCE)
        try:
            root = checkout.root.as_posix()
            output = (f'{root}/src/a.cpp:4:15: warning: Division by zero [clang-analyzer-core.DivideZero]\n'
                      f'{root}/src/a.cpp:4:15: warning: Division by zero [clang-analyzer-core.DivideZero]\n'
                      f'{root}/src/a.cpp:2:9: warning: may throw [cert-err58-cpp]\n'
                      f'{root}/third_party/b.cpp:1:1: warning: Division by zero [clang-analyzer-core.DivideZero]\n')
            found = gate.parse_findings(output, checkout.root)
            self.assertEqual([(f[0], f[1], f[3]) for f in found], [('src/a.cpp', 4, 'clang-analyzer-core.DivideZero')])
        finally:
            checkout.close()

    def test_keys_are_the_line_text_numbered_when_repeated(self) -> None:
        checkout = Checkout('int a = g(  1 );\nint a = g(  1 );\n')
        try:
            findings = {('src/a.cpp', 1, 9, 'clang-analyzer-x', 'm'), ('src/a.cpp', 2, 9, 'clang-analyzer-x', 'm')}
            keys = [key for _, key in gate.keyed(findings, checkout.root)]
            self.assertEqual(keys, ['int a = g( 1 );', 'int a = g( 1 ); #2'])
        finally:
            checkout.close()

    def test_the_annex_k_check_is_left_out(self) -> None:
        self.assertIn('-clang-analyzer-security.insecureAPI.DeprecatedOrUnsafeBufferHandling', gate.CHECKS)


class GateTests(unittest.TestCase):
    def output(self, checkout: Checkout) -> str:
        root = checkout.root.as_posix()
        return (f'{root}/src/a.cpp:3:5: warning: Value stored to \'x\' is never read '
                f'[clang-analyzer-deadcode.DeadStores]\n'
                f'{root}/src/a.cpp:4:15: warning: Division by zero [clang-analyzer-core.DivideZero]\n')

    def test_a_finding_missing_from_the_baseline_fails(self) -> None:
        checkout = Checkout(SOURCE)
        try:
            baseline = 'src/a.cpp | clang-analyzer-deadcode.DeadStores | x = 1; | false: a test\n'
            status, text = checkout.run(self.output(checkout), baseline)
            self.assertEqual(status, 1)
            self.assertIn('src/a.cpp | clang-analyzer-core.DivideZero | return 10 / d;', text)
            self.assertNotIn('DeadStores | x = 1;', text.split('check_analyzer:')[0])
        finally:
            checkout.close()

    def test_baselined_findings_pass_and_todo_fails(self) -> None:
        checkout = Checkout(SOURCE)
        try:
            baseline = ('src/a.cpp | clang-analyzer-deadcode.DeadStores | x = 1; | false: a test\n'
                        'src/a.cpp | clang-analyzer-core.DivideZero | return 10 / d; | false: d is never zero\n')
            self.assertEqual(checkout.run(self.output(checkout), baseline)[0], 0)
            status, _ = checkout.run(self.output(checkout), baseline.replace('false: d is never zero', 'TODO'))
            self.assertEqual(status, 1)
        finally:
            checkout.close()

    def test_a_stale_line_is_reported_and_fails_nothing(self) -> None:
        checkout = Checkout(SOURCE)
        try:
            baseline = 'src/a.cpp | clang-analyzer-core.NullDereference | gone(); | false: once\n'
            status, text = checkout.run('', baseline)
            self.assertEqual(status, 0)
            self.assertIn('stale baseline line', text)
        finally:
            checkout.close()


if __name__ == '__main__':
    unittest.main()

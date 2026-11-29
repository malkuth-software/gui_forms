"""Tests for check_cert_tidy.py: which units it checks, what it reports, and when it fails.

A stand-in clang-tidy (a small script) plays the tool, so no compiler runs.
"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest

TOOL: Path = Path(__file__).resolve().parent / 'check_cert_tidy.py'


def load_tool():
    specification = importlib.util.spec_from_file_location('check_cert_tidy_under_test', TOOL)
    module = importlib.util.module_from_spec(specification)
    sys.modules['check_cert_tidy_under_test'] = module
    specification.loader.exec_module(module)
    return module


gate = load_tool()


class Checkout:
    """A temporary checkout with a build directory and a compilation database."""

    def __init__(self, sources: list[str]) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.root: Path = Path(self.directory.name).resolve()
        self.build: Path = self.root / 'build'
        self.build.mkdir()
        entries: list[dict[str, str]] = []
        relative: str
        for relative in sources:
            path: Path = self.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('int x;\n', encoding='utf-8')
            entries.append({'directory': str(self.build), 'file': str(path),
                            'command': 'clang++ -c ' + str(path)})
        (self.build / 'compile_commands.json').write_text(json.dumps(entries), encoding='utf-8')

    def tidy(self, body: str) -> str:
        """A stand-in clang-tidy whose output is `body`, then status 0."""
        script: Path = self.root / 'fake-clang-tidy'
        script.write_text('#!/bin/sh\ncat <<\'EOF\'\n' + body + 'EOF\n', encoding='utf-8')
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        return str(script)

    def close(self) -> None:
        self.directory.cleanup()


class UnitTests(unittest.TestCase):
    def test_only_first_party_sources_are_checked_each_once(self) -> None:
        checkout = Checkout(['src/a.cpp', 'src/a.cpp', 'third_party/b.cpp', 'src/third_party/c.cpp',
                             'tools/d.mm', 'build/_deps/e.cpp', 'include/f.hpp', 'g.cpp'])
        try:
            database = json.loads((checkout.build / 'compile_commands.json').read_text(encoding='utf-8'))
            chosen = [path.relative_to(checkout.root).as_posix() for path in gate.units(database, checkout.root)]
            self.assertEqual(chosen, ['src/a.cpp', 'tools/d.mm'])
        finally:
            checkout.close()

    def test_findings_are_first_party_listed_checks_once(self) -> None:
        checkout = Checkout(['src/a.cpp'])
        try:
            root: str = checkout.root.as_posix()
            output: str = (f'{root}/include/x.hpp:3:5: warning: may throw [cert-err58-cpp]\n'
                           f'{root}/include/x.hpp:3:5: warning: may throw [cert-err58-cpp]\n'
                           f'{root}/src/a.cpp:7:1: warning: the value returned by this function should not be '
                           f'disregarded [cert-err33-c]\n'
                           f'{root}/third_party/y.hpp:1:1: warning: may throw [cert-err58-cpp]\n'
                           f'/usr/include/z.h:1:1: warning: discarded [cert-err33-c]\n'
                           f'{root}/src/a.cpp:9:1: warning: other [bugprone-branch-clone]\n')
            findings = sorted(gate.parse_findings(output, checkout.root))
            self.assertEqual([(finding[0], finding[1], finding[3]) for finding in findings],
                             [('include/x.hpp', 3, 'cert-err58-cpp'), ('src/a.cpp', 7, 'cert-err33-c')])
        finally:
            checkout.close()

    def test_the_header_filter_names_the_first_party_directories(self) -> None:
        pattern: str = gate.header_filter(Path('/work/gui forms'))
        self.assertTrue(pattern.startswith('^/work/gui\\ forms/('))
        self.assertIn('include|src|demo|examples|lab|tools', pattern)


class GateTests(unittest.TestCase):
    def test_a_clean_tree_passes(self) -> None:
        checkout = Checkout(['src/a.cpp'])
        try:
            tidy: str = checkout.tidy('')
            self.assertEqual(gate.main(['--build', str(checkout.build), '--root', str(checkout.root),
                                        '--clang-tidy', tidy, '--jobs', '1']), 0)
        finally:
            checkout.close()

    def test_a_finding_fails(self) -> None:
        checkout = Checkout(['src/a.cpp'])
        try:
            tidy: str = checkout.tidy(f'{checkout.root.as_posix()}/src/a.cpp:1:1: warning: discarded '
                                      f'[cert-err33-c]\n')
            self.assertEqual(gate.main(['--build', str(checkout.build), '--root', str(checkout.root),
                                        '--clang-tidy', tidy, '--jobs', '1']), 1)
        finally:
            checkout.close()

    def test_no_database_or_no_tidy_is_a_failure_not_a_skip(self) -> None:
        checkout = Checkout(['src/a.cpp'])
        try:
            missing: str = str(checkout.root / 'no-such-clang-tidy')
            self.assertEqual(gate.main(['--build', str(checkout.build), '--root', str(checkout.root),
                                        '--clang-tidy', missing]), 2)
            os.remove(checkout.build / 'compile_commands.json')
            self.assertEqual(gate.main(['--build', str(checkout.build), '--root', str(checkout.root)]), 2)
        finally:
            checkout.close()


if __name__ == '__main__':
    unittest.main()

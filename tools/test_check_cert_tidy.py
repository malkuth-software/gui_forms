"""Tests for check_cert_tidy.py: which units it checks, what it reports, and when it fails.

A stand-in clang-tidy (a small script) plays the tool, so no compiler runs.
"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest
import unittest.mock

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
                            'command': 'clang++ -o ' + relative + '.o -c ' + str(path)})
        (self.build / 'compile_commands.json').write_text(json.dumps(entries), encoding='utf-8')

    def tidy(self, body: str) -> str:
        """A stand-in clang-tidy whose output is `body`, then status 0."""
        script: Path = self.root / 'fake-clang-tidy'
        script.write_text('#!/bin/sh\ncat <<\'EOF\'\n' + body + 'EOF\n', encoding='utf-8')
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        return str(script)

    def ninja(self, records: dict[str, list[str]]) -> str:
        """A stand-in ninja whose `-t deps` names, for each source's object, these dependencies."""
        lines: list[str] = []
        source: str
        for source, dependencies in records.items():
            lines.append(f'{source}.o: #deps {len(dependencies) + 1}, deps mtime 1 (VALID)')
            lines.append('    ' + str(self.root / source))
            lines.extend('    ' + str(self.root / dependency) for dependency in dependencies)
            lines.append('')
        script: Path = self.root / 'fake-ninja'
        script.write_text('#!/bin/sh\ncat <<\'EOF\'\n' + '\n'.join(lines) + '\nEOF\n', encoding='utf-8')
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        return str(script)

    def commit_all(self, message: str) -> None:
        """Commits the checkout's files (a git repository from the first call)."""
        if not (self.root / '.git').exists():
            subprocess.run(['git', 'init', '-q', str(self.root)], check=True)
        subprocess.run(['git', '-C', str(self.root), 'add', '-A'], check=True)
        subprocess.run(['git', '-C', str(self.root), '-c', 'user.name=t', '-c', 'user.email=t@example.org',
                        'commit', '-q', '-m', message], check=True)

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
                           f'{root}/src/a.cpp:9:1: warning: other [bugprone-branch-clone]\n'
                           f"{root}/src/a.cpp:11:6: warning: an exception may be thrown in function 'f' "
                           f'which should not throw exceptions [bugprone-exception-escape]\n')
            findings = sorted(gate.parse_findings(output, checkout.root))
            self.assertEqual([(finding[0], finding[1], finding[3]) for finding in findings],
                             [('include/x.hpp', 3, 'cert-err58-cpp'), ('src/a.cpp', 7, 'cert-err33-c'),
                              ('src/a.cpp', 11, 'bugprone-exception-escape')])
        finally:
            checkout.close()

    def test_the_header_filter_names_the_first_party_directories(self) -> None:
        pattern: str = gate.header_filter(Path('/work/gui forms'))
        self.assertTrue(pattern.startswith('^/work/gui\\ forms/('))
        self.assertIn('include|src|demo|examples|lab|tools', pattern)


class SelectionTests(unittest.TestCase):
    def test_ninja_dependencies_are_read_per_object(self) -> None:
        build: Path = Path('/work/build')
        text: str = ('src/a.cpp.o: #deps 2, deps mtime 1 (VALID)\n'
                     '    /work/src/a.cpp\n'
                     '    ../include/x.hpp\n'
                     '\n'
                     'src/b.cpp.o: #deps 1, deps mtime 1 (STALE)\n'
                     '    /work/src/b.cpp\n')
        dependencies = gate.parse_ninja_deps(text, build)
        self.assertEqual(dependencies[Path('/work/build/src/a.cpp.o')],
                         {Path('/work/src/a.cpp'), Path('/work/include/x.hpp')})
        self.assertEqual(dependencies[Path('/work/build/src/b.cpp.o')], {Path('/work/src/b.cpp')})

    def test_a_change_reaches_its_unit_and_the_includers_of_its_headers(self) -> None:
        checkout = Checkout(['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
        try:
            database = json.loads((checkout.build / 'compile_commands.json').read_text(encoding='utf-8'))
            chosen = gate.units(database, checkout.root)
            build: Path = checkout.build
            dependencies = {build / 'src/a.cpp.o': {checkout.root / 'include/x.hpp'},
                            build / 'src/b.cpp.o': {checkout.root / 'include/y.hpp'},
                            build / 'src/c.cpp.o': set()}

            def names(changed: list[str], records=dependencies) -> list[str]:
                return [unit.relative_to(checkout.root).as_posix()
                        for unit in gate.affected_units(chosen, database, checkout.root, changed, records)]

            self.assertEqual(names(['src/c.cpp']), ['src/c.cpp'])
            self.assertEqual(names(['include/x.hpp', 'docs/a.md']), ['src/a.cpp'])
            self.assertEqual(names(['docs/a.md']), [])
            self.assertEqual(names(['cmake/Hardening.cmake']), ['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
            self.assertEqual(names(['include/x.hpp'], None), ['src/a.cpp', 'src/b.cpp', 'src/c.cpp'])
        finally:
            checkout.close()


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

    def test_a_pull_request_checks_only_what_it_reaches(self) -> None:
        checkout = Checkout(['src/a.cpp', 'src/b.cpp'])
        try:
            checkout.commit_all('base')
            subprocess.run(['git', '-C', str(checkout.root), 'branch', '-q', 'base'], check=True)
            (checkout.root / 'include').mkdir()
            (checkout.root / 'include/x.hpp').write_text('int y;\n', encoding='utf-8')
            checkout.commit_all('change')
            root: str = checkout.root.as_posix()
            # The stand-in tidy reports every unit it is given: only b may come.
            tidy: str = checkout.tidy(f'{root}/src/b.cpp:1:1: warning: discarded [cert-err33-c]\n')
            ninja: str = checkout.ninja({'src/a.cpp': [], 'src/b.cpp': ['include/x.hpp']})
            arguments: list[str] = ['--build', str(checkout.build), '--root', str(checkout.root),
                                    '--clang-tidy', tidy, '--jobs', '1', '--ninja', ninja]
            self.assertEqual(gate.main([*arguments, '--changed-from', 'base']), 1)
            with unittest.mock.patch.object(gate, 'run_unit', wraps=gate.run_unit) as run_unit:
                gate.main([*arguments, '--changed-from', 'base'])
                self.assertEqual([call.args[3].name for call in run_unit.call_args_list], ['b.cpp'])
            subprocess.run(['git', '-C', str(checkout.root), 'branch', '-q', '-f', 'base', 'HEAD'], check=True)
            with unittest.mock.patch.object(gate, 'run_unit', wraps=gate.run_unit) as run_unit:
                self.assertEqual(gate.main([*arguments, '--changed-from', 'base']), 0)
                self.assertEqual(run_unit.call_args_list, [])
            self.assertEqual(gate.main([*arguments, '--changed-from', 'no-such-ref']), 2)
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

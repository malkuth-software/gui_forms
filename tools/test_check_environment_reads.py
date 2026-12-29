#!/usr/bin/env python3
"""Tests for tools/check_environment_reads.py. The class: GUI.Forms reading an
environment variable outside its one intake, by any of the host's readers or
STXlib's. Each reader in a file under src/ is the negative control: the same
tree passes without it and fails with it. Comments and strings naming a
reader are not reads."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_environment_reads as check  # noqa: E402

ROOT: Path = Path(__file__).resolve().parents[1]

INTAKE_TEXT = 'inline void read() { auto value = stxlib::read_variable(name, limit); }\n'
BASE = {
    check.INTAKE: INTAKE_TEXT,
    "src/core/fine.cpp": "// getenv( walks the environment\nconst char* note = \"getenv(\";\nint x = 1;\n",
    "src/abi/conformance/kit.c": 'const char* base = getenv("TMPDIR");\n',
    check.ALLOWLIST: "# allowlist\nsrc/abi/conformance/kit.c -- a C consumer program\n",
}
READERS = [
    'const char* v = std::getenv("HOME");',
    'const char* v = getenv("HOME");',
    'const char* v = secure_getenv("HOME");',
    'const wchar_t* v = ::_wgetenv(L"HOME");',
    'DWORD n = GetEnvironmentVariableA("X", buffer, 2);',
    'DWORD n = GetEnvironmentVariableW(L"X", buffer, 2);',
    'auto v = stxlib::read_variable(name, 16);',
]


def tree(root: Path, files: dict[str, str]) -> Path:
    for relative, text in files.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return root


class CheckTests(unittest.TestCase):
    def run_on(self, files: dict[str, str]) -> list[str]:
        with tempfile.TemporaryDirectory() as directory:
            return check.check(tree(Path(directory), files))

    def test_intake_and_allowed_reads_pass(self) -> None:
        self.assertEqual(self.run_on(BASE), [])

    def test_every_reader_outside_the_intake_fails(self) -> None:
        for reader in READERS:
            with self.subTest(reader=reader):
                files = dict(BASE)
                files["src/surface/linux/stray.cpp"] = "void f() {\n    " + reader + "\n}\n"
                problems = self.run_on(files)
                self.assertEqual(len(problems), 1, problems)
                self.assertIn("src/surface/linux/stray.cpp:2", problems[0])

    def test_reader_in_a_public_header_fails(self) -> None:
        files = dict(BASE)
        files["include/gui_forms/thing.hpp"] = "inline const char* f() { return std::getenv(\"X\"); }\n"
        self.assertEqual(len(self.run_on(files)), 1)

    def test_a_function_merely_named_read_variable_passes(self) -> None:
        files = dict(BASE)
        files["src/core/theme.cpp"] = "VariableReference read_variable(const Source& source);\n"
        self.assertEqual(self.run_on(files), [])

    def test_allowed_file_that_reads_nothing_fails(self) -> None:
        files = dict(BASE)
        files["src/abi/conformance/kit.c"] = "int nothing;\n"
        problems = self.run_on(files)
        self.assertEqual(len(problems), 1)
        self.assertIn("reads nothing", problems[0])

    def test_entry_without_reason_fails(self) -> None:
        files = dict(BASE)
        files[check.ALLOWLIST] = "src/abi/conformance/kit.c\n"
        self.assertTrue(any("has no reason" in problem for problem in self.run_on(files)))

    def test_intake_that_reads_nothing_fails(self) -> None:
        files = dict(BASE)
        files[check.INTAKE] = "// stxlib::read_variable( in a comment only\n"
        problems = self.run_on(files)
        self.assertTrue(any("the intake reads nothing" in problem for problem in problems))


@unittest.skipUnless((ROOT / check.ALLOWLIST).is_file(), "needs the repository")
class RepositoryTests(unittest.TestCase):
    def test_repository_passes(self) -> None:
        self.assertEqual(check.check(ROOT), [])


if __name__ == "__main__":
    unittest.main()

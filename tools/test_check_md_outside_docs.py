#!/usr/bin/env python3
"""Tests for tools/check_md_outside_docs.py. The class: a note beside the code
that is not on the allowlist (it may drift from docs/), and an allowlist that
drifts from the tree. The stray file under src/ is the negative control: the
same tree passes without it and fails with it."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_md_outside_docs as check  # noqa: E402

ROOT: Path = Path(__file__).resolve().parents[1]


def tree(root: Path, files: dict[str, str]) -> Path:
    for relative, text in files.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return root


BASE = {
    "README.md": "# Front page\n",
    "docs/user/page.md": "# A page\n",
    "docs/README.md": "# Maintainer notes\n",
    "tools/md_outside_docs.txt": "# allowlist\nREADME.md -- the front page\n",
}


class CheckTests(unittest.TestCase):
    def run_on(self, files: dict[str, str]) -> list[str]:
        with tempfile.TemporaryDirectory() as directory:
            return check.check(tree(Path(directory), files))

    def test_allowlisted_tree_passes(self) -> None:
        self.assertEqual(self.run_on(BASE), [])

    def test_stray_md_under_src_fails(self) -> None:
        stray = dict(BASE)
        stray["src/host/notes/README.md"] = "# A note beside the code\n"
        problems = self.run_on(stray)
        self.assertEqual(len(problems), 1)
        self.assertIn("src/host/notes/README.md", problems[0])

    def test_entry_without_reason_fails(self) -> None:
        files = dict(BASE)
        files["tools/md_outside_docs.txt"] = "README.md\n"
        problems = self.run_on(files)
        self.assertTrue(any("has no reason" in problem for problem in problems))

    def test_entry_for_missing_file_fails(self) -> None:
        files = dict(BASE)
        files["tools/md_outside_docs.txt"] = "README.md -- the front page\ngone.md -- removed\n"
        problems = self.run_on(files)
        self.assertEqual(problems, [f"{check.ALLOWLIST}: gone.md is allowed but does not exist; remove the entry"])

    def test_missing_allowlist_fails(self) -> None:
        files = {name: text for name, text in BASE.items() if name != "tools/md_outside_docs.txt"}
        self.assertTrue(self.run_on(files))

    def test_files_under_docs_need_no_entry(self) -> None:
        files = dict(BASE)
        files["docs/dev/new-page.md"] = "# New\n"
        self.assertEqual(self.run_on(files), [])

    def test_main_reports_failure(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = tree(Path(directory), dict(BASE, **{"src/stray.md": "# stray\n"}))
            self.assertEqual(check.main(["--root", str(root)]), 1)


@unittest.skipUnless((ROOT / check.ALLOWLIST).is_file(), "needs the repository")
class RepositoryTests(unittest.TestCase):
    def test_repository_passes(self) -> None:
        self.assertEqual(check.check(ROOT), [])


if __name__ == "__main__":
    unittest.main()

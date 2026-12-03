"""Tests of tools/check_theme_asks.py over a temporary tree."""
from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import check_theme_asks


def write(root: Path, relative: str, text: str) -> None:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


class CheckThemeAsksTest(unittest.TestCase):
    def test_a_direct_ask_fails_and_a_comment_does_not(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, "src/controls/a/a.cpp", "// effective_theme() in a comment\nint x = 0;\n")
            self.assertEqual(check_theme_asks.check(root, root / "none.json"), 0)
            write(root, "src/controls/a/b.cpp", "const Theme& t = effective_theme();\n")
            self.assertEqual(check_theme_asks.check(root, root / "none.json"), 1)

    def test_the_allowance_admits_its_lines_and_only_shrinks(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            text = "const Theme& Control::effective_theme() const noexcept {"
            write(root, "src/core/control/control/control.cpp", text + "\n")
            allowance = root / "allow.json"
            allowance.write_text(json.dumps({"allowed": [
                {"file": "src/core/control/control/control.cpp", "text": text}]}), encoding="utf-8")
            self.assertEqual(check_theme_asks.check(root, allowance), 0)
            write(root, "src/core/control/control/control.cpp", "int gone = 0;\n")
            self.assertEqual(check_theme_asks.check(root, allowance), 1)


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
"""Tests for tools/docs_query.py. The class: a query that misses the section
the documentation answers with (a heading or line the parser misread), or
returns text Sphinx does not build (an excluded path). Each check has a
negative control that shows it can fail."""
from __future__ import annotations

import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import docs_query  # noqa: E402

ROOT: Path = Path(__file__).resolve().parents[1]

CONF = '''
exclude_patterns = [
    "_build",
    "README.md",
    "wiki/**",
]
'''

WINDOW_LOOP = """(the-window-loop)=
# Window loop

An idle window has no timer armed.

## Damage collection

The host collects damage and asks the OS to redraw.

```text
# not a heading: inside a fence
```

## Draw and present

The rendered revision becomes the presented revision only through the receipt.
"""

API_PAGE = """.. Generated.

Window, scheduling and dispatch
===============================

The retained window model.

SurfaceRoot
-----------

notify_presented takes the receipt.
"""


def fixture(root: Path) -> Path:
    docs = root / "docs"
    files = {
        "conf.py": CONF,
        "user/the-window-loop.md": WINDOW_LOOP,
        "api/library.window.rst": API_PAGE,
        "README.md": "# Maintainer notes\n\nreceipt receipt receipt\n",
        "wiki/Home.md": "# Wiki\n\nreceipt receipt receipt receipt\n",
    }
    for relative, text in files.items():
        path = docs / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return docs


class DocsQueryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.docs = fixture(Path(self.temporary.name))
        self.sections = docs_query.load_sections(self.docs)

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def headings(self) -> list[tuple[str, str, int]]:
        return [(section.path, section.heading, section.first_line) for section in self.sections]

    def test_headings_and_lines(self) -> None:
        found = self.headings()
        self.assertIn(("docs/user/the-window-loop.md", "Damage collection", 6), found)
        self.assertIn(("docs/user/the-window-loop.md", "Draw and present", 14), found)
        self.assertIn(("docs/api/library.window.rst", "SurfaceRoot", 8), found)
        self.assertIn(("docs/api/library.window.rst", "Window, scheduling and dispatch", 3), found)

    def test_fenced_hash_is_no_heading(self) -> None:
        self.assertNotIn("not a heading: inside a fence", [heading for _, heading, _ in self.headings()])

    def test_fence_negative_control(self) -> None:
        # Without fence tracking the line reads as a heading: the check above can fail.
        lines = WINDOW_LOOP.splitlines()
        naive = [line for line in lines if docs_query.MD_HEADING.match(line)]
        self.assertIn("# not a heading: inside a fence", naive)

    def test_heading_ranks_first(self) -> None:
        hits = docs_query.rank(self.sections, ["draw", "present"], 3)
        self.assertTrue(hits)
        self.assertEqual(hits[0].section.heading, "Draw and present")

    def test_excluded_paths_are_not_returned(self) -> None:
        hits = docs_query.rank(self.sections, ["receipt"], 10)
        paths = {hit.section.path for hit in hits}
        self.assertNotIn("docs/README.md", paths)
        self.assertNotIn("docs/wiki/Home.md", paths)
        self.assertIn("docs/user/the-window-loop.md", paths)

    def test_exclusion_negative_control(self) -> None:
        # With no exclusions the excluded files rank first (they repeat the word):
        # the exclusion check above can fail.
        everything = []
        for path in sorted(self.docs.rglob("*.md")):
            everything.extend(docs_query.split_sections(path.relative_to(self.docs.parent).as_posix(),
                                                        path.read_text(encoding="utf-8")))
        for section in everything:
            section.lowered = section.text.lower()
            section.heading_lowered = section.heading.lower()
            section.title_lowered = section.title.lower()
        paths = {hit.section.path for hit in docs_query.rank(everything, ["receipt"], 10)}
        self.assertIn("docs/wiki/Home.md", paths)

    def test_absent_word_matches_nothing(self) -> None:
        self.assertEqual(docs_query.rank(self.sections, ["zebrafish"], 5), [])
        self.assertEqual(docs_query.main(["--docs", str(self.docs), "zebrafish"]), 1)

    def test_stopwords_alone_match_nothing(self) -> None:
        self.assertEqual(docs_query.rank(self.sections, ["what", "is", "the"], 5), [])

    def test_reads_exclusions_from_conf(self) -> None:
        self.assertEqual(docs_query.read_exclusions(self.docs), ["_build", "README.md", "wiki/**"])


@unittest.skipUnless((ROOT / "docs" / "conf.py").is_file(), "needs the repository's docs/")
class RepositoryTreeTests(unittest.TestCase):
    def test_tree_answers_in_under_a_second(self) -> None:
        started = time.perf_counter()
        hits = docs_query.rank(docs_query.load_sections(ROOT / "docs"), ["window", "loop"], 5)
        elapsed = time.perf_counter() - started
        self.assertTrue(hits)
        self.assertLess(elapsed, 1.0)
        self.assertTrue(any(hit.section.path == "docs/user/the-window-loop.md" for hit in hits))


if __name__ == "__main__":
    unittest.main()

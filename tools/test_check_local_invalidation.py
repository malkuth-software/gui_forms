"""Tests for tools/check_local_invalidation.py (the local-invalidation gate,
roadmap item 12): a local taken from a container and used after the
container's structure changed, in each spelling of the class."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_local_invalidation  # noqa: E402


def found(body: str) -> list[tuple[str, str]]:
    source: str = "void read_index(std::vector<Language>& languages) {\n" + body + "}\n"
    return [(local, container) for local, container, _ in check_local_invalidation.findings_of(source)]


class Caught(unittest.TestCase):
    def test_audit_finding_two(self) -> None:
        self.assertEqual(found("    const std::string_view built_in = languages[0].tag;\n"
                               "    languages.push_back(entry);\n    use(built_in);\n"),
                         [("built_in", "languages")])

    def test_reference_pointer_and_span(self) -> None:
        self.assertEqual(found("    const Language& first = languages[0];\n    languages.emplace_back();\n"
                               "    use(first);\n"), [("first", "languages")])
        self.assertEqual(found("    Language* data = languages.data();\n    languages.resize(9);\n"
                               "    use(data);\n"), [("data", "languages")])
        self.assertEqual(found("    const std::span<const Language> all = languages;\n    languages.clear();\n"
                               "    use(all);\n"), [("all", "languages")])

    def test_member_container(self) -> None:
        source: str = ("void Model::add() {\n    const Row& last = rows_.back();\n    rows_.append_or_throw(Row{});\n"
                       "    use(last);\n}\n")
        self.assertEqual([(local, container) for local, container, _ in
                          check_local_invalidation.findings_of(source)], [("last", "rows_")])

    def test_assignment_changes(self) -> None:
        self.assertEqual(found("    const std::string_view tag = languages[1].tag;\n    languages = other;\n"
                               "    use(tag);\n"), [("tag", "languages")])


class Passed(unittest.TestCase):
    def test_no_use_after_change(self) -> None:
        self.assertEqual(found("    const std::string_view tag = languages[0].tag;\n    use(tag);\n"
                               "    languages.push_back(entry);\n"), [])

    def test_copy_is_not_a_borrow(self) -> None:
        self.assertEqual(found("    const std::string tag = languages[0].tag;\n    languages.push_back(entry);\n"
                               "    use(tag);\n"), [])

    def test_other_container(self) -> None:
        self.assertEqual(found("    const std::string_view tag = languages[0].tag;\n    others.push_back(entry);\n"
                               "    use(tag);\n"), [])

    def test_exemption(self) -> None:
        self.assertEqual(found("    // invalidation: reserved for every entry above\n"
                               "    const std::string_view tag = languages[0].tag;\n"
                               "    languages.push_back(entry);\n    use(tag);\n"), [])

    def test_alias_of_whole_member(self) -> None:
        self.assertEqual(found("    const Settings& settings = model.settings;\n    model.settings = next;\n"
                               "    use(settings);\n"), [])

    def test_comment_is_not_code(self) -> None:
        self.assertEqual(found("    // const std::string_view tag = languages[0].tag;\n"
                               "    languages.push_back(entry);\n    // use(tag);\n"), [])


class Baseline(unittest.TestCase):
    def test_shrink_only(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root: Path = Path(directory)
            source: Path = root / "a.cpp"
            source.write_text("void f(std::vector<int>& items) {\n    const int& first = items[0];\n"
                              "    items.push_back(1);\n    use(first);\n}\n", encoding="utf-8")
            baseline: Path = root / "baseline.txt"
            arguments: list[str] = ["--baseline", str(baseline), str(source)]
            self.assertEqual(check_local_invalidation.main(arguments), 1)
            self.assertEqual(check_local_invalidation.main(["--write-baseline"] + arguments), 0)
            source.write_text("void f() {}\n", encoding="utf-8")
            self.assertEqual(check_local_invalidation.main(arguments), 1)


if __name__ == "__main__":
    unittest.main()

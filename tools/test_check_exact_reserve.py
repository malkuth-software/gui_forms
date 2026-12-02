"""Tests of the exact-reserve smell (tools/check_exact_reserve.py)."""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_exact_reserve  # noqa: E402

EXACT = """
void Table::add(Row row) {
    rows_.reserve(rows_.size() + 1U);
    (*model).items.reserve((*model).items.size() + batch.size());
    owner->cells.reserve(owner->cells.size() + width);
    rows_.push_back(std::move(row));
}
"""

GEOMETRIC = """
// rows_.reserve(rows_.size() + 1U) in a comment does not count.
void Table::add(Row row) {
    gui_forms::detail::reserve_one_more(rows_);
    detail::reserve_more(cells_, width);
    free_.reserve(rows_.size() + 1U);
    rows_.reserve(count);
    const char* text = "rows_.reserve(rows_.size() + 1U)";
    constexpr std::size_t big = 1'000'000;
    rows_.push_back(std::move(row));
}
"""


class ExactReserveSmellTests(unittest.TestCase):
    def run_trigger(self, files, verdicts=None):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            for name, text in files.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            if verdicts is not None:
                path = root / check_exact_reserve.VERDICTS
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(verdicts, encoding="utf-8")
            return check_exact_reserve.check(root)

    def test_flags_each_exact_form(self):
        findings, _ = self.run_trigger({"src/table.cpp": EXACT})
        self.assertEqual(len(findings), 1)
        self.assertIn("src/table.cpp:3, 4, 5: 3 exact reserve(s), 0 reviewed", findings[0])

    def test_geometric_growth_and_other_containers_pass(self):
        findings, notes = self.run_trigger({"src/table.cpp": GEOMETRIC})
        self.assertEqual(findings, [])
        self.assertEqual(notes, [])

    def test_a_verdict_admits_its_count(self):
        findings, _ = self.run_trigger({"src/table.cpp": EXACT}, "src/table.cpp 3  # a fresh table filled once\n")
        self.assertEqual(findings, [])

    def test_a_rise_above_the_verdict_fails(self):
        findings, _ = self.run_trigger({"src/table.cpp": EXACT}, "src/table.cpp 2  # two reviewed\n")
        self.assertEqual(len(findings), 1)

    def test_a_fall_is_noted(self):
        findings, notes = self.run_trigger({"src/table.cpp": GEOMETRIC}, "src/table.cpp 1  # was one\n")
        self.assertEqual(findings, [])
        self.assertEqual(len(notes), 1)

    def test_a_verdict_needs_a_reason(self):
        with self.assertRaises(ValueError):
            self.run_trigger({"src/table.cpp": EXACT}, "src/table.cpp 3\n")

    def test_unscanned_directories_are_ignored(self):
        findings, _ = self.run_trigger({"third_party/table.cpp": EXACT})
        self.assertEqual(findings, [])


if __name__ == "__main__":
    unittest.main()

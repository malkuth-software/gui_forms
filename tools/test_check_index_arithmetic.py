"""Tests for tools/check_index_arithmetic.py (the index-arithmetic gate,
roadmap item 12(f)): computed subscripts and storage pointer offsets
outside the containers, in each spelling of the class."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_index_arithmetic  # noqa: E402


def count(source: str) -> int:
    return len(check_index_arithmetic.findings_of(source))


class Caught(unittest.TestCase):
    def test_audit_findings(self) -> None:
        # Finding 6: an offset of zero minus one.
        self.assertEqual(count("float f(const float* taps, std::size_t offset) { return taps[offset - 1U]; }\n"), 1)
        # Finding 5's shape: one sequence's position into another's storage.
        self.assertEqual(count("void f() { use(above_index[cover + first]); }\n"), 1)
        # A statement word before the subscript is no declaration's type.
        self.assertEqual(count("int f() { throw table[count - 1]; }\nint g() { co_return values[at + 1]; }\n"), 2)

    def test_row_major_and_call_result(self) -> None:
        self.assertEqual(count("void f() { cells[row * columns + column] = 0; }\n"), 1)
        self.assertEqual(count("void f() { use(values[size() - 1]); }\n"), 1)

    def test_storage_offsets(self) -> None:
        self.assertEqual(count("void f() { use(items.data() + start); use(bytes.begin() + 4); "
                               "use(text.end() - 1); }\n"), 3)


class Passed(unittest.TestCase):
    def test_plain_index_and_minted_positions(self) -> None:
        self.assertEqual(count("void f() { use(values[index]); use(table[f(a + b)]); }\n"), 0)

    def test_declared_extents_and_attributes(self) -> None:
        self.assertEqual(count("float scratch[rows * columns];\nint* p = new int[count * 2];\n"
                               "[[nodiscard]] int g();\n"), 0)

    def test_exemption_and_comments(self) -> None:
        self.assertEqual(count("void f() {\n    // index: the kernel checked count + 1 <= size at its head\n"
                               "    use(taps[count + 1]);\n}\n// taps[offset - 1]\n"), 0)


class Baseline(unittest.TestCase):
    def test_counts_shrink_only(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root: Path = Path(directory)
            source: Path = root / "a.cpp"
            source.write_text("void f() { use(v[i + 1]); }\n", encoding="utf-8")
            baseline: Path = root / "baseline.txt"
            arguments: list[str] = ["--baseline", str(baseline), str(source)]
            self.assertEqual(check_index_arithmetic.main(arguments), 1)
            self.assertEqual(check_index_arithmetic.main(["--write-baseline"] + arguments), 0)
            source.write_text("void f() { use(v[i + 1]); use(v[i + 2]); }\n", encoding="utf-8")
            self.assertEqual(check_index_arithmetic.main(arguments), 1)
            source.write_text("void f() {}\n", encoding="utf-8")
            self.assertEqual(check_index_arithmetic.main(arguments), 1)


if __name__ == "__main__":
    unittest.main()

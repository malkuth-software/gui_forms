"""Tests for tools/check_call_outs.py (the call-out gate)."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_call_outs  # noqa: E402


def findings(source: str) -> tuple[list[tuple[str, str]], list[str]]:
    with tempfile.TemporaryDirectory() as directory:
        path: Path = Path(directory) / "sample.cpp"
        path.write_text(source, encoding="utf-8")
        result: tuple[list[tuple[str, str]], list[str]] = check_call_outs.findings_of(path, "sample.cpp")
    return result


class RawSites(unittest.TestCase):
    def test_emit_is_raw(self) -> None:
        raws, _ = findings("void f() {\n    changed_.emit(1);\n}\n")
        self.assertEqual(raws, [("raw", "changed_.emit(1);")])

    def test_handler_and_gate_are_raw(self) -> None:
        raws, _ = findings("void f() {\n    detail::ControlTreeAccess::on_key_down(c, a);\n"
                           "    detail::emit_failing_fast(\"x\", e);\n}\n")
        self.assertEqual(len(raws), 2)

    def test_comment_and_string_are_not(self) -> None:
        raws, _ = findings("// changed_.emit(1);\nconst char* s = \"x.emit(\";\n")
        self.assertEqual(raws, [])

    def test_primitive_is_not_raw(self) -> None:
        raws, _ = findings("bool f() {\n    return detail::call_out(caller, changed_, 1);\n}\n")
        self.assertEqual(raws, [])


class TailPosition(unittest.TestCase):
    def test_last_statement(self) -> None:
        _, tails = findings("void A::f() {\n    x_ = 1;\n    detail::call_out_last(changed_);\n}\n")
        self.assertEqual(tails, [])

    def test_return_of_literal(self) -> None:
        _, tails = findings("bool A::f() {\n    if (x_) {\n        detail::call_out_last(changed_);\n"
                            "        return true;\n    }\n    return false;\n}\n")
        self.assertEqual(tails, [])

    def test_member_use_after(self) -> None:
        _, tails = findings("void A::f() {\n    detail::call_out_last(changed_);\n    x_ = 1;\n}\n")
        self.assertEqual(len(tails), 1)

    def test_inside_loop(self) -> None:
        _, tails = findings("void A::f() {\n    for (int i = 0; i < 2; ++i) {\n"
                            "        detail::call_out_last(changed_);\n    }\n}\n")
        self.assertEqual(len(tails), 1)

    def test_before_else(self) -> None:
        _, tails = findings("void A::f() {\n    if (x_) {\n        detail::call_out_last(changed_);\n"
                            "    } else {\n        x_ = 2;\n    }\n}\n")
        self.assertEqual(len(tails), 1)

    def test_return_of_member(self) -> None:
        _, tails = findings("int A::f() {\n    detail::call_out_last(changed_);\n    return x_;\n}\n")
        self.assertEqual(len(tails), 1)

    def test_in_if_condition(self) -> None:
        _, tails = findings("void A::f() {\n    if (detail::call_out_last_gated(handler_)) {\n"
                            "        return;\n    }\n}\n")
        self.assertEqual(len(tails), 1)

    def test_in_while_condition(self) -> None:
        _, tails = findings("void A::f() {\n    while (detail::call_out_last_relaying(\"x\", handler_)) {\n"
                            "    }\n}\n")
        self.assertEqual(len(tails), 1)

    def test_returned_result(self) -> None:
        _, tails = findings("int A::f() {\n    return detail::call_out_last_gated(handler_, 1);\n}\n")
        self.assertEqual(tails, [])

    def test_wrapped_in_cast(self) -> None:
        _, tails = findings("void A::f() {\n    static_cast<void>(detail::call_out_last_gated(handler_));\n}\n")
        self.assertEqual(tails, [])

    def test_qualified_call_is_checked(self) -> None:
        _, tails = findings("void A::f() {\n    gui_forms::detail::call_out_last(changed_);\n    x_ = 1;\n}\n")
        self.assertEqual(len(tails), 1)


class NoBaseline(unittest.TestCase):
    def test_every_raw_site_fails(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root: Path = Path(directory)
            (root / "src").mkdir()
            (root / "src" / "a.cpp").write_text("void f() {\n    changed_.emit();\n}\n", encoding="utf-8")
            problems: list[str] = check_call_outs.scan(root)
        self.assertEqual(len(problems), 1)


if __name__ == "__main__":
    unittest.main()

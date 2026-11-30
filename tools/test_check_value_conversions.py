"""Tests of the hand-written value conversion smell (tools/check_value_conversions.py)."""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_value_conversions  # noqa: E402

HAND_WRITTEN = """
void set(const BindingValue& value) {
    const stxlib::Optional<bool> held = binding_value_to_bool(value);
    const std::optional<BindingValue> wide = gui_forms::convert_binding_value(value, BindingValueKind::number);
}
"""

THROUGH_AS_TYPE = """
// binding_value_to_bool(value) in a comment does not count.
void set(const BindingValue& value) {
    const std::optional<bool> held = as_type(value, types::boolean);
    const char* text = "convert_binding_value(value, kind)";
    const std::string shown = binding_value_to_string(value);
    const bool member = (*model).binding_value_to_bool(value);
}
"""

DECLARATION = """
GUI_FORMS_API stxlib::Optional<bool> binding_value_to_bool(const BindingValue& value) noexcept;
"""


class ValueConversionSmellTests(unittest.TestCase):
    def run_trigger(self, files, verdicts=None):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            for name, text in files.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            if verdicts is not None:
                (root / "tools").mkdir(exist_ok=True)
                (root / check_value_conversions.VERDICTS).write_text(verdicts, encoding="utf-8")
            return check_value_conversions.check(root)

    def test_hand_written_conversions_are_flagged(self):
        findings, notes = self.run_trigger({"src/a.cpp": HAND_WRITTEN})
        self.assertEqual(len(findings), 2)
        self.assertTrue(any("binding_value_to_bool" in finding for finding in findings))
        self.assertTrue(any("convert_binding_value" in finding for finding in findings))

    def test_as_type_strings_comments_and_display_text_pass(self):
        findings, notes = self.run_trigger({"src/a.cpp": THROUGH_AS_TYPE})
        self.assertEqual(findings, [])

    def test_the_binding_core_and_declarations_pass(self):
        files = {"src/core/binding/value/binding_value.cpp": HAND_WRITTEN, "include/gui_forms/x.hpp": DECLARATION}
        findings, notes = self.run_trigger(files)
        self.assertEqual(findings, [])

    def test_a_verdict_admits_its_count_and_no_more(self):
        verdicts = ("src/a.cpp binding_value_to_bool 1  # reviewed\n"
                    "src/a.cpp convert_binding_value 1  # reviewed\n")
        findings, notes = self.run_trigger({"src/a.cpp": HAND_WRITTEN}, verdicts)
        self.assertEqual(findings, [])
        findings, notes = self.run_trigger({"src/a.cpp": HAND_WRITTEN + HAND_WRITTEN}, verdicts)
        self.assertEqual(len(findings), 2)

    def test_a_fallen_count_is_a_note_not_a_failure(self):
        verdicts = "src/a.cpp binding_value_to_bool 3  # reviewed\nsrc/a.cpp convert_binding_value 1  # reviewed\n"
        findings, notes = self.run_trigger({"src/a.cpp": HAND_WRITTEN}, verdicts)
        self.assertEqual(findings, [])
        self.assertEqual(len(notes), 1)

    def test_a_verdict_without_a_reason_is_refused(self):
        with self.assertRaises(ValueError):
            self.run_trigger({"src/a.cpp": HAND_WRITTEN}, "src/a.cpp binding_value_to_bool 1\n")


if __name__ == "__main__":
    unittest.main()

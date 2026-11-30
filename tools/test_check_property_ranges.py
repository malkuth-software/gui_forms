"""Tests of the declared-range gate (tools/check_property_ranges.py)."""

import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import check_property_ranges  # noqa: E402

SPEC_WITH_RANGE = """
constexpr PropertySpec badge_maximum_spec{
    .name = "maximum",
    .kind = BindingValueKind::unsigned_integer,
    .range = PropertyRange::at_least(1.0),
};
"""

SPEC_WITHOUT_RANGE = """
// .range = PropertyRange::finite() in a comment does not count.
constexpr PropertySpec gauge_spec{
    .name = ".range = PropertyRange::finite()",
    .kind = BindingValueKind::number,
};
"""

SPEC_UNDECLARED = """
constexpr PropertySpec gauge_spec{
    .kind = BindingValueKind::signed_integer,
    .range = PropertyRange::undeclared(),
};
"""

TEXT_SPEC = """
constexpr PropertySpec caption_spec{
    .kind = BindingValueKind::text,
};
"""

DESCRIPTOR_WITH_RANGE = """
PropertyDescriptor make() {
    PropertyDescriptor width;
    width.kind = BindingValueKind::number;
    width.range = PropertyRange::above(0.0, 8.0);
    return width;
}
"""

DESCRIPTOR_WITHOUT_RANGE = """
PropertyDescriptor make() {
    PropertyDescriptor width;
    width.kind = BindingValueKind::number;
    return width;
}
PropertyDescriptor other() {
    PropertyDescriptor width;
    width.kind = BindingValueKind::number;
    width.range = PropertyRange::finite();
    return width;
}
"""

CONSTRUCTED = """
PropertyDescriptor made() {
    PropertyDescriptor track{"track", BindingValueKind::unsigned_integer, "Layout", "", BindingValue{}, Dirty::none};
    track.range = PropertyRange::index_below("tracks", 0.0);
    return track;
}
const PropertyDescriptor& temporary() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        PropertyDescriptor{"span", BindingValueKind::unsigned_integer, "Layout", "", BindingValue{}, Dirty::none},
        PropertyOperations{true, true, false, false});
    return descriptor;
}
"""


class DeclaredRangeGateTests(unittest.TestCase):
    def run_gate(self, source, configs=None):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "src").mkdir()
            (root / "src" / "table.cpp").write_text(source, encoding="utf-8")
            if configs is not None:
                family = root / "tools" / "property_families"
                family.mkdir(parents=True)
                for name, config in configs.items():
                    (family / name).write_text(json.dumps(config), encoding="utf-8")
            findings, specs, configs_read = check_property_ranges.check(root, ["src"])
        return findings

    def test_a_spec_with_a_range_passes(self):
        self.assertEqual(self.run_gate(SPEC_WITH_RANGE), [])

    def test_a_numeric_spec_without_a_range_fails(self):
        findings = self.run_gate(SPEC_WITHOUT_RANGE)
        self.assertEqual(len(findings), 1)
        self.assertIn("gauge_spec", findings[0])

    def test_an_undeclared_range_fails(self):
        self.assertEqual(len(self.run_gate(SPEC_UNDECLARED)), 1)

    def test_a_text_spec_needs_no_range(self):
        self.assertEqual(self.run_gate(TEXT_SPEC), [])

    def test_a_descriptor_variable_with_a_range_passes(self):
        self.assertEqual(self.run_gate(DESCRIPTOR_WITH_RANGE), [])

    def test_a_descriptor_variable_without_a_range_fails_in_its_own_function(self):
        findings = self.run_gate(DESCRIPTOR_WITHOUT_RANGE)
        self.assertEqual(len(findings), 1)
        self.assertIn(":3:", findings[0])

    def test_a_constructed_descriptor_needs_a_range_and_a_temporary_fails(self):
        findings = self.run_gate(CONSTRUCTED)
        self.assertEqual(len(findings), 1)
        self.assertIn("temporary", findings[0])

    def test_a_numeric_config_table_needs_a_range(self):
        configs = {
            "with.json": {"declaring": "Badge", "properties": [
                {"name": "maximum", "table": {"kind": "unsigned_integer", "range": "PropertyRange::at_least(1.0)"}}]},
            "without.json": {"declaring": "Gauge", "properties": [
                {"name": "value", "table": {"kind": "number"}},
                {"name": "caption", "table": {"kind": "text"}}]},
        }
        findings = self.run_gate(TEXT_SPEC, configs)
        self.assertEqual(len(findings), 1)
        self.assertIn("Gauge.value", findings[0])


if __name__ == "__main__":
    unittest.main()

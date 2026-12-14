#!/usr/bin/env python3
"""Tests for the example placement lint (tools/check_example_placement.py):
each form of absolute placement an example can take is found unless its
container is marked, in every place an example lives."""
from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_example_placement as lint  # noqa: E402

MARKED_FORM = """<form xmlns="urn:gui-forms:form:1" id="w" client-size="content">
  <panel id="w.root" placement="absolute">
    <button id="w.ok" text="OK" bounds="8 8 80 28"/>
  </panel>
</form>
"""

UNMARKED_FORM = """<form xmlns="urn:gui-forms:form:1" id="w" client-size="480 140">
  <panel id="w.root">
    <!-- a comment with bounds="1 2 3 4" is not an attribute -->
    <label id="w.status" text="Ready." bounds="24 24 432 32"/>
    <group-box id="w.group" text="G" placement="absolute" bounds="24 60 200 100">
      <check-box id="w.flag" text="F" bounds="8 24 120 24"/>
    </group-box>
  </panel>
</form>
"""

FLOW_FORM = """<form xmlns="urn:gui-forms:form:1" id="w" client-size="content">
  <flex-panel id="w.root" style="flex-direction: column">
    <label id="w.status" text="Ready."/>
    <button id="w.run" text="Run" item-style="width: 90px"/>
  </flex-panel>
</form>
"""


class FormTests(unittest.TestCase):
    def test_marked_container_admits_bounds(self) -> None:
        self.assertEqual(lint.check_form_text(MARKED_FORM, "a.form"), [])

    def test_unmarked_container_is_found_at_its_line(self) -> None:
        findings = lint.check_form_text(UNMARKED_FORM, "a.form")
        # The label (line 4) and the group box (line 5) sit in the unmarked
        # panel; the check box sits in the marked group box.
        self.assertEqual([finding.line for finding in findings], [4, 5])
        self.assertIn("<label>", findings[0].message)

    def test_containers_sized_by_bounds_admit_bounds(self) -> None:
        for kind in sorted(lint.SIZED_BY_BOUNDS):
            form = "\n".join([
                '<grid-panel xmlns="urn:gui-forms:form:1" id="root">',
                f'  <{kind} id="engine" item-style="width: 200px; height: 100px">',
                '    <button id="b" text="B" bounds="0 0 60 24"/>',
                f"  </{kind}>",
                "</grid-panel>",
            ])
            self.assertEqual(lint.check_form_text(form, "a.form"), [], kind)

    def test_flow_has_no_findings(self) -> None:
        self.assertEqual(lint.check_form_text(FLOW_FORM, "a.form"), [])

    def test_bounds_in_a_css_container_is_found(self) -> None:
        fragment = '<flex-panel id="row">\n  <button id="b" text="B" bounds="0 0 90 28"/>\n</flex-panel>\n'
        findings = lint.check_form_text(fragment, "a.md", 10)
        self.assertEqual([finding.line for finding in findings], [11])

    def test_every_absolute_container_kind_is_marked_the_same_way(self) -> None:
        for container in ("panel", "group-box", "scaled-panel", "scaled-group-box", "tab-page", "user-control"):
            marked = f'<{container} id="c" placement="absolute">\n  <label id="l" bounds="0 0 1 1"/>\n</{container}>\n'
            unmarked = f'<{container} id="c">\n  <label id="l" bounds="0 0 1 1"/>\n</{container}>\n'
            outer = f'<panel id="o">\n{marked}</panel>\n'
            self.assertEqual(lint.check_form_text(marked, "a.form"), [], container)
            self.assertEqual(len(lint.check_form_text(unmarked, "a.form")), 1, container)
            # The fragment's own root has no parent in the example; inside
            # an unmarked panel the container's own bounds are not written.
            self.assertEqual(lint.check_form_text(outer, "a.form"), [], container)


class CppTests(unittest.TestCase):
    def test_literal_bounds_calls_are_found(self) -> None:
        text = "\n".join([
            "(*label).set_bounds({20, 20, 380, 28});",
            "(*item).set_requested_bounds(gf::Rect{0.0, 0.0, 600.0, 900.0});",
            "(*item).set_requested_bounds({.x = 1});",
            "(*item).set_requested_bounds(rectangle);",
            "(*item).set_bounds(gf::Rect{-4.0, 0.0, 10.0, 10.0});",
        ])
        findings = lint.check_cpp_text(text, "a.cpp")
        self.assertEqual([finding.line for finding in findings], [1, 2, 5])

    def test_mark_covers_its_block(self) -> None:
        text = "\n".join([
            "// placement: absolute (a Windows Forms port)",   # 1
            "// the next two calls",                            # 2
            "(*a).set_bounds({20, 20, 380, 28});",              # 3
            "(*b).set_bounds({20, 60, 380, 28});",              # 4
            "(*root).add_child(a);",                            # 5
            "(*c).set_bounds({20, 100, 380, 28});",             # 6
            "",                                                 # 7
            "(*d).set_bounds({20, 140, 380, 28});  // placement: absolute",
        ])
        findings = lint.check_cpp_text(text, "a.cpp")
        # A statement ends the block, and so does a blank line.
        self.assertEqual([finding.line for finding in findings], [6])


class MarkdownTests(unittest.TestCase):
    def test_blocks_are_checked_by_language_at_their_lines(self) -> None:
        page = "\n".join([
            "# Page",                                       # 1
            "",                                             # 2
            "```xml",                                       # 3
            '<panel id="p">',                               # 4
            '  <label id="l" bounds="0 0 10 10"/>',         # 5
            "</panel>",                                     # 6
            "```",                                          # 7
            "",                                             # 8
            "```cpp",                                       # 9
            "(*l).set_bounds({0, 0, 10, 10});",             # 10
            "```",                                          # 11
            "",                                             # 12
            "```text",                                      # 13
            "(*l).set_bounds({0, 0, 10, 10});",             # 14
            "```",                                          # 15
        ])
        findings = lint.check_markdown_text(page, "page.md")
        self.assertEqual([finding.line for finding in findings], [5, 10])


class CommandTests(unittest.TestCase):
    def test_exit_status_follows_the_findings(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "good.form").write_text(FLOW_FORM, encoding="utf-8")
            self.assertEqual(lint.main([str(root)]), 0)
            (root / "bad.form").write_text(UNMARKED_FORM, encoding="utf-8")
            self.assertEqual(lint.main([str(root)]), 1)
            self.assertEqual(lint.main([str(root / "missing")]), 2)


if __name__ == "__main__":
    unittest.main()

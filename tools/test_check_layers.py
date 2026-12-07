#!/usr/bin/env python3
"""Tests for check_layers.py: areas, include and name edges, namespace-aware
attribution, the exceptions, the shrink-only baseline, the tracker's
restricted section names, the handover points, and a calibration against the ecosystem audit's
upward class targets."""
from __future__ import annotations

import io
import json
from pathlib import Path
import re
import contextlib
import tempfile
import unittest

import check_layers

TABLE: str = """format = 1
layers = ["threading", "core", "drawing", "controls"]
core_order = ["theme", "control", "window"]
forbidden = []

[paths]
"src/core/threading/" = "threading"
"src/core/drawing/" = "drawing"
"src/core/" = "core"
"src/controls/" = "controls"
"include/gui_forms/drawing/" = "drawing"
"include/gui_forms/controls/" = "controls"

[[exception]]
id = "E2"
from = "core/control"
to = "core/window"
names = ["Window"]
reason = "the back link"

[[exception]]
id = "E6"
from = "threading"
to = "core/*"
include = "src/core/threading/start.hpp -> src/core/failure/fail.hpp"
reason = "header-only fail-fast"
"""

FILES: dict[str, str] = {
    "include/gui_forms/window/window.hpp": "namespace gui_forms {\nclass Window final {\n    struct Inner {};\n};\n}\n",
    "include/gui_forms/theme/theme.hpp": "namespace gui_forms {\nstruct ColourScheme {};\n"
                                         "enum class Tone : int { light };\nusing Shade = int;\n}\n",
    "include/gui_forms/control/control.hpp": '#include "gui_forms/theme/theme.hpp"\nnamespace gui_forms {\n'
                                             "class Control {\n    Window* window_{};\n    ColourScheme scheme_{};\n};\n}\n",
    "include/gui_forms/drawing/font.hpp": "namespace gui_drawing {\nclass Font final {};\n}\n",
    "include/gui_forms/controls/button.hpp": "namespace gui_forms {\nclass Button final {};\n}\n",
    "src/core/theme/theme.cpp": '#include "gui_forms/window/window.hpp"\n#include "../window/helper.hpp"\n'
                                "namespace gui_forms {\n// Window in a comment\n"
                                'const char* text = "Window";\nvoid paint(Control& control) {}\n}\n',
    "src/core/window/helper.hpp": "namespace gui_forms::detail {\nstruct Helper final {};\n}\n",
    "src/core/window/window.cpp": '#include "gui_forms/window/window.hpp"\nnamespace gui_forms {\nTone t;\n}\n',
    "src/core/layout/layout.cpp": "namespace gui_forms {\nstruct Font {};\nvoid f(Font font) {}\n"
                                  "void g(gui_drawing::Font font) {}\n"
                                  "template <typename Button> void h(Button b) {}\n"
                                  "void k(Item& item) { item.Button; item->Button; Window::Inner i; }\n}\n",
    "src/core/failure/fail.hpp": "namespace gui_forms {\n}\n",
    "src/core/threading/start.hpp": '#include "../failure/fail.hpp"\nnamespace gui_forms {\n}\n',
    "src/controls/button.cpp": '#include "gui_forms/window/window.hpp"\nnamespace gui_forms {\nWindow* w;\n}\n',
    "src/core/style/style.cpp": "namespace gf = gui_forms;\nnamespace other {\nusing gui_forms::Shade;\n"
                                "gf::Button* b;\nShade s;\n}\n",
    "include/gui_forms/controls.hpp": '#include "gui_forms/controls/button.hpp"\n',
    "tests/test.cpp": "namespace gui_forms {\nButton b;\n}\n",
}


def make_tree(base: Path, extra: dict[str, str] | None = None) -> Path:
    files = dict(FILES)
    files.update(extra or {})
    for relative, text in files.items():
        path = base / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    (base / "manifests").mkdir(exist_ok=True)
    (base / "manifests" / "layers.toml").write_text(TABLE, encoding="utf-8")
    return base


def run(root: Path, *arguments: str) -> tuple[int, str]:
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        status = check_layers.main([arguments[0], "--root", str(root), *arguments[1:]])
    return status, out.getvalue()


class AreaTests(unittest.TestCase):
    def test_areas(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = make_tree(Path(directory))
            table = check_layers.load_table(root / "manifests" / "layers.toml")
            area = check_layers.area_of
            self.assertEqual(area(root, table, "src/core/window/window.cpp"), check_layers.Area("core", "window"))
            self.assertEqual(area(root, table, "src/core/threading/start.hpp"), check_layers.Area("threading", ""))
            self.assertEqual(area(root, table, "include/gui_forms/theme/theme.hpp"), check_layers.Area("core", "theme"))
            self.assertEqual(area(root, table, "include/gui_forms/controls/button.hpp"), check_layers.Area("controls", ""))
            self.assertIsNone(area(root, table, "include/gui_forms/controls.hpp"))   # umbrella
            self.assertIsNone(area(root, table, "tests/test.cpp"))
            self.assertEqual(check_layers.Area("core", "layout").label(table), "core/*")


class ScanTests(unittest.TestCase):
    def scan(self, extra: dict[str, str] | None = None) -> check_layers.Scan:
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        root = make_tree(Path(self.directory.name), extra)
        return check_layers.scan(root, check_layers.load_table(root / "manifests" / "layers.toml"))

    def test_include_edges(self) -> None:
        result = self.scan()
        theme_window = result.upward["core/theme -> core/window"]
        self.assertEqual(theme_window.include_edges, 2)
        self.assertNotIn("core/window -> core/theme", result.upward)   # downward
        self.assertNotIn("controls -> core/window", result.upward)      # downward between layers
        self.assertNotIn("threading -> core/*", result.upward)          # exception E6

    def test_names_skip_comments_strings_and_members(self) -> None:
        result = self.scan()
        theme_control = result.upward["core/theme -> core/control"]
        self.assertEqual(theme_control.names, {"Control"})
        self.assertNotIn("core/theme -> core/window", {key for key, pair in result.upward.items() if pair.names})

    def test_exception_names(self) -> None:
        result = self.scan()
        self.assertNotIn("core/control -> core/window", result.upward)
        self.assertIn("Window", result.mentions["core/control -> core/window"])

    def test_namespaces(self) -> None:
        result = self.scan()
        # The core's own Font, and gui_drawing::Font named only where qualified.
        drawing = result.upward["core/* -> drawing"]
        self.assertEqual(drawing.names, {"Font"})
        self.assertEqual(drawing.name_edges, 1)
        # A template parameter and members are not the controls' Button; the alias gf:: is.
        style = [example for example in result.upward["core/* -> controls"].examples if "style.cpp" in example]
        self.assertEqual(style, ["name Button in src/core/style/style.cpp"])   # through the alias gf::
        layout = [example for example in result.upward["core/* -> controls"].examples if "layout.cpp" in example]
        self.assertEqual(layout, [])

    def test_using_declaration_and_nested_names(self) -> None:
        result = self.scan()
        # Shade, through `using gui_forms::Shade;` from namespace other: core/* -> core/theme is unranked.
        self.assertIn("Shade", result.mentions["core/* -> core/theme"])
        self.assertNotIn("Inner", result.known.by_name)
        self.assertIn(("gui_forms", "detail"), result.known.by_name["Helper"])

    def test_unranked_core_pairs_are_reported(self) -> None:
        result = self.scan({"src/core/layout/use.cpp": "namespace gui_forms {\nColourScheme c;\n}\n"})
        self.assertIn("core/layout -> core/theme", result.unranked)
        self.assertNotIn("core/* -> core/theme", result.upward)


class BaselineTests(unittest.TestCase):
    def test_record_check_and_growth(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = make_tree(Path(directory))
            status, out = run(root, "check")
            self.assertEqual(status, 1, out)                  # no baseline: every pair is new
            status, out = run(root, "record")
            self.assertEqual(status, 1, out)                  # a rise needs a reason
            status, out = run(root, "record", "--accept-rise", "first record")
            self.assertEqual(status, 0, out)
            recorded = json.loads((root / "manifests" / "layers_baseline.json").read_text(encoding="utf-8"))
            self.assertEqual(recorded["accepted_rise"], "first record")
            self.assertEqual(recorded["pairs"]["core/theme -> core/control"]["names"], ["Control"])
            status, out = run(root, "check")
            self.assertEqual(status, 0, out)
            (root / "src/core/theme/more.cpp").write_text("namespace gui_forms {\nColourScheme c;\nControl* d;\n"
                                                          "}\n", encoding="utf-8")
            (root / "src/core/theme/up.cpp").write_text('#include "gui_forms/control/control.hpp"\n', encoding="utf-8")
            status, out = run(root, "check")
            self.assertEqual(status, 1, out)
            self.assertIn("core/theme -> core/control: include edges 0 -> 1", out)
            self.assertIn("core/theme -> core/control: name edges 1 -> 2", out)
            (root / "src/core/theme/more.cpp").unlink()
            (root / "src/core/theme/up.cpp").unlink()
            (root / "src/core/theme/theme.cpp").write_text("namespace gui_forms {\n}\n", encoding="utf-8")
            status, out = run(root, "check")
            self.assertEqual(status, 0, out)                  # shrinking passes
            status, out = run(root, "record")
            self.assertEqual(status, 0, out)                  # and records without a reason

    def test_new_name_and_forbidden_pair(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = make_tree(Path(directory))
            self.assertEqual(run(root, "record", "--accept-rise", "first")[0], 0)
            (root / "src/core/theme/swap.cpp").write_text("namespace gui_forms {\nWindow* w;\n}\n", encoding="utf-8")
            status, out = run(root, "check")
            self.assertEqual(status, 1)
            self.assertIn("core/theme -> core/window: new names Window", out)
            table = (root / "manifests/layers.toml").read_text(encoding="utf-8")
            (root / "manifests/layers.toml").write_text(
                table.replace("forbidden = []", 'forbidden = ["core/theme -> core/control"]'), encoding="utf-8")
            status, out = run(root, "record", "--accept-rise", "anything")
            self.assertEqual(status, 1)
            self.assertIn("core/theme -> core/control: forbidden", out)


SECTIONS: str = """format = 1

[[name]]
name = "root_records"
declared_in = "include/gui_forms/tracker/record.hpp"
areas = ["core/window"]
files = ["src/core/control/access.hpp"]
reason = "the root's records"

[[name]]
name = "link_of"
declared_in = "include/gui_forms/tracker/record.hpp"
areas = ["*"]
reason = "everyone reads the link"

[[name]]
name = "style_marks"
declared_in = "include/gui_forms/tracker/record.hpp"
areas = ["core/control", "core/layout"]
reason = "the control writes, an unranked area reads"
"""

SECTION_FILES: dict[str, str] = {
    "include/gui_forms/tracker/record.hpp": "namespace gui_forms::detail::tracker {\nclass Record {};\n"
                                            "inline int root_records(Record&) { return 0; }\n"
                                            "inline int link_of(Record&) { return 0; }\n"
                                            "inline int style_marks(Record&) { return 0; }\n}\n",
    "src/core/window/records.cpp": "namespace gui_forms {\nint a = detail::tracker::root_records(r);\n}\n",
    "src/core/control/access.hpp": "namespace gui_forms {\nint b = detail::tracker::root_records(r);\n}\n",
    "src/core/control/marks.cpp": "namespace gui_forms {\nint c = detail::tracker::style_marks(r);\n"
                                  "int d = detail::tracker::link_of(r);\n// root_records in a comment\n"
                                  'const char* e = "root_records";\n}\n',
    "src/core/layout/reader.cpp": "namespace gui_forms {\nint f = detail::tracker::style_marks(r);\n}\n",
}


class SectionTests(unittest.TestCase):
    """The tracker's restricted names: a use outside the manifest's areas and files fails check."""

    def tree(self, extra: dict[str, str] | None = None) -> Path:
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        files = dict(SECTION_FILES)
        files.update(extra or {})
        root = make_tree(Path(self.directory.name), files)
        (root / "manifests" / "tracker_sections.toml").write_text(SECTIONS, encoding="utf-8")
        self.assertEqual(run(root, "record", "--accept-rise", "first")[0], 0)
        return root

    def test_allowed_areas_files_and_everyone(self) -> None:
        root = self.tree()
        status, out = run(root, "check")
        self.assertEqual(status, 0, out)   # window by area, access.hpp by file, link_of by "*", core/layout by sub-area

    def test_use_outside_the_areas_fails(self) -> None:
        root = self.tree({"src/core/theme/peek.cpp":
                          "namespace gui_forms {\nint g = detail::tracker::root_records(r);\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("tracker section: root_records used in src/core/theme/peek.cpp (core/theme); "
                      "allowed: core/window, src/core/control/access.hpp", out)
        self.assertNotIn("marks.cpp", out)   # comments and strings are not uses

    def test_a_name_gone_from_its_declaration_fails(self) -> None:
        root = self.tree({"include/gui_forms/tracker/record.hpp": "namespace gui_forms::detail::tracker {\n"
                                                                  "class Record {};\ninline int link_of(Record&) "
                                                                  "{ return 0; }\ninline int style_marks(Record&) "
                                                                  "{ return 0; }\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("tracker section: root_records is not declared in include/gui_forms/tracker/record.hpp", out)

    def test_no_manifest_no_section_check(self) -> None:
        root = self.tree({"src/core/theme/peek.cpp":
                          "namespace gui_forms {\nint g = detail::tracker::root_records(r);\n}\n"})
        (root / "manifests" / "tracker_sections.toml").unlink()
        status, out = run(root, "check")
        self.assertEqual(status, 0, out)


HANDOVER: str = """format = 1

[[point]]
file = "src/core/window/root.cpp"
functions = ["Root::paint"]
"""

HANDOVER_FILES: dict[str, str] = {
    "src/core/window/root.cpp": "namespace gui_forms {\n"
                                "void Root::require_root_thread(std::string_view operation) {}\n"
                                "void Root::paint() {\n    require_root_thread(\"paint\");\n"
                                "    if (ready) {\n        draw();\n    }\n}\n"
                                "void Root::mark() {\n    // require_root_thread(\"no\") in a comment\n}\n}\n",
    "src/core/control/control.cpp": "namespace gui_forms {\n"
                                    "void Control::require_mutable() {\n    root.require_root_thread(\"x\");\n}\n"
                                    "void Control::measure_for_layout() const {\n"
                                    "    root.require_root_thread(\"y\");\n}\n}\n",
}


class HandoverTests(unittest.TestCase):
    """The handover points: require_root_thread only in listed functions and the always-checking ones."""

    def tree(self, extra: dict[str, str] | None = None) -> Path:
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        files = dict(HANDOVER_FILES)
        files.update(extra or {})
        root = make_tree(Path(self.directory.name), files)
        (root / "manifests" / "handover_points.toml").write_text(HANDOVER, encoding="utf-8")
        self.assertEqual(run(root, "record", "--accept-rise", "first")[0], 0)
        return root

    def test_listed_points_and_the_always_checking_pass(self) -> None:
        root = self.tree()
        status, out = run(root, "check")
        self.assertEqual(status, 0, out)

    def test_a_check_outside_the_points_fails(self) -> None:
        root = self.tree({"src/core/window/mark.cpp": "namespace gui_forms {\n"
                                                      "void Root::mark_dirty(Control& control) {\n"
                                                      "    require_root_thread(\"dirty\");\n}\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("handover point: require_root_thread called in Root::mark_dirty (src/core/window/mark.cpp)",
                      out)

    def test_a_listed_point_without_its_check_fails(self) -> None:
        root = self.tree({"src/core/window/root.cpp": "namespace gui_forms {\nvoid Root::paint() {\n}\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("handover point: Root::paint (src/core/window/root.cpp) is listed but calls "
                      "require_root_thread no more", out)

    def test_the_manifest_printed_is_the_tree_s(self) -> None:
        root = self.tree()
        status, out = run(root, "handover")
        self.assertEqual(status, 0, out)
        self.assertIn('file = "src/core/window/root.cpp"\nfunctions = ["Root::paint"]', out)
        self.assertNotIn("control/control.cpp", out)


E7_ROW: str = """
[[exception]]
id = "E7"
from = "core/theme"
to = "core/control"
names = ["Control"]
headers = ["include/gui_forms/theme/paint.hpp"]
reason = "declarations whose definitions are in core/control"
"""

DECLARATION_FILES: dict[str, str] = {
    "include/gui_forms/theme/paint.hpp": "namespace gui_forms {\nclass Control;\n"
                                         "void paint(const Control& control);\nvoid mark(Control* control);\n}\n",
    "src/core/control/paint_calls.cpp": "namespace gui_forms {\nvoid paint(const Control& control) {}\n}\n",
    "src/core/theme/theme.cpp": "namespace gui_forms {\n}\n",
}


class DeclarationTests(unittest.TestCase):
    """E7: the theme area names Control only in declarations of the listed headers."""

    def tree(self, extra: dict[str, str] | None = None) -> Path:
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        files = dict(DECLARATION_FILES)
        files.update(extra or {})
        root = make_tree(Path(self.directory.name), files)
        (root / "manifests" / "layers.toml").write_text(TABLE + E7_ROW, encoding="utf-8")
        self.assertEqual(run(root, "record", "--accept-rise", "first")[0], 0)
        return root

    def test_declarations_in_the_headers_pass(self) -> None:
        root = self.tree()
        status, out = run(root, "check")
        self.assertEqual(status, 0, out)

    def test_a_theme_source_naming_the_control_fails(self) -> None:
        root = self.tree({"src/core/theme/painting.cpp": "namespace gui_forms {\nint f(Control& c);\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("E7: src/core/theme/painting.cpp names Control; only declarations in "
                      "include/gui_forms/theme/paint.hpp may", out)

    def test_a_header_using_the_control_outside_a_declaration_fails(self) -> None:
        root = self.tree({"include/gui_forms/theme/paint.hpp": "namespace gui_forms {\nclass Control;\n"
                                                               "inline int f() { return sizeof(Control); }\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("E7: include/gui_forms/theme/paint.hpp:3 names Control outside a declaration", out)

    def test_an_inline_definition_naming_the_control_fails(self) -> None:
        root = self.tree({"include/gui_forms/theme/paint.hpp": "namespace gui_forms {\nclass Control;\n"
                                                               "inline void paint(const Control& control) "
                                                               "{ control.repaint(); }\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("E7: include/gui_forms/theme/paint.hpp:3 names Control outside a declaration", out)

    def test_a_cast_or_template_argument_naming_the_control_fails(self) -> None:
        root = self.tree({"include/gui_forms/theme/paint.hpp": "namespace gui_forms {\nclass Control;\n"
                                                               "void paint(const Control& control);\n"
                                                               "inline const Control* held = static_cast<const Control*>"
                                                               "(nullptr);\n"
                                                               "void walk(Span<const Control*> controls);\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("E7: include/gui_forms/theme/paint.hpp:4 names Control outside a declaration", out)
        self.assertIn("E7: include/gui_forms/theme/paint.hpp:5 names Control outside a declaration", out)
        self.assertNotIn("paint.hpp:3", out)

    def test_class_scope_declarations_pass(self) -> None:
        root = self.tree({"include/gui_forms/theme/paint.hpp": "namespace gui_forms {\nclass Control;\n"
                                                               "class Scope final {\npublic:\n"
                                                               "    Scope(const Control& control);\n"
                                                               "private:\n    const Control* control_{};\n};\n}\n"})
        status, out = run(root, "check")
        self.assertEqual(status, 0, out)

    def test_a_theme_source_including_a_control_header_fails(self) -> None:
        root = self.tree({"src/core/theme/painting.cpp": '#include "gui_forms/control/control.hpp"\n'})
        status, out = run(root, "check")
        self.assertEqual(status, 1, out)
        self.assertIn("E7: src/core/theme/painting.cpp includes include/gui_forms/control/control.hpp", out)


class CalibrationTests(unittest.TestCase):
    """The audit's class-level upward targets (tools/check_layers_calibration.json, gui_forms 1.0.6) are
    found by the gate wherever the tree still has them: a name still defined in the target area and still
    written in a source-area file must resolve to that pair (before exceptions)."""

    def test_audit_targets_are_found(self) -> None:
        root = Path(__file__).resolve().parent.parent
        calibration = json.loads((Path(__file__).resolve().parent / "check_layers_calibration.json")
                                 .read_text(encoding="utf-8"))
        table = check_layers.load_table(root / "manifests" / "layers.toml")
        result = check_layers.scan(root, table)
        checked = 0
        missing: list[str] = []
        for pair, names in calibration["pairs"].items():
            source_label, target_label = pair.split(" -> ")
            for name in names:
                areas = {result.known.owners[(namespace, name)].label(table)
                         for namespace in result.known.by_name.get(name, [])}
                if target_label not in areas and not any(area.startswith(target_label + "/") for area in areas):
                    continue   # moved, renamed or ambiguous since the audit
                word = re.compile(r"\b" + name + r"\b")
                sources = [relative for relative, facts in result.facts.items()
                           if (facts.area.label(table) == source_label or
                               (source_label == "core" and facts.area.layer == "core"))
                           and word.search(facts.code)]
                if not sources:
                    continue   # the reference is gone
                checked += 1
                if not any(name in mentioned for key, mentioned in result.mentions.items()
                           if self.matches(key, source_label, target_label)):
                    missing.append(f"{pair}: {name} ({sources[0]})")
        # Each restructure stage removes some of the audit's targets (R1 left 20 in the tree, the
        # layer order with no held control names 10); the floor only shows that the calibration
        # still reaches the tree.
        self.assertGreater(checked, 5)
        self.assertEqual(missing, [])

    @staticmethod
    def matches(key: str, source_label: str, target_label: str) -> bool:
        """Whether a scanned pair is the calibration pair; `core` stands for any core area."""
        source, target = key.split(" -> ")
        source_matches = source == source_label or (source_label == "core" and source.startswith("core"))
        return source_matches and (target == target_label or target.startswith(target_label + "/"))


if __name__ == "__main__":
    unittest.main()

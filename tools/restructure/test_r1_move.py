#!/usr/bin/env python3
"""Tests of tools/restructure/r1_move.py on a small fixture repository.

  python3 -B -m unittest discover -s tools/restructure -p test_r1_move.py
"""
from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r1_move  # noqa: E402

SPLIT_SOURCE = """\
// The window's band (fixture).

#include "gui_forms/window/band/band.hpp"
#include "../helpers/helpers.hpp"

namespace gui_forms {

namespace {

constexpr double default_width = 1.0;

// Both halves call it.
bool any_edge(double width) noexcept {
    return width > 0.0;
}

using HeldWidth = double;
static_assert(sizeof(HeldWidth) == 8);

double root_width() noexcept {
    const HeldWidth width = default_width;
    return any_edge(width) ? width : 0.0;
}

} // namespace

const char* corner_name() noexcept {
    return "square";
}

// --- The surface side -------------------------------------------------------

void SurfaceRoot::refresh_band() {
    width_ = root_width();
}

// --- The window side --------------------------------------------------------

std::vector<int>
Window::band_widths() const {
    return {any_edge(width_) ? 1 : 0};
}

} // namespace gui_forms
"""

WHOLE = {
    "src/core/window/tool_tips/": "src/core/surface_root/tool_tips/",
    "include/gui_forms/window/band/": "include/gui_forms/presentation/band/",
}
SPLIT = {"src/core/window/band/band.cpp": "src/core/surface_root/band/surface_root_band.cpp"}
NAMES = {"src/core/window/band/band.cpp": "src/core/presentation/band/band_names.cpp"}
RULES = {"corner_name": "presentation"}
INCLUDES = {"src/core/window/band/band.cpp": ['#include "gui_forms/presentation/band/band.hpp"']}


def git(root: Path, *arguments: str) -> str:
    return subprocess.run(["git", *arguments], cwd=root, check=True, capture_output=True, text=True).stdout


class R1MoveTests(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name) / "gui_forms"
        self.consumer = Path(self.directory.name) / "consumer"
        files = {
            "src/core/window/band/band.cpp": SPLIT_SOURCE,
            "src/core/window/helpers/helpers.hpp": "#pragma once\n",
            "src/core/window/tool_tips/tips.hpp": '#pragma once\n#include "../helpers/helpers.hpp"\n',
            "src/core/window/tool_tips/tips.cpp": '#include "tips.hpp"\n#include "gui_forms/window/band/band.hpp"\n',
            "src/core/other/user.cpp": '#include "../window/tool_tips/tips.hpp"\n#include <gui_forms/window/band/band.hpp>\n',
            "include/gui_forms/window/band/band.hpp": "#pragma once\n",
            "CMakeLists.txt": "add_library(core\n    src/core/window/band/band.cpp\n    src/core/window/tool_tips/tips.cpp\n)\n",
            "tools/baseline.txt": "src/core/window/band/band.cpp SurfaceRoot::refresh_band 1\n"
                                  "src/core/window/band/band.cpp Window::band_widths 1\n"
                                  "src/core/window/band/band.cpp | return width > 0.0; | note\n",
            "code_integrity_checker/reports/old.md": "src/core/window/tool_tips/tips.cpp\n",
        }
        for repository, contents in ((self.root, files),
                                     (self.consumer, {"app.cpp": '#include "gui_forms/window/band/band.hpp"\n'})):
            for path, text in contents.items():
                (repository / path).parent.mkdir(parents=True, exist_ok=True)
                (repository / path).write_text(text, encoding="utf-8")
            git(repository, "init", "-q")
            git(repository, "add", "-A")
        self.patches = [mock.patch.object(r1_move, "WHOLE", WHOLE), mock.patch.object(r1_move, "SPLIT", SPLIT),
                        mock.patch.object(r1_move, "PRESENTATION_NAMES", NAMES),
                        mock.patch.object(r1_move, "SPLIT_RULES", RULES),
                        mock.patch.object(r1_move, "PRESENTATION_INCLUDES", INCLUDES),
                        mock.patch.object(r1_move, "ROW_TOKENS", {}), mock.patch.object(r1_move, "FILE_EDITS", {})]
        for patch in self.patches:
            patch.start()

    def tearDown(self) -> None:
        for patch in self.patches:
            patch.stop()
        self.directory.cleanup()

    def read(self, path: str, root: Path | None = None) -> str:
        return ((root or self.root) / path).read_text(encoding="utf-8")

    def apply(self) -> None:
        self.assertEqual(r1_move.apply(self.root, [self.consumer], dry_run=False), 0)

    def test_split_sends_each_definition_to_its_half(self) -> None:
        self.apply()
        window = self.read("src/core/window/band/band.cpp")
        root = self.read("src/core/surface_root/band/surface_root_band.cpp")
        names = self.read("src/core/presentation/band/band_names.cpp")
        shared = self.read("src/core/surface_root/band/surface_root_band_shared.hpp")
        self.assertIn("Window::band_widths", window)
        self.assertNotIn("SurfaceRoot::", window)
        self.assertNotIn("root_width", window)
        self.assertNotIn("HeldWidth", window, "a static_assert follows the alias it names")
        self.assertNotIn("using detail::", window, "a shared helper is the header's, with internal linkage")
        self.assertIn('#include "../../surface_root/band/surface_root_band_shared.hpp"', window)
        self.assertIn("SurfaceRoot::refresh_band", root)
        self.assertIn("double root_width()", root)
        self.assertIn("constexpr double default_width", root)
        self.assertIn("static_assert(sizeof(HeldWidth) == 8);", root)
        self.assertNotIn("Window::", root)
        self.assertIn('#include "surface_root_band_shared.hpp"', root)
        self.assertIn('#include "../../window/helpers/helpers.hpp"', root, "relative includes are re-resolved")
        self.assertIn("\nbool any_edge(double width) noexcept {", shared)
        self.assertNotIn("inline bool any_edge", shared)
        self.assertIn("namespace gui_forms {\nnamespace {\n", shared)
        self.assertIn("} // namespace\n} // namespace gui_forms", shared)
        self.assertIn('const char* corner_name()', names)
        self.assertIn('#include "gui_forms/presentation/band/band.hpp"', names)
        self.assertNotIn("--- The surface side", names, "an empty section heading is dropped")

    def test_bodies_are_unchanged(self) -> None:
        self.apply()
        halves = "".join(self.read(path) for path in ("src/core/window/band/band.cpp",
                                                      "src/core/surface_root/band/surface_root_band.cpp",
                                                      "src/core/presentation/band/band_names.cpp"))
        for line in ("    width_ = root_width();", "    return {any_edge(width_) ? 1 : 0};", '    return "square";'):
            self.assertIn(line, halves)

    def test_moves_rewrite_includes_paths_and_consumers(self) -> None:
        self.apply()
        self.assertTrue((self.root / "src/core/surface_root/tool_tips/tips.cpp").exists())
        self.assertFalse((self.root / "include/gui_forms/window/band/band.hpp").exists(), "no forwarding header")
        self.assertIn('#include "../../window/helpers/helpers.hpp"', self.read("src/core/surface_root/tool_tips/tips.hpp"))
        self.assertIn('#include "gui_forms/presentation/band/band.hpp"', self.read("src/core/surface_root/tool_tips/tips.cpp"))
        user = self.read("src/core/other/user.cpp")
        self.assertIn('#include "../surface_root/tool_tips/tips.hpp"', user)
        self.assertIn("#include <gui_forms/presentation/band/band.hpp>", user, "angle includes keep their style")
        self.assertIn('#include "gui_forms/presentation/band/band.hpp"', self.read("app.cpp", self.consumer))
        cmake = self.read("CMakeLists.txt")
        self.assertIn("    src/core/window/band/band.cpp\n    src/core/surface_root/band/surface_root_band.cpp\n"
                      "    src/core/presentation/band/band_names.cpp\n", cmake)
        self.assertIn("src/core/surface_root/tool_tips/tips.cpp", cmake)
        self.assertEqual(self.read("code_integrity_checker/reports/old.md"), "src/core/window/tool_tips/tips.cpp\n",
                         "historical reports stay as written")

    def test_baseline_rows_follow_their_half(self) -> None:
        self.apply()
        rows = self.read("tools/baseline.txt").splitlines()
        self.assertEqual(rows[0], "src/core/surface_root/band/surface_root_band.cpp SurfaceRoot::refresh_band 1")
        self.assertEqual(rows[1], "src/core/window/band/band.cpp Window::band_widths 1")
        self.assertTrue(rows[2].startswith("src/core/surface_root/band/surface_root_band_shared.hpp")
                        or rows[2].startswith("src/core/window/band/band.cpp"), rows[2])

    def test_a_second_apply_changes_nothing(self) -> None:
        self.apply()
        before = git(self.root, "status", "--porcelain") + git(self.root, "diff")
        self.apply()
        self.assertEqual(before, git(self.root, "status", "--porcelain") + git(self.root, "diff"))

    def test_an_unplaced_helper_stops_the_split(self) -> None:
        with mock.patch.object(r1_move, "SPLIT_RULES", {}):
            with self.assertRaises(r1_move.MoveError):
                r1_move.split_file(self.root, "src/core/window/band/band.cpp")


if __name__ == "__main__":
    unittest.main()

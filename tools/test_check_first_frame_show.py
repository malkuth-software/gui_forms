#!/usr/bin/env python3
"""Tests for check_first_frame_show.py (the first-frame show gate): which
native calls show a window on each host, how a show is registered, and that
comments, strings and hides are not shows."""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_first_frame_show  # noqa: E402


def shows(text):
    return [(kind, registered) for _, _, kind, registered in check_first_frame_show.scan_text("x.cpp", text)]


class Calls(unittest.TestCase):
    def test_each_host_show_is_found(self):
        self.assertEqual(shows("ShowWindow(hwnd, SW_SHOWNORMAL);"), [("ShowWindow", False)])
        self.assertEqual(shows("ShowWindowAsync(hwnd, command);"), [("ShowWindow", False)])
        self.assertEqual(shows("SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);"),
                         [("SetWindowPos/SWP_SHOWWINDOW", False)])
        self.assertEqual(shows("XMapRaised(display, window);"), [("XMap", False)])
        self.assertEqual(shows("XMapWindow(display, window);"), [("XMap", False)])
        self.assertEqual(shows("[panel orderFrontRegardless];"), [("orderFront", False)])
        self.assertEqual(shows("[window makeKeyAndOrderFront:nil];"), [("orderFront", False)])
        self.assertEqual(shows("[window orderFront:nil];"), [("orderFront", False)])
        self.assertEqual(shows("[target orderWindow:NSWindowAbove relativeTo:n];"), [("orderFront", False)])
        self.assertEqual(shows("[window setIsVisible:YES];"), [("setIsVisible", False)])
        self.assertEqual(shows("[owner addChildWindow:child ordered:NSWindowAbove];"), [("addChildWindow", False)])

    def test_hides_and_lookalikes_are_not_shows(self):
        self.assertEqual(shows("ShowWindow(hwnd, SW_HIDE);"), [])
        self.assertEqual(shows("XUnmapWindow(display, window);"), [])
        self.assertEqual(shows("[window orderOut:nil];"), [])
        self.assertEqual(shows("[window setIsVisible:NO];"), [])
        self.assertEqual(shows("bool will_show_window();"), [])

    def test_comments_and_strings_are_not_calls(self):
        self.assertEqual(shows("// ShowWindow(hwnd, SW_SHOW);\nconst char* s = \"XMapRaised(d, w)\";"), [])
        self.assertEqual(shows("/* [w orderFront:nil];\n XMapWindow(d, w); */ int x = 0;"), [])


class Registration(unittest.TestCase):
    def test_a_comment_on_the_line_or_just_above_registers(self):
        self.assertEqual(shows("XMapRaised(d, w); // first-frame-show: background set to the frame"),
                         [("XMap", True)])
        text = "// first-frame-show: the first-frame gate\n// more words\n[window orderFront:nil];"
        self.assertEqual(shows(text), [("orderFront", True)])

    def test_a_comment_too_far_above_does_not(self):
        text = "// first-frame-show: the gate\nint a;\nint b;\nint c;\nShowWindow(h, c);"
        self.assertEqual(shows(text), [("ShowWindow", False)])

    def test_an_empty_reason_does_not(self):
        self.assertEqual(shows("// first-frame-show:\nShowWindow(h, c);"), [("ShowWindow", False)])

    def test_a_reason_claiming_an_exemption_does_not(self):
        for reason in ("not gated: a popup", "never gated", "ungated transient", "exempt", "a documented exception"):
            self.assertEqual(shows(f"// first-frame-show: {reason}\n[owner addChildWindow:c ordered:NSWindowAbove];"),
                             [("addChildWindow", False)], reason)

    def test_a_zero_ceiling_turns_the_gate_off_and_never_registers(self):
        text = ("// first-frame-show: the gate\nconst FrameInterval c = popup ? FrameInterval::zero()\n"
                "    : options.ceiling;\nfirst_show.set_ceiling(c);")
        self.assertEqual(shows(text), [("zero first-show ceiling", False)])
        self.assertEqual(shows("FrameInterval c = FrameInterval::zero();\n[view setFirstFrameShowCeiling:c];"),
                         [("zero first-show ceiling", False)])
        self.assertEqual(shows("const FrameInterval c = options.ceiling;\nfirst_show.set_ceiling(c);"), [])


class Gate(unittest.TestCase):
    def test_an_unregistered_show_fails_and_a_registered_one_passes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            host = root / "src" / "surface" / "x11"
            host.mkdir(parents=True)
            (host / "a.cpp").write_text("void f() { XMapRaised(d, w); }\n", encoding="utf-8")
            self.assertEqual(check_first_frame_show.main(["--root", str(root)]), 1)
            (host / "a.cpp").write_text("// first-frame-show: mapped after the frame\nvoid f() { XMapRaised(d, w); }\n",
                                        encoding="utf-8")
            self.assertEqual(check_first_frame_show.main(["--root", str(root)]), 0)

    def test_the_repository_registers_every_show(self):
        self.assertEqual(check_first_frame_show.main([]), 0)


if __name__ == "__main__":
    unittest.main()

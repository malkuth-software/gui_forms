#!/usr/bin/env python3
"""Tests for check_abi_handles.py (the ABI handle gate, audit H6's class)."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_abi_handles  # noqa: E402


class Headers(unittest.TestCase):
    def test_classified_pointers_pass(self):
        text = "typedef struct r { void* reply; void* context; } r;\nvoid f(void* table);\n"
        self.assertEqual(check_abi_handles.header_findings("h.h", text), [])

    def test_unclassified_pointer_fails(self):
        findings = check_abi_handles.header_findings("h.h", "typedef struct r { void* cookie; } r;\n")
        self.assertEqual(len(findings), 1)
        self.assertIn("cookie", findings[0])

    def test_comments_are_not_read(self):
        self.assertEqual(check_abi_handles.header_findings("h.h", "/* void* cookie */ // void* other\n"), [])

    def test_pointer_handle_fails(self):
        findings = check_abi_handles.header_findings("h.h", "typedef struct gf_window_impl* gf_window;\n")
        self.assertEqual(len(findings), 1)
        self.assertEqual(check_abi_handles.header_findings("h.h", "typedef uint64_t gf_window;\n"), [])


class Sources(unittest.TestCase):
    def test_lookup_and_forwarding_pass(self):
        text = ("gf_status body(void* reply, int x) { Entry* e = live_entry(table, reply); return 0; }\n"
                "gf_status GF_CALL slot(void* reply, int x) noexcept { return body(reply, x); }\n")
        self.assertEqual(check_abi_handles.source_findings("a.cpp", text), [])
        guarded = ("gf_status body(void* text) { live_entry(table, text); return 0; }\n"
                   "gf_status GF_CALL slot(void* text) noexcept { return call_slot(s, body, text); }\n")
        self.assertEqual(check_abi_handles.source_findings("a.cpp", guarded), [])

    def test_missing_lookup_fails(self):
        text = "gf_status GF_CALL slot(void* text, int x) noexcept { use(text); return 0; }\n"
        findings = check_abi_handles.source_findings("a.cpp", text)
        self.assertEqual(len(findings), 1)
        self.assertIn("slot", findings[0])

    def test_cast_to_pointer_fails(self):
        text = ("gf_status s(void* reply) { live_entry(t, reply); "
                "auto& r = *static_cast<ModelToolReply*>(reply); return 0; }\n")
        findings = check_abi_handles.source_findings("a.cpp", text)
        self.assertEqual(len(findings), 1)
        self.assertIn("cast", findings[0])


class Tree(unittest.TestCase):
    def test_the_tree_passes(self):
        root = Path(__file__).resolve().parent.parent
        self.assertEqual(check_abi_handles.check(root), [])


if __name__ == "__main__":
    unittest.main()

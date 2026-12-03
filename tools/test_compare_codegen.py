#!/usr/bin/env python3
"""Tests for compare_codegen.py over recorded llvm-objdump and llvm-nm text: per-member bodies, the
Mach-O first-function label, merged linkonce copies, and that a real change is still reported."""
from __future__ import annotations

import unittest

import compare_codegen


def member(name: str, functions: list[tuple[int, str, list[str]]], first_local: bool = False) -> str:
    """llvm-objdump -d text for one archive member; with `first_local`, the first body is printed under
    ltmp0 alone (as Mach-O objdump may), its global name left to llvm-nm."""
    lines = [f"lib.a({name}):\tfile format mach-o arm64", "", "Disassembly of section __TEXT,__text:", ""]
    for index, (address, symbol, body) in enumerate(functions):
        if index == 0 and first_local:
            lines.append(f"{address:016x} <ltmp0>:")
        else:
            lines.append(f"{address:016x} <{symbol}>:")
        lines += [f"     {address + 4 * offset:x}: {instruction}" for offset, instruction in enumerate(body)]
        lines.append("")
    return "\n".join(lines)


def nm_member(name: str, functions: list[tuple[int, str, list[str]]]) -> str:
    lines = ["", f"lib.a({name}):", "0000000000000000 t ltmp0"]
    lines += [f"{address:016x} T {symbol}" for address, symbol, _ in functions]
    return "\n".join(lines)


def digests(members: list[tuple[str, list[tuple[int, str, list[str]]], bool]]) -> dict[str, str]:
    objdump = "\n".join(member(name, functions, first_local) for name, functions, first_local in members)
    nm = "\n".join(nm_member(name, functions) for name, functions, _ in members)
    bodies, _ = compare_codegen.parse(objdump, compare_codegen.global_symbols(nm))
    return compare_codegen.digests(bodies)


ADD: list[str] = ["add x0, x0, x1", "ret"]
SUB: list[str] = ["sub x0, x0, x1", "ret"]
INLINE: list[str] = ["mov x0, #1", "ret"]


class CompareCodegenTests(unittest.TestCase):
    def test_same_code_in_other_members_is_identical(self) -> None:
        before = digests([("a.o", [(0, "_f", ADD), (8, "_g", SUB)], False)])
        after = digests([("a.o", [(0, "_f", ADD)], False), ("b.o", [(0, "_g", SUB)], False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))

    def test_first_function_under_ltmp0_keeps_its_name(self) -> None:
        # The split makes _g first in its new member, where objdump prints it under ltmp0.
        before = digests([("a.o", [(0, "_f", ADD), (8, "_g", SUB)], False)])
        after = digests([("a.o", [(0, "_f", ADD)], True), ("b.o", [(0, "_g", SUB)], True)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))
        self.assertNotIn("ltmp0", after)

    def test_linkonce_copies_merge_whatever_their_count_and_order(self) -> None:
        before = digests([("a.o", [(0, "_f", ADD), (8, "_inline", INLINE)], False)])
        after = digests([("b.o", [(0, "_inline", INLINE)], False),
                         ("a.o", [(0, "_f", ADD), (8, "_inline", INLINE)], False),
                         ("c.o", [(0, "_inline", INLINE)], False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))

    def test_changed_body_is_reported(self) -> None:
        before = digests([("a.o", [(0, "_f", ADD)], False)])
        after = digests([("a.o", [(0, "_f", SUB)], True)])
        self.assertEqual(compare_codegen.compare(before, after), (["_f"], [], []))

    def test_one_changed_linkonce_copy_is_reported(self) -> None:
        before = digests([("a.o", [(0, "_inline", INLINE)], False), ("b.o", [(0, "_inline", INLINE)], False)])
        after = digests([("a.o", [(0, "_inline", INLINE)], False), ("b.o", [(0, "_inline", ADD)], False)])
        self.assertEqual(compare_codegen.compare(before, after), (["_inline"], [], []))

    def test_new_and_removed_functions_are_reported(self) -> None:
        before = digests([("a.o", [(0, "_f", ADD), (8, "_gone", SUB)], False)])
        after = digests([("a.o", [(0, "_f", ADD), (8, "_helper", INLINE)], False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], ["_gone"], ["_helper"]))

    def test_addresses_and_local_labels_are_blanked(self) -> None:
        before = digests([("a.o", [(0, "_f", ["b LBB0_2", "adrp x0, 0x1000", "ret"])], False)])
        after = digests([("a.o", [(16, "_f", ["b LBB3_7", "adrp x0, 0x2000", "ret"])], False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))

    def test_nearest_symbol_annotation_is_blanked(self) -> None:
        # The same adrp and branch, annotated with whichever symbol lies nearest in each layout.
        before = digests([("a.o", [(0, "_f", ["adrp x0, 0x1000 <_g+0x40>", "b 0x20 <_h+0x8>", "bl 0x0 <_k>"])],
                           False)])
        after = digests([("a.o", [(0, "_f", ["adrp x0, 0x2000 <_m+0x10>", "b 0x20 <_n+0x18>", "bl 0x0 <_k>"])],
                          False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))

    def test_adrp_page_at_a_symbol_is_blanked(self) -> None:
        # The page starts exactly at whichever function lies there in each layout.
        before = digests([("a.o", [(0, "_f", ["adrp x0, 0x1000 <_g>", "ldr x0, [x0]", "ret"])], False)])
        after = digests([("a.o", [(0, "_f", ["adrp x0, 0x2000 <_m>", "ldr x0, [x0]", "ret"])], False)])
        self.assertEqual(compare_codegen.compare(before, after), ([], [], []))

    def test_call_to_another_function_is_kept(self) -> None:
        before = digests([("a.o", [(0, "_f", ["bl 0x0 <_k>", "ret"])], False)])
        after = digests([("a.o", [(0, "_f", ["bl 0x0 <_other>", "ret"])], False)])
        self.assertEqual(compare_codegen.compare(before, after), (["_f"], [], []))

    def test_nm_beside_objdump(self) -> None:
        self.assertEqual(compare_codegen.nm_beside("/opt/llvm/bin/llvm-objdump", None), "/opt/llvm/bin/llvm-nm")
        self.assertEqual(compare_codegen.nm_beside("llvm-objdump", None), "llvm-nm")
        self.assertEqual(compare_codegen.nm_beside("llvm-objdump", "/x/nm"), "/x/nm")


if __name__ == "__main__":
    unittest.main()

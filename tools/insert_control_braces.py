#!/usr/bin/env python3
"""Add control-body braces while preserving all other source text."""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
import xml.etree.ElementTree as ElementTree


FORMATTER = os.environ.get("CLANG_FORMAT", shutil.which("clang-format") or "/opt/homebrew/opt/llvm@22/bin/clang-format")
STYLE = "{BasedOnStyle: LLVM, IndentWidth: 4, InsertBraces: true}"
SOURCE_SUFFIXES = {".cc", ".cpp", ".cxx", ".m", ".mm"}
HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".ixx", ".cppm"}


def non_brace_tokens(source):
    return re.sub(rb"[\s{}]+", b"", source)


def else_if_count(source):
    return len(re.findall(rb"\belse\s+if\b", source))


def transform(path, source):
    result = subprocess.run(
        [FORMATTER, "--style=" + STYLE, "--output-replacements-xml", "--assume-filename=" + str(path)],
        input=source.decode("utf-8"),
        check=True,
        capture_output=True,
        text=True,
    )
    replacements = ElementTree.fromstring(result.stdout).findall("replacement")
    edits = []
    for replacement in replacements:
        offset = int(replacement.attrib["offset"])
        length = int(replacement.attrib["length"])
        old = source[offset:offset + length]
        new = (replacement.text or "").encode("utf-8")
        old_braces = old.count(b"{") + old.count(b"}")
        new_braces = new.count(b"{") + new.count(b"}")
        if new_braces <= old_braces:
            continue
        if old.count(b"{") > new.count(b"{") or old.count(b"}") > new.count(b"}"):
            continue
        if non_brace_tokens(old) != non_brace_tokens(new):
            continue
        edits.append((offset, length, new))

    opens_added = sum(new.count(b"{") - source[offset:offset + length].count(b"{") for offset, length, new in edits)
    closes_added = sum(new.count(b"}") - source[offset:offset + length].count(b"}") for offset, length, new in edits)
    if opens_added != closes_added:
        raise RuntimeError(f"unbalanced brace insertions: {path}")

    updated = source
    for offset, length, new in reversed(edits):
        updated = updated[:offset] + new + updated[offset + length:]
    if non_brace_tokens(source) != non_brace_tokens(updated):
        raise RuntimeError(f"non-brace token changed: {path}")
    if else_if_count(source) != else_if_count(updated):
        raise RuntimeError(f"else-if chain changed: {path}")
    return updated, len(edits)


def eligible_files(root, tracked_only):
    tracked = set()
    if tracked_only:
        tracked_output = subprocess.run(["git", "ls-files", "-z"], check=True, capture_output=True).stdout
        tracked = set(tracked_output.decode("utf-8").split("\0"))
    eligible_suffixes = SOURCE_SUFFIXES | HEADER_SUFFIXES
    files = []
    for path in root.rglob("*"):
        path_parts = {part.lower() for part in path.parts}
        if not path.is_file() or path.suffix.lower() not in eligible_suffixes:
            continue
        if "generated" in path_parts or "third_party" in path_parts:
            continue
        if tracked_only and str(path) not in tracked:
            continue
        files.append(path)
    return sorted(files)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--tracked", action="store_true", help="skip untracked files")
    parser.add_argument("--batch-range", nargs=3, metavar=("ROOT", "START", "END"))
    parser.add_argument("files", nargs="*")
    arguments = parser.parse_args()
    if arguments.batch_range:
        root_name, start_text, end_text = arguments.batch_range
        start = int(start_text)
        end = int(end_text)
        if start % 10 or end % 10:
            parser.error("batch range boundaries must be multiples of ten")
        candidates = eligible_files(pathlib.Path(root_name), arguments.tracked)
        files = candidates[start:end]
    else:
        files = [pathlib.Path(filename) for filename in arguments.files]
    if not files:
        parser.error("provide file paths or --batch-range")

    def process(path):
        source = path.read_bytes()
        updated, edit_count = transform(path, source)
        if edit_count == 0 or updated == source:
            return None
        checked, second_edit_count = transform(path, updated)
        if checked != updated or second_edit_count != 0:
            raise RuntimeError(f"transform is not idempotent: {path}")
        if arguments.check:
            return f"would insert braces in {path}"
        path.write_bytes(updated)
        return f"inserted braces in {path}"

    changed = 0
    with ThreadPoolExecutor(max_workers=4) as executor:
        for message in executor.map(process, files):
            if message is not None:
                changed += 1
                print(message)
    return 1 if arguments.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())

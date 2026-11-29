#!/usr/bin/env python3
"""The declared-range gate (STXC H2; ledger B9 P1): every numeric or index
property declares its range.

A property of kind number, signed_integer or unsigned_integer states which
of its values are sane, as constexpr data (PropertyRange, in
include/gui_forms/binding/property_range/property_range.hpp): a range, the
property it depends on, or that its type is the range (whole_type). This
gate fails on any such property that states none, wherever its descriptor
is written:

  spec        a `constexpr PropertySpec <name>{...};` (the table template,
              written by tools/property_codemod.py) whose `.kind` is numeric
              needs a `.range = PropertyRange::<factory>(...)` other than
              undeclared();
  descriptor  a `PropertyDescriptor <variable>` given a numeric kind, by
              assignment (`<variable>.kind = BindingValueKind::number;`) or
              by its constructor, needs `<variable>.range = ...` before the
              function returns it; a numeric descriptor built as a
              temporary has nowhere to put one and fails;
  config      a family config's (tools/property_families/*.json) table of a
              numeric kind needs "range", so regenerating keeps it.

The reader is lexical: it strips comments and string literals before it
looks at code, and reads each function body by its braces. Runtime
registrations (Control::define_bindable_property) are not tables and are
not read; the property-range engine in gui_forms_tests checks every table's
descriptors at run time as well.

Usage:
  python3 -B tools/check_property_ranges.py [--root DIR] [PATH...]
PATHs default to include, src, demo and lab, plus tools/property_families.
Prints one line per finding and exits 1 on any; prints a summary and exits
0 otherwise.
"""

import argparse
import json
import pathlib
import re
import sys

NUMERIC = ("number", "signed_integer", "unsigned_integer")
NUMERIC_PATTERN = "|".join(NUMERIC)
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".mm", ".cc"}
DEFAULT_PATHS = ["include", "src", "demo", "lab"]
CONFIG_DIRECTORY = "tools/property_families"

_SPEC = re.compile(r"\bconstexpr\s+PropertySpec\s+(\w+)\s*\{")
_SPEC_KIND = re.compile(r"\.kind\s*=\s*BindingValueKind::(\w+)")
_SPEC_RANGE = re.compile(r"\.range\s*=\s*PropertyRange::(\w+)\s*\(")
_DECLARATION = re.compile(r"\bPropertyDescriptor\s+(\w+)\s*(;|\{|=)")
_CONSTRUCTED_NUMERIC = re.compile(
    r"\bPropertyDescriptor(?:\s+(\w+))?\s*\{\s*\"[^\"]*\"\s*,\s*BindingValueKind::(" + NUMERIC_PATTERN + r")\b")


def strip_comments_and_strings(text):
    """Blanks comments and the contents of string and character literals,
    keeping offsets and line breaks, so string_views of names stay empty
    quotes and braces in text are not counted."""
    out = []
    index = 0
    length = len(text)
    while index < length:
        character = text[index]
        pair = text[index:index + 2]
        if pair == "//":
            end = text.find("\n", index)
            end = length if end < 0 else end
            out.append(" " * (end - index))
            index = end
            continue
        if pair == "/*":
            end = text.find("*/", index + 2)
            end = length if end < 0 else end + 2
            out.append(re.sub(r"[^\n]", " ", text[index:end]))
            index = end
            continue
        if character in "\"'":
            quote = character
            end = index + 1
            while end < length and text[end] != quote:
                if text[end] == "\\":
                    end += 1
                end += 1
            out.append(quote + " " * (end - index - 1) + quote)
            index = end + 1
            continue
        out.append(character)
        index += 1
    return "".join(out)


def closing_brace(text, open_index):
    depth = 0
    for index in range(open_index, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    return len(text)


def enclosing_body(text, position):
    """The (start, end) of the innermost function-like brace block holding
    `position`: the last `{` before it whose block reaches past it."""
    depth = 0
    for index in range(position - 1, -1, -1):
        if text[index] == "}":
            depth += 1
        elif text[index] == "{":
            if depth == 0:
                return index, closing_brace(text, index)
            depth -= 1
    return 0, len(text)


def line_of(text, position):
    return text.count("\n", 0, position) + 1


def spec_findings(path, code):
    findings = []
    for match in _SPEC.finditer(code):
        open_index = match.end() - 1
        body = code[open_index:closing_brace(code, open_index)]
        kind = _SPEC_KIND.search(body)
        if kind is None or kind.group(1) not in NUMERIC:
            continue
        declared = _SPEC_RANGE.search(body)
        if declared is None or declared.group(1) == "undeclared":
            findings.append(f"{path}:{line_of(code, match.start())}: spec {match.group(1)} "
                            f"({kind.group(1)}) declares no range")
    return findings


def descriptor_findings(path, code):
    findings = []
    numeric_variables = []
    for match in _DECLARATION.finditer(code):
        variable = match.group(1)
        start, end = enclosing_body(code, match.start())
        body = code[match.start():end]
        kind = re.search(r"\b" + variable + r"\.kind\s*=\s*BindingValueKind::(" + NUMERIC_PATTERN + r")\b", body)
        if kind is not None:
            numeric_variables.append((variable, match.start(), end, kind.group(1)))
    for match in _CONSTRUCTED_NUMERIC.finditer(code):
        variable = match.group(1)
        if variable is None:
            findings.append(f"{path}:{line_of(code, match.start())}: a {match.group(2)} descriptor built as a "
                            f"temporary has no range; use a PropertySpec")
            continue
        start, end = enclosing_body(code, match.start())
        numeric_variables.append((variable, match.start(), end, match.group(2)))
    seen = set()
    for variable, start, end, kind in numeric_variables:
        if (variable, start) in seen:
            continue
        seen.add((variable, start))
        body = code[start:end]
        declared = re.search(r"\b" + variable + r"\.range\s*=\s*PropertyRange::(\w+)\s*\(", body)
        if declared is None or declared.group(1) == "undeclared":
            findings.append(f"{path}:{line_of(code, start)}: descriptor {variable} ({kind}) declares no range")
    return findings


def config_findings(path, config):
    findings = []
    for prop in config.get("properties") or []:
        table = prop.get("table") or {}
        if table.get("kind") in NUMERIC and not table.get("range"):
            findings.append(f"{path}: {config.get('declaring', '?')}.{prop.get('name')} ({table['kind']}) "
                            f"has no \"range\"")
    return findings


def source_files(root, paths):
    for name in paths:
        base = root / name
        if base.is_file():
            yield base
            continue
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix in SOURCE_SUFFIXES and path.is_file():
                yield path


def check(root, paths):
    """(findings, specs read, configs read)."""
    findings = []
    specs = 0
    for path in source_files(root, paths):
        text = path.read_text(encoding="utf-8", errors="replace")
        if "PropertySpec" not in text and "PropertyDescriptor" not in text:
            continue
        code = strip_comments_and_strings(text)
        relative = path.relative_to(root).as_posix()
        specs += len(_SPEC.findall(code))
        findings += spec_findings(relative, code)
        findings += descriptor_findings(relative, code)
    configs = 0
    config_directory = root / CONFIG_DIRECTORY
    if config_directory.is_dir():
        for path in sorted(config_directory.glob("*.json")):
            configs += 1
            config = json.loads(path.read_text(encoding="utf-8"))
            findings += config_findings(path.relative_to(root).as_posix(), config)
    return findings, specs, configs


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".")
    parser.add_argument("paths", nargs="*")
    arguments = parser.parse_args(argv)
    root = pathlib.Path(arguments.root).resolve()
    paths = arguments.paths or DEFAULT_PATHS
    findings, specs, configs = check(root, paths)
    for line in findings:
        print(line)
    if findings:
        print(f"check_property_ranges: {len(findings)} numeric properties without a declared range")
        return 1
    print(f"check_property_ranges: ok ({specs} specs, {configs} family configs)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

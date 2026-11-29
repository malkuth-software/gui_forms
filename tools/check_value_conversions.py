#!/usr/bin/env python3
"""The hand-written value conversion smell (STXC H1; ledger B10): a property
value converts through type()/as_type, the one conversion path.

A cell converts with `(*c).visible.as_type(types::string)` (a total
conversion) or `(*c).visible.as_type(type)` (a runtime one, with an optional
result); any other BindingValue converts with the free `as_type(value,
types::int32)` or `as_type(value, type)` (include/gui_forms/binding/
property_type/property_type.hpp). This trigger flags a call to the kind-level
conversion functions below the as_type layer, written outside the binding
core:

  convert_binding_value(...)
  binding_value_to_bool(...), binding_value_to_signed(...),
  binding_value_to_unsigned(...), binding_value_to_number(...)

binding_value_to_string is not flagged: it is the display text of any
value, a total conversion that as_type(types::string) itself uses.

A site that must stay kind-level (it converts to a BindingValueKind that has
no property type, such as one a C ABI caller or a data source names) carries
a reviewed verdict in tools/value_conversion_verdicts.txt: one line per file
and function, `<path> <function> <count>  # <verdict>`. Only new smells fail:
a file whose count of a function rises above its verdict, or a file with
none. A count that falls is reported so the verdict can be lowered.

Usage:
  python3 -B tools/check_value_conversions.py [--root DIR]
Prints one line per finding and exits 1 on any.
"""

import argparse
import pathlib
import re
import sys

SCANNED = ["src", "include", "demo", "examples", "lab", "file_manager_demoboard"]
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".mm", ".cc", ".inl"}
# The binding core: where the kind-level table lives and as_type is built.
CORE = (
    "include/gui_forms/binding/value/",
    "src/core/binding/value/",
    "include/gui_forms/binding/property_type/",
    "src/core/binding/property_type/",
)
FUNCTIONS = (
    "convert_binding_value",
    "binding_value_to_bool",
    "binding_value_to_signed",
    "binding_value_to_unsigned",
    "binding_value_to_number",
)
VERDICTS = "tools/value_conversion_verdicts.txt"

_CALL = re.compile(r"(?<![\w.>:])(?:gui_forms::)?(" + "|".join(FUNCTIONS) + r")\s*\(")
_DECLARATION = re.compile(r"\b(?:stxlib::Optional<[\w:]+>|std::optional<BindingValue>)\s*$")


def strip_comments_and_strings(text):
    """Blanks comments and string and character literals, keeping line breaks."""
    out = []
    index = 0
    length = len(text)
    while index < length:
        pair = text[index:index + 2]
        character = text[index]
        if pair == "//":
            end = text.find("\n", index)
            end = length if end < 0 else end
            out.append(" " * (end - index))
            index = end
        elif pair == "/*":
            end = text.find("*/", index + 2)
            end = length if end < 0 else end + 2
            out.append(re.sub(r"[^\n]", " ", text[index:end]))
            index = end
        elif character in "\"'":
            end = index + 1
            while end < length and text[end] != character:
                end += 2 if text[end] == "\\" else 1
            out.append(character + " " * max(0, min(end, length) - index - 1) + character)
            index = end + 1
        else:
            out.append(character)
            index += 1
    return "".join(out)


def calls(code):
    """(function, line) of each call, skipping declarations of the functions."""
    found = []
    for match in _CALL.finditer(code):
        line_start = code.rfind("\n", 0, match.start()) + 1
        if _DECLARATION.search(code[line_start:match.start()]):
            continue
        found.append((match.group(1), code.count("\n", 0, match.start()) + 1))
    return found


def read_verdicts(path):
    verdicts = {}
    if not path.is_file():
        return verdicts
    for number, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        fields = line.split()
        if len(fields) != 3 or fields[1] not in FUNCTIONS or not fields[2].isdigit():
            raise ValueError(f"{path}:{number}: expected `<path> <function> <count>  # <verdict>`")
        if "#" not in raw:
            raise ValueError(f"{path}:{number}: a verdict needs its reason after #")
        verdicts[(fields[0], fields[1])] = int(fields[2])
    return verdicts


def source_files(root):
    for name in SCANNED:
        base = root / name
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix in SOURCE_SUFFIXES and path.is_file():
                yield path


def check(root):
    """(findings, notes): findings fail; notes report verdicts to lower."""
    verdicts = read_verdicts(root / VERDICTS)
    counts = {}
    lines = {}
    for path in source_files(root):
        relative = path.relative_to(root).as_posix()
        if relative.startswith(CORE):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if not any(function in text for function in FUNCTIONS):
            continue
        for function, line in calls(strip_comments_and_strings(text)):
            key = (relative, function)
            counts[key] = counts.get(key, 0) + 1
            lines.setdefault(key, []).append(line)
    findings = []
    for key in sorted(counts):
        allowed = verdicts.get(key, 0)
        if counts[key] > allowed:
            where = ", ".join(str(line) for line in lines[key])
            findings.append(f"{key[0]}:{where}: {key[1]} called {counts[key]} time(s), {allowed} reviewed; "
                            f"convert with as_type (property_type.hpp) or add a verdict to {VERDICTS}")
    notes = []
    for key in sorted(verdicts):
        if counts.get(key, 0) < verdicts[key]:
            notes.append(f"{key[0]}: {key[1]} now called {counts.get(key, 0)} time(s); "
                         f"lower its verdict ({verdicts[key]}) in {VERDICTS}")
    return findings, notes


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".")
    arguments = parser.parse_args(argv)
    root = pathlib.Path(arguments.root).resolve()
    findings, notes = check(root)
    for line in notes + findings:
        print(line)
    if findings:
        print(f"check_value_conversions: {len(findings)} hand-written value conversion(s)")
        return 1
    print("check_value_conversions: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

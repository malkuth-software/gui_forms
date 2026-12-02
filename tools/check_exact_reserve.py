#!/usr/bin/env python3
"""The exact-reserve smell (STXC wave 2): `v.reserve(v.size() + 1U)` and
`v.reserve(v.size() + n)` before an append.

reserve with exactly the size the next append needs makes a full vector
reallocate on every append, so a run of n appends copies or moves every
element on every append: O(n^2). A BindingTable fill of 100,000 rows took
about a minute that way. Grow geometrically instead, keeping the strong
guarantee, with include/gui_forms/detail/storage_growth.hpp:

  gui_forms::detail::reserve_one_more(v);        // room for one more
  gui_forms::detail::reserve_more(v, n);         // room for n more
  gui_forms::detail::reserve_at_least(v, count); // room for count in all
  gui_forms::detail::reserve_one_more(map);      // an unordered_map's buckets

The exact form is right where the vector cannot keep growing: a fresh
object filled once, a stack whose depth is bounded and whose capacity
survives pops, or a count with a small stated maximum. Such a site carries
a reviewed verdict in tools/exact_reserve_verdicts.txt: one line per file,
`<path> <count>  # <verdict>`. Only new smells fail: a file whose count
rises above its verdict, or a file with none. A count that falls is
reported so the verdict can be lowered.

The trigger matches the same container expression on both sides
(`x.reserve(x.size() + ...)`, `(*p).reserve((*p).size() + ...)`,
`p->reserve(p->size() + ...)`), with comments and literals blanked.

Usage:
  python3 -B tools/check_exact_reserve.py [--root DIR]
Prints one line per finding and exits 1 on any.
"""

import argparse
import pathlib
import re
import sys

SCANNED = ["src", "include", "demo", "examples", "lab", "file_manager_demoboard"]
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".mm", ".cc", ".inl", ".inc"}
VERDICTS = "tools/exact_reserve_verdicts.txt"

# A container expression: a name or a parenthesised dereference, then member
# steps; the same expression must name the size.
_EXPRESSION = r"(?:\(\s*\*\s*[A-Za-z_]\w*\s*\)|[A-Za-z_]\w*)(?:\s*(?:\.|->)\s*[A-Za-z_]\w*)*"
_RESERVE = re.compile(r"(" + _EXPRESSION + r")\s*(?:\.|->)\s*reserve\s*\(\s*(" + _EXPRESSION +
                      r")\s*(?:\.|->)\s*size\s*\(\s*\)\s*\+")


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
        elif character == "'" and index > 0 and (text[index - 1].isalnum() or text[index - 1] == "_"):
            # A digit separator (1'000'000), not a character literal.
            out.append(character)
            index += 1
        elif character in "\"'":
            end = index + 1
            while end < length and text[end] != character and text[end] != "\n":
                end += 2 if text[end] == "\\" else 1
            out.append(character + " " * max(0, min(end, length) - index - 1) + character)
            index = end + 1
        else:
            out.append(character)
            index += 1
    return "".join(out)


def _normal(expression):
    return re.sub(r"\s+", "", expression)


def exact_reserves(code):
    """The line of each exact reserve in already-stripped code."""
    found = []
    for match in _RESERVE.finditer(code):
        if _normal(match.group(1)) != _normal(match.group(2)):
            continue
        found.append(code.count("\n", 0, match.start()) + 1)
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
        if len(fields) != 2 or not fields[1].isdigit():
            raise ValueError(f"{path}:{number}: expected `<path> <count>  # <verdict>`")
        if "#" not in raw or not raw.split("#", 1)[1].strip():
            raise ValueError(f"{path}:{number}: a verdict needs its reason after #")
        verdicts[fields[0]] = int(fields[1])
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
    lines = {}
    for path in source_files(root):
        text = path.read_text(encoding="utf-8", errors="replace")
        if "reserve" not in text:
            continue
        found = exact_reserves(strip_comments_and_strings(text))
        if found:
            lines[path.relative_to(root).as_posix()] = found
    findings = []
    for relative in sorted(lines):
        allowed = verdicts.get(relative, 0)
        count = len(lines[relative])
        if count > allowed:
            where = ", ".join(str(line) for line in lines[relative])
            findings.append(f"{relative}:{where}: {count} exact reserve(s), {allowed} reviewed; grow with "
                            f"detail::reserve_one_more / reserve_more (storage_growth.hpp) or add a verdict "
                            f"to {VERDICTS}")
    notes = []
    for relative in sorted(verdicts):
        count = len(lines.get(relative, []))
        if count < verdicts[relative]:
            notes.append(f"{relative}: {count} exact reserve(s), verdict allows {verdicts[relative]}; lower it")
    return findings, notes


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=str(pathlib.Path(__file__).resolve().parent.parent))
    arguments = parser.parse_args(argv)
    root = pathlib.Path(arguments.root)
    try:
        findings, notes = check(root)
    except ValueError as error:
        print(f"check_exact_reserve: {error}", file=sys.stderr)
        return 2
    for note in notes:
        print(f"note: {note}")
    for finding in findings:
        print(finding)
    print(f"check_exact_reserve: {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""The iteration-append gate (the class of security audit H1, 2026-12-05): no
member list is changed while a loop holds an iterator into it.

H1 was settle_dirty's range-for over pending_local_damage_: the backplane
readers it damaged called mark_present_again, which appended to the same
list, so the loop's iterators dangled when the vector grew. The shape is a
loop over a member container whose body reaches, through calls, a method of
the same class that grows, shrinks or reassigns that container.

What it reads, lexically, from the sources given (settle, layout and draw
live in src/core, src/controls and src/render; the default is all of src):

- method definitions `Class::name(...) {...}` and the members (names
  ending in `_`, the house convention) each one changes directly
  (push_back, emplace_back, insert, emplace, erase, clear, resize,
  pop_back, assign, swap, or `member_ =`);
- calls, by name: an unqualified (or `this->`) call inside a method of a
  class resolves to that class's non-const method of that name, followed
  transitively; a call through another object (`x.name(`) is not followed,
  so the gate sees one class's own re-entry, which is H1's shape;
- iterator loops: `for (... : member_)` and `for (auto it = member_.begin()`
  in a method of a class, where the body changes `member_` directly or
  calls a method of the same class that changes it, transitively.

A loop by position (`for (std::size_t i = 0; i < member_.size(); ++i)`,
re-reading the size and copying the element) is the sanctioned form for a
list that grows while it is walked, and is not flagged. A known site that
is safe for a reason the gate cannot see is listed, with that reason, in
manifests/iteration_append_baseline.txt (shrink-only), as
`file<TAB>Class::method<TAB>member_<TAB>reason`.

python3 -B tools/check_iteration_appends.py [--baseline FILE] [paths...]
"""

import argparse
import re
import sys
from pathlib import Path

CHANGERS = ("push_back", "emplace_back", "push_front", "emplace_front", "insert", "emplace", "erase",
            "clear", "resize", "pop_back", "pop_front", "assign", "swap", "splice", "remove_if")
MEMBER = r"[A-Za-z_]\w*_"
DEFINITION = re.compile(r"(?<![\w:])((?:[A-Za-z_]\w*::)+)(~?[A-Za-z_]\w*)\s*\(")
CHANGE = re.compile(r"(?<![\w.>])(?:this->)?(" + MEMBER + r")\s*(?:\.\s*(?:" + "|".join(CHANGERS) +
                    r")\s*\(|=(?!=))")
CALL = re.compile(r"(?:(?<=this->)|(?<![\w.>:]))([A-Za-z_]\w*)\s*\(")
RANGE_LOOP = re.compile(r"\bfor\s*\(([^;()]*(?:\([^()]*\)[^;()]*)*):\s*(?:this->)?(" + MEMBER + r")\s*\)")
ITERATOR_LOOP = re.compile(r"\bfor\s*\(\s*auto\s+\w+\s*=\s*(?:this->)?(" + MEMBER + r")\s*\.\s*c?begin\s*\(")
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "catch", "static_cast", "reinterpret_cast",
            "const_cast", "dynamic_cast", "decltype", "alignof", "noexcept", "requires"}


def strip_comments(text):
    """The text with comments and literals blanked, offsets kept."""
    def blank(match):
        return re.sub(r"[^\n]", " ", match.group(0))
    pattern = r'//[^\n]*|/\*.*?\*/|R"\((?:.|\n)*?\)"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\''
    return re.sub(pattern, blank, text, flags=re.S)


def matching(code, start, open_char, close_char):
    """The offset just past the bracket matching the one at `start`."""
    depth = 0
    for at in range(start, len(code)):
        if code[at] == open_char:
            depth += 1
        elif code[at] == close_char:
            depth -= 1
            if depth == 0:
                return at + 1
    return len(code)


def definitions(path, code):
    """(class, method, body, body_offset) for each non-const out-of-class
    method definition (a const one changes no member it could iterate)."""
    found = []
    for match in DEFINITION.finditer(code):
        qualifier = match.group(1).rstrip(":").split("::")
        klass = qualifier[-1]
        parameters_end = matching(code, match.end() - 1, "(", ")")
        tail = re.match(r"[^;{}]*?\{", code[parameters_end:])
        if tail is None or re.search(r"[;=]", tail.group(0)[:-1].replace("->", "")):
            continue
        open_brace = parameters_end + tail.end() - 1
        # A constructor's initialiser list may hold braces: skip to the body.
        if tail.group(0).lstrip().startswith(":"):
            continue
        if re.match(r"\s*const\b", tail.group(0)):
            continue
        body_end = matching(code, open_brace, "{", "}")
        found.append((klass, match.group(2), code[open_brace:body_end], open_brace))
    return found


def calls_in(klass, body, methods_by_name):
    """The (class, method) pairs a body may call."""
    called = set()
    for match in CALL.finditer(body):
        name = match.group(1)
        if name in KEYWORDS:
            continue
        if klass in methods_by_name.get(name, ()):
            called.add((klass, name))
    return called


def changed_in(body):
    return {match.group(1) for match in CHANGE.finditer(body)}


def scan(files):
    """Findings as (file, Class::method, member, line)."""
    parsed = []
    for path in files:
        code = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
        for klass, name, body, offset in definitions(path, code):
            parsed.append((path, code, klass, name, body, offset))
    methods_by_name = {}
    direct = {}
    calls = {}
    for _, _, klass, name, body, _ in parsed:
        methods_by_name.setdefault(name, set()).add(klass)
        key = (klass, name)
        direct.setdefault(key, set()).update(changed_in(body))
    for _, _, klass, name, body, _ in parsed:
        calls.setdefault((klass, name), set()).update(calls_in(klass, body, methods_by_name))
    # Transitive changes, kept per class: a method changes its own class's
    # members, and through calls those of the methods it reaches.
    changes = {key: {(key[0], member) for member in members} for key, members in direct.items()}
    grew = True
    while grew:
        grew = False
        for key, callees in calls.items():
            mine = changes.setdefault(key, set())
            before = len(mine)
            for callee in callees:
                mine |= changes.get(callee, set())
            grew = grew or len(mine) != before
    findings = []
    for path, code, klass, name, body, offset in parsed:
        loops = [(m.group(2), m.start()) for m in RANGE_LOOP.finditer(body)]
        loops += [(m.group(1), m.start()) for m in ITERATOR_LOOP.finditer(body)]
        for member, start in loops:
            after = matching(body, body.index("(", start), "(", ")")
            rest = body[after:]
            brace = re.match(r"\s*\{", rest)
            if brace:
                loop_body = rest[:matching(rest, brace.end() - 1, "{", "}")]
            else:
                loop_body = rest[:rest.find(";") + 1]
            hit = member in changed_in(loop_body)
            if not hit:
                for callee in calls_in(klass, loop_body, methods_by_name):
                    if (klass, member) in changes.get(callee, set()):
                        hit = True
                        break
            if hit:
                line = code.count("\n", 0, offset + after) + 1
                findings.append((str(path), f"{klass}::{name}", member, line))
    return findings


def read_baseline(path):
    known = set()
    if path is None or not path.exists():
        return known
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        fields = raw.split("\t")
        known.add((fields[0], fields[1], fields[2]))
    return known


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("paths", nargs="*", default=["src"])
    arguments = parser.parse_args()
    files = []
    for given in arguments.paths:
        root = Path(given)
        files += [root] if root.is_file() else sorted(p for p in root.rglob("*.cpp") if p.is_file())
    known = read_baseline(arguments.baseline)
    findings = scan(files)
    fresh = [f for f in findings if (f[0], f[1], f[2]) not in known]
    seen = {(f[0], f[1], f[2]) for f in findings}
    stale = sorted(k for k in known if k not in seen)
    for file, method, member, line in fresh:
        print(f"{file}:{line}: {method} iterates {member} while its body can change it; "
              "walk it by position or change it after the loop")
    for file, method, member in stale:
        print(f"{file}: baseline line {method} {member} no longer matches; remove it (shrink-only)")
    if fresh or stale:
        return 1
    print(f"check_iteration_appends: {len(files)} files, no list changed under its iterator")
    return 0


if __name__ == "__main__":
    sys.exit(main())

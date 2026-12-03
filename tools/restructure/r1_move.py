#!/usr/bin/env python3
"""R1 of the lower-diagonal restructure: placement moves, scripted, no behaviour change.

The plan is roadmap RESTRUCTURE_PLAN_R1_R5.md, section 2 (coordinator
desk). This script makes the scripted part in one pass over a GUI.Forms
checkout and, optionally, the first-party repositories that consume it:

1. Move: each WHOLE entry (a file or a folder) moves with `git mv`.
2. Split: each SPLIT file is cut at its column-0 items (house style puts
   definitions in column 0 and closes them there). A `SurfaceRoot::`
   definition goes to the surface_root file, a `Window::` definition stays,
   and a file-local helper, type or constant goes with the definitions that
   name it. A helper function both sides name moves into an internal header
   beside the surface_root file, as `inline` with its body unchanged, and
   each side names it with a using-declaration where it stood. A helper
   no definition names goes where SPLIT_RULES says, or the script stops.
   Bodies are never edited and keep their order.
3. Includes: every `#include` that names a moved header is rewritten in its
   own style (relative stays relative, `gui_forms/...` stays public), in the
   moved files too, here and in the consumer repositories.
4. Paths: every tracked text file outside the historical reports has the
   moved paths rewritten (CMake source lists, baselines, docs, manifests);
   a split file's new halves are added beside it in CMake source lists, and
   a baseline row keyed to a split file follows the line it quotes.

No forwarding headers are left at moved public paths (owner decision D3,
2026-11-30): the consumers are rewritten in the same work.

usage:
  r1_move.py --dry-run [--root GUI_FORMS]
  r1_move.py apply [--root GUI_FORMS] [--consumer REPO ...]
A second `apply` changes nothing.
"""
from __future__ import annotations

import argparse
import collections
import dataclasses
import json
import os
from pathlib import Path
import re
import subprocess
import sys

# Old path (a file, or a folder ending in "/") -> new path.
WHOLE: dict[str, str] = {
    "src/core/window/accelerator/": "src/core/surface_root/accelerator/",
    "src/core/window/alerts/": "src/core/surface_root/alerts/",
    "src/core/window/backdrop/window_backdrop_grant.cpp": "src/core/surface_root/backdrop/surface_root_backdrop_grant.cpp",
    "src/core/window/backdrop/backdrop_chain.cpp": "src/core/presentation/backdrop/backdrop_chain.cpp",
    "src/core/window/backplane/": "src/core/surface_root/backplane/",
    "src/core/window/command_route/": "src/core/surface_root/command_route/",
    "src/core/window/engine_inputs/": "src/core/surface_root/engine_inputs/",
    "src/core/window/engine_motion/": "src/core/surface_root/engine_motion/",
    "src/core/window/inspection/": "src/core/surface_root/inspection/",
    "src/core/window/interaction/": "src/core/surface_root/interaction/",
    "src/core/window/model_sign/model_sign_state.hpp": "src/core/surface_root/model_sign/model_sign_state.hpp",
    "src/core/window/overlay/": "src/core/surface_root/overlay/",
    "src/core/window/relative_pointer/": "src/core/surface_root/relative_pointer/",
    "src/core/window/scheduler/": "src/core/surface_root/scheduler/",
    "src/core/window/tool_tips/": "src/core/surface_root/tool_tips/",
    "src/core/window/typography/": "src/core/surface_root/typography/",
    "src/core/window/update_scope/": "src/core/surface_root/update_scope/",
    "src/core/window/viewport/": "src/core/surface_root/viewport/",
    "include/gui_forms/window/presentation/": "include/gui_forms/presentation/",
    "include/gui_forms/window/backdrop/": "include/gui_forms/presentation/backdrop/",
    "include/gui_forms/window/band/": "include/gui_forms/presentation/band/",
    "include/gui_forms/window/interaction/": "include/gui_forms/surface_root/interaction/",
    "include/gui_forms/window/tool_tips/": "include/gui_forms/surface_root/tool_tips/",
    "include/gui_forms/window/update_scope/": "include/gui_forms/surface_root/update_scope/",
    # RuntimeId: the presentation types name it (LiveSurfacePresentation::control).
    "include/gui_forms/control/runtime_id/": "include/gui_forms/types/runtime_id/",
}

# A split file -> where its SurfaceRoot half goes. Its Window half stays.
SPLIT: dict[str, str] = {
    "src/core/window/window.cpp": "src/core/surface_root/surface_root_tree.cpp",
    "src/core/window/lifecycle/window_lifecycle.cpp": "src/core/surface_root/lifecycle/surface_root_lifecycle.cpp",
    "src/core/window/presentation/window_presentation.cpp":
        "src/core/surface_root/presentation/surface_root_presentation.cpp",
    "src/core/window/band/window_band.cpp": "src/core/surface_root/band/surface_root_band.cpp",
    "src/core/window/model_sign/model_veil.cpp": "src/core/surface_root/model_sign/surface_root_model_veil.cpp",
}

# Items no definition in their file names (section 2.3, rule 3): where they go.
PRESENTATION_NAMES: dict[str, str] = {
    "src/core/window/band/window_band.cpp": "src/core/presentation/band/window_band_names.cpp",
}
SPLIT_RULES: dict[str, str] = {
    "window_corner_preference_name": "presentation",
    "window_corner_shape_name": "presentation",
    "window_corner_source_name": "presentation",
    "encode_window_capture_png": "surface_root",
    "PresentationAvailability::to_json": "surface_root",
}
# The header a presentation half includes, instead of its source's list.
PRESENTATION_INCLUDES: dict[str, list[str]] = {
    "src/core/window/band/window_band.cpp": ['#include "gui_forms/presentation/band/window_band.hpp"'],
}

# Rows the follower cannot place from the row alone: a token in the row -> the half.
ROW_TOKENS: dict[str, dict[str, str]] = {
    # vector<Color>::assign is instantiated by x_cursor_image, which moves.
    "src/core/window/model_sign/model_veil.cpp": {"vectorIN9gui_forms5Color": "surface_root"},
}
# Text naming a split file for its SurfaceRoot half (a probe of SurfaceRoot's layout).
FILE_EDITS: dict[str, list[tuple[str, str]]] = {
    "tools/layout_probe/surface_root_layout_probe.py": [
        ("src/core/window/window.cpp", "src/core/surface_root/surface_root_tree.cpp")],
}

HISTORICAL: tuple[str, ...] = ("code_integrity_checker/reports/", "code_integrity_checker/reviews.json",
                               "CHANGELOG.md", "docs/release/", "tools/restructure/")
TEXT_SUFFIXES: tuple[str, ...] = (".hpp", ".cpp", ".mm", ".h", ".inc", ".c", ".m", ".py", ".txt", ".json", ".toml",
                                  ".md", ".rst", ".cmake", ".yml", ".yaml", ".sh", ".in", ".cppm", ".tsv", ".map",
                                  ".exports", ".ps1", ".html", ".cs", ".xml", ".form", ".control", ".theme")
CODE_SUFFIXES: tuple[str, ...] = (".hpp", ".cpp", ".mm", ".h", ".inc", ".c", ".m", ".cppm")

INCLUDE = re.compile(r'^(\s*#\s*(?:include|import)\s*)([<"])([^>"]+)([>"])', re.M)
DEFINITION = re.compile(r"^(?![ \t#/}])(?!namespace\b)(?!using\b)(?!template\s*<[^>]*>\s*$)(?P<head>[^;{}]*?)\b"
                        r"(?P<qual>(?:[A-Z][A-Za-z0-9_]*::)*)(?P<name>~?[A-Za-z_][A-Za-z0-9_]*|operator\s*[^\s(]+)\s*\(")
CLASS_DEFINITION = re.compile(r"^(?:template\s*<.*>\s*)?(?:struct|class|union|enum(?:\s+class)?)\s+"
                              r"(?:GUI_FORMS_API\s+)?(?P<qual>(?:[A-Z][A-Za-z0-9_]*::)*)(?P<name>[A-Za-z_][A-Za-z0-9_]*)\b[^;]*$")
TEMPLATE_HEAD = re.compile(r"^template\s*<.*>\s*$")
IDENTIFIER = re.compile(r"\b[A-Za-z_][A-Za-z0-9_]*\b")
STATEMENT_NAME = re.compile(r"^(?:using\s+(?P<alias>[A-Za-z_]\w*)\s*=|using\s+(?:[\w:]+::)(?P<used>[A-Za-z_]\w*)\s*;|"
                            r"(?:struct|class|union|enum(?:\s+class)?)\s+(?P<forward>[A-Za-z_]\w*)\s*;|"
                            r"(?P<declaration>[^=;{(\[]*?)\b(?P<variable>[A-Za-z_]\w*)\s*(?:=|\{|\[|;|\())")
COMMENTS = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
STRINGS = re.compile(r'"(?:\\.|[^"\\\n])*"')


class MoveError(RuntimeError):
    pass


# -- paths ------------------------------------------------------------------------------------

def moved_path(path: str) -> str | None:
    """The new path of a repository path that a WHOLE entry moves, or None."""
    for old, new in WHOLE.items():
        if old.endswith("/") and path.startswith(old):
            return new + path[len(old):]
        if path == old:
            return new
    return None


def public_moves() -> dict[str, str]:
    """`gui_forms/...` include prefixes of the moved public folders, old -> new."""
    return {old[len("include/"):]: new[len("include/"):] for old, new in WHOLE.items() if old.startswith("include/")}


def git(root: Path, *arguments: str) -> str:
    return subprocess.run(["git", *arguments], cwd=root, check=True, capture_output=True, text=True).stdout


def tracked(root: Path) -> list[str]:
    return [line for line in git(root, "ls-files").splitlines() if line]


# -- the split --------------------------------------------------------------------------------

@dataclasses.dataclass
class Item:
    start: int          # first line (0-based), leading comments included
    end: int            # one past the last line
    owner: str          # "SurfaceRoot", "Window", another qualifier or ""
    symbol: str         # qualified name as written
    name: str           # the name others call it by
    kind: str           # "function", "type" or "statement"
    side: str = ""


def code_of(text: str) -> str:
    return STRINGS.sub('""', COMMENTS.sub(" ", text))


def parse_items(lines: list[str]) -> list[Item]:
    """The column-0 items of a source file: definitions with bodies and namespace-scope statements."""
    items: list[Item] = []
    index = 0
    while index < len(lines):
        line = lines[index]
        if (not line.strip() or line[0] in " \t#}/" or line.startswith("namespace")
                or line.startswith("extern \"C\"")):
            index += 1
            continue
        first = index
        if TEMPLATE_HEAD.match(line):
            index += 1
            line = lines[index]
        # A return type on its own line: read the head with the line that names the function.
        head = line
        while ("(" not in head and not re.search(r"[;{=]", head) and index + 1 < len(lines)
               and not CLASS_DEFINITION.match(head) and head.count("\n") < 3):
            head = head + "\n" + lines[index + 1]
            if "(" in lines[index + 1]:
                break
        flat = " ".join(head.split())
        match = DEFINITION.match(flat) or CLASS_DEFINITION.match(line)
        if match and not line.rstrip().endswith(";"):
            opening = index
            while opening < len(lines) and "{" not in lines[opening] and not lines[opening].rstrip().endswith(";"):
                opening += 1
            if opening < len(lines) and "{" in lines[opening]:
                closing = opening
                if not (lines[opening].rstrip().endswith(("}", "};")) and
                        lines[opening].count("{") == lines[opening].count("}")):
                    closing = opening + 1
                    while closing < len(lines) and not re.match(r"^\};?\s*(//.*)?$", lines[closing]):
                        closing += 1
                if closing >= len(lines):
                    raise MoveError(f"no column-0 closing brace for the item at line {first + 1}")
                qualifier = match.group("qual") or ""
                name = match.group("name")
                kind = "type" if CLASS_DEFINITION.match(line) and not DEFINITION.match(line) else "function"
                owner = qualifier.split("::")[0] if qualifier else ""
                symbol = qualifier + name
                call_name = name if not qualifier or owner in ("SurfaceRoot", "Window") else symbol
                items.append(Item(first, closing + 1, owner, symbol, call_name, kind))
                index = closing + 1
                continue
        # A statement: up to the line that ends it with `;` at brace depth zero.
        depth = 0
        end = index
        while end < len(lines):
            depth += lines[end].count("{") - lines[end].count("}")
            if depth <= 0 and lines[end].rstrip().endswith(";"):
                break
            end += 1
        if end >= len(lines):
            raise MoveError(f"an unterminated statement at line {first + 1}: {lines[first].strip()}")
        text = " ".join(part.strip() for part in lines[first:end + 1])
        named = STATEMENT_NAME.match(text)
        name = ""
        if named:
            name = named.group("alias") or named.group("used") or named.group("forward") or named.group("variable") or ""
        if text.startswith(("static_assert", "using namespace")):
            name = ""
        items.append(Item(first, end + 1, "", name, name, "statement"))
        index = end + 1
    # Leading comments (contiguous, no blank line between) belong to the item below them.
    for item in items:
        while item.start > 0 and lines[item.start - 1].startswith(("//", " *", "/*", " */")):
            item.start -= 1
    return items


def attribute(path: str, items: list[Item], text_of: dict[int, str]) -> None:
    """Gives every item its side: surface_root, window, presentation, shared or both."""
    for item in items:
        if item.owner == "SurfaceRoot":
            item.side = "surface_root"
        elif item.owner == "Window":
            item.side = "window"
        elif item.symbol in SPLIT_RULES or item.name in SPLIT_RULES:
            item.side = SPLIT_RULES.get(item.symbol, SPLIT_RULES.get(item.name, ""))
    named: dict[str, list[Item]] = collections.defaultdict(list)
    for item in items:
        if item.name and not item.side:
            named[item.name].append(item)
    words = {id(item): set(IDENTIFIER.findall(code_of(text_of[id(item)]))) for item in items}
    users: dict[str, set[str]] = collections.defaultdict(set)
    changed = True
    while changed:
        changed = False
        for item in items:
            sides = {item.side} if item.side and item.side not in ("shared", "both") else users.get(item.name, set())
            if not sides:
                continue
            for word in words[id(item)]:
                if word in named and word != item.name and not sides <= users[word]:
                    users[word] |= sides
                    changed = True
    for item in items:
        if item.side:
            continue
        sides = users.get(item.name, set())
        if not item.name:
            # A static_assert or the like: with the items it names, both sides when it names none.
            named_sides = {other.side for other in items
                           if other.name and other.name in words[id(item)] and other is not item}
            named_sides |= {side for word in words[id(item)] if word in named for side in users.get(word, set())}
            named_sides -= {"", "both", "shared"}
            item.side = next(iter(named_sides)) if len(named_sides) == 1 else "both"
        elif len(sides) > 1:
            item.side = "shared" if item.kind == "function" else "both"
        elif sides:
            item.side = next(iter(sides))
        elif item.kind == "statement":
            item.side = "both"
        else:
            raise MoveError(f"{path}: {item.symbol} (line {item.start + 1}) is named by no definition and has no rule")


def drop_empty_namespaces(lines: list[str]) -> list[str]:
    """Removes `namespace {` blocks left with nothing but blank lines, and runs of blank lines."""
    changed = True
    while changed:
        changed = False
        for index, line in enumerate(lines):
            if line.strip() != "namespace {":
                continue
            after = index + 1
            while after < len(lines) and not lines[after].strip():
                after += 1
            if after < len(lines) and re.match(r"^\}\s*//\s*namespace\s*$", lines[after]):
                del lines[index:after + 1]
                changed = True
                break
    # A section heading (`// --- ... ---`) left heading nothing: the next text is another heading or the end.
    section = re.compile(r"^// ---.*-+\s*$")
    kept: list[str] = []
    for index, line in enumerate(lines):
        if section.match(line):
            after = index + 1
            while after < len(lines) and not lines[after].strip():
                after += 1
            if after >= len(lines) or section.match(lines[after]) or lines[after].startswith("}"):
                continue
        kept.append(line)
    out: list[str] = []
    for line in kept:
        if not line.strip() and out and not out[-1].strip():
            continue
        out.append(line)
    return out


def include_block(lines: list[str]) -> tuple[int, int]:
    """The first and one-past-last line of the leading #include lines (with blank lines among them)."""
    first = next((index for index, line in enumerate(lines) if line.startswith("#include")), -1)
    if first < 0:
        return (0, 0)
    last = first
    for index in range(first, len(lines)):
        if lines[index].startswith("#include"):
            last = index
        elif lines[index].strip() and not lines[index].startswith("#"):
            break
    return (first, last + 1)


def rewrite_relative_includes(text: str, old_path: str, new_path: str, root: Path) -> str:
    """Relative includes of a file moving from old_path to new_path, re-resolved from its new folder."""
    def replace(match: re.Match[str]) -> str:
        prefix, opening, target, closing = match.groups()
        if opening != '"' or target.startswith("gui_forms/"):
            return match.group(0)
        resolved = os.path.normpath(os.path.join(os.path.dirname(old_path), target))
        if not (root / resolved).exists() and moved_path(resolved) is None and resolved not in SPLIT:
            return match.group(0)
        resolved = moved_path(resolved) or resolved
        relative = os.path.relpath(resolved, os.path.dirname(new_path))
        return f"{prefix}{opening}{relative}{closing}"
    return INCLUDE.sub(replace, text)


@dataclasses.dataclass
class SplitMap:
    surface_root: str                # the surface_root half
    tokens: dict[str, str]           # ROW_TOKENS of this file, resolved to halves
    lines: dict[str, str]            # normalised source line -> the half holding its first occurrence
    names: dict[str, str]            # file-local item name -> its half, longest first
    members: dict[str, str]          # unqualified member or function name -> its half


@dataclasses.dataclass
class SplitResult:
    outputs: dict[str, str]          # path -> text
    where: SplitMap


def split_file(root: Path, path: str) -> SplitResult | None:
    source = (root / path).read_text(encoding="utf-8")
    lines = source.split("\n")
    items = parse_items(lines)
    if not any(item.owner == "SurfaceRoot" for item in items):
        return None                      # already split
    text_of = {id(item): "\n".join(lines[item.start:item.end]) for item in items}
    attribute(path, items, text_of)
    sr_path = SPLIT[path]
    shared_path = os.path.join(os.path.dirname(sr_path), Path(sr_path).stem + "_shared.hpp")
    presentation_path = PRESENTATION_NAMES.get(path, "")
    sides = ["window", "surface_root"] + (["presentation"] if any(i.side == "presentation" for i in items) else [])
    if "presentation" in sides and not presentation_path:
        raise MoveError(f"{path}: items go to presentation, and the file has no presentation half")
    outputs: dict[str, str] = {}
    shared = [item for item in items if item.side == "shared"]
    for side in sides:
        keep = list(lines)
        for item in sorted(items, key=lambda entry: entry.start, reverse=True):
            if item.side in (side, "both"):
                continue
            removed_end = item.end
            if removed_end < len(keep) and not keep[removed_end].strip():
                removed_end += 1
            keep[item.start:removed_end] = []
        if side == "presentation":
            first, last = include_block(keep)
            keep[first:last] = PRESENTATION_INCLUDES[path]
        if side == "surface_root" and shared:
            first, last = include_block(keep)
            keep.insert(first, f'#include "{Path(shared_path).name}"')
        keep = drop_empty_namespaces(keep)
        target = {"window": path, "surface_root": sr_path, "presentation": presentation_path}[side]
        text = "\n".join(keep)
        if target != path:
            text = rewrite_relative_includes(text, path, target, root)
        outputs[target] = text
    if shared:
        window_lines = outputs[path].split("\n")
        first, _ = include_block(window_lines)
        window_lines.insert(first, '#include "' + os.path.relpath(shared_path, os.path.dirname(path)) + '"')
        outputs[path] = "\n".join(window_lines)
        first, last = include_block(lines)
        header = ["#pragma once", "",
                  f"// The helpers both halves of {Path(path).name} use: the window's ({path}) and the",
                  f"// surface root's ({sr_path}). Split by tools/restructure/r1_move.py (R1), bodies unchanged.",
                  "//",
                  "// They keep the linkage they had in the source's anonymous namespace: each of the two files has its",
                  "// own internal copy, as before the split, so the inliner sees what it saw then (build 1's code",
                  "// comparison: an inline detail:: function was emitted out of line under a new name). Include this",
                  "// header only from those two files.",
                  ""] + [line for line in lines[first:last]] + ["", "namespace gui_forms {", "namespace {", ""]
        for item in shared:
            header += lines[item.start:item.end] + [""]
        header += ["} // namespace", "} // namespace gui_forms", ""]
        outputs[shared_path] = rewrite_relative_includes("\n".join(header), path, shared_path, root)
    half = {"window": path, "surface_root": sr_path, "presentation": presentation_path}
    line_map: dict[str, str] = {}
    name_map: dict[str, str] = {}
    for item in items:
        target = half.get(item.side, path)
        for line in lines[item.start:item.end]:
            if line.strip():
                line_map.setdefault(" ".join(line.split()), target)
        if item.name and item.owner not in ("SurfaceRoot", "Window") and len(item.name) > 3:
            name_map.setdefault(item.name, target)
    names = dict(sorted(name_map.items(), key=lambda pair: -len(pair[0])))
    members: dict[str, str] = {}
    for item in items:
        simple = item.symbol.split("::")[-1]
        if simple:
            members[simple] = half.get(item.side, path) if members.get(simple, half.get(item.side, path)) == \
                half.get(item.side, path) else ""
    return SplitResult(outputs, SplitMap(sr_path, {token: half[side] for token, side in ROW_TOKENS.get(path, {}).items()},
                                         line_map, names, members))


# -- includes and paths -----------------------------------------------------------------------

def rewrite_includes(text: str, path: str, root: Path | None) -> str:
    """Includes of moved headers, in their own style. `root` is GUI.Forms' checkout, or None for a consumer."""
    publics = public_moves()

    def replace(match: re.Match[str]) -> str:
        prefix, opening, target, closing = match.groups()
        if target.startswith("gui_forms/"):
            for old, new in publics.items():
                if target.startswith(old):
                    return f"{prefix}{opening}{new + target[len(old):]}{closing}"
            return match.group(0)
        if root is None or opening != '"':
            return match.group(0)
        resolved = os.path.normpath(os.path.join(os.path.dirname(path), target))
        new = moved_path(resolved)
        if new is None:
            return match.group(0)
        return f"{prefix}{opening}{os.path.relpath(new, os.path.dirname(path))}{closing}"
    return INCLUDE.sub(replace, text)


def rewrite_paths(text: str) -> str:
    """Moved repository paths and public include paths in free text (CMake, baselines, docs, comments)."""
    pairs: list[tuple[str, str]] = []
    for old, new in WHOLE.items():
        pairs.append((old, new))
        if old.startswith("include/"):
            pairs.append((old[len("include/"):], new[len("include/"):]))
    pairs.sort(key=lambda pair: -len(pair[0]))
    pattern = re.compile(r"(?<![\w.])(?:" + "|".join(re.escape(old) for old, _ in pairs) + ")")
    lookup = dict(pairs)

    def replace(match: re.Match[str]) -> str:
        return lookup[match.group(0)]
    # A folder prefix needs nothing after it; a file needs a non-path character after it.
    return pattern.sub(replace, text)


def follow_split_rows(text: str, moved: dict[str, "SplitMap"]) -> str:
    """A row naming a split file moves to the half that now holds what it names.

    In order: the source line it quotes (first occurrence in the original), a
    `SurfaceRoot` member (mangled or not), then the longest file-local item
    name it mentions. A row none of these place stays with the window half.
    """
    if not any(path in text for path in moved):
        return text
    # A JSON record whose "path" is a split file and whose next field names a function.
    for path, where in moved.items():
        def place(match: re.Match[str], where: SplitMap = where, path: str = path) -> str:
            target = where.members.get(match.group(3).split("::")[-1], "") or path
            return match.group(1) + target + match.group(2)
        text = re.sub(r'("path":\s*")' + re.escape(path) + r'(",\s*"(?:function|symbol)":\s*"([^"]+)")', place, text)
    out: list[str] = []
    for line in text.split("\n"):
        for path, where in moved.items():
            if path not in line:
                continue
            target = ""
            for part in re.split(r"\t| \| |\"", line):
                key = " ".join(re.sub(r"\s#\d+\s*$", "", part).split())
                if len(key) > 8 and key in where.lines:
                    target = where.lines[key]
                    break
            if not target and re.search(r"(?<![A-Za-z0-9_])SurfaceRoot(?![A-Za-z0-9_])|(?<![0-9])11SurfaceRoot", line):
                target = where.surface_root
            if not target:
                target = next((half for token, half in where.tokens.items() if token in line), "")
            if not target:
                for name in where.names:
                    plain = r"(?<![A-Za-z0-9_])" + re.escape(name) + r"(?![A-Za-z0-9_])"
                    mangled = r"(?:(?<![0-9])|_N_1)" + str(len(name)) + re.escape(name)
                    if re.search(plain, line) or re.search(mangled, line):
                        target = where.names[name]
                        break
            if target and target != path:
                line = line.replace(path, target)
        out.append(line)
    return "\n".join(out)


def add_split_sources(text: str, halves: dict[str, list[str]]) -> str:
    """CMake: each split file's new halves on the lines after it, in the same indentation."""
    out: list[str] = []
    for line in text.split("\n"):
        out.append(line)
        stripped = line.strip()
        if stripped in halves:
            indent = line[:len(line) - len(line.lstrip())]
            for half in halves[stripped]:
                if f"{indent}{half}" not in text.split("\n"):
                    out.append(f"{indent}{half}")
    return "\n".join(out)


def rekey_warning_baseline(text: str) -> str:
    """tools/warning_baseline.json counts warning sites per directory: moved directories take their keys
    along, and a split file's directory gives its count to each half's directory too (a ceiling, never a
    rise; the next whole build's `update` records the true counts)."""
    data = json.loads(text)
    split_folders = {os.path.dirname(path): [os.path.dirname(half) for half in (SPLIT[path], PRESENTATION_NAMES.get(path))
                                             if half] for path in SPLIT}
    for host, counts in data.get("hosts", {}).items():
        rekeyed: dict[str, int] = {}
        for folder, count in counts.items():
            new = moved_path(folder + "/")
            folder = new.rstrip("/") if new else folder
            rekeyed[folder] = max(rekeyed.get(folder, 0), count)
            for half in split_folders.get(folder, []):
                rekeyed[half] = max(rekeyed.get(half, 0), count)
        data["hosts"][host] = rekeyed
    return json.dumps(data, indent=1) + "\n"


def text_files(root: Path) -> list[str]:
    files: list[str] = []
    for path in tracked(root):
        if path.startswith(HISTORICAL) or not (path.endswith(TEXT_SUFFIXES) or Path(path).name == "CMakeLists.txt"):
            continue
        if (root / path).is_file() and not (root / path).is_symlink():
            files.append(path)
    return files


def plan(root: Path) -> list[tuple[str, str]]:
    moves: list[tuple[str, str]] = []
    for path in tracked(root):
        new = moved_path(path)
        if new is not None:
            moves.append((path, new))
    return moves


def apply(root: Path, consumers: list[Path], dry_run: bool) -> int:
    moves = plan(root)
    splits: dict[str, SplitResult] = {}
    for path in SPLIT:
        if (root / path).exists():
            result = split_file(root, path)
            if result is not None:
                splits[path] = result
    if dry_run:
        for old, new in moves:
            print(f"move\t{old}\t{new}")
        for path, result in splits.items():
            for target, text in result.outputs.items():
                print(f"split\t{path}\t{target}\t{text.count(chr(10)) + 1} lines")
        return 0
    # 1. Moves, with each moved file's relative includes re-resolved from its new folder.
    for old, new in moves:
        (root / new).parent.mkdir(parents=True, exist_ok=True)
        git(root, "mv", old, new)
        if new.endswith(CODE_SUFFIXES):
            text = (root / new).read_text(encoding="utf-8")
            rewritten = rewrite_relative_includes(text, old, new, root)
            if rewritten != text:
                (root / new).write_text(rewritten, encoding="utf-8")
    # 2. Splits.
    halves: dict[str, list[str]] = {}
    moved_lines: dict[str, SplitMap] = {}
    for path, result in splits.items():
        for target, text in result.outputs.items():
            (root / target).parent.mkdir(parents=True, exist_ok=True)
            (root / target).write_text(text, encoding="utf-8")
            if target != path:
                git(root, "add", target)
                if target.endswith((".cpp", ".mm")):
                    halves.setdefault(path, []).append(target)
        moved_lines[path] = result.where
    # 3 and 4. Includes and paths, here and in the consumers.
    for repository, own in [(root, True)] + [(consumer, False) for consumer in consumers]:
        for path in text_files(repository):
            file = repository / path
            text = file.read_text(encoding="utf-8", errors="surrogateescape")
            rewritten = text
            if path.endswith(CODE_SUFFIXES):
                rewritten = rewrite_includes(rewritten, path, repository if own else None)
            if own and not path.endswith(CODE_SUFFIXES):
                rewritten = follow_split_rows(rewritten, moved_lines)
            rewritten = rewrite_paths(rewritten)
            if own and path == "tools/warning_baseline.json":
                rewritten = rekey_warning_baseline(rewritten)
            if own:
                for before, after in FILE_EDITS.get(path, []):
                    rewritten = rewritten.replace(before, after)
            if own and (Path(path).name == "CMakeLists.txt" or path.endswith(".cmake")):
                rewritten = add_split_sources(rewritten, halves)
            if rewritten != text:
                file.write_text(rewritten, encoding="utf-8", errors="surrogateescape")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", nargs="?", choices=("apply",))
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--consumer", type=Path, action="append", default=[],
                        help="a consumer repository whose includes and paths follow the moves")
    arguments = parser.parse_args(argv)
    if not arguments.dry_run and arguments.command != "apply":
        parser.error("say apply, or --dry-run")
    try:
        return apply(arguments.root.resolve(), [consumer.resolve() for consumer in arguments.consumer],
                     arguments.dry_run)
    except MoveError as error:
        print(f"r1_move: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

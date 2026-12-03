#!/usr/bin/env python3
"""The layering gate (STXC audit summary R5): no reference points up the layer table.

The table is manifests/layers.toml: the library layers lowest first (level
A), the seven core areas lowest first (level B) and the named exceptions.
The baseline, manifests/layers_baseline.json, holds per upward pair the
include-edge count, the (file, name) edge count and the sorted name set; it
only shrinks. Pure Python over the source tree: no build tree, no compiler.

What counts (roadmap RESTRUCTURE_PLAN_R1_R5.md, section 1.1):
- an `#include "..."` of a header in a higher area;
- a type name (class, struct, union, enum or alias at namespace scope) that
  a higher area's header defines, named in a file, with comments and string
  literals removed.
A name is attributed through namespaces: a declaration counts where it is
visible from the referencing code, by the enclosing namespaces of the use,
its explicit `ns::` qualifier, `using namespace`, `using ns::Name` and
namespace aliases (so gui_drawing::Font is not a core Font). A name after
`.`, `->` or `Class::` is a member and not counted; a name declared nested
in a class, or at one (namespace, name) in two areas, is ambiguous and not
counted either. Umbrella headers (include/gui_forms/*.hpp) aggregate and are
exempt; tests, tools, demos and docs are consumers at the top and are not
read.

The tracker's sections (refactor stage 1): manifests/tracker_sections.toml
names the functions and types that reach a section of a control's tracker
record, and the named conversions, with the areas (by this gate's labels,
or core/<sub> for an unranked core area) and the files allowed to use
each. A use anywhere else in the gated code fails `check`, and so does a
name that is no longer in the file the manifest says declares it.

The handover points (refactor stage C, 2.5): manifests/handover_points.toml
lists, per file, the functions that may call require_root_thread: the
public entries checked once on behalf of everything they reach. Besides
them only Control::require_mutable, Control::verify_dispose_thread,
Control::measure_for_layout and require_root_thread's own definition and
forwards may call it. A call in any other function fails `check`, and so
does a listed function that no longer calls it. The enclosing function is
found lexically: the last function definition head before the call.

Commands:
- check: exit 1 when a pair's include or name count grows, a pair gains a
  name, a forbidden pair holds anything, or a restricted tracker name is
  used outside its areas;
- record: rewrite the baseline when nothing grew; a rise needs
  --accept-rise "<reason>";
- report: print every upward pair, and the unranked core areas' mutual
  references, without failing;
- handover: print the handover-point manifest the tree has now (to write
  manifests/handover_points.toml after a deliberate change).
"""
from __future__ import annotations

import argparse
import bisect
import collections
import dataclasses
import json
import os
from pathlib import Path
import re
import sys
import time
import tomllib

SOURCE_SUFFIXES: tuple[str, ...] = (".hpp", ".cpp", ".mm", ".h", ".inc")
HEADER_SUFFIXES: tuple[str, ...] = (".hpp", ".h")
UNRANKED_CORE: str = "core/*"

COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
STRING = re.compile(r'R"([^(\s]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', re.S)
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)
PREPROCESSOR = re.compile(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", re.M)
# Scope events: a namespace opening (named, nested or anonymous), extern "C",
# any other brace.
SCOPE = re.compile(r"\bnamespace\s+(?:\[\[[^\]]*\]\]\s*)?([A-Za-z_][\w:]*)?\s*\{|\bextern\s*\"\"\s*\{|[{}]")
DECLARATION = re.compile(
    r"\b(?:class|struct|union|enum(?:\s+class|\s+struct)?)\s+"
    r"(?:(?:GUI_FORMS_API|GUI_DRAWING_API|alignas\([^)]*\))\s+|\[\[[^\]]*\]\]\s*)*"
    r"([A-Z][A-Za-z0-9_]*)\b(?!\s*::)\s*(?:final\b\s*)?(?:\{|:(?!:))")
ALIAS = re.compile(r"\busing\s+([A-Z][A-Za-z0-9_]*)\s*=")
USING_NAMESPACE = re.compile(r"\busing\s+namespace\s+(::)?([A-Za-z_][\w:]*)\s*;")
USING_NAME = re.compile(r"\busing\s+(::)?((?:[A-Za-z_]\w*::)+)([A-Z][A-Za-z0-9_]*)\s*;")
TEMPLATE_HEAD = re.compile(r"\btemplate\s*<([^<>]*(?:<[^<>]*>[^<>]*)*)>")
TEMPLATE_PARAMETER = re.compile(r"\b(?:typename|class)\s*(?:\.\.\.)?\s*([A-Z][A-Za-z0-9_]*)\b")
NAMESPACE_ALIAS = re.compile(r"\bnamespace\s+([A-Za-z_]\w*)\s*=\s*(::)?([A-Za-z_][\w:]*)\s*;")
TYPE_NAME = re.compile(r"\b[A-Z][A-Za-z0-9_]*\b")
WORD_BEFORE = re.compile(r"([A-Za-z_]\w*)\s*$")


@dataclasses.dataclass(frozen=True)
class LayerException:
    identifier: str
    source: str
    target: str
    names: frozenset[str]
    include: str
    reason: str
    # A declarations-only exception (E7): the headers whose public
    # declarations may name `names`, only in declarations; every other file of
    # the source area may name none of them.
    headers: frozenset[str] = frozenset()
    declarations_only: bool = False


@dataclasses.dataclass
class Table:
    layers: list[str]
    core_order: list[str]
    paths: dict[str, str]
    exceptions: list[LayerException]
    forbidden: set[str]


def load_table(path: Path) -> Table:
    with path.open("rb") as handle:
        data = tomllib.load(handle)
    exceptions: list[LayerException] = []
    for row in data.get("exception", []):
        exceptions.append(LayerException(row["id"], row["from"], row["to"], frozenset(row.get("names", [])),
                                     row.get("include", ""), row["reason"], frozenset(row.get("headers", [])),
                                     "headers" in row))
    return Table(list(data["layers"]), list(data["core_order"]), dict(data["paths"]), exceptions,
                 set(data.get("forbidden", [])))


@dataclasses.dataclass(frozen=True)
class Area:
    layer: str
    core: str

    def label(self, table: Table) -> str:
        if self.layer != "core":
            return self.layer
        return "core/" + self.core if self.core in table.core_order else UNRANKED_CORE


def area_of(root: Path, table: Table, relative: str) -> Area | None:
    """The area of a repository-relative path, or None outside the gated code."""
    parts = relative.split("/")
    if len(parts) < 3:
        return None
    if parts[0] == "include" and parts[1] == "gui_forms" and len(parts) == 3:
        return Area("abi", "") if relative.endswith(".h") else None
    best = ""
    for prefix in table.paths:
        if (relative == prefix or (prefix.endswith("/") and relative.startswith(prefix))) and len(prefix) > len(best):
            best = prefix
    if parts[0] == "src":
        if not best:
            return None
        layer = table.paths[best]
        if layer != "core":
            return Area(layer, "")
        if parts[1] == "platform":
            return Area("core", "platform")
        sub = parts[2] if len(parts) > 3 else os.path.splitext(parts[2])[0]
        return Area("core", sub)
    if parts[0] == "include" and parts[1] == "gui_forms":
        if best:
            return Area(table.paths[best], "")
        folder = parts[2]
        if len(parts) > 4 and (root / "src" / "controls" / folder / parts[3]).is_dir():
            return Area("controls", "")
        if (root / "src" / "controls" / folder).is_dir() and not (root / "src" / "core" / folder).is_dir():
            return Area("controls", "")
        return Area("core", folder)
    return None


def upward(table: Table, source: Area, target: Area) -> bool:
    if source.layer not in table.layers or target.layer not in table.layers:
        return False
    source_rank = table.layers.index(source.layer)
    target_rank = table.layers.index(target.layer)
    if source_rank != target_rank:
        return target_rank > source_rank
    if source.layer == "core" and source.core in table.core_order and target.core in table.core_order:
        return table.core_order.index(target.core) > table.core_order.index(source.core)
    return False


def strip(text: str) -> str:
    """Comments, string literals and preprocessor lines blanked, offsets kept."""
    def blank(match: re.Match[str]) -> str:
        return re.sub(r"[^\n]", " ", match.group(0))
    text = COMMENT.sub(blank, text)
    text = STRING.sub(lambda match: '"' + " " * (len(match.group(0)) - 2) + '"', text)
    return PREPROCESSOR.sub(blank, text)


class Scopes:
    """The namespace path and whether the code is at namespace scope, at any offset of one file."""

    def __init__(self, code: str) -> None:
        self.offsets: list[int] = [0]
        self.states: list[tuple[tuple[str, ...], bool]] = [((), True)]
        stack: list[tuple[str, int]] = []   # (kind, namespace parts pushed)
        path: list[str] = []
        for match in SCOPE.finditer(code):
            token = match.group(0)
            if token == "}":
                if stack:
                    kind, pushed = stack.pop()
                    if kind == "namespace" and pushed:
                        del path[len(path) - pushed:]
            elif token.startswith("namespace"):
                name = match.group(1) or ""
                pieces = [piece for piece in name.split("::") if piece and piece != "inline"]
                path.extend(pieces)
                stack.append(("namespace", len(pieces)))
            elif token.startswith("extern"):
                stack.append(("namespace", 0))
            else:
                stack.append(("block", 0))
            at_namespace_scope = all(kind == "namespace" for kind, _ in stack)
            self.offsets.append(match.end())
            self.states.append((tuple(path), at_namespace_scope))

    def at(self, offset: int) -> tuple[tuple[str, ...], bool]:
        return self.states[bisect.bisect_right(self.offsets, offset) - 1]


@dataclasses.dataclass
class FileFacts:
    area: Area
    code: str
    scopes: Scopes
    includes: list[str]
    directives: list[tuple[str, ...]]
    using_names: dict[str, tuple[str, ...]]
    aliases: dict[str, tuple[str, ...]]
    template_parameters: set[str]
    local: set[tuple[tuple[str, ...], str]] = dataclasses.field(default_factory=set)


def split_path(text: str) -> tuple[str, ...]:
    return tuple(piece for piece in re.split(r"\s*::\s*", text.strip()) if piece)


def prefix_of(code: str, start: int) -> tuple[bool, tuple[str, ...], bool]:
    """What precedes the name at `start`: (a member access, the qualifier, rooted at ::)."""
    position = start
    qualifier: list[str] = []
    while True:
        cursor = position
        while cursor > 0 and code[cursor - 1] in " \t\n":
            cursor -= 1
        if cursor >= 1 and code[cursor - 1] == ".":
            return (not qualifier, (), False)
        if cursor >= 2 and code[cursor - 2:cursor] == "->":
            return (not qualifier, (), False)
        if cursor < 2 or code[cursor - 2:cursor] != "::":
            return (False, tuple(reversed(qualifier)), False)
        cursor -= 2
        match = WORD_BEFORE.search(code, max(0, cursor - 200), cursor)
        if match is None:
            return (False, tuple(reversed(qualifier)), True)
        qualifier.append(match.group(1))
        position = match.start(1)


def gather(root: Path, table: Table) -> dict[str, FileFacts]:
    facts: dict[str, FileFacts] = {}
    for top in ("src", "include"):
        for directory, _, names in os.walk(root / top):
            for name in sorted(names):
                if not name.endswith(SOURCE_SUFFIXES):
                    continue
                relative = (Path(directory) / name).relative_to(root).as_posix()
                area = area_of(root, table, relative)
                if area is None:
                    continue
                raw = (Path(directory) / name).read_text(encoding="utf-8", errors="replace")
                includes = [match.group(1) for match in INCLUDE.finditer(COMMENT.sub(" ", raw))]
                code = strip(raw)
                aliases = {match.group(1): split_path(match.group(3)) for match in NAMESPACE_ALIAS.finditer(code)}
                code_without_aliases = NAMESPACE_ALIAS.sub(lambda match: " " * len(match.group(0)), code)
                facts[relative] = FileFacts(
                    area, code_without_aliases, Scopes(code_without_aliases), includes,
                    [split_path(match.group(2)) for match in USING_NAMESPACE.finditer(code)],
                    {match.group(3): split_path(match.group(2)) for match in USING_NAME.finditer(code)}, aliases,
                    {parameter.group(1) for head in TEMPLATE_HEAD.finditer(code)
                     for parameter in TEMPLATE_PARAMETER.finditer(head.group(1))})
    return facts


@dataclasses.dataclass
class Declarations:
    """Namespace-scope type names: (namespace, name) -> its one area, and the ambiguous names."""
    owners: dict[tuple[tuple[str, ...], str], Area]
    by_name: dict[str, list[tuple[str, ...]]]


def declarations(facts: dict[str, FileFacts]) -> Declarations:
    found: dict[tuple[tuple[str, ...], str], set[Area]] = collections.defaultdict(set)
    nested: set[str] = set()
    local: set[tuple[tuple[str, ...], str]] = set()
    for relative, file in facts.items():
        header = relative.endswith(HEADER_SUFFIXES)
        for pattern in (DECLARATION, ALIAS):
            for match in pattern.finditer(file.code):
                path, at_namespace_scope = file.scopes.at(match.start())
                if not at_namespace_scope:
                    nested.add(match.group(1))
                elif header:
                    found[(path, match.group(1))].add(file.area)
                else:
                    local.add((path, match.group(1)))
                    file.local.add((path, match.group(1)))
    owners: dict[tuple[tuple[str, ...], str], Area] = {}
    by_name: dict[str, list[tuple[str, ...]]] = collections.defaultdict(list)
    for key, areas in found.items():
        if len(areas) != 1 or key[1] in nested or key in local:
            continue
        owners[key] = next(iter(areas))
        by_name[key[1]].append(key[0])
    return Declarations(owners, dict(by_name))


def resolve(file: FileFacts, path: tuple[str, ...], qualifier: tuple[str, ...], rooted: bool,
            name: str, known: Declarations) -> Area | None:
    """The area of the declaration `qualifier::name` means at namespace `path`, or None.

    The innermost enclosing namespace that declares the name wins, as in C++
    lookup; a type the file itself declares there hides the headers' one. A
    using-declaration names its namespace; using-directives add theirs at the
    outermost step. Two areas at one step are ambiguous.
    """
    if name in file.template_parameters or name not in known.by_name:
        return None
    if qualifier and qualifier[0] in file.aliases:
        qualifier = file.aliases[qualifier[0]] + qualifier[1:]
        rooted = True
    if rooted:
        steps: list[list[tuple[str, ...]]] = [[qualifier]]
    elif not qualifier and name in file.using_names:
        used = file.using_names[name]
        steps = [[path[:depth] + used] for depth in range(len(path), -1, -1)]
    else:
        steps = [[path[:depth] + qualifier] for depth in range(len(path), -1, -1)]
        if not qualifier and file.directives:
            steps.append([path[:depth] + directive for directive in file.directives
                          for depth in range(len(path), -1, -1)])
    for namespaces in steps:
        if any((namespace, name) in file.local for namespace in namespaces):
            return None
        areas = {known.owners[(namespace, name)] for namespace in namespaces if (namespace, name) in known.owners}
        if len(areas) == 1:
            return next(iter(areas))
        if areas:
            return None
    return None


def resolve_include(root: Path, relative: str, include: str) -> str | None:
    if include.startswith("gui_forms/"):
        target = "include/" + include
        return target if (root / target).exists() else None
    target = os.path.normpath(os.path.join(os.path.dirname(relative), include))
    if (root / target).exists():
        return target
    if (root / "include" / include).exists():
        return "include/" + include
    return None


@dataclasses.dataclass
class Pair:
    include_edges: int = 0
    name_edges: int = 0
    names: set[str] = dataclasses.field(default_factory=set)
    examples: list[str] = dataclasses.field(default_factory=list)


def exempt_name(table: Table, source: str, target: str, name: str) -> bool:
    return any(row.source == source and row.target == target and name in row.names for row in table.exceptions)


def exempt_include(table: Table, edge: str) -> bool:
    return any(row.include == edge for row in table.exceptions)


@dataclasses.dataclass
class Scan:
    files: int
    seconds: float
    upward: dict[str, Pair]
    unranked: dict[str, Pair]
    known: Declarations
    mentions: dict[str, set[str]]
    facts: dict[str, FileFacts]


def scan(root: Path, table: Table) -> Scan:
    started = time.monotonic()
    facts = gather(root, table)
    known = declarations(facts)
    upward_pairs: dict[str, Pair] = collections.defaultdict(Pair)
    unranked: dict[str, Pair] = collections.defaultdict(Pair)
    mentions: dict[str, set[str]] = collections.defaultdict(set)
    for relative, file in facts.items():
        source = file.area
        source_label = source.label(table)
        for include in file.includes:
            target_path = resolve_include(root, relative, include)
            if target_path is None:
                continue
            target = area_of(root, table, target_path)
            if target is None or not upward(table, source, target):
                continue
            edge = f"{relative} -> {target_path}"
            if exempt_include(table, edge):
                continue
            pair = upward_pairs[f"{source_label} -> {target.label(table)}"]
            pair.include_edges += 1
            pair.examples.append("include " + edge)
        seen: set[str] = set()
        for match in TYPE_NAME.finditer(file.code):
            name = match.group(0)
            if name not in known.by_name:
                continue
            member, qualifier, rooted = prefix_of(file.code, match.start())
            if member or (qualifier and qualifier[-1][:1].isupper()):
                continue   # a member, or Class::Name: the class is counted where it is named
            path, _ = file.scopes.at(match.start())
            target = resolve(file, path, qualifier, rooted, name, known)
            if target is None:
                continue
            target_label = target.label(table)
            if name not in seen:
                mentions[f"{source_label} -> {target_label}"].add(name)
            if name in seen:
                continue
            seen.add(name)
            if upward(table, source, target):
                if exempt_name(table, source_label, target_label, name):
                    continue
                pair = upward_pairs[f"{source_label} -> {target_label}"]
            elif (source.layer == target.layer == "core" and source.core != target.core
                  and UNRANKED_CORE in (source_label, target_label)):
                pair = unranked[f"core/{source.core} -> core/{target.core}"]
            else:
                continue
            pair.name_edges += 1
            pair.names.add(name)
            pair.examples.append(f"name {name} in {relative}")
    return Scan(len(facts), round(time.monotonic() - started, 2), dict(upward_pairs), dict(unranked), known,
                dict(mentions), facts)


@dataclasses.dataclass(frozen=True)
class RestrictedName:
    """A name only some areas may use: a tracker section's function or type, or a named conversion."""
    name: str
    declared_in: str
    areas: frozenset[str]
    files: frozenset[str]
    reason: str


def load_sections(path: Path) -> list[RestrictedName]:
    with path.open("rb") as handle:
        data = tomllib.load(handle)
    names: list[RestrictedName] = []
    for row in data.get("name", []):
        names.append(RestrictedName(row["name"], row["declared_in"], frozenset(row.get("areas", [])),
                                    frozenset(row.get("files", [])), row["reason"]))
    return names


def section_problems(result: Scan, table: Table, names: list[RestrictedName]) -> list[str]:
    """Each use of a restricted name outside its areas and files, and each name missing where it is declared.

    A use is the whole word in a gated file with comments and string literals
    removed; the declaring file may always use its own names. An area matches
    by its label (core/control, core/*) or, inside core, by core/<sub>; "*"
    admits every area.
    """
    problems: list[str] = []
    for restricted in names:
        word = re.compile(r"\b" + re.escape(restricted.name) + r"\b")
        declared = result.facts.get(restricted.declared_in)
        if declared is None or not word.search(declared.code):
            problems.append(f"tracker section: {restricted.name} is not declared in {restricted.declared_in}")
        if "*" in restricted.areas:
            continue
        for relative, file in sorted(result.facts.items()):
            if relative == restricted.declared_in or relative in restricted.files:
                continue
            if not word.search(file.code):
                continue
            labels = {file.area.label(table)}
            if file.area.layer == "core" and file.area.core:
                labels.add("core/" + file.area.core)
            if labels & restricted.areas:
                continue
            allowed = ", ".join(sorted(restricted.areas | restricted.files)) or "nowhere else"
            problems.append(f"tracker section: {restricted.name} used in {relative} ({file.area.label(table)}); "
                            f"allowed: {allowed}")
    return problems


CLASS_OR_NAMESPACE_BRACE = re.compile(r"\b(?:class|struct|union|enum|namespace)\b")


def outside_function_bodies(code: str, offset: int) -> bool:
    """Whether `offset` lies at namespace or class scope: every brace open there opens a namespace, a class,
    a struct, a union, an enumeration or an extern block (told by the text since the previous `;`, `{` or
    `}`), never a function body or an initializer."""
    stack: list[bool] = []
    start = 0
    for index in range(offset):
        character = code[index]
        if character == "{":
            head = code[start:index]
            stack.append(CLASS_OR_NAMESPACE_BRACE.search(head) is not None or "extern" in head)
            start = index + 1
        elif character == "}":
            if stack:
                stack.pop()
            start = index + 1
        elif character == ";":
            start = index + 1
    return all(stack)


def declaration_use(code: str, start: int, end: int) -> bool:
    """Whether the use of a name at [start, end) is one E7 admits (declaration_problems)."""
    before = code[max(0, start - 20):start]
    after = code[end:end + 20]
    if re.search(r"\bclass\s+$", before) is not None and re.match(r"\s*;", after) is not None:
        return outside_function_bodies(code, start)
    if re.match(r"\s*(?:const\s*)?[&*]", after) is None:
        return False
    if re.search(r"<\s*(?:const\s+)?$", before) is not None:
        return False
    if not outside_function_bodies(code, start):
        return False
    statement_start = max(code.rfind(";", 0, start), code.rfind("{", 0, start), code.rfind("}", 0, start)) + 1
    if "=" in code[statement_start:start]:
        return False
    following = [position for position in (code.find(";", end), code.find("{", end)) if position >= 0]
    if not following:
        return False
    first = min(following)
    # A member's empty brace initializer (`const Name* name_{};`) is still a
    # declaration.
    if code[first] == "{" and re.match(r"\{\s*\}\s*;", code[first:first + 16]) is not None:
        return True
    return code[first] == ";"


def declaration_problems(result: Scan, table: Table, root: Path) -> list[str]:
    """The declarations-only exceptions (E7): their names only in declarations of their headers.

    In a listed header, each use of a name must be a forward declaration
    (`class Name;`) or a reference or pointer type (`Name&`, `const Name&`,
    `Name*`) in a declaration: at namespace or class scope, never inside a
    function body; in a statement that ends with `;` (a declaration, not
    the head of an inline definition); not after `<` (a template argument
    or a cast) and not after an `=` (an initializer or a default argument).
    In any other file of the exception's source area, a use of the name, or
    an include of a header of the target area, fails.
    """
    problems: list[str] = []
    for exception in table.exceptions:
        if not exception.declarations_only:
            continue
        for relative, file in sorted(result.facts.items()):
            labels = {file.area.label(table)}
            if file.area.layer == "core" and file.area.core:
                labels.add("core/" + file.area.core)
            if exception.source not in labels:
                continue
            for include in file.includes:
                resolved = resolve_include(root, relative, include)
                target_file = result.facts.get(resolved) if resolved else None
                if target_file is None:
                    continue
                target_labels = {target_file.area.label(table)}
                if target_file.area.layer == "core" and target_file.area.core:
                    target_labels.add("core/" + target_file.area.core)
                if exception.target in target_labels:
                    problems.append(f"{exception.identifier}: {relative} includes {resolved} ({exception.target})")
            for name in sorted(exception.names):
                for use in re.finditer(r"\b" + re.escape(name) + r"\b", file.code):
                    if relative not in exception.headers:
                        allowed = ", ".join(sorted(exception.headers)) or "no file"
                        problems.append(f"{exception.identifier}: {relative} names {name}; only declarations in "
                                        f"{allowed} may")
                        break
                    if not declaration_use(file.code, use.start(), use.end()):
                        line = file.code.count("\n", 0, use.start()) + 1
                        problems.append(f"{exception.identifier}: {relative}:{line} names {name} outside a declaration")
    return problems


HANDOVER_CALL = re.compile(r"\brequire_root_thread\s*\(")
# A function definition's head: a return type (or qualifiers), the name,
# the parameters and what follows them up to the opening brace.
FUNCTION_HEAD = re.compile(
    r"(?:^|\n)[ \t]*(?:[\w:<>,*&~\[\]]+[ \t]+)+((?:\w+::)*~?\w+)[ \t]*\([^;{}]*\)[^;{}()]*\{")
DECLARED_BEFORE = re.compile(r"(?:\bvoid\s+|::\s*)$")
NOT_FUNCTIONS: frozenset[str] = frozenset({"if", "for", "while", "switch", "catch", "return", "else", "do"})
# Who may always call it: the per-call checks the design keeps, and the
# function's own definition and forwards.
ALWAYS_CHECKING: frozenset[str] = frozenset({
    "Control::require_mutable", "Control::verify_dispose_thread", "Control::measure_for_layout",
    "SurfaceRoot::require_root_thread", "require_root_thread"})


def checking_functions(code: str) -> list[tuple[str, int]]:
    """Each require_root_thread call in `code` with the function it is in (\"?\" when none is found)."""
    heads: list[tuple[int, str]] = []
    for match in FUNCTION_HEAD.finditer(code):
        name = match.group(1)
        if name.split("::")[-1] in NOT_FUNCTIONS:
            continue
        heads.append((match.end(), name))
    starts = [start for start, _ in heads]
    found: list[tuple[str, int]] = []
    for call in HANDOVER_CALL.finditer(code):
        # A declaration or a definition of the function, not a call.
        if DECLARED_BEFORE.search(code, max(0, call.start() - 40), call.start()):
            continue
        index = bisect.bisect_right(starts, call.start()) - 1
        name = heads[index][1] if index >= 0 else "?"
        found.append((name, call.start()))
    return found


def load_handover_points(path: Path) -> dict[str, frozenset[str]]:
    with path.open("rb") as handle:
        data = tomllib.load(handle)
    points: dict[str, frozenset[str]] = {}
    for row in data.get("point", []):
        points[row["file"]] = frozenset(row.get("functions", []))
    return points


def handover_calls(result: Scan) -> dict[str, set[str]]:
    """Per gated file, the functions that call require_root_thread, the always-checking ones left out."""
    calls: dict[str, set[str]] = {}
    for relative, file in sorted(result.facts.items()):
        for name, _ in checking_functions(file.code):
            if name in ALWAYS_CHECKING:
                continue
            calls.setdefault(relative, set()).add(name)
    return calls


def handover_problems(result: Scan, points: dict[str, frozenset[str]]) -> list[str]:
    """Each require_root_thread call outside a listed handover point, and each listed point that calls it no more."""
    problems: list[str] = []
    calls = handover_calls(result)
    for relative, names in sorted(calls.items()):
        listed = points.get(relative, frozenset())
        for name in sorted(names - listed):
            problems.append(f"handover point: require_root_thread called in {name} ({relative}), "
                            "which manifests/handover_points.toml does not list")
    for relative, listed in sorted(points.items()):
        for name in sorted(listed - calls.get(relative, set())):
            problems.append(f"handover point: {name} ({relative}) is listed but calls require_root_thread no more")
    return problems


def handover_manifest(result: Scan) -> str:
    lines: list[str] = [
        "# The handover points (structure refactor stage C, 2.5): per file, the",
        "# functions that may call require_root_thread, each a public entry checked",
        "# once for everything it reaches. Control::require_mutable,",
        "# verify_dispose_thread and measure_for_layout may always call it.",
        "# tools/check_layers.py check holds the tree to this list; `handover`",
        "# prints it again after a deliberate change.",
        "format = 1",
    ]
    for relative, names in sorted(handover_calls(result).items()):
        quoted = ", ".join('"' + name + '"' for name in sorted(names))
        lines.append("")
        lines.append("[[point]]")
        lines.append(f'file = "{relative}"')
        lines.append(f"functions = [{quoted}]")
    return "\n".join(lines) + "\n"


def baseline_of(result: Scan) -> dict[str, object]:
    return {"format": 1,
            "pairs": {key: {"include_edges": pair.include_edges, "name_edges": pair.name_edges,
                            "names": sorted(pair.names)}
                      for key, pair in sorted(result.upward.items())}}


def growth(result: Scan, baseline: dict[str, object], table: Table) -> list[str]:
    recorded: dict[str, dict[str, object]] = baseline.get("pairs", {})  # type: ignore[assignment]
    problems: list[str] = []
    for key, pair in sorted(result.upward.items()):
        if key in table.forbidden:
            problems.append(f"{key}: forbidden, and holds {pair.include_edges} include and {pair.name_edges} name edges")
            continue
        before = recorded.get(key, {"include_edges": 0, "name_edges": 0, "names": []})
        if pair.include_edges > int(before["include_edges"]):  # type: ignore[arg-type]
            problems.append(f"{key}: include edges {before['include_edges']} -> {pair.include_edges}")
        if pair.name_edges > int(before["name_edges"]):  # type: ignore[arg-type]
            problems.append(f"{key}: name edges {before['name_edges']} -> {pair.name_edges}")
        new_names = sorted(pair.names - set(before["names"]))  # type: ignore[arg-type]
        if new_names:
            problems.append(f"{key}: new names {', '.join(new_names)}")
    return problems


def print_pairs(title: str, pairs: dict[str, Pair], limit: int) -> None:
    print(title)
    for key, pair in sorted(pairs.items()):
        names = sorted(pair.names)
        shown = ", ".join(names[:limit]) + (" ..." if len(names) > limit else "")
        print(f"  {key:<40} includes {pair.include_edges:4}  names {pair.name_edges:4}  [{shown}]")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=("check", "record", "report", "handover"))
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--table", type=Path, default=Path("manifests/layers.toml"))
    parser.add_argument("--baseline", type=Path, default=Path("manifests/layers_baseline.json"))
    parser.add_argument("--sections", type=Path, default=Path("manifests/tracker_sections.toml"),
                        help="check: the tracker's restricted names (skipped when the file is absent)")
    parser.add_argument("--handover", type=Path, default=Path("manifests/handover_points.toml"),
                        help="check: the handover points (skipped when the file is absent)")
    parser.add_argument("--accept-rise", default="", help="record: the reason a pair may grow")
    parser.add_argument("--json", type=Path, help="report: also write every pair with its examples")
    arguments = parser.parse_args(argv)
    root: Path = arguments.root.resolve()
    table_path = arguments.table if arguments.table.is_absolute() else root / arguments.table
    baseline_path = arguments.baseline if arguments.baseline.is_absolute() else root / arguments.baseline
    table = load_table(table_path)
    result = scan(root, table)
    if arguments.command == "handover":
        sys.stdout.write(handover_manifest(result))
        return 0
    if arguments.command == "report":
        print(f"{result.files} files in {result.seconds} s")
        print_pairs("upward:", result.upward, 12)
        print_pairs("unranked core areas (reported, never failed):", result.unranked, 6)
        if arguments.json:
            arguments.json.write_text(json.dumps(
                {key: {"include_edges": pair.include_edges, "name_edges": pair.name_edges,
                       "names": sorted(pair.names), "examples": pair.examples}
                 for key, pair in sorted(result.upward.items())}, indent=1) + "\n", encoding="utf-8")
        return 0
    baseline: dict[str, object] = {}
    if baseline_path.exists():
        baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
    problems = growth(result, baseline, table)
    if arguments.command == "check":
        sections_path = arguments.sections if arguments.sections.is_absolute() else root / arguments.sections
        if sections_path.exists():
            problems.extend(section_problems(result, table, load_sections(sections_path)))
        problems.extend(declaration_problems(result, table, root))
        handover_path = arguments.handover if arguments.handover.is_absolute() else root / arguments.handover
        if handover_path.exists():
            problems.extend(handover_problems(result, load_handover_points(handover_path)))
        for problem in problems:
            print("check_layers: " + problem)
        total_includes = sum(pair.include_edges for pair in result.upward.values())
        total_names = sum(pair.name_edges for pair in result.upward.values())
        print(f"check_layers: {result.files} files, {len(result.upward)} upward pair(s), {total_includes} include "
              f"and {total_names} name edge(s), {len(problems)} problem(s), {result.seconds} s")
        return 1 if problems else 0
    forbidden = [problem for problem in problems if ": forbidden" in problem]
    if forbidden or (problems and not arguments.accept_rise):
        for problem in problems:
            print("check_layers: " + problem)
        print("check_layers: not recorded" + ("" if forbidden else "; pass --accept-rise \"<reason>\""))
        return 1
    recorded = baseline_of(result)
    if problems:
        recorded["accepted_rise"] = arguments.accept_rise
    baseline_path.write_text(json.dumps(recorded, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    print(f"check_layers: recorded {len(result.upward)} upward pair(s) in {baseline_path.relative_to(root)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

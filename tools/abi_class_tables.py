#!/usr/bin/env python3
"""Generates the C ABI's class tables: GUI.Forms' On* hooks for C and C#.

The owner chose generated class tables (projects:desks/coordinator/ON_HOOKS_PLAN.md,
2026-11-12; the sealed-interface record is decisions/ABI_CLASS_TABLES_DECISION.md
there). A C++ raiser is a protected virtual whose base raises the event (P-8). A
*segment* is one class's own raisers as a C record of entries; a *class table* is
a header plus one pointer per segment of the class's chain; the *bridge* is the
C++ class over a stock class that calls the table where the raiser runs.

Inputs:

- ``manifests/members.json``: a hook row with a ``raiser`` field
  (``{"cpp": "Class::on_x_changed", "interaction": "x_changed" or null}``) is an
  entry; a row without one is not yet. A property raiser (P-8) has no
  ``kind``; an interaction raiser (``Control::on_click``, ``on_key_down``) has
  ``"kind": "interaction"``;
- the public headers (``tools/api_docs_parse.py``): the class hierarchy, and the
  raiser's declaration: a property raiser is a protected ``virtual void
  on_x_changed()`` (a plain ``void on_x_changed()`` in a final class, which no
  bridge derives from and whose segment has no layer), an interaction raiser a
  protected ``virtual void on_x()``
  with no parameter or one (``KeyEventArgs& arguments``, ``const
  MouseEventArgs& arguments``, ``bool visible``);
- ``src/``: the raiser's body, which says which interaction its base emits
  (``publish_change(x_changed_, ...)``, ``call_out...(x_, ...)``, or ``x_.emit(...)`` /
  ``(*record_).x.emit(...)``);
- ``manifests/control-schema.json``: the types, their properties and interactions;
- the event catalogue (``tools/abi_event_catalog.py``'s declarations): the
  interaction is declared by the raiser's class or a base;
- ``manifests/abi/gf_abi.json``: the ABI types the outputs name exist.

Outputs (``--check`` regenerates them in memory and fails on any difference):

- ``include/gui_forms/c/gf_abi_classes.h``: ids, segments, class tables and the
  ``gf_classes_table`` (``gf_abi.h`` includes it);
- ``src/abi/stable/classes/generated/abi_class_segments.hpp`` and
  ``abi_class_registry.cpp``: one bridge layer per segment, the creation registry
  ``classes.create`` dispatches through, and the base functions;
- ``bindings/csharp/GuiForms.Forms/Generated/*.g.cs``: the ``OnX`` virtuals, their
  ``[UnmanagedCallersOnly]`` entries, the segment fillers and table builders;
- ``manifests/abi/class_tables.json``: the append-only ledger of class ids,
  segment entries and class tables. The generator only appends to it: a raiser
  that disappears, or a ledger edited to lose or reorder an entry or id, fails;
- ``src/abi/conformance/gf_conformance_classes.c`` (the conformance kit's part
  for the plan's guarantees) and
  ``tests/abi/csharp/GuiForms.Forms.Tests/ClassHookTests.g.cs`` in the
  gui_forms_tests checkout named by ``--tests-root`` (default: a
  ``gui_forms_tests`` checkout beside this one; without one, that file is
  neither written nor checked here, and gui_forms_tests' CI checks it).

A class table exists for every creatable control class that is not ``final``
(a bridge derives from the stock class). A segment exists for every class that
declares an entry; a segment no derivable class reaches waits for its class to
become derivable.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import json
from pathlib import Path
import re
import sys

ROOT: Path = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import abi_event_catalog  # noqa: E402
import api_docs_parse  # noqa: E402
import contract_lines  # noqa: E402

MEMBERS: Path = ROOT / "manifests" / "members.json"
SCHEMA: Path = ROOT / "manifests" / "control-schema.json"
ABI_MANIFEST: Path = ROOT / "manifests" / "abi" / "gf_abi.json"
LEDGER: Path = ROOT / "manifests" / "abi" / "class_tables.json"
HEADER: Path = ROOT / "include" / "gui_forms" / "c" / "gf_abi_classes.h"
CPP_DIR: Path = ROOT / "src" / "abi" / "stable" / "classes" / "generated"
CSHARP_DIR: Path = ROOT / "bindings" / "csharp" / "GuiForms.Forms" / "Generated"
C_TEST: Path = ROOT / "src" / "abi" / "conformance" / "gf_conformance_classes.c"
# The C# hook test, relative to a gui_forms_tests checkout (--tests-root).
CSHARP_TEST_RELATIVE: Path = Path("tests") / "abi" / "csharp" / "GuiForms.Forms.Tests" / "ClassHookTests.g.cs"

LEDGER_FORMAT: int = 1
# The ABI minor the first tables enter at (the sealed-interface decision).
FIRST_MINOR: str = "1.3"
# gf_abi_basic.h (part of gf_abi.h), whose GF_ABI_MAJOR and GF_ABI_MINOR name the minor an entry
# appended now enters at.
ABI_HEADER: Path = ROOT / "include" / "gui_forms" / "c" / "gf_abi_basic.h"
# A segment begins with struct_size and class_id; each entry is one pointer.
SEGMENT_HEADER_BYTES: int = 8
POINTER_BYTES: int = 8
# Parameter types a default value cannot stand for: base called outside an
# entry (a C# OnX called directly) refuses these raisers.
NEEDS_RAISE_ARGUMENTS: frozenset[str] = frozenset({"PaintEventArgs"})

# The managed arguments an OnX receives, by the C++ parameter type: a
# hand-written class in bindings/csharp/GuiForms.Forms that reads the entry's
# event fields (from_native) and writes back the ones a hook may set. Other
# OnX take EventArgs.
MANAGED_ARGUMENTS: dict[str, str] = {"MouseEventArgs": "MouseEventArgs", "GestureEventArgs": "GestureEventArgs"}


def managed_arguments(raiser: "Raiser") -> str:
    """The managed type of raiser's OnX parameter."""
    parameter: Parameter | None = raiser.parameter
    if parameter is None:
        return "EventArgs"
    return MANAGED_ARGUMENTS.get(parameter.type_name, "EventArgs")


def managed_from_native(raiser: "Raiser") -> str:
    """The expression an entry passes to raiser's OnX."""
    managed: str = managed_arguments(raiser)
    if managed == "EventArgs":
        return "EventArgs.Empty"
    return f"{managed}.from_native(native)"


def managed_made(raiser: "Raiser") -> str:
    """The arguments managed code passes when it calls raiser's OnX directly."""
    managed: str = managed_arguments(raiser)
    if managed == "EventArgs":
        return "EventArgs.Empty"
    return f"new {managed}()"
# Words the C# hook names spell in capitals (OnChangeUICues).
CSHARP_ACRONYMS: dict[str, str] = {"ui": "UI"}
# The ABI types the outputs name.
ABI_TYPES: tuple[str, ...] = ("gf_object", "gf_event", "gf_status", "gf_utf8_view", "gf_value")

GENERATED_C: str = ("/* Generated from manifests/abi/class_tables.json by `python3 tools/abi_class_tables.py`. "
                    "Do not edit. */")
GENERATED_CPP: str = ("// Generated from manifests/abi/class_tables.json by `python3 tools/abi_class_tables.py`. "
                      "Do not edit.")
GENERATED_CS: str = ("// <auto-generated/>\n// Generated from manifests/abi/class_tables.json by "
                     "`python3 tools/abi_class_tables.py`. Do not edit.")


class TableError(Exception):
    """An input contradicts another, or the ledger would lose an entry."""


# ---------------------------------------------------------------------------
# The model.

@dataclass
class Parameter:
    """An interaction raiser's one parameter, as its declaration spells it."""
    type_name: str
    constant: bool
    reference: bool
    name: str

    @property
    def declared(self) -> str:
        """The parameter as the override declares it."""
        prefix: str = "const " if self.constant else ""
        suffix: str = "&" if self.reference else ""
        return f"{prefix}{self.type_name}{suffix} {self.name}"

    @property
    def lent_constant(self) -> bool:
        """Whether the raise lends it read-only: a const reference or a value."""
        return self.constant or not self.reference


@dataclass
class Raiser:
    cpp_class: str
    method: str
    # The property a property raiser reports; empty for an interaction raiser.
    property: str
    interaction: str | None
    kind: str = "property"
    parameter: Parameter | None = None
    winforms: list[str] = field(default_factory=list)

    @property
    def hook_name(self) -> str:
        """The C# virtual: on_visible_changed is OnVisibleChanged."""
        return "".join(CSHARP_ACRONYMS.get(part, part.capitalize()) for part in self.method.split("_"))

    @property
    def event_name(self) -> str:
        """The name the entry's event carries: the property, or the raiser's event (on_key_down's key_down)."""
        return self.property if self.kind == "property" else self.method[len("on_"):]

    @property
    def has_fields(self) -> bool:
        """Whether the entry's event carries the argument's fields (its event's payload form)."""
        return self.parameter is not None and self.interaction is not None


@dataclass
class ClassInfo:
    name: str
    snake: str
    header: str
    final: bool
    chain: list[str]  # the class first, Component last


@dataclass
class Model:
    classes: dict[str, ClassInfo]
    raisers: dict[str, list[Raiser]]  # by declaring class, in the ledger's entry order
    ledger: dict
    creatable: list[str]  # class tables, in ledger order
    schema: dict[str, dict]  # by C++ class name


_DECLARATIONS: list[list[api_docs_parse.TypeRecord]] = []


def header_types() -> list[api_docs_parse.TypeRecord]:
    """The parsed headers' types, parsed once per run (a parse takes seconds)."""
    if not _DECLARATIONS:
        _DECLARATIONS.append(api_docs_parse.declarations()[0])
    return _DECLARATIONS[0]


def snake_case(name: str) -> str:
    spaced: str = re.sub(r"(?<=[a-z0-9])([A-Z])", r"_\1", name)
    return spaced.lower()


def load_json(path: Path) -> dict:
    loaded: dict = json.loads(path.read_text(encoding="utf-8"))
    return loaded


def is_relation(base: str) -> bool:
    """A base that is not the class's parent: a capability mixin, the shared-pointer helper or the
    library allocator's class-scope operator new and delete (LibraryAllocated)."""
    return (base.endswith("Capabilities") or base.endswith("Capability") or base == "enable_shared_from_this"
            or base == "LibraryAllocated")


def read_classes(schema: dict[str, dict]) -> dict[str, ClassInfo]:
    types: list[api_docs_parse.TypeRecord] = header_types()
    records: dict[str, api_docs_parse.TypeRecord] = {}
    record: api_docs_parse.TypeRecord
    for record in types:
        if record.namespace != "gui_forms" or record.owner or not record.header.startswith("include/"):
            continue
        records.setdefault(record.name, record)
    classes: dict[str, ClassInfo] = {}
    name: str = ""
    for name, record in records.items():
        chain: list[str] = []
        current: str | None = name
        while current is not None and current in records and current not in chain:
            chain.append(current)
            parents: list[str] = [base for base in records[current].bases if not is_relation(base) and base in records]
            current = parents[0] if parents else None
        if "Component" not in chain:
            continue
        snake: str = str(schema[name]["id"]) if name in schema else snake_case(name)
        final: bool = re.search(r"\bfinal\b", record.declaration) is not None
        classes[name] = ClassInfo(name, snake, record.header, final, chain)
    return classes


def method_record(name: str, method: str) -> api_docs_parse.Method | None:
    for record in header_types():
        if record.name != name or record.namespace != "gui_forms" or record.owner:
            continue
        candidate: api_docs_parse.Method
        for candidate in record.methods:
            if candidate.name == method:
                return candidate
    return None


RAISER_BODY: re.Pattern[str] = re.compile(r"publish_change\(\s*(\w+)_\s*,")
# An interaction raiser's base: `validating_.emit(event)` or
# `(*mouse_events_).mouse_down.emit(arguments)`.
EMIT_BODY: re.Pattern[str] = re.compile(r"(\w+?)_?\.emit\(")
# The same base through the call-out primitive (check_call_outs.py):
# `call_out_last((*mouse_events_).click)` or `call_out(caller, validating_, event)`.
CALL_OUT_BODY: re.Pattern[str] = re.compile(
    r"call_out\w*\(\s*(?:[\w:]*CallOutCaller::\w+\([^()]*\)\s*,\s*)?(?:\(\*\w+\)\.)?(\w+?)_?\s*[,)]")
PARAMETER: re.Pattern[str] = re.compile(r"(const\s+)?(\w+)\s*(&)?\s*(\w+)")


_SOURCES: list[list[str]] = []


def source_texts() -> list[str]:
    """The text of every src/**/*.cpp in path order, read once per run (each
    raiser used to walk and read src/ again: 3 s of a 7 s --check)."""
    if not _SOURCES:
        path: Path
        _SOURCES.append([path.read_text(encoding="utf-8") for path in sorted((ROOT / "src").rglob("*.cpp"))])
    return _SOURCES[0]


def emitted_interaction(cpp_class: str, method: str) -> str | None:
    """The interaction the raiser's base emits, read from its definition in src/."""
    pattern: re.Pattern[str] = re.compile(r"void " + cpp_class + "::" + method + r"\([^)]*\)\s*\{")
    text: str
    for text in source_texts():
        found: re.Match[str] | None = pattern.search(text)
        if found is None:
            continue
        # A guarded emission has a nested compound statement. Stop at the
        # matching close so the next method cannot supply this one's event.
        end = api_docs_parse.matching_brace(text, found.end() - 1)
        if end < 0:
            raise TableError(f"{cpp_class}::{method}: unclosed definition")
        body = text[found.end():end]
        emitted: re.Match[str] | None = RAISER_BODY.search(body)
        if emitted is None:
            emitted = EMIT_BODY.search(body)
        if emitted is None:
            emitted = CALL_OUT_BODY.search(body)
        return emitted.group(1) if emitted is not None else None
    raise TableError(f"{cpp_class}::{method}: no definition in src/")


def read_parameter(qualified: str, signature: str, method: str) -> Parameter | None:
    """An interaction raiser's parameter, from `virtual void on_x(...)`; None for none."""
    match: re.Match[str] | None = re.fullmatch(r"virtual void " + method + r"\((.*)\)", signature)
    if match is None:
        raise TableError(f"{qualified}: a raiser is a protected `virtual void {method}(...)`, the header has "
                         f"`{signature}`")
    text: str = match.group(1).strip()
    if not text:
        return None
    if "," in text:
        raise TableError(f"{qualified}: an interaction raiser takes at most one parameter")
    found: re.Match[str] | None = PARAMETER.fullmatch(text)
    if found is None:
        raise TableError(f"{qualified}: cannot read the parameter `{text}`")
    return Parameter(found.group(2), found.group(1) is not None, found.group(3) is not None, found.group(4))


def read_raisers(members: dict, classes: dict[str, ClassInfo]) -> dict[str, Raiser]:
    """Every raiser the manifest names, by 'Class::method', checked against the headers."""
    found: dict[str, Raiser] = {}
    entry: dict
    for entry in members["controls"]:
        row: dict
        for row in entry.get("members", []):
            raiser: object = row.get("raiser")
            if raiser is None:
                continue
            if not isinstance(raiser, dict) or not isinstance(raiser.get("cpp"), str):
                raise TableError(f"{entry.get('type')}.{row.get('winforms')}: raiser is {{\"cpp\", \"interaction\"}}")
            qualified: str = str(raiser["cpp"])
            cpp_class, _, method = qualified.partition("::")
            if cpp_class not in classes:
                raise TableError(f"{qualified}: {cpp_class} is not a class of the public headers")
            if entry.get("type") not in classes or cpp_class not in classes[str(entry["type"])].chain:
                raise TableError(f"{qualified}: not a class of {entry.get('type')}'s chain")
            declared: api_docs_parse.Method | None = method_record(cpp_class, method)
            if declared is None:
                raise TableError(f"{qualified}: the manifest names a raiser the header lacks")
            kind: str = str(raiser.get("kind", "property"))
            property_name: str = ""
            parameter: Parameter | None = None
            if kind == "property":
                # A final class's raiser may be a plain member: no C++ class can
                # derive from it, so no layer overrides it (render_segments
                # writes none), and C and C# reach it through the class table.
                # Once the class stops being final its raisers must be virtual
                # again for its bridge's layer.
                allowed: set[str] = {f"virtual void {method}()"}
                if classes[cpp_class].final:
                    allowed.add(f"void {method}()")
                if declared.access != "protected" or declared.signature not in allowed:
                    raise TableError(f"{qualified}: a raiser is a protected `virtual void {method}()` "
                                     f"(or `void {method}()` in a final class), "
                                     f"the header has {declared.access} `{declared.signature}`")
                match: re.Match[str] | None = re.fullmatch(r"on_(\w+)_changed", method)
                if match is None:
                    raise TableError(f"{qualified}: a property raiser is on_<property>_changed")
                property_name = match.group(1)
            elif kind == "interaction":
                if declared.access != "protected" or not method.startswith("on_"):
                    raise TableError(f"{qualified}: an interaction raiser is a protected `virtual void on_x(...)`, "
                                     f"the header has {declared.access} `{declared.signature}`")
                parameter = read_parameter(qualified, declared.signature, method)
            else:
                raise TableError(f"{qualified}: kind is \"interaction\" or absent (a property raiser), not {kind!r}")
            interaction: str | None = emitted_interaction(cpp_class, method)
            if raiser.get("interaction") != interaction:
                raise TableError(f"{qualified}: the manifest says interaction {raiser.get('interaction')!r}, "
                                 f"its definition emits {interaction!r}")
            known: Raiser | None = found.get(qualified)
            if known is None:
                known = Raiser(cpp_class, method, property_name, interaction, kind, parameter)
                found[qualified] = known
            known.winforms.append(f"{entry.get('winforms')}.{str(row.get('winforms')).rpartition('.')[2]}")
    return found


def check_interactions(raisers: dict[str, Raiser], classes: dict[str, ClassInfo]) -> None:
    """An emitted interaction is declared by the raiser's class or a base (the event catalogue)."""
    declared: set[tuple[str, str]] = set()
    declaration: abi_event_catalog.Declaration
    for declaration in abi_event_catalog.read_declarations():
        declared.add((declaration.owner, declaration.name))
    raiser: Raiser
    for raiser in raisers.values():
        if raiser.interaction is None:
            continue
        chain: list[str] = classes[raiser.cpp_class].chain
        if not any((owner, raiser.interaction) in declared for owner in chain):
            raise TableError(f"{raiser.cpp_class}::{raiser.method}: emits {raiser.interaction}, "
                             "which no class of its chain declares")


def creatable_classes(schema_types: list[dict], classes: dict[str, ClassInfo]) -> list[str]:
    """Control types of the schema a bridge can derive from: not final, in the headers."""
    found: list[str] = []
    entry: dict
    for entry in schema_types:
        name: str = str(entry["type"])
        if entry.get("kind") != "control" or name not in classes:
            continue
        info: ClassInfo = classes[name]
        if info.final or "Control" not in info.chain:
            continue
        found.append(name)
    return found


# ---------------------------------------------------------------------------
# The ledger: append-only.

def empty_ledger() -> dict:
    return {
        "format": LEDGER_FORMAT,
        "generator": "tools/abi_class_tables.py",
        "notes": [
            "Append-only (decisions/ABI_CLASS_TABLES_DECISION.md in the projects repository): class ids are "
            "never renumbered or reused, a segment's entries and a class table's segments are only appended. "
            "The generator appends; it fails when a raiser named here disappears.",
            "entries[].index is the entry's position in its segment, the entry argument of classes.base_raiser.",
        ],
        "classes": [],
        "segments": [],
        "tables": [],
    }


def current_minor() -> str:
    """The ABI version gf_abi_basic.h declares, as "major.minor"."""
    text: str = ABI_HEADER.read_text(encoding="utf-8")
    major: re.Match[str] | None = re.search(r"#define GF_ABI_MAJOR (\d+)u", text)
    minor: re.Match[str] | None = re.search(r"#define GF_ABI_MINOR (\d+)u", text)
    if major is None or minor is None:
        raise TableError(f"{ABI_HEADER.name} declares no GF_ABI_MAJOR or GF_ABI_MINOR")
    version: str = f"{major.group(1)}.{minor.group(1)}"
    return version


def extend_ledger(previous: dict, classes: dict[str, ClassInfo], raisers: dict[str, Raiser],
                  creatable: list[str], minor: str) -> dict:
    ledger: dict = json.loads(json.dumps(previous)) if previous else empty_ledger()
    if ledger.get("format") != LEDGER_FORMAT:
        raise TableError(f"{LEDGER.name}: format must be {LEDGER_FORMAT}")
    ids: dict[str, int] = {}
    entry: dict
    for entry in ledger["classes"]:
        if entry["name"] in ids or entry["id"] in ids.values():
            raise TableError(f"{LEDGER.name}: class {entry['name']} or id {entry['id']} listed twice")
        ids[entry["name"]] = int(entry["id"])
    # Every class of a table's chain and every segment's class gets an id,
    # base classes first, in the schema's order.
    wanted: list[str] = []
    name: str = ""
    for name in creatable:
        wanted.extend(reversed(classes[name].chain))
    raiser: Raiser
    for raiser in raisers.values():
        wanted.extend(reversed(classes[raiser.cpp_class].chain))
    next_id: int = max(ids.values(), default=0) + 1
    for name in wanted:
        if name in ids:
            continue
        ids[name] = next_id
        ledger["classes"].append({"id": next_id, "name": name, "since": minor})
        next_id += 1
    # Segments: entries only appended.
    segments: dict[str, dict] = {}
    for entry in ledger["segments"]:
        segments[entry["class"]] = entry
    declared: set[str] = set()
    for raiser in raisers.values():
        qualified: str = f"{raiser.cpp_class}::{raiser.method}"
        declared.add(qualified)
        segment: dict | None = segments.get(raiser.cpp_class)
        if segment is None:
            segment = {"class": raiser.cpp_class, "since": minor, "entries": []}
            segments[raiser.cpp_class] = segment
            ledger["segments"].append(segment)
        names: list[str] = [str(item["raiser"]) for item in segment["entries"]]
        if qualified not in names:
            segment["entries"].append({"index": len(names), "name": raiser.method, "raiser": qualified,
                                       "since": minor})
    for entry in ledger["segments"]:
        item: dict
        for index, item in enumerate(entry["entries"]):
            if item["index"] != index:
                raise TableError(f"{LEDGER.name}: {entry['class']}'s entries were reordered at {item['raiser']}")
            if item["raiser"] not in declared:
                raise TableError(f"{LEDGER.name}: {item['raiser']} is in the ledger but no longer a raiser; "
                                 "an entry is never removed")
    # Class tables: segments only appended, in chain order for new ones.
    tables: dict[str, dict] = {}
    for entry in ledger["tables"]:
        tables[entry["class"]] = entry
    for name in creatable:
        table: dict | None = tables.get(name)
        if table is None:
            table = {"class": name, "since": minor, "segments": []}
            tables[name] = table
            ledger["tables"].append(table)
        for base in reversed(classes[name].chain):
            if base in segments and base not in table["segments"]:
                table["segments"].append(base)
    for entry in ledger["tables"]:
        if entry["class"] not in creatable:
            raise TableError(f"{LEDGER.name}: {entry['class']} has a class table but is no longer derivable; "
                             "a class table is never removed")
    return ledger


def check_append_only(previous: dict, current: dict) -> list[str]:
    """Findings where current loses or reorders what previous holds."""
    problems: list[str] = []
    old_ids: dict[str, int] = {str(entry["name"]): int(entry["id"]) for entry in previous.get("classes", [])}
    new_ids: dict[str, int] = {str(entry["name"]): int(entry["id"]) for entry in current.get("classes", [])}
    name: str = ""
    identity: int = 0
    for name, identity in old_ids.items():
        if new_ids.get(name) != identity:
            problems.append(f"class {name}: id {identity} changed or removed")
    values: list[int] = list(new_ids.values())
    if len(values) != len(set(values)):
        problems.append("two classes share an id")
    old_segments: dict[str, list[str]] = {str(entry["class"]): [str(item["raiser"]) for item in entry["entries"]]
                                          for entry in previous.get("segments", [])}
    new_segments: dict[str, list[str]] = {str(entry["class"]): [str(item["raiser"]) for item in entry["entries"]]
                                          for entry in current.get("segments", [])}
    entries: list[str] = []
    for name, entries in old_segments.items():
        if new_segments.get(name, [])[:len(entries)] != entries:
            problems.append(f"segment {name}: entries lost or reordered")
    old_tables: dict[str, list[str]] = {str(entry["class"]): list(entry["segments"])
                                        for entry in previous.get("tables", [])}
    new_tables: dict[str, list[str]] = {str(entry["class"]): list(entry["segments"])
                                        for entry in current.get("tables", [])}
    for name, entries in old_tables.items():
        if new_tables.get(name, [])[:len(entries)] != entries:
            problems.append(f"class table {name}: segments lost or reordered")
    return problems


def build_model() -> Model:
    members: dict = load_json(MEMBERS)
    schema_document: dict = load_json(SCHEMA)
    schema: dict[str, dict] = {str(entry["type"]): entry for entry in schema_document["types"]}
    abi: dict = load_json(ABI_MANIFEST)
    named: set[str] = {str(entry["name"]) for entry in abi["scalars"]} | {str(entry["name"]) for entry in abi["structs"]}
    missing: list[str] = [name for name in ABI_TYPES if name not in named]
    if missing:
        raise TableError(f"gf_abi.json lacks {missing}")
    classes: dict[str, ClassInfo] = read_classes(schema)
    raisers: dict[str, Raiser] = read_raisers(members, classes)
    check_interactions(raisers, classes)
    creatable: list[str] = creatable_classes(schema_document["types"], classes)
    previous: dict = load_json(LEDGER) if LEDGER.exists() else {}
    # A first ledger enters at FIRST_MINOR; entries appended to an existing
    # one enter at the header's current minor.
    minor: str = current_minor() if previous else FIRST_MINOR
    ledger: dict = extend_ledger(previous, classes, raisers, creatable, minor)
    by_class: dict[str, list[Raiser]] = {}
    segment: dict
    for segment in ledger["segments"]:
        ordered: list[Raiser] = []
        item: dict
        for item in segment["entries"]:
            ordered.append(raisers[str(item["raiser"])])
        by_class[str(segment["class"])] = ordered
    ordered_tables: list[str] = [str(entry["class"]) for entry in ledger["tables"]]
    return Model(classes, by_class, ledger, ordered_tables, schema)


# ---------------------------------------------------------------------------
# Shared naming.

def class_id(model: Model, name: str) -> int:
    entry: dict
    for entry in model.ledger["classes"]:
        if entry["name"] == name:
            return int(entry["id"])
    raise TableError(f"{name} has no class id")


def constant(model: Model, name: str) -> str:
    return "GF_CLASS_" + model.classes[name].snake.upper()


def segment_type(model: Model, name: str) -> str:
    return f"gf_{model.classes[name].snake}_hooks"


def table_type(model: Model, name: str) -> str:
    return f"gf_{model.classes[name].snake}_class"


def table_segments(model: Model, name: str) -> list[str]:
    entry: dict
    for entry in model.ledger["tables"]:
        if entry["class"] == name:
            return [str(segment) for segment in entry["segments"]]
    return []


def since_of(model: Model, raiser: Raiser) -> str:
    qualified: str = f"{raiser.cpp_class}::{raiser.method}"
    segment: dict
    for segment in model.ledger["segments"]:
        item: dict
        for item in segment["entries"]:
            if item["raiser"] == qualified:
                return str(item["since"])
    return FIRST_MINOR


def entry_index(model: Model, raiser: Raiser) -> int:
    return model.raisers[raiser.cpp_class].index(raiser)


def reachable_segments(model: Model) -> set[str]:
    reached: set[str] = set()
    name: str = ""
    for name in model.creatable:
        reached.update(table_segments(model, name))
    return reached


# Where the owner's input order (ADR-003 amendment, 2026-11-12) differs from
# Windows Forms, the C# hook says so: physical events first, derived events
# after them on the same target, suppress_click and suppress_key_press
# (never handled) cancelling the derived events, and
# a broken sequence dropping them.
INPUT_ORDER_NOTES: dict[str, str] = {
    "on_mouse_up": ("Unlike Windows Forms, MouseUp comes before Click and MouseClick, with the button up and the "
                    "capture released; setting e.suppress_click cancels Click, MouseClick and the activation "
                    "(e.handled only ends the route)."),
    "on_click": ("Unlike Windows Forms, Click follows MouseUp; it is dropped when MouseUp set suppress_click, and "
                 "the rest of the sequence is dropped when a handler disposes the control, opens a modal or the "
                 "capture is lost."),
    "on_mouse_click": ("Unlike Windows Forms, MouseClick follows MouseUp and Click; it is dropped when MouseUp set "
                       "suppress_click or the sequence broke (the control disposed, a modal opened, the capture "
                       "lost)."),
    "on_double_click": ("Unlike Windows Forms, DoubleClick follows the second MouseUp; that press raises no Click, "
                        "and a MouseUp's suppress_click or a broken sequence drops it."),
    "on_mouse_double_click": ("Unlike Windows Forms, MouseDoubleClick follows the second MouseUp and DoubleClick; "
                              "a MouseUp's suppress_click or a broken sequence drops it."),
    "on_key_down": ("As in Windows Forms, setting suppress_key_press cancels the key's KeyPress and text and "
                    "e.handled does not; unlike it, an input method's commit while a composition is open is kept."),
}


def input_order_note(raiser: Raiser) -> list[str]:
    """The C# summary line on the input order, for the hooks it concerns."""
    note: str | None = INPUT_ORDER_NOTES.get(raiser.method) if raiser.kind != "property" else None
    return [f"    /// {note}"] if note else []


def raiser_text(raiser: Raiser) -> str:
    emits: str = f"base raises {raiser.interaction}" if raiser.interaction else "base raises no event yet"
    if raiser.kind == "property":
        return f"after a changed write of {raiser.property}; {emits}"
    lent: str = ""
    if raiser.has_fields and raiser.parameter is not None:
        lent = f"; the event's fields are its {raiser.parameter.type_name}"
        if not raiser.parameter.lent_constant:
            lent += ", writable"
    return f"where {raiser.event_name} happens; {emits}{lent}"


# ---------------------------------------------------------------------------
# The C header.

HEADER_PREAMBLE: str = """/*
 * GUI.Forms C ABI class tables (since 1.3): Windows Forms' protected On*
 * hooks for C and C#. Included by gf_abi.h only, inside its extern "C" block;
 * include gf_abi.h.
 *
 * A raiser is the protected C++ virtual that runs when its event happens and
 * whose base raises the event to the subscribers (Control::on_visible_changed
 * raises visible_changed). A class table overrides raisers for the objects
 * classes.create makes from it:
 *
 * - A segment (gf_<class>_hooks) holds one class's own raisers as entries. It
 *   begins with struct_size (the caller's sizeof) and class_id (the class's
 *   GF_CLASS_* id). Entries are only appended in a later minor; the library
 *   reads entries up to the caller's struct_size and treats the rest as
 *   absent. A null entry is no override: the C++ raiser runs as if there were
 *   no table.
 * - A class table (gf_<class>_class) is a gf_class_header, then one segment
 *   pointer per segment of the class's chain, base first. Segment pointers are
 *   only appended in a later minor; the library finds each segment by its
 *   class_id, never by its position, so a table compiled before a segment was
 *   appended still works. A null segment pointer is no override. The segment
 *   pointers begin header.struct_size bytes after the header's start.
 * - GF_CLASS_* ids are never renumbered or reused.
 *
 * The order contract (the ADR-003 amendment, decisions/ABI_CLASS_TABLES):
 * a raiser runs at one documented point, after the state change it reports
 * and its invalidation (P-8). Where an object's table has an entry for it,
 * the library calls the entry with the caller's instance, the object (zero
 * while it has no identity), an event and a base function, before any
 * subscriber. The subscribers run only inside base: base runs the C++ raiser
 * below the table (the stock class's own override where it has one, then its
 * bases, ending in the base raiser that emits the event). An entry that never
 * calls base suppresses the subscribers; calling it twice raises twice.
 * Nested raises are nested calls, and the subscription rules of
 * GF_TABLE_EVENTS hold. Everything runs on the UI thread. Once the object is
 * disposed no entry is called again; base after disposal gives
 * GF_STATUS_STALE_HANDLE and runs nothing, base from another thread
 * GF_STATUS_WRONG_THREAD. A property raiser's event is named after the
 * property, carries no payload and no fields, and its cancel is ignored.
 *
 * An interaction raiser's event (Control's on_click, on_key_down and the
 * rest) is named after its event (click, key_down). Where the raiser has an
 * argument with a field form, the event carries it as fields, named as
 * GF_TABLE_EVENTS names that event's fields, and writable for an argument
 * the raiser may change (a KeyEventArgs's handled). What the entry writes
 * before base is what the subscribers see; after base returns the event
 * carries the argument as the subscribers left it (read its fields again:
 * the records read before base are no longer valid), and what the entry
 * writes then is what the control sees. A base function called outside an
 * entry gives the raiser a default argument, except for a raiser whose
 * argument only a raise in progress can lend (on_paint_background's
 * painter): that gives GF_STATUS_INVALID_ARGUMENT and runs nothing.
 */
"""


def render_header(model: Model) -> str:
    # The C consumer-macro shield (tools/consumer_shield.py): its opening half
    # inside the include guard, its closing half before the #endif.
    lines: list[str] = [GENERATED_C, "", "#ifndef GUI_FORMS_C_GF_ABI_CLASSES_H", "#define GUI_FORMS_C_GF_ABI_CLASSES_H",
                        "#include \"gui_forms/c/gf_c_shield_begin.h\"", "", HEADER_PREAMBLE.rstrip("\n"), ""]
    lines.append("/* gf_class_id: a class that has a segment or a class table. */")
    lines.append("typedef uint32_t gf_class_id;")
    entry: dict
    for entry in model.ledger["classes"]:
        lines.append(f"#define {constant(model, str(entry['name']))} {entry['id']}u")
    lines += [
        "",
        "/* Runs the C++ raiser below the class table for the object self, which",
        " * emits the event to the subscribers; event is the one the entry received",
        " * (or, called outside an entry, one the caller made). */",
        "typedef gf_status (GF_CALL* gf_base_raiser)(gf_object self, gf_event* event);",
        "/* One override: called where the raiser runs, with the instance the object",
        " * was made with. base is valid on the UI thread for the object's life. */",
        "typedef void (GF_CALL* gf_hook_entry)(void* instance, gf_object self, gf_event* event, gf_base_raiser base);",
        "",
        "/* The first eight bytes of every segment. */",
        "typedef struct gf_segment_header {",
        "    uint32_t struct_size;",
        "    gf_class_id class_id;",
        "} gf_segment_header;",
        "",
        "/*",
        " * The start of every class table. struct_size is the caller's sizeof of",
        " * this header (at least the 1.3 size, a multiple of 8): the segment pointers",
        " * begin that many bytes after it. abi_minor is the GF_ABI_MINOR the caller",
        " * compiled with (at least 3). class_id is the most derived class the table is",
        " * for; segment_count the segment pointers that follow (at most the class's",
        " * own count). release, which may be null, is called with the instance",
        " * exactly once, on the UI thread, when the object is destroyed.",
        " */",
        "typedef struct gf_class_header {",
        "    uint32_t struct_size;",
        "    uint32_t abi_minor;",
        "    gf_class_id class_id;",
        "    uint32_t segment_count;",
        "    void (GF_CALL* release)(void* instance);",
        "} gf_class_header;",
        "",
    ]
    name: str = ""
    raisers: list[Raiser] = []
    for name, raisers in model.raisers.items():
        lines.append(f"/* {name}'s raisers ({constant(model, name)}). */")
        lines.append(f"typedef struct {segment_type(model, name)} {{")
        lines.append("    uint32_t struct_size;")
        lines.append("    gf_class_id class_id;")
        raiser: Raiser
        for raiser in raisers:
            lines.append(f"    /* {raiser.cpp_class}::{raiser.method}: {raiser_text(raiser)}. "
                         f"Since {since_of(model, raiser)}. */")
            lines.append(f"    gf_hook_entry {raiser.method};")
        lines.append(f"}} {segment_type(model, name)};")
        lines.append("")
    for name in model.creatable:
        segments: list[str] = table_segments(model, name)
        lines.append(f"/* A class table for {name} ({constant(model, name)}): header.segment_count is "
                     f"{len(segments)}. */")
        lines.append(f"typedef struct {table_type(model, name)} {{")
        lines.append("    gf_class_header header;")
        segment: str = ""
        for segment in segments:
            lines.append(f"    const {segment_type(model, segment)}* {model.classes[segment].snake};")
        lines.append(f"}} {table_type(model, name)};")
        lines.append("")
    lines += [
        "/*",
        " * GF_TABLE_CLASSES (since 1.3): objects made from class tables.",
        " */",
        "typedef struct gf_classes_table {",
        "    uint32_t struct_size;",
        "    uint32_t abi_minor;",
        "    /* Creates an object of table's class (header.class_id) with stable_id, as",
        "     * objects.create makes the stock type, and gives the caller one reference.",
        "     * The table is borrowed: the caller keeps it alive and unchanged for as",
        "     * long as any object made from it lives (in practice it is static, one per",
        "     * class per program). instance is lent until release(instance) returns.",
        "     * A class with no class table gives GF_STATUS_NOT_FOUND; a malformed table",
        "     * (a header smaller than the 1.3 size or not a multiple of 8, a segment",
        "     * count above the class's, a segment whose class_id is not of the class's",
        "     * chain or repeats, a segment smaller than its header) gives",
        "     * GF_STATUS_INVALID_ARGUMENT, and an abi_minor newer than the library's",
        "     * GF_STATUS_UNSUPPORTED_VERSION: nothing is created and release is not",
        "     * called. The class of an object is fixed at creation. */",
        "    gf_status (GF_CALL* create)(const gf_class_header* table, gf_utf8_view stable_id, void* instance,",
        "                                gf_object* object);",
        "    /* The base function of entry (its position in the segment, from zero) of",
        "     * class_id's segment, for a caller that runs a raiser outside an entry (a",
        "     * C# OnX called directly). It needs an object of a class whose chain has",
        "     * that segment (GF_STATUS_WRONG_HANDLE_KIND otherwise). An unknown class",
        "     * or entry gives GF_STATUS_NOT_FOUND. Any thread. */",
        "    gf_status (GF_CALL* base_raiser)(gf_class_id class_id, uint32_t entry, gf_base_raiser* raiser);",
        "} gf_classes_table;",
        "",
        "#include \"gui_forms/c/gf_c_shield_end.h\"",
        "#endif",
        "",
    ]
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# The C++ bridges.

def render_segments(model: Model) -> str:
    lines: list[str] = [GENERATED_CPP,
                        "// One bridge layer per segment: Base is the stock class, or a layer over it.",
                        "// Included only by abi_class_registry.cpp.",
                        "", "#pragma once", "", '#include "../abi_class_bridge.hpp"', ""]
    lines += ['// The field forms of the raisers\' arguments (append_field and read_field).',
              '#include "../../events/abi_event_catalog.hpp"', ""]
    headers: list[str] = sorted({model.classes[name].header[len("include/"):] for name in model.raisers})
    header: str = ""
    for header in headers:
        lines.append(f'#include "{header}"')
    lines += ["", "namespace gui_forms::abi1 {", "", "// The base functions an entry receives, one per raiser."]
    name: str = ""
    raisers: list[Raiser] = []
    raiser: Raiser
    for name, raisers in model.raisers.items():
        for raiser in raisers:
            lines.append(f"gf_status GF_CALL base_{model.classes[name].snake}_{raiser.method}(gf_object self, "
                         "gf_event* event) noexcept;")
    lines.append("")
    for name, raisers in model.raisers.items():
        snake: str = model.classes[name].snake
        layer: str = f"{name}HooksLayer"
        if model.classes[name].final:
            # No bridge can derive from a final class, so its segment has no
            # layer (its raisers may be plain members); its base functions
            # above stay, as the sealed segment's entries name them.
            lines += [f"// {name}'s raisers ({constant(model, name)}): {name} is final, so no bridge",
                      "// derives from it and its segment has no layer until it becomes derivable.",
                      ""]
            continue
        lines += [f"// {name}'s raisers ({constant(model, name)}).",
                  "template <typename Base>",
                  f"class {layer} : public Base {{",
                  "public:",
                  "    using Base::Base;",
                  "",
                  "protected:"]
        for raiser in raisers:
            lines += layer_override(model, name, raiser)
        lines += [f"    // Runs the raiser below this layer for one of {name}'s hooks; another",
                  "    // class's hook goes to the layers further in.",
                  "    [[nodiscard]] HookRun run_layer_base(HookKey hook, const HookArguments& arguments) {",
                  f"        if (hook.class_id != {constant(model, name)}) {{",
                  "            const HookRun inner = Base::run_layer_base(hook, arguments);",
                  "            return inner;",
                  "        }",
                  "        HookRun run = HookRun::ran;",
                  "        switch (hook.entry) {"]
        for raiser in raisers:
            lines += layer_base_case(model, raiser)
        lines += ["        default:",
                  "            run = HookRun::no_segment;",
                  "            break;",
                  "        }",
                  "        return run;",
                  "    }",
                  "};",
                  ""]
    lines += ["} // namespace gui_forms::abi1", ""]
    return "\n".join(lines)


def layer_override(model: Model, name: str, raiser: Raiser) -> list[str]:
    """One layer's override of a raiser: the entry where the table has one, else the raiser below."""
    snake: str = model.classes[name].snake
    index: int = entry_index(model, raiser)
    parameter: Parameter | None = raiser.parameter
    declared: str = parameter.declared if parameter is not None else ""
    passed: str = parameter.name if parameter is not None else ""
    lines: list[str] = [f"    void {raiser.method}({declared}) override {{",
                        f"        const HookKey hook{{{constant(model, name)}, {index}U}};",
                        "        const gf_hook_entry entry = (*this).class_hook_entry(hook);"]
    if parameter is None:
        lines += ["        const bool entered = entry != nullptr &&",
                  f'                             (*this).enter_class_hook(*this, entry, hook, "{raiser.event_name}",',
                  f"                                                &base_{snake}_{raiser.method});"]
    else:
        # A value parameter is lent read-only: the raiser below receives the
        # value the raise was given.
        lent: str = f"std::as_const({parameter.name})" if not parameter.reference else parameter.name
        fields: str = "true" if raiser.has_fields else "false"
        lines += ["        const bool entered = entry != nullptr &&",
                  f"                             (*this).template enter_class_hook_with<{fields}>(",
                  f'                                 *this, entry, hook, "{raiser.event_name}", '
                  f"&base_{snake}_{raiser.method}, {lent});"]
    lines += ["        if (!entered) {",
              f"            Base::{raiser.method}({passed});",
              "        }",
              "    }",
              ""]
    return lines


def layer_base_case(model: Model, raiser: Raiser) -> list[str]:
    """run_layer_base's case for a raiser: the raise's argument, or a default one outside an entry."""
    index: int = entry_index(model, raiser)
    parameter: Parameter | None = raiser.parameter
    if parameter is None:
        return [f"        case {index}U:",
                f"            Base::{raiser.method}();",
                "            break;"]
    constant_text: str = "const " if parameter.lent_constant else ""
    member: str = "constant_value" if parameter.lent_constant else "value"
    lines: list[str] = [f"        case {index}U: {{",
                        f"            {constant_text}{parameter.type_name}* given = "
                        f"static_cast<{constant_text}{parameter.type_name}*>(arguments.{member});"]
    if parameter.type_name in NEEDS_RAISE_ARGUMENTS:
        lines += ["            if (given == nullptr) {",
                  "                run = HookRun::needs_arguments;",
                  "                break;",
                  "            }",
                  f"            Base::{raiser.method}(*given);"]
    else:
        lines += [f"            {parameter.type_name} made{{}};",
                  f"            {parameter.type_name}& used = given != nullptr ? *given : made;"
                  if not parameter.lent_constant else
                  f"            const {parameter.type_name}& used = given != nullptr ? *given : made;",
                  f"            Base::{raiser.method}(used);"]
    lines += ["            break;",
              "        }"]
    return lines


def layers_of(model: Model, name: str) -> str:
    """The layer composition of name's bridge: base segments innermost."""
    text: str = f"BridgeState<{name}>"
    segment: str = ""
    for segment in table_segments(model, name):
        text = f"{segment}HooksLayer<{text}>"
    return text


def render_registry(model: Model) -> str:
    lines: list[str] = [GENERATED_CPP,
                        "// The classes classes.create makes, their segments in slot order, and the",
                        "// base function of every entry.",
                        "", '#include "abi_class_segments.hpp"', ""]
    headers: list[str] = sorted({model.classes[name].header[len("include/"):] for name in model.creatable})
    header: str = ""
    for header in headers:
        lines.append(f'#include "{header}"')
    lines += ["", '#include "../../../../core/collections/array.hpp"', "#include <cstdint>", "#include <span>", "", "namespace gui_forms::abi1 {", ""]
    name: str = ""
    raisers: list[Raiser] = []
    raiser: Raiser
    for name, raisers in model.raisers.items():
        snake: str = model.classes[name].snake
        for raiser in raisers:
            lines += [f"gf_status GF_CALL base_{snake}_{raiser.method}(gf_object self, gf_event* event) noexcept {{",
                      f"    const gf_status ran = run_class_base(self, event, HookKey{{{constant(model, name)}, "
                      f"{entry_index(model, raiser)}U}});",
                      "    return ran;",
                      "}",
                      ""]
    lines += ["namespace {", ""]
    for name in model.creatable:
        snake = model.classes[name].snake
        segments: list[str] = table_segments(model, name)
        ids: str = ", ".join(constant(model, segment) for segment in segments)
        lines.append(f"using {name}Layers = {layers_of(model, name)};")
        lines.append(f"constexpr stx::Array<gf_class_id, {len(segments)}> {snake}_segments{{{ids}}};")
        lines.append("")
    for name, raisers in model.raisers.items():
        snake = model.classes[name].snake
        lines.append(f"constexpr stx::Array<gf_base_raiser, {len(raisers)}> {snake}_base_raisers{{")
        for raiser in raisers:
            lines.append(f"    &base_{snake}_{raiser.method},")
        lines.append("};")
        lines.append("")
    lines.append(f"constexpr stx::Array<ClassDescription, {len(model.creatable)}> descriptions{{{{")
    for name in model.creatable:
        snake = model.classes[name].snake
        lines.append(f'    {{{constant(model, name)}, "{snake}", std::span<const gf_class_id>({snake}_segments),')
        lines.append(f"     &create_bridge<{name}Layers>}},")
    lines += ["}};", "", "} // namespace", "",
              "std::span<const ClassDescription> class_descriptions() noexcept {",
              "    const std::span<const ClassDescription> all(descriptions);",
              "    return all;",
              "}",
              "",
              "gf_base_raiser find_base_raiser(gf_class_id class_id, std::uint32_t entry) noexcept {",
              "    std::span<const gf_base_raiser> segment;",
              "    switch (class_id) {"]
    for name in model.raisers:
        snake = model.classes[name].snake
        lines += [f"    case {constant(model, name)}:",
                  f"        segment = std::span<const gf_base_raiser>({snake}_base_raisers);",
                  "        break;"]
    lines += ["    default:",
              "        // A class with no segment has no base function.",
              "        break;",
              "    }",
              "    const gf_base_raiser found = entry < segment.size() ? segment[entry] : nullptr;",
              "    return found;",
              "}",
              "",
              "} // namespace gui_forms::abi1",
              ""]
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# C#.

def cs_class(model: Model, name: str) -> str:
    info: ClassInfo = model.classes[name]
    parent: str = info.chain[1] if len(info.chain) > 1 else ""
    base: str = f" : {parent}" if parent else ""
    lines: list[str] = [GENERATED_CS, "using System;", "using System.Runtime.CompilerServices;",
                        "using System.Runtime.InteropServices;", "using GuiForms.Interop;", "",
                        "namespace GuiForms.Forms;", ""]
    lines.append(f"public partial class {name}{base}")
    lines.append("{")
    if name in model.creatable:
        lines += [f"    /// <summary>Makes the native {name} through its class table (classes.create), with",
                  "    /// stable_id as objects.create takes it. A derived managed class shares the native",
                  "    /// class and overrides its hooks.</summary>",
                  f"    public {name}(string stable_id)",
                  "        : base(ClassCreation.deferred)",
                  "    {",
                  f"        create_native(Constants.{constant(model, name)}, stable_id);",
                  "    }",
                  ""]
    lines += ["    /// <summary>For a derived class's constructor, which makes the native object.</summary>",
              f"    protected {name}(ClassCreation creation)",
              "        : base(creation)",
              "    {",
              "    }"]
    raisers: list[Raiser] = model.raisers.get(name, []) if name in reachable_segments(model) else []
    raiser: Raiser
    for raiser in raisers:
        key: str = f"HookKeys.{model.classes[name].snake}_{raiser.method}"
        lines += ["",
                  f"    /// <summary>{raiser.cpp_class}::{raiser.method}: {raiser_text(raiser)}. Windows Forms'",
                  f"    /// {', '.join(sorted(set(raiser.winforms)))}. Call the base to run the subscribers."]
        lines += input_order_note(raiser)
        lines += ["    /// </summary>",
                  f"    [Hook(Constants.{constant(model, name)}, {entry_index(model, raiser)}u)]",
                  f"    protected virtual void {raiser.hook_name}({managed_arguments(raiser)} e)",
                  "    {",
                  f'        Hooks.call_base(this, {key}, "{raiser.event_name}"u8);',
                  "    }",
                  "",
                  "    [UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]",
                  f"    private static unsafe void {raiser.hook_name}Entry(void* instance, gf_object self, gf_event* "
                  "native,",
                  "        delegate* unmanaged[Cdecl]<gf_object, gf_event*, gf_status> base_raiser)",
                  "    {",
                  "        // No exception crosses into the library: it is recorded with the frames",
                  "        // it was thrown under (CallbackFailure, the exception reflection path).",
                  "        try",
                  "        {",
                  f"            {name} target = ({name})Instances.from(instance);",
                  f"            using HookFrame frame = HookFrame.enter(target, {key}, self, native, base_raiser);",
                  f"            target.{raiser.hook_name}({managed_from_native(raiser)});",
                  "        }",
                  "        catch (Exception failure)",
                  "        {",
                  "            CallbackFailure.record(failure);",
                  "        }",
                  "    }"]
    if raisers:
        snake: str = model.classes[name].snake
        lines += ["",
                  f"    /// <summary>Fills {segment_type(model, name)}: an entry for each hook in overridden.</summary>",
                  f"    internal static unsafe void fill_{snake}_segment({segment_type(model, name)}* segment, "
                  "HookSet overridden)",
                  "    {",
                  f"        (*segment).struct_size = (uint)sizeof({segment_type(model, name)});",
                  f"        (*segment).class_id = Constants.{constant(model, name)};"]
        for raiser in raisers:
            lines += [f"        if (overridden.contains(HookKeys.{snake}_{raiser.method}))",
                      "        {",
                      f"            (*segment).{raiser.method} = &{raiser.hook_name}Entry;",
                      "        }"]
        lines.append("    }")
    lines += ["}", ""]
    return "\n".join(lines)


def cs_keys(model: Model) -> str:
    lines: list[str] = [GENERATED_CS, "using GuiForms.Interop;", "", "namespace GuiForms.Forms;", "",
                        "/// <summary>Every hook of the class tables: its class and its entry.</summary>",
                        "public static class HookKeys", "{"]
    reached: set[str] = reachable_segments(model)
    name: str = ""
    raisers: list[Raiser] = []
    for name, raisers in model.raisers.items():
        if name not in reached:
            continue
        snake: str = model.classes[name].snake
        raiser: Raiser
        for raiser in raisers:
            lines.append(f"    public static readonly HookKey {snake}_{raiser.method} = "
                         f"new HookKey(Constants.{constant(model, name)}, {entry_index(model, raiser)}u);")
    lines += ["}", ""]
    return "\n".join(lines)


def cs_shapes(model: Model) -> str:
    lines: list[str] = [GENERATED_CS, "using System;", "using System.Runtime.InteropServices;",
                        "using GuiForms.Interop;", "", "namespace GuiForms.Forms;", "",
                        "/// <summary>Builds the native class table of each class: the header, the segment",
                        "/// pointers and the segments in one block of native memory, which the caller",
                        "/// keeps for the process (ClassTables).</summary>",
                        "internal static unsafe class ClassShapes", "{",
                        "    internal static gf_class_header* build(gf_class_id class_id, HookSet overridden)",
                        "    {",
                        "        switch (class_id)",
                        "        {"]
    name: str = ""
    for name in model.creatable:
        lines += [f"        case Constants.{constant(model, name)}:",
                  f"            return build_{model.classes[name].snake}(overridden);"]
    lines += ["        default:",
              "            throw new ArgumentOutOfRangeException(nameof(class_id), class_id, "
              "\"no class table has this class id\");",
              "        }",
              "    }"]
    for name in model.creatable:
        snake: str = model.classes[name].snake
        segments: list[str] = table_segments(model, name)
        size: str = " + ".join([f"sizeof({table_type(model, name)})"] +
                               [f"sizeof({segment_type(model, segment)})" for segment in segments])
        lines += ["",
                  f"    private static gf_class_header* build_{snake}(HookSet overridden)",
                  "    {",
                  f"        nuint size = (nuint)({size});",
                  "        byte* block = (byte*)NativeMemory.AllocZeroed(size);",
                  f"        {table_type(model, name)}* table = ({table_type(model, name)}*)block;",
                  f"        byte* next = block + sizeof({table_type(model, name)});"]
        segment: str = ""
        for segment in segments:
            field_name: str = model.classes[segment].snake
            lines += [f"        {segment_type(model, segment)}* {field_name} = ({segment_type(model, segment)}*)next;",
                      f"        next += sizeof({segment_type(model, segment)});",
                      f"        {segment}.fill_{field_name}_segment({field_name}, overridden);",
                      f"        (*table).{field_name} = {field_name};"]
        lines += ["        (*table).header.struct_size = (uint)sizeof(gf_class_header);",
                  "        (*table).header.abi_minor = Constants.GF_ABI_MINOR;",
                  f"        (*table).header.class_id = Constants.{constant(model, name)};",
                  f"        (*table).header.segment_count = {len(segments)}u;",
                  "        (*table).header.release = &ClassObjects.release_instance;",
                  "        return &(*table).header;",
                  "    }"]
    lines += ["}", ""]
    return "\n".join(lines)


def csharp_files(model: Model) -> dict[str, str]:
    files: dict[str, str] = {}
    wanted: list[str] = []
    name: str = ""
    for name in model.creatable:
        chain: str = ""
        for chain in reversed(model.classes[name].chain):
            if chain != "Component" and chain not in wanted:
                wanted.append(chain)
    for name in wanted:
        files[f"{name}.Hooks.g.cs"] = cs_class(model, name)
    files["HookKeys.g.cs"] = cs_keys(model)
    files["ClassShapes.g.cs"] = cs_shapes(model)
    return files


# ---------------------------------------------------------------------------
# Tests.

@dataclass
class Case:
    table_class: str
    segment: str
    raiser: Raiser
    kind: str
    first: str
    second: str


def value_pair(kind: str) -> tuple[str, str] | None:
    """Two different values of a schema kind, as C initializers of gf_value fields."""
    pairs: dict[str, tuple[str, str]] = {
        "boolean": (".boolean = 0u", ".boolean = 1u"),
        "enumeration": (".signed_integer = 0", ".signed_integer = 1"),
        "unsigned_integer": (".unsigned_integer = 1u", ".unsigned_integer = 2u"),
        "signed_integer": (".signed_integer = 1", ".signed_integer = 2"),
        "number": (".number = 1.0", ".number = 2.0"),
        "color": (".color = 0x112233ffu", ".color = 0x445566ffu"),
        "insets": (".insets = {1.0, 1.0, 1.0, 1.0}", ".insets = {2.0, 2.0, 2.0, 2.0}"),
    }
    return pairs.get(kind)


VALUE_KINDS: dict[str, str] = {
    "boolean": "GF_VALUE_KIND_BOOLEAN", "enumeration": "GF_VALUE_KIND_ENUMERATION",
    "unsigned_integer": "GF_VALUE_KIND_UNSIGNED", "signed_integer": "GF_VALUE_KIND_SIGNED",
    "number": "GF_VALUE_KIND_NUMBER", "color": "GF_VALUE_KIND_COLOR", "insets": "GF_VALUE_KIND_INSETS",
}


RECIPES: Path = ROOT / "src" / "abi" / "stable" / "schema" / "abi_schema_recipes.hpp"


def not_made_from_stable_id() -> set[str]:
    """Classes a stable id alone does not make (abstract bases, controls that
    need another object): abi_schema_recipes.hpp gives each its own
    describe_type, and classes.create refuses them."""
    text: str = RECIPES.read_text(encoding="utf-8")
    return set(re.findall(r"template <> void describe_type<(\w+)>", text))


def test_cases(model: Model) -> tuple[list[Case], list[str]]:
    """One case per entry, on the segment's own class when classes.create
    makes it, else on the first class table in ledger order that does."""
    cases: list[Case] = []
    skipped: list[str] = []
    refused: set[str] = not_made_from_stable_id()
    segment: str = ""
    raisers: list[Raiser] = []
    for segment, raisers in model.raisers.items():
        holder: str | None = None
        name: str = ""
        candidates: list[str] = [segment] + model.creatable if segment in model.creatable else list(model.creatable)
        for name in candidates:
            if name not in refused and segment in table_segments(model, name):
                holder = name
                break
        raiser: Raiser
        for raiser in raisers:
            if raiser.kind != "property":
                # An interaction raiser: the kit drives no input, so its case
                # is a direct base call (direct_cases).
                continue
            label: str = f"{raiser.cpp_class}::{raiser.method}"
            if holder is None:
                skipped.append(f"{label}: no derivable class reaches {segment} yet")
                continue
            properties: dict[str, dict] = {str(item["name"]): item
                                           for item in model.schema[holder].get("properties", [])}
            described: dict | None = properties.get(raiser.property)
            if described is None or not described.get("writable"):
                skipped.append(f"{label}: {holder} has no writable schema property {raiser.property}")
                continue
            pair: tuple[str, str] | None = value_pair(str(described["kind"]))
            if pair is None:
                skipped.append(f"{label}: no test values for kind {described['kind']}")
                continue
            cases.append(Case(holder, segment, raiser, str(described["kind"]), pair[0], pair[1]))
    return cases, skipped


@dataclass
class DirectCase:
    """An interaction raiser's case: its base called directly on an object made from a table."""
    table_class: str
    segment: str
    raiser: Raiser

    @property
    def refused(self) -> bool:
        """Whether base outside an entry refuses (an argument only a raise can lend)."""
        parameter: Parameter | None = self.raiser.parameter
        return parameter is not None and parameter.type_name in NEEDS_RAISE_ARGUMENTS


def direct_cases(model: Model) -> list[DirectCase]:
    """One case per interaction raiser, on the first class table in ledger order that classes.create makes."""
    cases: list[DirectCase] = []
    refused: set[str] = not_made_from_stable_id()
    segment: str = ""
    raisers: list[Raiser] = []
    for segment, raisers in model.raisers.items():
        holder: str | None = None
        name: str = ""
        candidates: list[str] = [segment] + model.creatable if segment in model.creatable else list(model.creatable)
        for name in candidates:
            if name not in refused and segment in table_segments(model, name):
                holder = name
                break
        if holder is None:
            continue
        raiser: Raiser
        for raiser in raisers:
            if raiser.kind == "interaction":
                cases.append(DirectCase(holder, segment, raiser))
    return cases


C_TEST_PREAMBLE: str = """/* Kit part: the class tables (GF_TABLE_CLASSES, since 1.3), per entry the
 * order contract of gf_abi_classes.h: the entry runs once per raise, before the
 * subscribers; code after base runs after them; an entry that skips base
 * suppresses them; base after disposal gives GF_STATUS_STALE_HANDLE and no
 * entry runs after disposal; release runs once, at destruction, and never for
 * a refused table. Then the refusals, base_raiser, a direct base call and
 * base from another thread. */

#include "gf_conformance_internal.h"

#include "gf_conformance_pthread.h"
#include <string.h>

/* What an entry does with base. */
#define CLASS_MODE_AROUND 0u
#define CLASS_MODE_SUPPRESS 1u
#define CLASS_MODE_DISPOSE 2u

/* One object's instance: the marks its entry and subscriber leave, in order
 * ("B" before base, "S" a subscriber, "A" after base). */
typedef struct class_trace {
    gf_kit* kit;
    uint32_t mode;
    uint32_t entries;
    uint32_t releases;
    uint32_t mark_count;
    gf_status base_status;
    uint32_t reserved;
    char marks[16];
} class_trace;

static void class_mark(class_trace* trace, char mark) {
    if ((*trace).mark_count + 1u < sizeof((*trace).marks)) {
        (*trace).marks[(*trace).mark_count] = mark;
        ++(*trace).mark_count;
        (*trace).marks[(*trace).mark_count] = '\\0';
    }
}

static void class_reset(class_trace* trace) {
    (*trace).entries = 0u;
    (*trace).mark_count = 0u;
    (*trace).marks[0] = '\\0';
    (*trace).base_status = GF_STATUS_OK;
}

static void GF_CALL class_entry(void* instance, gf_object self, gf_event* event, gf_base_raiser base) {
    class_trace* trace = (class_trace*)instance;
    ++(*trace).entries;
    class_mark(trace, 'B');
    if ((*trace).mode == CLASS_MODE_SUPPRESS) {
        return;
    }
    if ((*trace).mode == CLASS_MODE_DISPOSE) {
        (void)(*(*trace).kit).objects.dispose(self);
        (*trace).base_status = base(self, event);
        return;
    }
    (*trace).base_status = base(self, event);
    class_mark(trace, 'A');
}

static void GF_CALL class_release(void* instance) {
    class_trace* trace = (class_trace*)instance;
    ++(*trace).releases;
}

static void GF_CALL class_subscriber(void* context, gf_event* event) {
    (void)event;
    class_mark((class_trace*)context, 'S');
}

static gf_value class_value(gf_value_kind kind) {
    gf_value value;
    memset(&value, 0, sizeof(value));
    value.struct_size = (uint32_t)sizeof(value);
    value.kind = kind;
    return value;
}

/* The checks of one entry in one mode. */
static void class_run_mode(gf_kit* kit, const gf_class_header* table, const char* label, const char* property,
                           const gf_value* first, const gf_value* second, const char* interaction, uint32_t mode) {
    class_trace trace;
    memset(&trace, 0, sizeof(trace));
    trace.kit = kit;
    trace.mode = mode;
    char name[160];
    gf_object object = 0u;
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: create", label);
    gf_kit_status(kit, (*kit).classes.create(table, gf_kit_text("kit.classes.case"), &trace, &object), GF_STATUS_OK,
                  name);
    if (object == 0u) {
        return;
    }
    gf_subscription subscription = 0u;
    if (interaction != NULL) {
        const gf_callback callback = gf_kit_callback(&class_subscriber, NULL, &trace);
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: subscribe %s", label, interaction);
        gf_kit_status(kit, (*kit).events.subscribe(object, gf_kit_text(interaction), &callback, &subscription),
                      GF_STATUS_OK, name);
    }
    const uint32_t saved_mode = trace.mode;
    trace.mode = CLASS_MODE_AROUND;
    (void)(*kit).properties.set(object, gf_kit_text(property), first);
    class_reset(&trace);
    trace.mode = saved_mode;
    const gf_status written = (*kit).properties.set(object, gf_kit_text(property), second);
    const char* expected = "BA";
    if (mode == CLASS_MODE_AROUND) {
        expected = interaction != NULL ? "BSA" : "BA";
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: the write", label);
        gf_kit_status(kit, written, GF_STATUS_OK, name);
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: base", label);
        gf_kit_status(kit, trace.base_status, GF_STATUS_OK, name);
    } else if (mode == CLASS_MODE_SUPPRESS) {
        expected = "B";
    } else {
        expected = "B";
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: base after disposal", label);
        gf_kit_status(kit, trace.base_status, GF_STATUS_STALE_HANDLE, name);
        const uint32_t entries = trace.entries;
        (void)(*kit).properties.set(object, gf_kit_text(property), first);
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: no entry after disposal", label);
        gf_kit_check(kit, trace.entries == entries, name);
    }
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: one entry", label);
    gf_kit_check(kit, mode == CLASS_MODE_DISPOSE || trace.entries == 1u, name);
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: order %s (got %s)", label, expected, trace.marks);
    gf_kit_check(kit, strcmp(trace.marks, expected) == 0, name);
    if (subscription != 0u && mode != CLASS_MODE_DISPOSE) {
        (void)(*kit).events.disconnect(subscription);
    }
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: release", label);
    gf_kit_status(kit, (*kit).objects.release(object), GF_STATUS_OK, name);
    uint64_t invoked = 0u;
    (void)(*kit).dispatch.run_pending(&invoked);
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: release(instance) once", label);
    gf_kit_check(kit, trace.releases == 1u, name);
}

static void class_run_case(gf_kit* kit, const gf_class_header* table, const char* label, const char* property,
                           const gf_value* first, const gf_value* second, const char* interaction) {
    class_run_mode(kit, table, label, property, first, second, interaction, CLASS_MODE_AROUND);
    class_run_mode(kit, table, label, property, first, second, interaction, CLASS_MODE_SUPPRESS);
    class_run_mode(kit, table, label, property, first, second, interaction, CLASS_MODE_DISPOSE);
}

/* A refused table creates nothing and calls no release. */
static void class_refused(gf_kit* kit, const gf_class_header* table, gf_status expected, const char* name) {
    class_trace trace;
    memset(&trace, 0, sizeof(trace));
    trace.kit = kit;
    gf_object object = 0u;
    gf_kit_status(kit, (*kit).classes.create(table, gf_kit_text("kit.classes.refused"), &trace, &object), expected,
                  name);
    gf_kit_check(kit, object == 0u && trace.releases == 0u, name);
}

typedef struct class_thread_call {
    gf_base_raiser raiser;
    gf_object object;
    gf_status status;
    uint32_t reserved;
} class_thread_call;

static void* class_call_off_thread(void* argument) {
    class_thread_call* call = (class_thread_call*)argument;
    gf_event event;
    memset(&event, 0, sizeof(event));
    event.struct_size = (uint32_t)sizeof(event);
    (*call).status = (*call).raiser((*call).object, &event);
    return NULL;
}

/* An interaction raiser, which the kit cannot raise by input: its base,
 * called directly on an object made from table (which has no entries), runs
 * no entry and the subscribers of its event (interaction, or NULL for a
 * raiser with no event yet), or refuses with expected. */
static void class_run_direct(gf_kit* kit, const gf_class_header* table, const char* label, gf_class_id segment,
                             uint32_t entry, const char* interaction, const char* event_name, gf_status expected) {
    char name[160];
    gf_base_raiser raiser = NULL;
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: base_raiser", label);
    gf_kit_status(kit, (*kit).classes.base_raiser(segment, entry, &raiser), GF_STATUS_OK, name);
    if (raiser == NULL) {
        return;
    }
    class_trace trace;
    memset(&trace, 0, sizeof(trace));
    trace.kit = kit;
    gf_object object = 0u;
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: create", label);
    gf_kit_status(kit, (*kit).classes.create(table, gf_kit_text("kit.classes.direct-case"), &trace, &object),
                  GF_STATUS_OK, name);
    if (object == 0u) {
        return;
    }
    gf_subscription subscription = 0u;
    if (interaction != NULL) {
        const gf_callback callback = gf_kit_callback(&class_subscriber, NULL, &trace);
        /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
        (void)snprintf(name, sizeof(name), "%s: subscribe %s", label, interaction);
        gf_kit_status(kit, (*kit).events.subscribe(object, gf_kit_text(interaction), &callback, &subscription),
                      GF_STATUS_OK, name);
    }
    gf_event event;
    memset(&event, 0, sizeof(event));
    event.struct_size = (uint32_t)sizeof(event);
    event.sender = object;
    event.name = gf_kit_text(event_name);
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: a direct base", label);
    gf_kit_status(kit, raiser(object, &event), expected, name);
    const char* marks = expected == GF_STATUS_OK && interaction != NULL ? "S" : "";
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: a direct base runs %s and no entry (got %s)", label,
                   marks[0] != '\\0' ? "the subscribers" : "no subscriber", trace.marks);
    gf_kit_check(kit, trace.entries == 0u && strcmp(trace.marks, marks) == 0, name);
    if (subscription != 0u) {
        (void)(*kit).events.disconnect(subscription);
    }
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: release", label);
    gf_kit_status(kit, (*kit).objects.release(object), GF_STATUS_OK, name);
    uint64_t invoked = 0u;
    (void)(*kit).dispatch.run_pending(&invoked);
    /* snprintf terminates the text even when it cuts it; a cut label is harmless here. */
    (void)snprintf(name, sizeof(name), "%s: release(instance) once", label);
    gf_kit_check(kit, trace.releases == 1u, name);
}
"""


def c_case(model: Model, case: Case, index: int) -> list[str]:
    raiser: Raiser = case.raiser
    segment_name: str = model.classes[case.segment].snake
    segments: list[str] = table_segments(model, case.table_class)
    label: str = f"{case.table_class} {raiser.cpp_class}::{raiser.method}"
    interaction: str = f'"{raiser.interaction}"' if raiser.interaction else "NULL"
    kind: str = VALUE_KINDS[case.kind]
    lines: list[str] = [f"/* {label}. */",
                        f"static void class_case_{index}(gf_kit* kit) {{",
                        f"    {segment_type(model, case.segment)} segment;",
                        "    memset(&segment, 0, sizeof(segment));",
                        "    segment.struct_size = (uint32_t)sizeof(segment);",
                        f"    segment.class_id = {constant(model, case.segment)};",
                        f"    segment.{raiser.method} = &class_entry;",
                        f"    {table_type(model, case.table_class)} table;",
                        "    memset(&table, 0, sizeof(table));",
                        "    table.header.struct_size = (uint32_t)sizeof(gf_class_header);",
                        "    table.header.abi_minor = GF_ABI_MINOR;",
                        f"    table.header.class_id = {constant(model, case.table_class)};",
                        f"    table.header.segment_count = {len(segments)}u;",
                        "    table.header.release = &class_release;",
                        f"    table.{segment_name} = &segment;",
                        f"    gf_value first = class_value({kind});",
                        f"    first{case.first.split(' = ')[0]} = {case.first.split(' = ')[1]};" if case.kind != "insets"
                        else "    first.insets.left = 1.0;",
                        ]
    if case.kind == "insets":
        lines += ["    first.insets.top = 1.0;", "    first.insets.right = 1.0;", "    first.insets.bottom = 1.0;"]
    lines.append(f"    gf_value second = class_value({kind});")
    if case.kind == "insets":
        lines += ["    second.insets.left = 2.0;", "    second.insets.top = 2.0;", "    second.insets.right = 2.0;",
                  "    second.insets.bottom = 2.0;"]
    else:
        lines.append(f"    second{case.second.split(' = ')[0]} = {case.second.split(' = ')[1]};")
    lines += [f'    class_run_case(kit, &table.header, "{label}", "{raiser.property}", &first, &second, '
              f"{interaction});",
              "}",
              ""]
    return lines


def c_refusals(model: Model, cases: list[Case]) -> list[str]:
    if not cases:
        return ["static void class_refusals(gf_kit* kit) {", "    (void)kit;", "}", ""]
    case: Case = cases[0]
    for candidate in cases:
        if candidate.raiser.interaction is not None:
            case = candidate
            break
    raiser: Raiser = case.raiser
    segments: list[str] = table_segments(model, case.table_class)
    segment_name: str = model.classes[case.segment].snake
    table: str = table_type(model, case.table_class)
    lines: list[str] = [
        "/* The refusals, base_raiser, a direct base call and base from another thread. */",
        "static void class_refusals(gf_kit* kit) {",
        f"    {segment_type(model, case.segment)} segment;",
        "    memset(&segment, 0, sizeof(segment));",
        "    segment.struct_size = (uint32_t)sizeof(segment);",
        f"    segment.class_id = {constant(model, case.segment)};",
        f"    segment.{raiser.method} = &class_entry;",
        f"    {table} table;",
        "    memset(&table, 0, sizeof(table));",
        "    table.header.struct_size = (uint32_t)sizeof(gf_class_header);",
        "    table.header.abi_minor = GF_ABI_MINOR;",
        f"    table.header.class_id = {constant(model, case.table_class)};",
        f"    table.header.segment_count = {len(segments)}u;",
        "    table.header.release = &class_release;",
        f"    table.{segment_name} = &segment;",
        "",
        '    class_refused(kit, NULL, GF_STATUS_INVALID_ARGUMENT, "classes.create refuses a null table");',
        "    table.header.struct_size = 8u;",
        '    class_refused(kit, &table.header, GF_STATUS_INVALID_ARGUMENT, "classes.create refuses a short header");',
        "    table.header.struct_size = (uint32_t)sizeof(gf_class_header);",
        "    table.header.abi_minor = GF_ABI_MINOR + 1u;",
        '    class_refused(kit, &table.header, GF_STATUS_UNSUPPORTED_VERSION, "classes.create refuses a newer minor");',
        "    table.header.abi_minor = GF_ABI_MINOR;",
        f"    table.header.segment_count = {len(segments) + 1}u;",
        '    class_refused(kit, &table.header, GF_STATUS_INVALID_ARGUMENT, "classes.create refuses too many segments");',
        f"    table.header.segment_count = {len(segments)}u;",
        "    segment.class_id = 4000000000u;",
        '    class_refused(kit, &table.header, GF_STATUS_INVALID_ARGUMENT, "classes.create refuses a foreign segment");',
        f"    segment.class_id = {constant(model, case.segment)};",
        "    segment.struct_size = 4u;",
        '    class_refused(kit, &table.header, GF_STATUS_INVALID_ARGUMENT, "classes.create refuses a short segment");',
        "    segment.struct_size = (uint32_t)sizeof(segment);",
        "    table.header.class_id = 4000000000u;",
        '    class_refused(kit, &table.header, GF_STATUS_NOT_FOUND, "classes.create refuses an unknown class");',
        f"    table.header.class_id = {constant(model, case.table_class)};",
        "",
        "    gf_base_raiser raiser = NULL;",
        f"    gf_kit_status(kit, (*kit).classes.base_raiser({constant(model, case.segment)}, "
        f"{entry_index(model, raiser)}u, &raiser), GF_STATUS_OK,",
        '                  "classes.base_raiser gives the entry\'s base");',
        '    gf_kit_check(kit, raiser != NULL, "classes.base_raiser writes the base");',
        "    gf_base_raiser none = NULL;",
        f"    gf_kit_status(kit, (*kit).classes.base_raiser({constant(model, case.segment)}, 100000u, &none), "
        "GF_STATUS_NOT_FOUND,",
        '                  "classes.base_raiser refuses an unknown entry");',
        "    gf_kit_status(kit, (*kit).classes.base_raiser(4000000000u, 0u, &none), GF_STATUS_NOT_FOUND,",
        '                  "classes.base_raiser refuses an unknown class");',
        "    if (raiser == NULL) {",
        "        return;",
        "    }",
        "",
        "    class_trace trace;",
        "    memset(&trace, 0, sizeof(trace));",
        "    trace.kit = kit;",
        "    gf_object object = 0u;",
        '    gf_kit_status(kit, (*kit).classes.create(&table.header, gf_kit_text("kit.classes.direct"), &trace, '
        "&object), GF_STATUS_OK,",
        '                  "classes.create for a direct base");',
        "    if (object == 0u) {",
        "        return;",
        "    }",
    ]
    if raiser.interaction is not None:
        lines += [
            "    const gf_callback callback = gf_kit_callback(&class_subscriber, NULL, &trace);",
            "    gf_subscription subscription = 0u;",
            f'    (void)(*kit).events.subscribe(object, gf_kit_text("{raiser.interaction}"), &callback, &subscription);',
        ]
    lines += [
        "    gf_event event;",
        "    memset(&event, 0, sizeof(event));",
        "    event.struct_size = (uint32_t)sizeof(event);",
        "    event.sender = object;",
        f'    event.name = gf_kit_text("{raiser.property}");',
        '    gf_kit_status(kit, raiser(object, &event), GF_STATUS_OK, "a base called outside an entry");',
        '    gf_kit_check(kit, trace.entries == 0u, "a direct base runs no entry");',
    ]
    if raiser.interaction is not None:
        lines += ['    gf_kit_check(kit, strcmp(trace.marks, "S") == 0, "a direct base runs the subscribers");']
    lines += [
        "    class_thread_call call;",
        "    memset(&call, 0, sizeof(call));",
        "    call.raiser = raiser;",
        "    call.object = object;",
        "    pthread_t thread;",
        "    if (pthread_create(&thread, NULL, &class_call_off_thread, &call) == 0) {",
        "        (void)pthread_join(thread, NULL);",
        '        gf_kit_status(kit, call.status, GF_STATUS_WRONG_THREAD, "base from another thread");',
        "    }",
        '    gf_kit_status(kit, (*kit).objects.dispose(object), GF_STATUS_OK, "dispose the direct object");',
        '    gf_kit_status(kit, raiser(object, &event), GF_STATUS_STALE_HANDLE, "a direct base after disposal");',
        '    gf_kit_status(kit, (*kit).objects.release(object), GF_STATUS_OK, "release the direct object");',
        "    uint64_t invoked = 0u;",
        "    (void)(*kit).dispatch.run_pending(&invoked);",
        '    gf_kit_check(kit, trace.releases == 1u, "the direct object\'s release(instance) once");',
        "}",
        "",
    ]
    return lines


def c_direct_case(model: Model, case: DirectCase, index: int) -> list[str]:
    raiser: Raiser = case.raiser
    segments: list[str] = table_segments(model, case.table_class)
    label: str = f"{case.table_class} {raiser.cpp_class}::{raiser.method}"
    interaction: str = f'"{raiser.interaction}"' if raiser.interaction else "NULL"
    expected: str = "GF_STATUS_INVALID_ARGUMENT" if case.refused else "GF_STATUS_OK"
    return [f"/* {label}: a direct base. */",
            f"static void class_direct_{index}(gf_kit* kit) {{",
            f"    {table_type(model, case.table_class)} table;",
            "    memset(&table, 0, sizeof(table));",
            "    table.header.struct_size = (uint32_t)sizeof(gf_class_header);",
            "    table.header.abi_minor = GF_ABI_MINOR;",
            f"    table.header.class_id = {constant(model, case.table_class)};",
            f"    table.header.segment_count = {len(segments)}u;",
            "    table.header.release = &class_release;",
            f'    class_run_direct(kit, &table.header, "{label}", {constant(model, case.segment)}, '
            f'{entry_index(model, raiser)}u, {interaction}, "{raiser.event_name}",',
            f"                     {expected});",
            "}",
            ""]


def render_c_test(model: Model) -> str:
    cases: list[Case] = []
    skipped: list[str] = []
    cases, skipped = test_cases(model)
    directs: list[DirectCase] = direct_cases(model)
    lines: list[str] = [GENERATED_C, C_TEST_PREAMBLE]
    if skipped:
        lines.append("/* Entries with no case yet:")
        text: str = ""
        for text in skipped:
            lines.append(f" * - {text}")
        lines.append(" */")
        lines.append("")
    case: Case
    index: int = 0
    for index, case in enumerate(cases):
        lines += c_case(model, case, index)
    direct: DirectCase
    for index, direct in enumerate(directs):
        lines += c_direct_case(model, direct, index)
    lines += c_refusals(model, cases)
    lines.append("void gf_kit_classes(gf_kit* kit) {")
    for index in range(len(cases)):
        lines.append(f"    class_case_{index}(kit);")
    for index in range(len(directs)):
        lines.append(f"    class_direct_{index}(kit);")
    lines.append("    class_refusals(kit);")
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


CSHARP_TEST_PREAMBLE: str = """using System;
using System.Collections.Generic;
using GuiForms.Forms;
using GuiForms.Interop;

namespace GuiForms.Forms.Tests;

/// <summary>What an override does with the base.</summary>
internal enum OverrideMode
{
    around,
    suppress,
}

/// <summary>The marks an override and its subscriber leave, in order.</summary>
internal sealed class HookLog
{
    public readonly List<char> marks = new List<char>();
    public OverrideMode mode = OverrideMode.around;

    public string text => new string(marks.ToArray());
}
"""


def csharp_value(case: Case, second: bool) -> list[str]:
    """The statements that build the case's first or second value as a gf_value named value."""
    raw: str = case.second if second else case.first
    field_name, _, literal = raw.partition(" = ")
    member: str = field_name.lstrip(".")
    lines: list[str] = ["gf_value value = default;", "value.struct_size = (uint)sizeof(gf_value);",
                        f"value.kind = Constants.{VALUE_KINDS[case.kind]};"]
    if case.kind == "insets":
        amount: str = "2.0" if second else "1.0"
        side: str = ""
        for side in ("left", "top", "right", "bottom"):
            lines.append(f"value.insets.{side} = {amount};")
        return lines
    cs_literal: str = literal
    if member == "color":
        cs_literal = "0x" + literal[2:].rstrip("u").upper() + "u"
    lines.append(f"value.{member} = {cs_literal};")
    return lines


def csharp_direct_class(case: DirectCase, index: int) -> list[str]:
    raiser: Raiser = case.raiser
    return [f"/// <summary>{case.table_class} overriding {raiser.hook_name}, raised by a direct call.</summary>",
            f"internal sealed class Direct{index} : {case.table_class}",
            "{",
            "    private readonly HookLog log;",
            "",
            f"    public Direct{index}(HookLog log)",
            f'        : base("kit.forms.direct-{index}")',
            "    {",
            "        this.log = log;",
            "    }",
            "",
            f"    protected override void {raiser.hook_name}({managed_arguments(raiser)} e)",
            "    {",
            "        log.marks.Add('B');",
            "        if (log.mode == OverrideMode.suppress)",
            "        {",
            "            return;",
            "        }",
            f"        base.{raiser.hook_name}(e);",
            "        log.marks.Add('A');",
            "    }",
            "",
            "    /// <summary>The hook called directly, as Windows Forms allows.</summary>",
            "    public void raise_directly()",
            "    {",
            f"        {raiser.hook_name}({managed_made(raiser)});",
            "    }",
            "}",
            ""]


def csharp_direct_run(case: DirectCase, index: int) -> list[str]:
    raiser: Raiser = case.raiser
    expected: str = "BSA" if raiser.interaction else "BA"
    lines: list[str] = [f"    private static void run_direct{index}(Action<bool, string> check)",
                        "    {",
                        f'        string label = "{case.table_class}.{raiser.hook_name}";',
                        "        foreach (OverrideMode mode in new[] { OverrideMode.around, OverrideMode.suppress })",
                        "        {",
                        "            HookLog log = new HookLog();",
                        f"            using Direct{index} control = new Direct{index}(log);"]
    if raiser.interaction:
        lines.append(f'            using SubscriptionScope scope = SubscriptionScope.subscribe(control, '
                     f'"{raiser.interaction}", log);')
    lines += ["            log.mode = mode;",
              "            control.raise_directly();",
              f'            string expected = mode == OverrideMode.around ? "{expected}" : "B";',
              '            check(log.text == expected, label + " called directly, " + mode + ": order " + expected + '
              '", got " + log.text);',
              "        }",
              "    }",
              ""]
    return lines


def render_csharp_test(model: Model) -> str:
    cases: list[Case] = test_cases(model)[0]
    # An interaction raiser whose base refuses outside a raise has no direct case.
    directs: list[DirectCase] = [case for case in direct_cases(model)
                                 if not case.refused and case.segment in reachable_segments(model)]
    lines: list[str] = [GENERATED_CS, CSHARP_TEST_PREAMBLE]
    index: int = 0
    case: Case
    for index, case in enumerate(cases):
        raiser: Raiser = case.raiser
        lines += [f"/// <summary>{case.table_class} overriding {raiser.hook_name}.</summary>",
                  f"internal sealed class Case{index} : {case.table_class}",
                  "{",
                  "    private readonly HookLog log;",
                  "",
                  f"    public Case{index}(HookLog log)",
                  f'        : base("kit.forms.case-{index}")',
                  "    {",
                  "        this.log = log;",
                  "    }",
                  "",
                  f"    protected override void {raiser.hook_name}({managed_arguments(raiser)} e)",
                  "    {",
                  "        log.marks.Add('B');",
                  "        if (log.mode == OverrideMode.suppress)",
                  "        {",
                  "            return;",
                  "        }",
                  f"        base.{raiser.hook_name}(e);",
                  "        log.marks.Add('A');",
                  "    }",
                  "",
                  "    /// <summary>The hook called directly, as Windows Forms allows.</summary>",
                  "    public void raise_directly()",
                  "    {",
                  f"        {raiser.hook_name}({managed_made(raiser)});",
                  "    }",
                  "}",
                  ""]
    direct: DirectCase
    for index, direct in enumerate(directs):
        lines += csharp_direct_class(direct, index)
    if cases:
        lines += ["/// <summary>A subclass that overrides nothing: its table carries no entry.</summary>",
                  f"internal sealed class PlainCase : {cases[0].table_class}",
                  "{",
                  "    public PlainCase()",
                  '        : base("kit.forms.plain")',
                  "    {",
                  "    }",
                  "}",
                  ""]
    lines += ["internal static unsafe class ClassHookTests", "{",
              "    /// <summary>Runs every case through check.</summary>",
              "    public static void run(Action<bool, string> check)",
              "    {"]
    for index in range(len(cases)):
        lines.append(f"        run_case{index}(check);")
    for index in range(len(directs)):
        lines.append(f"        run_direct{index}(check);")
    if cases:
        first: Case = cases[0]
        key: str = f"HookKeys.{model.classes[first.segment].snake}_{first.raiser.method}"
        lines += [f"        check(!ClassTables.has_entry(typeof(PlainCase), {key}), "
                  "\"a class that overrides nothing has no entry\");",
                  f"        check(ClassTables.has_entry(typeof(Case0), {key}), \"an overridden hook has its entry\");"]
    lines += ["    }", ""]
    for index, case in enumerate(cases):
        raiser = case.raiser
        expected: str = "BSA" if raiser.interaction else "BA"
        lines += [f"    private static void run_case{index}(Action<bool, string> check)",
                  "    {",
                  f'        string label = "{case.table_class}.{raiser.hook_name}";',
                  "        foreach (OverrideMode mode in new[] { OverrideMode.around, OverrideMode.suppress })",
                  "        {",
                  "            HookLog log = new HookLog();",
                  f"            using Case{index} control = new Case{index}(log);"]
        if raiser.interaction:
            lines.append(f'            using SubscriptionScope scope = SubscriptionScope.subscribe(control, '
                         f'"{raiser.interaction}", log);')
        lines += [f"            write{index}(control, false);",
                  "            log.marks.Clear();",
                  "            log.mode = mode;",
                  f"            write{index}(control, true);",
                  f'            string expected = mode == OverrideMode.around ? "{expected}" : "B";',
                  '            check(log.text == expected, label + " " + mode + ": order " + expected + ", got " + '
                  "log.text);",
                  "            if (mode == OverrideMode.around)",
                  "            {",
                  "                log.marks.Clear();",
                  "                control.raise_directly();",
                  f'                check(log.text == "{expected}", label + " called directly: got " + log.text);',
                  "            }",
                  "        }",
                  "    }",
                  "",
                  f"    private static void write{index}(Case{index} control, bool second)",
                  "    {",
                  "        if (second)",
                  "        {"]
        lines += ["            " + line for line in csharp_value(case, True)]
        lines += [f'            PropertyWrites.set(control, "{raiser.property}"u8, value);',
                  "            return;",
                  "        }",
                  "        {"]
        lines += ["            " + line for line in csharp_value(case, False)]
        lines += [f'            PropertyWrites.set(control, "{raiser.property}"u8, value);',
                  "        }",
                  "    }",
                  ""]
    for index, direct in enumerate(directs):
        lines += csharp_direct_run(direct, index)
    lines += ["}", ""]
    return "\n".join(lines)


# ---------------------------------------------------------------------------
# Writing and checking.

def outputs(model: Model, tests_root: Path | None) -> dict[Path, str]:
    """Every generated file and its text; the C# hook test only with a
    gui_forms_tests checkout (tests_root)."""
    files: dict[Path, str] = {
        HEADER: render_header(model),
        CPP_DIR / "abi_class_segments.hpp": render_segments(model),
        CPP_DIR / "abi_class_registry.cpp": render_registry(model),
        LEDGER: json.dumps(model.ledger, indent=2) + "\n",
        C_TEST: render_c_test(model),
    }
    if tests_root is not None:
        files[tests_root / CSHARP_TEST_RELATIVE] = render_csharp_test(model)
    name: str = ""
    text: str = ""
    for name, text in csharp_files(model).items():
        files[CSHARP_DIR / name] = text
    return files


def stale_extras(files: dict[Path, str]) -> list[Path]:
    """Generated C# files no longer produced."""
    present: list[Path] = sorted(CSHARP_DIR.glob("*.g.cs")) if CSHARP_DIR.exists() else []
    return [path for path in present if path not in files]


def main(argv: list[str] | None = None) -> int:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail when a committed output differs")
    parser.add_argument("--previous", type=Path,
                        help="an earlier ledger the current one must extend (append-only check)")
    parser.add_argument("--tests-root", type=Path,
                        help="the gui_forms_tests checkout whose C# hook test to write or check "
                             "(default: ../gui_forms_tests when present)")
    arguments: argparse.Namespace = parser.parse_args(argv)
    tests_root: Path | None = arguments.tests_root
    if tests_root is None and (ROOT.parent / "gui_forms_tests" / "tests").is_dir():
        tests_root = ROOT.parent / "gui_forms_tests"
    if tests_root is not None:
        tests_root = tests_root.resolve()
    try:
        model: Model = build_model()
    except TableError as error:
        print(f"abi_class_tables: {error}", file=sys.stderr)
        return 1
    failed: int = 0
    if arguments.previous is not None:
        problem: str = ""
        for problem in check_append_only(load_json(arguments.previous), model.ledger):
            print(f"abi_class_tables: append-only: {problem}", file=sys.stderr)
            failed = 1
    files: dict[Path, str] = outputs(model, tests_root)
    path: Path
    text: str = ""
    for path, text in files.items():
        current: str | None = path.read_text(encoding="utf-8") if path.exists() else None
        if path == HEADER:
            text = contract_lines.keep_contract_lines(current, text)
        if current == text:
            continue
        if arguments.check:
            shown: str = path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else path.as_posix()
            print(f"abi_class_tables: {shown} is stale; "
                  "run `python3 -B tools/abi_class_tables.py`", file=sys.stderr)
            failed = 1
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")
    for path in stale_extras(files):
        if arguments.check:
            print(f"abi_class_tables: {path.relative_to(ROOT).as_posix()} is not generated", file=sys.stderr)
            failed = 1
            continue
        path.unlink()
    if not failed:
        entries: int = sum(len(raisers) for raisers in model.raisers.values())
        print(f"abi_class_tables: {len(model.ledger['classes'])} class ids, {len(model.raisers)} segments "
              f"({entries} entries), {len(model.creatable)} class tables"
              f"{' (checked)' if arguments.check else ''}")
    return failed


if __name__ == "__main__":
    sys.exit(main())

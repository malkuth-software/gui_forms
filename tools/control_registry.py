"""Load, validate, and render the GUI.Forms control registry (manifests/controls.json).

The registry is the single list of public control and component types that the
Gallery navigation and the docs by-function/alphabetical indexes consume (the
README links to the by-function index rather than carrying a table). This
module has these jobs:

- ``check``: validate every record and prove coverage both ways against the
  public headers (see ``scan_public_control_types`` for the exact rule);
- ``render``: write ``docs/controls/generated/by-function.md``,
  ``docs/controls/generated/alphabetical.md`` and
  ``docs/controls/generated/members.md`` (the member manifest's summary) and
  ``docs/controls/generated/not-covered.md`` (every Windows Forms type and member
  GUI.Forms does not provide, with its reason), or
  prove the committed files are current with ``--check``;
- ``members``: write the member manifest, ``manifests/members.json``
  (tools/member_manifest.py), or with ``--check`` fail when it and the
  registry, schema or headers disagree;
- ``emit-cpp``: write ``demo/gallery_catalog.inc``, the constexpr C++ array the
  GUI.Forms Gallery builds its navigation and page headers from, or prove the
  committed file is current with ``--check``;
- ``emit-abi``: write ``src/abi/stable/schema/abi_schema_catalog.hpp``, the
  C ABI's table of every type with the recipes it describes and creates the
  type by, or prove the committed file is current with ``--check``;
- ``emit-forms``: write ``src/controls/form_catalog/form_registry_catalog.hpp``, the
  form compiler's table of every type with its C++ class and header, or prove
  the committed file is current with ``--check``.

Standard library only; Python 3.12+.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

ROOT: Path = Path(__file__).resolve().parent.parent
REGISTRY_PATH: Path = ROOT / "manifests" / "controls.json"
INCLUDE_ROOT: Path = ROOT / "include"
HEADER_ROOT: Path = INCLUDE_ROOT / "gui_forms"
GENERATED_DIR: Path = ROOT / "docs" / "controls" / "generated"
BY_FUNCTION_NAME: str = "by-function.md"
ALPHABETICAL_NAME: str = "alphabetical.md"
MEMBERS_NAME: str = "members.md"
NOT_COVERED_NAME: str = "not-covered.md"
GUI_FORMS_ONLY_LABEL: str = "GUI.Forms-only"
MEMBER_MANIFEST_PATH: Path = ROOT / "manifests" / "members.json"
GALLERY_CATALOG_PATH: Path = ROOT / "demo" / "gallery_catalog.inc"
ABI_CATALOG_PATH: Path = ROOT / "src" / "abi" / "stable" / "schema" / "abi_schema_catalog.hpp"
FORMS_CATALOG_PATH: Path = ROOT / "src" / "controls" / "form_catalog" / "form_registry_catalog.hpp"

# Fixed WinForms-style by-function categories, in render order.
CATEGORIES: tuple[str, ...] = (
    "Commands",
    "Text editing",
    "Information display",
    "Selection from a list",
    "Value setting",
    "Date setting",
    "Grouping",
    "Layout",
    "Scrolling",
    "Menus and commands",
    "Dialogs and overlays",
    "Drawing",
    "Diagnostics",
    "Components",
)
STATUSES: tuple[str, ...] = ("stable", "provisional", "lab")
REQUIRED_FIELDS: tuple[str, ...] = (
    "id",
    "type",
    "header",
    "category",
    "purpose",
    "winforms",
    "status",
    "gallery_page",
    "doc",
)
# `windows_forms_name`: the Windows Forms type name an importer maps to this
# control when it differs from `type` (owner decision, 2026-10-26: an
# imported FlowLayoutPanel becomes FlowLayoutPanelCompat). Every importer
# reads this one table; a record without it is imported by its own name.
# `construction`: how an instance is made. Omitted, the type is made from a
# stable id alone (or, for a component, from nothing), and the Gallery,
# the C ABI's objects.create and the form compiler offer it by id.
# "definition": the type is made only from a definition (a .control
# document's CompositeDefinition, CompositeControl): every catalog still
# lists it, so the schema and a designer know such controls exist, but none
# offers it as creatable by id; each routes it through its definitions
# (the C ABI's custom controls table, load_composite).
OPTIONAL_FIELDS: tuple[str, ...] = ("windows_forms_name", "construction")
CONSTRUCTION_STABLE_ID: str = "stable_id"
CONSTRUCTION_DEFINITION: str = "definition"
CONSTRUCTIONS: tuple[str, ...] = (CONSTRUCTION_STABLE_ID, CONSTRUCTION_DEFINITION)

# Coverage rule roots: a header class counts as a public control/component type
# when its base-class chain reaches one of these (the roots themselves are not
# registry entries).
HIERARCHY_ROOTS: frozenset[str] = frozenset({"Control", "Component"})
# Types admitted to the registry although they derive from neither root. Each
# entry carries the reason so the exception stays auditable.
ADMITTED_SERVICE_TYPES: Mapping[str, str] = {
    "LiveSurface": "renderer-neutral latest-frame surface consumed by Window; not a Component by design",
}
# Types whose chain reaches a root but which are not controls or components
# a program places or creates: keyed by header (relative to include/) and
# type name, each with its reason, so the exception stays auditable.
NON_CONTROL_TYPES: Mapping[tuple[str, str], str] = {
    ("gui_forms/a661/display/display.hpp", "Display"): (
        "gui_forms::a661::Display attaches ARINC 661 crew-event routing to controls a program already built, "
        "from a control tree and an address table; it is a Component only to own its subscriptions, and is "
        "neither placed nor created by id"
    ),
    ("gui_forms/controls/hosted_document.hpp", "HostedCloseSequence"): (
        "gui_forms::HostedCloseSequence is a frame's close helper that asks a list of HostedDocuments their save "
        "questions in turn; it is made from those documents, is a Component only to own its subscription and "
        "event, and is neither placed nor created by id"
    ),
}

KEBAB_CASE: re.Pattern[str] = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*$")
# Registry ids are registered names (owner decision 8): snake_case, the words
# of the C++ type name. CSS-family documents write them in kebab-case.
SNAKE_CASE: re.Pattern[str] = re.compile(r"^[a-z][a-z0-9]*(_[a-z0-9]+)*$")
_TYPE_WORD: re.Pattern[str] = re.compile(r"[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z0-9]+|[A-Z]+")


def type_words(type_name: str) -> list[str]:
    """The words of a type's name. An all-capitals word right after a digit
    stays with the word before it, so "Plot3DView" is "Plot3D", "View"
    (a "3D" or "2D" is one word); a capitalised word after a digit is its
    own ("Utf8Offset" is "Utf8", "Offset")."""
    words: list[str] = []
    for word in _TYPE_WORD.findall(type_name):
        if words and words[-1][-1].isdigit() and word.isupper():
            words[-1] = words[-1] + word
        else:
            words.append(word)
    return words


def registered_id(type_name: str) -> str:
    """The registry id a type's name spells: "HScrollBar" is "h_scroll_bar",
    "Plot3DView" is "plot3d_view"."""
    return "_".join(word.lower() for word in type_words(type_name))
CPP_IDENTIFIER: re.Pattern[str] = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

# Namespace-level class/struct declarations with a base-clause. Column 0 only:
# nested (indented) declarations are implementation detail. Templates are
# captured so the scan can exclude them (a class template is not a toolbox type
# until instantiated).
_DECLARATION: re.Pattern[str] = re.compile(
    r"^(?P<template>template\s*<[^\n]*>\s*\n)?"
    r"(?:class|struct)\s+(?:GUI_FORMS_API\s+)?(?P<name>[A-Za-z_]\w*)\s*(?:final\s*)?"
    r"(?P<bases>:\s*[^{;]*?)?\s*\{",
    re.MULTILINE,
)
_BLOCK_COMMENT: re.Pattern[str] = re.compile(r"/\*.*?\*/", re.DOTALL)
_LINE_COMMENT: re.Pattern[str] = re.compile(r"//[^\n]*")
_BASE_NAME: re.Pattern[str] = re.compile(r"(?:[A-Za-z_]\w*::)*([A-Za-z_]\w*)")


class RegistryError(Exception):
    """Raised when the registry file cannot be loaded or is malformed."""


@dataclass(frozen=True)
class ControlRecord:
    id: str
    type: str
    header: str
    category: str
    purpose: str
    winforms: str
    status: str
    gallery_page: str | None
    doc: str
    windows_forms_name: str | None = None
    construction: str = CONSTRUCTION_STABLE_ID

    @staticmethod
    def from_mapping(raw: Mapping[str, object], index: int) -> ControlRecord:
        missing: list[str] = [field for field in REQUIRED_FIELDS if field not in raw]
        if missing:
            raise RegistryError(f"record {index}: missing field(s) {', '.join(missing)}")
        extra: list[str] = sorted(set(raw) - set(REQUIRED_FIELDS) - set(OPTIONAL_FIELDS))
        if extra:
            raise RegistryError(f"record {index}: unknown field(s) {', '.join(extra)}")
        values: dict[str, object] = dict(raw)
        for field in REQUIRED_FIELDS:
            value: object = values[field]
            if field == "gallery_page":
                if value is not None and not isinstance(value, str):
                    raise RegistryError(f"record {index}: gallery_page must be a string or null")
            elif not isinstance(value, str):
                raise RegistryError(f"record {index}: {field} must be a string")
        alias: object = values.get("windows_forms_name")
        if alias is not None and not isinstance(alias, str):
            raise RegistryError(f"record {index}: windows_forms_name must be a string")
        construction: object = values.get("construction", CONSTRUCTION_STABLE_ID)
        if not isinstance(construction, str):
            raise RegistryError(f"record {index}: construction must be a string")
        return ControlRecord(
            id=str(values["id"]),
            type=str(values["type"]),
            header=str(values["header"]),
            category=str(values["category"]),
            purpose=str(values["purpose"]),
            winforms=str(values["winforms"]),
            status=str(values["status"]),
            gallery_page=values["gallery_page"] if values["gallery_page"] is None else str(values["gallery_page"]),
            doc=str(values["doc"]),
            windows_forms_name=None if alias is None else str(alias),
            construction=construction,
        )


@dataclass(frozen=True)
class Registry:
    records: tuple[ControlRecord, ...]
    notes: tuple[str, ...]

    def by_category(self) -> dict[str, list[ControlRecord]]:
        groups: dict[str, list[ControlRecord]] = {category: [] for category in CATEGORIES}
        for record in self.records:
            groups.setdefault(record.category, []).append(record)
        for members in groups.values():
            members.sort(key=lambda record: record.type.lower())
        return groups


@dataclass(frozen=True)
class ScannedType:
    name: str
    header: str  # relative to include/
    bases: tuple[str, ...]
    is_template: bool


def load_registry(path: Path = REGISTRY_PATH) -> Registry:
    try:
        document: object = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError as error:
        raise RegistryError(f"registry not found: {path}") from error
    except json.JSONDecodeError as error:
        raise RegistryError(f"registry is not valid JSON: {path}: {error}") from error
    if not isinstance(document, dict):
        raise RegistryError("registry root must be an object")
    controls: object = document.get("controls")
    if not isinstance(controls, list):
        raise RegistryError("registry must contain a 'controls' array")
    notes_raw: object = document.get("notes", [])
    notes: tuple[str, ...] = tuple(str(note) for note in notes_raw) if isinstance(notes_raw, list) else ()
    records: list[ControlRecord] = []
    for index, raw in enumerate(controls):
        if not isinstance(raw, dict):
            raise RegistryError(f"record {index}: must be an object")
        records.append(ControlRecord.from_mapping(raw, index))
    return Registry(records=tuple(records), notes=notes)


# --------------------------------------------------------------------------- scan


def _strip_comments(source: str) -> str:
    without_blocks: str = _BLOCK_COMMENT.sub(lambda match: "\n" * match.group(0).count("\n"), source)
    return _LINE_COMMENT.sub("", without_blocks)


def _base_names(clause: str | None) -> tuple[str, ...]:
    if clause is None:
        return ()
    body: str = clause.lstrip(":")
    names: list[str] = []
    depth: int = 0
    current: list[str] = []
    for character in body:
        if character == "<":
            depth += 1
        elif character == ">":
            depth -= 1
        if character == "," and depth == 0:
            names.append("".join(current))
            current = []
        else:
            current.append(character)
    names.append("".join(current))
    result: list[str] = []
    for item in names:
        tokens: list[str] = [token for token in item.replace("\n", " ").split(" ") if token]
        tokens = [token for token in tokens if token not in {"public", "protected", "private", "virtual"}]
        if not tokens:
            continue
        head: str = tokens[0]
        template_cut: int = head.find("<")
        if template_cut >= 0:
            head = head[:template_cut]
        match: re.Match[str] | None = _BASE_NAME.fullmatch(head.strip())
        if match is not None:
            result.append(match.group(1))
    return tuple(result)


def scan_declarations(include_root: Path = INCLUDE_ROOT, header_root: Path | None = None) -> list[ScannedType]:
    """Return every namespace-level class/struct declaration under header_root."""
    root: Path = header_root if header_root is not None else include_root / "gui_forms"
    found: list[ScannedType] = []
    for header in sorted(root.rglob("*.hpp")):
        source: str = _strip_comments(header.read_text(encoding="utf-8"))
        relative: str = header.relative_to(include_root).as_posix()
        for match in _DECLARATION.finditer(source):
            found.append(
                ScannedType(
                    name=match.group("name"),
                    header=relative,
                    bases=_base_names(match.group("bases")),
                    is_template=match.group("template") is not None,
                )
            )
    return found


def scan_public_control_types(include_root: Path = INCLUDE_ROOT, header_root: Path | None = None) -> dict[str, str]:
    """Map type name -> header (relative to include/) for every registry-eligible type.

    Rule: a non-template class or struct declared at namespace level (column 0)
    in a header under include/gui_forms/ whose base-class chain, resolved across
    all scanned headers, reaches ``Control`` or ``Component``. The two roots are
    excluded, and so are the types ``NON_CONTROL_TYPES`` names by header. Types
    listed in ``ADMITTED_SERVICE_TYPES`` are added explicitly.
    """
    declarations: list[ScannedType] = scan_declarations(include_root, header_root)
    bases_of: dict[str, tuple[str, ...]] = {}
    header_of: dict[str, str] = {}
    templates: set[str] = set()
    for declaration in declarations:
        if declaration.name in header_of and not declaration.bases:
            # Keep the first full declaration; a later base-less match is a nested/forward helper.
            continue
        bases_of[declaration.name] = declaration.bases
        header_of[declaration.name] = declaration.header
        if declaration.is_template:
            templates.add(declaration.name)

    reach_cache: dict[str, bool] = {}

    def reaches_root(name: str, trail: frozenset[str]) -> bool:
        if name in HIERARCHY_ROOTS:
            return True
        if name in reach_cache:
            return reach_cache[name]
        if name in trail:
            return False
        result: bool = any(reaches_root(base, trail | {name}) for base in bases_of.get(name, ()))
        reach_cache[name] = result
        return result

    eligible: dict[str, str] = {}
    for name, header in header_of.items():
        if name in HIERARCHY_ROOTS or name in templates or (header, name) in NON_CONTROL_TYPES:
            continue
        if reaches_root(name, frozenset()):
            eligible[name] = header
    for name in ADMITTED_SERVICE_TYPES:
        if name in header_of:
            eligible[name] = header_of[name]
    return eligible


# -------------------------------------------------------------------------- check


def _type_declared_in(header_text: str, type_name: str) -> bool:
    pattern: re.Pattern[str] = re.compile(r"\b(?:class|struct)\s+(?:GUI_FORMS_API\s+)?" + re.escape(type_name) + r"\b\s*(?:final\b)?\s*[:{]")
    return pattern.search(_strip_comments(header_text)) is not None


def validate(registry: Registry, include_root: Path = INCLUDE_ROOT) -> list[str]:
    """Return a list of problems; empty means the registry passes."""
    problems: list[str] = []
    seen_ids: dict[str, int] = {}
    seen_types: dict[str, int] = {}
    seen_aliases: dict[str, int] = {}
    all_types: set[str] = {record.type for record in registry.records}
    for index, record in enumerate(registry.records):
        label: str = f"record {index} ({record.type or record.id or '?'})"
        if not SNAKE_CASE.match(record.id):
            problems.append(f"{label}: id '{record.id}' is not snake_case")
        elif CPP_IDENTIFIER.match(record.type) and record.id != registered_id(record.type):
            problems.append(f"{label}: id '{record.id}' is not the words of '{record.type}' "
                            f"('{registered_id(record.type)}'); renaming a type must not move its id silently")
        if record.id in seen_ids:
            problems.append(f"{label}: duplicate id '{record.id}' (also record {seen_ids[record.id]})")
        seen_ids.setdefault(record.id, index)
        if not CPP_IDENTIFIER.match(record.type):
            problems.append(f"{label}: type '{record.type}' is not a C++ identifier")
        if record.type in seen_types:
            problems.append(f"{label}: duplicate type '{record.type}' (also record {seen_types[record.type]})")
        seen_types.setdefault(record.type, index)
        if record.category not in CATEGORIES:
            problems.append(f"{label}: category '{record.category}' is not one of {', '.join(CATEGORIES)}")
        if record.status not in STATUSES:
            problems.append(f"{label}: status '{record.status}' is not one of {', '.join(STATUSES)}")
        if not record.purpose.strip():
            problems.append(f"{label}: purpose is empty")
        elif not record.purpose.rstrip().endswith("."):
            problems.append(f"{label}: purpose must be one sentence ending in a period")
        elif ". " in record.purpose.strip():
            problems.append(f"{label}: purpose must be a single sentence")
        if not record.winforms.strip():
            problems.append(f"{label}: winforms is empty (use 'GUI.Forms-only')")
        alias: str | None = record.windows_forms_name
        if alias is not None:
            if not CPP_IDENTIFIER.match(alias):
                problems.append(f"{label}: windows_forms_name '{alias}' is not a C++ identifier")
            if alias == record.type:
                problems.append(f"{label}: windows_forms_name '{alias}' is the type itself; leave it out")
            elif alias in all_types:
                problems.append(f"{label}: windows_forms_name '{alias}' is also a registry type, so an importer "
                                "would have two targets")
            if alias != record.winforms:
                problems.append(f"{label}: windows_forms_name '{alias}' must be the record's winforms "
                                f"counterpart ('{record.winforms}')")
            if alias in seen_aliases:
                problems.append(f"{label}: duplicate windows_forms_name '{alias}' (also record {seen_aliases[alias]})")
            seen_aliases.setdefault(alias, index)
        if record.construction not in CONSTRUCTIONS:
            problems.append(f"{label}: construction '{record.construction}' is not one of {', '.join(CONSTRUCTIONS)}")
        expected_doc = f"api/generated/gui_forms.{record.type}.rst"
        if record.doc != expected_doc:
            problems.append(f"{label}: doc must be '{expected_doc}', got '{record.doc}'")
        if record.gallery_page is not None and not KEBAB_CASE.match(record.gallery_page):
            problems.append(f"{label}: gallery_page '{record.gallery_page}' must be null or a kebab-case page id")
        if not record.header.startswith("gui_forms/") or not record.header.endswith(".hpp"):
            problems.append(f"{label}: header '{record.header}' must be a gui_forms/...hpp path relative to include/")
        header_path: Path = include_root / record.header
        if not header_path.is_file():
            problems.append(f"{label}: header does not exist: {record.header}")
        elif not _type_declared_in(header_path.read_text(encoding="utf-8"), record.type):
            problems.append(f"{label}: 'class {record.type}' or 'struct {record.type}' not declared in {record.header}")

    scanned: dict[str, str] = scan_public_control_types(include_root)
    registered: set[str] = {record.type for record in registry.records}
    for name in sorted(set(scanned) - registered):
        problems.append(f"coverage: public type {name} ({scanned[name]}) is missing from the registry")
    for record in registry.records:
        if record.type not in scanned:
            problems.append(
                f"coverage: registry type {record.type} is not a public control/component type by the scan rule"
            )
        elif scanned[record.type] != record.header:
            problems.append(
                f"coverage: {record.type} is declared in {scanned[record.type]}, registry says {record.header}"
            )
    return problems


# ------------------------------------------------------------------------- render


def _cell(text: str) -> str:
    return text.replace("|", "\\|").replace("\n", " ").strip()


def _code(text: str) -> str:
    return f"`{text}`"


def _page_link(record: ControlRecord) -> str:
    """The control's name linked to its reference page, relative to docs/controls/generated/."""
    return f"[`{record.type}`](../../{record.doc})"


def _table(headers: Sequence[str], rows: Iterable[Sequence[str]]) -> list[str]:
    lines: list[str] = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" for _ in headers) + "|"]
    for row in rows:
        lines.append("| " + " | ".join(_cell(cell) for cell in row) + " |")
    return lines


def render_by_function(registry: Registry) -> str:
    rows: list[Sequence[str]] = []
    for category, members in registry.by_category().items():
        for position, record in enumerate(members):
            rows.append((category if position == 0 else "", _page_link(record), record.winforms, record.purpose))
    lines: list[str] = [
        "# Controls by function",
        "",
        "Generated from `manifests/controls.json` by `python3 tools/control_registry.py render`. Do not edit.",
        "",
        *_table(("Function", "Control", "WinForms counterpart", "Description"), rows),
        "",
    ]
    return "\n".join(lines)


def render_alphabetical(registry: Registry) -> str:
    ordered: list[ControlRecord] = sorted(registry.records, key=lambda record: record.type.lower())
    rows: list[Sequence[str]] = [
        (_page_link(record), record.category, _code(record.header), record.status, record.purpose) for record in ordered
    ]
    lines: list[str] = [
        "# Controls, alphabetical",
        "",
        "Generated from `manifests/controls.json` by `python3 tools/control_registry.py render`. Do not edit.",
        "",
        *_table(("Control", "Function", "Header", "Status", "Description"), rows),
        "",
    ]
    return "\n".join(lines)


def _cpp_string(text: str) -> str:
    """A C++ narrow string literal; JSON escaping is a subset of C++ escaping."""
    return json.dumps(text, ensure_ascii=False)


def render_gallery_catalog(registry: Registry) -> str:
    """The C++ include the Gallery consumes (see demo/gallery_catalog.hpp).

    Records keep registry order so the Gallery's page headers follow the
    by-function order; a null gallery_page is emitted as the empty string.
    """
    lines: list[str] = [
        "// Generated from manifests/controls.json by `python3 tools/control_registry.py emit-cpp`.",
        "// Do not edit; `python3 tools/control_registry.py emit-cpp --check` fails when stale.",
        "// Included by demo/gallery_catalog.hpp inside namespace gui_forms::gallery after",
        "// CatalogEntry is declared. An empty gallery_page means no Gallery page demonstrates",
        "// the type yet; construction is \"stable_id\" or \"definition\" (made only from one).",
        "",
        f"inline constexpr std::array<std::string_view, {len(CATEGORIES)}> catalog_categories {{{{",
    ]
    for category in CATEGORIES:
        lines.append(f"    {_cpp_string(category)},")
    lines.append("}};")
    lines.append("")
    lines.append(f"inline constexpr std::array<CatalogEntry, {len(registry.records)}> control_catalog {{{{")
    for record in registry.records:
        fields: tuple[str, ...] = (
            record.id,
            record.type,
            record.header,
            record.category,
            record.purpose,
            record.winforms,
            record.status,
            record.gallery_page or "",
            record.construction,
        )
        lines.append("    {" + ", ".join(_cpp_string(field) for field in fields) + "},")
    lines.append("}};")
    lines.append("")
    return "\n".join(lines)


def _construction_enumerator(record: ControlRecord) -> str:
    """The C++ enumerator of a record's construction (CatalogConstruction,
    declared beside both catalogs' entry types)."""
    return f"CatalogConstruction::{record.construction}"


def render_abi_catalog(registry: Registry) -> str:
    """The C ABI's type catalog (see src/abi/stable/schema/abi_schema_recipes.hpp).

    Records keep registry order, which is the schema's type order. Each entry
    instantiates the type's describe and create recipes; a type that needs a
    hand-written recipe fails to compile until abi_schema_recipes.hpp declares one.
    """
    headers: list[str] = sorted({record.header for record in registry.records})
    lines: list[str] = [
        "// Generated from manifests/controls.json by `python3 tools/control_registry.py emit-abi`.",
        "// Do not edit; `python3 tools/control_registry.py emit-abi --check` fails when stale.",
        "// Included only by abi_schema.cpp: every registry type in registry order, with the",
        "// recipes the C ABI describes and creates it by (abi_schema_recipes.hpp).",
        "",
        "#pragma once",
        "",
        '#include "abi_schema_recipes.hpp"',
        "",
    ]
    for header in headers:
        lines.append(f'#include "{header}"')
    lines.append("")
    lines.append("#include <array>")
    lines.append("")
    lines.append("namespace gui_forms::abi1 {")
    lines.append("")
    lines.append(f"inline constexpr std::array<SchemaCatalogEntry, {len(registry.records)}> schema_catalog{{{{")
    for record in registry.records:
        lines.append(
            f"    {{{_cpp_string(record.id)}, {_cpp_string(record.type)}, "
            f"&describe_type<{record.type}>, &create_type<{record.type}>, &is_exact_type<{record.type}>, "
            f"{_construction_enumerator(record)}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("} // namespace gui_forms::abi1")
    lines.append("")
    return "\n".join(lines)


def render_forms_catalog(registry: Registry) -> str:
    """The registry's form type catalog (see src/controls/form_catalog/form_catalog.hpp).

    Records keep registry order. Each entry names the type's C++ class and
    public header for generated code, instantiates the recipe that adds the
    type to the form schema when it can be made alone, and carries the
    record's category and purpose (read by the MCP interface skill, which
    writes one file per category).
    """
    headers: list[str] = sorted({record.header for record in registry.records})
    lines: list[str] = [
        "// Generated from manifests/controls.json by `python3 tools/control_registry.py emit-forms`.",
        "// Do not edit; `python3 tools/control_registry.py emit-forms --check` fails when stale.",
        "// Included only by form_catalog.cpp: every registry type in registry order, with its",
        "// C++ class, its public header, the recipe that adds it to the form schema, and its",
        "// by-function category and purpose (the interface skill's control families).",
        "",
        "#pragma once",
        "",
        '#include "form_catalog.hpp"',
        "",
    ]
    for header in headers:
        lines.append(f'#include "{header}"')
    lines.append("")
    lines.append("#include <array>")
    lines.append("")
    lines.append("namespace gui_forms::form_catalog {")
    lines.append("")
    lines.append(f"inline constexpr std::array<FormCatalogEntry, {len(registry.records)}> form_catalog{{{{")
    for record in registry.records:
        lines.append(
            f"    {{{_cpp_string(record.id)}, {_cpp_string(record.type)}, {_cpp_string(record.header)}, "
            f"&add_catalog_type<{record.type}>, {_construction_enumerator(record)}, "
            f"{_cpp_string(record.category)}, {_cpp_string(record.purpose)}}},"
        )
    lines.append("}};")
    lines.append("")
    lines.append("} // namespace gui_forms::form_catalog")
    lines.append("")
    return "\n".join(lines)


def _member_counts(rows: Iterable[Mapping]) -> dict[str, int]:
    totals: dict[str, int] = {"supported": 0, "deferred": 0, "excluded": 0, "unclassified": 0, "gui_forms_only": 0}
    for row in rows:
        totals[str(row.get("status"))] = totals.get(str(row.get("status")), 0) + 1
        if row.get("gui_forms_only"):
            totals["gui_forms_only"] += 1
    return totals


def _count_cells(totals: Mapping[str, int]) -> list[str]:
    return [str(totals[name]) for name in ("supported", "deferred", "excluded", "unclassified", "gui_forms_only")]


def render_members(manifest: Mapping) -> str:
    """The member manifest's summary page: totals, one row per type, the open questions.

    The member tables themselves are on each control's API reference page
    (tools/generate_library_docs.py); this page counts them.
    """
    entries: list[Mapping] = list(manifest.get("controls", []))
    all_rows: list[Mapping] = [row for entry in entries for row in entry.get("members", [])]
    count_headers: tuple[str, ...] = ("Supported", "Deferred", "Excluded", "Unclassified", "GUI.Forms-only")
    lines: list[str] = [
        "# Member manifest",
        "",
        "Generated from `manifests/members.json` by `python3 tools/control_registry.py render`. Do not edit.",
        "",
        "Every GUI.Forms control and every property, event and method on each, against its Windows Forms "
        "(.NET 8 or later) counterpart: supported, deferred or excluded, or unclassified when no decision is recorded. "
        "Each control's API reference page lists its members; this page counts them. `python3 "
        "tools/control_registry.py members --check` fails when the manifest and the registry disagree.",
        "",
        "## Totals",
        "",
        *_table(count_headers, [_count_cells(_member_counts(all_rows))]),
        "",
        "## GUI.Forms types",
        "",
    ]
    rows: list[Sequence[str]] = []
    for entry in entries:
        if entry.get("type") is None:
            continue
        counterpart: str = _code(str(entry["winforms"])) if entry.get("winforms") else GUI_FORMS_ONLY_LABEL
        rows.append((_code(str(entry["type"])), counterpart, *_count_cells(_member_counts(entry.get("members", [])))))
    lines += [*_table(("Type", "Windows Forms", *count_headers), rows), ""]
    lines += ["## Windows Forms types without a GUI.Forms type", ""]
    rows = []
    for entry in entries:
        if entry.get("type") is not None:
            continue
        explanation: str = str(entry.get("reason") or entry.get("maps_to") or entry.get("question")
                               or entry.get("counterpart_note") or "")
        rows.append((_code(str(entry["winforms"])), str(entry.get("status")), _cell(explanation),
                     *_count_cells(_member_counts(entry.get("members", [])))))
    lines += [*_table(("Windows Forms", "Type status", "Note", *count_headers), rows), ""]
    questions: dict[str, int] = {}
    for row in all_rows:
        if row.get("status") == "unclassified":
            tag: str = str(row.get("question", "")).split(":", 1)[0]
            questions[tag] = questions.get(tag, 0) + 1
    lines += ["## Unclassified members, by question", "",
              *_table(("Question", "Members"), [(_code(tag), str(number)) for tag, number in sorted(questions.items())]),
              ""]
    lines += ["Every Windows Forms type and member GUI.Forms does not provide is listed, with its reason, in "
              f"[Windows Forms types and members not in GUI.Forms]({NOT_COVERED_NAME}).", ""]
    return "\n".join(lines)


# Unclassified rows whose question says GUI.Forms has the member (declared but
# untested, mapped to another name but untested, or declared by a deriving
# type): covered, so the not-covered page leaves them out.
COVERED_QUESTIONS: frozenset[str] = frozenset({"untested", "untested-mapped", "carried"})
NOT_DECIDED: str = "No decision recorded."
STATUS_WORDS: Mapping[str, str] = {"excluded": "Excluded", "deferred": "Deferred", "unclassified": "Not decided"}


def not_covered(row: Mapping) -> bool:
    """Whether a member row is a Windows Forms member GUI.Forms does not provide."""
    if row.get("winforms") is None:
        return False
    status: str = str(row.get("status"))
    if status in ("excluded", "deferred"):
        return True
    if status != "unclassified" or row.get("gui_forms") or row.get("maps_to"):
        return False
    return str(row.get("question", "")).split(":", 1)[0] not in COVERED_QUESTIONS


def _reason(record: Mapping) -> str:
    if record.get("status") == "unclassified":
        return NOT_DECIDED
    return str(record.get("reason") or "")


def render_not_covered(manifest: Mapping) -> str:
    """Every Windows Forms type and member GUI.Forms does not provide, by type, with its reason."""
    entries: list[Mapping] = list(manifest.get("controls", []))
    left_out: list[Mapping] = [entry for entry in entries
                               if entry.get("type") is None and entry.get("status") in ("excluded", "unclassified")]
    left_out_names: set[str] = {str(entry["winforms"]) for entry in left_out}
    sections: list[tuple[str, list[Mapping]]] = []
    totals: dict[str, int] = {"excluded": 0, "deferred": 0, "unclassified": 0}
    for entry in entries:
        winforms: str | None = entry.get("winforms")
        if not winforms or winforms in left_out_names:
            continue
        rows: list[Mapping] = [row for row in entry.get("members", []) if not_covered(row)]
        if not rows:
            continue
        for row in rows:
            totals[str(row["status"])] += 1
        ours: str | None = entry.get("type")
        heading: str = _code(winforms)
        if ours and ours != winforms:
            heading += f" (GUI.Forms {_code(ours)})"
        elif not ours:
            heading += " (no GUI.Forms type)"
        sections.append((heading, rows))
    type_totals: dict[str, int] = {"excluded": 0, "unclassified": 0}
    type_members: dict[str, int] = {"excluded": 0, "unclassified": 0}
    for entry in left_out:
        type_totals[str(entry["status"])] += 1
        type_members[str(entry["status"])] += len(entry.get("members", []))
    lines: list[str] = [
        "# Windows Forms types and members not in GUI.Forms",
        "",
        "Generated from `manifests/members.json` by `python3 tools/control_registry.py render`. Do not edit.",
        "",
        "Every Windows Forms (.NET 8 and later) type and member that GUI.Forms does not provide, by Windows "
        "Forms type, with the reason. **Excluded** means GUI.Forms leaves it out by design; the reason names "
        "what GUI.Forms uses instead where something stands for it. **Deferred** means a port may need it and "
        "GUI.Forms does not provide it. **Not decided** means no decision is recorded. Members GUI.Forms "
        "provides, under the Windows Forms name or another, are not listed here; the "
        f"[member manifest]({MEMBERS_NAME}) counts them, and each control's API reference page lists them.",
        "",
        "## Totals",
        "",
        *_table(("", "Types", "Their members", "Members of other types"), [
            ("Excluded", str(type_totals["excluded"]), str(type_members["excluded"]), str(totals["excluded"])),
            ("Deferred", "0", "0", str(totals["deferred"])),
            ("Not decided", str(type_totals["unclassified"]), str(type_members["unclassified"]),
             str(totals["unclassified"])),
        ]),
        "",
        "## Types",
        "",
        "Each type's members share its status and reason.",
        "",
        *_table(("Windows Forms type", "Status", "Members", "Reason"), [
            (_code(str(entry["winforms"])), STATUS_WORDS[str(entry["status"])],
             str(len(entry.get("members", []))), _reason(entry)) for entry in left_out]),
        "",
        "## Members, by type",
        "",
    ]
    for heading, rows in sections:
        lines += [f"### {heading}", "",
                  *_table(("Member", "Kind", "Status", "Reason"), [
                      (_code(str(row["winforms"])), str(row["kind"]), STATUS_WORDS[str(row["status"])], _reason(row))
                      for row in rows]),
                  ""]
    return "\n".join(lines)


def load_member_manifest(path: Path = MEMBER_MANIFEST_PATH) -> dict:
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise RegistryError(f"{path}: {error}") from error


def render_all(registry: Registry, member_manifest: Mapping | None = None) -> dict[str, str]:
    manifest: Mapping = member_manifest if member_manifest is not None else load_member_manifest()
    return {BY_FUNCTION_NAME: render_by_function(registry), ALPHABETICAL_NAME: render_alphabetical(registry),
            MEMBERS_NAME: render_members(manifest), NOT_COVERED_NAME: render_not_covered(manifest)}


def write_rendered(registry: Registry, directory: Path = GENERATED_DIR) -> list[Path]:
    directory.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for name, content in render_all(registry).items():
        target: Path = directory / name
        target.write_text(content, encoding="utf-8")
        written.append(target)
    return written


# ---------------------------------------------------------------------------- cli


def _command_check(args: argparse.Namespace) -> int:
    registry: Registry = load_registry(args.registry)
    problems: list[str] = validate(registry, args.include)
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        print(f"control registry: {len(problems)} problem(s)", file=sys.stderr)
        return 1
    print(f"control registry: {len(registry.records)} records OK")
    return 0


def _command_render(args: argparse.Namespace) -> int:
    registry: Registry = load_registry(args.registry)
    if args.check:
        stale: int = 0
        for name, content in render_all(registry).items():
            stale += _emit("render", content, args.out / name, True)
        return 1 if stale else 0
    for path in write_rendered(registry, args.out):
        print(path.relative_to(ROOT) if path.is_relative_to(ROOT) else path)
    return 0


def _emit(command: str, content: str, target: Path, check: bool) -> int:
    """Writes content to target, or with check proves the committed file equals it."""
    if check:
        committed: str = target.read_text(encoding="utf-8") if target.is_file() else ""
        if committed != content:
            print(f"{command}: {target} is stale; run `python3 tools/control_registry.py {command}`", file=sys.stderr)
            return 1
        print(f"{command}: {target} is current")
        return 0
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(content, encoding="utf-8", newline="\n")
    print(target.relative_to(ROOT) if target.is_relative_to(ROOT) else target)
    return 0


def _command_emit_cpp(args: argparse.Namespace) -> int:
    registry: Registry = load_registry(args.registry)
    return _emit("emit-cpp", render_gallery_catalog(registry), args.out, args.check)


def _command_emit_abi(args: argparse.Namespace) -> int:
    registry: Registry = load_registry(args.registry)
    return _emit("emit-abi", render_abi_catalog(registry), args.out, args.check)


def _command_emit_forms(args: argparse.Namespace) -> int:
    registry: Registry = load_registry(args.registry)
    return _emit("emit-forms", render_forms_catalog(registry), args.out, args.check)


def _command_members(args: argparse.Namespace) -> int:
    # Imported here: the manifest reads every public header, which the other
    # commands do not need.
    import member_manifest

    try:
        return member_manifest.command_generate(args.catalogue, args.check, member_manifest.MANIFEST_PATH,
                                                args.runtime)
    except member_manifest.ManifestError as error:
        print(f"members: {error}", file=sys.stderr)
        return 1


def build_parser() -> argparse.ArgumentParser:
    parser: argparse.ArgumentParser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--registry", type=Path, default=REGISTRY_PATH, help="path to controls.json")
    parser.add_argument("--include", type=Path, default=INCLUDE_ROOT, help="include/ root for header checks")
    subparsers = parser.add_subparsers(dest="command", required=True)
    check: argparse.ArgumentParser = subparsers.add_parser("check", help="validate records and header coverage")
    check.set_defaults(run=_command_check)
    render: argparse.ArgumentParser = subparsers.add_parser("render", help="write the generated docs indexes")
    render.add_argument("--out", type=Path, default=GENERATED_DIR, help="output directory")
    render.add_argument("--check", action="store_true", help="fail when a committed index is stale")
    render.set_defaults(run=_command_render)
    emit: argparse.ArgumentParser = subparsers.add_parser("emit-cpp", help="write or check demo/gallery_catalog.inc")
    emit.add_argument("--out", type=Path, default=GALLERY_CATALOG_PATH, help="output .inc path")
    emit.add_argument("--check", action="store_true", help="fail when the committed .inc is stale")
    emit.set_defaults(run=_command_emit_cpp)
    emit_abi: argparse.ArgumentParser = subparsers.add_parser(
        "emit-abi", help="write or check src/abi/stable/schema/abi_schema_catalog.hpp")
    emit_abi.add_argument("--out", type=Path, default=ABI_CATALOG_PATH, help="output header path")
    emit_abi.add_argument("--check", action="store_true", help="fail when the committed header is stale")
    emit_abi.set_defaults(run=_command_emit_abi)
    emit_forms: argparse.ArgumentParser = subparsers.add_parser(
        "emit-forms", help="write or check src/controls/form_catalog/form_registry_catalog.hpp")
    emit_forms.add_argument("--out", type=Path, default=FORMS_CATALOG_PATH, help="output header path")
    emit_forms.add_argument("--check", action="store_true", help="fail when the committed header is stale")
    emit_forms.set_defaults(run=_command_emit_forms)
    members: argparse.ArgumentParser = subparsers.add_parser(
        "members", help="write or check manifests/members.json, the member manifest")
    members.add_argument("--catalogue", type=Path, default=None,
                         help="stage W's WINFORMS_API_CATALOGUE.tsv; without it the committed Windows Forms rows are kept")
    members.add_argument("--runtime", type=Path, default=None,
                         help="dotnet/runtime reference sources, <version>/<library>.cs, for Component and BackgroundWorker")
    members.add_argument("--check", action="store_true",
                         help="fail when the manifest and the registry, schema or headers disagree")
    members.set_defaults(run=_command_members)
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    args: argparse.Namespace = build_parser().parse_args(argv)
    try:
        return int(args.run(args))
    except RegistryError as error:
        print(f"control registry: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

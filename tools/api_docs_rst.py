"""Render API reference pages as reStructuredText in the NumPy layout.

Every public declaration becomes a Sphinx C++ domain object, so the search
box finds each type and member and cross-references resolve. A type with its
own page is laid out like a numpydoc class page: include line, summary,
Parameters, Properties, Events, inherited members, a Methods summary table,
See also, Notes, Examples, then the exact declarations of every member.
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Callable

from api_docs_parse import Declaration, EnumRecord, HeaderScope, Method, TypeRecord
from api_docstrings import Docstring

INDENT = "   "


# --- member shapes -------------------------------------------------------------

@dataclass
class Property:
    name: str
    type: str
    getter: Method
    setters: list[Method] = field(default_factory=list)
    # A property capability's cell (property-capabilities study): written
    # with `=`, read with `.read()`; `getter` then holds the cell's
    # declaration, not a function.
    cell: bool = False


# Property capabilities, by struct name: the cell's member name, value type
# and leading comment; and the capability bundles (a struct deriving only
# from capabilities), by struct name: their capabilities' names. Filled by
# register_capabilities before any shape is taken.
CAPABILITY_CELLS: dict[str, tuple[str, str, str]] = {}
CAPABILITY_BUNDLES: dict[str, list[str]] = {}
CELL_FIELD = re.compile(r"^(?:GUI_FORMS_LOCALIZABLE\(\w+\)\s*)?(Property(?:Cell|View)|ChildPropertyView|CollectionCell)<(.*),\s*\w+Capability<\w+>>\s+(\w+)")


def template_name(base: str) -> str:
    return re.sub(r"<.*$", "", base).strip()


def register_capabilities(types: list[TypeRecord]) -> None:
    """Finds the property capabilities and their bundles among `types`."""
    for record in types:
        if not record.name.endswith("Capability"):
            continue
        for item in record.fields:
            match = CELL_FIELD.match(item.text.strip())
            if match:
                # A collection cell's value is its element sequence.
                value = match.group(2).strip()
                if match.group(1) == "CollectionCell":
                    value = f"std::vector<{value}>"
                CAPABILITY_CELLS[record.name] = (match.group(3), value, record.comment)
    for record in types:
        names = [template_name(base) for base in record.bases]
        if names and all(name in CAPABILITY_CELLS for name in names):
            CAPABILITY_BUNDLES[record.name] = names


def capability_properties(record: TypeRecord) -> list[Property]:
    """The cells `record` takes from the capabilities among its bases."""
    found: list[Property] = []
    for base in record.bases:
        name = template_name(base)
        capabilities = CAPABILITY_BUNDLES.get(name, [name])
        for capability in capabilities:
            cell = CAPABILITY_CELLS.get(capability)
            if cell is None:
                continue
            member, value, comment = cell
            declaration = Method(member, f"{value} {member}", "public", comment)
            found.append(Property(member, display_type(value), declaration, [], True))
    return found


@dataclass
class EventMember:
    name: str
    arguments: str
    method: Method


@dataclass
class Shape:
    constructors: list[Method] = field(default_factory=list)
    properties: list[Property] = field(default_factory=list)
    events: list[EventMember] = field(default_factory=list)
    methods: list[Method] = field(default_factory=list)
    extension: list[Method] = field(default_factory=list)


# A const, argument-free member named by one of these verbs, or starting with
# one of these prefixes, does something (show(), request_close()) rather than
# report a property. Prefixes like show_ or cancel_ are left alone: show_ticks
# and cancel_button are properties.
ACTION_NAMES: frozenset[str] = frozenset({
    "activate", "cancel", "clear", "close", "flush", "focus", "hide", "invoke",
    "open", "refresh", "reset", "run", "show", "start", "stop", "update",
})
ACTION_PREFIXES: tuple[str, ...] = (
    "request_", "toggle_", "perform_", "begin_", "end_", "dispatch_", "emit_", "notify_",
    "acquire_", "bring_",
)


def is_action(name: str) -> bool:
    return name in ACTION_NAMES or name.startswith(ACTION_PREFIXES)


SPECIFIERS = re.compile(r"\b(?:inline|constexpr|consteval|virtual|static|explicit|friend)\s+")


def clean_signature(signature: str) -> str:
    signature = re.sub(r"\[\[[^\]]*\]\]\s*", "", signature)
    # The effect pass's cost mark (gui_forms/engine/effect/effect.hpp) is an
    # attribute for the plugin, not part of the signature.
    signature = re.sub(r"\bGUI_FORMS_EFFECT_VOCABULARY\s*\([^()]*\)\s*", "", signature)
    # Clang's thread-safety annotations (STXLIB_ASSERT_CAPABILITY,
    # STXLIB_REQUIRES and the rest of stxlib/thread_safety.hpp) are for the
    # analysis, not part of the signature.
    signature = re.sub(r"\s*\bSTXLIB_[A-Z_]+\s*\([^()]*\)", "", signature)
    signature = re.sub(r"\s+", " ", signature).strip()
    signature = re.sub(r"\(\s+", "(", re.sub(r"\s+\)", ")", signature))
    return signature.rstrip(";").strip()


def return_type(method: Method) -> str:
    head = clean_signature(method.signature).split("(", 1)[0]
    head = re.sub(r"^template\s*<.*?>\s*", "", head)
    head = SPECIFIERS.sub("", head).strip()
    return head[:-len(method.name)].strip() if head.endswith(method.name) else ""


def parameters(method: Method) -> str:
    signature = clean_signature(method.signature)
    start = signature.find("(")
    depth = 0
    for index in range(start, len(signature)):
        if signature[index] == "(":
            depth += 1
        elif signature[index] == ")":
            depth -= 1
            if depth == 0:
                return signature[start + 1:index].strip()
    return ""


def split_parameters(text: str) -> list[str]:
    parts: list[str] = []
    depth = 0
    current = ""
    for character in text:
        if character in "(<{[":
            depth += 1
        elif character in ")>}]":
            depth -= 1
        if character == "," and depth == 0:
            parts.append(current.strip())
            current = ""
        else:
            current += character
    if current.strip():
        parts.append(current.strip())
    return parts


def parameter_parts(parameter: str) -> tuple[str, str, str]:
    """Return (type, name, default) for one declared parameter."""
    declaration, _, default = parameter.partition("=")
    declaration = declaration.strip()
    match = re.search(r"([A-Za-z_]\w*)\s*$", declaration)
    if not match or declaration == match.group(1):
        return declaration, "", default.strip()
    return declaration[:match.start()].strip(), match.group(1), default.strip()


def display_type(type_text: str) -> str:
    type_text = re.sub(r"^const\s+", "", type_text.strip())
    return type_text[:-1].strip() if type_text.endswith("&") and not type_text.endswith("&&") else type_text


def is_deleted(method: Method) -> bool:
    return re.search(r"=\s*delete\s*$", clean_signature(method.signature)) is not None


def is_override(method: Method) -> bool:
    tail = clean_signature(method.signature).rsplit(")", 1)[-1]
    return re.search(r"\b(override|final)\b", tail) is not None


def is_const(method: Method) -> bool:
    tail = clean_signature(method.signature).rsplit(")", 1)[-1]
    return re.search(r"\bconst\b", tail) is not None


def shape_of(record: TypeRecord) -> Shape:
    shape = Shape()
    shape.properties.extend(capability_properties(record))
    getters: dict[str, Property] = {}
    setters: list[Method] = []
    for method in record.methods:
        if method.access not in {"public", "protected"} or is_deleted(method):
            continue
        name = method.name
        if name.startswith("~") or name.startswith("operator"):
            continue
        if name == record.name:
            if method.access == "public":
                shape.constructors.append(method)
            continue
        if (method.access == "protected" or is_override(method) or
                (re.search(r"\bvirtual\b", method.signature) and not name.startswith("set_"))):
            shape.extension.append(method)
            continue
        returned = return_type(method)
        event = re.fullmatch(r"(?:const\s+)?Event<(.*)>\s*&", returned)
        if event and not parameters(method):
            shape.events.append(EventMember(name, event.group(1), method))
            continue
        if (not parameters(method) and returned and returned != "void" and is_const(method)
                and not name.startswith("set_") and not is_action(name)):
            if name not in getters:
                getters[name] = Property(name, display_type(returned), method)
                shape.properties.append(getters[name])
                continue
        if name.startswith("set_"):
            setters.append(method)
            continue
        shape.methods.append(method)
    for setter in setters:
        target = getters.get(setter.name[len("set_"):])
        if target is not None:
            target.setters.append(setter)
        else:
            shape.methods.append(setter)
    return shape


# --- text ------------------------------------------------------------------------

def title(text: str, character: str = "=", overline: bool = False) -> list[str]:
    rule = character * max(len(text), 3)
    return ([rule] if overline else []) + [text, rule]


def literal(text: str) -> str:
    text = text.strip()
    if not text:
        return ""
    if "``" in text:
        return ":code:`" + text.replace("`", "\\`") + "`"
    if text.startswith("`") or text.endswith("`"):
        return ":code:`" + text.replace("`", "\\`") + "`"
    return f"``{text}``"


def indent(text: str, levels: int = 1) -> str:
    prefix = INDENT * levels
    return "\n".join(prefix + line if line.strip() else "" for line in text.splitlines())


# Outside code spans a comment is plain text, but reStructuredText reads some
# of its characters as inline markup: a name ending in _ (occluded_, a data
# member) as a hyperlink reference, a * that opens no closed pair (a pointer,
# *this, a product) as the start of emphasis, and | as a substitution
# reference. plain_text escapes each of them; a closed *emphasis* or
# **strong** pair is left as written.
TRAILING_UNDERSCORE = re.compile(r"(?<=[^\W_])(_{1,2})(?!\w)")
EMPHASIS_PAIR = re.compile(r"(?<![\w*\\])(\*{1,2})(?=\S)(?:[^*]*?\S)\1(?![\w*])")


def plain_text(text: str) -> str:
    """A run of comment prose outside code spans, with the characters that
    reStructuredText would read as inline markup escaped."""
    text = text.replace("|", "\\|")
    text = TRAILING_UNDERSCORE.sub(lambda match: "\\_" * len(match.group(1)), text)
    pieces: list[str] = []
    last: int = 0
    for match in EMPHASIS_PAIR.finditer(text):
        pieces.append(text[last:match.start()].replace("*", "\\*"))
        pieces.append(match.group(0))
        last = match.end()
    pieces.append(text[last:].replace("*", "\\*"))
    return "".join(pieces)


def escape_outside_code(text: str, opened: str) -> tuple[str, str]:
    """plain_text over the parts of one line's run that lie outside code: a
    ``literal`` or a `span` the line's own spans did not take (one that runs
    on to the next line) is kept as written. opened is the delimiter of a
    span left open by the line before, or ""; returns the run and the
    delimiter still open at its end."""
    out: list[str] = []
    position: int = 0
    while position < len(text):
        if opened:
            close: int = text.find(opened, position)
            if close < 0:
                out.append(text[position:])
                return "".join(out), opened
            out.append(text[position:close + len(opened)])
            position = close + len(opened)
            opened = ""
            continue
        tick: int = text.find("`", position)
        if tick < 0:
            out.append(plain_text(text[position:]))
            break
        out.append(plain_text(text[position:tick]))
        opened = "``" if text.startswith("``", tick) else "`"
        out.append(opened)
        position = tick + len(opened)
    return "".join(out), opened


class Linker:
    """Turns single-backtick code spans into C++ domain cross-references."""

    def __init__(self, types: dict[str, str], enums: dict[str, str],
                 cells: frozenset[str] = frozenset()) -> None:
        self.types = types   # short name -> qualified name
        self.enums = enums
        self.cells = cells   # the page's property cells: data members, so not :cpp:func:

    def for_cells(self, cells: frozenset[str]) -> "Linker":
        return Linker(self.types, self.enums, cells)

    def span(self, text: str, owner: str = "", members: frozenset[str] = frozenset()) -> str:
        if re.fullmatch(r"[A-Za-z_]\w*", text):
            if text in self.types:
                return f":cpp:class:`{text} <{self.types[text]}>`"
            if text in self.enums:
                return f":cpp:enum:`{text} <{self.enums[text]}>`"
            if owner and text in members:
                role = "member" if text in self.cells else "func"
                return f":cpp:{role}:`{text} <{owner}::{text}>`"
        enumerator = re.fullmatch(r"([A-Za-z_]\w*)::([A-Za-z_]\w*)", text)
        if enumerator and enumerator.group(1) in self.enums:
            target = f"{self.enums[enumerator.group(1)]}::{enumerator.group(2)}"
            return f":cpp:enumerator:`{text} <{target}>`"
        return literal(text)

    def prose(self, text: str, owner: str = "", members: frozenset[str] = frozenset()) -> str:
        pattern = re.compile(r"(?<![`:\\\w])`([^`\n]+)`(?![`_\w])")
        # Outside the code spans and literal blocks a comment is plain text
        # (plain_text). A literal block (after a line ending "::", or a
        # code-block directive) is code and is kept as written.
        out: list[str] = []
        literal: bool = False
        opened: str = ""
        line: str
        for line in text.split("\n"):
            stripped: str = line.strip()
            if literal and stripped and not line[:1].isspace():
                literal = False
            if literal:
                out.append(line)
                continue
            pieces: list[str] = []
            last: int = 0
            if opened:
                # A span the line before opened: kept as written up to its close.
                close: int = line.find(opened)
                last = len(line) if close < 0 else close + len(opened)
                pieces.append(line[:last])
                if close >= 0:
                    opened = ""
            match: re.Match[str]
            run: str
            for match in pattern.finditer(line, last):
                if opened:
                    break
                run, opened = escape_outside_code(line[last:match.start()], opened)
                pieces.append(run)
                if opened:
                    # The match lies inside a span a backtick before it opened.
                    last = match.start()
                    break
                pieces.append(self.span(match.group(1), owner, members))
                last = match.end()
            run, opened = escape_outside_code(line[last:], opened)
            pieces.append(run)
            if not stripped:
                opened = ""
            out.append("".join(pieces))
            if stripped.endswith("::") or stripped.startswith(".. code-block::"):
                literal = True
        return "\n".join(out)


# --- Source links and previews -------------------------------------------------------

def include_line(header: str) -> str:
    """The include a page shows for a header, linked to the header at the commit
    the site is built from (the ``src`` role, docs/conf.py extlinks)."""
    return f"``#include <{header[len('include/'):]}>`` (:src:`source <{header}>`)"


def preview_lines(registry_entry: dict | None) -> list[str]:
    """A registry control's preview (docs/_ext/gf_preview.py): its stock
    specimen, captured in the windows-professional theme by
    tools/capture_previews.py as controls/<id>.png. The page shows it once
    the pinned capture holds it."""
    if not registry_entry or not registry_entry.get("id"):
        return []
    name = registry_entry.get("type", registry_entry["id"])
    return [f".. gf-preview:: controls/{registry_entry['id']}",
            f"   :alt: A {name} as the stock specimen shows it, in the windows-professional theme.", ""]


# --- C++ domain declarations ---------------------------------------------------------

def class_directive(record: TypeRecord) -> str:
    declaration = record.declaration
    template = ""
    match = re.match(r"(template\s*<.*?>)\s*(class|struct)\s+", declaration)
    if match:
        template = match.group(1) + " "
        rest = declaration[match.end():]
    else:
        rest = re.sub(r"^(class|struct)\s+", "", declaration)
    rest = rest.replace(record.name, record.display_name, 1)
    kind = "struct" if record.kind == "struct" else "class"
    return f".. cpp:{kind}:: {template}{rest}"


# A C function-pointer member, as the C ABI's tables declare their slots:
# `gf_status (GF_CALL* run)(gf_object root, ...)`. The calling-convention
# macro is not C++ the domain can parse.
FUNCTION_POINTER = re.compile(r"^(.+?)\(\s*(?:GF_CALL\s*)?\*\s*([A-Za-z_]\w*)\s*\)\s*(\(.*\))$", re.S)


def function_directive(method: Method) -> str:
    signature = clean_signature(method.signature)
    pointer = FUNCTION_POINTER.match(signature)
    if pointer:
        # A data member holding a function, declared as Sphinx's C++ domain
        # parses it: `void (*name)(parameters)`.
        return f".. cpp:member:: {pointer.group(1).strip()} (*{pointer.group(2)}){pointer.group(3)}"
    signature = re.sub(r"\bfriend\s+", "", signature)
    signature = re.sub(r"\s*=\s*0\s*$", " = 0", signature)
    return f".. cpp:function:: {signature}"


def field_name(item: Declaration) -> str:
    """The name a data member declares; empty for a type alias or an unreadable line."""
    text = clean_signature(item.text)
    if text.startswith("using "):
        return ""
    head = re.sub(r"\s*(\{.*\}|=.*)$", "", text).rstrip(" ;")
    head = re.sub(r"\[[^\]]*\]$", "", head)
    name = re.search(r"([A-Za-z_]\w*)$", head)
    return name.group(1) if name else ""


def member_directive(item: Declaration) -> tuple[str, str]:
    """Return the directive and any default-value text for a data member."""
    text = clean_signature(item.text)
    if text.startswith("using "):
        return f".. cpp:type:: {text[len('using '):]}", ""
    default = ""
    braced = re.match(r"^(.*?[\w>\]])\s*(\{.*\})$", text)
    if braced:
        text, default = braced.group(1), braced.group(2)
    elif "=" in text:
        text, _, default = (part.strip() for part in text.partition("="))
    text = re.sub(r"^(?:inline\s+|static\s+)*", "", text)
    # An initializer continued over several lines joins with a space after
    # its opening brace and a trailing comma before its closing one.
    default = re.sub(r"\{\s+", "{", default)
    default = re.sub(r",?\s+\}", "}", default)
    if default in {"{}", ""}:
        default = ""
    return f".. cpp:member:: {text}", default


def namespace_directive(namespace: str) -> str:
    return f".. cpp:namespace:: {namespace or '0'}"


# --- sections -------------------------------------------------------------------------

def field_block(name: str, items: list[tuple[str, str, str]]) -> list[str]:
    """A numpydoc field: ``:Name:`` with ``**term** : classifier`` entries."""
    lines = [f":{name}:", ""]
    for term, classifier, description in items:
        head = f"**{term}**" + (f" : {classifier}" if classifier else "")
        lines.append(INDENT + head)
        if description:
            lines.append(indent(description, 2))
        lines.append("")
    return lines


def summary_table(rows: list[tuple[str, str]]) -> list[str]:
    if not rows:
        return []
    lines = [".. list-table::", f"{INDENT}:class: autosummary longtable", f"{INDENT}:widths: 35 65", ""]
    for name, summary in rows:
        lines.append(f"{INDENT}* - {name}")
        lines.append(f"{INDENT}  - {summary or ' '}")
    lines.append("")
    return lines


def first_sentence(text: str) -> str:
    text = " ".join(text.split())
    match = re.match(r"(.+?[.!?])(\s|$)", text)
    return match.group(1) if match else text


# --- descriptions ----------------------------------------------------------------------

@dataclass
class Sources:
    """Reviewed text for one type, in priority order."""
    docstring: Docstring | None
    manual: dict
    contract: dict
    member_summaries: dict[str, str]
    qualified: str
    # For an override (`override` or `final`) with no description of its
    # own: the base member it overrides, as (display name of the base type,
    # the base member's own description, possibly empty), or None when no
    # base declares it. Set by the generator, which knows the base types.
    overridden: Callable[[Method], tuple[str, str] | None] | None = None
    # For a member with no description of its own that is not an override:
    # a description the generator derives from another reviewed source (a C
    # ABI wrapper method's C slot comment), or "" for none.
    delegated: Callable[[Method], str] | None = None

    def member(self, section: str, method: Method) -> str:
        """A member's description: its own (own_member), else, for an
        override, "Overrides `Base::name`: " and the base member's
        description, or "Overrides `Base::name`." when the base has none;
        for any other member, the delegated description, if any.
        """
        own = self.own_member(section, method)
        if own:
            return own
        if not is_override(method) or self.overridden is None:
            return self.delegated(method) if self.delegated is not None else own
        base = self.overridden(method)
        if base is None:
            return own
        base_name, text = base
        reference = f"Overrides `{base_name}::{method.name}`"
        return f"{reference}: {first_paragraph(text)}" if text else f"{reference}."

    def own_member(self, section: str, method: Method) -> str:
        """A member's own description.

        A type with a docstring was reviewed against its implementation, so
        its own entries win and the older manual.json texts, which can be
        stale, are not used for it at all.
        """
        if self.docstring is not None:
            for name in (section, "Methods", "Properties", "Events"):
                entry = self.docstring.entry(name, method.name)
                if entry is not None:
                    return entry.description
            return (self.member_summaries.get(f"{self.qualified}::{method.name}", "") or
                    method.comment)
        return (self.manual.get("methods", {}).get(method.name, "") or
                self.member_summaries.get(f"{self.qualified}::{method.name}", "") or
                method.comment)

    def setter(self, prop_name: str, method: Method) -> str:
        if self.docstring is not None:
            entry = self.docstring.entry("Methods", method.name)
            if entry is not None:
                return entry.description
            if self.docstring.entry("Properties", prop_name) is not None:
                return f"Sets `{prop_name}`; see the property's description above."
            return method.comment
        return self.manual.get("methods", {}).get(method.name, "") or method.comment

    def summary(self, registry_entry: dict | None, record_comment: str) -> str:
        if self.docstring is not None:
            return self.docstring.summary
        return (self.manual.get("summary") or self.contract.get("summary") or
                (registry_entry or {}).get("purpose", "") or record_comment)


def member_entries(record: TypeRecord, shape: Shape, sources: Sources, linker: Linker,
                   members: frozenset[str]) -> list[str]:
    """Exact declarations of every public member, nested in the class directive."""
    # The record's data members, its own fields and its property cells, link as
    # members (:cpp:member:), never as functions.
    fields: frozenset[str] = (frozenset(name for name in map(field_name, record.fields) if name) |
                              frozenset(prop.name for prop in shape.properties if prop.cell))
    linker = linker.for_cells(linker.cells | fields)
    members = members | fields
    groups: list[tuple[str, list[tuple[Method, str]]]] = [
        ("Construction", [(method, sources.member("Methods", method)) for method in shape.constructors]),
        ("Properties", [(method, sources.member("Properties", method) if method is prop.getter
                         else sources.setter(prop.name, method))
                        for prop in shape.properties for method in [prop.getter, *prop.setters]]),
        ("Events", [(event.method, sources.member("Events", event.method)) for event in shape.events]),
        ("Methods", [(method, sources.member("Methods", method)) for method in shape.methods]),
        ("Extension points", [(method, sources.member("Methods", method)) for method in shape.extension]),
    ]
    lines: list[str] = []
    for heading, entries in groups:
        if not entries:
            continue
        lines += ["", f".. rubric:: {heading}", ""]
        for method, description in entries:
            cell = heading == "Properties" and any(prop.cell and prop.getter is method for prop in shape.properties)
            lines.append(f".. cpp:member:: {clean_signature(method.signature)}" if cell else function_directive(method))
            if method.access == "protected":
                lines += ["", INDENT + "*Protected.*"]
            text = linker.prose(first_paragraph(description), sources.qualified, members)
            if text:
                lines += ["", indent(text)]
            lines.append("")
    for item in record.fields:
        directive, default = member_directive(item)
        lines.append(directive)
        notes = []
        if item.comment:
            notes.append(linker.prose(item.comment, sources.qualified, members))
        if default:
            notes.append(f"Default: {literal(default)}.")
        if notes:
            lines += ["", indent(" ".join(notes))]
        lines.append("")
    return lines


def first_paragraph(text: str) -> str:
    return text.strip().split("\n\n", 1)[0] if text else ""


COMMON_BASES: frozenset[str] = frozenset({"Control", "Component"})


def inherited_line(record: TypeRecord, chain: list[tuple[TypeRecord, Shape]], linker: Linker) -> list[str]:
    own = {prop.name for prop in shape_of(record).properties} | {event.name for event in shape_of(record).events}
    items: list[tuple[str, str, str]] = []
    common = [base for base, _ in chain if base.name in COMMON_BASES]
    for base, base_shape in chain:
        if base.name in COMMON_BASES:
            continue
        properties = [prop.name for prop in base_shape.properties if prop.name not in own]
        events = [event.name for event in base_shape.events if event.name not in own]
        methods = sorted({method.name for method in base_shape.methods})
        own |= set(properties) | set(events)
        parts = []
        if properties:
            cells = {prop.name for prop in base_shape.properties if prop.cell}
            parts.append("properties " + ", ".join(
                f":cpp:{'member' if name in cells else 'func'}:`{name} <{base.qualified_name}::{name}>`"
                for name in properties))
        if events:
            parts.append("events " + ", ".join(
                f":cpp:func:`{name} <{base.qualified_name}::{name}>`" for name in events))
        if methods:
            parts.append("methods " + ", ".join(
                f":cpp:func:`{name} <{base.qualified_name}::{name}>`" for name in methods))
        if parts:
            items.append((f":cpp:class:`{base.name} <{base.qualified_name}>`", "", "; ".join(parts) + "."))
    if common:
        names = " and ".join(f":cpp:class:`{base.name} <{base.qualified_name}>`" for base in common)
        items.append(("", "", f"It also has every member of {names}: geometry, layout, "
                              "visibility, focus, input routing, painting and disposal."))
    if not items:
        return []
    lines = [":Inherited:", ""]
    for term, _, description in items:
        lines += [INDENT + (f"From {term}: {description}" if term else description), ""]
    return lines


def type_page(record: TypeRecord, sources: Sources, registry_entry: dict | None,
              chain: list[tuple[TypeRecord, Shape]], linker: Linker, label: str) -> str:
    shape = shape_of(record)
    members = frozenset({prop.name for prop in shape.properties} | {event.name for event in shape.events} |
                        {method.name for method in shape.methods} |
                        {setter.name for prop in shape.properties for setter in prop.setters})
    linker = linker.for_cells(frozenset(prop.name for prop in shape.properties if prop.cell))
    doc = sources.docstring
    owner = record.qualified_name
    # Page metadata: the header is this page's source (docs/_templates/page-source.html).
    out: list[str] = [f":gf_source: {record.header}", "", f".. _{label}:", ""]
    out += title(record.qualified_name)
    out += ["", namespace_directive(record.namespace), "", class_directive(record), ""]
    body: list[str] = [include_line(record.header), ""]
    body += [linker.prose(sources.summary(registry_entry, record.comment), owner, members), ""]
    body += preview_lines(registry_entry)
    if doc is not None and doc.extended:
        body += [linker.prose(doc.extended, owner, members), ""]
    if registry_entry:
        counterpart = registry_entry.get("winforms", "")
        status = registry_entry.get("status", "provisional")
        facts = f"*Status:* {status}."
        if counterpart and counterpart != "GUI.Forms-only":
            facts += f" *Windows Forms counterpart:* ``{counterpart}``."
        body += [facts, ""]
    contract_remarks = sources.contract.get("remarks", []) if doc is None else []
    for remark in contract_remarks:
        body += [linker.prose(remark, owner, members), ""]

    if shape.constructors:
        constructor = shape.constructors[0]
        items = []
        for parameter in split_parameters(parameters(constructor)):
            type_text, name, default = parameter_parts(parameter)
            if not name:
                continue
            entry = doc.entry("Parameters", name) if doc else None
            classifier = literal(display_type(type_text)) + (f", default {literal(default)}" if default else "")
            items.append((name, classifier, linker.prose(entry.description, owner, members) if entry else ""))
        if items:
            body += field_block("Parameters", items)

    if shape.properties:
        items = []
        for prop in shape.properties:
            entry = doc.entry("Properties", prop.name) if doc else None
            classifier = literal(prop.type)
            if entry and entry.classifier:
                classifier += ", " + entry.classifier
            if not prop.setters and not prop.cell:
                classifier += ", read-only"
            description = entry.description if entry else (
                sources.manual.get("methods", {}).get(prop.name, "") or prop.getter.comment)
            items.append((prop.name, classifier, linker.prose(description, owner, members)))
        body += field_block("Properties", items)

    if shape.events:
        items = []
        for event in shape.events:
            entry = doc.entry("Events", event.name) if doc else None
            description = entry.description if entry else sources.member("Events", event.method)
            items.append((event.name, literal(f"Event<{event.arguments}>"),
                          linker.prose(description, owner, members)))
        body += field_block("Events", items)

    body += inherited_line(record, chain, linker)

    if shape.methods:
        rows = []
        for name in dict.fromkeys(method.name for method in shape.methods):
            method = next(method for method in shape.methods if method.name == name)
            rows.append((f":cpp:func:`{name} <{owner}::{name}>`",
                         linker.prose(first_sentence(sources.member("Methods", method)), owner, members)))
        body += [".. rubric:: Methods", ""] + summary_table(rows)

    if doc is not None and doc.see_also:
        body += [".. seealso::", ""]
        for entry in doc.see_also:
            description = entry.classifier or entry.description
            body += [INDENT + linker.span(entry.name), indent(linker.prose(description), 2), ""]
    if doc is not None and "Notes" in doc.text:
        body += [".. rubric:: Notes", "", linker.prose(doc.text["Notes"], owner, members), ""]
    if doc is not None and "Examples" in doc.text:
        body += [".. rubric:: Examples", "", linker.prose(doc.text["Examples"], owner, members), ""]

    body += member_entries(record, shape, sources, linker, members)
    out += [indent("\n".join(body)), ""]
    return "\n".join(out).rstrip() + "\n"


def inline_type(record: TypeRecord, sources: Sources, linker: Linker) -> list[str]:
    shape = shape_of(record)
    members = frozenset({prop.name for prop in shape.properties} | {event.name for event in shape.events} |
                        {method.name for method in shape.methods})
    body = [include_line(record.header), ""]
    summary = sources.summary(None, record.comment)
    if summary:
        body += [linker.prose(summary, sources.qualified, members), ""]
    body += member_entries(record, shape, sources, linker, members)
    return [namespace_directive(record.namespace), "", class_directive(record), "",
            indent("\n".join(body)), ""]


def enum_entry(record: EnumRecord, comment: str, linker: Linker) -> list[str]:
    name = record.display_name
    body = [include_line(record.header), ""]
    if comment:
        body += [linker.prose(comment), ""]
    for value in record.values:
        body += [f".. cpp:enumerator:: {value}", ""]
    return [namespace_directive(record.namespace), "", f".. cpp:enum-class:: {name}", "",
            indent("\n".join(body)), ""]


def out_of_line_member(method: Method) -> bool:
    """Whether a namespace-scope function is a member defined out of line
    (`T EnvelopePyramid::reserve(...)`): its class entry already declares it."""
    before = clean_signature(method.signature).split("(", 1)[0]
    declarator = before.split()[-1] if before.split() else ""
    return "::" in declarator


# What a function directive declares, as Sphinx's C++ domain identifies it:
# `inline`, `constexpr` and the exception specification do not make a second
# declaration. The two branches of a build-mode #if (the checked-borrows build
# and the ordinary one) often differ only there, and the parser reads both.
DECLARATION_ONLY_SPECIFIERS = re.compile(r"\b(?:inline|constexpr)\s+|\s*\bnoexcept\b(?:\s*\([^()]*\))?")


def function_identity(namespace: str, method: Method) -> str:
    plain = DECLARATION_ONLY_SPECIFIERS.sub(" ", function_directive(method))
    return namespace + " " + re.sub(r"\s+", " ", plain).strip()


def documented_as_type(namespace: str, item: Declaration, linker: Linker) -> bool:
    """Whether an alias names a type the reference already declares as a class:
    the other branch of a build-mode #if (BorrowedText is a class in the
    checked-borrows build and an alias of std::string_view otherwise)."""
    alias = re.match(r"^using\s+([A-Za-z_]\w*)\s*=", clean_signature(item.text))
    if alias is None:
        return False
    qualified = (namespace + "::" if namespace else "") + alias.group(1)
    return linker.types.get(alias.group(1)) == qualified


def scope_entries(scopes: list[HeaderScope], linker: Linker) -> list[str]:
    lines: list[str] = []
    # One page's scopes: a function a second header defines (a template
    # declared in one header, defined in its kernels header), or one each
    # branch of a build-mode #if declares, is declared once.
    emitted: set[str] = set()
    for scope in scopes:
        lines += [namespace_directive(scope.namespace), "",
                  include_line(scope.header), ""]
        for function in scope.functions:
            if is_deleted(function) or out_of_line_member(function):
                continue
            identity = function_identity(scope.namespace, function)
            if identity in emitted:
                continue
            emitted.add(identity)
            lines.append(function_directive(function))
            if function.comment:
                lines += ["", indent(linker.prose(function.comment))]
            lines.append("")
        for item in scope.declarations:
            if documented_as_type(scope.namespace, item, linker):
                continue
            directive, default = member_directive(item)
            if directive.startswith(".. cpp:member::"):
                directive = directive.replace(".. cpp:member::", ".. cpp:var::", 1)
            lines.append(directive)
            notes = [linker.prose(item.comment)] if item.comment else []
            if default:
                notes.append(f"Value: {literal(default)}.")
            if notes:
                lines += ["", indent(" ".join(notes))]
            lines.append("")
    return lines


def linker_safe(text: str) -> str:
    """Markdown-style code spans in configuration text, as reST literals."""
    return re.sub(r"(?<!`)`([^`]+)`(?!`)", r"``\1``", text)

"""Property-capability family codemod (property-capabilities study, section 15.2).

One JSON config per family (tools/property_families/<family>.json) drives the
migration of a declaring class's properties onto capabilities:

    python3 -B tools/property_codemod.py check CONFIG...
        Validates configs; lists placeholder comments and hand work.
    python3 -B tools/property_codemod.py generate CONFIG
        Writes the capabilities header; inserts the declaring class's
        generated block (friends, hooks, virtuals, table declarations) and
        the source's generated block (descriptors, entries, generated hooks,
        enumeration traits); deletes the migrated getters, setters, clear
        functions and fields, the generated-hook setters' definitions and the
        migrated registrations. Rerunning replaces the generated blocks.
    python3 -B tools/property_codemod.py rewrite --log LOG --build-dir DIR
            [--build-command CMD] [--rounds N] CONFIG...
        The compiler-driven caller rewrite: builds with CMD (when given),
        then at each position the compiler names rewrites `x()` to
        `x.read()`, `set_x(v)` to `x = v`, `clear_x()` to `x = std::nullopt`,
        a read of a deleted field `x_` to `x.read()`, and an ambiguous
        `x = {}` to `x = Value{}`; repeats until a build is clean or a round
        rewrites nothing.
    python3 -B tools/property_codemod.py audit CONFIG...
        Lists parameters and locals named after a property (the rule: no
        parameter shares a property's name) in the family's sources.
    python3 -B tools/property_codemod.py selftest
        Runs the header field deletion over
        tools/property_codemod_fixtures/field_initializers.hpp (initializers
        holding `;`, quotes and nested braces) and compares the result with
        field_initializers.expected.hpp; then checks that generation refuses
        a header whose migrated field survives.
    python3 -B tools/property_codemod.py specs [--ranges JSON] FILE...
        The table template migration (STXC H2): rewrites each
        `<x>_descriptor()` builder and its `describe_<x>()` pair in FILE
        into one constexpr PropertySpec `<x>_spec` and its entries'
        describe into `&describe_property<<x>_spec>`; each enumeration's
        PropertyValueTraits bodies into enumeration_value_to_binding and
        enumeration_value_from_binding; and each anonymous-namespace choice
        set getter `<y>_enum()` into constexpr PropertyEnumerationSpec data
        and property_enumeration. A numeric spec's range comes from JSON
        (builder name to PropertyRange expression) or its family config.
        Rerunning finds nothing left to convert.
    python3 -B tools/property_codemod.py tests [CONFIG...]
        Writes tests/property_family_generated_tests.cpp from every config
        with a "test" block: per property, a write stores, an equal write
        raises nothing and a changed write raises the change event once.

Config keys are the study's (section 15.2) plus these, all optional:
  top level  "base": the nearest base class with a property table (default
             "Control"); its table is <Base>::<base_snake>_property_entries()
             with <base_snake>_property_count entries.
             "includes": headers the capabilities header includes.
             "storage_access": {"class": a detail access class, "header": its
             public header}: the capabilities reach the declaring class's
             hooks through the class's static templates
             (Access::prepare_write(control, cell, incoming), written,
             write_view, read_view<Value>), and the declaring class
             befriends that one class instead of every capability
             (restructure plan section 3.2: Control's ControlStorageAccess).
             "overrides": hand-written PropertyEntry initializers replacing
             base entries of the same name (override_property_entries).
             "table_source": "hand" when the entries and descriptors are
             written by hand (only the capabilities header is generated).
             "test": {"type": concrete class, "include": its header}.
             "mutation_check": the statement a generated prepare_write runs
             first (default "require_mutable();", Control's check); null for
             a component without one (study section 14, G7 point 4).
  table      "binding_direction": a form binding's default direction
             (PropertyBindingDirection; "two_way" for what the user edits).
             "range": the declared range of a numeric or index property, a
             PropertyRange factory expression ("PropertyRange::between(1.0,
             64.0)"); required for kinds number, signed_integer and
             unsigned_integer (STXC H2, tools/check_property_ranges.py).
  property   "coerce": false only (the study's key; a coerce_<name> virtual is
             written by hand).
             "prepare": C++ statements a generated prepare_write runs after
             require_mutable and before the compare (`incoming` is the incoming value).
             "written_effects": the dirty mask a generated written touches
             when it differs from the descriptor's (table.effects).
             "states_only": true writes the mask's paint part as
             Control::invalidate_states() (a state-only change, structure
             refactor stage C, 2.6) and the rest as invalidate(<rest>).
             "traits": "hand" when the value type's PropertyValueTraits are
             written by hand elsewhere.
Shared enumerations: an enumeration value type that more than one family's
table names is listed once under "enumerations" in shared.json (beside the
family configs): {"value": the C++ type, "value_header": the public header
declaring it, "enumeration": the C++ expression of its choice set,
"enumeration_header": the source-tree header declaring that expression}.
Generating shared.json writes their PropertyValueTraits once, declared in
include/gui_forms/controls/shared_property_enums.hpp and defined in
src/controls/shared_property_enums/shared_property_enums.cpp; a family
naming one declares no traits for it and its capabilities header includes the
shared header. Generating a family refuses an enumeration it would declare
that another family declares too, until it is listed there.
             "sample": a C++ expression the generated test writes. It must
             differ from the cell's value when written, or the read-back
             cannot fail (B-gf-tests-09-F2).
             "restore": true when the generated test writes the value it read
             first back after the block, so a sample that changes the
             control's mode (multiline) does not refuse later writes.
Paths in a config are relative to the gui_forms checkout (the current
directory). Outputs use LF line endings.
"""

import argparse
import json
import os
import pathlib
import re
import shlex
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import tests_checkout  # noqa: E402
import contract_lines  # noqa: E402

PROPERTY_KEYS = {
    "name", "capability", "value", "initial", "comment", "getter", "setter", "clear", "field", "event",
    "on_changed", "localizable", "table", "hooks", "storage", "effects", "thunks", "hand",
    "comment_generated", "prepare", "written_effects", "traits", "sample", "coerce", "restore",
    "states_only",
}
TOP_KEYS = {
    "family", "declaring", "header", "source", "capabilities_header", "properties", "step", "shared",
    "not_properties", "base", "includes", "table_source", "test", "shared_header", "mutation_check",
    "overrides", "extra_entries", "enumerations", "storage_access",
}
ENUMERATION_KEYS = {"value", "value_header", "enumeration", "enumeration_header"}
TABLE_KEYS = {
    "kind", "category", "description", "default", "effects", "subtree", "bindable", "browsable", "nullable",
    "enumeration", "reset", "registry", "serialization", "binding_direction", "content_value", "range",
}
THUNK_KEYS = {"read", "write", "reset", "should_serialize", "origin"}
SHARED_HEADER = "include/gui_forms/control/shared_capabilities/shared_capabilities.hpp"
SHARED_ENUM_HEADER = "include/gui_forms/controls/shared_property_enums.hpp"
SHARED_ENUM_SOURCE = "src/controls/shared_property_enums/shared_property_enums.cpp"
BEGIN = "// property_codemod begin "
END = "// property_codemod end "


# Names and configs ------------------------------------------------------

_WORD = re.compile(r"[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z0-9]+|[A-Z]+")


def snake(name):
    """ButtonBase -> button_base; Plot3DView -> plot3d_view. The words are
    control_registry.registered_id's: an all-capitals word right after a
    digit stays with the word before it."""
    words = []
    for word in _WORD.findall(name):
        if words and words[-1][-1].isdigit() and word.isupper():
            words[-1] = words[-1] + word
        else:
            words.append(word)
    return "_".join(word.lower() for word in words)


def load(path):
    config_path = pathlib.Path(path)
    config = json.loads(config_path.read_text(encoding="utf-8"))
    config["_path"] = config_path.as_posix()
    return config


def capability_struct(prop):
    return prop["capability"] + "Capability"


def is_shared(config, prop):
    return capability_struct(prop) in (config.get("shared") or [])


def table_properties(config):
    """The properties with a table entry (not instance registrations)."""
    entries = []
    for prop in config["properties"]:
        table = prop.get("table")
        if table is None or table.get("registry"):
            continue
        entries.append(prop)
    return entries


def written_mask(prop):
    if prop.get("written_effects"):
        return prop["written_effects"]
    table = prop.get("table")
    if table is not None:
        return table.get("effects")
    return prop.get("effects")


def validate(config):
    """Returns (errors, notes) for one config."""
    errors = []
    notes = []
    where = config["_path"]
    for key in config:
        if key != "_path" and key not in TOP_KEYS:
            errors.append(f"{where}: unknown key {key!r}")
    required = ("family", "declaring", "header", "source", "capabilities_header", "properties")
    if config.get("family") == "Shared":
        required = ("family", "properties")
    for key in required:
        if key not in config:
            errors.append(f"{where}: missing {key!r}")
    if config.get("enumerations") is not None and config.get("family") != "Shared":
        errors.append(f"{where}: 'enumerations' belongs in shared.json")
    shared_values = set()
    for entry in config.get("enumerations") or []:
        for key in entry:
            if key not in ENUMERATION_KEYS:
                errors.append(f"{where}: enumeration {entry.get('value')!r}: unknown key {key!r}")
        for key in ENUMERATION_KEYS:
            if not entry.get(key):
                errors.append(f"{where}: enumeration {entry.get('value')!r}: missing {key!r}")
        if entry.get("value") in shared_values:
            errors.append(f"{where}: enumeration {entry.get('value')!r} listed twice")
        shared_values.add(entry.get("value"))
    access = config.get("storage_access")
    if access is not None:
        if not isinstance(access, dict) or set(access) != {"class", "header"} or not all(access.values()):
            errors.append(f"{where}: storage_access must be {{\"class\": ..., \"header\": ...}}")
        elif config.get("shared"):
            errors.append(f"{where}: storage_access with shared capabilities (a shared template calls the "
                          f"hooks itself)")
    if errors:
        return errors, notes
    config.setdefault("declaring", "Declaring")
    names = set()
    capabilities = set()
    for prop in config["properties"]:
        label = f"{where}: {config['declaring']}.{prop.get('name')}"
        for key in prop:
            if key not in PROPERTY_KEYS:
                errors.append(f"{label}: unknown key {key!r}")
        for key in ("name", "capability", "value", "comment"):
            if not prop.get(key):
                errors.append(f"{label}: missing {key!r}")
        if prop.get("name") in names:
            errors.append(f"{label}: property listed twice")
        names.add(prop.get("name"))
        if prop.get("capability") in capabilities:
            errors.append(f"{label}: capability {prop.get('capability')!r} listed twice")
        capabilities.add(prop.get("capability"))
        if prop.get("initial") == "":
            errors.append(f"{label}: an empty initial is refused (null is value initialization)")
        if prop.get("hand") and prop.get("hooks") != "hand":
            errors.append(f"{label}: hand work listed but hooks are not 'hand'")
        if prop.get("hooks") not in ("hand", "generated"):
            errors.append(f"{label}: hooks must be 'hand' or 'generated'")
        if prop.get("states_only"):
            states_mask = written_mask(prop) or ""
            if "Dirty::paint" not in states_mask or (prop.get("table") or {}).get("subtree"):
                errors.append(f"{label}: 'states_only' needs a written mask with Dirty::paint and no subtree")
        if prop.get("table") is not None and prop.get("effects"):
            errors.append(f"{label}: 'effects' with a table (use table.effects or written_effects)")
        if prop.get("storage", "cell") not in ("cell", "view"):
            errors.append(f"{label}: storage must be 'cell' or 'view'")
        if prop.get("storage") == "view" and prop.get("hooks") == "generated":
            errors.append(f"{label}: a view's hooks are hand-written")
        # The study's coerce key (section 15.2): only false is generated; a
        # coerce_<name> virtual is written by hand.
        if prop.get("coerce", False) is not False:
            errors.append(f"{label}: coerce must be false (a coerce_<name> virtual is written by hand)")
        table = prop.get("table")
        if table is not None:
            for key in table:
                if key not in TABLE_KEYS:
                    errors.append(f"{label}: unknown table key {key!r}")
            for key in ("kind", "category", "description"):
                if not table.get(key):
                    errors.append(f"{label}: table without {key!r}")
            if table.get("kind") == "enumeration" and not table.get("enumeration"):
                errors.append(f"{label}: an enumeration table names no choice set")
        for key in prop.get("thunks") or {}:
            if key not in THUNK_KEYS:
                errors.append(f"{label}: unknown thunk {key!r}")
        if prop.get("hooks") == "generated" and written_mask(prop) is None and not prop.get("event"):
            notes.append(f"{label}: a generated written touches nothing and raises nothing")
        if prop.get("comment_generated"):
            notes.append(f"{label}: placeholder comment {prop.get('comment')!r} (not committable)")
        for reason in prop.get("hand") or []:
            notes.append(f"{label}: hand: {reason}")
        if prop.get("name") in ("incoming", "cell", "capability", "control", "owner", "current"):
            errors.append(f"{label}: the name collides with a hook parameter")
    return errors, notes


def command_check(arguments):
    failed = False
    for path in arguments.configs:
        config = load(path)
        errors, notes = validate(config)
        for line in errors:
            print("error: " + line)
        for line in notes:
            print("note: " + line)
        failed = failed or bool(errors)
        print(f"{path}: {len(config.get('properties', []))} properties, {len(errors)} errors, {len(notes)} notes")
    return 1 if failed else 0


# The capabilities header ------------------------------------------------

def cell_initializer(prop):
    initial = prop.get("initial")
    if initial is None:
        return "{}"
    return "{" + initial + "}"


def localizable_prefix(prop):
    if prop.get("localizable"):
        return "GUI_FORMS_LOCALIZABLE(%s) " % prop["localizable"]
    return ""


def hook_call(access, hook, arguments, value=None):
    """A capability's call of its declaring class's hook: control.hook(...)
    directly, or through the family's storage access class."""
    if access is None:
        return f"control.{hook}({arguments})"
    template = f"<{value}>" if value is not None else ""
    return f"{access}::{hook}{template}(control, {arguments})"


def capability_text(prop, shared, access=None):
    """One capability template. A shared one has constructors, so a bundle
    can give it a family's initial value. `access` is the family's storage
    access class (None: the capability calls the hooks as a friend)."""
    cap = capability_struct(prop)
    member = prop["name"]
    value = prop["value"]
    lines = ["", "// " + prop["comment"], "template <typename Declaring>", f"struct {cap} {{"]
    if prop.get("storage") == "view":
        lines.append(f"    {localizable_prefix(prop)}PropertyView<{value}, {cap}<Declaring>> {member};")
        lines.append("")
        lines.append(f"    static void assign({cap}& capability, {value} incoming) {{")
        lines.append("        Declaring& control = static_cast<Declaring&>(capability);")
        lines.append(f"        {hook_call(access, 'write_view', f'std::as_const(capability.{member}), std::move(incoming)')};")
        lines.append("    }")
        lines.append("")
        lines.append(f"    static {value} read(const {cap}& capability) {{")
        lines.append("        const Declaring& control = static_cast<const Declaring&>(capability);")
        lines.append(f"        {value} current = {hook_call(access, 'read_view', f'capability.{member}', value)};")
        lines.append("        return current;")
        lines.append("    }")
    else:
        if shared:
            lines.append(f"    {cap}() = default;")
            lines.append(f"    explicit {cap}({value} initial) : {member}(std::move(initial)) {{}}")
            lines.append("")
        initializer = "{}" if shared else cell_initializer(prop)
        lines.append(f"    {localizable_prefix(prop)}PropertyCell<{value}, {cap}<Declaring>> {member}{initializer};")
        lines.append("")
        lines.append(f"    static void assign({cap}& capability, {value} incoming) {{")
        lines.append("        Declaring& control = static_cast<Declaring&>(capability);")
        lines.append(f"        {hook_call(access, 'prepare_write', f'std::as_const(capability.{member}), incoming')};")
        lines.append(f"        if (!capability.{member}.replace(std::move(incoming))) return;")
        lines.append(f"        {hook_call(access, 'written', f'std::as_const(capability.{member})')};")
        lines.append("    }")
    lines.append("};")
    return "\n".join(lines) + "\n"


HEADER_COMMENT = """
// {family}'s property capabilities (property-capabilities study, sections
// 2, 14 and 15). Generated by tools/property_codemod.py from
// {config}: edit the config, not this file.
//
// Each is a standard-layout struct whose only member is its property's
// cell, taken by the declaring class as a base. A write
// `(*control).x = value;` runs `assign`: the declaring class's
// prepare_write hook (require_mutable first, then the value's checks), the
// compare and store, then the written hook (the touch, side effects and the
// change event, through the protected virtual on_<property>_changed() where
// Windows Forms has an overridable On<Property>Changed; other properties
// have no hook, and a subclass subscribes to their change events instead). A read is
// `(*control).x.read()`.
"""


def shared_config_path(config):
    """shared.json beside a family config."""
    return pathlib.Path(config["_path"]).parent / "shared.json"


def shared_enumerations(config):
    """The value types shared.json lists under "enumerations", for the
    family config `config` (none when there is no shared.json)."""
    path = shared_config_path(config)
    if not path.exists():
        return []
    shared = json.loads(path.read_text(encoding="utf-8"))
    return shared.get("enumerations") or []


def own_enum_values(config):
    """Every enumeration value type the family's table names, with its choice
    set, before shared enumerations are taken out (hand traits excluded)."""
    seen = []
    for prop in table_properties(config):
        table = prop["table"]
        if table.get("kind") != "enumeration" or prop.get("traits") == "hand":
            continue
        if prop["value"] not in [value for value, _ in seen]:
            seen.append((prop["value"], table["enumeration"]))
    return seen


def enum_traits_needed(config):
    """The enumeration value types whose traits this family declares: its
    own, less the shared ones."""
    shared = [entry["value"] for entry in shared_enumerations(config)]
    needed = [(value, enumeration) for value, enumeration in own_enum_values(config) if value not in shared]
    return needed


def uses_shared_enumeration(config):
    """Whether the family's table names a shared enumeration."""
    shared = [entry["value"] for entry in shared_enumerations(config)]
    for prop in table_properties(config):
        if prop["table"].get("kind") == "enumeration" and prop["value"] in shared:
            return True
    return False


def duplicate_enum_traits(config):
    """Errors for each enumeration this family would declare traits for that
    another family config beside it declares too."""
    errors = []
    needed = [value for value, _ in enum_traits_needed(config)]
    if not needed:
        return errors
    directory = pathlib.Path(config["_path"]).parent
    for other_path in sorted(directory.glob("*.json")):
        if other_path.as_posix() == pathlib.Path(config["_path"]).as_posix() or other_path.name == "shared.json":
            continue
        other = load(other_path)
        if "properties" not in other or other.get("family") == "Shared":
            continue
        other_values = [value for value, _ in enum_traits_needed(other)]
        for value in needed:
            if value in other_values:
                errors.append(f"{config['_path']}: {value} is an enumeration {other['family']} "
                              f"({other_path.as_posix()}) also names; list it under \"enumerations\" in "
                              f"{shared_config_path(config).as_posix()} so its traits are written once")
    return errors


def capabilities_header(config):
    includes = ['"gui_forms/binding/property_cell/property_cell.hpp"']
    if any(prop.get("localizable") for prop in config["properties"]):
        includes.append('"gui_forms/text/localizable/localizable_property.hpp"')
    if config.get("shared"):
        includes.append('"%s"' % SHARED_HEADER[len("include/"):])
    if uses_shared_enumeration(config):
        includes.append('"%s"' % SHARED_ENUM_HEADER[len("include/"):])
    access = storage_access_class(config)
    if access is not None:
        includes.append('"%s"' % config["storage_access"]["header"])
    system = ["<cstdint>", "<optional>", "<string>", "<utility>"]
    # STXlib's owned optional (D15) is a property value type of its own.
    if any("stxlib::Optional<" in prop["value"] for prop in config["properties"]):
        system.append("<stxlib/optional.hpp>")
    # An include spelled with angle brackets is a standard header.
    for extra in config.get("includes") or []:
        if extra.startswith("<"):
            if extra not in system:
                system.append(extra)
        else:
            includes.append('"%s"' % extra)
    system.sort()
    out = ["#pragma once", ""]
    out += ["#include " + include for include in includes]
    out.append("")
    out += ["#include " + include for include in system]
    out += ["", "namespace gui_forms {"]
    out.append(HEADER_COMMENT.format(family=config["family"], config=config["_path"]).rstrip("\n"))
    text = "\n".join(out) + "\n"
    for prop in config["properties"]:
        if is_shared(config, prop):
            continue
        text += capability_text(prop, False, access)
    for value, _ in enum_traits_needed(config):
        text += f"""
// {value} as a property value; defined beside {config['declaring']}'s table.
template <>
struct PropertyValueTraits<{value}> {{
    static PropertyType type();
    static BindingValue to_binding({value} value);
    static {value} from_binding(const BindingValue& value);
}};
"""
    bundle = config["family"] + "Capabilities"
    bases = ",\n".join(
        " " * (len(f"struct {bundle} : ")) + "public " + capability_struct(prop) + "<Declaring>"
        for prop in config["properties"])
    bases = bases.lstrip()
    text += f"\n// Every {config['family']} capability, in the order the declaring class takes them.\n"
    text += f"template <typename Declaring>\nstruct {bundle} : {bases} {{"
    shared_initials = [prop for prop in config["properties"]
                       if is_shared(config, prop) and prop.get("initial") is not None]
    if shared_initials:
        initializers = ", ".join(
            "%s<Declaring>(%s{%s})" % (capability_struct(prop), prop["value"], prop["initial"])
            for prop in shared_initials)
        text += f"\n    {bundle}() : {initializers} {{}}\n}};\n"
    else:
        text += "};\n"
    text += "\n} // namespace gui_forms\n"
    return text


def storage_access_class(config):
    """The family's storage access class, or None."""
    access = config.get("storage_access")
    if access is None:
        return None
    return access["class"]


def shared_header(shared_config):
    """The shared capability templates (Text, Font, ...), from
    tools/property_families/shared.json."""
    out = ["#pragma once", "", '#include "gui_forms/binding/property_cell/property_cell.hpp"',
           '#include "gui_forms/text/localizable/localizable_property.hpp"']
    for extra in shared_config.get("includes") or []:
        out.append('#include "%s"' % extra)
    out += ["", "#include <string>", "#include <utility>", "", "namespace gui_forms {", ""]
    out.append("// Capabilities several families take (property-capabilities study, section")
    out.append("// 15.3), generated by tools/property_codemod.py from " + shared_config["_path"] + ".")
    out.append("// The template is only the assign shape: what a write does lives in each")
    out.append("// declaring class's hooks, and a family's initial value is given by its")
    out.append("// bundle's constructor. Nothing generic may treat having a capability as")
    out.append("// having a behavior.")
    text = "\n".join(out) + "\n"
    for prop in shared_config["properties"]:
        text += capability_text(prop, True)
    text += "\n} // namespace gui_forms\n"
    return text


def shared_enum_header(shared_config):
    """The PropertyValueTraits declarations of the shared enumerations."""
    out = ["#pragma once", "", '#include "gui_forms/binding/property_type/property_type.hpp"']
    headers = sorted({entry["value_header"] for entry in shared_config["enumerations"]})
    out += ['#include "%s"' % header for header in headers]
    out += ["", "namespace gui_forms {", ""]
    out.append("// The enumerations several property families name, each made a property")
    out.append("// value once here; generated by tools/property_codemod.py from")
    out.append("// " + shared_config["_path"] + " (\"enumerations\"). Defined in")
    out.append("// " + SHARED_ENUM_SOURCE + ".")
    text = "\n".join(out) + "\n"
    for entry in shared_config["enumerations"]:
        value = entry["value"]
        text += f"""
template <>
struct PropertyValueTraits<{value}> {{
    static PropertyType type();
    static BindingValue to_binding({value} value);
    static {value} from_binding(const BindingValue& value);
}};
"""
    text += "\n} // namespace gui_forms\n"
    return text


def shared_enum_source(shared_config):
    """The PropertyValueTraits definitions of the shared enumerations."""
    source_directory = pathlib.Path(SHARED_ENUM_SOURCE).parent
    out = ["// Generated by tools/property_codemod.py from " + shared_config["_path"] + "; do not edit.",
           "", '#include "gui_forms/binding/property_spec/property_spec.hpp"',
           '#include "%s"' % SHARED_ENUM_HEADER[len("include/"):], ""]
    headers = sorted({entry["enumeration_header"] for entry in shared_config["enumerations"]})
    out += ['#include "%s"' % os.path.relpath(header, source_directory).replace(os.sep, "/") for header in headers]
    out += ["", "#include <cstdint>", "#include <optional>", "#include <stdexcept>", "#include <variant>", "",
            "namespace gui_forms {", ""]
    text = "\n".join(out) + "\n"
    for entry in shared_config["enumerations"]:
        text += enum_traits_text(entry["value"], entry["enumeration"])
    text = text.rstrip("\n") + "\n\n} // namespace gui_forms\n"
    return text


# Source editing helpers ---------------------------------------------------

def matching(text, open_index, opening, closing):
    """The index of the bracket closing the one at open_index; skips string
    and character literals and comments."""
    depth = 0
    index = open_index
    while index < len(text):
        character = text[index]
        if character in "\"'":
            quote = character
            index += 1
            while index < len(text) and text[index] != quote:
                if text[index] == "\\":
                    index += 1
                index += 1
        elif text.startswith("//", index):
            index = text.find("\n", index)
            if index < 0:
                break
        elif text.startswith("/*", index):
            index = text.find("*/", index) + 1
        elif character == opening:
            depth += 1
        elif character == closing:
            depth -= 1
            if depth == 0:
                return index
        index += 1
    raise ValueError("unbalanced %s at %d" % (opening, open_index))


def class_body(text, declaring):
    """(open brace, closing brace) of the class definition."""
    head = re.search(r"\bclass\s+(?:GUI_FORMS_API\s+)?%s\b(?:\s+final)?\s*(?::[^;{]*)?\{" % re.escape(declaring), text)
    if head is None:
        raise ValueError("no definition of class " + declaring)
    open_index = head.end() - 1
    close_index = matching(text, open_index, "{", "}")
    return head, open_index, close_index


def line_start(text, index):
    return text.rfind("\n", 0, index) + 1


def line_end(text, index):
    end = text.find("\n", index)
    return len(text) if end < 0 else end + 1


def declaration_range(text, match_index, body_open, body_close):
    """The member declaration containing match_index: from its first line to
    the end of the line ending it (a `;`, or a body's closing brace). Lines
    above that end without `;`, `{`, `}` or `:` belong to it."""
    start = line_start(text, match_index)
    while start > body_open + 1:
        previous_end = start - 1
        previous_start = line_start(text, previous_end)
        previous = text[previous_start:previous_end].strip()
        if not previous or previous.startswith("//") or previous[-1] in ";{}:":
            break
        start = previous_start
    index = match_index
    while index < body_close:
        character = text[index]
        if character == "(":
            index = matching(text, index, "(", ")")
        elif character == ";":
            return start, line_end(text, index)
        elif character == "{":
            close = matching(text, index, "{", "}")
            after = close + 1
            if text[after:after + 1] == ";":
                after += 1
            return start, line_end(text, close)
        index += 1
    raise ValueError("declaration without an end at %d" % match_index)


def with_attached_comment(text, start):
    """Extends start upward over comment lines directly above."""
    while start > 0:
        previous_start = line_start(text, start - 1)
        if not text[previous_start:start].strip().startswith("//"):
            break
        start = previous_start
    return start


def top_level_commas(text):
    """The number of commas outside brackets, braces and literals."""
    depth = 0
    commas = 0
    index = 0
    while index < len(text):
        character = text[index]
        if character in "\"'":
            quote = character
            index += 1
            while index < len(text) and text[index] != quote:
                if text[index] == "\\":
                    index += 1
                index += 1
        elif character in "([{<":
            depth += 1
        elif character in ")]}>":
            depth -= 1
        elif character == "," and depth == 0:
            commas += 1
        index += 1
    return commas


def statement_end(text, index, limit):
    """The index of the `;` ending the statement at index: outside
    brackets, braces, string and character literals and comments."""
    while index < limit:
        character = text[index]
        if character in "\"'":
            quote = character
            index += 1
            while index < limit and text[index] != quote:
                if text[index] == "\\":
                    index += 1
                index += 1
        elif text.startswith("//", index):
            index = text.find("\n", index)
            if index < 0:
                break
        elif text.startswith("/*", index):
            index = text.find("*/", index) + 1
        elif character == "(":
            index = matching(text, index, "(", ")")
        elif character == "[":
            index = matching(text, index, "[", "]")
        elif character == "{":
            index = matching(text, index, "{", "}")
        elif character == ";":
            return index
        index += 1
    raise ValueError("statement without an end at %d" % index)


FIELD_HEAD = r"^[ \t]*(?!return\b)[\w:<>,\*&][\w:<>, \t\*&]*?\b%s\s*(?=[{=;])"


def field_declarations(text, field, body_open, body_close):
    """(start, end) of each declaration of the data member `field` in the
    class body, whole lines: its type and name at a line's start, then a
    brace or `=` initializer (any content: literals, nested braces, `;`
    inside quotes) or none, then the `;` and the rest of its line."""
    pattern = re.compile(FIELD_HEAD % re.escape(field), re.M)
    found = []
    for match in pattern.finditer(text, body_open + 1, body_close):
        end = statement_end(text, match.end(), body_close)
        found.append((match.start(), line_end(text, end)))
    return found


def strip_comments(text):
    """text with comments and string and character literals blanked."""
    out = []
    index = 0
    while index < len(text):
        character = text[index]
        if character in "\"'":
            quote = character
            out.append(" ")
            index += 1
            while index < len(text) and text[index] != quote:
                if text[index] == "\\":
                    index += 1
                index += 1
            out.append(" ")
            index += 1
        elif text.startswith("//", index):
            newline = text.find("\n", index)
            index = len(text) if newline < 0 else newline
        elif text.startswith("/*", index):
            close = text.find("*/", index)
            index = len(text) if close < 0 else close + 2
        else:
            out.append(character)
            index += 1
    return "".join(out)


def remaining_fields(text, config):
    """The migrated fields still named in the declaring class's body after
    generation: each would be stale storage beside its cell."""
    head, body_open, body_close = class_body(text, config["declaring"])
    body = strip_comments(text[body_open + 1:body_close])
    left = []
    for prop in config["properties"]:
        field = prop.get("field")
        if field and prop.get("storage", "cell") == "cell" and re.search(r"\b%s\b" % re.escape(field), body):
            left.append(field)
    return left


def remove_ranges(text, ranges):
    """Removes the ranges, merging overlapping ones first."""
    merged = []
    for start, end in sorted(set(ranges)):
        if merged and start <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], end))
        else:
            merged.append((start, end))
    for start, end in reversed(merged):
        text = text[:start] + text[end:]
    return text


def collapse_blank_lines(text):
    return re.sub(r"\n{3,}", "\n\n", text)


def signature_keys(block):
    """The function heads and friend declarations of a generated block, each
    cut at its first `)` with its spacing collapsed, so `{}` against `{` and
    `}` on two lines, or a parameter's name, does not tell them apart."""
    keys = set()
    # A source block's indented lines are statements of the bodies above them.
    source = re.search(r"^[^\s/][^\n]*::\w+\(", block, re.M) is not None
    for line in block.split("\n"):
        stripped = line.strip()
        if stripped.startswith("//"):
            continue
        if stripped.startswith("friend "):
            keys.add(" ".join(stripped.split()))
            continue
        head = re.match(r"(?:[\w:<>,&*~\[\] ]+\s)?[\w:~]+\([^)]*\)?", stripped)
        if head is None:
            continue
        # A definition starts at the line's first column; a declaration is a
        # member line of the class (one indent) that ends its statement.
        if line[:1].isspace() and (source or not (line.startswith("    ") and not line.startswith("     ")
                                                  and stripped.endswith((";", ",")))):
            continue
        if not line[:1].isspace() and "::" not in stripped.split("(", 1)[0]:
            continue
        keys.add(" ".join(head.group(0).split(")", 1)[0].split()))
    return keys


def replace_block(text, family, block, anchor_index):
    """Replaces the generated block for `family`, or inserts it at anchor_index.

    Refuses (ValueError) to replace a block holding a function or friend the
    new block would not have: a hand-written hook belongs outside the
    generated block, where regeneration leaves it alone."""
    begin = text.find(BEGIN + family + "\n")
    if begin < 0:
        begin = text.find(BEGIN + family + " ")
    if begin >= 0:
        begin = line_start(text, begin)
        end_marker = text.index(END + family, begin)
        end = line_end(text, end_marker)
        lost = sorted(signature_keys(text[begin:end]) - signature_keys(block))
        if lost:
            raise ValueError(f"{family}: the generated block holds hand-written code the generator "
                             f"would drop; move it outside the block: " + "; ".join(lost))
        return text[:begin] + block + text[end:]
    return text[:anchor_index] + block + text[anchor_index:]


def add_include(text, include):
    line = '#include "%s"\n' % include
    if line in text:
        return text
    includes = list(re.finditer(r'^#include "[^"]+"\n', text, re.M))
    if not includes:
        raise ValueError("no include to follow")
    index = includes[-1].end()
    return text[:index] + line + text[index:]


# The declaring class's header ---------------------------------------------

def header_block(config, final_class=False):
    """The generated block. In a final class the on_<property>_changed
    hooks are plain members: nothing can override them in C++ (`virtual`
    there is -Wunnecessary-virtual-specifier), and the C ABI's class tables
    reach a final class's raisers without a vtable (tools/abi_class_tables.py)."""
    declaring = config["declaring"]
    family = config["family"]
    base = config.get("base", "Control")
    own = table_properties(config)
    extra = config.get("extra_entries") or []
    lines = [f"    {BEGIN}{family} ({config['_path']}; generated, do not edit)"]
    if config.get("table_source") != "hand" and (own or extra):
        count = f"{snake(declaring)}_property_count"
        lines += ["public:",
                  f"    // {declaring}'s property table: {base}'s entries, then its own.",
                  f"    static constexpr std::size_t {count} = {base}::{snake(base)}_property_count + {len(own) + len(extra)}U;",
                  f"    [[nodiscard]] static const std::array<PropertyEntry, {count}>& "
                  f"{snake(declaring)}_property_entries() noexcept;",
                  "    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;",
                  ""]
    virtuals = []
    specifier = "" if final_class else "virtual "
    for prop in config["properties"]:
        if prop.get("on_changed"):
            virtuals.append(f"    {specifier}void on_{prop['name']}_changed();")
    if virtuals and final_class:
        lines += ["protected:",
                  "    // on_<property>_changed runs after a changed write's store and touch and",
                  "    // raises the property's change event, if it has one; otherwise it does",
                  "    // nothing (the class is final: nothing overrides it in C++). Only the",
                  "    // properties with a Windows Forms On<Property>Changed have one.",
                  *virtuals, ""]
    elif virtuals:
        lines += ["protected:",
                  "    // on_<property>_changed runs after a changed write's store and touch and",
                  "    // raises the property's change event, if it has one; an override calls",
                  "    // the base. Only the properties with a Windows Forms On<Property>Changed",
                  "    // have one.",
                  *virtuals, ""]
    if not config["properties"]:
        # A family of hand entries only (extra_entries) has no cells, so no
        # capabilities, friends or hooks.
        if lines[-1] == "":
            lines.pop()
        lines.append(f"    {END}{family}")
        return "\n".join(lines) + "\n"
    lines.append("private:")
    if storage_access_class(config) is not None:
        lines.append(f"    friend class {storage_access_class(config)};")
    else:
        for prop in config["properties"]:
            lines.append(f"    friend struct {capability_struct(prop)}<{declaring}>;")
    lines += ["    // The capabilities' hooks, chosen by the cell's type (study section 14)."]
    for prop in config["properties"]:
        member = prop["name"]
        value = prop["value"]
        if prop.get("storage") == "view":
            lines.append(f"    void write_view(const decltype({member})& cell, {value} incoming);")
            lines.append(f"    [[nodiscard]] {value} read_view(const decltype({member})& cell) const;")
        else:
            lines.append(f"    void prepare_write(const decltype({member})& cell, {value}& incoming);")
            lines.append(f"    void written(const decltype({member})& cell);")
    lines.append(f"    {END}{family}")
    return "\n".join(lines) + "\n"


def delete_members(text, config, body_open, body_close, report):
    """Ranges of the getters, setters, clear functions and fields to delete."""
    body = text[body_open:body_close]
    ranges = []
    for prop in config["properties"]:
        names = []
        if prop.get("getter"):
            pattern = re.compile(r"\b%s\(\)\s*const\b" % re.escape(prop["getter"]))
            for match in pattern.finditer(body):
                start, end = declaration_range(text, body_open + match.start(), body_open, body_close)
                ranges.append((with_attached_comment(text, start), end))
                names.append(prop["getter"] + "()")
        for key in ("setter", "clear"):
            if not prop.get(key):
                continue
            pattern = re.compile(r"^[ \t]*(?:virtual\s+)?void\s+%s\(" % re.escape(prop[key]), re.M)
            for match in pattern.finditer(body):
                open_index = body_open + match.end() - 1
                close = matching(text, open_index, "(", ")")
                if top_level_commas(text[open_index + 1:close]):
                    # An overload with several parameters is a method, kept.
                    continue
                start, end = declaration_range(text, open_index, body_open, body_close)
                ranges.append((with_attached_comment(text, start), end))
                names.append(prop[key])
        if prop.get("field") and prop.get("storage", "cell") == "cell":
            for start, end in field_declarations(text, prop["field"], body_open, body_close):
                ranges.append((start, end))
                names.append(prop["field"])
        report.append(f"{prop['name']}: deleted {', '.join(names) if names else 'nothing'} in the header")
    return ranges


def include_spelling(path):
    """The quoted include spelling of a header path: the part after its include
    root (`include/`, `lab/include/` or `demo/lab_controls/include/`)."""
    marker = "include/"
    position = path.find(marker)
    if position < 0:
        raise ValueError("%s is not under an include root" % path)
    spelling = path[position + len(marker):]
    return spelling


def generate_header(config, report):
    path = pathlib.Path(config["header"])
    text = path.read_text(encoding="utf-8").replace("\r\n", "\n")
    original = text
    cells = bool(config["properties"])
    if cells:
        capabilities_include = include_spelling(config["capabilities_header"])
        text = add_include(text, capabilities_include)
    bundle = f"{config['family']}Capabilities<{config['declaring']}>"
    head, body_open, body_close = class_body(text, config["declaring"])
    if cells and bundle not in head.group(0):
        head_text = head.group(0)
        if ":" in head_text:
            new_head = head_text[:-1].rstrip() + f", public {bundle} {{"
        else:
            new_head = head_text[:-1].rstrip() + f" : public {bundle} {{"
        text = text[:head.start()] + new_head + text[head.end():]
        head, body_open, body_close = class_body(text, config["declaring"])
    ranges = delete_members(text, config, body_open, body_close, report)
    text = remove_ranges(text, ranges)
    left = remaining_fields(text, config)
    if left:
        raise ValueError("%s: migrated fields still in class %s: %s"
                         % (config["header"], config["declaring"], ", ".join(left)))
    head, body_open, body_close = class_body(text, config["declaring"])
    final_class = re.search(r"\bfinal\b", head.group(0)) is not None
    text = replace_block(text, config["family"], header_block(config, final_class), line_start(text, body_close))
    text = contract_lines.keep_contract_lines(original, collapse_blank_lines(text))
    path.write_bytes(text.encode("utf-8"))


# The declaring class's source ---------------------------------------------

def cpp_string(value):
    return json.dumps(value, ensure_ascii=False)


def kind_expression(kind):
    return "BindingValueKind::" + kind


# The table template (STXC H2): one constexpr PropertySpec per property,
# whose fields follow include/gui_forms/binding/property_spec/property_spec.hpp
# in declaration order (designated initializers must).
SPEC_FIELD_ORDER = [
    "name", "kind", "category", "description", "default_value", "effects", "range", "operations",
    "enumeration", "invalidates_subtree", "bindable", "browsable", "nullable", "content_value",
    "assignable_member", "serialization_visibility", "binding_direction",
]
# PropertyDescriptor field names the spec spells differently.
SPEC_FIELD_NAMES = {"invalidation_effects": "effects"}
NUMERIC_KINDS = {"number", "signed_integer", "unsigned_integer"}
DEFAULT_OPERATIONS = "{true, true, false, false}"

_SPEC_DEFAULTS = [
    (re.compile(r"BindingValue\{\}$"), lambda m: "PropertyDefault::null()"),
    (re.compile(r"BindingValue\{(true|false)\}$"), lambda m: f"PropertyDefault::boolean({m.group(1)})"),
    (re.compile(r"BindingValue\{std::uint64_t\{(\w+)\}\}$"),
     lambda m: f"PropertyDefault::unsigned_integer({m.group(1)})"),
    (re.compile(r"BindingValue\{std::int64_t\{(-?\w+)\}\}$"),
     lambda m: f"PropertyDefault::signed_integer({m.group(1)})"),
    (re.compile(r"BindingValue\{(-?\d+\.\d*(?:e-?\d+)?)\}$"), lambda m: f"PropertyDefault::number({m.group(1)})"),
    (re.compile(r"BindingValue\{std::string\{\}\}$"), lambda m: 'PropertyDefault::text("")'),
    (re.compile(r'BindingValue\{std::string[{(]("(?:[^"\\]|\\.)*")[})]\}$'),
     lambda m: f"PropertyDefault::text({m.group(1)})"),
    (re.compile(r'BindingValue\{PropertyEnumValue\{("(?:[^"\\]|\\.)*"), ("(?:[^"\\]|\\.)*"), (-?\w+)\}\}$'),
     lambda m: f"PropertyDefault::enumerator({m.group(1)}, {m.group(2)}, {m.group(3)})"),
    (re.compile(r"BindingValue\{(Size\{[^{}]*\})\}$"), lambda m: f"PropertyDefault::size({m.group(1)})"),
    (re.compile(r"BindingValue\{(Point\{[^{}]*\})\}$"), lambda m: f"PropertyDefault::point({m.group(1)})"),
    (re.compile(r"BindingValue\{(Rect\{[^{}]*\})\}$"), lambda m: f"PropertyDefault::rectangle({m.group(1)})"),
    (re.compile(r"BindingValue\{(Insets\{[^{}]*\})\}$"), lambda m: f"PropertyDefault::insets({m.group(1)})"),
    (re.compile(r"BindingValue\{(Color::rgba\([^()]*\))\}$"), lambda m: f"PropertyDefault::color({m.group(1)})"),
    (re.compile(r"BindingValue\{(ImageId\{[^{}]*\})\}$"), lambda m: f"PropertyDefault::image({m.group(1)})"),
]


def spec_default(expression, made_name):
    """(the PropertyDefault expression, the text of a function making a
    default with no literal form, or "")."""
    expression = expression.strip()
    for pattern, spelled in _SPEC_DEFAULTS:
        match = pattern.match(expression)
        if match:
            return spelled(match), ""
    made = (f"// {made_name.rsplit('_default', 1)[0]}'s default, which has no literal form.\n"
            f"BindingValue {made_name}() {{\n    BindingValue value = {expression};\n    return value;\n}}\n\n")
    return f"PropertyDefault::made(&{made_name})", made


def spec_enumeration(expression):
    """`badge_mode_enum()` -> `badge_mode_enum`: a choice set getter."""
    expression = expression.strip()
    if not expression.endswith("()"):
        raise ValueError(f"an enumeration that is not a getter call: {expression}")
    return expression[:-2]


def spec_text(spec_name, fields, comments, made_name):
    """One constexpr PropertySpec. `fields` maps PropertyDescriptor field
    names (as a builder assigns them) and "operations" and "range" to C++
    expressions; `comments` maps a field to the comment lines before it.
    Returns the spec, after any default-making function it needs."""
    spelled = {}
    for field, expression in fields.items():
        spelled[SPEC_FIELD_NAMES.get(field, field)] = expression
    unknown = sorted(set(spelled) - set(SPEC_FIELD_ORDER))
    if unknown:
        raise ValueError(f"{spec_name}: fields a PropertySpec has no place for: {', '.join(unknown)}")
    prefix = ""
    if "default_value" in spelled:
        spelled["default_value"], prefix = spec_default(spelled["default_value"], made_name)
    if "enumeration" in spelled:
        spelled["enumeration"] = spec_enumeration(spelled["enumeration"])
    if spelled.get("operations") == DEFAULT_OPERATIONS:
        del spelled["operations"]
    lines = [f"constexpr PropertySpec {spec_name}{{"]
    for field in SPEC_FIELD_ORDER:
        if field not in spelled:
            continue
        for comment in comments.get(SPEC_FIELD_NAMES.get(field, field), []):
            lines.append("    " + comment)
        lines.append(f"    .{field} = {spelled[field]},")
    lines.append("};")
    return prefix + "\n".join(lines) + "\n"


def descriptor_function(config, prop):
    declaring = config["declaring"]
    table = prop["table"]
    stem = f"{snake(declaring)}_{prop['name']}"
    thunks = prop.get("thunks") or {}
    resettable = bool(table.get("reset") or thunks.get("reset"))
    raises = bool(prop.get("event"))
    fields = {"name": cpp_string(prop["name"]), "kind": kind_expression(table["kind"]),
              "category": cpp_string(table["category"]), "description": cpp_string(table["description"])}
    if table.get("default"):
        fields["default_value"] = table["default"]
    if table.get("effects"):
        fields["invalidation_effects"] = table["effects"]
    if table.get("range"):
        fields["range"] = table["range"]
    fields["operations"] = f"{{true, true, {str(resettable).lower()}, {str(raises).lower()}}}"
    if table.get("enumeration"):
        fields["enumeration"] = table["enumeration"]
    if table.get("subtree"):
        fields["invalidates_subtree"] = "true"
    if table.get("bindable") is False:
        fields["bindable"] = "false"
    if table.get("browsable") is False:
        fields["browsable"] = "false"
    if table.get("nullable"):
        fields["nullable"] = "true"
    if table.get("content_value"):
        # Content a form document may set, not presentation a theme gives.
        fields["content_value"] = "true"
    if not thunks.get("write"):
        # The entry's write is the cell's assignment (write_cell_entry), so
        # the form generator may assign the cell (CLOSURE P-6).
        fields["assignable_member"] = "true"
    if table.get("serialization"):
        visibility = table["serialization"]
        if "::" not in visibility:
            visibility = "PropertySerializationVisibility::" + visibility
        fields["serialization_visibility"] = visibility
    if table.get("binding_direction"):
        direction = table["binding_direction"]
        if "::" not in direction:
            direction = "PropertyBindingDirection::" + direction
        fields["binding_direction"] = direction
    return spec_text(f"{stem}_spec", fields, {}, f"{stem}_default") + "\n"


def member_argument(declaring, member):
    """`decltype(&X::m), &X::m`: a member pointer template argument after its type."""
    pointer = f"&{declaring}::{member}"
    return f"decltype({pointer}), {pointer}"


def entry_text(config, prop):
    declaring = config["declaring"]
    cell = member_argument(declaring, prop["name"])
    thunks = prop.get("thunks") or {}
    table = prop["table"]
    read = f"&read_cell_entry<{declaring}, {cell}>"
    write = f"&write_cell_entry<{declaring}, {cell}>"
    if thunks.get("read"):
        read = f"&read_member_entry<{declaring}, {member_argument(declaring, thunks['read'])}>"
    if thunks.get("write"):
        write = f"&write_member_entry<{declaring}, {member_argument(declaring, thunks['write'])}>"
    reset = "nullptr"
    reset_name = thunks.get("reset") or table.get("reset")
    if reset_name:
        reset = f"&reset_member_entry<{declaring}, {member_argument(declaring, reset_name)}>"
    serialize = "nullptr"
    if thunks.get("should_serialize"):
        serialize = (f"&should_serialize_member_entry<{declaring}, "
                     f"{member_argument(declaring, thunks['should_serialize'])}>")
    origin = "nullptr"
    if thunks.get("origin"):
        origin = f"&origin_member_entry<{declaring}, {member_argument(declaring, thunks['origin'])}>"
    connect = "nullptr"
    if prop.get("event"):
        connect = f"&connect_event_entry<{declaring}, {member_argument(declaring, prop['event'])}>"
    describe = f"&describe_property<{snake(declaring)}_{prop['name']}_spec>"
    return (f"        {{{cpp_string(prop['name'])}, {describe},\n"
            f"         {read},\n         {write},\n         {reset}, {serialize}, {origin},\n         {connect}}},")


def generated_hooks(config, prop):
    declaring = config["declaring"]
    member = prop["name"]
    value = prop["value"]
    statements = prop.get("prepare") or []
    uses_value = bool(statements)
    parameter = f"{value}& incoming" if uses_value else f"{value}&"
    lines = [f"void {declaring}::prepare_write(const decltype({member})&, {parameter}) {{"]
    check = config.get("mutation_check", "require_mutable();")
    if check:
        lines.append("    " + check)
    lines += ["    " + statement for statement in statements]
    lines += ["}", "", f"void {declaring}::written(const decltype({member})&) {{"]
    mask = written_mask(prop)
    table = prop.get("table") or {}
    if mask and prop.get("states_only"):
        # A state-only change (structure refactor stage C, 2.6): the paint
        # part of the mask is Control::invalidate_states(), the rest an
        # ordinary invalidate.
        rest = [part.strip() for part in mask.split("|") if part.strip() and part.strip() != "Dirty::paint"]
        lines.append("    // A state-only change (stage C, 2.6): the routines read it in step with")
        lines.append("    // the published states.")
        if rest:
            lines.append(f"    invalidate({' | '.join(rest)});")
        lines.append("    invalidate_states();")
    elif mask:
        if table.get("subtree"):
            lines.append(f"    invalidate_subtree({mask});")
        else:
            lines.append(f"    invalidate({mask});")
    if prop.get("on_changed"):
        lines.append(f"    on_{member}_changed();")
    elif prop.get("event"):
        lines.append(f"    publish_change({prop['event']}, {member}.read());")
    lines += ["}", ""]
    # A hook with nothing to do (a component's unchecked, untouched write) is
    # spelled `{}` on its signature's line.
    text = "\n".join(lines) + "\n"
    text = re.sub(r"\) \{\n\}\n", ") {}\n", text)
    return text


def virtual_bodies(config, prop):
    declaring = config["declaring"]
    member = prop["name"]
    lines = []
    if prop.get("on_changed"):
        if prop.get("event"):
            lines += [f"void {declaring}::on_{member}_changed() {{",
                      f"    publish_change({prop['event']}, {member}.read());", "}", ""]
        else:
            lines += [f"void {declaring}::on_{member}_changed() {{}}", ""]
    return "\n".join(lines) + ("\n" if lines else "")


def enum_traits_definitions(config):
    out = ""
    for value, enumeration in enum_traits_needed(config):
        out += enum_traits_text(value, enumeration)
    return out


def enum_traits_text(value, enumeration):
    """One enumeration's PropertyValueTraits definitions."""
    out = f"""PropertyType PropertyValueTraits<{value}>::type() {{
    return PropertyType{{BindingValueKind::enumeration, false, {enumeration}}};
}}

BindingValue PropertyValueTraits<{value}>::to_binding({value} value) {{
    BindingValue general = enumeration_value_to_binding(value, {enumeration});
    return general;
}}

{value} PropertyValueTraits<{value}>::from_binding(const BindingValue& value) {{
    const {value} typed = enumeration_value_from_binding<{value}>(value);
    return typed;
}}

"""
    return out


def source_block(config):
    declaring = config["declaring"]
    family = config["family"]
    base = config.get("base", "Control")
    own = table_properties(config)
    out = f"{BEGIN}{family} ({config['_path']}; generated, do not edit)\n\n"
    if config.get("table_source") != "hand" and own:
        out += "namespace {\n\n"
        for prop in own:
            out += descriptor_function(config, prop)
        out += "} // namespace\n\n"
    out += enum_traits_definitions(config)
    extra = config.get("extra_entries") or []
    if config.get("table_source") != "hand" and (own or extra):
        count = f"{snake(declaring)}_property_count"
        # Hand-written entries for properties whose storage is not a cell of
        # this family (a base class's cell this class alone publishes, or a
        # compound value): their descriptors and operations are written by
        # hand beside the generated block.
        entries = "\n".join([entry_text(config, prop) for prop in own] +
                            ["        " + entry + "," for entry in extra])
        base_entries = f"{base}::{snake(base)}_property_entries()"
        overrides = config.get("overrides") or []
        refined = ""
        if overrides:
            # Hand-written entries replacing base entries of the same name in
            # their slots (override_property_entries); their operations and
            # descriptors are the declaring class's own, written by hand.
            listed = "\n".join("        " + entry + "," for entry in overrides)
            refined = (f"    static constexpr stx::Array<PropertyEntry, {len(overrides)}U> overrides{{{{\n"
                       f"{listed}\n    }}}};\n")
            base_entries = f"override_property_entries({base_entries}, overrides)"
        out += f"""const std::array<PropertyEntry, {declaring}::{count}>& {declaring}::{snake(declaring)}_property_entries() noexcept {{
{refined}    static constexpr stx::Array<PropertyEntry, {len(own) + len(extra)}U> own{{{{
{entries}
    }}}};
    static_assert(property_names_distinct(own), "{declaring}'s property table names a property twice");
    static const std::array<PropertyEntry, {count}> entries =
        join_property_tables({base_entries}, own);
    return entries;
}}

std::span<const PropertyEntry> {declaring}::property_table() const noexcept {{
    const std::array<PropertyEntry, {count}>& entries = {snake(declaring)}_property_entries();
    return std::span<const PropertyEntry>(entries);
}}

"""
    for prop in config["properties"]:
        if prop.get("hooks") == "generated":
            out += generated_hooks(config, prop)
        out += virtual_bodies(config, prop)
    out = out.rstrip("\n") + "\n\n" + f"{END}{family}\n"
    return out


def registration_ranges(text, names, report):
    """Ranges of the define_bindable_property statements registering `names`
    (with their PropertyDescriptor variable, when they use one)."""
    ranges = []
    for match in re.finditer(r"define_bindable_property\(\{", text):
        open_index = match.end() - 2
        close = matching(text, open_index, "(", ")")
        end = line_end(text, close)
        statement = text[match.end():close]
        inline = re.match(r"\s*\{\s*\"(\w+)\"", statement)
        variable = re.match(r"\s*std::move\((\w+)\)", statement)
        start = line_start(text, match.start())
        name = None
        if inline:
            name = inline.group(1)
        elif variable:
            declaration = None
            for candidate in re.finditer(r"^[ \t]*PropertyDescriptor\s+%s;\n" % variable.group(1), text[:start], re.M):
                declaration = candidate
            if declaration is not None:
                named = re.search(r"\b%s\.name = \"(\w+)\";" % variable.group(1), text[declaration.start():start])
                if named:
                    name = named.group(1)
                    start = declaration.start()
        if name in names:
            ranges.append((start, end))
            report.append(f"{name}: deleted its registration")
    return ranges


def definition_ranges(text, declaring, function_names):
    ranges = []
    for name in function_names:
        pattern = re.compile(r"^[^\n;{}#/]*\b%s::%s\(" % (re.escape(declaring), re.escape(name)), re.M)
        for match in pattern.finditer(text):
            open_index = match.end() - 1
            close_parameters = matching(text, open_index, "(", ")")
            if top_level_commas(text[open_index + 1:close_parameters]):
                continue
            after = re.match(r"\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?\{", text[close_parameters + 1:])
            if after is None:
                # A declaration or a call, not a definition.
                continue
            brace = close_parameters + after.end()
            close = matching(text, brace, "{", "}")
            end = line_end(text, close)
            ranges.append((with_attached_comment(text, match.start()), end))
    return ranges


def generate_source(config, report):
    path = pathlib.Path(config["source"])
    text = path.read_text(encoding="utf-8").replace("\r\n", "\n")
    if config.get("table_source") != "hand":
        text = add_include(text, "gui_forms/binding/property_cell_entry/property_cell_entry.hpp")
        root = pathlib.Path(__file__).resolve().parents[1]
        local = root / "src/core/binding/property_table/local_entries.hpp"
        text = add_include(text, pathlib.Path(os.path.relpath(local, path.parent)).as_posix())
        names = {prop["name"] for prop in table_properties(config)}
        text = remove_ranges(text, registration_ranges(text, names, report))
    generated = []
    hand = []
    for prop in config["properties"]:
        functions = [prop.get(key) for key in ("setter", "clear", "getter") if prop.get(key)]
        if prop.get("hooks") == "generated":
            generated += functions
        else:
            hand += [f"{config['declaring']}::{name}" for name in functions if name != prop.get("getter")]
    text = remove_ranges(text, definition_ranges(text, config["declaring"], generated))
    for name in hand:
        if re.search(r"\b%s\(" % re.escape(name), text):
            report.append(f"hand: move the body of {name} into its hooks, then delete it")
    namespace_end = text.rfind("} // namespace gui_forms")
    if namespace_end < 0:
        raise ValueError("no closing namespace in " + config["source"])
    text = replace_block(text, config["family"], source_block(config) + "\n", namespace_end)
    path.write_bytes(collapse_blank_lines(text).encode("utf-8"))


# The table template migration (STXC H2) ---------------------------------

_BUILDER = re.compile(
    r"^PropertyDescriptor (\w+)_descriptor\(\) \{\n    PropertyDescriptor descriptor;\n"
    r"((?:    descriptor\.\w+ = .*;\n|    // .*\n)+)    return descriptor;\n\}\n", re.M)
_DESCRIBE = re.compile(
    r"^const PropertyDescriptor& (\w+)\(\) \{\n    static const PropertyDescriptor descriptor = "
    r"property_table_descriptor\(\n        (\w+)_descriptor\(\), PropertyOperations(\{\w+, \w+, \w+, \w+\})\);\n"
    r"    return descriptor;\n\}\n\n?", re.M)
_TRAITS_TO = re.compile(
    r"^BindingValue PropertyValueTraits<([\w:]+)>::to_binding\(\1 value\) \{\n    PropertyDescriptor descriptor;\n"
    r"    descriptor\.kind = BindingValueKind::enumeration;\n    descriptor\.enumeration = (.*);\n"
    r"    const std::optional<BindingValue> converted =\n"
    r"        convert_property_value\(BindingValue\{static_cast<std::int64_t>\(value\)\}, descriptor\);\n"
    r"    if \(!converted\) detail::fail_retained_enumerator\(descriptor\);\n    return \*converted;\n\}\n", re.M)
_TRAITS_FROM = re.compile(
    r"^([\w:]+) PropertyValueTraits<\1>::from_binding\(const BindingValue& value\) \{\n"
    r"    const PropertyEnumValue& choice = std::get<PropertyEnumValue>\(value\);\n"
    r"    return static_cast<\1>\(choice\.value\);\n\}\n", re.M)
_ENUM_GETTER = re.compile(
    r"^std::shared_ptr<const PropertyEnumDescriptor> (\w+)\(\) \{\n"
    r"    static const std::shared_ptr<const PropertyEnumDescriptor> value =\n"
    r"        (?:gui_forms::)?detail::make_library_shared<const PropertyEnumDescriptor>\(PropertyEnumDescriptor\{\n"
    r"            (\"[^\"]*\"), \{(.*)\}, (true|false)\}\);\n    return value;\n\}\n", re.M)


def anonymous_spans(text):
    """The spans of `namespace {` blocks in a source."""
    spans = []
    for match in re.finditer(r"^namespace \{\n", text, re.M):
        close = text.find("\n} // namespace\n", match.end())
        if close < 0:
            continue
        spans.append((match.start(), close))
    return spans


def convert_builders(text, ranges, path):
    """Rewrites the builder and describe pairs of `text` into specs."""
    describes = {}
    for match in _DESCRIBE.finditer(text):
        describes[match.group(2)] = match
    replacements = []
    renames = {}
    for match in _BUILDER.finditer(text):
        stem = match.group(1)
        describe = describes.get(stem)
        if describe is None:
            continue
        fields = {}
        comments = {}
        pending = []
        for line in match.group(2).splitlines():
            stripped = line.strip()
            if stripped.startswith("//"):
                pending.append(stripped)
                continue
            assignment = re.match(r"descriptor\.(\w+) = (.*);$", stripped)
            field = assignment.group(1)
            fields[field] = assignment.group(2)
            if pending:
                comments[SPEC_FIELD_NAMES.get(field, field)] = pending
                pending = []
        fields["operations"] = describe.group(3)
        kind = fields.get("kind", "").replace("BindingValueKind::", "")
        if f"{stem}_descriptor" in ranges:
            fields["range"] = ranges[f"{stem}_descriptor"]
        elif kind in NUMERIC_KINDS:
            print(f"note: {path}: {stem} is numeric and has no declared range")
        spec = spec_text(f"{stem}_spec", fields, comments, f"{stem}_default")
        replacements.append((match.start(), match.end(), spec))
        replacements.append((describe.start(), describe.end(), ""))
        renames[describe.group(1)] = f"{stem}_spec"
    for start, end, replacement in sorted(replacements, reverse=True):
        text = text[:start] + replacement + text[end:]
    for function, spec in renames.items():
        text = re.sub(r"&" + function + r"\b(?!\()", f"&describe_property<{spec}>", text)
    return text, len(renames)


def convert_enum_traits(text):
    count = 0

    def to_binding(match):
        nonlocal count
        count += 1
        value = match.group(1)
        return (f"BindingValue PropertyValueTraits<{value}>::to_binding({value} value) {{\n"
                f"    BindingValue general = enumeration_value_to_binding(value, {match.group(2)});\n"
                f"    return general;\n}}\n")

    def from_binding(match):
        value = match.group(1)
        return (f"{value} PropertyValueTraits<{value}>::from_binding(const BindingValue& value) {{\n"
                f"    const {value} typed = enumeration_value_from_binding<{value}>(value);\n"
                f"    return typed;\n}}\n")

    text = _TRAITS_TO.sub(to_binding, text)
    text = _TRAITS_FROM.sub(from_binding, text)
    return text, count


def convert_enum_getters(text, headers_text):
    """Rewrites anonymous-namespace choice set getters no header declares
    and nothing declares ahead of their definition."""
    spans = anonymous_spans(text)
    replacements = []
    for match in _ENUM_GETTER.finditer(text):
        name = match.group(1)
        if not any(start <= match.start() < end for start, end in spans):
            continue
        if re.search(r"\b" + name + r"\b", headers_text):
            continue
        if re.search(r"PropertyEnumDescriptor> " + name + r"\(\);", text):
            continue
        choices = match.group(3)
        count = len(re.findall(r"\{\"", choices))
        replacement = (f"constexpr std::array<PropertyEnumChoiceSpec, {count}U> {name}_choices{{{{{choices}}}}};\n"
                       f"constexpr PropertyEnumerationSpec {name}_spec{{{match.group(2)}, {name}_choices, "
                       f"{match.group(4)}}};\n"
                       f"constexpr PropertyEnumerationSource {name} = &property_enumeration<{name}_spec>;\n")
        replacements.append((match.start(), match.end(), replacement))
    for start, end, replacement in sorted(replacements, reverse=True):
        text = text[:start] + replacement + text[end:]
    return text, len(replacements)


def ensure_spec_include(text):
    include = '#include "gui_forms/binding/property_spec/property_spec.hpp"\n'
    if include in text:
        return text
    first = re.search(r'^#include "gui_forms/[^"]*"\n', text, re.M)
    if first is None:
        first = re.search(r'^#include [<"][^>"]*[>"]\n', text, re.M)
    position = first.end() if first else 0
    return text[:position] + include + text[position:]


def command_specs(arguments):
    ranges = {}
    if arguments.ranges:
        ranges.update(json.loads(pathlib.Path(arguments.ranges).read_text(encoding="utf-8")))
    for config_path in sorted(pathlib.Path("tools/property_families").glob("*.json")):
        config = load(config_path)
        for prop in config.get("properties") or []:
            table = prop.get("table") or {}
            if table.get("range") and config.get("declaring"):
                ranges.setdefault(f"{snake(config['declaring'])}_{prop['name']}_descriptor", table["range"])
    headers = subprocess.run(["git", "grep", "-h", "_enum()", "--", "include", "*.hpp"],
                             capture_output=True, text=True, check=False).stdout
    for name in arguments.files:
        path = pathlib.Path(name)
        original = path.read_text(encoding="utf-8")
        text, builders = convert_builders(original, ranges, name)
        text, traits = convert_enum_traits(text)
        text, getters = convert_enum_getters(text, headers)
        if text == original:
            continue
        text = ensure_spec_include(text)
        path.write_bytes(text.encode("utf-8"))
        print(f"{name}: {builders} specs, {traits} enumeration traits, {getters} choice sets")
    return 0


def command_generate(arguments):
    config = load(arguments.config)
    errors, notes = validate(config)
    if errors:
        for line in errors:
            print("error: " + line)
        return 1
    report = []
    if config["family"] == "Shared":
        path = pathlib.Path(SHARED_HEADER)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(shared_header(config).encode("utf-8"))
        print(f"wrote {path}")
        if config.get("enumerations"):
            for target, text in ((SHARED_ENUM_HEADER, shared_enum_header(config)),
                                 (SHARED_ENUM_SOURCE, shared_enum_source(config))):
                target_path = pathlib.Path(target)
                target_path.parent.mkdir(parents=True, exist_ok=True)
                target_path.write_bytes(text.encode("utf-8"))
                print(f"wrote {target_path}")
        return 0
    duplicates = duplicate_enum_traits(config)
    if duplicates:
        for line in duplicates:
            print("error: " + line)
        return 1
    if config["properties"]:
        header_path = pathlib.Path(config["capabilities_header"])
        header_path.parent.mkdir(parents=True, exist_ok=True)
        header_path.write_bytes(capabilities_header(config).encode("utf-8"))
        report.append(f"wrote {header_path}")
    if config.get("table_source") != "hand" or any(p.get("hooks") == "generated" for p in config["properties"]):
        generate_header(config, report)
        generate_source(config, report)
    for line in report + notes:
        print(line)
    return 0


# The compiler-driven rewrite ----------------------------------------------

DIAGNOSTIC = re.compile(r"^(?P<path>(?:[A-Za-z]:)?[^:]*):(?P<line>\d+):(?P<column>\d+): error: (?P<message>.*)$")
CALLED_OBJECT = ("is not a function or function pointer", "does not provide a call operator")


class Rewriter:
    def __init__(self, configs, root):
        self.root = root
        self.members = {}
        self.setters = {}
        self.clears = {}
        self.fields = {}
        for config in configs:
            for prop in config["properties"]:
                self.members[prop["name"]] = prop["value"]
                if prop.get("setter"):
                    self.setters[prop["setter"]] = prop["name"]
                if prop.get("clear"):
                    self.clears[prop["clear"]] = prop["name"]
                if prop.get("field") and prop.get("storage", "cell") == "cell":
                    self.fields[prop["field"]] = prop["name"]
        self.unmatched = []

    def positions(self, log_text, build_dir):
        found = {}
        for raw in log_text.splitlines():
            match = DIAGNOSTIC.match(raw.strip())
            if match is None:
                continue
            path = (build_dir / match.group("path")).resolve()
            try:
                path.relative_to(self.root)
            except ValueError:
                continue
            item = (int(match.group("line")), int(match.group("column")), match.group("message"))
            found.setdefault(path, set()).add(item)
        return found

    def rewrite_call(self, text, start, name, replacement_of):
        open_index = start + len(name)
        if text[open_index:open_index + 1] != "(":
            return None
        close = matching(text, open_index, "(", ")")
        arguments = text[open_index + 1:close].strip()
        replacement = replacement_of(arguments)
        if replacement is None:
            return None
        return text[:start] + replacement + text[close + 1:]

    def rewrite_at(self, text, offset, message):
        """The rewritten text, or None."""
        if any(phrase in message for phrase in CALLED_OBJECT):
            pattern = re.compile(r"\b(%s)\(\)" % "|".join(map(re.escape, self.members)))
            line_stop = line_end(text, offset)
            match = pattern.search(text, offset, line_stop)
            if match is None:
                return None
            return text[:match.start()] + match.group(1) + ".read()" + text[match.end():]
        named = re.match(r"(?:no member named|use of undeclared identifier) '(\w+)'", message)
        if named:
            name = named.group(1)
            if text[offset:offset + len(name)] != name:
                found = text.find(name, offset, line_end(text, offset))
                if found < 0:
                    return None
                offset = found
            if name in self.setters:
                member = self.setters[name]
                return self.rewrite_call(text, offset, name, SetterReplacement(member))
            if name in self.clears:
                member = self.clears[name]
                return self.rewrite_call(text, offset, name, ClearReplacement(member))
            if name in self.fields:
                after = text[offset + len(name):offset + len(name) + 3]
                if re.match(r"\s*(?:[-+*/|&^]?=[^=]|\+\+|--)", after):
                    return None
                return text[:offset] + self.fields[name] + ".read()" + text[offset + len(name):]
            return None
        if "too few arguments to function call" in message and self.setters:
            # A one-argument call of a deleted setter now resolves to a kept
            # overload with more parameters (SetAutoScrollMargin(x, y)).
            pattern = re.compile(r"\b(%s)\(" % "|".join(map(re.escape, self.setters)))
            candidates = list(pattern.finditer(text, line_start(text, offset), line_end(text, offset)))
            if not candidates:
                return None
            name = candidates[-1].group(1)
            return self.rewrite_call(text, candidates[-1].start(), name, SetterReplacement(self.setters[name]))
        if "ambiguous" in message and "operator '='" in message:
            line_stop = line_end(text, offset)
            pattern = re.compile(r"\b(%s)\s*=\s*\{\}" % "|".join(map(re.escape, self.members)))
            match = pattern.search(text, line_start(text, offset), line_stop)
            if match is None:
                return None
            value = self.members[match.group(1)]
            return text[:match.start()] + f"{match.group(1)} = {value}{{}}" + text[match.end():]
        return None

    def apply(self, log_text, build_dir):
        total = 0
        for path, items in sorted(self.positions(log_text, build_dir).items()):
            data = path.read_bytes().decode("utf-8")
            newline = "\r\n" if "\r\n" in data else "\n"
            text = data.replace("\r\n", "\n")
            offsets = [0]
            for line in text.split("\n"):
                offsets.append(offsets[-1] + len(line) + 1)
            changed = 0
            # Last position first, so earlier offsets stay valid.
            for line, column, message in sorted(items, reverse=True):
                if line - 1 >= len(offsets) - 1:
                    continue
                offset = offsets[line - 1] + column - 1
                rewritten = self.rewrite_at(text, offset, message)
                if rewritten is None:
                    if any(word in message for word in ("no member named", "undeclared", "ambiguous")) \
                            or any(phrase in message for phrase in CALLED_OBJECT):
                        self.unmatched.append(f"{path}:{line}:{column}: {message}")
                    continue
                text = rewritten
                changed += 1
            if changed:
                path.write_bytes(text.replace("\n", newline).encode("utf-8"))
                total += changed
        return total


class SetterReplacement:
    """`set_x(arguments)` -> `x = arguments` (a named callable, not a lambda)."""

    def __init__(self, member):
        self.member = member

    def __call__(self, arguments):
        if not arguments or top_level_commas(arguments):
            return None
        return f"{self.member} = {arguments}"


class ClearReplacement:
    """`clear_x()` -> `x = std::nullopt`."""

    def __init__(self, member):
        self.member = member

    def __call__(self, arguments):
        if arguments:
            return None
        return f"{self.member} = std::nullopt"


def count_errors(log_text):
    return sum(1 for line in log_text.splitlines() if ": error: " in line)


def command_rewrite(arguments):
    configs = [load(path) for path in arguments.configs]
    root = pathlib.Path.cwd().resolve()
    rewriter = Rewriter(configs, root)
    build_dir = pathlib.Path(arguments.build_dir).resolve()
    log_path = pathlib.Path(arguments.log)
    for round_number in range(1, arguments.rounds + 1):
        if arguments.build_command:
            # The operator's command, split as a POSIX shell would split it but
            # run without a shell (audit P20).
            subprocess.run(shlex.split(arguments.build_command), check=False)
        log_text = log_path.read_text(encoding="utf-8", errors="replace")
        errors = count_errors(log_text)
        if errors == 0:
            print(f"round {round_number}: clean")
            break
        rewritten = rewriter.apply(log_text, build_dir)
        print(f"round {round_number}: {errors} errors, {rewritten} rewritten")
        if rewritten == 0 or not arguments.build_command:
            break
    for line in sorted(set(rewriter.unmatched))[:40]:
        print("unmatched: " + line)
    return 0


# The audit ------------------------------------------------------------------

PARAMETER_LISTS = re.compile(r"\(([^()]*)\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?(?:final\s*)?[;{]")
NEWLINE = "\n"
LOCALS = re.compile(r"^\s+(?:const\s+)?[\w:<>]+[\s\*&]+(\w+)\s*(?:=|\{|\()", re.M)


def named_parameters(parameter_text, names):
    found = []
    for parameter in parameter_text.split(","):
        if "decltype(" in parameter:
            # A hook's cell parameter names the property's type, not a variable.
            continue
        words = re.findall(r"\w+", parameter.split("=")[0])
        if len(words) >= 2 and words[-1] in names:
            found.append(words[-1])
    return found


def command_audit(arguments):
    """Members of the declaring class whose parameters or locals are named
    after one of its properties: inside them the name means the parameter,
    so a write meant for the cell would go to it (clang's -Wshadow does not
    report names inherited from a base)."""
    findings = []
    for path in arguments.configs:
        config = load(path)
        names = {prop["name"] for prop in config["properties"]}
        declaring = config["declaring"]
        header = pathlib.Path(config["header"]).read_text(encoding="utf-8")
        head, body_open, body_close = class_body(header, declaring)
        for match in PARAMETER_LISTS.finditer(header, body_open, body_close):
            for name in named_parameters(match.group(1), names):
                line = header.count(NEWLINE, 0, match.start()) + 1
                findings.append(f"{config['header']}:{line}: parameter {name!r} names a property")
        source = pathlib.Path(config["source"]).read_text(encoding="utf-8")
        for match in re.finditer(r"\b%s::~?\w+\(" % re.escape(declaring), source):
            open_index = match.end() - 1
            close = matching(source, open_index, "(", ")")
            brace = source.find("{", close)
            semicolon = source.find(";", close)
            if brace < 0 or 0 <= semicolon < brace:
                continue
            line = source.count(NEWLINE, 0, match.start()) + 1
            for name in named_parameters(source[open_index + 1:close], names):
                findings.append(f"{config['source']}:{line}: parameter {name!r} names a property")
            body_end = matching(source, brace, "{", "}")
            for local in LOCALS.finditer(source, brace, body_end):
                if local.group(1) in names:
                    local_line = source.count(NEWLINE, 0, local.start()) + 1
                    findings.append(f"{config['source']}:{local_line}: local {local.group(1)!r} names a property")
    for finding in findings:
        print(finding)
    print(f"audit: {len(findings)} findings")
    return 1 if findings else 0


# Generated tests ------------------------------------------------------------

DEFAULT_SAMPLES = {
    "bool": None,
    "std::string": 'std::string("codemod sample")',
    "Insets": "Insets{1.0, 2.0, 3.0, 4.0}",
    "std::optional<bool>": "std::optional<bool>{true}",
    "std::optional<Color>": "std::optional<Color>{Color::rgba(10, 20, 30)}",
    "stxlib::Optional<bool>": "stxlib::Optional<bool>::of(true)",
    "stxlib::Optional<Color>": "stxlib::Optional<Color>::of(Color::rgba(10, 20, 30))",
}

TEST_PROLOGUE = """// Generated by tools/property_codemod.py tests from tools/property_families/;
// do not edit. Per property of each family with a "test" block: a write
// stores (read back), an equal write raises nothing, and a changed write
// raises the change event once (property-capabilities study, section 15.2).
{includes}

#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {{

using namespace gui_forms;

void expect(const bool condition, const std::string_view message) {{
    if (condition) return;
    std::cerr << "generated property test failure: " << message << '\\n';
    std::exit(EXIT_FAILURE);
}}

// Counts any change event's raises.
struct RaiseCounter final {{
    int* count{{}};
    template <typename... Arguments>
    void operator()(Arguments&&...) const {{
        ++(*count);
    }}
}};

"""


def test_function(config):
    test = config["test"]
    family = config["family"]
    concrete = test["type"]
    # A control whose constructor needs more than its identity names the
    # extra arguments in "arguments" and the statements declaring them in
    # "setup". Statements in "configure" run on the made control before the
    # properties are written (a sample that needs state, such as a row).
    arguments = "".join(", " + argument for argument in test.get("arguments", []))
    lines = [f"void test_{snake(family)}_properties() {{"]
    lines += ["    " + statement for statement in test.get("setup", [])]
    lines.append(f"    std::shared_ptr<{concrete}> control = make_control<{concrete}>(StableId(\"generated.{family.lower()}\"){arguments});")
    lines += ["    " + statement for statement in test.get("configure", [])]
    for prop in config["properties"]:
        if prop.get("storage") == "view":
            continue
        member = prop["name"]
        value = prop["value"]
        sample = prop.get("sample") or DEFAULT_SAMPLES.get(value)
        if value == "bool" and not prop.get("sample"):
            sample = f"!(*control).{member}.read()"
        if sample is None:
            lines.append(f"    // {member}: no sample for {value}; give the property a \"sample\".")
            continue
        label = f"{family}.{member}"
        lines.append("    {")
        if prop.get("restore"):
            lines.append(f"        const {value} before = (*control).{member}.read();")
        lines.append(f"        const {value} sample = {sample};")
        if prop.get("event"):
            accessor = prop["event"].rstrip("_")
            lines += ["        int raises = 0;",
                      f"        const SubscriptionToken token = (*control).{accessor}().subscribe(RaiseCounter{{&raises}});"]
        lines += [f"        (*control).{member} = sample;",
                  f"        expect((*control).{member}.read() == sample, \"{label}: a write stores\");"]
        if prop.get("event"):
            lines += [f"        expect(raises == 1, \"{label}: a changed write raises once\");",
                      f"        (*control).{member} = sample;",
                      f"        expect(raises == 1, \"{label}: an equal write raises nothing\");",
                      "        static_cast<void>(token);"]
        table = prop.get("table")
        if table is not None and not table.get("registry") and (prop.get("thunks") or {}).get("read"):
            # A read thunk gives the table its own form of the value (seconds
            # for a duration, null for none), not the cell's traits form.
            lines += [f"        expect((*control).property_value(\"{member}\").has_value(), \"{label}: the table reads it\");"]
        elif table is not None and not table.get("registry"):
            lines += [f"        const std::optional<BindingValue> by_name = (*control).property_value(\"{member}\");",
                      f"        expect(by_name && *by_name == PropertyValueTraits<{value}>::to_binding(sample),",
                      f"               \"{label}: the table reads the cell\");"]
        if prop.get("restore"):
            lines.append(f"        (*control).{member} = before;")
        lines.append("    }")
    # A hand entry (extra_entries) is reached by name: the table describes it.
    for entry in config.get("extra_entries") or []:
        name = re.match(r'\{"([a-z_0-9]+)"', entry).group(1)
        lines.append(f"    expect((*control).property_descriptor(\"{name}\").has_value(), "
                     f"\"{family}.{name}: the table holds the hand entry\");")
    lines += ["}", ""]
    return "\n".join(lines) + "\n"


def command_tests(arguments):
    paths = arguments.configs or sorted(str(path) for path in pathlib.Path("tools/property_families").glob("*.json"))
    configs = [load(path) for path in paths]
    configs = [config for config in configs if config.get("test")]
    includes = sorted({'#include "%s"' % config["test"]["include"] for config in configs})
    text = TEST_PROLOGUE.format(includes="\n".join(['#include "gui_forms/gui_forms.hpp"'] + includes))
    for config in configs:
        text += test_function(config)
    text += "} // namespace\n\nint main() {\n"
    for config in configs:
        text += f"    test_{snake(config['family'])}_properties();\n"
    text += "    std::cout << \"generated property tests passed\\n\";\n    return EXIT_SUCCESS;\n}\n"
    # A test of gui_forms_tests (tools/tests_checkout.py).
    checkout = tests_checkout.tests_root()
    if checkout is None:
        print("property_codemod: no gui_forms_tests checkout to write the generated test into", file=sys.stderr)
        return 1
    path = checkout / "tests" / "property_family_generated_tests.cpp"
    path.write_bytes(text.encode("utf-8"))
    print(f"wrote {path} ({len(configs)} families)")
    return 0


FIXTURES = pathlib.Path(__file__).resolve().parent / "property_codemod_fixtures"
FIXTURE_FIELDS = ("delimiters_", "separator_", "terminator_", "groups_", "escaped_", "plain_")


def command_selftest(arguments):
    source = (FIXTURES / "field_initializers.hpp").read_text(encoding="utf-8")
    expected = (FIXTURES / "field_initializers.expected.hpp").read_text(encoding="utf-8")
    config = {"declaring": "Fixture", "header": "field_initializers.hpp",
              "properties": [{"name": field.rstrip("_"), "field": field} for field in FIXTURE_FIELDS]}
    failures = []
    head, body_open, body_close = class_body(source, "Fixture")
    report = []
    ranges = delete_members(source, config, body_open, body_close, report)
    result = collapse_blank_lines(remove_ranges(source, ranges))
    if result != expected:
        failures.append("field deletion differs from field_initializers.expected.hpp:\n" + result)
    if remaining_fields(result, config):
        failures.append("remaining_fields reports a deleted field")
    if remaining_fields(source, config) != list(FIXTURE_FIELDS):
        failures.append("remaining_fields misses a surviving field")
    for line in failures:
        print("FAIL " + line)
    if not failures:
        print("selftest: ok")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    check = commands.add_parser("check")
    check.add_argument("configs", nargs="+")
    generate = commands.add_parser("generate")
    generate.add_argument("config")
    rewrite = commands.add_parser("rewrite")
    rewrite.add_argument("--log", required=True)
    rewrite.add_argument("--build-dir", required=True)
    rewrite.add_argument("--build-command", help="split with shlex and run without a shell; no pipes or redirection")
    rewrite.add_argument("--rounds", type=int, default=8)
    rewrite.add_argument("configs", nargs="+")
    audit = commands.add_parser("audit")
    audit.add_argument("configs", nargs="+")
    selftest = commands.add_parser("selftest")
    tests = commands.add_parser("tests")
    tests.add_argument("configs", nargs="*")
    specs = commands.add_parser("specs")
    specs.add_argument("--ranges", help="JSON mapping builder names to PropertyRange expressions")
    specs.add_argument("files", nargs="+")
    arguments = parser.parse_args()
    handlers = {"check": command_check, "generate": command_generate, "rewrite": command_rewrite,
                "audit": command_audit, "tests": command_tests, "selftest": command_selftest,
                "specs": command_specs}
    return handlers[arguments.command](arguments)


if __name__ == "__main__":
    sys.exit(main())

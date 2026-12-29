// A form document's C++ generator (stage FD, phase FD5). Two passes over
// the model: the first checks that every object, value and binding can be
// spelled, reporting every defect; the second writes the header into a
// scratch string, which replaces the caller's only when there were none.

#include "../../collections/vector.hpp"
#include "../../collections/array.hpp"
#include "form_generator.hpp"
#include "form_base_members.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::form_language {

namespace {

using theme_language::DiagnosticCode;
using theme_language::SourcePosition;
using theme_language::ThemeDiagnostic;

// C++20's keywords and alternative tokens, sorted for binary search; a
// stable ID or binding source spelled as one of them cannot be declared.
constexpr stx::Array<std::string_view, 97> cpp_keywords{{
    "alignas",      "alignof",     "and",          "and_eq",       "asm",          "auto",
    "bitand",       "bitor",       "bool",         "break",        "case",         "catch",
    "char",         "char16_t",    "char32_t",     "char8_t",      "class",        "co_await",
    "co_return",    "co_yield",    "compl",        "concept",      "const",        "const_cast",
    "consteval",    "constexpr",   "constinit",    "continue",     "decltype",     "default",
    "delete",       "do",          "double",       "dynamic_cast", "else",         "enum",
    "explicit",     "export",      "extern",       "false",        "final",        "float",
    "for",          "friend",      "goto",         "if",           "import",       "inline",
    "int",          "long",        "module",       "mutable",      "namespace",    "new",
    "noexcept",     "not",         "not_eq",       "nullptr",      "operator",     "or",
    "or_eq",        "override",    "private",      "protected",    "public",       "register",
    "reinterpret_cast", "requires", "return",      "short",        "signed",       "sizeof",
    "static",       "static_assert", "static_cast", "struct",      "switch",       "template",
    "this",         "thread_local", "throw",       "true",         "try",          "typedef",
    "typeid",       "typename",    "union",        "unsigned",     "using",        "virtual",
    "void",         "volatile",    "wchar_t",      "while",        "xor",          "xor_eq",
    "assert",
}};

// The names a generated class declares or calls unqualified itself
// (write_class, write_window, write_initialize, write_derived_control,
// write_composed), sorted: a stable ID whose member spelling is one of them
// would redeclare it, or hide a base member the class calls, and the header
// would not compile. A name added to a generated class goes here too. A
// derived window also calls the window's root() (refused there alone, as
// `root` is a common ID).
constexpr stx::Array<std::string_view, 15> generated_member_names{{
    "attach_buttons",       "initialize",          "initialize_base_tree",
    "initialize_component", "initialize_control_tree", "initialize_tree_after_construction",
    "make",                 "make_objects",
    "root_control",         "set_accept_button",   "set_cancel_button",
    "size_client_to_content", "window_client_size", "window_sizes_to_content",
    "window_title",
}};

bool is_generated_member(std::string_view name) {
    const stx::Array<std::string_view, 15>::const_iterator found =
        std::find(generated_member_names.begin(), generated_member_names.end(), name);
    return found != generated_member_names.end();
}

bool is_keyword(std::string_view name) {
    // `assert` is a macro, not a keyword; it is listed so that no member
    // shadows it. The list is short enough for a linear scan.
    const stx::Array<std::string_view, 97>::const_iterator found =
        std::find(cpp_keywords.begin(), cpp_keywords.end(), name);
    return found != cpp_keywords.end();
}

bool identifier_start(char character) noexcept {
    const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    return letter || character == '_';
}

bool identifier_part(char character) noexcept {
    const bool digit = character >= '0' && character <= '9';
    return identifier_start(character) || digit;
}

// A double as C++ source: the shortest spelling that reads back the same
// value, always with a '.' or an exponent so that it stays a double.
std::string double_literal(double value) {
    stx::Array<char, 64> buffer{};
    const std::to_chars_result written = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string text(buffer.data(), written.ptr);
    const bool has_point = text.find_first_of(".e") != std::string::npos;
    if (!has_point) {
        text += ".0";
    }
    return text;
}

// A string as a C++ literal: printable ASCII as itself, '\\' and '"'
// escaped, every other byte (controls, and each byte of a UTF-8 sequence)
// as a three-digit octal escape, which never absorbs a following digit.
std::string string_literal(std::string_view text) {
    std::string literal{"\""};
    literal.reserve(text.size() + 2U);
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '\\' || character == '"') {
            literal += '\\';
            literal += character;
        } else if (byte >= 0x20U && byte < 0x7FU) {
            literal += character;
        } else {
            literal += '\\';
            literal += static_cast<char>('0' + ((byte >> 6U) & 7U));
            literal += static_cast<char>('0' + ((byte >> 3U) & 7U));
            literal += static_cast<char>('0' + (byte & 7U));
        }
    }
    literal += '"';
    return literal;
}

// A length as C++ source (a geometry element's width, depth or outset):
// the form model admits no expression.
std::string length_literal(const LengthPercentage& value) {
    std::string literal = "gui_forms::LengthPercentage{gui_forms::LogicalLength{" + double_literal(value.length.value()) +
                          "}, " + double_literal(value.percent) + ", " + double_literal(value.em) + ", " +
                          double_literal(value.rem) + ", " + double_literal(value.ch) + ", " +
                          double_literal(value.dpx) + ", {}}";
    return literal;
}

std::string strings_literal(const std::vector<std::string>& values) {
    std::string literal = "std::vector<std::string>{";
    for (std::size_t index = 0U; index < values.size(); ++index) {
        literal += index == 0U ? "" : ", ";
        literal += string_literal(values[index]);
    }
    literal += "}";
    return literal;
}

constexpr stx::Array<std::string_view, 10> placement_identifiers{
    {"fill", "area", "around", "between", "edge", "gaps", "line", "under", "control", "points"}};
constexpr stx::Array<std::string_view, 4> side_identifiers{{"top", "end", "bottom", "start"}};
constexpr stx::Array<std::string_view, 3> gaps_identifiers{{"rows", "columns", "both"}};
constexpr stx::Array<std::string_view, 9> corner_identifiers{
    {"top_start", "top", "top_end", "end", "bottom_end", "bottom", "bottom_start", "start", "center"}};

template <std::size_t Count>
// lifetimebound: none, the views name string literals; the result does not borrow the array
std::string_view identifier_at(const stx::Array<std::string_view, Count>& names, std::size_t index) noexcept {
    if (index >= Count) {
        return names.front();
    }
    // index: checked against Count above.
    return *(names.begin() + static_cast<std::ptrdiff_t>(index));
}

std::string point_literal(const GeometryPoint& point) {
    std::string literal = "gui_forms::GeometryPoint{" + string_literal(point.target) + ", gui_forms::GeometryCorner::" +
                          std::string(identifier_at(corner_identifiers, static_cast<std::size_t>(point.corner))) +
                          ", " + double_literal(point.along) + "}";
    return literal;
}

// The statements that define one geometry object on `owner` (an object
// reference), refusing the whole form as a refused span does.
std::string geometry_statements(const GeometryDeclaration& declaration, const std::string& owner) {
    std::string out = "        {\n";
    out += "            gui_forms::GeometryDeclaration geometry{};\n";
    out += "            geometry.kind = gui_forms::GeometryKind::" + std::string(geometry_kind_name(declaration.kind)) +
           ";\n";
    out += "            geometry.name = " + string_literal(declaration.name) + ";\n";
    out += "            geometry.classes = " + strings_literal(declaration.classes) + ";\n";
    out += "            geometry.placement = gui_forms::GeometryPlacement::" +
           std::string(identifier_at(placement_identifiers, static_cast<std::size_t>(declaration.placement))) + ";\n";
    out += "            geometry.area = " + string_literal(declaration.area) + ";\n";
    out += "            geometry.references = " + strings_literal(declaration.references) + ";\n";
    out += "            geometry.side = gui_forms::GeometrySide::" +
           std::string(identifier_at(side_identifiers, static_cast<std::size_t>(declaration.side))) + ";\n";
    out += "            geometry.gaps = gui_forms::GeometryGaps::" +
           std::string(identifier_at(gaps_identifiers, static_cast<std::size_t>(declaration.gaps))) + ";\n";
    out += "            geometry.line = " + std::to_string(declaration.line) + "U;\n";
    out += "            geometry.from = " + point_literal(declaration.from) + ";\n";
    out += "            geometry.to = " + point_literal(declaration.to) + ";\n";
    out += "            geometry.width = " + length_literal(declaration.width) + ";\n";
    out += "            geometry.depth = " + length_literal(declaration.depth) + ";\n";
    out += "            geometry.outset = " + length_literal(declaration.outset) + ";\n";
    out += "            if (" + owner + ".define_geometry(std::move(geometry)) != gui_forms::GeometryOutcome::applied) {\n";
    out += "                throw std::invalid_argument(\"the form's geometry is refused\");\n";
    out += "            }\n";
    out += "        }\n";
    return out;
}

std::string signed_literal(std::int64_t value) {
    if (value == std::numeric_limits<std::int64_t>::min()) {
        return "std::numeric_limits<std::int64_t>::min()";
    }
    std::string literal = "std::int64_t{" + std::to_string(value) + "}";
    return literal;
}

// The value's C++ spelling as a BindingValue's alternative, or none for a
// kind the generator cannot spell (the model refuses those first).
std::optional<std::string> value_literal(const BindingValue& value) {
    if (const bool* flag = std::get_if<bool>(&value)) {
        std::string literal = *flag ? "true" : "false";
        return literal;
    }
    if (const std::int64_t* number = std::get_if<std::int64_t>(&value)) {
        return signed_literal(*number);
    }
    if (const std::uint64_t* number = std::get_if<std::uint64_t>(&value)) {
        std::string literal = "std::uint64_t{" + std::to_string(*number) + "U}";
        return literal;
    }
    if (const double* number = std::get_if<double>(&value)) {
        return double_literal(*number);
    }
    if (const std::string* text = std::get_if<std::string>(&value)) {
        std::string literal = "std::string(" + string_literal(*text) + ")";
        return literal;
    }
    if (const Point* point = std::get_if<Point>(&value)) {
        std::string literal = "gui_forms::Point{.x = " + double_literal((*point).x) +
                              ", .y = " + double_literal((*point).y) + "}";
        return literal;
    }
    if (const Size* size = std::get_if<Size>(&value)) {
        std::string literal = "gui_forms::Size{.width = " + double_literal((*size).width) +
                              ", .height = " + double_literal((*size).height) + "}";
        return literal;
    }
    if (const Rect* rect = std::get_if<Rect>(&value)) {
        std::string literal = "gui_forms::Rect{.x = " + double_literal((*rect).x) +
                              ", .y = " + double_literal((*rect).y) +
                              ", .width = " + double_literal((*rect).width) +
                              ", .height = " + double_literal((*rect).height) + "}";
        return literal;
    }
    if (const Insets* insets = std::get_if<Insets>(&value)) {
        std::string literal = "gui_forms::Insets{.left = " + double_literal((*insets).left) +
                              ", .top = " + double_literal((*insets).top) +
                              ", .right = " + double_literal((*insets).right) +
                              ", .bottom = " + double_literal((*insets).bottom) + "}";
        return literal;
    }
    if (const Color* color = std::get_if<Color>(&value)) {
        std::string literal = "gui_forms::Color{.red = " + std::to_string((*color).red) +
                              ", .green = " + std::to_string((*color).green) +
                              ", .blue = " + std::to_string((*color).blue) +
                              ", .alpha = " + std::to_string((*color).alpha) + "}";
        return literal;
    }
    if (const FontSpec* font = std::get_if<FontSpec>(&value)) {
        std::string role = "control";
        if ((*font).role == FontRole::content) {
            role = "content";
        }
        if ((*font).role == FontRole::monospace) {
            role = "monospace";
        }
        std::string literal = "gui_forms::FontSpec{.role = gui_forms::FontRole::" + role +
                              ", .size = " + double_literal((*font).size) +
                              ", .weight = std::uint16_t{" + std::to_string((*font).weight) + "U}" +
                              ", .italic = " + ((*font).italic ? "true" : "false") +
                              ", .letter_spacing = " + double_literal((*font).letter_spacing) + "}";
        return literal;
    }
    if (const PropertyCollectionValue* collection = std::get_if<PropertyCollectionValue>(&value)) {
        // Text collections only: the model writes no other.
        if (!*collection || (*collection).item_kind() != BindingValueKind::text) {
            return std::nullopt;
        }
        std::string literal = "gui_forms::make_property_collection(std::string(" +
                              string_literal((*collection).item_type_name()) +
                              "), gui_forms::BindingValueKind::text, std::vector<gui_forms::BindingValue>{";
        const std::span<const BindingValue> items = property_collection_items(*collection);
        for (std::size_t index = 0U; index < items.size(); ++index) {
            if (index != 0U) {
                literal += ", ";
            }
            literal += "gui_forms::BindingValue{std::string(" + string_literal(std::get<std::string>(items[index])) +
                       ")}";
        }
        literal += "})";
        return literal;
    }
    if (const PropertyEnumValue* choice = std::get_if<PropertyEnumValue>(&value)) {
        std::string literal = "gui_forms::PropertyEnumValue{.type_name = std::string(" +
                              string_literal((*choice).type_name) + "), .name = std::string(" +
                              string_literal((*choice).name) + "), .value = " + signed_literal((*choice).value) + "}";
        return literal;
    }
    return std::nullopt;
}

class FormGenerator final {
public:
    FormGenerator(const theme_language::ThemeSource& source, const FormSchema& schema, const FormModel& model, const FormGeneratorOptions& options,
                  theme_language::ThemeDiagnosticList& diagnostics) noexcept;

    // Checks the model, then writes the header into `scratch`; returns
    // whether nothing was refused (`scratch` is then complete).
    [[nodiscard]] bool run(std::string& scratch);

private:
    // How the generated code reaches an object: through the instance being
    // built (the document class's `made`, a derived window's Objects), or
    // as the derived class's own member (the root of a derived control
    // being the class itself).
    enum class ObjectAccess : std::uint8_t { through_made, as_members };

    void check_objects();
    void check_values();
    void write(std::string& out) const;
    void write_includes(std::string& out) const;
    void write_initialize(std::string& out) const;
    void write_window(std::string& out) const;
    // The derived class (stage B): a Window subclass for a form root, a
    // subclass of the root's type otherwise.
    void write_derived_window(std::string& out) const;
    void write_derived_control(std::string& out) const;
    // The derived class of a control root whose type is final: a class
    // that holds the root as a member instead of deriving from it.
    void write_composed_control(std::string& out) const;
    // The window's title and client size, as static constants.
    void write_window_constants(std::string& out) const;
    // Makes every object in document order, adding each control to its
    // parent, then defines the spans. A composite whose child bindings name
    // converters is made with them, each the member of that name under
    // `sources` (`owner.`, `model.`).
    void write_objects(std::string& out, ObjectAccess access, const std::string& sources) const;
    // The same, each stable ID under the scope the generated code names
    // `id_scope` (initialize_component's parameter); none when it is empty.
    void write_objects(std::string& out, ObjectAccess access, std::string_view id_scope,
                       const std::string& sources) const;
    // The pairs, runs and lead scopes (gui-study items 18 to 20).
    void write_operators(std::string& out, ObjectAccess access) const;
    // Sets or binds each property in document order, reading the sources
    // through `sources` (`owner.`, `model.`, `model_.`).
    void write_values(std::string& out, ObjectAccess access, const std::string& sources) const;
    // One bound property's binding call, at its place among the properties.
    void write_binding(std::string& out, const FormProperty& property, const std::string& property_name,
                       ObjectAccess access, const std::string& sources) const;
    // The object at `index` as an lvalue expression (`(*made.f)`), as a call's
    // argument (`*made.f`), and as its pointer.
    [[nodiscard]] std::string object_reference(std::size_t index, ObjectAccess access) const;
    [[nodiscard]] std::string object_argument(std::size_t index, ObjectAccess access) const;
    [[nodiscard]] std::string object_pointer(std::size_t index, ObjectAccess access) const;
    // Whether any property is bound.
    [[nodiscard]] bool binds() const noexcept;
    // The build toggle's registration (options_.export_document): the
    // document's bytes and each bound source, registered for `root` (an
    // expression giving the root control), the sources read through
    // `sources` (`owner.`, `model.`, `model_.`). Nothing when off.
    void write_export(std::string& out, const std::string& root, const std::string& sources) const;
    // The accept and cancel buttons' stable IDs a form root names.
    [[nodiscard]] std::string window_button(std::string_view property_name) const;
    // The member that holds the object at `index`.
    [[nodiscard]] const std::string& member(std::size_t index) const { return members_[index]; }
    [[nodiscard]] const FormSchemaType& type_of(std::size_t index) const {
        return schema_.types[model_.objects[index].schema_type];
    }
    void report(SourcePosition position, const std::string& rule, const std::string& property, std::string detail);

    const theme_language::ThemeSource& source_;
    const FormSchema& schema_;
    const FormModel& model_;
    const FormGeneratorOptions& options_;
    theme_language::ThemeDiagnosticList& diagnostics_;
    // Whether the root is the reserved form type.
    bool form_root_{};
    // Whether a derived class composes its control root, whose type is
    // final, instead of deriving from it.
    bool composed_{};
    // The member name of each object, at its FormModel::objects index
    // (empty for a form root).
    std::vector<std::string> members_{};
    // Each property's value as C++, at its FormModel::properties index.
    std::vector<std::string> values_{};
    // The index of the root control's object.
    std::size_t root_object_{};
    bool refused_{};
};

FormGenerator::FormGenerator(const theme_language::ThemeSource& source, const FormSchema& schema,
                             const FormModel& model, const FormGeneratorOptions& options,
                             theme_language::ThemeDiagnosticList& diagnostics) noexcept
    : source_(source), schema_(schema), model_(model), options_(options), diagnostics_(diagnostics) {}

bool FormGenerator::run(std::string& scratch) {
    form_root_ = type_of(0U).name == form_root_type_name;
    composed_ = options_.derived && !form_root_ && type_of(0U).final_type;
    check_objects();
    check_values();
    if (options_.derived && options_.model_type.empty() && binds()) {
        report(model_.objects[0].position, model_.objects[0].stable_id, {},
               "the form binds: a derived class needs its model type (gui_forms_add_form MODEL)");
    }
    if (refused_) {
        return false;
    }
    write(scratch);
    return true;
}

// The most base classes check_objects walks above a derived class's base: a
// bound on a table the generator wrote, never reached by GUI.Forms' classes.
constexpr std::size_t maximum_base_depth = 64U;

// The class `name` of form_base_classes, or null.
const FormBaseClass* base_class_named(const std::string_view name) noexcept {
    for (const FormBaseClass& candidate : form_base_classes) {
        if (candidate.name == name) {
            return &candidate;
        }
    }
    return nullptr;
}

// Whether `member` is a public member of the class `name` or of one of its
// bases (form_base_members.hpp), `depth` classes above the derived class.
bool base_declares(const std::string_view name, const std::string_view member, const std::size_t depth) noexcept {
    const FormBaseClass* const found = base_class_named(name);
    if (found == nullptr || depth > maximum_base_depth) {
        return false;
    }
    const bool own = std::binary_search((*found).members.begin(), (*found).members.end(), member);
    if (own) {
        return true;
    }
    for (const std::string_view base : (*found).bases) {
        if (base_declares(base, member, depth + 1U)) {
            return true;
        }
    }
    return false;
}

void FormGenerator::check_objects() {
    members_.assign(model_.objects.size(), std::string{});
    // The class a derived class derives from (gui_forms::Window for a form
    // root, the root's type otherwise; a composed class derives from
    // nothing): a member spelling one of its public members would hide it
    // (E812).
    std::string derived_base{};
    if (options_.derived && form_root_) {
        derived_base = "Window";
    } else if (options_.derived && !composed_) {
        constexpr std::string_view qualifier = "gui_forms::";
        const std::string& written = type_of(0U).cpp_type;
        derived_base = written.starts_with(qualifier) ? written.substr(qualifier.size()) : written;
    }
    // The member spelling each object took, to find two IDs that spell one
    // name (settings.ok and settings-ok).
    std::unordered_map<std::string, std::size_t> taken{};
    taken.reserve(model_.objects.size());
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        const FormObject& object = model_.objects[index];
        if (index == 0U && form_root_) {
            continue;
        }
        const FormSchemaType& type = type_of(index);
        if (!form_qualified_name(type.cpp_type) || type.header.empty()) {
            report(object.position, object.stable_id, {}, type.name + " has no C++ spelling for the generator");
        }
        std::string name = form_member_name(object.stable_id);
        if (name.empty()) {
            report(object.position, object.stable_id, {},
                   "the stable ID does not spell a C++ member (it starts with a digit, holds a reserved double underscore "
                   "or is a keyword)");
            continue;
        }
        const bool window_root = name == "root" && form_root_ && options_.derived;
        if (is_generated_member(name) || window_root || name == options_.class_name) {
            report(object.position, object.stable_id, {},
                   "the member " + name + " is one the generated class declares itself");
            continue;
        }
        if (!derived_base.empty() && base_declares(derived_base, name, 0U)) {
            report(object.position, object.stable_id, {},
                   "the member " + name + " hides " + derived_base + "::" + name);
            continue;
        }
        const std::pair<std::unordered_map<std::string, std::size_t>::iterator, bool> inserted =
            taken.emplace(name, index);
        if (!inserted.second) {
            const std::string& other = model_.objects[(*inserted.first).second].stable_id;
            report(object.position, object.stable_id, {}, "the member " + name + " is also " + other + "'s");
            continue;
        }
        members_[index] = std::move(name);
    }
    if (form_root_) {
        // The model admits exactly one control among the form's children.
        for (const ObjectIndex child : model_.objects[0].children) {
            if (type_of(child.value).holds_children) {
                root_object_ = child.value;
            }
        }
    } else {
        root_object_ = 0U;
        if (!type_of(0U).holds_children) {
            report(model_.objects[0].position, model_.objects[0].stable_id, {}, "the root is not a control");
        }
    }
}

void FormGenerator::check_values() {
    values_.assign(model_.properties.size(), std::string{});
    for (std::size_t index = 0U; index < model_.properties.size(); ++index) {
        const FormProperty& property = model_.properties[index];
        // A form root's properties are the window's, written apart.
        if (property.object.value == 0U && form_root_) {
            continue;
        }
        const FormObject& object = model_.objects[property.object.value];
        const PropertyDescriptor& descriptor = form_property_descriptor(schema_, model_, property);
        if (property.binding) {
            const std::string& bound_source = (*property.binding).source;
            if (!form_identifier(bound_source)) {
                report(property.position, object.stable_id, descriptor.name,
                       "the binding's source " + bound_source + " is a reserved spelling");
            }
            const std::string& converter = (*property.binding).converter;
            if (!converter.empty() && !form_identifier(converter)) {
                report(property.position, object.stable_id, descriptor.name,
                       "the binding's converter " + converter + " is a reserved spelling");
            }
            continue;
        }
        // An image property holds its resource's name: the generated code
        // resolves it when the object is made, throwing for a name no
        // resource holds (form_binding.hpp, form_image_resource).
        const std::string* const image_name = std::get_if<std::string>(&property.value);
        if (descriptor.kind == BindingValueKind::image && image_name != nullptr) {
            values_[index] = "gui_forms::form_image_resource(" + string_literal(*image_name) + ")";
            continue;
        }
        std::optional<std::string> literal = value_literal(property.value);
        if (!literal) {
            report(property.position, object.stable_id, descriptor.name, "the value's kind has no C++ spelling");
            continue;
        }
        values_[index] = std::move(*literal);
    }
}

void FormGenerator::write(std::string& out) const {
    out += "// Generated by the GUI.Forms form compiler from " + options_.source_name + ".\n";
    out += "// Do not edit: change the form document and generate it again.\n\n";
    out += "#pragma once\n\n";
    write_includes(out);
    if (!options_.namespace_name.empty()) {
        out += "namespace " + options_.namespace_name + " {\n\n";
    }
    if (options_.derived) {
        if (form_root_) {
            write_derived_window(out);
        } else if (composed_) {
            write_composed_control(out);
        } else {
            write_derived_control(out);
        }
        if (!options_.namespace_name.empty()) {
            out += "\n} // namespace " + options_.namespace_name + "\n";
        }
        return;
    }

    const std::string& name = options_.class_name;
    out += "// The objects " + options_.source_name + " describes, for an owner of type Owner whose\n";
    out += "// members are the sources the document binds; each bound control keeps its binding,\n";
    out += "// so those sources must outlive the form's controls.\n";
    out += "template <typename Owner>\n";
    out += "class " + name + " final {\n";
    out += "public:\n";
    out += "    // The document's objects, in document order.\n";
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        if (index == 0U && form_root_) {
            continue;
        }
        out += "    std::shared_ptr<" + type_of(index).cpp_type + "> " + member(index) + "{};\n";
    }
    out += '\n';
    if (form_root_) {
        write_window(out);
    }
    write_initialize(out);
    out += "    // The root control: the one a window shows.\n";
    out += "    [[nodiscard]] gui_forms::Control::Ptr root_control() const {\n";
    out += "        const gui_forms::Control::Ptr root = " + member(root_object_) + ";\n";
    out += "        return root;\n";
    out += "    }\n\n";
    out += "};\n";
    if (!options_.namespace_name.empty()) {
        out += "\n} // namespace " + options_.namespace_name + "\n";
    }
}

void FormGenerator::write_includes(std::string& out) const {
    std::set<std::string> headers{};
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        if (index == 0U && form_root_) {
            continue;
        }
        headers.insert(type_of(index).header);
    }
    if (options_.derived && form_root_) {
        headers.insert("gui_forms/application/application.hpp");
    }
    if (!options_.model_header.empty()) {
        headers.insert(options_.model_header);
    }
    if (options_.export_document) {
        headers.insert("gui_forms/binding/form_document_export/form_document_export.hpp");
    }
    headers.insert("gui_forms/binding/value/binding_value.hpp");
    headers.insert("gui_forms/control.hpp");
    // A composite made with converters (FormConverters).
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        if (!type_of(index).composite_converters.empty()) {
            headers.insert("gui_forms/binding/form_binding/form_binding.hpp");
        }
    }
    for (const FormProperty& property : model_.properties) {
        if (property.binding) {
            headers.insert("gui_forms/binding/form_binding/form_binding.hpp");
            continue;
        }
        if (form_property_descriptor(schema_, model_, property).kind == BindingValueKind::image) {
            headers.insert("gui_forms/binding/form_binding/form_binding.hpp");
        }
        if (property.object.value == 0U && form_root_) {
            continue;
        }
        if (form_property_descriptor(schema_, model_, property).assignable_member) {
            headers.insert("gui_forms/binding/property_cell_entry/property_cell_entry.hpp");
        }
    }
    if (form_root_) {
        headers.insert("gui_forms/window.hpp");
    }
    if (!model_.spans.empty()) {
        headers.insert("gui_forms/layout/grid_span/grid_span.hpp");
    }
    if (!model_.geometry.empty()) {
        headers.insert("gui_forms/layout/geometry/geometry.hpp");
    }
    if (!model_.pairs.empty() || !model_.runs.empty()) {
        headers.insert("gui_forms/controls/container_control.hpp");
        headers.insert("gui_forms/controls/layout_operators.hpp");
        headers.insert("gui_forms/allocation/library_memory/library_memory.hpp");
    }
    for (const std::string& header : headers) {
        out += "#include \"" + header + "\"\n";
    }
    out += "\n#include <cstdint>\n#include <limits>\n#include <memory>\n#include <optional>\n";
    if (!model_.spans.empty() || !model_.geometry.empty()) {
        out += "#include <stdexcept>\n";
    }
    out += "#include <string>\n#include <string_view>\n#include <utility>\n#include <vector>\n\n";
}

std::string FormGenerator::window_button(std::string_view property_name) const {
    for (const FormProperty& property : model_.properties) {
        if (property.object.value != 0U) {
            continue;
        }
        if (type_of(0U).properties[property.schema_property].name != property_name) {
            continue;
        }
        const std::string button = std::get<std::string>(property.value);
        return button;
    }
    return {};
}

void FormGenerator::write_window_constants(std::string& out) const {
    std::string title{};
    std::optional<Size> client_size{};
    bool to_content = false;
    for (const FormProperty& property : model_.properties) {
        if (property.object.value != 0U) {
            continue;
        }
        const std::string& property_name = type_of(0U).properties[property.schema_property].name;
        if (property_name == "text") {
            title = std::get<std::string>(property.value);
        } else if (property_name == "client_size" && form_client_size_is_content(property.value)) {
            to_content = true;
        } else if (property_name == "client_size") {
            client_size = std::get<Size>(property.value);
        }
    }
    out += "    // The window the form describes.\n";
    out += "    static constexpr std::string_view window_title = " + string_literal(title) + ";\n";
    out += "    static constexpr std::optional<gui_forms::Size> window_client_size";
    if (client_size) {
        const BindingValue size_value{*client_size};
        out += " = " + *value_literal(size_value) + ";\n";
    } else {
        out += "{};\n";
    }
    // client-size="content": the window sizes itself to its root
    // (Window::size_client_to_content) before a host attaches.
    out += "    static constexpr bool window_sizes_to_content = ";
    out += to_content ? "true;\n\n" : "false;\n\n";
}

void FormGenerator::write_window(std::string& out) const {
    const std::string accept = window_button("accept_button");
    const std::string cancel = window_button("cancel_button");
    write_window_constants(out);
    out += "    // Gives `window` the form's accept and cancel buttons, those the document names.\n";
    out += "    void attach_buttons(gui_forms::Window& window) const {\n";
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        const std::string& stable_id = model_.objects[index].stable_id;
        if (stable_id == accept) {
            out += "        window.set_accept_button(" + member(index) + ");\n";
        }
        if (stable_id == cancel) {
            out += "        window.set_cancel_button(" + member(index) + ");\n";
        }
    }
    if (accept.empty() && cancel.empty()) {
        out += "        static_cast<void>(window);\n";
    }
    out += "    }\n\n";
}

void FormGenerator::write_initialize(std::string& out) const {
    const std::string& name = options_.class_name;
    out += "    // Makes every object in document order, adding each control to its parent as\n";
    out += "    // it is made, then sets or binds each property in document order, a bound one\n";
    out += "    // taking its source's value and subscribing in one step. Throws what the\n";
    out += "    // objects and bindings throw, leaving this form as it was.\n";
    out += "    void initialize_component(Owner& owner) { initialize_component(owner, std::string_view{}); }\n\n";
    out += "    // The same, each object's stable ID under `id_scope` (gui_forms::scoped_stable_id:\n";
    out += "    // `<id_scope>.<id>`, or the document's ID when the scope is empty), so that one\n";
    out += "    // document can be instantiated more than once in a window. Throws\n";
    out += "    // std::invalid_argument when a scoped ID is not a valid stable ID.\n";
    out += "    void initialize_component(Owner& owner, std::string_view id_scope) {\n";
    out += "        " + name + " made{};\n";
    write_objects(out, ObjectAccess::through_made, "id_scope", "owner.");
    write_values(out, ObjectAccess::through_made, "owner.");
    if (!binds()) {
        out += "        static_cast<void>(owner);\n";
    }
    out += "        *this = std::move(made);\n";
    write_export(out, "root_control()", "owner.");
    out += "    }\n\n";
}

std::string FormGenerator::object_reference(std::size_t index, ObjectAccess access) const {
    // A derived control is its document's root (a composed one holds it).
    if (index == 0U && options_.derived && !form_root_ && !composed_) {
        return "(*this)";
    }
    const std::string reference = "(*" + object_pointer(index, access) + ")";
    return reference;
}

std::string FormGenerator::object_argument(std::size_t index, ObjectAccess access) const {
    if (index == 0U && options_.derived && !form_root_ && !composed_) {
        return "*this";
    }
    const std::string argument = "*" + object_pointer(index, access);
    return argument;
}

std::string FormGenerator::object_pointer(std::size_t index, ObjectAccess access) const {
    if (access == ObjectAccess::through_made) {
        const std::string pointer = "made." + member(index);
        return pointer;
    }
    return member(index);
}

bool FormGenerator::binds() const noexcept {
    for (const FormProperty& property : model_.properties) {
        if (property.binding) {
            return true;
        }
    }
    // A composite's converters are members of the owner, as a binding's
    // sources are.
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        if (!type_of(index).composite_converters.empty()) {
            return true;
        }
    }
    return false;
}

void FormGenerator::write_objects(std::string& out, ObjectAccess access, const std::string& sources) const {
    write_objects(out, access, std::string_view{}, sources);
}

void FormGenerator::write_objects(std::string& out, ObjectAccess access, const std::string_view id_scope,
                                  const std::string& sources) const {
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        // A form root is the window; a derived control's root is the class,
        // unless the class composes it.
        if (index == 0U && (form_root_ || (options_.derived && !composed_))) {
            continue;
        }
        const FormObject& object = model_.objects[index];
        const FormSchemaType& type = type_of(index);
        const std::string pointer = object_pointer(index, access);
        const std::string stable_id = id_scope.empty()
            ? "gui_forms::StableId(" + string_literal(object.stable_id) + ")"
            : "gui_forms::scoped_stable_id(" + std::string(id_scope) + ", " + string_literal(object.stable_id) + ")";
        if (type.holds_children && !type.composite_converters.empty()) {
            // The converters exist before the composite makes its children.
            out += "        {\n";
            out += "            gui_forms::FormConverters converters{};\n";
            for (const std::string& converter : type.composite_converters) {
                out += "            converters.add(" + string_literal(converter) + ", " + sources + converter + ");\n";
            }
            out += "            " + pointer + " = gui_forms::make_control<" + type.cpp_type + ">(" + stable_id +
                   ", converters);\n";
            out += "        }\n";
        } else if (type.holds_children) {
            out += "        " + pointer + " = gui_forms::make_control<" + type.cpp_type + ">(" + stable_id + ");\n";
        } else {
            out += "        " + pointer + " = gui_forms::detail::make_library_shared<" + type.cpp_type + ">();\n";
        }
        if (!object.parent) {
            continue;
        }
        const std::size_t parent = (*object.parent).value;
        // A component is the form's, not its parent's; a form root's
        // control is the window's.
        if (!type.holds_children || (parent == 0U && form_root_)) {
            continue;
        }
        // A composite parent takes its document children into its slot.
        if (type_of(parent).child_placement == FormChildPlacement::slot) {
            out += "        (*" + object_reference(parent, access) + ".slot()).add_child(" + pointer + ");\n";
            continue;
        }
        // A TabControl makes a TabPage child a page (FormSchemaType::adopt_method).
        const FormSchemaType& parent_type = type_of(parent);
        if (!parent_type.adopted_type.empty() && parent_type.adopted_type == type.cpp_type) {
            out += "        " + object_reference(parent, access) + "." + parent_type.adopt_method + "(" + pointer + ");\n";
            continue;
        }
        out += "        " + object_reference(parent, access) + ".add_child(" + pointer + ");\n";
    }
    // Spans before any placement (study 10.9).
    for (const FormSpan& span : model_.spans) {
        const GridSpan& value = span.span;
        out += "        if (" + object_reference(span.owner.value, access) + ".define_span(gui_forms::GridSpan{" +
               string_literal(value.name) + ", gui_forms::GridCell{" + std::to_string(value.anchor.row) + "U, " +
               std::to_string(value.anchor.column) + "U}, " + std::to_string(value.rows) + "U, " +
               std::to_string(value.columns) + "U}) != gui_forms::GridSpanOutcome::applied) {\n";
        out += "            throw std::invalid_argument(\"the form's span is refused\");\n";
        out += "        }\n";
    }
    // Geometry with the spans: a well's area names one (layout study 9.5).
    for (const FormGeometry& geometry : model_.geometry) {
        out += geometry_statements(geometry.declaration, object_reference(geometry.owner.value, access));
    }
    write_operators(out, access);
}

void FormGenerator::write_operators(std::string& out, ObjectAccess access) const {
    // The operators, after the children they relate (gui-study items 18 to
    // 20): records on their containers, no member and no node of their own.
    for (const FormPair& pair : model_.pairs) {
        out += "        " + object_reference(pair.container.value, access) + ".pair_children(" +
               object_pointer(pair.lead.value, access) + ", " + object_pointer(pair.subject.value, access) + ");\n";
    }
    constexpr stx::Array<std::string_view, 5> distributions{{"left", "center", "right", "justify", "equispaced"}};
    for (const FormRun& run : model_.runs) {
        const std::string axis = run.axis == RunAxis::row ? "row" : "column";
        const std::string distribute(identifier_at(distributions, static_cast<std::size_t>(run.distribute)));
        out += "        " + object_reference(run.container.value, access) + ".run_children(gui_forms::RunAxis::" +
               axis + ", gui_forms::RunDistribution::" + distribute + ", {";
        for (std::size_t index = 0U; index < run.members.size(); ++index) {
            const FormRunMember& member = run.members[index];
            out += index == 0U ? "" : ", ";
            out += "gui_forms::RunMember{" + object_pointer(member.first.value, access) + ", " +
                   object_pointer(member.last.value, access) + "}";
        }
        out += "});\n";
    }
    // Each lead scope's containers share one lead column: the containers
    // of pairs whose nearest scope (the container itself or an ancestor
    // writing lead-scope="yes") is that object.
    std::vector<std::size_t> scopes{};
    std::vector<std::vector<std::size_t>> shared{};
    for (const FormPair& pair : model_.pairs) {
        const std::size_t container = pair.container.value;
        std::optional<std::size_t> scope{};
        for (std::optional<ObjectIndex> at = ObjectIndex{static_cast<std::uint32_t>(container)};
             at.has_value() && !scope.has_value(); at = model_.objects[(*at).value].parent) {
            if (model_.objects[(*at).value].lead_scope) {
                scope = static_cast<std::size_t>((*at).value);
            }
        }
        if (!scope.has_value()) {
            continue;
        }
        const std::vector<std::size_t>::const_iterator found = std::find(scopes.begin(), scopes.end(), *scope);
        const std::size_t slot = static_cast<std::size_t>(found - scopes.begin());
        if (found == scopes.end()) {
            scopes.push_back(*scope);
            shared.emplace_back();
        }
        std::vector<std::size_t>& containers = shared[slot];
        if (std::find(containers.begin(), containers.end(), container) == containers.end()) {
            containers.push_back(container);
        }
    }
    for (const std::vector<std::size_t>& containers : shared) {
        out += "        {\n";
        out += "            const std::shared_ptr<gui_forms::LeadColumn> lead_column =\n";
        out += "                gui_forms::detail::make_library_shared<gui_forms::LeadColumn>();\n";
        for (const std::size_t container : containers) {
            out += "            " + object_reference(container, access) + ".share_lead_column(lead_column);\n";
        }
        out += "        }\n";
    }
}

void FormGenerator::write_values(std::string& out, ObjectAccess access, const std::string& sources) const {
    for (std::size_t index = 0U; index < model_.properties.size(); ++index) {
        const FormProperty& property = model_.properties[index];
        if (property.object.value == 0U && form_root_) {
            continue;
        }
        const PropertyDescriptor& descriptor = form_property_descriptor(schema_, model_, property);
        const std::string& property_name = descriptor.name;
        const std::string object = object_reference(property.object.value, access);
        const std::string value = "gui_forms::BindingValue{" + values_[index] + "}";
        if (property.provider == FormPropertyProvider::parent_type) {
            // The parent's child view, subscripted by the child, where the
            // property is one (CLOSURE P-6); by name otherwise.
            const std::string argument = object_argument(property.object.value, access);
            const std::size_t parent = (*model_.objects[property.object.value].parent).value;
            const std::string parent_object = object_reference(parent, access);
            if (descriptor.assignable_member) {
                const std::string view = parent_object + "." + property_name;
                out += "        " + view + "[" + argument + "] = gui_forms::assigned_property_value<decltype(" +
                       view + ")>(" + value + ");\n";
                continue;
            }
            out += "        " + parent_object + ".set_child_property_value(" + argument + ", \"" +
                   property_name + "\", " + value + ");\n";
            continue;
        }
        if (property.binding) {
            write_binding(out, property, property_name, access, sources);
            continue;
        }
        // A property on a capability is assigned through its cell or view,
        // so its hooks run as for any write (CLOSURE P-6); one not yet
        // migrated is written by name.
        if (descriptor.assignable_member) {
            const std::string cell = object + "." + property_name;
            out += "        " + cell + " = gui_forms::assigned_property_value<decltype(" + cell + ")>(" + value +
                   ");\n";
            continue;
        }
        out += "        " + object + ".set_property_value(\"" + property_name + "\", " + value + ");\n";
    }
}

void FormGenerator::write_binding(std::string& out, const FormProperty& property, const std::string& property_name,
                                  ObjectAccess access, const std::string& sources) const {
    const FormBinding& binding = *property.binding;
    const std::string object = object_reference(property.object.value, access);
    const std::string argument = object_argument(property.object.value, access);
    const std::string source = sources + binding.source;
    const FormSchemaType& type = type_of(property.object.value);
    const PropertyDescriptor& descriptor = form_property_descriptor(schema_, model_, property);
    const std::string direction = binding.direction == PropertyBindingDirection::two_way
        ? "gui_forms::PropertyBindingDirection::two_way"
        : "gui_forms::PropertyBindingDirection::one_way";
    if (type.bind_command != nullptr && property_name == form_command_slot_name) {
        out += "        " + object + ".bind(" + source + ");\n";
        return;
    }
    // A composite's command property: the generated class's own binder.
    if (form_named_command(type, property_name)) {
        out += "        " + object + ".bind_command(" + string_literal(property_name) + ", &" + source + ");\n";
        return;
    }
    if (!binding.field.empty()) {
        const std::string trigger = binding.trigger == FormUpdateTrigger::on_change
            ? "gui_forms::FormUpdateTrigger::on_change"
            : "gui_forms::FormUpdateTrigger::on_validate";
        // A named converter is the owner's member of that name (FormConverter).
        const std::string converter = binding.converter.empty() ? std::string{} : ", " + sources + binding.converter;
        out += "        gui_forms::bind_form_field(" + argument + ", \"" + property_name + "\", " + source +
               ", std::string(" + string_literal(binding.field) + "), " + direction + ", " + trigger + converter +
               ");\n";
        return;
    }
    // The model admits a Value source for these three kinds only.
    std::string kind = "gui_forms::BindingValueKind::number";
    if (descriptor.kind == BindingValueKind::boolean) {
        kind = "gui_forms::BindingValueKind::boolean";
    }
    if (descriptor.kind == BindingValueKind::signed_integer) {
        kind = "gui_forms::BindingValueKind::signed_integer";
    }
    out += "        gui_forms::bind_form_value<" + kind + ">(" + argument + ", \"" + property_name + "\", " + source +
           ", " + direction + ");\n";
}

void FormGenerator::write_export(std::string& out, const std::string& root, const std::string& sources) const {
    if (!options_.export_document) {
        return;
    }
    out += "        // GUI_FORMS_FORM_EXPORT: the document and the members it binds, for the\n";
    out += "        // automation's forms tools.\n";
    // The bytes as numbers (a literal this long would pass compilers' string
    // limits), twenty to a line.
    out += "        static constexpr char gui_forms_document[] = {";
    const std::string_view text = source_.text;
    for (std::size_t index = 0U; index < text.size(); ++index) {
        out += index % 20U == 0U ? "\n            " : " ";
        const std::uint32_t byte = static_cast<unsigned char>(text[index]);
        out += byte < 0x80U ? std::to_string(byte) : "static_cast<char>(" + std::to_string(byte) + ")";
        out += ',';
    }
    if (text.empty()) {
        out += "0";
    }
    out += "};\n";
    stx::Vector<std::string> named{};
    std::string listed{};
    for (const FormProperty& property : model_.properties) {
        if (!property.binding) {
            continue;
        }
        const FormBinding& binding = *property.binding;
        if (named.contains(binding.source)) {
            continue;
        }
        named.append_or_throw(binding.source);
        // A field binding's source is the program's shared BindingSource.
        const std::string expression = binding.field.empty() ? sources + binding.source : "*" + sources + binding.source;
        listed += "            gui_forms::form_document_source(" + string_literal(binding.source) + ", " +
                  std::to_string(binding.source.size()) + "U, " + expression + "),\n";
    }
    const std::string file = options_.source_name;
    if (named.empty()) {
        out += "        static_cast<void>(gui_forms::register_form_document(" + root + ", " + string_literal(file) +
               ", " + std::to_string(file.size()) + "U, gui_forms_document, " + std::to_string(text.size()) +
               "U, nullptr, 0U));\n";
        return;
    }
    out += "        const gui_forms::FormDocumentSource gui_forms_sources[] = {\n" + listed + "        };\n";
    out += "        static_cast<void>(gui_forms::register_form_document(" + root + ", " + string_literal(file) + ", " +
           std::to_string(file.size()) + "U, gui_forms_document, " + std::to_string(text.size()) +
           "U, gui_forms_sources, " + std::to_string(named.size()) + "U));\n";
}

void FormGenerator::write_derived_window(std::string& out) const {
    const std::string& name = options_.class_name;
    const bool bound = binds();
    const std::string& model = options_.model_type;
    // The model parameter, with a leading ", " where it follows another.
    const std::string model_parameter = bound ? model + "& model" : std::string{};
    const std::string model_after = bound ? ", " + model_parameter : std::string{};
    const std::string model_argument = bound ? ", model" : std::string{};
    const std::string& root = member(root_object_);
    std::string client_size = "gui_forms::Size{}";
    for (const FormProperty& property : model_.properties) {
        if (property.object.value != 0U) {
            continue;
        }
        if (type_of(0U).properties[property.schema_property].name != "client_size") {
            continue;
        }
        // `content` is sized in initialize, once the window holds its root.
        if (form_client_size_is_content(property.value)) {
            continue;
        }
        client_size = *value_literal(property.value);
    }
    out += "// The window " + options_.source_name + " describes (stage B): its objects are members,\n";
    out += "// made in document order before the window, then each property is set or bound in\n";
    out += "// document order";
    if (bound) {
        out += ", reading the model's members as sources. Each bound control keeps its\n";
        out += "// binding, so the model must outlive the window: declare it first";
    }
    out += ". A throw leaves no window.\n";
    out += "class " + name + " final : public gui_forms::Window {\n";
    out += "public:\n";
    out += "    // The document's objects, in document order.\n";
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        out += "    const std::shared_ptr<" + type_of(index).cpp_type + "> " + member(index) + ";\n";
    }
    out += '\n';
    write_window_constants(out);
    out += "    // A window of the current application (a test window without one).\n";
    out += "    " + std::string(bound ? "explicit " : "") + name + "(" + model_parameter + ") : " + name +
           "(make_objects(" + std::string(bound ? "model" : "") + ")" + model_argument + ") {}\n";
    out += "    // A window of `application`.\n";
    out += "    " + std::string(bound ? "" : "explicit ") + name + "(gui_forms::Application& application" +
           model_after + ") : " + name + "(application, make_objects(" + std::string(bound ? "model" : "") + ")" +
           model_argument + ") {}\n\n";
    out += "private:\n";
    out += "    // The objects, made before the window that shows their root.\n";
    out += "    struct Objects final {\n";
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        out += "        std::shared_ptr<" + type_of(index).cpp_type + "> " + member(index) + "{};\n";
    }
    out += "    };\n\n";
    // The objects are made first: the model is named only when making them
    // reads it (a composite's converters come from FormConverters, not the
    // model), so a form whose objects take nothing from it compiles under
    // -Wunused-parameter.
    std::string made{};
    write_objects(made, ObjectAccess::through_made, "model.");
    const bool reads_model = bound && made.find("model.") != std::string::npos;
    const std::string made_parameter = bound ? (reads_model ? model_parameter : model + "&") : std::string{};
    out += "    [[nodiscard]] static Objects make_objects(" + made_parameter + ") {\n";
    out += "        Objects made{};\n";
    out += made;
    out += "        return made;\n";
    out += "    }\n\n";
    std::string members{};
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        members += ", " + member(index) + "(std::move(objects." + member(index) + "))";
    }
    // Explicit: without a model it takes one argument (STXC E5).
    out += "    explicit " + name + "(Objects objects" + model_after + ")\n";
    out += "        : gui_forms::Window(objects." + root + ", " + client_size + ")" + members + " {\n";
    out += "        initialize(" + std::string(bound ? "model" : "") + ");\n";
    out += "    }\n\n";
    out += "    " + name + "(gui_forms::Application& application, Objects objects" + model_after + ")\n";
    out += "        : gui_forms::Window(application, objects." + root + ", " + client_size + ")" + members + " {\n";
    out += "        initialize(" + std::string(bound ? "model" : "") + ");\n";
    out += "    }\n\n";
    out += "    // Sets or binds each property in document order, then gives the window its\n";
    out += "    // accept and cancel buttons.\n";
    out += "    void initialize(" + model_parameter + ") {\n";
    write_values(out, ObjectAccess::as_members, "model.");
    const std::string accept = window_button("accept_button");
    const std::string cancel = window_button("cancel_button");
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        const std::string& stable_id = model_.objects[index].stable_id;
        if (stable_id == accept) {
            out += "        set_accept_button(" + member(index) + ");\n";
        }
        if (stable_id == cancel) {
            out += "        set_cancel_button(" + member(index) + ");\n";
        }
    }
    write_export(out, "root()", "model.");
    out += "        if constexpr (window_sizes_to_content) {\n";
    out += "            static_cast<void>(size_client_to_content());\n";
    out += "        }\n";
    out += "    }\n";
    out += "};\n";
}

void FormGenerator::write_derived_control(std::string& out) const {
    const std::string& name = options_.class_name;
    const bool bound = binds();
    const std::string& model = options_.model_type;
    const std::string& base = type_of(0U).cpp_type;
    out += "// The control " + options_.source_name + " describes (stage B): a " + base + " that\n";
    out += "// makes the document's other objects, its members, once it has an owner (make_control),\n";
    out += "// then sets or binds each property in document order";
    if (bound) {
        out += ", reading the model's members\n";
        out += "// as sources. Each bound control keeps its binding, so the model must outlive the\n";
        out += "// control: declare it first";
    }
    out += ". A throw leaves no control.\n";
    out += "class " + name + " final : public " + base + " {\n";
    out += "public:\n";
    out += "    static constexpr bool initialize_tree_after_construction = true;\n\n";
    out += "    // The document's objects other than the root, in document order.\n";
    for (std::size_t index = 1U; index < model_.objects.size(); ++index) {
        out += "    std::shared_ptr<" + type_of(index).cpp_type + "> " + member(index) + "{};\n";
    }
    out += '\n';
    if (bound) {
        out += "    " + name + "(gui_forms::StableId stable_id, " + model + "& model)\n";
        out += "        : " + base + "(std::move(stable_id)), model_(model) {}\n\n";
    } else {
        out += "    explicit " + name + "(gui_forms::StableId stable_id) : " + base + "(std::move(stable_id)) {}\n\n";
    }
    out += "    // The control, with the document's stable ID.\n";
    out += "    [[nodiscard]] static std::shared_ptr<" + name + "> make(" + (bound ? model + "& model" : "") + ") {\n";
    out += "        std::shared_ptr<" + name + "> made = gui_forms::make_control<" + name +
           ">(gui_forms::StableId(" + string_literal(model_.objects[0].stable_id) + ")" + (bound ? ", model" : "") +
           ");\n";
    out += "        return made;\n";
    out += "    }\n\n";
    out += "    // make_control's step once the control has an owner: the base's own step\n";
    out += "    // first, when its type has one.\n";
    out += "    void initialize_control_tree() {\n";
    out += "        initialize_base_tree<" + base + ">(*this);\n";
    write_objects(out, ObjectAccess::as_members, "model_.");
    write_values(out, ObjectAccess::as_members, "model_.");
    write_export(out, "gui_forms::Control::shared_from_this()", "model_.");
    out += "    }\n\n";
    out += "private:\n";
    out += "    // A template so that a base without the step names no member it lacks:\n";
    out += "    // the discarded branch is not instantiated.\n";
    out += "    template <typename Base>\n";
    out += "    static void initialize_base_tree(Base& control) {\n";
    out += "        if constexpr (Base::initialize_tree_after_construction) {\n";
    out += "            control.Base::initialize_control_tree();\n";
    out += "        }\n";
    out += "    }\n";
    if (bound) {
        out += "\n";
        out += "    // The bindings' sources; it outlives the control.\n";
        out += "    " + model + "& model_;\n";
    }
    out += "};\n";
}

void FormGenerator::write_composed_control(std::string& out) const {
    const std::string& name = options_.class_name;
    const bool bound = binds();
    const std::string& model = options_.model_type;
    const std::string& base = type_of(0U).cpp_type;
    const std::string& root = member(0U);
    out += "// The control " + options_.source_name + " describes (stage B), composed: its root's type,\n";
    out += "// " + base + ", is final, so the class holds the root as its member " + root + "\n";
    out += "// instead of deriving from it. make() makes the root, then the document's other objects\n";
    out += "// in document order, each control added to its parent, then sets or binds each property\n";
    out += "// in document order";
    if (bound) {
        out += ", reading the model's members as sources. Each bound control keeps\n";
        out += "// its binding, so the model must outlive the controls: declare it first";
    }
    out += ". A throw leaves nothing made.\n";
    out += "class " + name + " final {\n";
    out += "public:\n";
    out += "    // The document's root, then its other objects, in document order. The root is\n";
    out += "    // the control a window shows or a parent adds; the tree owns the controls with\n";
    out += "    // this class.\n";
    for (std::size_t index = 0U; index < model_.objects.size(); ++index) {
        out += "    std::shared_ptr<" + type_of(index).cpp_type + "> " + member(index) + "{};\n";
    }
    out += '\n';
    out += "    // The objects, made and set; the root has the document's stable ID.\n";
    out += "    [[nodiscard]] static " + name + " make(" + (bound ? model + "& model" : "") + ") {\n";
    out += "        " + name + " made{};\n";
    write_objects(out, ObjectAccess::through_made, "model.");
    write_values(out, ObjectAccess::through_made, "model.");
    write_export(out, "made." + root, "model.");
    out += "        return made;\n";
    out += "    }\n\n";
    out += "    // The root control: the one a window shows.\n";
    out += "    [[nodiscard]] gui_forms::Control::Ptr root_control() const {\n";
    out += "        const gui_forms::Control::Ptr shown = " + root + ";\n";
    out += "        return shown;\n";
    out += "    }\n";
    out += "};\n";
}

void FormGenerator::report(SourcePosition position, const std::string& rule, const std::string& property,
                           std::string detail) {
    ThemeDiagnostic diagnostic{};
    diagnostic.code = DiagnosticCode::form_generation_refused;
    diagnostic.file = std::string(source_.file);
    diagnostic.position = position;
    diagnostic.rule = rule;
    diagnostic.property = property;
    diagnostic.detail = std::move(detail);
    diagnostics_.add(std::move(diagnostic));
    refused_ = true;
}

} // namespace

bool form_qualified_name(std::string_view name) {
    std::size_t start = 0U;
    while (true) {
        const std::size_t separator = name.find("::", start);
        const std::string_view part = name.substr(start, separator - start);
        if (!form_identifier(part)) {
            return false;
        }
        if (separator == std::string_view::npos) {
            return true;
        }
        start = separator + 2U;
    }
}

bool form_identifier(std::string_view name) noexcept {
    if (name.empty() || !identifier_start(name.front()) || name.front() == '_') {
        return false;
    }
    for (const char character : name) {
        if (!identifier_part(character)) {
            return false;
        }
    }
    // C++ reserves every identifier that contains a double underscore
    // (audit P14), wherever it stands.
    if (name.find("__") != std::string_view::npos) {
        return false;
    }
    const bool keyword = is_keyword(name);
    return !keyword;
}

std::string form_member_name(std::string_view stable_id) {
    std::string name(stable_id);
    std::replace(name.begin(), name.end(), '.', '_');
    std::replace(name.begin(), name.end(), '-', '_');
    if (!form_identifier(name)) {
        return {};
    }
    return name;
}

FormGenerateOutcome generate_form_cpp(const theme_language::ThemeSource& source, const FormSchema& schema,
                                      const FormModel& model, const FormGeneratorOptions& options,
                                      std::string& generated, theme_language::ThemeDiagnosticList& diagnostics) {
    if (!form_identifier(options.class_name)) {
        throw std::invalid_argument("generate_form_cpp: the class name is not a C++ identifier");
    }
    if (!options.namespace_name.empty() && !form_qualified_name(options.namespace_name)) {
        throw std::invalid_argument("generate_form_cpp: the namespace is not ::-separated C++ identifiers");
    }
    if (model.objects.empty()) {
        throw std::invalid_argument("generate_form_cpp: the model has no objects");
    }
    if (!options.model_type.empty() && !form_qualified_name(options.model_type)) {
        throw std::invalid_argument("generate_form_cpp: the model type is not ::-separated C++ identifiers");
    }
    if (!options.derived && (!options.model_type.empty() || !options.model_header.empty())) {
        throw std::invalid_argument("generate_form_cpp: a model type or header names a derived class's model");
    }
    if (options.model_header.find_first_of("\"\n") != std::string::npos) {
        throw std::invalid_argument("generate_form_cpp: the model header cannot be spelled in an #include");
    }
    // The source name is written into // comments as it is (A-gf-core-07-F2):
    // a line break, or any other control byte, would end the comment and
    // let the rest of a file's name compile as code of the header.
    for (const char character : options.source_name) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU) {
            throw std::invalid_argument("generate_form_cpp: the source name holds a control byte");
        }
    }
    std::string scratch{};
    FormGenerator generator(source, schema, model, options, diagnostics);
    if (!generator.run(scratch)) {
        return FormGenerateOutcome::refused;
    }
    generated = std::move(scratch);
    return FormGenerateOutcome::generated;
}

} // namespace gui_forms::form_language

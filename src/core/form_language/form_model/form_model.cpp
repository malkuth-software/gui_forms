// A form document's model (stage FD, phase FD2; XML since cp34). One pass
// over the read XML document in document order builds a scratch model and
// reports every defect; the caller's model is replaced only when there were
// none.

#include "../../collections/array.hpp"
#include "form_model.hpp"
#include "form_geometry.hpp"
#include "../../failure/proven_calls.hpp"
#include "../../theme_language/tokenizer/theme_tokenizer.hpp"

#include <stxlib/inline_vector.hpp>
#include <stxlib/xml.hpp>

#include "gui_forms/control.hpp"
#include "gui_forms/layout/spacing/spacing.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::form_language {

namespace {

bool hexadecimal_digit(const char character) noexcept {
    const bool decimal = character >= '0' && character <= '9';
    const bool lower = character >= 'a' && character <= 'f';
    const bool upper = character >= 'A' && character <= 'F';
    return decimal || lower || upper;
}

std::uint32_t hexadecimal_value(const char character) noexcept {
    if (character >= '0' && character <= '9') {
        return static_cast<std::uint32_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
        return static_cast<std::uint32_t>(character - 'a') + 10U;
    }
    return static_cast<std::uint32_t>(character - 'A') + 10U;
}

// Appends the UTF-8 encoding of the Unicode scalar `scalar` (no surrogate,
// at most U+10FFFF) to `output`.
void append_scalar_utf8(const std::uint32_t scalar, std::string& output) {
    if (scalar < 0x80U) {
        output.push_back(static_cast<char>(scalar));
        return;
    }
    if (scalar < 0x800U) {
        output.push_back(static_cast<char>(0xC0U | (scalar >> 6U)));
        output.push_back(static_cast<char>(0x80U | (scalar & 0x3FU)));
        return;
    }
    if (scalar < 0x10000U) {
        output.push_back(static_cast<char>(0xE0U | (scalar >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (scalar & 0x3FU)));
        return;
    }
    output.push_back(static_cast<char>(0xF0U | (scalar >> 18U)));
    output.push_back(static_cast<char>(0x80U | ((scalar >> 12U) & 0x3FU)));
    output.push_back(static_cast<char>(0x80U | ((scalar >> 6U) & 0x3FU)));
    output.push_back(static_cast<char>(0x80U | (scalar & 0x3FU)));
}

// The byte a one-character escape `\<escaped>` stands for, or NUL when
// `escaped` begins no such escape.
char single_escape_meaning(const char escaped) noexcept {
    switch (escaped) {
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case '"':
    case '\'':
    case '\\': return escaped;
    default: return '\0';
    }
}

// The end of the `\u{H}` escape whose 'u' is at `u`, and its scalar; `end`
// is 0 when the escape is malformed or its scalar is refused.
struct ScalarEscape final {
    std::size_t end{};
    std::uint32_t scalar{};
};

ScalarEscape read_scalar_escape(const std::string_view content, const std::size_t u) noexcept {
    ScalarEscape escape{};
    std::size_t index = u + 1U;
    if (index >= content.size() || content[index] != '{') {
        return escape;
    }
    ++index;
    std::uint32_t value = 0U;
    std::size_t digits = 0U;
    while (index < content.size() && digits < 7U && hexadecimal_digit(content[index])) {
        value = value * 16U + hexadecimal_value(content[index]);
        ++index;
        ++digits;
    }
    if (digits == 0U || digits > 6U || index >= content.size() || content[index] != '}') {
        return escape;
    }
    const bool admitted = value != 0U && (value < 0xD800U || value > 0xDFFFU) && value <= 0x10FFFFU;
    if (!admitted) {
        return escape;
    }
    escape.end = index + 1U;
    escape.scalar = value;
    return escape;
}

// The refused escape that begins at the backslash `backslash`, as written:
// the backslash and the code point after it, or through the closing brace
// of a malformed `\u{...}` when there is one.
std::string refused_escape_text(const std::string_view content, const std::size_t backslash) {
    std::size_t end = backslash + 1U;
    if (end >= content.size()) {
        return std::string(content.substr(backslash));
    }
    if (content[end] == 'u') {
        const std::size_t close = content.find('}', end);
        end = close == std::string_view::npos ? end + 1U : close + 1U;
        return std::string(content.substr(backslash, end - backslash));
    }
    ++end;
    while (end < content.size() && (static_cast<unsigned char>(content[end]) & 0xC0U) == 0x80U) {
        ++end;
    }
    return std::string(content.substr(backslash, end - backslash));
}

using theme_language::ByteOffset;
using theme_language::DiagnosticCode;
using theme_language::LineStartTable;
using theme_language::SourcePositionCursor;
using theme_language::ThemeDiagnostic;
using theme_language::ThemeDiagnosticList;
using theme_language::ThemeNumber;
using theme_language::ThemeSource;
using theme_language::ThemeTokenBuffer;
using theme_language::Token;
using theme_language::TokenKind;

// The most value tokens any kind reads: a rectangle's or insets' four, a
// font's four, a flags enumeration's choices, a text collection's items.
constexpr std::size_t maximum_value_tokens = 256U;

// The prefix of a handler reference, which a form no longer admits (E816).
constexpr std::string_view handler_prefix = "on-";

// A registered name a form may not write because the language spells it
// another way (E820): the name, and the detail the refusal gives, naming
// the spelling to write and how its values map.
struct RenamedProperty final {
    std::string_view registered;
    std::string_view detail;
};

// layout_direction is right_to_left's storage (owner ruling of
// 2026-11-11): forms write Windows Forms' RightToLeft.
constexpr stx::Array<RenamedProperty, 1> renamed_properties{{
    {"layout_direction",
     "write right-to-left instead: left-to-right is no, right-to-left is yes, inherit is inherit"},
}};

[[nodiscard]] bool is_trivia(TokenKind kind) noexcept {
    return kind == TokenKind::whitespace || kind == TokenKind::comment || kind == TokenKind::byte_order_mark;
}

// The registered name a kebab-case name spells: lowercase ASCII letters and
// digits in runs joined by single '-', each '-' becoming '_'. None for any
// other spelling.
[[nodiscard]] std::optional<std::string> registered_from_kebab(std::string_view written) {
    if (written.empty() || written.front() == '-' || written.back() == '-') {
        return std::nullopt;
    }
    std::string registered{};
    registered.reserve(written.size());
    char previous = '\0';
    for (const char character : written) {
        const bool alphanumeric = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9');
        if (character == '-') {
            if (previous == '-') {
                return std::nullopt;
            }
            registered.push_back('_');
        } else if (alphanumeric) {
            registered.push_back(character);
        } else {
            return std::nullopt;
        }
        previous = character;
    }
    return registered;
}

// The position of the descriptor registered as `registered` in
// `descriptors`; none if no descriptor has that name.
[[nodiscard]] std::optional<std::size_t> descriptor_position(std::span<const PropertyDescriptor> descriptors,
                                                             std::string_view registered) {
    for (std::size_t candidate = 0U; candidate < descriptors.size(); ++candidate) {
        if (descriptors[candidate].name == registered) {
            return candidate;
        }
    }
    return std::nullopt;
}

// Whether `name` is one C++ identifier: an ASCII letter or '_', then
// letters, digits and '_'.
[[nodiscard]] bool cpp_identifier(std::string_view name) noexcept {
    if (name.empty()) {
        return false;
    }
    for (std::size_t index = 0U; index < name.size(); ++index) {
        const char character = name[index];
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                            character == '_';
        const bool digit = character >= '0' && character <= '9';
        if (!letter && !(digit && index != 0U)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::optional<std::uint8_t> hex_digit(char character) noexcept {
    if (character >= '0' && character <= '9') {
        return static_cast<std::uint8_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
        return static_cast<std::uint8_t>(character - 'a' + 10);
    }
    if (character >= 'A' && character <= 'F') {
        return static_cast<std::uint8_t>(character - 'A' + 10);
    }
    return std::nullopt;
}

// The value tokens of a declaration: its content without trivia, at most
// maximum_value_tokens of them.
// A push past them refuses, and the reading marks `overflowed`.
struct ValueTokens final {
    stxlib::InlineVector<std::uint32_t, maximum_value_tokens> indices{};
    bool overflowed{};

    [[nodiscard]] std::size_t count() const noexcept { return indices.count(); }
    // The token index at `position`; 0 past the count, as the zeroed array
    // before gave (readers test count() first, and a first token reads 0).
    [[nodiscard]] std::uint32_t at(const std::size_t position) const noexcept {
        return position < indices.count() ? indices.view()[position] : 0U;
    }
};

// What reading one value found: the value, or the token it stopped at.
struct ValueReading final {
    std::optional<BindingValue> value{};
    // The offending token, when the value is not of the kind's forms.
    std::uint32_t offending{};
    // The property's kind cannot be written yet (E999).
    bool not_expressible{};
    // A string's refused escape, as written (E815), when that stopped it.
    std::string refused_escape{};
};

// Names here borrow the schema's descriptors for one element, never
// the temporary string made from an XML attribute. Most elements fit
// inline. Keep hashing for unusually wide descriptions.
class WrittenNames final {
public:
    bool remember(std::string_view name) {
        for (const std::string_view held : names_) {
            if (held == name) { return false; }
        }
        if (names_.push(name)) {
            return true;
        }
        const bool inserted = rest_.insert(name).second;
        return inserted;
    }
private:
    stxlib::InlineVector<std::string_view, 8> names_{};
    std::unordered_set<std::string_view> rest_{};
};

// Whether `byte` is XML whitespace, which separates a collection's items.
[[nodiscard]] bool xml_space(char byte) noexcept {
    const bool space = byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
    return space;
}

// Whether `text` is XML whitespace only (the indentation an object element
// may hold).
[[nodiscard]] bool xml_space_only(std::string_view text) noexcept {
    for (const char byte : text) {
        if (!xml_space(byte)) {
            return false;
        }
    }
    return true;
}

// `text` without its leading and trailing XML whitespace.
// lifetimebound: none, the result borrows what the view borrows, not the view
[[nodiscard]] std::string_view xml_trimmed(std::string_view text) noexcept {
    std::size_t first = 0U;
    while (first < text.size() && xml_space(text[first])) {
        ++first;
    }
    std::size_t end = text.size();
    // index: end > first >= 0, the loop's test, so end - 1 is in text.
    while (end > first && xml_space(text[end - 1U])) {
        --end;
    }
    const std::string_view trimmed = text_slice(text, first, end - first);
    return trimmed;
}

// Whether any of `element`'s child elements is a `bind`.
[[nodiscard]] bool holds_bindings(const stxlib::xml::Document& document, const stxlib::xml::NodeRef element) noexcept {
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document, element); child.has_value();
         child = detail::xml_next_element(document, *child)) {
        if (detail::xml_name(document, *child) == form_bind_type_name) {
            return true;
        }
    }
    return false;
}

// The attributes one `bind` element wrote (form_model.hpp, Bindings): each
// one's position among the element's attributes, none when not written.
struct BindAttributes final {
    std::optional<std::uint32_t> property{};
    std::optional<std::uint32_t> source{};
    std::optional<std::uint32_t> field{};
    std::optional<std::uint32_t> mode{};
    std::optional<std::uint32_t> update{};
    std::optional<std::uint32_t> converter{};
};

class ModelBuilder final {
public:
    ModelBuilder(const ThemeSource& source, const FormSyntax& syntax, const FormSchema& schema,
                 const FormModelOptions& options, ThemeDiagnosticList& diagnostics) noexcept;

    // Fills `scratch`; returns whether no defect was found.
    [[nodiscard]] bool run(FormModel& scratch);
    void check_form_root(const FormModel& scratch);
    // The spans' conflicts, and the placements against their parent's
    // spans (study 10.9): after the walk, since they need all of it.
    void check_spans(const FormModel& scratch);
    // The geometry's references (layout study 9.5): each names a direct
    // child of its container, or an earlier well where a well may be
    // named; after the walk, since children follow their container's
    // geometry elements.
    void check_geometry(const FormModel& scratch);
    // Puts each object's parent-provided properties after its own, in the
    // parent's table order (ProvidedPropertyOrder).
    void order_provided_properties(FormModel& scratch) const;

private:
    // Every object of the document, in document order, each before its
    // children: a Walk over the flat document (no recursion; the depth is
    // the reader's bound). An object's `bind` children are read with it,
    // after its attributes; `span` and `style` children are read or
    // reported where they stand and their content passed over.
    void read_objects(stxlib::xml::NodeRef root, FormModel& scratch);
    // Reads the object element `index` (a node of the document): its
    // record, its attributes and its `bind` children. Returns its object.
    ObjectIndex read_object(std::uint32_t index, std::optional<ObjectIndex> parent, FormModel& scratch);
    // A `span` element (node `index`) of `owner`, whose type holds spans.
    void read_span(std::uint32_t index, ObjectIndex owner, FormModel& scratch);
    // A geometry element (node `index`, of `kind`) of `owner`.
    void read_geometry(std::uint32_t index, GeometryKind kind, ObjectIndex owner, FormModel& scratch);
    // A `bind` element (node `index`) of `owner`, read after the owner's
    // attributes; `written_names` holds the registered names already
    // written or bound on it.
    void read_bind(std::uint32_t index, ObjectIndex owner, WrittenNames& written_names, FormModel& scratch);
    // The binding the `bind` element `index` writes for the property
    // `descriptor` of an object of `type`, or none with every defect
    // reported. `written` is the property as written.
    [[nodiscard]] std::optional<FormBinding> read_binding(std::uint32_t index,
                                                          const BindAttributes& attributes,
                                                          const FormSchemaType& type,
                                                          const PropertyDescriptor& descriptor,
                                                          std::string_view stable_id, std::string_view written);
    // One whole number of `value`'s token `position`, within [minimum,
    // maximum_grid_span_extent - 1] (a cell coordinate) or [1,
    // maximum_grid_span_extent] (an extent).
    [[nodiscard]] std::optional<std::uint32_t> span_number(const ValueTokens& value, std::size_t position,
                                                           std::uint32_t minimum) const;
    // The reserved `placement` attribute `attribute` of the element
    // `index`, the object `owner`'s (form_model.hpp, Placement): recorded
    // or reported, true; false when the owner's type neither places by
    // bounds nor flows, so the name is read as an ordinary property.
    [[nodiscard]] bool read_placement(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner,
                                      FormModel& scratch);
    // E822 for `bounds` written or bound (`written`, at `offset`) on
    // `object`, a child of a CSS layout panel: true when it was reported.
    [[nodiscard]] bool refuse_bounds_in_flow(const FormModel& scratch, const FormObject& object,
                                             const PropertyDescriptor& descriptor, std::size_t offset,
                                             std::string_view written);
    // The property attribute `attribute` of the element `index`, the
    // object `owner`'s; `written_names` holds the registered names already
    // written on it.
    void read_attribute(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner,
                        WrittenNames& written_names, FormModel& scratch);
    // A declared handler `written` (an `on-` attribute the object's type
    // has no property of) with the value `value`, written at `name_offset`
    // on `owner`, an object of `type`; admitted only under
    // FormModelOptions::admit_handlers.
    void read_handler(std::string_view written, std::string_view value, std::size_t name_offset, ObjectIndex owner,
                      const FormSchemaType& type, FormModel& scratch);
    // E807 for each written number outside its property's declared range
    // (PropertyDescriptor::range's bounds); a bound naming another property
    // of the object reads that property's written value, else its default.
    void check_ranges(const FormModel& scratch);
    // The number `name` (registered) holds on `object`: written, else its
    // descriptor's default; none for a property that holds no number.
    [[nodiscard]] std::optional<double> object_number(const FormModel& scratch, ObjectIndex object,
                                                      std::string_view name) const;
    // E831 for a `style` written on a CSS layout panel (`type`) or an
    // `item_style` on its child (`parent_type`'s), each refusal the
    // panel's check reports (FormSchemaType::check_style) at the attribute
    // (`name_offset`, `written`): false when any was reported.
    [[nodiscard]] bool layout_style_admitted(const FormSchemaType& type, const FormSchemaType* parent_type,
                                             FormPropertyProvider provider, const PropertyDescriptor& descriptor,
                                             std::string_view text, std::size_t name_offset,
                                             std::string_view stable_id, std::string_view written);
    // Makes the attribute's value the one the value readers read: its
    // tokens, its text and where it was written. False, with an E807
    // reported, when the theme tokenizer finds a lexical defect in it.
    [[nodiscard]] bool load_value(std::uint32_t index, std::uint32_t attribute, std::string_view text,
                                  std::string_view rule, std::string_view property);
    // The loaded value, read for the descriptor's kind (a kind other than
    // text and collection), then by the descriptor's own rules.
    [[nodiscard]] ValueReading read_value(const PropertyDescriptor& descriptor) const;
    [[nodiscard]] std::optional<BindingValue> candidate_value(const ValueTokens& value,
                                                              const PropertyDescriptor& descriptor,
                                                              ValueReading& reading) const;
    [[nodiscard]] std::optional<BindingValue> boolean_value(const ValueTokens& value) const;
    [[nodiscard]] std::optional<BindingValue> integer_value(const ValueTokens& value, BindingValueKind kind) const;
    [[nodiscard]] std::optional<BindingValue> font_value(const ValueTokens& value, ValueReading& reading) const;
    [[nodiscard]] std::optional<BindingValue> geometry_value(const ValueTokens& value, BindingValueKind kind,
                                                             ValueReading& reading) const;
    // A text collection's items from the attribute value `text` (written at
    // `index`, `attribute`): whitespace-separated, a quoted item read as a
    // form string.
    [[nodiscard]] ValueReading text_collection_value(std::string_view text, const PropertyDescriptor& descriptor,
                                                     std::uint32_t index, std::uint32_t attribute) const;
    // The loaded value's tokens without trivia, at most
    // maximum_value_tokens of them.
    [[nodiscard]] ValueTokens value_tokens() const noexcept;
    [[nodiscard]] std::optional<double> number_at(std::uint32_t index) const noexcept;
    [[nodiscard]] std::optional<Color> color_at(std::uint32_t index) const;
    [[nodiscard]] std::optional<BindingValue> enumeration_from(const ValueTokens& value,
                                                              const PropertyDescriptor& descriptor,
                                                              std::uint32_t& offending) const;
    [[nodiscard]] std::string_view token_text(std::uint32_t index) const noexcept;
    // Where the attribute's value begins in the source; and the source
    // offset of the loaded value's token `token` (the value's end for the
    // token count). A value whose entities or line ends XML rewrote
    // reports at its start, since its token offsets no longer match.
    [[nodiscard]] std::size_t value_start(std::uint32_t index, std::uint32_t attribute) const noexcept;
    [[nodiscard]] std::size_t token_offset(std::uint32_t token) const noexcept;
    [[nodiscard]] std::size_t element_offset(std::uint32_t index) const noexcept;
    [[nodiscard]] std::size_t attribute_offset(std::uint32_t index, std::uint32_t attribute) const noexcept;
    void report(DiagnosticCode code, std::size_t offset, std::string_view rule, std::string_view property,
                std::string detail);
    void report_at(DiagnosticCode code, theme_language::SourcePosition position, std::string_view rule,
                   std::string_view property, std::string detail);

    // The operators (form_model.hpp, Operators). An open operator element's
    // frame, by walk depth; the records the walk fills; and the attributes
    // an operator wrote, checked against every identity after the walk.
    enum class OperatorKind : std::uint8_t { none, pair, run };
    struct OperatorFrame final {
        OperatorKind kind{OperatorKind::none};
        std::size_t index{};
    };
    struct PendingPair final {
        FormPair pair{};
        std::vector<ObjectIndex> members{};
    };
    struct PendingRunMember final {
        ObjectIndex object{};
        std::optional<std::size_t> pair{};
    };
    struct PendingRun final {
        FormRun run{};
        std::vector<PendingRunMember> members{};
    };
    struct OperatorAttribute final {
        OperatorKind kind{OperatorKind::none};
        std::size_t offset{};
        std::string name{};
        std::string value{};
        std::string container{};
    };
    // Reads the operator element `index`, named `name`, inside `owner` and
    // the operator `enclosing` (none outside one): reports its defects and
    // returns the frame its children are read in.
    [[nodiscard]] OperatorFrame read_operator(std::uint32_t index, std::string_view name, ObjectIndex owner,
                                              OperatorFrame enclosing, FormModel& scratch);
    // An element other than an object or a pair inside an operator: E825
    // in a pair, E826 in a run.
    void refuse_in_operator(OperatorFrame enclosing, std::size_t offset, std::string_view container,
                            std::string_view what);
    void add_operator_member(OperatorFrame enclosing, ObjectIndex member);
    // After the walk: each operator's members (E825, E826) and attributes
    // (E830), and the model's pairs and runs.
    void check_operators(FormModel& scratch);
    // Whether the object `member` is a control (its type holds children).
    [[nodiscard]] bool member_is_control(const FormModel& scratch, ObjectIndex member) const noexcept;
    // The reserved `lead-scope` attribute `attribute` of the element
    // `index`, the object `owner`'s.
    void read_lead_scope(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner, FormModel& scratch);
    std::vector<PendingPair> pending_pairs_{};
    std::vector<PendingRun> pending_runs_{};
    std::vector<OperatorAttribute> operator_attributes_{};
    // Whether the object read next is an operator's member.
    bool next_operator_member_{};

    const ThemeSource& source_;
    // The read document (FormSyntax::document()), borrowed for the build.
    const stxlib::xml::Document& document_;
    const FormSchema& schema_;
    // A build borrows a single immutable schema and XML document. Repeated
    // siblings usually have the same type and attributes. Keep only exact
    // hits, never application objects or references to converted strings.
    struct DescriptorHit final {
        const PropertyDescriptor* table{};
        std::size_t index{};
    };
    using RecentIndex = stx::Index<16>;
    stx::Array<DescriptorHit, 16> recent_{};
    std::string_view last_tag_{};
    std::size_t last_type_{};
    [[nodiscard]] std::optional<std::size_t> resolve_property(std::span<const PropertyDescriptor> table,
                                                               std::string_view key);
    [[nodiscard]] std::optional<std::size_t> resolve_type(std::string_view tag);
    const FormModelOptions& options_;
    ThemeDiagnosticList& diagnostics_;
    SourcePositionCursor cursor_;
    // The immutable XML arena outlives this builder. Only FormObject
    // takes an owning copy of each ID beyond the read.
    std::unordered_set<std::string_view> identities_{};
    bool defective_{};
    // The value being read (load_value): the theme tokenizer's tokens of
    // it, reused from value to value, and its text and source start.
    ThemeTokenBuffer value_buffer_{};
    LineStartTable value_lines_{};
    ThemeDiagnosticList value_diagnostics_{};
    const std::vector<Token>& tokens_;
    const std::vector<ThemeNumber>& numbers_;
    std::string_view text_{};
    std::size_t value_offset_{};
    // Whether the value's bytes are as written, so its token offsets map
    // onto the source.
    bool value_as_written_{};
};

ModelBuilder::ModelBuilder(const ThemeSource& source, const FormSyntax& syntax, const FormSchema& schema,
                           const FormModelOptions& options, ThemeDiagnosticList& diagnostics) noexcept
    : source_(source), document_(syntax.document()), schema_(schema), options_(options), diagnostics_(diagnostics),
      cursor_(syntax.lines, source.text), tokens_(value_buffer_.tokens), numbers_(value_buffer_.numbers) {}

bool ModelBuilder::run(FormModel& scratch) {
    const stxlib::xml::NodeRef root = document_.root();
    // The root declares the vocabulary; read_object refuses an `xmlns`
    // anywhere else.
    const std::optional<std::string_view> declared = detail::xml_find_attribute(document_, root, form_namespace_attribute);
    if (!declared.has_value() || *declared != form_namespace) {
        report(DiagnosticCode::form_xml_invalid, element_offset(root.index), {}, form_namespace_attribute,
               "the root declares xmlns=\"" + std::string(form_namespace) + "\"");
    }
    read_objects(root, scratch);
    check_ranges(scratch);
    check_form_root(scratch);
    check_spans(scratch);
    check_geometry(scratch);
    check_operators(scratch);
    order_provided_properties(scratch);
    return !defective_;
}

namespace {

// Orders one object's properties: its own first, in document order, then
// those its parent provides, in the parent's table order. A table lists a
// value another depends on first (a table's cell before its spans), so the
// loader and the generator apply them in an order the parent admits.
struct ProvidedPropertyOrder final {
    bool operator()(const FormProperty& left, const FormProperty& right) const noexcept {
        const bool left_provided = left.provider == FormPropertyProvider::parent_type;
        const bool right_provided = right.provider == FormPropertyProvider::parent_type;
        if (left_provided != right_provided) {
            return right_provided;
        }
        if (!left_provided) {
            return false;
        }
        return left.schema_property < right.schema_property;
    }
};

} // namespace

void ModelBuilder::order_provided_properties(FormModel& scratch) const {
    // Each object's run of properties, taken from the front in turn.
    stx::View<FormProperty> rest{std::span<FormProperty>(scratch.properties)};
    while (!rest.empty()) {
        const ObjectIndex object = (*rest.peek()).object;
        std::size_t run = 0U;
        for (const FormProperty& property : rest) {
            if (property.object != object) {
                break;
            }
            ++run;
        }
        const std::optional<stx::View<FormProperty>> group = rest.take(run);
        if (!group) {
            return;
        }
        std::stable_sort((*group).begin(), (*group).end(), ProvidedPropertyOrder{});
    }
}
// A form root: one control among its children, and its button properties
// naming objects of the document. Reported after the walk, since they need
// all of it. A child of a type the schema does not know (a project's own
// control, E802 form_type_unknown) counts as the control: its refusal is
// its own, and the form's shape is not another.
void ModelBuilder::check_form_root(const FormModel& scratch) {
    const FormObject& root = scratch.objects[0];
    if (root.schema_type >= schema_.types.size() || schema_.types[root.schema_type].name != form_root_type_name) {
        return;
    }
    std::size_t controls = 0U;
    for (const ObjectIndex child : root.children) {
        const std::size_t type = scratch.objects[child.value].schema_type;
        if (type >= schema_.types.size() || schema_.types[type].holds_children) {
            ++controls;
        }
    }
    if (controls != 1U) {
        report_at(DiagnosticCode::form_root_invalid, root.position, root.stable_id, {}, "a form holds one control");
    }
    const FormSchemaType& form = schema_.types[root.schema_type];
    for (const FormProperty& property : scratch.properties) {
        if (property.object.value != 0U) {
            continue;
        }
        const std::string& name = form.properties[property.schema_property].name;
        if (name != "accept_button" && name != "cancel_button") {
            continue;
        }
        const std::string& named = std::get<std::string>(property.value);
        if (identities_.count(named) != 0U) {
            continue;
        }
        report_at(DiagnosticCode::form_value_invalid, property.position, root.stable_id, name,
                  "names no object of the document");
    }
}

void ModelBuilder::read_objects(const stxlib::xml::NodeRef root, FormModel& scratch) {
    // The object of each open element, by its walk depth (1 for the root):
    // the parent of an element at depth d is the object at d - 1. Fixed
    // storage at the reader's bound, indexed only by the walk's typed depth
    // (stxlib::xml::DepthWalk), so no index passes it; the walk allocates
    // nothing. The document was read under form_xml_limits, no deeper than
    // form_xml_maximum_depth, so the walk is never refused.
    stxlib::xml::DepthStack<ObjectIndex, form_xml_maximum_depth> objects_at{};
    // The operator open at each depth (none for an object's element): an
    // operator is transparent, its objects its container's children.
    stxlib::xml::DepthStack<OperatorFrame, form_xml_maximum_depth> operators_at{};
    stxlib::xml::DepthWalk<form_xml_maximum_depth> walk(document_, root);
    stxlib::xml::DepthStep<form_xml_maximum_depth> step = walk.next();
    while (step.event != stxlib::xml::WalkEvent::finished) {
        if (step.event != stxlib::xml::WalkEvent::start_element) {
            step = walk.next();
            continue;
        }
        const stxlib::xml::Depth<form_xml_maximum_depth> depth = step.depth;
        const std::uint32_t index = step.node.index;
        if (depth.is_top()) {
            objects_at[depth] = read_object(index, std::nullopt, scratch);
            step = walk.next();
            continue;
        }
        const ObjectIndex owner = objects_at[depth.parent()];
        const OperatorFrame enclosing = operators_at[depth.parent()];
        operators_at[depth] = OperatorFrame{};
        const std::string_view name = detail::xml_name(document_, step.node);
        const bool operated = enclosing.kind != OperatorKind::none;
        if (operated && !form_operator_element(name) &&
            (name == form_bind_type_name || name == form_span_type_name || name == "style" ||
             form_geometry_element(name))) {
            refuse_in_operator(enclosing, element_offset(index), scratch.objects[owner.value].stable_id, name);
            walk.skip_content();
        } else if (form_operator_element(name)) {
            objects_at[depth] = owner;
            operators_at[depth] = read_operator(index, name, owner, enclosing, scratch);
        } else if (name == form_bind_type_name) {
            // Read with its owner, after the owner's attributes.
            walk.skip_content();
        } else if (name == form_span_type_name) {
            read_span(index, owner, scratch);
            walk.skip_content();
        } else if (form_geometry_element(name)) {
            read_geometry(index, *geometry_kind_named(name), owner, scratch);
            walk.skip_content();
        } else if (name == "style") {
            report(DiagnosticCode::form_style_block, element_offset(index), scratch.objects[owner.value].stable_id, {},
                   "move its rules to the project theme, on a class the object names in `classes`");
            walk.skip_content();
        } else {
            next_operator_member_ = operated;
            objects_at[depth] = read_object(index, owner, scratch);
            next_operator_member_ = false;
            add_operator_member(enclosing, objects_at[depth]);
        }
        step = walk.next();
    }
}

std::optional<std::size_t> ModelBuilder::resolve_property(std::span<const PropertyDescriptor> table,
                                                            std::string_view key) {
    if (table.empty() || key.empty()) { return std::nullopt; }
    const RecentIndex bucket = RecentIndex::wrapped(key.size() + static_cast<unsigned char>(key.front()) * 5U +
                                                    static_cast<unsigned char>(key.back()) * 3U);
    DescriptorHit& hit = recent_[bucket];
    if (hit.table == table.data() && hit.index < table.size() && table[hit.index].name == key) {
        return hit.index;
    }
    const std::optional<std::size_t> position = descriptor_position(table, key);
    if (position) { hit = DescriptorHit{table.data(), *position}; }
    return position;
}

std::optional<std::size_t> ModelBuilder::resolve_type(std::string_view tag) {
    if (!last_tag_.empty() && last_tag_ == tag) { return last_type_; }
    const std::optional<std::string> name = registered_from_kebab(tag);
    if (!name) { return std::nullopt; }
    for (std::size_t i = 0; i < schema_.types.size(); ++i) {
        if (schema_.types[i].name == *name) {
            last_tag_ = tag;
            last_type_ = i;
            return i;
        }
    }
    return std::nullopt;
}

ObjectIndex ModelBuilder::read_object(const std::uint32_t index, std::optional<ObjectIndex> parent,
                                      FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const std::size_t start = element_offset(index);
    const std::string_view written_type = detail::xml_name(document_, element);
    // The stable ID: the `id` attribute, required.
    const std::optional<std::string_view> identity =
        detail::xml_find_attribute(document_, element, form_identity_attribute);
    const std::string_view stable_id = identity.value_or(std::string_view{});
    const std::optional<std::size_t> schema_type = resolve_type(written_type);
    if (!schema_type) {
        report(DiagnosticCode::form_type_unknown, start, stable_id, {}, std::string(written_type));
    }
    if (stable_id.empty()) {
        report(DiagnosticCode::form_root_invalid, start, {}, {}, "an object needs an id");
    } else if (!valid_stable_id(stable_id)) {
        // Every stable ID the run time makes satisfies valid_stable_id, and
        // a generated header spells it as a StableIdLiteral, checked when
        // the program compiles: the document is refused here instead.
        report(DiagnosticCode::form_value_invalid, start, stable_id, std::string(form_identity_attribute),
               "a stable ID is '.'-separated segments of lowercase letters and digits joined by single '-'");
    } else if (!identities_.insert(stable_id).second) {
        report(DiagnosticCode::form_identity_repeated, start, stable_id, {}, std::string(stable_id));
    }
    if (parent && schema_type && schema_.types[*schema_type].name == form_root_type_name) {
        report(DiagnosticCode::form_root_invalid, start, stable_id, {}, "a form is only the root");
    }
    if (parent && scratch.objects[(*parent).value].schema_type < schema_.types.size()) {
        const FormSchemaType& parent_type = schema_.types[scratch.objects[(*parent).value].schema_type];
        // A composite without a slot holds children of its own only.
        if (!parent_type.holds_children || parent_type.child_placement == FormChildPlacement::refused) {
            report(DiagnosticCode::form_children_not_admitted, start, stable_id, {}, parent_type.name);
        }
    }
    if (!xml_space_only(detail::xml_element_text(document_, element))) {
        report(DiagnosticCode::form_xml_invalid, start, stable_id, {}, "an object holds no text");
    }

    const ObjectIndex self{static_cast<std::uint32_t>(scratch.objects.size())};
    FormObject object{};
    // An unknown type is recorded past the schema's types, so that its
    // members are reported as nothing else.
    object.schema_type = schema_type ? *schema_type : schema_.types.size();
    object.stable_id = stable_id;
    object.parent = parent;
    object.element = index;
    object.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(start)});
    object.operator_member = next_operator_member_;
    scratch.objects.push_back(std::move(object));
    if (parent) {
        scratch.objects[(*parent).value].children.push_back(self);
    }

    WrittenNames written{};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, element, attribute);
        if (name == form_identity_attribute) {
            continue;
        }
        if (name == form_namespace_attribute && !parent) {
            continue;
        }
        if (name == form_namespace_attribute || name.starts_with("xmlns:")) {
            report(DiagnosticCode::form_xml_invalid, attribute_offset(index, attribute), stable_id, name,
                   "only the root declares the namespace, and no prefix is declared");
            continue;
        }
        if (name == form_placement_attribute && read_placement(index, attribute, self, scratch)) {
            continue;
        }
        if (name == form_lead_scope_attribute) {
            read_lead_scope(index, attribute, self, scratch);
            continue;
        }
        read_attribute(index, attribute, self, written, scratch);
    }
    // The bindings, after the attributes and before the children, so that
    // the object's properties stay together.
    if (holds_bindings(document_, element)) {
        for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
             child.has_value(); child = detail::xml_next_element(document_, *child)) {
            if (detail::xml_name(document_, *child) == form_bind_type_name) {
                read_bind((*child).index, self, written, scratch);
            }
        }
    }
    return self;
}

bool ModelBuilder::read_placement(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner,
                                  FormModel& scratch) {
    FormObject& object = scratch.objects[owner.value];
    // An object of an unknown type has been reported once.
    if (object.schema_type >= schema_.types.size()) {
        return true;
    }
    const FormSchemaType& type = schema_.types[object.schema_type];
    const bool flows = form_type_flows_children(type);
    if (!type.places_by_bounds && !flows) {
        return false;
    }
    const std::size_t name_offset = attribute_offset(index, attribute);
    if (flows) {
        report(DiagnosticCode::form_placement_invalid, name_offset, object.stable_id, form_placement_attribute,
               "a " + type.name + " places its children by flow; placement=\"absolute\" belongs on a panel or "
               "group-box");
        return true;
    }
    const stxlib::xml::NodeRef element{index};
    const std::string_view value = xml_trimmed(detail::xml_attribute_value(document_, element, attribute));
    if (value != form_placement_absolute) {
        report(DiagnosticCode::form_placement_invalid, value_start(index, attribute), object.stable_id,
               form_placement_attribute, "a " + type.name + " places its children by their bounds: write absolute");
        return true;
    }
    object.placement_marked = true;
    return true;
}

bool ModelBuilder::refuse_bounds_in_flow(const FormModel& scratch, const FormObject& object,
                                         const PropertyDescriptor& descriptor, std::size_t offset,
                                         std::string_view written) {
    if (descriptor.name != "bounds" || !object.parent) {
        return false;
    }
    if (object.operator_member) {
        report(DiagnosticCode::form_operator_bounds, offset, object.stable_id, written,
               "a member of a pair or a run is placed by it: give a size as item-style=\"width: 90px\", or leave "
               "it out and the member takes its content's size");
        return true;
    }
    const std::size_t parent_schema_type = scratch.objects[(*object.parent).value].schema_type;
    if (parent_schema_type >= schema_.types.size()) {
        return false;
    }
    const FormSchemaType& parent_type = schema_.types[parent_schema_type];
    if (!form_type_flows_children(parent_type)) {
        return false;
    }
    report(DiagnosticCode::form_bounds_in_flow, offset, object.stable_id, written,
           "a " + parent_type.name + " places its children: give a size as item-style=\"width: 90px; "
           "height: 28px\", or leave it out and the child takes its content's size");
    return true;
}

void ModelBuilder::read_span(std::uint32_t index, ObjectIndex owner, FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const std::string owner_id = scratch.objects[owner.value].stable_id;
    const std::size_t owner_type = scratch.objects[owner.value].schema_type;
    const std::size_t start = element_offset(index);
    // An unknown owner type has been reported once.
    if (owner_type >= schema_.types.size()) {
        return;
    }
    if (!schema_.types[owner_type].holds_spans) {
        report(DiagnosticCode::form_children_not_admitted, start, owner_id, form_span_type_name,
               schema_.types[owner_type].name + " holds no spans");
        return;
    }
    bool valid = true;
    if (detail::xml_has_element_children(document_, element) ||
        !xml_space_only(detail::xml_element_text(document_, element))) {
        report(DiagnosticCode::form_children_not_admitted, start, owner_id, form_span_type_name,
               "a span holds only anchor, rows and columns");
        valid = false;
    }
    GridSpan span{};
    bool anchored = false;
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view member = detail::xml_attribute_name(document_, element, attribute);
        const std::string_view written_value = detail::xml_attribute_value(document_, element, attribute);
        const std::size_t name_offset = attribute_offset(index, attribute);
        if (member == "name") {
            // Lowercase letters, digits and single '-' (as a type's name);
            // empty is an anonymous span.
            if (!written_value.empty() && !registered_from_kebab(written_value)) {
                report(DiagnosticCode::form_value_invalid, value_start(index, attribute), owner_id,
                       form_span_type_name, "a span's name is lowercase letters, digits and single '-'");
                valid = false;
            }
            span.name = std::string(written_value);
            continue;
        }
        if (member != "anchor" && member != "rows" && member != "columns") {
            report(DiagnosticCode::form_property_unknown, name_offset, owner_id, member, "span");
            valid = false;
            continue;
        }
        if (!load_value(index, attribute, written_value, owner_id, member)) {
            valid = false;
            continue;
        }
        const ValueTokens value = value_tokens();
        const std::size_t offending = value.count() == 0U ? value_start(index, attribute) : token_offset(value.at(0));
        if (member == "anchor") {
            const std::optional<std::uint32_t> row = value.count() == 2U ? span_number(value, 0U, 0U) : std::nullopt;
            const std::optional<std::uint32_t> column = value.count() == 2U ? span_number(value, 1U, 0U) : std::nullopt;
            if (!row || !column || value.overflowed) {
                report(DiagnosticCode::form_value_invalid, offending, owner_id, member, "two cell numbers, row column");
                valid = false;
                continue;
            }
            span.anchor = GridCell{*row, *column};
            anchored = true;
            continue;
        }
        const std::optional<std::uint32_t> extent = value.count() == 1U ? span_number(value, 0U, 1U) : std::nullopt;
        if (!extent) {
            report(DiagnosticCode::form_value_invalid, offending, owner_id, member, "one whole number from 1");
            valid = false;
            continue;
        }
        if (member == "rows") {
            span.rows = *extent;
        } else {
            span.columns = *extent;
        }
    }
    if (!anchored && valid) {
        report(DiagnosticCode::form_value_invalid, start, owner_id, "anchor", "a span needs an anchor");
        valid = false;
    }
    if (!valid) {
        return;
    }
    FormSpan record{};
    record.owner = owner;
    record.span = std::move(span);
    record.element = index;
    record.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(start)});
    scratch.spans.push_back(std::move(record));
}

namespace {

// One container's spans so far, in document order: the valid ones, and their
// names. A span is compared with its own container's only.
struct OwnerSpans final {
    std::vector<std::size_t> valid{};
    std::unordered_set<std::string_view> names{};
};

} // namespace

void ModelBuilder::check_spans(const FormModel& scratch) {
    const std::vector<FormSpan>& spans = scratch.spans;
    // By owner, as they were read; names borrow the spans' own strings.
    std::unordered_map<std::uint32_t, OwnerSpans> owners{};
    for (std::size_t later = 0U; later < spans.size(); ++later) {
        const FormSpan& span = spans[later];
        const std::string& owner_id = scratch.objects[span.owner.value].stable_id;
        if (!grid_span_extent_valid(span.span)) {
            report_at(DiagnosticCode::form_span_conflict, span.position, owner_id, span.span.name,
                      "it ends past the grid's limit");
            continue;
        }
        OwnerSpans& earlier_spans = owners[span.owner.value];
        const bool named = !span.span.name.empty();
        if (named && earlier_spans.names.contains(span.span.name)) {
            report_at(DiagnosticCode::form_member_repeated, span.position, owner_id, span.span.name,
                      "a span's name");
        }
        // The overlap test is pairwise within the container, as the grid's
        // own define_span is (GridPanel::check_spans).
        for (const std::size_t earlier : earlier_spans.valid) {
            const FormSpan& other = spans[earlier];
            if (named && span.span.name == other.span.name) {
                continue;
            }
            if (grid_spans_overlap(span.span, other.span)) {
                report_at(DiagnosticCode::form_span_conflict, span.position, owner_id, span.span.name,
                          "it shares a cell with an earlier span");
            }
        }
        earlier_spans.valid.push_back(later);
        if (named) {
            earlier_spans.names.insert(span.span.name);
        }
    }
    for (const FormProperty& property : scratch.properties) {
        if (property.provider != FormPropertyProvider::parent_type) {
            continue;
        }
        const FormObject& object = scratch.objects[property.object.value];
        const ObjectIndex parent = *object.parent;
        if (!schema_.types[scratch.objects[parent.value].schema_type].holds_spans) {
            continue;
        }
        const std::string& name = form_property_descriptor(schema_, scratch, property).name;
        if (name == "area") {
            const std::string& area = std::get<std::string>(property.value);
            if (area.empty()) {
                continue;
            }
            bool named = false;
            for (const FormSpan& span : spans) {
                if (span.owner == parent && span.span.name == area) {
                    named = true;
                }
            }
            if (!named) {
                report_at(DiagnosticCode::form_span_conflict, property.position, object.stable_id, name,
                          "names no span of the parent");
            }
            continue;
        }
        if (name != "cell") {
            continue;
        }
        const Point point = std::get<Point>(property.value);
        const bool whole = point.x >= 0.0 && point.y >= 0.0 && point.x < maximum_grid_span_extent &&
                           point.y < maximum_grid_span_extent && std::floor(point.x) == point.x &&
                           std::floor(point.y) == point.y;
        if (!whole) {
            report_at(DiagnosticCode::form_value_invalid, property.position, object.stable_id, name,
                      "two cell numbers, row column");
            continue;
        }
        const GridCell cell{static_cast<std::uint32_t>(point.x), static_cast<std::uint32_t>(point.y)};
        for (const FormSpan& span : spans) {
            if (!(span.owner == parent) || !grid_span_extent_valid(span.span)) {
                continue;
            }
            if (grid_span_interior(span.span, cell)) {
                report_at(DiagnosticCode::form_span_conflict, property.position, object.stable_id, name,
                          "it lies inside a span; place the child at the span's anchor");
            }
        }
    }
    // A span over a cell a child is placed at is the same conflict as
    // that cell inside the span, reported once above at the placement.
}

namespace {

// The placement attributes, by the placement they write.
struct PlacementAttribute final {
    std::string_view name{};
    GeometryPlacement placement{GeometryPlacement::fill};
};

constexpr stx::Array<PlacementAttribute, 11> placement_attributes{{
    PlacementAttribute{"fill", GeometryPlacement::fill},
    PlacementAttribute{"area", GeometryPlacement::area},
    PlacementAttribute{"around", GeometryPlacement::around},
    PlacementAttribute{"between", GeometryPlacement::between},
    PlacementAttribute{"edge", GeometryPlacement::edge},
    PlacementAttribute{"gaps", GeometryPlacement::gaps},
    PlacementAttribute{"line", GeometryPlacement::line},
    PlacementAttribute{"under", GeometryPlacement::under},
    PlacementAttribute{"for", GeometryPlacement::control},
    PlacementAttribute{"from", GeometryPlacement::points},
    PlacementAttribute{"to", GeometryPlacement::points},
}};

[[nodiscard]] std::optional<GeometryPlacement> placement_attribute(std::string_view name) noexcept {
    for (const PlacementAttribute& entry : placement_attributes.view()) {
        if (entry.name == name) {
            return entry.placement;
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::string placement_spelling(GeometryKind kind) {
    switch (kind) {
    case GeometryKind::well: return "fill=\"content\", area or around";
    case GeometryKind::seam: return "between, edge or gaps";
    case GeometryKind::fold: return "from and to";
    case GeometryKind::shelf: return "line or under";
    case GeometryKind::relief: return "for";
    }
    return std::string{};
}

} // namespace

ModelBuilder::OperatorFrame ModelBuilder::read_operator(std::uint32_t index, std::string_view name, ObjectIndex owner,
                                                      OperatorFrame enclosing, FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const std::size_t start = element_offset(index);
    const std::string container_id = scratch.objects[owner.value].stable_id;
    const std::size_t container_type = scratch.objects[owner.value].schema_type;
    const bool pair = name == form_pair_type_name;
    const DiagnosticCode own_code = pair ? DiagnosticCode::form_pair_invalid : DiagnosticCode::form_run_invalid;
    // One relation per child: a run of pairs, and nothing else, nests.
    if (enclosing.kind == OperatorKind::pair) {
        report(DiagnosticCode::form_operator_nesting, start, container_id, name,
               "a pair holds its lead and its subject, never an operator");
    } else if (enclosing.kind == OperatorKind::run && !pair) {
        report(DiagnosticCode::form_operator_nesting, start, container_id, name,
               "a run holds objects and pairs, never a run");
    }
    // The container's tracks: a grid's columns or a flex panel's lines. An
    // unknown container type has been reported once.
    if (container_type < schema_.types.size()) {
        const FormSchemaType& type = schema_.types[container_type];
        const bool tracks =
            type.name == "flex_panel" || (pair && type.name == "grid_panel");
        if (!tracks) {
            const std::string wanted = pair ? "a grid-panel or a flex-panel" : "a flex-panel";
            const std::string how = type.places_by_bounds || !form_type_flows_children(type)
                ? "places its children absolutely"
                : "has no tracks for one";
            report(DiagnosticCode::form_operator_placement, start, container_id, name,
                   "a " + type.name + " " + how + ": put the " + std::string(name) + " in " + wanted);
        }
    }
    if (!xml_space_only(detail::xml_element_text(document_, element))) {
        report(own_code, start, container_id, name, "an operator holds no text");
    }
    FormRun run{};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view attribute_name = detail::xml_attribute_name(document_, element, attribute);
        const std::string_view value = xml_trimmed(detail::xml_attribute_value(document_, element, attribute));
        if (!pair && attribute_name == "axis") {
            if (value == "row") {
                run.axis = RunAxis::row;
            } else if (value == "column") {
                run.axis = RunAxis::column;
            } else {
                report(own_code, value_start(index, attribute), container_id, attribute_name,
                       "a run's axis is row or column");
            }
            continue;
        }
        if (!pair && attribute_name == "distribute") {
            constexpr stx::Array<std::string_view, 5> spellings{{"left", "center", "right", "justify", "equispaced"}};
            constexpr stx::Array<RunDistribution, 5> values{{RunDistribution::left, RunDistribution::center,
                                                             RunDistribution::right, RunDistribution::justify,
                                                             RunDistribution::equispaced}};
            bool known = false;
            for (const stx::Index<5> choice : stx::indices<5>()) {
                if (value == spellings[choice]) {
                    run.distribute = values[choice];
                    known = true;
                }
            }
            if (!known) {
                report(own_code, value_start(index, attribute), container_id, attribute_name,
                       "a run's distribute is left, center, right, justify or equispaced");
            }
            continue;
        }
        OperatorAttribute written{};
        written.kind = pair ? OperatorKind::pair : OperatorKind::run;
        written.offset = attribute_offset(index, attribute);
        written.name = std::string(attribute_name);
        written.value = std::string(value);
        written.container = container_id;
        operator_attributes_.push_back(std::move(written));
    }
    const theme_language::SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(start)});
    OperatorFrame frame{};
    if (pair) {
        PendingPair pending{};
        pending.pair.container = owner;
        pending.pair.element = index;
        pending.pair.position = position;
        frame.kind = OperatorKind::pair;
        frame.index = pending_pairs_.size();
        pending_pairs_.push_back(std::move(pending));
        if (enclosing.kind == OperatorKind::run) {
            PendingRunMember member{};
            member.pair = frame.index;
            pending_runs_[enclosing.index].members.push_back(member);
        }
        return frame;
    }
    PendingRun pending{};
    pending.run = std::move(run);
    pending.run.container = owner;
    pending.run.element = index;
    pending.run.position = position;
    frame.kind = OperatorKind::run;
    frame.index = pending_runs_.size();
    pending_runs_.push_back(std::move(pending));
    return frame;
}

void ModelBuilder::refuse_in_operator(OperatorFrame enclosing, std::size_t offset, std::string_view container,
                                      std::string_view what) {
    if (enclosing.kind == OperatorKind::pair) {
        report(DiagnosticCode::form_pair_invalid, offset, container, what,
               "a pair holds two objects and nothing else: write a binding inside its object, and spans and "
               "geometry in the container");
        return;
    }
    report(DiagnosticCode::form_run_invalid, offset, container, what,
           "a run holds objects and pairs and nothing else: write a binding inside its object, and spans and "
           "geometry in the container");
}

void ModelBuilder::add_operator_member(OperatorFrame enclosing, ObjectIndex member) {
    if (enclosing.kind == OperatorKind::pair) {
        pending_pairs_[enclosing.index].members.push_back(member);
        return;
    }
    if (enclosing.kind == OperatorKind::run) {
        PendingRunMember added{};
        added.object = member;
        pending_runs_[enclosing.index].members.push_back(added);
    }
}

bool ModelBuilder::member_is_control(const FormModel& scratch, ObjectIndex member) const noexcept {
    const std::size_t type = scratch.objects[member.value].schema_type;
    // An unknown type has been reported once: read as a control.
    return type >= schema_.types.size() || schema_.types[type].holds_children;
}

void ModelBuilder::check_operators(FormModel& scratch) {
    // An attribute naming an object (any word of its value an identity of
    // the document) is E830, any other the operator's own refusal.
    for (const OperatorAttribute& written : operator_attributes_) {
        bool names = false;
        std::size_t begin = 0U;
        const std::string& value = written.value;
        while (begin < value.size()) {
            const std::size_t end = value.find_first_of(" \t\r\n,", begin);
            const std::size_t stop = end == std::string::npos ? value.size() : end;
            if (stop > begin) {
                const std::string_view word = std::string_view(value).substr(begin, stop - begin);
                names = names || identities_.count(word) != 0U;
            }
            begin = stop + 1U;
        }
        if (names) {
            report(DiagnosticCode::form_operator_reference, written.offset, written.container, written.name,
                   "an operator names no control: its members are the objects inside it");
            continue;
        }
        if (written.kind == OperatorKind::pair) {
            report(DiagnosticCode::form_pair_invalid, written.offset, written.container, written.name,
                   "a pair takes no attributes");
        } else {
            report(DiagnosticCode::form_run_invalid, written.offset, written.container, written.name,
                   "a run takes axis and distribute only");
        }
    }
    for (const PendingPair& pending : pending_pairs_) {
        const std::string& container = scratch.objects[pending.pair.container.value].stable_id;
        if (pending.members.size() != 2U) {
            report_at(DiagnosticCode::form_pair_invalid, pending.pair.position, container, form_pair_type_name,
                      "a pair holds exactly two objects, its lead and its subject; this one holds " +
                          std::to_string(static_cast<std::size_t>(pending.members.size())));
            continue;
        }
        bool controls = true;
        for (const ObjectIndex member : pending.members) {
            controls = controls && member_is_control(scratch, member);
        }
        if (!controls) {
            report_at(DiagnosticCode::form_pair_invalid, pending.pair.position, container, form_pair_type_name,
                      "a pair's lead and subject are controls, never components");
            continue;
        }
        FormPair pair = pending.pair;
        pair.lead = pending.members[0];
        pair.subject = pending.members[1];
        scratch.pairs.push_back(pair);
    }
    for (const PendingRun& pending : pending_runs_) {
        const std::string& container = scratch.objects[pending.run.container.value].stable_id;
        if (pending.members.size() < 2U) {
            report_at(DiagnosticCode::form_run_invalid, pending.run.position, container, form_run_type_name,
                      "a run holds two or more members, objects or pairs; this one holds " +
                          std::to_string(static_cast<std::size_t>(pending.members.size())));
            continue;
        }
        bool controls = true;
        for (const PendingRunMember& member : pending.members) {
            controls = controls && (member.pair.has_value() || member_is_control(scratch, member.object));
        }
        if (!controls) {
            report_at(DiagnosticCode::form_run_invalid, pending.run.position, container, form_run_type_name,
                      "a run's members are controls or pairs, never components");
            continue;
        }
        FormRun run = pending.run;
        for (const PendingRunMember& member : pending.members) {
            FormRunMember held{};
            held.first = member.object;
            held.last = member.object;
            if (member.pair) {
                const PendingPair& paired = pending_pairs_[*member.pair];
                if (paired.members.size() != 2U) {
                    continue;
                }
                held.first = paired.members[0];
                held.last = paired.members[1];
            }
            run.members.push_back(held);
        }
        scratch.runs.push_back(std::move(run));
    }
}

void ModelBuilder::read_lead_scope(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner,
                                   FormModel& scratch) {
    FormObject& object = scratch.objects[owner.value];
    // An object of an unknown type has been reported once.
    if (object.schema_type >= schema_.types.size()) {
        return;
    }
    const FormSchemaType& type = schema_.types[object.schema_type];
    // Any control may scope the pairs below it; a component holds none.
    if (!type.holds_children) {
        report(DiagnosticCode::form_value_invalid, attribute_offset(index, attribute), object.stable_id,
               form_lead_scope_attribute, "lead-scope belongs on a control: a " + type.name + " holds no pairs");
        return;
    }
    const stxlib::xml::NodeRef element{index};
    const std::string_view value = xml_trimmed(detail::xml_attribute_value(document_, element, attribute));
    if (value == "yes") {
        object.lead_scope = true;
    } else if (value != "no") {
        report(DiagnosticCode::form_value_invalid, value_start(index, attribute), object.stable_id,
               form_lead_scope_attribute, "lead-scope is yes or no");
    }
}

void ModelBuilder::read_geometry(std::uint32_t index, GeometryKind kind, ObjectIndex owner, FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const std::string owner_id = scratch.objects[owner.value].stable_id;
    const std::size_t owner_type = scratch.objects[owner.value].schema_type;
    const std::size_t start = element_offset(index);
    const std::string_view kind_name = geometry_kind_name(kind);
    // An unknown owner type has been reported once.
    if (owner_type >= schema_.types.size()) {
        return;
    }
    const FormSchemaType& type = schema_.types[owner_type];
    if (!type.holds_geometry) {
        report(DiagnosticCode::form_geometry_invalid, start, owner_id, kind_name,
               type.name + " holds no geometry; a flex, grid or block panel does");
        return;
    }
    bool valid = true;
    if (detail::xml_has_element_children(document_, element) ||
        !xml_space_only(detail::xml_element_text(document_, element))) {
        report(DiagnosticCode::form_geometry_invalid, start, owner_id, kind_name, "a geometry object holds nothing");
        valid = false;
    }
    GeometryDeclaration declaration{};
    declaration.kind = kind;
    std::optional<GeometryPlacement> placement{};
    bool from_written = false;
    bool to_written = false;
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view member = detail::xml_attribute_name(document_, element, attribute);
        const std::string_view written = detail::xml_attribute_value(document_, element, attribute);
        const std::size_t name_offset = attribute_offset(index, attribute);
        const std::size_t value_offset = value_start(index, attribute);
        if (geometry_coordinate_attribute(member)) {
            report(DiagnosticCode::form_geometry_invalid, name_offset, owner_id, member,
                   "an authored coordinate: place it by " + placement_spelling(kind));
            valid = false;
            continue;
        }
        if (member == "name") {
            // As a span's: lowercase letters, digits and single '-'.
            if (!written.empty() && !registered_from_kebab(written)) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member,
                       "a geometry name is lowercase letters, digits and single '-'");
                valid = false;
            }
            declaration.name = std::string(written);
            continue;
        }
        if (member == "classes") {
            for (const std::string_view word : geometry_words(written)) {
                declaration.classes.push_back(std::string(word));
            }
            continue;
        }
        if (member == "width" || member == "depth" || member == "outset") {
            const std::optional<LengthPercentage> length = read_geometry_length(written, member != "depth");
            if (!length) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member,
                       member == "depth" ? "one length in px, em, rem or dpx, a spacing name or 0"
                                         : "one length in px, em, rem, % or dpx, a spacing name or 0");
                valid = false;
                continue;
            }
            if (member == "width") {
                declaration.width = *length;
            } else if (member == "depth") {
                declaration.depth = *length;
            } else {
                declaration.outset = *length;
            }
            continue;
        }
        const std::optional<GeometryPlacement> placed = placement_attribute(member);
        if (!placed) {
            report(DiagnosticCode::form_geometry_invalid, name_offset, owner_id, member,
                   "not an attribute of a " + std::string(kind_name));
            valid = false;
            continue;
        }
        if ((geometry_kind_placements(kind) & geometry_placement_bit(*placed)) == 0U) {
            report(DiagnosticCode::form_geometry_invalid, name_offset, owner_id, member,
                   "a " + std::string(kind_name) + " is placed by " + placement_spelling(kind));
            valid = false;
            continue;
        }
        if ((type.geometry_placements & geometry_placement_bit(*placed)) == 0U) {
            report(DiagnosticCode::form_geometry_invalid, name_offset, owner_id, member,
                   type.name + "'s layout has no " + std::string(member));
            valid = false;
            continue;
        }
        if (placement && !(*placement == *placed && *placed == GeometryPlacement::points)) {
            report(DiagnosticCode::form_geometry_invalid, name_offset, owner_id, member, "a second placement");
            valid = false;
            continue;
        }
        placement = *placed;
        switch (*placed) {
        case GeometryPlacement::fill:
            if (written != "content") {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member, "fill=\"content\"");
                valid = false;
            }
            break;
        case GeometryPlacement::area:
            declaration.area = std::string(written);
            if (!registered_from_kebab(written)) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member, "a grid area's name");
                valid = false;
            }
            break;
        case GeometryPlacement::around:
        case GeometryPlacement::between:
        case GeometryPlacement::under:
        case GeometryPlacement::control: {
            for (const std::string_view word : geometry_words(written)) {
                declaration.references.push_back(std::string(word));
            }
            const std::size_t count = declaration.references.size();
            const bool counted = *placed == GeometryPlacement::between ? count == 2U
                                 : *placed == GeometryPlacement::control ? count == 1U
                                                                         : count >= 1U;
            if (!counted) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member,
                       *placed == GeometryPlacement::between ? "two children's stable IDs"
                       : *placed == GeometryPlacement::control ? "one child's stable ID"
                                                               : "children's stable IDs");
                valid = false;
            }
            break;
        }
        case GeometryPlacement::edge: {
            const std::optional<GeometrySide> side = read_geometry_side(written);
            if (!side) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member,
                       "top, bottom, start or end");
                valid = false;
                break;
            }
            declaration.side = *side;
            break;
        }
        case GeometryPlacement::gaps: {
            const std::optional<GeometryGaps> gaps = read_geometry_gaps(written);
            if (!gaps) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member, "rows, columns or both");
                valid = false;
                break;
            }
            declaration.gaps = *gaps;
            break;
        }
        case GeometryPlacement::line: {
            // One whole number from 1.
            const std::vector<std::string_view> words = geometry_words(written);
            std::uint32_t line = 0U;
            bool whole = words.size() == 1U;
            if (whole) {
                for (const char character : words[0]) {
                    if (character < '0' || character > '9' || line > maximum_grid_span_extent) {
                        whole = false;
                        break;
                    }
                    line = line * 10U + static_cast<std::uint32_t>(character - '0');
                }
            }
            if (!whole || line == 0U || line > maximum_grid_span_extent) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member, "a line number from 1");
                valid = false;
                break;
            }
            declaration.line = line;
            break;
        }
        case GeometryPlacement::points: {
            if (geometry_written_as_number(written)) {
                report(DiagnosticCode::form_geometry_invalid, value_offset, owner_id, member,
                       "an authored coordinate: name a child's point");
                valid = false;
                break;
            }
            const std::optional<GeometryPoint> point = read_geometry_point(written);
            if (!point) {
                report(DiagnosticCode::form_value_invalid, value_offset, owner_id, member,
                       "[<id>:]<corner, side or center> [<n>%]");
                valid = false;
                break;
            }
            if (member == "from") {
                declaration.from = *point;
                from_written = true;
            } else {
                declaration.to = *point;
                to_written = true;
            }
            break;
        }
        default:
            // A value outside the enumeration: the fallback after the switch.
            break;
        }
    }
    declaration.placement = placement.value_or(GeometryPlacement::fill);
    const bool both_ends = declaration.placement != GeometryPlacement::points || (from_written && to_written);
    if (valid && (!placement || !both_ends)) {
        report(DiagnosticCode::form_geometry_invalid, start, owner_id, kind_name,
               "a " + std::string(kind_name) + " is placed by " + placement_spelling(kind));
        valid = false;
    }
    if (!valid) {
        return;
    }
    // The container's own checks (names, classes, lengths), where the
    // model can make them; references are checked after the walk.
    const GeometryOutcome checked = check_geometry_declaration(declaration, type.geometry_placements);
    if (checked == GeometryOutcome::name_invalid) {
        report(DiagnosticCode::form_value_invalid, start, owner_id, "classes", "style class names");
        return;
    }
    if (checked == GeometryOutcome::length_invalid) {
        report(DiagnosticCode::form_value_invalid, start, owner_id, kind_name, "finite lengths, a nonnegative width");
        return;
    }
    FormGeometry record{};
    record.owner = owner;
    record.declaration = std::move(declaration);
    record.element = index;
    record.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(start)});
    scratch.geometry.push_back(std::move(record));
}

namespace {

// One container's geometry so far: the names written, the named wells among
// them, and its children's stable IDs, each found by one lookup. The views
// borrow the model's strings, which stay put while it is checked.
struct OwnerGeometry final {
    std::unordered_set<std::string_view> names{};
    std::unordered_set<std::string_view> wells{};
    std::unordered_set<std::string_view> children{};
};

} // namespace

void ModelBuilder::check_geometry(const FormModel& scratch) {
    const std::vector<FormGeometry>& geometry = scratch.geometry;
    std::unordered_map<std::uint32_t, OwnerGeometry> owners{};
    for (std::size_t later = 0U; later < geometry.size(); ++later) {
        const FormGeometry& object = geometry[later];
        const GeometryDeclaration& declaration = object.declaration;
        const FormObject& owner = scratch.objects[object.owner.value];
        const bool first_of_owner = !owners.contains(object.owner.value);
        OwnerGeometry& earlier = owners[object.owner.value];
        if (first_of_owner) {
            for (const ObjectIndex index : owner.children) {
                earlier.children.insert(scratch.objects[index.value].stable_id);
            }
        }
        if (!declaration.name.empty() && earlier.names.contains(declaration.name)) {
            report_at(DiagnosticCode::form_member_repeated, object.position, owner.stable_id, declaration.name,
                      "a geometry name");
        }
        const bool wells_named = declaration.placement == GeometryPlacement::around ||
                                 declaration.placement == GeometryPlacement::points;
        std::vector<std::string_view> named{};
        for (const std::string& reference : declaration.references) {
            named.push_back(reference);
        }
        if (declaration.placement == GeometryPlacement::points) {
            if (!declaration.from.target.empty()) {
                named.push_back(declaration.from.target);
            }
            if (!declaration.to.target.empty()) {
                named.push_back(declaration.to.target);
            }
        }
        for (const std::string_view reference : named) {
            const bool child = earlier.children.contains(reference);
            const bool well = wells_named && earlier.wells.contains(reference);
            if (!child && !well) {
                report_at(DiagnosticCode::form_geometry_invalid, object.position, owner.stable_id,
                          geometry_kind_name(declaration.kind),
                          std::string(reference) +
                              (wells_named ? " is no child nor earlier well" : " is no child"));
            }
        }
        if (!declaration.name.empty()) {
            earlier.names.insert(declaration.name);
            if (declaration.kind == GeometryKind::well) {
                earlier.wells.insert(declaration.name);
            }
        }
    }
}

void ModelBuilder::read_attribute(std::uint32_t index, std::uint32_t attribute, ObjectIndex owner,
                                  WrittenNames& written_names, FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const std::string_view written = detail::xml_attribute_name(document_, element, attribute);
    const std::string_view text = detail::xml_attribute_value(document_, element, attribute);
    const std::size_t name_offset = attribute_offset(index, attribute);
    const FormObject& object = scratch.objects[owner.value];
    const std::string_view stable_id = object.stable_id;
    // An object of an unknown type has been reported once; its members
    // are not checked.
    if (object.schema_type >= schema_.types.size()) {
        return;
    }
    const FormSchemaType& type = schema_.types[object.schema_type];
    // A name the object's type lacks may be one its parent provides to its
    // children (attached properties, study section 10). A root has no
    // parent, and a parent of an unknown type provides nothing.
    const FormSchemaType* parent_type = nullptr;
    if (object.parent) {
        const std::size_t parent_schema_type = scratch.objects[(*object.parent).value].schema_type;
        if (parent_schema_type < schema_.types.size()) {
            parent_type = &schema_.types[parent_schema_type];
        }
    }
    const std::optional<std::string> registered = registered_from_kebab(written);
    std::optional<std::size_t> property{};
    FormPropertyProvider provider = FormPropertyProvider::object_type;
    if (registered) {
        property = resolve_property(type.properties, *registered);
        if (!property && parent_type != nullptr) {
            property = resolve_property((*parent_type).child_properties, *registered);
            provider = FormPropertyProvider::parent_type;
        }
    }
    // A renamed property is refused with its new spelling (E820), whether
    // or not the type still stores it under the old name.
    if (registered) {
        for (const RenamedProperty& renamed : renamed_properties.view()) {
            if (*registered != renamed.registered) {
                continue;
            }
            report(DiagnosticCode::form_property_renamed, name_offset, stable_id, written,
                   std::string(renamed.detail));
            return;
        }
    }
    // A handler reference is refused (E816); a property whose name begins
    // with "on" (a ToggleSwitch's on_text) is not one. A mockup's document
    // declares handlers that record themselves instead.
    if (!property && written.starts_with(handler_prefix) && options_.admit_handlers) {
        read_handler(written, text, name_offset, owner, type, scratch);
        return;
    }
    if (!property && written.starts_with(handler_prefix)) {
        report(DiagnosticCode::form_handler_removed, name_offset, stable_id, written,
               "a form names no program code: attach the behavior from program logic");
        return;
    }
    if (!property) {
        const std::string detail = parent_type == nullptr
            ? type.name
            : "neither " + type.name + " nor its parent's type " + (*parent_type).name + " provides it";
        report(DiagnosticCode::form_property_unknown, name_offset, stable_id, written, detail);
        return;
    }
    const PropertyDescriptor& descriptor = provider == FormPropertyProvider::object_type
        ? type.properties[*property]
        : (*parent_type).child_properties[*property];
    if (!descriptor.writable) {
        report(DiagnosticCode::form_property_read_only, name_offset, stable_id, written, {});
        return;
    }
    // A form is ontological: a font or a colour belongs to the project
    // theme, reached through `classes` (owner, 2026-11-04). A content value
    // (the font a TypographySpecimen shows) is not presentation.
    if (!descriptor.content_value && descriptor.kind == BindingValueKind::font) {
        report(DiagnosticCode::form_presentation_property, name_offset, stable_id, written,
               "set it in the project theme (font-family, font-size, font-weight, font-style, "
               "letter-spacing) on a class the object names in `classes`");
        return;
    }
    if (!descriptor.content_value && descriptor.kind == BindingValueKind::color) {
        report(DiagnosticCode::form_presentation_property, name_offset, stable_id, written,
               "set it in the project theme (color, background, border-color) on a class the object "
               "names in `classes`");
        return;
    }
    if (provider == FormPropertyProvider::object_type &&
        refuse_bounds_in_flow(scratch, object, descriptor, name_offset, written)) {
        return;
    }
    // XML refuses an attribute written twice; a registered name reached by
    // two spellings is the same member written twice.
    if (!written_names.remember(descriptor.name)) {
        report(DiagnosticCode::form_member_repeated, name_offset, stable_id, written, {});
        return;
    }
    FormProperty record{};
    record.object = owner;
    record.provider = provider;
    record.schema_property = *property;
    record.attribute = attribute;
    record.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(name_offset)});
    // A form root's client size may be the word `content` (form_model.hpp,
    // The window's size), held as that text; two numbers read below.
    const bool window_size = !object.parent && type.name == form_root_type_name && descriptor.name == "client_size";
    if (window_size && xml_trimmed(text) == form_client_size_content) {
        record.value = BindingValue{std::string(form_client_size_content)};
        scratch.properties.push_back(std::move(record));
        return;
    }
    ValueReading reading{};
    if (descriptor.kind == BindingValueKind::text) {
        // The whole value is the text (form_model.hpp); a form's button
        // properties name an object, which check_form_root checks.
        reading.value = convert_property_value(BindingValue{std::string(text)}, descriptor);
        if (!reading.value) {
            report(DiagnosticCode::form_value_invalid, value_start(index, attribute), stable_id, written, {});
            return;
        }
        if (!layout_style_admitted(type, parent_type, provider, descriptor, text, name_offset, stable_id, written)) {
            return;
        }
    } else if (descriptor.kind == BindingValueKind::image) {
        // An image resource of the application by its name (form_model.hpp,
        // Images), held as that text; the loader and the generated code
        // resolve it when the object is made.
        const std::string_view name = xml_trimmed(text);
        if (!icon_identifier_valid(name)) {
            report(DiagnosticCode::form_value_invalid, value_start(index, attribute), stable_id, written,
                   "an image is named by its resource name: segments of lowercase letters, digits and dashes "
                   "joined by '.'");
            return;
        }
        reading.value = BindingValue{std::string(name)};
    } else if (descriptor.kind == BindingValueKind::collection) {
        reading = text_collection_value(text, descriptor, index, attribute);
    } else {
        if (!load_value(index, attribute, text, stable_id, written)) {
            return;
        }
        reading = read_value(descriptor);
    }
    if (reading.not_expressible) {
        report(DiagnosticCode::not_yet_built, value_start(index, attribute), stable_id, written,
               "a value of this kind");
        return;
    }
    if (!reading.value && !reading.refused_escape.empty()) {
        report(DiagnosticCode::form_escape_invalid, reading.offending, stable_id, written, reading.refused_escape);
        return;
    }
    if (!reading.value) {
        // Text and collection readings carry a source offset; the others a
        // token of the loaded value.
        const bool offset_form =
            descriptor.kind == BindingValueKind::text || descriptor.kind == BindingValueKind::collection;
        const std::size_t offending = offset_form ? reading.offending : token_offset(reading.offending);
        report(DiagnosticCode::form_value_invalid, offending, stable_id, written, {});
        return;
    }
    record.value = std::move(*reading.value);
    scratch.properties.push_back(std::move(record));
}

namespace {

// A number property's value as a double; none for any other value.
std::optional<double> number_of_value(const BindingValue& value) noexcept {
    if (const double* const real = std::get_if<double>(&value)) {
        return *real;
    }
    if (const std::int64_t* const signed_integer = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*signed_integer);
    }
    if (const std::uint64_t* const unsigned_integer = std::get_if<std::uint64_t>(&value)) {
        return static_cast<double>(*unsigned_integer);
    }
    return std::nullopt;
}

// A bound as the detail writes it: shortest round-trip form.
std::string bound_text(const double bound) {
    std::array<char, 32> buffer{};
    const std::to_chars_result written = std::to_chars(buffer.data(), std::to_address(buffer.end()), bound);
    const std::string text(buffer.data(), written.ptr);
    return text;
}

} // namespace

std::optional<double> ModelBuilder::object_number(const FormModel& scratch, const ObjectIndex object,
                                                  const std::string_view name) const {
    for (const FormProperty& property : scratch.properties) {
        if (property.object.value != object.value || property.provider != FormPropertyProvider::object_type ||
            property.binding.has_value()) {
            continue;
        }
        const PropertyDescriptor& descriptor = form_property_descriptor(schema_, scratch, property);
        if (descriptor.name == name) {
            const std::optional<double> written = number_of_value(property.value);
            return written;
        }
    }
    const FormSchemaType& type = schema_.types[scratch.objects[object.value].schema_type];
    for (const PropertyDescriptor& descriptor : type.properties) {
        if (descriptor.name == name && descriptor.default_value.has_value()) {
            const std::optional<double> fallback = number_of_value(*descriptor.default_value);
            return fallback;
        }
    }
    return std::nullopt;
}

void ModelBuilder::check_ranges(const FormModel& scratch) {
    for (const FormProperty& property : scratch.properties) {
        if (property.binding.has_value()) {
            continue;
        }
        const std::optional<double> value = number_of_value(property.value);
        if (!value.has_value()) {
            continue;
        }
        const PropertyDescriptor& descriptor = form_property_descriptor(schema_, scratch, property);
        const PropertyRangeBounds* const bounds = descriptor.range.bounds();
        if (bounds == nullptr || ((*bounds).none.has_value() && *value == *(*bounds).none)) {
            continue;
        }
        // The bounds as they apply to this object: a named property's value
        // stands for the numeric bound it names.
        double minimum = (*bounds).minimum;
        double maximum = (*bounds).maximum;
        bool maximum_exclusive = (*bounds).maximum_exclusive;
        if (!(*bounds).minimum_property.empty()) {
            const std::optional<double> named = object_number(scratch, property.object, (*bounds).minimum_property);
            if (named.has_value()) {
                minimum = std::max(minimum, *named);
            }
        }
        if (!(*bounds).maximum_property.empty() && !(*bounds).read_against_count) {
            const std::optional<double> named = object_number(scratch, property.object, (*bounds).maximum_property);
            if (named.has_value() && *named <= maximum) {
                maximum = *named;
                maximum_exclusive = (*bounds).maximum_property_exclusive;
            }
        }
        const bool below = (*bounds).minimum_exclusive ? *value <= minimum : *value < minimum;
        const bool above = maximum_exclusive ? *value >= maximum : *value > maximum;
        if (!below && !above) {
            continue;
        }
        const std::string_view stable_id = scratch.objects[property.object.value].stable_id;
        std::string written = descriptor.name;
        std::replace(written.begin(), written.end(), '_', '-');
        report_at(DiagnosticCode::form_value_invalid, property.position, stable_id, written,
                  "outside " + bound_text(minimum) + " to " + bound_text(maximum));
    }
}

bool ModelBuilder::layout_style_admitted(const FormSchemaType& type, const FormSchemaType* parent_type,
                                         const FormPropertyProvider provider, const PropertyDescriptor& descriptor,
                                         const std::string_view text, const std::size_t name_offset,
                                         const std::string_view stable_id, const std::string_view written) {
    // A panel's own `style`, or the `item_style` its child writes.
    FormStyleCheck check{};
    std::string_view child_type{};
    if (provider == FormPropertyProvider::object_type && descriptor.name == "style") {
        check = type.check_style;
    } else if (provider == FormPropertyProvider::parent_type && descriptor.name == "item_style" &&
               parent_type != nullptr) {
        check = (*parent_type).check_style;
        child_type = type.name;
    }
    if (check == nullptr) {
        return true;
    }
    theme_language::ThemeDiagnosticList diagnostics{};
    const std::string refusal = check(descriptor.name, text, child_type, diagnostics);
    const std::span<const ThemeDiagnostic> records = diagnostics.records();
    for (const ThemeDiagnostic& diagnostic : records) {
        std::string detail(theme_language::diagnostic_code_name(diagnostic.code));
        detail.append(" at ");
        detail.append(std::to_string(diagnostic.position.line.value));
        detail.push_back(':');
        detail.append(std::to_string(diagnostic.position.column.value));
        if (!diagnostic.property.empty()) {
            detail.append(" (");
            detail.append(diagnostic.property);
            detail.push_back(')');
        }
        if (!diagnostic.detail.empty()) {
            detail.append(": ");
            detail.append(diagnostic.detail);
        }
        report(DiagnosticCode::form_layout_style_refused, name_offset, stable_id, written, std::move(detail));
    }
    if (!records.empty()) {
        return false;
    }
    if (!refusal.empty()) {
        report(DiagnosticCode::form_layout_style_refused, name_offset, stable_id, written, refusal);
        return false;
    }
    return true;
}

bool ModelBuilder::load_value(std::uint32_t index, std::uint32_t attribute, std::string_view text,
                              std::string_view rule, std::string_view property) {
    const stxlib::xml::AttributeLocation where = document_.attribute_location(stxlib::xml::NodeRef{index}, attribute);
    text_ = text;
    value_offset_ = where.value_offset;
    value_as_written_ = where.value_end - where.value_offset == text.size();
    value_diagnostics_.clear();
    ThemeSource value_source{};
    value_source.file = source_.file;
    value_source.text = text;
    static_cast<void>(theme_language::tokenize_theme_sheet(value_source, value_buffer_, value_lines_,
                                                           value_diagnostics_));
    if (value_diagnostics_.error_count() == 0U) {
        return true;
    }
    const ThemeDiagnostic& first = value_diagnostics_.records()[0];
    std::string detail = std::string(theme_language::diagnostic_code_name(first.code));
    const std::size_t offset = value_as_written_ ? value_offset_ + first.position.offset.value : value_offset_;
    report(DiagnosticCode::form_value_invalid, offset, rule, property, std::move(detail));
    return false;
}

ValueTokens ModelBuilder::value_tokens() const noexcept {
    ValueTokens value{};
    for (std::uint32_t index = 0U; index < tokens_.size(); ++index) {
        if (is_trivia(tokens_[index].kind)) {
            continue;
        }
        if (!value.indices.push(index)) {
            value.overflowed = true;
            return value;
        }
    }
    return value;
}

ValueReading ModelBuilder::read_value(const PropertyDescriptor& descriptor) const {
    ValueReading reading{};
    const ValueTokens value = value_tokens();
    reading.offending = value.count() == 0U ? static_cast<std::uint32_t>(tokens_.size()) : value.at(0);
    if (value.count() == 0U || value.overflowed) {
        return reading;
    }
    const std::optional<BindingValue> candidate = candidate_value(value, descriptor, reading);
    if (!candidate) {
        return reading;
    }
    // The descriptor's own rules: ranges, standard values.
    reading.value = convert_property_value(*candidate, descriptor);
    return reading;
}

std::optional<BindingValue> ModelBuilder::candidate_value(const ValueTokens& value,
                                                          const PropertyDescriptor& descriptor,
                                                          ValueReading& reading) const {
    const std::uint32_t first = value.at(0);
    switch (descriptor.kind) {
    case BindingValueKind::boolean: return boolean_value(value);
    case BindingValueKind::signed_integer:
    case BindingValueKind::unsigned_integer: return integer_value(value, descriptor.kind);
    case BindingValueKind::number: {
        if (value.count() != 1U) {
            return std::nullopt;
        }
        const std::optional<double> number = number_at(first);
        if (!number) {
            return std::nullopt;
        }
        return BindingValue{*number};
    }
    case BindingValueKind::point:
    case BindingValueKind::size:
    case BindingValueKind::rectangle:
    case BindingValueKind::insets: return geometry_value(value, descriptor.kind, reading);
    case BindingValueKind::color: {
        if (value.count() != 1U) {
            return std::nullopt;
        }
        const std::optional<Color> color = color_at(first);
        if (!color) {
            return std::nullopt;
        }
        return BindingValue{*color};
    }
    case BindingValueKind::enumeration: {
        if (!descriptor.enumeration) {
            return std::nullopt;
        }
        std::uint32_t offending = first;
        const std::optional<BindingValue> choice = enumeration_from(value, descriptor, offending);
        reading.offending = offending;
        return choice;
    }
    case BindingValueKind::font: return font_value(value, reading);
    // Read from the attribute's text by read_attribute, never here.
    case BindingValueKind::text:
    case BindingValueKind::collection: return std::nullopt;
    case BindingValueKind::null:
    case BindingValueKind::image:
    case BindingValueKind::object:
        reading.not_expressible = true;
        return std::nullopt;
    }
    // A kind outside the enumeration: no value of it can be written.
    return std::nullopt;
}

// A collection of text (owner decision FD6-4): items separated by
// whitespace, for a property whose default is a text collection; its item
// type is the default's. An item that begins with a quote is a form string
// up to its closing quote. `offending` is a source offset.
ValueReading ModelBuilder::text_collection_value(std::string_view text, const PropertyDescriptor& descriptor,
                                                 std::uint32_t index, std::uint32_t attribute) const {
    ValueReading reading{};
    const std::size_t start = value_start(index, attribute);
    const stxlib::xml::AttributeLocation where = document_.attribute_location(stxlib::xml::NodeRef{index}, attribute);
    const bool as_written = where.value_end - where.value_offset == text.size();
    reading.offending = static_cast<std::uint32_t>(start);
    const PropertyCollectionValue* model = nullptr;
    if (descriptor.default_value) {
        model = std::get_if<PropertyCollectionValue>(&*descriptor.default_value);
    }
    if (model == nullptr || !*model || (*model).item_kind() != BindingValueKind::text) {
        reading.not_expressible = true;
        return reading;
    }
    std::vector<BindingValue> items{};
    std::size_t position = 0U;
    while (position < text.size()) {
        if (xml_space(text[position])) {
            ++position;
            continue;
        }
        const std::size_t item_start = position;
        const char quote = text[position];
        if (quote != '"' && quote != '\'') {
            while (position < text.size() && !xml_space(text[position])) {
                ++position;
            }
            items.emplace_back(std::string(text.substr(item_start, position - item_start)));
            continue;
        }
        // A quoted item: to the matching quote, a backslash escaping the
        // byte after it; it must end the item.
        ++position;
        while (position < text.size() && text[position] != quote) {
            if (text[position] == '\\') {
                ++position;
            }
            ++position;
        }
        const bool closed = position < text.size();
        if (closed) {
            ++position;
        }
        const bool separated = position >= text.size() || xml_space(text[position]);
        const std::size_t offset = as_written ? start + item_start : start;
        reading.offending = static_cast<std::uint32_t>(offset);
        if (!closed || !separated) {
            return reading;
        }
        FormStringReading item = read_form_string(text.substr(item_start, position - item_start));
        if (!item.valid) {
            reading.refused_escape = std::move(item.escape);
            return reading;
        }
        items.emplace_back(std::move(item.text));
    }
    if (items.empty()) {
        reading.offending = static_cast<std::uint32_t>(start);
        return reading;
    }
    BindingValue collection{
        make_property_collection(std::string((*model).item_type_name()), BindingValueKind::text, std::move(items))};
    reading.value = convert_property_value(collection, descriptor);
    return reading;
}

std::size_t ModelBuilder::value_start(std::uint32_t index, std::uint32_t attribute) const noexcept {
    const std::size_t offset = document_.attribute_location(stxlib::xml::NodeRef{index}, attribute).value_offset;
    return offset;
}

std::size_t ModelBuilder::token_offset(std::uint32_t token) const noexcept {
    if (!value_as_written_) {
        return value_offset_;
    }
    const std::size_t inside = token < tokens_.size() ? tokens_[token].offset.value : text_.size();
    const std::size_t offset = value_offset_ + inside;
    return offset;
}

void ModelBuilder::read_handler(std::string_view written, std::string_view value, std::size_t name_offset,
                                ObjectIndex owner, const FormSchemaType& type, FormModel& scratch) {
    const std::string_view interaction_written = written.substr(handler_prefix.size());
    const std::optional<std::string> registered = registered_from_kebab(interaction_written);
    FormHandler handler{};
    handler.object = owner;
    handler.interaction = registered ? *registered : std::string(interaction_written);
    handler.handler = value.empty() ? std::string(written) : std::string(value);
    for (const std::string& declared : type.interactions) {
        if (declared == handler.interaction) {
            handler.raised = true;
        }
    }
    handler.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(name_offset)});
    scratch.handlers.push_back(std::move(handler));
}

std::size_t ModelBuilder::element_offset(std::uint32_t index) const noexcept {
    const std::size_t offset = document_.location(stxlib::xml::NodeRef{index}).start_offset;
    return offset;
}

std::size_t ModelBuilder::attribute_offset(std::uint32_t index, std::uint32_t attribute) const noexcept {
    const std::size_t offset = document_.attribute_location(stxlib::xml::NodeRef{index}, attribute).name_offset;
    return offset;
}

void ModelBuilder::report(DiagnosticCode code, std::size_t offset, std::string_view rule, std::string_view property,
                          std::string detail) {
    const theme_language::SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(offset)});
    report_at(code, position, rule, property, std::move(detail));
}

void ModelBuilder::report_at(DiagnosticCode code, theme_language::SourcePosition position, std::string_view rule,
                             std::string_view property, std::string detail) {
    ThemeDiagnostic diagnostic{};
    diagnostic.code = code;
    diagnostic.file = std::string(source_.file);
    diagnostic.position = position;
    diagnostic.rule = std::string(rule);
    diagnostic.property = std::string(property);
    diagnostic.detail = std::move(detail);
    diagnostics_.add(std::move(diagnostic));
    defective_ = true;
}

std::optional<std::uint32_t> ModelBuilder::span_number(const ValueTokens& value, std::size_t position,
                                                       std::uint32_t minimum) const {
    const std::uint32_t index = value.at(position);
    if (tokens_[index].kind != TokenKind::number) {
        return std::nullopt;
    }
    const ThemeNumber& number = numbers_[tokens_[index].number];
    // A coordinate ends before the limit; an extent may reach it.
    const double maximum = static_cast<double>(maximum_grid_span_extent) - (minimum == 0U ? 1.0 : 0.0);
    if (!number.integer || number.value < static_cast<double>(minimum) || number.value > maximum) {
        return std::nullopt;
    }
    const std::uint32_t whole = static_cast<std::uint32_t>(number.value);
    return whole;
}

void ModelBuilder::read_bind(std::uint32_t index, ObjectIndex owner, WrittenNames& written_names,
                             FormModel& scratch) {
    const stxlib::xml::NodeRef element{index};
    const FormObject& object = scratch.objects[owner.value];
    const std::string_view stable_id = object.stable_id;
    const std::size_t start = element_offset(index);
    // An object of an unknown type has been reported once; its bindings
    // are not checked.
    if (object.schema_type >= schema_.types.size()) {
        return;
    }
    const FormSchemaType& type = schema_.types[object.schema_type];
    bool valid = true;
    if (detail::xml_has_element_children(document_, element) ||
        !xml_space_only(detail::xml_element_text(document_, element))) {
        report(DiagnosticCode::form_children_not_admitted, start, stable_id, form_bind_type_name,
               "a bind holds no elements and no text");
        valid = false;
    }
    // The attributes by name; XML refuses one written twice.
    BindAttributes attributes{};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, element, attribute);
        if (name == form_bind_property_attribute) {
            attributes.property = attribute;
        } else if (name == form_bind_source_attribute) {
            attributes.source = attribute;
        } else if (name == form_bind_field_attribute) {
            attributes.field = attribute;
        } else if (name == form_bind_mode_attribute) {
            attributes.mode = attribute;
        } else if (name == form_bind_update_attribute) {
            attributes.update = attribute;
        } else if (name == form_bind_converter_attribute) {
            attributes.converter = attribute;
        } else {
            report(DiagnosticCode::form_binding_option_invalid, attribute_offset(index, attribute), stable_id, name,
                   "a bind writes property, to, field, mode, update and converter");
            valid = false;
        }
    }
    if (!attributes.property) {
        report(DiagnosticCode::form_binding_invalid, start, stable_id, form_bind_type_name,
               "a bind names the property it binds");
        return;
    }
    const std::uint32_t property_attribute = *attributes.property;
    const std::string_view written = detail::xml_attribute_value(document_, element, property_attribute);
    const std::size_t property_offset = value_start(index, property_attribute);
    // The property, which the object's own type lists: a property the
    // parent provides, and the form's window properties, are not bound.
    const FormSchemaType* parent_type = nullptr;
    if (object.parent) {
        const std::size_t parent_schema_type = scratch.objects[(*object.parent).value].schema_type;
        if (parent_schema_type < schema_.types.size()) {
            parent_type = &schema_.types[parent_schema_type];
        }
    }
    const std::optional<std::string> registered = registered_from_kebab(written);
    const std::optional<std::size_t> property =
        registered ? resolve_property(type.properties, *registered) : std::nullopt;
    if (registered) {
        for (const RenamedProperty& renamed : renamed_properties.view()) {
            if (*registered != renamed.registered) {
                continue;
            }
            report(DiagnosticCode::form_property_renamed, property_offset, stable_id, written,
                   std::string(renamed.detail));
            return;
        }
    }
    if (!property) {
        const bool provided = registered && parent_type != nullptr &&
                              resolve_property((*parent_type).child_properties, *registered).has_value();
        if (provided) {
            report(DiagnosticCode::form_binding_invalid, property_offset, stable_id, written,
                   "a property the parent provides is not bound");
        } else {
            report(DiagnosticCode::form_property_unknown, property_offset, stable_id, written, type.name);
        }
        return;
    }
    const PropertyDescriptor& descriptor = type.properties[*property];
    if (!object.parent && type.name == form_root_type_name) {
        report(DiagnosticCode::form_binding_invalid, property_offset, stable_id, written,
               "the form's window properties are not bound");
        return;
    }
    if (!descriptor.writable) {
        report(DiagnosticCode::form_property_read_only, property_offset, stable_id, written, {});
        return;
    }
    // A presentation property belongs to the theme, bound or not.
    const bool presentation = !descriptor.content_value &&
                              (descriptor.kind == BindingValueKind::font || descriptor.kind == BindingValueKind::color);
    if (presentation) {
        report(DiagnosticCode::form_presentation_property, property_offset, stable_id, written,
               "set it in the project theme on a class the object names in `classes`");
        return;
    }
    if (!descriptor.bindable) {
        report(DiagnosticCode::form_binding_invalid, property_offset, stable_id, written,
               "the property is not bindable");
        return;
    }
    if (refuse_bounds_in_flow(scratch, object, descriptor, property_offset, written)) {
        return;
    }
    // Written as an attribute too, or bound by an earlier bind.
    if (!written_names.remember(descriptor.name)) {
        report(DiagnosticCode::form_member_repeated, property_offset, stable_id, written, {});
        return;
    }
    std::optional<FormBinding> binding =
        read_binding(index, attributes, type, descriptor, stable_id, written);
    if (!binding || !valid) {
        return;
    }
    (*binding).element = index;
    FormProperty record{};
    record.object = owner;
    record.provider = FormPropertyProvider::object_type;
    record.schema_property = *property;
    record.attribute = property_attribute;
    record.position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(start)});
    record.binding = std::move(binding);
    scratch.properties.push_back(std::move(record));
}

std::optional<FormBinding> ModelBuilder::read_binding(std::uint32_t index, const BindAttributes& attributes, const FormSchemaType& type,
                                                      const PropertyDescriptor& descriptor,
                                                      const std::string_view stable_id,
                                                      const std::string_view written) {
    const stxlib::xml::NodeRef element{index};
    FormBinding binding{};
    binding.direction = descriptor.binding_direction;
    const std::size_t start = element_offset(index);
    if (!attributes.source) {
        report(DiagnosticCode::form_binding_invalid, start, stable_id, written,
               "a bind names its source: to=\"<member>\"");
        return std::nullopt;
    }
    const std::string_view source = detail::xml_attribute_value(document_, element, *attributes.source);
    if (!cpp_identifier(source)) {
        report(DiagnosticCode::form_binding_invalid, value_start(index, *attributes.source), stable_id, written,
               "the binding's source is one C++ identifier");
        return std::nullopt;
    }
    binding.source = std::string(source);
    if (attributes.field) {
        const std::string_view field = detail::xml_attribute_value(document_, element, *attributes.field);
        if (field.empty()) {
            report(DiagnosticCode::form_binding_invalid, value_start(index, *attributes.field), stable_id, written,
                   "the binding's field is empty");
            return std::nullopt;
        }
        binding.field = std::string(field);
    }
    if (attributes.mode) {
        const std::string_view mode = detail::xml_attribute_value(document_, element, *attributes.mode);
        const std::size_t mode_offset = value_start(index, *attributes.mode);
        if (mode == "one-way") {
            binding.direction = PropertyBindingDirection::one_way;
        } else if (mode == "two-way") {
            if (descriptor.binding_direction != PropertyBindingDirection::two_way) {
                report(DiagnosticCode::form_binding_option_invalid, mode_offset, stable_id, written,
                       "two-way applies to a property the user edits through the control");
                return std::nullopt;
            }
        } else {
            report(DiagnosticCode::form_binding_option_invalid, mode_offset, stable_id, written,
                   "mode is one-way or two-way");
            return std::nullopt;
        }
    }
    if (attributes.update) {
        const std::string_view update = detail::xml_attribute_value(document_, element, *attributes.update);
        const std::size_t update_offset = value_start(index, *attributes.update);
        if (update == "on-change") {
            binding.trigger = FormUpdateTrigger::on_change;
        } else if (update == "on-validate") {
            binding.trigger = FormUpdateTrigger::on_validate;
        } else {
            report(DiagnosticCode::form_binding_option_invalid, update_offset, stable_id, written,
                   "update is on-change or on-validate");
            return std::nullopt;
        }
        if (binding.field.empty() || descriptor.kind != BindingValueKind::text) {
            report(DiagnosticCode::form_binding_option_invalid, update_offset, stable_id, written,
                   "update applies to a text property bound to a field");
            return std::nullopt;
        }
        if (binding.direction != PropertyBindingDirection::two_way) {
            report(DiagnosticCode::form_binding_option_invalid, update_offset, stable_id, written,
                   "update applies to a two-way binding");
            return std::nullopt;
        }
    }
    // A named converter (FormConverter): one C++ identifier, the owner's
    // member the generated code passes, or the name a run-time load's
    // FormConverters gives; it converts a record field's value, so it
    // needs a field.
    if (attributes.converter) {
        const std::string_view converter = detail::xml_attribute_value(document_, element, *attributes.converter);
        const std::size_t converter_offset = value_start(index, *attributes.converter);
        if (!cpp_identifier(converter)) {
            report(DiagnosticCode::form_binding_option_invalid, converter_offset, stable_id, written,
                   "a converter is named by one C++ identifier");
            return std::nullopt;
        }
        if (binding.field.empty()) {
            report(DiagnosticCode::form_binding_option_invalid, converter_offset, stable_id, written,
                   "a converter converts a record field's value: bind a BindingSource field");
            return std::nullopt;
        }
        binding.converter = std::string(converter);
    }
    // The source's form against the property.
    const bool command_slot = form_command_bound(type, descriptor.name);
    if (command_slot) {
        if (attributes.field || attributes.mode) {
            report(DiagnosticCode::form_binding_invalid, start, stable_id, written,
                   "a Command is bound by its source alone");
            return std::nullopt;
        }
    } else if (binding.field.empty()) {
        const bool scalar = descriptor.kind == BindingValueKind::boolean ||
                            descriptor.kind == BindingValueKind::signed_integer ||
                            descriptor.kind == BindingValueKind::number;
        if (!scalar) {
            report(DiagnosticCode::form_binding_invalid, start, stable_id, written,
                   "no Value carries this property's kind: bind a BindingSource field");
            return std::nullopt;
        }
    }
    return binding;
}

std::optional<double> ModelBuilder::number_at(std::uint32_t index) const noexcept {
    const Token& token = tokens_[index];
    if (token.kind != TokenKind::number) {
        return std::nullopt;
    }
    const double value = numbers_[token.number].value;
    return value;
}

std::optional<Color> ModelBuilder::color_at(std::uint32_t index) const {
    const Token& token = tokens_[index];
    if (token.kind != TokenKind::hash) {
        return std::nullopt;
    }
    // The digits after '#'.
    const std::string_view digits = token_text(index).substr(1U);
    const std::size_t length = digits.size();
    const bool short_form = length == 3U || length == 4U;
    const bool long_form = length == 6U || length == 8U;
    if (!short_form && !long_form) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 4> channels{0U, 0U, 0U, 255U};
    const std::size_t channel_count = short_form ? length : length / 2U;
    // The digits not yet read: one per channel in the short form, two in the long.
    std::string_view rest = digits;
    for (std::size_t channel = 0U; channel < channel_count; ++channel) {
        if (short_form) {
            const std::optional<std::uint8_t> digit = hex_digit(rest.front());
            rest.remove_prefix(1U);
            if (!digit) {
                return std::nullopt;
            }
            channels[channel] = static_cast<std::uint8_t>(*digit * 17U);
        } else {
            const std::optional<std::uint8_t> high = hex_digit(rest.front());
            const std::optional<std::uint8_t> low = hex_digit(rest[1U]);
            rest.remove_prefix(2U);
            if (!high || !low) {
                return std::nullopt;
            }
            channels[channel] = static_cast<std::uint8_t>(*high * 16U + *low);
        }
    }
    const Color color{channels[0], channels[1], channels[2], channels[3]};
    return color;
}

std::optional<BindingValue> ModelBuilder::enumeration_from(const ValueTokens& value,
                                                           const PropertyDescriptor& descriptor,
                                                           std::uint32_t& offending) const {
    const PropertyEnumDescriptor& enumeration = *descriptor.enumeration;
    if (value.count() > 1U && !enumeration.flags) {
        offending = value.at(1);
        return std::nullopt;
    }
    std::int64_t combined{};
    for (std::size_t position = 0U; position < value.count(); ++position) {
        const std::uint32_t index = value.at(position);
        offending = index;
        if (tokens_[index].kind != TokenKind::ident) {
            return std::nullopt;
        }
        const std::optional<std::string> registered = registered_from_kebab(token_text(index));
        if (!registered) {
            return std::nullopt;
        }
        const PropertyEnumChoice* found = nullptr;
        for (const PropertyEnumChoice& choice : enumeration.choices) {
            if (choice.name == *registered) {
                found = &choice;
                break;
            }
        }
        if (found == nullptr) {
            return std::nullopt;
        }
        combined = value.count() == 1U ? (*found).value : (combined | (*found).value);
    }
    const std::optional<BindingValue> converted = convert_property_value(BindingValue{combined}, descriptor);
    return converted;
}

std::optional<BindingValue> ModelBuilder::boolean_value(const ValueTokens& value) const {
    const std::uint32_t first = value.at(0);
    if (value.count() != 1U || tokens_[first].kind != TokenKind::ident) {
        return std::nullopt;
    }
    const std::string_view word = token_text(first);
    if (word == "true") {
        return BindingValue{true};
    }
    if (word == "false") {
        return BindingValue{false};
    }
    return std::nullopt;
}

std::optional<BindingValue> ModelBuilder::integer_value(const ValueTokens& value, BindingValueKind kind) const {
    const std::uint32_t first = value.at(0);
    if (value.count() != 1U || tokens_[first].kind != TokenKind::number) {
        return std::nullopt;
    }
    const ThemeNumber& number = numbers_[tokens_[first].number];
    // The tokenizer's significant-digit bound keeps an integer exact in a
    // double; this range keeps it within both integer types.
    const bool in_range = number.value >= -9.0e15 && number.value <= 9.0e15;
    if (!number.integer || !in_range) {
        return std::nullopt;
    }
    const std::int64_t integer = static_cast<std::int64_t>(number.value);
    if (kind == BindingValueKind::signed_integer) {
        return BindingValue{integer};
    }
    if (integer < 0) {
        return std::nullopt;
    }
    return BindingValue{static_cast<std::uint64_t>(integer)};
}

// A font (owner decision FD6-3): `<role> <size> <weight> [italic]
// [spacing <n>]`, the role one of control, content and monospace, the size
// a positive number of logical pixels, the weight an integer from 1 to
// 1000, the letter spacing (FD6.3) a number of logical pixels from minus a
// quarter of the size to the size (valid_font_spec).
std::optional<BindingValue> ModelBuilder::font_value(const ValueTokens& value, ValueReading& reading) const {
    if (value.count() < 3U || value.count() > 6U) {
        reading.offending = value.at(value.count() - 1U);
        return std::nullopt;
    }
    FontSpec font{};
    const std::uint32_t role = value.at(0);
    reading.offending = role;
    if (tokens_[role].kind != TokenKind::ident) {
        return std::nullopt;
    }
    const std::string_view role_word = token_text(role);
    if (role_word == "control") {
        font.role = FontRole::control;
    } else if (role_word == "content") {
        font.role = FontRole::content;
    } else if (role_word == "monospace") {
        font.role = FontRole::monospace;
    } else {
        return std::nullopt;
    }
    reading.offending = value.at(1);
    const std::optional<double> size = number_at(value.at(1));
    if (!size || !(*size > 0.0) || *size > 4096.0) {
        return std::nullopt;
    }
    font.size = *size;
    reading.offending = value.at(2);
    const Token& weight_token = tokens_[value.at(2)];
    if (weight_token.kind != TokenKind::number) {
        return std::nullopt;
    }
    const ThemeNumber& weight = numbers_[weight_token.number];
    if (!weight.integer || weight.value < 1.0 || weight.value > 1000.0) {
        return std::nullopt;
    }
    font.weight = static_cast<std::uint16_t>(weight.value);
    std::size_t next = 3U;
    if (next < value.count()) {
        const std::uint32_t word = value.at(next);
        reading.offending = word;
        if (tokens_[word].kind != TokenKind::ident) {
            return std::nullopt;
        }
        if (token_text(word) == "italic") {
            font.italic = true;
            ++next;
        }
    }
    if (next < value.count()) {
        const std::uint32_t word = value.at(next);
        reading.offending = word;
        if (tokens_[word].kind != TokenKind::ident || token_text(word) != "spacing") {
            return std::nullopt;
        }
        if (next + 2U != value.count()) {
            reading.offending = value.at(value.count() - 1U);
            return std::nullopt;
        }
        reading.offending = value.at(next + 1U);
        const std::optional<double> spacing = number_at(value.at(next + 1U));
        if (!spacing) {
            return std::nullopt;
        }
        font.letter_spacing = *spacing;
        next += 2U;
    }
    if (next != value.count()) {
        reading.offending = value.at(next);
        return std::nullopt;
    }
    if (!valid_font_spec(font)) {
        return std::nullopt;
    }
    return BindingValue{font};
}

std::optional<BindingValue> ModelBuilder::geometry_value(const ValueTokens& value, BindingValueKind kind,
                                                         ValueReading& reading) const {
    std::array<double, 4> numbers{};
    // Insets and sizes take spacing names (gui-study item 22), each its
    // fixed length in logical pixels.
    const bool spaced = kind == BindingValueKind::insets || kind == BindingValueKind::size;
    for (std::size_t position = 0U; position < value.count() && position < numbers.size(); ++position) {
        const std::uint32_t word = value.at(position);
        const std::optional<Spacing> spacing = spaced && tokens_[word].kind == TokenKind::ident
            ? spacing_named(token_text(word)) : std::nullopt;
        if (spacing) {
            numbers[position] = spacing_length(*spacing);
            continue;
        }
        const std::optional<double> number = number_at(word);
        if (!number) {
            reading.offending = value.at(position);
            return std::nullopt;
        }
        numbers[position] = *number;
    }
    if (kind == BindingValueKind::point && value.count() == 2U) {
        return BindingValue{Point{numbers[0], numbers[1]}};
    }
    if (kind == BindingValueKind::size && value.count() == 2U) {
        return BindingValue{Size{numbers[0], numbers[1]}};
    }
    if (kind == BindingValueKind::rectangle && value.count() == 4U) {
        return BindingValue{Rect{numbers[0], numbers[1], numbers[2], numbers[3]}};
    }
    // Insets in CSS order: all; vertical and horizontal; top right bottom
    // left.
    if (kind == BindingValueKind::insets && value.count() == 1U) {
        return BindingValue{Insets{numbers[0], numbers[0], numbers[0], numbers[0]}};
    }
    if (kind == BindingValueKind::insets && value.count() == 2U) {
        return BindingValue{Insets{numbers[1], numbers[0], numbers[1], numbers[0]}};
    }
    if (kind == BindingValueKind::insets && value.count() == 4U) {
        return BindingValue{Insets{numbers[3], numbers[0], numbers[1], numbers[2]}};
    }
    // The wrong count: the last token written is the one too many, or the
    // one before the missing ones.
    reading.offending = value.at(value.count() - 1U);
    return std::nullopt;
}

std::string_view ModelBuilder::token_text(std::uint32_t index) const noexcept {
    const Token& token = tokens_[index];
    const std::string_view text = text_slice(text_, token.offset.value, token.length.value);
    return text;
}

} // namespace

bool form_geometry_element(std::string_view name) noexcept {
    return geometry_kind_named(name).has_value();
}

bool form_operator_element(std::string_view name) noexcept {
    return name == form_pair_type_name || name == form_run_type_name;
}

bool form_type_flows_children(const FormSchemaType& type) noexcept {
    for (const PropertyDescriptor& provided : type.child_properties) {
        if (provided.name == "item_style") {
            return true;
        }
    }
    return false;
}

bool form_client_size_is_content(const BindingValue& value) noexcept {
    const std::string* const text = std::get_if<std::string>(&value);
    const bool content = text != nullptr && *text == form_client_size_content;
    return content;
}

FormSchemaType form_root_type() {
    FormSchemaType type{};
    type.name = std::string(form_root_type_name);
    type.holds_children = true;
    type.properties.emplace_back("text", BindingValueKind::text, "Appearance", "The window's title.", std::nullopt,
                                 Dirty::none);
    type.properties.emplace_back("client_size", BindingValueKind::size, "Layout",
                                 "The size of the window's client area, or content to size it to the root "
                                 "control's content.",
                                 std::nullopt, Dirty::none);
    type.properties.emplace_back("accept_button", BindingValueKind::text, "Behavior",
                                 "The stable ID of the button Enter activates.", std::nullopt, Dirty::none);
    type.properties.emplace_back("cancel_button", BindingValueKind::text, "Behavior",
                                 "The stable ID of the button Escape activates.", std::nullopt, Dirty::none);
    return type;
}

void add_form_command_slot(FormSchemaType& type) {
    for (const PropertyDescriptor& existing : type.properties) {
        if (existing.name == form_command_slot_name) {
            return;
        }
    }
    PropertyDescriptor slot{std::string(form_command_slot_name), BindingValueKind::object, "Behavior",
                            "The Command the object runs and follows: bound only.", std::nullopt, Dirty::none};
    slot.readable = false;
    slot.serialization_visibility = PropertySerializationVisibility::hidden;
    type.properties.push_back(std::move(slot));
}

void add_form_command_property(FormSchemaType& type, std::string name) {
    for (const PropertyDescriptor& existing : type.properties) {
        if (existing.name == name) {
            return;
        }
    }
    PropertyDescriptor property{name, BindingValueKind::object, "Behavior",
                                "The Command the property names: bound only.", std::nullopt, Dirty::none};
    property.readable = false;
    property.serialization_visibility = PropertySerializationVisibility::hidden;
    type.properties.push_back(std::move(property));
    type.command_properties.push_back(std::move(name));
}

bool form_named_command(const FormSchemaType& type, const std::string_view property) noexcept {
    for (const std::string& named : type.command_properties) {
        if (named == property) {
            return true;
        }
    }
    return false;
}

bool form_command_bound(const FormSchemaType& type, const std::string_view property) noexcept {
    const bool slot = type.bind_command != nullptr && property == form_command_slot_name;
    return slot || form_named_command(type, property);
}

FormSchemaType describe_form_type(std::string name, const Component& prototype) {
    FormSchemaType type{};
    type.name = std::move(name);
    const Control* control = dynamic_cast<const Control*>(&prototype);
    type.holds_children = control != nullptr;
    if (control != nullptr) {
        type.properties = (*control).property_descriptors();
        type.child_properties = (*control).child_property_descriptors();
        // Once per type: the table entry behind each descriptor, unless the
        // registry replaces that name.
        const std::span<const PropertyEntry> table = (*control).property_table();
        type.property_entries.assign(type.properties.size(), nullptr);
        for (std::size_t index = 0U; index < type.properties.size(); ++index) {
            const std::string& name = type.properties[index].name;
            if ((*control).registry_holds_property(name)) {
                continue;
            }
            for (const PropertyEntry& entry : table) {
                if (entry.name != name) {
                    continue;
                }
                type.property_entries[index] = &entry;
                break;
            }
        }
    }
    const std::vector<InteractionDeclaration> interactions = prototype.interactions();
    type.interactions.reserve(interactions.size());
    for (const InteractionDeclaration& interaction : interactions) {
        type.interactions.emplace_back(interaction.name);
    }
    return type;
}

FormStringReading read_form_string(const std::string_view token) {
    FormStringReading reading{};
    const bool quoted = token.size() >= 2U && (token.front() == '"' || token.front() == '\'') &&
                        token.back() == token.front();
    if (!quoted) {
        return reading;
    }
    const std::string_view content = token.substr(1U, token.size() - 2U);
    std::string text{};
    text.reserve(content.size());
    std::size_t index = 0U;
    while (index < content.size()) {
        const char character = content[index];
        if (character != '\\') {
            text.push_back(character);
            ++index;
            continue;
        }
        // The escape from its backslash on; `index` is inside `content`.
        const std::string_view escape = content.substr(index);
        const char escaped = escape.size() >= 2U ? escape[1U] : '\0';
        const char meaning = single_escape_meaning(escaped);
        if (meaning != '\0') {
            text.push_back(meaning);
            index += 2U;
            continue;
        }
        if (escaped == 'u') {
            const ScalarEscape scalar = read_scalar_escape(content, index + 1U);
            if (scalar.end != 0U) {
                append_scalar_utf8(scalar.scalar, text);
                index = scalar.end;
                continue;
            }
        }
        reading.escape = refused_escape_text(content, index);
        return reading;
    }
    reading.text = std::move(text);
    reading.valid = true;
    return reading;
}

std::string quote_form_string(const std::string_view text) {
    static constexpr std::string_view digits = "0123456789ABCDEF";
    std::string quoted{"\""};
    quoted.reserve(text.size() + 2U);
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            quoted.push_back('\\');
            quoted.push_back(character);
        } else if (character == '\n') {
            quoted += "\\n";
        } else if (character == '\r') {
            quoted += "\\r";
        } else if (character == '\t') {
            quoted += "\\t";
        } else if (byte < 0x20U || byte == 0x7FU) {
            // A NUL has no escape and stays out of a document's string; the
            // other control bytes are one or two hexadecimal digits.
            if (byte == 0U) {
                continue;
            }
            quoted += "\\u{";
            if (byte >= 0x10U) {
                quoted.push_back(digits[byte >> 4U]);
            }
            quoted.push_back(digits[byte & 0x0FU]);
            quoted.push_back('}');
        } else {
            quoted.push_back(character);
        }
    }
    quoted.push_back('"');
    return quoted;
}

const PropertyDescriptor& form_property_descriptor(const FormSchema& schema, const FormModel& model,
                                                   const FormProperty& property) {
    const FormObject& object = model.objects[property.object.value];
    if (property.provider == FormPropertyProvider::object_type) {
        return schema.types[object.schema_type].properties[property.schema_property];
    }
    // The model records a parent-provided property only on an object whose
    // parent's type is known.
    const FormObject& parent = model.objects[(*object.parent).value];
    return schema.types[parent.schema_type].child_properties[property.schema_property];
}

namespace {

[[nodiscard]] bool name_character(char character) noexcept {
    const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    const bool digit = character >= '0' && character <= '9';
    return letter || digit || character == '-' || character == '_';
}

[[nodiscard]] bool number_character(char character) noexcept {
    return (character >= '0' && character <= '9') || character == '.';
}

[[nodiscard]] char folded(char character) noexcept {
    const bool upper = character >= 'A' && character <= 'Z';
    const char lower = upper ? static_cast<char>(character - 'A' + 'a') : character;
    return lower;
}

// The physical lengths of a geometry declaration's three lengths.
void list_geometry_physical_lengths(const FormGeometry& geometry, std::vector<FormPhysicalLength>& found) {
    const std::string_view kind = geometry_kind_name(geometry.declaration.kind);
    const stx::Array<std::pair<std::string_view, const LengthPercentage*>, 3U> lengths{{
        {"width", &geometry.declaration.width},
        {"depth", &geometry.declaration.depth},
        {"outset", &geometry.declaration.outset},
    }};
    for (const std::pair<std::string_view, const LengthPercentage*>& entry : lengths) {
        if (!physical_length(*entry.second)) {
            continue;
        }
        FormPhysicalLength length{};
        length.object = geometry.owner;
        length.property = std::string(kind) + " " + std::string(entry.first);
        length.written = std::to_string(static_cast<std::int32_t>((*entry.second).dpx)) + "dpx";
        length.position = geometry.position;
        found.push_back(std::move(length));
    }
}

// Every physical length the built model writes, into model.physical_lengths:
// in the text properties' values (a layout style, an item style), then in
// the geometry elements.
void list_physical_lengths(const FormSchema& schema, FormModel& model) {
    model.physical_lengths.clear();
    std::vector<std::string_view> written{};
    for (const FormProperty& property : model.properties) {
        const std::string* const text = std::get_if<std::string>(&property.value);
        if (text == nullptr || property.binding) {
            continue;
        }
        written.clear();
        find_physical_lengths(*text, written);
        if (written.empty()) {
            continue;
        }
        const PropertyDescriptor& descriptor = form_property_descriptor(schema, model, property);
        for (const std::string_view length : written) {
            FormPhysicalLength entry{};
            entry.object = property.object;
            entry.property = descriptor.name;
            entry.written = std::string(length);
            entry.position = property.position;
            model.physical_lengths.push_back(std::move(entry));
        }
    }
    for (const FormGeometry& geometry : model.geometry) {
        list_geometry_physical_lengths(geometry, model.physical_lengths);
    }
}

} // namespace

void find_physical_lengths(std::string_view text, std::vector<std::string_view>& found) {
    std::size_t index = 0U;
    while (index + 3U <= text.size()) {
        const bool unit =
            // index: index + 3 <= text.size(), the loop's test.
            folded(text[index]) == 'd' && folded(text[index + 1U]) == 'p' && folded(text[index + 2U]) == 'x';
        // index: index + 3 < text.size() when the first test fails.
        const bool ends = index + 3U == text.size() || !name_character(text[index + 3U]);
        // index: index > 0, tested first.
        if (!unit || !ends || index == 0U || !number_character(text[index - 1U])) {
            ++index;
            continue;
        }
        std::size_t start = index;
        // index: start > 0, tested first.
        while (start > 0U && number_character(text[start - 1U])) {
            --start;
        }
        // index: start > 0, tested first.
        if (start > 0U && (text[start - 1U] == '-' || text[start - 1U] == '+')) {
            --start;
        }
        // A number inside a longer name (`a1dpx`) is no length.
        // index: start > 0 when the first test fails; start <= index < text.size().
        const bool alone = start == 0U || !name_character(text[start - 1U]) || text[start] == '-' ||
                           text[start] == '+';
        if (alone) {
            found.push_back(text.substr(start, index + 3U - start));
        }
        index += 3U;
    }
}

FormModelOutcome build_form_model(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                                  const FormSchema& schema, FormModel& model,
                                  theme_language::ThemeDiagnosticList& diagnostics) {
    const FormModelOptions defaults{};
    const FormModelOutcome outcome = build_form_model(source, syntax, schema, defaults, model, diagnostics);
    return outcome;
}

FormModelOutcome build_form_model(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                                  const FormSchema& schema, const FormModelOptions& options, FormModel& model,
                                  theme_language::ThemeDiagnosticList& diagnostics) {
    // A syntax that holds no document (never read, refused or released)
    // builds nothing.
    if (!syntax.read()) {
        return FormModelOutcome::refused;
    }
    FormModel scratch{};
    ModelBuilder builder(source, syntax, schema, options, diagnostics);
    if (!builder.run(scratch)) {
        return FormModelOutcome::refused;
    }
    list_physical_lengths(schema, scratch);
    model = std::move(scratch);
    return FormModelOutcome::model_built;
}

FormModelOutcome read_form_model(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                 const FormSchema& schema, FormModel& model,
                                 theme_language::ThemeDiagnosticList& diagnostics) {
    const FormModelOptions defaults{};
    const FormModelOutcome outcome = read_form_model(source, syntax, schema, defaults, model, diagnostics);
    return outcome;
}

FormModelOutcome read_form_model(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                 const FormSchema& schema, const FormModelOptions& options, FormModel& model,
                                 theme_language::ThemeDiagnosticList& diagnostics) {
    if (read_form_syntax(source, syntax, diagnostics) != FormSyntaxOutcome::read) {
        return FormModelOutcome::refused;
    }
    const FormModelOutcome outcome = build_form_model(source, syntax, schema, options, model, diagnostics);
    // The model holds what it needs; the document goes, so the next form
    // read finds the storage free (FormSyntax).
    syntax.release();
    return outcome;
}

} // namespace gui_forms::form_language

#include "../../collections/bounded.hpp"
#include "../../collections/array.hpp"
// A form document's editor (stage FD, phase FD4; XML since cp34; binding
// elements since 2026-11-21). Each edit is a few splices of the text,
// worked out from where the XML reader found each element and attribute,
// then the whole edited text is read again as a document; only a valid one
// replaces the caller's.

#include "form_editor.hpp"

#include "gui_forms/control/stable_id/stable_id.hpp"
#include "../../failure/proven_calls.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace gui_forms::form_language {

namespace {

using theme_language::ThemeDiagnosticList;
using theme_language::ThemeSource;

// The spaces a first child element is indented deeper than its parent.
constexpr std::string_view child_indent = "  ";

// One replacement of the text: bytes [begin, end) become `text`.
struct Splice final {
    std::size_t begin{};
    std::size_t end{};
    std::string text{};
};

[[nodiscard]] bool is_blank(char character) noexcept {
    return character == ' ' || character == '\t';
}

// Whether `name` is a kebab-case name: lowercase ASCII letters and digits
// in runs joined by single '-'.
[[nodiscard]] bool kebab_name(std::string_view name) noexcept {
    if (name.empty() || name.front() == '-' || name.back() == '-') {
        return false;
    }
    char previous = '\0';
    for (const char character : name) {
        const bool alphanumeric = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9');
        if (character == '-' && previous == '-') {
            return false;
        }
        if (!alphanumeric && character != '-') {
            return false;
        }
        previous = character;
    }
    return true;
}

// Whether `name` is a property's spelling: kebab case, and neither of the
// two attributes a form reserves.
[[nodiscard]] bool property_name(std::string_view name) noexcept {
    if (name == form_identity_attribute || name == form_namespace_attribute) {
        return false;
    }
    const bool kebab = kebab_name(name);
    return kebab;
}

// `value` as the bytes of an attribute value quoted with `quote`: '&', '<'
// and the quote as entities, and tab, line feed and carriage return as
// character references, since XML normalizes them in an attribute.
[[nodiscard]] std::string attribute_text(std::string_view value, char quote) {
    std::string escaped{};
    escaped.reserve(value.size());
    for (const char character : value) {
        switch (character) {
        case '&': escaped.append("&amp;"); break;
        case '<': escaped.append("&lt;"); break;
        case '\t': escaped.append("&#9;"); break;
        case '\n': escaped.append("&#10;"); break;
        case '\r': escaped.append("&#13;"); break;
        case '"':
            if (quote == '"') {
                escaped.append("&quot;");
            } else {
                escaped.push_back(character);
            }
            break;
        case '\'':
            if (quote == '\'') {
                escaped.append("&apos;");
            } else {
                escaped.push_back(character);
            }
            break;
        default: escaped.push_back(character); break;
        }
    }
    return escaped;
}

// Reads a text into a document: its XML and, unless `syntax_only`, the
// model. Returns whether it is a valid document. The read document is
// released before returning (FormDocument::syntax), so the form reader is
// free between edits; an edit reads the text again for its layout.
[[nodiscard]] bool read_document(FormDocument& document, const FormSchema& schema, bool syntax_only,
                                 ThemeDiagnosticList& diagnostics) {
    ThemeSource source{};
    source.file = document.file;
    source.text = document.text;
    if (read_form_syntax(source, document.syntax, diagnostics) != FormSyntaxOutcome::read) {
        return false;
    }
    if (syntax_only) {
        document.syntax.release();
        return true;
    }
    const FormModelOutcome built = build_form_model(source, document.syntax, schema, document.model, diagnostics);
    document.syntax.release();
    return built == FormModelOutcome::model_built;
}

// Reads the document's file with `text` and, when valid, makes it the
// document.
[[nodiscard]] FormEditOutcome commit(FormDocument& document, std::string text, const FormSchema& schema,
                                     ThemeDiagnosticList& diagnostics) {
    FormDocument scratch{};
    scratch.file = document.file;
    scratch.text = std::move(text);
    if (!read_document(scratch, schema, false, diagnostics)) {
        return FormEditOutcome::refused;
    }
    document = std::move(scratch);
    return FormEditOutcome::edited;
}

[[nodiscard]] std::string spliced_text(std::string_view text, const Splice& splice) {
    std::string edited{};
    edited.reserve(text.size() - (splice.end - splice.begin) + splice.text.size());
    edited.append(text.substr(0U, splice.begin));
    edited.append(splice.text);
    edited.append(text.substr(splice.end));
    return edited;
}

// Orders splices by where they begin, an insertion before a replacement
// that begins at the same byte.
struct SpliceOrder final {
    bool operator()(const Splice& left, const Splice& right) const noexcept {
        if (left.begin != right.begin) {
            return left.begin < right.begin;
        }
        return left.end < right.end;
    }
};

// `text` with every splice of `splices` made. The splices do not overlap
// (each edit below makes them so); two may meet at a byte.
[[nodiscard]] std::string spliced_text(std::string_view text, std::vector<Splice> splices) {
    std::sort(splices.begin(), splices.end(), SpliceOrder{});
    std::string edited{};
    edited.reserve(text.size());
    std::size_t cursor = 0U;
    for (const Splice& splice : splices) {
        edited.append(text.substr(cursor, splice.begin - cursor));
        edited.append(splice.text);
        cursor = splice.end;
    }
    edited.append(text.substr(cursor));
    return edited;
}

// Where one attribute was written, as byte offsets into the text (the read
// document's AttributeLocation, kept by the layout).
struct XmlAttributeLocation final {
    std::size_t name_offset{};
    std::size_t value_offset{};
    std::size_t value_end{};
};

// Where one element was written, and its attributes' places in its
// attribute order (the read document's ElementLocation).
struct XmlElementLocation final {
    std::size_t start_offset{};
    std::size_t start_tag_end{};
    std::size_t end_tag_offset{};
    std::size_t end_offset{};
    bool empty_element_tag{};
    std::vector<XmlAttributeLocation> attributes{};
};

// One element of the read document, copied out of it: its name, its
// attributes as XML decoded them, where it was written, its position in
// document order and its parent's position (none for the root).
struct DocumentElement final {
    std::string name{};
    std::vector<XmlAttribute> attributes{};
    XmlElementLocation location{};
    std::uint32_t index{};
    std::optional<std::uint32_t> parent{};
};

// The value of the element's attribute `name`, or null. Borrows from the
// element.
[[nodiscard]] const std::string* attribute_value(const DocumentElement& element, std::string_view name) noexcept {
    for (const XmlAttribute& attribute : element.attributes) {
        if (attribute.name == name) {
            return &attribute.value;
        }
    }
    return nullptr;
}

// The document's elements in document order, copied out of `syntax` (a
// Walk over the flat document: no recursion, no work list).
[[nodiscard]] std::vector<DocumentElement> document_elements(const FormSyntax& syntax) {
    std::vector<DocumentElement> elements{};
    if (!syntax.read()) {
        return elements;
    }
    const stxlib::xml::Document& document = syntax.document();
    elements.reserve(document.element_count());
    // The position of the open element at each walk depth (1 for the root),
    // reserved to the reader's bound.
    stx::Bounded<std::uint32_t, form_xml_maximum_depth + 1U> open{};
    stxlib::xml::Walk walk(document, document.root());
    for (stxlib::xml::WalkStep step = walk.next(); step.event != stxlib::xml::WalkEvent::finished;
         step = walk.next()) {
        if (step.event == stxlib::xml::WalkEvent::end_element) {
            open.take_last();
            continue;
        }
        if (step.event != stxlib::xml::WalkEvent::start_element) {
            continue;
        }
        DocumentElement element{};
        element.name = std::string(detail::xml_name(document, step.node));
        const std::size_t attribute_count = document.attribute_count(step.node);
        element.attributes.reserve(attribute_count);
        element.location.attributes.reserve(attribute_count);
        for (std::size_t attribute = 0U; attribute < attribute_count; ++attribute) {
            XmlAttribute written{};
            written.name = std::string(detail::xml_attribute_name(document, step.node, attribute));
            written.value = std::string(detail::xml_attribute_value(document, step.node, attribute));
            element.attributes.push_back(std::move(written));
            const stxlib::xml::AttributeLocation place = document.attribute_location(step.node, attribute);
            XmlAttributeLocation location{};
            location.name_offset = place.name_offset;
            location.value_offset = place.value_offset;
            location.value_end = place.value_end;
            element.location.attributes.push_back(location);
        }
        const stxlib::xml::ElementLocation where = document.location(step.node);
        element.location.start_offset = where.start_offset;
        element.location.start_tag_end = where.start_tag_end;
        element.location.end_tag_offset = where.end_tag_offset;
        element.location.end_offset = where.end_offset;
        element.location.empty_element_tag = where.empty_element_tag;
        element.index = static_cast<std::uint32_t>(elements.size());
        if (!open.empty()) {
            element.parent = open.last();
        }
        open.append_or_throw(element.index);
        elements.push_back(std::move(element));
    }
    return elements;
}

// Whether the element is an object of the document: neither a span (a
// region of its container's grid, study 10.9), a geometry element (layout
// study 9.5), an operator (gui-study items 18 and 19), a binding nor a
// refused style block. An object inside an operator is found by its `id`
// as any other; it is no direct child of the operator's container element.
[[nodiscard]] bool object_element(const DocumentElement& element) noexcept {
    const bool object = element.name != form_span_type_name && element.name != form_bind_type_name &&
                        element.name != "style" && !form_geometry_element(element.name) &&
                        !form_operator_element(element.name);
    return object;
}

// The document's text read again, its elements copied out and the read
// document released: the layout holds no reader storage.
[[nodiscard]] std::vector<DocumentElement> read_elements(const FormDocument& document,
                                                         ThemeDiagnosticList& diagnostics) {
    ThemeSource source{};
    source.file = document.file;
    source.text = document.text;
    FormSyntax syntax{};
    std::vector<DocumentElement> elements{};
    if (read_form_syntax(source, syntax, diagnostics) != FormSyntaxOutcome::read) {
        return elements;
    }
    elements = document_elements(syntax);
    syntax.release();
    return elements;
}

// Byte positions, layout and the elements over one read document, which
// it borrows: it is declared after the document and used before any
// commit replaces it. Its elements are copies, read from the document's
// text when it is made; a document whose text no longer reads (in a
// high-integrity build, a form reader another holder has) has none
// (read() is false), and every edit is then refused.
class TextLayout final {
public:
    TextLayout(const FormDocument& document, ThemeDiagnosticList& diagnostics)
        : document_(document), elements_(read_elements(document, diagnostics)) {}

    [[nodiscard]] bool read() const noexcept { return !elements_.empty(); }
    [[nodiscard]] const XmlElementLocation& location(std::uint32_t index) const& noexcept {
        return elements_[index].location;
    }
    const XmlElementLocation& location(std::uint32_t index) const&& = delete;
    [[nodiscard]] const DocumentElement& element(std::uint32_t index) const& noexcept {
        return elements_[index];
    }
    const DocumentElement& element(std::uint32_t index) const&& = delete;

    // The object whose `id` is `stable_id`.
    [[nodiscard]] std::optional<std::uint32_t> find_object(std::string_view stable_id) const {
        for (const DocumentElement& candidate : elements_) {
            if (!object_element(candidate)) {
                continue;
            }
            const std::string* identity = attribute_value(candidate, form_identity_attribute);
            if (identity != nullptr && *identity == stable_id) {
                return candidate.index;
            }
        }
        return std::nullopt;
    }
    // The element's direct child elements, in order: the objects only when
    // `objects_only`.
    [[nodiscard]] std::vector<std::uint32_t> children(std::uint32_t parent, bool objects_only) const {
        std::vector<std::uint32_t> found{};
        for (const DocumentElement& candidate : elements_) {
            if (!candidate.parent || *candidate.parent != parent) {
                continue;
            }
            if (objects_only && !object_element(candidate)) {
                continue;
            }
            found.push_back(candidate.index);
        }
        return found;
    }
    // The position of the element's attribute `name`.
    [[nodiscard]] std::optional<std::uint32_t> find_attribute(std::uint32_t index, std::string_view name) const {
        const std::vector<XmlAttribute>& attributes = element(index).attributes;
        for (std::uint32_t attribute = 0U; attribute < attributes.size(); ++attribute) {
            if (attributes[attribute].name == name) {
                return attribute;
            }
        }
        return std::nullopt;
    }
    // The `bind` element of the object `object` that binds `property` (as
    // written, kebab case); the first when a document wrote two.
    [[nodiscard]] std::optional<std::uint32_t> find_bind(std::uint32_t object, std::string_view property) const {
        const std::vector<std::uint32_t> held = children(object, false);
        for (const std::uint32_t child : held) {
            const DocumentElement& candidate = element(child);
            if (candidate.name != form_bind_type_name) {
                continue;
            }
            const std::string* bound = attribute_value(candidate, form_bind_property_attribute);
            if (bound != nullptr && *bound == property) {
                return child;
            }
        }
        return std::nullopt;
    }
    // Whether the element `inner` is `outer` or lies inside it.
    [[nodiscard]] bool within(std::uint32_t inner, std::uint32_t outer) const noexcept {
        const XmlElementLocation& outside = location(outer);
        const std::size_t start = location(inner).start_offset;
        const bool inside = start >= outside.start_offset && start < outside.end_offset;
        return inside;
    }
    // The line ending the document writes.
    [[nodiscard]] std::string_view newline() const& noexcept {
        return document_.text.find("\r\n") != std::string::npos ? std::string_view("\r\n") : std::string_view("\n");
    }
    std::string_view newline() const&& = delete;
    [[nodiscard]] std::size_t line_start(std::size_t offset) const noexcept {
        const std::size_t previous = document_.text.rfind('\n', offset == 0U ? 0U : offset - 1U);
        if (offset == 0U || previous == std::string::npos) {
            return 0U;
        }
        return previous + 1U;
    }
    // The blanks before `offset` on its line, when nothing else is there.
    [[nodiscard]] std::optional<std::string_view> indentation(std::size_t offset) const noexcept {
        const std::size_t start = line_start(offset);
        for (std::size_t index = start; index < offset; ++index) {
            if (!is_blank(document_.text[index])) {
                return std::nullopt;
            }
        }
        return text_slice(std::string_view(document_.text), start, offset - start);
    }
    // The blanks that begin the line `offset` is on.
    [[nodiscard]] std::string_view leading_blanks(std::size_t offset) const noexcept {
        const std::size_t start = line_start(offset);
        std::size_t end = start;
        while (end < document_.text.size() && is_blank(document_.text[end])) {
            ++end;
        }
        return text_slice(std::string_view(document_.text), start, end - start);
    }
    // Where the line after `offset` begins, when only blanks and the line
    // ending follow it; the text's end when it ends there.
    [[nodiscard]] std::optional<std::size_t> blank_rest_of_line(std::size_t offset) const noexcept {
        std::size_t index = offset;
        while (index < document_.text.size() && is_blank(document_.text[index])) {
            ++index;
        }
        if (index == document_.text.size()) {
            return index;
        }
        if (document_.text[index] == '\n') {
            return index + 1U;
        }
        if (document_.text[index] == '\r' && index + 1U < document_.text.size() && document_.text[index + 1U] == '\n') {
            return index + 2U;
        }
        return std::nullopt;
    }
    [[nodiscard]] bool same_line(std::size_t first, std::size_t second) const noexcept {
        const std::string_view between = text_slice(std::string_view(document_.text), first, second - first);
        return between.find('\n') == std::string_view::npos;
    }

private:
    const FormDocument& document_;
    std::vector<DocumentElement> elements_;
};

// The byte after an attribute's closing quote.
[[nodiscard]] std::size_t attribute_end(const XmlAttributeLocation& attribute) noexcept {
    const std::size_t end = attribute.value_end + 1U;
    return end;
}

// Adds the attribute `item` (`name="value"`) after the element's last one.
// Every object writes `id`, so there is one.
[[nodiscard]] Splice append_attribute(const TextLayout& layout, std::uint32_t element, std::string_view item) {
    const XmlElementLocation& where = layout.location(element);
    const XmlAttributeLocation& last = where.attributes.back();
    Splice splice{};
    splice.begin = attribute_end(last);
    splice.end = splice.begin;
    if (layout.same_line(where.start_offset, last.name_offset)) {
        splice.text = " " + std::string(item);
        return splice;
    }
    splice.text = std::string(layout.newline()) + std::string(layout.leading_blanks(last.name_offset)) +
                  std::string(item);
    return splice;
}

// Removes the attribute `attribute` with the whitespace that separates it
// from the attribute before it (or, for the first, from the one after it,
// which `id` guarantees on an object's element).
[[nodiscard]] Splice remove_attribute(const TextLayout& layout, std::uint32_t element, std::uint32_t attribute) {
    const std::vector<XmlAttributeLocation>& attributes = layout.location(element).attributes;
    Splice splice{};
    if (attribute > 0U) {
        splice.begin = attribute_end(attributes[attribute - 1U]);
        splice.end = attribute_end(attributes[attribute]);
        return splice;
    }
    splice.begin = attributes[0].name_offset;
    splice.end = attributes.size() > 1U ? attributes[1].name_offset : attribute_end(attributes[0]);
    return splice;
}

// Removes the attributes of `element` that `removed` marks (by position;
// one flag per attribute), each run of neighbours as one splice: with the
// whitespace before the run, or, for a run that starts the element's
// attributes, up to the attribute after it. An element keeps at least one
// attribute.
void remove_attributes(const TextLayout& layout, std::uint32_t element, const std::vector<bool>& removed,
                       std::vector<Splice>& splices) {
    const std::vector<XmlAttributeLocation>& attributes = layout.location(element).attributes;
    std::size_t first = 0U;
    while (first < removed.size()) {
        if (!removed[first]) {
            ++first;
            continue;
        }
        std::size_t last = first;
        while (last + 1U < removed.size() && removed[last + 1U]) {
            ++last;
        }
        Splice splice{};
        if (first > 0U) {
            splice.begin = attribute_end(attributes[first - 1U]);
            splice.end = attribute_end(attributes[last]);
        } else {
            splice.begin = attributes[0].name_offset;
            splice.end = last + 1U < attributes.size() ? attributes[last + 1U].name_offset
                                                         : attribute_end(attributes[last]);
        }
        splices.push_back(std::move(splice));
        first = last + 1U;
    }
}

// Places the element `item` before the sibling element `before`.
[[nodiscard]] Splice insert_before(const TextLayout& layout, std::uint32_t before, std::string_view item) {
    Splice splice{};
    splice.begin = layout.location(before).start_offset;
    splice.end = splice.begin;
    const std::optional<std::string_view> indent = layout.indentation(splice.begin);
    if (!indent) {
        splice.text = std::string(item);
        return splice;
    }
    splice.text = std::string(item) + std::string(layout.newline()) + std::string(*indent);
    return splice;
}

// Places the element `item` after the sibling element `after`.
[[nodiscard]] Splice insert_after(const TextLayout& layout, std::uint32_t after, std::string_view item) {
    const XmlElementLocation& sibling = layout.location(after);
    Splice splice{};
    splice.begin = sibling.end_offset;
    splice.end = splice.begin;
    const std::optional<std::string_view> indent = layout.indentation(sibling.start_offset);
    if (!indent) {
        splice.text = std::string(item);
        return splice;
    }
    splice.text = std::string(layout.newline()) + std::string(*indent) + std::string(item);
    return splice;
}

// Places the element `item` as the only child element of `parent`, which
// has none: an empty-element tag is opened and closed around it.
[[nodiscard]] Splice insert_first(const TextLayout& layout, std::uint32_t parent, std::string_view item) {
    const XmlElementLocation& where = layout.location(parent);
    const std::optional<std::string_view> parent_indent = layout.indentation(where.start_offset);
    const std::string newline(layout.newline());
    const std::string outer = parent_indent ? std::string(*parent_indent) : std::string();
    // On its own line two spaces deeper, when the parent stands on its own
    // line; otherwise directly after the start tag.
    const std::string opening = parent_indent ? newline + outer + std::string(child_indent) : std::string();
    const std::string closing = parent_indent ? newline + outer : std::string();
    Splice splice{};
    if (where.empty_element_tag) {
        // "/>" becomes ">", the child and the end tag.
        splice.begin = where.start_tag_end - 2U;
        splice.end = where.start_tag_end;
        splice.text = ">" + opening + std::string(item) + closing + "</" + layout.element(parent).name + ">";
        return splice;
    }
    splice.begin = where.start_tag_end;
    splice.end = splice.begin;
    const bool adjacent = where.start_tag_end == where.end_tag_offset;
    splice.text = opening + std::string(item) + (adjacent ? closing : std::string());
    return splice;
}

// Removes an element: with its line when it is alone on it, else with the
// blanks before it.
[[nodiscard]] Splice remove_element(const FormDocument& document, const TextLayout& layout, std::uint32_t element) {
    const XmlElementLocation& where = layout.location(element);
    Splice splice{};
    const std::optional<std::string_view> indent = layout.indentation(where.start_offset);
    const std::optional<std::size_t> rest = layout.blank_rest_of_line(where.end_offset);
    if (indent && rest) {
        splice.begin = layout.line_start(where.start_offset);
        splice.end = *rest;
        return splice;
    }
    std::size_t from = where.start_offset;
    while (from > 0U && is_blank(document.text[from - 1U])) {
        --from;
    }
    splice.begin = from;
    splice.end = where.end_offset;
    return splice;
}

// Where a new `bind` element goes in the object `object`: after its last
// `bind`, else before its first child element, else as its only child.
[[nodiscard]] Splice place_bind(const TextLayout& layout, std::uint32_t object, std::string_view item) {
    const std::vector<std::uint32_t> children = layout.children(object, false);
    std::optional<std::uint32_t> last_bind{};
    for (const std::uint32_t child : children) {
        if (layout.element(child).name == form_bind_type_name) {
            last_bind = child;
        }
    }
    if (last_bind) {
        return insert_after(layout, *last_bind, item);
    }
    if (!children.empty()) {
        return insert_before(layout, children.front(), item);
    }
    return insert_first(layout, object, item);
}

// One attribute of a `bind` element as an edit writes it: its name and
// its value, empty when it is not written.
struct BindAttributeText final {
    std::string_view name{};
    std::string_view value{};
};

// The attributes set_form_binding writes, in the order a new element
// writes them after `property`.
[[nodiscard]] stx::Array<BindAttributeText, 4> bind_attribute_texts(const FormBindingText& binding) noexcept {
    const stx::Array<BindAttributeText, 4> texts{{
        {form_bind_source_attribute, binding.to},
        {form_bind_field_attribute, binding.field},
        {form_bind_mode_attribute, binding.mode},
        {form_bind_update_attribute, binding.update},
    }};
    return texts;
}
stx::Array<BindAttributeText, 4> bind_attribute_texts(const FormBindingText&& binding) = delete;

// A new `bind` element of `property` writing `binding`.
[[nodiscard]] std::string bind_element_text(std::string_view property, const FormBindingText& binding) {
    std::string item = "<" + std::string(form_bind_type_name) + " " + std::string(form_bind_property_attribute) +
                       "=\"" + attribute_text(property, '"') + "\"";
    const stx::Array<BindAttributeText, 4> texts = bind_attribute_texts(binding);
    for (const BindAttributeText& text : texts.view()) {
        if (text.value.empty()) {
            continue;
        }
        item += " " + std::string(text.name) + "=\"" + attribute_text(text.value, '"') + "\"";
    }
    item += "/>";
    return item;
}

// The splices that make the written `bind` element `bind` write `binding`:
// a changed value's bytes replaced, an attribute left empty removed, a new
// one added after the last; none when it already writes it.
void rewrite_bind(const FormDocument& document, const TextLayout& layout, std::uint32_t bind,
                  const FormBindingText& binding, std::vector<Splice>& splices) {
    const DocumentElement& element = layout.element(bind);
    const XmlElementLocation& where = layout.location(bind);
    std::vector<bool> removed(element.attributes.size(), false);
    Splice appended{};
    appended.begin = attribute_end(where.attributes.back());
    appended.end = appended.begin;
    const stx::Array<BindAttributeText, 4> texts = bind_attribute_texts(binding);
    for (const BindAttributeText& text : texts.view()) {
        const std::optional<std::uint32_t> found = layout.find_attribute(bind, text.name);
        if (!found) {
            if (text.value.empty()) {
                continue;
            }
            const std::string item = std::string(text.name) + "=\"" + attribute_text(text.value, '"') + "\"";
            appended.text += append_attribute(layout, bind, item).text;
            continue;
        }
        if (text.value.empty()) {
            removed[*found] = true;
            continue;
        }
        if (element.attributes[*found].value == text.value) {
            continue;
        }
        const XmlAttributeLocation& written = where.attributes[*found];
        const char quote = document.text[written.value_end];
        Splice replaced{};
        replaced.begin = written.value_offset;
        replaced.end = written.value_end;
        replaced.text = attribute_text(text.value, quote);
        splices.push_back(std::move(replaced));
    }
    remove_attributes(layout, bind, removed, splices);
    if (!appended.text.empty()) {
        splices.push_back(std::move(appended));
    }
}

// Where an element goes among `parent`'s child objects at `position`; none
// when the position is past them.
[[nodiscard]] std::optional<Splice> place_object(const TextLayout& layout, std::uint32_t parent,
                                                 std::size_t position, std::string_view item) {
    const std::vector<std::uint32_t> objects = layout.children(parent, true);
    if (position > objects.size()) {
        return std::nullopt;
    }
    if (position < objects.size()) {
        return insert_before(layout, objects[position], item);
    }
    const std::vector<std::uint32_t> children = layout.children(parent, false);
    if (children.empty()) {
        return insert_first(layout, parent, item);
    }
    return insert_after(layout, children.back(), item);
}

} // namespace

FormEditOutcome open_form_document(FormDocument& document, std::string file, std::string text,
                                   const FormSchema& schema, ThemeDiagnosticList& diagnostics) {
    FormDocument scratch{};
    scratch.file = std::move(file);
    scratch.text = std::move(text);
    if (!read_document(scratch, schema, false, diagnostics)) {
        return FormEditOutcome::refused;
    }
    document = std::move(scratch);
    return FormEditOutcome::edited;
}

FormEditOutcome set_form_property(FormDocument& document, std::string_view object_id, std::string_view property,
                                  std::string_view value, const FormSchema& schema, ThemeDiagnosticList& diagnostics) {
    if (!property_name(property)) {
        return FormEditOutcome::not_admitted;
    }
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> object = layout.find_object(object_id);
    if (!object) {
        return FormEditOutcome::object_missing;
    }
    const std::optional<std::uint32_t> attribute = layout.find_attribute(*object, property);
    std::vector<Splice> splices{};
    if (attribute) {
        // Only the value's bytes change, escaped for the quote it has.
        const XmlAttributeLocation& written = layout.location(*object).attributes[*attribute];
        const char quote = document.text[written.value_end];
        Splice replaced{};
        replaced.begin = written.value_offset;
        replaced.end = written.value_end;
        replaced.text = attribute_text(value, quote);
        splices.push_back(std::move(replaced));
    } else {
        const std::string item = std::string(property) + "=\"" + attribute_text(value, '"') + "\"";
        splices.push_back(append_attribute(layout, *object, item));
    }
    // A set property is no longer bound.
    const std::optional<std::uint32_t> bind = layout.find_bind(*object, property);
    if (bind) {
        splices.push_back(remove_element(document, layout, *bind));
    }
    const FormEditOutcome outcome =
        commit(document, spliced_text(document.text, std::move(splices)), schema, diagnostics);
    return outcome;
}

FormEditOutcome set_form_binding(FormDocument& document, std::string_view object_id, std::string_view property,
                                 const FormBindingText& binding, const FormSchema& schema,
                                 ThemeDiagnosticList& diagnostics) {
    if (!property_name(property) || binding.to.empty()) {
        return FormEditOutcome::not_admitted;
    }
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> object = layout.find_object(object_id);
    if (!object) {
        return FormEditOutcome::object_missing;
    }
    std::vector<Splice> splices{};
    // A bound property is no longer set.
    const std::optional<std::uint32_t> attribute = layout.find_attribute(*object, property);
    if (attribute) {
        splices.push_back(remove_attribute(layout, *object, *attribute));
    }
    const std::optional<std::uint32_t> bind = layout.find_bind(*object, property);
    if (bind) {
        rewrite_bind(document, layout, *bind, binding, splices);
    } else {
        splices.push_back(place_bind(layout, *object, bind_element_text(property, binding)));
    }
    if (splices.empty()) {
        return FormEditOutcome::unchanged;
    }
    const FormEditOutcome outcome =
        commit(document, spliced_text(document.text, std::move(splices)), schema, diagnostics);
    return outcome;
}

FormEditOutcome reset_form_property(FormDocument& document, std::string_view object_id, std::string_view property,
                                    const FormSchema& schema, ThemeDiagnosticList& diagnostics) {
    if (!property_name(property)) {
        return FormEditOutcome::not_admitted;
    }
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> object = layout.find_object(object_id);
    if (!object) {
        return FormEditOutcome::object_missing;
    }
    const std::optional<std::uint32_t> attribute = layout.find_attribute(*object, property);
    const std::optional<std::uint32_t> bind = layout.find_bind(*object, property);
    std::vector<Splice> splices{};
    if (attribute) {
        splices.push_back(remove_attribute(layout, *object, *attribute));
    }
    if (bind) {
        splices.push_back(remove_element(document, layout, *bind));
    }
    if (splices.empty()) {
        return FormEditOutcome::unchanged;
    }
    const FormEditOutcome outcome =
        commit(document, spliced_text(document.text, std::move(splices)), schema, diagnostics);
    return outcome;
}

FormEditOutcome add_form_object(FormDocument& document, std::string_view parent_id, std::size_t position,
                                std::string_view type, std::string_view stable_id, const FormSchema& schema,
                                ThemeDiagnosticList& diagnostics) {
    if (!kebab_name(type) || type == form_span_type_name || type == form_bind_type_name ||
        form_geometry_element(type) || form_operator_element(type) || !valid_stable_id(stable_id)) {
        return FormEditOutcome::not_admitted;
    }
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> parent = layout.find_object(parent_id);
    if (!parent) {
        return FormEditOutcome::object_missing;
    }
    const std::string item = "<" + std::string(type) + " id=\"" + attribute_text(stable_id, '"') + "\"/>";
    const std::optional<Splice> splice = place_object(layout, *parent, position, item);
    if (!splice) {
        return FormEditOutcome::not_admitted;
    }
    const FormEditOutcome outcome = commit(document, spliced_text(document.text, *splice), schema, diagnostics);
    return outcome;
}

FormEditOutcome remove_form_object(FormDocument& document, std::string_view object_id, const FormSchema& schema,
                                   ThemeDiagnosticList& diagnostics) {
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> object = layout.find_object(object_id);
    if (!object) {
        return FormEditOutcome::object_missing;
    }
    if (*object == 0U) {
        return FormEditOutcome::not_admitted;
    }
    const Splice splice = remove_element(document, layout, *object);
    const FormEditOutcome outcome = commit(document, spliced_text(document.text, splice), schema, diagnostics);
    return outcome;
}

FormEditOutcome move_form_object(FormDocument& document, std::string_view object_id, std::string_view parent_id,
                                 std::size_t position, const FormSchema& schema, ThemeDiagnosticList& diagnostics) {
    const TextLayout layout(document, diagnostics);
    if (!layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> object = layout.find_object(object_id);
    const std::optional<std::uint32_t> parent = layout.find_object(parent_id);
    if (!object || !parent) {
        return FormEditOutcome::object_missing;
    }
    if (*object == 0U || layout.within(*parent, *object)) {
        return FormEditOutcome::not_admitted;
    }
    const XmlElementLocation& moved = layout.location(*object);
    const std::string item = document.text.substr(moved.start_offset, moved.end_offset - moved.start_offset);

    // First the element leaves its place; the parent is found again in the
    // text without it. That text need only be read as XML: a document may
    // name the moved object elsewhere.
    FormDocument without{};
    without.file = document.file;
    without.text = spliced_text(document.text, remove_element(document, layout, *object));
    if (!read_document(without, schema, true, diagnostics)) {
        return FormEditOutcome::refused;
    }
    const TextLayout without_layout(without, diagnostics);
    if (!without_layout.read()) {
        return FormEditOutcome::refused;
    }
    const std::optional<std::uint32_t> new_parent = without_layout.find_object(parent_id);
    if (!new_parent) {
        return FormEditOutcome::object_missing;
    }
    const std::optional<Splice> splice = place_object(without_layout, *new_parent, position, item);
    if (!splice) {
        return FormEditOutcome::not_admitted;
    }
    const FormEditOutcome outcome = commit(document, spliced_text(without.text, *splice), schema, diagnostics);
    return outcome;
}

} // namespace gui_forms::form_language

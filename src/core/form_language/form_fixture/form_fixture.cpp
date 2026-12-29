// A mockup's fixture data: read, checked and located (form_fixture.hpp).

#include "form_fixture.hpp"

#include "../form_model/form_model.hpp"
#include "../form_xml/form_xml.hpp"

#include "gui_forms/binding/property_type/property_type.hpp"
#include "gui_forms/binding/value/binding_value.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms::form_language {

namespace {

using theme_language::ByteOffset;
using theme_language::DiagnosticCode;
using theme_language::SourcePosition;
using theme_language::ThemeDiagnostic;

constexpr std::string_view fixture_root_name = "fixture";
constexpr std::string_view value_element = "value";
constexpr std::string_view records_element = "records";
constexpr std::string_view row_element = "row";
constexpr std::string_view tree_element = "tree";
constexpr std::string_view item_element = "item";

[[nodiscard]] bool xml_space(char byte) noexcept {
    const bool space = byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n';
    return space;
}

[[nodiscard]] bool xml_space_only(std::string_view text) noexcept {
    for (const char byte : text) {
        if (!xml_space(byte)) {
            return false;
        }
    }
    return true;
}

// Whether `name` is one C++ identifier: a source's name (FormSources).
[[nodiscard]] bool identifier(std::string_view name) noexcept {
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

// A list attribute's items (form_model.hpp, Strings): whitespace between
// items, a quoted item read as a form string. `valid` false with
// `escape` set for a refused escape, with it empty for an unclosed or
// unseparated quote.
struct ListReading final {
    std::vector<std::string> items{};
    std::string escape{};
    bool valid{};
};

[[nodiscard]] ListReading read_list(std::string_view text) {
    ListReading reading{};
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
            reading.items.emplace_back(text.substr(item_start, position - item_start));
            continue;
        }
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
        if (!closed || !separated) {
            return reading;
        }
        FormStringReading item = read_form_string(text.substr(item_start, position - item_start));
        if (!item.valid) {
            reading.escape = std::move(item.escape);
            return reading;
        }
        reading.items.push_back(std::move(item.text));
    }
    reading.valid = true;
    return reading;
}

// One column spelled `name` or `name:kind`; none for an unknown kind.
[[nodiscard]] std::optional<BindingColumn> column_from(std::string_view written) {
    const std::size_t colon = written.find(':');
    BindingColumn column{};
    column.name = std::string(written.substr(0U, colon));
    if (column.name.empty()) {
        return std::nullopt;
    }
    if (colon == std::string_view::npos) {
        column.kind = BindingValueKind::text;
        return column;
    }
    const std::string_view kind = written.substr(colon + 1U);
    if (kind == "text") {
        column.kind = BindingValueKind::text;
    } else if (kind == "boolean") {
        column.kind = BindingValueKind::boolean;
    } else if (kind == "integer") {
        column.kind = BindingValueKind::signed_integer;
    } else if (kind == "number") {
        column.kind = BindingValueKind::number;
    } else {
        return std::nullopt;
    }
    return column;
}

// `text` as a cell of `kind`; none when it cannot be one. The one
// property-value conversion (as_type), as a column's runtime type.
[[nodiscard]] std::optional<BindingValue> cell_from(const std::string& text, BindingValueKind kind) {
    const PropertyType column_type{kind, false, nullptr};
    std::optional<BindingValue> cell = as_type(BindingValue{text}, column_type);
    return cell;
}

// Whether `records` has a column named `name`, ASCII letters folded as
// BindingSchema folds them.
[[nodiscard]] bool column_name_repeated(const FixtureRecords& records, std::string_view name) noexcept {
    for (const BindingColumn& column : records.columns) {
        if (column.name.size() != name.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t index = 0U; same && index < name.size(); ++index) {
            const char left = column.name[index];
            const char right = name[index];
            const char folded_left = left >= 'A' && left <= 'Z' ? static_cast<char>(left - 'A' + 'a') : left;
            const char folded_right = right >= 'A' && right <= 'Z' ? static_cast<char>(right - 'A' + 'a') : right;
            same = folded_left == folded_right;
        }
        if (same) {
            return true;
        }
    }
    return false;
}

// The admitted attributes of one element, each one's position among the
// element's attributes, none when not written.
struct ElementAttributes final {
    std::optional<std::uint32_t> name{};
    std::optional<std::uint32_t> value{};
    std::optional<std::uint32_t> columns{};
    std::optional<std::uint32_t> values{};
    std::optional<std::uint32_t> shown_in{};
    std::optional<std::uint32_t> id{};
    std::optional<std::uint32_t> text{};
    std::optional<std::uint32_t> expanded{};
};

class FixtureReader final {
public:
    FixtureReader(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                  theme_language::ThemeDiagnosticList& diagnostics) noexcept
        : source_(source), document_(syntax.document()), diagnostics_(diagnostics),
          cursor_(syntax.lines, source.text) {}

    // Fills `scratch`; returns whether nothing was refused.
    [[nodiscard]] bool run(FormFixture& scratch);

private:
    // Each reader is given its element's node in FormSyntax::document().
    void read_value(std::uint32_t index, FormFixture& scratch);
    void read_records(std::uint32_t index, FormFixture& scratch);
    void read_row(std::uint32_t index, FixtureRecords& records);
    // A tree and every item below it, in document order: a Walk over the
    // flat document (no recursion; the depth is the reader's bound).
    void read_tree(std::uint32_t index, FormFixture& scratch);
    // One item at `depth` (0 for the tree's own items), without its items.
    void read_item(std::uint32_t index, std::size_t depth, FixtureTree& tree);
    // The attributes of the element `index` that `admitted` names, in the
    // order ElementAttributes lists; any other is reported (E804).
    [[nodiscard]] ElementAttributes attributes_of(std::uint32_t index, std::string_view admitted);
    // Reports text inside the element `index` (E821).
    void check_text(std::uint32_t index);
    // Reports each element inside the element `index`, which holds none,
    // at the inner element's own position (E802).
    void check_no_elements(std::uint32_t index, std::string_view holds);
    // The value of a required attribute, reporting its absence (E807).
    [[nodiscard]] std::optional<std::string_view> required(std::uint32_t index,
                                                           std::optional<std::uint32_t> attribute,
                                                           std::string_view name);
    // A list attribute's items, reporting a refused escape (E815) or a
    // malformed quote (E807).
    [[nodiscard]] std::optional<std::vector<std::string>> list_of(std::uint32_t index, std::uint32_t attribute);
    // Reads a name, reporting one that is no identifier (E807) or one used
    // before (E803).
    [[nodiscard]] bool admit_name(std::string_view name, std::uint32_t index, std::uint32_t attribute);
    [[nodiscard]] std::string_view name_of(std::uint32_t index) const noexcept {
        return detail::xml_name(document_, stxlib::xml::NodeRef{index});
    }
    [[nodiscard]] std::string_view attribute_value(std::uint32_t index, std::uint32_t attribute) const noexcept {
        return detail::xml_attribute_value(document_, stxlib::xml::NodeRef{index}, attribute);
    }
    [[nodiscard]] SourcePosition element_position(std::uint32_t index) noexcept;
    [[nodiscard]] SourcePosition attribute_position(std::uint32_t index, std::uint32_t attribute) noexcept;
    void report(DiagnosticCode code, SourcePosition position, std::string_view rule, std::string_view property,
                std::string detail);

    const theme_language::ThemeSource& source_;
    // The read document (FormSyntax::document()), borrowed for the read.
    const stxlib::xml::Document& document_;
    theme_language::ThemeDiagnosticList& diagnostics_;
    theme_language::SourcePositionCursor cursor_;
    std::unordered_set<std::string> names_{};
    std::unordered_set<std::string> item_ids_{};
    std::size_t item_count_{};
    bool defective_{};
};

bool FixtureReader::run(FormFixture& scratch) {
    const stxlib::xml::NodeRef root = document_.root();
    const std::uint32_t root_index = root.index;
    const std::string_view root_name = name_of(root_index);
    if (root_name != fixture_root_name) {
        report(DiagnosticCode::form_root_invalid, element_position(root_index), root_name, {},
               "a fixture's root is <fixture>");
        return false;
    }
    const std::optional<std::string_view> declared =
        detail::xml_find_attribute(document_, root, form_namespace_attribute);
    if (!declared.has_value() || *declared != fixture_namespace) {
        report(DiagnosticCode::form_xml_invalid, element_position(root_index), root_name, form_namespace_attribute,
               "the root declares xmlns=\"" + std::string(fixture_namespace) + "\"");
    }
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(root));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, root, attribute);
        if (name == form_namespace_attribute) {
            continue;
        }
        report(DiagnosticCode::form_property_unknown, attribute_position(root_index, attribute), root_name, name,
               "a fixture's root has only xmlns");
    }
    check_text(root_index);
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, root); child.has_value();
         child = detail::xml_next_element(document_, *child)) {
        const std::uint32_t index = (*child).index;
        const std::string_view name = name_of(index);
        if (name == value_element) {
            read_value(index, scratch);
        } else if (name == records_element) {
            read_records(index, scratch);
        } else if (name == tree_element) {
            read_tree(index, scratch);
        } else {
            report(DiagnosticCode::form_type_unknown, element_position(index), name, {},
                   "a fixture holds value, records and tree");
        }
    }
    return !defective_;
}

void FixtureReader::read_value(std::uint32_t index, FormFixture& scratch) {
    const ElementAttributes attributes = attributes_of(index, "name value");
    check_text(index);
    check_no_elements(index, "a value holds no elements: write it in its value attribute");
    const std::optional<std::string_view> name = required(index, attributes.name, "name");
    const std::optional<std::string_view> value = required(index, attributes.value, "value");
    if (!name || !value) {
        return;
    }
    if (!admit_name(*name, index, *attributes.name)) {
        return;
    }
    FixtureValue read{};
    read.name = std::string(*name);
    read.text = std::string(*value);
    read.position = element_position(index);
    scratch.values.push_back(std::move(read));
}

void FixtureReader::read_records(std::uint32_t index, FormFixture& scratch) {
    const std::string_view element_name = name_of(index);
    const ElementAttributes attributes = attributes_of(index, "name columns shown-in");
    check_text(index);
    FixtureRecords records{};
    records.position = element_position(index);
    const std::optional<std::string_view> name = required(index, attributes.name, "name");
    const std::optional<std::string_view> columns = required(index, attributes.columns, "columns");
    bool usable = name && columns && admit_name(*name, index, *attributes.name);
    if (name) {
        records.name = std::string(*name);
    }
    if (columns) {
        const std::optional<std::vector<std::string>> written = list_of(index, *attributes.columns);
        usable = usable && written.has_value();
        if (written) {
            for (const std::string& spelled : *written) {
                const std::optional<BindingColumn> column = column_from(spelled);
                if (!column || column_name_repeated(records, (*column).name)) {
                    report(DiagnosticCode::form_value_invalid, attribute_position(index, *attributes.columns),
                           element_name, "columns",
                           "a column is name or name:text, name:boolean, name:integer or name:number, once: " +
                               spelled);
                    usable = false;
                    continue;
                }
                records.columns.push_back(*column);
            }
        }
    }
    if (attributes.shown_in) {
        const std::optional<std::vector<std::string>> shown = list_of(index, *attributes.shown_in);
        if (shown) {
            records.shown_in = *shown;
        }
    }
    const stxlib::xml::NodeRef element{index};
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
         child.has_value(); child = detail::xml_next_element(document_, *child)) {
        const std::uint32_t child_index = (*child).index;
        const std::string_view child_name = name_of(child_index);
        if (child_name != row_element) {
            report(DiagnosticCode::form_type_unknown, element_position(child_index), child_name, {},
                   "records hold rows");
            continue;
        }
        if (usable) {
            read_row(child_index, records);
        } else {
            static_cast<void>(attributes_of(child_index, "id values"));
            check_no_elements(child_index, "a row holds no elements: write its cells in its values attribute");
        }
    }
    if (usable) {
        scratch.records.push_back(std::move(records));
    }
}

void FixtureReader::read_row(std::uint32_t index, FixtureRecords& records) {
    const std::string_view element_name = name_of(index);
    const ElementAttributes attributes = attributes_of(index, "id values");
    check_text(index);
    check_no_elements(index, "a row holds no elements: write its cells in its values attribute");
    BindingRow row{};
    row.stable_id = "row-" + std::to_string(records.rows.size() + 1U);
    if (attributes.id) {
        row.stable_id = std::string(attribute_value(index, *attributes.id));
    }
    for (const BindingRow& earlier : records.rows) {
        if (earlier.stable_id != row.stable_id) {
            continue;
        }
        report(DiagnosticCode::form_identity_repeated, element_position(index), element_name, "id",
               "a row's stable ID is used once in its records: " + row.stable_id);
        return;
    }
    if (attributes.values) {
        const std::optional<std::vector<std::string>> written = list_of(index, *attributes.values);
        if (!written) {
            return;
        }
        if ((*written).size() > records.columns.size()) {
            report(DiagnosticCode::form_value_invalid, attribute_position(index, *attributes.values), element_name,
                   "values", "more values than the records' columns");
            return;
        }
        for (std::size_t column = 0U; column < (*written).size(); ++column) {
            const std::optional<BindingValue> cell = cell_from((*written)[column], records.columns[column].kind);
            if (!cell) {
                report(DiagnosticCode::form_value_invalid, attribute_position(index, *attributes.values),
                       element_name, "values",
                       "column " + records.columns[column].name + " cannot take " + (*written)[column]);
                return;
            }
            row.values.push_back(*cell);
        }
    }
    records.rows.push_back(std::move(row));
}

void FixtureReader::read_tree(std::uint32_t index, FormFixture& scratch) {
    const ElementAttributes attributes = attributes_of(index, "shown-in");
    check_text(index);
    FixtureTree tree{};
    tree.position = element_position(index);
    const std::optional<std::string_view> shown = required(index, attributes.shown_in, "shown-in");
    if (shown) {
        const std::optional<std::vector<std::string>> named = list_of(index, *attributes.shown_in);
        if (named) {
            tree.shown_in = *named;
        }
    }
    // The tree is at walk depth 1, its items at 2, theirs at 3: an item at
    // walk depth d is at item depth d - 2. Any other element is reported
    // and passed over with its content.
    stxlib::xml::Walk walk(document_, stxlib::xml::NodeRef{index});
    for (stxlib::xml::WalkStep step = walk.next(); step.event != stxlib::xml::WalkEvent::finished;
         step = walk.next()) {
        if (step.event != stxlib::xml::WalkEvent::start_element || step.depth == 1U) {
            continue;
        }
        const std::uint32_t child_index = step.node.index;
        const std::string_view child_name = name_of(child_index);
        if (child_name != item_element) {
            report(DiagnosticCode::form_type_unknown, element_position(child_index), child_name, {},
                   step.depth == 2U ? "a tree holds items" : "an item holds items");
            walk.skip_content();
            continue;
        }
        read_item(child_index, static_cast<std::size_t>(step.depth) - 2U, tree);
    }
    scratch.trees.push_back(std::move(tree));
}

void FixtureReader::read_item(std::uint32_t index, std::size_t depth, FixtureTree& tree) {
    const std::string_view element_name = name_of(index);
    const ElementAttributes attributes = attributes_of(index, "id text expanded");
    check_text(index);
    ++item_count_;
    FixtureTreeItem item{};
    item.depth = depth;
    item.stable_id = "item-" + std::to_string(item_count_);
    if (attributes.id) {
        item.stable_id = std::string(attribute_value(index, *attributes.id));
    }
    if (!item_ids_.insert(item.stable_id).second) {
        report(DiagnosticCode::form_identity_repeated, element_position(index), element_name, "id",
               "an item's stable ID is used once in the fixture: " + item.stable_id);
    }
    const std::optional<std::string_view> text = required(index, attributes.text, "text");
    if (text) {
        item.text = std::string(*text);
    }
    if (attributes.expanded) {
        const std::string_view written = attribute_value(index, *attributes.expanded);
        item.expanded = written == "true";
        if (written != "true" && written != "false") {
            report(DiagnosticCode::form_value_invalid, attribute_position(index, *attributes.expanded),
                   element_name, "expanded", "expanded is true or false");
        }
    }
    item.expandable = false;
    const stxlib::xml::NodeRef element{index};
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
         child.has_value(); child = detail::xml_next_element(document_, *child)) {
        if (name_of((*child).index) == item_element) {
            item.expandable = true;
        }
    }
    tree.items.push_back(std::move(item));
}

ElementAttributes FixtureReader::attributes_of(std::uint32_t index, std::string_view admitted) {
    const stxlib::xml::NodeRef element{index};
    const std::string_view element_name = name_of(index);
    ElementAttributes found{};
    const std::uint32_t attribute_count = static_cast<std::uint32_t>(document_.attribute_count(element));
    for (std::uint32_t attribute = 0U; attribute < attribute_count; ++attribute) {
        const std::string_view name = detail::xml_attribute_name(document_, element, attribute);
        // `admitted` lists names separated by single spaces; a name is
        // admitted when it is one of them whole.
        bool listed = false;
        std::size_t start = 0U;
        while (start <= admitted.size()) {
            const std::size_t end = admitted.find(' ', start);
            const std::string_view candidate =
                admitted.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
            if (candidate == name) {
                listed = true;
            }
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1U;
        }
        if (!listed) {
            report(DiagnosticCode::form_property_unknown, attribute_position(index, attribute), element_name, name,
                   std::string(element_name) + " takes " + std::string(admitted));
            continue;
        }
        if (name == "name") {
            found.name = attribute;
        } else if (name == "value") {
            found.value = attribute;
        } else if (name == "columns") {
            found.columns = attribute;
        } else if (name == "values") {
            found.values = attribute;
        } else if (name == "shown-in") {
            found.shown_in = attribute;
        } else if (name == "id") {
            found.id = attribute;
        } else if (name == "text") {
            found.text = attribute;
        } else {
            // The last name any element admits.
            found.expanded = attribute;
        }
    }
    return found;
}

void FixtureReader::check_text(std::uint32_t index) {
    if (xml_space_only(detail::xml_element_text(document_, stxlib::xml::NodeRef{index}))) {
        return;
    }
    report(DiagnosticCode::form_xml_invalid, element_position(index), name_of(index), {},
           "a fixture's elements hold no text: write values in attributes");
}

void FixtureReader::check_no_elements(std::uint32_t index, std::string_view holds) {
    const stxlib::xml::NodeRef element{index};
    for (std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
         child.has_value(); child = detail::xml_next_element(document_, *child)) {
        const std::uint32_t child_index = (*child).index;
        report(DiagnosticCode::form_type_unknown, element_position(child_index), name_of(child_index), {},
               std::string(holds));
    }
}

std::optional<std::string_view> FixtureReader::required(std::uint32_t index, std::optional<std::uint32_t> attribute,
                                                        std::string_view name) {
    if (attribute) {
        const std::string_view value = attribute_value(index, *attribute);
        return value;
    }
    const std::string_view element_name = name_of(index);
    report(DiagnosticCode::form_value_invalid, element_position(index), element_name, name,
           std::string(element_name) + " needs " + std::string(name));
    return std::nullopt;
}

std::optional<std::vector<std::string>> FixtureReader::list_of(std::uint32_t index, std::uint32_t attribute) {
    const std::string_view element_name = name_of(index);
    const std::string_view written_name = detail::xml_attribute_name(document_, stxlib::xml::NodeRef{index}, attribute);
    ListReading reading = read_list(attribute_value(index, attribute));
    if (reading.valid) {
        return std::move(reading.items);
    }
    if (!reading.escape.empty()) {
        report(DiagnosticCode::form_escape_invalid, attribute_position(index, attribute), element_name, written_name,
               reading.escape);
    } else {
        report(DiagnosticCode::form_value_invalid, attribute_position(index, attribute), element_name, written_name,
               "a quoted item ends with its quote and is followed by whitespace");
    }
    return std::nullopt;
}

bool FixtureReader::admit_name(std::string_view name, std::uint32_t index, std::uint32_t attribute) {
    if (!identifier(name)) {
        report(DiagnosticCode::form_value_invalid, attribute_position(index, attribute), name_of(document_.root().index), "name",
               "a name is one C++ identifier, as a binding's `to` writes it: " + std::string(name));
        return false;
    }
    if (!names_.insert(std::string(name)).second) {
        report(DiagnosticCode::form_identity_repeated, attribute_position(index, attribute), name_of(document_.root().index),
               "name", "a name is used once across the values and records: " + std::string(name));
        return false;
    }
    return true;
}

SourcePosition FixtureReader::element_position(std::uint32_t index) noexcept {
    if (index >= document_.node_count()) {
        return SourcePosition{};
    }
    const std::size_t offset = document_.location(stxlib::xml::NodeRef{index}).start_offset;
    const SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(offset)});
    return position;
}

SourcePosition FixtureReader::attribute_position(std::uint32_t index, std::uint32_t attribute) noexcept {
    if (index >= document_.node_count()) {
        return SourcePosition{};
    }
    const stxlib::xml::NodeRef element{index};
    if (attribute >= document_.attribute_count(element)) {
        return element_position(index);
    }
    const std::size_t offset = document_.attribute_location(element, attribute).name_offset;
    const SourcePosition position = cursor_.locate(ByteOffset{static_cast<std::uint32_t>(offset)});
    return position;
}

void FixtureReader::report(DiagnosticCode code, SourcePosition position, std::string_view rule,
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

} // namespace

namespace {

// One E819 of the fixture check, at `position` of the fixture.
void report_fixture(const theme_language::ThemeSource& source, const SourcePosition position, std::string rule,
                    std::string property, std::string detail, theme_language::ThemeDiagnosticList& diagnostics) {
    ThemeDiagnostic diagnostic{};
    diagnostic.code = DiagnosticCode::form_binding_source_refused;
    diagnostic.file = std::string(source.file);
    diagnostic.position = position;
    diagnostic.rule = std::move(rule);
    diagnostic.property = std::move(property);
    diagnostic.detail = std::move(detail);
    diagnostics.add(std::move(diagnostic));
}

// Whether the fixture text `text` reads as `kind`, through the one
// conversion path the mockup reads it with (as_type).
bool readable_as(const std::string& text, const BindingValueKind kind) {
    const BindingValue written{text};
    if (kind == BindingValueKind::boolean) {
        const bool read = as_type(written, types::boolean).has_value();
        return read;
    }
    if (kind == BindingValueKind::signed_integer) {
        const bool read = as_type(written, types::int32).has_value();
        return read;
    }
    const bool read = as_type(written, types::float64).has_value();
    return read;
}

// Whether `stable_id` names an object of `model` whose type is a control's
// (one that holds children; components do not).
bool names_control(const FormSchema& schema, const FormModel& model, const std::string& stable_id) {
    for (const FormObject& object : model.objects) {
        if (object.stable_id == stable_id && object.schema_type < schema.types.size() &&
            schema.types[object.schema_type].holds_children) {
            return true;
        }
    }
    return false;
}

// Every `shown-in` of `shown_in`, written at `position`, that names no
// control of the form.
bool check_shown_in(const theme_language::ThemeSource& source, const std::vector<std::string>& shown_in,
                    const SourcePosition position, const FormSchema& schema, const FormModel& model,
                    theme_language::ThemeDiagnosticList& diagnostics) {
    bool clean = true;
    for (const std::string& stable_id : shown_in) {
        if (!names_control(schema, model, stable_id)) {
            report_fixture(source, position, stable_id, "shown-in", "shown-in names no control of the form",
                           diagnostics);
            clean = false;
        }
    }
    return clean;
}

} // namespace

bool check_form_fixture(const theme_language::ThemeSource& source, const FormFixture& fixture,
                        const FormSchema& schema, const FormModel& model,
                        theme_language::ThemeDiagnosticList& diagnostics) {
    bool clean = true;
    // Each fixture value a scalar binding reads, once per name, as the
    // mockup makes its Value: the first binding's property kind.
    std::vector<std::string> checked{};
    for (const FormProperty& property : model.properties) {
        if (!property.binding || !(*property.binding).field.empty()) {
            continue;
        }
        const FormBinding& binding = *property.binding;
        const PropertyDescriptor& descriptor = form_property_descriptor(schema, model, property);
        const FormSchemaType& type = schema.types[model.objects[property.object.value].schema_type];
        const bool command_slot = type.bind_command != nullptr && descriptor.name == form_command_slot_name;
        const bool scalar = descriptor.kind == BindingValueKind::boolean ||
                            descriptor.kind == BindingValueKind::signed_integer ||
                            descriptor.kind == BindingValueKind::number;
        if (command_slot || !scalar || std::find(checked.begin(), checked.end(), binding.source) != checked.end()) {
            continue;
        }
        checked.push_back(binding.source);
        for (const FixtureValue& value : fixture.values) {
            if (value.name == binding.source && !readable_as(value.text, descriptor.kind)) {
                report_fixture(source, value.position, value.name, "value",
                               "the value " + value.text + " is not of the kind the bound property takes",
                               diagnostics);
                clean = false;
            }
        }
    }
    for (const FixtureRecords& records : fixture.records) {
        clean = check_shown_in(source, records.shown_in, records.position, schema, model, diagnostics) && clean;
    }
    for (const FixtureTree& tree : fixture.trees) {
        clean = check_shown_in(source, tree.shown_in, tree.position, schema, model, diagnostics) && clean;
    }
    return clean;
}

FormFixtureOutcome read_form_fixture(const theme_language::ThemeSource& source, FormFixture& fixture,
                                     theme_language::ThemeDiagnosticList& diagnostics) {
    if (xml_space_only(source.text)) {
        fixture = FormFixture{};
        return FormFixtureOutcome::read;
    }
    // Read into the form reader and given back before returning (the
    // syntax ends here), so a fixture read never keeps it.
    FormSyntax syntax{};
    if (read_form_syntax(source, syntax, diagnostics) != FormSyntaxOutcome::read) {
        return FormFixtureOutcome::refused;
    }
    FormFixture scratch{};
    FixtureReader reader(source, syntax, diagnostics);
    const bool read = reader.run(scratch);
    syntax.release();
    if (!read) {
        return FormFixtureOutcome::refused;
    }
    fixture = std::move(scratch);
    return FormFixtureOutcome::read;
}

} // namespace gui_forms::form_language

#include "../../collections/vector.hpp"
#include "../../collections/array.hpp"
#include "gui_forms/docking/dock_layout/dock_layout.hpp"

#include "dock_layout_internal.hpp"

#include "../../xml/xml_document/xml_document.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <ios>
#include <locale>
#include <optional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// The saved form (format 2), one element per record:
//
//   <dock_layout format application_version next_id>
//     <main_site> [<window x y width height monitor maximized/>] NODE </main_site>
//     <floating_site id x y width height monitor maximized> NODE </floating_site>  ...
//     <auto_hidden edge extent neighbour side ratio [split split_ratio]> <tool_stack/> </auto_hidden>  ...
//     <panel_record id kind last> [<docked/>] [<floating/>] [<auto_hidden/>] </panel_record> ...
//   </dock_layout>
//
//   NODE: <split id axis ratio> NODE NODE </split>
//         <tool_stack id selected> <panel id/> ... </tool_stack>
//         <document_stack id selected> <panel id/> ... </document_stack>
//         <document_area id> [NODE] </document_area>
//
// Unknown elements and attributes (a newer format's additions) are reported
// and kept (DK decision 48): attached to the known element they were found
// on (DockLayoutState::unknown_fields) and written back there, the
// attributes after the known ones and each child element after as many known
// children as preceded it in the file. An unknown element that holds
// <panel> references is the exception: it is dropped, and its panels become
// placeholders, since the panels may later be placed where this format puts
// them and must not appear twice.

namespace gui_forms {

namespace {

using detail::DockRegion;

// Numbers --------------------------------------------------------------

// The shortest form that reads back to the same double; locale-free.
[[nodiscard]] std::string format_double(double value) {
    const double normalized = value == 0.0 ? 0.0 : value;
    stx::Array<char, 64> buffer{};
    const std::to_chars_result written =
        std::to_chars(buffer.data(), buffer.data() + buffer.size(), normalized);
    const std::string text(buffer.data(), written.ptr);
    return text;
}

// Reads a whole finite double in the C locale.
[[nodiscard]] std::optional<double> parse_double(std::string_view text) {
    if (text.empty()) {
        return std::nullopt;
    }
    std::istringstream input{std::string(text)};
    input.imbue(std::locale::classic());
    double value = 0.0;
    input >> std::noskipws >> value;
    if (input.fail() || input.peek() != std::char_traits<char>::eof()) {
        return std::nullopt;
    }
    if (!std::isfinite(value)) {
        return std::nullopt;
    }
    const std::optional<double> parsed = value;
    return parsed;
}

[[nodiscard]] std::optional<std::uint32_t> parse_unsigned(std::string_view text) {
    std::uint32_t value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const std::from_chars_result parsed = std::from_chars(begin, end, value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end) {
        return std::nullopt;
    }
    const std::optional<std::uint32_t> result = value;
    return result;
}

// Names ----------------------------------------------------------------

[[nodiscard]] std::string_view side_name(DockSide side) noexcept {
    switch (side) {
    case DockSide::left: return "left";
    case DockSide::top: return "top";
    case DockSide::right: return "right";
    case DockSide::bottom: return "bottom";
    }
    return "left";
}

[[nodiscard]] std::optional<DockSide> parse_side(std::string_view text) noexcept {
    if (text == "left") {
        return DockSide::left;
    }
    if (text == "top") {
        return DockSide::top;
    }
    if (text == "right") {
        return DockSide::right;
    }
    if (text == "bottom") {
        return DockSide::bottom;
    }
    return std::nullopt;
}

[[nodiscard]] std::string_view kind_name(DockPanelKind kind) noexcept {
    const std::string_view name = kind == DockPanelKind::document ? "document" : "tool";
    return name;
}

[[nodiscard]] std::optional<DockPanelKind> parse_kind(std::string_view text) noexcept {
    if (text == "tool") {
        return DockPanelKind::tool;
    }
    if (text == "document") {
        return DockPanelKind::document;
    }
    return std::nullopt;
}

[[nodiscard]] std::string_view placement_name(DockPlacementKind placement) noexcept {
    switch (placement) {
    case DockPlacementKind::floating: return "floating";
    case DockPlacementKind::auto_hidden: return "auto_hidden";
    case DockPlacementKind::docked:
    case DockPlacementKind::hidden:
    case DockPlacementKind::absent: return "docked";
    }
    return "docked";
}

[[nodiscard]] std::optional<DockPlacementKind> parse_placement(std::string_view text) noexcept {
    if (text == "docked") {
        return DockPlacementKind::docked;
    }
    if (text == "floating") {
        return DockPlacementKind::floating;
    }
    if (text == "auto_hidden") {
        return DockPlacementKind::auto_hidden;
    }
    return std::nullopt;
}

[[nodiscard]] std::string_view frame_state_name(DockFrameState state) noexcept {
    switch (state) {
    case DockFrameState::normal: return "normal";
    case DockFrameState::minimized: return "minimized";
    case DockFrameState::maximized: return "maximized";
    }
    return "normal";
}

[[nodiscard]] std::optional<DockFrameState> parse_frame_state(std::string_view text) noexcept {
    if (text == "normal") {
        return DockFrameState::normal;
    }
    if (text == "minimized") {
        return DockFrameState::minimized;
    }
    if (text == "maximized") {
        return DockFrameState::maximized;
    }
    return std::nullopt;
}

[[nodiscard]] std::string_view boolean_name(bool value) noexcept {
    const std::string_view name = value ? "true" : "false";
    return name;
}

// Writing --------------------------------------------------------------

void add_attribute(XmlElement& element, std::string_view name, std::string_view value) {
    XmlAttribute attribute{};
    attribute.name.assign(name);
    attribute.value.assign(value);
    element.attributes.push_back(std::move(attribute));
}

void add_number(XmlElement& element, std::string_view name, std::uint32_t value) {
    const std::string text = std::to_string(value);
    add_attribute(element, name, text);
}

void add_double(XmlElement& element, std::string_view name, double value) {
    const std::string text = format_double(value);
    add_attribute(element, name, text);
}

void add_frame(XmlElement& element, Rect frame) {
    add_double(element, "x", frame.x);
    add_double(element, "y", frame.y);
    add_double(element, "width", frame.width);
    add_double(element, "height", frame.height);
}

[[nodiscard]] XmlElement element_named(std::string_view name) {
    XmlElement element{};
    element.name.assign(name);
    return element;
}

[[nodiscard]] DockUnknownOwner owner_of(DockUnknownOwnerKind kind, std::uint32_t id = 0,
                                        const DockPanelId& panel = DockPanelId{}) {
    DockUnknownOwner owner{};
    owner.kind = kind;
    owner.id = id;
    owner.panel = panel;
    return owner;
}

// The element an owner names, in words, for a diagnostic.
[[nodiscard]] std::string unknown_owner_text(const DockUnknownOwner& owner) {
    switch (owner.kind) {
    case DockUnknownOwnerKind::layout: return "dock_layout";
    case DockUnknownOwnerKind::main_site: return "main_site";
    case DockUnknownOwnerKind::window: return "main_site/window";
    case DockUnknownOwnerKind::floating_site: return "floating_site " + std::to_string(owner.id);
    case DockUnknownOwnerKind::auto_hidden: return "auto_hidden " + std::to_string(owner.id);
    case DockUnknownOwnerKind::node: return "node " + std::to_string(owner.id);
    case DockUnknownOwnerKind::panel: return "panel " + owner.panel.value;
    case DockUnknownOwnerKind::panel_record: return "panel_record " + owner.panel.value;
    case DockUnknownOwnerKind::docked_memory: return "panel_record " + owner.panel.value + "/docked";
    case DockUnknownOwnerKind::floating_memory: return "panel_record " + owner.panel.value + "/floating";
    case DockUnknownOwnerKind::auto_hidden_memory: return "panel_record " + owner.panel.value + "/auto_hidden";
    case DockUnknownOwnerKind::frame_memory: return "panel_record " + owner.panel.value + "/frame";
    }
    return "?";
}

// Writes an element's kept unknown fields back: its unknown attributes after
// the known ones (a name the writer now writes itself wins), and each unknown
// child after as many known children as preceded it in the file.
void add_unknown_fields(const DockLayoutState& state, const DockUnknownOwner& owner, XmlElement& element) {
    const DockUnknownFields* fields = detail::find_unknown_fields(state, owner);
    if (fields == nullptr) {
        return;
    }
    for (const XmlAttribute& attribute : (*fields).attributes) {
        if (element.find_attribute(attribute.name) != nullptr) {
            continue;
        }
        element.attributes.push_back(attribute);
    }
    if ((*fields).children.empty()) {
        return;
    }
    std::vector<XmlElement> known = std::move(element.children);
    element.children.clear();
    element.children.reserve(known.size() + (*fields).children.size());
    std::size_t next = 0U;
    for (std::size_t index = 0; index <= known.size(); ++index) {
        while (next < (*fields).children.size() && (*fields).children[next].after_known <= index) {
            element.children.push_back((*fields).children[next].element);
            ++next;
        }
        if (index < known.size()) {
            element.children.push_back(std::move(known[index]));
        }
    }
    while (next < (*fields).children.size()) {
        element.children.push_back((*fields).children[next].element);
        ++next;
    }
}

// Recurses once per node level: a committed tree is at most
// dock_maximum_depth deep (the invariant check).
// recursion-bound: dock_maximum_depth; stack 256 bytes per level
[[nodiscard]] XmlElement node_element(const DockLayoutState& state, DockNodeId id) {
    const DockNode& node = *detail::find_dock_node(state, id);
    XmlElement element{};
    if (node.kind == DockNodeKind::split) {
        element.name = "split";
        add_number(element, "id", node.id.value);
        add_attribute(element, "axis", node.axis == DockAxis::horizontal ? "horizontal" : "vertical");
        add_double(element, "ratio", node.ratio);
        element.children.push_back(node_element(state, node.first));
        element.children.push_back(node_element(state, node.second));
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::node, node.id.value), element);
        return element;
    }
    if (node.kind == DockNodeKind::document_area) {
        element.name = "document_area";
        add_number(element, "id", node.id.value);
        // Written only for frames, so a layout in tabs keeps the form
        // written before the frames presentation existed.
        if (state.document_presentation == DockDocumentPresentation::frames) {
            add_attribute(element, "presentation", "frames");
        }
        if (!(node.first == DockNodeId{})) {
            element.children.push_back(node_element(state, node.first));
        }
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::node, node.id.value), element);
        return element;
    }
    element.name = node.kind == DockNodeKind::tool_stack ? "tool_stack" : "document_stack";
    add_number(element, "id", node.id.value);
    add_number(element, "selected", node.selected);
    for (const DockPanelId& panel : node.panels) {
        XmlElement panel_element = element_named("panel");
        add_attribute(panel_element, "id", panel.value);
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::panel, 0, panel), panel_element);
        element.children.push_back(std::move(panel_element));
    }
    add_unknown_fields(state, owner_of(DockUnknownOwnerKind::node, node.id.value), element);
    return element;
}

[[nodiscard]] XmlElement record_element(const DockLayoutState& state, const DockPanelRecord& record) {
    XmlElement element = element_named("panel_record");
    add_attribute(element, "id", record.id.value);
    add_attribute(element, "kind", kind_name(record.kind));
    add_attribute(element, "last", placement_name(record.last_placement));
    if (record.docked.present()) {
        const DockDockedMemory& memory = (*record.docked.value());
        XmlElement docked = element_named("docked");
        add_number(docked, "stack", memory.stack.value);
        add_number(docked, "index", memory.index);
        add_number(docked, "neighbour", memory.neighbour.value);
        add_attribute(docked, "side", side_name(memory.side));
        add_double(docked, "ratio", memory.ratio);
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::docked_memory, 0, record.id), docked);
        element.children.push_back(std::move(docked));
    }
    if (record.floating.present()) {
        const DockFloatingMemory& memory = (*record.floating.value());
        XmlElement floating = element_named("floating");
        add_number(floating, "site", memory.site.value);
        add_frame(floating, memory.frame);
        add_attribute(floating, "monitor", memory.monitor_id);
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::floating_memory, 0, record.id), floating);
        element.children.push_back(std::move(floating));
    }
    if (record.auto_hidden.present()) {
        const DockAutoHideMemory& memory = (*record.auto_hidden.value());
        XmlElement hidden = element_named("auto_hidden");
        add_number(hidden, "stack", memory.stack.value);
        add_attribute(hidden, "edge", side_name(memory.edge));
        add_double(hidden, "extent", memory.extent);
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::auto_hidden_memory, 0, record.id), hidden);
        element.children.push_back(std::move(hidden));
    }
    if (record.frame.present()) {
        const DockFrameMemory& memory = (*record.frame.value());
        XmlElement frame = element_named("frame");
        add_frame(frame, memory.bounds);
        add_attribute(frame, "state", frame_state_name(memory.state));
        add_number(frame, "icon_slot", memory.icon_slot);
        add_number(frame, "order", memory.order);
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::frame_memory, 0, record.id), frame);
        element.children.push_back(std::move(frame));
    }
    add_unknown_fields(state, owner_of(DockUnknownOwnerKind::panel_record, 0, record.id), element);
    return element;
}

[[nodiscard]] XmlElement layout_element(const DockLayoutState& state) {
    XmlElement root = element_named("dock_layout");
    add_number(root, "format", dock_layout_format_version);
    add_number(root, "application_version", state.application_version);
    add_number(root, "next_id", state.next_id);

    XmlElement main_site = element_named("main_site");
    if (state.main_window.present()) {
        const DockWindowFrame& window = (*state.main_window.value());
        XmlElement window_element = element_named("window");
        add_frame(window_element, window.frame);
        add_attribute(window_element, "monitor", window.monitor_id);
        add_attribute(window_element, "maximized", boolean_name(window.maximized));
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::window), window_element);
        main_site.children.push_back(std::move(window_element));
    }
    main_site.children.push_back(node_element(state, state.main_root));
    add_unknown_fields(state, owner_of(DockUnknownOwnerKind::main_site), main_site);
    root.children.push_back(std::move(main_site));

    for (const DockFloatingSite& site : state.floating_sites) {
        XmlElement element = element_named("floating_site");
        add_number(element, "id", site.id.value);
        add_frame(element, site.frame);
        add_attribute(element, "monitor", site.monitor_id);
        add_attribute(element, "maximized", boolean_name(site.maximized));
        element.children.push_back(node_element(state, site.root));
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::floating_site, site.id.value), element);
        root.children.push_back(std::move(element));
    }
    for (const DockAutoHideEntry& entry : state.auto_hidden) {
        XmlElement element = element_named("auto_hidden");
        add_attribute(element, "edge", side_name(entry.edge));
        add_double(element, "extent", entry.extent);
        add_number(element, "neighbour", entry.neighbour.value);
        add_attribute(element, "side", side_name(entry.side));
        add_double(element, "ratio", entry.ratio);
        // Written only when there is a split to recreate, so a layout without
        // one keeps the form written before these attributes existed.
        if (!(entry.split == DockNodeId{})) {
            add_number(element, "split", entry.split.value);
            add_double(element, "split_ratio", entry.split_ratio);
        }
        element.children.push_back(node_element(state, entry.stack));
        add_unknown_fields(state, owner_of(DockUnknownOwnerKind::auto_hidden, entry.stack.value), element);
        root.children.push_back(std::move(element));
    }
    for (const DockPanelRecord& record : state.panels) {
        root.children.push_back(record_element(state, record));
    }
    add_unknown_fields(state, owner_of(DockUnknownOwnerKind::layout), root);
    return root;
}

// Reading --------------------------------------------------------------

void report(std::vector<DockRestoreDiagnostic>& diagnostics, DockRestoreDiagnosticKind kind, std::string detail) {
    DockRestoreDiagnostic diagnostic{};
    diagnostic.kind = kind;
    diagnostic.detail = std::move(detail);
    diagnostics.push_back(std::move(diagnostic));
}

// Builds a state from a read document, borrowed for the load. Required
// values that are missing or invalid fail the whole load (the layout then
// keeps what it held); unknown elements and attributes are reported and
// kept with the element they were found on (DK decision 48; see
// unknown_element for the one exception). Nothing recurses: the node tree
// is read with an explicit stack of open nodes (load_node), and whole
// subtrees by Walks.
//
// Format 1 spelled a stack as <stack kind="tool|document">; format 2 names
// the two kinds of stack. A format 1 document is read as if migrated: such
// a stack answers to its format 2 name and has no kind attribute (name_of,
// find, kept). A stack with another kind keeps its name and is then
// dropped as an unknown element.
class DockLayoutLoader final {
public:
    DockLayoutLoader(const stxlib::xml::Document& document, const bool format_1,
                     std::vector<DockRestoreDiagnostic>& diagnostics)
        : document_(document), root_(document.root()), format_1_(format_1), diagnostics_(diagnostics) {}

    bool load() {
        const DockUnknownOwner layout = owner_of(DockUnknownOwnerKind::layout);
        check_attributes(root_, {"format", "application_version", "next_id"}, layout);
        const std::optional<std::string_view> application = find(root_, "application_version");
        if (application.has_value()) {
            const std::optional<std::uint32_t> version = parse_unsigned(*application);
            if (!version.has_value()) {
                return invalid("dock_layout", "application_version", *application);
            }
            state_.application_version = *version;
        }
        std::uint32_t saved_next = 1;
        const std::optional<std::string_view> next = find(root_, "next_id");
        if (next.has_value()) {
            const std::optional<std::uint32_t> value = parse_unsigned(*next);
            // An exhausted layout saves next_id at the limit; beyond it, the
            // count would wrap to the null ID.
            if (!value.has_value() || *value > dock_identity_limit) {
                return invalid("dock_layout", "next_id", *next);
            }
            saved_next = *value;
        }
        bool main_seen = false;
        std::size_t known = 0U;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(root_); child.has_value();
             child = next_sibling(*child)) {
            const std::string_view name = name_of(*child);
            bool read = true;
            if (name == "main_site") {
                if (main_seen) {
                    return structure("dock_layout has two main sites");
                }
                main_seen = true;
                read = load_main_site(*child);
            } else if (name == "floating_site") {
                read = load_floating_site(*child);
            } else if (name == "auto_hidden") {
                read = load_auto_hidden(*child);
            } else if (name == "panel_record") {
                read = load_record(*child);
            } else {
                unknown_element("dock_layout", *child, layout, known);
                continue;
            }
            if (!read) {
                return false;
            }
            ++known;
        }
        if (!main_seen) {
            return structure("dock_layout has no main site");
        }
        // read_id keeps every ID below dock_identity_limit, so this sum is at
        // most the limit and cannot wrap.
        const std::uint32_t after_largest = largest_id_ + 1U;
        state_.next_id = std::max(saved_next, after_largest);
        ensure_records();
        return true;
    }

    // The nodes and records are kept in file order while loading, each found
    // through its index, and sorted once here: a sorted insert per element
    // moved the whole vector for IDs in descending order (audit R-041).
    [[nodiscard]] DockLayoutState take_state() {
        std::sort(state_.nodes.begin(), state_.nodes.end(), NodeOrder{});
        std::sort(state_.panels.begin(), state_.panels.end(), RecordOrder{});
        node_at_.clear();
        record_at_.clear();
        DockLayoutState state = std::move(state_);
        return state;
    }

private:
    struct OwnerOrder final {
        bool operator()(const DockUnknownOwner& left, const DockUnknownOwner& right) const noexcept {
            if (left.kind != right.kind) {
                return left.kind < right.kind;
            }
            if (left.id != right.id) {
                return left.id < right.id;
            }
            return left.panel < right.panel;
        }
    };
    struct NodeOrder final {
        bool operator()(const DockNode& left, const DockNode& right) const noexcept { return left.id < right.id; }
    };
    struct RecordOrder final {
        bool operator()(const DockPanelRecord& left, const DockPanelRecord& right) const noexcept {
            return left.id < right.id;
        }
    };

    void add_node(DockNode&& node) {
        const std::uint32_t id = node.id.value;
        state_.nodes.push_back(std::move(node));
        node_at_[id] = state_.nodes.size() - 1U;
    }

    [[nodiscard]] DockNode* node_of(DockNodeId id) {
        const std::map<std::uint32_t, std::size_t>::const_iterator found = node_at_.find(id.value);
        if (found == node_at_.end()) {
            return nullptr;
        }
        return &state_.nodes[(*found).second];
    }

    void add_record(DockPanelRecord&& record) {
        DockPanelId id = record.id;
        state_.panels.push_back(std::move(record));
        record_at_.emplace(std::move(id), state_.panels.size() - 1U);
    }

    [[nodiscard]] bool has_record(const DockPanelId& id) const { return record_at_.contains(id); }

    // A node element (split or document area) whose children are being read.
    struct NodeFrame final {
        stxlib::xml::NodeRef element{};
        std::uint32_t id{0};
        DockUnknownOwner owner{};
        bool split{false};
        DockAxis axis{DockAxis::horizontal};
        double ratio{0.5};
        std::vector<DockNodeId> children{};
        std::optional<stxlib::xml::NodeRef> next{};
        std::size_t known{0U};
    };

    // The document read as format 2 (see the class comment).
    [[nodiscard]] bool migrated(const stxlib::xml::NodeRef element) const noexcept {
        if (!format_1_ || detail::xml_name(document_, element) != "stack") {
            return false;
        }
        const std::optional<std::string_view> kind = detail::xml_find_attribute(document_, element, "kind");
        const bool renamed = kind.has_value() && (*kind == "tool" || *kind == "document");
        return renamed;
    }

    [[nodiscard]] std::string_view name_of(const stxlib::xml::NodeRef element) const noexcept {
        if (!migrated(element)) {
            return detail::xml_name(document_, element);
        }
        const std::string_view kind = *detail::xml_find_attribute(document_, element, "kind");
        const std::string_view name = kind == "tool" ? "tool_stack" : "document_stack";
        return name;
    }

    [[nodiscard]] std::optional<std::string_view> find(const stxlib::xml::NodeRef element,
                                                       const std::string_view name) const noexcept {
        if (name == "kind" && migrated(element)) {
            return std::nullopt;
        }
        const std::optional<std::string_view> value = detail::xml_find_attribute(document_, element, name);
        return value;
    }

    // Whether the attribute at `index` is read (a migrated stack's kind is not).
    [[nodiscard]] bool kept(const stxlib::xml::NodeRef element, const std::size_t index) const noexcept {
        const bool dropped = detail::xml_attribute_name(document_, element, index) == "kind" && migrated(element);
        return !dropped;
    }

    [[nodiscard]] std::optional<stxlib::xml::NodeRef> first_child(const stxlib::xml::NodeRef element) const noexcept {
        const std::optional<stxlib::xml::NodeRef> child = detail::xml_first_element(document_, element);
        return child;
    }

    [[nodiscard]] std::optional<stxlib::xml::NodeRef> next_sibling(const stxlib::xml::NodeRef element) const noexcept {
        const std::optional<stxlib::xml::NodeRef> sibling = detail::xml_next_element(document_, element);
        return sibling;
    }

    void report(DockRestoreDiagnosticKind kind, std::string detail) {
        ::gui_forms::report(diagnostics_, kind, std::move(detail));
    }

    bool invalid(std::string_view where, std::string_view attribute, std::string_view value) {
        std::string detail(where);
        detail.append(": ");
        detail.append(attribute);
        detail.append(" \"");
        detail.append(value);
        detail.append("\"");
        report(DockRestoreDiagnosticKind::invalid_value, std::move(detail));
        return false;
    }

    bool structure(std::string detail) {
        report(DockRestoreDiagnosticKind::structure_invalid, std::move(detail));
        return false;
    }

    // The kept unknown fields of an owner, added on first use.
    // Found through fields_at_, not by a walk of every owner per element.
    DockUnknownFields& fields_of(const DockUnknownOwner& owner) {
        const std::map<DockUnknownOwner, std::size_t, OwnerOrder>::const_iterator found = fields_at_.find(owner);
        if (found != fields_at_.end()) {
            return state_.unknown_fields[(*found).second];
        }
        DockUnknownFields fields{};
        fields.owner = owner;
        state_.unknown_fields.push_back(std::move(fields));
        fields_at_.emplace(owner, state_.unknown_fields.size() - 1U);
        return state_.unknown_fields.back();
    }

    // Reports and keeps the attributes a known element has beyond `known`.
    void check_attributes(const stxlib::xml::NodeRef element, std::initializer_list<std::string_view> known,
                          const DockUnknownOwner& owner) {
        const std::size_t count = document_.attribute_count(element);
        for (std::size_t at = 0U; at < count; ++at) {
            if (!kept(element, at)) {
                continue;
            }
            const std::string_view name = detail::xml_attribute_name(document_, element, at);
            const bool listed = std::find(known.begin(), known.end(), name) != known.end();
            if (listed) {
                continue;
            }
            report(DockRestoreDiagnosticKind::unknown_attribute, std::string(name_of(element)) + ": " + std::string(name));
            XmlAttribute attribute{};
            attribute.name.assign(name);
            attribute.value.assign(detail::xml_attribute_value(document_, element, at));
            fields_of(owner).attributes.push_back(std::move(attribute));
        }
    }

    // Whether `element` or anything below it is a <panel>, by a Walk.
    [[nodiscard]] bool holds_panels(const stxlib::xml::NodeRef element) const noexcept {
        stxlib::xml::Walk walk(document_, element);
        for (stxlib::xml::WalkStep step = walk.next(); step.event != stxlib::xml::WalkEvent::finished;
             step = walk.next()) {
            if (step.event == stxlib::xml::WalkEvent::start_element && name_of(step.node) == "panel") {
                return true;
            }
        }
        return false;
    }

    // `element` and everything below it as a kept XmlElement, read as
    // format 2, by a Walk. Each open element is the last child of the one
    // before it on `open`, and a child is only ever added to the last open
    // element, so no pointer on `open` is invalidated by an addition.
    [[nodiscard]] XmlElement copy_element(const stxlib::xml::NodeRef element) const {
        XmlElement copied{};
        std::vector<XmlElement*> open{};
        stxlib::xml::Walk walk(document_, element);
        for (stxlib::xml::WalkStep step = walk.next(); step.event != stxlib::xml::WalkEvent::finished;
             step = walk.next()) {
            if (step.event == stxlib::xml::WalkEvent::end_element) {
                open.pop_back();
                continue;
            }
            if (step.event != stxlib::xml::WalkEvent::start_element) {
                continue;
            }
            XmlElement* made = &copied;
            if (!open.empty()) {
                (*open.back()).children.emplace_back();
                made = &(*open.back()).children.back();
            }
            (*made).name.assign(name_of(step.node));
            const std::size_t count = document_.attribute_count(step.node);
            for (std::size_t at = 0U; at < count; ++at) {
                if (!kept(step.node, at)) {
                    continue;
                }
                XmlAttribute attribute{};
                attribute.name.assign(detail::xml_attribute_name(document_, step.node, at));
                attribute.value.assign(detail::xml_attribute_value(document_, step.node, at));
                (*made).attributes.push_back(std::move(attribute));
            }
            (*made).text.assign(detail::xml_element_text(document_, step.node));
            open.push_back(made);
        }
        return copied;
    }

    // Reports an unknown child element of `owner`'s element, found after
    // `known_before` known children, and keeps it whole; one holding panel
    // references is dropped instead and its panels become placeholders.
    void unknown_element(std::string_view where, const stxlib::xml::NodeRef element, const DockUnknownOwner& owner,
                         std::size_t known_before) {
        report(DockRestoreDiagnosticKind::unknown_element, std::string(where) + "/" + std::string(name_of(element)));
        if (holds_panels(element)) {
            harvest_panels(element);
            return;
        }
        DockUnknownChild child{};
        child.after_known = known_before;
        child.element = copy_element(element);
        fields_of(owner).children.push_back(std::move(child));
    }

    // Every <panel> at or below `element`, in document order, by a Walk.
    void harvest_panels(const stxlib::xml::NodeRef element) {
        stxlib::xml::Walk walk(document_, element);
        for (stxlib::xml::WalkStep step = walk.next(); step.event != stxlib::xml::WalkEvent::finished;
             step = walk.next()) {
            if (step.event != stxlib::xml::WalkEvent::start_element || name_of(step.node) != "panel") {
                continue;
            }
            const std::optional<std::string_view> id = find(step.node, "id");
            if (!id.has_value() || (*id).empty()) {
                continue;
            }
            const DockPanelId panel{std::string(*id)};
            if (seen(panel)) {
                continue;
            }
            seen_panels_.insert(panel);
            orphans_.push_back(panel);
            report(DockRestoreDiagnosticKind::panel_moved_to_placeholder, panel.value);
        }
    }

    [[nodiscard]] bool seen(const DockPanelId& panel) const {
        const bool found = seen_panels_.contains(panel);
        return found;
    }

    bool read_id(const stxlib::xml::NodeRef element, std::uint32_t& id) {
        const std::optional<std::string_view> attribute = find(element, "id");
        if (!attribute.has_value()) {
            return invalid(name_of(element), "id", "");
        }
        const std::optional<std::uint32_t> value = parse_unsigned(*attribute);
        if (!value.has_value() || *value == 0U || *value >= dock_identity_limit) {
            return invalid(name_of(element), "id", *attribute);
        }
        const bool repeated = used_ids_.contains(*value);
        if (repeated) {
            return invalid(name_of(element), "id (repeated)", *attribute);
        }
        used_ids_.insert(*value);
        largest_id_ = std::max(largest_id_, *value);
        id = *value;
        return true;
    }

    bool read_double(const stxlib::xml::NodeRef element, std::string_view name, double& value) {
        const std::optional<std::string_view> attribute = find(element, name);
        if (!attribute.has_value()) {
            return invalid(name_of(element), name, "");
        }
        const std::optional<double> parsed = parse_double(*attribute);
        if (!parsed.has_value()) {
            return invalid(name_of(element), name, *attribute);
        }
        value = *parsed;
        return true;
    }

    bool read_side(const stxlib::xml::NodeRef element, std::string_view name, DockSide& side) {
        const std::optional<std::string_view> attribute = find(element, name);
        if (!attribute.has_value()) {
            return invalid(name_of(element), name, "");
        }
        const std::optional<DockSide> parsed = parse_side(*attribute);
        if (!parsed.has_value()) {
            return invalid(name_of(element), name, *attribute);
        }
        side = *parsed;
        return true;
    }

    bool read_node_reference(const stxlib::xml::NodeRef element, std::string_view name, DockNodeId& node) {
        const std::optional<std::string_view> attribute = find(element, name);
        if (!attribute.has_value()) {
            return invalid(name_of(element), name, "");
        }
        const std::optional<std::uint32_t> parsed = parse_unsigned(*attribute);
        if (!parsed.has_value()) {
            return invalid(name_of(element), name, *attribute);
        }
        node = DockNodeId{*parsed};
        return true;
    }

    bool read_frame(const stxlib::xml::NodeRef element, Rect& frame) {
        if (!read_double(element, "x", frame.x)) {
            return false;
        }
        if (!read_double(element, "y", frame.y)) {
            return false;
        }
        if (!read_double(element, "width", frame.width)) {
            return false;
        }
        if (!read_double(element, "height", frame.height)) {
            return false;
        }
        if (frame.width <= 0.0 || frame.height <= 0.0) {
            return invalid(name_of(element), "width or height", "");
        }
        return true;
    }

    bool read_boolean(const stxlib::xml::NodeRef element, std::string_view name, bool& value) {
        const std::optional<std::string_view> attribute = find(element, name);
        if (!attribute.has_value()) {
            return true;
        }
        if (*attribute == "true") {
            value = true;
        } else if (*attribute == "false") {
            value = false;
        } else {
            return invalid(name_of(element), name, *attribute);
        }
        return true;
    }

    [[nodiscard]] std::string monitor_of(const stxlib::xml::NodeRef element) const {
        const std::optional<std::string_view> attribute = find(element, "monitor");
        std::string monitor = attribute.has_value() ? std::string(*attribute) : std::string{};
        return monitor;
    }

    [[nodiscard]] static bool is_node_name(std::string_view name) noexcept {
        const bool node = name == "split" || name == "tool_stack" || name == "document_stack" ||
                          name == "document_area";
        return node;
    }

    // Reads one node and its subtree (element names a node: is_node_name);
    // node is none when it was dropped (an empty stack, or a split left with
    // nothing). A split left with one child is replaced by it. A split or
    // document area is opened (open_node: its own attributes), its children
    // read in order, then closed (close_node: the node made from them), on
    // an explicit stack of open nodes at most dock_layout_maximum_xml_depth
    // deep (the read's bound); a stack is read whole (load_stack).
    bool load_node(const stxlib::xml::NodeRef element, DockNodeId& node) {
        node = DockNodeId{};
        std::vector<NodeFrame> frames{};
        // The node the last finished element made (none when dropped), and
        // whether one finished since the frame on top last read it.
        DockNodeId finished{};
        bool reported = false;
        if (!enter_node(element, frames, finished)) {
            return false;
        }
        if (frames.empty()) {
            node = finished;
            return true;
        }
        while (!frames.empty()) {
            if (reported) {
                NodeFrame& parent = frames.back();
                if (!(finished == DockNodeId{})) {
                    parent.children.push_back(finished);
                }
                ++parent.known;
                reported = false;
            }
            if (frames.back().next.has_value()) {
                const stxlib::xml::NodeRef child = *frames.back().next;
                frames.back().next = next_sibling(child);
                if (!is_node_name(name_of(child))) {
                    const NodeFrame& parent = frames.back();
                    unknown_element(name_of(parent.element), child, parent.owner, parent.known);
                    continue;
                }
                const std::size_t open = frames.size();
                if (!enter_node(child, frames, finished)) {
                    return false;
                }
                // A stack finished at once; a split or area is now on top.
                reported = frames.size() == open;
                continue;
            }
            DockNodeId made{};
            if (!close_node(frames.back(), made)) {
                return false;
            }
            frames.pop_back();
            finished = made;
            reported = true;
        }
        node = finished;
        return true;
    }

    // A split or document area: its attributes read and a frame pushed for
    // its children. A stack: read whole into `finished`.
    bool enter_node(const stxlib::xml::NodeRef element, std::vector<NodeFrame>& frames, DockNodeId& finished) {
        const std::string_view name = name_of(element);
        if (name == "split") {
            NodeFrame frame{};
            frame.element = element;
            frame.split = true;
            if (!read_id(element, frame.id)) {
                return false;
            }
            frame.owner = owner_of(DockUnknownOwnerKind::node, frame.id);
            check_attributes(element, {"id", "axis", "ratio"}, frame.owner);
            const std::optional<std::string_view> axis = find(element, "axis");
            const std::string_view axis_text = axis.has_value() ? *axis : std::string_view{};
            if (axis_text != "horizontal" && axis_text != "vertical") {
                return invalid("split", "axis", axis_text);
            }
            frame.axis = axis_text == "horizontal" ? DockAxis::horizontal : DockAxis::vertical;
            if (!read_double(element, "ratio", frame.ratio)) {
                return false;
            }
            if (!(frame.ratio > 0.0 && frame.ratio < 1.0)) {
                return invalid("split", "ratio", format_double(frame.ratio));
            }
            frame.next = first_child(element);
            frames.push_back(std::move(frame));
            return true;
        }
        if (name == "document_area") {
            NodeFrame frame{};
            frame.element = element;
            if (!read_id(element, frame.id)) {
                return false;
            }
            frame.owner = owner_of(DockUnknownOwnerKind::node, frame.id);
            check_attributes(element, {"id", "presentation"}, frame.owner);
            const std::optional<std::string_view> presentation = find(element, "presentation");
            if (presentation.has_value()) {
                if (*presentation == "frames") {
                    state_.document_presentation = DockDocumentPresentation::frames;
                } else if (*presentation == "tabs") {
                    state_.document_presentation = DockDocumentPresentation::tabs;
                } else {
                    return invalid("document_area", "presentation", *presentation);
                }
            }
            frame.next = first_child(element);
            frames.push_back(std::move(frame));
            return true;
        }
        finished = DockNodeId{};
        const bool stack = load_stack(element, finished);
        return stack;
    }

    // The node a split or document area makes from its children read.
    bool close_node(const NodeFrame& frame, DockNodeId& node) {
        node = DockNodeId{};
        const std::vector<DockNodeId>& children = frame.children;
        if (frame.split) {
            if (children.size() > 2U) {
                return structure("split " + std::to_string(frame.id) + " has more than two children");
            }
            if (children.size() < 2U) {
                if (children.size() == 1U) {
                    node = children[0];
                }
                return true;
            }
            DockNode split{};
            split.id = DockNodeId{frame.id};
            split.kind = DockNodeKind::split;
            split.axis = frame.axis;
            split.ratio = frame.ratio;
            split.first = children[0];
            split.second = children[1];
            set_parent(children[0], split.id);
            set_parent(children[1], split.id);
            add_node(std::move(split));
            node = DockNodeId{frame.id};
            return true;
        }
        if (children.size() > 1U) {
            return structure("the document area has more than one child");
        }
        DockNode area{};
        area.id = DockNodeId{frame.id};
        area.kind = DockNodeKind::document_area;
        if (children.size() == 1U) {
            area.first = children[0];
            set_parent(children[0], area.id);
        }
        add_node(std::move(area));
        node = DockNodeId{frame.id};
        return true;
    }

    // A <tool_stack> or <document_stack>: its panels in order, a panel seen
    // before in the file reported and skipped; an empty stack is dropped.
    bool load_stack(const stxlib::xml::NodeRef element, DockNodeId& node) {
        const std::string element_name(name_of(element));
        std::uint32_t id = 0;
        if (!read_id(element, id)) {
            return false;
        }
        const DockUnknownOwner owner = owner_of(DockUnknownOwnerKind::node, id);
        check_attributes(element, {"id", "selected"}, owner);
        std::uint32_t selected = 0;
        const std::optional<std::string_view> selected_attribute = find(element, "selected");
        if (selected_attribute.has_value()) {
            const std::optional<std::uint32_t> value = parse_unsigned(*selected_attribute);
            if (!value.has_value()) {
                return invalid(element_name, "selected", *selected_attribute);
            }
            selected = *value;
        }
        DockNode stack{};
        stack.id = DockNodeId{id};
        stack.kind = element_name == "tool_stack" ? DockNodeKind::tool_stack : DockNodeKind::document_stack;
        std::size_t known = 0U;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(element); child.has_value();
             child = next_sibling(*child)) {
            if (name_of(*child) != "panel") {
                unknown_element(element_name, *child, owner, known);
                continue;
            }
            const std::optional<std::string_view> panel_id = find(*child, "id");
            if (!panel_id.has_value() || (*panel_id).empty()) {
                return invalid("panel", "id", "");
            }
            const DockPanelId panel{std::string(*panel_id)};
            ++known;
            if (seen(panel)) {
                report(DockRestoreDiagnosticKind::duplicate_panel, panel.value);
                continue;
            }
            const DockUnknownOwner panel_owner = owner_of(DockUnknownOwnerKind::panel, 0, panel);
            check_attributes(*child, {"id"}, panel_owner);
            // A <panel> has no known children: any it has are kept whole.
            unknown_children("panel", *child, panel_owner);
            seen_panels_.insert(panel);
            stack.panels.push_back(panel);
        }
        if (stack.panels.empty()) {
            return true;
        }
        if (selected >= stack.panels.size()) {
            report(DockRestoreDiagnosticKind::invalid_value,
                   element_name + " " + std::to_string(id) + ": selected past its end");
            selected = 0;
        }
        stack.selected = selected;
        add_node(std::move(stack));
        node = DockNodeId{id};
        return true;
    }

    // Every child of an element with no known children, kept whole.
    void unknown_children(std::string_view where, const stxlib::xml::NodeRef element, const DockUnknownOwner& owner) {
        for (std::optional<stxlib::xml::NodeRef> nested = first_child(element); nested.has_value();
             nested = next_sibling(*nested)) {
            unknown_element(where, *nested, owner, 0U);
        }
    }

    // The node children of a site or entry, each read by load_node.
    bool load_children(const stxlib::xml::NodeRef element, std::vector<DockNodeId>& children,
                       const DockUnknownOwner& owner) {
        const std::string element_name(name_of(element));
        std::size_t known = 0U;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(element); child.has_value();
             child = next_sibling(*child)) {
            if (!is_node_name(name_of(*child))) {
                unknown_element(element_name, *child, owner, known);
                continue;
            }
            DockNodeId node{};
            if (!load_node(*child, node)) {
                return false;
            }
            if (!(node == DockNodeId{})) {
                children.push_back(node);
            }
            ++known;
        }
        return true;
    }

    void set_parent(DockNodeId child, DockNodeId parent) {
        DockNode* node = node_of(child);
        if (node != nullptr) {
            (*node).parent = parent;
        }
    }

    bool load_main_site(const stxlib::xml::NodeRef element) {
        const DockUnknownOwner owner = owner_of(DockUnknownOwnerKind::main_site);
        check_attributes(element, {}, owner);
        // Keep parsing after a second root so a later malformed node
        // still reports its own diagnostic before the cardinality check.
        DockNodeId root{};
        bool multiple = false;
        std::size_t known = 0U;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(element); child.has_value();
             child = next_sibling(*child)) {
            const std::string_view name = name_of(*child);
            if (name == "window") {
                const DockUnknownOwner window_owner = owner_of(DockUnknownOwnerKind::window);
                check_attributes(*child, {"x", "y", "width", "height", "monitor", "maximized"}, window_owner);
                unknown_children("window", *child, window_owner);
                DockWindowFrame window{};
                if (!read_frame(*child, window.frame)) {
                    return false;
                }
                window.monitor_id = monitor_of(*child);
                if (!read_boolean(*child, "maximized", window.maximized)) {
                    return false;
                }
                state_.main_window.set(std::move(window));
                ++known;
                continue;
            }
            if (!is_node_name(name)) {
                unknown_element("main_site", *child, owner, known);
                continue;
            }
            DockNodeId node{};
            if (!load_node(*child, node)) {
                return false;
            }
            if (!(node == DockNodeId{})) {
                multiple = multiple || !(root == DockNodeId{});
                root = node;
            }
            ++known;
        }
        if (multiple || root == DockNodeId{}) {
            return structure("the main site does not hold exactly one root");
        }
        state_.main_root = root;
        return true;
    }

    bool load_floating_site(const stxlib::xml::NodeRef element) {
        std::uint32_t id = 0;
        if (!read_id(element, id)) {
            return false;
        }
        const DockUnknownOwner owner = owner_of(DockUnknownOwnerKind::floating_site, id);
        check_attributes(element, {"id", "x", "y", "width", "height", "monitor", "maximized"}, owner);
        DockFloatingSite site{};
        site.id = DockSiteId{id};
        if (!read_frame(element, site.frame)) {
            return false;
        }
        site.monitor_id = monitor_of(element);
        if (!read_boolean(element, "maximized", site.maximized)) {
            return false;
        }
        if (state_.floating_sites.size() >= dock_maximum_floating_sites) {
            report(DockRestoreDiagnosticKind::floating_site_limit, "floating_site " + std::to_string(id));
            harvest_panels(element);
            return true;
        }
        std::vector<DockNodeId> roots{};
        if (!load_children(element, roots, owner)) {
            return false;
        }
        if (roots.size() > 1U) {
            return structure("floating site " + std::to_string(id) + " has more than one root");
        }
        if (roots.empty()) {
            return true;
        }
        const DockNode& root = *node_of(roots[0]);
        if (root.kind == DockNodeKind::document_area) {
            return structure("a document area in a floating site");
        }
        site.root = roots[0];
        state_.floating_sites.push_back(std::move(site));
        return true;
    }

    bool load_auto_hidden(const stxlib::xml::NodeRef element) {
        // The entry is known by its stack: the ID of its stack element, read
        // ahead (an entry left without a stack is dropped, and its unknown
        // fields with it).
        std::uint32_t stack_id = 0;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(element); child.has_value();
             child = next_sibling(*child)) {
            if (!is_node_name(name_of(*child))) {
                continue;
            }
            const std::optional<std::string_view> id = find(*child, "id");
            const std::optional<std::uint32_t> parsed = id.has_value() ? parse_unsigned(*id) : std::nullopt;
            if (parsed.has_value()) {
                stack_id = *parsed;
            }
            break;
        }
        const DockUnknownOwner owner = owner_of(DockUnknownOwnerKind::auto_hidden, stack_id);
        check_attributes(element, {"edge", "extent", "neighbour", "side", "ratio", "split", "split_ratio"}, owner);
        DockAutoHideEntry entry{};
        if (!read_side(element, "edge", entry.edge)) {
            return false;
        }
        if (!read_double(element, "extent", entry.extent)) {
            return false;
        }
        if (entry.extent <= 0.0) {
            return invalid("auto_hidden", "extent", format_double(entry.extent));
        }
        if (!read_node_reference(element, "neighbour", entry.neighbour)) {
            return false;
        }
        if (!read_side(element, "side", entry.side)) {
            return false;
        }
        if (!read_double(element, "ratio", entry.ratio)) {
            return false;
        }
        // Optional: the split to recreate on unpinning.
        if (find(element, "split").has_value()) {
            if (!read_node_reference(element, "split", entry.split)) {
                return false;
            }
            if (!read_double(element, "split_ratio", entry.split_ratio)) {
                return false;
            }
            if (!(entry.split_ratio > 0.0 && entry.split_ratio < 1.0)) {
                return invalid("auto_hidden", "split_ratio", format_double(entry.split_ratio));
            }
        }
        std::vector<DockNodeId> stacks{};
        if (!load_children(element, stacks, owner)) {
            return false;
        }
        if (stacks.size() > 1U) {
            return structure("an auto-hidden entry holds more than one stack");
        }
        if (stacks.empty()) {
            return true;
        }
        const DockNode& stack = *node_of(stacks[0]);
        if (stack.kind != DockNodeKind::tool_stack) {
            return structure("an auto-hidden entry is not a tool stack");
        }
        entry.stack = stacks[0];
        state_.auto_hidden.push_back(entry);
        return true;
    }

    // An unsigned attribute of a memory element, or the invalid report.
    bool read_unsigned(const stxlib::xml::NodeRef element, std::string_view where, std::string_view name,
                       std::uint32_t& value) {
        const std::optional<std::string_view> attribute = find(element, name);
        const std::optional<std::uint32_t> parsed =
            attribute.has_value() ? parse_unsigned(*attribute) : std::nullopt;
        if (!parsed.has_value()) {
            return invalid(where, name, attribute.has_value() ? *attribute : std::string_view{});
        }
        value = *parsed;
        return true;
    }

    bool load_record(const stxlib::xml::NodeRef element) {
        const std::optional<std::string_view> id = find(element, "id");
        if (!id.has_value() || (*id).empty()) {
            return invalid("panel_record", "id", "");
        }
        DockPanelRecord record{};
        record.id = DockPanelId{std::string(*id)};
        if (has_record(record.id)) {
            report(DockRestoreDiagnosticKind::duplicate_panel, "panel_record " + record.id.value);
            return true;
        }
        const DockUnknownOwner owner = owner_of(DockUnknownOwnerKind::panel_record, 0, record.id);
        check_attributes(element, {"id", "kind", "last"}, owner);
        const std::optional<std::string_view> kind = find(element, "kind");
        const std::optional<DockPanelKind> parsed_kind = kind.has_value() ? parse_kind(*kind) : std::nullopt;
        if (!parsed_kind.has_value()) {
            return invalid("panel_record", "kind", kind.has_value() ? *kind : std::string_view{});
        }
        record.kind = *parsed_kind;
        const std::optional<std::string_view> last = find(element, "last");
        const std::optional<DockPlacementKind> parsed_last =
            last.has_value() ? parse_placement(*last) : std::nullopt;
        if (!parsed_last.has_value()) {
            return invalid("panel_record", "last", last.has_value() ? *last : std::string_view{});
        }
        record.last_placement = *parsed_last;
        std::size_t known = 0U;
        for (std::optional<stxlib::xml::NodeRef> child = first_child(element); child.has_value();
             child = next_sibling(*child)) {
            const std::string_view name = name_of(*child);
            const bool memory_element = name == "docked" || name == "floating" || name == "auto_hidden" ||
                                        name == "frame";
            if (!memory_element) {
                unknown_element("panel_record", *child, owner, known);
                continue;
            }
            ++known;
            DockUnknownOwnerKind memory_kind = DockUnknownOwnerKind::docked_memory;
            if (name == "floating") {
                memory_kind = DockUnknownOwnerKind::floating_memory;
            }
            if (name == "auto_hidden") {
                memory_kind = DockUnknownOwnerKind::auto_hidden_memory;
            }
            if (name == "frame") {
                memory_kind = DockUnknownOwnerKind::frame_memory;
            }
            const DockUnknownOwner memory_owner = owner_of(memory_kind, 0, record.id);
            unknown_children(name, *child, memory_owner);
            if (name == "docked") {
                check_attributes(*child, {"stack", "index", "neighbour", "side", "ratio"}, memory_owner);
                DockDockedMemory memory{};
                if (!read_node_reference(*child, "stack", memory.stack)) {
                    return false;
                }
                if (!read_unsigned(*child, "docked", "index", memory.index)) {
                    return false;
                }
                if (!read_node_reference(*child, "neighbour", memory.neighbour)) {
                    return false;
                }
                if (!read_side(*child, "side", memory.side)) {
                    return false;
                }
                if (!read_double(*child, "ratio", memory.ratio)) {
                    return false;
                }
                record.docked.set(memory);
            } else if (name == "floating") {
                check_attributes(*child, {"site", "x", "y", "width", "height", "monitor"}, memory_owner);
                DockFloatingMemory memory{};
                DockNodeId site{};
                if (!read_node_reference(*child, "site", site)) {
                    return false;
                }
                memory.site = DockSiteId{site.value};
                if (!read_frame(*child, memory.frame)) {
                    return false;
                }
                memory.monitor_id = monitor_of(*child);
                record.floating.set(std::move(memory));
            } else if (name == "frame") {
                check_attributes(*child, {"x", "y", "width", "height", "state", "icon_slot", "order"}, memory_owner);
                DockFrameMemory memory{};
                if (!read_frame(*child, memory.bounds)) {
                    return false;
                }
                const std::optional<std::string_view> state = find(*child, "state");
                const std::optional<DockFrameState> parsed_state =
                    state.has_value() ? parse_frame_state(*state) : std::nullopt;
                if (!parsed_state.has_value()) {
                    return invalid("frame", "state", state.has_value() ? *state : std::string_view{});
                }
                memory.state = *parsed_state;
                if (!read_unsigned(*child, "frame", "icon_slot", memory.icon_slot)) {
                    return false;
                }
                if (!read_unsigned(*child, "frame", "order", memory.order)) {
                    return false;
                }
                record.frame.set(memory);
            } else {
                check_attributes(*child, {"stack", "edge", "extent"}, memory_owner);
                DockAutoHideMemory memory{};
                if (!read_node_reference(*child, "stack", memory.stack)) {
                    return false;
                }
                if (!read_side(*child, "edge", memory.edge)) {
                    return false;
                }
                if (!read_double(*child, "extent", memory.extent)) {
                    return false;
                }
                record.auto_hidden.set(memory);
            }
        }
        add_record(std::move(record));
        return true;
    }

    // Every panel in a stack, and every panel kept from a dropped element,
    // needs a record; one the file did not have takes its stack's kind.
    void ensure_records() {
        for (const DockNode& node : state_.nodes) {
            if (!detail::is_dock_stack(node.kind)) {
                continue;
            }
            const DockPanelKind kind = node.kind == DockNodeKind::tool_stack ? DockPanelKind::tool : DockPanelKind::document;
            for (const DockPanelId& panel : node.panels) {
                if (has_record(panel)) {
                    continue;
                }
                DockPanelRecord record{};
                record.id = panel;
                record.kind = kind;
                pending_records_.push_back(std::move(record));
            }
        }
        for (const DockPanelId& panel : orphans_) {
            if (has_record(panel)) {
                continue;
            }
            DockPanelRecord record{};
            record.id = panel;
            pending_records_.push_back(std::move(record));
        }
        for (DockPanelRecord& record : pending_records_) {
            if (has_record(record.id)) {
                continue;
            }
            add_record(std::move(record));
        }
        pending_records_.clear();
    }

    const stxlib::xml::Document& document_;
    const stxlib::xml::NodeRef root_;
    const bool format_1_;
    std::vector<DockRestoreDiagnostic>& diagnostics_;
    DockLayoutState state_{};
    // The IDs and panels read so far, as ordered sets: a layout of tens of
    // thousands of panels searched lists once per element, quadratic
    // (A-gf-core-04-F1). Only membership is asked.
    std::set<std::uint32_t> used_ids_{};
    std::uint32_t largest_id_{0};
    std::set<DockPanelId> seen_panels_{};
    // Where each node and record read so far stands in state_ (file order).
    std::map<std::uint32_t, std::size_t> node_at_{};
    std::map<DockPanelId, std::size_t> record_at_{};
    // Where each owner's kept unknown fields stand in state_.unknown_fields.
    std::map<DockUnknownOwner, std::size_t, OwnerOrder> fields_at_{};
    std::vector<DockPanelId> orphans_{};
    std::vector<DockPanelRecord> pending_records_{};
};

[[nodiscard]] double overlap_area(Rect left, Rect right) noexcept {
    const Rect shared = Rect::intersection(left, right);
    const double area = shared.area();
    return area;
}

// Applies the monitor fallback to one saved frame and reports what moved.
void place_frame(Rect& frame, std::string& monitor_id, std::string_view what, const DockRestoreOptions& options,
                 std::vector<DockRestoreDiagnostic>& diagnostics) {
    if (options.monitors.empty()) {
        return;
    }
    const DockMonitorPlacement placement = place_on_monitor(frame, monitor_id, options.monitors, options.reach);
    if (placement.match != DockMonitorMatch::same_id) {
        report(diagnostics, DockRestoreDiagnosticKind::monitor_fallback,
               std::string(what) + ": monitor \"" + monitor_id + "\" is not connected; placed on \"" +
                   placement.monitor_id + "\"");
    }
    if (placement.clamped) {
        report(diagnostics, DockRestoreDiagnosticKind::frame_clamped, std::string(what));
    }
    frame = placement.frame;
    monitor_id = placement.monitor_id;
}

} // namespace

// The dock layout reader's storage and writer's block are sized for the
// deepest layout this reader admits.
static_assert(dock_layout_maximum_xml_depth == detail::dock_layout_xml_storage_limits.maximum_depth);
static_assert(dock_layout_maximum_xml_depth == detail::dock_layout_writer_depth);

XmlLimits dock_layout_xml_limits() noexcept {
    XmlLimits limits{};
    limits.maximum_depth = dock_layout_maximum_xml_depth;
    return limits;
}

DockMonitorPlacement place_on_monitor(Rect frame, std::string_view monitor_id,
                                      std::span<const DockMonitor> monitors, const DockCaptionReach& reach) {
    DockMonitorPlacement placement{};
    placement.frame = frame;
    placement.monitor_id.assign(monitor_id);
    if (monitors.empty()) {
        return placement;
    }
    const DockMonitor* chosen = nullptr;
    for (const DockMonitor& monitor : monitors) {
        if (monitor.id == monitor_id) {
            chosen = &monitor;
            placement.match = DockMonitorMatch::same_id;
            break;
        }
    }
    if (chosen == nullptr) {
        double best = 0.0;
        for (const DockMonitor& monitor : monitors) {
            const double area = overlap_area(frame, monitor.work_area);
            if (area > best) {
                best = area;
                chosen = &monitor;
            }
        }
        if (chosen != nullptr) {
            placement.match = DockMonitorMatch::most_overlap;
        }
    }
    if (chosen == nullptr) {
        chosen = &monitors[0];
        for (const DockMonitor& monitor : monitors) {
            if (monitor.primary) {
                chosen = &monitor;
                break;
            }
        }
        placement.match = DockMonitorMatch::primary;
    }
    const Rect area = (*chosen).work_area;
    // Keep the caption's full height and visible_width of its width inside
    // the work area; a frame smaller than that only needs to be inside.
    const double reach_width = std::min(reach.visible_width, frame.width);
    const double reach_height = std::min(reach.caption_height, frame.height);
    const double lowest_x = area.x - (frame.width - reach_width);
    const double highest_x = std::max(lowest_x, area.right() - reach_width);
    const double lowest_y = area.y;
    const double highest_y = std::max(lowest_y, area.bottom() - reach_height);
    Rect placed = frame;
    placed.x = std::clamp(frame.x, lowest_x, highest_x);
    placed.y = std::clamp(frame.y, lowest_y, highest_y);
    placement.clamped = !(placed == frame);
    placement.frame = placed;
    placement.monitor_id = (*chosen).id;
    return placement;
}

bool rename_dock_panel(DockLayoutState& state, const DockPanelId& from, const DockPanelId& to) {
    if (to.value.empty() || from == to) {
        return false;
    }
    const DockPanelLocation from_location = detail::locate_dock_panel(state, from);
    const DockPanelLocation to_location = detail::locate_dock_panel(state, to);
    if (from_location.placement == DockPlacementKind::absent) {
        return false;
    }
    if (to_location.placement != DockPlacementKind::absent) {
        return false;
    }
    for (DockNode& node : state.nodes) {
        for (DockPanelId& panel : node.panels) {
            if (panel == from) {
                panel = to;
            }
        }
    }
    const DockPanelRecord* record = detail::find_dock_record(state, from);
    if (record != nullptr) {
        DockPanelRecord renamed = *record;
        renamed.id = to;
        detail::erase_dock_record(state, from);
        detail::insert_dock_record(state, std::move(renamed));
    }
    // Kept unknown fields follow the panel.
    for (DockUnknownFields& fields : state.unknown_fields) {
        if (fields.owner.panel == from) {
            fields.owner.panel = to;
        }
    }
    return true;
}

DockLayoutWriteResult DockLayout::write_xml() const {
    const XmlElement root = layout_element(state_);
    // Written into the dock layout kind's block (high integrity) by
    // xml_write_element, as write_xml would write the tree; the text is
    // copied out before the block is given back.
    detail::XmlHeldWriter held(detail::XmlWriterKind::dock_layout, XmlWriteOptions{}, dock_layout_xml_limits());
    detail::xml_write_element(held.writer(), root);
    const detail::XmlDocumentRead finished = held.finish();
    DockLayoutWriteResult result{};
    if (!finished.succeeded()) {
        result.error = detail::public_xml_error(finished);
        return result;
    }
    result.text = std::string(held.output());
    return result;
}

DockRestoreResult DockLayout::restore_xml(std::string_view xml, const DockRestoreOptions& options) {
    DockRestoreResult result{};
    std::vector<DockRestoreDiagnostic>& diagnostics = result.diagnostics;

    // 1. Read and validate the whole record before changing anything. The
    // depth is capped at the dock reader's storage depth before the read;
    // the loader does not recurse. The document is held on the dock
    // layout reader's storage (high integrity) until the load is done.
    XmlLimits limits = options.limits;
    limits.maximum_depth = std::min(options.limits.maximum_depth, dock_layout_maximum_xml_depth);
    detail::XmlHeldDocument held{};
    const detail::XmlDocumentRead read = detail::read_xml_document(detail::XmlReader::dock_layout, xml, limits, held);
    if (!read.succeeded()) {
        report(diagnostics, DockRestoreDiagnosticKind::unreadable_xml,
               std::string(detail::xml_document_error_name(read)) + " at line " +
                   std::to_string(read.position.line) + ", column " + std::to_string(read.position.column));
        return result;
    }
    const stxlib::xml::Document& document = held.document();
    const std::string_view root_name = detail::xml_name(document, document.root());
    if (root_name != "dock_layout") {
        report(diagnostics, DockRestoreDiagnosticKind::not_a_layout, std::string(root_name));
        return result;
    }

    // 2. The framework's format version: migrate an older one step by step
    // (format 1 is read as migrated, DockLayoutLoader), read a newer one
    // best-effort.
    const std::optional<std::string_view> format_attribute =
        detail::xml_find_attribute(document, document.root(), "format");
    const std::optional<std::uint32_t> format =
        format_attribute.has_value() ? parse_unsigned(*format_attribute) : std::nullopt;
    if (!format.has_value() || *format == 0U) {
        report(diagnostics, DockRestoreDiagnosticKind::unsupported_format_version,
               format_attribute.has_value() ? std::string(*format_attribute) : std::string("missing"));
        return result;
    }
    if (*format == 1U) {
        report(diagnostics, DockRestoreDiagnosticKind::older_format_migrated, "format 1 to 2");
    }
    if (*format > dock_layout_format_version) {
        report(diagnostics, DockRestoreDiagnosticKind::newer_format_read, "format " + std::to_string(*format));
    }
    DockLayoutLoader loader(document, *format == 1U, diagnostics);
    if (!loader.load()) {
        return result;
    }
    DockLayoutState state = loader.take_state();
    held.release();

    // 3. The application's layout version and its upgrade hook.
    if (state.application_version != options.application_version) {
        if (options.upgrade.upgrade != nullptr) {
            const DockUpgradeDecision decision =
                options.upgrade.upgrade(options.upgrade.context, state.application_version, state);
            if (decision == DockUpgradeDecision::reject) {
                report(diagnostics, DockRestoreDiagnosticKind::application_rejected,
                       "application version " + std::to_string(state.application_version));
                return result;
            }
        }
        report(diagnostics, DockRestoreDiagnosticKind::application_version_upgraded,
               std::to_string(state.application_version) + " to " + std::to_string(options.application_version));
        state.application_version = options.application_version;
    }

    // 4. Panel identities: an unregistered panel, or one whose registered
    // kind no longer fits its stack, becomes a placeholder. Each stack is
    // read once, its leaving panels marked and detached in one pass (a
    // locate and a detach per panel was quadratic and worse: audit R-041).
    for (DockPanelRecord& record : state.panels) {
        const DockPanelDescriptor* descriptor = find_descriptor(record.id);
        if (descriptor != nullptr) {
            record.kind = (*descriptor).kind;
        }
    }
    stx::Vector<DockNodeId> stacks{};
    for (const DockNode& node : state.nodes) {
        if (detail::is_dock_stack(node.kind)) {
            stacks.append_or_throw(node.id);
        }
    }
    std::vector<std::uint8_t> leaving{};
    for (const DockNodeId& stack_id : stacks.view()) {
        const DockNode* const found = detail::find_dock_node(state, stack_id);
        if (found == nullptr) {
            continue;
        }
        const DockNode& stack = *found;
        leaving.assign(stack.panels.size(), std::uint8_t{0U});
        bool any = false;
        for (std::size_t index = 0U; index < stack.panels.size(); ++index) {
            const DockPanelId& panel = stack.panels[index];
            const DockPanelDescriptor* descriptor = find_descriptor(panel);
            if (descriptor == nullptr) {
                leaving[index] = 1U;
                any = true;
                report(diagnostics, DockRestoreDiagnosticKind::unknown_panel_kept_as_placeholder, panel.value);
                continue;
            }
            const bool tool = (*descriptor).kind == DockPanelKind::tool;
            const bool fits = stack.kind == DockNodeKind::tool_stack ? tool : (!tool || (*descriptor).dock_as_document);
            if (!fits) {
                leaving[index] = 1U;
                any = true;
                report(diagnostics, DockRestoreDiagnosticKind::panel_moved_to_placeholder, panel.value);
            }
        }
        if (any) {
            detail::detach_dock_stack_panels(state, stack_id, leaving);
        }
    }

    // 5. Monitors: the same ID, else the most overlap, else the primary;
    // clamped so the caption is reachable.
    if (state.main_window.present()) {
        DockWindowFrame& window = (*state.main_window.value());
        place_frame(window.frame, window.monitor_id, "main window", options, diagnostics);
    }
    for (DockFloatingSite& site : state.floating_sites) {
        place_frame(site.frame, site.monitor_id, "floating site " + std::to_string(site.id.value), options,
                    diagnostics);
    }
    for (DockPanelRecord& record : state.panels) {
        if (record.floating.absent()) {
            continue;
        }
        DockFloatingMemory& memory = (*record.floating.value());
        place_frame(memory.frame, memory.monitor_id, "remembered floating frame of " + record.id.value, options,
                    diagnostics);
    }

    // The frames presentation's documents all have frames (DK decision 61).
    detail::sync_document_frames(state);
    const DockInvariantResult invariants = detail::check_dock_invariants(state);
    if (!invariants) {
        report(diagnostics, DockRestoreDiagnosticKind::structure_invalid, invariants.problem);
        return result;
    }
    // 6. Unknown fields whose element the restore removed (a placeholder, a
    // pruned stack) are not kept.
    std::vector<DockUnknownOwner> dropped{};
    detail::prune_unknown_fields(state, dropped);
    for (const DockUnknownOwner& owner : dropped) {
        report(diagnostics, DockRestoreDiagnosticKind::unknown_fields_dropped, unknown_owner_text(owner));
    }
    // 7. Apply as one change.
    commit(std::move(state), DockEditOrigin::program, 0, true, false);
    result.status = DockRestoreStatus::restored;
    return result;
}

} // namespace gui_forms

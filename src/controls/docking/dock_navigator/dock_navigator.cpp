#include "../../../core/collections/array.hpp"
#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/dock_navigator.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../../panel/details_columns.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>

namespace gui_forms {
namespace {

// Geometry in logical units at text scale 1. A column is 200 units at
// least and widens to its heading and its widest title, within the space
// the navigator is offered; a title still wider is shortened with an
// ellipsis.
constexpr double navigator_padding = 8.0;
constexpr double column_width = 200.0;
constexpr double column_gap = 8.0;
constexpr double heading_height = 22.0;
constexpr double heading_gap = 4.0;
constexpr double row_height = 20.0;
constexpr double label_inset = 8.0;

constexpr std::string_view tool_heading_text = "Active Tool Windows";
constexpr std::string_view document_heading_text = "Active Files";

Rect to_window(Rect absolute, Rect local) noexcept {
    const Rect result{absolute.x + local.x, absolute.y + local.y, local.width, local.height};
    return result;
}

DockNavigatorList other_list(DockNavigatorList list) noexcept {
    const DockNavigatorList other =
        list == DockNavigatorList::tools ? DockNavigatorList::documents : DockNavigatorList::tools;
    return other;
}

std::string_view list_suffix(DockNavigatorList list) noexcept {
    const std::string_view suffix = list == DockNavigatorList::tools ? ".tools" : ".documents";
    return suffix;
}

} // namespace

DockNavigator::DockNavigator(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
    set_paint_plane(PaintPlane::control);
    // Its routine draws the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(DockNavigator));
}

DockNavigator::~DockNavigator() = default;

// -- entries -------------------------------------------------------------------

void DockNavigator::set_entries(std::vector<DockNavigatorEntry> tools, std::vector<DockNavigatorEntry> documents,
                                DockNavigatorList list) {
    require_mutable();
    for (const DockNavigatorEntry& entry : tools) {
        if (entry.panel.value.empty()) {
            throw std::invalid_argument("DockNavigator entries need a panel identity");
        }
    }
    for (const DockNavigatorEntry& entry : documents) {
        if (entry.panel.value.empty()) {
            throw std::invalid_argument("DockNavigator entries need a panel identity");
        }
    }
    tools_ = to_library(std::move(tools));
    documents_ = to_library(std::move(documents));
    hot_.reset();
    list_ = list;
    if (list_entries(list_).empty()) {
        list_ = other_list(list_);
    }
    current_.reset();
    if (!list_entries(list_).empty()) {
        current_.set(0U);
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

std::span<const DockNavigatorEntry> DockNavigator::list_entries(DockNavigatorList list) const& noexcept {
    if (list == DockNavigatorList::tools) {
        return tools_;
    }
    return documents_;
}

std::span<const DockNavigatorEntry> DockNavigator::entries(DockNavigatorList list) const noexcept {
    const std::span<const DockNavigatorEntry> held = list_entries(list);
    const std::span<const DockNavigatorEntry> view(held);
    return view;
}

stxlib::Optional<DockPanelId> DockNavigator::current_panel() const {
    if (current_.absent()) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const DockPanelId panel = list_entries(list_)[(*current_.value())].panel;
    return stxlib::Optional<DockPanelId>::of(panel);
}

bool DockNavigator::select(DockNavigatorList list, std::size_t index) {
    require_mutable();
    if (index >= list_entries(list).size()) {
        return false;
    }
    list_ = list;
    current_.set(index);
    invalidate(Dirty::paint | Dirty::semantics);
    return true;
}

bool DockNavigator::step(std::int32_t direction) {
    require_mutable();
    const std::size_t count = list_entries(list_).size();
    if (count == 0U || current_.absent()) {
        return false;
    }
    const std::size_t index = direction >= 0 ? ((*current_.value()) + 1U) % count : ((*current_.value()) + count - 1U) % count;
    const bool selected = select(list_, index);
    return selected;
}

bool DockNavigator::switch_list() {
    require_mutable();
    const DockNavigatorList other = other_list(list_);
    const std::size_t count = list_entries(other).size();
    if (count == 0U) {
        return false;
    }
    const std::size_t index = std::min(current_.value_or(0U), count - 1U);
    const bool selected = select(other, index);
    return selected;
}

bool DockNavigator::choose() {
    const stxlib::Optional<DockPanelId> panel = current_panel();
    if (panel.absent()) {
        return false;
    }
    const DockNavigatorChoice choice{(*panel.value()), list_};
    const Control::Ptr keep = shared_from_this();
    gui_forms::detail::call_out_last(chosen_, choice);
    return true;
}

void DockNavigator::cancel() {
    const Control::Ptr keep = shared_from_this();
    gui_forms::detail::call_out_last(cancelled_);
}

// -- layout --------------------------------------------------------------------

FontSpec DockNavigator::row_font() const {
    const FontSpec font{FontRole::control, 10.5, 400, false, 0.12};
    return effective_font(font);
}

FontSpec DockNavigator::heading_font() const {
    const FontSpec font{FontRole::control, 10.5, 700, false, 0.12};
    return effective_font(font);
}

DockNavigator::Layout DockNavigator::layout_for(Size surface) const {
    const double scale = effective_text_scale();
    const double inset = navigator_padding * scale;
    const double column = std::max(0.0, (surface.width - inset * 2.0 - column_gap * scale) * 0.5);
    const double heading = heading_height * scale;
    const double top = inset + heading + heading_gap * scale;
    const double rows = std::max(0.0, surface.height - top - inset);
    Layout placed{};
    placed.face = {0.0, 0.0, surface.width, surface.height};
    placed.tool_heading = {inset, inset, column, heading};
    placed.document_heading = {inset + column + column_gap * scale, inset, column, heading};
    placed.tool_rows = {inset, top, column, rows};
    placed.document_rows = {placed.document_heading.x, top, column, rows};
    placed.row_height = row_height * scale;
    return placed;
}

Rect DockNavigator::row_bounds(const Layout& placed, DockNavigatorList list, std::size_t index) const {
    const Rect column = list == DockNavigatorList::tools ? placed.tool_rows : placed.document_rows;
    const double y = column.y + static_cast<double>(index) * placed.row_height;
    const Rect bounds{column.x, y, column.width, placed.row_height};
    return bounds;
}

Rect DockNavigator::entry_label_bounds(Rect row) const {
    const double inset = label_inset * effective_text_scale();
    const Rect label{row.x + inset, row.y, std::max(0.0, row.width - inset * 2.0), row.height};
    return label;
}

Size DockNavigator::measure(Size available) {
    const double scale = effective_text_scale();
    const std::size_t rows = std::max<std::size_t>(1U, std::max(tools_.size(), documents_.size()));
    const FontSpec heading = heading_font();
    const FontSpec row = row_font();
    double column = column_width * scale;
    const stx::Array<std::string_view, 2> headings{tool_heading_text, document_heading_text};
    for (const std::string_view text : headings.view()) {
        column = std::max(column, measure_text_extent_utf8(text, heading).logical_size.width);
    }
    const stx::Array<DockNavigatorList, 2> lists{DockNavigatorList::tools, DockNavigatorList::documents};
    for (const DockNavigatorList list : lists.view()) {
        for (const DockNavigatorEntry& entry : list_entries(list)) {
            const double title = measure_text_extent_utf8(entry.title, row).logical_size.width;
            column = std::max(column, title + label_inset * 2.0 * scale);
        }
    }
    double width = (navigator_padding * 2.0 + column_gap) * scale + column * 2.0;
    if (std::isfinite(available.width) && available.width > 0.0) {
        width = std::min(width, available.width);
    }
    const double height =
        (navigator_padding * 2.0 + heading_height + heading_gap) * scale + static_cast<double>(rows) * row_height * scale;
    const Size wanted{width, height};
    return wanted;
}

void DockNavigator::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
}

// -- states --------------------------------------------------------------------

AnatomyStateSet DockNavigator::row_states(DockNavigatorList list, std::size_t index) const {
    AnatomyStateSet states{};
    if (hot_.present() && ((*hot_.value())).list == list && ((*hot_.value())).index == index) {
        states.insert(AnatomyState::hot);
    }
    if (current_.present() && list_ == list && (*current_.value()) == index) {
        states.insert(AnatomyState::selected);
    }
    return states;
}

// -- paint ---------------------------------------------------------------------

// Paints from the entries and the current row: a row's label is its
// entry's title, shortened with an ellipsis into one reused buffer when its
// column is too narrow.
void DockNavigator::on_paint(Painter& painter, Rect) {
    const Rect surface = client_rectangle();
    const Layout placed = layout_for(Size{surface.width, surface.height});
    const DockNavigator::Parts declared = parts();
    PartPaint part{};
    part.family = ControlVisualRole::panel;
    part.role = PartRole::face;
    part.bounds = declared.face.bounds;
    part.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, part);
    part.font = heading_font();
    part.role = PartRole::caption;
    part.bounds = declared.tool_heading.bounds;
    part.text = lend_paint_text(tool_heading_text);
    part.key.set(PartKey{"tool_heading", {}, {}});
    paint_part(painter, *this, part);
    part.bounds = declared.document_heading.bounds;
    part.text = lend_paint_text(document_heading_text);
    part.key.set(PartKey{"document_heading", {}, {}});
    paint_part(painter, *this, part);
    part.font = row_font();
    part.family = ControlVisualRole::menu_item;
    // One buffer for the titles a narrow column shortens.
    std::string title;
    const stx::Array<DockNavigatorList, 2> lists{DockNavigatorList::tools, DockNavigatorList::documents};
    for (const DockNavigatorList list : lists.view()) {
        const std::span<const DockNavigatorEntry> held = list_entries(list);
        for (std::size_t index = 0; index < held.size(); ++index) {
            const ItemParts entry = entry_item_parts(placed, list, index);
            const std::size_t item = list == DockNavigatorList::tools ? index : list_entries(DockNavigatorList::tools).size() + index;
            PartItemScope scope(painter, *this, PartItemIdentity{item, 0U}, entry.entry_face.bounds);
            const std::string identity = entry_identity(list, held[index].panel);
            part.states = entry.entry_face.drawn_state_set();
            part.role = PartRole::face;
            part.bounds = entry.entry_face.bounds;
            part.text = {};
            part.key.set(PartKey{"entry_face", identity, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, part);
            part.role = PartRole::label;
            part.bounds = entry.entry_label.bounds;
            details_detail::elide_to_width(painter, held[index].title, part.font, part.bounds.width, title);
            part.text = lend_paint_text(title);
            part.key.set(PartKey{"entry_label", identity, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, part);
        }
    }
    part.key.reset();
}

// -- input ---------------------------------------------------------------------

stxlib::Optional<DockNavigator::Row> DockNavigator::row_at(Point local) const {
    const Rect surface = client_rectangle();
    const Layout placed = layout_for(Size{surface.width, surface.height});
    const stx::Array<DockNavigatorList, 2> lists{DockNavigatorList::tools, DockNavigatorList::documents};
    for (const DockNavigatorList list : lists.view()) {
        const std::size_t count = list_entries(list).size();
        for (std::size_t index = 0; index < count; ++index) {
            if (!row_bounds(placed, list, index).contains(local)) {
                continue;
            }
            const Row row{list, index};
            return stxlib::Optional<DockNavigator::Row>::of(row);
        }
    }
    return stxlib::Optional<DockNavigator::Row>::none();
}

void DockNavigator::set_hot(stxlib::Optional<Row> row) {
    const bool same = hot_.present() == row.present() &&
                      (row.absent() || (((*hot_.value())).list == ((*row.value())).list && ((*hot_.value())).index == ((*row.value())).index));
    if (same) {
        return;
    }
    hot_ = row;
    invalidate(Dirty::paint);
}

void DockNavigator::on_mouse_leave() {
    set_hot(stxlib::Optional<DockNavigator::Row>::none());
    Control::on_mouse_leave();
}

// The hot row follows the pointer's moves (the move that enters the
// navigator sets it).
void DockNavigator::on_mouse_move(MouseEventArgs& arguments) {
    set_hot(row_at(arguments.location));
    Control::on_mouse_move(arguments);
}

// A press makes its row current; the release over the same row chooses.
void DockNavigator::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        const stxlib::Optional<Row> row = row_at(arguments.location);
        if (row.present()) {
            static_cast<void>(select(((*row.value())).list, ((*row.value())).index));
        }
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void DockNavigator::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary) {
        const stxlib::Optional<Row> row = row_at(arguments.location);
        arguments.handled = true;
        if (row.present() && current_.present() && ((*row.value())).list == list_ && ((*row.value())).index == (*current_.value())) {
            static_cast<void>(choose());
        }
    }
    Control::on_mouse_up(arguments);
}

// The release modifier was let go: every host reports a key-up whose
// modifiers no longer hold it.
void DockNavigator::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    if (arguments.handled || arguments.released_by_deactivation) {
        return;
    }
    if (release_modifier.read() == Modifier::none || has_modifier(arguments.modifiers, release_modifier.read())) {
        return;
    }
    arguments.handled = true;
    if (!choose()) {
        cancel();
    }
}

void DockNavigator::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    const bool shifted = has_modifier(arguments.modifiers, Modifier::shift);
    if (arguments.physical_key == PhysicalKey::tab) {
        static_cast<void>(step(shifted ? -1 : 1));
    } else if (arguments.physical_key == PhysicalKey::down) {
        static_cast<void>(step(1));
    } else if (arguments.physical_key == PhysicalKey::up) {
        static_cast<void>(step(-1));
    } else if (arguments.physical_key == PhysicalKey::left) {
        if (list_ == DockNavigatorList::documents) {
            static_cast<void>(switch_list());
        }
    } else if (arguments.physical_key == PhysicalKey::right) {
        if (list_ == DockNavigatorList::tools) {
            static_cast<void>(switch_list());
        }
    } else if (arguments.physical_key == PhysicalKey::enter) {
        if (!choose()) {
            cancel();
        }
    } else if (arguments.physical_key == PhysicalKey::escape) {
        cancel();
    } else {
        return;
    }
    arguments.handled = true;
}

// -- semantics -----------------------------------------------------------------

std::string DockNavigator::entry_identity(DockNavigatorList list, const DockPanelId& panel) const {
    std::string identity(stable_id().value());
    identity += list_suffix(list);
    identity += '.';
    identity += panel.value;
    return identity;
}

SemanticDescriptor DockNavigator::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read().empty() ? "Active windows" : accessible_name.read();
    descriptor.description = accessible_description.read();
    const stxlib::Optional<DockPanelId> panel = current_panel();
    if (panel.present()) {
        const std::span<const DockNavigatorEntry> held = list_entries(list_);
        descriptor.value = held[(*current_.value())].title;
    }
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

// Two lists, each with its rows as list items; the current row is selected.
// A row's select makes it current and its press chooses it.
std::vector<SemanticNode> DockNavigator::semantic_virtual_children() const {
    std::vector<SemanticNode> lists{};
    const Rect surface = client_rectangle();
    const Layout placed = layout_for(Size{surface.width, surface.height});
    const Rect absolute = absolute_bounds();
    struct Heading final {
        DockNavigatorList list;
        std::string_view name;
    };
    const stx::Array<Heading, 2> headings{{
        {DockNavigatorList::tools, tool_heading_text},
        {DockNavigatorList::documents, document_heading_text},
    }};
    const std::string own(stable_id().value());
    lists.reserve(headings.size());
    for (const Heading& heading : headings.view()) {
        const DockNavigatorList list = heading.list;
        const std::span<const DockNavigatorEntry> held = list_entries(list);
        SemanticNode node{};
        node.stable_id = own + std::string(list_suffix(list));
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::list;
        node.name = std::string(heading.name);
        node.bounds = to_window(absolute, list == DockNavigatorList::tools ? placed.tool_rows : placed.document_rows);
        node.states = SemanticState::visible | SemanticState::enabled;
        node.children.reserve(held.size());
        for (std::size_t index = 0; index < held.size(); ++index) {
            SemanticNode row{};
            row.stable_id = entry_identity(list, held[index].panel);
            row.runtime_id = virtual_semantic_runtime_id(row.stable_id);
            row.role = SemanticRole::list_item;
            row.name = held[index].title;
            row.position_in_set.set(index + 1U);
            row.set_size.set(held.size());
            row.bounds = to_window(absolute, row_bounds(placed, list, index));
            row.states = SemanticState::visible | SemanticState::enabled | SemanticState::focusable;
            if (current_.present() && list_ == list && (*current_.value()) == index) {
                row.states |= SemanticState::selected;
            }
            row.actions = {SemanticAction::select, SemanticAction::press};
            node.children.push_back(std::move(row));
        }
        lists.push_back(std::move(node));
    }
    return lists;
}

bool DockNavigator::on_semantic_child_action(std::string_view stable_id, SemanticAction action, std::string_view) {
    if (action != SemanticAction::select && action != SemanticAction::press) {
        return false;
    }
    const stx::Array<DockNavigatorList, 2> kinds{DockNavigatorList::tools, DockNavigatorList::documents};
    for (const DockNavigatorList list : kinds.view()) {
        const std::span<const DockNavigatorEntry> held = list_entries(list);
        for (std::size_t index = 0; index < held.size(); ++index) {
            if (entry_identity(list, held[index].panel) != stable_id) {
                continue;
            }
            static_cast<void>(select(list, index));
            if (action == SemanticAction::press) {
                static_cast<void>(choose());
            }
            return true;
        }
    }
    return false;
}

// -- anatomy -------------------------------------------------------------------

namespace {

constexpr stx::Array<PartField<DockNavigator::Parts>, 5> navigator_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &DockNavigator::Parts::region},
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DockNavigator::Parts::face},
    {.declaration = {.name = "tool_heading", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &DockNavigator::Parts::tool_heading},
    {.declaration = {.name = "document_heading", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &DockNavigator::Parts::document_heading},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &DockNavigator::Parts::focus},
}};

constexpr stx::Array<PartDeclaration, 5> navigator_parts = part_declarations(navigator_part_fields);
constexpr stx::Array<AnatomyState, 5> navigator_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
    AnatomyState::focused, AnatomyState::focus_visible,
};

constexpr stx::Array<PartField<DockNavigator::ItemParts>, 2> entry_part_fields{{
    {.declaration = {.name = "entry_face", .role = PartRole::face, .composed_from = "menu_item", .states = {}},
     .member = &DockNavigator::ItemParts::entry_face},
    {.declaration = {.name = "entry_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &DockNavigator::ItemParts::entry_label},
}};
constexpr stx::Array<PartDeclaration, 2> entry_parts = part_declarations(entry_part_fields);
constexpr stx::Array<StateField<DockNavigator::ItemStates>, 2> entry_state_fields{{
    {AnatomyState::hot, &DockNavigator::ItemStates::hot},
    {AnatomyState::selected, &DockNavigator::ItemStates::selected},
}};
constexpr stx::Array<AnatomyState, 2> entry_states = state_declarations(entry_state_fields);
constexpr stx::Array<ItemSystemDeclaration, 1> navigator_item_systems{{
    {.name = "entry", .parts = entry_parts, .states = entry_states, .custom_states = {}},
}};

constexpr ControlAnatomy navigator_anatomy{
    .control_id = "dock_navigator",
    .parts = navigator_parts,
    .states = navigator_states,
    .custom_states = {},
    .item_systems = navigator_item_systems,
};

// The events DockNavigator adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> navigator_interactions{{
    {.name = "chosen", .payload = "DockNavigatorChoice", .mutable_payload = false},
    {.name = "cancelled", .payload = "", .mutable_payload = false},
}};

} // namespace

const ControlAnatomy& DockNavigator::anatomy() const noexcept {
    return navigator_anatomy;
}

void DockNavigator::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect surface = client_rectangle();
    const Layout placed = layout_for(Size{surface.width, surface.height});
    Parts record{};
    record.region = PartGeometry::from_bounds(surface);
    record.face = PartGeometry::from_bounds(placed.face);
    record.tool_heading = PartGeometry::from_bounds(placed.tool_heading);
    record.document_heading = PartGeometry::from_bounds(placed.document_heading);
    record.focus = PartGeometry::from_bounds(surface);
    write_parts(anatomy(), navigator_part_fields, record, geometry);
}

DockNavigator::Parts DockNavigator::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record{};
    read_parts(anatomy(), navigator_part_fields, published.parts(), record);
    return record;
}

std::size_t DockNavigator::realized_item_count() const {
    const std::size_t count = tools_.size() + documents_.size();
    return count;
}

DockNavigator::Row DockNavigator::realized_row(std::size_t item) const {
    Row row{};
    if (item < tools_.size()) {
        row.list = DockNavigatorList::tools;
        row.index = item;
        return row;
    }
    row.list = DockNavigatorList::documents;
    row.index = item - tools_.size();
    return row;
}

std::string DockNavigator::realized_item_stable_id(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("DockNavigator item is out of range");
    }
    const Row row = realized_row(item);
    const std::string identity = entry_identity(row.list, list_entries(row.list)[row.index].panel);
    return identity;
}

AnatomyStateSet DockNavigator::realized_item_anatomy_states(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("DockNavigator item is out of range");
    }
    const Row row = realized_row(item);
    const AnatomyStateSet states = row_states(row.list, row.index);
    return states;
}

void DockNavigator::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    const Row row = realized_row(item);
    const Rect surface = client_rectangle();
    const Layout placed = layout_for(Size{surface.width, surface.height});
    const ItemParts record = entry_item_parts(placed, row.list, row.index);
    write_declared_parts(entry_parts, entry_part_fields, record, geometry);
}

DockNavigator::ItemParts DockNavigator::entry_item_parts(const Layout& placed, DockNavigatorList list,
                                                         std::size_t index) const {
    const Rect bounds = row_bounds(placed, list, index);
    ItemParts record{};
    record.entry_face = PartGeometry::from_bounds(bounds);
    record.entry_label = PartGeometry::from_bounds(entry_label_bounds(bounds));
    // Drawn in the row's states.
    const AnatomyStateSet drawn_states = row_states(list, index);
    record.entry_face.drawn_states.set(drawn_states);
    record.entry_label.drawn_states.set(drawn_states);
    return record;
}

std::vector<DockNavigator::Item> DockNavigator::realized_items() const {
    std::vector<Item> items{};
    const std::size_t count = realized_item_count();
    items.reserve(count);
    for (std::size_t item = 0; item < count; ++item) {
        const Row row = realized_row(item);
        Item record{};
        record.list = row.list;
        record.index = row.index;
        record.panel = list_entries(row.list)[row.index].panel;
        record.stable_id = realized_item_stable_id(item);
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        read_declared_parts(entry_parts, entry_part_fields, published.parts(), record.parts);
        const AnatomyStateSet states = realized_item_anatomy_states(item);
        read_states(entry_state_fields, states, record.states);
        items.push_back(std::move(record));
    }
    return items;
}

void DockNavigator::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), navigator_interactions.begin(), navigator_interactions.end());
}

// property_codemod begin DockNavigator (tools/property_families/dock_navigator.json; generated, do not edit)

void DockNavigator::prepare_write(const decltype(release_modifier)&, Modifier& incoming) {
    require_mutable();
    const bool accepted = incoming == Modifier::none || incoming == Modifier::control ||
                          incoming == Modifier::alt || incoming == Modifier::meta;
    if (!accepted) {
        throw std::invalid_argument("DockNavigator release modifier must be one of control, alt and meta");
    }
}

void DockNavigator::written(const decltype(release_modifier)&) {}

// property_codemod end DockNavigator

} // namespace gui_forms

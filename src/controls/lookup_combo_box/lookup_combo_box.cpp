#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/lookup_combo_box.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../core/failure/fail_fast.hpp"

#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/delegate.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "lookup_combo_box_ic_checks.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/optional.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include <typeinfo>

namespace gui_forms {
namespace ic = detail::ic::lookup_combo_box;
namespace {

// Geometry in logical units: the field's natural size and its drop-down
// button's width, the text inset, a list row's and the header's height,
// and the cell padding.
constexpr double natural_width = 200.0;
constexpr double natural_height = 24.0;
constexpr double button_width = 24.0;
constexpr double text_inset = 7.0;
constexpr double row_height = 22.0;
constexpr double header_height = 24.0;
constexpr double cell_padding = 6.0;
constexpr double disclosure_side = 8.0;

constexpr stx::Array<PartField<LookupComboBox::Parts>, 6> lookup_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::region},
    {.declaration = {.name = "well", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::well},
    {.declaration = {.name = "label", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::label},
    {.declaration = {.name = "actuator", .role = PartRole::actuator, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::actuator},
    {.declaration = {.name = "glyph", .role = PartRole::disclosure, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::glyph},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &LookupComboBox::Parts::focus},
}};

constexpr stx::Array<PartDeclaration, 6> lookup_parts = part_declarations(lookup_part_fields);

constexpr stx::Array<AnatomyState, 8> lookup_states{
    AnatomyState::normal,  AnatomyState::hot,      AnatomyState::pressed, AnatomyState::enabled,
    AnatomyState::disabled, AnatomyState::focused, AnatomyState::focus_visible, AnatomyState::active_tool,
};

constexpr ControlAnatomy lookup_anatomy{
    .control_id = "lookup_combo_box",
    .parts = lookup_parts,
    .states = lookup_states,
    .custom_states = {},
    .item_systems = {},
};

char ascii_lower(char letter) noexcept {
    if (letter >= 'A' && letter <= 'Z') {
        return static_cast<char>(letter - 'A' + 'a');
    }
    return letter;
}

// Whether `haystack` contains `needle`, ignoring ASCII case; an empty
// needle is contained everywhere.
bool contains_folded(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const std::size_t last = haystack.size() - needle.size();
    for (std::size_t start = 0U; start <= last; ++start) {
        bool matched = true;
        for (std::size_t offset = 0U; offset < needle.size(); ++offset) {
            if (ascii_lower(haystack[start + offset]) != ascii_lower(needle[offset])) {
                matched = false;
                break;
            }
        }
        if (matched) {
            return true;
        }
    }
    return false;
}

// The length of `text` without its last UTF-8 scalar (text is valid UTF-8).
std::size_t without_last_scalar(std::string_view text) noexcept {
    std::size_t end = text.size();
    if (end == 0U) {
        return 0U;
    }
    --end;
    while (end > 0U && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
        --end;
    }
    return end;
}

} // namespace

// The open list: a header row and the filtered rows, each cell clipped to
// its column. It takes no focus; the combo box keeps the keys and drives
// the highlight. A press on a row raises row_activated with its position.
class LookupComboBox::List final : public Control {
public:
    List(StableId stable_id, LookupComboBox& owner) : Control(std::move(stable_id)), owner_(owner) {
        set_paint_plane(PaintPlane::overlay);
        focusable = false;
        cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
    }

    [[nodiscard]] Event<std::size_t>& row_activated() noexcept { return row_activated_; }

    // The scroll position, as the first row shown.
    void reveal(std::size_t position) {
        const std::size_t visible = visible_rows();
        if (position < first_) {
            first_ = position;
        }
        if (visible > 0U && position >= first_ + visible) {
            first_ = position + 1U - visible;
        }
        invalidate(Dirty::paint);
    }

    [[nodiscard]] std::size_t visible_rows() const noexcept {
        const double body = std::max(0.0, client_rectangle().height - header_height);
        const std::size_t count = gui_forms::detail::saturating_cast<std::size_t>(std::floor(body / row_height));
        return count;
    }

    [[nodiscard]] Size measure(Size available) override { return available; }

    void on_paint(Painter& painter, Rect) override {
        const Rect client = client_rectangle();
        const AnatomyStateSet states = base_anatomy_states();
        PartPaint shadow{.role = PartRole::shadow, .bounds = client, .states = states,
                         .family = ControlVisualRole::popup};
        paint_part(painter, *this, shadow);
        PartPaint face{.role = PartRole::face, .bounds = client, .states = states,
                       .family = ControlVisualRole::popup};
        paint_part(painter, *this, face);
        const FontSpec font = owner_.field_font();
        double x = 0.0;
        for (const LookupColumn& column : owner_.columns_) {
            PartPaint header{.role = PartRole::caption,
                             .bounds = Rect{x + cell_padding, 0.0, std::max(0.0, column.width - cell_padding * 2.0),
                                            header_height},
                             .states = states,
                             .family = ControlVisualRole::menu_item};
            header.text = lend_paint_text(column.header);
            header.font = font;
            header.tone = PartTextTone::secondary;
            paint_part(painter, *this, header);
            x += column.width;
        }
        const PartPaint rule{.role = PartRole::divider, .bounds = Rect{0.0, header_height - 1.0, client.width, 1.0},
                             .states = states, .family = ControlVisualRole::menu_item};
        paint_part(painter, *this, rule);
        const std::vector<std::size_t>& shown = owner_.filtered_;
        const std::size_t visible = visible_rows();
        const std::size_t end = std::min(shown.size(), first_ + visible);
        for (std::size_t position = first_; position < end; ++position) {
            const double y = header_height + row_height * static_cast<double>(position - first_);
            PartItemScope scope(painter, *this, PartItemIdentity{position, 0U}, Rect{0.0, y, client.width, row_height});
            if (scope.keep()) {
                continue;
            }
            const std::size_t* const highlighted_position = owner_.highlighted_.value();
            const bool highlighted = highlighted_position != nullptr && *highlighted_position == position;
            AnatomyStateSet row_states = states;
            if (highlighted) {
                row_states.insert(AnatomyState::selected);
            }
            if (highlighted) {
                const PartPaint selection{.role = PartRole::selection, .bounds = Rect{0.0, y, client.width, row_height},
                                          .states = row_states, .family = ControlVisualRole::menu_item};
                paint_part(painter, *this, selection);
            }
            const LookupRow& row = owner_.rows_[shown[position]];
            double cell_x = 0.0;
            for (std::size_t column = 0U; column < owner_.columns_.size(); ++column) {
                const double width = owner_.columns_[column].width;
                if (column < row.cells.size()) {
                    PartPaint cell{.role = PartRole::label,
                                   .bounds = Rect{cell_x + cell_padding, y,
                                                  std::max(0.0, width - cell_padding * 2.0), row_height},
                                   .states = row_states,
                                   .family = ControlVisualRole::menu_item};
                    cell.text = lend_paint_text(row.cells[column]);
                    cell.font = font;
                    paint_part(painter, *this, cell);
                }
                cell_x += width;
            }
        }
    }

    void on_mouse_wheel(MouseEventArgs& arguments) override {
        arguments.handled = true;
        const std::size_t before = first_;
        if (arguments.wheel_delta.y > 0.0 && first_ > 0U) {
            --first_;
        }
        const std::size_t visible = visible_rows();
        if (arguments.wheel_delta.y < 0.0 && first_ + visible < owner_.filtered_.size()) {
            ++first_;
        }
        // A pure move: the rows keep no hover and the highlight stays the
        // owner's (stage C, 2.9). A wheel that moved nothing marks nothing.
        if (first_ != before) {
            mark_items_moved();
        }
        Control::on_mouse_wheel(arguments);
    }

    void on_mouse_down(MouseEventArgs& arguments) override {
        if (arguments.button == PointerButton::primary) {
            arguments.handled = true;
        }
        Control::on_mouse_down(arguments);
    }

    // A primary release on a row below the header activates it.
    void on_mouse_up(MouseEventArgs& arguments) override {
        if (arguments.button == PointerButton::primary) {
            arguments.handled = true;
            const double y = arguments.location.y - header_height;
            if (y >= 0.0) {
                const std::size_t position =
                    first_ + gui_forms::detail::saturating_cast<std::size_t>(std::floor(y / row_height));
                if (position < owner_.filtered_.size() && !gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                                                                       row_activated_, position)) {
                    return;
                }
            }
        }
        Control::on_mouse_up(arguments);
    }

private:
    // The combo box owns the list while it is open and releases it on
    // closing, before the combo box itself can go.
    LookupComboBox& owner_;
    std::size_t first_{0U};
    Event<std::size_t> row_activated_;
};

LookupComboBox::LookupComboBox(StableId stable_id) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(LookupComboBox));
    paint_declared_parts(typeid(LookupComboBox));
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
}

LookupComboBox::~LookupComboBox() {
    if (presentation_.begin_closing()) {
        release_overlay();
    }
    presentation_.finish_closing();
}

LookupComboBox::List* LookupComboBox::shown_list() const noexcept {
    const DropDownOpening* const shown = presentation_.open_state();
    return shown != nullptr ? (*shown).list.get() : nullptr;
}

void LookupComboBox::set_columns(std::vector<LookupColumn> columns) {
    require_mutable();
    for (const LookupColumn& column : columns) {
        if (!validate_utf8(column.header).valid()) {
            throw std::invalid_argument("LookupComboBox column headers must be valid UTF-8");
        }
        if (!std::isfinite(column.width) || column.width <= 0.0) {
            throw std::invalid_argument("LookupComboBox column widths must be finite and positive");
        }
    }
    columns_ = std::move(columns);
    invalidate(Dirty::paint | Dirty::semantics);
    List* const list = shown_list();
    if (list != nullptr) {
        (*list).invalidate(Dirty::paint);
    }
}

void LookupComboBox::set_rows(std::vector<LookupRow> rows) {
    require_mutable();
    std::unordered_set<std::string_view> keys{};
    keys.reserve(rows.size());
    for (const LookupRow& row : rows) {
        if (row.key.empty() || !validate_utf8(row.key).valid() || !keys.insert(row.key).second) {
            throw std::invalid_argument("LookupComboBox row keys must be distinct, non-empty and valid UTF-8");
        }
        for (const std::string& cell : row.cells) {
            if (!validate_utf8(cell).valid()) {
                throw std::invalid_argument("LookupComboBox cells must be valid UTF-8");
            }
        }
    }
    keys.clear();
    rows_ = std::move(rows);
    refilter();
    if (!selected_key.read().empty() && row_of(selected_key.read()).absent()) {
        selected_key = std::string{};
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

stxlib::Optional<std::size_t> LookupComboBox::row_of(std::string_view key) const noexcept {
    for (std::size_t index = 0U; index < rows_.size(); ++index) {
        if (rows_[index].key == key) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

std::string LookupComboBox::shown_text() const {
    if (presentation_.is_open() && !filter_.empty()) {
        return to_public(filter_);
    }
    const stxlib::Optional<std::size_t> found = row_of(selected_key.read());
    const std::size_t* const row = found.value();
    if (row == nullptr) {
        return {};
    }
    const std::vector<std::string>& cells = rows_[*row].cells;
    // A column the row lacks shows nothing (RequestedIndex::within).
    const stxlib::Optional<std::size_t> column = display_column.read().within(cells.size());
    const std::size_t* const shown = column.value();
    if (shown == nullptr) {
        return {};
    }
    return cells[*shown];
}

void LookupComboBox::refilter() {
    filtered_.clear();
    filtered_.reserve(rows_.size());
    for (std::size_t index = 0U; index < rows_.size(); ++index) {
        bool matched = filter_.empty();
        for (const std::string& cell : rows_[index].cells) {
            if (matched) {
                break;
            }
            matched = contains_folded(cell, filter_);
        }
        if (matched) {
            filtered_.push_back(index);
        }
    }
    highlighted_.reset();
    const stxlib::Optional<std::size_t> found = row_of(selected_key.read());
    const std::size_t* const chosen = found.value();
    for (std::size_t position = 0U; position < filtered_.size(); ++position) {
        if (chosen != nullptr && filtered_[position] == *chosen) {
            highlighted_.set(position);
        }
    }
    if (highlighted_.absent() && !filtered_.empty() && !filter_.empty()) {
        highlighted_.set(0U);
    }
    List* const list = shown_list();
    if (list != nullptr) {
        const std::size_t* const highlighted = highlighted_.value();
        if (highlighted != nullptr) {
            (*list).reveal(*highlighted);
        }
        (*list).invalidate(Dirty::paint);
    }
}

FontSpec LookupComboBox::field_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).field);
    return font;
}

LookupComboBox::Placement LookupComboBox::placement() const {
    Placement placed;
    const Rect bounds = client_rectangle();
    const double button = std::min(button_width, bounds.width);
    placed.well = bounds;
    placed.actuator = Rect{std::max(0.0, bounds.width - button), 1.0, std::max(0.0, button - 1.0),
                           std::max(0.0, bounds.height - 2.0)};
    placed.glyph = Rect{std::floor(placed.actuator.x + (placed.actuator.width - disclosure_side) * 0.5),
                        std::floor((bounds.height - disclosure_side) * 0.5), disclosure_side, disclosure_side};
    placed.label = Rect{text_inset, 0.0, std::max(0.0, bounds.width - button - text_inset - 3.0), bounds.height};
    return placed;
}

Size LookupComboBox::measure(Size available) {
    const Rect requested = requested_bounds();
    const double width = requested.width > 0.0 ? requested.width : natural_width;
    const double height = requested.height > 0.0 ? requested.height : natural_height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

AnatomyStateSet LookupComboBox::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (presentation_.is_open()) {
        states.insert(AnatomyState::active_tool);
    }
    return states;
}

void LookupComboBox::on_paint(Painter& painter, Rect) {
    const LookupComboBox::Parts declared = parts();
    PartPaint well{.role = PartRole::well, .bounds = declared.well.bounds, .states = declared.well.drawn_state_set(),
                   .family = ControlVisualRole::editor};
    well.key.set(PartKey{"well", {}, {}});
    paint_part(painter, *this, well);
    PartPaint drop_down{.role = PartRole::actuator,
                        .bounds = declared.actuator.bounds,
                        .states = declared.actuator.drawn_state_set(),
                        .family = ControlVisualRole::choice};
    drop_down.key.set(PartKey{"actuator", {}, {}});
    paint_part(painter, *this, drop_down);
    PartPaint disclosure{.role = PartRole::disclosure,
                         .bounds = declared.glyph.bounds,
                         .states = declared.glyph.drawn_state_set(),
                         .family = ControlVisualRole::choice};
    disclosure.mark = presentation_.is_open() ? PartMark::arrow_up : PartMark::arrow_down;
    disclosure.key.set(PartKey{"glyph", {}, {}});
    paint_part(painter, *this, disclosure);
    const std::string shown = shown_text();
    PartPaint content{.role = PartRole::content,
                      .bounds = declared.label.bounds,
                      .states = declared.label.drawn_state_set(),
                      .family = ControlVisualRole::editor};
    content.text = lend_paint_text(shown);
    content.font = field_font();
    content.key.set(PartKey{"label", {}, {}});
    paint_part(painter, *this, content);
    if (focused_in_surface() || presentation_.is_open()) {
        PartPaint ring{.role = PartRole::focus,
                       .bounds = declared.focus.bounds,
                       .states = declared.focus.drawn_state_set(),
                       .family = ControlVisualRole::editor};
        ring.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, ring);
    }
}

void LookupComboBox::on_mouse_move(MouseEventArgs& arguments) {
    Control::on_mouse_move(arguments);
}

void LookupComboBox::on_mouse_leave() {
    Control::on_mouse_leave();
}

void LookupComboBox::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && arguments.button == PointerButton::primary) {
        arguments.handled = true;
        Window* const host = attached_window();
        if (host != nullptr) {
            static_cast<void>((*host).request_focus(shared_from_this()));
        }
        if (presentation_.is_open()) {
            close_drop_down();
        } else {
            open_drop_down();
        }
    }
    Control::on_mouse_down(arguments);
}

void LookupComboBox::move_highlight(std::ptrdiff_t delta, bool to_edge) {
    if (filtered_.empty()) {
        return;
    }
    const std::ptrdiff_t last = static_cast<std::ptrdiff_t>(filtered_.size()) - 1;
    std::ptrdiff_t next = 0;
    const std::size_t* const highlighted = highlighted_.value();
    if (to_edge) {
        next = delta < 0 ? 0 : last;
    } else if (highlighted != nullptr) {
        next = std::clamp(static_cast<std::ptrdiff_t>(*highlighted) + delta, std::ptrdiff_t{0}, last);
    } else {
        next = delta < 0 ? last : 0;
    }
    const std::size_t moved = static_cast<std::size_t>(next);
    highlighted_.set(moved);
    List* const list = shown_list();
    if (list != nullptr) {
        (*list).reveal(moved);
    }
}

void LookupComboBox::step_selection(std::ptrdiff_t delta) {
    if (rows_.empty()) {
        return;
    }
    const stxlib::Optional<std::size_t> found = row_of(selected_key.read());
    const std::size_t* const chosen = found.value();
    const std::ptrdiff_t last = static_cast<std::ptrdiff_t>(rows_.size()) - 1;
    std::ptrdiff_t next = 0;
    if (chosen != nullptr) {
        next = std::clamp(static_cast<std::ptrdiff_t>(*chosen) + delta, std::ptrdiff_t{0}, last);
    }
    choose_row(static_cast<std::size_t>(next));
}

void LookupComboBox::choose_row(std::size_t row) {
    if (row >= rows_.size()) {
        return;
    }
    if (selected_key.read() != rows_[row].key) {
        selected_key = rows_[row].key;
    }
}

void LookupComboBox::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled) {
        return;
    }
    // Held across choose_row, whose selected_key_changed handlers may
    // remove the box and drop it (A-gf-controls-06-F5).
    const Control::Ptr retained = weak_from_this().lock();
    const bool alt = has_modifier(arguments.modifiers, Modifier::alt);
    const std::uint32_t key = arguments.physical_key;
    if (key == PhysicalKey::f4 || (alt && (key == PhysicalKey::down || key == PhysicalKey::up))) {
        arguments.handled = true;
        if (!presentation_.is_open()) {
            open_drop_down();
            return;
        }
        const std::size_t* const highlighted = highlighted_.value();
        if (key == PhysicalKey::up && highlighted != nullptr) {
            choose_row(filtered_[*highlighted]);
        }
        if (!is_alive()) {
            return;
        }
        close_drop_down();
        return;
    }
    if (!presentation_.is_open()) {
        if (key == PhysicalKey::up || key == PhysicalKey::left) {
            step_selection(-1);
            arguments.handled = true;
        } else if (key == PhysicalKey::down || key == PhysicalKey::right) {
            step_selection(1);
            arguments.handled = true;
        } else if (key == PhysicalKey::home && !rows_.empty()) {
            choose_row(0U);
            arguments.handled = true;
        } else if (key == PhysicalKey::end && !rows_.empty()) {
            choose_row(rows_.size() - 1U);
            arguments.handled = true;
        }
        return;
    }
    // A page is one row fewer than the list shows, and at least one row: no
    // row fits before the list's first layout or in a very short window, and
    // 0 - 1 would wrap to a page of -1 (A-gf-controls-06-F6).
    const List* const list = shown_list();
    const std::ptrdiff_t page =
        list != nullptr ? static_cast<std::ptrdiff_t>(std::max<std::size_t>((*list).visible_rows(), 2U) - 1U) : 1;
    bool recognized = true;
    switch (key) {
    case PhysicalKey::up: move_highlight(-1, false); break;
    case PhysicalKey::down: move_highlight(1, false); break;
    case PhysicalKey::page_up: move_highlight(-page, false); break;
    case PhysicalKey::page_down: move_highlight(page, false); break;
    case PhysicalKey::home: move_highlight(-1, true); break;
    case PhysicalKey::end: move_highlight(1, true); break;
    case PhysicalKey::enter: {
        const std::size_t* const highlighted = highlighted_.value();
        if (highlighted != nullptr) {
            choose_row(filtered_[*highlighted]);
        }
        if (!is_alive()) {
            arguments.handled = true;
            return;
        }
        close_drop_down();
        break;
    }
    case PhysicalKey::escape: close_drop_down(); break;
    case PhysicalKey::backspace:
        if (!filter_.empty()) {
            filter_.resize(without_last_scalar(filter_));
            refilter();
        }
        break;
    default: recognized = false; break;
    }
    if (recognized) {
        arguments.handled = true;
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

void LookupComboBox::on_text_input(TextInputEvent& event) {
    if (event.composing || event.text_utf8.empty() || !validate_utf8(event.text_utf8).valid()) {
        return;
    }
    // Control characters arrive as keys; only printable text filters.
    const unsigned char first = static_cast<unsigned char>(event.text_utf8.front());
    if (first < 0x20U || first == 0x7FU) {
        return;
    }
    event.handled = true;
    if (!presentation_.is_open()) {
        open_drop_down();
    }
    if (!presentation_.is_open()) {
        return;
    }
    filter_ += event.text_utf8;
    refilter();
    invalidate(Dirty::paint | Dirty::semantics);
}

void LookupComboBox::on_focus_changed(bool focused) {
    if (!focused) {
        close_drop_down();
    }
    invalidate(Dirty::semantics);
}

void LookupComboBox::open_drop_down() {
    require_mutable();
    Window* const host = attached_window();
    // Open or closing: the one presentation there is serves.
    if (!presentation_.is_closed() || host == nullptr) {
        return;
    }
    filter_.clear();
    refilter();
    double width = 0.0;
    for (const LookupColumn& column : columns_) {
        width += column.width;
    }
    const Rect field = absolute_bounds();
    width = std::max(width, field.width);
    const std::size_t shown_rows =
        std::max<std::size_t>(1U, std::min<std::size_t>(rows_.size(), max_drop_down_rows.read()));
    const double height = header_height + row_height * static_cast<double>(shown_rows) + 2.0;
    AnchoredOverlayPlacement placement{};
    placement.preferred_size = Size{width, height};
    const std::string prefix(stable_id().value());
    DropDownOpening opening{};
    opening.layer = make_control<AnchoredOverlayLayer>(StableId(prefix + ".overlay.layer"), shared_from_this(), placement);
    opening.list = make_control<List>(StableId(prefix + ".overlay.list"), *this);
    (*opening.layer).set_content(opening.list);
    opening.lease.overlay = (*host).open_overlay(shared_from_this(), opening.layer, OverlayOptions{.transient = true});
    opening.activation = (*opening.list).row_activated().subscribe(
        *this, Delegate<std::size_t>::bind<LookupComboBox, &LookupComboBox::on_row_activated>(*this));
    opening.dismissal = (*opening.layer).dismiss_requested().subscribe(
        *this, Delegate<OverlayDismissReason>::bind<LookupComboBox, &LookupComboBox::on_dismiss>(*this));
    if (Event<>* revoked = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed = (*revoked).subscribe(
            *this, Delegate<>::bind<LookupComboBox, &LookupComboBox::on_overlay_revoked>(*this));
    }
    const std::shared_ptr<List> list = opening.list;
    presentation_ = OverlayPresentation<DropDownOpening>::open(std::move(opening));
    const std::size_t* const highlighted = highlighted_.value();
    if (highlighted != nullptr) {
        (*list).reveal(*highlighted);
    }
    invalidate(Dirty::semantics);
    invalidate_states();
    gui_forms::detail::call_out_last(drop_down_changed_, true);
}

void LookupComboBox::release_overlay() noexcept {
    DropDownOpening* const closing = presentation_.closing_state();
    if (closing == nullptr) {
        return;
    }
    (*closing).activation.disconnect();
    (*closing).dismissal.disconnect();
    (*closing).lease.overlay_closed.disconnect();
    // Taking the content out of the layer cannot fail on the owner's
    // thread: a throw here is a defect, stopped at the gate.
    if ((*closing).layer) {
        AnchoredOverlayLayer& layer = *(*closing).layer;
        detail::call_failing_fast("lookup_combo_box.release_overlay", &AnchoredOverlayLayer::clear_content, layer);
    }
    (*closing).lease.overlay.disconnect();
}

void LookupComboBox::close_drop_down() {
    // Open becomes closing: a handler the release runs can neither close
    // nor open the list again until it is closed.
    if (!presentation_.begin_closing()) {
        return;
    }
    release_overlay();
    presentation_.finish_closing();
    filter_.clear();
    refilter();
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(drop_down_changed_, false);
}

void LookupComboBox::on_row_activated(std::size_t position) {
    if (position >= filtered_.size()) {
        return;
    }
    // The pointer dispatch holds the list, not the box: the box holds
    // itself across choose_row's selected_key_changed handlers, which may
    // remove and drop it, and stops if one disposed it
    // (A-gf-controls-06-F5).
    const Control::Ptr retained = weak_from_this().lock();
    choose_row(filtered_[position]);
    if (!is_alive()) {
        return;
    }
    close_drop_down();
}

void LookupComboBox::on_dismiss(OverlayDismissReason) {
    close_drop_down();
}

void LookupComboBox::on_overlay_revoked() {
    // The window took the layer back: nothing is left to take it out of.
    if (!presentation_.begin_closing()) {
        return;
    }
    DropDownOpening& closing = *presentation_.closing_state();
    closing.activation.disconnect();
    closing.dismissal.disconnect();
    closing.lease.overlay_closed.disconnect();
    presentation_.finish_closing();
    filter_.clear();
    refilter();
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(drop_down_changed_, false);
}

SemanticDescriptor LookupComboBox::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::combo_box;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.value = shown_text();
    descriptor.has_popup = true;
    if (presentation_.is_open()) {
        descriptor.states |= SemanticState::expanded;
        // The open list is the node the box drives (gui-study item 7).
        descriptor.controlled_nodes.push_back(std::string(stable_id().value()) + ".overlay.list");
    }
    descriptor.states |= SemanticState::read_only;
    descriptor.actions = {SemanticAction::focus, presentation_.is_open() ? SemanticAction::collapse : SemanticAction::expand};
    descriptor.exposed = true;
    return descriptor;
}

bool LookupComboBox::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::expand && !presentation_.is_open()) {
        open_drop_down();
        return presentation_.is_open();
    }
    if (action == SemanticAction::collapse && presentation_.is_open()) {
        close_drop_down();
        return true;
    }
    const bool handled = Control::on_semantic_action(action, value);
    return handled;
}

const ControlAnatomy& LookupComboBox::anatomy() const noexcept {
    return lookup_anatomy;
}

void LookupComboBox::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Placement placed = placement();
    Parts record;
    record.region = PartGeometry::from_bounds(client_rectangle());
    record.well = PartGeometry::from_bounds(placed.well);
    record.label = PartGeometry::from_bounds(placed.label);
    record.actuator = PartGeometry::from_bounds(placed.actuator);
    record.glyph = PartGeometry::from_bounds(placed.glyph);
    if (focused_in_surface() || presentation_.is_open()) {
        record.focus = PartGeometry::from_bounds(placed.well);
    }
    const AnatomyStateSet drawn_states = anatomy_states();
    record.well.drawn_states.set(drawn_states);
    record.label.drawn_states.set(drawn_states);
    record.actuator.drawn_states.set(drawn_states);
    record.glyph.drawn_states.set(drawn_states);
    AnatomyStateSet focus_states = drawn_states;
    focus_states.insert(AnatomyState::focus_visible);
    record.focus.drawn_states.set(focus_states);
    write_parts(anatomy(), lookup_part_fields, record, geometry);
}

LookupComboBox::Parts LookupComboBox::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), lookup_part_fields, published.parts(), record);
    return record;
}

void LookupComboBox::on_dispose() noexcept {
    if (presentation_.begin_closing()) {
        release_overlay();
    }
    presentation_.finish_closing();
    Control::on_dispose();
}

// -- property hooks --------------------------------------------------------------

void LookupComboBox::prepare_write(const decltype(selected_key)&, std::string& incoming) {
    require_mutable();
    if (!incoming.empty() && row_of(incoming).absent()) {
        throw std::invalid_argument("LookupComboBox selected key names no row");
    }
}

void LookupComboBox::written(const decltype(selected_key)&) {
    invalidate(Dirty::paint | Dirty::semantics);
    gui_forms::detail::call_out_last(selected_key_changed_, selected_key.read());
}

void LookupComboBox::prepare_write(const decltype(display_column)&, RequestedIndex&) {
    require_mutable();
}

void LookupComboBox::written(const decltype(display_column)&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// property_codemod begin LookupComboBox (tools/property_families/lookup_combo_box.json; generated, do not edit)

namespace {

constexpr PropertySpec lookup_combo_box_selected_key_spec{
    .name = "selected_key",
    .kind = BindingValueKind::text,
    .category = "Behavior",
    .description = "The key of the chosen row; empty for none.",
    .default_value = PropertyDefault::text(""),
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, false, true},
    .assignable_member = true,
};

constexpr PropertySpec lookup_combo_box_display_column_spec{
    .name = "display_column",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Appearance",
    .description = "The column the field shows.",
    .default_value = PropertyDefault::unsigned_integer(0U),
    .effects = Dirty::paint | Dirty::semantics,
    .range = PropertyRange::requested_index("columns"),
    .bindable = false,
    .assignable_member = true,
};

constexpr PropertySpec lookup_combo_box_max_drop_down_rows_spec{
    .name = "max_drop_down_rows",
    .kind = BindingValueKind::unsigned_integer,
    .category = "Behavior",
    .description = "The rows the open list shows before it scrolls.",
    .default_value = PropertyDefault::unsigned_integer(8U),
    .effects = Dirty::semantics,
    .range = PropertyRange::between(1.0, 64.0),
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, LookupComboBox::lookup_combo_box_property_count>& LookupComboBox::lookup_combo_box_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 3U> own{{
        {"selected_key", &describe_property<lookup_combo_box_selected_key_spec>,
         &read_cell_entry<LookupComboBox, decltype(&LookupComboBox::selected_key), &LookupComboBox::selected_key>,
         &write_cell_entry<LookupComboBox, decltype(&LookupComboBox::selected_key), &LookupComboBox::selected_key>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<LookupComboBox, decltype(&LookupComboBox::selected_key_changed_), &LookupComboBox::selected_key_changed_>},
        {"display_column", &describe_property<lookup_combo_box_display_column_spec>,
         &read_cell_entry<LookupComboBox, decltype(&LookupComboBox::display_column), &LookupComboBox::display_column>,
         &write_cell_entry<LookupComboBox, decltype(&LookupComboBox::display_column), &LookupComboBox::display_column>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"max_drop_down_rows", &describe_property<lookup_combo_box_max_drop_down_rows_spec>,
         &read_cell_entry<LookupComboBox, decltype(&LookupComboBox::max_drop_down_rows), &LookupComboBox::max_drop_down_rows>,
         &write_cell_entry<LookupComboBox, decltype(&LookupComboBox::max_drop_down_rows), &LookupComboBox::max_drop_down_rows>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "LookupComboBox's property table names a property twice");
    static const std::array<PropertyEntry, lookup_combo_box_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> LookupComboBox::property_table() const noexcept {
    const std::array<PropertyEntry, lookup_combo_box_property_count>& entries = lookup_combo_box_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void LookupComboBox::prepare_write(const decltype(max_drop_down_rows)&, std::uint32_t& incoming) {
    require_mutable();
    if (!ic::admits_max_drop_down_rows(incoming)) {
        throw std::invalid_argument("LookupComboBox drop-down rows must be from 1 to 64");
    }
}

void LookupComboBox::written(const decltype(max_drop_down_rows)&) {
    invalidate(Dirty::semantics);
}

// property_codemod end LookupComboBox

namespace {

// The events LookupComboBox adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> lookup_combo_box_interactions{{
    {.name = "selected_key_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "drop_down_changed", .payload = "bool", .mutable_payload = false},
}};

} // namespace

void LookupComboBox::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), lookup_combo_box_interactions.begin(), lookup_combo_box_interactions.end());
}

} // namespace gui_forms

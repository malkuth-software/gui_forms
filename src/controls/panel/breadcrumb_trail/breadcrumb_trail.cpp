#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/breadcrumb_trail.hpp"

#include "../collection_control_utilities.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <vector>
#include <string>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace gui_forms {

using namespace collection_detail;

namespace {
// Non-owning spans are used only during this call; indices address widths.
double breadcrumb_occupied_width(const std::span<const std::size_t> indices,
                                  const std::span<const double> widths,
                                  const bool overflow, const double overlap) {
    double total = 0.0;
    bool first = true;
    for (const std::size_t index : indices) {
        const double shared_edge = first ? 0.0 : overlap;
        total += widths[index] - shared_edge;
        first = false;
    }
    if (overflow) {
        total += 42.0 - (first ? 0.0 : overlap);
    }
    return total;
}
} // namespace

BreadcrumbTrail::BreadcrumbTrail(StableId stable_id,
                                 std::string editor_stable_id)
    : Panel(std::move(stable_id)),
      editor_stable_id_(std::move(editor_stable_id)) {
    const std::string prefix((*this).stable_id().value());
    if (editor_stable_id_.empty()) {
        editor_stable_id_ = prefix + ".editor";
    }
    overflow_stable_id_ = prefix + ".overflow";
    edit_stable_id_ = prefix + ".edit";
    set_paint_plane(PaintPlane::control);
    // A field's ground: the theme's editor role, resolved per colour scheme
    // (no colour written here, which would fix the light paper in every
    // scheme).
    visual_role = ControlVisualRole::editor;
    border_style = BorderStyle::sunken;
    focusable = true;
    paint_declared_parts(typeid(BreadcrumbTrail));
}

void BreadcrumbTrail::initialize_control_tree() {
    if (editor_) {
        return;
    }
    editor_ = make_control<TextBox>(StableId(editor_stable_id_));
    (*editor_).border_style = BorderStyle::none;
    (*editor_).placeholder_text = "Enter an exact path";
    (*editor_).accessible_name = "Exact location path";
    // Enter commits the path (editor_committed) and Escape ends the edit
    // (editor_cancelled); neither goes further.
    (*editor_).accepts_enter = true;
    (*editor_).accepts_escape = true;
    (*editor_).visible = false;
    (*editor_).font = font.read();
    add_child(editor_);
    const std::weak_ptr<BreadcrumbTrail> weak =
        std::static_pointer_cast<BreadcrumbTrail>(shared_from_this());
    // The trail owns the editor and tokens. Callbacks observe the trail weakly;
    // locking keeps it alive for one invocation and expired targets do nothing.
    editor_commit_ = (*editor_).committed().subscribe(
        *this, EditorCommitCallback{weak});
    editor_cancel_ = (*editor_).cancelled().subscribe(
        *this, EditorCancelCallback{weak});
}

void BreadcrumbTrail::EditorCommitCallback::operator()(
    const std::string& text) const {
    if (const std::shared_ptr<BreadcrumbTrail> trail = target.lock()) {
        (*trail).editor_committed(text);
    }
}

void BreadcrumbTrail::EditorCancelCallback::operator()() const {
    if (const std::shared_ptr<BreadcrumbTrail> trail = target.lock()) {
        (*trail).editor_cancelled();
    }
}

void BreadcrumbTrail::editor_committed(std::string text) {
    publish_change(edit_committed_, text);
}

void BreadcrumbTrail::editor_cancelled() {
    editing = false;
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(shared_from_this()));
    }
    publish_change(edit_cancelled_);
}

void BreadcrumbTrail::set_segments(std::vector<BreadcrumbSegment> segments) {
    require_mutable();
    std::unordered_set<std::string> identities{};
    for (const BreadcrumbSegment& segment : segments) {
        validate_identity_text(segment.stable_id, segment.text);
        const std::pair<std::unordered_set<std::string>::iterator, bool> insertion =
            identities.insert(segment.stable_id);
        if (!validate_utf8(segment.description).valid() ||
            segment.description.size() > 4096U ||
            segment.stable_id == overflow_stable_id_ ||
            segment.stable_id == edit_stable_id_ ||
            !insertion.second) {
            throw std::invalid_argument(
                "BreadcrumbTrail requires unique segment IDs, valid text, and bounded descriptions");
        }
    }
    const std::string retained_active = active_id_;
    segments_ = std::move(segments);
    active_id_ = segment_index(retained_active).present() ? retained_active : std::string{};
    rebuild_layout(committed_arranged_bounds().width,
                   committed_arranged_bounds().height);
    normalize_active();
    invalidate(Dirty::measure | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
}

stxlib::Optional<std::size_t> BreadcrumbTrail::segment_index(
    std::string_view stable_id) const noexcept {
    const std::size_t count = segments_.size();
    for (std::size_t index = 0U; index < count; ++index) {
        if (segments_[index].stable_id == stable_id) {
            const stxlib::Optional<std::size_t> result = stxlib::Optional<std::size_t>::of(index);
            return result;
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

void BreadcrumbTrail::begin_edit(std::string text, bool select_all) {
    require_mutable();
    if (!editor_) {
        throw std::logic_error(
            "BreadcrumbTrail must be created through make_control before editing");
    }
    (*editor_).text = std::move(text);
    editing = true;
    if (select_all) {
        (*editor_).select_all();
    }
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(editor_));
    }
    publish_change(edit_started_, std::string((*editor_).text.read()));
}

double BreadcrumbTrail::natural_width(
    const BreadcrumbSegment& segment) const {
    FontSpec segment_font = text_font(font.read());
    if (!segments_.empty() && &segment == &segments_.back()) {
        segment_font.weight = 700;
    }
    const double text_width =
        measure_text_extent_utf8(segment.text, segment_font).logical_size.width;
    const double padding = appearance.read() == BreadcrumbAppearance::raised ? 33.0 : 23.0;
    const double result = std::clamp(padding + text_width, 38.0, 220.0);
    return result;
}

BreadcrumbTrail::ArrangeKey BreadcrumbTrail::current_key(double width, double height) const {
    const SurfaceRoot* root = surface_root();
    ArrangeKey key{};
    key.width = width;
    key.height = height;
    key.font = text_font(font.read());
    key.provider = root == nullptr ? nullptr : (*root).text_metrics_provider();
    key.measurement = key.provider == nullptr ? 0U : (*key.provider).measurement_identity();
    key.right_to_left = effective_layout_direction() == LayoutDirection::right_to_left;
    return key;
}

void BreadcrumbTrail::rebuild_layout(double width, double height) {
    layout_key_ = current_key(width, height);
    visible_items_.clear();
    hidden_segment_ids_.clear();
    const std::size_t segment_count_bound = segments_.size();
    if (segment_count_bound > visible_items_.max_size() - 2U) {
        throw std::length_error("BreadcrumbTrail layout exceeds vector capacity");
    }
    visible_items_.reserve(segment_count_bound + 2U);
    hidden_segment_ids_.reserve(segment_count_bound);
    hovered_visible_.reset();
    pressed_visible_.reset();
    if (width <= 0.0 || height <= 0.0) {
        return;
    }

    const double inner_y = 1.0;
    const double inner_height = std::max(0.0, height - 2.0);
    const double edit_x = std::max(1.0, width - edit_width_ - 1.0);
    const double segment_extent = std::max(0.0, edit_x - 1.0);
    std::vector<std::size_t> visible_segments{};
    visible_segments.reserve(segments_.size());

    const std::size_t segment_count = segments_.size();
    std::vector<double> natural_widths(segment_count, 0.0);
    for (std::size_t index = 0U; index < segment_count; ++index) {
        natural_widths[index] = natural_width(segments_[index]);
    }
    // Temporary proposal storage is allocated once and reused in the suffix walk.
    std::vector<std::size_t> proposed{};
    proposed.reserve(segment_count);

    for (std::size_t index = 0; index < segments_.size(); ++index) {
        visible_segments.push_back(index);
    }
    bool overflow = breadcrumb_occupied_width(visible_segments, natural_widths, false, edge_overlap_) > segment_extent;
    if (overflow && segments_.size() > 2U) {
        visible_segments = {0U, segments_.size() - 1U};
        for (std::size_t candidate = segments_.size() - 1U;
             candidate > 1U; --candidate) {
            proposed = visible_segments;
            proposed.insert(proposed.begin() + 1,
                            candidate - 1U);
            if (breadcrumb_occupied_width(proposed, natural_widths, true, edge_overlap_) > segment_extent) {
                break;
            }
            // Both allocations retain their capacity for the next proposal.
            visible_segments.swap(proposed);
        }
        std::size_t visible_position = 0U;
        for (std::size_t index = 0U; index < segment_count; ++index) {
            if (visible_position < visible_segments.size() &&
                visible_segments[visible_position] == index) {
                ++visible_position;
            } else {
                hidden_segment_ids_.push_back(segments_[index].stable_id);
            }
        }
        overflow = !hidden_segment_ids_.empty();
    } else if (overflow) {
        // A minimum-width host can still preserve both authorities. Their
        // faces compress, but no path identity is silently removed.
        overflow = false;
    }

    double x = 1.0;
    for (std::size_t position = 0U; position < visible_segments.size(); ++position) {
        if (overflow && position == 1U) {
            const double remaining = std::max(0.0, edit_x - x);
            const double item_width = std::min(42.0, remaining + edge_overlap_);
            const VisibleItem item{.kind = VisibleKind::overflow, .segment_index = 0U,
                .bounds = {x, inner_y, item_width, inner_height}};
            visible_items_.push_back(item);
            x += std::max(0.0, item_width - edge_overlap_);
        }
        const std::size_t index = visible_segments[position];
        const double remaining = std::max(0.0, edit_x - x);
        const double item_width = std::min(natural_widths[index], remaining + edge_overlap_);
        const VisibleItem item{.kind = VisibleKind::segment, .segment_index = index,
            .bounds = {x, inner_y, item_width, inner_height}};
        visible_items_.push_back(item);
        x += std::max(0.0, item_width - edge_overlap_);
    }
    visible_items_.push_back(
        {VisibleKind::edit, 0U,
         {edit_x, inner_y, std::max(0.0, width - edit_x - 1.0), inner_height}});
    // Right to left the trail reads from the right: the root at the right
    // edge, the edit terminal at the left, each segment's overlap at its
    // left (laid out left to right above, mirrored once here).
    if (effective_layout_direction() == LayoutDirection::right_to_left) {
        const Rect frame{0.0, 0.0, width, height};
        for (VisibleItem& item : visible_items_) {
            item.bounds = horizontally_mirrored(item.bounds, frame);
        }
    }
}

void BreadcrumbTrail::normalize_active() {
    if (visible_items_.empty()) {
        active_id_.clear();
        return;
    }
    bool visible = false;
    for (const VisibleItem& item : visible_items_) {
        const std::string_view identity = visible_stable_id(item);
        if (identity == active_id_) {
            visible = true;
            break;
        }
    }
    if (visible) {
        return;
    }
    active_id_ = edit_stable_id_;
    for (std::size_t remaining = visible_items_.size(); remaining > 0U; --remaining) {
        const VisibleItem& item = visible_items_[remaining - 1U];
        if (item.kind == VisibleKind::segment) {
            active_id_ = segments_[item.segment_index].stable_id;
            break;
        }
    }
}

void BreadcrumbTrail::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    // The items, and the hover and press they reset, are kept until an input
    // changes.
    if (current_key(final_bounds.width, final_bounds.height) != layout_key_) {
        rebuild_layout(final_bounds.width, final_bounds.height);
    }
    normalize_active();
    if (editor_) {
        set_child_layout(editor_,
            {1.0, 1.0, std::max(0.0, final_bounds.width - 2.0),
             std::max(0.0, final_bounds.height - 2.0)});
    }
}

std::string_view BreadcrumbTrail::visible_stable_id(
    const VisibleItem& item) const noexcept {
    if (item.kind == VisibleKind::overflow) {
        return overflow_stable_id_;
    }
    if (item.kind == VisibleKind::edit) {
        return edit_stable_id_;
    }
    return segments_[item.segment_index].stable_id;
}

void BreadcrumbTrail::on_paint(Painter& painter, Rect damage) {
    Panel::on_paint(painter, damage);
    if (editing.read()) {
        return;
    }
    if (appearance.read() == BreadcrumbAppearance::raised) {
        paint_raised(painter);
        return;
    }
    const FontSpec segment_font = text_font(font.read());
    const std::vector<Item> declared_items = realized_items();
    painter.save();
    painter.clip_rect(local_bounds());
    // Each segment's face and label, the chevrons between segments and the
    // active segment's focus ring are parts the theme's engine draws, at the
    // rectangles and in the states the item declaration gives them
    // (item_parts). A segment is a command button's face; the edit terminal
    // is an accent button's.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    // Paint every overlapping face before its shared chevron. Drawing a
    // joint inside this loop lets the next face erase that joint because each
    // successor deliberately overlaps the preceding face by edge_overlap_.
    for (std::size_t index = 0; index < visible_items_.size(); ++index) {
        const VisibleItem& item = visible_items_[index];
        // The face and label are the item's piece; the faces overlap their
        // predecessors on purpose, and the pieces keep this order.
        PartItemScope scope(painter, *this, PartItemIdentity{index, 0U}, item.bounds);
        const ItemParts& declared = declared_items[index].parts;
        const std::string_view item_id = visible_stable_id(item);
        ControlVisualRole family = ControlVisualRole::command_button;
        std::string_view text{};
        if (item.kind == VisibleKind::edit) {
            family = ControlVisualRole::accent_button;
            text = "./";
        } else if (item.kind == VisibleKind::overflow) {
            text = "…";
        } else {
            text = segments_[item.segment_index].text;
        }
        PartPaint face;
        face.family = family;
        face.role = PartRole::face;
        face.bounds = declared.segment.bounds;
        face.states = declared.segment.drawn_state_set();
        face.corner_radius.set(0.0);
        face.key.set(PartKey{"segment", item_id, stxlib::Optional<std::size_t>::of(index)});
        paint_part(painter, *this, face);
        FontSpec item_font = segment_font;
        if (item.kind == VisibleKind::edit ||
            (item.kind == VisibleKind::segment &&
             item.segment_index + 1U == segments_.size())) {
            item_font.weight = 700;
        }
        if (text.empty()) {
            continue;
        }
        PartPaint label;
        label.family = family;
        label.role = PartRole::label;
        label.states = declared.segment_label.drawn_state_set();
        label.text = lend_paint_text(text);
        label.font = item_font;
        label.key.set(PartKey{"segment_label", item_id, stxlib::Optional<std::size_t>::of(index)});
        label.bounds = declared.segment_label.drawn_bounds();
        label.alignment = PartTextAlignment::start;
        label.orientation = TextOrientation::horizontal;
        paint_part(painter, *this, label);
    }

    // Chevrons and focus rings are the foreground geometry of the one
    // continuous location instrument, so no later face may cover them.
    for (std::size_t index = 0; index < visible_items_.size(); ++index) {
        const VisibleItem& item = visible_items_[index];
        const ItemParts& declared = declared_items[index].parts;
        const std::string_view item_id = visible_stable_id(item);
        const bool active = focused_ && item_id == active_id_;
        if (index + 1U < visible_items_.size()) {
            // On the overlap at the item's reading end, pointing onward.
            PartPaint chevron;
            chevron.family = ControlVisualRole::command_button;
            chevron.role = PartRole::disclosure;
            chevron.mark = mirrored ? PartMark::chevron_left : PartMark::chevron_right;
            chevron.bounds = declared.segment_cap.drawn_bounds();
            chevron.states = declared.segment_cap.drawn_state_set();
            chevron.key.set(PartKey{"segment_cap", item_id, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, chevron);
        }
        if (active) {
            PartPaint ring;
            ring.family = ControlVisualRole::command_button;
            ring.role = PartRole::focus;
            ring.bounds = declared.segment_focus.drawn_bounds();
            ring.states = declared.segment_focus.drawn_state_set();
            ring.key.set(PartKey{"segment_focus", item_id, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, ring);
        }
    }
    painter.restore();
}

// The raised trail: each segment is a button's pointed face (design
// language §8.5, owner decision 2026-11-02), its nose over the next
// segment; the current segment's face is selected, a segment under the
// pointer or active hot, a pressed one pressed and a disabled one
// disabled. The edit terminal is an accent button's square face. Labels
// and the active segment's focus ring are parts too. Faces are painted
// back to front, so each nose lies whole over its successor.
void BreadcrumbTrail::paint_raised(Painter& painter) {
    const FontSpec segment_font = text_font(font.read());
    const std::vector<Item> declared_items = realized_items();
    // Right to left each nose points left, over the segment to its left;
    // the label and ring are laid out from the left, then mirrored in the
    // segment (item_parts).
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    painter.save();
    painter.clip_rect(local_bounds());
    for (std::size_t remaining = visible_items_.size(); remaining > 0U; --remaining) {
        const std::size_t index = remaining - 1U;
        const VisibleItem& item = visible_items_[index];
        const ItemParts& declared = declared_items[index].parts;
        const std::string_view item_id = visible_stable_id(item);
        const Rect bounds = item.bounds;
        if (bounds.width <= 0.0 || bounds.height <= 0.0) {
            continue;
        }
        const bool current = item.kind == VisibleKind::segment &&
            item.segment_index + 1U == segments_.size();
        const bool active = focused_ && item_id == active_id_;
        const bool terminal = item.kind == VisibleKind::edit;
        const double tip = terminal ? 0.0 : raised_point(bounds);
        std::string_view text = terminal ? "./" : "…";
        if (item.kind == VisibleKind::segment) {
            text = segments_[item.segment_index].text;
        }
        const ControlVisualRole family = terminal ? ControlVisualRole::accent_button : ControlVisualRole::button;
        PartPaint face;
        face.family = family;
        face.role = PartRole::face;
        face.bounds = declared.segment.bounds;
        face.states = declared.segment.drawn_state_set();
        face.corner_radius.set(0.0);
        if (tip > 0.0) {
            face.point.set(tip);
        }
        face.point_leading = mirrored;
        face.key.set(PartKey{"segment", item_id, stxlib::Optional<std::size_t>::of(index)});
        paint_part(painter, *this, face);
        FontSpec item_font = segment_font;
        if (current || terminal) {
            item_font.weight = 700;
        }
        PartPaint label;
        label.family = family;
        label.role = PartRole::label;
        label.states = declared.segment_label.drawn_state_set();
        label.text = lend_paint_text(text);
        label.font = item_font;
        label.bounds = declared.segment_label.drawn_bounds();
        label.key.set(PartKey{"segment_label", item_id, stxlib::Optional<std::size_t>::of(index)});
        paint_part(painter, *this, label);
        if (active) {
            PartPaint ring;
            ring.family = family;
            ring.role = PartRole::focus;
            ring.bounds = declared.segment_focus.drawn_bounds();
            ring.states = declared.segment_focus.drawn_state_set();
            ring.key.set(PartKey{"segment_focus", item_id, stxlib::Optional<std::size_t>::of(index)});
            paint_part(painter, *this, ring);
        }
    }
    painter.restore();
}

// The nose a raised segment of `bounds` points with: the overlap, at most
// a quarter of the segment.
double BreadcrumbTrail::raised_point(Rect bounds) const noexcept {
    const double result = std::min(edge_overlap_, bounds.width * 0.25);
    return result;
}

// Whether `local` lies in a raised segment's pointed face of `bounds`: its
// nose at the right, or at the left right to left.
bool BreadcrumbTrail::raised_face_contains(Rect bounds, Point local) const noexcept {
    const double point = raised_point(bounds);
    if (effective_layout_direction() == LayoutDirection::right_to_left) {
        const bool inside = leading_pointed_face_contains(bounds, point, local);
        return inside;
    }
    const bool inside = pointed_face_contains(bounds, point, local);
    return inside;
}

stxlib::Optional<std::size_t> BreadcrumbTrail::visible_index_at(
    Point absolute) const noexcept {
    const stxlib::Optional<Point> mapped = hit_point_from_window(absolute);
    if (mapped.absent()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const Point local = (*mapped.value());
    for (std::size_t index = visible_items_.size(); index > 0U; --index) {
        const VisibleItem& item = visible_items_[index - 1U];
        if (!item.bounds.contains(local)) {
            continue;
        }
        // A raised segment is hit in its pointed face (the shape it is
        // painted in), less the preceding segment's nose over it.
        if (appearance.read() == BreadcrumbAppearance::raised && item.kind != VisibleKind::edit) {
            if (!raised_face_contains(item.bounds, local)) {
                continue;
            }
            if (index > 1U) {
                const Rect previous = visible_items_[index - 2U].bounds;
                if (raised_face_contains(previous, local)) {
                    continue;
                }
            }
        }
        const stxlib::Optional<std::size_t> result = stxlib::Optional<std::size_t>::of(index - 1U);
        return result;
    }
    return stxlib::Optional<std::size_t>::none();
}

bool BreadcrumbTrail::holds(const stxlib::Optional<std::size_t>& held, std::size_t index) noexcept {
    const std::size_t* const current = held.value();
    const bool result = current != nullptr && *current == index;
    return result;
}

void BreadcrumbTrail::activate_visible(std::size_t index) {
    if (index >= visible_items_.size()) {
        return;
    }
    const VisibleItem& item = visible_items_[index];
    active_id_ = std::string(visible_stable_id(item));
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    if (item.kind == VisibleKind::edit) {
        begin_edit(editor_ ? std::string((*editor_).text.read()) : std::string{});
    } else if (item.kind == VisibleKind::overflow) {
        publish_change(overflow_activated_);
    } else if (segments_[item.segment_index].enabled) {
        publish_change(segment_activated_,
                       segments_[item.segment_index].stable_id);
    }
}

void BreadcrumbTrail::on_mouse_move(MouseEventArgs& arguments) {
    if (eligible_for_input() && !editing.read()) {
        const stxlib::Optional<std::size_t> hovered = visible_index_at(arguments.window_position);
        if (hovered != hovered_visible_) {
            hovered_visible_ = hovered;
            invalidate(Dirty::paint);
        }
    }
    Control::on_mouse_move(arguments);
}

void BreadcrumbTrail::on_mouse_leave() {
    if (eligible_for_input() && !editing.read()) {
        hovered_visible_.reset();
        invalidate(Dirty::paint);
    }
    Control::on_mouse_leave();
}

void BreadcrumbTrail::on_mouse_down(MouseEventArgs& arguments) {
    if (eligible_for_input() && !editing.read() && arguments.button == PointerButton::primary) {
        if (window() != nullptr) {
            static_cast<void>((*window()).request_focus(shared_from_this()));
        }
        pressed_visible_ = visible_index_at(arguments.window_position);
        arguments.handled = pressed_visible_.present();
    }
    Control::on_mouse_down(arguments);
}

void BreadcrumbTrail::on_mouse_up(MouseEventArgs& arguments) {
    if (eligible_for_input() && !editing.read() && arguments.button == PointerButton::primary) {
        const stxlib::Optional<std::size_t> found = visible_index_at(arguments.window_position);
        const std::size_t* const released = found.value();
        if (released != nullptr && found == pressed_visible_) {
            activate_visible(*released);
        }
        arguments.handled = released != nullptr;
        pressed_visible_.reset();
    }
    Control::on_mouse_up(arguments);
}

void BreadcrumbTrail::on_key_preview(KeyEvent& event) {
    if (!editing.read() || !tab_completion_available.read() || !enabled.read() ||
        event.action != KeyAction::down ||
        event.physical_key != PhysicalKey::tab) {
        return;
    }
    publish_change(edit_completion_requested_);
    event.handled = true;
}

void BreadcrumbTrail::on_key_down(KeyEventArgs& arguments) {
    Panel::on_key_down(arguments);
    if (arguments.handled || !focused_ || !enabled.read() || editing.read() || visible_items_.empty()) {
        return;
    }
    std::size_t active{};
    for (std::size_t index = 0U; index < visible_items_.size(); ++index) {
        const std::string_view identity = visible_stable_id(visible_items_[index]);
        if (identity == active_id_) {
            active = index;
            break;
        }
    }
    if (arguments.physical_key == PhysicalKey::enter ||
        arguments.physical_key == PhysicalKey::space) {
        activate_visible(active);
        arguments.handled = true;
        return;
    }
    // Right to left the trail reads from the right: Left moves on.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const std::uint32_t back_key = mirrored ? PhysicalKey::right : PhysicalKey::left;
    const std::uint32_t onward_key = mirrored ? PhysicalKey::left : PhysicalKey::right;
    if (arguments.physical_key == back_key && active > 0U) {
        --active;
    } else if (arguments.physical_key == onward_key &&
             active + 1U < visible_items_.size()) {
        ++active;
    } else if (arguments.physical_key == PhysicalKey::home) {
        active = 0U;
    } else if (arguments.physical_key == PhysicalKey::end) {
        active = visible_items_.size() - 1U;
    } else {
        return;
    }
    active_id_ = std::string(visible_stable_id(visible_items_[active]));
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    arguments.handled = true;
}

void BreadcrumbTrail::on_focus_changed(bool focused) {
    focused_ = focused;
    normalize_active();
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
}

SemanticDescriptor BreadcrumbTrail::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.value = editor_ ? std::string((*editor_).text.read()) : std::string{};
    descriptor.description = accessible_description.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    descriptor.include_descendants = true;
    return descriptor;
}

std::vector<SemanticNode> BreadcrumbTrail::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes{};
    if (editing.read()) {
        return nodes;
    }
    nodes.reserve(visible_items_.size());
    const ScaleFrame trail_frame = window_frame();
    for (const VisibleItem& item : visible_items_) {
        SemanticNode node{};
        node.stable_id = std::string(visible_stable_id(item));
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::button;
        node.bounds = frame_to_outer(trail_frame, item.bounds);
        node.states = SemanticState::visible | SemanticState::focusable;
        if (effectively_enabled()) {
            node.states |= SemanticState::enabled;
        }
        if (focused_ && node.stable_id == active_id_) {
            node.states |= SemanticState::focused;
        }
        node.actions = {SemanticAction::focus, SemanticAction::press};
        if (item.kind == VisibleKind::edit) {
            node.name = "Edit complete path";
            node.description =
                "Switch this breadcrumb to one inline exact-path editor";
        } else if (item.kind == VisibleKind::overflow) {
            node.name = "Hidden path segments";
            node.description = std::to_string(hidden_segment_ids_.size()) +
                " middle path segments";
            node.actions.push_back(SemanticAction::show_menu);
        } else {
            const BreadcrumbSegment& segment = segments_[item.segment_index];
            node.name = segment.text;
            node.description = segment.description;
            if (!segment.enabled) {
                node.states = SemanticState::visible | SemanticState::focusable;
            }
        }
        nodes.push_back(std::move(node));
    }
    return nodes;
}

bool BreadcrumbTrail::on_semantic_child_action(
    std::string_view stable_id, SemanticAction action, std::string_view) {
    if (editing.read()) {
        return false;
    }
    std::size_t index = 0U;
    while (index < visible_items_.size()) {
        const std::string_view identity = visible_stable_id(visible_items_[index]);
        if (identity == stable_id) {
            break;
        }
        ++index;
    }
    if (index == visible_items_.size()) {
        return false;
    }
    if (action != SemanticAction::focus && action != SemanticAction::press &&
        action != SemanticAction::show_menu) {
        return false;
    }
    // The focus move runs the losing control's handlers, which may set the
    // segments or drop the trail (audit 2026-12-20 Q31-004): the segment
    // is an identity, found again through the token afterwards.
    const std::string segment_id(stable_id);
    const detail::Survival<BreadcrumbTrail> self = detail::survival_of(*this);
    if (window() != nullptr) {
        static_cast<void>((*window()).request_focus(shared_from_this()));
    }
    if (!self.survived() || !is_alive()) {
        return true;
    }
    index = 0U;
    while (index < visible_items_.size() && visible_stable_id(visible_items_[index]) != segment_id) {
        ++index;
    }
    if (index == visible_items_.size()) {
        return true;
    }
    active_id_ = segment_id;
    if (action == SemanticAction::press || action == SemanticAction::show_menu) {
        activate_visible(index);
    } else {
        invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    }
    return true;
}

namespace {

constexpr stx::Array<PartField<BreadcrumbTrail::Parts>, 2> breadcrumb_trail_extra_part_fields{{
    {.declaration = {.name = "face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &BreadcrumbTrail::Parts::face},
    {.declaration = {.name = "edge", .role = PartRole::edge, .composed_from = {}, .states = {}},
     .member = &BreadcrumbTrail::Parts::edge},
}};

constexpr stx::Array<PartField<BreadcrumbTrail::ItemParts>, 4> breadcrumb_trail_item_part_fields{{
    {.declaration = {.name = "segment", .role = PartRole::face, .composed_from = "button", .states = {}},
     .member = &BreadcrumbTrail::ItemParts::segment},
    {.declaration = {.name = "segment_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &BreadcrumbTrail::ItemParts::segment_label},
    {.declaration = {.name = "segment_cap", .role = PartRole::cap, .composed_from = {}, .states = {}},
     .member = &BreadcrumbTrail::ItemParts::segment_cap},
    {.declaration = {.name = "segment_focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &BreadcrumbTrail::ItemParts::segment_focus},
}};

constexpr stx::Array<StateField<BreadcrumbTrail::ItemStates>, 3> breadcrumb_trail_item_state_fields{{
    {.state = AnatomyState::hot, .member = &BreadcrumbTrail::ItemStates::hot},
    {.state = AnatomyState::current, .member = &BreadcrumbTrail::ItemStates::current},
    {.state = AnatomyState::disabled, .member = &BreadcrumbTrail::ItemStates::disabled},
}};

constexpr stx::Array<PartDeclaration, 4> breadcrumb_trail_item_parts =
    part_declarations(breadcrumb_trail_item_part_fields);
constexpr stx::Array<AnatomyState, 3> breadcrumb_trail_item_states =
    state_declarations(breadcrumb_trail_item_state_fields);

constexpr stx::Array<PartDeclaration, scrollable_detail::part_count + 2>
    breadcrumb_trail_parts = joined_declarations(scrollable_detail::parts,
                                         part_declarations(breadcrumb_trail_extra_part_fields));

constexpr stx::Array<ItemSystemDeclaration, 1> breadcrumb_trail_item_systems{{
    {.name = "item", .parts = breadcrumb_trail_item_parts, .states = breadcrumb_trail_item_states,
     .custom_states = {}},
}};

constexpr ControlAnatomy breadcrumb_trail_anatomy{
    .control_id = "breadcrumb_trail",
    .parts = breadcrumb_trail_parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = breadcrumb_trail_item_systems,
};

} // namespace

const ControlAnatomy& BreadcrumbTrail::anatomy() const noexcept {
    return breadcrumb_trail_anatomy;
}

void BreadcrumbTrail::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.scrollable = scrollable_parts();

    const Panel::Parts panel = panel_parts();
    record.face = panel.face;
    record.edge = panel.edge;
    write_parts(anatomy(), scrollable_detail::part_fields, record.scrollable, geometry);
    write_parts(anatomy(), breadcrumb_trail_extra_part_fields, record, geometry);
}

BreadcrumbTrail::Parts BreadcrumbTrail::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), scrollable_detail::part_fields, published.parts(),
               record.scrollable);
    read_parts(anatomy(), breadcrumb_trail_extra_part_fields, published.parts(), record);
    return record;
}

std::size_t BreadcrumbTrail::realized_item_count() const {
    if (editing.read()) {
        return 0U;
    }
    return visible_items_.size();
}

// The realized-item accessors refuse an item past the realized ones (none
// while editing) with std::out_of_range before indexing (A-gf-controls-07-F4).
void BreadcrumbTrail::require_realized_item(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("BreadcrumbTrail realized item is past the realized items");
    }
}

std::string BreadcrumbTrail::realized_item_stable_id(std::size_t item) const {
    require_realized_item(item);
    const std::string stable_id(visible_stable_id(visible_items_[item]));
    return stable_id;
}

void BreadcrumbTrail::publish_realized_item_geometry(std::size_t item,
                                          std::span<PartGeometry> geometry) const {
    require_realized_item(item);
    const ItemParts record = item_parts(item);
    write_item_parts(anatomy().item_systems.front(), breadcrumb_trail_item_part_fields, record, geometry);
}

BreadcrumbTrail::ItemParts BreadcrumbTrail::item_parts(std::size_t item) const {
    ItemParts record;

    const VisibleItem& visible = visible_items_[item];
    const Rect bounds = visible.bounds;
    FontSpec item_font = text_font(font.read());
    std::string_view text{};
    if (visible.kind == VisibleKind::edit) {
        text = "./";
    } else if (visible.kind == VisibleKind::overflow) {
        text = "…";
    } else {
        text = segments_[visible.segment_index].text;
    }
    if (visible.kind == VisibleKind::edit ||
        (visible.kind == VisibleKind::segment &&
         visible.segment_index + 1U == segments_.size())) {
        item_font.weight = 700;
    }
    // Labels sit nine units into a segment and centred on the others.
    const double text_width = measure_text_extent_utf8(text, item_font).logical_size.width;
    const double text_x = visible.kind == VisibleKind::segment
        ? bounds.x + 9.0
        : bounds.x + std::max(0.0, (bounds.width - text_width) * 0.5);
    const Rect label{text_x, bounds.y, text_width, bounds.height};
    record.segment = PartGeometry::from_bounds(bounds);
    record.segment_label = PartGeometry::from_bounds(Rect::intersection(label, bounds));
    // Every segment but the last ends in the chevron its successor overlaps.
    const bool capped = item + 1U < visible_items_.size();
    if (capped) {
        const Rect cap{bounds.x + bounds.width - edge_overlap_, bounds.y + 2.0,
                       edge_overlap_, std::max(0.0, bounds.height - 4.0)};
        record.segment_cap = PartGeometry::from_bounds(cap);
    }
    record.segment_focus = PartGeometry::from_bounds(bounds);

    // Where and in which states the paint draws them. A segment is hot
    // under the pointer or while active, and a disabled segment's parts are
    // disabled; the raised trail adds pressed and the current segment's
    // selected. Labels sit on the trail's baseline.
    const FontSpec segment_font = text_font(font.read());
    const double baseline = snap_text_baseline(std::max(
        segment_font.size, committed_arranged_bounds().height * 0.5 + segment_font.size * 0.34));
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    const bool active = focused_ && visible_stable_id(visible) == active_id_;
    AnatomyStateSet states = anatomy_states();
    states.erase(AnatomyState::hot);
    AnatomyStateSet item_states = states;
    if (holds(hovered_visible_, item) || active) {
        item_states.insert(AnatomyState::hot);
    }
    if (visible.kind == VisibleKind::segment && !segments_[visible.segment_index].enabled) {
        item_states.insert(AnatomyState::disabled);
    }
    if (appearance.read() == BreadcrumbAppearance::raised) {
        const bool current = visible.kind == VisibleKind::segment &&
            visible.segment_index + 1U == segments_.size();
        const bool terminal = visible.kind == VisibleKind::edit;
        if (holds(pressed_visible_, item)) {
            item_states.insert(AnatomyState::pressed);
        }
        if (current) {
            item_states.insert(AnatomyState::selected);
        }
        const double tip = terminal ? 0.0 : raised_point(bounds);
        // The shoulder's distance from the reading start, as a left-to-right
        // segment's x would be.
        const double shoulder = bounds.x + bounds.width - tip;
        const double left_padding = item == 0U || terminal ? 9.0 : edge_overlap_ + 5.0;
        const double label_x = bounds.x + left_padding;
        const Size measured = resolve_text_layout_utf8(text, item_font).logical_size;
        const double box_height = std::max(measured.height, item_font.size * 1.2);
        const double box_ascent = std::max(item_font.size, box_height * 0.82);
        const Rect reading_label{label_x, baseline - box_ascent, std::max(0.0, shoulder - label_x - 2.0), box_height};
        record.segment_label.drawn.set(mirrored ? horizontally_mirrored(reading_label, bounds) : reading_label);
        const Rect reading_ring{bounds.x + left_padding - 5.0, bounds.y,
                                std::max(0.0, shoulder - bounds.x - left_padding + 5.0), bounds.height};
        record.segment_focus.drawn.set(mirrored ? horizontally_mirrored(reading_ring, bounds) : reading_ring);
        AnatomyStateSet ring_states = item_states;
        ring_states.insert(AnatomyState::focus_visible);
        record.segment_focus.drawn_states.set(ring_states);
    } else {
        // A segment's label starts 9 units in from its reading start: its
        // left, or its right edge right to left; the label's line box on the
        // baseline (paint_text_part_at's).
        const double segment_x = mirrored ? bounds.x + bounds.width - 9.0 - text_width : bounds.x + 9.0;
        const double label_x = visible.kind == VisibleKind::segment
            ? std::max(bounds.x, segment_x)
            : bounds.x + std::max(0.0, (bounds.width - text_width) * 0.5);
        const double label_width = std::max(0.0, bounds.x + bounds.width - label_x);
        const Size measured = resolve_text_layout_utf8(text, item_font).logical_size;
        const double line_height = std::max(measured.height, item_font.size * 1.2);
        const double ascent = std::max(item_font.size, line_height * 0.82);
        record.segment_label.drawn.set(Rect{label_x, baseline - ascent, std::max(label_width, measured.width), line_height});
        if (capped) {
            // An 8-unit square on the overlap at the item's reading end.
            const double trailing_x = mirrored ? bounds.x + edge_overlap_ * 0.5
                                               : bounds.x + bounds.width - edge_overlap_ * 0.5;
            record.segment_cap.drawn.set(Rect{std::floor(trailing_x) - 4.0,
                                              std::floor(bounds.y + bounds.height * 0.5) - 4.0, 8.0, 8.0});
            record.segment_cap.drawn_states.set(states);
        }
        record.segment_focus.drawn.set(Rect{bounds.x + 2.0, bounds.y + 2.0, std::max(0.0, bounds.width - 4.0),
                                            std::max(0.0, bounds.height - 4.0)});
        AnatomyStateSet ring_states = states;
        ring_states.insert(AnatomyState::focus_visible);
        record.segment_focus.drawn_states.set(ring_states);
    }
    record.segment.drawn_states.set(item_states);
    record.segment_label.drawn_states.set(item_states);
    return record;
}

AnatomyStateSet BreadcrumbTrail::realized_item_anatomy_states(std::size_t item) const {
    require_realized_item(item);
    AnatomyStateSet states;
    const VisibleItem& visible = visible_items_[item];
    if (holds(hovered_visible_, item)) {
        states.insert(AnatomyState::hot);
    }
    if (visible_stable_id(visible) == active_id_) {
        states.insert(AnatomyState::current);
    }
    if (visible.kind == VisibleKind::segment && !segments_[visible.segment_index].enabled) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

std::vector<BreadcrumbTrail::Item> BreadcrumbTrail::realized_items() const {
    const std::size_t count = realized_item_count();
    std::vector<Item> records;
    records.reserve(count);
    for (std::size_t item = 0; item < count; ++item) {
        const PartGeometryBuffer published = published_realized_item_geometry(item);
        Item record;
        record.index = item;
        record.stable_id = realized_item_stable_id(item);
        read_item_parts(anatomy().item_systems.front(), breadcrumb_trail_item_part_fields, published.parts(), record.parts);
        read_states(breadcrumb_trail_item_state_fields, realized_item_anatomy_states(item), record.states);
        records.push_back(record);
    }
    return records;
}

namespace {

// The events BreadcrumbTrail adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 6> breadcrumb_trail_interactions{{
    {.name = "segment_activated", .payload = "std::string", .mutable_payload = false},
    {.name = "overflow_activated", .payload = "", .mutable_payload = false},
    {.name = "edit_committed", .payload = "std::string", .mutable_payload = false},
    {.name = "edit_started", .payload = "std::string", .mutable_payload = false},
    {.name = "edit_cancelled", .payload = "", .mutable_payload = false},
    {.name = "edit_completion_requested", .payload = "", .mutable_payload = false},
}};

} // namespace

void BreadcrumbTrail::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), breadcrumb_trail_interactions.begin(), breadcrumb_trail_interactions.end());
}

// BreadcrumbTrail's hand-written property hooks (breadcrumb_trail.json:
// hooks "hand"), outside the generated block below.

void BreadcrumbTrail::prepare_write(const decltype(font)&, FontSpec& incoming) {
    require_mutable();
    if (!valid_font_spec(incoming)) {
        throw std::invalid_argument("BreadcrumbTrail font is invalid");
    }
    set_font_from_code(true);
}

void BreadcrumbTrail::written(const decltype(font)&) {
    if (editor_) {
        (*editor_).font = font.read();
    }
    rebuild_layout(committed_arranged_bounds().width, committed_arranged_bounds().height);
    normalize_active();
    invalidate(Dirty::measure | Dirty::layout | Dirty::paint | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
    on_font_changed();
}

void BreadcrumbTrail::prepare_write(const decltype(appearance)&, BreadcrumbAppearance& incoming) {
    require_mutable();
    if (incoming != BreadcrumbAppearance::plain && incoming != BreadcrumbAppearance::raised) {
        throw std::invalid_argument("BreadcrumbTrail appearance is invalid");
    }
}

void BreadcrumbTrail::written(const decltype(appearance)&) {
    rebuild_layout(committed_arranged_bounds().width, committed_arranged_bounds().height);
    normalize_active();
    invalidate(Dirty::measure | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

std::string BreadcrumbTrail::read_view(const decltype(active_id)&) const {
    return active_id_;
}

void BreadcrumbTrail::write_view(const decltype(active_id)&, std::string incoming) {
    require_mutable();
    if (!incoming.empty() && incoming != overflow_stable_id_ &&
        incoming != edit_stable_id_ && segment_index(incoming).absent()) {
        throw std::out_of_range("BreadcrumbTrail active ID is not in its model");
    }
    if (active_id_ == incoming) {
        return;
    }
    active_id_ = std::move(incoming);
    normalize_active();
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
}

void BreadcrumbTrail::prepare_write(const decltype(editing)&, bool&) {
    require_mutable();
}

// Ending an edit withdraws tab completion before the editor hides.
void BreadcrumbTrail::written(const decltype(editing)&) {
    if (!editing.read()) {
        tab_completion_available = false;
    }
    if (editor_) {
        (*editor_).visible = editing.read();
    }
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics |
               Dirty::accessibility);
}

// Completion holds only while editing; outside an edit a write stores false.
void BreadcrumbTrail::prepare_write(const decltype(tab_completion_available)&, bool& incoming) {
    require_mutable();
    incoming = incoming && editing.read();
}

void BreadcrumbTrail::written(const decltype(tab_completion_available)&) {
    invalidate(Dirty::semantics | Dirty::accessibility);
}

// property_codemod begin BreadcrumbTrail (tools/property_families/breadcrumb_trail.json; generated, do not edit)

void BreadcrumbTrail::on_font_changed() {}

// property_codemod end BreadcrumbTrail

} // namespace gui_forms

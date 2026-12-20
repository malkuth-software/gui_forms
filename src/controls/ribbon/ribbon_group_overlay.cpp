#include "ribbon_group_overlay.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "../menu/command_tool_tips.hpp"

#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace gui_forms {

RibbonGroupOverlay::RibbonGroupOverlay(StableId stable_id, Ribbon& ribbon, RibbonOverlayKind kind)
    : Control(std::move(stable_id)), ribbon_(&ribbon), kind_(kind) {
    focusable = true;
    set_paint_plane(PaintPlane::control);
    // The opened group's commands show tooltips as on the ribbon.
    set_publishes_item_tool_tips(true);
}

bool RibbonGroupOverlay::ribbon_alive() const noexcept {
    const bool result = ribbon_ != nullptr && (*ribbon_).is_alive();
    return result;
}

void RibbonGroupOverlay::set_anchor_x(double x) {
    require_mutable();
    if (same_value(anchor_x_, x)) {
        return;
    }
    anchor_x_ = x;
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test);
}

Size RibbonGroupOverlay::measure(Size available) {
    return available;
}

Size RibbonGroupOverlay::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Control::measure_intrinsic(constraint);
    const Size least = min_content_within(constraint, measured, Size{});
    return least;
}

// The panel at the group button's left, moved left only as far as the
// content's bounds require; the group's hosted controls at their places in
// the group's largest layout.
void RibbonGroupOverlay::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    panel_ = {};
    if (!ribbon_alive()) {
        return;
    }
    const Ribbon& ribbon = *ribbon_;
    if (kind_ == RibbonOverlayKind::plane) {
        arrange_plane(final_bounds);
        return;
    }
    const Size size = ribbon.overlay_panel_size();
    const double room = std::max(0.0, final_bounds.width - size.width);
    const double x = std::clamp(anchor_x_ - final_bounds.x, 0.0, room);
    panel_ = {x, 0.0, size.width, std::min(size.height, final_bounds.height)};
    if (ribbon.selected_tab_.absent() || ribbon.overlay_group_index().absent()) {
        return;
    }
    const std::size_t tab = *ribbon.selected_tab_.value();
    const std::size_t group = ribbon.overlay_group_position();
    const Ribbon::Layout placed = ribbon.overlay_layout(panel_);
    const std::vector<Ribbon::CommandRecord>& records = ribbon.records_[tab][group];
    for (std::size_t command = 0; command < records.size(); ++command) {
        const Control::Ptr& control = records[command].hosted;
        if (!control || !is_current_layout_child(control)) {
            continue;
        }
        const RibbonCommandSpec& spec = ribbon.tabs_[tab].groups[group].commands[command];
        const Rect field = ribbon.split_field(spec, placed.commands[group][command]).field;
        const Rect bounds = Rect::intersection(field, panel_);
        set_child_layout_collapsed(control, bounds.empty());
        if (!bounds.empty()) {
            set_child_layout(control, bounds);
        }
    }
}

// The plane kind: the panel fills the content, and every hosted control of
// the selected tab sits where the popup's layout puts it.
void RibbonGroupOverlay::arrange_plane(Rect final_bounds) {
    const Ribbon& ribbon = *ribbon_;
    panel_ = {0.0, 0.0, final_bounds.width, final_bounds.height};
    if (ribbon.selected_tab_.absent()) {
        return;
    }
    const std::size_t tab = *ribbon.selected_tab_.value();
    const Ribbon::Layout placed = ribbon.popup_layout(panel_);
    for (std::size_t group = 0; group < ribbon.tabs_[tab].groups.size(); ++group) {
        const std::vector<Ribbon::CommandRecord>& records = ribbon.records_[tab][group];
        for (std::size_t command = 0; command < records.size(); ++command) {
            const Control::Ptr& control = records[command].hosted;
            if (!control || !is_current_layout_child(control)) {
                continue;
            }
            const RibbonCommandSpec& spec = ribbon.tabs_[tab].groups[group].commands[command];
            const Rect field = ribbon.split_field(spec, placed.commands[group][command]).field;
            const Rect bounds = Rect::intersection(field, placed.groups_area);
            set_child_layout_collapsed(control, bounds.empty());
            if (bounds.empty()) {
                continue;
            }
            set_child_layout(control, bounds);
            if (spec.kind != RibbonCommandKind::gallery) {
                continue;
            }
            RibbonGallery& gallery = *spec.gallery;
            gallery.columns =
                std::clamp(placed.gallery_columns[group], gallery.minimum_columns(), gallery.maximum_columns());
        }
    }
}

void RibbonGroupOverlay::on_paint(Painter& painter, Rect) {
    if (!ribbon_alive() || panel_.empty()) {
        return;
    }
    PartPaint part;
    part.family = ControlVisualRole::panel;
    part.role = PartRole::shadow;
    part.bounds = panel_;
    paint_part(painter, *this, part);
    part.role = PartRole::face;
    paint_part(painter, *this, part);
    if (kind_ == RibbonOverlayKind::plane) {
        (*ribbon_).popup_paint(painter, panel_);
        return;
    }
    (*ribbon_).overlay_paint(painter, panel_);
}

// The overlay's mouse and keys are the ribbon's (overlay_pointer,
// overlay_key), before the events are raised.
void RibbonGroupOverlay::forward_mouse(MouseEventArgs& arguments) {
    if (!ribbon_alive()) {
        return;
    }
    // The overlay may close (and detach) while the ribbon handles the event.
    const Control::Ptr lifetime = shared_from_this();
    PointerEvent event = pointer_event_of(arguments);
    if (kind_ == RibbonOverlayKind::plane) {
        (*ribbon_).popup_pointer(event, panel_);
    } else {
        (*ribbon_).overlay_pointer(event, panel_);
    }
    arguments.handled = event.handled;
}

void RibbonGroupOverlay::on_mouse_down(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_down(arguments);
}

void RibbonGroupOverlay::on_mouse_up(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_up(arguments);
}

void RibbonGroupOverlay::on_mouse_move(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_move(arguments);
}

void RibbonGroupOverlay::on_mouse_wheel(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_wheel(arguments);
}

void RibbonGroupOverlay::on_mouse_leave() {
    if (ribbon_alive()) {
        const Control::Ptr lifetime = shared_from_this();
        PointerEvent leave{};
        leave.action = PointerAction::leave;
        if (kind_ == RibbonOverlayKind::plane) {
            (*ribbon_).popup_pointer(leave, panel_);
        } else {
            (*ribbon_).overlay_pointer(leave, panel_);
        }
    }
    Control::on_mouse_leave();
}

void RibbonGroupOverlay::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    forward_key(arguments, KeyAction::down);
}

void RibbonGroupOverlay::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    forward_key(arguments, KeyAction::up);
}

// A key no subscriber handled.
void RibbonGroupOverlay::forward_key(KeyEventArgs& arguments, KeyAction action) {
    // The ribbon owns virtual commands on both kinds of popup.
    // Hosted controls take their own keys. Escape reaches the layer.
    if (!ribbon_alive() || arguments.handled || arguments.released_by_deactivation) {
        return;
    }
    const Control::Ptr lifetime = shared_from_this();
    KeyEvent event = key_event_of(arguments, action);
    (*ribbon_).overlay_key(event);
    arguments.handled = event.handled;
}

void RibbonGroupOverlay::on_focus_changed(bool focused) {
    if (ribbon_alive()) {
        (*ribbon_).overlay_focus_changed(focused);
    }
}

// The overlay is a single focusable control, including when it holds
// a whole plane. Its bounds can be much wider than the visible panel.
void RibbonGroupOverlay::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Control::publish_part_geometry(geometry);
    if (!ribbon_alive() || panel_.empty() || !(*ribbon_).overlay_focused_) {
        return;
    }
    const Ribbon& owner = *ribbon_;
    const Ribbon::Layout placed = kind_ == RibbonOverlayKind::group
        ? owner.overlay_layout(panel_) : owner.popup_layout(panel_);
    const Ribbon::Parts current = owner.control_parts(placed);
    const ControlAnatomy& declared = anatomy();
    for (std::size_t index = 0U; index < geometry.size(); ++index) {
        if (declared.parts[index].role == PartRole::focus) {
            geometry[index] = current.focus;
            return;
        }
    }
}

bool RibbonGroupOverlay::hit_test_local(Point local_point) const {
    return panel_.contains(local_point);
}

Insets RibbonGroupOverlay::visual_outsets() const noexcept {
    const Insets result = overlay_shadow_outsets(*this);
    return result;
}

SemanticDescriptor RibbonGroupOverlay::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> RibbonGroupOverlay::semantic_virtual_children() const {
    // The popup publishes its hosted controls (its children) only; the
    // ribbon's collapsed command plane node restores the plane.
    if (!ribbon_alive() || kind_ == RibbonOverlayKind::plane) {
        return {};
    }
    std::vector<SemanticNode> nodes = (*ribbon_).overlay_semantic_children(panel_);
    return nodes;
}

std::vector<SemanticNode> RibbonGroupOverlay::tool_tip_items() const {
    std::vector<SemanticNode> nodes = semantic_virtual_children();
    menu_detail::name_command_tool_tips(nodes);
    return nodes;
}

bool RibbonGroupOverlay::on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                                std::string_view) {
    if (!ribbon_alive() || kind_ == RibbonOverlayKind::plane) {
        return false;
    }
    const Control::Ptr lifetime = shared_from_this();
    const bool handled = (*ribbon_).overlay_semantic_action(stable_id, action);
    return handled;
}

} // namespace gui_forms

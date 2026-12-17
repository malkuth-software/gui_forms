#include "../../../core/collections/array.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "anchored_overlay_placement_utilities.hpp"
#include "gui_forms/window.hpp"
#include "../panel_anatomy.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <array>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace gui_forms {

using anchored_overlay_detail::validate_placement;
AnchoredOverlayLayer::AnchoredOverlayLayer(
    StableId stable_id, Control::Ptr anchor, AnchoredOverlayPlacement initial_placement)
    : Panel(std::move(stable_id)), anchor_(anchor) {
    validate_placement(initial_placement);
    validate_anchor(anchor);
    placement = initial_placement;
    set_paint_plane(PaintPlane::overlay);
    border_style = BorderStyle::none;
    set_background(Color::rgba(0, 0, 0, 0));
}

void AnchoredOverlayLayer::validate_anchor(const Control::Ptr& anchor) const {
    if (!anchor || !(*anchor).is_alive()) {
        throw std::invalid_argument("anchored overlay requires a live owner control");
    }
}

void AnchoredOverlayLayer::set_anchor(Control::Ptr anchor) {
    require_mutable();
    validate_anchor(anchor);
    if (anchor_.lock() == anchor) {
        return;
    }
    anchor_ = std::move(anchor);
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test |
               Dirty::semantics);
}

void AnchoredOverlayLayer::set_content(Control::Ptr content) {
    require_mutable();
    if (content == content_) {
        return;
    }
    if (!content || !(*content).is_alive() || (*content).parent() ||
        (*content).attached()) {
        throw std::invalid_argument(
            "anchored overlay replacement content must be live and detached");
    }
    if (content_) {
        static_cast<void>(remove_child((*content_).runtime_id()));
    }
    content_ = std::move(content);
    add_child(content_);
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
}

void AnchoredOverlayLayer::clear_content() {
    require_mutable();
    if (!content_) {
        return;
    }
    const Control::Ptr released = std::move(content_);
    content_.reset();
    static_cast<void>(remove_child((*released).runtime_id()));
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
               Dirty::hit_test | Dirty::semantics);
}

Size AnchoredOverlayLayer::measure(Size available) {
    if (content_) {
        Size measured{};
        if (!detail::call_out_for(detail::CallOutCaller::of(*this), measured, &Control::measure, *content_, placement.read().preferred_size)) {
            return available;
        }
    }
    return available;
}

Size AnchoredOverlayLayer::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Panel::measure_intrinsic(constraint);
    const Size least = min_content_within(constraint, measured, Size{});
    return least;
}

void AnchoredOverlayLayer::arrange(Rect final_bounds) {
    Rect layer_bounds = final_bounds;
    if (Window* owner = window()) {
        const Size client = (*owner).client_size();
        layer_bounds = {0.0, 0.0, client.width, client.height};
    }
    arrange_self(layer_bounds);
    const Control::Ptr anchor = anchor_.lock();
    if (!content_ || !anchor || !(*anchor).attached() ||
        !(*anchor).effectively_visible()) {
        if (content_) {
            set_child_layout(content_, {});
        }
        resolved_ = {};
        return;
    }
    // Near is the anchor's start edge: its right under RightToLeft, so a
    // drop-down list or calendar lines up with a right-to-left anchor's
    // right edge (Windows Forms).
    AnchoredOverlayPlacement directed = placement.read();
    // An axis the placement leaves unsized takes the content's requested
    // size, else its natural (max-content) size: the content is never laid
    // out empty for want of a preferred size.
    Size wanted = directed.preferred_size;
    if (!(wanted.width > 0.0) || !(wanted.height > 0.0)) {
        const Control::Ptr content = content_;
        const Rect requested = (*content).requested_bounds();
        Size fallback{requested.width, requested.height};
        if (!(fallback.width > 0.0) || !(fallback.height > 0.0)) {
            const Size natural = (*content).measure_for_layout(
                LayoutConstraint{max_content_extent(), max_content_extent()});
            if (!is_alive() || content_ != content) {
                return;
            }
            if (!(fallback.width > 0.0)) {
                fallback.width = natural.width;
            }
            if (!(fallback.height > 0.0)) {
                fallback.height = natural.height;
            }
        }
        if (!(wanted.width > 0.0)) {
            wanted.width = std::max(0.0, fallback.width);
        }
        if (!(wanted.height > 0.0)) {
            wanted.height = std::max(0.0, fallback.height);
        }
        directed.preferred_size = wanted;
    }
    if ((*anchor).effective_layout_direction() == LayoutDirection::right_to_left) {
        if (directed.horizontal_alignment == OverlayHorizontalAlignment::start) {
            directed.horizontal_alignment = OverlayHorizontalAlignment::end;
        } else if (directed.horizontal_alignment == OverlayHorizontalAlignment::end) {
            directed.horizontal_alignment = OverlayHorizontalAlignment::start;
        }
    }
    resolved_ = resolve_anchored_overlay(
        (*anchor).absolute_bounds(), {layer_bounds.width, layer_bounds.height}, directed);
    set_child_layout(content_, resolved_.bounds);
}

bool AnchoredOverlayLayer::hit_test_local(Point local_point) const {
    const Control::Ptr anchor = anchor_.lock();
    const ScaleFrame bounds_frame = window_frame();
    const Point absolute = frame_to_outer(bounds_frame, local_point);
    if (anchor && (*anchor).effectively_visible() &&
        (*anchor).absolute_bounds().contains(absolute)) {
        return false;
    }
    return Panel::hit_test_local(local_point);
}

void AnchoredOverlayLayer::on_mouse_down(MouseEventArgs& arguments) {
    if (dismiss_on_click_away.read() && arguments.button == PointerButton::primary) {
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         dismiss_requested_, OverlayDismissReason::click_away)) {
            return;
        }
        arguments.handled = true;
    }
    Control::on_mouse_down(arguments);
}

void AnchoredOverlayLayer::on_key_preview(KeyEvent& event) {
    if (dismiss_on_escape.read() && event.action == KeyAction::down &&
        event.physical_key == PhysicalKey::escape) {
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         dismiss_requested_, OverlayDismissReason::escape_key)) {
            return;
        }
        event.handled = true;
    }
}

SemanticDescriptor AnchoredOverlayLayer::semantic_descriptor() const {
    SemanticDescriptor descriptor = Panel::semantic_descriptor();
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = !descriptor.name.empty();
    return descriptor;
}

namespace {

constexpr ControlAnatomy anchored_overlay_layer_anatomy{
    .control_id = "anchored_overlay_layer",
    .parts = panel_detail::parts,
    .states = scrollable_detail::states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& AnchoredOverlayLayer::anatomy() const noexcept {
    return anchored_overlay_layer_anatomy;
}

namespace {

// The events AnchoredOverlayLayer adds to those of Panel, in declaration order.
constexpr stx::Array<InteractionDeclaration, 1> anchored_overlay_layer_interactions{{
    {.name = "dismiss_requested", .payload = "OverlayDismissReason", .mutable_payload = false},
}};

} // namespace

void AnchoredOverlayLayer::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Panel::append_interactions(interactions);
    interactions.insert(interactions.end(), anchored_overlay_layer_interactions.begin(), anchored_overlay_layer_interactions.end());
}

// property_codemod begin AnchoredOverlayLayer (tools/property_families/anchored_overlay_layer.json; generated, do not edit)

void AnchoredOverlayLayer::prepare_write(const decltype(placement)&, AnchoredOverlayPlacement& incoming) {
    require_mutable();
    anchored_overlay_detail::validate_placement(incoming);
}

void AnchoredOverlayLayer::written(const decltype(placement)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

void AnchoredOverlayLayer::prepare_write(const decltype(dismiss_on_click_away)&, bool&) {
    require_mutable();
}

void AnchoredOverlayLayer::written(const decltype(dismiss_on_click_away)&) {}

void AnchoredOverlayLayer::prepare_write(const decltype(dismiss_on_escape)&, bool&) {
    require_mutable();
}

void AnchoredOverlayLayer::written(const decltype(dismiss_on_escape)&) {}

// property_codemod end AnchoredOverlayLayer

} // namespace gui_forms

// The definitions of the theme area's public control-taking calls
// (structure refactor stage C, 2.8; named exception E7, manifests/
// layers.toml): their declarations stay in part_painting.hpp and
// canvas_look.hpp, where consumers and tests call them, and each is defined
// here, in the control area, as a forward to the record-taking function the
// engine area defines (src/core/engine/part_painting/record_painting.hpp).
// The theme area's own sources name no control.

#include "gui_forms/engine/canvas_look/canvas_look.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "../control/control_tree_access.hpp"
#include "../../engine/part_painting/record_painting.hpp"
#include "gui_forms/engine/recording/recording_services.hpp"

#include <utility>

namespace gui_forms {

ControlVisualContext part_visual_context(const Control& control, AnatomyStateSet states) noexcept {
    return detail::part_visual_context_of(detail::ControlTreeAccess::record(control), states);
}

void paint_part(Painter& painter, const Control& control, const PartPaint& part) {
    detail::paint_part_of(painter, detail::ControlTreeAccess::record(control), part);
}

void paint_text_part_at(Painter& painter, const Control& control, PartPaint part, Point origin, double width) {
    detail::paint_text_part_at_of(painter, detail::ControlTreeAccess::record(control), std::move(part), origin, width);
}

Insets overlay_shadow_outsets(const Control& control) noexcept {
    return detail::overlay_shadow_outsets_of(detail::ControlTreeAccess::record(control));
}

CanvasLook resolve_canvas_look(const Theme& theme, const Control& canvas, ControlVisualContext context) {
    return detail::resolve_canvas_look_of(theme, detail::ControlTreeAccess::record(canvas), context);
}

CanvasLook resolve_canvas_look(const Theme& theme, const Control& canvas, ControlVisualContext context,
                               const CanvasItem& item) {
    return detail::resolve_canvas_look_of(theme, detail::ControlTreeAccess::record(canvas), context, item);
}

void paint_canvas_background(Painter& painter, const Control& canvas, const CanvasLook& look, Rect area,
                             CanvasView view) {
    detail::paint_canvas_background_of(painter, detail::ControlTreeAccess::record(canvas), look, area, view);
}

PartItemScope::PartItemScope(Painter& painter, const Control& control, const PartItemIdentity identity, const Rect row)
    : painter_(&painter) {
    if (!detail::item_pieces()) {
        return;
    }
    detail::RecordingServices* const services = detail::recording_services_of(control);
    if (services == nullptr) {
        return;
    }
    bool keepable = false;
    opened_ = (*services).specification_open_item_piece(painter, identity, row, keepable);
    keepable_ = keepable;
    if (opened_ || keepable_) {
        services_ = services;
    }
}

bool PartItemScope::keep() noexcept {
    if (asked_) {
        return kept_;
    }
    asked_ = true;
    if (keepable_) {
        kept_ = (*services_).specification_keep_item_piece(*painter_);
    }
    return kept_;
}

PartItemScope::~PartItemScope() {
    if (opened_ || keepable_) {
        (*services_).specification_close_item_piece(*painter_);
    }
}

} // namespace gui_forms

#pragma once

// The record-taking part painting and canvas look (structure refactor stage
// C, 2.8): what paint_part, paint_text_part_at, part_visual_context,
// overlay_shadow_outsets, resolve_canvas_look and paint_canvas_background
// do, taking the control's tracker record. The public, control-taking
// declarations stay in the theme area's headers (named exception E7,
// manifests/layers.toml); their definitions are in the control area
// (src/core/control/theme_calls/theme_calls.cpp), each a one-line forward
// to the function here. Defined in the engine area
// (src/core/engine/part_painting/part_painting.cpp, src/core/engine/
// canvas_look/canvas_look.cpp), which is unranked and may name the tracker.
//
// Each still reaches the control's virtuals and members through
// ControlTreeAccess::control_of for what its record does not hold yet; the
// close moves those reads to the record's sections (SC_BUILD_NOTES, SC-7).

#include "gui_forms/engine/canvas_look/canvas_look.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/tracker/record/record.hpp"

namespace gui_forms::detail {

[[nodiscard]] ControlVisualContext part_visual_context_of(const tracker::Record& record,
                                                          AnatomyStateSet states) noexcept;
void paint_part_of(Painter& painter, const tracker::Record& record, const PartPaint& part);
void paint_text_part_at_of(Painter& painter, const tracker::Record& record, PartPaint part, Point origin,
                           double width);
[[nodiscard]] Insets overlay_shadow_outsets_of(const tracker::Record& record) noexcept;
[[nodiscard]] CanvasLook resolve_canvas_look_of(const Theme& theme, const tracker::Record& canvas,
                                                ControlVisualContext context);
[[nodiscard]] CanvasLook resolve_canvas_look_of(const Theme& theme, const tracker::Record& canvas,
                                                ControlVisualContext context, const CanvasItem& item);
void paint_canvas_background_of(Painter& painter, const tracker::Record& canvas, const CanvasLook& look, Rect area,
                                CanvasView view);

} // namespace gui_forms::detail

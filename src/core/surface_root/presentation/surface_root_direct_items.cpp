#include "gui_forms/surface_root/surface_root.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/paint_list/direct_emission.hpp"
#include "../../display/paint_list/paint_keeper.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../engines/engine_recorders.hpp"

#include <memory>
#include <optional>
#include <utility>

// Drawing sub-plans 9 and 11 at the window: where a finished product is
// written straight to a picture's list (engine_direct_target), the window's
// keeper, and the window's backplane written as items with no recorder. The
// veil's and the band's are beside their painting (surface_root_model_veil.cpp,
// surface_root_band.cpp), whose geometry they share.

namespace gui_forms {

detail::DirectPaintTarget SurfaceRoot::engine_direct_target(const Control& control, const Painter& painter) const {
    const detail::DirectPaintTarget none{};
    // Only into the picture this root is recording, with the painter that
    // records it: any other painter (a framebuffer, a wrapper, a snapshot's
    // own) draws the product as a call.
    const Painter* const recorder = recording_painter_;
    if (recorder == nullptr || recorder != &painter) {
        return none;
    }
    // A specification keeps commands only; an item would be lost to it.
    if (specifying_parts_ != nullptr || !std::holds_alternative<NoItemScope>(item_scope_)) {
        return none;
    }
    // The backplane image's replay (replay_backplane_subtree) draws every
    // backplane-plane chunk from its commands: never an item there.
    const Control* const painted_by = recording_control_ != nullptr ? recording_control_ : &control;
    const bool backplane = (*painted_by).paint_plane() == PaintPlane::backplane ||
                           detail::ControlTreeAccess::placed_plane(*painted_by) == PaintPlane::backplane;
    if (backplane) {
        return none;
    }
    // A frame that takes the transaction (the blend study) replays the
    // frame's commands, so items with no command behind them are kept out
    // of it. A picture that draws a live surface stays whole too: its
    // draw_live_surface is drawn from the newest frame where the batch
    // reaches it, and its cover is asked at Gather from its commands
    // (LiveSurfacePlacement).
    if (frame_takes_transaction() || (*recording_painter_).live_surface_drawn()) {
        return none;
    }
    const detail::DirectPaintTarget target = (*recording_painter_).direct_target();
    return target;
}

detail::PaintKeeper& SurfaceRoot::paint_keeper() {
    detail::PaintKeeper& keeper = engine_recorders().keeper;
    const std::size_t budget = detail::kept_product_budget_for(client_extent_.size(), scale_);
    if (keeper.budget() != budget) {
        keeper.set_budget(budget);
    }
    return keeper;
}

std::shared_ptr<const detail::DisplayChunk> SurfaceRoot::backplane_items_chunk(const Rect rectangle,
                                                                               const SurfaceMaterial& backplane,
                                                                               const bool starts_clear) {
    const Rect window_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    const BakedBackplane* const baked = bake_backplane(window_bounds, backplane);
    if (baked == nullptr) {
        return std::shared_ptr<const detail::DisplayChunk>{};
    }
    const double scale = window_recording_scale();
    detail::PaintList list;
    {
        detail::PaintListWriter writer(list, PaintPlane::backplane);
        const detail::PaintPlacement placement = detail::picture_placement(scale, Point{}, true, rectangle);
        // A frame that starts clear (a backdrop other than opaque) has its
        // backplane replace what lay there, transparent pixels included: a
        // copy group, as paint_backplane_rectangle draws it, unless the
        // raster is solid (its recorded opacity), when the pixels replace
        // every pixel of the rectangle by themselves.
        const bool grouped = starts_clear && !(*(*baked).raster).opaque();
        if (grouped) {
            detail::GroupPayload cleared{};
            cleared.bounds = rectangle;
            cleared.composite = PaintGroupComposite::copy;
            cleared.isolated = true;
            static_cast<void>(writer.begin_group(placement, std::move(cleared)));
        }
        const bool emitted =
            detail::emit_baked_material(writer, placement, detail::PixelSource::backplane, (*baked).material,
                                        (*baked).raster, window_bounds, (*baked).outset);
        if (grouped) {
            static_cast<void>(writer.end_group());
        }
        static_cast<void>(writer.finish());
        if (!emitted) {
            return std::shared_ptr<const detail::DisplayChunk>{};
        }
    }
    const std::optional<Rect> extent = detail::paint_list_logical_extent(list, scale);
    std::shared_ptr<detail::DisplayChunk> chunk = gui_forms::detail::make_library_shared<detail::DisplayChunk>(
        frame_.cycle.display_generation(), PaintPlane::backplane, window_bounds, detail::DisplayCommandList{},
        std::nullopt, false, extent, 0U, false, false);
    (*chunk).writable_paint_list() = std::move(list);
    return chunk;
}

} // namespace gui_forms

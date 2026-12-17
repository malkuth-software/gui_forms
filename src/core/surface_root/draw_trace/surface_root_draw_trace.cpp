// The draw trace (draw_trace.hpp; SurfaceRoot::set_draw_trace): the frames
// it keeps and how the window's notes and the host's join them.
//
// A frame opens at the first note of the window's own (damage taken, band
// strips taken) or of the host's invalidation after the newest frame was
// drawn or presented, and gathers every note until the next one opens. A
// draw joins the newest frame and never opens one, except when there is
// none: a platform draw with nothing handed out before it (an expose of
// what the raster holds) then stands alone. So on macOS and Windows a frame
// is what was handed out between two platform draws and the draw that
// showed it; on a host with no platform draw (headless) a frame is closed
// by notify_presented.

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/surface_root/draw_trace/draw_trace.hpp"
#include "gui_forms/display/types/display_types.hpp"
#include "gui_forms/types/damage_region/damage_region.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

// Appends `rect` to `list` while it holds fewer than
// maximum_draw_trace_rectangles; otherwise counts it in `dropped`.
void add_traced_rectangle(std::vector<Rect>& list, const Rect rect, std::size_t& dropped) {
    if (list.size() >= maximum_draw_trace_rectangles) {
        ++dropped;
        return;
    }
    list.push_back(rect);
}

// Appends the rectangles of `region` to `list`, as add_traced_rectangle.
void add_traced_region(std::vector<Rect>& list, const DamageRegion& region, std::size_t& dropped) {
    const std::span<const Rect> rectangles = region.rectangles();
    for (std::size_t index = 0U; index < rectangles.size(); ++index) {
        add_traced_rectangle(list, rectangles[index], dropped);
    }
}

} // namespace

void SurfaceRoot::set_draw_trace(const std::size_t frames) {
    require_root_thread("set_draw_trace");
    if (frames == 0U) {
        draw_trace_.reset();
        return;
    }
    const std::size_t limit = std::min(frames, maximum_draw_trace_frames);
    if (!draw_trace_) {
        draw_trace_ = std::make_unique<DrawTraceState>();
    }
    DrawTraceState& trace = *draw_trace_;
    trace.limit = limit;
    while (trace.frames.size() > trace.limit) {
        trace.frames.pop_front();
    }
}

std::size_t SurfaceRoot::draw_trace_limit() const noexcept {
    if (!draw_trace_) {
        return 0U;
    }
    const std::size_t limit = (*draw_trace_).limit;
    return limit;
}

void SurfaceRoot::read_draw_trace(std::vector<DrawTraceFrame>& frames) const {
    frames.clear();
    if (!draw_trace_) {
        return;
    }
    const DrawTraceState& trace = *draw_trace_;
    frames.reserve(trace.frames.size());
    for (const DrawTraceFrame& frame : trace.frames) {
        frames.push_back(frame);
    }
}

DrawTraceFrame& SurfaceRoot::open_draw_frame() {
    DrawTraceState& trace = *draw_trace_;
    const bool reuse = !trace.frames.empty() && !trace.frames.back().presented && trace.frames.back().draws.empty();
    if (reuse) {
        return trace.frames.back();
    }
    if (trace.frames.size() >= trace.limit) {
        trace.frames.pop_front();
    }
    DrawTraceFrame frame{};
    frame.sequence = trace.next_sequence;
    ++trace.next_sequence;
    frame.opened = FrameClock::now();
    trace.frames.push_back(std::move(frame));
    return trace.frames.back();
}

void SurfaceRoot::note_draw_damage(const std::size_t plane_index, const DamageRegion& damage) {
    if (!draw_trace_ || damage.empty()) {
        return;
    }
    DrawTraceFrame& frame = open_draw_frame();
    const bool overlay = plane_index == paint_plane_index(PaintPlane::overlay);
    std::vector<Rect>& list = overlay ? frame.overlay : frame.content;
    add_traced_region(list, damage, frame.rectangles_dropped);
}

void SurfaceRoot::note_draw_band(const DamageRegion& band) {
    if (!draw_trace_ || band.empty()) {
        return;
    }
    DrawTraceFrame& frame = open_draw_frame();
    add_traced_region(frame.band, band, frame.rectangles_dropped);
}

void SurfaceRoot::note_draw_presented() noexcept {
    if (!draw_trace_ || (*draw_trace_).frames.empty()) {
        return;
    }
    (*draw_trace_).frames.back().presented = true;
}

void SurfaceRoot::note_draw_invalidation(const Rect rect) {
    if (!draw_trace_) {
        return;
    }
    require_root_thread("note_draw_invalidation");
    DrawTraceFrame& frame = open_draw_frame();
    add_traced_rectangle(frame.invalidated, rect, frame.rectangles_dropped);
}

void SurfaceRoot::note_draw(const DrawTraceDraw& draw) {
    if (!draw_trace_) {
        return;
    }
    require_root_thread("note_draw");
    DrawTraceState& trace = *draw_trace_;
    if (trace.frames.empty()) {
        DrawTraceFrame& opened = open_draw_frame();
        opened.opened = draw.started;
    }
    DrawTraceFrame& frame = trace.frames.back();
    if (frame.draws.size() >= maximum_draw_trace_rectangles) {
        ++frame.rectangles_dropped;
        return;
    }
    if (draw.presented) {
        frame.presented = true;
    }
    frame.draws.push_back(draw);
    DrawTraceDraw& kept = frame.draws.back();
    if (kept.rectangles.size() > maximum_draw_trace_rectangles) {
        frame.rectangles_dropped += kept.rectangles.size() - maximum_draw_trace_rectangles;
        kept.rectangles.resize(maximum_draw_trace_rectangles);
    }
}

} // namespace gui_forms

#pragma once

#include "../command/display_command.hpp"
#include "../paint_list/paint_list.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace gui_forms::detail {

// Where the last live surface a chunk draws lands, when that is a
// rectangle in the chunk's coordinates: the draw lies under translations
// and rectangle clips only (no transform or paint group open around it,
// and no rounded, mask or path clip in force), so the map is a scale and
// translation wherever the chunk is placed. Geometry only, found when the
// chunk is made: whether the newest frame covers that rectangle (promised
// opaque, so solid; at opacity 1, so it replaces) is asked at Gather every
// frame (SurfaceRoot::live_surface_window_cover,
// Painter::live_surface_cover), because a producer states its promise per
// frame.
// A new painter preparation epoch (DisplayChunk::prepared_for), never 0
// and never handed out twice in the process.
[[nodiscard]] std::uint64_t next_preparation_epoch() noexcept;

struct LiveSurfacePlacement final {
    // The draw_live_surface command.
    std::size_t command{};
    // The translations in force at the draw, summed: the surface's
    // destination is the command's moved by this.
    Point offset{};
    // The rectangle clips in force at the draw, intersected, in the
    // chunk's coordinates, when `clipped`.
    bool clipped{};
    Rect clip{};
};

class DisplayChunk final {
public:
    DisplayChunk(std::uint64_t generation, PaintPlane plane,
                 Rect logical_bounds, DisplayCommandList commands,
                 std::optional<Rect> opaque_cover = std::nullopt, bool opaque_cover_seamed = false,
                 std::optional<Rect> extent = std::nullopt, std::size_t state_commands = 0U,
                 bool draws_live_surface = false, bool draws_prepared_text = false);
    // A chunk is shared, never copied or moved.
    DisplayChunk(const DisplayChunk&) = delete;
    DisplayChunk& operator=(const DisplayChunk&) = delete;
    DisplayChunk(DisplayChunk&&) = delete;
    DisplayChunk& operator=(DisplayChunk&&) = delete;
    ~DisplayChunk() = default;

    [[nodiscard]] DisplayChunkInfo info() const noexcept;
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
    [[nodiscard]] PaintPlane plane() const noexcept { return plane_; }
    [[nodiscard]] Rect logical_bounds() const noexcept { return logical_bounds_; }
    [[nodiscard]] const DisplayCommandList& commands() const& noexcept {
        return commands_;
    }
    const DisplayCommandList& commands() const&& = delete;
    // Where a painter that keeps products last prepared this chunk (K-2,
    // Painter::prepare_commands): the painter (its preparation epoch, one
    // per painter the window prepares with: a capture's framebuffer painter
    // is another painter, whose products, a run's shaping among them, the
    // window's own painter cannot read), the frame's device scale, the
    // item's frame scale and the fractional device position of its origin;
    // none before. Written only by the window, on the painting thread,
    // before a frame is drawn (never while drawing). An exact compare: a
    // near miss prepares again.
    [[nodiscard]] bool prepared_for(const ScaleFrame& frame, double device_scale,
                                    const std::uint64_t painter_epoch) const noexcept {
        const double fraction_x = frame.origin.x * device_scale - std::floor(frame.origin.x * device_scale);
        const double fraction_y = frame.origin.y * device_scale - std::floor(frame.origin.y * device_scale);
        const bool same = prepared_ && prepared_painter_ == painter_epoch && prepared_scale_ == device_scale &&
                          prepared_frame_scale_ == frame.scale && prepared_fraction_x_ == fraction_x &&
                          prepared_fraction_y_ == fraction_y;
        return same;
    }
    void note_prepared(const ScaleFrame& frame, double device_scale, const std::uint64_t painter_epoch) const noexcept {
        prepared_ = true;
        prepared_painter_ = painter_epoch;
        prepared_scale_ = device_scale;
        prepared_frame_scale_ = frame.scale;
        prepared_fraction_x_ = frame.origin.x * device_scale - std::floor(frame.origin.x * device_scale);
        prepared_fraction_y_ = frame.origin.y * device_scale - std::floor(frame.origin.y * device_scale);
    }
    // A rectangle, in the chunk's own coordinates, that replaying it leaves
    // opaque whatever lay beneath (RecordingPainter::mark_opaque_cover), or
    // none.
    [[nodiscard]] std::optional<Rect> opaque_cover() const noexcept { return opaque_cover_; }
    // Whether the cover is opaque fills tiling it, which meet at seams on
    // whole device pixels of the recording's scale, or leans on a rounded
    // fill's cross, whose arcs are antialiased (RecordingPainter::
    // automatic covers): it is opaque on screen only where the chunk's
    // origin lies on a whole device pixel too.
    [[nodiscard]] bool opaque_cover_seamed() const noexcept { return opaque_cover_seamed_; }
    // Found once, when the chunk is made (LiveSurfacePlacement); none when
    // it draws no live surface or its last one is not placed as a
    // rectangle.
    [[nodiscard]] const std::optional<LiveSurfacePlacement>& live_surface_placement() const noexcept {
        return live_surface_placement_;
    }
    // Where replaying the chunk draws, in its own coordinates (E-2;
    // display_commands_extent, taken by the recorder that made it): empty
    // when it draws nothing, none when the extent is not known (a drawing
    // of unknown reach under no clip, or a chunk no recorder measured).
    [[nodiscard]] const std::optional<Rect>& extent() const noexcept { return extent_; }
    // Whether replaying this chunk and `other` draws the same: the same
    // plane, logical bounds and cover, the same commands
    // (same_display_commands) and an overlay that draws the same.
    [[nodiscard]] bool draws_same_as(const DisplayChunk& other) const noexcept;
    // How many of its commands change only the painter's state (save,
    // restore, translate and the clips), counted by the recorder as it
    // recorded them: the draw's state calls (SurfaceRoot::frame_draw_counts).
    [[nodiscard]] std::size_t state_commands() const noexcept { return state_commands_; }
    // Whether it draws a live surface (its frames are drawn from the newest
    // one where the batch reaches it, and its items stay commands: a
    // whole picture in the plan), and whether it draws a prepared text
    // (whose authority is checked when it is described).
    [[nodiscard]] bool draws_live_surface() const noexcept { return draws_live_surface_; }
    [[nodiscard]] bool draws_prepared_text() const noexcept { return draws_prepared_text_; }
    // Its list of items (drawing plan, sub-plan 1), beside its commands:
    // written by the chunk's maker before the chunk is shared
    // (writable_paint_list), read-only after.
    [[nodiscard]] const PaintList& paint_list() const& noexcept { return paint_list_; }
    const PaintList& paint_list() const&& = delete;
    [[nodiscard]] PaintList& writable_paint_list() & noexcept { return paint_list_; }
    // Whether replaying it draws nothing: no command and no item.
    [[nodiscard]] bool records_nothing() const noexcept { return commands_.empty() && paint_list_.empty(); }
    // What the control's on_paint_overlay drew (Control::paints_overlay),
    // recorded on its own and replayed after the control's descendants,
    // in the plane overlay_paint_plane gives: none when the control paints
    // no overlay or its overlay drew nothing. Shared with the chunk,
    // set by the chunk's maker before the chunk is shared (set_overlay),
    // read-only after; it holds no overlay of its own.
    [[nodiscard]] const std::shared_ptr<const DisplayChunk>& overlay() const& noexcept { return overlay_; }
    const std::shared_ptr<const DisplayChunk>& overlay() const&& = delete;
    void set_overlay(std::shared_ptr<const DisplayChunk> overlay) & noexcept { overlay_ = std::move(overlay); }

private:
    std::uint64_t generation_{};
    PaintPlane plane_{PaintPlane::control};
    Rect logical_bounds_{};
    DisplayCommandList commands_;
    std::optional<Rect> opaque_cover_;
    bool opaque_cover_seamed_{};
    std::optional<LiveSurfacePlacement> live_surface_placement_;
    std::optional<Rect> extent_;
    std::size_t state_commands_{};
    bool draws_live_surface_{};
    bool draws_prepared_text_{};
    PaintList paint_list_;
    std::shared_ptr<const DisplayChunk> overlay_;
    // Where it was last prepared (prepared_for); mutable: the chunk is
    // shared read-only, and only the window writes these, between frames.
    mutable bool prepared_{};
    mutable std::uint64_t prepared_painter_{};
    mutable double prepared_scale_{};
    mutable double prepared_frame_scale_{};
    mutable double prepared_fraction_x_{};
    mutable double prepared_fraction_y_{};
};

} // namespace gui_forms::detail

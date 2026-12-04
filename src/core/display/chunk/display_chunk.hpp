#pragma once

#include "../command/display_command.hpp"
#include "../paint_list/paint_list.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace gui_forms::detail {

// The last live surface a chunk draws where it may hide everything recorded
// before it (replay_display_chunk_occluded). Whether it is opaque is the
// painter's answer at replay (Painter::opaque_live_surface_cover). In the
// folded form (K-1) a draw_live_surface outside every scope (no group,
// transform or shaped clip open around it), each command carrying its own
// state. In the unfolded form (a root with a live surface, K-1b) the rules
// before K-1: it may lie inside saves (a window's frame records each
// control inside a save, a translation to its corner and a clip), provided
// nothing open around it is a rounded clip or a paint group, and it
// precedes any translation or clip at the chunk's top level.
struct DisplayOccluder final {
    // The draw_live_surface command. Every command before it lies beneath
    // it.
    std::size_t command{};
    // Unfolded: the first command of the outermost save open at the draw,
    // or the draw itself at the top level, and how many saves are open
    // there (folded: the draw, and none).
    std::size_t group_start{};
    std::size_t open_saves{};
    // Its translation (DisplayCommand::state_offset): the surface's
    // coordinates are the chunk's moved by this.
    Point offset{};
    // Its rectangle clip, in the chunk's coordinates, when `clipped`.
    bool clipped{};
    Rect clip{};
};

class DisplayChunk final {
public:
    DisplayChunk(std::uint64_t generation, PaintPlane plane,
                 Rect logical_bounds, DisplayCommandList commands,
                 std::optional<Rect> opaque_cover = std::nullopt, bool opaque_cover_seamed = false,
                 std::optional<Rect> extent = std::nullopt, std::size_t state_commands = 0U,
                 bool draws_live_surface = false, bool draws_prepared_text = false,
                 DisplayStateLinks links = DisplayStateLinks{}, bool folded = true);
    // A chunk is shared, never copied or moved; the process's count of
    // chunks drawing a live surface follows its life (live_surface_chunks).
    DisplayChunk(const DisplayChunk&) = delete;
    DisplayChunk& operator=(const DisplayChunk&) = delete;
    DisplayChunk(DisplayChunk&&) = delete;
    DisplayChunk& operator=(DisplayChunk&&) = delete;
    ~DisplayChunk();

    [[nodiscard]] DisplayChunkInfo info() const noexcept;
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
    [[nodiscard]] PaintPlane plane() const noexcept { return plane_; }
    [[nodiscard]] Rect logical_bounds() const noexcept { return logical_bounds_; }
    [[nodiscard]] const DisplayCommandList& commands() const& noexcept {
        return commands_;
    }
    const DisplayCommandList& commands() const&& = delete;
    // Its commands' state chains (folded form; empty unfolded).
    [[nodiscard]] const DisplayStateLinks& links() const& noexcept { return links_; }
    const DisplayStateLinks& links() const&& = delete;
    // Which form its commands are in (K-1b): folded (each command names its
    // state chain; the four state calls are not commands) or unfolded (the
    // state calls recorded as commands, as before K-1: a root with a live
    // surface, RecordingPainter::set_folding). Every reader of the commands
    // reads this once per chunk.
    [[nodiscard]] bool folded() const noexcept { return folded_; }
    // Where a painter that keeps products last prepared this chunk (K-2,
    // Painter::prepare_commands): the frame's device scale, the item's frame
    // scale and the fractional device position of its origin; none before.
    // Written only by the window, on the painting thread, before a frame is
    // drawn (never while drawing). An exact compare: a near miss prepares
    // again.
    [[nodiscard]] bool prepared_for(const ScaleFrame& frame, double device_scale) const noexcept {
        const double fraction_x = frame.origin.x * device_scale - std::floor(frame.origin.x * device_scale);
        const double fraction_y = frame.origin.y * device_scale - std::floor(frame.origin.y * device_scale);
        const bool same = prepared_ && prepared_scale_ == device_scale && prepared_frame_scale_ == frame.scale &&
                          prepared_fraction_x_ == fraction_x && prepared_fraction_y_ == fraction_y;
        return same;
    }
    void note_prepared(const ScaleFrame& frame, double device_scale) const noexcept {
        prepared_ = true;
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
    // Found once, when the chunk is made.
    [[nodiscard]] const std::optional<DisplayOccluder>& occluder() const noexcept { return occluder_; }
    // Where replaying the chunk draws, in its own coordinates (E-2;
    // display_commands_extent, taken by the recorder that made it): empty
    // when it draws nothing, none when the extent is not known (a drawing
    // of unknown reach under no clip, or a chunk no recorder measured).
    [[nodiscard]] const std::optional<Rect>& extent() const noexcept { return extent_; }
    // Whether replaying this chunk and `other` draws the same: the same
    // plane, logical bounds and cover, and the same commands
    // (same_display_commands).
    [[nodiscard]] bool draws_same_as(const DisplayChunk& other) const noexcept;
    // How many of its commands change only the painter's state (save,
    // restore, translate and the clips), counted by the recorder as it
    // recorded them: the draw's state calls (SurfaceRoot::frame_draw_counts).
    [[nodiscard]] std::size_t state_commands() const noexcept { return state_commands_; }
    // Whether it draws a live surface (which may hide what lies beneath it:
    // the frame then takes the transaction), and whether it draws a
    // prepared text (whose authority is checked when it is described).
    [[nodiscard]] bool draws_live_surface() const noexcept { return draws_live_surface_; }
    [[nodiscard]] bool draws_prepared_text() const noexcept { return draws_prepared_text_; }
    // Its list of items (drawing plan, sub-plan 1), beside its commands:
    // written by the chunk's maker before the chunk is shared
    // (writable_paint_list), read-only after.
    [[nodiscard]] const PaintList& paint_list() const& noexcept { return paint_list_; }
    const PaintList& paint_list() const&& = delete;
    [[nodiscard]] PaintList& writable_paint_list() & noexcept { return paint_list_; }

private:
    std::uint64_t generation_{};
    PaintPlane plane_{PaintPlane::control};
    Rect logical_bounds_{};
    DisplayCommandList commands_;
    DisplayStateLinks links_;
    std::optional<Rect> opaque_cover_;
    bool opaque_cover_seamed_{};
    std::optional<DisplayOccluder> occluder_;
    std::optional<Rect> extent_;
    std::size_t state_commands_{};
    bool draws_live_surface_{};
    bool draws_prepared_text_{};
    bool folded_{true};
    PaintList paint_list_;
    // Where it was last prepared (prepared_for); mutable: the chunk is
    // shared read-only, and only the window writes these, between frames.
    mutable bool prepared_{};
    mutable double prepared_scale_{};
    mutable double prepared_frame_scale_{};
    mutable double prepared_fraction_x_{};
    mutable double prepared_fraction_y_{};
};

// How many chunks drawing a live surface the process holds (D-1), for
// diagnostics (a window's own count, SurfaceRoot::live_surface_controls_,
// decides its frames' path). Counted by DisplayChunk's constructor and
// destructor; atomic, as chunks of every window count.
[[nodiscard]] std::size_t live_surface_chunks() noexcept;

} // namespace gui_forms::detail

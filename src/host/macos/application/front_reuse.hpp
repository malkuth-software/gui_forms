#pragma once

#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms::detail {

// What the macOS host knows, at the start of a native draw, about the pixels
// its raster holds (the front) and about what is owed. Plain values, so the
// rule below is testable without AppKit.
struct FrontReuse final {
    // A frame has been presented into this backing since it was last
    // allocated or resized.
    bool raster_has_content{false};
    // The front's logical size and scale are the view's now (a prepared
    // front records both; an ordinary raster is resized before this check).
    bool front_matches_extent{false};
    // The surface epoch of the receipt the front presents, and the model's
    // current one. A size or scale change starts a new epoch.
    std::uint64_t front_surface_epoch{0};
    std::uint64_t surface_epoch{0};
    // The model owes no damage the host has not taken.
    bool lease_clean{false};
    // A live region was taken from its surface and not presented, so the
    // raster lacks it.
    bool live_region_lost{false};
};

// The front still holds the last presentation, at the view's size and
// scale, in the model's current epoch: the host's rectangles may be copied
// from it rather than repainted.
[[nodiscard]] inline bool front_held(const FrontReuse& reuse) noexcept {
    const bool held = reuse.raster_has_content && reuse.front_matches_extent &&
        reuse.front_surface_epoch != 0U && reuse.front_surface_epoch == reuse.surface_epoch &&
        reuse.lease_clean;
    return held;
}

// A draw that copies the front as it stands and paints nothing: the front is
// held, no live region is lost, and nothing is pending. `damage_pending` is
// the host's own pending damage, which a failed, aborted or unacknowledged
// frame keeps, so a discarded candidate always repaints. `live_pending` is a
// live presentation waiting to compose.
[[nodiscard]] inline bool copy_only_draw(const FrontReuse& reuse, const bool damage_pending,
                                         const bool live_pending) noexcept {
    const bool copy = front_held(reuse) && !reuse.live_region_lost && !damage_pending && !live_pending;
    return copy;
}

// Whether `drawn` is covered by `areas` together, each grown by one unit
// for AppKit's alignment to whole points: AppKit may coalesce several
// requested areas into one rectangle it draws. `drawn` is cut by each area
// in turn (four bands round the overlap), and covered when nothing is left.
[[nodiscard]] inline bool inside_overlay_fade(const Rect drawn, std::span<const Rect> areas) {
    if (drawn.empty()) {
        return true;
    }
    std::vector<Rect> left{drawn};
    std::vector<Rect> next{};
    for (const Rect& area : areas) {
        const Rect grown{area.x - 1.0, area.y - 1.0, area.width + 2.0, area.height + 2.0};
        next.clear();
        for (const Rect& piece : left) {
            const Rect overlap = Rect::intersection(piece, grown);
            if (overlap.empty()) {
                next.push_back(piece);
                continue;
            }
            const double right = piece.x + piece.width;
            const double bottom = piece.y + piece.height;
            const double overlap_right = overlap.x + overlap.width;
            const double overlap_bottom = overlap.y + overlap.height;
            const Rect above{piece.x, piece.y, piece.width, overlap.y - piece.y};
            const Rect below{piece.x, overlap_bottom, piece.width, bottom - overlap_bottom};
            const Rect before{piece.x, overlap.y, overlap.x - piece.x, overlap.height};
            const Rect after{overlap_right, overlap.y, right - overlap_right, overlap.height};
            if (!above.empty()) {
                next.push_back(above);
            }
            if (!below.empty()) {
                next.push_back(below);
            }
            if (!before.empty()) {
                next.push_back(before);
            }
            if (!after.empty()) {
                next.push_back(after);
            }
        }
        left.swap(next);
        if (left.empty()) {
            return true;
        }
    }
    return left.empty();
}

// A draw the invalidation overlay's fade asked for (`within_fade`: every
// rectangle AppKit draws lies inside an area the fade tick requested): it
// presents the overlay again over the front and paints nothing, so long as
// the front is the last presentation at the view's size and scale in the
// model's current epoch, no live region is lost, and the host owes nothing
// of its own. Unlike copy_only_draw it does not wait for the model's lease
// to be clean: damage the model owes asks for its own draw, whose
// rectangles are no fade's, and is painted there.
[[nodiscard]] inline bool overlay_fade_draw(const FrontReuse& reuse, const bool damage_pending,
                                            const bool live_pending, const bool within_fade) noexcept {
    const bool front = reuse.raster_has_content && reuse.front_matches_extent && reuse.front_surface_epoch != 0U &&
                       reuse.front_surface_epoch == reuse.surface_epoch;
    const bool fade = within_fade && front && !reuse.live_region_lost && !damage_pending && !live_pending;
    return fade;
}

// Whether a presented paint settles the damage the host kept for it. The
// model took the receipt (`accepted`), or the receipt repaints the revision
// the model has already presented, in its current epoch: the model refuses a
// repeated receipt, so a revision counts one presentation, but the pixels
// just presented are that revision's and nothing the host kept is owed any
// more. Kept, that damage made every later draw paint again: with the
// invalidation overlay on, each fade tick's draw repainted it, recorded its
// outlines as fresh, and armed the next tick, so the window never rested
// (step 7, 2026-12-05). An older receipt, or one from another epoch, settles
// nothing.
[[nodiscard]] inline bool presented_paint_settles(const bool accepted, const std::uint64_t receipt_revision,
                                                  const std::uint64_t receipt_epoch,
                                                  const std::uint64_t presented_revision,
                                                  const std::uint64_t surface_epoch) noexcept {
    const bool repeat = receipt_revision != 0U && receipt_revision == presented_revision &&
                        receipt_epoch == surface_epoch;
    const bool settles = accepted || repeat;
    return settles;
}

} // namespace gui_forms::detail

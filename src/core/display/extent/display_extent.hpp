#pragma once

// Where a recording draws (the three engines, E-2): the conservative area
// each drawing command reaches, shared with the blend study
// (count_display_blend.cpp), and the extent of a command list, the union of
// those areas under the translations and clips in force. A described
// control's chunk keeps its extent (DisplayChunk::extent), which collect
// puts on the repaint list and the draw walk culls and clips by.
//
// Owner: none; free functions over a caller's commands. The walk's level
// stack is the caller's storage, reused, so that a recorder that walks every
// chunk it finishes allocates only while its deepest nesting grows.

#include "../command/display_command.hpp"

#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace gui_forms {
class Painter;
} // namespace gui_forms

namespace gui_forms::detail {

// One scope level of the extent walk (the folded form, K-1: each command
// carries its own translation and rectangle clip): the clip the open
// scopes add (a group's bounds, a shaped clip's rectangle) in the chunk's
// coordinates, and, inside a transform group, the group's bounds mapped
// into the chunk's coordinates, which bound everything drawn inside it.
struct DisplayExtentLevel final {
    // The unfolded form's walk only (K-1b): the translation in force.
    Point offset{};
    bool clipped{};
    Rect clip{};
    bool transformed{};
    Rect transform_bounds{};
};

// The conservative area `command` draws over, in the coordinates it is
// recorded in (before the translations and clips in force): for a drawing
// command its rectangle, grown by a stroke's half width, a shadow's blur,
// spread and offset, or a mark's reach, plus a pixel where the edge is
// antialiased; a text run's box as `measurer` measures it (its swept square
// when turned or rotated). Empty for a state command (save, restore,
// translate, the clips, the group and transform delimiters). `known` is set
// false for a drawing command whose area is not known here (prepared text,
// an operation this function does not name): the caller bounds it by the
// clip in force, or not at all.
[[nodiscard]] Rect display_command_reach(const DisplayCommand& command, Painter& measurer, bool& known);

// The extent of `commands`: the union of every drawing command's reach,
// placed by its folded translation and cut by its clip and the open
// scopes', in the
// commands' own coordinates (a chunk's). Empty when nothing is drawn; none
// when a drawing whose area is not known lies under no clip (the extent is
// then the whole plane). A text run's reach is grown by half its font size
// on every side here, for glyphs that rise or fall past the measured box.
// `levels` is the walk's stack: cleared first, its capacity kept.
// `folded` names the list's form (DisplayChunk::folded, K-1b).
[[nodiscard]] std::optional<Rect> display_commands_extent(const DisplayCommandList& commands, bool folded,
                                                          Painter& measurer, std::vector<DisplayExtentLevel>& levels);

// A drawing command of a list and where it lands (same_outside): its index,
// its placed reach in the list's coordinates, and whether anything bounds
// it.
struct PlacedCommand final {
    std::size_t index{};
    Rect placed{};
    bool bounded{true};
};

// Whether two command lists draw the same outside `region` (their own
// coordinates): the drawing commands whose placed reach does not lie wholly
// inside it (an unbounded one counts as outside; a text run by its measured
// line box, not grown as the extent grows it) are, in order, the same
// commands landing at the same places. Published checking's test of a
// localized mark: the change it stated lies inside its rectangles. The
// three vectors are the caller's storage.
[[nodiscard]] bool same_outside(const DisplayCommandList& first, const DisplayCommandList& second, bool folded,
                                Rect region, Painter& measurer, std::vector<DisplayExtentLevel>& levels,
                                std::vector<PlacedCommand>& first_outside, std::vector<PlacedCommand>& second_outside);

// Whether two command lists draw the same: the same operations with the
// same arguments, text, fonts, stops and patterns, and shared payloads that
// draw the same (part rasters by their kept content digests, materials,
// group effects and marks by value, prepared texts by key, bytes and
// authority; live surfaces by identity). The renderer's retained caches are
// not compared. same_outside compares part rasters byte for byte.
[[nodiscard]] bool same_display_commands(const DisplayCommandList& first, const DisplayCommandList& second) noexcept;
// Whether two lists' state chains are the same links (DisplayStateLink):
// the same calls with the same arguments in the same tree.
[[nodiscard]] bool same_state_links(const DisplayStateLinks& first, const DisplayStateLinks& second) noexcept;

} // namespace gui_forms::detail

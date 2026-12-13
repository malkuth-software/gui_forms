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
#include <string_view>
#include <vector>

namespace gui_forms {
class Painter;
} // namespace gui_forms

namespace gui_forms::detail {

// One level of the extent walk (one per save, paint group or transform
// group open): the translation in force, the clip in force in the chunk's
// coordinates, and, inside a transform group, the group's bounds mapped
// into the chunk's coordinates, which bound everything drawn inside it.
struct DisplayExtentLevel final {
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
// placed by the translations in force and cut by the clips in force, in the
// commands' own coordinates (a chunk's). Empty when nothing is drawn; none
// when a drawing whose area is not known lies under no clip (the extent is
// then the whole plane). A text run's reach is grown by half its font size
// on every side here, for glyphs that rise or fall past the measured box.
// `levels` is the walk's stack: cleared first, its capacity kept.
[[nodiscard]] std::optional<Rect> display_commands_extent(const DisplayCommandList& commands, Painter& measurer,
                                                          std::vector<DisplayExtentLevel>& levels);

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
// commands landing at the same places; a pixel source (an image, a part
// raster, a live surface) at the same place whose pixels changed and whose
// place meets the region counts as inside. Published checking's test of a
// localized mark: the change it stated lies inside its rectangles. A
// command's reach is first cut to `visible`, the area the chunk can show
// (the control's bounds grown by its visual outsets): a raster's margin past
// it is never drawn, so it is neither inside nor outside. The three vectors
// are the caller's storage.
[[nodiscard]] bool same_outside(const DisplayCommandList& first, const DisplayCommandList& second, Rect region,
                                Rect visible, Painter& measurer, std::vector<DisplayExtentLevel>& levels,
                                std::vector<PlacedCommand>& first_outside, std::vector<PlacedCommand>& second_outside);

// The first field in which two commands differ, as same_outside compares
// them (part rasters byte for byte), or empty when they are the same:
// published checking names it when a localized mark changed a command in
// place outside its rectangles.
// lifetimebound: none, the names are static
[[nodiscard]] std::string_view display_command_difference(const DisplayCommand& first,
                                                          const DisplayCommand& second) noexcept;

// Whether two command lists draw the same: the same operations with the
// same arguments, text, fonts, stops and patterns, and shared payloads that
// draw the same (part rasters by their kept content digests, materials,
// group effects and marks by value, prepared texts by key, bytes and
// authority; live surfaces by identity). The renderer's retained caches are
// not compared. same_outside compares part rasters byte for byte.
[[nodiscard]] bool same_display_commands(const DisplayCommandList& first, const DisplayCommandList& second) noexcept;

} // namespace gui_forms::detail

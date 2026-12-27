#include "../../collections/array.hpp"
#include "display_extent.hpp"

#include "../../text/prepared/prepared_storage.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/prepared_text/types/prepared_text_types.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

namespace {

// A rectangle that marks "nothing yet": united with anything it gives the
// other.
constexpr Rect nothing{0.0, 0.0, -1.0, -1.0};

bool is_nothing(const Rect area) noexcept {
    const bool none = area.width < 0.0 || area.height < 0.0;
    return none;
}

Rect grown(const Rect area, const double by) noexcept {
    const Rect result{area.x - by, area.y - by, area.width + by + by, area.height + by + by};
    return result;
}

// The union of two areas, either of which may be `nothing`.
Rect joined(const Rect first, const Rect second) noexcept {
    if (is_nothing(first)) {
        return second;
    }
    if (is_nothing(second)) {
        return first;
    }
    const double left = std::min(first.x, second.x);
    const double top = std::min(first.y, second.y);
    const double right = std::max(first.x + first.width, second.x + second.width);
    const double bottom = std::max(first.y + first.height, second.y + second.height);
    const Rect result{left, top, right - left, bottom - top};
    return result;
}

Rect point_bounds(const std::span<const Point> points) noexcept {
    Rect bounds = nothing;
    for (const Point point : points) {
        bounds = joined(bounds, Rect{point.x, point.y, 0.0, 0.0});
    }
    return bounds;
}

// The reach of a batched mark or pattern (DisplayMarks).
Rect marks_reach(const DisplayCommand& command, bool& known) {
    if (command.operation == DisplayOperation::fill_conic_gradient ||
        command.operation == DisplayOperation::fill_rounded_rect_corners ||
        command.operation == DisplayOperation::fill_checker ||
        command.operation == DisplayOperation::fill_grid_pattern ||
        command.operation == DisplayOperation::fill_hatch) {
        return command.rect;
    }
    if (command.operation == DisplayOperation::stroke_rounded_rect_corners) {
        return grown(command.rect, command.scalar * 0.5 + 1.0);
    }
    if (!command.marks) {
        return nothing;
    }
    const DisplayMarks& marks = *command.marks;
    const double stroke_reach = marks.stroke.width * 0.5 + 1.0;
    switch (command.operation) {
    case DisplayOperation::stroke_polyline: {
        const Rect bounds = point_bounds(marks.points);
        return is_nothing(bounds) ? nothing : grown(bounds, stroke_reach);
    }
    case DisplayOperation::stroke_path:
    case DisplayOperation::fill_path: {
        // An arc stores its centre, radii and angles in three point slots.
        // Only the path decoder knows which slots are positions. Keep
        // zero-width line bounds until the stroke has expanded them.
        const PaintPathView path = marks.path();
        if (path.points.empty()) {
            return nothing;
        }
        const double reach = command.operation == DisplayOperation::stroke_path ? stroke_reach : 1.0;
        return grown(paint_path_bounds(path), reach);
    }
    case DisplayOperation::fill_polygon: {
        const Rect bounds = point_bounds(marks.points);
        return is_nothing(bounds) ? nothing : grown(bounds, 1.0);
    }
    case DisplayOperation::fill_band: {
        const Rect bounds = joined(point_bounds(marks.points), point_bounds(marks.lower_points));
        return is_nothing(bounds) ? nothing : grown(bounds, 1.0);
    }
    case DisplayOperation::fill_rects:
    case DisplayOperation::fill_rects_each: {
        Rect bounds = nothing;
        for (const Rect rect : marks.rects) {
            bounds = joined(bounds, rect);
        }
        return bounds;
    }
    case DisplayOperation::stroke_segments: {
        Rect bounds = nothing;
        for (const PaintSegment& segment : marks.segments) {
            bounds = joined(bounds, Rect{segment.from.x, segment.from.y, 0.0, 0.0});
            bounds = joined(bounds, Rect{segment.to.x, segment.to.y, 0.0, 0.0});
        }
        return is_nothing(bounds) ? nothing : grown(bounds, stroke_reach);
    }
    case DisplayOperation::draw_markers: {
        const Rect bounds = point_bounds(marks.points);
        const double reach = marks.marker.size * 0.5 + marks.marker.edge_width + 1.0;
        return is_nothing(bounds) ? nothing : grown(bounds, reach);
    }
    // Any other operation carries no DisplayMarks: its reach is not known here.
    default:
        known = false;
        return nothing;
    }
}

bool state_operation(const DisplayOperation operation) noexcept {
    switch (operation) {
    case DisplayOperation::save:
    case DisplayOperation::restore:
    case DisplayOperation::translate:
    case DisplayOperation::clip_rect:
    case DisplayOperation::clip_rounded_rect:
    case DisplayOperation::clip_rounded_rect_corners:
    case DisplayOperation::clip_path:
    case DisplayOperation::begin_group:
    case DisplayOperation::end_group:
    case DisplayOperation::begin_transform:
    case DisplayOperation::end_transform:
        return true;
    // Every other operation draws: it is not a state call.
    default:
        return false;
    }
}

} // namespace

Rect display_command_reach(const DisplayCommand& command, Painter& measurer, bool& known) {
    known = true;
    switch (command.operation) {
    case DisplayOperation::fill_rect:
    case DisplayOperation::fill_rounded_rect:
    case DisplayOperation::fill_linear_gradient:
    case DisplayOperation::fill_linear_gradient_spread:
    case DisplayOperation::fill_radial_gradient:
    case DisplayOperation::fill_radial_gradient_spread:
    case DisplayOperation::fill_focal_radial_gradient:
    case DisplayOperation::draw_image:
    case DisplayOperation::draw_image_region:
    case DisplayOperation::draw_image_region_sampled:
    case DisplayOperation::fill_image_pattern:
    case DisplayOperation::draw_live_surface:
    case DisplayOperation::draw_part_raster:
    case DisplayOperation::draw_part_raster_scaled:
    case DisplayOperation::draw_inset_box_shadow:
    // A projected image's rect is its corners' bounds; antialiased edges
    // stay inside them.
    case DisplayOperation::draw_image_projected:
        return command.rect;
    case DisplayOperation::stroke_rect: return grown(command.rect, command.scalar * 0.5 + 1.0);
    case DisplayOperation::stroke_rounded_rect: return grown(command.rect, command.secondary_scalar * 0.5 + 1.0);
    case DisplayOperation::draw_box_shadow: {
        // scalar the corner radius, first the offset, secondary the blur,
        // tertiary the spread.
        const double reach = std::abs(command.secondary_scalar) + std::abs(command.tertiary_scalar) +
                             std::max(std::abs(command.first.x), std::abs(command.first.y)) + 1.0;
        return grown(command.rect, reach);
    }
    case DisplayOperation::draw_line: {
        const Rect ends = joined(Rect{command.first.x, command.first.y, 0.0, 0.0},
                                 Rect{command.second.x, command.second.y, 0.0, 0.0});
        return grown(ends, command.scalar * 0.5 + 1.0);
    }
    case DisplayOperation::draw_text_utf8: {
        const Size measured = measurer.measure_text_utf8(command.text, command.font);
        const double height = std::max(measured.height, command.font.size * 1.3);
        const bool horizontal =
            command.text_degrees == 0.0 && command.text_orientation == TextOrientation::horizontal;
        if (horizontal) {
            const Rect box{command.first.x, command.first.y - command.font.size, measured.width, height};
            return box;
        }
        // Turned or rotated about its origin: the square it can sweep.
        const double side = std::max(measured.width, height);
        const Rect swept{command.first.x - side, command.first.y - side, side + side, side + side};
        return swept;
    }
    case DisplayOperation::stroke_polyline:
    case DisplayOperation::fill_polygon:
    case DisplayOperation::fill_band:
    case DisplayOperation::fill_rects:
    case DisplayOperation::fill_rects_each:
    case DisplayOperation::stroke_segments:
    case DisplayOperation::draw_markers:
    case DisplayOperation::fill_conic_gradient:
    case DisplayOperation::fill_checker:
    case DisplayOperation::fill_grid_pattern:
    case DisplayOperation::fill_hatch:
    case DisplayOperation::fill_rounded_rect_corners:
    case DisplayOperation::stroke_rounded_rect_corners:
    case DisplayOperation::fill_path:
    case DisplayOperation::stroke_path: {
        const Rect reach = marks_reach(command, known);
        return is_nothing(reach) ? Rect{} : reach;
    }
    // State calls and prepared text have no reach of their own; they are answered after the switch.
    default:
        break;
    }
    if (state_operation(command.operation)) {
        return Rect{};
    }
    // Prepared text and any operation not named above.
    known = false;
    return Rect{};
}

namespace {

// The walk over recorded state calls, each level carrying the translation
// in force.
Rect placed_area(const DisplayExtentLevel& level, const Rect area) noexcept {
    if (level.transformed) {
        return level.transform_bounds;
    }
    Rect placed{area.x + level.offset.x, area.y + level.offset.y, area.width, area.height};
    if (level.clipped) {
        placed = Rect::intersection(placed, level.clip);
    }
    return placed;
}

void clip_level(DisplayExtentLevel& level, const Rect rect) noexcept {
    if (level.transformed) {
        return;
    }
    const Rect placed{rect.x + level.offset.x, rect.y + level.offset.y, rect.width, rect.height};
    level.clip = level.clipped ? Rect::intersection(level.clip, placed) : placed;
    level.clipped = true;
}

// The bounds of `rect` under the transform group's map, in the coordinates
// of the level that opens it.
Rect mapped_bounds(const DisplayCommand& command, const DisplayExtentLevel& level) noexcept {
    const double xx = command.first.x;
    const double yx = command.first.y;
    const double xy = command.second.x;
    const double yy = command.second.y;
    const double dx = command.scalar;
    const double dy = command.secondary_scalar;
    const Rect bounds = command.rect;
    const stx::Array<Point, 4> corners{{{bounds.x, bounds.y},
                                        {bounds.x + bounds.width, bounds.y},
                                        {bounds.x, bounds.y + bounds.height},
                                        {bounds.x + bounds.width, bounds.y + bounds.height}}};
    Rect mapped = nothing;
    for (const Point corner : corners.view()) {
        const Point to{xx * corner.x + xy * corner.y + dx, yx * corner.x + yy * corner.y + dy};
        mapped = joined(mapped, Rect{to.x, to.y, 0.0, 0.0});
    }
    // Resampled at the edges: a pixel's margin.
    return placed_area(level, grown(mapped, 1.0));
}

// The walk's state command `command` applied to `levels`; false for a
// drawing command, which the caller places.
bool step_state(const DisplayCommand& command, std::vector<DisplayExtentLevel>& levels) {
    switch (command.operation) {
    case DisplayOperation::save:
    case DisplayOperation::begin_group: {
        const DisplayExtentLevel copy = levels.back();
        levels.push_back(copy);
        // A group composites within its bounds.
        if (command.operation == DisplayOperation::begin_group) {
            clip_level(levels.back(), command.rect);
        }
        return true;
    }
    case DisplayOperation::begin_transform: {
        DisplayExtentLevel inner = levels.back();
        const Rect bounds = mapped_bounds(command, inner);
        inner.transformed = true;
        inner.transform_bounds = bounds;
        levels.push_back(inner);
        return true;
    }
    case DisplayOperation::restore:
    case DisplayOperation::end_group:
    case DisplayOperation::end_transform:
        if (levels.size() > 1U) {
            levels.pop_back();
        }
        return true;
    case DisplayOperation::translate:
        levels.back().offset = Point{levels.back().offset.x + command.first.x, levels.back().offset.y + command.first.y};
        return true;
    case DisplayOperation::clip_rect:
    case DisplayOperation::clip_rounded_rect:
    case DisplayOperation::clip_rounded_rect_corners:
        clip_level(levels.back(), command.rect);
        return true;
    case DisplayOperation::clip_path:
        // An invalid path's bounds are empty: it is taken as no clip.
        if (!command.rect.empty()) {
            clip_level(levels.back(), command.rect);
        }
        return true;
    // A drawing operation, which the caller places.
    default:
        return false;
    }
}

// How a text run's reach is taken: grown by half its font size on every
// side for glyphs that rise or fall past the measured box (the extent,
// which must hold every pixel a chunk may draw), or the measured line box
// itself (the localized-mark guard, which compares what changed against the
// rectangles a control computed from the same line boxes).
enum class TextReach : std::uint8_t { grown, line_box };

// Where drawing command `command` lands in the chunk's coordinates under
// the level in force: its reach placed and cut, the clip or the transform
// group's bounds for an unknown reach; `bounded` false when nothing bounds
// it.
Rect placed_reach(const DisplayCommand& command, const DisplayExtentLevel& level, Painter& measurer,
                  bool& bounded, const TextReach text_reach) {
    bounded = true;
    bool known = true;
    Rect reach = display_command_reach(command, measurer, known);
    if (!known) {
        if (!level.clipped && !level.transformed) {
            bounded = false;
            return Rect{};
        }
        return level.transformed ? level.transform_bounds : level.clip;
    }
    if (reach.empty()) {
        return Rect{};
    }
    if (command.operation == DisplayOperation::draw_text_utf8 && text_reach == TextReach::grown) {
        reach = grown(reach, command.font.size * 0.5);
    }
    return placed_area(level, reach);
}

} // namespace

std::optional<Rect> display_commands_extent(const DisplayCommandList& commands, Painter& measurer,
                                            std::vector<DisplayExtentLevel>& levels) {
    levels.clear();
    levels.push_back(DisplayExtentLevel{});
    Rect extent = nothing;
    for (const DisplayCommand& command : commands) {
        if (step_state(command, levels)) {
            continue;
        }
        bool bounded = true;
        const Rect placed = placed_reach(command, levels.back(), measurer, bounded, TextReach::grown);
        if (!bounded) {
            return std::nullopt;
        }
        if (!placed.empty()) {
            extent = joined(extent, placed);
        }
    }
    if (is_nothing(extent)) {
        return Rect{};
    }
    return extent;
}

namespace {

// How a part raster's pixels are compared: by its kept content digest (one
// compare: collect's DisplayChunk::draws_same_as, run for every
// description), or byte for byte (published checking's same_outside, where
// cost does not matter).
enum class RasterCompare : std::uint8_t { digest, bytes };

// The shared payloads compared by what they draw, never by identity alone:
// a description recorded again makes new ones (a part raster composited
// again, a material or an effect resolved again, a prepared text laid out
// again, the marks copied again), and a check by identity would read every
// such command as changed. Each is first compared by address (the same
// payload draws the same) and then by value.

// The same pixels: extent, scale and row stride, then the content digests
// or every byte (`compare`).
bool same_raster(const std::shared_ptr<const PartRaster>& first, const std::shared_ptr<const PartRaster>& second,
                 const RasterCompare compare) noexcept {
    if (first == second) {
        return true;
    }
    if (!first || !second) {
        return false;
    }
    if (!((*first).extent() == (*second).extent()) || !((*first).scale() == (*second).scale()) ||
        (*first).row_bytes() != (*second).row_bytes()) {
        return false;
    }
    if (compare == RasterCompare::digest) {
        const bool same_digest = (*first).content_digest() == (*second).content_digest();
        return same_digest;
    }
    // Sliced rasters of one reference and the same slices are the same
    // pixels; any other sliced raster is compared through a lease.
    if ((*first).sliced() && (*second).sliced() && (*first).slice_reference() == (*second).slice_reference()) {
        const PartRasterSlices a = (*first).slices();
        const PartRasterSlices b = (*second).slices();
        const bool same_slices = a.across.sliced == b.across.sliced && a.across.start == b.across.start &&
                                 a.across.end == b.across.end && a.across.period == b.across.period &&
                                 a.down.sliced == b.down.sliced && a.down.start == b.down.start &&
                                 a.down.end == b.down.end && a.down.period == b.down.period;
        if (same_slices) {
            return true;
        }
    }
    const PartRasterPixels first_pixels = (*first).lease();
    const PartRasterPixels second_pixels = (*second).lease();
    if (first_pixels.raster == nullptr || second_pixels.raster == nullptr) {
        return false;
    }
    const BorrowedSpan<std::uint8_t> left = (*first_pixels.raster).pixels();
    const BorrowedSpan<std::uint8_t> right = (*second_pixels.raster).pixels();
    const bool same = left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin());
    return same;
}

bool same_material(const std::shared_ptr<const SurfaceMaterial>& first,
                   const std::shared_ptr<const SurfaceMaterial>& second) noexcept {
    if (first == second) {
        return true;
    }
    const bool same = first && second && *first == *second;
    return same;
}

bool same_effect(const std::shared_ptr<const PaintGroupEffect>& first,
                 const std::shared_ptr<const PaintGroupEffect>& second) noexcept {
    if (first == second) {
        return true;
    }
    const bool same = first && second && *first == *second;
    return same;
}

bool same_marks(const std::shared_ptr<const DisplayMarks>& first,
                const std::shared_ptr<const DisplayMarks>& second) noexcept {
    if (first == second) {
        return true;
    }
    if (!first || !second) {
        return false;
    }
    const DisplayMarks& a = *first;
    const DisplayMarks& b = *second;
    const bool same = a.points == b.points && a.lower_points == b.lower_points && a.rects == b.rects &&
                      a.colors == b.colors && a.segments == b.segments && a.stroke == b.stroke &&
                      a.marker == b.marker && a.checker == b.checker && a.grid == b.grid && a.hatch == b.hatch &&
                      a.fill_rule == b.fill_rule && a.path_verbs == b.path_verbs &&
                      a.shared_path_owner == b.shared_path_owner && a.shared_verbs.data() == b.shared_verbs.data() &&
                      a.shared_verbs.size() == b.shared_verbs.size() &&
                      a.shared_points.data() == b.shared_points.data() &&
                      a.shared_points.size() == b.shared_points.size();
    return same;
}

// The same laid text: the same key (document, range, fonts, scale, wrap
// width and the generations a layout depends on) and the same bytes, under
// the same authority. Its geometry is a function of those.
bool same_prepared_text(const std::shared_ptr<const PreparedTextStorage>& first,
                        const std::shared_ptr<const PreparedTextStorage>& second) noexcept {
    if (first == second) {
        return true;
    }
    if (!first || !second || !(*first).input || !(*second).input) {
        return false;
    }
    const PreparedInputStorage& a = *(*first).input;
    const PreparedInputStorage& b = *(*second).input;
    if (!same_layout_authority((*first).authority, (*second).authority) || !same_prepared_text_key(a.key, b.key) ||
        a.text_bytes != b.text_bytes) {
        return false;
    }
    const bool same = std::equal(a.text.get(), a.text.get() + a.text_bytes, b.text.get());
    return same;
}

// The same prepared ramp: one owner's same spans (a ramp is immutable while
// its owner lives), or none on either.
bool same_ramp(const DisplayCommand& first, const DisplayCommand& second) noexcept {
    const bool same = first.ramp_owner == second.ramp_owner &&
                      first.ramp_offsets.data() == second.ramp_offsets.data() &&
                      first.ramp_offsets.size() == second.ramp_offsets.size() &&
                      first.ramp_samples.data() == second.ramp_samples.data() &&
                      first.ramp_samples.size() == second.ramp_samples.size();
    return same;
}

bool same_command(const DisplayCommand& first, const DisplayCommand& second, const RasterCompare compare) noexcept {
    const bool same = first.operation == second.operation && first.first == second.first &&
                      first.second == second.second && first.rect == second.rect && first.color == second.color &&
                      first.font == second.font && first.image == second.image &&
                      first.image_revision == second.image_revision &&
                      first.live_surface == second.live_surface && first.scalar == second.scalar &&
                      first.secondary_scalar == second.secondary_scalar &&
                      first.tertiary_scalar == second.tertiary_scalar && first.gradient_stops == second.gradient_stops &&
                      first.gradient_spread == second.gradient_spread && same_ramp(first, second) &&
                      first.image_pattern_wrap == second.image_pattern_wrap &&
                      first.image_sampling == second.image_sampling && first.text == second.text &&
                      first.text_orientation == second.text_orientation && first.text_degrees == second.text_degrees &&
                      same_raster(first.part_raster, second.part_raster, compare) &&
                      same_material(first.surface_material, second.surface_material) &&
                      same_prepared_text(first.prepared_text, second.prepared_text) &&
                      same_effect(first.group_effect, second.group_effect) && same_marks(first.marks, second.marks) &&
                      first.prepared_authority.session == second.prepared_authority.session &&
                      first.prepared_authority.epoch == second.prepared_authority.epoch;
    return same;
}

// Where a part raster's visible pixels land: the placed rectangle narrowed
// to the bounding box of the pixels whose alpha is not zero. A theme's part
// is rasterized with room for a shadow or glow it may not draw; those
// transparent margins change nothing on screen. Empty when every pixel is
// transparent; the placed rectangle for any other command.
Rect visible_reach(const DisplayCommand& command, const Rect placed) {
    if ((command.operation != DisplayOperation::draw_part_raster &&
         command.operation != DisplayOperation::draw_part_raster_scaled) ||
        !command.part_raster) {
        return placed;
    }
    const PartRaster& shown = *command.part_raster;
    const DeviceExtent extent = shown.extent();
    if (extent.width == 0U || extent.height == 0U) {
        return Rect{};
    }
    // A sliced raster's reach is its reference's, carried through its
    // slices: its pixels are never assembled for it.
    const PartRaster& raster = shown.sliced() ? *shown.slice_reference() : shown;
    const DeviceExtent scanned = raster.extent();
    const BorrowedSpan<std::uint8_t> pixels = raster.pixels();
    const std::size_t row_bytes = raster.row_bytes();
    if (row_bytes < static_cast<std::size_t>(scanned.width) * 4U ||
        pixels.size() < row_bytes * static_cast<std::size_t>(scanned.height)) {
        return placed;
    }
    std::uint32_t left = scanned.width;
    std::uint32_t top = scanned.height;
    std::uint32_t right = 0U;
    std::uint32_t bottom = 0U;
    for (std::uint32_t y = 0U; y < scanned.height; ++y) {
        for (std::uint32_t x = 0U; x < scanned.width; ++x) {
            if (pixels[static_cast<std::size_t>(y) * row_bytes + static_cast<std::size_t>(x) * 4U + 3U] == 0U) {
                continue;
            }
            left = std::min(left, x);
            right = std::max(right, x + 1U);
            top = std::min(top, y);
            bottom = std::max(bottom, y + 1U);
        }
    }
    if (right <= left || bottom <= top) {
        return Rect{};
    }
    const PartRasterInterior reach = shown.covering(PartRasterInterior{left, top, right, bottom});
    left = reach.left;
    top = reach.top;
    right = reach.right;
    bottom = reach.bottom;
    const double across = placed.width / static_cast<double>(extent.width);
    const double down = placed.height / static_cast<double>(extent.height);
    const Rect visible{placed.x + static_cast<double>(left) * across, placed.y + static_cast<double>(top) * down,
                       static_cast<double>(right - left) * across, static_cast<double>(bottom - top) * down};
    return visible;
}

// Whether two commands are the same pixel source drawn at the same place,
// differing only in their pixels, and the place meets `region`.
bool spans_with_pixels(const DisplayCommand& first, const DisplayCommand& second, const Rect placed,
                       const Rect region) noexcept {
    if (first.operation != second.operation || Rect::intersection(placed, region).empty()) {
        return false;
    }
    switch (first.operation) {
    case DisplayOperation::draw_image:
    case DisplayOperation::draw_image_region:
    case DisplayOperation::draw_image_region_sampled:
    case DisplayOperation::draw_image_projected:
    case DisplayOperation::fill_image_pattern:
    case DisplayOperation::draw_live_surface:
    case DisplayOperation::draw_part_raster:
    case DisplayOperation::draw_part_raster_scaled:
        break;
    // Only the pixel-source draws above can differ in their pixels alone.
    default:
        return false;
    }
    const bool same_place = first.rect == second.rect && first.first == second.first &&
                            first.second == second.second && first.scalar == second.scalar &&
                            first.image_sampling == second.image_sampling;
    return same_place;
}

} // namespace

bool same_outside(const DisplayCommandList& first, const DisplayCommandList& second, const Rect region,
                  const Rect visible, Painter& measurer, std::vector<DisplayExtentLevel>& levels,
                  std::vector<PlacedCommand>& first_outside, std::vector<PlacedCommand>& second_outside) {
    const std::array<const DisplayCommandList*, 2> lists{{&first, &second}};
    const std::array<std::vector<PlacedCommand>*, 2> outs{{&first_outside, &second_outside}};
    for (std::size_t which = 0U; which < 2U; ++which) {
        std::vector<PlacedCommand>& out = *outs[which];
        out.clear();
        levels.clear();
        levels.push_back(DisplayExtentLevel{});
        const DisplayCommandList& commands = *lists[which];
        for (std::size_t index = 0U; index < commands.size(); ++index) {
            if (step_state(commands[index], levels)) {
                continue;
            }
            bool bounded = true;
            const Rect reach = visible_reach(
                commands[index], placed_reach(commands[index], levels.back(), measurer, bounded, TextReach::line_box));
            // What lies past the area the chunk can show is never drawn.
            const Rect placed = bounded ? Rect::intersection(reach, visible) : reach;
            if (bounded && (placed.empty() || region.contains(placed))) {
                continue;
            }
            out.push_back(PlacedCommand{index, placed, bounded});
        }
    }
    if (first_outside.size() != second_outside.size()) {
        return false;
    }
    for (std::size_t position = 0U; position < first_outside.size(); ++position) {
        const PlacedCommand& a = first_outside[position];
        const PlacedCommand& b = second_outside[position];
        if (a.bounded != b.bounded || !(a.placed == b.placed)) {
            return false;
        }
        if (same_command(first[a.index], second[b.index], RasterCompare::bytes)) {
            continue;
        }
        // A pixel source spanning the region, at the same place: its
        // payload changed, and a localized mark changes the pixels inside
        // the region. Its pixels outside cannot be compared from the
        // command (an image is named by id, a backdrop is sampled), so the
        // command counts as inside: the mark claims its change.
        if (!spans_with_pixels(first[a.index], second[b.index], a.placed, region)) {
            return false;
        }
    }
    return true;
}

// lifetimebound: none, the names are static
std::string_view display_command_difference(const DisplayCommand& first, const DisplayCommand& second) noexcept {
    if (first.operation != second.operation) {
        return "operation";
    }
    if (!(first.first == second.first) || !(first.second == second.second)) {
        return "points";
    }
    if (!(first.rect == second.rect)) {
        return "rect";
    }
    if (!(first.color == second.color)) {
        return "colour";
    }
    if (!(first.font == second.font)) {
        return "font";
    }
    if (first.image != second.image || first.image_revision != second.image_revision) {
        return "image";
    }
    if (first.live_surface != second.live_surface) {
        return "live surface";
    }
    if (first.scalar != second.scalar || first.secondary_scalar != second.secondary_scalar ||
        first.tertiary_scalar != second.tertiary_scalar) {
        return "scalar";
    }
    if (!(first.gradient_stops == second.gradient_stops) || first.gradient_spread != second.gradient_spread ||
        !same_ramp(first, second)) {
        return "gradient";
    }
    if (first.image_pattern_wrap != second.image_pattern_wrap || first.image_sampling != second.image_sampling) {
        return "image sampling";
    }
    if (first.text != second.text) {
        return "text";
    }
    if (first.text_orientation != second.text_orientation || first.text_degrees != second.text_degrees) {
        return "text orientation";
    }
    if (!same_raster(first.part_raster, second.part_raster, RasterCompare::bytes)) {
        return "part raster";
    }
    if (!same_material(first.surface_material, second.surface_material)) {
        return "surface material";
    }
    if (!same_prepared_text(first.prepared_text, second.prepared_text)) {
        if (!first.prepared_text || !second.prepared_text) {
            return "prepared text presence";
        }
        if (!same_layout_authority((*first.prepared_text).authority, (*second.prepared_text).authority)) {
            return "prepared text authority";
        }
        if (!(*first.prepared_text).input || !(*second.prepared_text).input) {
            return "prepared text input";
        }
        if (!same_prepared_text_key((*(*first.prepared_text).input).key, (*(*second.prepared_text).input).key)) {
            return "prepared text key";
        }
        return "prepared text bytes";
    }
    if (!same_effect(first.group_effect, second.group_effect)) {
        return "group effect";
    }
    if (!same_marks(first.marks, second.marks)) {
        return "marks";
    }
    if (first.prepared_authority.session != second.prepared_authority.session ||
        first.prepared_authority.epoch != second.prepared_authority.epoch) {
        return "prepared authority";
    }
    return "";
}

bool same_display_commands(const DisplayCommandList& first, const DisplayCommandList& second) noexcept {
    if (first.size() != second.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < first.size(); ++index) {
        if (!same_command(first[index], second[index], RasterCompare::digest)) {
            return false;
        }
    }
    return true;
}

} // namespace gui_forms::detail

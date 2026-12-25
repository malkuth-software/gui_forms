#pragma once

#include "gui_forms/allocation/counted_allocator/counted_allocator.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/display.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "gui_forms/prepared_text/types/prepared_text_types.hpp"

namespace gui_forms::detail {
struct PreparedTextStorage;

enum class DisplayOperation : std::uint8_t {
    save = 0,
    restore = 1,
    translate = 2,
    clip_rect = 3,
    fill_rect = 4,
    stroke_rect = 5,
    draw_line = 6,
    draw_text_utf8 = 7,
    draw_image = 8,
    clip_rounded_rect = 9,
    fill_rounded_rect = 10,
    stroke_rounded_rect = 11,
    fill_linear_gradient = 12,
    fill_radial_gradient = 13,
    draw_box_shadow = 14,
    fill_linear_gradient_spread = 15,
    draw_image_region = 16,
    fill_image_pattern = 17,
    draw_image_region_sampled = 18,
    draw_live_surface = 19,
    draw_inset_box_shadow = 20,
    draw_prepared_text = 21,
    draw_part_raster = 22,
    // A paint group (Painter::begin_group): `rect` its bounds, `scalar` its
    // opacity, `secondary_scalar` its composite mode's value,
    // `tertiary_scalar` 1 when it is isolated at any opacity, and
    // `group_effect` its effect, or null.
    begin_group = 23,
    end_group = 24,
    // A part raster shown scaled (Painter::draw_part_raster_scaled): `rect`
    // its logical destination, `scalar` its opacity.
    draw_part_raster_scaled = 25,
    // A per-corner rounded clip: `rect`, with the top-left and top-right
    // radii in `first` (x, y) and the bottom-right and bottom-left in
    // `second`.
    clip_rounded_rect_corners = 26,
    // Batched marks (Painter::stroke_polyline and the calls after it): the
    // spans and styles are in `marks`.
    stroke_polyline = 27,
    fill_polygon = 28,
    fill_band = 29,
    fill_rects = 30,
    fill_rects_each = 31,
    stroke_segments = 32,
    draw_markers = 33,
    // A conic gradient: `rect`, `first` its centre, `scalar` its start angle
    // in degrees, and `gradient_stops`.
    fill_conic_gradient = 34,
    // Patterns: `rect`, with the pattern in `marks`.
    fill_checker = 35,
    fill_grid_pattern = 36,
    // Per-corner rounded rectangles: `rect`, the radii as for
    // clip_rounded_rect_corners, `color`, and for the stroke `scalar` its
    // width.
    fill_rounded_rect_corners = 37,
    stroke_rounded_rect_corners = 38,
    // Curved paths (Painter::fill_path, Painter::stroke_path): the verbs
    // and points in `marks`.
    fill_path = 39,
    stroke_path = 40,
    // A path clip (Painter::clip_path): the verbs, points and rule in
    // `marks`, and `rect` the path's bounds (empty for an invalid path),
    // which readers that keep clips as rectangles use.
    clip_path = 41,
    // A radial gradient with a spread: as fill_radial_gradient (`rect`,
    // `first` the centre, `second` the radii, `gradient_stops`) with
    // `gradient_spread`.
    fill_radial_gradient_spread = 42,
    // A hatch: `rect`, with the pattern in `marks`.
    fill_hatch = 43,
    // A focal radial gradient: as fill_radial_gradient_spread, with the
    // focus in `scalar` (x) and `secondary_scalar` (y), and the focal
    // radius (PreparedGradientFill::focus_radius; 0 from the focus point)
    // in `tertiary_scalar`.
    fill_focal_radial_gradient = 44,
    // A transform group (Painter::begin_transform): `rect` its bounds in
    // content coordinates; the map's xx and yx in `first`, xy and yy in
    // `second`, dx in `scalar` and dy in `secondary_scalar`.
    begin_transform = 45,
    end_transform = 46,
    // An image region in perspective (Painter::draw_image_projected):
    // `image` and `image_revision`, the source region's origin in `first`
    // and size in `second`, `scalar` its opacity, the four corners in
    // `marks` (`points`, top-left, top-right, bottom-right, bottom-left)
    // and `rect` their bounds.
    draw_image_projected = 47,
};

// The payload of a batched mark or pattern command: the caller's spans,
// copied once when the command is recorded, and the style. Shared read-only
// by every copy of the recording. Only the fields the operation names are
// set:
// - stroke_polyline: `points`, `stroke`;
// - fill_polygon: `points`, `color` on the command, `fill_rule`;
// - fill_band: `points` (upper), `lower_points`, `color` on the command;
// - fill_rects: `rects`, `color` on the command;
// - fill_rects_each: `rects`, `colors`;
// - stroke_segments: `segments`, `stroke`;
// - draw_markers: `points`, `marker`;
// - fill_checker: `checker`; fill_grid_pattern: `grid`; fill_hatch: `hatch`;
// - fill_path: `path_verbs`, `points`, `color` on the command, `fill_rule`;
// - stroke_path: `path_verbs`, `points`, `stroke`;
// - clip_path: `path_verbs`, `points`, `fill_rule`;
// - draw_image_projected: `points`, the four corners.
// A path recorded from a shared path (Painter::fill_shared_path) keeps its
// owner and spans in `shared_path_owner`, `shared_verbs` and
// `shared_points` instead, and `path_verbs` and `points` stay empty: read
// a path through path(), which answers either.
struct DisplayMarks final {
    std::vector<Point> points;
    std::vector<Point> lower_points;
    std::vector<Rect> rects;
    std::vector<Color> colors;
    std::vector<PaintSegment> segments;
    StrokeStyle stroke{};
    MarkerStyle marker{};
    CheckerPattern checker{};
    GridPattern grid{};
    HatchPattern hatch{};
    PolygonFillRule fill_rule{PolygonFillRule::nonzero};
    std::vector<PaintPathVerb> path_verbs;
    std::shared_ptr<const void> shared_path_owner{};
    std::span<const PaintPathVerb> shared_verbs{};
    std::span<const Point> shared_points{};

    // The recorded path, borrowed from these marks (or from the shared
    // path's owner, which they hold).
    [[nodiscard]] PaintPathView path() const& noexcept {
        PaintPathView view{};
        if (shared_path_owner != nullptr) {
            view.verbs = shared_verbs;
            view.points = shared_points;
            return view;
        }
        view.verbs = std::span<const PaintPathVerb>(path_verbs.data(), path_verbs.size());
        view.points = std::span<const Point>(points.data(), points.size());
        return view;
    }
    PaintPathView path() const&& = delete;
};

struct DisplayCommand final {
    DisplayOperation operation{};
    Point first{};
    Point second{};
    Rect rect{};
    Color color{};
    FontSpec font{};
    ImageId image{};
    // The image's revision in the registry when the command was recorded
    // (ImageResourceView::content_hash, which every change of its pixels
    // advances), for an image-bearing command: a command recorded again
    // after the image changed under the same ImageId differs from the old
    // one (same_display_commands), so collect takes its region. Zero when
    // the recorder has no registry.
    std::uint64_t image_revision{};
    std::shared_ptr<LiveSurface> live_surface;
    double scalar{};
    double secondary_scalar{};
    double tertiary_scalar{};
    std::vector<GradientStop> gradient_stops;
    GradientSpreadMode gradient_spread{GradientSpreadMode::pad};
    // A gradient's prepared ramp (Painter::fill_prepared_gradient), its
    // owner and spans; null and empty for a gradient drawn from its stops.
    std::shared_ptr<const void> ramp_owner{};
    std::span<const float> ramp_offsets{};
    std::span<const std::uint32_t> ramp_samples{};
    ImagePatternWrap image_pattern_wrap{ImagePatternWrap::tile};
    ImageSampling image_sampling{ImageSampling::linear};
    std::string text;
    // The reading direction of draw_text_utf8. A turned run replays through
    // Painter::draw_turned_text_utf8, without the retained cache.
    TextOrientation text_orientation{TextOrientation::horizontal};
    // The turn of a rotated run (Painter::draw_rotated_text_utf8), in
    // degrees anticlockwise as seen, or 0. A rotated run replays through
    // draw_rotated_text_utf8, without the retained cache.
    double text_degrees{};
    // Renderer-derived data shared by every replay copy of this recording.
    std::shared_ptr<RetainedDrawCache> retained_cache{};
    // The raster of draw_part_raster, shared read-only with its maker. The
    // command keeps it alive for as long as the recording lives. `first` is
    // its logical origin, `rect` its logical bounds at its own scale (for
    // inspection), and `scalar` its opacity.
    std::shared_ptr<const PartRaster> part_raster{};
    // For a draw_part_raster baked from a material (RecordingPainter::
    // draw_surface_material): that material, as painted, `second` the box's
    // logical size (x the width, y the height) and `secondary_scalar` the
    // raster's outset, the box lying that far inside `first`. Null
    // otherwise.
    std::shared_ptr<const SurfaceMaterial> surface_material{};
    std::shared_ptr<const PreparedTextStorage> prepared_text{};
    // A begin_group's effect (PaintGroup::effect), else null.
    std::shared_ptr<const PaintGroupEffect> group_effect{};
    // The spans and styles of a batched mark or pattern, else null.
    std::shared_ptr<const DisplayMarks> marks{};
    LayoutAuthority prepared_authority{};
};

// A display chunk's commands, and the recording painter's list they are
// recorded into: counted under AllocationSubsystem::display_chunks
// (allocation_statistics.hpp).
using DisplayCommandList = std::vector<DisplayCommand, CountedAllocator<DisplayCommand, AllocationSubsystem::display_chunks>>;

} // namespace gui_forms::detail

#include "paint_list_recording.hpp"

#include "direct_emission.hpp"
#include "paint_list_writer.hpp"

#include "../extent/display_extent.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../text/composite/clip_mask.hpp"
#include "../../types/paint_marks/grid_lines.hpp"
#include "../../types/painter/painter_support.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/types/published_checking/published_checking.hpp"
#include "stxlib/rounding.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <new>
#include <span>
#include <utility>
#include <vector>

// The recorder's half of the paint list (paint_list_recording.hpp).

namespace gui_forms::detail {
namespace {

// How far a text run's glyphs may rise or fall past its measured box, in
// font sizes (as display_commands_extent grows a run's reach).
constexpr double text_rise = 0.5;
// The most device pixels a shaped clip's coverage is built over when the
// list is written; a larger clip leaves its coverage to Generate.
constexpr std::uint64_t maximum_clip_coverage_pixels = 4U * 1024U * 1024U;
// The flattening tolerance of a clip's outline, in device pixels.
constexpr double clip_flattening_tolerance = 0.0625;
// The most flattened points a clip's outline is given.
constexpr std::size_t maximum_clip_points = 1U << 20U;

// `rect` (logical) in the picture's device space.
[[nodiscard]] Rect device_rect(const Rect rect, const double scale) noexcept {
    const Rect scaled{rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
    return scaled;
}

// The rectangle two points span (zero wide or tall when they line up).
[[nodiscard]] Rect span_of(const Point first, const Point second) noexcept {
    const double left = std::fmin(first.x, second.x);
    const double top = std::fmin(first.y, second.y);
    const Rect span{left, top, std::fmax(first.x, second.x) - left, std::fmax(first.y, second.y) - top};
    return span;
}

// The union of two spans, either of which may be zero wide or tall (joined
// treats those as nothing).
[[nodiscard]] Rect joined_spans(const Rect first, const Rect second) noexcept {
    const double left = std::fmin(first.x, second.x);
    const double top = std::fmin(first.y, second.y);
    const double right = std::fmax(first.right(), second.right());
    const double bottom = std::fmax(first.bottom(), second.bottom());
    const Rect both{left, top, right - left, bottom - top};
    return both;
}

[[nodiscard]] bool finite_point(const Point point) noexcept { return std::isfinite(point.x) && std::isfinite(point.y); }

[[nodiscard]] bool whole(const double value) noexcept { return std::isfinite(value) && std::nearbyint(value) == value; }

// Whether every edge of `rect` lies on a device pixel's edge.
[[nodiscard]] bool pixel_aligned(const Rect rect) noexcept {
    return whole(rect.x) && whole(rect.y) && whole(rect.right()) && whole(rect.bottom());
}

// `outer` after `inner`: the map that applies `inner`, then `outer`.
[[nodiscard]] PaintMap then(const PaintMap& outer, const PaintMap& inner) noexcept {
    PaintMap both{};
    both.a = outer.a * inner.a + outer.c * inner.b;
    both.b = outer.b * inner.a + outer.d * inner.b;
    both.c = outer.a * inner.c + outer.c * inner.d;
    both.d = outer.b * inner.c + outer.d * inner.d;
    both.e = outer.a * inner.e + outer.c * inner.f + outer.e;
    both.f = outer.b * inner.e + outer.d * inner.f + outer.f;
    return both;
}

// A transform group's map, as begin_transform recorded it.
[[nodiscard]] PaintTransform recorded_transform(const DisplayCommand& command) noexcept {
    PaintTransform transform{};
    transform.xx = command.first.x;
    transform.yx = command.first.y;
    transform.xy = command.second.x;
    transform.yy = command.second.y;
    transform.dx = command.scalar;
    transform.dy = command.secondary_scalar;
    return transform;
}

[[nodiscard]] PaintMap map_of(const PaintTransform& transform) noexcept {
    return PaintMap{transform.xx, transform.yx, transform.xy, transform.yy, transform.dx, transform.dy};
}

// The per-corner radii a command keeps in `first` and `second`.
[[nodiscard]] PaintCornerRadii recorded_radii(const DisplayCommand& command) noexcept {
    PaintCornerRadii radii{};
    radii.top_left = command.first.x;
    radii.top_right = command.first.y;
    radii.bottom_right = command.second.x;
    radii.bottom_left = command.second.y;
    return radii;
}

[[nodiscard]] PaintCornerRadii uniform_radii(const double radius) noexcept {
    PaintCornerRadii radii{};
    radii.top_left = radius;
    radii.top_right = radius;
    radii.bottom_right = radius;
    radii.bottom_left = radius;
    return radii;
}

[[nodiscard]] bool marks_path_valid(const DisplayCommand& command) noexcept {
    return command.marks != nullptr && valid_paint_path((*command.marks).path());
}

// Whether a drawing command's call has a kind of its own (sub-plans 4 and
// 7; a live surface its live kind). Only a material kept as a call (a part
// raster with a material and no raster, which only a deferring recorder
// makes, and no deferring recorder is finished into a list) has none: the
// walk drops it (drop_kindless).
[[nodiscard]] bool has_kind(const DisplayCommand& command) noexcept {
    switch (command.operation) {
    case DisplayOperation::fill_rect:
    case DisplayOperation::stroke_rect:
    case DisplayOperation::fill_rounded_rect:
    case DisplayOperation::stroke_rounded_rect:
    case DisplayOperation::fill_rounded_rect_corners:
    case DisplayOperation::stroke_rounded_rect_corners:
    case DisplayOperation::draw_line:
    case DisplayOperation::fill_linear_gradient:
    case DisplayOperation::fill_linear_gradient_spread:
    case DisplayOperation::fill_conic_gradient:
    case DisplayOperation::draw_box_shadow:
    case DisplayOperation::draw_inset_box_shadow:
    case DisplayOperation::draw_text_utf8:
    case DisplayOperation::draw_image:
    case DisplayOperation::draw_image_region:
    case DisplayOperation::draw_image_region_sampled:
    case DisplayOperation::draw_part_raster_scaled:
    case DisplayOperation::fill_radial_gradient:
    case DisplayOperation::fill_radial_gradient_spread:
    case DisplayOperation::fill_focal_radial_gradient:
    case DisplayOperation::fill_image_pattern:
    case DisplayOperation::draw_prepared_text: return true;
    // A part raster with no raster and no material draws nothing: mapped,
    // and dropped. With a material and no raster it is a material kept as
    // a call (deferred), which has no kind.
    case DisplayOperation::draw_part_raster: return command.part_raster != nullptr || !command.surface_material;
    case DisplayOperation::fill_checker:
    case DisplayOperation::fill_grid_pattern:
    case DisplayOperation::fill_band:
    case DisplayOperation::stroke_segments:
    case DisplayOperation::draw_markers:
    case DisplayOperation::fill_hatch: return command.marks != nullptr;
    case DisplayOperation::draw_live_surface: return true;
    // A projected image without its four corners draws nothing: dropped.
    case DisplayOperation::draw_image_projected: return command.marks != nullptr;
    // Any length and any colours for a batch of rectangles: the painter
    // draws one fill_rect per rectangle in order (Painter::fill_rects), so
    // items in the same order blend as it does, overlapping ones on later
    // levels of the plan. An invalid path, a polyline of fewer than two
    // points or an empty batch draws nothing: mapped, and dropped.
    case DisplayOperation::fill_path:
    case DisplayOperation::stroke_path:
    case DisplayOperation::fill_polygon:
    case DisplayOperation::stroke_polyline:
    case DisplayOperation::fill_rects:
    case DisplayOperation::fill_rects_each: return command.marks != nullptr;
    // State calls, and calls not listed, have no kind; the walk drops a drawing one (drop_kindless).
    default: return false;
    }
}

// The state a drawing command is drawn in: the map of the transform groups
// around it (content to logical picture coordinates; the identity outside
// any), the translations summed in its content coordinates, and the
// rectangle clips intersected in the picture's logical coordinates.
struct DrawState final {
    PaintMap map{};
    bool transformed{};
    Point offset{};
    bool clipped{};
    Rect clip{};
};

// One level of the walk: a save, or a paint group or transform
// group (which nest like saves, as display_extent's walk has them).
struct WalkLevel final {
    DrawState state{};
    // A scope whose item the writer dropped (bad geometry, counted there),
    // or a transform group whose map is not valid (counted as a dropped
    // call), is open at or around this level: nothing here draws, as the
    // painter draws nothing for it.
    bool dropped{};
    // This level is a paint group with its begin_group item: its
    // end_group item is written when the level ends.
    bool group{};
    // The begin_clip_shape items opened at this level, ended when it ends.
    std::uint32_t clip_shapes{};
};

// A paint group's payload, as replay_display_chunk issues the recorded
// begin_group: an unknown composite is source-over, an invalid effect is
// left out (the painter ignores it), a valid one's reach grows the box.
[[nodiscard]] GroupPayload recorded_group(const DisplayCommand& command) {
    PaintGroup group{};
    group.bounds = command.rect;
    group.opacity = command.scalar;
    const double composite = command.secondary_scalar;
    const bool known = composite >= 0.0 && composite <= static_cast<double>(paint_group_composite_last);
    group.composite = known ? static_cast<PaintGroupComposite>(static_cast<std::uint8_t>(composite))
                            : PaintGroupComposite::source_over;
    group.isolated = command.tertiary_scalar != 0.0;
    group.effect = command.group_effect;
    return paint_group_payload(group);
}

// An open shaped clip: its coverage (null when not built), and whether its
// begin_clip_shape item is written. A clip whose coverage is built is held
// back (`pending`, its placement and payload kept) until the first item
// inside it that is not a clipped-part product, so that a clip holding only
// part rasters (multiplied by its coverage when written) writes no clip
// item at all and Generate opens no clip for them. `refused`: the writer
// refused its item when it was written at last.
struct OpenClip final {
    std::shared_ptr<const ClipShapeCoverage> coverage{};
    bool built{};
    bool pending{};
    bool written{};
    PaintPlacement placement{};
    ClipShapePayload payload{};
};

class RecordedListWalk final {
public:
    RecordedListWalk(const DisplayCommandList& commands, const std::optional<Rect> extent, const double scale,
                     Painter& measurer, PaintListWriter& writer, const PaintList* side,
                     const std::span<const RecordedSplice> splices)
        : commands_(commands), scale_(scale), measurer_(measurer), writer_(writer), side_(side), splices_(splices) {
        picture_box_ = extent ? Rect::intersection(device_rect(*extent, scale_), whole_paint_plane) : whole_paint_plane;
    }
    RecordedListWalk(const RecordedListWalk&) = delete;
    RecordedListWalk& operator=(const RecordedListWalk&) = delete;
    RecordedListWalk(RecordedListWalk&&) = delete;
    RecordedListWalk& operator=(RecordedListWalk&&) = delete;
    ~RecordedListWalk() = default;

    // Writes the list; answers what the walk counted.
    RecordedListCounts run() {
        walk();
        splice(commands_.size());
        // Clips still open at the end (the recorder balances its saves, so
        // none should be) end with the picture.
        end_clip_shapes(static_cast<std::uint32_t>(clips_.size()));
        RecordedListCounts counts{};
        counts.dropped_calls = dropped_calls_;
        return counts;
    }

private:
    // The state a transform group's content starts in: its map after the
    // state at its begin, and its bounds as a clip (a rectangle clip under a
    // map that keeps rectangles, else a clip shape item counted in
    // `clip_shapes`).
    DrawState content_state(const DisplayCommand& command, const DrawState& state, std::uint32_t& clip_shapes) {
        const PaintTransform transform = recorded_transform(command);
        DrawState content = state;
        content.map = then(then(state.map, PaintMap::translation(state.offset.x, state.offset.y)), map_of(transform));
        content.transformed = true;
        content.offset = Point{};
        if (content.map.axis_aligned()) {
            const Rect bounds = content.map.bounds_of(command.rect);
            content.clip = content.clipped ? Rect::intersection(content.clip, bounds) : bounds;
            content.clipped = true;
            return content;
        }
        PaintGeometry geometry{};
        geometry.outline = PaintOutline::rect;
        geometry.rect = command.rect;
        if (begin_clip_item(std::move(geometry), PolygonFillRule::nonzero, content)) {
            ++clip_shapes;
        }
        return content;
    }

    // The walk: the state calls are commands, followed here level by level.
    void walk() {
        levels_.clear();
        levels_.push_back(WalkLevel{});
        for (std::size_t index = 0U; index < commands_.size(); ++index) {
            splice(index);
            const DisplayCommand& command = commands_[index];
            WalkLevel& level = levels_.back();
            switch (command.operation) {
            case DisplayOperation::save: {
                WalkLevel copy = level;
                copy.clip_shapes = 0U;
                levels_.push_back(copy);
                continue;
            }
            case DisplayOperation::restore:
            case DisplayOperation::end_group:
            case DisplayOperation::end_transform:
                // The recorder refuses an end with no begin: none at the
                // top level.
                if (levels_.size() <= 1U) {
                    continue;
                }
                end_clip_shapes(level.clip_shapes);
                if (level.group) {
                    static_cast<void>(writer_.end_group());
                }
                levels_.pop_back();
                continue;
            case DisplayOperation::translate:
                level.state.offset = Point{level.state.offset.x + command.first.x, level.state.offset.y + command.first.y};
                continue;
            case DisplayOperation::clip_rect:
                // Under a map that turns or skews, a clip shape item of the
                // rectangle (held for the rest of the level); else, or in a
                // level with no items, a rectangle clip.
                if (level.dropped) {
                    clip_bounds(command.rect, level.state);
                } else {
                    clip_state_to(command.rect, level.state, level.clip_shapes);
                }
                continue;
            case DisplayOperation::clip_rounded_rect:
            case DisplayOperation::clip_rounded_rect_corners:
            case DisplayOperation::clip_path:
                if (level.dropped) {
                    continue;
                }
                // A path clip with an invalid path clips everything away
                // (Painter::clip_path: an empty rectangle clip) for the
                // rest of its level.
                if (command.operation == DisplayOperation::clip_path && !marks_path_valid(command)) {
                    level.state.clip = Rect{};
                    level.state.clipped = true;
                    continue;
                }
                // A shaped clip holds for the rest of its level. One whose
                // item the writer refuses (bad geometry, counted there)
                // clips by its bounds as a rectangle.
                if (open_clip_shape(command, level.state)) {
                    ++levels_.back().clip_shapes;
                } else {
                    clip_bounds(command.rect, levels_.back().state);
                }
                continue;
            case DisplayOperation::begin_transform:
                // Its content carries the group's map (content_state); a map
                // that is not valid draws nothing, as the painter draws
                // nothing inside it.
                if (!level.dropped && valid_paint_transform(recorded_transform(command))) {
                    WalkLevel inner{};
                    inner.state = content_state(command, level.state, inner.clip_shapes);
                    levels_.push_back(inner);
                    continue;
                }
                open_dropped_level();
                continue;
            case DisplayOperation::begin_group:
                if (!level.dropped) {
                    open_group(command);
                    continue;
                }
                open_dropped_level();
                continue;
            // A drawing command: drawn below with the current level's state.
            default: break;
            }
            if (levels_.back().dropped) {
                continue;
            }
            draw(index, command, levels_.back().state);
        }
    }

    // A paint group: its begin_group item, and a
    // level whose content is clipped to the group's bounds; the level
    // writes the end_group item when it ends. A group the writer drops
    // draws nothing. Outside transform groups, bounds with a fractional
    // device edge are used as they are, antialiased, not snapped: a rect
    // clip shape item (drawn by its outline, generate_paint_item), so the
    // content's edge pixels take the bounds' coverage. On whole pixels, or
    // inside a transform group, the bounds clip as a rectangle
    // (clip_state_to).
    void open_group(const DisplayCommand& command) {
        const DrawState state = levels_.back().state;
        WalkLevel inner{};
        inner.state = state;
        write_pending_clips();
        if (!writer_.begin_group(placement_of(state), recorded_group(command))) {
            inner.dropped = true;
            levels_.push_back(inner);
            return;
        }
        inner.group = true;
        if (!state.transformed && state.map.axis_aligned() && fractional_device_edge(command.rect, state)) {
            PaintGeometry geometry{};
            geometry.outline = PaintOutline::rect;
            geometry.rect = command.rect;
            if (begin_clip_item(std::move(geometry), PolygonFillRule::nonzero, inner.state)) {
                ++inner.clip_shapes;
                levels_.push_back(inner);
                return;
            }
        }
        clip_state_to(command.rect, inner.state, inner.clip_shapes);
        levels_.push_back(inner);
    }

    // Whether `rect` (a command's own coordinates), placed in device space
    // (placement_of), has an edge off whole device pixels.
    [[nodiscard]] bool fractional_device_edge(const Rect rect, const DrawState& state) const noexcept {
        constexpr double tolerance = 1.0e-6;
        const Rect placed = placement_of(state).map.bounds_of(rect);
        const double edges[4] = {placed.x, placed.y, placed.right(), placed.bottom()};
        for (const double edge : edges) {
            if (std::fabs(edge - std::round(edge)) > tolerance) {
                return true;
            }
        }
        return false;
    }

    // A scope that draws nothing (a transform group whose map is not
    // valid, or any scope inside one or inside a scope the writer dropped):
    // a level like the one around it in which nothing draws. The first such
    // scope is counted as a dropped call; its content is not counted again.
    void open_dropped_level() {
        WalkLevel inner = levels_.back();
        inner.clip_shapes = 0U;
        inner.group = false;
        if (!inner.dropped) {
            ++dropped_calls_;
            inner.dropped = true;
        }
        levels_.push_back(inner);
    }

    // `rect` (a command's own coordinates) made a rectangle clip of
    // `state` by its bounds after the state's map.
    static void clip_bounds(const Rect rect, DrawState& state) noexcept {
        const Rect translated{rect.x + state.offset.x, rect.y + state.offset.y, rect.width, rect.height};
        const Rect placed = state.map.bounds_of(translated);
        state.clip = state.clipped ? Rect::intersection(state.clip, placed) : placed;
        state.clipped = true;
    }

    // `rect` (a command's own coordinates) made a clip of `state`: a
    // rectangle clip under a map that keeps rectangles, else a clip shape
    // item counted in `clip_shapes` (or, when the writer drops it, the
    // rectangle's bounds).
    void clip_state_to(const Rect rect, DrawState& state, std::uint32_t& clip_shapes) {
        if (!state.map.axis_aligned()) {
            PaintGeometry geometry{};
            geometry.outline = PaintOutline::rect;
            geometry.rect = rect;
            if (begin_clip_item(std::move(geometry), PolygonFillRule::nonzero, state)) {
                ++clip_shapes;
                return;
            }
        }
        clip_bounds(rect, state);
    }

    // A drawing command: written as items when its call has a kind, else
    // dropped (drop_kindless).
    void draw(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        // Outside a transform group an item's map is the picture's scale and
        // the translation in force, so a painter with no kernel for it can
        // draw it by this call (PaintList::source_command).
        if (!state.transformed) {
            PaintSourceCall call{};
            call.command = static_cast<std::uint32_t>(index);
            // The translation, then the clip in the translated coordinates,
            // as replaying the one call issues them.
            call.offset = state.offset;
            call.clipped = state.clipped;
            if (state.clipped) {
                call.clip = Rect{state.clip.x - state.offset.x, state.clip.y - state.offset.y, state.clip.width,
                                 state.clip.height};
            }
            writer_.set_source_command(call);
        }
        const bool kinded = map_command(index, command, state);
        static_cast<void>(writer_.end_source_command());
        if (!kinded) {
            drop_kindless(command);
        }
    }

    // A call with no kind: a material kept as a call, which only a deferring
    // recorder makes and none is finished into a list (the window's pieces
    // bake or paint their layers; a specification with deferred materials
    // is presented, not finished). Finding one is a defect: under published
    // checking the process ends here; otherwise it draws nothing, counted
    // as a dropped call. Any other call with no kind (an operation outside
    // the enumeration, batched marks with no marks) draws nothing too.
    void drop_kindless(const DisplayCommand& command) {
        const bool kept_material = command.operation == DisplayOperation::draw_part_raster &&
                                   !command.part_raster && command.surface_material;
        if (kept_material && published_checking()) {
            fail_fast("paint_list.material_kept_as_call",
                      "published checking: a recorded list met a material kept as a call (a deferring recorder "
                      "was finished into a list); it would draw nothing");
        }
        ++dropped_calls_;
    }

    // Where an item of a command in `state` is drawn: the picture's scale
    // after the state's map and translation, and its clip in device space.
    [[nodiscard]] PaintPlacement placement_of(const DrawState& state) const noexcept {
        PaintPlacement placement{};
        const PaintMap content = then(state.map, PaintMap::translation(state.offset.x, state.offset.y));
        placement.map = then(PaintMap::scale_translation(scale_, 0.0, 0.0), content);
        if (state.clipped) {
            placement.clip = Rect::intersection(device_rect(state.clip, scale_), whole_paint_plane);
        }
        return placement;
    }

    // `rect` (a command's own coordinates) placed in device space and cut
    // by the clip.
    [[nodiscard]] Rect visible_device_rect(const Rect rect, const DrawState& state) const noexcept {
        const PaintPlacement placement = placement_of(state);
        return Rect::intersection(placement.map.bounds_of(rect), placement.clip);
    }

    // Writes `command` as items when its call has a kind; answers whether it
    // has one (its items written, or none: a call the painter draws nothing
    // for, or items the writer refused for bad geometry, each counted).
    bool map_command(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!has_kind(command)) {
            return false;
        }
        switch (command.operation) {
        case DisplayOperation::fill_rect: return map_fill_rect(command, state);
        case DisplayOperation::fill_rects:
        case DisplayOperation::fill_rects_each: return map_fill_rects(command, state);
        case DisplayOperation::fill_checker: return map_checker(command, state);
        case DisplayOperation::fill_grid_pattern: return map_grid(command, state);
        case DisplayOperation::fill_band: return map_band(command, state);
        case DisplayOperation::stroke_segments: return map_segments(command, state);
        case DisplayOperation::draw_markers: return map_markers(command, state);
        case DisplayOperation::draw_live_surface: return map_live(command, state);
        case DisplayOperation::fill_image_pattern: return map_image_pattern(index, command, state);
        case DisplayOperation::fill_hatch: return map_hatch(index, command, state);
        case DisplayOperation::draw_prepared_text: return map_prepared_text(command, state);
        case DisplayOperation::draw_part_raster:
        case DisplayOperation::draw_part_raster_scaled: return map_part_raster(index, command, state);
        case DisplayOperation::draw_image:
        case DisplayOperation::draw_image_region:
        case DisplayOperation::draw_image_region_sampled:
        case DisplayOperation::draw_image_projected: return map_image(index, command, state);
        case DisplayOperation::draw_text_utf8: return map_text(command, state);
        case DisplayOperation::draw_box_shadow:
        case DisplayOperation::draw_inset_box_shadow: return map_shadow(command, state);
        case DisplayOperation::fill_linear_gradient:
        case DisplayOperation::fill_linear_gradient_spread:
        case DisplayOperation::fill_radial_gradient:
        case DisplayOperation::fill_radial_gradient_spread:
        case DisplayOperation::fill_focal_radial_gradient:
        case DisplayOperation::fill_conic_gradient: return map_gradient(command, state);
        // Every other call with a kind (has_kind) is a shape.
        default: return map_shape(command, state);
        }
    }

    // The fill item of an aligned rectangle: one colour over whole device
    // pixels, written in device space (its map the identity) so that its
    // box is exact. False when `rect` is not aligned there (or a transform
    // group's map is in force).
    bool emit_aligned_fill(const Rect rect, const Color color, const DrawState& state) {
        if (state.transformed) {
            return false;
        }
        const Rect visible = visible_device_rect(rect, state);
        if (visible.empty() || !pixel_aligned(visible) || !valid_paint_rect(visible)) {
            return false;
        }
        PaintPlacement placement{};
        placement.clip = placement_of(state).clip;
        write_pending_clips();
        return writer_.emit_fill(placement, visible, color);
    }

    // A rectangle's shape item: what an unaligned fill becomes.
    bool emit_rect_shape(const Rect rect, const Color color, const DrawState& state) {
        ShapePayload shape{};
        shape.geometry.outline = PaintOutline::rect;
        shape.geometry.rect = rect;
        shape.color = color;
        const Rect bounds{rect.x - 1.0, rect.y - 1.0, rect.width + 2.0, rect.height + 2.0};
        write_pending_clips();
        return writer_.emit_shape(placement_of(state), bounds, std::move(shape));
    }

    // One colour over `rect`: a fill when aligned in device pixels, else a
    // rect shape.
    void emit_rect_fill(const Rect rect, const Color color, const DrawState& state) {
        if (emit_aligned_fill(rect, color, state)) {
            return;
        }
        static_cast<void>(emit_rect_shape(rect, color, state));
    }

    // fill_rect: a fill when aligned in device pixels, else a rect shape.
    bool map_fill_rect(const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || command.rect.empty()) {
            return drop_call();
        }
        if (emit_aligned_fill(command.rect, command.color, state)) {
            return true;
        }
        return mapped(emit_rect_shape(command.rect, command.color, state));
    }

    // A batch of fills, in order: each rectangle a fill or a rect shape (one
    // the writer refuses for bad geometry left out, counted there). The
    // painter skips an empty or non-finite rectangle; so does this.
    bool map_fill_rects(const DisplayCommand& command, const DrawState& state) {
        const DisplayMarks& marks = *command.marks;
        const bool each = command.operation == DisplayOperation::fill_rects_each;
        if (marks.rects.empty() || (each && marks.colors.size() != marks.rects.size())) {
            return drop_call();
        }
        for (std::size_t at = 0U; at < marks.rects.size(); ++at) {
            const Rect rect = marks.rects[at];
            if (!rect.finite() || rect.empty()) {
                continue;
            }
            const Color color = each ? marks.colors[at] : command.color;
            emit_rect_fill(rect, color, state);
        }
        return true;
    }

    // A checkerboard as Painter::fill_checker draws it (SkiaRaster keeps the
    // default): the rectangle in `first`, then each `second` cell cut to
    // the rectangle, row by row; one fill of the two colours' average when
    // the cells are under a unit or more than maximum_checker_cells.
    bool map_checker(const DisplayCommand& command, const DrawState& state) {
        const Rect rect = command.rect;
        const CheckerPattern& pattern = (*command.marks).checker;
        const bool anchored = std::isfinite(pattern.anchor.x) && std::isfinite(pattern.anchor.y);
        if (rect.empty() || !rect.finite() || !std::isfinite(pattern.cell) || pattern.cell <= 0.0 || !anchored) {
            return drop_call();
        }
        const double first_column = std::floor((rect.x - pattern.anchor.x) / pattern.cell);
        const double last_column = std::ceil((rect.right() - pattern.anchor.x) / pattern.cell);
        const double first_row = std::floor((rect.y - pattern.anchor.y) / pattern.cell);
        const double last_row = std::ceil((rect.bottom() - pattern.anchor.y) / pattern.cell);
        const double cells = (last_column - first_column) * (last_row - first_row);
        if (pattern.cell < 1.0 || !std::isfinite(cells) || cells > static_cast<double>(maximum_checker_cells)) {
            emit_rect_fill(rect, interpolate(pattern.first, pattern.second, 0.5), state);
            return true;
        }
        emit_rect_fill(rect, pattern.first, state);
        const std::int64_t column_begin = gui_forms::detail::saturating_cast<std::int64_t>(first_column);
        const std::int64_t column_end = gui_forms::detail::saturating_cast<std::int64_t>(last_column);
        const std::int64_t row_begin = gui_forms::detail::saturating_cast<std::int64_t>(first_row);
        const std::int64_t row_end = gui_forms::detail::saturating_cast<std::int64_t>(last_row);
        for (std::int64_t row = row_begin; row < row_end; ++row) {
            for (std::int64_t column = column_begin; column < column_end; ++column) {
                if ((column + row) % 2 == 0) {
                    continue;
                }
                const Rect cell{pattern.anchor.x + static_cast<double>(column) * pattern.cell,
                                pattern.anchor.y + static_cast<double>(row) * pattern.cell, pattern.cell, pattern.cell};
                const Rect shown = Rect::intersection(cell, rect);
                if (!shown.empty()) {
                    emit_rect_fill(shown, pattern.second, state);
                }
            }
        }
        return true;
    }

    // A grid as Painter::fill_grid_pattern draws it (SkiaRaster keeps the
    // default): under the rectangle as a clip, the minor lines' fills, then
    // the major lines', columns before rows in each pass.
    bool map_grid(const DisplayCommand& command, const DrawState& state) {
        const Rect rect = command.rect;
        const GridPattern& pattern = (*command.marks).grid;
        if (rect.empty() || !rect.finite() || !valid_grid_pattern(pattern)) {
            return drop_call();
        }
        const double half = pattern.line_width * 0.5;
        const GridLineRange columns = grid_line_range(rect.x, rect.right(), pattern.origin.x, pattern.spacing, half);
        const GridLineRange rows = grid_line_range(rect.y, rect.bottom(), pattern.origin.y, pattern.spacing, half);
        DrawState inside = state;
        std::uint32_t clip_shapes = 0U;
        clip_state_to(rect, inside, clip_shapes);
        for (std::int32_t pass = 0; pass < 2; ++pass) {
            const bool majors = pass == 1;
            const Color colour = majors ? pattern.major : pattern.minor;
            for (std::int64_t line = columns.first; line < columns.first + columns.count; ++line) {
                if (grid_line_is_major(line, pattern.major_every) != majors) {
                    continue;
                }
                const double x = pattern.origin.x + static_cast<double>(line) * pattern.spacing;
                emit_rect_fill(Rect{x - half, rect.y, pattern.line_width, rect.height}, colour, inside);
            }
            for (std::int64_t line = rows.first; line < rows.first + rows.count; ++line) {
                if (grid_line_is_major(line, pattern.major_every) != majors) {
                    continue;
                }
                const double y = pattern.origin.y + static_cast<double>(line) * pattern.spacing;
                emit_rect_fill(Rect{rect.x, y - half, rect.width, pattern.line_width}, colour, inside);
            }
        }
        end_clip_shapes(clip_shapes);
        return true;
    }

    // A band as SkiaRaster::fill_band draws it: one path from the first
    // upper point along the upper points, back along the lower points
    // reversed, closed, filled non-zero.
    bool map_band(const DisplayCommand& command, const DrawState& state) {
        const DisplayMarks& marks = *command.marks;
        const std::vector<Point>& upper = marks.points;
        const std::vector<Point>& lower = marks.lower_points;
        if (upper.size() < 2U || upper.size() != lower.size()) {
            return drop_call();
        }
        for (std::size_t at = 0U; at < upper.size(); ++at) {
            if (!finite_point(upper[at]) || !finite_point(lower[at])) {
                return drop_call();
            }
        }
        Rect bounds{};
        if (!reach_or_clip(command, state, bounds)) {
            return drop_call();
        }
        ShapePayload shape{};
        PaintGeometry& geometry = shape.geometry;
        geometry.outline = PaintOutline::path;
        geometry.points.reserve(upper.size() + lower.size());
        geometry.verbs.reserve(upper.size() + lower.size() + 1U);
        geometry.verbs.push_back(PaintPathVerb::move_to);
        geometry.points.push_back(upper[0U]);
        for (std::size_t at = 1U; at < upper.size(); ++at) {
            geometry.verbs.push_back(PaintPathVerb::line_to);
            geometry.points.push_back(upper[at]);
        }
        for (std::size_t at = lower.size(); at > 0U; --at) {
            geometry.verbs.push_back(PaintPathVerb::line_to);
            geometry.points.push_back(lower[at - 1U]);
        }
        geometry.verbs.push_back(PaintPathVerb::close);
        geometry.fill_rule = PolygonFillRule::nonzero;
        geometry.rect = bounds;
        shape.color = command.color;
        write_pending_clips();
        return mapped(writer_.emit_shape(placement_of(state), bounds, std::move(shape)));
    }

    // Segments as SkiaRaster::stroke_segments draws them: one stroked path,
    // a contour of its own for each segment with finite ends (so caps end
    // each and dashes start again on each), in the style without a trim
    // (the call strokes every segment whole).
    bool map_segments(const DisplayCommand& command, const DrawState& state) {
        const DisplayMarks& marks = *command.marks;
        if (!valid_stroke_style(marks.stroke)) {
            return drop_call();
        }
        ShapePayload shape{};
        PaintGeometry& geometry = shape.geometry;
        geometry.outline = PaintOutline::path;
        geometry.points.reserve(marks.segments.size() * 2U);
        geometry.verbs.reserve(marks.segments.size() * 2U);
        Rect ends{};
        bool any = false;
        for (const PaintSegment& segment : marks.segments) {
            if (!finite_point(segment.from) || !finite_point(segment.to)) {
                continue;
            }
            geometry.verbs.push_back(PaintPathVerb::move_to);
            geometry.points.push_back(segment.from);
            geometry.verbs.push_back(PaintPathVerb::line_to);
            geometry.points.push_back(segment.to);
            const Rect span = span_of(segment.from, segment.to);
            ends = any ? joined_spans(ends, span) : span;
            any = true;
        }
        if (!any) {
            return drop_call();
        }
        const double reach = marks.stroke.width * 0.5 + 1.0;
        const Rect bounds{ends.x - reach, ends.y - reach, ends.width + reach + reach, ends.height + reach + reach};
        geometry.rect = bounds;
        shape.stroked = true;
        shape.stroke = marks.stroke;
        shape.stroke.trim = StrokeTrim{};
        shape.color = marks.stroke.color;
        write_pending_clips();
        return mapped(writer_.emit_shape(placement_of(state), bounds, std::move(shape)));
    }

    // Markers as SkiaRaster::draw_markers draws them: each marker with a
    // finite centre, in order, its fill then its edge, so a later marker
    // covers an earlier one whole. A circle is its oval as a path of four
    // quarter arcs; the other filled shapes their outline
    // (marker_outline) as a closed path; the stroked shapes (cross, plus,
    // asterisk) their lines (marker_lines) as one stroked path. A
    // transparent fill or edge, or a zero edge width, writes nothing of
    // that part.
    bool map_markers(const DisplayCommand& command, const DrawState& state) {
        const DisplayMarks& marks = *command.marks;
        const MarkerStyle& style = marks.marker;
        if (marks.points.empty() || !valid_marker_style(style)) {
            return drop_call();
        }
        const bool stroked_shape = style.shape == MarkerShape::cross || style.shape == MarkerShape::plus ||
                                   style.shape == MarkerShape::asterisk;
        const bool draw_fill = !stroked_shape && style.fill.alpha != 0U;
        const bool draw_edge = style.edge.alpha != 0U && style.edge_width > 0.0;
        if (!draw_fill && !draw_edge) {
            return true;
        }
        const double half = style.size * 0.5;
        const double reach = half + style.edge_width + 1.0;
        StrokeStyle edge{};
        edge.color = style.edge;
        edge.width = style.edge_width;
        std::array<Point, maximum_marker_vertices> outline{};
        std::array<PaintSegment, maximum_marker_lines> lines{};
        const PaintPlacement placement = placement_of(state);
        for (const Point& center : marks.points) {
            if (!finite_point(center)) {
                continue;
            }
            const Rect bounds{center.x - reach, center.y - reach, reach + reach, reach + reach};
            PaintGeometry geometry{};
            if (style.shape == MarkerShape::circle) {
                // The circle as the raster's oval path: four quarter arcs
                // clockwise from its right point (SkPathBuilder::addOval).
                // Not a rounded rectangle: the painter snaps a rounded
                // rectangle's stroke ring to whole pixels
                // (stroke_rounded_rect_corners), which moves a marker's
                // edge by up to half a pixel; a path is drawn where it lies,
                // by the painter's default and by the path kernels.
                geometry.outline = PaintOutline::path;
                for (std::size_t quarter = 0U; quarter < 4U; ++quarter) {
                    corner_arc(geometry.verbs, geometry.points, center, half, 90.0 * static_cast<double>(quarter));
                }
                geometry.verbs.push_back(PaintPathVerb::close);
                geometry.fill_rule = PolygonFillRule::nonzero;
                geometry.rect = bounds;
            } else if (stroked_shape) {
                const std::size_t count = marker_lines(style.shape, center, style.size, lines);
                geometry.outline = PaintOutline::path;
                for (std::size_t at = 0U; at < count; ++at) {
                    geometry.verbs.push_back(PaintPathVerb::move_to);
                    geometry.points.push_back(lines[at].from);
                    geometry.verbs.push_back(PaintPathVerb::line_to);
                    geometry.points.push_back(lines[at].to);
                }
                geometry.rect = bounds;
            } else {
                const std::size_t count = marker_outline(style.shape, center, style.size, outline);
                geometry.outline = PaintOutline::path;
                for (std::size_t at = 0U; at < count; ++at) {
                    geometry.verbs.push_back(at == 0U ? PaintPathVerb::move_to : PaintPathVerb::line_to);
                    geometry.points.push_back(outline[at]);
                }
                if (count != 0U) {
                    geometry.verbs.push_back(PaintPathVerb::close);
                }
                geometry.fill_rule = PolygonFillRule::nonzero;
                geometry.rect = bounds;
            }
            if (geometry.outline == PaintOutline::path && geometry.points.empty()) {
                continue;
            }
            if (draw_fill) {
                ShapePayload fill{};
                fill.geometry = geometry;
                fill.color = style.fill;
                write_pending_clips();
                static_cast<void>(writer_.emit_shape(placement, bounds, std::move(fill)));
            }
            if (draw_edge) {
                ShapePayload stroke{};
                stroke.geometry = std::move(geometry);
                stroke.stroked = true;
                stroke.stroke = edge;
                stroke.color = style.edge;
                write_pending_clips();
                static_cast<void>(writer_.emit_shape(placement, bounds, std::move(stroke)));
            }
        }
        return true;
    }

    // A live surface: its live item (the surface, its destination and
    // opacity), whose newest frame the painter draws where the batch
    // reaches it and whose cover is asked at Gather. A call with no
    // surface draws nothing (SkiaRaster::draw_live_surface).
    bool map_live(const DisplayCommand& command, const DrawState& state) {
        if (!command.live_surface) {
            return drop_call();
        }
        LivePayload live{};
        live.surface = command.live_surface;
        live.destination = command.rect;
        live.opacity = command.scalar;
        write_pending_clips();
        return mapped(writer_.emit_live(placement_of(state), std::move(live)));
    }

    // An image pattern: tiled pixels of the image, the first tile's
    // top-left at the destination's, each tile its logical size showing
    // the image's source pixels, wrapped as the call says
    // (Painter::fill_image_pattern, which Generate's default calls).
    bool map_image_pattern(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || !std::isfinite(command.scalar)) {
            return drop_call();
        }
        PixelsPayload pixels{};
        pixels.source = PixelSource::image;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.image = command.image;
        pixels.image_revision = command.image_revision;
        pixels.tiled = true;
        pixels.tile_size = Size{command.second.x, command.second.y};
        pixels.source_pixel_size = Size{command.first.x, command.first.y};
        pixels.wrap = command.image_pattern_wrap;
        pixels.command = static_cast<std::uint32_t>(index);
        write_pending_clips();
        return mapped(writer_.emit_pixels(placement_of(state), std::move(pixels), false));
    }

    // A hatch: tiled pixels from the hatch pattern (an 8 by 8 tile of fore
    // and back squares the painter repeats with nearest sampling,
    // Painter::fill_hatch). Solid when both colours are; the writer draws
    // it at full opacity (its colours carry its alpha).
    bool map_hatch(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (command.rect.empty() || !command.rect.finite()) {
            return drop_call();
        }
        const HatchPattern& pattern = (*command.marks).hatch;
        PixelsPayload pixels{};
        pixels.source = PixelSource::hatch;
        pixels.destination = command.rect;
        pixels.tiled = true;
        pixels.hatch = pattern;
        pixels.command = static_cast<std::uint32_t>(index);
        const bool solid = pattern.fore.alpha == 255U && pattern.back.alpha == 255U;
        write_pending_clips();
        return mapped(writer_.emit_pixels(placement_of(state), std::move(pixels), solid));
    }

    // Prepared text: glyphs with its prepared layout, drawn from the
    // baseline origin in its colour (Painter::draw_prepared_text, against
    // the layout's own authority, which the recorder checked when it
    // recorded the call). Its reach is not followed: its box is the clip in
    // force within the picture's extent (reach_or_clip).
    bool map_prepared_text(const DisplayCommand& command, const DrawState& state) {
        if (!command.prepared_text) {
            return drop_call();
        }
        Rect bounds{};
        if (!reach_or_clip(command, state, bounds)) {
            return drop_call();
        }
        GlyphsPayload glyphs{};
        glyphs.origin = command.first;
        glyphs.rect = bounds;
        glyphs.color = command.color;
        glyphs.prepared = command.prepared_text;
        write_pending_clips();
        return mapped(writer_.emit_glyphs(placement_of(state), bounds, std::move(glyphs)));
    }

    // Part rasters, plain or scaled, and materials baked to a raster.
    bool map_part_raster(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.part_raster) {
            return drop_call();
        }
        if (!command.rect.finite() || !std::isfinite(command.scalar)) {
            return drop_call();
        }
        PixelsPayload pixels{};
        pixels.source = command.surface_material ? PixelSource::material : PixelSource::part_raster;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.part_raster = command.part_raster;
        // As replay draws the call: in place, or stretched.
        pixels.in_place = command.operation == DisplayOperation::draw_part_raster;
        pixels.material = command.surface_material;
        if (command.surface_material) {
            // A baked material: its box lies `outset` inside the raster
            // (replay_display_chunk's draw_baked_surface_material).
            const double outset = command.secondary_scalar;
            if (!std::isfinite(outset)) {
                return drop_call();
            }
            pixels.material_box =
                Rect{command.first.x + outset, command.first.y + outset, command.second.x, command.second.y};
            pixels.material_outset = outset;
        }
        pixels.command = static_cast<std::uint32_t>(index);
        pixels.retained = command.retained_cache;
        const bool solid = (*command.part_raster).opaque();
        const PaintPlacement placement = placement_of(state);
        if (write_clipped_part(pixels, placement, state)) {
            return true;
        }
        write_pending_clips();
        return mapped(writer_.emit_pixels(placement, std::move(pixels), solid));
    }

    // Images, whole or a region, at their sampling.
    bool map_image(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || !std::isfinite(command.scalar)) {
            return drop_call();
        }
        PixelsPayload pixels{};
        pixels.source = PixelSource::image;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.image = command.image;
        pixels.image_revision = command.image_revision;
        pixels.command = static_cast<std::uint32_t>(index);
        if (command.operation != DisplayOperation::draw_image) {
            pixels.source_region = Rect{command.first.x, command.first.y, command.second.x, command.second.y};
            if (!valid_paint_rect(pixels.source_region)) {
                return drop_call();
            }
        }
        if (command.operation == DisplayOperation::draw_image_region_sampled) {
            pixels.sampling = command.image_sampling;
        }
        // A projected image keeps its corners; its region is never empty,
        // so the frame kernel leaves it to the painter (draw_own).
        if (command.operation == DisplayOperation::draw_image_projected) {
            if (!command.marks || (*command.marks).points.size() != 4U) {
                return drop_call();
            }
            const std::vector<Point>& points = (*command.marks).points;
            pixels.projected = true;
            pixels.corners = PaintQuad{points[0], points[1], points[2], points[3]};
            if (!valid_paint_quad(pixels.corners)) {
                return drop_call();
            }
        }
        write_pending_clips();
        return mapped(writer_.emit_pixels(placement_of(state), std::move(pixels), false));
    }

    // Text as glyphs, turned or rotated included. Kept text (a level run
    // with its renderer cache, under a map that scales both axes alike with
    // no rotation or skew) carries the cache, whose coverage Generate's
    // glyph kernel blends.
    bool map_text(const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!reach_or_clip(command, state, bounds)) {
            return drop_call();
        }
        const bool uniform = state.map.axis_aligned() && state.map.a > 0.0 && state.map.a == state.map.d;
        const bool kept = command.retained_cache != nullptr && command.text_degrees == 0.0 &&
                          command.text_orientation == TextOrientation::horizontal && uniform;
        GlyphsPayload glyphs{};
        glyphs.origin = command.first;
        glyphs.rect = bounds;
        glyphs.text = command.text;
        glyphs.font = command.font;
        glyphs.color = command.color;
        glyphs.orientation = command.text_orientation;
        glyphs.degrees = command.text_degrees;
        if (kept) {
            glyphs.retained = command.retained_cache;
        }
        write_pending_clips();
        return mapped(writer_.emit_glyphs(placement_of(state), bounds, std::move(glyphs)));
    }

    // Box shadows, outer and inset, as shadows: the keeper keeps a blurred
    // one's coverage when the list is written (paint_keep_policy.hpp).
    bool map_shadow(const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!reach_or_clip(command, state, bounds)) {
            return drop_call();
        }
        ShadowPayload shadow{};
        shadow.rect = command.rect;
        shadow.radii = uniform_radii(command.scalar);
        shadow.offset = command.first;
        shadow.blur = command.secondary_scalar;
        shadow.spread = command.tertiary_scalar;
        shadow.color = command.color;
        shadow.inset = command.operation == DisplayOperation::draw_inset_box_shadow;
        write_pending_clips();
        return mapped(writer_.emit_shadow(placement_of(state), bounds, std::move(shadow)));
    }

    // Gradients: linear (padded or spread), radial and focal with their
    // ellipse's radii, and conic, kept or not (a kept gradient's cache is
    // the painter's own).
    bool map_gradient(const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite()) {
            return drop_call();
        }
        GradientPayload gradient{};
        gradient.geometry.outline = PaintOutline::rect;
        gradient.geometry.rect = command.rect;
        gradient.stops.assign(command.gradient_stops.begin(), command.gradient_stops.end());
        gradient.spread = command.gradient_spread;
        gradient.start = command.first;
        switch (command.operation) {
        case DisplayOperation::fill_linear_gradient:
            gradient.spread = GradientSpreadMode::pad;
            [[fallthrough]];
        case DisplayOperation::fill_linear_gradient_spread:
            gradient.gradient = PaintGradientKind::linear;
            gradient.end = command.second;
            break;
        case DisplayOperation::fill_radial_gradient:
            gradient.spread = GradientSpreadMode::pad;
            [[fallthrough]];
        case DisplayOperation::fill_radial_gradient_spread:
            gradient.gradient = PaintGradientKind::radial;
            gradient.radius = command.second.x;
            gradient.radii = Size{command.second.x, command.second.y};
            break;
        case DisplayOperation::fill_focal_radial_gradient:
            gradient.gradient = PaintGradientKind::focal;
            gradient.radius = command.second.x;
            gradient.radii = Size{command.second.x, command.second.y};
            gradient.end = Point{command.scalar, command.secondary_scalar};
            gradient.focal_radius = command.tertiary_scalar;
            break;
        // map_command sends only gradients here; the one left is fill_conic_gradient.
        default:
            gradient.gradient = PaintGradientKind::conic;
            gradient.spread = GradientSpreadMode::pad;
            gradient.radius = command.scalar;
            break;
        }
        write_pending_clips();
        if (command.ramp_owner != nullptr) {
            gradient.prepared_owner = command.ramp_owner;
            gradient.prepared_offsets = command.ramp_offsets;
            gradient.prepared_samples = command.ramp_samples;
            return mapped(writer_.emit_prepared_gradient(placement_of(state), command.rect, std::move(gradient)));
        }
        return mapped(writer_.emit_gradient(placement_of(state), command.rect, std::move(gradient)));
    }

    // Shapes: strokes of rectangles, rounded rectangles (one radius or per
    // corner, filled or stroked), lines, paths, polygons and polylines.
    bool map_shape(const DisplayCommand& command, const DrawState& state) {
        if (degenerate_shape(command)) {
            return drop_call();
        }
        Rect bounds{};
        if (!reach_or_clip(command, state, bounds)) {
            return drop_call();
        }
        ShapePayload shape{};
        PaintGeometry& geometry = shape.geometry;
        geometry.rect = command.rect;
        shape.color = command.color;
        shape.stroke.color = command.color;
        switch (command.operation) {
        case DisplayOperation::stroke_rect:
            geometry.outline = PaintOutline::rect;
            shape.stroked = true;
            shape.stroke.width = command.scalar;
            break;
        case DisplayOperation::fill_rounded_rect:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = uniform_radii(command.scalar);
            break;
        case DisplayOperation::stroke_rounded_rect:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = uniform_radii(command.scalar);
            shape.stroked = true;
            shape.stroke.width = command.secondary_scalar;
            break;
        case DisplayOperation::fill_rounded_rect_corners:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = recorded_radii(command);
            break;
        case DisplayOperation::stroke_rounded_rect_corners:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = recorded_radii(command);
            shape.stroked = true;
            shape.stroke.width = command.scalar;
            break;
        case DisplayOperation::draw_line:
            geometry.outline = PaintOutline::line;
            geometry.from = command.first;
            geometry.to = command.second;
            geometry.rect = bounds;
            shape.stroked = true;
            shape.stroke.width = command.scalar;
            break;
        case DisplayOperation::fill_path:
        case DisplayOperation::stroke_path: {
            const DisplayMarks& marks = *command.marks;
            geometry.outline = PaintOutline::path;
            share_path(marks, geometry);
            geometry.fill_rule = marks.fill_rule;
            geometry.rect = paint_path_bounds(marks.path());
            if (command.operation == DisplayOperation::stroke_path) {
                shape.stroked = true;
                shape.stroke = marks.stroke;
            }
            break;
        }
        case DisplayOperation::fill_polygon:
        case DisplayOperation::stroke_polyline: {
            const DisplayMarks& marks = *command.marks;
            const bool closed = command.operation == DisplayOperation::fill_polygon;
            geometry.outline = PaintOutline::path;
            geometry.points = marks.points;
            geometry.verbs.assign(marks.points.size(), PaintPathVerb::line_to);
            geometry.verbs.front() = PaintPathVerb::move_to;
            if (closed) {
                geometry.verbs.push_back(PaintPathVerb::close);
            }
            geometry.fill_rule = marks.fill_rule;
            geometry.rect = bounds;
            if (!closed) {
                shape.stroked = true;
                shape.stroke = marks.stroke;
            }
            break;
        }
        // map_command sends only shapes here; any other call has no shape geometry.
        default: return false;
        }
        write_pending_clips();
        return mapped(writer_.emit_shape(placement_of(state), bounds, std::move(shape)));
    }

    // A path or polyline call the painter draws nothing for: an invalid
    // path, or fewer than two points.
    [[nodiscard]] static bool degenerate_shape(const DisplayCommand& command) noexcept {
        switch (command.operation) {
        case DisplayOperation::fill_path:
        case DisplayOperation::stroke_path: return !marks_path_valid(command);
        case DisplayOperation::fill_polygon:
        case DisplayOperation::stroke_polyline: return (*command.marks).points.size() < 2U;
        // The rectangle and line shapes have no degenerate geometry to drop here.
        default: return false;
        }
    }

    // A call the painter draws nothing for (refused input): no item, no
    // range, counted (RecordedListCounts::dropped_calls). Answers that the
    // call was mapped.
    bool drop_call() noexcept {
        ++dropped_calls_;
        return true;
    }

    // A shaped clip: a begin_clip_shape item, its
    // coverage built now, ended with its level. False when no item was
    // written (a non-finite rectangle, or one the writer refused).
    bool open_clip_shape(const DisplayCommand& command, const DrawState& state) {
        PaintGeometry geometry{};
        geometry.rect = command.rect;
        PolygonFillRule rule = PolygonFillRule::nonzero;
        switch (command.operation) {
        case DisplayOperation::clip_rounded_rect:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = uniform_radii(command.scalar);
            break;
        case DisplayOperation::clip_rounded_rect_corners:
            geometry.outline = PaintOutline::rounded_rect;
            geometry.radii = recorded_radii(command);
            break;
        // The other shaped clip is a path (clip_path).
        default: {
            if (!marks_path_valid(command)) {
                return false;
            }
            const DisplayMarks& marks = *command.marks;
            geometry.outline = PaintOutline::path;
            share_path(marks, geometry);
            geometry.fill_rule = marks.fill_rule;
            rule = marks.fill_rule;
            break;
        }
        }
        if (!command.rect.finite()) {
            return false;
        }
        return begin_clip_item(std::move(geometry), rule, state);
    }

    // A recorded path into `geometry`: a shared path's owner and spans as
    // they are (no copy, one path for every instance and present), else a
    // copy of the recorded verbs and points.
    static void share_path(const DisplayMarks& marks, PaintGeometry& geometry) {
        if (marks.shared_path_owner != nullptr) {
            geometry.shared_owner = marks.shared_path_owner;
            geometry.shared_verbs = marks.shared_verbs;
            geometry.shared_points = marks.shared_points;
            return;
        }
        geometry.verbs = marks.path_verbs;
        geometry.points = marks.points;
    }

    // Writes a begin_clip_shape item for `geometry` in `state` and opens it.
    // A clip with its coverage built is held back (OpenClip::pending): its
    // item is written by write_pending_clips before the first item inside
    // it that needs it.
    bool begin_clip_item(PaintGeometry geometry, const PolygonFillRule rule, const DrawState& state) {
        const PaintPlacement placement = placement_of(state);
        OpenClip open{};
        open.coverage = build_coverage(geometry, rule, placement);
        open.built = open.coverage != nullptr;
        ClipShapePayload clip{};
        clip.geometry = std::move(geometry);
        clip.coverage = open.coverage;
        if (open.built) {
            open.pending = true;
            open.placement = placement;
            open.payload = std::move(clip);
            clips_.push_back(std::move(open));
            return true;
        }
        write_pending_clips();
        if (!writer_.begin_clip_shape(placement, std::move(clip))) {
            return false;
        }
        open.written = true;
        clips_.push_back(std::move(open));
        return true;
    }

    // Writes the begin_clip_shape items held back, outermost first: an item
    // that is not a clipped-part product is about to be written inside
    // them.
    void write_pending_clips() {
        for (OpenClip& open : clips_) {
            if (!open.pending) {
                continue;
            }
            open.pending = false;
            open.written = writer_.begin_clip_shape(open.placement, std::move(open.payload));
        }
    }

    // Ends the innermost `count` clips, writing the end item of each whose
    // begin was written.
    void end_clip_shapes(const std::uint32_t count) {
        for (std::uint32_t at = 0U; at < count && !clips_.empty(); ++at) {
            if (clips_.back().written) {
                static_cast<void>(writer_.end_clip_shape());
            }
            clips_.pop_back();
        }
    }

    // The clipped-part product (kept clips): a part raster drawn in place,
    // one raster pixel per device pixel, inside shaped clips whose coverage
    // is built and none of whose items is written yet, written as its
    // pixels multiplied by the innermost coverage (which holds the
    // enclosing clips' already), cut to that coverage's box, as one blit
    // with no clip. Placed as Generate places an in-place raster (its first
    // pixel on the device pixel nearest its destination's top-left, the
    // frame kernel's nearest_device_pixel). False, with nothing written,
    // where it does not apply: the item is then written as it was, its
    // clips written first.
    bool write_clipped_part(const PixelsPayload& pixels, const PaintPlacement& placement, const DrawState& state) {
        if (clips_.empty() || state.transformed || !pixels.in_place || pixels.material ||
            pixels.source != PixelSource::part_raster || !pixels.source_region.empty() || !pixels.part_raster) {
            return false;
        }
        for (const OpenClip& open : clips_) {
            if (!open.pending || !open.built) {
                return false;
            }
        }
        const PaintMap& map = placement.map;
        // A sliced raster's pixels, assembled for the product alone.
        const PartRasterPixels leased = (*pixels.part_raster).lease();
        if (leased.raster == nullptr) {
            return false;
        }
        const PartRaster& raster = *leased.raster;
        const double scale = raster.scale().value;
        if (!map.axis_aligned() || !map.finite() || std::fabs(map.a - scale) > 1.0e-9 ||
            std::fabs(map.d - scale) > 1.0e-9) {
            return false;
        }
        const ClipShapeCoverage& coverage = *clips_.back().coverage;
        if (coverage.alpha.size() != static_cast<std::size_t>(coverage.width) * coverage.height) {
            return false;
        }
        const float left_float = static_cast<float>(pixels.destination.x) * static_cast<float>(map.a) +
                                 static_cast<float>(map.e);
        const float top_float = static_cast<float>(pixels.destination.y) * static_cast<float>(map.d) +
                                static_cast<float>(map.f);
        if (!std::isfinite(left_float) || !std::isfinite(top_float)) {
            return false;
        }
        const std::int64_t raster_left = stxlib::round_to_i64_saturated(static_cast<double>(left_float));
        const std::int64_t raster_top = stxlib::round_to_i64_saturated(static_cast<double>(top_float));
        const DeviceExtent extent = raster.extent();
        // The raster's pixels within the coverage's box; outside it the
        // clip shows nothing.
        const std::int64_t left = std::max(raster_left, coverage.left);
        const std::int64_t top = std::max(raster_top, coverage.top);
        const std::int64_t right = std::min(raster_left + static_cast<std::int64_t>(extent.width),
                                            coverage.left + static_cast<std::int64_t>(coverage.width));
        const std::int64_t bottom = std::min(raster_top + static_cast<std::int64_t>(extent.height),
                                             coverage.top + static_cast<std::int64_t>(coverage.height));
        if (left >= right || top >= bottom) {
            return mapped(true);
        }
        const DeviceExtent cut{static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top)};
        std::shared_ptr<PartRaster> product = PartRaster::create(cut, DeviceScale{1.0});
        if (!product) {
            return false;
        }
        {
            const PartRasterView view = (*product).view();
            // The coverage, the source and the product as values: the byte
            // stores may alias the coverage object and the raster, so read
            // through them every pixel would load the coverage's storage,
            // its box and the row bytes again.
            const std::uint8_t* const alpha_at = coverage.alpha.data();
            const std::int64_t coverage_left = coverage.left;
            const std::int64_t coverage_top = coverage.top;
            const std::size_t coverage_width = coverage.width;
            const std::size_t source_row_bytes = raster.row_bytes();
            const BorrowedSpan<std::uint8_t> source_bytes = raster.pixels();
            std::uint8_t* const product_pixels = view.pixels.data();
            const std::size_t product_row_bytes = view.row_bytes;
            for (std::int64_t row = top; row < bottom; ++row) {
                const std::size_t from_row = static_cast<std::size_t>(row - raster_top) * source_row_bytes;
                const std::size_t cover_row = static_cast<std::size_t>(row - coverage_top) * coverage_width;
                const std::size_t to_row = static_cast<std::size_t>(row - top) * product_row_bytes;
                for (std::int64_t column = left; column < right; ++column) {
                    const std::uint32_t alpha = alpha_at[cover_row + static_cast<std::size_t>(column - coverage_left)];
                    const std::size_t from = from_row + static_cast<std::size_t>(column - raster_left) * 4U;
                    const std::size_t to = to_row + static_cast<std::size_t>(column - left) * 4U;
                    for (std::size_t channel = 0U; channel < 4U; ++channel) {
                        const std::uint32_t value = source_bytes[from + channel];
                        product_pixels[to + channel] = static_cast<std::uint8_t>((value * alpha + 127U) / 255U);
                    }
                }
            }
        }
        (*product).record_opacity();
        const Rect device_bounds{static_cast<double>(left), static_cast<double>(top), static_cast<double>(cut.width),
                                 static_cast<double>(cut.height)};
        return mapped(writer_.emit_clipped_pixels(placement, std::move(product), device_bounds, pixels.opacity));
    }

    // The outline of `geometry` as a path, in its own coordinates.
    void outline_path(const PaintGeometry& geometry, std::vector<PaintPathVerb>& verbs,
                      std::vector<Point>& points) const {
        verbs.clear();
        points.clear();
        if (geometry.outline == PaintOutline::path) {
            const PaintPathView path = geometry.path();
            verbs.assign(path.verbs.begin(), path.verbs.end());
            points.assign(path.points.begin(), path.points.end());
            return;
        }
        const Rect rect = geometry.rect;
        const double half = std::fmin(rect.width, rect.height) * 0.5;
        const PaintCornerRadii radii = geometry.outline == PaintOutline::rounded_rect ? geometry.radii
                                                                                       : PaintCornerRadii{};
        const double top_left = geometry_radius(radii.top_left, half);
        const double top_right = geometry_radius(radii.top_right, half);
        const double bottom_right = geometry_radius(radii.bottom_right, half);
        const double bottom_left = geometry_radius(radii.bottom_left, half);
        const double right = rect.right();
        const double bottom = rect.bottom();
        verbs.push_back(PaintPathVerb::move_to);
        points.push_back(Point{rect.x + top_left, rect.y});
        verbs.push_back(PaintPathVerb::line_to);
        points.push_back(Point{right - top_right, rect.y});
        corner_arc(verbs, points, Point{right - top_right, rect.y + top_right}, top_right, -90.0);
        verbs.push_back(PaintPathVerb::line_to);
        points.push_back(Point{right, bottom - bottom_right});
        corner_arc(verbs, points, Point{right - bottom_right, bottom - bottom_right}, bottom_right, 0.0);
        verbs.push_back(PaintPathVerb::line_to);
        points.push_back(Point{rect.x + bottom_left, bottom});
        corner_arc(verbs, points, Point{rect.x + bottom_left, bottom - bottom_left}, bottom_left, 90.0);
        verbs.push_back(PaintPathVerb::line_to);
        points.push_back(Point{rect.x, rect.y + top_left});
        corner_arc(verbs, points, Point{rect.x + top_left, rect.y + top_left}, top_left, 180.0);
        verbs.push_back(PaintPathVerb::close);
    }

    // A quarter turn of a rounded corner, clockwise from `start` degrees:
    // an arc's three slots, its centre, its radii, its start and sweep in
    // degrees clockwise from +x (paint_path.hpp). None for a square corner.
    static void corner_arc(std::vector<PaintPathVerb>& verbs, std::vector<Point>& points, const Point centre,
                           const double radius, const double start) {
        if (radius <= 0.0) {
            return;
        }
        verbs.push_back(PaintPathVerb::arc_to);
        points.push_back(centre);
        points.push_back(Point{radius, radius});
        points.push_back(Point{start, 90.0});
    }

    // A corner's radius held to half the rectangle's shorter side.
    [[nodiscard]] static double geometry_radius(const double radius, const double half) noexcept {
        if (!std::isfinite(radius) || radius <= 0.0) {
            return 0.0;
        }
        return std::fmin(radius, std::fmax(half, 0.0));
    }

    // The coverage of `geometry` under `placement` in device pixels, cut to
    // its clip and multiplied by the innermost open clip's: null when it is
    // larger than maximum_clip_coverage_pixels, beyond the rasterizer's
    // range, or under a clip whose coverage was not built.
    [[nodiscard]] std::shared_ptr<const ClipShapeCoverage> build_coverage(const PaintGeometry& geometry,
                                                                         const PolygonFillRule rule,
                                                                         const PaintPlacement& placement) {
        if (!clips_.empty() && !clips_.back().built) {
            return nullptr;
        }
        try {
            outline_path(geometry, path_verbs_, path_points_);
            PaintPathView view{};
            view.verbs = std::span<const PaintPathVerb>(path_verbs_.data(), path_verbs_.size());
            view.points = std::span<const Point>(path_points_.data(), path_points_.size());
            if (!valid_paint_path(view)) {
                return nullptr;
            }
            const PaintMap& map = placement.map;
            const double stretch = std::fmax(stxlib::math::hypot(map.a, map.b), stxlib::math::hypot(map.c, map.d));
            if (!std::isfinite(stretch) || stretch <= 0.0) {
                return nullptr;
            }
            const double tolerance = clip_flattening_tolerance / stretch;
            FlattenedPath flat{};
            std::size_t capacity = 1024U;
            for (;;) {
                flat_points_.resize(capacity);
                flat_contours_.resize(std::max<std::size_t>(capacity / 4U, 16U));
                flat = flatten_paint_path(view, tolerance, std::span<Point>(flat_points_.data(), flat_points_.size()),
                                          std::span<FlattenedContour>(flat_contours_.data(), flat_contours_.size()));
                if (!flat.truncated) {
                    break;
                }
                if (capacity >= maximum_clip_points) {
                    return nullptr;
                }
                capacity *= 4U;
            }
            if (flat.point_count == 0U) {
                return nullptr;
            }
            Point low = map.apply(flat_points_[0U]);
            Point high = low;
            for (std::size_t at = 0U; at < flat.point_count; ++at) {
                const Point device = map.apply(flat_points_[at]);
                flat_points_[at] = device;
                low = Point{std::fmin(low.x, device.x), std::fmin(low.y, device.y)};
                high = Point{std::fmax(high.x, device.x), std::fmax(high.y, device.y)};
            }
            const Rect cut = Rect::intersection(Rect{low.x, low.y, high.x - low.x, high.y - low.y}, placement.clip);
            std::shared_ptr<ClipShapeCoverage> made = make_library_shared<ClipShapeCoverage>();
            ClipShapeCoverage& coverage = *made;
            if (!cut.empty()) {
                const double left = std::floor(cut.x);
                const double top = std::floor(cut.y);
                const double width = std::ceil(cut.right()) - left;
                const double height = std::ceil(cut.bottom()) - top;
                if (width > static_cast<double>(maximum_clip_mask_extent) ||
                    height > static_cast<double>(maximum_clip_mask_extent) ||
                    width * height > static_cast<double>(maximum_clip_coverage_pixels)) {
                    return nullptr;
                }
                coverage.left = gui_forms::detail::saturating_cast<std::int64_t>(left);
                coverage.top = gui_forms::detail::saturating_cast<std::int64_t>(top);
                coverage.width = gui_forms::detail::saturating_cast<std::uint32_t>(width);
                coverage.height = gui_forms::detail::saturating_cast<std::uint32_t>(height);
                coverage.coverage.assign(static_cast<std::size_t>(coverage.width) * coverage.height, 0U);
                const ClipMaskBounds bounds{coverage.left, coverage.top, coverage.width, coverage.height};
                const ClipMaskStatus status = rasterize_clip_mask(
                    std::span<const Point>(flat_points_.data(), flat.point_count),
                    std::span<const FlattenedContour>(flat_contours_.data(), flat.contour_count), rule, bounds,
                    mask_workspace_, std::span<std::uint16_t>(coverage.coverage.data(), coverage.coverage.size()));
                if (status != ClipMaskStatus::success) {
                    return nullptr;
                }
                if (!clips_.empty()) {
                    const ClipShapeCoverage& enclosing = *clips_.back().coverage;
                    const ClipMaskBounds outer{enclosing.left, enclosing.top, enclosing.width, enclosing.height};
                    const bool multiplied = intersect_clip_mask(
                        outer, std::span<const std::uint16_t>(enclosing.coverage.data(), enclosing.coverage.size()),
                        bounds, std::span<std::uint16_t>(coverage.coverage.data(), coverage.coverage.size()));
                    if (!multiplied) {
                        return nullptr;
                    }
                }
                coverage.alpha.resize(coverage.coverage.size());
                // Both vectors' storage and the count as values: the byte
                // stores may alias the coverage object, so through it every
                // entry would load them again.
                const std::uint16_t* const covered_at = coverage.coverage.data();
                std::uint8_t* const alpha_at = coverage.alpha.data();
                const std::size_t cells = coverage.coverage.size();
                for (std::size_t at = 0U; at < cells; ++at) {
                    const std::uint32_t covered = covered_at[at];
                    alpha_at[at] = static_cast<std::uint8_t>((covered * 255U + 128U) >> 8U);
                }
            }
            return made;
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }

    // What a command's item can touch, in its own coordinates: its reach,
    // a text run's grown by how far glyphs rise and fall. False when the
    // reach is not known.
    [[nodiscard]] bool item_bounds(const DisplayCommand& command, Rect& bounds) noexcept {
        try {
            bool known = true;
            Rect reach = display_command_reach(command, measurer_, known);
            if (!known || !reach.finite()) {
                return false;
            }
            if (command.operation == DisplayOperation::draw_text_utf8 && !reach.empty()) {
                const double rise = command.font.size * text_rise;
                reach = Rect{reach.x - rise, reach.y - rise, reach.width + rise + rise, reach.height + rise + rise};
            }
            bounds = reach;
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    // A single item's emission, written or refused for bad geometry
    // (counted by the writer, PaintList::dropped): a refused call draws
    // nothing, as the writer's rule is for every item. Answers that the
    // call was mapped either way.
    [[nodiscard]] static bool mapped(const bool written) noexcept {
        static_cast<void>(written);
        return true;
    }

    // What a command's item can touch (item_bounds), or, where its reach is
    // not known (a text measure that fails), the clip in force within the
    // picture's extent, taken back to the command's own coordinates. False
    // only when the state's map cannot be inverted.
    [[nodiscard]] bool reach_or_clip(const DisplayCommand& command, const DrawState& state, Rect& bounds) {
        if (item_bounds(command, bounds)) {
            return true;
        }
        const PaintPlacement placement = placement_of(state);
        const Rect device = Rect::intersection(placement.clip, picture_box_);
        const PaintMap& map = placement.map;
        const double determinant = map.a * map.d - map.b * map.c;
        if (!std::isfinite(determinant) || determinant == 0.0) {
            return false;
        }
        PaintMap inverse{};
        inverse.a = map.d / determinant;
        inverse.b = -map.b / determinant;
        inverse.c = -map.c / determinant;
        inverse.d = map.a / determinant;
        inverse.e = (map.c * map.f - map.d * map.e) / determinant;
        inverse.f = (map.b * map.e - map.a * map.f) / determinant;
        bounds = inverse.bounds_of(device);
        return bounds.finite();
    }

    // The side items written before command `index` (RecordedSplice),
    // copied in order. The
    // recorder hands out no side writer inside a group, a transform or a
    // shaped clip, so none lies inside a scope this walk opened.
    void splice(const std::size_t index) {
        while (next_splice_ < splices_.size() && splices_[next_splice_].command <= index) {
            const RecordedSplice& placed = splices_[next_splice_];
            ++next_splice_;
            if (side_ == nullptr) {
                continue;
            }
            const std::span<const PaintItem> items = (*side_).items();
            const std::size_t end = std::min<std::size_t>(placed.end, items.size());
            write_pending_clips();
            const std::uint32_t first = static_cast<std::uint32_t>(writer_.list().size());
            for (std::size_t item = placed.first; item < end; ++item) {
                static_cast<void>(writer_.append_copy(*side_, items[item]));
            }
            writer_.note_splice(static_cast<std::uint32_t>(index), first);
        }
    }

    const DisplayCommandList& commands_;
    double scale_{1.0};
    Painter& measurer_;
    PaintListWriter& writer_;
    const PaintList* side_{};
    std::span<const RecordedSplice> splices_{};
    std::size_t next_splice_{};
    Rect picture_box_{};
    std::vector<WalkLevel> levels_;
    std::vector<OpenClip> clips_;
    std::size_t dropped_calls_{};
    std::vector<PaintPathVerb> path_verbs_;
    std::vector<Point> path_points_;
    std::vector<Point> flat_points_;
    std::vector<FlattenedContour> flat_contours_;
    ClipMaskWorkspace mask_workspace_{};
};

} // namespace

RecordedListCounts write_recorded_paint_list(const DisplayCommandList& commands, const PaintPlane plane,
                                             const std::optional<Rect> extent, const double device_scale,
                                             Painter& measurer, PaintList& list, PaintKeeper* const keeper,
                                             const PaintList* const side,
                                             const std::span<const RecordedSplice> splices) {
    PaintListWriter writer(list, plane);
    writer.set_keeper(keeper);
    RecordedListCounts counts{};
    if (!commands.empty() || !splices.empty()) {
        const double scale = std::isfinite(device_scale) && device_scale > 0.0 ? device_scale : 1.0;
        RecordedListWalk walk(commands, extent, scale, measurer, writer, side, splices);
        counts = walk.run();
    }
    static_cast<void>(writer.finish());
    return counts;
}

} // namespace gui_forms::detail

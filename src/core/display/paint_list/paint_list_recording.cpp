#include "paint_list_recording.hpp"

#include "paint_list_writer.hpp"

#include "../extent/display_extent.hpp"
#include "../../text/composite/clip_mask.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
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

// The most rectangles of one fill_rects or fill_rects_each mapped as items;
// a longer batch stays legacy.
constexpr std::size_t maximum_mapped_rects = 256U;
// How far a text run's glyphs may rise or fall past its measured box, in
// font sizes (as display_commands_extent grows a run's reach).
constexpr double text_rise = 0.5;
// The most device pixels a shaped clip's coverage is built over when the
// list is written; a larger clip leaves its coverage to Generate.
constexpr std::uint64_t maximum_clip_coverage_pixels = 4U * 1024U * 1024U;
// The flattening tolerance of a clip's outline, in device pixels.
constexpr double clip_flattening_tolerance = 0.25;
// The most flattened points a clip's outline is given.
constexpr std::size_t maximum_clip_points = 1U << 20U;

// `rect` (logical) in the picture's device space.
[[nodiscard]] Rect device_rect(const Rect rect, const double scale) noexcept {
    const Rect scaled{rect.x * scale, rect.y * scale, rect.width * scale, rect.height * scale};
    return scaled;
}

[[nodiscard]] Rect joined(const Rect first, const Rect second) noexcept {
    if (first.empty()) return second;
    if (second.empty()) return first;
    const double left = std::fmin(first.x, second.x);
    const double top = std::fmin(first.y, second.y);
    const double right = std::fmax(first.right(), second.right());
    const double bottom = std::fmax(first.bottom(), second.bottom());
    const Rect both{left, top, right - left, bottom - top};
    return both;
}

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

[[nodiscard]] bool circular(const DisplayCommand& command) noexcept {
    // A radial gradient's radii, copied from the call: circular when equal.
    return std::isfinite(command.second.x) && command.second.x == command.second.y;
}

// Whether a drawing command's call has a kind of its own (sub-plans 4 and
// 7). The rest stays legacy: patterns, bands, segments and markers (no
// kind), live surfaces and prepared text (drawn by today's painter), image
// patterns, a material kept as a call, an elliptical radial gradient, and a
// batch longer than maximum_mapped_rects or whose translucent rectangles
// could overlap.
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
    case DisplayOperation::draw_part_raster_scaled: return true;
    case DisplayOperation::fill_radial_gradient:
    case DisplayOperation::fill_radial_gradient_spread:
    case DisplayOperation::fill_focal_radial_gradient: return circular(command);
    case DisplayOperation::draw_part_raster: return command.part_raster != nullptr;
    case DisplayOperation::fill_path:
    case DisplayOperation::stroke_path: return marks_path_valid(command);
    case DisplayOperation::fill_polygon:
    case DisplayOperation::stroke_polyline:
        return command.marks != nullptr && (*command.marks).points.size() >= 2U;
    case DisplayOperation::fill_rects:
    case DisplayOperation::fill_rects_each: {
        if (!command.marks) return false;
        const DisplayMarks& marks = *command.marks;
        const bool each = command.operation == DisplayOperation::fill_rects_each;
        if (marks.rects.empty() || marks.rects.size() > maximum_mapped_rects) return false;
        if (each && marks.colors.size() != marks.rects.size()) return false;
        if (marks.rects.size() == 1U) return true;
        // Translucent rectangles over one another blend in order, as the
        // batch draws them: kept whole unless every colour is opaque.
        if (!each) return command.color.alpha == 255U;
        for (const Color& color : marks.colors) {
            if (color.alpha != 255U) return false;
        }
        return true;
    }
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

// One level of the unfolded walk: a save, or a paint group or transform
// group (which nest like saves, as display_extent's walk has them).
struct WalkLevel final {
    DrawState state{};
    // A paint group, an unmapped transform group or a shaped clip without
    // an item is open at or around this level: nothing here is mapped.
    bool opaque{};
    // The begin_clip_shape items opened at this level, ended when it ends.
    std::uint32_t clip_shapes{};
};

// A mapped transform group of the folded walk: the map and clip its
// content is drawn under, its end, and the clip shapes it opened.
struct WalkFrame final {
    DrawState state{};
    std::size_t end{};
    std::uint32_t clip_shapes{};
};

// An open shaped clip item: its coverage (null when not built), and in the
// folded walk the index of its end.
struct OpenClip final {
    std::shared_ptr<const ClipShapeCoverage> coverage{};
    bool built{};
    std::size_t end{};
};

// An open legacy range.
struct OpenRange final {
    bool open{};
    std::uint32_t first{};
    // The unfolded walk's depth where it opened (WalkLevel count).
    std::size_t depth{};
    LegacyPayload legacy{};
    // What it draws, in device space, and whether something in it has a
    // reach this walk does not follow.
    Rect box{};
    bool uncertain{};
};

class RecordedListWalk final {
public:
    RecordedListWalk(const DisplayCommandList& commands, const bool folded, const std::optional<Rect> extent,
                     const double scale, Painter& measurer, PaintListWriter& writer)
        : commands_(commands), folded_(folded), scale_(scale), measurer_(measurer), writer_(writer) {
        picture_box_ = extent ? Rect::intersection(device_rect(*extent, scale_), whole_paint_plane) : whole_paint_plane;
    }
    RecordedListWalk(const RecordedListWalk&) = delete;
    RecordedListWalk& operator=(const RecordedListWalk&) = delete;
    RecordedListWalk(RecordedListWalk&&) = delete;
    RecordedListWalk& operator=(RecordedListWalk&&) = delete;
    ~RecordedListWalk() = default;

    void run() {
        if (folded_) {
            walk_folded();
        } else {
            walk_unfolded();
        }
        close_range(commands_.size());
        // Clips still open at the end (the recorder closes every one; a
        // folded clip's end past the list is not) end with the picture.
        end_clip_shapes(static_cast<std::uint32_t>(clips_.size()));
    }

private:
    // The folded form: each drawing command carries its state, in the
    // content coordinates of the transform group around it; a scope's
    // begin names its end (DisplayCommand::scope_end).
    void walk_folded() {
        frames_.clear();
        bool opaque = false;
        std::size_t opaque_end = 0U;
        for (std::size_t index = 0U; index < commands_.size(); ++index) {
            const DisplayCommand& command = commands_[index];
            if (opaque && index <= opaque_end) {
                note_uncertain(index);
                continue;
            }
            opaque = false;
            const DisplayOperation operation = command.operation;
            const DrawState state = folded_state(command);
            switch (operation) {
            case DisplayOperation::clip_rounded_rect:
            case DisplayOperation::clip_rounded_rect_corners:
            case DisplayOperation::clip_path: {
                const std::size_t end = command.scope_end > index ? command.scope_end : commands_.size();
                if (open_clip_shape(index, command, state, end)) continue;
                break;
            }
            case DisplayOperation::begin_transform: {
                const std::size_t end = command.scope_end > index ? command.scope_end : commands_.size();
                if (end < commands_.size() && open_folded_transform(index, command, state, end)) continue;
                break;
            }
            case DisplayOperation::end_clip:
                if (!clips_.empty() && clips_.back().end == index) {
                    close_range(index);
                    end_clip_shapes(1U);
                    continue;
                }
                note_uncertain(index);
                continue;
            case DisplayOperation::end_transform:
                if (!frames_.empty() && frames_.back().end == index) {
                    close_range(index);
                    end_clip_shapes(frames_.back().clip_shapes);
                    frames_.pop_back();
                    continue;
                }
                note_uncertain(index);
                continue;
            default: break;
            }
            if (scope_begin(operation)) {
                // Paint groups (the producers' items), transform groups that
                // cannot be mapped, and shaped clips without an item stay
                // whole in a legacy range.
                note_uncertain(index);
                opaque = true;
                opaque_end = command.scope_end > index ? command.scope_end : commands_.size();
                continue;
            }
            if (scope_end(operation) || state_call(operation)) {
                note_uncertain(index);
                continue;
            }
            draw(index, command, state);
        }
    }

    // A folded command's state under the mapped transform group around it.
    [[nodiscard]] DrawState folded_state(const DisplayCommand& command) const noexcept {
        DrawState state = frames_.empty() ? DrawState{} : frames_.back().state;
        state.offset = command.state_offset;
        if (command.state_clipped) {
            const Rect clip = state.map.bounds_of(command.state_clip);
            state.clip = state.clipped ? Rect::intersection(state.clip, clip) : clip;
            state.clipped = true;
        }
        return state;
    }

    // A transform group of the folded form: mapped when everything inside
    // it can be (mappable_transform), its content's items then carrying its
    // map. Answers whether it was.
    bool open_folded_transform(const std::size_t index, const DisplayCommand& command, const DrawState& state,
                               const std::size_t end) {
        if (!mappable_transform(index, end)) return false;
        close_range(index);
        WalkFrame frame{};
        frame.end = end;
        frame.state = content_state(command, state, frame.clip_shapes);
        frames_.push_back(frame);
        return true;
    }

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
        if (begin_clip_item(std::move(geometry), PolygonFillRule::nonzero, content, commands_.size())) {
            ++clip_shapes;
        }
        return content;
    }

    // The unfolded form: the state calls are commands, followed here level
    // by level.
    void walk_unfolded() {
        levels_.clear();
        levels_.push_back(WalkLevel{});
        for (std::size_t index = 0U; index < commands_.size(); ++index) {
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
                if (levels_.size() <= 1U) continue;
                // A range never restores below the depth it opened at, nor
                // past the end of a clip shape item.
                if (range_.open && (levels_.size() - 1U < range_.depth || level.clip_shapes > 0U)) {
                    close_range(index);
                }
                end_clip_shapes(level.clip_shapes);
                levels_.pop_back();
                continue;
            case DisplayOperation::translate:
                level.state.offset = Point{level.state.offset.x + command.first.x, level.state.offset.y + command.first.y};
                continue;
            case DisplayOperation::clip_rect: {
                const Rect placed = level.state.map.bounds_of(Rect{command.rect.x + level.state.offset.x,
                                                                   command.rect.y + level.state.offset.y,
                                                                   command.rect.width, command.rect.height});
                level.state.clip = level.state.clipped ? Rect::intersection(level.state.clip, placed) : placed;
                level.state.clipped = true;
                continue;
            }
            case DisplayOperation::clip_rounded_rect:
            case DisplayOperation::clip_rounded_rect_corners:
            case DisplayOperation::clip_path:
                // A shaped clip holds for the rest of its level.
                if (!level.opaque && open_clip_shape(index, command, level.state, commands_.size())) {
                    ++levels_.back().clip_shapes;
                    continue;
                }
                note_uncertain(index);
                levels_.back().opaque = true;
                continue;
            case DisplayOperation::begin_transform:
                if (!level.opaque) {
                    const std::size_t end = unfolded_transform_end(index);
                    if (end < commands_.size() && mappable_transform(index, end)) {
                        close_range(index);
                        WalkLevel inner{};
                        inner.state = content_state(command, level.state, inner.clip_shapes);
                        levels_.push_back(inner);
                        continue;
                    }
                }
                [[fallthrough]];
            case DisplayOperation::begin_group: {
                note_uncertain(index);
                WalkLevel inner = levels_.back();
                inner.opaque = true;
                inner.clip_shapes = 0U;
                levels_.push_back(inner);
                continue;
            }
            default: break;
            }
            if (levels_.back().opaque) {
                note_uncertain(index);
                continue;
            }
            draw(index, command, levels_.back().state);
        }
    }

    // The index of the end_transform that closes the unfolded transform
    // group begun at `begin`, or the list's size.
    [[nodiscard]] std::size_t unfolded_transform_end(const std::size_t begin) const noexcept {
        std::size_t depth = 0U;
        for (std::size_t index = begin + 1U; index < commands_.size(); ++index) {
            const DisplayOperation operation = commands_[index].operation;
            if (operation == DisplayOperation::begin_transform) ++depth;
            if (operation != DisplayOperation::end_transform) continue;
            if (depth == 0U) return index;
            --depth;
        }
        return commands_.size();
    }

    // Whether the transform group begun at `begin` and ended at `end` can be
    // written as items whole (no legacy range can open inside it, since a
    // range's replay cannot open the group): a valid map, no paint group
    // inside, every drawing with a kind, every shaped clip with its
    // outline, and no rectangle clip under a map that turns or skews.
    [[nodiscard]] bool mappable_transform(const std::size_t begin, const std::size_t end) const {
        const PaintTransform outer = recorded_transform(commands_[begin]);
        if (!valid_paint_transform(outer)) return false;
        std::vector<PaintMap>& linear = scan_maps_;
        linear.clear();
        PaintMap first = map_of(outer);
        first.e = 0.0;
        first.f = 0.0;
        linear.push_back(first);
        for (std::size_t index = begin + 1U; index < end && index < commands_.size(); ++index) {
            const DisplayCommand& command = commands_[index];
            switch (command.operation) {
            case DisplayOperation::begin_group:
            case DisplayOperation::draw_live_surface:
            case DisplayOperation::draw_prepared_text: return false;
            case DisplayOperation::begin_transform: {
                const PaintTransform inner = recorded_transform(command);
                if (!valid_paint_transform(inner)) return false;
                PaintMap map = then(linear.back(), map_of(inner));
                map.e = 0.0;
                map.f = 0.0;
                linear.push_back(map);
                continue;
            }
            case DisplayOperation::end_transform:
                if (linear.size() > 1U) linear.pop_back();
                continue;
            case DisplayOperation::clip_rect:
                if (!linear.back().axis_aligned()) return false;
                continue;
            case DisplayOperation::clip_path:
                if (!marks_path_valid(command)) return false;
                continue;
            case DisplayOperation::save:
            case DisplayOperation::restore:
            case DisplayOperation::translate:
            case DisplayOperation::clip_rounded_rect:
            case DisplayOperation::clip_rounded_rect_corners:
            case DisplayOperation::end_clip: continue;
            default: break;
            }
            if (!has_kind(command)) return false;
            if (folded_ && command.state_clipped && !linear.back().axis_aligned()) return false;
        }
        return true;
    }

    [[nodiscard]] static bool scope_begin(const DisplayOperation operation) noexcept {
        return operation == DisplayOperation::begin_group || operation == DisplayOperation::begin_transform ||
               operation == DisplayOperation::clip_rounded_rect ||
               operation == DisplayOperation::clip_rounded_rect_corners || operation == DisplayOperation::clip_path;
    }
    [[nodiscard]] static bool scope_end(const DisplayOperation operation) noexcept {
        return operation == DisplayOperation::end_group || operation == DisplayOperation::end_transform ||
               operation == DisplayOperation::end_clip;
    }
    [[nodiscard]] static bool state_call(const DisplayOperation operation) noexcept {
        return operation == DisplayOperation::save || operation == DisplayOperation::restore ||
               operation == DisplayOperation::translate || operation == DisplayOperation::clip_rect;
    }

    // A drawing command outside every opaque scope: written as items when
    // its call has a kind, else kept in a legacy range.
    void draw(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (map_command(index, command, state)) return;
        // Inside a mapped transform group every call has a kind
        // (mappable_transform); one refused here is degenerate (an empty
        // or non-finite rectangle, a reach not known) and no range can
        // draw it there.
        if (state.transformed) return;
        open_range(index, state);
        note_reach(command, state);
    }

    // Where an item of a command in `state` is drawn: the picture's scale
    // after the state's map and translation, and its clip in device space.
    [[nodiscard]] PaintPlacement placement_of(const DrawState& state) const noexcept {
        PaintPlacement placement{};
        const PaintMap content = then(state.map, PaintMap::translation(state.offset.x, state.offset.y));
        placement.map = then(PaintMap::scale_translation(scale_, 0.0, 0.0), content);
        if (state.clipped) placement.clip = Rect::intersection(device_rect(state.clip, scale_), whole_paint_plane);
        return placement;
    }

    // `rect` (a command's own coordinates) placed in device space and cut
    // by the clip.
    [[nodiscard]] Rect visible_device_rect(const Rect rect, const DrawState& state) const noexcept {
        const PaintPlacement placement = placement_of(state);
        return Rect::intersection(placement.map.bounds_of(rect), placement.clip);
    }

    // Ends the open range before the items of the command at `index`.
    void begin_items(const std::size_t index) { close_range(index); }

    // Writes `command` as items when its call has a kind; answers whether it
    // did (or dropped it as bad geometry inside a transform group, where no
    // range can draw it).
    bool map_command(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!has_kind(command)) return false;
        switch (command.operation) {
        case DisplayOperation::fill_rect: return map_fill_rect(index, command, state);
        case DisplayOperation::fill_rects:
        case DisplayOperation::fill_rects_each: return map_fill_rects(index, command, state);
        case DisplayOperation::draw_part_raster:
        case DisplayOperation::draw_part_raster_scaled: return map_part_raster(index, command, state);
        case DisplayOperation::draw_image:
        case DisplayOperation::draw_image_region:
        case DisplayOperation::draw_image_region_sampled: return map_image(index, command, state);
        case DisplayOperation::draw_text_utf8: return map_text(index, command, state);
        case DisplayOperation::draw_box_shadow:
        case DisplayOperation::draw_inset_box_shadow: return map_shadow(index, command, state);
        case DisplayOperation::fill_linear_gradient:
        case DisplayOperation::fill_linear_gradient_spread:
        case DisplayOperation::fill_radial_gradient:
        case DisplayOperation::fill_radial_gradient_spread:
        case DisplayOperation::fill_focal_radial_gradient:
        case DisplayOperation::fill_conic_gradient: return map_gradient(index, command, state);
        default: return map_shape(index, command, state);
        }
    }

    // The fill item of an aligned rectangle: one colour over whole device
    // pixels, written in device space (its map the identity) so that its
    // box is exact. False when `rect` is not aligned there (or a transform
    // group's map is in force).
    bool emit_aligned_fill(const Rect rect, const Color color, const DrawState& state) {
        if (state.transformed) return false;
        const Rect visible = visible_device_rect(rect, state);
        if (visible.empty() || !pixel_aligned(visible) || !valid_paint_rect(visible)) return false;
        PaintPlacement placement{};
        placement.clip = placement_of(state).clip;
        return writer_.emit_fill(placement, visible, color);
    }

    // A rectangle's shape item: what an unaligned fill becomes.
    bool emit_rect_shape(const Rect rect, const Color color, const DrawState& state) {
        ShapePayload shape{};
        shape.geometry.outline = PaintOutline::rect;
        shape.geometry.rect = rect;
        shape.color = color;
        const Rect bounds{rect.x - 1.0, rect.y - 1.0, rect.width + 2.0, rect.height + 2.0};
        return writer_.emit_shape(placement_of(state), bounds, std::move(shape));
    }

    // fill_rect: a fill when aligned in device pixels, else a rect shape.
    bool map_fill_rect(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || command.rect.empty()) return false;
        begin_items(index);
        if (emit_aligned_fill(command.rect, command.color, state)) return true;
        return emit_or_keep(index, state, emit_rect_shape(command.rect, command.color, state), command);
    }

    // A batch of fills (has_kind bounds its length and its overlaps): each
    // rectangle a fill or a rect shape. The painter skips an empty or
    // non-finite rectangle; so does this.
    bool map_fill_rects(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        const DisplayMarks& marks = *command.marks;
        const bool each = command.operation == DisplayOperation::fill_rects_each;
        for (const Rect& rect : marks.rects) {
            if (rect.finite() && !rect.empty() && !valid_paint_rect(rect)) return false;
        }
        begin_items(index);
        for (std::size_t at = 0U; at < marks.rects.size(); ++at) {
            const Rect rect = marks.rects[at];
            if (!rect.finite() || rect.empty()) continue;
            const Color color = each ? marks.colors[at] : command.color;
            if (!emit_aligned_fill(rect, color, state)) static_cast<void>(emit_rect_shape(rect, color, state));
        }
        return true;
    }

    // Part rasters, plain or scaled, and materials baked to a raster.
    bool map_part_raster(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.part_raster || !command.rect.finite() || !std::isfinite(command.scalar)) return false;
        PixelsPayload pixels{};
        pixels.source = command.surface_material ? PixelSource::material : PixelSource::part_raster;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.part_raster = command.part_raster;
        pixels.material = command.surface_material;
        pixels.command = static_cast<std::uint32_t>(index);
        pixels.retained = command.retained_cache;
        const bool solid = (*command.part_raster).opaque();
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_pixels(placement_of(state), std::move(pixels), solid), command);
    }

    // Images, whole or a region, at their sampling.
    bool map_image(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || !std::isfinite(command.scalar)) return false;
        PixelsPayload pixels{};
        pixels.source = PixelSource::image;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.image = command.image;
        pixels.image_revision = command.image_revision;
        pixels.command = static_cast<std::uint32_t>(index);
        if (command.operation != DisplayOperation::draw_image) {
            pixels.source_region = Rect{command.first.x, command.first.y, command.second.x, command.second.y};
            if (!valid_paint_rect(pixels.source_region)) return false;
        }
        if (command.operation == DisplayOperation::draw_image_region_sampled) pixels.sampling = command.image_sampling;
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_pixels(placement_of(state), std::move(pixels), false), command);
    }

    // Text: kept text (a horizontal run with its renderer cache, outside
    // any transform group) as coverage; any other run, turned or rotated
    // included, as glyphs.
    bool map_text(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!item_bounds(command, bounds)) return false;
        const bool kept = command.retained_cache != nullptr && command.text_degrees == 0.0 &&
                          command.text_orientation == TextOrientation::horizontal && !state.transformed;
        begin_items(index);
        if (kept) {
            CoveragePayload coverage{};
            coverage.origin = command.first;
            coverage.color = command.color;
            coverage.source = CoverageSource::kept_text;
            coverage.command = static_cast<std::uint32_t>(index);
            coverage.retained = command.retained_cache;
            return emit_or_keep(index, state, writer_.emit_coverage(placement_of(state), bounds, std::move(coverage)),
                                command);
        }
        GlyphsPayload glyphs{};
        glyphs.origin = command.first;
        glyphs.rect = bounds;
        glyphs.text = command.text;
        glyphs.font = command.font;
        glyphs.color = command.color;
        glyphs.orientation = command.text_orientation;
        glyphs.degrees = command.text_degrees;
        return emit_or_keep(index, state, writer_.emit_glyphs(placement_of(state), bounds, std::move(glyphs)),
                            command);
    }

    // Box shadows, outer and inset: kept ones (with their renderer cache,
    // outside any transform group) as coverage, the rest as shadows.
    bool map_shadow(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!item_bounds(command, bounds)) return false;
        begin_items(index);
        if (command.retained_cache != nullptr && !state.transformed) {
            CoveragePayload coverage{};
            coverage.origin = Point{command.rect.x, command.rect.y};
            coverage.color = command.color;
            coverage.source = CoverageSource::kept_shadow;
            coverage.command = static_cast<std::uint32_t>(index);
            coverage.retained = command.retained_cache;
            return emit_or_keep(index, state, writer_.emit_coverage(placement_of(state), bounds, std::move(coverage)),
                                command);
        }
        ShadowPayload shadow{};
        shadow.rect = command.rect;
        shadow.radii = uniform_radii(command.scalar);
        shadow.offset = command.first;
        shadow.blur = command.secondary_scalar;
        shadow.spread = command.tertiary_scalar;
        shadow.color = command.color;
        shadow.inset = command.operation == DisplayOperation::draw_inset_box_shadow;
        return emit_or_keep(index, state, writer_.emit_shadow(placement_of(state), bounds, std::move(shadow)),
                            command);
    }

    // Gradients: linear (padded or spread), circular radial and focal, and
    // conic, kept or not (a kept gradient's cache is the painter's own).
    bool map_gradient(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite()) return false;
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
            break;
        case DisplayOperation::fill_focal_radial_gradient:
            gradient.gradient = PaintGradientKind::focal;
            gradient.radius = command.second.x;
            gradient.end = Point{command.scalar, command.secondary_scalar};
            break;
        default:
            gradient.gradient = PaintGradientKind::conic;
            gradient.spread = GradientSpreadMode::pad;
            gradient.radius = command.scalar;
            break;
        }
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_gradient(placement_of(state), command.rect, std::move(gradient)),
                            command);
    }

    // Shapes: strokes of rectangles, rounded rectangles (one radius or per
    // corner, filled or stroked), lines, paths, polygons and polylines.
    bool map_shape(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!item_bounds(command, bounds)) return false;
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
            geometry.verbs = marks.path_verbs;
            geometry.points = marks.points;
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
            if (closed) geometry.verbs.push_back(PaintPathVerb::close);
            geometry.fill_rule = marks.fill_rule;
            geometry.rect = bounds;
            if (!closed) {
                shape.stroked = true;
                shape.stroke = marks.stroke;
            }
            break;
        }
        default: return false;
        }
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_shape(placement_of(state), bounds, std::move(shape)), command);
    }

    // A shaped clip outside every opaque scope: a begin_clip_shape item, its
    // coverage built now, ended with its level (unfolded) or at `end`
    // (folded). False for a path clip without its path, which stays legacy.
    bool open_clip_shape(const std::size_t index, const DisplayCommand& command, const DrawState& state,
                         const std::size_t end) {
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
        default: {
            if (!marks_path_valid(command)) return false;
            const DisplayMarks& marks = *command.marks;
            geometry.outline = PaintOutline::path;
            geometry.verbs = marks.path_verbs;
            geometry.points = marks.points;
            geometry.fill_rule = marks.fill_rule;
            rule = marks.fill_rule;
            break;
        }
        }
        if (!command.rect.finite()) return false;
        close_range(index);
        return begin_clip_item(std::move(geometry), rule, state, end);
    }

    // Writes a begin_clip_shape item for `geometry` in `state` and opens it.
    bool begin_clip_item(PaintGeometry geometry, const PolygonFillRule rule, const DrawState& state,
                         const std::size_t end) {
        const PaintPlacement placement = placement_of(state);
        OpenClip open{};
        open.end = end;
        open.coverage = build_coverage(geometry, rule, placement);
        open.built = open.coverage != nullptr;
        ClipShapePayload clip{};
        clip.geometry = std::move(geometry);
        clip.coverage = open.coverage;
        if (!writer_.begin_clip_shape(placement, std::move(clip))) return false;
        clips_.push_back(std::move(open));
        return true;
    }

    // Ends the innermost `count` clip shape items.
    void end_clip_shapes(const std::uint32_t count) {
        for (std::uint32_t at = 0U; at < count && !clips_.empty(); ++at) {
            static_cast<void>(writer_.end_clip_shape());
            clips_.pop_back();
        }
    }

    // The outline of `geometry` as a path, in its own coordinates.
    void outline_path(const PaintGeometry& geometry, std::vector<PaintPathVerb>& verbs,
                      std::vector<Point>& points) const {
        verbs.clear();
        points.clear();
        if (geometry.outline == PaintOutline::path) {
            verbs = geometry.verbs;
            points = geometry.points;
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
        if (radius <= 0.0) return;
        verbs.push_back(PaintPathVerb::arc_to);
        points.push_back(centre);
        points.push_back(Point{radius, radius});
        points.push_back(Point{start, 90.0});
    }

    // A corner's radius held to half the rectangle's shorter side.
    [[nodiscard]] static double geometry_radius(const double radius, const double half) noexcept {
        if (!std::isfinite(radius) || radius <= 0.0) return 0.0;
        return std::fmin(radius, std::fmax(half, 0.0));
    }

    // The coverage of `geometry` under `placement` in device pixels, cut to
    // its clip and multiplied by the innermost open clip's: null when it is
    // larger than maximum_clip_coverage_pixels, beyond the rasterizer's
    // range, or under a clip whose coverage was not built.
    [[nodiscard]] std::shared_ptr<const ClipShapeCoverage> build_coverage(const PaintGeometry& geometry,
                                                                         const PolygonFillRule rule,
                                                                         const PaintPlacement& placement) {
        if (!clips_.empty() && !clips_.back().built) return nullptr;
        try {
            outline_path(geometry, path_verbs_, path_points_);
            PaintPathView view{};
            view.verbs = std::span<const PaintPathVerb>(path_verbs_.data(), path_verbs_.size());
            view.points = std::span<const Point>(path_points_.data(), path_points_.size());
            if (!valid_paint_path(view)) return nullptr;
            const PaintMap& map = placement.map;
            const double stretch = std::fmax(std::hypot(map.a, map.b), std::hypot(map.c, map.d));
            if (!std::isfinite(stretch) || stretch <= 0.0) return nullptr;
            const double tolerance = clip_flattening_tolerance / stretch;
            FlattenedPath flat{};
            std::size_t capacity = 1024U;
            for (;;) {
                flat_points_.resize(capacity);
                flat_contours_.resize(std::max<std::size_t>(capacity / 4U, 16U));
                flat = flatten_paint_path(view, tolerance, std::span<Point>(flat_points_.data(), flat_points_.size()),
                                          std::span<FlattenedContour>(flat_contours_.data(), flat_contours_.size()));
                if (!flat.truncated) break;
                if (capacity >= maximum_clip_points) return nullptr;
                capacity *= 4U;
            }
            if (flat.point_count == 0U) return nullptr;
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
                coverage.left = static_cast<std::int64_t>(left);
                coverage.top = static_cast<std::int64_t>(top);
                coverage.width = static_cast<std::uint32_t>(width);
                coverage.height = static_cast<std::uint32_t>(height);
                coverage.coverage.assign(static_cast<std::size_t>(coverage.width) * coverage.height, 0U);
                const ClipMaskBounds bounds{coverage.left, coverage.top, coverage.width, coverage.height};
                const ClipMaskStatus status = rasterize_clip_mask(
                    std::span<const Point>(flat_points_.data(), flat.point_count),
                    std::span<const FlattenedContour>(flat_contours_.data(), flat.contour_count), rule, bounds,
                    mask_workspace_, std::span<std::uint16_t>(coverage.coverage.data(), coverage.coverage.size()));
                if (status != ClipMaskStatus::success) return nullptr;
                if (!clips_.empty()) {
                    const ClipShapeCoverage& enclosing = *clips_.back().coverage;
                    const ClipMaskBounds outer{enclosing.left, enclosing.top, enclosing.width, enclosing.height};
                    const bool multiplied = intersect_clip_mask(
                        outer, std::span<const std::uint16_t>(enclosing.coverage.data(), enclosing.coverage.size()),
                        bounds, std::span<std::uint16_t>(coverage.coverage.data(), coverage.coverage.size()));
                    if (!multiplied) return nullptr;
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
            if (!known || !reach.finite()) return false;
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

    // A single item's emission refused (bad geometry, counted as dropped):
    // the command is drawn by a legacy range instead, except inside a
    // transform group, where no range can draw it and it is left out.
    bool emit_or_keep(const std::size_t index, const DrawState& state, const bool written,
                      const DisplayCommand& command) {
        if (written || state.transformed) return true;
        open_range(index, state);
        note_reach(command, state);
        return true;
    }

    // Opens a range at `index` unless one is open; `state` is the state in
    // force there.
    void open_range(const std::size_t index, const DrawState& state) {
        if (range_.open) return;
        range_ = OpenRange{};
        range_.open = true;
        range_.first = static_cast<std::uint32_t>(index);
        range_.depth = levels_.size();
        range_.legacy.state_offset = state.offset;
        range_.legacy.state_clipped = state.clipped;
        range_.legacy.state_clip = state.clipped ? state.clip : Rect{};
    }

    // A command whose reach is not followed here (a scope, a state call, or
    // anything inside an opaque scope): it joins the open range, or opens
    // one, and the range's box becomes the picture's.
    void note_uncertain(const std::size_t index) {
        if (!range_.open) {
            DrawState state{};
            if (folded_) {
                state = folded_state(commands_[index]);
            } else if (!levels_.empty()) {
                state = levels_.back().state;
            }
            open_range(index, state);
        }
        range_.uncertain = true;
    }

    // A drawing command kept in the open range: its placed reach joins the
    // range's box.
    void note_reach(const DisplayCommand& command, const DrawState& state) {
        Rect bounds{};
        if (!item_bounds(command, bounds)) {
            if (state.clipped) {
                range_.box = joined(range_.box, placement_of(state).clip);
            } else {
                range_.uncertain = true;
            }
            return;
        }
        if (bounds.empty()) return;
        range_.box = joined(range_.box, visible_device_rect(bounds, state));
    }

    // Ends the open range before `end`: one legacy item for its commands.
    void close_range(const std::size_t end) {
        if (!range_.open) return;
        range_.open = false;
        if (end <= range_.first) return;
        LegacyPayload legacy = range_.legacy;
        legacy.first = range_.first;
        legacy.end = static_cast<std::uint32_t>(end);
        const Rect box = range_.uncertain ? picture_box_ : Rect::intersection(range_.box, picture_box_);
        static_cast<void>(writer_.emit_legacy(PaintPlacement{}, box, legacy));
    }

    const DisplayCommandList& commands_;
    bool folded_{};
    double scale_{1.0};
    Painter& measurer_;
    PaintListWriter& writer_;
    Rect picture_box_{};
    std::vector<WalkLevel> levels_;
    std::vector<WalkFrame> frames_;
    std::vector<OpenClip> clips_;
    OpenRange range_{};
    mutable std::vector<PaintMap> scan_maps_;
    std::vector<PaintPathVerb> path_verbs_;
    std::vector<Point> path_points_;
    std::vector<Point> flat_points_;
    std::vector<FlattenedContour> flat_contours_;
    ClipMaskWorkspace mask_workspace_{};
};

} // namespace

void write_recorded_paint_list(const DisplayCommandList& commands, const bool folded, const PaintPlane plane,
                               const std::optional<Rect> extent, const double device_scale, Painter& measurer,
                               PaintList& list) {
    PaintListWriter writer(list, plane);
    if (!commands.empty()) {
        const double scale = std::isfinite(device_scale) && device_scale > 0.0 ? device_scale : 1.0;
        RecordedListWalk walk(commands, folded, extent, scale, measurer, writer);
        walk.run();
    }
    static_cast<void>(writer.finish());
}

} // namespace gui_forms::detail

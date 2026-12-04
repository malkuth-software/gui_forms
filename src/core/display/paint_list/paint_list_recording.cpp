#include "paint_list_recording.hpp"

#include "paint_list_writer.hpp"

#include "../extent/display_extent.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <utility>
#include <vector>

// The recorder's half of the paint list (paint_list_recording.hpp).

namespace gui_forms::detail {
namespace {

// The most rectangles of one fill_rects or fill_rects_each mapped as fill
// items; a longer batch stays legacy.
constexpr std::size_t maximum_mapped_rects = 256U;
// How far a text run's glyphs may rise or fall past its measured box, in
// font sizes (as display_commands_extent grows a run's reach).
constexpr double text_rise = 0.5;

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

// The state a drawing command is drawn in, in the picture's logical
// coordinates: the translations summed and the rectangle clips intersected.
struct DrawState final {
    Point offset{};
    bool clipped{};
    Rect clip{};
};

// One level of the unfolded walk: a save, or a paint group or transform
// group (which nest like saves, display_extent's walk).
struct WalkLevel final {
    DrawState state{};
    // A paint group, a transform group or a shaped clip is open at or
    // around this level: what is drawn here is not mapped.
    bool opaque{};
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
    }

private:
    // The folded form: each drawing command carries its state; a scope's
    // begin names its end (DisplayCommand::scope_end).
    void walk_folded() {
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
            if (scope_begin(operation)) {
                // Paint groups, transform groups and shaped clips stay whole
                // in a legacy range.
                note_uncertain(index);
                opaque = true;
                opaque_end = command.scope_end > index ? command.scope_end : commands_.size();
                continue;
            }
            if (scope_end(operation) || state_call(operation)) {
                note_uncertain(index);
                continue;
            }
            DrawState state{};
            state.offset = command.state_offset;
            state.clipped = command.state_clipped;
            state.clip = command.state_clip;
            draw(index, command, state);
        }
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
                const WalkLevel copy = level;
                levels_.push_back(copy);
                continue;
            }
            case DisplayOperation::restore:
            case DisplayOperation::end_group:
            case DisplayOperation::end_transform:
                // The recorder refuses an end with no begin: none at the
                // top level.
                if (levels_.size() <= 1U) continue;
                // A range never restores below the depth it opened at.
                if (range_.open && levels_.size() - 1U < range_.depth) close_range(index);
                levels_.pop_back();
                continue;
            case DisplayOperation::translate:
                level.state.offset = Point{level.state.offset.x + command.first.x, level.state.offset.y + command.first.y};
                continue;
            case DisplayOperation::clip_rect: {
                const Rect placed{command.rect.x + level.state.offset.x, command.rect.y + level.state.offset.y,
                                  command.rect.width, command.rect.height};
                level.state.clip = level.state.clipped ? Rect::intersection(level.state.clip, placed) : placed;
                level.state.clipped = true;
                continue;
            }
            case DisplayOperation::clip_rounded_rect:
            case DisplayOperation::clip_rounded_rect_corners:
            case DisplayOperation::clip_path:
                // A shaped clip holds for the rest of its level.
                note_uncertain(index);
                level.opaque = true;
                continue;
            case DisplayOperation::begin_group:
            case DisplayOperation::begin_transform: {
                note_uncertain(index);
                WalkLevel inner = level;
                inner.opaque = true;
                levels_.push_back(inner);
                continue;
            }
            default: break;
            }
            if (level.opaque) {
                note_uncertain(index);
                continue;
            }
            draw(index, command, level.state);
        }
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

    // A drawing command outside every scope: written as items when its call
    // has a kind, else kept in a legacy range.
    void draw(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (map_command(index, command, state)) return;
        open_range(index, state);
        note_reach(command, state);
    }

    // Where an item of a command in `state` is drawn: the picture's scale
    // and the state's translation, and its clip in device space.
    [[nodiscard]] PaintPlacement placement_of(const DrawState& state) const noexcept {
        PaintPlacement placement{};
        placement.map = PaintMap::scale_translation(scale_, state.offset.x * scale_, state.offset.y * scale_);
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

    // Writes `command` as items when its call has a kind (sub-plan 4: the
    // straight-through kinds); answers whether it did.
    bool map_command(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        switch (command.operation) {
        case DisplayOperation::fill_rect: return map_fill_rect(index, command, state);
        case DisplayOperation::fill_rects:
        case DisplayOperation::fill_rects_each: return map_fill_rects(index, command, state);
        case DisplayOperation::draw_part_raster:
        case DisplayOperation::draw_part_raster_scaled: return map_part_raster(index, command, state);
        case DisplayOperation::draw_image:
        case DisplayOperation::draw_image_region:
        case DisplayOperation::draw_image_region_sampled: return map_image(index, command, state);
        case DisplayOperation::draw_text_utf8: return map_kept_text(index, command, state);
        case DisplayOperation::draw_box_shadow:
        case DisplayOperation::draw_inset_box_shadow: return map_kept_shadow(index, command, state);
        default: return false;
        }
    }

    // An aligned fill: one colour over whole device pixels, written in
    // device space (its map the identity), so that its box is exact.
    bool map_fill_rect(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.rect.finite() || command.rect.empty()) return false;
        const Rect visible = visible_device_rect(command.rect, state);
        if (visible.empty() || !pixel_aligned(visible) || !valid_paint_rect(visible)) return false;
        begin_items(index);
        PaintPlacement placement{};
        placement.clip = placement_of(state).clip;
        return emit_or_keep(index, state, writer_.emit_fill(placement, visible, command.color), command);
    }

    // A batch of fills: mapped when every rectangle it draws is aligned, at
    // most maximum_mapped_rects of them, and (one colour) opaque when more
    // than one, so that overlaps blend as the batch does.
    bool map_fill_rects(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.marks) return false;
        const DisplayMarks& marks = *command.marks;
        const bool each = command.operation == DisplayOperation::fill_rects_each;
        if (marks.rects.empty() || marks.rects.size() > maximum_mapped_rects) return false;
        if (each && marks.colors.size() != marks.rects.size()) return false;
        if (!each && marks.rects.size() > 1U && command.color.alpha != 255U) return false;
        visible_.clear();
        for (const Rect& rect : marks.rects) {
            // The painter skips an empty or non-finite rectangle.
            if (!rect.finite() || rect.empty()) {
                visible_.push_back(Rect{});
                continue;
            }
            const Rect visible = visible_device_rect(rect, state);
            if (!visible.empty() && (!pixel_aligned(visible) || !valid_paint_rect(visible))) return false;
            visible_.push_back(visible);
        }
        if (each) {
            // Translucent colours over one another blend in order, as the
            // batch draws them; opaque ones need no care.
            for (const Color& color : marks.colors) {
                if (color.alpha != 255U && marks.rects.size() > 1U) return false;
            }
        }
        begin_items(index);
        PaintPlacement placement{};
        placement.clip = placement_of(state).clip;
        for (std::size_t at = 0U; at < visible_.size(); ++at) {
            if (visible_[at].empty()) continue;
            const Color color = each ? marks.colors[at] : command.color;
            static_cast<void>(writer_.emit_fill(placement, visible_[at], color));
        }
        return true;
    }

    // Part rasters, plain or scaled, and materials baked to a raster.
    bool map_part_raster(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (!command.part_raster) return false;
        PixelsPayload pixels{};
        pixels.source = command.surface_material ? PixelSource::material : PixelSource::part_raster;
        pixels.destination = command.rect;
        pixels.opacity = command.scalar;
        pixels.part_raster = command.part_raster;
        pixels.material = command.surface_material;
        pixels.command = static_cast<std::uint32_t>(index);
        pixels.retained = command.retained_cache;
        if (!command.rect.finite() || !std::isfinite(command.scalar)) return false;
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

    // Kept text: a horizontal run with its renderer cache, as coverage.
    bool map_kept_text(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        const bool kept = command.retained_cache != nullptr && command.text_degrees == 0.0 &&
                          command.text_orientation == TextOrientation::horizontal;
        if (!kept) return false;
        Rect bounds{};
        if (!item_bounds(command, bounds)) return false;
        CoveragePayload coverage{};
        coverage.origin = command.first;
        coverage.color = command.color;
        coverage.source = CoverageSource::kept_text;
        coverage.command = static_cast<std::uint32_t>(index);
        coverage.retained = command.retained_cache;
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_coverage(placement_of(state), bounds, std::move(coverage)),
                            command);
    }

    // Kept shadows: an outer or inset box shadow with its renderer cache,
    // as coverage.
    bool map_kept_shadow(const std::size_t index, const DisplayCommand& command, const DrawState& state) {
        if (command.retained_cache == nullptr) return false;
        Rect bounds{};
        if (!item_bounds(command, bounds)) return false;
        CoveragePayload coverage{};
        coverage.origin = Point{command.rect.x, command.rect.y};
        coverage.color = command.color;
        coverage.source = CoverageSource::kept_shadow;
        coverage.command = static_cast<std::uint32_t>(index);
        coverage.retained = command.retained_cache;
        begin_items(index);
        return emit_or_keep(index, state, writer_.emit_coverage(placement_of(state), bounds, std::move(coverage)),
                            command);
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
    // the command is drawn by a legacy range instead.
    bool emit_or_keep(const std::size_t index, const DrawState& state, const bool written,
                      const DisplayCommand& command) {
        if (written) return true;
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
    // anything inside a scope): it joins the open range, or opens one, and
    // the range's box becomes the picture's.
    void note_uncertain(const std::size_t index) {
        if (!range_.open) {
            DrawState state{};
            if (folded_) {
                const DisplayCommand& command = commands_[index];
                state.offset = command.state_offset;
                state.clipped = command.state_clipped;
                state.clip = command.state_clip;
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
    OpenRange range_{};
    std::vector<Rect> visible_;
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

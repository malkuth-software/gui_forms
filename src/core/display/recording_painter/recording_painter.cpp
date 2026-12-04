#include "recording_painter.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../text/prepared/prepared_storage.hpp"
#include "../../engine/primitives/material/material_raster.hpp"
#include "../../theme/theme/material_layers.hpp"
#include "../paint_list/paint_list_recording.hpp"
#include "../replay/replay_display_chunk.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <new>

#include <stdexcept>
#include <utility>

namespace gui_forms::detail {

namespace {

// Whether a new command may take the renderer cache of `previous`: the same
// horizontal text in the same font, or a box shadow of the same size with
// every other parameter equal. A shadow's coverage does not depend on where
// it lies (the renderer's memo checks the device scale and subpixel phase),
// so a shadow that moved, as a panned canvas's sheet does every step, keeps
// its cache. The memo a renderer keeps in the cache validates its own inputs
// as well; this keeps a cache from following a different drawing.
bool same_cached_drawing(const DisplayCommand& previous, const DisplayCommand& recorded) noexcept {
    if (previous.operation != recorded.operation || !previous.retained_cache) return false;
    if (recorded.operation == DisplayOperation::draw_text_utf8) {
        // Text of any turn (K-2).
        const bool same = previous.text_orientation == recorded.text_orientation &&
                          previous.text_degrees == recorded.text_degrees && previous.font == recorded.font &&
                          previous.text == recorded.text;
        return same;
    }
    const bool gradient = recorded.operation == DisplayOperation::fill_linear_gradient ||
                          recorded.operation == DisplayOperation::fill_linear_gradient_spread ||
                          recorded.operation == DisplayOperation::fill_radial_gradient ||
                          recorded.operation == DisplayOperation::fill_radial_gradient_spread;
    if (gradient) {
        const bool same = previous.gradient_stops == recorded.gradient_stops &&
                          previous.gradient_spread == recorded.gradient_spread && previous.first == recorded.first &&
                          previous.second == recorded.second;
        return same;
    }
    if (recorded.operation == DisplayOperation::draw_part_raster ||
        recorded.operation == DisplayOperation::draw_part_raster_scaled) {
        // A material kept as a call (no raster) pairs with an equal one over
        // the same box; a raster with the same raster.
        if (!recorded.part_raster) {
            const bool same = !previous.part_raster && previous.surface_material && recorded.surface_material &&
                              *previous.surface_material == *recorded.surface_material &&
                              previous.second == recorded.second;
            return same;
        }
        const bool same = previous.part_raster == recorded.part_raster && previous.scalar == recorded.scalar &&
                          previous.rect.width == recorded.rect.width && previous.rect.height == recorded.rect.height;
        return same;
    }
    if (recorded.operation == DisplayOperation::draw_box_shadow ||
        recorded.operation == DisplayOperation::draw_inset_box_shadow) {
        const bool same = previous.rect.width == recorded.rect.width &&
                          previous.rect.height == recorded.rect.height && previous.first == recorded.first &&
                          previous.color == recorded.color && previous.scalar == recorded.scalar &&
                          previous.secondary_scalar == recorded.secondary_scalar &&
                          previous.tertiary_scalar == recorded.tertiary_scalar;
        return same;
    }
    return false;
}

// Whether `value` logical units is a whole number of device pixels at
// `scale` (none when the scale is not known).
bool whole_device_pixel(const double value, const double scale) noexcept {
    if (!(scale > 0.0) || !std::isfinite(scale)) return false;
    const double device = value * scale;
    return std::isfinite(device) && std::abs(device - std::round(device)) <= 1.0e-6;
}

} // namespace

void RecordingPainter::inherit_caches(std::shared_ptr<const DisplayChunk> previous) {
    buffers_.previous_text.clear();
    buffers_.previous_shadows.clear();
    buffers_.previous_materials.clear();
    buffers_.previous_inset_shadows.clear();
    buffers_.previous_gradients.clear();
    buffers_.previous_part_images.clear();
    buffers_.previous_call_materials.clear();
    state_.text_ordinal = 0U;
    state_.shadow_ordinal = 0U;
    state_.material_ordinal = 0U;
    state_.inset_ordinal = 0U;
    state_.gradient_ordinal = 0U;
    state_.part_image_ordinal = 0U;
    state_.call_material_ordinal = 0U;
    state_.previous = std::move(previous);
    if (!state_.previous) return;
    const DisplayCommandList& commands = (*state_.previous).commands();
    for (std::size_t index = 0; index < commands.size(); ++index) {
        const DisplayCommand& command = commands[index];
        const DisplayOperation operation = command.operation;
        if (operation == DisplayOperation::draw_text_utf8) {
            // Text of every orientation (K-2).
            buffers_.previous_text.push_back(index);
        } else if (operation == DisplayOperation::draw_box_shadow) {
            buffers_.previous_shadows.push_back(index);
        } else if (operation == DisplayOperation::draw_inset_box_shadow) {
            buffers_.previous_inset_shadows.push_back(index);
        } else if (operation == DisplayOperation::fill_linear_gradient ||
                   operation == DisplayOperation::fill_linear_gradient_spread ||
                   operation == DisplayOperation::fill_radial_gradient ||
                   operation == DisplayOperation::fill_radial_gradient_spread) {
            buffers_.previous_gradients.push_back(index);
        } else if (operation == DisplayOperation::draw_part_raster && command.surface_material) {
            // Every material, as before K-2 (the bakes pair by it); one kept
            // as a call (no raster) is also a call material.
            buffers_.previous_materials.push_back(index);
            if (!command.part_raster) buffers_.previous_call_materials.push_back(index);
        } else if (operation == DisplayOperation::draw_part_raster ||
                   operation == DisplayOperation::draw_part_raster_scaled) {
            buffers_.previous_part_images.push_back(index);
        }
    }
}

std::shared_ptr<RetainedDrawCache> RecordingPainter::inherited_cache(
    const DisplayCommand& recorded, const std::vector<std::size_t>& previous_indices,
    std::size_t& ordinal) const {
    const std::size_t at = ordinal;
    ++ordinal;
    if (!state_.previous || at >= previous_indices.size()) return {};
    const DisplayCommand& previous = (*state_.previous).commands()[previous_indices[at]];
    if (!same_cached_drawing(previous, recorded)) return {};
    return previous.retained_cache;
}

void RecordingPainter::give_cache(DisplayCommand& command, const std::vector<std::size_t>& previous_indices,
                                  std::size_t& ordinal, const std::shared_ptr<RetainedDrawCache>& caller) const {
    // The caller's cache wins; the ordinal still counts the command, so the
    // ones after it pair with the previous chunk's in order (K-2).
    const std::shared_ptr<RetainedDrawCache> inherited = inherited_cache(command, previous_indices, ordinal);
    command.retained_cache = caller ? caller : inherited;
    if (!command.retained_cache) command.retained_cache = gui_forms::detail::make_library_shared<RetainedDrawCache>();
}

PreparedTextPaintResult RecordingPainter::draw_prepared_text(const PreparedTextLayout& layout,
    const LayoutAuthority expected, const Point baseline, const Color color) {
    PreparedTextPaintResult result{};
    const std::shared_ptr<const PreparedTextStorage>& storage = PreparedTextAccess::layout(layout);
    if (!storage || !std::isfinite(baseline.x) || !std::isfinite(baseline.y)) {
        result.status = PreparedTextStatus::invalid_input;
    } else if (!prepared_authority_current(*storage, expected)) {
        result.status = PreparedTextStatus::stale;
    } else {
        try {
            DisplayCommand command{};
            command.operation = DisplayOperation::draw_prepared_text;
            command.first = baseline;
            command.color = color;
            command.prepared_text = storage;
            command.prepared_authority = expected;
            commands_.push_back(std::move(command));
            state_.prepared_text_drawn = true;
            result.disposition = PreparedTextPaintDisposition::recorded;
            result.status = PreparedTextStatus::success;
            return result;
        } catch (const std::bad_alloc&) { result.status = PreparedTextStatus::resource_failure; }
    }
    // A caller ignoring refusal cannot publish an incomplete candidate chunk.
    if (!state_.prepared_failure) state_.prepared_failure = result.status;
    return result;
}

bool RecordingPainter::clip_cannot_cut(const DisplayCommand& command) noexcept {
    const DisplayOperation operation = command.operation;
    if (!state_.fold.clipped || display_scope_begin(operation) || display_scope_end(operation) ||
        operation == DisplayOperation::draw_live_surface) {
        return false;
    }
    try {
        bool known = true;
        Rect reach = display_command_reach(command, *this, known);
        if (!known) return false;
        if (reach.empty()) return true;
        // A text run's glyphs may rise or fall past its measured box, as
        // its extent allows (display_commands_extent).
        if (operation == DisplayOperation::draw_text_utf8) {
            const double rise = command.font.size * 0.5;
            reach = Rect{reach.x - rise, reach.y - rise, reach.width + rise + rise, reach.height + rise + rise};
        }
        const Rect placed{reach.x + state_.fold.offset.x, reach.y + state_.fold.offset.y, reach.width, reach.height};
        const bool inside = state_.fold.clip.contains(placed);
        return inside;
    } catch (const std::exception&) {
        // A measurement that failed leaves the clip applied.
        return false;
    }
}

void RecordingPainter::stamp_pending() noexcept {
    // The unfolded form records its state calls as commands instead.
    if (!state_.folded) {
        state_.stamped = commands_.size();
        return;
    }
    for (std::size_t index = state_.stamped; index < commands_.size(); ++index) {
        DisplayCommand& command = commands_[index];
        command.state_chain = state_.chain;
        command.state_offset = state_.fold.offset;
        command.state_clipped = state_.fold.clipped;
        command.state_clip = state_.fold.clipped ? state_.fold.clip : Rect{};
        command.clip_cannot_cut = clip_cannot_cut(command);
    }
    state_.stamped = commands_.size();
}

void RecordingPainter::open_recorded_scope() {
    stamp_pending();
    // Unfolded (K-1b): no scope is followed, as before K-1.
    if (!state_.folded) return;
    ++state_.open_scopes;
    if (state_.open_scopes >= maximum_folded_scope_depth) {
        throw std::logic_error("GUI.Forms display chunk opens more scopes than a replay follows");
    }
}

void RecordingPainter::record_scope_end(const DisplayOperation operation, const std::size_t begin) {
    DisplayCommand command;
    command.operation = operation;
    command.state_chain = state_.chain;
    command.state_offset = state_.fold.offset;
    command.state_clipped = state_.fold.clipped;
    command.state_clip = state_.fold.clipped ? state_.fold.clip : Rect{};
    commands_.push_back(std::move(command));
    state_.stamped = commands_.size();
    if (!state_.folded) return;
    if (begin < commands_.size()) commands_[begin].scope_end = static_cast<std::uint32_t>(commands_.size() - 1U);
    if (state_.open_scopes > 0U) --state_.open_scopes;
}

void RecordingPainter::close_shaped_clips(const std::size_t after) {
    while (!buffers_.shaped_scopes.empty()) {
        const ShapedScope open = buffers_.shaped_scopes.back();
        if (open.save_depth != state_.save_depth || open.begin < after) return;
        buffers_.shaped_scopes.pop_back();
        record_scope_end(DisplayOperation::end_clip, open.begin);
    }
}

void RecordingPainter::begin_relative_state() noexcept {
    stamp_pending();
    if (state_.relative_open) return;
    state_.relative_saved = state_.fold;
    state_.relative_chain = state_.chain;
    state_.relative_open = true;
    state_.fold = FoldedState{};
    state_.chain = no_state_link;
}

void RecordingPainter::end_relative_state() noexcept {
    stamp_pending();
    if (!state_.relative_open) return;
    state_.fold = state_.relative_saved;
    state_.chain = state_.relative_chain;
    state_.relative_open = false;
}

void RecordingPainter::save() {
    stamp_pending();
    buffers_.saved_origins.reserve(buffers_.saved_origins.size() + 1U);
    buffers_.saved_clips.reserve(buffers_.saved_clips.size() + 1U);
    buffers_.saved_folds.reserve(buffers_.saved_folds.size() + 1U);
    buffers_.saved_chains.reserve(buffers_.saved_chains.size() + 1U);
    if (!state_.folded) {
        // Unfolded (K-1b): recorded as the call, as before K-1.
        DisplayCommand command;
        command.operation = DisplayOperation::save;
        ++state_.state_commands;
        commands_.push_back(std::move(command));
    }
    // Folded (K-1): no command; the state the save keeps.
    buffers_.saved_origins.push_back(state_.origin);
    buffers_.saved_clips.push_back(state_.clip);
    buffers_.saved_folds.push_back(state_.fold);
    buffers_.saved_chains.push_back(state_.chain);
    ++state_.save_depth;
}

void RecordingPainter::restore() {
    if (state_.save_depth == 0U) {
        throw std::logic_error("GUI.Forms display chunk restored without a matching save");
    }
    stamp_pending();
    if (!state_.folded) {
        DisplayCommand command;
        command.operation = DisplayOperation::restore;
        ++state_.state_commands;
        commands_.push_back(std::move(command));
    }
    // The shaped clips issued at this depth end here (folded).
    close_shaped_clips(0U);
    --state_.save_depth;
    state_.origin = buffers_.saved_origins.back();
    buffers_.saved_origins.pop_back();
    state_.clip = buffers_.saved_clips.back();
    buffers_.saved_clips.pop_back();
    state_.fold = buffers_.saved_folds.back();
    buffers_.saved_folds.pop_back();
    state_.chain = buffers_.saved_chains.back();
    buffers_.saved_chains.pop_back();
}

void RecordingPainter::note_clip(const Rect rect) noexcept {
    // Inside a transform group the clip's place in the control is not
    // followed: its extent is unknown.
    if (state_.transform_depth > 0U) {
        state_.clip.unknown = true;
        return;
    }
    const Rect placed{rect.x + state_.origin.x, rect.y + state_.origin.y, rect.width, rect.height};
    state_.clip.bounds = state_.clip.set ? Rect::intersection(state_.clip.bounds, placed) : placed;
    state_.clip.set = true;
}

bool RecordingPainter::inside_clips(const Rect rect) const noexcept {
    if (state_.clip.unknown || state_.transform_depth > 0U) return false;
    if (!state_.clip.set) return true;
    const Rect placed{rect.x + state_.origin.x, rect.y + state_.origin.y, rect.width, rect.height};
    const bool inside = placed.x >= state_.clip.bounds.x && placed.y >= state_.clip.bounds.y &&
                        placed.x + placed.width <= state_.clip.bounds.x + state_.clip.bounds.width &&
                        placed.y + placed.height <= state_.clip.bounds.y + state_.clip.bounds.height;
    return inside;
}

void RecordingPainter::resume_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept {
    stamp_pending();
    commands_.swap(storage);
    links_.swap(links);
    storage.clear();
    links.clear();
    state_.stamped = commands_.size();
}

std::uint32_t RecordingPainter::append_link(const bool is_clip, const Point offset, const Rect rect) {
    DisplayStateLink link{};
    link.parent = state_.chain;
    link.is_clip = is_clip;
    link.offset = offset;
    link.rect = rect;
    link.depth = state_.chain == no_state_link ? 1U : links_[state_.chain].depth + 1U;
    if (state_.chain != no_state_link) {
        const DisplayStateLink& parent = links_[state_.chain];
        link.translate_parent = parent.is_clip ? parent.translate_parent : state_.chain;
    }
    link.total_offset = state_.fold.offset;
    link.total_clip = state_.fold.clip;
    link.clipped = state_.fold.clipped;
    links_.push_back(link);
    return static_cast<std::uint32_t>(links_.size() - 1U);
}

void RecordingPainter::translate(Point offset) {
    stamp_pending();
    state_.origin = Point{state_.origin.x + offset.x, state_.origin.y + offset.y};
    if (!state_.folded) {
        DisplayCommand command;
        command.operation = DisplayOperation::translate;
        ++state_.state_commands;
        command.first = offset;
        commands_.push_back(std::move(command));
        return;
    }
    // Folded (K-1b): a link of the chain, its argument kept; the derived
    // sum beside it.
    state_.fold.offset = Point{state_.fold.offset.x + offset.x, state_.fold.offset.y + offset.y};
    state_.chain = append_link(false, offset, Rect{});
}

void RecordingPainter::clip_rect(Rect rect) {
    if (state_.save_depth == 0U) state_.clipped = true;
    note_clip(rect);
    stamp_pending();
    if (!state_.folded) {
        DisplayCommand command;
        command.operation = DisplayOperation::clip_rect;
        ++state_.state_commands;
        command.rect = rect;
        commands_.push_back(std::move(command));
        return;
    }
    // Folded (K-1b): a link of the chain, its rectangle kept; the derived
    // intersection beside it.
    const Rect placed{rect.x + state_.fold.offset.x, rect.y + state_.fold.offset.y, rect.width, rect.height};
    state_.fold.clip = state_.fold.clipped ? Rect::intersection(state_.fold.clip, placed) : placed;
    state_.fold.clipped = true;
    state_.chain = append_link(true, Point{}, rect);
}

void RecordingPainter::clip_rounded_rect(Rect rect, double radius) {
    if (state_.save_depth == 0U) state_.clipped = true;
    note_clip(rect);
    stamp_pending();
    // A shaped clip's scope (K-1), ended by the restore that leaves this
    // save depth.
    DisplayCommand command;
    command.operation = DisplayOperation::clip_rounded_rect;
    command.rect = rect;
    command.scalar = radius;
    commands_.push_back(std::move(command));
    if (!state_.folded) {
        // Unfolded (K-1b): a state call, as before K-1.
        ++state_.state_commands;
        return;
    }
    open_recorded_scope();
    buffers_.shaped_scopes.push_back(ShapedScope{state_.save_depth, commands_.size() - 1U});
}

void RecordingPainter::clip_rounded_rect_corners(Rect rect, PaintCornerRadii radii) {
    if (state_.save_depth == 0U) state_.clipped = true;
    note_clip(rect);
    stamp_pending();
    DisplayCommand command;
    command.operation = DisplayOperation::clip_rounded_rect_corners;
    command.rect = rect;
    command.first = Point{radii.top_left, radii.top_right};
    command.second = Point{radii.bottom_right, radii.bottom_left};
    commands_.push_back(std::move(command));
    if (!state_.folded) {
        // Unfolded (K-1b): a state call, as before K-1.
        ++state_.state_commands;
        return;
    }
    open_recorded_scope();
    buffers_.shaped_scopes.push_back(ShapedScope{state_.save_depth, commands_.size() - 1U});
}

void RecordingPainter::fill_rect(Rect rect, Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::fill_rect;
    command.rect = rect;
    command.color = color;
    commands_.push_back(std::move(command));
    note_opaque_fill(rect, color);
}

void RecordingPainter::fill_rounded_rect(Rect rect, double radius, Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::fill_rounded_rect;
    command.rect = rect;
    command.color = color;
    command.scalar = radius;
    commands_.push_back(std::move(command));
    // Its straight parts: the cross the corners leave whole.
    note_rounded_cross(rect, std::isfinite(radius) ? std::max(radius, 0.0) : rect.width + rect.height, color);
}

void RecordingPainter::stroke_rect(Rect rect, Color color, double width) {
    DisplayCommand command;
    command.operation = DisplayOperation::stroke_rect;
    command.rect = rect;
    command.color = color;
    command.scalar = width;
    commands_.push_back(std::move(command));
}

void RecordingPainter::stroke_rounded_rect(Rect rect, double radius, Color color,
                                           double width) {
    DisplayCommand command;
    command.operation = DisplayOperation::stroke_rounded_rect;
    command.rect = rect;
    command.color = color;
    command.scalar = radius;
    command.secondary_scalar = width;
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_linear_gradient(
    Rect rect, Point start, Point end,
    std::span<const GradientStop> stops) {
    if (!valid_gradient_stops(stops)) {
        throw std::invalid_argument("display gradient stops are invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_linear_gradient;
    command.rect = rect;
    command.first = start;
    command.second = end;
    command.gradient_stops.assign(stops.begin(), stops.end());
    give_cache(command, buffers_.previous_gradients, state_.gradient_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_linear_gradient_spread(
    Rect rect, Point start, Point end,
    std::span<const GradientStop> stops, GradientSpreadMode spread) {
    if (!valid_gradient_stops(stops) ||
        (spread != GradientSpreadMode::pad &&
         spread != GradientSpreadMode::repeat &&
         spread != GradientSpreadMode::reflect)) {
        throw std::invalid_argument("display gradient spread is invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_linear_gradient_spread;
    command.rect = rect;
    command.first = start;
    command.second = end;
    command.gradient_stops.assign(stops.begin(), stops.end());
    command.gradient_spread = spread;
    give_cache(command, buffers_.previous_gradients, state_.gradient_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_radial_gradient(
    Rect rect, Point center, Size radii,
    std::span<const GradientStop> stops) {
    if (!valid_gradient_stops(stops)) {
        throw std::invalid_argument("display gradient stops are invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_radial_gradient;
    command.rect = rect;
    command.first = center;
    command.second = {radii.width, radii.height};
    command.gradient_stops.assign(stops.begin(), stops.end());
    give_cache(command, buffers_.previous_gradients, state_.gradient_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_radial_gradient_spread(
    Rect rect, Point center, Size radii,
    std::span<const GradientStop> stops, GradientSpreadMode spread) {
    if (!valid_gradient_stops(stops) ||
        (spread != GradientSpreadMode::pad &&
         spread != GradientSpreadMode::repeat &&
         spread != GradientSpreadMode::reflect)) {
        throw std::invalid_argument("display gradient spread is invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_radial_gradient_spread;
    command.rect = rect;
    command.first = center;
    command.second = {radii.width, radii.height};
    command.gradient_stops.assign(stops.begin(), stops.end());
    command.gradient_spread = spread;
    give_cache(command, buffers_.previous_gradients, state_.gradient_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_focal_radial_gradient(Rect rect, Point center, Size radii, Point focus,
                                                  std::span<const GradientStop> stops,
                                                  GradientSpreadMode spread) {
    if (!valid_gradient_stops(stops) ||
        (spread != GradientSpreadMode::pad &&
         spread != GradientSpreadMode::repeat &&
         spread != GradientSpreadMode::reflect)) {
        throw std::invalid_argument("display gradient spread is invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_focal_radial_gradient;
    command.rect = rect;
    command.first = center;
    command.second = {radii.width, radii.height};
    command.scalar = focus.x;
    command.secondary_scalar = focus.y;
    command.gradient_stops.assign(stops.begin(), stops.end());
    command.gradient_spread = spread;
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_box_shadow(Rect rect, double corner_radius,
                                       Point offset, double blur_radius,
                                       double spread, Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_box_shadow;
    command.rect = rect;
    command.first = offset;
    command.color = color;
    command.scalar = corner_radius;
    command.secondary_scalar = blur_radius;
    command.tertiary_scalar = spread;
    command.retained_cache = inherited_cache(command, buffers_.previous_shadows, state_.shadow_ordinal);
    if (!command.retained_cache) command.retained_cache = gui_forms::detail::make_library_shared<RetainedDrawCache>();
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_retained_box_shadow(
    const Rect rect, const double corner_radius, const Point offset, const double blur_radius,
    const double spread, const Color color, const std::shared_ptr<RetainedDrawCache>& cache) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_box_shadow;
    command.rect = rect;
    command.first = offset;
    command.color = color;
    command.scalar = corner_radius;
    command.secondary_scalar = blur_radius;
    command.tertiary_scalar = spread;
    command.retained_cache = cache;
    // The caller's cache wins; the ordinal still counts this shadow, so the
    // ones after it pair with the previous chunk's in order.
    const std::shared_ptr<RetainedDrawCache> inherited =
        inherited_cache(command, buffers_.previous_shadows, state_.shadow_ordinal);
    if (!command.retained_cache) command.retained_cache = inherited;
    if (!command.retained_cache) command.retained_cache = gui_forms::detail::make_library_shared<RetainedDrawCache>();
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_inset_box_shadow(
    Rect rect, double corner_radius, Point offset, double blur_radius,
    double spread, Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_inset_box_shadow;
    command.rect = rect;
    command.first = offset;
    command.color = color;
    command.scalar = corner_radius;
    command.secondary_scalar = blur_radius;
    command.tertiary_scalar = spread;
    give_cache(command, buffers_.previous_inset_shadows, state_.inset_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_line(Point from, Point to, Color color, double width) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_line;
    command.first = from;
    command.second = to;
    command.color = color;
    command.scalar = width;
    commands_.push_back(std::move(command));
}

namespace {

// A batched command with an empty payload of its own: the caller fills the
// spans and style it names.
DisplayCommand marks_command(DisplayOperation operation, std::shared_ptr<DisplayMarks>& marks) {
    marks = gui_forms::detail::make_library_shared<DisplayMarks>();
    DisplayCommand command;
    command.operation = operation;
    return command;
}

} // namespace

void RecordingPainter::stroke_polyline(std::span<const Point> points, const StrokeStyle& style) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::stroke_polyline, marks);
    (*marks).points.assign(points.begin(), points.end());
    (*marks).stroke = style;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_polygon(std::span<const Point> points, Color color, PolygonFillRule rule) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_polygon, marks);
    (*marks).points.assign(points.begin(), points.end());
    (*marks).fill_rule = rule;
    command.color = color;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

// The path is recorded as given; validation happens where it is drawn, so a
// replay refuses exactly what a direct call refuses.
void RecordingPainter::fill_path(PaintPathView path, Color color, PolygonFillRule rule) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_path, marks);
    (*marks).path_verbs.assign(path.verbs.begin(), path.verbs.end());
    (*marks).points.assign(path.points.begin(), path.points.end());
    (*marks).fill_rule = rule;
    command.color = color;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::clip_path(PaintPathView path, PolygonFillRule rule) {
    if (state_.save_depth == 0U) state_.clipped = true;
    stamp_pending();
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::clip_path, marks);
    (*marks).path_verbs.assign(path.verbs.begin(), path.verbs.end());
    (*marks).points.assign(path.points.begin(), path.points.end());
    (*marks).fill_rule = rule;
    // The clip's extent for the readers that follow clips as rectangles
    // (the backplane, inspection): the path's bounds, empty when invalid.
    command.rect = paint_path_bounds(path);
    note_clip(command.rect);
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
    if (!state_.folded) {
        // Unfolded (K-1b): a state call, as before K-1.
        ++state_.state_commands;
        return;
    }
    open_recorded_scope();
    buffers_.shaped_scopes.push_back(ShapedScope{state_.save_depth, commands_.size() - 1U});
}

void RecordingPainter::stroke_path(PaintPathView path, const StrokeStyle& style) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::stroke_path, marks);
    (*marks).path_verbs.assign(path.verbs.begin(), path.verbs.end());
    (*marks).points.assign(path.points.begin(), path.points.end());
    (*marks).stroke = style;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_band(std::span<const Point> upper, std::span<const Point> lower, Color color) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_band, marks);
    (*marks).points.assign(upper.begin(), upper.end());
    (*marks).lower_points.assign(lower.begin(), lower.end());
    command.color = color;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_rects(std::span<const Rect> rects, Color color) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_rects, marks);
    (*marks).rects.assign(rects.begin(), rects.end());
    command.color = color;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
    for (const Rect rect : rects) note_opaque_fill(rect, color);
}

void RecordingPainter::fill_rects_each(std::span<const Rect> rects, std::span<const Color> colors) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_rects_each, marks);
    (*marks).rects.assign(rects.begin(), rects.end());
    (*marks).colors.assign(colors.begin(), colors.end());
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::stroke_segments(std::span<const PaintSegment> segments, const StrokeStyle& style) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::stroke_segments, marks);
    (*marks).segments.assign(segments.begin(), segments.end());
    (*marks).stroke = style;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_markers(std::span<const Point> centers, const MarkerStyle& style) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::draw_markers, marks);
    (*marks).points.assign(centers.begin(), centers.end());
    (*marks).marker = style;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_conic_gradient(Rect rect, Point center, double start_degrees,
                                           std::span<const GradientStop> stops) {
    if (!valid_gradient_stops(stops)) {
        throw std::invalid_argument("display gradient stops are invalid");
    }
    DisplayCommand command;
    command.operation = DisplayOperation::fill_conic_gradient;
    command.rect = rect;
    command.first = center;
    command.scalar = start_degrees;
    command.gradient_stops.assign(stops.begin(), stops.end());
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_checker(Rect rect, const CheckerPattern& pattern) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_checker, marks);
    (*marks).checker = pattern;
    command.rect = rect;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_grid_pattern(Rect rect, const GridPattern& pattern) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_grid_pattern, marks);
    (*marks).grid = pattern;
    command.rect = rect;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_hatch(Rect rect, const HatchPattern& pattern) {
    std::shared_ptr<DisplayMarks> marks;
    DisplayCommand command = marks_command(DisplayOperation::fill_hatch, marks);
    command.rect = rect;
    (*marks).hatch = pattern;
    command.marks = std::move(marks);
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::fill_rounded_rect_corners;
    command.rect = rect;
    command.first = Point{radii.top_left, radii.top_right};
    command.second = Point{radii.bottom_right, radii.bottom_left};
    command.color = color;
    commands_.push_back(std::move(command));
    // Its straight parts, by the largest corner: the cross every corner
    // leaves whole.
    const double largest = std::max({radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left, 0.0});
    note_rounded_cross(rect, std::isfinite(largest) ? largest : rect.width + rect.height, color);
}

void RecordingPainter::stroke_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color, double width) {
    DisplayCommand command;
    command.operation = DisplayOperation::stroke_rounded_rect_corners;
    command.rect = rect;
    command.first = Point{radii.top_left, radii.top_right};
    command.second = Point{radii.bottom_right, radii.bottom_left};
    command.color = color;
    command.scalar = width;
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_text_utf8(Point origin,
                                      std::string_view text,
                                      FontSpec font,
                                      Color color) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_text_utf8;
    command.first = origin;
    command.color = color;
    command.font = font;
    command.text.assign(text);
    command.retained_cache = inherited_cache(command, buffers_.previous_text, state_.text_ordinal);
    if (!command.retained_cache) command.retained_cache = gui_forms::detail::make_library_shared<RetainedDrawCache>();
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_retained_text_utf8(
    const Point origin, const std::string_view text, const FontSpec font,
    const Color color, const std::shared_ptr<RetainedDrawCache>& cache) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_text_utf8;
    command.first = origin;
    command.color = color;
    command.font = font;
    command.text.assign(text);
    command.retained_cache = cache;
    // As draw_retained_box_shadow: the caller's cache wins, and the ordinal
    // counts this run.
    const std::shared_ptr<RetainedDrawCache> inherited =
        inherited_cache(command, buffers_.previous_text, state_.text_ordinal);
    if (!command.retained_cache) command.retained_cache = inherited;
    if (!command.retained_cache) command.retained_cache = gui_forms::detail::make_library_shared<RetainedDrawCache>();
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_turned_text_utf8(const Point origin, const std::string_view text,
                                             const FontSpec font, const Color color,
                                             const TextOrientation orientation) {
    if (orientation == TextOrientation::horizontal) {
        draw_text_utf8(origin, text, font, color);
        return;
    }
    DisplayCommand command;
    command.operation = DisplayOperation::draw_text_utf8;
    command.first = origin;
    command.color = color;
    command.font = font;
    command.text.assign(text);
    command.text_orientation = orientation;
    give_cache(command, buffers_.previous_text, state_.text_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_rotated_text_utf8(const Point anchor, const std::string_view text, const FontSpec font,
                                              const Color color, const double degrees) {
    if (!std::isfinite(degrees)) return;
    if (degrees == 0.0) {
        draw_text_utf8(anchor, text, font, color);
        return;
    }
    DisplayCommand command;
    command.operation = DisplayOperation::draw_text_utf8;
    command.first = anchor;
    command.color = color;
    command.font = font;
    command.text.assign(text);
    command.text_degrees = degrees;
    give_cache(command, buffers_.previous_text, state_.text_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

Size RecordingPainter::measure_text_utf8(std::string_view text,
                                         FontSpec font) {
    return resolve_text_layout_utf8(text, font).logical_size;
}

ResolvedTextLayout RecordingPainter::resolve_text_layout_utf8(
    std::string_view text, FontSpec font) {
    return state_.text_metrics != nullptr
        ? (*state_.text_metrics).resolve_text_layout_utf8(text, font)
        : estimate_text_layout_utf8(text, font);
}

TextExtent RecordingPainter::measure_text_extent_utf8(
    std::string_view text, FontSpec font) {
    if (state_.text_metrics == nullptr) return text_extent_of(estimate_text_layout_utf8(text, font));
    const TextExtent extent = (*state_.text_metrics).measure_text_extent_utf8(text, font);
    return extent;
}

TextResolutionStatus RecordingPainter::fill_line_break_opportunities_utf8(
    std::string_view text, std::span<LineBreakOpportunity> opportunities) {
    if (state_.text_metrics == nullptr) return estimate_line_break_opportunities_utf8(text, opportunities);
    const TextResolutionStatus status =
        (*state_.text_metrics).fill_line_break_opportunities_utf8(text, opportunities);
    return status;
}

TextResolutionStatus RecordingPainter::fill_cluster_advances_utf8(
    std::string_view text, FontSpec font, std::span<double> advances) {
    if (state_.text_metrics == nullptr) return estimate_cluster_advances_utf8(text, font, advances);
    const TextResolutionStatus status = (*state_.text_metrics).fill_cluster_advances_utf8(text, font, advances);
    return status;
}

bool RecordingPainter::refuses_image(ImageId image) noexcept {
    if (state_.images == nullptr || image.value == 0U) return false;
    if ((*state_.images).find(image).present()) return false;
    if (state_.stale_image_draws == 0U) state_.first_stale_image = image;
    state_.stale_image_draws = state_.stale_image_draws + 1U;
    return true;
}

std::uint64_t RecordingPainter::image_revision_of(const ImageId image) const noexcept {
    if (state_.images == nullptr || image.value == 0U) return 0U;
    const stxlib::Optional<ImageResourceView> found = (*state_.images).find(image);
    const ImageResourceView* const view = found.value();
    const std::uint64_t revision = view == nullptr ? 0U : (*view).content_hash;
    return revision;
}

std::unique_ptr<ShapingWorkspace> RecordingPainter::create_shaping_workspace() {
    if (state_.text_metrics == nullptr) return nullptr;
    std::unique_ptr<ShapingWorkspace> workspace = (*state_.text_metrics).create_shaping_workspace();
    return workspace;
}

TextExtent RecordingPainter::shape_in_workspace_utf8(ShapingWorkspace& workspace, std::string_view text,
                                                     FontSpec font) {
    if (state_.text_metrics == nullptr) return TextMetricsProvider::shape_in_workspace_utf8(workspace, text, font);
    const TextExtent extent = (*state_.text_metrics).shape_in_workspace_utf8(workspace, text, font);
    return extent;
}

void RecordingPainter::draw_image(ImageId image, Rect destination, double opacity) {
    if (refuses_image(image)) return;
    DisplayCommand command;
    command.operation = DisplayOperation::draw_image;
    command.rect = destination;
    command.image = image;
    command.image_revision = image_revision_of(image);
    command.scalar = opacity;
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_live_surface(std::shared_ptr<LiveSurface> surface,
                                         Rect destination, double opacity) {
    DisplayCommand command;
    command.operation = DisplayOperation::draw_live_surface;
    state_.live_surface_drawn = true;
    command.live_surface = std::move(surface);
    command.rect = destination;
    command.scalar = opacity;
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_part_raster(const std::shared_ptr<const PartRaster>& raster, Point origin,
                                        double opacity) {
    if (!raster) return;
    const DeviceExtent extent = (*raster).extent();
    const double scale = (*raster).scale().value;
    DisplayCommand command;
    command.operation = DisplayOperation::draw_part_raster;
    command.part_raster = raster;
    command.first = origin;
    command.rect = {origin.x, origin.y, static_cast<double>(extent.width) / scale,
                    static_cast<double>(extent.height) / scale};
    command.scalar = opacity;
    give_cache(command, buffers_.previous_part_images, state_.part_image_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::adopt_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept {
    // The lent list's commands and chains end; their capacity becomes this
    // recording's.
    stamp_pending();
    storage.clear();
    links.clear();
    commands_.swap(storage);
    links_.swap(links);
    state_.stamped = commands_.size();
}

void RecordingPainter::require_prepared_text() const {
    if (state_.prepared_failure) throw PreparedTextPaintFailure(*state_.prepared_failure);
}

void RecordingPainter::release_commands(DisplayCommandList& storage, DisplayStateLinks& links) noexcept {
    // What it holds carries its state before it goes.
    stamp_pending();
    storage.swap(commands_);
    links.swap(links_);
    commands_.clear();
    links_.clear();
    state_.stamped = 0U;
}

void RecordingPainter::draw_surface_material(Rect bounds, const SurfaceMaterial& authored) {
    if (state_.deferring_materials && state_.raster_scale && material_painting(authored) != MaterialPainting::layers) {
        // Kept as the call: a draw_part_raster with the material and its box
        // and no raster, which a replay draws through
        // draw_baked_surface_material, and so draw_surface_material.
        DisplayCommand command;
        command.operation = DisplayOperation::draw_part_raster;
        command.first = Point{bounds.x, bounds.y};
        command.second = Point{bounds.width, bounds.height};
        command.secondary_scalar = 0.0;
        command.scalar = 1.0;
        command.surface_material = gui_forms::detail::make_library_shared<const SurfaceMaterial>(authored);
        give_cache(command, buffers_.previous_call_materials, state_.call_material_ordinal,
                   std::shared_ptr<RetainedDrawCache>{});
        commands_.push_back(std::move(command));
        ++state_.deferred_materials;
        return;
    }
    if (!state_.raster_scale || material_painting(authored) == MaterialPainting::layers) {
        paint_material_layers(*this, bounds, authored);
        return;
    }
    const std::optional<SurfaceMaterial> stripped = material_as_painted(authored);
    const SurfaceMaterial& material = stripped ? *stripped : authored;
    const Size box{bounds.width, bounds.height};
    // The previous chunk's raster at this ordinal, when it was baked from
    // the same material over a box of the same size at the same scale.
    std::shared_ptr<const PartRaster> raster{};
    std::shared_ptr<const SurfaceMaterial> kept{};
    const std::size_t at = state_.material_ordinal;
    ++state_.material_ordinal;
    if (state_.previous && at < buffers_.previous_materials.size()) {
        const DisplayCommand& previous = (*state_.previous).commands()[buffers_.previous_materials[at]];
        const bool same = previous.part_raster && (*previous.part_raster).scale() == *state_.raster_scale &&
                          previous.second.x == box.width && previous.second.y == box.height &&
                          *previous.surface_material == material;
        if (same) {
            raster = previous.part_raster;
            kept = previous.surface_material;
        }
    }
    const double outset = material_raster_outset(material);
    if (!raster) {
        raster = bake_material_raster(material, box, *state_.raster_scale, outset);
        if (!raster) {
            paint_material_layers(*this, bounds, authored);
            return;
        }
        kept = gui_forms::detail::make_library_shared<const SurfaceMaterial>(material);
    }
    draw_part_raster(raster, Point{bounds.x - outset, bounds.y - outset}, 1.0);
    DisplayCommand& recorded = commands_.back();
    // A baked material draws from its own raster: no part image (K-2).
    recorded.retained_cache.reset();
    if (state_.part_image_ordinal > 0U) --state_.part_image_ordinal;
    recorded.surface_material = std::move(kept);
    recorded.second = Point{box.width, box.height};
    recorded.secondary_scalar = outset;
}

void RecordingPainter::draw_baked_surface_material(Rect bounds,
                                                   const std::shared_ptr<const SurfaceMaterial>& material,
                                                   const std::shared_ptr<const PartRaster>& raster,
                                                   double outset) {
    if (!material) return;
    if (!raster) {
        draw_surface_material(bounds, *material);
        return;
    }
    // Counted as a material raster, so the ones recorded after it pair with
    // the previous chunk's in order.
    ++state_.material_ordinal;
    draw_part_raster(raster, Point{bounds.x - outset, bounds.y - outset}, 1.0);
    DisplayCommand& recorded = commands_.back();
    recorded.retained_cache.reset();
    if (state_.part_image_ordinal > 0U) --state_.part_image_ordinal;
    recorded.surface_material = material;
    recorded.second = Point{bounds.width, bounds.height};
    recorded.secondary_scalar = outset;
}

void RecordingPainter::draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, Rect destination,
                                               double opacity) {
    if (!raster) return;
    DisplayCommand command;
    command.operation = DisplayOperation::draw_part_raster_scaled;
    command.part_raster = raster;
    command.first = Point{destination.x, destination.y};
    command.rect = destination;
    command.scalar = opacity;
    give_cache(command, buffers_.previous_part_images, state_.part_image_ordinal, std::shared_ptr<RetainedDrawCache>{});
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_image_region(ImageId image, Rect source,
                                          Rect destination, double opacity) {
    if (refuses_image(image)) return;
    DisplayCommand command;
    command.operation = DisplayOperation::draw_image_region;
    command.first = {source.x, source.y};
    command.second = {source.width, source.height};
    command.rect = destination;
    command.image = image;
    command.image_revision = image_revision_of(image);
    command.scalar = opacity;
    commands_.push_back(std::move(command));
}

void RecordingPainter::draw_image_region_sampled(
    ImageId image, Rect source, Rect destination, ImageSampling sampling,
    double opacity) {
    if (refuses_image(image)) return;
    DisplayCommand command;
    command.operation = DisplayOperation::draw_image_region_sampled;
    command.first = {source.x, source.y};
    command.second = {source.width, source.height};
    command.rect = destination;
    command.image = image;
    command.image_revision = image_revision_of(image);
    command.image_sampling = sampling;
    command.scalar = opacity;
    commands_.push_back(std::move(command));
}

void RecordingPainter::fill_image_pattern(
    ImageId image, Size source_pixel_size, Rect destination,
    Size logical_tile_size, ImagePatternWrap wrap, double opacity) {
    if (refuses_image(image)) return;
    DisplayCommand command;
    command.operation = DisplayOperation::fill_image_pattern;
    command.first = {source_pixel_size.width, source_pixel_size.height};
    command.second = {logical_tile_size.width, logical_tile_size.height};
    command.rect = destination;
    command.image = image;
    command.image_revision = image_revision_of(image);
    command.scalar = opacity;
    command.image_pattern_wrap = wrap;
    commands_.push_back(std::move(command));
}

void RecordingPainter::begin_group(const PaintGroup& group) {
    // A copy group replaces what lies beneath it, transparent included; an
    // effect may make what it covers translucent.
    if (group.composite == PaintGroupComposite::copy || group.effect) {
        state_.opaque_cover.reset();
        state_.automatic_cover_refused = true;
    }
    OpenGroup opened{};
    opened.save_depth = state_.save_depth;
    if (state_.group_depth >= maximum_paint_group_depth) {
        // Refused by name: drawn without isolation, limited to its bounds.
        buffers_.open_groups.reserve(buffers_.open_groups.size() + 1U);
        save();
        clip_rect(group.bounds);
        opened.kind = OpenScope::refused_group;
        opened.save_depth = state_.save_depth;
        buffers_.open_groups.push_back(opened);
        state_.group_refusals = state_.group_refusals + 1U;
        return;
    }
    stamp_pending();
    DisplayCommand command;
    command.operation = DisplayOperation::begin_group;
    command.rect = group.bounds;
    command.scalar = group.opacity;
    command.secondary_scalar = static_cast<double>(group.composite);
    command.tertiary_scalar = group.isolated ? 1.0 : 0.0;
    command.group_effect = group.effect;
    buffers_.open_groups.reserve(buffers_.open_groups.size() + 1U);
    commands_.push_back(std::move(command));
    open_recorded_scope();
    opened.begin = commands_.size() - 1U;
    buffers_.open_groups.push_back(opened);
    state_.group_depth = state_.group_depth + 1U;
}

void RecordingPainter::end_group() {
    if (buffers_.open_groups.empty()) {
        throw std::logic_error("GUI.Forms paint group ended without one begun");
    }
    const OpenGroup closing = buffers_.open_groups.back();
    if (closing.kind != OpenScope::group && closing.kind != OpenScope::refused_group) {
        throw std::logic_error("GUI.Forms paint group ended with a transform group open inside it");
    }
    if (closing.save_depth != state_.save_depth) {
        throw std::logic_error("GUI.Forms paint group has unbalanced saves inside it");
    }
    buffers_.open_groups.pop_back();
    if (closing.kind == OpenScope::refused_group) {
        restore();
        return;
    }
    stamp_pending();
    // A shaped clip issued inside the group at its own depth ends with it.
    close_shaped_clips(closing.begin);
    record_scope_end(DisplayOperation::end_group, closing.begin);
    state_.group_depth = state_.group_depth - 1U;
}

void RecordingPainter::begin_transform(const PaintTransformGroup& group) {
    OpenGroup opened{};
    opened.origin = state_.origin;
    const bool refused = state_.refused_transforms_open > 0U || state_.transform_depth >= maximum_paint_transform_depth ||
                         !valid_paint_transform(group.transform);
    if (refused) {
        // Refused by name: nothing inside draws.
        buffers_.open_groups.reserve(buffers_.open_groups.size() + 1U);
        save();
        clip_rect(Rect{});
        opened.kind = OpenScope::refused_transform;
        opened.save_depth = state_.save_depth;
        buffers_.open_groups.push_back(opened);
        state_.refused_transforms_open = state_.refused_transforms_open + 1U;
        state_.transform_refusals = state_.transform_refusals + 1U;
        return;
    }
    stamp_pending();
    DisplayCommand command;
    command.operation = DisplayOperation::begin_transform;
    command.rect = group.bounds;
    command.first = Point{group.transform.xx, group.transform.yx};
    command.second = Point{group.transform.xy, group.transform.yy};
    command.scalar = group.transform.dx;
    command.secondary_scalar = group.transform.dy;
    opened.kind = OpenScope::transform;
    opened.save_depth = state_.save_depth;
    buffers_.open_groups.reserve(buffers_.open_groups.size() + 1U);
    buffers_.transform_folds.reserve(buffers_.transform_folds.size() + 1U);
    commands_.push_back(std::move(command));
    open_recorded_scope();
    opened.begin = commands_.size() - 1U;
    buffers_.open_groups.push_back(opened);
    // Inside, the content coordinates: the folded state begins as none.
    buffers_.transform_folds.push_back(state_.fold);
    buffers_.transform_chains.push_back(state_.chain);
    state_.fold = FoldedState{};
    state_.chain = no_state_link;
    state_.transform_depth = state_.transform_depth + 1U;
    state_.origin = Point{state_.origin.x + group.transform.dx, state_.origin.y + group.transform.dy};
}

void RecordingPainter::end_transform() {
    if (buffers_.open_groups.empty()) {
        throw std::logic_error("GUI.Forms transform group ended without one begun");
    }
    const OpenGroup closing = buffers_.open_groups.back();
    if (closing.kind != OpenScope::transform && closing.kind != OpenScope::refused_transform) {
        throw std::logic_error("GUI.Forms transform group ended with a paint group open inside it");
    }
    if (closing.save_depth != state_.save_depth) {
        throw std::logic_error("GUI.Forms transform group has unbalanced saves inside it");
    }
    buffers_.open_groups.pop_back();
    if (closing.kind == OpenScope::refused_transform) {
        state_.refused_transforms_open = state_.refused_transforms_open - 1U;
        restore();
        return;
    }
    stamp_pending();
    close_shaped_clips(closing.begin);
    if (!buffers_.transform_folds.empty()) {
        state_.fold = buffers_.transform_folds.back();
        buffers_.transform_folds.pop_back();
        state_.chain = buffers_.transform_chains.back();
        buffers_.transform_chains.pop_back();
    }
    record_scope_end(DisplayOperation::end_transform, closing.begin);
    state_.transform_depth = state_.transform_depth - 1U;
    state_.origin = closing.origin;
}

// The retained calls (K-2): a transaction recording replays a chunk into
// itself. Each records exactly what the plain call records; the caller's
// cache then wins over the one the plain call gave (whose ordinal still
// counted the command).
void RecordingPainter::fill_retained_linear_gradient(const Rect rect, const Point start, const Point end,
                                                     const std::span<const GradientStop> stops,
                                                     const GradientSpreadMode spread,
                                                     const std::shared_ptr<RetainedDrawCache>& cache) {
    if (spread == GradientSpreadMode::pad) {
        fill_linear_gradient(rect, start, end, stops);
    } else {
        fill_linear_gradient_spread(rect, start, end, stops, spread);
    }
    if (cache) commands_.back().retained_cache = cache;
}

void RecordingPainter::fill_retained_radial_gradient(const Rect rect, const Point center, const Size radii,
                                                     const std::span<const GradientStop> stops,
                                                     const GradientSpreadMode spread,
                                                     const std::shared_ptr<RetainedDrawCache>& cache) {
    if (spread == GradientSpreadMode::pad) {
        fill_radial_gradient(rect, center, radii, stops);
    } else {
        fill_radial_gradient_spread(rect, center, radii, stops, spread);
    }
    if (cache) commands_.back().retained_cache = cache;
}

void RecordingPainter::draw_retained_inset_box_shadow(const Rect rect, const double corner_radius, const Point offset,
                                                      const double blur_radius, const double spread, const Color color,
                                                      const std::shared_ptr<RetainedDrawCache>& cache) {
    draw_inset_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
    if (cache) commands_.back().retained_cache = cache;
}

void RecordingPainter::draw_retained_oriented_text_utf8(const Point origin, const std::string_view text,
                                                        const FontSpec font, const Color color,
                                                        const TextOrientation orientation, const double degrees,
                                                        const std::shared_ptr<RetainedDrawCache>& cache) {
    const std::size_t before = commands_.size();
    if (degrees != 0.0) {
        draw_rotated_text_utf8(origin, text, font, color, degrees);
    } else if (orientation != TextOrientation::horizontal) {
        draw_turned_text_utf8(origin, text, font, color, orientation);
    } else {
        draw_retained_text_utf8(origin, text, font, color, cache);
        return;
    }
    if (cache && commands_.size() > before) commands_.back().retained_cache = cache;
}

void RecordingPainter::draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, const Point origin,
                                                 const double opacity,
                                                 const std::shared_ptr<RetainedDrawCache>& cache) {
    const std::size_t before = commands_.size();
    draw_part_raster(raster, origin, opacity);
    if (cache && commands_.size() > before) commands_.back().retained_cache = cache;
}

void RecordingPainter::draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster,
                                                        const Rect destination, const double opacity,
                                                        const std::shared_ptr<RetainedDrawCache>& cache) {
    const std::size_t before = commands_.size();
    draw_part_raster_scaled(raster, destination, opacity);
    if (cache && commands_.size() > before) commands_.back().retained_cache = cache;
}

void RecordingPainter::draw_retained_baked_surface_material(const Rect bounds,
                                                            const std::shared_ptr<const SurfaceMaterial>& material,
                                                            const std::shared_ptr<const PartRaster>& raster,
                                                            const double outset,
                                                            const std::shared_ptr<RetainedDrawCache>& cache) {
    const std::size_t before = commands_.size();
    draw_baked_surface_material(bounds, material, raster, outset);
    // A material kept as a call (no raster) keeps the caller's cache; a
    // baked one draws from its own raster.
    if (cache && !raster && commands_.size() > before) commands_.back().retained_cache = cache;
}

std::shared_ptr<const DisplayChunk> RecordingPainter::finish(
    std::uint64_t generation, PaintPlane plane, Rect logical_bounds) {
    if (state_.prepared_failure) throw PreparedTextPaintFailure(*state_.prepared_failure);
    if (state_.save_depth != 0U) {
        throw std::logic_error("GUI.Forms display chunk has an unbalanced painter save");
    }
    if (!buffers_.open_groups.empty()) {
        throw std::logic_error("GUI.Forms display chunk leaves a paint group open");
    }
    // Every command carries its state; shaped clips left open at the top
    // level end with the chunk.
    stamp_pending();
    close_shaped_clips(0U);
    // Folded: the state calls replay issues; unfolded: those recorded.
    if (state_.folded) state_.state_commands = static_cast<std::size_t>(folded_state_calls(commands_, links_));
    std::optional<Rect> cover = state_.opaque_cover;
    bool seamed = false;
    const bool explicit_holds = cover && (*cover).contains(logical_bounds);
    if (!explicit_holds && automatic_cover_holds(logical_bounds, seamed)) {
        cover = logical_bounds;
        // A rounded fill's arcs are antialiased where the chunk lies: its
        // cross is opaque on screen only at a device-aligned placement.
        if (state_.rounded_fill_noted) seamed = true;
    } else {
        seamed = false;
    }
    // Where it draws (E-2), measured with this recorder's own text metrics.
    const std::optional<Rect> extent =
        display_commands_extent(commands_, state_.folded, *this, buffers_.extent_levels);
    std::shared_ptr<DisplayChunk> chunk = gui_forms::detail::make_library_shared<DisplayChunk>(
        generation, plane, logical_bounds, std::move(commands_), cover, seamed, extent, state_.state_commands,
        state_.live_surface_drawn, state_.prepared_text_drawn, std::move(links_), state_.folded);
    // Its paint list (drawing plan, sub-plan 2), written before it is
    // shared and read-only after.
    const double device_scale = state_.raster_scale ? (*state_.raster_scale).value : 1.0;
    write_recorded_paint_list((*chunk).commands(), (*chunk).folded(), plane, extent, device_scale, *this,
                              (*chunk).writable_paint_list());
    return chunk;
}

void RecordingPainter::begin(TextMetricsProvider* const text_metrics,
                             const std::optional<DeviceScale> raster_scale) noexcept {
    commands_.clear();
    links_.clear();
    buffers_.clear();
    state_ = State{};
    state_.text_metrics = text_metrics;
    state_.raster_scale = raster_scale;
}

void RecordingPainter::reset(TextMetricsProvider* const text_metrics, const DeviceScale raster_scale) noexcept {
    begin(text_metrics, raster_scale);
}

void RecordingPainter::note_opaque_fill(const Rect rect, const Color color) {
    if (!state_.automatic_cover || state_.automatic_cover_refused || color.alpha != 255U) return;
    const bool top_level = state_.save_depth == 0U && buffers_.open_groups.empty() && !state_.clipped && state_.origin == Point{};
    if (!top_level || !rect.finite() || rect.empty()) return;
    if (!state_.largest_opaque_fill || rect.area() > (*state_.largest_opaque_fill).area()) state_.largest_opaque_fill = rect;
    if (state_.opaque_fills_overflowed) return;
    if (buffers_.opaque_fills.size() >= maximum_automatic_cover_fills) {
        state_.opaque_fills_overflowed = true;
        buffers_.opaque_fills.clear();
        return;
    }
    buffers_.opaque_fills.push_back(rect);
}

void RecordingPainter::note_rounded_cross(const Rect rect, const double corner, const Color color) {
    if (!state_.automatic_cover || state_.automatic_cover_refused || color.alpha != 255U) return;
    // The renderer snaps a rounded fill's bounds to device pixels but keeps
    // its corners antialiased, in device pixels of the corner radius: the
    // cross is whole pixels only when its bounds and the corner are whole
    // device pixels of the recording's scale. Otherwise the pixels where an
    // arc meets a straight edge are partly covered, and nothing is noted.
    const double scale = state_.raster_scale ? (*state_.raster_scale).value : 0.0;
    if (!rect.finite() || !std::isfinite(corner) || !whole_device_pixel(rect.left(), scale) ||
        !whole_device_pixel(rect.top(), scale) || !whole_device_pixel(rect.right(), scale) ||
        !whole_device_pixel(rect.bottom(), scale) || !whole_device_pixel(corner, scale)) {
        return;
    }
    const std::size_t before = buffers_.opaque_fills.size();
    const std::optional<Rect> largest = state_.largest_opaque_fill;
    note_opaque_fill(Rect{rect.x + corner, rect.y, rect.width - 2.0 * corner, rect.height}, color);
    note_opaque_fill(Rect{rect.x, rect.y + corner, rect.width, rect.height - 2.0 * corner}, color);
    if (buffers_.opaque_fills.size() != before || state_.largest_opaque_fill != largest || state_.opaque_fills_overflowed) {
        state_.rounded_fill_noted = true;
    }
}

bool RecordingPainter::automatic_cover_holds(const Rect bounds, bool& seamed) const {
    seamed = false;
    if (!state_.automatic_cover || state_.automatic_cover_refused || !state_.largest_opaque_fill) return false;
    if (!bounds.finite() || bounds.empty()) return false;
    if ((*state_.largest_opaque_fill).contains(bounds)) return true;
    if (state_.opaque_fills_overflowed || buffers_.opaque_fills.empty()) return false;
    // The grid every fill's edges cut the bounds into: each cell lies wholly
    // inside or wholly outside each fill.
    std::vector<double> xs{bounds.left(), bounds.right()};
    std::vector<double> ys{bounds.top(), bounds.bottom()};
    xs.reserve(2U + 2U * buffers_.opaque_fills.size());
    ys.reserve(2U + 2U * buffers_.opaque_fills.size());
    for (const Rect fill : buffers_.opaque_fills) {
        if (fill.left() > bounds.left() && fill.left() < bounds.right()) xs.push_back(fill.left());
        if (fill.right() > bounds.left() && fill.right() < bounds.right()) xs.push_back(fill.right());
        if (fill.top() > bounds.top() && fill.top() < bounds.bottom()) ys.push_back(fill.top());
        if (fill.bottom() > bounds.top() && fill.bottom() < bounds.bottom()) ys.push_back(fill.bottom());
    }
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    const std::size_t columns = xs.size() - 1U;
    const std::size_t rows = ys.size() - 1U;
    const std::size_t none = buffers_.opaque_fills.size();
    // Each cell's first holding fill; a cell no fill holds is no cover.
    std::vector<std::size_t> holder(columns * rows, none);
    for (std::size_t row = 0U; row < rows; ++row) {
        for (std::size_t column = 0U; column < columns; ++column) {
            const double centre_x = (xs[column] + xs[column + 1U]) * 0.5;
            const double centre_y = (ys[row] + ys[row + 1U]) * 0.5;
            for (std::size_t index = 0U; index < none; ++index) {
                const Rect fill = buffers_.opaque_fills[index];
                if (centre_x > fill.left() && centre_x < fill.right() && centre_y > fill.top() &&
                    centre_y < fill.bottom()) {
                    holder[row * columns + column] = index;
                    break;
                }
            }
            if (holder[row * columns + column] == none) return false;
        }
    }
    // Where two neighbouring cells lie in different fills and no one fill
    // holds both, two antialiased edges meet: opaque only when the seam lies
    // on a whole device pixel of the recording's scale.
    const double scale = state_.raster_scale ? (*state_.raster_scale).value : 0.0;
    for (std::size_t row = 0U; row < rows; ++row) {
        for (std::size_t column = 0U; column < columns; ++column) {
            const Rect here = buffers_.opaque_fills[holder[row * columns + column]];
            if (column + 1U < columns) {
                const Rect right = buffers_.opaque_fills[holder[row * columns + column + 1U]];
                const bool joined = here.right() > xs[column + 1U] || right.left() < xs[column + 1U];
                if (!joined) {
                    if (!whole_device_pixel(xs[column + 1U], scale)) return false;
                    seamed = true;
                }
            }
            if (row + 1U < rows) {
                const Rect below = buffers_.opaque_fills[holder[(row + 1U) * columns + column]];
                const bool joined = here.bottom() > ys[row + 1U] || below.top() < ys[row + 1U];
                if (!joined) {
                    if (!whole_device_pixel(ys[row + 1U], scale)) return false;
                    seamed = true;
                }
            }
        }
    }
    return true;
}

void RecordingPainter::mark_opaque_cover(const Rect rect) noexcept {
    const bool top_level = state_.save_depth == 0U && buffers_.open_groups.empty() && !state_.clipped && state_.origin == Point{};
    if (!top_level || rect.empty() || !rect.finite()) return;
    // Everything drawn since composites over the earlier cover, which stays
    // opaque: keep the larger of the two.
    if (state_.opaque_cover && (*state_.opaque_cover).area() >= rect.area()) return;
    state_.opaque_cover = rect;
}

} // namespace gui_forms::detail

#include "replay_display_chunk.hpp"
#include "../../text/prepared/prepared_storage.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace gui_forms::detail {

namespace {

// The per-corner radii a command keeps in `first` and `second`.
PaintCornerRadii recorded_radii(const DisplayCommand& command) noexcept {
    PaintCornerRadii radii{};
    radii.top_left = command.first.x;
    radii.top_right = command.first.y;
    radii.bottom_right = command.second.x;
    radii.bottom_left = command.second.y;
    return radii;
}

// Replays one batched mark or pattern; one without its payload draws
// nothing.
void replay_marks(const DisplayCommand& command, Painter& painter) {
    if (command.operation == DisplayOperation::fill_conic_gradient) {
        painter.fill_conic_gradient(command.rect, command.first, command.scalar, command.gradient_stops);
        return;
    }
    if (command.operation == DisplayOperation::fill_rounded_rect_corners) {
        painter.fill_rounded_rect_corners(command.rect, recorded_radii(command), command.color);
        return;
    }
    if (command.operation == DisplayOperation::stroke_rounded_rect_corners) {
        painter.stroke_rounded_rect_corners(command.rect, recorded_radii(command), command.color, command.scalar);
        return;
    }
    if (!command.marks) {
        // A clip without its path clips everything away, as a refused path
        // does, so it never shows what it was to hide.
        if (command.operation == DisplayOperation::clip_path) painter.clip_rect(Rect{});
        return;
    }
    const DisplayMarks& marks = *command.marks;
    switch (command.operation) {
    case DisplayOperation::stroke_polyline: painter.stroke_polyline(marks.points, marks.stroke); return;
    case DisplayOperation::fill_polygon: painter.fill_polygon(marks.points, command.color, marks.fill_rule); return;
    case DisplayOperation::fill_band: painter.fill_band(marks.points, marks.lower_points, command.color); return;
    case DisplayOperation::fill_rects: painter.fill_rects(marks.rects, command.color); return;
    case DisplayOperation::fill_rects_each: painter.fill_rects_each(marks.rects, marks.colors); return;
    case DisplayOperation::stroke_segments: painter.stroke_segments(marks.segments, marks.stroke); return;
    case DisplayOperation::draw_markers: painter.draw_markers(marks.points, marks.marker); return;
    case DisplayOperation::fill_checker: painter.fill_checker(command.rect, marks.checker); return;
    case DisplayOperation::fill_grid_pattern: painter.fill_grid_pattern(command.rect, marks.grid); return;
    case DisplayOperation::fill_path: painter.fill_path(marks.path(), command.color, marks.fill_rule); return;
    case DisplayOperation::stroke_path: painter.stroke_path(marks.path(), marks.stroke); return;
    case DisplayOperation::clip_path: painter.clip_path(marks.path(), marks.fill_rule); return;
    case DisplayOperation::fill_hatch: painter.fill_hatch(command.rect, marks.hatch); return;
    default:
        // Not a batched operation: replay_command handles it.
        return;
    }
}

// Replays one recorded command onto `painter`; `cached` passes a command's
// renderer cache to the retained calls (K-2: the painter reaches a
// command's products only through it), false for a specification replayed
// as calls (replay_specified_command), which pairs caches by its own
// ordinals.
void replay_command(const DisplayCommand& command, Painter& painter, const bool cached) {
    const bool retained = cached && command.retained_cache != nullptr;
    switch (command.operation) {
    case DisplayOperation::draw_prepared_text: {
        if (!command.prepared_text || !prepared_authority_current(*command.prepared_text, command.prepared_authority)) {
            throw PreparedTextPaintFailure(PreparedTextStatus::stale);
        }
        PreparedTextLayout layout = PreparedTextAccess::retained_layout(command.prepared_text);
        const PreparedTextPaintResult result = painter.draw_prepared_text(layout, command.prepared_authority,
            command.first, command.color);
        if (result.status != PreparedTextStatus::success || result.disposition == PreparedTextPaintDisposition::refused) {
            throw PreparedTextPaintFailure(result.status);
        }
        return;
    }
    case DisplayOperation::save: painter.save(); return;
    case DisplayOperation::restore: painter.restore(); return;
    case DisplayOperation::translate: painter.translate(command.first); return;
    case DisplayOperation::clip_rect: painter.clip_rect(command.rect); return;
    case DisplayOperation::clip_rounded_rect:
        painter.clip_rounded_rect(command.rect, command.scalar);
        return;
    case DisplayOperation::clip_rounded_rect_corners:
        painter.clip_rounded_rect_corners(command.rect, recorded_radii(command));
        return;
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
    case DisplayOperation::fill_rounded_rect_corners:
    case DisplayOperation::stroke_rounded_rect_corners:
    case DisplayOperation::fill_path:
    case DisplayOperation::stroke_path:
    case DisplayOperation::clip_path:
    case DisplayOperation::fill_hatch:
        replay_marks(command, painter);
        return;
    case DisplayOperation::fill_rect:
        painter.fill_rect(command.rect, command.color);
        return;
    case DisplayOperation::fill_rounded_rect:
        painter.fill_rounded_rect(command.rect, command.scalar,
                                  command.color);
        return;
    case DisplayOperation::stroke_rect:
        painter.stroke_rect(command.rect, command.color, command.scalar);
        return;
    case DisplayOperation::stroke_rounded_rect:
        painter.stroke_rounded_rect(command.rect, command.scalar,
                                    command.color,
                                    command.secondary_scalar);
        return;
    case DisplayOperation::fill_linear_gradient:
        if (retained) {
            painter.fill_retained_linear_gradient(command.rect, command.first, command.second, command.gradient_stops,
                                                  GradientSpreadMode::pad, command.retained_cache);
            return;
        }
        painter.fill_linear_gradient(command.rect, command.first, command.second, command.gradient_stops);
        return;
    case DisplayOperation::fill_linear_gradient_spread:
        if (retained) {
            painter.fill_retained_linear_gradient(command.rect, command.first, command.second, command.gradient_stops,
                                                  command.gradient_spread, command.retained_cache);
            return;
        }
        painter.fill_linear_gradient_spread(command.rect, command.first, command.second, command.gradient_stops,
                                            command.gradient_spread);
        return;
    case DisplayOperation::fill_radial_gradient:
        if (retained) {
            painter.fill_retained_radial_gradient(command.rect, command.first, Size{command.second.x, command.second.y},
                                                  command.gradient_stops, GradientSpreadMode::pad,
                                                  command.retained_cache);
            return;
        }
        painter.fill_radial_gradient(command.rect, command.first, {command.second.x, command.second.y},
                                     command.gradient_stops);
        return;
    case DisplayOperation::fill_radial_gradient_spread:
        if (retained) {
            painter.fill_retained_radial_gradient(command.rect, command.first, Size{command.second.x, command.second.y},
                                                  command.gradient_stops, command.gradient_spread,
                                                  command.retained_cache);
            return;
        }
        painter.fill_radial_gradient_spread(command.rect, command.first, Size{command.second.x, command.second.y},
                                            command.gradient_stops, command.gradient_spread);
        return;
    case DisplayOperation::fill_focal_radial_gradient:
        painter.fill_focal_radial_gradient(command.rect, command.first, Size{command.second.x, command.second.y},
                                           Point{command.scalar, command.secondary_scalar}, command.gradient_stops,
                                           command.gradient_spread);
        return;
    case DisplayOperation::draw_box_shadow:
        if (retained) {
            painter.draw_retained_box_shadow(
                command.rect, command.scalar, command.first,
                command.secondary_scalar, command.tertiary_scalar,
                command.color, command.retained_cache);
        } else {
            painter.draw_box_shadow(
                command.rect, command.scalar, command.first,
                command.secondary_scalar, command.tertiary_scalar,
                command.color);
        }
        return;
    case DisplayOperation::draw_inset_box_shadow:
        if (retained) {
            painter.draw_retained_inset_box_shadow(command.rect, command.scalar, command.first,
                                                   command.secondary_scalar, command.tertiary_scalar, command.color,
                                                   command.retained_cache);
            return;
        }
        painter.draw_inset_box_shadow(command.rect, command.scalar, command.first, command.secondary_scalar,
                                      command.tertiary_scalar, command.color);
        return;
    case DisplayOperation::draw_line:
        painter.draw_line(command.first, command.second, command.color,
                          command.scalar);
        return;
    case DisplayOperation::draw_text_utf8:
        if (retained) {
            painter.draw_retained_oriented_text_utf8(command.first, command.text, command.font, command.color,
                                                     command.text_orientation, command.text_degrees,
                                                     command.retained_cache);
        } else if (command.text_degrees != 0.0) {
            painter.draw_rotated_text_utf8(command.first, command.text, command.font, command.color,
                                           command.text_degrees);
        } else if (command.text_orientation != TextOrientation::horizontal) {
            painter.draw_turned_text_utf8(command.first, command.text, command.font,
                                          command.color, command.text_orientation);
        } else {
            painter.draw_text_utf8(command.first, command.text, command.font,
                                   command.color);
        }
        return;
    case DisplayOperation::draw_image:
        painter.draw_image(command.image, command.rect, command.scalar);
        return;
    case DisplayOperation::draw_live_surface:
        painter.draw_live_surface(
            command.live_surface, command.rect, command.scalar);
        return;
    case DisplayOperation::draw_part_raster:
        if (command.surface_material) {
            // A baked material: its box lies `outset` inside the raster.
            const double outset = command.secondary_scalar;
            const Rect box{command.first.x + outset, command.first.y + outset, command.second.x, command.second.y};
            if (retained) {
                painter.draw_retained_baked_surface_material(box, command.surface_material, command.part_raster,
                                                             outset, command.retained_cache);
                return;
            }
            painter.draw_baked_surface_material(box, command.surface_material, command.part_raster, outset);
            return;
        }
        if (retained) {
            painter.draw_retained_part_raster(command.part_raster, command.first, command.scalar,
                                              command.retained_cache);
            return;
        }
        painter.draw_part_raster(command.part_raster, command.first, command.scalar);
        return;
    case DisplayOperation::draw_part_raster_scaled:
        if (retained) {
            painter.draw_retained_part_raster_scaled(command.part_raster, command.rect, command.scalar,
                                                     command.retained_cache);
            return;
        }
        painter.draw_part_raster_scaled(command.part_raster, command.rect, command.scalar);
        return;
    case DisplayOperation::begin_group: {
        PaintGroup group{};
        group.bounds = command.rect;
        group.opacity = command.scalar;
        // The recording painter writes the enumerator; any other value
        // replays as source-over.
        const double composite = command.secondary_scalar;
        const bool known = composite >= 0.0 && composite <= static_cast<double>(paint_group_composite_last);
        group.composite = known ? static_cast<PaintGroupComposite>(static_cast<std::uint8_t>(composite))
                                : PaintGroupComposite::source_over;
        group.isolated = command.tertiary_scalar != 0.0;
        group.effect = command.group_effect;
        painter.begin_group(group);
        return;
    }
    case DisplayOperation::end_group:
        painter.end_group();
        return;
    case DisplayOperation::begin_transform: {
        PaintTransformGroup group{};
        group.bounds = command.rect;
        group.transform.xx = command.first.x;
        group.transform.yx = command.first.y;
        group.transform.xy = command.second.x;
        group.transform.yy = command.second.y;
        group.transform.dx = command.scalar;
        group.transform.dy = command.secondary_scalar;
        painter.begin_transform(group);
        return;
    }
    case DisplayOperation::end_transform:
        painter.end_transform();
        return;
    case DisplayOperation::draw_image_region:
        painter.draw_image_region(
            command.image,
            {command.first.x, command.first.y,
             command.second.x, command.second.y},
            command.rect, command.scalar);
        return;
    case DisplayOperation::draw_image_region_sampled:
        painter.draw_image_region_sampled(
            command.image,
            {command.first.x, command.first.y,
             command.second.x, command.second.y},
            command.rect, command.image_sampling, command.scalar);
        return;
    case DisplayOperation::fill_image_pattern:
        painter.fill_image_pattern(
            command.image, {command.first.x, command.first.y},
            command.rect, {command.second.x, command.second.y},
            command.image_pattern_wrap, command.scalar);
        return;
    }
    // An operation outside the enumeration has nothing to replay.
    return;
}

} // namespace

namespace {

// A prepared text drawn as replay_command draws it, or false (nothing
// drawn) where replay_command would throw.
bool replay_prepared_text_drawn(const DisplayCommand& command, Painter& painter) {
    if (!command.prepared_text || !prepared_authority_current(*command.prepared_text, command.prepared_authority)) {
        return false;
    }
    PreparedTextLayout layout = PreparedTextAccess::retained_layout(command.prepared_text);
    const PreparedTextPaintResult result =
        painter.draw_prepared_text(layout, command.prepared_authority, command.first, command.color);
    const bool drawn =
        result.status == PreparedTextStatus::success && result.disposition != PreparedTextPaintDisposition::refused;
    return drawn;
}

} // namespace

bool display_chunk_prepared_text_stale(const DisplayChunk& chunk) {
    if (!chunk.draws_prepared_text()) return false;
    for (const DisplayCommand& command : chunk.commands()) {
        if (command.operation != DisplayOperation::draw_prepared_text) continue;
        if (!command.prepared_text || !prepared_authority_current(*command.prepared_text, command.prepared_authority)) {
            return true;
        }
    }
    return false;
}

std::uint64_t replay_display_chunk_drawn(const DisplayChunk& chunk, Painter& painter, bool& stale) {
    stale = false;
    if (!chunk.draws_prepared_text()) return replay_display_chunk(chunk, painter);
    for (const DisplayCommand& command : chunk.commands()) {
        if (command.operation == DisplayOperation::draw_prepared_text) {
            if (!replay_prepared_text_drawn(command, painter)) stale = true;
            continue;
        }
        replay_command(command, painter, true);
    }
    return chunk.commands().size();
}

std::uint64_t replay_display_chunk(const DisplayChunk& chunk, Painter& painter) {
    for (const DisplayCommand& command : chunk.commands()) replay_command(command, painter, true);
    return chunk.commands().size();
}

std::uint64_t replay_legacy_commands(const DisplayChunk& chunk, const LegacyPayload& legacy, Painter& painter,
                                     bool& stale) {
    stale = false;
    const DisplayCommandList& commands = chunk.commands();
    const std::size_t end = std::min(static_cast<std::size_t>(legacy.end), commands.size());
    const std::size_t first = std::min(static_cast<std::size_t>(legacy.first), end);
    const bool tolerant = chunk.draws_prepared_text();
    // The item's resolved state, inside a save of its own.
    painter.save();
    if (legacy.state_offset.x != 0.0 || legacy.state_offset.y != 0.0) painter.translate(legacy.state_offset);
    if (legacy.state_clipped) painter.clip_rect(legacy.state_clip);
    // The range's own saves: how many it holds open.
    std::size_t open = 0U;
    for (std::size_t index = first; index < end; ++index) {
        const DisplayCommand& command = commands[index];
        if (command.operation == DisplayOperation::save) {
            ++open;
        } else if (command.operation == DisplayOperation::restore) {
            if (open == 0U) continue;
            --open;
        } else if (tolerant && command.operation == DisplayOperation::draw_prepared_text) {
            if (!replay_prepared_text_drawn(command, painter)) stale = true;
            continue;
        }
        replay_command(command, painter, true);
    }
    for (; open > 0U; --open) painter.restore();
    painter.restore();
    return end - first;
}

bool display_state_only(const DisplayOperation operation) noexcept {
    const bool state = operation == DisplayOperation::save || operation == DisplayOperation::restore ||
                       operation == DisplayOperation::translate || operation == DisplayOperation::clip_rect ||
                       operation == DisplayOperation::clip_rounded_rect ||
                       operation == DisplayOperation::clip_rounded_rect_corners ||
                       operation == DisplayOperation::clip_path;
    return state;
}

Rect display_chunk_hidden_rect(const DisplayChunk& chunk, Painter& painter, const Rect clip) {
    const std::optional<DisplayOccluder>& occluder = chunk.occluder();
    if (!occluder || (*occluder).command == 0U || clip.empty()) return Rect{};
    const DisplayOccluder& found = *occluder;
    const DisplayCommand& surface = chunk.commands()[found.command];
    // Asked in the chunk's coordinates: the translations between differ
    // from them only by `offset`.
    const Rect destination{surface.rect.x + found.offset.x, surface.rect.y + found.offset.y, surface.rect.width,
                           surface.rect.height};
    Rect cover = painter.opaque_live_surface_cover(surface.live_surface, destination, surface.scalar);
    if (found.clipped) cover = Rect::intersection(cover, found.clip);
    const Rect hidden = Rect::intersection(cover, clip);
    if (hidden.empty()) return Rect{};
    return hidden;
}

std::array<Rect, 4> display_occlusion_bands(const Rect clip, const Rect hidden) noexcept {
    const std::array<Rect, 4> bands{{
        {clip.x, clip.y, clip.width, hidden.y - clip.y},
        {clip.x, hidden.bottom(), clip.width, clip.bottom() - hidden.bottom()},
        {clip.x, hidden.y, hidden.x - clip.x, hidden.height},
        {hidden.right(), hidden.y, clip.right() - hidden.right(), hidden.height},
    }};
    return bands;
}

std::uint64_t replay_display_chunk_occluded(const DisplayChunk& chunk, Painter& painter, const Rect clip) {
    const Rect hidden = display_chunk_hidden_rect(chunk, painter, clip);
    if (hidden.empty()) return replay_display_chunk(chunk, painter);
    const DisplayOccluder& found = *chunk.occluder();
    const DisplayCommandList& commands = chunk.commands();
    const std::array<Rect, 4> bands = display_occlusion_bands(clip, hidden);
    std::uint64_t replayed = 0U;
    // In each band, everything before the surface is replayed, and the
    // saves still open there are closed.
    std::size_t index = 0U;
    for (const Rect band : bands) {
        if (band.empty()) continue;
        painter.save();
        painter.clip_rect(band);
        for (index = 0U; index < found.command; ++index) replay_command(commands[index], painter, true);
        for (index = 0U; index < found.open_saves; ++index) painter.restore();
        painter.restore();
        replayed += found.command;
    }
    // The state the surface is drawn in, without drawing what it hides;
    // then the surface and everything after it.
    for (index = found.group_start; index < found.command; ++index) {
        if (!display_state_only(commands[index].operation)) continue;
        replay_command(commands[index], painter, true);
        ++replayed;
    }
    for (index = found.command; index < commands.size(); ++index) replay_command(commands[index], painter, true);
    replayed += commands.size() - found.command;
    return replayed;
}

void replay_specified_command(const DisplayCommand& command, Painter& painter) {
    const bool horizontal_text = command.operation == DisplayOperation::draw_text_utf8 &&
                                 command.text_degrees == 0.0 &&
                                 command.text_orientation == TextOrientation::horizontal;
    if (horizontal_text) {
        painter.draw_text_utf8(command.first, command.text, command.font, command.color);
        return;
    }
    if (command.operation == DisplayOperation::draw_box_shadow) {
        painter.draw_box_shadow(command.rect, command.scalar, command.first, command.secondary_scalar,
                                command.tertiary_scalar, command.color);
        return;
    }
    const bool deferred_material = command.operation == DisplayOperation::draw_part_raster &&
                                   command.surface_material && !command.part_raster;
    if (deferred_material) {
        const Rect box{command.first.x, command.first.y, command.second.x, command.second.y};
        painter.draw_surface_material(box, *command.surface_material);
        return;
    }
    // Every other kind without its cache (K-2), so the presenting recording
    // pairs caches by its own ordinals.
    replay_command(command, painter, false);
}

} // namespace gui_forms::detail

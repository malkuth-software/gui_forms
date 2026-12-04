#include "generate_paint_item.hpp"

#include "../paint_list/paint_list_writer.hpp"
#include "gui_forms/engine/part_raster/part_raster.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

// Generate's default for one paint item (generate_paint_item.hpp).

namespace gui_forms::detail {
namespace {

// The map from an item's own coordinates to the chunk's: its map, then
// down by the picture's scale.
[[nodiscard]] PaintTransform local_transform(const PaintMap& map, const double picture_scale) noexcept {
    const double inverse = 1.0 / picture_scale;
    const PaintTransform transform{map.a * inverse, map.b * inverse, map.c * inverse,
                                   map.d * inverse, map.e * inverse, map.f * inverse};
    return transform;
}

[[nodiscard]] Rect local_rect(const PaintMap& map, const double picture_scale, const Rect rect) noexcept {
    const Rect mapped = map.bounds_of(rect);
    const double inverse = 1.0 / picture_scale;
    const Rect local{mapped.x * inverse, mapped.y * inverse, mapped.width * inverse, mapped.height * inverse};
    return local;
}

// The item's rectangle clip in the chunk's coordinates, issued when it has
// one (an item under no clip has the whole plane, whose extent is the
// limit): the painter stands at the chunk's origin, the clip is in the
// picture's device space.
void clip_item(Painter& painter, const PaintItem& item, const double picture_scale) {
    if (!(item.clip.width < maximum_paint_extent && item.clip.height < maximum_paint_extent)) return;
    const double inverse = 1.0 / picture_scale;
    painter.clip_rect(Rect{item.clip.x * inverse, item.clip.y * inverse, item.clip.width * inverse,
                           item.clip.height * inverse});
}

// The painter placed for drawing an item in its own coordinates, for one
// draw: its clip, then a translate under a save when the map is a
// translation once scaled down, else a transform group. Undone by
// close_own.
[[nodiscard]] bool open_own(Painter& painter, const PaintItem& item, const double picture_scale,
                            const PaintTransform& transform, const Rect own_bounds, bool& grouped) {
    grouped = false;
    if (!valid_paint_transform(transform)) return false;
    painter.save();
    clip_item(painter, item, picture_scale);
    if (paint_transform_is_translation(transform)) {
        if (transform.dx != 0.0 || transform.dy != 0.0) painter.translate(Point{transform.dx, transform.dy});
        return true;
    }
    PaintTransformGroup group{};
    group.bounds = own_bounds;
    group.transform = transform;
    painter.begin_transform(group);
    grouped = true;
    return true;
}

void close_own(Painter& painter, const bool grouped) {
    if (grouped) painter.end_transform();
    painter.restore();
}

void fill_geometry(Painter& painter, const PaintGeometry& geometry, const Color color) {
    switch (geometry.outline) {
    case PaintOutline::rect:
        painter.fill_rect(geometry.rect, color);
        break;
    case PaintOutline::rounded_rect:
        painter.fill_rounded_rect_corners(geometry.rect, geometry.radii, color);
        break;
    case PaintOutline::line:
        break;
    case PaintOutline::path: {
        const PaintPathView path{std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size()),
                                 std::span<const Point>(geometry.points.data(), geometry.points.size())};
        painter.fill_path(path, color, geometry.fill_rule);
        break;
    }
    }
}

void stroke_geometry(Painter& painter, const PaintGeometry& geometry, const StrokeStyle& stroke) {
    switch (geometry.outline) {
    case PaintOutline::rect:
        painter.stroke_rect(geometry.rect, stroke.color, stroke.width);
        break;
    case PaintOutline::rounded_rect:
        painter.stroke_rounded_rect_corners(geometry.rect, geometry.radii, stroke.color, stroke.width);
        break;
    case PaintOutline::line:
        painter.draw_line(geometry.from, geometry.to, stroke.color, stroke.width);
        break;
    case PaintOutline::path: {
        const PaintPathView path{std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size()),
                                 std::span<const Point>(geometry.points.data(), geometry.points.size())};
        painter.stroke_path(path, stroke);
        break;
    }
    }
}

void fill_gradient(Painter& painter, const GradientPayload& gradient) {
    const std::span<const GradientStop> stops(gradient.stops.data(), gradient.stops.size());
    const Rect rect = gradient.geometry.rect;
    switch (gradient.gradient) {
    case PaintGradientKind::linear:
        painter.fill_linear_gradient_spread(rect, gradient.start, gradient.end, stops, gradient.spread);
        break;
    case PaintGradientKind::radial:
        painter.fill_radial_gradient_spread(rect, gradient.start, Size{gradient.radius, gradient.radius}, stops,
                                            gradient.spread);
        break;
    case PaintGradientKind::conic:
        painter.fill_conic_gradient(rect, gradient.start, gradient.radius, stops);
        break;
    case PaintGradientKind::focal:
        painter.fill_focal_radial_gradient(rect, gradient.start, Size{gradient.radius, gradient.radius},
                                           gradient.end, stops, gradient.spread);
        break;
    }
}

// A drawing kind, in its own coordinates (the painter already placed).
// False for a kind it cannot draw.
[[nodiscard]] bool draw_own(Painter& painter, const PaintList& list, const PaintItem& item) {
    switch (item.kind) {
    case PaintItemKind::shape: {
        const ShapePayload& shape = list.shape(item);
        if (shape.stroked) {
            stroke_geometry(painter, shape.geometry, shape.stroke);
        } else {
            fill_geometry(painter, shape.geometry, shape.color);
        }
        return true;
    }
    case PaintItemKind::gradient: {
        const GradientPayload& gradient = list.gradient(item);
        if (gradient.geometry.outline == PaintOutline::rounded_rect) {
            painter.save();
            painter.clip_rounded_rect_corners(gradient.geometry.rect, gradient.geometry.radii);
            fill_gradient(painter, gradient);
            painter.restore();
        } else {
            fill_gradient(painter, gradient);
        }
        return true;
    }
    case PaintItemKind::shadow: {
        const ShadowPayload& shadow = list.shadow(item);
        // The painter's shadows take one radius.
        if (shadow.inset) {
            painter.draw_inset_box_shadow(shadow.rect, shadow.radii.top_left, shadow.offset, shadow.blur,
                                          shadow.spread, shadow.color);
        } else {
            painter.draw_box_shadow(shadow.rect, shadow.radii.top_left, shadow.offset, shadow.blur, shadow.spread,
                                    shadow.color);
        }
        return true;
    }
    case PaintItemKind::glyphs: {
        // As the recorded call draws it: from the baseline origin, rotated,
        // turned a quarter, or level (replay_display_chunk's order).
        const GlyphsPayload& glyphs = list.glyphs(item);
        const std::string_view text(glyphs.text);
        if (glyphs.degrees != 0.0) {
            painter.draw_rotated_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color, glyphs.degrees);
        } else if (glyphs.orientation != TextOrientation::horizontal) {
            painter.draw_turned_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color, glyphs.orientation);
        } else {
            painter.draw_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color);
        }
        return true;
    }
    case PaintItemKind::pixels: {
        // Any raster a producer or a recorded call hands over (a part, a
        // baked material, the backplane, a group's result), through the
        // call that draws it as it was handed over: a baked material as
        // draw_baked_surface_material (a painter at another scale draws the
        // material again), a raster in place as draw_part_raster (no
        // resampling, on the nearest device pixel), else stretched over its
        // destination. A mapped call's renderer cache goes with it, as
        // replay_display_chunk draws it.
        const PixelsPayload& pixels = list.pixels(item);
        if (pixels.part_raster) {
            const std::shared_ptr<RetainedDrawCache>& retained = pixels.retained;
            if (pixels.material) {
                if (retained) {
                    painter.draw_retained_baked_surface_material(pixels.material_box, pixels.material,
                                                                 pixels.part_raster, pixels.material_outset,
                                                                 retained);
                } else {
                    painter.draw_baked_surface_material(pixels.material_box, pixels.material, pixels.part_raster,
                                                        pixels.material_outset);
                }
                return true;
            }
            if (pixels.in_place) {
                const Point origin{pixels.destination.x, pixels.destination.y};
                if (retained) {
                    painter.draw_retained_part_raster(pixels.part_raster, origin, pixels.opacity, retained);
                } else {
                    painter.draw_part_raster(pixels.part_raster, origin, pixels.opacity);
                }
                return true;
            }
            if (retained) {
                painter.draw_retained_part_raster_scaled(pixels.part_raster, pixels.destination, pixels.opacity,
                                                         retained);
            } else {
                painter.draw_part_raster_scaled(pixels.part_raster, pixels.destination, pixels.opacity);
            }
            return true;
        }
        if (pixels.source == PixelSource::image) {
            if (pixels.source_region.empty()) {
                painter.draw_image(pixels.image, pixels.destination, pixels.opacity);
            } else {
                painter.draw_image_region_sampled(pixels.image, pixels.source_region, pixels.destination,
                                                  pixels.sampling, pixels.opacity);
            }
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

// A coverage mask in `color` as premultiplied BGRA pixels at `scale`, or
// null for a mask whose rows do not hold its width or a raster that cannot
// be made.
[[nodiscard]] std::shared_ptr<const PartRaster> coverage_raster(const CoverageMask& mask, const Color color,
                                                                const double scale) {
    if (mask.width <= 0 || mask.height <= 0 || mask.stride < mask.width) return nullptr;
    const std::size_t width = static_cast<std::size_t>(mask.width);
    const std::size_t height = static_cast<std::size_t>(mask.height);
    const std::size_t stride = static_cast<std::size_t>(mask.stride);
    if (mask.coverage.size() < (height - 1U) * stride + width) return nullptr;
    const DeviceExtent extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    std::shared_ptr<PartRaster> made = PartRaster::create(extent, DeviceScale{scale});
    if (!made) return nullptr;
    const PartRasterView view = (*made).view();
    if (view.row_bytes < width * 4U || view.pixels.size() < (height - 1U) * view.row_bytes + width * 4U) {
        return nullptr;
    }
    const std::uint32_t alpha = color.alpha;
    for (std::size_t row = 0U; row < height; ++row) {
        std::uint8_t* const to = view.pixels.data() + row * view.row_bytes;
        const std::uint8_t* const from = mask.coverage.data() + row * stride;
        for (std::size_t column = 0U; column < width; ++column) {
            // The colour's alpha times the coverage, each channel
            // premultiplied by that (rounded to nearest).
            const std::uint32_t a = (alpha * from[column] + 127U) / 255U;
            to[column * 4U + 0U] = static_cast<std::uint8_t>((color.blue * a + 127U) / 255U);
            to[column * 4U + 1U] = static_cast<std::uint8_t>((color.green * a + 127U) / 255U);
            to[column * 4U + 2U] = static_cast<std::uint8_t>((color.red * a + 127U) / 255U);
            to[column * 4U + 3U] = static_cast<std::uint8_t>(a);
        }
    }
    std::shared_ptr<const PartRaster> shared = std::move(made);
    return shared;
}

// A coverage item with its mask (a producer's or the keeper's), under a map
// that keeps rectangles: the mask in its colour, stretched over its placed
// rectangle. False for one with no mask (kept text and kept shadows, whose
// coverage the painter keeps in the command's cache: the caller draws
// their command) or any other map.
[[nodiscard]] bool draw_coverage(Painter& painter, const PaintList& list, const PaintItem& item,
                                 const double picture_scale) {
    const CoveragePayload& coverage = list.coverage(item);
    if (!coverage.mask || !item.map.axis_aligned()) return false;
    const CoverageMask& mask = *coverage.mask;
    const std::shared_ptr<const PartRaster> raster = coverage_raster(mask, coverage.color, picture_scale);
    if (!raster) return false;
    const Rect placed{coverage.origin.x, coverage.origin.y, static_cast<double>(mask.width),
                      static_cast<double>(mask.height)};
    painter.save();
    clip_item(painter, item, picture_scale);
    painter.draw_part_raster_scaled(raster, local_rect(item.map, picture_scale, placed), 1.0);
    painter.restore();
    return true;
}

} // namespace

bool generate_paint_item(Painter& painter, const PaintList& list, const PaintItem& item, const double picture_scale) {
    if (!std::isfinite(picture_scale) || picture_scale <= 0.0) return false;
    switch (item.kind) {
    case PaintItemKind::fill:
        // The box is the fill (pixel aligned in the picture's device space).
        painter.fill_rect(Rect{item.box.x / picture_scale, item.box.y / picture_scale, item.box.width / picture_scale,
                               item.box.height / picture_scale},
                          list.fill(item).color);
        return true;
    case PaintItemKind::begin_group: {
        const GroupPayload& payload = list.group(item);
        PaintGroup group{};
        group.bounds = local_rect(item.map, picture_scale, payload.bounds);
        group.opacity = payload.opacity;
        group.composite = payload.composite;
        group.isolated = payload.isolated;
        group.effect = payload.effect;
        // Its clip holds over the group, under a save its end restores.
        painter.save();
        clip_item(painter, item, picture_scale);
        painter.begin_group(group);
        return true;
    }
    case PaintItemKind::end_group:
        painter.end_group();
        painter.restore();
        return true;
    case PaintItemKind::begin_clip_shape: {
        // Under a map that keeps rectangles rectangles; any other is clipped
        // by its bounds (the clip's outline then is not followed).
        const PaintGeometry& geometry = list.clip_shape(item).geometry;
        const PaintTransform transform = local_transform(item.map, picture_scale);
        const Rect rect = local_rect(item.map, picture_scale, geometry.rect);
        painter.save();
        clip_item(painter, item, picture_scale);
        if (!item.map.axis_aligned() || geometry.outline == PaintOutline::rect ||
            geometry.outline == PaintOutline::line) {
            painter.clip_rect(rect);
            return true;
        }
        if (geometry.outline == PaintOutline::rounded_rect) {
            const double factor = std::fabs(transform.xx);
            const PaintCornerRadii radii{geometry.radii.top_left * factor, geometry.radii.top_right * factor,
                                         geometry.radii.bottom_right * factor, geometry.radii.bottom_left * factor};
            painter.clip_rounded_rect_corners(rect, radii);
            return true;
        }
        // A path: its points taken to the chunk's coordinates.
        std::vector<Point> points;
        points.reserve(geometry.points.size());
        for (const Point& point : geometry.points) points.push_back(transform_paint_point(transform, point));
        const PaintPathView path{std::span<const PaintPathVerb>(geometry.verbs.data(), geometry.verbs.size()),
                                 std::span<const Point>(points.data(), points.size())};
        painter.clip_path(path, geometry.fill_rule);
        return true;
    }
    case PaintItemKind::end_clip_shape:
        painter.restore();
        return true;
    case PaintItemKind::coverage:
        return draw_coverage(painter, list, item, picture_scale);
    case PaintItemKind::legacy:
    case PaintItemKind::live:
    case PaintItemKind::count:
        return false;
    default:
        break;
    }
    if (item.kind == PaintItemKind::pixels) {
        const PixelsPayload& pixels = list.pixels(item);
        if (!pixels.part_raster && pixels.source != PixelSource::image) return false;
    }
    // A turned or skewed map is not drawn by the default: the recorder
    // keeps a transform group that turns or skews as commands
    // (paint_list_recording.cpp, mappable_transform), and no producer
    // writes one.
    if (!item.map.axis_aligned()) return false;
    bool grouped = false;
    const PaintTransform transform = local_transform(item.map, picture_scale);
    if (transform.xx == 0.0 || transform.yy == 0.0) return false;
    // The item's box (device, after its map) in its own coordinates.
    const Rect box = item.box;
    const double left = (box.x / picture_scale - transform.dx) / transform.xx;
    const double right = (box.right() / picture_scale - transform.dx) / transform.xx;
    const double top = (box.y / picture_scale - transform.dy) / transform.yy;
    const double bottom = (box.bottom() / picture_scale - transform.dy) / transform.yy;
    const Rect own_bounds{std::fmin(left, right), std::fmin(top, bottom), std::fabs(right - left),
                          std::fabs(bottom - top)};
    if (!open_own(painter, item, picture_scale, transform, own_bounds, grouped)) return false;
    const bool drawn = draw_own(painter, list, item);
    close_own(painter, grouped);
    return drawn;
}

} // namespace gui_forms::detail

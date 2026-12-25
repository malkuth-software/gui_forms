#include "generate_paint_item.hpp"

#include "../../text/prepared/prepared_storage.hpp"
#include "../paint_list/paint_list_writer.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/prepared_text/layout/prepared_text_layout.hpp"

#include <stxlib/math.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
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

// The inverse of a valid transform (valid_paint_transform: its determinant
// is at least minimum_paint_transform_determinant in size).
[[nodiscard]] PaintTransform inverse_transform(const PaintTransform& transform) noexcept {
    const double determinant = transform.xx * transform.yy - transform.xy * transform.yx;
    const double xx = transform.yy / determinant;
    const double xy = -transform.xy / determinant;
    const double yx = -transform.yx / determinant;
    const double yy = transform.xx / determinant;
    const double dx = -(xx * transform.dx + xy * transform.dy);
    const double dy = -(yx * transform.dx + yy * transform.dy);
    const PaintTransform inverse{xx, yx, xy, yy, dx, dy};
    return inverse;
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
    if (!(item.clip.width < maximum_paint_extent && item.clip.height < maximum_paint_extent)) {
        return;
    }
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
    if (!valid_paint_transform(transform)) {
        return false;
    }
    painter.save();
    clip_item(painter, item, picture_scale);
    if (paint_transform_is_translation(transform)) {
        if (transform.dx != 0.0 || transform.dy != 0.0) {
            painter.translate(Point{transform.dx, transform.dy});
        }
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
    if (grouped) {
        painter.end_transform();
    }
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
        const PaintPathView path = geometry.path();
        painter.fill_path(path, color, geometry.fill_rule);
        break;
    }
    default:
        // An outline outside the enumeration has no geometry to fill.
        break;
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
        const PaintPathView path = geometry.path();
        painter.stroke_path(path, stroke);
        break;
    }
    default:
        // An outline outside the enumeration has no geometry to stroke.
        break;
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
        painter.fill_radial_gradient_spread(rect, gradient.start, gradient.radii, stops, gradient.spread);
        break;
    case PaintGradientKind::conic:
        painter.fill_conic_gradient(rect, gradient.start, gradient.radius, stops);
        break;
    case PaintGradientKind::focal: {
        if (gradient.focal_radius == 0.0) {
            painter.fill_focal_radial_gradient(rect, gradient.start, gradient.radii, gradient.end, stops,
                                               gradient.spread);
            break;
        }
        // A focal circle has only the prepared call.
        PreparedGradientFill fill{};
        fill.kind = PreparedGradientKind::focal;
        fill.rect = rect;
        fill.start = gradient.start;
        fill.radii = gradient.radii;
        fill.focus = gradient.end;
        fill.focus_radius = gradient.focal_radius;
        fill.spread = gradient.spread;
        fill.stops = stops;
        fill.ramp = PreparedGradientRamp{gradient.prepared_owner, gradient.prepared_offsets, gradient.prepared_samples};
        painter.fill_prepared_gradient(fill);
        break;
    }
    default:
        // A gradient kind outside the enumeration has no fill to draw.
        break;
    }
}

// A prepared text from its baseline origin, as replay_display_chunk draws
// the recorded call: by the authority the recorder checked it against (the
// storage's own, which the call's `expected` had to equal). One whose
// authority is no longer current, or that the painter refuses, draws
// nothing and sets `stale`: the text was laid out again since the list was
// written, and the frame is drawn again once its picture is.
void draw_prepared_glyphs(Painter& painter, const GlyphsPayload& glyphs, bool& stale) {
    const PreparedTextStorage& storage = *glyphs.prepared;
    const LayoutAuthority authority = storage.authority;
    if (!prepared_authority_current(storage, authority)) {
        stale = true;
        return;
    }
    const PreparedTextLayout layout = PreparedTextAccess::retained_layout(glyphs.prepared);
    const PreparedTextPaintResult result = painter.draw_prepared_text(layout, authority, glyphs.origin, glyphs.color);
    const bool drawn =
        result.status == PreparedTextStatus::success && result.disposition != PreparedTextPaintDisposition::refused;
    if (!drawn) {
        stale = true;
    }
}

// A pattern pixels item (PixelsPayload::tiled): a hatch through fill_hatch,
// an image through fill_image_pattern, so a painter's kept device tile
// still serves it. False for any other source.
[[nodiscard]] bool fill_pattern(Painter& painter, const PixelsPayload& pixels) {
    if (pixels.source == PixelSource::hatch) {
        painter.fill_hatch(pixels.destination, pixels.hatch);
        return true;
    }
    if (pixels.source != PixelSource::image) {
        return false;
    }
    painter.fill_image_pattern(pixels.image, pixels.source_pixel_size, pixels.destination, pixels.tile_size,
                               pixels.wrap, pixels.opacity);
    return true;
}

// A drawing kind, in its own coordinates (the painter already placed).
// False for a kind it cannot draw. `stale` is set for a prepared text whose
// layout is no longer current (draw_prepared_glyphs).
[[nodiscard]] bool draw_own(Painter& painter, const PaintList& list, const PaintItem& item, bool& stale) {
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
        if (glyphs.prepared) {
            draw_prepared_glyphs(painter, glyphs, stale);
            return true;
        }
        const std::string_view text(glyphs.text);
        if (glyphs.degrees != 0.0) {
            painter.draw_rotated_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color, glyphs.degrees);
        } else if (glyphs.orientation != TextOrientation::horizontal) {
            painter.draw_turned_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color, glyphs.orientation);
        } else if (glyphs.retained) {
            // Kept text: the painter's shaping and coverage in its cache.
            painter.draw_retained_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color, glyphs.retained);
        } else {
            painter.draw_text_utf8(glyphs.origin, text, glyphs.font, glyphs.color);
        }
        return true;
    }
    case PaintItemKind::live: {
        // The newest frame where the batch reaches it: the painter draws it
        // through acquire_latest, with no side effects and nothing held past
        // the draw (Painter::draw_live_surface). Whether it covers was asked
        // at Gather (SurfaceRoot::live_surface_window_cover); drawing does not
        // ask again.
        const LivePayload& live = list.live(item);
        if (!live.surface) {
            return false;
        }
        painter.draw_live_surface(live.surface, live.destination, live.opacity);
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
        if (pixels.tiled) {
            return fill_pattern(painter, pixels);
        }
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
            if (pixels.projected) {
                painter.draw_image_projected(pixels.image, pixels.source_region, pixels.corners, pixels.opacity);
                return true;
            }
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
    // Fills, groups, clip shapes and coverage are drawn by generate_paint_item itself, not here.
    default:
        return false;
    }
}

// Whether every edge of `rect` lies on a whole pixel.
[[nodiscard]] bool on_whole_pixels(const Rect rect) noexcept {
    constexpr double tolerance = 1.0e-6;
    const double edges[4] = {rect.x, rect.y, rect.right(), rect.bottom()};
    for (const double edge : edges) {
        if (std::fabs(edge - std::round(edge)) > tolerance) {
            return false;
        }
    }
    return true;
}

// The cubic control distance that draws a quarter circle of radius 1.
inline constexpr double quarter_circle_control = 0.5522847498307936;

// A rect or rounded rect clip outline as a closed path in its own
// coordinates, its corners as cubic quarter ellipses (exact under any
// affine map, which takes a cubic to the cubic of its mapped points), each
// radius held to half the shorter side as the painter holds it. Fills
// `verbs` and `points` (cleared first).
void outline_path(const PaintGeometry& geometry, std::vector<PaintPathVerb>& verbs, std::vector<Point>& points) {
    verbs.clear();
    points.clear();
    const Rect rect = geometry.rect;
    const double most = 0.5 * std::fmin(rect.width, rect.height);
    const bool rounded = geometry.outline == PaintOutline::rounded_rect;
    const double top_left = rounded ? std::clamp(geometry.radii.top_left, 0.0, most) : 0.0;
    const double top_right = rounded ? std::clamp(geometry.radii.top_right, 0.0, most) : 0.0;
    const double bottom_right = rounded ? std::clamp(geometry.radii.bottom_right, 0.0, most) : 0.0;
    const double bottom_left = rounded ? std::clamp(geometry.radii.bottom_left, 0.0, most) : 0.0;
    const double left = rect.x;
    const double top = rect.y;
    const double right = rect.right();
    const double bottom = rect.bottom();
    const double k = quarter_circle_control;
    verbs.reserve(10U);
    points.reserve(16U);
    verbs.push_back(PaintPathVerb::move_to);
    points.push_back(Point{left + top_left, top});
    verbs.push_back(PaintPathVerb::line_to);
    points.push_back(Point{right - top_right, top});
    if (top_right > 0.0) {
        verbs.push_back(PaintPathVerb::cubic_to);
        points.push_back(Point{right - top_right + k * top_right, top});
        points.push_back(Point{right, top + top_right - k * top_right});
        points.push_back(Point{right, top + top_right});
    }
    verbs.push_back(PaintPathVerb::line_to);
    points.push_back(Point{right, bottom - bottom_right});
    if (bottom_right > 0.0) {
        verbs.push_back(PaintPathVerb::cubic_to);
        points.push_back(Point{right, bottom - bottom_right + k * bottom_right});
        points.push_back(Point{right - bottom_right + k * bottom_right, bottom});
        points.push_back(Point{right - bottom_right, bottom});
    }
    verbs.push_back(PaintPathVerb::line_to);
    points.push_back(Point{left + bottom_left, bottom});
    if (bottom_left > 0.0) {
        verbs.push_back(PaintPathVerb::cubic_to);
        points.push_back(Point{left + bottom_left - k * bottom_left, bottom});
        points.push_back(Point{left, bottom - bottom_left + k * bottom_left});
        points.push_back(Point{left, bottom - bottom_left});
    }
    verbs.push_back(PaintPathVerb::line_to);
    points.push_back(Point{left, top + top_left});
    if (top_left > 0.0) {
        verbs.push_back(PaintPathVerb::cubic_to);
        points.push_back(Point{left, top + top_left - k * top_left});
        points.push_back(Point{left + top_left - k * top_left, top});
        points.push_back(Point{left + top_left, top});
    }
    verbs.push_back(PaintPathVerb::close);
}

// The most cubics one arc becomes: a sweep is held to one turn, and each
// cubic spans at most a quarter.
inline constexpr std::size_t arc_cubics_most = 4U;

// One quarter turn, and one turn, in degrees.
inline constexpr double quarter_turn_degrees = 90.0;
inline constexpr double full_turn_degrees = 360.0;

// The point at `degrees` on the axis-aligned ellipse of `radii` (x across,
// y down) about `center`, clockwise in y-down coordinates from +x, as
// paint_path.hpp's arc_to places it.
[[nodiscard]] Point ellipse_point(const Point center, const Point radii, const double radians) noexcept {
    const Point point{center.x + radii.x * stxlib::math::cos(radians), center.y + radii.y * stxlib::math::sin(radians)};
    return point;
}

// A clip path taken to the chunk's coordinates by `transform`, filling
// `verbs` and `points` (cleared first). Positions and control points are
// mapped as points. An arc_to's slots are not all positions (its radii and
// angles are not), and an arc's ellipse stays axis-aligned only under some
// maps, so each arc is first turned into cubics in the path's own
// coordinates (at most arc_cubics_most, each spanning at most a quarter
// turn, with the control length 4/3 tan(step / 4) of the unit circle,
// stretched by the radii), which any affine map takes exactly to the
// cubics of their mapped points: as the walk does (paint_path.cpp), a
// straight join from the current point to the arc's start, or a move_to
// there when there is no current point. A path whose points run short
// (not valid_paint_path) is cut where they do.
void mapped_clip_path(const PaintGeometry& geometry, const PaintTransform& transform,
                      std::vector<PaintPathVerb>& verbs, std::vector<Point>& points) {
    verbs.clear();
    points.clear();
    const PaintPathView path = geometry.path();
    std::size_t arcs = 0U;
    for (const PaintPathVerb verb : path.verbs) {
        if (verb == PaintPathVerb::arc_to) {
            ++arcs;
        }
    }
    verbs.reserve(path.verbs.size() + arcs * arc_cubics_most);
    points.reserve(path.points.size() + arcs * (3U * arc_cubics_most - 2U));
    const std::size_t available = path.points.size();
    std::size_t consumed = 0U;
    bool have_current = false;
    for (const PaintPathVerb verb : path.verbs) {
        const std::size_t taken = paint_path_points_for(verb);
        if (taken > available - consumed) {
            return;
        }
        const Point* const operands = path.points.data() + consumed;
        consumed += taken;
        if (verb != PaintPathVerb::arc_to) {
            verbs.push_back(verb);
            for (std::size_t slot = 0U; slot < taken; ++slot) {
                points.push_back(transform_paint_point(transform, operands[slot]));
            }
            if (verb == PaintPathVerb::move_to) {
                have_current = true;
            }
            continue;
        }
        const Point center = operands[0];
        const Point radii = operands[1];
        const double sweep_degrees = std::clamp(operands[2].y, -full_turn_degrees, full_turn_degrees);
        const double start = operands[2].x * (std::numbers::pi / 180.0);
        const double sweep = sweep_degrees * (std::numbers::pi / 180.0);
        verbs.push_back(have_current ? PaintPathVerb::line_to : PaintPathVerb::move_to);
        points.push_back(transform_paint_point(transform, ellipse_point(center, radii, start)));
        have_current = true;
        const double quarters = std::ceil(std::fabs(sweep_degrees) / quarter_turn_degrees);
        const std::size_t cubics = static_cast<std::size_t>(std::fmin(quarters, static_cast<double>(arc_cubics_most)));
        if (cubics == 0U) {
            continue;
        }
        const double step = sweep / static_cast<double>(cubics);
        const double control = 4.0 / 3.0 * stxlib::math::tan(step / 4.0);
        for (std::size_t index = 0U; index < cubics; ++index) {
            const double from = start + step * static_cast<double>(index);
            const double to = from + step;
            const Point first = ellipse_point(center, radii, from);
            const Point last = ellipse_point(center, radii, to);
            // The tangent at an angle is (-sin, cos), stretched by the radii.
            const Point first_control{first.x - control * radii.x * stxlib::math::sin(from),
                                      first.y + control * radii.y * stxlib::math::cos(from)};
            const Point last_control{last.x + control * radii.x * stxlib::math::sin(to),
                                     last.y - control * radii.y * stxlib::math::cos(to)};
            verbs.push_back(PaintPathVerb::cubic_to);
            points.push_back(transform_paint_point(transform, first_control));
            points.push_back(transform_paint_point(transform, last_control));
            points.push_back(transform_paint_point(transform, last));
        }
    }
}

// A coverage mask in `color` as premultiplied BGRA pixels at `scale`, or
// null for a mask whose rows do not hold its width or a raster that cannot
// be made.
[[nodiscard]] std::shared_ptr<const PartRaster> coverage_raster(const CoverageMask& mask, const Color color,
                                                                const double scale) {
    if (mask.width <= 0 || mask.height <= 0 || mask.stride < mask.width) {
        return nullptr;
    }
    const std::size_t width = static_cast<std::size_t>(mask.width);
    const std::size_t height = static_cast<std::size_t>(mask.height);
    const std::size_t stride = static_cast<std::size_t>(mask.stride);
    if (mask.coverage.size() < (height - 1U) * stride + width) {
        return nullptr;
    }
    const DeviceExtent extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    std::shared_ptr<PartRaster> made = PartRaster::create(extent, DeviceScale{scale});
    if (!made) {
        return nullptr;
    }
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
// rectangle. False under any other map.
[[nodiscard]] bool draw_coverage(Painter& painter, const PaintList& list, const PaintItem& item,
                                 const double picture_scale) {
    const CoveragePayload& coverage = list.coverage(item);
    if (!coverage.mask || !item.map.axis_aligned()) {
        return false;
    }
    const CoverageMask& mask = *coverage.mask;
    const std::shared_ptr<const PartRaster> raster = coverage_raster(mask, coverage.color, picture_scale);
    if (!raster) {
        return false;
    }
    const Rect placed{coverage.origin.x, coverage.origin.y, static_cast<double>(mask.width),
                      static_cast<double>(mask.height)};
    painter.save();
    clip_item(painter, item, picture_scale);
    painter.draw_part_raster_scaled(raster, local_rect(item.map, picture_scale, placed), 1.0);
    painter.restore();
    return true;
}

} // namespace

bool generate_paint_item(Painter& painter, const PaintList& list, const PaintItem& item, const double picture_scale,
                         bool& stale) {
    if (!std::isfinite(picture_scale) || picture_scale <= 0.0) {
        return false;
    }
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
        // Its outline taken to the chunk's coordinates: under a map that
        // keeps rectangles, a rect as clip_rect and a rounded rect with its
        // radii scaled; under a turn or skew, a rect or rounded rect as the
        // path of its mapped outline (outline_path). A line has no inside:
        // clipped by its bounds.
        const ClipShapePayload& shape = list.clip_shape(item);
        const PaintGeometry& geometry = shape.geometry;
        const PaintTransform transform = local_transform(item.map, picture_scale);
        const Rect rect = local_rect(item.map, picture_scale, geometry.rect);
        painter.save();
        clip_item(painter, item, picture_scale);
        const bool turned = !item.map.axis_aligned();
        // A rect on whole pixels clips as clip_rect does. One with a
        // fractional edge (a paint group's bounds outside transform groups,
        // PaintListRecorder::open_group) is used as it is, antialiased, not
        // snapped: clipped by its outline as a path.
        if (!turned && geometry.outline == PaintOutline::rect && !on_whole_pixels(rect)) {
            PaintGeometry placed{};
            placed.outline = PaintOutline::rect;
            placed.rect = rect;
            std::vector<PaintPathVerb> verbs;
            std::vector<Point> outline;
            outline_path(placed, verbs, outline);
            const PaintPathView path{std::span<const PaintPathVerb>(verbs.data(), verbs.size()),
                                     std::span<const Point>(outline.data(), outline.size())};
            painter.clip_path(path, PolygonFillRule::nonzero);
            return true;
        }
        if (geometry.outline == PaintOutline::line ||
            (!turned && geometry.outline == PaintOutline::rect)) {
            painter.clip_rect(rect);
            return true;
        }
        if (turned && geometry.outline != PaintOutline::path) {
            std::vector<PaintPathVerb> verbs;
            std::vector<Point> outline;
            outline_path(geometry, verbs, outline);
            for (Point& point : outline) {
                point = transform_paint_point(transform, point);
            }
            const PaintPathView path{std::span<const PaintPathVerb>(verbs.data(), verbs.size()),
                                     std::span<const Point>(outline.data(), outline.size())};
            painter.clip_path(path, PolygonFillRule::nonzero);
            return true;
        }
        // A rounded rect under a scale that differs across and down has
        // elliptical corners, which clip_rounded_rect_corners cannot give:
        // clipped by its mapped outline, as under a turn.
        if (geometry.outline == PaintOutline::rounded_rect && std::fabs(transform.xx) != std::fabs(transform.yy)) {
            std::vector<PaintPathVerb> verbs;
            std::vector<Point> outline;
            outline_path(geometry, verbs, outline);
            for (Point& point : outline) {
                point = transform_paint_point(transform, point);
            }
            const PaintPathView path{std::span<const PaintPathVerb>(verbs.data(), verbs.size()),
                                     std::span<const Point>(outline.data(), outline.size())};
            painter.clip_path(path, PolygonFillRule::nonzero);
            return true;
        }
        if (geometry.outline == PaintOutline::rounded_rect) {
            const double factor = std::fabs(transform.xx);
            const PaintCornerRadii radii{geometry.radii.top_left * factor, geometry.radii.top_right * factor,
                                         geometry.radii.bottom_right * factor, geometry.radii.bottom_left * factor};
            painter.clip_rounded_rect_corners(rect, radii);
            return true;
        }
        // A path taken to the chunk's coordinates, its arcs as cubics, with
        // the coverage the writer made for it when it made one: a painter
        // whose pixels follow the picture's clips by that, so a picture
        // drawn again (over each new frame of a live surface beneath it)
        // does not rasterise its clip again.
        std::vector<PaintPathVerb> verbs;
        std::vector<Point> points;
        mapped_clip_path(geometry, transform, verbs, points);
        const PaintPathView path{std::span<const PaintPathVerb>(verbs.data(), verbs.size()),
                                 std::span<const Point>(points.data(), points.size())};
        if (shape.coverage && !turned) {
            painter.clip_path_with_coverage(path, geometry.fill_rule, shape.coverage, picture_scale);
        } else {
            painter.clip_path(path, geometry.fill_rule);
        }
        return true;
    }
    case PaintItemKind::end_clip_shape:
        painter.restore();
        return true;
    case PaintItemKind::coverage:
        return draw_coverage(painter, list, item, picture_scale);
    case PaintItemKind::count:
        return false;
    // The drawing kinds are drawn below, in their own coordinates (draw_own).
    default:
        break;
    }
    if (item.kind == PaintItemKind::pixels) {
        const PixelsPayload& pixels = list.pixels(item);
        const bool drawable = pixels.tiled || pixels.part_raster || pixels.source == PixelSource::image;
        if (!drawable) {
            return false;
        }
    }
    // Any valid map, turned or skewed included: open_own draws a map that is
    // not a translation inside a transform group, whose bounds are the
    // item's box taken back to its own coordinates (the bounds of the box's
    // corners under the inverse map).
    const PaintTransform transform = local_transform(item.map, picture_scale);
    if (!valid_paint_transform(transform)) {
        return false;
    }
    const double inverse_scale = 1.0 / picture_scale;
    const Rect box = item.box;
    const Rect local_box{box.x * inverse_scale, box.y * inverse_scale, box.width * inverse_scale,
                         box.height * inverse_scale};
    const Rect own_bounds = transformed_paint_bounds(inverse_transform(transform), local_box);
    bool grouped = false;
    if (!open_own(painter, item, picture_scale, transform, own_bounds, grouped)) {
        return false;
    }
    const bool drawn = draw_own(painter, list, item, stale);
    close_own(painter, grouped);
    return drawn;
}

bool generate_paint_item(Painter& painter, const PaintList& list, const PaintItem& item, const double picture_scale) {
    bool stale = false;
    const bool drawn = generate_paint_item(painter, list, item, picture_scale, stale);
    return drawn && !stale;
}

} // namespace gui_forms::detail

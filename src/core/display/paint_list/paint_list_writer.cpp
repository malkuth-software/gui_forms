#include "paint_list_writer.hpp"

#include "paint_keeper.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <span>
#include <utility>

// The list writer (paint_list_writer.hpp).

namespace gui_forms::detail {
namespace {

[[nodiscard]] bool valid_coordinate(const double value) noexcept {
    return std::isfinite(value) && std::fabs(value) <= maximum_paint_coordinate;
}

[[nodiscard]] bool valid_point(const Point point) noexcept {
    return valid_coordinate(point.x) && valid_coordinate(point.y);
}

[[nodiscard]] bool valid_geometry(const PaintGeometry& geometry) noexcept {
    if (!valid_paint_rect(geometry.rect) || !valid_point(geometry.from) || !valid_point(geometry.to)) {
        return false;
    }
    const PaintCornerRadii& radii = geometry.radii;
    for (const double radius : {radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left}) {
        if (!std::isfinite(radius) || radius < 0.0 || radius > maximum_paint_extent) {
            return false;
        }
    }
    for (const Point& point : geometry.path().points) {
        if (!valid_point(point)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool valid_extent(const double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= maximum_paint_extent;
}

// A pattern's fields (PixelsPayload::tiled): an image pattern needs an
// image, a tile and a source size with room in them (a tile or source of
// no area tiles nothing) and a known wrap; a hatch a pattern
// valid_hatch_pattern admits. Fields of an untiled payload are not read.
[[nodiscard]] bool valid_pattern(const PixelsPayload& pixels) noexcept {
    if (!pixels.tiled) {
        return pixels.source != PixelSource::hatch;
    }
    if (pixels.source == PixelSource::hatch) {
        return valid_hatch_pattern(pixels.hatch);
    }
    if (pixels.source != PixelSource::image || pixels.image.value == 0U) {
        return false;
    }
    const Size tile = pixels.tile_size;
    const Size source = pixels.source_pixel_size;
    if (!valid_extent(tile.width) || !valid_extent(tile.height) || !valid_extent(source.width) ||
        !valid_extent(source.height)) {
        return false;
    }
    if (!(tile.width > 0.0) || !(tile.height > 0.0) || !(source.width > 0.0) || !(source.height > 0.0)) {
        return false;
    }
    const bool known_wrap = pixels.wrap == ImagePatternWrap::tile || pixels.wrap == ImagePatternWrap::mirror ||
                            pixels.wrap == ImagePatternWrap::clamp;
    return known_wrap;
}

// A radial or focal gradient's radii: both zero takes the circle of
// `radius` (filled in by emit_gradient), else both positive and finite.
// Other kinds do not read them.
[[nodiscard]] bool valid_radii(const GradientPayload& gradient) noexcept {
    const bool elliptical = gradient.gradient == PaintGradientKind::radial ||
                            gradient.gradient == PaintGradientKind::focal;
    if (!elliptical) {
        return true;
    }
    const Size radii = gradient.radii;
    if (radii.width == 0.0 && radii.height == 0.0) {
        return valid_extent(gradient.radius);
    }
    const bool valid = valid_extent(radii.width) && valid_extent(radii.height) && radii.width > 0.0 &&
                       radii.height > 0.0;
    return valid;
}

// The kinds a recorded call's item is drawn by that call
// (PaintListWriter::set_source_command).
[[nodiscard]] bool sourced_kind(const PaintItemKind kind) noexcept {
    switch (kind) {
    case PaintItemKind::pixels:
    case PaintItemKind::coverage:
    case PaintItemKind::shape:
    case PaintItemKind::gradient:
    case PaintItemKind::shadow:
    case PaintItemKind::glyphs: return true;
    // Fills, groups, clip shapes and live items are not drawn by a recorded call.
    default: return false;
    }
}

template <typename Payload>
[[nodiscard]] std::uint32_t table_index(const std::vector<Payload>& table) noexcept {
    return static_cast<std::uint32_t>(table.size());
}

// Holds the writer's source command at none for one emission, and puts it
// back after.
class SourcePause final {
public:
    explicit SourcePause(PaintSourceCall& source) noexcept : source_(source), held_(source) {
        source_ = PaintSourceCall{};
    }
    SourcePause(const SourcePause&) = delete;
    SourcePause& operator=(const SourcePause&) = delete;
    SourcePause(SourcePause&&) = delete;
    SourcePause& operator=(SourcePause&&) = delete;
    ~SourcePause() { source_ = held_; }

private:
    PaintSourceCall& source_;
    PaintSourceCall held_;
};

} // namespace

bool valid_paint_rect(const Rect rect) noexcept {
    return valid_coordinate(rect.x) && valid_coordinate(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width >= 0.0 && rect.height >= 0.0 &&
           rect.width <= maximum_paint_extent && rect.height <= maximum_paint_extent;
}

Rect pixel_aligned_inside(const Rect rect) noexcept {
    const double left = std::ceil(rect.x);
    const double top = std::ceil(rect.y);
    const double right = std::floor(rect.right());
    const double bottom = std::floor(rect.bottom());
    if (!(right > left) || !(bottom > top)) {
        return Rect{};
    }
    const Rect inside{left, top, right - left, bottom - top};
    return inside;
}

PaintListWriter::PaintListWriter(PaintList& list, const PaintPlane plane) : list_(list), plane_(plane) {
    list_.clear();
}

std::uint32_t PaintListWriter::innermost_clip_shape() const noexcept {
    for (std::size_t index = scopes_.size(); index > 0U; --index) {
        if (scopes_[index - 1U].kind == PaintItemKind::begin_clip_shape) {
            return scopes_[index - 1U].begin;
        }
    }
    return no_paint_index;
}

std::uint32_t PaintListWriter::append(const PaintItemKind kind, const PaintPlacement& placement, const Rect bounds,
                                      const std::uint32_t payload, const bool solid,
                                      const bool replaces_when_solid) {
    if (!placement.map.finite() || !valid_paint_rect(bounds) || !valid_paint_rect(placement.clip)) {
        drop();
        return no_paint_index;
    }
    const Rect mapped = placement.map.bounds_of(bounds);
    if (!valid_paint_rect(mapped)) {
        drop();
        return no_paint_index;
    }
    PaintItem item{};
    item.kind = kind;
    item.plane = plane_;
    item.map = placement.map;
    item.clip = placement.clip;
    item.box = Rect::intersection(mapped, placement.clip);
    item.payload = payload;
    item.clip_shape = innermost_clip_shape();
    std::uint8_t flags = 0U;
    if (solid) {
        flags = static_cast<std::uint8_t>(flags | static_cast<std::uint8_t>(PaintItemFlag::solid));
    }
    // Replaces: solid, at full opacity and coverage (the caller's word), with
    // no shaped clip and a map that keeps rectangles rectangles.
    const bool replaces = solid && replaces_when_solid && item.clip_shape == no_paint_index &&
                          placement.map.axis_aligned();
    if (replaces) {
        flags = static_cast<std::uint8_t>(flags | static_cast<std::uint8_t>(PaintItemFlag::replaces));
        const Rect covers = pixel_aligned_inside(item.box);
        if (!covers.empty()) {
            item.covers = covers;
            flags = static_cast<std::uint8_t>(flags | static_cast<std::uint8_t>(PaintItemFlag::has_covers));
        }
    }
    item.flags = flags;
    const std::uint32_t index = static_cast<std::uint32_t>(list_.items_.size());
    list_.items_.push_back(item);
    const bool sourced = source_.command != no_paint_index && sourced_kind(kind);
    if (sourced) {
        list_.sources_.push_back(static_cast<std::uint32_t>(list_.source_calls_.size()));
        list_.source_calls_.push_back(source_);
    } else {
        list_.sources_.push_back(no_paint_index);
    }
    if (sourced) {
        if (sourced_ == 0U) {
            sourced_first_ = index;
        }
        ++sourced_;
    }
    ++list_.kind_counts_[static_cast<std::size_t>(kind)];
    return index;
}

void PaintListWriter::note_splice(const std::uint32_t command, const std::uint32_t first) {
    const std::uint32_t end = static_cast<std::uint32_t>(list_.items_.size());
    merge_floor_ = end;
    if (end <= first) {
        return;
    }
    list_.splices_.push_back(PaintSplice{command, first, end});
}

void PaintListWriter::set_source_command(const PaintSourceCall& call) noexcept {
    source_ = call;
    sourced_ = 0U;
    sourced_first_ = list_.items_.size();
}

std::size_t PaintListWriter::end_source_command() noexcept {
    const std::size_t taken = sourced_;
    if (taken > 1U) {
        for (std::size_t index = sourced_first_; index < list_.sources_.size(); ++index) {
            list_.sources_[index] = no_paint_index;
        }
    }
    source_ = PaintSourceCall{};
    sourced_ = 0U;
    return taken;
}

namespace {

// Whether two boxes reach no whole pixel in common (each taken outward).
[[nodiscard]] bool pixels_apart(const Rect first, const Rect second) noexcept {
    const bool apart = std::ceil(first.right()) <= std::floor(second.x) ||
                       std::ceil(second.right()) <= std::floor(first.x) ||
                       std::ceil(first.bottom()) <= std::floor(second.y) ||
                       std::ceil(second.bottom()) <= std::floor(first.y);
    return apart;
}

} // namespace

bool PaintListWriter::merge_fill(const PaintPlacement& placement, const Rect box, const Color color) noexcept {
    // Only fills are looked back over, so a scope's begin or end stops the
    // search: a fill is merged only into one in the same scopes.
    if (box.empty()) {
        return false;
    }
    const std::uint32_t clip_shape = innermost_clip_shape();
    const std::size_t end = list_.items_.size();
    const std::size_t floor = std::max(merge_floor_, end > fill_merge_reach ? end - fill_merge_reach : 0U);
    for (std::size_t index = end; index > floor; --index) {
        PaintItem& item = list_.items_[index - 1U];
        if (item.kind != PaintItemKind::fill) {
            return false;
        }
        const bool same = list_.fills_[item.payload].color == color && item.map == placement.map &&
                          item.clip == placement.clip && item.clip_shape == clip_shape && !item.box.empty();
        if (same) {
            const Rect& was = item.box;
            const bool below = was.x == box.x && was.width == box.width && was.bottom() == box.y;
            const bool beside = was.y == box.y && was.height == box.height && was.right() == box.x;
            if (below || beside) {
                const Rect merged = below ? Rect{was.x, was.y, was.width, box.bottom() - was.y}
                                          : Rect{was.x, was.y, box.right() - was.x, was.height};
                // The far edge as the new box has it, exactly.
                if (merged.bottom() != box.bottom() || merged.right() != box.right()) {
                    return false;
                }
                item.box = merged;
                if (item.replaces()) {
                    const Rect covers = pixel_aligned_inside(merged);
                    item.covers = covers;
                    const std::uint8_t flag = static_cast<std::uint8_t>(PaintItemFlag::has_covers);
                    item.flags = covers.empty() ? static_cast<std::uint8_t>(item.flags & static_cast<std::uint8_t>(~flag))
                                                : static_cast<std::uint8_t>(item.flags | flag);
                }
                return true;
            }
        }
        // Passed over only when its pixels are apart from the new fill's.
        if (!pixels_apart(item.box, box)) {
            return false;
        }
    }
    return false;
}

bool PaintListWriter::emit_fill(const PaintPlacement& placement, const Rect rect, const Color color) {
    const bool placeable = placement.map.finite() && valid_paint_rect(rect) && valid_paint_rect(placement.clip);
    if (placeable) {
        const Rect mapped = placement.map.bounds_of(rect);
        if (valid_paint_rect(mapped) && merge_fill(placement, Rect::intersection(mapped, placement.clip), color)) {
            return true;
        }
    }
    const std::uint32_t payload = table_index(list_.fills_);
    if (append(PaintItemKind::fill, placement, rect, payload, color.alpha == 255U, true) == no_paint_index) {
        return false;
    }
    list_.fills_.push_back(FillPayload{color});
    return true;
}

bool PaintListWriter::emit_pixels(const PaintPlacement& placement, PixelsPayload pixels, const bool solid) {
    if (!valid_paint_rect(pixels.source_region) || !std::isfinite(pixels.opacity) || !valid_pattern(pixels)) {
        drop();
        return false;
    }
    // A hatch is drawn whole: its opacity is its colours' alphas.
    if (pixels.source == PixelSource::hatch) {
        pixels.opacity = 1.0;
    }
    const std::uint32_t payload = table_index(list_.pixels_);
    const bool full = pixels.opacity >= 1.0;
    if (append(PaintItemKind::pixels, placement, pixels.destination, payload, solid, full) == no_paint_index) {
        return false;
    }
    list_.pixels_.push_back(std::move(pixels));
    return true;
}

bool PaintListWriter::emit_coverage(const PaintPlacement& placement, const Rect bounds, CoveragePayload coverage) {
    if (!valid_point(coverage.origin) || !coverage.mask) {
        drop();
        return false;
    }
    const std::uint32_t payload = table_index(list_.coverage_);
    if (append(PaintItemKind::coverage, placement, bounds, payload, false, false) == no_paint_index) {
        return false;
    }
    list_.coverage_.push_back(std::move(coverage));
    return true;
}

bool PaintListWriter::emit_kept(const PaintPlacement& placement, const KeptPaintProduct& product, const Color color) {
    // The product is in device pixels already: an identity map, the clip
    // as given (it is in device space after the map). Its map is not the
    // call's, so it is drawn from the product, never by the call.
    const SourcePause paused(source_);
    PaintPlacement device{};
    device.clip = placement.clip;
    if (product.form == KeptPaintProduct::Form::coverage) {
        CoveragePayload coverage{};
        coverage.origin = Point{product.device_bounds.x, product.device_bounds.y};
        coverage.color = color;
        coverage.mask = product.mask;
        const bool emitted = emit_coverage(device, product.device_bounds, std::move(coverage));
        return emitted;
    }
    PixelsPayload pixels{};
    pixels.source = PixelSource::part_raster;
    pixels.destination = product.device_bounds;
    pixels.opacity = 1.0;
    pixels.sampling = ImageSampling::nearest;
    pixels.part_raster = product.raster;
    const bool solid = product.raster && (*product.raster).opaque();
    const bool emitted = emit_pixels(device, std::move(pixels), solid);
    return emitted;
}

bool PaintListWriter::emit_clipped_pixels(const PaintPlacement& placement, std::shared_ptr<const PartRaster> raster,
                                          const Rect device_bounds, const double opacity) {
    const SourcePause paused(source_);
    PaintPlacement device{};
    device.clip = placement.clip;
    PixelsPayload pixels{};
    pixels.source = PixelSource::part_raster;
    pixels.destination = device_bounds;
    pixels.opacity = opacity;
    pixels.sampling = ImageSampling::nearest;
    const bool solid = raster && (*raster).opaque();
    pixels.part_raster = std::move(raster);
    const bool emitted = emit_pixels(device, std::move(pixels), solid);
    return emitted;
}

bool PaintListWriter::emit_shape(const PaintPlacement& placement, const Rect bounds, ShapePayload shape) {
    if (!valid_geometry(shape.geometry) || !std::isfinite(shape.stroke.width)) {
        drop();
        return false;
    }
    if (keeper_ != nullptr) {
        const KeptPaintProduct kept = (*keeper_).keep_shape(placement, bounds, shape);
        if (kept.kept()) {
            return emit_kept(placement, kept, shape.stroked ? shape.stroke.color : shape.color);
        }
    }
    const std::uint32_t payload = table_index(list_.shapes_);
    const bool solid = shape.stroked ? shape.stroke.color.alpha == 255U : shape.color.alpha == 255U;
    if (append(PaintItemKind::shape, placement, bounds, payload, solid, false) == no_paint_index) {
        return false;
    }
    list_.shapes_.push_back(std::move(shape));
    return true;
}

bool PaintListWriter::emit_gradient(const PaintPlacement& placement, const Rect bounds, GradientPayload gradient) {
    bool valid = valid_geometry(gradient.geometry) && valid_point(gradient.start) && valid_point(gradient.end) &&
                 std::isfinite(gradient.radius) && std::isfinite(gradient.focal_radius) && valid_radii(gradient) &&
                 valid_gradient_stops(std::span<const GradientStop>(gradient.stops.data(), gradient.stops.size()));
    if (!valid) {
        drop();
        return false;
    }
    // A radial or focal written as a circle carries its radii from here on:
    // Generate, the keeper and the compare read only `radii`.
    const bool elliptical = gradient.gradient == PaintGradientKind::radial ||
                            gradient.gradient == PaintGradientKind::focal;
    if (elliptical && gradient.radii.width == 0.0 && gradient.radii.height == 0.0) {
        gradient.radii = Size{gradient.radius, gradient.radius};
    }
    if (keeper_ != nullptr) {
        const KeptPaintProduct kept = (*keeper_).keep_gradient(placement, bounds, gradient);
        if (kept.kept()) {
            return emit_kept(placement, kept, Color{});
        }
    }
    // Sampled once here, read at every draw (Generate's gradient kernel).
    GradientRamp ramp{};
    sample_gradient_ramp(std::span<const GradientStop>(gradient.stops.data(), gradient.stops.size()), ramp);
    gradient.ramp = gui_forms::detail::make_library_shared<const GradientRamp>(std::move(ramp));
    bool solid = !gradient.stops.empty();
    for (const GradientStop& stop : gradient.stops) {
        if (stop.color.alpha != 255U) {
            solid = false;
        }
    }
    const std::uint32_t payload = table_index(list_.gradients_);
    if (append(PaintItemKind::gradient, placement, bounds, payload, solid, false) == no_paint_index) {
        return false;
    }
    list_.gradients_.push_back(std::move(gradient));
    return true;
}

// As emit_gradient, with the producer's ramp in place of one sampled here: a
// payload whose prepared ramp is not valid_prepared_gradient_ramp is
// dropped. Never kept: the keeper makes its products from the stops, which
// would not draw the prepared ramp.
bool PaintListWriter::emit_prepared_gradient(const PaintPlacement& placement, const Rect bounds,
                                             GradientPayload gradient) {
    const PreparedGradientRamp prepared{gradient.prepared_owner, gradient.prepared_offsets, gradient.prepared_samples};
    const bool valid = valid_geometry(gradient.geometry) && valid_point(gradient.start) && valid_point(gradient.end) &&
                       std::isfinite(gradient.radius) && std::isfinite(gradient.focal_radius) && valid_radii(gradient) &&
                       valid_prepared_gradient_ramp(prepared);
    if (!valid) {
        drop();
        return false;
    }
    const bool elliptical = gradient.gradient == PaintGradientKind::radial ||
                            gradient.gradient == PaintGradientKind::focal;
    if (elliptical && gradient.radii.width == 0.0 && gradient.radii.height == 0.0) {
        gradient.radii = Size{gradient.radius, gradient.radius};
    }
    gradient.ramp = nullptr;
    // Solid where every sample of the ramp is opaque: the alpha is the top
    // byte of each premultiplied BGRA word.
    bool solid = !gradient.prepared_samples.empty();
    for (const std::uint32_t sample : gradient.prepared_samples) {
        if ((sample >> 24U) != 0xFFU) {
            solid = false;
        }
    }
    const std::uint32_t payload = table_index(list_.gradients_);
    if (append(PaintItemKind::gradient, placement, bounds, payload, solid, false) == no_paint_index) {
        return false;
    }
    list_.gradients_.push_back(std::move(gradient));
    return true;
}

bool PaintListWriter::emit_shadow(const PaintPlacement& placement, const Rect bounds, ShadowPayload shadow) {
    if (!valid_paint_rect(shadow.rect) || !valid_point(shadow.offset) || !std::isfinite(shadow.blur) ||
        !std::isfinite(shadow.spread) || shadow.blur < 0.0) {
        drop();
        return false;
    }
    if (keeper_ != nullptr) {
        const KeptPaintProduct kept = (*keeper_).keep_shadow(placement, bounds, shadow);
        if (kept.kept()) {
            return emit_kept(placement, kept, shadow.color);
        }
    }
    const std::uint32_t payload = table_index(list_.shadows_);
    if (append(PaintItemKind::shadow, placement, bounds, payload, false, false) == no_paint_index) {
        return false;
    }
    list_.shadows_.push_back(std::move(shadow));
    return true;
}

bool PaintListWriter::emit_glyphs(const PaintPlacement& placement, const Rect bounds, GlyphsPayload glyphs) {
    if (!valid_paint_rect(glyphs.rect) || !std::isfinite(glyphs.degrees)) {
        drop();
        return false;
    }
    const std::uint32_t payload = table_index(list_.glyphs_);
    if (append(PaintItemKind::glyphs, placement, bounds, payload, false, false) == no_paint_index) {
        return false;
    }
    list_.glyphs_.push_back(std::move(glyphs));
    return true;
}

bool PaintListWriter::begin_group(const PaintPlacement& placement, GroupPayload group) {
    if (!std::isfinite(group.opacity) || !std::isfinite(group.reach) || group.reach < 0.0) {
        drop();
        return false;
    }
    const Rect reached{group.bounds.x - group.reach, group.bounds.y - group.reach,
                       group.bounds.width + 2.0 * group.reach, group.bounds.height + 2.0 * group.reach};
    const std::uint32_t payload = table_index(list_.groups_);
    const std::uint32_t index = append(PaintItemKind::begin_group, placement, reached, payload, false, false);
    if (index == no_paint_index) {
        return false;
    }
    list_.groups_.push_back(std::move(group));
    scopes_.push_back(OpenScope{index, PaintItemKind::begin_group});
    list_.closed_ = false;
    return true;
}

bool PaintListWriter::begin_clip_shape(const PaintPlacement& placement, ClipShapePayload clip) {
    if (!valid_geometry(clip.geometry)) {
        drop();
        return false;
    }
    const std::uint32_t payload = table_index(list_.clip_shapes_);
    const std::uint32_t index =
        append(PaintItemKind::begin_clip_shape, placement, clip.geometry.rect, payload, false, false);
    if (index == no_paint_index) {
        return false;
    }
    list_.clip_shapes_.push_back(std::move(clip));
    scopes_.push_back(OpenScope{index, PaintItemKind::begin_clip_shape});
    list_.closed_ = false;
    return true;
}

bool PaintListWriter::end_scope(const PaintItemKind begin_kind, const PaintItemKind end_kind) {
    if (scopes_.empty() || scopes_.back().kind != begin_kind) {
        drop();
        return false;
    }
    const std::uint32_t begin = scopes_.back().begin;
    scopes_.pop_back();
    PaintItem item{};
    item.kind = end_kind;
    item.plane = plane_;
    item.partner = begin;
    item.clip_shape = innermost_clip_shape();
    const std::uint32_t index = static_cast<std::uint32_t>(list_.items_.size());
    list_.items_.push_back(item);
    list_.sources_.push_back(no_paint_index);
    list_.items_[begin].partner = index;
    ++list_.kind_counts_[static_cast<std::size_t>(end_kind)];
    if (scopes_.empty()) {
        list_.closed_ = true;
    }
    return true;
}

bool PaintListWriter::end_group() { return end_scope(PaintItemKind::begin_group, PaintItemKind::end_group); }

bool PaintListWriter::end_clip_shape() {
    return end_scope(PaintItemKind::begin_clip_shape, PaintItemKind::end_clip_shape);
}

bool PaintListWriter::append_copy(const PaintList& source, const PaintItem& item) {
    // A copied item is never merged into (merge_fill).
    merge_floor_ = list_.items_.size() + 1U;
    if (item.kind == PaintItemKind::end_group) {
        return end_group();
    }
    if (item.kind == PaintItemKind::end_clip_shape) {
        return end_clip_shape();
    }
    PaintItem copy = item;
    copy.plane = plane_;
    copy.partner = no_paint_index;
    copy.clip_shape = innermost_clip_shape();
    if (copy.clip_shape != no_paint_index) {
        const std::uint8_t lost = static_cast<std::uint8_t>(static_cast<std::uint8_t>(PaintItemFlag::replaces) |
                                                            static_cast<std::uint8_t>(PaintItemFlag::has_covers));
        copy.flags = static_cast<std::uint8_t>(copy.flags & static_cast<std::uint8_t>(~lost));
        copy.covers = Rect{};
    }
    switch (item.kind) {
    case PaintItemKind::fill:
        copy.payload = table_index(list_.fills_);
        list_.fills_.push_back(source.fill(item));
        break;
    case PaintItemKind::pixels:
        copy.payload = table_index(list_.pixels_);
        list_.pixels_.push_back(source.pixels(item));
        break;
    case PaintItemKind::coverage:
        copy.payload = table_index(list_.coverage_);
        list_.coverage_.push_back(source.coverage(item));
        break;
    case PaintItemKind::shape:
        copy.payload = table_index(list_.shapes_);
        list_.shapes_.push_back(source.shape(item));
        break;
    case PaintItemKind::gradient:
        copy.payload = table_index(list_.gradients_);
        list_.gradients_.push_back(source.gradient(item));
        break;
    case PaintItemKind::shadow:
        copy.payload = table_index(list_.shadows_);
        list_.shadows_.push_back(source.shadow(item));
        break;
    case PaintItemKind::glyphs:
        copy.payload = table_index(list_.glyphs_);
        list_.glyphs_.push_back(source.glyphs(item));
        break;
    case PaintItemKind::begin_group:
        copy.payload = table_index(list_.groups_);
        list_.groups_.push_back(source.group(item));
        break;
    case PaintItemKind::begin_clip_shape:
        copy.payload = table_index(list_.clip_shapes_);
        list_.clip_shapes_.push_back(source.clip_shape(item));
        break;
    case PaintItemKind::live:
        copy.payload = table_index(list_.live_);
        list_.live_.push_back(source.live(item));
        break;
    // The end markers returned above, and count is no item's kind: the copy is dropped.
    default:
        drop();
        return false;
    }
    const std::uint32_t index = static_cast<std::uint32_t>(list_.items_.size());
    list_.items_.push_back(copy);
    // The source's call, by its index there (a snapshot copies its
    // commands index for index; a side list's items have none).
    const std::size_t at = static_cast<std::size_t>(&item - source.items().data());
    const PaintSourceCall* const call = at < source.items().size() ? source.source_call(at) : nullptr;
    if (call != nullptr) {
        list_.sources_.push_back(static_cast<std::uint32_t>(list_.source_calls_.size()));
        list_.source_calls_.push_back(*call);
    } else {
        list_.sources_.push_back(no_paint_index);
    }
    ++list_.kind_counts_[static_cast<std::size_t>(copy.kind)];
    if (copy.kind == PaintItemKind::begin_group || copy.kind == PaintItemKind::begin_clip_shape) {
        scopes_.push_back(OpenScope{index, copy.kind});
        list_.closed_ = false;
    }
    return true;
}

void PaintListWriter::own_snapshot_payloads(
    const std::span<const std::shared_ptr<const PartRaster>> command_rasters) noexcept {
    for (PixelsPayload& pixels : list_.pixels_) {
        pixels.retained.reset();
        const bool mapped = pixels.command != no_paint_index && pixels.command < command_rasters.size();
        if (mapped && command_rasters[pixels.command]) {
            pixels.part_raster = command_rasters[pixels.command];
        }
    }
    for (GlyphsPayload& glyphs : list_.glyphs_) {
        glyphs.retained.reset();
    }
}

bool PaintListWriter::emit_live(const PaintPlacement& placement, LivePayload live) {
    if (!std::isfinite(live.opacity)) {
        drop();
        return false;
    }
    const std::uint32_t payload = table_index(list_.live_);
    if (append(PaintItemKind::live, placement, live.destination, payload, false, false) == no_paint_index) {
        return false;
    }
    list_.live_.push_back(std::move(live));
    return true;
}

bool PaintListWriter::finish() {
    const bool was_closed = scopes_.empty();
    while (!scopes_.empty()) {
        const PaintItemKind kind = scopes_.back().kind;
        drop();
        static_cast<void>(end_scope(kind, kind == PaintItemKind::begin_group ? PaintItemKind::end_group
                                                                             : PaintItemKind::end_clip_shape));
    }
    list_.closed_ = was_closed;
    return was_closed;
}

} // namespace gui_forms::detail

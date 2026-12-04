#include "direct_emission.hpp"

#include <cmath>
#include <utility>

// Direct emission (direct_emission.hpp).

namespace gui_forms::detail {

PaintPlacement picture_placement(const double recording_scale, const Point origin, const bool clipped,
                                 const Rect logical_clip) noexcept {
    PaintPlacement placement{};
    const double scale = std::isfinite(recording_scale) && recording_scale > 0.0 ? recording_scale : 1.0;
    placement.map = PaintMap::scale_translation(scale, origin.x * scale, origin.y * scale);
    if (clipped) {
        // The clip is in the picture's coordinates already (the recorder's
        // clips are summed there), so it is scaled, not translated.
        const PaintMap clip_map = PaintMap::scale_translation(scale, 0.0, 0.0);
        placement.clip = clip_map.bounds_of(logical_clip);
    }
    return placement;
}

std::optional<Rect> paint_list_logical_extent(const PaintList& list, const double recording_scale) noexcept {
    if (list.empty() || !std::isfinite(recording_scale) || !(recording_scale > 0.0)) return std::nullopt;
    Rect reached{};
    bool any = false;
    for (const PaintItem& item : list.items()) {
        if (item.box.empty()) continue;
        reached = any ? Rect::united(reached, item.box) : item.box;
        any = true;
    }
    if (!any) return Rect{};
    const double inverse = 1.0 / recording_scale;
    const Rect logical{reached.x * inverse, reached.y * inverse, reached.width * inverse, reached.height * inverse};
    return logical;
}

Size part_raster_logical_size(const PartRaster& raster) noexcept {
    const DeviceExtent extent = raster.extent();
    const double scale = raster.scale().value;
    const Size size{static_cast<double>(extent.width) / scale, static_cast<double>(extent.height) / scale};
    return size;
}

bool emit_part_raster(PaintListWriter& writer, const PaintPlacement& placement, const PixelSource source,
                      const std::shared_ptr<const PartRaster>& raster, const Point origin, const double opacity) {
    if (!raster) return false;
    const Size size = part_raster_logical_size(*raster);
    const Rect destination{origin.x, origin.y, size.width, size.height};
    const bool emitted = emit_part_raster_scaled(writer, placement, source, raster, destination, opacity);
    return emitted;
}

bool emit_part_raster_scaled(PaintListWriter& writer, const PaintPlacement& placement, const PixelSource source,
                             const std::shared_ptr<const PartRaster>& raster, const Rect destination,
                             const double opacity) {
    if (!raster) return false;
    PixelsPayload pixels{};
    pixels.source = source;
    pixels.destination = destination;
    pixels.opacity = opacity;
    pixels.part_raster = raster;
    // Solid from the raster's recorded opacity alone: the writer adds the
    // opacity, the shaped clip and the map to decide replaces and covers.
    const bool solid = (*raster).opaque();
    const bool emitted = writer.emit_pixels(placement, std::move(pixels), solid);
    return emitted;
}

bool emit_baked_material(PaintListWriter& writer, const PaintPlacement& placement, const PixelSource source,
                         const std::shared_ptr<const SurfaceMaterial>& material,
                         const std::shared_ptr<const PartRaster>& raster, const Rect bounds, const double outset) {
    if (!raster || !std::isfinite(outset)) return false;
    const Size size = part_raster_logical_size(*raster);
    PixelsPayload pixels{};
    pixels.source = source;
    pixels.destination = Rect{bounds.x - outset, bounds.y - outset, size.width, size.height};
    pixels.opacity = 1.0;
    pixels.part_raster = raster;
    pixels.material = material;
    const bool solid = (*raster).opaque();
    const bool emitted = writer.emit_pixels(placement, std::move(pixels), solid);
    return emitted;
}

} // namespace gui_forms::detail

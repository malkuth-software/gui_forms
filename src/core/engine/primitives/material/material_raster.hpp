#pragma once

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace gui_forms::detail {

// A material painted outside the theme engine (paint_surface_material) baked
// by the engine's material kernel (stage T4, owner 2026-11-07: one
// rasteriser), so that it has the pixels it would have as a part's face.

// How paint_surface_material draws `material`, which is valid and
// unfinished:
// - layers: as painter commands (paint_material_layers). A lone solid fill
//   with square corners, nothing else, is one fill_rect, the kernel's
//   pixels on device-aligned bounds; and an image or procedural fill needs
//   the window's resources, which the kernel reads only through the theme
//   engine.
// - kernel: baked by the material kernel.
enum class MaterialPainting : std::uint8_t { layers, kernel };
[[nodiscard]] MaterialPainting material_painting(const SurfaceMaterial& material) noexcept;

// The material the kernel bakes for paint_surface_material: `material`
// without what paint_surface_material has never drawn (its per-corner
// radii, part filters, mask and reflection; surface_material_types.hpp), so
// both draw the same material. Empty when `material` has none of them.
[[nodiscard]] std::optional<SurfaceMaterial> material_as_painted(const SurfaceMaterial& material);

// How far the raster reaches outside the box, in logical units, on every
// side: the material primitive's outset (material_outset), so the box sits
// in the raster as it does in a part's, or more where the outer shadows
// and glows reach further (surface_material_visual_outsets), rounded up.
[[nodiscard]] double material_raster_outset(const SurfaceMaterial& material) noexcept;

// A raster of `material` (MaterialPainting::kernel, as painted) over a box
// of `logical_size` at `scale`, covering the box grown by `outset` on every
// side: assembled from a shorter reference where the material's slice plan
// allows (material_slice_plan), else baked whole. A dithered material is
// baked with the strongest dither within the bake budget
// (material_affordable_dither), so a dither alone never nulls it. Null
// when the raster
// would not fit (maximum_part_raster_side), the scale is outside
// [minimum_device_scale, maximum_device_scale], or the bake would take more
// than the bake budget (maximum_material_bake_effort): the caller then
// draws the layers. A new raster, shared read-only once returned.
[[nodiscard]] std::shared_ptr<const PartRaster> bake_material_raster(const SurfaceMaterial& material,
                                                                     Size logical_size, DeviceScale scale,
                                                                     double outset);

// The most bytes of material slice references one window keeps
// (MaterialReferences): a few kilobytes each, so hundreds of materials.
inline constexpr std::size_t material_reference_budget_bytes = 4U * 1024U * 1024U;

// A window's material slice references (E7r): the reference a sliced
// material raster is drawn from, kept by the material baked, the
// reference's extent, the scale and the outset, so that every control
// painting one material shares one reference whatever its size, and no
// control keeps pixels of its own for it. At most
// material_reference_budget_bytes of references are held, the least
// recently used dropped first; a dropped reference lives on while a raster
// drawn from it does. Owner: the window (EngineRecorders), given to its
// recorders (RecordingPainter::set_material_references). Root thread only.
class MaterialReferences final {
public:
    // The reference held for the key, or null.
    [[nodiscard]] std::shared_ptr<const PartRaster> find(const SurfaceMaterial& material, DeviceExtent extent,
                                                         DeviceScale scale, double outset) noexcept;
    // Holds `reference` for the key, dropping the least recently used
    // references past the budget; one larger than the budget is not held.
    void hold(const SurfaceMaterial& material, DeviceExtent extent, DeviceScale scale, double outset,
              std::shared_ptr<const PartRaster> reference);
    // The references' bytes and how many are held now.
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_; }
    [[nodiscard]] std::size_t count() const noexcept { return entries_.size(); }

private:
    struct Entry final {
        SurfaceMaterial material{};
        DeviceExtent extent{};
        DeviceScale scale{};
        double outset{};
        std::shared_ptr<const PartRaster> reference{};
        std::uint64_t last_used{};
    };
    std::vector<Entry> entries_{};
    std::size_t bytes_{};
    std::uint64_t uses_{};
};

// bake_material_raster, its slice reference shared through `references`
// (null: baked for this raster alone). A sliced material's raster is then
// a sliced raster (PartRaster::create_sliced) of the shared reference.
[[nodiscard]] std::shared_ptr<const PartRaster> bake_material_raster(const SurfaceMaterial& material,
                                                                     Size logical_size, DeviceScale scale,
                                                                     double outset, MaterialReferences* references);

} // namespace gui_forms::detail

#pragma once

#include "../../core/collections/vector.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/part_table/engine_part_table.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

// What the part rasters under one control cost and save, read from the
// records the window's engine keeps (SurfaceRoot::engine_parts). A part's
// raster is shared when several records hold the same storage: a sliced
// raster's storage is its reference, which every size of one look shares.
namespace gui_forms::gallery {

// One part of one kind of control, drawn at one size in one set of states,
// whose controls hold more than one raster between them. `pictures` counts
// the different pixels among those rasters: rasters past it are copies.
struct SeparateRasters final {
    // The control's id in manifests/controls.json, and its part's name.
    std::string_view kind{};
    std::string_view part{};
    DeviceExtent extent{};
    std::size_t controls{};
    std::size_t rasters{};
    std::size_t pictures{};
    // The bytes the rasters hold.
    std::size_t bytes{};
};

struct RasterReuse final {
    // The parts that hold a raster now, the rasters they hold between them
    // and those rasters' bytes. An evicted raster is not held.
    std::size_t parts{};
    std::size_t rasters{};
    std::size_t bytes{};
    // The paints answered from a held raster, over the parts' lives.
    std::uint64_t draws_served{};
    // Most bytes first.
    stx::Vector<SeparateRasters> separate{};
};

// The part rasters `table` holds for `root` and every control under it.
// Reads each live record once; the names it answers point into the
// controls' anatomies and the table's records, valid until the window
// paints or its controls change. UI thread.
[[nodiscard]] RasterReuse read_raster_reuse(const EnginePartTable& table GUI_FORMS_LIFETIMEBOUND,
                                            const Control::Ptr& root GUI_FORMS_LIFETIMEBOUND);

} // namespace gui_forms::gallery

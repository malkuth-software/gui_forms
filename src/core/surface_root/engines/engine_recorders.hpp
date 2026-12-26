#pragma once

// The describe engine's recorders (structure refactor E-3): one for
// specifying (a control's routines record into it, its parts kept as
// entries), one for overlaying (the overlay a control paints above its
// descendants, Control::paints_overlay, recorded on its own as it is
// painted) and one for presenting (a chunk recorded from a specification).
// Owner: the surface root (SurfaceRoot::engine_recorders), made at first
// use. Each is reset before every use (RecordingPainter::reset), keeping its
// capacity; the immediate path's recordings construct their own.
// Beside them the window's keeper (drawing sub-plan 11, paint_keeper.hpp),
// which every recording of the window writes through (SurfaceRoot::
// paint_keeper sets its budget), and its material slice references
// (material_raster.hpp), which every recording of the window bakes with.

#include "../../display/paint_list/paint_keeper.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../engine/primitives/material/material_raster.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

struct EngineRecorders final : public LibraryAllocated {
    RecordingPainter specifying{};
    RecordingPainter overlaying{};
    RecordingPainter presenting{};
    PaintKeeper keeper{minimum_kept_product_budget_bytes};
    MaterialReferences material_references{};
};

} // namespace gui_forms::detail

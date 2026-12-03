#pragma once

// The describe engine's recorders (structure refactor E-3): one for
// specifying (a control's routines record into it, its parts kept as
// entries) and one for presenting (a chunk recorded from a specification).
// Owner: the surface root (SurfaceRoot::engine_recorders), made at first
// use. Each is reset before every use (RecordingPainter::reset), keeping its
// capacity; the immediate path's recordings construct their own.

#include "../../display/recording_painter/recording_painter.hpp"

namespace gui_forms::detail {

struct EngineRecorders final {
    RecordingPainter specifying{};
    RecordingPainter presenting{};
};

} // namespace gui_forms::detail

// The specification pass's side of painting (structure refactor stage B,
// 2.2 to 2.4): a part painted in a control's specification run is stored as
// an entry of that control's retained specification (tracker::
// SpecifiedParts) instead of being painted, and the covers the routine
// reports are kept at their place.

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/recording_painter/recording_painter.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "../access/surface_engine_access.hpp"

#include <new>

namespace gui_forms {

bool detail::specified_part_stored(Painter& painter, const Control& control, const PartPaint& part) {
    SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr) return false;
    const bool stored = detail::SurfaceEngineAccess::store_specified_part(*root, painter, control, part);
    return stored;
}

bool SurfaceRoot::store_specified_part(const Painter& painter, const Control& control, const PartPaint& part) {
    // The identity test: this root runs a specification and `painter` is
    // its recorder. Any other painter paints the part at once.
    const Painter* const recorder = recording_painter_;
    if (specifying_parts_ == nullptr || recorder != &painter) return false;
    if (!detail::ControlTreeAccess::indexed_by(control, control_table_)) return false;
    const detail::tracker::Slot subject = detail::ControlTreeAccess::surface_slot_(control);
    const std::size_t place = (*recording_painter_).command_count();
    const bool stored = (*specifying_parts_).append_part(part, subject, place);
    return stored;
}

void SurfaceRoot::note_specified_cover(const Rect local) const noexcept {
    if (specifying_parts_ == nullptr || recording_painter_ == nullptr) return;
    const std::size_t place = (*recording_painter_).command_count();
    try {
        static_cast<void>((*specifying_parts_).append_cover(local, place));
    } catch (const std::bad_alloc&) {
        // No entry: the recording from the entries simply has no cover there.
    }
}

void SurfaceRoot::note_specification_painted_at_once() const noexcept {
    if (specifying_parts_ != nullptr) (*specifying_parts_).note_painted_at_once();
}

} // namespace gui_forms

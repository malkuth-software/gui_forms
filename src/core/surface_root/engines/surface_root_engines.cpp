// The three engines (structure refactor E-3; ENGINES_DESIGN.md): the frame
// as one fixed sequence, run before the region is asked for.
//
//   settle    the marks recorded since the last frame, each decided once;
//   resolve   each control owing its resolution (resolve_owed);
//   layout    measure and arrange what is marked for it;
//   describe  each shown control owing its description (describe_owed)
//             runs its paint routines once, into its specification and
//             chunk; one not shown is deferred (describe_deferred);
//   present   each control owing a presentation (present_owed) is recorded
//             again from its specification, no routine run;
//   collect   each control described or presented puts the union of its
//             old and new chunk's extents on the repaint list.
//
// Each engine walks its segment bitset by index, in slot order: nothing is
// visited for a control with no bit, and no tree is walked but the ancestor
// links of the controls with a bit (shown, the window frame).

#include "gui_forms/surface_root/surface_root.hpp"

#include "engine_recorders.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "../../tracker/parts/specified_parts.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../control/control/control_tree_walk.hpp"
#include "../../failure/fail_fast.hpp"
#include "../overlay/overlay_attachment.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/tracker/segment/segment.hpp"

#include <stxlib/numeric_text.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {

namespace detail {

void destroy_engine_recorders(EngineRecorders* const recorders) noexcept {
    delete recorders;
}

} // namespace detail


detail::EngineRecorders& SurfaceRoot::engine_recorders() {
    if (!frame_.engine_recorders) {
        std::unique_ptr<detail::EngineRecorders> made = std::make_unique<detail::EngineRecorders>();
        frame_.engine_recorders.reset(made.release());
    }
    return *frame_.engine_recorders;
}

void SurfaceRoot::yield_caches_to_pressure() noexcept {
    engine_parts_.yield_to_pressure();
    if (frame_.engine_recorders) {
        (*frame_.engine_recorders).keeper.yield_to_pressure();
    }
}









} // namespace gui_forms

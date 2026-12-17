#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/engine/part_shape/part_shape.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Window;

// Window guideline checks (gui-study item 16): four checks an application
// runs on any window, from its SemanticSnapshot and its rendered pixels.
// Each is a test helper and, all four together, the MCP inspect section
// `guidelines`. Each finding names the node and its bounds.
//
// - Target size ("target_size"): every enabled, shown node with a press or
//   select action has bounds of at least minimum_target_extent on each
//   side, or, smaller, no other such target inside the circle of
//   minimum_target_extent diameter on its centre (owner ruling on the
//   handoff's item 33, 2026-12-15). A target inside another (a tab's close
//   mark) is the other's part and is measured against the rest only. This
//   is the click rule: a click hits what is drawn.
// - Touch target size ("touch_target_size"): the same targets under the
//   touch rule (part_shape.hpp, the owner's rules of 2026-12-15): the
//   region the touch selection assigns each small target (HitRegion::
//   effective, its box and the part of its owned padding the selection
//   gives it) is at least minimum_target_extent on each side, or the
//   circle of that diameter on its centre touches no other target's
//   region (hit_target_meets_minimum, R6). A target inside another is
//   measured against the rest only.
// - Named actions ("named_action"): every node that publishes an action
//   has a non-empty name.
// - Rendered text contrast ("text_contrast"): for every enabled, shown node
//   that shows text, the text's colour is measured against its ground
//   inside its text region, and their WCAG ratio must reach 4.5, or 3 for
//   large text (18 units, or 14 bold). The text region is the hull of the
//   boxes of the text runs drawn inside the node's bounds less a 1-unit
//   edge: by its control (its nearest control, for a virtual child), or,
//   where that draws none there, by controls inside it (a composite's
//   inner editor or strip); so a border, a check box's indicator or a spin
//   button is not read as the text. Runs under a tenth opaque are not text
//   to be read and are left out. Where every run taken is from a current
//   paint list, the text is each run's own colour (over the ground where
//   it is translucent) and the ground the region's most frequent pixel, so
//   anti-aliased glyphs measure at their nominal colour. Where a current
//   paint list places no run there, the node is not judged: nothing there
//   is drawn as text. Only where no current paint list is known is the
//   raster read alone (in the run hull, or the bounds less a 3-unit frame
//   and the control's padding): split at the middle luminance of the
//   colours there into a light and a dark group, the most frequent colour
//   of each taken as the ground and the text. Each region is cut to what
//   the control's ancestors let it show. The raster is bit-identical
//   across hosts, so the check is too.

// The smallest target side, and the circle's diameter, in window units.
inline constexpr double minimum_target_extent = 24.0;

// One finding. `check` names the check (static text); `detail` says what
// was found.
struct GUI_FORMS_API WindowGuidelineFinding final {
    std::string_view check;
    std::string detail;
    std::uint64_t runtime_id{};
    std::string stable_id;
    SemanticRole role{SemanticRole::generic};
    Rect bounds{};
};

// Appends a target_size finding for each undersized, crowded target. An
// item of a list, tree, table or tree grid that is short only where the
// collection's viewport cuts it (a row half scrolled out) is judged by its
// whole box, which scrolling shows, and is not reported.
GUI_FORMS_API void check_target_sizes(const SemanticSnapshot& snapshot, std::vector<WindowGuidelineFinding>& findings);
// Appends a touch_target_size finding for each small target that fails the
// touch rule (R6). A collection's item cut by its viewport is not judged,
// as for check_target_sizes; it is still another target's neighbour. The
// window is the hull of the snapshot's roots. Nothing is judged for more
// than maximum_hit_targets targets.
GUI_FORMS_API void check_touch_target_sizes(const SemanticSnapshot& snapshot,
                                            std::vector<WindowGuidelineFinding>& findings);

// One pointer target of a snapshot as the touch selection lays it out: its
// node's runtime id, its drawn box (window units), its region
// (HitRegion: the padded box and the region the selection assigns it),
// whether its collection's viewport cuts it, and whether it meets the
// touch minimum (hit_target_meets_minimum; true for a larger target).
struct GUI_FORMS_API TouchTargetRegion final {
    std::uint64_t runtime_id{};
    Rect drawn{};
    HitRegion region{};
    bool cut{};
    bool meets_minimum{};
};
// Replaces `regions` with the touch layout check_touch_target_sizes judges:
// the snapshot's pointer targets in snapshot order, laid out by
// assign_hit_regions in the hull of its roots. Empty for no targets or more
// than maximum_hit_targets. For a diagnostic view (the Gallery's Hit areas
// page draws it), never per press.
GUI_FORMS_API void lay_out_touch_targets(const SemanticSnapshot& snapshot, std::vector<TouchTargetRegion>& regions);
// Appends a named_action finding for each node with an action and no name.
GUI_FORMS_API void check_named_actions(const SemanticSnapshot& snapshot,
                                       std::vector<WindowGuidelineFinding>& findings);

// What one region of a raster gives the contrast check: the most frequent
// colour of the light group and of the dark group and their ratio.
// `judged` is false when the region has no pixels or one group is empty (a
// single colour: nothing to read against).
struct GUI_FORMS_API TextContrastReading final {
    bool judged{};
    Color light{};
    Color dark{};
    double ratio{1.0};
    std::size_t pixels{};
};

// Reads `capture` (premultiplied BGRA, opaque where the window's
// backplane is) inside `bounds`, in window units, clipped to the capture.
// `scratch` is the caller's storage for the region's pixels, reused.
[[nodiscard]] GUI_FORMS_API TextContrastReading read_text_contrast(const WindowCapture& capture, Rect bounds,
                                                                   std::vector<std::uint32_t>& scratch);
// Reads `capture` inside `bounds` as read_text_contrast does, with the
// text's colours given: the ground is the region's most frequent pixel
// that is not an opaque run's colour; each of `runs` at least a tenth
// opaque (26 of 255: fainter is no text to be read) is composited over it,
// and the reading is the pair with the lowest ratio (`dark` and `light`
// the darker and the lighter of the two). Not judged when the region has
// no pixel, no ground or no such run.
[[nodiscard]] GUI_FORMS_API TextContrastReading read_painted_text_contrast(const WindowCapture& capture, Rect bounds,
                                                                           std::span<const Color> runs,
                                                                           std::vector<std::uint32_t>& scratch);
// The ratio text of `size` (window units, as seen) and `weight` needs: 3
// for large text (at least 18, or at least 14 at weight 700 or more), else
// 4.5.
[[nodiscard]] GUI_FORMS_API double required_text_contrast(double size, std::uint16_t weight) noexcept;

// Appends a text_contrast finding for each node of `snapshot` that shows
// text whose reading in `capture`, inside the node's text region, is below
// its required ratio (read_painted_text_contrast with its runs' colours
// where the paint list gives them, read_text_contrast elsewhere). The
// capture must show the window as it stands, in its own scheme and
// contrast, which its paint lists were drawn in. A node's font is its
// control's (Control::layout_font; a virtual child's, its nearest
// control's), at the node's effective scale. The text regions come from
// the window's visual inspection snapshot
// (SurfaceRoot::visual_inspection_snapshot), which brings layout to its
// read barrier and never forces painting; the check writes nothing else,
// and a control's layout_font override is the only control code it runs.
GUI_FORMS_API void check_text_contrast(Window& window, const SemanticSnapshot& snapshot,
                                       const WindowCapture& capture, std::vector<WindowGuidelineFinding>& findings);

// All four over `window` as it stands: its snapshot, and a capture of it
// for the contrast check. Fills `findings`, replacing what it held. False
// when the window gives no capture (no framebuffer painter: a headless
// window), after the other three checks ran.
[[nodiscard]] GUI_FORMS_API bool audit_window_guidelines(Window& window,
                                                         std::vector<WindowGuidelineFinding>& findings);

// One line per finding: the check, the role, the node's stable ID (or
// "#r<runtime>"), its bounds and the detail.
[[nodiscard]] GUI_FORMS_API std::string window_guideline_finding_text(const WindowGuidelineFinding& finding);

} // namespace gui_forms

#pragma once

// What part painting reaches of the surface root while it records a
// control's chunk (structure refactor stage C, 2.7): the cover report, the
// control being recorded, the surface's scale and the light-plane rasters
// kept in the presenter's slot of each control's record. The surface root
// implements it and its segment's header holds it
// (tracker::Segment::presenting_services), so that part painting (the
// theme area) and the engine call it without naming the root.
//
// It is in the engine area, not the tracker's: the theme area, which calls
// it, ranks below the tracker, and the engine is unranked.
//
// Threads: the root's thread only. Every function is called while the root
// records (the specification pass or a presenting recording) or paints.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <string_view>

namespace gui_forms {
class Control;
class Painter;
struct PartItemIdentity;
namespace engine_light {
class LightPlaneRaster;
} // namespace engine_light
} // namespace gui_forms

namespace gui_forms::detail {

class GUI_FORMS_API PresentingServices {
public:
    PresentingServices(const PresentingServices&) = delete;
    PresentingServices& operator=(const PresentingServices&) = delete;
    PresentingServices(PresentingServices&&) = delete;
    PresentingServices& operator=(PresentingServices&&) = delete;

    // `control` reports an opaque face drawn with `painter` over `local` (its
    // coordinates): a cover of the recording when `control` is the one being
    // recorded with `painter`; for a control whose theme declares it clear,
    // nothing but a warning, once per control (kept in its presenter's slot).
    virtual void presenting_report_cover(const Control& control, const Painter& painter, Rect local) noexcept = 0;
    // The control whose chunk is being recorded or specified, or null.
    [[nodiscard]] virtual const Control* presenting_recording_control() const noexcept = 0;
    // Device pixels per logical unit of the surface.
    [[nodiscard]] virtual double presenting_scale() const noexcept = 0;
    // The light-plane composite kept for `control`'s part named `part` (its
    // anatomy key; empty for an unkeyed part) in the presenter's slot of its
    // record, made on first use and released when the control leaves the
    // surface. Null for a control the root does not index. The pointer is
    // valid for the paint call it is asked in.
    [[nodiscard]] virtual engine_light::LightPlaneRaster* presenting_light_raster(const Control& control,
                                                                                  std::string_view part) = 0;
    // An item scope opens on `painter` (stage C, 2.9; PartItemScope): when
    // `painter` is the root's specifying recorder, a piece for `identity`
    // at `row` (the painter's coordinates) is opened and true answered,
    // unless the row could be kept (`keepable` set, nothing opened: the
    // routine decides with keep). False, `keepable` false, on any other
    // painter.
    [[nodiscard]] virtual bool presenting_open_item_piece(const Painter& painter, const PartItemIdentity& identity,
                                                          Rect row, bool& keepable) = 0;
    // The routine keeps the keepable row: its piece is appended at its new
    // origin and true answered; false when nothing is keepable or something
    // was specified inside the scope already.
    [[nodiscard]] virtual bool presenting_keep_item_piece(const Painter& painter) noexcept = 0;
    // The scope closes: the piece it opened, or the keepable row it held.
    virtual void presenting_close_item_piece(const Painter& painter) noexcept = 0;

protected:
    PresentingServices() noexcept = default;
    ~PresentingServices() = default;
};

} // namespace gui_forms::detail

#pragma once
// The draw trace (SurfaceRoot::set_draw_trace): per presented frame, the
// damage the window handed its host split by source, what the host asked
// the platform to invalidate, and what the platform drew. One shape on
// every host; a host that cannot report a part declares so
// (DrawTraceHostReport) and the part reads as n/a. Off by default, and
// then nothing is recorded or allocated: a host's notes are one pointer
// test. The MCP inspect tool turns it on and reads it (section "draw").

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui_forms {

// The frames an enabled trace keeps when no number is given, and the most
// it keeps at all; older frames are dropped first.
inline constexpr std::size_t default_draw_trace_frames = 64U;
inline constexpr std::size_t maximum_draw_trace_frames = 1024U;
// The most rectangles one frame keeps in each list; more are counted in
// DrawTraceFrame::rectangles_dropped.
inline constexpr std::size_t maximum_draw_trace_rectangles = 64U;

// What the attached host reports to the trace (declared once it attaches,
// SurfaceRoot::declare_draw_trace_host). `host` is a static name ("macos",
// "windows", "x11", "headless"); a window no host declared reads
// "unreported" with every part n/a.
struct GUI_FORMS_API DrawTraceHostReport final {
    const char* host{"unreported"};
    // The host notes each rectangle it asks the platform to invalidate.
    bool invalidations{false};
    // The host notes each draw: the platform's paint callback or its own
    // present.
    bool draws{false};
    // Each draw carries the platform's rectangles, not only their bounds.
    bool draw_rectangles{false};
    // Each draw carries its duration.
    bool draw_durations{false};

    friend bool operator==(const DrawTraceHostReport& left, const DrawTraceHostReport& right) noexcept {
        return left.host == right.host && left.invalidations == right.invalidations &&
               left.draws == right.draws && left.draw_rectangles == right.draw_rectangles &&
               left.draw_durations == right.draw_durations;
    }
};

// Who started a draw.
enum class DrawTraceDrawKind : std::uint8_t {
    // The platform's paint callback (macOS drawRect:, Windows WM_PAINT).
    platform_paint = 0,
    // The host's own present with no paint callback (an X11 image put, a
    // Windows band blit).
    host_present = 1,
    // The platform reported an area to draw again (an X11 Expose).
    platform_expose = 2,
};

// One draw, in window logical units, origin top left.
struct GUI_FORMS_API DrawTraceDraw final {
    DrawTraceDrawKind kind{DrawTraceDrawKind::platform_paint};
    FrameTime started{};
    // The area the draw covered (macOS drawRect:'s dirty rectangle, Windows'
    // update rectangle, the bounds of a present's rectangles).
    Rect bounds{};
    // The platform's rectangles within it (getRectsBeingDrawn:count:, the
    // Windows update region, a present's rectangles); empty when the host
    // reports none (DrawTraceHostReport::draw_rectangles).
    std::vector<Rect> rectangles{};
    // 0 when the host reports none (DrawTraceHostReport::draw_durations).
    std::uint64_t duration_nanoseconds{};
    // The draw put pixels on the screen. A present of the band's strips
    // alone has no paint receipt (notify_presented), so it marks its
    // frame presented through this.
    bool presented{false};
};

// One frame: the notes from the first damage the window handed out after
// the previous frame was drawn or presented, up to the next such damage.
struct GUI_FORMS_API DrawTraceFrame final {
    // Numbered from 1 since the trace was turned on.
    std::uint64_t sequence{};
    // The first note's time.
    FrameTime opened{};
    // The damage take_damage handed the host, by plane: the overlay plane,
    // and the backplane and control planes together as content.
    std::vector<Rect> overlay{};
    std::vector<Rect> content{};
    // The strips take_band_presentation handed the host.
    std::vector<Rect> band{};
    // What the host asked the platform to invalidate (after aligning it to
    // device pixels), when the host reports it.
    std::vector<Rect> invalidated{};
    std::vector<DrawTraceDraw> draws{};
    // The frame reached the screen: the host reported its paint presented
    // (notify_presented), or a draw of it presented
    // (DrawTraceDraw::presented).
    bool presented{false};
    // Rectangles past maximum_draw_trace_rectangles in any list, and draws
    // past it.
    std::size_t rectangles_dropped{};
};

} // namespace gui_forms

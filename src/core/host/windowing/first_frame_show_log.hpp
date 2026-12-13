#pragma once

// The first-frame show's log (gui_forms/host/windowing/first_frame_show.hpp):
// one line on standard error when a window's first frame was slow (shown
// with the frame forced at the ceiling, a diagnostic) or failed (shown
// without a frame, an error). Ordinary first shows log nothing.

#include "gui_forms/host/windowing/first_frame_show.hpp"

#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>

namespace gui_forms::detail {

// Logs `step` (a show the gate returned) for `host` ("linux", "macos").
inline void log_first_frame_show(const char* host, const FirstFrameShowStep& step,
                                 const FirstFrameShowSnapshot& snapshot) noexcept {
    if (!step.show) {
        return;
    }
    const std::int64_t waited =
        static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(snapshot.last_wait).count());
    if (step.cause == FirstFrameShowCause::forced_frame) {
        static_cast<void>(std::fprintf(stderr, "gui-forms-host=first-frame-slow|host:%s|waited-ms:%" PRId64 "\n", host,
                                       waited));
    } else if (step.cause == FirstFrameShowCause::deadline) {
        static_cast<void>(std::fprintf(stderr,
                                       "gui-forms-host=first-frame-failed|host:%s|waited-ms:%" PRId64 "|error:the forced "
                                       "first paint presented nothing; shown without a frame\n",
                                       host, waited));
    } else {
        return;
    }
    static_cast<void>(std::fflush(stderr));
}

} // namespace gui_forms::detail

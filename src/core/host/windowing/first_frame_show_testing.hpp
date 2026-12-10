#pragma once

// Test-only access to FirstFrameShowGate (gui_forms/host/windowing/
// first_frame_show.hpp). No program can turn the first-frame gate off; a
// host test that exercises the host's show-at-once path (a window mapped or
// ordered front in the same turn as its show request) sets it here.

#include "gui_forms/host/windowing/first_frame_show.hpp"

namespace gui_forms::detail {

struct FirstFrameShowGateTesting final {
    // Every later first request of `gate` shows at once (immediate).
    static void show_at_once(FirstFrameShowGate& gate) noexcept { gate.at_once_for_testing_ = true; }
};

} // namespace gui_forms::detail

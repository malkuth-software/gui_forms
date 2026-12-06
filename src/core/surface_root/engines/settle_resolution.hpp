#pragma once

// The resolve pass a read's settle runs (settle-time resolutions): after
// SurfaceRoot::settle_for_read settles the marks, the resolutions of what
// is marked are written as a frame's resolve engine writes them, so that
// the read finds them. The pass belongs to the frame sequence
// (src/core/window/frame/frame_sequence.cpp), above the surface root; the
// window area installs it here when it first makes a frame sequence, and
// the surface root calls it through this pointer. None installed (no
// frame sequence made yet in the process): the settle runs no resolve
// pass, and a read before the root's first frame resolves fresh.
//
// Process-wide; installing is idempotent and atomic, calling is the root's
// thread's.

namespace gui_forms {
class SurfaceRoot;
} // namespace gui_forms

namespace gui_forms::detail {

using SettleResolution = void (*)(SurfaceRoot& root);

void install_settle_resolution(SettleResolution pass) noexcept;
[[nodiscard]] SettleResolution settle_resolution() noexcept;

} // namespace gui_forms::detail

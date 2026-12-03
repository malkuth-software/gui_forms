#pragma once

// The process's style epoch: a count of the style changes made to controls
// outside any surface, which no segment's style generation counts. It is
// advanced on every Dirty::paint mark and every change of a control's
// parent; the resolver keeps a detached control's memo under it
// (src/core/resolver/kept_resolutions.hpp).
//
// Owner: the process (one relaxed atomic in control.cpp, never destroyed:
// rule 1, process termination releases none of our state). Writers: every
// control, on any thread; controls on different threads share it, hence
// atomic. Never zero, so a memo made under 0 is always stale.

#include <cstdint>

namespace gui_forms::detail {

[[nodiscard]] std::uint64_t style_epoch() noexcept;
void advance_style_epoch() noexcept;

} // namespace gui_forms::detail

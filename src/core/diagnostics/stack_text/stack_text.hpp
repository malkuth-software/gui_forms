#pragma once

// The calling thread's stack as text, one frame a line, for diagnostics
// only (the dispose trace, control.cpp). Each platform defines it in
// src/surface/<platform>/diagnostics/; where the platform gives no stack,
// the text says so.

#include <string>

namespace gui_forms::detail {

[[nodiscard]] std::string current_stack_text();

} // namespace gui_forms::detail

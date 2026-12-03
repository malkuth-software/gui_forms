#pragma once

#include "../../../core/resources/fonts/bundled_font_set.hpp"

namespace gui_forms::host {

// The font set's sealed-page capability of each desktop platform, declared
// for the renderer, which opens the bundled fonts, and defined by the
// platform halves under src/surface (the browser's is
// src/host/web/fonts/sealed_pages_web.hpp).

// macOS and Linux (src/surface/posix/fonts/sealed_pages_posix.cpp): anonymous
// private mmap pages, made read-only with mprotect. A write to sealed pages
// raises SIGSEGV or SIGBUS.
[[nodiscard]] gui_forms::detail::SealedPageFunctions posix_sealed_pages() noexcept;

// Windows (src/surface/windows/fonts/sealed_pages_windows.cpp): committed
// VirtualAlloc pages, made read-only with VirtualProtect. A write to sealed
// pages raises an access violation.
[[nodiscard]] gui_forms::detail::SealedPageFunctions windows_sealed_pages() noexcept;

} // namespace gui_forms::host

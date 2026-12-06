#pragma once

// The Win32 host's start at Application::create (core/application/
// host_start.hpp): the UI thread's COM apartment, the process's DPI
// awareness and the host's window class, which the run then finds made.
// Their loader and COM work overlaps the program's data load on its
// worker. UI thread; neither throws.

namespace gui_forms::host {

// Makes what the run will find; idempotent.
void connect_windows_host() noexcept;

// Gives back connect's COM reference; idempotent.
void release_windows_host() noexcept;

} // namespace gui_forms::host

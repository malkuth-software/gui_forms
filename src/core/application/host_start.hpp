#pragma once

// The host's start at Application::create (owner, 2026-12-06, the launch
// study's win 3: work/launch-host-time/STUDY.md). The host's own start-up
// (macOS: the application object, its menu and a first window made ahead; Windows:
// COM, DPI awareness and the window class; Linux: the X display connection)
// waits mostly on other processes (the window server, the preference and
// launch services). Made at create, it overlaps the program's own start:
// the data the program loads on a worker meanwhile, and the core fonts'
// decode (core_font_start.hpp). What it makes is taken by the run that
// follows; nothing is shown before the run's first frame (paint first,
// then display).
//
// The application library installs the host's functions; without them (a
// program that links no host, tests) create connects nothing and the run
// does its whole start itself, as before.

namespace gui_forms::detail {

// The host's start and its undoing. `connect` makes what the run will take
// and is idempotent; `release` frees what no run took (a standby window,
// the display connection, the COM reference) and is idempotent too. Both
// run on the UI thread and never throw: a refusal leaves the run to start
// the host itself.
struct HostStart final {
    void (*connect)() noexcept{};
    void (*release)() noexcept{};
};

// Installs the functions connect_host and release_host call; an empty
// HostStart removes them. Any thread.
void install_host_start(HostStart start) noexcept;

// The installed connect, or nothing; whether one was installed. UI thread.
bool connect_host() noexcept;

// The installed release, or nothing. UI thread.
void release_host() noexcept;

} // namespace gui_forms::detail

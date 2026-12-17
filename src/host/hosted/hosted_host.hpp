#pragma once

// The hosted program host: a GUI.Forms program started by a frame program
// as one of its documents (hosted_program.hpp, docs/user/frame-programs.md)
// runs its windows on GUI.Forms' own window manager (src/host/surface) in
// its layered mode, and this host carries each window to the frame as a
// layer over the hosted channel (HostedClient). Application::run chooses it
// when the process's environment names the program role
// (hosted_program_requested), on every desktop platform, before the
// platform's own host: the program then opens no native window at all.
//
// Threads. The program's windows stay on one thread, the run's (the
// manager's); the client is used by one other thread only, the pump, which
// waits on the channel, turns the frame's messages into the manager's input
// records, and sends what the manager handed it (layers, frames, returned
// keys, close answers). The two meet in one mutex-guarded outbox and the
// manager's input queue; neither ever waits for the other. The frame's
// process holds the channel: no socket, no discovery entry, no command
// folder is made for the program, so it is reached only through its frame.

#include "../surface/manager/surface_host.hpp"
#include "gui_forms/platform/surface_host.hpp"

#include <cstdint>
#include <vector>

namespace gui_forms::host {

// Whether this process was started as a hosted program (the environment's
// GUI_FORMS_HOSTED_ROLE is "program" and names a hosted channel). Any
// thread; read once and kept.
[[nodiscard]] bool hosted_program_requested() noexcept;

// Runs the windows as a hosted program until the primary window closes or
// the frame ends the session: 0 after an ordinary close, 1 when the run
// failed, 2 when a window could not be opened, 4 when the channel the
// environment names could not be connected.
std::int32_t run_hosted_application(std::vector<SurfaceApplicationWindow> windows,
                                    SurfaceApplicationOptions application);

} // namespace gui_forms::host

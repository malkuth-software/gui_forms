#pragma once
// The X11 host's wait for work, whichever accessibility bridge it is built
// with: the default GLib main context (ATK's bridge and the desktop
// notifications run on it) and, where the host is built with STXlib's
// D-Bus client, the process's bus loop (LinuxDesktopBus: the portal, the
// accessibility status and the AT-SPI bridge). UI thread only.
namespace gui_forms::host::linux_detail {

// Runs what is ready, never waiting: up to 16 GLib sources, then the bus
// loop.
void accessibility_dispatch();
// One wait: wakes on the display connection, the host's wake descriptor
// (-1 for none), the GLib context's descriptors and the bus loop's, for at
// most `milliseconds` (negative: the context's own timeout, else until
// something is ready), then dispatches what is ready. True when something
// arrived or was dispatched, false when the time passed.
bool accessibility_wait(int display_fd, int wake_fd, int milliseconds);
// Runs the requests the bridge took from clients during the bus dispatch
// (actions, values, text selections, focus), outside it, so an action that
// opens a modal loop never runs inside the bus's own dispatch. Defined by
// the bridge: atspi_bridge.cpp runs them; the ATK bridge, whose requests
// run as they arrive, has none. Called by both functions above.
void accessibility_run_deferred();

} // namespace gui_forms::host::linux_detail

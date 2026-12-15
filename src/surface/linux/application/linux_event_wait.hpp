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
// something is ready), then dispatches what is ready.
void accessibility_wait(int display_fd, int wake_fd, int milliseconds);

} // namespace gui_forms::host::linux_detail

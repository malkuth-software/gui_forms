#pragma once
// The X11 host's D-Bus connections, through STXlib's own client
// (stxlib::dbus; no libdbus, GLib or GObject): the session bus, which
// carries the desktop portal's settings and the accessibility bus's status
// (desktop_bus_watch.hpp), and the accessibility bus, which the AT-SPI
// bridge publishes on (atspi_bridge.cpp, GUI_FORMS_LINUX_ACCESSIBILITY=atspi).
//
// One per process, on the UI thread: made by the first acquire, ended by the
// last release. Its io::Loop is served where the host waits (linux_event_wait:
// the loop's wait descriptor joins the display's and the wake pipe's), so
// every bus handler runs on the UI thread, as ATK's callbacks do on the GLib
// main context. Both buses are members, declared before the loop, so they
// outlive it (stxlib::dbus::Bus's lifetime rule): users close a bus, never
// destroy one.
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <stxlib/dbus_connection.hpp>
#include <stxlib/io.hpp>

#include <optional>

namespace gui_forms::host::linux_detail {

class LinuxDesktopBus final {
public:
    // The process's bus state, made on the first call: its loop, and the
    // session bus opened (connecting; calls are held until the bus names
    // us). Null when no loop can be made. Each acquire is matched by one
    // release.
    [[nodiscard]] static LinuxDesktopBus* acquire() noexcept;
    static void release() noexcept;
    // The state while some user holds it, else null.
    [[nodiscard]] static LinuxDesktopBus* current() noexcept;

    LinuxDesktopBus(const LinuxDesktopBus&) = delete;
    LinuxDesktopBus& operator=(const LinuxDesktopBus&) = delete;
    LinuxDesktopBus(LinuxDesktopBus&&) = delete;
    LinuxDesktopBus& operator=(LinuxDesktopBus&&) = delete;
    ~LinuxDesktopBus();

    // The descriptor that is readable while the loop has work (its epoll
    // descriptor), or -1 where the loop has none: it is then served at each
    // wake only.
    [[nodiscard]] int wait_descriptor() const noexcept;
    // Runs what the loop has ready, never waiting.
    void serve() noexcept;

    [[nodiscard]] stxlib::io::Loop& loop() noexcept { return *loop_; }
    [[nodiscard]] stxlib::dbus::Bus& session() noexcept { return session_; }
    // The accessibility bus (org.a11y.Bus's address); opened by its user.
    [[nodiscard]] stxlib::dbus::Bus& accessibility() noexcept { return accessibility_; }
    // Each send's bound, from the loop's lanes.
    [[nodiscard]] static std::size_t send_chunk() noexcept;

private:
    LinuxDesktopBus() noexcept = default;

    // Before the loop: both outlive it.
    stxlib::dbus::Bus session_{};
    stxlib::dbus::Bus accessibility_{};
    std::optional<stxlib::io::Loop> loop_{};
    int users_{0};
};

} // namespace gui_forms::host::linux_detail

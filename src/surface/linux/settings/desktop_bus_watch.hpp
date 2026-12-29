#pragma once
// The desktop's presentation settings and the accessibility status, read
// on the session bus and followed while the host runs (HANDOFF items 1
// and 2):
// - the XDG desktop portal's Settings (org.freedesktop.portal.Desktop at
//   /org/freedesktop/portal/desktop): ReadAll of org.freedesktop.appearance
//   at start, then SettingChanged. The keys contrast, color-scheme and
//   reduced-motion become CompositorState's high_contrast, dark_scheme and
//   reduced_motion (x11_compositor_state). Without a portal the values stay
//   as they are.
// - org.a11y.Status on org.a11y.Bus (/org/a11y/bus): GetAll at start, then
//   PropertiesChanged. IsEnabled or ScreenReaderEnabled true is
//   CompositorState::assistive_technology.
// The replies and signals arrive while the host serves the bus
// (linux_event_wait); the host asks take_changed after each serve and
// reports every window's compositor state again when it says so. UI
// thread only.
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../host/linux/settings/desktop_bus_parse.hpp"
#include "../services/linux_desktop_bus.hpp"

namespace gui_forms::host::linux_detail {

class DesktopBusWatch final : public gui_forms::LibraryAllocated {
public:
    // Asks at once; the calls wait in the connection until the bus names
    // us. The caller holds `bus` (LinuxDesktopBus::acquire) for the watch's
    // life.
    explicit DesktopBusWatch(LinuxDesktopBus& bus) noexcept;
    ~DesktopBusWatch();
    DesktopBusWatch(const DesktopBusWatch&) = delete;
    DesktopBusWatch& operator=(const DesktopBusWatch&) = delete;
    DesktopBusWatch(DesktopBusWatch&&) = delete;
    DesktopBusWatch& operator=(DesktopBusWatch&&) = delete;

    // Whether a value changed since the last call; clears the mark.
    [[nodiscard]] bool take_changed() noexcept;
    [[nodiscard]] const PortalAppearance& appearance() const noexcept { return appearance_; }
    [[nodiscard]] bool assistive_technology() const noexcept { return status_.active(); }
    // Whether both first reads (ReadAll, GetAll) have answered, or could
    // not be sent: what the values say is then all the bus has said.
    [[nodiscard]] bool answered() const noexcept { return portal_call_ == 0U && status_call_ == 0U; }

private:
    static void portal_read(void* context, const stxlib::dbus::Incoming& reply) noexcept;
    static void portal_changed(void* context, const stxlib::dbus::Incoming& signal) noexcept;
    static void status_read(void* context, const stxlib::dbus::Incoming& reply) noexcept;
    static void status_changed(void* context, const stxlib::dbus::Incoming& signal) noexcept;
    void take_appearance(const PortalAppearance& read) noexcept;
    void take_status(const AccessibilityStatus& read) noexcept;

    LinuxDesktopBus& bus_;
    PortalAppearance appearance_{};
    AccessibilityStatus status_{};
    stxlib::u32 portal_call_{0};
    stxlib::u32 status_call_{0};
    stxlib::u32 portal_watch_{0};
    stxlib::u32 status_watch_{0};
    bool changed_{false};
};

} // namespace gui_forms::host::linux_detail

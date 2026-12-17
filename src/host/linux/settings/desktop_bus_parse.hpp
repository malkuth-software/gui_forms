#pragma once
// What the X11 host reads from the session bus, parsed from message bodies
// (stxlib::dbus readers): the XDG desktop portal's appearance settings
// (org.freedesktop.portal.Settings, namespace org.freedesktop.appearance)
// and the accessibility bus's status (org.a11y.Status on org.a11y.Bus).
// Pure: no bus and no socket, so tests feed it recorded bodies on every
// platform. Each reader validates the whole body before it changes what it
// fills, and returns false (changing nothing) for a body of another shape.
#include <stxlib/dbus.hpp>

#include <optional>

namespace gui_forms::host::linux_detail {

// The appearance keys the host follows; each is empty until the portal
// names it. contrast: 1 is high contrast (0 none). color-scheme: 1 prefers
// dark (0 no preference, 2 prefers light: both light). reduced-motion: 1
// reduces motion (0 none; portal version 2 and later).
struct PortalAppearance final {
    std::optional<bool> high_contrast;
    std::optional<bool> dark_scheme;
    std::optional<bool> reduced_motion;
};

// Settings.ReadAll's reply, a{sa{sv}}: the namespace org.freedesktop.appearance
// and its keys. Keys of other namespaces, and unknown keys, are skipped.
[[nodiscard]] bool read_portal_settings(stxlib::dbus::Reader body, PortalAppearance& appearance) noexcept;

// Settings.SettingChanged, (ssv): one key of one namespace. A key the host
// does not follow is accepted and changes nothing.
[[nodiscard]] bool read_portal_setting_changed(stxlib::dbus::Reader body, PortalAppearance& appearance) noexcept;

// org.a11y.Status's two properties, each empty until the bus says.
struct AccessibilityStatus final {
    std::optional<bool> enabled;
    std::optional<bool> screen_reader_enabled;

    // An assistive technology is active when either property is true; unknown
    // counts as false (CompositorState::assistive_technology).
    [[nodiscard]] bool active() const noexcept {
        const bool result = enabled.value_or(false) || screen_reader_enabled.value_or(false);
        return result;
    }
};

// Properties.GetAll's reply for org.a11y.Status, (a{sv}).
[[nodiscard]] bool read_accessibility_status(stxlib::dbus::Reader body, AccessibilityStatus& status) noexcept;

// Properties.PropertiesChanged, (sa{sv}as); a change of another interface
// is accepted and changes nothing. An invalidated property becomes unknown.
[[nodiscard]] bool read_accessibility_status_changed(stxlib::dbus::Reader body,
                                                     AccessibilityStatus& status) noexcept;

} // namespace gui_forms::host::linux_detail

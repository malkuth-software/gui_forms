#pragma once
#include "../application/linux_event_wait.hpp"
#include "gui_forms/window.hpp"
#include <X11/Xlib.h>
#include <cstdint>
#include <memory>
#include <string>
#include "gui_forms/allocation/library_memory/library_memory.hpp"
namespace gui_forms::host::linux_detail {
// ATK/AT-SPI is a native accessibility service only; it owns no widgets,
// rendering, event routing, or document state. Two implementations, chosen
// by the build option GUI_FORMS_LINUX_ACCESSIBILITY: atk (default;
// linux_accessibility.cpp, ATK with GNOME's atk-bridge) and atspi
// (atspi_bridge.cpp, GUI.Forms' own AT-SPI bridge on STXlib's D-Bus
// client, no ATK, GLib or GObject).
//
// Execution context: every ATK entry point is called by the AT-SPI bridge
// from the default GLib main context, and every call of the atspi bridge
// arrives on the process's bus loop; the host runs both on the UI thread
// (accessibility_dispatch and accessibility_wait, linux_event_wait.hpp). The semantic tree
// has one owner, that thread; nothing here is called from another thread.
//
// Identity: each published object is keyed by the runtime identity of the
// control that publishes it and, for a virtual child, the child's stable
// identity. Runtime identities are never reused, so an object a client
// still holds after its control is disposed or replaced is marked defunct,
// released, and refused by Window::perform_semantic_action (interview GF017).
// One key event as AT-SPI clients hear it (the atspi bridge's
// DeviceEventController forwarding): the X keysym as XLookupString reads it,
// the X keycode, the X modifier state, the server time and the text the key
// types (empty for none).
struct AccessibleKey final {
    bool pressed{true};
    std::uint32_t keysym{};
    std::uint32_t keycode{};
    std::uint32_t modifiers{};
    std::uint32_t time{};
    std::string text;
    bool is_text{false};
};

class LinuxAccessibility final : public LibraryAllocated {
  public:
    LinuxAccessibility(Display* display, ::Window native, Window& model, const std::string& title);
    ~LinuxAccessibility();
    LinuxAccessibility(const LinuxAccessibility&) = delete;
    LinuxAccessibility& operator=(const LinuxAccessibility&) = delete;
    LinuxAccessibility(LinuxAccessibility&&) = delete;
    LinuxAccessibility& operator=(LinuxAccessibility&&) = delete;
    // Publishes the model's semantic tree when its generation changed, once
    // a client has asked for it (a frame's children, or an action): before
    // that no snapshot is built (APP_WINDOW_RULES_DESIGN K.1).
    void update();
    void set_title(const std::string& title);
    // The window's device scale: extents a client asks for are the logical
    // bounds times it, in X pixels. A scale that is not finite and positive
    // is ignored. Read at each query, so a change applies to the next one.
    void set_scale(double scale);
    // The window gained (true) or lost the keyboard focus: the frame's
    // active state and the atspi bridge's Event.Window Activate or
    // Deactivate. The ATK bridge publishes neither (its frame is no
    // AtkWindow) and ignores it.
    void set_active(bool active);
    // A key the window is about to receive, forwarded to AT-SPI's device
    // event listeners (the atspi bridge; the ATK bridge ignores it, as it
    // did before). Never holds the key: the window receives it whatever the
    // listeners answer.
    void forward_key(const AccessibleKey& key);
    // Marks every published object defunct and releases it; `model` is no
    // longer read. Called by the destructor; repeated calls do nothing.
    void detach();
    struct Impl;
  private:
    std::unique_ptr<Impl> impl_;
};
}

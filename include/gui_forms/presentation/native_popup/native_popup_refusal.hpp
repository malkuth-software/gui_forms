#pragma once

#include <cstdint>

namespace gui_forms {

// Why the native path did not open a popup window (NativePopupToken::
// refusal); the fallback then decides what opens.
enum class NativePopupRefusal : std::uint8_t {
    // The native path opened the popup window.
    none,
    // The window is not a ready window of a live application run.
    no_run,
    // The run's host does not open popup windows.
    unsupported,
    // The host refused this popup window (placement or creation failed).
    host_refused,
};

} // namespace gui_forms

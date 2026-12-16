#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/windowing/host_windowing.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/presentation/backdrop/backdrop_chain.hpp"
#include "gui_forms/presentation/native_popup/native_popup_refusal.hpp"

#include <cstdint>
#include <memory>

#include <stxlib/optional.hpp>

namespace gui_forms {

namespace detail {
class NativePopupRecord;
}

// Native popups: a popup is its own undecorated native
// window, owned by the window that opens it, with per-pixel alpha, so it
// may extend past its owner's edges. GUI.Forms paints its shadow inside
// that alpha surface. Overlays (menus, drop-downs and tooltips composited
// into their owner, SurfaceRoot::open_overlay) are a different mechanism and
// are unchanged. Modality stays with the caller: a dialog that wants a
// scrim keeps drawing it in its owner, and only the panel goes native.

// What happens when the run cannot open a native popup: no run (a window
// outside Application::run), a host without native popups, or a refusal.
enum class NativePopupFallback : std::uint8_t {
    // The content opens as an overlay in its owner instead.
    overlay,
    // Nothing opens; the token reports NativePopupSurface::none.
    refuse,
};

// Where an opened popup's content went.
enum class NativePopupSurface : std::uint8_t {
    none,
    native,
    overlay,
};

struct GUI_FORMS_API NativePopupOptions final {
    // Declared per popup; there is no global rule.
    HostPopupFocus focus{HostPopupFocus::passive};
    // The popup window's backdrop chain (Window::set_backdrop_chain): a blur
    // is the system material granted to the popup window, and GUI.Forms
    // paints only the tint. None by default.
    stxlib::Optional<BackdropChain> backdrop{};
    NativePopupFallback fallback{NativePopupFallback::overlay};
};

// How an owned dialog (TaskDialog, FontDialog) presents its panel. The
// modal layer that blocks the rest of the owner's window stays in that
// window either way.
enum class DialogSurface : std::uint8_t {
    // The panel is an overlay in the owner's window.
    overlay,
    // The panel opens in a native popup window owned by the owner's window
    // (Window::open_native_popup, taking focus); an overlay when the run
    // cannot open one.
    native_popup,
};

class Window;

// Keeps one popup open (Window::open_native_popup). Destroying or
// disconnecting the token closes the popup, as does the death of the
// control that opened it or the closing of its window by the host. UI
// thread only.
class GUI_FORMS_API NativePopupToken final {
public:
    NativePopupToken() noexcept = default;
    ~NativePopupToken();
    NativePopupToken(NativePopupToken&& other) noexcept;
    NativePopupToken& operator=(NativePopupToken&& other) noexcept;
    NativePopupToken(const NativePopupToken&) = delete;
    NativePopupToken& operator=(const NativePopupToken&) = delete;

    // Closes the popup: destroys its native window, or closes the overlay.
    void disconnect() noexcept;
    // Whether the popup is still open.
    [[nodiscard]] bool connected() const noexcept;
    // Raised once, on the UI thread, when the popup closes, whatever closed
    // it (this token, the opener's death, the host closing the window, or
    // for an overlay its owner leaving the window). Null for an empty token.
    // A subscriber that disconnects the token itself should unsubscribe
    // first if it does not want to hear its own close.
    [[nodiscard]] Event<>* closed_event() noexcept;
    [[nodiscard]] NativePopupSurface surface() const noexcept { return surface_; }
    // Why the native path did not open the popup; none when it did, and for
    // an empty token.
    [[nodiscard]] NativePopupRefusal refusal() const noexcept { return refusal_; }
    // The native popup's own window model while it is open; null for an
    // overlay or once it has closed.
    [[nodiscard]] Window* window() const noexcept;
    // Asks the host to give the native popup's client area `client_size`
    // (logical units, 1 to 32768 each way), keeping its centre where the
    // host reports its frame, else its origin. Acceptance means the request
    // was submitted; the model follows only through the host's resize, as
    // with ApplicationWindowHandle::request_client_size. False for an
    // overlay (its content is sized by the owner's layout), a closed popup,
    // a size out of range or a refusal. UI thread.
    [[nodiscard]] bool resize(Size client_size) const;
    // The native popup window's identity in the run; invalid for an overlay
    // or once it has closed.
    [[nodiscard]] HostWindowId id() const noexcept;

private:
    friend class Window;
    std::shared_ptr<detail::NativePopupRecord> native_{};
    OverlayToken overlay_{};
    NativePopupSurface surface_{NativePopupSurface::none};
    NativePopupRefusal refusal_{NativePopupRefusal::none};
};

} // namespace gui_forms

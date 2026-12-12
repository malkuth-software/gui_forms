// Warm Popup windows (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN Part S):
// Window's show_popup_window family and the standby that keeps them.

#include "popup_standby.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../surface_root/access/surface_application_access.hpp"
#include "../../surface_root/tool_tips/tool_tip_route.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>

namespace gui_forms {

namespace detail {

void PopupStandby::SlotClosed::operator()() const {
    (*standby).slot_closed(slot);
}

TransientWindow* PopupStandby::slot_window(const std::size_t slot) {
    PopupSlot& entry = slots_[slot];
    if (entry.window && (*entry.window).connected()) {
        return entry.window.get();
    }
    if (native_popup_refusal(SurfaceApplicationAccess::application_window(owner_), HostTransientKind::popup) != NativePopupRefusal::none) {
        return nullptr;
    }
    entry.closed.disconnect();
    entry.window.reset();
    TransientWindowOpening opening{};
    opening.owner = SurfaceApplicationAccess::application_window(owner_);
    opening.kind = HostTransientKind::popup;
    serial_ = serial_ + 1U;
    opening.serial = serial_;
    opening.key_bindings = owner_.key_bindings();
    opening.resources = owner_.resources();
    entry.window = TransientWindow::open(opening);
    if (!entry.window) {
        return nullptr;
    }
    entry.closed = (*entry.window).closed().subscribe(SlotClosed{this, slot});
    return entry.window.get();
}

bool PopupStandby::show(const std::size_t slot, const Control::Ptr& content, const Rect bounds) {
    if (slot >= slots_.size()) {
        return false;
    }
    const std::optional<Rect> desktop = desktop_placement(SurfaceApplicationAccess::application_window(owner_), bounds, monitors_);
    if (!desktop.has_value()) {
        return false;
    }
    TransientWindow* window = slot_window(slot);
    if (window == nullptr) {
        return false;
    }
    const bool shown = (*window).show(content, *desktop);
    return shown;
}

bool PopupStandby::prepare(const std::size_t slot) {
    if (slot >= slots_.size()) {
        return false;
    }
    const bool open = slot_window(slot) != nullptr;
    return open;
}

bool PopupStandby::move(const std::size_t slot, const Rect bounds) {
    if (slot >= slots_.size() || !slots_[slot].window) {
        return false;
    }
    const std::optional<Rect> desktop = desktop_placement(SurfaceApplicationAccess::application_window(owner_), bounds, monitors_);
    if (!desktop.has_value()) {
        return false;
    }
    const bool moved = (*slots_[slot].window).move(*desktop);
    return moved;
}

void PopupStandby::hide(const std::size_t slot) noexcept {
    if (slot >= slots_.size() || !slots_[slot].window) {
        return;
    }
    (*slots_[slot].window).hide();
}

stxlib::Optional<Rect> PopupStandby::client_bounds(const std::size_t slot) const {
    stxlib::Optional<Rect> bounds{};
    if (model(slot) == nullptr) {
        return bounds;
    }
    const std::optional<Rect> desktop = (*slots_[slot].window).desktop_frame();
    if (!desktop.has_value()) {
        return bounds;
    }
    const std::optional<Rect> placed = client_placement(SurfaceApplicationAccess::application_window(owner_), *desktop);
    if (placed.has_value()) {
        bounds = stxlib::Optional<Rect>::of(*placed);
    }
    return bounds;
}

Window* PopupStandby::model(const std::size_t slot) const noexcept {
    if (slot >= slots_.size() || !slots_[slot].window) {
        return nullptr;
    }
    const TransientWindow& window = *slots_[slot].window;
    if (!window.connected() || !window.shown()) {
        return nullptr;
    }
    Window* const model = window.model();
    return model;
}

stxlib::Optional<Rect> PopupStandby::work_area(const Point client_point) {
    const std::optional<Rect> found =
        client_work_area(SurfaceApplicationAccess::application_window(owner_), client_point, monitors_);
    stxlib::Optional<Rect> area{};
    if (found.has_value()) {
        area.set(*found);
    }
    return area;
}

bool PopupStandby::forward_key(const KeyEvent& event) {
    Window* const shown = model(forward_slot_);
    if (shown == nullptr || shown == &owner_) {
        return false;
    }
    const bool handled = (*shown).dispatch_key(event);
    return handled;
}

bool PopupStandby::forward_text(const TextInputEvent& event) {
    Window* const shown = model(forward_slot_);
    if (shown == nullptr || shown == &owner_) {
        return false;
    }
    const bool handled = (*shown).dispatch_text(event);
    return handled;
}

void PopupStandby::slot_closed(const std::size_t slot) {
    PopupSlot& entry = slots_[slot];
    const bool was_shown = entry.window && (*entry.window).shown();
    // The window object stays until the next show replaces it: this runs
    // inside its closed() emission.
    if (was_shown) {
        gui_forms::detail::call_out_last(closed_, slot);
    }
}

} // namespace detail

bool Window::popup_windows_available() const {
    const bool available =
        detail::native_popup_refusal(owned_application_window(), HostTransientKind::popup) == NativePopupRefusal::none;
    return available;
}

bool Window::popup_windows_translucent() const {
    const bool translucent = detail::native_popup_translucent(owned_application_window(), *this);
    return translucent;
}

detail::PopupStandby& Window::popup_standby() {
    if (!popup_standby_) {
        popup_standby_ = gui_forms::detail::make_library_shared<detail::PopupStandby>(*this);
    }
    return *popup_standby_;
}

bool Window::show_popup_window(const std::size_t slot, const Control::Ptr& content, const Rect bounds) {
    require_root_thread("popup window");
    if (slot >= maximum_popup_windows) {
        throw std::out_of_range("GUI.Forms popup window slot is out of range");
    }
    const bool shown = popup_standby().show(slot, content, bounds);
    return shown;
}

bool Window::prepare_popup_window(const std::size_t slot) {
    require_root_thread("popup window");
    if (slot >= maximum_popup_windows) {
        throw std::out_of_range("GUI.Forms popup window slot is out of range");
    }
    const bool prepared = popup_standby().prepare(slot);
    return prepared;
}

bool Window::move_popup_window(const std::size_t slot, const Rect bounds) {
    require_root_thread("popup window");
    if (!popup_standby_) {
        return false;
    }
    const bool moved = (*popup_standby_).move(slot, bounds);
    return moved;
}

void Window::hide_popup_window(const std::size_t slot) noexcept {
    if (popup_standby_) {
        (*popup_standby_).hide(slot);
    }
}

Window* Window::popup_window_model(const std::size_t slot) const noexcept {
    if (!popup_standby_) {
        return nullptr;
    }
    Window* const model = (*popup_standby_).model(slot);
    return model;
}

ShownPopupWindow Window::shown_popup_window(const std::size_t index) const {
    ShownPopupWindow shown{};
    if (index < maximum_popup_windows) {
        if (!popup_standby_) {
            return shown;
        }
        Window* const model = (*popup_standby_).model(index);
        const stxlib::Optional<Rect> bounds = (*popup_standby_).client_bounds(index);
        const Rect* const placed = bounds.value();
        if (model == nullptr || placed == nullptr) {
            return shown;
        }
        shown.model = model;
        shown.bounds = *placed;
        return shown;
    }
    if (index == maximum_popup_windows && owned_tool_tips()) {
        const detail::ShownSplash splash = (*owned_tool_tips()).shown_splash();
        shown.model = splash.model;
        shown.bounds = splash.bounds;
    }
    return shown;
}

void Window::forward_input_to_popup_window(const stxlib::Optional<std::size_t> slot) {
    require_root_thread("popup window");
    const std::size_t* const index = slot.value();
    if (index == nullptr) {
        owned_popup_input_forward() = nullptr;
        return;
    }
    if (*index >= maximum_popup_windows) {
        throw std::out_of_range("GUI.Forms popup window slot is out of range");
    }
    detail::PopupStandby& standby = popup_standby();
    standby.forward_slot(*index);
    owned_popup_input_forward() = &standby;
}

stxlib::Optional<Rect> Window::popup_work_area(const Point client_point) {
    require_root_thread("popup window");
    const stxlib::Optional<Rect> area = popup_standby().work_area(client_point);
    return area;
}

Event<std::size_t>& Window::popup_window_closed() {
    Event<std::size_t>& closed = popup_standby().closed();
    return closed;
}

} // namespace gui_forms

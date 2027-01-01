// The object windows.create makes. See abi_window_handle.hpp.

#include "abi_window_handle.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <memory>
#include <utility>
#include <vector>

namespace gui_forms::abi1 {

WindowHandle::WindowHandle(std::unique_ptr<Window> window, Control::Ptr root) noexcept
    : owned_(std::move(window)), root_(std::move(root)) {
    if (owned_ != nullptr) {
        window_ = (*owned_).window_ref();
    }
}

std::unique_ptr<Window> WindowHandle::take_for_run() noexcept {
    std::unique_ptr<Window> taken = std::move(owned_);
    return taken;
}

void WindowHandle::end_run() noexcept {
    window_.reset();
    // The run ends on the UI thread; a disposal that fails (wrong thread, no
    // memory) is a defect, reported and stopped at the gate.
    if (is_alive()) {
        Component& handle = *this;
        detail::call_failing_fast("abi.window_handle.end_run", &Component::dispose, handle);
    }
}

void WindowHandle::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    if (window_.get() != nullptr) {
        Window::append_interactions(interactions);
    }
}

void WindowHandle::on_dispose() noexcept {
    // During a run the window is Application::run's; the run ends it.
    if (owned_ != nullptr) {
        window_.reset();
        owned_.reset();
    }
    Component::on_dispose();
}

} // namespace gui_forms::abi1

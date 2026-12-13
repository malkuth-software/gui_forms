#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <memory>

// The call-out's caller (call_out.hpp): what it names, and whether it
// survived.

namespace gui_forms::detail {

namespace {

[[nodiscard]] std::shared_ptr<const ComponentLifetime> cell_of(const std::shared_ptr<ComponentLifetime>& cell) {
    const std::shared_ptr<const ComponentLifetime> shared = cell;
    return shared;
}

} // namespace

CallOutCaller CallOutCaller::of(const Component& component) {
    if (component.lifetime_cell_ == nullptr) {
        component.lifetime_cell_ = make_library_shared<ComponentLifetime>(ComponentLifetime{&component});
    }
    CallOutCaller caller{};
    caller.component_ = cell_of(component.lifetime_cell_);
    return caller;
}

CallOutCaller CallOutCaller::of_window(const std::shared_ptr<WindowLifetime>& lifetime,
                                       const Window* const presenting) noexcept {
    CallOutCaller caller{};
    caller.window_ = lifetime;
    caller.presenting_ = presenting;
    caller.names_window_ = true;
    return caller;
}

CallOutCaller CallOutCaller::with(const Component& component) const {
    CallOutCaller caller = *this;
    const CallOutCaller other = of(component);
    if (caller.component_ == nullptr) {
        caller.component_ = other.component_;
    } else {
        caller.second_ = other.component_;
    }
    return caller;
}

bool CallOutCaller::survived() const noexcept {
    if (component_ != nullptr && (*component_).component == nullptr) {
        return false;
    }
    if (second_ != nullptr && (*second_).component == nullptr) {
        return false;
    }
    // A window's lifetime names it until its destructor; a root presented
    // otherwise (a sub-surface) is named by none, and its lifetime outlives
    // nothing the call-out can tell apart, so only the window is checked.
    if (names_window_ && (window_ == nullptr || (*window_).window != presenting_)) {
        return false;
    }
    return true;
}

} // namespace gui_forms::detail

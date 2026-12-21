// GuestSurface (gui_forms/guest/guest_surface.hpp): the portable half of a
// guest. It owns the guest's Window until the first attach, when the native
// host (guest_host.hpp) takes it with the native child; it holds the
// module's share (GuestModuleUse) for its whole life, so that the last
// guest releases what the module keeps.
//
// Exceptions (STXC-EXC): the constructors' std::invalid_argument for a null
// form or root and std::bad_alloc when the state cannot be allocated are
// the declared edge; attach, detach and pump answer with statuses.
//
// A parent lost while attached (GuestOptions::parent_lost): the native host
// has detached its child itself and tells the state (parent_went), which
// marks the guest detached before it tells the embedder.

#include "gui_forms/guest/guest_surface.hpp"

#include "guest_host.hpp"
#include "../../core/surface_root/access/surface_host_access.hpp"

#include <stxlib/threads.hpp>

#include <new>
#include <stdexcept>
#include <utility>

namespace gui_forms {

GuestLoop::~GuestLoop() {}

namespace detail {

struct GuestSurfaceState final {
    GuestSurfaceState() noexcept {}
    GuestSurfaceState(const GuestSurfaceState&) = delete;
    GuestSurfaceState& operator=(const GuestSurfaceState&) = delete;

    // First, so that it is destroyed last: after the native host, and with it
    // the window, are gone.
    GuestModuleUse module{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    GuestOptions options{};
    Size size{};
    // The guest's window, always; owned by `model` until the first attach,
    // then by `host`.
    Window* window{};
    std::unique_ptr<Window> model{};
    std::unique_ptr<GuestHost> host{};
    bool attached{};
    bool lost{};
};

} // namespace detail

namespace {

// GuestHost::parent_lost's sink: the state's guest is detached now.
void parent_went(void* const context) noexcept {
    detail::GuestSurfaceState& state = *static_cast<detail::GuestSurfaceState*>(context);
    if (!state.attached) {
        return;
    }
    state.attached = false;
    state.options.parent_lost();
}

std::unique_ptr<Window> window_for_root(std::shared_ptr<Control> root, const Size size) {
    if (!root) {
        throw std::invalid_argument("GUI.Forms GuestSurface requires a root control");
    }
    std::unique_ptr<Window> made = std::make_unique<Window>(std::move(root), size);
    return made;
}

} // namespace

GuestSurface::GuestSurface(std::unique_ptr<Window> form, const Size size) {
    if (!form) {
        throw std::invalid_argument("GUI.Forms GuestSurface requires a form");
    }
    stxlib::OperationResult<stxlib::Unique<detail::GuestSurfaceState>> made =
        stxlib::Unique<detail::GuestSurfaceState>::make();
    if (made.failed()) {
        throw std::bad_alloc();
    }
    state_ = std::move(made).take_value();
    detail::GuestSurfaceState& state = *state_;
    state.size = size;
    state.window = form.get();
    // Tab past the last stop goes back to the embedder (guest_surface.hpp,
    // "Keyboard and focus"), as a sub-surface's does.
    detail::SurfaceHostAccess::set_focus_wraps(*form, false);
    state.model = std::move(form);
}

GuestSurface::GuestSurface(std::shared_ptr<Control> root, const Size size)
    : GuestSurface(window_for_root(std::move(root), size), size) {}

GuestSurface::~GuestSurface() {
    if (!state_) {
        return;
    }
    detach();
    detail::GuestSurfaceState& state = *state_;
    // The native host first (its child, timers and sources, and the window
    // it owns), then a window never attached; the module's share last, with
    // the state.
    state.host.reset();
    state.model.reset();
    state.window = nullptr;
}

GuestAttachStatus GuestSurface::attach(GuestParent parent, GuestOptions options) {
    if (!state_) {
        return GuestAttachStatus::host_refused;
    }
    detail::GuestSurfaceState& state = *state_;
    if (stxlib::current_thread() != state.thread) {
        return GuestAttachStatus::wrong_thread;
    }
    if (state.lost) {
        return GuestAttachStatus::surface_lost;
    }
    if (state.attached) {
        return GuestAttachStatus::already_attached;
    }
    if (!state.host) {
        state.options = std::move(options);
        // The embedder's theme, when it chose one; else the form's own. The
        // environment never chooses (gui_forms/detail/environment.hpp).
        if (state.options.theme) {
            (*state.window).set_theme_override(state.options.theme);
        }
        detail::GuestHostMade made = detail::make_guest_host(state.model, parent, state.options, state.size);
        if (made.host) {
            state.host = std::move(made.host);
            (*state.host).report_parent_loss_to(GuestLoopCall{&parent_went, &state});
        }
        if (made.status != GuestAttachStatus::attached || !state.host) {
            // Refused after the host took the window: the window lives on in
            // it, never shown again.
            state.lost = !state.model;
            return made.status == GuestAttachStatus::attached ? GuestAttachStatus::host_refused : made.status;
        }
        state.attached = true;
        return GuestAttachStatus::attached;
    }
    const GuestAttachStatus status = (*state.host).reattach(parent);
    if (status == GuestAttachStatus::surface_lost) {
        state.lost = true;
    }
    state.attached = status == GuestAttachStatus::attached;
    return status;
}

void GuestSurface::detach() noexcept {
    if (!state_) {
        return;
    }
    detail::GuestSurfaceState& state = *state_;
    if (!state.attached || !state.host) {
        return;
    }
    state.attached = false;
    (*state.host).detach();
}

bool GuestSurface::attached() const noexcept {
    const bool result = state_ && (*state_).attached;
    return result;
}

void GuestSurface::set_size(const Size size) {
    if (!state_) {
        return;
    }
    detail::GuestSurfaceState& state = *state_;
    state.size = size;
    if (state.host) {
        (*state.host).set_size(size);
    }
}

HostServiceStatus GuestSurface::request_size(const Size size) {
    HostServiceStatus status;
    if (!state_ || !(*state_).options.size_request) {
        status.error = HostServiceError::unsupported;
        return status;
    }
    if (!(*state_).options.size_request(size)) {
        status.error = HostServiceError::unsupported;
    }
    return status;
}

GuestPump GuestSurface::pump() {
    if (!state_ || !(*state_).attached || !(*state_).host) {
        return GuestPump{};
    }
    const GuestPump result = (*(*state_).host).pump();
    return result;
}

Window& GuestSurface::window() noexcept {
    return *(*state_).window;
}

} // namespace gui_forms

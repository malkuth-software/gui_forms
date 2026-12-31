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
//
// A guest destroyed inside one of its own turns (a handler of its form, or
// GuestOptions::parent_lost, that destroys the GuestSurface): every native
// callback is a turn (the fail-fast gates, core/failure/fail_fast.hpp), and
// so is each call of the embedder's into the guest. The destructor detaches
// at once and gives the state to the thread's open turn; the outermost
// turn's end destroys it (finish_state), so the dispatch on the stack
// returns into a live host, window and session, and the module's last share
// (GuestModuleUse, in the state) is let go after every frame of the guest
// has returned. With no turn open the state goes at once.

#include "gui_forms/guest/guest_surface.hpp"

#include "guest_host.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "../../core/surface_root/access/surface_host_access.hpp"

#include <stxlib/threads.hpp>

#include <cstdint>
#include <new>
#include <type_traits>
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
    // While retired (destroyed inside a turn): the state owns itself, and
    // the thread's retired list goes on to `retired_next`.
    stxlib::Unique<GuestSurfaceState> retired_self{};
    GuestSurfaceState* retired_next{};
};

namespace {

// This thread's open turns and the states retired under them. Plain data,
// as a thread_local must be (trivially destructible).
struct GuestTurns final {
    std::uint32_t depth{};
    bool finishing{};
    GuestSurfaceState* retired{};
};
static_assert(std::is_trivially_destructible_v<GuestTurns>);
constinit thread_local GuestTurns guest_turns{};

// The state's end, in the order its members need: the native host first
// (its child, timers and sources, and the window it owns), then a window
// never attached; the module's share last, with the state itself.
void end_state(GuestSurfaceState& state) noexcept {
    state.host.reset();
    state.model.reset();
    state.window = nullptr;
}

} // namespace

void open_guest_turn() noexcept {
    guest_turns.depth = guest_turns.depth + 1U;
}

void close_guest_turn() noexcept {
    guest_turns.depth = guest_turns.depth - 1U;
    // A turn a state's end opens (its window's close runs gates) ends inside
    // the loop below, which goes on with whatever it retired.
    if (guest_turns.depth != 0U || guest_turns.finishing) {
        return;
    }
    guest_turns.finishing = true;
    while (guest_turns.retired != nullptr) {
        GuestSurfaceState& state = *guest_turns.retired;
        guest_turns.retired = state.retired_next;
        state.retired_next = nullptr;
        end_state(state);
        stxlib::Unique<GuestSurfaceState> owned = std::move(state.retired_self);
        owned.reset();
    }
    guest_turns.finishing = false;
}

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
    // Nothing of the guest reports to the embedder after this.
    if (state.host) {
        (*state.host).report_parent_loss_to(GuestLoopCall{});
    }
    if (detail::guest_turns.depth != 0U) {
        // Inside a turn: the outermost turn's end destroys it. What is the
        // embedder's (its loop, its callbacks' contexts) may go with the
        // GuestSurface, so nothing of it is used from here.
        if (state.host) {
            (*state.host).retire();
        }
        // (size_request is kept: it may be the call running now.)
        state.options.loop = nullptr;
        state.options.parent_lost = GuestLoopCall{};
        state.retired_next = detail::guest_turns.retired;
        detail::guest_turns.retired = &state;
        state.retired_self = std::move(state_);
        return;
    }
    detail::end_state(state);
}

GuestAttachStatus GuestSurface::attach(GuestParent parent, GuestOptions options) {
    if (!state_) {
        return GuestAttachStatus::host_refused;
    }
    // A turn: the first attach runs the guest's first turn (its handlers).
    const detail::GuestTurnScope turn{};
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
    const detail::GuestTurnScope turn{};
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
    const detail::GuestTurnScope turn{};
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
    const detail::GuestTurnScope turn{};
    const GuestPump result = (*(*state_).host).pump();
    return result;
}

Window& GuestSurface::window() noexcept {
    return *(*state_).window;
}

} // namespace gui_forms

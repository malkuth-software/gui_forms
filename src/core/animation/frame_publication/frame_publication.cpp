#include "gui_forms/animation/frame_publication/frame_publication.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/window/window.hpp"

#include "../../surface_root/access/surface_lifetime_access.hpp"
#include "../../surface_root/access/surface_schedule_access.hpp"

#include <memory>
#include <stdexcept>
#include <utility>

namespace gui_forms {

// The handle's state. The window's frame request observes it, so a
// destroyed handle's frame is skipped; a grant in progress holds it.
struct PublicationHandle::State final {
    explicit State(PublicationMode mode) noexcept : gate(mode) {}

    PublicationGate gate;
    std::weak_ptr<Control> owner;
    // Held through a shared pointer so a grant that rebinds the handle does
    // not destroy the target it is running in.
    std::shared_ptr<const Grant> grant;
    // The window the open need is bound to, observed through its lifetime
    // record (a destroyed window's record expires); empty with no need.
    std::weak_ptr<detail::WindowLifetime> window;
    // The one opportunity requested from that window, at its next display
    // frame; disconnected at rest and after each grant.
    FrameRequestToken request;
    // The owner was hidden when an opportunity was due: its next paint
    // (note_painted) offers it.
    bool waiting_for_paint{};
};

// The window's frame callback: observes the state.
struct PublicationHandle::FrameCallback final {
    std::weak_ptr<State> state;
    void operator()(FrameTime frame_time) const {
        const std::shared_ptr<State> live = state.lock();
        if (live) {
            PublicationHandle::on_frame(live, frame_time);
        }
    }
};

PublicationHandle::PublicationHandle() noexcept = default;

PublicationHandle::~PublicationHandle() {
    revoke();
}

void PublicationHandle::bind(Control& owner, PublicationMode mode, Grant grant) {
    if (!grant) {
        throw std::invalid_argument("GUI.Forms PublicationHandle needs a grant target");
    }
    const std::shared_ptr<State> made = gui_forms::detail::make_library_shared<State>(mode);
    State& state = *made;
    state.owner = owner.shared_from_this();
    state.grant = gui_forms::detail::make_library_shared<const Grant>(std::move(grant));
    revoke();
    state_ = made;
}

bool PublicationHandle::bound() const noexcept {
    const bool result = state_ != nullptr;
    return result;
}

Window* PublicationHandle::bound_window(State& state) {
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.gate.revoke();
        state.request.disconnect();
        state.window.reset();
        state.waiting_for_paint = false;
        return nullptr;
    }
    Window* const window = (*owner).attached_window();
    const std::shared_ptr<detail::WindowLifetime> recorded = state.window.lock();
    if (window == nullptr || !recorded || !detail::SurfaceLifetimeAccess::is_lifetime_of(*window, recorded)) {
        // The need was opened in a window the owner has left, or that is
        // gone: nothing granted there may be released here.
        state.gate.revoke();
        state.request.disconnect();
        state.window.reset();
        state.waiting_for_paint = false;
        return nullptr;
    }
    return window;
}

bool PublicationHandle::need() {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // No motion in a high-integrity build (cmake/HighIntegrity.cmake): no
    // frame is ever requested, so no need is held.
    return false;
#else
    if (!state_) {
        return false;
    }
    State& state = *state_;
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!owner || !(*owner).is_alive()) {
        state.gate.revoke();
        state.request.disconnect();
        state.window.reset();
        return false;
    }
    Window* const window = (*owner).attached_window();
    if (window == nullptr) {
        state.gate.revoke();
        state.request.disconnect();
        state.window.reset();
        return false;
    }
    const std::shared_ptr<detail::WindowLifetime> recorded = state.window.lock();
    if (!recorded || !detail::SurfaceLifetimeAccess::is_lifetime_of(*window, recorded)) {
        // A first need, or the owner moved: bind to this window. Whatever
        // was outstanding in another one ends.
        state.gate.revoke();
        state.request.disconnect();
        state.waiting_for_paint = false;
        state.window = detail::SurfaceLifetimeAccess::observe(*window);
    }
    state.gate.need();
    offer(state_);
    return true;
#endif
}

void PublicationHandle::withdraw() noexcept {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.gate.withdraw();
    state.request.disconnect();
    state.waiting_for_paint = false;
}

bool PublicationHandle::release(PublicationTicket ticket) {
    if (!state_) {
        return false;
    }
    const std::shared_ptr<State> held = state_;
    const bool released = (*held).gate.release(ticket);
    if (released) {
        offer(held);
    }
    return released;
}

void PublicationHandle::note_painted(PublicationTicket seen) {
    if (!state_) {
        return;
    }
    const std::shared_ptr<State> held = state_;
    State& state = *held;
    if (seen && state.gate.release(seen)) {
        state.waiting_for_paint = false;
        offer(held);
        return;
    }
    if (state.waiting_for_paint) {
        state.waiting_for_paint = false;
        offer(held);
    }
}

void PublicationHandle::revoke() noexcept {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.gate.revoke();
    state.request.disconnect();
    state.window.reset();
    state.waiting_for_paint = false;
}

bool PublicationHandle::needed() const noexcept {
    const bool result = state_ && (*state_).gate.needed();
    return result;
}

PublicationTicket PublicationHandle::outstanding() const noexcept {
    const PublicationTicket result = state_ ? (*state_).gate.outstanding() : PublicationTicket{};
    return result;
}

bool PublicationHandle::scheduled() const noexcept {
    const bool result = state_ && (*state_).request.connected();
    return result;
}

std::uint64_t PublicationHandle::grants() const noexcept {
    const std::uint64_t result = state_ ? (*state_).gate.grants() : 0U;
    return result;
}

// Requests one opportunity at the bound window's next display frame when
// the gate wants one and none is requested. A hidden owner waits for its
// next paint instead of holding a wake.
void PublicationHandle::offer(const std::shared_ptr<State>& shared) {
    State& state = *shared;
    if (!state.gate.wants_opportunity() || state.request.connected()) {
        return;
    }
    Window* const window = bound_window(state);
    if (window == nullptr) {
        return;
    }
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!(*owner).effectively_visible()) {
        state.waiting_for_paint = true;
        return;
    }
    state.waiting_for_paint = false;
    // Every refresh until granted (a frame already granted is skipped);
    // disconnected at the grant, so one need costs one opportunity.
    state.request = detail::SurfaceScheduleAccess::schedule_animation_frames(*window, *owner, FrameInterval::zero(),
                                                                             FrameCallback{shared});
}

// The window can take a frame shown at `frame_time`: grant it when the gate
// allows, then hand it to the producer. Nothing of the handle is touched
// after the grant target, which may revoke, rebind or destroy it.
void PublicationHandle::on_frame(const std::shared_ptr<State>& shared, FrameTime frame_time) {
    State& state = *shared;
    if (bound_window(state) == nullptr) {
        return;
    }
    const std::shared_ptr<Control> owner = state.owner.lock();
    if (!(*owner).effectively_visible()) {
        state.request.disconnect();
        state.waiting_for_paint = true;
        return;
    }
    const PublicationTicket ticket = state.gate.grant(frame_time);
    if (!ticket) {
        // At rest (no need, or a grant still outstanding): no further wake.
        // A frame already granted keeps the request for the next one.
        if (!state.gate.wants_opportunity()) {
            state.request.disconnect();
        }
        return;
    }
    state.request.disconnect();
    const std::shared_ptr<const Grant> grant = state.grant;
    const PublicationGrant given{ticket, frame_time};
    detail::call_out_held_gated("frame_publication.grant", *grant, given);
}

} // namespace gui_forms

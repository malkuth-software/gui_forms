#pragma once

// GUI.Forms preview availability on a control's window: the host side of
// PublicationGate for UI-thread producers (a control's preview, a canvas, a
// floating shape). The producer opens a need; the window grants one
// opportunity at a display frame it can take; the producer applies its
// newest content in the grant and the control's next paint releases it.
// Neither side demands: need() schedules at most one opportunity and calls
// nothing back, and the window grants only while a need is open. At rest
// nothing is scheduled. A live surface's producer uses LiveSurfacePacer,
// the same gate on the presenter's reports.
//
// Lifetime: the handle observes its owner control and binds each need to
// the window the owner is in when it opens. A grant is issued only while
// the owner is alive, shown and still in that window; a handle that
// outlives its control, or whose control left the window or whose window
// is gone, is never granted, and its outstanding ticket ends. Destroying
// the handle cancels everything; no grant runs after it.
//
// The grant receives a ticket and a display time, no borrowed content:
// whatever the producer publishes in it travels by the producer's own
// retained route (invalidation, a live surface's write lease).

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/publication_gate/publication_gate.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>

namespace gui_forms {

class Control;

// One opportunity, as a grant target receives it: its ticket, to release
// when the content was taken or the producer declines, and the display time
// of the frame it is for.
struct GUI_FORMS_API PublicationGrant final {
    PublicationTicket ticket{};
    FrameTime frame_time{};
};

// The untyped handle. UI thread only.
class GUI_FORMS_API PublicationHandle final {
public:
    using Grant = std::function<void(PublicationGrant)>;

    PublicationHandle() noexcept;
    ~PublicationHandle();
    PublicationHandle(const PublicationHandle&) = delete;
    PublicationHandle& operator=(const PublicationHandle&) = delete;
    PublicationHandle(PublicationHandle&&) = delete;
    PublicationHandle& operator=(PublicationHandle&&) = delete;

    // Binds the handle to `owner` (observed, never kept alive) with its
    // mode and grant target, revoking an earlier binding. An empty `grant`
    // throws std::invalid_argument and leaves the handle as it was. Call it
    // once the owner is managed (make_control), not from its constructor.
    void bind(Control& owner, PublicationMode mode, Grant grant);
    [[nodiscard]] bool bound() const noexcept;

    // Opens the need. True when a host may grant it: the owner is alive and
    // in a window (shown or not: a hidden owner's need waits for its next
    // paint). False, and no need held, for an unbound handle, an owner that
    // is gone or in no window, and a build without motion
    // (GUI_FORMS_HIGH_INTEGRITY); the producer then applies its content
    // directly. Never calls the grant target.
    [[nodiscard]] bool need();
    // Closes the need; an outstanding grant stays until released.
    void withdraw() noexcept;
    // The granted content was taken, or the producer declines the grant.
    // False for any ticket but the outstanding one. An open need is offered
    // the next frame.
    bool release(PublicationTicket ticket);
    // The owner painted. `seen` is the ticket outstanding when the paint
    // began (outstanding() then), so a paint that started before a grant
    // cannot release it. Resumes a need held while the owner was hidden.
    void note_painted(PublicationTicket seen);
    // Ends the need and the outstanding grant (detach, a terminal event).
    void revoke() noexcept;

    [[nodiscard]] bool needed() const noexcept;
    [[nodiscard]] PublicationTicket outstanding() const noexcept;
    // An opportunity is requested from the window.
    [[nodiscard]] bool scheduled() const noexcept;
    // Grants issued since the last bind.
    [[nodiscard]] std::uint64_t grants() const noexcept;

private:
    struct State;
    struct FrameCallback;
    static void offer(const std::shared_ptr<State>& state);
    static void on_frame(const std::shared_ptr<State>& state, FrameTime frame_time);
    // The owner alive and in the window the need is bound to; else the
    // state is revoked. Returns the window, or null.
    [[nodiscard]] static Window* bound_window(State& state);

    std::shared_ptr<State> state_;
};

// The typed form for a control's preview: the newest Value waits behind at
// most one outstanding grant, replacing the one before it, and the grant
// hands it to Owner's apply member. Value is a self-contained snapshot
// (trivially copyable, not a pointer): no borrow crosses the grant. Keep
// the member in its Owner (a Control), call note_painted from on_paint and
// cancel on detach and before applying a terminal event (press, release,
// placement) directly. Ordered events (ink samples, key presses) keep
// their ordinary route.
template <class Owner, class Value>
class FramePublication final {
    static_assert(std::is_trivially_copyable_v<Value>);
    static_assert(std::is_nothrow_copy_constructible_v<Value>);
    static_assert(!std::is_pointer_v<Value>, "a publication carries a snapshot, never a borrow");

public:
    struct Grant final {
        Value value;
        PublicationTicket ticket;
    };
    using Apply = void (Owner::*)(Grant, FrameTime);

    FramePublication(Owner& owner, Apply apply, PublicationMode mode = PublicationMode::retained)
        : owner_(owner), apply_(apply), mode_(mode) {
        if (apply_ == nullptr) {
            throw std::invalid_argument("GUI.Forms FramePublication needs an apply member");
        }
    }
    // The handle's own destructor revokes an outstanding grant.
    ~FramePublication() = default;
    FramePublication(const FramePublication&) = delete;
    FramePublication& operator=(const FramePublication&) = delete;
    FramePublication(FramePublication&&) = delete;
    FramePublication& operator=(FramePublication&&) = delete;

    // Offers `value`, replacing a waiting one. False when no host can grant
    // it (PublicationHandle::need); the value is dropped and the caller
    // applies it directly.
    [[nodiscard]] bool submit(const Value& value) {
        if (!handle_.bound()) {
            handle_.bind(owner_, mode_, PublicationHandle::Grant(Deliver{this}));
        }
        waiting_.emplace(value);
        const bool held = handle_.need();
        if (!held) {
            waiting_.reset();
        }
        return held;
    }

    [[nodiscard]] PublicationTicket outstanding() const noexcept { return handle_.outstanding(); }
    [[nodiscard]] bool pending() const noexcept { return waiting_.has_value(); }
    [[nodiscard]] std::uint64_t grants() const noexcept { return handle_.grants(); }

    void note_painted(PublicationTicket seen) { handle_.note_painted(seen); }
    void release(PublicationTicket ticket) { static_cast<void>(handle_.release(ticket)); }
    void cancel() noexcept {
        waiting_.reset();
        handle_.revoke();
    }

private:
    // The grant target: takes the waiting value and hands it to the owner.
    // Nothing of the publication is touched after the owner's apply, which
    // may cancel or destroy it.
    struct Deliver final {
        FramePublication* publication;
        void operator()(PublicationGrant grant) const {
            FramePublication& self = *publication;
            if (!self.waiting_) {
                static_cast<void>(self.handle_.release(grant.ticket));
                return;
            }
            const Grant delivered{*self.waiting_, grant.ticket};
            self.waiting_.reset();
            Owner& owner = self.owner_;
            const Apply apply = self.apply_;
            (owner.*apply)(delivered, grant.frame_time);
        }
    };

    Owner& owner_;
    Apply apply_;
    PublicationMode mode_;
    std::optional<Value> waiting_{};
    PublicationHandle handle_{};
};

} // namespace gui_forms

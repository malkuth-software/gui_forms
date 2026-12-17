// The window's side of its input state (APP_WINDOW_RULES_DESIGN C.2, the
// owner's mouse-event rule of 2026-11-08): making it, the hover wake and
// MouseHover, context-menu requests and the snapshot. The pointer and key
// dispatch paths that feed it, and the other WinForms mouse events, are in
// window.cpp.

#include "gui_forms/window.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "interaction_state.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../scheduler/request/scheduled_frame_request.hpp"

#include <chrono>
#include <memory>

namespace gui_forms {

// The hover wake's target: the window whose pending hover is due.
struct SurfaceRoot::InteractionHoverWake final {
    SurfaceRoot* root{};

    void operator()(FrameTime now) const { (*root).interaction_hover_due(now); }
};

FrameRequestToken SurfaceRoot::request_one_shot_wake(FrameTime deadline, std::function<void(FrameTime)> callback) {
    compact_frame_requests();
    if (frame_requests_.size() >= maximum_scheduled_frame_requests) {
        // Every caller is the window's own housekeeping, reached from input
        // and frame-poll dispatch, so a full schedule fails soft, as
        // arm_engine_idle does (A-gf-core-17-F3): an empty token, counted;
        // the requester finds it unconnected and asks again at its next
        // event. An application's own frame requests keep their throw.
        metrics_.record_internal_wake_refused();
        return FrameRequestToken{};
    }
    // A one-shot: the requester disconnects the request when it wakes, so
    // the interval is never reached.
    std::shared_ptr<detail::ScheduledFrameRequest> request = gui_forms::detail::make_library_shared<detail::ScheduledFrameRequest>(
        deadline, std::chrono::duration_cast<FrameInterval>(std::chrono::hours(1)), std::move(callback));
    frame_requests_.push_back(request);
    metrics_.record_frame_request();
    return FrameRequestToken(request);
}

FrameRequestToken SurfaceRoot::request_ambient_wake(FrameTime deadline, std::function<void(FrameTime)> callback) {
    FrameRequestToken token = request_one_shot_wake(deadline, std::move(callback));
    // The request is the newest in the schedule when one was made.
    if (token.connected() && !frame_requests_.empty()) {
        (*frame_requests_.back()).ambient = true;
    }
    return token;
}

detail::InteractionState& SurfaceRoot::interaction_state() {
    if (!interaction_) {
        interaction_ = std::make_unique<detail::InteractionState>();
    }
    return *interaction_;
}

FrameTime SurfaceRoot::input_now() const noexcept {
    if (input_time_source_ != nullptr) {
        return (*input_time_source_).now();
    }
    return FrameClock::now();
}

void SurfaceRoot::sync_hover_wake() {
    // A wake only where MouseHover has a listener: the control's mouse
    // events, made by their first subscription (a mouse_hover rule
    // subscribes too), so resting over a control nobody listens to arms
    // nothing.
    bool listened = false;
    if (interaction_ && (*interaction_).hover_pending()) {
        const Control::Ptr control = (*interaction_).hover_control();
        listened = control && detail::ControlTreeAccess::mouse_events_(*control);
    }
    const bool wanted = listened && !presentation_settings().pointer.native_hover;
    if (!wanted) {
        hover_wake_.disconnect();
        return;
    }
    // The deadline moves later while the pointer wanders; a wake armed for
    // an earlier deadline finds the hover not yet due and re-arms then, so
    // a move allocates no new wake.
    if (hover_wake_.connected()) {
        return;
    }
    hover_wake_ = request_one_shot_wake((*interaction_).hover_deadline(), InteractionHoverWake{this});
}

void SurfaceRoot::interaction_hover_due(FrameTime now) {
    hover_wake_.disconnect();
    if (!interaction_) {
        return;
    }
    const Control::Ptr control = (*interaction_).take_hover(now, false);
    // Not yet due (an earlier poll): wake again at the deadline.
    sync_hover_wake();
    raise_mouse_hover(control);
}

void SurfaceRoot::raise_mouse_hover(const Control::Ptr& control) {
    if (!control || !eligible(control) || !detail::ControlTreeAccess::mouse_events_(*control)) {
        return;
    }
    metrics_.record_callback_emitted();
    detail::call_out_last_to(&detail::ControlTreeAccess::on_mouse_hover, *control);
}

void SurfaceRoot::dispatch_host_hover(Point position) {
    require_root_thread("hover dispatch");
    static_cast<void>(position);
    if (!interaction_) {
        return;
    }
    const Control::Ptr control = (*interaction_).take_hover(input_now(), true);
    raise_mouse_hover(control);
}

bool SurfaceRoot::dispatch_context_request(ContextRequestOrigin origin, Point position) {
    require_root_thread("context request dispatch");
    metrics_.record_input();
    const bool keyboard = origin == ContextRequestOrigin::keyboard;
    Control::Ptr target = keyboard ? focused_.lock() : captured_.lock();
    if (!target && !keyboard) {
        target = hit_test(position);
    }
    if (!target || !eligible(target)) {
        return false;
    }
    // A keyboard request has no pointer position: it carries the focused
    // control's origin.
    const Rect target_bounds = (*target).absolute_bounds();
    ContextMenuRequest request{};
    request.origin = origin;
    request.window_position = keyboard ? Point{target_bounds.x, target_bounds.y} : position;
    // From the target outward, until a control handles it. A handler may
    // close and destroy this window: the route ends there (handled, since
    // nothing of the window may answer).
    const detail::CallOutCaller caller = call_out_caller();
    const std::vector<Control::Ptr> route = route_to(target);
    for (ControlList::const_reverse_iterator iterator = route.rbegin(); iterator != route.rend(); ++iterator) {
        const Control::Ptr& control = *iterator;
        if (!eligible(control)) {
            continue;
        }
        const Rect bounds = (*control).absolute_bounds();
        request.location = Point{request.window_position.x - bounds.x, request.window_position.y - bounds.y};
        metrics_.record_callback_emitted();
        if (!detail::call_out_to(caller, &Control::on_context_menu_requested, *control, request) || request.handled) {
            return true;
        }
        if (detail::ControlTreeAccess::mouse_events_(*control) &&
            !detail::call_out(caller, (*detail::ControlTreeAccess::mouse_events_(*control)).context_menu_requested,
                              request)) {
            return true;
        }
        if (request.handled) {
            return true;
        }
    }
    return false;
}

InteractionSnapshot SurfaceRoot::interaction_snapshot() const {
    InteractionSnapshot snapshot{};
    if (interaction_) {
        (*interaction_).fill_snapshot(snapshot);
    }
    snapshot.hover_pending = snapshot.hover_pending && hover_wake_.connected();
    const Control::Ptr focused = focused_.lock();
    const Control::Ptr captured = captured_.lock();
    const Control::Ptr pressed = pressed_.lock();
    const Control::Ptr hovered = hovered_.lock();
    snapshot.focused = focused ? (*focused).runtime_id() : RuntimeId{};
    snapshot.captured = captured ? (*captured).runtime_id() : RuntimeId{};
    snapshot.pressed = pressed ? (*pressed).runtime_id() : RuntimeId{};
    snapshot.hovered = hovered ? (*hovered).runtime_id() : RuntimeId{};
    return snapshot;
}

} // namespace gui_forms

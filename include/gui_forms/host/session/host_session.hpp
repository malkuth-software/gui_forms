#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <cstdint>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {

class Window;
struct PointerCaptureChange;

// Experimental 0.x host seam. It normalizes host events into the retained
// Window without admitting any platform type into the portable API.
//
// The session observes its window and does not own it (house style 4: the
// fallback when an owner disappears). It keeps a WindowRef, so a window
// destroyed before its session is seen as gone, never read: the session
// then ends without it. dispatch refuses every later event with
// after_shutdown, and shutdown (and so the destructor) does none of the
// window's teardown, which the window's own destructor has done.
// ic: gui_forms::HostSession: generated from include/gui_forms/host/session/host_session.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. States: constructed (initial), attached,
// ic: close_authorized, closed, shutdown. Observed by snapshot(): constructed phase == HostLifecyclePhase::constructed,
// ic: attached phase == HostLifecyclePhase::attached, close_authorized phase == HostLifecyclePhase::close_authorized,
// ic: closed phase == HostLifecyclePhase::closed, shutdown phase == HostLifecyclePhase::shutdown. Thread: ui, unless a
// ic: call says otherwise.
class GUI_FORMS_API HostSession final : public LibraryAllocated {
public:
    // ic: Returns a borrow of window, valid until the window is destroyed: the session then ends without it.
    HostSession(Window& window,
                HostCapabilities capabilities,
                HostServices* services = nullptr);
    ~HostSession();
    HostSession(const HostSession&) = delete;
    HostSession& operator=(const HostSession&) = delete;
    HostSession(HostSession&&) = delete;
    HostSession& operator=(HostSession&&) = delete;

    // ic: Admitted in constructed, attached, close_authorized, closed. In shutdown: returns
    // ic: HostDispatchError::after_shutdown, unchanged. Requires sequence != 0, else returns
    // ic: HostDispatchError::sequence_zero, unchanged. Requires sequence > last_sequence, else returns
    // ic: HostDispatchError::non_monotonic_sequence, unchanged. Requires (phase != phase_constructed or attach != 0 or
    // ic: shutdown != 0) and (phase != phase_attached or attach == 0) and (phase != phase_close_authorized or closed !=
    // ic: 0 or shutdown != 0 or passive_terminal != 0) and (phase != phase_closed or shutdown != 0), else returns
    // ic: HostDispatchError::invalid_lifecycle, unchanged. Requires finite(width) and finite(height) and width >= 0 and
    // ic: height >= 0, else returns HostDispatchError::invalid_geometry, unchanged. Requires finite(scale) and scale >
    // ic: 0, else returns HostDispatchError::invalid_geometry, unchanged. When several refusals apply:
    // ic: dispatch_sequence, then dispatch_order, then the state refusal, then dispatch_lifecycle, then dispatch_size,
    // ic: then dispatch_scale. Fails wrong_thread (off the thread that constructed the session
    // ic: (HostDispatchError::wrong_thread)), unchanged; invalid_payload (a payload its own rules refuse: invalid UTF-8
    // ic: text, input settings out of range, a stale compositor report), unchanged; memory_refused (the delivery's
    // ic: memory was refused: the event is dropped and the window's caches yield), unchanged.
    [[nodiscard]] HostDispatchResult dispatch(HostEvent event);
    // A model's input (notes:planning/studies/MCP_AUTOMATION_STUDY.md,
    // section 8.1): the automation core builds a pointer, key, text, hover
    // or context request event as a host would and delivers it through this
    // same session, so the model's input and the user's go through one door
    // in the order they arrive. It takes no sequence number (the host's own
    // sequence stays the host's, so no later host event is refused as out
    // of order) and is never held by the user input gate that
    // model.directed and suspend_input install; a modal window over this
    // one suppresses it exactly as it suppresses the user's input. Any
    // other payload is refused as invalid_payload; the other refusals are
    // dispatch's (wrong_thread, after_shutdown, the lifecycle, invalid
    // UTF-8 text, an invalid pointer report). Counted in the snapshot's
    // model_input_events. UI thread.
    [[nodiscard]] HostDispatchResult dispatch_model_input(HostEventPayload payload,
                                                          std::uint64_t timestamp_nanoseconds);
    // ic: Admitted in any state; then shutdown.
    void shutdown() noexcept;

    [[nodiscard]] Event<HostCloseRequest&>& closing() noexcept {
        return closing_;
    }
    [[nodiscard]] Event<const HostEvent&, const HostDispatchResult&>&
    observed() noexcept {
        return observed_;
    }
    // ic: Returns HostSessionSnapshot, owned by the caller.
    [[nodiscard]] HostSessionSnapshot snapshot() const;

private:
    // Where an event came from: the host adapter (the user) or the
    // automation core (a model).
    enum class InputOrigin : std::uint8_t { user, model };
    // The checks after the sequence and lifecycle (geometry, payloads,
    // modal and user input suppression), then delivery; shared by dispatch
    // and dispatch_model_input.
    HostDispatchResult admit(HostEvent& event, InputOrigin origin);
    // admit, with a refusal recovered in place: a std::bad_alloc from the
    // checks or the delivery (noted by the refusing gate, or thrown before
    // it) drops the event, yields the window's caches and answers
    // HostDispatchError::memory_refused.
    HostDispatchResult admit_refusing(HostEvent& event, InputOrigin origin);
    // Delivers an accepted event; dispatch calls it through the refusing
    // fail-fast boundary (call_refusing_fast).
    void deliver(HostEvent& event, HostDispatchResult& result);
    void observe_pointer_capture(const PointerCaptureChange& change);
    void observe_modal_transition(const HostModalTransition& transition);
    // The host reported a changed locale (HostServices::host_locale_changed):
    // the window passes it to its application resources.
    void observe_host_locale(const HostLocale& locale);
    // Ends the session after its window was destroyed: the snapshot is
    // marked shut down and the observations dropped; no window is touched.
    void end_without_window() noexcept;
    // Writes the snapshot's phase and, while the window is alive, the
    // window's (Window::host_lifecycle_phase), so the two never disagree.
    void set_phase(HostLifecyclePhase phase) noexcept;

    struct DispatchVisitor final {
        HostSession* session{};
        // The session's window, alive for this delivery (deliver checks it).
        Window* window{};
        HostDispatchResult* result{};
        HostEvent* event{};

        template <typename Payload>
        void operator()(Payload& payload) const;
    };

    // The window observed, not owned: get() is null once it is destroyed.
    WindowRef window_;
    HostServices* services_{};
    ThreadId ui_thread_;
    HostSessionSnapshot snapshot_;
    Event<HostCloseRequest&> closing_;
    Event<const HostEvent&, const HostDispatchResult&> observed_;
    SubscriptionToken capture_observation_;
    SubscriptionToken modal_observation_;
    SubscriptionToken locale_observation_;
};

} // namespace gui_forms

#pragma once

// Which HostSession serves a window, and the gate that holds a user's input
// back while a model holds the interface (notes:planning/studies/
// MCP_AUTOMATION_STUDY.md, sections 8.2 and 8.3).
//
// The automation core injects a model's input through the window's own
// session (HostSession::dispatch_model_input), the same door the host's
// events use, so it must find that session from the window. A window holds
// no pointer to its session (the session observes the window, never the
// reverse), so this directory keeps the pairs instead: a session notes
// itself when it binds a window and forgets itself when it shuts down.
//
// Thread: every entry is read and written on the window's own UI thread, but
// a program may run windows on several UI threads (sub-surfaces have their
// own), so the table is guarded by one mutex. Nothing is called while it is
// held.
//
// The gate is one process-wide function and context, installed by the
// automation control while a model holds control (the owner's control
// model, 2026-11-24) and removed when the user has control again. Null: no
// user input is held. The session asks it for every user input event
// (pointer, key, text, drag, context request, hover, relative motion),
// saying whether the event is a press (a pointer button or a key going
// down); the gate answers on the asking thread, may only change its own
// state, and posts any further work (a held press offers the take-back
// dialog at the next turn) rather than doing it inside the dispatch.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gui_forms/host/types/host_types.hpp"
#include "model_dialogs.hpp"

namespace gui_forms {
class ApplicationWindowHandle;
class Control;
class HostSession;
class SurfaceRoot;
} // namespace gui_forms

namespace gui_forms::detail {

// Notes that `session` serves `window`, replacing an older entry for the
// window. Called by the HostSession constructor.
void note_window_session(const SurfaceRoot& window, HostSession& session);

// The model's pointer gesture in a window (MCP round 2): from a model's
// button press to its release, the user's idle pointer (a move, an enter
// or a leave with no button pressed) does not reach the window, so it can
// never feed the model's drag. Where the user's input is not held (an
// appearance review), a user's press or key down ends the gesture at once,
// and the gesture's later events are dropped until the model releases its
// button; while a model holds control the gate holds the user's input
// first, and the take-back dialog ends the gesture. HostSession's door asks
// these; UI thread of the window.
enum class GestureVerdict : std::uint8_t {
    deliver,
    drop,
    // The user's press or key ends the model's gesture; the user's event is
    // delivered after the window's drag and capture are released.
    cancel_model_gesture,
};
// The pointer identity every injected pointer event carries.
inline constexpr std::uint32_t model_pointer_id = 0x4D4F444CU;
[[nodiscard]] GestureVerdict admit_model_pointer(const SurfaceRoot& window, bool button_down, bool button_up,
                                                 bool button_held) noexcept;
[[nodiscard]] GestureVerdict admit_user_input(const SurfaceRoot& window, bool idle_pointer, bool press) noexcept;
// How many of the model's events the user's press has dropped in
// `window` so far (the automation compares it around an act).
[[nodiscard]] std::uint64_t model_events_dropped(const SurfaceRoot& window) noexcept;
// Whether `window` was opened by ApplicationWindows::show_modal and its
// modal loop still runs (round 2: a modal window is a dialog whatever its
// root's role, and whether or not the host reports the owner blocked).
// Kept with the window's session entry, so a destroyed window's flag goes
// with it. UI thread of the window.
// A window shown modally also keeps the model call on whose path it was
// shown (current_model_cause, M6), or 0: modal_cause.
void note_shown_modally(const SurfaceRoot& window, bool modal) noexcept;
[[nodiscard]] bool shown_modally(const SurfaceRoot& window) noexcept;
[[nodiscard]] std::uint64_t modal_cause(const SurfaceRoot& window) noexcept;
// The model call on whose path a focus scope over `root` began (an
// in-window dialog: a modal layer, a task dialog), recorded by
// SurfaceRoot::begin_focus_scope; 0 for a scope begun off the path, or
// none recorded. A dialog shown again is recorded again. The entries
// observe their roots weakly; at most maximum_focus_scope_causes are kept
// (the oldest go first). UI thread of the window.
inline constexpr std::size_t maximum_focus_scope_causes = 64U;
void note_focus_scope_cause(const std::shared_ptr<const Control>& root) noexcept;
[[nodiscard]] std::uint64_t focus_scope_cause(const Control& root) noexcept;
// Forgets `session`, wherever it is listed. Called as the session shuts
// down or is destroyed; a session not listed changes nothing.
void forget_window_session(const HostSession& session) noexcept;
// The session serving `window`, or null. A borrow for the current call on
// the window's UI thread: the session may shut down at the next callback.
[[nodiscard]] HostSession* window_session(const SurfaceRoot& window) noexcept;

// True when a user's input to `window` must be held back. Called on the
// window's UI thread for each user input event; `press` is true for a
// pointer button or key going down.
using UserInputGate = bool (*)(void* context, const SurfaceRoot& window, bool press) noexcept;

// Installs the gate (null removes it). The caller keeps `context` alive
// until it removes the gate; once this returns no call through the old gate
// is under way on this thread. UI thread of the automation's windows.
void install_user_input_gate(UserInputGate gate, void* context) noexcept;
// Removes the gate only when it was installed with `context`: an owner
// removing its own gate does not remove one another owner installed over
// it since (hunt r76 C45). Same thread rule as install_user_input_gate.
void remove_user_input_gate(void* context) noexcept;
[[nodiscard]] bool user_input_held(const SurfaceRoot& window, bool press) noexcept;

// The same rule for a native dialog the host runs itself (an NSAlert, a file
// panel): true when the user's input to it must be held back. `press` is
// true for a pointer button or key going down; the gate may then offer the
// user control back (the take-back dialog, which works over the native
// dialog). Called by the host's own modal loop, on the UI thread, between
// events. Installed beside the window gate by the same owner;
// remove_user_input_gate removes both.
using NativeInputGate = bool (*)(void* context, bool press) noexcept;
void install_native_input_gate(NativeInputGate gate, void* context) noexcept;
[[nodiscard]] bool native_input_held(bool press) noexcept;

// The window-ready hook: the automation joins each application window as it
// becomes ready (study 4.1: every window of a program launched with
// --mcp-shared or --mcp-fcfs is reachable), with its stable ID in the run and its handle (the
// presenter opens its popups owned by it). Called by
// attach_application_window on the window's UI thread, before the window's
// ready callback; the hook may not throw and returns promptly. One hook per
// process, installed by the automation's run (src/runtime/automation) for
// its lifetime; null removes it.
using WindowReadyHook = void (*)(void* context, SurfaceRoot& window, std::string_view stable_id,
                                 const ApplicationWindowHandle& handle) noexcept;
void install_window_ready_hook(WindowReadyHook hook, void* context) noexcept;
void notify_window_ready(SurfaceRoot& window, std::string_view stable_id,
                         const ApplicationWindowHandle& handle) noexcept;

// The route observer: the event-propagation trace that `inspect` shows a
// model (study 18, the inspection extensions). SurfaceRoot reports each
// pointer and key event its route delivered (dispatch_pointer after
// route_pointer, dispatch_key after route_key) while an observer is
// installed, which the automation core does for its lifetime (a program
// launched with --mcp-shared, --mcp-fcfs or --mcp-script); otherwise the report is one load of
// a null pointer. Called on the window's UI thread; the observer copies what
// it keeps and returns promptly.
enum class RouteKind : std::uint8_t {
    pointer,
    key,
};
struct RouteRecord final {
    RouteKind kind{RouteKind::pointer};
    // PointerAction or KeyAction, as its number.
    std::uint8_t action{};
    // PointerButton's number, or the key's PhysicalKey.
    std::uint32_t code{};
    double x{};
    double y{};
    // The control the event was routed to (pointer: the hit or captured
    // control; key: the focused control), by its stable ID and anatomy ID;
    // empty when none.
    std::string target_stable_id{};
    std::string target_control_id{};
    // Whether a control on the route handled it.
    bool handled{};
};
using RouteObserver = void (*)(void* context, const SurfaceRoot& window, const RouteRecord& record) noexcept;
void install_route_observer(RouteObserver observer, void* context) noexcept;
[[nodiscard]] bool route_observed() noexcept;
void notify_route(const SurfaceRoot& window, const RouteRecord& record) noexcept;

// The model's questions and virtual dialogs: model_dialogs.hpp.

} // namespace gui_forms::detail

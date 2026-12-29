#include "session_directory.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../surface_root/access/surface_lifetime_access.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <cstddef>
#include <atomic>
#include <cstdint>
#include <memory>
#include <stxlib/threads.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::detail {
namespace {

// An entry names its window by the window's lifetime record, never by its
// address (audit 2026-12-20 L02-005): a window destroyed without its
// session forgetting it leaves an expired record, which matches nothing, so
// a new window at the same address never inherits its gesture or modal
// flags. Expired entries are dropped as the table is walked.
struct WindowSessionEntry final {
    std::weak_ptr<WindowLifetime> window{};
    HostSession* session{};
    // The model's pointer gesture (admit_model_pointer).
    bool model_gesture{};
    bool model_gesture_cancelled{};
    std::uint64_t model_events_dropped{};
    // The window runs a modal loop (ApplicationWindows::show_modal), and
    // the model call whose path showed it (M6), or 0.
    bool shown_modally{};
    std::uint64_t modal_cause{};
};

struct FocusScopeCause final {
    std::weak_ptr<const Control> root{};
    std::uint64_t cause{};
};

// Records `cause` for `root`. Allocation failure is a defect, reported and
// ending the process at the caller's fail-fast gate (MEM52 deviation).
void record_focus_scope_cause(std::vector<FocusScopeCause>& scopes, const std::shared_ptr<const Control>& root,
                              const std::uint64_t cause) {
    scopes.push_back(FocusScopeCause{root, cause});
}

struct InputGateEntry final {
    UserInputGate gate{};
    void* context{};
};

struct NativeGateEntry final {
    NativeInputGate gate{};
    void* context{};
};

struct RouteObserverEntry final {
    RouteObserver observer{};
    void* context{};
};

struct ReadyHookEntry final {
    WindowReadyHook hook{};
    void* context{};
};

// One entry per bound window; a program has at most a few hundred windows
// (Application::maximum_windows, popups and sub-surfaces), so a linear
// search is the whole cost.
struct SessionDirectory final {
    stxlib::Mutex mutex{};
    std::vector<WindowSessionEntry> entries{};
    InputGateEntry gate{};
    NativeGateEntry native_gate{};
    ReadyHookEntry ready{};
    RouteObserverEntry route{};
    std::vector<FocusScopeCause> focus_scopes{};
};

// Whether an observer is installed: read for every routed event without the
// lock, so a window without the automation pays one relaxed load.
std::atomic<bool> route_observer_installed{false};

// Whether `entry` names `window` (its live lifetime record).
bool names(const WindowSessionEntry& entry, const SurfaceRoot& window) noexcept {
    const bool same = SurfaceLifetimeAccess::observes(entry.window, window);
    return same;
}

// Drops the entries whose window is gone. Under the table's lock.
void compact_expired_entries(std::vector<WindowSessionEntry>& entries) noexcept {
    std::size_t index = 0U;
    while (index < entries.size()) {
        if (entries[index].window.expired()) {
            entries[index] = std::move(entries.back());
            entries.pop_back();
        } else {
            ++index;
        }
    }
}

SessionDirectory& directory() noexcept {
    // Never destroyed (termination releases nothing): a late call at exit
    // never meets a destroyed lock.
    static ProcessStatic<SessionDirectory> instance{};
    return instance.get();
}

} // namespace

void note_window_session(const SurfaceRoot& window, HostSession& session) {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    compact_expired_entries(table.entries);
    for (WindowSessionEntry& entry : table.entries) {
        if (!names(entry, window)) {
            continue;
        }
        entry.session = &session;
        return;
    }
    WindowSessionEntry made{};
    made.window = SurfaceLifetimeAccess::observe(window);
    made.session = &session;
    table.entries.push_back(made);
}

GestureVerdict admit_model_pointer(const SurfaceRoot& window, const bool button_down, const bool button_up,
                                   const bool button_held) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (WindowSessionEntry& entry : table.entries) {
        if (!names(entry, window)) {
            continue;
        }
        if (button_down) {
            // A new press starts a new gesture, whatever ended the last.
            entry.model_gesture = true;
            entry.model_gesture_cancelled = false;
            return GestureVerdict::deliver;
        }
        if (entry.model_gesture_cancelled && (button_up || button_held)) {
            // The user took over: the rest of the gesture is dropped, and
            // the release ends it.
            ++entry.model_events_dropped;
            if (button_up) {
                entry.model_gesture_cancelled = false;
            }
            return GestureVerdict::drop;
        }
        if (button_up) {
            entry.model_gesture = false;
        }
        return GestureVerdict::deliver;
    }
    return GestureVerdict::deliver;
}

GestureVerdict admit_user_input(const SurfaceRoot& window, const bool idle_pointer, const bool press) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (WindowSessionEntry& entry : table.entries) {
        if (!names(entry, window)) {
            continue;
        }
        if (!entry.model_gesture) {
            return GestureVerdict::deliver;
        }
        if (idle_pointer) {
            return GestureVerdict::drop;
        }
        if (!press) {
            return GestureVerdict::deliver;
        }
        entry.model_gesture = false;
        entry.model_gesture_cancelled = true;
        return GestureVerdict::cancel_model_gesture;
    }
    return GestureVerdict::deliver;
}

std::uint64_t model_events_dropped(const SurfaceRoot& window) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (const WindowSessionEntry& entry : table.entries) {
        if (names(entry, window)) {
            return entry.model_events_dropped;
        }
    }
    return 0U;
}

void note_shown_modally(const SurfaceRoot& window, const bool modal) noexcept {
    const std::uint64_t cause = modal ? current_model_cause() : 0U;
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (WindowSessionEntry& entry : table.entries) {
        if (!names(entry, window)) {
            continue;
        }
        entry.shown_modally = modal;
        entry.modal_cause = cause;
    }
}

std::uint64_t modal_cause(const SurfaceRoot& window) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (const WindowSessionEntry& entry : table.entries) {
        if (names(entry, window)) {
            return entry.modal_cause;
        }
    }
    return 0U;
}

void note_focus_scope_cause(const std::shared_ptr<const Control>& root) noexcept {
    if (!root) {
        return;
    }
    const std::uint64_t cause = current_model_cause();
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    std::vector<FocusScopeCause>& scopes = table.focus_scopes;
    // Roots that are gone first: their entries say nothing any more.
    std::size_t kept = 0U;
    for (std::size_t index = 0U; index < scopes.size(); ++index) {
        if (scopes[index].root.expired()) {
            continue;
        }
        if (kept != index) {
            scopes[kept] = std::move(scopes[index]);
        }
        ++kept;
    }
    // erase, not resize: dropping the tail never allocates, and nothing may
    // leave this noexcept note.
    // index: kept counts the kept prefix, at most scopes.size().
    scopes.erase(scopes.begin() + static_cast<std::ptrdiff_t>(kept), scopes.end());
    for (FocusScopeCause& entry : scopes) {
        if (entry.root.lock() != root) {
            continue;
        }
        entry.cause = cause;
        return;
    }
    // Off the path with no entry: nothing to record (0 is the default).
    if (cause == 0U) {
        return;
    }
    if (scopes.size() >= maximum_focus_scope_causes) {
        scopes.erase(scopes.begin());
    }
    detail::call_failing_fast("session_directory.note_focus_scope_cause", &record_focus_scope_cause, scopes, root,
                              cause);
}

std::uint64_t focus_scope_cause(const Control& root) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (const FocusScopeCause& entry : table.focus_scopes) {
        const std::shared_ptr<const Control> held = entry.root.lock();
        if (held.get() == &root) {
            return entry.cause;
        }
    }
    return 0U;
}

bool shown_modally(const SurfaceRoot& window) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (const WindowSessionEntry& entry : table.entries) {
        if (names(entry, window)) {
            return entry.shown_modally;
        }
    }
    return false;
}

void forget_window_session(const HostSession& session) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    std::size_t index = 0U;
    while (index < table.entries.size()) {
        if (table.entries[index].session == &session) {
            table.entries[index] = table.entries.back();
            table.entries.pop_back();
            continue;
        }
        ++index;
    }
}

HostSession* window_session(const SurfaceRoot& window) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    for (const WindowSessionEntry& entry : table.entries) {
        if (names(entry, window)) {
            return entry.session;
        }
    }
    return nullptr;
}

void install_user_input_gate(UserInputGate gate, void* context) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    table.gate = InputGateEntry{gate, gate == nullptr ? nullptr : context};
}

void remove_user_input_gate(void* context) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    if (table.gate.gate != nullptr && table.gate.context == context) {
        table.gate = InputGateEntry{};
    }
    if (table.native_gate.gate != nullptr && table.native_gate.context == context) {
        table.native_gate = NativeGateEntry{};
    }
}

void install_native_input_gate(NativeInputGate gate, void* context) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    table.native_gate = NativeGateEntry{gate, gate == nullptr ? nullptr : context};
}

bool native_input_held(const bool press) noexcept {
    SessionDirectory& table = directory();
    NativeGateEntry gate{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        gate = table.native_gate;
    }
    // Called after the lock is released, as user_input_held.
    if (gate.gate == nullptr) {
        return false;
    }
    const bool held = gate.gate(gate.context, press);
    return held;
}

bool user_input_held(const SurfaceRoot& window, const bool press) noexcept {
    SessionDirectory& table = directory();
    InputGateEntry gate{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        gate = table.gate;
    }
    // Called after the lock is released: the gate changes only its own state
    // (session_directory.hpp), on the thread that installed it.
    if (gate.gate == nullptr) {
        return false;
    }
    const bool held = gate.gate(gate.context, window, press);
    return held;
}

void install_window_ready_hook(WindowReadyHook hook, void* context) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    table.ready = ReadyHookEntry{hook, hook == nullptr ? nullptr : context};
}

void notify_window_ready(SurfaceRoot& window, std::string_view stable_id,
                         const ApplicationWindowHandle& handle) noexcept {
    SessionDirectory& table = directory();
    ReadyHookEntry ready{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        ready = table.ready;
    }
    if (ready.hook == nullptr) {
        return;
    }
    ready.hook(ready.context, window, stable_id, handle);
}

void install_route_observer(RouteObserver observer, void* context) noexcept {
    SessionDirectory& table = directory();
    const stxlib::ScopedLock lock(table.mutex);
    table.route = RouteObserverEntry{observer, observer == nullptr ? nullptr : context};
    route_observer_installed.store(observer != nullptr, std::memory_order_relaxed);
}

bool route_observed() noexcept {
    const bool observed = route_observer_installed.load(std::memory_order_relaxed);
    return observed;
}

void notify_route(const SurfaceRoot& window, const RouteRecord& record) noexcept {
    SessionDirectory& table = directory();
    RouteObserverEntry route{};
    {
        const stxlib::ScopedLock lock(table.mutex);
        route = table.route;
    }
    if (route.observer == nullptr) {
        return;
    }
    route.observer(route.context, window, record);
}

} // namespace gui_forms::detail

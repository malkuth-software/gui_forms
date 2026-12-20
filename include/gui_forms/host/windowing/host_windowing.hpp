#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/host/windowing/desktop_coordinates.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

// Identity of one window within one application run. Identities are
// assigned from 1 in admission order and never reused within a run, so a
// destroyed window's identity cannot address a later window.
struct GUI_FORMS_API HostWindowId final {
    std::uint64_t value{};

    [[nodiscard]] bool valid() const noexcept { return value != 0U; }
    friend bool operator==(HostWindowId left, HostWindowId right) noexcept {
        return left.value == right.value;
    }
    friend bool operator!=(HostWindowId left, HostWindowId right) noexcept {
        return left.value != right.value;
    }
};

// What a window is to the run. The kind is fixed when the window is
// admitted.
enum class HostWindowKind : std::uint8_t {
    // The run's one main window: no owner, never destroyed through the
    // windowing seam (it closes, and the run ends).
    primary,
    // An owned window with ordinary decorations (ApplicationWindow with an
    // owner_id and no tool_window flag).
    standard,
    // ApplicationWindow::tool_window: the host's utility style, with each
    // host's existing behavior (see docs/user/hosts-and-capabilities.md).
    tool,
    // A floating tool panel: the floating policy below,
    // including hiding while the application is inactive.
    floating_tool,
    // A document torn out into its own window: the floating policy, but it
    // stays visible while the application is inactive.
    floating_document,
    // A native popup: an undecorated window owned by
    // the window that opened it, with per-pixel alpha, placed by the
    // program, without a taskbar button, above its owner. Only a host
    // that opens popup windows admits it
    // (HostWindowing::supports_popup_windows).
    popup,
};

[[nodiscard]] GUI_FORMS_API const char* host_window_kind_name(HostWindowKind kind) noexcept;

// What the run does with a window of each kind (stage DK decisions 1, 10 and
// 11). One portable rule on every host; the adapters only carry it out.
struct GUI_FORMS_API HostWindowKindTraits final {
    // Owned by the primary window, without a taskbar button, minimized with
    // it, and above it only, never above other applications' windows. At
    // most HostWindowing::maximum_floating_windows are live at once.
    bool floating{};
    // Hidden while the application is inactive and shown again when it is
    // activated (the Mac palette convention). The program's own show and
    // hide still decide whether the window is wanted at all.
    bool hides_when_application_inactive{};
    // Moved with the primary window, keeping its offset from it, and clamped
    // to the work area of the screen it lands on.
    bool follows_main_window{};
    // Joins the primary window's full-screen space where a host has such
    // spaces (macOS); nothing elsewhere.
    bool joins_main_full_screen{};
    // A native popup: no decorations, no taskbar button, above its owner,
    // placed where the program puts it and never moved by the floating
    // policy. Whether it is activated is declared per popup
    // (HostPopupFocus).
    bool popup{};
};

[[nodiscard]] GUI_FORMS_API HostWindowKindTraits host_window_kind_traits(HostWindowKind kind) noexcept;

// Whether a window entry asks for a floating window.
// A floating window is owned by the primary window and is not a tool
// window in the host's sense (ApplicationWindow::tool_window stays false).
enum class HostWindowFloating : std::uint8_t {
    none,
    // A floating tool panel: HostWindowKind::floating_tool.
    tool,
    // A document torn out into its own window: HostWindowKind::floating_document.
    document,
};

// How a native popup takes part in activation and keyboard focus, declared
// per popup; there is no global rule.
enum class HostPopupFocus : std::uint8_t {
    // Never activated: the owner stays the active window and keeps keyboard
    // focus, and the core routes keys to the popup.
    passive,
    // Activated and given keyboard focus when shown; the owner's focus is
    // restored when it closes.
    takes_focus,
};

[[nodiscard]] GUI_FORMS_API const char* host_popup_focus_name(HostPopupFocus focus) noexcept;

// What a native popup window is for (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN
// Part S). One lightweight transient window serves two kinds that differ only
// in input: a Popup takes pointer input in its own surface, a Splash takes
// none (click-through, never key, never activated).
enum class HostTransientKind : std::uint8_t {
    // A Popup: today's native popup, its focus declared by HostPopupFocus.
    popup,
    // A Splash tooltip: no input, above the program's popups and menus.
    tool_tip,
    // A Splash splashscreen: no input, above the program's windows.
    splashscreen,
};

[[nodiscard]] GUI_FORMS_API const char* host_transient_kind_name(HostTransientKind kind) noexcept;
// Whether `kind` is a Splash (takes no input): tool_tip and splashscreen.
[[nodiscard]] GUI_FORMS_API bool host_transient_is_splash(HostTransientKind kind) noexcept;

// Where a native popup window opens and how it takes focus (owner,
// 2026-11-04): carried by its window entry (ApplicationWindow::popup and
// each adapter's native entry). Programs open popups through
// Window::open_native_popup, which fills this in.
struct GUI_FORMS_API HostPopupPlacement final {
    // A Splash kind takes no input, so its focus is always passive; an entry
    // declaring takes_focus with a Splash kind is invalid.
    HostTransientKind kind{HostTransientKind::popup};
    HostPopupFocus focus{HostPopupFocus::passive};
    // The client area's origin in desktop logical units, each coordinate
    // within HostWindowing::maximum_desktop_coordinate; the client size is
    // the entry's initial size.
    DesktopLogicalPoint origin{};
};

// The kind of a window entry, the one rule every adapter uses: a popup
// entry is popup; else a floating entry is floating_tool or
// floating_document; else a tool window is tool; else a window with an
// owner is standard and one without is primary.
[[nodiscard]] GUI_FORMS_API HostWindowKind host_window_kind(bool has_owner, bool tool_window,
                                              HostWindowFloating floating, bool popup) noexcept;

// Moves `outer` the least distance that puts it inside `work_area`; a
// rectangle wider or taller than the work area is aligned with its left or
// top edge. The size never changes.
[[nodiscard]] GUI_FORMS_API Rect clamp_to_work_area(Rect outer, Rect work_area) noexcept;

// The visible-area guarantee for windows: `outer`
// made no wider and no taller than `work_area`, then moved the least
// distance that puts it inside (clamp_to_work_area). A rectangle that
// already fits only moves.
[[nodiscard]] GUI_FORMS_API Rect fit_to_work_area(Rect outer, Rect work_area) noexcept;

// What an adapter tells the windowing seam about a window it is about to
// create. `stable_id` is borrowed for the call.
struct GUI_FORMS_API HostWindowDescription final {
    std::string_view stable_id{};
    // Invalid for a window without an owner.
    HostWindowId owner{};
    HostWindowKind kind{HostWindowKind::standard};
    // For a popup: what it is for. A Splash needs supports_splash_windows().
    HostTransientKind transient{HostTransientKind::popup};
};

struct GUI_FORMS_API HostWindowAdmission final {
    HostServiceStatus status{};
    HostWindowId window{};
};

// A window's rectangle in desktop logical units (desktop_coordinates.hpp).
struct GUI_FORMS_API HostWindowFrame final {
    // The client area: the rectangle the window's model lays out and paints.
    Rect content{};
    // The whole window including native decorations where the host measures
    // them (outer_measured); equal to `content` where it cannot (an X11
    // window manager that publishes no frame extents).
    Rect outer{};
    bool outer_measured{};

    friend bool operator==(const HostWindowFrame& left,
                           const HostWindowFrame& right) noexcept {
        return left.content == right.content && left.outer == right.outer &&
               left.outer_measured == right.outer_measured;
    }
};

struct GUI_FORMS_API HostWindowFrameResult final {
    HostServiceStatus status{};
    HostWindowFrame frame{};
};

// Published once for every native move or resize the adapter reports,
// whoever caused it (the user, a frame request, the platform).
struct GUI_FORMS_API HostWindowFrameEvent final {
    HostWindowId window{};
    HostWindowFrame frame{};
};

struct GUI_FORMS_API HostScreenPointResult final {
    HostServiceStatus status{};
    DesktopLogicalPoint position{};
};

// An accepted result whose `window` is invalid means no window of this run
// is the topmost window at the point (the desktop, or another
// application's window, is).
struct GUI_FORMS_API HostWindowAtResult final {
    HostServiceStatus status{};
    HostWindowId window{};
};

struct GUI_FORMS_API HostWindowingSnapshot final {
    HostCapabilities capabilities{};
    std::size_t live_windows{};
    std::uint64_t admitted{};
    std::uint64_t retired{};
    std::uint64_t frame_requests{};
    std::uint64_t frame_reports{};
    std::uint64_t rejected_requests{};
    // Floating policy: windows hidden and shown by the policy (application
    // activation, the primary window minimized), and follow moves requested,
    // of which some were clamped to a work area.
    std::uint64_t policy_hides{};
    std::uint64_t policy_shows{};
    std::uint64_t follow_moves{};
    std::uint64_t clamped_follow_moves{};
    // The visible-area guarantee: reported frames of
    // primary, standard and tool windows larger than the work area of their
    // monitor (and not covering its whole frame, as a full-screen window
    // does) for which a smaller frame was requested, and those the window
    // kept because the request was refused or did not take (a minimum size
    // larger than the work area).
    std::uint64_t size_clamped_frames{};
    std::uint64_t unfit_frames{};
    bool application_active{true};
    bool started{};
    bool shutdown{};

    [[nodiscard]] std::string to_json() const;
};

// Application-scope windowing for one run:
// the table of the run's live windows, runtime destruction, window frames
// in desktop logical units, the pointer's desktop position, the window
// under a desktop point and ordering within the application.
//
// The base class owns the UI-thread check, capability gating, identities,
// the bounds and validation, so every adapter applies the same rules; an
// adapter implements the `*_impl` operations for its platform. A request a
// host cannot perform reports `unsupported` (HostCapability bits
// runtime_windows, window_frames, screen_pointer, window_at_point and
// window_ordering).
//
// Opening a window is not a member: it needs the window's model and
// callbacks, which each adapter receives in its own entry type. The adapter
// calls admit() before it creates the native window and retire() when the
// native window is gone, whatever closed it.
//
// The floating policy (HostWindowKindTraits) is carried out here too: the
// adapter reports application activation, the primary window's minimized
// state and every frame, and the base class decides which floating windows
// are shown and where they move, calling show_impl, hide_impl and
// request_frame_impl. Following works the same whether or not the platform
// also moves owned windows itself (macOS child windows do): a floating
// window's offset is learnt only from moves of the floating window itself,
// never from a move the primary window caused.
//
// Every member runs on the thread that constructed the object. Requests
// from another thread report wrong_thread; requests after shutdown()
// report after_shutdown; unknown or retired identities are
// invalid_argument.
class GUI_FORMS_API HostWindowing {
public:
    static constexpr std::size_t maximum_windows = 64U;
    static constexpr std::size_t maximum_floating_windows = 32U;
    static constexpr std::size_t maximum_stable_id_bytes = 1024U;
    // Nested run_modal calls (a modal window over a modal window), as
    // HostServices bounds nested native dialogs.
    static constexpr std::size_t maximum_modal_depth = 8U;
    // Frame requests: each extent 1 to 32768 logical units, each origin
    // coordinate within plus or minus this bound.
    static constexpr double maximum_desktop_coordinate = 1000000.0;

    explicit HostWindowing(HostCapabilities capabilities);
    virtual ~HostWindowing();
    HostWindowing(const HostWindowing&) = delete;
    HostWindowing& operator=(const HostWindowing&) = delete;

    // Program requests.

    // The window's current frame, read from the platform.
    [[nodiscard]] HostWindowFrameResult frame(HostWindowId window);
    // Asks the platform to give the window's client area the rectangle
    // `content` in desktop logical units. Acceptance means the native
    // request was submitted; the new frame arrives through frame_changed,
    // possibly before this returns, possibly on a later event (X11), and the
    // platform or window manager may adjust it. Extents below the window's
    // minimum size are invalid_argument (adapter rule, as
    // ApplicationWindowHandle::request_client_size).
    [[nodiscard]] HostServiceStatus request_frame(HostWindowId window, Rect content);
    [[nodiscard]] HostScreenPointResult pointer_position();
    // The run's window that is topmost at `point` (desktop logical units),
    // counting native decorations where the host can.
    [[nodiscard]] HostWindowAtResult window_at(DesktopLogicalPoint point);
    // Orders `window` above every other window of this run, never above
    // other applications' windows, without activating it. Owned windows
    // stay above their owners as each platform keeps them.
    [[nodiscard]] HostServiceStatus bring_to_front(HostWindowId window);
    // Closes and destroys a window opened by this run without asking its
    // closing handler: the program decided. Its closed callback runs before
    // this returns and its identity is retired. The popup-kind windows it
    // owns (the warm Popup slots and tooltip the run keeps for its model)
    // are destroyed first, each with its closed callback. The primary
    // window and a window that still owns any other live window are
    // invalid_argument; a refusal after its popups went leaves the window
    // open without them.
    [[nodiscard]] HostServiceStatus destroy_window(HostWindowId window);
    // Monitors in desktop logical units.
    [[nodiscard]] HostMonitorResult query_monitors();
    // As query_monitors, filling `result` (its monitor storage reused, so a
    // repeated query on an unchanged table allocates nothing where the
    // adapter fills in place) and returning its status. On a refusal
    // `result` holds the status and no monitors.
    HostServiceStatus query_monitors(HostMonitorResult& result);
    // The program shows or hides a window. For a floating window this is
    // the window's wanted visibility; the policy shows it only while the
    // application is active (floating tools) and the primary window is not
    // minimized. Other kinds are shown or hidden directly.
    [[nodiscard]] HostServiceStatus set_visible(HostWindowId window, bool visible);
    // Whether a floating tool window stays shown while the application is
    // inactive (a program's option, as owned forms behave), instead of the
    // policy's hiding it; other kinds ignore it. Applies the policy at once.
    [[nodiscard]] HostServiceStatus set_shown_while_inactive(HostWindowId window, bool shown);
    // Runs the platform's event loop nested inside the caller until `window`
    // closes, as Form.ShowDialog does: meanwhile the run's other windows
    // that `window` does not own refuse user input (the adapter disables
    // them), while posted work, timers, wakes and repaint continue in every
    // window. Returns once `window` is no longer live, after its closed
    // callback; the adapter releases the native window after the outer
    // loop turn, never inside this call. When the run is told to quit
    // during the nested loop (the primary window closed, a quit message),
    // the nested loop ends at once and the quit reaches the outer loop, so
    // this may return while `window` is still live (the run is ending).
    // Needs runtime_windows and supports_modal_windows() (else
    // unsupported); `window` must be live and owned and must not be a
    // popup or floating window (invalid_argument); at most
    // maximum_modal_depth calls nest (modal_limit). A callback inside the
    // loop may call it again for another window.
    [[nodiscard]] HostServiceStatus run_modal(HostWindowId window);
    // The number of run_modal calls under way on the stack.
    [[nodiscard]] std::size_t modal_depth() const noexcept { return modal_depth_; }

    // Table queries (no capability needed).
    [[nodiscard]] stxlib::Optional<HostWindowId> find(std::string_view stable_id) const noexcept;
    [[nodiscard]] bool live(HostWindowId window) const noexcept;
    [[nodiscard]] stxlib::Optional<HostWindowKind> kind(HostWindowId window) const noexcept;
    // The owner, or an invalid identity for a window without one. Empty for
    // an unknown window.
    [[nodiscard]] stxlib::Optional<HostWindowId> owner(HostWindowId window) const noexcept;
    [[nodiscard]] HostWindowId primary() const noexcept { return primary_; }
    // Whether the window should be on screen now: what the program asked
    // for, after the floating policy. Adapters show a new window only when
    // this is true. False for an unknown window.
    [[nodiscard]] bool policy_visible(HostWindowId window) const noexcept;
    [[nodiscard]] bool application_active() const noexcept { return snapshot_.application_active; }
    [[nodiscard]] std::size_t window_count() const noexcept { return windows_.size(); }
    [[nodiscard]] std::size_t floating_window_count() const noexcept;
    [[nodiscard]] const HostCapabilities& capabilities() const noexcept {
        return snapshot_.capabilities;
    }
    // Whether the adapter opens native popup windows (HostWindowKind::popup)
    // during the run. False unless the adapter says so; admit() refuses a
    // popup as unsupported without it.
    [[nodiscard]] virtual bool supports_popup_windows() const noexcept;
    // Whether the adapter opens Splash popup windows (HostTransientKind
    // tool_tip and splashscreen): click-through, never key, never activated.
    // False unless the adapter can; admit() refuses a Splash as unsupported
    // without it, and the core then falls back to an overlay. A host reports
    // false only when it truly cannot.
    [[nodiscard]] virtual bool supports_splash_windows() const noexcept;
    // Whether the run's popup and Splash windows have per-pixel alpha now,
    // so the core may draw a shadow or fade around their content. True
    // unless the adapter says otherwise; an X11 run without a compositing
    // manager reports false and its transient windows stay real windows,
    // opaque, with no shadow or fade (owner, 2026-11-08: Q-S2 (b)).
    [[nodiscard]] virtual bool transient_windows_translucent() const noexcept;
    // Whether the adapter runs a nested event loop for run_modal. False
    // unless the adapter says so; run_modal is then unsupported.
    [[nodiscard]] virtual bool supports_modal_windows() const noexcept;
    [[nodiscard]] Event<const HostWindowFrameEvent&>& frame_changed() noexcept {
        return frame_changed_;
    }
    [[nodiscard]] HostWindowingSnapshot snapshot() const;
    // Ends the run's windowing: every later request reports after_shutdown
    // and the table is cleared. Called by the adapter as the run ends.
    void shutdown() noexcept;

    // Adapter protocol: only the adapter that owns this object calls these,
    // on the UI thread.

    // Validates and records a window before its native creation. Rules: the
    // stable id is 1 to 1024 bytes of UTF-8 without NUL and unique among
    // live windows; at most maximum_windows live windows; the owner, when
    // given, is live; exactly one primary, admitted first, without an
    // owner; a standard window has an owner; a floating window is owned by
    // the primary window, and at most maximum_floating_windows are live; a
    // popup has an owner and needs supports_popup_windows(), and a Splash
    // popup also supports_splash_windows() (else unsupported). After mark_started() an admission needs runtime_windows
    // and may not be primary. A refused admission changes nothing.
    [[nodiscard]] HostWindowAdmission admit(const HostWindowDescription& description);
    // Visibility (window wish against host state). A window record keeps two
    // facts apart: the wish, what the program (or, for a floating window,
    // the policy) wants, written when it is asked; and the host's state,
    // shown or hidden, written only when the adapter confirms its own map,
    // unmap, show or hide (report_shown). The settle compares them and asks
    // the host (show_impl, hide_impl) when they differ and no ask of the
    // same answer is outstanding; nothing reads the wish as done.
    //
    // The native window exists. Records whether the program wants it
    // visible: `initially_visible`, unless the program voiced a wish before
    // creation (set_visible, report_program_visibility), which stands.
    // Returns whether the adapter shows a non-floating window now with its
    // own first show: true when the wish, read now (after the window's
    // ready callbacks), is visible, the host has not shown it and no show
    // is outstanding. A floating window is settled by the policy here. The
    // host state follows only the adapter's confirmation.
    [[nodiscard]] bool window_created(HostWindowId window, bool initially_visible) noexcept;
    // The adapter mapped or showed (`shown`), or unmapped or hid, `window`
    // itself: the host state. Called at the adapter's act (X11 map and
    // unmap, the surface manager's layer, Windows' ShowWindow, macOS's
    // occlusion report, the headless native flag), before creation too. A
    // minimised window confirmed shown stays minimised. A wish that changed
    // while an ask was outstanding is settled from here; a report with no
    // ask outstanding is the host's own change, which the host state
    // follows and nothing asks the host to undo.
    void report_shown(HostWindowId window, bool shown) noexcept;
    // The program showed or hid a non-floating window through the host's own
    // show and hide (the adapter's handles, which do not pass set_visible):
    // the wish, and the ask the handle is about to make of the host. The
    // host state waits for the adapter's confirmation.
    void report_program_visibility(HostWindowId window, bool visible) noexcept;
    // The initial window set is complete; later admissions open windows
    // during the run.
    void mark_started() noexcept;
    // The native window is gone. Unknown identities are ignored.
    void retire(HostWindowId window) noexcept;
    // A native move or resize happened (or the first frame is known). The
    // frame is recorded and frame_changed is published. A move of the
    // primary window moves the windows that follow it; a move of a
    // following window by anything else sets its offset.
    void report_frame(HostWindowId window, const HostWindowFrame& frame);
    // The application became active or inactive (all its windows together).
    // Repeated reports of the same state are ignored.
    void report_application_active(bool active);
    // A window was minimized or restored. For the primary window this hides
    // or shows its floating windows.
    void report_minimized(HostWindowId window, bool minimized);
    // The user closed a hide_on_close window, which the adapter hid: the
    // program no longer wants it visible, so activation does not bring it
    // back.
    void report_hidden_on_close(HostWindowId window) noexcept;

protected:
    // Called only after validation: a live identity, a finite request in
    // range, the capability present, the UI thread.
    [[nodiscard]] virtual HostWindowFrameResult frame_impl(HostWindowId window) = 0;
    [[nodiscard]] virtual HostServiceStatus request_frame_impl(HostWindowId window,
                                                               Rect content) = 0;
    [[nodiscard]] virtual HostScreenPointResult pointer_position_impl() = 0;
    // May return any native result; the base accepts only a live identity
    // or an invalid one.
    [[nodiscard]] virtual HostWindowAtResult window_at_impl(DesktopLogicalPoint point) = 0;
    [[nodiscard]] virtual HostServiceStatus bring_to_front_impl(HostWindowId window) = 0;
    // Must close the native window, run its closed notification and call
    // retire() before returning accepted.
    [[nodiscard]] virtual HostServiceStatus destroy_window_impl(HostWindowId window) = 0;
    [[nodiscard]] virtual HostMonitorResult query_monitors_impl() = 0;
    // Fills `result` with what query_monitors_impl returns. The default
    // assigns a new table; an adapter that keeps its table overrides it to
    // copy into `result`'s storage.
    virtual void query_monitors_into_impl(HostMonitorResult& result);
    // Shows the native window without activating it; hides it. Called for
    // floating windows by the policy and for any window by set_visible.
    [[nodiscard]] virtual HostServiceStatus show_impl(HostWindowId window) = 0;
    [[nodiscard]] virtual HostServiceStatus hide_impl(HostWindowId window) = 0;
    // Called only after run_modal's validation, with the depth already
    // counted: disables the other windows, runs nested loop turns until
    // `window` is not live or the run quits (handing the quit on to the
    // outer loop), restores the windows it disabled and returns accepted.
    // The default is unsupported, for an adapter whose
    // supports_modal_windows() is false.
    [[nodiscard]] virtual HostServiceStatus run_modal_impl(HostWindowId window);

private:
    // Where a window stands on the host (THROW_INVENTORY W8), one value in
    // place of created, shown and minimized: before window_created, nothing
    // confirmed (not_created), or the adapter confirmed a show or hide
    // (not_created_shown, not_created_hidden: the record is still not
    // created); then hidden, shown (the adapter confirmed it on screen),
    // minimized (shown, and the OS reports it minimized). Every
    // write goes through next(), which refuses what cannot be: a show or a
    // hide before creation does not mark the window created, a minimise or
    // restore report touches only a shown window, and only window_created
    // leaves the not-created states.
    enum class WindowRecordState : std::uint8_t {
        not_created,
        not_created_shown,
        not_created_hidden,
        hidden,
        shown,
        minimized,
    };
    enum class WindowRecordEvent : std::uint8_t { created, shown, hidden, minimized, restored };
    [[nodiscard]] static constexpr WindowRecordState next(WindowRecordState state,
                                                          WindowRecordEvent event) noexcept {
        switch (state) {
        case WindowRecordState::not_created:
        case WindowRecordState::not_created_shown:
        case WindowRecordState::not_created_hidden:
            switch (event) {
            case WindowRecordEvent::created:
                return state == WindowRecordState::not_created_shown ? WindowRecordState::shown
                                                                     : WindowRecordState::hidden;
            case WindowRecordEvent::shown: return WindowRecordState::not_created_shown;
            case WindowRecordEvent::hidden: return WindowRecordState::not_created_hidden;
            case WindowRecordEvent::minimized:
            case WindowRecordEvent::restored: return state;
            }
            return state;
        case WindowRecordState::hidden:
            return event == WindowRecordEvent::shown ? WindowRecordState::shown : WindowRecordState::hidden;
        case WindowRecordState::shown:
            switch (event) {
            case WindowRecordEvent::hidden: return WindowRecordState::hidden;
            case WindowRecordEvent::minimized: return WindowRecordState::minimized;
            case WindowRecordEvent::created:
            case WindowRecordEvent::shown:
            case WindowRecordEvent::restored: return WindowRecordState::shown;
            }
            return state;
        case WindowRecordState::minimized:
            switch (event) {
            case WindowRecordEvent::hidden: return WindowRecordState::hidden;
            case WindowRecordEvent::restored: return WindowRecordState::shown;
            case WindowRecordEvent::created:
            case WindowRecordEvent::shown:
            case WindowRecordEvent::minimized: return WindowRecordState::minimized;
            }
            return state;
        }
        return state;
    }

    struct WindowRecord final {
        HostWindowId id{};
        std::string stable_id{};
        HostWindowId owner{};
        HostWindowKind kind{HostWindowKind::standard};
        // The frame last reported, until the first report.
        stxlib::Optional<HostWindowFrame> frame{};
        // The wish: what the program wants (a request, apart from the host
        // state), and whether it was voiced before window_created.
        bool requested_visible{};
        bool wish_voiced{};
        // The show (true) or hide (false) the host was asked for and has not
        // confirmed; none when nothing is outstanding.
        std::optional<bool> asked_host{};
        // The host state: written only through apply() (next()), from the
        // adapter's confirmations, window_created and the host's reports.
        WindowRecordState state{WindowRecordState::not_created};
        [[nodiscard]] bool created() const noexcept {
            const bool made = state == WindowRecordState::hidden || state == WindowRecordState::shown ||
                              state == WindowRecordState::minimized;
            return made;
        }
        // On screen as the adapter confirmed it, before or after creation.
        [[nodiscard]] bool shown() const noexcept {
            return state == WindowRecordState::shown || state == WindowRecordState::minimized ||
                   state == WindowRecordState::not_created_shown;
        }
        [[nodiscard]] bool minimized() const noexcept { return state == WindowRecordState::minimized; }
        void apply(const WindowRecordEvent event) noexcept { state = next(state, event); }
        // A floating tool window kept shown while the application is
        // inactive (set_shown_while_inactive).
        bool shown_while_inactive{};
        // A following window's offset from the primary window's client
        // origin (until first learned), and the client origins the policy
        // last placed it at (most recent first). A report at one of those
        // origins is the policy's own placement, possibly answered late
        // (X11), and never changes the offset; the targets are forgotten when
        // the user moves the window.
        stxlib::Optional<Point> offset{};
        std::array<Point, 4> recent_targets{};
        std::size_t recent_target_count{};
        // The primary window's client origin when its followers were last
        // placed (none before the first placement); a follower move seen
        // while the primary has moved since then is the platform carrying
        // it, not the user.
        stxlib::Optional<Point> followed_origin{};
        // The client rectangle fit_frame_to_work_area last requested for an
        // oversized frame; none once a reported frame fits.
        stxlib::Optional<Rect> size_clamp_request{};
    };

    // The settle: asks the host for the wanted visibility (policy_visible)
    // when the host state differs and no ask of it is outstanding. Returns
    // the host's answer to the ask, accepted when none was needed.
    HostServiceStatus settle_visibility(WindowRecord& entry);
    void apply_floating_visibility();
    // Moves the primary window's followers after it moved (report_frame).
    void follow_primary(WindowRecord& primary);
    // Records `origin` as the newest of the follower's policy placements.
    static void remember_policy_target(WindowRecord& follower, Point origin) noexcept;
    // Takes a follower's offset from a move of its own (report_frame).
    void learn_offset(WindowRecord& follower);
    // When the adapter has created the window (window_created) and after
    // each frame reported since (report_frame): asks for a frame that fits the
    // work area of the window's monitor when the reported one is larger
    // (stage VA, decision 7). The request names the frame it asked for, so
    // a report that keeps the oversized frame after that request counts
    // the window as unfit and asks nothing more until its size changes.
    void fit_frame_to_work_area(HostWindowId window);
    // The admission rules of admit(), without its thread, shutdown,
    // capability and count checks.
    [[nodiscard]] bool admission_valid(const HostWindowDescription& description) const noexcept;

    [[nodiscard]] HostServiceStatus validate_request(HostCapability capability) noexcept;
    [[nodiscard]] HostServiceStatus validate_window_request(HostCapability capability,
                                                            HostWindowId window) noexcept;
    [[nodiscard]] HostServiceStatus reject(HostServiceError error) noexcept;
    [[nodiscard]] WindowRecord* record(HostWindowId window) noexcept;
    [[nodiscard]] const WindowRecord* record(HostWindowId window) const noexcept;

    ThreadId ui_thread_;
    HostWindowingSnapshot snapshot_;
    // Live windows in admission order. Capacity maximum_windows is reserved
    // at construction; admission refuses beyond it, so the table never
    // reallocates during a run.
    std::vector<WindowRecord> windows_;
    std::uint64_t next_window_{1U};
    HostWindowId primary_{};
    // run_modal calls under way, at most maximum_modal_depth.
    std::size_t modal_depth_{};
    Event<const HostWindowFrameEvent&> frame_changed_;
    // The monitor table fit_frame_to_work_area reads, its storage reused.
    HostMonitorResult fit_monitors_{};
};

} // namespace gui_forms

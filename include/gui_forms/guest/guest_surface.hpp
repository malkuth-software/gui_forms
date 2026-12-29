#pragma once

// GUI.Forms as a guest UI (docs/user/guest-ui.md): a form, or a root
// control, shown inside a native view another program owns, as a plug-in
// editor, an application extension, an IDE panel or an inspector. The
// embedder owns the process, the event loop, the parent view and the
// lifecycle; the guest owns everything inside its rectangle: layout, theme,
// painting, input and accessibility. GUI.Forms never knows what it is
// embedded in.
//
//     gui_forms::GuestSurface editor(std::move(form), {640.0, 420.0});
//     editor.attach(gui_forms::GuestWindowsParent{parent_hwnd});
//     ...
//     editor.detach();   // repeatable: an editor opens and closes many times
//
// Build: GUIForms::Guest (CMake GUI_FORMS_GUEST=ON), a static library linked
// into the embedder's own shared module (gui_forms_guest_module).
//
// Thread. A guest is made, attached, detached and destroyed on the
// embedder's UI thread, which is the guest's UI thread. Retained-mode rules
// hold unchanged: the guest lays out on change and decides at the settle,
// never per event.
//
// Loop (owner, 2026-12-21: "No private X11 thread. No nested event loops.
// No assumption of application ownership."). The guest never runs a loop of
// its own and never spins a nested one:
// - Windows: its work rides messages and timers on its own child window,
//   which the embedder's message loop dispatches;
// - macOS: run-loop timers and sources in the common modes of the main run
//   loop, which the embedder's AppKit loop runs;
// - X11: the embedder's loop, through GuestLoop (watch a descriptor, run a
//   timer), or one non-blocking turn the embedder asks for (pump, LV2's idle
//   interface). With neither, attach refuses (GuestAttachStatus::no_loop).
//
// Size and scale. The embedder sets the size (set_size); the guest may ask
// for one (request_size), which the embedder may refuse. The scale comes from
// the parent: its window's DPI on Windows, its backing scale on macOS, the
// desktop's on X11.
//
// Lifecycle. attach and detach repeat; the first attach makes the native
// child, later ones move it under the new parent. Paint first: the child is
// shown only once its first frame is painted. The destructor releases
// everything the guest made; the last guest of a module to be destroyed
// releases what the module keeps for all of them (window classes, the
// worker pool, caches), so that the module can be unloaded with nothing
// left behind. A parent destroyed before detach (or its window, on macOS)
// takes nothing of the guest with it: the guest detaches itself, keeps its
// state and says so (GuestOptions::parent_lost); attach places it again.
// A guest may be destroyed from inside its own callbacks (a handler of its
// form, parent_lost): it is detached at once and freed when that dispatch
// has returned, and so is what the module's last guest releases.
//
// Keyboard and focus. A key the guest leaves unhandled goes back to the
// embedder (Windows: the parent's message path; macOS: the responder chain;
// X11: the parent window). Tab past the last stop (Shift+Tab before the
// first) is such a key: focus can leave the guest.
//
// Process citizenship. A guest changes nothing process-wide: it never
// touches NSApp, never sets the process's DPI awareness (a per-thread DPI
// context around its own calls instead), never changes the thread's COM
// apartment, the locale or signal dispositions, registers no atexit handler,
// reads no environment variable, opens no MCP door and makes no tray icon or
// global hotkey. Its dialogs are in-surface overlays; its one native dialog
// is the platform's file-open chooser, parented to the embedder's window and
// begun without a loop of its own (OpenFileDialog::begin_dialog: a sheet on
// macOS, the XDG desktop portal on X11; HostServices::begin_dialog).
// Fonts are the bundled pack's only: a guest opens no host font catalogue
// (fontconfig, CoreText's or GDI's lookups).

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host.hpp"
#include "gui_forms/host/windowing/first_frame_show.hpp"
#include "gui_forms/window.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/unique.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <variant>

namespace gui_forms {

class Control;
class Theme;

namespace detail {
struct GuestSurfaceState;
} // namespace detail

// The embedder's native view the guest is placed in, one alternative per
// platform. A guest built for one platform refuses the others
// (GuestAttachStatus::wrong_parent).

// Windows: the parent window (an HWND). The guest's window is a WS_CHILD
// of it.
struct GUI_FORMS_API GuestWindowsParent final {
    void* window{};
};

// macOS: the parent view, a pointer to the embedder's native view object.
// The guest's view is a subview of it.
struct GUI_FORMS_API GuestMacParent final {
    void* view{};
};

// X11: the parent window (an X11 Window id) and the embedder's connection
// (a Display*), which names the display the guest connects to. The guest
// opens its own connection to that display, so that its events never enter
// the embedder's queue; its window is a child of the parent.
struct GUI_FORMS_API GuestX11Parent final {
    std::uint64_t window{};
    void* display{};
};

using GuestParent = std::variant<GuestWindowsParent, GuestMacParent, GuestX11Parent>;

// One call the embedder's loop makes into the guest: a plain function and
// its context, so that the loop holds nothing that allocates or throws.
struct GUI_FORMS_API GuestLoopCall final {
    void (*function)(void* context) noexcept {};
    void* context{};

    void operator()() const noexcept {
        if (function != nullptr) {
            function(context);
        }
    }
};

// The embedder's event loop, as an X11 guest uses it (VST3's IRunLoop has
// this shape; its adapter translates). Implemented by the embedder, which
// keeps it alive while the guest is attached. Every call is made on the UI
// thread, and every GuestLoopCall must be made there too.
class GUI_FORMS_API GuestLoop {
public:
    virtual ~GuestLoop();
    // Makes `call` whenever `descriptor` is readable, until unwatch. False
    // when the loop cannot watch it (attach then refuses).
    [[nodiscard]] virtual bool watch(int descriptor, GuestLoopCall call) = 0;
    virtual void unwatch(int descriptor) noexcept = 0;
    // Makes `call` every `period` until stop_timer; a later start replaces
    // the period. The guest's one timer; it asks for the period its next
    // deadline needs, and stops it when it has none. False when the loop
    // cannot run it.
    [[nodiscard]] virtual bool start_timer(std::chrono::milliseconds period, GuestLoopCall call) = 0;
    virtual void stop_timer() noexcept = 0;
};

struct GUI_FORMS_API GuestOptions final {
    // X11: the embedder's loop. Ignored on Windows and macOS, where the guest
    // rides the native loop.
    GuestLoop* loop{};
    // X11: the embedder calls pump() itself, once per idle turn (LV2's idle
    // interface), instead of supplying a loop.
    bool pumped{};
    // The theme, chosen by the embedder; null keeps the form's own (its
    // resources' theme). Never read from the environment.
    std::shared_ptr<const Theme> theme{};
    // The guest asks for a size (request_size): true when the embedder
    // accepts, after which it calls set_size; false refuses. Unset: every
    // request is refused.
    std::function<bool(Size)> size_request{};
    // How long the native child may stay hidden waiting for its first frame
    // (ApplicationWindowOptions::first_frame_show_ceiling).
    std::chrono::milliseconds first_frame_show_ceiling{gui_forms::first_frame_show_ceiling};
    // Made once each time the parent goes while the guest is attached: the
    // embedder destroyed the parent window (Windows, X11), or the parent
    // view left its window or the window closed (macOS), before detach.
    // The guest has detached itself by then and keeps its state; attach
    // places it in a new parent. Made from the platform's teardown (Windows:
    // the parent's WM_DESTROY; macOS: the main queue's next turn; X11: the
    // guest's next turn), so it records the loss and attaches later, never
    // inside the call.
    GuestLoopCall parent_lost{};
};

enum class GuestAttachStatus : std::uint8_t {
    attached,
    // Attached already; detach first.
    already_attached,
    // The parent is not this platform's alternative, or is null.
    wrong_parent,
    // X11 with neither GuestOptions::loop nor pumped, or a loop that refused
    // the guest's descriptors.
    no_loop,
    // The platform refused the native child.
    host_refused,
    // The native child could not be made again after its parent took it
    // (X11, where a child window cannot outlive its parent: the guest makes
    // a new one when the parent goes, and the server refused it); the guest
    // cannot be shown again. A parent's loss alone is never this: the guest
    // detaches itself (GuestOptions::parent_lost).
    surface_lost,
    // Not on the thread that made the guest.
    wrong_thread,
};

// pump's answer: how long the embedder may wait before the next turn, or
// none when nothing is scheduled (the guest's descriptor still wakes it).
struct GUI_FORMS_API GuestPump final {
    bool ran{};
    stxlib::Optional<std::chrono::milliseconds> next_turn{};
};

class GUI_FORMS_API GuestSurface final {
public:
    // A form (a Window or a generated form class) at `size`, logical units.
    // Null is std::invalid_argument.
    GuestSurface(std::unique_ptr<Window> form, Size size);
    // A root control, placed in a window of the guest's own.
    GuestSurface(std::shared_ptr<Control> root, Size size);
    ~GuestSurface();
    GuestSurface(const GuestSurface&) = delete;
    GuestSurface& operator=(const GuestSurface&) = delete;
    GuestSurface(GuestSurface&&) = delete;
    GuestSurface& operator=(GuestSurface&&) = delete;

    // Places the guest in `parent` and shows it once its first frame is
    // painted. The options are read at the first attach; later ones keep
    // them.
    [[nodiscard]] GuestAttachStatus attach(GuestParent parent, GuestOptions options = {});
    // Takes the guest out of its parent, hidden; it keeps its state and can
    // be attached again. Nothing when not attached.
    void detach() noexcept;
    [[nodiscard]] bool attached() const noexcept;

    // The embedder's size for the guest, logical units at the parent's
    // scale. Laid out once, at the next settle.
    void set_size(Size size);
    // Asks the embedder for `size` (GuestOptions::size_request): accepted
    // when it said yes, unsupported when it said no or gave no answerer.
    [[nodiscard]] HostServiceStatus request_size(Size size);

    // X11 with GuestOptions::pumped: one non-blocking turn (its events, its
    // timers, layout and paint). Elsewhere, or when not attached, nothing.
    [[nodiscard]] GuestPump pump();

    // The guest's window: its content, theme and every control in it. Valid
    // as long as the guest.
    [[nodiscard]] Window& window() noexcept;

private:
    stxlib::Unique<detail::GuestSurfaceState> state_;
};

} // namespace gui_forms

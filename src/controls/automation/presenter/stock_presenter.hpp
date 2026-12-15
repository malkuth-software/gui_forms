#pragma once

// The stock presenter: what a program shows its user while a model uses it
// (notes:planning/studies/MCP_AUTOMATION_STUDY.md, section 11; rulings 13,
// 19 and 20; the owner's control model of 2026-11-24), drawn by GUI.Forms
// in its own design language:
// - while a model is connected: each attached window declares its outer
//   band (window_band.hpp), 5 px in the theme's accent, following the
//   window's corners as the host reports them; while a model reads or acts
//   a white glint sweeps round it, and it is still at rest. The title bar
//   names the model ("<title> — Claude Opus 5.5 is connected",
//   Window::set_title_note). Reduced motion, ambient motion off and an
//   occluded window turn the glint into a tint change;
// - AI mode, while the model holds control: grey barber-pole stripes over
//   every control surface (Window::set_model_veil; content such as a canvas
//   stays clear), still; the X cursor over the window; the title note
//   "<title> — Claude Opus 5.5 is in control"; and no tooltips (the window's
//   tooltips are held, and one that shows closes);
// - no tag line: the title note names the model, and the top border
//   shows no tooltip for it;
// - the take question: "Allow <model> to take control?", counting down 10
//   seconds and then allowing; Allow, Don't Allow; closing it is Don't
//   Allow;
// - the take-back dialog, offered by a click or key aimed at a held
//   window's content (activating the window, a modifier alone or a window
//   switcher's chord offers nothing): "Do you want to take back control of
//   this program?" with the warning "<model> has not yet released the
//   application."; Take Back Control ends the model's control, Keep
//   Waiting leaves it;
// - the destructive-act question: "Allow <model> to edit files and perform
//   potentially destructive acts?", Allow and Don't Allow; closing it is
//   Don't Allow;
// - no connection question (owner, MCP 1.0.6): a program launched without
//   --mcp-shared or --mcp-fcfs has no socket or folder to connect to, and
//   one launched with either takes every same-user connection;
// - the console overlay (MCP 1.0.5, console_overlay.hpp): in AI mode a
//   "thinking..." button in the window's upper right opens a terminal-style
//   record of the MCP traffic, hidden by default; a press on it offers the
//   take-back dialog.
//
// The dialogs are the presenter's own windows (presenter_window): the
// automation never attaches, reads or drives one, and the user's input to
// them is never held.
//
// Ownership: the presenter borrows the control (bind_control), which
// borrows the presenter back; the run owns both and destroys the control
// first. Dialogs are opened through the run's windowing and destroyed with
// the presenter. Thread: the UI thread of the automation's windows.

#include "../console/console_overlay.hpp"
#include "../control/automation_control.hpp"

#include "gui_forms/application/application.hpp"
#include "gui_forms/host/windowing/host_windowing.hpp"
#include "gui_forms/scheduler/frame_request_token/frame_request_token.hpp"
#include "gui_forms/surface_root/surface_root.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gui_forms {
class Label;
} // namespace gui_forms

namespace gui_forms::automation {

// The presenter's dialogs.
enum class PresenterDialog : std::uint8_t {
    take,
    take_back,
    consent,
    // A host dialog the model answers (M4 (a)): shown in shared launches.
    model_dialog,
};
inline constexpr std::size_t presenter_dialog_count = 4U;

// Where a presenter dialog's client area goes (1.0.5 console review: the
// questions opened at the screen's upper right, one half under a
// notification): its outer frame centred on the program window's, then
// moved the least distance into the work area of the screen holding the
// program window's centre (else the nearest screen's; no monitors: not
// moved). `dialog` gives the dialog's size and decorations.
[[nodiscard]] Rect presenter_dialog_place(const HostWindowFrame& owner, const HostWindowFrame& dialog,
                                          const std::vector<HostMonitor>& monitors) noexcept;

class StockPresenter final : public AutomationPresenter, public ConsoleOverlayListener {
public:
    StockPresenter();
    ~StockPresenter() override;

    StockPresenter(const StockPresenter&) = delete;
    StockPresenter& operator=(const StockPresenter&) = delete;

    // The control the dialogs answer to. Null detaches it; the run detaches
    // before destroying the control.
    void bind_control(AutomationControl* control) noexcept;
    // The run's windowing, from the first application window, that
    // window's stable ID (the dialogs' owner) and its model (which the
    // console's button avoids covering). Later calls keep the first.
    void set_windowing(const ApplicationWindowHandle& owner, std::string_view owner_id,
                       const WindowRef& owner_model = WindowRef{});
    // Appearance review (--mcp-appearance-review, MCP round 1): the windows
    // look as they do without a model, so captures can be compared with the
    // user's view. No band, no title note, no veil and no user-step
    // tooltip; the destructive-act question stays, being safety.
    // Before the first window attaches.
    void set_unsigned(bool unsigned_sign) noexcept { unsigned_ = unsigned_sign; }
    // Called on the UI thread after each control change (the run rewrites
    // the command folder's info); null for none.
    using ControlHook = void (*)(void* context, ControlState state);
    void set_control_hook(ControlHook hook, void* context) noexcept {
        control_hook_ = hook;
        control_context_ = context;
    }

    void window_attached(Window& window) override;
    void window_detached(Window& window) noexcept override;
    void client_changed(const ClientIdentity& client) override;
    void activity(Window& window, AutomationActivity activity) override;
    void calls_finished() noexcept override;
    void pointer_moved(Window& window, Point position, bool left) noexcept override;
    void control_changed(ControlState state, const ClientIdentity& client) override;
    void ask_take(const ClientIdentity& client, std::chrono::milliseconds countdown) override;
    void offer_take_back(const ClientIdentity& client) override;
    void ask_consent(const ClientIdentity& client) override;
    void user_step_needed(Window& window, const SemanticNode& node, std::string_view what) override;
    void disconnected() noexcept override;
    [[nodiscard]] bool presenter_window(const SurfaceRoot& window) const noexcept override;
    // A shared launch shows the model's host dialog, so the user sees what
    // it answers and may take control back (cancelling it); a first-come
    // or script launch, and an appearance review, show nothing (M4 (a)).
    void model_dialog_shown(std::uint64_t dialog, std::string_view title, std::string_view summary) override;
    void model_dialog_closed(std::uint64_t dialog) noexcept override;
    // The launch shares control (--mcp-shared). Before the first window
    // attaches.
    void set_shared(bool shared) noexcept { shared_ = shared; }

    // ---- MCP 1.0.5 ----

    // The record the console overlay shows (the run's). Borrowed.
    void set_console_log(const ConsoleLog* log) noexcept { console_.set_log(log); }
    // New lines may be in the record (the run posts it after recording).
    void console_changed();
    // A press on the open console: offers take-back while the model holds
    // control (ConsoleOverlayListener).
    void console_pressed() override;
    [[nodiscard]] const ConsoleOverlay& console() const noexcept { return console_; }
    [[nodiscard]] ConsoleOverlay& console() noexcept { return console_; }

    // A dialog's buttons and closes (PresenterPanel, DialogClosed).
    // `accepted` is Allow or Take Back Control.
    void dialog_chosen(PresenterDialog dialog, bool accepted);
    void dialog_closed(PresenterDialog dialog) noexcept;
    // Destroys a dialog now (close_dialog_now), or the one close_dialog
    // posted for (DeferredClose): that dialog's opening, `generation`, and
    // nothing when a newer one of its kind has opened since.
    void close_dialog_now(PresenterDialog dialog) noexcept;
    void close_posted_dialog(PresenterDialog dialog, std::uint64_t generation) noexcept;
    // A read's glint has run its moment (GlintEnd).
    void glint_ended(const WindowRef& window) noexcept;
    // The take question's countdown ticks a second (CountdownTick).
    void countdown_ticked() noexcept;
    // Whether a dialog is open, for tests.
    [[nodiscard]] bool dialog_open(PresenterDialog dialog) const noexcept;

    struct BandWindow final {
        WindowRef window{};
        bool steady{};
        FrameRequestToken glint_end{};
    };

private:
    BandWindow* find_band(const Window& window) noexcept;
    void rest(BandWindow& entry) noexcept;
    // The band's look for `window` at rest or in motion, from its theme's
    // accent, or the plain band while no model is connected.
    [[nodiscard]] WindowBandAppearance sign_appearance(const Window& window, bool moving) const;
    // Shows the title note and AI mode on `window` as the connection and
    // control now stand.
    void show_sign(Window& window) noexcept;
    // Opens a dialog owned by the first window; false when the run has no
    // windowing (a headless test) or the window could not open, with why
    // into `why`.
    bool open_dialog(PresenterDialog dialog, const std::string& heading, const std::string& text,
                     const std::string& warning, std::string& why);
    // Closes a dialog at the next dispatcher turn of an attached window.
    void close_dialog(PresenterDialog dialog) noexcept;
    // The take question's text for `seconds` left.
    [[nodiscard]] std::string take_text(std::int64_t seconds) const;
    void arm_countdown() noexcept;
    // Shows the console's button while the model holds control, else
    // closes the button and the console.
    void update_console() noexcept;

    // Posted work holds this weakly; reset first in the destructor.
    std::shared_ptr<StockPresenter*> self_{};
    AutomationControl* control_{};
    ApplicationWindowHandle owner_{};
    std::string owner_id_{};
    WindowRef owner_model_{};
    ClientIdentity client_{};
    bool connected_{};
    bool in_control_{};
    ControlHook control_hook_{};
    void* control_context_{};
    bool unsigned_{};
    bool shared_{};
    // The model's host dialog shown (0: none).
    std::uint64_t model_dialog_{};
    // The notice that says a model is answering it, and the window it shows on.
    WindowRef model_notice_window_{};
    std::uint64_t model_notice_{};
    std::vector<BandWindow> windows_{};
    std::array<WindowRef, presenter_dialog_count> dialogs_{};
    std::array<ApplicationWindowHandle, presenter_dialog_count> dialog_handles_{};
    // Per dialog: its close is posted and not yet run (a dialog closing is
    // not a question on screen: open_dialog replaces it), and which opening
    // it is, counted from 1, so a posted close finds only its own dialog.
    std::array<bool, presenter_dialog_count> dialog_closing_{};
    std::array<std::uint64_t, presenter_dialog_count> dialog_generations_{};
    // The take question's countdown: when it ends, and its tick.
    FrameTime countdown_end_{};
    FrameRequestToken countdown_tick_{};
    std::weak_ptr<Label> countdown_label_{};
    ConsoleOverlay console_{this};
};

} // namespace gui_forms::automation

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "../capabilities/headless_capabilities.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::host {

class GUI_FORMS_API HeadlessHostServices final : public HostServices {
public:
    using DialogHandler = std::function<HostDialogResult(
        const HostDialogRequest&, HeadlessHostServices&)>;

    HeadlessHostServices();
    ~HeadlessHostServices() override { shutdown(); }

    void queue_dialog_result(HostDialogResult result);
    void set_dialog_handler(DialogHandler handler);
    // A model's virtual dialog's nested turns (run_nested_turns_impl),
    // which a test drives: each turn calls `turn`, as a native loop
    // dispatches its next events, until the dialog settles or the turn
    // returns false (the run quits); at most maximum_nested_turns turns.
    // Without a turn the host runs none, and the dialog is cancelled. A
    // turn may replace the turn; the running loop keeps the one it took.
    using NestedTurn = std::function<bool()>;
    static constexpr std::size_t maximum_nested_turns = 1024U;
    void set_nested_turn(NestedTurn turn) { nested_turn_ = std::move(turn); }
    // The nested loops run so far, for tests.
    [[nodiscard]] std::size_t nested_loops() const noexcept { return nested_loops_; }
    [[nodiscard]] const std::string& dialog_trace() const& noexcept {
        return dialog_trace_;
    }
    const std::string& dialog_trace() const&& = delete;
    [[nodiscard]] const std::string& sound_trace() const& noexcept {
        return sound_trace_;
    }
    const std::string& sound_trace() const&& = delete;
    // Tray icons, kept as requested so tests can read what an application
    // asked to show, and driven by simulated user actions.
    [[nodiscard]] const HostTrayIconRequest* tray_icon(HostTrayIconId icon_id) const noexcept;
    [[nodiscard]] const std::string& tray_trace() const& noexcept { return tray_trace_; }
    const std::string& tray_trace() const&& = delete;
    // Raises a tray event as a user action would; dropped for icons that are
    // not live.
    void simulate_tray_icon_event(HostTrayIconEvent event);
    // The choice the next show_tray_menu returns; empty dismisses the menu.
    void queue_tray_menu_choice(std::string chosen_id);
    // Desktop notifications, kept as requested while they are in the
    // simulated platform's list (until withdrawn), so tests can read what
    // an application asked to show. Every show and withdrawal appends a
    // line to desktop_notification_trace(): "notification show id=<n>
    // urgency=<low|normal|critical> silent=<0|1> title=<title> text=<text>"
    // and "notification withdraw id=<n>".
    [[nodiscard]] const HostDesktopNotificationRequest* desktop_notification(
        HostDesktopNotificationId notification_id) const noexcept;
    [[nodiscard]] const std::string& desktop_notification_trace() const& noexcept {
        return desktop_notification_trace_;
    }
    const std::string& desktop_notification_trace() const&& = delete;
    // Reports what the user did to a notification, as the platform would;
    // dropped for identities that are not live.
    void simulate_desktop_notification_event(HostDesktopNotificationEvent event);
    // The next show fails with backend_failure, as a service that refused
    // the request would.
    void fail_next_desktop_notification() noexcept { fail_next_desktop_notification_ = true; }
    // The simulated native window's backdrop: what apply_window_backdrop
    // last applied (opaque until then). Every application, accepted or
    // failed, appends "backdrop=<name> accepted=<0|1>" and a newline to
    // backdrop_trace().
    [[nodiscard]] WindowBackdrop native_backdrop() const noexcept { return native_backdrop_; }
    [[nodiscard]] const std::string& backdrop_trace() const& noexcept { return backdrop_trace_; }
    const std::string& backdrop_trace() const&& = delete;
    // The next non-opaque application fails with backend_failure and leaves
    // the native backdrop unchanged, as a native call that failed would.
    void fail_next_backdrop() noexcept { fail_next_backdrop_ = true; }
    // Every non-opaque application fails from now on, as on Wine, whose
    // DWM refuses blur behind.
    void refuse_backdrops() noexcept { refuse_backdrops_ = true; }
    // The simulated platform's corners: apply_window_corners records the
    // preference (native_corner_preference, `system` until then) and
    // answers with the report set for it here (unknown corners until one
    // is set), as a platform that rounds, squares or cannot comply would.
    void set_corner_report(WindowCornerPreference preference, WindowCornerReport report) noexcept;
    [[nodiscard]] WindowCornerPreference native_corner_preference() const noexcept {
        return native_corner_preference_;
    }
    // The simulated window's chrome: every property is supported unless a
    // test narrows the set (set_supported_chrome, as a platform without a
    // taskbar would); apply_window_chrome copies the applied fields into
    // native_chrome() and counts each request.
    [[nodiscard]] WindowChromeFields supported_window_chrome() const noexcept override {
        return supported_chrome_;
    }
    void set_supported_chrome(WindowChromeFields supported) noexcept { supported_chrome_ = supported; }
    [[nodiscard]] const WindowChrome& native_chrome() const noexcept { return native_chrome_; }
    [[nodiscard]] std::uint64_t chrome_requests() const noexcept { return chrome_requests_; }
    // The simulated pointer's relative mode: the last request
    // set_relative_pointer applied (inactive until one), and where the last
    // warp put the pointer (empty until one). Tests then dispatch the
    // samples themselves (HostRelativeMotionEvent).
    [[nodiscard]] const HostRelativePointerRequest& relative_pointer_request() const& noexcept {
        return relative_pointer_request_;
    }
    const HostRelativePointerRequest& relative_pointer_request() const&& = delete;
    [[nodiscard]] std::optional<Point> last_pointer_warp() const noexcept { return last_pointer_warp_; }
    // The addresses open_url accepted, oldest first; nothing is opened.
    [[nodiscard]] const std::vector<std::string>& opened_urls() const& noexcept { return opened_urls_; }
    const std::vector<std::string>& opened_urls() const&& = delete;
    // The simulated print facility, which has a dialog of its own
    // (print_dialog): each job print_sheets accepted, its every sheet
    // rendered at one device pixel a logical unit, oldest first; nothing is
    // printed. After cancel_next_print the next job is cancelled as a user
    // would cancel the dialog (completed false), with nothing rendered.
    struct PrintedJob final {
        std::string title{};
        Size sheet{};
        std::vector<HostImage> sheets{};
    };
    [[nodiscard]] const std::vector<PrintedJob>& printed_jobs() const& noexcept { return printed_jobs_; }
    const std::vector<PrintedJob>& printed_jobs() const&& = delete;
    void cancel_next_print() noexcept { cancel_next_print_ = true; }
    [[nodiscard]] std::size_t page_setups() const noexcept { return page_setups_; }
    // The simulated drag to other programs: start_drag_impl keeps the
    // request (drag_source_request, empty until a drag starts) and the
    // drag runs until the test ends it with the effect a destination took
    // (none for a cancelled drag), as the platform's end would. A test
    // that drives a self-drag dispatches the request's items to the window
    // as DragEvents between the two. The next start fails with
    // backend_failure after fail_next_drag_source, as a platform with no
    // button held would.
    [[nodiscard]] const std::optional<HostDragSourceRequest>& drag_source_request() const& noexcept {
        return drag_source_request_;
    }
    const std::optional<HostDragSourceRequest>& drag_source_request() const&& = delete;
    void finish_drag_source(DragEffect performed_effect);
    void fail_next_drag_source() noexcept { fail_next_drag_source_ = true; }

protected:
    [[nodiscard]] HostMonitorResult query_monitors_impl() override;
    [[nodiscard]] HostServiceStatus set_cursor_impl(CursorKind cursor) override;
    [[nodiscard]] HostServiceStatus set_pointer_capture_impl(
        bool captured, std::uint64_t pointer_id) override;
    [[nodiscard]] HostServiceStatus set_relative_pointer_impl(const HostRelativePointerRequest& request) override;
    [[nodiscard]] HostServiceStatus warp_pointer_impl(Point position) override;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    [[nodiscard]] HostServiceStatus open_url_impl(std::string_view url_utf8) override;
    [[nodiscard]] HostServiceStatus start_drag_impl(std::uint64_t session_id,
                                                    const HostDragSourceRequest& request) override;
    [[nodiscard]] HostPrintResult print_sheets_impl(const HostPrintRequest& request) override;
    [[nodiscard]] HostPrintResult show_page_setup_impl() override;
#endif
#if !defined(GUI_FORMS_HIGH_INTEGRITY) || defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    [[nodiscard]] HostClipboardTextResult read_clipboard_text_impl() override;
    [[nodiscard]] HostServiceStatus write_clipboard_text_impl(
        std::string_view text_utf8) override;
#endif
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    [[nodiscard]] HostClipboardImageResult read_clipboard_image_impl() override;
    [[nodiscard]] HostServiceStatus write_clipboard_image_impl(HostImageView image) override;
    [[nodiscard]] HostServiceStatus show_desktop_notification_impl(
        HostDesktopNotificationId notification_id, const HostDesktopNotificationRequest& request) override;
    void withdraw_desktop_notification_impl(HostDesktopNotificationId notification_id) noexcept override;
#endif
    [[nodiscard]] HostDialogResult show_dialog_impl(
        const HostDialogRequest& request) override;
    [[nodiscard]] bool run_nested_turns_impl(NestedTurnCondition settled, const void* context) override;
    [[nodiscard]] HostServiceStatus play_sound_cue_impl(
        const HostSoundCueRequest& request) override;
    void shutdown_impl() noexcept override;
    [[nodiscard]] HostServiceStatus add_tray_icon_impl(
        HostTrayIconId icon_id, const HostTrayIconRequest& request) override;
    [[nodiscard]] HostServiceStatus update_tray_icon_impl(
        HostTrayIconId icon_id, const HostTrayIconRequest& request) override;
    void remove_tray_icon_impl(HostTrayIconId icon_id) noexcept override;
    [[nodiscard]] HostServiceStatus show_tray_notification_impl(
        HostTrayIconId icon_id, const HostTrayNotificationRequest& request) override;
    [[nodiscard]] HostTrayMenuResult show_tray_menu_impl(
        HostTrayIconId icon_id, const HostTrayMenuRequest& request) override;
    [[nodiscard]] HostServiceStatus apply_window_backdrop_impl(WindowBackdrop backdrop) override;
    [[nodiscard]] HostWindowCornersResult apply_window_corners_impl(WindowCornerPreference preference) override;
    [[nodiscard]] HostWindowChromeResult apply_window_chrome_impl(const WindowChrome& chrome,
                                                                  WindowChromeFields fields) override;

private:
    struct TrayIcon final {
        HostTrayIconId id{};
        HostTrayIconRequest request;
    };
    struct DesktopNotification final {
        HostDesktopNotificationId id{};
        HostDesktopNotificationRequest request;
    };
    std::vector<HostMonitor> monitors_;
    HostRelativePointerRequest relative_pointer_request_{};
    std::optional<Point> last_pointer_warp_{};
    std::vector<std::string> opened_urls_{};
    std::vector<PrintedJob> printed_jobs_{};
    bool cancel_next_print_{};
    std::size_t page_setups_{};
    std::optional<HostDragSourceRequest> drag_source_request_{};
    std::uint64_t drag_source_session_{};
    bool fail_next_drag_source_{};
    // The clipboard's image; absent while it holds none.
    std::optional<HostImage> clipboard_image_;
    std::string clipboard_text_;
    std::uint64_t clipboard_generation_{};
    bool clipboard_has_text_{};
    std::deque<HostDialogResult> dialog_results_;
    DialogHandler dialog_handler_;
    NestedTurn nested_turn_;
    std::size_t nested_loops_{};
    std::string dialog_trace_;
    std::string sound_trace_;
    std::vector<TrayIcon> tray_icons_;
    std::deque<std::string> tray_menu_choices_;
    std::string tray_trace_;
    // In the simulated platform's list, oldest first.
    std::vector<DesktopNotification> desktop_notifications_;
    std::string desktop_notification_trace_;
    bool fail_next_desktop_notification_{};
    WindowBackdrop native_backdrop_{WindowBackdrop::opaque};
    std::string backdrop_trace_;
    bool fail_next_backdrop_{};
    bool refuse_backdrops_{};
    WindowCornerPreference native_corner_preference_{WindowCornerPreference::system};
    WindowChromeFields supported_chrome_{WindowChromeFields::all_bits};
    WindowChrome native_chrome_{};
    std::uint64_t chrome_requests_{};
    // Indexed by WindowCornerPreference.
    std::array<WindowCornerReport, 3> corner_reports_{};
};

} // namespace gui_forms::host

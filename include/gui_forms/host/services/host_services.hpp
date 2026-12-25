#pragma once
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/cursor_image/cursor_image.hpp"

#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/host/printing/host_printing.hpp"
#include "gui_forms/host/cursor_interaction/cursor_interaction.hpp"
#include "gui_forms/presentation/band/window_band.hpp"
#include "gui_forms/window/chrome/window_chrome.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <stxlib/optional.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace gui_forms {

// A corner request's outcome (HostServices::apply_window_corners): the
// status, and what the window's corners are afterwards, which the window's
// band follows. A refused or failed request reports unknown corners.
struct GUI_FORMS_API HostWindowCornersResult final {
    HostServiceStatus status{};
    WindowCornerReport report{};
};

// A chrome request's outcome (HostServices::apply_window_chrome): the
// status, and which of the requested properties the platform applied.
struct GUI_FORMS_API HostWindowChromeResult final {
    HostServiceStatus status{};
    WindowChromeFields applied{};
};

// Where a dialog begun with HostServices::begin_dialog reports: a named
// listener, which the services hold weakly while the dialog runs, so that a
// receiver gone by then hears nothing.
class GUI_FORMS_API HostDialogReceiver {
public:
    HostDialogReceiver() noexcept {}
    virtual ~HostDialogReceiver();
    HostDialogReceiver(const HostDialogReceiver&) = delete;
    HostDialogReceiver& operator=(const HostDialogReceiver&) = delete;
    HostDialogReceiver(HostDialogReceiver&&) = delete;
    HostDialogReceiver& operator=(HostDialogReceiver&&) = delete;

    // The begun dialog's result, once, on the UI thread: accepted with the
    // user's answer, or failed (backend_failure, after_shutdown, or
    // unsupported when the platform's chooser never answered: on X11, no
    // desktop portal).
    virtual void dialog_ended(const HostDialogResult& result) noexcept = 0;
};

// Where HostServices::open_url opens an address. A desktop host always
// hands it to the user's browser or mail program, which opens it in a view
// of its own, so it reads neither. In a browser (the web host) the program
// is itself a page: `this_view` replaces that page with the address, as a
// link without a target does; `new_view` opens it in a new tab, as a link
// with target="_blank" (and rel="noopener") does.
enum class HostUrlPlacement : std::uint8_t {
    new_view,
    this_view,
};

// Portable host-to-platform service seam. The base class owns thread,
// capability, UTF-8, size, accounting, modal-depth, and shutdown policy so
// adapters cannot silently disagree on those contracts.
class GUI_FORMS_API HostServices {
public:
    static constexpr std::size_t maximum_clipboard_text_bytes = 16U * 1024U * 1024U;
    static constexpr std::size_t maximum_dialog_text_bytes = 64U * 1024U;
    static constexpr std::size_t maximum_url_bytes = 8U * 1024U;
    static constexpr std::size_t maximum_dialog_filters = 64U;
    static constexpr std::size_t maximum_dialog_extensions = 64U;
    static constexpr std::size_t maximum_dialog_paths = 64U;
    static constexpr std::size_t maximum_print_sheets = 10000U;
    static constexpr std::size_t maximum_print_title_bytes = 255U;
    // 200 inches in logical units.
    static constexpr double maximum_print_sheet_side = 19200.0;
    static constexpr std::uint32_t maximum_nested_modal_depth = 8U;
    static constexpr std::size_t maximum_tray_icons = 16U;
    static constexpr std::size_t maximum_tray_icon_images = 8U;
    static constexpr std::uint32_t maximum_tray_icon_side = 256U;
    static constexpr std::size_t maximum_tray_tooltip_bytes = 127U;
    static constexpr std::size_t maximum_tray_title_bytes = 63U;
    static constexpr std::size_t maximum_tray_text_bytes = 255U;
    static constexpr std::size_t maximum_tray_menu_items = 64U;
    static constexpr std::size_t maximum_desktop_notification_title_bytes = 255U;
    static constexpr std::size_t maximum_desktop_notification_text_bytes = 1023U;
    // Live notification identities a HostServices keeps; showing one more
    // withdraws the oldest (development bound, not measured capacity).
    static constexpr std::size_t maximum_live_desktop_notifications = 32U;

    explicit HostServices(HostCapabilities capabilities);
    virtual ~HostServices();
    HostServices(const HostServices&) = delete;
    HostServices& operator=(const HostServices&) = delete;

    [[nodiscard]] HostMonitorResult query_monitors();
    [[nodiscard]] CursorCapabilities cursor_capabilities() const noexcept;
    [[nodiscard]] CursorLeaseResult begin_cursor_hidden(Window& window);
    [[nodiscard]] CursorStatus warp_cursor(Window& window, CursorMetrics metrics, Point target);
    // Host lifecycle hooks: revoke before focus/capture loss, detach or close.
    // Cleanup failures remain visible on outstanding leases and this snapshot.
    void revoke_cursor_interaction(CursorError cause = CursorError::revoked) noexcept;
    [[nodiscard]] CursorLeaseSnapshot cursor_interaction_snapshot() const noexcept;
    [[nodiscard]] bool cursor_hidden() const noexcept;
    [[nodiscard]] HostServiceStatus set_cursor(CursorKind cursor);
    // Native failure/unsupported images immediately install fallback. Success
    // then means a usable pointer; it does not promise custom-image support.
    [[nodiscard]] HostServiceStatus set_custom_cursor(CursorImagesPtr images,
        double device_scale, CursorKind fallback = CursorKind::arrow);
    [[nodiscard]] HostServiceStatus set_pointer_capture(
        bool captured, std::uint64_t pointer_id = 1);
    // Relative pointer mode (capability relative_pointer; the window calls
    // it from SurfaceRoot::begin_relative_pointer and its ends). An active
    // request puts the native pointer in `request.mode`; an inactive one
    // gives the ordinary pointer back (shown, free, absolute moves) and is
    // accepted whenever the pointer is in the mode. Refused, changing
    // nothing: unsupported without relative_pointer, or for a confined or
    // locked mode without pointer_confinement; invalid_argument for a mode
    // outside the enumeration or a confine rectangle that is not finite and
    // positive in a confined mode. Shutdown gives the pointer back.
    [[nodiscard]] HostServiceStatus set_relative_pointer(const HostRelativePointerRequest& request);
    // Moves the pointer to `position`, window logical units (capability
    // pointer_warp). invalid_argument for a position that is not finite.
    [[nodiscard]] HostServiceStatus warp_pointer(Point position);
    // Ends the platform input method's open composition, sending nothing
    // more for it (the window calls it when focus leaves the control the
    // composition opened in: that control keeps its marked text as typed,
    // so a commit from the platform would type it twice, into the control
    // that has focus now). No capability: a host with no composition, or
    // none open, does nothing. Window thread.
    void end_composition() noexcept;
    // Hands `url` to the platform, which opens it in the user's browser or
    // mail program (capability open_url); it returns once the platform has
    // the address, not when anything opened. Refused, changing nothing:
    // unsupported without open_url; invalid_argument for an address that
    // is not valid UTF-8, is longer than maximum_url_bytes, holds a space
    // or a control character, or does not begin "https://", "http://"
    // (each with something after it) or "mailto:" (with an address after
    // it). No other scheme reaches the platform: a file, a program or a
    // custom handler is never opened this way. UI thread.
    [[nodiscard]] HostServiceStatus open_url(std::string_view url_utf8);
    // open_url with a placement (HostUrlPlacement), validated and counted
    // the same way. open_url(url) is open_url(url, new_view).
    [[nodiscard]] HostServiceStatus open_url(std::string_view url_utf8, HostUrlPlacement placement);
    [[nodiscard]] HostClipboardTextResult read_clipboard_text();
    [[nodiscard]] HostServiceStatus write_clipboard_text(
        std::string_view text_utf8);
    /// Reads an owned premultiplied BGRA8 image on the creating UI thread.
    /// Successful absence is distinguished by an absent image.
    [[nodiscard]] HostClipboardImageResult read_clipboard_image();
    /// Reads local file references without opening or decoding their contents.
    [[nodiscard]] HostClipboardFilesResult read_clipboard_files();
    // Completion candidates from a host-owned source (TextBox and ComboBox
    // auto-complete). No host adapter supplies any yet: the base
    // implementation reports unsupported. Accepted results are bounded to
    // the request's maximum and to valid, non-empty UTF-8 strings without
    // NUL; anything else is reported as backend_failure with no candidates.
    [[nodiscard]] HostAutoCompleteResult query_auto_complete(
        const HostAutoCompleteRequest& request);
    /// Copies an image to the native clipboard before returning. Does not retain
    /// the borrowed view. Replaces clipboard contents on successful publication.
    [[nodiscard]] HostServiceStatus write_clipboard_image(HostImageView image);
    [[nodiscard]] HostDialogResult show_dialog(
        const HostDialogRequest& request);
    // Begins `request` without waiting for it: accepted when the dialog was
    // begun, after which its result reaches `receiver` (dialog_ended), once.
    // A refusal is the status here and is never delivered. One begun dialog
    // at a time: another meanwhile is modal_limit; a null receiver is
    // invalid_argument.
    // - In a guest build (gui_forms/guest/guest_surface.hpp) this is the one
    //   way to a dialog, for an open-file request only (any other is
    //   unsupported), and show_dialog refuses every request as unsupported,
    //   since a guest runs no loop of its own. The adapter begins the
    //   platform's chooser and returns: a sheet on the parent's window
    //   (macOS), the XDG desktop portal's FileChooser (X11), the shell's
    //   dialog owned by the root window (Windows, which still runs the
    //   shell's own modal loop before begin_dialog returns).
    // - Elsewhere the dialog runs as show_dialog runs it, and the receiver
    //   hears its result before begin_dialog returns.
    [[nodiscard]] HostServiceStatus begin_dialog(const HostDialogRequest& request,
                                                 std::shared_ptr<HostDialogReceiver> receiver);
    // Prints `request.source`'s sheets through the host's print facility
    // (capability printing) and returns when the job is handed to it or
    // the user cancelled the host's dialog (completed false). With
    // print_dialog the facility asks for the printer, copies and paper
    // itself; without it the request's settings say them, and are kept as
    // print_settings() once the job is handed over. Refused, printing
    // nothing: unsupported without printing (always in a high-integrity
    // build); invalid_argument for no source, a sheet count of 0 or above
    // maximum_print_sheets, a sheet size that is not finite and positive or
    // is above maximum_print_sheet_side, or (without print_dialog) settings
    // valid_print_settings refuses; invalid_utf8 or too_large for a title
    // that is not valid UTF-8 or is above maximum_print_title_bytes;
    // backend_failure when the facility fails or a sheet does not render.
    // UI thread.
    [[nodiscard]] HostPrintResult print_sheets(const HostPrintRequest& request);
    // The host's page setup dialog (capability print_dialog); what it sets
    // applies to the next print_sheets. completed is whether it was
    // accepted. Unsupported without print_dialog: PrintDialog asks in its
    // panel there.
    [[nodiscard]] HostPrintResult show_page_setup();
    // The printers the host's facility names (capability printing, without
    // print_dialog: `lp`'s, from `lpstat -a`). Unsupported elsewhere.
    [[nodiscard]] HostPrintersResult list_printers();
    // The settings the last job without the host's dialog printed with,
    // or the defaults; PrintDialog's panel starts from them.
    [[nodiscard]] const HostPrintSettings& print_settings() const noexcept { return print_settings_; }
    // Keeps `settings` as print_settings() (the panel's page setup). False,
    // keeping nothing, for settings valid_print_settings refuses.
    bool remember_print_settings(const HostPrintSettings& settings);
    [[nodiscard]] HostServiceStatus play_sound_cue(
        const HostSoundCueRequest& request);
    [[nodiscard]] std::chrono::nanoseconds
    sound_cue_coalescing_window() const noexcept {
        return std::chrono::nanoseconds(
            snapshot_.sound_coalescing_window_nanoseconds);
    }
    // A zero interval disables burst coalescing. The upper bound prevents a
    // theme or consumer setting from suppressing a semantic cue indefinitely.
    [[nodiscard]] HostServiceStatus set_sound_cue_coalescing_window(
        std::chrono::nanoseconds window);
    // Notification-area icons (capability notification_area). The base class
    // assigns identities, validates images and text, bounds the icon count
    // and removes every live icon at shutdown, so adapters agree on those
    // rules. An unknown or removed identity is an invalid_argument.
    [[nodiscard]] HostTrayIconResult add_tray_icon(const HostTrayIconRequest& request);
    [[nodiscard]] HostServiceStatus update_tray_icon(HostTrayIconId icon_id,
                                                     const HostTrayIconRequest& request);
    [[nodiscard]] HostServiceStatus remove_tray_icon(HostTrayIconId icon_id);
    // Capability notification_area_messages.
    [[nodiscard]] HostServiceStatus show_tray_notification(
        HostTrayIconId icon_id, const HostTrayNotificationRequest& request);
    // Capability notification_area_menus. Shows a native menu at the icon and
    // returns when it closes, as show_dialog does.
    [[nodiscard]] HostTrayMenuResult show_tray_menu(HostTrayIconId icon_id,
                                                    const HostTrayMenuRequest& request);
    // Raised on the UI thread for each user action on a live tray icon.
    [[nodiscard]] Event<const HostTrayIconEvent&>& tray_icon_events() noexcept {
        return tray_icon_events_;
    }
    [[nodiscard]] bool tray_icon_live(HostTrayIconId icon_id) const noexcept;
    // Starts a drag of `request.items` to other programs (capability
    // typed_drag_source); the program's own windows are destinations too.
    // Call it while handling a pointer press or move with a button held
    // down, as the drag follows that button. Refused, starting nothing:
    // unsupported without typed_drag_source; invalid_argument for items
    // outside the bounds HostDragSourceRequest states or for allowed
    // effects that are none or hold an unknown bit; modal_limit while
    // another drag from these services runs; backend_failure when the
    // platform refuses (no button held, no pointer event to start from).
    // An accepted drag ends exactly once, through drag_source_ended. On
    // Windows (DoDragDrop) and X11 (the XDND source's loop) the drag runs a
    // modal loop and ends before start_drag returns; on macOS it ends later,
    // from the run loop. The platform takes the press's release; on macOS
    // and X11 the window receives it right after the end is reported, so
    // pressed and capture state end as after any press (Windows ends the
    // capture with WM_CAPTURECHANGED). UI thread.
    [[nodiscard]] HostDragSourceResult start_drag(const HostDragSourceRequest& request);
    // Raised on the UI thread once for each accepted start_drag.
    [[nodiscard]] Event<const HostDragSourceEnd&>& drag_source_ended() noexcept {
        return drag_source_ended_;
    }
    // Whether a drag from these services is running.
    [[nodiscard]] bool drag_source_active() const noexcept { return active_drag_source_ != 0U; }
    // Desktop notifications (capability desktop_notifications), shown by
    // the platform's notification service outside the application's
    // windows. show_desktop_notification hands the request to the platform
    // and returns its identity, assigned from 1 and never reused by this
    // HostServices; the platform may still refuse it later, which arrives
    // as a `failed` event. Refused, changing nothing: unsupported without
    // the capability (always in a high-integrity build, which compiles the
    // service out); too_large for a title or text past its maximum;
    // invalid_utf8 for either not valid UTF-8; invalid_argument for empty
    // text, a NUL, or an urgency outside the enumeration; backend_failure
    // when the platform's service could not take it. With
    // maximum_live_desktop_notifications live, the oldest is withdrawn
    // first. UI thread.
    [[nodiscard]] HostDesktopNotificationResult show_desktop_notification(
        const HostDesktopNotificationRequest& request);
    // Takes a live notification back from the platform's list, raising no
    // event. invalid_argument for an identity that is not live.
    [[nodiscard]] HostServiceStatus withdraw_desktop_notification(HostDesktopNotificationId notification_id);
    // Whether the identity is shown and not yet activated, dismissed, failed
    // or withdrawn. Shutdown forgets every identity and leaves the
    // notifications in the platform's list, as platforms keep them.
    [[nodiscard]] bool desktop_notification_live(HostDesktopNotificationId notification_id) const noexcept;
    // Raised on the UI thread, once per live notification, when it is
    // activated, dismissed or fails; the identity is no longer live when
    // the event is raised.
    [[nodiscard]] Event<const HostDesktopNotificationEvent&>& desktop_notification_events() noexcept {
        return desktop_notification_events_;
    }
    // Raised on the UI thread when the user asks for help in an open message
    // dialog (its Help button, or F1 where the host's dialog takes it), with
    // the dialog's request identity; the dialog stays open. Handlers run
    // inside the host's modal loop: they may open other windows but cannot
    // close the dialog.
    [[nodiscard]] Event<const HostDialogHelpEvent&>& dialog_help_requested() noexcept {
        return dialog_help_requested_;
    }
    // Adapters report a help request in an open dialog here. Dropped (false)
    // off the UI thread, after shutdown, and for a request that is not an
    // open dialog's.
    bool publish_dialog_help(const HostDialogHelpEvent& event);
    // Applies a window's backdrop grant to the native window.
    // The window calls it only when its granted backdrop changes. `opaque`
    // needs no capability, and an adapter must not fail it; `transparent`
    // needs transparent_windows, and the two materials window_backdrops. A
    // refused or failed request leaves the native window as it was.
    [[nodiscard]] HostServiceStatus apply_window_backdrop(WindowBackdrop backdrop);
    // Asks the platform to shape the window's corners (capability
    // window_corners) and reports what they are afterwards. Refused as
    // unsupported, with unknown corners, without the capability; refused as
    // invalid_argument for a value outside the enumeration. A platform that
    // cannot comply (it rounds regardless, or cannot round) reports its
    // actual corners with `complied` false.
    [[nodiscard]] HostWindowCornersResult apply_window_corners(WindowCornerPreference preference);
    // Colors the platform's own window border (Windows 11:
    // DWMWA_BORDER_COLOR), or restores the system's color for none. The
    // automation's in-use sign joins it while a model drives the window
    // (MCP round 1). Refused as unsupported where the platform draws no
    // colored border of its own (the default), as wrong_thread off the UI
    // thread and after_shutdown once shut down; a refusal leaves the border
    // as it was.
    [[nodiscard]] HostServiceStatus apply_system_border_colour(stxlib::Optional<Color> colour);
    // Applies the named chrome properties of `chrome` to the window
    // (Window's chrome properties): applied lists those the platform
    // honored; the others leave the native window as it was. Any value
    // passes through as given (Window validates); refused as invalid_argument
    // for a field outside WindowChromeFields, wrong_thread off the UI
    // thread, after_shutdown once shut down. No capability bit: what each
    // host can do is supported_window_chrome.
    [[nodiscard]] HostWindowChromeResult apply_window_chrome(const WindowChrome& chrome, WindowChromeFields fields);
    // The chrome properties this host applies; none unless the adapter says
    // so.
    [[nodiscard]] virtual WindowChromeFields supported_window_chrome() const noexcept;
    void shutdown() noexcept;

    [[nodiscard]] HostServicesSnapshot snapshot() const;
    // Whether the host offers `capability`, read without copying the
    // snapshot: a capability probe that cannot fail.
    [[nodiscard]] bool supports(HostCapability capability) const noexcept;
    // Raised as a dialog's modal loop is entered and left (show_dialog). An
    // observer's std::exception fails that dialog with backend_failure, and
    // the modal state still unwinds; any other exception ends the process.
    [[nodiscard]] Event<const HostModalTransition&>& modal_changed() noexcept {
        return modal_changed_;
    }
    // The host's locale as last reported: the capabilities' locale at
    // construction, then each change publish_host_locale accepted (the
    // portable default while the host reports none).
    [[nodiscard]] const HostLocale& host_locale() const noexcept { return snapshot_.capabilities.locale; }
    // Raised on the UI thread when the host reports that the user changed
    // their locale or language preferences (macOS
    // NSCurrentLocaleDidChangeNotification, Windows WM_SETTINGCHANGE
    // "intl", the browser's languagechange), after host_locale() holds the
    // new record, with it. Once per change: a report equal to the last is
    // not raised. HostSession passes it to the window's resources
    // (ApplicationResources::host_locale_changed).
    [[nodiscard]] Event<const HostLocale&>& host_locale_changed() noexcept { return host_locale_changed_; }

protected:
    [[nodiscard]] virtual CursorCapabilities cursor_capabilities_impl() const noexcept;
    [[nodiscard]] virtual CursorStatus cursor_authority_impl(const Window& window, bool require_pointer) const noexcept;
    [[nodiscard]] virtual CursorStatus hide_cursor_impl() noexcept;
    [[nodiscard]] virtual CursorStatus restore_cursor_impl() noexcept;
    [[nodiscard]] virtual CursorStatus warp_cursor_impl(std::int32_t client_x, std::int32_t client_y) noexcept;
    [[nodiscard]] virtual HostMonitorResult query_monitors_impl() = 0;
    [[nodiscard]] virtual HostServiceStatus set_cursor_impl(CursorKind cursor) = 0;
    [[nodiscard]] virtual HostServiceStatus set_custom_cursor_impl(
        const CursorImagesPtr& images, const CursorImage& image);
    [[nodiscard]] virtual HostServiceStatus set_pointer_capture_impl(
        bool captured, std::uint64_t pointer_id) = 0;
    // Called with a validated request whose capabilities the host
    // advertises. An inactive request must give the pointer back even when
    // it reports a failure. The defaults refuse as unsupported.
    [[nodiscard]] virtual HostServiceStatus set_relative_pointer_impl(const HostRelativePointerRequest& request);
    [[nodiscard]] virtual HostServiceStatus warp_pointer_impl(Point position);
    // Discards the platform's open composition with no result sent; marked
    // text the host keeps is cleared first, so an end notice the platform
    // sends afterwards finds none. The default does nothing.
    virtual void end_composition_impl() noexcept;
    // A high-integrity build (cmake/HighIntegrity.cmake) has none of the
    // hooks below up to show_dialog_impl, so no adapter compiles them: the
    // public entries refuse as unsupported (the capabilities are not
    // reported). Clipboard text stays with its allowance.
#if !defined(GUI_FORMS_HIGH_INTEGRITY)

    // Called with an address open_url validated, on a host that advertises
    // open_url. The default refuses as unsupported.
    [[nodiscard]] virtual HostServiceStatus open_url_impl(std::string_view url_utf8);
    // The placed form, called with an address open_url validated. The
    // default ignores the placement and calls open_url_impl, which is right
    // for a host whose addresses always open outside the program; a host
    // where the program is a page (the surface manager, for the web host)
    // overrides it.
    [[nodiscard]] virtual HostServiceStatus open_url_placed_impl(std::string_view url_utf8,
                                                                 HostUrlPlacement placement);
#endif
#if !defined(GUI_FORMS_HIGH_INTEGRITY) || defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    [[nodiscard]] virtual HostClipboardTextResult read_clipboard_text_impl() = 0;
    [[nodiscard]] virtual HostServiceStatus write_clipboard_text_impl(
        std::string_view text_utf8) = 0;
#endif
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    [[nodiscard]] virtual HostClipboardImageResult read_clipboard_image_impl();
    [[nodiscard]] virtual HostClipboardFilesResult read_clipboard_files_impl();
    [[nodiscard]] virtual HostAutoCompleteResult query_auto_complete_impl(
        const HostAutoCompleteRequest& request);
    [[nodiscard]] virtual HostServiceStatus write_clipboard_image_impl(HostImageView image);
    // Desktop notification adapters: called with a validated request and
    // the identity the base class assigned, on a host that advertises
    // desktop_notifications. The defaults refuse as unsupported. Withdraw
    // must not fail in a way that leaves the notification in the platform's
    // list where the platform can take it back.
    [[nodiscard]] virtual HostServiceStatus show_desktop_notification_impl(
        HostDesktopNotificationId notification_id, const HostDesktopNotificationRequest& request);
    virtual void withdraw_desktop_notification_impl(HostDesktopNotificationId notification_id) noexcept;
#endif
    [[nodiscard]] virtual HostDialogResult show_dialog_impl(
        const HostDialogRequest& request) = 0;
    // A guest build's begin (begin_dialog), with a validated open-file
    // request: begins the platform's chooser and reports its end through
    // end_dialog, later or before it returns; a refusal is its status, and
    // then nothing is reported. The default shows the dialog through
    // show_dialog_impl and reports at once.
    [[nodiscard]] virtual HostServiceStatus begin_dialog_impl(const HostDialogRequest& request);
    // The begun dialog whose identity `result` carries ended: checked against
    // its request, counted, and delivered to its receiver. Dropped for any
    // other identity (ended already, or never begun). UI thread.
    void end_dialog(HostDialogResult result) noexcept;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Printing adapters: called with a validated request on a host that
    // advertises printing (settings validated too without print_dialog),
    // on the UI thread. The defaults refuse as unsupported.
    [[nodiscard]] virtual HostPrintResult print_sheets_impl(const HostPrintRequest& request);
    // Called on a host that advertises print_dialog.
    [[nodiscard]] virtual HostPrintResult show_page_setup_impl();
    // Called on a host that advertises printing without print_dialog.
    [[nodiscard]] virtual HostPrintersResult list_printers_impl();
#endif
    // A model's virtual dialog (show_dialog during a model's call: the
    // request is the model's to answer and no native panel is shown) waits
    // here: the adapter runs its event loop nested, as its modal dialogs'
    // loops do, so posted work (the answer), timers and painting go on,
    // until `settled(context)` is true or the run is quitting. The user's
    // input meanwhile goes through the native input gate
    // (session_directory.hpp's native_input_held), as it does over a native
    // dialog. True when it ran its turns; the default runs none and answers
    // false, and the dialog is cancelled, which the model's reply says.
    using NestedTurnCondition = bool (*)(const void* context) noexcept;
    [[nodiscard]] virtual bool run_nested_turns_impl(NestedTurnCondition settled, const void* context);
    [[nodiscard]] virtual HostServiceStatus play_sound_cue_impl(
        const HostSoundCueRequest& request) = 0;
    virtual void shutdown_impl() noexcept {}
    // Starts the platform drag for start_drag, which has validated the
    // request and assigned `session_id`; the adapter reports its end through
    // publish_drag_source_end. The default refuses as unsupported.
    [[nodiscard]] virtual HostServiceStatus start_drag_impl(std::uint64_t session_id,
                                                            const HostDragSourceRequest& request);
    // Tray adapters: called with a validated request and an identity the base
    // class assigned. The defaults refuse as unsupported.
    [[nodiscard]] virtual HostServiceStatus add_tray_icon_impl(
        HostTrayIconId icon_id, const HostTrayIconRequest& request);
    [[nodiscard]] virtual HostServiceStatus update_tray_icon_impl(
        HostTrayIconId icon_id, const HostTrayIconRequest& request);
    // Must not fail in a way that leaves the icon shown; called at shutdown.
    virtual void remove_tray_icon_impl(HostTrayIconId icon_id) noexcept;
    [[nodiscard]] virtual HostServiceStatus show_tray_notification_impl(
        HostTrayIconId icon_id, const HostTrayNotificationRequest& request);
    [[nodiscard]] virtual HostTrayMenuResult show_tray_menu_impl(
        HostTrayIconId icon_id, const HostTrayMenuRequest& request);
    // Called with a backdrop whose capability the host advertises. The
    // default accepts `opaque`, which needs nothing native, and refuses the
    // rest as unsupported.
    [[nodiscard]] virtual HostServiceStatus apply_window_backdrop_impl(WindowBackdrop backdrop);
    // Called with a known preference when the host advertises
    // window_corners. The default refuses as unsupported with unknown
    // corners.
    [[nodiscard]] virtual HostWindowCornersResult apply_window_corners_impl(WindowCornerPreference preference);
    // Called on the UI thread before shutdown. The default refuses as
    // unsupported.
    [[nodiscard]] virtual HostServiceStatus apply_system_border_colour_impl(stxlib::Optional<Color> colour);
    // Called with fields the host supports (supported_window_chrome), at
    // least one. The default applies nothing.
    [[nodiscard]] virtual HostWindowChromeResult apply_window_chrome_impl(const WindowChrome& chrome,
                                                                          WindowChromeFields fields);
    // Adapters report the user's locale, read again after the platform said
    // it changed, here on the UI thread. A record valid_host_locale refuses,
    // one equal to host_locale(), a report off the UI thread and one after
    // shutdown are dropped; otherwise the capabilities take it (and report
    // HostCapability::locale) and host_locale_changed is raised. Returns
    // whether it was taken.
    bool publish_host_locale(const HostLocale& locale);
    // Adapters report native tray events here, on the UI thread. Events for
    // identities that are not live are dropped.
    void publish_tray_icon_event(const HostTrayIconEvent& event);
    // Adapters report the end of the drag start_drag_impl started here.
    // Dropped off the UI thread and for an identity that is not the running
    // drag's; a performed effect outside the drag's allowed effects is
    // reported as none. Ends the drag before raising drag_source_ended, so
    // a handler may start another.
    void publish_drag_source_end(const HostDragSourceEnd& event);
    // Adapters report what became of a desktop notification here, on the
    // UI thread. The identity stops being live before the event is raised;
    // events for identities that are not live are dropped (a second report,
    // or one for a withdrawn notification).
    void publish_desktop_notification_event(const HostDesktopNotificationEvent& event);

private:
    friend class CursorHiddenLease;
    [[nodiscard]] CursorStatus release_cursor_lease(CursorLeaseState& state) noexcept;
    [[nodiscard]] CursorStatus validate_cursor_request(const Window& window) const noexcept;
    std::shared_ptr<CursorLeaseState> cursor_lease_{};
    [[nodiscard]] HostServiceStatus validate_request(
        HostCapability capability) noexcept;
    [[nodiscard]] HostServiceStatus validate_tray_icon_request(
        const HostTrayIconRequest& request) const noexcept;
    [[nodiscard]] HostServiceStatus reject(HostServiceError error) noexcept;

    CursorImagesPtr prepared_cursor_images_;
    CursorImage prepared_cursor_;
    double prepared_request_scale_{};
    CursorImagesPtr active_cursor_images_;
    CursorImagesPtr failed_cursor_images_;
    double active_cursor_scale_{};
    double failed_cursor_scale_{};
    bool cursor_applied_{};
    ThreadId ui_thread_;
    HostServicesSnapshot snapshot_;
    Event<const HostModalTransition&> modal_changed_;
    Event<const HostLocale&> host_locale_changed_;
    std::vector<std::uint64_t> modal_stack_;
    stxlib::Optional<HostSoundCue> last_sound_cue_;
    std::uint64_t last_sound_timestamp_{};
    // Live tray icon identities, in creation order; identities are never reused.
    std::vector<HostTrayIconId> tray_icons_;
    // The value the next added icon's identity takes.
    std::uint64_t next_tray_icon_id_{1U};
    Event<const HostTrayIconEvent&> tray_icon_events_;
    // Live desktop notification identities, oldest first; never reused.
    std::vector<HostDesktopNotificationId> desktop_notifications_;
    // The value the next shown notification's identity takes.
    std::uint64_t next_desktop_notification_id_{1U};
    Event<const HostDesktopNotificationEvent&> desktop_notification_events_;
    Event<const HostDialogHelpEvent&> dialog_help_requested_;
    // The running drag's identity and allowed effects (zero and none when
    // no drag runs), and the identity the next drag takes.
    std::uint64_t active_drag_source_{};
    DragEffect active_drag_effects_{DragEffect::none};
    std::uint64_t next_drag_source_{1U};
    Event<const HostDragSourceEnd&> drag_source_ended_;
    HostPrintSettings print_settings_{};
    // Whether a print job or page setup of these services runs (the host's
    // dialog is modal; a second request meanwhile is refused).
    bool printing_{};
    // The dialog begin_dialog began, until it ends: its request, which the
    // result is checked against, and its receiver.
    struct BegunDialog final {
        HostDialogRequest request;
        std::weak_ptr<HostDialogReceiver> receiver;
    };
    std::optional<BegunDialog> begun_dialog_{};
};

} // namespace gui_forms

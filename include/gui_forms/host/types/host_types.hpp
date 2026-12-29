#pragma once

#include "gui_forms/detail/lifetime_attributes.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/host/compositor/window_backdrop.hpp"
#include "gui_forms/host/types/native_window_state/native_window_state.hpp"
#include "gui_forms/host/image/host_image.hpp"
#include "gui_forms/events.hpp"
#include "gui_forms/host/types/host_capabilities/host_capabilities.hpp"
#include "gui_forms/host/types/host_lifecycle_phase/host_lifecycle_phase.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"
#include "gui_forms/host/types/host_services_snapshot/host_services_snapshot.hpp"
#include "gui_forms/host/types/host_session_snapshot/host_session_snapshot.hpp"
#include "gui_forms/layout/viewport_fit/viewport_fit.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/presentation/input_settings.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

class Window;

// Portable result for a host's non-client drag decision. The retained target
// remains authoritative: an authored drag backdrop is draggable only while it
// is the exact hit-test winner, so an interactive descendant keeps ordinary
// pointer input without a platform-specific exclusion rectangle.
enum class WindowChromeHitRole : std::uint8_t {
    client,
    drag_region,
};

struct GUI_FORMS_API WindowChromeHit final {
    WindowChromeHitRole role{WindowChromeHitRole::client};
    std::string target_stable_id;
    std::string matched_drag_region_id;

    [[nodiscard]] bool begins_native_drag() const noexcept {
        return role == WindowChromeHitRole::drag_region;
    }
};

enum class WindowChromeRegionError : std::uint8_t {
    none,
    empty_id,
    duplicate_id,
    unresolved_id,
};

struct GUI_FORMS_API WindowChromeRegionValidation final {
    WindowChromeRegionError error{WindowChromeRegionError::none};
    std::size_t index{};
    std::string stable_id;

    [[nodiscard]] bool accepted() const noexcept {
        return error == WindowChromeRegionError::none;
    }
};

[[nodiscard]] GUI_FORMS_API WindowChromeRegionValidation validate_window_chrome_drag_regions(
    const Window& window, std::span<const std::string> drag_region_ids);

[[nodiscard]] GUI_FORMS_API WindowChromeHit resolve_window_chrome_hit(
    Window& window, Point position,
    std::span<const std::string> drag_region_ids);

struct GUI_FORMS_API HostMonitor final {
    std::string id;
    Rect frame;
    Rect work_area;
    double scale{1.0};
    bool primary{};

    friend bool operator==(const HostMonitor& left,
                           const HostMonitor& right) noexcept(noexcept(
        left.id == right.id && left.frame == right.frame &&
        left.work_area == right.work_area && left.scale == right.scale &&
        left.primary == right.primary)) {
        return left.id == right.id && left.frame == right.frame &&
               left.work_area == right.work_area && left.scale == right.scale &&
               left.primary == right.primary;
    }
};

enum class HostServiceError : std::uint8_t {
    none,
    unsupported,
    wrong_thread,
    invalid_argument,
    invalid_utf8,
    too_large,
    modal_limit,
    backend_failure,
    after_shutdown,
};

struct GUI_FORMS_API HostServiceStatus final {
    HostServiceError error{HostServiceError::none};

    [[nodiscard]] bool accepted() const noexcept {
        return error == HostServiceError::none;
    }
};

// Semantic one-shot cues. Controls never select native files or platform
// sound identifiers; adapters map these meanings to their local presentation.
enum class HostSoundCue : std::uint8_t {
    notification,
    success,
    warning,
    error,
    operation_complete,
};

struct GUI_FORMS_API HostSoundCueRequest final {
    HostSoundCue cue{HostSoundCue::notification};
    double gain{1.0};
    // Caller-supplied monotonic time makes coalescing reproducible headlessly.
    std::uint64_t timestamp_nanoseconds{};
};

struct GUI_FORMS_API HostMonitorResult final {
    HostServiceStatus status;
    std::vector<HostMonitor> monitors;
};

struct GUI_FORMS_API HostClipboardTextResult final {
    HostServiceStatus status;
    std::string text_utf8;
    std::uint64_t generation{};
    bool has_text{};
};

// A clipboard image read: the image and the clipboard generation it was read
// at, no image at that generation, or a failure. One alternative per state
// (house form for results).
class GUI_FORMS_API HostClipboardImageResult final {
public:
    // The clipboard's image, read at a clipboard generation.
    [[nodiscard]] static HostClipboardImageResult image_read(HostImage image, std::uint64_t generation) noexcept {
        HostClipboardImageResult result{ImageRead{std::move(image), generation}};
        return result;
    }
    // The clipboard held no image at this generation.
    [[nodiscard]] static HostClipboardImageResult nothing_read(std::uint64_t generation) noexcept {
        HostClipboardImageResult result{NothingRead{generation}};
        return result;
    }
    // A failed read. `none` is no failure, so it is read as `backend_failure`.
    [[nodiscard]] static HostClipboardImageResult failed(HostServiceError error) noexcept {
        const HostServiceError reason = error == HostServiceError::none ? HostServiceError::backend_failure : error;
        HostClipboardImageResult result{Failed{reason}};
        return result;
    }

    [[nodiscard]] HostServiceStatus status() const noexcept {
        const Failed* const failure = std::get_if<Failed>(&state_);
        const HostServiceStatus status{failure != nullptr ? (*failure).error : HostServiceError::none};
        return status;
    }
    // The clipboard's image; null when the clipboard holds none or the read
    // failed.
    [[nodiscard]] const HostImage* image() const noexcept {
        const ImageRead* const read = std::get_if<ImageRead>(&state_);
        const HostImage* const found = read != nullptr ? &(*read).image : nullptr;
        return found;
    }
    // The clipboard generation read at; 0 for a failed read.
    [[nodiscard]] std::uint64_t generation() const noexcept {
        const ImageRead* const read = std::get_if<ImageRead>(&state_);
        const NothingRead* const empty = std::get_if<NothingRead>(&state_);
        std::uint64_t generation = 0U;
        if (read != nullptr) {
            generation = (*read).generation;
        }
        if (empty != nullptr) {
            generation = (*empty).generation;
        }
        return generation;
    }
    // Moves the image out of a result the caller is finished with
    // (`std::move(result).release_image()`), so a paste keeps the pixels
    // without copying them; empty when the result holds no image.
    [[nodiscard]] std::optional<HostImage> release_image() && noexcept {
        ImageRead* const read = std::get_if<ImageRead>(&state_);
        std::optional<HostImage> released{};
        if (read != nullptr) {
            released.emplace(std::move((*read).image));
        }
        return released;
    }

private:
    struct ImageRead final {
        HostImage image{};
        std::uint64_t generation{};
    };
    struct NothingRead final {
        std::uint64_t generation{};
    };
    struct Failed final {
        HostServiceError error{HostServiceError::backend_failure};
    };
    // A throwing move would leave the variant valueless, a state no query
    // describes.
    static_assert(std::is_nothrow_move_constructible_v<ImageRead>);
    static_assert(std::is_nothrow_move_assignable_v<ImageRead>);

    explicit HostClipboardImageResult(ImageRead read) noexcept : state_(std::move(read)) {}
    explicit HostClipboardImageResult(NothingRead empty) noexcept : state_(empty) {}
    explicit HostClipboardImageResult(Failed failure) noexcept : state_(failure) {}

    std::variant<ImageRead, NothingRead, Failed> state_;
};

// File-manager copies carry local file references as well as optional icon
// bitmaps. Consumers choose their own codecs and must prefer these references
// when their command imports the file's contents.
struct GUI_FORMS_API HostClipboardFilesResult final {
    HostServiceStatus status;
    std::vector<std::string> paths_utf8;
    std::uint64_t generation{};
};

// Completion candidates a host may own (Windows Forms' AutoCompleteSource
// values FileSystem to AllSystemSources). No host adapter supplies them yet.
enum class HostAutoCompleteSource : std::uint8_t {
    file_system,
    file_system_directories,
    history_list,
    recently_used_list,
    all_url,
    all_system_sources,
};

// `prefix_utf8` is borrowed for the call. A host returns at most
// `maximum_candidates` strings, each valid UTF-8, in its own order.
struct GUI_FORMS_API HostAutoCompleteRequest final {
    HostAutoCompleteSource source{HostAutoCompleteSource::file_system};
    std::string_view prefix_utf8{};
    std::size_t maximum_candidates{256U};
};

struct GUI_FORMS_API HostAutoCompleteResult final {
    HostServiceStatus status;
    std::vector<std::string> candidates_utf8;
};

enum class HostDialogOutcome : std::uint8_t {
    accepted,
    cancelled,
};

// A message box's buttons, each set in its order on Windows: OK; OK,
// Cancel; Yes, No; Yes, No, Cancel; Retry, Cancel; Abort, Retry, Ignore;
// Cancel, Try Again, Continue.
enum class HostMessageButtons : std::uint8_t {
    ok,
    ok_cancel,
    yes_no,
    yes_no_cancel,
    retry_cancel,
    abort_retry_ignore,
    cancel_try_continue,
};

enum class HostMessageIcon : std::uint8_t {
    none,
    information,
    warning,
    error,
    question,
};

enum class HostDialogChoice : std::uint8_t {
    none,
    ok,
    cancel,
    yes,
    no,
    retry,
    abort,
    ignore,
    try_again,
    // `continue` is a keyword.
    continue_,
    // A message dialog's Help button, only ever as the default choice of a
    // request with help_button: pressing it asks for help and never closes
    // the dialog, so it is never a result.
    help,
};

struct GUI_FORMS_API HostFileDialogFilter final {
    std::string label;
    std::vector<std::string> extensions;

    friend bool operator==(const HostFileDialogFilter& left,
                           const HostFileDialogFilter& right) noexcept(noexcept(
        left.label == right.label && left.extensions == right.extensions)) {
        return left.label == right.label &&
               left.extensions == right.extensions;
    }
};

struct GUI_FORMS_API HostMessageDialogRequest final {
    std::string title;
    std::string message;
    HostMessageButtons buttons{HostMessageButtons::ok};
    HostMessageIcon icon{HostMessageIcon::none};
    HostDialogChoice default_choice{HostDialogChoice::ok};
    // Windows Forms' MessageBoxOptions: the text aligned to the right, and
    // read right to left (with the caption and the box mirrored where the
    // host can). Presentation only: an adapter that cannot honor one shows
    // the box as without it (see show_message_box).
    bool right_align{};
    bool rtl_reading{};
    // Windows Forms' displayHelpButton: a Help button after the set's
    // buttons. Pressing it, or F1 where the host's dialog takes it, reports
    // a HostDialogHelpEvent and leaves the dialog open.
    bool help_button{};
    // The picture GUI.Forms draws for `icon` (the stock icon set, exhibit
    // gap E10; stock_alert_icon_image), at the owner window's scale. A host
    // that can put its own image in the dialog shows it in place of its
    // system icon (the AppKit and Win32 hosts do); one that cannot keeps
    // its system icon for `icon` (the X11 host). Empty for no icon.
    std::optional<HostImage> icon_image{};
};

// The user asked for help in an open message dialog: its Help button, or
// F1. The dialog stays open.
struct GUI_FORMS_API HostDialogHelpEvent final {
    std::uint64_t request_id{};
    bool keyboard_initiated{};
};

struct GUI_FORMS_API HostOpenFileDialogRequest final {
    std::string title;
    std::string initial_directory;
    std::string suggested_name;
    std::vector<HostFileDialogFilter> filters;
    bool allow_multiple{};
    // The filter the dialog starts with, an index into `filters`; zero when
    // there are none.
    std::size_t initial_filter{};
    // Windows Forms' CheckFileExists and CheckPathExists: accept only an
    // existing file, and only a name in an existing folder. An adapter whose
    // dialog always requires both (macOS's NSOpenPanel) ignores false.
    bool check_file_exists{true};
    bool check_path_exists{true};
};

struct GUI_FORMS_API HostSaveFileDialogRequest final {
    std::string title;
    std::string initial_directory;
    std::string suggested_name;
    std::string default_extension;
    std::vector<HostFileDialogFilter> filters;
    bool confirm_overwrite{true};
    // The filter the dialog starts with, an index into `filters`; zero when
    // there are none.
    std::size_t initial_filter{};
    // Windows Forms' CheckFileExists, CheckPathExists and CreatePrompt:
    // accept only an existing file; accept only a name in an existing
    // folder (macOS's NSSavePanel always requires one and ignores false);
    // ask before accepting a file that does not exist yet. A refused name
    // leaves the dialog open (or shows it again) with the name kept.
    bool check_file_exists{};
    bool check_path_exists{true};
    bool create_prompt{};
};

struct GUI_FORMS_API HostFolderDialogRequest final {
    std::string title;
    std::string initial_directory;
};

struct GUI_FORMS_API HostColorDialogRequest final {
    std::string title;
    std::uint32_t initial_rgba{0x000000FFU};
    bool allow_alpha{};
};

using HostDialogRequestPayload = std::variant<
    HostMessageDialogRequest,
    HostOpenFileDialogRequest,
    HostSaveFileDialogRequest,
    HostFolderDialogRequest,
    HostColorDialogRequest>;

struct GUI_FORMS_API HostDialogRequest final {
    std::uint64_t request_id{};
    // Portable stable identity for the logical owner. An empty value means the
    // application's active top-level window; it is never a native handle.
    std::string owner_id;
    HostDialogRequestPayload payload;
};

struct GUI_FORMS_API HostMessageDialogResult final {
    HostDialogOutcome outcome{HostDialogOutcome::cancelled};
    HostDialogChoice choice{HostDialogChoice::none};
};

struct GUI_FORMS_API HostPathDialogResult final {
    HostDialogOutcome outcome{HostDialogOutcome::cancelled};
    std::vector<std::string> paths;
    // For an accepted file dialog, the request's filter selected when the
    // user accepted, an index into its `filters`; none when the request had
    // no filters, the user chose a filter the host added (such as "All
    // files"), or the host cannot tell.
    stxlib::Optional<std::size_t> chosen_filter{};
};

struct GUI_FORMS_API HostColorDialogResult final {
    HostDialogOutcome outcome{HostDialogOutcome::cancelled};
    std::uint32_t rgba{};
};

using HostDialogResultPayload = std::variant<
    HostMessageDialogResult,
    HostPathDialogResult,
    HostColorDialogResult>;

struct GUI_FORMS_API HostDialogResult final {
    HostServiceStatus status;
    std::uint64_t request_id{};
    HostDialogResultPayload payload;
};

// Notification-area (system tray) icons. An icon is named by the identity
// HostServices::add_tray_icon returns; no native handle enters the portable
// contract. `images` holds the icon at one or more sizes (each at most 256
// pixels a side); an adapter shows the image nearest the size its tray asks
// for (select_tray_icon_image). `tooltip` is at most 127 bytes of UTF-8.
struct GUI_FORMS_API HostTrayIconRequest final {
    std::vector<HostImage> images;
    std::string tooltip;
};

// The identity of one notification-area icon: assigned
// by HostServices::add_tray_icon from 1 and never reused by that
// HostServices; zero is no icon. A distinct type, so it cannot be confused
// with a window, runtime or request identity, or with a host's own native
// icon number.
struct GUI_FORMS_API HostTrayIconId final {
    std::uint64_t value{};

    [[nodiscard]] bool valid() const noexcept { return value != 0U; }
    friend bool operator==(HostTrayIconId left, HostTrayIconId right) noexcept {
        const bool equal = left.value == right.value;
        return equal;
    }
    friend bool operator!=(HostTrayIconId left, HostTrayIconId right) noexcept {
        const bool different = !(left == right);
        return different;
    }
};

struct GUI_FORMS_API HostTrayIconResult final {
    HostServiceStatus status;
    HostTrayIconId icon_id{};
};

// What the user did to a tray icon, reported on the UI thread. `context` is
// the platform's context gesture (a secondary click, or the menu key).
enum class HostTrayIconAction : std::uint8_t {
    click,
    double_click,
    context,
    notification_clicked,
    notification_closed,
};

struct GUI_FORMS_API HostTrayIconEvent final {
    HostTrayIconId icon_id{};
    HostTrayIconAction action{HostTrayIconAction::click};
};

// A drag to other programs (capability typed_drag_source,
// HostServices::start_drag): what the drag carries and the effects the
// destination may choose. Each item becomes the platform's own format: a
// file list its file references (CF_HDROP, file URLs), text its Unicode
// text, and bytes the format its media type names ("image/png" the
// platform's PNG type). The same bounds as an inbound drag hold: 1 to
// DragLimits::maximum_items items within the total, UTF-8 throughout, no
// NUL. A file list names paths the platform can resolve (full paths).
struct GUI_FORMS_API HostDragSourceRequest final {
    std::vector<DragDataItem> items;
    DragEffect allowed_effects{DragEffect::copy};
};

// A started drag's identity, when `status` is accepted (zero otherwise).
// The drag's end arrives later as a HostDragSourceEnd with this identity.
struct GUI_FORMS_API HostDragSourceResult final {
    HostServiceStatus status;
    std::uint64_t session_id{};
};

// How a drag to other programs ended (HostServices::drag_source_ended),
// raised once per started drag on the UI thread. `performed_effect` is
// the effect the destination took, one of the request's allowed effects,
// or none when the drag was cancelled (Escape, released over nothing, or
// refused by the destination). The program removes its own copy only on
// `move`; a Windows shell destination that moves files itself (an
// optimized move) reports none, as it has already removed them.
struct GUI_FORMS_API HostDragSourceEnd final {
    std::uint64_t session_id{};
    DragEffect performed_effect{DragEffect::none};
};

enum class HostTrayNotificationIcon : std::uint8_t { none, information, warning, error };

// Notification text from a tray icon: a title of at most 63 bytes and text
// of at most 255 bytes of UTF-8, shown for about `timeout_milliseconds` where
// the platform honors a timeout (zero leaves it to the platform).
struct GUI_FORMS_API HostTrayNotificationRequest final {
    std::string title;
    std::string text;
    HostTrayNotificationIcon icon{HostTrayNotificationIcon::none};
    std::uint32_t timeout_milliseconds{};
};

// One row of a native tray menu: a command with an identity, or a separator.
struct GUI_FORMS_API HostTrayMenuItem final {
    std::string id;
    std::string text;
    bool enabled{true};
    bool checked{};
    bool separator{};
};

struct GUI_FORMS_API HostTrayMenuRequest final {
    std::vector<HostTrayMenuItem> items;
};

// The chosen row's identity, or empty when the menu was dismissed.
struct GUI_FORMS_API HostTrayMenuResult final {
    HostServiceStatus status;
    std::string chosen_id;
};

// The index of the image to show for a tray that asks for `wanted_side`
// pixels: the smallest image whose larger side reaches it, or the largest
// image when none does. `images` must not be empty.
[[nodiscard]] GUI_FORMS_API std::size_t select_tray_icon_image(std::span<const HostImage> images,
                                                 std::uint32_t wanted_side) noexcept;

// Desktop notifications (capability desktop_notifications): a notification
// the platform's own notification service shows outside the application's
// windows, kept in its notification list where it has one: macOS's
// UNUserNotificationCenter, Windows' toast notifications and the
// freedesktop notification service (org.freedesktop.Notifications). No tray
// icon is needed. A notification is named by the identity
// HostServices::show_desktop_notification returns; no native handle enters
// the portable contract.
struct GUI_FORMS_API HostDesktopNotificationId final {
    std::uint64_t value{};

    [[nodiscard]] bool valid() const noexcept { return value != 0U; }
    friend bool operator==(HostDesktopNotificationId left, HostDesktopNotificationId right) noexcept {
        const bool equal = left.value == right.value;
        return equal;
    }
    friend bool operator!=(HostDesktopNotificationId left, HostDesktopNotificationId right) noexcept {
        const bool different = !(left == right);
        return different;
    }
};

// How much a notification asks for attention. `low` and `normal` map to the
// platform's ordinary notification (the freedesktop urgency hint 0 or 1);
// `critical` to its insistent one where it has one: the freedesktop urgency
// hint 2, Windows' urgent scenario and macOS's time-sensitive interruption
// level (which the application's entitlement must allow).
enum class HostDesktopNotificationUrgency : std::uint8_t { low, normal, critical };

// A notification: a title of at most 255 bytes and text of 1 to 1023 bytes
// of UTF-8, without NUL. `silent` asks the platform not to play its sound.
struct GUI_FORMS_API HostDesktopNotificationRequest final {
    std::string title;
    std::string text;
    HostDesktopNotificationUrgency urgency{HostDesktopNotificationUrgency::normal};
    bool silent{};
};

struct GUI_FORMS_API HostDesktopNotificationResult final {
    HostServiceStatus status;
    HostDesktopNotificationId notification_id{};
};

// What became of a shown notification, reported once, on the UI thread:
// the user activated it (clicked its body), dismissed it or let it expire,
// or the platform refused it after accepting the request (the user turned
// the application's notifications off, or the service failed). A
// notification the application withdrew reports nothing.
enum class HostDesktopNotificationAction : std::uint8_t {
    activated,
    dismissed,
    failed,
};

struct GUI_FORMS_API HostDesktopNotificationEvent final {
    HostDesktopNotificationId notification_id{};
    HostDesktopNotificationAction action{HostDesktopNotificationAction::activated};
};

struct GUI_FORMS_API HostModalTransition final {
    std::uint64_t request_id{};
    std::uint32_t depth{};
    bool entering{};
};

// Why a window is asked to close, or closed (HostCloseRequest,
// HostClosedEvent; the C ABI's run events carry it as the field "reason").
enum class HostCloseReason : std::uint8_t {
    // The user closed this window: its close button, Alt+F4, the window
    // menu, the window manager's delete request.
    user,
    // The program closed it (destroy_window, the run ending, the headless
    // runtime's own close).
    application,
    // The user's session is ending: log out, restart or shut down (Windows
    // WM_QUERYENDSESSION then WM_ENDSESSION; a macOS quit Apple event whose
    // reason is a log-out, restart or shut-down; SIGTERM or SIGHUP on the
    // Linux host). A closing handler may cancel where the platform lets an
    // application refuse (Windows, macOS); the Linux host tells it and
    // closes anyway. An allowed request leaves the window attached until
    // the host reports it closed, since the platform may still call the
    // session's end off (WM_ENDSESSION with FALSE).
    session_end,
    // Tests.
    test,
    // The user quit the whole application from the system rather than
    // closing a window: macOS Cmd-Q, the Dock's Quit, a quit Apple event
    // without a session reason.
    quit,
};

struct GUI_FORMS_API HostResizeEvent final {
    Size client_size{};
};

struct GUI_FORMS_API HostScaleEvent final {
    double scale{1.0};
};

// The edges of the client area the host or the device hides, in logical
// units:
// reported after attach and whenever they change. The window's root slot
// keeps clear of them (SurfaceRoot::set_safe_insets). Refused as
// invalid_geometry unless valid_safe_insets holds.
struct GUI_FORMS_API HostSafeInsetsEvent final {
    SafeInsets insets{};
};

struct GUI_FORMS_API HostActivationEvent final {
    bool active{};
};

struct GUI_FORMS_API HostOcclusionEvent final {
    bool occluded{};
};

struct GUI_FORMS_API HostDisplayEvent final {
    std::vector<HostMonitor> monitors;
};

struct GUI_FORMS_API HostCloseRequest final {
    HostCloseReason reason{HostCloseReason::user};
    bool cancel{};
    // Adapter policy: an accepted request hides a reusable window while its
    // session remains attached. Observers can cancel; changing this policy
    // during notification does not change the adapter's action.
    bool hide_on_accept{};
    // A question, not a request: observers hear it and may cancel, and the
    // result reports close_allowed, but an allowed query authorizes nothing
    // and the session stays in its phase. A host asks this way before a
    // quit closes anything, so a quit another window then refuses leaves
    // every window that agreed live and closable.
    bool query_only{};
};

struct GUI_FORMS_API HostClosedEvent final {
    HostCloseReason reason{HostCloseReason::user};
};

struct GUI_FORMS_API HostShutdownEvent final {};

// The host's compositor and preference state: reported once after
// attach and again whenever it changes (capability compositor_notifications).
// Each report's generation is later than the last; a report whose opaque
// backdrop is not supported is refused as invalid_payload.
struct GUI_FORMS_API HostCompositorEvent final {
    CompositorState state{};
};

// The platform's input settings that controls read (stage W, ListView label
// editing): reported after attach and again whenever the system setting
// changes. The session copies them into the window's PresentationSettings
// (double_click_milliseconds, double_click_origin, pointer and caret),
// leaving every other field as it is. An interval of 0 or above
// maximum_double_click_milliseconds, pointer settings that are not
// valid_pointer_settings, or caret settings that are not
// valid_caret_settings, are refused as invalid_payload. A host reports the
// pointer and caret values its platform has with origin host and leaves
// the others at their defaults (origin default_value).
struct GUI_FORMS_API HostInputSettingsEvent final {
    std::uint32_t double_click_milliseconds{default_double_click_milliseconds};
    SettingOrigin double_click_origin{SettingOrigin::host};
    PointerSettings pointer{};
    // The caret's blink phase (protocol version 13, audit N75).
    CaretSettings caret{};
};

// The platform asked for a context menu (owner's mouse-event rule): Windows
// WM_CONTEXTMENU (after the right button's release, or Shift+F10 and the
// Menu key), macOS menuForEvent: (the right button's press, or a
// Control-click). The Linux host, whose platform has no such event,
// emulates it: the right button's press, the Menu key and Shift+F10. A
// pointer request carries the pointer's window position; a keyboard
// request names none and goes to the focused control. The window raises
// ContextMenuRequested from it (SurfaceRoot::dispatch_context_request).
// A position that is not finite is refused as invalid_payload.
struct GUI_FORMS_API HostContextRequestEvent final {
    ContextRequestOrigin origin{ContextRequestOrigin::pointer};
    Point position{};
};

// The pointer rested within the hover rectangle for the hover time, as the
// platform measured it (Windows WM_MOUSEHOVER). Sent only by a host whose
// input settings say native_hover; the window raises MouseHover on the
// hovered control. A position that is not finite is refused as
// invalid_payload.
struct GUI_FORMS_API HostHoverEvent final {
    Point position{};
};

// The native window's state changed (capability window_state_reports;
// owner, 2026-11-08: the window outer band). Reported after attach and
// whenever the state changes; the platform may answer any change by
// reshaping the corners. The session passes the state to
// Window::report_native_window_state (the band follows full screen, and a
// minimized window rests as an occluded one) and asks the host for the
// window's corners again (HostServices::apply_window_corners). A state that
// is not a NativeWindowState is refused as invalid_payload.
struct GUI_FORMS_API HostWindowStateEvent final {
    NativeWindowState state{NativeWindowState::normal};
};

// The host's attach: the client area and scale the window starts with.
// The reports a host makes right after attaching may ride with it
// (Windows start-up): the compositor state (HostCompositorEvent), the
// input settings (HostInputSettingsEvent) and the native window's state
// (HostWindowStateEvent). Carried here, they reach the window inside the
// attach's one update, so the model makes one write and one settle where
// separate events would make one each. Each is validated as its own event
// is, and an invalid one refuses the whole attach as invalid_payload. One
// left empty is not reported; the host sends its own event later, as
// before.
struct GUI_FORMS_API HostAttachEvent final {
    Size client_size{};
    double scale{1.0};
    stxlib::Optional<CompositorState> compositor{};
    stxlib::Optional<HostInputSettingsEvent> input_settings{};
    stxlib::Optional<NativeWindowState> window_state{};
};

// One motion sample in relative pointer mode (capability relative_pointer;
// host protocol version 14). A host sends one per native sample, never
// merged: macOS each mouse moved or dragged event's deltaX and deltaY, X11
// each XI2 raw motion. delta: logical units, sub-unit precision kept;
// unaccelerated: delta is the device's raw counts scaled to logical units
// (raw_pointer_motion), not the accelerated motion. position: the pointer
// in window logical units where it moves (free and confined modes); empty
// while locked. timestamp_nanoseconds: the sample's time (PointerEvent's
// clock; zero: the HostEvent's). The window refuses a delta or position
// that is not finite as invalid_payload. In confined and locked modes the
// host sends no absolute pointer moves (buttons and the wheel still come
// as PointerEvents); in free mode it sends both.
struct GUI_FORMS_API HostRelativeMotionEvent final {
    Point delta{};
    bool unaccelerated{};
    stxlib::Optional<Point> position{};
    Modifier modifiers{Modifier::none};
    std::uint64_t timestamp_nanoseconds{};
};

// What the window asks of the host for relative pointer mode
// (HostServices::set_relative_pointer). active false returns the pointer to
// normal (shown, free, absolute moves). confine: the rectangle (window
// logical units) a confined pointer stays in. A host that cannot do the
// mode reports the error, and the window falls back (RelativePointerGrant).
struct GUI_FORMS_API HostRelativePointerRequest final {
    bool active{};
    RelativePointerMode mode{RelativePointerMode::free};
    bool hide_cursor{};
    bool raw_motion{};
    Rect confine{};
};

// Maps a host's own event clock into FrameClock nanoseconds
// (PointerEvent::timestamp_nanoseconds) for a host whose events carry a
// time on another clock: X11's server milliseconds, Windows'
// GetMessageTime. The offset is the smallest (receipt - event time) seen,
// the estimate of least delay, so a mapped time never lies after its
// receipt and differences between events keep the host's own spacing.
// `host_nanoseconds` must not go backwards except by a wrap the caller
// has already unwrapped. One per host connection, on its thread.
class GUI_FORMS_API HostEventClock final {
public:
    [[nodiscard]] std::uint64_t map(std::uint64_t host_nanoseconds, std::uint64_t receipt_nanoseconds) noexcept {
        const std::int64_t candidate =
            static_cast<std::int64_t>(receipt_nanoseconds) - static_cast<std::int64_t>(host_nanoseconds);
        if (!known_ || candidate < offset_) {
            offset_ = candidate;
            known_ = true;
        }
        const std::int64_t mapped = static_cast<std::int64_t>(host_nanoseconds) + offset_;
        const std::uint64_t result = mapped < 0 ? 0U : static_cast<std::uint64_t>(mapped);
        return result;
    }

private:
    std::int64_t offset_{};
    bool known_{};
};

using HostEventPayload = std::variant<
    HostAttachEvent,
    HostResizeEvent,
    HostScaleEvent,
    HostActivationEvent,
    HostOcclusionEvent,
    HostDisplayEvent,
    DragEvent,
    PointerEvent,
    KeyEvent,
    TextInputEvent,
    HostCloseRequest,
    HostClosedEvent,
    HostShutdownEvent,
    HostCompositorEvent,
    HostInputSettingsEvent,
    HostContextRequestEvent,
    HostHoverEvent,
    HostWindowStateEvent,
    HostRelativeMotionEvent,
    GestureEvent,
    HostSafeInsetsEvent>;

struct GUI_FORMS_API HostEvent final {
    std::uint64_t sequence{};
    std::uint64_t timestamp_nanoseconds{};
    HostEventPayload payload;
};

enum class HostDispatchError : std::uint8_t {
    none,
    sequence_zero,
    non_monotonic_sequence,
    wrong_thread,
    after_shutdown,
    invalid_lifecycle,
    invalid_geometry,
    invalid_payload,
    // The delivery's memory was refused (std::bad_alloc): the event was
    // dropped, the window's caches gave back what they hold, and the window
    // draws again at its next change. A refusal never ends the run.
    memory_refused,
};

// Portable presentation lifecycle. Native adapters may have private allocation
// and handle-binding steps, but no portable callback or input may escape before
// attached. A cancelled close remains attached; an allowed close becomes
// close_authorized and admits only terminal host notifications.
struct GUI_FORMS_API HostDispatchResult final {
    bool handled{};
    bool input_deferred{};
    bool input_capacity_rejected{};
    bool close_allowed{true};
    DragEffect drag_effect{DragEffect::none};
    HostDispatchError error{HostDispatchError::none};

    [[nodiscard]] bool accepted() const noexcept {
        return error == HostDispatchError::none;
    }
};

[[nodiscard]] GUI_FORMS_API const char* host_dispatch_error_name(HostDispatchError error) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_lifecycle_phase_name(HostLifecyclePhase phase) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_event_name(const HostEventPayload& payload) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* host_service_error_name(
    HostServiceError error) noexcept;
[[nodiscard]] GUI_FORMS_API const char* cursor_kind_name(CursorKind cursor) noexcept;
[[nodiscard]] GUI_FORMS_API const char* drag_effect_name(DragEffect effect) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_dialog_kind_name(
    const HostDialogRequestPayload& payload) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_dialog_outcome_name(HostDialogOutcome outcome) noexcept;
[[nodiscard]] GUI_FORMS_API GUI_FORMS_RETURNS_NONNULL const char* host_dialog_choice_name(
    HostDialogChoice choice) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_sound_cue_name(HostSoundCue cue) noexcept;
[[nodiscard]] GUI_FORMS_API const char* host_tray_icon_action_name(HostTrayIconAction action) noexcept;

} // namespace gui_forms

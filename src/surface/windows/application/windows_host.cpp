#include "../../../core/collections/array.hpp"
#include "../../../core/allocation/process_scope/process_lock.hpp"
#include "gui_forms/detail/environment.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "../../../host/offscreen_font_lookup.hpp"
#include "../../../host/draw/draw_reentry_guard.hpp"
#include "windows_host.hpp"
#include "windows_host_start.hpp"
#include "windows_program_icon.hpp"
#include "../../../core/host/windowing/frame_turn.hpp"
#include "../../../core/host/windowing/first_frame_show_log.hpp"
#include "../../../core/application/application_state.hpp"
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../../runtime/automation/automation_run.hpp"
#endif
#include "../../../core/host/session/session_directory.hpp"
#include "../accessibility/windows_accessibility.hpp"
#include "../services/windows_clipboard_image.hpp"
#include "../services/windows_printing.hpp"
#include "../services/windows_clipboard_open.hpp"
#include "../services/windows_cursor.hpp"
#include "../services/windows_drag_drop.hpp"
#include "../services/windows_notify_icons.hpp"
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../services/windows_toast_notifications.hpp"
#endif
#include "../compositor/windows_compositor.hpp"
#include "../display/windows_vblank_clock.hpp"
#include "../input/windows_direct_manipulation.hpp"
#include "../../../host/touch/touch_contact_rules.hpp"
#include "../../../host/touch/touch_hold_ring_dispatch.hpp"
#include "../input/windows_key_translation.hpp"
#include "../input/windows_message_queue.hpp"
#include "../locale/windows_locale.hpp"
#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../../render/skia/executor/sealed_pages.hpp"
#include "../../../core/resources/fonts/bundled_font_set.hpp"
#include "../raster/dib_band_present.hpp"
#include "../raster/window_scroll.hpp"
#include "../../../core/host/presentation/host_scroll.hpp"
#include "../../../core/host/presentation/presentation_shim.hpp"
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
#include "../raster/dib_frame_store.hpp"
#endif
// The window's painter (stage SK3): the private Skia CPU raster.
#include "skia_raster.hpp"
#include "skia_splash_bake.hpp"
#include "../../../core/application/splashscreen_surface.hpp"

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/types/extent/extent.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include "../paint_endpoint/windows_compatibility_paint_endpoint_metrics.hpp"
#include "../../../core/host/frame_capture/frame_capture.hpp"
#include "../../../core/image/png_writer.hpp"
#if defined(GUI_FORMS_DIB_LIFECYCLE_TEST)
// The DIB lifecycle fixture builds a tinted Windows-professional theme
// (Theme, ThemeDefinition and the role recipes).
#include "gui_forms/theme/theme/theme.hpp"
#endif
#include "stxlib/rounding.hpp"
#if defined(GUI_FORMS_GUEST_BUILD)
#include "../../../host/guest/guest_host.hpp"
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <imm.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <variant>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms::host {
namespace {

constexpr wchar_t window_class_name[] = L"GUIForms.Window.v1";
constexpr UINT_PTR scheduler_timer = 1;
constexpr UINT_PTR modal_live_surface_timer = 2;
// The invalidation overlay's fade (invalidation_overlay.hpp): while outlines
// show, the overlay is presented again at this period, from the raster,
// without a paint; the timer stops with the last outline.
constexpr UINT_PTR invalidation_overlay_timer = 3;
constexpr UINT invalidation_overlay_period_milliseconds = 33;

// Copies `area` (device pixels, inside the frame) of a top-down 32-bit BGRA
// frame to `target`; false when GDI refuses. The frame is borrowed.
bool present_bgra_area(HDC target, const std::byte* pixels, std::size_t row_bytes, int width, int height,
                       const RECT& area) noexcept {
    if (target == nullptr || pixels == nullptr || width <= 0 || height <= 0 || row_bytes % 4U != 0U) {
        return false;
    }
    const int left = std::clamp<int>(area.left, 0, width);
    const int top = std::clamp<int>(area.top, 0, height);
    const int right = std::clamp<int>(area.right, left, width);
    const int bottom = std::clamp<int>(area.bottom, top, height);
    if (right == left || bottom == top) {
        return true;
    }
    // Through present_dib_band, which describes exactly the box's rows: a
    // partial-height source rectangle of a whole-frame top-down DIB is read
    // from the top rows when its y is 0 (dib_band_present.hpp), so a box
    // touching the frame's bottom showed the wrong rows (A-gf-host-03-F4).
    detail::DibBandSource source{};
    source.pixels = pixels;
    source.row_bytes = row_bytes;
    source.width = width;
    source.height = height;
    const RECT band{left, top, right, bottom};
    const bool presented = detail::present_dib_band(target, source, band);
    return presented;
}

// Pumps DirectManipulation's update manager while a touchpad gesture or its
// inertia runs (WindowsHostState::manipulation_status), about a frame apart.
constexpr UINT_PTR manipulation_timer = 5;
constexpr UINT manipulation_timer_milliseconds = 8;
// DM_POINTERHITTEST (winuser.h for Windows 8 and later): a new touchpad or
// touch contact DirectManipulation may take.
constexpr UINT pointer_hit_test_message = 0x0250;
// Wakes the window at a touch or pen contact's hold deadline
// (touch_contact_rules.hpp: a contact held still completes its ring).
constexpr UINT_PTR touch_hold_timer = 6;
// Asks again whether a UI Automation client listens
// (detail::windows_assistive_technology_listening): armed by a client's
// request and kept while one listens, at most once a second. Without a
// client it is not armed.
constexpr UINT_PTR assistive_timer = 7;
constexpr UINT assistive_timer_milliseconds = 1000;
// A finger's contact jitters more than a mouse moves between a press and
// its release: touch measures its slop and double-tap distance at twice
// the system's mouse drag and double-click rectangles, and at least at the
// rules' own touch measures.
constexpr double touch_distance_factor = 2.0;
// WM_TABLET_QUERYSYSTEMGESTURESTATUS (tpcshrd.h): the tablet service asks
// which of its own gestures to run over the window. The window turns off
// press-and-hold and flicks, which the host's touch rules replace
// (TABLET_DISABLE_PRESSANDHOLD, TABLET_DISABLE_FLICKS).
constexpr UINT tablet_query_system_gesture_status_message = 0x02CC;
constexpr LRESULT tablet_system_gestures_off = 0x00000001 | 0x00010000;
constexpr UINT live_surface_period_milliseconds = 16;
// The live frame clock's cadence when the display's composition timing is
// unavailable: 60 Hz, in milliseconds per thousand frames.
constexpr LONGLONG live_clock_fallback_millihertz = 60'000;
#if !defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

// DwmGetCompositionTimingInfo, loaded at run time like the compositor's DWM
// functions, so that the host starts where dwmapi is absent; the module stays
// loaded for the life of the process.
using DwmCompositionTimingFunction = HRESULT(WINAPI*)(HWND, DWM_TIMING_INFO*);
constexpr UINT managed_dispatch_message = WM_APP + 0x41U;
constexpr UINT render_dispatch_message = WM_APP + 0x42U;
// Posted by the modal live clock (modal_live_clock_signalled) when the live
// frame clock fires inside the native size/move loop.
constexpr UINT modal_live_clock_message = WM_APP + 0x43U;
// Posted from a producer thread when a live surface publishes while the
// window's live clock rests (the idle handshake, audit E4).
constexpr UINT live_surface_wake_message = WM_APP + 0x44U;
// Posted by the schedule wake seam (post_schedule_wake): a frame request
// was made or moved outside the model's frame poll, so the window polls,
// collects damage and arms its wake for the new deadline.
constexpr UINT schedule_wake_message = WM_APP + 0x45U;
// Posted by the program's close request (ApplicationWindowHandle::
// request_close, host_ready's close, a PostToWindow): the window is asked to close as WM_CLOSE asks
// it, with reason application instead of user, since WM_CLOSE also comes
// from the user (the close box, Alt+F4, the window menu).
constexpr UINT program_close_message = WM_APP + 0x46U;
// Posted by the first paint that reaches a shown window (post_start_up):
// the start-up work the first frame does not wait for (finish_start_up).
constexpr UINT start_up_message = WM_APP + 0x47U;
// Posted by a resize or scale report the session refused for memory and
// recovered itself (the event dropped): the window reports its size and
// scale again on a later turn of the loop (retry_geometry). 0x48 is the
// guest chooser's.
constexpr UINT geometry_retry_message = WM_APP + 0x49U;
// A scheduled wake nearer than this rides the high-resolution scheduler
// clock instead of WM_TIMER, whose floor is about 10 ms, whose granularity
// is the system timer's (15.6 ms by default) and whose message has the
// lowest priority (audit N63). Farther wakes keep SetTimer.
constexpr std::chrono::milliseconds near_wake_limit{50};

// The live-surface idle wake (audit E4): runs on the producer thread that
// published, so it only posts to the window. It holds the HWND by value,
// not the host state, so a call racing the window's teardown posts to a
// window that is gone, which the post rejects.
struct PostLiveSurfaceWake final {
    HWND window{};
    void operator()() const noexcept {
        static_cast<void>(PostMessageW(window, live_surface_wake_message, 0, 0));
    }
};

// The live frame clock fired while the window is in the native size/move
// loop, which waits on messages only (threadpool thread). `context` is the
// window's HWND; posting to it is all this does, and a window already gone
// rejects the post. The host stops the wait, and waits for this callback to
// finish, before it destroys the window.
void post_modal_live_clock(PVOID context) {
    const HWND window = static_cast<HWND>(context);
    static_cast<void>(PostMessageW(window, modal_live_clock_message, 0, 0));
}
void CALLBACK modal_live_clock_signalled(PTP_CALLBACK_INSTANCE, PVOID context, PTP_WAIT, TP_WAIT_RESULT) {
    gui_forms::detail::call_failing_fast("windows.modal_live_clock", &post_modal_live_clock, context);
}

// Whether GUI_FORMS_DIAGNOSTICS names `diagnostic`. A high-integrity build
// reads no environment variable (cmake/HighIntegrity.cmake): every
// diagnostic is off.
bool diagnostic_flag(const gui_forms::detail::Diagnostic diagnostic) noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    static_cast<void>(diagnostic);
    return false;
#else
    return gui_forms::detail::diagnostic_on(diagnostic);
#endif
}

// Whether a mouse message's GetMessageExtraInfo marks it as promoted from
// touch or pen (MI_WP_SIGNATURE 0xFF515700 under the mask 0xFFFFFF00).
bool promoted_from_pointer(LPARAM extra_info) noexcept {
    constexpr std::uint64_t signature_mask = 0xFFFFFF00U;
    constexpr std::uint64_t pointer_signature = 0xFF515700U;
    return (static_cast<std::uint64_t>(extra_info) & signature_mask) == pointer_signature;
}

bool trace_win32_input() noexcept {
    static const bool enabled =
        diagnostic_flag(gui_forms::detail::Diagnostic::win32_input);
    return enabled;
}

// An input trace line prints at most this many bytes of a stable ID, so the
// `%.*s` precision always fits in int (a stable ID has no length limit of its
// own). A longer ID is printed cut to this length, and the line then carries
// `target_cut_from:<full length in bytes>` so the cut is never silent.
constexpr std::size_t maximum_traced_stable_id_bytes = 1024;

struct TracedStableId {
    // The `%.*s` precision: the number of bytes printed, at most
    // maximum_traced_stable_id_bytes.
    int printed_bytes = 0;
    // The full length when the ID was cut, otherwise 0.
    std::size_t cut_from_bytes = 0;
};

TracedStableId traced_stable_id(std::string_view id) noexcept {
    TracedStableId traced;
    std::size_t printed = id.size();
    if (printed > maximum_traced_stable_id_bytes) {
        traced.cut_from_bytes = printed;
        printed = maximum_traced_stable_id_bytes;
    }
    traced.printed_bytes = static_cast<int>(printed);
    return traced;
}

std::uint64_t now_nanoseconds() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::wstring wide_from_utf8(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                          static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), result.data(), count) != count) {
        return {};
    }
    return result;
}

std::string utf8_from_wide(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                          static_cast<int>(text.size()), nullptr, 0,
                                          nullptr, nullptr);
    if (count <= 0) {
        return {};
    }
    std::string result(static_cast<std::size_t>(count), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), result.data(), count,
                            nullptr, nullptr) != count) {
        return {};
    }
    return result;
}

// The native filter index (counting from one) the dialog starts on, and the
// request's filter (counting from zero) it ended on. Without filters the
// dialog shows its own "All files", which is no filter of the request.
DWORD native_filter_index(const std::vector<HostFileDialogFilter>& filters,
                          std::size_t initial_filter) {
    if (filters.empty() || initial_filter >= filters.size()) {
        return 1U;
    }
    const DWORD index = static_cast<DWORD>(initial_filter + 1U);
    return index;
}

stxlib::Optional<std::size_t> chosen_filter(
    const std::vector<HostFileDialogFilter>& filters, DWORD native_index) {
    if (native_index == 0U || native_index > filters.size()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const std::size_t chosen = static_cast<std::size_t>(native_index) - 1U;
    return stxlib::Optional<std::size_t>::of(chosen);
}

HostDialogResult path_dialog_failure(std::uint64_t request_id,
                                     HostServiceError error) {
    return {{error}, request_id, HostPathDialogResult{}};
}

// One COM interface reference, released when the holder ends.
template <typename Interface>
class ComReference final {
public:
    ComReference() = default;
    ComReference(const ComReference&) = delete;
    ComReference& operator=(const ComReference&) = delete;
    ~ComReference() {
        if (pointer != nullptr) {
            (*pointer).Release();
        }
    }
    Interface* pointer{};
};

// A shell path (CoTaskMemAlloc'd by the shell), freed when the holder ends.
class ShellPath final {
public:
    ShellPath() = default;
    ShellPath(const ShellPath&) = delete;
    ShellPath& operator=(const ShellPath&) = delete;
    ~ShellPath() { CoTaskMemFree(text); }
    PWSTR text{};
};

// A path the dialog chose, as UTF-8, or nullopt when it cannot be converted
// (an unpaired surrogate, legal in an NTFS name) or is empty: the dialog
// then reports a failure, never an empty accepted path (audit N65).
std::optional<std::string> dialog_path_utf8(std::wstring_view path) {
    if (path.empty()) {
        return std::nullopt;
    }
    std::string converted = utf8_from_wide(path);
    if (converted.empty()) {
        return std::nullopt;
    }
    return converted;
}

// The file system path of `item`, or nullopt when it has none or it cannot
// be converted.
std::optional<std::string> shell_item_path(IShellItem& item) {
    ShellPath path;
    if (FAILED(item.GetDisplayName(SIGDN_FILESYSPATH, &path.text)) || path.text == nullptr) {
        return std::nullopt;
    }
    const std::optional<std::string> converted = dialog_path_utf8(std::wstring_view(path.text));
    return converted;
}

// The request's filters as the dialog's file types: labels and patterns
// kept alive in `labels` and `patterns`, which `specs` points into. Filled
// in place; empty without filters (the dialog then lists every file).
struct DialogFileTypes final {
    std::vector<std::wstring> labels;
    std::vector<std::wstring> patterns;
    std::vector<COMDLG_FILTERSPEC> specs;
};

void fill_dialog_file_types(const std::vector<HostFileDialogFilter>& filters, DialogFileTypes& types) {
    types.labels.reserve(filters.size());
    types.patterns.reserve(filters.size());
    types.specs.reserve(filters.size());
    for (const gui_forms::HostFileDialogFilter& filter : filters) {
        std::wstring label = wide_from_utf8(filter.label);
        if (label.empty()) {
            label = L"Files";
        }
        std::wstring pattern;
        for (const std::basic_string<char>& extension_utf8 : filter.extensions) {
            std::wstring extension = wide_from_utf8(extension_utf8);
            while (!extension.empty() && (extension.front() == L'.' || extension.front() == L'*')) {
                extension.erase(extension.begin());
            }
            if (extension.empty()) {
                continue;
            }
            if (!pattern.empty()) {
                pattern.push_back(L';');
            }
            pattern.append(L"*.").append(extension);
        }
        if (pattern.empty()) {
            pattern = L"*.*";
        }
        types.labels.push_back(std::move(label));
        types.patterns.push_back(std::move(pattern));
    }
    // The strings no longer move: the specs point into them.
    for (std::size_t index = 0; index < types.labels.size(); ++index) {
        const COMDLG_FILTERSPEC spec{types.labels[index].c_str(), types.patterns[index].c_str()};
        types.specs.push_back(spec);
    }
}

// The settings every path dialog shares: title, starting folder, suggested
// name and file types. A starting folder the shell cannot parse is left to
// the dialog's own choice.
void configure_path_dialog(IFileDialog& dialog, const std::string& title_utf8,
                           const std::string& directory_utf8, const std::string& suggested_utf8,
                           const DialogFileTypes& types, const std::vector<HostFileDialogFilter>& filters,
                           std::size_t initial_filter) {
    const std::wstring title = wide_from_utf8(title_utf8);
    if (!title.empty()) {
        static_cast<void>(dialog.SetTitle(title.c_str()));
    }
    const std::wstring directory = wide_from_utf8(directory_utf8);
    if (!directory.empty()) {
        ComReference<IShellItem> folder;
        const HRESULT parsed = SHCreateItemFromParsingName(
            directory.c_str(), nullptr, IID_IShellItem, reinterpret_cast<void**>(&folder.pointer));
        if (SUCCEEDED(parsed) && folder.pointer != nullptr) {
            static_cast<void>(dialog.SetFolder(folder.pointer));
        }
    }
    const std::wstring suggested = wide_from_utf8(suggested_utf8);
    if (!suggested.empty()) {
        static_cast<void>(dialog.SetFileName(suggested.c_str()));
    }
    if (!types.specs.empty()) {
        static_cast<void>(dialog.SetFileTypes(static_cast<UINT>(types.specs.size()), types.specs.data()));
        static_cast<void>(dialog.SetFileTypeIndex(native_filter_index(filters, initial_filter)));
    }
}

// The outcome of Show: accepted, cancelled by the user, or failed.
enum class DialogShown : std::uint8_t { accepted, cancelled, failed };

DialogShown show_path_dialog(IFileDialog& dialog, HWND owner) {
    // The dialog is owned by `owner`'s top-level window, which it disables
    // while it runs; a guest's chooser passes that window already, from its
    // own thread (windows_guest_chooser.inc).
    const HWND root = owner != nullptr ? GetAncestor(owner, GA_ROOT) : nullptr;
    const HRESULT shown = dialog.Show(root != nullptr ? root : owner);
    if (SUCCEEDED(shown)) {
        return DialogShown::accepted;
    }
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        return DialogShown::cancelled;
    }
    return DialogShown::failed;
}

HostDialogResult path_dialog_cancelled(std::uint64_t request_id) {
    return {{}, request_id, HostPathDialogResult{HostDialogOutcome::cancelled, {}}};
}

// The request's filter the dialog ended on.
stxlib::Optional<std::size_t> dialog_chosen_filter(IFileDialog& dialog,
                                                   const std::vector<HostFileDialogFilter>& filters) {
    UINT index = 0U;
    if (FAILED(dialog.GetFileTypeIndex(&index))) {
        return stxlib::Optional<std::size_t>::none();
    }
    const stxlib::Optional<std::size_t> chosen = chosen_filter(filters, static_cast<DWORD>(index));
    return chosen;
}

// `options` with `flag` set when `set` holds and cleared otherwise.
FILEOPENDIALOGOPTIONS with_dialog_option(const FILEOPENDIALOGOPTIONS options, const FILEOPENDIALOGOPTIONS flag,
                                         const bool set) noexcept {
    const FILEOPENDIALOGOPTIONS cleared = options & ~flag;
    const FILEOPENDIALOGOPTIONS result = set ? (cleared | flag) : cleared;
    return result;
}

// The common item dialog's options for an open request, from the shell's
// own defaults (GetOptions on a new dialog). The check flags follow the
// request exactly (docs/user/hosts-and-capabilities.md, "File dialog
// settings"): each is set when its setting holds and cleared otherwise,
// because the shell's defaults already set some of them (FILEOPENDIALOGOPTIONS,
// shobjidl_core.h: FOS_PATHMUSTEXIST is a default of both dialogs and
// FOS_FILEMUSTEXIST of the open dialog). With FOS_FILEMUSTEXIST clear a
// typed name of a missing file is returned as chosen; a name a set flag
// refuses never reaches the result, since the shell keeps its dialog open.
FILEOPENDIALOGOPTIONS open_dialog_options(const FILEOPENDIALOGOPTIONS shell_defaults,
                                          const HostOpenFileDialogRequest& request) noexcept {
    FILEOPENDIALOGOPTIONS options = shell_defaults | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
    options = with_dialog_option(options, FOS_FILEMUSTEXIST, request.check_file_exists);
    options = with_dialog_option(options, FOS_PATHMUSTEXIST, request.check_path_exists);
    options = with_dialog_option(options, FOS_ALLOWMULTISELECT, request.allow_multiple);
    return options;
}

// The common item dialog's options for a save request, as for an open
// request; FOS_CREATEPROMPT asks before accepting a name that does not
// exist yet, and FOS_OVERWRITEPROMPT (a default of the save dialog) before
// accepting one that does.
FILEOPENDIALOGOPTIONS save_dialog_options(const FILEOPENDIALOGOPTIONS shell_defaults,
                                          const HostSaveFileDialogRequest& request) noexcept {
    FILEOPENDIALOGOPTIONS options = shell_defaults | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
    options = with_dialog_option(options, FOS_FILEMUSTEXIST, request.check_file_exists);
    options = with_dialog_option(options, FOS_PATHMUSTEXIST, request.check_path_exists);
    options = with_dialog_option(options, FOS_CREATEPROMPT, request.create_prompt);
    options = with_dialog_option(options, FOS_OVERWRITEPROMPT, request.confirm_overwrite);
    return options;
}

// The open, save and folder dialogs use the shell's common item dialog
// (IFileOpenDialog, IFileSaveDialog; audit N65): no fixed path buffer, no
// MAX_PATH limit on folders, and a path that cannot be converted to UTF-8
// is a backend failure, never an empty accepted path. COM is initialized by
// the host's run (apartment threaded).
HostDialogResult native_open_dialog(HWND owner, std::uint64_t request_id,
                                    const HostOpenFileDialogRequest& request) {
    ComReference<IFileOpenDialog> dialog;
    const HRESULT created = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_IFileOpenDialog, reinterpret_cast<void**>(&dialog.pointer));
    if (FAILED(created) || dialog.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    IFileOpenDialog& open = *dialog.pointer;
    FILEOPENDIALOGOPTIONS shell_defaults = 0;
    static_cast<void>(open.GetOptions(&shell_defaults));
    const FILEOPENDIALOGOPTIONS options = open_dialog_options(shell_defaults, request);
    // Refused options would leave the shell's checks, not the request's.
    if (FAILED(open.SetOptions(options))) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    DialogFileTypes types;
    fill_dialog_file_types(request.filters, types);
    configure_path_dialog(open, request.title, request.initial_directory, request.suggested_name, types,
                          request.filters, request.initial_filter);
    const DialogShown shown = show_path_dialog(open, owner);
    if (shown == DialogShown::cancelled) {
        return path_dialog_cancelled(request_id);
    }
    if (shown == DialogShown::failed) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    ComReference<IShellItemArray> items;
    if (FAILED(open.GetResults(&items.pointer)) || items.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    DWORD count = 0U;
    if (FAILED((*items.pointer).GetCount(&count)) || count == 0U) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    HostPathDialogResult value;
    value.outcome = HostDialogOutcome::accepted;
    value.chosen_filter = dialog_chosen_filter(open, request.filters);
    const std::size_t taken = std::min<std::size_t>(count, HostServices::maximum_dialog_paths);
    value.paths.reserve(taken);
    for (std::size_t index = 0; index < taken; ++index) {
        ComReference<IShellItem> item;
        if (FAILED((*items.pointer).GetItemAt(static_cast<DWORD>(index), &item.pointer)) || item.pointer == nullptr) {
            return path_dialog_failure(request_id, HostServiceError::backend_failure);
        }
        std::optional<std::string> path = shell_item_path(*item.pointer);
        if (!path) {
            return path_dialog_failure(request_id, HostServiceError::backend_failure);
        }
        value.paths.push_back(std::move(*path));
    }
    return {{}, request_id, std::move(value)};
}

HostDialogResult native_save_dialog(HWND owner, std::uint64_t request_id,
                                    const HostSaveFileDialogRequest& request) {
    ComReference<IFileSaveDialog> dialog;
    const HRESULT created = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_IFileSaveDialog, reinterpret_cast<void**>(&dialog.pointer));
    if (FAILED(created) || dialog.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    IFileSaveDialog& save = *dialog.pointer;
    FILEOPENDIALOGOPTIONS shell_defaults = 0;
    static_cast<void>(save.GetOptions(&shell_defaults));
    const FILEOPENDIALOGOPTIONS options = save_dialog_options(shell_defaults, request);
    if (FAILED(save.SetOptions(options))) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    DialogFileTypes types;
    fill_dialog_file_types(request.filters, types);
    configure_path_dialog(save, request.title, request.initial_directory, request.suggested_name, types,
                          request.filters, request.initial_filter);
    std::wstring extension = wide_from_utf8(request.default_extension);
    while (!extension.empty() && extension.front() == L'.') {
        extension.erase(extension.begin());
    }
    if (!extension.empty()) {
        static_cast<void>(save.SetDefaultExtension(extension.c_str()));
    }
    const DialogShown shown = show_path_dialog(save, owner);
    if (shown == DialogShown::cancelled) {
        return path_dialog_cancelled(request_id);
    }
    if (shown == DialogShown::failed) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    ComReference<IShellItem> item;
    if (FAILED(save.GetResult(&item.pointer)) || item.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    std::optional<std::string> path = shell_item_path(*item.pointer);
    if (!path) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    HostPathDialogResult value;
    value.outcome = HostDialogOutcome::accepted;
    value.chosen_filter = dialog_chosen_filter(save, request.filters);
    value.paths.push_back(std::move(*path));
    return {{}, request_id, std::move(value)};
}

HostDialogResult native_folder_dialog(HWND owner, std::uint64_t request_id,
                                      const HostFolderDialogRequest& request) {
    ComReference<IFileOpenDialog> dialog;
    const HRESULT created = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_IFileOpenDialog, reinterpret_cast<void**>(&dialog.pointer));
    if (FAILED(created) || dialog.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    IFileOpenDialog& folder = *dialog.pointer;
    FILEOPENDIALOGOPTIONS options = 0;
    static_cast<void>(folder.GetOptions(&options));
    options |= FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    static_cast<void>(folder.SetOptions(options));
    const DialogFileTypes none;
    const std::vector<HostFileDialogFilter> no_filters;
    configure_path_dialog(folder, request.title, request.initial_directory, std::string(), none, no_filters, 0U);
    const DialogShown shown = show_path_dialog(folder, owner);
    if (shown == DialogShown::cancelled) {
        return path_dialog_cancelled(request_id);
    }
    if (shown == DialogShown::failed) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    ComReference<IShellItem> item;
    if (FAILED(folder.GetResult(&item.pointer)) || item.pointer == nullptr) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    std::optional<std::string> path = shell_item_path(*item.pointer);
    if (!path) {
        return path_dialog_failure(request_id, HostServiceError::backend_failure);
    }
    HostPathDialogResult value;
    value.outcome = HostDialogOutcome::accepted;
    value.paths.push_back(std::move(*path));
    return {{}, request_id, std::move(value)};
}

// The MessageBox style flags for a button set.
UINT message_button_style(HostMessageButtons buttons) noexcept {
    switch (buttons) {
    case HostMessageButtons::ok: return MB_OK;
    case HostMessageButtons::ok_cancel: return MB_OKCANCEL;
    case HostMessageButtons::yes_no: return MB_YESNO;
    case HostMessageButtons::yes_no_cancel: return MB_YESNOCANCEL;
    case HostMessageButtons::retry_cancel: return MB_RETRYCANCEL;
    case HostMessageButtons::abort_retry_ignore: return MB_ABORTRETRYIGNORE;
    case HostMessageButtons::cancel_try_continue: return MB_CANCELTRYCONTINUE;
    }
    // A button set outside the enumeration shows OK alone.
    return MB_OK;
}

// The MessageBox style flags for an icon; none for no icon.
UINT message_icon_style(HostMessageIcon icon) noexcept {
    switch (icon) {
    case HostMessageIcon::information: return MB_ICONINFORMATION;
    case HostMessageIcon::warning: return MB_ICONWARNING;
    case HostMessageIcon::error: return MB_ICONERROR;
    case HostMessageIcon::question: return MB_ICONQUESTION;
    case HostMessageIcon::none: return 0U;
    }
    // An icon outside the enumeration shows none.
    return 0U;
}

// The number of buttons of a set, as MessageBoxW shows them.
std::size_t message_button_count(HostMessageButtons buttons) noexcept {
    if (buttons == HostMessageButtons::ok) {
        return 1U;
    }
    const bool three = buttons == HostMessageButtons::yes_no_cancel ||
                       buttons == HostMessageButtons::abort_retry_ignore ||
                       buttons == HostMessageButtons::cancel_try_continue;
    return three ? 3U : 2U;
}

// The default choice's place among the set's buttons, as MessageBoxW counts
// them, with Help after the set's buttons: the second for No, the cancel of
// OK/Cancel and Retry/Cancel, Retry of Abort/Retry/Ignore and Try Again; the
// third for the cancel of Yes/No/Cancel, Ignore and Continue; else the
// first.
UINT message_default_style(const HostMessageDialogRequest& request) noexcept {
    const HostMessageButtons buttons = request.buttons;
    const HostDialogChoice choice = request.default_choice;
    std::size_t position = 0U;
    if (choice == HostDialogChoice::help) {
        position = message_button_count(buttons);
    } else {
        const bool third = (buttons == HostMessageButtons::yes_no_cancel && choice == HostDialogChoice::cancel) ||
                           (buttons == HostMessageButtons::abort_retry_ignore && choice == HostDialogChoice::ignore) ||
                           (buttons == HostMessageButtons::cancel_try_continue &&
                            choice == HostDialogChoice::continue_);
        const bool cancel_second =
            buttons == HostMessageButtons::ok_cancel || buttons == HostMessageButtons::retry_cancel;
        const bool second = (cancel_second && choice == HostDialogChoice::cancel) || choice == HostDialogChoice::no ||
                            (buttons == HostMessageButtons::abort_retry_ignore && choice == HostDialogChoice::retry) ||
                            choice == HostDialogChoice::try_again;
        if (third) {
            position = 2U;
        } else if (second) {
            position = 1U;
        }
    }
    if (position == 3U) {
        return MB_DEFBUTTON4;
    }
    if (position == 2U) {
        return MB_DEFBUTTON3;
    }
    if (position == 1U) {
        return MB_DEFBUTTON2;
    }
    return MB_DEFBUTTON1;
}

UINT native_message_style(const HostMessageDialogRequest& request) noexcept {
    UINT style = MB_APPLMODAL;
    style |= message_button_style(request.buttons);
    style |= message_icon_style(request.icon);
    style |= message_default_style(request);
    if (request.right_align) {
        style |= MB_RIGHT;
    }
    if (request.rtl_reading) {
        style |= MB_RTLREADING;
    }
    // MB_HELP: the Help button sends WM_HELP to the owner; F1 does so with
    // or without it (DefWindowProc passes a top-level window's WM_HELP to
    // its owner).
    if (request.help_button) {
        style |= MB_HELP;
    }
    return style;
}

// GUI.Forms' picture for a message box's icon (HostMessageDialogRequest::
// icon_image, the stock icon set) shown in place of the system icon.
// MessageBoxW takes no icon handle, so for the length of the call a CBT hook
// on this thread meets the box when it is about to be activated
// (HCBT_ACTIVATE, after WM_INITDIALOG created its controls) and gives its
// icon control, the static child with SS_ICON that an MB_ICON* style
// creates, the picture (STM_SETICON). Presentation only: without a
// picture, without an icon style, or when any step fails, the box keeps
// its system icon and the result is unchanged.
struct MessageIconReplacement final {
    // The request's image as an icon, and a copy fitted to the icon
    // control when their sizes differ; both owned by MessageIconScope.
    HICON picture{};
    HICON fitted{};
    int picture_width{};
    int picture_height{};
    // The first dialog activated on the thread after the hook is installed
    // is the box; later activations (the box reactivated, a nested box
    // with its own scope) are left alone.
    bool attempted{};
};

// The innermost open box's replacement on this thread; a nested box's
// scope saves the outer one and restores it.
thread_local MessageIconReplacement* active_message_icon = nullptr;

// The dialog box class, MessageBoxW's box ("#32770", About Window Classes,
// system classes); window class names are at most 256 characters.
constexpr std::wstring_view dialog_class_name{L"#32770"};
constexpr int maximum_class_name = 257;

bool window_class_is(HWND window, std::wstring_view expected) noexcept {
    if (expected.size() > static_cast<std::size_t>(maximum_class_name)) {
        return false;
    }
    stx::Array<wchar_t, maximum_class_name> name{};
    const int length = GetClassNameW(window, name.data(), static_cast<int>(name.size()));
    if (length <= 0) {
        return false;
    }
    const std::wstring_view actual(name.data(), static_cast<std::size_t>(length));
    // expected is at most maximum_class_name characters (checked above), so its size fits an int.
    const int expected_length = static_cast<int>(expected.size());
    return CompareStringOrdinal(actual.data(), length, expected.data(), expected_length, TRUE) == CSTR_EQUAL;
}

// EnumChildWindows target: stops at the box's icon control and stores it
// in the HWND that `found` points to.
BOOL CALLBACK find_message_icon_control(HWND child, LPARAM found) noexcept {
    const LONG_PTR style = GetWindowLongPtrW(child, GWL_STYLE);
    const bool icon_static = window_class_is(child, std::wstring_view(L"Static")) &&
                             (style & SS_TYPEMASK) == SS_ICON;
    if (!icon_static) {
        return TRUE;
    }
    *reinterpret_cast<HWND*>(found) = child;
    return FALSE;
}

// Gives the box's icon control the picture, fitted to the control's size.
void apply_message_icon(HWND box, MessageIconReplacement& replacement) noexcept {
    HWND control = nullptr;
    EnumChildWindows(box, find_message_icon_control, reinterpret_cast<LPARAM>(&control));
    if (control == nullptr) {
        return;
    }
    RECT area{};
    if (GetClientRect(control, &area) == FALSE) {
        return;
    }
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    HICON shown = replacement.picture;
    const bool sized = width > 0 && height > 0;
    if (sized && (width != replacement.picture_width || height != replacement.picture_height)) {
        replacement.fitted = static_cast<HICON>(CopyImage(replacement.picture, IMAGE_ICON, width, height, 0U));
        if (replacement.fitted != nullptr) {
            shown = replacement.fitted;
        }
    }
    // The previous icon is the system's shared one; it is not destroyed.
    SendMessageW(control, STM_SETICON, reinterpret_cast<WPARAM>(shown), 0);
}

// The CBT hook: runs on this thread inside MessageBoxW.
LRESULT CALLBACK message_icon_hook(int code, WPARAM wparam, LPARAM lparam) noexcept {
    MessageIconReplacement* const replacement = active_message_icon;
    if (code == HCBT_ACTIVATE && replacement != nullptr && !(*replacement).attempted) {
        HWND activated = reinterpret_cast<HWND>(wparam);
        if (window_class_is(activated, dialog_class_name)) {
            (*replacement).attempted = true;
            apply_message_icon(activated, *replacement);
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

// Holds the picture and the hook for one MessageBoxW call; releases both
// and restores the outer box's replacement on every exit.
class MessageIconScope final {
public:
    explicit MessageIconScope(const HostMessageDialogRequest& request) noexcept : outer_(active_message_icon) {
        if (!request.icon_image.has_value() || message_icon_style(request.icon) == 0U) {
            return;
        }
        const HostImage& image = *request.icon_image;
        if (image.width == 0U || image.height == 0U) {
            return;
        }
        if (validate_host_image(image.view()) != HostImageError::none) {
            return;
        }
        // A message icon is small; a larger image is not an icon.
        if (image.width > maximum_message_icon_side || image.height > maximum_message_icon_side) {
            return;
        }
        const std::span<const HostImage> images(&image, 1U);
        replacement_.picture =
            gui_forms::host::detail::create_notify_icon_handle(images, static_cast<int>(image.width));
        if (replacement_.picture == nullptr) {
            return;
        }
        replacement_.picture_width = static_cast<int>(image.width);
        replacement_.picture_height = static_cast<int>(image.height);
        hook_ = SetWindowsHookExW(WH_CBT, message_icon_hook, nullptr, GetCurrentThreadId());
        if (hook_ == nullptr) {
            return;
        }
        active_message_icon = &replacement_;
    }
    MessageIconScope(const MessageIconScope&) = delete;
    MessageIconScope& operator=(const MessageIconScope&) = delete;
    ~MessageIconScope() {
        if (hook_ != nullptr) {
            UnhookWindowsHookEx(hook_);
        }
        active_message_icon = outer_;
        if (replacement_.fitted != nullptr) {
            DestroyIcon(replacement_.fitted);
        }
        if (replacement_.picture != nullptr) {
            DestroyIcon(replacement_.picture);
        }
    }

    // The largest side accepted, in pixels: a 32-unit icon at 800 % scale.
    static constexpr std::uint32_t maximum_message_icon_side = 256U;

private:
    MessageIconReplacement* outer_{};
    MessageIconReplacement replacement_{};
    HHOOK hook_{};
};

// Take-back over a message box (the macOS reference: run_alert_modal in
// appkit_host_services.mm; owner, round 3). While a model holds control, a
// box the program runs outside a model call must not answer the user's raw
// input: the user's press offers the take-back dialog instead
// (session_directory.hpp, native_input_held), and that dialog, a window
// outside modality, stays usable and on top over the box. Taking back only
// changes the control state: the box stays open and then answers the user.
//
// MessageBoxW runs its own modal loop, which hands every message it takes,
// for any window of the thread, to the thread's WH_MSGFILTER hooks
// (CallMsgFilter, code MSGF_DIALOGBOX) before the box sees it; a hook that
// returns nonzero has processed it, so the box never does. The hook below
// asks the gate for each user input message (buttons, keys, the wheel) not
// meant for a window outside modality, and swallows it while the gate holds;
// everything else (posted work, timers, paint, the take-back dialog's own
// input) passes, so the program keeps running and the dialog works. The
// gate is asked per message, so after the user takes back the same box
// passes the user's clicks and keys and answers them. A box raised during a
// model call never shows: the model-questions seam in
// HostServices::show_dialog answers it, on every host.

// Marks a window outside modality (ApplicationWindow::outside_modality: the
// presenter's take-back and countdown dialogs) for the hook; removed in
// WM_DESTROY.
constexpr wchar_t outside_modality_property[] = L"GUIForms.OutsideModality";

void mark_outside_modality(HWND window) noexcept {
    static_cast<void>(SetPropW(window, outside_modality_property, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1))));
}

void unmark_outside_modality(HWND window) noexcept {
    static_cast<void>(RemovePropW(window, outside_modality_property));
}

// Whether `window` (or the top-level window holding it) is outside modality.
bool outside_modality_window(HWND window) noexcept {
    if (window == nullptr) {
        return false;
    }
    const HWND top_level = GetAncestor(window, GA_ROOT);
    return top_level != nullptr && GetPropW(top_level, outside_modality_property) != nullptr;
}

// The user's input messages the hook holds: mouse buttons in the client and
// non-client areas, keys and their characters, and the wheel. Pointer moves
// pass (they answer nothing).
bool user_input_message(UINT message) noexcept {
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
    case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONUP: case WM_NCLBUTTONDBLCLK:
    case WM_NCRBUTTONDOWN: case WM_NCRBUTTONUP: case WM_NCRBUTTONDBLCLK:
    case WM_NCMBUTTONDOWN: case WM_NCMBUTTONUP: case WM_NCMBUTTONDBLCLK:
    case WM_NCXBUTTONDOWN: case WM_NCXBUTTONUP: case WM_NCXBUTTONDBLCLK:
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
    case WM_CHAR: case WM_SYSCHAR: case WM_DEADCHAR: case WM_SYSDEADCHAR:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: return true;
    default: return false;
    }
}

// A press: a button going down (a double-click's second press included) or
// a key going down that is not an auto-repeat (lParam bit 30, the previous
// key state).
bool press_message(const MSG& message) noexcept {
    switch (message.message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: return true;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        // A modifier alone (Alt-Tab's Alt) is no press; neither is a click
        // on the title bar or a frame (the WM_NC* messages): activating a
        // window never offers the take-back dialog (MCP round 4).
        const WPARAM virtual_key = message.wParam;
        const bool modifier = virtual_key == VK_MENU || virtual_key == VK_CONTROL || virtual_key == VK_SHIFT ||
                              virtual_key == VK_LWIN || virtual_key == VK_RWIN;
        const bool first = (static_cast<std::uint64_t>(message.lParam) & (1ULL << 30U)) == 0U;
        return first && !modifier;
    }
    default: return false;
    }
}

// The WH_MSGFILTER hook: runs on this thread inside the box's modal loop.
LRESULT CALLBACK message_input_hook(int code, WPARAM wparam, LPARAM lparam) noexcept {
    const bool dialog_loop = code == MSGF_DIALOGBOX || code == MSGF_MESSAGEBOX;
    if (dialog_loop && lparam != 0) {
        const MSG& message = *reinterpret_cast<const MSG*>(lparam);
        if (user_input_message(message.message) && !outside_modality_window(message.hwnd) &&
            gui_forms::detail::native_input_held(press_message(message))) {
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

// Holds the hook for one MessageBoxW call; unhooks on every exit. Installed
// whether or not a model holds control when the box opens, so a model that
// takes control while the box is up is held too; with no gate installed
// (no automation) the hook passes everything.
class MessageInputHoldScope final {
public:
    MessageInputHoldScope() noexcept
        : hook_(SetWindowsHookExW(WH_MSGFILTER, message_input_hook, nullptr, GetCurrentThreadId())) {}
    MessageInputHoldScope(const MessageInputHoldScope&) = delete;
    MessageInputHoldScope& operator=(const MessageInputHoldScope&) = delete;
    ~MessageInputHoldScope() {
        if (hook_ != nullptr) {
            UnhookWindowsHookEx(hook_);
        }
    }

private:
    HHOOK hook_{};
};

HostDialogResult native_message_dialog(HWND owner, std::uint64_t request_id,
                                       const HostMessageDialogRequest& request) {
    const std::wstring title = wide_from_utf8(request.title);
    const std::wstring message = wide_from_utf8(request.message);
    const MessageIconScope icon(request);
    const MessageInputHoldScope held;
    const int native_result = MessageBoxW(owner, message.c_str(), title.c_str(),
                                          native_message_style(request));
    HostMessageDialogResult value;
    switch (native_result) {
    case IDOK: value.choice = HostDialogChoice::ok; break;
    case IDCANCEL:
        value.choice = HostDialogChoice::cancel;
        value.outcome = HostDialogOutcome::cancelled;
        break;
    case IDYES: value.choice = HostDialogChoice::yes; break;
    case IDNO: value.choice = HostDialogChoice::no; break;
    case IDRETRY: value.choice = HostDialogChoice::retry; break;
    case IDABORT: value.choice = HostDialogChoice::abort; break;
    case IDIGNORE: value.choice = HostDialogChoice::ignore; break;
    case IDTRYAGAIN: value.choice = HostDialogChoice::try_again; break;
    case IDCONTINUE: value.choice = HostDialogChoice::continue_; break;
    default:
        return {{HostServiceError::backend_failure}, request_id,
                HostMessageDialogResult{}};
    }
    if (native_result != IDCANCEL) {
        value.outcome = HostDialogOutcome::accepted;
    }
    return {{}, request_id, value};
}

HostDialogResult native_color_dialog(HWND owner, std::uint64_t request_id,
                                     const HostColorDialogRequest& request,
                                     std::array<COLORREF, 16>& custom_colors) {
    const std::uint8_t red = static_cast<std::uint8_t>(request.initial_rgba >> 24U);
    const std::uint8_t green = static_cast<std::uint8_t>(request.initial_rgba >> 16U);
    const std::uint8_t blue = static_cast<std::uint8_t>(request.initial_rgba >> 8U);
    CHOOSECOLORW native{};
    native.lStructSize = sizeof(native);
    native.hwndOwner = owner;
    native.rgbResult = RGB(red, green, blue);
    native.lpCustColors = custom_colors.data();
    native.Flags = CC_ANYCOLOR | CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&native)) {
        const DWORD error = CommDlgExtendedError();
        return error == 0
            ? HostDialogResult{{}, request_id,
                  HostColorDialogResult{HostDialogOutcome::cancelled, 0U}}
            : HostDialogResult{{HostServiceError::backend_failure}, request_id,
                  HostColorDialogResult{}};
    }
    const std::uint32_t alpha = request.allow_alpha
        ? request.initial_rgba & 0xFFU : 0xFFU;
    const std::uint32_t rgba =
        (static_cast<std::uint32_t>(GetRValue(native.rgbResult)) << 24U) |
        (static_cast<std::uint32_t>(GetGValue(native.rgbResult)) << 16U) |
        (static_cast<std::uint32_t>(GetBValue(native.rgbResult)) << 8U) | alpha;
    return {{}, request_id,
            HostColorDialogResult{HostDialogOutcome::accepted, rgba}};
}

LPCWSTR native_cursor_identifier(CursorKind cursor) noexcept {
    switch (cursor) {
    case CursorKind::text: return IDC_IBEAM;
    case CursorKind::hand: return IDC_HAND;
    case CursorKind::crosshair: return IDC_CROSS;
    case CursorKind::resize_horizontal: return IDC_SIZEWE;
    case CursorKind::resize_vertical: return IDC_SIZENS;
    case CursorKind::wait: return IDC_WAIT;
    case CursorKind::forbidden: return IDC_NO;
    case CursorKind::resize_diagonal_down: return IDC_SIZENWSE;
    case CursorKind::resize_diagonal_up: return IDC_SIZENESW;
    case CursorKind::help: return IDC_HELP;
    case CursorKind::arrow: return IDC_ARROW;
    }
    return IDC_ARROW;
}

HCURSOR load_system_cursor(LPCWSTR identifier) noexcept {
    HCURSOR cursor = LoadCursorW(nullptr, identifier);
    if (cursor == nullptr && identifier != IDC_ARROW) {
        cursor = LoadCursorW(nullptr, IDC_ARROW);
    }
    if (cursor == nullptr) {
        cursor = reinterpret_cast<HCURSOR>(LoadImageW(
            nullptr, IDC_ARROW, IMAGE_CURSOR, 0, 0,
            LR_DEFAULTSIZE | LR_SHARED));
    }
    return cursor;
}

bool apply_system_cursor(CursorKind kind) noexcept {
    const LPCWSTR identifier = native_cursor_identifier(kind);
    HCURSOR cursor = load_system_cursor(identifier);
    if (cursor == nullptr) {
        return false;
    }
    HCURSOR previous = SetCursor(cursor);
    HCURSOR installed = GetCursor();
    const bool applied = installed != nullptr;
    if (trace_win32_input()) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr,
                                       "win32-input=cursor|kind:%u|identifier:%p|loaded:%p|"
                                       "previous:%p|installed:%p|applied:%d\n",
                                       static_cast<unsigned>(kind),
                                       static_cast<const void*>(identifier),
                                       static_cast<void*>(cursor), static_cast<void*>(previous),
                                       static_cast<void*>(installed), applied));
        static_cast<void>(std::fflush(stderr));
    }
    return applied;
}

// Shcore's entry point, typed from its declaration (house style section 2).
using GetDpiForMonitorFunction = decltype(&::GetDpiForMonitor);

GetDpiForMonitorFunction load_get_dpi_for_monitor() noexcept {
    HMODULE library = LoadLibraryExW(L"Shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return nullptr;
    }
    const FARPROC symbol = GetProcAddress(library, "GetDpiForMonitor");
    GetDpiForMonitorFunction function{};
    static_assert(sizeof(function) == sizeof(symbol));
    std::memcpy(&function, &symbol, sizeof(function));
    return function;
}

// The run's fixed device scale, or 0 to follow each monitor: the
// scale_override (WindowsHostOptions) of the window run_windows opens, or of
// the first window run_windows_application opens, which every window of the
// run then takes, popups included, and in which the monitors are reported.
// One scale for the whole desktop keeps desktop logical units and every
// window's logical units the same, so a popup lands where its owner put it
// (a capture at scale 1 on a 2x display). Set on the UI thread before the
// first window exists and read there only.
double& run_scale_override() noexcept {
    static double scale = 0.0;
    return scale;
}

// Development hook (GUI_FORMS_WINDOWS_SCALE, a number from 1 to 4): the
// fixed device scale of an application run whose first window asks for
// none, so that a program run through Application::run can be captured at
// one scale whatever the display; 0 when unset or out of range.
double development_scale_override() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build reads no environment variable (cmake/HighIntegrity.cmake).
    return 0.0;
#else
    const std::string value(gui_forms::detail::start_value(gui_forms::detail::StartVariable::windows_scale));
    if (value.empty()) {
        return 0.0;
    }
    char* end = nullptr;
    const double scale = std::strtod(value.c_str(), &end);
    const bool valid = end != value.c_str() && *end == '\0' && std::isfinite(scale) && scale >= 1.0 && scale <= 4.0;
    return valid ? scale : 0.0;
#endif
}

double native_monitor_scale(HMONITOR monitor) noexcept {
    if (run_scale_override() > 0.0) {
        return run_scale_override();
    }
    static const GetDpiForMonitorFunction get_dpi_for_monitor =
        load_get_dpi_for_monitor();
    UINT x = 96U;
    UINT y = 96U;
    if (get_dpi_for_monitor == nullptr ||
        FAILED(get_dpi_for_monitor(monitor, MDT_EFFECTIVE_DPI, &x, &y)) || x == 0U) {
        return 1.0;
    }
    return static_cast<double>(x) / 96.0;
}

#if defined(GUI_FORMS_GUEST_BUILD)
// The guest's file-open chooser, on a thread of its own (GuestFileChooser).
#include "windows_guest_chooser.inc"
#endif
#include "../services/windows_host_services.hpp"

Modifier modifiers() noexcept {
    Modifier result = Modifier::none;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        result = result | Modifier::shift;
    }
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        result = result | Modifier::control;
    }
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) {
        result = result | Modifier::alt;
    }
    if ((GetKeyState(VK_LWIN) & 0x8000) != 0 ||
        (GetKeyState(VK_RWIN) & 0x8000) != 0) {
        result = result | Modifier::meta;
    }
    return result;
}

PointerButton pointer_button(UINT message, WPARAM state) noexcept {
    switch (message) {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP: return PointerButton::primary;
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: return PointerButton::secondary;
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP: return PointerButton::middle;
    default:
        // WM_MOUSEMOVE identifies held buttons through wParam rather than the
        // message number. Preserve that state so WinForms-compatible custom
        // sliders can continue a drag by checking MouseEventArgs.Button.
        if ((state & MK_LBUTTON) != 0U) {
            return PointerButton::primary;
        }
        if ((state & MK_RBUTTON) != 0U) {
            return PointerButton::secondary;
        }
        if ((state & MK_MBUTTON) != 0U) {
            return PointerButton::middle;
        }
        return PointerButton::none;
    }
}

template <typename Function>
Function load_function(HMODULE module, const char* name) noexcept {
    static_assert(sizeof(Function) == sizeof(FARPROC));
    const FARPROC raw = GetProcAddress(module, name);
    Function function{};
    std::memcpy(&function, &raw, sizeof(function));
    return function;
}

// The window's DPI (GetDpiForWindow, Windows 10 1607), or 0 before it or
// for no window, where the system DPI's icon sizes serve.
UINT window_dpi(HWND window) noexcept {
    using GetDpiForWindowFunction = decltype(&::GetDpiForWindow);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr || window == nullptr) {
        return 0U;
    }
    const GetDpiForWindowFunction function = load_function<GetDpiForWindowFunction>(user32, "GetDpiForWindow");
    if (function == nullptr) {
        return 0U;
    }
    const UINT dpi = function(window);
    return dpi;
}

// The window's device scale as the system sees it, ignoring
// run_scale_override: the scale the system draws the window's frame at.
double query_system_scale(HWND window) noexcept {
    using GetDpiForWindowFunction = decltype(&::GetDpiForWindow);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        const GetDpiForWindowFunction function =
            load_function<GetDpiForWindowFunction>(
            user32, "GetDpiForWindow");
        if (function != nullptr && window != nullptr) {
            const UINT dpi = function(window);
            if (dpi != 0U) {
                return std::max(1.0, dpi / 96.0);
            }
        }
    }
    HDC dc = GetDC(window);
    const int dpi = dc == nullptr ? 96 : GetDeviceCaps(dc, LOGPIXELSX);
    if (dc != nullptr) {
        ReleaseDC(window, dc);
    }
    return std::max(1.0, dpi / 96.0);
}

// Drops the process's cached capabilities (windows_capabilities), so that
// the next window or run reads them again: Windows reported a change of
// the user's locale or input language. Any thread.
void refresh_windows_capabilities() noexcept;

// Whether the calling thread is in a single-threaded apartment its owner
// made (a guest's embedder): CoGetApartmentType reads it without making
// one.
[[nodiscard]] bool thread_in_single_threaded_apartment() noexcept {
    APTTYPE type{};
    APTTYPEQUALIFIER qualifier{};
    if (FAILED(CoGetApartmentType(&type, &qualifier))) {
        return false;
    }
    const bool single = type == APTTYPE_STA || type == APTTYPE_MAINSTA;
    return single;
}

double query_scale(HWND window) noexcept {
    if (run_scale_override() > 0.0) {
        return run_scale_override();
    }
    return query_system_scale(window);
}

// Grows the client rectangle `frame` (device pixels) by the decorations of
// a window with `style` and `extended_style` at device scale `scale`. The
// system draws the decorations at the monitor's scale, so under
// run_scale_override they are measured at the system's scale instead: at
// the overridden scale the client area came out larger by the difference
// (a 2x capture on a 1x display).
void adjust_client_frame(RECT& frame, DWORD style, DWORD extended_style,
                         double scale) noexcept {
    const double frame_scale = run_scale_override() > 0.0 ? query_system_scale(nullptr) : scale;
    using AdjustForDpiFunction = decltype(&::AdjustWindowRectExForDpi);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        const AdjustForDpiFunction function = load_function<AdjustForDpiFunction>(
            user32, "AdjustWindowRectExForDpi");
        if (function != nullptr && function(&frame, style, FALSE, extended_style,
                static_cast<UINT>(stxlib::round_to_i64_saturated(frame_scale * 96.0)))) {
            return;
        }
    }
    AdjustWindowRectEx(&frame, style, FALSE, extended_style);
}

void enable_best_dpi_awareness() noexcept {
    using SetContextFunction = decltype(&::SetProcessDpiAwarenessContext);
    using SetAwareFunction = decltype(&::SetProcessDPIAware);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        const SetContextFunction set_context =
            load_function<SetContextFunction>(
            user32, "SetProcessDpiAwarenessContext");
        if (set_context != nullptr && set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
        const SetAwareFunction set_aware = load_function<SetAwareFunction>(
            user32, "SetProcessDPIAware");
        if (set_aware != nullptr) {
            static_cast<void>(set_aware());
        }
    }
}

// dwmapi.dll's DwmSetWindowAttribute for the first show's cloak
// (set_window_cloak), typed from its declaration (house style section 2).
// Held in a function-local static, destroyed at exit with nothing to
// release (rule 1, tools/check_exit_statics.py).
using CloakAttributeFunction = decltype(&::DwmSetWindowAttribute);
static_assert(std::is_trivially_destructible_v<CloakAttributeFunction>);

CloakAttributeFunction load_cloak_attribute() noexcept {
    HMODULE library = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
        return nullptr;
    }
    const CloakAttributeFunction function = load_function<CloakAttributeFunction>(library, "DwmSetWindowAttribute");
    return function;
}

// Cloaks or uncloaks `window` (DWMWA_CLOAK). A cloaked window is shown
// and takes messages, but DWM composes nothing of it: a first show is
// cloaked until the WM_PAINT that puts the first frame on the window has
// run, so no show displays an empty or unpainted frame (owner: paint first,
// then display; first_frame_show.hpp). False where dwmapi.dll or DWM
// refuses, and the show is then as before.
bool set_window_cloak(HWND window, bool cloaked) noexcept {
    static const CloakAttributeFunction set_attribute = load_cloak_attribute();
    if (set_attribute == nullptr || window == nullptr) {
        return false;
    }
    const BOOL value = cloaked ? TRUE : FALSE;
    const bool accepted = SUCCEEDED(set_attribute(window, DWMWA_CLOAK, &value, sizeof(value)));
    return accepted;
}

// Whether a show command leaves the window minimised: such a first show is
// not cloaked, since no WM_PAINT follows it until the window is restored.
bool minimizing_show(int command) noexcept {
    const bool minimizing = command == SW_SHOWMINIMIZED || command == SW_MINIMIZE ||
                            command == SW_SHOWMINNOACTIVE || command == SW_FORCEMINIMIZE;
    return minimizing;
}


// Where the bundled faces come from: the embedded font pack, or in a development build
// (GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY) the first of GUI_FORMS_FONT_DIR and the checkout's
// assets/fonts that holds the required faces. None only when the pack does not open, which
// locate_bundled_fonts counts and reports (bundled_font_diagnostics, bundled_font_refusal).
//
// Resolved once per process (Windows start-up): every window and offscreen
// raster of the process asks for the same faces, and the lookup reads the
// environment and probes the file system. The first caller resolves it;
// a function-local static is initialized once even across threads.
gui_forms::detail::BundledFontLocation resolve_bundled_font_location() {
    std::array<gui_forms::detail::BundledFontCandidate, 2> candidates{};
    candidates[0].source = gui_forms::BundledFontSource::environment;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build reads no environment variable (cmake/HighIntegrity.cmake).
    // UTF-8 from the launch configuration, which reads the wide block.
    if (gui_forms::detail::start_value_set(gui_forms::detail::StartVariable::font_directory)) {
        const std::string_view override_directory =
            gui_forms::detail::start_value(gui_forms::detail::StartVariable::font_directory);
        candidates[0].directory = std::filesystem::path(
            std::u8string(reinterpret_cast<const char8_t*>(override_directory.data()), override_directory.size()));
    }
#endif
    candidates[1].source = gui_forms::BundledFontSource::source_tree;
    candidates[1].directory = gui_forms::detail::development_source_font_directory();
    const gui_forms::detail::BundledFontLocation location =
        gui_forms::detail::locate_bundled_fonts(candidates);
    return location;
}
// Resolved once and never destroyed (exit releases nothing,
// tools/check_exit_statics.py): made in static storage, so no destructor
// runs at exit.
gui_forms::detail::BundledFontLocation bundled_font_location() {
    using Location = gui_forms::detail::BundledFontLocation;
    static const gui_forms::detail::ProcessStatic<const Location> resolved{&resolve_bundled_font_location};
    return resolved.get();
}

// The bundled font set in gui_forms::detail::bundled_face_uses() order, as every host
// registers it (ADR-004), shared with every other raster given the same set. Nullptr when
// there is no source; a set missing a required face is refused when a raster registers it.
std::shared_ptr<gui_forms::detail::BundledFontSet> load_bundled_fonts(
    const gui_forms::detail::BundledFontLocation& location) {
    std::shared_ptr<gui_forms::detail::BundledFontSet> result =
        gui_forms::detail::shared_bundled_font_set(location, windows_sealed_pages());
    return result;
}

// One rectangle of whole device pixels inside a raster, half open.
struct DeviceArea final {
    int left{};
    int top{};
    int right{};
    int bottom{};
};

#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
// The whole device pixels a logical rectangle touches at `scale`, clamped to a
// raster of `width` by `height` pixels; the same rounding as the Skia raster's
// damage clip, so a copy covers every pixel a frame may have changed.
DeviceArea device_area(const Rect rect, const double scale, const int width, const int height) noexcept {
    const double left = std::floor(rect.x * scale);
    const double top = std::floor(rect.y * scale);
    const double right = std::ceil((rect.x + rect.width) * scale);
    const double bottom = std::ceil((rect.y + rect.height) * scale);
    DeviceArea area{};
    const double wide = static_cast<double>(width);
    const double high = static_cast<double>(height);
    area.left = gui_forms::detail::saturating_cast<int>(std::clamp(left, 0.0, wide));
    area.top = gui_forms::detail::saturating_cast<int>(std::clamp(top, 0.0, high));
    area.right = gui_forms::detail::saturating_cast<int>(std::clamp(right, static_cast<double>(area.left), wide));
    area.bottom = gui_forms::detail::saturating_cast<int>(std::clamp(bottom, static_cast<double>(area.top), high));
    return area;
}

// Copies `area` of a premultiplied BGRA8 raster into a 32-bit top-down DIB of
// the same extent, byte for byte (SK2: both are BGRA8, so nothing converts).
// With `opaque`, every copied pixel's alpha byte becomes 255, which is the
// premultiplied colour over black: its colour bytes need no change. The source
// rows are `source_row_bytes` apart; the DIB rows `target_width` pixels apart.
// Source and target never overlap: the raster and the DIB own separate memory.
void copy_raster_area(const std::byte* const source, const std::size_t source_row_bytes,
                      std::uint32_t* const target, const int target_width,
                      const DeviceArea area, const bool opaque) noexcept {
    if (area.right <= area.left || area.bottom <= area.top) {
        return;
    }
    const std::size_t columns = static_cast<std::size_t>(area.right - area.left);
    const std::size_t stride = static_cast<std::size_t>(target_width);
    const std::size_t first_column = static_cast<std::size_t>(area.left);
    if (!opaque) {
        for (int row = area.top; row < area.bottom; ++row) {
            const std::size_t row_index = static_cast<std::size_t>(row);
            const std::byte* const from = source + row_index * source_row_bytes + first_column * 4U;
            std::uint32_t* const to = target + row_index * stride + first_column;
            std::memcpy(to, from, columns * 4U);
        }
        return;
    }
    constexpr std::uint32_t opaque_alpha = 0xff000000U;
    for (int row = area.top; row < area.bottom; ++row) {
        const std::size_t row_index = static_cast<std::size_t>(row);
        const std::byte* const from = source + row_index * source_row_bytes + first_column * 4U;
        std::uint32_t* const to = target + row_index * stride + first_column;
        std::memcpy(to, from, columns * 4U);
        for (std::size_t column = 0; column < columns; ++column) {
            to[column] |= opaque_alpha;
        }
    }
}
#endif

// The window's raster (stage SK3). The Skia CPU painter draws every frame
// into its premultiplied BGRA8 surface, which is a top-down 32-bit DIB as it
// stands: nothing converts on the way to the window. Under
// GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB the frame's damaged device pixels are
// copied into the all-or-nothing DIB frame store: a frame reaches the screen
// only by committing a complete candidate, and a failed frame leaves the
// presented front and its key unchanged. Otherwise the presents copy the
// painter's pixels to the window directly.
class WindowsRaster final {
#if defined(GUI_FORMS_DIB_LIFECYCLE_TEST)
    friend struct DibHostFixture;
#endif
public:
    WindowsRaster() = default;
    WindowsRaster(const WindowsRaster&) = delete;
    WindowsRaster& operator=(const WindowsRaster&) = delete;

    // The painter frames draw with, and the window's text metrics provider.
    // Frames begin and end through this raster, never on the painter itself.
    [[nodiscard]] render::SkiaRaster& painter() noexcept { return canvas_; }

    // The window whose outer band this raster composes into what it presents
    // (owner ruling, 2026-12-04: the band is composed at present time, into
    // the one copy a frame goes out from, never drawn a second time); null
    // for none. Borrowed: the host clears it before the window goes.
    void set_band_window(Window* window) noexcept { band_window_ = window; }

    // Sizes the raster for `logical_size` at `device_scale`: the device pixels
    // covering it (ceiled), through resize(RasterExtent). True when frames of
    // that size can begin.
    bool resize(Size logical_size, double device_scale) {
        const std::optional<gui_forms::detail::PositiveFiniteScale> positive =
            gui_forms::detail::PositiveFiniteScale::of(device_scale);
        const double columns = std::ceil(logical_size.width * device_scale);
        const double rows = std::ceil(logical_size.height * device_scale);
        const double largest = static_cast<double>(std::numeric_limits<std::int32_t>::max());
        if (!positive || !std::isfinite(columns) || !std::isfinite(rows) || !(columns >= 0.0) || !(rows >= 0.0) ||
            columns > largest || rows > largest) {
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
            abort_frame();
            extent_.reset();
#endif
            return false;
        }
        const gui_forms::DeviceExtent device{gui_forms::detail::saturating_cast<std::uint32_t>(columns),
                                             gui_forms::detail::saturating_cast<std::uint32_t>(rows)};
        const bool sized = resize(gui_forms::detail::RasterExtent(device, *positive));
        return sized;
    }

    // Sizes the raster to `extent`'s device pixels exactly (the client area
    // as Win32 reports it), at its scale. True when frames of that size can
    // begin. A zero extent is accepted and begins no frame (transactional);
    // a failed resize keeps the presented front.
    bool resize(const gui_forms::detail::RasterExtent& extent) {
        const gui_forms::DeviceExtent device = extent.device();
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        abort_frame();
        extent_.reset();
        const double limit = static_cast<double>(detail::DibFrameStore::pixel_limit);
        const double columns = static_cast<double>(device.width);
        const double rows = static_cast<double>(device.height);
        if (columns > limit || rows > limit || (rows > 0.0 && columns > limit / rows)) {
            return false;
        }
        extent_ = extent;
        // The painter's surface is replaced, clear, when its extent changes;
        // the next frame then copies all of it.
        if (device.width > 0U && device.height > 0U && canvas_.resize(extent)) {
            dib_synchronized_ = false;
        }
        return true;
#else
        // The painter needs pixels: at least one a side.
        const gui_forms::DeviceExtent kept{std::max<std::uint32_t>(1U, device.width),
                                           std::max<std::uint32_t>(1U, device.height)};
        const gui_forms::detail::RasterExtent painted(kept, extent.scale());
        static_cast<void>(canvas_.resize(painted));
        const bool painter_sized = canvas_.pixel_width() == kept.width && canvas_.pixel_height() == kept.height;
        if (painter_sized) {
            extent_ = painted;
        } else {
            extent_.reset();
        }
        return painter_sized;
#endif
    }

    // The raster's extent in device pixels (0 when not sized) and its scale
    // (1 when not sized).
    [[nodiscard]] int width() const noexcept {
        const int result = extent_ ? static_cast<int>((*extent_).device().width) : 0;
        return result;
    }
    [[nodiscard]] int height() const noexcept {
        const int result = extent_ ? static_cast<int>((*extent_).device().height) : 0;
        return result;
    }
    [[nodiscard]] double scale() const noexcept {
        const double result = extent_ ? (*extent_).scale().value() : 1.0;
        return result;
    }

    // Begins a frame clipped to `damage` (the whole raster when empty). Only
    // the painter's pixels change until the frame commits or presents.
    bool begin_frame(const DamageRegion& damage) {
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        abort_frame();
        if (!extent_ || width() <= 0 || height() <= 0) {
            return false;
        }
#endif
        frame_damage_ = damage;
        if (canvas_.pixels() == nullptr) {
            return false;
        }
        canvas_.begin_frame(frame_damage_);
        frame_open_ = true;
        return true;
    }
    bool begin_frame() {
        const DamageRegion whole{};
        const bool begun = begin_frame(whole);
        return begun;
    }

#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Drops the open frame. The presented front and its key stay; the
    // painter's pixels may differ from them now, so the next frame copies the
    // whole raster.
    void abort_frame() noexcept {
        frames_.abort();
        if (!frame_open_) {
            return;
        }
        frame_open_ = false;
        dib_synchronized_ = false;
        canvas_.end_frame();
    }
    [[nodiscard]] bool matches_front(const PaintLeaseSnapshot& lease) const noexcept {
        const detail::DibFrameKey key = frames_.front_key();
        const detail::DibFrontView front = frames_.front();
        const bool matches = extent_.has_value() && frames_.has_front() && key.epoch == lease.surface_epoch &&
            key.revision == lease.content_revision && key.revision == lease.presented_revision &&
            key.scale == scale() && front.width == width() && front.height == height();
        return matches;
    }
    [[nodiscard]] bool commit_frame(HDC target, const RECT& damage, PaintReceipt receipt) {
        const std::span<const RECT> single(&damage, 1U);
        const bool committed = commit_frame(target, single, receipt);
        return committed;
    }
    // Ends the open frame, copies it into a DIB candidate and commits that,
    // presenting exactly `damage` (stage DP partial present). The swap stays
    // all-or-nothing: on any failure the front and its key are unchanged.
    [[nodiscard]] bool commit_frame(HDC target, std::span<const RECT> damage, PaintReceipt receipt) {
        if (!frame_open_) {
            return false;
        }
        canvas_.end_frame();
        const detail::DibFrameKey key{.revision = receipt.rendered_revision,
            .epoch = receipt.surface_epoch, .scale = scale()};
        const bool committed = publish(target, damage, key);
        return committed;
    }
#endif

    bool synchronize_images(const ImageRegistry& registry) {
        const bool synchronized = canvas_.synchronize_images(registry);
        return synchronized;
    }

#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Copies the committed front's `damage` to the window.
    [[nodiscard]] bool present(HDC target, const RECT& damage) const {
        const detail::DibFrameStatus status = frames_.expose(target, damage);
        const bool exposed = status == detail::DibFrameStatus::success;
        return exposed;
    }
#else
    // The areas a present composes the band and the focus ring in.
    [[nodiscard]] SurfaceRoot::PresentAreas composed_areas() const noexcept { return band_strips(); }
    // Ends the open frame; its pixels reach the window through present.
    void end_frame() {
        if (!frame_open_) {
            return;
        }
        frame_open_ = false;
        canvas_.end_frame();
    }
    // Copies the painter's `damage` to the window, straight from the
    // painter's pixels: they are a top-down 32-bit DIB already (SK2, BGRA8),
    // so GDI copies them unconverted. The window is a copy of the painter's
    // last frame. Its alpha is not presented: this profile keeps no window
    // backdrop alpha, which needs the transactional store.
    [[nodiscard]] bool present(HDC target, const RECT& damage) {
        const void* const source = canvas_.pixels();
        const std::size_t row_bytes = canvas_.row_bytes();
        if (target == nullptr || source == nullptr || width() <= 0 || height() <= 0 ||
            canvas_.pixel_width() != static_cast<std::uint32_t>(width()) ||
            canvas_.pixel_height() != static_cast<std::uint32_t>(height()) ||
            row_bytes % 4U != 0U || row_bytes / 4U > static_cast<std::size_t>(std::numeric_limits<LONG>::max())) {
            return false;
        }
        DeviceArea area{};
        area.left = std::clamp<int>(damage.left, 0, width());
        area.top = std::clamp<int>(damage.top, 0, height());
        area.right = std::clamp<int>(damage.right, area.left, width());
        area.bottom = std::clamp<int>(damage.bottom, area.top, height());
        if (area.right == area.left || area.bottom == area.top) {
            return true;
        }
        // One present: the area outside the outer band's strips straight
        // from the painter's frame, and each part of a strip it reaches
        // through a strip-sized scratch with the band composed (Windows
        // start-up: no full-frame copy).
        const std::byte* const pixels = static_cast<const std::byte*>(source);
        split_at_band(area);
        detail::DibBandSource frame_source{};
        frame_source.pixels = pixels;
        frame_source.row_bytes = row_bytes;
        frame_source.width = width();
        frame_source.height = height();
        bool presented = true;
        for (const DeviceArea& piece : band_pieces_.interior) {
            const RECT band{piece.left, piece.top, piece.right, piece.bottom};
            presented = detail::present_dib_band(target, frame_source, band) && presented;
        }
        for (const DeviceArea& piece : band_pieces_.strips) {
            presented = present_band_strip(target, pixels, row_bytes, piece) && presented;
        }
        return presented;
    }

    // Draws one live frame into the open frame under `region` without
    // presenting it; the frame sequence presents afterwards (stage DP
    // decision 2). Retained painting can follow in the same frame.
    [[nodiscard]] bool compose_live_surface_frame(const LiveSurfaceFrame& frame,
                                                  const Rect destination, const Rect region) {
        if (!frame || destination.empty() || region.empty() || !frame_open_) {
            return false;
        }
        canvas_.save();
        canvas_.clip_rect(region);
        const bool drawn = canvas_.draw_live_surface_frame(frame, destination, 1.0);
        canvas_.restore();
        return drawn;
    }
#endif

#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Draws one live surface under its clip and commits it with the front's
    // own key: live pixels are no new retained revision.
    [[nodiscard]] bool present_live_surface(
        HDC target, const LiveSurfacePresentation& presentation) {
        if (target == nullptr || !presentation.surface ||
            presentation.destination.empty() || presentation.clip.empty()) {
            return false;
        }
        DamageRegion clip;
        clip.add(presentation.clip);
        // A live drain is housekeeping: nothing here is caught.
        if (!begin_frame(clip)) {
            return false;
        }
        canvas_.save();
        canvas_.clip_rect(presentation.clip);
        canvas_.draw_live_surface(presentation.surface, presentation.destination, 1.0);
        canvas_.restore();
        canvas_.end_frame();
        const DeviceArea area = device_area(presentation.clip, scale(), width(), height());
        const RECT damage{area.left, area.top, area.right, area.bottom};
        const std::span<const RECT> single(&damage, 1U);
        const bool committed = publish(target, single, frames_.front_key());
        return committed;
    }
#endif

    bool save_bmp(std::wstring_view path) const {
        const PresentedPixels saved = presented_pixels();
        if (saved.pixels == nullptr || saved.width <= 0 || saved.height <= 0 || path.empty()) {
            return false;
        }
        const std::uint64_t pixel_bytes = static_cast<std::uint64_t>(saved.width) *
            static_cast<std::uint64_t>(saved.height) * 4U;
        if (pixel_bytes > std::numeric_limits<DWORD>::max()) {
            return false;
        }
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER bitmap{};
        file.bfType = 0x4d42;
        file.bfOffBits = sizeof(file) + sizeof(bitmap);
        file.bfSize = file.bfOffBits + static_cast<DWORD>(pixel_bytes);
        bitmap.biSize = sizeof(bitmap);
        bitmap.biWidth = saved.width;
        bitmap.biHeight = -saved.height;
        bitmap.biPlanes = 1;
        bitmap.biBitCount = 32;
        bitmap.biCompression = BI_RGB;
        bitmap.biSizeImage = static_cast<DWORD>(pixel_bytes);
        HANDLE output = CreateFileW(std::wstring(path).c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) {
            return false;
        }
        DWORD written{};
        bool ok = WriteFile(output, &file, sizeof(file), &written, nullptr) && written == sizeof(file) &&
                  WriteFile(output, &bitmap, sizeof(bitmap), &written, nullptr) && written == sizeof(bitmap);
        const std::size_t row_bytes = static_cast<std::size_t>(saved.width) * 4U;
        for (int row = 0; ok && row < saved.height; ++row) {
            const std::byte* const line = saved.pixels + static_cast<std::size_t>(row) * saved.row_bytes;
            ok = WriteFile(output, line, static_cast<DWORD>(row_bytes), &written, nullptr) &&
                 written == row_bytes;
        }
        CloseHandle(output);
        return ok;
    }

    // Whether the frames begun after this keep premultiplied alpha in the
    // DIB: true while the window's backdrop grant is not opaque (stage T5,
    // C2), so that DWM composes the client's alpha. Otherwise every copied
    // pixel is presented opaque.
    void set_frame_alpha(bool kept) noexcept { frame_alpha_ = kept; }
    [[nodiscard]] bool frame_alpha() const noexcept { return frame_alpha_; }

    // Encodes the presented pixels as a PNG through the renderer-neutral core
    // writer: with alpha when frames keep it (stage T5, PLAN.md §3), else
    // opaque.
    [[nodiscard]] bool encode_png(std::vector<std::byte>& output) const {
        output.clear();
        const PresentedPixels saved = presented_pixels();
        if (saved.pixels == nullptr || saved.width <= 0 || saved.height <= 0) {
            return false;
        }
        gui_forms::image::PngEncodeInput input;
        input.width = static_cast<std::uint32_t>(saved.width);
        input.height = static_cast<std::uint32_t>(saved.height);
        input.row_bytes = static_cast<std::uint64_t>(saved.row_bytes);
        input.pixels = std::span<const std::byte>(saved.pixels,
            saved.row_bytes * static_cast<std::size_t>(saved.height));
        input.order = gui_forms::image::PngChannelOrder::bgra;
        input.alpha = frame_alpha_ ? gui_forms::image::PngSourceAlpha::premultiplied
                                   : gui_forms::image::PngSourceAlpha::opaque;
        return gui_forms::image::encode_png(input, output);
    }

    // Registers the bundled faces with the painter. Faces share their bytes
    // with every other raster given the same set.
    void set_bundled_fonts(std::shared_ptr<gui_forms::detail::BundledFontSet> fonts) {
        bundled_fonts_ready_ = fonts && canvas_.register_bundled_fonts(std::move(fonts));
    }
    [[nodiscard]] bool bundled_fonts_ready() const noexcept { return bundled_fonts_ready_; }

public:
    // The pixels a capture and the invalidation overlay read: the committed
    // front (transactional), else the painter's last frame.
    struct PresentedPixels final {
        const std::byte* pixels{};
        std::size_t row_bytes{};
        int width{};
        int height{};
    };
    // Whether present() can copy a whole frame of the raster's extent now:
    // the committed front (transactional) or the painter's pixels match it.
    [[nodiscard]] bool holds_presentable_frame() const noexcept {
        const PresentedPixels shown = presented_pixels();
        const bool holds = extent_.has_value() && shown.pixels != nullptr && shown.width == width() &&
                           shown.height == height() && width() > 0 && height() > 0;
        return holds;
    }
    [[nodiscard]] PresentedPixels presented_pixels() const noexcept {
        PresentedPixels result{};
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        const detail::DibFrontView front = frames_.front();
        result.pixels = reinterpret_cast<const std::byte*>(front.pixels.data());
        result.row_bytes = static_cast<std::size_t>(front.width) * 4U;
        result.width = front.width;
        result.height = front.height;
#else
        result.pixels = static_cast<const std::byte*>(canvas_.pixels());
        result.row_bytes = canvas_.row_bytes();
        result.width = static_cast<int>(canvas_.pixel_width());
        result.height = static_cast<int>(canvas_.pixel_height());
#endif
        return result;
    }

private:

#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Copies the painter's ended frame into a new DIB candidate (the
    // candidate starts as a copy of the front) and commits it under `key`.
    // Only the frame's damage is copied while the front holds the painter's
    // previous frame; after any failure the whole raster is copied.
    [[nodiscard]] bool publish(HDC target, std::span<const RECT> damage, const detail::DibFrameKey key) {
        frame_open_ = false;
        const std::byte* const source = static_cast<const std::byte*>(canvas_.pixels());
        const bool extent_matches = canvas_.pixel_width() == static_cast<std::uint32_t>(width()) &&
                                    canvas_.pixel_height() == static_cast<std::uint32_t>(height());
        if (source == nullptr || !extent_matches) {
            dib_synchronized_ = false;
            return false;
        }
        const detail::DibFrameStatus begun = frames_.begin(width(), height());
        if (begun != detail::DibFrameStatus::success) {
            dib_synchronized_ = false;
            return false;
        }
        const detail::DibSurfaceView candidate = frames_.candidate();
        const std::size_t source_row_bytes = canvas_.row_bytes();
        const bool opaque = !frame_alpha_;
        if (!dib_synchronized_ || frame_damage_.empty()) {
            const DeviceArea whole{0, 0, width(), height()};
            copy_raster_area(source, source_row_bytes, candidate.pixels.data(), width(), whole, opaque);
        } else {
            const std::span<const Rect> rectangles = frame_damage_.rectangles();
            for (std::size_t index = 0; index < rectangles.size(); ++index) {
                const DeviceArea area = device_area(rectangles[index], scale(), width(), height());
                copy_raster_area(source, source_row_bytes, candidate.pixels.data(), width(), area, opaque);
            }
        }
        const SurfaceRoot::PresentAreas band =
            compose_band_into_candidate(candidate, source, source_row_bytes, opaque);
        const detail::DibFrameStatus status = frames_.commit(target, damage, key);
        frames_.abort();
        const bool committed = status == detail::DibFrameStatus::success;
        dib_synchronized_ = committed;
        if (committed) {
            front_band_strips_ = band;
        }
        return committed;
    }

public:
    // A change of the outer band alone (owner ruling, 2026-12-04): a new
    // candidate from the front with the band composed again from the
    // painter's held frame, committed with the front's own key and
    // presenting `damage` (the band's changed strips) once. False, changing
    // nothing, when the front is not the painter's frame.
    [[nodiscard]] bool publish_band(HDC target, std::span<const RECT> damage) {
        if (!dib_synchronized_ || frame_open_ || !frames_.has_front()) {
            return false;
        }
        const std::byte* const source = static_cast<const std::byte*>(canvas_.pixels());
        if (source == nullptr || canvas_.pixel_width() != static_cast<std::uint32_t>(width()) ||
            canvas_.pixel_height() != static_cast<std::uint32_t>(height())) {
            return false;
        }
        const detail::DibFrameStatus begun = frames_.begin(width(), height());
        if (begun != detail::DibFrameStatus::success) {
            return false;
        }
        const detail::DibSurfaceView candidate = frames_.candidate();
        const SurfaceRoot::PresentAreas band =
            compose_band_into_candidate(candidate, source, canvas_.row_bytes(), !frame_alpha_);
        const detail::DibFrameStatus status = frames_.commit(target, damage, frames_.front_key());
        frames_.abort();
        const bool committed = status == detail::DibFrameStatus::success;
        if (committed) {
            front_band_strips_ = band;
        }
        return committed;
    }

private:
#endif

    // The areas band_window_ composes at present time, in device pixels: its
    // band's strips and its focus ring's pieces; empty when it composes
    // nothing.
    [[nodiscard]] SurfaceRoot::PresentAreas band_strips() const noexcept {
        if (band_window_ == nullptr || !(*band_window_).composes_at_present() || width() <= 0 || height() <= 0) {
            return {};
        }
        const SurfaceRoot::PresentAreas strips = (*band_window_).present_areas(
            scale(), static_cast<std::uint32_t>(width()), static_cast<std::uint32_t>(height()));
        return strips;
    }

#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // The parts of one present's area: `interior` outside every band strip,
    // presented from the painter's frame, and `strips`, each the area's
    // part of one strip, presented through the scratch. Refilled by each
    // split_at_band; the capacity is kept between presents.
    struct BandPieces final {
        std::vector<DeviceArea> interior;
        std::vector<DeviceArea> strips;
        std::vector<DeviceArea> remaining;
    };

    // Splits `area` (not empty) at the composed areas (band_strips) into
    // band_pieces_. Subtracting each from what is left of the area leaves
    // the interior, and gives a pixel two areas share to the first of them
    // (either way the whole composition is drawn there). Each subtraction cuts a piece
    // into at most four (above, below, left and right of the strip).
    void split_at_band(const DeviceArea area) {
        band_pieces_.interior.clear();
        band_pieces_.strips.clear();
        band_pieces_.interior.push_back(area);
        const SurfaceRoot::PresentAreas strips = band_strips();
        for (const DevicePixelRect& strip : strips) {
            if (strip.right <= strip.left || strip.bottom <= strip.top) {
                continue;
            }
            band_pieces_.remaining.clear();
            for (const DeviceArea& piece : band_pieces_.interior) {
                const int left = std::max(piece.left, strip.left);
                const int top = std::max(piece.top, strip.top);
                const int right = std::min(piece.right, strip.right);
                const int bottom = std::min(piece.bottom, strip.bottom);
                if (left >= right || top >= bottom) {
                    band_pieces_.remaining.push_back(piece);
                    continue;
                }
                band_pieces_.strips.push_back(DeviceArea{left, top, right, bottom});
                if (piece.top < top) {
                    band_pieces_.remaining.push_back(DeviceArea{piece.left, piece.top, piece.right, top});
                }
                if (bottom < piece.bottom) {
                    band_pieces_.remaining.push_back(DeviceArea{piece.left, bottom, piece.right, piece.bottom});
                }
                if (piece.left < left) {
                    band_pieces_.remaining.push_back(DeviceArea{piece.left, top, left, bottom});
                }
                if (right < piece.right) {
                    band_pieces_.remaining.push_back(DeviceArea{right, top, piece.right, bottom});
                }
            }
            band_pieces_.interior.swap(band_pieces_.remaining);
        }
    }

    // Presents `piece` (inside one band strip) of the painter's frame
    // `source` through band_scratch_: the piece's rows copied there, the
    // band and the ring composed over them (compose_band_region), and the scratch
    // presented at the piece's place. The painter's frame is never drawn
    // on. The scratch grows to the largest piece and is kept.
    [[nodiscard]] bool present_band_strip(HDC target, const std::byte* source, std::size_t row_bytes,
                                          const DeviceArea piece) {
        const std::size_t columns = static_cast<std::size_t>(piece.right - piece.left);
        const std::size_t rows = static_cast<std::size_t>(piece.bottom - piece.top);
        const std::size_t piece_row_bytes = columns * 4U;
        std::size_t piece_bytes = 0U;
        if (__builtin_mul_overflow(piece_row_bytes, rows, &piece_bytes)) {
            return false;
        }
        if (band_scratch_.size() < piece_bytes) {
            band_scratch_.resize(piece_bytes);
        }
        const std::size_t column_offset = static_cast<std::size_t>(piece.left) * 4U;
        for (std::size_t row = 0U; row < rows; ++row) {
            const std::size_t from = (static_cast<std::size_t>(piece.top) + row) * row_bytes + column_offset;
            std::memcpy(band_scratch_.data() + row * piece_row_bytes, source + from, piece_row_bytes);
        }
        InvalidationOverlayTarget region{};
        region.pixels = std::span<std::byte>(band_scratch_.data(), piece_bytes);
        region.width = static_cast<std::uint32_t>(columns);
        region.height = static_cast<std::uint32_t>(rows);
        region.row_bytes = piece_row_bytes;
        const DevicePixelRect placed{piece.left, piece.top, piece.right, piece.bottom};
        (*band_window_).compose_band_region(region, placed, static_cast<std::uint32_t>(width()),
                                            static_cast<std::uint32_t>(height()), scale());
        detail::DibBandSource strip_source{};
        strip_source.pixels = band_scratch_.data();
        strip_source.row_bytes = piece_row_bytes;
        strip_source.width = static_cast<int>(columns);
        strip_source.height = static_cast<int>(rows);
        const RECT whole{0, 0, static_cast<LONG>(columns), static_cast<LONG>(rows)};
        const POINT destination{piece.left, piece.top};
        const bool presented = detail::present_dib_band_at(target, strip_source, whole, destination);
        return presented;
    }
#else
    // Into a DIB candidate (a copy of the front): the painter's pixels again
    // where the band and the ring were in the front and where they are now,
    // then both composed over them, so the band never compounds and the front, which
    // every expose copies from, holds it. The strips it was composed in are
    // returned, for front_band_strips_ once the candidate is committed.
    SurfaceRoot::PresentAreas compose_band_into_candidate(const detail::DibSurfaceView& candidate,
                                                          const std::byte* source, std::size_t source_row_bytes,
                                                          bool opaque) {
        const SurfaceRoot::PresentAreas strips = band_strips();
        for (const DevicePixelRect& strip : front_band_strips_) {
            const DeviceArea area{strip.left, strip.top, strip.right, strip.bottom};
            copy_raster_area(source, source_row_bytes, candidate.pixels.data(), width(), area, opaque);
        }
        InvalidationOverlayTarget target{};
        target.pixels = std::as_writable_bytes(candidate.pixels);
        target.width = static_cast<std::uint32_t>(width());
        target.height = static_cast<std::uint32_t>(height());
        target.row_bytes = static_cast<std::size_t>(width()) * 4U;
        for (const DevicePixelRect& strip : strips) {
            // Copied and composed area by area: where the ring lies over the
            // band the second area starts from the raster again, so nothing
            // is composed twice.
            const DeviceArea area{strip.left, strip.top, strip.right, strip.bottom};
            copy_raster_area(source, source_row_bytes, candidate.pixels.data(), width(), area, opaque);
            (*band_window_).compose_band(target, scale(), strip);
        }
        return strips;
    }
#endif

    render::SkiaRaster canvas_;
    // The window whose band is composed into what this raster presents
    // (set_band_window), and the strip-sized scratch a default-build
    // present composes it in, with the present's pieces (split_at_band);
    // transactional: the strips the front holds the band in.
    Window* band_window_{};
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    std::vector<std::byte> band_scratch_;
    BandPieces band_pieces_;
#else
    SurfaceRoot::PresentAreas front_band_strips_{};
#endif
    // The frame's damage, as admitted, for the copy into the DIB.
    DamageRegion frame_damage_;
    // The raster's one stored fact: its device extent and scale (none until
    // a resize sizes it, or after one that failed).
    std::optional<gui_forms::detail::RasterExtent> extent_{};
    bool frame_open_{};
    bool frame_alpha_{};
    bool bundled_fonts_ready_{};
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Whether the DIB front holds the painter's pixels outside the next
    // frame's damage.
    bool dib_synchronized_{};
    detail::DibFrameStore frames_;
#endif
};

// Only the UI thread reads or revokes window. A retained callback owns no host
// or native window; the immutable thread id is checked before mutable access.
struct TitleCallbackState final {
    const DWORD thread{GetCurrentThreadId()};
    HWND window{};
};
// The window the program's posting functions reach (host_ready's managed
// dispatch and close), from any thread. The functions observe it and
// outlive the host state: WM_DESTROY and the state's destructor clear the
// window under the lock, and a post runs under it, so a post never reaches
// a window that is gone or a handle reused by another (audit 2026-12-20
// L04-001).
struct PostCallbackState final {
    stxlib::Mutex mutex{};
    HWND window{};
    void bind(HWND bound) noexcept {
        const stxlib::ScopedLock guard(mutex);
        window = bound;
    }
};
struct PostToWindow final {
    std::weak_ptr<PostCallbackState> owner{};
    UINT message{};
    void operator()() const noexcept {
        const std::shared_ptr<PostCallbackState> state = owner.lock();
        if (!state) {
            return;
        }
        const stxlib::ScopedLock guard((*state).mutex);
        if ((*state).window != nullptr) {
            static_cast<void>(PostMessageW((*state).window, message, 0, 0));
        }
    }
};
struct RequestWindowTitle final {
    std::weak_ptr<TitleCallbackState> owner{};
    HostServiceStatus operator()(const std::string_view title) const {
        const std::shared_ptr<TitleCallbackState> state = owner.lock();
        if (!state) {
            return {HostServiceError::after_shutdown};
        }
        if ((*state).thread != GetCurrentThreadId()) {
            return {HostServiceError::wrong_thread};
        }
        if ((*state).window == nullptr) {
            return {HostServiceError::after_shutdown};
        }
        try {
            if (title.size() > 65536U || title.find('\0') != std::string_view::npos ||
                !validate_utf8(title).valid()) {
                return {HostServiceError::invalid_argument};
            }
            const std::wstring native = wide_from_utf8(title);
            if (!SetWindowTextW((*state).window, native.c_str())) {
                return {HostServiceError::backend_failure};
            }
            return {};
        } catch (...) { return {HostServiceError::backend_failure}; }
    }
};
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
// The Windows copy path for the presentation shim (docs/user/presentation.md),
// used while host scroll is on (GUI_FORMS_PRESENT=scroll): copy() is the DIB
// present, each rectangle validated as it reaches the window; scroll() moves
// the window's own pixels with ScrollWindowEx (detail::scroll_window_pixels),
// after which the shim copies only the strip the move exposed. A scroll
// that cannot be moved whole is refused, and the shim copies its whole area.
//
// The raster is the frame's source: copy() reads it, not the frame the shim
// passes, which describes the same pixels. `window`, `target`, `copied` and
// `overlay_shown` are set by the host for one present and `target` and
// `copied` cleared after it. One execution context: the window's UI thread.
class WindowsCopyPath final : public presentation::PresentationCopyPath, public LibraryAllocated {
public:
    explicit WindowsCopyPath(WindowsRaster& raster) noexcept : raster_(raster) {}

    [[nodiscard]] bool scrolls() const noexcept override { return true; }

    bool scroll(const presentation::PresentScrollPlan& plan) override {
        if (window == nullptr || target == nullptr) {
            return false;
        }
        // The invalidation overlay draws on the window outside the raster:
        // its outlines would move with the pixels.
        if (overlay_shown) {
            return false;
        }
        // A child window keeps its own pixels; ScrollWindowEx without
        // SW_SCROLLCHILDREN neither moves it nor reports what lies under it.
        if (GetWindow(window, GW_CHILD) != nullptr) {
            return false;
        }
        const bool moved = detail::scroll_window_pixels(window, plan);
        return moved;
    }

    presentation::PresentOutcome copy(const presentation::PresentSourcePixels& source,
                                      std::span<const presentation::PresentRect> rects) override {
        static_cast<void>(source);
        if (target == nullptr) {
            return presentation::PresentOutcome::failed;
        }
        bool presented = true;
        for (std::size_t index = 0U; index < rects.size(); ++index) {
            const presentation::PresentRect rect = rects[index];
            const RECT device{rect.left, rect.top, rect.right, rect.bottom};
            if (device.right <= device.left || device.bottom <= device.top) {
                continue;
            }
            if (!raster_.present(target, device)) {
                presented = false;
                continue;
            }
            if (window != nullptr) {
                ValidateRect(window, &device);
            }
            if (copied != nullptr) {
                (*copied).device_pixels += rect.area();
                ++(*copied).rectangles;
            }
        }
        const presentation::PresentOutcome outcome =
            presented ? presentation::PresentOutcome::presented : presentation::PresentOutcome::failed;
        return outcome;
    }

    HWND window{};
    HDC target{};
    PresentedArea* copied{};
    bool overlay_shown{};

private:
    WindowsRaster& raster_;
};
#endif

class WindowsHostState;
class WindowsApplicationRun;
// As TitleCallbackState: only the UI thread reads or revokes host. The
// operation owns no host; it reaches the host only while the window lives.
struct ClientSizeCallbackState final {
    const DWORD thread{GetCurrentThreadId()};
    WindowsHostState* host{};
};
struct RequestClientSize final {
    std::weak_ptr<ClientSizeCallbackState> owner{};
    HostServiceStatus operator()(Size client_size) const;
};
class WindowsHostState final : private windows_detail::DirectManipulationInput::Sink, public LibraryAllocated {
    // Reaches request_client_size through its revocable callback state.
    friend struct RequestClientSize;
#if defined(GUI_FORMS_DIB_LIFECYCLE_TEST)
    friend struct DibHostFixture;
#endif
#if defined(GUI_FORMS_WINDOWS_SCROLL_COPY_TEST)
    friend struct ScrollCopyHostFixture;
#endif
#if defined(GUI_FORMS_WINDOWS_LIVE_IDLE_TEST)
    friend struct LiveIdleHostFixture;
#endif
#if defined(GUI_FORMS_WINDOWS_SCHEDULE_WAKE_TEST)
    friend struct ScheduleWakeHostFixture;
#endif
#if defined(GUI_FORMS_WINDOWS_DROP_TEST)
    friend struct DropHostFixture;
#endif
#if defined(GUI_FORMS_WINDOWS_FIRST_FRAME_TEST)
    friend struct FirstFrameHostFixture;
#endif
public:
    WindowsHostState(std::unique_ptr<Window> model, WindowsHostOptions options)
        : model_(std::move(model)), options_(std::move(options)),
          services_(), session_(*model_, windows_capabilities(), &services_) {
        // The availability record (stage DP). Both the default host and the
        // transactional store present each damage rectangle.
        PresentationDeclaration presentation;
        presentation.contract_version = paint_contract_version;
        presentation.extensions.partial_present = true;
        (*model_).declare_presentation(presentation);
        // A high-resolution timer keeps the live clock's deadlines to well
        // under a millisecond; an ordinary one rounds them to the system
        // timer resolution (15.6 ms by default), which beats against the
        // display's refresh.
        live_frame_clock_ = CreateWaitableTimerExW(
            nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (live_frame_clock_ == nullptr) {
            live_frame_clock_ = CreateWaitableTimerExW(
                nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        }
        // The scheduler clock for near wakes (audit N63), high resolution
        // where the system offers it. Without one, every wake uses SetTimer.
        scheduler_clock_ = CreateWaitableTimerExW(
            nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (scheduler_clock_ == nullptr) {
            scheduler_clock_ = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
        }
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        qpc_frequency_ = frequency.QuadPart;
        const HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (dwm != nullptr) {
            dwm_composition_timing_ = reinterpret_cast<DwmCompositionTimingFunction>(
                reinterpret_cast<void*>(GetProcAddress(dwm, "DwmGetCompositionTimingInfo")));
        }
    }

    ~WindowsHostState() {
        (*post_state_).bind(nullptr);
        (*title_state_).window = nullptr;
        (*size_state_).host = nullptr;
        accessibility_.detach();
        // The vertical-blank thread reads nothing of the window, but goes
        // first: it outlives no state it was started with.
        (*vblank_clock_).forget(this);
        own_vblank_clock_.stop();
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
        drop_registration_.revoke();
#endif
        // The modal live clock posts to the window: stop it first.
        if (modal_live_clock_ != nullptr) {
            stop_modal_live_clock();
            CloseThreadpoolWait(modal_live_clock_);
            modal_live_clock_ = nullptr;
        }
        // Initialization can unwind before WM_DESTROY. Detach the callback
        // address before releasing the native window so no later message can
        // reach this partially destroyed owner.
        if (hwnd_ != nullptr) {
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (live_frame_clock_ != nullptr) {
            CancelWaitableTimer(live_frame_clock_);
            CloseHandle(live_frame_clock_);
            live_frame_clock_ = nullptr;
        }
        if (scheduler_clock_ != nullptr) {
            CancelWaitableTimer(scheduler_clock_);
            CloseHandle(scheduler_clock_);
            scheduler_clock_ = nullptr;
        }
        if (model_) {
            (*model_).set_live_surface_idle_wake_handler({});
            (*model_).set_paint_wake_handler({});
            (*model_).set_schedule_wake_handler({});
            (*model_).set_text_metrics_provider(nullptr);
            (*model_).set_framebuffer_painter(nullptr);
            raster_.set_band_window(nullptr);
        }
        session_.shutdown();
        services_.shutdown();
    }

    void bind_window(HWND window) noexcept {
        if (native_phase_ != NativePhase::creating) {
            return;
        }
        hwnd_ = window;
        (*post_state_).bind(window);
        (*title_state_).window = window;
        (*size_state_).host = this;
        services_.bind_owner(window, *model_);
        native_phase_ = NativePhase::bound;
    }

    bool initialize(HWND window) {
        if (native_phase_ != NativePhase::bound || window == nullptr || hwnd_ != window) {
            return false;
        }
        hwnd_ = window;
        // The monitors DWM does not time are timed by their own vertical
        // blanks (report_display_timing); without DXGI they keep their mode
        // rate. A run's shared clock is started by the run.
        if (vblank_clock_ == &own_vblank_clock_) {
            static_cast<void>(own_vblank_clock_.start());
        }
        const std::optional<gui_forms::detail::PositiveFiniteScale> own = gui_forms::detail::PositiveFiniteScale::of(options_.scale_override);
        scale_ = own ? (*own).value() : query_scale(window);
        // The program's icon at this monitor's DPI, unless the program set
        // its own (windows_program_icon.hpp).
        services_.apply_program_icons(window_dpi(window));
        const gui_forms::detail::BundledFontLocation font_location = bundled_font_location();
        std::shared_ptr<gui_forms::detail::BundledFontSet> fonts = load_bundled_fonts(font_location);
        RECT client{};
        GetClientRect(window, &client);
        const Size logical{(client.right - client.left) / scale_,
                           (client.bottom - client.top) / scale_};
        // The client area's device pixels, as Win32 reports them.
        static_cast<void>(raster_.resize(client_extent(client)));
        raster_.set_bundled_fonts(std::move(fonts));
        const bool fonts_ready = raster_.bundled_fonts_ready();
        render::SkiaRaster& painter = raster_.painter();
        (*model_).set_text_metrics_provider(fonts_ready ? &painter : nullptr);
        // The outer band is composed at present time (owner ruling,
        // 2026-12-04; WindowsRaster composes it into each present), its strips rendered
        // through the painter.
        (*model_).set_band_presented(true);
        raster_.set_band_window(model_.get());
        (*model_).set_framebuffer_painter(fonts_ready ? &painter : nullptr);
        (*model_).metrics().set_renderer(
            fonts_ready
                ? "Win32 DIB · Skia CPU raster · STXlib text · owned PNG · bundled fonts"
                : "Win32 DIB · Skia CPU raster · incomplete bundled font pack",
            true);
        // One attach carries the compositor state, the input settings and
        // the window state (Windows start-up): one write and one settle in
        // the model, and the one collect at the end of initialize, where
        // three reports after the attach made three of each.
        HostAttachEvent attach{logical, scale_};
        const CompositorGeneration first_generation{compositor_generation_.value + 1U};
        attach.compositor.set(detail::read_windows_compositor_state(hwnd_, first_generation));
        const HostInputSettingsEvent input = read_input_settings();
        attach.input_settings.set(input);
        const NativeWindowState state = detail::read_windows_window_state(hwnd_);
        attach.window_state.set(state);
        const HostDispatchResult attached = dispatch(std::move(attach));
        if (!attached.accepted()) {
            return false;
        }
        native_phase_ = NativePhase::attached;
        reported_scale_ = scale_;
        compositor_generation_ = first_generation;
        reported_input_settings_ = input;
        reported_window_state_ = state;
        // Precision-touchpad pinch and pan (windows_direct_manipulation.hpp),
        // engaged only while the window wants gestures (sync_manipulation);
        // otherwise Windows keeps sending the pan as WM_MOUSEWHEEL and the
        // pinch as Ctrl+wheel, exactly as without it.
        sync_manipulation();
        // The accessibility attach, the touch and pen feedback and the drop
        // target wait for the first frame (finish_start_up).
        // From any thread: through the window the wakes observe.
        (*model_).set_dispatch_wake_handler(PostToWindow{post_state_, managed_dispatch_message});
        (*model_).set_paint_wake_handler(
            gui_forms::detail::BoundMemberFunction<
                void (WindowsHostState::*)() noexcept>(
                    *this, &WindowsHostState::request_render_wake));
        // What this host reports to the window's draw trace: every
        // InvalidateRect of damage, each WM_PAINT with its update region
        // and duration, and each band blit it presents without one.
        DrawTraceHostReport draw_report{};
        draw_report.host = "windows";
        draw_report.invalidations = true;
        draw_report.draws = true;
        draw_report.draw_rectangles = true;
        draw_report.draw_durations = true;
        (*model_).declare_draw_trace_host(draw_report);
        // A frame request made outside the frame poll (a Timer restarted
        // from another window's callback, the idle frames a paint arms)
        // posts schedule_wake_message, whose handler polls and re-arms. The
        // model calls this at once if it already has a wake; the message
        // waits in the queue until the window is ready.
        (*model_).set_schedule_wake_handler(
            gui_forms::detail::BoundMemberFunction<
                void (WindowsHostState::*)() noexcept>(
                    *this, &WindowsHostState::post_schedule_wake));
        (*model_).set_live_surface_idle_wake_handler(PostLiveSurfaceWake{hwnd_});
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // The painter keeps its pixels between frames, so a scroll's pixels
        // can be moved instead of repainted (apply_scroll_copies). The
        // transactional store presents committed DIB candidates instead and
        // repaints scrolled viewports.
        (*model_).set_scroll_copies_supported(true);
#endif
        if (options_.host_ready) {
            options_.host_ready(
                PostToWindow{post_state_, managed_dispatch_message},
                PostToWindow{post_state_, program_close_message},
                gui_forms::detail::BoundMemberFunction<
                    HostDialogResult (HostServices::*)(
                        const HostDialogRequest&)>(
                            services_, &HostServices::show_dialog),
                gui_forms::detail::BoundMemberFunction<
                    HostClipboardTextResult (HostServices::*)()>(
                        services_, &HostServices::read_clipboard_text),
                gui_forms::detail::BoundMemberFunction<
                    HostServiceStatus (HostServices::*)(std::string_view)>(
                        services_, &HostServices::write_clipboard_text));
        }
        if (options_.full_screen_ready) {
            options_.full_screen_ready(gui_forms::detail::BoundMemberFunction<void (WindowsHostState::*)() noexcept>(
                *this, &WindowsHostState::toggle_full_screen));
        }
        if (options_.title_ready) {
            options_.title_ready(RequestWindowTitle{title_state_});
        }
        if (options_.client_size_ready) {
            options_.client_size_ready(RequestClientSize{size_state_});
        }
        if (options_.visibility_ready) {
            options_.visibility_ready(
                gui_forms::detail::BoundMemberFunction<void (WindowsHostState::*)() noexcept>(
                    *this, &WindowsHostState::show_window),
                gui_forms::detail::BoundMemberFunction<void (WindowsHostState::*)() noexcept>(
                    *this, &WindowsHostState::hide_window));
        }
        // The window is ready before the initialization turn: a callback in
        // it may run a nested loop (a modal window shown from posted work),
        // whose messages for this window, its managed wakes included, a window
        // that is not ready would drop.
        native_phase_ = NativePhase::ready;
        // One FIFO initialization turn runs before presentation. Work posted by
        // those callbacks stays deferred to the ordinary next host turn.
        static_cast<void>((*model_).drain_posted_work());
        if (options_.dispatch_pending) {
            options_.dispatch_pending();
        }
        collect_damage();
        return true;
    }

    // Reports the native window's state (HostWindowStateEvent; owner,
    // 2026-11-08: the window outer band) after attach and whenever it
    // changes: WM_SIZE (maximize, restore, and a snap's resize),
    // WM_EXITSIZEMOVE (a snap by dragging) and WM_STYLECHANGED (a caption
    // removed for full screen). The session passes full screen to the band
    // and asks DWM for the corners again, which the state may square. A
    // report refused (before attach, after close) is tried again on the
    // next change.
    // The state is read whole from the OS each time (minimized included:
    // the model rests while it holds), never kept from the host's own
    // requests.
    void report_window_state() {
        const NativeWindowState state = detail::read_windows_window_state(hwnd_);
        if (reported_window_state_ == state) {
            return;
        }
        const HostDispatchResult reported = dispatch(HostWindowStateEvent{state});
        if (!reported.accepted()) {
            return;
        }
        reported_window_state_ = state;
        collect_damage();
    }

    // Reports DWM's state to the window (stage T5, C2): after attach, and
    // whenever a message may have changed a setting it reads. A reading
    // that differs from the window's last report only by its generation is
    // not sent.
    void report_compositor_state() {
        const CompositorGeneration next{compositor_generation_.value + 1U};
        const CompositorState state = detail::read_windows_compositor_state(hwnd_, next);
        CompositorState unchanged = state;
        unchanged.generation = (*model_).compositor_state().generation;
        if (compositor_generation_.value != 0U && unchanged == (*model_).compositor_state()) {
            return;
        }
        compositor_generation_ = next;
        if (state.assistive_technology) {
            arm_assistive_check();
        }
        static_cast<void>(dispatch(HostCompositorEvent{state}));
        collect_damage();
    }

    // A UI Automation client asked for the tree, or one listens: ask again
    // within a second (at most once a second), so a client arriving or
    // leaving reaches CompositorState::assistive_technology.
    void arm_assistive_check() noexcept {
        if (assistive_timer_armed_ || hwnd_ == nullptr) {
            return;
        }
        assistive_timer_armed_ = SetTimer(hwnd_, assistive_timer, assistive_timer_milliseconds, nullptr) != 0;
    }

    void check_assistive_technology() {
        const bool listening = detail::windows_assistive_technology_listening();
        if (!listening) {
            KillTimer(hwnd_, assistive_timer);
            assistive_timer_armed_ = false;
        }
        if (listening != (*model_).compositor_state().assistive_technology) {
            report_compositor_state();
        }
    }

    // The next frame keeps alpha while the window's backdrop is not opaque.
    void prepare_frame_alpha() noexcept {
        const bool kept = (*model_).backdrop_grant().granted != WindowBackdrop::opaque;
        raster_.set_frame_alpha(kept);
    }

    bool will_show() noexcept {
        if (native_phase_ != NativePhase::ready) {
            return false;
        }
        native_phase_ = NativePhase::visible;
        return true;
    }

    // A passive native popup (HostPopupFocus::passive): a click does not
    // activate it. Set before the native window is created.
    void mark_passive_popup() noexcept { passive_popup_ = true; }
    // A Splash takes no input: the pointer passes through it to the
    // windows beneath (HTTRANSPARENT, SPLASH_STUDY D4 (a)).
    void mark_splash() noexcept { splash_ = true; }
    // A guest's window (windows_guest.inc): the loop is the embedder's, so
    // the live and scheduler clocks ride the threadpool wait and WM_TIMER
    // as they do inside the native size/move loop (foreign_loop), activation
    // follows the keyboard focus (a child window is never activated), and a
    // key the window leaves unhandled goes to the parent. Set before the
    // native window is created.
    void mark_guest() noexcept { guest_ = true; }
    [[nodiscard]] bool guest() const noexcept { return guest_; }

    // Application-scope windowing (windows_application_run.inc). Bound before
    // the native window is created; the run outlives this state.
    void attach_run(WindowsApplicationRun& run, HostWindowId window) noexcept {
        run_ = &run;
        window_id_ = window;
    }
    // The run's vertical-blank clock, shared by its windows, in place of
    // this window's own. Before initialize; `clock` outlives this state.
    void use_vblank_clock(windows_detail::WindowsVBlankClock& clock) noexcept {
        if (native_phase_ != NativePhase::creating) {
            return;
        }
        vblank_clock_ = &clock;
    }
    [[nodiscard]] HWND native_window() const noexcept { return hwnd_; }
#if defined(GUI_FORMS_GUEST_BUILD)
    // The guest's parent is going: a chooser it owns is closed first.
    void close_guest_chooser() noexcept { services_.close_guest_chooser(); }
#endif
    // The client area's least size: Window's MinimumSize where a side is
    // written non-zero, else the size the window opened with.
    [[nodiscard]] Size minimum_size() const noexcept {
        const Size chrome = services_.chrome_minimum_size();
        const Size minimum{chrome.width > 0.0 ? chrome.width : options_.minimum_size.width,
                           chrome.height > 0.0 ? chrome.height : options_.minimum_size.height};
        return minimum;
    }
    // Shows the window with `ordinary`, or with the state Window's
    // WindowState asked for while it was hidden. The first show paints the
    // first frame into the raster before the window is shown
    // (paint_before_show), so that the window appears with it and its
    // first WM_PAINT only copies it.
    void show_with(int ordinary) noexcept {
        if (hwnd_ == nullptr || closed()) {
            return;
        }
        const int command = services_.show_command(ordinary);
        if (std::holds_alternative<FirstShowNotShown>(first_show_)) {
            first_show_ = FirstShowAwaitingPaint{};
            // A control's paint ends the process here on an exception, as
            // at the window procedure.
            gui_forms::detail::call_failing_fast("windows.first_show", &WindowsHostState::paint_before_show,
                                                 *this, command);
            // A handler in that frame may have closed the window.
            if (hwnd_ == nullptr || closed()) {
                return;
            }
            // Shown cloaked: ShowWindow alone lets DWM compose the window
            // before its first WM_PAINT (the staged frame's copy, or a paint
            // when nothing was staged) has run; paint() uncloaks it after.
            FirstShowAwaitingPaint* const awaiting = std::get_if<FirstShowAwaitingPaint>(&first_show_);
            if (awaiting != nullptr && !minimizing_show(command)) {
                (*awaiting).cloaked = set_window_cloak(hwnd_, true);
            }
        }
        // first-frame-show: the first frame is painted into the raster
        // above and the window cloaked until its first WM_PAINT (paint()).
        ShowWindow(hwnd_, command);
        // The host state: this adapter showed it (a minimising show is shown
        // and then reported minimised).
        shown_to_run(true);
    }

    // The start-up work the first frame does not wait for (Windows
    // start-up), once, from start_up_message after the first paint that
    // reached the shown window: the accessibility attach (the window joins
    // the accessibility tree once it is on screen, first_frame_show.hpp),
    // Windows' touch and pen feedback turned off, and OLE with the drop
    // target. Nothing after the window is gone.
    void finish_start_up() {
        if (start_up_ == StartUpStep::done || hwnd_ == nullptr) {
            return;
        }
        start_up_ = StartUpStep::done;
        accessibility_.attach(hwnd_, *model_, scale_);
        // Touch and pen are the window's own (touch_pointer): Windows'
        // press-and-hold ring would time a right click the window no
        // longer receives, so its feedback is off; the rules time the hold.
        const BOOL feedback_off = FALSE;
        static_cast<void>(SetWindowFeedbackSetting(hwnd_, FEEDBACK_TOUCH_PRESSANDHOLD, 0U, sizeof(feedback_off),
                                                   &feedback_off));
        static_cast<void>(SetWindowFeedbackSetting(hwnd_, FEEDBACK_PEN_PRESSANDHOLD, 0U, sizeof(feedback_off),
                                                   &feedback_off));
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
        // Drops from other programs (typed_drag_destination). A window OLE
        // refuses still runs; it takes no drops. A guest registers only on
        // a thread whose single-threaded apartment the embedder already
        // made: OleInitialize would otherwise make one, changing the
        // embedder's thread (guest_surface.hpp, "Process citizenship").
        if (!guest_ || thread_in_single_threaded_apartment()) {
            static_cast<void>(drop_registration_.register_window(hwnd_, drop_sink_));
        }
#endif
    }
    // Full screen, maximized and minimized windows refuse frame requests, as
    // they refuse client size requests.
    [[nodiscard]] bool frame_fixed() const noexcept {
        if (hwnd_ == nullptr) {
            return true;
        }
        const NativeWindowState state = detail::read_windows_window_state(hwnd_);
        const bool fixed = state != NativeWindowState::normal && state != NativeWindowState::snapped;
        return fixed;
    }
    // The native window and its session are gone (WM_NCDESTROY ran).
    [[nodiscard]] bool destroyed() const noexcept {
        const bool gone = hwnd_ == nullptr && native_phase_ == NativePhase::shutdown;
        return gone;
    }
    // HostWindowing::destroy_window: closes without asking the closing
    // handler; WM_DESTROY publishes the closed event with reason application.
    void destroy_for_application() noexcept {
        if (hwnd_ == nullptr || closed()) {
            return;
        }
        destroy_reason_ = HostCloseReason::application;
        native_phase_ = NativePhase::closing;
        DestroyWindow(hwnd_);
    }
    // Defined in windows_application_run.inc.
    void report_frame_to_run();
    // Whether the screen point in `lparam` (WM_NCHITTEST) lies in a content
    // surface's margin: inside the client, where the model hits no control
    // but its root.
    [[nodiscard]] bool popup_margin_at(LPARAM lparam) noexcept {
        if (!model_ || !(*model_).content_surface_declared()) {
            return false;
        }
        POINT point{static_cast<LONG>(static_cast<short>(LOWORD(lparam))),
                    static_cast<LONG>(static_cast<short>(HIWORD(lparam)))};
        if (!ScreenToClient(hwnd_, &point)) {
            return false;
        }
        const Point logical{point.x / scale_, point.y / scale_};
        const Control::Ptr hit = (*model_).hit_test(logical);
        const bool margin = !hit || hit.get() == (*model_).root().get();
        return margin;
    }
    // WM_MOVE: tells the model the window moved when its client origin on
    // the screen changed (not for a Popup or Splash window, which nothing
    // is placed against).
    void report_moved_to_model(LPARAM lparam) {
        if (passive_popup_ || splash_ || model_ == nullptr) {
            return;
        }
        const POINT origin{static_cast<LONG>(static_cast<short>(LOWORD(lparam))),
                           static_cast<LONG>(static_cast<short>(HIWORD(lparam)))};
        const bool first = !last_client_origin_.has_value();
        const bool moved = !first && ((*last_client_origin_).x != origin.x || (*last_client_origin_).y != origin.y);
        last_client_origin_ = origin;
        if (moved) {
            (*model_).report_frame_moved();
        }
    }
    void retire_from_run() noexcept;
    void report_application_active_to_run(bool active);
    void hidden_on_close_to_run() noexcept;
    // This adapter showed or hid the window (HostWindowing::report_shown).
    void shown_to_run(bool shown) noexcept;
    // Shows without activating, for the floating policy.
    void show_without_activation() noexcept {
        show_with(SW_SHOWNOACTIVATE);
    }
    void hide_for_policy() noexcept { hide_window(); }

    [[nodiscard]] HANDLE live_frame_clock() const noexcept {
        return live_frame_clock_;
    }
    // The clock near scheduled wakes ride (audit N63); null without one.
    [[nodiscard]] HANDLE scheduler_clock() const noexcept {
        return scheduler_clock_;
    }
    // The scheduler clock fired: the model's near wake is due.
    void scheduler_clock_signalled() {
        scheduler_clock_armed_ = false;
        ++scheduler_clock_signals_;
        scheduled_wake();
    }

    // The live clock fired: a live frame is due, and the clock is armed for
    // the next refresh while live presentations remain (the drain cancels it
    // when none do).
    void mark_live_frame_due() noexcept {
        ++live_clock_signals_;
        live_frame_due_ = true;
        if (live_clock_armed_) {
            arm_live_clock();
        }
    }

    LRESULT message(UINT message, WPARAM wparam, LPARAM lparam) {
        if (message == WM_NCDESTROY) {
            const HWND destroyed = hwnd_;
            hwnd_ = nullptr;
            SetWindowLongPtrW(destroyed, GWLP_USERDATA, 0);
            return DefWindowProcW(destroyed, message, wparam, lparam);
        }
        const bool ready = native_phase_ == NativePhase::ready ||
            native_phase_ == NativePhase::visible ||
            native_phase_ == NativePhase::closing;
        if (!ready) {
            switch (message) {
            case WM_GETOBJECT:
                if (static_cast<LONG>(lparam) == OBJID_CLIENT) { return accessibility_.object(wparam); }
                if (WindowsAccessibility::automation_request(lparam)) {
                    return accessibility_.automation_object(wparam, lparam);
                }
                break;
            case WM_GETMINMAXINFO:
                minimum_size(reinterpret_cast<MINMAXINFO*>(lparam));
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT paint_state{};
                BeginPaint(hwnd_, &paint_state);
                EndPaint(hwnd_, &paint_state);
                return 0;
            }
            case WM_DESTROY:
                accessibility_.detach();
                unmark_outside_modality(hwnd_);
                break;
            default:
                return DefWindowProcW(hwnd_, message, wparam, lparam);
            }
        }
        switch (message) {
        case WM_SETTINGCHANGE:
            // Broadcast to top-level windows for any system setting; the
            // double-click interval is read again and reported if it moved,
            // and the compositor state when the setting is one it reads.
            // A regional settings change ("intl") refreshes the process's
            // capabilities, so windows opened later report the new locale.
            // The windows already open hear of it through their services
            // (report_host_locale), so a program following the host's
            // locale lays out once in the new one.
            if (lparam != 0 && std::wcscmp(reinterpret_cast<const wchar_t*>(lparam), L"intl") == 0) {
                refresh_windows_capabilities();
                services_.report_host_locale();
            }
            report_input_settings();
            if (detail::windows_compositor_message(message, wparam, lparam)) {
                report_compositor_state();
            }
            break;
        case WM_INPUTLANGCHANGE:
            // The input language changed: the capabilities are read again
            // for windows opened later, and the open windows hear of a
            // changed locale; DefWindowProc passes it on.
            refresh_windows_capabilities();
            services_.report_host_locale();
            break;
        case WM_THEMECHANGED:
        case WM_DWMCOMPOSITIONCHANGED:
        case WM_SYSCOLORCHANGE:
            if (detail::windows_compositor_message(message, wparam, lparam)) {
                report_compositor_state();
            }
            break;
        case WM_HELP:
            // A message box this window owns asks for help (its Help button
            // or F1); the box stays open.
            if (services_.publish_message_help()) {
                return TRUE;
            }
            break;
        case WM_ACTIVATEAPP:
            // Sent to every top-level window of the thread; the windowing
            // ignores repeated reports of the same state.
            report_application_active_to_run(wparam != FALSE);
            break;
        case WM_SIZE:
            // A minimised client area is not a size: the window is minimized
            // (a model state, which rests it as occlusion does; it is not
            // reported as occlusion), and the model's size, the raster and
            // every kept chunk stay as they are (invalidation study C1). A
            // restore reports the state read again; a restore to the same
            // size changes nothing in the model, and the present copies the
            // kept raster.
            if (wparam == SIZE_MINIMIZED) {
                report_frame_to_run();
                report_window_state();
                return 0;
            }
            if (reported_window_state_ == NativeWindowState::minimized) {
                report_window_state();
                if (hwnd_ == nullptr) {
                    return 0;
                }
            }
            manipulation_.resize(LOWORD(lparam), HIWORD(lparam));
            // Inside the native size/move loop the sizes arriving between two
            // frames are coalesced: the newest is laid out when the next frame
            // is painted or the live clock ticks (apply_pending_resize). The
            // class has no CS_HREDRAW/CS_VREDRAW, so a shrink exposes nothing
            // and sends no WM_PAINT: the coalesced size requests that paint
            // itself, or a window without a live clock would not lay out
            // until the loop ends. The paint presents the whole raster once
            // (expose_whole_raster_), it does not repaint the window.
            if (in_size_move_) {
                resize_pending_ = true;
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                resize();
            }
            report_frame_to_run();
            report_window_state();
            return 0;
        case WM_MOVE:
            report_frame_to_run();
            report_moved_to_model(lparam);
            return 0;
        case WM_DPICHANGED: dpi_changed(wparam, lparam); return 0;
        case WM_DISPLAYCHANGE:
            // A display was added, removed or changed resolution (audit
            // N62): the window hears the new monitor set, as the macOS
            // host's screen-parameters notification reports it.
            report_displays();
            break;
        case WM_ACTIVATE:
            if (LOWORD(wparam) == WA_INACTIVE) { services_.revoke_cursor_interaction(); }
            if (trace_win32_input()) {
                // Nowhere to report a failed write to standard error.
                static_cast<void>(std::fprintf(stderr, "win32-input=activate|state:%u|active:%d|focus:%d\n",
                                               static_cast<unsigned>(LOWORD(wparam)),
                                               GetActiveWindow() == hwnd_, GetFocus() == hwnd_));
                static_cast<void>(std::fflush(stderr));
            }
            dispatch(HostActivationEvent{LOWORD(wparam) != WA_INACTIVE});
            collect_damage(); return 0;
        case WM_NCLBUTTONDOWN: {
            // A press on the frame or caption whose button is already up
            // (dispatched behind a long frame) starts no move or size loop:
            // that loop would wait for a second click to end.
            const int primary = GetSystemMetrics(SM_SWAPBUTTON) != 0 ? VK_RBUTTON : VK_LBUTTON;
            const bool primary_down = (GetAsyncKeyState(primary) & 0x8000) != 0;
            if (!detail::frame_press_may_drag(wparam, primary_down)) {
                return 0;
            }
            break;
        }
        case WM_NCHITTEST:
            // A Splash is never hit: the message goes to the window beneath
            // it on this thread (its owner, for a tooltip).
            if (splash_) {
                return HTTRANSPARENT;
            }
            // A Popup window drawing its own content (a menu panel, a list)
            // is larger than its face by the shadow around it; the shadow
            // takes no input, so a point there reaches the window beneath
            // (the owner) as if the Popup were not there (owner,
            // 2026-11-10: the dead margin round a menu).
            if (passive_popup_ && popup_margin_at(lparam)) {
                return HTTRANSPARENT;
            }
            break;
        case WM_MOUSEACTIVATE:
            if (trace_win32_input()) {
                // Nowhere to report a failed write to standard error.
                static_cast<void>(std::fprintf(stderr, "win32-input=mouse-activate|hit:%u|message:%u|active:%d|focus:%d\n",
                                               static_cast<unsigned>(LOWORD(lparam)),
                                               static_cast<unsigned>(HIWORD(lparam)),
                                               GetActiveWindow() == hwnd_, GetFocus() == hwnd_));
                static_cast<void>(std::fflush(stderr));
            }
            // A passive popup leaves its owner active; the click still
            // reaches the popup.
            if (passive_popup_) {
                return MA_NOACTIVATE;
            }
            // A child window takes the keyboard only when asked: a click
            // inside a guest gives it the focus (its WM_SETFOCUS then
            // reports activation), and the embedder's window activates as
            // for any click.
            if (guest_) {
                if (GetFocus() != hwnd_) {
                    SetFocus(hwnd_);
                }
                return MA_ACTIVATE;
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT) {
                const bool hidden = services_.maintain_hidden_cursor();
                if (hidden) { return TRUE; }
                POINT point{};
                bool applied = false;
                if (GetCursorPos(&point) && ScreenToClient(hwnd_, &point)) {
                    applied = update_cursor({point.x / scale_, point.y / scale_});
                } else {
                    applied = apply_system_cursor(CursorKind::arrow);
                }
                // Only consume WM_SETCURSOR after installing a valid cursor.
                // Returning TRUE after SetCursor(nullptr) leaves the cursor
                // hidden and prevents DefWindowProc from restoring hCursor.
                if (applied) {
                    return TRUE;
                }
            }
            services_.revoke_cursor_interaction();
            break;
        case WM_SETFOCUS:
            // A child window is never activated (no WM_ACTIVATE): a guest is
            // active while it holds the keyboard focus.
            if (guest_) {
                dispatch(HostActivationEvent{true});
                collect_damage();
            }
            break;
        case WM_KILLFOCUS:
        case WM_CANCELMODE:
            services_.revoke_cursor_interaction();
            (*model_).release_pointer();
            if (guest_ && message == WM_KILLFOCUS) {
                dispatch(HostActivationEvent{false});
                collect_damage();
            }
            break;
        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lparam) != hwnd_) {
                services_.revoke_cursor_interaction();
                (*model_).release_pointer();
            }
            break;
        case WM_SHOWWINDOW:
            if (wparam == FALSE) { services_.revoke_cursor_interaction(); }
            break;
        case WM_MOUSELEAVE:
            services_.revoke_cursor_interaction();
            hover_tracked_ = {};
            break;
        case WM_PAINT:
            // A render wake remains coalesced until the host actually begins
            // the paint transaction. Releasing it here allows content that
            // changes during this frame to request one later frame without
            // turning the posted wake itself into a synchronous paint loop.
            render_dispatch_pending_ = false;
            presentation_pending_ = false;
            apply_pending_resize();
            paint();
            return 0;
        case WM_ENTERSIZEMOVE:
            // DefWindowProc enters a nested modal loop while a top-level
            // window is moved or sized. The outer waitable-timer loop cannot
            // run there, but the live plane must keep presenting independently
            // of retained layout and input. A modal-loop timer is the native
            // Win32 clock bridge for exactly that interval.
            // The live frame clock keeps its display phase there through a
            // threadpool wait that posts modal_live_clock_message; a timer
            // message (coarse, and only sent when the queue is empty) is the
            // fallback when that wait cannot be made.
            in_size_move_ = true;
            // A native move or size loop starts: menus placed against the
            // window close before it moves under them.
            if (!passive_popup_ && !splash_ && model_ != nullptr) {
                (*model_).report_frame_moved();
            }
            if ((*model_).has_live_surface_presentations() && !start_modal_live_clock()) {
                SetTimer(hwnd_, modal_live_surface_timer,
                         live_surface_period_milliseconds, nullptr);
            }
            return 0;
        case WM_EXITSIZEMOVE:
            KillTimer(hwnd_, modal_live_surface_timer);
            stop_modal_live_clock();
            in_size_move_ = false;
            apply_pending_resize();
            report_window_state();
            mark_live_frame_due();
            return 0;
        case WM_STYLECHANGED:
            // A caption removed or restored can make the window full screen
            // or leave it (read_windows_window_state).
            report_window_state();
            break;
        case modal_live_clock_message:
            // A late post after the loop ended is ignored: the outer loop
            // waits on the clock again.
            if (!foreign_loop() || modal_live_clock_ == nullptr) {
                return 0;
            }
            apply_pending_resize();
            mark_live_frame_due();
            present_live_surface_updates();
            live_frame_due_ = false;
            if (live_clock_armed_) {
                SetThreadpoolWait(modal_live_clock_, live_frame_clock_, nullptr);
            }
            return 0;
        case live_surface_wake_message:
            leave_live_idle();
            return 0;
        case start_up_message:
            finish_start_up();
            return 0;
        case geometry_retry_message:
            retry_geometry();
            return 0;
#if defined(GUI_FORMS_GUEST_BUILD)
        case guest_chooser_message:
            // The guest's chooser ended on its own thread.
            services_.guest_chooser_answered();
            return 0;
#endif
        case managed_dispatch_message: {
            static_cast<void>((*model_).drain_posted_work());
            if (options_.dispatch_pending) {
                options_.dispatch_pending();
            }
            collect_damage();
            return 0;
        }
        case render_dispatch_message:
            // Gather damage in this asynchronous turn, but let the outer host
            // loop drain its bounded message batch before presenting. A
            // continuously animated surface must not monopolize the posted-
            // message lane ahead of pointer and keyboard input.
            render_dispatch_pending_ = false;
            collect_damage(gui_forms::detail::FrameTurn::repaint);
            presentation_pending_ =
                GetUpdateRect(hwnd_, nullptr, FALSE) != FALSE;
            return 0;
        case schedule_wake_message:
            // The schedule wake seam's post: the poll inside collect_damage
            // answers the model's owed wake and arm_scheduled_wake arms the
            // clock for the new deadline. Posted messages are pumped by the
            // native size/move loop and by modal loops, so this also runs
            // inside them.
            ++schedule_wakes_handled_;
            collect_damage(gui_forms::detail::FrameTurn::schedule);
            return 0;
        case WM_TIMER:
            if (wparam == invalidation_overlay_timer) {
                present_invalidation_overlay();
                return 0;
            }
            if (wparam == manipulation_timer) {
                manipulation_.pump();
                return 0;
            }
            if (wparam == touch_hold_timer) {
                touch_hold_wake();
                return 0;
            }
            if (wparam == assistive_timer) {
                check_assistive_technology();
                return 0;
            }
            if (wparam == modal_live_surface_timer) {
                // Do not enter retained polling/layout from the native modal
                // loop. Sample and present only the newest live generation,
                // after the newest coalesced size.
                apply_pending_resize();
                present_live_surface_updates();
                return 0;
            }
            if (wparam == scheduler_timer) {
                KillTimer(hwnd_, scheduler_timer);
                scheduled_wake();
                return 0;
            }
            break;
        case WM_POINTERDOWN: case WM_POINTERUPDATE: case WM_POINTERUP: case WM_POINTERCAPTURECHANGED:
            // Touch and pen are the window's own (no promotion to mouse
            // messages, WM_GESTURE or press-and-hold); mouse and touchpad
            // pointers go on to DefWindowProc as before.
            if (touch_pointer(message, wparam)) {
                return 0;
            }
            break;
        case tablet_query_system_gesture_status_message: return tablet_system_gestures_off;
        case WM_MOUSEMOVE:
            if (promoted_mouse_message()) {
                return 0;
            }
            pointer(message, PointerAction::move, wparam, lparam); return 0;
        // A passive popup (a menu panel, a list) never takes the native
        // focus: SetFocus would activate it and deactivate its owner, whose
        // open menu then closes under the press.
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
            if (promoted_mouse_message()) {
                return 0;
            }
            if (!passive_popup_ && !splash_) {
                SetFocus(hwnd_);
            }
            pointer(message, PointerAction::down, wparam, lparam); return 0;
        case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: case WM_MBUTTONDBLCLK:
            if (promoted_mouse_message()) {
                return 0;
            }
            if (!passive_popup_ && !splash_) {
                SetFocus(hwnd_);
            }
            pointer(message, PointerAction::down, wparam, lparam); return 0;
        case WM_LBUTTONUP: case WM_MBUTTONUP:
            if (promoted_mouse_message()) {
                return 0;
            }
            pointer(message, PointerAction::up, wparam, lparam); return 0;
        case WM_RBUTTONUP:
            // A promoted release raises no WM_CONTEXTMENU either: the
            // touch rules made the contact's context request.
            if (promoted_mouse_message()) {
                return 0;
            }
            // DefWindowProc turns the right button's release into
            // WM_CONTEXTMENU, Windows' own context request.
            pointer(message, PointerAction::up, wparam, lparam);
            return DefWindowProcW(hwnd_, message, wparam, lparam);
        case WM_CONTEXTMENU: context_request(lparam); return 0;
        case WM_MOUSEHOVER: hover(lparam); return 0;
        case WM_MOUSEWHEEL: wheel(wparam, lparam, false); return 0;
        case pointer_hit_test_message: manipulation_.pointer_hit_test(wparam); return 0;
        case WM_MOUSEHWHEEL: wheel(wparam, lparam, true); return 0;
        case WM_SYSKEYDOWN:
            // Preserve the native close gesture. Swallowing all system keys
            // prevents DefWindowProc from producing the ordinary WM_CLOSE,
            // including its existing cancellation and owned-window policy.
            if (wparam == VK_F4 && (lparam & (1LL << 29)) != 0) {
                break;
            }
            if (!key(KeyAction::down, wparam, lparam)) {
                if (context_key(message, wparam)) {
                    break;
                }
                forward_key_to_embedder(message, wparam, lparam);
            }
            return 0;
        case WM_KEYDOWN:
            if (!key(KeyAction::down, wparam, lparam)) {
                if (context_key(message, wparam)) {
                    break;
                }
                forward_key_to_embedder(message, wparam, lparam);
            }
            return 0;
        case WM_KEYUP: case WM_SYSKEYUP:
            if (!key(KeyAction::up, wparam, lparam)) {
                if (context_key(message, wparam)) {
                    break;
                }
                forward_key_to_embedder(message, wparam, lparam);
            }
            return 0;
        case WM_GETDLGCODE:
            // A guest inside a dialog box (IsDialogMessage) takes every
            // key, Tab and the arrows included; what it leaves unhandled
            // goes back to the parent (forward_key_to_embedder).
            if (guest_) {
                return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_WANTTAB;
            }
            break;
        case WM_CHAR: character(static_cast<wchar_t>(wparam)); return 0;
        case WM_IME_SETCONTEXT:
            // Inline composition (audit N61): the window draws the
            // composition itself, so the input method shows only its
            // candidate window.
            lparam &= ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW);
            break;
        case WM_IME_STARTCOMPOSITION:
            // Handled without DefWindowProc, which would open the system's
            // own composition window.
            place_input_method_windows();
            return 0;
        case WM_IME_COMPOSITION:
            // The composition string reaches the focused control as a
            // composing text input and the result string as committed input
            // (ime_composition). Not passed on: DefWindowProc would turn
            // the result into WM_IME_CHAR and WM_CHAR, a second insertion.
            place_input_method_windows();
            ime_composition(lparam);
            return 0;
        case WM_IME_ENDCOMPOSITION:
            // An open composition that ended without a result was cancelled:
            // its marked text is removed.
            if (ime_composing_) {
                TextInputEvent cancel{};
                cancel.composing = true;
                static_cast<void>(dispatch(std::move(cancel)));
                ime_composing_ = false;
                collect_damage(gui_forms::detail::FrameTurn::input);
            }
            return 0;
        case WM_GETOBJECT:
            if (static_cast<LONG>(lparam) == OBJID_CLIENT) { return accessibility_.object(wparam); }
            if (WindowsAccessibility::automation_request(lparam)) {
                arm_assistive_check();
                return accessibility_.automation_object(wparam, lparam);
            }
            break;
        case WM_GETMINMAXINFO: minimum_size(reinterpret_cast<MINMAXINFO*>(lparam)); return 0;
        case WM_CLOSE: return close(HostCloseReason::user);
        case program_close_message: return close(HostCloseReason::application);
        case WM_QUERYENDSESSION: return query_end_session();
        case WM_ENDSESSION: return end_session(wparam != FALSE);
        case WM_DESTROY:
            unmark_outside_modality(hwnd_);
            KillTimer(hwnd_, assistive_timer);
            assistive_timer_armed_ = false;
            stop_manipulation();
            stop_touch();
            (*post_state_).bind(nullptr);
            (*title_state_).window = nullptr;
            (*size_state_).host = nullptr;
            services_.revoke_cursor_interaction(CursorError::closing);
            accessibility_.detach();
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
            // While the window still exists (RevokeDragDrop needs it).
            drop_registration_.revoke();
            // A drag from this window, if one runs (a handler DoDragDrop's
            // loop dispatched destroyed it), ends cancelled.
            services_.source_window_destroyed();
#endif
            if (!closed()) {
                const HostLifecyclePhase phase = session_.snapshot().phase;
                if (phase == HostLifecyclePhase::attached ||
                    phase == HostLifecyclePhase::close_authorized) {
                    dispatch(HostClosedEvent{destroy_reason_});
                }
                native_phase_ = NativePhase::closed;
                // Retired before the closed callback, so the callback may open
                // a replacement under the same stable id.
                retire_from_run();
                if (options_.closed) {
                    options_.closed();
                }
            }
            (*model_).set_live_surface_idle_wake_handler({});
            (*model_).set_paint_wake_handler({});
            (*model_).set_schedule_wake_handler({});
            // The scheduler clock would run one more collect_damage on the
            // closed window's model (A-gf-host-03-F8).
            if (scheduler_clock_armed_) {
                CancelWaitableTimer(scheduler_clock_);
                scheduler_clock_armed_ = false;
            }
            session_.shutdown();
            native_phase_ = NativePhase::shutdown;
            services_.shutdown();
            if (options_.quit_thread_on_close) {
                PostQuitMessage(0);
            }
            return 0;
        default: break; // Every other message takes the default handling below.
        }
        return DefWindowProcW(hwnd_, message, wparam, lparam);
    }

    std::string metrics_json() const { return (*model_).metrics_snapshot().to_json(); }
    std::string host_json() const {
        return "{\"session\":" + session_.snapshot().to_json() +
               ",\"services\":" + services_.snapshot().to_json() +
               ",\"presentation\":" + (*model_).presentation_availability().to_json() +
               ",\"compatibility_surfaces\":" +
               detail::compatibility_paint_metrics_json() +
               ",\"live_presentations\":{" +
               "\"clock_signals\":" + std::to_string(live_clock_signals_) +
               ",\"idle_entries\":" + std::to_string(live_idle_entries_) +
               ",\"scheduler_clock_signals\":" + std::to_string(scheduler_clock_signals_) +
               ",\"drains\":" + std::to_string(live_presentation_drains_) +
               ",\"updates_sampled\":" +
                   std::to_string(live_updates_sampled_) +
               ",\"updates_presented\":" +
                   std::to_string(live_updates_presented_) +
               ",\"updates_failed\":" +
                   std::to_string(live_updates_failed_) +
               ",\"duration_nanoseconds\":" +
                   std::to_string(live_present_duration_nanoseconds_) +
               ",\"worst_duration_nanoseconds\":" +
                   std::to_string(live_worst_present_duration_nanoseconds_) +
               ",\"retained_with_frames\":" +
                   std::to_string(live_sequence_retained_presented_) +
               ",\"retained_deferred\":" +
                   std::to_string(live_sequence_retained_deferred_) +
               "}}";
    }

    // The areas the outer band and the focus ring changed in since the last
    // take (SurfaceRoot::take_band_presentation; owner ruling, 2026-12-04).
    // With a paint owed (`alone` false) they join that paint's present
    // (band_owed_), so content and ring reach the screen together, as on
    // X11; with none they are presented now, alone (present_band_areas).
    void present_band_presentation(const bool alone) {
        const DamageRegion band = (*model_).take_band_presentation();
        if (alone) {
            present_band_areas(band);
            return;
        }
        for (const Rect rectangle : band.rectangles()) {
            band_owed_.add(rectangle);
        }
    }

    // The areas a paint was to present with it but could not (it presented
    // nothing, or only what Windows exposed), presented alone now.
    void present_band_owed() {
        if (band_owed_.empty()) {
            return;
        }
        const DamageRegion owed = std::move(band_owed_);
        band_owed_.clear();
        present_band_areas(owed);
    }

    // Presents `band` (logical areas) once with no paint: from the painter's
    // frame through the presentation shim, with the band and the ring
    // composed (default), or from a new front with them composed into it
    // (transactional). Then the overlay over them.
    void present_band_areas(const DamageRegion& band) {
        if (band.empty() || hwnd_ == nullptr) {
            return;
        }
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        if (!raster_holds_frame_) {
            return;
        }
#endif
        band_rects_.clear();
        for (const Rect rectangle : band.rectangles()) {
            const RECT device = device_rect(rectangle);
            if (device.right > device.left && device.bottom > device.top) {
                band_rects_.push_back(device);
            }
        }
        if (band_rects_.empty()) {
            return;
        }
        HDC dc = GetDC(hwnd_);
        if (dc == nullptr) {
            return;
        }
        const std::chrono::steady_clock::time_point band_started = std::chrono::steady_clock::now();
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        static_cast<void>(raster_.publish_band(dc, band_rects_));
#else
        // Through the shim, so its record of what the window shows stays
        // true for the next scroll it moves.
        presentation::PresentationShim* const presenter = host_scroll_presenter();
        if (presenter != nullptr) {
            PresentedArea copied;
            static_cast<void>(present_through_shim(*presenter, dc, band_rects_, copied));
        } else {
            for (const RECT& area : band_rects_) {
                static_cast<void>(raster_.present(dc, area));
            }
        }
#endif
        ReleaseDC(hwnd_, dc);
        if ((*model_).draw_traced()) {
            note_traced_present(band_started, band_rects_);
        }
        present_invalidation_overlay();
    }

    // The window's draw trace (MCP inspect "draw"): a present this host
    // made with no WM_PAINT, of the device rectangles `areas`, begun at
    // `started`.
    void note_traced_present(std::chrono::steady_clock::time_point started, std::span<const RECT> areas) {
        DrawTraceDraw traced{};
        traced.kind = DrawTraceDrawKind::host_present;
        traced.started = started;
        DamageRegion bounds{};
        for (const RECT& area : areas) {
            const Rect logical = logical_rect(area);
            traced.rectangles.push_back(logical);
            bounds.add(logical);
        }
        traced.bounds = bounds.bounds();
        const std::chrono::nanoseconds spent = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - started);
        traced.duration_nanoseconds = static_cast<std::uint64_t>(spent.count());
        traced.presented = true;
        (*model_).note_draw(traced);
    }

    // The window's draw trace: the update region a WM_PAINT is about to
    // draw, read before BeginPaint validates it, into `traced` (its bounds
    // and rectangles, logical).
    void read_traced_update_region(DrawTraceDraw& traced) {
        RECT update{};
        if (GetUpdateRect(hwnd_, &update, FALSE) != FALSE) {
            traced.bounds = logical_rect(update);
        }
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        if (region == nullptr) {
            return;
        }
        const int kind = GetUpdateRgn(hwnd_, region, FALSE);
        if (kind == SIMPLEREGION || kind == COMPLEXREGION) {
            const DWORD bytes = GetRegionData(region, 0, nullptr);
            // RGNDATA needs DWORD alignment, so the buffer is held in DWORDs.
            std::vector<DWORD> storage((bytes + sizeof(DWORD) - 1U) / sizeof(DWORD));
            RGNDATA* data = reinterpret_cast<RGNDATA*>(storage.data());
            if (bytes != 0U && GetRegionData(region, bytes, data) == bytes) {
                const RECT* rectangles = reinterpret_cast<const RECT*>((*data).Buffer);
                const DWORD count = (*data).rdh.nCount;
                for (DWORD index = 0; index < count; ++index) {
                    traced.rectangles.push_back(logical_rect(rectangles[index]));
                }
            }
        }
        DeleteObject(region);
    }

    // The invalidation overlay at present time (invalidation_overlay.hpp):
    // the areas the overlay draws on now and drew on last are copied from
    // the presented frame into a scratch frame, the outlines are composited
    // there, and those areas reach the window from it. The raster is never
    // drawn on, so the overlay damages nothing and a faded outline leaves
    // the raster's pixels behind. Off, with nothing left drawn, this is one
    // relaxed load and a size test.
    void present_invalidation_overlay() {
        if (hwnd_ == nullptr || !model_) {
            return;
        }
        InvalidationOverlay* const overlay = (*model_).invalidation_overlay();
        if (overlay == nullptr && overlay_drawn_.empty()) {
            disarm_invalidation_overlay_timer();
            return;
        }
        const WindowsRaster::PresentedPixels source = raster_.presented_pixels();
        if (source.pixels == nullptr || source.width <= 0 || source.height <= 0) {
            return;
        }
        const std::uint32_t width = static_cast<std::uint32_t>(source.width);
        const std::uint32_t height = static_cast<std::uint32_t>(source.height);
        const InvalidationClock::time_point now = InvalidationClock::now();
        overlay_regions_.clear();
        if (overlay != nullptr) {
            (*overlay).expire(now);
            (*overlay).fill_regions(scale_, width, height, overlay_regions_);
        }
        overlay_present_.assign(overlay_regions_.begin(), overlay_regions_.end());
        overlay_present_.insert(overlay_present_.end(), overlay_drawn_.begin(), overlay_drawn_.end());
        if (overlay_present_.empty()) {
            disarm_invalidation_overlay_timer();
            return;
        }
        const std::size_t frame_bytes = source.row_bytes * static_cast<std::size_t>(height);
        if (overlay_scratch_.size() != frame_bytes) {
            overlay_scratch_.assign(frame_bytes, std::byte{0});
        }
        InvalidationOverlayTarget target{};
        target.pixels = std::span<std::byte>(overlay_scratch_);
        target.width = width;
        target.height = height;
        target.row_bytes = source.row_bytes;
        // One pass over the bounding box of every area: a window full of
        // outlines (up to maximum_invalidation_outlines, each with five
        // areas) would otherwise cost thousands of GDI calls a fade tick.
        DevicePixelRect box{source.width, source.height, 0, 0};
        for (const DevicePixelRect& region : overlay_present_) {
            box.left = std::min(box.left, std::clamp<std::int32_t>(region.left, 0, source.width));
            box.top = std::min(box.top, std::clamp<std::int32_t>(region.top, 0, source.height));
            box.right = std::max(box.right, std::clamp<std::int32_t>(region.right, 0, source.width));
            box.bottom = std::max(box.bottom, std::clamp<std::int32_t>(region.bottom, 0, source.height));
        }
        if (box.right <= box.left || box.bottom <= box.top) {
            overlay_drawn_.assign(overlay_regions_.begin(), overlay_regions_.end());
            return;
        }
        const std::size_t row_offset = static_cast<std::size_t>(box.left) * 4U;
        const std::size_t row_length = static_cast<std::size_t>(box.right - box.left) * 4U;
        for (std::int32_t y = box.top; y < box.bottom; ++y) {
            const std::size_t offset = static_cast<std::size_t>(y) * source.row_bytes + row_offset;
            std::memcpy(overlay_scratch_.data() + offset, source.pixels + offset, row_length);
        }
        // The outer band beneath the outlines, as every present shows it:
        // the painter's frame lacks it; the transactional front holds it.
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        if ((*model_).composes_at_present()) {
            (*model_).compose_band(target, scale_, box);
        }
#endif
        if (overlay != nullptr) {
            (*overlay).compose(target, scale_, now, box);
        }
        HDC dc = GetDC(hwnd_);
        if (dc == nullptr) {
            return;
        }
        const RECT area{box.left, box.top, box.right, box.bottom};
        static_cast<void>(present_bgra_area(dc, overlay_scratch_.data(), source.row_bytes, source.width,
                                            source.height, area));
        ReleaseDC(hwnd_, dc);
        overlay_drawn_.assign(overlay_regions_.begin(), overlay_regions_.end());
        if (overlay != nullptr && !(*overlay).empty()) {
            if (!overlay_timer_armed_) {
                SetTimer(hwnd_, invalidation_overlay_timer, invalidation_overlay_period_milliseconds, nullptr);
                overlay_timer_armed_ = true;
            }
        } else {
            disarm_invalidation_overlay_timer();
        }
    }

    void disarm_invalidation_overlay_timer() noexcept {
        if (!overlay_timer_armed_) {
            return;
        }
        overlay_timer_armed_ = false;
        if (hwnd_ != nullptr) {
            KillTimer(hwnd_, invalidation_overlay_timer);
        }
    }

    // The frame the turn owes, after its message batch: outside the window
    // procedure, so through its own fail-fast boundary (layout and paint
    // run application code).
    void present_pending_frame() {
        gui_forms::detail::call_failing_fast("windows.present_pending_frame",
                                             &WindowsHostState::present_pending_frame_steps, *this);
    }

    void present_pending_frame_steps() {
        if (hwnd_ == nullptr) {
            return;
        }
        if (presentation_pending_) {
            presentation_pending_ = false;
            if (GetUpdateRect(hwnd_, nullptr, FALSE) != FALSE) {
                paint();
            }
        }
        if (live_frame_due_) {
            live_frame_due_ = false;
            present_live_surface_updates();
        }
    }

private:
    void show_window() noexcept {
        show_with(SW_SHOW);
    }

    // Enters GUI.Forms' full screen, or leaves it. holds_full_screen_restore_
    // is the host's own request (it holds the placement and style to restore),
    // never the window's state, which is read from the OS
    // (read_windows_window_state): a window the user minimised or moved
    // while in full screen keeps its restore, and a request whose
    // SetWindowPos failed is undone and not held (THROW_INVENTORY W1).
    void toggle_full_screen() noexcept {
        if (hwnd_ == nullptr || closed()) {
            return;
        }
        if (!holds_full_screen_restore_) {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(MONITORINFO);
            restore_placement_.length = sizeof(WINDOWPLACEMENT);
            if (!GetWindowPlacement(hwnd_, &restore_placement_) ||
                !GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) {
                return;
            }
            restore_style_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
            SetWindowLongPtrW(hwnd_, GWL_STYLE, restore_style_ & ~WS_OVERLAPPEDWINDOW);
            const BOOL placed = SetWindowPos(hwnd_, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
                monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            if (placed == FALSE) {
                SetWindowLongPtrW(hwnd_, GWL_STYLE, restore_style_);
                SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
                return;
            }
            holds_full_screen_restore_ = true;
        } else {
            SetWindowLongPtrW(hwnd_, GWL_STYLE, restore_style_);
            SetWindowPlacement(hwnd_, &restore_placement_);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            // The style and placement are restored whether or not the last
            // SetWindowPos succeeded: the request ends either way.
            holds_full_screen_restore_ = false;
        }
    }

    void hide_window() noexcept {
        if (hwnd_ != nullptr && !closed()) {
            ShowWindow(hwnd_, SW_HIDE);
            shown_to_run(false);
        }
    }

    // Asks for a client area of `client_size` logical units. SetWindowPos
    // sends WM_SIZE before it returns, and the model is resized through the
    // ordinary resize event (deferred while a host callback is running).
    HostServiceStatus request_client_size(const Size client_size) {
        if (hwnd_ == nullptr || closed()) {
            return {HostServiceError::after_shutdown};
        }
        const Size minimum = minimum_size();
        if (client_size.width < minimum.width || client_size.height < minimum.height) {
            return {HostServiceError::invalid_argument};
        }
        const NativeWindowState state = detail::read_windows_window_state(hwnd_);
        if (state != NativeWindowState::normal && state != NativeWindowState::snapped) {
            return {HostServiceError::unsupported};
        }
        RECT frame{0, 0,
                   static_cast<LONG>(stxlib::round_to_i64_saturated(client_size.width * scale_)),
                   static_cast<LONG>(stxlib::round_to_i64_saturated(client_size.height * scale_))};
        adjust_client_frame(frame, static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE)),
            static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE)), scale_);
        const BOOL moved = SetWindowPos(hwnd_, nullptr, 0, 0,
            frame.right - frame.left, frame.bottom - frame.top,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
        if (moved == FALSE) {
            return {HostServiceError::backend_failure};
        }
        return {};
    }

    template <class Payload>
    HostDispatchResult dispatch(Payload payload) {
        HostEvent event;
        event.sequence = next_sequence_++;
        event.timestamp_nanoseconds = now_nanoseconds();
        event.payload = std::move(payload);
        return session_.dispatch(std::move(event));
    }

    // The system's double-click interval (GetDoubleClickTime, which Windows
    // keeps between 1 and 5000 milliseconds), reported after attach and on
    // WM_SETTINGCHANGE whenever it differs from the last report.
    void report_input_settings() {
        const HostInputSettingsEvent input = read_input_settings();
        const bool unchanged = reported_input_settings_ &&
                               (*reported_input_settings_).double_click_milliseconds == input.double_click_milliseconds &&
                               (*reported_input_settings_).pointer == input.pointer &&
                               (*reported_input_settings_).caret == input.caret;
        if (unchanged) {
            return;
        }
        const HostDispatchResult reported = dispatch(input);
        if (reported.accepted()) {
            reported_input_settings_ = input;
        }
    }

    // The platform's input settings, read whole: the double-click interval,
    // the drag and hover rectangles and time at the window's scale, and the
    // caret's blink phase.
    [[nodiscard]] HostInputSettingsEvent read_input_settings() const {
        const UINT read = GetDoubleClickTime();
        std::uint32_t interval = static_cast<std::uint32_t>(read);
        if (interval == 0U) {
            interval = 1U;
        }
        if (interval > maximum_double_click_milliseconds) {
            interval = maximum_double_click_milliseconds;
        }
        HostInputSettingsEvent input{interval, SettingOrigin::host, PointerSettings{}};
        PointerSettings& pointer = input.pointer;
        pointer.drag_width = clamp_pointer_distance(GetSystemMetrics(SM_CXDRAG) / scale_);
        pointer.drag_height = clamp_pointer_distance(GetSystemMetrics(SM_CYDRAG) / scale_);
        pointer.drag_origin = SettingOrigin::host;
        UINT hover_time = 0U;
        UINT hover_width = 0U;
        UINT hover_height = 0U;
        const bool hover_read = SystemParametersInfoW(SPI_GETMOUSEHOVERTIME, 0U, &hover_time, 0U) != FALSE &&
                                SystemParametersInfoW(SPI_GETMOUSEHOVERWIDTH, 0U, &hover_width, 0U) != FALSE &&
                                SystemParametersInfoW(SPI_GETMOUSEHOVERHEIGHT, 0U, &hover_height, 0U) != FALSE;
        if (hover_read) {
            std::uint32_t hover = static_cast<std::uint32_t>(hover_time);
            if (hover == 0U) {
                hover = 1U;
            }
            if (hover > maximum_hover_milliseconds) {
                hover = maximum_hover_milliseconds;
            }
            pointer.hover_milliseconds = hover;
            pointer.hover_width = clamp_pointer_distance(static_cast<double>(hover_width) / scale_);
            pointer.hover_height = clamp_pointer_distance(static_cast<double>(hover_height) / scale_);
            pointer.hover_origin = SettingOrigin::host;
        }
        pointer.native_hover = true;
        // The menu show delay is GUI.Forms' own, 300 ms on every host
        // (owner, 2026-11-22): SPI_GETMENUSHOWDELAY is not read, and the
        // window keeps the delay it has (HostInputSettingsEvent).
        // The caret's blink phase (audit N75): INFINITE means the user
        // turned blinking off; 0 is a failed read, which keeps the default.
        const UINT blink = GetCaretBlinkTime();
        if (blink == INFINITE) {
            input.caret = CaretSettings{0U, SettingOrigin::host};
        } else if (blink != 0U) {
            std::uint32_t phase = static_cast<std::uint32_t>(blink);
            if (phase > maximum_caret_blink_milliseconds) {
                phase = maximum_caret_blink_milliseconds;
            }
            input.caret = CaretSettings{phase, SettingOrigin::host};
        }
        return input;
    }

    // Sends the current monitors (HostDisplayEvent); a failed query sends
    // nothing and the window keeps its last set.
    void report_displays() {
        HostMonitorResult monitors = services_.query_monitors();
        if (!monitors.status.accepted()) {
            return;
        }
        static_cast<void>(dispatch(HostDisplayEvent{std::move(monitors.monitors)}));
    }

    static double clamp_pointer_distance(double distance) noexcept {
        if (!(distance >= 0.0)) {
            return 0.0;
        }
        return distance > maximum_pointer_distance ? maximum_pointer_distance : distance;
    }

    void resize() {
        // A minimised window keeps its size (WM_SIZE, SIZE_MINIMIZED).
        if (IsIconic(hwnd_)) {
            return;
        }
        RECT client{};
        GetClientRect(hwnd_, &client);
        // The first show's WM_SIZE at the size the first frame was painted
        // for (size_for_first_show): the model and the raster are current,
        // and the staged frame stays for the first WM_PAINT to copy.
        FirstShowAwaitingPaint* const awaiting = std::get_if<FirstShowAwaitingPaint>(&first_show_);
        if (awaiting != nullptr && (*awaiting).frame_staged && client.right - client.left == raster_.width() &&
            client.bottom - client.top == raster_.height()) {
            return;
        }
        // Any other size: the staged frame is not the window's.
        if (awaiting != nullptr) {
            (*awaiting).frame_staged = false;
        }
        // The model hears the client area the OS reports, 0 included (a
        // window shrunk to its caption): one rule on every host, the
        // session admitting a zero extent (THROW_INVENTORY S2, S3).
        const Size logical{std::max(0.0, (client.right - client.left) / scale_),
                           std::max(0.0, (client.bottom - client.top) / scale_)};
        // The raster takes the client area's device pixels exactly, never a
        // logical size ceiled back to one more pixel. Without the
        // transactional store it keeps at least one pixel a side (its painter
        // needs pixels); that is the host's, never the model's size.
        static_cast<void>(raster_.resize(client_extent(client)));
        raster_holds_frame_ = false;
        owe_geometry_if_refused(dispatch(HostResizeEvent{logical}));
        // A resize handler may have closed this window through the
        // windowing, which destroys it before dispatch returns; a null
        // window would invalidate the whole desktop (A-gf-host-03-F8).
        if (hwnd_ == nullptr) {
            return;
        }
        collect_damage();
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // The raster now holds the whole client: the pixels it carried and the
        // damage the window reported for what the resize exposed. The
        // window's own pixels need not match it, since Windows keeps or
        // copies a resized window's old client pixels as it chooses (a
        // maximized window restored kept them 144 rows lower). So the next
        // present copies the whole raster, and an empty damage still
        // presents (expose_whole_raster_).
        expose_whole_raster_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
#endif
    }

    // The scale to the model when it differs from the one its session took.
    void report_scale() {
        if (reported_scale_ == scale_) {
            return;
        }
        const HostDispatchResult reported = dispatch(HostScaleEvent{scale_});
        if (reported.accepted()) {
            reported_scale_ = scale_;
        }
        owe_geometry_if_refused(reported);
    }

    // A size or scale the session refused for memory (the event dropped,
    // its caches yielded): reported again on a later turn, once.
    void owe_geometry_if_refused(const HostDispatchResult& result) {
        if (result.error != HostDispatchError::memory_refused || geometry_retry_posted_ || hwnd_ == nullptr) {
            return;
        }
        geometry_retry_posted_ = PostMessageW(hwnd_, geometry_retry_message, 0, 0) != FALSE;
    }

    // geometry_retry_message: the scale, then the size, as dpi_changed
    // reports them. A minimised window keeps its size (resize).
    void retry_geometry() {
        geometry_retry_posted_ = false;
        report_scale();
        if (hwnd_ == nullptr) {
            return;
        }
        resize();
    }

    // Lays out the newest size coalesced during the size/move loop, if any.
    void apply_pending_resize() {
        if (!resize_pending_) {
            return;
        }
        resize_pending_ = false;
        resize();
    }

    void dpi_changed(WPARAM wparam, LPARAM lparam) {
        // A DPI of 0 (a malformed message) keeps the scale the window has
        // rather than inventing 1; an override is used only when it is a
        // positive finite scale (an infinite one was taken before).
        double next = HIWORD(wparam) != 0U ? std::max(1.0, HIWORD(wparam) / 96.0) : scale_;
        if (const std::optional<gui_forms::detail::PositiveFiniteScale> run = gui_forms::detail::PositiveFiniteScale::of(run_scale_override())) {
            next = (*run).value();
        }
        if (const std::optional<gui_forms::detail::PositiveFiniteScale> own =
                gui_forms::detail::PositiveFiniteScale::of(options_.scale_override)) {
            next = (*own).value();
        }
        // scale_ is the monitor's; the model's is what its session took
        // (reported_scale_), so a refused report is sent again.
        scale_ = next;
        report_scale();
        // The icons follow the monitor's DPI, not an overridden scale.
        if (HIWORD(wparam) != 0U) {
            services_.apply_program_icons(static_cast<UINT>(HIWORD(wparam)));
        }
        if (const RECT* suggested = reinterpret_cast<const RECT*>(lparam)) {
            SetWindowPos(hwnd_, nullptr, (*suggested).left, (*suggested).top,
                         (*suggested).right - (*suggested).left,
                         (*suggested).bottom - (*suggested).top,
                         SWP_NOACTIVATE | SWP_NOZORDER);
        }
        resize();
    }

    // Portable frame capture (capture_path host option): runs once, after the
    // first presented frame whose update rectangle covers the whole client
    // area, then requests close through the ordinary WM_CLOSE path.
    void complete_frame_capture_if_due(const RECT& painted) {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
        // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
        static_cast<void>(painted);
#else
        if (frame_capture_completed_ || options_.capture_path.empty() || hwnd_ == nullptr) {
            return;
        }
        RECT client{};
        if (!GetClientRect(hwnd_, &client) || client.right <= client.left ||
            client.bottom <= client.top) {
            return;
        }
        if (painted.left > client.left || painted.top > client.top ||
            painted.right < client.right || painted.bottom < client.bottom) {
            return;
        }
        frame_capture_completed_ = true;
        std::vector<std::byte> encoded;
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // The committed front holds the band already.
        const bool composes_band = false;
#else
        const bool composes_band = (*model_).composes_at_present();
#endif
        if (composes_band) {
            // The outer band composed over a copy, as the present showed it
            // (owner ruling, 2026-12-04).
            const WindowsRaster::PresentedPixels saved = raster_.presented_pixels();
            if (saved.pixels != nullptr && saved.width > 0 && saved.height > 0) {
                gui_forms::image::PngEncodeInput input;
                input.width = static_cast<std::uint32_t>(saved.width);
                input.height = static_cast<std::uint32_t>(saved.height);
                input.row_bytes = static_cast<std::uint64_t>(saved.row_bytes);
                input.pixels = std::span<const std::byte>(saved.pixels,
                    saved.row_bytes * static_cast<std::size_t>(saved.height));
                input.order = gui_forms::image::PngChannelOrder::bgra;
                input.alpha = raster_.frame_alpha() ? gui_forms::image::PngSourceAlpha::premultiplied
                                                    : gui_forms::image::PngSourceAlpha::opaque;
                encoded = gui_forms::host::detail::encode_presented_frame(*model_, scale_, input);
            }
        } else if (!raster_.encode_png(encoded)) {
            encoded.clear();
        }
        frame_capture_saved_ = detail::complete_frame_capture(options_.capture_path, encoded, scale_);
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
#endif
    }
public:
    // Read by run_windows after the message loop: the portable contract fails
    // the process when a requested capture was never saved.
    [[nodiscard]] bool frame_capture_saved() const noexcept { return frame_capture_saved_; }

private:

    // The client area `client` as the raster's device extent at the
    // window's scale.
    [[nodiscard]] gui_forms::detail::RasterExtent client_extent(const RECT& client) const noexcept {
        const LONG width = std::max<LONG>(0, client.right - client.left);
        const LONG height = std::max<LONG>(0, client.bottom - client.top);
        const std::optional<gui_forms::detail::PositiveFiniteScale> positive =
            gui_forms::detail::PositiveFiniteScale::of(scale_);
        const gui_forms::DeviceExtent device{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
        const gui_forms::detail::RasterExtent extent(
            device, positive ? *positive : gui_forms::detail::PositiveFiniteScale{});
        return extent;
    }

    // The client area in logical units.
    [[nodiscard]] Size logical_size_of_client() const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const Size size{static_cast<double>(client.right - client.left) / scale_,
                        static_cast<double>(client.bottom - client.top) / scale_};
        return size;
    }

    // The whole device pixels covering a logical rectangle, clipped to the
    // client area.
    [[nodiscard]] RECT device_rect(Rect logical) const noexcept {
        RECT client{};
        GetClientRect(hwnd_, &client);
        const RECT device{
            std::clamp<LONG>(static_cast<LONG>(std::floor(logical.x * scale_)),
                             client.left, client.right),
            std::clamp<LONG>(static_cast<LONG>(std::floor(logical.y * scale_)),
                             client.top, client.bottom),
            std::clamp<LONG>(static_cast<LONG>(std::ceil(
                                 (logical.x + logical.width) * scale_)),
                             client.left, client.right),
            std::clamp<LONG>(static_cast<LONG>(std::ceil(
                                 (logical.y + logical.height) * scale_)),
                             client.top, client.bottom)};
        return device;
    }

    // The device pixels a native rectangle covers; zero when it is empty.
    [[nodiscard]] static std::uint64_t device_pixels(const RECT& device) noexcept {
        if (device.right <= device.left || device.bottom <= device.top) {
            return 0U;
        }
        return static_cast<std::uint64_t>(device.right - device.left) *
               static_cast<std::uint64_t>(device.bottom - device.top);
    }

    [[nodiscard]] Rect logical_rect(const RECT& device) const noexcept {
        const Rect logical{device.left / scale_, device.top / scale_,
                           (device.right - device.left) / scale_,
                           (device.bottom - device.top) / scale_};
        return logical;
    }

    // Adds the window's update region to the pending damage rectangle by
    // rectangle. It must run before BeginPaint, which validates the region.
    // Windows exposes whole device pixels, so painting these rectangles
    // restores the same pixel edges a native exposure needs. Returns false
    // when the region cannot be read; the caller then falls back to rcPaint.
    bool add_update_region_damage() {
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        if (region == nullptr) {
            return false;
        }
        bool added = false;
        const int kind = GetUpdateRgn(hwnd_, region, FALSE);
        if (kind == SIMPLEREGION || kind == COMPLEXREGION) {
            const DWORD bytes = GetRegionData(region, 0, nullptr);
            // RGNDATA needs DWORD alignment, so the buffer is held in DWORDs.
            std::vector<DWORD> storage((bytes + sizeof(DWORD) - 1U) / sizeof(DWORD));
            RGNDATA* data = reinterpret_cast<RGNDATA*>(storage.data());
            if (bytes != 0U && GetRegionData(region, bytes, data) == bytes) {
                const RECT* rectangles = reinterpret_cast<const RECT*>((*data).Buffer);
                const DWORD count = (*data).rdh.nCount;
                for (DWORD index = 0; index < count; ++index) {
                    pending_damage_.add(logical_rect(rectangles[index]));
                }
                added = count != 0U;
            }
        } else if (kind == NULLREGION) {
            added = true;
        }
        DeleteObject(region);
        return added;
    }

    // Takes the scroll copies the model recorded with the damage just taken
    // (SurfaceRoot::take_scroll_copies), before that damage joins the held
    // damage: what this host still holds moves with each copy's pixels. The
    // next frame applies them in order (apply_scroll_copies). The
    // transactional profile records none.
    void take_scroll_copies() {
        taken_copies_.clear();
        (*model_).take_scroll_copies(taken_copies_);
        for (const ScrollCopy& copy : taken_copies_) {
            if (!pending_damage_.empty()) {
                pending_damage_ = gui_forms::damage_after_scroll_copy(pending_damage_, copy.clip, copy.offset);
            }
            pending_copies_.push_back(copy);
        }
        taken_copies_.clear();
    }

#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Applies the pending scroll copies to the frame begun (`frame_begun`)
    // before its damage is painted, and leaves the clips of those applied in
    // applied_copy_clips_: the frame presents them whole, since the window
    // still shows their pixels where they were. A copy that cannot be applied
    // (no frame, or the raster refuses it) damages every pending clip
    // instead: copies earlier in the list may have moved pixels in it, and
    // the repaint covers each clip. Without a frame the clips are also
    // invalidated, so a later WM_PAINT paints them.
    //
    // While host scroll is on, the copies are also kept in device pixels in
    // present_scrolls_, for the present to move the window's own pixels;
    // present_scrolls_ stays empty when any copy is not on whole device
    // pixels or any is refused, and the clips are then presented whole.
    void apply_scroll_copies(const bool frame_begun) {
        applied_copy_clips_.clear();
        present_scrolls_.clear();
        if (pending_copies_.empty()) {
            return;
        }
        bool applied = frame_begun;
        bool host_scrolling = host_scroll_presenter() != nullptr;
        for (const ScrollCopy& copy : pending_copies_) {
            if (applied) {
                applied = raster_.painter().scroll_copy(copy.clip, copy.offset);
            }
            applied_copy_clips_.push_back(copy.clip);
            presentation::PresentScroll scroll{};
            if (host_scrolling) {
                host_scrolling = presentation::device_present_scroll(copy, scale_, scroll);
            }
            if (host_scrolling) {
                present_scrolls_.push_back(scroll);
            }
        }
        pending_copies_.clear();
        if (!host_scrolling || !applied) {
            present_scrolls_.clear();
        }
        if (applied) {
            scroll_copies_applied_ += applied_copy_clips_.size();
            return;
        }
        for (const Rect clip : applied_copy_clips_) {
            pending_damage_.add(clip);
            if (frame_begun) {
                continue;
            }
            const RECT native_clip = device_rect(clip);
            InvalidateRect(hwnd_, &native_clip, FALSE);
        }
        scroll_copies_refused_ += applied_copy_clips_.size();
        applied_copy_clips_.clear();
    }

    // A frame that applied copies but did not reach the window leaves the
    // window's pixels behind the raster's in their clips: they are damaged
    // and painted again.
    void damage_unpresented_copies() {
        for (const Rect clip : applied_copy_clips_) {
            pending_damage_.add(clip);
            const RECT native_clip = device_rect(clip);
            InvalidateRect(hwnd_, &native_clip, FALSE);
        }
        applied_copy_clips_.clear();
        present_scrolls_.clear();
        // The window no longer shows the frame before: the next scrolls are
        // copied instead of moved.
        if (presenter_) {
            (*presenter_).notify_copy_contents_lost();
        }
    }

    // The window's presentation shim while host scroll is on: made at the
    // first frame that asks, after the process's policy (GUI_FORMS_PRESENT)
    // is read once for the window. Null while the policy leaves host scroll
    // off: the host then presents exactly as before, without the shim. While
    // it is on, every frame of the default profile is presented through the
    // shim, so that it knows when the window shows the frame before.
    presentation::PresentationShim* host_scroll_presenter() {
        if (!host_scroll_policy_read_) {
            host_scroll_policy_read_ = true;
            const presentation::PresentPolicy policy = presentation::present_policy_from_environment();
            host_scroll_policy_ = policy.host_scroll;
        }
        if (!host_scroll_policy_) {
            return nullptr;
        }
        if (!presenter_) {
            copy_path_ = std::make_unique<WindowsCopyPath>(raster_);
            presenter_ = std::make_unique<presentation::PresentationShim>(copy_path_.get(), nullptr, nullptr);
        }
        return presenter_.get();
    }

    // Presents `rectangles` (device pixels) of the raster to `target`
    // through the shim, after moving the window's pixels for
    // present_scrolls_ where it can; what reached the window is added to
    // `copied`. The rectangles must already leave out the scrolls' clips
    // (the shim adds each exposed strip, and the whole area of a scroll it
    // cannot move). Returns whether the frame was presented; on false the
    // shim stops moving pixels until a frame is presented again.
    bool present_through_shim(presentation::PresentationShim& presenter, HDC target,
                              std::span<const RECT> rectangles, PresentedArea& copied) {
        const WindowsRaster::PresentedPixels pixels = raster_.presented_pixels();
        if (pixels.pixels == nullptr || pixels.width <= 0 || pixels.height <= 0) {
            return false;
        }
        present_device_rects_.clear();
        present_device_rects_.reserve(rectangles.size());
        for (std::size_t index = 0; index < rectangles.size(); ++index) {
            const RECT device = rectangles[index];
            present_device_rects_.push_back(
                presentation::PresentRect{device.left, device.top, device.right, device.bottom});
        }
        presentation::PresentFrame frame{};
        frame.source.pixels = pixels.pixels;
        frame.source.row_bytes = pixels.row_bytes;
        frame.source.extent = presentation::PresentExtent{static_cast<std::uint32_t>(pixels.width),
                                                          static_cast<std::uint32_t>(pixels.height)};
        frame.damage = present_device_rects_;
        frame.scrolls = present_scrolls_;
        // Where the copy composes the band and the focus ring over the
        // raster.
        const SurfaceRoot::PresentAreas areas = raster_.composed_areas();
        std::array<presentation::PresentRect, SurfaceRoot::PresentAreas::capacity()> composed{};
        std::size_t composed_count = 0U;
        for (const DevicePixelRect& area : areas) {
            composed[composed_count] = presentation::PresentRect{area.left, area.top, area.right, area.bottom};
            ++composed_count;
        }
        frame.composed = std::span<const presentation::PresentRect>(composed.data(), composed_count);
        WindowsCopyPath& path = *copy_path_;
        path.window = hwnd_;
        path.target = target;
        path.copied = &copied;
        path.overlay_shown = (*model_).invalidation_overlay() != nullptr || !overlay_drawn_.empty();
        const presentation::PresentReport report = presenter.present(frame);
        path.target = nullptr;
        path.copied = nullptr;
        present_scrolls_.clear();
        const bool presented = report.outcome == presentation::PresentOutcome::presented;
        return presented;
    }
#endif

    void collect_damage(gui_forms::detail::FrameTurn turn = gui_forms::detail::FrameTurn::lifecycle) {
        // Nothing to collect for a destroyed window (A-gf-host-03-F8).
        if (hwnd_ == nullptr) {
            return;
        }
        follow_caption_scheme();
        report_display_timing();
        sync_manipulation();
        // Native move and size loops cannot wait on the scheduler handle.
        // Keep their timer bridge and recover if both wake routes failed.
        const FrameTime poll_time = FrameClock::now();
        const bool request_due = gui_forms::detail::frame_request_due((*model_).next_wake(), poll_time);
        const bool poll = gui_forms::detail::advances_frame_schedule(
            turn, !foreign_loop() && !schedule_wake_failed_, request_due);
        if (poll) {
            schedule_wake_failed_ = false;
            static_cast<void>((*model_).poll_frame_schedule(poll_time));
        }
        accessibility_.notify(scale_);
        DamageRegion damage = (*model_).take_damage();
        take_scroll_copies();
        // The outer band and the focus ring composed at present time (owner
        // rulings, 2026-12-04 and 2026-12-15): what they changed in joins
        // the paint owed, or is presented now when none is.
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        const bool paint_owed = !damage.empty() || !pending_damage_.empty() || !pending_copies_.empty();
#else
        const bool paint_owed = !damage.empty() || !pending_damage_.empty() || !pending_copies_.empty() ||
                                !present_scrolls_.empty();
#endif
        present_band_presentation(!paint_owed);
        // Each rectangle is invalidated on its own (stage DP): Windows keeps
        // them as one update region, so distant changes do not repaint what
        // lies between them.
        const std::span<const Rect> rectangles = damage.rectangles();
        // The window's draw trace notes each rectangle asked of Windows.
        const bool draw_traced = (*model_).draw_traced();
        for (std::size_t index = 0; index < rectangles.size(); ++index) {
            pending_damage_.add(rectangles[index]);
            const RECT native_damage = device_rect(rectangles[index]);
            if (native_damage.right > native_damage.left &&
                native_damage.bottom > native_damage.top) {
                InvalidateRect(hwnd_, &native_damage, FALSE);
                if (draw_traced) {
                    (*model_).note_draw_invalidation(logical_rect(native_damage));
                }
            }
        }
        if (poll) {
            arm_scheduled_wake();
        }
        // New retained damage may move or uncover a live surface: an idle
        // clock runs one more drain, which rests it again if nothing is
        // published (audit E4).
        if (!rectangles.empty() && live_idle_) {
            leave_live_idle();
        }
        const bool needs_live_clock = (*model_).has_live_surface_presentations() && !live_idle_;
        if (needs_live_clock && !live_clock_armed_) {
            arm_live_clock();
        } else if (!needs_live_clock && live_clock_armed_) {
            CancelWaitableTimer(live_frame_clock_);
            live_clock_armed_ = false;
            live_frame_due_ = false;
            live_clock_deadline_ = 0;
        }
    }

    // The caption follows the window's colour scheme (Windows field report
    // D9): dark while the window presents its dark scheme, light otherwise
    // and in high contrast, whose caption is the system's. Checked after
    // every event the window handles (collect_damage), which covers a
    // scheme the program sets and one an automatic scheme takes from
    // WM_SETTINGCHANGE "ImmersiveColorSet". Written only when it changes,
    // so a light window never writes the attribute and a caption the
    // program set itself stays until the scheme changes.
    void follow_caption_scheme() noexcept {
        const PresentationSettings& settings = (*model_).presentation_settings();
        const bool dark = settings.colour_scheme == ColourScheme::dark && !settings.high_contrast;
        if (dark == caption_dark_) {
            return;
        }
        caption_dark_ = dark;
        gui_forms::host::detail::apply_windows_caption_scheme(hwnd_, dark);
    }

    // Arms the model's next wake (audit N63): one nearer than
    // near_wake_limit on the high-resolution scheduler clock, a farther one
    // (or any while the native size/move loop runs, which waits on messages
    // only) on WM_TIMER. Either way the other is cancelled first.
    void arm_scheduled_wake() {
        // SetTimer with a null window makes a thread timer nobody kills
        // (A-gf-host-03-F8).
        if (hwnd_ == nullptr) {
            return;
        }
        KillTimer(hwnd_, scheduler_timer);
        if (scheduler_clock_armed_) {
            CancelWaitableTimer(scheduler_clock_);
            scheduler_clock_armed_ = false;
        }
        const stxlib::Optional<FrameTime> wake = (*model_).next_wake();
        if (wake.absent()) {
            return;
        }
        const FrameInterval remaining = *wake.value() - FrameClock::now();
        const bool soon = remaining < near_wake_limit;
        if (soon && scheduler_clock_ != nullptr && !foreign_loop()) {
            // Relative due times are in 100 ns units, negative.
            const std::chrono::nanoseconds::rep nanoseconds =
                std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count();
            LARGE_INTEGER due{};
            due.QuadPart = -(std::max<LONGLONG>)(static_cast<LONGLONG>(nanoseconds / 100), 1);
            scheduler_clock_armed_ = SetWaitableTimer(scheduler_clock_, &due, 0, nullptr, nullptr, FALSE) != FALSE;
            if (scheduler_clock_armed_) {
                return;
            }
        }
        const std::chrono::milliseconds::rep milliseconds =
            std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
        SetTimer(hwnd_, scheduler_timer,
                 static_cast<UINT>(std::clamp<std::int64_t>(milliseconds, 1, 60'000)), nullptr);
    }

    // A scheduled wake came due (WM_TIMER or the scheduler clock): the model
    // polls its schedule and its damage is collected. Housekeeping: nothing
    // is caught here; the window procedure is the fail-fast boundary.
    void scheduled_wake() {
        collect_damage(gui_forms::detail::FrameTurn::schedule);
    }

    // The live clock rests (audit E4): a drain found no new publication, so
    // the clock stops and the window arms the idle handshake; a producer's
    // next publication posts live_surface_wake_message. An idle window with
    // live surfaces registered schedules no frames.
    void enter_live_idle() {
        if (live_clock_armed_) {
            CancelWaitableTimer(live_frame_clock_);
        }
        live_clock_armed_ = false;
        live_frame_due_ = false;
        live_clock_deadline_ = 0;
        live_idle_ = true;
        ++live_idle_entries_;
        // Arming rechecks the generations, so a publication racing this
        // drain still wakes the window.
        (*model_).set_live_surface_idle_waiting(true);
    }

    // A publication or retained damage ends the rest: the clock runs again
    // while live presentations remain.
    void leave_live_idle() {
        if (!live_idle_) {
            return;
        }
        live_idle_ = false;
        (*model_).set_live_surface_idle_waiting(false);
        if (!(*model_).has_live_surface_presentations() || live_clock_armed_) {
            return;
        }
        arm_live_clock();
        if (foreign_loop() && modal_live_clock_ != nullptr && live_clock_armed_) {
            SetThreadpoolWait(modal_live_clock_, live_frame_clock_, nullptr);
        }
    }

    // Arms the live frame clock once, for the next deadline at a fixed phase
    // of the display's refresh: half a refresh period after the compositor's
    // vertical blank, as far as can be from the moment it samples window
    // content, so that each refresh takes exactly one live frame and none is
    // shown twice or skipped. A deadline is never less than half a period
    // after the previous one, so one refresh never fires twice. Without the
    // composition timing (no compositor, or a desktop it does not compose)
    // the deadlines keep a 60 Hz cadence from the previous one.
    void arm_live_clock() noexcept {
        live_clock_armed_ = false;
        if (live_frame_clock_ == nullptr || qpc_frequency_ <= 0) {
            return;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        LONGLONG period = qpc_frequency_ * 1000 / live_clock_fallback_millihertz;
        LONGLONG anchor = live_clock_deadline_ != 0 ? live_clock_deadline_ : now.QuadPart;
        DWM_TIMING_INFO timing{};
        timing.cbSize = sizeof(timing);
        if (dwm_composition_timing_ != nullptr &&
            dwm_composition_timing_(nullptr, &timing) == S_OK &&
            timing.qpcRefreshPeriod > 0U && timing.qpcVBlank > 0U) {
            period = static_cast<LONGLONG>(timing.qpcRefreshPeriod);
            anchor = static_cast<LONGLONG>(timing.qpcVBlank) + period / 2;
            live_timing_vblank_ = static_cast<LONGLONG>(timing.qpcVBlank);
            live_timing_source_ = LiveTimingSource::display_phased;
        } else {
            // The cadence's own phase stands in for the vertical blank.
            live_timing_vblank_ = anchor;
            live_timing_source_ = LiveTimingSource::fallback;
        }
        // DWM reports the primary display's timing only (a window handle is
        // refused since Windows 8.1). A window on another display with a
        // different refresh rate takes the timing the window holds for its
        // own monitor (report_display_timing: its vertical blanks, phased,
        // or its mode rate) and otherwise that display's mode period, at the
        // cadence's own phase (audit N64).
        const LONGLONG window_period = window_monitor_period();
        if (window_period > 0 && (window_period * 100 < period * 99 || window_period * 100 > period * 101)) {
            period = window_period;
            anchor = live_clock_deadline_ != 0 ? live_clock_deadline_ : now.QuadPart;
            live_timing_vblank_ = anchor;
            live_timing_source_ = LiveTimingSource::fallback;
            const DisplayTiming held = (*model_).display_timing();
            const LONGLONG held_period = held.paced() ? qpc_ticks(held.refresh_period) : 0;
            if (held_period > 0 && held.source != DisplayTimingSource::nominal) {
                // The latest presentation at or before now, in counter ticks.
                const FrameTime steady_now = FrameClock::now();
                const FrameTime latest =
                    next_on_grid(held.presentation_phase, held.refresh_period, steady_now) - held.refresh_period;
                period = held_period;
                live_timing_vblank_ = now.QuadPart - qpc_ticks(steady_now - latest);
                anchor = live_timing_vblank_ + period / 2;
                live_timing_source_ = held.source == DisplayTimingSource::display ? LiveTimingSource::display_phased
                                                                                 : LiveTimingSource::phased_timer;
            }
        }
        live_timing_period_ = period;
        LONGLONG earliest = now.QuadPart + 1;
        if (live_clock_deadline_ != 0) {
            earliest = (std::max)(earliest, live_clock_deadline_ + period / 2);
        }
        // The first deadline at or after `earliest` in the anchor's phase.
        LONGLONG offset = (earliest - anchor) % period;
        if (offset < 0) {
            offset += period;
        }
        const LONGLONG deadline = offset == 0 ? earliest : earliest + (period - offset);
        // Relative due times are in 100 ns units, negative.
        const LONGLONG hundreds = (deadline - now.QuadPart) * 10'000'000LL / qpc_frequency_;
        LARGE_INTEGER due{};
        due.QuadPart = -(std::max)(hundreds, static_cast<LONGLONG>(1));
        live_clock_armed_ = SetWaitableTimer(live_frame_clock_, &due, 0, nullptr, nullptr,
                                             FALSE) != FALSE;
        if (live_clock_armed_) {
            live_clock_deadline_ = deadline;
        }
        // A guest's loop never waits on the clock's handle.
        wait_guest_live_clock();
    }

    // Reports the display's timing to the model before each poll (design
    // note frame-source, section 3), so that its display-paced frames fall
    // on the display's refreshes and are drawn for the time they are shown:
    // DWM's composition timing (display timing, phased at its vertical
    // blank) where the window is on the primary display or on one of the
    // same rate; elsewhere the window's own monitor's vertical blanks, as
    // the DXGI vertical-blank thread measured them (display timing), and
    // until those agree, or without DXGI, the monitor's mode rate (nominal
    // timing, at the phase already held, or now); nothing (the model keeps
    // what it holds, assumed at first) where none is known. The thread is
    // wanted only while the window wants display frames on such a monitor.
    // A refused report changes nothing.
    void report_display_timing() {
        if (hwnd_ == nullptr || qpc_frequency_ <= 0) {
            return;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const FrameTime steady_now = FrameClock::now();
        DWM_TIMING_INFO timing{};
        timing.cbSize = sizeof(timing);
        const bool composed = dwm_composition_timing_ != nullptr && dwm_composition_timing_(nullptr, &timing) == S_OK &&
                              timing.qpcRefreshPeriod > 0U && timing.qpcVBlank > 0U;
        const LONGLONG composed_period = composed ? static_cast<LONGLONG>(timing.qpcRefreshPeriod) : 0;
        const LONGLONG window_period = window_monitor_period();
        const bool other_rate = window_period > 0 && (!composed || window_period * 100 < composed_period * 99 ||
                                                      window_period * 100 > composed_period * 101);
        const bool dwm_times = composed && !other_rate;
        const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        const bool frames_wanted = (*model_).wants_display_frames() || (*model_).has_live_surface_presentations();
        (*vblank_clock_).want(this, monitor, frames_wanted && !dwm_times);
        if (dwm_times) {
            const FrameInterval period = std::chrono::duration_cast<FrameInterval>(
                std::chrono::nanoseconds(qpc_nanoseconds(composed_period)));
            const LONGLONG since_vblank = now.QuadPart - static_cast<LONGLONG>(timing.qpcVBlank);
            const FrameTime vblank = steady_now - std::chrono::duration_cast<FrameInterval>(
                std::chrono::nanoseconds(qpc_nanoseconds(since_vblank)));
            const DisplayTiming reported = DisplayTiming::reported(DisplayTimingSource::display, period, vblank);
            static_cast<void>((*model_).set_display_timing(reported));
            return;
        }
        const stxlib::Optional<DisplayTiming> blanks = (*vblank_clock_).timing(monitor);
        if (blanks.present()) {
            static_cast<void>((*model_).set_display_timing(*blanks.value()));
            return;
        }
        if (!other_rate) {
            return;
        }
        const FrameInterval period =
            std::chrono::duration_cast<FrameInterval>(std::chrono::nanoseconds(qpc_nanoseconds(window_period)));
        const DisplayTiming held = (*model_).display_timing();
        const FrameTime phase = held.paced() ? held.presentation_phase : steady_now;
        const DisplayTiming reported = DisplayTiming::reported(DisplayTimingSource::nominal, period, phase);
        static_cast<void>((*model_).set_display_timing(reported));
    }

    // The refresh period, in counter ticks, of the display the window is on
    // when that is not the primary display (EnumDisplaySettingsW); 0 on the
    // primary display or when the rate is unknown (0 or 1 Hz: the
    // hardware default).
    [[nodiscard]] LONGLONG window_monitor_period() const noexcept {
        if (hwnd_ == nullptr || qpc_frequency_ <= 0) {
            return 0;
        }
        const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONULL);
        const POINT origin{0, 0};
        const HMONITOR primary = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        if (monitor == nullptr || monitor == primary) {
            return 0;
        }
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info) == FALSE) {
            return 0;
        }
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) == FALSE) {
            return 0;
        }
        if (mode.dmDisplayFrequency <= 1U) {
            return 0;
        }
        const LONGLONG ticks = qpc_frequency_ / static_cast<LONGLONG>(mode.dmDisplayFrequency);
        return ticks;
    }

    // The display timing the live clock was last phased to, in FrameClock
    // time, for the surfaces' presentation reports (design note section 8);
    // empty before the clock was first armed.
    [[nodiscard]] LiveDisplayTiming live_display_timing() const noexcept {
        LiveDisplayTiming timing;
        if (qpc_frequency_ <= 0 || live_timing_period_ <= 0) {
            return timing;
        }
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        const FrameTime steady_now = FrameClock::now();
        timing.refresh_period = std::chrono::duration_cast<FrameInterval>(
            std::chrono::nanoseconds(qpc_nanoseconds(live_timing_period_)));
        timing.last_vblank = steady_now - std::chrono::duration_cast<FrameInterval>(
            std::chrono::nanoseconds(qpc_nanoseconds(now.QuadPart - live_timing_vblank_)));
        timing.source = live_timing_source_;
        return timing;
    }

    // A frame-clock interval as QueryPerformanceCounter ticks, split so
    // that a long interval does not overflow.
    [[nodiscard]] LONGLONG qpc_ticks(FrameInterval interval) const noexcept {
        const LONGLONG nanoseconds =
            static_cast<LONGLONG>(std::chrono::duration_cast<std::chrono::nanoseconds>(interval).count());
        const LONGLONG seconds = nanoseconds / 1'000'000'000LL;
        const LONGLONG remainder = nanoseconds % 1'000'000'000LL;
        const LONGLONG ticks = seconds * qpc_frequency_ + remainder * qpc_frequency_ / 1'000'000'000LL;
        return ticks;
    }

    // QueryPerformanceCounter ticks as nanoseconds, split so that a long
    // interval does not overflow.
    [[nodiscard]] LONGLONG qpc_nanoseconds(LONGLONG ticks) const noexcept {
        const LONGLONG seconds = ticks / qpc_frequency_;
        const LONGLONG remainder = ticks % qpc_frequency_;
        const LONGLONG nanoseconds = seconds * 1'000'000'000LL + remainder * 1'000'000'000LL / qpc_frequency_;
        return nanoseconds;
    }

    // Whether a loop other than run_windows' own dispatches this window's
    // messages, so that nothing waits on the live and scheduler clocks'
    // handles: the native size/move loop, or the embedder's loop of a guest
    // (mark_guest). The clocks then ride the threadpool wait (posting
    // modal_live_clock_message) and WM_TIMER.
    [[nodiscard]] bool foreign_loop() const noexcept { return in_size_move_ || guest_; }

    // A guest's live clock, armed (arm_live_clock): waited on from the
    // threadpool, as start_modal_live_clock waits; the modal live timer
    // when that wait cannot be made.
    void wait_guest_live_clock() noexcept {
        if (!guest_ || hwnd_ == nullptr || !live_clock_armed_) {
            return;
        }
        if (modal_live_clock_ == nullptr) {
            modal_live_clock_ = CreateThreadpoolWait(&modal_live_clock_signalled, static_cast<PVOID>(hwnd_), nullptr);
        }
        if (modal_live_clock_ == nullptr) {
            SetTimer(hwnd_, modal_live_surface_timer, live_surface_period_milliseconds, nullptr);
            return;
        }
        SetThreadpoolWait(modal_live_clock_, live_frame_clock_, nullptr);
    }

    // Starts the modal live clock (WM_ENTERSIZEMOVE): arms the live frame
    // clock and waits on it from the threadpool. False when there is no
    // clock or the wait cannot be made, and the caller falls back.
    bool start_modal_live_clock() noexcept {
        if (live_frame_clock_ == nullptr || hwnd_ == nullptr) {
            return false;
        }
        if (modal_live_clock_ == nullptr) {
            modal_live_clock_ = CreateThreadpoolWait(&modal_live_clock_signalled, static_cast<PVOID>(hwnd_), nullptr);
            if (modal_live_clock_ == nullptr) {
                return false;
            }
        }
        if (!live_clock_armed_) {
            arm_live_clock();
        }
        if (!live_clock_armed_) {
            return false;
        }
        SetThreadpoolWait(modal_live_clock_, live_frame_clock_, nullptr);
        return true;
    }

    // Stops the modal live clock and waits for a callback in flight, so that
    // none runs after this returns; the wait object is kept for the next
    // size/move loop.
    void stop_modal_live_clock() noexcept {
        if (modal_live_clock_ == nullptr) {
            return;
        }
        SetThreadpoolWait(modal_live_clock_, nullptr, nullptr);
        WaitForThreadpoolWaitCallbacks(modal_live_clock_, TRUE);
    }

    // Called inside model operations, including paint. Never poll here.
    // If the queue refuses a post, use the existing scheduler timer to
    // answer the owed wake even if no more input arrives.
    void post_schedule_wake() noexcept {
        if (hwnd_ == nullptr) {
            return;
        }
        if (PostMessageW(hwnd_, schedule_wake_message, 0, 0) != FALSE) {
            ++schedule_wakes_posted_;
        } else if (SetTimer(hwnd_, scheduler_timer, 1U, nullptr) == 0U) {
            schedule_wake_failed_ = true;
        }
    }

    void request_render_wake() noexcept {
        if (hwnd_ == nullptr || render_dispatch_pending_ ||
            presentation_pending_) {
            return;
        }
        render_dispatch_pending_ = true;
        if (!PostMessageW(hwnd_, render_dispatch_message, 0, 0)) {
            render_dispatch_pending_ = false;
        }
    }

#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // The frame sequence for new live frames (stage DP decision 2), in one
    // tick: gather the frames and the retained damage they caused (an
    // overlay's share above a changed frame, #69) with any damage still
    // pending; compose the frames, then the retained painting over them, into
    // the raster; present the combined rectangles once. An overlay is never a
    // wake behind the frame beneath it, and the screen stays a copy of the
    // raster.
    void present_live_frame_sequence(const std::vector<LiveSurfacePresentation>& updates) {
        const std::chrono::steady_clock::time_point started =
            std::chrono::steady_clock::now();
        const DamageRegion taken = (*model_).take_damage();
        take_scroll_copies();
        const std::span<const Rect> taken_rectangles = taken.rectangles();
        for (std::size_t index = 0; index < taken_rectangles.size(); ++index) {
            pending_damage_.add(taken_rectangles[index]);
        }
        // Gather and compose. Each surface's frame is taken once, with the
        // region it changed since this host last drew it; the core splits a
        // clip around overlays, and every fragment draws from that one frame.
        // Where the placement is unchanged and the frame opaque, only the
        // changed region is drawn and copied: outside it the raster already
        // holds this frame's pixels (as on macOS).
        prepare_frame_alpha();
        static_cast<void>(raster_.synchronize_images((*model_).image_resources()));
        const bool frame_begun = raster_.begin_frame();
        // A scroll copy can move a live surface's previous pixels: frames
        // are then drawn over their whole clips.
        const bool regions_usable = !live_region_lost_ && pending_copies_.empty();
        apply_scroll_copies(frame_begun);
        // The copies' clips are presented whole, since the window still
        // shows their pixels where they were; with host scroll the window
        // moves those pixels itself and the shim copies only what the moves
        // exposed.
        const bool host_scrolling = !present_scrolls_.empty();
        DamageRegion screen;
        if (!host_scrolling) {
            for (const Rect clip : applied_copy_clips_) {
                screen.add(clip);
            }
        }
        // The band's and the ring's changed areas owed to a paint present
        // with this one.
        const bool band_joins = !band_owed_.empty();
        for (const Rect area : band_owed_.rectangles()) {
            screen.add(area);
        }
        std::uint64_t live_pixels = 0U;
        bool regions_taken = false;
        live_frames_.clear();
        live_frame_sources_.clear();
        composed_live_pixels_.clear();
        composed_live_rectangles_.clear();
        for (std::size_t index = 0; index < updates.size(); ++index) {
            const gui_forms::LiveSurfacePresentation& update = updates[index];
            std::size_t source = live_frames_.size();
            for (std::size_t earlier = 0; earlier < index; ++earlier) {
                if (updates[earlier].surface == update.surface) {
                    source = live_frame_sources_[earlier];
                    break;
                }
            }
            if (source == live_frames_.size()) {
                LiveSurfaceFrame taken_frame{};
                if (update.surface) {
                    taken_frame = (*update.surface).acquire_for_presentation(this);
                    if (taken_frame) {
                        regions_taken = true;
                    }
                }
                live_frames_.push_back(std::move(taken_frame));
                composed_live_pixels_.push_back(0U);
                composed_live_rectangles_.push_back(0U);
            }
            live_frame_sources_.push_back(source);
            const LiveSurfaceFrame& frame = live_frames_[source];
            if (!frame) {
                continue;
            }
            Rect region = update.clip;
            if (regions_usable && update.damage_limited && frame.opaque()) {
                const Rect changed = gui_forms::detail::live_damage_in_window(
                    frame.damage(), update.destination, frame.width(), frame.height(), scale_);
                region = update.copy_region(changed);
            }
            if (region.empty() || !frame_begun) {
                continue;
            }
            if (!raster_.compose_live_surface_frame(frame, update.destination, region)) {
                ++live_updates_failed_;
                continue;
            }
            (*model_).note_live_surface_presented(update, region);
            screen.add(region);
            const std::uint64_t pixels = device_pixels(device_rect(region));
            composed_live_pixels_[source] += pixels;
            ++composed_live_rectangles_[source];
            live_pixels += pixels;
        }
        std::uint64_t live_composed = 0U;
        for (std::size_t index = 0; index < composed_live_rectangles_.size(); ++index) {
            if (composed_live_rectangles_[index] != 0U) {
                ++live_composed;
            }
        }
        stxlib::Optional<PaintReceipt> receipt;
        if (frame_begun && !pending_damage_.empty()) {
            // Clip to the damaged rectangles, not their bounds, as on macOS.
            render::SkiaRaster& painter = raster_.painter();
            painter.save();
            painter.clip_damage(pending_damage_);
            receipt = (*model_).paint(painter, pending_damage_.rectangles());
            painter.restore();
            if (receipt.present()) {
                const std::span<const Rect> painted = pending_damage_.rectangles();
                for (std::size_t index = 0; index < painted.size(); ++index) {
                    screen.add(painted[index]);
                }
            }
        }
        raster_.end_frame();
        // After a resize the whole raster is copied once (expose_whole_raster_).
        const bool expose_whole = expose_whole_raster_ && frame_begun;
        if (expose_whole) {
            screen.add(Rect{0.0, 0.0, logical_size_of_client().width, logical_size_of_client().height});
        }
        // Present: each rectangle once, and none left for WM_PAINT to repeat.
        HDC target = GetDC(hwnd_);
        if (target == nullptr) {
            live_updates_failed_ += live_composed;
            damage_unpresented_copies();
            return;
        }
        bool presented = true;
        PresentedArea copied;
        const std::chrono::steady_clock::time_point copy_started =
            std::chrono::steady_clock::now();
        const std::span<const Rect> presented_rectangles = screen.rectangles();
        presentation::PresentationShim* const presenter = host_scroll_presenter();
        if (presenter != nullptr) {
            present_native_rects_.clear();
            present_native_rects_.reserve(presented_rectangles.size());
            for (std::size_t index = 0; index < presented_rectangles.size(); ++index) {
                present_native_rects_.push_back(device_rect(presented_rectangles[index]));
            }
            presented = present_through_shim(*presenter, target, present_native_rects_, copied);
        } else {
            for (std::size_t index = 0; index < presented_rectangles.size(); ++index) {
                const RECT device = device_rect(presented_rectangles[index]);
                const std::uint64_t pixels = device_pixels(device);
                if (pixels == 0U) {
                    continue;
                }
                if (raster_.present(target, device)) {
                    ValidateRect(hwnd_, &device);
                    copied.device_pixels += pixels;
                    ++copied.rectangles;
                } else {
                    presented = false;
                }
            }
        }
        ReleaseDC(hwnd_, target);
        present_invalidation_overlay();
        if (expose_whole && presented) {
            expose_whole_raster_ = false;
        }
        copied.copy_nanoseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - copy_started).count());
        const std::uint64_t elapsed = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count());
        // A region taken from a surface is cleared; only a presented raster
        // keeps it valid, so after a failure the next tick copies whole clips.
        if (regions_taken) {
            live_region_lost_ = !presented;
        }
        if (presented) {
            applied_copy_clips_.clear();
            if (band_joins) {
                band_owed_.clear();
            }
        } else {
            damage_unpresented_copies();
        }
        // Live frames are copied inside this one present: their regions are
        // reported as live and the rest as retained, and the duration is
        // split between them by pixel share.
        PresentedArea retained;
        retained.device_pixels = copied.device_pixels > live_pixels ?
            copied.device_pixels - live_pixels : 0U;
        retained.rectangles = copied.rectangles;
        // A tick with a receipt reports the copy time with the retained
        // present; a live-only tick with its first live frame.
        if (receipt.present()) {
            retained.copy_nanoseconds = copied.copy_nanoseconds;
        }
        std::uint64_t unreported_copy = receipt.present() ? 0U : copied.copy_nanoseconds;
        const std::uint64_t all_pixels = retained.device_pixels + live_pixels;
        const std::uint64_t live_elapsed = all_pixels == 0U ? 0U :
            static_cast<std::uint64_t>(static_cast<double>(elapsed) *
                static_cast<double>(live_pixels) / static_cast<double>(all_pixels));
        if (presented && receipt.present() &&
            (*model_).notify_presented(*receipt.value(), elapsed - live_elapsed, retained)) {
            pending_damage_.clear();
        }
        // Retained damage the sequence painted with the frames, or left for a
        // later WM_PAINT (a declined paint or a failed copy).
        if (!pending_damage_.empty()) {
            ++live_sequence_retained_deferred_;
        } else if (receipt.present()) {
            ++live_sequence_retained_presented_;
        }
        if (!presented) {
            live_updates_failed_ += live_composed;
            return;
        }
        live_updates_presented_ += live_composed;
        // Each surface shown learns the generation it showed and the display
        // timing of this tick (design note sections 7 and 8), once per tick.
        const LiveDisplayTiming display_timing = live_display_timing();
        for (std::size_t index = 0; index < updates.size(); ++index) {
            const std::size_t source = live_frame_sources_[index];
            bool first = true;
            for (std::size_t earlier = 0; earlier < index; ++earlier) {
                if (live_frame_sources_[earlier] == source) {
                    first = false;
                }
            }
            if (!first || !updates[index].surface || !live_frames_[source]) {
                continue;
            }
            if (composed_live_rectangles_[source] == 0U) {
                continue;
            }
            (*updates[index].surface).notify_presented(live_frames_[source].generation(), display_timing);
        }
        const std::uint64_t live_duration = live_composed == 0U ? 0U :
            (receipt.present() ? live_elapsed : elapsed) / live_composed;
        // One report per surface frame; its fragments are its rectangles.
        for (std::size_t index = 0; index < composed_live_pixels_.size(); ++index) {
            if (composed_live_rectangles_[index] == 0U) {
                continue;
            }
            PresentedArea live;
            live.device_pixels = composed_live_pixels_[index];
            live.rectangles = composed_live_rectangles_[index];
            live.copy_nanoseconds = unreported_copy;
            unreported_copy = 0U;
            (*model_).notify_live_presented(live_duration, live);
        }
    }
#endif

    void present_live_surface_updates() {
        const gui_forms::host::DrawReentryGuard reentry(drawing_, "windows.present_live_surface_updates");
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // Placements are model-current. Never consume their generations while
        // the retained front belongs to an older layout, scale or revision.
        const PaintLeaseSnapshot lease = (*model_).paint_lease_snapshot();
        if (!pending_damage_.empty() || !raster_.matches_front(lease)) {
            return;
        }
#endif
        ++live_presentation_drains_;
        const std::chrono::steady_clock::time_point started =
            std::chrono::steady_clock::now();
        std::vector<LiveSurfacePresentation> updates =
            (*model_).take_live_surface_presentations();
        live_updates_sampled_ += updates.size();
        if (!(*model_).has_live_surface_presentations() && live_clock_armed_) {
            CancelWaitableTimer(live_frame_clock_);
            live_clock_armed_ = false;
            live_clock_deadline_ = 0;
        }
        // Nothing new: the clock rests until a producer publishes (E4).
        if (updates.empty() && (*model_).has_live_surface_presentations()) {
            enter_live_idle();
        }
        if (updates.empty() || hwnd_ == nullptr) {
            return;
        }
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        HDC target = GetDC(hwnd_);
        if (target == nullptr) {
            live_updates_failed_ += updates.size();
            return;
        }
        for (const gui_forms::LiveSurfacePresentation& update : updates) {
            const std::chrono::steady_clock::time_point update_started =
                std::chrono::steady_clock::now();
            if (raster_.present_live_surface(target, update)) {
                ++live_updates_presented_;
                (*model_).note_live_surface_presented(update, update.clip);
                PresentedArea copied;
                copied.device_pixels = device_pixels(device_rect(update.clip));
                copied.rectangles = copied.device_pixels != 0U ? 1U : 0U;
                const std::uint64_t update_duration = static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - update_started).count());
                (*model_).notify_live_presented(update_duration, copied);
            } else {
                ++live_updates_failed_;
                pending_damage_.add(update.clip);
                recovery_expose_pending_ = true;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        ReleaseDC(hwnd_, target);
        present_invalidation_overlay();
#else
        present_live_frame_sequence(updates);
#endif
        const std::uint64_t duration = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count());
        live_present_duration_nanoseconds_ += duration;
        live_worst_present_duration_nanoseconds_ =
            (std::max)(live_worst_present_duration_nanoseconds_, duration);
    }

    // WM_PAINT: the first one after the first show copies the frame
    // painted before it (copy_first_frame); every other paints what is
    // owed (paint_frame). The first paint of a shown window posts the
    // start-up work that waited for it.
    void paint() {
        // Re-entry guard over the whole WM_PAINT (callback lifetimes), the first-frame copy included.
        const gui_forms::host::DrawReentryGuard reentry(drawing_, "windows.paint");
        // The window's draw trace (MCP inspect "draw"): the update region
        // this WM_PAINT draws, read before anything validates it.
        const bool draw_traced = model_ && (*model_).draw_traced();
        DrawTraceDraw traced{};
        traced.kind = DrawTraceDrawKind::platform_paint;
        traced.started = std::chrono::steady_clock::now();
        if (draw_traced && hwnd_ != nullptr) {
            read_traced_update_region(traced);
        }
        // The first WM_PAINT after the first show ends the first show: it
        // copies the staged frame (or paints) and uncloaks the window below.
        bool copied_first = false;
        bool first_paint = false;
        bool uncloak = false;
        if (const FirstShowAwaitingPaint* const awaiting = std::get_if<FirstShowAwaitingPaint>(&first_show_)) {
            first_paint = true;
            uncloak = (*awaiting).cloaked;
            const bool staged = (*awaiting).frame_staged;
            first_show_ = FirstShowDone{};
            if (staged) {
                copied_first = copy_first_frame();
            }
        }
        const std::chrono::steady_clock::time_point painting = std::chrono::steady_clock::now();
        const bool presented = copied_first || paint_frame();
        if (draw_traced && model_) {
            const std::chrono::nanoseconds spent = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - traced.started);
            traced.duration_nanoseconds = static_cast<std::uint64_t>(spent.count());
            traced.presented = presented;
            (*model_).note_draw(traced);
        }
        // A first paint that presented nothing shows the window without a
        // frame: an error, logged as on the other hosts (first_frame_show_log.hpp).
        if (first_paint && !presented) {
            gui_forms::FirstFrameShowStep failed{};
            failed.show = true;
            failed.cause = gui_forms::FirstFrameShowCause::deadline;
            gui_forms::FirstFrameShowSnapshot snapshot{};
            snapshot.last_wait = std::chrono::duration_cast<gui_forms::FrameInterval>(
                std::chrono::steady_clock::now() - painting);
            gui_forms::detail::log_first_frame_show("windows", failed, snapshot);
        }
        // The first frame is on the window: DWM may show it now.
        if (uncloak && hwnd_ != nullptr) {
            static_cast<void>(set_window_cloak(hwnd_, false));
        }
        post_start_up();
    }

    // Posts start_up_message once, while the start-up work waits and the
    // window is shown; a failed post is tried again by the next paint.
    void post_start_up() noexcept {
        if (start_up_ != StartUpStep::pending || hwnd_ == nullptr || IsWindowVisible(hwnd_) == FALSE) {
            return;
        }
        if (PostMessageW(hwnd_, start_up_message, 0, 0) != FALSE) {
            start_up_ = StartUpStep::posted;
        }
    }

    // The first frame, painted into the raster before the window is first
    // shown (owner: paint first, then display, so that a program stuck in
    // contention never shows an empty frame; first_frame_show.hpp's order of
    // events, as on macOS and Linux). The window is first sized for the
    // client area `command` will give (size_for_first_show). The frame is
    // acknowledged as presented without reaching the window, as Linux
    // stages its unmapped first frame: the first WM_PAINT copies exactly it
    // (FirstShowAwaitingPaint::frame_staged). A frame that does not begin or that the
    // model declines leaves the first WM_PAINT to paint, as before.
    //
    // It is a host draw, so it holds the re-entry guard (callback
    // lifetimes) over its frame: a draw of this window entered from a nested
    // event loop during it ends the process, as in paint(). show_with runs inside
    // program callbacks, though, and one of this window's own draws may be
    // running then (a callback run from a live presentation of the hidden
    // window that shows it): that show leaves the raster and the damage
    // alone, paints nothing ahead and lets the first WM_PAINT paint, rather
    // than resize or replace them under the draw.
    void paint_before_show(int command) {
        if (hwnd_ == nullptr || drawing_) {
            return;
        }
        size_for_first_show(command);
        if (hwnd_ == nullptr || raster_.width() <= 0 || raster_.height() <= 0) {
            return;
        }
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // Scroll copies move pixels a window shows; it shows none yet.
        if (!pending_copies_.empty()) {
            return;
        }
#endif
        const gui_forms::host::DrawReentryGuard reentry(drawing_, "windows.paint_before_show");
        collect_damage();
        if (hwnd_ == nullptr) {
            return;
        }
        RECT client{};
        GetClientRect(hwnd_, &client);
        pending_damage_.add(logical_rect(client));
        const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        prepare_frame_alpha();
        const bool images_ready = raster_.synchronize_images((*model_).image_resources());
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        const bool begun = images_ready && raster_.begin_frame(pending_damage_);
#else
        // As paint_frame: the default profile paints with what it has.
        static_cast<void>(images_ready);
        const bool begun = raster_.begin_frame(pending_damage_);
#endif
        stxlib::Optional<PaintReceipt> receipt{};
        if (begun) {
            receipt = (*model_).paint(raster_.painter(), pending_damage_.rectangles());
        }
        bool staged = false;
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        // Committed with nothing presented: the front holds the frame.
        if (receipt.present()) {
            staged = raster_.commit_frame(nullptr, std::span<const RECT>{}, *receipt.value());
        }
        if (!staged) {
            raster_.abort_frame();
        }
#else
        if (begun) {
            raster_.end_frame();
        }
        staged = receipt.present();
#endif
        if (!staged || hwnd_ == nullptr) {
            return;
        }
        const std::uint64_t elapsed = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started).count());
        // Nothing reached the window yet; the first WM_PAINT copies it.
        const PresentedArea staged_area{};
        if (!(*model_).notify_presented(*receipt.value(), elapsed, staged_area)) {
            return;
        }
        pending_damage_.clear();
        if (FirstShowAwaitingPaint* const awaiting = std::get_if<FirstShowAwaitingPaint>(&first_show_)) {
            (*awaiting).frame_staged = true;
        }
    }

    // Before the first show: the scale of the monitor the window is on now
    // (placing it for its start position may have moved it), and for a
    // maximized show the client area the monitor's work area gives. What
    // differs from the attach is reported (HostScaleEvent, HostResizeEvent)
    // and the raster resized, here, once, so the show's own WM_SIZE finds
    // them current (resize keeps the staged frame then) and the first
    // layout and raster are not thrown away. A prediction that misses
    // costs only that: the show's WM_SIZE or WM_DPICHANGED lays out again,
    // as before.
    void size_for_first_show(int command) {
        double next = query_scale(hwnd_);
        if (const std::optional<gui_forms::detail::PositiveFiniteScale> own =
                gui_forms::detail::PositiveFiniteScale::of(options_.scale_override)) {
            next = (*own).value();
        }
        const bool rescaled = next != scale_;
        if (rescaled) {
            scale_ = next;
            report_scale();
            if (hwnd_ == nullptr) {
                return;
            }
        }
        RECT client{};
        GetClientRect(hwnd_, &client);
        const bool maximized = command == SW_SHOWMAXIMIZED || command == SW_MAXIMIZE;
        if (maximized) {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(MONITORINFO);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE) {
                // A maximized window's borders lie outside the work area and
                // its caption inside it (DefWindowProc's WM_GETMINMAXINFO):
                // its client area is the work area less the caption.
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
                const DWORD extended = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
                RECT frame{0, 0, 0, 0};
                adjust_client_frame(frame, style, extended, scale_);
                const LONG caption = std::max<LONG>(0, -frame.top - frame.bottom);
                client.left = 0;
                client.top = 0;
                client.right = monitor.rcWork.right - monitor.rcWork.left;
                client.bottom = std::max<LONG>(0, monitor.rcWork.bottom - monitor.rcWork.top - caption);
            }
        }
        const gui_forms::detail::RasterExtent extent = client_extent(client);
        const bool resized = static_cast<int>(extent.device().width) != raster_.width() ||
                             static_cast<int>(extent.device().height) != raster_.height();
        if (!rescaled && !resized) {
            return;
        }
        static_cast<void>(raster_.resize(extent));
        raster_holds_frame_ = false;
        const Size logical{std::max(0.0, (client.right - client.left) / scale_),
                           std::max(0.0, (client.bottom - client.top) / scale_)};
        owe_geometry_if_refused(dispatch(HostResizeEvent{logical}));
    }

    // The first WM_PAINT after the first show: the raster holds the frame
    // painted before it (paint_before_show), so Windows' update region is
    // copied from it with no paint, as Linux copies its first Expose burst
    // and macOS orders its window front with the frame drawn. Damage that
    // arrived since (the activation the show causes) is invalidated again
    // afterwards, for an ordinary later frame. False, having done nothing,
    // when the raster no longer holds that frame (a resize since).
    [[nodiscard]] bool copy_first_frame() {
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        if (expose_whole_raster_ || !pending_copies_.empty()) {
            return false;
        }
#endif
        if (!raster_.holds_presentable_frame()) {
            return false;
        }
        PAINTSTRUCT copy_state{};
        HDC copy_dc = BeginPaint(hwnd_, &copy_state);
        const bool copied = copy_dc != nullptr && raster_.present(copy_dc, copy_state.rcPaint);
        EndPaint(hwnd_, &copy_state);
        RECT client{};
        GetClientRect(hwnd_, &client);
        if (!copied) {
            // A copy that failed is painted: the whole client is owed.
            raster_holds_frame_ = false;
            pending_damage_.add(logical_rect(client));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        const bool whole = copy_state.rcPaint.left <= client.left && copy_state.rcPaint.top <= client.top &&
                           copy_state.rcPaint.right >= client.right && copy_state.rcPaint.bottom >= client.bottom;
        if (whole) {
            raster_holds_frame_ = true;
        }
#endif
        const std::span<const Rect> owed = pending_damage_.rectangles();
        for (std::size_t index = 0; index < owed.size(); ++index) {
            const RECT native_damage = device_rect(owed[index]);
            if (native_damage.right > native_damage.left && native_damage.bottom > native_damage.top) {
                InvalidateRect(hwnd_, &native_damage, FALSE);
            }
        }
        complete_frame_capture_if_due(copy_state.rcPaint);
        return true;
    }

    // Paints what is owed and presents it; returns whether a frame reached
    // the window (paint() logs a first paint that presented nothing).
    [[nodiscard]] bool paint_frame() {
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
        const bool update_region_read = add_update_region_damage();
        PAINTSTRUCT paint_state{};
        HDC dc = BeginPaint(hwnd_, &paint_state);
        const PaintLeaseSnapshot before = (*model_).paint_lease_snapshot();
        if (recovery_expose_pending_ ||
            (pending_damage_.empty() && raster_.matches_front(before))) {
            recovery_expose_pending_ = false;
            const bool front_presented = raster_.present(dc, paint_state.rcPaint);
            EndPaint(hwnd_, &paint_state);
            if (front_presented) {
                present_band_owed();
            }
            return front_presented;
        }
        const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        // Windows exposes whole device pixels. Include its complete update
        // region even when logical damage exists, so all drawing operations
        // restore the same pixel edges and native exposures are not omitted.
        if (!update_region_read) {
            pending_damage_.add(logical_rect(paint_state.rcPaint));
        }
        // Present exactly the rectangles painted (stage DP partial present):
        // the candidate carries the front's pixels everywhere else.
        const std::span<const Rect> painted_rectangles = pending_damage_.rectangles();
        std::vector<RECT> present_rectangles;
        present_rectangles.reserve(painted_rectangles.size());
        for (std::size_t index = 0; index < painted_rectangles.size(); ++index) {
            const RECT device = device_rect(painted_rectangles[index]);
            if (device_pixels(device) != 0U) {
                present_rectangles.push_back(device);
            }
        }
        stxlib::Optional<PaintReceipt> receipt{};
        bool presented = false;
        std::uint64_t transactional_copy_nanoseconds = 0U;
        // A paint tick is housekeeping: nothing is caught. Its budget is the
        // model's expectation (paint_within_budget); an exception from a
        // control's paint ends the process at the window procedure.
        prepare_frame_alpha();
        const bool images_ready = raster_.synchronize_images((*model_).image_resources());
        const bool begun = images_ready && raster_.begin_frame(pending_damage_);
        if (begun) {
            receipt = (*model_).paint(raster_.painter(), pending_damage_.rectangles());
        }
        if (receipt.present()) {
            const std::chrono::steady_clock::time_point copy_started =
                std::chrono::steady_clock::now();
            presented = raster_.commit_frame(dc, present_rectangles, *receipt.value());
            transactional_copy_nanoseconds = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now() - copy_started).count());
        }
        if (!presented) {
            raster_.abort_frame();
            static_cast<void>(raster_.present(dc, paint_state.rcPaint));
        }
        EndPaint(hwnd_, &paint_state);
        const std::chrono::nanoseconds elapsed =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started);
        if (presented) {
            const PaintLeaseSnapshot current = (*model_).paint_lease_snapshot();
            bool acknowledged = current.surface_epoch == (*receipt.value()).surface_epoch &&
                current.presented_revision == (*receipt.value()).rendered_revision;
            if (!acknowledged) {
                PresentedArea copied;
                copied.copy_nanoseconds = transactional_copy_nanoseconds;
                for (std::size_t index = 0; index < present_rectangles.size(); ++index) {
                    copied.device_pixels += device_pixels(present_rectangles[index]);
                    ++copied.rectangles;
                }
                acknowledged = (*model_).notify_presented(*receipt.value(),
                    static_cast<std::uint64_t>(elapsed.count()), copied);
            }
            if (acknowledged) {
                pending_damage_.clear();
                complete_frame_capture_if_due(paint_state.rcPaint);
            }
        }
        if (!presented) {
            // One exposure-only recovery pass; retain damage until a later
            // application/native request instead of continuously retrying OOM.
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "gui-forms-host=transaction-frame-not-presented\n"));
            recovery_expose_pending_ = true;
            if (hwnd_ != nullptr) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        // A paint that closed the window leaves nothing to present or
        // collect (A-gf-host-03-F8).
        if (hwnd_ == nullptr) {
            return presented;
        }
        // The band's and the ring's changed areas, from the front this
        // paint committed, with it.
        if (presented) {
            present_band_owed();
        }
        present_invalidation_overlay();
        collect_damage();
        return presented;
#else
        // After a resize the raster is current outside the pending damage, so
        // the window's update region (what Windows invalidated) is copied
        // from it, not painted again: the whole client is presented.
        const bool expose_whole = expose_whole_raster_;
        // Nothing owed: the raster holds the frame the window showed, so
        // Windows' update region is copied from it with no paint
        // (invalidation study C10), as macOS and the transactional build do.
        if (!expose_whole && raster_holds_frame_ && pending_damage_.empty() && pending_copies_.empty()) {
            PAINTSTRUCT copy_state{};
            HDC copy_dc = BeginPaint(hwnd_, &copy_state);
            const bool copied = copy_dc != nullptr && raster_.present(copy_dc, copy_state.rcPaint);
            EndPaint(hwnd_, &copy_state);
            if (copied) {
                present_band_owed();
                return true;
            }
            // A copy that failed is painted: the whole client is owed.
            raster_holds_frame_ = false;
            RECT client{};
            GetClientRect(hwnd_, &client);
            pending_damage_.add(logical_rect(client));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return false;
        }
        const bool update_region_read = expose_whole || add_update_region_damage();
        PAINTSTRUCT paint_state{};
        HDC dc = BeginPaint(hwnd_, &paint_state);
        const std::chrono::steady_clock::time_point started =
            std::chrono::steady_clock::now();
        // Match the whole device pixels that the update region covers. A
        // narrower fractional clip can leave stripes from previous frames.
        if (!update_region_read) {
            pending_damage_.add(logical_rect(paint_state.rcPaint));
        }
        prepare_frame_alpha();
        static_cast<void>(raster_.synchronize_images((*model_).image_resources()));
        // Scroll copies move pixels the frame then presents whole, so the
        // frame's surface admits their clips too; the paint itself stays
        // clipped to the damage.
        const bool copies_pending = !pending_copies_.empty();
        DamageRegion frame_damage = pending_damage_;
        for (const ScrollCopy& copy : pending_copies_) {
            frame_damage.add(copy.clip);
        }
        stxlib::Optional<PaintReceipt> receipt{};
        const bool frame_begun = raster_.begin_frame(frame_damage);
        apply_scroll_copies(frame_begun);
        if (frame_begun) {
            render::SkiaRaster& painter = raster_.painter();
            if (copies_pending) {
                painter.save();
                painter.clip_damage(pending_damage_);
            }
            receipt = (*model_).paint(painter, pending_damage_.rectangles());
            if (copies_pending) {
                painter.restore();
            }
            raster_.end_frame();
        }
        // Present exactly the rectangles painted and the copies' clips: the
        // raster keeps the last frame everywhere else, and the window already
        // shows it there. With host scroll the window moves the copies'
        // pixels itself, and the shim copies only what the moves exposed.
        const bool host_scrolling = !present_scrolls_.empty();
        const std::span<const Rect> painted_rectangles = pending_damage_.rectangles();
        std::vector<RECT> present_rectangles;
        present_rectangles.reserve(painted_rectangles.size() + applied_copy_clips_.size() + 1U);
        if (expose_whole) {
            RECT client{};
            GetClientRect(hwnd_, &client);
            present_rectangles.push_back(client);
        } else {
            for (std::size_t index = 0; index < painted_rectangles.size(); ++index) {
                present_rectangles.push_back(device_rect(painted_rectangles[index]));
            }
            if (!host_scrolling) {
                for (const Rect clip : applied_copy_clips_) {
                    present_rectangles.push_back(device_rect(clip));
                }
            }
        }
        // The band's and the ring's changed areas join this present: copied
        // from the finished raster and composed over, painted not again.
        const bool band_joins = !band_owed_.empty();
        if (!expose_whole) {
            for (const Rect area : band_owed_.rectangles()) {
                present_rectangles.push_back(device_rect(area));
            }
        }
        // With no damage pending there is nothing to paint, and an exposure
        // still copies the raster as it stands.
        bool presented = receipt.present() || (expose_whole && pending_damage_.empty());
        const std::chrono::steady_clock::time_point copy_started =
            std::chrono::steady_clock::now();
        // BeginPaint's device context is clipped to the update region, which
        // need not hold a copy's clip: a frame that applied copies presents
        // through the window's own device context.
        // The same holds for the strips a host scroll exposed.
        const bool copied_clips = !applied_copy_clips_.empty() || band_joins;
        HDC present_dc = copied_clips ? GetDC(hwnd_) : dc;
        if (present_dc == nullptr) {
            presented = false;
        }
        presentation::PresentationShim* const presenter = host_scroll_presenter();
        // Through the shim, what it copied (the strips included) is counted
        // as it reaches the window.
        PresentedArea shim_copied;
        const bool through_shim = presented && presenter != nullptr;
        if (through_shim) {
            presented = present_through_shim(*presenter, present_dc, present_rectangles, shim_copied);
        } else {
            for (std::size_t index = 0; presented && index < present_rectangles.size(); ++index) {
                presented = raster_.present(present_dc, present_rectangles[index]);
            }
        }
        if (copied_clips && present_dc != nullptr) {
            ReleaseDC(hwnd_, present_dc);
        }
        if (presented) {
            applied_copy_clips_.clear();
            band_owed_.clear();
        } else {
            damage_unpresented_copies();
        }
        if (presented && expose_whole) {
            expose_whole_raster_ = false;
        }
        // The whole raster reached the window after a resize; a later
        // present keeps that true; a failed one ends it.
        if (presented && expose_whole) {
            raster_holds_frame_ = true;
        }
        if (!presented) {
            raster_holds_frame_ = false;
        }
        const std::uint64_t copy_nanoseconds = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - copy_started).count());
        EndPaint(hwnd_, &paint_state);
        const std::chrono::nanoseconds elapsed =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - started);
        PresentedArea copied;
        copied.copy_nanoseconds = copy_nanoseconds;
        if (through_shim) {
            copied.device_pixels = shim_copied.device_pixels;
            copied.rectangles = shim_copied.rectangles;
        } else {
            for (std::size_t index = 0; index < present_rectangles.size(); ++index) {
                const std::uint64_t pixels = device_pixels(present_rectangles[index]);
                copied.device_pixels += pixels;
                if (pixels != 0U) {
                    ++copied.rectangles;
                }
            }
        }
        if (presented && receipt.present() &&
            (*model_).notify_presented(*receipt.value(),
                                     static_cast<std::uint64_t>(elapsed.count()), copied)) {
            pending_damage_.clear();
            complete_frame_capture_if_due(paint_state.rcPaint);
        }
        present_invalidation_overlay();
        collect_damage();
        return presented;
#endif
    }

    Point client_point(LPARAM lparam) const noexcept {
        return {GET_X_LPARAM(lparam) / scale_, GET_Y_LPARAM(lparam) / scale_};
    }

    void pointer(UINT message, PointerAction action, WPARAM wparam, LPARAM lparam) {
        PointerEvent event;
        event.action = action;
        event.button = pointer_button(message, wparam);
        event.position = client_point(lparam);
        event.modifiers = modifiers();
        event.pointer_id = 1;
        event.click_count = message == WM_LBUTTONDBLCLK ||
            message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDBLCLK ? 2U : 1U;
        if (trace_win32_input()) {
            const Control::Ptr target = (*model_).hit_test(event.position);
            const std::string_view target_id = target ? (*target).stable_id().value() : std::string_view{"<none>"};
            const TracedStableId traced = traced_stable_id(target_id);
            if (traced.cut_from_bytes != 0) {
                // Nowhere to report a failed write to standard error.
                static_cast<void>(std::fprintf(stderr,
                                               "win32-input=pointer|message:%u|action:%u|x:%.2f|y:%.2f|target:%.*s|target_cut_from:%zu|"
                                               "active:%d|focus:%d|capture:%d\n",
                                               static_cast<unsigned>(message), static_cast<unsigned>(action),
                                               event.position.x, event.position.y,
                                               traced.printed_bytes, target_id.data(), traced.cut_from_bytes,
                                               GetActiveWindow() == hwnd_, GetFocus() == hwnd_, GetCapture() == hwnd_));
            } else {
                // Nowhere to report a failed write to standard error.
                static_cast<void>(std::fprintf(stderr,
                                               "win32-input=pointer|message:%u|action:%u|x:%.2f|y:%.2f|target:%.*s|active:%d|focus:%d|capture:%d\n",
                                               static_cast<unsigned>(message), static_cast<unsigned>(action),
                                               event.position.x, event.position.y,
                                               traced.printed_bytes, target_id.data(),
                                               GetActiveWindow() == hwnd_, GetFocus() == hwnd_, GetCapture() == hwnd_));
            }
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fflush(stderr));
        }
        dispatch(std::move(event));
        synchronize_capture();
        if (action == PointerAction::move) {
            track_hover();
        }
        if (!update_cursor(client_point(lparam))) {
            apply_system_cursor(CursorKind::arrow);
        }
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    // DirectManipulation's reports (Sink): the viewport's status arms the
    // update pump while a gesture runs; each status and transform becomes
    // the wheel and gesture events windows_manipulation_rules.hpp names, at
    // the pointer's position (on a touchpad, where the fingers work).
    void manipulation_status(windows_detail::ManipulationStatus status) override {
        // Ended inside an earlier report: nothing more reaches the window.
        if (manipulation_detach_owed_ || hwnd_ == nullptr) {
            return;
        }
        const bool running = status == windows_detail::ManipulationStatus::running ||
                             status == windows_detail::ManipulationStatus::inertia;
        if (running && !manipulation_timer_armed_) {
            manipulation_timer_armed_ = SetTimer(hwnd_, manipulation_timer, manipulation_timer_milliseconds, nullptr) != 0;
        } else if (!running && manipulation_timer_armed_) {
            KillTimer(hwnd_, manipulation_timer);
            manipulation_timer_armed_ = false;
        }
        const windows_detail::ManipulationReport report =
            windows_detail::manipulation_status(manipulation_tracker_, status, pointer_focal(), modifiers(), 0U);
        dispatch_manipulation(report);
    }

    void manipulation_transform(double scale, Point device_offset) override {
        if (manipulation_detach_owed_ || hwnd_ == nullptr) {
            return;
        }
        const windows_detail::ManipulationReport report = windows_detail::manipulation_transform(
            manipulation_tracker_, scale, device_offset, pointer_focal(), scale_, modifiers(), 0U);
        dispatch_manipulation(report);
    }

    // Runs inside DirectManipulation's callbacks, where its objects must not
    // be released: sync_manipulation and stop_manipulation wait for the
    // next turn outside them (state-machine audit B6). Counted, not a flag,
    // so a nested modal loop's report does not end the outer one's (an
    // exception here ends the process at the COM boundary, so the count
    // needs no unwinding beyond the scope).
    struct ManipulationReportScope final {
        explicit ManipulationReportScope(std::uint32_t& depth_in) noexcept : depth(depth_in) { ++depth; }
        ManipulationReportScope(const ManipulationReportScope&) = delete;
        ManipulationReportScope& operator=(const ManipulationReportScope&) = delete;
        ~ManipulationReportScope() { --depth; }
        std::uint32_t& depth;
    };
    void dispatch_manipulation(const windows_detail::ManipulationReport& report) {
        const ManipulationReportScope scope(manipulation_report_depth_);
        if (report.has_wheel) {
            static_cast<void>(dispatch(report.wheel));
        }
        if (report.has_gesture) {
            static_cast<void>(dispatch(report.gesture));
        }
        // A handler that ended the manipulation (closed its window) leaves
        // nothing to reset.
        if (report.reset_content && !manipulation_detach_owed_) {
            manipulation_.reset_content();
        }
        if ((report.has_wheel || report.has_gesture) && hwnd_ != nullptr) {
            collect_damage(gui_forms::detail::FrameTurn::input);
        }
    }

    // The pointer's position in logical client coordinates.
    Point pointer_focal() const {
        POINT point{};
        if (GetCursorPos(&point) == FALSE) {
            return Point{};
        }
        ScreenToClient(hwnd_, &point);
        return Point{point.x / scale_, point.y / scale_};
    }

    // Engages DirectManipulation while the window wants gestures (a control
    // with a gesture handler, or the window's opt-in) and the diagnosis
    // switch allows it; releases it when neither holds and no gesture runs.
    // After every dispatch (collect_damage), so a handler added or removed
    // takes effect at the next input.
    void sync_manipulation() {
        if (hwnd_ == nullptr || !model_ || manipulation_report_depth_ != 0U) {
            return;
        }
        // A stop asked inside a report is done now, outside it.
        if (manipulation_detach_owed_) {
            stop_manipulation();
        }
        const bool engaged = manipulation_.attached();
        const bool wanted = windows_detail::direct_manipulation_wanted(
            direct_manipulation_allowed(), (*model_).gesture_input_requested(), engaged,
            manipulation_tracker_.gesture.has_value());
        if (wanted && !engaged && !manipulation_refused_) {
            // Refused once (no DirectManipulation on this Windows), never
            // asked again for this window.
            manipulation_refused_ = !manipulation_.attach(hwnd_, *this);
        } else if (!wanted && engaged) {
            stop_manipulation();
        }
    }

    // GUI_FORMS_DIRECT_MANIPULATION, as the process started.
    static bool direct_manipulation_allowed() {
        static const bool allowed = read_direct_manipulation_allowed();
        return allowed;
    }

    static bool read_direct_manipulation_allowed() {
        const gui_forms::detail::StartVariable variable = gui_forms::detail::StartVariable::direct_manipulation;
        const std::string value(gui_forms::detail::start_value(variable));
        const bool allowed = windows_detail::direct_manipulation_allowed(
            gui_forms::detail::start_value_set(variable) ? value.c_str() : nullptr);
        return allowed;
    }

    // Ends the window's DirectManipulation before its HWND goes (WM_DESTROY).
    // Inside a report (a gesture handler closed its window: WM_DESTROY runs
    // within DirectManipulation's callback) the objects are not released
    // there: the detach is owed, done by the next sync_manipulation outside
    // the callbacks, or by the input's destructor once the HWND is gone.
    void stop_manipulation() noexcept {
        if (manipulation_timer_armed_) {
            KillTimer(hwnd_, manipulation_timer);
            manipulation_timer_armed_ = false;
        }
        manipulation_tracker_ = windows_detail::ManipulationTracker{};
        if (manipulation_report_depth_ != 0U) {
            manipulation_detach_owed_ = true;
            return;
        }
        manipulation_detach_owed_ = false;
        manipulation_.detach();
    }

    // WM_POINTERDOWN, UPDATE, UP and CAPTURECHANGED: a touch or pen contact
    // goes to the touch rules (touch_contact_rules.hpp) and the window
    // answers it itself, so DefWindowProc never promotes it to mouse
    // messages. Returns false for any other pointer (the mouse, a
    // touchpad), which DefWindowProc keeps handling as before.
    bool touch_pointer(UINT message, WPARAM wparam) {
        const UINT32 pointer_id = GET_POINTERID_WPARAM(wparam);
        POINTER_INFO info{};
        const bool known = GetPointerInfo(pointer_id, &info) != FALSE;
        touch_detail::TouchContactSample sample{};
        sample.pointer_id = static_cast<std::uint32_t>(pointer_id);
        sample.timestamp_nanoseconds = now_nanoseconds();
        if (known) {
            if (info.pointerType == PT_TOUCH) {
                sample.kind = touch_detail::TouchContactKind::touch;
            } else if (info.pointerType == PT_PEN) {
                sample.kind = touch_detail::TouchContactKind::pen;
            } else {
                return false;
            }
            const POINTER_FLAGS flags = info.pointerFlags;
            sample.in_contact = (flags & POINTER_FLAG_INCONTACT) != 0U;
            sample.barrel = sample.kind == touch_detail::TouchContactKind::pen &&
                            (flags & POINTER_FLAG_SECONDBUTTON) != 0U;
            sample.canceled = (flags & POINTER_FLAG_CANCELED) != 0U;
            POINT point = info.ptPixelLocation;
            ScreenToClient(hwnd_, &point);
            sample.position = Point{point.x / scale_, point.y / scale_};
        } else if (message != WM_POINTERCAPTURECHANGED || !touch_contact_tracked(sample.pointer_id)) {
            // A pointer Windows no longer describes: only a lost capture
            // of a contact the rules track is still theirs (it ends where
            // the contact last was).
            return false;
        }
        touch_detail::TouchSampleAction action = touch_detail::TouchSampleAction::update;
        switch (message) {
        case WM_POINTERDOWN: action = touch_detail::TouchSampleAction::down; break;
        case WM_POINTERUP: action = touch_detail::TouchSampleAction::up; break;
        case WM_POINTERCAPTURECHANGED: action = touch_detail::TouchSampleAction::capture_lost; break;
        default: action = touch_detail::TouchSampleAction::update; break;
        }
        if (trace_win32_input()) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr,
                                           "win32-input=touch|message:%u|pointer:%u|type:%u|flags:0x%08x|x:%.2f|y:%.2f\n",
                                           static_cast<unsigned>(message), static_cast<unsigned>(pointer_id),
                                           known ? static_cast<unsigned>(info.pointerType) : 0U,
                                           known ? static_cast<unsigned>(info.pointerFlags) : 0U,
                                           sample.position.x, sample.position.y));
            static_cast<void>(std::fflush(stderr));
        }
        if (action == touch_detail::TouchSampleAction::down && !passive_popup_ && !splash_) {
            SetFocus(hwnd_);
        }
        touch_input_taken_ = true;
        // A first contact's touch-action, settled once by the window as it
        // goes down (SurfaceRoot::settle_touch_action); the rules read it
        // for the rest of the contact.
        if (touch_detail::touch_contact_settles(touch_tracker_, action, sample)) {
            sample.touch_action = (*model_).settle_touch_action(sample.position);
        }
        const touch_detail::TouchReport report =
            touch_detail::touch_sample(touch_tracker_, touch_settings(), action, sample, modifiers());
        dispatch_touch(report);
        return true;
    }

    bool touch_contact_tracked(std::uint32_t pointer_id) const noexcept {
        for (const touch_detail::TouchContact& contact : touch_tracker_.contacts) {
            if (contact.active && contact.pointer_id == pointer_id) {
                return true;
            }
        }
        return false;
    }

    // The system's measures for the touch rules, read at each contact
    // report so a settings change applies at once: the slop and double-tap
    // distance from the mouse drag and double-click rectangles (scaled by
    // touch_distance_factor) and the double-click time, each at least the
    // rules' touch measure (a fingertip, not a mouse; owner, 2026-12-13:
    // loosen the double tap), the rules' hold time (no
    // SystemParametersInfo value reports one; near Windows' own
    // press-and-hold right click), and whether the window asks for gestures
    // (a pinch is then a magnify gesture).
    touch_detail::TouchSettings touch_settings() const {
        touch_detail::TouchSettings settings{};
        settings.hold_nanoseconds = touch_detail::touch_hold_nanoseconds;
        const int drag = std::max(GetSystemMetrics(SM_CXDRAG), GetSystemMetrics(SM_CYDRAG));
        const int double_click = std::max(GetSystemMetrics(SM_CXDOUBLECLK), GetSystemMetrics(SM_CYDOUBLECLK));
        const double drag_slop = static_cast<double>(drag) * touch_distance_factor / scale_;
        const double double_click_distance = static_cast<double>(double_click) * touch_distance_factor / scale_;
        const std::uint64_t double_click_time = static_cast<std::uint64_t>(GetDoubleClickTime()) * 1'000'000U;
        settings.slop = std::max(touch_detail::touch_tap_slop, drag_slop);
        settings.double_tap_distance = std::max(touch_detail::touch_double_tap_distance, double_click_distance);
        settings.double_tap_nanoseconds = std::max(touch_detail::touch_double_tap_nanoseconds, double_click_time);
        settings.gestures_requested = (*model_).gesture_input_requested();
        return settings;
    }

    // Dispatches what the touch rules decided, in their order (pointer
    // events, the gesture, the hold ring, the context request), then sets
    // the hold wake as they asked.
    void dispatch_touch(const touch_detail::TouchReport& report) {
        for (std::size_t index = 0; index < report.pointer_count; ++index) {
            static_cast<void>(dispatch(report.pointers[index]));
        }
        if (report.has_gesture) {
            static_cast<void>(dispatch(report.gesture));
        }
        if (model_) {
            touch_detail::dispatch_touch_hold_ring(*model_, report);
        }
        if (report.has_context) {
            HostContextRequestEvent request{};
            request.origin = ContextRequestOrigin::pointer;
            request.position = report.context_position;
            static_cast<void>(dispatch(request));
        }
        if (report.cancel_hold) {
            KillTimer(hwnd_, touch_hold_timer);
        }
        if (report.arm_hold) {
            arm_touch_hold(report.hold_deadline_nanoseconds);
        }
        synchronize_capture();
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    // A wake at the hold deadline, measured on the input clock: SetTimer
    // for the time left (WM_TIMER may come early or late; the rules compare
    // the deadline with the clock when it comes).
    void arm_touch_hold(std::uint64_t deadline_nanoseconds) {
        const std::uint64_t now = now_nanoseconds();
        const std::uint64_t left = deadline_nanoseconds > now ? deadline_nanoseconds - now : 0U;
        std::uint64_t milliseconds = (left + 999'999U) / 1'000'000U;
        if (milliseconds < USER_TIMER_MINIMUM) {
            milliseconds = USER_TIMER_MINIMUM;
        }
        static_cast<void>(SetTimer(hwnd_, touch_hold_timer, static_cast<UINT>(milliseconds), nullptr));
    }

    void touch_hold_wake() {
        KillTimer(hwnd_, touch_hold_timer);
        const touch_detail::TouchReport report = touch_detail::touch_hold_elapsed(touch_tracker_, now_nanoseconds());
        dispatch_touch(report);
    }

    // A mouse message Windows promoted from a touch or pen contact after
    // the window took that input itself: a duplicate, dropped.
    bool promoted_mouse_message() const noexcept {
        return touch_input_taken_ && promoted_from_pointer(GetMessageExtraInfo());
    }

    // Ends the window's touch input before its HWND goes (WM_DESTROY).
    void stop_touch() noexcept {
        KillTimer(hwnd_, touch_hold_timer);
        touch_tracker_ = touch_detail::TouchTracker{};
    }

    // WM_MOUSEWHEEL (vertical) or WM_MOUSEHWHEEL (horizontal: a tilt wheel,
    // a precision touchpad's sideways pan). Both carry WHEEL_DELTA per
    // notch, or a fraction of one from a smooth device, as lines. A
    // positive vertical delta scrolls up and a positive horizontal one
    // right; the portable horizontal delta is positive to scroll left (as
    // the other hosts report it), so the horizontal sign is flipped.
    void wheel(WPARAM wparam, LPARAM lparam, bool horizontal) {
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ScreenToClient(hwnd_, &point);
        PointerEvent event;
        event.action = PointerAction::wheel;
        event.position = {point.x / scale_, point.y / scale_};
        const double lines = GET_WHEEL_DELTA_WPARAM(wparam) / static_cast<double>(WHEEL_DELTA);
        event.wheel_delta = horizontal ? Point{-lines, 0.0} : Point{0.0, lines};
        event.modifiers = modifiers();
        event.pointer_id = 1;
        dispatch(std::move(event));
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    // A guest's unhandled key goes back to the embedder (guest_surface.hpp,
    // "Keyboard and focus"): sent to the parent window as the key message it
    // was, so that the parent's own handling (its shortcuts, its dialog
    // navigation, Tab out of the guest) runs as if it held the focus. A
    // window that is not a guest keeps every key.
    void forward_key_to_embedder(const UINT message, const WPARAM wparam, const LPARAM lparam) noexcept {
        if (!guest_ || hwnd_ == nullptr) {
            return;
        }
        const HWND parent = GetParent(hwnd_);
        if (parent == nullptr) {
            return;
        }
        // Notify, not Send: a parent on this thread still handles the key at
        // once, and one on another thread is not waited for.
        static_cast<void>(SendNotifyMessageW(parent, message, wparam, lparam));
    }

    // Whether DefWindowProc should see a key the window left unhandled, so
    // that it raises WM_CONTEXTMENU as Windows does: Shift+F10 and the Menu
    // key (VK_APPS). Every other key stays the window's alone.
    static bool context_key(UINT message, WPARAM wparam) noexcept {
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool shift_f10 = wparam == VK_F10 && shift && (message == WM_SYSKEYDOWN || message == WM_KEYDOWN);
        const bool menu_key = wparam == VK_APPS;
        return shift_f10 || menu_key;
    }

    // WM_CONTEXTMENU: a pointer request at its screen position, or a
    // keyboard one (Shift+F10, the Menu key), which Windows marks with the
    // position (-1, -1).
    void context_request(LPARAM lparam) {
        HostContextRequestEvent request{};
        const int x = GET_X_LPARAM(lparam);
        const int y = GET_Y_LPARAM(lparam);
        if (x == -1 && y == -1) {
            request.origin = ContextRequestOrigin::keyboard;
        } else {
            POINT point{x, y};
            ScreenToClient(hwnd_, &point);
            request.origin = ContextRequestOrigin::pointer;
            request.position = {point.x / scale_, point.y / scale_};
        }
        dispatch(request);
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    // WM_MOUSEHOVER: Windows measured the rest (SPI_GETMOUSEHOVERTIME within
    // the hover rectangle); the window raises MouseHover on the hovered
    // control. Tracking ends with it and is armed again when the pointer
    // reaches another control (track_hover).
    void hover(LPARAM lparam) {
        hover_tracked_ = {};
        dispatch(HostHoverEvent{client_point(lparam)});
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    // Arms TrackMouseEvent's hover report for the control under the pointer
    // once per control: each control raises MouseHover once per entry.
    void track_hover() {
        const Control::Ptr hovered = (*model_).hovered_control();
        const RuntimeId current = hovered ? (*hovered).runtime_id() : RuntimeId{};
        if (current == hover_tracked_ || current == RuntimeId{}) {
            return;
        }
        TRACKMOUSEEVENT track{};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_HOVER | TME_LEAVE;
        track.hwndTrack = hwnd_;
        track.dwHoverTime = HOVER_DEFAULT;
        if (TrackMouseEvent(&track) != FALSE) {
            hover_tracked_ = current;
        }
    }

    bool key(KeyAction action, WPARAM wparam, LPARAM lparam) {
        KeyEvent event;
        event.action = action;
        event.physical_key = detail::physical_key_from_key_message(wparam, lparam);
        event.scan_code = detail::scan_code_from_key_message(lparam);
        event.modifiers = modifiers();
        event.repeat = action == KeyAction::down && (lparam & (1LL << 30)) != 0;
        const HostDispatchResult result = dispatch(std::move(event));
        collect_damage(gui_forms::detail::FrameTurn::input);
        return result.handled;
    }

    // Places the input method's composition window at the caret and keeps
    // its candidate window off the caret line, in device pixels of the
    // client area: SurfaceRoot::text_input_caret, the box a host gives its
    // input method. Nothing happens without an eligible focused control or
    // without an input context on this window; a refused placement leaves
    // the input method's own default.
    void place_input_method_windows() {
        const stxlib::Optional<Rect> caret = (*model_).text_input_caret();
        if (caret.absent()) {
            return;
        }
        const HIMC context = ImmGetContext(hwnd_);
        if (context == nullptr) {
            return;
        }
        const RECT device = device_rect(*caret.value());
        COMPOSITIONFORM composition{};
        composition.dwStyle = CFS_POINT;
        composition.ptCurrentPos = POINT{device.left, device.top};
        static_cast<void>(ImmSetCompositionWindow(context, &composition));
        CANDIDATEFORM candidate{};
        candidate.dwIndex = 0;
        candidate.dwStyle = CFS_EXCLUDE;
        candidate.ptCurrentPos = POINT{device.left, device.bottom};
        candidate.rcArea = device;
        static_cast<void>(ImmSetCandidateWindow(context, &candidate));
        static_cast<void>(ImmReleaseContext(hwnd_, context));
    }

    // Reads the strings WM_IME_COMPOSITION announces in `flags` (GCS_RESULTSTR,
    // GCS_COMPSTR) from the window's input context and passes them on.
    void ime_composition(LPARAM flags) {
        const HIMC context = ImmGetContext(hwnd_);
        if (context == nullptr) {
            return;
        }
        std::wstring result;
        std::wstring composition;
        const bool has_result = (flags & GCS_RESULTSTR) != 0 && read_ime_string(context, GCS_RESULTSTR, result);
        const bool has_composition =
            (flags & GCS_COMPSTR) != 0 && read_ime_string(context, GCS_COMPSTR, composition);
        static_cast<void>(ImmReleaseContext(hwnd_, context));
        ime_strings(has_result, result, has_composition, composition);
    }

    // One input context string into `text`; false when it cannot be read.
    // The byte count IMM reports is checked against the string's limit
    // before the buffer is sized.
    static bool read_ime_string(HIMC context, DWORD which, std::wstring& text) {
        const LONG bytes = ImmGetCompositionStringW(context, which, nullptr, 0U);
        if (bytes < 0) {
            return false;
        }
        const std::size_t units = static_cast<std::size_t>(bytes) / sizeof(wchar_t);
        if (units > maximum_ime_units) {
            return false;
        }
        text.assign(units, L'\0');
        if (units == 0U) {
            return true;
        }
        const LONG copied = ImmGetCompositionStringW(context, which, text.data(), static_cast<DWORD>(bytes));
        if (copied != bytes) {
            return false;
        }
        return true;
    }

    // The input method's strings as text input (audit N61): a result is
    // committed input, which replaces the composition's marked text; a
    // composition string, sent after the result as WM_IME_COMPOSITION
    // orders them, is the new marked text, and an empty one cancels an open
    // composition. A string that is not valid UTF-16 is dropped.
    void ime_strings(bool has_result, std::wstring_view result, bool has_composition,
                     std::wstring_view composition) {
        bool changed = false;
        if (has_result && !result.empty()) {
            TextInputEvent committed{};
            committed.text_utf8 = utf8_from_wide(result);
            if (!committed.text_utf8.empty()) {
                static_cast<void>(dispatch(std::move(committed)));
                changed = true;
            }
            ime_composing_ = false;
        }
        if (has_composition) {
            const bool open = !composition.empty();
            if (open || ime_composing_) {
                TextInputEvent composing{};
                composing.composing = true;
                composing.text_utf8 = utf8_from_wide(composition);
                if (!open || !composing.text_utf8.empty()) {
                    static_cast<void>(dispatch(std::move(composing)));
                    changed = true;
                    ime_composing_ = open;
                }
            }
        }
        if (changed) {
            collect_damage(gui_forms::detail::FrameTurn::input);
        }
    }

    void character(wchar_t character) {
        // Key events own editing commands. TranslateMessage also emits these
        // WM_CHAR values; forwarding them would insert a second newline/tab or
        // a literal control byte after the command has already been handled.
        if (character < 0x20 || character == 0x7F) {
            pending_high_surrogate_ = 0;
            return;
        }
        if (character >= 0xD800 && character <= 0xDBFF) {
            pending_high_surrogate_ = character;
            return;
        }
        std::wstring text;
        if (pending_high_surrogate_ != 0) {
            if (character >= 0xDC00 && character <= 0xDFFF) {
                text.push_back(pending_high_surrogate_);
            }
            pending_high_surrogate_ = 0;
        }
        text.push_back(character);
        TextInputEvent event;
        event.text_utf8 = utf8_from_wide(text);
        if (!event.text_utf8.empty()) {
            dispatch(std::move(event));
        }
        collect_damage(gui_forms::detail::FrameTurn::input);
    }

    void synchronize_capture() {
        const bool requested = (*model_).captured_control() != nullptr;
        if (requested && GetCapture() != hwnd_) {
            SetCapture(hwnd_);
        }
        if (!requested && GetCapture() == hwnd_) {
            ReleaseCapture();
        }
    }

    bool update_cursor(Point position) {
        const bool hidden = services_.maintain_hidden_cursor();
        if (hidden) { return true; }
        // The automation's X cursor over every control while a model holds
        // control (SurfaceRoot::model_cursor).
        CursorImagesPtr model_images{};
        CursorKind model_fallback = CursorKind::arrow;
        if ((*model_).model_cursor(model_images, model_fallback)) {
            return services_.set_custom_cursor(model_images, scale_, model_fallback).accepted();
        }
        const Control::Ptr captured = (*model_).captured_control();
        const Control::Ptr target = captured ? captured : (*model_).hit_test(position);
        const CursorKind cursor = target ? (*target).effective_cursor() : CursorKind::arrow;
        // The class cursor is authoritative for the ordinary pointer. Let
        // DefWindowProc complete WM_SETCURSOR for that case instead of writing
        // process-global cursor state again from every WM_MOUSEMOVE turn.
        const CursorImagesPtr images = target ? (*target).effective_cursor_images() : CursorImagesPtr{};
        if (cursor == CursorKind::arrow && !images) {
            return false;
        }
        return services_.set_custom_cursor(images, scale_, cursor).accepted();
    }

    void minimum_size(MINMAXINFO* info) const {
        if (info == nullptr) {
            return;
        }
        const Size minimum = minimum_size();
        RECT rect{0, 0,
                  static_cast<LONG>(std::ceil(minimum.width * scale_)),
                  static_cast<LONG>(std::ceil(minimum.height * scale_))};
        adjust_client_frame(rect, static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE)),
            static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE)), scale_);
        // A side of 0 sets no minimum there: the system's own minimum
        // tracking size, already in `info`, stays (Windows Forms' empty
        // MinimumSize).
        if (minimum.width > 0.0) {
            (*info).ptMinTrackSize.x = rect.right - rect.left;
        }
        if (minimum.height > 0.0) {
            (*info).ptMinTrackSize.y = rect.bottom - rect.top;
        }
    }

    // A close request: the user's (WM_CLOSE) or the program's
    // (program_close_message). An allowed one hides a hide-on-close window,
    // else destroys it, and WM_DESTROY reports reason as the closed event's.
    LRESULT close(const HostCloseReason reason) {
        HostCloseRequest request{reason, false, options_.hide_on_close};
        if (options_.close_request) {
            options_.close_request(request);
        }
        request.hide_on_accept = options_.hide_on_close;
        // WM_CLOSE closes the window when allowed: a request, never a query.
        request.query_only = false;
        // A closing handler may destroy this very window (destroy_for_
        // application, inside the request): WM_DESTROY then ran the whole
        // close, and the phase it left (closed, then shutdown) is final; a
        // close that wrote `closing` over it left the slot never reclaimed
        // (audit 2026-12-20 L04-003).
        if (closed() || hwnd_ == nullptr) {
            return 0;
        }
        const HostDispatchResult result = dispatch(request);
        if (closed() || hwnd_ == nullptr) {
            return 0;
        }
        if (result.accepted() && result.close_allowed) {
            if (options_.hide_on_close) {
                hide_window();
                hidden_on_close_to_run();
                return 0;
            }
            destroy_reason_ = reason;
            native_phase_ = NativePhase::closing;
            DestroyWindow(hwnd_);
        }
        return 0;
    }

    // WM_QUERYENDSESSION: the user is logging off or the system is shutting
    // down or restarting. Ask the window's closing handler with
    // HostCloseReason::session_end; TRUE lets the session end, FALSE asks
    // Windows to hold it (Windows may still end it). An allowed request
    // leaves the window attached and visible, since WM_ENDSESSION may yet
    // report that the session's end was called off.
    LRESULT query_end_session() {
        if (closed() || native_phase_ == NativePhase::closing) {
            return TRUE;
        }
        HostCloseRequest request{HostCloseReason::session_end, false, false};
        if (options_.close_request) {
            options_.close_request(request);
        }
        request.hide_on_accept = false;
        const HostDispatchResult result = dispatch(request);
        if (result.accepted() && !result.close_allowed) {
            return FALSE;
        }
        return TRUE;
    }

    // WM_ENDSESSION: ending is TRUE when the session ends after this message
    // returns (the process may be terminated without further messages), so
    // the window closes now and WM_DESTROY reports HostCloseReason::
    // session_end. FALSE means the session's end was called off; the window
    // stays as it was.
    LRESULT end_session(bool ending) {
        if (!ending || closed() || native_phase_ == NativePhase::closing) {
            return 0;
        }
        destroy_reason_ = HostCloseReason::session_end;
        native_phase_ = NativePhase::closing;
        DestroyWindow(hwnd_);
        return 0;
    }

    // The native window's phases, in order; closed and shutdown are the
    // window's end (WM_DESTROY published its close), so no separate closed
    // flag stands beside the phase.
    enum class NativePhase : std::uint8_t {
        creating,
        bound,
        attached,
        ready,
        visible,
        closing,
        closed,
        shutdown,
    };
    [[nodiscard]] bool closed() const noexcept {
        const bool ended = native_phase_ == NativePhase::closed || native_phase_ == NativePhase::shutdown;
        return ended;
    }

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Drops from other programs reach the session through this window
    // (windows_drag_drop.hpp); the registration that calls it is declared
    // after it and revoked first.
    class ExternalDragSink final : public gui_forms::host::detail::WindowsDragDispatch {
    public:
        explicit ExternalDragSink(WindowsHostState& host) noexcept : host_(&host) {}
        DragEffect dispatch_external_drag(DragEvent event, POINT client) override {
            const DragEffect accepted = (*host_).external_drag(std::move(event), client);
            return accepted;
        }

    private:
        WindowsHostState* host_;
    };

    // One drag event from the drop target: refused outside the window's
    // input phases; a drop counts only when the window handled it.
    DragEffect external_drag(DragEvent event, POINT client) {
        const bool receiving = native_phase_ == NativePhase::attached || native_phase_ == NativePhase::ready ||
                               native_phase_ == NativePhase::visible;
        if (!receiving) {
            if (gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::drop)) {
                // Nowhere to report a failed write to standard error.
                static_cast<void>(std::fprintf(stderr, "gui_forms drop:   refused outside the input phases (phase=%d)\n",
                                               static_cast<int>(native_phase_)));
                static_cast<void>(std::fflush(stderr));
            }
            return DragEffect::none;
        }
        const DragAction action = event.action;
        // Window device pixels to logical units, at the boundary.
        event.position = {static_cast<double>(client.x) / scale_, static_cast<double>(client.y) / scale_};
        const HostDispatchResult result = dispatch(std::move(event));
        collect_damage();
        if (gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::drop)) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr,
                                           "gui_forms drop:   session result %s handled=%d deferred=%d effect=0x%x phase=%d\n",
                                           host_dispatch_error_name(result.error), result.handled ? 1 : 0,
                                           result.input_deferred ? 1 : 0, static_cast<unsigned>(result.drag_effect),
                                           static_cast<int>(native_phase_)));
            static_cast<void>(std::fflush(stderr));
        }
        if (!result.accepted() || (action == DragAction::drop && !result.handled)) {
            return DragEffect::none;
        }
        return result.drag_effect;
    }

#endif
    WindowsAccessibility accessibility_;
    // The touchpad's DirectManipulation (engaged by sync_manipulation while
    // the window wants gestures, released at WM_DESTROY), its gesture in
    // progress, whether its pump runs, and whether attaching it failed.
    windows_detail::DirectManipulationInput manipulation_;
    windows_detail::ManipulationTracker manipulation_tracker_{};
    bool manipulation_timer_armed_{};
    // assistive_timer runs (arm_assistive_check).
    bool assistive_timer_armed_{};
    bool manipulation_refused_{};
    // DirectManipulation reports under way on this thread (nested modal
    // loops nest them), and a detach asked for inside one.
    std::uint32_t manipulation_report_depth_{};
    bool manipulation_detach_owed_{};
    // Touch and pen contacts in progress (touch_pointer), and whether the
    // window has taken any: from then on a mouse message promoted from
    // touch or pen is a duplicate.
    touch_detail::TouchTracker touch_tracker_{};
    bool touch_input_taken_{};
    std::unique_ptr<Window> model_;
    WindowsHostOptions options_;
    WindowsHostServices services_;
    HostSession session_;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    ExternalDragSink drop_sink_{*this};
    gui_forms::host::detail::WindowsDropRegistration drop_registration_;
#endif
    HWND hwnd_{};
    // GUI.Forms' full screen holds restore_style_ and restore_placement_
    // (toggle_full_screen); the window's state is the OS's.
    bool holds_full_screen_restore_{};
    // Whether the caption was last drawn dark (follow_caption_scheme); a
    // new window's caption is light.
    bool caption_dark_{};
    LONG_PTR restore_style_{};
    WINDOWPLACEMENT restore_placement_{};
    WindowsRaster raster_;
    DamageRegion pending_damage_;
    // Scroll copies taken from the model and not yet applied to the raster,
    // in order (take_scroll_copies); scratch for the take; the clips the
    // current frame applied, presented whole by it or damaged again.
    std::vector<ScrollCopy> pending_copies_;
    std::vector<ScrollCopy> taken_copies_;
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    std::vector<Rect> applied_copy_clips_;
    std::uint64_t scroll_copies_applied_{};
    std::uint64_t scroll_copies_refused_{};
    // Host scroll (host_scroll_presenter): the policy, read once for the
    // window; the copy path, borrowing raster_ (declared above), and the
    // shim borrowing the copy path (declared before it, so destroyed
    // after it); the current frame's copies in device pixels (empty when
    // the frame does not host-scroll); and the present's reused rectangle
    // lists.
    bool host_scroll_policy_read_{};
    bool host_scroll_policy_{};
    std::unique_ptr<WindowsCopyPath> copy_path_;
    std::unique_ptr<presentation::PresentationShim> presenter_;
    std::vector<presentation::PresentScroll> present_scrolls_;
    std::vector<presentation::PresentRect> present_device_rects_;
    std::vector<RECT> present_native_rects_;
#endif
    // The frame sequence's per-tick storage, reused across ticks: each
    // surface's frame, the frame each presentation draws from, and the device
    // pixels and rectangles composed per frame.
    std::vector<LiveSurfaceFrame> live_frames_;
    std::vector<std::size_t> live_frame_sources_;
    std::vector<std::uint64_t> composed_live_pixels_;
    std::vector<std::uint64_t> composed_live_rectangles_;
    // A taken presentation region that was never presented: the next tick
    // copies whole clips.
    bool live_region_lost_{};
    // The invalidation overlay's present-time storage, reused: the scratch
    // frame it composites in (allocated on its first use), the areas it
    // draws on now, those it drew on last, and both together.
    std::vector<std::byte> overlay_scratch_;
    // The device areas the outer band changed in, presented again
    // (present_band_presentation), reused.
    std::vector<RECT> band_rects_;
    // The band's and the ring's changed areas (logical) waiting for the
    // paint owed when they were taken (present_band_presentation).
    DamageRegion band_owed_;
    std::vector<DevicePixelRect> overlay_regions_;
    std::vector<DevicePixelRect> overlay_drawn_;
    std::vector<DevicePixelRect> overlay_present_;
    bool overlay_timer_armed_{};
    // The last compositor state report's generation; 0 before the first.
    CompositorGeneration compositor_generation_{};
#if defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    bool recovery_expose_pending_{};
#endif
    double scale_{1.0};
    // The scale the model's session last took (report_scale).
    double reported_scale_{1.0};
    bool geometry_retry_posted_{};
    std::uint64_t next_sequence_{1};
    // The double-click interval last reported; 0 before the first report.
    std::optional<HostInputSettingsEvent> reported_input_settings_{};
    // The control TrackMouseEvent's hover report is armed for (zero for
    // none): each control raises MouseHover once per entry.
    RuntimeId hover_tracked_{};
    wchar_t pending_high_surrogate_{};
    bool render_dispatch_pending_{};
    bool presentation_pending_{};
    HANDLE live_frame_clock_{};
    // The threadpool wait on live_frame_clock_ during the native size/move
    // loop (start_modal_live_clock); made on first use, closed with the host.
    PTP_WAIT modal_live_clock_{};
    // A WM_SIZE inside the size/move loop not yet laid out (WM_SIZE).
    bool resize_pending_{};
    // The last native window state the session accepted
    // (report_window_state); none before the first.
    std::optional<NativeWindowState> reported_window_state_{};
    // Whether the next present copies the whole raster: set by every
    // resize, whose pixels Windows may have left out of step with the
    // raster; cleared when such a present succeeds (paint,
    // present_live_frame_sequence).
    bool expose_whole_raster_{};
    // Default build: the raster holds the frame the window shows, whole
    // (presented whole after a resize, kept by every present since). A
    // WM_PAINT with nothing owed then copies from it.
    bool raster_holds_frame_{};
    // The first show (show_with), one machine: not shown yet; shown and its
    // first WM_PAINT not run (the frame painted before the show staged in
    // the raster for that paint to copy, and the window cloaked until it
    // runs; paint_before_show, copy_first_frame); done. Staged and cloaked
    // exist only while the first paint is awaited, so neither can outlive
    // it (a stale copy after a hide, a cloak without a show).
    struct FirstShowNotShown final {};
    struct FirstShowAwaitingPaint final {
        bool frame_staged{};
        bool cloaked{};
    };
    struct FirstShowDone final {};
    std::variant<FirstShowNotShown, FirstShowAwaitingPaint, FirstShowDone> first_show_{};
    // The start-up work that waits for the first frame (finish_start_up):
    // still to do, posted (post_start_up), done.
    enum class StartUpStep : std::uint8_t { pending, posted, done };
    StartUpStep start_up_{StartUpStep::pending};
    bool live_clock_armed_{};
    // The live clock's armed deadline in QueryPerformanceCounter ticks (0
    // when it is not armed), the counter's frequency, and the compositor's
    // timing query (null without dwmapi).
    LONGLONG live_clock_deadline_{};
    LONGLONG qpc_frequency_{};
    // The phase the clock was last armed to (live_display_timing): the
    // vertical blank and refresh period in counter ticks, and their source.
    LONGLONG live_timing_vblank_{};
    LONGLONG live_timing_period_{};
    LiveTimingSource live_timing_source_{LiveTimingSource::none};
    // The vertical blanks of a monitor DWM does not time
    // (report_display_timing): the run's clock, shared by its windows
    // (use_vblank_clock), else this window's own, started at initialize.
    // The run's clock is borrowed and outlives every window of the run;
    // this window is forgotten by it, and its own stopped, first in the
    // destructor.
    windows_detail::WindowsVBlankClock own_vblank_clock_;
    windows_detail::WindowsVBlankClock* vblank_clock_{&own_vblank_clock_};
    DwmCompositionTimingFunction dwm_composition_timing_{};
    bool live_frame_due_{};
    // An inline composition is open in the model (audit N61): the last
    // composing input had text.
    bool ime_composing_{};
    // The longest input method string read, in UTF-16 units.
    static constexpr std::size_t maximum_ime_units = 4096U;
    // The live clock rests (enter_live_idle) until a publication or new
    // retained damage (leave_live_idle); counted for the idle proof.
    bool live_idle_{};
    std::uint64_t live_idle_entries_{};
    // The high-resolution clock for near scheduled wakes (audit N63).
    HANDLE scheduler_clock_{};
    bool scheduler_clock_armed_{};
    std::uint64_t scheduler_clock_signals_{};
    // Schedule wake seam posts accepted by the queue, and their messages
    // handled; counted for the schedule wake proof.
    std::uint64_t schedule_wakes_posted_{};
    bool schedule_wake_failed_{};
    std::uint64_t schedule_wakes_handled_{};
    std::uint64_t live_clock_signals_{};
    std::uint64_t live_presentation_drains_{};
    std::uint64_t live_updates_sampled_{};
    // Frame-sequence ticks whose retained damage went out with the live frames,
    // and ticks that left it for a later WM_PAINT (stage DP).
    std::uint64_t live_sequence_retained_presented_{};
    std::uint64_t live_sequence_retained_deferred_{};
    std::uint64_t live_updates_presented_{};
    std::uint64_t live_updates_failed_{};
    std::uint64_t live_present_duration_nanoseconds_{};
    std::uint64_t live_worst_present_duration_nanoseconds_{};
    bool in_size_move_{};
    // A guest's window (windows_guest.inc): a WS_CHILD of another program's
    // window, whose message loop is that program's. Set before the native
    // window is created.
    bool guest_{};
    // A paint or live presentation is running (host::DrawReentryGuard).
    bool drawing_{};
    std::shared_ptr<TitleCallbackState> title_state_{gui_forms::detail::make_library_shared<TitleCallbackState>()};
    std::shared_ptr<PostCallbackState> post_state_{gui_forms::detail::make_library_shared<PostCallbackState>()};
    std::shared_ptr<ClientSizeCallbackState> size_state_{gui_forms::detail::make_library_shared<ClientSizeCallbackState>()};
    bool frame_capture_completed_{};
    bool frame_capture_saved_{};
    NativePhase native_phase_{NativePhase::creating};
    // The application run this window belongs to (observing; the run owns
    // this state) and the window's identity in it. Null for run_windows.
    WindowsApplicationRun* run_{};
    HostWindowId window_id_{};
    // mark_passive_popup: never activated by a click.
    bool passive_popup_{};
    // The client origin on the screen at the last WM_MOVE, for
    // report_moved_to_model.
    std::optional<POINT> last_client_origin_{};
    // mark_splash: transparent to the pointer.
    bool splash_{};
    // The reason WM_DESTROY reports: user for every native close, application
    // when the run destroys the window (HostWindowing::destroy_window),
    // session_end when WM_ENDSESSION closes it.
    HostCloseReason destroy_reason_{HostCloseReason::user};
};

HostServiceStatus RequestClientSize::operator()(const Size client_size) const {
    const std::shared_ptr<ClientSizeCallbackState> state = owner.lock();
    if (!state) {
        return {HostServiceError::after_shutdown};
    }
    if ((*state).thread != GetCurrentThreadId()) {
        return {HostServiceError::wrong_thread};
    }
    if ((*state).host == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    if (!std::isfinite(client_size.width) || !std::isfinite(client_size.height) ||
        client_size.width < 1.0 || client_size.height < 1.0 ||
        client_size.width > 32768.0 || client_size.height > 32768.0) {
        return {HostServiceError::invalid_argument};
    }
    try {
        const HostServiceStatus result = (*(*state).host).request_client_size(client_size);
        return result;
    } catch (...) { return {HostServiceError::backend_failure}; }
}

// One window message, delivered to the window's host state (bound at
// WM_NCCREATE). Runs inside the fail-fast boundary (window_procedure).
LRESULT deliver_window_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    WindowsHostState* state = reinterpret_cast<WindowsHostState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const CREATESTRUCTW* create =
            reinterpret_cast<const CREATESTRUCTW*>(lparam);
        state = static_cast<WindowsHostState*>((*create).lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        (*state).bind_window(window);
    }
    if (state != nullptr) {
        return (*state).message(message, wparam, lparam);
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    const LRESULT result = gui_forms::detail::call_failing_fast("windows.window_procedure", &deliver_window_message,
                                                                window, message, wparam, lparam);
    return result;
}

#include "windows_application_run.inc"

#if defined(GUI_FORMS_GUEST_BUILD)
// The guest's native host (gui_forms/guest/guest_surface.hpp).
#include "windows_guest.inc"
#endif

#if defined(GUI_FORMS_DIB_LIFECYCLE_TEST)
#include "windows_dib_lifecycle_fixture.inc"
#endif

} // namespace

// OffscreenRaster::create's lookup (offscreen_font_lookup.hpp): the windows' own source.
gui_forms::detail::BundledFontLocation offscreen_bundled_font_location() {
    const gui_forms::detail::BundledFontLocation location = bundled_font_location();
    return location;
}

#if defined(GUI_FORMS_DIB_LIFECYCLE_TEST)
void run_windows_dib_lifecycle_fixture() {
    DibHostFixture::run();
}
#endif

namespace {

// accessibility: MSAA and UI Automation publication of the semantic tree,
// including the TextPattern, verified by the MSAA and UI Automation client
// tests over the Gallery (stage A).
//
// Built once per process (Windows start-up): the run and every window ask
// for them, and the locale and toast probes are system calls. Built again
// after Windows reports a regional settings or input language change
// (refresh_windows_capabilities), so later windows see the current locale.
// Only the presentation policy's host scroll is read again on each call,
// since a process may change GUI_FORMS_PRESENT between runs (the scroll
// copy tests do).
HostCapabilities build_windows_capabilities() {
    HostCapabilities capabilities{HostCapabilities::current_protocol_version,
            "win32-dib",
            HostCapability::lifecycle |
                HostCapability::accessibility |
                HostCapability::frame_capture |
                HostCapability::scale_notifications |
                HostCapability::scheduled_wake |
                HostCapability::pointer_input |
                HostCapability::keyboard_input |
                HostCapability::text_composition |
                HostCapability::monitor_geometry |
                HostCapability::pointer_capture |
                HostCapability::cursor |
                HostCapability::clipboard |
                HostCapability::clipboard_images |
                // OLE drag and drop (windows_drag_drop.hpp): the window as
                // a drop target, and drags from the program.
                HostCapability::typed_drag_destination |
                HostCapability::typed_drag_source |
                HostCapability::dialogs |
                HostCapability::sound_cues |
                HostCapability::notification_area |
                HostCapability::notification_area_messages |
                HostCapability::notification_area_menus |
                HostCapability::runtime_windows |
                HostCapability::window_frames |
                HostCapability::screen_pointer |
                HostCapability::window_at_point |
                HostCapability::window_ordering |
                HostCapability::transparent_windows |
                HostCapability::window_backdrops |
                HostCapability::compositor_notifications |
                HostCapability::presentation_preferences |
                HostCapability::accessibility_preferences |
                HostCapability::transient_surfaces |
                HostCapability::window_corners |
                HostCapability::window_state_reports |
                // Addresses open through the shell (open_url_impl).
                HostCapability::open_url |
                // The common print dialog and GDI (windows_printing.cpp).
                HostCapability::printing | HostCapability::print_dialog,
            // Windows follows the PC keyboard convention (Ctrl+F4 closes a
            // document).
            pc_key_map()};
    // DWM rounds or squares a window's corners (apply_windows_corners;
    // square before build 22000, and for a maximized, snapped or
    // full-screen window).
    capabilities.window_corner_shapes = WindowCornerShapes{true, true};
    // The user's locale (GetLocaleInfoEx); not reported when it cannot be
    // read whole and valid. A high-integrity build reads none of the
    // user's settings (cmake/HighIntegrity.cmake): no locale is reported.
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    const std::optional<HostLocale> locale = read_windows_locale();
    if (locale.has_value()) {
        capabilities.locale = *locale;
        capabilities.available = capabilities.available | HostCapability::locale;
    }
    // Toasts for a packaged process or one with an explicit AppUserModelID
    // (services/windows_toast_notifications.hpp).
    if (gui_forms::host::detail::WindowsToastNotifications::available()) {
        capabilities.available = capabilities.available | HostCapability::desktop_notifications;
    }
#endif
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    capabilities.available = without_capability(capabilities.available,
                                                high_integrity_compiled_out_capabilities);
#endif
#if defined(GUI_FORMS_GUEST_BUILD)
    // Nothing outside the guest's rectangle (guest_withheld_capabilities).
    capabilities.available = without_capability(capabilities.available, guest_withheld_capabilities);
#endif
    return capabilities;
}

} // namespace

namespace {

// The process's capabilities, built on first use and again after a
// refresh (refresh_windows_capabilities). Guarded by `mutex`: a window's
// UI thread refreshes, and any thread may read.
struct WindowsCapabilitiesCache final {
    stxlib::Mutex mutex;
    stxlib::Optional<HostCapabilities> built;
};

// Never destroyed (exit releases nothing, tools/check_exit_statics.py):
// made in static storage, so the first call allocates nothing and cannot
// throw (the cache's construction is noexcept).
WindowsCapabilitiesCache& windows_capabilities_cache() noexcept {
    static_assert(__is_nothrow_constructible(WindowsCapabilitiesCache),
                  "the capabilities cache is made without throwing");
    static gui_forms::detail::ProcessStatic<WindowsCapabilitiesCache> cache{};
    return cache.get();
}

void refresh_windows_capabilities() noexcept {
    WindowsCapabilitiesCache& cache = windows_capabilities_cache();
    const stxlib::ScopedLock lock(cache.mutex);
    cache.built.reset();
}

} // namespace

namespace {

// Registers the host's window class in `instance`, or finds it registered;
// false when Windows refuses it.
bool register_host_window_class(HINSTANCE instance) noexcept {
    WNDCLASSEXW native_class{};
    native_class.cbSize = sizeof(native_class);
    // No CS_HREDRAW or CS_VREDRAW: the window decides what a resize
    // damages (Window::resize), and the system invalidates only what the
    // resize exposed.
    native_class.style = CS_DBLCLKS;
    native_class.lpfnWndProc = window_procedure;
    native_class.hInstance = instance;
    native_class.hCursor = load_system_cursor(IDC_ARROW);
    // The executable's icon group 1 (gui_forms_application_identity), or
    // Windows' generic icon when it has none (windows_program_icon.hpp).
    gui_forms::host::windows_detail::fill_program_class_icons(native_class, instance);
    native_class.hbrBackground = nullptr;
    native_class.lpszClassName = window_class_name;
    const bool registered = RegisterClassExW(&native_class) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    return registered;
}

// Whether connect_windows_host holds a COM reference on its thread (the UI
// thread), which release_windows_host gives back. Trivially destructible.
std::atomic<bool>& host_start_holds_com() noexcept {
    static std::atomic<bool> held{false};
    return held;
}

} // namespace

void connect_windows_host() noexcept {
    // The run's own CoInitializeEx then finds the apartment made (S_FALSE)
    // and gives back only its own reference.
    if (!host_start_holds_com().load(std::memory_order_relaxed)) {
        const HRESULT com_status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(com_status)) {
            host_start_holds_com().store(true, std::memory_order_relaxed);
        }
    }
    enable_best_dpi_awareness();
    static_cast<void>(register_host_window_class(GetModuleHandleW(nullptr)));
}

void release_windows_host() noexcept {
    if (host_start_holds_com().exchange(false, std::memory_order_relaxed)) {
        CoUninitialize();
    }
}

HostCapabilities windows_capabilities() {
    WindowsCapabilitiesCache& cache = windows_capabilities_cache();
    HostCapabilities capabilities{};
    {
        const gui_forms::detail::ProcessLock lock(cache.mutex);
        if (cache.built.absent()) {
            cache.built.set(build_windows_capabilities());
        }
        capabilities = *cache.built.value();
    }
#if !defined(GUI_FORMS_WINDOWS_TRANSACTIONAL_DIB)
    // Host scroll (ScrollWindowEx, WindowsCopyPath) while the process's
    // policy turns it on (GUI_FORMS_PRESENT=scroll); the transactional
    // profile records no scroll copies.
    const presentation::PresentPolicy present_policy = presentation::present_policy_from_environment();
    if (present_policy.host_scroll) {
        capabilities.available = capabilities.available | HostCapability::host_scroll;
    }
#endif
    return capabilities;
}

int run_windows(std::unique_ptr<Window> model, WindowsHostOptions options) {
    run_scale_override() = options.scale_override > 0.0 ? options.scale_override : 0.0;
    if (!model || !options.initially_visible || options.hide_on_close) {
        return 2;
    }
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    // The automation (--mcp-shared, --mcp-fcfs, --mcp-script) as Application::run starts it; it
    // ends after the window's model and the window's state below. Help flags
    // are answered here, before COM, DPI awareness and the window class.
    gui_forms::automation::AutomationRunScope automation{};
    {
        // Help flags never start the native host.
        std::vector<gui_forms::automation::HelpWindow> named{};
        named.push_back(gui_forms::automation::HelpWindow{model.get(), "main"});
        automation.answer_help_before_host(named);
    }
#endif
    const HRESULT com_status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    enable_best_dpi_awareness();
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!register_host_window_class(instance)) {
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return 3;
    }

    // The window joins the automation once the host is ready
    // (gui_forms::detail::DirectRunWindow); nothing happens without one.
    gui_forms::detail::DirectRunWindow direct_window{};
    gui_forms::detail::adopt_opening_title(*model, options.title);
    options.host_ready = direct_window.wrap(*model, "main", std::move(options.host_ready));
    WindowsHostState state(std::move(model), options);
    const DWORD style = options.popup_window ? (WS_POPUP | WS_BORDER) :
        (options.minimizable ? WS_OVERLAPPEDWINDOW : (WS_OVERLAPPEDWINDOW & ~WS_MINIMIZEBOX));
    const double initial_scale =
        options.scale_override > 0.0 ? options.scale_override : query_scale(nullptr);
    const Size initial_size = options.capture_size.has_value()
        ? *options.capture_size : options.initial_size;
    RECT frame{0, 0, static_cast<LONG>(std::ceil(initial_size.width * initial_scale)),
               static_cast<LONG>(std::ceil(initial_size.height * initial_scale))};
    // The frame's own metrics follow the monitor even when the content's
    // scale is overridden (adjust_client_frame).
    adjust_client_frame(frame, style, 0, initial_scale);
    const std::wstring title = wide_from_utf8(options.title);
    const int initial_x = options.popup_window
        ? static_cast<int>(stxlib::round_to_i64_saturated(options.initial_position.x)) : CW_USEDEFAULT;
    const int initial_y = options.popup_window
        ? static_cast<int>(stxlib::round_to_i64_saturated(options.initial_position.y)) : CW_USEDEFAULT;
    HWND window = CreateWindowExW(0, window_class_name, title.c_str(),
                                  style, initial_x, initial_y,
                                  frame.right - frame.left, frame.bottom - frame.top,
                                  nullptr, nullptr, instance, &state);
    if (window == nullptr) {
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return 4;
    }
    if (!state.initialize(window)) {
        DestroyWindow(window);
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return 5;
    }
    if (!state.will_show()) {
        DestroyWindow(window);
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return 5;
    }
    // A capture keeps the size it asked for, and a popup the place its
    // program gave it; every other window opens inside the work area.
    if (!options.capture_size.has_value() && !options.popup_window) {
        fit_direct_frame_to_work_area(window);
    }
    state.show_with(SW_SHOWNORMAL);
    UpdateWindow(window);
    if (options.close_after_launch_for_testing) {
        PostMessageW(window, WM_CLOSE, 0, 0);
    }

    MSG message{};
    bool quit{};
    while (!quit) {
        // The live clock and the scheduler clock (audit N63), whichever
        // exist, in that order.
        std::array<HANDLE, 2> clocks{};
        DWORD handle_count = 0U;
        if (state.live_frame_clock() != nullptr) {
            clocks[handle_count++] = state.live_frame_clock();
        }
        if (state.scheduler_clock() != nullptr) {
            clocks[handle_count++] = state.scheduler_clock();
        }
        const DWORD wait = MsgWaitForMultipleObjectsEx(
            handle_count, handle_count == 0U ? nullptr : clocks.data(), INFINITE,
            QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait == WAIT_FAILED) {
            break;
        }
        if (wait >= WAIT_OBJECT_0 && wait < WAIT_OBJECT_0 + handle_count) {
            const HANDLE ready = clocks[wait - WAIT_OBJECT_0];
            if (ready == state.live_frame_clock()) {
                state.mark_live_frame_due();
            } else {
                state.scheduler_clock_signalled();
            }
        }

        // Input and managed callbacks receive a bounded turn, not an
        // unbounded queue drain. Presentation therefore has a maximum queue
        // latency even while pointer or plugin traffic remains continuous.
        const std::chrono::steady_clock::time_point batch_started =
            std::chrono::steady_clock::now();
        for (std::size_t drained = 0U; drained < 32U; ++drained) {
            MSG pending{};
            if (!detail::take_window_message(pending, drained % 2U == 0U)) {
                break;
            }
            if (pending.message == WM_QUIT) {
                message = pending;
                quit = true;
                break;
            }
            TranslateMessage(&pending);
            DispatchMessageW(&pending);
            if (!options.quit_thread_on_close && !IsWindow(window)) {
                quit = true;
                break;
            }
            // Finish an input/ordinary pair before applying the time budget.
            if (drained % 2U == 1U && std::chrono::steady_clock::now() - batch_started >=
                std::chrono::milliseconds(4)) {
                break;
            }
        }
        if (state.live_frame_clock() != nullptr &&
            WaitForSingleObject(state.live_frame_clock(), 0U) == WAIT_OBJECT_0) {
            state.mark_live_frame_due();
        }
        if (state.scheduler_clock() != nullptr &&
            WaitForSingleObject(state.scheduler_clock(), 0U) == WAIT_OBJECT_0) {
            state.scheduler_clock_signalled();
        }
        if (!quit && IsWindow(window)) {
            state.present_pending_frame();
        }
        if (!options.quit_thread_on_close && !IsWindow(window)) {
            break;
        }
    }
    const std::string metrics = state.metrics_json();
    const std::string host = state.host_json();
    if (options.print_metrics_on_close) {
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fprintf(stdout, "{\"window\":%s,\"host\":%s}\n",
                                       metrics.c_str(), host.c_str()));
        static_cast<void>(std::fflush(stdout));
    }
    if (options.final_snapshot) {
        options.final_snapshot(metrics, host);
    }
    if (SUCCEEDED(com_status)) {
        CoUninitialize();
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    // Portable contract: a requested capture that was never saved fails the
    // process even when the window closed normally.
    if (!options.capture_path.empty() && !state.frame_capture_saved()) {
        return 6;
    }
#endif
    return static_cast<int>(message.wParam);
}

int run_windows_application(std::vector<WindowsApplicationWindow> windows,
                            WindowsApplicationOptions application) {
    if (windows.empty() || windows.size() > HostWindowing::maximum_windows) {
        return 2;
    }
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    // A program that calls this entry itself (Explore) gets the automation as
    // Application::run starts it, each window joining under its stable id once
    // its host is ready. Under Application::run or the single-window entry the
    // outer scope has already started it, and this one does nothing.
    gui_forms::automation::AutomationRunScope automation{};
    {
        // Help flags never start the native host.
        std::vector<gui_forms::automation::HelpWindow> named{};
        for (const WindowsApplicationWindow& entry : windows) {
            named.push_back(gui_forms::automation::HelpWindow{entry.model.get(), entry.stable_id});
        }
        automation.answer_help_before_host(named);
    }
    std::deque<gui_forms::detail::DirectRunWindow> direct_windows;
    if (automation.outermost()) {
        for (WindowsApplicationWindow &entry : windows) {
            if (!entry.model) {
                continue;
            }
            direct_windows.emplace_back();
            entry.options.host_ready = direct_windows.back().wrap(*entry.model, entry.stable_id,
                                                                  std::move(entry.options.host_ready));
        }
    }
#endif
    // The run holds the bundled font set, so windows opened and closed during it share one
    // copy of each face.
    const std::shared_ptr<gui_forms::detail::BundledFontSet> run_fonts =
        load_bundled_fonts(bundled_font_location());
    // The run's Splash baker (Part S, phase 2), after the fonts it paints with and
    // before every window, so it outlives each tooltip that reads it.
    const gui_forms::render::SkiaSplashBakeRun splash_baking(run_fonts);
    std::unordered_set<std::string> identities;
    std::size_t primary_count{};
    for (const WindowsApplicationWindow& entry : windows) {
        if (!entry.model || entry.stable_id.empty() ||
            !identities.insert(entry.stable_id).second ||
            (!entry.owner_id.empty() && entry.owner_id == entry.stable_id)) {
            return 2;
        }
        if (entry.owner_id.empty() && !entry.tool_window) {
            if (!entry.options.initially_visible || entry.options.hide_on_close) {
                return 2;
            }
            ++primary_count;
        }
    }
    for (const WindowsApplicationWindow& entry : windows) {
        if (!entry.owner_id.empty() && !identities.contains(entry.owner_id)) {
            return 2;
        }
    }
    if (primary_count != 1U) {
        return 2;
    }
    run_scale_override() = windows.front().options.scale_override > 0.0 ? windows.front().options.scale_override
                                                                         : development_scale_override();

    const HRESULT com_status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    enable_best_dpi_awareness();
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!register_host_window_class(instance)) {
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return 3;
    }

    // The run outlives every window state it owns; the open operation it
    // publishes is revoked (end_run_windowing) before the run is released.
    std::unique_ptr<WindowsApplicationRun> run = std::make_unique<WindowsApplicationRun>(instance);
    const std::shared_ptr<WindowsRunOpenState> open_state = gui_forms::detail::make_library_shared<WindowsRunOpenState>();
    (*open_state).run = run.get();
    const bool windowing_published = static_cast<bool>(application.windowing_ready);
    if (windowing_published) {
        application.windowing_ready(*run, WindowsRunOpen{open_state});
    }

    // Owners are created before the windows they own. A remaining ownership
    // cycle is invalid even when a separate primary exists; it is rejected
    // before the message loop starts.
    std::vector<bool> created(windows.size(), false);
    // Each listed entry's identity; the entries' ids are moved out on open.
    std::vector<HostWindowId> listed_ids(windows.size());
    std::size_t created_count{};
    int failure{};
    // The primary window first (Windows start-up): created, attached and
    // shown with its first frame on screen (UpdateWindow copies the frame
    // painted before the show) before any other initial window is created,
    // so the program's main window does not wait for the rest. It owns no
    // window and is admitted first, as the windowing requires. The others
    // follow synchronously, before the message loop, so every message the
    // primary's initialization posted still finds them all, as before.
    std::size_t primary_index = windows.size();
    for (std::size_t index = 0; index < windows.size(); ++index) {
        if (windows[index].owner_id.empty() && !windows[index].tool_window) {
            primary_index = index;
        }
    }
    HostWindowId primary_id{};
    {
        const WindowsApplicationRun::OpenOutcome outcome = (*run).open(std::move(windows[primary_index]), false);
        if (!outcome.admission.status.accepted()) {
            failure = outcome.failure_code == 0 ? 2 : outcome.failure_code;
        } else {
            primary_id = outcome.admission.window;
            created[primary_index] = true;
            listed_ids[primary_index] = primary_id;
            ++created_count;
        }
    }
    for (std::size_t index = 0; index < (*run).slot_count() && failure == 0; ++index) {
        WindowsRunSlot& slot = (*run).slot_at(index);
        if (slot.id != primary_id) {
            continue;
        }
        if (!(*slot.state).will_show()) {
            failure = 5;
            break;
        }
        // The primary is always initially visible (checked above), never
        // floating, and created first, so nothing showed it yet.
        if ((*run).window_created(slot.id, true)) {
            (*slot.state).show_with(SW_SHOWNORMAL);
            UpdateWindow((*slot.state).native_window());
        }
        if (windows[primary_index].options.close_after_launch_for_testing) {
            PostMessageW((*slot.state).native_window(), WM_CLOSE, 0, 0);
        }
    }
    while (created_count < windows.size() && failure == 0) {
        bool made_progress{};
        for (std::size_t index = 0; index < windows.size() && failure == 0; ++index) {
            if (created[index]) {
                continue;
            }
            WindowsApplicationWindow& entry = windows[index];
            if (!entry.owner_id.empty() && (*run).find(entry.owner_id).absent()) {
                continue;
            }
            const WindowsApplicationRun::OpenOutcome outcome = (*run).open(std::move(entry), false);
            if (!outcome.admission.status.accepted()) {
                failure = outcome.failure_code == 0 ? 2 : outcome.failure_code;
                break;
            }
            created[index] = true;
            listed_ids[index] = outcome.admission.window;
            ++created_count;
            made_progress = true;
        }
        if (!made_progress && failure == 0) {
            failure = 2;
        }
    }
    if (failure == 0) {
        (*run).mark_started();
        for (std::size_t index = 0; index < (*run).slot_count() && failure == 0; ++index) {
            WindowsRunSlot& slot = (*run).slot_at(index);
            // The primary was readied and shown before the others existed.
            if (slot.initial && slot.id != primary_id && !(*slot.state).will_show()) {
                failure = 5;
            }
        }
    }
    if (failure != 0) {
        end_run_windowing(*open_state, application, windowing_published);
        (*run).shutdown();
        for (std::size_t index = 0; index < (*run).slot_count(); ++index) {
            const HWND created_window = (*(*run).slot_at(index).state).native_window();
            if (IsWindow(created_window)) {
                DestroyWindow(created_window);
            }
        }
        run.reset();
        if (SUCCEEDED(com_status)) {
            CoUninitialize();
        }
        return failure;
    }
    // The other initial windows are shown in the order they were listed.
    for (std::size_t listed = 0; listed < windows.size(); ++listed) {
        if (listed == primary_index) {
            continue;
        }
        for (std::size_t index = 0; index < (*run).slot_count(); ++index) {
            WindowsRunSlot& slot = (*run).slot_at(index);
            if (slot.id != listed_ids[listed]) {
                continue;
            }
            const HWND window = (*slot.state).native_window();
            const bool visible = windows[listed].options.initially_visible;
            // A floating window is shown by the floating policy; a window
            // the program showed or hid while the primary was shown keeps
            // that (window_created says whether to show it here).
            const bool shows = (*run).window_created(slot.id, visible);
            if (shows && !slot.floating) {
                (*slot.state).show_with(windows[listed].tool_window ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
                UpdateWindow(window);
            }
            if (windows[listed].options.close_after_launch_for_testing) {
                PostMessageW(window, WM_CLOSE, 0, 0);
            }
            break;
        }
    }

    (*run).report_foreground();

    MSG message{};
    bool quit{};
    while (!quit) {
        quit = (*run).turn(message, true);
    }
    // The program's handles stop reaching the windowing before the remaining
    // windows are destroyed, so a closed callback cannot open another.
    end_run_windowing(*open_state, application, windowing_published);
    (*run).shutdown();
    for (std::size_t index = 0; index < (*run).slot_count(); ++index) {
        const HWND window = (*(*run).slot_at(index).state).native_window();
        if (IsWindow(window)) {
            DestroyWindow(window);
        }
    }
    bool capture_failed{};
    for (std::size_t index = 0; index < (*run).slot_count(); ++index) {
        WindowsRunSlot& slot = (*run).slot_at(index);
        WindowsApplicationRun::publish_final_metrics(slot);
        if (!slot.capture_path.empty() && !(*slot.state).frame_capture_saved()) {
            capture_failed = true;
        }
    }
    // Nowhere to report a failed write to standard output; its reader sees the line missing.
    static_cast<void>(std::fflush(stdout));
    run.reset();
    if (SUCCEEDED(com_status)) {
        CoUninitialize();
    }
    if (capture_failed) {
        return 6;
    }
    return static_cast<int>(message.wParam);
}

#include "windows_splashscreen.inc"

} // namespace gui_forms::host

#if defined(GUI_FORMS_GUEST_BUILD)
namespace gui_forms::detail {

// guest_host.hpp: the Windows guest (windows_guest.inc).
GuestHostMade make_guest_host(std::unique_ptr<Window>& model, const GuestParent& parent, const GuestOptions& options,
                              const Size size) {
    GuestHostMade made = host::make_windows_guest_host(model, parent, options, size);
    return made;
}

} // namespace gui_forms::detail
#endif

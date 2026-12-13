// The Wayland host's services (wayland_host_internal.hpp): monitors, the
// cursor, window chrome, and text on the clipboard through wl_data_device.
//
// The clipboard: the program's text is offered from its own wl_data_source
// and served from memory; another client's text is read through a pipe
// with a bounded wait. Drag and drop through the data device is not
// offered (typed_drag_* are not in the capabilities): a drag's offers are
// taken and released unread.
#include "../../../core/failure/fail_fast.hpp"
#include "wayland_host_internal.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/window/chrome/window_chrome.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace gui_forms::host::wayland_detail {
namespace {

// The text types, the best first: what the program offers and the order
// it takes another client's in.
constexpr std::array<const char *, 5> text_types{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "TEXT",
                                                 "STRING"};
// How long a read of another client's text may wait for it in all.
constexpr int clipboard_read_milliseconds = 1000;

[[nodiscard]] Runtime &runtime_of(void *data) noexcept { return *static_cast<Runtime *>(data); }

// Writes all of `text` to `descriptor`, waiting at most a second for it to
// drain; the reader may go away (EPIPE), which ends the write.
void write_all(int descriptor, std::string_view text) noexcept {
  std::size_t written = 0U;
  const std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(clipboard_read_milliseconds);
  while (written < text.size()) {
    const ssize_t sent = ::write(descriptor, text.data() + written, text.size() - written);
    if (sent > 0) {
      written += static_cast<std::size_t>(sent);
      continue;
    }
    if (sent < 0 && errno == EINTR) {
            continue;
        }
        if (sent < 0 && errno == EAGAIN) {
      const long long left =
          std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
      if (left <= 0) {
                return;
            }
            pollfd waiting{descriptor, POLLOUT, 0};
      static_cast<void>(::poll(&waiting, 1, static_cast<int>(left)));
      continue;
    }
    return;
  }
}

// --- wl_data_offer ----------------------------------------------------------

void offer_type(void *data, wl_data_offer *offer, const char *type) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  if (offer != clipboard.incoming || type == nullptr) {
        return;
    }
    // A bounded list: the types a selection names are few.
  if (clipboard.incoming_types.size() < 64U) {
        clipboard.incoming_types.emplace_back(type);
    }
}
void offer_source_actions(void *, wl_data_offer *, std::uint32_t) noexcept {}
void offer_action(void *, wl_data_offer *, std::uint32_t) noexcept {}
const wl_data_offer_listener offer_listener{offer_type, offer_source_actions, offer_action};

// --- wl_data_device ---------------------------------------------------------

void device_data_offer(void *data, wl_data_device *, wl_data_offer *offer) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  // An offer never named by a selection or a drag is released here.
  if (clipboard.incoming != nullptr && clipboard.incoming != clipboard.offer) {
        wl_data_offer_destroy(clipboard.incoming);
    }
    clipboard.incoming = offer;
  clipboard.incoming_types.clear();
  wl_data_offer_add_listener(offer, &offer_listener, data);
}
void device_enter(void *data, wl_data_device *, std::uint32_t, wl_surface *, wl_fixed_t, wl_fixed_t,
                  wl_data_offer *offer) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  // A drag's offer: released at once (no drop target here).
  if (offer != nullptr) {
    if (clipboard.incoming == offer) {
      clipboard.incoming = nullptr;
      clipboard.incoming_types.clear();
    }
    wl_data_offer_destroy(offer);
  }
}
void device_leave(void *, wl_data_device *) noexcept {}
void device_motion(void *, wl_data_device *, std::uint32_t, wl_fixed_t, wl_fixed_t) noexcept {}
void device_drop(void *, wl_data_device *) noexcept {}
void device_selection(void *data, wl_data_device *, wl_data_offer *offer) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  if (clipboard.offer != nullptr && clipboard.offer != offer) {
        wl_data_offer_destroy(clipboard.offer);
    }
    clipboard.offer = offer;
  clipboard.offer_types.clear();
  if (offer != nullptr && offer == clipboard.incoming) {
    clipboard.offer_types.swap(clipboard.incoming_types);
    clipboard.incoming = nullptr;
  }
  clipboard.generation = clipboard.generation + 1U;
}
const wl_data_device_listener device_listener{device_data_offer, device_enter, device_leave,
                                              device_motion,     device_drop,  device_selection};

// --- wl_data_source ---------------------------------------------------------

void source_target(void *, wl_data_source *, const char *) noexcept {}
void source_send(void *data, wl_data_source *source, const char *, std::int32_t descriptor) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  if (source == clipboard.source) {
        write_all(descriptor, clipboard.text);
    }
    ::close(descriptor);
}
void source_cancelled(void *data, wl_data_source *source) noexcept {
  Clipboard &clipboard = runtime_of(data).clipboard;
  if (source == clipboard.source) {
    clipboard.source = nullptr;
    clipboard.text.clear();
  }
  wl_data_source_destroy(source);
}
void source_drop_performed(void *, wl_data_source *) noexcept {}
void source_finished(void *, wl_data_source *) noexcept {}
void source_action(void *, wl_data_source *, std::uint32_t) noexcept {}
const wl_data_source_listener source_listener{source_target,         source_send,     source_cancelled,
                                              source_drop_performed, source_finished, source_action};

// The best text type an offer lists, or null.
[[nodiscard]] const char *offered_text_type(const std::vector<std::string> &types) noexcept {
  for (std::size_t wanted = 0; wanted < text_types.size(); ++wanted) {
    for (std::size_t index = 0; index < types.size(); ++index) {
      if (types[index] == text_types[wanted]) {
                return text_types[wanted];
            }
        }
  }
  return nullptr;
}

} // namespace

void bind_data_device(Runtime &runtime) {
  if (runtime.data_devices == nullptr || !runtime.seat || (*runtime.seat).seat == nullptr ||
      (*runtime.seat).data_device != nullptr) {
        return;
    }
    (*runtime.seat).data_device = wl_data_device_manager_get_data_device(runtime.data_devices, (*runtime.seat).seat);
  if ((*runtime.seat).data_device != nullptr) {
        wl_data_device_add_listener((*runtime.seat).data_device, &device_listener, &runtime);
    }
}

void release_clipboard(Runtime &runtime) noexcept {
  Clipboard &clipboard = runtime.clipboard;
  if (clipboard.source != nullptr) {
        wl_data_source_destroy(clipboard.source);
    }
    if (clipboard.incoming != nullptr && clipboard.incoming != clipboard.offer) {
        wl_data_offer_destroy(clipboard.incoming);
    }
    if (clipboard.offer != nullptr) {
        wl_data_offer_destroy(clipboard.offer);
    }
    clipboard.source = nullptr;
  clipboard.incoming = nullptr;
  clipboard.offer = nullptr;
  if (runtime.seat && (*runtime.seat).data_device != nullptr) {
    if (wl_data_device_get_version((*runtime.seat).data_device) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION) {
            wl_data_device_release((*runtime.seat).data_device);
        } else {
            wl_data_device_destroy((*runtime.seat).data_device);
        }
        (*runtime.seat).data_device = nullptr;
  }
}

HostClipboardTextResult Runtime::read_clipboard_text() {
  HostClipboardTextResult result;
  result.generation = clipboard.generation;
  // The program's own selection, from memory: reading it through the
  // compositor would wait on this thread for itself.
  if (clipboard.source != nullptr) {
    result.text_utf8 = clipboard.text;
    result.has_text = true;
    return result;
  }
  if (clipboard.offer == nullptr) {
        return result;
    }
    const char *const type = offered_text_type(clipboard.offer_types);
  if (type == nullptr) {
        return result;
    }
    int ends[2]{-1, -1};
  if (pipe2(ends, O_CLOEXEC) != 0) {
    result.status = HostServiceStatus{HostServiceError::backend_failure};
    return result;
  }
  wl_data_offer_receive(clipboard.offer, type, ends[1]);
  ::close(ends[1]);
  if (wl_display_flush(display) < 0 && errno != EAGAIN) {
    ::close(ends[0]);
    result.status = HostServiceStatus{HostServiceError::backend_failure};
    return result;
  }
  // Bounded: a source that never writes or never closes ends the read.
  std::string text;
  std::array<char, 4096> chunk{};
  const std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(clipboard_read_milliseconds);
  bool complete = false;
  while (!complete) {
    const long long left =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    if (left <= 0) {
            break;
        }
        pollfd waiting{ends[0], POLLIN, 0};
    const int ready = ::poll(&waiting, 1, static_cast<int>(left));
    if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0) {
            break;
        }
        const ssize_t read_bytes = ::read(ends[0], chunk.data(), chunk.size());
    if (read_bytes < 0 && errno == EINTR) {
            continue;
        }
        if (read_bytes <= 0) {
      complete = read_bytes == 0;
      break;
    }
    if (text.size() + static_cast<std::size_t>(read_bytes) > HostServices::maximum_clipboard_text_bytes) {
            break;
        }
        text.append(chunk.data(), static_cast<std::size_t>(read_bytes));
  }
  ::close(ends[0]);
  if (!complete) {
    result.status = HostServiceStatus{HostServiceError::backend_failure};
    return result;
  }
  // GUI.Forms text is UTF-8: a source that sent anything else is refused.
  if (!validate_utf8(text).valid()) {
    result.status = HostServiceStatus{HostServiceError::invalid_argument};
    return result;
  }
  result.text_utf8 = std::move(text);
  result.has_text = true;
  return result;
}

HostServiceStatus Runtime::write_clipboard_text(std::string_view text) {
  if (data_devices == nullptr || !seat || (*seat).data_device == nullptr) {
        return {HostServiceError::unsupported};
    }
    wl_data_source *const source = wl_data_device_manager_create_data_source(data_devices);
  if (source == nullptr) {
        return {HostServiceError::backend_failure};
    }
    wl_data_source_add_listener(source, &source_listener, this);
  for (std::size_t index = 0; index < text_types.size(); ++index) {
        wl_data_source_offer(source, text_types[index]);
    }
    if (clipboard.source != nullptr) {
        wl_data_source_destroy(clipboard.source);
    }
    clipboard.source = source;
  clipboard.text = std::string(text);
  clipboard.generation = clipboard.generation + 1U;
  // The selection is set with the latest input's serial (the compositor
  // refuses one older than the selection it holds).
  wl_data_device_set_selection((*seat).data_device, source, (*seat).input_serial);
  return {};
}

// --- Services ---------------------------------------------------------------

Services::Services(NativeWindow &window) : HostServices(wayland_capabilities()), window_(window) {}

Services::~Services() { shutdown(); }

HostMonitorResult Services::query_monitors_impl() {
  HostMonitorResult result;
  window_.runtime.query_monitors(result);
  return result;
}

HostServiceStatus Services::set_cursor_impl(CursorKind cursor) {
  // The strip sets its own cursors; the content's apply over the content.
  const Seat *const seat = window_.runtime.seat.get();
  if (seat != nullptr && (*seat).pointer_part == SurfacePart::strip) {
        return {};
    }
    const HostServiceStatus status = window_.runtime.set_cursor(window_, cursor);
  return status;
}

HostServiceStatus Services::set_pointer_capture_impl(bool, std::uint64_t) { return {}; }

WindowChromeFields Services::supported_window_chrome() const noexcept {
  WindowChromeFields fields{};
  fields.add(WindowChromeField::text);
  fields.add(WindowChromeField::form_border_style);
  fields.add(WindowChromeField::window_state);
  fields.add(WindowChromeField::minimum_size);
  return fields;
}

HostWindowChromeResult Services::apply_window_chrome_impl(const WindowChrome &chrome, WindowChromeFields fields) {
  HostWindowChromeResult result{};
  NativeWindow &window = window_;
  if (window.closed) {
    result.status = HostServiceStatus{HostServiceError::after_shutdown};
    return result;
  }
  if (fields.contains(WindowChromeField::text)) {
    window.set_title(chrome.text);
    result.applied.add(WindowChromeField::text);
  }
  if (fields.contains(WindowChromeField::form_border_style)) {
    window.chrome_border_fixed = !form_border_style_is_sizable(chrome.form_border_style);
    window.set_borderless(chrome.form_border_style == FormBorderStyle::none);
    result.applied.add(WindowChromeField::form_border_style);
  }
  if (fields.contains(WindowChromeField::minimum_size)) {
    window.chrome_minimum_size = chrome.minimum_size;
    window.write_size_limits();
    result.applied.add(WindowChromeField::minimum_size);
  }
  if (fields.contains(WindowChromeField::window_state)) {
    window.apply_window_state(chrome.window_state);
    result.applied.add(WindowChromeField::window_state);
  }
  return result;
}

#if !defined(GUI_FORMS_HIGH_INTEGRITY) || defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
HostClipboardTextResult Services::read_clipboard_text_impl() { return window_.runtime.read_clipboard_text(); }

HostServiceStatus Services::write_clipboard_text_impl(std::string_view text) {
  return window_.runtime.write_clipboard_text(text);
}
#endif

HostDialogResult Services::show_dialog_impl(const HostDialogRequest &request) { return window_.dialog(request); }

HostServiceStatus Services::play_sound_cue_impl(const HostSoundCueRequest &) {
  return {HostServiceError::unsupported};
}

} // namespace gui_forms::host::wayland_detail

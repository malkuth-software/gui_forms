// The Wayland host's run (wayland_host_internal.hpp): the connection and
// its globals, the outputs, the event loop, application-scope windowing,
// the host's capabilities and the run entry run_linux_application hands a
// Wayland session to (wayland_host_start.hpp).
//
// The loop: woken work (the wake pipe, window actions), the events already
// read, every window's service (posted work, timers, layout, paint), then
// one wait on the Wayland socket and the wake pipe, bounded by the
// earliest deadline (a timer, a touch hold, key repeat, the live clock),
// which reads the socket (wl_display_prepare_read, read_events) and
// dispatches what it read. Nothing polls: with no deadline the wait has no
// bound.
#include "../../../core/failure/fail_fast.hpp"
#include "wayland_host_internal.hpp"
#include "wayland_host_start.hpp"
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../../runtime/automation/automation_run.hpp"
#endif
#include "../locale/posix_locale.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace gui_forms::host::wayland_detail {
namespace {

// The versions bound: each the oldest that has every request and event
// the host uses, held at the newest whose listener members it fills.
constexpr std::uint32_t compositor_version = 4U;
constexpr std::uint32_t shell_version_bound = 5U;
constexpr std::uint32_t seat_version_bound = 8U;
constexpr std::uint32_t output_version_bound = 3U;
constexpr std::uint32_t gestures_version_bound = 3U;
constexpr std::uint32_t data_device_version_bound = 3U;

// The live clock: a registered live surface is sampled at least this often
// while it publishes, as on the other hosts (milliseconds).
constexpr int live_clock_milliseconds = 16;

[[nodiscard]] Runtime &runtime_of(void *data) noexcept { return *static_cast<Runtime *>(data); }

[[nodiscard]] int shorter_wait(int wait, int candidate) noexcept {
  if (candidate < 0) {
        return wait;
    }
    const int shorter = wait < 0 ? candidate : std::min(wait, candidate);
  return shorter;
}

[[nodiscard]] int milliseconds_until(FrameTime deadline) noexcept {
  const long long delay =
      std::chrono::duration_cast<std::chrono::milliseconds>(deadline - FrameClock::now()).count();
  const int milliseconds =
      static_cast<int>(std::clamp(delay, 0LL, static_cast<long long>(std::numeric_limits<int>::max())));
  return milliseconds;
}

// --- xdg_wm_base, wp_presentation -------------------------------------------

void shell_ping(void *, xdg_wm_base *shell, std::uint32_t serial) noexcept { xdg_wm_base_pong(shell, serial); }
const xdg_wm_base_listener shell_listener{shell_ping};

void presentation_clock(void *data, wp_presentation *, std::uint32_t clock) noexcept {
  runtime_of(data).presentation_clock = static_cast<clockid_t>(clock);
}
const wp_presentation_listener presentation_listener{presentation_clock};

// --- wl_output --------------------------------------------------------------

[[nodiscard]] Output &output_of(void *data) noexcept { return *static_cast<Output *>(data); }
void output_geometry(void *data, wl_output *, std::int32_t x, std::int32_t y, std::int32_t, std::int32_t,
                     std::int32_t, const char *, const char *, std::int32_t transform) noexcept {
  Output &output = output_of(data);
  output.x = x;
  output.y = y;
  output.transform = transform;
}
void output_mode(void *data, wl_output *, std::uint32_t flags, std::int32_t width, std::int32_t height,
                 std::int32_t refresh) noexcept {
  if ((flags & WL_OUTPUT_MODE_CURRENT) == 0U) {
        return;
    }
    Output &output = output_of(data);
  output.mode_width = width;
  output.mode_height = height;
  output.refresh_millihertz = refresh;
}
void output_changed(Output &output) {
  output.done = true;
  Runtime &runtime = *output.runtime;
  runtime.report_displays();
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = runtime.windows;
  for (std::size_t index = 0; index < snapshot.size(); ++index) {
    NativeWindow &window = *snapshot[index];
    if (window.closed) {
            continue;
        }
        window.nominal_rate_read = false;
    window.scale_inputs_changed();
  }
}
void output_done(void *data, wl_output *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.output_done", &output_changed, output_of(data));
}
void output_scale(void *data, wl_output *, std::int32_t factor) noexcept {
  output_of(data).scale = std::clamp<std::int32_t>(factor, 1, 8);
}
#if defined(WL_OUTPUT_NAME_SINCE_VERSION)
// Version 4 (the output is bound at 3 or below): never sent.
void output_name(void *, wl_output *, const char *) noexcept {}
void output_description(void *, wl_output *, const char *) noexcept {}
const wl_output_listener output_listener{output_geometry, output_mode,        output_done, output_scale,
                                         output_name,     output_description};
#else
const wl_output_listener output_listener{output_geometry, output_mode, output_done, output_scale};
#endif

void release_output(Output &output) noexcept {
  if (output.output == nullptr) {
        return;
    }
    if (wl_output_get_version(output.output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
        wl_output_release(output.output);
    } else {
        wl_output_destroy(output.output);
    }
    output.output = nullptr;
}

// --- wl_registry ------------------------------------------------------------

[[nodiscard]] bool named(const char *interface, const wl_interface &known) noexcept {
  const bool same = std::strcmp(interface, known.name) == 0;
  return same;
}

template <typename Proxy>
[[nodiscard]] Proxy *bind_global(wl_registry *registry, std::uint32_t name, const wl_interface &interface,
                                 std::uint32_t version) {
  Proxy *const bound = static_cast<Proxy *>(wl_registry_bind(registry, name, &interface, version));
  return bound;
}

void global_added(Runtime &runtime, std::uint32_t name, const char *interface, std::uint32_t version) {
  wl_registry *const registry = runtime.registry;
  if (named(interface, wl_compositor_interface) && version >= compositor_version && runtime.compositor == nullptr) {
    runtime.compositor = bind_global<wl_compositor>(registry, name, wl_compositor_interface, compositor_version);
  } else if (named(interface, wl_subcompositor_interface) && runtime.subcompositor == nullptr) {
    runtime.subcompositor = bind_global<wl_subcompositor>(registry, name, wl_subcompositor_interface, 1U);
  } else if (named(interface, wl_shm_interface) && runtime.shm == nullptr) {
    runtime.shm = bind_global<wl_shm>(registry, name, wl_shm_interface, 1U);
  } else if (named(interface, xdg_wm_base_interface) && runtime.shell == nullptr) {
    runtime.shell_version = std::min(version, shell_version_bound);
    runtime.shell = bind_global<xdg_wm_base>(registry, name, xdg_wm_base_interface, runtime.shell_version);
    xdg_wm_base_add_listener(runtime.shell, &shell_listener, &runtime);
  } else if (named(interface, wl_seat_interface) && !runtime.seat) {
    // The first seat: a desktop has one.
    wl_seat *const seat =
        bind_global<wl_seat>(registry, name, wl_seat_interface, std::min(version, seat_version_bound));
    bind_seat(runtime, seat, name);
    bind_data_device(runtime);
  } else if (named(interface, wl_output_interface) && version >= 2U) {
    std::unique_ptr<Output> output = std::make_unique<Output>();
    (*output).runtime = &runtime;
    (*output).name = name;
    (*output).output =
        bind_global<wl_output>(registry, name, wl_output_interface, std::min(version, output_version_bound));
    wl_output_add_listener((*output).output, &output_listener, output.get());
    runtime.outputs.push_back(std::move(output));
  } else if (named(interface, wp_presentation_interface) && runtime.presentation == nullptr) {
    runtime.presentation = bind_global<wp_presentation>(registry, name, wp_presentation_interface, 1U);
    wp_presentation_add_listener(runtime.presentation, &presentation_listener, &runtime);
  } else if (named(interface, wp_viewporter_interface) && runtime.viewporter == nullptr) {
    runtime.viewporter = bind_global<wp_viewporter>(registry, name, wp_viewporter_interface, 1U);
  } else if (named(interface, wp_fractional_scale_manager_v1_interface) && runtime.fractional_scale == nullptr) {
    runtime.fractional_scale = bind_global<wp_fractional_scale_manager_v1>(
        registry, name, wp_fractional_scale_manager_v1_interface, 1U);
  } else if (named(interface, zxdg_decoration_manager_v1_interface) && runtime.decorations == nullptr) {
    runtime.decorations =
        bind_global<zxdg_decoration_manager_v1>(registry, name, zxdg_decoration_manager_v1_interface, 1U);
  } else if (named(interface, zwp_pointer_gestures_v1_interface) && runtime.gestures == nullptr) {
    runtime.gestures_version = std::min(version, gestures_version_bound);
    runtime.gestures = bind_global<zwp_pointer_gestures_v1>(registry, name, zwp_pointer_gestures_v1_interface,
                                                            runtime.gestures_version);
  } else if (named(interface, wp_cursor_shape_manager_v1_interface) && runtime.cursor_shapes == nullptr) {
    runtime.cursor_shapes =
        bind_global<wp_cursor_shape_manager_v1>(registry, name, wp_cursor_shape_manager_v1_interface, 1U);
  } else if (named(interface, wl_data_device_manager_interface) && runtime.data_devices == nullptr) {
    runtime.data_devices = bind_global<wl_data_device_manager>(registry, name, wl_data_device_manager_interface,
                                                               std::min(version, data_device_version_bound));
    bind_data_device(runtime);
  }
}
void registry_global(void *data, wl_registry *, std::uint32_t name, const char *interface,
                     std::uint32_t version) noexcept {
  gui_forms::detail::call_failing_fast("wayland.registry_global", &global_added, runtime_of(data), name, interface,
                                       version);
}
void global_removed(Runtime &runtime, std::uint32_t name) {
  for (std::size_t index = 0; index < runtime.outputs.size(); ++index) {
    Output &output = *runtime.outputs[index];
    if (output.name != name) {
            continue;
        }
        wl_output *const gone = output.output;
    for (std::size_t window = 0; window < runtime.windows.size(); ++window) {
      std::vector<wl_output *> &entered = (*runtime.windows[window]).entered_outputs;
      entered.erase(std::remove(entered.begin(), entered.end(), gone), entered.end());
    }
    release_output(output);
    runtime.outputs.erase(runtime.outputs.begin() + static_cast<std::ptrdiff_t>(index));
    runtime.report_displays();
    return;
  }
  if (runtime.seat && (*runtime.seat).name == name) {
    release_clipboard(runtime);
    release_seat(*runtime.seat);
    runtime.seat.reset();
  }
}
void registry_global_remove(void *data, wl_registry *, std::uint32_t name) noexcept {
  gui_forms::detail::call_failing_fast("wayland.registry_global_remove", &global_removed, runtime_of(data), name);
}
const wl_registry_listener registry_listener{registry_global, registry_global_remove};

// Throws when the connection has failed (a protocol error, the compositor
// gone): the run cannot continue.
void check_connection(wl_display *display, int status) {
  if (status >= 0) {
        return;
    }
    const int error = wl_display_get_error(display);
  std::string message = "The Wayland connection failed";
  if (error != 0) {
    message += ": ";
    message += std::strerror(error);
  }
  throw std::runtime_error(message);
}

} // namespace

// --- The wake pipe and actions ----------------------------------------------

WakePipe::~WakePipe() {
  for (unsigned index = 0; index < 2; ++index) {
        if (descriptors[index] >= 0) {
            ::close(descriptors[index]);
        }
    }
}
void Wake::operator()() const noexcept {
  const char byte = 1;
  if (pipe && (*pipe).descriptors[1] >= 0) {
        static_cast<void>(::write((*pipe).descriptors[1], &byte, 1));
    }
}
void ActionQueue::post(Action action) {
  {
    const stxlib::ScopedLock guard(mutex);
    pending.push_back(std::move(action));
  }
  wake();
}
void WindowAction::operator()() const {
  const std::shared_ptr<ActionQueue> target = queue.lock();
  if (target) {
        (*target).post({window, kind});
    }
}

// --- Runtime ----------------------------------------------------------------

Runtime::Runtime(wl_display *connected) : display(connected) {}

void Runtime::initialize() {
  if (display == nullptr) {
        return;
    }
    wake_channel = gui_forms::detail::make_library_shared<WakePipe>();
  // Close-on-exec from creation, as the X11 host's.
  if (pipe2((*wake_channel).descriptors, O_CLOEXEC) != 0) {
        throw std::runtime_error("Cannot create host wake pipe");
    }
    wake_pipe[0] = (*wake_channel).descriptors[0];
  wake_pipe[1] = (*wake_channel).descriptors[1];
  for (unsigned index = 0; index < 2; ++index) {
        fcntl(wake_pipe[index], F_SETFL, fcntl(wake_pipe[index], F_GETFL) | O_NONBLOCK);
    }
    actions = gui_forms::detail::make_library_shared<ActionQueue>();
  (*actions).wake = Wake{wake_channel};
  keyboard_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  registry = wl_display_get_registry(display);
  if (registry == nullptr) {
        throw std::runtime_error("Cannot read the Wayland registry");
    }
    wl_registry_add_listener(registry, &registry_listener, this);
  // The globals, then what binding them sent (the seat's devices, the
  // outputs' modes and scales).
  check_connection(display, wl_display_roundtrip(display));
  check_connection(display, wl_display_roundtrip(display));
  HostMonitorResult monitors;
  query_monitors(monitors);
  device_monitors = std::move(monitors.monitors);
}

bool Runtime::usable() const noexcept {
  const bool complete = compositor != nullptr && shm != nullptr && shell != nullptr && keyboard_context != nullptr;
  return complete;
}

Runtime::~Runtime() { gui_forms::detail::call_failing_fast("wayland.runtime.destroy", &Runtime::close_down, *this); }

void Runtime::close_down() {
  for (std::size_t index = 0; index < windows.size(); ++index) {
        (*windows[index]).close(HostCloseReason::application, true);
    }
    // The windows go with no table to walk: a window's teardown reads it.
  std::vector<std::shared_ptr<NativeWindow>> closing;
  closing.swap(windows);
  closing.clear();
  windowing.reset();
  actions.reset();
  release_clipboard(*this);
  if (seat) {
    release_seat(*seat);
    seat.reset();
  }
  if (cursor_surface != nullptr) {
        wl_surface_destroy(cursor_surface);
    }
    cursor_surface = nullptr;
  if (cursor_theme != nullptr) {
        wl_cursor_theme_destroy(cursor_theme);
    }
    cursor_theme = nullptr;
  for (std::size_t index = 0; index < outputs.size(); ++index) {
        release_output(*outputs[index]);
    }
    outputs.clear();
  if (cursor_shapes != nullptr) {
        wp_cursor_shape_manager_v1_destroy(cursor_shapes);
    }
    if (gestures != nullptr) {
    if (gestures_version >= ZWP_POINTER_GESTURES_V1_RELEASE_SINCE_VERSION) {
            zwp_pointer_gestures_v1_release(gestures);
        } else {
            zwp_pointer_gestures_v1_destroy(gestures);
        }
    }
  if (decorations != nullptr) {
        zxdg_decoration_manager_v1_destroy(decorations);
    }
    if (fractional_scale != nullptr) {
        wp_fractional_scale_manager_v1_destroy(fractional_scale);
    }
    if (viewporter != nullptr) {
        wp_viewporter_destroy(viewporter);
    }
    if (presentation != nullptr) {
        wp_presentation_destroy(presentation);
    }
    if (data_devices != nullptr) {
        wl_data_device_manager_destroy(data_devices);
    }
    if (shell != nullptr) {
        xdg_wm_base_destroy(shell);
    }
    if (shm != nullptr) {
        wl_shm_destroy(shm);
    }
    if (subcompositor != nullptr) {
        wl_subcompositor_destroy(subcompositor);
    }
    if (compositor != nullptr) {
        wl_compositor_destroy(compositor);
    }
    if (registry != nullptr) {
        wl_registry_destroy(registry);
    }
    cursor_shapes = nullptr;
  gestures = nullptr;
  decorations = nullptr;
  fractional_scale = nullptr;
  viewporter = nullptr;
  presentation = nullptr;
  data_devices = nullptr;
  shell = nullptr;
  shm = nullptr;
  subcompositor = nullptr;
  compositor = nullptr;
  registry = nullptr;
  if (keyboard_context != nullptr) {
        xkb_context_unref(keyboard_context);
    }
    keyboard_context = nullptr;
  if (display != nullptr) {
    static_cast<void>(wl_display_flush(display));
    wl_display_disconnect(display);
  }
  display = nullptr;
  wake_pipe[0] = -1;
  wake_pipe[1] = -1;
  wake_channel.reset();
}

std::shared_ptr<NativeWindow> Runtime::add(LinuxApplicationWindow entry, NativeWindow *owner, HostWindowId window_id,
                                           bool initial) {
  const std::shared_ptr<NativeWindow> window =
      gui_forms::detail::make_library_shared<NativeWindow>(*this, std::move(entry), owner);
  (*window).window_id = window_id;
  (*window).initial = initial;
  windows.push_back(window);
  // A refused attach takes the window out of the run's table again before
  // the exception leaves (as the X11 host's).
  try {
    (*window).attach();
  } catch (...) {
    const std::vector<std::shared_ptr<NativeWindow>>::iterator listed =
        std::find(windows.begin(), windows.end(), window);
    if (listed != windows.end()) {
            windows.erase(listed);
        }
        throw;
  }
  return window;
}

void Runtime::report_activation() {
  if (!windowing) {
        return;
    }
    bool any = false;
  for (std::size_t index = 0; index < windows.size(); ++index) {
        if (!(*windows[index]).closed && (*windows[index]).activated) {
            any = true;
        }
    }
    if (any) {
        ever_activated = true;
    }
    if (ever_activated) {
        (*windowing).report_application_active(any);
    }
}

void Runtime::reclaim() {
  for (std::size_t index = windows.size(); index > 0; --index) {
    const NativeWindow &window = *windows[index - 1];
    if (window.initial || !window.closed) {
            continue;
        }
        // A window that still owns an open one stays until that one closes:
    // the owned window reads its owner.
    bool owns_open = false;
    for (std::size_t other = 0; other < windows.size(); ++other) {
            owns_open = owns_open || ((*windows[other]).owner == &window && !(*windows[other]).closed);
        }
        if (owns_open) {
            continue;
        }
        windows.erase(windows.begin() + static_cast<std::ptrdiff_t>(index - 1));
  }
}

std::uint64_t Runtime::event_time_nanoseconds(std::uint32_t milliseconds) noexcept {
  // Event times wrap every 49.7 days; a value far below the last is the
  // wrap, not a step back.
  if (event_time_seen && milliseconds < last_event_time && last_event_time - milliseconds > 0x80000000U) {
        event_time_wraps = event_time_wraps + 1U;
    }
    event_time_seen = true;
  last_event_time = milliseconds;
  const std::uint64_t unwrapped = (event_time_wraps << 32U) | milliseconds;
  const std::uint64_t mapped = event_clock.map(unwrapped * 1'000'000U, now_nanoseconds());
  return mapped;
}

std::int32_t Runtime::largest_output_scale() const noexcept {
  std::int32_t largest = 1;
  for (std::size_t index = 0; index < outputs.size(); ++index) {
        largest = std::max(largest, (*outputs[index]).scale);
    }
    return largest;
}

const Output *Runtime::output(wl_output *proxy) const noexcept {
  for (std::size_t index = 0; index < outputs.size(); ++index) {
        if ((*outputs[index]).output == proxy) {
            return outputs[index].get();
        }
    }
    return nullptr;
}

void Runtime::query_monitors(HostMonitorResult &result) const {
  result.status = {};
  result.monitors.clear();
  for (std::size_t index = 0; index < outputs.size() && result.monitors.size() < 64U; ++index) {
    const Output &output = *outputs[index];
    if (!output.done || output.mode_width <= 0 || output.mode_height <= 0) {
            continue;
        }
        // The mode is in device pixels before the output's transform; the
    // position is the compositor's layout (logical on every compositor
    // with xdg-output semantics, and on Weston).
    const bool turned = (output.transform % 2) == 1;
    const double width = static_cast<double>(turned ? output.mode_height : output.mode_width);
    const double height = static_cast<double>(turned ? output.mode_width : output.mode_height);
    const double scale = static_cast<double>(std::max(1, output.scale));
    HostMonitor monitor;
    monitor.id = "wayland-output-" + std::to_string(output.name);
    monitor.frame = Rect{static_cast<double>(output.x), static_cast<double>(output.y), width / scale, height / scale};
    // Wayland publishes no work area: panels are the compositor's.
    monitor.work_area = monitor.frame;
    monitor.scale = scale;
    monitor.primary = result.monitors.empty();
    result.monitors.push_back(std::move(monitor));
  }
  if (!result.monitors.empty()) {
        return;
    }
    // No output described yet: one nominal monitor.
  HostMonitor fallback;
  fallback.id = "wayland-output";
  fallback.frame = Rect{0.0, 0.0, 1920.0, 1080.0};
  fallback.work_area = fallback.frame;
  fallback.scale = 1.0;
  fallback.primary = true;
  result.monitors.push_back(std::move(fallback));
}

void Runtime::report_displays() {
  HostMonitorResult monitors;
  query_monitors(monitors);
  if (monitors.monitors == device_monitors) {
        return;
    }
    device_monitors = monitors.monitors;
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t index = 0; index < snapshot.size(); ++index) {
    NativeWindow &window = *snapshot[index];
    if (!window.session || window.closed) {
            continue;
        }
        static_cast<void>(window.dispatch(HostDisplayEvent{device_monitors}));
  }
}

bool Runtime::run_woken_work() {
  char bytes[128];
  while (::read(wake_pipe[0], bytes, sizeof(bytes)) > 0) {
  }
  std::deque<Action> queued;
  {
    const stxlib::ScopedLock guard((*actions).mutex);
    queued.swap((*actions).pending);
  }
  for (std::size_t index = 0; index < queued.size(); ++index) {
    const std::shared_ptr<NativeWindow> window = queued[index].window.lock();
    if (window) {
            (*window).action(queued[index].kind);
        }
    }
  const bool ran = !queued.empty();
  return ran;
}

RunWait Runtime::service_windows(int maximum_wait) {
  RunWait result{maximum_wait, false};
  int &wait = result.milliseconds;
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t index = 0; index < snapshot.size(); ++index) {
    NativeWindow &window = *snapshot[index];
    window.update();
    if (window.closed) {
            continue;
        }
        // A touch contact's hold deadline is one more wake (and, once passed,
    // its context request).
    wait = shorter_wait(wait, window.touch_hold_service(now_nanoseconds()));
    // The live clock, while a live surface publishes and the compositor
    // is not holding the window's next frame.
    if ((*window.entry.model).has_live_surface_presentations() && !window.live_idle && !window.frame_pending) {
            wait = shorter_wait(wait, live_clock_milliseconds);
        }
        const stxlib::Optional<FrameTime> deadline = (*window.entry.model).next_wake();
    if (deadline.present()) {
            wait = shorter_wait(wait, milliseconds_until(*deadline.value()));
        }
        if (window.strip) {
      const stxlib::Optional<FrameTime> strip_deadline = (*window.strip).next_wake();
      if (strip_deadline.present()) {
                wait = shorter_wait(wait, milliseconds_until(*strip_deadline.value()));
            }
        }
  }
  // Key repeat is a deadline on this loop too.
  wait = shorter_wait(wait, service_key_repeat(now_nanoseconds()));
  for (std::size_t index = 0; index < snapshot.size(); ++index) {
        if (!(*snapshot[index]).closed) {
            result.active = true;
        }
    }
    return result;
}

void Runtime::wait_and_dispatch(int milliseconds) {
  // Events already queued are dispatched first: a read cannot be prepared
  // over them.
  while (wl_display_prepare_read(display) != 0) {
        check_connection(display, wl_display_dispatch_pending(display));
    }
    // The requests made this turn go out before the wait; a full socket
  // waits for room too.
  const int flushed = wl_display_flush(display);
  const bool full = flushed < 0 && errno == EAGAIN;
  if (flushed < 0 && !full) {
    wl_display_cancel_read(display);
    check_connection(display, -1);
  }
  std::array<pollfd, 2> waiting{};
  waiting[0].fd = wl_display_get_fd(display);
  waiting[0].events = static_cast<short>(POLLIN | (full ? POLLOUT : 0));
  waiting[1].fd = wake_pipe[0];
  waiting[1].events = POLLIN;
  // stxc-wait: host-bounded the wait ends at the earliest deadline the windows named, or at an event or a wake
  const int ready = ::poll(waiting.data(), waiting.size(), milliseconds);
  const bool readable = ready > 0 && (waiting[0].revents & (POLLIN | POLLERR | POLLHUP)) != 0;
  if (readable) {
        check_connection(display, wl_display_read_events(display));
    } else {
        wl_display_cancel_read(display);
    }
    check_connection(display, wl_display_dispatch_pending(display));
}

void Runtime::step(int maximum_wait) {
  // Woken work and the windows' service run application code: each goes
  // through the fail-fast boundary, as the X11 host's do. The listeners
  // that reach application code go through it one by one.
  const bool dispatched =
      gui_forms::detail::call_failing_fast("wayland.run_woken_work", &Runtime::run_woken_work, *this);
  check_connection(display, wl_display_dispatch_pending(display));
  const RunWait serviced =
      gui_forms::detail::call_failing_fast("wayland.service_windows", &Runtime::service_windows, *this, maximum_wait);
  if (!serviced.active) {
    static_cast<void>(wl_display_flush(display));
    return;
  }
  // Work that ran may have queued more: this turn reads without waiting.
  const int wait = dispatched ? 0 : serviced.milliseconds;
  wait_and_dispatch(wait);
}

// --- Windowing --------------------------------------------------------------

Windowing::Windowing(Runtime &runtime) : HostWindowing(wayland_capabilities()), runtime_(runtime) {}

NativeWindow *Windowing::native(HostWindowId window) noexcept {
  for (std::size_t index = 0; index < runtime_.windows.size(); ++index) {
    NativeWindow &candidate = *runtime_.windows[index];
    if (!candidate.closed && candidate.window_id == window) {
            return &candidate;
        }
    }
  return nullptr;
}

HostWindowAdmission Windowing::open(LinuxApplicationWindow entry, bool runtime) {
  HostWindowAdmission admission;
  if (!entry.model || entry.stable_id.empty()) {
    admission.status.error = HostServiceError::invalid_argument;
    return admission;
  }
  HostWindowId owner_id{};
  NativeWindow *owner = nullptr;
  if (!entry.owner_id.empty()) {
    const stxlib::Optional<HostWindowId> found = find(entry.owner_id);
    const HostWindowId *const found_id = found.value();
    owner = found_id != nullptr ? native(*found_id) : nullptr;
    if (owner == nullptr) {
      admission.status.error = HostServiceError::invalid_argument;
      return admission;
    }
    owner_id = *found_id;
  }
  const stxlib::Optional<HostPopupPlacement> popup = entry.popup;
  // An xdg_popup has a parent and never takes the keyboard from it (its
  // keys reach the owner, which routes them): a focus-taking popup, or one
  // without an owner, is refused, and the core shows it as an overlay in
  // its owner (NativePopupRefusal::host_refused).
  if (popup.present() && ((*popup.value()).focus == HostPopupFocus::takes_focus || owner == nullptr)) {
    admission.status.error = HostServiceError::unsupported;
    return admission;
  }
  const HostWindowKind kind = host_window_kind(owner_id.valid(), entry.tool_window, entry.floating, popup.present());
  const bool floating = host_window_kind_traits(kind).floating;
  HostWindowDescription description;
  description.stable_id = entry.stable_id;
  description.owner = owner_id;
  description.kind = kind;
  if (popup.present()) {
        description.transient = (*popup.value()).kind;
    }
    admission = admit(description);
  if (!admission.status.accepted()) {
        return admission;
    }
    const HostWindowId id = admission.window;
  const bool initially_visible = entry.options.initially_visible;
  if (floating) {
        entry.options.initially_visible = false;
    }
    std::shared_ptr<NativeWindow> window;
  try {
    window = runtime_.add(std::move(entry), owner, id, !runtime);
  } catch (...) {
    retire(id);
    if (!runtime) {
            throw;
        }
        admission.status.error = HostServiceError::backend_failure;
    admission.window = {};
    return admission;
  }
  if (!runtime) {
    window_created(id, initially_visible);
    return admission;
  }
  (*window).ready();
  report_native_frame(*window);
  window_created(id, initially_visible);
  return admission;
}

void Windowing::report_native_frame(NativeWindow &window) {
  if (window.closed || !live(window.window_id)) {
        return;
    }
    report_frame(window.window_id, window.frame());
}

bool Windowing::supports_popup_windows() const noexcept { return true; }
bool Windowing::supports_splash_windows() const noexcept { return true; }
bool Windowing::transient_windows_translucent() const noexcept { return false; }
bool Windowing::supports_modal_windows() const noexcept { return true; }

HostWindowFrameResult Windowing::frame_impl(HostWindowId window) {
  HostWindowFrameResult result;
  NativeWindow *found = native(window);
  if (found == nullptr) {
    result.status.error = HostServiceError::after_shutdown;
    return result;
  }
  result.frame = (*found).frame();
  return result;
}

HostServiceStatus Windowing::request_frame_impl(HostWindowId window, Rect content) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    const HostServiceStatus status = (*found).request_frame(content);
  if (status.accepted()) {
        report_native_frame(*found);
    }
    return status;
}

// Wayland tells a client the pointer only over its own surfaces: the
// position is known while the pointer is over one of the run's windows.
HostScreenPointResult Windowing::pointer_position_impl() {
  HostScreenPointResult result;
  const std::shared_ptr<NativeWindow> window =
      runtime_.seat ? (*runtime_.seat).pointer_window.lock() : std::shared_ptr<NativeWindow>{};
  if (!window || (*window).closed) {
    result.status.error = HostServiceError::unsupported;
    return result;
  }
  const Point origin = (*window).desktop_content_origin();
  const Point inside = (*runtime_.seat).pointer_position;
  const double strip = (*runtime_.seat).pointer_part == SurfacePart::strip ? FrameStrip::height : 0.0;
  result.position = DesktopLogicalPoint{origin.x + inside.x, origin.y + inside.y - strip};
  return result;
}

HostWindowAtResult Windowing::window_at_impl(DesktopLogicalPoint point) {
  HostWindowAtResult result;
  const std::shared_ptr<NativeWindow> window =
      runtime_.seat ? (*runtime_.seat).pointer_window.lock() : std::shared_ptr<NativeWindow>{};
  if (!window || (*window).closed || !live((*window).window_id)) {
        return result;
    }
    if ((*window).frame().outer.contains(Point{point.x, point.y})) {
        result.window = (*window).window_id;
    }
    return result;
}

// xdg-shell gives a client no stacking: the compositor raises a window on
// the user's input (xdg-activation is a later step).
HostServiceStatus Windowing::bring_to_front_impl(HostWindowId window) {
  if (native(window) == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    return {HostServiceError::unsupported};
}

HostServiceStatus Windowing::destroy_window_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    (*found).close(HostCloseReason::application, true);
  return {};
}

HostMonitorResult Windowing::query_monitors_impl() {
  HostMonitorResult result;
  query_monitors_into_impl(result);
  return result;
}

void Windowing::query_monitors_into_impl(HostMonitorResult &result) { runtime_.query_monitors(result); }

HostServiceStatus Windowing::show_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    (*found).action(ActionKind::show);
  return {};
}

HostServiceStatus Windowing::hide_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    (*found).action(ActionKind::hide);
  return {};
}

bool Windowing::owned_by(HostWindowId window, HostWindowId ancestor) const noexcept {
  HostWindowId current = window;
  for (std::size_t depth = 0; depth <= maximum_windows && current.valid(); ++depth) {
    if (current == ancestor) {
            return true;
        }
        const stxlib::Optional<HostWindowId> next = owner(current);
    if (next.absent()) {
            return false;
        }
        current = *next.value();
  }
  return false;
}

HostServiceStatus Windowing::run_modal_impl(HostWindowId window) {
  if (native(window) == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    std::vector<std::shared_ptr<NativeWindow>> blocked;
  blocked.reserve(runtime_.windows.size());
  for (std::size_t index = 0; index < runtime_.windows.size(); ++index) {
    const std::shared_ptr<NativeWindow> &candidate = runtime_.windows[index];
    NativeWindow &held = *candidate;
    if (held.closed || held.modal || held.outside_modality || !held.window_id.valid()) {
            continue;
        }
        if (owned_by(held.window_id, window)) {
            continue;
        }
        held.modal = true;
    blocked.push_back(candidate);
  }
  const HostWindowId main_window = primary();
  while (native(window) != nullptr && (!main_window.valid() || native(main_window) != nullptr)) {
    runtime_.step();
    runtime_.report_activation();
  }
  for (std::size_t index = 0; index < blocked.size(); ++index) {
        (*blocked[index]).modal = false;
    }
    return {};
}

HostWindowAdmission RunOpen::operator()(LinuxApplicationWindow entry) const {
  HostWindowAdmission refused;
  const std::shared_ptr<RunOpenState> state = owner.lock();
  if (!state || (*state).windowing == nullptr) {
    refused.status.error = HostServiceError::after_shutdown;
    return refused;
  }
  if ((*state).thread != stxlib::current_thread()) {
    refused.status.error = HostServiceError::wrong_thread;
    return refused;
  }
  const HostWindowAdmission admission = (*(*state).windowing).open(std::move(entry), true);
  return admission;
}

WindowingEndGuard::~WindowingEndGuard() {
  (*state_).windowing = nullptr;
  try {
    if ((*options_).windowing_ended) {
            (*options_).windowing_ended();
        }
    } catch (...) {
    // The runtime's handler does not throw; a program cannot reach here.
  }
  (*windowing_).shutdown();
}

// Not offered, against the X11 host: accessibility (AT-SPI over Wayland is
// a later step), drag and drop, clipboard images, sound cues, window
// ordering, transparent windows, compositor notifications, hosted content,
// pointer confinement and warps, relative motion and open_url.
HostCapabilities wayland_capabilities() {
  HostCapabilities capabilities{
      HostCapabilities::current_protocol_version, "linux-wayland",
      HostCapability::lifecycle | HostCapability::scale_notifications | HostCapability::frame_capture |
          HostCapability::monitor_geometry | HostCapability::occlusion | HostCapability::scheduled_wake |
          HostCapability::pointer_input | HostCapability::keyboard_input | HostCapability::pointer_capture |
          HostCapability::cursor | HostCapability::clipboard | HostCapability::dialogs |
          HostCapability::runtime_windows | HostCapability::window_frames | HostCapability::screen_pointer |
          HostCapability::window_at_point | HostCapability::transient_surfaces |
          HostCapability::opaque_transient_surfaces | HostCapability::window_state_reports,
      pc_key_map()};
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  const std::optional<HostLocale> locale = read_posix_locale();
  if (locale.has_value()) {
    capabilities.locale = *locale;
    capabilities.available = capabilities.available | HostCapability::locale;
  }
#endif
  return capabilities;
}

} // namespace gui_forms::host::wayland_detail

namespace gui_forms::host {

namespace {

// The connection connect_wayland_host opened and no run took yet.
std::atomic<wl_display *> &connected_wayland_display() noexcept {
  static std::atomic<wl_display *> display{nullptr};
  return display;
}

} // namespace

bool wayland_host_chosen() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
  return false;
#else
  const wayland_detail::LinuxHostChoice choice =
      wayland_detail::linux_host_choice(std::getenv("WAYLAND_DISPLAY"), std::getenv("GUI_FORMS_LINUX_HOST"));
  return choice == wayland_detail::LinuxHostChoice::wayland;
#endif
}

void connect_wayland_host() noexcept {
  if (connected_wayland_display().load(std::memory_order_relaxed) != nullptr) {
        return;
    }
    // stxc-wait: host-unbounded libwayland's connect to the compositor's socket, a local connect with no handshake
  wl_display *const opened = wl_display_connect(nullptr);
  connected_wayland_display().store(opened, std::memory_order_relaxed);
}

wl_display *take_wayland_connected_display() noexcept {
  wl_display *const held = connected_wayland_display().exchange(nullptr, std::memory_order_relaxed);
  return held;
}

void release_wayland_host() noexcept {
  wl_display *const held = take_wayland_connected_display();
  if (held != nullptr) {
        wl_display_disconnect(held);
    }
}

std::optional<std::int32_t> run_wayland_application(std::vector<LinuxApplicationWindow> &windows,
                                                    LinuxApplicationOptions &application,
                                                    const std::shared_ptr<gui_forms::detail::BundledFontSet> &fonts) {
  wl_display *display = take_wayland_connected_display();
  if (display == nullptr) {
        display = wl_display_connect(nullptr);
    }
    if (display == nullptr) {
        return std::nullopt;
    }
    const std::shared_ptr<wayland_detail::RunOpenState> open_state =
      gui_forms::detail::make_library_shared<wayland_detail::RunOpenState>();
  try {
    // The runtime owns the connection from here: its teardown disconnects.
    wayland_detail::Runtime runtime(display);
    runtime.initialize();
    if (!runtime.usable()) {
      std::cerr << "GUI.Forms Wayland host: the compositor lacks wl_compositor 4, wl_shm or xdg_wm_base; "
                   "using X11\n";
      return std::nullopt;
    }
    runtime.fonts = fonts;
    runtime.windowing = std::make_unique<wayland_detail::Windowing>(runtime);
    const wayland_detail::WindowingEndGuard end_guard{open_state.get(), &application, runtime.windowing.get()};
    (*open_state).windowing = runtime.windowing.get();
    if (application.windowing_ready) {
            application.windowing_ready(*runtime.windowing, wayland_detail::RunOpen{open_state});
        }
        // Owners first; a cycle or an unknown owner leaves windows unopened.
    std::vector<bool> opened(windows.size(), false);
    std::size_t remaining = windows.size();
    bool progress = true;
    while (remaining > 0 && progress) {
      progress = false;
      for (std::size_t index = 0; index < windows.size(); ++index) {
        if (opened[index]) {
                    continue;
                }
                if (!windows[index].owner_id.empty() && (*runtime.windowing).find(windows[index].owner_id).absent()) {
                    continue;
                }
                const HostWindowAdmission admission = (*runtime.windowing).open(std::move(windows[index]), false);
        if (!admission.status.accepted()) {
                    return 2;
                }
                opened[index] = true;
        --remaining;
        progress = true;
      }
    }
    if (remaining > 0) {
            return 2;
        }
        (*runtime.windowing).mark_started();
    for (std::size_t index = 0; index < runtime.windows.size(); ++index) {
            (*runtime.windows[index]).ready();
        }
        bool primary_open = true;
    while (primary_open) {
      runtime.step();
      runtime.report_activation();
      runtime.reclaim();
      primary_open = false;
      for (std::size_t index = 0; index < runtime.windows.size(); ++index) {
        const wayland_detail::NativeWindow &window = *runtime.windows[index];
        if (!window.closed && window.entry.owner_id.empty() && !window.entry.tool_window) {
                    primary_open = true;
                }
            }
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // A requested capture that was never saved fails the process.
    for (std::size_t index = 0; index < runtime.windows.size(); ++index) {
      const wayland_detail::NativeWindow &window = *runtime.windows[index];
      if (!window.entry.options.capture_path.empty() && !window.frame_capture_saved) {
                return 6;
            }
        }
#endif
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "GUI.Forms Wayland host: " << error.what() << '\n';
    return 1;
  }
}

} // namespace gui_forms::host

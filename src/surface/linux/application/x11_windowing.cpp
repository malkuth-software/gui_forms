// Application-scope windowing on X11 (stage DK phase W0, decisions 6 and 7).
// The X desktop is in device pixels; desktop logical units map through each
// monitor's scale (desktop_coordinates.hpp, Runtime::device_monitors).
#include "linux_host_internal.hpp"
#include "../services/x11_foreign_window.hpp"

#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stxlib/threads.hpp>
#if defined(GUI_FORMS_HAVE_XRANDR)
#include <X11/extensions/Xrandr.h>
#endif

#include <stxlib/optional.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace gui_forms::host::linux_detail {
namespace {
// One of the run's windows by the root child that holds it.
struct OwnTopLevel final {
  ::Window top_level{};
  HostWindowId window{};
  const NativeWindow *native{};
};
} // namespace

X11Windowing::X11Windowing(Runtime &runtime)
    : HostWindowing(linux_capabilities()), runtime_(runtime) {}

NativeWindow *X11Windowing::native(HostWindowId window) noexcept {
  for (std::size_t i = 0; i < runtime_.windows.size(); ++i) {
    NativeWindow &candidate = *runtime_.windows[i];
    if (!candidate.closed && candidate.window_id == window) {
            return &candidate;
        }
    }
  return nullptr;
}

HostWindowAdmission X11Windowing::open(LinuxApplicationWindow entry,
                                       bool runtime) {
  HostWindowAdmission admission;
  if (!entry.model || entry.stable_id.empty()) {
    admission.status.error = HostServiceError::invalid_argument;
    return admission;
  }
  HostWindowId owner_id{};
  ::Window owner_xid = 0;
  if (!entry.owner_id.empty()) {
    const stxlib::Optional<HostWindowId> found = find(entry.owner_id);
    const HostWindowId *const found_id = found.value();
    NativeWindow *owner = found_id != nullptr ? native(*found_id) : nullptr;
    if (owner == nullptr) {
      admission.status.error = HostServiceError::invalid_argument;
      return admission;
    }
    owner_id = *found_id;
    owner_xid = (*owner).xid;
  }
  const stxlib::Optional<HostPopupPlacement> popup = entry.popup;
  // An override-redirect window never receives the keyboard focus from a
  // window manager, so a focus-taking popup is not offered: the core shows
  // it as an overlay in its owner instead (NativePopupRefusal::host_refused).
  if (popup.present() && ((*popup.value())).focus == HostPopupFocus::takes_focus) {
    admission.status.error = HostServiceError::unsupported;
    return admission;
  }
  const HostWindowKind kind =
      host_window_kind(owner_id.valid(), entry.tool_window, entry.floating, popup.present());
  const bool floating = host_window_kind_traits(kind).floating;
  HostWindowDescription description;
  description.stable_id = entry.stable_id;
  description.owner = owner_id;
  description.kind = kind;
  if (popup.present()) {
        description.transient = ((*popup.value())).kind;
    }
    admission = admit(description);
  if (!admission.status.accepted()) {
        return admission;
    }
    const HostWindowId id = admission.window;
  // Every window is created unmapped: window_created says whether this
  // adapter maps it (below), and a floating window the floating policy maps.
  const bool initially_visible = entry.options.initially_visible;
  entry.options.initially_visible = false;
    std::shared_ptr<NativeWindow> window;
  try {
    window = runtime_.add(std::move(entry), owner_xid, id, !runtime);
  } catch (...) {
    retire(id);
    if (!runtime) {
            throw;
        }
        admission.status.error = HostServiceError::backend_failure;
    admission.window = {};
    return admission;
  }
  // A popup is where the program put it, before it is first mapped.
  if (popup.present()) {
    const Rect content{((*popup.value())).origin.x, ((*popup.value())).origin.y, (*window).size().width,
                       (*window).size().height};
    static_cast<void>((*window).request_frame(content));
  }
  if (runtime) {
    (*window).ready();
    report_native_frame(*window);
  }
  // The first show, through the first-frame gate (NativeWindow::action);
  // map_for_show confirms it when the window is mapped.
  if (window_created(id, initially_visible) && !floating) {
    (*window).action(ActionKind::show);
  }
  return admission;
}

bool X11Windowing::supports_popup_windows() const noexcept {
  const bool available = static_cast<bool>(runtime_.compositor);
  return available;
}

bool X11Windowing::transient_windows_translucent() const noexcept {
  if (!runtime_.compositor) {
        return false;
    }
    const bool alpha = (*runtime_.compositor).argb().found && (*runtime_.compositor).compositor_present();
  return alpha;
}

bool X11Windowing::supports_splash_windows() const noexcept {
  const bool splash = supports_popup_windows();
  return splash;
}

HostServiceStatus X11Windowing::show_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    (*found).action(ActionKind::show);
  // Put a window the policy hid back where it was.
  if ((*found).hidden_content.has_value()) {
    const Rect content = *(*found).hidden_content;
    (*found).hidden_content.reset();
    static_cast<void>((*found).request_frame(content));
  }
  return {};
}

HostServiceStatus X11Windowing::hide_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    if ((*found).visible) {
        (*found).hidden_content = (*found).frame().content;
    }
    (*found).action(ActionKind::hide);
  return {};
}

void X11Windowing::report_native_frame(NativeWindow &window) {
  if (window.closed || !live(window.window_id)) {
        return;
    }
    report_frame(window.window_id, window.frame());
}

HostWindowFrameResult X11Windowing::frame_impl(HostWindowId window) {
  HostWindowFrameResult result;
  NativeWindow *found = native(window);
  if (found == nullptr) {
    result.status.error = HostServiceError::after_shutdown;
    return result;
  }
  result.frame = (*found).frame();
  return result;
}

HostServiceStatus X11Windowing::request_frame_impl(HostWindowId window,
                                                   Rect content) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    // The window manager answers with ConfigureNotify on a later event, which
  // reports the frame it actually chose.
  const HostServiceStatus status = (*found).request_frame(content);
  return status;
}

HostScreenPointResult X11Windowing::pointer_position_impl() {
  HostScreenPointResult result;
  Display *display = runtime_.display;
  ::Window root_return{};
  ::Window child{};
  int root_x{};
  int root_y{};
  int window_x{};
  int window_y{};
  unsigned mask{};
  const Bool same_screen =
      XQueryPointer(display, DefaultRootWindow(display), &root_return, &child,
                    &root_x, &root_y, &window_x, &window_y, &mask);
  if (!same_screen) {
    // The pointer is on another X screen; this host uses the default one.
    result.status.error = HostServiceError::unsupported;
    return result;
  }
  result.position = desktop_logical_point(
      runtime_.device_monitors,
      DesktopDevicePoint{static_cast<double>(root_x), static_cast<double>(root_y)});
  return result;
}

::Window X11Windowing::top_level(::Window window) const {
  Display *display = runtime_.display;
  const ::Window root = DefaultRootWindow(display);
  ::Window current = window;
  // Above the client the parents are the window manager's frames, which it
  // may destroy between the round trip that named one and the one that
  // queries it: BadWindow for any of them is absorbed, XQueryTree then
  // fails and the walk ends at the last window it read (audit 2026-12-20
  // L05-002: outside a scope Xlib's default handler ended the process).
  const linux_detail::ForeignWindowScope frame_walk(display, root, linux_detail::ForeignWindowErrors::any_bad_window);
  // Window managers reparent at most a few levels deep; the bound stops a
  // malformed tree from looping.
  for (unsigned depth = 0; depth < 16U; ++depth) {
    ::Window root_return{};
    ::Window parent{};
    ::Window *children = nullptr;
    unsigned count{};
    if (!XQueryTree(display, current, &root_return, &parent, &children, &count)) {
            return current;
        }
        if (children != nullptr) {
            XFree(children);
        }
        if (parent == root || parent == 0) {
            return current;
        }
        current = parent;
  }
  return current;
}

HostWindowAtResult X11Windowing::window_at_impl(DesktopLogicalPoint point) {
  HostWindowAtResult result;
  Display *display = runtime_.display;
  const ::Window root = DefaultRootWindow(display);
  // The point on the device desktop, where the root's children are.
  double point_scale = 1.0;
  const DesktopDevicePoint device = desktop_device_point(runtime_.device_monitors, point, point_scale);
  // The run's windows by the root child that holds each (bounded by the
  // windowing table).
  std::vector<OwnTopLevel> own;
  own.reserve(HostWindowing::maximum_windows);
  for (std::size_t i = 0; i < runtime_.windows.size(); ++i) {
    const NativeWindow &candidate = *runtime_.windows[i];
    if (candidate.closed || !live(candidate.window_id)) {
            continue;
        }
        own.push_back({top_level(candidate.xid), candidate.window_id, &candidate});
  }
  ::Window root_return{};
  ::Window parent{};
  ::Window *children = nullptr;
  unsigned count{};
  // Every child is another client's window, any of which may be destroyed
  // between the tree read and its attribute read: BadWindow for any of them
  // is absorbed, and XGetWindowAttributes then reports failure
  // (A-gf-host-01-F2).
  const linux_detail::ForeignWindowScope foreign_children(display, root,
                                                          linux_detail::ForeignWindowErrors::any_bad_window);
  if (!XQueryTree(display, root, &root_return, &parent, &children, &count)) {
    result.status.error = HostServiceError::backend_failure;
    return result;
  }
  // XQueryTree lists the root's children from the bottom of the stack to
  // the top; the first viewable one containing the point decides.
  for (unsigned index = count; index > 0; --index) {
    const ::Window child = children[index - 1U];
    XWindowAttributes attributes{};
    if (!XGetWindowAttributes(display, child, &attributes)) {
            continue;
        }
        if (attributes.map_state != IsViewable || attributes.c_class == InputOnly) {
            continue;
        }
        const Rect bounds{static_cast<double>(attributes.x),
                      static_cast<double>(attributes.y),
                      static_cast<double>(attributes.width + 2 * attributes.border_width),
                      static_cast<double>(attributes.height + 2 * attributes.border_width)};
    // Device bounds against the device point.
    if (!bounds.contains(Point{device.x, device.y})) {
            continue;
        }
        for (std::size_t i = 0; i < own.size(); ++i) {
      if (own[i].top_level == child) {
        result.window = own[i].window;
        break;
      }
    }
    break;
  }
  if (children != nullptr) {
        XFree(children);
    }
    return result;
}

HostServiceStatus X11Windowing::bring_to_front_impl(HostWindowId window) {
  NativeWindow *target = native(window);
  if (target == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    Display *display = runtime_.display;
  const ::Window root = DefaultRootWindow(display);
  const ::Window target_top = top_level((*target).xid);
  std::vector<OwnTopLevel> others;
  others.reserve(HostWindowing::maximum_windows);
  for (std::size_t i = 0; i < runtime_.windows.size(); ++i) {
    const NativeWindow &candidate = *runtime_.windows[i];
    if (candidate.closed || &candidate == target) {
            continue;
        }
        others.push_back({top_level(candidate.xid), candidate.window_id, &candidate});
  }
  // The run's topmost other window, by the stacking order of root children.
  ::Window root_return{};
  ::Window parent{};
  ::Window *children = nullptr;
  unsigned count{};
  const linux_detail::ForeignWindowScope foreign_children(display, root,
                                                          linux_detail::ForeignWindowErrors::any_bad_window);
  if (!XQueryTree(display, root, &root_return, &parent, &children, &count)) {
        return {HostServiceError::backend_failure};
    }
    ::Window sibling = 0;
  bool target_is_topmost = false;
  for (unsigned index = count; index > 0 && sibling == 0 && !target_is_topmost;
       --index) {
    const ::Window child = children[index - 1U];
    if (child == target_top) {
      target_is_topmost = true;
      break;
    }
    for (std::size_t i = 0; i < others.size(); ++i) {
      if (others[i].top_level == child) {
        sibling = (*others[i].native).xid;
        break;
      }
    }
  }
  if (children != nullptr) {
        XFree(children);
    }
    if (target_is_topmost || sibling == 0) {
        return {};
    }
    // ICCCM 4.1.5: a restack of a top-level window goes through the window
  // manager; XReconfigureWMWindow sends the synthetic request when the
  // window is reparented. The window manager may decline it.
  XWindowChanges changes{};
  changes.sibling = sibling;
  changes.stack_mode = Above;
  if (!XReconfigureWMWindow(display, (*target).xid, DefaultScreen(display),
                            CWSibling | CWStackMode, &changes)) {
        return {HostServiceError::backend_failure};
    }
    XFlush(display);
  return {};
}

bool X11Windowing::supports_modal_windows() const noexcept { return true; }

bool X11Windowing::owned_by(HostWindowId window,
                            HostWindowId ancestor) const noexcept {
  // Ownership chains are at most maximum_windows long.
  HostWindowId current = window;
  for (std::size_t depth = 0; depth <= maximum_windows && current.valid();
       ++depth) {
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

HostServiceStatus X11Windowing::run_modal_impl(HostWindowId window) {
  if (native(window) == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    // The windows this call marks modal, fixed here: a window opened during
  // the loop keeps its own state. Shared pointers keep each one reachable
  // for the restore even if it closes during the loop (Runtime::reclaim
  // does not run inside the loop). Capacity: one entry per window.
  std::vector<std::shared_ptr<NativeWindow>> blocked;
  blocked.reserve(runtime_.windows.size());
  for (std::size_t i = 0; i < runtime_.windows.size(); ++i) {
    const std::shared_ptr<NativeWindow> &candidate = runtime_.windows[i];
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
  const stxlib::Optional<HostWindowId> owner_held = owner(window);
  const HostWindowId *const owner_id = owner_held.value();
  // The outer loop ends when the primary window closes; the nested loop
  // ends then too, so the outer one sees it.
  const HostWindowId main_window = primary();
  while (native(window) != nullptr &&
         (!main_window.valid() || native(main_window) != nullptr)) {
    runtime_.step();
    runtime_.report_activation();
  }
  for (std::size_t i = 0; i < blocked.size(); ++i) {
        (*blocked[i]).modal = false;
    }
    // The keyboard goes back to a shown owner; its FocusIn reactivates it,
  // which gives its last focused control focus again
  // (SurfaceRoot::restore_focus).
  NativeWindow *const owner_native = owner_id != nullptr ? native(*owner_id) : nullptr;
  if (owner_native != nullptr && !(*owner_native).closed && (*owner_native).visible) {
    // visible follows MapNotify and UnmapNotify, so it can be one round trip
    // stale: a BadMatch is absorbed rather than ending the process
    // (A-gf-host-01-F1). The scope synchronizes on leaving.
    const linux_detail::ForeignWindowScope focus_errors(runtime_.display, (*owner_native).xid,
                                                        linux_detail::ForeignWindowErrors::input_focus);
    XSetInputFocus(runtime_.display, (*owner_native).xid, RevertToParent, CurrentTime);
  }
  return {};
}

HostServiceStatus X11Windowing::destroy_window_impl(HostWindowId window) {
  NativeWindow *found = native(window);
  if (found == nullptr) {
        return {HostServiceError::after_shutdown};
    }
    // A forced close publishes the closed event and retires the identity; the
  // native window is released by Runtime::reclaim after this turn.
  (*found).close(HostCloseReason::application, true);
  return {};
}

HostMonitorResult X11Windowing::query_monitors_impl() {
  HostMonitorResult result;
  query_monitors_into_impl(result);
  return result;
}

// The monitors in desktop logical units, written into `result` in place: a
// repeated query reuses its storage.
void X11Windowing::query_monitors_into_impl(HostMonitorResult &result) {
  query_x11_monitors(runtime_, result);
  for (std::size_t i = 0; i < result.monitors.size(); ++i) {
        make_logical_monitor(result.monitors[i]);
    }
}

namespace {

// The first desktop's _NET_WORKAREA (EWMH: x, y, width, height per
// desktop), or nullopt where the window manager publishes none. One area
// covers every monitor, so each monitor's work area is its frame clipped
// to it.
std::optional<Rect> desktop_work_area(const Runtime &runtime) {
  Display *display = runtime.display;
  Atom type{};
  int format{};
  unsigned long count{};
  unsigned long remaining{};
  unsigned char *data = nullptr;
  std::optional<Rect> area{};
  if (XGetWindowProperty(display, DefaultRootWindow(display),
                         runtime.atom("_NET_WORKAREA"), 0, 4, False,
                         XA_CARDINAL, &type, &format, &count, &remaining,
                         &data) == Success &&
      type == XA_CARDINAL && format == 32 && count >= 4 && data != nullptr) {
    const long *values = reinterpret_cast<const long *>(data);
    const Rect published{static_cast<double>(values[0]),
                         static_cast<double>(values[1]),
                         static_cast<double>(values[2]),
                         static_cast<double>(values[3])};
    if (!published.empty()) {
            area = published;
        }
    }
  if (data != nullptr) {
        XFree(data);
    }
    return area;
}

// A monitor's work area: its frame within the desktop's work area, or the
// whole frame when they do not meet or there is none.
Rect monitor_work_area(Rect frame, const std::optional<Rect> &desktop) {
  if (!desktop) {
        return frame;
    }
    const Rect clipped = Rect::intersection(frame, *desktop);
  if (clipped.empty()) {
        return frame;
    }
    return clipped;
}

#if defined(GUI_FORMS_HAVE_XRANDR)
// The RandR 1.5 monitors (audit N66), written into `result`; false, with
// `result` untouched, where the server has no RandR 1.5 or reports no
// monitor. Ids are the monitors' names (DP-1, HDMI-A-1), or
// x11-monitor-<n> for an unnamed one; with no primary monitor the first
// one is primary. At most 64 monitors, the session's limit.
bool randr_monitors(const Runtime &runtime, const std::optional<Rect> &desktop,
                    HostMonitorResult &result) {
  Display *display = runtime.display;
  int event_base = 0;
  int error_base = 0;
  if (!XRRQueryExtension(display, &event_base, &error_base)) {
        return false;
    }
    int major = 0;
  int minor = 0;
  if (!XRRQueryVersion(display, &major, &minor)) {
        return false;
    }
    if (major < 1 || (major == 1 && minor < 5)) {
        return false;
    }
    int count = 0;
  XRRMonitorInfo *monitors = XRRGetMonitors(display, DefaultRootWindow(display), True, &count);
  if (monitors == nullptr) {
        return false;
    }
    if (count <= 0) {
    XRRFreeMonitors(monitors);
    return false;
  }
  const std::size_t used = std::min<std::size_t>(static_cast<std::size_t>(count), 64U);
  result.monitors.resize(used);
  bool primary_seen = false;
  for (std::size_t i = 0; i < used; ++i) {
    const XRRMonitorInfo &info = monitors[i];
    HostMonitor &monitor = result.monitors[i];
    char *name = info.name != None ? XGetAtomName(display, info.name) : nullptr;
    if (name != nullptr) {
      monitor.id.assign(name);
      XFree(name);
    } else {
      monitor.id.assign("x11-monitor-");
      monitor.id.append(std::to_string(i));
    }
    monitor.frame = Rect{static_cast<double>(info.x), static_cast<double>(info.y),
                         static_cast<double>(info.width), static_cast<double>(info.height)};
    monitor.work_area = monitor_work_area(monitor.frame, desktop);
    // X11 states one density, Xft.dpi, for the whole desktop (audit N66,
    // option a; docs/user/hosts-and-capabilities.md).
    monitor.scale = runtime.desktop_scale();
    monitor.primary = info.primary != 0 && !primary_seen;
    if (monitor.primary) {
            primary_seen = true;
        }
    }
  if (!primary_seen) {
        result.monitors.front().primary = true;
    }
    XRRFreeMonitors(monitors);
  return true;
}
#endif

} // namespace

void query_x11_monitors(const Runtime &runtime, HostMonitorResult &result) {
  result.status = {};
  const std::optional<Rect> desktop = desktop_work_area(runtime);
#if defined(GUI_FORMS_HAVE_XRANDR)
  if (randr_monitors(runtime, desktop, result)) {
        return;
    }
#endif
  // Without RandR: one record, the default screen.
  Display *display = runtime.display;
  const int screen = DefaultScreen(display);
  const Rect frame{0.0, 0.0, static_cast<double>(DisplayWidth(display, screen)),
                   static_cast<double>(DisplayHeight(display, screen))};
  result.monitors.resize(1U);
  HostMonitor &monitor = result.monitors.front();
  monitor.id.assign("x11-screen");
  monitor.frame = frame;
  monitor.work_area = desktop ? *desktop : frame;
  monitor.scale = runtime.desktop_scale();
  monitor.primary = true;
}

FrameInterval x11_refresh_period_at(Display *display, int x, int y) {
#if defined(GUI_FORMS_HAVE_XRANDR)
  XRRScreenResources *resources = XRRGetScreenResourcesCurrent(display, DefaultRootWindow(display));
  if (resources == nullptr) {
        return FrameInterval::zero();
    }
    // The mode of the first enabled CRTC containing the point.
  RRMode mode = None;
  for (int index = 0; index < (*resources).ncrtc && mode == None; ++index) {
    XRRCrtcInfo *crtc = XRRGetCrtcInfo(display, resources, (*resources).crtcs[index]);
    if (crtc == nullptr) {
            continue;
        }
        const bool inside = (*crtc).mode != None && x >= (*crtc).x && y >= (*crtc).y &&
                        x < (*crtc).x + static_cast<int>((*crtc).width) &&
                        y < (*crtc).y + static_cast<int>((*crtc).height);
    if (inside) {
            mode = (*crtc).mode;
        }
        XRRFreeCrtcInfo(crtc);
  }
  // Its rate: the pixel clock over the pixels a refresh scans, a double-
  // scanned mode scanning each line twice and an interlaced one half of
  // them.
  double hertz = 0.0;
  for (int index = 0; index < (*resources).nmode && mode != None; ++index) {
    const XRRModeInfo &info = (*resources).modes[index];
    if (info.id != mode) {
            continue;
        }
        double lines = static_cast<double>(info.vTotal);
    if ((info.modeFlags & RR_DoubleScan) != 0U) {
            lines = lines * 2.0;
        }
        if ((info.modeFlags & RR_Interlace) != 0U) {
            lines = lines / 2.0;
        }
        const double scanned = static_cast<double>(info.hTotal) * lines;
    if (scanned > 0.0) {
            hertz = static_cast<double>(info.dotClock) / scanned;
        }
        break;
  }
  XRRFreeScreenResources(resources);
  if (!(hertz >= 1.0 && hertz <= 1000.0)) {
        return FrameInterval::zero();
    }
    const FrameInterval period =
      std::chrono::duration_cast<FrameInterval>(std::chrono::duration<double>(1.0 / hertz));
  return period;
#else
  static_cast<void>(display);
  static_cast<void>(x);
  static_cast<void>(y);
  return FrameInterval::zero();
#endif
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
  const HostWindowAdmission admission =
      (*(*state).windowing).open(std::move(entry), true);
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

} // namespace gui_forms::host::linux_detail

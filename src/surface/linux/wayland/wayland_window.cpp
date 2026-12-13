// The Wayland host's windows (wayland_host_internal.hpp): shm buffers, the
// window's surface and its xdg-shell role, configures, scale, paint and
// present, the frame callbacks and presentation feedback that pace it, and
// the client-side title strip.
#include "../../../core/failure/fail_fast.hpp"
#include "wayland_host_internal.hpp"
#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../../core/host/frame_capture/frame_capture.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace gui_forms::host::wayland_detail {
namespace {

// The largest device side a buffer takes (wayland_buffer_extent's bound).
constexpr std::uint32_t maximum_buffer_side = 16384U;
// The client-side frame's resize grip outside the content and the corner
// length along each edge (logical units).
constexpr double strip_grip = 4.0;
constexpr double strip_corner = 12.0;
// The capsule's place in the strip: the surface window manager's defaults
// (SurfaceFrameTheme: 76 by 20, 6 from the controls end).
constexpr double strip_capsule_width = 76.0;
constexpr double strip_capsule_height = 20.0;
constexpr double strip_capsule_margin = 6.0;

// --- wl_buffer --------------------------------------------------------------

void buffer_release(void *data, wl_buffer *) noexcept { (*static_cast<ShmBuffer *>(data)).busy = false; }
const wl_buffer_listener buffer_listener{buffer_release};

// --- wl_surface -------------------------------------------------------------

void surface_entered(SurfaceTag &tag, wl_output *output) {
  if (tag.window == nullptr || tag.part != SurfacePart::content) {
        return;
    }
    NativeWindow &window = *tag.window;
  if (std::find(window.entered_outputs.begin(), window.entered_outputs.end(), output) == window.entered_outputs.end()) {
        window.entered_outputs.push_back(output);
    }
    window.nominal_rate_read = false;
  window.scale_inputs_changed();
}
void surface_left(SurfaceTag &tag, wl_output *output) {
  if (tag.window == nullptr || tag.part != SurfacePart::content) {
        return;
    }
    NativeWindow &window = *tag.window;
  const std::vector<wl_output *>::iterator found =
      std::find(window.entered_outputs.begin(), window.entered_outputs.end(), output);
  if (found == window.entered_outputs.end()) {
        return;
    }
    window.entered_outputs.erase(found);
  window.nominal_rate_read = false;
  window.scale_inputs_changed();
}
void surface_enter(void *data, wl_surface *, wl_output *output) noexcept {
  gui_forms::detail::call_failing_fast("wayland.surface_enter", &surface_entered, *static_cast<SurfaceTag *>(data),
                                       output);
}
void surface_leave(void *data, wl_surface *, wl_output *output) noexcept {
  gui_forms::detail::call_failing_fast("wayland.surface_leave", &surface_left, *static_cast<SurfaceTag *>(data),
                                       output);
}
#if defined(WL_SURFACE_PREFERRED_BUFFER_SCALE_SINCE_VERSION)
// wl_compositor is bound at version 4: these never come.
void surface_preferred_scale(void *, wl_surface *, std::int32_t) noexcept {}
void surface_preferred_transform(void *, wl_surface *, std::uint32_t) noexcept {}
const wl_surface_listener surface_listener{surface_enter, surface_leave, surface_preferred_scale,
                                           surface_preferred_transform};
#else
const wl_surface_listener surface_listener{surface_enter, surface_leave};
#endif

// --- xdg_surface, xdg_toplevel, xdg_popup -----------------------------------

void shell_surface_configure(void *data, xdg_surface *, std::uint32_t serial) noexcept {
  NativeWindow &window = *static_cast<NativeWindow *>(data);
  gui_forms::detail::call_failing_fast("wayland.surface_configure", &NativeWindow::surface_configure, window, serial);
}
const xdg_surface_listener shell_surface_listener{shell_surface_configure};

void toplevel_configure(void *data, xdg_toplevel *, std::int32_t width, std::int32_t height,
                        wl_array *states) noexcept {
  WaylandToplevelConfigure configure{};
  configure.width = width;
  configure.height = height;
  const std::uint32_t *const listed = static_cast<const std::uint32_t *>((*states).data);
  const std::size_t count = (*states).size / sizeof(std::uint32_t);
  for (std::size_t index = 0; index < count; ++index) {
    const std::uint32_t state = listed[index];
    if (state == XDG_TOPLEVEL_STATE_MAXIMIZED) {
            configure.maximized = true;
        } else if (state == XDG_TOPLEVEL_STATE_FULLSCREEN) {
            configure.fullscreen = true;
        } else if (state == XDG_TOPLEVEL_STATE_RESIZING) {
            configure.resizing = true;
        } else if (state == XDG_TOPLEVEL_STATE_ACTIVATED) {
            configure.activated = true;
        } else if (state >= 5U && state <= 8U) {
            // tiled_left, tiled_right, tiled_top, tiled_bottom (version 2).
      configure.tiled = true;
        } else if (state == 9U) {
            // suspended (version 6).
      configure.suspended = true;
        }
    }
  (*static_cast<NativeWindow *>(data)).toplevel_configure(configure);
}
void toplevel_closed(NativeWindow &window) { window.close(HostCloseReason::user); }
void toplevel_close(void *data, xdg_toplevel *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.toplevel_close", &toplevel_closed,
                                       *static_cast<NativeWindow *>(data));
}
void toplevel_bounds(void *, xdg_toplevel *, std::int32_t, std::int32_t) noexcept {}
void toplevel_capabilities(void *, xdg_toplevel *, wl_array *) noexcept {}
const xdg_toplevel_listener toplevel_listener{toplevel_configure, toplevel_close, toplevel_bounds,
                                              toplevel_capabilities};

void popup_configure(void *data, xdg_popup *, std::int32_t x, std::int32_t y, std::int32_t width,
                     std::int32_t height) noexcept {
  (*static_cast<NativeWindow *>(data)).popup_configure(x, y, width, height);
}
// The compositor dismissed the popup (a press outside it while it held the
// grab): the role goes, and the window closes.
void popup_dismissed(NativeWindow &window) {
  window.destroy_role();
  window.visible = false;
  window.close(HostCloseReason::user, true);
}
void popup_done(void *data, xdg_popup *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.popup_done", &popup_dismissed, *static_cast<NativeWindow *>(data));
}
void popup_repositioned(void *, xdg_popup *, std::uint32_t) noexcept {}
const xdg_popup_listener popup_listener{popup_configure, popup_done, popup_repositioned};

void decoration_configure(void *data, zxdg_toplevel_decoration_v1 *, std::uint32_t mode) noexcept {
  (*static_cast<NativeWindow *>(data)).decoration_mode(mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}
const zxdg_toplevel_decoration_v1_listener decoration_listener{decoration_configure};

void preferred_scale_changed(NativeWindow &window, std::uint32_t scale) {
  window.preferred_120ths = scale;
  window.scale_inputs_changed();
}
void fractional_preferred(void *data, wp_fractional_scale_v1 *, std::uint32_t scale) noexcept {
  gui_forms::detail::call_failing_fast("wayland.fractional_scale", &preferred_scale_changed,
                                       *static_cast<NativeWindow *>(data), scale);
}
const wp_fractional_scale_v1_listener fractional_listener{fractional_preferred};

// --- Pacing -----------------------------------------------------------------

void frame_callback_done(void *data, wl_callback *, std::uint32_t time) noexcept {
  NativeWindow &window = *static_cast<NativeWindow *>(data);
  gui_forms::detail::call_failing_fast("wayland.frame_done", &NativeWindow::frame_done, window, time);
}
const wl_callback_listener frame_listener{frame_callback_done};

void feedback_sync_output(void *, wp_presentation_feedback *, wl_output *) noexcept {}
void feedback_presented_on(PresentationFeedback &feedback, std::uint64_t presented, std::uint32_t refresh) {
  (*feedback.window).presented(&feedback, presented, refresh);
}
void feedback_presented(void *data, wp_presentation_feedback *, std::uint32_t seconds_high, std::uint32_t seconds_low,
                        std::uint32_t nanoseconds, std::uint32_t refresh, std::uint32_t, std::uint32_t,
                        std::uint32_t) noexcept {
  PresentationFeedback &feedback = *static_cast<PresentationFeedback *>(data);
  const std::uint64_t seconds = (static_cast<std::uint64_t>(seconds_high) << 32U) | seconds_low;
  const std::uint64_t presented = seconds * 1'000'000'000U + nanoseconds;
  gui_forms::detail::call_failing_fast("wayland.presented", &feedback_presented_on, feedback, presented, refresh);
}
void feedback_discarded(void *data, wp_presentation_feedback *) noexcept {
  PresentationFeedback &feedback = *static_cast<PresentationFeedback *>(data);
  (*feedback.window).feedback_finished(&feedback);
}
const wp_presentation_feedback_listener feedback_listener{feedback_sync_output, feedback_presented,
                                                          feedback_discarded};

// --- Helpers ----------------------------------------------------------------

[[nodiscard]] std::int32_t whole_units(double value) noexcept {
  const double rounded = std::round(value);
  if (!(rounded >= 1.0)) {
        return 1;
    }
    if (rounded > 1073741824.0) {
        return 1073741824;
    }
    return static_cast<std::int32_t>(rounded);
}

// Logical rectangles as device-pixel rectangles of `extent`: each scaled,
// widened to whole pixels and clipped; empty and non-finite ones dropped.
void device_rectangles(std::span<const Rect> rectangles, double scale, DeviceExtent extent,
                       std::vector<WaylandPixelRect> &device) {
  device.clear();
  const double width = static_cast<double>(extent.width);
  const double height = static_cast<double>(extent.height);
  for (std::size_t index = 0; index < rectangles.size(); ++index) {
    const Rect rectangle = rectangles[index];
    if (!rectangle.finite() || rectangle.empty()) {
            continue;
        }
        const double left = std::clamp(std::floor(rectangle.x * scale), 0.0, width);
    const double top = std::clamp(std::floor(rectangle.y * scale), 0.0, height);
    const double right = std::clamp(std::ceil(rectangle.right() * scale), 0.0, width);
    const double bottom = std::clamp(std::ceil(rectangle.bottom() * scale), 0.0, height);
    if (right <= left || bottom <= top) {
            continue;
        }
        device.push_back(WaylandPixelRect{static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                                      static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom)});
  }
}

// The xdg_toplevel.resize_edge value of an edge.
[[nodiscard]] std::uint32_t resize_edge_value(WaylandFrameEdge edge) noexcept {
  switch (edge) {
  case WaylandFrameEdge::top:
    return XDG_TOPLEVEL_RESIZE_EDGE_TOP;
  case WaylandFrameEdge::bottom:
    return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
  case WaylandFrameEdge::left:
    return XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
  case WaylandFrameEdge::top_left:
    return XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
  case WaylandFrameEdge::bottom_left:
    return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
  case WaylandFrameEdge::right:
    return XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
  case WaylandFrameEdge::top_right:
    return XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
  case WaylandFrameEdge::bottom_right:
    return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
  case WaylandFrameEdge::none:
    break;
  }
  return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
}

// The cursor over a resize edge.
[[nodiscard]] CursorKind edge_cursor(WaylandFrameEdge edge) noexcept {
  switch (edge) {
  case WaylandFrameEdge::top:
  case WaylandFrameEdge::bottom:
    return CursorKind::resize_vertical;
  case WaylandFrameEdge::left:
  case WaylandFrameEdge::right:
    return CursorKind::resize_horizontal;
  case WaylandFrameEdge::top_left:
  case WaylandFrameEdge::bottom_right:
    return CursorKind::resize_diagonal_down;
  case WaylandFrameEdge::top_right:
  case WaylandFrameEdge::bottom_left:
    return CursorKind::resize_diagonal_up;
  case WaylandFrameEdge::none:
    break;
  }
  return CursorKind::arrow;
}

// The program's name as the toplevel's application id (desktop files match
// it), or "gui-forms" without one.
[[nodiscard]] const char *application_id() noexcept {
  const char *name = program_invocation_short_name;
  if (name == nullptr || name[0] == '\0') {
        return "gui-forms";
    }
    return name;
}

// The window's title, published from the program's handle (title_ready),
// as the X11 host's: validated UTF-8, at most 64 KiB.
struct WindowTitle final {
  std::weak_ptr<NativeWindow> owner{};
  const stxlib::ThreadIdentity thread{stxlib::current_thread()};
  HostServiceStatus operator()(const std::string_view text) const {
    if (thread != stxlib::current_thread()) {
            return {HostServiceError::wrong_thread};
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
    if (!window || (*window).closed) {
            return {HostServiceError::after_shutdown};
        }
        try {
      if (text.size() > 65536U || text.find('\0') != std::string_view::npos || !validate_utf8(text).valid()) {
                return {HostServiceError::invalid_argument};
            }
            (*window).set_title(text);
      return {};
    } catch (...) {
      return {HostServiceError::backend_failure};
    }
  }
};

// The window's client size, from the program's handle (client_size_ready).
struct WindowClientSize final {
  std::weak_ptr<NativeWindow> owner{};
  const stxlib::ThreadIdentity thread{stxlib::current_thread()};
  HostServiceStatus operator()(const Size client_size) const {
    if (thread != stxlib::current_thread()) {
            return {HostServiceError::wrong_thread};
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
    if (!window || (*window).closed) {
            return {HostServiceError::after_shutdown};
        }
        try {
      NativeWindow &native = *window;
      if (!std::isfinite(client_size.width) || !std::isfinite(client_size.height) || client_size.width > 32768.0 ||
          client_size.height > 32768.0 || client_size.width < std::max(1.0, native.entry.options.minimum_size.width) ||
          client_size.height < std::max(1.0, native.entry.options.minimum_size.height)) {
                return {HostServiceError::invalid_argument};
            }
            const Point origin = native.desktop_content_origin();
      const HostServiceStatus status =
          native.request_frame(Rect{origin.x, origin.y, client_size.width, client_size.height});
      return status;
    } catch (...) {
      return {HostServiceError::backend_failure};
    }
  }
};

struct Closing final {
  NativeWindow *window;
  void operator()(HostCloseRequest &request) const {
    if ((*window).entry.options.close_request) {
            (*window).entry.options.close_request(request);
        }
    }
};
struct Dialog final {
  NativeWindow *window;
  HostDialogResult operator()(const HostDialogRequest &request) const {
    return (*(*window).services).show_dialog(request);
  }
};
struct ReadText final {
  NativeWindow *window;
  HostClipboardTextResult operator()() const { return (*(*window).services).read_clipboard_text(); }
};
struct WriteText final {
  NativeWindow *window;
  HostServiceStatus operator()(std::string_view text) const {
    return (*(*window).services).write_clipboard_text(text);
  }
};

// The strip's capsule command, for its strip.
struct StripCommand final {
  FrameStrip *strip;
  void operator()(const WindowCapsuleRequest &request) const { (*strip).command(request); }
};

void register_run_fonts(render::SkiaRaster &raster, const std::shared_ptr<gui_forms::detail::BundledFontSet> &fonts) {
  if (!fonts || !raster.register_bundled_fonts(fonts)) {
        throw std::runtime_error("Cannot load the bundled GUI.Forms fonts for the Wayland host");
    }
}

void release_window_model(gui_forms::Window &model) {
  model.set_dispatch_wake_handler({});
  model.set_live_surface_idle_wake_handler({});
  model.set_paint_wake_handler({});
  model.set_schedule_wake_handler({});
  model.set_text_metrics_provider(nullptr);
  model.set_framebuffer_painter(nullptr);
}

} // namespace

std::uint64_t now_nanoseconds() noexcept {
  const std::uint64_t now = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(FrameClock::now().time_since_epoch()).count());
  return now;
}

// --- ShmBuffer, SurfaceBuffers ----------------------------------------------

ShmBuffer::~ShmBuffer() { release(); }

bool ShmBuffer::create(wl_shm *shm, DeviceExtent size) {
  release();
  if (shm == nullptr || size.width == 0U || size.height == 0U || size.width > maximum_buffer_side ||
      size.height > maximum_buffer_side) {
        return false;
    }
    const std::size_t row = static_cast<std::size_t>(size.width) * 4U;
  const std::size_t total = row * static_cast<std::size_t>(size.height);
  // The memory is the process's own until the pool shares it; the
  // descriptor is closed once the pool holds it (libwayland duplicates a
  // descriptor it sends).
  const int descriptor = memfd_create("gui-forms-wayland-buffer", MFD_CLOEXEC);
  if (descriptor < 0) {
        return false;
    }
    if (ftruncate(descriptor, static_cast<off_t>(total)) != 0) {
    ::close(descriptor);
    return false;
  }
  void *const mapped = mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0);
  if (mapped == MAP_FAILED) {
    ::close(descriptor);
    return false;
  }
  pool_ = wl_shm_create_pool(shm, descriptor, static_cast<std::int32_t>(total));
  ::close(descriptor);
  pixels = static_cast<std::byte *>(mapped);
  bytes = total;
  if (pool_ == nullptr) {
    release();
    return false;
  }
  buffer = wl_shm_pool_create_buffer(pool_, 0, static_cast<std::int32_t>(size.width),
                                     static_cast<std::int32_t>(size.height), static_cast<std::int32_t>(row),
                                     WL_SHM_FORMAT_XRGB8888);
  if (buffer == nullptr) {
    release();
    return false;
  }
  wl_buffer_add_listener(buffer, &buffer_listener, this);
  stride = row;
  extent = size;
  busy = false;
  return true;
}

void ShmBuffer::release() noexcept {
  if (buffer != nullptr) {
        wl_buffer_destroy(buffer);
    }
    if (pool_ != nullptr) {
        wl_shm_pool_destroy(pool_);
    }
    if (pixels != nullptr) {
        munmap(pixels, bytes);
    }
    buffer = nullptr;
  pool_ = nullptr;
  pixels = nullptr;
  bytes = 0U;
  stride = 0U;
  extent = {};
  busy = false;
}

SurfaceBuffers::SurfaceBuffers() : owed_(capacity) {}

bool SurfaceBuffers::available(DeviceExtent extent) const noexcept {
  for (std::size_t index = 0; index < capacity; ++index) {
    if (!buffers_[index] || !(*buffers_[index]).busy) {
            return true;
        }
    }
  static_cast<void>(extent);
  return false;
}

bool SurfaceBuffers::attach(wl_shm *shm, wl_surface *surface, const std::byte *pixels, std::size_t row_bytes,
                            DeviceExtent extent, const std::vector<WaylandPixelRect> &presented) {
  if (pixels == nullptr || surface == nullptr || presented.empty()) {
        return false;
    }
    // A free buffer of this extent first (it owes the least), then a free or
  // empty slot remade at it.
  std::size_t chosen = capacity;
  for (std::size_t index = 0; index < capacity && chosen == capacity; ++index) {
    if (buffers_[index] && !(*buffers_[index]).busy && (*buffers_[index]).buffer != nullptr &&
        (*buffers_[index]).extent == extent) {
            chosen = index;
        }
    }
  for (std::size_t index = 0; index < capacity && chosen == capacity; ++index) {
    if (buffers_[index] && (*buffers_[index]).busy) {
            continue;
        }
        if (!buffers_[index]) {
            buffers_[index] = std::make_unique<ShmBuffer>();
        }
        if (!(*buffers_[index]).create(shm, extent)) {
            return false;
        }
        owed_[index] = WaylandBufferOwed{};
    chosen = index;
  }
  if (chosen == capacity) {
        return false;
    }
    ShmBuffer &buffer = *buffers_[chosen];
  wayland_buffer_copy_rectangles(owed_[chosen], presented, extent, copy_);
  for (std::size_t index = 0; index < copy_.size(); ++index) {
    const WaylandPixelRect rectangle = copy_[index];
    const std::int32_t right = std::min<std::int32_t>(rectangle.right, static_cast<std::int32_t>(extent.width));
    const std::int32_t bottom = std::min<std::int32_t>(rectangle.bottom, static_cast<std::int32_t>(extent.height));
    const std::int32_t left = std::max<std::int32_t>(rectangle.left, 0);
    const std::int32_t top = std::max<std::int32_t>(rectangle.top, 0);
    if (right <= left || bottom <= top) {
            continue;
        }
        const std::size_t offset = static_cast<std::size_t>(left) * 4U;
    const std::size_t length = static_cast<std::size_t>(right - left) * 4U;
    for (std::int32_t row = top; row < bottom; ++row) {
      const std::size_t source_row = static_cast<std::size_t>(row) * row_bytes;
      const std::size_t target_row = static_cast<std::size_t>(row) * buffer.stride;
      std::memcpy(buffer.pixels + target_row + offset, pixels + source_row + offset, length);
    }
  }
  wl_surface_attach(surface, buffer.buffer, 0, 0);
  for (std::size_t index = 0; index < presented.size(); ++index) {
    const WaylandPixelRect rectangle = presented[index];
    wl_surface_damage_buffer(surface, rectangle.left, rectangle.top, rectangle.right - rectangle.left,
                             rectangle.bottom - rectangle.top);
  }
  buffer.busy = true;
  wayland_note_present(owed_, chosen, presented);
  return true;
}

void SurfaceBuffers::release() noexcept {
  for (std::size_t index = 0; index < capacity; ++index) {
    if (buffers_[index]) {
            (*buffers_[index]).release();
        }
        owed_[index] = WaylandBufferOwed{};
  }
}

// --- NativeWindow -----------------------------------------------------------

NativeWindow::NativeWindow(Runtime &host, LinuxApplicationWindow source, NativeWindow *owning)
    : runtime(host), entry(std::move(source)), owner(owning) {
  role = entry.popup.present() ? SurfaceRole::popup : SurfaceRole::toplevel;
  if (entry.popup.present()) {
    const HostPopupPlacement &placement = *entry.popup.value();
    popup_origin = Point{placement.origin.x, placement.origin.y};
    splash = host_transient_is_splash(placement.kind);
    grabs = placement.kind == HostTransientKind::popup;
  }
  surface_scale = wayland_surface_scale(runtime.largest_output_scale(), 0U, runtime.viewporter != nullptr);
  const Size asked = entry.options.capture_size.present() ? (*entry.options.capture_size.value())
                                                          : entry.options.initial_size;
  content = Size{std::clamp(asked.width, 1.0, 16384.0 / surface_scale.scale),
                 std::clamp(asked.height, 1.0, 16384.0 / surface_scale.scale)};
  extent = gui_forms::detail::RasterExtent(
      wayland_buffer_extent(content, surface_scale),
      gui_forms::detail::PositiveFiniteScale::of(surface_scale.scale).value_or(gui_forms::detail::PositiveFiniteScale{}));
  toplevel_state.content = content;
  toplevel_state.floating_size = content;
  utility = entry.tool_window || entry.floating != HostWindowFloating::none;
  outside_modality = entry.outside_modality;
  tag = SurfaceTag{this, SurfacePart::content};
  surface = wl_compositor_create_surface(runtime.compositor);
  if (surface == nullptr) {
        throw std::runtime_error("Cannot create a Wayland surface");
    }
    wl_surface_add_listener(surface, &surface_listener, &tag);
  if (runtime.viewporter != nullptr) {
        viewport = wp_viewporter_get_viewport(runtime.viewporter, surface);
    }
    if (runtime.fractional_scale != nullptr) {
    fractional = wp_fractional_scale_manager_v1_get_fractional_scale(runtime.fractional_scale, surface);
    if (fractional != nullptr) {
            wp_fractional_scale_v1_add_listener(fractional, &fractional_listener, this);
        }
    }
  // A Splash takes no input: the pointer passes through it.
  if (splash) {
    wl_region *const nothing = wl_compositor_create_region(runtime.compositor);
    if (nothing != nullptr) {
      wl_surface_set_input_region(surface, nothing);
      wl_region_destroy(nothing);
    }
  }
  if (role == SurfaceRole::toplevel && runtime.subcompositor != nullptr) {
        strip = std::make_unique<FrameStrip>(*this, entry.options.title);
    }
    register_run_fonts(raster, runtime.fonts);
  (*entry.model).set_text_metrics_provider(&raster);
  (*entry.model).set_framebuffer_painter(&raster);
  (*entry.model).metrics().set_renderer("Skia CPU / STXlib text / Wayland", true);
  services = std::make_unique<Services>(*this);
  // The availability record (stage DP): the host copies each damage
  // rectangle into a buffer and damages it there.
  PresentationDeclaration declared;
  declared.contract_version = paint_contract_version;
  declared.extensions.partial_present = true;
  (*entry.model).declare_presentation(declared);
  session = std::make_unique<HostSession>(*entry.model, wayland_capabilities(), services.get());
  closing_token = (*session).closing().subscribe(Closing{this});
}

NativeWindow::~NativeWindow() {
  gui_forms::detail::call_failing_fast("wayland.release_window", &release_window_model, *entry.model);
  if (session) {
        (*session).shutdown();
    }
    destroy_role();
  strip.reset();
  if (fractional != nullptr) {
        wp_fractional_scale_v1_destroy(fractional);
    }
    if (viewport != nullptr) {
        wp_viewport_destroy(viewport);
    }
    if (surface != nullptr) {
        wl_surface_destroy(surface);
    }
    buffers.release();
}

HostDispatchResult NativeWindow::dispatch(HostEventPayload payload) {
  return (*session).dispatch({++sequence, now_nanoseconds(), std::move(payload)});
}

void NativeWindow::attach() {
  (*entry.model).set_dispatch_wake_handler(Wake{runtime.wake_channel});
  (*entry.model).set_paint_wake_handler(Wake{runtime.wake_channel});
  (*entry.model).set_schedule_wake_handler(Wake{runtime.wake_channel});
  (*entry.model).set_live_surface_idle_wake_handler(Wake{runtime.wake_channel});
  if (!dispatch(HostAttachEvent{size(), scale()}).accepted()) {
        throw std::runtime_error("Wayland host attach rejected");
    }
    // Unmapped until its first frame is committed.
  static_cast<void>(dispatch(HostOcclusionEvent{true}));
  if (entry.options.initially_visible) {
        action(ActionKind::show);
    }
}

void NativeWindow::ready() {
  const WindowAction show{weak_from_this(), runtime.actions, ActionKind::show};
  const WindowAction hide{weak_from_this(), runtime.actions, ActionKind::hide};
  const WindowAction close_window{weak_from_this(), runtime.actions, ActionKind::close};
  if (entry.options.host_ready) {
        entry.options.host_ready(Wake{runtime.wake_channel}, close_window, Dialog{this}, ReadText{this}, WriteText{this});
    }
    if (entry.options.full_screen_ready) {
        entry.options.full_screen_ready(WindowAction{weak_from_this(), runtime.actions, ActionKind::fullscreen});
    }
    if (entry.options.title_ready) {
        entry.options.title_ready(WindowTitle{weak_from_this()});
    }
    if (entry.options.client_size_ready) {
        entry.options.client_size_ready(WindowClientSize{weak_from_this()});
    }
    if (entry.options.visibility_ready) {
        entry.options.visibility_ready(show, hide);
    }
}

void NativeWindow::action(ActionKind kind) {
  if (closed) {
        return;
    }
    if (kind == ActionKind::close) {
    close(HostCloseReason::application);
    return;
  }
  if (kind == ActionKind::show) {
    // Paint first, then display: the role is made now, and the surface is
    // mapped by the first complete frame present() commits.
    visible = true;
    create_role();
    return;
  }
  if (kind == ActionKind::hide) {
    visible = false;
    destroy_role();
    return;
  }
  if (kind == ActionKind::fullscreen && toplevel != nullptr) {
    fullscreen_requested = toplevel_state.state != NativeWindowState::full_screen;
    if (fullscreen_requested) {
            xdg_toplevel_set_fullscreen(toplevel, nullptr);
        } else {
            xdg_toplevel_unset_fullscreen(toplevel);
        }
    }
}

void NativeWindow::set_title(std::string_view title) {
  entry.options.title = std::string(title);
  if (toplevel != nullptr) {
        xdg_toplevel_set_title(toplevel, entry.options.title.c_str());
    }
    if (strip) {
        (*strip).set_title(title);
    }
}

void NativeWindow::write_size_limits() {
  if (toplevel == nullptr) {
        return;
    }
    const Size minimum = minimum_size();
  const double strip_used = strip_allowed() ? FrameStrip::height : 0.0;
  xdg_toplevel_set_min_size(toplevel, minimum.width > 0.0 ? whole_units(minimum.width) : 0,
                            minimum.height > 0.0 ? whole_units(minimum.height + strip_used) : 0);
}

bool NativeWindow::strip_allowed() const noexcept {
  const bool allowed = strip != nullptr && !server_decorated && !borderless;
  return allowed;
}

xdg_positioner *NativeWindow::make_positioner() const {
  xdg_positioner *const positioner = xdg_wm_base_create_positioner(runtime.shell);
  if (positioner == nullptr) {
        return nullptr;
    }
    const NativeWindow &parent = *owner;
  const WaylandPopupPlacement placement = wayland_popup_placement(
      popup_origin, size(), parent.desktop_content_origin(), parent.content_in_geometry(), parent.geometry_size());
  xdg_positioner_set_size(positioner, placement.width, placement.height);
  xdg_positioner_set_anchor_rect(positioner, placement.anchor_x, placement.anchor_y, placement.anchor_width,
                                 placement.anchor_height);
  xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
  xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_offset(positioner, placement.offset_x, placement.offset_y);
  xdg_positioner_set_constraint_adjustment(positioner, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                                           XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
  return positioner;
}

void NativeWindow::create_role() {
  if (closed || shell_surface != nullptr || surface == nullptr) {
        return;
    }
    // A popup needs its parent's role: one whose parent is hidden waits
  // unmapped until it is shown again.
  if (role == SurfaceRole::popup && (owner == nullptr || (*owner).shell_surface == nullptr)) {
        return;
    }
    configured = false;
  owed_ack.reset();
  toplevel_pending = false;
  grabbed = false;
  shell_surface = xdg_wm_base_get_xdg_surface(runtime.shell, surface);
  if (shell_surface == nullptr) {
        return;
    }
    xdg_surface_add_listener(shell_surface, &shell_surface_listener, this);
  if (role == SurfaceRole::toplevel) {
    toplevel = xdg_surface_get_toplevel(shell_surface);
    xdg_toplevel_add_listener(toplevel, &toplevel_listener, this);
    if (owner != nullptr && (*owner).toplevel != nullptr) {
            xdg_toplevel_set_parent(toplevel, (*owner).toplevel);
        }
        xdg_toplevel_set_title(toplevel, entry.options.title.c_str());
    xdg_toplevel_set_app_id(toplevel, application_id());
    write_size_limits();
    if (chrome_window_state == FormWindowState::maximized) {
            xdg_toplevel_set_maximized(toplevel);
        }
        if (fullscreen_requested) {
            xdg_toplevel_set_fullscreen(toplevel, nullptr);
        }
        // Server-side decorations where the compositor offers them; the mode
    // it chooses arrives before the surface's configure.
    if (runtime.decorations != nullptr && !borderless) {
      decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(runtime.decorations, toplevel);
      if (decoration != nullptr) {
        zxdg_toplevel_decoration_v1_add_listener(decoration, &decoration_listener, this);
        zxdg_toplevel_decoration_v1_set_mode(decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
      }
    }
  } else {
    xdg_positioner *const positioner = make_positioner();
    if (positioner == nullptr) {
      destroy_role();
      return;
    }
    popup = xdg_surface_get_popup(shell_surface, (*owner).shell_surface, positioner);
    xdg_positioner_destroy(positioner);
    xdg_popup_add_listener(popup, &popup_listener, this);
    // A menu grabs the seat with the press that opened it, so a press
    // elsewhere dismisses it (popup_done). xdg-shell lets a popup grab only
    // over a toplevel or a grabbing popup.
    const bool parent_grants = (*owner).role == SurfaceRole::toplevel || (*owner).grabbed;
    if (grabs && parent_grants && runtime.seat && (*runtime.seat).input_serial != 0U) {
      xdg_popup_grab(popup, (*runtime.seat).seat, (*runtime.seat).input_serial);
      grabbed = true;
    }
  }
  // The first commit carries no buffer: the compositor answers with the
  // configure the first frame is painted for.
  wl_surface_commit(surface);
}

void NativeWindow::destroy_role() noexcept {
  // xdg-shell destroys popups topmost first: this window's own popups go
  // before it.
  for (std::size_t index = 0; index < runtime.windows.size(); ++index) {
    NativeWindow &child = *runtime.windows[index];
    if (&child != this && child.owner == this && child.role == SurfaceRole::popup && child.shell_surface != nullptr) {
            child.destroy_role();
        }
    }
  if (frame_callback != nullptr) {
        wl_callback_destroy(frame_callback);
    }
    frame_callback = nullptr;
  frame_pending = false;
  for (std::size_t index = 0; index < feedback.size(); ++index) {
        wp_presentation_feedback_destroy((*feedback[index]).feedback);
    }
    feedback.clear();
  if (strip) {
        (*strip).destroy_surface();
    }
    if (decoration != nullptr) {
        zxdg_toplevel_decoration_v1_destroy(decoration);
    }
    decoration = nullptr;
  if (popup != nullptr) {
        xdg_popup_destroy(popup);
    }
    popup = nullptr;
  if (toplevel != nullptr) {
        xdg_toplevel_destroy(toplevel);
    }
    toplevel = nullptr;
  const bool had_role = shell_surface != nullptr;
  if (shell_surface != nullptr) {
        xdg_surface_destroy(shell_surface);
    }
    shell_surface = nullptr;
  // A surface given a new xdg_surface must hold no buffer.
  if (had_role && surface != nullptr) {
    wl_surface_attach(surface, nullptr, 0, 0);
    wl_surface_commit(surface);
  }
  configured = false;
  owed_ack.reset();
  grabbed = false;
  applied_geometry = WaylandPixelRect{};
  opaque_size = Size{};
  const bool was_mapped = mapped;
  mapped = false;
  if (was_mapped && !closed && session) {
        static_cast<void>(dispatch(HostOcclusionEvent{true}));
    }
}

void NativeWindow::toplevel_configure(const WaylandToplevelConfigure &configure) {
  pending_toplevel = configure;
  toplevel_pending = true;
}

void NativeWindow::popup_configure(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
  popup_position = Point{static_cast<double>(x), static_cast<double>(y)};
  popup_size = Size{static_cast<double>(std::max(1, width)), static_cast<double>(std::max(1, height))};
}

void NativeWindow::decoration_mode(bool server_side) { server_decorated = server_side; }

void NativeWindow::surface_configure(std::uint32_t serial) {
  if (closed) {
        return;
    }
    // Acknowledged with the next commit (present, or update's bare commit).
  owed_ack = serial;
  if (role == SurfaceRole::toplevel) {
    const WaylandToplevelConfigure configure = toplevel_pending ? pending_toplevel : last_toplevel;
    toplevel_pending = false;
    last_toplevel = configure;
    const WaylandConfigureOutcome outcome =
        wayland_apply_configure(toplevel_state, configure, strip_allowed() ? FrameStrip::height : 0.0,
                                minimum_size(), Size{});
    update_strip(outcome.strip_shown);
    write_size_limits();
    apply_content(outcome.content);
    if (closed) {
            return;
        }
        if (outcome.state_changed && reported_window_state != outcome.state &&
        dispatch(HostWindowStateEvent{outcome.state}).accepted()) {
            reported_window_state = outcome.state;
        }
        if (outcome.activation_changed) {
      activated = toplevel_state.activated;
      if (!activated) {
                pressed_keys.fill(false);
            }
            static_cast<void>(dispatch(HostActivationEvent{activated}));
    }
    if (configure.suspended != suspended) {
      suspended = configure.suspended;
      if (mapped) {
                static_cast<void>(dispatch(HostOcclusionEvent{suspended}));
            }
        }
  } else {
    apply_content(popup_size.width > 0.0 ? popup_size : content);
  }
  if (closed) {
        return;
    }
    configured = true;
  if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::update_strip(bool shown) {
  if (!strip) {
        return;
    }
    if (shown && !(*strip).shown() && surface != nullptr) {
        (*strip).create_surface();
    }
    if (!shown && (*strip).shown()) {
        (*strip).destroy_surface();
    }
    if ((*strip).shown()) {
        (*strip).set_maximized(toplevel_state.state == NativeWindowState::maximized);
    }
}

double NativeWindow::strip_height() const noexcept {
  const double height = strip && (*strip).shown() ? FrameStrip::height : 0.0;
  return height;
}

Size NativeWindow::geometry_size() const noexcept {
  const Size held = size();
  const Size geometry{held.width, held.height + strip_height()};
  return geometry;
}

Point NativeWindow::content_in_geometry() const noexcept {
  const Point inside{0.0, strip_height()};
  return inside;
}

Point NativeWindow::desktop_content_origin() const noexcept {
  if (role == SurfaceRole::popup) {
    // Until the compositor placed it, where the program asked for it.
    if (!configured || owner == nullptr) {
            return popup_origin;
        }
        const Point parent = (*owner).desktop_content_origin();
    const Point inside = (*owner).content_in_geometry();
    const Point origin{parent.x - inside.x + popup_position.x, parent.y - inside.y + popup_position.y};
    return origin;
  }
  // Every toplevel's window geometry is at the desktop origin.
  return content_in_geometry();
}

HostWindowFrame NativeWindow::frame() const {
  HostWindowFrame result;
  const Point origin = desktop_content_origin();
  result.content = Rect{origin.x, origin.y, size().width, size().height};
  const Point inside = content_in_geometry();
  const Size geometry = geometry_size();
  result.outer = Rect{origin.x - inside.x, origin.y - inside.y, geometry.width, geometry.height};
  result.outer_measured = true;
  return result;
}

Size NativeWindow::minimum_size() const noexcept {
  const Size minimum{
      chrome_minimum_size.width > 0.0 ? chrome_minimum_size.width : entry.options.minimum_size.width,
      chrome_minimum_size.height > 0.0 ? chrome_minimum_size.height : entry.options.minimum_size.height};
  return minimum;
}

NativeWindow &NativeWindow::key_window() noexcept {
  NativeWindow *current = this;
  // Popups chain to their toplevel (at most the window table deep).
  for (std::size_t depth = 0; depth < 64U && (*current).role == SurfaceRole::popup && (*current).owner != nullptr;
       ++depth) {
        current = (*current).owner;
    }
    return *current;
}

HostServiceStatus NativeWindow::request_frame(Rect wanted) {
  if (closed) {
        return {HostServiceError::after_shutdown};
    }
    if (!wanted.finite() || wanted.width <= 0.0 || wanted.height <= 0.0) {
        return {HostServiceError::invalid_argument};
    }
    if (role == SurfaceRole::popup) {
    popup_origin = Point{wanted.x, wanted.y};
    apply_content(Size{wanted.width, wanted.height});
    if (popup != nullptr && runtime.shell_version >= 3U) {
      xdg_positioner *const positioner = make_positioner();
      if (positioner != nullptr) {
        reposition_token = reposition_token + 1U;
        xdg_popup_reposition(popup, positioner, reposition_token);
        xdg_positioner_destroy(positioner);
      }
    }
    return {};
  }
  const Size minimum = minimum_size();
  if (wanted.width < minimum.width || wanted.height < minimum.height) {
        return {HostServiceError::invalid_argument};
    }
    // Wayland places toplevels itself: only the size is the program's, and
  // only while the window floats.
  if (toplevel_state.state != NativeWindowState::normal) {
        return {HostServiceError::unsupported};
    }
    toplevel_state.floating_size = Size{wanted.width, wanted.height};
  toplevel_state.content = toplevel_state.floating_size;
  apply_content(toplevel_state.floating_size);
  return {};
}

void NativeWindow::apply_content(Size next) {
  content = next;
  const gui_forms::detail::RasterExtent resized(wayland_buffer_extent(next, surface_scale), extent.scale());
  if (!(resized.logical() == extent.logical())) {
    if (dispatch(HostResizeEvent{resized.logical().size()}).accepted()) {
      extent = resized;
      raster_holds_frame = false;
      damage.add({0.0, 0.0, size().width, size().height});
    }
  } else {
    extent = resized;
  }
  if (closed) {
        return;
    }
    if (strip) {
        (*strip).resize(size().width, surface_scale);
    }
}

void NativeWindow::scale_inputs_changed() {
  if (closed) {
        return;
    }
    std::int32_t output_scale = 0;
  for (std::size_t index = 0; index < entered_outputs.size(); ++index) {
    const Output *const found = runtime.output(entered_outputs[index]);
    if (found != nullptr) {
            output_scale = std::max(output_scale, (*found).scale);
        }
    }
  if (output_scale <= 0) {
        output_scale = runtime.largest_output_scale();
    }
    const WaylandSurfaceScale next = wayland_surface_scale(output_scale, preferred_120ths, viewport != nullptr);
  if (next.scale == surface_scale.scale && next.buffer_scale == surface_scale.buffer_scale &&
      next.viewport == surface_scale.viewport) {
        return;
    }
    const std::optional<gui_forms::detail::PositiveFiniteScale> taken =
      gui_forms::detail::PositiveFiniteScale::of(next.scale);
  if (!taken) {
        return;
    }
    // The window keeps a scale only once the session took it.
  if (*taken != extent.scale() && !dispatch(HostScaleEvent{next.scale}).accepted()) {
        return;
    }
    surface_scale = next;
  scale_applied = false;
  const Size held = size();
  const gui_forms::detail::RasterExtent rescaled(wayland_buffer_extent(content, next), *taken);
  extent = rescaled;
  if (held != size()) {
        static_cast<void>(dispatch(HostResizeEvent{size()}));
    }
    if (closed) {
        return;
    }
    raster_holds_frame = false;
  damage.add({0.0, 0.0, size().width, size().height});
  if (strip) {
        (*strip).resize(size().width, surface_scale);
    }
    if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::report_nominal_rate() {
  nominal_rate_read = true;
  std::int32_t millihertz = 0;
  for (std::size_t index = 0; index < entered_outputs.size() && millihertz == 0; ++index) {
    const Output *const found = runtime.output(entered_outputs[index]);
    if (found != nullptr) {
            millihertz = (*found).refresh_millihertz;
        }
    }
  const FrameInterval period = wayland_mode_period(millihertz);
  if (period <= FrameInterval::zero()) {
        return;
    }
    const DisplayTiming held = (*entry.model).display_timing();
  // Presentation feedback times the display itself: a nominal rate within
  // a hundredth of it leaves it.
  const FrameInterval difference =
      period > held.refresh_period ? period - held.refresh_period : held.refresh_period - period;
  const bool same_rate = difference * 100 <= held.refresh_period;
  if (held.source == DisplayTimingSource::display && same_rate) {
        return;
    }
    const FrameTime phase = held.paced() ? held.presentation_phase : FrameClock::now();
  const DisplayTiming nominal = DisplayTiming::reported(DisplayTimingSource::nominal, period, phase);
  static_cast<void>((*entry.model).set_display_timing(nominal));
}

void NativeWindow::frame_done(std::uint32_t) {
  if (frame_callback != nullptr) {
        wl_callback_destroy(frame_callback);
    }
    frame_callback = nullptr;
  frame_pending = false;
  // Without presentation feedback the callback is the best stamp the
  // compositor gives: the estimator measures the display from it.
  if (!closed && runtime.presentation == nullptr) {
        static_cast<void>((*entry.model).note_presentation_completed(FrameClock::now()));
    }
}

void NativeWindow::presented(PresentationFeedback *source, std::uint64_t presented_nanoseconds,
                             std::uint32_t refresh_nanoseconds) {
  timespec clock_now{};
  const bool read = clock_gettime(runtime.presentation_clock, &clock_now) == 0;
  const FrameTime steady_now = FrameClock::now();
  feedback_finished(source);
  if (closed || !read) {
        return;
    }
    const std::uint64_t now = static_cast<std::uint64_t>(clock_now.tv_sec) * 1'000'000'000U +
                            static_cast<std::uint64_t>(clock_now.tv_nsec);
  const stxlib::Optional<DisplayTiming> timing =
      wayland_presentation_timing(presented_nanoseconds, refresh_nanoseconds, now, steady_now);
  if (timing.present()) {
    static_cast<void>((*entry.model).set_display_timing(*timing.value()));
    return;
  }
  // No period: the stamp alone, for the estimator.
  const std::uint64_t age = now > presented_nanoseconds ? now - presented_nanoseconds : 0U;
  const FrameTime stamp = steady_now - std::chrono::duration_cast<FrameInterval>(std::chrono::nanoseconds(age));
  static_cast<void>((*entry.model).note_presentation_completed(stamp));
}

void NativeWindow::feedback_finished(PresentationFeedback *source) noexcept {
  for (std::size_t index = 0; index < feedback.size(); ++index) {
    if (feedback[index].get() != source) {
            continue;
        }
        wp_presentation_feedback_destroy((*source).feedback);
    feedback.erase(feedback.begin() + static_cast<std::ptrdiff_t>(index));
    return;
  }
}

void NativeWindow::request_move(std::uint32_t serial) {
  if (toplevel != nullptr && runtime.seat) {
        xdg_toplevel_move(toplevel, (*runtime.seat).seat, serial);
    }
}

void NativeWindow::request_resize(WaylandFrameEdge edge, std::uint32_t serial) {
  if (toplevel != nullptr && runtime.seat && edge != WaylandFrameEdge::none) {
        xdg_toplevel_resize(toplevel, (*runtime.seat).seat, serial, resize_edge_value(edge));
    }
}

bool NativeWindow::resizable() const noexcept {
  const bool fixed = chrome_border_fixed || toplevel_state.state != NativeWindowState::normal;
  return !fixed;
}

void NativeWindow::toggle_maximized() {
  if (toplevel == nullptr) {
        return;
    }
    if (toplevel_state.state == NativeWindowState::maximized) {
        xdg_toplevel_unset_maximized(toplevel);
    } else {
        xdg_toplevel_set_maximized(toplevel);
    }
}

void NativeWindow::minimize() {
  if (toplevel != nullptr) {
        xdg_toplevel_set_minimized(toplevel);
    }
}

void NativeWindow::apply_window_state(FormWindowState state) {
  chrome_window_state = state;
  if (toplevel == nullptr) {
        return;
    }
    if (state == FormWindowState::maximized) {
    xdg_toplevel_set_maximized(toplevel);
  } else if (state == FormWindowState::minimized) {
    xdg_toplevel_set_minimized(toplevel);
  } else {
    if (toplevel_state.state == NativeWindowState::maximized) {
            xdg_toplevel_unset_maximized(toplevel);
        }
        if (toplevel_state.state == NativeWindowState::full_screen) {
            xdg_toplevel_unset_fullscreen(toplevel);
        }
    }
}

void NativeWindow::set_borderless(bool none) {
  if (borderless == none) {
        return;
    }
    borderless = none;
  // The decoration object asks for server-side decorations only while the
  // window has a border; the strip follows at the next configure.
  if (toplevel != nullptr && decoration != nullptr) {
        zxdg_toplevel_decoration_v1_set_mode(decoration, none ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                                          : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
    if (none) {
        update_strip(false);
    } else {
        update_strip(toplevel != nullptr && strip_allowed() && toplevel_state.state != NativeWindowState::full_screen);
    }
    write_size_limits();
  if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::close(HostCloseReason reason, bool force) {
  if (closed) {
        return;
    }
    if (force && reason == HostCloseReason::session_end) {
        static_cast<void>(dispatch(HostCloseRequest{reason, false, false}));
    }
    if (!force) {
    const HostDispatchResult result = dispatch(HostCloseRequest{reason, false, entry.options.hide_on_close});
    if (!result.accepted() || !result.close_allowed) {
            return;
        }
        if (entry.options.hide_on_close) {
      action(ActionKind::hide);
      if (runtime.windowing) {
                (*runtime.windowing).report_hidden_on_close(window_id);
            }
            return;
    }
  }
  closed = true;
  visible = false;
  static_cast<void>(dispatch(HostClosedEvent{reason}));
  (*entry.model).set_dispatch_wake_handler({});
  (*entry.model).set_live_surface_idle_wake_handler({});
  (*entry.model).set_paint_wake_handler({});
  (*entry.model).set_schedule_wake_handler({});
  (*session).shutdown();
  destroy_role();
  if (entry.options.print_metrics_on_close) {
        std::cout << "{\"window\":" << (*entry.model).metrics_snapshot().to_json()
              << ",\"host\":" << (*session).snapshot().to_json() << "}\n";
    }
    if (runtime.windowing) {
        (*runtime.windowing).retire(window_id);
    }
    if (entry.options.closed) {
        entry.options.closed();
    }
}

HostDialogResult NativeWindow::dialog(const HostDialogRequest &request) { return retained_dialog(*this, request); }

// --- Paint and present ------------------------------------------------------

void NativeWindow::commit_acknowledgement() {
  if (!owed_ack.has_value() || shell_surface == nullptr || surface == nullptr) {
        return;
    }
    xdg_surface_ack_configure(shell_surface, *owed_ack);
  owed_ack.reset();
  write_surface_state();
  wl_surface_commit(surface);
}

void NativeWindow::write_surface_state() {
  const Size held = size();
  const std::int32_t width = whole_units(held.width);
  const std::int32_t height = whole_units(held.height);
  if (!scale_applied) {
    if (viewport != nullptr) {
      if (surface_scale.viewport) {
                wp_viewport_set_destination(viewport, width, height);
            } else {
                wp_viewport_set_destination(viewport, -1, -1);
            }
        }
    wl_surface_set_buffer_scale(surface, surface_scale.viewport ? 1 : surface_scale.buffer_scale);
    scale_applied = true;
  } else if (viewport != nullptr && surface_scale.viewport) {
    wp_viewport_set_destination(viewport, width, height);
  }
  // The window geometry: the content and the strip above it.
  const std::int32_t strip_used = static_cast<std::int32_t>(strip_height());
  const WaylandPixelRect geometry{0, -strip_used, width, height};
  if (geometry.top != applied_geometry.top || geometry.right != applied_geometry.right ||
      geometry.bottom != applied_geometry.bottom) {
    xdg_surface_set_window_geometry(shell_surface, 0, -strip_used, width, height + strip_used);
    applied_geometry = geometry;
  }
  // The content is opaque (XRGB8888): the compositor need not draw beneath.
  if (opaque_size != held) {
    wl_region *const region = wl_compositor_create_region(runtime.compositor);
    if (region != nullptr) {
      wl_region_add(region, 0, 0, width, height);
      wl_surface_set_opaque_region(surface, region);
      wl_region_destroy(region);
      opaque_size = held;
    }
  }
}

bool NativeWindow::present(std::span<const Rect> rectangles, PresentedArea &copied) {
  if (surface == nullptr || shell_surface == nullptr || !configured) {
        return false;
    }
    const DeviceExtent device = extent.device();
  const std::byte *const source = static_cast<const std::byte *>(raster.pixels());
  if (source == nullptr || raster.pixel_width() < device.width || raster.pixel_height() < device.height) {
        return false;
    }
    device_rectangles(rectangles, scale(), device, present_rects);
  // A surface's first buffer is all of it.
  if (!mapped) {
    present_rects.clear();
    present_rects.push_back(WaylandPixelRect{0, 0, static_cast<std::int32_t>(device.width),
                                             static_cast<std::int32_t>(device.height)});
  }
  if (present_rects.empty()) {
        return true;
    }
    if (!buffers.attach(runtime.shm, surface, source, raster.row_bytes(), device, present_rects)) {
        return false;
    }
    if (owed_ack.has_value()) {
    xdg_surface_ack_configure(shell_surface, *owed_ack);
    owed_ack.reset();
  }
  write_surface_state();
  // Paced by the compositor: the next frame waits for this one's callback.
  frame_callback = wl_surface_frame(surface);
  if (frame_callback != nullptr) {
    wl_callback_add_listener(frame_callback, &frame_listener, this);
    frame_pending = true;
  }
  if (runtime.presentation != nullptr) {
    std::unique_ptr<PresentationFeedback> waiting = std::make_unique<PresentationFeedback>();
    (*waiting).window = this;
    (*waiting).feedback = wp_presentation_feedback(runtime.presentation, surface);
    if ((*waiting).feedback != nullptr) {
      wp_presentation_feedback_add_listener((*waiting).feedback, &feedback_listener, waiting.get());
      feedback.push_back(std::move(waiting));
    }
  }
  wl_surface_commit(surface);
  for (std::size_t index = 0; index < present_rects.size(); ++index) {
    const WaylandPixelRect rectangle = present_rects[index];
    copied.device_pixels += static_cast<std::uint64_t>(rectangle.right - rectangle.left) *
                            static_cast<std::uint64_t>(rectangle.bottom - rectangle.top);
  }
  copied.rectangles += present_rects.size();
  if (!mapped) {
    mapped = true;
    static_cast<void>(dispatch(HostOcclusionEvent{false}));
    if (runtime.windowing) {
            (*runtime.windowing).report_native_frame(*this);
        }
    }
  return true;
}

void NativeWindow::update() {
  if (closed) {
        return;
    }
    if (entry.options.dispatch_pending) {
        entry.options.dispatch_pending();
    }
    if (closed) {
        return;
    }
    static_cast<void>((*entry.model).drain_posted_work());
  if (!nominal_rate_read) {
        report_nominal_rate();
    }
    static_cast<void>((*entry.model).poll_frame_schedule(FrameClock::now()));
  if (closed) {
        return;
    }
    // Gather before taking damage: a new frame beneath an overlay damages the
  // overlay's share, and that damage is taken with the rest.
  const bool regions_taken = gather_live_frames();
  const DamageRegion fresh = (*entry.model).take_damage();
  // The band is painted into the raster here (no set_band_presented): a
  // change of it alone is damage like any other.
  const DamageRegion band_changed = (*entry.model).take_band_presentation();
  live_idle = (*entry.model).has_live_surface_presentations() && live_updates.empty() && fresh.empty();
  if (live_idle) {
        (*entry.model).set_live_surface_idle_waiting(true);
    }
    for (std::size_t index = 0; index < fresh.rectangles().size(); ++index) {
        damage.add(fresh.rectangles()[index]);
    }
    for (std::size_t index = 0; index < band_changed.rectangles().size(); ++index) {
        damage.add(band_changed.rectangles()[index]);
    }
    if (regions_taken) {
        live_region_lost = true;
    }
    if (strip && (*strip).shown()) {
        (*strip).update();
    }
    // Never faster than the compositor asks: while a frame callback is
  // outstanding nothing is drawn, unless a configure waits for its
  // acknowledgement (a resize is answered at once).
  const bool paced = !frame_pending || owed_ack.has_value();
  if (shell_surface == nullptr || !configured || !paced || !buffers.available(extent.device())) {
    live_frames.clear();
    return;
  }
  if (!mapped || !raster_holds_frame) {
        damage.add({0.0, 0.0, size().width, size().height});
    }
    DamageRegion screen = damage;
  for (std::size_t index = 0; index < live_regions.size(); ++index) {
    if (!live_regions[index].empty()) {
            screen.add(live_regions[index]);
        }
    }
  if (screen.empty()) {
    live_frames.clear();
    // A configure that changed nothing drawn is acknowledged alone.
    if (mapped) {
            commit_acknowledgement();
        }
        return;
  }
  const Rect frame_bounds = screen.bounds();
  const bool covers_window = frame_bounds.x <= 0.0 && frame_bounds.y <= 0.0 &&
                             frame_bounds.x + frame_bounds.width >= size().width &&
                             frame_bounds.y + frame_bounds.height >= size().height;
  if (!raster.resize(extent)) {
    live_frames.clear();
    return;
  }
  static_cast<void>(raster.synchronize_images((*entry.model).image_resources()));
  const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  raster.begin_frame(screen);
  compose_live_frames();
  stxlib::Optional<PaintReceipt> receipt{};
  if (!damage.empty()) {
    receipt = (*entry.model).paint(raster, damage.rectangles());
    const std::span<const Rect> painted = damage.rectangles();
    for (std::size_t index = 0; index < painted.size(); ++index) {
            screen.add(painted[index]);
        }
    }
  raster.end_frame();
  live_frames.clear();
  // A declined paint presents nothing; the damage stays.
  if (!damage.empty() && receipt.absent()) {
        return;
    }
    PresentedArea copied;
  if (!present(screen.rectangles(), copied)) {
        return;
    }
    const std::uint64_t elapsed = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
  if (regions_taken) {
        live_region_lost = false;
    }
    const bool acknowledged = report_presented(receipt, elapsed, copied);
  if (receipt.absent()) {
    frame_capture_if_due(covers_window && raster_holds_frame);
    return;
  }
  // A receipt for the revision already presented is refused as not newer,
  // but the frame is on screen, so the damage is done.
  const PaintLeaseSnapshot lease = (*entry.model).paint_lease_snapshot();
  const bool shown = acknowledged || (lease.surface_epoch == (*receipt.value()).surface_epoch &&
                                      lease.presented_revision == (*receipt.value()).rendered_revision);
  if (shown) {
    damage.clear();
    raster_holds_frame = true;
    frame_capture_if_due(covers_window);
  }
}

// Frame sequence, gather (stage DP decision 2), as the X11 host's: each
// surface's new frame is taken once with the region it changed since this
// host last drew it; an opaque frame is drawn directly, any other adds its
// region to the damage.
bool NativeWindow::gather_live_frames() {
  live_updates.clear();
  live_frames.clear();
  live_frame_sources.clear();
  live_regions.clear();
  live_frame_pixels.clear();
  live_frame_rectangles.clear();
  if (!(*entry.model).has_live_surface_presentations()) {
        return false;
    }
    live_updates = (*entry.model).take_live_surface_presentations();
  const bool regions_usable = !live_region_lost;
  bool regions_taken = false;
  std::vector<Rect> changed_regions;
  changed_regions.reserve(live_updates.size());
  for (std::size_t index = 0; index < live_updates.size(); ++index) {
    const LiveSurfacePresentation &update = live_updates[index];
    std::size_t source = live_frames.size();
    for (std::size_t earlier = 0; earlier < index; ++earlier) {
      if (live_updates[earlier].surface == update.surface) {
        source = live_frame_sources[earlier];
        break;
      }
    }
    if (source == live_frames.size()) {
      LiveSurfaceFrame taken{};
      if (update.surface) {
                taken = (*update.surface).acquire_for_presentation(this);
            }
            if (taken) {
                regions_taken = true;
            }
            Rect changed = update.clip;
      if (!taken) {
        changed = {};
      } else if (update.damage_limited && regions_usable) {
        changed = gui_forms::detail::live_damage_in_window(taken.damage(), update.destination, taken.width(),
                                                          taken.height(), scale());
      }
      live_frames.push_back(std::move(taken));
      changed_regions.push_back(changed);
      live_frame_pixels.push_back(0U);
      live_frame_rectangles.push_back(0U);
    }
    live_frame_sources.push_back(source);
    live_regions.push_back(Rect{});
    const Rect changed = changed_regions[source];
    const bool framed = static_cast<bool>(live_frames[source]);
    const Rect region = update.damage_limited && regions_usable ? (framed ? update.copy_region(changed) : Rect{})
                                                                : (changed.empty() ? Rect{} : update.clip);
    if (region.empty()) {
            continue;
        }
        if (live_frames[source].opaque()) {
            live_regions[index] = region;
        } else {
            damage.add(region);
        }
        const Rect aligned = gui_forms::detail::align_damage_outward(region, scale());
    const std::uint64_t columns = static_cast<std::uint64_t>(std::lround(aligned.width * scale()));
    const std::uint64_t rows = static_cast<std::uint64_t>(std::lround(aligned.height * scale()));
    live_frame_pixels[source] += columns * rows;
    ++live_frame_rectangles[source];
  }
  return regions_taken;
}

void NativeWindow::compose_live_frames() {
  live_reported.clear();
  for (std::size_t index = 0; index < live_regions.size(); ++index) {
    const Rect region = live_regions[index];
    if (region.empty()) {
            continue;
        }
        raster.save();
    raster.clip_rect(region);
    const bool drawn = raster.draw_live_surface_frame(live_frames[live_frame_sources[index]],
                                                      live_updates[index].destination, scale());
    raster.restore();
    if (drawn) {
      (*entry.model).note_live_surface_presented(live_updates[index], region);
      report_live_shown(live_frame_sources[index]);
      continue;
    }
    live_regions[index] = {};
    damage.add(region);
  }
}

void NativeWindow::report_live_shown(const std::size_t source) {
  if (source >= live_frames.size() || !live_frames[source]) {
        return;
    }
    if (live_reported.size() < live_frames.size()) {
        live_reported.resize(live_frames.size(), false);
    }
    if (live_reported[source]) {
        return;
    }
    live_reported[source] = true;
  for (std::size_t index = 0; index < live_updates.size(); ++index) {
    if (live_frame_sources[index] != source || !live_updates[index].surface) {
            continue;
        }
        (*entry.model).report_live_surface_shown(*live_updates[index].surface, live_frames[source].generation());
    return;
  }
}

bool NativeWindow::report_presented(const stxlib::Optional<PaintReceipt> &receipt, const std::uint64_t elapsed,
                                    const PresentedArea copied) {
  std::uint64_t live_pixels = 0U;
  std::uint64_t live_frames_copied = 0U;
  for (std::size_t index = 0; index < live_frame_rectangles.size(); ++index) {
    if (live_frame_rectangles[index] == 0U) {
            continue;
        }
        live_pixels += live_frame_pixels[index];
    ++live_frames_copied;
  }
  if (live_pixels > copied.device_pixels) {
        live_pixels = copied.device_pixels;
    }
    bool acknowledged = false;
  std::uint64_t live_elapsed = elapsed;
  std::uint64_t unreported_copy = copied.copy_nanoseconds;
  if (receipt.present()) {
    PresentedArea retained;
    retained.device_pixels = copied.device_pixels - live_pixels;
    retained.rectangles = copied.rectangles;
    retained.copy_nanoseconds = copied.copy_nanoseconds;
    unreported_copy = 0U;
    live_elapsed = copied.device_pixels == 0U
                       ? 0U
                       : static_cast<std::uint64_t>(static_cast<double>(elapsed) * static_cast<double>(live_pixels) /
                                                    static_cast<double>(copied.device_pixels));
    acknowledged = (*entry.model).notify_presented(*receipt.value(), elapsed - live_elapsed, retained);
  }
  const std::uint64_t live_duration = live_frames_copied == 0U ? 0U : live_elapsed / live_frames_copied;
  for (std::size_t index = 0; index < live_frame_rectangles.size(); ++index) {
    if (live_frame_rectangles[index] == 0U) {
            continue;
        }
        PresentedArea live;
    live.device_pixels = live_frame_pixels[index];
    live.rectangles = live_frame_rectangles[index];
    live.copy_nanoseconds = unreported_copy;
    unreported_copy = 0U;
    (*entry.model).notify_live_presented(live_duration, live);
  }
  live_frame_rectangles.clear();
  return acknowledged;
}

void NativeWindow::frame_capture_if_due(bool covers_window) {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
  static_cast<void>(covers_window);
#else
  if (closed || frame_capture_completed || !covers_window || entry.options.capture_path.empty()) {
        return;
    }
    frame_capture_completed = true;
  // The raster is the frame the buffer just took (the band painted into it).
  const std::vector<std::byte> encoded = raster.encode_png();
  frame_capture_saved =
      gui_forms::host::detail::complete_frame_capture(entry.options.capture_path, encoded, scale());
  close(HostCloseReason::application);
#endif
}

// --- FrameStrip -------------------------------------------------------------

FrameStrip::FrameStrip(NativeWindow &window, std::string_view title) : window_(window) {
  // The program's theme styles it: the classes window-frame and
  // window-frame.active, as the surface window manager's strip.
  root_ = make_control<Panel>(StableId("host.frame.root"));
  static_cast<void>((*root_).add_class("window-frame"));
  title_ = make_control<Label>(StableId("host.frame.title"), std::string(title));
  (*title_).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::control, 13, 400, false});
  (*title_).vertical_alignment = VerticalAlignment::center;
  (*root_).add_child(title_);
  capsule_ = make_control<WindowCapsule>(StableId("host.frame.capsule"));
  (*capsule_).set_interactive(true);
  (*root_).add_child(capsule_);
  capsule_token_ = (*capsule_).requested().subscribe(StripCommand{this});
  scale_ = window.surface_scale;
  register_run_fonts(raster_, window.runtime.fonts);
  model_ = std::make_unique<gui_forms::Window>(root_, size_);
  (*model_).set_text_metrics_provider(&raster_);
  (*model_).set_framebuffer_painter(&raster_);
  (*model_).set_paint_wake_handler(Wake{window.runtime.wake_channel});
  (*model_).set_schedule_wake_handler(Wake{window.runtime.wake_channel});
  session_ = std::make_unique<HostSession>(*model_, wayland_capabilities(), nullptr);
  if (!dispatch(HostAttachEvent{size_, scale_.scale}).accepted()) {
        throw std::runtime_error("Wayland frame strip attach rejected");
    }
    layout();
}

FrameStrip::~FrameStrip() {
  destroy_surface();
  if (model_) {
        gui_forms::detail::call_failing_fast("wayland.release_strip", &release_window_model, *model_);
    }
    if (session_) {
        (*session_).shutdown();
    }
}

HostDispatchResult FrameStrip::dispatch(HostEventPayload payload) {
  sequence_ = sequence_ + 1U;
  const HostDispatchResult result = (*session_).dispatch({sequence_, now_nanoseconds(), std::move(payload)});
  return result;
}

void FrameStrip::create_surface() {
  if (surface != nullptr || window_.surface == nullptr || window_.runtime.subcompositor == nullptr) {
        return;
    }
    Runtime &runtime = window_.runtime;
  surface = wl_compositor_create_surface(runtime.compositor);
  if (surface == nullptr) {
        return;
    }
    tag = SurfaceTag{&window_, SurfacePart::strip};
  wl_surface_add_listener(surface, &surface_listener, &tag);
  subsurface = wl_subcompositor_get_subsurface(runtime.subcompositor, surface, window_.surface);
  if (subsurface == nullptr) {
    wl_surface_destroy(surface);
    surface = nullptr;
    return;
  }
  // Above the content, outside its top edge; its own commits show at once.
  wl_subsurface_set_position(subsurface, 0, -static_cast<std::int32_t>(height));
  wl_subsurface_place_above(subsurface, window_.surface);
  wl_subsurface_set_desync(subsurface);
  if (runtime.viewporter != nullptr) {
        viewport = wp_viewporter_get_viewport(runtime.viewporter, surface);
    }
    scale_applied_ = false;
  damage_.add({0.0, 0.0, size_.width, size_.height});
}

void FrameStrip::destroy_surface() noexcept {
  if (viewport != nullptr) {
        wp_viewport_destroy(viewport);
    }
    viewport = nullptr;
  if (subsurface != nullptr) {
        wl_subsurface_destroy(subsurface);
    }
    subsurface = nullptr;
  if (surface != nullptr) {
        wl_surface_destroy(surface);
    }
    surface = nullptr;
  buffers_.release();
  first_ = true;
}

void FrameStrip::set_title(std::string_view title) { (*title_).text = std::string(title); }

void FrameStrip::set_active(bool active) {
  if (active == active_) {
        return;
    }
    active_ = active;
  if (active) {
        static_cast<void>((*root_).add_class("active"));
    } else {
        static_cast<void>((*root_).remove_class("active"));
    }
}

void FrameStrip::set_maximized(bool maximized) { maximized_ = maximized; }

void FrameStrip::layout() {
  const double capsule_height = std::min(strip_capsule_height, size_.height);
  const double capsule_width = std::min(strip_capsule_width, size_.width);
  const double left = std::max(0.0, size_.width - strip_capsule_margin - capsule_width);
  capsule_bounds_ = Rect{left, (size_.height - capsule_height) * 0.5, capsule_width, capsule_height};
  (*capsule_).set_bounds(capsule_bounds_);
  const double used = strip_capsule_margin + capsule_width;
  (*title_).set_bounds({10.0, 0.0, std::max(0.0, size_.width - used - 20.0), size_.height});
}

void FrameStrip::resize(double width, const WaylandSurfaceScale &scale) {
  const Size next{std::max(1.0, width), height};
  if (scale.scale != scale_.scale || scale.buffer_scale != scale_.buffer_scale || scale.viewport != scale_.viewport) {
    const bool changed = scale.scale != scale_.scale;
    scale_ = scale;
    scale_applied_ = false;
    if (changed) {
            static_cast<void>(dispatch(HostScaleEvent{scale_.scale}));
        }
    }
  if (next != size_) {
    size_ = next;
    static_cast<void>(dispatch(HostResizeEvent{size_}));
  }
  layout();
  damage_.add({0.0, 0.0, size_.width, size_.height});
}

stxlib::Optional<FrameTime> FrameStrip::next_wake() const noexcept {
  if (!model_ || surface == nullptr) {
        return {};
    }
    return (*model_).next_wake();
}

void FrameStrip::update() {
  set_active(window_.activated);
  static_cast<void>((*model_).drain_posted_work());
  static_cast<void>((*model_).poll_frame_schedule(FrameClock::now()));
  const DamageRegion fresh = (*model_).take_damage();
  for (std::size_t index = 0; index < fresh.rectangles().size(); ++index) {
        damage_.add(fresh.rectangles()[index]);
    }
    if (surface == nullptr || damage_.empty()) {
        return;
    }
    const DeviceExtent device = wayland_buffer_extent(size_, scale_);
  if (!buffers_.available(device)) {
        return;
    }
    const std::optional<gui_forms::detail::PositiveFiniteScale> taken =
      gui_forms::detail::PositiveFiniteScale::of(scale_.scale);
  if (!taken) {
        return;
    }
    const gui_forms::detail::RasterExtent raster_extent(device, *taken);
  if (!raster_.resize(raster_extent)) {
        return;
    }
    if (first_) {
        damage_.add({0.0, 0.0, size_.width, size_.height});
    }
    static_cast<void>(raster_.synchronize_images((*model_).image_resources()));
  raster_.begin_frame(damage_);
  const stxlib::Optional<PaintReceipt> receipt = (*model_).paint(raster_, damage_.rectangles());
  raster_.end_frame();
  if (receipt.absent()) {
        return;
    }
    device_rectangles(damage_.rectangles(), scale_.scale, device, presented_);
  if (first_) {
    presented_.clear();
    presented_.push_back(WaylandPixelRect{0, 0, static_cast<std::int32_t>(device.width),
                                          static_cast<std::int32_t>(device.height)});
  }
  const std::byte *const source = static_cast<const std::byte *>(raster_.pixels());
  if (source == nullptr ||
      !buffers_.attach(window_.runtime.shm, surface, source, raster_.row_bytes(), device, presented_)) {
        return;
    }
    if (!scale_applied_) {
    if (viewport != nullptr) {
      if (scale_.viewport) {
                wp_viewport_set_destination(viewport, whole_units(size_.width), whole_units(size_.height));
            } else {
                wp_viewport_set_destination(viewport, -1, -1);
            }
        }
    wl_surface_set_buffer_scale(surface, scale_.viewport ? 1 : scale_.buffer_scale);
    scale_applied_ = true;
  } else if (viewport != nullptr && scale_.viewport) {
    wp_viewport_set_destination(viewport, whole_units(size_.width), whole_units(size_.height));
  }
  wl_surface_commit(surface);
  PresentedArea area;
  area.rectangles = presented_.size();
  static_cast<void>((*model_).notify_presented(*receipt.value(), 0U, area));
  damage_.clear();
  first_ = false;
}

void FrameStrip::pointer(const PointerEvent &event, std::uint32_t serial) {
  // The geometry's own coordinates: the strip is its top.
  const Size geometry = window_.geometry_size();
  const WaylandFrameEdge edge = wayland_frame_edge(event.position, geometry, strip_grip, strip_corner,
                                                   window_.resizable());
  if (event.action == PointerAction::move || event.action == PointerAction::enter) {
        static_cast<void>(window_.runtime.set_cursor(window_, edge_cursor(edge)));
    }
    if (event.action == PointerAction::down && event.button == PointerButton::primary) {
    press_serial_ = serial;
    if (edge != WaylandFrameEdge::none) {
      window_.request_resize(edge, serial);
      return;
    }
    // A press on the title moves the window; a double click maximizes or
    // restores it. The capsule takes its own presses.
    if (!capsule_bounds_.contains(event.position)) {
      if (event.click_count == 2U) {
                window_.toggle_maximized();
            } else {
                window_.request_move(serial);
            }
            return;
    }
  }
  static_cast<void>(dispatch(event));
}

void FrameStrip::command(const WindowCapsuleRequest &request) {
  switch (request.command) {
  case WindowCapsuleCommand::toggle_maximize:
    window_.toggle_maximized();
    return;
  case WindowCapsuleCommand::minimize:
    window_.minimize();
    return;
  case WindowCapsuleCommand::begin_move:
    // The compositor moves the window from here (xdg_toplevel.move): the
    // capsule's own move offsets have nothing to move.
    window_.request_move(press_serial_);
    return;
  case WindowCapsuleCommand::close:
    window_.close(HostCloseReason::user);
    return;
  case WindowCapsuleCommand::none:
  case WindowCapsuleCommand::move:
  case WindowCapsuleCommand::finish_move:
  case WindowCapsuleCommand::cancel_move:
  case WindowCapsuleCommand::tile:
  case WindowCapsuleCommand::nudge:
  case WindowCapsuleCommand::open_help:
    return;
  }
}

} // namespace gui_forms::host::wayland_detail

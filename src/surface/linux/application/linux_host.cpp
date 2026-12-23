// Before any X11 header, as it was when Xlib's `#define Status int` broke
// STXlib's Status (now OperationStatus, which no X11 macro names); kept.
#include "../../../core/collections/array.hpp"
#include "gui_forms/detail/environment.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "linux_host_internal.hpp"
#include "linux_host_start.hpp"
#include "linux_identity_icon.hpp"
#include "../services/linux_printing.hpp"
#if defined(GUI_FORMS_LINUX_DBUS)
#include "../services/linux_portal_file_chooser.hpp"
#endif
#include "../../../core/host/windowing/first_frame_show_log.hpp"
#include "../../../core/application/application_state.hpp"
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
#include "../../../runtime/automation/automation_run.hpp"
#endif
#include "../../../host/offscreen_font_lookup.hpp"
#include "../../../host/touch/touch_hold_ring_dispatch.hpp"
#if defined(GUI_FORMS_PREPARED_TEXT)
#include "../../../core/text/prepared/prepared_storage.hpp"
#endif
#include "../../../core/host/frame_capture/frame_capture.hpp"
#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../../core/host/presentation/host_scroll.hpp"
#include "../../../core/application/splashscreen_surface.hpp"
#include "../../../render/skia/executor/sealed_pages.hpp"
#include "../../../core/resources/fonts/bundled_font_set.hpp"
#include "../../../host/linux/frame_sync/x11_frame_sync.hpp"
#include "../locale/posix_locale.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shapeconst.h>
#if defined(GUI_FORMS_HAVE_XSYNC)
#include <X11/extensions/sync.h>
#endif
#include <stxlib/threads.hpp>
#if defined(GUI_FORMS_HAVE_XRANDR)
#include <X11/extensions/Xrandr.h>
#endif
#if defined(GUI_FORMS_HAVE_XI2)
#include <X11/extensions/XInput2.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <deque>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <poll.h>
#include <span>
#include <stdexcept>
#include <time.h>
#include <unistd.h>

namespace gui_forms::host::linux_detail {
namespace {
// One turn takes at most this many X events, or this long, before the
// windows update (audit N68), as the Windows host's bounded turn does: a
// flood of input cannot starve painting and timers.
constexpr std::size_t turn_event_limit = 32U;
constexpr std::chrono::milliseconds turn_time_limit{4};
// Whether `event` is a pointer motion the next queued event replaces: a
// later MotionNotify for the same window carries the newer position and
// state. Reads only events already queued, never blocks or flushes.
bool superseded_motion(Display *display, const XEvent &event) {
  if (event.type != MotionNotify) {
        return false;
    }
    if (XEventsQueued(display, QueuedAlready) == 0) {
        return false;
    }
    XEvent next{};
  XPeekEvent(display, &next);
  const bool replaced = next.type == MotionNotify && next.xmotion.window == event.xmotion.window;
  return replaced;
}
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
      if (text.size() > 65536U || text.find('\0') != std::string_view::npos ||
          !validate_utf8(text).valid()) {
                return {HostServiceError::invalid_argument};
            }
            const std::string title(text);
      NativeWindow& native = *window;
      if (native.accessibility) {
                (*native.accessibility).set_title(title);
            }
            XStoreName(native.runtime.display, native.xid, title.c_str());
      XChangeProperty(native.runtime.display, native.xid, native.runtime.atom("_NET_WM_NAME"),
          native.runtime.atom("UTF8_STRING"), 8, PropModeReplace,
          reinterpret_cast<const unsigned char*>(title.data()), static_cast<int>(title.size()));
      XFlush(native.runtime.display);
      return {};
    } catch (...) { return {HostServiceError::backend_failure}; }
  }
};
// True when the window manager has minimized the window
// (_NET_WM_STATE_HIDDEN).
bool window_state_hidden(NativeWindow& window) {
  Atom type{};
  int format{};
  unsigned long count{};
  unsigned long remaining{};
  unsigned char* data = nullptr;
  bool hidden = false;
  if (XGetWindowProperty(window.runtime.display, window.xid, window.runtime.atom("_NET_WM_STATE"),
                         0, 64, False, XA_ATOM, &type, &format, &count, &remaining,
                         &data) == Success && type == XA_ATOM && format == 32) {
    const Atom hidden_atom = window.runtime.atom("_NET_WM_STATE_HIDDEN");
    const Atom* atoms = reinterpret_cast<const Atom*>(data);
    for (unsigned long index = 0; index < count; ++index) {
      if (atoms[index] == hidden_atom) {
                hidden = true;
            }
        }
  }
  if (data != nullptr) {
        XFree(data);
    }
    return hidden;
}
// True when the window manager holds the window full screen or maximized
// (_NET_WM_STATE); a size request would fight it.
// True when the window manager holds the window full screen
// (_NET_WM_STATE_FULLSCREEN).
bool window_state_full_screen(NativeWindow& window) {
  Atom type{};
  int format{};
  unsigned long count{};
  unsigned long remaining{};
  unsigned char* data = nullptr;
  bool full_screen = false;
  if (XGetWindowProperty(window.runtime.display, window.xid, window.runtime.atom("_NET_WM_STATE"),
                         0, 64, False, XA_ATOM, &type, &format, &count, &remaining,
                         &data) == Success && type == XA_ATOM && format == 32) {
    const Atom fullscreen = window.runtime.atom("_NET_WM_STATE_FULLSCREEN");
    const Atom* atoms = reinterpret_cast<const Atom*>(data);
    for (unsigned long index = 0; index < count; ++index) {
      if (atoms[index] == fullscreen) {
                full_screen = true;
            }
        }
  }
  if (data != nullptr) {
        XFree(data);
    }
    return full_screen;
}
bool window_state_fixed(NativeWindow& window) {
  Atom type{};
  int format{};
  unsigned long count{};
  unsigned long remaining{};
  unsigned char* data = nullptr;
  bool fixed = false;
  if (XGetWindowProperty(window.runtime.display, window.xid, window.runtime.atom("_NET_WM_STATE"),
                         0, 64, False, XA_ATOM, &type, &format, &count, &remaining,
                         &data) == Success && type == XA_ATOM && format == 32) {
    const Atom fullscreen = window.runtime.atom("_NET_WM_STATE_FULLSCREEN");
    const Atom maximized_vertical = window.runtime.atom("_NET_WM_STATE_MAXIMIZED_VERT");
    const Atom maximized_horizontal = window.runtime.atom("_NET_WM_STATE_MAXIMIZED_HORZ");
    const Atom hidden = window.runtime.atom("_NET_WM_STATE_HIDDEN");
    const Atom* atoms = reinterpret_cast<const Atom*>(data);
    for (unsigned long index = 0; index < count; ++index) {
      if (atoms[index] == fullscreen || atoms[index] == maximized_vertical ||
          atoms[index] == maximized_horizontal || atoms[index] == hidden) {
                fixed = true;
            }
        }
  }
  if (data != nullptr) {
        XFree(data);
    }
    return fixed;
}
// Asks for a client area of `client_size` logical units (device_extent at
// the window's scale). The server or window manager answers with
// ConfigureNotify, which resizes the model on a later event.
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
      NativeWindow& native = *window;
      if (!std::isfinite(client_size.width) || !std::isfinite(client_size.height) ||
          client_size.width > 32768.0 || client_size.height > 32768.0 ||
          client_size.width < std::max(1.0, native.entry.options.minimum_size.width) ||
          client_size.height < std::max(1.0, native.entry.options.minimum_size.height)) {
                return {HostServiceError::invalid_argument};
            }
            if (native.fallback_fullscreen || window_state_fixed(native)) {
                return {HostServiceError::unsupported};
            }
            XResizeWindow(native.runtime.display, native.xid,
                    device_extent(client_size.width, native.scale()),
                    device_extent(client_size.height, native.scale()));
      XFlush(native.runtime.display);
      return {};
    } catch (...) { return {HostServiceError::backend_failure}; }
  }
};
struct PresentationImage final {
  XImage* value{};
  PresentationImage() = default;
  ~PresentationImage() {
    if (value != nullptr) {
      // Pixel storage is borrowed from NativeWindow::presentation, not Xlib.
      (*value).data = nullptr;
      XDestroyImage(value);
    }
  }
  PresentationImage(const PresentationImage&) = delete;
  PresentationImage& operator=(const PresentationImage&) = delete;
  PresentationImage(PresentationImage&&) = delete;
  PresentationImage& operator=(PresentationImage&&) = delete;
};

struct NativeChannel final {
  unsigned long mask{0};
  unsigned long maximum{0};
  unsigned shift{0};
};
// The channels in the raster's byte order (premultiplied BGRA8): blue,
// green, red, then alpha.
// Alpha's mask is 0 (and the channel contributes nothing) unless the
// window has the ARGB visual (stage T5, C4), whose pixel carries the
// raster's premultiplied alpha unchanged.
inline constexpr std::size_t native_alpha_channel = 3U;
struct NativePixels final {
  const unsigned char* source{};
  std::size_t source_stride{0};
  std::size_t destination_stride{0};
  int left{0};
  int top{0};
  int right{0};
  int bottom{0};
  using Channels = std::array<NativeChannel, 4>;
  Channels channels{};
  // The alpha bits set in every pixel: the ARGB window's alpha mask while
  // its grant is opaque (alpha 255), else 0.
  std::uint32_t opaque_bits{0};
};

unsigned long pack_native_pixel(const unsigned char* const pixel,
                                 const std::array<NativeChannel, 4>& channels) {
  unsigned long value = 0;
  for (std::size_t channel = 0; channel < channels.size(); ++channel) {
    const NativeChannel component = channels[channel];
    if (component.mask == 0) {
            continue;
        }
        const std::uint64_t intensity = static_cast<std::uint64_t>(pixel[channel]);
    const std::uint64_t scaled_value = (intensity * static_cast<std::uint64_t>(component.maximum) + 127U) / 255U;
    const unsigned long scaled = static_cast<unsigned long>(scaled_value);
    value |= (scaled << component.shift) & component.mask;
  }
  return value;
}
void convert_native_pixels32(XImage& image, const NativePixels& pixels) {
  for (int row = pixels.top; row < pixels.bottom; ++row) {
    const std::size_t source_row = static_cast<std::size_t>(row) * pixels.source_stride;
    const std::size_t destination_row = static_cast<std::size_t>(row) * pixels.destination_stride;
    for (int column = pixels.left; column < pixels.right; ++column) {
      const std::size_t offset = static_cast<std::size_t>(column) * 4U;
      const unsigned long value = pack_native_pixel(pixels.source + source_row + offset, pixels.channels);
      const std::uint32_t packed = static_cast<std::uint32_t>(value) | pixels.opaque_bits;
      std::memcpy(image.data + destination_row + offset, &packed, sizeof(packed));
    }
  }
}
// The common visual: 32-bit pixels in native byte order with blue, green and
// red in the low three bytes (Xvfb and most TrueColor servers). That is the
// raster's own layout, so each row is copied as it is: a depth-24 window
// ignores the fourth byte, and the ARGB window presenting alpha takes the
// raster's premultiplied alpha there.
void copy_native_pixels32_bgra(XImage& image, const NativePixels& pixels) {
  const std::size_t row_length = static_cast<std::size_t>(pixels.right - pixels.left) * 4U;
  for (int row = pixels.top; row < pixels.bottom; ++row) {
    const unsigned char* const source = pixels.source + static_cast<std::size_t>(row) * pixels.source_stride +
                                        static_cast<std::size_t>(pixels.left) * 4U;
    unsigned char* const destination = reinterpret_cast<unsigned char*>(image.data) +
                                       static_cast<std::size_t>(row) * pixels.destination_stride +
                                       static_cast<std::size_t>(pixels.left) * 4U;
    std::memcpy(destination, source, row_length);
  }
}
// The fallback for other 32-bit visuals in native byte order with 8-bit
// channels: each channel is a byte moved into place; no scaling. Without an
// alpha channel the alpha term is masked to 0.
void convert_native_pixels32_bytes(XImage& image, const NativePixels& pixels) {
  const unsigned blue = pixels.channels[0].shift;
  const unsigned green = pixels.channels[1].shift;
  const unsigned red = pixels.channels[2].shift;
  const NativeChannel alpha_channel = pixels.channels[native_alpha_channel];
  const unsigned alpha = alpha_channel.shift;
  const std::uint32_t alpha_keep = alpha_channel.mask != 0 ? 0xFFFFFFFFU : 0U;
  for (int row = pixels.top; row < pixels.bottom; ++row) {
    const unsigned char* source = pixels.source + static_cast<std::size_t>(row) * pixels.source_stride +
                                  static_cast<std::size_t>(pixels.left) * 4U;
    unsigned char* destination = reinterpret_cast<unsigned char*>(image.data) +
                                 static_cast<std::size_t>(row) * pixels.destination_stride +
                                 static_cast<std::size_t>(pixels.left) * 4U;
    for (int column = pixels.left; column < pixels.right; ++column) {
      const std::uint32_t packed = (static_cast<std::uint32_t>(source[0]) << blue) |
                                   (static_cast<std::uint32_t>(source[1]) << green) |
                                   (static_cast<std::uint32_t>(source[2]) << red) |
                                   ((static_cast<std::uint32_t>(source[3]) << alpha) & alpha_keep) |
                                   pixels.opaque_bits;
      std::memcpy(destination, &packed, sizeof(packed));
      source += 4;
      destination += 4;
    }
  }
}
void convert_native_pixels_generic(XImage& image, const NativePixels& pixels) {
  for (int row = pixels.top; row < pixels.bottom; ++row) {
    const std::size_t source_row = static_cast<std::size_t>(row) * pixels.source_stride;
    for (int column = pixels.left; column < pixels.right; ++column) {
      const std::size_t offset = static_cast<std::size_t>(column) * 4U;
      const unsigned long value = pack_native_pixel(pixels.source + source_row + offset, pixels.channels);
      XPutPixel(&image, column, row, value | pixels.opaque_bits);
    }
  }
}
} // namespace

std::optional<NativePresentKernel> convert_present_rectangle(XImage& image, const NativePresentSource& source,
                                                             const int left, const int top, const int right,
                                                             const int bottom) {
  NativePixels pixels{};
  pixels.source = source.pixels;
  pixels.source_stride = source.row_bytes;
  pixels.destination_stride = static_cast<std::size_t>(image.bytes_per_line);
  pixels.left = left;
  pixels.top = top;
  pixels.right = right;
  pixels.bottom = bottom;
  // The raster's alpha is presented only while a non-opaque backdrop is
  // granted; an ARGB window under an opaque grant presents alpha 255.
  const unsigned long presented_alpha_mask = source.present_alpha ? source.alpha_mask : 0UL;
  const stx::Array<unsigned long, 4> masks{image.blue_mask, image.green_mask, image.red_mask, presented_alpha_mask};
  if (source.alpha_mask > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    pixels.opaque_bits = source.present_alpha ? 0U : static_cast<std::uint32_t>(source.alpha_mask);
  std::size_t next_masks_position = 0;
  for (const unsigned long& masks_item : masks.view()) {
      const std::size_t channel = next_masks_position;
      ++next_masks_position;
    if (masks_item > std::numeric_limits<std::uint32_t>::max()) {
            return std::nullopt;
        }
        pixels.channels[channel].mask = masks_item;
    if (masks_item != 0) {
      pixels.channels[channel].shift = static_cast<unsigned>(std::countr_zero(masks_item));
      pixels.channels[channel].maximum = masks_item >> pixels.channels[channel].shift;
    }
  }
  const bool native32 = image.bits_per_pixel == 32 &&
      (image.byte_order == LSBFirst) == (std::endian::native == std::endian::little);
  bool byte_channels = native32;
  for (std::size_t channel = 0; channel < pixels.channels.size(); ++channel) {
    // An absent alpha channel (mask 0) does not stop the byte path.
    if (channel == native_alpha_channel && pixels.channels[channel].mask == 0) {
            continue;
        }
        if (pixels.channels[channel].maximum != 255U || pixels.channels[channel].shift % 8U != 0U ||
        pixels.channels[channel].shift > 24U) {
            byte_channels = false;
        }
    }
  // The raster's own layout: blue, green, red at bytes 0, 1, 2, and alpha
  // either at byte 3 (presented) or absent, with no opaque bits to set.
  const NativePixels::Channels& channels = pixels.channels;
  const bool alpha_as_is = channels[native_alpha_channel].mask == 0
      ? pixels.opaque_bits == 0U
      : channels[native_alpha_channel].shift == 24U;
  if (byte_channels && channels[0].shift == 0U && channels[1].shift == 8U && channels[2].shift == 16U &&
      alpha_as_is) {
    copy_native_pixels32_bgra(image, pixels);
    return NativePresentKernel::plain_copy;
  }
  if (byte_channels) {
    convert_native_pixels32_bytes(image, pixels);
    return NativePresentKernel::byte_channels;
  }
  if (native32) {
    convert_native_pixels32(image, pixels);
    return NativePresentKernel::scaled32;
  }
  convert_native_pixels_generic(image, pixels);
  return NativePresentKernel::generic;
}

namespace {

// Whether the invalidation overlay still needs fade presents: an area drawn
// at the last present and either an outline still showing (it fades, or
// expires at the next present, which presents its area again) or the
// overlay turned off (its areas are presented from the raster once). The
// counters card alone (the diagnostic overlay) needs none: it is presented
// again with each paint. UI thread.
bool invalidation_overlay_fading(NativeWindow& window) {
  if (window.overlay_drawn.empty()) {
        return false;
    }
    InvalidationOverlay* const overlay = (*window.entry.model).invalidation_overlay();
  return overlay == nullptr || !(*overlay).empty();
}

// The invalidation overlay at present time: copies the bounding box of the
// requested rectangles and of the areas the outlines cover now and covered
// at the last present from the raster's `source` pixels into the window's
// scratch frame, composites the outlines there, and fills
// window.overlay_present with every rectangle the present must copy.
// Returns the scratch pixels, or null when there is nothing to draw (the
// raster is presented as it is). The raster is never drawn on, so the
// overlay damages nothing. UI thread.
const unsigned char* compose_invalidation_overlay(NativeWindow& window, InvalidationOverlay* overlay,
                                                  const std::span<const Rect> requested,
                                                  const unsigned char* source, std::uint32_t width,
                                                  std::uint32_t height, std::size_t row_bytes) {
  const InvalidationClock::time_point now = InvalidationClock::now();
  window.overlay_regions.clear();
  if (overlay != nullptr) {
    (*overlay).expire(now);
    (*overlay).fill_regions(window.scale(), width, height, window.overlay_regions);
  }
  if (window.overlay_regions.empty() && window.overlay_drawn.empty()) {
        return nullptr;
    }
    window.overlay_present.assign(requested.begin(), requested.end());
  for (const DevicePixelRect& region : window.overlay_regions) {
    window.overlay_present.push_back(Rect{static_cast<double>(region.left), static_cast<double>(region.top),
        static_cast<double>(region.right - region.left), static_cast<double>(region.bottom - region.top)});
  }
  for (const DevicePixelRect& region : window.overlay_drawn) {
    window.overlay_present.push_back(Rect{static_cast<double>(region.left), static_cast<double>(region.top),
        static_cast<double>(region.right - region.left), static_cast<double>(region.bottom - region.top)});
  }
  const std::int32_t frame_width = static_cast<std::int32_t>(width);
  const std::int32_t frame_height = static_cast<std::int32_t>(height);
  DevicePixelRect box{frame_width, frame_height, 0, 0};
  for (const Rect& rectangle : window.overlay_present) {
    if (!rectangle.finite() || rectangle.empty()) {
            continue;
        }
        box.left = std::min(box.left, std::clamp<std::int32_t>(
        gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rectangle.x)), 0, frame_width));
    box.top = std::min(box.top, std::clamp<std::int32_t>(
        gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rectangle.y)), 0, frame_height));
    box.right = std::max(box.right, std::clamp<std::int32_t>(
        gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rectangle.right())), 0, frame_width));
    box.bottom = std::max(box.bottom, std::clamp<std::int32_t>(
        gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rectangle.bottom())), 0, frame_height));
  }
  window.overlay_drawn.swap(window.overlay_regions);
  if (box.right <= box.left || box.bottom <= box.top) {
        return nullptr;
    }
    const std::size_t frame_bytes = row_bytes * static_cast<std::size_t>(height);
  if (window.overlay_scratch.size() != frame_bytes) {
        window.overlay_scratch.assign(frame_bytes, std::byte{0});
    }
    const std::size_t row_offset = static_cast<std::size_t>(box.left) * 4U;
  const std::size_t row_length = static_cast<std::size_t>(box.right - box.left) * 4U;
  for (std::int32_t y = box.top; y < box.bottom; ++y) {
    const std::size_t offset = static_cast<std::size_t>(y) * row_bytes + row_offset;
    std::memcpy(window.overlay_scratch.data() + offset, source + offset, row_length);
  }
  InvalidationOverlayTarget target{};
  target.pixels = std::span<std::byte>(window.overlay_scratch);
  target.width = width;
  target.height = height;
  target.row_bytes = row_bytes;
  // The outer band beneath the outlines, as every present shows it.
  if ((*window.entry.model).composes_at_present()) {
        (*window.entry.model).compose_band(target, window.scale(), box);
    }
    if (overlay != nullptr) {
        (*overlay).compose(target, window.scale(), now, box);
    }
    const unsigned char* const composed = reinterpret_cast<const unsigned char*>(window.overlay_scratch.data());
  return composed;
}

// The outer band and the focus ring composed at present time (owner
// rulings, 2026-12-04 and 2026-12-15): when a requested rectangle (device
// pixels) reaches one of their areas, copies each requested rectangle from
// the raster's `source` pixels into the window's scratch frame and composes
// them there. Returns the scratch pixels, or null when no rectangle reaches
// one (the raster is presented as it is). The raster is never drawn on. UI thread.
const unsigned char* compose_presented_band(NativeWindow& window, const std::span<const Rect> requested,
                                            const unsigned char* source, std::uint32_t width,
                                            std::uint32_t height, std::size_t row_bytes) {
  Window& model = *window.entry.model;
  if (!model.composes_at_present() || requested.empty()) {
        return nullptr;
    }
    const SurfaceRoot::PresentAreas strips = model.present_areas(window.scale(), width, height);
  const std::int32_t frame_width = static_cast<std::int32_t>(width);
  const std::int32_t frame_height = static_cast<std::int32_t>(height);
  window.band_boxes.clear();
  bool meets = false;
  for (const Rect& rectangle : requested) {
    if (!rectangle.finite() || rectangle.empty()) {
            continue;
        }
        DevicePixelRect box{};
    const std::int32_t left = gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rectangle.x));
    const std::int32_t top = gui_forms::detail::saturating_cast<std::int32_t>(std::floor(rectangle.y));
    const std::int32_t right = gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rectangle.right()));
    const std::int32_t bottom = gui_forms::detail::saturating_cast<std::int32_t>(std::ceil(rectangle.bottom()));
    box.left = std::clamp<std::int32_t>(left, 0, frame_width);
    box.top = std::clamp<std::int32_t>(top, 0, frame_height);
    box.right = std::clamp<std::int32_t>(right, box.left, frame_width);
    box.bottom = std::clamp<std::int32_t>(bottom, box.top, frame_height);
    if (box.right <= box.left || box.bottom <= box.top) {
            continue;
        }
        window.band_boxes.push_back(box);
    for (const DevicePixelRect& strip : strips) {
      meets = meets || (strip.right > strip.left && strip.bottom > strip.top && box.left < strip.right &&
                        strip.left < box.right && box.top < strip.bottom && strip.top < box.bottom);
    }
  }
  if (!meets) {
    window.band_boxes.clear();
    return nullptr;
  }
  const std::size_t frame_bytes = row_bytes * static_cast<std::size_t>(height);
  if (window.overlay_scratch.size() != frame_bytes) {
        window.overlay_scratch.assign(frame_bytes, std::byte{0});
    }
    InvalidationOverlayTarget target{};
  target.pixels = std::span<std::byte>(window.overlay_scratch);
  target.width = width;
  target.height = height;
  target.row_bytes = row_bytes;
  for (const DevicePixelRect& box : window.band_boxes) {
    const std::size_t row_offset = static_cast<std::size_t>(box.left) * 4U;
    const std::size_t row_length = static_cast<std::size_t>(box.right - box.left) * 4U;
    for (std::int32_t y = box.top; y < box.bottom; ++y) {
      const std::size_t offset = static_cast<std::size_t>(y) * row_bytes + row_offset;
      std::memcpy(window.overlay_scratch.data() + offset, source + offset, row_length);
    }
    model.compose_band(target, window.scale(), box);
  }
  window.band_boxes.clear();
  const unsigned char* const composed = reinterpret_cast<const unsigned char*>(window.overlay_scratch.data());
  return composed;
}

// The window's presentation shim, made at its first present: the copy path,
// with host scroll as the process's policy (GUI_FORMS_PRESENT=scroll) turns
// it on. The X11 Present direct path was retired (docs/user/presentation.md).
presentation::PresentationShim& window_presenter(NativeWindow& window) {
  if (window.presenter) {
        return *window.presenter;
    }
    const presentation::PresentPolicy policy = presentation::present_policy_from_environment();
  window.copy_path.scroll_enabled = policy.host_scroll;
  window.host_scroll_policy = policy.host_scroll;
  window.presenter = std::make_unique<presentation::PresentationShim>(&window.copy_path, nullptr, nullptr);
  return *window.presenter;
}

} // namespace

bool X11CopyPath::scrolls() const noexcept {
  // XCopyArea reads the window's own pixels, which are kept only while a
  // compositing manager redirects it; without one, obscured parts would
  // move as garbage.
  const bool kept = scroll_enabled && window_.compositor_running;
  return kept;
}

bool X11CopyPath::scroll(const presentation::PresentScrollPlan& plan) {
  if (!scrolls() || !plan.moves()) {
        return false;
    }
    // The band and the focus ring lie on the window, not in the raster:
  // where they are now, and where the last present left them.
  const SurfaceRoot::PresentAreas composed = (*window_.entry.model).present_areas(
      window_.scale(), window_.raster.pixel_width(), window_.raster.pixel_height());
  if (presentation::scroll_meets_composed(plan, {composed.begin(), composed.count()}) ||
      presentation::scroll_meets_composed(plan, {window_.shown_composed.begin(), window_.shown_composed.count()})) {
    return false;
  }
  const presentation::PresentRect from = plan.source;
  const presentation::PresentRect to = plan.destination;
  XCopyArea(window_.runtime.display, window_.xid, window_.xid, window_.gc, from.left, from.top,
            static_cast<unsigned>(from.right - from.left), static_cast<unsigned>(from.bottom - from.top), to.left,
            to.top);
  return true;
}

// Copies each rectangle of the source to the window (stage DP partial
// present): one native image for the raster, converted and submitted
// rectangle by rectangle. Returns failed, copying nothing, when the native
// image cannot be made or its layout is not one the conversion writes; a
// mask wider than 32 bits fails before the first rectangle. Source and
// native conversion storage are disjoint, and both borrows end before the
// renderer can begin another frame.
presentation::PresentOutcome X11CopyPath::copy(const presentation::PresentSourcePixels& source,
                                               std::span<const presentation::PresentRect> rects) {
  NativeWindow& window = window_;
  render::SkiaRaster& raster = window.raster;
  const std::uint32_t width = raster.pixel_width();
  const std::uint32_t height = raster.pixel_height();
  NativePresentSource present{};
  present.pixels = reinterpret_cast<const unsigned char*>(source.pixels);
  present.row_bytes = source.row_bytes;
  present.alpha_mask = alpha_mask;
  present.present_alpha = present_alpha;
  PresentationImage owner{};
  Display* const display = window.runtime.display;
  // The shared-memory image where MIT-SHM works (audit G4/N67): the server
  // reads the converted pixels from the segment instead of the socket.
  // Otherwise a client image over window.presentation, sent by XPutImage.
  const bool shared = window.shared_image.prepare(display, window.visual, window.depth, width, height);
  if (!shared) {
    // The window's own visual and depth: the ARGB visual's for a window
    // made with it (stage T5, C4).
    owner.value = XCreateImage(display, window.visual, static_cast<unsigned>(window.depth), ZPixmap, 0,
        nullptr, width, height, 32, 0);
    if (owner.value == nullptr) {
            return presentation::PresentOutcome::failed;
        }
    }
  XImage& image = shared ? *window.shared_image.image() : *owner.value;
  const std::size_t maximum_row = static_cast<std::size_t>(width) * 4U;
  if (image.bytes_per_line <= 0 || image.bits_per_pixel <= 0 || image.bits_per_pixel > 32 ||
      static_cast<std::size_t>(image.bytes_per_line) > maximum_row || present.row_bytes < maximum_row) {
        return presentation::PresentOutcome::failed;
    }
    const std::size_t bytes = static_cast<std::size_t>(image.bytes_per_line) * static_cast<std::size_t>(height);
  if (bytes > 64U * 1024U * 1024U) {
        return presentation::PresentOutcome::failed;
    }
    if (!shared) {
    window.presentation.resize(bytes);
    image.data = window.presentation.data();
  }
  // The copy alone is timed: conversion, XPutImage and the flush.
  const std::chrono::steady_clock::time_point copy_started = std::chrono::steady_clock::now();
  for (std::size_t index = 0; index < rects.size(); ++index) {
    const presentation::PresentRect rectangle = rects[index];
    if (rectangle.empty()) {
            continue;
        }
        const int left = rectangle.left;
    const int top = rectangle.top;
    const int right = rectangle.right;
    const int bottom = rectangle.bottom;
    // Fails only for masks wider than 32 bits, so before any rectangle.
    if (!convert_present_rectangle(image, present, left, top, right, bottom)) {
            return presentation::PresentOutcome::failed;
        }
        const unsigned columns = static_cast<unsigned>(right - left);
    const unsigned rows = static_cast<unsigned>(bottom - top);
    if (shared) {
            window.shared_image.put(window.xid, window.gc, left, top, columns, rows);
        } else {
            XPutImage(display, window.xid, window.gc, &image, left, top, left, top, columns, rows);
        }
        if (copied != nullptr) {
      (*copied).device_pixels += static_cast<std::uint64_t>(columns) * static_cast<std::uint64_t>(rows);
      ++(*copied).rectangles;
    }
  }
  // The shared segment is written again by the next present, so the server
  // must have read it first.
  if (shared) {
        window.shared_image.finish();
    } else {
        XFlush(display);
    }
    if (copied != nullptr) {
    (*copied).copy_nanoseconds += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - copy_started).count());
  }
  // Xlib submission is not a server-error/physical-display atomicity guarantee.
  return presentation::PresentOutcome::presented;
}

namespace {

// Presents the raster's rectangles through the window's presentation shim.
// `requested` is in logical units; each rectangle is taken to device pixels
// at the window's scale (the boundary conversion), clipped to the window
// and widened to whole pixels, as before the shim. Returns false, copying
// nothing, when the raster or the native image cannot be used; `copied`
// then stays empty. `scrolls` are the host scrolls the raster's pixels
// took since the last present (device pixels), applied before the damage
// where the path can move presented pixels.
// The window's draw trace: a present of the device rectangles `sent`,
// begun at `started`, in logical units.
void note_traced_present(NativeWindow& window, const std::chrono::steady_clock::time_point started,
                         const std::span<const presentation::PresentRect> sent) {
  const double scale = window.scale();
  gui_forms::DrawTraceDraw traced{};
  traced.kind = gui_forms::DrawTraceDrawKind::host_present;
  traced.started = started;
  DamageRegion bounds{};
  for (const presentation::PresentRect& device : sent) {
    const Rect logical{static_cast<double>(device.left) / scale, static_cast<double>(device.top) / scale,
                       static_cast<double>(device.right - device.left) / scale,
                       static_cast<double>(device.bottom - device.top) / scale};
    traced.rectangles.push_back(logical);
    bounds.add(logical);
  }
  traced.bounds = bounds.bounds();
  const std::chrono::nanoseconds spent = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now() - started);
  traced.duration_nanoseconds = static_cast<std::uint64_t>(spent.count());
  traced.presented = true;
  (*window.entry.model).note_draw(traced);
}

bool present_raster_rectangles(NativeWindow& window, const std::span<const Rect> requested,
                               PresentedArea& copied,
                               std::span<const presentation::PresentScroll> scrolls = {}) {
  // The first-frame show's staging (first_frame_show.hpp): the window is
  // unmapped and its contents would be discarded, so the frame stays in the
  // raster for the first Expose to copy. Nothing is copied; the frame counts
  // as presented, so the model's paint is acknowledged as on screen.
  if (window.first_show_staging) {
        return true;
    }
    render::SkiaRaster& raster = window.raster;
  const std::uint32_t width = raster.pixel_width();
  const std::uint32_t height = raster.pixel_height();
  const unsigned char* const source = static_cast<const unsigned char*>(raster.pixels());
  if (source == nullptr || width == 0 || height == 0 || width > 16384 || height > 16384) {
        return false;
    }
    if (window.reported.width == 0U || window.reported.height == 0U) {
        return false;
    }
    const double visible_width = std::min(static_cast<double>(width), static_cast<double>(window.reported.width));
  const double visible_height = std::min(static_cast<double>(height), static_cast<double>(window.reported.height));
  const Rect extent{0.0, 0.0, visible_width, visible_height};
  NativePresentSource present{};
  present.pixels = source;
  present.row_bytes = raster.row_bytes();
  // The logical rectangles in device pixels, into the window's reused list.
  const double scale = window.scale();
  window.present_device.clear();
  window.present_device.reserve(requested.size());
  for (std::size_t index = 0; index < requested.size(); ++index) {
    const Rect logical = requested[index];
    window.present_device.push_back(
        Rect{logical.x * scale, logical.y * scale, logical.width * scale, logical.height * scale});
  }
  // The invalidation overlay, while it is on or an outline was last shown:
  // the present copies the composited scratch frame, outlines included. Off,
  // this is one relaxed load and a size test.
  std::span<const Rect> rectangles = window.present_device;
  InvalidationOverlay* const overlay = (*window.entry.model).invalidation_overlay();
  bool overlay_composed = false;
  if (overlay != nullptr || !window.overlay_drawn.empty()) {
    const unsigned char* const composed =
        compose_invalidation_overlay(window, overlay, window.present_device, source, width, height,
                                     present.row_bytes);
    if (composed != nullptr) {
      present.pixels = composed;
      rectangles = window.overlay_present;
      overlay_composed = true;
    }
  }
  // The outer band composed at present time (owner ruling, 2026-12-04),
  // where the overlay's copy did not compose it already.
  if (!overlay_composed) {
    const unsigned char* const composed =
        compose_presented_band(window, window.present_device, source, width, height, present.row_bytes);
    if (composed != nullptr) {
            present.pixels = composed;
        }
    }
  // Each rectangle clipped to the window and widened to whole device
  // pixels; rectangles that are not finite or are empty are dropped.
  window.present_rects.clear();
  window.present_rects.reserve(rectangles.size());
  for (std::size_t index = 0; index < rectangles.size(); ++index) {
    const Rect rectangle = rectangles[index];
    if (!rectangle.finite()) {
            continue;
        }
        const Rect clipped = Rect::intersection(rectangle, extent);
    if (clipped.empty()) {
            continue;
        }
        // Clipped to the frame's extent above, so each edge fits.
    const presentation::PresentRect device{static_cast<std::int32_t>(std::floor(clipped.x)),
                                           static_cast<std::int32_t>(std::floor(clipped.y)),
                                           static_cast<std::int32_t>(std::ceil(clipped.right())),
                                           static_cast<std::int32_t>(std::ceil(clipped.bottom()))};
    window.present_rects.push_back(device);
  }
  presentation::PresentationShim& presenter = window_presenter(window);
  presentation::PresentFrame frame{};
  frame.source.pixels = reinterpret_cast<const std::byte*>(present.pixels);
  frame.source.row_bytes = present.row_bytes;
  frame.source.extent = presentation::PresentExtent{gui_forms::detail::saturating_cast<std::uint32_t>(visible_width),
                                                    gui_forms::detail::saturating_cast<std::uint32_t>(visible_height)};
  frame.damage = window.present_rects;
  frame.scrolls = scrolls;
  window.copy_path.alpha_mask = window.alpha_mask;
  window.copy_path.present_alpha = window.present_alpha;
  window.copy_path.copied = &copied;
  // The extended sync counter odd while the frame is sent and even after,
  // so the compositor times it (NativeWindow::begin_frame_sync).
  const std::chrono::steady_clock::time_point present_started = std::chrono::steady_clock::now();
  window.begin_frame_sync();
  const presentation::PresentReport report = presenter.present(frame);
  window.end_frame_sync();
  window.copy_path.copied = nullptr;
  if (report.path == presentation::PresentPath::direct) {
    copied.device_pixels += report.pixels;
    copied.rectangles += report.rects;
  }
  const bool presented = report.outcome == presentation::PresentOutcome::presented;
  if (presented) {
    window.shown_composed = (*window.entry.model).present_areas(scale, width, height);
  }
  // The window's draw trace (MCP inspect "draw"): X11 draws nothing on its
  // own, so a draw is this present, of the rectangles it sent.
  if (presented && (*window.entry.model).draw_traced()) {
    note_traced_present(window, present_started, window.present_rects);
  }
  return presented;
}

#if defined(GUI_FORMS_PREPARED_TEXT)
// Returns true when a frame was presented and its damage acknowledged.
bool update_prepared_window(NativeWindow& window) {
  render::SkiaRaster& raster = window.raster;
  const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  stxlib::Optional<PaintReceipt> committed{};
  // A paint tick is housekeeping: a control's exception is not caught (the X
  // event loop is the fail-fast boundary); its budget is the model's
  // paint_within_budget. The one exception taken here is core's typed
  // prepared-text refusal (a stale or cancelled layout, PreparedTextPaintFailure):
  // an expected alternative that aborts this candidate and keeps the
  // presented front.
  const bool images_ready = raster.synchronize_images((*window.entry.model).image_resources());
  if (images_ready) {
    const PreparedTextStatus begun = raster.begin_prepared_frame(window.extent, window.damage);
    if (begun == PreparedTextStatus::success) {
      stxlib::Optional<PaintReceipt> receipt{};
      try {
        receipt = (*window.entry.model).paint(raster, window.damage.rectangles());
      } catch (const gui_forms::detail::PreparedTextPaintFailure&) {
        receipt.reset();
      }
      raster.end_frame();
      if (receipt.present()) {
        const PreparedTextStatus status = raster.commit_prepared_frame(*receipt.value());
        if (status == PreparedTextStatus::success) {
                    committed.set(*receipt.value());
                } else {
                    raster.abort_prepared_frame();
                }
            } else {
                raster.abort_prepared_frame();
            }
        } else {
            raster.abort_prepared_frame();
        }
    } else {
        raster.abort_prepared_frame();
    }
    const PaintReceipt front = raster.prepared_front_receipt();
  if (!front || raster.prepared_front_scale() != window.scale()) {
        return false;
    }
    bool presented = false;
  PresentedArea copied;
  presented = present_raster_rectangles(window, window.damage.rectangles(), copied);
  if (!presented || committed.absent()) {
        return false;
    }
    const std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();
  const std::chrono::nanoseconds duration = std::chrono::duration_cast<std::chrono::nanoseconds>(finished - started);
  const std::uint64_t elapsed = static_cast<std::uint64_t>(duration.count());
  const bool acknowledged = window.report_presented(committed, elapsed, copied);
  if (acknowledged) {
        window.damage.clear();
    } else {
    // An exposure can repaint an already acknowledged revision. Clear only if
    // that exact front is still the current, presented model surface.
    const PaintLeaseSnapshot lease = (*window.entry.model).paint_lease_snapshot();
    if (lease.surface_epoch == front.surface_epoch && lease.content_revision == front.rendered_revision &&
        lease.presented_revision == front.rendered_revision && raster.prepared_front_matches(window.extent)) {
            window.damage.clear();
        }
    }
  return window.damage.empty();
}
#endif
std::uint64_t now_ns() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}
Modifier modifiers(unsigned state) {
  Modifier result = Modifier::none;
  if ((state & ShiftMask) != 0U) {
        result = result | Modifier::shift;
    }
    if ((state & ControlMask) != 0U) {
        result = result | Modifier::control;
    }
    if ((state & Mod1Mask) != 0U) {
        result = result | Modifier::alt;
    }
    if ((state & Mod4Mask) != 0U) {
        result = result | Modifier::meta;
    }
    return result;
}
std::uint32_t key_usage(KeySym key) {
  if (key >= XK_a && key <= XK_z) {
        return PhysicalKey::a + static_cast<std::uint32_t>(key - XK_a);
    }
    if (key >= XK_1 && key <= XK_9) {
        return 0x1EU + static_cast<std::uint32_t>(key - XK_1);
    }
    if (key >= XK_F1 && key <= XK_F12) {
        return PhysicalKey::f1 + static_cast<std::uint32_t>(key - XK_F1);
    }
    switch (key) {
  case XK_0:
    return 0x27U;
  case XK_Return:
  case XK_KP_Enter:
    return PhysicalKey::enter;
  case XK_Escape:
    return PhysicalKey::escape;
  case XK_Menu:
    return PhysicalKey::context_menu;
  case XK_BackSpace:
    return PhysicalKey::backspace;
  case XK_Tab:
  case XK_ISO_Left_Tab:
    return PhysicalKey::tab;
  case XK_space:
    return PhysicalKey::space;
  case XK_minus:
    return PhysicalKey::minus;
  case XK_equal:
    return PhysicalKey::equal;
  case XK_Insert:
    return PhysicalKey::insert;
  case XK_Home:
    return PhysicalKey::home;
  case XK_End:
    return PhysicalKey::end;
  case XK_Page_Up:
    return PhysicalKey::page_up;
  case XK_Page_Down:
    return PhysicalKey::page_down;
  case XK_Delete:
    return PhysicalKey::delete_forward;
  case XK_Right:
    return PhysicalKey::right;
  case XK_Left:
    return PhysicalKey::left;
  case XK_Down:
    return PhysicalKey::down;
  case XK_Up:
    return PhysicalKey::up;
  case XK_KP_Add:
    return PhysicalKey::keypad_plus;
  case XK_KP_Subtract:
    return PhysicalKey::keypad_minus;
  case XK_bracketleft:
    return 0x2FU;
  case XK_bracketright:
    return 0x30U;
  case XK_backslash:
    return 0x31U;
  case XK_semicolon:
    return 0x33U;
  case XK_apostrophe:
    return 0x34U;
  case XK_grave:
    return 0x35U;
  case XK_comma:
    return 0x36U;
  case XK_period:
    return 0x37U;
  case XK_slash:
    return 0x38U;
  // The modifiers with their sides, the lock keys and the keypad (key
  // input for games and Windows Forms KeyDown, 0.5).
  case XK_Shift_L:
    return PhysicalKey::left_shift;
  case XK_Shift_R:
    return PhysicalKey::right_shift;
  case XK_Control_L:
    return PhysicalKey::left_control;
  case XK_Control_R:
    return PhysicalKey::right_control;
  case XK_Alt_L:
  case XK_Meta_L:
    return PhysicalKey::left_alt;
  case XK_Alt_R:
  case XK_Meta_R:
  case XK_ISO_Level3_Shift:
    return PhysicalKey::right_alt;
  case XK_Super_L:
    return PhysicalKey::left_meta;
  case XK_Super_R:
    return PhysicalKey::right_meta;
  case XK_Caps_Lock:
    return 0x39U;
  case XK_Print:
    return 0x46U;
  case XK_Scroll_Lock:
    return 0x47U;
  case XK_Pause:
    return 0x48U;
  case XK_Num_Lock:
    return 0x53U;
  case XK_KP_Divide:
    return 0x54U;
  case XK_KP_Multiply:
    return 0x55U;
  case XK_KP_Insert:
    return 0x62U;
  case XK_KP_Delete:
    return 0x63U;
  case XK_KP_End:
    return 0x59U;
  case XK_KP_Down:
    return 0x5AU;
  case XK_KP_Page_Down:
    return 0x5BU;
  case XK_KP_Left:
    return 0x5CU;
  case XK_KP_Begin:
    return 0x5DU;
  case XK_KP_Right:
    return 0x5EU;
  case XK_KP_Home:
    return 0x5FU;
  case XK_KP_Up:
    return 0x60U;
  case XK_KP_Page_Up:
    return 0x61U;
  case XK_less:
    return 0x64U;
  default:
    return 0U;
  }
}
// Where the bundled faces come from: the embedded font pack, or in a development build
// (GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY) the first of GUI_FORMS_FONT_DIR and the checkout's
// assets/fonts that holds the required faces. None only when the pack does not open, which
// locate_bundled_fonts counts and reports (bundled_font_diagnostics, bundled_font_refusal).
gui_forms::detail::BundledFontLocation fonts_location() {
  std::array<gui_forms::detail::BundledFontCandidate, 2> candidates{};
  candidates[0].source = gui_forms::BundledFontSource::environment;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  // A high-integrity build reads no environment variable (cmake/HighIntegrity.cmake).
  const char *override_path = gui_forms::detail::environment_value("GUI_FORMS_FONT_DIR");
  if (override_path != nullptr) {
        candidates[0].directory = override_path;
    }
#endif
  candidates[1].source = gui_forms::BundledFontSource::source_tree;
  candidates[1].directory = gui_forms::detail::development_source_font_directory();
  const gui_forms::detail::BundledFontLocation location =
      gui_forms::detail::locate_bundled_fonts(candidates);
  return location;
}
// Every window borrows the process's one bundled font set: each face is decoded (or read)
// once, checked and sealed read-only (gui_forms::detail::BundledFontSet), then shared.
// Throws with the lookup's refusal (bundled_font_refusal) when there is no source, and with
// the pack's refusal when a required face was refused.
void register_fonts(render::SkiaRaster &raster) {
  const gui_forms::detail::BundledFontLocation location = fonts_location();
  if (location.source == gui_forms::BundledFontSource::none) {
        throw std::runtime_error(gui_forms::bundled_font_refusal());
    }
    const std::shared_ptr<gui_forms::detail::BundledFontSet> set =
      gui_forms::detail::shared_bundled_font_set(location, gui_forms::host::posix_sealed_pages());
  if (!raster.register_bundled_fonts(set)) {
    std::string message = "Cannot load the bundled GUI.Forms fonts from ";
    message += gui_forms::bundled_font_source_name(location.source);
    if (!location.directory.empty()) {
            message += " (" + location.directory.string() + ")";
        }
        const std::string refusal = gui_forms::bundled_font_pack_refusal();
    if (!refusal.empty()) {
            message += ": " + refusal;
        }
        throw std::runtime_error(message);
  }
}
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
  HostClipboardTextResult operator()() const {
    return (*(*window).services).read_clipboard_text();
  }
};
struct WriteText final {
  NativeWindow *window;
  HostServiceStatus operator()(std::string_view text) const {
    return (*(*window).services).write_clipboard_text(text);
  }
};
// The session-ending signal handler's state (Runtime::terminate_installed):
// the flag it sets and the wake pipe it writes, both written only while a
// handler is installed. Async-signal-safe: a sig_atomic_t store and write.
volatile std::sig_atomic_t session_end_signalled = 0;
volatile int session_end_wake = -1;
void session_end_signal(int) {
  // The write may set errno (EAGAIN on a full pipe) in the code the signal
  // interrupted; it is restored before returning (A-gf-host-01-F7).
  const int saved_errno = errno;
  session_end_signalled = 1;
  const int descriptor = session_end_wake;
  const char byte = 1;
  if (descriptor >= 0) {
        static_cast<void>(::write(descriptor, &byte, 1));
    }
    errno = saved_errno;
}
// Installs session_end_signal for signal_number when its disposition is the
// default; previous receives the action to restore. Returns whether it
// installed.
bool install_session_end_signal(int signal_number, struct sigaction &previous) {
  if (sigaction(signal_number, nullptr, &previous) != 0) {
        return false;
    }
    if ((previous.sa_flags & SA_SIGINFO) != 0 || previous.sa_handler != SIG_DFL) {
        return false;
    }
    struct sigaction action{};
  action.sa_handler = session_end_signal;
  sigemptyset(&action.sa_mask);
  action.sa_flags = SA_RESTART;
  return sigaction(signal_number, &action, nullptr) == 0;
}
} // namespace
WakePipe::~WakePipe() {
  for (unsigned i = 0; i < 2; ++i) {
        if (descriptors[i] >= 0) {
            ::close(descriptors[i]);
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
Runtime::Runtime() {
  // The process locale is the program's, not the library's: the host does
  // not change it (setlocale would change number text and character classes
  // for the whole process; std-rules locale-change). Xlib's input method
  // below follows whatever LC_CTYPE the program set: in the C locale
  // Xutf8LookupString still gives each key's UTF-8 text, and a program that
  // wants the environment's input methods and compose sequences calls
  // setlocale(LC_CTYPE, "") itself before the application starts.
  // The connection Application::create opened (linux_host_start.hpp), or
  // a new one.
  display = gui_forms::host::take_linux_connected_display();
  if (display == nullptr) {
        display = XOpenDisplay(nullptr);
    }
    if (display == nullptr) {
        throw std::runtime_error("Cannot open the X11 display");
    }
    start();
}
Runtime::Runtime(const RuntimeGuest &embedder) : guest_parent(embedder.parent), guest(true) {
  // The embedder's display by its name: never the environment's DISPLAY.
  const char *const name = embedder.embedder != nullptr ? XDisplayString(embedder.embedder) : nullptr;
  if (name == nullptr || embedder.parent == 0) {
    throw std::invalid_argument("GUI.Forms guest: the X11 parent needs its window and display");
  }
  // stxc-wait: host-unbounded the X server's connect, as the run's own XOpenDisplay (Xlib has no deadline)
  display = XOpenDisplay(name);
  if (display == nullptr) {
    throw std::runtime_error("Cannot open the embedder's X11 display");
  }
  start();
}
void Runtime::start() {
    try {
    wake_channel = gui_forms::detail::make_library_shared<WakePipe>();
  } catch (...) {
    XCloseDisplay(display);
    display = nullptr;
    throw;
  }
  // Close-on-exec from creation: a process started meanwhile (the address
  // opener, any other child) never inherits the wake pipe.
  if (pipe2((*wake_channel).descriptors, O_CLOEXEC) != 0) {
    XCloseDisplay(display);
    display = nullptr;
    throw std::runtime_error("Cannot create host wake pipe");
  }
  wake_pipe[0] = (*wake_channel).descriptors[0];
  wake_pipe[1] = (*wake_channel).descriptors[1];
  for (unsigned i = 0; i < 2; ++i) {
    fcntl(wake_pipe[i], F_SETFL, fcntl(wake_pipe[i], F_GETFL) | O_NONBLOCK);
    fcntl(wake_pipe[i], F_SETFD, FD_CLOEXEC);
  }
  actions = gui_forms::detail::make_library_shared<ActionQueue>();
  (*actions).wake = Wake{wake_channel};
  // Xlib's locale modifiers are the process's (and read XMODIFIERS): a
  // guest leaves them as the embedder set them.
  if (!guest) {
    XSetLocaleModifiers("");
  }
  input_method = XOpenIM(display, nullptr, nullptr, nullptr);
  Bool supported = False;
  XkbSetDetectableAutoRepeat(display, True, &supported);
  XkbDescPtr keyboard =
      XkbGetKeyboard(display, XkbAllComponentsMask, XkbUseCoreKbd);
  if (keyboard != nullptr && (*keyboard).names != nullptr) {
    const char *rows[] = {"AE", "AD", "AC", "AB"};
    const std::uint32_t usages[][13] = {
        {0, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2d,
         0x2e},
        {0, 0x14, 0x1a, 0x08, 0x15, 0x17, 0x1c, 0x18, 0x0c, 0x12, 0x13, 0x2f,
         0x30},
        {0, 0x04, 0x16, 0x07, 0x09, 0x0a, 0x0b, 0x0d, 0x0e, 0x0f, 0x33, 0x34,
         0},
        {0, 0x1d, 0x1b, 0x06, 0x19, 0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0, 0}};
    for (unsigned code = (*keyboard).min_key_code;
         code <= (*keyboard).max_key_code; ++code) {
      const char *name = (*(*keyboard).names).keys[code].name;
      for (unsigned row = 0; row < 4; ++row) {
        if (name[0] != rows[row][0] || name[1] != rows[row][1] ||
            name[2] < '0' || name[2] > '1' || name[3] < '0' || name[3] > '9') {
                    continue;
                }
                const unsigned column =
            static_cast<unsigned>((name[2] - '0') * 10 + name[3] - '0');
        if (column < 13) {
                    physical_keys[code] = usages[row][column];
                }
            }
    }
  }
  if (keyboard != nullptr) {
        XkbFreeKeyboard(keyboard, XkbAllComponentsMask, True);
    }
    compositor = std::make_unique<X11CompositorWatch>(display, DefaultScreen(display));
  input_settings = std::make_unique<XSettingsWatch>(display, DefaultScreen(display));
#if defined(GUI_FORMS_LINUX_DBUS)
  // A guest opens no desktop bus: the embedder owns the process's.
  LinuxDesktopBus* const process_bus = guest ? nullptr : LinuxDesktopBus::acquire();
  if (process_bus != nullptr) {
    desktop_bus_held = true;
    desktop_bus = std::make_unique<DesktopBusWatch>(*process_bus);
  }
#endif
  // A guest installs no signal handler: dispositions are the embedder's.
  if (session_end_wake < 0 && !guest) {
    session_end_signalled = 0;
    session_end_wake = wake_pipe[1];
    terminate_installed = install_session_end_signal(SIGTERM, previous_terminate);
    hangup_installed = install_session_end_signal(SIGHUP, previous_hangup);
    if (!terminate_installed && !hangup_installed) {
            session_end_wake = -1;
        }
    }
#if defined(GUI_FORMS_HAVE_XRANDR)
  // Screen changes (a monitor added, removed, moved or resized) reach the
  // windows as HostDisplayEvent (audit N66).
  int randr_error_base = 0;
  int event_base = 0;
  if (XRRQueryExtension(display, &event_base, &randr_error_base)) {
    randr_event_base = event_base;
    XRRSelectInput(display, DefaultRootWindow(display), RRScreenChangeNotifyMask);
  }
#endif
#if defined(GUI_FORMS_HAVE_XSYNC)
  // XSync counters, for the compositor's frame timings
  // (NativeWindow::create_frame_sync).
  int sync_event_base = 0;
  int sync_error_base = 0;
  if (XSyncQueryExtension(display, &sync_event_base, &sync_error_base)) {
    int sync_major = 0;
    int sync_minor = 0;
    xsync_available = XSyncInitialize(display, &sync_major, &sync_minor) != False;
  }
#endif
#if defined(GUI_FORMS_HAVE_XI2)
  // XI 2.0 raw motion, for relative pointer mode (Services), and, where
  // the build's libXi knows them and the server answers 2.4 or later, the
  // touchpad gesture events (Xorg 21.1 with libinput 1.19 sends them).
  int xi_event = 0;
  int xi_error = 0;
  int opcode = 0;
  if (XQueryExtension(display, "XInputExtension", &opcode, &xi_event, &xi_error)) {
    int major = 2;
#if defined(XI_GesturePinchBegin)
    int minor = 4;
#elif defined(XI_TouchBegin)
    int minor = 2;
#else
    int minor = 0;
#endif
    if (XIQueryVersion(display, &major, &minor) == Success && major >= 2) {
      xi_opcode = opcode;
#if defined(XI_GesturePinchBegin)
      xi_gestures = major > 2 || minor >= 4;
#endif
#if defined(XI_TouchBegin)
      xi_touch = major > 2 || minor >= 2;
#endif
    }
  }
#endif
  // The monitors, at the desktop's scale, before any window opens on one.
  HostMonitorResult monitors;
  query_x11_monitors(*this, monitors);
  device_monitors = std::move(monitors.monitors);
}
// The teardown can fail (closing a window runs its close path): behind the
// fail-fast gate, so nothing escapes the destructor; a failure there is a
// defect, reported and stopped (there is no caller to deliver it to).
Runtime::~Runtime() {
  gui_forms::detail::call_failing_fast("linux.runtime.destroy", &Runtime::close_down, *this);
}
void Runtime::close_down() {
  // Restored before the wake pipe closes, so the handler never writes to a
  // closed (or reused) descriptor.
  if (terminate_installed) {
        sigaction(SIGTERM, &previous_terminate, nullptr);
    }
    if (hangup_installed) {
        sigaction(SIGHUP, &previous_hangup, nullptr);
    }
    if (terminate_installed || hangup_installed) {
        session_end_wake = -1;
    }
    for (std::size_t i = 0; i < windows.size(); ++i) {
        (*windows[i]).close(HostCloseReason::application, true);
    }
    windows.clear();
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  drag_held_windows.clear();
#endif
  compositor.reset();
  input_settings.reset();
#if defined(GUI_FORMS_LINUX_DBUS)
  desktop_bus.reset();
  if (desktop_bus_held) {
    desktop_bus_held = false;
    LinuxDesktopBus::release();
  }
#endif
  actions.reset();
  if (input_method != nullptr) {
        XCloseIM(input_method);
    }
    if (display != nullptr) {
        XCloseDisplay(display);
    }
    // The pipe closes with its last holder: a Wake a worker still keeps
  // holds it open (A-gf-host-01-F8).
  wake_pipe[0] = -1;
  wake_pipe[1] = -1;
  wake_channel.reset();
}
Atom Runtime::atom(const char *name) const {
  return XInternAtom(display, name, False);
}
double Runtime::double_click_distance() const noexcept {
  if (!input_settings) {
        return default_double_click_distance;
    }
    return (*input_settings).double_click_distance();
}
std::uint32_t Runtime::double_click_milliseconds() const noexcept {
  if (!input_settings) {
        return default_double_click_milliseconds;
    }
    const std::uint32_t interval = (*input_settings).double_click_milliseconds();
  return interval;
}
void Runtime::report_input_settings() {
  if (!input_settings) {
        return;
    }
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    NativeWindow &window = *snapshot[i];
    if (!window.session || window.closed) {
            continue;
        }
        const HostInputSettingsEvent input = window.input_settings_event();
    static_cast<void>(window.dispatch(input));
  }
}
double Runtime::desktop_scale() const noexcept {
  if (!input_settings) {
        return 1.0;
    }
    const double scale = (*input_settings).scale();
  return scale;
}
double Runtime::scale_at(DesktopDevicePoint point) const noexcept {
  if (device_monitors.empty()) {
        return desktop_scale();
    }
    const std::size_t index = nearest_device_monitor(device_monitors, point);
  const double scale = device_monitors[index].scale;
  return scale;
}
std::shared_ptr<NativeWindow> Runtime::add(LinuxApplicationWindow entry,
                                           ::Window owner,
                                           HostWindowId window_id,
                                           bool initial) {
  const std::shared_ptr<NativeWindow> window =
      gui_forms::detail::make_library_shared<NativeWindow>(*this, std::move(entry));
  (*window).window_id = window_id;
  (*window).initial = initial;
  windows.push_back(window);
  if (owner != 0) {
        XSetTransientForHint(display, (*window).xid, owner);
    }
    // A refused attach takes the window out of the run's table again before
  // the exception leaves (A-gf-host-01-F4): a window the program is told
  // never opened is not serviced by step(), and a dialog's closed callback,
  // which points at its caller's frame, is never called after that frame.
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
  for (std::size_t i = 0; i < windows.size(); ++i) {
        if (!(*windows[i]).closed && (*windows[i]).focused) {
            any = true;
        }
    }
    if (any) {
        ever_focused = true;
    }
    if (ever_focused) {
        (*windowing).report_application_active(any);
    }
}
void Runtime::reclaim() {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  // The run loop's turn is over: no drag's frame holds these windows now.
  drag_held_windows.clear();
#endif
  for (std::size_t i = windows.size(); i > 0; --i) {
    const NativeWindow &window = *windows[i - 1];
    if (window.initial || !window.closed) {
            continue;
        }
        windows.erase(windows.begin() + static_cast<std::ptrdiff_t>(i - 1));
  }
}
NativeWindow::NativeWindow(Runtime &host, LinuxApplicationWindow source)
    : runtime(host), entry(std::move(source)) {
  const int screen = DefaultScreen(runtime.display);
  // The scale of the monitor the window opens on (it is created at 60, 60
  // device pixels), fixed before any native size is chosen; 1 where the
  // monitor reports none that is positive and finite.
  const gui_forms::detail::PositiveFiniteScale opened =
      gui_forms::detail::PositiveFiniteScale::of(runtime.scale_at(DesktopDevicePoint{60.0, 60.0}))
          .value_or(gui_forms::detail::PositiveFiniteScale{});
  // The screen in logical units at that scale bounds the first size.
  Size asked = entry.options.capture_size.present() ? (*entry.options.capture_size.value())
                                                    : entry.options.initial_size;
  const double screen_width = static_cast<double>(DisplayWidth(runtime.display, screen)) / opened.value();
  const double screen_height = static_cast<double>(DisplayHeight(runtime.display, screen)) / opened.value();
  asked.height = std::min(asked.height, std::max(64.0, screen_height - 48.0));
  asked.width = std::min(asked.width, std::max(64.0, screen_width - 16.0));
  // The client area in whole device pixels; the logical size is theirs
  // over the scale (RasterExtent).
  const unsigned created_width = device_extent(asked.width, opened.value());
  const unsigned created_height = device_extent(asked.height, opened.value());
  reported = x11_device_extent(static_cast<int>(created_width), static_cast<int>(created_height));
  extent = gui_forms::detail::RasterExtent(reported, opened);
  visual = DefaultVisual(runtime.display, screen);
  depth = DefaultDepth(runtime.display, screen);
  // A guest's window is a child of the embedder's, at its origin; every
  // other window is a top-level one the window manager places.
  const ::Window created_parent = runtime.guest_parent != 0 ? runtime.guest_parent : RootWindow(runtime.display, screen);
  const int created_x = runtime.guest_parent != 0 ? 0 : 60;
  const int created_y = runtime.guest_parent != 0 ? 0 : 60;
  const X11ArgbVisual &argb_visual = (*runtime.compositor).argb();
  // A window declared non-opaque gets the ARGB visual, which is fixed at
  // creation (PLAN.md §1.3): its own colormap, and border and background
  // pixels 0, without which the server answers BadMatch. A popup or Splash
  // takes it only while a compositing manager runs; without one it is
  // opaque on the default visual, made override-redirect by mark_transient
  // (owner, 2026-11-08: Q-S2 (b)).
  const bool translucent_transient =
      entry.popup.absent() || (*runtime.compositor).compositor_present();
  const bool use_argb = (*entry.model).non_opaque_declared() && argb_visual.found && translucent_transient;
  create_x_window(created_parent, created_x, created_y, created_width, created_height, use_argb);
    register_fonts(raster);
  (*entry.model).set_text_metrics_provider(&raster);
  // The outer band is composed at present time (owner ruling, 2026-12-04;
  // present_raster_rectangles), its strips rendered through the raster.
  (*entry.model).set_band_presented(true);
  (*entry.model).set_framebuffer_painter(&raster);
  (*entry.model)
      .metrics()
      .set_renderer("Skia CPU / STXlib text / X11", true);
  services = std::make_unique<Services>(*this);
  // The availability record (stage DP): the X11 host copies each damage
  // rectangle.
  PresentationDeclaration declared;
  declared.contract_version = paint_contract_version;
  declared.extensions.partial_present = true;
  (*entry.model).declare_presentation(declared);
  session = std::make_unique<HostSession>(*entry.model, linux_capabilities(),
                                          services.get());
  closing_token = (*session).closing().subscribe(Closing{this});
}
// The X window and everything set on it before it is first mapped: its
// visual (the run's ARGB visual when `use_argb`), events, input selection,
// identity, protocols, hints, type, graphics context and input context.
// Made by the constructor, and again by rebuild_guest_window for a guest
// whose window went with its parent.
void NativeWindow::create_x_window(::Window parent, int x, int y, unsigned width, unsigned height,
                                   bool use_argb) {
  const int screen = DefaultScreen(runtime.display);
  const X11ArgbVisual &argb_visual = (*runtime.compositor).argb();
  if (use_argb) {
    // Made once: a window made again keeps its colormap.
    if (colormap == None) {
      colormap = XCreateColormap(runtime.display, RootWindow(runtime.display, screen),
                                 argb_visual.visual, AllocNone);
    }
    XSetWindowAttributes attributes{};
    attributes.colormap = colormap;
    attributes.border_pixel = 0UL;
    attributes.background_pixel = 0UL;
    // A popup or Splash (SPLASH_STUDY D5 (b)) is placed and stacked by the
    // program, never decorated or moved by a window manager.
    attributes.override_redirect = entry.popup.present() ? True : False;
    xid = XCreateWindow(runtime.display, parent, x, y,
                        width, height, 0,
                        argb_visual.depth, InputOutput, argb_visual.visual,
                        CWColormap | CWBorderPixel | CWBackPixel | CWOverrideRedirect, &attributes);
    visual = argb_visual.visual;
    depth = argb_visual.depth;
    alpha_mask = argb_visual.alpha_mask;
    argb = true;
  } else {
    visual = DefaultVisual(runtime.display, screen);
    depth = DefaultDepth(runtime.display, screen);
    xid = XCreateSimpleWindow(runtime.display, parent,
                              x, y, width, height, 0, 0, 0xffffff);
  }
  XSelectInput(runtime.display, xid,
               ExposureMask | StructureNotifyMask | FocusChangeMask |
                   PointerMotionMask | ButtonPressMask | ButtonReleaseMask |
                   KeyPressMask | KeyReleaseMask | EnterWindowMask |
                   LeaveWindowMask | PropertyChangeMask);
#if defined(GUI_FORMS_HAVE_XI2)
  // The touchpad pinch (XI 2.4) and touch screen contacts (XI 2.2), from
  // every master pointer, in one mask: a second XISelectEvents for the
  // same device would replace the first.
  {
    stx::Array<unsigned char, XIMaskLen(XI_LASTEVENT)> bits{};
    bool selected = false;
#if defined(XI_GesturePinchBegin)
    if (runtime.xi_gestures) {
      XISetMask(bits.data(), XI_GesturePinchBegin);
      XISetMask(bits.data(), XI_GesturePinchUpdate);
      XISetMask(bits.data(), XI_GesturePinchEnd);
      selected = true;
    }
#endif
#if defined(XI_TouchBegin)
    if (runtime.xi_touch) {
      XISetMask(bits.data(), XI_TouchBegin);
      XISetMask(bits.data(), XI_TouchUpdate);
      XISetMask(bits.data(), XI_TouchEnd);
      selected = true;
    }
#endif
    if (selected) {
      XIEventMask input_mask{};
      input_mask.deviceid = XIAllMasterDevices;
      input_mask.mask_len = XIMaskLen(XI_LASTEVENT);
      input_mask.mask = bits.data();
      XISelectEvents(runtime.display, xid, &input_mask, 1);
    }
  }
#endif
  XStoreName(runtime.display, xid, entry.options.title.c_str());
  XClassHint identity{};
  identity.res_name = const_cast<char *>(entry.options.title.c_str());
  // The class the installed .desktop file's StartupWMClass names, and the
  // program's own icon until the program sets one (linux_identity_icon.hpp).
  identity.res_class = const_cast<char *>(identity_wm_class());
  XSetClassHint(runtime.display, xid, &identity);
  write_identity_wm_icon(runtime.display, xid, runtime.atom("_NET_WM_ICON"));
  const unsigned long process_id = static_cast<unsigned long>(getpid());
  XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_PID"),
                  XA_CARDINAL, 32, PropModeReplace,
                  reinterpret_cast<const unsigned char *>(&process_id), 1);
  XChangeProperty(
      runtime.display, xid, runtime.atom("_NET_WM_NAME"),
      runtime.atom("UTF8_STRING"), 8, PropModeReplace,
      reinterpret_cast<const unsigned char *>(entry.options.title.data()),
      static_cast<int>(entry.options.title.size()));
  // _NET_WM_SYNC_REQUEST where the window has its sync counters: the
  // compositor then times its frames (create_frame_sync).
  Atom protocols[] = {runtime.atom("WM_DELETE_WINDOW"), runtime.atom("_NET_WM_SYNC_REQUEST")};
  const int protocol_count = create_frame_sync() ? 2 : 1;
  XSetWMProtocols(runtime.display, xid, protocols, protocol_count);
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  // Not announced in a high-integrity build (cmake/HighIntegrity.cmake):
  // nothing is dropped from another program.
  const unsigned long xdnd_version = 5;
  XChangeProperty(runtime.display, xid, runtime.atom("XdndAware"), XA_ATOM, 32,
                  PropModeReplace,
                  reinterpret_cast<const unsigned char *>(&xdnd_version), 1);
#endif
  XSizeHints hints{};
  hints.flags = PMinSize | PPosition;
  hints.x = 60;
  hints.y = 60;
  // The minimum in device pixels at the window's scale.
  hints.min_width = gui_forms::detail::saturating_cast<int>(
      std::ceil(std::min(entry.options.minimum_size.width, size().width) * scale()));
  hints.min_height = gui_forms::detail::saturating_cast<int>(
      std::ceil(std::min(entry.options.minimum_size.height, size().height) * scale()));
  XSetWMNormalHints(runtime.display, xid, &hints);
  XWMHints wm{};
  wm.flags = InputHint;
  wm.input = True;
  XSetWMHints(runtime.display, xid, &wm);
  if (entry.popup.present()) {
        mark_transient((*entry.popup.value()));
    }
    utility = entry.tool_window || entry.floating != HostWindowFloating::none;
  outside_modality = entry.outside_modality;
  if (utility) {
    // Set while unmapped, so the window manager reads them when it first
    // manages the window (EWMH: clients set _NET_WM_STATE directly before
    // mapping).
    const Atom type = runtime.atom("_NET_WM_WINDOW_TYPE_UTILITY");
    XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_WINDOW_TYPE"),
                    XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(&type), 1);
    const Atom skip = runtime.atom("_NET_WM_STATE_SKIP_TASKBAR");
    XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_STATE"),
                    XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(&skip), 1);
  }
  gc = XCreateGC(runtime.display, xid, 0, nullptr);
  if (runtime.input_method != nullptr) {
        input = XCreateIC(runtime.input_method, XNInputStyle,
                      XIMPreeditNothing | XIMStatusNothing, XNClientWindow, xid,
                      XNFocusWindow, xid, nullptr);
    }
}
// Types a popup or Splash window for the compositing manager (EWMH
// _NET_WM_WINDOW_TYPE: a tooltip, a splash screen, a popup menu) and gives a
// Splash an empty input shape (XFixes, ShapeInput), so the pointer passes
// through it to the windows beneath. Never focused: the input hint is off.
void NativeWindow::mark_transient(const HostPopupPlacement &popup) {
  const char *type_name = "_NET_WM_WINDOW_TYPE_POPUP_MENU";
  if (popup.kind == HostTransientKind::tool_tip) {
        type_name = "_NET_WM_WINDOW_TYPE_TOOLTIP";
    }
    if (popup.kind == HostTransientKind::splashscreen) {
        type_name = "_NET_WM_WINDOW_TYPE_SPLASH";
    }
    XSetWindowAttributes attributes{};
  attributes.override_redirect = True;
  XChangeWindowAttributes(runtime.display, xid, CWOverrideRedirect, &attributes);
  const Atom type = runtime.atom(type_name);
  XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_WINDOW_TYPE"),
                  XA_ATOM, 32, PropModeReplace,
                  reinterpret_cast<const unsigned char *>(&type), 1);
  XWMHints wm{};
  wm.flags = InputHint;
  wm.input = False;
  XSetWMHints(runtime.display, xid, &wm);
  if (!host_transient_is_splash(popup.kind)) {
        return;
    }
    const XserverRegion empty = XFixesCreateRegion(runtime.display, nullptr, 0);
  XFixesSetWindowShapeRegion(runtime.display, xid, ShapeInput, 0, 0, empty);
  XFixesDestroyRegion(runtime.display, empty);
}

NativeWindow::~NativeWindow() {
  // The shim first: it borrows the copy path, whose server resources go
  // before the display closes.
  presenter.reset();
  shared_image.release();
  (*entry.model).set_live_surface_idle_wake_handler({});
  (*entry.model).set_paint_wake_handler({});
  (*entry.model).set_schedule_wake_handler({});
  (*entry.model).set_text_metrics_provider(nullptr);
  (*entry.model).set_framebuffer_painter(nullptr);
  if (session) {
        (*session).shutdown();
    }
  // After the shutdown, which ends the dispatcher and cancels every waiting
  // Invoke, so the removal cannot meet one (audit R-147; the Windows and
  // macOS order).
  (*entry.model).set_dispatch_wake_handler({});
    destroy_frame_sync();
  if (input != nullptr) {
        XDestroyIC(input);
    }
    if (gc != nullptr) {
        XFreeGC(runtime.display, gc);
    }
    if (xid != 0) {
        XDestroyWindow(runtime.display, xid);
    }
    if (colormap != None) {
        XFreeColormap(runtime.display, colormap);
    }
}
HostDispatchResult NativeWindow::dispatch(HostEventPayload payload) {
  return (*session).dispatch({++sequence, now_ns(), std::move(payload)});
}
void NativeWindow::report_compositor_state() {
  if (closed || !session) {
        return;
    }
    const CompositorGeneration next{compositor_generation.value + 1U};
  const bool present = (*runtime.compositor).compositor_present();
  // Read by the copy path's host scroll (X11CopyPath::scrolls).
  compositor_running = present;
  const CompositorState state = x11_compositor_state(present, argb, runtime.desktop_preferences(), next);
  CompositorState unchanged = state;
  unchanged.generation = (*entry.model).compositor_state().generation;
  if (compositor_generation.value != 0U && unchanged == (*entry.model).compositor_state()) {
        return;
    }
    compositor_generation = next;
  static_cast<void>(dispatch(HostCompositorEvent{state}));
}
// The state is read whole from the server each time (THROW_INVENTORY W7,
// I.3): minimized while _NET_WM_STATE_HIDDEN, full_screen in the window
// manager's full screen or the host's fallback, maximized while the window
// manager holds the size, else normal.
void NativeWindow::report_window_state() {
  NativeWindowState state = NativeWindowState::normal;
  if (window_state_hidden(*this)) {
        state = NativeWindowState::minimized;
    } else if (fallback_fullscreen || window_state_full_screen(*this)) {
        state = NativeWindowState::full_screen;
    } else if (window_state_fixed(*this)) {
        state = NativeWindowState::maximized;
    }
    if (reported_window_state == state) {
        return;
    }
    if (!dispatch(HostWindowStateEvent{state}).accepted()) {
        return;
    }
    reported_window_state = state;
}
void NativeWindow::attach() {
  (*entry.model).set_dispatch_wake_handler(Wake{runtime.wake_channel});
  (*entry.model).set_paint_wake_handler(Wake{runtime.wake_channel});
  // What this host reports to the window's draw trace: X11 asks the server
  // to invalidate nothing (n/a); a draw is each present with its
  // rectangles and duration, and each Expose.
  gui_forms::DrawTraceHostReport draw_report{};
  draw_report.host = "x11";
  draw_report.invalidations = false;
  draw_report.draws = true;
  draw_report.draw_rectangles = true;
  draw_report.draw_durations = true;
  (*entry.model).declare_draw_trace_host(draw_report);
  // A frame request made outside this window's poll (a Timer restarted from
  // another window's callback, idle frames armed while painting) writes the
  // wake pipe, so that the wait in Runtime::step ends and the next turn
  // reads next_wake again before it waits.
  (*entry.model).set_schedule_wake_handler(Wake{runtime.wake_channel});
  // A live publication while the clock rests writes the wake pipe (E4).
  (*entry.model).set_live_surface_idle_wake_handler(Wake{runtime.wake_channel});
#if !defined(GUI_FORMS_PREPARED_TEXT)
  // The raster keeps its pixels between ticks, so a scroll's pixels can be
  // moved instead of repainted (update). The prepared raster publishes only
  // retained paint transactions and repaints scrolled viewports.
  (*entry.model).set_scroll_copies_supported(true);
#endif
  if (!dispatch(HostAttachEvent{size(), scale()}).accepted()) {
        throw std::runtime_error("Linux host attach rejected");
    }
    report_compositor_state();
  report_window_state();
  if (runtime.input_settings) {
    static_cast<void>(dispatch(input_settings_event()));
  }
  // A guest's accessibility over AT-SPI is a later stage: its bridge would
  // run the process's GLib context and bus (docs/user/guest-ui.md).
  if (!runtime.guest) {
    accessibility = std::make_unique<LinuxAccessibility>(runtime.display, xid, *entry.model, entry.options.title);
    (*accessibility).set_scale(scale());
  }
  // Every window is gated, popups and Splash (override-redirect) included:
  // paint first, then display (first_frame_show.hpp).
  const FrameInterval first_show_ceiling =
      std::chrono::duration_cast<FrameInterval>(entry.options.first_frame_show_ceiling);
  first_show.set_ceiling(first_show_ceiling);
  if (entry.options.initially_visible) {
        action(ActionKind::show);
    }
}
void NativeWindow::ready() {
  const WindowAction show{weak_from_this(), runtime.actions, ActionKind::show};
  const WindowAction hide{weak_from_this(), runtime.actions, ActionKind::hide};
  const WindowAction close_window{weak_from_this(), runtime.actions,
                                  ActionKind::close};
  if (entry.options.host_ready) {
        entry.options.host_ready(Wake{runtime.wake_channel}, close_window,
                             Dialog{this}, ReadText{this}, WriteText{this});
    }
    if (entry.options.full_screen_ready) {
        entry.options.full_screen_ready(WindowAction{
        weak_from_this(), runtime.actions, ActionKind::fullscreen});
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
    // Through the first-frame show gate: mapped at once for a window shown
    // before (or a zero ceiling), else kept unmapped while update() paints
    // the model into the raster, and mapped by advance_first_show once that
    // frame is complete or at the deadline.
    const FirstFrameShowStep step = first_show.request_show(std::chrono::steady_clock::now());
    if (step.show) {
            map_for_show(step.cause);
        }
    }
  if (kind == ActionKind::hide) {
    // A wait under way ends: the window is never mapped by it.
    static_cast<void>(first_show.cancel());
    first_show_copy_pending = false;
    visible = false;
    XUnmapWindow(runtime.display, xid);
    // The host state: this adapter unmapped it.
    if (runtime.windowing) {
      (*runtime.windowing).report_shown(window_id, false);
    }
  }
  if (kind == ActionKind::fullscreen) {
    Atom type{};
    int format{};
    unsigned long count{};
    unsigned long remaining{};
    unsigned char *data = nullptr;
    bool managed_fullscreen = false;
    if (XGetWindowProperty(runtime.display, DefaultRootWindow(runtime.display),
                           runtime.atom("_NET_SUPPORTED"), 0, 4096, False,
                           XA_ATOM, &type, &format, &count, &remaining,
                           &data) == Success &&
        type == XA_ATOM && format == 32) {
      const Atom *atoms = reinterpret_cast<const Atom *>(data);
      for (unsigned long i = 0; i < count; ++i) {
                if (atoms[i] == runtime.atom("_NET_WM_STATE_FULLSCREEN")) {
                    managed_fullscreen = true;
                }
            }
        }
    if (data != nullptr) {
            XFree(data);
        }
        if (!managed_fullscreen || fallback_fullscreen) {
      if (!fallback_fullscreen) {
        int x{};
        int y{};
        ::Window child{};
        XTranslateCoordinates(runtime.display, xid,
                              DefaultRootWindow(runtime.display), 0, 0, &x, &y,
                              &child);
        // Device pixels: the frame is restored natively.
        restored_frame = {static_cast<double>(x), static_cast<double>(y),
                          static_cast<double>(reported.width), static_cast<double>(reported.height)};
      }
      fallback_fullscreen = !fallback_fullscreen;
      // The unmap and map below are the host's own reparent, not a change
      // the user sees: their UnmapNotify and MapNotify are one transition,
      // not occlusion (THROW_INVENTORY W7). An unmapped window sends none.
      fallback_remap = visible ? FallbackRemap::awaiting_unmap : FallbackRemap::none;
      XUnmapWindow(runtime.display, xid);
      XSetWindowAttributes attributes{};
      attributes.override_redirect = fallback_fullscreen ? True : False;
      XChangeWindowAttributes(runtime.display, xid, CWOverrideRedirect,
                              &attributes);
      XReparentWindow(runtime.display, xid, DefaultRootWindow(runtime.display),
                      0, 0);
      const Rect frame =
          fallback_fullscreen
              ? Rect{0, 0,
                     static_cast<double>(DisplayWidth(
                         runtime.display, DefaultScreen(runtime.display))),
                     static_cast<double>(DisplayHeight(
                         runtime.display, DefaultScreen(runtime.display)))}
              : restored_frame;
      XMoveResizeWindow(runtime.display, xid, static_cast<int>(frame.x),
                        static_cast<int>(frame.y),
                        static_cast<unsigned>(frame.width),
                        static_cast<unsigned>(frame.height));
      // first-frame-show: a re-map of the host's own reparent, of a window
      // shown already (its raster holds its frame).
      XMapRaised(runtime.display, xid);
      if (fallback_fullscreen) {
                XSetInputFocus(runtime.display, xid, RevertToParent, CurrentTime);
            }
            // No window manager reports the fallback: the host does.
      report_window_state();
      return;
    }
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = xid;
    event.xclient.message_type = runtime.atom("_NET_WM_STATE");
    event.xclient.format = 32;
    event.xclient.data.l[0] = 2;
    event.xclient.data.l[1] =
        static_cast<long>(runtime.atom("_NET_WM_STATE_FULLSCREEN"));
    event.xclient.data.l[3] = 1;
    XSendEvent(runtime.display, DefaultRootWindow(runtime.display), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &event);
  }
}
void NativeWindow::map_for_show(FirstFrameShowCause cause) {
  visible = true;
  shown_once = true;
  // A window manager removes _NET_WM_STATE when a window is withdrawn;
  // restate it before every map.
  restate_wm_state();
  // first-frame-show: the first-frame gate (first_frame_show.hpp) calls
  // this once the first frame is in the SHM raster; Expose copies it.
  XMapRaised(runtime.display, xid);
  // The host state: this adapter mapped it (a restore or the fallback's
  // remap of a mapped window is no show and does not pass here).
  if (runtime.windowing) {
    (*runtime.windowing).report_shown(window_id, true);
  }
  // Order of events (first_frame_show.hpp): the map, then the Expose burst
  // (copied from the raster when it holds the first frame), MapNotify
  // (the model learns it is visible), FocusIn from the window manager
  // (activation and focus) and the accessibility bridge's window event.
  if (cause == FirstFrameShowCause::frame_presented || cause == FirstFrameShowCause::forced_frame) {
        first_show_copy_pending = true;
    } else {
        damage.add({0, 0, size().width, size().height});
    }
}
void NativeWindow::advance_first_show(FrameTime now) {
  if (closed || !first_show.waiting()) {
        return;
    }
    FirstFrameShowStep step{};
  if (first_show_frame_complete) {
        step = first_show.report_frame_presented(now);
    }
    if (!step.show) {
        step = first_show.poll(now);
    }
    // The ceiling passed without a first frame: one complete frame now.
  if (step.force_paint) {
        step = force_first_frame();
    }
    if (closed || !step.show) {
        return;
    }
    first_show_frame_complete = false;
  gui_forms::detail::log_first_frame_show("linux", step, first_show.snapshot());
  map_for_show(step.cause);
}
FirstFrameShowStep NativeWindow::force_first_frame() {
  // The whole window is painted and staged (the gate still waits), and the
  // window is shown with that frame, or without one when the paint
  // presents nothing.
  first_show_frame_complete = false;
  damage.add({0, 0, size().width, size().height});
  update();
  first_show_staging = false;
  const FrameTime painted_at = std::chrono::steady_clock::now();
  if (closed) {
        return FirstFrameShowStep{};
    }
    const FirstFrameShowStep step = first_show_frame_complete
      ? first_show.report_frame_presented(painted_at)
      : first_show.report_forced_paint_failed(painted_at);
  return step;
}
void NativeWindow::restate_wm_state() {
  std::array<Atom, 4> states{};
  int count = 0;
  if (utility || chrome_skip_taskbar) {
        states[static_cast<std::size_t>(count++)] = runtime.atom("_NET_WM_STATE_SKIP_TASKBAR");
    }
    if (chrome_top_most) {
        states[static_cast<std::size_t>(count++)] = runtime.atom("_NET_WM_STATE_ABOVE");
    }
    if (chrome_window_state == FormWindowState::maximized) {
    states[static_cast<std::size_t>(count++)] = runtime.atom("_NET_WM_STATE_MAXIMIZED_VERT");
    states[static_cast<std::size_t>(count++)] = runtime.atom("_NET_WM_STATE_MAXIMIZED_HORZ");
  }
  if (count == 0) {
        return;
    }
    XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_STATE"), XA_ATOM, 32,
                  PropModeReplace, reinterpret_cast<const unsigned char *>(states.data()), count);
}
Size NativeWindow::minimum_size() const noexcept {
  const Size minimum{
      chrome_minimum_size.width > 0.0 ? chrome_minimum_size.width : entry.options.minimum_size.width,
      chrome_minimum_size.height > 0.0 ? chrome_minimum_size.height : entry.options.minimum_size.height};
  return minimum;
}
void NativeWindow::close(HostCloseReason reason, bool force) {
  if (closed) {
        return;
    }
    // A session end is told to the closing handler, which cannot refuse it
  // here: the signal has already ended the session.
  if (force && reason == HostCloseReason::session_end) {
        static_cast<void>(dispatch(HostCloseRequest{reason, false, false}));
    }
    if (!force) {
    const HostDispatchResult result =
        dispatch(HostCloseRequest{reason, false, entry.options.hide_on_close});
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
  if (accessibility) { (*accessibility).detach(); }
  // A window closed before its first show is never mapped.
  static_cast<void>(first_show.cancel());
  first_show_copy_pending = false;
  closed = true;
  visible = false;
  static_cast<void>(dispatch(HostClosedEvent{reason}));
  (*entry.model).set_live_surface_idle_wake_handler({});
  (*entry.model).set_paint_wake_handler({});
  (*entry.model).set_schedule_wake_handler({});
  (*session).shutdown();
  (*entry.model).set_dispatch_wake_handler({});
  XUnmapWindow(runtime.display, xid);
  if (entry.options.print_metrics_on_close) {
        std::cout << "{\"window\":" << (*entry.model).metrics_snapshot().to_json()
              << ",\"host\":" << (*session).snapshot().to_json() << "}\n";
    }
    // Retired before the closed callback, so the callback may open a
  // replacement under the same stable id.
  if (runtime.windowing) {
        (*runtime.windowing).retire(window_id);
    }
    if (entry.options.closed) {
        entry.options.closed();
    }
}
void NativeWindow::pinch_event(LinuxPinchStage stage, bool cancelled, Point device_position,
                               double absolute_scale, double delta_angle_clockwise,
                               Point device_delta, unsigned modifier_state, Time time) {
  // The pinch state follows the server's gesture even while the window is
  // disabled by a modal window, which drops the event, as pointer input.
  const Point position{device_position.x / scale(), device_position.y / scale()};
  const Point delta{device_delta.x / scale(), device_delta.y / scale()};
  std::optional<GestureEvent> gesture = next_pinch_event(pinch, stage, cancelled, position, absolute_scale,
                                                         delta_angle_clockwise, delta, modifiers(modifier_state),
                                                         runtime.server_time_nanoseconds(time));
  // No gesture for an update or end whose begin the window never heard.
  if (modal || !gesture) {
        return;
    }
    static_cast<void>(dispatch(std::move(*gesture)));
}
// The touch rules' measures: the slop from the desktop's drag rectangle
// (twice the mouse's, for a finger's jitter) and the double-tap time from
// its double-click time, each at least the rules' touch measure, and the
// double-tap distance the rules' fingertip width, never the X mouse
// double-click distance (owner, 2026-12-13: loosen the double tap); then
// whether the window asks for gestures (a pinch is then a magnify
// gesture).
namespace {
constexpr double linux_touch_distance_factor = 2.0;
} // namespace
void NativeWindow::touch_event(touch_detail::TouchSampleAction action, std::uint32_t touch_id,
                               Point device_position, unsigned modifier_state, Time time) {
  touch_detail::TouchContactSample sample{};
  sample.pointer_id = touch_id;
  sample.kind = touch_detail::TouchContactKind::touch;
  sample.in_contact = action != touch_detail::TouchSampleAction::up;
  sample.position = Point{device_position.x / scale(), device_position.y / scale()};
  sample.timestamp_nanoseconds = runtime.server_time_nanoseconds(time);
  touch_detail::TouchSettings settings{};
  settings.hold_nanoseconds = touch_detail::touch_hold_nanoseconds;
  const HostInputSettingsEvent settled = input_settings_event();
  const double drag_side = std::max(settled.pointer.drag_width, settled.pointer.drag_height);
  settings.slop = std::max(touch_detail::touch_tap_slop, drag_side * linux_touch_distance_factor);
  settings.double_tap_distance = touch_detail::touch_double_tap_distance;
  const std::uint64_t double_click = static_cast<std::uint64_t>(runtime.double_click_milliseconds()) * 1'000'000U;
  settings.double_tap_nanoseconds = std::max(touch_detail::touch_double_tap_nanoseconds, double_click);
  settings.gestures_requested = (*entry.model).gesture_input_requested();
  // A first contact's touch-action, settled once by the window as it goes
  // down (SurfaceRoot::settle_touch_action); the rules read it for the rest
  // of the contact. A window a modal disables settles nothing: its
  // contact's events are dropped anyway.
  if (!modal && touch_detail::touch_contact_settles(touch_tracker, action, sample)) {
        sample.touch_action = (*entry.model).settle_touch_action(sample.position);
    }
    // The rules follow every contact even while a modal window disables
  // this one; only their events are dropped, as pointer input's are.
  const touch_detail::TouchReport report =
      touch_detail::touch_sample(touch_tracker, settings, action, sample, modifiers(modifier_state));
  if (modal) {
    // A modal window drops the contact's events; a ring shown before it
    // still closes.
    if (report.ring_phase == touch_detail::TouchRingPhase::closed) {
      (*entry.model).close_touch_hold_ring();
    }
    return;
  }
  for (std::size_t index = 0; index < report.pointer_count; ++index) {
        static_cast<void>(dispatch(report.pointers[index]));
    }
    if (report.has_gesture) {
        static_cast<void>(dispatch(report.gesture));
    }
    touch_detail::dispatch_touch_hold_ring(*entry.model, report);
    if (report.has_context) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
}
void NativeWindow::lose_touch_contacts() {
  const Time time = static_cast<Time>(runtime.last_server_time);
  for (const touch_detail::TouchContact &contact : touch_tracker.contacts) {
    if (contact.active) {
      // touch_event reads the identity before the rules forget the contact.
      const std::uint32_t touch_id = contact.pointer_id;
      touch_event(touch_detail::TouchSampleAction::capture_lost, touch_id,
                  Point{contact.position.x * scale(), contact.position.y * scale()}, 0U, time);
    }
  }
}
int NativeWindow::touch_hold_service(std::uint64_t now_nanoseconds) {
  if (!touch_tracker.hold) {
        return -1;
    }
    if (now_nanoseconds < (*touch_tracker.hold).deadline_nanoseconds) {
    const std::uint64_t left = (*touch_tracker.hold).deadline_nanoseconds - now_nanoseconds;
    const std::uint64_t milliseconds = (left + 999'999U) / 1'000'000U;
    return static_cast<int>(std::min<std::uint64_t>(milliseconds, static_cast<std::uint64_t>(
                                                                      std::numeric_limits<int>::max())));
  }
  const touch_detail::TouchReport report = touch_detail::touch_hold_elapsed(touch_tracker, now_nanoseconds);
  if (!modal) {
    touch_detail::dispatch_touch_hold_ring(*entry.model, report);
  }
  if (report.has_context && !modal) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
    return -1;
}
void NativeWindow::event(XEvent &event) {
  if (closed) {
        return;
    }
  // A guest's window destroyed with its parent (the embedder destroyed the
  // parent before detach; an X window cannot outlive its parent): nothing
  // more is sent to it, and LinuxGuestHost makes it again after the turn.
  if (event.type == DestroyNotify && event.xdestroywindow.window == xid && runtime.guest) {
    xid = 0;
    guest_window_lost = true;
    return;
  }
    if (event.type == Expose) {
    // What the window shows is no longer the frame before: the next
    // present copies the scrolls' areas instead of moving them.
    if (presenter) {
            (*presenter).notify_copy_contents_lost();
        }
        // Device pixels to logical units, here at the boundary.
    const Rect exposed{static_cast<double>(event.xexpose.x) / scale(),
                       static_cast<double>(event.xexpose.y) / scale(),
                       static_cast<double>(event.xexpose.width) / scale(),
                       static_cast<double>(event.xexpose.height) / scale()};
    // The window's draw trace: the area the X server reported exposed.
    if ((*entry.model).draw_traced()) {
      gui_forms::DrawTraceDraw traced{};
      traced.kind = gui_forms::DrawTraceDrawKind::platform_expose;
      traced.started = std::chrono::steady_clock::now();
      traced.bounds = exposed;
      traced.rectangles.push_back(exposed);
      (*entry.model).note_draw(traced);
    }
    if (first_show_copy_pending) {
      // The first Expose burst after a show the first frame released: the
      // raster holds that frame, so each exposed rectangle is copied, with
      // no paint and no report. A copy that fails is painted instead.
      PresentedArea copied;
      const std::array<Rect, 1> rectangles{exposed};
      if (!present_raster_rectangles(*this, rectangles, copied)) {
                damage.add(exposed);
            }
            if (event.xexpose.count == 0) {
        first_show_copy_pending = false;
        frame_capture_if_due(true);
      }
      return;
    }
    // Nothing owed: the raster holds the frame the window showed, so the
    // exposed rectangle is copied from it, as macOS does, with no paint
    // (invalidation study C10). A copy that fails is painted instead.
    if (raster_holds_frame && damage.empty() && pending_copies.empty()) {
      PresentedArea copied;
      const std::array<Rect, 1> rectangles{exposed};
      if (!present_raster_rectangles(*this, rectangles, copied)) {
                damage.add(exposed);
            }
            return;
    }
    damage.add(exposed);
    return;
  }
  if (event.type == ConfigureNotify) {
    reported = x11_device_extent(event.xconfigure.width, event.xconfigure.height);
    // The scale first: a move onto a monitor of another scale re-rasters
    // there, and the logical size below is the device size over the scale
    // the window has now, not the one it had (THROW_INVENTORY S5). The
    // monitor's refresh rate is read again at the next update.
    nominal_rate_read = false;
    apply_scale(scale_here());
    if (closed) {
            return;
        }
        // The model's size covers at most what can be presented (16384 device
    // pixels a side, present_raster_rectangles), so a window resized to the
    // X maximum, or a synthetic event, does not make a raster that is never
    // shown; a resize the session refuses leaves the size as it was
    // (A-gf-host-01-F11). A zero side is reported as 0, as on every host.
    const gui_forms::detail::RasterExtent resized(presented_extent(reported), extent.scale());
    if (resized.logical() != extent.logical()) {
      const HostDispatchResult resize_result = dispatch(HostResizeEvent{resized.logical().size()});
      if (resize_result.accepted()) {
        extent = resized;
        raster_holds_frame = false;
        damage.add({0, 0, size().width, size().height});
      }
    }
    // Moves arrive here too: ICCCM 4.1.5 has a reparenting window manager
    // send a synthetic ConfigureNotify when it moves the frame.
    report_moved_to_model();
    if (closed) {
            return;
        }
        if (runtime.windowing) {
            (*runtime.windowing).report_native_frame(*this);
        }
        return;
  }
  if (event.type == MapNotify || event.type == UnmapNotify) {
    // The fallback full screen's own unmap and map (toggle_full_screen):
    // the window stays visible to the model.
    if (event.type == UnmapNotify && fallback_remap == FallbackRemap::awaiting_unmap) {
      fallback_remap = FallbackRemap::awaiting_map;
      return;
    }
    if (event.type == MapNotify && fallback_remap == FallbackRemap::awaiting_map) {
      fallback_remap = FallbackRemap::none;
      return;
    }
    visible = event.type == MapNotify;
    if (!visible) {
      // An unmapped window hears no more of its contacts.
      lose_touch_contacts();
    }
    // The first map sets the position later moves compare against. Without
    // a window manager (Xvfb) a mapped window gets no ConfigureNotify until
    // it is first moved or resized, so the first ConfigureNotify cannot be
    // the baseline: it may be the move itself.
    if (visible && !reported_root_position.has_value()) {
            reported_root_position = root_position();
        }
        static_cast<void>(dispatch(HostOcclusionEvent{!visible}));
    return;
  }
  if (event.type == ClientMessage &&
      event.xclient.message_type == runtime.atom("WM_PROTOCOLS") &&
      static_cast<Atom>(event.xclient.data.l[0]) ==
          runtime.atom("WM_DELETE_WINDOW")) {
    close(HostCloseReason::user);
    return;
  }
  if (event.type == ClientMessage && frame_sync_message(event.xclient)) {
        return;
    }
    if (event.type == PropertyNotify &&
      event.xproperty.atom == runtime.atom("_NET_WM_STATE")) {
    // Minimized (iconified) windows carry _NET_WM_STATE_HIDDEN (EWMH).
    if (runtime.windowing) {
            (*runtime.windowing)
          .report_minimized(window_id, window_state_hidden(*this));
        }
        report_window_state();
    return;
  }
  if (event.type == FocusIn || event.type == FocusOut) {
    // Focus moved by a pointer or keyboard grab (a window manager's
    // switcher, a menu grab) is not activation, nor is focus moving
    // between this window's own subwindows: only a real change of the
    // window's focus is dispatched (invalidation study C2).
    const bool real = (event.xfocus.mode == NotifyNormal ||
                       event.xfocus.mode == NotifyWhileGrabbed) &&
                      event.xfocus.detail != NotifyInferior;
    const bool was_focused = focused;
    if (real) {
            focused = event.type == FocusIn;
        }
        if (event.type == FocusOut) {
            pressed_keys.fill(false);
        }
        if (input != nullptr) {
      if (event.type == FocusIn) {
                XSetICFocus(input);
            } else {
                XUnsetICFocus(input);
            }
        }
    if (real && focused != was_focused) {
            if (accessibility) {
                (*accessibility).set_active(focused);
            }
            static_cast<void>(dispatch(HostActivationEvent{focused}));
        }
        return;
  }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  if (event.type == ClientMessage && drag_message(event.xclient)) {
        return;
    }
#endif
  if (modal) {
        return;
    }
    // A confined or locked relative pointer moves by raw motion only.
  if (event.type == MotionNotify && services && (*services).relative_takes_motion()) {
        return;
    }
    if (event.type == MotionNotify || event.type == ButtonPress ||
      event.type == ButtonRelease || event.type == EnterNotify ||
      event.type == LeaveNotify) {
    PointerEvent pointer;
    pointer.pointer_id = 1;
    unsigned state = 0;
    if (event.type == MotionNotify) {
      pointer.action = PointerAction::move;
      pointer.position = {static_cast<double>(event.xmotion.x) / scale(),
                          static_cast<double>(event.xmotion.y) / scale()};
      state = event.xmotion.state;
      pointer.timestamp_nanoseconds = runtime.server_time_nanoseconds(event.xmotion.time);
    } else if (event.type == EnterNotify || event.type == LeaveNotify) {
      pointer.action = event.type == EnterNotify ? PointerAction::enter
                                                 : PointerAction::leave;
      pointer.position = {static_cast<double>(event.xcrossing.x) / scale(),
                          static_cast<double>(event.xcrossing.y) / scale()};
      state = event.xcrossing.state;
      pointer.timestamp_nanoseconds = runtime.server_time_nanoseconds(event.xcrossing.time);
    } else {
      pointer.position = {static_cast<double>(event.xbutton.x) / scale(),
                          static_cast<double>(event.xbutton.y) / scale()};
      state = event.xbutton.state;
      pointer.timestamp_nanoseconds = runtime.server_time_nanoseconds(event.xbutton.time);
      const unsigned button = event.xbutton.button;
      if (button >= 4 && button <= 7) {
        if (event.type == ButtonRelease) {
                    return;
                }
                pointer.action = PointerAction::wheel;
        pointer.wheel_delta = {button == 6   ? 40.0
                               : button == 7 ? -40.0
                                             : 0.0,
                               button == 4   ? 40.0
                               : button == 5 ? -40.0
                                             : 0.0};
        // Forty logical pixels a notch.
        pointer.wheel_unit = WheelDeltaUnit::pixels;
      } else {
        pointer.action =
            event.type == ButtonPress ? PointerAction::down : PointerAction::up;
        pointer.button = button == 1   ? PointerButton::primary
                         : button == 3 ? PointerButton::secondary
                                       : PointerButton::middle;
        // X reports no click count: count it from the desktop's
        // double-click time and distance (linux_input_rules.hpp), the
        // distance, in device pixels, taken to logical units. A release
        // carries the count of the press it ends.
        if (event.type == ButtonPress) {
          // A guest's window is a child: no window manager gives it the
          // keyboard, so a press inside it takes the keyboard itself
          // (its FocusIn then reports activation).
          if (runtime.guest_parent != 0 && !focused) {
            XSetInputFocus(runtime.display, xid, RevertToParent, event.xbutton.time);
          }
          const double distance = runtime.double_click_distance() / scale();
          static_cast<void>(next_click_count(
              click_history, button, static_cast<std::uint32_t>(event.xbutton.time),
              pointer.position, runtime.double_click_milliseconds(), distance));
        }
        pointer.click_count = click_history.count;
      }
    }
    pointer.modifiers = modifiers(state);
    static_cast<void>(dispatch(pointer));
    // X has no context-menu event: the desktop convention is the right
    // button's press, which the host reports after the press itself.
    if (pointer.action == PointerAction::down && pointer.button == PointerButton::secondary) {
            static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, pointer.position}));
        }
        // The automation's X cursor over every control while a model holds
    // control (SurfaceRoot::model_cursor).
    CursorImagesPtr model_images{};
    CursorKind model_fallback = CursorKind::arrow;
    if ((*entry.model).model_cursor(model_images, model_fallback)) {
      static_cast<void>((*services).set_custom_cursor(model_images, scale(), model_fallback));
      return;
    }
    const Control::Ptr captured = (*entry.model).captured_control();
    const Control::Ptr target = captured ? captured : (*entry.model).hit_test(pointer.position);
    static_cast<void>((*services).set_custom_cursor(
        target ? (*target).effective_cursor_images() : CursorImagesPtr{}, scale(),
        target ? (*target).effective_cursor() : CursorKind::arrow));
    return;
  }
  if (event.type == KeyPress || event.type == KeyRelease) {
    const KeySym symbol = XkbKeycodeToKeysym(
        runtime.display, static_cast<KeyCode>(event.xkey.keycode), 0, 0);
    KeyEvent key;
    key.action = event.type == KeyPress ? KeyAction::down : KeyAction::up;
    if (event.xkey.keycode < pressed_keys.size()) {
      key.repeat = event.type == KeyPress && pressed_keys[event.xkey.keycode];
      pressed_keys[event.xkey.keycode] = event.type == KeyPress;
    }
    key.physical_key = event.xkey.keycode < runtime.physical_keys.size()
                           ? runtime.physical_keys[event.xkey.keycode]
                           : 0;
    if (key.physical_key == 0) {
            key.physical_key = key_usage(symbol);
        }
        key.scan_code = event.xkey.keycode;
    key.modifiers = modifiers(event.xkey.state);
    if (accessibility) {
      // The key as assistive clients hear it, before the window takes it.
      XKeyEvent copy = event.xkey;
      char typed[32]{};
      KeySym looked_up = NoSymbol;
      const int typed_count = XLookupString(&copy, typed, static_cast<int>(sizeof(typed)), &looked_up, nullptr);
      AccessibleKey heard{};
      heard.pressed = event.type == KeyPress;
      heard.keysym = static_cast<std::uint32_t>(looked_up != NoSymbol ? looked_up : symbol);
      heard.keycode = event.xkey.keycode;
      heard.modifiers = event.xkey.state;
      heard.time = static_cast<std::uint32_t>(event.xkey.time);
      if (typed_count > 0) {
        heard.text.assign(typed, static_cast<std::size_t>(typed_count));
      }
      heard.is_text = typed_count > 0 && static_cast<unsigned char>(typed[0]) >= 0x20U &&
                      static_cast<unsigned char>(typed[0]) != 0x7fU;
      (*accessibility).forward_key(heard);
    }
    const HostDispatchResult result = dispatch(key);
    // The Menu key and Shift+F10 the window left unhandled ask for a
    // context menu (the desktop convention, emulated: X has no such event).
    const bool context_key = event.type == KeyPress && !result.handled && !key.repeat &&
                             requests_keyboard_context(key.physical_key, key.modifiers);
    if (context_key) {
      static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::keyboard, Point{}}));
      return;
    }
    bool typed = false;
    if (event.type == KeyPress && !result.handled &&
        (event.xkey.state & (ControlMask | Mod1Mask | Mod4Mask)) == 0) {
      std::vector<char> bytes(128);
      KeySym translated{};
      Status status{};
      int length = input != nullptr
                       ? Xutf8LookupString(input, &event.xkey, bytes.data(),
                                           static_cast<int>(bytes.size()),
                                           &translated, &status)
                       : XLookupString(&event.xkey, bytes.data(),
                                       static_cast<int>(bytes.size()),
                                       &translated, nullptr);
      if (input != nullptr && status == XBufferOverflow && length > 0 &&
          length < 1024 * 1024) {
        bytes.resize(static_cast<std::size_t>(length) + 1);
        length = Xutf8LookupString(input, &event.xkey, bytes.data(),
                                   static_cast<int>(bytes.size()), &translated,
                                   &status);
      }
      // A control character (below 32, or DEL, which XLookupString gives
      // for the Delete key) is not typed text (A-gf-host-01-F5).
      const bool printable = length > 0 &&
                             length <= static_cast<int>(bytes.size()) &&
                             static_cast<unsigned char>(bytes[0]) >= 32 &&
                             static_cast<unsigned char>(bytes[0]) != 0x7F;
      if (printable) {
        TextInputEvent text;
        if (input != nullptr) {
          text.text_utf8.assign(bytes.data(),
                                static_cast<std::size_t>(length));
        } else {
          // XLookupString gives ISO Latin-1: each byte is the code point
          // of the same value, so one at 0x80 or above becomes two UTF-8
          // bytes.
          text.text_utf8.reserve(static_cast<std::size_t>(length) * 2U);
          for (int index = 0; index < length; ++index) {
            const unsigned char code =
                static_cast<unsigned char>(bytes[static_cast<std::size_t>(index)]);
            if (code < 0x80U) {
              text.text_utf8.push_back(static_cast<char>(code));
            } else {
              text.text_utf8.push_back(static_cast<char>(0xC0U | (code >> 6U)));
              text.text_utf8.push_back(static_cast<char>(0x80U | (code & 0x3FU)));
            }
          }
        }
        static_cast<void>(dispatch(std::move(text)));
        typed = true;
      }
    }
    // A guest's key that is neither handled nor typed text goes back to the
    // embedder: sent to the parent window, as the key it was, through the
    // guest's connection (docs/user/guest-ui.md, keyboard and focus).
    if (!result.handled && !typed && runtime.guest_parent != 0) {
      XEvent forwarded = event;
      forwarded.xkey.window = runtime.guest_parent;
      forwarded.xkey.subwindow = None;
      forwarded.xkey.send_event = True;
      const long mask = event.type == KeyPress ? KeyPressMask : KeyReleaseMask;
      static_cast<void>(XSendEvent(runtime.display, runtime.guest_parent, False, mask, &forwarded));
      XFlush(runtime.display);
    }
  }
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
    // Every turn is a schedule turn here (frame_turn.hpp): what is due runs
  // before the damage is taken, and the wait is read again after.
  static_cast<void>(
      (*entry.model).poll_frame_schedule(std::chrono::steady_clock::now()));
  // A timer's handler may close the window.
  if (closed) {
        return;
    }
    if (accessibility) { (*accessibility).update(); }
  // Gather before taking damage: a new frame beneath an overlay damages the
  // overlay's share (#69), and that damage is taken with the rest.
  const bool regions_taken = gather_live_frames();
  const DamageRegion fresh = (*entry.model).take_damage();
  // The outer band and the focus ring composed at present time (owner
  // rulings, 2026-12-04 and 2026-12-15): the areas they changed in are presented again from the raster, with no
  // paint; they wait here until a present shows them.
  const DamageRegion band_changed = (*entry.model).take_band_presentation();
  for (const Rect rectangle : band_changed.rectangles()) {
        band_owed.add(rectangle);
    }
    // Nothing new from any registered surface and no retained damage: the
  // clock rests until a publication (audit E4). Arming rechecks the
  // generations, so a frame published during this tick still wakes the run.
  live_idle = (*entry.model).has_live_surface_presentations() && live_updates.empty() && fresh.empty();
  if (live_idle) {
        (*entry.model).set_live_surface_idle_waiting(true);
    }
    // The scroll copies recorded with that damage (SurfaceRoot::
  // take_scroll_copies): the damage this window still holds moves with each
  // copy's pixels before the fresh damage joins it. They are applied, in
  // order, by the next tick that draws.
  taken_copies.clear();
  (*entry.model).take_scroll_copies(taken_copies);
  for (const ScrollCopy &copy : taken_copies) {
    if (!damage.empty()) {
            damage = damage_after_scroll_copy(damage, copy.clip, copy.offset);
        }
        pending_copies.push_back(copy);
  }
  taken_copies.clear();
  for (std::size_t i = 0; i < fresh.rectangles().size(); ++i) {
        damage.add(fresh.rectangles()[i]);
    }
    // A taken region stays valid only if this tick presents it.
  if (regions_taken) {
        live_region_lost = true;
    }
    // A scroll copy can move a live surface's previous pixels: frames drawn
  // directly cover their whole clips.
  if (!pending_copies.empty()) {
    for (std::size_t index = 0; index < live_regions.size(); ++index) {
      if (!live_regions[index].empty()) {
                live_regions[index] = live_updates[index].clip;
            }
        }
  }
  // The screen rectangles: retained damage, the frames drawn directly and
  // the clips of the copies, which the window still shows where they were.
  DamageRegion screen = damage;
  for (std::size_t index = 0; index < live_regions.size(); ++index) {
    if (!live_regions[index].empty()) {
            screen.add(live_regions[index]);
        }
    }
  // Host scroll: the screen moves the copies' pixels itself, so the
  // present names the screen without their clips (the shim adds back the
  // area of any scroll it cannot move, and the exposed bands).
  bool host_scrolling = visible && !pending_copies.empty();
  // The shim is made here if this is the window's first present, which
  // sets the policy.
  if (host_scrolling) {
        static_cast<void>(window_presenter(*this));
    }
    if (host_scrolling) {
        host_scrolling = host_scroll_policy;
    }
    if (host_scrolling) {
        screen_moved = screen;
    }
    for (const ScrollCopy &copy : pending_copies) {
        screen.add(copy.clip);
    }
#if defined(GUI_FORMS_PREPARED_TEXT)
  const bool band_presentable = visible && !first_show.waiting();
#else
  const bool band_presentable = visible && !first_show.waiting() && raster_holds_frame;
#endif
  if (screen.empty() && !band_owed.empty() && band_presentable) {
    // Nothing owed but the band's strips and the ring's pieces: they are
    // presented again from the raster, composed (the overlay too, while it shows), with
    // no paint and no report.
    live_frames.clear();
    PresentedArea band_copied;
    if (present_raster_rectangles(*this, band_owed.rectangles(), band_copied)) {
            band_owed.clear();
        }
        return;
  }
  if (visible && screen.empty() && invalidation_overlay_fading(*this)) {
    // The invalidation overlay's fade: nothing owed, so the outlines alone
    // are presented again from the raster (a faded one leaves the raster's
    // pixels), with no paint and no report.
    live_frames.clear();
    PresentedArea faded;
    static_cast<void>(present_raster_rectangles(*this, std::span<const Rect>{}, faded));
    return;
  }
  // While the first show waits, the unmapped window's frame is painted
  // into the raster and staged (present_raster_rectangles copies nothing).
  first_show_staging = !visible && first_show.waiting();
  if ((!visible && !first_show_staging) || screen.empty()) {
    first_show_staging = false;
    live_frames.clear();
    return;
  }
  const Rect frame_bounds = screen.bounds();
  const bool covers_window =
      frame_bounds.x <= 0.0 && frame_bounds.y <= 0.0 &&
      frame_bounds.x + frame_bounds.width >= size().width &&
      frame_bounds.y + frame_bounds.height >= size().height;
#if defined(GUI_FORMS_PREPARED_TEXT)
  live_frames.clear();
  const bool prepared_presented = update_prepared_window(*this);
  // The first frame: the first complete frame staged, whatever damage is
  // pending after it.
  if (first_show_staging && prepared_presented && covers_window) {
        first_show_frame_complete = true;
    }
    if (prepared_presented && regions_taken) {
        live_region_lost = false;
    }
    if (prepared_presented && !band_owed.empty()) {
    // The band's strips outside the painted damage, from the new front.
    PresentedArea band_copied;
    if (present_raster_rectangles(*this, band_owed.rectangles(), band_copied)) {
            band_owed.clear();
        }
    }
  frame_capture_if_due(covers_window && prepared_presented);
  return;
#else
  raster.resize(size(), scale());
  static_cast<void>(
      raster.synchronize_images((*entry.model).image_resources()));
  const std::chrono::steady_clock::time_point started =
      std::chrono::steady_clock::now();
  // Compose: the new frames first, then retained painting of the damage
  // (overlay shares among it) over them, into the raster.
  raster.begin_frame(screen);
  // The copies move the begun frame's pixels before anything is drawn. One
  // the raster refuses damages every clip: earlier copies may have moved
  // pixels in it, and the repaint covers each clip (the frame admits them).
  applied_copy_clips.clear();
  present_scrolls.clear();
  bool copies_applied = true;
  for (const ScrollCopy &copy : pending_copies) {
    if (copies_applied) {
            copies_applied = raster.scroll_copy(copy.clip, copy.offset);
        }
        applied_copy_clips.push_back(copy.clip);
    presentation::PresentScroll scroll{};
    if (host_scrolling) {
            host_scrolling = presentation::device_present_scroll(copy, scale(), scroll);
        }
        if (host_scrolling) {
            present_scrolls.push_back(scroll);
        }
    }
  pending_copies.clear();
  if (copies_applied) {
    scroll_copies_applied += applied_copy_clips.size();
  } else {
    for (const Rect clip : applied_copy_clips) {
            damage.add(clip);
        }
    }
  compose_live_frames();
  stxlib::Optional<PaintReceipt> receipt{};
  if (!damage.empty()) {
    receipt = (*entry.model).paint(raster, damage.rectangles());
    // A fragment that fell back to retained painting is in `damage`.
    const std::span<const Rect> painted = damage.rectangles();
    for (std::size_t index = 0; index < painted.size(); ++index) {
            screen.add(painted[index]);
        }
        if (host_scrolling) {
      for (std::size_t index = 0; index < painted.size(); ++index) {
                screen_moved.add(painted[index]);
            }
        }
  }
  raster.end_frame();
  live_frames.clear();
  // A declined paint presents nothing; the damage and the lost regions stay,
  // and the copies' clips, moved in the raster only, join the damage.
  if (!damage.empty() && receipt.absent()) {
    for (const Rect clip : applied_copy_clips) {
            damage.add(clip);
        }
        return;
  }
  // The band's strips still owed join the present (owner ruling,
  // 2026-12-04): present_raster_rectangles composes the band in them.
  for (const Rect rectangle : band_owed.rectangles()) {
    screen.add(rectangle);
    if (host_scrolling) {
            screen_moved.add(rectangle);
        }
    }
  // Present: the rectangle set, once.
  PresentedArea copied;
  // Host scroll only where the raster moved every copy: otherwise the
  // clips are repainted and presented as damage.
  const bool scrolled = host_scrolling && copies_applied;
  const std::span<const Rect> presented_rectangles = scrolled ? screen_moved.rectangles() : screen.rectangles();
  const std::span<const presentation::PresentScroll> presented_scrolls =
      scrolled ? std::span<const presentation::PresentScroll>(present_scrolls)
               : std::span<const presentation::PresentScroll>{};
  if (!present_raster_rectangles(*this, presented_rectangles, copied, presented_scrolls)) {
    for (const Rect clip : applied_copy_clips) {
            damage.add(clip);
        }
        return;
  }
  band_owed.clear();
  const std::uint64_t elapsed = static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now() - started)
          .count());
  if (regions_taken) {
        live_region_lost = false;
    }
    const bool acknowledged = report_presented(receipt, elapsed, copied);
  // The first frame (first_frame_show.hpp): the first complete frame staged
  // (the whole window painted, or the rest already in the raster), whatever
  // damage is pending after it, so an animating window qualifies at once.
  if (first_show_staging && receipt.present() && (covers_window || raster_holds_frame)) {
        first_show_frame_complete = true;
    }
    if (receipt.absent()) {
    frame_capture_if_due(covers_window);
    return;
  }
  // The copy reached the window. A receipt for the revision already
  // presented is refused as not newer, but the frame is on screen, so the
  // damage is done (as the prepared-text path checks).
  const PaintLeaseSnapshot lease = (*entry.model).paint_lease_snapshot();
  const bool shown = acknowledged ||
      (lease.surface_epoch == (*receipt.value()).surface_epoch &&
       lease.presented_revision == (*receipt.value()).rendered_revision);
  if (shown) {
    damage.clear();
    raster_holds_frame = true;
    frame_capture_if_due(covers_window);
  }
#endif
}
// Frame sequence, gather (stage DP decision 2). Each surface's new frame is
// taken once with the region it changed since this host last drew it; the
// core splits its clip around overlays, and each fragment is drawn from that
// one frame. Where the placement is unchanged, only the changed region is
// drawn and copied: outside it the raster already holds this frame's pixels.
// An opaque frame is drawn directly (as on Windows and macOS); one that is
// not, or any frame on the prepared-text raster, adds its region to the
// damage and retained painting composes it over what lies beneath.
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
    const LiveSurfacePresentation& update = live_updates[index];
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
        changed = gui_forms::detail::live_damage_in_window(
            taken.damage(), update.destination, taken.width(), taken.height(), scale());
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
    const Rect region = update.damage_limited && regions_usable
        ? (framed ? update.copy_region(changed) : Rect{}) : (changed.empty() ? Rect{} : update.clip);
    if (region.empty()) {
            continue;
        }
#if defined(GUI_FORMS_PREPARED_TEXT)
    // The prepared raster publishes only retained paint transactions.
    const bool direct = false;
#else
    const bool direct = live_frames[source].opaque();
#endif
    if (direct) {
            live_regions[index] = region;
        } else {
            damage.add(region);
        }
        // The region on whole device pixels, counted in device pixels.
    const Rect aligned = gui_forms::detail::align_damage_outward(region, scale());
    const std::uint64_t columns =
      static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(aligned.width * scale()));
    const std::uint64_t rows = static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(aligned.height * scale()));
    live_frame_pixels[source] += columns * rows;
    ++live_frame_rectangles[source];
  }
  return regions_taken;
}

// Frame sequence, compose (stage DP). Inside begin_frame and before retained
// painting, so anything retained over a frame is painted after it.
void NativeWindow::compose_live_frames() {
  live_reported.clear();
  for (std::size_t index = 0; index < live_regions.size(); ++index) {
    const Rect region = live_regions[index];
    if (region.empty()) {
            continue;
        }
        raster.save();
    raster.clip_rect(region);
    const bool drawn = raster.draw_live_surface_frame(
        live_frames[live_frame_sources[index]], live_updates[index].destination, scale());
    raster.restore();
    if (drawn) {
      (*entry.model).note_live_surface_presented(live_updates[index], region);
      report_live_shown(live_frame_sources[index]);
      continue;
    }
    // Retained painting draws the surface's latest frame there instead.
    live_regions[index] = {};
    damage.add(region);
  }
}

// Reports a live frame the compose showed to its surface, once per source
// per tick, with the window's display timing (Window::
// report_live_surface_shown): the surface's producer paces to the window's
// frame source.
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

// Frame sequence, report (stage DP). One present copied `copied`; the live
// frames gathered this tick are its live share, the rest retained, and the
// duration is split between them by the pixels each copied. A live-only tick
// has no receipt: its copy time is reported with the first live frame.
bool NativeWindow::report_presented(const stxlib::Optional<PaintReceipt>& receipt,
                                    const std::uint64_t elapsed, const PresentedArea copied) {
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
    // The window records the copy time with this report, accepted or not.
    retained.copy_nanoseconds = copied.copy_nanoseconds;
    unreported_copy = 0U;
    live_elapsed = copied.device_pixels == 0U ? 0U :
        static_cast<std::uint64_t>(static_cast<double>(elapsed) *
            static_cast<double>(live_pixels) / static_cast<double>(copied.device_pixels));
    acknowledged =
        (*entry.model).notify_presented(*receipt.value(), elapsed - live_elapsed, retained);
  }
  const std::uint64_t live_duration =
      live_frames_copied == 0U ? 0U : live_elapsed / live_frames_copied;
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
  // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
  static_cast<void>(covers_window);
#else
  // A frame staged for the first show is captured once the first Expose
  // has copied it (the window is on screen), not before.
  if (closed || frame_capture_completed || !covers_window || first_show_staging ||
      entry.options.capture_path.empty()) {
        return;
    }
    frame_capture_completed = true;
  // The Skia front raster is the framebuffer XPutImage just copied; encode it
  // through the private adapter seam and report through the shared contract.
  // While the outer band is composed at present time (owner ruling,
  // 2026-12-04), it is composed over a copy, as the present showed it.
  std::vector<std::byte> encoded;
  if ((*entry.model).composes_at_present() && raster.pixels() != nullptr) {
    gui_forms::image::PngEncodeInput png_input{};
    png_input.width = raster.pixel_width();
    png_input.height = raster.pixel_height();
    png_input.row_bytes = raster.row_bytes();
    png_input.pixels = std::span<const std::byte>(static_cast<const std::byte*>(raster.pixels()), raster.byte_size());
    png_input.order = gui_forms::image::PngChannelOrder::bgra;
    png_input.alpha = gui_forms::image::PngSourceAlpha::premultiplied;
    encoded = gui_forms::host::detail::encode_presented_frame(*entry.model, scale(), png_input);
  } else {
    encoded = raster.encode_png();
  }
  frame_capture_saved = gui_forms::host::detail::complete_frame_capture(
      entry.options.capture_path, encoded, scale());
  close(HostCloseReason::application);
#endif
}
void Runtime::report_displays() {
  HostMonitorResult monitors;
  query_x11_monitors(*this, monitors);
  device_monitors = monitors.monitors;
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    NativeWindow &window = *snapshot[i];
    if (!window.session || window.closed) {
            continue;
        }
        static_cast<void>(window.dispatch(HostDisplayEvent{monitors.monitors}));
    // The monitors' scales may have changed under the window: it moves to
    // its monitor's scale, the path a move across monitors takes.
    if (!window.closed) {
            window.apply_scale(window.scale_here());
        }
    }
}
void Runtime::dispatch(XEvent &event) {
#if defined(GUI_FORMS_HAVE_XRANDR)
  if (randr_event_base >= 0 && event.type == randr_event_base + RRScreenChangeNotify) {
    XRRUpdateConfiguration(&event);
    // Modes may have changed: every window reads its monitor's rate again.
    for (std::size_t i = 0; i < windows.size(); ++i) {
            (*windows[i]).nominal_rate_read = false;
        }
        report_displays();
    return;
  }
#endif
  // A compositing manager started or stopped: every window reports again,
  // in window-open order (PLAN.md §2.4).
  if (compositor && (*compositor).selection_event(event)) {
    const std::vector<std::shared_ptr<NativeWindow>> reporting = windows;
    for (std::size_t i = 0; i < reporting.size(); ++i) {
            (*reporting[i]).report_compositor_state();
        }
        return;
  }
  if (event.type == SelectionRequest) {
    selection_request(event.xselectionrequest);
    return;
  }
  if (event.type == SelectionClear) {
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Losing XdndSelection ends a drag's offer, never the clipboard.
    if (event.xselectionclear.selection == atom("XdndSelection")) {
      drag_offer_owner = 0;
      drag_offer.clear();
      return;
    }
#endif
    if (event.xselectionclear.selection != atom("CLIPBOARD")) {
            return;
        }
        clipboard_owner = 0;
    clipboard_text.clear();
    clipboard_image = {};
    clipboard_png.clear();
    return;
  }
  if (event.type == DestroyNotify) {
    for (std::size_t i = transfers.size(); i > 0; --i) {
            if (transfers[i - 1].requestor == event.xdestroywindow.window) {
                transfers.erase(transfers.begin() + static_cast<std::ptrdiff_t>(i - 1));
            }
        }
    }
  if (event.type == PropertyNotify) {
        selection_property(event.xproperty);
    }
    if (input_settings && (*input_settings).settings_event(event)) {
    report_input_settings();
    // Gtk/EnableAnimations rides in the compositor state; an unchanged
    // state is not sent again.
    const std::vector<std::shared_ptr<NativeWindow>> reporting = windows;
    for (std::size_t i = 0; i < reporting.size(); ++i) {
      (*reporting[i]).report_compositor_state();
    }
    // A new Xft.dpi gives every monitor a new scale (audit N66).
    const bool rescaled = device_monitors.empty() || device_monitors.front().scale != desktop_scale();
    if (rescaled) {
            report_displays();
        }
        return;
  }
#if defined(GUI_FORMS_HAVE_XI2)
  // XI 2 raw motion (selected on the root while a window's services hold
  // relative pointer mode): valuators 0 and 1 are the motion's x and y.
  if (event.type == GenericEvent && event.xcookie.extension == xi_opcode) {
    if (XGetEventData(display, &event.xcookie)) {
      if (event.xcookie.evtype == XI_RawMotion) {
        const XIRawEvent &raw = *static_cast<const XIRawEvent *>(event.xcookie.data);
        Point unaccelerated{};
        Point accelerated{};
        int value_index = 0;
        const int axes = raw.valuators.mask_len * 8;
        for (int axis = 0; axis < axes && axis < 2; ++axis) {
          if (!XIMaskIsSet(raw.valuators.mask, axis)) {
                        continue;
                    }
                    const double raw_value = raw.raw_values[value_index];
          const double value = raw.valuators.values[value_index];
          if (axis == 0) {
            unaccelerated.x = raw_value;
            accelerated.x = value;
          } else {
            unaccelerated.y = raw_value;
            accelerated.y = value;
          }
          value_index = value_index + 1;
        }
        const std::uint64_t timestamp = server_time_nanoseconds(raw.time);
        const std::vector<std::shared_ptr<NativeWindow>> receiving = windows;
        for (std::size_t i = 0; i < receiving.size(); ++i) {
                    if ((*receiving[i]).services) {
                        (*(*receiving[i]).services).relative_raw_motion(unaccelerated, accelerated, timestamp);
                    }
                }
            }
#if defined(XI_GesturePinchBegin)
      // XI 2.4 touchpad pinch, to the window it was selected on.
      if (event.xcookie.evtype == XI_GesturePinchBegin || event.xcookie.evtype == XI_GesturePinchUpdate ||
          event.xcookie.evtype == XI_GesturePinchEnd) {
        const XIGesturePinchEvent &pinch = *static_cast<const XIGesturePinchEvent *>(event.xcookie.data);
        const LinuxPinchStage stage = event.xcookie.evtype == XI_GesturePinchBegin ? LinuxPinchStage::begin
                                      : event.xcookie.evtype == XI_GesturePinchEnd ? LinuxPinchStage::end
                                                                                   : LinuxPinchStage::update;
        const bool cancelled = (pinch.flags & XIGesturePinchEventCancelled) != 0;
        const std::vector<std::shared_ptr<NativeWindow>> receiving = windows;
        for (std::size_t i = 0; i < receiving.size(); ++i) {
                    if ((*receiving[i]).xid == pinch.event) {
            (*receiving[i]).pinch_event(stage, cancelled, Point{pinch.event_x, pinch.event_y}, pinch.scale,
                                        pinch.delta_angle, Point{pinch.delta_x, pinch.delta_y},
                                        static_cast<unsigned>(pinch.mods.effective), pinch.time);
            break;
          }
                }
            }
#endif
#if defined(XI_TouchBegin)
      // XI 2.2 touch screen contacts, to the window that selected them:
      // detail is the touch's identity, event_x/y its position in the
      // window (device pixels).
      if (event.xcookie.evtype == XI_TouchBegin || event.xcookie.evtype == XI_TouchUpdate ||
          event.xcookie.evtype == XI_TouchEnd) {
        const XIDeviceEvent &touch = *static_cast<const XIDeviceEvent *>(event.xcookie.data);
        const touch_detail::TouchSampleAction action =
            event.xcookie.evtype == XI_TouchBegin ? touch_detail::TouchSampleAction::down
            : event.xcookie.evtype == XI_TouchEnd ? touch_detail::TouchSampleAction::up
                                                  : touch_detail::TouchSampleAction::update;
        const std::vector<std::shared_ptr<NativeWindow>> receiving = windows;
        for (std::size_t i = 0; i < receiving.size(); ++i) {
                    if ((*receiving[i]).xid == touch.event) {
            (*receiving[i]).touch_event(action, static_cast<std::uint32_t>(touch.detail),
                                        Point{touch.event_x, touch.event_y},
                                        static_cast<unsigned>(touch.mods.effective), touch.time);
            break;
          }
                }
            }
#endif
      XFreeEventData(display, &event.xcookie);
    }
    return;
  }
#endif
  // Tray icon windows belong to a window's services, not to the window.
  for (std::size_t i = 0; i < windows.size(); ++i) {
        if ((*windows[i]).services && (*(*windows[i]).services).tray_event(event)) {
            return;
        }
    }
    if (XFilterEvent(&event, None)) {
        return;
    }
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
        if ((*snapshot[i]).xid == event.xany.window) {
      (*snapshot[i]).event(event);
      break;
    }
    }
}
std::uint64_t Runtime::server_time_nanoseconds(Time time) noexcept {
  const std::uint32_t milliseconds = static_cast<std::uint32_t>(time);
  // The server's time wraps every 49.7 days; a value far below the last
  // is the wrap, not a step back.
  if (server_time_seen && milliseconds < last_server_time && last_server_time - milliseconds > 0x80000000U) {
        server_time_wraps = server_time_wraps + 1U;
    }
    server_time_seen = true;
  last_server_time = milliseconds;
  const std::uint64_t unwrapped = (server_time_wraps << 32U) | milliseconds;
  const std::uint64_t mapped = server_clock.map(unwrapped * 1'000'000U, now_ns());
  return mapped;
}
void Runtime::end_session() {
  // A copy: a closed callback may open a replacement window.
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t i = snapshot.size(); i > 0; --i) {
        (*snapshot[i - 1]).close(HostCloseReason::session_end, true);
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
  for (std::size_t i = 0; i < queued.size(); ++i) {
    const std::shared_ptr<NativeWindow> window = queued[i].window.lock();
    if (window) {
            (*window).action(queued[i].kind);
        }
    }
  // A guest has no accessibility bridge and runs no GLib context of its own
  // (the embedder's loop is the only loop).
  if (!guest) {
    accessibility_dispatch();
  }
  take_desktop_bus_changes();
  const bool ran = !queued.empty();
  return ran;
}
X11DesktopPreferences Runtime::desktop_preferences() const {
  X11DesktopPreferences preferences{};
  preferences.reduced_motion = input_settings && (*input_settings).reduced_motion();
#if defined(GUI_FORMS_LINUX_DBUS)
  if (desktop_bus) {
    // The portal's reduced-motion key, where it has one, before the
    // settings manager's Gtk/EnableAnimations.
    const PortalAppearance &appearance = (*desktop_bus).appearance();
    if (appearance.reduced_motion.has_value()) {
      preferences.reduced_motion = *appearance.reduced_motion;
    }
    preferences.high_contrast = appearance.high_contrast.value_or(false);
    preferences.dark_scheme = appearance.dark_scheme.value_or(false);
    preferences.assistive_technology = (*desktop_bus).assistive_technology();
  }
#endif
  return preferences;
}
void Runtime::take_desktop_bus_changes() {
#if defined(GUI_FORMS_LINUX_DBUS)
  if (!desktop_bus || !(*desktop_bus).take_changed()) {
    return;
  }
  // In window-open order, as for a compositor change; an unchanged state
  // is not sent again.
  const std::vector<std::shared_ptr<NativeWindow>> reporting = windows;
  for (std::size_t i = 0; i < reporting.size(); ++i) {
    (*reporting[i]).report_compositor_state();
  }
#endif
}
RunWait Runtime::service_windows(int maximum_wait) {
  RunWait result{maximum_wait, false};
  int &wait = result.milliseconds;
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  const std::chrono::steady_clock::time_point now =
      std::chrono::steady_clock::now();
  for (std::size_t i = transfers.size(); i > 0; --i) {
    const long long delay =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            transfers[i - 1].deadline - now)
            .count();
    if (delay <= 0) {
            transfers.erase(transfers.begin() + static_cast<std::ptrdiff_t>(i - 1));
        } else {
            wait = wait < 0 ? static_cast<int>(delay)
                      : std::min(wait, static_cast<int>(delay));
        }
    }
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    NativeWindow &window = *snapshot[i];
    window.update();
    window.first_show_staging = false;
    window.advance_first_show(std::chrono::steady_clock::now());
    if (window.closed) {
            continue;
        }
        // A touch contact's hold deadline is one more wake (and, once passed,
    // its context request).
    const int touch_hold_milliseconds = window.touch_hold_service(now_ns());
    if (touch_hold_milliseconds >= 0) {
            wait = wait < 0 ? touch_hold_milliseconds : std::min(wait, touch_hold_milliseconds);
        }
        // A waiting first show's deadline is one more wake.
    const stxlib::Optional<FrameTime> first_show_deadline = window.first_show.deadline();
    if (first_show_deadline.present()) {
      const long long first_show_delay =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              *first_show_deadline.value() - std::chrono::steady_clock::now())
              .count();
      const int first_show_milliseconds = static_cast<int>(std::clamp(
          first_show_delay + 1LL, 0LL, static_cast<long long>(std::numeric_limits<int>::max())));
      wait = wait < 0 ? first_show_milliseconds : std::min(wait, first_show_milliseconds);
    }
    // The live clock (stage DP): a registered live surface is sampled at
    // least every 16 ms, as the Windows host's waitable timer does.
    if ((*window.entry.model).has_live_surface_presentations() && !window.live_idle) {
            wait = wait < 0 ? 16 : std::min(wait, 16);
        }
        // The invalidation overlay's fade, while an outline shows or the
    // overlay was just turned off: 33 ms, as the Windows host's timer.
    if (invalidation_overlay_fading(window)) {
            wait = wait < 0 ? 33 : std::min(wait, 33);
        }
        const stxlib::Optional<FrameTime> deadline = (*window.entry.model).next_wake();
    if (deadline.present()) {
      const long long delay =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              *deadline.value() - std::chrono::steady_clock::now())
              .count();
      const int milliseconds = static_cast<int>(std::clamp(
          delay, 0LL, static_cast<long long>(std::numeric_limits<int>::max())));
      wait = wait < 0 ? milliseconds : std::min(wait, milliseconds);
    }
  }
  XFlush(display);
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
        if (!(*snapshot[i]).closed) {
            result.active = true;
        }
    }
    return result;
}
bool Runtime::wait_for_work(int milliseconds) {
  const bool woken = accessibility_wait(ConnectionNumber(display), wake_pipe[0], milliseconds);
  return woken;
}
int Runtime::focus_ring_wait() const {
  int wait = -1;
  const FrameTime now = FrameClock::now();
  for (std::size_t i = 0; i < windows.size(); ++i) {
    const NativeWindow &window = *windows[i];
    if (window.closed || !window.visible) {
      continue;
    }
    const stxlib::Optional<FrameTime> due = (*window.entry.model).next_focus_ring_step();
    if (due.absent()) {
      continue;
    }
    const std::chrono::milliseconds remaining = std::chrono::ceil<std::chrono::milliseconds>(*due.value() - now);
    const int milliseconds = static_cast<int>(std::clamp<std::int64_t>(remaining.count(), 0, 1'000));
    wait = wait < 0 ? milliseconds : std::min(wait, milliseconds);
  }
  return wait;
}
void Runtime::step_focus_rings() {
  const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
  for (std::size_t i = 0; i < snapshot.size(); ++i) {
    NativeWindow &window = *snapshot[i];
    if (window.closed || !window.visible) {
      continue;
    }
    const DamageRegion areas = (*window.entry.model).step_focus_ring(FrameClock::now());
    // A frame the window still holds, and a raster with no frame, come
    // first: the present that follows composes the ring.
#if defined(GUI_FORMS_PREPARED_TEXT)
    const bool frame_held = window.first_show.waiting() || !window.damage.empty() || !window.pending_copies.empty();
#else
    const bool frame_held = window.first_show.waiting() || !window.raster_holds_frame || !window.damage.empty() ||
                            !window.pending_copies.empty();
#endif
    if (areas.empty() || frame_held) {
      continue;
    }
    PresentedArea copied;
    static_cast<void>(present_raster_rectangles(window, areas.rectangles(), copied));
  }
  XFlush(display);
}
void Runtime::wait_between_turns(int milliseconds) {
  const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  while (true) {
    int remaining = milliseconds;
    if (milliseconds >= 0) {
      const std::chrono::milliseconds waited = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - started);
      remaining = static_cast<int>(std::max<std::int64_t>(milliseconds - waited.count(), 0));
    }
    const int ring = focus_ring_wait();
    if (ring < 0 || (remaining >= 0 && remaining <= ring)) {
      static_cast<void>(wait_for_work(remaining));
      return;
    }
    // The program's work first: the ring steps only when nothing arrived.
    if (wait_for_work(ring)) {
      return;
    }
    gui_forms::detail::call_failing_fast("linux.step_focus_rings", &Runtime::step_focus_rings, *this);
  }
}
bool Runtime::guest_ring_turn(RunWait &wait) {
  if (!guest_serviced || focus_ring_wait() != 0 || XPending(display) > 0) {
    return false;
  }
  const FrameTime now = FrameClock::now();
  if (guest_service_due.present() && *guest_service_due.value() <= now) {
    return false;
  }
  pollfd woken{wake_pipe[0], POLLIN, 0};
  if (::poll(&woken, 1, 0) != 0) {
    return false;
  }
#if defined(GUI_FORMS_LINUX_DBUS)
  // A file chooser's replies are read in a full turn.
  for (std::size_t i = 0; i < windows.size(); ++i) {
    const std::shared_ptr<PortalFileChooser> &chooser = (*windows[i]).portal_chooser;
    if (chooser && (*chooser).running()) {
      return false;
    }
  }
#endif
  gui_forms::detail::call_failing_fast("linux.step_focus_rings", &Runtime::step_focus_rings, *this);
  wait.milliseconds = focus_ring_wait();
  if (guest_service_due.present()) {
    const std::chrono::milliseconds remaining =
        std::chrono::ceil<std::chrono::milliseconds>(*guest_service_due.value() - now);
    const int due = static_cast<int>(std::clamp<std::int64_t>(remaining.count(), 0, std::numeric_limits<int>::max()));
    wait.milliseconds = wait.milliseconds < 0 ? due : std::min(wait.milliseconds, due);
  }
  wait.active = true;
  return true;
}
void Runtime::step(int maximum_wait) {
  if ((terminate_installed || hangup_installed) && session_end_signalled != 0) {
    char bytes[128];
    while (::read(wake_pipe[0], bytes, sizeof(bytes)) > 0) {
    }
    session_end_signalled = 0;
    end_session();
    return;
  }
  // Woken work (window actions, accessibility dispatch) and the windows'
  // service (posted work, timers, layout and paint) run application code:
  // each goes through the fail-fast boundary, as an X event does.
  bool dispatched = gui_forms::detail::call_failing_fast("linux.run_woken_work", &Runtime::run_woken_work, *this);
  // A bounded turn (audit N68): events left over stay queued, and the
  // check at the end returns without waiting so the next turn takes them.
  const std::chrono::steady_clock::time_point turn_start = std::chrono::steady_clock::now();
  std::size_t turn_events = 0U;
  while (XPending(display) > 0) {
    dispatched = true;
    XEvent event{};
    XNextEvent(display, &event);
    if (superseded_motion(display, event)) {
            continue;
        }
        // One X event is the native callback of this loop: application code
    // runs under it, so it goes through the fail-fast boundary.
    gui_forms::detail::call_failing_fast("linux.x11_event", &Runtime::dispatch, *this, event);
    turn_events = turn_events + 1U;
    if (turn_events >= turn_event_limit) {
            break;
        }
        if (std::chrono::steady_clock::now() - turn_start >= turn_time_limit) {
            break;
        }
    }
  const RunWait serviced =
      gui_forms::detail::call_failing_fast("linux.service_windows", &Runtime::service_windows, *this, maximum_wait);
  if (!serviced.active) {
        return;
    }
    // Closing callbacks can enqueue more work; the pipe keeps that work visible.
  if (dispatched || XPending(display) > 0 || serviced.milliseconds == 0) {
        return;
    }
    wait_between_turns(serviced.milliseconds);
}
RunWait Runtime::guest_step() {
  // Turned only for the focus ring's pulse: its step, and no service.
  RunWait ring_turn{};
  if (guest_ring_turn(ring_turn)) {
    return ring_turn;
  }
  // step's turn without its wait (the embedder's loop waits) and without
  // the session-end signal (a guest installs no handler). Bounded as step:
  // events left over make the next turn due at once.
  static_cast<void>(gui_forms::detail::call_failing_fast("linux.run_woken_work", &Runtime::run_woken_work, *this));
  const std::chrono::steady_clock::time_point turn_start = std::chrono::steady_clock::now();
  std::size_t turn_events = 0U;
  while (XPending(display) > 0) {
    XEvent event{};
    // stxc-wait: host-unbounded called only after XPending counted an event, so it takes one already queued
    XNextEvent(display, &event);
    if (superseded_motion(display, event)) {
      continue;
    }
    gui_forms::detail::call_failing_fast("linux.x11_event", &Runtime::dispatch, *this, event);
    turn_events = turn_events + 1U;
    if (turn_events >= turn_event_limit || std::chrono::steady_clock::now() - turn_start >= turn_time_limit) {
      break;
    }
  }
#if defined(GUI_FORMS_LINUX_DBUS)
  // The bus a guest's file chooser holds (begin_portal_dialog): its reply
  // and Response arrive here, on the embedder's loop.
  bool chooser_waiting = false;
  for (std::size_t i = 0; i < windows.size(); ++i) {
    const std::shared_ptr<PortalFileChooser> &chooser = (*windows[i]).portal_chooser;
    if (chooser && (*chooser).running()) {
      chooser_waiting = true;
    }
  }
  LinuxDesktopBus *const bus = LinuxDesktopBus::current();
  if (bus != nullptr) {
    (*bus).serve();
  }
#endif
  RunWait serviced =
      gui_forms::detail::call_failing_fast("linux.service_windows", &Runtime::service_windows, *this, -1);
  reclaim();
  if (XPending(display) > 0) {
    serviced.milliseconds = 0;
  }
#if defined(GUI_FORMS_LINUX_DBUS)
  // A pumped guest has no watch on the bus: while a chooser waits, the
  // embedder turns it at least this often.
  constexpr int chooser_turn_milliseconds = 50;
  if (chooser_waiting && (serviced.milliseconds < 0 || serviced.milliseconds > chooser_turn_milliseconds)) {
    serviced.milliseconds = chooser_turn_milliseconds;
  }
#endif
  guest_serviced = serviced.active;
  guest_service_due = stxlib::Optional<FrameTime>::none();
  if (serviced.milliseconds >= 0) {
    guest_service_due.set(FrameClock::now() + std::chrono::milliseconds{serviced.milliseconds});
  }
  // The ring's step is one more turn for the embedder, taken alone.
  const int ring = focus_ring_wait();
  if (ring >= 0) {
    serviced.milliseconds = serviced.milliseconds < 0 ? ring : std::min(serviced.milliseconds, ring);
  }
  return serviced;
}
bool NativeWindow::rebuild_guest_window(::Window parent) {
  // What belonged to the window that went: its server resources that
  // outlive it (the counters, the graphics context, the input context) and
  // the presenter, made again at the next present for the new window.
  presenter.reset();
  destroy_frame_sync();
  if (input != nullptr) {
    XDestroyIC(input);
    input = nullptr;
  }
  if (gc != nullptr) {
    XFreeGC(runtime.display, gc);
    gc = nullptr;
  }
  xid = 0;
  guest_window_lost = false;
  focused = false;
  reported_root_position.reset();
  const unsigned width = std::max<unsigned>(reported.width, 1U);
  const unsigned height = std::max<unsigned>(reported.height, 1U);
  create_x_window(parent, 0, 0, width, height, argb);
  if (xid == 0) {
    return false;
  }
  // Detached: unmapped, its raster kept; the next attach maps it at once.
  action(ActionKind::hide);
  return true;
}
#if defined(GUI_FORMS_GUEST_BUILD) && defined(GUI_FORMS_LINUX_DBUS)
namespace {
// The portal chooser's end, for the window's services.
void portal_dialog_ended(void *context, const HostDialogResult &result) noexcept {
  NativeWindow &window = *static_cast<NativeWindow *>(context);
  if (window.services) {
    (*window.services).portal_dialog_ended(result);
  }
}
} // namespace
#endif
HostServiceStatus NativeWindow::begin_portal_dialog(const HostDialogRequest &request) {
  HostServiceStatus status{};
#if defined(GUI_FORMS_GUEST_BUILD) && defined(GUI_FORMS_LINUX_DBUS)
  if (!portal_chooser) {
    portal_chooser = gui_forms::detail::make_library_shared<PortalFileChooser>(
        PortalFileChooser::EndSink{this, &portal_dialog_ended});
  }
  // The portal places its chooser over a top-level window: the embedder's
  // that holds the guest (each step up through XQueryTree).
  ::Window top = runtime.guest_parent;
  const ::Window root = DefaultRootWindow(runtime.display);
  for (int depth = 0; depth < 64 && top != 0; ++depth) {
    ::Window found_root = 0;
    ::Window found_parent = 0;
    ::Window *children = nullptr;
    unsigned count = 0;
    // stxc-wait: host-unbounded an Xlib round trip for the parent's window tree (Xlib has no deadline)
    if (XQueryTree(runtime.display, top, &found_root, &found_parent, &children, &count) == 0) {
      break;
    }
    if (children != nullptr) {
      XFree(children);
    }
    if (found_parent == 0 || found_parent == root) {
      break;
    }
    top = found_parent;
  }
  status = (*portal_chooser).begin(static_cast<std::uint64_t>(top), request);
#else
  static_cast<void>(request);
  status.error = HostServiceError::unsupported;
#endif
  return status;
}
int Runtime::guest_bus_descriptor() const noexcept {
#if defined(GUI_FORMS_GUEST_BUILD) && defined(GUI_FORMS_LINUX_DBUS)
  for (std::size_t i = 0; i < windows.size(); ++i) {
    if ((*windows[i]).portal_chooser) {
      return (*(*windows[i]).portal_chooser).wait_descriptor();
    }
  }
#endif
  return -1;
}
HostDialogResult NativeWindow::dialog(const HostDialogRequest &request) {
  // X11 has no native file chooser of its own: the host's is a window of
  // its own whose run would nest inside the embedder's loop, so a guest
  // refuses it here (show_dialog) and begins the desktop portal's instead
  // (begin_portal_dialog).
  if (runtime.guest) {
    HostDialogResult refused{};
    refused.request_id = request.request_id;
    refused.status.error = HostServiceError::unsupported;
    return refused;
  }
  return retained_dialog(*this, request);
}
bool NativeWindow::reports_frame_moves() const noexcept {
  if (entry.popup.absent()) {
        return true;
    }
    const HostPopupPlacement &popup = *entry.popup.value();
  const bool takes_focus = !host_transient_is_splash(popup.kind) &&
                           popup.focus == HostPopupFocus::takes_focus;
  return takes_focus;
}

std::optional<X11RootPosition> NativeWindow::root_position() const {
  int x{};
  int y{};
  ::Window child{};
  if (!XTranslateCoordinates(runtime.display, xid,
                             DefaultRootWindow(runtime.display), 0, 0, &x, &y,
                             &child)) {
        return std::nullopt;
    }
    const X11RootPosition position{x, y};
  return position;
}

void NativeWindow::report_moved_to_model() {
  if (closed || !reports_frame_moves()) {
        return;
    }
    const std::optional<X11RootPosition> read = root_position();
  if (!read.has_value()) {
        return;
    }
    const X11RootPosition position = *read;
  const bool moved = reported_root_position.has_value() &&
                     ((*reported_root_position).x != position.x ||
                      (*reported_root_position).y != position.y);
  reported_root_position = position;
  if (moved) {
        (*entry.model).report_frame_moved();
    }
}

HostWindowFrame NativeWindow::frame() const {
  HostWindowFrame result;
  int x{};
  int y{};
  ::Window child{};
  if (!XTranslateCoordinates(runtime.display, xid,
                             DefaultRootWindow(runtime.display), 0, 0, &x, &y,
                             &child)) {
        return result;
    }
    const DesktopLogicalPoint origin = desktop_logical_point(
      runtime.device_monitors, DesktopDevicePoint{static_cast<double>(x), static_cast<double>(y)});
  result.content = {origin.x, origin.y, size().width, size().height};
  result.outer = result.content;
  // _NET_FRAME_EXTENTS: left, right, top, bottom, in pixels (EWMH).
  Atom type{};
  int format{};
  unsigned long count{};
  unsigned long remaining{};
  unsigned char *data = nullptr;
  if (XGetWindowProperty(runtime.display, xid,
                         runtime.atom("_NET_FRAME_EXTENTS"), 0, 4, False,
                         XA_CARDINAL, &type, &format, &count, &remaining,
                         &data) == Success &&
      type == XA_CARDINAL && format == 32 && count == 4 && data != nullptr) {
    // Format-32 properties arrive as an array of long (Xlib).
    const long *extents = reinterpret_cast<const long *>(data);
    // The extents are device pixels around the client area.
    const double left = static_cast<double>(extents[0]) / scale();
    const double right = static_cast<double>(extents[1]) / scale();
    const double top = static_cast<double>(extents[2]) / scale();
    const double bottom = static_cast<double>(extents[3]) / scale();
    result.outer = {result.content.x - left, result.content.y - top,
                    result.content.width + left + right,
                    result.content.height + top + bottom};
    result.outer_measured = true;
  }
  if (data != nullptr) {
        XFree(data);
    }
    return result;
}
HostServiceStatus NativeWindow::request_frame(Rect content) {
  if (closed) {
        return {HostServiceError::after_shutdown};
    }
    const Size minimum = minimum_size();
  if (content.width < minimum.width || content.height < minimum.height) {
        return {HostServiceError::invalid_argument};
    }
    if (fallback_fullscreen || window_state_fixed(*this)) {
        return {HostServiceError::unsupported};
    }
    // The logical origin on the device desktop, and the extent at the scale
  // of the monitor it lands on (the window re-rasters there when its
  // ConfigureNotify arrives).
  double target_scale = 1.0;
  const DesktopDevicePoint origin =
      desktop_device_point(runtime.device_monitors, DesktopLogicalPoint{content.x, content.y}, target_scale);
  // Static gravity: the requested position is the client area's own, so
  // the window manager places its frame around it (ICCCM 4.1.2.3).
  XSizeHints hints{};
  hints.flags = PMinSize | USPosition | USSize | PWinGravity;
  hints.x = static_cast<int>(stxlib::round_to_i64_saturated(origin.x));
  hints.y = static_cast<int>(stxlib::round_to_i64_saturated(origin.y));
  hints.width = static_cast<int>(device_extent(content.width, target_scale));
  hints.height = static_cast<int>(device_extent(content.height, target_scale));
  hints.min_width = gui_forms::detail::saturating_cast<int>(std::ceil(minimum.width * target_scale));
  hints.min_height = gui_forms::detail::saturating_cast<int>(std::ceil(minimum.height * target_scale));
  hints.win_gravity = StaticGravity;
  XSetWMNormalHints(runtime.display, xid, &hints);
  XMoveResizeWindow(runtime.display, xid, hints.x, hints.y,
                    static_cast<unsigned>(hints.width),
                    static_cast<unsigned>(hints.height));
  XFlush(runtime.display);
  return {};
}
void NativeWindow::report_nominal_rate() {
  nominal_rate_read = true;
  int x{};
  int y{};
  ::Window child{};
  if (!XTranslateCoordinates(runtime.display, xid, DefaultRootWindow(runtime.display), 0, 0, &x, &y, &child)) {
        return;
    }
    const FrameInterval period = x11_refresh_period_at(runtime.display, x + static_cast<int>(reported.width / 2U),
                                                     y + static_cast<int>(reported.height / 2U));
  if (period <= FrameInterval::zero()) {
        return;
    }
    const DisplayTiming held = (*entry.model).display_timing();
  // The compositor's display timing (frame timings) times the display
  // itself: a nominal rate within a hundredth of it leaves it; another rate
  // means another display.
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
namespace {

// CLOCK_MONOTONIC now in microseconds; 0 when the clock cannot be read.
[[nodiscard]] std::uint64_t monotonic_microseconds_now() noexcept {
  timespec monotonic{};
  if (clock_gettime(CLOCK_MONOTONIC, &monotonic) != 0) {
        return 0U;
    }
    const std::uint64_t result = static_cast<std::uint64_t>(monotonic.tv_sec) * 1'000'000U +
                               static_cast<std::uint64_t>(monotonic.tv_nsec) / 1'000U;
  return result;
}

} // namespace
bool NativeWindow::create_frame_sync() {
#if defined(GUI_FORMS_HAVE_XSYNC)
  if (!runtime.xsync_available || xid == 0) {
        return false;
    }
    XSyncValue zero{};
  XSyncIntToValue(&zero, 0);
  const XSyncCounter basic = XSyncCreateCounter(runtime.display, zero);
  const XSyncCounter extended = XSyncCreateCounter(runtime.display, zero);
  if (basic == None || extended == None) {
    if (basic != None) {
            XSyncDestroyCounter(runtime.display, basic);
        }
        if (extended != None) {
            XSyncDestroyCounter(runtime.display, extended);
        }
        return false;
  }
  sync_basic_counter = basic;
  sync_extended_counter = extended;
  // The basic counter first, then the extended one (wm-spec).
  const unsigned long counters[] = {static_cast<unsigned long>(basic), static_cast<unsigned long>(extended)};
  XChangeProperty(runtime.display, xid, runtime.atom("_NET_WM_SYNC_REQUEST_COUNTER"), XA_CARDINAL, 32,
                  PropModeReplace, reinterpret_cast<const unsigned char *>(counters), 2);
  return true;
#else
  return false;
#endif
}
void NativeWindow::destroy_frame_sync() noexcept {
#if defined(GUI_FORMS_HAVE_XSYNC)
  if (sync_basic_counter != 0) {
        XSyncDestroyCounter(runtime.display, static_cast<XSyncCounter>(sync_basic_counter));
    }
    if (sync_extended_counter != 0) {
        XSyncDestroyCounter(runtime.display, static_cast<XSyncCounter>(sync_extended_counter));
    }
#endif
  sync_basic_counter = 0;
  sync_extended_counter = 0;
}
void NativeWindow::set_sync_counter(XID counter, std::uint64_t value) noexcept {
#if defined(GUI_FORMS_HAVE_XSYNC)
  if (counter == 0) {
        return;
    }
    XSyncValue sync_value{};
  XSyncIntsToValue(&sync_value, static_cast<unsigned int>(value & 0xffffffffULL),
                   static_cast<int>(value >> 32U));
  XSyncSetCounter(runtime.display, static_cast<XSyncCounter>(counter), sync_value);
#else
  static_cast<void>(counter);
  static_cast<void>(value);
#endif
}
void NativeWindow::begin_frame_sync() noexcept {
  if (sync_extended_counter == 0) {
        return;
    }
    const stxlib::Optional<std::uint64_t> begun = frame_sync.begin_frame();
  if (begun.present()) {
        set_sync_counter(sync_extended_counter, *begun.value());
    }
}
void NativeWindow::end_frame_sync() noexcept {
  if (sync_extended_counter == 0) {
        return;
    }
    const stxlib::Optional<std::uint64_t> ended = frame_sync.end_frame();
  if (ended.present()) {
        set_sync_counter(sync_extended_counter, *ended.value());
    }
    // A resize's basic request is answered by the frame drawn after it.
  const stxlib::Optional<std::uint64_t> answer = frame_sync.take_basic_answer();
  if (answer.present()) {
        set_sync_counter(sync_basic_counter, *answer.value());
    }
    XFlush(runtime.display);
}
bool NativeWindow::frame_sync_message(const XClientMessageEvent &message) {
  if (sync_extended_counter == 0 || message.format != 32) {
        return false;
    }
    const long *const data = message.data.l;
  if (message.message_type == runtime.atom("WM_PROTOCOLS") &&
      static_cast<Atom>(data[0]) == runtime.atom("_NET_WM_SYNC_REQUEST")) {
    frame_sync.take_sync_request(x11_frame_sync_value(data[2], data[3]), data[4] != 0);
    return true;
  }
  if (message.message_type == runtime.atom("_NET_WM_FRAME_DRAWN")) {
    const std::uint64_t counter = x11_frame_sync_value(data[0], data[1]);
    const std::uint64_t drawn = x11_frame_sync_value(data[2], data[3]);
    // Kept for the frame's timings message, which gives its presentation
    // as an offset from this.
    drawn_frames[drawn_frame_next] = DrawnFrame{counter, drawn};
    drawn_frame_next = (drawn_frame_next + 1U) % drawn_frames.size();
    // A compositor that sends no timings still stamps each frame it drew:
    // the estimator measures the display from those stamps.
    if (!frame_timings_seen && !closed) {
      const std::uint64_t now_microseconds = monotonic_microseconds_now();
      if (now_microseconds != 0U) {
        const FrameTime stamp = x11_monotonic_to_frame_time(drawn, now_microseconds, FrameClock::now());
        static_cast<void>((*entry.model).note_presentation_completed(stamp));
      }
    }
    return true;
  }
  if (message.message_type == runtime.atom("_NET_WM_FRAME_TIMINGS")) {
    const std::uint64_t counter = x11_frame_sync_value(data[0], data[1]);
    for (std::size_t index = 0; index < drawn_frames.size(); ++index) {
      if (drawn_frames[index].counter != counter || drawn_frames[index].drawn_microseconds == 0U) {
                continue;
            }
            X11FrameTimings timings;
      timings.drawn_microseconds = drawn_frames[index].drawn_microseconds;
      timings.presentation_offset_microseconds = static_cast<std::int32_t>(data[2]);
      timings.refresh_interval_microseconds = static_cast<std::uint32_t>(data[3]);
      const std::uint64_t now_microseconds = monotonic_microseconds_now();
      if (now_microseconds == 0U || closed) {
                break;
            }
            const stxlib::Optional<DisplayTiming> timing =
          x11_frame_timings_display_timing(timings, now_microseconds, FrameClock::now());
      if (timing.absent()) {
                break;
            }
            frame_timings_seen = true;
      // A display-sourced timing is replaced only by another one.
      if ((*entry.model).display_timing().source != DisplayTimingSource::display ||
          (*timing.value()).source == DisplayTimingSource::display) {
                static_cast<void>((*entry.model).set_display_timing(*timing.value()));
            }
            break;
    }
    return true;
  }
  return false;
}
double NativeWindow::scale_here() const {
  int x{};
  int y{};
  ::Window child{};
  if (!XTranslateCoordinates(runtime.display, xid, DefaultRootWindow(runtime.display), 0, 0, &x, &y,
                             &child)) {
        return scale();
    }
    const DesktopDevicePoint centre{static_cast<double>(x) + static_cast<double>(reported.width) / 2.0,
                                  static_cast<double>(y) + static_cast<double>(reported.height) / 2.0};
  const double here = runtime.scale_at(centre);
  return here;
}
void NativeWindow::apply_scale(double next) {
  const std::optional<gui_forms::detail::PositiveFiniteScale> taken = gui_forms::detail::PositiveFiniteScale::of(next);
  if (closed || !taken || *taken == extent.scale()) {
        return;
    }
    // The window keeps a scale only once the session took it: a refused one
  // (a closed session phase) leaves host and model at the old one
  // (THROW_INVENTORY S5).
  if (!dispatch(HostScaleEvent{next}).accepted()) {
        return;
    }
    // The logical size the model holds, at the old scale.
  const Size held = size();
  // Until a resize below says otherwise, the model keeps its logical size at
  // the new scale: the extent holds the device pixels that cover it there
  // (within half a device pixel of it).
  extent = gui_forms::detail::RasterExtent(
      x11_device_extent(static_cast<int>(device_extent(held.width, next)),
                        static_cast<int>(device_extent(held.height, next))),
      *taken);
  if (closed) {
        return;
    }
    // Pixel distances follow the scale.
  if (runtime.input_settings) {
        static_cast<void>(dispatch(input_settings_event()));
    }
    if (accessibility) {
        (*accessibility).set_scale(scale());
    }
    write_minimum_hint();
  if (fallback_fullscreen || window_state_fixed(*this)) {
    // The window manager holds the device size: the logical size changes.
    const gui_forms::detail::RasterExtent resized(presented_extent(reported), *taken);
    if (resized.logical().size() != held && dispatch(HostResizeEvent{resized.logical().size()}).accepted()) {
            extent = resized;
        }
    } else {
    // The logical size stays; the device size follows. Until the server's
    // ConfigureNotify, the device size is the one asked for.
    reported = extent.device();
    XResizeWindow(runtime.display, xid, reported.width, reported.height);
    XFlush(runtime.display);
  }
  // The whole window re-rasters at the new scale on the next update.
  raster_holds_frame = false;
  damage.add({0, 0, size().width, size().height});
  if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}
HostInputSettingsEvent NativeWindow::input_settings_event() const {
  HostInputSettingsEvent settings_event{};
  if (!runtime.input_settings) {
        return settings_event;
    }
    const XSettingsWatch &watch = *runtime.input_settings;
  PointerSettings pointer = watch.pointer_settings();
  // The desktop's drag rectangle is in device pixels; the defaults are
  // logical already.
  if (pointer.drag_origin == SettingOrigin::host) {
    pointer.drag_width = pointer.drag_width / scale();
    pointer.drag_height = pointer.drag_height / scale();
  }
  settings_event.double_click_milliseconds = watch.double_click_milliseconds();
  settings_event.double_click_origin = watch.double_click_origin();
  settings_event.pointer = pointer;
  settings_event.caret = watch.caret_settings();
  return settings_event;
}
void NativeWindow::write_minimum_hint() {
  const Size minimum = minimum_size();
  XSizeHints hints{};
  long supplied{};
  XGetWMNormalHints(runtime.display, xid, &hints, &supplied);
  hints.flags = hints.flags | PMinSize;
  hints.min_width = gui_forms::detail::saturating_cast<int>(std::ceil(minimum.width * scale()));
  hints.min_height = gui_forms::detail::saturating_cast<int>(std::ceil(minimum.height * scale()));
  XSetWMNormalHints(runtime.display, xid, &hints);
}
#include "linux_splashscreen.inc"
} // namespace gui_forms::host::linux_detail
namespace gui_forms::host {

namespace {

// The display connection connect_linux_host opened and no run took yet.
// Trivially destructible: an atomic pointer.
std::atomic<Display*>& connected_display() noexcept {
  static std::atomic<Display*> display{nullptr};
  return display;
}

} // namespace

void connect_linux_host() noexcept {
  if (connected_display().load(std::memory_order_relaxed) != nullptr) {
        return;
    }
    // A refusal leaves the run to open the display and report it.
  // stxc-wait: host-unbounded the X server's connect and handshake, the same wait the run's own XOpenDisplay makes (Xlib has no deadline)
  Display* const opened = XOpenDisplay(nullptr);
  connected_display().store(opened, std::memory_order_relaxed);
}

void release_linux_host() noexcept {
  Display* const held = take_linux_connected_display();
  if (held != nullptr) {
        XCloseDisplay(held);
    }
}

Display* take_linux_connected_display() noexcept {
  Display* const held = connected_display().exchange(nullptr, std::memory_order_relaxed);
  return held;
}

// OffscreenRaster::create's lookup (offscreen_font_lookup.hpp): the windows' own source.
gui_forms::detail::BundledFontLocation offscreen_bundled_font_location() {
  const gui_forms::detail::BundledFontLocation location = linux_detail::fonts_location();
  return location;
}
std::unique_ptr<gui_forms::detail::SplashscreenSurface> open_platform_splashscreen(const Size size) {
  std::unique_ptr<gui_forms::detail::SplashscreenSurface> surface = linux_detail::open_x11_splashscreen(size);
  return surface;
}
// accessibility: ATK/AT-SPI publication of the semantic tree, including
// AtkText, verified by the AT-SPI client tests over a fixture and the
// Gallery (stage A). ATK is a required dependency of this host.
HostCapabilities linux_capabilities() {
  HostCapabilities capabilities{HostCapabilities::current_protocol_version, "linux-x11",
          HostCapability::lifecycle | HostCapability::scale_notifications |
              HostCapability::accessibility | HostCapability::frame_capture |
              HostCapability::monitor_geometry |
              HostCapability::occlusion | HostCapability::scheduled_wake |
              HostCapability::pointer_input | HostCapability::keyboard_input |
              HostCapability::pointer_capture | HostCapability::cursor |
              HostCapability::clipboard | HostCapability::clipboard_images |
              HostCapability::dialogs | HostCapability::sound_cues |
              HostCapability::typed_drag_destination |
              // XDND both ways (linux_drag_drop.cpp).
              HostCapability::typed_drag_source |
              HostCapability::runtime_windows | HostCapability::window_frames |
              HostCapability::screen_pointer | HostCapability::window_at_point |
              HostCapability::window_ordering |
              HostCapability::transparent_windows |
              HostCapability::compositor_notifications |
              // Reduced motion (the portal's reduced-motion, else
              // Gtk/EnableAnimations); text size is the Xft.dpi scale.
              HostCapability::accessibility_preferences |
#if defined(GUI_FORMS_LINUX_DBUS)
              // High contrast and the color scheme from the desktop portal
              // (desktop_bus_watch.hpp).
              HostCapability::presentation_preferences |
#endif
              HostCapability::transient_surfaces |
              HostCapability::opaque_transient_surfaces |
              HostCapability::window_state_reports |
              // Relative pointer mode (Services): confinement and warps
              // are core X; the deltas need XI 2 raw motion, which
              // Services drops from its report where the server lacks it.
              HostCapability::pointer_confinement | HostCapability::pointer_warp |
              // Addresses open through xdg-open (Services::open_url_impl).
              HostCapability::open_url
#if defined(GUI_FORMS_HAVE_XI2)
              | HostCapability::relative_pointer | HostCapability::raw_pointer_motion
#endif
              ,
          // X11 desktops follow the PC keyboard convention.
          pc_key_map()};
  // locale: the environment's POSIX locale (read_posix_locale); none for
  // the C and POSIX locales. A high-integrity build reads no environment
  // variable (cmake/HighIntegrity.cmake): the host reports no locale, the
  // controls start from portable_host_locale(), and the program sets its own
  // formats.
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
  const std::optional<HostLocale> locale = read_posix_locale();
  if (locale.has_value()) {
    capabilities.locale = *locale;
    capabilities.available = capabilities.available | HostCapability::locale;
  }
  // Presentation (docs/user/presentation.md): host scroll where the policy
  // turns it on. No direct buffers: the X11 Present path was retired.
  const presentation::PresentPolicy policy = presentation::present_policy_from_environment();
  if (policy.host_scroll) {
        capabilities.available = capabilities.available | HostCapability::host_scroll;
    }
  // Printing where the host's print command is (Services::print_sheets_impl,
  // linux_printing.cpp): `lp` on PATH at startup. Its questions are asked
  // by PrintDialog's panel, so no print_dialog.
  if (gui_forms::host::detail::lp_on_path()) {
    capabilities.available = capabilities.available | HostCapability::printing;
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
std::int32_t run_linux_application(std::vector<LinuxApplicationWindow> windows,
                                  LinuxApplicationOptions application) {
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
  // A program that calls this entry itself (Explore) gets the automation as
  // Application::run starts it, each window joining under its stable id once
  // its host is ready. Under Application::run or the single-window entry the
  // outer scope has already started it, and this one does nothing.
  gui_forms::automation::AutomationRunScope automation{};
  {
      // Help flags never start the native host.
      std::vector<gui_forms::automation::HelpWindow> named{};
      for (const LinuxApplicationWindow& entry : windows) {
          named.push_back(gui_forms::automation::HelpWindow{entry.model.get(), entry.stable_id});
      }
      automation.answer_help_before_host(named);
  }
  std::deque<gui_forms::detail::DirectRunWindow> direct_windows;
  if (automation.outermost()) {
    for (LinuxApplicationWindow &entry : windows) {
      if (!entry.model) {
                continue;
            }
            direct_windows.emplace_back();
      entry.options.host_ready = direct_windows.back().wrap(*entry.model, entry.stable_id,
                                                            std::move(entry.options.host_ready));
    }
  }
#endif
  const std::shared_ptr<linux_detail::RunOpenState> open_state =
      gui_forms::detail::make_library_shared<linux_detail::RunOpenState>();
  try {
    // The run holds the bundled font set, so windows opened and closed during it share one
    // copy of each face.
    const std::shared_ptr<gui_forms::detail::BundledFontSet> run_fonts =
        gui_forms::detail::shared_bundled_font_set(linux_detail::fonts_location(),
                                                   posix_sealed_pages());
    // The run's Splash baker (Part S, phase 2), after the fonts it paints with and
    // before every window, so it outlives each tooltip that reads it.
    const gui_forms::render::SkiaSplashBakeRun splash_baking(run_fonts);
    linux_detail::Runtime runtime;
    runtime.windowing = std::make_unique<linux_detail::X11Windowing>(runtime);
    // Ends the windowing on every exit from here, before ~Runtime closes the
    // remaining windows: the program's handles stop reaching it first.
    const linux_detail::WindowingEndGuard end_guard{
        open_state.get(), &application, runtime.windowing.get()};
    (*open_state).windowing = runtime.windowing.get();
    if (application.windowing_ready) {
            application.windowing_ready(*runtime.windowing,
                                  linux_detail::RunOpen{open_state});
        }
        // Owners first; a cycle or an unknown owner leaves windows unopened.
    std::vector<bool> opened(windows.size(), false);
    std::size_t remaining = windows.size();
    bool progress = true;
    while (remaining > 0 && progress) {
      progress = false;
      for (std::size_t i = 0; i < windows.size(); ++i) {
        if (opened[i]) {
                    continue;
                }
                if (!windows[i].owner_id.empty() &&
            (*runtime.windowing).find(windows[i].owner_id).absent()) {
                    continue;
                }
                const HostWindowAdmission admission =
            (*runtime.windowing).open(std::move(windows[i]), false);
        if (!admission.status.accepted()) {
                    return 2;
                }
                opened[i] = true;
        --remaining;
        progress = true;
      }
    }
    if (remaining > 0) {
            return 2;
        }
        (*runtime.windowing).mark_started();
    for (std::size_t i = 0; i < runtime.windows.size(); ++i) {
            (*runtime.windows[i]).ready();
        }
        bool primary_open = true;
    while (primary_open) {
      runtime.step();
      runtime.report_activation();
      runtime.reclaim();
      primary_open = false;
      for (std::size_t i = 0; i < runtime.windows.size(); ++i) {
        const linux_detail::NativeWindow &window = *runtime.windows[i];
        if (!window.closed && window.entry.owner_id.empty() &&
            !window.entry.tool_window) {
                    primary_open = true;
                }
            }
    }
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Portable contract: a requested capture that was never saved fails the
    // process even when the window closed normally.
    for (std::size_t i = 0; i < runtime.windows.size(); ++i) {
      const linux_detail::NativeWindow &window = *runtime.windows[i];
      if (!window.entry.options.capture_path.empty() &&
          !window.frame_capture_saved) {
                return 6;
            }
        }
#endif
    return 0;
  } catch (const std::exception &error) {
    std::cerr << "GUI.Forms Linux host: " << error.what() << '\n';
    return 1;
  }
}
std::int32_t run_linux(std::unique_ptr<gui_forms::Window> window,
              LinuxHostOptions options) {
  if (!window) {
        return 2;
    }
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
  // The automation (--mcp-shared, --mcp-fcfs, --mcp-script) as Application::run starts it; it
  // ends after the window's model and the window's state below.
  gui_forms::automation::AutomationRunScope automation{};
  {
      // Help flags never start the native host.
      std::vector<gui_forms::automation::HelpWindow> named{};
      named.push_back(gui_forms::automation::HelpWindow{window.get(), "main"});
      automation.answer_help_before_host(named);
  }
#endif
  // The window joins the automation once the host is ready
  // (gui_forms::detail::DirectRunWindow); nothing happens without one.
  gui_forms::detail::DirectRunWindow direct_window{};
  gui_forms::detail::adopt_opening_title(*window, options.title);
  options.host_ready = direct_window.wrap(*window, "main", std::move(options.host_ready));
  std::vector<LinuxApplicationWindow> windows;
  LinuxApplicationWindow entry;
  entry.stable_id = "main";
  entry.model = std::move(window);
  entry.options = std::move(options);
  windows.push_back(std::move(entry));
  return run_linux_application(std::move(windows));
}
} // namespace gui_forms::host

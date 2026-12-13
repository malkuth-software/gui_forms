// The Wayland host's plain-value rules (wayland_rules.hpp).
#include "wayland_rules.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <string_view>

namespace gui_forms::host::wayland_detail {
namespace {

// A protocol coordinate from a logical value: rounded to the nearest, NaN
// as 0, held within +-2^30 so later sums and differences stay in int32.
[[nodiscard]] std::int32_t rounded_int32(double value) noexcept {
  if (std::isnan(value)) {
        return 0;
    }
    const double rounded = std::round(value);
  const double bound = 1073741824.0;
  const double held = std::clamp(rounded, -bound, bound);
  const std::int32_t result = static_cast<std::int32_t>(held);
  return result;
}

// One wheel event of a report.
[[nodiscard]] PointerEvent wheel_event(Point position, Point delta, WheelDeltaUnit unit, WheelPhase phase,
                                       Modifier modifiers, std::uint64_t timestamp_nanoseconds) noexcept {
  PointerEvent event{};
  event.action = PointerAction::wheel;
  event.position = position;
  event.wheel_delta = delta;
  event.modifiers = modifiers;
  event.pointer_id = 1U;
  event.wheel_unit = unit;
  event.wheel_phase = phase;
  event.timestamp_nanoseconds = timestamp_nanoseconds;
  return event;
}

void append_event(WaylandWheelReport &report, const PointerEvent &event) noexcept {
  if (report.count >= report.events.size()) {
        return;
    }
    report.events[report.count] = event;
  report.count = report.count + 1U;
}

// libinput's wheel reports 15 degrees a detent, the value a compositor
// without value120 sends for one.
constexpr double wheel_value_per_detent = 15.0;

// The axis index of each delta component: wl_pointer.axis 0 is vertical,
// 1 horizontal.
constexpr std::size_t vertical_axis = 0U;
constexpr std::size_t horizontal_axis = 1U;

// One axis of a detented frame in lines (GUI.Forms' sign: up and left
// positive): value120's 120ths where sent, else the value in detents;
// `turned` is set when the axis has either.
[[nodiscard]] double detent_lines(const WaylandAxisFrame &frame, std::size_t axis, bool &turned) noexcept {
  if (frame.value120[axis].has_value()) {
    turned = true;
    const double lines = -static_cast<double>(*frame.value120[axis]) / 120.0;
    return lines;
  }
  if (frame.value[axis].has_value() && std::isfinite(*frame.value[axis])) {
    turned = true;
    const double lines = -*frame.value[axis] / wheel_value_per_detent;
    return lines;
  }
  return 0.0;
}

// One axis of a precise frame in logical pixels (GUI.Forms' sign), with
// the axis's bit set in `moving` when it moved.
[[nodiscard]] double precise_pixels(const WaylandAxisFrame &frame, std::size_t axis, std::uint8_t &moving) noexcept {
  if (!frame.value[axis].has_value() || !std::isfinite(*frame.value[axis])) {
        return 0.0;
    }
    const double value = *frame.value[axis];
  if (value != 0.0) {
        moving = static_cast<std::uint8_t>(moving | (1U << axis));
    }
    return -value;
}

// The evdev key codes 0 to 127 (linux/input-event-codes.h) as USB HID
// usages (HID Usage Tables, Keyboard/Keypad page); 0 where a code has
// none. Index: the evdev code.
constexpr std::array<std::uint8_t, 128> evdev_hid_usages{
    0x00, 0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, // 0 reserved, 1 Esc, 2-7 digits 1-6
    0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A, 0x2B, // 8-10 digits 7-9, 11 digit 0, minus, equal, backspace, tab
    0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, // 16 Q W E R T Y U I
    0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0, 0x04, 0x16, // 24 O P [ ] Enter LeftCtrl A S
    0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, // 32 D F G H J K L ;
    0x34, 0x35, 0xE1, 0x31, 0x1D, 0x1B, 0x06, 0x19, // 40 ' ` LeftShift \ Z X C V
    0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, // 48 B N M , . / RightShift KP*
    0xE2, 0x2C, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, // 56 LeftAlt Space CapsLock F1-F5
    0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, // 64 F6-F10 NumLock ScrollLock KP7
    0x60, 0x61, 0x56, 0x5C, 0x5D, 0x5E, 0x57, 0x59, // 72 KP8 KP9 KP- KP4 KP5 KP6 KP+ KP1
    0x5A, 0x5B, 0x62, 0x63, 0x00, 0x00, 0x64, 0x44, // 80 KP2 KP3 KP0 KP. - Zenkaku 102nd F11
    0x45, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, // 88 F12, 89-95 international keys
    0x58, 0xE4, 0x54, 0x46, 0xE6, 0x00, 0x4A, 0x52, // 96 KPEnter RightCtrl KP/ SysRq RightAlt LineFeed Home Up
    0x4B, 0x50, 0x4F, 0x4D, 0x51, 0x4E, 0x49, 0x4C, // 104 PageUp Left Right End Down PageDown Insert Delete
    0x00, 0x7F, 0x81, 0x80, 0x66, 0x67, 0x00, 0x48, // 112 Macro Mute VolumeDown VolumeUp Power KP= KP+- Pause
    0x00, 0x00, 0x00, 0x00, 0x00, 0xE3, 0xE7, 0x65, // 120 Scale KP, Hangeul Hanja Yen LeftMeta RightMeta Compose
};

// KEY_MENU, which some keyboards send for the context-menu key in place of
// KEY_COMPOSE.
constexpr std::uint32_t evdev_key_menu = 139U;

} // namespace

LinuxHostChoice linux_host_choice(const char *wayland_display, const char *forced_host) noexcept {
  if (forced_host != nullptr) {
    const std::string_view forced(forced_host);
    if (forced == "x11") {
            return LinuxHostChoice::x11;
        }
        if (forced == "wayland") {
            return LinuxHostChoice::wayland;
        }
    }
  const bool session = wayland_display != nullptr && wayland_display[0] != '\0';
  const LinuxHostChoice choice = session ? LinuxHostChoice::wayland : LinuxHostChoice::x11;
  return choice;
}

WaylandWheelReport wayland_wheel_from_frame(WaylandScrollState &state, const WaylandAxisFrame &frame,
                                            Point position, Modifier modifiers,
                                            std::uint64_t timestamp_nanoseconds) noexcept {
  WaylandWheelReport report{};
  const bool any_value120 = frame.value120[vertical_axis].has_value() || frame.value120[horizontal_axis].has_value();
  const bool detented = frame.source == WaylandAxisSource::wheel || frame.source == WaylandAxisSource::wheel_tilt ||
                        (frame.source == WaylandAxisSource::unknown && any_value120);
  const bool phased = frame.source == WaylandAxisSource::finger || frame.source == WaylandAxisSource::continuous;
  // A detented wheel turned while a precise scroll is under way ends that
  // scroll first: its latching must not carry the wheel's lines.
  if (!phased && state.began) {
    append_event(report, wheel_event(position, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
                                     timestamp_nanoseconds));
    state = WaylandScrollState{};
  }
  if (detented) {
    bool turned = false;
    const Point lines{detent_lines(frame, horizontal_axis, turned), detent_lines(frame, vertical_axis, turned)};
    if (turned) {
            append_event(report, wheel_event(position, lines, WheelDeltaUnit::lines, WheelPhase::none, modifiers,
                                       timestamp_nanoseconds));
        }
        return report;
  }
  std::uint8_t moving{};
  const Point pixels{precise_pixels(frame, horizontal_axis, moving), precise_pixels(frame, vertical_axis, moving)};
  if (!phased) {
    // A source the compositor did not name: a precise wheel without phases.
    if (moving != 0U) {
            append_event(report, wheel_event(position, pixels, WheelDeltaUnit::pixels, WheelPhase::none, modifiers,
                                       timestamp_nanoseconds));
        }
        return report;
  }
  if (moving != 0U) {
    const WheelPhase phase = state.began ? WheelPhase::changed : WheelPhase::began;
    append_event(report, wheel_event(position, pixels, WheelDeltaUnit::pixels, phase, modifiers,
                                     timestamp_nanoseconds));
    state.began = true;
    state.active_axes = static_cast<std::uint8_t>(state.active_axes | moving);
  }
  bool stop_seen = false;
  for (std::size_t axis = 0U; axis < frame.stopped.size(); ++axis) {
    if (!frame.stopped[axis]) {
            continue;
        }
        stop_seen = true;
    state.active_axes = static_cast<std::uint8_t>(state.active_axes & ~(1U << axis));
  }
  if (stop_seen && state.began && state.active_axes == 0U) {
    append_event(report, wheel_event(position, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
                                     timestamp_nanoseconds));
    state = WaylandScrollState{};
  }
  return report;
}

GestureEvent wayland_swipe_event(WaylandGestureStage stage, bool cancelled, Point position, Point delta,
                                 Modifier modifiers, std::uint64_t timestamp_nanoseconds) noexcept {
  GestureEvent event{};
  event.kind = GestureKind::swipe;
  switch (stage) {
  case WaylandGestureStage::begin:
    event.gesture_phase = GesturePhase::began;
    break;
  case WaylandGestureStage::update:
    event.gesture_phase = GesturePhase::changed;
    break;
  case WaylandGestureStage::end:
    event.gesture_phase = cancelled ? GesturePhase::cancelled : GesturePhase::ended;
    break;
  default:
    // An unknown stage changes nothing: a changed event with no travel.
    event.gesture_phase = GesturePhase::changed;
    break;
  }
  const bool travels = stage == WaylandGestureStage::update;
  const double x = travels && std::isfinite(delta.x) ? delta.x : 0.0;
  const double y = travels && std::isfinite(delta.y) ? delta.y : 0.0;
  event.position = Point{std::isfinite(position.x) ? position.x : 0.0, std::isfinite(position.y) ? position.y : 0.0};
  event.translation = Point{x, y};
  event.modifiers = modifiers;
  event.timestamp_nanoseconds = timestamp_nanoseconds;
  return event;
}

WaylandConfigureOutcome wayland_apply_configure(WaylandToplevelState &state, const WaylandToplevelConfigure &configure,
                                                double strip_height, Size minimum, Size maximum) noexcept {
  WaylandConfigureOutcome outcome{};
  NativeWindowState next = NativeWindowState::normal;
  if (configure.fullscreen) {
        next = NativeWindowState::full_screen;
    } else if (configure.maximized) {
        next = NativeWindowState::maximized;
    } else if (configure.tiled) {
        next = NativeWindowState::snapped;
    }
    const bool strip = !configure.fullscreen && strip_height > 0.0 && std::isfinite(strip_height);
  const double strip_used = strip ? strip_height : 0.0;
  const bool floating = next == NativeWindowState::normal;
  // Where the compositor leaves a side to the client: the floating size for
  // a floating window (a restore, the first configure), else the current.
  const Size kept = floating || !state.configured ? state.floating_size : state.content;
  Size content{};
  content.width = configure.width > 0 ? static_cast<double>(configure.width) : kept.width;
  content.height = configure.height > 0 ? static_cast<double>(configure.height) - strip_used : kept.height;
  if (floating) {
    if (minimum.width > 0.0) {
            content.width = std::max(content.width, minimum.width);
        }
        if (minimum.height > 0.0) {
            content.height = std::max(content.height, minimum.height);
        }
        if (maximum.width > 0.0) {
            content.width = std::min(content.width, maximum.width);
        }
        if (maximum.height > 0.0) {
            content.height = std::min(content.height, maximum.height);
        }
    }
  content.width = std::max(1.0, content.width);
  content.height = std::max(1.0, content.height);
  // A size the compositor chose for a floating window (an interactive
  // resize, a restore it remembered) is the size it returns to.
  if (floating && configure.width > 0 && configure.height > 0) {
        state.floating_size = content;
    }
    outcome.content = content;
  outcome.state = next;
  outcome.size_changed = !state.configured || content != state.content;
  outcome.state_changed = !state.configured || next != state.state;
  outcome.activation_changed = configure.activated != state.activated;
  outcome.strip_shown = strip;
  state.content = content;
  state.state = next;
  state.activated = configure.activated;
  state.configured = true;
  return outcome;
}

WaylandPopupPlacement wayland_popup_placement(Point popup_origin, Size popup_size, Point parent_content_origin,
                                              Point content_in_geometry, Size geometry) noexcept {
  WaylandPopupPlacement placement{};
  const std::int32_t wanted_x =
      rounded_int32(popup_origin.x - parent_content_origin.x + content_in_geometry.x);
  const std::int32_t wanted_y =
      rounded_int32(popup_origin.y - parent_content_origin.y + content_in_geometry.y);
  const std::int32_t geometry_width = std::max<std::int32_t>(1, rounded_int32(geometry.width));
  const std::int32_t geometry_height = std::max<std::int32_t>(1, rounded_int32(geometry.height));
  placement.anchor_x = std::clamp<std::int32_t>(wanted_x, 0, geometry_width - 1);
  placement.anchor_y = std::clamp<std::int32_t>(wanted_y, 0, geometry_height - 1);
  placement.anchor_width = 1;
  placement.anchor_height = 1;
  placement.offset_x = wanted_x - placement.anchor_x;
  placement.offset_y = wanted_y - placement.anchor_y;
  placement.width = std::max<std::int32_t>(1, rounded_int32(popup_size.width));
  placement.height = std::max<std::int32_t>(1, rounded_int32(popup_size.height));
  return placement;
}

WaylandSurfaceScale wayland_surface_scale(std::int32_t output_scale, std::uint32_t preferred_120ths,
                                          bool viewporter) noexcept {
  WaylandSurfaceScale result{};
  std::int32_t integer = std::clamp<std::int32_t>(output_scale, 1, 8);
  if (viewporter && preferred_120ths > 0U) {
    if (preferred_120ths % 120U == 0U) {
      integer = std::clamp<std::int32_t>(static_cast<std::int32_t>(std::min<std::uint32_t>(preferred_120ths / 120U, 8U)),
                                         1, 8);
    } else {
      // Held to the core's device scales (minimum_device_scale 0.5 to
      // maximum_device_scale 8).
      const double fractional = static_cast<double>(std::clamp<std::uint32_t>(preferred_120ths, 60U, 960U)) / 120.0;
      result.scale = fractional;
      result.buffer_scale = 1;
      result.viewport = true;
      return result;
    }
  }
  result.scale = static_cast<double>(integer);
  result.buffer_scale = integer;
  result.viewport = false;
  return result;
}

DeviceExtent wayland_buffer_extent(Size logical, const WaylandSurfaceScale &scale) noexcept {
  constexpr double limit = 16384.0;
  DeviceExtent extent{};
  if (scale.viewport) {
    const double width = std::isfinite(logical.width) ? std::round(logical.width * scale.scale) : 1.0;
    const double height = std::isfinite(logical.height) ? std::round(logical.height * scale.scale) : 1.0;
    extent.width = static_cast<std::uint32_t>(std::clamp(width, 1.0, limit));
    extent.height = static_cast<std::uint32_t>(std::clamp(height, 1.0, limit));
    return extent;
  }
  // An integer buffer scale needs a buffer whose sides are multiples of it
  // (wl_surface.set_buffer_scale): whole logical units times the scale.
  const double factor = static_cast<double>(std::max<std::int32_t>(1, scale.buffer_scale));
  const double most = std::floor(limit / factor);
  const double width = std::isfinite(logical.width) ? std::clamp(std::round(logical.width), 1.0, most) : 1.0;
  const double height = std::isfinite(logical.height) ? std::clamp(std::round(logical.height), 1.0, most) : 1.0;
  extent.width = static_cast<std::uint32_t>(width * factor);
  extent.height = static_cast<std::uint32_t>(height * factor);
  return extent;
}

void wayland_note_present(std::vector<WaylandBufferOwed> &buffers, std::size_t written,
                          const std::vector<WaylandPixelRect> &presented) {
  if (written >= buffers.size()) {
        return;
    }
    for (std::size_t index = 0U; index < buffers.size(); ++index) {
    WaylandBufferOwed &owed = buffers[index];
    if (index == written) {
      owed.whole = false;
      owed.rectangles.clear();
      continue;
    }
    if (owed.whole) {
            continue;
        }
        if (owed.rectangles.size() + presented.size() > wayland_buffer_owed_limit) {
      owed.whole = true;
      owed.rectangles.clear();
      continue;
    }
    owed.rectangles.insert(owed.rectangles.end(), presented.begin(), presented.end());
  }
}

void wayland_buffer_copy_rectangles(const WaylandBufferOwed &owed, const std::vector<WaylandPixelRect> &presented,
                                    DeviceExtent extent, std::vector<WaylandPixelRect> &copy) {
  copy.clear();
  if (owed.whole) {
    copy.push_back(WaylandPixelRect{0, 0, static_cast<std::int32_t>(extent.width),
                                    static_cast<std::int32_t>(extent.height)});
    return;
  }
  copy.insert(copy.end(), owed.rectangles.begin(), owed.rectangles.end());
  copy.insert(copy.end(), presented.begin(), presented.end());
}

stxlib::Optional<DisplayTiming> wayland_presentation_timing(std::uint64_t presented_nanoseconds,
                                                            std::uint32_t refresh_nanoseconds,
                                                            std::uint64_t clock_now_nanoseconds,
                                                            FrameTime steady_now) noexcept {
  stxlib::Optional<DisplayTiming> result;
  if (refresh_nanoseconds == 0U) {
        return result;
    }
    const FrameInterval period =
      std::chrono::duration_cast<FrameInterval>(std::chrono::nanoseconds(refresh_nanoseconds));
  if (period < minimum_refresh_period || period > maximum_refresh_period) {
        return result;
    }
    const std::int64_t age = static_cast<std::int64_t>(clock_now_nanoseconds) -
                           static_cast<std::int64_t>(presented_nanoseconds);
  const FrameTime shown = steady_now - std::chrono::duration_cast<FrameInterval>(std::chrono::nanoseconds(age));
  result.set(DisplayTiming::reported(DisplayTimingSource::display, period, shown));
  return result;
}

FrameInterval wayland_mode_period(std::int32_t refresh_millihertz) noexcept {
  if (refresh_millihertz < 1000 || refresh_millihertz > 1000000) {
        return FrameInterval::zero();
    }
    const double seconds = 1000.0 / static_cast<double>(refresh_millihertz);
  const FrameInterval period = std::chrono::duration_cast<FrameInterval>(std::chrono::duration<double>(seconds));
  return period;
}

std::uint32_t wayland_physical_key(std::uint32_t evdev_code) noexcept {
  if (evdev_code == evdev_key_menu) {
        return PhysicalKey::context_menu;
    }
    if (evdev_code >= evdev_hid_usages.size()) {
        return 0U;
    }
    const std::uint32_t usage = evdev_hid_usages[evdev_code];
  return usage;
}

void wayland_key_repeat_press(WaylandKeyRepeat &repeat, std::uint32_t key, std::uint64_t now_nanoseconds) noexcept {
  if (repeat.rate <= 0) {
    repeat.armed = false;
    return;
  }
  const std::uint64_t delay = static_cast<std::uint64_t>(std::max<std::int32_t>(repeat.delay, 0)) * 1'000'000U;
  repeat.armed = true;
  repeat.key = key;
  repeat.next_nanoseconds = now_nanoseconds + delay;
}

void wayland_key_repeat_release(WaylandKeyRepeat &repeat, std::uint32_t key) noexcept {
  if (repeat.armed && repeat.key == key) {
        repeat.armed = false;
    }
}

std::uint32_t wayland_key_repeat_due(WaylandKeyRepeat &repeat, std::uint64_t now_nanoseconds) noexcept {
  if (!repeat.armed || repeat.rate <= 0 || now_nanoseconds < repeat.next_nanoseconds) {
        return 0U;
    }
    const std::uint64_t interval = 1'000'000'000U / static_cast<std::uint64_t>(repeat.rate);
  repeat.next_nanoseconds = repeat.next_nanoseconds + interval;
  if (repeat.next_nanoseconds <= now_nanoseconds) {
        repeat.next_nanoseconds = now_nanoseconds + interval;
    }
    return 1U;
}

WaylandFrameEdge wayland_frame_edge(Point point, Size size, double grip, double corner, bool resizable) noexcept {
  if (!resizable || !std::isfinite(point.x) || !std::isfinite(point.y)) {
        return WaylandFrameEdge::none;
    }
    if (point.x < 0.0 || point.y < 0.0 || point.x > size.width || point.y > size.height) {
        return WaylandFrameEdge::none;
    }
    const bool left = point.x < grip;
  const bool right = point.x >= size.width - grip;
  const bool top = point.y < grip;
  const bool bottom = point.y >= size.height - grip;
  const bool near_left = point.x < corner;
  const bool near_right = point.x >= size.width - corner;
  const bool near_top = point.y < corner;
  const bool near_bottom = point.y >= size.height - corner;
  if ((top && near_left) || (left && near_top)) {
        return WaylandFrameEdge::top_left;
    }
    if ((top && near_right) || (right && near_top)) {
        return WaylandFrameEdge::top_right;
    }
    if ((bottom && near_left) || (left && near_bottom)) {
        return WaylandFrameEdge::bottom_left;
    }
    if ((bottom && near_right) || (right && near_bottom)) {
        return WaylandFrameEdge::bottom_right;
    }
    if (top) {
        return WaylandFrameEdge::top;
    }
    if (bottom) {
        return WaylandFrameEdge::bottom;
    }
    if (left) {
        return WaylandFrameEdge::left;
    }
    if (right) {
        return WaylandFrameEdge::right;
    }
    return WaylandFrameEdge::none;
}

} // namespace gui_forms::host::wayland_detail

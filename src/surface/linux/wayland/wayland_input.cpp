// The Wayland host's input (wayland_host_internal.hpp): the seat and its
// pointer, keyboard (xkbcommon) and touch, the touchpad gestures, the
// cursor, and each window's share of them.
//
// Text: each key's text is xkbcommon's for the keymap and modifiers the
// compositor sent (dead keys and compose sequences are not applied).
// Composed text (text-input-v3, input methods) is a later step.
#include "../../../core/failure/fail_fast.hpp"
#include "wayland_host_internal.hpp"

#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace gui_forms::host::wayland_detail {
namespace {

// GUI.Forms' double-click measures where the desktop states none (the X11
// host's XSettings defaults): 400 ms and 4 logical units.
constexpr std::uint32_t double_click_milliseconds = 400U;
constexpr double double_click_distance = 4.0;
// The cursor size where XCURSOR_SIZE names none.
constexpr int default_cursor_size = 24;

[[nodiscard]] Seat &seat_of(void *data) noexcept { return *static_cast<Seat *>(data); }

[[nodiscard]] Point surface_point(wl_fixed_t x, wl_fixed_t y) noexcept {
  const Point point{wl_fixed_to_double(x), wl_fixed_to_double(y)};
  return point;
}

// The modifiers the keyboard's state holds now.
[[nodiscard]] Modifier seat_modifiers(const Seat &seat) noexcept {
  Modifier result = Modifier::none;
  if (seat.keyboard_state == nullptr) {
        return result;
    }
    if (xkb_state_mod_name_is_active(seat.keyboard_state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0) {
        result = result | Modifier::shift;
    }
    if (xkb_state_mod_name_is_active(seat.keyboard_state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0) {
        result = result | Modifier::control;
    }
    if (xkb_state_mod_name_is_active(seat.keyboard_state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0) {
        result = result | Modifier::alt;
    }
    if (xkb_state_mod_name_is_active(seat.keyboard_state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0) {
        result = result | Modifier::meta;
    }
    return result;
}

// --- Pointer ----------------------------------------------------------------

// One pointer event for the window under the pointer: its content or its
// strip.
void route_pointer(Seat &seat, PointerEvent event, std::uint32_t serial, std::uint32_t button) {
  const std::shared_ptr<NativeWindow> window = seat.pointer_window.lock();
  if (!window || (*window).closed) {
        return;
    }
    event.pointer_id = 1U;
  event.modifiers = seat_modifiers(seat);
  if (seat.pointer_part == SurfacePart::strip) {
    if ((*window).strip) {
            (*(*window).strip).pointer(event, serial);
        }
        return;
  }
  (*window).pointer_event(event, serial, button);
}

void pointer_entered(Seat &seat, std::uint32_t serial, wl_surface *surface, Point position) {
  const SurfaceTag *const tag = surface_tag(surface);
  const std::shared_ptr<NativeWindow> window = tagged_window(*seat.runtime, tag);
  seat.pointer_enter_serial = serial;
  seat.cursor_set = false;
  if (!window) {
        return;
    }
    seat.pointer_window = window;
  seat.pointer_part = (*tag).part;
  seat.pointer_position = position;
  PointerEvent event;
  event.action = PointerAction::enter;
  event.position = position;
  event.timestamp_nanoseconds = now_nanoseconds();
  route_pointer(seat, event, serial, 0U);
}
void pointer_enter(void *data, wl_pointer *, std::uint32_t serial, wl_surface *surface, wl_fixed_t x,
                   wl_fixed_t y) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pointer_enter", &pointer_entered, seat_of(data), serial, surface,
                                       surface_point(x, y));
}
void pointer_left(Seat &seat, std::uint32_t serial) {
  PointerEvent event;
  event.action = PointerAction::leave;
  event.position = seat.pointer_position;
  event.timestamp_nanoseconds = now_nanoseconds();
  route_pointer(seat, event, serial, 0U);
  seat.pointer_window.reset();
  seat.buttons_held = 0U;
}
void pointer_leave(void *data, wl_pointer *, std::uint32_t serial, wl_surface *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pointer_leave", &pointer_left, seat_of(data), serial);
}
void pointer_moved(Seat &seat, std::uint32_t time, Point position) {
  seat.pointer_position = position;
  PointerEvent event;
  event.action = PointerAction::move;
  event.position = position;
  event.timestamp_nanoseconds = (*seat.runtime).event_time_nanoseconds(time);
  route_pointer(seat, event, 0U, 0U);
}
void pointer_motion(void *data, wl_pointer *, std::uint32_t time, wl_fixed_t x, wl_fixed_t y) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pointer_motion", &pointer_moved, seat_of(data), time,
                                       surface_point(x, y));
}
void pointer_pressed(Seat &seat, std::uint32_t serial, std::uint32_t time, std::uint32_t button,
                     std::uint32_t state) {
  const bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
  PointerButton mapped = PointerButton::none;
  if (button == BTN_LEFT) {
        mapped = PointerButton::primary;
    } else if (button == BTN_RIGHT) {
        mapped = PointerButton::secondary;
    } else if (button == BTN_MIDDLE) {
        mapped = PointerButton::middle;
    }
    if (mapped == PointerButton::none) {
        return;
    }
    if (pressed) {
    seat.input_serial = serial;
    seat.press_serial = serial;
  }
  PointerEvent event;
  event.action = pressed ? PointerAction::down : PointerAction::up;
  event.button = mapped;
  event.position = seat.pointer_position;
  event.timestamp_nanoseconds = (*seat.runtime).event_time_nanoseconds(time);
  // Wayland reports no click count: it is counted from GUI.Forms'
  // double-click time and distance, per window part. A release carries
  // the count of the press it ends.
  const std::shared_ptr<NativeWindow> window = seat.pointer_window.lock();
  if (window) {
    linux_detail::LinuxClickHistory &history =
        seat.pointer_part == SurfacePart::strip && (*window).strip ? (*(*window).strip).click_history
                                                                   : (*window).click_history;
    if (pressed) {
            static_cast<void>(linux_detail::next_click_count(history, button, time, event.position,
                                                       double_click_milliseconds, double_click_distance));
        }
        event.click_count = history.count;
  }
  route_pointer(seat, event, serial, button);
}
void pointer_button(void *data, wl_pointer *, std::uint32_t serial, std::uint32_t time, std::uint32_t button,
                    std::uint32_t state) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pointer_button", &pointer_pressed, seat_of(data), serial, time,
                                       button, state);
}

// The gathered axis frame, as wheel events.
void flush_axis(Seat &seat) {
  if (!seat.axis_pending) {
        return;
    }
    seat.axis_pending = false;
  const WaylandAxisFrame frame = seat.axis_frame;
  seat.axis_frame = WaylandAxisFrame{};
  const std::shared_ptr<NativeWindow> window = seat.pointer_window.lock();
  if (!window || (*window).closed || seat.pointer_part != SurfacePart::content) {
        return;
    }
    const WaylandWheelReport report =
      wayland_wheel_from_frame(seat.scroll, frame, seat.pointer_position, seat_modifiers(seat),
                               (*seat.runtime).event_time_nanoseconds(seat.axis_time));
  for (std::size_t index = 0; index < report.count; ++index) {
        (*window).pointer_event(report.events[index], 0U, 0U);
    }
}
void pointer_frame_ended(Seat &seat) { flush_axis(seat); }
void pointer_frame(void *data, wl_pointer *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pointer_frame", &pointer_frame_ended, seat_of(data));
}
[[nodiscard]] std::size_t axis_index(std::uint32_t axis) noexcept {
  const std::size_t index = axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL ? 1U : 0U;
  return index;
}
// A seat below version 5 sends no frame: each axis event is a frame.
void axis_recorded(Seat &seat) {
  if (wl_seat_get_version(seat.seat) < 5U) {
        flush_axis(seat);
    }
}
void pointer_axis(void *data, wl_pointer *, std::uint32_t time, std::uint32_t axis, wl_fixed_t value) noexcept {
  Seat &seat = seat_of(data);
  if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        return;
    }
    seat.axis_frame.value[axis_index(axis)] = wl_fixed_to_double(value);
  seat.axis_time = time;
  seat.axis_pending = true;
  gui_forms::detail::call_failing_fast("wayland.pointer_axis", &axis_recorded, seat);
}
void pointer_axis_source(void *data, wl_pointer *, std::uint32_t source) noexcept {
  Seat &seat = seat_of(data);
  WaylandAxisSource mapped = WaylandAxisSource::unknown;
  if (source == WL_POINTER_AXIS_SOURCE_WHEEL) {
        mapped = WaylandAxisSource::wheel;
    } else if (source == WL_POINTER_AXIS_SOURCE_FINGER) {
        mapped = WaylandAxisSource::finger;
    } else if (source == WL_POINTER_AXIS_SOURCE_CONTINUOUS) {
        mapped = WaylandAxisSource::continuous;
    } else if (source == WL_POINTER_AXIS_SOURCE_WHEEL_TILT) {
        mapped = WaylandAxisSource::wheel_tilt;
    }
    seat.axis_frame.source = mapped;
  seat.axis_pending = true;
}
void pointer_axis_stop(void *data, wl_pointer *, std::uint32_t time, std::uint32_t axis) noexcept {
  Seat &seat = seat_of(data);
  if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        return;
    }
    seat.axis_frame.stopped[axis_index(axis)] = true;
  seat.axis_time = time;
  seat.axis_pending = true;
}
// Versions 5 to 7: detents, as value120's whole steps.
void pointer_axis_discrete(void *data, wl_pointer *, std::uint32_t axis, std::int32_t discrete) noexcept {
  Seat &seat = seat_of(data);
  if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL || wl_seat_get_version(seat.seat) >= 8U) {
        return;
    }
    seat.axis_frame.value120[axis_index(axis)] = discrete * 120;
  seat.axis_pending = true;
}
void pointer_axis_value120(void *data, wl_pointer *, std::uint32_t axis, std::int32_t value120) noexcept {
  Seat &seat = seat_of(data);
  if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
        return;
    }
    seat.axis_frame.value120[axis_index(axis)] = value120;
  seat.axis_pending = true;
}
#if defined(WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION)
// Version 9 (the seat is bound at 8 or below): never sent.
void pointer_axis_relative_direction(void *, wl_pointer *, std::uint32_t, std::uint32_t) noexcept {}
const wl_pointer_listener pointer_listener{pointer_enter,       pointer_leave,          pointer_motion,
                                           pointer_button,      pointer_axis,           pointer_frame,
                                           pointer_axis_source, pointer_axis_stop,      pointer_axis_discrete,
                                           pointer_axis_value120, pointer_axis_relative_direction};
#else
const wl_pointer_listener pointer_listener{pointer_enter,       pointer_leave,     pointer_motion,
                                           pointer_button,      pointer_axis,      pointer_frame,
                                           pointer_axis_source, pointer_axis_stop, pointer_axis_discrete,
                                           pointer_axis_value120};
#endif

// --- Keyboard ---------------------------------------------------------------

void keyboard_keymap(void *data, wl_keyboard *, std::uint32_t format, std::int32_t descriptor,
                     std::uint32_t size) noexcept {
  Seat &seat = seat_of(data);
  if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size == 0U) {
    ::close(descriptor);
    return;
  }
  void *const mapped = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, descriptor, 0);
  ::close(descriptor);
  if (mapped == MAP_FAILED) {
        return;
    }
    xkb_keymap *const keymap = xkb_keymap_new_from_buffer((*seat.runtime).keyboard_context,
                                                        static_cast<const char *>(mapped), size - 1U,
                                                        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
  munmap(mapped, size);
  if (keymap == nullptr) {
        return;
    }
    xkb_state *const state = xkb_state_new(keymap);
  if (state == nullptr) {
    xkb_keymap_unref(keymap);
    return;
  }
  if (seat.keyboard_state != nullptr) {
        xkb_state_unref(seat.keyboard_state);
    }
    if (seat.keymap != nullptr) {
        xkb_keymap_unref(seat.keymap);
    }
    seat.keymap = keymap;
  seat.keyboard_state = state;
}
void keyboard_enter(void *data, wl_keyboard *, std::uint32_t serial, wl_surface *surface, wl_array *) noexcept {
  Seat &seat = seat_of(data);
  seat.input_serial = serial;
  seat.keyboard_window = tagged_window(*seat.runtime, surface_tag(surface));
}
void keyboard_left(Seat &seat) {
  const std::shared_ptr<NativeWindow> window = seat.keyboard_window.lock();
  if (window) {
        (*window).key_window().pressed_keys.fill(false);
    }
    seat.keyboard_window.reset();
  seat.repeat.armed = false;
}
void keyboard_leave(void *data, wl_keyboard *, std::uint32_t, wl_surface *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.keyboard_leave", &keyboard_left, seat_of(data));
}
void key_changed(Seat &seat, std::uint32_t serial, std::uint32_t time, std::uint32_t key, std::uint32_t state) {
  const bool pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
  if (pressed) {
        seat.input_serial = serial;
    }
    if (pressed && seat.keymap != nullptr && xkb_keymap_key_repeats(seat.keymap, key + 8U) != 0) {
        wayland_key_repeat_press(seat.repeat, key, now_nanoseconds());
    } else if (pressed) {
        seat.repeat.armed = false;
    } else {
        wayland_key_repeat_release(seat.repeat, key);
    }
    seat.repeat_time = time;
  const std::shared_ptr<NativeWindow> window = seat.keyboard_window.lock();
  if (!window || (*window).closed) {
        return;
    }
    NativeWindow &target = (*window).key_window();
  if (target.closed) {
        return;
    }
    target.key_event(key, pressed, false, time);
}
void keyboard_key(void *data, wl_keyboard *, std::uint32_t serial, std::uint32_t time, std::uint32_t key,
                  std::uint32_t state) noexcept {
  gui_forms::detail::call_failing_fast("wayland.keyboard_key", &key_changed, seat_of(data), serial, time, key, state);
}
void keyboard_modifiers(void *data, wl_keyboard *, std::uint32_t, std::uint32_t depressed, std::uint32_t latched,
                        std::uint32_t locked, std::uint32_t group) noexcept {
  Seat &seat = seat_of(data);
  if (seat.keyboard_state != nullptr) {
        static_cast<void>(xkb_state_update_mask(seat.keyboard_state, depressed, latched, locked, 0, 0, group));
    }
}
void keyboard_repeat_info(void *data, wl_keyboard *, std::int32_t rate, std::int32_t delay) noexcept {
  Seat &seat = seat_of(data);
  seat.repeat.rate = rate;
  seat.repeat.delay = delay;
  if (rate <= 0) {
        seat.repeat.armed = false;
    }
}
const wl_keyboard_listener keyboard_listener{keyboard_keymap, keyboard_enter,     keyboard_leave,
                                             keyboard_key,    keyboard_modifiers, keyboard_repeat_info};

// --- Touch ------------------------------------------------------------------

[[nodiscard]] std::vector<TouchContactTarget>::iterator find_contact(Seat &seat, std::int32_t id) {
  std::vector<TouchContactTarget>::iterator found = seat.contacts.begin();
  while (found != seat.contacts.end() && (*found).id != id) {
        ++found;
    }
    return found;
}

// A contact on the strip moves or maximizes the window as the primary
// button would; the capsule takes it as a press.
void strip_touch(NativeWindow &window, PointerAction action, Point position, std::uint32_t serial,
                 std::uint32_t time) {
  if (!window.strip) {
        return;
    }
    PointerEvent event;
  event.action = action;
  event.button = action == PointerAction::move ? PointerButton::none : PointerButton::primary;
  event.position = position;
  event.pointer_id = touch_detail::touch_pointer_identity(0U, touch_detail::TouchContactKind::touch);
  event.timestamp_nanoseconds = window.runtime.event_time_nanoseconds(time);
  if (action == PointerAction::down) {
        static_cast<void>(linux_detail::next_click_count((*window.strip).click_history, BTN_LEFT, time, position,
                                                     double_click_milliseconds, double_click_distance * 2.0));
    }
    event.click_count = (*window.strip).click_history.count;
  (*window.strip).pointer(event, serial);
}

void touch_began(Seat &seat, std::uint32_t serial, std::uint32_t time, wl_surface *surface, std::int32_t id,
                 Point position) {
  seat.input_serial = serial;
  const SurfaceTag *const tag = surface_tag(surface);
  const std::shared_ptr<NativeWindow> window = tagged_window(*seat.runtime, tag);
  if (!window) {
        return;
    }
    const std::vector<TouchContactTarget>::iterator existing = find_contact(seat, id);
  if (existing != seat.contacts.end()) {
        seat.contacts.erase(existing);
    }
    seat.contacts.push_back(TouchContactTarget{id, window, (*tag).part, position});
  if ((*tag).part == SurfacePart::strip) {
    strip_touch(*window, PointerAction::down, position, serial, time);
    return;
  }
  (*window).touch_event(touch_detail::TouchSampleAction::down, static_cast<std::uint32_t>(id), position, time,
                        serial);
}
void touch_down(void *data, wl_touch *, std::uint32_t serial, std::uint32_t time, wl_surface *surface,
                std::int32_t id, wl_fixed_t x, wl_fixed_t y) noexcept {
  gui_forms::detail::call_failing_fast("wayland.touch_down", &touch_began, seat_of(data), serial, time, surface, id,
                                       surface_point(x, y));
}
void touch_ended(Seat &seat, std::uint32_t serial, std::uint32_t time, std::int32_t id) {
  const std::vector<TouchContactTarget>::iterator found = find_contact(seat, id);
  if (found == seat.contacts.end()) {
        return;
    }
    const TouchContactTarget contact = *found;
  seat.contacts.erase(found);
  const std::shared_ptr<NativeWindow> window = contact.window.lock();
  if (!window || (*window).closed) {
        return;
    }
    if (contact.part == SurfacePart::strip) {
    strip_touch(*window, PointerAction::up, contact.position, serial, time);
    return;
  }
  (*window).touch_event(touch_detail::TouchSampleAction::up, static_cast<std::uint32_t>(id), contact.position, time,
                        serial);
}
void touch_up(void *data, wl_touch *, std::uint32_t serial, std::uint32_t time, std::int32_t id) noexcept {
  gui_forms::detail::call_failing_fast("wayland.touch_up", &touch_ended, seat_of(data), serial, time, id);
}
void touch_moved(Seat &seat, std::uint32_t time, std::int32_t id, Point position) {
  const std::vector<TouchContactTarget>::iterator found = find_contact(seat, id);
  if (found == seat.contacts.end()) {
        return;
    }
    (*found).position = position;
  const TouchContactTarget contact = *found;
  const std::shared_ptr<NativeWindow> window = contact.window.lock();
  if (!window || (*window).closed) {
        return;
    }
    if (contact.part == SurfacePart::strip) {
    strip_touch(*window, PointerAction::move, position, 0U, time);
    return;
  }
  (*window).touch_event(touch_detail::TouchSampleAction::update, static_cast<std::uint32_t>(id), position, time, 0U);
}
void touch_motion(void *data, wl_touch *, std::uint32_t time, std::int32_t id, wl_fixed_t x, wl_fixed_t y) noexcept {
  gui_forms::detail::call_failing_fast("wayland.touch_motion", &touch_moved, seat_of(data), time, id,
                                       surface_point(x, y));
}
void touch_frame(void *, wl_touch *) noexcept {}
// The compositor took the contacts (a system gesture): each pending one
// sends nothing more.
void touch_cancelled(Seat &seat) {
  const std::vector<TouchContactTarget> contacts = seat.contacts;
  seat.contacts.clear();
  for (std::size_t index = 0; index < contacts.size(); ++index) {
    const std::shared_ptr<NativeWindow> window = contacts[index].window.lock();
    if (!window || (*window).closed || contacts[index].part != SurfacePart::content) {
            continue;
        }
        (*window).touch_event(touch_detail::TouchSampleAction::capture_lost,
                          static_cast<std::uint32_t>(contacts[index].id), contacts[index].position,
                          (*seat.runtime).last_event_time, 0U);
  }
}
void touch_cancel(void *data, wl_touch *) noexcept {
  gui_forms::detail::call_failing_fast("wayland.touch_cancel", &touch_cancelled, seat_of(data));
}
void touch_shape(void *, wl_touch *, std::int32_t, wl_fixed_t, wl_fixed_t) noexcept {}
void touch_orientation(void *, wl_touch *, std::int32_t, wl_fixed_t) noexcept {}
const wl_touch_listener touch_listener{touch_down,   touch_up,    touch_motion,     touch_frame,
                                       touch_cancel, touch_shape, touch_orientation};

// --- Touchpad gestures --------------------------------------------------------

void gesture_to(Seat &seat, GestureEvent gesture) {
  const std::shared_ptr<NativeWindow> window = seat.gesture_window.lock();
  if (!window || (*window).closed) {
        return;
    }
    (*window).gesture_event(std::move(gesture));
}
void swipe_began(Seat &seat, std::uint32_t time, wl_surface *surface) {
  const SurfaceTag *const tag = surface_tag(surface);
  const std::shared_ptr<NativeWindow> window = tagged_window(*seat.runtime, tag);
  if (!window || (*tag).part != SurfacePart::content) {
    seat.gesture_window.reset();
    return;
  }
  seat.gesture_window = window;
  gesture_to(seat, wayland_swipe_event(WaylandGestureStage::begin, false, seat.pointer_position, Point{},
                                       seat_modifiers(seat), (*seat.runtime).event_time_nanoseconds(time)));
}
void swipe_begin(void *data, zwp_pointer_gesture_swipe_v1 *, std::uint32_t, std::uint32_t time, wl_surface *surface,
                 std::uint32_t) noexcept {
  gui_forms::detail::call_failing_fast("wayland.swipe_begin", &swipe_began, seat_of(data), time, surface);
}
void swipe_moved(Seat &seat, std::uint32_t time, Point delta) {
  gesture_to(seat, wayland_swipe_event(WaylandGestureStage::update, false, seat.pointer_position, delta,
                                       seat_modifiers(seat), (*seat.runtime).event_time_nanoseconds(time)));
}
void swipe_update(void *data, zwp_pointer_gesture_swipe_v1 *, std::uint32_t time, wl_fixed_t dx,
                  wl_fixed_t dy) noexcept {
  gui_forms::detail::call_failing_fast("wayland.swipe_update", &swipe_moved, seat_of(data), time,
                                       surface_point(dx, dy));
}
void swipe_ended(Seat &seat, std::uint32_t time, std::int32_t cancelled) {
  gesture_to(seat, wayland_swipe_event(WaylandGestureStage::end, cancelled != 0, seat.pointer_position, Point{},
                                       seat_modifiers(seat), (*seat.runtime).event_time_nanoseconds(time)));
  seat.gesture_window.reset();
}
void swipe_end(void *data, zwp_pointer_gesture_swipe_v1 *, std::uint32_t, std::uint32_t time,
               std::int32_t cancelled) noexcept {
  gui_forms::detail::call_failing_fast("wayland.swipe_end", &swipe_ended, seat_of(data), time, cancelled);
}
const zwp_pointer_gesture_swipe_v1_listener swipe_listener{swipe_begin, swipe_update, swipe_end};

void pinch_began(Seat &seat, std::uint32_t time, wl_surface *surface) {
  const SurfaceTag *const tag = surface_tag(surface);
  const std::shared_ptr<NativeWindow> window = tagged_window(*seat.runtime, tag);
  if (!window || (*tag).part != SurfacePart::content) {
    seat.gesture_window.reset();
    return;
  }
  seat.gesture_window = window;
  seat.pinch_state = linux_detail::LinuxPinchState{};
  gesture_to(seat, linux_detail::next_pinch_event(seat.pinch_state, linux_detail::LinuxPinchStage::begin, false,
                                                  seat.pointer_position, 1.0, 0.0, Point{}, seat_modifiers(seat),
                                                  (*seat.runtime).event_time_nanoseconds(time)));
}
void pinch_begin(void *data, zwp_pointer_gesture_pinch_v1 *, std::uint32_t, std::uint32_t time, wl_surface *surface,
                 std::uint32_t) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pinch_begin", &pinch_began, seat_of(data), time, surface);
}
// The protocol's scale is relative to the gesture's start and its rotation
// is the turn since the previous event, clockwise: libinput's, as XI 2.4's.
void pinch_moved(Seat &seat, std::uint32_t time, Point delta, double scale, double rotation) {
  gesture_to(seat, linux_detail::next_pinch_event(seat.pinch_state, linux_detail::LinuxPinchStage::update, false,
                                                  seat.pointer_position, scale, rotation, delta, seat_modifiers(seat),
                                                  (*seat.runtime).event_time_nanoseconds(time)));
}
void pinch_update(void *data, zwp_pointer_gesture_pinch_v1 *, std::uint32_t time, wl_fixed_t dx, wl_fixed_t dy,
                  wl_fixed_t scale, wl_fixed_t rotation) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pinch_update", &pinch_moved, seat_of(data), time,
                                       surface_point(dx, dy), wl_fixed_to_double(scale),
                                       wl_fixed_to_double(rotation));
}
void pinch_ended(Seat &seat, std::uint32_t time, std::int32_t cancelled) {
  gesture_to(seat, linux_detail::next_pinch_event(seat.pinch_state, linux_detail::LinuxPinchStage::end,
                                                  cancelled != 0, seat.pointer_position, seat.pinch_state.scale, 0.0,
                                                  Point{}, seat_modifiers(seat),
                                                  (*seat.runtime).event_time_nanoseconds(time)));
  seat.gesture_window.reset();
}
void pinch_end(void *data, zwp_pointer_gesture_pinch_v1 *, std::uint32_t, std::uint32_t time,
               std::int32_t cancelled) noexcept {
  gui_forms::detail::call_failing_fast("wayland.pinch_end", &pinch_ended, seat_of(data), time, cancelled);
}
const zwp_pointer_gesture_pinch_v1_listener pinch_listener{pinch_begin, pinch_update, pinch_end};

// The touchpad hold (version 3) has no portable gesture kind: it is bound
// so the compositor knows the client follows gestures, and dropped.
void hold_begin(void *, zwp_pointer_gesture_hold_v1 *, std::uint32_t, std::uint32_t, wl_surface *,
                std::uint32_t) noexcept {}
void hold_end(void *, zwp_pointer_gesture_hold_v1 *, std::uint32_t, std::uint32_t, std::int32_t) noexcept {}
const zwp_pointer_gesture_hold_v1_listener hold_listener{hold_begin, hold_end};

// --- The seat ---------------------------------------------------------------

void release_pointer(Seat &seat) noexcept {
  if (seat.swipe != nullptr) {
        zwp_pointer_gesture_swipe_v1_destroy(seat.swipe);
    }
    if (seat.pinch != nullptr) {
        zwp_pointer_gesture_pinch_v1_destroy(seat.pinch);
    }
    if (seat.hold != nullptr) {
        zwp_pointer_gesture_hold_v1_destroy(seat.hold);
    }
    if (seat.cursor_shape != nullptr) {
        wp_cursor_shape_device_v1_destroy(seat.cursor_shape);
    }
    if (seat.pointer != nullptr) {
    if (wl_pointer_get_version(seat.pointer) >= WL_POINTER_RELEASE_SINCE_VERSION) {
            wl_pointer_release(seat.pointer);
        } else {
            wl_pointer_destroy(seat.pointer);
        }
    }
  seat.swipe = nullptr;
  seat.pinch = nullptr;
  seat.hold = nullptr;
  seat.cursor_shape = nullptr;
  seat.pointer = nullptr;
  seat.pointer_window.reset();
}
void release_keyboard(Seat &seat) noexcept {
  if (seat.keyboard != nullptr) {
    if (wl_keyboard_get_version(seat.keyboard) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
            wl_keyboard_release(seat.keyboard);
        } else {
            wl_keyboard_destroy(seat.keyboard);
        }
    }
  seat.keyboard = nullptr;
  seat.keyboard_window.reset();
  seat.repeat.armed = false;
}
void release_touch(Seat &seat) noexcept {
  if (seat.touch != nullptr) {
    if (wl_touch_get_version(seat.touch) >= WL_TOUCH_RELEASE_SINCE_VERSION) {
            wl_touch_release(seat.touch);
        } else {
            wl_touch_destroy(seat.touch);
        }
    }
  seat.touch = nullptr;
  seat.contacts.clear();
}

void seat_capabilities(void *data, wl_seat *, std::uint32_t capabilities) noexcept {
  Seat &seat = seat_of(data);
  Runtime &runtime = *seat.runtime;
  const bool pointer = (capabilities & WL_SEAT_CAPABILITY_POINTER) != 0U;
  const bool keyboard = (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0U;
  const bool touch = (capabilities & WL_SEAT_CAPABILITY_TOUCH) != 0U;
  if (pointer && seat.pointer == nullptr) {
    seat.pointer = wl_seat_get_pointer(seat.seat);
    wl_pointer_add_listener(seat.pointer, &pointer_listener, &seat);
    if (runtime.cursor_shapes != nullptr) {
            seat.cursor_shape = wp_cursor_shape_manager_v1_get_pointer(runtime.cursor_shapes, seat.pointer);
        }
        if (runtime.gestures != nullptr) {
      seat.swipe = zwp_pointer_gestures_v1_get_swipe_gesture(runtime.gestures, seat.pointer);
      zwp_pointer_gesture_swipe_v1_add_listener(seat.swipe, &swipe_listener, &seat);
      seat.pinch = zwp_pointer_gestures_v1_get_pinch_gesture(runtime.gestures, seat.pointer);
      zwp_pointer_gesture_pinch_v1_add_listener(seat.pinch, &pinch_listener, &seat);
      if (runtime.gestures_version >= ZWP_POINTER_GESTURES_V1_GET_HOLD_GESTURE_SINCE_VERSION) {
        seat.hold = zwp_pointer_gestures_v1_get_hold_gesture(runtime.gestures, seat.pointer);
        zwp_pointer_gesture_hold_v1_add_listener(seat.hold, &hold_listener, &seat);
      }
    }
  } else if (!pointer && seat.pointer != nullptr) {
    release_pointer(seat);
  }
  if (keyboard && seat.keyboard == nullptr) {
    seat.keyboard = wl_seat_get_keyboard(seat.seat);
    wl_keyboard_add_listener(seat.keyboard, &keyboard_listener, &seat);
  } else if (!keyboard && seat.keyboard != nullptr) {
    release_keyboard(seat);
  }
  if (touch && seat.touch == nullptr) {
    seat.touch = wl_seat_get_touch(seat.seat);
    wl_touch_add_listener(seat.touch, &touch_listener, &seat);
  } else if (!touch && seat.touch != nullptr) {
    release_touch(seat);
  }
}
void seat_name(void *, wl_seat *, const char *) noexcept {}
const wl_seat_listener seat_listener{seat_capabilities, seat_name};

// The cursor theme's names for a cursor, the freedesktop name first and
// the X core name after it (themes carry one or both).
struct CursorNames final {
  const char *first;
  const char *second;
};
[[nodiscard]] CursorNames cursor_names(CursorKind cursor) noexcept {
  switch (cursor) {
  case CursorKind::text:
    return {"text", "xterm"};
  case CursorKind::hand:
    return {"pointer", "hand2"};
  case CursorKind::crosshair:
    return {"crosshair", "cross"};
  case CursorKind::resize_horizontal:
    return {"ew-resize", "sb_h_double_arrow"};
  case CursorKind::resize_vertical:
    return {"ns-resize", "sb_v_double_arrow"};
  case CursorKind::wait:
    return {"wait", "watch"};
  case CursorKind::forbidden:
    return {"not-allowed", "crossed_circle"};
  case CursorKind::resize_diagonal_down:
    return {"nwse-resize", "bottom_right_corner"};
  case CursorKind::resize_diagonal_up:
    return {"nesw-resize", "bottom_left_corner"};
  case CursorKind::help:
    return {"help", "question_arrow"};
  case CursorKind::arrow:
    break;
  }
  return {"default", "left_ptr"};
}
[[nodiscard]] std::uint32_t cursor_shape(CursorKind cursor) noexcept {
  switch (cursor) {
  case CursorKind::text:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
  case CursorKind::hand:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
  case CursorKind::crosshair:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR;
  case CursorKind::resize_horizontal:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
  case CursorKind::resize_vertical:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
  case CursorKind::wait:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT;
  case CursorKind::forbidden:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED;
  case CursorKind::resize_diagonal_down:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
  case CursorKind::resize_diagonal_up:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
  case CursorKind::help:
    return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_HELP;
  case CursorKind::arrow:
    break;
  }
  return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
}

} // namespace

SurfaceTag *surface_tag(wl_surface *surface) noexcept {
  if (surface == nullptr) {
        return nullptr;
    }
    // Only the run's own surfaces carry its listener; the cursor's has none.
  if (wl_proxy_get_listener(reinterpret_cast<wl_proxy *>(surface)) == nullptr) {
        return nullptr;
    }
    SurfaceTag *const tag = static_cast<SurfaceTag *>(wl_surface_get_user_data(surface));
  return tag;
}

std::shared_ptr<NativeWindow> tagged_window(Runtime &runtime, const SurfaceTag *tag) {
  if (tag == nullptr || (*tag).window == nullptr) {
        return {};
    }
    for (std::size_t index = 0; index < runtime.windows.size(); ++index) {
    if (runtime.windows[index].get() == (*tag).window && !(*runtime.windows[index]).closed) {
            return runtime.windows[index];
        }
    }
  return {};
}

void bind_seat(Runtime &runtime, wl_seat *bound, std::uint32_t name) {
  runtime.seat = std::make_unique<Seat>();
  Seat &seat = *runtime.seat;
  seat.runtime = &runtime;
  seat.seat = bound;
  seat.name = name;
  wl_seat_add_listener(bound, &seat_listener, &seat);
}

void release_seat(Seat &seat) noexcept {
  release_pointer(seat);
  release_keyboard(seat);
  release_touch(seat);
  if (seat.keyboard_state != nullptr) {
        xkb_state_unref(seat.keyboard_state);
    }
    if (seat.keymap != nullptr) {
        xkb_keymap_unref(seat.keymap);
    }
    seat.keyboard_state = nullptr;
  seat.keymap = nullptr;
  if (seat.seat != nullptr) {
    if (wl_seat_get_version(seat.seat) >= WL_SEAT_RELEASE_SINCE_VERSION) {
            wl_seat_release(seat.seat);
        } else {
            wl_seat_destroy(seat.seat);
        }
    }
  seat.seat = nullptr;
}

HostServiceStatus Runtime::set_cursor(NativeWindow &window, CursorKind cursor) {
  if (!seat || (*seat).pointer == nullptr) {
        return {};
    }
    Seat &held = *seat;
  // Wayland sets the cursor for the surface the pointer is over, with its
  // enter's serial: a window the pointer is not over keeps its wish for
  // the next enter.
  const std::shared_ptr<NativeWindow> over = held.pointer_window.lock();
  if (over.get() != &window) {
        return {};
    }
    if (held.cursor_set && held.cursor == cursor) {
        return {};
    }
    if (held.cursor_shape != nullptr) {
    wp_cursor_shape_device_v1_set_shape(held.cursor_shape, held.pointer_enter_serial, cursor_shape(cursor));
    held.cursor = cursor;
    held.cursor_set = true;
    return {};
  }
  // The cursor theme at the window's whole scale.
  const std::int32_t theme_scale = std::max<std::int32_t>(1, static_cast<std::int32_t>(std::ceil(window.scale())));
  if (cursor_theme == nullptr || cursor_theme_scale != theme_scale) {
    if (cursor_theme != nullptr) {
            wl_cursor_theme_destroy(cursor_theme);
        }
        cursor_theme = nullptr;
    int size = default_cursor_size;
    const char *const named_size = std::getenv("XCURSOR_SIZE");
    if (named_size != nullptr) {
      const long parsed = std::strtol(named_size, nullptr, 10);
      if (parsed > 0 && parsed <= 256) {
                size = static_cast<int>(parsed);
            }
        }
    cursor_theme = wl_cursor_theme_load(std::getenv("XCURSOR_THEME"), size * theme_scale, shm);
    cursor_theme_scale = theme_scale;
  }
  if (cursor_theme == nullptr) {
        return {HostServiceError::backend_failure};
    }
    const CursorNames names = cursor_names(cursor);
  wl_cursor *found = wl_cursor_theme_get_cursor(cursor_theme, names.first);
  if (found == nullptr) {
        found = wl_cursor_theme_get_cursor(cursor_theme, names.second);
    }
    if (found == nullptr) {
        found = wl_cursor_theme_get_cursor(cursor_theme, "left_ptr");
    }
    if (found == nullptr || (*found).image_count == 0U) {
        return {HostServiceError::unsupported};
    }
    wl_cursor_image *const image = (*found).images[0];
  wl_buffer *const buffer = wl_cursor_image_get_buffer(image);
  if (buffer == nullptr) {
        return {HostServiceError::backend_failure};
    }
    if (cursor_surface == nullptr) {
        cursor_surface = wl_compositor_create_surface(compositor);
    }
    if (cursor_surface == nullptr) {
        return {HostServiceError::backend_failure};
    }
    wl_pointer_set_cursor(held.pointer, held.pointer_enter_serial, cursor_surface,
                        static_cast<std::int32_t>((*image).hotspot_x) / theme_scale,
                        static_cast<std::int32_t>((*image).hotspot_y) / theme_scale);
  wl_surface_set_buffer_scale(cursor_surface, theme_scale);
  wl_surface_attach(cursor_surface, buffer, 0, 0);
  wl_surface_damage_buffer(cursor_surface, 0, 0, static_cast<std::int32_t>((*image).width),
                           static_cast<std::int32_t>((*image).height));
  wl_surface_commit(cursor_surface);
  held.cursor = cursor;
  held.cursor_set = true;
  return {};
}

int Runtime::service_key_repeat(std::uint64_t now) {
  if (!seat || !(*seat).repeat.armed) {
        return -1;
    }
    Seat &held = *seat;
  if (wayland_key_repeat_due(held.repeat, now) > 0U) {
    const std::shared_ptr<NativeWindow> window = held.keyboard_window.lock();
    if (window && !(*window).closed) {
      NativeWindow &target = (*window).key_window();
      if (!target.closed) {
                target.key_event(held.repeat.key, true, true, held.repeat_time);
            }
        }
  }
  if (!held.repeat.armed) {
        return -1;
    }
    const std::uint64_t current = now_nanoseconds();
  if (held.repeat.next_nanoseconds <= current) {
        return 0;
    }
    const std::uint64_t milliseconds = (held.repeat.next_nanoseconds - current + 999'999U) / 1'000'000U;
  return static_cast<int>(std::min<std::uint64_t>(milliseconds, static_cast<std::uint64_t>(
                                                                    std::numeric_limits<int>::max())));
}

// --- The window's share -------------------------------------------------------

void NativeWindow::pointer_event(PointerEvent pointer, std::uint32_t, std::uint32_t) {
  if (closed || modal) {
        return;
    }
    static_cast<void>(dispatch(pointer));
  if (closed) {
        return;
    }
    // The desktop convention for a context menu is the right button's
  // press, reported after the press itself.
  if (pointer.action == PointerAction::down && pointer.button == PointerButton::secondary) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, pointer.position}));
    }
    if (closed || pointer.action == PointerAction::leave || pointer.action == PointerAction::wheel) {
        return;
    }
    update_cursor(pointer.position);
}

void NativeWindow::update_cursor(Point position) {
  if (!services) {
        return;
    }
    CursorImagesPtr model_images{};
  CursorKind model_fallback = CursorKind::arrow;
  if ((*entry.model).model_cursor(model_images, model_fallback)) {
    static_cast<void>((*services).set_custom_cursor(model_images, scale(), model_fallback));
    return;
  }
  const Control::Ptr captured = (*entry.model).captured_control();
  const Control::Ptr target = captured ? captured : (*entry.model).hit_test(position);
  static_cast<void>((*services).set_custom_cursor(target ? (*target).effective_cursor_images() : CursorImagesPtr{},
                                                  scale(), target ? (*target).effective_cursor() : CursorKind::arrow));
}

void NativeWindow::key_event(std::uint32_t key, bool pressed, bool repeat, std::uint32_t time) {
  if (closed) {
        return;
    }
    const Seat *const seat = runtime.seat.get();
  KeyEvent event;
  event.action = pressed ? KeyAction::down : KeyAction::up;
  event.physical_key = wayland_physical_key(key);
  // The xkbcommon keycode, as the X11 host's keycode.
  event.scan_code = key + 8U;
  event.repeat = repeat;
  if (key < pressed_keys.size()) {
    event.repeat = repeat || (pressed && pressed_keys[key]);
    pressed_keys[key] = pressed;
  }
  event.modifiers = seat != nullptr ? seat_modifiers(*seat) : Modifier::none;
  static_cast<void>(time);
  if (modal) {
        return;
    }
    const HostDispatchResult result = dispatch(event);
  if (closed) {
        return;
    }
    // The Menu key and Shift+F10 the window left unhandled ask for a
  // context menu (Wayland has no such event).
  if (pressed && !result.handled && !event.repeat &&
      linux_detail::requests_keyboard_context(event.physical_key, event.modifiers)) {
    static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::keyboard, Point{}}));
    return;
  }
  const bool commanding = (event.modifiers & (Modifier::control | Modifier::alt | Modifier::meta)) != Modifier::none;
  if (!pressed || result.handled || commanding || seat == nullptr || (*seat).keyboard_state == nullptr) {
        return;
    }
    std::array<char, 64> bytes{};
  const int length = xkb_state_key_get_utf8((*seat).keyboard_state, key + 8U, bytes.data(), bytes.size());
  // A control character (below 32, or DEL) is not typed text.
  const bool printable = length > 0 && length < static_cast<int>(bytes.size()) &&
                         static_cast<unsigned char>(bytes[0]) >= 32U && static_cast<unsigned char>(bytes[0]) != 0x7FU;
  if (!printable) {
        return;
    }
    TextInputEvent text;
  text.text_utf8.assign(bytes.data(), static_cast<std::size_t>(length));
  static_cast<void>(dispatch(std::move(text)));
}

void NativeWindow::touch_event(touch_detail::TouchSampleAction action, std::uint32_t contact, Point position,
                               std::uint32_t time, std::uint32_t) {
  touch_detail::TouchContactSample sample{};
  sample.pointer_id = contact;
  sample.kind = touch_detail::TouchContactKind::touch;
  sample.in_contact = action != touch_detail::TouchSampleAction::up &&
                      action != touch_detail::TouchSampleAction::capture_lost;
  sample.canceled = action == touch_detail::TouchSampleAction::capture_lost;
  sample.position = position;
  sample.timestamp_nanoseconds = runtime.event_time_nanoseconds(time);
  // GUI.Forms' touch measures: Wayland states no drag distance or
  // double-click time.
  touch_detail::TouchSettings settings{};
  settings.gestures_requested = (*entry.model).gesture_input_requested();
  const Modifier modifiers = runtime.seat ? seat_modifiers(*runtime.seat) : Modifier::none;
  // A first contact's touch-action, settled once by the window as it goes
  // down. claude/touch-action (6cbf6b3c8) adds touch_contact_settles,
  // TouchContactSample::touch_action and SurfaceRoot::settle_touch_action;
  // at that merge these two lines take the place of this comment, as the
  // X11 host's touch_event has them:
  //   if (!modal && touch_detail::touch_contact_settles(touch_tracker, action, sample))
  //     sample.touch_action = (*entry.model).settle_touch_action(sample.position);
  // Until then the sample keeps the automatic touch-action.
  // The rules follow every contact even while a modal window disables this
  // one; only their events are dropped, as pointer input's are.
  const touch_detail::TouchReport report = touch_detail::touch_sample(touch_tracker, settings, action, sample, modifiers);
  if (modal) {
        return;
    }
    for (std::size_t index = 0; index < report.pointer_count && !closed; ++index) {
        static_cast<void>(dispatch(report.pointers[index]));
    }
    if (report.has_gesture && !closed) {
        static_cast<void>(dispatch(report.gesture));
    }
    if (report.has_context && !closed) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
}

int NativeWindow::touch_hold_service(std::uint64_t now) {
  if (!touch_tracker.hold_pending) {
        return -1;
    }
    if (now < touch_tracker.hold_deadline_nanoseconds) {
    const std::uint64_t left = touch_tracker.hold_deadline_nanoseconds - now;
    const std::uint64_t milliseconds = (left + 999'999U) / 1'000'000U;
    return static_cast<int>(
        std::min<std::uint64_t>(milliseconds, static_cast<std::uint64_t>(std::numeric_limits<int>::max())));
  }
  const touch_detail::TouchReport report = touch_detail::touch_hold_elapsed(touch_tracker, now);
  if (report.has_context && !modal) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
    return -1;
}

void NativeWindow::gesture_event(GestureEvent gesture) {
  if (closed || modal) {
        return;
    }
    static_cast<void>(dispatch(std::move(gesture)));
}

} // namespace gui_forms::host::wayland_detail

#include "touch_contact_rules.hpp"

#include <cmath>
#include <cstdint>

namespace gui_forms::host::touch_detail {

namespace {

// A spread below this (logical units) is two contacts on one spot: no
// ratio is taken from it.
constexpr double minimum_spread = 1.0;

TouchContact *find_contact(TouchTracker &tracker, std::uint32_t pointer_id) noexcept {
  for (TouchContact &contact : tracker.contacts) {
    if (contact.active && contact.pointer_id == pointer_id) {
            return &contact;
        }
    }
  return nullptr;
}

TouchContact *free_contact(TouchTracker &tracker) noexcept {
  for (TouchContact &contact : tracker.contacts) {
    if (!contact.active) {
            return &contact;
        }
    }
  return nullptr;
}

TouchContact *other_active_contact(TouchTracker &tracker, const TouchContact &contact) noexcept {
  for (TouchContact &other : tracker.contacts) {
    if (other.active && &other != &contact) {
            return &other;
        }
    }
  return nullptr;
}

// Whether `point` is farther than `distance` from `origin` on either axis.
bool beyond(Point point, Point origin, double distance) noexcept {
  return std::fabs(point.x - origin.x) > distance || std::fabs(point.y - origin.y) > distance;
}

Point midpoint(Point first, Point second) noexcept {
  return Point{(first.x + second.x) / 2.0, (first.y + second.y) / 2.0};
}

double spread(Point first, Point second) noexcept { return std::hypot(second.x - first.x, second.y - first.y); }

void push_pointer(TouchReport &report, PointerAction action, PointerButton button, Point position,
                  std::uint32_t contact_id, TouchContactKind kind, std::uint32_t click_count, Modifier modifiers,
                  std::uint64_t timestamp_nanoseconds) noexcept {
  if (report.pointer_count >= report.pointers.size()) {
        return;
    }
    PointerEvent &event = report.pointers[report.pointer_count];
  event = PointerEvent{};
  event.action = action;
  event.button = button;
  event.position = position;
  event.modifiers = modifiers;
  event.pointer_id = touch_pointer_identity(contact_id, kind);
  event.click_count = click_count;
  event.timestamp_nanoseconds = timestamp_nanoseconds;
  ++report.pointer_count;
}

// A wheel event of a manipulation: the wheel is the window's one scroll
// stream, so it rides the mouse's pointer 1 as the touchpad's does.
void push_wheel(TouchReport &report, Point position, Point delta, WheelDeltaUnit unit, WheelPhase phase,
                Modifier modifiers, std::uint64_t timestamp_nanoseconds) noexcept {
  if (report.pointer_count >= report.pointers.size()) {
        return;
    }
    PointerEvent &event = report.pointers[report.pointer_count];
  event = PointerEvent{};
  event.action = PointerAction::wheel;
  event.position = position;
  event.wheel_delta = delta;
  event.wheel_unit = unit;
  event.wheel_phase = phase;
  event.modifiers = modifiers;
  event.pointer_id = 1;
  event.timestamp_nanoseconds = timestamp_nanoseconds;
  ++report.pointer_count;
}

void set_gesture(TouchReport &report, GesturePhase phase, Point position, double scale, Point translation,
                 Modifier modifiers, std::uint64_t timestamp_nanoseconds) noexcept {
  report.has_gesture = true;
  report.gesture = GestureEvent{};
  report.gesture.kind = GestureKind::magnify;
  report.gesture.gesture_phase = phase;
  report.gesture.position = position;
  report.gesture.scale = scale;
  report.gesture.translation = translation;
  report.gesture.modifiers = modifiers;
  report.gesture.timestamp_nanoseconds = timestamp_nanoseconds;
}

// The click count of a press at `position` and `when`: two when it follows
// the last tap closely enough (which that tap then no longer counts for).
std::uint32_t press_click_count(TouchTracker &tracker, const TouchSettings &settings, Point position,
                                std::uint64_t when) noexcept {
  if (!tracker.has_last_tap) {
        return 1U;
    }
    const bool soon = when >= tracker.last_tap_nanoseconds &&
                    when - tracker.last_tap_nanoseconds <= settings.double_tap_nanoseconds;
  const bool close_by = !beyond(position, tracker.last_tap_position, settings.double_tap_distance);
  if (!soon || !close_by) {
        return 1U;
    }
    tracker.has_last_tap = false;
  return 2U;
}

void cancel_hold(TouchTracker &tracker, TouchReport &report, std::uint32_t pointer_id) noexcept {
  if (tracker.hold_pending && tracker.hold_pointer_id == pointer_id) {
    tracker.hold_pending = false;
    report.cancel_hold = true;
  }
}

// Ends the manipulation in progress: a magnify's ended or a pan's ended,
// then the surviving finger is spent.
void close_manipulation(TouchTracker &tracker, TouchReport &report, Modifier modifiers,
                        std::uint64_t timestamp_nanoseconds) noexcept {
  if (tracker.magnified) {
        set_gesture(report, GesturePhase::ended, tracker.centroid, 1.0, Point{}, modifiers, timestamp_nanoseconds);
    }
    if (tracker.panned) {
        push_wheel(report, tracker.centroid, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
               timestamp_nanoseconds);
    }
    for (TouchContact &contact : tracker.contacts) {
    if (contact.active) {
            contact.spent = true;
        }
    }
  tracker.manipulating = false;
  tracker.pinching = false;
  tracker.panned = false;
  tracker.magnified = false;
  tracker.pinch_lines_sent = 0.0;
}

// The two fingers moved: a pan (precise wheel) until their spread changes
// enough, then a pinch to the end.
void manipulate(TouchTracker &tracker, const TouchSettings &settings, TouchReport &report, Modifier modifiers,
                std::uint64_t timestamp_nanoseconds) noexcept {
  const Point centroid = midpoint(tracker.contacts[0].position, tracker.contacts[1].position);
  const double current_spread = spread(tracker.contacts[0].position, tracker.contacts[1].position);
  const Point previous_centroid = tracker.centroid;
  const double previous_spread = tracker.spread;
  tracker.centroid = centroid;
  tracker.spread = current_spread;
  const bool measurable = tracker.start_spread >= minimum_spread && current_spread >= minimum_spread;
  const double ratio_from_start = measurable ? current_spread / tracker.start_spread : 1.0;
  if (!tracker.pinching && measurable && std::fabs(ratio_from_start - 1.0) > touch_pinch_start_fraction) {
    tracker.pinching = true;
    if (tracker.panned) {
      push_wheel(report, centroid, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
                 timestamp_nanoseconds);
      tracker.panned = false;
    }
    if (settings.gestures_requested) {
      // The first magnify carries the whole change since the fingers
      // landed, so the threshold's part is not lost.
      tracker.magnified = true;
      const Point travel{centroid.x - tracker.start_centroid.x, centroid.y - tracker.start_centroid.y};
      set_gesture(report, GesturePhase::began, centroid, ratio_from_start, travel, modifiers,
                  timestamp_nanoseconds);
      return;
    }
  }
  if (tracker.pinching) {
    if (settings.gestures_requested) {
      const double change = previous_spread >= minimum_spread && current_spread >= minimum_spread
                                ? current_spread / previous_spread
                                : 1.0;
      const Point travel{centroid.x - previous_centroid.x, centroid.y - previous_centroid.y};
      set_gesture(report, GesturePhase::changed, centroid, change, travel, modifiers, timestamp_nanoseconds);
      return;
    }
    // Ctrl+wheel lines, as Windows synthesized for a window without
    // gestures: the spread's ratio since the fingers landed, in lines of
    // touch_pinch_line_ratio, less the lines already sent.
    const double lines = measurable ? std::log(ratio_from_start) / std::log(touch_pinch_line_ratio) : 0.0;
    const double owed = lines - tracker.pinch_lines_sent;
    if (owed != 0.0) {
      push_wheel(report, centroid, Point{0.0, owed}, WheelDeltaUnit::lines, WheelPhase::none,
                 modifiers | Modifier::control, timestamp_nanoseconds);
      tracker.pinch_lines_sent = lines;
    }
    return;
  }
  if (!tracker.panned) {
    if (!beyond(centroid, tracker.start_centroid, settings.slop)) {
            return;
        }
        // The pan begins with all the travel since the fingers landed.
    tracker.panned = true;
    const Point travel{centroid.x - tracker.start_centroid.x, centroid.y - tracker.start_centroid.y};
    push_wheel(report, centroid, travel, WheelDeltaUnit::pixels, WheelPhase::began, modifiers,
               timestamp_nanoseconds);
    return;
  }
  const Point travel{centroid.x - previous_centroid.x, centroid.y - previous_centroid.y};
  if (travel.x == 0.0 && travel.y == 0.0) {
        return;
    }
    push_wheel(report, centroid, travel, WheelDeltaUnit::pixels, WheelPhase::changed, modifiers,
             timestamp_nanoseconds);
}

void begin_contact(TouchTracker &tracker, const TouchSettings &settings, TouchReport &report,
                   const TouchContactSample &sample, Modifier modifiers) noexcept {
  TouchContact *const slot = free_contact(tracker);
  // A third finger is ignored until it lifts.
  if (slot == nullptr) {
        return;
    }
    TouchContact &contact = *slot;
  contact = TouchContact{};
  contact.active = true;
  contact.pointer_id = sample.pointer_id;
  contact.kind = sample.kind;
  contact.down_position = sample.position;
  contact.position = sample.position;
  contact.down_nanoseconds = sample.timestamp_nanoseconds;
  TouchContact *const first = other_active_contact(tracker, contact);
  if (first == nullptr) {
    if (sample.kind == TouchContactKind::pen && sample.barrel) {
      contact.pressed = true;
      contact.button = PointerButton::secondary;
      push_pointer(report, PointerAction::down, PointerButton::secondary, sample.position, sample.pointer_id,
                   sample.kind, 1U, modifiers, sample.timestamp_nanoseconds);
      return;
    }
    tracker.hold_pending = true;
    tracker.hold_pointer_id = sample.pointer_id;
    tracker.hold_deadline_nanoseconds = sample.timestamp_nanoseconds + settings.hold_nanoseconds;
    report.arm_hold = true;
    report.hold_deadline_nanoseconds = tracker.hold_deadline_nanoseconds;
    return;
  }
  const bool two_fingers = sample.kind == TouchContactKind::touch && (*first).kind == TouchContactKind::touch;
  const bool first_free = !(*first).pressed && !(*first).spent;
  if (!two_fingers || !first_free) {
    // The first contact keeps its press or drag; this one is ignored.
    contact.spent = true;
    return;
  }
  cancel_hold(tracker, report, (*first).pointer_id);
  tracker.manipulating = true;
  tracker.start_centroid = midpoint((*first).position, contact.position);
  tracker.start_spread = spread((*first).position, contact.position);
  tracker.centroid = tracker.start_centroid;
  tracker.spread = tracker.start_spread;
  tracker.pinching = false;
  tracker.panned = false;
  tracker.magnified = false;
  tracker.pinch_lines_sent = 0.0;
}

void move_contact(TouchTracker &tracker, const TouchSettings &settings, TouchReport &report, TouchContact &contact,
                  const TouchContactSample &sample, Modifier modifiers) noexcept {
  contact.position = sample.position;
  if (contact.spent) {
        return;
    }
    if (tracker.manipulating) {
    manipulate(tracker, settings, report, modifiers, sample.timestamp_nanoseconds);
    return;
  }
  if (contact.pressed) {
    push_pointer(report, PointerAction::move, contact.button, sample.position, contact.pointer_id, contact.kind, 1U,
                 modifiers, sample.timestamp_nanoseconds);
    return;
  }
  if (!beyond(sample.position, contact.down_position, settings.slop)) {
        return;
    }
    // Past the slop: the deferred press, at the first position, then the
  // move that crossed.
  cancel_hold(tracker, report, contact.pointer_id);
  const std::uint32_t clicks =
      press_click_count(tracker, settings, contact.down_position, contact.down_nanoseconds);
  contact.pressed = true;
  contact.button = PointerButton::primary;
  push_pointer(report, PointerAction::down, PointerButton::primary, contact.down_position, contact.pointer_id,
               contact.kind, clicks, modifiers, sample.timestamp_nanoseconds);
  push_pointer(report, PointerAction::move, PointerButton::primary, sample.position, contact.pointer_id, contact.kind,
               1U, modifiers, sample.timestamp_nanoseconds);
}

void end_contact(TouchTracker &tracker, const TouchSettings &settings, TouchReport &report, TouchContact &contact,
                 const TouchContactSample &sample, bool cancelled, Modifier modifiers) noexcept {
  const TouchContact ended = contact;
  contact = TouchContact{};
  cancel_hold(tracker, report, ended.pointer_id);
  if (tracker.manipulating) {
    close_manipulation(tracker, report, modifiers, sample.timestamp_nanoseconds);
    return;
  }
  if (ended.spent) {
        return;
    }
    if (ended.pressed) {
    // A pressed button is always released, cancelled or not, so nothing
    // stays pressed or captured.
    push_pointer(report, PointerAction::up, ended.button, sample.position, ended.pointer_id, ended.kind, 1U,
                 modifiers, sample.timestamp_nanoseconds);
    return;
  }
  if (cancelled) {
        return;
    }
    // A tap: press and release at the first position.
  const std::uint32_t clicks = press_click_count(tracker, settings, ended.down_position, ended.down_nanoseconds);
  push_pointer(report, PointerAction::down, PointerButton::primary, ended.down_position, ended.pointer_id, ended.kind,
               clicks, modifiers, sample.timestamp_nanoseconds);
  push_pointer(report, PointerAction::up, PointerButton::primary, ended.down_position, ended.pointer_id, ended.kind,
               1U, modifiers, sample.timestamp_nanoseconds);
  tracker.has_last_tap = clicks == 1U;
  tracker.last_tap_position = ended.down_position;
  tracker.last_tap_nanoseconds = ended.down_nanoseconds;
}

} // namespace

TouchReport touch_sample(TouchTracker &tracker, const TouchSettings &settings, TouchSampleAction action,
                         const TouchContactSample &sample, Modifier modifiers) noexcept {
  TouchReport report{};
  const bool usable = std::isfinite(sample.position.x) && std::isfinite(sample.position.y);
  if (!usable) {
        return report;
    }
    TouchContact *const contact = find_contact(tracker, sample.pointer_id);
  switch (action) {
  case TouchSampleAction::down:
    if (contact == nullptr && sample.in_contact) {
            begin_contact(tracker, settings, report, sample, modifiers);
        }
        break;
  case TouchSampleAction::update:
    if (contact != nullptr && sample.in_contact) {
      move_contact(tracker, settings, report, *contact, sample, modifiers);
    } else if (contact != nullptr) {
      // Out of contact without an up: the contact ended.
      end_contact(tracker, settings, report, *contact, sample, sample.canceled, modifiers);
    } else if (sample.kind == TouchContactKind::pen && !sample.in_contact) {
      // A pen hovering moves the pointer with no button.
      push_pointer(report, PointerAction::move, PointerButton::none, sample.position, sample.pointer_id, sample.kind,
                   0U, modifiers, sample.timestamp_nanoseconds);
    }
    break;
  case TouchSampleAction::up:
    if (contact != nullptr) {
            end_contact(tracker, settings, report, *contact, sample, sample.canceled, modifiers);
        }
        break;
  case TouchSampleAction::capture_lost:
    if (contact != nullptr) {
      // The window no longer hears the contact: it ends where it last was
      // (the platform may no longer say where it is).
      TouchContactSample lost = sample;
      lost.position = (*contact).position;
      end_contact(tracker, settings, report, *contact, lost, true, modifiers);
    }
    break;
  default:
    break;
  }
  return report;
}

TouchReport touch_hold_elapsed(TouchTracker &tracker, std::uint64_t now_nanoseconds) noexcept {
  TouchReport report{};
  if (!tracker.hold_pending) {
        return report;
    }
    TouchContact *const contact = find_contact(tracker, tracker.hold_pointer_id);
  const bool waiting = contact != nullptr && !(*contact).pressed && !(*contact).spent && !tracker.manipulating;
  if (!waiting) {
    tracker.hold_pending = false;
    report.cancel_hold = true;
    return report;
  }
  if (now_nanoseconds < tracker.hold_deadline_nanoseconds) {
    report.arm_hold = true;
    report.hold_deadline_nanoseconds = tracker.hold_deadline_nanoseconds;
    return report;
  }
  tracker.hold_pending = false;
  (*contact).spent = true;
  report.cancel_hold = true;
  report.has_context = true;
  report.context_position = (*contact).position;
  return report;
}

} // namespace gui_forms::host::touch_detail

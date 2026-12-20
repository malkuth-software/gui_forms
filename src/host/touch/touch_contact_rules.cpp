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

// The angle of the line from `first` to `second`, in degrees,
// counter-clockwise on screen (window y grows downward, so the y
// difference is negated).
double angle_degrees(Point first, Point second) noexcept {
  constexpr double degrees_per_radian = 57.29577951308232;
  const double radians = std::atan2(-(second.y - first.y), second.x - first.x);
  const double degrees = radians * degrees_per_radian;
  return degrees;
}

// The turn from `from` to `to` (degrees), the shorter way: within
// [-180, 180).
double turn_degrees(double from, double to) noexcept {
  double turn = std::fmod(to - from + 180.0, 360.0);
  if (turn < 0.0) {
        turn += 360.0;
    }
    const double shortest = turn - 180.0;
  return shortest;
}

// `travel` on the axes of `axes` only (the others' travel dropped).
Point along(Point travel, TouchAction axes) noexcept {
  const double x = has_touch_action(axes, TouchAction::pan_x) ? travel.x : 0.0;
  const double y = has_touch_action(axes, TouchAction::pan_y) ? travel.y : 0.0;
  const Point kept{x, y};
  return kept;
}

// Whether a settled touch-action lets a second finger make a
// manipulation: automatic (a host that does not settle) always does; a
// declaration does when it allows a pan or the pinch.
bool manipulation_allowed(TouchAction settled) noexcept {
  if (settled == TouchAction::automatic) {
        return true;
    }
    const bool allowed = (settled & touch_action_all) != TouchAction::automatic;
  return allowed;
}

// The axes a two-finger pan moves on: both for a host that does not
// settle (automatic), else the settled set's pans.
TouchAction manipulation_pan_axes(TouchAction settled) noexcept {
  const TouchAction axes = settled == TouchAction::automatic ? TouchAction::pan_x | TouchAction::pan_y
                                                             : touch_pan_axes(settled);
  return axes;
}

// Whether the manipulation may become a pinch (magnify or Ctrl+wheel):
// only when the settle kept pinch_zoom, which it does for a control on the
// contact's path that takes gestures and declares the pinch itself. Two fingers anywhere else pan; a host that does not
// settle (automatic) never pinches.
bool pinch_allowed(TouchAction settled) noexcept {
  const bool allowed = has_touch_action(settled, TouchAction::pinch_zoom);
  return allowed;
}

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

// A wheel event of a pan or a manipulation, on `pointer_id`: a pan's ride
// the panning contact's own pointer (a manipulation's, its first
// contact's), so the window can tell a touch pan from a touchpad's scroll
// (pointer_source) and carry it on as a fling; the Ctrl+wheel lines a pinch
// sends a window without gestures ride the mouse's pointer 1, as Windows'
// synthesized ones did.
void push_wheel(TouchReport &report, Point position, Point delta, WheelDeltaUnit unit, WheelPhase phase,
                Modifier modifiers, std::uint32_t pointer_id, std::uint64_t timestamp_nanoseconds) noexcept {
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
  event.pointer_id = pointer_id;
  event.timestamp_nanoseconds = timestamp_nanoseconds;
  ++report.pointer_count;
}

void set_gesture(TouchReport &report, GesturePhase phase, Point position, double scale, double rotation_degrees,
                 Point translation, Modifier modifiers, std::uint64_t timestamp_nanoseconds) noexcept {
  report.has_gesture = true;
  report.gesture = GestureEvent{};
  report.gesture.kind = GestureKind::magnify;
  report.gesture.gesture_phase = phase;
  report.gesture.position = position;
  report.gesture.scale = scale;
  report.gesture.rotation_degrees = rotation_degrees;
  report.gesture.translation = translation;
  report.gesture.modifiers = modifiers;
  report.gesture.timestamp_nanoseconds = timestamp_nanoseconds;
}

// The click count of a press at `position` and `when`: two when it follows
// the last tap closely enough (which that tap then no longer counts for).
std::uint32_t press_click_count(TouchTracker &tracker, const TouchSettings &settings, Point position,
                                std::uint64_t when) noexcept {
  if (!tracker.last_tap) {
        return 1U;
    }
    const TouchTap last = *tracker.last_tap;
    const bool soon = when >= last.nanoseconds && when - last.nanoseconds <= settings.double_tap_nanoseconds;
  const bool close_by = !beyond(position, last.position, settings.double_tap_distance);
  if (!soon || !close_by) {
        return 1U;
    }
    tracker.last_tap.reset();
  return 2U;
}

// Closes the contact's hold ring, if it shows.
void close_hold_ring(TouchTracker &tracker, TouchReport &report, std::uint32_t pointer_id) noexcept {
  if (tracker.ring_pointer_id && *tracker.ring_pointer_id == pointer_id) {
    tracker.ring_pointer_id.reset();
    report.ring_phase = TouchRingPhase::closed;
  }
}

// The contact is no hold any more (it pans, drags, joined a manipulation
// or lifted): no wake is wanted, and its ring closes.
void cancel_hold(TouchTracker &tracker, TouchReport &report, std::uint32_t pointer_id) noexcept {
  if (tracker.hold && (*tracker.hold).pointer_id == pointer_id) {
    tracker.hold.reset();
    report.cancel_hold = true;
  }
  close_hold_ring(tracker, report, pointer_id);
}

// Ends the manipulation in progress: a magnify's ended or a pan's ended,
// then the surviving finger is spent.
void close_manipulation(TouchTracker &tracker, TouchReport &report, Modifier modifiers,
                        std::uint64_t timestamp_nanoseconds) noexcept {
  if (tracker.magnified) {
        set_gesture(report, GesturePhase::ended, tracker.centroid, 1.0, 0.0, Point{}, modifiers, timestamp_nanoseconds);
    }
    if (tracker.panned) {
        push_wheel(report, tracker.centroid, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
               tracker.manipulation_pointer_id, timestamp_nanoseconds);
    }
    for (TouchContact &contact : tracker.contacts) {
    if (contact.active) {
            contact.phase = ContactPhase::spent;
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
  const double current_angle = angle_degrees(tracker.contacts[0].position, tracker.contacts[1].position);
  const Point previous_centroid = tracker.centroid;
  const double previous_spread = tracker.spread;
  const double previous_angle = tracker.angle;
  tracker.centroid = centroid;
  tracker.spread = current_spread;
  tracker.angle = current_angle;
  const bool measurable = tracker.start_spread >= minimum_spread && current_spread >= minimum_spread;
  const double ratio_from_start = measurable ? current_spread / tracker.start_spread : 1.0;
  // A turn is measured only between fingers far enough apart to have a
  // direction.
  const double turn_from_start = measurable ? turn_degrees(tracker.start_angle, current_angle) : 0.0;
  const bool spread_changed = measurable && std::fabs(ratio_from_start - 1.0) > touch_pinch_start_fraction;
  const bool turned = settings.gestures_requested && std::fabs(turn_from_start) > touch_rotation_start_degrees;
  // The pan moves only on the axes the settled touch-action allows (both
  // for a host that does not settle).
  const TouchAction axes = manipulation_pan_axes(tracker.settled);
  // On a control that declares the pinch and pans nothing (an image to
  // move, scale and turn), the fingers' travel past the slop starts the
  // pinch too, for a window with gestures: its translation moves the
  // content, as the spread scales it and the turn turns it.
  const bool grabbed = settings.gestures_requested && axes == TouchAction::automatic &&
                       beyond(centroid, tracker.start_centroid, settings.slop);
  if (!tracker.pinching && pinch_allowed(tracker.settled) && (spread_changed || turned || grabbed)) {
    tracker.pinching = true;
    if (tracker.panned) {
      push_wheel(report, centroid, Point{}, WheelDeltaUnit::pixels, WheelPhase::ended, modifiers,
                 tracker.manipulation_pointer_id, timestamp_nanoseconds);
      tracker.panned = false;
    }
    if (settings.gestures_requested) {
      // The first magnify carries the whole change since the fingers
      // landed (spread, turn and travel), so the threshold's part is not
      // lost.
      tracker.magnified = true;
      const Point travel{centroid.x - tracker.start_centroid.x, centroid.y - tracker.start_centroid.y};
      set_gesture(report, GesturePhase::began, centroid, ratio_from_start, turn_from_start, travel, modifiers,
                  timestamp_nanoseconds);
      return;
    }
  }
  if (tracker.pinching) {
    if (settings.gestures_requested) {
      const bool both_measurable = previous_spread >= minimum_spread && current_spread >= minimum_spread;
      const double change = both_measurable ? current_spread / previous_spread : 1.0;
      const double turn = both_measurable ? turn_degrees(previous_angle, current_angle) : 0.0;
      const Point travel{centroid.x - previous_centroid.x, centroid.y - previous_centroid.y};
      set_gesture(report, GesturePhase::changed, centroid, change, turn, travel, modifiers, timestamp_nanoseconds);
      return;
    }
    // Ctrl+wheel lines, as Windows synthesized for a window without
    // gestures: the spread's ratio since the fingers landed, in lines of
    // touch_pinch_line_ratio, less the lines already sent.
    const double lines = measurable ? std::log(ratio_from_start) / std::log(touch_pinch_line_ratio) : 0.0;
    const double owed = lines - tracker.pinch_lines_sent;
    if (owed != 0.0) {
      push_wheel(report, centroid, Point{0.0, owed}, WheelDeltaUnit::lines, WheelPhase::none,
                 modifiers | Modifier::control, 1U, timestamp_nanoseconds);
      tracker.pinch_lines_sent = lines;
    }
    return;
  }
  if (!tracker.panned) {
    if (!beyond(centroid, tracker.start_centroid, settings.slop)) {
            return;
        }
        // The pan begins with all the travel since the fingers landed.
    const Point travel =
        along(Point{centroid.x - tracker.start_centroid.x, centroid.y - tracker.start_centroid.y}, axes);
    if (travel.x == 0.0 && travel.y == 0.0) {
            return;
        }
        tracker.panned = true;
    push_wheel(report, centroid, travel, WheelDeltaUnit::pixels, WheelPhase::began, modifiers,
               tracker.manipulation_pointer_id, timestamp_nanoseconds);
    return;
  }
  const Point travel = along(Point{centroid.x - previous_centroid.x, centroid.y - previous_centroid.y}, axes);
  if (travel.x == 0.0 && travel.y == 0.0) {
        return;
    }
    push_wheel(report, centroid, travel, WheelDeltaUnit::pixels, WheelPhase::changed, modifiers,
             tracker.manipulation_pointer_id, timestamp_nanoseconds);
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
    // The first contact: its settled touch-action is the one this
    // contact, and any manipulation it joins, follows.
    contact.touch_action = sample.touch_action;
    tracker.settled = sample.touch_action;
    if (sample.kind == TouchContactKind::pen && sample.barrel) {
      contact.phase = ContactPhase::pressed;
      contact.button = PointerButton::secondary;
      push_pointer(report, PointerAction::down, PointerButton::secondary, sample.position, sample.pointer_id,
                   sample.kind, 1U, modifiers, sample.timestamp_nanoseconds);
      return;
    }
    tracker.hold = TouchHoldWait{sample.pointer_id, sample.timestamp_nanoseconds + settings.hold_nanoseconds};
    report.arm_hold = true;
    report.hold_deadline_nanoseconds = (*tracker.hold).deadline_nanoseconds;
    // The ring grows from now over the hold time where the contact landed,
    // and stays there.
    tracker.ring_pointer_id = sample.pointer_id;
    report.ring_phase = TouchRingPhase::began;
    report.ring_position = sample.position;
    report.ring_nanoseconds = settings.hold_nanoseconds;
    return;
  }
  const bool two_fingers = sample.kind == TouchContactKind::touch && (*first).kind == TouchContactKind::touch;
  const bool first_free = (*first).phase == ContactPhase::free;
  if (!two_fingers || !first_free || !manipulation_allowed(tracker.settled)) {
    // The first contact keeps its press, drag, pan or completed hold (or,
    // under a touch-action of none, stays its own pointer); this one is
    // ignored.
    contact.phase = ContactPhase::spent;
    contact.touch_action = tracker.settled;
    return;
  }
  contact.touch_action = tracker.settled;
  cancel_hold(tracker, report, (*first).pointer_id);
  tracker.manipulating = true;
  tracker.start_centroid = midpoint((*first).position, contact.position);
  tracker.start_spread = spread((*first).position, contact.position);
  tracker.centroid = tracker.start_centroid;
  tracker.spread = tracker.start_spread;
  // Measured in slot order, as manipulate measures it: both slots now
  // hold the two fingers.
  tracker.start_angle = angle_degrees(tracker.contacts[0].position, tracker.contacts[1].position);
  tracker.angle = tracker.start_angle;
  tracker.manipulation_pointer_id = touch_pointer_identity((*first).pointer_id, (*first).kind);
  tracker.pinching = false;
  tracker.panned = false;
  tracker.magnified = false;
  tracker.pinch_lines_sent = 0.0;
}

void move_contact(TouchTracker &tracker, const TouchSettings &settings, TouchReport &report, TouchContact &contact,
                  const TouchContactSample &sample, Modifier modifiers) noexcept {
  const Point previous = contact.position;
  contact.position = sample.position;
  if (contact.phase == ContactPhase::spent) {
        return;
    }
    if (contact.phase == ContactPhase::held) {
    // Its ring completed: past the slop before the lift withdraws the hold,
    // ring and request both, and the contact sends nothing more.
    if (beyond(sample.position, contact.down_position, settings.slop)) {
      contact.phase = ContactPhase::spent;
      close_hold_ring(tracker, report, contact.pointer_id);
    }
    return;
  }
  if (tracker.manipulating) {
    manipulate(tracker, settings, report, modifiers, sample.timestamp_nanoseconds);
    return;
  }
  const std::uint32_t pointer = touch_pointer_identity(contact.pointer_id, contact.kind);
  if (contact.phase == ContactPhase::panning) {
    const Point travel = along(Point{sample.position.x - previous.x, sample.position.y - previous.y}, contact.pan_axes);
    if (travel.x == 0.0 && travel.y == 0.0) {
            return;
        }
        push_wheel(report, sample.position, travel, WheelDeltaUnit::pixels, WheelPhase::changed, modifiers, pointer,
               sample.timestamp_nanoseconds);
    return;
  }
  if (contact.phase == ContactPhase::pressed) {
    push_pointer(report, PointerAction::move, contact.button, sample.position, contact.pointer_id, contact.kind, 1U,
                 modifiers, sample.timestamp_nanoseconds);
    return;
  }
  if (!beyond(sample.position, contact.down_position, settings.slop)) {
        return;
    }
    // Past the slop on an axis the finger's touch-action allows (the
  // larger travel decides the axis): a pan, which begins with all the
  // travel since the finger landed on the allowed axes. The press is never
  // sent. A pen never pans: it draws, as a mouse does.
  const Point travel{sample.position.x - contact.down_position.x, sample.position.y - contact.down_position.y};
  const TouchAction pans =
      contact.kind == TouchContactKind::touch ? touch_pan_axes(contact.touch_action) : TouchAction::automatic;
  const TouchAction dominant = std::fabs(travel.x) > std::fabs(travel.y) ? TouchAction::pan_x : TouchAction::pan_y;
  if (has_touch_action(pans, dominant)) {
    cancel_hold(tracker, report, contact.pointer_id);
    contact.phase = ContactPhase::panning;
    contact.pan_axes = pans;
    // A pan is no tap: the next tap counts from one.
    tracker.last_tap.reset();
    push_wheel(report, sample.position, along(travel, pans), WheelDeltaUnit::pixels, WheelPhase::began, modifiers,
               pointer, sample.timestamp_nanoseconds);
    return;
  }
  // Past the slop otherwise: the deferred press, at the first position,
  // then the move that crossed.
  cancel_hold(tracker, report, contact.pointer_id);
  const std::uint32_t clicks =
      press_click_count(tracker, settings, contact.down_position, contact.down_nanoseconds);
  contact.phase = ContactPhase::pressed;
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
  if (ended.phase == ContactPhase::spent) {
        return;
    }
    if (ended.phase == ContactPhase::held) {
    // Lifted after its ring completed, still within the slop: the touch
    // right click, where the finger was. A lift the platform cancels makes
    // no request.
    tracker.last_tap.reset();
    if (!cancelled) {
      report.has_context = true;
      report.context_position = ended.position;
    }
    return;
  }
  if (ended.phase == ContactPhase::panning) {
    // The pan ends where the finger lifted (the window may fling it on)
    // or, cancelled by the platform or a lost capture, ends cancelled.
    push_wheel(report, sample.position, Point{}, WheelDeltaUnit::pixels,
               cancelled ? WheelPhase::cancelled : WheelPhase::ended, modifiers,
               touch_pointer_identity(ended.pointer_id, ended.kind), sample.timestamp_nanoseconds);
    return;
  }
  if (ended.phase == ContactPhase::pressed) {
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
  if (clicks == 1U) {
    tracker.last_tap = TouchTap{ended.down_position, ended.down_nanoseconds};
  } else {
    tracker.last_tap.reset();
  }
}

} // namespace

bool touch_contact_settles(const TouchTracker &tracker, TouchSampleAction action,
                           const TouchContactSample &sample) noexcept {
  if (action != TouchSampleAction::down || !sample.in_contact) {
        return false;
    }
    for (const TouchContact &contact : tracker.contacts) {
    if (contact.active) {
            return false;
        }
    }
  return true;
}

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
  if (!tracker.hold) {
        return report;
    }
    const TouchHoldWait hold = *tracker.hold;
    TouchContact *const contact = find_contact(tracker, hold.pointer_id);
  const bool waiting = contact != nullptr && (*contact).phase == ContactPhase::free && !tracker.manipulating;
  if (!waiting) {
    tracker.hold.reset();
    report.cancel_hold = true;
    return report;
  }
  if (now_nanoseconds < hold.deadline_nanoseconds) {
    report.arm_hold = true;
    report.hold_deadline_nanoseconds = hold.deadline_nanoseconds;
    return report;
  }
  // Held: the ring completes, and the lift will raise the request.
  tracker.hold.reset();
  (*contact).phase = ContactPhase::held;
  report.cancel_hold = true;
  if (tracker.ring_pointer_id && *tracker.ring_pointer_id == (*contact).pointer_id) {
    report.ring_phase = TouchRingPhase::completed;
  }
  return report;
}

} // namespace gui_forms::host::touch_detail

#pragma once
// Touch screen and pen contacts as portable events: the one touch model
// every host feeds (owner, 2026-12-01: "a cross-platform surface issue"),
// so controls see the same events everywhere. A host reads its platform's
// contacts (Windows WM_POINTER* for PT_TOUCH and PT_PEN, X11 XI2 touch
// events, Wayland wl_touch) into TouchContactSample values and dispatches
// what these rules return. Before them the Windows host left every pointer
// message to DefWindowProc, which promotes touch and pen to mouse
// messages: one contact at a time, the button the device or Windows' own
// press-and-hold chose (an owner's touch screen gave a single tap as the
// right button), a pinch as Ctrl+wheel, and a two-finger pan as WM_VSCROLL
// / WM_HSCROLL, which a window without scroll bars drops. The rules follow
// the platforms' common touch convention:
//   - a tap is the primary button: a press and release at the contact's
//     first position, its click count two when it follows a tap within the
//     double-tap interval and distance;
//   - a contact that moves past the slop presses the primary button at its
//     first position and drags from there (its click count two when it
//     follows a tap: tap, then press and drag, selects and drags);
//   - a contact held still for the hold time is a context request at its
//     position (press-and-hold, the touch right click); the contact then
//     sends nothing more until it lifts;
//   - a pen's barrel button held as the tip touches presses the secondary
//     button at once;
//   - a pen hovering above the screen moves the pointer with no button;
//   - a second finger before the first pressed anything makes the two a
//     manipulation: their travel together is a precise wheel (a two-finger
//     pan, pixels, began / changed / ended), and a change of their spread
//     is a pinch: a magnify gesture for a window that asks for gestures
//     (SurfaceRoot::gesture_input_requested), otherwise Ctrl+wheel lines,
//     which is what Windows synthesized for such a window before. A
//     manipulation ends when either finger lifts; the other then sends
//     nothing until it lifts too.
// The press is deferred until the contact moves, lifts or is held, so a
// hold never leaves a pressed button behind and a tap never becomes a
// drag. Mouse, touchpad and trackpad input are not these rules' (each host
// keeps its own paths for them).
//
// Each contact is its own pointer (touch_pointer_identity), never the
// mouse's pointer 1. Time is the host's input clock (FrameClock
// nanoseconds, the time the event was taken). No rule sleeps or polls: a
// pending contact asks the host for a wake at its hold deadline
// (TouchReport::arm_hold), and the host calls touch_hold_elapsed when it
// comes.
//
// Plain values in, no platform headers, so the rules are tested on every
// platform (touch_contact_rules_tests).
#include "gui_forms/events/gesture_events/gesture_events.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::host::touch_detail {

// A contact's device: a finger on a touch screen, or a pen (Windows PT_TOUCH
// and PT_PEN; X11 and Wayland touch points are touch).
enum class TouchContactKind : std::uint8_t { touch, pen };

// What the platform said of the contact: it began (WM_POINTERDOWN,
// XI_TouchBegin, wl_touch.down), moved (WM_POINTERUPDATE, XI_TouchUpdate,
// wl_touch.motion), ended (WM_POINTERUP, XI_TouchEnd, wl_touch.up), or the
// window lost it (WM_POINTERCAPTURECHANGED, an XI2 touch ownership lost,
// wl_touch.cancel): it ends as a cancelled contact does.
enum class TouchSampleAction : std::uint8_t { down, update, up, capture_lost };

// One platform report of a contact, read by the host.
struct TouchContactSample final {
  // The platform's contact identity while it lasts (Windows pointerId, an
  // XI2 touch id, a wl_touch id).
  std::uint32_t pointer_id{};
  TouchContactKind kind{TouchContactKind::touch};
  // A finger or the pen tip touches the screen (Windows
  // POINTER_FLAG_INCONTACT; always true for X11 and Wayland touch). A pen
  // update without it hovers.
  bool in_contact{};
  // A pen's barrel button is held (Windows POINTER_FLAG_SECONDBUTTON on a
  // pen). Read only at a pen's down; ignored for touch, whose tap is
  // always primary.
  bool barrel{};
  // The input is to be taken as not having happened (Windows
  // POINTER_FLAG_CANCELED: palm rejection, a system gesture): a pending
  // contact sends nothing.
  bool canceled{};
  // The contact's position in logical window units.
  Point position{};
  // FrameClock nanoseconds when the host took the message.
  std::uint64_t timestamp_nanoseconds{};
};

// The system's settings the rules measure with, in the rules' units.
struct TouchSettings final {
  // How long a still contact waits before it is a context request.
  std::uint64_t hold_nanoseconds{800'000'000U};
  // How far (logical units, either axis) a contact moves before it drags,
  // and before a held contact stops counting as still.
  double slop{8.0};
  // Two taps within this interval and distance (logical units, either axis)
  // are a double tap.
  std::uint64_t double_tap_nanoseconds{500'000'000U};
  double double_tap_distance{8.0};
  // The window asks for gestures: a pinch is a magnify gesture rather than
  // Ctrl+wheel lines.
  bool gestures_requested{};
};

// The fraction by which the fingers' spread must change, against the
// spread when the second finger landed, before a manipulation is a pinch.
inline constexpr double touch_pinch_start_fraction = 0.08;
// The spread ratio one Ctrl+wheel line stands for, for a window that does
// not ask for gestures: a pinch that doubles the spread is about seven
// lines.
inline constexpr double touch_pinch_line_ratio = 1.1;
// The GUI.Forms pointer identity of a touch or pen contact
// (contact_pointer_id, input_events.hpp): never the mouse's pointer 1 or
// the automation's pointer, and pointer_source tells touch from pen.
[[nodiscard]] constexpr std::uint32_t touch_pointer_identity(std::uint32_t contact_id,
                                                             TouchContactKind kind) noexcept {
  return contact_pointer_id(contact_id, kind == TouchContactKind::pen);
}

// One tracked contact (the rules track at most two at once; a third
// finger is ignored until it lifts).
struct TouchContact final {
  bool active{};
  std::uint32_t pointer_id{};
  TouchContactKind kind{TouchContactKind::touch};
  Point down_position{};
  Point position{};
  std::uint64_t down_nanoseconds{};
  // The deferred press went out (the contact moved past the slop, or a
  // pen's barrel pressed at once): moves and the release follow it.
  bool pressed{};
  PointerButton button{PointerButton::primary};
  // The contact is spent (held into a context request, or the survivor of
  // a manipulation): it sends nothing more until it lifts.
  bool spent{};
};

// One window's touch and pen input in progress.
struct TouchTracker final {
  std::array<TouchContact, 2> contacts{};
  // Two fingers make a manipulation (both contacts active, neither pressed).
  bool manipulating{};
  // The fingers' midpoint and spread when the manipulation began and at
  // the last report.
  Point start_centroid{};
  double start_spread{};
  Point centroid{};
  double spread{};
  // The manipulation's spread changed past touch_pinch_start_fraction: it
  // is a pinch to its end.
  bool pinching{};
  // Its pan sent a wheel began (or, while pinching for a window with
  // gestures, a magnify began).
  bool panned{};
  bool magnified{};
  // Ctrl+wheel lines owed to a window without gestures: the pinch's spread
  // ratio as lines, less the lines already sent.
  double pinch_lines_sent{};
  // The last tap, for the next tap's click count.
  bool has_last_tap{};
  Point last_tap_position{};
  std::uint64_t last_tap_nanoseconds{};
  // The contact (platform identity) waiting to become a context request,
  // and when.
  bool hold_pending{};
  std::uint32_t hold_pointer_id{};
  std::uint64_t hold_deadline_nanoseconds{};
};

// The pointer events one report holds at most (a tap's press and release,
// or a deferred press and the move past the slop).
inline constexpr std::size_t touch_report_pointer_capacity = 2;

// What one sample or wake dispatches, in order: the pointer events (count
// of the array's capacity), then the gesture (when has_gesture), then the
// context request (when has_context). arm_hold asks the host for a wake at
// hold_deadline_nanoseconds (it replaces any wake asked before);
// cancel_hold says no wake is wanted any more.
struct TouchReport final {
  std::array<PointerEvent, touch_report_pointer_capacity> pointers{};
  std::size_t pointer_count{};
  bool has_gesture{};
  GestureEvent gesture{};
  bool has_context{};
  Point context_position{};
  bool arm_hold{};
  std::uint64_t hold_deadline_nanoseconds{};
  bool cancel_hold{};
};

// A platform report of a contact. `modifiers` are the keyboard's at the
// report. A sample of a pointer the rules do not track (a third finger,
// a contact that went down before the window saw it) changes nothing.
[[nodiscard]] TouchReport touch_sample(TouchTracker &tracker, const TouchSettings &settings,
                                       TouchSampleAction action, const TouchContactSample &sample,
                                       Modifier modifiers) noexcept;

// The host's wake for a hold came at `now_nanoseconds`. A contact still
// pending and within the slop becomes a context request; a wake that came
// early asks again (arm_hold) for the same deadline; anything else (the
// contact moved, lifted or pressed meanwhile) sends nothing.
[[nodiscard]] TouchReport touch_hold_elapsed(TouchTracker &tracker, std::uint64_t now_nanoseconds) noexcept;

} // namespace gui_forms::host::touch_detail

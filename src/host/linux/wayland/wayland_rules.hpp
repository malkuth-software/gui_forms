#pragma once
// What the Wayland host (src/surface/linux/wayland/) decides from plain
// values: which Linux host runs, a pointer frame's axis events as wheel
// events with their phases, the touchpad swipe as a GestureEvent, a
// toplevel's configure sequence as its window state and size, a popup's
// desktop origin as an xdg_positioner's anchor, the scale a surface's
// buffers take, the damage each of the shm buffers still owes, the
// presentation feedback as display timing, evdev key codes as USB HID
// usages, the key repeat's deadlines and the client-side frame's resize
// edges. Plain values in, no Wayland headers, so the rules are tested on
// every platform (wayland_rules_tests), as the X11 host's
// linux_input_rules and the touch rules are.
//
// Units: positions, sizes and wheel pixels are surface-local logical units
// (Wayland's surface coordinates, which are GUI.Forms' logical units);
// buffer rectangles are device pixels; times are FrameClock nanoseconds
// unless named otherwise.
#include "gui_forms/events/gesture_events/gesture_events.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/host/types/native_window_state/native_window_state.hpp"
#include "gui_forms/scheduler/display_timing/display_timing.hpp"
#include "gui_forms/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms::host::wayland_detail {

// --- Which Linux host runs ---------------------------------------------

// The host a Linux run starts (docs/user/native-hosts.md, "Choosing the
// Linux host"): x11, or wayland, which falls back to x11 when the
// connection or the compositor's required globals fail.
enum class LinuxHostChoice : std::uint8_t { x11, wayland };

// The choice from the environment's values (null for an unset variable):
// GUI_FORMS_LINUX_HOST=x11 forces X11 and =wayland asks for Wayland even
// without WAYLAND_DISPLAY (libwayland then tries wayland-0); any other
// value, or none, takes Wayland when WAYLAND_DISPLAY is set and not empty,
// else X11.
[[nodiscard]] LinuxHostChoice linux_host_choice(const char *wayland_display, const char *forced_host) noexcept;

// --- Pointer axis events into wheel events --------------------------------

// wl_pointer.axis_source, as the protocol numbers it.
enum class WaylandAxisSource : std::uint8_t { unknown, wheel, finger, continuous, wheel_tilt };

// One wl_pointer frame's axis events (wl_pointer.frame groups them), per
// axis: 0 vertical, 1 horizontal (wl_pointer.axis numbering). Values are
// wl_fixed surface units, positive down and right; value120 is the
// high-resolution wheel's 120ths of a detent (wl_pointer v8).
struct WaylandAxisFrame final {
  WaylandAxisSource source{WaylandAxisSource::unknown};
  std::array<std::optional<double>, 2> value{};
  std::array<std::optional<std::int32_t>, 2> value120{};
  std::array<bool, 2> stopped{};
};

// A precise scroll in progress (finger or continuous): the axes still
// moving, and whether its began went out.
struct WaylandScrollState final {
  std::uint8_t active_axes{};
  bool began{};
};

// What one frame dispatches: up to two wheel events in order (a gesture's
// last change, then its ended; or an interrupted gesture's ended, then a
// detented wheel's lines).
struct WaylandWheelReport final {
  std::array<PointerEvent, 2> events{};
  std::size_t count{};
};

// The wheel events of one frame, `state` updated. A detented wheel
// (wheel, wheel_tilt) gives lines with no phase: value120 / 120 a detent
// where the compositor sends it, else the value over 15 (libinput's
// degrees a detent). Finger and continuous sources give logical pixels
// with phases: the first moving frame began, then changed, and the frame
// whose axis_stop ends the last moving axis ended (with no delta of its
// own unless it also moved). A frame with no source and no value120 is a
// precise wheel without phases. Wayland's axes grow down and right;
// GUI.Forms' wheel delta grows up and left (as the X11 host's buttons 4
// and 6), so each value is negated. Nothing for a frame with no axis
// event.
[[nodiscard]] WaylandWheelReport wayland_wheel_from_frame(WaylandScrollState &state, const WaylandAxisFrame &frame,
                                                          Point position, Modifier modifiers,
                                                          std::uint64_t timestamp_nanoseconds) noexcept;

// --- Touchpad gestures (zwp_pointer_gestures_v1) -------------------------

// Which gesture event the compositor sent.
enum class WaylandGestureStage : std::uint8_t { begin, update, end };

// A swipe event (zwp_pointer_gesture_swipe_v1) as a GestureEvent of kind
// swipe: began, changed with the event's travel (logical units, added),
// then ended or, for an end the compositor marks cancelled, cancelled.
// The focal point is the pointer's position. A travel that is not finite
// is zero. The pinch (zwp_pointer_gesture_pinch_v1) reports its scale
// since it began and its turn clockwise since the previous event, as XI
// 2.4 does, so the host takes it through linux_input_rules'
// next_pinch_event; the hold gesture has no portable kind (see the host).
[[nodiscard]] GestureEvent wayland_swipe_event(WaylandGestureStage stage, bool cancelled, Point position,
                                               Point delta, Modifier modifiers,
                                               std::uint64_t timestamp_nanoseconds) noexcept;

// --- Toplevel configure sequences ----------------------------------------

// One xdg_toplevel.configure: the suggested window geometry size (0 on an
// axis the client chooses) and the states it lists.
struct WaylandToplevelConfigure final {
  std::int32_t width{};
  std::int32_t height{};
  bool maximized{};
  bool fullscreen{};
  bool resizing{};
  bool activated{};
  bool tiled{};
  bool suspended{};
};

// A toplevel's state across configures. floating_size is the content size
// the window returns to when the compositor leaves the choice to it (a
// restore from maximized or full screen, the first configure).
struct WaylandToplevelState final {
  Size content{};
  Size floating_size{};
  NativeWindowState state{NativeWindowState::normal};
  bool activated{};
  bool configured{};
};

// What one acknowledged configure changes.
struct WaylandConfigureOutcome final {
  Size content{};
  NativeWindowState state{NativeWindowState::normal};
  bool size_changed{};
  bool state_changed{};
  bool activation_changed{};
  // The client-side title strip shows (not in full screen).
  bool strip_shown{};
};

// Applies `configure` (paired with its xdg_surface.configure, which the
// host acknowledges) to `state`. The suggested size is the window
// geometry: with the client-side strip of `strip_height` shown, the
// content is that much shorter. full screen hides the strip; maximized and
// tiled keep it. A side of 0 keeps the floating size (or, while maximized
// or full screen, the current one); a floating window is held at
// `minimum` or above and at `maximum` (0: none) or below. The state is
// full_screen, then maximized, then snapped (tiled), else normal; a
// suspended window stays in its state (occlusion is not a state). A
// normal configure with a size the compositor chose (an interactive
// resize) becomes the floating size.
[[nodiscard]] WaylandConfigureOutcome wayland_apply_configure(WaylandToplevelState &state,
                                                              const WaylandToplevelConfigure &configure,
                                                              double strip_height, Size minimum,
                                                              Size maximum) noexcept;

// --- Popup positioning ---------------------------------------------------

// An xdg_positioner's request, in the parent's window-geometry coordinates
// (integers, as the protocol takes them).
struct WaylandPopupPlacement final {
  std::int32_t anchor_x{};
  std::int32_t anchor_y{};
  std::int32_t anchor_width{1};
  std::int32_t anchor_height{1};
  std::int32_t offset_x{};
  std::int32_t offset_y{};
  std::int32_t width{1};
  std::int32_t height{1};
};

// The positioner that puts a popup's top-left corner at `popup_origin`
// (desktop logical units, as HostPopupPlacement gives it) beside a parent
// whose content area is at `parent_content_origin` in the same units. The
// parent's content sits at `content_in_geometry` inside its window
// geometry (a client-side strip above it moves it down), whose size is
// `geometry`. xdg-shell refuses an anchor rectangle outside the parent's
// geometry, so the anchor is a 1x1 rectangle at the nearest point inside
// it, anchored at its top-left with bottom-right gravity, and the rest of
// the distance is the positioner's offset. Sizes are at least 1; values
// are rounded to the nearest integer and held within the protocol's int32
// (and, for the anchor, the geometry).
[[nodiscard]] WaylandPopupPlacement wayland_popup_placement(Point popup_origin, Size popup_size,
                                                            Point parent_content_origin,
                                                            Point content_in_geometry, Size geometry) noexcept;

// --- Buffer scale -----------------------------------------------------------

// How a surface's buffers are scaled: the device scale the raster draws at,
// the integer wl_surface.set_buffer_scale value (1 with a viewport), and
// whether a wp_viewport maps the buffer onto the logical size.
struct WaylandSurfaceScale final {
  double scale{1.0};
  std::int32_t buffer_scale{1};
  bool viewport{};
};

// The scale for a surface: the compositor's fractional preference
// (wp_fractional_scale_v1, 120ths) where it sent one and wp_viewporter is
// bound, and it is not a whole number; otherwise the largest integer scale
// of the outputs the surface is on (at least 1; a whole fractional
// preference is that integer). The fractional scale is held from 0.5 to 8
// (minimum_device_scale, maximum_device_scale).
[[nodiscard]] WaylandSurfaceScale wayland_surface_scale(std::int32_t output_scale, std::uint32_t preferred_120ths,
                                                        bool viewporter) noexcept;

// The buffer extent for `logical` at `scale`: each side rounded to the
// nearest device pixel, at least 1, at most 16384 (the present's limit).
[[nodiscard]] DeviceExtent wayland_buffer_extent(Size logical, const WaylandSurfaceScale &scale) noexcept;

// --- Buffer damage ----------------------------------------------------------

// A device-pixel rectangle, [left, right) x [top, bottom).
struct WaylandPixelRect final {
  std::int32_t left{};
  std::int32_t top{};
  std::int32_t right{};
  std::int32_t bottom{};
};

// What one shm buffer is owed: the rectangles presented through the other
// buffers since it was last written, or all of it (a new buffer, or more
// than wayland_buffer_owed_limit rectangles owed).
struct WaylandBufferOwed final {
  bool whole{true};
  std::vector<WaylandPixelRect> rectangles;
};

inline constexpr std::size_t wayland_buffer_owed_limit = 32U;

// A present into buffer `written` of `buffers`: every other buffer is
// owed `presented` too (or all of itself, past the limit), and `written`
// owes nothing after this present. The raster holds the whole frame, so
// the host copies what `written` was owed and `presented` into it before
// this call (wayland_buffer_copy_rectangles). An index outside `buffers`
// changes nothing.
void wayland_note_present(std::vector<WaylandBufferOwed> &buffers, std::size_t written,
                          const std::vector<WaylandPixelRect> &presented);

// The rectangles to copy from the raster into `owed`'s buffer before it is
// attached with `presented` as its damage, into `copy` (cleared first): a
// whole buffer is one rectangle of `extent`.
void wayland_buffer_copy_rectangles(const WaylandBufferOwed &owed, const std::vector<WaylandPixelRect> &presented,
                                    DeviceExtent extent, std::vector<WaylandPixelRect> &copy);

// --- Presentation feedback --------------------------------------------------

// A wp_presentation_feedback.presented: when the frame turned to light
// (nanoseconds of the presentation clock, CLOCK_MONOTONIC on every
// compositor that names it) and the output's refresh period (0 unknown).
// The display timing it gives: the period, phased at that time carried to
// the frame clock by its age at `clock_now_nanoseconds` (the same instant
// as `steady_now`), as display timing; nothing when the period is unknown
// or outside minimum_refresh_period and maximum_refresh_period.
[[nodiscard]] stxlib::Optional<DisplayTiming> wayland_presentation_timing(std::uint64_t presented_nanoseconds,
                                                                          std::uint32_t refresh_nanoseconds,
                                                                          std::uint64_t clock_now_nanoseconds,
                                                                          FrameTime steady_now) noexcept;

// The nominal period of an output mode's refresh (wl_output.mode, in
// millihertz); zero for a rate outside 1 to 1000 Hz.
[[nodiscard]] FrameInterval wayland_mode_period(std::int32_t refresh_millihertz) noexcept;

// --- Keys -------------------------------------------------------------------

// The USB HID usage (PhysicalKey) of a Linux evdev key code (wl_keyboard.key
// sends evdev codes; xkbcommon's keycode is the same plus 8), 0 for a key
// without one.
[[nodiscard]] std::uint32_t wayland_physical_key(std::uint32_t evdev_code) noexcept;

// The key repeat (wl_keyboard.repeat_info): `rate` repeats a second after
// `delay` milliseconds; a rate of 0 turns repeat off.
struct WaylandKeyRepeat final {
  std::int32_t rate{25};
  std::int32_t delay{600};
  bool armed{};
  std::uint32_t key{};
  std::uint64_t next_nanoseconds{};
};

// Arms the repeat for a press of `key` at `now`: the first repeat is due
// after the delay. Disarmed instead when the rate is 0 or negative.
void wayland_key_repeat_press(WaylandKeyRepeat &repeat, std::uint32_t key, std::uint64_t now_nanoseconds) noexcept;

// A release of `key` disarms the repeat when it is the repeating key.
void wayland_key_repeat_release(WaylandKeyRepeat &repeat, std::uint32_t key) noexcept;

// How many repeats are due at `now` (at most 1, so a late wake sends one
// repeat, not a burst), moving the deadline on by one interval; 0 when
// none is due or the repeat is off.
[[nodiscard]] std::uint32_t wayland_key_repeat_due(WaylandKeyRepeat &repeat, std::uint64_t now_nanoseconds) noexcept;

// --- The client-side frame --------------------------------------------------

// Where a press lands on a decorated window, as xdg_toplevel.resize_edge
// names the edges.
enum class WaylandFrameEdge : std::uint8_t {
  none,
  top,
  bottom,
  left,
  top_left,
  bottom_left,
  right,
  top_right,
  bottom_right,
};

// The resize edge at `point` of a window geometry of `size` (logical
// units, the strip included): within `grip` of an edge, a corner where two
// meet within `corner` of it; none inside, outside or when not resizable.
[[nodiscard]] WaylandFrameEdge wayland_frame_edge(Point point, Size size, double grip, double corner,
                                                  bool resizable) noexcept;

} // namespace gui_forms::host::wayland_detail

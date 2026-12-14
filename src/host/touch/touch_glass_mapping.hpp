#pragma once
// Where a touch device's glass lies on the desktop, learned from the
// system's own pointer, for a host that reads the device itself (macOS:
// src/surface/macos/view/macos_touch_source.mm). Every system turns a
// touch screen's primary contact into pointer events of its own (on
// macOS, mouse events: the contact's echo); the echo's position is the
// desktop point the system mapped the contact to. Paired with the report
// that caused it, it gives the glass-to-desktop transform, so GUI.Forms
// needs no knowledge of the panel, its display, or how the displays are
// arranged:
//
//   - a primary contact (the first to touch a device with nothing else
//     touching) lands; its samples, and those of contacts that land with
//     it, are held until the system's pointer press for it arrives (the
//     echo), then placed by the transform the pair gives;
//   - every pair refreshes the device's transform, so a display moved,
//     resized or rearranged mid-session is followed at the next touch;
//   - an echo that does not come within touch_echo_wait_nanoseconds (the
//     contact landed outside this program's windows, where its echo goes
//     to another program) releases the held samples by the device's last
//     transform; with none, they are not placed and the contacts are
//     refused to their lifts;
//   - the order of arrival does not matter: a pointer press that comes
//     before any report it could echo is held for the same bound
//     (TouchPressWait); a primary landing within it makes the press its
//     echo, consumed; otherwise the press is delivered as the mouse's.
//     Only a press a device could have made is held
//     (touch_press_may_echo): one inside the device's mapped glass, or,
//     before the device has a mapping, any press while the device has
//     reported in the last touch_device_active_nanoseconds. A press
//     elsewhere, or with every device idle, goes through at once;
//   - the echoes are consumed: a pointer event while a device's primary
//     touches, or soon after its lift near where it lifted, and a pointer
//     move where a hovering pen is, are mapping data and never mouse input
//     (touch_mapping_echoes_mouse).
//
// The transform: with three or more of the device's most recent pairs on
// one display, not collinear, a full affine fit (least squares), which
// covers a panel rotated, flipped, mirrored or skewed against its display.
// With fewer, translation and scale: the scale is the display under the
// echo, the glass taken to cover it, or what two pairs apart on both axes
// measure; the offset puts the newest pair exactly. A pair on another
// display than the last (the glass or its display moved) starts the
// history again.
//
// Plain values in, no platform headers (gui_forms_touch_sources_tests).
#include "touch_digitizer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gui_forms::host::touch_detail {

// How long a primary contact waits for its echo. The system's press for
// it normally arrives within a millisecond or two of the report.
inline constexpr std::uint64_t touch_echo_wait_nanoseconds = 16'000'000U;
// The samples held while waiting; past this they are released.
inline constexpr std::size_t touch_held_sample_capacity = 32;
// How near (either axis, desktop points) and how soon after the primary's
// lift a pointer event counts as its echo.
inline constexpr double touch_mouse_echo_distance = 16.0;
inline constexpr std::uint64_t touch_mouse_echo_nanoseconds = 300'000'000U;
// Two pairs measure the scale only when this far apart (glass fractions)
// on both axes.
inline constexpr double touch_glass_pair_spread = 0.25;
// A device with no mapping yet makes a press worth holding only this
// soon after its last report.
inline constexpr std::uint64_t touch_device_active_nanoseconds = 1'000'000'000U;
// A press within this margin (glass fractions) outside a device's mapped
// glass may still be its echo.
inline constexpr double touch_press_area_margin = 0.02;
// The pairs a device keeps for the fit, the newest replacing the oldest.
inline constexpr std::size_t touch_glass_pair_history = 6;
// The fit needs its pairs this spread over the glass: the square root of
// the determinant of their covariance (glass fractions; 0 for collinear
// pairs).
inline constexpr double touch_glass_fit_spread = 0.02;

// One display's rectangle in desktop points.
struct TouchDisplayFrame final {
  double x{};
  double y{};
  double width{};
  double height{};
};

// Which way the desktop's y axis runs: down (Windows, X11) or up (AppKit's
// screen coordinates).
enum class TouchDesktopAxis : std::uint8_t { y_down, y_up };

// desktop x = x_from_x * fx + x_from_y * fy + x_offset, and y likewise,
// for glass fractions fx, fy. Translation and scale alone leave the
// cross terms 0.
struct TouchGlassTransform final {
  bool known{};
  bool affine{};
  double x_from_x{};
  double x_from_y{};
  double x_offset{};
  double y_from_x{};
  double y_from_y{};
  double y_offset{};
};

[[nodiscard]] Point touch_glass_point(const TouchGlassTransform &transform, double x_fraction,
                                      double y_fraction) noexcept;

// A contact's place on the glass and the desktop point its echo gave.
struct TouchGlassPair final {
  double x_fraction{};
  double y_fraction{};
  Point desktop{};
};

// A device's transform and the pairs it learned from, oldest first, all on
// `frame`.
struct TouchGlassLearning final {
  TouchGlassTransform transform{};
  std::array<TouchGlassPair, touch_glass_pair_history> pairs{};
  std::size_t pair_count{};
  TouchDisplayFrame frame{};
};

// Learns from `pair`, with `displays` the desktop's displays now. A pair
// on no display moves the known transform's offset only; with no transform
// yet, it teaches nothing.
void learn_touch_glass(TouchGlassLearning &learning, const TouchGlassPair &pair,
                       std::span<const TouchDisplayFrame> displays, TouchDesktopAxis axis) noexcept;

// A sample with its desktop point. placed: the device has a transform;
// an unplaced down lands on nothing and its contact is refused.
struct TouchMappedSample final {
  TouchDigitizerSample sample{};
  bool placed{};
  Point desktop{};
  // When its report came (a held sample keeps its own time).
  std::uint64_t nanoseconds{};
};

// A sample held for the primary's echo, with its report's time.
struct TouchHeldSample final {
  TouchDigitizerSample sample{};
  std::uint64_t nanoseconds{};
};

struct TouchMappedSamples final {
  std::array<TouchMappedSample, touch_held_sample_capacity + touch_digitizer_contact_capacity +
                                    touch_report_slot_capacity + 1U>
      samples{};
  std::size_t count{};
};

// One device's mapping: its transform, its primary contact, and the
// samples held for the primary's echo.
struct TouchDeviceMapping final {
  TouchGlassLearning learning{};
  // The device's contacts touching now (pen hover is not touching).
  std::array<std::uint32_t, touch_digitizer_contact_capacity + 1U> touching{};
  std::size_t touching_count{};
  // The primary contact: where it went down and where it is.
  bool has_primary{};
  bool primary_touching{};
  std::uint32_t primary_identity{};
  double primary_down_x{};
  double primary_down_y{};
  bool primary_placed{};
  Point primary_desktop{};
  // Its echo came and was learned from.
  bool primary_paired{};
  // The device reported (any report, read or not), and when it last did.
  bool reported{};
  std::uint64_t last_report_nanoseconds{};
  // A pen hovering: its last hover sample, placed or not, and when.
  bool hover_known{};
  bool hover_placed{};
  Point hover_desktop{};
  std::uint64_t hover_nanoseconds{};
  std::uint64_t primary_nanoseconds{};
  // Waiting for the primary's echo since waiting_since.
  bool waiting{};
  std::uint64_t waiting_since{};
  std::array<TouchHeldSample, touch_held_sample_capacity> held{};
  std::size_t held_count{};
};

// A device's samples at `now_nanoseconds`: placed by the transform, or
// held while its primary waits for its echo (none returned then).
[[nodiscard]] TouchMappedSamples map_touch_samples(TouchDeviceMapping &mapping, const TouchDigitizerSamples &samples,
                                                   std::uint64_t now_nanoseconds) noexcept;

// The system's pointer press at `desktop` is the device's primary's echo:
// the pair is learned and the held samples are released, placed by it.
// Nothing when the device has no primary.
[[nodiscard]] TouchMappedSamples touch_mapping_echo(TouchDeviceMapping &mapping, Point desktop,
                                                    std::span<const TouchDisplayFrame> displays,
                                                    TouchDesktopAxis axis, std::uint64_t now_nanoseconds) noexcept;

// The wait ran out (at or past touch_mapping_deadline): the held samples
// are released by the last transform. Nothing before the deadline.
[[nodiscard]] TouchMappedSamples touch_mapping_wait_elapsed(TouchDeviceMapping &mapping,
                                                            std::uint64_t now_nanoseconds) noexcept;

// When the wait runs out; nullopt when nothing waits.
[[nodiscard]] std::optional<std::uint64_t> touch_mapping_deadline(const TouchDeviceMapping &mapping) noexcept;

// Whether a pointer event at `desktop` is this device's echo: while its
// primary waits or touches, within the distance of where it lifted for a
// while after, and within the distance of a hovering pen's last report
// for as long (anywhere, while the pen's place is not yet known).
[[nodiscard]] bool touch_mapping_echoes_mouse(const TouchDeviceMapping &mapping, Point desktop,
                                              std::uint64_t now_nanoseconds) noexcept;

// Whether the device's primary is waiting or touching, so a press now is
// its echo.
[[nodiscard]] bool touch_mapping_expects_echo(const TouchDeviceMapping &mapping) noexcept;

// Whether a pointer press at `desktop` could be this device's echo, and so
// is worth holding for a report: inside its mapped glass (with the
// margin) once it has a transform, otherwise while it has reported within
// touch_device_active_nanoseconds.
[[nodiscard]] bool touch_press_may_echo(const TouchDeviceMapping &mapping, Point desktop,
                                        std::uint64_t now_nanoseconds) noexcept;

// The device reported at `now_nanoseconds` (map_touch_samples notes it
// too; a host calls this for a report that gave no samples).
void note_touch_report(TouchDeviceMapping &mapping, std::uint64_t now_nanoseconds) noexcept;

// A pointer press no report has yet explained, held for the bound: a
// primary landing within it makes it that primary's echo.
struct TouchPressWait final {
  bool pending{};
  Point desktop{};
  std::uint64_t since{};
};

// Holds a press at `desktop` (a newer press replaces a pending one).
void hold_touch_press(TouchPressWait &wait, Point desktop, std::uint64_t now_nanoseconds) noexcept;

// The pending press, as an echo, for a primary that landed now: its point,
// and the wait ends. nullopt when none is pending or the bound has passed
// (the press is then the mouse's, released by touch_press_elapsed).
[[nodiscard]] std::optional<Point> claim_touch_press(TouchPressWait &wait, std::uint64_t now_nanoseconds) noexcept;

// The bound passed with no report: the press is the mouse's, and the wait
// ends. false before the bound or with nothing pending.
[[nodiscard]] bool touch_press_elapsed(TouchPressWait &wait, std::uint64_t now_nanoseconds) noexcept;

[[nodiscard]] std::optional<std::uint64_t> touch_press_deadline(const TouchPressWait &wait) noexcept;

} // namespace gui_forms::host::touch_detail

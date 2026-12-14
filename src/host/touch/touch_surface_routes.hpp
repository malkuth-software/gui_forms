#pragma once
// Which surface each contact of a device-level touch source belongs to,
// for a host that reads the touch screen itself and so has no window
// system to route its contacts (macOS: src/surface/macos/view/
// macos_touch_source.mm). A contact belongs to the surface it landed on,
// to its lift, wherever it moves: the contact's capture, as XI2's implicit
// touch grab and WM_POINTER's implicit capture give the other hosts. No
// mouse grab is ever taken for a contact. A contact that landed on no
// surface (another program's window, a title bar, the desktop) is refused
// to its lift, even when it moves onto a surface. A surface that goes away
// keeps its contacts' routes refused to their lifts.
//
// Each surface runs the shared touch rules (touch_contact_rules.hpp) on its
// own TouchTracker with the contacts routed to it, so two fingers on two
// windows are two single contacts, never a manipulation.
//
// The echoes: where the system also turns a panel's touch into mouse
// events (one pointer, the primary button), those events are no mouse
// input. A mouse event at a routed contact's position, while the contact
// touches or within touch_mouse_echo_nanoseconds of its lift, is taken as
// its echo and dropped, so touch stays distinct from the mouse. A contact
// refused (on no surface) leaves the system's events alone.
//
// Plain values in, no platform headers (touch_contact_rules_tests).
#include "touch_digitizer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::host::touch_detail {

// A registered surface's identity, issued by the host and never reused; 0
// is no surface.
using TouchSurfaceToken = std::uint64_t;

// One contact's route.
struct TouchRoute final {
  bool active{};
  std::uint32_t identity{};
  // The surface it landed on; 0 when it landed on none or its surface went
  // away: its samples go nowhere until it lifts.
  TouchSurfaceToken surface{};
};

// A touch source's routes, one per contact the source follows.
struct TouchRoutes final {
  std::array<TouchRoute, touch_digitizer_contact_capacity> routes{};
};

// The surface `sample` goes to; 0 drops it. At a down, `landed` is the
// surface under the contact (0 for none), recorded for the contact's life;
// later samples go where it was recorded, `landed` unread. An up or a lost
// contact is answered, then its route forgotten.
[[nodiscard]] TouchSurfaceToken route_touch_sample(TouchRoutes &routes, const TouchDigitizerSample &sample,
                                                   TouchSurfaceToken landed) noexcept;

// The surface went away (its view left its window or closed): the routes
// to it are refused to their contacts' lifts. Returns how many there were.
std::size_t withdraw_touch_routes(TouchRoutes &routes, TouchSurfaceToken surface) noexcept;

// How near (either axis, in the source's screen points) and how soon after
// its contact's lift a mouse event counts as that contact's echo.
inline constexpr double touch_mouse_echo_distance = 8.0;
inline constexpr std::uint64_t touch_mouse_echo_nanoseconds = 300'000'000U;

// One routed contact's last place, for the echoes.
struct TouchEcho final {
  bool known{};
  std::uint32_t identity{};
  // Touching now (between its down and its lift).
  bool touching{};
  // Screen points, and the host's clock when it was there.
  Point position{};
  std::uint64_t nanoseconds{};
};

struct TouchEchoes final {
  std::array<TouchEcho, touch_digitizer_contact_capacity> echoes{};
};

// A routed contact's sample at `position` (screen points) and
// `now_nanoseconds`: its place is kept for the echoes.
void note_touch_echo(TouchEchoes &echoes, TouchSampleAction action, std::uint32_t identity, Point position,
                     std::uint64_t now_nanoseconds) noexcept;

// Whether a mouse event at `position` (screen points) and `now_nanoseconds`
// is the echo of a routed contact: one touching within the distance, or
// lifted within the time there.
[[nodiscard]] bool touch_echoes_mouse(const TouchEchoes &echoes, Point position,
                                      std::uint64_t now_nanoseconds) noexcept;

} // namespace gui_forms::host::touch_detail

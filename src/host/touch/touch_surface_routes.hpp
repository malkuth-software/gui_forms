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
// A pen hovering (in range, its tip up) is no contact: each hover sample
// goes to the surface under it, with no capture.
//
// The system's own pointer events for the contacts (their echoes) are the
// mapping's business (touch_glass_mapping.hpp), not the routes'.
//
// Plain values in, no platform headers (gui_forms_touch_sources_tests).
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
// contact is answered, then its route forgotten. A pen's hover (an update
// out of contact, with no route) goes to `landed`.
[[nodiscard]] TouchSurfaceToken route_touch_sample(TouchRoutes &routes, const TouchDigitizerSample &sample,
                                                   TouchSurfaceToken landed) noexcept;

// The surface went away (its view left its window or closed): the routes
// to it are refused to their contacts' lifts. Returns how many there were.
std::size_t withdraw_touch_routes(TouchRoutes &routes, TouchSurfaceToken surface) noexcept;

} // namespace gui_forms::host::touch_detail

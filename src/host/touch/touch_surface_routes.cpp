#include "touch_surface_routes.hpp"

#include <cmath>

namespace gui_forms::host::touch_detail {

namespace {

TouchRoute *route_of(TouchRoutes &routes, std::uint32_t identity) noexcept {
  for (TouchRoute &route : routes.routes) {
    if (route.active && route.identity == identity) {
      return &route;
    }
  }
  return nullptr;
}

TouchRoute *free_route(TouchRoutes &routes) noexcept {
  for (TouchRoute &route : routes.routes) {
    if (!route.active) {
      return &route;
    }
  }
  return nullptr;
}

TouchEcho *echo_of(TouchEchoes &echoes, std::uint32_t identity) noexcept {
  for (TouchEcho &echo : echoes.echoes) {
    if (echo.known && echo.identity == identity) {
      return &echo;
    }
  }
  return nullptr;
}

// The place a new contact's echo is kept: an unused one, else the one
// lifted longest ago (a touching contact's is never taken).
TouchEcho *echo_for_new_contact(TouchEchoes &echoes) noexcept {
  TouchEcho *oldest = nullptr;
  for (TouchEcho &echo : echoes.echoes) {
    if (!echo.known) {
      return &echo;
    }
    if (echo.touching) {
      continue;
    }
    if (oldest == nullptr || echo.nanoseconds < (*oldest).nanoseconds) {
      oldest = &echo;
    }
  }
  return oldest;
}

bool within(Point point, Point origin, double distance) noexcept {
  const bool near = std::fabs(point.x - origin.x) <= distance && std::fabs(point.y - origin.y) <= distance;
  return near;
}

} // namespace

TouchSurfaceToken route_touch_sample(TouchRoutes &routes, const TouchDigitizerSample &sample,
                                     TouchSurfaceToken landed) noexcept {
  TouchRoute *const known = route_of(routes, sample.identity);
  switch (sample.action) {
  case TouchSampleAction::down: {
    if (known != nullptr) {
      // A down for a contact already followed: it keeps its route.
      return (*known).surface;
    }
    TouchRoute *const slot = free_route(routes);
    if (slot == nullptr) {
      return 0U;
    }
    (*slot).active = true;
    (*slot).identity = sample.identity;
    (*slot).surface = landed;
    return landed;
  }
  case TouchSampleAction::update:
    return known != nullptr ? (*known).surface : 0U;
  case TouchSampleAction::up:
  case TouchSampleAction::capture_lost: {
    if (known == nullptr) {
      return 0U;
    }
    const TouchSurfaceToken surface = (*known).surface;
    *known = TouchRoute{};
    return surface;
  }
  default:
    break;
  }
  // An action the routes do not know goes nowhere.
  return 0U;
}

std::size_t withdraw_touch_routes(TouchRoutes &routes, TouchSurfaceToken surface) noexcept {
  std::size_t withdrawn = 0U;
  if (surface == 0U) {
    return withdrawn;
  }
  for (TouchRoute &route : routes.routes) {
    if (route.active && route.surface == surface) {
      route.surface = 0U;
      ++withdrawn;
    }
  }
  return withdrawn;
}

void note_touch_echo(TouchEchoes &echoes, TouchSampleAction action, std::uint32_t identity, Point position,
                     std::uint64_t now_nanoseconds) noexcept {
  TouchEcho *echo = echo_of(echoes, identity);
  if (echo == nullptr) {
    if (action != TouchSampleAction::down) {
      return;
    }
    echo = echo_for_new_contact(echoes);
    if (echo == nullptr) {
      return;
    }
  }
  (*echo).known = true;
  (*echo).identity = identity;
  (*echo).touching = action == TouchSampleAction::down || action == TouchSampleAction::update;
  (*echo).position = position;
  (*echo).nanoseconds = now_nanoseconds;
}

bool touch_echoes_mouse(const TouchEchoes &echoes, Point position, std::uint64_t now_nanoseconds) noexcept {
  for (const TouchEcho &echo : echoes.echoes) {
    if (!echo.known || !within(position, echo.position, touch_mouse_echo_distance)) {
      continue;
    }
    if (echo.touching) {
      return true;
    }
    const bool recent = now_nanoseconds >= echo.nanoseconds &&
                        now_nanoseconds - echo.nanoseconds <= touch_mouse_echo_nanoseconds;
    if (recent) {
      return true;
    }
  }
  return false;
}

} // namespace gui_forms::host::touch_detail

#include "touch_surface_routes.hpp"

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
    if (known != nullptr) {
      return (*known).surface;
    }
    // A pen hovering goes where it is.
    return sample.kind == TouchContactKind::pen && !sample.in_contact ? landed : 0U;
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

} // namespace gui_forms::host::touch_detail

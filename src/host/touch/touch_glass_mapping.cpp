#include "touch_glass_mapping.hpp"

#include <cmath>

namespace gui_forms::host::touch_detail {

namespace {

bool on_display(const TouchDisplayFrame &frame, Point point) noexcept {
  const bool inside = point.x >= frame.x && point.x <= frame.x + frame.width && point.y >= frame.y &&
                      point.y <= frame.y + frame.height;
  return inside && frame.width > 0.0 && frame.height > 0.0;
}

bool same_frame(const TouchDisplayFrame &left, const TouchDisplayFrame &right) noexcept {
  return left.x == right.x && left.y == right.y && left.width == right.width && left.height == right.height;
}

// A measured scale is taken only with the display's sign and within a
// factor of four of its size; otherwise the echo was not where the
// contact was (it moved between the report and the press).
bool plausible(double measured, double seed) noexcept {
  const bool same_sign = (measured > 0.0) == (seed > 0.0);
  const double ratio = std::fabs(measured) / std::fabs(seed);
  return std::isfinite(measured) && same_sign && ratio >= 0.25 && ratio <= 4.0;
}

bool near(Point point, Point origin, double distance) noexcept {
  return std::fabs(point.x - origin.x) <= distance && std::fabs(point.y - origin.y) <= distance;
}

void add_touching(TouchDeviceMapping &mapping, std::uint32_t identity) noexcept {
  for (std::size_t index = 0U; index < mapping.touching_count; ++index) {
    if (mapping.touching[index] == identity) {
      return;
    }
  }
  if (mapping.touching_count < mapping.touching.size()) {
    mapping.touching[mapping.touching_count] = identity;
    ++mapping.touching_count;
  }
}

void remove_touching(TouchDeviceMapping &mapping, std::uint32_t identity) noexcept {
  for (std::size_t index = 0U; index < mapping.touching_count; ++index) {
    if (mapping.touching[index] == identity) {
      mapping.touching[index] = mapping.touching[mapping.touching_count - 1U];
      --mapping.touching_count;
      return;
    }
  }
}

void emit(TouchDeviceMapping &mapping, TouchMappedSamples &out, const TouchDigitizerSample &sample,
          std::uint64_t nanoseconds) noexcept {
  if (out.count >= out.samples.size()) {
    return;
  }
  TouchMappedSample &mapped = out.samples[out.count];
  mapped.sample = sample;
  mapped.placed = mapping.learning.transform.known;
  mapped.desktop = mapped.placed ? touch_glass_point(mapping.learning.transform, sample.x_fraction, sample.y_fraction)
                                 : Point{};
  mapped.nanoseconds = nanoseconds;
  ++out.count;
  if (mapping.has_primary && sample.identity == mapping.primary_identity && mapped.placed) {
    mapping.primary_placed = true;
    mapping.primary_desktop = mapped.desktop;
  }
}

void release(TouchDeviceMapping &mapping, TouchMappedSamples &out) noexcept {
  for (std::size_t index = 0U; index < mapping.held_count; ++index) {
    emit(mapping, out, mapping.held[index].sample, mapping.held[index].nanoseconds);
  }
  mapping.held_count = 0U;
  mapping.waiting = false;
}

} // namespace

Point touch_glass_point(const TouchGlassTransform &transform, double x_fraction, double y_fraction) noexcept {
  const Point point{transform.origin_x + transform.scale_x * x_fraction,
                    transform.origin_y + transform.scale_y * y_fraction};
  return point;
}

void learn_touch_glass(TouchGlassLearning &learning, const TouchGlassPair &pair,
                       std::span<const TouchDisplayFrame> displays, TouchDesktopAxis axis) noexcept {
  const TouchDisplayFrame *frame = nullptr;
  for (const TouchDisplayFrame &display : displays) {
    if (frame == nullptr && on_display(display, pair.desktop)) {
      frame = &display;
    }
  }
  TouchGlassTransform &transform = learning.transform;
  if (frame == nullptr) {
    // Between displays: only the offset is known.
    if (transform.known) {
      transform.origin_x = pair.desktop.x - transform.scale_x * pair.x_fraction;
      transform.origin_y = pair.desktop.y - transform.scale_y * pair.y_fraction;
    }
    learning.has_pair = false;
    return;
  }
  const double seed_x = (*frame).width;
  const double seed_y = axis == TouchDesktopAxis::y_up ? -(*frame).height : (*frame).height;
  const bool same = learning.has_pair && transform.known && same_frame(learning.frame, *frame);
  double scale_x = same ? transform.scale_x : seed_x;
  double scale_y = same ? transform.scale_y : seed_y;
  if (same) {
    const double travel_x = pair.x_fraction - learning.pair.x_fraction;
    const double travel_y = pair.y_fraction - learning.pair.y_fraction;
    if (std::fabs(travel_x) >= touch_glass_pair_spread && std::fabs(travel_y) >= touch_glass_pair_spread) {
      const double measured_x = (pair.desktop.x - learning.pair.desktop.x) / travel_x;
      const double measured_y = (pair.desktop.y - learning.pair.desktop.y) / travel_y;
      if (plausible(measured_x, seed_x) && plausible(measured_y, seed_y)) {
        scale_x = measured_x;
        scale_y = measured_y;
      }
    }
  }
  transform.known = true;
  transform.scale_x = scale_x;
  transform.scale_y = scale_y;
  transform.origin_x = pair.desktop.x - scale_x * pair.x_fraction;
  transform.origin_y = pair.desktop.y - scale_y * pair.y_fraction;
  learning.has_pair = true;
  learning.pair = pair;
  learning.frame = *frame;
}

TouchMappedSamples map_touch_samples(TouchDeviceMapping &mapping, const TouchDigitizerSamples &samples,
                                     std::uint64_t now_nanoseconds) noexcept {
  TouchMappedSamples out{};
  const std::size_t count = samples.count < samples.samples.size() ? samples.count : samples.samples.size();
  for (std::size_t index = 0U; index < count; ++index) {
    const TouchDigitizerSample &sample = samples.samples[index];
    const bool lands = sample.action == TouchSampleAction::down && sample.in_contact;
    const bool ends = sample.action == TouchSampleAction::up || sample.action == TouchSampleAction::capture_lost;
    if (lands && mapping.touching_count == 0U) {
      // The primary: the contact the system's pointer follows.
      mapping.has_primary = true;
      mapping.primary_touching = true;
      mapping.primary_identity = sample.identity;
      mapping.primary_down_x = sample.x_fraction;
      mapping.primary_down_y = sample.y_fraction;
      mapping.primary_placed = false;
      mapping.primary_paired = false;
      mapping.primary_nanoseconds = now_nanoseconds;
      if (!mapping.waiting) {
        mapping.waiting = true;
        mapping.waiting_since = now_nanoseconds;
      }
    }
    if (lands) {
      add_touching(mapping, sample.identity);
    } else if (ends) {
      remove_touching(mapping, sample.identity);
    }
    if (mapping.has_primary && sample.identity == mapping.primary_identity) {
      mapping.primary_nanoseconds = now_nanoseconds;
      if (ends) {
        mapping.primary_touching = false;
      }
    }
    if (mapping.waiting) {
      if (mapping.held_count < mapping.held.size()) {
        mapping.held[mapping.held_count].sample = sample;
        mapping.held[mapping.held_count].nanoseconds = now_nanoseconds;
        ++mapping.held_count;
        continue;
      }
      // Too many to hold: released by what is known.
      release(mapping, out);
    }
    emit(mapping, out, sample, now_nanoseconds);
  }
  return out;
}

TouchMappedSamples touch_mapping_echo(TouchDeviceMapping &mapping, Point desktop,
                                      std::span<const TouchDisplayFrame> displays, TouchDesktopAxis axis,
                                      std::uint64_t now_nanoseconds) noexcept {
  TouchMappedSamples out{};
  const bool recent = now_nanoseconds >= mapping.primary_nanoseconds &&
                      now_nanoseconds - mapping.primary_nanoseconds <= touch_mouse_echo_nanoseconds;
  const bool expected = mapping.waiting || mapping.primary_touching || recent;
  if (!mapping.has_primary || mapping.primary_paired || !expected) {
    return out;
  }
  TouchGlassPair pair{};
  pair.x_fraction = mapping.primary_down_x;
  pair.y_fraction = mapping.primary_down_y;
  pair.desktop = desktop;
  learn_touch_glass(mapping.learning, pair, displays, axis);
  mapping.primary_paired = true;
  if (mapping.waiting) {
    release(mapping, out);
  }
  return out;
}

TouchMappedSamples touch_mapping_wait_elapsed(TouchDeviceMapping &mapping, std::uint64_t now_nanoseconds) noexcept {
  TouchMappedSamples out{};
  const std::optional<std::uint64_t> deadline = touch_mapping_deadline(mapping);
  if (deadline.has_value() && now_nanoseconds >= *deadline) {
    release(mapping, out);
  }
  return out;
}

std::optional<std::uint64_t> touch_mapping_deadline(const TouchDeviceMapping &mapping) noexcept {
  if (!mapping.waiting) {
    return std::nullopt;
  }
  return mapping.waiting_since + touch_echo_wait_nanoseconds;
}

bool touch_mapping_expects_echo(const TouchDeviceMapping &mapping) noexcept {
  return mapping.waiting || mapping.primary_touching;
}

bool touch_mapping_echoes_mouse(const TouchDeviceMapping &mapping, Point desktop,
                                std::uint64_t now_nanoseconds) noexcept {
  if (touch_mapping_expects_echo(mapping)) {
    return true;
  }
  if (!mapping.has_primary || !mapping.primary_placed) {
    return false;
  }
  const bool recent = now_nanoseconds >= mapping.primary_nanoseconds &&
                      now_nanoseconds - mapping.primary_nanoseconds <= touch_mouse_echo_nanoseconds;
  return recent && near(desktop, mapping.primary_desktop, touch_mouse_echo_distance);
}

} // namespace gui_forms::host::touch_detail

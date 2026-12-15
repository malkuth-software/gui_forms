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
      // index: index < touching_count, the loop's test, so touching_count > 0.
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
  if (sample.kind == TouchContactKind::pen && !sample.in_contact && sample.action == TouchSampleAction::update) {
    mapping.hover_known = true;
    mapping.hover_placed = mapped.placed;
    mapping.hover_desktop = mapped.desktop;
    mapping.hover_nanoseconds = nanoseconds;
  }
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

void keep_pair(TouchGlassLearning &learning, const TouchGlassPair &pair) noexcept {
  if (learning.pair_count == learning.pairs.size()) {
    for (std::size_t index = 1U; index < learning.pairs.size(); ++index) {
      // index: index runs from 1 below pairs.size().
      learning.pairs[index - 1U] = learning.pairs[index];
    }
    --learning.pair_count;
  }
  learning.pairs[learning.pair_count] = pair;
  ++learning.pair_count;
}

// The least-squares affine transform through the kept pairs; false (the
// transform unchanged) with fewer than three or pairs too nearly collinear.
bool fit_affine(const TouchGlassLearning &learning, TouchGlassTransform &transform) noexcept {
  const std::size_t count = learning.pair_count;
  if (count < 3U) {
    return false;
  }
  const double n = static_cast<double>(count);
  double mean_x = 0.0;
  double mean_y = 0.0;
  double mean_dx = 0.0;
  double mean_dy = 0.0;
  for (std::size_t index = 0U; index < count; ++index) {
    const TouchGlassPair &pair = learning.pairs[index];
    mean_x += pair.x_fraction / n;
    mean_y += pair.y_fraction / n;
    mean_dx += pair.desktop.x / n;
    mean_dy += pair.desktop.y / n;
  }
  double sxx = 0.0;
  double syy = 0.0;
  double sxy = 0.0;
  double sx_dx = 0.0;
  double sy_dx = 0.0;
  double sx_dy = 0.0;
  double sy_dy = 0.0;
  for (std::size_t index = 0U; index < count; ++index) {
    const TouchGlassPair &pair = learning.pairs[index];
    const double a = pair.x_fraction - mean_x;
    const double b = pair.y_fraction - mean_y;
    const double dx = pair.desktop.x - mean_dx;
    const double dy = pair.desktop.y - mean_dy;
    sxx += a * a;
    syy += b * b;
    sxy += a * b;
    sx_dx += a * dx;
    sy_dx += b * dx;
    sx_dy += a * dy;
    sy_dy += b * dy;
  }
  const double determinant = sxx * syy - sxy * sxy;
  if (!(determinant > 0.0) || std::sqrt(determinant) / n < touch_glass_fit_spread) {
    return false;
  }
  TouchGlassTransform fitted{};
  fitted.known = true;
  fitted.affine = true;
  fitted.x_from_x = (syy * sx_dx - sxy * sy_dx) / determinant;
  fitted.x_from_y = (sxx * sy_dx - sxy * sx_dx) / determinant;
  fitted.y_from_x = (syy * sx_dy - sxy * sy_dy) / determinant;
  fitted.y_from_y = (sxx * sy_dy - sxy * sx_dy) / determinant;
  fitted.x_offset = mean_dx - fitted.x_from_x * mean_x - fitted.x_from_y * mean_y;
  fitted.y_offset = mean_dy - fitted.y_from_x * mean_x - fitted.y_from_y * mean_y;
  const bool finite = std::isfinite(fitted.x_from_x) && std::isfinite(fitted.x_from_y) &&
                      std::isfinite(fitted.y_from_x) && std::isfinite(fitted.y_from_y) &&
                      std::isfinite(fitted.x_offset) && std::isfinite(fitted.y_offset);
  if (!finite) {
    return false;
  }
  transform = fitted;
  return true;
}

// Translation and scale: the display's size, or what the newest pair and
// the latest earlier pair apart from it on both axes measure; the newest
// pair placed exactly.
void fit_scale(const TouchGlassLearning &learning, TouchDesktopAxis axis, TouchGlassTransform &transform) noexcept {
  const TouchDisplayFrame &frame = learning.frame;
  const double seed_x = frame.width;
  const double seed_y = axis == TouchDesktopAxis::y_up ? -frame.height : frame.height;
  double scale_x = seed_x;
  double scale_y = seed_y;
  // index: pair_count > 0: the caller returns on an empty learning first.
  const TouchGlassPair &newest = learning.pairs[learning.pair_count - 1U];
  bool measured = false;
  for (std::size_t index = learning.pair_count - 1U; index > 0U && !measured; --index) {
    // index: 0 < index < pair_count, the loop's test.
    const TouchGlassPair &earlier = learning.pairs[index - 1U];
    const double travel_x = newest.x_fraction - earlier.x_fraction;
    const double travel_y = newest.y_fraction - earlier.y_fraction;
    if (std::fabs(travel_x) < touch_glass_pair_spread || std::fabs(travel_y) < touch_glass_pair_spread) {
      continue;
    }
    const double measured_x = (newest.desktop.x - earlier.desktop.x) / travel_x;
    const double measured_y = (newest.desktop.y - earlier.desktop.y) / travel_y;
    if (plausible(measured_x, seed_x) && plausible(measured_y, seed_y)) {
      scale_x = measured_x;
      scale_y = measured_y;
      measured = true;
    }
  }
  transform = TouchGlassTransform{};
  transform.known = true;
  transform.x_from_x = scale_x;
  transform.y_from_y = scale_y;
  transform.x_offset = newest.desktop.x - scale_x * newest.x_fraction;
  transform.y_offset = newest.desktop.y - scale_y * newest.y_fraction;
}

} // namespace

Point touch_glass_point(const TouchGlassTransform &transform, double x_fraction, double y_fraction) noexcept {
  const double x = transform.x_from_x * x_fraction + transform.x_from_y * y_fraction + transform.x_offset;
  const double y = transform.y_from_x * x_fraction + transform.y_from_y * y_fraction + transform.y_offset;
  const Point point{x, y};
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
    // Between displays: the known transform is moved to put the pair
    // exactly, and the pair is not kept.
    if (transform.known) {
      const Point predicted = touch_glass_point(transform, pair.x_fraction, pair.y_fraction);
      transform.x_offset += pair.desktop.x - predicted.x;
      transform.y_offset += pair.desktop.y - predicted.y;
    }
    return;
  }
  if (learning.pair_count == 0U || !same_frame(learning.frame, *frame)) {
    // Another display than the last pairs': the history starts again.
    learning.pair_count = 0U;
    learning.frame = *frame;
  }
  keep_pair(learning, pair);
  if (fit_affine(learning, transform)) {
    return;
  }
  fit_scale(learning, axis, transform);
}

TouchMappedSamples map_touch_samples(TouchDeviceMapping &mapping, const TouchDigitizerSamples &samples,
                                     std::uint64_t now_nanoseconds) noexcept {
  TouchMappedSamples out{};
  note_touch_report(mapping, now_nanoseconds);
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
  const bool hovering = mapping.hover_known && now_nanoseconds >= mapping.hover_nanoseconds &&
                        now_nanoseconds - mapping.hover_nanoseconds <= touch_mouse_echo_nanoseconds;
  if (hovering && (!mapping.hover_placed || near(desktop, mapping.hover_desktop, touch_mouse_echo_distance))) {
    return true;
  }
  if (!mapping.has_primary || !mapping.primary_placed) {
    return false;
  }
  const bool recent = now_nanoseconds >= mapping.primary_nanoseconds &&
                      now_nanoseconds - mapping.primary_nanoseconds <= touch_mouse_echo_nanoseconds;
  return recent && near(desktop, mapping.primary_desktop, touch_mouse_echo_distance);
}

void note_touch_report(TouchDeviceMapping &mapping, std::uint64_t now_nanoseconds) noexcept {
  mapping.reported = true;
  mapping.last_report_nanoseconds = now_nanoseconds;
}

bool touch_press_may_echo(const TouchDeviceMapping &mapping, Point desktop, std::uint64_t now_nanoseconds) noexcept {
  const TouchGlassTransform &transform = mapping.learning.transform;
  if (!transform.known) {
    const bool recent = mapping.reported && now_nanoseconds >= mapping.last_report_nanoseconds &&
                        now_nanoseconds - mapping.last_report_nanoseconds <= touch_device_active_nanoseconds;
    return recent;
  }
  // The press on the glass: the transform inverted.
  const double determinant = transform.x_from_x * transform.y_from_y - transform.x_from_y * transform.y_from_x;
  if (!(std::fabs(determinant) > 1e-9)) {
    return false;
  }
  const double dx = desktop.x - transform.x_offset;
  const double dy = desktop.y - transform.y_offset;
  const double x = (transform.y_from_y * dx - transform.x_from_y * dy) / determinant;
  const double y = (transform.x_from_x * dy - transform.y_from_x * dx) / determinant;
  const double low = -touch_press_area_margin;
  const double high = 1.0 + touch_press_area_margin;
  return x >= low && x <= high && y >= low && y <= high;
}

void hold_touch_press(TouchPressWait &wait, Point desktop, std::uint64_t now_nanoseconds) noexcept {
  wait.pending = true;
  wait.desktop = desktop;
  wait.since = now_nanoseconds;
}

std::optional<Point> claim_touch_press(TouchPressWait &wait, std::uint64_t now_nanoseconds) noexcept {
  if (!wait.pending || now_nanoseconds < wait.since || now_nanoseconds - wait.since > touch_echo_wait_nanoseconds) {
    return std::nullopt;
  }
  wait.pending = false;
  return wait.desktop;
}

bool touch_press_elapsed(TouchPressWait &wait, std::uint64_t now_nanoseconds) noexcept {
  const std::optional<std::uint64_t> deadline = touch_press_deadline(wait);
  if (!deadline.has_value() || now_nanoseconds < *deadline) {
    return false;
  }
  wait.pending = false;
  return true;
}

std::optional<std::uint64_t> touch_press_deadline(const TouchPressWait &wait) noexcept {
  if (!wait.pending) {
    return std::nullopt;
  }
  return wait.since + touch_echo_wait_nanoseconds;
}

} // namespace gui_forms::host::touch_detail

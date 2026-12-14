#include "touch_digitizer.hpp"

#include <algorithm>
#include <cmath>

namespace gui_forms::host::touch_detail {

namespace {

// The WaveShare 7-inch HDMI LCD (C), USB WS170120 (D-WAV, 0x0EEF:0x0005):
// one finger a report, ID 1, ten bytes: tip (bit 0), contact ID,
// pressure, X, Y, scan time, contact count; 1280 x 800 logical units over
// a 1280 x 800 display. Its display's EDID codes, read from the panel's
// EDID on a Linux host (/sys/class/drm/<connector>/edid): manufacturer ID
// bytes 04 81, 0x0481 (PNP "ADA"), and product code bytes 04 00
// (little-endian), 0x0004; as CGDisplayVendorNumber and
// CGDisplayModelNumber report them.
constexpr std::array<TouchDigitizerLayout, 1> touch_digitizer_layouts{{
    {.vendor_id = 0x0EEFU,
     .product_id = 0x0005U,
     .report_id = 1U,
     .length = 10U,
     .tip_offset = 0U,
     .tip_mask = 0x01U,
     .contact_offset = 1U,
     .x_offset = 3U,
     .y_offset = 5U,
     .count_offset = 9U,
     .x_maximum = 1280U,
     .y_maximum = 800U,
     .display_vendor = 0x0481U,
     .display_model = 0x0004U,
     .panel_width = 1280U,
     .panel_height = 800U},
}};

std::uint32_t little_endian_16(std::span<const std::uint8_t> bytes, std::size_t offset) noexcept {
  const std::uint32_t low = bytes[offset];
  const std::uint32_t high = bytes[offset + 1U];
  const std::uint32_t value = low | (high << 8U);
  return value;
}

double fraction_of(std::uint32_t value, std::uint32_t maximum) noexcept {
  const double fraction = static_cast<double>(value) / static_cast<double>(maximum);
  return std::clamp(fraction, 0.0, 1.0);
}

TouchDigitizerContact *followed(TouchDigitizerContacts &contacts, std::uint32_t device_contact) noexcept {
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (contact.active && contact.device_contact == device_contact) {
      return &contact;
    }
  }
  return nullptr;
}

TouchDigitizerContact *free_slot(TouchDigitizerContacts &contacts) noexcept {
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (!contact.active) {
      return &contact;
    }
  }
  return nullptr;
}

void push(TouchDigitizerSamples &samples, TouchSampleAction action, const TouchDigitizerContact &contact) noexcept {
  if (samples.count >= samples.samples.size()) {
    return;
  }
  TouchDigitizerSample &sample = samples.samples[samples.count];
  sample.action = action;
  sample.identity = contact.identity;
  sample.x_fraction = contact.x_fraction;
  sample.y_fraction = contact.y_fraction;
  ++samples.count;
}

// A new scan begins: the contacts the last scan did not name end as lost,
// and every contact waits to be named again.
void begin_scan(TouchDigitizerContacts &contacts, TouchDigitizerSamples &samples) noexcept {
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (!contact.active) {
      continue;
    }
    if (contacts.scanning && !contact.reported) {
      push(samples, TouchSampleAction::capture_lost, contact);
      contact = TouchDigitizerContact{};
      continue;
    }
    contact.reported = false;
  }
  contacts.scanning = true;
}

bool same_extent(double value, std::uint32_t pixels) noexcept {
  const bool same = std::fabs(value - static_cast<double>(pixels)) < 0.5;
  return same;
}

bool meets(const TouchDisplayCandidate &display, TouchDisplayRule rule, const TouchDigitizerLayout &layout,
           std::uint32_t device_vendor, std::uint32_t device_product) noexcept {
  switch (rule) {
  case TouchDisplayRule::layout_edid:
    return layout.display_vendor != 0U && display.edid_vendor == layout.display_vendor &&
           display.edid_model == layout.display_model;
  case TouchDisplayRule::device_edid:
    return device_vendor != 0U && display.edid_vendor == device_vendor && display.edid_model == device_product;
  case TouchDisplayRule::resolution: {
    const bool in_points = same_extent(display.width_points, layout.panel_width) &&
                           same_extent(display.height_points, layout.panel_height);
    const bool in_pixels = same_extent(display.width_pixels, layout.panel_width) &&
                           same_extent(display.height_pixels, layout.panel_height);
    return in_points || in_pixels;
  }
  case TouchDisplayRule::none:
  default:
    break;
  }
  return false;
}

} // namespace

TouchDisplayMatch match_touch_panel_display(const TouchDigitizerLayout &layout, std::uint32_t device_vendor,
                                            std::uint32_t device_product,
                                            std::span<const TouchDisplayCandidate> displays) noexcept {
  constexpr std::array<TouchDisplayRule, 3> rules{TouchDisplayRule::layout_edid, TouchDisplayRule::device_edid,
                                                  TouchDisplayRule::resolution};
  for (const TouchDisplayRule rule : rules) {
    std::size_t found = 0U;
    std::size_t index = 0U;
    for (std::size_t candidate = 0U; candidate < displays.size(); ++candidate) {
      if (meets(displays[candidate], rule, layout, device_vendor, device_product)) {
        ++found;
        index = candidate;
      }
    }
    if (found == 1U) {
      TouchDisplayMatch match{};
      match.rule = rule;
      match.index = index;
      return match;
    }
  }
  return TouchDisplayMatch{};
}

const char *touch_display_rule_name(TouchDisplayRule rule) noexcept {
  switch (rule) {
  case TouchDisplayRule::layout_edid:
    return "the panel's EDID codes";
  case TouchDisplayRule::device_edid:
    return "the digitizer's USB identities as EDID codes";
  case TouchDisplayRule::resolution:
    return "the panel's resolution (the only display of that size)";
  case TouchDisplayRule::none:
  default:
    break;
  }
  return "no rule";
}

std::span<const TouchDigitizerLayout> known_touch_digitizer_layouts() noexcept {
  const std::span<const TouchDigitizerLayout> layouts{touch_digitizer_layouts};
  return layouts;
}

const TouchDigitizerLayout *touch_digitizer_layout_for(std::uint32_t vendor_id, std::uint32_t product_id) noexcept {
  for (const TouchDigitizerLayout &layout : touch_digitizer_layouts) {
    if (layout.vendor_id == vendor_id && layout.product_id == product_id) {
      return &layout;
    }
  }
  return nullptr;
}

std::optional<TouchDigitizerReport> read_touch_digitizer_report(const TouchDigitizerLayout &layout,
                                                                std::uint32_t report_id,
                                                                std::span<const std::uint8_t> bytes) noexcept {
  if (report_id != layout.report_id || layout.x_maximum == 0U || layout.y_maximum == 0U) {
    return std::nullopt;
  }
  // Some paths hand the report with its ID byte first.
  std::span<const std::uint8_t> payload = bytes;
  if (payload.size() == layout.length + 1U && payload[0] == layout.report_id) {
    payload = payload.subspan(1U);
  }
  if (payload.size() != layout.length) {
    return std::nullopt;
  }
  const std::size_t last_offset =
      std::max({layout.tip_offset, layout.contact_offset, layout.x_offset + 1U, layout.y_offset + 1U,
                layout.count_offset});
  if (last_offset >= payload.size()) {
    return std::nullopt;
  }
  TouchDigitizerReport report{};
  report.tip = (payload[layout.tip_offset] & layout.tip_mask) != 0U;
  report.device_contact = payload[layout.contact_offset];
  report.x = little_endian_16(payload, layout.x_offset);
  report.y = little_endian_16(payload, layout.y_offset);
  report.contact_count = payload[layout.count_offset];
  return report;
}

TouchDigitizerSamples touch_digitizer_report(TouchDigitizerContacts &contacts, const TouchDigitizerLayout &layout,
                                             const TouchDigitizerReport &report) noexcept {
  TouchDigitizerSamples samples{};
  if (layout.x_maximum == 0U || layout.y_maximum == 0U) {
    return samples;
  }
  if (report.contact_count > 0U && contacts.scan_remaining == 0U) {
    begin_scan(contacts, samples);
    contacts.scan_remaining = report.contact_count;
  }
  if (contacts.scan_remaining > 0U) {
    --contacts.scan_remaining;
  }
  const double x = fraction_of(report.x, layout.x_maximum);
  const double y = fraction_of(report.y, layout.y_maximum);
  TouchDigitizerContact *const known = followed(contacts, report.device_contact);
  if (known != nullptr) {
    TouchDigitizerContact &contact = *known;
    contact.reported = true;
    contact.x_fraction = x;
    contact.y_fraction = y;
    if (report.tip) {
      push(samples, TouchSampleAction::update, contact);
      return samples;
    }
    push(samples, TouchSampleAction::up, contact);
    contact = TouchDigitizerContact{};
    return samples;
  }
  // No tip on a contact not followed: a lift already ended, or a finger
  // that landed while the panel was not read.
  if (!report.tip) {
    return samples;
  }
  TouchDigitizerContact *const slot = free_slot(contacts);
  if (slot == nullptr || contacts.next_identity > contact_identity_mask) {
    // An eleventh finger, or the identities are spent: not taken.
    return samples;
  }
  TouchDigitizerContact &contact = *slot;
  contact = TouchDigitizerContact{};
  contact.active = true;
  contact.device_contact = report.device_contact;
  contact.identity = contacts.next_identity;
  contact.x_fraction = x;
  contact.y_fraction = y;
  contact.reported = true;
  ++contacts.next_identity;
  push(samples, TouchSampleAction::down, contact);
  return samples;
}

TouchDigitizerSamples touch_digitizer_lost(TouchDigitizerContacts &contacts) noexcept {
  TouchDigitizerSamples samples{};
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (contact.active) {
      push(samples, TouchSampleAction::capture_lost, contact);
      contact = TouchDigitizerContact{};
    }
  }
  contacts.scanning = false;
  contacts.scan_remaining = 0U;
  return samples;
}

} // namespace gui_forms::host::touch_detail

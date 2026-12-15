#include "touch_digitizer.hpp"

#include <algorithm>

namespace gui_forms::host::touch_detail {

namespace {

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

void push(TouchDigitizerSamples &samples, const TouchDigitizerSample &sample) noexcept {
  if (samples.count >= samples.samples.size()) {
    return;
  }
  samples.samples[samples.count] = sample;
  ++samples.count;
}

void push_contact(TouchDigitizerSamples &samples, TouchSampleAction action,
                  const TouchDigitizerContact &contact) noexcept {
  TouchDigitizerSample sample{};
  sample.action = action;
  sample.identity = contact.identity;
  sample.kind = TouchContactKind::touch;
  sample.in_contact = action == TouchSampleAction::down || action == TouchSampleAction::update;
  sample.x_fraction = contact.x_fraction;
  sample.y_fraction = contact.y_fraction;
  push(samples, sample);
}

void push_pen(TouchDigitizerSamples &samples, TouchSampleAction action, const TouchDigitizerPen &pen,
              bool in_contact, bool barrel) noexcept {
  TouchDigitizerSample sample{};
  sample.action = action;
  sample.identity = pen.identity;
  sample.kind = TouchContactKind::pen;
  sample.in_contact = in_contact;
  sample.barrel = barrel;
  sample.x_fraction = pen.x_fraction;
  sample.y_fraction = pen.y_fraction;
  push(samples, sample);
}

// The next identity, or 0 when they are spent.
std::uint32_t issue(TouchIdentities &identities) noexcept {
  if (identities.next == 0U || identities.next > contact_identity_mask) {
    return 0U;
  }
  const std::uint32_t identity = identities.next;
  ++identities.next;
  return identity;
}

// A new scan begins: the contacts the last scan did not name end as lost,
// and every contact waits to be named again.
void begin_scan(TouchDigitizerContacts &contacts, TouchDigitizerSamples &samples) noexcept {
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (!contact.active) {
      continue;
    }
    if (contacts.scanning && !contact.reported) {
      push_contact(samples, TouchSampleAction::capture_lost, contact);
      contact = TouchDigitizerContact{};
      continue;
    }
    contact.reported = false;
  }
  contacts.scanning = true;
}

void finger_slot(TouchDigitizerContacts &contacts, TouchIdentities &identities, TouchDigitizerSamples &samples,
                 const TouchFingerReading &slot) noexcept {
  TouchDigitizerContact *const known = followed(contacts, slot.device_contact);
  if (known != nullptr) {
    TouchDigitizerContact &contact = *known;
    contact.reported = true;
    contact.x_fraction = slot.x_fraction;
    contact.y_fraction = slot.y_fraction;
    if (!slot.confident) {
      // A palm: the contact is taken as not having happened.
      push_contact(samples, TouchSampleAction::capture_lost, contact);
      contact = TouchDigitizerContact{};
      return;
    }
    if (slot.tip) {
      push_contact(samples, TouchSampleAction::update, contact);
      return;
    }
    push_contact(samples, TouchSampleAction::up, contact);
    contact = TouchDigitizerContact{};
    return;
  }
  // No tip on a contact not followed: a lift already ended, padding, or a
  // finger that landed while the device was not read. A palm is not taken.
  if (!slot.tip || !slot.confident) {
    return;
  }
  TouchDigitizerContact *const free = free_slot(contacts);
  if (free == nullptr) {
    return;
  }
  const std::uint32_t identity = issue(identities);
  if (identity == 0U) {
    return;
  }
  TouchDigitizerContact &contact = *free;
  contact = TouchDigitizerContact{};
  contact.active = true;
  contact.device_contact = slot.device_contact;
  contact.identity = identity;
  contact.x_fraction = slot.x_fraction;
  contact.y_fraction = slot.y_fraction;
  contact.reported = true;
  push_contact(samples, TouchSampleAction::down, contact);
}

void pen_report(TouchDigitizerContacts &contacts, TouchIdentities &identities, TouchDigitizerSamples &samples,
                const TouchPenReading &reading) noexcept {
  TouchDigitizerPen &pen = contacts.pen;
  if (!reading.in_range && !reading.tip) {
    if (pen.in_range && pen.tip) {
      pen.x_fraction = reading.x_fraction;
      pen.y_fraction = reading.y_fraction;
      push_pen(samples, TouchSampleAction::up, pen, false, false);
    }
    pen = TouchDigitizerPen{};
    return;
  }
  if (!pen.in_range) {
    const std::uint32_t identity = issue(identities);
    if (identity == 0U) {
      return;
    }
    pen = TouchDigitizerPen{};
    pen.in_range = true;
    pen.identity = identity;
  }
  pen.x_fraction = reading.x_fraction;
  pen.y_fraction = reading.y_fraction;
  if (reading.tip && !pen.tip) {
    push_pen(samples, TouchSampleAction::down, pen, true, reading.barrel);
  } else if (!reading.tip && pen.tip) {
    push_pen(samples, TouchSampleAction::up, pen, false, false);
  } else {
    // Touching it moves; hovering it moves the pointer with no button.
    push_pen(samples, TouchSampleAction::update, pen, reading.tip, false);
  }
  pen.tip = reading.tip;
}

// The report's data without its ID byte, as long as `length_bits` needs;
// empty when too short.
// lifetimebound: none, the result is a piece of `bytes`, which borrows the caller's report; the descriptor is only read
std::span<const std::uint8_t> report_data(const TouchDigitizerDescriptor &descriptor, std::uint32_t report_id,
                                          std::uint32_t length_bits, std::span<const std::uint8_t> bytes) noexcept {
  std::span<const std::uint8_t> data = bytes;
  const std::size_t needed = (static_cast<std::size_t>(length_bits) + 7U) / 8U;
  if (descriptor.report_ids && !data.empty() && data[0] == report_id && data.size() >= needed + 1U) {
    data = data.subspan(1U);
  }
  if (data.size() < needed) {
    return {};
  }
  return data;
}

std::optional<TouchDigitizerReading> read_touch_slots(const TouchDigitizerDescriptor &descriptor,
                                                      const TouchReportLayout &layout,
                                                      std::span<const std::uint8_t> bytes) noexcept {
  const std::span<const std::uint8_t> data = report_data(descriptor, layout.report_id, layout.length_bits, bytes);
  if (data.empty()) {
    return std::nullopt;
  }
  TouchDigitizerReading reading{};
  reading.kind = TouchReadingKind::touch;
  const std::size_t slots = std::min(layout.fingers.size(), reading.slots.size());
  for (std::size_t index = 0U; index < slots; ++index) {
    const TouchFingerFields &fields = layout.fingers[index];
    const std::optional<double> x = read_hid_fraction(fields.x, data);
    const std::optional<double> y = read_hid_fraction(fields.y, data);
    if (!x.has_value() || !y.has_value()) {
      return std::nullopt;
    }
    TouchFingerReading &slot = reading.slots[index];
    slot.tip = read_hid_flag(fields.tip, data);
    slot.confident = fields.confidence.declared() ? read_hid_flag(fields.confidence, data) : true;
    slot.device_contact = static_cast<std::uint32_t>(index);
    if (fields.contact.declared()) {
      const std::optional<std::int64_t> contact = read_hid_field(fields.contact, data);
      if (contact.has_value() && *contact >= 0) {
        slot.device_contact = static_cast<std::uint32_t>(*contact);
      }
    }
    slot.x_fraction = *x;
    slot.y_fraction = *y;
  }
  reading.slot_count = slots;
  if (layout.contact_count.declared()) {
    const std::optional<std::int64_t> count = read_hid_field(layout.contact_count, data);
    reading.counted = count.has_value();
    reading.contact_count = count.has_value() && *count > 0 ? static_cast<std::uint32_t>(*count) : 0U;
  }
  return reading;
}

std::optional<TouchDigitizerReading> read_pen(const TouchDigitizerDescriptor &descriptor,
                                              const TouchPenLayout &layout,
                                              std::span<const std::uint8_t> bytes) noexcept {
  const std::span<const std::uint8_t> data = report_data(descriptor, layout.report_id, layout.length_bits, bytes);
  if (data.empty()) {
    return std::nullopt;
  }
  const TouchPenFields &fields = layout.fields;
  const std::optional<double> x = read_hid_fraction(fields.x, data);
  const std::optional<double> y = read_hid_fraction(fields.y, data);
  if (!x.has_value() || !y.has_value()) {
    return std::nullopt;
  }
  TouchDigitizerReading reading{};
  reading.kind = TouchReadingKind::pen;
  TouchPenReading &pen = reading.pen;
  pen.tip = read_hid_flag(fields.tip, data);
  pen.in_range = fields.in_range.declared() ? read_hid_flag(fields.in_range, data) : pen.tip;
  pen.barrel = read_hid_flag(fields.barrel, data);
  pen.x_fraction = *x;
  pen.y_fraction = *y;
  return reading;
}

} // namespace

std::optional<TouchDigitizerReading> read_touch_report(const TouchDigitizerDescriptor &descriptor,
                                                       std::uint32_t report_id,
                                                       std::span<const std::uint8_t> bytes) noexcept {
  // A device without report IDs has one input report, ID 0 here.
  const std::uint32_t id = descriptor.report_ids ? report_id : 0U;
  for (const TouchReportLayout &layout : descriptor.touch_reports) {
    if (layout.report_id == id) {
      return read_touch_slots(descriptor, layout, bytes);
    }
  }
  for (const TouchPenLayout &layout : descriptor.pens) {
    if (layout.report_id == id) {
      return read_pen(descriptor, layout, bytes);
    }
  }
  return std::nullopt;
}

TouchDigitizerSamples touch_digitizer_report(TouchDigitizerContacts &contacts, TouchIdentities &identities,
                                             const TouchDigitizerReading &reading) noexcept {
  TouchDigitizerSamples samples{};
  if (reading.kind == TouchReadingKind::pen) {
    pen_report(contacts, identities, samples, reading.pen);
    return samples;
  }
  std::size_t valid = std::min(reading.slot_count, reading.slots.size());
  if (reading.counted) {
    if (reading.contact_count > 0U && contacts.scan_remaining == 0U) {
      begin_scan(contacts, samples);
      contacts.scan_remaining = reading.contact_count;
    }
    // The slots the scan still owes are valid; the rest are padding. A
    // report with a zero count outside a scan holds none.
    valid = std::min<std::size_t>(valid, contacts.scan_remaining);
    contacts.scan_remaining -= static_cast<std::uint32_t>(valid);
  }
  for (std::size_t index = 0U; index < valid; ++index) {
    finger_slot(contacts, identities, samples, reading.slots[index]);
  }
  return samples;
}

TouchDigitizerSamples touch_digitizer_lost(TouchDigitizerContacts &contacts) noexcept {
  TouchDigitizerSamples samples{};
  for (TouchDigitizerContact &contact : contacts.contacts) {
    if (contact.active) {
      push_contact(samples, TouchSampleAction::capture_lost, contact);
      contact = TouchDigitizerContact{};
    }
  }
  if (contacts.pen.in_range && contacts.pen.tip) {
    push_pen(samples, TouchSampleAction::capture_lost, contacts.pen, false, false);
  }
  contacts.pen = TouchDigitizerPen{};
  contacts.scanning = false;
  contacts.scan_remaining = 0U;
  return samples;
}

} // namespace gui_forms::host::touch_detail

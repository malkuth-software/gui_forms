#pragma once
// A HID touch screen's (and pen's) reports as touch rule samples, for a
// host whose platform hands it the device rather than its contacts: macOS,
// where a touch screen is no AppKit input (AppKit's NSTouch is a
// trackpad's, another source) and the host reads the device itself
// through IOKit's HID manager (src/surface/macos/view/
// macos_touch_source.mm). Windows (WM_POINTER), X11 (XI2 touch) and
// Wayland (wl_touch) are given contacts by the platform and never use this.
//
// Reports are read by the layout the device's own descriptor declares
// (touch_hid_descriptor.hpp); no panel is known by name. A report carries
// one contact slot or several, and its Contact Count, where declared, says
// how many slots the scan holds: in hybrid mode a scan's first report
// carries the count and its later reports zero, each with its own slots;
// in parallel mode one report carries the whole scan, its first `count`
// slots valid and the rest padding. Both are one rule: a report with a
// count begins a scan of that many slots once the last scan is complete,
// and each report's slots, up to what the scan still owes, are read. A
// report with no count field is a scan of its own slots.
//
// The device reuses its Contact Identifiers after a lift (a finger with
// none is known by its slot); these rules give each contact a GUI.Forms
// contact identity when it lands, never reused, from one counter shared by
// every device of the process (TouchIdentities), so two touch screens'
// contacts never share one. A contact a whole scan leaves out without a
// lift (a lost report, or a device that drops lifted fingers) ends as
// lost; a contact reported with Confidence cleared (a palm) ends as lost
// too, and a palm landing is not taken.
//
// A pen is one contact while in range: an identity of its own when it
// comes in range, its tip a down and an up, hovering an update out of
// contact (the shared rules move the pointer with no button), its Barrel
// Switch the secondary press at the tip's down.
//
// Plain values in, no platform headers (gui_forms_touch_sources_tests).
#include "touch_contact_rules.hpp"
#include "touch_hid_descriptor.hpp"

#include <stxlib/inline_vector.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gui_forms::host::touch_detail {

// The contacts one device follows at once; another finger is ignored
// until one lifts.
inline constexpr std::size_t touch_digitizer_contact_capacity = 10;

// The contact identities the process has issued, shared by every device:
// past contact_identity_mask no contact is taken (spent, never wrapped).
struct TouchIdentities final {
  std::uint32_t next{1U};
};

// One finger slot as a report gives it.
struct TouchFingerReading final {
  bool tip{};
  // Confidence, true where the descriptor declares none.
  bool confident{true};
  // The device's Contact Identifier, or the slot's index without one.
  std::uint32_t device_contact{};
  // Fractions of the logical ranges, from the range's minimum.
  double x_fraction{};
  double y_fraction{};
};

// A pen as a report gives it.
struct TouchPenReading final {
  bool in_range{};
  bool tip{};
  bool barrel{};
  double x_fraction{};
  double y_fraction{};
};

enum class TouchReadingKind : std::uint8_t { touch, pen };

// What one input report holds, read by the device's descriptor.
struct TouchDigitizerReading final {
  TouchReadingKind kind{TouchReadingKind::touch};
  std::array<TouchFingerReading, touch_report_slot_capacity> slots{};
  // The slots read (each finger the layout declares, in order).
  std::size_t slot_count{};
  // The report declares Contact Count, and its value.
  bool counted{};
  std::uint32_t contact_count{};
  TouchPenReading pen{};
};

// The report `bytes` holds (with or without its leading ID byte), read by
// the layout `descriptor` gives report `report_id`; nullopt for a report
// the descriptor gives no touch or pen layout, or one too short for it.
[[nodiscard]] std::optional<TouchDigitizerReading> read_touch_report(const TouchDigitizerDescriptor &descriptor,
                                                                     std::uint32_t report_id,
                                                                     std::span<const std::uint8_t> bytes) noexcept;

// One contact a device follows.
struct TouchDigitizerContact final {
  bool active{};
  std::uint32_t device_contact{};
  // Its GUI.Forms contact identity (never reused).
  std::uint32_t identity{};
  double x_fraction{};
  double y_fraction{};
  // A report of the current scan named it.
  bool reported{};
};

// A device's pen while in range.
struct TouchDigitizerPen final {
  bool in_range{};
  bool tip{};
  std::uint32_t identity{};
  double x_fraction{};
  double y_fraction{};
};

// One device's contacts in progress.
struct TouchDigitizerContacts final {
  std::array<TouchDigitizerContact, touch_digitizer_contact_capacity> contacts{};
  // A scan has begun (a report with a contact count): the contacts a scan
  // leaves out are then known. The slots the current scan still owes: a
  // report with a count begins a new scan only when the last one is
  // complete, so a device that sets the count in every report of a scan
  // reads as one scan, not as many.
  bool scanning{};
  std::uint32_t scan_remaining{};
  TouchDigitizerPen pen{};
};

// What one report says of one contact, for the touch rules: down, update,
// up, or capture_lost (left out of a scan, a palm, or the device went
// away). Fractions are of the device's glass, from its logical minimum.
struct TouchDigitizerSample final {
  TouchSampleAction action{TouchSampleAction::down};
  std::uint32_t identity{};
  TouchContactKind kind{TouchContactKind::touch};
  // Touching (a finger always; a pen's tip). A pen update without it
  // hovers.
  bool in_contact{true};
  // A pen's Barrel Switch, read at its down.
  bool barrel{};
  double x_fraction{};
  double y_fraction{};
};

// The samples one report or one loss gives, in order (the contacts a new
// scan left out first, then the report's own).
struct TouchDigitizerSamples final {
  // A push past the capacity refuses.
  static constexpr std::size_t capacity = touch_digitizer_contact_capacity + touch_report_slot_capacity + 1U;
  stxlib::InlineVector<TouchDigitizerSample, capacity> samples{};
};

// A report from the device, read: a tip on a contact not followed lands
// it (an identity issued from `identities`); a tip on one followed moves
// it; no tip lifts it. A report that begins a scan first ends, as lost,
// every contact the last scan did not name.
[[nodiscard]] TouchDigitizerSamples touch_digitizer_report(TouchDigitizerContacts &contacts,
                                                           TouchIdentities &identities,
                                                           const TouchDigitizerReading &reading) noexcept;

// The device went away (unplugged, closed): every contact ends as lost.
[[nodiscard]] TouchDigitizerSamples touch_digitizer_lost(TouchDigitizerContacts &contacts) noexcept;

} // namespace gui_forms::host::touch_detail

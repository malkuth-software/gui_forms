#pragma once
// A USB HID touch screen's own reports (Digitizer page 0x0D, Touch Screen
// usage 0x04) as touch rule samples, for a host whose platform hands it the
// device rather than its contacts: macOS, where a touch screen is no AppKit
// input (AppKit's NSTouch is a trackpad's, another source) and the host
// reads the panel itself through IOKit's HID manager
// (src/surface/macos/view/macos_touch_source.mm). Windows (WM_POINTER),
// X11 (XI2 touch) and Wayland (wl_touch) are given contacts by the
// platform and never use this.
//
// A Windows-compatible multi-touch digitizer reports each finger in a
// report of its own ("hybrid mode"): Tip Switch, Contact Identifier, X, Y
// and Contact Count, the count set in the first report of a scan and zero
// in the scan's later reports. The device reuses its contact identifiers
// after a lift; these rules give each contact a GUI.Forms contact identity
// of its own when it lands, never reused (touch_pointer_identity takes it,
// as it takes an XI2 touch id), and keep it to the contact's lift. A
// contact a whole scan leaves out without a lift (a lost report, or a
// device that drops lifted fingers) ends as lost.
//
// Plain values in, no platform headers, so tested on every platform
// (touch_digitizer_tests, and the cross-host sequences in
// touch_contact_rules_tests).
#include "touch_contact_rules.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gui_forms::host::touch_detail {

// How a known panel lays its contact report out. Offsets count bytes after
// the report ID; X and Y are 16-bit little-endian logical units from the
// panel's top-left corner, 0 to their maximum.
struct TouchDigitizerLayout final {
  std::uint32_t vendor_id{};
  std::uint32_t product_id{};
  std::uint32_t report_id{};
  // The report's length without its report ID byte.
  std::size_t length{};
  std::size_t tip_offset{};
  std::uint8_t tip_mask{};
  std::size_t contact_offset{};
  std::size_t x_offset{};
  std::size_t y_offset{};
  std::size_t count_offset{};
  std::uint32_t x_maximum{};
  std::uint32_t y_maximum{};
  // The panel's own display: its EDID manufacturer and product codes (as
  // CGDisplayVendorNumber and CGDisplayModelNumber read them; 0 while not
  // known), and its size in device pixels, which only a fallback reads
  // (match_touch_panel_display).
  std::uint32_t display_vendor{};
  std::uint32_t display_model{};
  std::uint32_t panel_width{};
  std::uint32_t panel_height{};
};

// The panels whose report layouts are known. A touch screen not listed is
// left to the system (its reports are not read).
[[nodiscard]] std::span<const TouchDigitizerLayout> known_touch_digitizer_layouts() noexcept;

// The layout of the panel with these USB identities; null when unknown.
[[nodiscard]] const TouchDigitizerLayout *touch_digitizer_layout_for(std::uint32_t vendor_id,
                                                                     std::uint32_t product_id) noexcept;

// One display a panel's contacts could land on, as the host reads it.
struct TouchDisplayCandidate final {
  // EDID manufacturer and product codes (0 when the display has none).
  std::uint32_t edid_vendor{};
  std::uint32_t edid_model{};
  double width_points{};
  double height_points{};
  double width_pixels{};
  double height_pixels{};
};

// Which rule found the panel's display, in the order they are tried:
//   layout_edid: the display's EDID codes are the layout's (display_vendor,
//     display_model), the panel's own screen;
//   device_edid: the display's EDID codes are the touch device's USB vendor
//     and product (a panel whose screen and digitizer share them);
//   resolution: the display is the panel's size in points or device pixels.
// A rule decides only when exactly one display meets it; otherwise the next
// is tried. none: no rule found exactly one, and contacts are refused.
enum class TouchDisplayRule : std::uint8_t { none, layout_edid, device_edid, resolution };

struct TouchDisplayMatch final {
  TouchDisplayRule rule{TouchDisplayRule::none};
  // The candidate's index (read only when rule is not none).
  std::size_t index{};
};

// The display among `displays` that the panel `layout` (its USB identities
// `device_vendor`, `device_product`) covers, and the rule that found it.
[[nodiscard]] TouchDisplayMatch match_touch_panel_display(const TouchDigitizerLayout &layout,
                                                          std::uint32_t device_vendor, std::uint32_t device_product,
                                                          std::span<const TouchDisplayCandidate> displays) noexcept;

// The rule's name, for the host's log.
[[nodiscard]] const char *touch_display_rule_name(TouchDisplayRule rule) noexcept;

// One finger as one report gives it.
struct TouchDigitizerReport final {
  // Tip Switch: the finger touches.
  bool tip{};
  // The device's Contact Identifier, reused after a lift.
  std::uint32_t device_contact{};
  // Logical units, 0 to the layout's maximum.
  std::uint32_t x{};
  std::uint32_t y{};
  // Contact Count: how many reports this scan holds when this is its
  // first, 0 in the scan's later reports.
  std::uint32_t contact_count{};
};

// The contact `bytes` holds, read by `layout`: nullopt for a report of
// another ID or length, or a layout with no extent. `bytes` may start with
// the report ID (the length is then one more).
[[nodiscard]] std::optional<TouchDigitizerReport> read_touch_digitizer_report(const TouchDigitizerLayout &layout,
                                                                              std::uint32_t report_id,
                                                                              std::span<const std::uint8_t> bytes) noexcept;

// The contacts one panel tracks at once; an eleventh finger is ignored
// until it lifts.
inline constexpr std::size_t touch_digitizer_contact_capacity = 10;

// One contact the panel follows.
struct TouchDigitizerContact final {
  bool active{};
  std::uint32_t device_contact{};
  // Its GUI.Forms contact identity (never reused).
  std::uint32_t identity{};
  // Where it last was, as a fraction of the panel from its top-left.
  double x_fraction{};
  double y_fraction{};
  // A report of the current scan named it.
  bool reported{};
};

// One panel's contacts in progress and the identities it has issued.
struct TouchDigitizerContacts final {
  std::array<TouchDigitizerContact, touch_digitizer_contact_capacity> contacts{};
  // The next identity to issue; past contact_identity_mask no contact is
  // taken (the identities are spent, never wrapped).
  std::uint32_t next_identity{1U};
  // A scan has begun (a report with a contact count): the contacts a scan
  // leaves out are then known. The reports the current scan still owes:
  // a report with a contact count begins a new scan only when the last
  // one is complete, so a device that sets the count in every report of
  // a scan reads as one scan, not as many.
  bool scanning{};
  std::uint32_t scan_remaining{};
};

// What one report says of one contact, for the touch rules: down, update,
// up, or capture_lost (left out of a scan, or the panel went away).
struct TouchDigitizerSample final {
  TouchSampleAction action{TouchSampleAction::down};
  std::uint32_t identity{};
  double x_fraction{};
  double y_fraction{};
};

// The samples one report or one loss gives, in order (the contacts a new
// scan left out first, then the report's own).
struct TouchDigitizerSamples final {
  std::array<TouchDigitizerSample, touch_digitizer_contact_capacity + 1> samples{};
  std::size_t count{};
};

// A report from the panel. A tip on a contact not followed lands it (an
// identity issued); a tip on one followed moves it; no tip lifts it. A
// report that begins a scan (a contact count, the last scan complete)
// first ends, as lost, every contact the last scan did not name.
[[nodiscard]] TouchDigitizerSamples touch_digitizer_report(TouchDigitizerContacts &contacts,
                                                           const TouchDigitizerLayout &layout,
                                                           const TouchDigitizerReport &report) noexcept;

// The panel went away (unplugged, closed): every contact ends as lost.
[[nodiscard]] TouchDigitizerSamples touch_digitizer_lost(TouchDigitizerContacts &contacts) noexcept;

} // namespace gui_forms::host::touch_detail

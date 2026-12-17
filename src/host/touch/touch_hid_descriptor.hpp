#pragma once
// A HID touch screen's or pen's report layout, read from the device's own
// report descriptor (USB HID 1.11, section 6.2.2; HID Usage Tables,
// Digitizers page 0x0D), for a host whose platform hands it the device
// rather than its contacts: macOS (src/surface/macos/view/
// macos_touch_source.mm). GUI.Forms knows no particular panel: any device
// whose descriptor declares a Touch Screen (0x0D:0x04) or Pen (0x0D:0x02)
// application collection is read by what that descriptor says.
//
// From a Touch Screen collection, each Finger collection (0x0D:0x22) gives
// one contact slot: X and Y (Generic Desktop 0x30, 0x31) with their logical
// ranges, Tip Switch (0x42), Contact Identifier (0x51) and Confidence
// (0x47) where declared; Contact Count (0x54) outside the fingers. Slots
// are grouped by report ID, in descriptor order, so one report may carry
// one finger ("hybrid mode": the count in a scan's first report, zero in
// the rest) or several ("parallel mode": the count says how many leading
// slots are valid); touch_digitizer.hpp reads both. From a Pen collection:
// X, Y, Tip Switch, Barrel Switch (0x44), In Range (0x32), Invert (0x3C)
// and Eraser (0x45).
//
// Logical ranges are all a reader needs: a position is a fraction of its
// range, and the host learns where the glass lies on the desktop from the
// system's own pointer (touch_glass_mapping.hpp), so physical units are
// not read.
//
// Plain values in, no platform headers (gui_forms_touch_sources_tests).
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace gui_forms::host::touch_detail {

// The contact slots one report may carry; slots past this are not read.
inline constexpr std::size_t touch_report_slot_capacity = 10;

// One field of an input report: bits [bit_offset, bit_offset + bit_size)
// of the report's data (after its report ID byte, where the device uses
// IDs), least significant bit first. bit_size 0: not declared.
struct HidReportField final {
  std::uint32_t bit_offset{};
  std::uint32_t bit_size{};
  // The field's logical range; a negative minimum makes it signed.
  std::int32_t logical_minimum{};
  std::int32_t logical_maximum{};

  [[nodiscard]] bool declared() const noexcept { return bit_size != 0U; }
};

// One Finger collection's fields. X, Y and Tip Switch are required.
struct TouchFingerFields final {
  HidReportField x{};
  HidReportField y{};
  HidReportField tip{};
  HidReportField contact{};
  HidReportField confidence{};
};

// The fingers of one input report, by report ID (0 where the device uses
// no IDs), and the report's Contact Count where declared.
struct TouchReportLayout final {
  std::uint32_t report_id{};
  // The report's data length in bits, without its ID byte.
  std::uint32_t length_bits{};
  std::vector<TouchFingerFields> fingers{};
  HidReportField contact_count{};
};

// A Pen collection's fields. X and Y, and Tip Switch or In Range, are
// required.
struct TouchPenFields final {
  HidReportField x{};
  HidReportField y{};
  HidReportField tip{};
  HidReportField barrel{};
  HidReportField in_range{};
  HidReportField invert{};
  HidReportField eraser{};
};

struct TouchPenLayout final {
  std::uint32_t report_id{};
  std::uint32_t length_bits{};
  TouchPenFields fields{};
};

// What a device's descriptor declares for touch and pen. Built once per
// device, when it is matched.
struct TouchDigitizerDescriptor final {
  // The device prefixes each report with its report ID byte.
  bool report_ids{};
  std::vector<TouchReportLayout> touch_reports{};
  std::vector<TouchPenLayout> pens{};
};

// The descriptor's bounds: past them it is refused, not read in part.
inline constexpr std::size_t hid_descriptor_byte_limit = 8192;
inline constexpr std::size_t hid_collection_depth_limit = 16;
inline constexpr std::size_t hid_usage_list_limit = 64;
inline constexpr std::size_t hid_global_stack_limit = 4;
inline constexpr std::uint32_t hid_report_bit_limit = 8U * 4096U;

// The touch and pen layout `bytes` (a report descriptor) declares; nullopt
// for a malformed descriptor, one past a bound, or one that declares no
// usable Touch Screen finger or Pen.
[[nodiscard]] std::optional<TouchDigitizerDescriptor>
read_touch_hid_descriptor(std::span<const std::uint8_t> bytes);

// The field's raw value in `data` (a report without its ID byte),
// sign-extended when its range is signed; nullopt when the field is not
// declared, wider than 32 bits, or past the data.
[[nodiscard]] std::optional<std::int64_t> read_hid_field(const HidReportField &field,
                                                         std::span<const std::uint8_t> data) noexcept;

// The field's value as a fraction of its logical range, clamped to [0, 1];
// nullopt when it cannot be read or its range is empty.
[[nodiscard]] std::optional<double> read_hid_fraction(const HidReportField &field,
                                                      std::span<const std::uint8_t> data) noexcept;

// The field's value is not zero; false when it cannot be read.
[[nodiscard]] bool read_hid_flag(const HidReportField &field, std::span<const std::uint8_t> data) noexcept;

} // namespace gui_forms::host::touch_detail

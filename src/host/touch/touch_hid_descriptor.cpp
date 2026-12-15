#include "touch_hid_descriptor.hpp"

#include <algorithm>

namespace gui_forms::host::touch_detail {

namespace {

// Usages, as the page in the high 16 bits and the usage in the low 16
// (HID Usage Tables: Generic Desktop 0x01, Digitizers 0x0D).
constexpr std::uint32_t usage_x = 0x0001'0030U;
constexpr std::uint32_t usage_y = 0x0001'0031U;
constexpr std::uint32_t usage_pen = 0x000D'0002U;
constexpr std::uint32_t usage_touch_screen = 0x000D'0004U;
constexpr std::uint32_t usage_finger = 0x000D'0022U;
constexpr std::uint32_t usage_in_range = 0x000D'0032U;
constexpr std::uint32_t usage_invert = 0x000D'003CU;
constexpr std::uint32_t usage_tip = 0x000D'0042U;
constexpr std::uint32_t usage_barrel = 0x000D'0044U;
constexpr std::uint32_t usage_eraser = 0x000D'0045U;
constexpr std::uint32_t usage_confidence = 0x000D'0047U;
constexpr std::uint32_t usage_contact = 0x000D'0051U;
constexpr std::uint32_t usage_contact_count = 0x000D'0054U;

// Item types and tags (HID 1.11, 6.2.2.4 to 6.2.2.8).
constexpr std::uint8_t item_main = 0U;
constexpr std::uint8_t item_global = 1U;
constexpr std::uint8_t item_local = 2U;
constexpr std::uint8_t long_item_prefix = 0xFEU;

constexpr std::uint8_t main_input = 0x8U;
constexpr std::uint8_t main_output = 0x9U;
constexpr std::uint8_t main_collection = 0xAU;
constexpr std::uint8_t main_feature = 0xBU;
constexpr std::uint8_t main_end_collection = 0xCU;

constexpr std::uint8_t global_usage_page = 0x0U;
constexpr std::uint8_t global_logical_minimum = 0x1U;
constexpr std::uint8_t global_logical_maximum = 0x2U;
constexpr std::uint8_t global_report_size = 0x7U;
constexpr std::uint8_t global_report_id = 0x8U;
constexpr std::uint8_t global_report_count = 0x9U;
constexpr std::uint8_t global_push = 0xAU;
constexpr std::uint8_t global_pop = 0xBU;

constexpr std::uint8_t local_usage = 0x0U;
constexpr std::uint8_t local_usage_minimum = 0x1U;
constexpr std::uint8_t local_usage_maximum = 0x2U;

constexpr std::uint32_t input_constant = 0x01U;
constexpr std::uint32_t input_variable = 0x02U;
constexpr std::uint32_t collection_application = 0x01U;
constexpr std::uint32_t largest_report_id = 0xFFU;

struct HidGlobals final {
  std::uint32_t usage_page{};
  std::int32_t logical_minimum{};
  std::int32_t logical_maximum{};
  // The maximum as unsigned, for a device that encodes 255 in one byte.
  std::uint32_t logical_maximum_unsigned{};
  std::uint32_t report_size{};
  std::uint32_t report_count{};
  std::uint32_t report_id{};
};

// A usage as written: a 4-byte one names its page, a shorter one takes the
// usage page in force at its main item.
struct HidLocalUsage final {
  std::uint32_t value{};
  bool extended{};
};

struct HidLocals final {
  std::array<HidLocalUsage, hid_usage_list_limit> usages{};
  std::size_t usage_count{};
  HidLocalUsage minimum{};
  HidLocalUsage maximum{};
  bool has_minimum{};
  bool has_maximum{};
};

struct HidCollection final {
  std::uint32_t usage{};
  std::uint32_t kind{};
  std::uint32_t instance{};
};

// One variable input field, with the collections it sits in.
struct HidInputField final {
  std::uint32_t usage{};
  std::uint32_t report_id{};
  HidReportField field{};
  std::uint32_t application_usage{};
  std::uint32_t application_instance{};
  // The innermost Finger collection's instance; 0 outside one.
  std::uint32_t finger_instance{};
};

struct HidReportBits final {
  std::uint32_t report_id{};
  std::uint32_t bits{};
};

std::uint32_t unsigned_data(std::span<const std::uint8_t> data) noexcept {
  std::uint32_t value = 0U;
  for (std::size_t index = 0U; index < data.size(); ++index) {
    value |= static_cast<std::uint32_t>(data[index]) << (8U * index);
  }
  return value;
}

std::int32_t signed_data(std::span<const std::uint8_t> data) noexcept {
  const std::uint32_t value = unsigned_data(data);
  if (data.empty() || data.size() >= 4U) {
    return static_cast<std::int32_t>(value);
  }
  const std::uint32_t sign = 1U << (8U * data.size() - 1U);
  const std::uint32_t extended = (value & sign) != 0U ? value | ~((sign << 1U) - 1U) : value;
  return static_cast<std::int32_t>(extended);
}

std::uint32_t resolved(const HidLocalUsage &usage, std::uint32_t page) noexcept {
  if (usage.extended) {
    return usage.value;
  }
  const std::uint32_t full = (page << 16U) | (usage.value & 0xFFFFU);
  return full;
}

// Reads a descriptor's items into its variable input fields: the state
// the items set up (HID 1.11, 6.2.2.7 and 6.2.2.8) kept in named fields.
class HidDescriptorWalk final {
public:
  // false for a malformed descriptor or one past a bound.
  [[nodiscard]] bool walk(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > hid_descriptor_byte_limit) {
      return false;
    }
    std::size_t at = 0U;
    while (at < bytes.size()) {
      const std::uint8_t prefix = bytes[at];
      if (prefix == long_item_prefix) {
        // A long item (none is defined): skipped whole.
        if (at + 2U >= bytes.size()) {
          return false;
        }
        // index: at + 2 < bytes.size(), checked above.
        at += 3U + bytes[at + 1U];
        continue;
      }
      const std::size_t size_code = prefix & 0x03U;
      const std::size_t size = size_code == 3U ? 4U : size_code;
      if (at + 1U + size > bytes.size()) {
        return false;
      }
      const std::span<const std::uint8_t> data = bytes.subspan(at + 1U, size);
      const std::uint8_t type = static_cast<std::uint8_t>((prefix >> 2U) & 0x03U);
      const std::uint8_t tag = static_cast<std::uint8_t>(prefix >> 4U);
      bool read = true;
      if (type == item_main) {
        read = main_item(tag, data);
      } else if (type == item_global) {
        read = global_item(tag, data);
      } else if (type == item_local) {
        read = local_item(tag, data);
      }
      if (!read) {
        return false;
      }
      at += 1U + size;
    }
    return collections_.empty();
  }

  [[nodiscard]] const std::vector<HidInputField> &fields() const & noexcept { return fields_; }
  const std::vector<HidInputField> &fields() const && = delete;
  [[nodiscard]] const std::vector<HidReportBits> &reports() const & noexcept { return reports_; }
  const std::vector<HidReportBits> &reports() const && = delete;
  [[nodiscard]] bool report_ids() const noexcept { return report_ids_; }

private:
  [[nodiscard]] bool main_item(std::uint8_t tag, std::span<const std::uint8_t> data) {
    bool read = true;
    if (tag == main_input) {
      read = input_item(unsigned_data(data));
    } else if (tag == main_collection) {
      if (collections_.size() >= hid_collection_depth_limit) {
        return false;
      }
      HidCollection collection{};
      collection.usage = locals_.usage_count > 0U ? resolved(locals_.usages[0], globals_.usage_page) : 0U;
      collection.kind = unsigned_data(data);
      ++next_instance_;
      collection.instance = next_instance_;
      collections_.push_back(collection);
    } else if (tag == main_end_collection) {
      if (collections_.empty()) {
        return false;
      }
      collections_.pop_back();
    } else if (tag != main_output && tag != main_feature) {
      // A main item HID does not define.
      return false;
    }
    locals_ = HidLocals{};
    return read;
  }

  [[nodiscard]] bool global_item(std::uint8_t tag, std::span<const std::uint8_t> data) {
    switch (tag) {
    case global_usage_page:
      globals_.usage_page = unsigned_data(data) & 0xFFFFU;
      break;
    case global_logical_minimum:
      globals_.logical_minimum = signed_data(data);
      break;
    case global_logical_maximum:
      globals_.logical_maximum = signed_data(data);
      globals_.logical_maximum_unsigned = unsigned_data(data);
      break;
    case global_report_size:
      globals_.report_size = unsigned_data(data);
      break;
    case global_report_id: {
      const std::uint32_t id = unsigned_data(data);
      if (id == 0U || id > largest_report_id) {
        return false;
      }
      globals_.report_id = id;
      report_ids_ = true;
      break;
    }
    case global_report_count:
      globals_.report_count = unsigned_data(data);
      break;
    case global_push:
      if (stack_count_ >= stack_.size()) {
        return false;
      }
      stack_[stack_count_] = globals_;
      ++stack_count_;
      break;
    case global_pop:
      if (stack_count_ == 0U) {
        return false;
      }
      --stack_count_;
      globals_ = stack_[stack_count_];
      break;
    default:
      // Physical range, units and the reserved tags change nothing read.
      break;
    }
    return true;
  }

  [[nodiscard]] bool local_item(std::uint8_t tag, std::span<const std::uint8_t> data) noexcept {
    HidLocalUsage usage{};
    usage.value = unsigned_data(data);
    usage.extended = data.size() == 4U;
    if (tag == local_usage) {
      if (locals_.usage_count >= locals_.usages.size()) {
        return false;
      }
      locals_.usages[locals_.usage_count] = usage;
      ++locals_.usage_count;
    } else if (tag == local_usage_minimum) {
      locals_.minimum = usage;
      locals_.has_minimum = true;
    } else if (tag == local_usage_maximum) {
      locals_.maximum = usage;
      locals_.has_maximum = true;
    }
    return true;
  }

  [[nodiscard]] std::uint32_t usage_at(std::uint32_t index) const noexcept {
    const std::uint32_t page = globals_.usage_page;
    if (locals_.usage_count > 0U) {
      const std::size_t last = locals_.usage_count - 1U;
      const std::size_t chosen = std::min<std::size_t>(index, last);
      return resolved(locals_.usages[chosen], page);
    }
    if (locals_.has_minimum) {
      const std::uint32_t first = resolved(locals_.minimum, page);
      const std::uint32_t usage = first + index;
      if (locals_.has_maximum && usage > resolved(locals_.maximum, page)) {
        return resolved(locals_.maximum, page);
      }
      return usage;
    }
    return 0U;
  }

  [[nodiscard]] HidReportBits &report_bits(std::uint32_t report_id) {
    for (HidReportBits &report : reports_) {
      if (report.report_id == report_id) {
        return report;
      }
    }
    HidReportBits report{};
    report.report_id = report_id;
    reports_.push_back(report);
    return reports_.back();
  }

  [[nodiscard]] bool input_item(std::uint32_t flags) {
    const std::uint64_t width = static_cast<std::uint64_t>(globals_.report_size) * globals_.report_count;
    HidReportBits &report = report_bits(globals_.report_id);
    if (static_cast<std::uint64_t>(report.bits) + width > hid_report_bit_limit) {
      return false;
    }
    const std::uint32_t start = report.bits;
    report.bits += static_cast<std::uint32_t>(width);
    const bool constant = (flags & input_constant) != 0U;
    const bool variable = (flags & input_variable) != 0U;
    if (constant || !variable || globals_.report_size == 0U || globals_.report_size > 32U) {
      // Padding and arrays only take their bits.
      return true;
    }
    std::int32_t maximum = globals_.logical_maximum;
    if (maximum < globals_.logical_minimum && globals_.logical_minimum >= 0) {
      maximum = static_cast<std::int32_t>(std::min<std::uint32_t>(globals_.logical_maximum_unsigned, 0x7FFF'FFFFU));
    }
    HidInputField base{};
    base.report_id = globals_.report_id;
    for (const HidCollection &collection : collections_) {
      if (base.application_instance == 0U && collection.kind == collection_application) {
        base.application_usage = collection.usage;
        base.application_instance = collection.instance;
      }
      if (collection.usage == usage_finger) {
        base.finger_instance = collection.instance;
      }
    }
    for (std::uint32_t index = 0U; index < globals_.report_count; ++index) {
      HidInputField field = base;
      field.usage = usage_at(index);
      field.field.bit_offset = start + index * globals_.report_size;
      field.field.bit_size = globals_.report_size;
      field.field.logical_minimum = globals_.logical_minimum;
      field.field.logical_maximum = maximum;
      if (field.usage != 0U) {
        fields_.push_back(field);
      }
    }
    return true;
  }

  HidGlobals globals_{};
  std::array<HidGlobals, hid_global_stack_limit> stack_{};
  std::size_t stack_count_{};
  HidLocals locals_{};
  std::vector<HidCollection> collections_{};
  std::uint32_t next_instance_{};
  std::vector<HidInputField> fields_{};
  std::vector<HidReportBits> reports_{};
  bool report_ids_{};
};

std::uint32_t length_of(const std::vector<HidReportBits> &reports, std::uint32_t report_id) noexcept {
  for (const HidReportBits &report : reports) {
    if (report.report_id == report_id) {
      return report.bits;
    }
  }
  return 0U;
}

// The first field `usage` names among `fields` in the given collection and
// report; others of the same usage are left alone.
void take_first(HidReportField &into, const HidInputField &field, std::uint32_t usage) noexcept {
  if (field.usage == usage && !into.declared()) {
    into = field.field;
  }
}

bool usable_range(const HidReportField &field) noexcept {
  return field.declared() && field.logical_maximum > field.logical_minimum;
}

// One Finger collection, read from its own fields (all in one report).
struct FingerBuild final {
  std::uint32_t instance{};
  std::uint32_t report_id{};
  TouchFingerFields fields{};
};

void add_touch_screen(TouchDigitizerDescriptor &descriptor, const std::vector<HidInputField> &fields,
                      const std::vector<HidReportBits> &reports, std::uint32_t application) {
  std::vector<FingerBuild> fingers{};
  std::vector<HidInputField> counts{};
  for (const HidInputField &field : fields) {
    if (field.application_instance != application) {
      continue;
    }
    if (field.finger_instance == 0U) {
      if (field.usage == usage_contact_count) {
        counts.push_back(field);
      }
      continue;
    }
    FingerBuild *finger = nullptr;
    for (FingerBuild &known : fingers) {
      if (known.instance == field.finger_instance) {
        finger = &known;
      }
    }
    if (finger == nullptr) {
      FingerBuild build{};
      build.instance = field.finger_instance;
      build.report_id = field.report_id;
      fingers.push_back(build);
      finger = &fingers.back();
    }
    if (field.report_id != (*finger).report_id) {
      continue;
    }
    TouchFingerFields &into = (*finger).fields;
    take_first(into.x, field, usage_x);
    take_first(into.y, field, usage_y);
    take_first(into.tip, field, usage_tip);
    take_first(into.contact, field, usage_contact);
    take_first(into.confidence, field, usage_confidence);
  }
  for (const FingerBuild &finger : fingers) {
    const TouchFingerFields &found = finger.fields;
    if (!usable_range(found.x) || !usable_range(found.y) || !found.tip.declared()) {
      continue;
    }
    TouchReportLayout *layout = nullptr;
    for (TouchReportLayout &known : descriptor.touch_reports) {
      if (known.report_id == finger.report_id) {
        layout = &known;
      }
    }
    if (layout == nullptr) {
      TouchReportLayout created{};
      created.report_id = finger.report_id;
      created.length_bits = length_of(reports, finger.report_id);
      for (const HidInputField &count : counts) {
        if (count.report_id == finger.report_id && !created.contact_count.declared()) {
          created.contact_count = count.field;
        }
      }
      descriptor.touch_reports.push_back(created);
      layout = &descriptor.touch_reports.back();
    }
    if ((*layout).fingers.size() < touch_report_slot_capacity) {
      (*layout).fingers.push_back(found);
    }
  }
}

void add_pen(TouchDigitizerDescriptor &descriptor, const std::vector<HidInputField> &fields,
             const std::vector<HidReportBits> &reports, std::uint32_t application) {
  TouchPenLayout pen{};
  bool found_report = false;
  for (const HidInputField &field : fields) {
    if (field.application_instance != application) {
      continue;
    }
    if (!found_report) {
      pen.report_id = field.report_id;
      found_report = true;
    }
    if (field.report_id != pen.report_id) {
      continue;
    }
    TouchPenFields &into = pen.fields;
    take_first(into.x, field, usage_x);
    take_first(into.y, field, usage_y);
    take_first(into.tip, field, usage_tip);
    take_first(into.barrel, field, usage_barrel);
    take_first(into.in_range, field, usage_in_range);
    take_first(into.invert, field, usage_invert);
    take_first(into.eraser, field, usage_eraser);
  }
  const TouchPenFields &read = pen.fields;
  if (!usable_range(read.x) || !usable_range(read.y) || (!read.tip.declared() && !read.in_range.declared())) {
    return;
  }
  pen.length_bits = length_of(reports, pen.report_id);
  descriptor.pens.push_back(pen);
}

} // namespace

std::optional<TouchDigitizerDescriptor> read_touch_hid_descriptor(std::span<const std::uint8_t> bytes) {
  HidDescriptorWalk walk{};
  if (!walk.walk(bytes)) {
    return std::nullopt;
  }
  TouchDigitizerDescriptor descriptor{};
  descriptor.report_ids = walk.report_ids();
  std::vector<std::uint32_t> seen{};
  for (const HidInputField &field : walk.fields()) {
    if (field.application_instance == 0U ||
        std::find(seen.begin(), seen.end(), field.application_instance) != seen.end()) {
      continue;
    }
    seen.push_back(field.application_instance);
    if (field.application_usage == usage_touch_screen) {
      add_touch_screen(descriptor, walk.fields(), walk.reports(), field.application_instance);
    } else if (field.application_usage == usage_pen) {
      add_pen(descriptor, walk.fields(), walk.reports(), field.application_instance);
    }
  }
  if (descriptor.touch_reports.empty() && descriptor.pens.empty()) {
    return std::nullopt;
  }
  return descriptor;
}

std::optional<std::int64_t> read_hid_field(const HidReportField &field, std::span<const std::uint8_t> data) noexcept {
  if (!field.declared() || field.bit_size > 32U) {
    return std::nullopt;
  }
  const std::uint64_t end = static_cast<std::uint64_t>(field.bit_offset) + field.bit_size;
  if (end > static_cast<std::uint64_t>(data.size()) * 8U) {
    return std::nullopt;
  }
  std::uint64_t value = 0U;
  for (std::uint32_t bit = 0U; bit < field.bit_size; ++bit) {
    const std::uint32_t at = field.bit_offset + bit;
    const std::uint64_t set = (data[at / 8U] >> (at % 8U)) & 1U;
    value |= set << bit;
  }
  if (field.logical_minimum < 0 && field.bit_size < 64U) {
    const std::uint64_t sign = static_cast<std::uint64_t>(1U) << (field.bit_size - 1U);
    if ((value & sign) != 0U) {
      const std::int64_t negative = static_cast<std::int64_t>(value) - static_cast<std::int64_t>(sign << 1U);
      return negative;
    }
  }
  return static_cast<std::int64_t>(value);
}

std::optional<double> read_hid_fraction(const HidReportField &field, std::span<const std::uint8_t> data) noexcept {
  if (field.logical_maximum <= field.logical_minimum) {
    return std::nullopt;
  }
  const std::optional<std::int64_t> value = read_hid_field(field, data);
  if (!value.has_value()) {
    return std::nullopt;
  }
  const double span = static_cast<double>(field.logical_maximum) - static_cast<double>(field.logical_minimum);
  const double fraction = (static_cast<double>(*value) - static_cast<double>(field.logical_minimum)) / span;
  return std::clamp(fraction, 0.0, 1.0);
}

bool read_hid_flag(const HidReportField &field, std::span<const std::uint8_t> data) noexcept {
  const std::optional<std::int64_t> value = read_hid_field(field, data);
  return value.has_value() && *value != 0;
}

} // namespace gui_forms::host::touch_detail

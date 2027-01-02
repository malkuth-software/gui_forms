#include "theme_bake.hpp"
#include "theme_bake_fields.hpp"
#include "../theme/theme_access.hpp"
#include "../theme_compiler/theme_source_record.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../resources/bundled_images/bundled_images.hpp"
#include "gui_forms/resources/stock_icons/stock_icon_vectors.hpp"
#include "gui_forms/surface_material/colour_matrix/colour_matrix.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <stxlib/optional.hpp>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::detail {
namespace {

// The bake's first bytes: "GFTB", its kind, the encoding's version and the
// engine version it was compiled for.
constexpr std::array<std::byte, 4U> bake_magic{std::byte{'G'}, std::byte{'F'}, std::byte{'T'}, std::byte{'B'}};
constexpr std::uint8_t theme_kind = 1U;
constexpr std::uint8_t rule_sheet_kind = 2U;
constexpr std::uint32_t encoding_version = 1U;
// The tag of a theme bake's palette section, after its definition.
constexpr std::uint8_t palette_section = 1U;

template <class Value> struct IsVector : std::false_type {};
template <class Value, class Allocator> struct IsVector<std::vector<Value, Allocator>> : std::true_type {};
template <class Value> struct IsArray : std::false_type {};
template <class Value, std::size_t Count> struct IsArray<std::array<Value, Count>> : std::true_type {};
template <class Value> struct IsStxOptional : std::false_type {};
template <class Value> struct IsStxOptional<stxlib::Optional<Value>> : std::true_type {
    using Contained = Value;
};
template <class Value> struct IsStdOptional : std::false_type {};
template <class Value> struct IsStdOptional<std::optional<Value>> : std::true_type {};
template <class Value> struct IsDuration : std::false_type {};
template <class Rep, class Period> struct IsDuration<std::chrono::duration<Rep, Period>> : std::true_type {};

// The scalar a value is written as: an enum by its underlying type.
template <class Value> struct ScalarOf {
    using Type = Value;
};
template <class Value>
    requires std::is_enum_v<Value>
struct ScalarOf<Value> {
    using Type = std::underlying_type_t<Value>;
};

constexpr std::uint8_t double_zero = 0U;
constexpr std::uint8_t double_float = 1U;
constexpr std::uint8_t double_full = 2U;

// The writing half: a field list walked over a copy of the value it writes.
class BakeWriter final {
public:
    explicit BakeWriter(const std::size_t default_field) : default_field_(default_field) {}

    template <class Value> void field(Value& value) {
        if constexpr (std::is_same_v<Value, bool>) {
            const bool written = dropped() ? false : value;
            byte(written ? 1U : 0U);
        } else if constexpr (std::is_same_v<Value, double>) {
            const double written = dropped() ? 0.0 : value;
            real(written);
        } else if constexpr (std::is_same_v<Value, float>) {
            const double written = dropped() ? 0.0 : static_cast<double>(value);
            real(written);
        } else if constexpr (std::is_integral_v<Value> || std::is_enum_v<Value>) {
            using Scalar = typename ScalarOf<Value>::Type;
            const Scalar written = dropped() ? Scalar{} : static_cast<Scalar>(value);
            integer(written);
        } else if constexpr (IsDuration<Value>::value) {
            const std::int64_t written = dropped() ? 0 : static_cast<std::int64_t>(value.count());
            integer(written);
        } else if constexpr (std::is_same_v<Value, std::string>) {
            const std::string_view written = dropped() ? std::string_view{} : std::string_view(value);
            text(written);
        } else if constexpr (IsVector<Value>::value) {
            unsigned_integer(value.size());
            for (typename Value::value_type& element : value) {
                field(element);
            }
        } else if constexpr (IsArray<Value>::value) {
            for (typename Value::value_type& element : value) {
                field(element);
            }
        } else if constexpr (IsStxOptional<Value>::value) {
            const bool present = value.present() && !dropped();
            byte(present ? 1U : 0U);
            if (present) {
                field(*value.value());
            }
        } else if constexpr (IsStdOptional<Value>::value) {
            const bool present = value.has_value() && !dropped();
            byte(present ? 1U : 0U);
            if (present) {
                field(*value);
            }
        } else {
            theme_bake::bake_fields(*this, value);
        }
    }

    // A bundled image, by its name; none for the null id.
    void field(ImageId& value) {
        if (dropped() || value == ImageId{}) {
            text({});
            return;
        }
        const std::string_view name = bundled_image_name(value);
        if (name.empty()) {
            refuse("a theme bake names only bundled images; this theme holds an image loaded into a registry");
        }
        text(name);
    }

    // A bundled font family, by its name; none for zero.
    void field(FontFamilyId& value) {
        if (dropped() || value.value == 0U) {
            text({});
            return;
        }
        const FontFamilyRecord* const record = font_family_record(value);
        if (record == nullptr) {
            refuse("a theme bake names only bundled font families; this theme names an application family");
            text({});
            return;
        }
        text((*record).name);
    }

    // A font stack, by its families' names; none for zero.
    void field(FontFamilyStackId& value) {
        const FontFamilyStack stack = dropped() ? FontFamilyStack{} : font_family_stack(value);
        unsigned_integer(stack.count);
        for (std::size_t index = 0U; index < stack.count; ++index) {
            FontFamilyId family = stack.families[index];
            const std::size_t kept = default_field_;
            // The stack's families are one field: none of them is dropped.
            default_field_ = theme_bake_every_field;
            field(family);
            default_field_ = kept;
        }
    }

    void field(ControlRoleTable& value) {
        const bool held = !value.empty() && !dropped();
        byte(held ? 1U : 0U);
        if (!held) {
            return;
        }
        for (std::size_t role = 0U; role < ControlRoleTable::size(); ++role) {
            field(value[role]);
        }
    }

    void field(MaterialColourFilter& value) {
        const bool present = value.has_value() && !dropped();
        byte(present ? 1U : 0U);
        if (!present) {
            return;
        }
        MaterialColourMatrix matrix = *value;
        field(matrix.values);
        const MaterialColourTable* const table = value.table();
        byte(table != nullptr ? 1U : 0U);
        if (table != nullptr) {
            MaterialColourTable entries = *table;
            field(entries.entries);
        }
    }

    // A bake is made for the stock primitives: none of a program's own.
    void field(const PrimitiveRegistry*& value) {
        static_cast<void>(dropped());
        if (value != nullptr) {
            refuse("a theme bake holds no program primitives; this theme was compiled with its own registry");
        }
        byte(0U);
    }

    void field(std::vector<StockIconReplacement>& value) {
        static_cast<void>(dropped());
        if (!value.empty()) {
            refuse("a theme bake holds no stock icon replacements; this theme replaces stock icons");
        }
        unsigned_integer(0U);
    }

    // A part of the value its equality leaves out by design, as a rule's
    // provenance: written as any field. A drop inside it is marked, since
    // the value reads back equal without it.
    template <class Value> void uncompared(Value& value) {
        const bool kept = uncompared_;
        uncompared_ = true;
        field(value);
        uncompared_ = kept;
    }

    // A bounded array whose equality compares its first `live` entries: the
    // rest are written, and uncompared.
    template <class Element, std::size_t Size>
    void live_prefix(std::array<Element, Size>& value, const std::size_t live) {
        for (std::size_t index = 0U; index < Size; ++index) {
            if (index < live) {
                field(value[index]);
            } else {
                uncompared(value[index]);
            }
        }
    }

    // The palette section (theme_bake.hpp): its tag, then the slots, each
    // its variants (media condition, foreground, background) in order.
    void palette(theme_language::KeptPalette value) {
        byte(palette_section);
        field(value);
    }

    void begin(const std::uint8_t kind) {
        for (const std::byte magic : bake_magic) {
            bytes_.push_back(magic);
        }
        byte(kind);
        unsigned_integer(encoding_version);
        unsigned_integer(current_engine_version.major);
        unsigned_integer(current_engine_version.minor);
    }

    [[nodiscard]] ThemeBakeWrite finish() {
        ThemeBakeWrite result{};
        result.fields = leaves_;
        result.dropped_uncompared = dropped_uncompared_;
        result.refusal = std::move(refusal_);
        if (result.refusal.empty()) {
            result.bytes = std::move(bytes_);
        }
        return result;
    }

private:
    [[nodiscard]] bool dropped() noexcept {
        const bool drop = leaves_ == default_field_;
        ++leaves_;
        if (drop && uncompared_) {
            dropped_uncompared_ = true;
        }
        return drop;
    }

    void refuse(const std::string_view why) {
        if (refusal_.empty()) {
            refusal_ = std::string(why);
        }
    }

    void byte(const std::uint8_t value) { bytes_.push_back(static_cast<std::byte>(value)); }

    void unsigned_integer(std::uint64_t value) {
        while (value >= 0x80U) {
            byte(static_cast<std::uint8_t>((value & 0x7FU) | 0x80U));
            value >>= 7U;
        }
        byte(static_cast<std::uint8_t>(value));
    }

    template <class Integer> void integer(const Integer value) {
        if constexpr (std::is_signed_v<Integer>) {
            const std::int64_t wide = static_cast<std::int64_t>(value);
            const std::uint64_t zigzag =
                (static_cast<std::uint64_t>(wide) << 1U) ^ static_cast<std::uint64_t>(wide >> 63);
            unsigned_integer(zigzag);
        } else {
            unsigned_integer(static_cast<std::uint64_t>(value));
        }
    }

    void real(const double value) {
        const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
        if (bits == 0U) {
            byte(double_zero);
            return;
        }
        const float narrow = static_cast<float>(value);
        if (std::bit_cast<std::uint64_t>(static_cast<double>(narrow)) == bits) {
            byte(double_float);
            const std::uint32_t narrow_bits = std::bit_cast<std::uint32_t>(narrow);
            for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
                byte(static_cast<std::uint8_t>((narrow_bits >> shift) & 0xFFU));
            }
            return;
        }
        byte(double_full);
        for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
            byte(static_cast<std::uint8_t>((bits >> shift) & 0xFFU));
        }
    }

    void text(const std::string_view value) {
        unsigned_integer(value.size());
        for (const char character : value) {
            bytes_.push_back(static_cast<std::byte>(character));
        }
    }

    std::vector<std::byte> bytes_{};
    std::string refusal_{};
    std::size_t leaves_{};
    std::size_t default_field_{theme_bake_every_field};
    bool uncompared_{};
    bool dropped_uncompared_{};
};

// The reading half: the same field lists, filled from the bytes. A bake
// that ends early or holds an impossible length sets `failed` and reads
// defaults from then on.
class BakeReader final {
public:
    explicit BakeReader(const std::span<const std::byte> bytes) : bytes_(bytes) {}

    // The writer's uncompared parts and live prefixes, read as any field.
    template <class Value> void uncompared(Value& value) { field(value); }

    template <class Element, std::size_t Size>
    void live_prefix(std::array<Element, Size>& value, const std::size_t /*live*/) {
        field(value);
    }

    template <class Value> void field(Value& value) {
        if constexpr (std::is_same_v<Value, bool>) {
            value = byte() != 0U;
        } else if constexpr (std::is_same_v<Value, double>) {
            value = real();
        } else if constexpr (std::is_same_v<Value, float>) {
            value = static_cast<float>(real());
        } else if constexpr (std::is_integral_v<Value> || std::is_enum_v<Value>) {
            using Scalar = typename ScalarOf<Value>::Type;
            value = static_cast<Value>(integer<Scalar>());
        } else if constexpr (IsDuration<Value>::value) {
            value = Value(static_cast<typename Value::rep>(integer<std::int64_t>()));
        } else if constexpr (std::is_same_v<Value, std::string>) {
            value = text();
        } else if constexpr (IsVector<Value>::value) {
            const std::size_t count = length();
            value.clear();
            value.resize(count);
            for (typename Value::value_type& element : value) {
                field(element);
            }
        } else if constexpr (IsArray<Value>::value) {
            for (typename Value::value_type& element : value) {
                field(element);
            }
        } else if constexpr (IsStxOptional<Value>::value) {
            if (byte() == 0U) {
                value = Value::none();
                return;
            }
            typename IsStxOptional<Value>::Contained contained{};
            field(contained);
            value = Value::of(std::move(contained));
        } else if constexpr (IsStdOptional<Value>::value) {
            if (byte() == 0U) {
                value.reset();
                return;
            }
            value.emplace();
            field(*value);
        } else {
            theme_bake::bake_fields(*this, value);
        }
    }

    void field(ImageId& value) {
        const std::string name = text();
        value = ImageId{};
        if (name.empty()) {
            return;
        }
        // Names the image for the painters (find_bundled_image), as the
        // compile's `url("bundle:...")` did.
        const BundledImage* const found = find_bundled_image(name);
        if (found != nullptr) {
            value = (*found).image;
        }
    }

    void field(FontFamilyId& value) {
        const std::string name = text();
        value = FontFamilyId{};
        if (name.empty()) {
            return;
        }
        const FontFamilyRecord* const record = font_family_named(name);
        if (record != nullptr) {
            value = (*record).id;
        }
    }

    void field(FontFamilyStackId& value) {
        const std::size_t count = length();
        std::vector<FontFamilyId> families(count);
        for (FontFamilyId& family : families) {
            field(family);
        }
        value = count == 0U ? FontFamilyStackId{} : register_font_family_stack(families);
    }

    void field(ControlRoleTable& value) {
        value = ControlRoleTable{};
        if (byte() == 0U) {
            return;
        }
        for (std::size_t role = 0U; role < ControlRoleTable::size(); ++role) {
            field(value[role]);
        }
    }

    void field(MaterialColourFilter& value) {
        if (byte() == 0U) {
            value.reset();
            return;
        }
        MaterialColourMatrix matrix{};
        field(matrix.values);
        if (byte() == 0U) {
            value = MaterialColourFilter(matrix);
            return;
        }
        MaterialColourTable table{};
        field(table.entries);
        value = MaterialColourFilter(matrix, table);
    }

    void field(const PrimitiveRegistry*& value) {
        static_cast<void>(byte());
        value = nullptr;
    }

    void field(std::vector<StockIconReplacement>& value) {
        value.clear();
        if (length() != 0U) {
            failed_ = true;
        }
    }

    [[nodiscard]] bool begin(const std::uint8_t kind) {
        for (const std::byte magic : bake_magic) {
            if (position_ >= bytes_.size() || bytes_[position_] != magic) {
                return false;
            }
            ++position_;
        }
        const bool same_kind = byte() == kind;
        const bool same_encoding = integer<std::uint32_t>() == encoding_version;
        const bool same_major = integer<std::uint16_t>() == current_engine_version.major;
        const bool same_minor = integer<std::uint16_t>() == current_engine_version.minor;
        return same_kind && same_encoding && same_major && same_minor && !failed_;
    }

    // The palette section where the bake has one. A bake written before
    // the section ends after its definition and reads as an empty palette.
    void palette(theme_language::KeptPalette& value) {
        value = theme_language::KeptPalette{};
        if (failed_ || position_ == bytes_.size()) {
            return;
        }
        if (byte() != palette_section) {
            failed_ = true;
            return;
        }
        field(value);
        // A palette has every slot or none.
        if (!value.empty() && value.size() != theme_language::palette_slot_count) {
            failed_ = true;
        }
    }

    // Whether the whole bake was read and nothing was left over.
    [[nodiscard]] bool whole() const noexcept { return !failed_ && position_ == bytes_.size(); }

private:
    [[nodiscard]] std::uint8_t byte() noexcept {
        if (position_ >= bytes_.size()) {
            failed_ = true;
            return 0U;
        }
        const std::uint8_t value = std::to_integer<std::uint8_t>(bytes_[position_]);
        ++position_;
        return value;
    }

    [[nodiscard]] std::uint64_t unsigned_integer() noexcept {
        std::uint64_t value = 0U;
        for (std::uint32_t shift = 0U; shift < 64U; shift += 7U) {
            const std::uint8_t part = byte();
            value |= static_cast<std::uint64_t>(part & 0x7FU) << shift;
            if ((part & 0x80U) == 0U) {
                return value;
            }
        }
        failed_ = true;
        return 0U;
    }

    template <class Integer> [[nodiscard]] Integer integer() noexcept {
        const std::uint64_t raw = unsigned_integer();
        if constexpr (std::is_signed_v<Integer>) {
            const std::int64_t wide = static_cast<std::int64_t>(raw >> 1U) ^ -static_cast<std::int64_t>(raw & 1U);
            return static_cast<Integer>(wide);
        } else {
            return static_cast<Integer>(raw);
        }
    }

    // A count of elements, each at least one byte: no larger than what is
    // left, so an impossible count allocates nothing.
    [[nodiscard]] std::size_t length() noexcept {
        const std::uint64_t count = unsigned_integer();
        if (count > bytes_.size() - std::min(position_, bytes_.size())) {
            failed_ = true;
            return 0U;
        }
        return static_cast<std::size_t>(count);
    }

    [[nodiscard]] double real() noexcept {
        const std::uint8_t tag = byte();
        if (tag == double_zero) {
            return 0.0;
        }
        const std::uint32_t width = tag == double_float ? 32U : 64U;
        if (tag != double_float && tag != double_full) {
            failed_ = true;
            return 0.0;
        }
        std::uint64_t bits = 0U;
        for (std::uint32_t shift = 0U; shift < width; shift += 8U) {
            bits |= static_cast<std::uint64_t>(byte()) << shift;
        }
        if (tag == double_float) {
            const float narrow = std::bit_cast<float>(static_cast<std::uint32_t>(bits));
            return static_cast<double>(narrow);
        }
        return std::bit_cast<double>(bits);
    }

    [[nodiscard]] std::string text() {
        const std::size_t count = length();
        std::string value{};
        if (failed_) {
            return value;
        }
        value.reserve(count);
        for (const std::byte byte : bytes_.subspan(position_, count)) {
            value.push_back(static_cast<char>(byte));
        }
        position_ += count;
        return value;
    }

    std::span<const std::byte> bytes_{};
    std::size_t position_{};
    bool failed_{};
};

} // namespace

ThemeBakeWrite write_theme_bake(ThemeDefinition definition, const std::size_t default_field) {
    BakeWriter writer(default_field);
    writer.begin(theme_kind);
    writer.field(definition);
    ThemeBakeWrite written = writer.finish();
    return written;
}

ThemeBakeWrite write_rule_sheet_bake(ThemeRuleSheet sheet, const std::size_t default_field) {
    BakeWriter writer(default_field);
    writer.begin(rule_sheet_kind);
    writer.field(sheet);
    ThemeBakeWrite written = writer.finish();
    return written;
}

ThemeBakeWrite write_theme_bake(ThemeDefinition definition, const theme_language::KeptPalette& palette) {
    BakeWriter writer(theme_bake_every_field);
    writer.begin(theme_kind);
    writer.field(definition);
    writer.palette(palette);
    ThemeBakeWrite written = writer.finish();
    return written;
}

bool read_theme_bake(const std::span<const std::byte> bytes, ThemeDefinition& definition) {
    theme_language::KeptPalette palette{};
    const bool read = read_theme_bake(bytes, definition, palette);
    return read;
}

bool read_theme_bake(const std::span<const std::byte> bytes, ThemeDefinition& definition,
                     theme_language::KeptPalette& palette) {
    BakeReader reader(bytes);
    if (!reader.begin(theme_kind)) {
        return false;
    }
    reader.field(definition);
    reader.palette(palette);
    return reader.whole();
}

std::shared_ptr<const Theme> theme_from_bake(const ThemeDefinition& definition,
                                             const theme_language::KeptPalette& palette) {
    std::shared_ptr<ThemeSourceRecord> record = make_library_shared<ThemeSourceRecord>();
    (*record).palette = palette;
    (*record).application_roles = definition.rules.application_roles;
    std::shared_ptr<const ThemeSourceRecord> kept(std::move(record));
    std::shared_ptr<const Theme> theme = ThemeAccess::create_holding(definition, {}, std::move(kept));
    return theme;
}

const theme_language::KeptPalette& theme_palette(const Theme& theme) noexcept {
    const theme_language::KeptPalette& palette = ThemeAccess::source(theme).palette;
    return palette;
}

bool read_rule_sheet_bake(const std::span<const std::byte> bytes, ThemeRuleSheet& sheet) {
    BakeReader reader(bytes);
    if (!reader.begin(rule_sheet_kind)) {
        return false;
    }
    reader.field(sheet);
    return reader.whole();
}

} // namespace gui_forms::detail

#pragma once

// The hosted protocol's field codec, private to GUI.Forms (src/): the
// little-endian writers and the bounded reader every payload encoder and
// decoder of hosted_protocol.cpp and hosted_program_wire.cpp uses, so both
// read the wire the same way.

#include "gui_forms/content/hosted/hosted_protocol.hpp"
#include "gui_forms/text/types/text_types.hpp"

#include <stxlib/casts.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail::hosted_wire {

// The controls' enumerations the wire carries as numbers, bounded here so
// the core reads them without naming a control type (manifests/layers.toml):
// MenuItemKind's highest value (submenu), ModelToolError's highest
// (expectation_failed) and its unknown_tool. hosted_document.cpp, in the
// controls, asserts each against its enumeration.
inline constexpr std::uint32_t menu_item_kind_last = 4U;
inline constexpr std::uint32_t model_tool_error_last = 19U;
inline constexpr std::uint32_t model_tool_error_unknown_tool = 14U;

inline void put_u32(std::vector<std::byte>& out, std::uint32_t value) {
    for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

inline void put_u64(std::vector<std::byte>& out, std::uint64_t value) {
    for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
        out.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

inline void put_f64(std::vector<std::byte>& out, double value) {
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
    put_u64(out, bits);
}

inline void put_text(std::vector<std::byte>& out, std::string_view text) {
    const std::uint32_t length = static_cast<std::uint32_t>(text.size());
    put_u32(out, length);
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
    out.insert(out.end(), bytes.begin(), bytes.end());
}

// Reads little-endian fields from a payload in order; any read past the end
// sets `failed` and yields zero, so a decoder checks once at the end.
class PayloadCursor final {
public:
    explicit PayloadCursor(std::span<const std::byte> payload) noexcept : payload_(payload) {}

    [[nodiscard]] std::uint32_t u32() noexcept {
        if (offset_ > payload_.size() || payload_.size() - offset_ < 4U) {
            failed_ = true;
            return 0U;
        }
        std::uint32_t value = 0U;
        for (std::uint32_t index = 0U; index < 4U; ++index) {
            // index: offset_ + 4 <= payload_.size(), checked above.
            const std::uint32_t part = std::to_integer<std::uint32_t>(payload_[offset_ + index]);
            value |= part << (index * 8U);
        }
        offset_ += 4U;
        return value;
    }

    [[nodiscard]] std::uint64_t u64() noexcept {
        const std::uint64_t low = u32();
        const std::uint64_t high = u32();
        const std::uint64_t value = low | (high << 32U);
        return value;
    }

    [[nodiscard]] double f64() noexcept {
        const std::uint64_t bits = u64();
        const double value = std::bit_cast<double>(bits);
        return value;
    }

    // A u32 length and that many bytes; false past the end.
    [[nodiscard]] bool text(std::string& out) {
        const std::uint32_t length = u32();
        if (failed_ || payload_.size() - offset_ < length) {
            failed_ = true;
            return false;
        }
        // index: offset_ + length <= payload_.size(), checked above.
        const char* const first = stxlib::byte_view<const char>(payload_.data() + offset_);
        out.assign(first, length);
        offset_ += length;
        return true;
    }

    [[nodiscard]] std::span<const std::byte> rest() const& noexcept {
        const std::span<const std::byte> remaining = payload_.subspan(offset_);
        return remaining;
    }
    std::span<const std::byte> rest() const&& = delete;

    // Whether every read stayed inside and the payload was used exactly.
    [[nodiscard]] bool complete() const noexcept {
        const bool result = !failed_ && offset_ == payload_.size();
        return result;
    }

    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    std::span<const std::byte> payload_;
    std::size_t offset_{};
    bool failed_{};
};

[[nodiscard]] inline bool flag_of(std::uint32_t value, bool& out) noexcept {
    if (value > 1U) {
        return false;
    }
    out = value == 1U;
    return true;
}

[[nodiscard]] inline bool finite_scale(double scale) noexcept {
    const bool result = std::isfinite(scale) && scale > 0.0;
    return result;
}

// A text field of at most `limit` bytes that is UTF-8.
[[nodiscard]] inline bool bounded_text(PayloadCursor& cursor, std::string& out, std::size_t limit) {
    if (!cursor.text(out)) {
        return false;
    }
    const bool result = out.size() <= limit && validate_utf8(out).valid();
    return result;
}

// An extent the frame can show: finite, not negative, at most the content
// frame limit.
[[nodiscard]] inline bool layer_extent(double value) noexcept {
    const bool result =
        std::isfinite(value) && value >= 0.0 && value <= static_cast<double>(maximum_content_frame_extent);
    return result;
}

inline void require_text(std::string_view text, std::size_t limit, const char* what) {
    if (text.size() > limit) {
        throw std::length_error(what);
    }
}

} // namespace gui_forms::detail::hosted_wire

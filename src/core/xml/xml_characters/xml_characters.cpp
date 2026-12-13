#include "xml_characters.hpp"
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

namespace {

[[nodiscard]] bool is_continuation(unsigned char byte) noexcept {
    const bool continuation = (byte & 0xC0U) == 0x80U;
    return continuation;
}

} // namespace

XmlDecodedCharacter decode_xml_utf8(std::string_view text, std::size_t offset) noexcept {
    const XmlDecodedCharacter invalid{};
    const std::size_t available = text.size() - offset;
    const unsigned char lead = static_cast<unsigned char>(text[offset]);
    if (lead < 0x80U) {
        const XmlDecodedCharacter ascii{.scalar = lead, .length = 1};
        return ascii;
    }
    // The second byte's admitted range depends on the lead byte (Unicode
    // table 3-7): this is what rejects overlong forms, surrogates and values
    // above U+10FFFF.
    std::uint32_t length = 0;
    unsigned char second_low = 0x80U;
    unsigned char second_high = 0xBFU;
    std::uint32_t scalar = 0;
    if (lead >= 0xC2U && lead <= 0xDFU) {
        length = 2;
        scalar = lead & 0x1FU;
    } else if (lead >= 0xE0U && lead <= 0xEFU) {
        length = 3;
        scalar = lead & 0x0FU;
        if (lead == 0xE0U) {
            second_low = 0xA0U;
        }
        if (lead == 0xEDU) {
            second_high = 0x9FU;
        }
    } else if (lead >= 0xF0U && lead <= 0xF4U) {
        length = 4;
        scalar = lead & 0x07U;
        if (lead == 0xF0U) {
            second_low = 0x90U;
        }
        if (lead == 0xF4U) {
            second_high = 0x8FU;
        }
    } else {
        return invalid;
    }
    if (available < length) {
        return invalid;
    }
    const unsigned char second = static_cast<unsigned char>(text[offset + 1U]);
    if (second < second_low || second > second_high) {
        return invalid;
    }
    scalar = (scalar << 6U) | (second & 0x3FU);
    for (std::uint32_t index = 2; index < length; ++index) {
        const unsigned char next = static_cast<unsigned char>(text[offset + index]);
        if (!is_continuation(next)) {
            return invalid;
        }
        scalar = (scalar << 6U) | (next & 0x3FU);
    }
    const XmlDecodedCharacter decoded{.scalar = scalar, .length = length};
    return decoded;
}

} // namespace gui_forms::detail

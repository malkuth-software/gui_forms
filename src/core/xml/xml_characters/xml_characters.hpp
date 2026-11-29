#pragma once

// UTF-8 decoding at an offset, kept for the theme tokenizer
// (src/core/theme_language/tokenizer), which reads theme sheets by the same
// rules. The XML reader and writer, and the XML character classes, moved to
// stxlib::xml in 1.0.7 (STXC audit item J8). Internal.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gui_forms::detail {

// One decoded UTF-8 sequence. length is the sequence's byte count, or zero
// when the bytes at the offset are not a well-formed UTF-8 sequence
// (overlong forms, surrogates, values above U+10FFFF and truncated
// sequences are all ill-formed).
struct XmlDecodedCharacter final {
    std::uint32_t scalar{};
    std::uint32_t length{};
};

// Decodes the sequence starting at offset; offset must be below text.size().
[[nodiscard]] XmlDecodedCharacter decode_xml_utf8(std::string_view text,
                                                  std::size_t offset) noexcept;

} // namespace gui_forms::detail

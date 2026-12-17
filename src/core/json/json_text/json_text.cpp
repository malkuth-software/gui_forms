// JSON text through a standard stream. See json_text.hpp.

#include "../../collections/array.hpp"
#include "json_text.hpp"

#include "gui_forms/text/types/text_types.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <ios>
#include <locale>
#include <string>
#include <system_error>

namespace gui_forms::detail {
namespace {

constexpr std::string_view hex_digits = "0123456789abcdef";

} // namespace

void prepare_json_stream(std::ostream& stream) {
    static_cast<void>(stream.imbue(std::locale::classic()));
}

void append_json_number(std::string& out, JsonNumber number) {
    // 32 characters hold the longest shortest form of a double
    // ("-2.2250738585072014e-308" is 24).
    stx::Array<char, 32> text{};
    if (!std::isfinite(number.value)) {
        out.append("null");
        return;
    }
    const std::to_chars_result written = std::to_chars(text.data(), text.data() + text.size(), number.value);
    if (written.ec != std::errc{}) {
        out.append("null");
        return;
    }
    out.append(text.data(), written.ptr);
}

std::ostream& operator<<(std::ostream& stream, JsonNumber number) {
    std::string text{};
    append_json_number(text, number);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    return stream;
}

void append_json_string(std::string& out, std::string_view value) {
    out.push_back('"');
    std::size_t offset = 0U;
    while (offset < value.size()) {
        const unsigned char character = static_cast<unsigned char>(value[offset]);
        if (character >= 0x80U) {
            const Utf8ScalarDecode decoded = decode_utf8_scalar(value, Utf8Offset(offset));
            if (decoded.valid) {
                out.append(value.data() + offset, decoded.length);
            } else {
                out.append("\\ufffd");
            }
            offset = offset + decoded.length;
            continue;
        }
        switch (character) {
        case '"': out.append("\\\""); break;
        case '\\': out.append("\\\\"); break;
        case '\n': out.append("\\n"); break;
        case '\r': out.append("\\r"); break;
        case '\t': out.append("\\t"); break;
        default:
            if (character < 0x20U) {
                const stx::Array<char, 6> escape{'\\', 'u', '0', '0', hex_digits[character >> 4U],
                                                 hex_digits[character & 0x0FU]};
                out.append(escape.data(), escape.size());
            } else {
                out.push_back(static_cast<char>(character));
            }
            break;
        }
        offset = offset + 1U;
    }
    out.push_back('"');
}

void append_json_string(std::ostream& stream, std::string_view value) {
    std::string text{};
    append_json_string(text, value);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
}

} // namespace gui_forms::detail

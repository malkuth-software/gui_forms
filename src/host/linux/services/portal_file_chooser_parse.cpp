#include "portal_file_chooser_parse.hpp"

#include <stxlib/text.hpp>

#include <cstring>
#include <utility>

namespace gui_forms::host::linux_detail {
namespace {

using stxlib::Byte;
using stxlib::TextView;
using stxlib::dbus::Reader;
using stxlib::dbus::Writer;

// The view of `text` for the wire, or empty when it is not well-formed
// UTF-8 (every request text is: HostServices checks them). Borrowed.
TextView wire_text(const std::string& text) noexcept {
    const stxlib::OperationResult<TextView> valid = stxlib::validate_utf8(text.data(), text.size());
    if (valid.failed()) {
        return TextView{};
    }
    return *valid.value();
}
TextView wire_text(const std::string&& text) = delete;

bool same(const TextView text, const char* const expected) noexcept {
    const std::size_t count = std::strlen(expected);
    const bool equal = text.count() == count && std::memcmp(text.data(), expected, count) == 0;
    return equal;
}

bool same_text(const TextView text, const std::string& expected) noexcept {
    const bool equal = text.count() == expected.size() && std::memcmp(text.data(), expected.data(), expected.size()) == 0;
    return equal;
}

// One extension as the portal's glob: "*" for any file, else "*." and each
// ASCII letter as a bracket of both cases ("*.[tT][xX][tT]"), since the
// request's extensions ignore case and a glob does not.
std::string extension_glob(const std::string& extension) {
    std::string glob{};
    if (extension == "*" || extension == "*.*") {
        glob = "*";
        return glob;
    }
    std::string_view rest = extension;
    while (!rest.empty() && (rest.front() == '*' || rest.front() == '.')) {
        rest.remove_prefix(1U);
    }
    glob = "*.";
    for (const char character : rest) {
        const bool lower = character >= 'a' && character <= 'z';
        const bool upper = character >= 'A' && character <= 'Z';
        if (!lower && !upper) {
            glob += character;
            continue;
        }
        const char small = lower ? character : static_cast<char>(character - 'A' + 'a');
        const char large = upper ? character : static_cast<char>(character - 'a' + 'A');
        glob += '[';
        glob += small;
        glob += large;
        glob += ']';
    }
    return glob;
}

// One filter, (sa(us)): its label and its globs (kind 0, a glob).
void write_filter(Writer& writer, const HostFileDialogFilter& filter, std::vector<std::string>& globs) {
    writer.begin_struct();
    writer.string(wire_text(filter.label));
    writer.begin_array("(us)");
    const std::size_t first = globs.size();
    for (const std::string& extension : filter.extensions) {
        globs.push_back(extension_glob(extension));
    }
    if (filter.extensions.empty()) {
        globs.push_back("*");
    }
    for (std::size_t index = first; index < globs.size(); ++index) {
        writer.begin_struct();
        writer.uint32(0U);
        writer.string(wire_text(globs[index]));
        writer.end_struct();
    }
    writer.end_array();
    writer.end_struct();
}

void begin_option(Writer& writer, const TextView key, const TextView contained) noexcept {
    writer.begin_dict_entry();
    writer.string(key);
    writer.begin_variant(contained);
}

void end_option(Writer& writer) noexcept {
    writer.end_variant();
    writer.end_dict_entry();
}

int hex_value(const char character) noexcept {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

// uris, as: each local path in order. False for another shape.
bool read_uris(Reader value, std::vector<std::string>& paths) {
    if (!same(value.contained(), "as")) {
        return false;
    }
    Reader uris{};
    if (!value.enter_array(uris)) {
        return false;
    }
    while (!uris.at_end()) {
        TextView uri{};
        if (!uris.string(uri)) {
            return false;
        }
        std::optional<std::string> path = path_from_file_uri(std::string_view(uri.data(), uri.count()));
        if (path) {
            paths.push_back(std::move(*path));
        }
    }
    return true;
}

// current_filter, (sa(us)): the request's filter with that label, if any.
bool read_current_filter(Reader value, const HostOpenFileDialogRequest& request,
                         stxlib::Optional<std::size_t>& chosen) {
    Reader filter{};
    TextView label{};
    if (!value.enter_struct(filter) || !filter.string(label) || !filter.skip() || !filter.at_end()) {
        return false;
    }
    for (std::size_t index = 0U; index < request.filters.size(); ++index) {
        if (same_text(label, request.filters[index].label)) {
            chosen = stxlib::Optional<std::size_t>::of(index);
            break;
        }
    }
    return true;
}

} // namespace

bool write_portal_open_file(stxlib::Vector<Byte>& body, const std::uint64_t parent_window, const std::string_view token,
                            const HostOpenFileDialogRequest& request) {
    constexpr char digits[] = "0123456789abcdef";
    std::string parent = "x11:";
    bool leading = true;
    for (int shift = 60; shift >= 0; shift -= 4) {
        const std::uint64_t nibble = (parent_window >> static_cast<unsigned>(shift)) & 0xfU;
        if (leading && nibble == 0U && shift != 0) {
            continue;
        }
        leading = false;
        parent += digits[nibble];
    }
    const std::string token_text(token);
    // Each glob is kept here while the writer runs: it copies them.
    std::vector<std::string> globs{};
    Writer writer(body);
    writer.string(wire_text(parent));
    writer.string(wire_text(request.title));
    writer.begin_array("{sv}");
    begin_option(writer, "handle_token", "s");
    writer.string(wire_text(token_text));
    end_option(writer);
    begin_option(writer, "modal", "b");
    writer.boolean(true);
    end_option(writer);
    begin_option(writer, "multiple", "b");
    writer.boolean(request.allow_multiple);
    end_option(writer);
    begin_option(writer, "directory", "b");
    writer.boolean(false);
    end_option(writer);
    if (!request.filters.empty()) {
        begin_option(writer, "filters", "a(sa(us))");
        writer.begin_array("(sa(us))");
        for (const HostFileDialogFilter& filter : request.filters) {
            write_filter(writer, filter, globs);
        }
        writer.end_array();
        end_option(writer);
        const std::size_t initial = request.initial_filter < request.filters.size() ? request.initial_filter : 0U;
        std::vector<std::string> current_globs{};
        begin_option(writer, "current_filter", "(sa(us))");
        write_filter(writer, request.filters[initial], current_globs);
        end_option(writer);
    }
    if (!request.initial_directory.empty()) {
        begin_option(writer, "current_folder", "ay");
        writer.begin_array("y");
        for (const char character : request.initial_directory) {
            writer.byte_value(static_cast<std::uint8_t>(character));
        }
        writer.byte_value(0U);
        writer.end_array();
        end_option(writer);
    }
    writer.end_array();
    const bool written = writer.complete();
    return written;
}

std::string portal_request_path(const std::string_view unique_name, const std::string_view token) {
    std::string path = "/org/freedesktop/portal/desktop/request/";
    std::string_view sender = unique_name;
    if (!sender.empty() && sender.front() == ':') {
        sender.remove_prefix(1U);
    }
    for (const char character : sender) {
        path += character == '.' ? '_' : character;
    }
    path += '/';
    path += token;
    return path;
}

std::optional<std::string> path_from_file_uri(const std::string_view uri) {
    constexpr std::string_view scheme = "file://";
    if (uri.size() < scheme.size() || uri.substr(0U, scheme.size()) != scheme) {
        return std::nullopt;
    }
    std::string_view rest = uri.substr(scheme.size());
    constexpr std::string_view local_host = "localhost";
    if (rest.size() >= local_host.size() && rest.substr(0U, local_host.size()) == local_host) {
        rest.remove_prefix(local_host.size());
    }
    if (rest.empty() || rest.front() != '/') {
        return std::nullopt;
    }
    std::string path{};
    path.reserve(rest.size());
    for (std::size_t index = 0U; index < rest.size(); ++index) {
        const char character = rest[index];
        if (character != '%') {
            path += character;
            continue;
        }
        if (index + 2U >= rest.size()) {
            return std::nullopt;
        }
        const int high = hex_value(rest[index + 1U]);
        const int low = hex_value(rest[index + 2U]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        const char decoded = static_cast<char>((high << 4) | low);
        if (decoded == '\0') {
            return std::nullopt;
        }
        path += decoded;
        index += 2U;
    }
    const stxlib::OperationResult<TextView> valid = stxlib::validate_utf8(path.data(), path.size());
    if (valid.failed()) {
        return std::nullopt;
    }
    return path;
}

bool read_portal_open_file_response(Reader body, const HostOpenFileDialogRequest& request, PortalFileChoice& choice) {
    PortalFileChoice read{};
    Reader results{};
    if (!body.uint32(read.response) || !body.enter_array(results)) {
        return false;
    }
    while (!results.at_end()) {
        Reader entry{};
        TextView key{};
        Reader value{};
        if (!results.enter_dict_entry(entry) || !entry.string(key) || !entry.enter_variant(value) || !entry.at_end()) {
            return false;
        }
        if (same(key, "uris")) {
            if (!read_uris(value, read.paths)) {
                return false;
            }
        } else if (same(key, "current_filter")) {
            if (!read_current_filter(value, request, read.chosen_filter)) {
                return false;
            }
        }
    }
    if (!body.at_end()) {
        return false;
    }
    choice = std::move(read);
    return true;
}

} // namespace gui_forms::host::linux_detail

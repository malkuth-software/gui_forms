// The GUI.Forms helpbook compiler (help plan stage 4): the help pass of the
// language files at build time. It reads a program's built-in language
// file, and optionally one translation, compiles the helpbook section the
// program's HelpBookSystem would compile at run time (validation, the
// contents, the keyword index, the HelpIndex, the link table), and writes
// the section's bytes, so a broken link or a Show me link to a control the
// program does not have fails the build instead of reaching a user. Shipped
// in the SDK and run by gui_forms_embed_helpbook (cmake/GUIFormsHelpbook.cmake).
//
//   gui_forms_helpbook_compiler --built-in <locale file>
//                               [--translation <locale file>]
//                               [--structure <structure file>]...
//                               [--output <section file>]
//                               [--embed <C++ file> --function <name> [--namespace <name>]]
//
// A structure file names the program's structure the section is checked
// against, one entry a line ('#' starts a comment):
//
//   window <stable ID> [name]
//   group <depth> <stable ID> [name]
//   control <depth> <stable ID> [name]
//   topic <stable ID> top|after|under [anchor]
//
// window, group and control are the nodes append_help_skeleton walks, in
// its order (depth first; a window's depth is 0); topic places a
// stand-alone topic as a HelpTopicRecord does. The program's run-time
// skeleton must agree with it: the structure file is what the build knows.
//
// --embed writes a C++ source defining
//   std::span<const std::byte> <namespace>::<function>() noexcept;
// over the section's bytes, which the program passes to
// read_helpbook_section. Every rejection goes to standard error, one per
// line. Exit status: 0 compiled, 1 rejected, 2 usage or I/O.

#include "gui_forms/help/help_contents/help_contents.hpp"
#include "gui_forms/help/help_records/help_records.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"
#include "gui_forms/text/locale_file/locale_file.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::int32_t exit_compiled = 0;
constexpr std::int32_t exit_rejected = 1;
constexpr std::int32_t exit_usage = 2;
// The deepest a structure line may nest: the window's own nesting bound.
constexpr std::uint32_t maximum_structure_depth = 4096U;

struct Options final {
    std::string built_in{};
    std::string translation{};
    std::vector<std::string> structures{};
    std::string output{};
    std::string embed{};
    std::string function{};
    std::string name_space{};
};

// The bytes of `path`, or none when it cannot be read.
std::optional<std::string> read_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    std::ostringstream bytes{};
    bytes << stream.rdbuf();
    return bytes.str();
}

bool write_file(const std::string& path, std::string_view bytes) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        return false;
    }
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(stream);
}

[[nodiscard]] bool identifier(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    for (std::size_t index = 0U; index < text.size(); ++index) {
        const char c = text[index];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if (!letter && !(digit && index > 0U)) {
            return false;
        }
    }
    return true;
}

// A namespace: identifiers joined by "::".
[[nodiscard]] bool qualified_identifier(std::string_view text) noexcept {
    // Each part is cut off the front of `rest`, which never reads past
    // its end (no substr, nothing to fail).
    std::string_view rest = text;
    while (true) {
        const std::size_t colons = rest.find("::");
        std::string_view part = rest;
        if (colons != std::string_view::npos) {
            part.remove_suffix(rest.size() - colons);
        }
        if (!identifier(part)) {
            return false;
        }
        if (colons == std::string_view::npos) {
            return true;
        }
        rest.remove_prefix(colons + 2U);
    }
}

// An argument as text. The arguments before argc are never null (C++
// [basic.start.main]); a null one reads as empty all the same, since a view
// of a null pointer is undefined.
std::string_view argument_text(const char* const text) noexcept {
    if (text == nullptr) {
        return std::string_view{};
    }
    return std::string_view(text);
}

std::optional<Options> parse_arguments(std::int32_t argc, char** argv) {
    Options options{};
    for (std::int32_t index = 1; index < argc; ++index) {
        const std::string_view argument = argument_text(argv[index]);
        const bool has_value = index + 1 < argc && argv[index + 1] != nullptr;
        if (argument.empty() || !has_value) {
            std::cerr << "gui_forms_helpbook_compiler: " << argument << " needs a value\n";
            return std::nullopt;
        }
        const std::string value(argument_text(argv[index + 1]));
        ++index;
        if (argument == "--built-in") {
            options.built_in = value;
        } else if (argument == "--translation") {
            options.translation = value;
        } else if (argument == "--structure") {
            options.structures.push_back(value);
        } else if (argument == "--output") {
            options.output = value;
        } else if (argument == "--embed") {
            options.embed = value;
        } else if (argument == "--function") {
            options.function = value;
        } else if (argument == "--namespace") {
            options.name_space = value;
        } else {
            std::cerr << "gui_forms_helpbook_compiler: unknown option " << argument << "\n";
            return std::nullopt;
        }
    }
    if (options.built_in.empty()) {
        std::cerr << "gui_forms_helpbook_compiler: --built-in names the built-in language file\n";
        return std::nullopt;
    }
    if (!options.embed.empty() && !identifier(options.function)) {
        std::cerr << "gui_forms_helpbook_compiler: --embed needs --function, one C++ identifier\n";
        return std::nullopt;
    }
    if (!options.name_space.empty() && !qualified_identifier(options.name_space)) {
        std::cerr << "gui_forms_helpbook_compiler: --namespace is identifiers joined by ::\n";
        return std::nullopt;
    }
    return options;
}

// The line's words: the first `count` split on spaces, the rest kept whole
// (a name may hold spaces).
std::vector<std::string> split_line(std::string_view line, std::size_t count) {
    std::vector<std::string> words{};
    std::size_t at = 0U;
    while (at < line.size() && words.size() < count) {
        while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) {
            ++at;
        }
        if (at >= line.size()) {
            break;
        }
        if (words.size() + 1U == count) {
            std::string_view rest = line.substr(at);
            while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == '\r')) {
                rest.remove_suffix(1U);
            }
            words.emplace_back(rest);
            break;
        }
        std::size_t end = at;
        while (end < line.size() && line[end] != ' ' && line[end] != '\t' && line[end] != '\r') {
            ++end;
        }
        words.emplace_back(line.substr(at, end - at));
        at = end;
    }
    return words;
}

[[nodiscard]] std::optional<std::uint32_t> depth_of(std::string_view text) noexcept {
    if (text.empty() || text.size() > 4U) {
        return std::nullopt;
    }
    std::uint32_t depth = 0U;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        depth = depth * 10U + static_cast<std::uint32_t>(c - '0');
    }
    if (depth > maximum_structure_depth) {
        return std::nullopt;
    }
    return depth;
}

// Reads one structure file into the skeleton and the topic places; false,
// naming the line, on a malformed one.
bool read_structure(const std::string& path, std::string_view text,
                    std::vector<gui_forms::HelpSkeletonNode>& skeleton,
                    std::vector<gui_forms::HelpTopicPlacement>& topics) {
    std::size_t line_number = 0U;
    std::size_t start = 0U;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::string_view line = text.substr(start, end == std::string_view::npos ? text.npos : end - start);
        start = end == std::string_view::npos ? text.size() + 1U : end + 1U;
        ++line_number;
        const std::vector<std::string> head = split_line(line, 1U);
        if (head.empty() || head.front().starts_with('#')) {
            continue;
        }
        const std::vector<std::string> first = split_line(line, 2U);
        const std::string_view kind = first.empty() ? std::string_view{} : std::string_view(first.front());
        bool valid = false;
        if (kind == "window") {
            const std::vector<std::string> words = split_line(line, 3U);
            if (words.size() >= 2U) {
                gui_forms::HelpSkeletonNode node{};
                node.kind = gui_forms::HelpSkeletonKind::window;
                node.stable_id = words[1];
                node.name = words.size() > 2U ? words[2] : std::string{};
                skeleton.push_back(std::move(node));
                valid = true;
            }
        } else if (kind == "group" || kind == "control") {
            const std::vector<std::string> words = split_line(line, 4U);
            const std::optional<std::uint32_t> depth =
                words.size() >= 3U ? depth_of(words[1]) : std::optional<std::uint32_t>{};
            if (depth.has_value() && *depth > 0U) {
                gui_forms::HelpSkeletonNode node{};
                node.kind = kind == "group" ? gui_forms::HelpSkeletonKind::group : gui_forms::HelpSkeletonKind::control;
                node.depth = *depth;
                node.stable_id = words[2];
                node.name = words.size() > 3U ? words[3] : std::string{};
                skeleton.push_back(std::move(node));
                valid = true;
            }
        } else if (kind == "topic") {
            const std::vector<std::string> words = split_line(line, 4U);
            if (words.size() >= 3U) {
                gui_forms::HelpTopicPlacement place{};
                place.stable_id = words[1];
                valid = true;
                if (words[2] == "top") {
                    place.kind = gui_forms::HelpPlaceKind::top;
                } else if (words[2] == "after") {
                    place.kind = gui_forms::HelpPlaceKind::after;
                } else if (words[2] == "under") {
                    place.kind = gui_forms::HelpPlaceKind::under;
                } else {
                    valid = false;
                }
                place.anchor = words.size() > 3U ? words[3] : std::string{};
                if (place.kind != gui_forms::HelpPlaceKind::top && place.anchor.empty()) {
                    valid = false;
                }
                if (valid) {
                    topics.push_back(std::move(place));
                }
            }
        }
        if (!valid) {
            std::cerr << path << ":" << line_number << ": not a structure line (window, group, control or topic)\n";
            return false;
        }
    }
    return true;
}

bool load_locale(gui_forms::LocaleCatalog& locale, const std::string& path, bool built_in) {
    const std::optional<std::string> text = read_file(path);
    if (!text.has_value()) {
        std::cerr << "gui_forms_helpbook_compiler: cannot read " << path << "\n";
        return false;
    }
    const gui_forms::LocaleReadResult result = built_in ? locale.load_built_in(*text) : locale.load_translation(*text);
    if (!result) {
        std::cerr << path << ":" << result.position.line << ": " << gui_forms::locale_file_error_name(result.error)
                  << "\n";
        return false;
    }
    return true;
}

// The C++ source over `bytes`: an array of the bytes and the function
// lending them.
std::string embedded_source(const Options& options, const std::vector<std::byte>& bytes) {
    std::string source = "// Generated by gui_forms_helpbook_compiler from " + options.built_in +
                         (options.translation.empty() ? std::string() : " and " + options.translation) +
                         ". Do not edit.\n#include <cstddef>\n#include <span>\n\n";
    if (!options.name_space.empty()) {
        source += "namespace " + options.name_space + " {\n";
    }
    source += "namespace {\nalignas(8) constexpr unsigned char helpbook_bytes[] = {";
    for (std::size_t index = 0U; index < bytes.size(); ++index) {
        if (index % 16U == 0U) {
            source += "\n   ";
        }
        source += " " + std::to_string(static_cast<std::uint32_t>(bytes[index])) + ",";
    }
    if (bytes.empty()) {
        source += "0";
    }
    source += "\n};\n} // namespace\n\nstd::span<const std::byte> " + options.function + "() noexcept {\n";
    source += "    return std::as_bytes(std::span<const unsigned char>(helpbook_bytes, " +
              std::to_string(bytes.size()) + "U));\n}\n";
    if (!options.name_space.empty()) {
        source += "} // namespace " + options.name_space + "\n";
    }
    return source;
}

std::int32_t run_program(std::int32_t argc, char** argv) {
    const std::optional<Options> parsed = parse_arguments(argc, argv);
    if (!parsed.has_value()) {
        return exit_usage;
    }
    const Options& options = *parsed;
    std::vector<gui_forms::HelpSkeletonNode> skeleton{};
    std::vector<gui_forms::HelpTopicPlacement> topics{};
    for (const std::string& path : options.structures) {
        const std::optional<std::string> text = read_file(path);
        if (!text.has_value()) {
            std::cerr << "gui_forms_helpbook_compiler: cannot read " << path << "\n";
            return exit_usage;
        }
        if (!read_structure(path, *text, skeleton, topics)) {
            return exit_rejected;
        }
    }
    gui_forms::LocaleCatalog locale{};
    if (!load_locale(locale, options.built_in, true)) {
        return exit_rejected;
    }
    if (!options.translation.empty() && !load_locale(locale, options.translation, false)) {
        return exit_rejected;
    }
    gui_forms::HelpCatalog catalog{};
    catalog.adopt_locale(locale);
    gui_forms::HelpBookCompileOptions compile_options{};
    compile_options.plural_suffixes = locale.plural_suffixes();
    // The structure files declare the program's whole structure: with them
    // a Show me link to a control they lack fails the build. Without any,
    // there is no structure to check against.
    compile_options.structure_is_complete = !options.structures.empty();
    const gui_forms::HelpBookCompileResult compiled =
        gui_forms::compile_helpbook_section(catalog, skeleton, topics, compile_options);
    for (const gui_forms::HelpEntryRejection& rejection : compiled.rejections) {
        std::cerr << (options.translation.empty() ? options.built_in : options.translation) << ": "
                  << rejection.stable_id << ": " << gui_forms::help_entry_refusal_name(rejection.reason)
                  << (rejection.detail.empty() ? std::string() : " " + rejection.detail) << "\n";
    }
    if (!compiled.succeeded()) {
        return exit_rejected;
    }
    std::vector<std::byte> bytes{};
    gui_forms::write_helpbook_section(compiled.section, bytes);
    if (!options.output.empty()) {
        std::string raw{};
        raw.reserve(bytes.size());
        for (const std::byte byte : bytes) {
            raw.push_back(static_cast<char>(byte));
        }
        if (!write_file(options.output, raw)) {
            std::cerr << "gui_forms_helpbook_compiler: cannot write " << options.output << "\n";
            return exit_usage;
        }
    }
    if (!options.embed.empty() && !write_file(options.embed, embedded_source(options, bytes))) {
        std::cerr << "gui_forms_helpbook_compiler: cannot write " << options.embed << "\n";
        return exit_usage;
    }
    return exit_compiled;
}

} // namespace

// The program's entry, its declared exception edge (STXC-EXC): a standard
// exception the run lets out (an allocation, a stream) is reported and the
// program exits with the usage-or-I/O status, never std::terminate.
int main(int argc, char** argv) {
    try {
        return run_program(argc, argv);
    } catch (const std::exception& error) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "gui_forms_helpbook_compiler: %s\n", error.what()));
        return exit_usage;
    }
}

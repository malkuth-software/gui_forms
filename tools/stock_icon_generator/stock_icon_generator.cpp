// The stock icon pack's build-time generator. CMakeLists.txt builds it for
// the host and runs it to read the committed Heroicons SVG files
// (assets/icons/heroicons/) with stx_svg, under its icon limits, into one
// stx_svg pack (stx_svg/pack.hpp), written as C++ source to
// <build>/generated/stock_icons/stock_icon_data.inc, which stock_icons.cpp
// compiles in (DESIGN_OUTPUT_FIRST.md, Q1: the generalised ID pack).
//
// Each drawing is named "<grid>/<style>/<name>" ("24/outline/academic-cap"),
// its path under the source folder without the extension; the pack sorts
// them by name. Only the four authored folders are read.
//
// Beside the pack it writes the set's index as constant tables, so that a
// lookup by name or variant allocates nothing and needs nothing built at
// run time (no first-use population, owner ruling): `names`, every icon
// name sorted bytewise, and `variants`, each drawing's name index, style
// (0 outline, 1 solid), grid and pack entry, sorted by name, style and grid.
//
// Usage: gui_forms_stock_icon_generator --source DIR --output FILE
// Exit status 0 when FILE is written; 1 with a message naming the file when
// an SVG file does not read, reads with anything skipped (a stock icon is
// drawn whole or not at all) or draws nothing; 2 for bad arguments. A failure leaves FILE
// as it was (the text is written whole, after every file is read).

#include "../../src/platform/library_files.hpp"

#include "stx_svg/pack.hpp"
#include "stx_svg/reader.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>
#include <stxlib/path.hpp>
#include <stxlib/result.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view source_name = "Heroicons v2.2.0 (tailwindlabs/heroicons, commit ca7b62e)";

constexpr std::string_view variant_directories[] = {"24/outline", "24/solid", "20/solid", "16/solid"};

// A file that does not read, or an unreadable tree.
class GeneratorError final : public std::runtime_error {
public:
    explicit GeneratorError(const std::string& message) : std::runtime_error(message) {}
};

struct Source final {
    std::string name{};
    std::filesystem::path path{};
};

struct SourceBefore final {
    bool operator()(const Source& left, const Source& right) const noexcept { return left.name < right.name; }
};

std::vector<char> read_file(const std::filesystem::path& path) {
    const std::optional<std::vector<std::byte>> read =
        gui_forms::platform::read_file_bytes(path, std::numeric_limits<std::size_t>::max());
    if (!read.has_value()) {
        throw GeneratorError(path.string() + ": cannot be read");
    }
    const char* const first = stxlib::byte_view<const char>((*read).data());
    std::vector<char> contents(first, first + (*read).size());
    return contents;
}

std::vector<Source> list_sources(const std::filesystem::path& source) {
    std::vector<Source> sources;
    for (const std::string_view directory : variant_directories) {
        const std::filesystem::path folder = source / std::filesystem::path(directory);
        if (!gui_forms::platform::names_directory(folder)) {
            throw GeneratorError(folder.string() + " is missing");
        }
        std::vector<gui_forms::platform::ListedEntry> entries{};
        if (!gui_forms::platform::list_directory_entries(folder, entries)) {
            throw GeneratorError(folder.string() + " cannot be listed");
        }
        for (const gui_forms::platform::ListedEntry& entry : entries) {
            if (entry.path.extension().string() != ".svg") {
                continue;
            }
            Source found{};
            found.name = std::string(directory) + "/" + entry.path.stem().string();
            found.path = folder / entry.path.filename();
            sources.push_back(std::move(found));
        }
    }
    std::sort(sources.begin(), sources.end(), SourceBefore{});
    return sources;
}

std::vector<std::byte> build_pack(const std::vector<Source>& sources) {
    std::vector<stx_svg::OwnedDrawing> drawings;
    drawings.reserve(sources.size());
    for (const Source& source : sources) {
        const std::vector<char> text = read_file(source.path);
        stx_svg::OwnedDrawing owned = stx_svg::read_drawing(text, stx_svg::icon_limits());
        if (!owned.succeeded()) {
            const stx_svg::ReadFailure& failure = owned.failure();
            throw GeneratorError(source.path.string() + ": " + std::string(stx_svg::read_error_name(failure.error)) +
                                 " (line " + std::to_string(static_cast<std::uint32_t>(failure.line)) + ", column " +
                                 std::to_string(static_cast<std::uint32_t>(failure.column)) + ")");
        }
        const stx_svg::Diagnostics& diagnostics = owned.drawing().diagnostics();
        for (std::size_t kind = 0U; kind < stx_svg::skipped_kinds; ++kind) {
            if (diagnostics.counts[kind] == 0U) {
                continue;
            }
            throw GeneratorError(source.path.string() + ": skipped " +
                                 std::string(stx_svg::skipped_name(static_cast<stx_svg::Skipped>(kind))));
        }
        bool draws = false;
        for (const stx_svg::Draw& draw : owned.drawing().draws()) {
            draws = draws || draw.kind == stx_svg::DrawKind::fill || draw.kind == stx_svg::DrawKind::stroke;
        }
        if (!draws) {
            throw GeneratorError(source.path.string() + ": draws nothing");
        }
        drawings.push_back(std::move(owned));
    }
    std::vector<stx_svg::PackInput> inputs;
    inputs.reserve(sources.size());
    for (std::size_t index = 0U; index < sources.size(); ++index) {
        inputs.push_back(stx_svg::PackInput{sources[index].name, drawings[index].drawing().bytes()});
    }
    std::vector<std::byte> pack;
    if (!stx_svg::write_pack(inputs, pack)) {
        throw GeneratorError("the pack cannot be written (a repeated name?)");
    }
    return pack;
}

// One row of the variants table, as the run-time records hold it
// (stock_icon_records.hpp, VariantRecord).
struct VariantRow final {
    std::uint32_t name{0U};
    std::uint32_t style{0U};
    std::uint32_t grid{0U};
    std::uint32_t entry{0U};
};

struct VariantRowBefore final {
    bool operator()(const VariantRow& left, const VariantRow& right) const noexcept {
        if (left.name != right.name) {
            return left.name < right.name;
        }
        if (left.style != right.style) {
            return left.style < right.style;
        }
        return left.grid < right.grid;
    }
};

// The set's index of `pack`: its names, sorted and unique, into `names`,
// and its variants into `rows`.
void index_pack(const std::vector<std::byte>& pack, std::vector<std::string>& names, std::vector<VariantRow>& rows) {
    stx_svg::OpenError error{};
    const stx_svg::Pack opened = stx_svg::Pack::open(pack, error);
    if (!opened.valid()) {
        throw GeneratorError("the written pack does not open");
    }
    struct Split final {
        std::string name{};
        VariantRow row{};
    };
    std::vector<Split> split;
    for (std::size_t entry = 0U; entry < opened.count(); ++entry) {
        const std::string_view full = opened.name(entry);
        const std::size_t first = full.find('/');
        const std::size_t second = full.find('/', first + 1U);
        Split item{};
        item.name = std::string(full.substr(second + 1U));
        const std::string_view grid = full.substr(0U, first);
        const std::string_view style = full.substr(first + 1U, second - first - 1U);
        item.row.grid = grid == "16" ? 16U : (grid == "20" ? 20U : 24U);
        item.row.style = style == "solid" ? 1U : 0U;
        item.row.entry = static_cast<std::uint32_t>(entry);
        split.push_back(std::move(item));
        names.push_back(split.back().name);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (names.size() > 0xFFFFU || opened.count() > 0xFFFFU) {
        throw GeneratorError("more than 65535 icons");
    }
    for (Split& item : split) {
        const std::vector<std::string>::const_iterator at = std::lower_bound(names.cbegin(), names.cend(), item.name);
        item.row.name = static_cast<std::uint32_t>(at - names.cbegin());
        rows.push_back(item.row);
    }
    std::sort(rows.begin(), rows.end(), VariantRowBefore{});
}

std::string render(const std::vector<std::byte>& pack, const std::size_t count) {
    std::vector<std::string> names;
    std::vector<VariantRow> rows;
    index_pack(pack, names, rows);
    std::string output;
    output.reserve(pack.size() * 4U + 1024U);
    output += "// Generated by gui_forms_stock_icon_generator from ";
    output += source_name;
    output += ".\n// Do not edit: ";
    output += std::to_string(count);
    output += " drawings in one stx_svg pack (stx_svg/pack.hpp).\n";
    output += "// clang-format off\n";
    output += "namespace gui_forms::detail::stock_icon_data {\n\n";
    output += "alignas(8) inline constexpr unsigned char pack[] = {";
    for (std::size_t index = 0U; index < pack.size(); ++index) {
        if (index % 24U == 0U) {
            output += "\n   ";
        }
        output += ' ';
        output += std::to_string(static_cast<std::uint32_t>(pack[index]));
        output += ',';
    }
    output += "\n};\n";
    output += "inline constexpr std::size_t pack_size = " + std::to_string(static_cast<std::size_t>(pack.size())) + "U;\n\n";
    output += "inline constexpr std::string_view names[] = {";
    for (const std::string& name : names) {
        output += "\n    \"";
        output += name;
        output += "\",";
    }
    output += "\n};\n\n";
    output += "inline constexpr VariantRecord variants[] = {";
    for (const VariantRow& row : rows) {
        output += "\n    {" + std::to_string(row.name) + "U, " + std::to_string(row.style) + "U, " +
                  std::to_string(row.grid) + "U, " + std::to_string(row.entry) + "U},";
    }
    output += "\n};\n\n";
    output += "} // namespace gui_forms::detail::stock_icon_data\n";
    output += "// clang-format on\n";
    return output;
}

void write_whole(const std::filesystem::path& output, const std::string& text) {
    // A missing parent is made first; a failure shows in the write below.
    if (output.has_parent_path()) {
        static_cast<void>(gui_forms::platform::create_directories(output.parent_path()));
    }
    // STXlib's write_file writes a temporary file beside the output and
    // renames it over.
    const stxlib::OperationResult<stxlib::Path> target = gui_forms::platform::stxlib_path(output);
    if (target.failed()) {
        throw GeneratorError(output.string() + ": cannot be named");
    }
    const stxlib::View<stxlib::Byte> content(stxlib::byte_view<const stxlib::Byte>(text.data()),
                                             static_cast<stxlib::usize>(text.size()));
    const stxlib::OperationStatus written = stxlib::write_file(*target.value(), content, stxlib::Durability::none);
    if (written.failed()) {
        throw GeneratorError(output.string() + ": cannot be replaced");
    }
}

// The program, run by main.
std::int32_t run_program(std::int32_t argument_count, char** arguments) {
    std::optional<std::filesystem::path> source{};
    std::optional<std::filesystem::path> output{};
    for (std::int32_t index = 1; index < argument_count; ++index) {
        const char* const given = arguments[index];
        const std::string_view argument = given != nullptr ? std::string_view(given) : std::string_view{};
        const bool has_value = index + 1 < argument_count;
        if (argument == "--source" && has_value) {
            ++index;
            source = std::filesystem::path(arguments[index]);
        } else if (argument == "--output" && has_value) {
            ++index;
            output = std::filesystem::path(arguments[index]);
        } else {
            std::cerr << "usage: gui_forms_stock_icon_generator --source DIR --output FILE\n";
            return 2;
        }
    }
    if (!source || !output) {
        std::cerr << "usage: gui_forms_stock_icon_generator --source DIR --output FILE\n";
        return 2;
    }
    try {
        const std::vector<Source> sources = list_sources(*source);
        const std::vector<std::byte> pack = build_pack(sources);
        write_whole(*output, render(pack, sources.size()));
    } catch (const GeneratorError& error) {
        std::cerr << "stock_icon_generator: " << error.what() << '\n';
        return 1;
    }
    return 0;
}

} // namespace

// The program's entry: a standard exception the run lets out (an
// allocation) is reported and the program exits with failure, never
// std::terminate (STXC A5).
int main(int argument_count, char** arguments) {
    try {
        return run_program(argument_count, arguments);
    } catch (const std::exception& error) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "stock_icon_generator: %s\n", error.what()));
        return EXIT_FAILURE;
    }
}

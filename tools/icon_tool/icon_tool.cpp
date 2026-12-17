// gui_forms_icon_tool: GUI.Forms application identity's build-time tool
// (cmake/GUIFormsApplicationIdentity.cmake). From one source image, an SVG
// file or a PNG file of at least 256 pixels a side, it writes each
// platform's icon container and the identity the program compiles in:
//
//   --ico FILE        a Windows icon: 16, 20, 24, 32, 40, 48, 64, 96, 128
//                     and 256 pixels; 32-bit DIB entries up to 48 pixels
//                     (what every Windows shell reads), PNG entries above;
//   --icns FILE       a macOS icon: icp4, icp5, ic11, ic07, ic12, ic08,
//                     ic13, ic09, ic14 and ic10 (16 to 1024 pixels), PNG
//                     entries, those larger than a PNG source left out;
//   --hicolor DIR     the freedesktop icon theme's sizes,
//                     DIR/<n>x<n>/apps/<identifier>.png for 16, 22, 24, 32,
//                     48, 64, 96, 128, 256 and 512 (512 when the source has
//                     it);
//   --runtime FILE    C++ source defining
//                     gui_forms::detail::program_application_identity: the
//                     identity's texts and, with --runtime-icon, the icon
//                     at 16, 32, 48, 64, 128 and 256 pixels as PNG files
//                     (gui_forms/application/application_identity).
//
// An SVG source is drawn at each size by GUI.Forms' vector drawing
// (VectorDrawing::rasterize); a PNG source is decoded by GUI.Forms' PNG
// path, centred on a square when it is not one, and reduced to each size by
// area averaging of premultiplied pixels. Every PNG is written by stx_png.
// No ImageMagick, iconutil or host image service is used, so a cross build
// on any host writes the same bytes.
//
// Usage: gui_forms_icon_tool --source FILE --name TEXT --identifier ID
//            --version TEXT --vendor TEXT [--description TEXT]
//            [--copyright TEXT] [--website TEXT] [--ico FILE] [--icns FILE]
//            [--hicolor DIR] [--runtime FILE] [--runtime-icon]
// Exit status 0 when every output is written; 1 with a message naming the
// file when the source does not read, draws incompletely or is too small,
// or an output cannot be written; 2 for bad arguments. Each output is
// written whole (STXlib's write_file replaces it), after the source read.

#include "../../src/core/image/png_pixels.hpp"
#include "../../src/core/image/png_writer.hpp"
#include "../../src/platform/library_files.hpp"

#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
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

namespace gf = gui_forms;

// A source that does not read, or an output that cannot be written.
class IconToolError final : public std::runtime_error {
public:
    explicit IconToolError(const std::string& message) : std::runtime_error(message) {}
};

// The sizes each container holds, smallest first.
constexpr std::array<std::uint32_t, 10> ico_sides{16U, 20U, 24U, 32U, 40U, 48U, 64U, 96U, 128U, 256U};
// Entries up to this side are DIBs; larger ones are PNG files.
constexpr std::uint32_t largest_dib_side = 48U;
constexpr std::array<std::uint32_t, 10> hicolor_sides{16U, 22U, 24U, 32U, 48U, 64U, 96U, 128U, 256U, 512U};
constexpr std::array<std::uint32_t, 6> runtime_sides{16U, 32U, 48U, 64U, 128U, 256U};

// One icns entry: its four-character type and its side in pixels.
struct IcnsEntry final {
    std::array<char, 4> type{};
    std::uint32_t side{};
};

// Apple's PNG-bearing types (icns, "Icon Family Resource"): the 1x and 2x
// pairs of each point size.
constexpr std::array<IcnsEntry, 10> icns_entries{{
    {{'i', 'c', 'p', '4'}, 16U},   {{'i', 'c', 'p', '5'}, 32U},  {{'i', 'c', '1', '1'}, 32U},
    {{'i', 'c', '0', '7'}, 128U},  {{'i', 'c', '1', '2'}, 64U},  {{'i', 'c', '0', '8'}, 256U},
    {{'i', 'c', '1', '3'}, 256U},  {{'i', 'c', '0', '9'}, 512U}, {{'i', 'c', '1', '4'}, 512U},
    {{'i', 'c', '1', '0'}, 1024U},
}};

// The smallest PNG source: the largest .ico entry.
constexpr std::uint32_t smallest_png_source = 256U;
// The largest PNG source side read (four times the largest icns entry).
constexpr std::uint32_t largest_png_source = 4096U;
constexpr std::size_t largest_source_bytes = 64U * 1024U * 1024U;

// One square image: premultiplied BGRA8, rows of side * 4 bytes.
struct Raster final {
    std::uint32_t side{};
    std::vector<std::byte> pixels{};
};

struct Arguments final {
    std::filesystem::path source{};
    std::string name{};
    std::string identifier{};
    std::string version{};
    std::string vendor{};
    std::string description{};
    std::string copyright{};
    std::string website{};
    std::optional<std::filesystem::path> ico{};
    std::optional<std::filesystem::path> icns{};
    std::optional<std::filesystem::path> hicolor{};
    std::optional<std::filesystem::path> runtime{};
    bool runtime_icon{};
};

// -- files ------------------------------------------------------------------------------

std::vector<std::byte> read_source(const std::filesystem::path& path) {
    std::optional<std::vector<std::byte>> read = gf::platform::read_file_bytes(path, largest_source_bytes);
    if (!read.has_value()) {
        throw IconToolError(path.string() + ": cannot be read (or holds more than 64 MiB)");
    }
    std::vector<std::byte> bytes = std::move(*read);
    return bytes;
}

void write_whole(const std::filesystem::path& output, std::span<const std::byte> bytes) {
    // A missing parent is made first; a failure shows in the write below.
    if (output.has_parent_path()) {
        static_cast<void>(gf::platform::create_directories(output.parent_path()));
    }
    // STXlib's write_file writes a temporary file beside the output and
    // renames it over.
    const stxlib::OperationResult<stxlib::Path> target = gf::platform::stxlib_path(output);
    if (target.failed()) {
        throw IconToolError(output.string() + ": cannot be named");
    }
    const stxlib::View<stxlib::Byte> content(stxlib::byte_view<const stxlib::Byte>(bytes.data()),
                                             static_cast<stxlib::usize>(bytes.size()));
    const stxlib::OperationStatus written = stxlib::write_file(*target.value(), content, stxlib::Durability::none);
    if (written.failed()) {
        throw IconToolError(output.string() + ": cannot be replaced");
    }
}

void write_text(const std::filesystem::path& output, const std::string& text) {
    const std::span<const std::byte> bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
    write_whole(output, bytes);
}

// -- byte order -------------------------------------------------------------------------

void append_little16(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
}

void append_little32(std::vector<std::byte>& out, std::uint32_t value) {
    append_little16(out, value & 0xFFFFU);
    append_little16(out, value >> 16U);
}

void append_big32(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::byte>(value & 0xFFU));
}

std::uint32_t checked_size(std::size_t size, const std::string_view what) {
    if (size > static_cast<std::size_t>(UINT32_MAX)) {
        throw IconToolError(std::string(what) + " is larger than 4 GiB");
    }
    const std::uint32_t narrowed = static_cast<std::uint32_t>(size);
    return narrowed;
}

// -- area-averaging reduction ---------------------------------------------------------

// The source pixels one destination pixel covers along one axis: the first,
// how many, and where their weights start in the axis's weight table.
struct Coverage final {
    std::size_t first{};
    std::size_t count{};
    std::size_t weights{};
};

// One axis's coverage of `from` source pixels by `to` destination pixels
// (to <= from): each destination pixel covers from / to source pixels,
// each weighted by the part of it covered, the weights summing to 1.
struct AxisCoverage final {
    std::vector<Coverage> pixels{};
    std::vector<double> weights{};
};

AxisCoverage axis_coverage(std::uint32_t from, std::uint32_t to) {
    AxisCoverage axis{};
    axis.pixels.resize(to);
    const double step = static_cast<double>(from) / static_cast<double>(to);
    for (std::uint32_t pixel = 0U; pixel < to; ++pixel) {
        const double begin = step * static_cast<double>(pixel);
        const double end = std::min(step * static_cast<double>(pixel + 1U), static_cast<double>(from));
        const std::size_t first = static_cast<std::size_t>(std::floor(begin));
        const std::size_t last = std::min(static_cast<std::size_t>(std::ceil(end)), static_cast<std::size_t>(from));
        Coverage& coverage = axis.pixels[pixel];
        coverage.first = first;
        coverage.count = last - first;
        coverage.weights = axis.weights.size();
        for (std::size_t source = first; source < last; ++source) {
            const double left = std::max(begin, static_cast<double>(source));
            const double right = std::min(end, static_cast<double>(source + 1U));
            axis.weights.push_back((right - left) / step);
        }
    }
    return axis;
}

// `master` reduced to `side` (side <= master.side): rows first into
// `across` (master.side rows of side pixels, four channels as doubles),
// then columns.
Raster reduce(const Raster& master, std::uint32_t side) {
    if (side == master.side) {
        Raster copy = master;
        return copy;
    }
    const AxisCoverage axis = axis_coverage(master.side, side);
    const std::size_t channels = 4U;
    std::vector<double> across(static_cast<std::size_t>(master.side) * side * channels);
    for (std::size_t row = 0U; row < master.side; ++row) {
        const std::byte* source_row = master.pixels.data() + row * master.side * channels;
        double* target_row = across.data() + row * side * channels;
        for (std::size_t column = 0U; column < side; ++column) {
            const Coverage& coverage = axis.pixels[column];
            std::array<double, 4> sum{};
            for (std::size_t index = 0U; index < coverage.count; ++index) {
                const double weight = axis.weights[coverage.weights + index];
                const std::byte* pixel = source_row + (coverage.first + index) * channels;
                for (std::size_t channel = 0U; channel < channels; ++channel) {
                    sum[channel] += weight * static_cast<double>(std::to_integer<std::uint32_t>(pixel[channel]));
                }
            }
            for (std::size_t channel = 0U; channel < channels; ++channel) {
                target_row[column * channels + channel] = sum[channel];
            }
        }
    }
    Raster reduced{};
    reduced.side = side;
    reduced.pixels.resize(static_cast<std::size_t>(side) * side * channels);
    for (std::size_t row = 0U; row < side; ++row) {
        const Coverage& coverage = axis.pixels[row];
        std::byte* target_row = reduced.pixels.data() + row * side * channels;
        for (std::size_t column = 0U; column < side; ++column) {
            std::array<double, 4> sum{};
            for (std::size_t index = 0U; index < coverage.count; ++index) {
                const double weight = axis.weights[coverage.weights + index];
                const double* pixel = across.data() + ((coverage.first + index) * side + column) * channels;
                for (std::size_t channel = 0U; channel < channels; ++channel) {
                    sum[channel] += weight * pixel[channel];
                }
            }
            // Premultiplied: rounding may lift a colour one step above its
            // alpha, which is clamped back.
            const double alpha = std::clamp(std::round(sum[3]), 0.0, 255.0);
            for (std::size_t channel = 0U; channel < 3U; ++channel) {
                const double value = std::clamp(std::round(sum[channel]), 0.0, alpha);
                target_row[column * channels + channel] = static_cast<std::byte>(static_cast<std::uint32_t>(value));
            }
            target_row[column * channels + 3U] = static_cast<std::byte>(static_cast<std::uint32_t>(alpha));
        }
    }
    return reduced;
}

// -- the source -------------------------------------------------------------------------

// The source image: a vector drawing drawn at each size, or a square PNG
// master reduced to each size.
class IconSource final {
public:
    static IconSource open(const std::filesystem::path& path) {
        const std::vector<std::byte> bytes = read_source(path);
        IconSource source{};
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), ascii_lower);
        if (extension == ".svg") {
            const gf::VectorReadResult read = gf::VectorDrawing::read(bytes, false);
            if (read.drawing == nullptr) {
                throw IconToolError(path.string() + ": does not read as SVG (" + read.error + ")");
            }
            if ((*read.drawing).skipped_content()) {
                throw IconToolError(path.string() + ": an icon is drawn whole or not at all, and this one skips " +
                                    (*read.drawing).skipped_summary());
            }
            source.drawing_ = read.drawing;
            return source;
        }
        if (extension != ".png") {
            throw IconToolError(path.string() + ": the icon source is an .svg or a .png file");
        }
        source.master_ = decode_square(path, bytes);
        return source;
    }

    // The largest side drawn without enlarging: unlimited for a drawing.
    [[nodiscard]] std::uint32_t largest_side() const noexcept {
        if (drawing_ != nullptr) {
            return UINT32_MAX;
        }
        return master_.side;
    }

    [[nodiscard]] Raster draw(std::uint32_t side) const {
        if (drawing_ == nullptr) {
            Raster reduced = reduce(master_, side);
            return reduced;
        }
        Raster drawn{};
        drawn.side = side;
        drawn.pixels.resize(static_cast<std::size_t>(side) * side * 4U);
        const gf::VectorColours colours{};
        if (!(*drawing_).rasterize(side, side, colours, drawn.pixels)) {
            throw IconToolError("the icon does not draw at " + std::to_string(side) + " pixels");
        }
        return drawn;
    }

private:
    static char ascii_lower(char letter) noexcept {
        const char lowered = letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        return lowered;
    }

    // The PNG file decoded to premultiplied BGRA and centred on a square
    // of its larger side.
    static Raster decode_square(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
        gf::image::PngPixelRequest request{};
        request.limits = gf::image::png_limits_for_pixels(
            static_cast<std::uint64_t>(largest_png_source) * largest_png_source, bytes.size());
        request.target = {gf::image::PixelOrder::bgra, gf::image::PixelAlpha::premultiplied};
        request.purpose = gf::image::PngPixelPurpose::resource;
        gf::image::PngPixelDecoder decoder{};
        const gf::image::PngPixelResult inspected = decoder.inspect(bytes, request);
        if (inspected.error != gf::image::PngPixelError::none) {
            throw IconToolError(path.string() + ": does not read as PNG (or names a colour profile)");
        }
        const std::uint32_t width = inspected.width;
        const std::uint32_t height = inspected.height;
        const std::uint32_t side = std::max(width, height);
        if (side < smallest_png_source || side > largest_png_source) {
            throw IconToolError(path.string() + ": a PNG icon source is 256 to 4096 pixels a side (an SVG file "
                                                "draws at every size)");
        }
        const std::size_t row_bytes = static_cast<std::size_t>(width) * 4U;
        std::vector<std::byte> decoded(row_bytes * height);
        const gf::image::PngPixelResult result = decoder.decode(bytes, request, decoded, row_bytes);
        if (result.error != gf::image::PngPixelError::none) {
            throw IconToolError(path.string() + ": does not decode as PNG");
        }
        Raster square{};
        square.side = side;
        square.pixels.resize(static_cast<std::size_t>(side) * side * 4U);
        const std::size_t left = (side - width) / 2U;
        const std::size_t top = (side - height) / 2U;
        for (std::size_t row = 0U; row < height; ++row) {
            const std::byte* from = decoded.data() + row * row_bytes;
            std::byte* to = square.pixels.data() + ((top + row) * side + left) * 4U;
            std::copy(from, from + row_bytes, to);
        }
        return square;
    }

    std::shared_ptr<const gf::VectorDrawing> drawing_{};
    Raster master_{};
};

// -- encoders ---------------------------------------------------------------------------

std::vector<std::byte> encode_png_raster(const Raster& raster) {
    gf::image::PngEncodeInput input{};
    input.width = raster.side;
    input.height = raster.side;
    input.row_bytes = static_cast<std::uint64_t>(raster.side) * 4U;
    input.pixels = raster.pixels;
    input.order = gf::image::PngChannelOrder::bgra;
    input.alpha = gf::image::PngSourceAlpha::premultiplied;
    input.compression_level = 9;
    std::vector<std::byte> png{};
    if (!gf::image::encode_png(input, png)) {
        throw IconToolError("the icon at " + std::to_string(raster.side) + " pixels does not encode as PNG");
    }
    return png;
}

// A 32-bit DIB icon image: the header (height doubled for the mask), the
// straight-alpha BGRA rows bottom up, then the 1-bit AND mask, all clear
// (the alpha channel decides).
std::vector<std::byte> encode_dib(const Raster& raster) {
    const std::uint32_t side = raster.side;
    const std::uint32_t colour_bytes = side * side * 4U;
    const std::uint32_t mask_row_bytes = ((side + 31U) / 32U) * 4U;
    const std::uint32_t mask_bytes = mask_row_bytes * side;
    std::vector<std::byte> dib{};
    dib.reserve(40U + colour_bytes + mask_bytes);
    append_little32(dib, 40U);
    append_little32(dib, side);
    append_little32(dib, side * 2U);
    append_little16(dib, 1U);
    append_little16(dib, 32U);
    append_little32(dib, 0U);
    append_little32(dib, colour_bytes + mask_bytes);
    append_little32(dib, 0U);
    append_little32(dib, 0U);
    append_little32(dib, 0U);
    append_little32(dib, 0U);
    for (std::uint32_t row = side; row > 0U; --row) {
        const std::byte* pixel = raster.pixels.data() + static_cast<std::size_t>(row - 1U) * side * 4U;
        for (std::uint32_t column = 0U; column < side; ++column) {
            const std::uint32_t alpha = std::to_integer<std::uint32_t>(pixel[3]);
            for (std::size_t channel = 0U; channel < 3U; ++channel) {
                const std::uint32_t value = std::to_integer<std::uint32_t>(pixel[channel]);
                const std::uint32_t straight = alpha == 0U ? 0U : std::min(255U, (value * 255U + alpha / 2U) / alpha);
                dib.push_back(static_cast<std::byte>(straight));
            }
            dib.push_back(static_cast<std::byte>(alpha));
            pixel += 4;
        }
    }
    dib.resize(dib.size() + mask_bytes, std::byte{0});
    return dib;
}

std::vector<std::byte> encode_ico(const IconSource& source) {
    std::vector<std::vector<std::byte>> images{};
    images.reserve(ico_sides.size());
    for (const std::uint32_t side : ico_sides) {
        const Raster raster = source.draw(side);
        std::vector<std::byte> image = side <= largest_dib_side ? encode_dib(raster) : encode_png_raster(raster);
        images.push_back(std::move(image));
    }
    std::vector<std::byte> ico{};
    append_little16(ico, 0U);
    append_little16(ico, 1U);
    append_little16(ico, static_cast<std::uint32_t>(ico_sides.size()));
    std::size_t offset = 6U + 16U * ico_sides.size();
    for (std::size_t index = 0U; index < ico_sides.size(); ++index) {
        // A side of 256 is written as 0.
        const std::uint32_t written_side = ico_sides[index] & 0xFFU;
        ico.push_back(static_cast<std::byte>(written_side));
        ico.push_back(static_cast<std::byte>(written_side));
        ico.push_back(std::byte{0});
        ico.push_back(std::byte{0});
        append_little16(ico, 1U);
        append_little16(ico, 32U);
        append_little32(ico, checked_size(images[index].size(), "an icon image"));
        append_little32(ico, checked_size(offset, "the icon file"));
        offset += images[index].size();
    }
    for (const std::vector<std::byte>& image : images) {
        ico.insert(ico.end(), image.begin(), image.end());
    }
    return ico;
}

std::vector<std::byte> encode_icns(const IconSource& source) {
    std::vector<std::byte> icns{};
    icns.push_back(static_cast<std::byte>('i'));
    icns.push_back(static_cast<std::byte>('c'));
    icns.push_back(static_cast<std::byte>('n'));
    icns.push_back(static_cast<std::byte>('s'));
    append_big32(icns, 0U);
    for (const IcnsEntry& entry : icns_entries) {
        if (entry.side > source.largest_side()) {
            continue;
        }
        const std::vector<std::byte> png = encode_png_raster(source.draw(entry.side));
        for (const char letter : entry.type) {
            icns.push_back(static_cast<std::byte>(letter));
        }
        append_big32(icns, checked_size(png.size() + 8U, "an icns entry"));
        icns.insert(icns.end(), png.begin(), png.end());
    }
    const std::uint32_t total = checked_size(icns.size(), "the icns file");
    icns[4] = static_cast<std::byte>((total >> 24U) & 0xFFU);
    icns[5] = static_cast<std::byte>((total >> 16U) & 0xFFU);
    icns[6] = static_cast<std::byte>((total >> 8U) & 0xFFU);
    icns[7] = static_cast<std::byte>(total & 0xFFU);
    return icns;
}

void write_hicolor(const IconSource& source, const std::filesystem::path& root, const std::string& identifier) {
    for (const std::uint32_t side : hicolor_sides) {
        if (side > source.largest_side()) {
            continue;
        }
        const std::string size = std::to_string(side) + "x" + std::to_string(side);
        const std::vector<std::byte> png = encode_png_raster(source.draw(side));
        write_whole(root / size / "apps" / (identifier + ".png"), png);
    }
}

// -- the runtime identity ---------------------------------------------------------------

// `text` as a C++ narrow string literal: printable ASCII as is, everything
// else (and '"', '\\', '?') as a three-digit octal escape, which no
// following character can extend.
std::string cpp_literal(std::string_view text) {
    std::string literal = "\"";
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        const bool plain = byte >= 0x20U && byte < 0x7FU && character != '"' && character != '\\' && character != '?';
        if (plain) {
            literal.push_back(character);
            continue;
        }
        literal.push_back('\\');
        literal.push_back(static_cast<char>('0' + ((byte >> 6U) & 7U)));
        literal.push_back(static_cast<char>('0' + ((byte >> 3U) & 7U)));
        literal.push_back(static_cast<char>('0' + (byte & 7U)));
    }
    literal.push_back('"');
    return literal;
}

void append_byte_array(std::string& out, const std::string& name, std::span<const std::byte> bytes) {
    out += "constexpr unsigned char " + name + "[] = {";
    std::array<char, 8> number{};
    for (std::size_t index = 0U; index < bytes.size(); ++index) {
        if (index % 20U == 0U) {
            out += "\n    ";
        }
        const std::int32_t written = std::snprintf(number.data(), number.size(), "%u,",
                                                   std::to_integer<std::uint32_t>(bytes[index]));
        out.append(number.data(), static_cast<std::size_t>(std::max(written, 0)));
    }
    out += "\n};\n";
}

std::string render_runtime(const Arguments& arguments, const IconSource* source) {
    std::string out = "// Generated by gui_forms_icon_tool (gui_forms_application_identity); do not edit.\n";
    out += "// The program's identity (gui_forms/application/application_identity).\n";
    out += "#include \"gui_forms/application/application_identity/application_identity.hpp\"\n\n";
    out += "#include <array>\n#include <span>\n\n";
    out += "namespace gui_forms::detail {\nnamespace {\n\n";
    std::string table = "constexpr std::array<ApplicationIconImage, ";
    std::size_t images = 0U;
    std::string entries{};
    if (source != nullptr) {
        for (const std::uint32_t side : runtime_sides) {
            const std::vector<std::byte> png = encode_png_raster((*source).draw(side));
            const std::string name = "icon_" + std::to_string(side);
            append_byte_array(out, name, png);
            entries += "    ApplicationIconImage{" + std::to_string(side) + "U, std::span<const unsigned char>(" + name +
                       ")},\n";
            ++images;
        }
        out += "\n";
    }
    table += std::to_string(images) + "> icon_images";
    // An empty table is `{}`: std::array of no elements takes no inner braces.
    if (images == 0U) {
        table += "{};\n\n";
    } else {
        table += "{{\n" + entries + "}};\n\n";
    }
    out += table;
    out += "constexpr ApplicationIdentity identity{\n";
    out += "    " + cpp_literal(arguments.name) + ",\n";
    out += "    " + cpp_literal(arguments.identifier) + ",\n";
    out += "    " + cpp_literal(arguments.version) + ",\n";
    out += "    " + cpp_literal(arguments.vendor) + ",\n";
    out += "    " + cpp_literal(arguments.description) + ",\n";
    out += "    " + cpp_literal(arguments.copyright) + ",\n";
    out += "    " + cpp_literal(arguments.website) + ",\n";
    out += "    std::span<const ApplicationIconImage>(icon_images)};\n\n";
    out += "} // namespace\n\n";
    out += "const ApplicationIdentity& program_application_identity() noexcept {\n    return identity;\n}\n\n";
    out += "} // namespace gui_forms::detail\n";
    return out;
}

// -- the program ------------------------------------------------------------------------

constexpr std::string_view usage =
    "usage: gui_forms_icon_tool --source FILE --name TEXT --identifier ID --version TEXT --vendor TEXT\n"
    "           [--description TEXT] [--copyright TEXT] [--website TEXT] [--ico FILE] [--icns FILE]\n"
    "           [--hicolor DIR] [--runtime FILE] [--runtime-icon]\n";

// The arguments, or empty for a malformed command line.
std::optional<Arguments> parse(std::int32_t argument_count, char** arguments) {
    Arguments parsed{};
    bool has_source = false;
    for (std::int32_t index = 1; index < argument_count; ++index) {
        const char* const raw_argument = arguments[index];
        if (raw_argument == nullptr) {
            return std::nullopt;
        }
        const std::string_view argument = raw_argument;
        if (argument == "--runtime-icon") {
            parsed.runtime_icon = true;
            continue;
        }
        if (index + 1 >= argument_count) {
            return std::nullopt;
        }
        ++index;
        const char* const raw_value = arguments[index];
        if (raw_value == nullptr) {
            return std::nullopt;
        }
        const std::string value = raw_value;
        if (argument == "--source") {
            parsed.source = std::filesystem::path(value);
            has_source = true;
        } else if (argument == "--name") {
            parsed.name = value;
        } else if (argument == "--identifier") {
            parsed.identifier = value;
        } else if (argument == "--version") {
            parsed.version = value;
        } else if (argument == "--vendor") {
            parsed.vendor = value;
        } else if (argument == "--description") {
            parsed.description = value;
        } else if (argument == "--copyright") {
            parsed.copyright = value;
        } else if (argument == "--website") {
            parsed.website = value;
        } else if (argument == "--ico") {
            parsed.ico = std::filesystem::path(value);
        } else if (argument == "--icns") {
            parsed.icns = std::filesystem::path(value);
        } else if (argument == "--hicolor") {
            parsed.hicolor = std::filesystem::path(value);
        } else if (argument == "--runtime") {
            parsed.runtime = std::filesystem::path(value);
        } else {
            return std::nullopt;
        }
    }
    const bool complete = has_source && !parsed.name.empty() && !parsed.identifier.empty() &&
                          !parsed.version.empty() && !parsed.vendor.empty();
    if (!complete) {
        return std::nullopt;
    }
    return parsed;
}

// The program, run by main.
std::int32_t run_program(std::int32_t argument_count, char** arguments) {
    const std::optional<Arguments> parsed = parse(argument_count, arguments);
    if (!parsed.has_value()) {
        std::cerr << usage;
        return 2;
    }
    const Arguments& given = *parsed;
    try {
        const IconSource source = IconSource::open(given.source);
        if (given.ico.has_value()) {
            write_whole(*given.ico, encode_ico(source));
        }
        if (given.icns.has_value()) {
            write_whole(*given.icns, encode_icns(source));
        }
        if (given.hicolor.has_value()) {
            write_hicolor(source, *given.hicolor, given.identifier);
        }
        if (given.runtime.has_value()) {
            const IconSource* embedded = given.runtime_icon ? &source : nullptr;
            write_text(*given.runtime, render_runtime(given, embedded));
        }
    } catch (const IconToolError& error) {
        std::cerr << "gui_forms_icon_tool: " << error.what() << '\n';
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
        static_cast<void>(std::fprintf(stderr, "gui_forms_icon_tool: %s\n", error.what()));
        return EXIT_FAILURE;
    }
}

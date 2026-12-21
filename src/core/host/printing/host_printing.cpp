#include "gui_forms/host/printing/host_printing.hpp"
#include "gui_forms/text/types/text_types.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms {
namespace {

constexpr double points_per_millimetre = 72.0 / 25.4;
// Hex digits a line of image data holds.
constexpr std::size_t hex_line = 72U;

// `value` in the classic locale, three decimals at most.
void append_number(std::string& text, double value) {
    std::array<char, 64> digits{};
    const std::to_chars_result written =
        std::to_chars(digits.data(), std::to_address(digits.end()), value, std::chars_format::fixed, 3);
    text.append(digits.data(), static_cast<std::size_t>(written.ptr - digits.data()));
}

void append_count(std::string& text, std::size_t value) {
    std::array<char, 32> digits{};
    const std::to_chars_result written = std::to_chars(digits.data(), std::to_address(digits.end()), value);
    text.append(digits.data(), static_cast<std::size_t>(written.ptr - digits.data()));
}

// `title` as a DSC text line: printable ASCII only, other bytes '?', at
// most 200 of them.
void append_dsc_text(std::string& text, std::string_view title) {
    std::size_t count = 0U;
    for (const char character : title) {
        if (count == 200U) {
            break;
        }
        const unsigned char byte = static_cast<unsigned char>(character);
        text.push_back(byte >= 0x20U && byte < 0x7FU ? character : '?');
        ++count;
    }
}

} // namespace

HostPrintSource::~HostPrintSource() = default;

bool valid_print_settings(const HostPrintSettings& settings) noexcept {
    if (settings.copies == 0U || settings.copies > HostPrintSettings::maximum_copies) {
        return false;
    }
    const HostPrintPaper& paper = settings.paper;
    const bool sides = std::isfinite(paper.width_mm) && std::isfinite(paper.height_mm) &&
                       paper.width_mm >= HostPrintPaper::minimum_side_mm &&
                       paper.width_mm <= HostPrintPaper::maximum_side_mm &&
                       paper.height_mm >= HostPrintPaper::minimum_side_mm &&
                       paper.height_mm <= HostPrintPaper::maximum_side_mm;
    if (!sides || !std::isfinite(paper.margin_mm) || paper.margin_mm < 0.0 ||
        paper.margin_mm > HostPrintPaper::maximum_margin_mm ||
        2.0 * paper.margin_mm >= std::min(paper.width_mm, paper.height_mm)) {
        return false;
    }
    const std::string_view printer(settings.printer);
    if (printer.size() > HostPrintSettings::maximum_printer_bytes || !validate_utf8(printer).valid()) {
        return false;
    }
    if (!printer.empty() && printer.front() == '-') {
        return false;
    }
    for (const char character : printer) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU) {
            return false;
        }
    }
    return true;
}

void print_postscript_prologue(std::string_view title, const HostPrintPaper& paper, std::size_t sheet_count,
                               std::string& text) {
    const double width = paper.width_mm * points_per_millimetre;
    const double height = paper.height_mm * points_per_millimetre;
    text.clear();
    text.append("%!PS-Adobe-3.0\n%%Title: ");
    append_dsc_text(text, title.empty() ? std::string_view("Document") : title);
    text.append("\n%%Creator: GUI.Forms\n%%Pages: ");
    append_count(text, sheet_count);
    text.append("\n%%BoundingBox: 0 0 ");
    append_count(text, static_cast<std::size_t>(std::ceil(width)));
    text.push_back(' ');
    append_count(text, static_cast<std::size_t>(std::ceil(height)));
    text.append("\n%%LanguageLevel: 2\n%%EndComments\n%%BeginSetup\n<< /PageSize [");
    append_number(text, width);
    text.push_back(' ');
    append_number(text, height);
    text.append("] >> setpagedevice\n%%EndSetup\n");
}

void print_postscript_sheet(std::size_t number, HostImageView image, const HostPrintPaper& paper, std::string& text) {
    text.clear();
    if (image.width == 0U || image.height == 0U || validate_host_image(image) != HostImageError::none) {
        return;
    }
    const double width = paper.width_mm * points_per_millimetre;
    const double height = paper.height_mm * points_per_millimetre;
    const double margin = paper.margin_mm * points_per_millimetre;
    const double pixels_wide = static_cast<double>(image.width);
    const double pixels_high = static_cast<double>(image.height);
    const double scale = std::max(0.0, std::min((width - 2.0 * margin) / pixels_wide, (height - 2.0 * margin) / pixels_high));
    const double drawn_width = pixels_wide * scale;
    const double drawn_height = pixels_high * scale;
    text.append("%%Page: ");
    append_count(text, number);
    text.push_back(' ');
    append_count(text, number);
    text.append("\ngsave\n");
    append_number(text, (width - drawn_width) * 0.5);
    text.push_back(' ');
    append_number(text, (height - drawn_height) * 0.5);
    text.append(" translate\n");
    append_number(text, drawn_width);
    text.push_back(' ');
    append_number(text, drawn_height);
    text.append(" scale\n/sheetdata currentfile /ASCIIHexDecode filter def\n");
    append_count(text, image.width);
    text.push_back(' ');
    append_count(text, image.height);
    text.append(" 8 [");
    append_count(text, image.width);
    text.append(" 0 0 -");
    append_count(text, image.height);
    text.append(" 0 ");
    append_count(text, image.height);
    text.append("]\nsheetdata false 3 colorimage\n");
    constexpr std::string_view hex = "0123456789abcdef";
    text.reserve(text.size() + static_cast<std::size_t>(image.width) * image.height * 6U +
                 static_cast<std::size_t>(image.width) * image.height * 6U / hex_line + 16U);
    std::size_t on_line = 0U;
    for (std::uint32_t y = 0U; y < image.height; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(image.row_bytes);
        for (std::uint32_t x = 0U; x < image.width; ++x) {
            const std::span<const std::byte> pixel = image.pixels.subspan(row + static_cast<std::size_t>(x) * 4U, 4U);
            const std::uint32_t blue = static_cast<std::uint32_t>(pixel[0]);
            const std::uint32_t green = static_cast<std::uint32_t>(pixel[1]);
            const std::uint32_t red = static_cast<std::uint32_t>(pixel[2]);
            const std::uint32_t alpha = static_cast<std::uint32_t>(pixel[3]);
            // Premultiplied onto white paper: the colour plus the white the
            // pixel lets through.
            const std::array<std::uint32_t, 3> channels{std::min<std::uint32_t>(255U, red + 255U - alpha),
                                                        std::min<std::uint32_t>(255U, green + 255U - alpha),
                                                        std::min<std::uint32_t>(255U, blue + 255U - alpha)};
            for (const std::uint32_t value : channels) {
                text.push_back(hex[value >> 4U]);
                text.push_back(hex[value & 15U]);
                on_line += 2U;
                if (on_line >= hex_line) {
                    text.push_back('\n');
                    on_line = 0U;
                }
            }
        }
    }
    text.append(">\ngrestore\nshowpage\n");
}

void print_postscript_trailer(std::string& text) {
    text.assign("%%Trailer\n%%EOF\n");
}

} // namespace gui_forms

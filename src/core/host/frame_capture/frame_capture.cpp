#include "frame_capture.hpp"

#include "../../../platform/library_files.hpp"
#include "../../image/png_scale.hpp"
#include "gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp"
#include "gui_forms/surface_root/surface_root.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <stxlib/files.hpp>
#include <stxlib/result.hpp>
#include <vector>

namespace gui_forms::host::detail {
namespace {

std::string json_escape(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char character : text) {
        switch (character) {
        case '\\': result += "\\\\"; break;
        case '"': result += "\\\""; break;
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\t': result += "\\t"; break;
        default:
            if (static_cast<unsigned char>(character) < 0x20U) {
                std::array<char, 8> buffer{};
                // The buffer fits the longest text this format writes.
                static_cast<void>(std::snprintf(buffer.data(), buffer.size(), "\\u%04x",
                                                static_cast<std::uint32_t>(static_cast<unsigned char>(character))));
                result += buffer.data();
            } else {
                result += character;
            }
            break;
        }
    }
    return result;
}

bool write_file(std::string_view path, std::span<const std::byte> bytes) {
    if (path.empty() || bytes.empty()) {
        return false;
    }
    try {
        const std::filesystem::path target{std::string(path)};
        // Created or truncated in place, as the stream opened it; no flush
        // to the device was asked before and none is now.
        stxlib::OperationResult<stxlib::File> opened = platform::open_file(target, stxlib::FileMode::replace);
        if (opened.failed()) {
            return false;
        }
        stxlib::File& output = *opened.value();
        const stxlib::OperationStatus written = output.write_all(platform::stxlib_bytes(bytes));
        const stxlib::OperationStatus closed = output.close();
        return written.succeeded() && closed.succeeded();
    } catch (...) {
        return false;
    }
}

} // namespace

std::string frame_capture_report_json(bool saved, std::string_view path) {
    std::string result = "{\"automation\":\"capture\",\"saved\":";
    result += saved ? "true" : "false";
    result += ",\"path\":\"";
    result += json_escape(path);
    result += "\"}";
    return result;
}

bool complete_frame_capture(std::string_view path, std::span<const std::byte> encoded_png, double scale) {
    std::vector<std::byte> marked(encoded_png.begin(), encoded_png.end());
    static_cast<void>(image::mark_png_scale(marked, scale));
    const bool saved = write_file(path, marked);
    const std::string line = frame_capture_report_json(saved, path);
    // Nowhere to report a failed write to standard output; its reader sees the line missing.
    static_cast<void>(std::fprintf(stdout, "%s\n", line.c_str()));
    static_cast<void>(std::fflush(stdout));
    return saved;
}

std::vector<std::byte> encode_presented_frame(SurfaceRoot& window, const double scale,
                                              const image::PngEncodeInput& input) {
    std::vector<std::byte> encoded;
    if (!window.composes_at_present()) {
        if (!image::encode_png(input, encoded)) {
            encoded.clear();
        }
        return encoded;
    }
    if (input.width == 0U || input.height == 0U || input.row_bytes < static_cast<std::uint64_t>(input.width) * 4U) {
        return encoded;
    }
    // The copy is whole rows, the last padded, so the band and the focus ring compose into it.
    const std::size_t frame_bytes = static_cast<std::size_t>(input.row_bytes) * input.height;
    const std::size_t given = std::min(input.pixels.size(), frame_bytes);
    std::vector<std::byte> copy(frame_bytes, std::byte{0});
    std::copy(input.pixels.begin(), input.pixels.begin() + static_cast<std::ptrdiff_t>(given), copy.begin());
    InvalidationOverlayTarget target{};
    target.pixels = std::span<std::byte>(copy);
    target.width = input.width;
    target.height = input.height;
    target.row_bytes = static_cast<std::size_t>(input.row_bytes);
    const DevicePixelRect whole{0, 0, static_cast<std::int32_t>(std::min<std::uint32_t>(input.width, 1U << 20U)),
                                static_cast<std::int32_t>(std::min<std::uint32_t>(input.height, 1U << 20U))};
    window.compose_band(target, scale, whole);
    image::PngEncodeInput composed = input;
    composed.pixels = std::span<const std::byte>(copy);
    if (!image::encode_png(composed, encoded)) {
        encoded.clear();
    }
    return encoded;
}

} // namespace gui_forms::host::detail

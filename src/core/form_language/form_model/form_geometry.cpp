// A geometry element's attribute values (form_geometry.hpp).

#include "form_geometry.hpp"

#include "../../collections/array.hpp"
#include "gui_forms/layout/spacing/spacing.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace gui_forms::form_language {

namespace {

struct CornerName final {
    std::string_view name{};
    GeometryCorner corner{GeometryCorner::top_start};
};

constexpr stx::Array<CornerName, 9> corner_names{{
    CornerName{"top-start", GeometryCorner::top_start},
    CornerName{"top", GeometryCorner::top},
    CornerName{"top-end", GeometryCorner::top_end},
    CornerName{"end", GeometryCorner::end},
    CornerName{"bottom-end", GeometryCorner::bottom_end},
    CornerName{"bottom", GeometryCorner::bottom},
    CornerName{"bottom-start", GeometryCorner::bottom_start},
    CornerName{"start", GeometryCorner::start},
    CornerName{"center", GeometryCorner::center},
}};

constexpr stx::Array<std::string_view, 10> coordinate_attributes{
    {"x", "y", "left", "top", "right", "bottom", "bounds", "height", "points", "position"}};

[[nodiscard]] bool space(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
}

// lifetimebound: none, the result borrows what the view borrows, not the view
[[nodiscard]] std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && space(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && space(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

// A finite number at the start of `text`, and where it ends.
[[nodiscard]] std::optional<double> leading_number(std::string_view text, std::size_t& used) noexcept {
    double value = 0.0;
    const char* const first = text.data();
    // index: from_chars reads the view's own extent.
    const char* const last = text.data() + text.size();
    const std::from_chars_result read = std::from_chars(first, last, value, std::chars_format::fixed);
    if (read.ec != std::errc{} || !std::isfinite(value)) {
        return std::nullopt;
    }
    used = static_cast<std::size_t>(read.ptr - first);
    return value;
}

} // namespace

std::optional<LengthPercentage> read_geometry_length(std::string_view text, bool percent) {
    const std::string_view written = trimmed(text);
    LengthPercentage length{};
    // A spacing name (gui-study item 22) is its fixed length.
    const std::optional<Spacing> spacing = spacing_named(written);
    if (spacing) {
        length.length = LogicalLength{spacing_length(*spacing)};
        return length;
    }
    std::size_t used = 0U;
    const std::optional<double> number = leading_number(written, used);
    if (!number) {
        return std::nullopt;
    }
    const std::string_view unit = written.substr(used);
    if (unit == "px") {
        length.length = LogicalLength{*number};
    } else if (unit == "em") {
        length.em = *number;
    } else if (unit == "rem") {
        length.rem = *number;
    } else if (unit == "dpx" && admitted_physical_length(*number)) {
        // A physical length (gui-study item 25): whole device pixels.
        length.dpx = *number;
    } else if (unit == "%" && percent) {
        length.percent = *number;
    } else if (unit.empty() && *number == 0.0) {
        return length;
    } else {
        return std::nullopt;
    }
    return length;
}

bool geometry_written_as_number(std::string_view text) noexcept {
    const std::string_view written = trimmed(text);
    std::size_t used = 0U;
    const bool number = leading_number(written, used).has_value();
    return number;
}

std::vector<std::string_view> geometry_words(std::string_view text) {
    std::vector<std::string_view> words{};
    std::size_t index = 0U;
    while (index < text.size()) {
        while (index < text.size() && space(text[index])) {
            ++index;
        }
        const std::size_t start = index;
        while (index < text.size() && !space(text[index])) {
            ++index;
        }
        if (index > start) {
            words.push_back(text.substr(start, index - start));
        }
    }
    return words;
}

std::optional<GeometryPoint> read_geometry_point(std::string_view text) {
    const std::vector<std::string_view> words = geometry_words(text);
    if (words.empty() || words.size() > 2U) {
        return std::nullopt;
    }
    GeometryPoint point{};
    std::string_view corner = words[0];
    const std::size_t colon = corner.rfind(':');
    if (colon != std::string_view::npos) {
        if (colon == 0U) {
            return std::nullopt;
        }
        point.target = std::string(corner.substr(0U, colon));
        corner = corner.substr(colon + 1U);
    }
    bool named = false;
    for (const CornerName& entry : corner_names.view()) {
        if (entry.name == corner) {
            point.corner = entry.corner;
            named = true;
        }
    }
    if (!named) {
        return std::nullopt;
    }
    if (words.size() == 2U) {
        const std::optional<LengthPercentage> along = read_geometry_length(words[1], true);
        const bool share = along && (*along).length.value() == 0.0 && (*along).em == 0.0 && (*along).rem == 0.0;
        if (!share || (*along).percent < 0.0 || (*along).percent > 100.0) {
            return std::nullopt;
        }
        point.along = (*along).percent;
    }
    return point;
}

std::optional<GeometrySide> read_geometry_side(std::string_view text) noexcept {
    const std::string_view written = trimmed(text);
    if (written == "top") {
        return GeometrySide::top;
    }
    if (written == "bottom") {
        return GeometrySide::bottom;
    }
    if (written == "start") {
        return GeometrySide::start;
    }
    if (written == "end") {
        return GeometrySide::end;
    }
    return std::nullopt;
}

std::optional<GeometryGaps> read_geometry_gaps(std::string_view text) noexcept {
    const std::string_view written = trimmed(text);
    if (written == "rows") {
        return GeometryGaps::rows;
    }
    if (written == "columns") {
        return GeometryGaps::columns;
    }
    if (written == "both") {
        return GeometryGaps::both;
    }
    return std::nullopt;
}

std::string_view geometry_corner_name(GeometryCorner corner) noexcept {
    for (const CornerName& entry : corner_names.view()) {
        if (entry.corner == corner) {
            return entry.name;
        }
    }
    return std::string_view{};
}

bool geometry_coordinate_attribute(std::string_view name) noexcept {
    for (const std::string_view attribute : coordinate_attributes.view()) {
        if (attribute == name) {
            return true;
        }
    }
    return false;
}

} // namespace gui_forms::form_language

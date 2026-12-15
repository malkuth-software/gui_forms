#pragma once
// A geometry element's attribute values (form_model.hpp, Geometry): the
// readers the form model applies, and the names of its attributes. The
// values are words, not CSS: a length is one number with px, em, rem, %
// or dpx (a whole number of device pixels from 1 to 64; a bare number is 0
// alone), a point a corner, side or center, optionally
// after a child's stable ID and a colon, optionally followed by a
// percentage along the side.

#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/style/layout_style.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::form_language {

// One length, or none for anything else. `percent` admits a percentage.
[[nodiscard]] std::optional<LengthPercentage> read_geometry_length(std::string_view text, bool percent);
// One fold end, or none.
[[nodiscard]] std::optional<GeometryPoint> read_geometry_point(std::string_view text);
// Whether the text begins with a number: an authored coordinate where a
// point was asked for.
[[nodiscard]] bool geometry_written_as_number(std::string_view text) noexcept;
// The whitespace-separated words of `text`, borrowed from it.
[[nodiscard]] std::vector<std::string_view> geometry_words(std::string_view text);
[[nodiscard]] std::optional<GeometrySide> read_geometry_side(std::string_view text) noexcept;
[[nodiscard]] std::optional<GeometryGaps> read_geometry_gaps(std::string_view text) noexcept;
// The spelling of a point, for the generator and the inspection read.
[[nodiscard]] std::string_view geometry_corner_name(GeometryCorner corner) noexcept;

// The attributes that write an authored coordinate or extent: refused on a
// geometry element (E824), whose place is its container's layout.
[[nodiscard]] bool geometry_coordinate_attribute(std::string_view name) noexcept;

} // namespace gui_forms::form_language

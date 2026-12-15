#pragma once

// Spacing named by relationship (gui-study item 22). A gap between or
// around controls is named by what the two things are to each other, and
// each name is a fixed length in logical pixels, set by GUI.Forms, not by
// a theme; themes set no lengths.
//
// | Name      | The two things are                                  | px |
// | --------- | --------------------------------------------------- | -- |
// | `optical` | a glyph and its box, a correction                   | 2  |
// | `part`    | parts of one control: icon and label                | 4  |
// | `related` | controls that work together: OK and Cancel          | 8  |
// | `group`   | items of one group: fields of one section           | 12 |
// | `groups`  | separate groups in one section                      | 16 |
// | `section` | sections of a page                                  | 24 |
// | `region`  | major regions                                       | 32 |
//
// A name reads the same everywhere it is admitted: a layout style's length
// (`column-gap: group`, `padding: related`), a geometry length, and a
// form's insets and size attributes (`padding="related"`, `margin="part
// group"`). Like every logical length it follows the display scale; it
// never follows the root font size or the text scale, which size text
// only.
//
// Two rules come with the names: equal gaps mean equal relationships, and
// inside before outside: a control's padding is its own, the gap between
// controls is the parent's, and a control placed in a padded container
// adds no second inset (the alignment audit, item 23, reports a doubled
// one).

#include "gui_forms/export/application_export.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace gui_forms {

enum class Spacing : std::uint8_t { optical, part, related, group, groups, section, region };

struct GUI_FORMS_API SpacingName final {
    std::string_view name{};
    Spacing spacing{};
    // Logical pixels.
    double length{};
};

inline constexpr std::array<SpacingName, 7U> spacing_names{{
    {"optical", Spacing::optical, 2.0},
    {"part", Spacing::part, 4.0},
    {"related", Spacing::related, 8.0},
    {"group", Spacing::group, 12.0},
    {"groups", Spacing::groups, 16.0},
    {"section", Spacing::section, 24.0},
    {"region", Spacing::region, 32.0},
}};

// The length `spacing` names, in logical pixels.
[[nodiscard]] constexpr double spacing_length(Spacing spacing) noexcept {
    for (const SpacingName& entry : spacing_names) {
        if (entry.spacing == spacing) {
            return entry.length;
        }
    }
    return 0.0;
}

// The spacing a lower-case word names; none for any other word.
[[nodiscard]] constexpr std::optional<Spacing> spacing_named(std::string_view word) noexcept {
    for (const SpacingName& entry : spacing_names) {
        if (entry.name == word) {
            return entry.spacing;
        }
    }
    return std::nullopt;
}

// The name of `spacing`, as a form or a layout style writes it.
[[nodiscard]] constexpr std::string_view spacing_name(Spacing spacing) noexcept {
    for (const SpacingName& entry : spacing_names) {
        if (entry.spacing == spacing) {
            return entry.name;
        }
    }
    return {};
}

} // namespace gui_forms

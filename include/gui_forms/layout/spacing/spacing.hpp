#pragma once

// Spacing named by relationship (gui-study item 22). A gap between or
// around controls is named by what the two things are to each other, and
// each name is a fixed multiple of the root font size, set by GUI.Forms,
// not by a theme: a theme's root font size makes the whole scale denser
// or roomier together, and themes set no lengths.
//
// | Name      | The two things are                                  | rem   |
// | --------- | --------------------------------------------------- | ----- |
// | `optical` | a glyph and its box, a correction                   | 0.125 |
// | `part`    | parts of one control: icon and label                | 0.25  |
// | `related` | controls that work together: OK and Cancel          | 0.5   |
// | `group`   | items of one group: fields of one section           | 0.75  |
// | `groups`  | separate groups in one section                      | 1     |
// | `section` | sections of a page                                  | 1.5   |
// | `region`  | major regions                                       | 2     |
//
// The layout language reads a name wherever it reads a length
// (`column-gap: group`, `padding: related`, a geometry length), as that
// many rem. A form attribute that takes insets or a size in logical pixels
// (`padding="related"`, `margin="part group"`) resolves a name at
// spacing_reference_root_font_size, as a pixel count does not follow the
// root font size either; a CSS panel's child that must follow it writes
// the name in its item-style.
//
// Two rules come with the names: equal gaps mean equal relationships, and
// inside before outside: a control's padding is its own, the gap between
// controls is the parent's, and a control placed in a padded container
// adds no second inset (the alignment audit, item 23, reports a doubled
// one).

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace gui_forms {

enum class Spacing : std::uint8_t { optical, part, related, group, groups, section, region };

struct SpacingName final {
    std::string_view name{};
    Spacing spacing{};
    double rem{};
};

inline constexpr std::array<SpacingName, 7U> spacing_names{{
    {"optical", Spacing::optical, 0.125},
    {"part", Spacing::part, 0.25},
    {"related", Spacing::related, 0.5},
    {"group", Spacing::group, 0.75},
    {"groups", Spacing::groups, 1.0},
    {"section", Spacing::section, 1.5},
    {"region", Spacing::region, 2.0},
}};

// The root font size a form attribute in logical pixels resolves a name
// at: GUI.Forms' default root font size.
inline constexpr double spacing_reference_root_font_size = 16.0;

// The multiple of the root font size `spacing` names.
[[nodiscard]] constexpr double spacing_rem(Spacing spacing) noexcept {
    for (const SpacingName& entry : spacing_names) {
        if (entry.spacing == spacing) {
            return entry.rem;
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

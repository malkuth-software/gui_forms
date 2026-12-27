#pragma once

#include "gui_forms/drawing/color/color.hpp"

#include <array>
#include <cstddef>

// What the command strip's theme selectors offer (demo/gallery.form), shared
// by the two components that act on them: the Controls program's
// theme-settings page and the Graphics program's ThemeStrip.
namespace gui_forms::gallery {

// The accent list's rows: the theme's own colour, the host's accent, these
// eleven in order, then a colour of the reader's choice.
inline constexpr std::array<Color, 11> accent_hints{{
    Color::rgba(50, 108, 180), Color::rgba(80, 96, 177), Color::rgba(133, 83, 166),
    Color::rgba(177, 69, 105), Color::rgba(183, 75, 65), Color::rgba(180, 99, 45),
    Color::rgba(171, 127, 34), Color::rgba(115, 137, 54), Color::rgba(49, 133, 84),
    Color::rgba(23, 127, 122), Color::rgba(28, 124, 157)}};
inline constexpr std::size_t theme_accent_row = 0U;
inline constexpr std::size_t host_accent_row = 1U;
inline constexpr std::size_t first_accent_hint = 2U;
inline constexpr std::size_t custom_accent_row = first_accent_hint + accent_hints.size();

// Holds `flag` set for a scope: writing a selector to show the state is a
// projection, never a second request. A nested change restores its
// caller's state.
class ReflectControls final {
public:
    explicit ReflectControls(bool& flag) noexcept : flag_(flag), saved_(flag) { flag_ = true; }
    ~ReflectControls() { flag_ = saved_; }
    ReflectControls(const ReflectControls&) = delete;
    ReflectControls& operator=(const ReflectControls&) = delete;
    ReflectControls(ReflectControls&&) = delete;
    ReflectControls& operator=(ReflectControls&&) = delete;

private:
    bool& flag_;
    bool saved_;
};

} // namespace gui_forms::gallery

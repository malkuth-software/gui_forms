#pragma once

#include "../context/gallery_context.hpp"
#include "gui_forms/component/component/component.hpp"

#include <memory>
#include <optional>

namespace gui_forms::gallery {

// The command strip's theme selectors (demo/gallery.form) for a program
// without the theme-settings page, which drives them where it is: the
// appearance (Depth or Color), the accent and its picker, the window's
// colour scheme and the diagnostics' outlines. It has the Gallery's one
// theme, so the theme list is hidden. A choice compiles the Gallery theme
// (compile_gallery_theme) and sets it on the window's resources; the
// scheme and the outlines are this window's presentation overrides, its
// other overrides kept. UI thread.
class ThemeStrip final : public Component {
public:
    // Observes `window`, which outlives the strip.
    explicit ThemeStrip(GalleryWindow& window) noexcept : window_(window) {}

    // Shows the window's present state in the selectors and answers them;
    // call once, while the strip is held by a shared pointer.
    void connect();

private:
    void choose_appearance();
    void choose_accent();
    void accent_list_changed(bool open);
    void choose_colour(Color seed);
    void choose_scheme();
    void show_outlines(bool checked);
    void follow_host_accent(const SystemColourHints& hints);
    void reflect_presentation(const PresentationSettings& settings);
    void reflect_theme(const Theme& theme);

    [[nodiscard]] PresentationOverrides overrides() const;
    [[nodiscard]] Color accent() const;
    // Compiles the chosen treatment and accent into the window's theme, or
    // says why not in the status line, leaving the theme as it is.
    void apply_theme();
    void show_choices();

    GalleryWindow& window_;
    GuiThemeMode appearance_{GuiThemeMode::depth};
    bool host_accent_{};
    // The reader's own accent; empty for the theme's.
    std::optional<Color> manual_{};
    // The list commits its row before it releases its focus scope, so the
    // picker opens when the list has closed.
    bool picker_requested_{};
    // Set while the strip writes its own selectors.
    bool reflecting_{};
};

} // namespace gui_forms::gallery

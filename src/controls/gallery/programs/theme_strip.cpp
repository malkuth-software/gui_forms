#include "theme_strip.hpp"
#include "../theme_choices.hpp"

#include "gallery.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>

#include <stxlib/optional.hpp>

namespace gui_forms::gallery {
namespace {

// The rows of the appearance and scheme lists (demo/gallery.form).
constexpr std::size_t depth_row = 0U;
constexpr std::size_t color_row = 1U;
constexpr std::size_t light_row = 0U;
constexpr std::size_t dark_row = 1U;
constexpr std::size_t high_contrast_row = 2U;

} // namespace

void ThemeStrip::connect() {
    (*window_.gallery_command_theme).visible = false;
    ComboBox& accents = *window_.gallery_command_accent;
    // The whole list fits the Gallery's height at its standard text scale.
    accents.maximum_drop_down_items = accents.items.read().size();
    reflect_presentation(window_.presentation_settings());
    reflect_theme(window_.theme());

    on((*window_.gallery_command_appearance).selected_index_changed(), *this, &ThemeStrip::choose_appearance);
    on(accents.selected_index_changed(), *this, &ThemeStrip::choose_accent);
    on(accents.drop_down_changed(), *this, &ThemeStrip::accent_list_changed);
    on((*window_.gallery_command_colour).value_changed(), *this, &ThemeStrip::choose_colour);
    on((*window_.gallery_command_scheme).selected_index_changed(), *this, &ThemeStrip::choose_scheme);
    on((*window_.gallery_diagnostics_outlines).checked_changed(), *this, &ThemeStrip::show_outlines);
    on(window_.presentation_changed(), *this, &ThemeStrip::reflect_presentation);
    on(window_.theme_changed(), *this, &ThemeStrip::reflect_theme);
    on((*window_.resources()).system_colour_hints_changed(), *this, &ThemeStrip::follow_host_accent);
}

Color ThemeStrip::accent() const {
    const Color own = GuiThemeSeed{}.accent;
    if (host_accent_) {
        return (*window_.resources()).system_colour_hints().accent.value_or(own);
    }
    return manual_.value_or(own);
}

void ThemeStrip::apply_theme() {
    const GuiThemeSeed seed{.accent = accent(), .follows_host = host_accent_, .mode = appearance_};
    const std::shared_ptr<ApplicationResources> resources = window_.resources();
    const ThemeCompileResult made = compile_gallery_theme(*resources, seed);
    if (!made.succeeded() || !made.diagnostics().empty()) {
        const std::span<const ThemeCompileDiagnostic> found = made.diagnostics();
        (*window_.gallery_status_text).text = found.empty() ? std::string("The theme was not compiled")
                                                            : found.front().detail;
        return;
    }
    {
        // The window's theme_changed reports this strip's own choice.
        ReflectControls reflecting(reflecting_);
        (*resources).set_theme(made.theme());
    }
    show_choices();
}

void ThemeStrip::show_choices() {
    ReflectControls reflecting(reflecting_);
    const bool color = appearance_ == GuiThemeMode::color;
    (*window_.gallery_command_appearance).selected_index =
        stxlib::Optional<std::size_t>::of(color ? color_row : depth_row);
    (*window_.gallery_command_accent).visible = color;
    (*window_.gallery_command_colour).visible = color;
    std::size_t row = host_accent_ ? host_accent_row : theme_accent_row;
    if (!host_accent_ && manual_) {
        const std::array<Color, 11>::const_iterator found =
            std::find(accent_hints.begin(), accent_hints.end(), *manual_);
        row = first_accent_hint + static_cast<std::size_t>(found - accent_hints.begin());
    }
    (*window_.gallery_command_accent).selected_index = stxlib::Optional<std::size_t>::of(row);
    (*window_.gallery_command_colour).value = accent();
}

void ThemeStrip::choose_appearance() {
    if (reflecting_) {
        return;
    }
    const std::size_t row = (*window_.gallery_command_appearance).selected_index.read().value_or(depth_row);
    appearance_ = row == color_row ? GuiThemeMode::color : GuiThemeMode::depth;
    apply_theme();
}

void ThemeStrip::choose_accent() {
    if (reflecting_) {
        return;
    }
    picker_requested_ = false;
    const std::size_t row = (*window_.gallery_command_accent).selected_index.read().value_or(theme_accent_row);
    if (row == custom_accent_row) {
        picker_requested_ = true;
        accent_list_changed((*window_.gallery_command_accent).dropped_down.read());
        return;
    }
    host_accent_ = row == host_accent_row;
    manual_.reset();
    if (row >= first_accent_hint) {
        const std::size_t hint = row - first_accent_hint;
        if (hint < accent_hints.size()) {
            manual_ = accent_hints[hint];
        }
    }
    apply_theme();
}

void ThemeStrip::accent_list_changed(const bool open) {
    if (open || !picker_requested_) {
        return;
    }
    picker_requested_ = false;
    show_choices();
    static_cast<void>((*window_.gallery_command_colour).open_picker());
}

void ThemeStrip::choose_colour(const Color seed) {
    if (reflecting_) {
        return;
    }
    host_accent_ = false;
    manual_ = seed;
    apply_theme();
}

PresentationOverrides ThemeStrip::overrides() const {
    const PresentationOverrides* const current = window_.presentation_overrides();
    return current == nullptr ? PresentationOverrides{} : *current;
}

void ThemeStrip::choose_scheme() {
    if (reflecting_) {
        return;
    }
    const std::size_t row = (*window_.gallery_command_scheme).selected_index.read().value_or(light_row);
    if (row == dark_row && !window_.theme().supports(ColourScheme::dark)) {
        reflect_presentation(window_.presentation_settings());
        return;
    }
    PresentationOverrides chosen = overrides();
    chosen.colour_scheme.reset();
    chosen.high_contrast.reset();
    if (row == high_contrast_row) {
        chosen.high_contrast.set(true);
    } else {
        chosen.colour_scheme.set(row == dark_row ? ColourScheme::dark : ColourScheme::light);
    }
    window_.set_presentation_overrides(chosen);
}

void ThemeStrip::show_outlines(const bool checked) {
    if (reflecting_) {
        return;
    }
    PresentationOverrides chosen = overrides();
    chosen.show_diagnostics.set(checked);
    window_.set_presentation_overrides(chosen);
}

void ThemeStrip::follow_host_accent(const SystemColourHints&) {
    if (host_accent_ && appearance_ == GuiThemeMode::color) {
        apply_theme();
    }
}

void ThemeStrip::reflect_presentation(const PresentationSettings& settings) {
    ReflectControls reflecting(reflecting_);
    std::size_t row = settings.colour_scheme == ColourScheme::dark ? dark_row : light_row;
    if (settings.high_contrast) {
        row = high_contrast_row;
    }
    (*window_.gallery_command_scheme).selected_index = stxlib::Optional<std::size_t>::of(row);
    (*window_.gallery_diagnostics_outlines).checked = settings.show_diagnostics.value_or(false);
}

// A theme set from outside (the program's command line, for one) shows in
// the selectors without being set again.
void ThemeStrip::reflect_theme(const Theme& theme) {
    if (reflecting_) {
        return;
    }
    const bool derived = theme.definition().accent_seeding.derivation == ThemeAccentDerivation::gui_theme;
    (*window_.gallery_command_appearance).enabled = derived;
    if (derived) {
        appearance_ = theme.definition().accent_seeding.mode;
        host_accent_ = theme.definition().accent_seeding.follows_host;
        manual_.reset();
        const stxlib::Optional<ThemeRoleColours> input = theme.application_role("accent-input", MediaFacts{});
        if (appearance_ == GuiThemeMode::color && !host_accent_ && input.present() &&
            (*input.value()).foreground != GuiThemeSeed{}.accent) {
            manual_ = (*input.value()).foreground;
        }
    }
    show_choices();
}

} // namespace gui_forms::gallery

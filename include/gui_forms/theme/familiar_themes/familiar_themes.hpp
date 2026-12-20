#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include <stxlib/optional.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// The familiar themes (stage T4, phase 7; owner decisions of 2026-10-13
// and 2026-11-08): looks a Windows or macOS user recognizes, recreated in
// the theme language, never the vendors' bitmaps. Literal Windows
// rendering (raised buttons, sunken cells) lives only in these themes.
// Each is a floor sheet of `:family()` blocks (as the default theme's),
// evaluated once into its recipes over a structure-only recipe. A parts
// sheet can then specify individual surfaces, geometry and states. Each
// follows its visual reference where the engine can express it: 7.css for
// windows7-style, XP.css for xp-style, Windows 2000's standard scheme and
// frame controls for classic, Puppertino for macos-style. A reference value an enabled
// control would draw below the contrast gate (4.5:1 text, 3:1 boundaries,
// glyphs and focus) is changed to meet it, and the sheet says so; disabled
// controls are exempt (WCAG's inactive components), so they keep the
// references' values. The older Windows-familiar themes are light only (a dark
// color scheme resolves their light records); macos-style has a dark
// floor sheet too, from Puppertino's dark appearance. High contrast is
// derived from the role model, as for every theme. `windows-professional`
// is the stock Windows-familiar theme: a blend of
// Windows 2000, Office 2003 and Office 2007 touched toward Windows 10,
// light and dark (its sheets: src/core/theme/familiar_themes/
// windows_professional_sheets.hpp). windows_professional_theme_definition()
// stays the structural definition every built-in theme starts from.
enum class FamiliarTheme : std::uint8_t {
    // `classic`: the Windows 2000 look, its system colors and bevels on #D4D0C8.
    classic,
    // `modern-flat`: a flat modern look whose boundaries, hover, focus and
    // input stay unequivocal (M076).
    modern_flat,
    // `xp-style`: a Luna-like look, white-to-beige plates with navy frames.
    xp_style,
    // `windows7-style`: an Aero-like look; its window glass waits for T5,
    // and until then its windows are opaque.
    windows7_style,
    // `macos-style`: a macOS-like look after Puppertino, translucent plates
    // with round corners, light and dark.
    macos_style,
    // `windows-professional`: the stock Windows-familiar theme, Windows
    // 2000's bevels, Office 2003's strips and gold highlights and Office
    // 2007's light blue gloss, made crisper toward Windows 10; light and
    // dark.
    windows_professional,
    // `glossy-messenger`: the lavender instant-messenger look of the late
    // 2000s, matched exactly to the owner's reference (2026-11-28): warm
    // off-white stock, a glass menu bar in the caption's purple, lilac
    // rows and tabs, light only.
    glossy_messenger,
    // Compatibility entries keep their original enum values and
    // builders. The installed theme list omits Lodestone and Candy.
    // `lodestone`: the self-adjusting theme (owner, 2026-11-28 and
    // 2026-11-29), derived from one color by the perceptual depth rules
    // (gui_forms/theme/perception): layers, states, text and accent, light
    // and dark, correct by construction. This entry is its default seed;
    // build_perceptual_theme builds it from any color.
    lodestone,
    // `candy`: one dye washed over white paper, fitted
    // to a 2009 desktop messenger's lavender chrome: every surface is the
    // accent at a strength, the washes receding under content. This entry
    // is its default (the messenger's dye, #675884); build_candy_theme
    // builds any flavour, and as a program theme it follows the host's
    // accent. Light only.
    candy,
    // Compatibility builders for the two pre-merger looks.
    gui_material,
    gui_professional,
    // The first current package after the retained compatibility IDs.
    gui_theme,
    count,
};

inline constexpr std::size_t familiar_theme_count = static_cast<std::size_t>(FamiliarTheme::count);

// The theme's id (`classic`, `modern-flat`, `xp-style`, `windows7-style`,
// `macos-style`, `windows-professional`, `glossy-messenger`, `lodestone`,
// `candy`, `gui-material`, `gui-professional`, `gui-theme`); empty for `count`.
[[nodiscard]] GUI_FORMS_API std::string_view familiar_theme_id(FamiliarTheme theme) noexcept;

// The theme `id` names, or none.
[[nodiscard]] GUI_FORMS_API stxlib::Optional<FamiliarTheme> familiar_theme_named(std::string_view id) noexcept;

// The theme's floor sheet (`<id>/floor.css` in diagnostics). Static
// storage; empty for `count`.
[[nodiscard]] GUI_FORMS_API std::string_view familiar_theme_floor_sheet(FamiliarTheme theme) noexcept;

// The theme's dark floor sheet (`<id>/floor-dark.css`), whose records the
// theme's dark color scheme resolves (ThemeDarkVariant::authored).
// Static storage; empty for a light-only theme and for `count`.
[[nodiscard]] GUI_FORMS_API std::string_view familiar_theme_dark_floor_sheet(FamiliarTheme theme) noexcept;

// A built theme and what building it measured. When the floor sheet is
// refused, `theme` keeps windows-professional's recipes under the theme's
// id and `diagnostics` says why; the stock sheets compile with no
// diagnostics (tests/familiar_themes_tests).
struct GUI_FORMS_API FamiliarThemeBuild final {
    std::shared_ptr<const Theme> theme{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    // Work for the light floor, any dark floor and the parts, counted in
    // ThemeCompileWork operations independently of the machine.
    std::uint64_t compile_operations{};
    // Wall time of the build, on the first call's thread.
    std::chrono::nanoseconds build_time{};
};

// A seeded theme's build (build_perceptual_theme): the theme and what
// building it measured, the palettes it was derived from, its relations
// checked against them, the sheets written from them (kept with the build:
// the theme's compiled rules came from them) and the readable depth report.
struct GUI_FORMS_API PerceptualThemeBuild final {
    FamiliarThemeBuild build{};
    PerceptualPalette light{};
    PerceptualPalette dark{};
    std::vector<RelationRow> relations{};
    std::string floor_sheet{};
    std::string dark_floor_sheet{};
    std::string parts_sheet{};
    std::string report{};
};

// The `lodestone` theme from `seed`, light and dark: derived, written as
// sheets, built as the familiar themes are, and checked. Built when the
// seed changes (a user's color choice), never per frame. Every relation
// holds for any seed (the derivation's construction; tests/
// perception_tests); a broken one is reported in `relations` and `report`
// and does not refuse the theme.
[[nodiscard]] GUI_FORMS_API PerceptualThemeBuild build_perceptual_theme(const PerceptualSeed& seed);

// A candy flavour: its dye (the accent) and how strongly it washes (0 to
// 1: 0.5 to 1.5 times the measured strengths; 0.5 is the reference).
struct GUI_FORMS_API CandySeed final {
    // The messenger lavender's purple, the dye a flavour not following the
    // host takes.
    Color accent{Color::rgba(0x66, 0x41, 0xbf)};
    double tint_strength{0.5};
    // As PerceptualSeed::follows_host.
    bool follows_host{true};
};

// The `candy` theme of `seed` (light only): derived, written as sheets,
// built as the familiar themes are, and checked (`relations`, `report`;
// `light` holds the accent's perceptual palette, `dark` a copy of it).
// Built when the flavour changes, never per frame.
[[nodiscard]] GUI_FORMS_API PerceptualThemeBuild build_candy_theme(const CandySeed& seed);

// Depth uses fixed blue and gold. Only Color reads the accent or tracks
// the host. Its package assigns the lightness of each step in the chart.
struct GUI_FORMS_API GuiThemeSeed final {
    Color accent{Color::rgba(0x32, 0x6c, 0xb4)};
    bool follows_host{true};
    GuiThemeMode mode{GuiThemeMode::depth};
};

[[nodiscard]] GUI_FORMS_API PerceptualThemeBuild build_gui_theme(const GuiThemeSeed& seed);

// Compatibility inputs for the former Material and Professional themes.
struct GUI_FORMS_API GuiMaterialSeed final {
    Color accent{Color::rgba(0x50, 0x60, 0xb1)};
    bool follows_host{true};
};

// The frame hue in gui.professional. Paper, blue selections and gold
// commands keep their own colours under every frame.
struct GUI_FORMS_API GuiProfessionalSeed final {
    Color accent{Color::rgba(0x32, 0x6c, 0xb4)};
    bool follows_host{true};
};

// The `gui-professional` package in both schemes. Changing the seed
// rebuilds the frame, ribbon and workspace with independent lightness
// stops, keeping the colours of selected records and commands.
[[nodiscard]] GUI_FORMS_API PerceptualThemeBuild build_gui_professional_theme(const GuiProfessionalSeed& seed);

// The `gui-material` package in both schemes. The accent selects a
// calibrated hue for interaction states. The window keeps its own light.
[[nodiscard]] GUI_FORMS_API PerceptualThemeBuild build_gui_material_theme(const GuiMaterialSeed& seed);

// A seed from the host's accent (ApplicationResources::system_colour_hints,
// which macOS and Windows report; Linux reports none): the accent the user
// picked in the host's settings, or the default seed's where the host
// reports none. Rebuild on system_colour_hints_changed.
[[nodiscard]] GUI_FORMS_API PerceptualSeed host_accent_seed(const SystemColourHints& hints) noexcept;
// A candy flavour from the host's accent, at `tint_strength`: the host's
// accent colors candy as Windows' accent colors its chrome.
[[nodiscard]] GUI_FORMS_API CandySeed host_accent_candy(const SystemColourHints& hints, double tint_strength) noexcept;
// gui.material's accent from the host's.
[[nodiscard]] GUI_FORMS_API GuiMaterialSeed host_accent_gui_material(const SystemColourHints& hints) noexcept;

// The theme, built on its first call (thread-safe; later calls return the
// same build) and kept for the life of the program. `theme` is below
// familiar_theme_count.
[[nodiscard]] GUI_FORMS_API const FamiliarThemeBuild& familiar_theme_build(FamiliarTheme theme);
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const Theme> familiar_theme(FamiliarTheme theme);

// The registry collects C++ themes and packages under assets/themes.
// A package supplies its id, title and order in its manifest. A theme
// with a seeded builder retains that builder. Lookup includes the older
// names kept for saved settings. The chooser lists current entries only.
struct GUI_FORMS_API BuiltInTheme final {
    // The theme's id: a FamiliarTheme's, or its package's directory name.
    std::string_view id{};
    // The title a program shows for it.
    std::string_view title{};
    // Where the registry lists it, lowest first; ties by id.
    std::uint32_t order{};
    // The C++ theme of the same id, where there is one.
    stxlib::Optional<FamiliarTheme> familiar{};
    // Whether it ships as a package in assets/themes.
    bool packaged{};
};

// The current choices, by order and then id. Deprecated themes remain
// available by explicit id to existing programs. Static storage, made on the
// first call (thread-safe).
[[nodiscard]] GUI_FORMS_API std::span<const BuiltInTheme> built_in_themes();
// An explicit lookup includes deprecated themes for compatibility.
// Gui.Prototype retains the gui-forms id and accepts gui-prototype too.
[[nodiscard]] GUI_FORMS_API const BuiltInTheme* built_in_theme_named(std::string_view id);
// The theme's build, made on its first call (thread-safe) and kept for the
// life of the program: a FamiliarTheme's familiar_theme_build, else its
// package compiled as a program loading it from disk compiles it.
[[nodiscard]] GUI_FORMS_API const FamiliarThemeBuild& built_in_theme_build(const BuiltInTheme& theme);
// The theme `id` names, built on first use; null for none.
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const Theme> built_in_theme(std::string_view id);

} // namespace gui_forms

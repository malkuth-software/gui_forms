#include "../../../core/collections/array.hpp"
#include "pages.hpp"

#include "gallery_theme_package.hpp"
#include "theme-settings_form.hpp"

#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/group_box.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace gui_forms::gallery::pages {

namespace {

// The themes the list offers, in its order (demo/pages/theme-settings.form).
// The first two compile the Gallery's own theme package onto their base;
// the rest are the familiar themes, which carry no Gallery roles.
enum class ThemeChoice : std::uint8_t {
    gui_forms,
    windows_professional,
    classic,
    modern_flat,
    xp_style,
    windows7_style,
    macos_style,
    glossy_messenger,
    lodestone,
    candy,
    gui_material,
    nacre,
    euclid,
    count,
};

constexpr std::size_t theme_choice_count = static_cast<std::size_t>(ThemeChoice::count);
// gui-forms, then every familiar theme in the registry: a theme added there
// fails the build until the list offers it.
static_assert(theme_choice_count == 1U + familiar_theme_count,
              "the theme list offers gui-forms and every familiar theme");

// Where the selected theme shows.
enum class ThemeScope : std::uint8_t {
    // The resources' theme: every window sharing them.
    every_window,
    // This window alone (GalleryContext::show_window_theme, Part K).
    this_window,
    // The preview group alone (Control::set_theme_override).
    preview,
};

// The scheme radios' choice.
enum class SchemeChoice : std::uint8_t { light, dark, high_contrast };

std::string_view theme_choice_id(const ThemeChoice choice) noexcept {
    switch (choice) {
    case ThemeChoice::gui_forms: return "gui-forms";
    case ThemeChoice::windows_professional: return "windows-professional";
    case ThemeChoice::classic: return "classic";
    case ThemeChoice::modern_flat: return "modern-flat";
    case ThemeChoice::xp_style: return "xp-style";
    case ThemeChoice::windows7_style: return "windows7-style";
    case ThemeChoice::macos_style: return "macos-style";
    case ThemeChoice::glossy_messenger: return "glossy-messenger";
    case ThemeChoice::lodestone: return "lodestone";
    case ThemeChoice::candy: return "candy";
    case ThemeChoice::gui_material: return "gui-material";
    case ThemeChoice::nacre: return "nacre";
    case ThemeChoice::euclid: return "euclid";
    case ThemeChoice::count: return {};
    default: return {};
    }
}

// The familiar theme a choice names; none for the two Gallery bases.
std::optional<FamiliarTheme> familiar_for(const ThemeChoice choice) noexcept {
    switch (choice) {
    case ThemeChoice::classic: return FamiliarTheme::classic;
    case ThemeChoice::modern_flat: return FamiliarTheme::modern_flat;
    case ThemeChoice::xp_style: return FamiliarTheme::xp_style;
    case ThemeChoice::windows7_style: return FamiliarTheme::windows7_style;
    case ThemeChoice::macos_style: return FamiliarTheme::macos_style;
    case ThemeChoice::glossy_messenger: return FamiliarTheme::glossy_messenger;
    case ThemeChoice::lodestone: return FamiliarTheme::lodestone;
    case ThemeChoice::candy: return FamiliarTheme::candy;
    case ThemeChoice::gui_material: return FamiliarTheme::gui_material;
    case ThemeChoice::nacre: return FamiliarTheme::nacre;
    case ThemeChoice::euclid: return FamiliarTheme::euclid;
    case ThemeChoice::gui_forms:
    case ThemeChoice::windows_professional:
    case ThemeChoice::count:
        return std::nullopt;
    default: return std::nullopt;
    }
}

} // namespace

// Owns the theme-settings page that demo/pages/theme-settings.form
// describes, and applies its choices to the running Gallery:
//   - a theme from the list, built on first use and kept (the two Gallery
//     bases are compiled into the window's resources, so their images live
//     with them; the familiar themes are process-wide builds);
//   - the scope: the resources' theme (every window sharing them), this
//     window's theme override (Part K), or the preview group's control
//     override. A wider scope clears the narrower overrides, so what it
//     sets is what shows; the preview scope changes nothing else;
//   - the colour scheme, through this window's presentation overrides:
//     light, dark (offered only while the selected theme has a dark
//     variant) or high contrast; or the host's preference, through the
//     bound Follow box (ApplicationResources::set_automatic_colour_scheme);
//   - Restore, a bound Command, which returns the resources to the theme
//     the Gallery started with and clears every override the page set.
// The window is reached through the page's controls once the Gallery is
// shown; a choice made before that changes nothing and says so. Every
// handler runs on the UI thread, which compile_theme_package requires.
class ThemeSettingsPage final : public gui_forms::Component {
public:
    ThemeSettingsPage(const std::shared_ptr<Surface>& body, const std::shared_ptr<PageContext>& context);

private:
    // The document binds the Command and the Value (FD-6).
    template <typename> friend class ThemeSettingsDocument;

    void mount_document(const std::shared_ptr<Surface>& body);
    [[nodiscard]] Window* window() const noexcept;
    [[nodiscard]] std::shared_ptr<const Theme> build_theme(Window& window, ThemeChoice choice);
    [[nodiscard]] ThemeScope scope() const noexcept;
    [[nodiscard]] SchemeChoice scheme() const noexcept;
    void apply_theme();
    void apply_scheme();
    void offer_dark(const Theme& theme);
    void refresh_state();
    void report(std::string text);
    void show_window_theme(Window& window, std::shared_ptr<const Theme> theme);

    void on_theme_selected(const ListSelectionChange& change);
    void on_scheme_checked(bool checked);
    void on_scope_checked(bool checked);
    void on_follow_host(bool follow);
    void on_restore();
    void on_seed_changed(Color seed);
    void on_tint_changed(double tint);
    void rebuild_seeded();
    std::shared_ptr<const Theme> build_seeded(ThemeChoice choice);
    void on_host_accent(bool follow);
    void reseed_running(bool follow);
    void on_system_colours(const SystemColourHints& hints);

    // The shell's page context, which owns this page (its components): an
    // observation, so no cycle. Its `compiled` GalleryContext shows a
    // theme in the Gallery window alone (show_window_theme).
    std::weak_ptr<PageContext> context_{};
    Command restore_{"gallery.theme-settings.restore.command", "Restore the Gallery theme"};
    Value<bool> follow_host_{false};
    // candy's tint strength, 0 to 100 (the tint track bar binds it).
    Value<double> tint_{50.0};
    // Whether the seed is the host's accent (the check box binds it).
    Value<bool> host_accent_{true};
    // Declared after the Command and the Value its controls bind, so it is
    // released first.
    ThemeSettingsDocument<ThemeSettingsPage> document_{};
    // lodestone built from the seed editor's colour, kept with its sheets
    // (the build owns them); null until the seed is first changed, when
    // the default seed's build (FamiliarTheme::lodestone) stands.
    std::unique_ptr<PerceptualThemeBuild> seeded_{};
    // The running theme rebuilt by the accent switch (reseed_running), kept
    // as the page's other builds are.
    std::unique_ptr<PerceptualThemeBuild> running_{};
    std::unique_ptr<PerceptualThemeBuild> candied_{};
    std::unique_ptr<PerceptualThemeBuild> materialed_{};
    // Whether the page listens to the resources' colour hints.
    bool host_colours_subscribed_{};
    // Whether the seed or tint has changed since the start: the seeded themes
    // are then built from them when chosen (build_seeded), not from their
    // defaults.
    bool seeded_from_editor_{};
    // Set while the page writes the seed editor itself (the host's accent,
    // a theme's own colour), so that only the user's edits count as edited.
    bool setting_seed_{};
    // Whether the user has typed a seed since the switch was last turned
    // off: the seeded themes then take it instead of their own colours.
    bool edited_seed_{};
    // Built themes by ThemeChoice, null until first chosen.
    std::array<std::shared_ptr<const Theme>, theme_choice_count> themes_{};
    // The resources' theme before the page first changed it, for Restore.
    std::shared_ptr<const Theme> original_{};
    std::optional<ThemeChoice> selected_{};
    // Whether the page set this window's theme override.
    bool window_override_{};
    // Set while the page itself checks a scheme radio, so the radio's
    // change does not apply the scheme a second time.
    bool updating_scheme_{};
};

ThemeSettingsPage::ThemeSettingsPage(const std::shared_ptr<Surface>& body,
                                     const std::shared_ptr<PageContext>& context)
    : context_(context) {
    document_.initialize_component(*this);
    mount_document(body);
    on((*document_.gallery_theme_settings_themes).selection_changed(), *this,
       &ThemeSettingsPage::on_theme_selected);
    const stx::Array<std::shared_ptr<RadioButton>, 3> schemes{
        document_.gallery_theme_settings_scheme_light, document_.gallery_theme_settings_scheme_dark,
        document_.gallery_theme_settings_scheme_high_contrast};
    for (const std::shared_ptr<RadioButton>& radio : schemes.view()) {
        on((*radio).checked_changed(), *this, &ThemeSettingsPage::on_scheme_checked);
    }
    const stx::Array<std::shared_ptr<RadioButton>, 3> scopes{
        document_.gallery_theme_settings_scope_every_window, document_.gallery_theme_settings_scope_this_window,
        document_.gallery_theme_settings_scope_preview};
    for (const std::shared_ptr<RadioButton>& radio : scopes.view()) {
        on((*radio).checked_changed(), *this, &ThemeSettingsPage::on_scope_checked);
    }
    on(follow_host_.changed(), *this, &ThemeSettingsPage::on_follow_host);
    on(restore_.invoked(), *this, &ThemeSettingsPage::on_restore);
    ColorValueEditor& seed = *document_.gallery_theme_settings_preview_seed;
    seed.value = PerceptualSeed{}.accent;
    // Following the host's accent by default: the program theme follows it
    // (ApplicationResources::install_host_accent_theme), and the editor waits.
    seed.enabled = !host_accent_.get();
    on(seed.value_changed(), *this, &ThemeSettingsPage::on_seed_changed);
    on(tint_.changed(), *this, &ThemeSettingsPage::on_tint_changed);
    on(host_accent_.changed(), *this, &ThemeSettingsPage::on_host_accent);
}

void ThemeSettingsPage::mount_document(const std::shared_ptr<Surface>& body) {
    // The document's root is a declared boundary only: its one child, the
    // flow panel, moves into the shell's page body's place. The copy of the
    // child list keeps the iteration valid while the root shrinks.
    Control& root = *document_.gallery_theme_settings_document;
    mount_form_children(root, *body);
}

Window* ThemeSettingsPage::window() const noexcept {
    Window* const attached = (*document_.gallery_theme_settings_themes).attached_window();
    return attached;
}

// Builds the choice's theme on first use. A refused Gallery compile leaves
// the slot empty and returns null; the report names the first finding.
std::shared_ptr<const Theme> ThemeSettingsPage::build_theme(Window& window, const ThemeChoice choice) {
    const std::size_t slot = static_cast<std::size_t>(choice);
    if (themes_[slot]) {
        return themes_[slot];
    }
    const bool seeded = choice == ThemeChoice::lodestone || choice == ThemeChoice::candy ||
                        choice == ThemeChoice::gui_material;
    // The seeded themes are built here from the switch and the seed (one
    // rule, build_seeded), so the preview, this window and every window
    // agree with the running theme.
    if (seeded) {
        return build_seeded(choice);
    }
    const std::optional<FamiliarTheme> familiar = familiar_for(choice);
    if (familiar) {
        themes_[slot] = familiar_theme(*familiar);
        return themes_[slot];
    }
    ThemeCompileOptions options{};
    options.controls = stock_control_anatomies();
    options.effects = &built_in_effect_registry();
    options.base = choice == ThemeChoice::gui_forms ? ThemeBase::gui_forms : ThemeBase::windows_professional;
    const ThemeLibrary library{};
    const std::shared_ptr<ApplicationResources> resources = window.resources();
    const ThemeCompileResult result = (*resources).compile_theme_package(gallery_theme_package(), library, options);
    if (!result.succeeded()) {
        std::string text = "The Gallery theme on " + std::string(theme_choice_id(choice)) + " was refused";
        if (!result.diagnostics().empty()) {
            const ThemeCompileDiagnostic& first = result.diagnostics().front();
            text += ": " + first.code + " " + first.name;
        }
        report(std::move(text));
        return nullptr;
    }
    themes_[slot] = result.theme();
    return themes_[slot];
}

ThemeScope ThemeSettingsPage::scope() const noexcept {
    if ((*document_.gallery_theme_settings_scope_this_window).checked.read()) {
        return ThemeScope::this_window;
    }
    if ((*document_.gallery_theme_settings_scope_preview).checked.read()) {
        return ThemeScope::preview;
    }
    return ThemeScope::every_window;
}

SchemeChoice ThemeSettingsPage::scheme() const noexcept {
    if ((*document_.gallery_theme_settings_scheme_dark).checked.read()) {
        return SchemeChoice::dark;
    }
    if ((*document_.gallery_theme_settings_scheme_high_contrast).checked.read()) {
        return SchemeChoice::high_contrast;
    }
    return SchemeChoice::light;
}

// Applies the selected theme at the selected scope. A theme the resources
// refuse (an inline style that does not compile against it) leaves every
// theme as it was and says why.
void ThemeSettingsPage::apply_theme() {
    Window* const target = window();
    if (target == nullptr || !selected_) {
        refresh_state();
        return;
    }
    const std::shared_ptr<const Theme> theme = build_theme(*target, *selected_);
    if (!theme) {
        return;
    }
    const std::shared_ptr<ApplicationResources> resources = (*target).resources();
    if (!original_) {
        original_ = (*resources).program_theme_ptr();
    }
    GroupBox& preview = *document_.gallery_theme_settings_preview;
    try {
        switch (scope()) {
        case ThemeScope::every_window:
            preview.clear_theme_override();
            show_window_theme(*target, nullptr);
            window_override_ = false;
            (*resources).set_theme(theme);
            break;
        case ThemeScope::this_window:
            preview.clear_theme_override();
            show_window_theme(*target, theme);
            window_override_ = true;
            break;
        case ThemeScope::preview:
            preview.set_theme_override(theme);
            break;
        default:
            preview.set_theme_override(theme);
            break;
        }
    } catch (const std::invalid_argument& refusal) {
        report(std::string("The theme was refused: ") + refusal.what());
        return;
    }
    offer_dark(*theme);
    refresh_state();
}

// Writes this window's colour-scheme and high-contrast overrides, keeping
// its other overrides. Following the host clears the scheme override, so
// the host's preference reaches the window.
void ThemeSettingsPage::apply_scheme() {
    Window* const target = window();
    if (target == nullptr) {
        refresh_state();
        return;
    }
    PresentationOverrides overrides{};
    if (const PresentationOverrides* const current = (*target).presentation_overrides()) {
        overrides = *current;
    }
    overrides.colour_scheme.reset();
    overrides.high_contrast.reset();
    const SchemeChoice choice = scheme();
    if (choice == SchemeChoice::high_contrast) {
        overrides.high_contrast.set(true);
    } else if (!follow_host_.get()) {
        overrides.colour_scheme.set(choice == SchemeChoice::dark ? ColourScheme::dark : ColourScheme::light);
    }
    (*target).set_presentation_overrides(overrides);
    refresh_state();
}

// Dark is offered only while the theme has a dark variant (a light-only
// theme resolves its light records in dark); a dark choice the new theme
// cannot show returns to light.
void ThemeSettingsPage::offer_dark(const Theme& theme) {
    const bool dark = theme.supports(ColourScheme::dark);
    RadioButton& dark_radio = *document_.gallery_theme_settings_scheme_dark;
    dark_radio.enabled = dark && !follow_host_.get();
    if (dark || !dark_radio.checked.read()) {
        return;
    }
    updating_scheme_ = true;
    (*document_.gallery_theme_settings_scheme_light).checked = true;
    updating_scheme_ = false;
    apply_scheme();
}

void ThemeSettingsPage::refresh_state() {
    Window* const target = window();
    if (target == nullptr) {
        report("Show the Gallery to apply a theme");
        return;
    }
    const std::shared_ptr<ApplicationResources> resources = (*target).resources();
    const std::string resources_id((*resources).program_theme().id());
    (*document_.gallery_theme_settings_state_resources).text = "Resources' theme: " + resources_id;
    const std::string window_id((*target).theme().id());
    (*document_.gallery_theme_settings_state_window)
        .text = window_override_ ? "This window: " + window_id + " (window override)"
                                   : "This window: " + window_id + " (follows the resources)";
    const std::shared_ptr<const Theme> preview = (*document_.gallery_theme_settings_preview).theme_override();
    (*document_.gallery_theme_settings_state_preview)
        .text = preview ? "Preview: " + std::string((*preview).id()) + " (control override)"
                          : std::string("Preview: follows the window");
    std::string scheme_text = "Scheme: ";
    const PresentationOverrides* const overrides = (*target).presentation_overrides();
    if (overrides != nullptr && (*overrides).high_contrast.value_or(false)) {
        scheme_text += "high contrast";
    } else if (overrides != nullptr && (*overrides).colour_scheme.present()) {
        scheme_text += std::string(colour_scheme_name(*(*overrides).colour_scheme.value()));
    } else {
        scheme_text += follow_host_.get() ? "the host's preference" : "the window's own";
    }
    (*document_.gallery_theme_settings_state_scheme).text = std::move(scheme_text);
}

void ThemeSettingsPage::report(std::string text) {
    (*document_.gallery_theme_settings_state_resources).text = std::move(text);
}

// The Gallery's own hook for a window theme (GalleryContext::
// show_window_theme, Part K); a page context without the Gallery's
// context (a page built alone) sets the window's override directly.
void ThemeSettingsPage::show_window_theme(Window& window, std::shared_ptr<const Theme> theme) {
    const std::shared_ptr<PageContext> context = context_.lock();
    if (context && (*context).compiled) {
        (*(*context).compiled).show_window_theme(std::move(theme));
        return;
    }
    window.set_theme_override(std::move(theme));
}

void ThemeSettingsPage::on_theme_selected(const ListSelectionChange& change) {
    static_cast<void>(change);
    const stxlib::Optional<std::size_t> index = (*document_.gallery_theme_settings_themes).selected_index();
    if (index.absent() || *index.value() >= theme_choice_count) {
        return;
    }
    selected_ = static_cast<ThemeChoice>(*index.value());
    apply_theme();
}

// A radio's change reaches both the radio unchecked and the one checked;
// only the checked one applies.
void ThemeSettingsPage::on_scheme_checked(const bool checked) {
    if (!checked || updating_scheme_) {
        return;
    }
    apply_scheme();
}

void ThemeSettingsPage::on_scope_checked(const bool checked) {
    if (!checked) {
        return;
    }
    apply_theme();
}

void ThemeSettingsPage::on_follow_host(const bool follow) {
    Window* const target = window();
    if (target == nullptr) {
        refresh_state();
        return;
    }
    (*(*target).resources()).set_automatic_colour_scheme(follow);
    (*document_.gallery_theme_settings_scheme_light).enabled = !follow;
    // Without a chosen theme the Gallery's own is shown, and dark is
    // offered as the window's own scheme would be.
    bool dark = true;
    if (selected_) {
        const std::shared_ptr<const Theme>& theme = themes_[static_cast<std::size_t>(*selected_)];
        if (theme) {
            dark = (*theme).supports(ColourScheme::dark);
        }
    }
    (*document_.gallery_theme_settings_scheme_dark).enabled = !follow && dark;
    apply_scheme();
}

// Returns every window sharing the resources to the theme the Gallery
// started with and clears the overrides the page set: the window's theme,
// the preview's theme, the scheme and high contrast.
void ThemeSettingsPage::on_restore() {
    Window* const target = window();
    if (target == nullptr) {
        refresh_state();
        return;
    }
    (*document_.gallery_theme_settings_preview).clear_theme_override();
    show_window_theme(*target, nullptr);
    window_override_ = false;
    if (original_) {
        (*(*target).resources()).set_theme(original_);
    }
    selected_.reset();
    (*document_.gallery_theme_settings_themes).clear_selection();
    updating_scheme_ = true;
    (*document_.gallery_theme_settings_scheme_light).checked = true;
    (*document_.gallery_theme_settings_scope_every_window).checked = true;
    updating_scheme_ = false;
    (*document_.gallery_theme_settings_scheme_dark).enabled = !follow_host_.get();
    PresentationOverrides overrides{};
    if (const PresentationOverrides* const current = (*target).presentation_overrides()) {
        overrides = *current;
    }
    overrides.colour_scheme.reset();
    overrides.high_contrast.reset();
    (*target).set_presentation_overrides(overrides);
    refresh_state();
}

// A new seed or tint rebuilds the seeded themes (rebuild_seeded).
void ThemeSettingsPage::on_seed_changed(const Color seed) {
    static_cast<void>(seed);
    if (!setting_seed_) {
        edited_seed_ = true;
    }
    rebuild_seeded();
}

void ThemeSettingsPage::on_tint_changed(const double tint) {
    static_cast<void>(tint);
    rebuild_seeded();
}

// Following the host's accent: the seed becomes the accent the host
// reports (macOS and Windows; the default seed where none is reported),
// the editor is set to it and disabled, and each later change of the
// host's colours rebuilds the seeded themes.
void ThemeSettingsPage::on_host_accent(const bool follow) {
    ColorValueEditor& editor = *document_.gallery_theme_settings_preview_seed;
    editor.enabled = !follow;
    Window* const target = window();
    if (follow && target != nullptr && !host_colours_subscribed_) {
        on((*(*target).resources()).system_colour_hints_changed(), *this, &ThemeSettingsPage::on_system_colours);
        host_colours_subscribed_ = true;
    }
    if (follow && target != nullptr) {
        // A changed value rebuilds through on_seed_changed; an unchanged one
        // needs no rebuild.
        const PerceptualSeed seed = host_accent_seed((*(*target).resources()).system_colour_hints());
        setting_seed_ = true;
        editor.value = seed.accent;
        setting_seed_ = false;
    }
    // Not following, the seed returns to the selected theme's own colour
    // (owner 2026-11-29: candy goes to the messenger lavender): candy's dye,
    // gui.material's lamp green, else lodestone's blue.
    if (!follow) {
        Color own = PerceptualSeed{}.accent;
        if (selected_ && *selected_ == ThemeChoice::candy) {
            own = CandySeed{}.accent;
        }
        if (selected_ && *selected_ == ThemeChoice::gui_material) {
            own = GuiMaterialSeed{}.accent;
        }
        edited_seed_ = false;
        setting_seed_ = true;
        editor.value = own;
        setting_seed_ = false;
        // An unchanged editor raises no change: the seeded themes are
        // rebuilt from their own colours here.
        rebuild_seeded();
    }
    reseed_running(follow);
}

// The switch governs the running theme too (owner 2026-11-29: switching the
// accent off must bring candy's purple back): a running theme derived from an
// accent (candy, gui.material, lodestone; ThemeDefinition::accent_seeding)
// is rebuilt from the host's accent while following, else from its own
// colour, and set on the resources, so every window shows what the switch
// says. Without this the resources kept re-seeding it from the host
// (ApplicationResources::install_host_accent_theme) whatever the switch showed.
void ThemeSettingsPage::reseed_running(const bool follow) {
    Window* const target = window();
    if (target == nullptr) {
        return;
    }
    const std::shared_ptr<ApplicationResources> resources = (*target).resources();
    const std::shared_ptr<const Theme> running = (*resources).program_theme_ptr();
    if (!running) {
        return;
    }
    const ThemeAccentSeeding seeding = (*running).definition().accent_seeding;
    if (seeding.derivation == ThemeAccentDerivation::none || seeding.follows_host == follow) {
        return;
    }
    const SystemColourHints& hints = (*resources).system_colour_hints();
    if (seeding.derivation == ThemeAccentDerivation::candy) {
        CandySeed flavour = follow ? host_accent_candy(hints, seeding.tint_strength) : CandySeed{};
        flavour.tint_strength = seeding.tint_strength;
        flavour.follows_host = follow;
        running_ = std::make_unique<PerceptualThemeBuild>(build_candy_theme(flavour));
    } else if (seeding.derivation == ThemeAccentDerivation::gui_material) {
        GuiMaterialSeed lamp = follow ? host_accent_gui_material(hints) : GuiMaterialSeed{};
        lamp.follows_host = follow;
        running_ = std::make_unique<PerceptualThemeBuild>(build_gui_material_theme(lamp));
    } else {
        PerceptualSeed request = follow ? host_accent_seed(hints) : PerceptualSeed{};
        request.follows_host = follow;
        running_ = std::make_unique<PerceptualThemeBuild>(build_perceptual_theme(request));
    }
    if (!(*running_).build.theme) {
        return;
    }
    try {
        (*resources).set_theme((*running_).build.theme);
    } catch (const std::invalid_argument& refusal) {
        report(std::string("The rebuilt theme was refused: ") + refusal.what());
        return;
    }
    refresh_state();
}

void ThemeSettingsPage::on_system_colours(const SystemColourHints& hints) {
    if (!host_accent_.get()) {
        return;
    }
    setting_seed_ = true;
    (*document_.gallery_theme_settings_preview_seed).value = host_accent_seed(hints).accent;
    setting_seed_ = false;
}

// A new seed or tint marks the seeded themes stale and rebuilds only the
// one shown (once per change, never per frame); the others are built from
// the same seed when they are chosen (build_theme). The caption says what
// the shown one's derivation did.
void ThemeSettingsPage::rebuild_seeded() {
    seeded_from_editor_ = true;
    themes_[static_cast<std::size_t>(ThemeChoice::lodestone)] = nullptr;
    themes_[static_cast<std::size_t>(ThemeChoice::candy)] = nullptr;
    themes_[static_cast<std::size_t>(ThemeChoice::gui_material)] = nullptr;
    const Color seed = (*document_.gallery_theme_settings_preview_seed).value.read();
    std::string caption = "seed " + colour_hex(seed) + ", tint " + std::to_string(static_cast<std::int32_t>(tint_.get())) + "%";
    const bool shows_seeded = selected_ && (*selected_ == ThemeChoice::lodestone || *selected_ == ThemeChoice::candy ||
                                            *selected_ == ThemeChoice::gui_material);
    if (shows_seeded) {
        static_cast<void>(build_seeded(*selected_));
        const PerceptualThemeBuild* const shown = *selected_ == ThemeChoice::lodestone ? seeded_.get()
                                                  : *selected_ == ThemeChoice::candy   ? candied_.get()
                                                                                       : materialed_.get();
        if (shown != nullptr) {
            std::size_t broken = 0U;
            for (const RelationRow& row : (*shown).relations) {
                if (row.verdict == RelationVerdict::fail) {
                    ++broken;
                }
            }
            caption += ": accent " + colour_hex((*shown).light.accent);
            if ((*shown).light.accent_moved_off_gold || (*shown).dark.accent_moved_off_gold) {
                caption += ", moved off the gold";
            }
            caption += broken == 0U ? "; every relation holds" : "; " + std::to_string(broken) + " relations broken";
        }
    }
    (*document_.gallery_theme_settings_preview_caption).text = std::move(caption);
    if (shows_seeded) {
        apply_theme();
    }
}

// The seeded theme `choice` (lodestone, candy or gui.material) from the seed
// editor's colour and the tint, its build kept (it owns the theme's sheets).
std::shared_ptr<const Theme> ThemeSettingsPage::build_seeded(const ThemeChoice choice) {
    // The seed: the host's accent while following; else the user's typed
    // seed, or, untouched, the theme's own colour (candy's purple,
    // gui.material's green, lodestone's blue).
    const bool follows = host_accent_.get();
    Color seed = (*document_.gallery_theme_settings_preview_seed).value.read();
    Window* const target = window();
    if (follows && target != nullptr) {
        seed = host_accent_seed((*(*target).resources()).system_colour_hints()).accent;
    } else if (!follows && !edited_seed_) {
        seed = choice == ThemeChoice::candy          ? CandySeed{}.accent
               : choice == ThemeChoice::gui_material ? GuiMaterialSeed{}.accent
                                                     : PerceptualSeed{}.accent;
    }
    const double tint = tint_.get() / 100.0;
    const std::size_t slot = static_cast<std::size_t>(choice);
    if (choice == ThemeChoice::candy) {
        CandySeed flavour{};
        flavour.accent = seed;
        flavour.tint_strength = tint;
        flavour.follows_host = follows;
        candied_ = std::make_unique<PerceptualThemeBuild>(build_candy_theme(flavour));
        themes_[slot] = (*candied_).build.theme;
    } else if (choice == ThemeChoice::gui_material) {
        GuiMaterialSeed lamp{};
        lamp.accent = seed;
        lamp.follows_host = follows;
        materialed_ = std::make_unique<PerceptualThemeBuild>(build_gui_material_theme(lamp));
        themes_[slot] = (*materialed_).build.theme;
    } else {
        PerceptualSeed request{};
        request.accent = seed;
        request.follows_host = follows;
        seeded_ = std::make_unique<PerceptualThemeBuild>(build_perceptual_theme(request));
        themes_[slot] = (*seeded_).build.theme;
    }
    return themes_[slot];
}

void add_theme_settings(const std::shared_ptr<Surface>& page,
                        const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<ThemeSettingsPage>(page, context));
}

} // namespace gui_forms::gallery::pages

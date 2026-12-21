#include "../../../core/collections/array.hpp"
#include "pages.hpp"
#include "gallery.hpp"

#include "theme-settings_form.hpp"

#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/group_box.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {

namespace {

// The list, command strip and workspace picker follow the same registry.
struct ThemeRow final {
    std::string id{};
    // The derivation the seed editor drives, for the seeded themes.
    std::optional<FamiliarTheme> seeded{};
};

[[nodiscard]] bool seeded_theme(const FamiliarTheme theme) noexcept {
    return theme == FamiliarTheme::gui_theme;
}

[[nodiscard]] std::vector<ThemeRow> theme_rows() {
    std::vector<ThemeRow> rows{};
    rows.reserve(built_in_themes().size());
    for (const BuiltInTheme& theme : built_in_themes()) {
        ThemeRow row{};
        row.id = std::string(theme.id);
        const FamiliarTheme* const familiar = theme.familiar.value();
        if (familiar != nullptr && seeded_theme(*familiar)) {
            row.seeded = *familiar;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

// Synchronising the two selectors is a projection, never a second
// request. A nested change restores its caller's synchronization state.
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

constexpr std::array<Color, 11> hints{{
    Color::rgba(50, 108, 180), Color::rgba(80, 96, 177), Color::rgba(133, 83, 166),
    Color::rgba(177, 69, 105), Color::rgba(183, 75, 65), Color::rgba(180, 99, 45),
    Color::rgba(171, 127, 34), Color::rgba(115, 137, 54), Color::rgba(49, 133, 84),
    Color::rgba(23, 127, 122), Color::rgba(28, 124, 157)}};
constexpr std::size_t first_hint = 2U;
constexpr std::size_t custom_hint = first_hint + hints.size();

Color theme_seed(FamiliarTheme which) noexcept {
    return which == FamiliarTheme::gui_theme ? GuiThemeSeed{}.accent : Color{};
}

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

} // namespace

// Owns the theme-settings page that demo/pages/theme-settings.form
// describes, and applies its choices to the running Gallery:
//   - a registered theme, built on first use and kept until its accent
//     or interaction treatment changes;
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
    [[nodiscard]] std::shared_ptr<const Theme> build_theme(std::size_t slot);
    // The seeded derivation the selected row shows, if any.
    [[nodiscard]] std::optional<FamiliarTheme> selected_seeded() const noexcept;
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
    void reset_accent();
    [[nodiscard]] Color seed_for(FamiliarTheme choice) const;
    void choose_theme();
    void choose_accent();
    void choose_appearance();
    void preview_appearance();
    void on_accent_list_changed(bool open);
    void show_colour_picker();
    void choose_colour(Color seed);
    void choose_scheme();
    void show_diagnostics(bool checked);
    void reflect_scheme(const PresentationSettings& settings);
    void reflect_theme(const Theme& theme);
    void offer_accent();
    void rebuild_seeded();
    std::shared_ptr<const Theme> build_seeded(std::size_t slot);
    void on_host_accent(bool follow);
    void on_system_colours(const SystemColourHints& hints);

    // The shell's page context, which owns this page (its components): an
    // observation, so no cycle. Its `compiled` GalleryContext shows a
    // theme in the Gallery window alone (show_window_theme).
    std::weak_ptr<PageContext> context_{};
    Command restore_{"gallery.theme-settings.restore.command", "Restore starting theme"};
    Value<bool> follow_host_{false};
    // Whether the seed is the host's accent (the check box binds it).
    Value<bool> host_accent_{false};
    // The command strip shares the same selection and seed as this page.
    std::shared_ptr<ComboBox> quick_theme_{};
    std::shared_ptr<ComboBox> quick_accent_{};
    std::shared_ptr<ComboBox> quick_appearance_{};
    GuiThemeMode appearance_{GuiThemeMode::depth};
    std::shared_ptr<ColorValueEditor> quick_colour_{};
    std::shared_ptr<ComboBox> quick_scheme_{};
    std::shared_ptr<CheckBox> outlines_{};
    // Declared after the Command and the Value its controls bind, so it is
    // released first.
    ThemeSettingsDocument<ThemeSettingsPage> document_{};
    bool reflecting_{};
    bool picker_requested_{};
    // Empty for the theme default or a host hint. A user colour stays
    // selected across page and theme changes until reset.
    std::optional<Color> manual_{};
    // The list's rows (theme_rows), and their built themes, null until
    // first chosen.
    std::vector<ThemeRow> rows_{theme_rows()};
    std::vector<std::shared_ptr<const Theme>> themes_{};
    // The resources' theme before the page first changed it, for Restore.
    std::shared_ptr<const Theme> original_{};
    // The selected row of rows_.
    std::optional<std::size_t> selected_{};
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
    themes_.resize(rows_.size());
    std::vector<std::string> offered{};
    for (const BuiltInTheme& row : built_in_themes()) {
        offered.emplace_back(row.title);
    }
    if ((*context).compiled && (*(*context).compiled).window != nullptr) {
        GalleryWindow& shell = *(*(*context).compiled).window;
        quick_theme_ = shell.gallery_command_theme;
        quick_accent_ = shell.gallery_command_accent;
        quick_appearance_ = shell.gallery_command_appearance;
        quick_colour_ = shell.gallery_command_colour;
        quick_scheme_ = shell.gallery_command_scheme;
        outlines_ = shell.gallery_diagnostics_outlines;
        on((*outlines_).checked_changed(), *this, &ThemeSettingsPage::show_diagnostics);
        std::vector<std::string> titles{};
        titles.reserve(rows_.size());
        for (const BuiltInTheme& theme : built_in_themes()) {
            titles.emplace_back(theme.title);
        }
        // Both selectors fit the available height of the Gallery at
        // its standard text scale. The control clips to the work area.
        (*quick_theme_).maximum_drop_down_items = titles.size();
        (*quick_accent_).maximum_drop_down_items = (*quick_accent_).items.read().size();
        (*quick_theme_).items = std::move(titles);
        (*quick_theme_).selected_index = stxlib::Optional<std::size_t>::of(0U);
        (*quick_accent_).enabled = false;
        (*quick_colour_).enabled = false;
        reflect_scheme(shell.presentation_settings());
        on((*quick_theme_).selected_index_changed(), *this, &ThemeSettingsPage::choose_theme);
        on((*quick_accent_).selected_index_changed(), *this, &ThemeSettingsPage::choose_accent);
        on((*quick_appearance_).selected_index_changed(), *this, &ThemeSettingsPage::choose_appearance);
        on((*quick_accent_).drop_down_changed(), *this, &ThemeSettingsPage::on_accent_list_changed);
        on((*quick_colour_).value_changed(), *this, &ThemeSettingsPage::choose_colour);
        on((*quick_scheme_).selected_index_changed(), *this, &ThemeSettingsPage::choose_scheme);
        on(shell.presentation_changed(), *this, &ThemeSettingsPage::reflect_scheme);
        on(shell.theme_changed(), *this, &ThemeSettingsPage::reflect_theme);
    }
    (*document_.gallery_theme_settings_themes).items = std::move(offered);
    (*document_.gallery_theme_settings_themes).select_index(0U);
    on((*document_.gallery_theme_settings_show_diagnostics).checked_changed(), *this,
       &ThemeSettingsPage::show_diagnostics);
    on((*document_.gallery_theme_settings_appearance).selected_index_changed(), *this,
       &ThemeSettingsPage::preview_appearance);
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
    seed.value = GuiThemeSeed{}.accent;
    // A fixed accent is reproducible across hosts. System tracking is opt-in.
    seed.enabled = !host_accent_.get();
    on(seed.value_changed(), *this, &ThemeSettingsPage::on_seed_changed);
    on((*document_.gallery_theme_settings_preview_reset_accent).clicked(), *this, &ThemeSettingsPage::reset_accent);
    on(host_accent_.changed(), *this, &ThemeSettingsPage::on_host_accent);
    if ((*context).compiled && (*(*context).compiled).window != nullptr) {
        Window& shell = *(*(*context).compiled).window;
        on((*shell.resources()).system_colour_hints_changed(), *this, &ThemeSettingsPage::on_system_colours);
        reflect_theme(shell.theme());
    } else {
        offer_accent();
    }
}

Color ThemeSettingsPage::seed_for(FamiliarTheme choice) const {
    const Color own = theme_seed(choice);
    Window* const target = window();
    if (host_accent_.get() && target != nullptr) {
        return (*(*target).resources()).system_colour_hints().accent.value_or(own);
    }
    return manual_.value_or(own);
}

void ThemeSettingsPage::offer_accent() {
    const std::optional<FamiliarTheme> choice = selected_seeded();
    const bool host = host_accent_.get();
    ReflectControls reflecting(reflecting_);
    const std::size_t treatment = appearance_ == GuiThemeMode::color ? 1U : 0U;
    ComboBox& appearance = *document_.gallery_theme_settings_appearance;
    appearance.enabled = choice.has_value();
    appearance.selected_index = stxlib::Optional<std::size_t>::of(treatment);
    const bool editable = choice.has_value() && appearance_ == GuiThemeMode::color;
    (*document_.gallery_theme_settings_preview_seed).enabled = editable && !host;
    (*document_.gallery_theme_settings_preview_host_accent).enabled = editable;
    (*document_.gallery_theme_settings_preview_reset_accent).enabled = editable;
    const bool global = scope() != ThemeScope::preview;
    if (quick_accent_ && global) {
        const std::size_t slot = (*quick_theme_).selected_index.read().value_or(rows_.size());
        const bool merged = slot < rows_.size() && rows_[slot].seeded.has_value();
        const bool visible = merged && appearance_ == GuiThemeMode::color;
        (*quick_accent_).visible = visible;
        (*quick_colour_).visible = visible;
        (*quick_accent_).enabled = visible;
        (*quick_colour_).enabled = visible;
        (*quick_appearance_).enabled = merged;
        (*quick_appearance_).selected_index = stxlib::Optional<std::size_t>::of(treatment);
        if (visible) {
            (*quick_colour_).value = seed_for(*rows_[slot].seeded);
        }
    }
    if (!editable) {
        (*document_.gallery_theme_settings_preview_caption).text = choice
            ? "Depth uses a fixed palette. Choose Color to change the accent."
            : "Choose GUI.Theme to try Depth and Color.";
        return;
    }
    const Color seed = seed_for(*choice);
    (*document_.gallery_theme_settings_preview_seed).value = seed;
    std::size_t preset = host ? 1U : 0U;
    if (!host && manual_) {
        const std::array<Color, 11>::const_iterator found = std::find(hints.begin(), hints.end(), seed);
        preset = first_hint + static_cast<std::size_t>(found - hints.begin());
    }
    if (quick_accent_ && global) {
        (*quick_accent_).selected_index = stxlib::Optional<std::size_t>::of(preset);
    }
    (*document_.gallery_theme_settings_preview_caption).text = "Color   ·   Input " + colour_hex(seed);
}

void ThemeSettingsPage::reflect_theme(const Theme& theme) {
    if (!quick_theme_ || reflecting_) {
        return;
    }
    std::size_t index = rows_.size();
    for (std::size_t slot = 0U; slot < rows_.size(); ++slot) {
        const bool project = theme.id() == "gallery" &&
                             theme.definition().accent_seeding.derivation == ThemeAccentDerivation::gui_theme;
        if ((project && rows_[slot].seeded) || themes_[slot].get() == &theme || rows_[slot].id == theme.id()) {
            index = slot;
            break;
        }
    }
    ReflectControls reflecting(reflecting_);
    if (index == rows_.size()) {
        // An explicitly staged compatibility theme has no menu row.
        (*quick_theme_).enabled = true;
        const BuiltInTheme* const entry = built_in_theme_named(theme.id());
        (*quick_theme_).placeholder_text = std::string(entry == nullptr ? theme.id() : (*entry).title);
        (*quick_theme_).selected_index = stxlib::Optional<std::size_t>::none();
        (*document_.gallery_theme_settings_themes).clear_selection();
        selected_.reset();
        offer_accent();
        refresh_state();
        return;
    }
    (*quick_theme_).enabled = rows_.size() > 1U;
    (*quick_theme_).selected_index = stxlib::Optional<std::size_t>::of(index);
    if (!selected_) {
        (*document_.gallery_theme_settings_themes).select_index(index);
    }
    // A manual command-line choice arrives through the window after the
    // Gallery is built. Show its input without publishing another theme.
    if (rows_[index].seeded && themes_[index].get() != &theme) {
        themes_[index].reset();
        manual_.reset();
        selected_ = index;
        appearance_ = theme.definition().accent_seeding.mode;
        const bool follows = theme.definition().accent_seeding.follows_host;
        host_accent_.set(follows);
        const stxlib::Optional<ThemeRoleColours> input = theme.application_role("accent-input", MediaFacts{});
        if (appearance_ == GuiThemeMode::color && !follows && input.present() &&
            (*input.value()).foreground != theme_seed(*rows_[index].seeded)) {
            manual_ = (*input.value()).foreground;
        }
    }
    offer_accent();
    refresh_state();
}

void ThemeSettingsPage::choose_theme() {
    if (reflecting_) {
        return;
    }
    const std::size_t slot = (*quick_theme_).selected_index.read().value_or(rows_.size());
    if (slot >= rows_.size()) {
        return;
    }
    {
        ReflectControls reflecting(reflecting_);
        (*document_.gallery_theme_settings_scope_every_window).checked = true;
        (*document_.gallery_theme_settings_themes).select_index(slot);
    }
    selected_ = slot;
    offer_accent();
    apply_theme();
}

void ThemeSettingsPage::choose_appearance() {
    if (reflecting_) {
        return;
    }
    const std::size_t slot = (*quick_theme_).selected_index.read().value_or(rows_.size());
    if (slot >= rows_.size() || !rows_[slot].seeded) {
        return;
    }
    const std::size_t value = (*quick_appearance_).selected_index.read().value_or(0U);
    if (selected_ != slot || scope() != ThemeScope::every_window) {
        choose_theme();
    }
    appearance_ = value == 1U ? GuiThemeMode::color : GuiThemeMode::depth;
    rebuild_seeded();
}

void ThemeSettingsPage::preview_appearance() {
    if (reflecting_ || !selected_seeded()) {
        return;
    }
    const ComboBox& choice = *document_.gallery_theme_settings_appearance;
    const std::size_t row = choice.selected_index.read().value_or(0U);
    appearance_ = row == 1U ? GuiThemeMode::color : GuiThemeMode::depth;
    rebuild_seeded();
}

void ThemeSettingsPage::choose_accent() {
    if (reflecting_) {
        return;
    }
    picker_requested_ = false;
    const std::size_t preset = (*quick_accent_).selected_index.read().value_or(0U);
    const std::size_t slot = (*quick_theme_).selected_index.read().value_or(rows_.size());
    if (slot >= rows_.size() || !rows_[slot].seeded) {
        return;
    }
    if (selected_ != slot || scope() != ThemeScope::every_window) {
        choose_theme();
    }
    if (preset == 0U) {
        reset_accent();
        return;
    }
    if (preset == 1U) {
        host_accent_.set(true);
        return;
    }
    if (preset == custom_hint) {
        // The list commits its selection before releasing its focus
        // scope. Wait for that release before opening a sibling overlay.
        if ((*quick_accent_).dropped_down.read()) {
            picker_requested_ = true;
        } else {
            show_colour_picker();
        }
        return;
    }
    const std::size_t index = preset - first_hint;
    if (index < hints.size()) {
        on_seed_changed(hints[index]);
    }
}

void ThemeSettingsPage::on_accent_list_changed(bool open) {
    if (open || !picker_requested_) {
        return;
    }
    picker_requested_ = false;
    show_colour_picker();
}

void ThemeSettingsPage::show_colour_picker() {
    offer_accent();
    if ((*quick_colour_).effectively_visible() && (*quick_colour_).attached_window() != nullptr) {
        static_cast<void>((*quick_colour_).open_picker());
    }
}

void ThemeSettingsPage::choose_colour(Color seed) {
    if (reflecting_) {
        return;
    }
    const std::size_t slot = (*quick_theme_).selected_index.read().value_or(rows_.size());
    if (slot >= rows_.size() || !rows_[slot].seeded) {
        return;
    }
    if (selected_ != slot || scope() != ThemeScope::every_window) {
        choose_theme();
    }
    on_seed_changed(seed);
}

void ThemeSettingsPage::choose_scheme() {
    if (reflecting_ || updating_scheme_) {
        return;
    }
    Window* const target = window();
    if (target == nullptr) {
        return;
    }
    const std::size_t selection = (*quick_scheme_).selected_index.read().value_or(0U);
    if (selection == 1U && !(*target).theme().supports(ColourScheme::dark)) {
        reflect_scheme((*target).presentation_settings());
        return;
    }
    {
        ReflectControls updating(updating_scheme_);
        if (selection == 2U) {
            (*document_.gallery_theme_settings_scheme_high_contrast).checked = true;
        } else if (selection == 1U) {
            (*document_.gallery_theme_settings_scheme_dark).checked = true;
        } else {
            (*document_.gallery_theme_settings_scheme_light).checked = true;
        }
    }
    if (follow_host_.get()) {
        follow_host_.set(false);
    } else {
        apply_scheme();
    }
}

void ThemeSettingsPage::show_diagnostics(bool checked) {
    Window* const target = window();
    if (target == nullptr || reflecting_) {
        return;
    }
    PresentationOverrides overrides{};
    if (const PresentationOverrides* const current = (*target).presentation_overrides()) {
        overrides = *current;
    }
    overrides.show_diagnostics.set(checked);
    (*target).set_presentation_overrides(overrides);
}

void ThemeSettingsPage::reflect_scheme(const PresentationSettings& settings) {
    if (!quick_scheme_) {
        return;
    }
    const bool dark = settings.colour_scheme == ColourScheme::dark;
    const std::size_t slot = settings.high_contrast ? 2U : dark ? 1U : 0U;
    ReflectControls reflecting(reflecting_);
    ReflectControls updating(updating_scheme_);
    const bool show = settings.show_diagnostics.value_or(false);
    (*outlines_).checked = show;
    (*document_.gallery_theme_settings_show_diagnostics).checked = show;
    (*quick_scheme_).selected_index = stxlib::Optional<std::size_t>::of(slot);
    if (!follow_host_.get()) {
        if (settings.high_contrast) {
            (*document_.gallery_theme_settings_scheme_high_contrast).checked = true;
        } else if (dark) {
            (*document_.gallery_theme_settings_scheme_dark).checked = true;
        } else {
            (*document_.gallery_theme_settings_scheme_light).checked = true;
        }
    }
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

// Each registry entry is built only when selected.
std::shared_ptr<const Theme> ThemeSettingsPage::build_theme(const std::size_t slot) {
    if (themes_[slot]) {
        return themes_[slot];
    }
    const ThemeRow& row = rows_[slot];
    // The seeded themes are built here from the switch and the seed (one
    // rule, build_seeded), so the preview, this window and every window
    // agree with the running theme.
    if (row.seeded) {
        return build_seeded(slot);
    }
    themes_[slot] = built_in_theme(row.id);
    return themes_[slot];
}

std::optional<FamiliarTheme> ThemeSettingsPage::selected_seeded() const noexcept {
    if (!selected_) {
        return std::nullopt;
    }
    return rows_[*selected_].seeded;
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
    const std::shared_ptr<const Theme> theme = build_theme(*selected_);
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
    if (reflecting_) {
        return;
    }
    static_cast<void>(change);
    const stxlib::Optional<std::size_t> index = (*document_.gallery_theme_settings_themes).selected_index();
    if (index.absent() || *index.value() >= rows_.size()) {
        return;
    }
    selected_ = *index.value();
    offer_accent();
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
    if (!checked || reflecting_) {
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
        const std::shared_ptr<const Theme>& theme = themes_[*selected_];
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
    {
        // Restore the resources and selection as a unit. A window
        // notification in the middle would otherwise keep the previous
        // override's swatch while the window already shows its old frame.
        ReflectControls reflecting(reflecting_);
        ReflectControls updating(updating_scheme_);
        picker_requested_ = false;
        appearance_ = GuiThemeMode::depth;
        manual_.reset();
        host_accent_.set(false);
        selected_.reset();
        for (std::size_t slot = 0U; slot < rows_.size(); ++slot) {
            if (rows_[slot].seeded) {
                themes_[slot].reset();
            }
        }
        (*document_.gallery_theme_settings_themes).clear_selection();
        (*document_.gallery_theme_settings_scheme_light).checked = true;
        (*document_.gallery_theme_settings_scope_every_window).checked = true;
        (*document_.gallery_theme_settings_preview).clear_theme_override();
        show_window_theme(*target, nullptr);
        window_override_ = false;
        if (original_) {
            (*(*target).resources()).set_theme(original_);
        }
    }
    reflect_theme((*target).theme());
    offer_accent();
    (*document_.gallery_theme_settings_scheme_dark).enabled = !follow_host_.get();
    PresentationOverrides overrides{};
    if (const PresentationOverrides* const current = (*target).presentation_overrides()) {
        overrides = *current;
    }
    overrides.colour_scheme.reset();
    overrides.high_contrast.reset();
    overrides.show_diagnostics.reset();
    (*target).set_presentation_overrides(overrides);
    refresh_state();
}

void ThemeSettingsPage::on_seed_changed(const Color seed) {
    if (reflecting_) {
        return;
    }
    {
        ReflectControls reflecting(reflecting_);
        host_accent_.set(false);
        manual_ = seed;
    }
    rebuild_seeded();
}

void ThemeSettingsPage::reset_accent() {
    {
        ReflectControls reflecting(reflecting_);
        host_accent_.set(false);
        manual_.reset();
    }
    rebuild_seeded();
}

void ThemeSettingsPage::on_host_accent(bool follow) {
    if (reflecting_) {
        return;
    }
    if (follow) {
        manual_.reset();
    }
    rebuild_seeded();
}

void ThemeSettingsPage::on_system_colours(const SystemColourHints&) {
    if (!host_accent_.get() || appearance_ != GuiThemeMode::color) {
        return;
    }
    // Project sheets stay above the stock treatment at every scope.
    rebuild_seeded();
}

void ThemeSettingsPage::rebuild_seeded() {
    for (std::size_t slot = 0U; slot < rows_.size(); ++slot) {
        if (rows_[slot].seeded) {
            themes_[slot].reset();
        }
    }
    offer_accent();
    if (selected_seeded()) {
        apply_theme();
    }
}

std::shared_ptr<const Theme> ThemeSettingsPage::build_seeded(const std::size_t slot) {
    const FamiliarTheme choice = *rows_[slot].seeded;
    const Color seed = seed_for(choice);
    const bool follow = host_accent_.get();
    const GuiThemeSeed requested{.accent = seed, .follows_host = follow, .mode = appearance_};
    Window* const target = window();
    if (target == nullptr) {
        return nullptr;
    }
    const ThemeCompileResult made = compile_gallery_theme(*(*target).resources(), requested);
    if (!made.succeeded() || !made.diagnostics().empty()) {
        const std::span<const ThemeCompileDiagnostic> found = made.diagnostics();
        report(found.empty() ? "Theme compilation failed" : found.front().detail);
        return nullptr;
    }
    themes_[slot] = made.theme();
    return themes_[slot];
}

void add_theme_settings(const std::shared_ptr<Surface>& page,
                        const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<ThemeSettingsPage>(page, context));
}

} // namespace gui_forms::gallery::pages

#include "gallery.hpp"

#include "gallery_assets.hpp"
#include "gui_forms/theme/stock_anatomies/stock_anatomies.hpp"
#include "gallery/program_pages.hpp"
#include "gallery_controls.hpp"
#include "gallery_pages.hpp"
#include "gallery_theme_package.hpp"

#include "gui_forms/controls/button.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms::gallery {
namespace {

// A Gallery theme compile that refused or found anything is a defect of the
// build: std::logic_error, naming the first finding.
void require_clean_gallery_theme(bool succeeded, std::span<const ThemeCompileDiagnostic> findings) {
    if (succeeded && findings.empty()) {
        return;
    }
    std::string finding = "the Gallery theme package was not compiled cleanly";
    if (!findings.empty()) {
        const ThemeCompileDiagnostic& first = findings.front();
        finding += ": " + first.code + " " + first.name + " in " + first.file;
    }
    throw std::logic_error(finding);
}

}  // namespace

std::optional<ThemeBase> gallery_theme_base(std::string_view id) noexcept
{
    if (id.empty() || id == "gui-theme") {
        return default_theme_base;
    }
    if (id == "gui-forms" || id == "gui-prototype") {
        return ThemeBase::gui_forms;
    }
    if (id == "windows-professional") {
        return ThemeBase::windows_professional;
    }
    return std::nullopt;
}

ThemeCompileResult compile_gallery_theme(ApplicationResources& resources, const GuiThemeSeed& seed) {
    ThemeCompileOptions options{};
    options.controls = stock_control_anatomies();
    options.effects = &built_in_effect_registry();
    options.accent_seeding.derivation = ThemeAccentDerivation::gui_theme;
    options.accent_seeding.mode = seed.mode;
    const bool color = seed.mode == GuiThemeMode::color;
    options.accent_seeding.follows_host = color && seed.follows_host;
    options.system_colours.accent.set(color ? seed.accent : GuiThemeSeed{}.accent);
    const ThemeLibrary library{};
    ThemeCompileResult built = resources.compile_theme_package(gallery_theme_package(), library, options);
    return built;
}

std::unique_ptr<Application> create_gallery_application(ThemeBase base)
{
    // The stock controls' effects, for the user theme the Gallery may be
    // started with (--theme), settled at its first window.
    install_built_in_effect_registry();
    ApplicationConfig config{};
    config.theme.packages.push_back(gallery_theme_package());
    config.theme.base = base;
    config.theme.effects = &built_in_effect_registry();
    ApplicationCreateResult created = Application::create(std::move(config));
    if (created.error == ApplicationCreateError::already_exists) {
        throw std::logic_error("the Gallery application: another application is current");
    }
    require_clean_gallery_theme(static_cast<bool>(created), created.findings);
    std::unique_ptr<Application> application = std::move(created.application);
    return application;
}

std::string_view gallery_program_name(const GalleryProgram program) noexcept
{
    return program.pages().name;
}

std::unique_ptr<Window> make_gallery(const GalleryProgram program)
{
    // The Gallery's context first: it holds the model the window's form
    // binds and the program's part of the Gallery. The shell's page context,
    // in the window's root Tag, owns it.
    std::shared_ptr<GalleryContext> context = std::make_shared<GalleryContext>(program.pages());
    // The window is the form (demo/gallery.form): made from its generated
    // class, it joins the current application and takes the theme the
    // program set there. With no application it inherits the same default.
    std::unique_ptr<GalleryWindow> window = std::make_unique<GalleryWindow>((*context).model);
    if ((*window).application() == nullptr) {
        const std::shared_ptr<ApplicationResources> resources = (*window).resources();
        const ThemeCompileResult built = compile_gallery_theme(*resources, GuiThemeSeed{});
        require_clean_gallery_theme(built.succeeded(), built.diagnostics());
        (*resources).set_theme(built.theme());
    }
    (*context).attach(*window);
    GalleryContext& gallery = *context;
    build_gallery_shell(*window, std::move(context));
    gallery.synchronize("gallery.initial");
    const ImageLoadResult status_badge =
        (*window).load_png(std::as_bytes(std::span{assets::validated_status_png}));
    if (!status_badge) {
        throw std::logic_error("compiled Gallery PNG failed core validation");
    }
    (*(*window).gallery_command_status_badge).image = status_badge.image;
    (*window).perform_layout();
    start_gallery_program(*window);
    (*window).perform_layout();
    std::unique_ptr<Window> made = std::move(window);
    return made;
}

}  // namespace gui_forms::gallery

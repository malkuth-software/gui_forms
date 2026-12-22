#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/application/user_themes/user_themes.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"
#include "gui_forms/window.hpp"

#include "../../control/control/inline_restyle.hpp"
#include "../page_files/content_arrival.hpp"
#include "../../control/reclaim/control_reclaimer.hpp"
#include "../../engine/theme_compiler/control_inline_style.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../surface_root/access/surface_resource_access.hpp"
#include "../../failure/fail_fast.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/resources/image_atlas/image_atlas.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "gui_forms/detail/storage_growth.hpp"

#include <stxlib/optional.hpp>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <stxlib/threads.hpp>

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace detail {

// The resources' lifetime cell: names the resources until their destructor
// clears it, so a call-out into a window (whose handler may destroy the
// last window holding the resources) can tell afterwards whether the
// resources survived (call_out.hpp's rule: nothing of the caller is read
// after a call-out that destroyed it).
struct ResourcesLifetime final {
    ApplicationResources* resources{};
};

// One reclamation turn, posted on a root of the resources
// (ApplicationResources::schedule_reclaim_turn). It holds the lifetime cell,
// never the resources: resources that ended before the turn ran leave it
// nothing to do.
struct ReclaimTurn final {
    std::shared_ptr<ResourcesLifetime> lifetime;

    void operator()() const {
        ApplicationResources* const resources = (*lifetime).resources;
        if (resources == nullptr) {
            return;
        }
        (*resources).run_reclaim_turn();
    }
};

} // namespace detail

namespace {
// `theme`'s high-contrast records in `palette`, made in force
// (Theme::host_high_contrast); for call_failing_fast.
const HostHighContrast* host_records_in(const Theme& theme, const HighContrastPalette& palette) {
    const HostHighContrast* const records = theme.host_high_contrast(palette, true);
    return records;
}

// The records already in force in `palette`, made by none (another
// thread's read); for call_failing_fast. Without making, the lookup
// allocates nothing.
const HostHighContrast* host_records_in_force(const Theme& theme, const HighContrastPalette& palette) {
    const HostHighContrast* const records = theme.host_high_contrast(palette, false);
    return records;
}

// Whether `window` is in `windows`.
bool listed(const std::vector<SurfaceRoot*>& windows, const SurfaceRoot* window) noexcept {
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        if (windows[index] == window) {
            return true;
        }
    }
    return false;
}
} // namespace

ApplicationResources::ApplicationResources(ImageRegistryLimits limits)
    : ui_thread_(stxlib::current_thread()),
      images_(limits),
      theme_(default_theme()),
      program_theme_(theme_),
      lifetime_(detail::make_library_shared<detail::ResourcesLifetime>()) {
    (*lifetime_).resources = this;
    // The stock icon set is loaded here, at a point every program reaches
    // before it shows anything, never on a lookup. A pack that does not load
    // is a broken build, and this constructor is no exception edge
    // (STXC-EXC): the refusal is kept for the program to read, and the
    // lookups answer with no vectors, which their callers handle.
    const StockIconLoad load = load_stock_icons();
    if (!load.loaded) {
        stock_icons_refusal_ = load.refusal;
    }
    detail::register_content_arrival(*this);
}

ApplicationResources::~ApplicationResources() {
    // Released trees still waiting go now, while every member they might
    // reach exists. Inside a running turn this does nothing: the turn holds
    // the reclaimer, which finishes when the turn lets it go.
    if (reclaimer_) {
        (*reclaimer_).release_all();
    }
    detail::unregister_content_arrival(*this);
    // A call-out walking the windows reads this before anything of the
    // resources (show_theme_in_windows).
    (*lifetime_).resources = nullptr;
}

void ApplicationResources::relayout_for_arrived_content() {
    require_access("arrived content");
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        detail::SurfaceResourceAccess::relayout_for_resource_content(*windows_[index]);
    }
}

void ApplicationResources::require_access(const std::string_view operation) const {
    if (check_access()) {
        return;
    }
    std::string message = "GUI.Forms application resources: ";
    message += operation;
    message += " off the UI thread";
    throw std::logic_error(message);
}

bool ApplicationResources::painting() const noexcept {
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (detail::SurfaceResourceAccess::painting(*windows_[index])) {
            return true;
        }
    }
    return false;
}

void ApplicationResources::register_image_atlas(const std::shared_ptr<detail::ImageAtlasLink>& link) {
    require_access("image atlas registration");
    // Expired links are reused before the list grows.
    for (std::size_t index = 0U; index < atlases_.size(); ++index) {
        if (atlases_[index].expired()) {
            atlases_[index] = link;
            return;
        }
    }
    atlases_.push_back(link);
}

void ApplicationResources::apply_deferred_image_fills() noexcept {
    if (atlases_.empty() || painting()) {
        return;
    }
    for (std::size_t index = 0U; index < atlases_.size(); ++index) {
        const std::shared_ptr<detail::ImageAtlasLink> link = atlases_[index].lock();
        if (!link || (*link).atlas == nullptr) {
            continue;
        }
        (*(*link).atlas).apply_pending_fills();
    }
}

void ApplicationResources::attach(SurfaceRoot& window) {
    require_access("window attach");
    windows_.push_back(&window);
}

void ApplicationResources::detach(SurfaceRoot& window) noexcept {
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index] != &window) {
            continue;
        }
        windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(index));
        break;
    }
    // The leaving root's dispatcher cancelled the turn posted on it.
    if (reclaim_turn_root_ == &window) {
        schedule_reclaim_turn(&window);
    }
}

bool ApplicationResources::reclaim_tree(std::shared_ptr<Control>& root, const SurfaceRoot& leaving) noexcept {
    if (!root || !check_access()) {
        return false;
    }
    bool carried = false;
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index] != &leaving) {
            carried = true;
            break;
        }
    }
    if (!carried) {
        return false;
    }
    if (!reclaimer_) {
        try {
            reclaimer_ = detail::make_library_shared<detail::ControlReclaimer>();
        } catch (const std::bad_alloc&) {
            return false;
        }
    }
    if (!(*reclaimer_).adopt(root)) {
        return false;
    }
    schedule_reclaim_turn(&leaving);
    return true;
}

void ApplicationResources::run_reclaim_turn() noexcept {
    reclaim_turn_root_ = nullptr;
    if (!reclaimer_) {
        return;
    }
    // Both held through the turn: a destructor the turn runs may end these
    // resources (the last window's owner going), and the reclaimer then
    // finishes when this frame lets it go.
    const std::shared_ptr<detail::ControlReclaimer> reclaimer = reclaimer_;
    const std::shared_ptr<detail::ResourcesLifetime> lifetime = lifetime_;
    static_cast<void>((*reclaimer).run_turn(detail::reclaim_turn_controls, detail::reclaim_turn_budget));
    if ((*lifetime).resources == nullptr) {
        return;
    }
    schedule_reclaim_turn(nullptr);
}

void ApplicationResources::schedule_reclaim_turn(const SurfaceRoot* leaving) noexcept {
    if (!reclaimer_ || !(*reclaimer_).pending()) {
        reclaim_turn_root_ = nullptr;
        return;
    }
    if (reclaim_turn_root_ != nullptr && reclaim_turn_root_ != leaving) {
        return;
    }
    reclaim_turn_root_ = nullptr;
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        SurfaceRoot* const carrier = windows_[index];
        if (carrier == leaving) {
            continue;
        }
        // A refused post (the root's dispatcher closed, or no memory for
        // the work) tries the next root.
        try {
            std::function<void()> turn = detail::ReclaimTurn{lifetime_};
            const DispatchOperation posted = (*carrier).begin_invoke(std::move(turn));
            if (posted.pending()) {
                reclaim_turn_root_ = carrier;
                return;
            }
        } catch (const std::exception&) {
            continue;
        }
    }
    // No root carries a turn: what is left goes in this one.
    (*reclaimer_).release_all();
}

void ApplicationResources::set_theme(std::shared_ptr<const Theme> theme) {
    if (!install_theme(std::move(theme))) {
        return;
    }
    // A theme that follows the host's accent takes it at once when the host
    // has already reported one; then the windows are told, last.
    static_cast<void>(install_host_accent_theme());
    static_cast<void>(show_theme_in_windows());
}

bool ApplicationResources::install_theme(std::shared_ptr<const Theme> theme) {
    require_access("theme mutation");
    if (!theme) {
        throw std::invalid_argument("application theme may not be null");
    }
    if ((*theme).definition().rule_set != ThemeRuleSet::program) {
        throw std::invalid_argument("a user theme is not an application theme");
    }
    // A user theme replacing the program's stays in force.
    if (user_theme_ != nullptr && user_theme_policy_ == UserThemePolicy::replaces_program_sheet) {
        program_theme_ = std::move(theme);
        return false;
    }
    if (theme_ == theme) {
        return false;
    }
    std::vector<detail::InlineRestyle> restyles{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    for (SurfaceRoot* const window : windows_) {
        if (!detail::SurfaceResourceAccess::collect_inline_restyles(*window, *theme, restyles, diagnostics)) {
            throw std::invalid_argument(detail::inline_restyle_refusal("application theme", diagnostics));
        }
    }
    detail::SurfaceResourceAccess::commit_inline_restyles(restyles);
    theme_ = std::move(theme);
    program_theme_ = theme_;
    return true;
}

bool ApplicationResources::show_theme_in_windows() {
    // A window's theme_changed handler may create or destroy windows (walk
    // a copy of the list and skip windows that left it meanwhile), and may
    // destroy the last window holding these resources: the lifetime cell is
    // read after every call-out, before anything of this object.
    const std::shared_ptr<const detail::ResourcesLifetime> lifetime = lifetime_;
    const std::vector<SurfaceRoot*> windows = windows_;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        if ((*lifetime).resources == nullptr) {
            return false;
        }
        // The theme in force now: a handler may have set a newer one, which
        // its nested walk already showed.
        if (listed(windows_, windows[index])) {
            detail::SurfaceResourceAccess::apply_theme(*windows[index], theme_);
        }
    }
    const bool survived = (*lifetime).resources != nullptr;
    return survived;
}

void ApplicationResources::set_automatic_colour_scheme(bool automatic) {
    require_access("automatic color scheme");
    if (automatic_colour_scheme_ == automatic) {
        return;
    }
    automatic_colour_scheme_ = automatic;
    // A handler of a window's change may create or destroy windows, and the
    // last window holding these resources (show_theme_in_windows).
    const std::shared_ptr<const detail::ResourcesLifetime> lifetime = lifetime_;
    const std::vector<SurfaceRoot*> windows = windows_;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        if ((*lifetime).resources == nullptr) {
            return;
        }
        if (listed(windows_, windows[index])) {
            detail::SurfaceResourceAccess::follow_host_colour_scheme(*windows[index], automatic);
        }
    }
}

// Each window reports the hints at each compositor report; only a change
// is raised, after the hints are stored, so a handler reads the new ones.
void ApplicationResources::note_system_colour_hints(const SystemColourHints& hints) {
    if (system_colour_hints_ == hints) {
        return;
    }
    const bool palette_changed = !(system_colour_hints_.high_contrast == hints.high_contrast);
    system_colour_hints_ = hints;
    const SystemColourHints current = system_colour_hints_;
    if (palette_changed) {
        // Every window draws in the new palette (or GUI.Forms' own when the
        // host left high contrast). No handler runs here, and no record is
        // freed: each theme owns its records. The change is recorded here;
        // each window applies it at its settle (its theme's records in the
        // new palette made in force first, then every part resolved again),
        // and the parts' contexts take the records as they ask for them.
        for (SurfaceRoot* const window : windows_) {
            detail::SurfaceResourceAccess::show_host_high_contrast(*window);
        }
    }
    if (install_host_accent_theme() && !show_theme_in_windows()) {
        return;
    }
    gui_forms::detail::call_out_last(system_colour_hints_changed_, current);
}

const HostHighContrast* ApplicationResources::host_high_contrast(const Theme& theme) const noexcept {
    const HighContrastPalette* const palette = system_colour_hints_.high_contrast.value();
    const bool ui_thread = check_access();
    if (palette == nullptr) {
        // The host left its palette: the theme's records leave force, so a
        // context still carrying one resolves in GUI.Forms' own.
        if (ui_thread) {
            theme.leave_host_high_contrast();
        }
        return nullptr;
    }
    // Another thread gets only the records in force in this palette.
    if (!ui_thread) {
        const HostHighContrast* const in_force = gui_forms::detail::call_failing_fast(
            "resources.host_high_contrast", &host_records_in_force, theme, *palette);
        return in_force;
    }
    // Made the first time this palette is asked for, then held by the
    // theme; allocation failure ends the process.
    const HostHighContrast* const records = gui_forms::detail::call_failing_fast(
        "resources.host_high_contrast", &host_records_in, theme, *palette);
    return records;
}

// Follow the host only for a theme that opted in. Its derivation maps
// the hint to a palette when the hint changes. A manual choice or an
// absent host hint leaves the program's colours in force.
bool ApplicationResources::install_host_accent_theme() {
    if (!program_theme_ || system_colour_hints_.accent.absent()) {
        return false;
    }
    const ThemeAccentSeeding seeding = (*program_theme_).definition().accent_seeding;
    if (!seeding.follows_host || seeding.derivation == ThemeAccentDerivation::none) {
        return false;
    }
    std::shared_ptr<const Theme> rebuilt{};
    if (seeding.derivation == ThemeAccentDerivation::candy) {
        rebuilt = build_candy_theme(host_accent_candy(system_colour_hints_, seeding.tint_strength)).build.theme;
    } else if (seeding.derivation == ThemeAccentDerivation::gui_theme) {
        // Only a bare stock package can be rebuilt from the hint alone.
        // A project on this base owns its additional sheets and applies
        // them again on system_colour_hints_changed.
        if ((*program_theme_).id() != familiar_theme_id(FamiliarTheme::gui_theme)) {
            return false;
        }
        const GuiThemeSeed seed{.accent = *system_colour_hints_.accent.value(), .mode = seeding.mode};
        rebuilt = build_gui_theme(seed).build.theme;
    } else {
        rebuilt = build_perceptual_theme(host_accent_seed(system_colour_hints_)).build.theme;
    }
    if (!rebuilt) {
        return false;
    }
    // A rebuilt theme the windows refuse (an inline style that does not
    // compile against it) leaves the theme in force.
    try {
        const bool installed = install_theme(std::move(rebuilt));
        return installed;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

bool ApplicationResources::theme_variant_missing_reported(std::string_view theme_id,
                                                          ColourScheme scheme) const noexcept {
    for (const VariantReport& report : variant_reports_) {
        if (report.theme_id == theme_id && report.scheme == scheme) {
            return true;
        }
    }
    return false;
}

void ApplicationResources::note_theme_variant_missing(const Theme& theme, ColourScheme scheme) {
    if (theme_variant_missing_reported(theme.id(), scheme)) {
        return;
    }
    variant_reports_.push_back(VariantReport{.theme_id = std::string(theme.id()), .scheme = scheme});
    theme_language::ThemeDiagnostic warning{};
    warning.code = theme_language::DiagnosticCode::theme_variant_missing;
    warning.file = "theme:" + std::string(theme.id());
    // The fallback is the default theme (SurfaceRoot::scheme_theme).
    warning.detail = std::string(colour_scheme_name(scheme)) + "; shown in " + std::string((*default_theme()).id()) +
                     " " + std::string(colour_scheme_name(scheme));
    theme_language::ThemeDiagnosticList list{};
    list.add(std::move(warning));
    theme_language::write_theme_diagnostics(list, stderr);
}

void ApplicationResources::set_user_theme_policy(UserThemePolicy policy) {
    require_access("user theme policy");
    if (!windows_.empty()) {
        throw std::logic_error("the user theme policy is chosen before the first window");
    }
    // A theme selected under another policy was compiled for that one.
    if (policy != user_theme_policy_) {
        user_theme_.reset();
        theme_ = program_theme_;
    }
    user_theme_policy_ = policy;
}

void ApplicationResources::set_user_theme(std::shared_ptr<const Theme> theme) {
    require_access("user theme selection");
    if (!windows_.empty()) {
        throw std::logic_error("a user theme is chosen before the first window");
    }
    if (user_theme_policy_ == UserThemePolicy::refused) {
        throw std::logic_error("this program refuses user themes");
    }
    const bool replaces = user_theme_policy_ == UserThemePolicy::replaces_program_sheet;
    if (theme != nullptr) {
        const ThemeRuleSet wanted = replaces ? ThemeRuleSet::program : ThemeRuleSet::user;
        if ((*theme).definition().rule_set != wanted) {
            throw std::invalid_argument(replaces ? "a replacing user theme is compiled as a program theme"
                                                 : "a layered user theme is compiled as a user theme");
        }
    }
    user_theme_ = std::move(theme);
    theme_ = replaces && user_theme_ != nullptr ? user_theme_ : program_theme_;
}

void ApplicationResources::hold_theme_request(std::unique_ptr<DeferredThemeRequest> request) {
    require_access("theme request");
    if (!windows_.empty()) {
        throw std::logic_error("a theme request is held before the first window");
    }
    held_theme_request_ = std::move(request);
}

void ApplicationResources::settle_theme_request() {
    require_access("theme request");
    if (held_theme_request_ == nullptr || !windows_.empty()) {
        return;
    }
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build (cmake/HighIntegrity.cmake) applies no theme
    // request, so the first window never reaches the user-theme loader
    // (apply_theme_request): a held request is released unread.
    held_theme_request_.reset();
#else
    // Released first: a request that throws is not settled twice.
    const std::unique_ptr<DeferredThemeRequest> held = std::move(held_theme_request_);
    ThemeRequestReport report = apply_theme_request(*this, (*held).request, (*held).context);
    theme_request_report_ = std::make_unique<ThemeRequestReport>(std::move(report));
#endif
}

bool icon_identifier_valid(std::string_view identifier) noexcept {
    constexpr std::size_t maximum_icon_identifier_bytes = 128U;
    if (identifier.empty() || identifier.size() > maximum_icon_identifier_bytes) {
        return false;
    }
    bool segment_start = true;
    for (const char character : identifier) {
        const bool lower = character >= 'a' && character <= 'z';
        const bool digit = character >= '0' && character <= '9';
        if (character == '.') {
            if (segment_start) {
                return false;
            }
            segment_start = true;
            continue;
        }
        if (character == '-' && segment_start) {
            return false;
        }
        if (!lower && !digit && character != '-') {
            return false;
        }
        segment_start = false;
    }
    const bool ended = !segment_start;
    return ended;
}

void ApplicationResources::register_icon(std::string_view identifier, ImageId image, IconOverride policy) {
    require_access("icon registration");
    if (!icon_identifier_valid(identifier)) {
        throw std::invalid_argument("not an icon identifier");
    }
    for (const IconDeclaration& declared : icons_) {
        if (declared.identifier == identifier) {
            throw std::invalid_argument("the icon is already registered");
        }
    }
    if (images_.find(image).absent()) {
        throw std::invalid_argument("the icon's image is not one of these resources'");
    }
    // Both reserved first, so that neither push_back can throw between
    // them.
    detail::reserve_one_more(icons_);
    detail::reserve_one_more(icon_images_);
    icons_.push_back(IconDeclaration{.identifier = std::string(identifier), .policy = policy});
    icon_images_.push_back(image);
}

stxlib::Optional<ImageId> ApplicationResources::icon(std::string_view identifier) const noexcept {
    for (std::size_t index = 0U; index < icons_.size(); ++index) {
        if (icons_[index].identifier != identifier) {
            continue;
        }
        if (icons_[index].policy == IconOverride::overridable && user_theme_ != nullptr) {
            const stxlib::Optional<ImageId> replaced = (*user_theme_).icon_override(identifier);
            if (replaced.present()) {
                return replaced;
            }
        }
        return stxlib::Optional<ImageId>::of(icon_images_[index]);
    }
    return stxlib::Optional<ImageId>::none();
}

stxlib::Optional<ImageId> ApplicationResources::program_icon(std::string_view identifier) const noexcept {
    for (std::size_t index = 0U; index < icons_.size(); ++index) {
        if (icons_[index].identifier == identifier) {
            return stxlib::Optional<ImageId>::of(icon_images_[index]);
        }
    }
    return stxlib::Optional<ImageId>::none();
}

ThemeCompileResult ApplicationResources::compile_user_theme(const UserThemeFiles& files, const ThemeLibrary& program,
                                                           const ThemeCompileOptions& options,
                                                           UserThemeHeader* header) {
    require_access("user theme compilation");
    if (user_theme_policy_ == UserThemePolicy::refused) {
        throw std::logic_error("this program refuses user themes");
    }
    const ThemeRuleSet set =
        user_theme_policy_ == UserThemePolicy::replaces_program_sheet ? ThemeRuleSet::program : ThemeRuleSet::user;
    ThemeCompileOptions with_icons = options;
    with_icons.icons = icons_;
    if (with_icons.system_colours == SystemColourHints{}) {
        with_icons.system_colours = system_colour_hints_;
    }
    ThemeCompileResult result = gui_forms::compile_user_theme(files, program, images_, with_icons, set, header);
    return result;
}

ThemeCompileResult ApplicationResources::compile_theme_package(const ThemePackage& package, const ThemeLibrary& library,
                                                              const ThemeCompileOptions& options) {
    require_access("theme package compilation");
    if (options.system_colours == SystemColourHints{} && system_colour_hints_ != SystemColourHints{}) {
        ThemeCompileOptions hinted = options;
        hinted.system_colours = system_colour_hints_;
        ThemeCompileResult result = gui_forms::compile_theme_package(package, library, images_, hinted);
        return result;
    }
    ThemeCompileResult result = gui_forms::compile_theme_package(package, library, images_, options);
    return result;
}

ThemeCompileResult ApplicationResources::compile_theme_packages(std::span<const ThemePackage> packages,
                                                               const ThemeLibrary& library,
                                                               const ThemeCompileOptions& options) {
    require_access("theme package compilation");
    if (options.system_colours == SystemColourHints{} && system_colour_hints_ != SystemColourHints{}) {
        ThemeCompileOptions hinted = options;
        hinted.system_colours = system_colour_hints_;
        ThemeCompileResult result = gui_forms::compile_theme_packages(packages, library, images_, hinted);
        return result;
    }
    ThemeCompileResult result = gui_forms::compile_theme_packages(packages, library, images_, options);
    return result;
}

const CompiledThemeRules* ApplicationResources::user_theme_rules() const noexcept {
    if (user_theme_ == nullptr || user_theme_policy_ != UserThemePolicy::layered) {
        return nullptr;
    }
    return &(*user_theme_).engine().rules();
}

ImageLoadResult ApplicationResources::load_png(std::span<const std::byte> encoded) {
    require_access("PNG resource load");
    ImageLoadResult result = images_.load_png(encoded);
    return result;
}

ImageLoadResult ApplicationResources::load_bgra32_premultiplied(
    std::uint32_t width, std::uint32_t height, std::uint64_t row_bytes,
    std::span<const std::byte> pixels) {
    require_access("BGRA resource load");
    ImageLoadResult result = images_.load_bgra32_premultiplied(width, height, row_bytes, pixels);
    return result;
}

ImageLoadResult ApplicationResources::replace_png(ImageId image, std::span<const std::byte> encoded) {
    require_access("PNG resource replacement");
    ImageLoadResult result = images_.replace_png(image, encoded);
    if (result) {
        for (std::size_t index = 0U; index < windows_.size(); ++index) {
            detail::SurfaceResourceAccess::repaint_for_image_replacement(*windows_[index], image);
        }
    }
    return result;
}

void ApplicationResources::set_light_plane_directory(std::filesystem::path directory) {
    require_access("light-plane directory");
    // An empty directory still reads the shipped bakes.
    light_planes_ = std::make_unique<engine_light::LightPlaneCache>(std::move(directory));
    // Any window may show a part composited from the old directory's bakes,
    // and a bake's presence changes the part's aspect: every sharing window
    // lays out and repaints (cp31 follow-up; a repaint alone left the
    // published part geometry stale until the next layout).
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        detail::SurfaceResourceAccess::relayout_for_resource_content(*windows_[index]);
    }
}

namespace {

// Locale generations are drawn from one process-wide count, so a control's
// cache keyed by a generation never mistakes one resources' locale for
// another's (0 is the portable default's, outside any resources).
std::uint64_t next_locale_generation() noexcept {
    static std::atomic<std::uint64_t> generations{0U};
    const std::uint64_t generation = generations.fetch_add(1U, std::memory_order_relaxed) + 1U;
    return generation;
}

} // namespace

void ApplicationResources::set_locale(HostLocale locale) {
    require_access("locale");
    if (!valid_host_locale(locale)) {
        throw std::invalid_argument("ApplicationResources::set_locale: invalid locale");
    }
    locale_set_by_program_ = true;
    follow_host_locale_ = false;
    adopt_locale(std::move(locale));
}

// The first host report seeds both the host's record and, unless the
// program chose its own, the locale; it is not a change, so nothing is
// raised.
void ApplicationResources::seed_host_locale(const HostLocale& locale) {
    require_access("host locale");
    if (host_locale_seeded_ || !valid_host_locale(locale)) {
        return;
    }
    host_locale_seeded_ = true;
    host_locale_ = locale;
    if (!locale_set_by_program_) {
        adopt_locale(locale);
    }
}

void ApplicationResources::note_host_locale(const HostLocale& locale) {
    require_access("host locale change");
    if (!valid_host_locale(locale)) {
        return;
    }
    if (!host_locale_seeded_) {
        seed_host_locale(locale);
        return;
    }
    if (host_locale_ == locale) {
        return;
    }
    host_locale_ = locale;
    // Laid out once for the change (adopt_locale), not per window reporting.
    if (follow_host_locale_) {
        adopt_locale(locale);
    }
    const HostLocale current = host_locale_;
    gui_forms::detail::call_out_last(host_locale_changed_, current);
}

void ApplicationResources::follow_host_locale(bool follow) {
    require_access("host locale following");
    follow_host_locale_ = follow;
    if (!follow || !host_locale_seeded_) {
        return;
    }
    locale_set_by_program_ = false;
    adopt_locale(host_locale_);
}

void ApplicationResources::adopt_locale(HostLocale locale) {
    if (locale == locale_) {
        return;
    }
    locale_ = std::move(locale);
    locale_generation_ = next_locale_generation();
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        detail::SurfaceResourceAccess::relayout_for_resource_content(*windows_[index]);
    }
}

std::shared_ptr<const engine_light::LightPlanes> ApplicationResources::lend_light_planes(std::string_view name) {
    require_access("light-plane read");
    // The shipped bakes are read on first use, with no directory set.
    if (!light_planes_) {
        light_planes_ = std::make_unique<engine_light::LightPlaneCache>(std::filesystem::path{});
    }
    std::shared_ptr<const engine_light::LightPlanes> lent = (*light_planes_).lend(name);
    return lent;
}

bool ApplicationResources::remove_image(ImageId image) {
    require_access("PNG resource removal");
    if (!images_.remove(image)) {
        return false;
    }
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        detail::SurfaceResourceAccess::repaint_for_image_removal(*windows_[index], image);
    }
    return true;
}

} // namespace gui_forms

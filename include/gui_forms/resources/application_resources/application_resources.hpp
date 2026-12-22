#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/event/event/event.hpp"
#include "gui_forms/host/types/host_locale/host_locale.hpp"
#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/presentation/colour_scheme.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <stxlib/threads.hpp>
#include <vector>

namespace gui_forms {

class CompiledThemeRules;
class Theme;
struct HostHighContrast;
class ThemeCompileResult;
class ThemeLibrary;
class Window;
class SurfaceRoot;
class SubSurface;
class Control;
namespace detail {
class SurfaceFrameAccess;
// The resources' lifetime cell (application_resources.cpp).
struct ResourcesLifetime;
// Released windows' trees, destroyed over later turns
// (src/core/control/reclaim/control_reclaimer.hpp), and the posted work that
// runs one turn (application_resources.cpp).
class ControlReclaimer;
struct ReclaimTurn;
}
struct DeferredThemeRequest;
struct ThemeCompileOptions;
struct ThemePackage;
struct ThemeRequestReport;
struct UserThemeFiles;
struct UserThemeHeader;
namespace detail { struct ImageAtlasLink; }

// How a program admits user themes (T3 user themes, notes:planning/stages/
// T3-theme-language/USER_THEMES.md section 4.3).
enum class UserThemePolicy : std::uint8_t {
    // The program's theme is authoritative: a user theme's ordinary
    // declarations stand only where the program's declare nothing, and its
    // `!important` ones over the program's ordinary declarations, never
    // over the program's `!important` ones.
    layered,
    // A selected user theme takes the program theme's place whole; the
    // program's inline styles keep their order over it.
    replaces_program_sheet,
    // No user themes.
    refused,
};

// Whether a user theme may replace a program icon (T3 user themes,
// USER_THEMES.md section 6): `fixed` is the icon's counterpart of
// `!important`, for such as a security indicator or the icon of the
// settings entry leading back to the built-in theme.
enum class IconOverride : std::uint8_t { overridable, fixed };

// One program icon a user theme may name, by its identifier.
struct GUI_FORMS_API IconDeclaration final {
    std::string identifier{};
    IconOverride policy{IconOverride::overridable};
};

// Whether `identifier` is an icon identifier: segments of ASCII lowercase
// letters, digits and dashes, each beginning with a letter or digit,
// joined by `.` (as the locale keys), at most 128 bytes in all; for
// example `toolbar.save` or `check-mark`.
[[nodiscard]] GUI_FORMS_API bool icon_identifier_valid(std::string_view identifier) noexcept;

namespace engine_light {
class LightPlaneCache;
struct LightPlanes;
} // namespace engine_light

// The image registry and the theme of an application,
// shared by every Window constructed with it. In those windows an ImageId
// names the same image, an ImageList belongs to all of them and a theme set
// on one is the theme of all, so a control subtree moved from one window to
// another keeps its images and its look. A Window constructed without one
// makes its own, so a single-window program behaves as before.
//
// Ownership: shared by the windows (and by anyone else holding it); the
// registry and its images live until the last holder releases it. Each
// Window registers itself while it lives and the list only observes them.
// Every member runs on the thread that constructed the object, which must be
// the windows' UI thread.
class GUI_FORMS_API ApplicationResources final {
public:
    // Loads the stock icon set (load_stock_icons) first, where no earlier
    // resources have. A pack that does not load (a broken build) is no
    // exception: the refusal is kept (stock_icons_refusal) and every stock
    // icon lookup answers with the result its callers already handle, no
    // vectors (stock_icon_vectors gives null: a theme's replacement still
    // draws, a stock icon without one draws nothing).
    explicit ApplicationResources(ImageRegistryLimits limits = {});
    // Why the stock icon set did not load (static text), or empty when it
    // did.
    [[nodiscard]] std::string_view stock_icons_refusal() const& noexcept { return stock_icons_refusal_; }
    std::string_view stock_icons_refusal() const&& = delete;
    ~ApplicationResources();
    ApplicationResources(const ApplicationResources&) = delete;
    ApplicationResources& operator=(const ApplicationResources&) = delete;

    [[nodiscard]] bool check_access() const noexcept {
        const bool same = stxlib::current_thread() == ui_thread_;
        return same;
    }
    [[nodiscard]] const ImageRegistry& images() const noexcept { return images_; }
    [[nodiscard]] const Theme& theme() const noexcept { return *theme_; }
    [[nodiscard]] std::shared_ptr<const Theme> theme_ptr() const noexcept { return theme_; }
    // Replaces the theme of every window sharing these resources; each
    // remeasures and repaints, and publishes its theme_changed. The same as
    // Window::set_theme on any of them. Null is invalid_argument, and so is
    // a theme against which an inline style defining custom properties, of
    // a control taking the windows' theme, does not compile: each such
    // style is compiled against the new theme first, and nothing changes
    // where one fails (P12b).
    // A user theme (Theme with ThemeRuleSet::user) is invalid_argument.
    // While a user theme replaces the program's
    // (UserThemePolicy::replaces_program_sheet), the program's theme is
    // kept (program_theme) and the windows keep the user theme.
    void set_theme(std::shared_ptr<const Theme> theme);
    // Content arrived after the windows were shown (a page file such as a
    // fallback face fetched on demand, page_files.hpp): every window sharing
    // these resources is measured, arranged and painted again at its next
    // settle, so text that drew a missing face is shaped again. GUI.Forms
    // calls it when the host announces an arrival.
    void relayout_for_arrived_content();
    // The program's own theme: theme() but while a user theme replaces it.
    [[nodiscard]] const Theme& program_theme() const noexcept { return *program_theme_; }
    // The program's theme shared, for other resources (a window of the same
    // application with its own image quotas) to take the same theme.
    [[nodiscard]] std::shared_ptr<const Theme> program_theme_ptr() const noexcept { return program_theme_; }

    // Whether the windows follow the host's light or dark preference (T4
    // theme variants): off by default, so a program keeps the scheme it
    // sets in each window's PresentationSettings::colour_scheme. On, each
    // window takes the scheme its host reports (capability
    // presentation_preferences; light where the host reports none) now and
    // at each later report. A window whose theme has no variant for its
    // scheme shows GUI.Forms' own theme in it (Window::theme_fallback).
    void set_automatic_colour_scheme(bool automatic);
    [[nodiscard]] bool automatic_colour_scheme() const noexcept { return automatic_colour_scheme_; }
    // The host's color hints as a window last reported them (T4 theme
    // variants), which compile_theme_package and compile_user_theme pass to
    // the sheets' env() where the options give none. Empty before any.
    [[nodiscard]] const SystemColourHints& system_colour_hints() const noexcept { return system_colour_hints_; }
    // Raised on the UI thread when a window's report changes the hints
    // (the user picked another accent in the host's settings: macOS's
    // accent color, Windows' "Accent color"), after system_colour_hints()
    // holds the new ones, with them. A program deriving its theme from the
    // host's accent (host_accent_seed, host_accent_candy) rebuilds it here,
    // once per change.
    [[nodiscard]] Event<const SystemColourHints&>& system_colour_hints_changed() noexcept {
        return system_colour_hints_changed_;
    }
    // `theme`'s high-contrast records in the host's palette (SystemColour
    // Hints::high_contrast), the palette in force now, made in force in the
    // theme (Theme::host_high_contrast, which owns them): null while the
    // host reports none, which takes the theme's records out of force. Made
    // the first time any context asks for the theme in that palette (a
    // window, dialog or control created or attached while the palette is
    // in force takes it at once), on the UI thread; another thread gets
    // only the records in force. The pointer stays valid while `theme`
    // lives. Control::visual_context and the window's own contexts carry
    // it (ControlVisualContext::host_high_contrast).
    [[nodiscard]] const HostHighContrast* host_high_contrast(const Theme& theme) const noexcept;
    // Whether the warning W403 `theme_variant_missing` has been written for
    // `theme_id` in `scheme` by these resources' windows.
    [[nodiscard]] bool theme_variant_missing_reported(std::string_view theme_id, ColourScheme scheme) const noexcept;

    // User themes (T3), chosen before the program's first window: once a
    // window shares these resources, both are std::logic_error. The
    // default policy is layered.
    void set_user_theme_policy(UserThemePolicy policy);
    [[nodiscard]] UserThemePolicy user_theme_policy() const noexcept { return user_theme_policy_; }
    // Selects the user theme, or none for null. Under the layered policy it
    // must be compiled as a user theme (ThemeRuleSet::user), and every part
    // of these windows consults its rules beside its own theme's; under
    // replaces_program_sheet as a program theme, which becomes theme().
    // Anything else is std::invalid_argument, and under the refused policy
    // std::logic_error; nothing changes then.
    void set_user_theme(std::shared_ptr<const Theme> theme);
    // Compiles a user theme into these resources' registry
    // (compile_user_theme), at the levels the policy needs: a user theme's
    // under the layered policy, a program theme's under
    // replaces_program_sheet. `options.icons` is replaced by the icons
    // registered here. Selects nothing (set_user_theme does); the theme's
    // images live while it does. Under the refused policy std::logic_error.
    [[nodiscard]] ThemeCompileResult compile_user_theme(const UserThemeFiles& files, const ThemeLibrary& program,
                                                        const ThemeCompileOptions& options,
                                                        UserThemeHeader* header = nullptr);
    // Compiles a program theme package into these resources' registry
    // (compile_theme_package against `library`), so the theme's images are
    // images of every window sharing these resources. Selects nothing
    // (set_theme does); the theme's images live while it does, and a refusal
    // leaves none. On the UI thread (std::logic_error elsewhere).
    [[nodiscard]] ThemeCompileResult compile_theme_package(const ThemePackage& package, const ThemeLibrary& library,
                                                           const ThemeCompileOptions& options);
    // As compile_theme_package, for an application's theme: the base, then
    // `packages` in their order, as one cascade (compile_theme_packages).
    // On the UI thread (std::logic_error elsewhere).
    [[nodiscard]] ThemeCompileResult compile_theme_packages(std::span<const ThemePackage> packages,
                                                            const ThemeLibrary& library,
                                                            const ThemeCompileOptions& options);
    // The theme the process was started with (user_themes.hpp: --theme and
    // GUI_FORMS_THEME_SHEET), held until the first window: settled
    // (apply_theme_request) when the first window is made with these
    // resources, after the program has chosen its policy and its own user
    // theme, so the request wins over that choice for the run. Replaces a
    // request held already; null holds none. std::logic_error once a window
    // shares these resources.
    void hold_theme_request(std::unique_ptr<DeferredThemeRequest> request);
    // Settles the held request now, if any (the first window does it): the
    // report replaces any earlier one and the request is released.
    // Nothing once a window shares these resources. UI thread.
    void settle_theme_request();
    // Whether a request is held and not yet settled.
    [[nodiscard]] bool theme_request_held() const noexcept { return held_theme_request_ != nullptr; }
    // What the settled request did, or null before one was settled.
    [[nodiscard]] const ThemeRequestReport* theme_request_report() const noexcept {
        return theme_request_report_.get();
    }

    // The selected user theme, or null.
    [[nodiscard]] const Theme* user_theme() const noexcept { return user_theme_.get(); }
    // The selected user theme shared, for resources of another thread (a
    // sub-surface's) to layer the same immutable theme.
    [[nodiscard]] std::shared_ptr<const Theme> user_theme_ptr() const noexcept { return user_theme_; }
    // The layered user theme's rules, or null where none is layered.
    [[nodiscard]] const CompiledThemeRules* user_theme_rules() const noexcept;

    // Program icons (T3 user themes). Registers `image`, an image of these
    // resources, as the icon `identifier`. std::invalid_argument when the
    // identifier is invalid or already registered, or the image is not
    // one of these resources'; nothing changes then. The image stays the
    // program's: removing it leaves icon() naming an image no longer there.
    void register_icon(std::string_view identifier, ImageId image, IconOverride policy);
    // The registered icons, in registration order, for a user theme's
    // compilation (ThemeCompileOptions::icons).
    [[nodiscard]] std::span<const IconDeclaration> icon_declarations() const& noexcept {
        return std::span<const IconDeclaration>(icons_.data(), icons_.size());
    }
    std::span<const IconDeclaration> icon_declarations() const&& = delete;
    // The image to draw for the icon `identifier`: the selected user
    // theme's override of an overridable icon, else the program's image;
    // nullopt for an identifier not registered. A user theme is selected
    // before the first window, so a window resolves the same image for its
    // whole life.
    [[nodiscard]] stxlib::Optional<ImageId> icon(std::string_view identifier) const noexcept;
    // The program's own image for the icon `identifier`, whatever user
    // theme is selected; nullopt for an identifier not registered.
    [[nodiscard]] stxlib::Optional<ImageId> program_icon(std::string_view identifier) const noexcept;

    // Baked light planes (engine/light_planes) for the parts of these
    // windows that composite them (PartPaint::light_planes, such as an
    // IndicatorLamp's lens named by its light_planes property): the bakes
    // the library ships (engine_light::shipped_light_plane_store) always,
    // and before them those in `directory` (`<name>.f32` or
    // `<name>.gflp`), each read the first time it is asked for and kept
    // (LightPlaneCache). An empty path, the default, reads the shipped
    // bakes alone. A new directory forgets the bakes read so far and lays
    // out and repaints every sharing window (a bake's presence changes a
    // part's aspect). On the UI thread (std::logic_error elsewhere).
    void set_light_plane_directory(FilePath directory);
    // The bake named `name`: from the directory, else shipped; null when
    // it is found nowhere, is defective or is not a name
    // (LightPlaneCache::lend). Throws std::bad_alloc when a read's storage
    // cannot be had. On the UI thread (std::logic_error elsewhere).
    [[nodiscard]] std::shared_ptr<const engine_light::LightPlanes> lend_light_planes(std::string_view name);

    // The locale these windows format dates and numbers with (exhibit gap
    // E11): the portable default until the first HostSession seeds it with
    // the host's (HostCapabilities::locale, when the host reports
    // HostCapability::locale), or until the program sets one, which then
    // stays over the host's. A change lays out and repaints every sharing
    // window. locale_generation() changes with every change (0 for the
    // portable default never changed), for a control's cache.
    [[nodiscard]] const HostLocale& locale() const noexcept { return locale_; }
    [[nodiscard]] std::uint64_t locale_generation() const noexcept { return locale_generation_; }
    // Sets the locale (a program's own choice, or a test's fixture), and
    // stops following the host's (follow_host_locale). Throws
    // std::invalid_argument, changing nothing, for a locale
    // valid_host_locale refuses. On the UI thread (std::logic_error
    // elsewhere).
    void set_locale(HostLocale locale);

    // The user's locale and preferences as the host last reported them
    // (HostCapabilities::locale at the first window's attach, then each
    // change the host reports), whatever locale() the program set: the
    // preferred languages a program picks its messages' language from
    // (choose_language), the region and the text direction. The portable
    // default before any host reported one. Application::host_locale reads
    // the host directly, before any window exists.
    [[nodiscard]] const HostLocale& host_locale() const noexcept { return host_locale_; }
    // Raised on the UI thread once per change the host reports after the
    // first (the user changed their region, formats or languages in the
    // platform's settings while the program runs), after host_locale()
    // holds the new record, with it; and, when following, after locale()
    // took it and the windows were laid out again. A program that shows
    // its messages in the user's language reloads them here (lay out on
    // the change, never per event).
    [[nodiscard]] Event<const HostLocale&>& host_locale_changed() noexcept { return host_locale_changed_; }
    // Whether locale() takes each change of the host's locale as it is
    // reported (the translation design: tracking the system's locale is
    // opted into only by an explicit call). Off by default: the host's
    // locale seeds locale() once, at the first window's attach, and later
    // changes are only reported (host_locale_changed). Turning it on takes
    // the host's current locale now; set_locale turns it off. On the UI
    // thread (std::logic_error elsewhere).
    void follow_host_locale(bool follow);
    [[nodiscard]] bool follows_host_locale() const noexcept { return follow_host_locale_; }

    // The windows currently sharing these resources.
    [[nodiscard]] std::size_t window_count() const noexcept { return windows_.size(); }

    // Image operations, on the UI thread (std::logic_error elsewhere). Loads
    // change no window. A replacement or removal without a named consumer
    // repaints every sharing window, since any of them may show the image.
    [[nodiscard]] ImageLoadResult load_png(std::span<const std::byte> encoded);
    [[nodiscard]] ImageLoadResult load_bgra32_premultiplied(
        std::uint32_t width, std::uint32_t height, std::uint64_t row_bytes,
        std::span<const std::byte> pixels);
    [[nodiscard]] ImageLoadResult replace_png(ImageId image, std::span<const std::byte> encoded);
    [[nodiscard]] bool remove_image(ImageId image);

private:
    friend class Window;
    friend class SubSurface;
    friend class SurfaceRoot;
    // The frame sequence fills deferred atlases after its pass
    // (apply_deferred_image_fills).
    friend class detail::SurfaceFrameAccess;
    // Runs one reclamation turn (run_reclaim_turn).
    friend struct detail::ReclaimTurn;
    // Writes its backing image in place (registry) and refuses fills during
    // a paint (painting).
    friend class ImageAtlas;
    void require_access(std::string_view operation) const;
    // Whether any window sharing these resources is painting now.
    [[nodiscard]] bool painting() const noexcept;
    // Observes an atlas for apply_deferred_image_fills (ImageAtlas's
    // constructor). May throw std::bad_alloc, adding nothing.
    void register_image_atlas(const std::shared_ptr<detail::ImageAtlasLink>& link);
    // Called by a window when its paint pass ends (completed or abandoned):
    // each live atlas writes its deferred fills unless another window is
    // still painting; links of destroyed atlases are dropped. Never throws.
    void apply_deferred_image_fills() noexcept;
    // Every surface root showing these resources: a Window, or a
    // SubSurface with resources of its own on its own thread.
    void attach(SurfaceRoot& root);
    // Removes `root`; a reclamation turn posted on it moves to another root
    // (schedule_reclaim_turn).
    void detach(SurfaceRoot& root) noexcept;
    // A closed root's tree, its last owner `root` (detached: no segment
    // indexes any of it), taken for destruction over later turns when
    // another root of these resources can carry them; `root` is then
    // empty. False otherwise, `root` unchanged: the caller destroys the tree
    // now. UI thread; never throws.
    [[nodiscard]] bool reclaim_tree(std::shared_ptr<Control>& root, const SurfaceRoot& leaving) noexcept;
    // One reclamation turn (detail::ReclaimTurn, posted work), then the next
    // one posted while trees remain.
    void run_reclaim_turn() noexcept;
    // Posts the next turn on a root other than `leaving` unless one is
    // posted already; with no such root, releases what is left now.
    void schedule_reclaim_turn(const SurfaceRoot* leaving) noexcept;
    // A window shows the fallback for `theme` in `scheme`: writes W403
    // to the log the first time for that theme and scheme.
    void note_theme_variant_missing(const Theme& theme, ColourScheme scheme);
    // A HostSession attached with the host's locale (Window::
    // install_host_locale): adopted unless the program set one or an
    // earlier session seeded it; an invalid report is ignored.
    void seed_host_locale(const HostLocale& locale);
    // A HostSession's host reported a changed locale (Window::
    // note_host_locale): recorded, adopted while following, and raised once
    // per change however many windows report it; an invalid report is
    // ignored.
    void note_host_locale(const HostLocale& locale);
    void adopt_locale(HostLocale locale);
    // A window's host reported `hints` (Window::set_compositor_state). A
    // changed high-contrast palette is recorded, and each window applies
    // it at its settle, resolving and painting again in the new one
    // (SurfaceRoot::show_host_high_contrast), before
    // system_colour_hints_changed is raised. No record is freed: the
    // themes own them.
    void note_system_colour_hints(const SystemColourHints& hints);
    // Installs `theme` as the program theme without telling the windows (no
    // call-out): compiles the windows' inline styles against it and commits
    // them. Returns whether the theme the windows show changed.
    bool install_theme(std::shared_ptr<const Theme> theme);
    // A program theme derived from an accent that follows the host,
    // rebuilt from the host's accent and installed (install_theme); false
    // when nothing changed or the windows refuse it.
    bool install_host_accent_theme();
    // Each window takes the theme in force (SurfaceRoot::apply_theme, whose
    // theme_changed handler may destroy windows and, with the last one
    // holding these resources, the resources). Returns whether the
    // resources survived; the caller reads nothing of itself otherwise.
    [[nodiscard]] bool show_theme_in_windows();
    // Window's consumer-scoped operations reach the registry directly.
    [[nodiscard]] ImageRegistry& registry() noexcept { return images_; }

    ThreadId ui_thread_;
    ImageRegistry images_;
    std::shared_ptr<const Theme> theme_;
    // The program's theme, the same as theme_ but while a user theme
    // replaces it.
    std::shared_ptr<const Theme> program_theme_;
    std::shared_ptr<const Theme> user_theme_{};
    UserThemePolicy user_theme_policy_{UserThemePolicy::layered};
    // The process's theme request until the first window settles it, and
    // what it did then.
    std::unique_ptr<DeferredThemeRequest> held_theme_request_{};
    std::unique_ptr<ThemeRequestReport> theme_request_report_{};
    bool automatic_colour_scheme_{};
    SystemColourHints system_colour_hints_{};
    Event<const SystemColourHints&> system_colour_hints_changed_{};
    // Cleared by the destructor (detail::ResourcesLifetime).
    std::shared_ptr<detail::ResourcesLifetime> lifetime_;
    // The (theme, scheme) pairs W403 was written for. Bounded by the themes
    // the program makes, two schemes each.
    struct VariantReport final {
        std::string theme_id{};
        ColourScheme scheme{ColourScheme::dark};
    };
    std::vector<VariantReport> variant_reports_{};
    // The registered icons and, at the same positions, their images.
    // Bounded by the icons the program registers.
    std::vector<IconDeclaration> icons_{};
    std::vector<ImageId> icon_images_{};
    // Observing: each Window (or SubSurface) attaches in its constructor and
    // detaches in its destructor. Bounded by the roots the program creates
    // on this thread.
    std::vector<SurfaceRoot*> windows_;
    // The stock icon set's refusal (static text), empty when it loaded.
    std::string_view stock_icons_refusal_{};
    // The atlases made with these resources, observed; an expired link is an
    // atlas already destroyed.
    std::vector<std::weak_ptr<detail::ImageAtlasLink>> atlases_{};
    // The locale and its generation (locale(), set_locale).
    HostLocale locale_{};
    std::uint64_t locale_generation_{};
    bool locale_set_by_program_{};
    bool host_locale_seeded_{};
    // The host's locale as last reported (host_locale()), and whether
    // locale() follows it (follow_host_locale).
    HostLocale host_locale_{};
    Event<const HostLocale&> host_locale_changed_{};
    bool follow_host_locale_{};
    // The light-plane bakes, null while no directory is set. Owned.
    std::unique_ptr<engine_light::LightPlaneCache> light_planes_{};
    // Released windows' trees waiting for their turns; made on the first
    // tree taken. Shared: a posted turn reaches it through the lifetime
    // cell and holds it for the turn. The destructor's body releases what
    // it holds first, while every other member exists.
    std::shared_ptr<detail::ControlReclaimer> reclaimer_{};
    // The root whose posted work holds the next turn; null when none is
    // posted. Observing: cleared when that root detaches.
    SurfaceRoot* reclaim_turn_root_{};
};

} // namespace gui_forms

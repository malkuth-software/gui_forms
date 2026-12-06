#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/resources/application_resources/theme_change_report.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../allocation/library_memory/stxlib_shared.hpp"
#include "gui_forms/application/user_themes/user_themes.hpp"
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"
#include "gui_forms/window.hpp"

#include "../../control/control/inline_restyle.hpp"
#include "../../engine/theme_compiler/control_inline_style.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../surface_root/access/surface_resource_access.hpp"
#include "../image_registry/image_registry_access.hpp"
#include "../../failure/fail_fast.hpp"
#include "gui_forms/resources/image_atlas/image_atlas.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"
#include "gui_forms/detail/storage_growth.hpp"

#include <stxlib/optional.hpp>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stxlib/threads.hpp>

#include <stdexcept>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {
} // namespace

// The report of the theme change in progress (theme_change_report.hpp),
// shared by the resources and the work posted to windows on other threads.
// A window answers into it on its own thread; the reply that raises
// theme_change_reported runs on the ATC thread, where `resources` is
// cleared by the resources' destructor, so the reply finds them alive or
// not under the same lock.
struct detail::ThemeReportCell final {
    ThemeReportCell(ApplicationResources* owner, std::shared_ptr<const ThemeChangeReport> first) noexcept
        : resources(owner), published(std::move(first)) {}

    // Leaf: held to update the report in progress and publish a copy.
    mutable stxlib::Mutex mutex{};
    ThemeChangeReport pending STXLIB_GUARDED_BY(mutex){};
    // A dispatcher on the setter's thread for the reply; unbound when no
    // window lives there.
    WindowDispatcher reply STXLIB_GUARDED_BY(mutex){};
    ApplicationResources* resources STXLIB_GUARDED_BY(mutex);
    gui_forms::detail::PublishedValue<ThemeChangeReport> published;
};

ApplicationResources::ApplicationResources(ImageRegistryLimits limits)
    : atc_thread_(stxlib::current_thread()),
      images_(limits),
      published_images_(images_.publish()),
      theme_(default_theme()),
      program_theme_(theme_),
      theme_reports_(gui_forms::detail::make_stxlib_shared<detail::ThemeReportCell>(
          this, std::shared_ptr<const ThemeChangeReport>(gui_forms::detail::make_library_shared<ThemeChangeReport>()))),
      light_planes_(gui_forms::detail::make_library_shared<engine_light::LightPlaneCache>(std::filesystem::path{})) {
    images_published_here_ = published_images_.take().value;
    // The stock icon set is loaded here, at a point every program reaches
    // before it shows anything, never on a lookup. A pack that does not load
    // is a broken build, and this constructor is no exception edge
    // (STXC-EXC): the refusal is kept for the program to read, and the
    // lookups answer with no vectors, which their callers handle.
    const StockIconLoad load = load_stock_icons();
    if (!load.loaded) stock_icons_refusal_ = load.refusal;
}

void ApplicationResources::refresh_images(detail::PublishedReader<ImageIndex>& reader) {
    // On this thread: published again only when the registry changed since
    // (its revision moves with every change), so an unchanged registry costs
    // a comparison.
    if (check_access()) detail::ImageRegistryAccess::apply_released(images_);
    if (check_access() && (*images_published_here_).snapshot().revision != images_.snapshot().revision) {
        std::shared_ptr<const ImageIndex> current = images_.publish();
        images_published_here_ = current;
        published_images_.publish(std::move(current));
    }
    static_cast<void>(reader.refresh(published_images_));
}

ApplicationResources::~ApplicationResources() {
    // A reply still posted to this thread finds the resources gone.
    const stxlib::ScopedLock lock((*theme_reports_).mutex);
    (*theme_reports_).resources = nullptr;
}

std::shared_ptr<const ThemeChangeReport> ApplicationResources::theme_change_report() const {
    std::shared_ptr<const ThemeChangeReport> report = (*theme_reports_).published.take().value;
    return report;
}

void ApplicationResources::raise_theme_report(std::uint64_t change) {
    const std::shared_ptr<const ThemeChangeReport> report = theme_change_report();
    if ((*report).change != change || !(*report).complete()) return;
    const ThemeChangeReport raised = *report;
    gui_forms::detail::call_out_last(theme_change_reported_, raised);
}

void ApplicationResources::require_access(const char* operation) const {
    if (check_access()) return;
    std::string message = "GUI.Forms application resources: ";
    message += operation;
    message += " off the ATC thread";
    throw std::logic_error(message);
}

bool ApplicationResources::painting() const noexcept {
    const ThreadId caller = stxlib::current_thread();
    const stxlib::ScopedLock lock(windows_mutex_);
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].thread != caller) continue;
        if (detail::SurfaceResourceAccess::painting(*windows_[index].root)) return true;
    }
    return false;
}

std::size_t ApplicationResources::window_count() const noexcept {
    const stxlib::ScopedLock lock(windows_mutex_);
    const std::size_t count = windows_.size();
    return count;
}

bool ApplicationResources::has_windows() const noexcept {
    const stxlib::ScopedLock lock(windows_mutex_);
    const bool any = !windows_.empty();
    return any;
}

bool ApplicationResources::still_listed(const SurfaceRoot* root) const noexcept {
    const stxlib::ScopedLock lock(windows_mutex_);
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].root == root) return true;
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
    if (atlases_.empty() || painting()) return;
    for (std::size_t index = 0U; index < atlases_.size(); ++index) {
        const std::shared_ptr<detail::ImageAtlasLink> link = atlases_[index].lock();
        if (!link || (*link).atlas == nullptr) continue;
        (*(*link).atlas).apply_pending_fills();
    }
}

void ApplicationResources::attach(SurfaceRoot& window) {
    require_access("window attach");
    // On the root's own thread (its constructor): the handle and the thread
    // are taken before the lock, so the lock covers the push alone.
    ListedWindow listed{&window, stxlib::current_thread(), window.dispatcher()};
    const stxlib::ScopedLock lock(windows_mutex_);
    windows_.push_back(std::move(listed));
}

void ApplicationResources::detach(SurfaceRoot& window) noexcept {
    // The handle erased is released after the lock: its last copy may be
    // here, and the dispatcher state it shares is freed with it.
    WindowDispatcher released{};
    {
        const stxlib::ScopedLock lock(windows_mutex_);
        for (std::size_t index = 0U; index < windows_.size(); ++index) {
            if (windows_[index].root != &window) continue;
            released = std::move(windows_[index].dispatcher);
            windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(index));
            break;
        }
    }
}

// What deliver carries to each root: immutable values only, so the copy
// posted to a root on another thread shares nothing that changes.
struct detail::ResourceChange final {
    enum class Kind : std::uint8_t {
        theme,
        colour_scheme,
        image_replaced,
        image_removed,
        relayout,
    };
    Kind kind{Kind::relayout};
    std::shared_ptr<const Theme> theme{};
    // For a theme: the change's number and its report.
    std::uint64_t theme_change{};
    stxlib::Shared<ThemeReportCell> theme_reports{};
    bool automatic{};
    ImageId image{};
};

// The reply that raises theme_change_reported, run on the setter's thread
// once a change's last answer is in.
struct detail::ThemeReportReply final {
    stxlib::Shared<detail::ThemeReportCell> cell{};
    std::uint64_t change{};

    void operator()() const {
        ApplicationResources* resources = nullptr;
        {
            const stxlib::ScopedLock lock((*cell).mutex);
            resources = (*cell).resources;
        }
        // Same thread as the resources' destructor: alive here means alive
        // for the call.
        if (resources != nullptr) (*resources).raise_theme_report(change);
    }
};

namespace {

using ResourceChangeKind = detail::ResourceChange::Kind;

// Records one window's answer to theme change `change`: published at once,
// and, when it is the last, the reply posted to the setter's thread. An
// answer to a superseded change is dropped. Returns nothing; a full queue on
// the setter's thread loses the event, not the report.
void record_theme_answer(const stxlib::Shared<detail::ThemeReportCell>& cell, std::uint64_t change,
                         ThemeRefusal* refusal, bool unreached) {
    WindowDispatcher reply{};
    bool complete = false;
    {
        const stxlib::ScopedLock lock((*cell).mutex);
        ThemeChangeReport& pending = (*cell).pending;
        if (pending.change != change || pending.complete()) return;
        pending.windows_answered = pending.windows_answered + 1U;
        if (unreached) pending.windows_unreached = pending.windows_unreached + 1U;
        if (refusal != nullptr) pending.refusals.push_back(std::move(*refusal));
        (*cell).published.publish(gui_forms::detail::make_library_shared<ThemeChangeReport>(pending));
        complete = pending.complete();
        if (complete) reply = (*cell).reply;
    }
    if (!complete || reply.state() == WindowDispatcherState::unbound) return;
    try {
        static_cast<void>(reply.begin_invoke(detail::ThemeReportReply{cell, change}));
    } catch (const std::length_error&) {
        // The setter's queue is full: theme_change_report holds the answer.
        return;
    }
}

// One window's answer to a theme change, given exactly once: by the posted
// work when it runs, else by the last copy's release (the work cancelled
// with its window, or refused at the post), as unreached.
struct ThemeAnswerToken final {
    ThemeAnswerToken(stxlib::Shared<detail::ThemeReportCell> reports, std::uint64_t number) noexcept
        : cell(std::move(reports)), change(number) {}
    ThemeAnswerToken(const ThemeAnswerToken&) = delete;
    ThemeAnswerToken& operator=(const ThemeAnswerToken&) = delete;
    ~ThemeAnswerToken() {
        if (answered.load(std::memory_order_acquire)) return;
        try {
            record_theme_answer(cell, change, nullptr, true);
        } catch (const std::bad_alloc&) {
            detail::fail_fast("application_resources.theme_answer", "GUI.Forms: no storage to record a theme answer");
        }
    }

    void answer(ThemeRefusal* refusal) {
        record_theme_answer(cell, change, refusal, false);
        answered.store(true, std::memory_order_release);
    }

    stxlib::Shared<detail::ThemeReportCell> cell;
    std::uint64_t change{};
    std::atomic<bool> answered{false};
};

// A theme reaching a root on another thread: its inline styles are compiled
// against the theme there, on the root's own thread. A root whose styles
// refuse it keeps the theme it shows, and the refusal is its answer to the
// change's report, the declared edge back to the setter (which returned on
// its own thread).
void apply_posted_theme(SurfaceRoot& root, const std::shared_ptr<const Theme>& theme, ThemeAnswerToken& token) {
    std::vector<detail::InlineRestyle> restyles{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    if (!detail::SurfaceResourceAccess::collect_inline_restyles(root, *theme, restyles, diagnostics)) {
        ThemeRefusal refusal{};
        refusal.window = &root;
        refusal.message = detail::inline_restyle_refusal("application theme", diagnostics);
        refusal.diagnostics = std::move(diagnostics);
        token.answer(&refusal);
        return;
    }
    detail::SurfaceResourceAccess::commit_inline_restyles(restyles);
    detail::SurfaceResourceAccess::apply_theme(root, theme);
    token.answer(nullptr);
}

// Applies `change` to `root` on the root's thread.
void apply_resource_change(SurfaceRoot& root, const detail::ResourceChange& change) {
    switch (change.kind) {
    case ResourceChangeKind::theme:
        detail::SurfaceResourceAccess::apply_theme(root, change.theme);
        return;
    case ResourceChangeKind::colour_scheme:
        detail::SurfaceResourceAccess::follow_host_colour_scheme(root, change.automatic);
        return;
    case ResourceChangeKind::image_replaced:
        detail::SurfaceResourceAccess::repaint_for_image_replacement(root, change.image);
        return;
    case ResourceChangeKind::image_removed:
        detail::SurfaceResourceAccess::repaint_for_image_removal(root, change.image);
        return;
    case ResourceChangeKind::relayout:
        detail::SurfaceResourceAccess::relayout_for_resource_content(root);
        return;
    }
}

// The work posted to a root on another thread. It runs at that root's
// dispatcher turn, so the root is alive: a root's destructor shuts its
// dispatcher down on that same thread, cancelling this before it can run.
struct PostedResourceChange final {
    SurfaceRoot* root{};
    detail::ResourceChange change{};
    // A theme's answer (null for other changes).
    std::shared_ptr<ThemeAnswerToken> token{};

    void operator()() const {
        if (change.kind == ResourceChangeKind::theme && token != nullptr) {
            apply_posted_theme(*root, change.theme, *token);
            return;
        }
        apply_resource_change(*root, change);
    }
};

} // namespace

std::vector<ApplicationResources::ListedWindow> ApplicationResources::listed_windows() const {
    std::vector<ListedWindow> listed{};
    const stxlib::ScopedLock lock(windows_mutex_);
    listed = windows_;
    return listed;
}

void ApplicationResources::deliver(const detail::ResourceChange& change) {
    const std::vector<ListedWindow> listed = listed_windows();
    static_cast<void>(deliver_to(listed, change));
}

std::size_t ApplicationResources::deliver_to(const std::vector<ListedWindow>& listed,
                                             const detail::ResourceChange& change) {
    const ThreadId caller = stxlib::current_thread();
    std::size_t posted = 0U;
    for (std::size_t index = 0U; index < listed.size(); ++index) {
        const ListedWindow& window = listed[index];
        if (window.thread == caller) {
            if (still_listed(window.root)) apply_resource_change(*window.root, change);
            continue;
        }
        posted = posted + 1U;
        if (change.kind != ResourceChangeKind::theme) {
            // A root gone meanwhile refuses: the operation comes back
            // cancelled and the change is released.
            static_cast<void>(window.dispatcher.begin_invoke(PostedResourceChange{window.root, change, nullptr}));
            continue;
        }
        // A theme is answered: a refused or cancelled post answers as
        // unreached when the token's last copy goes, and so does one the
        // full queue refused, so the report still completes.
        std::shared_ptr<ThemeAnswerToken> token =
            gui_forms::detail::make_library_shared<ThemeAnswerToken>(change.theme_reports, change.theme_change);
        try {
            static_cast<void>(
                window.dispatcher.begin_invoke(PostedResourceChange{window.root, change, std::move(token)}));
        } catch (const std::length_error&) {
            continue;
        }
    }
    return posted;
}

std::uint64_t ApplicationResources::set_theme(std::shared_ptr<const Theme> theme) {
    require_access("theme mutation");
    if (!theme) throw std::invalid_argument("application theme may not be null");
    if ((*theme).definition().rule_set != ThemeRuleSet::program) {
        throw std::invalid_argument("a user theme is not an application theme");
    }
    // A user theme replacing the program's stays in force.
    if (user_theme_ != nullptr && user_theme_policy_ == UserThemePolicy::replaces_program_sheet) {
        program_theme_ = std::move(theme);
        return 0U;
    }
    if (theme_ == theme) return 0U;
    std::vector<detail::InlineRestyle> restyles{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    // The roots on this thread are asked first and refuse for all: a theme
    // one of them cannot compile its inline styles against changes nothing.
    // A root on another thread is asked on its own thread when the theme
    // reaches it (deliver).
    const std::vector<ListedWindow> listed = listed_windows();
    const ThreadId caller = stxlib::current_thread();
    std::size_t elsewhere = 0U;
    WindowDispatcher reply{};
    for (const ListedWindow& window : listed) {
        if (window.thread != caller) {
            elsewhere = elsewhere + 1U;
            continue;
        }
        if (reply.state() == WindowDispatcherState::unbound) reply = window.dispatcher;
        if (!detail::SurfaceResourceAccess::collect_inline_restyles(*window.root, *theme, restyles, diagnostics)) {
            throw std::invalid_argument(detail::inline_restyle_refusal("application theme", diagnostics));
        }
    }
    detail::SurfaceResourceAccess::commit_inline_restyles(restyles);
    theme_ = std::move(theme);
    program_theme_ = theme_;
    // The report is opened before any post, so no answer can overtake it;
    // an answer to the change it replaces is dropped from here on.
    theme_changes_ = theme_changes_ + 1U;
    const std::uint64_t number = theme_changes_;
    {
        const stxlib::ScopedLock lock((*theme_reports_).mutex);
        ThemeChangeReport opened{};
        opened.change = number;
        opened.windows_asked = elsewhere;
        (*theme_reports_).pending = opened;
        (*theme_reports_).reply = reply;
        (*theme_reports_).published.publish(gui_forms::detail::make_library_shared<ThemeChangeReport>(opened));
    }
    detail::ResourceChange change{};
    change.kind = detail::ResourceChange::Kind::theme;
    change.theme = theme_;
    change.theme_change = number;
    change.theme_reports = theme_reports_;
    static_cast<void>(deliver_to(listed, change));
    // A change that asked no window elsewhere is complete now.
    if (elsewhere == 0U) raise_theme_report(number);
    // A theme that follows the host's accent takes it at once when the host
    // has already reported one (the rebuilt theme's own set_theme does not
    // follow again). Its change supersedes this one, and its number is the
    // one returned.
    if (!following_host_accent_) follow_host_accent();
    return theme_changes_;
}

void ApplicationResources::set_automatic_colour_scheme(bool automatic) {
    require_access("automatic colour scheme");
    if (automatic_colour_scheme_ == automatic) return;
    automatic_colour_scheme_ = automatic;
    detail::ResourceChange change{};
    change.kind = detail::ResourceChange::Kind::colour_scheme;
    change.automatic = automatic;
    deliver(change);
}

// Each window reports the hints at each compositor report; only a change
// is raised, after the hints are stored, so a handler reads the new ones.
void ApplicationResources::note_system_colour_hints(const SystemColourHints& hints) {
    if (system_colour_hints_ == hints) return;
    system_colour_hints_ = hints;
    follow_host_accent();
    const SystemColourHints current = system_colour_hints_;
    gui_forms::detail::call_out_last(system_colour_hints_changed_, current);
}

// A program theme derived from an accent that follows the host (lodestone,
// candy, gui.material; ThemeDefinition::accent_seeding) is rebuilt from the host's accent:
// the shade of its derivation nearest the system accent, candy keeping its
// tint. Nothing happens while the host reports no accent.
void ApplicationResources::follow_host_accent() {
    if (!program_theme_ || system_colour_hints_.accent.absent()) return;
    const ThemeAccentSeeding seeding = (*program_theme_).definition().accent_seeding;
    if (!seeding.follows_host || seeding.derivation == ThemeAccentDerivation::none) return;
    std::shared_ptr<const Theme> rebuilt{};
    if (seeding.derivation == ThemeAccentDerivation::candy) {
        rebuilt = build_candy_theme(host_accent_candy(system_colour_hints_, seeding.tint_strength)).build.theme;
    } else if (seeding.derivation == ThemeAccentDerivation::gui_material) {
        rebuilt = build_gui_material_theme(host_accent_gui_material(system_colour_hints_)).build.theme;
    } else {
        rebuilt = build_perceptual_theme(host_accent_seed(system_colour_hints_)).build.theme;
    }
    if (!rebuilt) return;
    // A rebuilt theme the windows refuse (an inline style that does not
    // compile against it) leaves the theme in force.
    following_host_accent_ = true;
    try {
        set_theme(std::move(rebuilt));
    } catch (const std::invalid_argument&) {
        following_host_accent_ = false;
        return;
    }
    following_host_accent_ = false;
}

bool ApplicationResources::theme_variant_missing_reported(std::string_view theme_id,
                                                          ColourScheme scheme) const noexcept {
    for (const VariantReport& report : variant_reports_) {
        if (report.theme_id == theme_id && report.scheme == scheme) return true;
    }
    return false;
}

void ApplicationResources::note_theme_variant_missing(const Theme& theme, ColourScheme scheme) {
    if (theme_variant_missing_reported(theme.id(), scheme)) return;
    variant_reports_.push_back(VariantReport{.theme_id = std::string(theme.id()), .scheme = scheme});
    theme_language::ThemeDiagnostic warning{};
    warning.code = theme_language::DiagnosticCode::theme_variant_missing;
    warning.file = "theme:" + std::string(theme.id());
    warning.detail = std::string(colour_scheme_name(scheme)) + "; shown in gui-forms " +
                     std::string(colour_scheme_name(scheme));
    theme_language::ThemeDiagnosticList list{};
    list.add(std::move(warning));
    theme_language::write_theme_diagnostics(list, stderr);
}

void ApplicationResources::set_user_theme_policy(UserThemePolicy policy) {
    require_access("user theme policy");
    if (has_windows()) throw std::logic_error("the user theme policy is chosen before the first window");
    // A theme selected under another policy was compiled for that one.
    if (policy != user_theme_policy_) {
        user_theme_.reset();
        theme_ = program_theme_;
    }
    user_theme_policy_ = policy;
}

void ApplicationResources::set_user_theme(std::shared_ptr<const Theme> theme) {
    require_access("user theme selection");
    if (has_windows()) throw std::logic_error("a user theme is chosen before the first window");
    if (user_theme_policy_ == UserThemePolicy::refused) throw std::logic_error("this program refuses user themes");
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
    if (has_windows()) throw std::logic_error("a theme request is held before the first window");
    held_theme_request_ = std::move(request);
}

void ApplicationResources::settle_theme_request() {
    require_access("theme request");
    if (held_theme_request_ == nullptr || has_windows()) return;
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
    if (identifier.empty() || identifier.size() > maximum_icon_identifier_bytes) return false;
    bool segment_start = true;
    for (const char character : identifier) {
        const bool lower = character >= 'a' && character <= 'z';
        const bool digit = character >= '0' && character <= '9';
        if (character == '.') {
            if (segment_start) return false;
            segment_start = true;
            continue;
        }
        if (character == '-' && segment_start) return false;
        if (!lower && !digit && character != '-') return false;
        segment_start = false;
    }
    const bool ended = !segment_start;
    return ended;
}

void ApplicationResources::register_icon(std::string_view identifier, ImageId image, IconOverride policy) {
    require_access("icon registration");
    if (!icon_identifier_valid(identifier)) throw std::invalid_argument("not an icon identifier");
    for (const IconDeclaration& declared : icons_) {
        if (declared.identifier == identifier) throw std::invalid_argument("the icon is already registered");
    }
    if (images_.find(image).absent()) throw std::invalid_argument("the icon's image is not one of these resources'");
    // Both reserved first, so that neither push_back can throw between
    // them.
    detail::reserve_one_more(icons_);
    detail::reserve_one_more(icon_images_);
    icons_.push_back(IconDeclaration{.identifier = std::string(identifier), .policy = policy});
    icon_images_.push_back(image);
}

stxlib::Optional<ImageId> ApplicationResources::icon(std::string_view identifier) const noexcept {
    for (std::size_t index = 0U; index < icons_.size(); ++index) {
        if (icons_[index].identifier != identifier) continue;
        if (icons_[index].policy == IconOverride::overridable && user_theme_ != nullptr) {
            const stxlib::Optional<ImageId> replaced = (*user_theme_).icon_override(identifier);
            if (replaced.present()) return replaced;
        }
        return stxlib::Optional<ImageId>::of(icon_images_[index]);
    }
    return stxlib::Optional<ImageId>::none();
}

stxlib::Optional<ImageId> ApplicationResources::program_icon(std::string_view identifier) const noexcept {
    for (std::size_t index = 0U; index < icons_.size(); ++index) {
        if (icons_[index].identifier == identifier) return stxlib::Optional<ImageId>::of(icon_images_[index]);
    }
    return stxlib::Optional<ImageId>::none();
}

ThemeCompileResult ApplicationResources::compile_user_theme(const UserThemeFiles& files, const ThemeLibrary& program,
                                                           const ThemeCompileOptions& options,
                                                           UserThemeHeader* header) {
    require_access("user theme compilation");
    if (user_theme_policy_ == UserThemePolicy::refused) throw std::logic_error("this program refuses user themes");
    const ThemeRuleSet set =
        user_theme_policy_ == UserThemePolicy::replaces_program_sheet ? ThemeRuleSet::program : ThemeRuleSet::user;
    ThemeCompileOptions with_icons = options;
    with_icons.icons = icons_;
    if (with_icons.system_colours == SystemColourHints{}) with_icons.system_colours = system_colour_hints_;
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
    if (user_theme_ == nullptr || user_theme_policy_ != UserThemePolicy::layered) return nullptr;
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
        detail::ResourceChange change{};
        change.kind = detail::ResourceChange::Kind::image_replaced;
        change.image = image;
        deliver(change);
    }
    return result;
}

void ApplicationResources::set_light_plane_directory(std::filesystem::path directory) {
    require_access("light-plane directory");
    // An empty directory still reads the shipped bakes. A window thread
    // lending from the old cache meanwhile finishes from it.
    light_planes_.publish(gui_forms::detail::make_library_shared<engine_light::LightPlaneCache>(std::move(directory)));
    // Any window may show a part composited from the old directory's bakes,
    // and a bake's presence changes the part's aspect: every sharing window
    // lays out and repaints (cp31 follow-up; a repaint alone left the
    // published part geometry stale until the next layout).
    detail::ResourceChange change{};
    change.kind = detail::ResourceChange::Kind::relayout;
    deliver(change);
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
    if (!valid_host_locale(locale)) throw std::invalid_argument("ApplicationResources::set_locale: invalid locale");
    locale_set_by_program_ = true;
    adopt_locale(std::move(locale));
}

void ApplicationResources::seed_host_locale(const HostLocale& locale) {
    require_access("host locale");
    if (locale_set_by_program_ || host_locale_seeded_ || !valid_host_locale(locale)) return;
    host_locale_seeded_ = true;
    adopt_locale(locale);
}

void ApplicationResources::adopt_locale(HostLocale locale) {
    if (locale == locale_) return;
    locale_ = std::move(locale);
    locale_generation_ = next_locale_generation();
    detail::ResourceChange change{};
    change.kind = detail::ResourceChange::Kind::relayout;
    deliver(change);
}

std::shared_ptr<const engine_light::LightPlanes> ApplicationResources::lend_light_planes(std::string_view name) {
    // Any thread: the cache is taken whole, then lends with its own locks.
    const std::shared_ptr<const engine_light::LightPlaneCache> cache = light_planes_.take().value;
    std::shared_ptr<const engine_light::LightPlanes> lent = (*cache).lend(name);
    return lent;
}

bool ApplicationResources::remove_image(ImageId image) {
    require_access("PNG resource removal");
    if (!images_.remove(image)) return false;
    detail::ResourceChange change{};
    change.kind = detail::ResourceChange::Kind::image_removed;
    change.image = image;
    deliver(change);
    return true;
}

} // namespace gui_forms

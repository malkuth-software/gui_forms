#include "gui_forms/surface_root/surface_root.hpp"
#include "../control/control/control_tree_access.hpp"
#include "gui_forms/component/failures/component_failures.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "../drag_engine/drag_engine.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "requests/alert_route.hpp"

#include "../dispatcher/state/dispatcher_state.hpp"
#include "../failure/fail_fast.hpp"
// The constructor destroys its built members if a later one throws, so every
// member held through a forward-declared type must be complete here.
#include "tool_tips/tool_tip_presenter.hpp"
#include "interaction/interaction_state.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <stxlib/threads.hpp>

namespace gui_forms {

// The layout marker of the SurfaceRoot this library compiles
// (detail::SurfaceRootLayout, surface_root.hpp): a unit that sees another
// layout refers to a marker that is defined nowhere, and does not link.
// The member is defined for the primary template here only and instantiated
// for this library's layout; an explicit specialization would come after the
// header's own use of the marker has instantiated it.
template <std::size_t Size, std::size_t Alignment>
const std::int32_t detail::SurfaceRootLayout<Size, Alignment>::marker = 1;
template struct detail::SurfaceRootLayout<sizeof(SurfaceRoot), alignof(SurfaceRoot)>;

// The client area a root is made with: a client value, so NaN, an infinity
// or a negative side throws as resize_surface does.
detail::ExtentSize SurfaceRoot::checked_client_extent(const Size client_size) {
    const std::optional<detail::ExtentSize> extent = detail::ExtentSize::of(client_size);
    if (!extent) {
        throw std::invalid_argument("GUI.Forms client size must be finite and not negative");
    }
    return *extent;
}

namespace {

// Roots' serials, from 1; relaxed: only uniqueness is wanted.
constinit std::atomic<std::uint64_t> root_serials{1U};

} // namespace

std::uint64_t SurfaceRoot::next_serial() noexcept {
    const std::uint64_t serial = root_serials.fetch_add(1U, std::memory_order_relaxed);
    return serial;
}

SurfaceRoot::SurfaceRoot(Control::Ptr root, Size client_size, std::shared_ptr<ApplicationResources> resources)
    : root_thread_(stxlib::current_thread()),
      dispatcher_state_(gui_forms::detail::make_library_shared<detail::DispatcherState>(root_thread_)),
      root_(std::move(root)), client_extent_(checked_client_extent(client_size)),
      theme_(resources ? (*resources).theme_ptr() : default_theme()),
      resources_(std::move(resources)),
      lifetime_(gui_forms::detail::make_library_shared<detail::WindowLifetime>()) {
    // Part painting reaches the root's presenting services through its
    // segment's header (stage C, 2.7).
    segment_.set_recording_services(this);
    // A theme with no light variant shows GUI.Forms' own light theme.
    if (resources_) {
        theme_ = scheme_theme((*resources_).theme_ptr());
    }
    // The part raster cache is sized for the client area it starts with.
    refresh_raster_cache_budget();
    publish_surface_facts();
}

void SurfaceRoot::publish_surface_facts() noexcept {
    detail::tracker::SurfaceFacts& facts = segment_.writable_surface_facts();
    if (!(facts.presentation == presentation_settings_)) {
        facts.presentation = presentation_settings_;
        ++facts.presentation_serial;
    }
    facts.media = window_media_facts(*this);
    facts.scale = scale_;
    facts.active = active_;
    facts.focus_cue_visible = focus_cue_visible_;
    // The theme choice (stage C, 2.8).
    facts.theme_override = overrides_ != nullptr && (*overrides_).theme ? (*overrides_).theme.get() : nullptr;
    facts.resources = resources_.get();
}

void SurfaceRoot::note_focused_record(const Control* const focused) noexcept {
    detail::tracker::SurfaceFacts& facts = segment_.writable_surface_facts();
    facts.focused = focused == nullptr ? nullptr : &detail::ControlTreeAccess::record(*focused);
}

Window* WindowRef::get() const noexcept {
    const std::shared_ptr<detail::WindowLifetime> locked = lifetime_.lock();
    if (!locked) {
        return nullptr;
    }
    Window* const window = (*locked).window;
    return window;
}

WindowRef SurfaceRoot::window_ref() const {
    const std::weak_ptr<detail::WindowLifetime> observed = lifetime_;
    const WindowRef made(observed);
    return made;
}

bool SurfaceRoot::check_access() const noexcept {
    check_root_poison();
    return stxlib::current_thread() == root_thread_;
}

void SurfaceRoot::check_root_poison() const noexcept {
#if !defined(NDEBUG)
    if (root_poison_.code != RootPoison::alive) {
        detail::fail_fast("surface_root.poison", root_poison_.code == RootPoison::destroyed
                                                     ? "a window or surface root was used after its destruction"
                                                     : "a window or surface root's storage is not a live root");
    }
#endif
}

void SurfaceRoot::verify_access(std::string_view operation) {
    require_root_thread(operation);
}

void SurfaceRoot::require_root_thread(std::string_view operation) {
    check_root_poison();
    if (stxlib::current_thread() == root_thread_) {
        return;
    }
    metrics_.record_wrong_thread_rejection();
    throw WrongThreadError("GUI.Forms rejected wrong-thread " + std::string(operation));
}

DragEngine& SurfaceRoot::drag_engine() {
    require_root_thread("drag engine");
    if (!drag_engine_) {
        drag_engine_ = std::make_unique<DragEngine>(*this);
    }
    return *drag_engine_;
}

SurfaceRoot::DamageCauseScope::DamageCauseScope(SurfaceRoot& root, InvalidationCause cause,
                                                const Control* source, const char* site) noexcept
    : root_(&root), cause_(root.damage_cause_), source_(root.damage_source_), site_(root.damage_site_) {
    root.damage_cause_ = cause;
    root.damage_source_ = source;
    root.damage_site_ = site;
}

SurfaceRoot::DamageCauseScope::~DamageCauseScope() {
    (*root_).damage_cause_ = cause_;
    (*root_).damage_source_ = source_;
    (*root_).damage_site_ = site_;
}

} // namespace gui_forms

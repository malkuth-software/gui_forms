// The window's backdrop request and grant (stage T5, compositor
// cooperation; notes:planning/stages/T5-compositor/PLAN.md §2.3 and §2.4).
#include "gui_forms/window.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "../overlay/overlay_attachment.hpp"

#include <stdexcept>

namespace gui_forms {
namespace {

// Whether two grants differ in what a handler is told: the backdrop, the
// reason or the request. A new generation alone is not a change.
bool grant_outcome_differs(const WindowBackdropGrant& left, const WindowBackdropGrant& right) noexcept {
    const bool differs = left.requested != right.requested || left.granted != right.granted ||
                         left.reason != right.reason;
    return differs;
}

} // namespace

bool SurfaceRoot::declare_non_opaque() {
    require_root_thread("non-opaque declaration");
    if (host_session_bound_) {
        return false;
    }
    if (non_opaque_declared_) {
        return true;
    }
    non_opaque_declared_ = true;
    // Declared, whatever a backdrop_changed handler did to the window.
    static_cast<void>(refresh_backdrop());
    return true;
}

bool SurfaceRoot::declare_content_surface() {
    require_root_thread("content surface declaration");
    if (host_session_bound_) {
        return false;
    }
    if (content_surface_declared_) {
        return true;
    }
    content_surface_declared_ = true;
    // A theme chain lowered before the declaration no longer applies.
    if (!application_backdrop_chain_ && !apply_backdrop_chain(stxlib::Optional<BackdropChain>::none())) {
        return true;
    }
    const bool declared = declare_non_opaque();
    return declared;
}

void SurfaceRoot::set_compositor_state(const CompositorState& state, bool host_preferences) {
    require_root_thread("compositor state");
    const CompositorState previous = compositor_state_;
    compositor_state_ = state;
    // The host's report changes the window's own settings, not its
    // overrides.
    PresentationSettings settings = presentation_base_;
    // Motion and text size (capability accessibility_preferences), outside
    // presentation_preferences: a host without them reports the defaults,
    // which never change, so the application's own values stand.
    if (state.reduced_motion != previous.reduced_motion) {
        settings.reduced_motion = state.reduced_motion;
    }
    if (state.text_scale != previous.text_scale) {
        settings.text_scale = state.text_scale;
    }
    // Whether an assistive technology is attached: the host's fact, taken
    // whole every report (it is no preference an application sets).
    settings.assistive_technology_active = state.assistive_technology;
    if (host_preferences) {
        if (state.high_contrast != previous.high_contrast) {
            settings.high_contrast = state.high_contrast;
        }
        if (state.reduced_transparency != previous.reduced_transparency) {
            settings.reduced_transparency = state.reduced_transparency;
        }
        // The host's light or dark preference and colour hints (T4 theme
        // variants): the scheme is taken only while the application
        // follows the host (ApplicationResources::automatic_colour_scheme).
        host_colour_scheme_ = state.dark_scheme ? ColourScheme::dark : ColourScheme::light;
        (*resources_).note_system_colour_hints(state.system_colours);
        if ((*resources_).automatic_colour_scheme()) {
            settings.colour_scheme = host_colour_scheme_;
        }
    }
    if (settings == presentation_base_) {
        // Last: a handler may destroy the window.
        static_cast<void>(refresh_backdrop());
        return;
    }
    // The settings are recorded (their consequences run at the settle);
    // the report's compositor state is granted now, from the settings as
    // they compose (refresh_backdrop reads presentation_settings), as for a
    // report that changes no setting. Last: a handler may destroy the
    // window.
    set_host_presentation(settings);
    static_cast<void>(refresh_backdrop());
}

WindowBackdropGrant SurfaceRoot::request_backdrop(const WindowBackdropRequest& request) {
    require_root_thread("backdrop request");
    if (!window_backdrop_request_valid(request)) {
        throw std::invalid_argument(
            "GUI.Forms backdrop request needs one to three distinct entries with opaque only last");
    }
    backdrop_request_ = request;
    application_backdrop_request_ = true;
    // A backdrop_changed handler that destroyed the window: nothing granted
    // can be read.
    if (!refresh_backdrop()) {
        return WindowBackdropGrant{};
    }
    const WindowBackdropGrant grant = backdrop_grant_;
    return grant;
}

bool SurfaceRoot::refresh_backdrop() {
    const WindowBackdropConditions conditions{non_opaque_declared_, presentation_settings().high_contrast,
                                              presentation_settings().reduced_transparency};
    WindowBackdropGrant next = resolve_window_backdrop(backdrop_request_, compositor_state_, conditions);
    const WindowBackdrop previous_backdrop = backdrop_grant_.granted;
    if (next.granted != previous_backdrop && host_services_ != nullptr) {
        const HostServiceStatus applied = (*host_services_).apply_window_backdrop(next.granted);
        if (!applied.accepted() && next.granted != WindowBackdrop::opaque) {
            // A failed application leaves the native window as it was
            // (HostServices contract); the window then falls back to opaque,
            // which an adapter does not fail.
            if (previous_backdrop != WindowBackdrop::opaque) {
                static_cast<void>((*host_services_).apply_window_backdrop(WindowBackdrop::opaque));
            }
            next.granted = WindowBackdrop::opaque;
            next.reason = WindowBackdropReason::backend_failure;
        }
    }
    const bool outcome_changed = grant_outcome_differs(next, backdrop_grant_);
    const bool backdrop_changed = next.granted != previous_backdrop;
    backdrop_grant_ = next;
    if (!outcome_changed) {
        return true;
    }
    if (backdrop_changed) {
        // The backplane's base depends on the backdrop (PLAN.md §4.1): every
        // part that sampled it is baked again, and the window repaints.
        damage_backplane_readers(nullptr);
        mark_subtree_dirty(*root_, Dirty::paint);
        // The host presents the raster's alpha only under a non-opaque
        // grant (an opaque one presents alpha 255), so every pixel is
        // presented again, though no control describes anything new and
        // the retained settle finds no damage of its own.
        add_damage_all_planes(Rect{0.0, 0.0, client_extent_.width(), client_extent_.height()});
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                mark_subtree_dirty(*overlay_root, Dirty::paint);
            }
        }
    }
    // Held here: a handler that requests another backdrop replaces
    // backdrop_grant_ while later handlers of this emission still run.
    const WindowBackdropGrant emitted = backdrop_grant_;
    const bool survived = detail::call_out(call_out_caller(), backdrop_changed_, emitted);
    return survived;
}

void SurfaceRoot::set_backdrop_chain(stxlib::Optional<BackdropChain> chain) {
    require_root_thread("backdrop chain");
    if (chain.present() && !backdrop_chain_valid(*chain.value())) {
        throw std::invalid_argument(
            "GUI.Forms backdrop chain needs at most eight operations in range with at most one blur");
    }
    application_backdrop_chain_ = true;
    // Last: a backdrop_changed handler may destroy the window.
    static_cast<void>(apply_backdrop_chain(chain));
}

bool SurfaceRoot::lower_theme_backdrop_chain() {
    // A content surface's content draws its own surfaces: the theme's
    // window chain would tint the clear pixels around them.
    if (application_backdrop_chain_ || content_surface_declared_) {
        return true;
    }
    const Window* const window = (*root_).attached_window();
    if (window == nullptr) {
        return true;
    }
    const stxlib::Optional<BackdropChain> chain = (*theme_).window_backdrop_chain(*window);
    const bool survived = apply_backdrop_chain(chain);
    return survived;
}

bool SurfaceRoot::apply_backdrop_chain(const stxlib::Optional<BackdropChain>& chain) {
    if (chain == backdrop_chain_) {
        return true;
    }
    backdrop_chain_ = chain;
    // A window following its theme's request follows the chain's instead
    // while the chain has a blur (implied_backdrop_request).
    if (!application_backdrop_request_) {
        backdrop_request_ = implied_backdrop_request();
        if (!refresh_backdrop()) {
            return false;
        }
    }
    // The tint lies under everything: every part that sampled the
    // backplane is baked again, and the window repaints.
    damage_backplane_readers(nullptr);
    mark_subtree_dirty(*root_, Dirty::paint);
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root, Dirty::paint);
        }
    }
    return true;
}

SurfaceMaterial SurfaceRoot::backplane_base(const ControlVisualContext& context) const {
    const ThemeWindowBackdrop& themed = (*theme_).definition().window_backdrop;
    const bool clear_grant = backdrop_grant_.granted != WindowBackdrop::opaque;
    if (content_surface_declared_ && clear_grant) {
        // Clear: the content (a menu panel and its shadow) draws every
        // surface the window shows (declare_content_surface).
        SurfaceMaterial clear{};
        clear.fills.clear();
        return clear;
    }
    if (backdrop_chain_.present() && !context.high_contrast) {
        const BackdropChainResolution resolution =
            resolve_backdrop_chain(*backdrop_chain_.value(), backdrop_grant_, context.high_contrast);
        // A chain without a tint leaves the base to the theme.
        if (resolution.tint.alpha != 0U) {
            const Color tint = resolution.solid ? Color::rgba(resolution.tint.red, resolution.tint.green,
                                                              resolution.tint.blue, 255U)
                                                : resolution.tint;
            SurfaceMaterial tinted{};
            tinted.fills.clear();
            tinted.fills.push_back(MaterialFillLayer::solid(tint));
            return tinted;
        }
    }
    const SurfaceMaterial* const base = themed.base_for(backdrop_grant_.granted);
    if (clear_grant && base != nullptr) {
        SurfaceMaterial copied = *base;
        return copied;
    }
    SurfaceMaterial recipe = (*theme_).resolve(ControlVisualRole::window, context).material;
    return recipe;
}

SurfaceMaterial SurfaceRoot::backplane_material() const {
    ControlVisualContext context;
    context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    context.high_contrast = presentation_settings().high_contrast;
    context.dark = presentation_settings().colour_scheme == ColourScheme::dark;
    context.host_high_contrast = shown_host_high_contrast();
    SurfaceMaterial material = backplane_base(context);
    return material;
}

Color SurfaceRoot::backplane_colour() const {
    const SurfaceMaterial material = backplane_material();
    if (material.fills.empty()) {
        return Color::rgba(0, 0, 0, 0);
    }
    const MaterialFillLayer& fill = material.fills.front();
    switch (fill.kind) {
    case MaterialFillKind::solid:
        return fill.color;
    case MaterialFillKind::linear_gradient:
    case MaterialFillKind::radial_gradient:
    case MaterialFillKind::conic_gradient:
        if (fill.stops.empty()) {
            return fill.color;
        }
        return fill.stops.front().color;
    case MaterialFillKind::image:
        // An image has no one colour: the layer's colour.
        return fill.color;
    case MaterialFillKind::procedural:
        return fill.procedural.ground;
    case MaterialFillKind::finish:
        return fill.finish.paint;
    }
    // A kind outside the enumeration: the layer's colour.
    return fill.color;
}

stxlib::Optional<BackdropChainResolution> SurfaceRoot::backdrop_chain_resolution() const noexcept {
    if (backdrop_chain_.absent()) {
        return stxlib::Optional<BackdropChainResolution>::none();
    }
    const BackdropChainResolution resolution =
        resolve_backdrop_chain(*backdrop_chain_.value(), backdrop_grant_, presentation_settings().high_contrast);
    const stxlib::Optional<BackdropChainResolution> result = stxlib::Optional<BackdropChainResolution>::of(resolution);
    return result;
}

WindowBackdropRequest SurfaceRoot::implied_backdrop_request() const {
    if (backdrop_chain_.present() && backdrop_chain_blur(*backdrop_chain_.value()) > 0.0) {
        const WindowBackdropRequest material =
            WindowBackdropRequest::with_fallback(WindowBackdrop::window_material, WindowBackdrop::transparent);
        return material;
    }
    const WindowBackdropRequest themed = (*theme_).definition().window_backdrop.request;
    return themed;
}

} // namespace gui_forms

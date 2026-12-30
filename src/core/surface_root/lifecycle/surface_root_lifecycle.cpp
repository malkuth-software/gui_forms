#include "gui_forms/window.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../control/control/control_tree_access.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../drag_engine/drag_engine.hpp"
#include "../../scheduler/request/scheduled_frame_request.hpp"
#include "../accelerator/accelerator_attachment.hpp"
#include "../overlay/overlay_attachment.hpp"
#include "../alerts/window_alerts.hpp"
#include "../interaction/interaction_state.hpp"
#include "../tool_tips/tool_tip_presenter.hpp"
#include "../../resources/stock_icons/stock_icon_cache.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>

namespace gui_forms {
namespace {

bool known_setting_origin(SettingOrigin origin) noexcept {
    return origin == SettingOrigin::default_value || origin == SettingOrigin::host;
}

bool valid_pointer_distance(double distance) noexcept {
    return std::isfinite(distance) && distance >= 0.0 && distance <= maximum_pointer_distance;
}

} // namespace

void SurfaceRoot::release_tree() noexcept {
    paint_wake_.release();
    schedule_wake_.release();
    abandon_deferred_input();
    // Teardown order (house style §4): the controls are told everything
    // (overlays closing, capture and focus revoked, the tree detached) while
    // the dispatcher still accepts work, and the dispatcher is shut down
    // only after them, which cancels whatever they posted. If a host shut it
    // down already (it closed the window), a post from these notifications
    // is refused by name instead of throwing out of this destructor.
    begin_dispatcher_teardown();
    while (!accelerators_.empty()) {
        (*accelerators_.back()).disconnect();
    }
    while (!overlays_.empty()) {
        (*overlays_.back()).disconnect();
    }
    focus_scopes_.clear();
    // The clock is cancelled by name before its request goes with the rest.
    motion_clock_.cancel();
    frame_requests_.cancel_all();
    // Detaching the tree on its own thread is the controls' notifications,
    // each behind its gate: a throw past them here is a defect, stopped at
    // the gate.
    releasing_tree_ = true;
    if (root_) {
        detail::call_failing_fast("surface_root.release_tree", &SurfaceRoot::detach_subtree, *this, root_);
    }
    shutdown_dispatcher();
}

// Here, where every type the root owns is complete. The owners call
// release_tree first; a root whose construction failed part way did not, so
// whatever is still attached is forgotten before the members it would reach
// from ~Control are destroyed.
SurfaceRoot::~SurfaceRoot() {
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        const Control::Ptr overlay_root = (*overlay).overlay();
        if (overlay_root && detail::ControlTreeAccess::indexed_by(*overlay_root, segment())) {
            forget_destroyed_subtree(*overlay_root);
        }
    }
    if (root_ && detail::ControlTreeAccess::indexed_by(*root_, segment())) {
        forget_destroyed_subtree(*root_);
    }
    // A hold ring still shown was forgotten with the other overlays: its
    // token, a member destroyed after this body, must not close it through
    // a window that is going (revoked, its disconnect does nothing).
    if (touch_hold_ring_overlay_.attachment_) {
        (*touch_hold_ring_overlay_.attachment_).revoke(false);
    }
}

void SurfaceRoot::shutdown_dispatcher() noexcept {
    // Input deferred during a paint would be drained by posted work the
    // close cancels: abandon it first, on the window's own thread only.
    if (check_access()) {
        abandon_deferred_input();
    }
    close_dispatcher();
}

bool SurfaceRoot::resize_surface(Size client_size) {
    // A client value: NaN, an infinity or a negative side is the caller's
    // bug and throws (Window::resize is public); the model holds only an
    // ExtentSize.
    const std::optional<detail::ExtentSize> extent = detail::ExtentSize::of(client_size);
    if (!extent) {
        throw std::invalid_argument("GUI.Forms client size must be finite and not negative");
    }
    if (client_extent_ == *extent) {
        return false;
    }
    // Pending touches place their damage in the client area they were made
    // in.
    settle_dirty();
    const Rect old_bounds{0.0, 0.0, client_extent_.width(), client_extent_.height()};
    const Rect new_bounds{0.0, 0.0, client_size.width, client_size.height};
    // What the root is handed changes with its slot, which the insets keep
    // apart from the client area's edges.
    const Rect old_slot = root_slot();
    // The size is the model's once every mark it needs is made: a refusal
    // (std::bad_alloc) part of the way leaves the old size, so the host's
    // retry of the same size still differs and makes the marks whole (they
    // are idempotent).
    const detail::ExtentSize previous = client_extent_;
    client_extent_ = *extent;
    try {
        refresh_raster_cache_budget();
        const Rect new_slot = root_slot();
        const bool width_changed = old_slot.width != new_slot.width;
        const bool height_changed = old_slot.height != new_slot.height;
        ++frame_.surface_epoch;
        apply_client_resize(old_bounds, new_bounds, width_changed, height_changed);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                mark_subtree_dirty(*overlay_root, invalidation::bounds);
            }
        }
        // Outsets that reach the window's edges follow its size (stage C, 2.2).
        refresh_window_following_outsets(true);
    } catch (const std::bad_alloc&) {
        client_extent_ = previous;
        refresh_raster_cache_budget();
        throw;
    }
    return true;
}

// The surface side of a client resize (Window::resize is its host entry):
// damage for a client area that went from `old_bounds` to `new_bounds`,
// both at the window origin, and layout marks for a root slot whose width
// or height changed.
void SurfaceRoot::apply_client_resize(Rect old_bounds, Rect new_bounds, bool width_changed,
                                      bool height_changed) {
    // What the resize touched, and whether it needs repainting (the owner,
    // 2026-11-03). The window's base is drawn in window coordinates: one
    // whose only size-dependent parts are its border and corners keeps its
    // pixels, and only the exposed strips and the bands at the moving edges
    // are damaged (a corner touches both axes); any other is damaged whole.
    // The root is arranged again; a container whose children respond to
    // the changed axis gives them new slots, and only those are arranged
    // again (set_child_layout), damaging what their own bounds changed
    // (arrange_dirty_recursive). Controls
    // whose bounds stay keep their chunks and pixels. Only the controls
    // whose measure input the client size reaches are measured again; the
    // others are handed the same available size as before, so their
    // measure would answer as it did (stage L, L7).
    ControlVisualContext base_context;
    base_context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    base_context.high_contrast = presentation_settings_.high_contrast;
    base_context.host_high_contrast = shown_host_high_contrast();
    const stxlib::Optional<double> base_band = surface_material_resize_band(backplane_base(base_context));
    if (base_band.present()) {
        // The outer band moves with the edges too, its rounded corners
        // reaching in by their radius.
        const Insets& band = band_.reserved;
        const double widest = std::max(std::max(band.left, band.top), std::max(band.right, band.bottom));
        double reach = std::max((*base_band.value()), widest);
        if (widest > 0.0 && band_.corners.shape == WindowCornerShape::rounded) {
            reach = std::max(reach, band_.corners.radius);
        }
        const DamageCauseScope cause(*this, InvalidationCause::layout, root_.get(), "apply_client_resize");
        add_resize_strip_damage(old_bounds, new_bounds, reach);
    } else {
        const DamageCauseScope cause(*this, InvalidationCause::layout, root_.get(), "apply_client_resize");
        add_damage_all_planes(old_bounds);
        add_damage_all_planes(new_bounds);
    }
    mark_child_layout_slot(*root_);
    mark_resized_measure(*root_, width_changed, height_changed);
}

Rect SurfaceRoot::root_slot() const noexcept {
    // The outer band and the safe insets both lie along the client area's
    // edges, so each edge keeps clear of the larger; the chrome insets are
    // measured inside that.
    const Insets& insets = chrome_insets_;
    const Rect visible = visible_client_rectangle();
    const double width = visible.width - insets.left - insets.right;
    const double height = visible.height - insets.top - insets.bottom;
    const Rect slot{visible.x + insets.left, visible.y + insets.top, width > 0.0 ? width : 0.0,
                    height > 0.0 ? height : 0.0};
    return slot;
}

Rect SurfaceRoot::root_layout_rectangle() const {
    const Rect slot = root_slot();
    if (!root_) {
        return slot;
    }
    const Control& root = *root_;
    const Size design = root.design_size.read();
    const bool designed = design.width > 0.0 && design.height > 0.0;
    const OverflowAnswer answer = root.viewport_fit.read().answer;
    const bool scales = answer == OverflowAnswer::contain || answer == OverflowAnswer::cover;
    // A root that maps its own design space (decision 10's stretch) fills
    // the slot; VA's designed contain is for the roots that declare none.
    if (!designed || !scales || detail::ControlTreeAccess::type_constants(root).scales_design_space) {
        return slot;
    }
    const Rect laid_out{slot.x, slot.y, design.width, design.height};
    return laid_out;
}

Rect SurfaceRoot::visible_client_rectangle() const noexcept {
    const Insets& band = band_.reserved;
    const double left = std::max(band.left, safe_insets_.left);
    const double top = std::max(band.top, safe_insets_.top);
    const double right = std::max(band.right, safe_insets_.right);
    const double bottom = std::max(band.bottom, safe_insets_.bottom);
    const double width = client_extent_.width() - left - right;
    const double height = client_extent_.height() - top - bottom;
    const Rect visible{left, top, width > 0.0 ? width : 0.0, height > 0.0 ? height : 0.0};
    return visible;
}

void SurfaceRoot::set_safe_insets(SafeInsets insets) {
    require_root_thread("safe insets report");
    if (!valid_safe_insets(insets)) {
        throw std::invalid_argument("GUI.Forms safe insets must be finite and not negative");
    }
    if (safe_insets_ == insets) {
        return;
    }
    // Pending touches place their damage where the controls were.
    settle_dirty();
    const Rect old_slot = root_slot();
    safe_insets_ = insets;
    const Rect new_slot = root_slot();
    add_damage_all_planes({0.0, 0.0, client_extent_.width(), client_extent_.height()});
    mark_child_layout_slot(*root_);
    mark_resized_measure(*root_, old_slot.width != new_slot.width, old_slot.height != new_slot.height);
}

void SurfaceRoot::set_chrome_insets(Insets insets) {
    require_root_thread("chrome insets mutation");
    const bool finite = std::isfinite(insets.left) && std::isfinite(insets.top) && std::isfinite(insets.right) &&
                        std::isfinite(insets.bottom);
    const bool not_negative = insets.left >= 0.0 && insets.top >= 0.0 && insets.right >= 0.0 && insets.bottom >= 0.0;
    if (!finite || !not_negative) {
        throw std::invalid_argument("GUI.Forms chrome insets must be finite and not negative");
    }
    if (same_value(chrome_insets_, insets)) {
        return;
    }
    // Pending touches place their damage where the controls were.
    settle_dirty();
    const Rect old_slot = root_slot();
    chrome_insets_ = insets;
    const Rect new_slot = root_slot();
    add_damage_all_planes({0.0, 0.0, client_extent_.width(), client_extent_.height()});
    mark_child_layout_slot(*root_);
    mark_resized_measure(*root_, old_slot.width != new_slot.width, old_slot.height != new_slot.height);
}

// The window's measure pass hands the root its slot's size, and hands each
// child its parent's requested extent on each axis, or, where that is zero,
// what the parent was handed (measure_dirty_recursive). A slot-size change
// therefore changes what a control is handed exactly when it reaches the
// control: on a changed axis, through ancestors that request no extent on
// that axis. Those controls, and only those, are marked for measure. The
// reached set contains each reached control's ancestors, so their subtree
// flags already cover it.
//
// A parent that measures its children in its arrange (the CSS panels:
// type_constants().measures_children_in_arrange) asks each child by a
// constraint, and the child's measure cache is keyed by that constraint
// (measure_for_layout), so the marking stops at such a parent: a child
// asked a question it answered before answers from its cache, and only a
// child whose constraint changed measures again (layout study, stage A).
// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
void SurfaceRoot::mark_resized_measure(Control& control, bool width_reaches, bool height_reaches) {
    // add_dirty advances the measure generation, so a reached control's
    // cached measure answers (measure_for_layout) are not answered again.
    detail::ControlTreeAccess::add_dirty(control, Dirty::measure);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= Dirty::measure;
    if (detail::ControlTreeAccess::type_constants(control).measures_children_in_arrange) {
        return;
    }
    const bool child_width_reaches = width_reaches && detail::ControlTreeAccess::requested_bounds_(control).width <= 0.0;
    const bool child_height_reaches = height_reaches && detail::ControlTreeAccess::requested_bounds_(control).height <= 0.0;
    if (!child_width_reaches && !child_height_reaches) {
        return;
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (!child) {
            continue;
        }
        mark_resized_measure(*child, child_width_reaches, child_height_reaches);
    }
}

bool SurfaceRoot::set_surface_scale(double scale) {
    if (!std::isfinite(scale) || scale <= 0.0) {
        throw std::invalid_argument("GUI.Forms scale must be finite and positive");
    }
    if (scale_ == scale) {
        return false;
    }
    // As resize_surface: the scale is the model's once its marks are made;
    // a refusal before them leaves the old scale, so the same scale tried
    // again still differs. (After the backdrop chain a handler may have
    // destroyed the window, so nothing is restored past it.)
    const double previous = scale_;
    scale_ = scale;
    scale_settle_owed_ = true;
    try {
        publish_surface_facts();
        refresh_raster_cache_budget();
    } catch (const std::bad_alloc&) {
        scale_ = previous;
        refresh_raster_cache_budget();
        throw;
    }
    // A resolution media query may give the window another backdrop. A
    // backdrop_changed handler that destroyed the window: changed, and
    // nothing more of it is touched.
    if (!lower_theme_backdrop_chain()) {
        return true;
    }
    // The band is snapped to whole device pixels of the new scale.
    refresh_band();
    ++frame_.surface_epoch;
    mark_subtree_dirty(*root_, invalidation::conservative_subtree);
    mark_draw_order_stale();
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root, invalidation::conservative_subtree);
        }
    }
    return true;
}

void SurfaceRoot::refresh_raster_cache_budget() noexcept {
    engine_parts_.set_raster_cache_budget(raster_cache_budget_for(client_extent_.size(), scale_));
}

bool valid_pointer_settings(const PointerSettings& settings) noexcept {
    const bool drag = valid_pointer_distance(settings.drag_width) && valid_pointer_distance(settings.drag_height);
    const bool hover = settings.hover_milliseconds != 0U &&
                       settings.hover_milliseconds <= maximum_hover_milliseconds &&
                       valid_pointer_distance(settings.hover_width) &&
                       valid_pointer_distance(settings.hover_height);
    const bool menu_show = settings.menu_show_milliseconds <= maximum_menu_show_milliseconds;
    const bool origins = known_setting_origin(settings.drag_origin) && known_setting_origin(settings.hover_origin) &&
                         known_setting_origin(settings.menu_show_origin);
    return drag && hover && menu_show && origins;
}

bool valid_caret_settings(const CaretSettings& settings) noexcept {
    const bool phase = settings.blink_milliseconds <= maximum_caret_blink_milliseconds;
    const bool origin = known_setting_origin(settings.origin);
    return phase && origin;
}

double text_class_factor(const TextClassFactors& factors, TextClass text_class) noexcept {
    switch (text_class) {
    case TextClass::body: return factors.body;
    case TextClass::caption: return factors.caption;
    case TextClass::title: return factors.title;
    case TextClass::monospace: return factors.monospace;
    case TextClass::minimum_size: return factors.minimum_size;
    case TextClass::count:
    default: return 1.0;
    }
}

void validate_presentation_settings(const PresentationSettings& settings) {
    if (!std::isfinite(settings.text_scale) ||
        settings.text_scale < 0.5 || settings.text_scale > 4.0) {
        throw std::invalid_argument(
            "GUI.Forms text scale must be finite and between 0.5 and 4.0");
    }
    for (std::size_t index = 0U; index < static_cast<std::size_t>(TextClass::count); ++index) {
        const double factor = text_class_factor(settings.text_classes, static_cast<TextClass>(index));
        if (!std::isfinite(factor) || factor < 0.5 || factor > 4.0) {
            throw std::invalid_argument("GUI.Forms text class factors must be finite and between 0.5 and 4.0");
        }
    }
    if (!std::isfinite(settings.minimum_content_scale) || !(settings.minimum_content_scale > 0.0) ||
        settings.minimum_content_scale > 1.0) {
        throw std::invalid_argument("GUI.Forms minimum content scale must be above 0 and at most 1");
    }
    if (settings.double_click_milliseconds == 0U ||
        settings.double_click_milliseconds > maximum_double_click_milliseconds) {
        throw std::invalid_argument(
            "GUI.Forms double-click interval must be between 1 and 5000 milliseconds");
    }
    if (settings.double_click_origin != SettingOrigin::default_value &&
        settings.double_click_origin != SettingOrigin::host) {
        throw std::invalid_argument("GUI.Forms double-click origin is not a SettingOrigin");
    }
    if (!valid_pointer_settings(settings.pointer)) {
        throw std::invalid_argument(
            "GUI.Forms pointer settings are outside their ranges or enums");
    }
    if (!valid_caret_settings(settings.caret)) {
        throw std::invalid_argument(
            "GUI.Forms caret blink must be at most 10000 milliseconds, with a SettingOrigin");
    }
    if (settings.colour_scheme != ColourScheme::light && settings.colour_scheme != ColourScheme::dark) {
        throw std::invalid_argument("GUI.Forms color scheme is not a ColourScheme");
    }
}

PresentationSettings overridden_presentation(PresentationSettings settings,
                                             const PresentationOverrides& overrides) noexcept {
    if (overrides.text_scale.present()) {
        settings.text_scale = *overrides.text_scale.value();
    }
    if (overrides.high_contrast.present()) {
        settings.high_contrast = *overrides.high_contrast.value();
    }
    if (overrides.reduced_motion.present()) {
        settings.reduced_motion = *overrides.reduced_motion.value();
    }
    if (overrides.sound_enabled.present()) {
        settings.sound_enabled = *overrides.sound_enabled.value();
    }
    if (overrides.ambient_motion.present()) {
        settings.ambient_motion = *overrides.ambient_motion.value();
    }
    if (overrides.reduced_transparency.present()) {
        settings.reduced_transparency = *overrides.reduced_transparency.value();
    }
    if (overrides.show_diagnostics.present()) {
        settings.show_diagnostics = overrides.show_diagnostics;
    }
    if (overrides.colour_scheme.present()) {
        settings.colour_scheme = *overrides.colour_scheme.value();
    }
    return settings;
}

WindowOverrides& SurfaceRoot::edit_overrides() {
    if (!overrides_) {
        overrides_ = std::make_unique<WindowOverrides>();
    }
    return *overrides_;
}

void SurfaceRoot::release_empty_overrides() noexcept {
    if (overrides_ && (*overrides_).empty()) {
        overrides_.reset();
    }
}

const PresentationOverrides* SurfaceRoot::presentation_overrides() const noexcept {
    if (!overrides_ || (*overrides_).presentation.empty()) {
        return nullptr;
    }
    return &(*overrides_).presentation;
}

PresentationSettings SurfaceRoot::composed_presentation(const PresentationSettings& base,
                                                       const PresentationOverrides* program) const noexcept {
    PresentationSettings composed = base;
    if (program != nullptr) {
        composed = overridden_presentation(composed, *program);
    }
    composed = overridden_presentation(composed, session_presentation_);
    return composed;
}

namespace {

// A layer's fields are refused at the write when one is out of range: each
// is checked on settings known to be valid (a window's own), so the check
// decides nothing about what is shown.
void validate_presentation_layer(const PresentationSettings& valid, const PresentationOverrides& layer) {
    validate_presentation_settings(overridden_presentation(valid, layer));
}

// The segment's hook for an owed composition (Segment::owe_facts): a read
// of the surface facts composes through presentation_settings, under its
// phase rules (nothing composes off the root thread or inside a frame).
void compose_facts_of_root(const void* const owner) noexcept {
    static_cast<void>((*static_cast<const SurfaceRoot*>(owner)).presentation_settings());
}

} // namespace

void SurfaceRoot::owe_presentation() noexcept {
    // Recorded at the write; the layers are composed once, at the first read
    // or layout (compose_owed_presentation), however many writes came first,
    // and the consequences run at the frame's settle this wake asks for.
    presentation_owed_ = true;
    segment_.owe_facts(this, &compose_facts_of_root);
    request_paint_wake();
}

// Pure: the recorded layers' composition, the facts the controls read, a
// count. No handler runs and nothing is marked or dismissed, so any read may
// run it, a read inside a dispatch or a measure among them. The layers were
// checked at their writes (validate_presentation_layer and
// validate_presentation_settings), so the composition has no refusal.
void SurfaceRoot::compose_owed_presentation() const noexcept {
    if (!presentation_owed_) {
        return;
    }
    // The window's own state, not the caller's: it runs on a const read.
    SurfaceRoot& owner = const_cast<SurfaceRoot&>(*this);
    owner.presentation_owed_ = false;
    owner.segment_.clear_owed_facts();
    ++owner.presentation_compositions_;
    owner.presentation_settings_ = composed_presentation(presentation_base_, presentation_overrides());
    owner.publish_presentation();
    owner.publish_surface_facts();
}

// The settings in force, copied where other threads read them.
void SurfaceRoot::publish_presentation() noexcept {
    const gui_forms::detail::ProcessLock lock(presentation_mutex_);
    presentation_published_ = presentation_settings_;
}

PresentationSettings SurfaceRoot::presentation_settings() const noexcept {
    // Another thread's read (the root's settings shared with a worker)
    // touches none of the root thread's state: it copies what the root
    // published, under the lock it publishes under.
    if (stxlib::current_thread() != root_thread_) {
        const gui_forms::detail::ProcessLock lock(presentation_mutex_);
        const PresentationSettings published = presentation_published_;
        return published;
    }
    // A read inside a frame's own phases composes nothing: a frame sees one
    // composition throughout.
    const bool within_frame =
        presenting_now() || describing_now() || laying_out() || frame_phases_.within(detail::FramePhase::settling);
    if (presentation_owed_ && !within_frame) {
        compose_owed_presentation();
    }
    return presentation_settings_;
}

bool SurfaceRoot::settle_presentation_effects() {
    if (presenting_now() || describing_now() || laying_out() || frame_phases_.within(detail::FramePhase::settling)) {
        return true;
    }
    compose_owed_presentation();
    if (presentation_effected_ == presentation_settings_) {
        return true;
    }
    // Recorded first: a handler below that writes again owes another
    // composition, whose consequences the next settle runs.
    const PresentationSettings previous = presentation_effected_;
    presentation_effected_ = presentation_settings_;
    return run_presentation_effects(previous);
}

void SurfaceRoot::set_session_presentation(const PresentationOverrides& overrides) {
    require_root_thread("session presentation");
    validate_presentation_layer(presentation_base_, overrides);
    session_presentation_ = overrides;
    owe_presentation();
}

void SurfaceRoot::set_presentation_settings(PresentationSettings settings) {
    require_root_thread("presentation settings mutation");
    validate_presentation_settings(settings);
    // The host's fact stands whatever settings the application passes.
    settings.assistive_technology_active = compositor_state_.assistive_technology;
    presentation_base_ = settings;
    owe_presentation();
}

void SurfaceRoot::set_presentation_overrides(const PresentationOverrides& overrides) {
    require_root_thread("presentation overrides");
    validate_presentation_layer(presentation_base_, overrides);
    if (overrides.empty()) {
        if (overrides_) {
            (*overrides_).presentation = PresentationOverrides{};
        }
        release_empty_overrides();
    } else {
        edit_overrides().presentation = overrides;
    }
    owe_presentation();
}

void SurfaceRoot::set_host_presentation(PresentationSettings settings) {
    Application* const application = presenting_window_ == this ? (*presenting_window_).application_ : nullptr;
    if (application != nullptr) {
        (*application).set_presentation_settings(settings);
        return;
    }
    set_presentation_settings(settings);
}

// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
void SurfaceRoot::mark_text_class_readers(Control& control, std::uint8_t changed) {
    bool reads = false;
    for (std::size_t index = 0U; index < static_cast<std::size_t>(TextClass::count); ++index) {
        if ((changed & (1U << index)) != 0U && control.reads_text_class(static_cast<TextClass>(index))) {
            reads = true;
        }
    }
    if (reads) {
        mark_dirty(control, Dirty::measure | Dirty::arrange | Dirty::paint);
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (child) {
            mark_text_class_readers(*child, changed);
        }
    }
}

// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
void SurfaceRoot::record_media_readers(Control& control) {
    if (detail::ControlTreeAccess::record_media_change(control)) {
        // The switch's own kinds (style and paint), on the control's own
        // touch: the subtree style mark keeps that touch (apply_subtree_dirty)
        // and its settle decides the layout (settle_touch).
        mark_dirty(control, invalidation::style_only);
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(control)) {
        if (child) {
            record_media_readers(*child);
        }
    }
}

bool SurfaceRoot::apply_presentation(PresentationSettings settings) {
    presentation_settings_ = settings;
    publish_presentation();
    publish_surface_facts();
    return settle_presentation_effects();
}

// The consequences of `previous` giving way to the settings in force, run
// at the settle only (settle_presentation_effects).
bool SurfaceRoot::run_presentation_effects(const PresentationSettings& previous) {
    const PresentationSettings current = presentation_settings_;
    // The class factors (gui-study item 29), by class: a change re-measures
    // only the controls that read a changed class, after the rest.
    std::uint8_t classes_changed = 0U;
    for (std::size_t index = 0U; index < static_cast<std::size_t>(TextClass::count); ++index) {
        const TextClass text_class = static_cast<TextClass>(index);
        if (text_class_factor(previous.text_classes, text_class) !=
            text_class_factor(current.text_classes, text_class)) {
            classes_changed = static_cast<std::uint8_t>(classes_changed | (1U << index));
        }
    }
    const bool text_scale_changed =
        previous.text_scale != current.text_scale;
    const bool motion_reduced_now =
        current.reduced_motion && !previous.reduced_motion;
    const bool ambient_switched_off =
        !current.ambient_motion && previous.ambient_motion;
    const bool transparency_switched =
        current.reduced_transparency != previous.reduced_transparency;
    const bool scheme_switched = current.colour_scheme != previous.colour_scheme;
    const bool reader_switched =
        current.assistive_technology_active != previous.assistive_technology_active;
    // What draws (invalidation study C4): the text scale, high contrast,
    // the motion and transparency settings, the scheme and the smallest
    // content scale. The double-click time, the pointer and caret settings,
    // sound and whether an assistive technology is attached draw nothing: a
    // change of those alone marks no control.
    // What lays out: only the text scale (text measures again) and the
    // smallest content scale (contain decides sizes by it). The others are
    // resolved and drawn again, never laid out: the host's preferences
    // arrive while the user works, and a relayout per preference change is
    // the cost retained mode avoids. A scheme's theme, shown below, marks
    // what it changes itself; where the theme stays (one with both
    // variants, or none), a `prefers-color-scheme` rule may still give a
    // control another font, which its settle decides (record_media_readers).
    const bool layout_changed =
        text_scale_changed || current.minimum_content_scale != previous.minimum_content_scale;
    const bool drawing_changed =
        layout_changed || current.high_contrast != previous.high_contrast ||
        current.reduced_motion != previous.reduced_motion ||
        current.ambient_motion != previous.ambient_motion || transparency_switched ||
        current.show_diagnostics != previous.show_diagnostics ||
        scheme_switched;
    // Recorded before anything is marked for the new settings, so the record
    // keeps the answers of the scheme switched from (a read since the
    // composition finds kept answers until the marks below); a settle run
    // by a mark here (during a layout) already resolves for the new scheme. A
    // relayout below decides each control as it marks it.
    if (scheme_switched && !layout_changed && root_) {
        record_media_readers(*root_);
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                record_media_readers(*overlay_root);
            }
        }
    }
    // Transient overlays own geometry resolved for the opening text metrics.
    // A text-scale transition dismisses them deterministically; reopening
    // rebuilds rows, hit regions, focus scope, and screen-edge placement from
    // the new logical metrics (docs: "dismisses geometry-sensitive
    // transients"). A dialog, modal layer or backstage is not transient
    // (OverlayOptions::transient false): it is never closed here, and the
    // overlay marks below measure and lay it out again, keeping the user's
    // work. A transient opened under the metrics now in force (after the
    // write, before this settle) measured with them already and stays.
    if (text_scale_changed || classes_changed != 0U) {
        bool dismissed = true;
        while (dismissed) {
            dismissed = false;
            // Newest first; a close may close the overlays it owns, so the
            // list is searched again after each.
            for (std::size_t index = overlays_.size(); index > 0U; --index) {
                // index: index runs from overlays_.size() down to 1; the loop leaves at the first close.
                const std::shared_ptr<gui_forms::detail::OverlayAttachment> overlay = overlays_[index - 1U];
                if ((*overlay).transient() && !(*overlay).opened_under(current)) {
                    (*overlay).disconnect();
                    dismissed = true;
                    break;
                }
            }
        }
    }
    // A style-only mark (a scheme switch with them) measures no reader.
    if (classes_changed != 0U && !layout_changed) {
        mark_text_class_readers(*root_, classes_changed);
    }
    if (scheme_switched || current.high_contrast != previous.high_contrast) {
        // The window material paints the space between transparent
        // controls. No control's retained description owns those pixels,
        // even when the same theme supplies both variants.
        damage_backplane_readers(nullptr);
        add_damage_all_planes({0.0, 0.0, client_extent_.width(), client_extent_.height()});
    }
    if (drawing_changed) {
        const Dirty marked = layout_changed ? invalidation::conservative_subtree : invalidation::style_only;
        mark_subtree_dirty(*root_, marked);
        mark_draw_order_stale();
        for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
            if (const Control::Ptr overlay_root = (*overlay).overlay()) {
                mark_subtree_dirty(*overlay_root, marked);
            }
        }
    }
    // Reduced motion (GIVEN D2-1, design language §9.5): every value jumps
    // to its end at this settle, and later moves jump at once.
    if (motion_reduced_now) {
        motion_clock_.finish_all(MotionStepCause::reduced_motion);
    }
    // The application's motion switch (E7): ambient effects stop. Every
    // part repaints above, at its pose; one resuming is repainted too, and
    // its paint starts its effect again.
    if (ambient_switched_off) {
        motion_clock_.stop_ambient(false);
    }
    // Reduced transparency (stage T5, PLAN.md §4.5): glass draws flattened,
    // so every part that sampled the backplane is baked again.
    if (transparency_switched) {
        damage_backplane_readers(nullptr);
    }
    // Assistive technology holds a window's toast (item 12): its timer
    // stops or runs again before any handler sees the change.
    if (reader_switched) {
        note_window_toast_inputs(false);
    }
    // own token: call_out_caller() is this root's own cell, the presenting window's lifetime (of_window).
    if (!detail::call_out(call_out_caller(), presentation_changed_, presentation_settings_)) {
        return false;
    }
    // Nothing drawn reads the input settings: no backdrop, theme or band
    // follows them.
    if (!drawing_changed) {
        return true;
    }
    // High contrast and reduced transparency withdraw a backdrop (stage T5).
    if (!refresh_backdrop()) {
        return false;
    }
    // The theme for the new scheme: the application's where it has the
    // variant, else GUI.Forms' own (T4 theme variants). A handler above may
    // have changed the scheme again; the scheme in force decides.
    if (scheme_switched && resources_ && !show_theme(scheme_theme(followed_theme()))) {
        return false;
    }
    // The window's media changed: its rules may give another backdrop, or
    // another colour for a role in tint(). Where a theme shown above has
    // lowered it already, this changes nothing.
    if (!lower_theme_backdrop_chain()) {
        return false;
    }
    // High contrast, the scheme and the motion settings change the band.
    refresh_band();
    return true;
}

const Theme& SurfaceRoot::application_theme() const noexcept {
    if (!resources_) {
        return *detail::call_failing_fast("surface_root.default_theme", &default_theme);
    }
    const Theme& chosen = (*resources_).theme();
    return chosen;
}

std::shared_ptr<const Theme> SurfaceRoot::scheme_theme(const std::shared_ptr<const Theme>& application) {
    const ColourScheme scheme = presentation_settings_.colour_scheme;
    if ((*application).supports(scheme)) {
        theme_fallback_.reset();
        return application;
    }
    std::shared_ptr<const Theme> fallback = default_theme();
    theme_fallback_.set(ThemeFallback{.theme_id = std::string((*application).id()),
                                    .missing = scheme,
                                    .fallback_id = std::string((*fallback).id())});
    (*resources_).note_theme_variant_missing(*application, scheme);
    return fallback;
}

void SurfaceRoot::follow_host_colour_scheme(bool automatic) {
    if (!automatic || presentation_base_.colour_scheme == host_colour_scheme_) {
        return;
    }
    PresentationSettings settings = presentation_base_;
    settings.colour_scheme = host_colour_scheme_;
    set_host_presentation(settings);
}

const CompiledThemeRules* SurfaceRoot::user_theme_rules() const noexcept {
    const CompiledThemeRules* const rules = (*resources_).user_theme_rules();
    return rules;
}

void SurfaceRoot::set_theme(std::shared_ptr<const Theme> theme) {
    require_root_thread("theme mutation");
    if (!theme) {
        throw std::invalid_argument("window theme may not be null");
    }
    // Every window sharing the resources takes the theme, this one included.
    (*resources_).set_theme(std::move(theme));
}

void SurfaceRoot::apply_theme(const std::shared_ptr<const Theme>& theme) {
    // A public entry (stage C, 2.5: the check its subtree mark made).
    require_root_thread("theme application");
    // A window showing its own theme keeps it.
    if (overrides_ && (*overrides_).theme) {
        return;
    }
    // Last: a theme_changed handler may destroy the window.
    static_cast<void>(show_theme(scheme_theme(theme)));
}

std::shared_ptr<const Theme> SurfaceRoot::followed_theme() const {
    if (overrides_ && (*overrides_).theme) {
        return (*overrides_).theme;
    }
    const std::shared_ptr<const Theme> shared = (*resources_).theme_ptr();
    return shared;
}

void SurfaceRoot::set_theme_override(std::shared_ptr<const Theme> theme) {
    require_root_thread("theme override");
    if (theme) {
        edit_overrides().theme = std::move(theme);
    } else if (overrides_) {
        (*overrides_).theme = nullptr;
        release_empty_overrides();
    }
    // The header's theme choice follows at once (stage C, 2.8).
    publish_surface_facts();
    if (!resources_) {
        return;
    }
    // Last: a theme_changed handler may destroy the window.
    static_cast<void>(show_theme(scheme_theme(followed_theme())));
}

bool SurfaceRoot::show_theme(const std::shared_ptr<const Theme>& shown) {
    if (theme_ == shown) {
        return true;
    }
    theme_ = shown;
    // Composite looks are compiled for the new theme here, before anything
    // resolves them (detail::CompositeLook::prepare).
    if (root_) {
        detail::ControlTreeAccess::prepare_composite_looks(*root_);
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            detail::ControlTreeAccess::prepare_composite_looks(*overlay_root);
        }
    }
    // Another theme draws parts differently: no cached part raster is
    // current.
    engine_parts_.invalidate_rasters();
    // The window's backplane material may differ (E9-B).
    damage_backplane_readers(nullptr);
    // The new theme's window backdrop chain first: the request below is
    // implied by it.
    if (!lower_theme_backdrop_chain()) {
        return false;
    }
    // The new theme's `window` band rule.
    refresh_band();
    // A window following its theme's backdrop request takes the new
    // theme's, and its grant is resolved again before theme_changed is
    // raised, so handlers see the grant the theme brings.
    if (!application_backdrop_request_) {
        backdrop_request_ = implied_backdrop_request();
        if (!refresh_backdrop()) {
            return false;
        }
    }
    // Themes include structural spacing/geometry/type tokens as well as paint
    // recipes, so replacement must remeasure and re-hit-test inherited content.
    mark_subtree_dirty(*root_, invalidation::conservative_subtree);
    mark_draw_order_stale();
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root,
                               Dirty::paint | Dirty::semantics);
        }
    }
    // Held here: a handler that sets another theme replaces theme_, which
    // can release this theme while later handlers of this emission still
    // read it. They see this theme, after the handlers of the nested
    // emission have seen the newer one.
    const std::shared_ptr<const Theme> emitted = theme_;
    const bool survived = detail::call_out(call_out_caller(), theme_changed_, *emitted);
    return survived;
}

const HostHighContrast* SurfaceRoot::shown_host_high_contrast() const noexcept {
    if (!presentation_settings_.high_contrast || !resources_ || !theme_) {
        return nullptr;
    }
    const HostHighContrast* const host = (*resources_).host_high_contrast(*theme_);
    return host;
}

void SurfaceRoot::show_host_high_contrast() {
    // The host's high-contrast palette changed (a contrast theme chosen,
    // edited or left): recorded here, applied at the settle
    // (apply_host_high_contrast), which makes the theme's records in the
    // new palette the ones in force before any part resolves. Each part
    // resolves again (the style mark clears the kept resolutions, whose
    // contexts named the old records) and is drawn again. Nothing is laid
    // out again: the palette changes colours only.
    host_high_contrast_changed_ = true;
    engine_parts_.invalidate_rasters();
    damage_backplane_readers(nullptr);
    refresh_band();
    if (root_) {
        mark_subtree_dirty(*root_, Dirty::style | Dirty::paint);
    }
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root, Dirty::style | Dirty::paint);
        }
    }
}

void SurfaceRoot::apply_host_high_contrast() {
    if (!host_high_contrast_changed_) {
        return;
    }
    host_high_contrast_changed_ = false;
    // The window's theme takes the records of the palette the resources
    // hold now, or none; a theme override's takes them as its controls'
    // contexts ask (Control::visual_context), in this settle too, since
    // every part was marked.
    if (resources_ && theme_) {
        static_cast<void>((*resources_).host_high_contrast(*theme_));
    }
}

void SurfaceRoot::report_frame_moved() {
    require_root_thread("frame report");
    detail::call_out_last(frame_moved_);
}

void SurfaceRoot::announce_menu_opening() {
    require_root_thread("menu opening");
    detail::call_out_last(menu_opening_);
}

void SurfaceRoot::set_active(bool active) {
    require_root_thread("activation mutation");
    if (active_ == active) {
        return;
    }
    if (!active && host_services_ != nullptr) { (*host_services_).revoke_cursor_interaction(); }
    // Deactivation gives a relative pointer back first (relative_pointer.hpp);
    // its ended handler may close and destroy this window.
    const detail::CallOutCaller caller = call_out_caller();
    if (!active) {
        static_cast<void>(end_relative_pointer(RelativePointerEnd::deactivated));
    }
    if (!caller.survived()) {
        return;
    }
    // Keys and buttons released while the window was inactive never reach
    // it: forget them, raising the held keys' releases (key_events.hpp).
    if (!active && interaction_) {
        const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
        Window* const presenting = (*lifetime).window;
        release_held_keys();
        if ((*lifetime).window != presenting) {
            return;
        }
    }
    active_ = active;
    publish_surface_facts();
    // A modal window over this one (or the platform taking the keyboard)
    // ends the pointer sequences in progress (input order rule 5).
    if (!active) {
        break_pointer_sequences();
    }
    // A drag does not survive the window's deactivation (DK's rule).
    if (!active && drag_engine_) {
        // The drag's end calls its client, whose change event may close
        // and destroy this window: nothing of it is read after that.
        const std::shared_ptr<detail::WindowLifetime> lifetime = lifetime_;
        Window* const presenting = (*lifetime).window;
        (*drag_engine_).cancel(DragEnd::deactivated);
        if ((*lifetime).window != presenting) {
            return;
        }
    }
    // The window's backplane material follows activation (E9-B).
    damage_backplane_readers(nullptr);
    // States only (stage C, 2.6): a following control may present a
    // remembered variant written under the new activity.
    mark_subtree_dirty(*root_, Dirty::paint | Dirty::semantics, detail::tracker::StateOnlyMark::activity);
    for (const std::shared_ptr<gui_forms::detail::OverlayAttachment>& overlay : overlays_) {
        if (const Control::Ptr overlay_root = (*overlay).overlay()) {
            mark_subtree_dirty(*overlay_root, Dirty::paint | Dirty::semantics,
                               detail::tracker::StateOnlyMark::activity);
        }
    }
    // An inactive window holds its toast's duration (WCAG 2.2.1).
    note_window_toast_inputs(false);
    if (!detail::call_out(call_out_caller(), active_changed_, active_)) {
        return;
    }
    // Reactivated (a modal window over it closed, or the platform gave it
    // back the keyboard): its last focused control takes focus again.
    if (active && active_ && root_) {
        static_cast<void>(restore_focus());
    }
}

// Nothing a control shows depends on the key map yet (no control displays a
// command's keys), so changing it invalidates nothing.
namespace {

// The PC convention, read by a window holding no table and joined to no
// application. Made once; never changed.
// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldPcKeyBindings = gui_forms::detail::ProcessStatic<const KeyBindings>;
static_assert(std::is_trivially_destructible_v<HeldPcKeyBindings>);

const KeyBindings* make_pc_key_bindings() {
    static const HeldPcKeyBindings held{};
    return &held.get();
}

// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldNoKeyBindings = gui_forms::detail::ProcessStatic<const std::shared_ptr<KeyBindings>>;
static_assert(std::is_trivially_destructible_v<HeldNoKeyBindings>);

const std::shared_ptr<KeyBindings>* make_no_key_bindings() {
    static const HeldNoKeyBindings held{};
    return &held.get();
}

// Built once behind the fail-fast gate: the getters reading them are
// noexcept, and running out of memory here is a defect.
const KeyBindings& pc_key_bindings() noexcept {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const KeyBindings* const convention =
        detail::call_failing_fast("surface_root.pc_key_bindings", &make_pc_key_bindings);
    return *convention;
}

// The null table key_bindings() names for a window reading the convention.
const std::shared_ptr<KeyBindings>& no_key_bindings() noexcept {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const std::shared_ptr<KeyBindings>* const none =
        detail::call_failing_fast("surface_root.no_key_bindings", &make_no_key_bindings);
    return *none;
}

} // namespace

const KeyMap& SurfaceRoot::key_map() const noexcept {
    if (overrides_ && (*overrides_).key_bindings) {
        return (*(*overrides_).key_bindings).map();
    }
    if (inherited_key_bindings_) {
        return (*inherited_key_bindings_).map();
    }
    return pc_key_bindings().map();
}

const std::shared_ptr<KeyBindings>& SurfaceRoot::key_bindings() const noexcept {
    if (overrides_ && (*overrides_).key_bindings) {
        return (*overrides_).key_bindings;
    }
    if (inherited_key_bindings_) {
        return inherited_key_bindings_;
    }
    return no_key_bindings();
}

KeyBindings& SurfaceRoot::held_key_bindings() {
    if (overrides_ && (*overrides_).key_bindings) {
        return *(*overrides_).key_bindings;
    }
    if (inherited_key_bindings_) {
        return *inherited_key_bindings_;
    }
    WindowOverrides& overrides = edit_overrides();
    overrides.key_bindings = gui_forms::detail::make_library_shared<KeyBindings>();
    return *overrides.key_bindings;
}

std::shared_ptr<KeyBindings> SurfaceRoot::share_key_bindings() {
    require_root_thread("key binding sharing");
    static_cast<void>(held_key_bindings());
    std::shared_ptr<KeyBindings> shared = key_bindings();
    return shared;
}

void SurfaceRoot::set_key_bindings(std::shared_ptr<KeyBindings> bindings) {
    require_root_thread("key binding mutation");
    if (!bindings) {
        throw std::invalid_argument("GUI.Forms window key bindings may not be null");
    }
    // Sharing the application's table, which the window reads already,
    // stores nothing.
    const bool held = overrides_ && (*overrides_).key_bindings;
    if (!held && bindings == inherited_key_bindings_) {
        return;
    }
    edit_overrides().key_bindings = std::move(bindings);
}

void SurfaceRoot::rebind_key_command(KeyCommand command, KeyBinding binding) {
    require_root_thread("key binding mutation");
    const bool held = overrides_ && (*overrides_).key_bindings;
    if (held) {
        (*(*overrides_).key_bindings).rebind(command, binding);
        return;
    }
    // A window-local rebinding: the table it read, copied, then changed;
    // refused, the copy is dropped and nothing is stored.
    const KeyBindings& read = inherited_key_bindings_ ? *inherited_key_bindings_ : pc_key_bindings();
    std::shared_ptr<KeyBindings> local = read.copy_bindings();
    (*local).rebind(command, binding);
    edit_overrides().key_bindings = std::move(local);
}

void SurfaceRoot::restore_key_command(KeyCommand command) {
    require_root_thread("key binding mutation");
    const bool held = overrides_ && (*overrides_).key_bindings;
    if (held) {
        (*(*overrides_).key_bindings).restore(command);
        return;
    }
    const KeyBindings& read = inherited_key_bindings_ ? *inherited_key_bindings_ : pc_key_bindings();
    std::shared_ptr<KeyBindings> local = read.copy_bindings();
    (*local).restore(command);
    edit_overrides().key_bindings = std::move(local);
}

void SurfaceRoot::clear_key_bindings() {
    require_root_thread("key binding mutation");
    if (!overrides_) {
        return;
    }
    (*overrides_).key_bindings = nullptr;
    release_empty_overrides();
}

void SurfaceRoot::set_hit_slop(bool enabled) {
    require_root_thread("hit slop");
    if (hit_slop_requested_ == enabled) {
        return;
    }
    // Recorded here, applied at the settle (apply_hit_slop): the seams'
    // hit bands are laid out by their containers' arrange, and every other
    // site reads the setting when it hit-tests, so the tree is arranged and
    // hit-tested again. Nothing is measured or painted again.
    hit_slop_requested_ = enabled;
    if (root_) {
        mark_subtree_dirty(*root_, Dirty::arrange | Dirty::hit_test);
    }
}

void SurfaceRoot::apply_hit_slop() noexcept {
    hit_slop_ = hit_slop_requested_;
}

void SurfaceRoot::set_text_scale(double text_scale) {
    PresentationSettings settings = presentation_base_;
    settings.text_scale = text_scale;
    set_presentation_settings(settings);
}

UpdateScope SurfaceRoot::begin_update() {
    require_root_thread("update scope");
    ++update_depth_;
    metrics_.enter_update_scope();
    return UpdateScope(*this);
}

void SurfaceRoot::perform_layout() {
    require_root_thread("layout");
    // An asked-for layout is a settle: an owed presentation's consequences
    // run first. A window a handler closed is not touched again.
    if (!settle_presentation_effects()) {
        return;
    }
    ensure_layout(false);
}

void SurfaceRoot::flush() {
    require_root_thread("flush");
    // A flush is a settle, as perform_layout: an owed presentation's
    // consequences run first.
    if (!settle_presentation_effects()) {
        return;
    }
    ensure_layout(false);
}
void SurfaceRoot::leave_update_scope() {
    require_root_thread("update scope close");
    if (update_depth_ == 0) {
        throw std::logic_error("GUI.Forms update scope underflow");
    }
    --update_depth_;
    metrics_.leave_update_scope();
    flush_if_outermost();
}

void SurfaceRoot::flush_if_outermost() {
    if (update_depth_ == 0) {
        ensure_layout(false);
    }
}
} // namespace gui_forms

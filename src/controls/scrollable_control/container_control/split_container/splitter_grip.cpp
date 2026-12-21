#include "splitter_grip.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms {

namespace {

constexpr double expanded_actuator_width = 12.0;
constexpr double expanded_actuator_extent = 42.0;
constexpr double near_actuator_width = 9.0;
constexpr double near_actuator_extent = 34.0;
constexpr double rest_actuator_width = 7.0;
constexpr double rest_actuator_extent = 28.0;
constexpr Point engaged_shadow_offset{0.0, 2.0};
constexpr double engaged_shadow_blur = 3.0;
constexpr double engaged_shadow_reach = engaged_shadow_blur * 3.0;
// The dotted grip: the grip_dots mark's two-unit dots on a four-unit pitch,
// one column (row) on the seam's centre line. A seam without a collapse tab
// has one run of five dots at its middle; one with a tab has a run of three
// either side, clear of the tab at its engaged extent.
constexpr double grip_dot_pitch = 4.0;
constexpr double grip_dot_cross = 3.0;
constexpr double grip_dots_alone = 5.0;
constexpr double grip_dots_flanking = 3.0;
constexpr double grip_dots_tab_gap = 4.0;

// A run of `dots` dots: its extent along the seam.
constexpr double grip_run_extent(const double dots) noexcept {
    return grip_dot_pitch * dots - 1.0;
}

// A run of dots `extent` long from `start` along the seam, its column
// (row) at `cross`.
Rect grip_run(const bool vertical, const double cross, const double start, const double extent) noexcept {
    const Rect run = vertical ? Rect{cross, start, grip_dot_cross, extent}
                              : Rect{start, cross, extent, grip_dot_cross};
    return run;
}

AnimationSpec seam_transition_spec(FrameInterval duration) {
    AnimationSpec specification;
    specification.duration = duration;
    specification.easing = EasingCurve::ease_out;
    return specification;
}

} // namespace

SplitterGrip::SplitterGrip(StableId stable_id)
    : Control(std::move(stable_id)),
      transition_timeline_(seam_transition_spec(transition_duration_)) {
    focusable = true;
}

void SplitterGrip::set_orientation(Orientation orientation) {
    if (orientation_ == orientation) {
        return;
    }
    orientation_ = orientation;
    cursor = stxlib::Optional<CursorKind>::of(orientation == Orientation::vertical ? CursorKind::resize_horizontal
                                                                   : CursorKind::resize_vertical);
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
}

void SplitterGrip::set_visible_geometry(double origin, double width) {
    if (visible_origin_ == origin && visible_width_ == width) {
        return;
    }
    visible_origin_ = origin;
    visible_width_ = width;
    invalidate(Dirty::paint);
    note_owner_states();
}

void SplitterGrip::set_collapse_appearance(SplitFixedPanel panel,
                                            bool collapsed) {
    if (collapse_panel_ == panel && collapsed_ == collapsed) {
        return;
    }
    collapse_panel_ = panel;
    collapsed_ = collapsed;
    invalidate(Dirty::paint | Dirty::semantics | Dirty::accessibility);
    note_owner_states();
}

void SplitterGrip::set_dragging(const bool dragging) {
    const Hold next = dragging ? Hold::dragging : (hold_ == Hold::dragging ? Hold::none : hold_);
    if (hold_ == next) {
        return;
    }
    hold_ = next;
    retarget_transition();
    invalidate(Dirty::paint);
    note_owner_states();
}

void SplitterGrip::set_actuator_pressed(const bool pressed) {
    const Hold next = pressed ? Hold::actuator_pressed : (hold_ == Hold::actuator_pressed ? Hold::none : hold_);
    if (hold_ == next) {
        return;
    }
    hold_ = next;
    retarget_transition();
    invalidate(Dirty::paint);
}

void SplitterGrip::set_transition_duration(FrameInterval duration) {
    require_mutable();
    if (duration < FrameInterval::zero() ||
        duration > std::chrono::milliseconds(1000)) {
        throw std::invalid_argument(
            "split seam transition duration must be between zero and 1000 milliseconds");
    }
    if (transition_duration_ == duration) {
        return;
    }
    transition_duration_ = duration;
    if (duration == FrameInterval::zero()) {
        complete_transition();
        invalidate(Dirty::paint);
        return;
    }
    transition_timeline_.set_specification(seam_transition_spec(duration));
    if (transition_active_) {
        transition_from_ = presented_actuator_;
        transition_progress_ = 0.0;
        transition_timeline_.start(FrameClock::now());
        update_transition_registration();
    }
}

void SplitterGrip::reset_interaction() noexcept {
    reach_ = Reach::away;
    hold_ = Hold::none;
    focused_ = false;
    transition_frames_.stop();
    transition_active_ = false;
    transition_progress_ = 1.0;
    transition_to_ = target_actuator_size();
    transition_from_ = transition_to_;
    presented_actuator_ = transition_to_;
}

SplitSeamState SplitterGrip::seam_state() const noexcept {
    if (!effectively_enabled()) {
        return SplitSeamState::disabled;
    }
    // A drag on the drag engine: a pointer drag holds the capture, a keyboard
    // drag none; the engine ends either (end_drag clears the hold) when the
    // capture is lost.
    if (hold_ == Hold::dragging) {
        return SplitSeamState::dragging;
    }
    if (focused_) {
        return SplitSeamState::focused;
    }
    if (reach_ == Reach::over) {
        return SplitSeamState::hot;
    }
    if (reach_ == Reach::near) {
        return SplitSeamState::nearby;
    }
    if (collapsed_) {
        return SplitSeamState::collapsed;
    }
    return SplitSeamState::idle;
}

void SplitterGrip::note_owner_states() {
    // Only a SplitContainer makes a grip; its friendship opens invalidate_states.
    if (const Control::Ptr owner = parent()) {
        static_cast<SplitContainer&>(*owner).invalidate_states();
    }
}

void SplitterGrip::arrange(const Rect final_bounds) {
    const bool had_actuator = !actuator_bounds().empty();
    Control::arrange(final_bounds);
    if (!actuator_bounds().empty() != had_actuator) {
        note_owner_states();
    }
}

Rect SplitterGrip::actuator_bounds() const noexcept {
    return actuator_bounds(presented_actuator_.width,
                           presented_actuator_.height);
}

Insets SplitterGrip::visual_outsets() const noexcept {
    // Theme and renderer damage law conservatively treats an outer shadow as
    // blur*3 plus its offset. Declare the union of that envelope and the
    // engaged actuator without widening layout or hit testing.
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    const Rect tab = actuator_bounds(expanded_actuator_width,
                                     expanded_actuator_extent);
    const Rect shadow{
        tab.x + engaged_shadow_offset.x - engaged_shadow_reach,
        tab.y + engaged_shadow_offset.y - engaged_shadow_reach,
        tab.width + engaged_shadow_reach * 2.0,
        tab.height + engaged_shadow_reach * 2.0};
    const double left = std::min(tab.x, shadow.x);
    const double top = std::min(tab.y, shadow.y);
    const double right = std::max(tab.x + tab.width,
                                  shadow.x + shadow.width);
    const double bottom = std::max(tab.y + tab.height,
                                   shadow.y + shadow.height);
    return {std::max(0.0, -left), std::max(0.0, -top),
            std::max(0.0, right - bounds.width),
            std::max(0.0, bottom - bounds.height)};
}

bool SplitterGrip::begin_keyboard_drag() {
    const Control::Ptr owner = parent();
    if (!owner) {
        return false;
    }
    const bool started = (*owner).begin_keyboard_drag();
    return started;
}

void SplitterGrip::handle_pointer(PointerEvent& event) {
    if (event.action != PointerAction::enter &&
        event.action != PointerAction::move &&
        event.action != PointerAction::leave) {
        return;
    }
    const bool near = event.action != PointerAction::leave;
    const Reach reach = !near ? Reach::away : point_in_proximity(event.position) ? Reach::over : Reach::near;
    if (reach_ == reach) {
        return;
    }
    reach_ = reach;
    retarget_transition();
    invalidate(Dirty::paint);
    note_owner_states();
}

// The mouse raisers hand the target phase to handle_pointer, whose
// handling predates the raisers and reads the routed form.
void SplitterGrip::on_mouse_down(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_down(arguments);
}

void SplitterGrip::on_mouse_up(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_up(arguments);
}

void SplitterGrip::on_mouse_move(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_move(arguments);
}

void SplitterGrip::on_mouse_wheel(MouseEventArgs& arguments) {
    PointerEvent event = pointer_event_of(arguments);
    handle_pointer(event);
    arguments.handled = event.handled;
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_wheel(arguments);
}

void SplitterGrip::on_mouse_leave() {
    PointerEvent leave{};
    leave.action = PointerAction::leave;
    handle_pointer(leave);
    if (!is_alive()) {
        return;
    }
    Control::on_mouse_leave();
}

void SplitterGrip::on_focus_changed(bool focused) {
    focused_ = focused;
    retarget_transition();
    invalidate(invalidation::focus);
    note_owner_states();
}

void SplitterGrip::on_focus_cue_changed(bool) {
    if (!focused_) {
        return;
    }
    retarget_transition();
    invalidate(invalidation::focus);
}

Size SplitterGrip::target_actuator_size() const noexcept {
    // The owner publishes pressed/dragging immediately before capture in the
    // same routed event. Geometry may retarget from those retained flags; the
    // painted engaged state still requires actual capture below.
    const bool focus_cue = focused_ && surface_focus_cue_visible();
    if (reach_ == Reach::over || hold_ != Hold::none || focus_cue) {
        return {expanded_actuator_width, expanded_actuator_extent};
    }
    if (reach_ == Reach::near) {
        return {near_actuator_width, near_actuator_extent};
    }
    return {rest_actuator_width, rest_actuator_extent};
}

void SplitterGrip::complete_transition() noexcept {
    transition_frames_.stop();
    transition_active_ = false;
    transition_progress_ = 1.0;
    presented_actuator_ = transition_to_;
    transition_from_ = transition_to_;
}

void SplitterGrip::update_transition_registration() {
    transition_frames_.stop();
    if (!transition_active_ || window() == nullptr) {
        return;
    }
    const std::shared_ptr<SplitterGrip> self =
        std::static_pointer_cast<SplitterGrip>(shared_from_this());
    transition_frames_.start_every_frame(*this, TransitionTick{self});
}

AnimationTickResult SplitterGrip::TransitionTick::operator()(FrameTime now) const {
    const std::shared_ptr<SplitterGrip> live = grip.lock();
    const AnimationTickResult result = live
        ? (*live).on_transition_tick(now) : AnimationTickResult::unchanged;
    return result;
}

AnimationTickResult SplitterGrip::on_transition_tick(FrameTime now) {
    // The actuator's stroke reaches half a pixel outside its bounds.
    const Rect before = actuator_bounds();
    advance_animation(now);
    const Rect after = actuator_bounds();
    const Rect moved = Rect::united(before, after);
    invalidate({moved.x - 1.0, moved.y - 1.0, moved.width + 2.0, moved.height + 2.0});
    return AnimationTickResult::damaged;
}

void SplitterGrip::retarget_transition() {
    const Size target = target_actuator_size();
    if (target == transition_to_ && transition_active_) {
        return;
    }
    transition_from_ = presented_actuator_;
    transition_to_ = target;
    const bool reduced = surface_presentation().reduced_motion;
    if (transition_from_ == transition_to_ || window() == nullptr || reduced ||
        transition_duration_ == FrameInterval::zero()) {
        complete_transition();
        return;
    }
    transition_progress_ = 0.0;
    transition_active_ = true;
    transition_timeline_.start(FrameClock::now());
    update_transition_registration();
}

void SplitterGrip::on_attached_to_window() {
    Control::on_attached_to_window();
    transition_to_ = target_actuator_size();
    transition_from_ = transition_to_;
    presented_actuator_ = transition_to_;
    transition_progress_ = 1.0;
    transition_active_ = false;
}

void SplitterGrip::on_attachment_committed() noexcept {
    Control::on_attachment_committed();
    // The topmost ancestor is the surface's root, whose pointer preview
    // sees every pointer event outside overlays: over the panels, leaving
    // them and leaving the window. Found through parent links (noexcept);
    // a grip with no parent is not under a root.
    Control::Ptr root = parent();
    if (!root) {
        return;
    }
    while (const Control::Ptr above = (*root).parent()) {
        root = above;
    }
    if (observed_root_.lock() == root) {
        return;
    }
    root_pointer_.disconnect();
    observed_root_.reset();
    pointer_.reset();
    // The subscription allocates; without it the dots stay hidden, as at
    // rest.
    try {
        root_pointer_ = (*root).pointer_preview_observed().subscribe(
            *this, Delegate<const PointerEvent&>::bind<SplitterGrip, &SplitterGrip::on_root_pointer>(*this));
    } catch (const std::bad_alloc&) {
        return;
    } catch (const std::length_error&) {
        return;
    } catch (const std::overflow_error&) {
        // The component's revocation order is spent: no subscription, as above.
        return;
    }
    observed_root_ = root;
}

void SplitterGrip::on_detached_from_window() noexcept {
    transition_frames_.stop();
    transition_active_ = false;
    root_pointer_.disconnect();
    observed_root_.reset();
    pointer_.reset();
    Control::on_detached_from_window();
}

void SplitterGrip::on_root_pointer(const PointerEvent& event) {
    // The root also sees moves over other pages. The old seam bounds
    // on an unshown page must never attract a proximity highlight.
    if (!effectively_visible()) {
        pointer_.reset();
        return;
    }
    if (event.action == PointerAction::wheel) {
        return;
    }
    stxlib::Optional<Point> next{};
    if (event.action != PointerAction::leave) {
        next = hit_point_from_window(event.position);
    }
    if (next == pointer_) {
        return;
    }
    // Recorded, and the dots marked when the pointer was or is within
    // reach; their opacity is decided when they are painted.
    const double reach = grip_reach();
    const stxlib::Optional<double> before = pointer_seam_distance(pointer_);
    const stxlib::Optional<double> after = pointer_seam_distance(next);
    pointer_ = next;
    const bool was_near = before.present() && *before.value() < reach;
    const bool is_near = after.present() && *after.value() < reach;
    if (!was_near && !is_near) {
        return;
    }
    Rect runs[2]{};
    const std::size_t count = grip_dot_runs(runs);
    for (std::size_t run = 0; run < count; ++run) {
        invalidate({runs[run].x - 1.0, runs[run].y - 1.0, runs[run].width + 2.0, runs[run].height + 2.0});
    }
}

double SplitterGrip::grip_reach() const noexcept {
    const double reach = product::structure(*this).geometry.splitter_grip_reach;
    return reach;
}

stxlib::Optional<double> SplitterGrip::pointer_seam_distance(
    const stxlib::Optional<Point>& local) const noexcept {
    if (local.absent()) {
        return stxlib::Optional<double>::none();
    }
    const Point point = *local.value();
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    // The seam runs the grip's whole length; across it, the visible band.
    Rect seam{};
    if (orientation_ == Orientation::vertical) {
        seam = {visible_origin_, 0.0, visible_width_, bounds.height};
    } else {
        seam = {0.0, visible_origin_, bounds.width, visible_width_};
    }
    const double dx = std::max({seam.x - point.x, 0.0, point.x - (seam.x + seam.width)});
    const double dy = std::max({seam.y - point.y, 0.0, point.y - (seam.y + seam.height)});
    return stxlib::Optional<double>::of(std::sqrt(dx * dx + dy * dy));
}

std::size_t SplitterGrip::grip_dot_runs(Rect (&runs)[2]) const noexcept {
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    const bool vertical = orientation_ == Orientation::vertical;
    const double length = vertical ? bounds.height : bounds.width;
    const double middle = std::floor(length * 0.5);
    // Two of the column's three units lie on the dots (the mark insets one).
    const double cross = std::floor(visible_origin_ + visible_width_ * 0.5) - 2.0;
    if (collapse_panel_ == SplitFixedPanel::none) {
        const double extent = grip_run_extent(grip_dots_alone);
        if (extent > length) {
            return 0U;
        }
        runs[0] = grip_run(vertical, cross, std::floor(middle - extent * 0.5), extent);
        return 1U;
    }
    const double extent = grip_run_extent(grip_dots_flanking);
    const double clear = std::ceil(expanded_actuator_extent * 0.5) + grip_dots_tab_gap;
    if (middle - clear - extent < 0.0 || middle + clear + extent > length) {
        return 0U;
    }
    runs[0] = grip_run(vertical, cross, middle - clear - extent, extent);
    runs[1] = grip_run(vertical, cross, middle + clear, extent);
    return 2U;
}

double SplitterGrip::grip_dot_opacity() const noexcept {
    const SplitSeamState state = seam_state();
    if (state == SplitSeamState::disabled) {
        return 0.0;
    }
    if (state == SplitSeamState::dragging ||
        (state == SplitSeamState::focused && surface_focus_cue_visible())) {
        return 1.0;
    }
    const double reach = grip_reach();
    const stxlib::Optional<double> distance = pointer_seam_distance(pointer_);
    if (distance.absent() || !(reach > 0.0)) {
        return 0.0;
    }
    // Smoothstep from the reach to the seam: no edge where the dots appear.
    const double closeness = std::clamp(1.0 - *distance.value() / reach, 0.0, 1.0);
    return closeness * closeness * (3.0 - 2.0 * closeness);
}

void SplitterGrip::paint_grip_dots(Painter& painter, const AnatomyStateSet& states) {
    const double opacity = grip_dot_opacity();
    if (!(opacity > 0.0)) {
        return;
    }
    Rect runs[2]{};
    const std::size_t count = grip_dot_runs(runs);
    if (count == 0U) {
        return;
    }
    PartPaint dots;
    dots.family = ControlVisualRole::panel;
    dots.role = PartRole::grip;
    dots.mark = PartMark::grip_dots;
    dots.states = states;
    const Rect group = count == 1U ? runs[0] : Rect::united(runs[0], runs[1]);
    const bool fading = opacity < 1.0;
    if (fading) {
        painter.begin_group(PaintGroup{.bounds = group, .opacity = opacity});
    }
    static constexpr std::string_view run_names[2]{"before", "after"};
    for (std::size_t run = 0; run < count; ++run) {
        dots.bounds = runs[run];
        dots.key.set(PartKey{"grip_dots", count == 1U ? std::string_view{} : run_names[run], {}});
        paint_part(painter, *this, dots);
    }
    if (fading) {
        painter.end_group();
    }
}

void SplitterGrip::advance_animation(FrameTime now) {
    if (!transition_active_) {
        return;
    }
    if (surface_presentation().reduced_motion) {
        complete_transition();
        invalidate(Dirty::paint);
        return;
    }
    const AnimationSample sample = transition_timeline_.sample(now);
    transition_progress_ = std::clamp(sample.progress, 0.0, 1.0);
    presented_actuator_ = {
        transition_from_.width +
            (transition_to_.width - transition_from_.width) * transition_progress_,
        transition_from_.height +
            (transition_to_.height - transition_from_.height) * transition_progress_};
    if (sample.finished) {
        complete_transition();
    }
    // The transition timer's tick damages the actuator's old and new place.
}

bool SplitterGrip::engaged() const noexcept {
    return reach_ == Reach::over || hold_ == Hold::dragging ||
        (hold_ == Hold::actuator_pressed && has_pointer_capture()) ||
        (focused_ && surface_focus_cue_visible());
}

Rect SplitterGrip::actuator_bounds(double cross_extent,
                                   double axis_extent) const noexcept {
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    const double seam_center = visible_origin_ + visible_width_ * 0.5;
    if (orientation_ == Orientation::vertical) {
        const double height = std::min(axis_extent, bounds.height);
        return {seam_center - cross_extent * 0.5,
                std::max(0.0, (bounds.height - height) * 0.5),
                cross_extent, height};
    }
    const double width = std::min(axis_extent, bounds.width);
    return {std::max(0.0, (bounds.width - width) * 0.5),
            seam_center - cross_extent * 0.5, width, cross_extent};
}

bool SplitterGrip::point_in_proximity(const Point window_point) const noexcept {
    const stxlib::Optional<Point> mapped = hit_point_from_window(window_point);
    if (mapped.absent()) {
        return false;
    }
    const Point local = (*mapped.value());
    return actuator_bounds(expanded_actuator_width,
                           expanded_actuator_extent).contains(local);
}

void SplitterGrip::on_paint(Painter& painter, Rect) {
    transition_frames_.note_painted();
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width,
                      committed_arranged_bounds().height};
    // The seam's band and the collapse tab with its arrow are parts the
    // theme's engine draws: the band a panel face, pressed while dragged; the
    // tab a button's actuator, hot while engaged and pressed while dragged;
    // both disabled with the seam.
    const SplitSeamState state = seam_state();
    const bool disabled = state == SplitSeamState::disabled;
    const bool dragging = state == SplitSeamState::dragging;
    AnatomyStateSet states{};
    if (disabled) {
        states.insert(AnatomyState::disabled);
    }
    if (dragging) {
        states.insert(AnatomyState::pressed);
    }
    PartPaint band;
    band.family = ControlVisualRole::panel;
    band.role = PartRole::face;
    band.states = states;
    band.corner_radius.set(0.0);
    if (orientation_ == Orientation::vertical) {
        const double width = std::min(visible_width_, bounds.width);
        const double x = std::clamp(visible_origin_, 0.0,
                                    std::max(0.0, bounds.width - width));
        band.bounds = {x, 0.0, width, bounds.height};
    } else {
        const double height = std::min(visible_width_, bounds.height);
        const double y = std::clamp(visible_origin_, 0.0,
                                    std::max(0.0, bounds.height - height));
        band.bounds = {0.0, y, bounds.width, height};
    }
    // A band narrower than 2 px is a hairline: its face is the whole line,
    // and an edge stroke would draw over it.
    const double thickness = orientation_ == Orientation::vertical ? band.bounds.width
                                                                  : band.bounds.height;
    band.frame = thickness < 2.0 ? PartFrame::none : PartFrame::drawn;
    paint_part(painter, *this, band);
    // The dotted grip on the band, shown as the pointer nears.
    AnatomyStateSet dot_states = states;
    if (engaged()) {
        dot_states.insert(AnatomyState::hot);
    }
    paint_grip_dots(painter, dot_states);
    if (collapse_panel_ == SplitFixedPanel::none) {
        return;
    }

    const bool expanded_grip = engaged();
    const bool first = collapse_panel_ == SplitFixedPanel::first;
    const Rect tab = actuator_bounds();
    PartMark arrow = PartMark::none;
    if (orientation_ == Orientation::vertical) {
        arrow = first == collapsed_ ? PartMark::arrow_right : PartMark::arrow_left;
    } else {
        arrow = first == collapsed_ ? PartMark::arrow_down : PartMark::arrow_up;
    }
    AnatomyStateSet tab_states = states;
    if (expanded_grip) {
        tab_states.insert(AnatomyState::hot);
    }
    PartPaint actuator;
    actuator.family = ControlVisualRole::button;
    actuator.role = PartRole::actuator;
    actuator.bounds = tab;
    actuator.states = tab_states;
    paint_part(painter, *this, actuator);
    // An 8-unit square holds the arrow's four rows.
    const double center_x = std::floor(tab.x + tab.width * 0.5);
    const double center_y = std::floor(tab.y + tab.height * 0.5);
    PartPaint glyph;
    glyph.family = ControlVisualRole::button;
    glyph.role = PartRole::glyph;
    glyph.mark = arrow;
    glyph.bounds = {center_x - 4.0, center_y - 4.0, 8.0, 8.0};
    glyph.states = tab_states;
    paint_part(painter, *this, glyph);
}

} // namespace gui_forms

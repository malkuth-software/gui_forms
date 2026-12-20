#pragma once

#include "gui_forms/animation.hpp"
#include "gui_forms/controls/split_container.hpp"
#include "gui_forms/scheduler.hpp"

#include <chrono>
#include <cstdint>

namespace gui_forms {

// Source-private retained control for the visible splitter seam, enlarged hit
// target, keyboard focus cue, optional collapse tab and its dotted grip.
// SplitContainer owns its policy; SplitterGrip owns only the seam's visual
// state machine.
//
// The dotted grip (the grip part, drawn with the grip_dots mark) is hidden
// at rest and shows as the pointer nears the seam: its opacity rises from 0
// at the theme's reach (ThemeGeometryTokens::splitter_grip_reach, the
// floor sheet's `splitter-grip-reach`) to 1 on the seam, and it is fully
// shown while the seam is dragged or shows its focus cue. The grip follows
// the pointer through its window root's pointer preview, so it sees the
// pointer over the panels and leaving them; a move only records the
// pointer and marks the dots, and their opacity is decided when they are
// painted.
class SplitterGrip final : public Control {
public:
    explicit SplitterGrip(StableId stable_id);

    void set_orientation(Orientation orientation);
    void set_visible_geometry(double origin, double width);
    void set_collapse_appearance(SplitFixedPanel panel, bool collapsed);
    void set_dragging(bool dragging);
    void set_actuator_pressed(bool pressed);
    void set_transition_duration(FrameInterval duration);
    [[nodiscard]] FrameInterval transition_duration() const noexcept {
        return transition_duration_;
    }
    [[nodiscard]] bool transition_active() const noexcept {
        return transition_active_;
    }
    [[nodiscard]] double transition_progress() const noexcept {
        return transition_progress_;
    }
    void reset_interaction() noexcept;
    [[nodiscard]] SplitSeamState seam_state() const noexcept;
    [[nodiscard]] Rect actuator_bounds() const noexcept;
    [[nodiscard]] Insets visual_outsets() const noexcept override;
    // The grip holds focus, so the rule action reaches it; the container
    // runs the drag.
    bool begin_keyboard_drag() override;
    void on_focus_changed(bool focused) override;
    void on_focus_cue_changed(bool visible) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    // Arranged: an actuator that appears or goes changes the owner's
    // open/closed states.
    void arrange(Rect final_bounds) override;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;

    void on_attached_to_window() override;
    void on_attachment_committed() noexcept override;
    void on_detached_from_window() noexcept override;

private:
    // The target phase in the routed form, from the mouse raisers.
    void handle_pointer(PointerEvent& event);
    // The owner's anatomy states read the grip's (SplitContainer::
    // anatomy_states: hot, pressed, captured, open, closed): a change here is
    // a states mark on the owner, so its published states follow.
    void note_owner_states();
    // The actuator transition timer's target. Observes the grip.
    struct TransitionTick final {
        std::weak_ptr<SplitterGrip> grip;
        AnimationTickResult operator()(FrameTime now) const;
    };

    // One transition tick: advances the actuator and damages its old and new
    // place.
    AnimationTickResult on_transition_tick(FrameTime now);
    // Advances the actuator transition to `now`.
    void advance_animation(FrameTime now);
    [[nodiscard]] bool engaged() const noexcept;
    [[nodiscard]] Rect actuator_bounds(double cross_extent,
                                       double axis_extent) const noexcept;
    [[nodiscard]] bool point_in_proximity(Point window_point) const noexcept;
    // The window root's pointer preview: records the pointer in local
    // coordinates and marks the dots when it was or is within reach.
    void on_root_pointer(const PointerEvent& event);
    // The theme's reach of the dotted grip, in logical units.
    [[nodiscard]] double grip_reach() const noexcept;
    // The pointer's distance to the visible seam, or none while it is
    // outside the window.
    [[nodiscard]] stxlib::Optional<double> pointer_seam_distance(
        const stxlib::Optional<Point>& local) const noexcept;
    // The dot runs: one at the seam's middle, or one either side of the
    // collapse tab's engaged extent. Returns how many of `runs` it set.
    std::size_t grip_dot_runs(Rect (&runs)[2]) const noexcept;
    // The dots' opacity for the recorded pointer and the seam's state.
    [[nodiscard]] double grip_dot_opacity() const noexcept;
    void paint_grip_dots(Painter& painter, const AnatomyStateSet& states);
    [[nodiscard]] Size target_actuator_size() const noexcept;
    void retarget_transition();
    void update_transition_registration();
    void complete_transition() noexcept;

    Orientation orientation_{Orientation::vertical};
    SplitFixedPanel collapse_panel_{SplitFixedPanel::none};
    double visible_origin_{3.0};
    double visible_width_{3.0};
    bool collapsed_{};
    // Where the pointer is (state-machine audit: hot was only ever set with
    // near): away (outside the window), near (in it) or over (within the
    // grip's reach).
    enum class Reach : std::uint8_t { away, near, over };
    Reach reach_{Reach::away};
    // What holds the grip: nothing, the seam drag the drag engine runs, or a
    // press on the collapse tab (the owner starts neither during the other).
    enum class Hold : std::uint8_t { none, dragging, actuator_pressed };
    Hold hold_{Hold::none};
    bool focused_{};
    FrameInterval transition_duration_{std::chrono::milliseconds(90)};
    AnimationTimeline transition_timeline_;
    // ADR-016: a paint-gated UI timer at the display rate.
    AnimationTimer transition_frames_;
    Size transition_from_{7.0, 28.0};
    Size transition_to_{7.0, 28.0};
    Size presented_actuator_{7.0, 28.0};
    double transition_progress_{1.0};
    bool transition_active_{};
    // The pointer in local coordinates as the window root last reported it,
    // none outside the window.
    stxlib::Optional<Point> pointer_{};
    // The root whose pointer preview the grip follows.
    std::weak_ptr<Control> observed_root_;
    SubscriptionToken root_pointer_{};
};

} // namespace gui_forms

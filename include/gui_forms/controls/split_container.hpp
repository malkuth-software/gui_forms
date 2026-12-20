#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/controls/container_control.hpp"
#include "gui_forms/controls/split_container_values.hpp"
#include "gui_forms/controls/splitter_panel.hpp"
#include "gui_forms/range_controls.hpp"
#include "gui_forms/events/drag_events/drag_events.hpp"
#include "gui_forms/controls/split_container_capabilities.hpp"

#include <cstdint>
#include <memory>
#include <vector>
#include <optional>
#include <span>
#include <string_view>

namespace gui_forms {

class SplitContainerDrag;

struct GUI_FORMS_API SplitSeamSnapshot final {
    Orientation orientation{Orientation::vertical};
    SplitSeamGeometry geometry;
    SplitSeamState state{SplitSeamState::idle};
    Rect visible_bounds;
    Rect hit_bounds;
    Rect actuator_bounds;
    double device_scale{1.0};
    double visible_device_pixels{3.0};
    double transition_duration_milliseconds{90.0};
    double transition_progress{1.0};
    bool transition_active{};
};

// ic: gui_forms::SplitContainer: generated from include/gui_forms/controls/split_container.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API SplitContainer final : public ContainerControl, public SplitContainerCapabilities<SplitContainer> {
public:
    static constexpr bool initialize_tree_after_construction = true;
    explicit SplitContainer(StableId stable_id);
    ~SplitContainer() override;
    void initialize_control_tree();

    [[nodiscard]] std::shared_ptr<SplitterPanel> first_panel() const noexcept {
        return first_panel_;
    }
    [[nodiscard]] std::shared_ptr<SplitterPanel> second_panel() const noexcept {
        return second_panel_;
    }
    [[nodiscard]] Control::Ptr splitter_control() const noexcept {
        return splitter_;
    }

    [[nodiscard]] SplitSeamSnapshot splitter_seam_snapshot() const noexcept;
    // The seam's hit area (collect_hit_areas): drawn between the panels,
    // hit where the splitter control lies; none while a panel is
    // collapsed.
    void append_hit_areas(std::vector<HitArea>& areas) const override;
    [[nodiscard]] bool first_collapsed() const noexcept { return first_collapsed_; }
    [[nodiscard]] SplitCollapseOrigin first_collapse_origin() const noexcept {
        return first_collapse_origin_;
    }
    void set_first_collapsed(
        bool collapsed,
        SplitCollapseOrigin origin = SplitCollapseOrigin::programmatic);
    [[nodiscard]] bool second_collapsed() const noexcept { return second_collapsed_; }
    [[nodiscard]] SplitCollapseOrigin second_collapse_origin() const noexcept {
        return second_collapse_origin_;
    }
    void set_second_collapsed(
        bool collapsed,
        SplitCollapseOrigin origin = SplitCollapseOrigin::programmatic);

    [[nodiscard]] Event<const SplitChangeEvent&>& splitter_changed() noexcept {
        return splitter_changed_;
    }
    // The seam drag's typed interactions, raised by the drag engine after
    // splitter_changed: drag_started, drag_dropped and drag_ended (a seam
    // has no candidates, so no drag_target_changed).
    [[nodiscard]] Event<const DragInteraction&>& drag_started() noexcept { return drag_interactions_.started; }
    [[nodiscard]] Event<const DragInteraction&>& drag_target_changed() noexcept {
        return drag_interactions_.target_changed;
    }
    [[nodiscard]] Event<const DragInteraction&>& drag_dropped() noexcept { return drag_interactions_.dropped; }
    [[nodiscard]] Event<const DragInteraction&>& drag_ended() noexcept { return drag_interactions_.ended; }

    [[nodiscard]] Size measure(Size available) override;
    // Min-content: along the split, each shown panel's least (its
    // minimum or its content's min-content) and the seam; across, the
    // larger panel's min-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void arrange(Rect final_bounds) override;
    void on_pointer_preview(PointerEvent& event) override;
    void on_key_preview(KeyEvent& event) override;
    // Moves the seam from the keyboard through the drag engine: arrows step
    // by keyboard_increment (Ctrl ten steps, Shift a tenth), Enter keeps the
    // position and Escape restores it. False while the seam is fixed or a
    // panel is collapsed.
    bool begin_keyboard_drag() override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    bool on_semantic_action(SemanticAction action,
                            std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry seam;
        PartGeometry grip;
    };
    [[nodiscard]] Parts parts() const;
    struct GUI_FORMS_API States final {
        bool normal{};
        bool pressed{};
        bool captured{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
        bool hot{};
        bool open{};
        bool closed{};
    };
    [[nodiscard]] States states() const;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_detaching_from_window(SurfaceRoot& former_window) noexcept override;
    void on_detached_from_window() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    friend class SplitContainerDrag;
    // The grip marks the container's states when a state they read changes.
    friend class SplitterGrip;
    [[nodiscard]] bool seam_draggable() const noexcept;
    [[nodiscard]] double axis_extent(Rect bounds) const noexcept;
    // Whether the panels sit side by side mirrored: a vertical splitter in a
    // container resolving right to left puts Panel1 at the right, with the
    // distance (and the drag, and Left/Right) measured from the right edge.
    [[nodiscard]] bool mirrored_split() const noexcept;
    [[nodiscard]] double constrained_distance(double requested,
                                              double total_extent) const noexcept;
    [[nodiscard]] double effective_splitter_width() const noexcept;
    [[nodiscard]] Rect collapse_tab_bounds() const noexcept;
    [[nodiscard]] bool collapse_target_is_collapsed() const noexcept;
    [[nodiscard]] SplitCollapseOrigin collapse_target_origin() const noexcept;
    void toggle_collapse_target(SplitCollapseOrigin origin);
    [[nodiscard]] bool reassert_panel_visibility();
    void reconcile_automatic_collapse(double total_extent);
    void set_distance(double distance, SplitChangeReason reason);
    void cancel_splitter_interaction(bool restore_distance) noexcept;
    void transfer_focus_from(const std::shared_ptr<SplitterPanel>& panel);
    void update_splitter_cursor();

    std::shared_ptr<SplitterPanel> first_panel_;
    std::shared_ptr<SplitterPanel> second_panel_;
    Control::Ptr splitter_;
    double requested_distance_{-1.0};
    double effective_distance_{};
    double remembered_distance_{-1.0};
    double previous_axis_extent_{};
    double previous_second_extent_{};
    double splitter_width_{3.0};
    double splitter_hit_width_{9.0};
    // The distance when the seam drag began, put back by any end but a
    // release.
    double pointer_start_distance_{};
    bool first_collapsed_{};
    bool second_collapsed_{};
    SplitCollapseOrigin first_collapse_origin_{SplitCollapseOrigin::none};
    SplitCollapseOrigin second_collapse_origin_{SplitCollapseOrigin::none};
    // The seam drag the drag engine runs for this container, pointer or
    // keyboard: none, tracking, or moved once a frame has moved the seam
    // (state-machine audit: one choice, so no seam is moved outside a drag).
    enum class SeamTracking : std::uint8_t { none, tracking, moved };
    SeamTracking seam_tracking_{SeamTracking::none};
    bool collapse_tab_tracking_{};
    bool automatic_collapse_suppressed_{};
    bool tree_initialized_{};
    Event<const SplitChangeEvent&> splitter_changed_;
    // The seam's drag client, owned here and observed by the engine.
    std::unique_ptr<SplitContainerDrag> drag_;
    // The typed drag interactions, raised by the drag engine.
    DragInteractionEvents drag_interactions_{};
    // property_codemod begin SplitContainer (tools/property_families/split_container.json; generated, do not edit)
private:
    friend struct SplitContainerOrientationCapability<SplitContainer>;
    friend struct SplitContainerSplitterDistanceCapability<SplitContainer>;
    friend struct SplitContainerSplitterWidthCapability<SplitContainer>;
    friend struct SplitContainerSplitterHitWidthCapability<SplitContainer>;
    friend struct SplitContainerSplitterGeometryCapability<SplitContainer>;
    friend struct SplitContainerSplitterTransitionDurationCapability<SplitContainer>;
    friend struct SplitContainerFirstMinimumCapability<SplitContainer>;
    friend struct SplitContainerSecondMinimumCapability<SplitContainer>;
    friend struct SplitContainerFirstMaximumCapability<SplitContainer>;
    friend struct SplitContainerSecondMaximumCapability<SplitContainer>;
    friend struct SplitContainerSplitterFixedCapability<SplitContainer>;
    friend struct SplitContainerFixedPanelCapability<SplitContainer>;
    friend struct SplitContainerCollapsePanelCapability<SplitContainer>;
    friend struct SplitContainerAutomaticCollapseThresholdCapability<SplitContainer>;
    friend struct SplitContainerKeyboardIncrementCapability<SplitContainer>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(orientation)& cell, Orientation& incoming);
    void written(const decltype(orientation)& cell);
    void write_view(const decltype(splitter_distance)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(splitter_distance)& cell) const;
    void write_view(const decltype(splitter_width)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(splitter_width)& cell) const;
    void write_view(const decltype(splitter_hit_width)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(splitter_hit_width)& cell) const;
    void prepare_write(const decltype(splitter_geometry)& cell, SplitSeamGeometry& incoming);
    void written(const decltype(splitter_geometry)& cell);
    void write_view(const decltype(splitter_transition_duration)& cell, FrameInterval incoming);
    [[nodiscard]] FrameInterval read_view(const decltype(splitter_transition_duration)& cell) const;
    // ic: Requires finite(incoming) and incoming >= 0, else failure invalid_argument, unchanged. Requires incoming <=
    // ic: first_maximum_bound, else failure invalid_argument, unchanged. When several refusals apply:
    // ic: first_minimum_extent, then first_minimum_order.
    void prepare_write(const decltype(first_minimum)& cell, double& incoming);
    void written(const decltype(first_minimum)& cell);
    // ic: Requires finite(incoming) and incoming >= 0, else failure invalid_argument, unchanged. Requires incoming <=
    // ic: second_maximum_bound, else failure invalid_argument, unchanged. When several refusals apply:
    // ic: second_minimum_extent, then second_minimum_order.
    void prepare_write(const decltype(second_minimum)& cell, double& incoming);
    void written(const decltype(second_minimum)& cell);
    void prepare_write(const decltype(first_maximum)& cell, stxlib::Optional<double>& incoming);
    void written(const decltype(first_maximum)& cell);
    void prepare_write(const decltype(second_maximum)& cell, stxlib::Optional<double>& incoming);
    void written(const decltype(second_maximum)& cell);
    void prepare_write(const decltype(splitter_fixed)& cell, bool& incoming);
    void written(const decltype(splitter_fixed)& cell);
    void prepare_write(const decltype(fixed_panel)& cell, SplitFixedPanel& incoming);
    void written(const decltype(fixed_panel)& cell);
    void prepare_write(const decltype(collapse_panel)& cell, SplitFixedPanel& incoming);
    void written(const decltype(collapse_panel)& cell);
    void prepare_write(const decltype(automatic_collapse_threshold)& cell, double& incoming);
    void written(const decltype(automatic_collapse_threshold)& cell);
    // ic: Requires finite(incoming) and incoming > 0, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(keyboard_increment)& cell, double& incoming);
    void written(const decltype(keyboard_increment)& cell);
    // property_codemod end SplitContainer
};

} // namespace gui_forms

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/controls/scroll_bar_capabilities.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms {

enum class ScrollBarPart : std::uint8_t {
    none,
    decrement_button,
    increment_button,
    decrement_track,
    increment_track,
    thumb,
};

// ic: gui_forms::ScrollBar: generated from include/gui_forms/controls/scroll_bar.ic.toml by tools/ic_declarations.py;
// ic: edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API ScrollBar : public RangeControl, public ScrollBarCapabilities<ScrollBar> {
public:
    explicit ScrollBar(StableId stable_id,
                       Orientation initial_orientation = Orientation::vertical);

    [[nodiscard]] Rect decrement_button_bounds() const noexcept;
    [[nodiscard]] Rect increment_button_bounds() const noexcept;
    [[nodiscard]] Rect track_bounds() const noexcept;
    [[nodiscard]] Rect thumb_bounds() const noexcept;
    [[nodiscard]] ScrollBarPart part_at(Point local_point) const noexcept;
    // A finger on the bar moves its thumb along the bar's own axis; a drag
    // across it pans whatever scrolls it (TouchAction). While
    // touch_action() is automatic the declaration follows the orientation:
    // pan_y and pinch_zoom for a horizontal bar, pan_x and pinch_zoom for
    // a vertical one.
    [[nodiscard]] TouchDeclaration touch_declaration(Point window_position) const override;

    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts).
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry decrement_arrow;
        PartGeometry increment_arrow;
        // The arrow marks, each centered in its button (empty when the
        // button is too small to hold one).
        PartGeometry decrement_glyph;
        PartGeometry increment_glyph;
        PartGeometry track;
        PartGeometry thumb;
        PartGeometry focus;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool pressed{};
        bool captured{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;

    [[nodiscard]] Size measure(Size available) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // The bar as one axis of its owner's scroll for assistive technology
    // (gui-study item 13): whether it scrolls now (shown, enabled, a range
    // past one page), its position in percent of the reachable range and
    // the page in percent of the whole. ListView and DataGridView publish
    // their bars' axes as their own node's scroll.
    [[nodiscard]] SemanticScrollAxis semantic_scroll_axis() const;
    // Moves the bar as a user's scroll of `amount` would (an arrow by the
    // small change, the track by the large), or to `percent` of its
    // reachable range when given; the owner hears the bar's change as from
    // any input. False when the bar does not scroll now or stays put.
    bool scroll_semantically(SemanticScrollAmount amount, stxlib::Optional<double> percent);
    bool on_semantic_action(SemanticAction action,
                            std::string_view value) override;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    // A press whose capture is taken away (the sequence broken, the bar or
    // an ancestor made unavailable) ends the drag and the repeat.
    void on_mouse_capture_changed() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void on_detached_from_window() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    // The press-and-hold repeat timer's target (ADR-016: a UI timer the bar
    // stops on release). Observes the bar.
    struct RepeatTick final {
        std::weak_ptr<ScrollBar> bar;
        void operator()(FrameTime now) const;
    };

    // One repeat tick: steps the pressed part again, and stops the repeat
    // when the track no longer lies under the pointer or the step is refused.
    void repeat_step();

    // Moves the hover onto `part` (none: off the bar), repainting on change.
    void set_hot_part(ScrollBarPart part);
    [[nodiscard]] double axis_coordinate(Point local_point) const noexcept;
    [[nodiscard]] double value_from_thumb_coordinate(double coordinate) const noexcept;
    bool apply_part(ScrollBarPart part);
    void begin_repeat(ScrollBarPart part, Point pointer);
    void stop_interaction() noexcept;

    ScrollBarPart pressed_part_{ScrollBarPart::none};
    // The part under the pointer (none off the bar), which alone shows hot.
    ScrollBarPart hot_part_{ScrollBarPart::none};
    Point repeat_pointer_{};
    double thumb_drag_offset_{};
    // Repeats the pressed part: first after initial_repeat_delay, then
    // every repeat_interval, until release. Each repeat's value change
    // damages the bar.
    FrameRequestToken repeat_frames_;
    bool focused_{};
    bool tracking_thumb_{};
    // The arrow buttons' extent on a bar `axis` long (the theme may draw none).
    [[nodiscard]] double arrow_extent(double axis) const noexcept;
    // property_codemod begin ScrollBar (tools/property_families/scroll_bar.json; generated, do not edit)
public:
    // ScrollBar's property table: RangeControl's entries, then its own.
    static constexpr std::size_t scroll_bar_property_count = RangeControl::range_control_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, scroll_bar_property_count>& scroll_bar_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    void press_part(MouseEventArgs& arguments);
    friend struct ScrollBarButtonExtentCapability<ScrollBar>;
    friend struct ScrollBarMinimumThumbExtentCapability<ScrollBar>;
    friend struct ScrollBarInitialRepeatDelayCapability<ScrollBar>;
    friend struct ScrollBarRepeatIntervalCapability<ScrollBar>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    // ic: Requires finite(incoming) and incoming >= 8 and incoming <= 64, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(button_extent)& cell, double& incoming);
    void written(const decltype(button_extent)& cell);
    // ic: Requires finite(incoming) and incoming >= thumb_extent_least and incoming <= thumb_extent_most, else failure
    // ic: invalid_argument, unchanged.
    void prepare_write(const decltype(minimum_thumb_extent)& cell, double& incoming);
    void written(const decltype(minimum_thumb_extent)& cell);
    void prepare_write(const decltype(initial_repeat_delay)& cell, FrameInterval& incoming);
    void written(const decltype(initial_repeat_delay)& cell);
    void prepare_write(const decltype(repeat_interval)& cell, FrameInterval& incoming);
    void written(const decltype(repeat_interval)& cell);
    // property_codemod end ScrollBar
};

} // namespace gui_forms

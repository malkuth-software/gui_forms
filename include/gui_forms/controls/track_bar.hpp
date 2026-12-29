#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/controls/track_bar_values.hpp"
#include "gui_forms/controls/track_bar_capabilities.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms {

// ic: gui_forms::TrackBar: generated from include/gui_forms/controls/track_bar.ic.toml by tools/ic_declarations.py;
// ic: edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API TrackBar : public RangeControl, public TrackBarCapabilities<TrackBar> {
public:
    explicit TrackBar(StableId stable_id);

    // Public part geometry in local coordinates. The value maps
    // linearly across value_span_bounds(): minimum at its left (horizontal)
    // or bottom (vertical) edge. track_bounds() is the painted groove, which
    // shares the value span's extent along the axis.
    [[nodiscard]] Rect value_span_bounds() const noexcept;
    [[nodiscard]] Rect track_bounds() const noexcept;
    // The value portion of the groove; empty in the classic style.
    [[nodiscard]] Rect fill_bounds() const noexcept;
    [[nodiscard]] Rect thumb_bounds() const noexcept;
    // The band the tick marks occupy; empty when ticks are not drawn.
    [[nodiscard]] Rect ticks_bounds() const noexcept;

    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts).
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry track;
        PartGeometry fill;
        PartGeometry ticks;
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
    bool on_semantic_action(SemanticAction action,
                            std::string_view value) override;
    // A finger on the bar drags its thumb along the bar's own axis; a drag
    // across it pans whatever scrolls it (TouchAction). While
    // touch_action() is automatic the declaration follows the orientation:
    // pan_y and pinch_zoom for a horizontal bar, pan_x and pinch_zoom for
    // a vertical one.
    [[nodiscard]] TouchDeclaration touch_declaration(Point window_position) const override;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    // A press whose capture is taken away (the sequence broken, the bar or
    // an ancestor made unavailable) stops tracking.
    void on_mouse_capture_changed() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    [[nodiscard]] bool ticks_drawn() const noexcept;
    // Whether the minimum is at the far end of the track: the right of a
    // horizontal bar (mirrored or reversed, not both), the top of a
    // reversed vertical one.
    [[nodiscard]] bool minimum_at_far_end() const noexcept;
    // `previous` is kept when nothing is hit (a disposed bar).
    [[nodiscard]] double value_from_window_point(Point point, double previous) const noexcept;

    bool tracking_{};
    // property_codemod begin TrackBar (tools/property_families/track_bar.json; generated, do not edit)
public:
    // TrackBar's property table: RangeControl's entries, then its own.
    static constexpr std::size_t track_bar_property_count = RangeControl::range_control_property_count + 4U;
    [[nodiscard]] static const std::array<PropertyEntry, track_bar_property_count>& track_bar_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct TrackBarTickFrequencyCapability<TrackBar>;
    friend struct TrackBarShowTicksCapability<TrackBar>;
    friend struct TrackBarVisualStyleChoiceCapability<TrackBar>;
    friend struct TrackBarThumbExtentCapability<TrackBar>;
    friend struct TrackBarReversedCapability<TrackBar>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    // ic: Requires finite(incoming) and incoming > 0, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(tick_frequency)& cell, double& incoming);
    void written(const decltype(tick_frequency)& cell);
    void prepare_write(const decltype(show_ticks)& cell, bool& incoming);
    void written(const decltype(show_ticks)& cell);
    void prepare_write(const decltype(visual_style)& cell, TrackBarVisualStyle& incoming);
    void written(const decltype(visual_style)& cell);
    // ic: Requires finite(incoming) and incoming >= 0 and incoming <= 64, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(thumb_extent)& cell, double& incoming);
    void written(const decltype(thumb_extent)& cell);
    void prepare_write(const decltype(reversed)& cell, bool& incoming);
    void written(const decltype(reversed)& cell);
    // property_codemod end TrackBar
};

} // namespace gui_forms

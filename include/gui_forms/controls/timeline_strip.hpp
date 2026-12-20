#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/scroll_bar.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

// One label of a TimelineStrip: a content position, in the followed scroll
// bar's value units (from its minimum to its maximum), and the text shown
// there, such as a date or a section name.
struct GUI_FORMS_API TimelineLabel final {
    double position{};
    std::string text{};
};

// A strip of labels beside a scroll bar (gui-study item 32): a photo
// timeline's dates, or a long list's section names, each at the place along
// the bar where its content lies. While the thumb is dragged, the strip also
// shows the label of the section at the thumb, beside the thumb.
//
// The subject owns the labels. The scrolled view knows its sections and
// their positions, and hands them over with set_labels whenever they
// change. The strip owns none of that information and follows only the
// bar: follow() reads its range, value, orientation and scroll actions, and
// nothing else. A label stays at its content position through scrolling,
// which moves only the thumb label, and through resizing, which places the
// labels again in the new extent. Labels too close to the one before them
// are left out at layout, the first kept, so the strip never overlaps its
// own text.
//
// Layout happens only when the labels, the bar's range or the strip's size
// change, never per scroll event. A scroll changes paint only.
//
// To assistive technology the strip is a group named by its accessible name
// ("Timeline" without one), whose value is the text of the section at the
// bar's value, along the bar's orientation. It offers no actions: the bar
// takes the input.
//
// Parts: `label`, each label's text (keyed as piece by index); `tick`, the
// mark at each label's position; `thumb_label`, the label at the thumb
// while dragging, a face of the tool-tip family with its `thumb_text`.
class GUI_FORMS_API TimelineStrip final : public Control {
public:
    explicit TimelineStrip(StableId stable_id);

    // Follows `bar`: its range, value and scroll actions. The strip keeps
    // it observed (a bar released first leaves the strip blank), and a later
    // call follows another bar instead.
    void follow(const std::shared_ptr<ScrollBar>& bar);
    // The labels, in any order; copied. Positions outside the bar's range
    // are not shown. Not finite positions throw std::invalid_argument and
    // change nothing.
    void set_labels(std::span<const TimelineLabel> labels);
    [[nodiscard]] std::span<const TimelineLabel> labels() const& noexcept;
    std::span<const TimelineLabel> labels() const&& = delete;

    // The labels the last layout kept, as indices into labels(), in
    // position order, and where each one's text lies in local coordinates.
    [[nodiscard]] std::span<const std::size_t> shown_labels() const& noexcept;
    std::span<const std::size_t> shown_labels() const&& = delete;
    [[nodiscard]] Rect label_bounds(std::size_t shown) const noexcept;
    // The offset along the strip's axis of a content position, from its
    // leading edge (the top of a vertical strip, the left of a horizontal
    // one); none while no bar with a range is followed.
    [[nodiscard]] stxlib::Optional<double> offset_of(double position) const noexcept;
    // Whether the thumb label shows: the followed bar's thumb is being
    // dragged.
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }
    // The text of the section at the bar's value: the last label at or
    // before it; empty before the first.
    [[nodiscard]] std::string_view thumb_text() const& noexcept;
    std::string_view thumb_text() const&& = delete;

    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry label;
        PartGeometry tick;
        PartGeometry thumb_label;
        PartGeometry thumb_text;
    };
    [[nodiscard]] Parts parts() const;

    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    // A kept label: its index in labels_, its offset along the axis, and
    // its text's rectangle.
    struct Placed final {
        std::size_t index{};
        double offset{};
        Rect text{};
    };
    void on_range(std::uint32_t generation, double minimum_value, double maximum_value);
    void on_value(std::uint32_t generation, double value);
    void on_scroll(std::uint32_t generation, const RangeScrollEvent& event);
    // Places the kept labels in the current size, font and range.
    void lay_out();
    // The thumb label's face and text in local coordinates, at `value`.
    [[nodiscard]] Rect thumb_face() const noexcept;
    [[nodiscard]] bool vertical() const noexcept { return orientation_ == Orientation::vertical; }
    [[nodiscard]] FontSpec label_font() const noexcept;

    std::weak_ptr<ScrollBar> bar_{};
    // Raised by each follow(): a handler of an earlier bar's event finds
    // its generation stale and does nothing.
    std::uint32_t generation_{0U};
    Orientation orientation_{Orientation::vertical};
    double minimum_{0.0};
    double maximum_{0.0};
    double value_{0.0};
    bool dragging_{false};
    // Sorted by position.
    std::vector<TimelineLabel> labels_{};
    std::vector<Placed> placed_{};
    std::vector<std::size_t> shown_{};
    FontSpec placed_font_{};
    // Remeasure the thumb text when its section or font changes.
    std::size_t thumb_section_{0U};
    bool thumb_section_present_{false};
    Size thumb_text_size_{};
};

} // namespace gui_forms

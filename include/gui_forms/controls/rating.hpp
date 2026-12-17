#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/range_control.hpp"
#include "gui_forms/controls/rating_values.hpp"
#include "gui_forms/controls/rating_capabilities.hpp"

#include <cstddef>
#include <span>
#include <string_view>

namespace gui_forms {

// A row of stars or pips that sets a value (gui-study item 35): the
// RangeControl value from the minimum (no item lit) to the maximum (every
// item lit), one item per unit of the range, at most 100. It works like the
// WinUI RatingControl.
//
// Input:
// - A primary press on an item sets the value to that item. With
//   allow_half, a press on the item's leading half sets it to the half
//   item.
// - A drag along the row follows the pointer.
// - A press and release on the item the value already reaches clears the
//   value to the minimum.
// - Hovering previews the value the press would set. The preview is paint
//   only: the value is unchanged until the press.
// - Keys: the arrows move by one step (one item, or half an item with
//   allow_half). Left and right swap under right-to-left layout. Home and
//   End go to the minimum and the maximum, and Page Up and Page Down move
//   by one item.
// Input lands on a step. A value the program writes is shown as it is:
// 3.7 lights three items and seven tenths of the fourth.
// Every change raises scroll and value_changed with a RangeAction, as
// TrackBar does.
//
// To assistive technology it is a slider. It publishes its numeric value,
// minimum and maximum, the step as its small step, and increment,
// decrement and set-value actions.
//
// Parts (design language: value controls): `item`, a glyph of the progress
// family keyed as piece "item" by index. A lit item is in the selected
// state, and a previewed item is hot. A part-lit item is drawn unlit, then
// drawn lit clipped to its lit share. `focus` is the ring around the row.
class GUI_FORMS_API Rating final : public RangeControl, public RatingCapabilities<Rating> {
public:
    explicit Rating(StableId stable_id);

    // How many items the range shows: the range's span rounded up, from 1
    // to 100.
    [[nodiscard]] std::size_t item_count() const noexcept;
    // The step input lands on: 0.5 with allow_half, else 1.
    [[nodiscard]] double step() const noexcept;
    // Item `index`'s square in local coordinates; empty past item_count.
    [[nodiscard]] Rect item_bounds(std::size_t index) const noexcept;

    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts). `item`
    // is the row's extent.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry item;
        PartGeometry focus;
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;

    [[nodiscard]] Size measure(Size available) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    bool on_semantic_action(SemanticAction action, std::string_view value) override;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    // A press whose capture is taken away stops tracking and clears nothing.
    void on_mouse_capture_changed() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    // The row in local coordinates: the items' side, the gap between them
    // and the first item's leading edge. Items run left to right, or right
    // to left when the axis is mirrored.
    struct Row final {
        double side{0.0};
        double gap{0.0};
        double top{0.0};
        double left{0.0};
        std::size_t count{0U};
    };
    [[nodiscard]] Row row() const noexcept;
    [[nodiscard]] Rect item_in(const Row& placed, std::size_t index) const noexcept;
    // The value a press at a window point sets: a step at or past the
    // item under it. `previous` is kept for a point nothing hits.
    [[nodiscard]] double value_from_window_point(Point point, double previous) const noexcept;
    // `requested` moved onto the nearest step within the range.
    [[nodiscard]] double on_step(double requested) const noexcept;
    // How much of item `index` the shown value lights, from 0 to 1.
    [[nodiscard]] double lit_share(double shown, std::size_t index) const noexcept;
    void set_preview(stxlib::Optional<double> preview);

    bool tracking_{false};
    // A press on the item the value reached: its release clears the value
    // unless a drag moved on first.
    bool clear_on_release_{false};
    stxlib::Optional<double> preview_{};
    // property_codemod begin Rating (tools/property_families/rating.json; generated, do not edit)
public:
    // Rating's property table: RangeControl's entries, then its own.
    static constexpr std::size_t rating_property_count = RangeControl::range_control_property_count + 2U;
    [[nodiscard]] static const std::array<PropertyEntry, rating_property_count>& rating_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct RatingAllowHalfCapability<Rating>;
    friend struct RatingGlyphChoiceCapability<Rating>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(allow_half)& cell, bool& incoming);
    void written(const decltype(allow_half)& cell);
    void prepare_write(const decltype(glyph)& cell, RatingGlyph& incoming);
    void written(const decltype(glyph)& cell);
    // property_codemod end Rating
};

} // namespace gui_forms

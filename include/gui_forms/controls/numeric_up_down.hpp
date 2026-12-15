#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/up_down_base.hpp"
#include "gui_forms/controls/numeric_up_down_capabilities.hpp"
#include "gui_forms/animation/animation_timeline/animation_timeline.hpp"
#include "gui_forms/animation/animation_timer/animation_timer.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace gui_forms {

struct NumericUpDownScrub;

// The scrub glow's rise as a scrub starts and its fade as it ends.
inline constexpr FrameInterval scrub_glow_rise = std::chrono::milliseconds(120);
inline constexpr FrameInterval scrub_glow_fall = std::chrono::milliseconds(240);

// Scrub mode (scrub, off by default; the value bar study, section 3.2):
// a primary press on the unfocused field arms the shared scrub gesture on
// the window's drag engine. Dragging sideways past its threshold changes
// the value by the increment per logical unit of travel (Shift a tenth,
// Ctrl snapped to the increment), within the range and rounded to the
// shown decimals, raising value_changed as it goes; Escape or a right
// press restores the start value. A release before the threshold is a
// click: the field is focused with its text selected. Once the field has
// focus the pointer edits text as before. The begin_keyboard_drag rule
// action scrubs from the keyboard in this mode.
//
// While a scrub runs the field glows (the effect program scrub_glow,
// numeric_up_down_effects.hpp; roadmap row 2.6): the glow rises over
// scrub_glow_rise once the scrub passes its threshold (or the keyboard mode
// starts) and fades over scrub_glow_fall when it ends, on a paint-gated
// timer (ADR-016). Under reduced motion, in an occluded window or with no
// window, it jumps to its end at once and no timer runs.
// ic: gui_forms::NumericUpDown: generated from include/gui_forms/controls/numeric_up_down.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API NumericUpDown final : public UpDownBase, public NumericUpDownCapabilities<NumericUpDown> {
public:
    static constexpr bool initialize_tree_after_construction = true;
    explicit NumericUpDown(StableId stable_id);
    ~NumericUpDown() override;
    void initialize_control_tree();

    // Sets both bounds; they must be finite and ordered (std::invalid_argument).
    void set_range(double lowest, double highest);
    // Adds (up) or subtracts (down) the increment, within the range,
    // raising value_changed when the value moves.
    void up_button() override;
    void down_button() override;
    [[nodiscard]] Event<double>& value_changed() noexcept { return value_changed_; }

    void arrange(Rect final_bounds) override;
    // The scroll bars, then the spin column's halves as this control's
    // arrow and glyph parts.
    void on_paint_overlay(Painter& painter, Rect local_damage) override;
    void on_key_preview(KeyEvent& event) override;
    void on_pointer_preview(PointerEvent& event) override;
    bool begin_keyboard_drag() override;
    // Whether a scrub (scrub mode) is past its threshold or in the keyboard
    // mode.
    [[nodiscard]] bool scrubbing() const noexcept;
    // The glow's level now, 0 (none) to 1 (lit), and the level it moves
    // to: 1 while scrubbing, else 0.
    [[nodiscard]] double scrub_glow() const noexcept { return scrub_glow_; }
    [[nodiscard]] double scrub_glow_target() const noexcept { return scrub_glow_to_; }
    // The glow's effect instance, attached at its first paint.
    [[nodiscard]] const EffectInstance& scrub_glow_effect() const noexcept { return scrub_glow_effect_; }
    void on_detached_from_window() noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    bool on_semantic_action(SemanticAction action,
                            std::string_view value_text) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
        PartGeometry field;
        PartGeometry increment_arrow;
        PartGeometry decrement_arrow;
        PartGeometry increment_glyph;
        PartGeometry decrement_glyph;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool pressed{};
        bool captured{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
        bool invalid{};
        bool pending{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    // The minimum and the maximum, formatted as the field shows them: the
    // widest the value can be, so typing never resizes the control.
    [[nodiscard]] std::vector<std::string> natural_samples() const override;
    [[nodiscard]] double spin_column_width() const noexcept override;

private:
    friend struct NumericUpDownScrub;
    // `number` formatted as the field shows a value.
    [[nodiscard]] std::string formatted_number(double number) const;
    friend struct detail::StateFlipAccess;

    struct EditorChangeCallback final {
        std::weak_ptr<NumericUpDown> target;
        void operator()(const std::string&) const;
    };
    struct SpinnerStepCallback final {
        std::weak_ptr<NumericUpDown> target;
        void operator()(std::int32_t direction) const;
    };
    // The glow timer's target. Observes the control.
    struct ScrubGlowTick final {
        std::weak_ptr<NumericUpDown> target;
        AnimationTickResult operator()(FrameTime now) const;
    };

    void step(std::int32_t direction);
    void commit_editor_text();
    void synchronize_editor();
    [[nodiscard]] std::string formatted_value() const;
    // Moves value into [minimum, maximum] when a bound has passed it.
    void clamp_value();
    // Moves the glow toward 1 (`lit`) or 0 from where it is now; at once
    // when motion is suppressed. Invalidates the field.
    void set_scrub_glow_target(bool lit);
    // One glow tick: the level from the timeline, the field invalidated.
    AnimationTickResult on_scrub_glow_tick(FrameTime now);
    // Ends the glow's transition at its target and stops the timer.
    void complete_scrub_glow() noexcept;

    bool synchronizing_{};
    // Set while the editor's own text is committed to value, so the write
    // leaves the text as the user typed it.
    bool committing_{};
    // The locale generation the editor's text was last written for
    // (Control::effective_locale_generation): arrange writes the text again
    // with the separators of a locale that has changed since.
    std::uint64_t shown_locale_generation_{};
    Event<double> value_changed_;
    // The scrub mode's drag client and target, made with the control
    // (numeric_up_down.cpp); idle unless scrub is on.
    std::unique_ptr<NumericUpDownScrub> scrub_;
    // The field's place in the control, from arrange: where the glow draws.
    Rect field_bounds_{};
    // The glow: its level now, the levels its transition runs between, the
    // transition's timeline and its paint-gated timer, and the effect.
    double scrub_glow_{};
    double scrub_glow_from_{};
    double scrub_glow_to_{};
    AnimationTimeline scrub_glow_timeline_{};
    AnimationTimer scrub_glow_frames_{};
    EffectInstance scrub_glow_effect_{};
    // property_codemod begin NumericUpDown (tools/property_families/numeric_up_down.json; generated, do not edit)
public:
    // NumericUpDown's property table: Panel's entries, then its own.
    static constexpr std::size_t numeric_up_down_property_count = Panel::panel_property_count + 8U;
    [[nodiscard]] static const std::array<PropertyEntry, numeric_up_down_property_count>& numeric_up_down_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_value_changed();

private:
    friend struct NumericUpDownValueCapability<NumericUpDown>;
    friend struct NumericUpDownMinimumCapability<NumericUpDown>;
    friend struct NumericUpDownMaximumCapability<NumericUpDown>;
    friend struct NumericUpDownIncrementCapability<NumericUpDown>;
    friend struct NumericUpDownDecimalPlacesCapability<NumericUpDown>;
    friend struct NumericUpDownHexadecimalCapability<NumericUpDown>;
    friend struct NumericUpDownButtonWidthCapability<NumericUpDown>;
    friend struct NumericUpDownScrubCapability<NumericUpDown>;
    friend struct NumericUpDownThousandsSeparatorCapability<NumericUpDown>;
    friend struct NumericUpDownTextAlignmentCapability<NumericUpDown>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(value)& cell, double& incoming);
    void written(const decltype(value)& cell);
    // ic: Requires finite(incoming), else failure invalid_argument, unchanged.
    void prepare_write(const decltype(minimum)& cell, double& incoming);
    void written(const decltype(minimum)& cell);
    // ic: Requires finite(incoming), else failure invalid_argument, unchanged.
    void prepare_write(const decltype(maximum)& cell, double& incoming);
    void written(const decltype(maximum)& cell);
    // ic: Requires finite(incoming) and incoming > 0, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(increment)& cell, double& incoming);
    void written(const decltype(increment)& cell);
    void prepare_write(const decltype(decimal_places)& cell, std::uint8_t& incoming);
    void written(const decltype(decimal_places)& cell);
    void prepare_write(const decltype(hexadecimal)& cell, bool& incoming);
    void written(const decltype(hexadecimal)& cell);
    void prepare_write(const decltype(button_width)& cell, double& incoming);
    void written(const decltype(button_width)& cell);
    void prepare_write(const decltype(scrub)& cell, bool& incoming);
    void written(const decltype(scrub)& cell);
    void prepare_write(const decltype(thousands_separator)& cell, bool& incoming);
    void written(const decltype(thousands_separator)& cell);
    void prepare_write(const decltype(text_alignment)& cell, HorizontalAlignment& incoming);
    void written(const decltype(text_alignment)& cell);
    // property_codemod end NumericUpDown
};

} // namespace gui_forms

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/event/subscription_token/subscription_token.hpp"

#include <memory>
#include <string>
#include <vector>

namespace gui_forms {

// The up-down controls' base, as Windows Forms' UpDownBase: NumericUpDown
// and DomainUpDown derive from it, so an UpDownBase pointer holds either.
// It cannot be made on its own (its constructor is protected).
//
// What the two share is their parts: an edit field (a TextBox) and a spin
// column (the source-private SpinButtons, spin_buttons.hpp), both children
// of the control, and the two subscriptions the control holds on them. The
// base makes the parts (make_editor, make_spinner) and adds them as
// children (attach_parts); each derived class calls the three from its
// initialize_control_tree, in that order, configuring the field where its
// own order wants it (the field's configuration and the subscriptions'
// targets are its own); until then both are null. Its own virtual functions are the stepping pair Windows
// Forms makes abstract here (UpButton, DownButton; owner-accepted base
// proposal, CP29 I5): each derived class steps its own way, and the text it
// gives the field stays its own.
class GUI_FORMS_API UpDownBase : public Panel {
public:
    ~UpDownBase() override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;

    // The edit field, or null before the derived class made it.
    [[nodiscard]] std::shared_ptr<TextBox> editor() const noexcept { return editor_; }
    // Focus on the control goes to its edit field (null without one).
    [[nodiscard]] Ptr focus_target() const override { return editor_; }

    // One step up and one step down, as the spin column's halves step: the
    // derived class says what a step is (NumericUpDown adds or subtracts its
    // increment within the range; DomainUpDown moves to the previous or the
    // next item). Neither moves the focus.
    virtual void up_button() = 0;
    virtual void down_button() = 0;

    // The field's baseline: the edit field's (centred, field_text_baseline)
    // inside the control's border, at the height the control measures at
    // `width`.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;

protected:
    explicit UpDownBase(StableId stable_id);

    // The control's natural size (layout study, stage A): the widest of
    // natural_samples in the field's font with the field's insets, beside
    // the spin column, inside the border; one field line tall. Without
    // samples (or an editor) the field is twenty ch wide. Min-content
    // equals max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // The texts the field may show at its widest: NumericUpDown's minimum,
    // maximum and value formatted, DomainUpDown's items.
    [[nodiscard]] virtual std::vector<std::string> natural_samples() const = 0;
    // The spin column's width (the derived class's button_width).
    [[nodiscard]] virtual double spin_column_width() const noexcept = 0;
    // The field's inset from the control's edges: 1 inside a border, 0
    // without one.
    [[nodiscard]] double field_inset() const noexcept;

    // Make the parts, once each, from the derived class's
    // initialize_control_tree: the edit field `<stable id>.editor`,
    // borderless, and the spin column `<stable id>.spinner`, a SpinButtons.
    void make_editor();
    void make_spinner();
    // Adds the parts as children, the field first (after the derived class
    // configured the field).
    void attach_parts();
    // The parts, read (null until made).
    [[nodiscard]] const std::shared_ptr<TextBox>& editor_part() const noexcept { return editor_; }
    [[nodiscard]] const Control::Ptr& spinner_part() const noexcept { return spinner_; }

private:
    // The parts, set once by make_editor and make_spinner and added by
    // attach_parts as children; the child list owns them too, so these stay
    // valid while the control lives. The spin column is a SpinButtons.
    std::shared_ptr<TextBox> editor_;
    Control::Ptr spinner_;

protected:
    // The derived class's subscriptions to the field's text_changed and the
    // column's stepped events. Declared after the parts, so they end (and
    // the callbacks stop) before the parts are released.
    SubscriptionToken editor_change_;
    SubscriptionToken spinner_step_;
};

} // namespace gui_forms

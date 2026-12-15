#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/controls/date_time_format_provider.hpp"
#include "gui_forms/controls/date_time_picker_values.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/overlay_presentation.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/window/native_popup/popup_lift.hpp"
#include "gui_forms/controls/date_time_picker_capabilities.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class GUI_FORMS_API DateTimePicker final : public Panel, public DateTimePickerCapabilities<DateTimePicker> {
public:
    // The picker's style property hides Panel::style(), as the method it
    // replaces did; without this the name is ambiguous between the bases.
    using DateTimePickerCapabilities<DateTimePicker>::style;

    explicit DateTimePicker(StableId stable_id);

    void set_range(DateTimeValue earliest, DateTimeValue latest);

    [[nodiscard]] std::string formatted_value() const;
    // The field's baseline as paint places it (centred, field_text_baseline)
    // at the height the picker measures at `width`.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;

    // The provider the picker shows its value with: its window's locale's
    // (Control::effective_locale, DateTimeFormatProvider::from_locale)
    // while it follows the host locale, else format_provider (exhibit gap
    // E11). It follows from construction until format_provider is written
    // with a change; follow_host_locale() returns to following. The
    // reference stays valid until the next call on the picker.
    [[nodiscard]] const DateTimeFormatProvider& effective_format_provider() const;
    [[nodiscard]] bool follows_host_locale() const noexcept { return follows_host_locale_; }
    void follow_host_locale();

    [[nodiscard]] Event<DateTimeValue>& value_changed() noexcept {
        return value_changed_;
    }
    [[nodiscard]] Event<bool>& checked_changed() noexcept {
        return checked_changed_;
    }
    [[nodiscard]] Event<bool>& drop_down_changed() noexcept {
        return drop_down_changed_;
    }

    void on_paint(Painter& painter, Rect local_damage) override;
    void on_focus_changed(bool focused) override;
    void on_activate() override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // The check box's hit area while it shows (collect_hit_areas): the
    // 14-unit box drawn, and where a press on it lands.
    void append_hit_areas(std::vector<HitArea>& areas) const override;
    bool on_semantic_action(SemanticAction action,
                            std::string_view action_value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
        PartGeometry content;
        PartGeometry drop_down;
        PartGeometry disclosure;
        PartGeometry increment_arrow;
        PartGeometry decrement_arrow;
        PartGeometry well;
        PartGeometry indicator;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool pressed{};
        bool captured{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
        bool open{};
        bool closed{};
        bool checked{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;

    // Whether the drop-down's state agrees with itself (state hunt): open,
    // its overlay is in the window with its calendar; closed, nothing is
    // lifted into a Popup.
    [[nodiscard]] bool agrees_with_itself() const noexcept;

protected:
    // The picker's natural size (layout study, stage A): the widest of a
    // few wide dates in its format and provider (September and December,
    // a Wednesday, two-digit day and hour), with the check box's room when
    // shown, the field insets and the button; one field line tall. A new
    // value never resizes it. Min-content equals max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_detached_from_window() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    enum class HitPart : std::uint8_t { none, check, body, arrow_up, arrow_down };

    [[nodiscard]] HitPart part_at(Point absolute) const noexcept;
    // The check box in reading order (left to right) on a field `height`
    // tall: drawn, its 14-unit box; where a press on it lands, with `slop`
    // the field's first 25 units over its height, without the box alone.
    [[nodiscard]] static Rect check_box_area(double height, bool slop, bool drawn) noexcept;
    void step_days(std::int32_t days);
    void open_drop_down();
    void close_drop_down();
    void commit_overlay_value(DateTimeValue chosen);
    void apply_range();
    void on_overlay_revoked();
    // The host closed a Popup window: the picker's closes the calendar.
    void on_popup_window_closed(std::size_t slot);

    BasicControlStyle style_;
    // Whether the picker shows its locale's provider (follows_host_locale),
    // and that provider with the locale generation it was made for.
    bool follows_host_locale_{true};
    mutable stxlib::Optional<std::uint64_t> locale_provider_generation_{};
    mutable DateTimeFormatProvider locale_provider_{};
    // Whether set_style supplied style_: its text then inks the field's text
    // and marks as authored colors (T4-1); otherwise the theme's stand.
    bool style_authored_{};
    HitPart pressed_part_{HitPart::none};
    HitPart activation_part_{HitPart::none};
    bool focused_{};
    // One opening of the calendar: its layer and calendar, the lease (with
    // the revocation subscription and the focus scope), the calendar's and
    // layer's subscriptions, and the picker Popup's closing subscription
    // while the calendar is lifted. Opening while open_drop_down begins the
    // scope; dropped_down reads open.
    struct DropDownOpening final {
        std::shared_ptr<Panel> layer{};
        Control::Ptr calendar{};
        OverlayLease lease{};
        SubscriptionToken commit{};
        SubscriptionToken cancel{};
        SubscriptionToken dismiss{};
        SubscriptionToken popup_closed{};
    };
    OverlayPresentation<DropDownOpening> presentation_{};
    // The calendar's Popup while it shows outside the owner's layer (owner,
    // 2026-11-08: pickers are Popups before 0.5); the host closing it
    // closes the calendar.
    PopupLift lift_;
    Event<DateTimeValue> value_changed_;
    Event<bool> checked_changed_;
    Event<bool> drop_down_changed_;
    // property_codemod begin DateTimePicker (tools/property_families/date_time_picker.json; generated, do not edit)
protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_value_changed();
    void on_format_changed();
    void on_font_changed();

private:
    friend struct DateTimePickerValueCapability<DateTimePicker>;
    friend struct DateTimePickerMinimumCapability<DateTimePicker>;
    friend struct DateTimePickerMaximumCapability<DateTimePicker>;
    friend struct DateTimePickerFormatPropertyCapability<DateTimePicker>;
    friend struct DateTimePickerCustomFormatCapability<DateTimePicker>;
    friend struct DateTimePickerFormatProviderCapability<DateTimePicker>;
    friend struct DateTimePickerShowCheckBoxCapability<DateTimePicker>;
    friend struct DateTimePickerCheckedCapability<DateTimePicker>;
    friend struct DateTimePickerShowUpDownCapability<DateTimePicker>;
    friend struct DateTimePickerDroppedDownCapability<DateTimePicker>;
    friend struct DateTimePickerDropDownAlignmentCapability<DateTimePicker>;
    friend struct FontCapability<DateTimePicker>;
    friend struct DateTimePickerStyleCapability<DateTimePicker>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(value)& cell, DateTimeValue& incoming);
    void written(const decltype(value)& cell);
    void prepare_write(const decltype(minimum)& cell, DateTimeValue& incoming);
    void written(const decltype(minimum)& cell);
    void prepare_write(const decltype(maximum)& cell, DateTimeValue& incoming);
    void written(const decltype(maximum)& cell);
    void prepare_write(const decltype(format)& cell, DateTimePickerFormat& incoming);
    void written(const decltype(format)& cell);
    void prepare_write(const decltype(custom_format)& cell, std::string& incoming);
    void written(const decltype(custom_format)& cell);
    void prepare_write(const decltype(format_provider)& cell, DateTimeFormatProvider& incoming);
    void written(const decltype(format_provider)& cell);
    void prepare_write(const decltype(show_check_box)& cell, bool& incoming);
    void written(const decltype(show_check_box)& cell);
    void prepare_write(const decltype(checked)& cell, bool& incoming);
    void written(const decltype(checked)& cell);
    void prepare_write(const decltype(show_up_down)& cell, bool& incoming);
    void written(const decltype(show_up_down)& cell);
    void write_view(const decltype(dropped_down)& cell, bool incoming);
    [[nodiscard]] bool read_view(const decltype(dropped_down)& cell) const;
    void prepare_write(const decltype(drop_down_alignment)& cell, DateTimeDropDownAlignment& incoming);
    void written(const decltype(drop_down_alignment)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void write_view(const decltype(style)& cell, BasicControlStyle incoming);
    [[nodiscard]] BasicControlStyle read_view(const decltype(style)& cell) const;
    // property_codemod end DateTimePicker
};

} // namespace gui_forms

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/controls/label_values.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/label_capabilities.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

// ic: gui_forms::Label: generated from include/gui_forms/controls/label.ic.toml by tools/ic_declarations.py; edit the
// ic: declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API Label : public Control, public LabelCapabilities<Label> {
public:
    explicit Label(StableId stable_id, std::string initial_text = {});

    // The font the label measures and paints with: its own `font` when set,
    // otherwise the theme typography of `text_style_role`.
    [[nodiscard]] FontSpec resolved_font() const noexcept;
    // The font its em and ch lengths are measured in: the resolved font,
    // scaled as text_font, before the label has measured any text.
    [[nodiscard]] FontSpec layout_font() const noexcept override;
    // The color the text paints in: Control's `fore_color` when set,
    // otherwise the theme's text color for a label.
    [[nodiscard]] Color foreground() const;
    [[nodiscard]] Event<const std::string&>& text_changed() noexcept {
        return text_changed_;
    }
    // The control this label names for assistive technology (UI Automation
    // LabeledBy, AppKit's title UI element, AT-SPI LABELLED_BY and
    // LABEL_FOR). Set, it is that control while it lives, and the label's
    // mnemonic focuses it (a pair's subject sets it, ContainerControl::
    // pair_children); unset (null), it is the control the label's mnemonic
    // focuses, the next Tab stop after the label, while use_mnemonic is on. The window relates the two when
    // it assembles its semantic snapshot: the control's node gets the
    // label as its labelled_by, and takes the label's name when its own
    // is empty. A control that has a name of its own and is not a field (a
    // button with text) keeps it and is not related. UI thread.
    void set_labelled_control(const Control::Ptr& control);
    // The control set by set_labelled_control, or null when none is set or
    // it is gone; the mnemonic's default is not reported here.
    [[nodiscard]] Control::Ptr labelled_control() const noexcept;

    [[nodiscard]] Size measure(Size available) override;
    // The first and the last line's baselines, as paint places them, when
    // the label is laid out at `width` and the height it measures there
    // (layout study, stage A); none without text.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    // Control's outsets, grown to the rectangle bounding the box turned by
    // `rotation` about its centre, which holds the turned text's ink.
    [[nodiscard]] Insets visual_outsets() const noexcept override;
    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members (see Control::Parts); its states are Control's.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry label;
    };
    [[nodiscard]] Parts parts() const;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    // Min-content is the widest unbreakable segment: the widest
    // whitespace-delimited word of any paragraph, so word wrapping never has
    // to break a word (CSS `overflow-wrap: break-word`). Max-content is the
    // widest paragraph unwrapped. Both include the 4 px text inset, and the
    // height is the wrapped height at that width. A label that does not wrap,
    // or has a requested width, answers both from its preferred size. The
    // label does not wrap within 4 px of content width, so when the widest
    // word is at most 4 px wide min-content equals max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // A requested width or height of 0 is the text's (coordinator ruling,
    // exhibit gap E12): wrapped lines at the arranged width with word wrap,
    // one line otherwise.
    [[nodiscard]] bool sizes_unrequested_extents_from_content() const noexcept override;
    // The lines of a label's text placed in its arranged bounds:
    // each line's drawing origin (left edge, snapped baseline) and width, and
    // the block the lines fill. Paint and published geometry share it.
    struct GUI_FORMS_API TextLayout final {
        std::vector<std::string> lines;
        std::vector<Point> origins;
        std::vector<double> widths;
        Rect block{};
    };

    [[nodiscard]] virtual std::string display_text() const;
    void paint_label_text(Painter& painter, std::string_view shown) const;
    // Measures with `painter` when one is given, otherwise with the window's
    // text metrics, which the host's raster painter provides.
    [[nodiscard]] TextLayout layout_label_text(std::string_view shown,
                                               Painter* painter) const;
    // The same, in bounds of size `arranged` rather than the arranged ones.
    [[nodiscard]] TextLayout layout_label_text_in(std::string_view shown, Painter* painter, Size arranged) const;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    // Measure with the text wrapped at `content_width_limit` (the width
    // inside the 4 px inset), clamped to `available`.
    [[nodiscard]] Size measure_wrapped_text(double content_width_limit,
                                            Size available) const;
    [[nodiscard]] double widest_unbreakable_segment(std::string_view shown,
                                                    FontSpec face) const;
    // The font entry's operations: the read is the resolved font, a reset
    // clears the label's own, and it serializes while the label has one.
    [[nodiscard]] BindingValue font_property_value() const;
    void reset_font();
    [[nodiscard]] bool font_serialized() const;
    [[nodiscard]] PropertyValueOrigin font_property_origin() const noexcept;
    // The fore_color entry, which replaces Control's in Label's table (the
    // schema keeps Label's: the resolved color, neither bindable nor
    // nullable). The write and reset go to Control's fore_color cell.
    [[nodiscard]] BindingValue fore_color_property_value() const;
    void write_fore_color_property(const BindingValue& value);
    void reset_fore_color_property();
    [[nodiscard]] bool fore_color_serialized() const;
    [[nodiscard]] PropertyValueOrigin fore_color_property_origin() const noexcept;
    [[nodiscard]] bool mnemonic_matches(
        char32_t character) const noexcept override;
    bool process_mnemonic_self(char32_t character) override;
    Event<const std::string&> text_changed_;
    // Observes only: the labelled control belongs to its own parent.
    std::weak_ptr<Control> labelled_control_{};
    // property_codemod begin Label (tools/property_families/label.json; generated, do not edit)
public:
    // Label's property table: Control's entries, then its own.
    static constexpr std::size_t label_property_count = Control::control_property_count + 7U;
    [[nodiscard]] static const std::array<PropertyEntry, label_property_count>& label_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; an override calls
    // the base. Only the properties with a Windows Forms On<Property>Changed
    // have one.
    virtual void on_text_changed();
    virtual void on_font_changed();
    virtual void on_alignment_changed();

private:
    friend struct TextCapability<Label>;
    friend struct LabelFontCapability<Label>;
    friend struct LabelAlignmentCapability<Label>;
    friend struct LabelVerticalAlignmentCapability<Label>;
    friend struct LabelTextWrappingCapability<Label>;
    friend struct LabelMaximumLinesCapability<Label>;
    friend struct LabelTextStyleRoleCapability<Label>;
    friend struct LabelLineSpacingCapability<Label>;
    friend struct LabelTextCaseTransformCapability<Label>;
    friend struct LabelUseMnemonicCapability<Label>;
    friend struct LabelRotationCapability<Label>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(text)& cell, std::string& incoming);
    void written(const decltype(text)& cell);
    void prepare_write(const decltype(font)& cell, stxlib::Optional<FontSpec>& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(alignment)& cell, HorizontalAlignment& incoming);
    void written(const decltype(alignment)& cell);
    void prepare_write(const decltype(vertical_alignment)& cell, VerticalAlignment& incoming);
    void written(const decltype(vertical_alignment)& cell);
    void prepare_write(const decltype(text_wrapping)& cell, TextWrapping& incoming);
    void written(const decltype(text_wrapping)& cell);
    void prepare_write(const decltype(maximum_lines)& cell, std::uint32_t& incoming);
    void written(const decltype(maximum_lines)& cell);
    void prepare_write(const decltype(text_style_role)& cell, TextStyleRole& incoming);
    void written(const decltype(text_style_role)& cell);
    // ic: Requires finite(incoming) and 4 * incoming >= 3 and incoming <= 3, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(line_spacing)& cell, double& incoming);
    void written(const decltype(line_spacing)& cell);
    void prepare_write(const decltype(text_case_transform)& cell, TextCaseTransform& incoming);
    void written(const decltype(text_case_transform)& cell);
    void prepare_write(const decltype(use_mnemonic)& cell, bool& incoming);
    void written(const decltype(use_mnemonic)& cell);
    void prepare_write(const decltype(rotation)& cell, double& incoming);
    void written(const decltype(rotation)& cell);
    // property_codemod end Label
};

} // namespace gui_forms

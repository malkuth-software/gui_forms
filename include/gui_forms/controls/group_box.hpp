#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/group_box_capabilities.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace gui_forms {

class GUI_FORMS_API GroupBox : public Panel, public GroupBoxCapabilities<GroupBox> {
public:
    explicit GroupBox(StableId stable_id, std::string initial_text = {});

    // Raised after `text` changes, with the new caption (Windows Forms'
    // TextChanged).
    [[nodiscard]] Event<const std::string&>& text_changed() noexcept { return text_changed_; }

    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // The parts it publishes, as dot members: a face, the frame and the caption.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
        PartGeometry caption;
    };
    [[nodiscard]] Parts parts() const;

    // In flow (layout study, stage C): a group box with a visible child
    // docked to fill, typically a FlexPanel or GridPanel, measures through
    // it: the caption band, the padding, the child's margin and its size.
    // A requested extent wins on its axis unless auto_size is set. Without
    // such a child it measures as a Panel, by its bounds.
    [[nodiscard]] Size measure(Size available) override;

protected:
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // The caption band: docked children sit below the caption, as in
    // Windows Forms (its DisplayRectangle). Children placed by bounds keep
    // their coordinates.
    [[nodiscard]] Insets dock_insets() const noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    [[nodiscard]] std::string caption_text() const;
    // The background block behind the caption; its width follows the
    // estimated caption width, as paint has always used.
    [[nodiscard]] Rect caption_bounds() const;

private:
    // The visible child docked to fill, or null.
    [[nodiscard]] Control* fill_child() const noexcept;
    [[nodiscard]] Size measure_through_fill(Control& content, const LayoutConstraint& constraint);
    [[nodiscard]] bool mnemonic_matches(
        char32_t character) const noexcept override;
    bool process_mnemonic_self(char32_t character) override;
    Event<const std::string&> text_changed_{};
    // property_codemod begin GroupBox (tools/property_families/group_box.json; generated, do not edit)
public:
    // GroupBox's property table: Panel's entries, then its own.
    static constexpr std::size_t group_box_property_count = Panel::panel_property_count + 2U;
    [[nodiscard]] static const std::array<PropertyEntry, group_box_property_count>& group_box_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; an override calls
    // the base. Only the properties with a Windows Forms On<Property>Changed
    // have one.
    virtual void on_text_changed();
    virtual void on_font_changed();

private:
    friend struct TextCapability<GroupBox>;
    friend struct FontCapability<GroupBox>;
    friend struct GroupBoxUseMnemonicCapability<GroupBox>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(text)& cell, std::string& incoming);
    void written(const decltype(text)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(use_mnemonic)& cell, bool& incoming);
    void written(const decltype(use_mnemonic)& cell);
    // property_codemod end GroupBox
};

} // namespace gui_forms

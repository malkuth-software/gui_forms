#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/controls/panel.hpp"
#include "gui_forms/controls/choice_group_values.hpp"
#include "gui_forms/controls/choice_group_capabilities.hpp"
#include "gui_forms/detail/scalar_binding.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gui_forms {

struct GUI_FORMS_API ChoiceItem final {
    std::int32_t id{};
    GUI_FORMS_LOCALIZABLE(text) std::string label{};
    std::string glyph{};
    ImageId image{};
    GUI_FORMS_LOCALIZABLE(accessible_name) std::string accessible_name{};
};

// A set of mutually exclusive choices, one button per item, with
// radio-group semantics and arrow-key selection. `presentation` draws them
// as a row of buttons or as a segmented control: one
// track, the items as segments over it, and a selection indicator behind
// the selected segment. The segmented presentation adds the custom state
// `segmented` and publishes the `track` and `selection` parts; the
// indicator is a keyed part, so the theme's engine may move it between
// segments, and does not when motion is reduced.
class GUI_FORMS_API ChoiceGroup final : public Panel, public ChoiceGroupCapabilities<ChoiceGroup> {
public:
    explicit ChoiceGroup(StableId id);
    ~ChoiceGroup() override;
    void set_items(std::vector<ChoiceItem> items);
    // Borrowed: the next set_items ends the views lent so far (the sanitizer
    // tree reports a later use).
    [[nodiscard]] BorrowedSpan<ChoiceItem> items() const noexcept;
    void bind(Value<std::int32_t>& selection);
    void unbind() noexcept;
    // Raised after a change of selected_index, with the new index.
    [[nodiscard]] Event<std::int32_t>& changed() noexcept { return selected_index_changed_; }
    [[nodiscard]] Event<std::int32_t>& activated() noexcept { return activated_; }
    [[nodiscard]] Button& item(std::int32_t index) const;
    [[nodiscard]] Control* part(std::string_view name, std::int32_t index) const;
    // Given no size (no requested bounds on an axis), the group is its
    // items side by side at the widest item's width and the tallest item's
    // height, inside its padding (and the segmented track's inset): the
    // size arrange shares among them. A requested axis keeps its size.
    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_key_bubble(KeyEvent& event) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // roving: the chosen item is the Tab stop; the arrow keys choose
    // another, wrapping.
    [[nodiscard]] KeyboardNavigation keyboard_navigation() const noexcept override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] AnatomyStateSet anatomy_states() const override;
    // The parts it publishes, as dot members: Panel's parts, then the segmented
    // presentation's track (the whole strip) and selection (the indicator
    // behind the selected segment). Both are absent in the buttons
    // presentation, and the selection while nothing is selected.
    struct GUI_FORMS_API Parts final {
        Panel::Parts panel;
        PartGeometry track;
        PartGeometry selection;
    };
    [[nodiscard]] Parts parts() const;

protected:
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;

private:
    struct Entry;
    struct Revision;
    struct ItemClick;
    struct ItemAvailability;
    void refresh_tab_stop();
    void activate_item(std::int32_t id);
    void apply_selection(std::int32_t index);
    void validate_selection(std::int32_t index) const;
    void validate_local_selection(std::int32_t index) const;
    // validate_local_selection as a result: false when the range or a bound
    // Value refuses `index` (input paths must not throw).
    [[nodiscard]] bool local_selection_accepted(std::int32_t index) const;
    // The bounds of the segment at `index` of `count` in a segmented group
    // of `size`, in local coordinates: shares of the track inside a small
    // inset whose edges are rounded to device pixels at the window's scale
    // (1 outside a window), so the segments tile with no gap or overlap and
    // their widths differ by at most one device pixel.
    [[nodiscard]] Rect segment_bounds(std::size_t index, std::size_t count, Size size) const noexcept;
    [[nodiscard]] Rect selection_bounds() const;
    // The selection binding's getter and setter (ScalarBinding names members).
    [[nodiscard]] std::int32_t bound_selected_index() const noexcept { return selected_index.read(); }
    void write_bound_selected_index(std::int32_t index);
    Event<std::int32_t> selected_index_changed_;
    std::unique_ptr<detail::ScalarBinding<ChoiceGroup, std::int32_t>> binding_{};
    std::shared_ptr<Revision> revision_{};
    Event<std::int32_t> activated_{};
    bool replacing_{};
    // property_codemod begin ChoiceGroup (tools/property_families/choice_group.json; generated, do not edit)
public:
    // ChoiceGroup's property table: Panel's entries, then its own.
    static constexpr std::size_t choice_group_property_count = Panel::panel_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, choice_group_property_count>& choice_group_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    // The routed form of a key the raisers left unhandled.
    void handle_key(KeyEvent& event);
    friend struct ChoiceGroupPresentationCapability<ChoiceGroup>;
    friend struct ChoiceGroupSelectedIndexCapability<ChoiceGroup>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(presentation)& cell, ChoiceGroupPresentation& incoming);
    void written(const decltype(presentation)& cell);
    void prepare_write(const decltype(selected_index)& cell, std::int32_t& incoming);
    void written(const decltype(selected_index)& cell);
    // property_codemod end ChoiceGroup
};

} // namespace gui_forms

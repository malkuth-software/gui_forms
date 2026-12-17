#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/inspection/inspection_types.hpp"
#include "gui_forms/controls/property_list_capabilities.hpp"
#include "gui_forms/types/string/string.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class GUI_FORMS_API PropertyList final : public Panel, public PropertyListCapabilities<PropertyList> {
public:
    explicit PropertyList(StableId stable_id);
    ~PropertyList() override;

    [[nodiscard]] std::span<const PropertyGroupSpec> groups() const& noexcept;
    std::span<const PropertyGroupSpec> groups() const&& = delete;
    void set_groups(std::vector<PropertyGroupSpec> groups);
    bool set_value(std::string_view row_id, std::string value);
    bool set_description(std::string_view row_id, std::string description);
    bool set_validation(std::string_view row_id, std::string message);
    bool set_reset_enabled(std::string_view row_id, bool enabled);
    bool set_group_expanded(std::string_view group_id, bool expanded);
    bool set_row_expanded(std::string_view row_id, bool expanded);
    [[nodiscard]] stxlib::Optional<bool> row_expanded(
        std::string_view row_id) const;
    [[nodiscard]] stxlib::Optional<gui_forms::String> value(
        std::string_view row_id) const;
    [[nodiscard]] Control::Ptr editor(std::string_view row_id) const;
    bool replace_editor(std::string_view row_id, Control::Ptr editor);
    [[nodiscard]] std::shared_ptr<Button> reset_button(
        std::string_view row_id) const;
    void set_header_content(Control::Ptr content, double height);
    [[nodiscard]] Control::Ptr header_content() const noexcept;
    // Whether the list's state agrees with itself (state hunt, 2026-11-23):
    // one row record per row of the groups, in order, each editor and reset
    // button a child of the list, and the header a child. For tests and
    // diagnostics.
    [[nodiscard]] bool agrees_with_itself() const noexcept;

    [[nodiscard]] double content_height() const noexcept;

    [[nodiscard]] Event<const PropertyValueChange&>& value_changed() noexcept {
        return value_changed_;
    }
    [[nodiscard]] Event<const PropertyValueChange&>& value_committed() noexcept {
        return value_committed_;
    }
    [[nodiscard]] Event<const PropertyGroupChange&>& group_changed() noexcept {
        return group_changed_;
    }
    [[nodiscard]] Event<const PropertyRowExpansionChange&>&
    row_expansion_changed() noexcept { return row_expansion_changed_; }
    [[nodiscard]] Event<const PropertyResetRequest&>& reset_requested() noexcept {
        return reset_requested_;
    }

    [[nodiscard]] Size measure(Size available) override;

protected:
    // Takes the area it is given (measure echoes it), so it has no content
    // minimum: asked for min-content on an axis its measure leaves
    // unbounded, it answers 0 there (min_content_within), and a
    // content-sized track or line holding it does not grow without bound.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;

public:
    void arrange(Rect final_bounds) override;
    // True: its rows lie in a scrolled space of its own (scroll_offset), so
    // an overflow scrolls them rather than scaling them.
    [[nodiscard]] bool content_scrolls() const noexcept override;
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    void on_focus_changed(bool focused) override;
    // Each shown expander's hit area (collect_hit_areas): a group's and an
    // expandable row's 10-unit square, and where a press on it lands.
    void append_hit_areas(std::vector<HitArea>& areas) const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    [[nodiscard]] std::string semantic_virtual_parent_of(const Control& child) const override;
    // selection: Up, Down, Home, End and the page keys move the selected
    // row; Tab enters only its editor and reset button.
    [[nodiscard]] KeyboardNavigation keyboard_navigation() const noexcept override;
    // A focused editor or reset button, however deep, selects its row and
    // scrolls it wholly into view.
    bool reveal_focused_descendant(const Control& descendant) override;
    // The names shortened with an ellipsis, each with its full name as its
    // tooltip (as Windows Forms' PropertyGrid shows it).
    [[nodiscard]] std::vector<SemanticNode> tool_tip_items() const override;
    bool on_semantic_child_action(std::string_view stable_id,
                                  SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(
        std::size_t item) const override;
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
    };
    [[nodiscard]] Parts parts() const;
    struct GUI_FORMS_API ItemParts final {
        PartGeometry group_header;
        PartGeometry group_expander;
        PartGeometry group_title;
        PartGeometry property_row;
        PartGeometry property_name;
        PartGeometry property_value;
        PartGeometry row_expander;
        PartGeometry validation;
        PartGeometry row_divider;
    };
    struct GUI_FORMS_API ItemStates final {
        bool open{};
        bool closed{};
        bool invalid{};
        bool read_only{};
        bool disabled{};
        bool group_header{};
    };
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    // The items currently realized, in paint order.
    [[nodiscard]] std::vector<Item> realized_items() const;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void publish_realized_item_geometry(std::size_t item,
                                        std::span<PartGeometry> geometry) const override;

private:
    struct Impl;
    // One drawn row: a group header, or a visible property row of an
    // expanded group. `group_y` is a group header's top in local coordinates.
    struct ItemEntry final {
        bool group{};
        std::size_t group_index{};
        std::size_t row_index{};
        double group_y{};
    };
    [[nodiscard]] std::vector<ItemEntry> item_entries() const;
    // The item declaration of `entry` (a group header or a property row):
    // what publish_realized_item_geometry publishes, with where and in
    // which states on_paint draws each part as drawn facts.
    [[nodiscard]] ItemParts entry_parts(const ItemEntry& entry) const;
    std::unique_ptr<Impl> impl_;
    Event<const PropertyValueChange&> value_changed_;
    Event<const PropertyValueChange&> value_committed_;
    Event<const PropertyGroupChange&> group_changed_;
    Event<const PropertyRowExpansionChange&> row_expansion_changed_;
    Event<const PropertyResetRequest&> reset_requested_;
    // property_codemod begin PropertyList (tools/property_families/property_list.json; generated, do not edit)
protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; otherwise it does
    // nothing (the class is final: nothing overrides it in C++). Only the
    // properties with a Windows Forms On<Property>Changed have one.
    void on_font_changed();

private:
    // The routed form of a key the raisers left unhandled.
    void handle_key(KeyEvent& event);
    // The target phase in the routed form, from the mouse raisers.
    void handle_pointer(PointerEvent& event);
    friend struct PropertyListHeaderHeightCapability<PropertyList>;
    friend struct PropertyListLabelWidthCapability<PropertyList>;
    friend struct PropertyListFontCapability<PropertyList>;
    friend struct PropertyListRowHeightCapability<PropertyList>;
    friend struct PropertyListScrollOffsetCapability<PropertyList>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void write_view(const decltype(header_height)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(header_height)& cell) const;
    void write_view(const decltype(label_width)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(label_width)& cell) const;
    void write_view(const decltype(font)& cell, FontSpec incoming);
    [[nodiscard]] FontSpec read_view(const decltype(font)& cell) const;
    void write_view(const decltype(row_height)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(row_height)& cell) const;
    void write_view(const decltype(scroll_offset)& cell, double incoming);
    [[nodiscard]] double read_view(const decltype(scroll_offset)& cell) const;
    // property_codemod end PropertyList
};

} // namespace gui_forms

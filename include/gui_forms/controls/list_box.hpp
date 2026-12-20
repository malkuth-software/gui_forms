#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/list_box_values.hpp"
#include "gui_forms/controls/list_control.hpp"
#include "gui_forms/controls/text_items_capability.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/list_box_capabilities.hpp"

#include <stxlib/optional.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

struct GUI_FORMS_API ListSelectionChange final {
    std::vector<std::size_t> previous;
    std::vector<std::size_t> current;
    stxlib::Optional<std::size_t> active_index;
};

// ic: gui_forms::ListBox: generated from include/gui_forms/controls/list_box.ic.toml by tools/ic_declarations.py; edit
// ic: the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API ListBox : public ListControl, public TextItemsCapability<ListBox>, public ListBoxCapabilities<ListBox> {
public:
    explicit ListBox(StableId stable_id);

    // The items are the `items` cell (TextItemsCapability): edits keep the
    // selection on its items (remapped through each edit, or cleared from
    // an item an edit removes) and repaint only the shown rows they reach,
    // at the next flush.
    void set_item_stable_ids(std::vector<std::string> stable_ids);
    [[nodiscard]] std::string item_stable_id(std::size_t index) const;
    [[nodiscard]] std::span<const std::size_t> selected_indices() const& noexcept {
        return std::span<const std::size_t>(selected_.data(), selected_.size());
    }
    std::span<const std::size_t> selected_indices() const&& = delete;
    // selected_index() (the first selected item) and selected_index_changed
    // are ListControl's; selected_index_changed follows selection_changed.
    void select_index(std::size_t index, bool extend = false, bool toggle = false);
    void clear_selection();

    [[nodiscard]] Event<const ListSelectionChange&>& selection_changed() noexcept {
        return selection_changed_;
    }
    [[nodiscard]] Event<std::size_t>& item_activated() noexcept {
        return item_activated_;
    }
    // Raised with the new top row (top_index) when the first visible row
    // moves: a write of top_index, a scroll, a row made visible by the
    // selection or the keyboard, or an item edit that clamps it. Raised once
    // per move, after the move; never for a write of the current row.
    [[nodiscard]] Event<std::size_t>& top_index_changed() noexcept {
        return top_index_changed_;
    }

    void on_paint(Painter& painter, Rect local_damage) override;
    void arrange(Rect final_bounds) override;
    // The first row's label baseline, as paint places it.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // A finger pans the rows when they overflow (TouchAction); its pan
    // position is the top row in logical units plus the offset a precise
    // wheel left in it, and its snap travel is the way to the row boundary
    // its scroll_snap rests on (scrollable_control/row_scroll.hpp).
    [[nodiscard]] TouchDeclaration touch_declaration(Point window_position) const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    bool on_semantic_child_action(std::string_view stable_id,
                                  SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(
        std::size_t item) const override;
    // The parts it publishes, as dot members. Rows are an item system: each
    // realized row is a value record, not a control.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
        PartGeometry well;
        PartGeometry content;
    };
    // The parts of one realized item, as dot members.
    struct GUI_FORMS_API ItemParts final {
        PartGeometry row;
        PartGeometry label;
        PartGeometry row_focus;
    };
    // The states of one realized item, as dot members.
    struct GUI_FORMS_API ItemStates final {
        bool selected{};
        bool hot{};
        bool current{};
    };
    // One realized item, a value record, not a control: its index, its semantic
    // node's stable ID, its parts and its states.
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    [[nodiscard]] Parts parts() const;
    // The rows currently realized, top to bottom; `index` is the row's model
    // position and `stable_id` its semantic virtual child's identity.
    [[nodiscard]] std::vector<Item> realized_items() const;

protected:
    // The list's natural size (layout study, stage A), like an HTML
    // `<select size>`: natural_rows rows of item_height tall and the widest
    // item (twenty ch of the font without items) wide, with the well and
    // the row text's insets; min-content equals max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // The rows a list is tall by nature, as `<select>` with no size shows
    // as a list box.
    static constexpr std::size_t natural_rows = 4U;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;

    // ListBox's own pointer and key handling, which its raisers run before
    // raising the event. A derived list that handles first calls them in
    // its own raisers and then raises the event through Control (mouse) or
    // ListControl (keys), not through ListBox's raisers. list_pointer
    // takes a press, release, move or wheel (by arguments.action).
    void list_pointer(MouseEventArgs& arguments);
    void list_pointer_left();
    void list_key_down(KeyEventArgs& arguments);
    // Called by the items' prepare_edit after ListBox's own checks, before
    // anything changes: a subclass readies its per-item state (reserving)
    // or refuses the edit by throwing.
    virtual void on_items_changing(const CollectionEdit& edit);
    // Called by the items' written hook after the items are stored and the
    // selection remapped, before the selection change is raised: a
    // subclass brings its per-item state to the edit. It must not throw;
    // what it allocates it reserved in on_items_changing.
    virtual void on_items_changed(const CollectionEdit& edit) noexcept;
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    [[nodiscard]] virtual double row_text_left() const noexcept;
    virtual void paint_row_adornment(Painter& painter, std::size_t index,
                                     Rect row_bounds, bool selected,
                                     bool focused) const;
    [[nodiscard]] stxlib::Optional<std::size_t> active_index_for_extension()
        const noexcept { return active_index_; }
    [[nodiscard]] bool focused_for_extension() const noexcept { return focused_; }
    [[nodiscard]] stxlib::Optional<std::size_t> index_at(
        Point absolute) const noexcept;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void publish_realized_item_geometry(std::size_t item,
                                        std::span<PartGeometry> geometry) const override;
    // The model position of a realized row. Throws std::out_of_range for an
    // item past realized_item_count().
    [[nodiscard]] std::size_t realized_item_index(std::size_t item) const;
    // A realized row's own parts in local coordinates, clipped to the list's
    // content.
    [[nodiscard]] ItemParts list_item_parts(std::size_t item) const;
    // The row's states the list itself tracks.
    [[nodiscard]] AnatomyStateSet list_item_states(std::size_t index) const;

private:
    friend struct TextItemsCapability<ListBox>;

    // The items' hooks: require_mutable, UTF-8 and the remapped selection
    // first; then the stable identities, selection, window and damage.
    void prepare_edit(const decltype(items)& cell, const CollectionEdit& edit, std::span<std::string> incoming);
    void written(const decltype(items)& cell, const CollectionEdit& edit);
    // Takes the items' pending damage (in arrange, at the flush) and
    // repaints the shown rows it reaches; the whole list when the shown
    // window moved.
    void settle_items_damage(bool window_moved);
    // The `items` property (text_items_property.hpp).
    [[nodiscard]] BindingValue items_property_value() const;
    void set_items_property(const BindingValue& value);
    void reset_items_property();
    [[nodiscard]] bool should_serialize_items_property() const noexcept;
    void apply_selection(std::vector<std::size_t> selection,
                         stxlib::Optional<std::size_t> active);
    void ensure_visible(std::size_t index);
    [[nodiscard]] std::size_t visible_row_count() const noexcept;
    // The lowest top row: the last item at the bottom, no empty rows below.
    [[nodiscard]] std::size_t last_top_index() const noexcept;
    // How far up a precise wheel left the rows within the top row: the
    // offset while the top row is the one it was set for, else zero.
    [[nodiscard]] double top_row_offset() const noexcept;
    // Raises top_index_changed when the top row is not the one last raised.
    void report_top_index();
    // Repaints one shown row; nothing for a row outside the shown window.
    void invalidate_row(std::size_t index);
    void set_hovered_row(stxlib::Optional<std::size_t> next);
    // The index of an authored stable item ID, or none.
    [[nodiscard]] stxlib::Optional<std::size_t> index_of_item_stable_id(std::string_view stable_id);

    // Orders indices into item_stable_ids_ by the identity they name.
    struct StableIdOrder {
        const std::vector<std::string>* ids{};
        [[nodiscard]] bool operator()(std::size_t left, std::size_t right) const noexcept {
            return (*ids)[left] < (*ids)[right];
        }
        [[nodiscard]] bool operator()(std::size_t left, std::string_view right) const noexcept {
            return std::string_view((*ids)[left]) < right;
        }
    };

    std::vector<std::string> item_stable_ids_;
    // Indices into item_stable_ids_ sorted by identity, for the semantic
    // action lookup; emptied whenever the identities change and rebuilt on
    // the next lookup.
    std::vector<std::size_t> stable_id_order_;
    std::vector<std::size_t> selected_;
    // The selection an edit leaves, made by prepare_edit before the edit
    // is stored; after the written hook swaps it in, the selection before
    // the edit, for the change event. Reused across edits.
    std::vector<std::size_t> edit_selection_;
    // The replaced rows taken at a settle; reused across flushes.
    std::vector<std::uint32_t> settled_rows_;
    stxlib::Optional<std::size_t> active_index_;
    stxlib::Optional<std::size_t> anchor_index_;
    stxlib::Optional<std::size_t> hovered_index_;
    std::size_t top_index_{};
    // The top row top_index_changed last reported.
    std::size_t reported_top_index_{};
    // Where a precise wheel left the list within its top row
    // (row_scroll.hpp): the rows stand row_offset_ higher while the top row
    // is row_offset_top_; any other move of the top row leaves them on a
    // boundary (top_row_offset).
    double row_offset_{};
    std::size_t row_offset_top_{};
    bool focused_{};
    Event<const ListSelectionChange&> selection_changed_;
    Event<std::size_t> item_activated_;
    Event<std::size_t> top_index_changed_;
    // property_codemod begin ListBox (tools/property_families/list_box.json; generated, do not edit)
public:
    // ListBox's property table: Panel's entries, then its own.
    static constexpr std::size_t list_box_property_count = Panel::panel_property_count + 2U;
    [[nodiscard]] static const std::array<PropertyEntry, list_box_property_count>& list_box_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

protected:
    // on_<property>_changed runs after a changed write's store and touch and
    // raises the property's change event, if it has one; an override calls
    // the base. Only the properties with a Windows Forms On<Property>Changed
    // have one.
    virtual void on_font_changed();

private:
    friend struct ListBoxSelectionModeCapability<ListBox>;
    friend struct ListBoxTopIndexCapability<ListBox>;
    friend struct ListBoxItemHeightCapability<ListBox>;
    friend struct FontCapability<ListBox>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(selection_mode)& cell, ListSelectionMode& incoming);
    void written(const decltype(selection_mode)& cell);
    void write_view(const decltype(top_index)& cell, std::size_t incoming);
    [[nodiscard]] std::size_t read_view(const decltype(top_index)& cell) const;
    // ic: Requires finite(incoming) and incoming >= 12 and incoming <= 256, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(item_height)& cell, double& incoming);
    void written(const decltype(item_height)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    // property_codemod end ListBox
};

} // namespace gui_forms

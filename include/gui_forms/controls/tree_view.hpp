#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/scheduler.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/tree_view_capabilities.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

namespace detail {
class CutOffTextRevealer;
} // namespace detail

struct GUI_FORMS_API TreeViewItem final {
    std::string stable_id;
    GUI_FORMS_LOCALIZABLE(text) std::string text;
    std::size_t depth{};
    bool expandable{};
    bool expanded{};
    bool enabled{true};
    std::string image_key{};
};

struct GUI_FORMS_API TreeSelectionChange final {
    std::string previous_id;
    std::string current_id;
};

struct GUI_FORMS_API TreeExpansionChange final {
    std::string stable_id;
    bool expanded{};
};

// A retained, flat-model tree. Only visible rows are painted and published as
// semantic children; item identity and expansion state remain stable while
// descendants are unrealized.
// ic: gui_forms::TreeView: generated from include/gui_forms/controls/tree_view.ic.toml by tools/ic_declarations.py;
// ic: edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API TreeView final : public Panel, public TreeViewCapabilities<TreeView> {
public:
    explicit TreeView(StableId stable_id);
    ~TreeView() override;

    [[nodiscard]] BorrowedSpan<TreeViewItem> items() const& noexcept { return detail::lend_view(items_); }
    BorrowedSpan<TreeViewItem> items() const&& = delete;
    void set_items(std::vector<TreeViewItem> items);
    [[nodiscard]] std::string_view active_id() const& noexcept {
        return active_id_;
    }
    std::string_view active_id() const&& = delete;
    [[nodiscard]] bool expanded(std::string_view stable_id) const;
    void set_expanded(std::string_view stable_id, bool expanded);
    // Bulk expansion (the D3 demonstrator's I8). Each changes every item it
    // names, rebuilds the visible rows once, then raises expansion_changed
    // once per changed item in model order; a handler that disposes the
    // view stops the rest. Nothing changed raises nothing.
    // Expands every expandable item.
    void expand_all();
    // Collapses every expanded item. A selection hidden by the collapse
    // moves to its nearest visible ancestor after the events, as with
    // set_expanded.
    void collapse_all();
    // Expands each ancestor of `stable_id` and scrolls its row into view.
    // Throws std::out_of_range, changing nothing, when the ID is not in
    // the model.
    void expand_to(std::string_view stable_id);
    [[nodiscard]] std::size_t top_row() const noexcept { return top_row_; }
    void set_top_row(std::size_t row);

    [[nodiscard]] Event<const TreeSelectionChange&>& selection_changed() noexcept {
        return selection_changed_;
    }
    [[nodiscard]] Event<const TreeExpansionChange&>& expansion_changed() noexcept {
        return expansion_changed_;
    }
    [[nodiscard]] Event<const std::string&>& item_activated() noexcept {
        return item_activated_;
    }

    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_text_input(TextInputEvent& event) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // Each shown expander's hit area (collect_hit_areas): the 12-unit
    // square drawn, and the band a press on it lands in (expander_area,
    // which the press reads).
    void append_hit_areas(std::vector<HitArea>& areas) const override;
    // A finger pans the rows when they overflow (TouchAction); its pan
    // position is the top row in logical units plus the offset a
    // precise wheel left in the top row; its snap travel is the way to the
    // row boundary its scroll_snap rests on (scrollable_control/row_scroll.hpp).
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
    // The parts it publishes, as dot members.
    struct GUI_FORMS_API Parts final {
        ScrollableControl::Parts scrollable;
        PartGeometry face;
        PartGeometry edge;
        PartGeometry content;
    };
    [[nodiscard]] Parts parts() const;
    // The parts of one realized item, as dot members.
    struct GUI_FORMS_API ItemParts final {
        PartGeometry row;
        PartGeometry expander;
        PartGeometry icon;
        PartGeometry label;
        PartGeometry row_focus;
    };
    // The states of one realized item, as dot members.
    struct GUI_FORMS_API ItemStates final {
        bool selected{};
        bool hot{};
        bool current{};
        bool open{};
        bool closed{};
        bool disabled{};
    };
    // One realized item, a value record, not a control: its index, its semantic
    // node's stable ID, its parts and its states.
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    // The items currently realized, in paint order.
    [[nodiscard]] std::vector<Item> realized_items() const;

protected:
    // Its natural size (collection_view_natural_size, layout study stage
    // A), where its container does not stretch it; min-content equals
    // max-content.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_attached_to_window() override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void publish_realized_item_geometry(std::size_t item,
                                        std::span<PartGeometry> geometry) const override;

private:
    // Throws std::out_of_range for an item past realized_item_count().
    void require_realized_item(std::size_t item) const;
    // The item declaration of realized row `item` (in range): what
    // publish_realized_item_geometry publishes, with where and in which
    // states on_paint draws each part as drawn facts.
    [[nodiscard]] ItemParts item_parts(std::size_t item) const;
    // Realized row `item`'s expander in local units, as shown (mirrored
    // right to left): drawn, its 12-unit square; with `slop`, where a
    // press on it lands, from 3 units before the square's start to 12
    // after the arrow, over the whole row; without, the square alone.
    [[nodiscard]] Rect expander_area(std::size_t item, bool slop, bool drawn) const;
    // Repaints the uncut plate of visible row `row` when it is shown; a row
    // outside the shown window has nothing on screen to repaint.
    void invalidate_row(std::size_t row);
    void on_image_list_changed(const ImageListChange& change);
    void rebuild_visible();
    // Sets `expanded` on the items at `indices` (ascending, each expandable
    // and currently the other way), then rebuilds, invalidates and raises
    // the events as the bulk calls describe.
    void apply_expansion(std::span<const std::size_t> indices, bool expanded);
    [[nodiscard]] stxlib::Optional<std::size_t> item_index(
        std::string_view stable_id) const noexcept;
    [[nodiscard]] stxlib::Optional<std::size_t> visible_row_at(
        Point absolute) const noexcept;
    [[nodiscard]] std::size_t visible_row_count() const noexcept;
    // The visible row of the item `id`, or none when it is gone or hidden.
    [[nodiscard]] stxlib::Optional<std::size_t> visible_row_of(std::string_view id) const;
    // One past the last row shown: the fully visible rows and the one cut
    // off below them. The row count of painting and the realized items;
    // semantics stops at the fully visible rows.
    [[nodiscard]] std::size_t shown_row_end() const noexcept;
    // How far up a precise wheel left the rows within the top row: the
    // offset while the top row is the one it was set for, else zero.
    [[nodiscard]] double top_row_offset() const noexcept;
    void ensure_visible(std::size_t visible_row);
    void select_visible_row(std::size_t visible_row, bool activate);
    void type_select(std::string_view text);
    // Where a row's text starts, in local x: after its indent, its
    // expander and its image slot.
    [[nodiscard]] double text_left(const TreeViewItem& item, double row_height) const;
    // Reveals the node text of `visible_row` in place when the view's edge
    // cuts it off, else conceals any reveal (detail::CutOffTextRevealer).
    void reveal_cut_off_text(std::size_t visible_row);
    void conceal_cut_off_text() noexcept;

    detail::LendingVector<TreeViewItem> items_;
    std::vector<std::size_t> visible_;
    std::string selected_id_;
    std::string active_id_;
    stxlib::Optional<std::size_t> hovered_row_;
    // The in-place reveal of the hovered node's cut-off text; owned,
    // created with the view.
    std::unique_ptr<detail::CutOffTextRevealer> reveal_;
    stxlib::Optional<std::size_t> pressed_row_;
    std::uint32_t pressed_click_count_{1U};
    bool pressed_expander_{};
    std::size_t top_row_{};
    // Where a precise wheel left the tree within its top row
    // (row_scroll.hpp): the rows stand row_offset_ higher while the top row
    // is row_offset_top_; any other move of the top row leaves them on a
    // boundary (top_row_offset).
    double row_offset_{};
    std::size_t row_offset_top_{};
    std::string type_prefix_;
    IntervalPoint last_type_time_{};
    bool focused_{};
    SubscriptionToken image_list_changed_;
    Event<const TreeSelectionChange&> selection_changed_;
    Event<const TreeExpansionChange&> expansion_changed_;
    Event<const std::string&> item_activated_;
    // property_codemod begin TreeView (tools/property_families/tree_view.json; generated, do not edit)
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
    friend struct TreeViewSelectedIdCapability<TreeView>;
    friend struct TreeViewItemHeightCapability<TreeView>;
    friend struct TreeViewIndentationCapability<TreeView>;
    friend struct TreeViewShowExpandersCapability<TreeView>;
    friend struct FontCapability<TreeView>;
    friend struct TreeViewImageListCapability<TreeView>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void write_view(const decltype(selected_id)& cell, std::string incoming);
    [[nodiscard]] std::string read_view(const decltype(selected_id)& cell) const;
    // ic: Requires finite(incoming) and incoming >= 14 and incoming <= 256, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(item_height)& cell, double& incoming);
    void written(const decltype(item_height)& cell);
    // ic: Requires finite(incoming) and incoming >= 8 and incoming <= 96, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(indentation)& cell, double& incoming);
    void written(const decltype(indentation)& cell);
    void prepare_write(const decltype(show_expanders)& cell, bool& incoming);
    void written(const decltype(show_expanders)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(image_list)& cell, std::shared_ptr<ImageList>& incoming);
    void written(const decltype(image_list)& cell);
    // property_codemod end TreeView
};

} // namespace gui_forms

#pragma once

#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/container_control.hpp"
#include "gui_forms/layout/flex_solver/flex_solver.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"
#include "gui_forms/layout/positioning/positioning.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/controls/flex_panel_capabilities.hpp"

#include <stxlib/vector.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace gui_forms {

// One child's flex item properties (CSS Flexbox's names; PLAN section 2.2).
// The panel keeps one per child, keyed by its runtime id and dropped when
// the child leaves. Margins are the child's own `margin`; `auto_margin`
// marks the sides that are `auto` instead. The child's minimum_size and
// maximum_size still bound it after these sizes are applied.
struct GUI_FORMS_API FlexItemLayout final {
    // flex-grow, flex-shrink, flex-basis and order.
    FlexItemStyle flex{};
    // `auto` takes the panel's align_items.
    LayoutAlignment align_self{LayoutAlignment::automatic};
    // CSS width and height: `auto` sizes the item from its content; a
    // length or a percentage of the panel's content box is definite.
    SizeValue width{};
    SizeValue height{};
    // `auto` is CSS's automatic minimum, the content's minimum size (owner
    // decision L-Q3); a length sets it.
    SizeValue min_width{};
    SizeValue min_height{};
    SizeValue max_width{SizeKind::none, {}};
    SizeValue max_height{SizeKind::none, {}};
    BoxSides<bool> auto_margin{};
    // `position` and the insets (PLAN section 2.5): a relative item is
    // offset after layout without moving its neighbors; an absolute item
    // leaves the flow and is placed in its containing block after the
    // in-flow items. Either makes the child a positioned box, the
    // containing block of absolute children below it.
    ItemPositioning positioning{};
    // `aspect-ratio`, width over height (zero for `auto`): an `auto` size
    // takes the other, definite one through it (layout study, stage B).
    double aspect_ratio{};
    // `display: contents` (stage B): the child, a FlexPanel, GridPanel or
    // BlockPanel, has no box; its visible children are this panel's items
    // in its place, with the records it keeps for them when it is a
    // FlexPanel and the defaults otherwise.
    bool contents{};
    // The expressions of this record's bounded lengths (LengthExpressions),
    // taken whole from the style it was read from; resolved through the
    // item's FontRelativeBasis.
    LengthExpressions expressions{};

    friend bool operator==(const FlexItemLayout& left, const FlexItemLayout& right) noexcept {
        return left.flex == right.flex && left.align_self == right.align_self && left.width == right.width &&
               left.height == right.height && left.min_width == right.min_width &&
               left.min_height == right.min_height && left.max_width == right.max_width &&
               left.max_height == right.max_height && left.auto_margin == right.auto_margin &&
               left.positioning == right.positioning && left.aspect_ratio == right.aspect_ratio &&
               left.contents == right.contents && left.expressions == right.expressions;
    }
};

// A container that lays its children out as a CSS flex container (stage L,
// phase L3): one or more lines along a main axis, with growing, shrinking,
// gaps and box alignment, through the core flex solver.
class GUI_FORMS_API FlexPanel final : public ContainerControl, public FlexPanelCapabilities<FlexPanel> {
public:
    explicit FlexPanel(StableId stable_id);

    // The child property it provides: item_style, the item layout as one
    // CSS inline style (margin lengths stay the child's own margin).
    [[nodiscard]] std::span<const ChildPropertyEntry> child_property_table() const noexcept override;

    // A direct child's item properties; a child without its own record has
    // default_item_layout_for's.
    void set_item_layout(const Control& child, const FlexItemLayout& layout);
    [[nodiscard]] FlexItemLayout item_layout(const Control& child) const;
    // The record a child without its own has: FlexItemLayout{}, or for a
    // control that fills its slot (Control::fills_layout_slot) flex-grow 1
    // and align-self stretch. Resetting the item style restores it.
    [[nodiscard]] FlexItemLayout default_item_layout_for(const Control& child) const noexcept;
    // The child's `position` and insets, without copying its whole record;
    // static for a control that is not a live direct child.
    [[nodiscard]] ItemPositioning item_positioning(const Control& child) const noexcept;

    // The last arrange's resolution (PLAN 3.4): per laid-out child, in the
    // order of `laid_out_children`, its base, hypothetical and final sizes,
    // line and freeze reason; and the lines. Both borrow the panel and
    // last until its next arrange.
    [[nodiscard]] const FlexLayoutWorkspace& layout_snapshot() const& noexcept { return arranged_; }
    const FlexLayoutWorkspace& layout_snapshot() const&& = delete;
    [[nodiscard]] BorrowedSpan<RuntimeId> laid_out_children() const& noexcept {
        return detail::lend_view(arranged_ids_);
    }
    BorrowedSpan<RuntimeId> laid_out_children() const&& = delete;

    // The panel's registered geometry (layout study 9.5), in declaration
    // order: wells, seams, folds, shelves and reliefs, placed from the kept
    // layout at each arrange that changed it and described behind the
    // children. Each edit marks only the arrange; a refusal changes nothing.
    // Placements: fill, around, between, edge, gaps, line, under, control,
    // points (no `area`, which is a grid's). The borrow lasts until the next
    // edit.
    [[nodiscard]] GeometryOutcome define_geometry(GeometryDeclaration declaration);
    [[nodiscard]] GeometryOutcome remove_geometry(std::string_view name);
    [[nodiscard]] std::span<const GeometryDeclaration> geometry() const& noexcept { return geometry_.declarations(); }
    std::span<const GeometryDeclaration> geometry() const&& = delete;

    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect final_bounds) override;
    // CSS Flexbox 8.5: the first line's baseline set (in a row, the shared
    // baseline of its baseline-aligned items, else its startmost item's,
    // synthesized from that item's border box when it has none) and the
    // last line's endmost item's, offset by the item's place and the
    // padding; none with no item. Answered from one solve at `width`.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;
    // inline_flex: as an inline item of a BlockPanel it sits by its first
    // baseline.
    [[nodiscard]] DisplayKind inline_display() const noexcept override;
    // The arrange asks each item its max-content size and its height at
    // the flexed width; the window's at-most measure would go unread.
    [[nodiscard]] bool measures_children_in_arrange() const noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // Whether the last layout's style or item records use `rem`.
    [[nodiscard]] bool uses_root_font_units() const noexcept override { return uses_rem_; }
    [[nodiscard]] bool uses_device_pixel_units() const noexcept override { return uses_dpx_; }

protected:
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] bool paints_scrolled_content() const noexcept override { return geometry_.paints(); }
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // Slots are published at the exact scroll position (publish_slots).
    [[nodiscard]] Point scrolled_slot_shift(Point position) const noexcept override;

private:
    [[nodiscard]] BindingValue style_property() const;
    void set_style_property(const BindingValue& value);

    struct ItemRecord final {
        FlexItemLayout layout{};
        // The layout pass that last found the child, for reconciliation.
        std::uint64_t seen_pass{};
    };
    using ItemMap = std::unordered_map<std::uint64_t, ItemRecord>;

    // What one child measured as for the pass: its max-content size, and
    // its min-content main size when its automatic minimum needs it.
    struct ItemContent final {
        Size max_content{};
        double min_content_main{};
    };

    // The content-box extents the solver lays out against, and whether to
    // publish child slots.
    struct SolveRequest final {
        FlexAvailableExtent width{};
        FlexAvailableExtent height{};
        bool assign{};
    };

    // One layout into `workspace`: gathers the children and their records,
    // measures them, runs both solver calls and, when `assign`, publishes
    // their slots. Returns the content box's used size.
    Size solve(const SolveRequest& request, FlexLayoutWorkspace& workspace);
    // The content's max-content (or min-content) width, for the panel's own
    // intrinsic width: its items' contributions, side by side in a row.
    double intrinsic_content_width(bool minimum);
    void gather_children();
    void resolve_item_inputs(const SolveRequest& request);
    void measure_item_crosses(const SolveRequest& request, const FlexLayoutWorkspace& workspace);
    // Assigns the in-flow children's slots, with relative offsets against
    // the content box, moved by overflow_shift_.
    void publish_slots(const FlexLayoutWorkspace& workspace, Size content_box);
    // The smallest rectangle holding every laid-out item's margin box, in
    // the content box's coordinates (it may start left of or above the
    // box, where a reversed axis overflows); empty with no items.
    [[nodiscard]] Rect content_margin_bounds(const FlexLayoutWorkspace& workspace) const noexcept;
    // Places the absolutely positioned children gathered for the pass in
    // their containing block (out_of_flow.hpp), registers the controls it
    // depends on with the window, and reports each child's resolution.
    void place_absolute_children(Size client);
    [[nodiscard]] FlexContainerInput container_input(const SolveRequest& request) const;
    // The baselines first_baseline and last_baseline answer, for `width`,
    // while the measure generation is `generation`.
    struct BaselineEntry final {
        double width{};
        std::uint64_t generation{};
        stxlib::Optional<double> first{};
        stxlib::Optional<double> last{};
        bool valid{};
    };
    // Fills baseline_entry_ for `width` unless it already holds it.
    void solve_baselines(double width);
    BaselineEntry baseline_entry_{};
    // A child's record; for an item reached through a child laid out as
    // contents, the record that child keeps for it when it is a FlexPanel,
    // else the default.
    [[nodiscard]] const FlexItemLayout& record_for(const Control& child) const noexcept;
    // Whether `item` (a child, or an item reached through contents) is
    // still where gather_children found it.
    [[nodiscard]] bool current_item(const Control::Ptr& item) const noexcept;
    // Publishes an item's slot, given in this panel's coordinates: a
    // child's directly, an item reached through contents in its contents
    // parent's coordinates (Control::set_contents_item_layout).
    void publish_item_slot(const Control::Ptr& item, Rect slot);
    void forget_departed_children();
    // Pairs and runs (gui-study items 18 and 19; ContainerControl): a
    // FlexPanel lays out both.
    [[nodiscard]] bool lays_out_pairs() const noexcept override { return true; }
    [[nodiscard]] bool lays_out_runs() const noexcept override { return true; }
    // After gather_children: the lead column's width and, in a column, the
    // inset of a subject whose lead stands beside it (the column and its
    // gap, `column-gap` against `width`).
    void resolve_pairs(const FlexAvailableExtent& width);
    // The extra cross-start inset of item `index`: lead_inset_ when its lead
    // stands beside it, else 0.
    [[nodiscard]] double lead_inset_of(std::size_t index) const noexcept;
    // Places `lead` in the column before `subject`, whose slot is `slot`,
    // its first baseline on the subject's.
    void publish_lead(const Control::Ptr& lead, Control& subject, Rect slot);

    ItemMap items_{};

    // The pass workspace, reserved when the child count grows and reused
    // (PLAN section 5): live length is the laid-out child count.
    std::uint64_t pass_{};
    std::vector<Control::Ptr> children_{};
    // Per item, parallel to children_: its record with an aspect ratio
    // transferred, and its font basis (zero where no unit asks for it).
    std::vector<FlexItemLayout> effective_{};
    std::vector<FontRelativeBasis> item_fonts_{};
    // Per item in a column, parallel to children_: the lead of a pair that
    // stands beside it (no item of its own), or null. The lead column's
    // margin-box width, and that width with the gap after it.
    std::vector<Control::Ptr> item_leads_{};
    double lead_width_{};
    double lead_inset_{};
    // The children laid out as contents, outermost first, and the content
    // box's origin their items' slots are offset from.
    std::vector<Control::Ptr> contents_children_{};
    Point contents_origin_{};
    // The panel's own font basis, for its gaps.
    FontRelativeBasis container_font_{};
    // The expressions of the panel's own style's bounded lengths (its gaps,
    // and a grid's tracks), taken whole from the last style written
    // (set_style_property); container_font_ carries them to the solve.
    LengthExpressions style_expressions_{};
    bool uses_rem_{};
    // Whether the last layout read a physical length (`dpx`): a display
    // scale change then lays the panel out again.
    bool uses_dpx_{};
    std::vector<FlexItemInput> inputs_{};
    std::vector<ItemContent> contents_{};
    std::vector<FlexItemCross> crosses_{};
    // Measuring lays out into workspace_; arranging into arranged_, which
    // is kept for inspection with its children's runtime ids.
    FlexLayoutWorkspace workspace_{};
    FlexLayoutWorkspace arranged_{};
    detail::LendingVector<RuntimeId> arranged_ids_{};
    // The pass's absolutely positioned children, outside the solve, and
    // the controls their containing block depends on (registered with the
    // window while there are any).
    std::vector<Control::Ptr> absolute_children_{};
    std::vector<RuntimeId> dependency_path_{};
    bool registered_dependencies_{};
    // With auto_scroll, how far the items move right and down so content
    // that overflows the content box's start (a reversed direction or
    // wrap-reverse) lies inside the scroll extent; zero otherwise.
    Point overflow_shift_{};
    // The shift the scroll position last moved with. A change of shift
    // moves the position by the same amount, so the content in view stays
    // in view, and a first layout with a reversed axis opens on the
    // main-axis start, as CSS's scroll origin does.
    Point scrolled_shift_{};
    // The registered geometry, and the pass's view of the layout for it
    // (cleared after each resolve: it borrows the children).
    detail::GeometryStore geometry_;
    std::vector<detail::GeometryItemView> geometry_items_{};
    std::vector<Rect> geometry_lines_{};
    std::vector<detail::GeometryGutter> geometry_gutters_{};
    // Resolves the geometry from the final arrange's workspace.
    void resolve_geometry(const FlexContainerInput& container, const FlexLayoutWorkspace& workspace, Size content);
    [[nodiscard]] static Point geometry_client_offset(const Control& panel) noexcept;
    // property_codemod begin FlexPanel (tools/property_families/flex_panel.json; generated, do not edit)
public:
    // FlexPanel's property table: ScrollableControl's entries, then its own.
    static constexpr std::size_t flex_panel_property_count = ScrollableControl::scrollable_control_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, flex_panel_property_count>& flex_panel_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct FlexPanelDirectionCapability<FlexPanel>;
    friend struct FlexPanelWrapCapability<FlexPanel>;
    friend struct FlexPanelJustifyContentCapability<FlexPanel>;
    friend struct FlexPanelAlignContentCapability<FlexPanel>;
    friend struct FlexPanelAlignItemsCapability<FlexPanel>;
    friend struct FlexPanelRowGapCapability<FlexPanel>;
    friend struct FlexPanelColumnGapCapability<FlexPanel>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(flex_direction)& cell, FlexDirection& incoming);
    void written(const decltype(flex_direction)& cell);
    void prepare_write(const decltype(flex_wrap)& cell, FlexWrap& incoming);
    void written(const decltype(flex_wrap)& cell);
    void prepare_write(const decltype(justify_content)& cell, LayoutAlignment& incoming);
    void written(const decltype(justify_content)& cell);
    void prepare_write(const decltype(align_content)& cell, LayoutAlignment& incoming);
    void written(const decltype(align_content)& cell);
    void prepare_write(const decltype(align_items)& cell, LayoutAlignment& incoming);
    void written(const decltype(align_items)& cell);
    void prepare_write(const decltype(row_gap)& cell, LengthPercentage& incoming);
    void written(const decltype(row_gap)& cell);
    void prepare_write(const decltype(column_gap)& cell, LengthPercentage& incoming);
    void written(const decltype(column_gap)& cell);
    // property_codemod end FlexPanel
};

// The placements a FlexPanel's layout gives its geometry.
template <>
struct HoldsGeometry<FlexPanel> : std::true_type {
    static constexpr GeometryPlacements placements = static_cast<GeometryPlacements>(
        geometry_placement_bit(GeometryPlacement::fill) | geometry_placement_bit(GeometryPlacement::around) |
        geometry_placement_bit(GeometryPlacement::between) | geometry_placement_bit(GeometryPlacement::edge) |
        geometry_placement_bit(GeometryPlacement::gaps) | geometry_placement_bit(GeometryPlacement::line) |
        geometry_placement_bit(GeometryPlacement::under) | geometry_placement_bit(GeometryPlacement::control) |
        geometry_placement_bit(GeometryPlacement::points));
};

} // namespace gui_forms

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/child_property_view/child_property_view.hpp"
#include "gui_forms/controls/container_control.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"
#include "gui_forms/layout/grid_solver/grid_solver.hpp"
#include "gui_forms/layout/grid_span/grid_span.hpp"
#include "gui_forms/layout/positioning/positioning.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/controls/grid_panel_capabilities.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gui_forms {

// A child's placement in a grid: automatic (the item layout's lines, or
// auto-placed), into a span by name, or at a cell (a span's anchor places
// the child into that span's region). Exactly one form is in force.
struct GUI_FORMS_API GridPlacement final {
    enum class Form : std::uint8_t { automatic, area, cell };
    Form form{Form::automatic};
    // form == area: the span's name.
    std::string area{};
    // form == cell: the cell.
    GridCell cell{};

    friend bool operator==(const GridPlacement& left, const GridPlacement& right) {
        return left.form == right.form && left.area == right.area && left.cell == right.cell;
    }
};

// The two views of a grid child's placement (child properties, study 10.9):
// writing either replaces the other.
// For example, `(*grid).area[*ok] = "footer"` places into the span named
// footer, and `(*grid).cell[*title] = GridCell{.row = 0U, .column = 0U}`
// places at a cell.
// Writing "" to `area` makes the placement automatic.
template <typename Declaring>
struct GridAreaCapability {
    ChildPropertyView<std::string, GridAreaCapability<Declaring>> area;

    static void assign(GridAreaCapability& capability, const Control& child, std::string value) {
        Declaring& container = static_cast<Declaring&>(capability);
        container.prepare_write(std::as_const(capability.area), child, value);
        if (!container.replace_area(child, std::move(value))) {
            return;
        }
        container.written(child);
    }

    static std::string read(const GridAreaCapability& capability, const Control& child) {
        const Declaring& container = static_cast<const Declaring&>(capability);
        std::string value = container.stored_area(child);
        return value;
    }
};

template <typename Declaring>
struct GridCellCapability {
    ChildPropertyView<GridCell, GridCellCapability<Declaring>> cell;

    static void assign(GridCellCapability& capability, const Control& child, GridCell value) {
        Declaring& container = static_cast<Declaring&>(capability);
        container.prepare_write(std::as_const(capability.cell), child, value);
        if (!container.replace_cell(child, value)) {
            return;
        }
        container.written(child);
    }

    static GridCell read(const GridCellCapability& capability, const Control& child) {
        const Declaring& container = static_cast<const Declaring&>(capability);
        const GridCell value = container.stored_cell(child);
        return value;
    }
};

// One child's grid item properties (CSS Grid's names; PLAN section 2.3).
// The panel keeps one per child, keyed by its runtime id and dropped when
// the child leaves. Margins are the child's own `margin`; `auto_margin`
// marks the sides that are `auto` instead. The child's minimum_size and
// maximum_size bound its content contributions, and its used size where
// its own minimum is a length or its own maximum a length or `none`.
struct GUI_FORMS_API GridItemLayout final {
    // grid-column-start / -end and grid-row-start / -end (`grid-area:
    // <name>` is the area's name on all four).
    GridItemStyle placement{};
    // `auto` takes the panel's justify-items or align-items.
    LayoutAlignment justify_self{LayoutAlignment::automatic};
    LayoutAlignment align_self{LayoutAlignment::automatic};
    // CSS width and height: `auto` sizes the item from its content (and
    // stretches it under `normal` and `stretch`); a length, or a
    // percentage of its grid area, is definite. Content keywords are not
    // admitted.
    SizeValue width{};
    SizeValue height{};
    // `auto` is CSS Grid's automatic minimum (its section 6.6); a length or
    // a percentage of the grid area sets it.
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
    // BlockPanel, has no box; its visible children are this grid's items in
    // its place. A GridPanel child's records for them apply, their area
    // and cell placed against this grid; other children's take the
    // defaults.
    bool contents{};
    // The expressions of this record's bounded lengths (LengthExpressions),
    // taken whole from the style it was read from; resolved through the
    // item's FontRelativeBasis.
    LengthExpressions expressions{};

    friend bool operator==(const GridItemLayout& left, const GridItemLayout& right) {
        return left.placement == right.placement && left.justify_self == right.justify_self &&
               left.align_self == right.align_self && left.width == right.width && left.height == right.height &&
               left.min_width == right.min_width && left.min_height == right.min_height &&
               left.max_width == right.max_width && left.max_height == right.max_height &&
               left.auto_margin == right.auto_margin && left.positioning == right.positioning &&
               left.aspect_ratio == right.aspect_ratio && left.contents == right.contents &&
               left.expressions == right.expressions;
    }
};

// A container that lays its children out as a CSS grid container (stage L,
// phase L4): explicit and implicit tracks, line-based and automatic
// placement, named areas, intrinsic and flexible track sizing, gaps and box
// alignment, through the core grid solver.
class GUI_FORMS_API GridPanel final : public ContainerControl,
                        public GridAreaCapability<GridPanel>,
                        public GridCellCapability<GridPanel>, public GridPanelCapabilities<GridPanel> {
public:
    explicit GridPanel(StableId stable_id);

    // The child properties it provides: area, cell and item_style.
    static constexpr std::size_t grid_child_property_count = 3U;
    [[nodiscard]] static const std::array<ChildPropertyEntry, grid_child_property_count>&
    grid_child_property_entries() noexcept;
    [[nodiscard]] std::span<const ChildPropertyEntry> child_property_table() const noexcept override;

    // The spans, in declaration order (study 10.9). Each edit validates the
    // whole result first and on refusal changes nothing: no two spans share
    // a cell or a name, each has at least one row and column and ends
    // within maximum_grid_span_extent, no span covers a cell a child is placed
    // at other than its anchor, and a named span with children placed into
    // it by name is not removed. A span may lie past the explicit tracks.
    // The borrow lasts until the next span edit.
    [[nodiscard]] std::span<const GridSpan> spans() const& noexcept {
        return std::span<const GridSpan>(spans_.data(), spans_.size());
    }
    std::span<const GridSpan> spans() const&& = delete;
    [[nodiscard]] GridSpanOutcome define_span(const GridSpan& span);
    [[nodiscard]] GridSpanOutcome remove_span(std::string_view name);
    [[nodiscard]] GridSpanOutcome remove_span(GridCell anchor);
    // Replaces every span.
    [[nodiscard]] GridSpanOutcome set_spans(std::span<const GridSpan> spans);
    // The grid's registered geometry (layout study 9.5), in declaration
    // order, placed from the kept layout at each arrange that changed it and
    // described behind the children; every placement, `area` naming a
    // named span or area. Each edit marks only the arrange; a refusal
    // changes nothing. The borrow lasts until the next edit.
    [[nodiscard]] GeometryOutcome define_geometry(GeometryDeclaration declaration);
    [[nodiscard]] GeometryOutcome remove_geometry(std::string_view name);
    [[nodiscard]] std::span<const GeometryDeclaration> geometry() const& noexcept { return geometry_.declarations(); }
    std::span<const GeometryDeclaration> geometry() const&& = delete;
    // A direct child's placement, read-only: which form is in force.
    // Throws std::invalid_argument for a control that is not a live direct
    // child.
    [[nodiscard]] GridPlacement placement(const Control& child) const;

    // grid-template-areas: rectangular named areas within its cells, the
    // named spans in another spelling. The getter answers the named spans
    // in declaration order within the larger of the extent last set here
    // and the spans' own. The setter replaces every span, anonymous ones
    // included, with the areas and records the extent; it throws
    // std::invalid_argument where define_span would refuse (a repeated name,
    // an overlap, an area past the extent, a cell-placed child covered, or
    // a name in use removed), and nothing changes then.
    [[nodiscard]] const GridTemplateAreas& template_areas() const& noexcept { return style_.template_areas; }
    const GridTemplateAreas& template_areas() const&& = delete;
    void set_template_areas(const GridTemplateAreas& areas);

    // A direct child's item properties; a child without its own record has
    // the default one (auto-placed into one cell). The placement lines are
    // a third spelling of the child's placement: a layout with any line
    // that is not automatic makes the area and cell placement automatic,
    // and writing `area` or `cell` makes the lines automatic.
    void set_item_layout(const Control& child, const GridItemLayout& layout);
    [[nodiscard]] GridItemLayout item_layout(const Control& child) const;
    // The child's `position` and insets, without copying its whole record;
    // static for a control that is not a live direct child.
    [[nodiscard]] ItemPositioning item_positioning(const Control& child) const noexcept;

    // The last arrange's resolution (PLAN 3.4): the tracks with their base
    // sizes, growth limits and positions, and per laid-out child, in the
    // order of `laid_out_children`, its area and bounds. Both borrow the
    // panel and last until its next arrange.
    [[nodiscard]] const GridLayoutWorkspace& layout_snapshot() const& noexcept { return arranged_; }
    const GridLayoutWorkspace& layout_snapshot() const&& = delete;
    [[nodiscard]] std::span<const RuntimeId> laid_out_children() const& noexcept {
        return std::span<const RuntimeId>(arranged_ids_.data(), arranged_ids_.size());
    }
    std::span<const RuntimeId> laid_out_children() const&& = delete;
    // How the last arrange ended: `solved`, or the limit that refused it
    // (more than 65,536 children, or an implicit grid of more than
    // 1,048,576 cells), in which case no child slot was published.
    [[nodiscard]] GridSolveOutcome layout_outcome() const noexcept { return arranged_outcome_; }

    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect final_bounds) override;
    // CSS Grid 10.7: the first row's baseline set (the shared baseline of
    // its baseline-aligned items, else its first item's in grid order,
    // synthesized from that item's border box when it has none) and the
    // last row's last item's, offset by the item's place and the padding;
    // none with no item. Answered from one solve at `width`. A control that
    // fills its slot (Control::fills_layout_slot) stretches on both axes
    // where its item style leaves the self alignment automatic.
    [[nodiscard]] stxlib::Optional<double> first_baseline(double width) override;
    [[nodiscard]] stxlib::Optional<double> last_baseline(double width) override;
    // inline_grid: as an inline item of a BlockPanel it sits by its first
    // baseline.
    [[nodiscard]] DisplayKind inline_display() const noexcept override;
    // The arrange asks each item its content widths and its height at its
    // column width; the window's at-most measure would go unread.
    [[nodiscard]] bool measures_children_in_arrange() const noexcept override;
    // Whether the last layout's style or item records use `rem`.
    [[nodiscard]] bool uses_root_font_units() const noexcept override { return uses_rem_; }
    [[nodiscard]] bool uses_device_pixel_units() const noexcept override { return uses_dpx_; }
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;

protected:
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] bool paints_scrolled_content() const noexcept override { return geometry_.paints(); }
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    // Slots are published at the exact scroll position (publish_slots).
    [[nodiscard]] Point scrolled_slot_shift(Point position) const noexcept override;
    void child_leaving(const Control& child) noexcept override;
    // Pairs (gui-study item 18; ContainerControl): a GridPanel lays them
    // out in the first two columns of a row; runs are a FlexPanel's.
    [[nodiscard]] bool lays_out_pairs() const noexcept override { return true; }

private:
    friend struct GridAreaCapability<GridPanel>;
    friend struct GridCellCapability<GridPanel>;

    [[nodiscard]] BindingValue style_property() const;
    void set_style_property(const BindingValue& value);

    // The placement views' hooks: the panel's thread, a live direct child
    // and the value's check (an area names a span, a cell lies in no span's
    // interior) before the compare; the panel's relayout after a change.
    void prepare_write(const ChildPropertyView<std::string, GridAreaCapability<GridPanel>>& property,
                       const Control& child, std::string& incoming) const;
    void prepare_write(const ChildPropertyView<GridCell, GridCellCapability<GridPanel>>& property,
                       const Control& child, GridCell& incoming) const;
    void written(const Control& child);
    // Store `child`'s placement; false when it was already that.
    bool replace_area(const Control& child, std::string area);
    bool replace_cell(const Control& child, GridCell cell);
    bool replace_placement(const Control& child, GridPlacement placement);
    // `child`'s area ("" unless placed by area) and cell (the anchor of the
    // region it is placed into, for an area too; {0, 0} when automatic);
    // both refuse a child that is not a live direct child.
    [[nodiscard]] std::string stored_area(const Control& child) const;
    [[nodiscard]] GridCell stored_cell(const Control& child) const;

    // The span edits' checks over a whole candidate list, against the
    // children's placements; `applied` when it may be adopted.
    [[nodiscard]] GridSpanOutcome check_spans(std::span<const GridSpan> candidate) const;
    // Removes spans_[index] when the result passes check_spans.
    [[nodiscard]] GridSpanOutcome remove_span_at(std::size_t index);
    // Adopts a checked list and regenerates the template areas from it.
    void adopt_spans(std::vector<GridSpan> candidate);
    void regenerate_template_areas();
    // The span named `name`, or anchored at `anchor`, or null.
    [[nodiscard]] const GridSpan* find_span(std::string_view name) const noexcept;
    [[nodiscard]] const GridSpan* find_anchored_span(GridCell anchor) const noexcept;

    struct ItemRecord final {
        GridItemLayout layout{};
        // The area or cell placement; automatic: the layout's lines.
        GridPlacement placement{};
        // The layout pass that last found the child, for reconciliation.
        std::uint64_t seen_pass{};
    };
    using ItemMap = std::unordered_map<std::uint64_t, ItemRecord>;

    // The lines a child's record places it by, for the pass.
    void effective_lines(const ItemRecord& record, GridItemStyle& lines) const;

    // The content-box extents the solver lays out against; whether to stop
    // after the columns (for an intrinsic width); and whether to publish
    // child slots.
    struct SolveRequest final {
        GridAvailableExtent width{};
        GridAvailableExtent height{};
        bool columns_only{};
        bool assign{};
    };

    // The content box's used size and how the solver ended.
    struct SolveResult final {
        Size used{};
        GridSolveOutcome outcome{GridSolveOutcome::solved};
    };

    // One layout into `workspace`: gathers the children and their records,
    // places them, measures their width contributions, sizes the columns,
    // measures their heights at their column widths, sizes the rows,
    // arranges and, when `assign`, publishes their slots.
    SolveResult solve(const SolveRequest& request, GridLayoutWorkspace& workspace);
    void gather_children();
    void resolve_item_inputs(const SolveRequest& request);
    // Fills column_contributions_ for the items whose widths the solver
    // reads (an item stretched over fixed columns needs none).
    void measure_column_contributions(const SolveRequest& request, const GridLayoutWorkspace& workspace);
    void measure_row_contributions(const GridContainerInput& container, const GridLayoutWorkspace& workspace);
    // Assigns the in-flow children's slots, with relative offsets against
    // the content box.
    void publish_slots(const GridLayoutWorkspace& workspace, Size content_box);
    // Places the absolutely positioned children gathered for the pass in
    // their containing block (out_of_flow.hpp), registers the controls it
    // depends on with the window, and reports each child's resolution.
    void place_absolute_children(Size client);
    [[nodiscard]] GridContainerInput container_input(const SolveRequest& request) const;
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
    // An item's record: a child's, or for an item reached through a
    // GridPanel child laid out as contents, the record that child keeps
    // for it; null for the default.
    [[nodiscard]] const ItemRecord* item_record(const Control& item) const noexcept;
    [[nodiscard]] const GridItemLayout& record_for(const Control& child) const noexcept;
    // Whether `item` (a child, or an item reached through contents) is
    // still where gather_children found it.
    [[nodiscard]] bool current_item(const Control::Ptr& item) const noexcept;
    // Publishes an item's slot, given in this grid's coordinates.
    void publish_item_slot(const Control::Ptr& item, Rect slot);
    // Whether the template's track lists name a line `name`, `name-start`
    // or `name-end` on the axis of `list`.
    [[nodiscard]] static bool list_names_area_lines(const GridTrackList& list, std::string_view area_name) noexcept;
    [[nodiscard]] const GridPlacement& placement_for(const Control& child) const noexcept;
    void forget_departed_children();

    ItemMap items_{};
    // The spans, the authority; style_.template_areas is regenerated from
    // the named ones within the larger of their extent and area_extent_,
    // the extent set_template_areas recorded (zero: none).
    std::vector<GridSpan> spans_{};
    GridCell area_extent_{};
    GridContainerStyle style_{};

    // The pass workspace, reserved when the child count grows and reused
    // (PLAN section 5): live length is the laid-out child count.
    // `placements_` holds each child's placement record for the pass, so
    // the solver's borrowed pointers stay valid whatever a measure callback
    // does to the item records.
    std::uint64_t pass_{};
    std::vector<Control::Ptr> children_{};
    // Per item, parallel to children_: its record with an aspect ratio
    // transferred, and its font basis (zero where no unit asks for it).
    std::vector<GridItemLayout> effective_{};
    std::vector<FontRelativeBasis> item_fonts_{};
    // The children laid out as contents, outermost first, and the content
    // box's origin their items' slots are offset from.
    std::vector<Control::Ptr> contents_children_{};
    Point contents_origin_{};
    // The grid's own font basis, for its tracks and gaps.
    FontRelativeBasis container_font_{};
    // The expressions of the panel's own style's bounded lengths (its gaps,
    // and a grid's tracks), taken whole from the last style written
    // (set_style_property); container_font_ carries them to the solve.
    LengthExpressions style_expressions_{};
    bool uses_rem_{};
    // Whether the last layout read a physical length (`dpx`): a display
    // scale change then lays the panel out again.
    bool uses_dpx_{};
    std::vector<GridItemStyle> placements_{};
    std::vector<GridItemInput> inputs_{};
    std::vector<GridItemContribution> column_contributions_{};
    std::vector<GridItemContribution> row_contributions_{};
    // Measuring lays out into workspace_; arranging into arranged_, which
    // is kept for inspection with its children's runtime ids.
    GridLayoutWorkspace workspace_{};
    GridLayoutWorkspace arranged_{};
    std::vector<RuntimeId> arranged_ids_{};
    // The pass's absolutely positioned children, outside the solve, and
    // the controls their containing block depends on (registered with the
    // window while there are any).
    std::vector<Control::Ptr> absolute_children_{};
    std::vector<RuntimeId> dependency_path_{};
    bool registered_dependencies_{};
    GridSolveOutcome arranged_outcome_{GridSolveOutcome::solved};
    // The registered geometry, and the pass's view of the layout for it
    // (cleared after each resolve: it borrows the children).
    detail::GeometryStore geometry_;
    std::vector<detail::GeometryItemView> geometry_items_{};
    std::vector<Rect> geometry_lines_{};
    std::vector<detail::GeometryGutter> geometry_gutters_{};
    std::vector<detail::GeometryAreaView> geometry_areas_{};
    // Resolves the geometry from the final arrange's workspace.
    void resolve_geometry(const GridLayoutWorkspace& workspace, Size content);
    [[nodiscard]] static Point geometry_client_offset(const Control& panel) noexcept;
    // property_codemod begin GridPanel (tools/property_families/grid_panel.json; generated, do not edit)
public:
    // GridPanel's property table: ScrollableControl's entries, then its own.
    static constexpr std::size_t grid_panel_property_count = ScrollableControl::scrollable_control_property_count + 1U;
    [[nodiscard]] static const std::array<PropertyEntry, grid_panel_property_count>& grid_panel_property_entries() noexcept;
    [[nodiscard]] std::span<const PropertyEntry> property_table() const noexcept override;

private:
    friend struct GridPanelTemplateColumnsCapability<GridPanel>;
    friend struct GridPanelTemplateRowsCapability<GridPanel>;
    friend struct GridPanelAutoFlowCapability<GridPanel>;
    friend struct GridPanelAutoColumnsCapability<GridPanel>;
    friend struct GridPanelAutoRowsCapability<GridPanel>;
    friend struct GridPanelJustifyContentCapability<GridPanel>;
    friend struct GridPanelAlignContentCapability<GridPanel>;
    friend struct GridPanelJustifyItemsCapability<GridPanel>;
    friend struct GridPanelAlignItemsCapability<GridPanel>;
    friend struct GridPanelRowGapCapability<GridPanel>;
    friend struct GridPanelColumnGapCapability<GridPanel>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void write_view(const decltype(template_columns)& cell, GridTrackList incoming);
    [[nodiscard]] GridTrackList read_view(const decltype(template_columns)& cell) const;
    void write_view(const decltype(template_rows)& cell, GridTrackList incoming);
    [[nodiscard]] GridTrackList read_view(const decltype(template_rows)& cell) const;
    void write_view(const decltype(auto_flow)& cell, GridAutoFlow incoming);
    [[nodiscard]] GridAutoFlow read_view(const decltype(auto_flow)& cell) const;
    void write_view(const decltype(auto_columns)& cell, std::vector<GridTrackSize> incoming);
    [[nodiscard]] std::vector<GridTrackSize> read_view(const decltype(auto_columns)& cell) const;
    void write_view(const decltype(auto_rows)& cell, std::vector<GridTrackSize> incoming);
    [[nodiscard]] std::vector<GridTrackSize> read_view(const decltype(auto_rows)& cell) const;
    void prepare_write(const decltype(justify_content)& cell, LayoutAlignment& incoming);
    void written(const decltype(justify_content)& cell);
    void prepare_write(const decltype(align_content)& cell, LayoutAlignment& incoming);
    void written(const decltype(align_content)& cell);
    void prepare_write(const decltype(justify_items)& cell, LayoutAlignment& incoming);
    void written(const decltype(justify_items)& cell);
    void prepare_write(const decltype(align_items)& cell, LayoutAlignment& incoming);
    void written(const decltype(align_items)& cell);
    void prepare_write(const decltype(row_gap)& cell, LengthPercentage& incoming);
    void written(const decltype(row_gap)& cell);
    void prepare_write(const decltype(column_gap)& cell, LengthPercentage& incoming);
    void written(const decltype(column_gap)& cell);
    // property_codemod end GridPanel
};

// GridPanel holds spans (the form schema and loader's opt-in).
template <>
struct HoldsGridSpans<GridPanel> : std::true_type {};

// The placements a GridPanel's layout gives its geometry: all of them.
template <>
struct HoldsGeometry<GridPanel> : std::true_type {
    static constexpr GeometryPlacements placements = static_cast<GeometryPlacements>(
        geometry_placement_bit(GeometryPlacement::fill) | geometry_placement_bit(GeometryPlacement::area) |
        geometry_placement_bit(GeometryPlacement::around) | geometry_placement_bit(GeometryPlacement::between) |
        geometry_placement_bit(GeometryPlacement::edge) | geometry_placement_bit(GeometryPlacement::gaps) |
        geometry_placement_bit(GeometryPlacement::line) | geometry_placement_bit(GeometryPlacement::under) |
        geometry_placement_bit(GeometryPlacement::control) | geometry_placement_bit(GeometryPlacement::points));
};

} // namespace gui_forms

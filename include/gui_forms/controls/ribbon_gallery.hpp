#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/controls/overlay_presentation.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/commands/gallery_command/gallery_command.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/engine/part_shape/part_shape.hpp"
#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/window/native_popup/popup_lift.hpp"
#include "gui_forms/controls/ribbon_gallery_capabilities.hpp"
#include "gui_forms/types/string/string.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

// The two forms of a ribbon gallery (RIBBON_STUDY.md §5.2). In the ribbon a
// gallery shows a fixed number of rows with scroll buttons and a "more"
// button that opens the full gallery as an overlay over the ribbon (owner
// decision RB-23). The drop-down form is the full gallery, grouped by
// category with captions, as the content of an overlay.
enum class RibbonGalleryForm : std::uint8_t { in_ribbon, drop_down };

// One category: its items show together under the caption in the drop-down
// form.
struct GUI_FORMS_API RibbonGalleryCategory final {
    std::string stable_id{};
    std::string caption{};
};

// One item: an image with an optional label shown under it. `label` is also
// the item's accessible name. `category` names a category's stable ID, or is
// empty for an item shown before every category.
struct GUI_FORMS_API RibbonGalleryItem final {
    std::string stable_id{};
    std::string label{};
    ImageId image{};
    std::string category{};
    bool enabled{true};
};

// A gallery of the ribbon framework (RIBBON_STUDY.md §4.4, §5.2; owner
// decisions RB-2, RB-8, RB-13, RB-23): a grid of items in categories, in two
// forms (RibbonGalleryForm). Items are records, not controls: only the rows in
// view are realized, as the "gallery_item" and "gallery_category" item
// systems, and every part is painted through the by-role paint path. The
// selection follows the value of a GalleryCommand when one is set; a hover
// of 300 ms, or keyboard focus resting on an item as long, asks the command
// for a live preview, and leaving, Escape or closing the overlay cancels it.
class GUI_FORMS_API RibbonGallery final : public Control, public RibbonGalleryCapabilities<RibbonGallery> {
public:
    // How long the pointer or keyboard focus rests on an item before it is
    // previewed.
    static constexpr std::chrono::milliseconds preview_dwell{300};

    explicit RibbonGallery(StableId stable_id, RibbonGalleryForm form = RibbonGalleryForm::in_ribbon);
    ~RibbonGallery() override;

    [[nodiscard]] RibbonGalleryForm form() const noexcept { return form_; }

    // -- model -----------------------------------------------------------
    [[nodiscard]] std::span<const RibbonGalleryCategory> categories() const& noexcept {
        return std::span<const RibbonGalleryCategory>(categories_.data(), categories_.size());
    }
    std::span<const RibbonGalleryCategory> categories() const&& = delete;
    [[nodiscard]] BorrowedSpan<RibbonGalleryItem> items() const& noexcept { return detail::lend_view(items_); }
    BorrowedSpan<RibbonGalleryItem> items() const&& = delete;
    // Replaces the categories and items. Items show without a category
    // first, then category by category in category order, each in the order
    // given. Throws std::invalid_argument for an empty or repeated ID, an
    // item naming an unknown category, or invalid UTF-8. The full gallery
    // the more button opens shows the same categories and items.
    void set_items(std::vector<RibbonGalleryCategory> categories, std::vector<RibbonGalleryItem> items);

    // In-ribbon form: the authored column range (owner decision RB-8: the
    // ribbon's scaling gives up one column at a time within it) and the
    // current column count, kept inside the range. Throws std::out_of_range
    // for an empty range, a bound of 0 or above 32, or a count outside it.
    [[nodiscard]] std::size_t minimum_columns() const noexcept { return minimum_columns_; }
    [[nodiscard]] std::size_t maximum_columns() const noexcept { return maximum_columns_; }
    void set_column_range(std::size_t minimum, std::size_t maximum);
    // In-ribbon form: the width, in logical units at the current text scale,
    // the gallery measures at `columns` columns (the ribbon's scaling reads
    // it for each column step).
    [[nodiscard]] double width_for_columns(std::size_t columns) const noexcept;
    // Drop-down form: columns per row and the rows shown before it scrolls
    // (each 1 to 32). The full gallery the more button opens uses them.
    [[nodiscard]] std::size_t drop_down_columns() const noexcept { return drop_down_columns_; }
    [[nodiscard]] std::size_t drop_down_rows() const noexcept { return drop_down_rows_; }
    void set_drop_down_size(std::size_t columns, std::size_t rows);

    // -- scrolling -------------------------------------------------------
    // The first line shown: an item row, or in the drop-down form also a
    // category caption.
    [[nodiscard]] std::size_t first_visible_line() const noexcept { return first_line_; }
    // Derived from the items, columns and form, not read from the laid-out
    // lines (state hunt: the lines are a cache).
    [[nodiscard]] std::size_t line_count() const noexcept;
    void scroll_to_line(std::size_t line);
    [[nodiscard]] bool can_scroll_up() const noexcept { return first_line_ > 0U; }
    [[nodiscard]] bool can_scroll_down() const noexcept;

    // -- overlays ----------------------------------------------------------
    // Drop-down form: shows this gallery in an overlay below `anchor` (a
    // drop-down or split button, or an in-ribbon gallery), with keyboard focus
    // in it. Returns false for the in-ribbon form, when already open, or when
    // `anchor` is not attached to a window.
    bool open_overlay(const Control::Ptr& anchor);
    // Cancels any preview, then closes the overlay and returns focus.
    void close_overlay();
    [[nodiscard]] bool overlay_open() const noexcept { return presentation_.is_shown(); }
    // Whether the gallery's overlay state agrees with itself (state hunt,
    // 2026-11-23): open, its overlay is in the window; closed, it is not in
    // its layer or a Popup. For tests and diagnostics.
    [[nodiscard]] bool agrees_with_itself() const noexcept;
    // In-ribbon form: opens the full gallery (the more button). Returns false
    // for the drop-down form or when it cannot open.
    bool show_more();
    // In-ribbon form: the drop-down gallery the more button opens, made on
    // first use; null before.
    [[nodiscard]] std::shared_ptr<RibbonGallery> more_gallery() const noexcept { return more_gallery_; }

    // -- focus -----------------------------------------------------------
    // The item keyboard focus is on, or none.
    [[nodiscard]] stxlib::Optional<gui_forms::String> focused_id() const;

    // -- events ----------------------------------------------------------
    [[nodiscard]] Event<const std::optional<std::string>&>& selection_changed() noexcept {
        return selection_changed_;
    }
    [[nodiscard]] Event<bool>& overlay_open_changed() noexcept { return overlay_open_changed_; }

    // -- Control ---------------------------------------------------------
    [[nodiscard]] Size measure(Size available) override;
    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_pointer_preview(PointerEvent& event) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    // Its items as tooltip parts: an item shows its label (an item without
    // a label shows none).
    [[nodiscard]] std::vector<SemanticNode> tool_tip_items() const override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] std::size_t realized_item_count() const override;
    [[nodiscard]] std::string realized_item_stable_id(std::size_t item) const override;
    [[nodiscard]] AnatomyStateSet realized_item_anatomy_states(std::size_t item) const override;

    // The parts it publishes, as dot members; its states are Control's.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry well;
        PartGeometry item_viewport;
        PartGeometry scroll_up;
        PartGeometry scroll_up_glyph;
        PartGeometry scroll_down;
        PartGeometry scroll_down_glyph;
        PartGeometry more_button;
        PartGeometry more_glyph;
        PartGeometry focus;
    };
    [[nodiscard]] Parts parts() const;

    // The "gallery_item" item system: one realized item per item in view.
    struct GUI_FORMS_API ItemParts final {
        PartGeometry item_face;
        PartGeometry item_selection;
        PartGeometry item_icon;
        PartGeometry item_label;
        PartGeometry item_focus;
    };
    struct GUI_FORMS_API ItemStates final {
        bool hot{};
        bool pressed{};
        bool selected{};
        bool current{};
        bool disabled{};
        bool focus_visible{};
    };
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    [[nodiscard]] std::vector<Item> realized_items() const;

    // The "gallery_category" item system: one realized item per caption in
    // view (drop-down form only).
    struct GUI_FORMS_API CategoryParts final {
        PartGeometry category_caption;
        PartGeometry category_divider;
    };
    struct GUI_FORMS_API Category final {
        std::size_t index{};
        std::string stable_id;
        CategoryParts parts;
    };
    [[nodiscard]] std::vector<Category> realized_categories() const;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    [[nodiscard]] ItemSystemIndex publish_realized_item_system(std::size_t item) const override;
    void publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const override;

private:
    // One line of the grid: a category caption, or a row of items. `first`
    // and `count` index the display order (order_) for an item row.
    enum class LineKind : std::uint8_t { caption, items };
    struct Line final {
        LineKind kind{LineKind::items};
        std::size_t category{};
        std::size_t first{};
        std::size_t count{};
        // Top in logical units at the current scale, from the first line.
        double top{};
        double height{};
    };
    // What a local point is over.
    enum class HitZone : std::uint8_t { none, item, scroll_up, scroll_down, more };
    struct HitResult final {
        HitZone zone{HitZone::none};
        // A display position (into order_) for an item.
        std::size_t position{};
    };
    struct Geometry final {
        Rect client{};
        Rect viewport{};
        Rect scroll_up{};
        Rect scroll_down{};
        Rect more{};
        Size cell{};
        double scale{1.0};
    };
    struct DwellCallback;

    [[nodiscard]] std::size_t active_columns() const noexcept;
    void rebuild_lines();
    // How many lines the display order lays out in: rebuild_lines' count,
    // computed without the lines.
    [[nodiscard]] std::size_t derived_line_count() const noexcept;
    // Whether lines_ (a cache of the order, columns and form) still lays out
    // the display order: its count, each line's first position and size,
    // and the first line shown.
    [[nodiscard]] bool lines_agree() const noexcept;
    // Whether lines_ is current for arrange: lines_agree(), and laid out at
    // the scale and row height the properties give now.
    [[nodiscard]] bool lines_current() const noexcept;
    void model_changed();
    [[nodiscard]] Geometry geometry() const;
    [[nodiscard]] std::size_t visible_line_end(const Geometry& layout) const noexcept;
    [[nodiscard]] std::size_t lines_per_page(const Geometry& layout) const noexcept;
    [[nodiscard]] Rect cell_bounds(std::size_t position, const Geometry& layout) const noexcept;
    [[nodiscard]] stxlib::Optional<std::size_t> line_of(std::size_t position) const noexcept;
    // Whether `held` (hot_, pressed_ or focused_) holds display position
    // `position`.
    [[nodiscard]] static bool holds_position(const stxlib::Optional<std::size_t>& held,
                                             std::size_t position) noexcept;
    [[nodiscard]] ItemParts item_parts(std::size_t position, const Geometry& layout) const;
    [[nodiscard]] CategoryParts category_parts(std::size_t line, const Geometry& layout) const;
    [[nodiscard]] AnatomyStateSet item_states(std::size_t position) const;
    [[nodiscard]] Parts gallery_parts(const Geometry& layout) const;
    // What a pointer from `source` at `local` is over: a click hits the
    // drawn boxes; a touch is selected over the scroll and more buttons
    // and the item viewport with their owned padding (hit_region_at), and
    // an item is then read at the point, held inside the viewport.
    [[nodiscard]] HitResult hit_test(Point local, PointerSource source) const;
    [[nodiscard]] HitResult hit_test_drawn(const Geometry& layout, Point local) const;
    // The touch partition's targets for `layout` (the scroll up, scroll
    // down and more buttons and the viewport), their regions laid out again
    // only when the geometry changed.
    void lay_out_touch_regions(const Geometry& layout) const;
    // Realized items in view: item positions, then caption lines.
    struct Realized final {
        std::vector<std::size_t> positions;
        std::vector<std::size_t> captions;
    };
    [[nodiscard]] Realized realized(const Geometry& layout) const;

    [[nodiscard]] stxlib::Optional<std::size_t> position_of(std::string_view item_id) const noexcept;
    [[nodiscard]] bool item_enabled(std::size_t position) const noexcept;
    void commit(std::size_t position);
    void focus_position(std::size_t position);
    void scroll_into_view(std::size_t position);
    void start_dwell(std::size_t position);
    void stop_dwell() noexcept;
    void dwell_elapsed(const std::string& item_id);
    void cancel_preview();
    // GalleryCommand::value_changed carries the standard optional text.
    void on_command_value(const std::optional<std::string>& value);
    void on_command_state(const CommandState& state);
    void on_layer_dismissed(OverlayDismissReason reason);
    void on_overlay_revoked();
    // The host closed a Popup window: the picker's closes the overlay.
    void on_popup_window_closed(std::size_t slot);
    void release_lift() noexcept;
    void abandon_opening() noexcept;
    void release_layer_content() noexcept;
    void on_more_open_changed(bool open);
    [[nodiscard]] bool navigate(std::uint32_t key);

    RibbonGalleryForm form_{RibbonGalleryForm::in_ribbon};
    std::vector<RibbonGalleryCategory> categories_{};
    detail::LendingVector<RibbonGalleryItem> items_{};
    // Display order: indexes into items_.
    std::vector<std::size_t> order_{};
    std::vector<Line> lines_{};
    // The scale and row height lines_ was laid out at (lines_current's key).
    double lines_scale_{};
    double lines_row_height_{};
    SubscriptionToken command_value_{};
    SubscriptionToken command_state_{};
    stxlib::Optional<gui_forms::String> own_selection_{};

    std::size_t minimum_columns_{1U};
    std::size_t maximum_columns_{8U};
    std::size_t columns_{8U};
    std::size_t drop_down_columns_{6U};
    std::size_t drop_down_rows_{5U};
    std::size_t first_line_{};

    // Interaction state, as display positions.
    stxlib::Optional<std::size_t> hot_{};
    stxlib::Optional<std::size_t> pressed_{};
    stxlib::Optional<std::size_t> focused_{};
    HitZone hot_zone_{HitZone::none};
    HitZone pressed_zone_{HitZone::none};
    // What a primary press was over before the press focused the gallery
    // (on_pointer_preview, ahead of the window's focus move): the press acts
    // on it, and the focus it gives does not scroll away from it. Set from
    // the preview until the press's own on_mouse_down, a release or a blur.
    stxlib::Optional<HitResult> press_hit_{};
    // The touch partition (lay_out_touch_regions): its targets, their
    // regions in `touch_room_`, and whether they were laid out.
    mutable std::array<HitTarget, 4> touch_targets_{};
    mutable std::array<HitRegion, 4> touch_regions_{};
    mutable Rect touch_room_{};
    mutable bool touch_laid_out_{};
    bool has_focus_{};
    // The item a dwell timer is running for, and its timer.
    std::string dwell_item_{};
    FrameRequestToken dwell_timer_{};

    // Overlay state of a drop-down gallery: the layer it sits in while open
    // (owned by the gallery and kept; the layer holds the gallery as its
    // content only while open), and the presentation, which holds the
    // overlay lease, its revocation subscription, the focus scope and the
    // lifted Popup's closing subscription while open.
    std::shared_ptr<AnchoredOverlayLayer> layer_{};
    SubscriptionToken layer_dismissed_{};
    AnchoredPresentation presentation_{};
    // A drop-down gallery's picker Popup while it shows outside the owner's
    // layer. The
    // Popup's frame holds the gallery then, so release_lift on every close
    // and on disposal breaks that hold; the emptied layer stays in the owner
    // and keeps the focus scope.
    PopupLift lift_;
    // The full gallery an in-ribbon gallery's more button opens.
    std::shared_ptr<RibbonGallery> more_gallery_{};
    SubscriptionToken more_open_changed_{};

    Event<const std::optional<std::string>&> selection_changed_{};
    Event<bool> overlay_open_changed_{};
    // property_codemod begin RibbonGallery (tools/property_families/ribbon_gallery.json; generated, do not edit)
private:
    // The mouse raisers' handling, by arguments.action.
    void handle_mouse(MouseEventArgs& arguments);
    friend struct RibbonGalleryCommandCapability<RibbonGallery>;
    friend struct RibbonGalleryItemSizeCapability<RibbonGallery>;
    friend struct RibbonGalleryShowLabelsCapability<RibbonGallery>;
    friend struct RibbonGalleryVisibleRowsCapability<RibbonGallery>;
    friend struct RibbonGalleryColumnsCapability<RibbonGallery>;
    friend struct RibbonGallerySelectedIdCapability<RibbonGallery>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(command)& cell, std::shared_ptr<GalleryCommand>& incoming);
    void written(const decltype(command)& cell);
    void prepare_write(const decltype(item_size)& cell, Size& incoming);
    void written(const decltype(item_size)& cell);
    void prepare_write(const decltype(show_labels)& cell, bool& incoming);
    void written(const decltype(show_labels)& cell);
    void prepare_write(const decltype(visible_rows)& cell, std::size_t& incoming);
    void written(const decltype(visible_rows)& cell);
    void write_view(const decltype(columns)& cell, std::size_t incoming);
    [[nodiscard]] std::size_t read_view(const decltype(columns)& cell) const;
    void write_view(const decltype(selected_id)& cell, std::optional<std::string> incoming);
    [[nodiscard]] std::optional<std::string> read_view(const decltype(selected_id)& cell) const;
    // property_codemod end RibbonGallery
};

} // namespace gui_forms

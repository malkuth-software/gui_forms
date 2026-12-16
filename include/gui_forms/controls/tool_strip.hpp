#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/commands.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/controls/combo_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/progress_bar.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"
#include "gui_forms/controls/tool_strip_capabilities.hpp"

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

namespace detail {
struct ToolStripMergeHistory;
class StripMergeAccess;
}

// The kinds of item a ToolStrip shows (Windows Forms' ToolStripButton,
// ToolStripLabel, ToolStripSeparator, ToolStripDropDownButton,
// ToolStripSplitButton, ToolStripComboBox, ToolStripTextBox and
// ToolStripProgressBar). The last three are hosted items: the strip owns a
// real ComboBox, TextBox or ProgressBar child control for each and places it
// at the item's bounds.
enum class ToolStripItemKind : std::uint8_t {
    button,
    label,
    separator,
    drop_down_button,
    split_button,
    combo_box,
    text_box,
    progress_bar,
};

// What an item shows: its text, its image, or both (the default; an item
// with no image shows only its text).
enum class ToolStripItemDisplay : std::uint8_t { text, image, image_and_text };

// Where an item sits: from the strip's start, or from its end (Windows Forms'
// ToolStripItemAlignment.Right on a left-to-right strip).
enum class ToolStripItemPlacement : std::uint8_t { start, end };

// Whether an item that does not fit moves to the overflow menu, or is cut off.
enum class ToolStripOverflow : std::uint8_t { as_needed, never };

// One item. `stable_id` is unique within the strip and names the item in
// events, semantics and the published anatomy.
//
// An item with a `command` takes its text (when `text` is empty), enabled,
// visible and checked state from it, and a click executes it. An item
// without one uses `text`, `enabled`, `visible` and the strip's own checked
// state. `drop_down` is the menu of a drop-down or split button and must be
// empty for other kinds. `spring` is honored only by StatusStrip, on labels:
// spring labels share the width the other items leave.
//
// A hosted item (combo box, text box, progress bar) takes no command, menu or
// check. Its `text` is the hosted control's accessible name, `choices` are a
// combo box's items, and `width` its width in logical units (zero for the
// default: 120 for a combo box, 100 otherwise). Hosted items never move to the
// overflow menu, whatever their `overflow`: a menu row cannot hold a control.
// The application reaches the control through combo_box(), text_box() or
// progress_bar(); it keeps its state while set_items keeps an item of the
// same ID and kind.
//
// `tool_tip_text` is the item's plain tooltip: the
// window's presenter shows it over the item, and keyboard focus on the item
// shows it below the item; empty shows none. It reaches the item's semantic
// node (SemanticNode::tool_tip), and a hosted item's control as that
// control's tooltip text.
struct GUI_FORMS_API ToolStripItemSpec final {
    std::string stable_id{};
    ToolStripItemKind kind{ToolStripItemKind::button};
    GUI_FORMS_LOCALIZABLE(text) std::string text{};
    GUI_FORMS_LOCALIZABLE(tool_tip) std::string tool_tip_text{};
    ImageId image{};
    ToolStripItemDisplay display{ToolStripItemDisplay::image_and_text};
    std::shared_ptr<Command> command{};
    std::vector<MenuItemSpec> drop_down{};
    ToolStripItemPlacement placement{ToolStripItemPlacement::start};
    ToolStripOverflow overflow{ToolStripOverflow::as_needed};
    bool enabled{true};
    bool visible{true};
    // A button that toggles its checked state on each click (Windows Forms'
    // CheckOnClick); with a command, the command's checked state toggles.
    bool check_on_click{};
    bool checked{};
    bool spring{};
    std::vector<std::string> choices{};
    double width{};
    // How the item joins another strip when its strip merges (MergeAction,
    // merge_strips), and its position there; none matches by text only.
    MergeAction merge_action{MergeAction::append};
    stxlib::Optional<std::size_t> merge_index{};
};

// A click on an item, after any command it carries has executed.
struct GUI_FORMS_API ToolStripItemClick final {
    std::string strip_id{};
    std::string item_id{};
};

// The item the keyboard is on changed while the strip has focus: the strip
// took focus, or an arrow key or a semantic focus action moved it.
struct GUI_FORMS_API ToolStripItemFocus final {
    std::string strip_id{};
    std::string item_id{};
};

// A choice from a drop-down or split button's menu, or from the overflow
// menu's copy of one.
struct GUI_FORMS_API ToolStripDropDownInvocation final {
    std::string strip_id{};
    std::string item_id{};
    MenuItemInvocation choice{};
};

// A retained command strip (Windows Forms' ToolStrip): a row of buttons,
// labels, separators, drop-down and split buttons. Items are records, not
// child controls; the strip lays them out as its "item" item system and
// paints every part through the by-role paint path. Items that do not fit
// move to an overflow menu opened from the overflow button at the strip's
// end. A strip is laid out horizontally, or vertically (top to bottom) for
// the left and right panels of a ToolStripContainer.
// ic: gui_forms::ToolStrip: generated from include/gui_forms/controls/tool_strip.ic.toml by tools/ic_declarations.py;
// ic: edit the declaration, not these lines. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API ToolStrip : public Control, public ToolStripCapabilities<ToolStrip> {
public:
    explicit ToolStrip(StableId stable_id);
    ~ToolStrip() override;

    // A view of the specs, valid until the next set_items (checked builds
    // fail fast on a later read); copy it to keep the specs.
    [[nodiscard]] BorrowedSpan<ToolStripItemSpec> items() const& noexcept { return detail::lend_view(items_); }
    BorrowedSpan<ToolStripItemSpec> items() const&& = delete;
    // Replaces the items. Throws std::invalid_argument for an empty or
    // duplicate ID, invalid UTF-8, a drop-down menu on a kind that has none,
    // a drop-down or split button without one, an invalid menu, a hosted
    // item with a command or check, choices on an item that is not a combo
    // box, or a width that is negative, not finite or over 1024.
    void set_items(std::vector<ToolStripItemSpec> items);
    // The control a hosted item holds. Throws std::out_of_range for an ID
    // that names no item of that kind.
    [[nodiscard]] std::shared_ptr<ComboBox> combo_box(std::string_view item_id) const;
    [[nodiscard]] std::shared_ptr<TextBox> text_box(std::string_view item_id) const;
    [[nodiscard]] std::shared_ptr<ProgressBar> progress_bar(std::string_view item_id) const;
    // Replaces one item's text (a hosted item's accessible name). Throws
    // std::out_of_range for an unknown ID and std::invalid_argument for
    // invalid UTF-8.
    void set_item_text(std::string_view item_id, std::string text);
    // Replaces a hosted item's width in logical units (0 for the default),
    // which the strip scales by the text scale as it does the width the
    // item was given. Throws std::out_of_range for an unknown ID and
    // std::invalid_argument for a width that set_items would refuse.
    void set_item_width(std::string_view item_id, double width);
    // The checked state the strip shows for an item: its command's when it
    // has one. Throws std::out_of_range for an unknown ID.
    [[nodiscard]] bool item_checked(std::string_view item_id) const;
    void set_item_checked(std::string_view item_id, bool checked);

    // Opens a drop-down or split button's menu, or closes any open menu.
    bool show_drop_down(std::string_view item_id, MenuOpenMode mode = MenuOpenMode::keyboard);
    void close_drop_down() noexcept;
    [[nodiscard]] bool drop_down_open() const noexcept;
    // The IDs of the items currently in the overflow menu, in strip order.
    [[nodiscard]] std::vector<std::string> overflow_item_ids() const;
    bool show_overflow(MenuOpenMode mode = MenuOpenMode::keyboard);
    // The ID of the laid-out item under a point in window coordinates,
    // enabled or not; empty when no item is there. For providers that
    // describe items, such as RibbonToolTip.
    [[nodiscard]] std::string item_id_at(Point window_point) const;
    // The ID of the item the keyboard is on while the strip has focus;
    // empty otherwise.
    [[nodiscard]] std::string focused_item_id() const;

    [[nodiscard]] Event<const ToolStripItemClick&>& item_clicked() noexcept { return item_clicked_; }
    [[nodiscard]] Event<const ToolStripDropDownInvocation&>& drop_down_item_invoked() noexcept {
        return drop_down_item_invoked_;
    }
    [[nodiscard]] Event<const ToolStripItemFocus&>& item_focus_changed() noexcept {
        return item_focus_changed_;
    }

    [[nodiscard]] Size measure(Size available) override;
    // The length along the strip's axis (its width, or its height when
    // vertical) its visible items need with none overflowed: the edge
    // insets, the grip, the end reserve or sizing grip, and every visible
    // item at its own size (spring labels at their text's). A ToolStripPanel
    // gives each strip but the last of a shared row this much.
    [[nodiscard]] double content_length() const;
    void arrange(Rect final_bounds) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    void on_focus_changed(bool focused) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // roving: one Tab stop; the arrow keys move between its items.
    [[nodiscard]] KeyboardNavigation keyboard_navigation() const noexcept override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    // Its items as tooltip parts: an item without a tooltip of its own shows
    // its text, as Windows Forms' AutoToolTip does.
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
        PartGeometry face;
        PartGeometry grip;
        PartGeometry overflow_button;
        PartGeometry overflow_glyph;
        PartGeometry focus;
    };
    [[nodiscard]] Parts parts() const;
    // Item part names start with the word item (item_face): an item part may not repeat
    // one of the strip's own part names (face, focus).
    struct GUI_FORMS_API ItemParts final {
        PartGeometry item_face;
        PartGeometry item_icon;
        PartGeometry item_label;
        PartGeometry item_arrow;
        PartGeometry item_arrow_glyph;
        PartGeometry item_separator;
        PartGeometry item_focus;
        // The hosted control of a combo box, text box or progress bar item.
        PartGeometry item_combo_box;
        PartGeometry item_text_box;
        PartGeometry item_progress_bar;
    };
    struct GUI_FORMS_API ItemStates final {
        bool hot{};
        bool pressed{};
        bool checked{};
        bool open{};
        bool disabled{};
        bool focus_visible{};
    };
    struct GUI_FORMS_API Item final {
        std::size_t index{};
        std::string stable_id;
        ItemParts parts;
        ItemStates states;
    };
    // The items laid out on the strip (not those in the overflow menu), in
    // strip order.
    [[nodiscard]] std::vector<Item> realized_items() const;

protected:
    // Asked for its min-content length on its main axis, a strip that
    // overflows answers the least it lays out in: its insets, grip and end
    // reserve, the items that never overflow (hosted ones and those marked
    // never) and the overflow button; its max-content length is
    // content_length (measure). A status strip, which does not overflow,
    // answers its content both ways.
    [[nodiscard]] Size measure_intrinsic(const LayoutConstraint& constraint) override;
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    void on_key_down(KeyEventArgs& arguments) override;

    // ToolStrip's own pointer and key handling, which its raisers run
    // before raising the event. A derived strip that handles first calls
    // them from its raisers and raises the event through Control.
    // strip_pointer takes a press, release, move or wheel (by
    // arguments.action).
    void strip_pointer(MouseEventArgs& arguments);
    void strip_pointer_left();
    void strip_key_down(KeyEventArgs& arguments);
    // For StatusStrip: a strip whose items never overflow, whose spring
    // labels share the free width, and which may show a sizing grip.
    struct GUI_FORMS_API StatusLayout final {};
    ToolStrip(StableId stable_id, StatusLayout);

    // Where each item and the strip's own parts sit, from one layout pass.
    struct GUI_FORMS_API Layout final {
        std::vector<Rect> items;       // per item; empty when hidden or overflowed
        std::vector<bool> overflowed;  // per item
        Rect grip{};
        Rect overflow_button{};
        Rect sizing_grip{};
        // The end reserve (set_end_reserve), at the strip's far end.
        Rect end_reserve{};
    };
    // The layout at the current key, kept (S5): made again only when the
    // key (Control::LayoutKey, and the model revision where one is read)
    // has moved. The reference is valid until the next layout().
    [[nodiscard]] const Layout& layout() const;
    [[nodiscard]] Layout layout_for(Rect surface) const;
    mutable Layout kept_layout_{};
    mutable LayoutKey kept_layout_key_{};
    mutable std::uint64_t kept_layout_model_{};
    mutable bool kept_layout_valid_{};
    [[nodiscard]] bool status_layout() const noexcept { return status_layout_; }
    // Checks items before set_items changes anything. ToolStrip accepts every
    // valid item; a derived strip that admits fewer kinds throws
    // std::invalid_argument for the others.
    virtual void validate_items(const std::vector<ToolStripItemSpec>& items) const;

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const override;
    // The model position of a realized item. Throws std::out_of_range for an
    // item past realized_item_count().
    [[nodiscard]] std::size_t realized_item_index(std::size_t item) const;
    // The strip's own parts, as ToolStrip publishes them.
    [[nodiscard]] Parts strip_parts() const;

private:
    friend class detail::StripMergeAccess;
    // set_items' work; a merge may leave a drop-down's menu empty.
    void apply_items(std::vector<ToolStripItemSpec> items, bool merged);
    // Which part of an item a point or a press is on.
    enum class ItemZone : std::uint8_t { none, main, arrow };
    struct ItemState final {
        bool checked{};
        std::shared_ptr<Command> overflow_command{};
        // The child control of a hosted item; null for other kinds.
        Control::Ptr hosted{};
    };

    void construct();
    [[nodiscard]] bool vertical() const noexcept;
    [[nodiscard]] Control::Ptr hosted_control(std::string_view item_id, ToolStripItemKind kind) const;
    [[nodiscard]] Control::Ptr make_hosted(const ToolStripItemSpec& item) const;
    void configure_hosted(const ToolStripItemSpec& item, Control& hosted) const;
    [[nodiscard]] stxlib::Optional<std::size_t> index_of(std::string_view item_id) const;
    [[nodiscard]] Size item_size(const ToolStripItemSpec& item) const;
    [[nodiscard]] std::string item_text(const ToolStripItemSpec& item) const;
    [[nodiscard]] bool item_enabled(const ToolStripItemSpec& item) const;
    [[nodiscard]] bool item_visible(const ToolStripItemSpec& item) const;
    [[nodiscard]] bool item_interactive(std::size_t index) const;
    [[nodiscard]] ItemParts item_parts(std::size_t index, Rect bounds) const;
    [[nodiscard]] AnatomyStateSet item_states(std::size_t index) const;
    [[nodiscard]] stxlib::Optional<std::size_t> index_at(Point window_point, ItemZone& zone) const;
    [[nodiscard]] bool overflow_at(Point window_point) const;
    [[nodiscard]] stxlib::Optional<std::size_t> next_interactive(std::size_t start, std::int32_t direction) const;
    // Whether `held` (hot_index_, pressed_index_ or open_index_) holds item
    // `index`.
    [[nodiscard]] static bool holds(const stxlib::Optional<std::size_t>& held, std::size_t index) noexcept;
    void click(std::size_t index);
    // Flips a check-on-click item's checked state: its command's when it has
    // one, else the strip's own. Returns whether the strip's own state
    // changed (a command's change reaches the strip through on_command_state).
    [[nodiscard]] bool flip_checked(std::size_t index);
    void set_hot(stxlib::Optional<std::size_t> index, ItemZone zone);
    void focus_item(stxlib::Optional<std::size_t> index);
    void paint_item(Painter& painter, std::size_t index, Rect bounds) const;
    void on_overlay_item_invoked(const MenuItemInvocation& invocation);
    void on_overlay_open_changed(bool open);
    void on_command_state(const CommandState& state);
    [[nodiscard]] std::vector<MenuItemSpec> overflow_menu() const;

    detail::LendingVector<ToolStripItemSpec> items_{};
    std::vector<ItemState> item_states_{};
    std::unique_ptr<ContextMenu> overlay_{};
    // The item whose menu is open; none with the overflow menu or no menu.
    stxlib::Optional<std::size_t> open_index_{};
    bool overflow_open_{};
    stxlib::Optional<std::size_t> hot_index_{};
    ItemZone hot_zone_{ItemZone::none};
    stxlib::Optional<std::size_t> pressed_index_{};
    ItemZone pressed_zone_{ItemZone::none};
    bool overflow_hot_{};
    bool focused_{};
    bool status_layout_{};
    // The merges into this strip, oldest first; none until the first.
    std::unique_ptr<detail::ToolStripMergeHistory> merge_history_{};
    SubscriptionToken overlay_invoked_{};
    SubscriptionToken overlay_changed_{};
    // One per item command, so a command's enabled, visible, text or
    // checked change repaints the strip.
    std::vector<SubscriptionToken> command_tokens_{};
    Event<const ToolStripItemClick&> item_clicked_{};
    Event<const ToolStripDropDownInvocation&> drop_down_item_invoked_{};
    Event<const ToolStripItemFocus&> item_focus_changed_{};
    // property_codemod begin ToolStrip (tools/property_families/tool_strip.json; generated, do not edit)
private:
    friend struct ToolStripGripVisibleCapability<ToolStrip>;
    friend struct ToolStripAllowMergeCapability<ToolStrip>;
    friend struct FontCapability<ToolStrip>;
    friend struct ToolStripOrientationCapability<ToolStrip>;
    friend struct ToolStripSizingGripVisibleCapability<ToolStrip>;
    friend struct ToolStripEndReserveCapability<ToolStrip>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(grip_visible)& cell, bool& incoming);
    void written(const decltype(grip_visible)& cell);
    void prepare_write(const decltype(allow_merge)& cell, bool& incoming);
    void written(const decltype(allow_merge)& cell);
    void prepare_write(const decltype(font)& cell, FontSpec& incoming);
    void written(const decltype(font)& cell);
    void prepare_write(const decltype(orientation)& cell, Orientation& incoming);
    void written(const decltype(orientation)& cell);
    void prepare_write(const decltype(sizing_grip_visible)& cell, bool& incoming);
    void written(const decltype(sizing_grip_visible)& cell);
    // ic: Requires finite(incoming) and incoming >= 0 and incoming <= 64, else failure invalid_argument, unchanged.
    void prepare_write(const decltype(end_reserve)& cell, double& incoming);
    void written(const decltype(end_reserve)& cell);
    // property_codemod end ToolStrip
};

} // namespace gui_forms

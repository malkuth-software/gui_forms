#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "../../../core/collections/vector.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "dock_site_children.hpp"

#include "dock_site_internal.hpp"
#include "../../drag_gesture/drag_gesture.hpp"
#include "../../panel/details_columns.hpp"

#include "gui_forms/delegate.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace gui_forms {
namespace {

// Geometry in logical units; the caption scales with the text, the seams
// (dock_site_detail::seam_bar_thickness) do not.
// The seam's hit band reaches this far past the bar on each side, while
// the window's hit slop is on (SurfaceRoot::set_hit_slop).
constexpr double seam_hit_extension = 3.0;
// The grip's length along the bar.
constexpr double seam_grip_length = 24.0;
// The caption strip (DK-41's look studies: 21 units, a 7-unit identity key
// 7 units in, 16-unit buttons 1 unit apart, 3 units from the end).
constexpr double caption_strip_height = 21.0;
constexpr double key_side = 7.0;
constexpr double key_inset = 7.0;
constexpr double key_gap = 6.0;
constexpr double button_side = 16.0;
constexpr double button_gap = 1.0;
constexpr double button_end_inset = 3.0;
constexpr double glyph_side = 9.0;
constexpr double label_gap = 4.0;
// The active caption's accent line (DK-41, T4-3).
constexpr double accent_height = 2.0;
// The caption grip (cp29): two rows of the grip mark's two-unit dots on its
// four-unit pitch, and no grip shorter than three pitches: a single column
// of two dots beside the title read as a stray colon ("Properties :",
// 1.0.7-pre captures).
constexpr double caption_grip_height = 7.0;
constexpr double caption_grip_minimum = 12.0;
constexpr double extent_tolerance = 1e-9;
// The drag's motions, run on the window's motion clock: the stamp's is the
// shared drag curve (drag_gesture.hpp, 220 ms, D1 as corrected); the tiles
// fade in over about 100 ms (T2-4).
constexpr std::chrono::milliseconds tile_fade_duration{100};

struct PositionLabel final {
    DockPositionCommand command;
    std::string_view name;
    std::string_view text;
};

constexpr stx::Array<PositionLabel, 9> position_labels{{
    {DockPositionCommand::float_panel, "float", "Float"},
    {DockPositionCommand::dock, "dock", "Dock"},
    {DockPositionCommand::dock_as_document, "dock-as-document", "Dock as Tabbed Document"},
    {DockPositionCommand::auto_hide, "auto-hide", "Auto Hide"},
    {DockPositionCommand::hide, "hide", "Hide"},
    {DockPositionCommand::close, "close", "Close"},
    {DockPositionCommand::move, "move", "Move"},
    {DockPositionCommand::close_all_documents, "close-all-documents", "Close All Documents"},
    {DockPositionCommand::close_other_documents, "close-other-documents", "Close Other Documents"},
}};

// Menu storage is keyed by command. The visible order differs from that
// storage order, so check each constant selection against its enum value.
template <DockPositionCommand Command>
constexpr const PositionLabel& position_label() noexcept {
    constexpr std::size_t index = static_cast<std::size_t>(Command);
    static_assert(position_labels.at<index>().command == Command);
    return position_labels.at<index>();
}

using dock_site_detail::centred;
using dock_site_detail::contains_node;
using dock_site_detail::first_focusable;
using dock_site_detail::focus_candidate;
using dock_site_detail::moved;
using dock_site_detail::seam_bar_thickness;
using dock_site_detail::strip_extent;
using dock_site_detail::to_window;

std::size_t command_index(DockPositionCommand command) noexcept {
    const std::size_t index = static_cast<std::size_t>(command);
    return index;
}

// The order tool stacks collapse in: lower collapse priority first; on equal
// priority the stack later in tree order first.
struct CollapseCandidate final {
    DockNodeId stack{};
    std::int32_t priority{};
    std::size_t order{};
};

struct CollapsesEarlier final {
    [[nodiscard]] bool operator()(const CollapseCandidate& left, const CollapseCandidate& right) const noexcept {
        if (left.priority != right.priority) {
            return left.priority < right.priority;
        }
        const bool later = left.order > right.order;
        return later;
    }
};

} // namespace

// -- construction --------------------------------------------------------------

DockSite::DockSite(StableId stable_id, DockWorkspace& workspace)
    : DockSite(std::move(stable_id), workspace, DockSiteId{}) {}

DockSite::DockSite(StableId stable_id, DockWorkspace& workspace, DockSiteId floating_site)
    : Control(std::move(stable_id)), workspace_(&workspace), floating_site_(floating_site),
      stamp_motion_(*this, drag_gesture::stamp_curve(), 1.0),
      tile_fade_(*this, MotionCurve::timed(tile_fade_duration, MotionEasing::linear), 1.0),
      flyout_slide_(*this, MotionCurve::timed(flyout_slide_duration, MotionEasing::linear), 1.0) {
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
    set_paint_plane(PaintPlane::control);
    // Its routines draw the parts its declaration gives (stage C, 2.10).
    paint_declared_parts(typeid(DockSite));
    stamp_motion_.set_listener(MotionListener::bind<DockSite, &DockSite::on_drag_motion>(*this));
    tile_fade_.set_listener(MotionListener::bind<DockSite, &DockSite::on_drag_motion>(*this));
    flyout_slide_.set_listener(MotionListener::bind<DockSite, &DockSite::on_slide_motion>(*this));
    const std::string prefix((*this).stable_id().value());
    menu_ = std::make_unique<ContextMenu>(prefix + ".position-menu");
    menu_invoked_ = (*menu_).item_invoked().subscribe(
        *this, Delegate<const MenuItemInvocation&>::bind<DockSite, &DockSite::on_menu_item_invoked>(*this));
    menu_changed_ = (*menu_).open_changed().subscribe(
        *this, Delegate<bool>::bind<DockSite, &DockSite::on_menu_open_changed>(*this));
    static_assert(std::tuple_size_v<decltype(menu_commands_)> == position_labels.size());
    for (const PositionLabel& label : position_labels.view()) {
        menu_commands_[command_index(label.command)] = gui_forms::detail::make_library_shared<Command>(
            prefix + ".position." + std::string(label.name), std::string(label.text));
    }
    // The workspace tells the site of each layout change.
    (*workspace_).attach_site(*this);
    activation_token_ = (*workspace_).activation_changed().subscribe(
        *this, Delegate<const DockActivationChange&>::bind<DockSite, &DockSite::on_activation_changed>(*this));
}

void DockSite::initialize_control_tree() {
    create_drag_layer();
    realize();
}

DockSite::~DockSite() {
    capture_token_.disconnect();
    active_token_.disconnect();
    focus_token_.disconnect();
    root_pointer_.disconnect();
    // The navigator's record ends its subscriptions before its token.
    navigator_presentation_.finish_closing();
    hover_timer_.disconnect();
    leave_timer_.disconnect();
    stale_timer_.disconnect();
    if (FlyoutShown* const held = flyout_presentation_.held_state()) {
        (*held).lease.overlay_closed.disconnect();
        release_flyout_control();
        (*held).lease.overlay.disconnect();
    }
    flyout_presentation_.finish_closing();
    release_side_strips();
    if (menu_) {
        (*menu_).close();
    }
    activation_token_.disconnect();
    for (StackSlot& slot : stacks_) {
        if (slot.view) {
            (*slot.view).release_site();
        }
    }
    if (drag_layer_) {
        (*drag_layer_).release_site();
    }
    frame_strip_token_.disconnect();
    for (FrameSlot& slot : frames_) {
        if (slot.frame) {
            static_cast<DocumentFrame&>(*slot.frame).release_site();
        }
    }
    unbind_document_area();
    if (workspace_ != nullptr) {
        (*workspace_).detach_site(*this);
    }
    workspace_ = nullptr;
}

void DockSite::on_dispose() noexcept {
    capture_token_.disconnect();
    active_token_.disconnect();
    abandon_drag(false);
    close_flyout(DockFlyoutCause::programmatic);
    close_navigator();
    close_position_menu();
    root_pointer_.disconnect();
    // A part that cannot be disposed (wrong thread, no memory) is a defect,
    // reported and stopped at the gate.
    if (menu_) {
        Component& part = *menu_;
        detail::call_failing_fast("dock_site.dispose", &Component::dispose, part);
    }
    focus_token_.disconnect();
    activation_token_.disconnect();
    release_frames();
    unbind_document_area();
    if (workspace_ != nullptr) {
        (*workspace_).detach_site(*this);
    }
    workspace_ = nullptr;
    for (StackSlot& slot : stacks_) {
        if (slot.view) {
            (*slot.view).release_site();
        }
    }
    if (drag_layer_) {
        (*drag_layer_).release_site();
    }
    Control::on_dispose();
}

void DockSite::release_workspace() noexcept {
    // A drag under way ends here: end_drag refuses once the workspace is
    // gone (A-gf-controls-04-F2).
    abandon_drag(true);
    close_flyout(DockFlyoutCause::programmatic);
    close_navigator();
    close_position_menu();
    activation_token_.disconnect();
    release_frames();
    unbind_document_area();
    workspace_ = nullptr;
    try {
        for (StackSlot& slot : stacks_) {
            remove_slot(slot);
        }
        stacks_.clear();
        seams_.clear();
        collapsed_.clear();
        sync_side_strips();
        if (is_alive()) {
            focusable = false;
            invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
        }
    } catch (...) {
    }
}

void DockSite::set_document_area_maximized(bool maximized) {
    require_mutable();
    if (maximized_ == maximized) {
        return;
    }
    maximized_ = maximized;
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// -- realization ---------------------------------------------------------------

DockSite::StackSlot* DockSite::slot_for(DockNodeId stack) noexcept {
    for (StackSlot& slot : stacks_) {
        if (slot.stack == stack) {
            return &slot;
        }
    }
    return nullptr;
}

const DockSite::StackSlot* DockSite::slot_for(DockNodeId stack) const noexcept {
    for (const StackSlot& slot : stacks_) {
        if (slot.stack == stack) {
            return &slot;
        }
    }
    return nullptr;
}

std::size_t DockSite::slot_index_of(const Control& control) const {
    for (std::size_t index = 0; index < stacks_.size(); ++index) {
        const std::shared_ptr<StackView>& view = stacks_[index].view;
        if (!view) {
            continue;
        }
        if ((*view).runtime_id() == control.runtime_id() || (*view).contains(control)) {
            return index;
        }
    }
    return stacks_.size();
}

stxlib::Optional<DockPanelId> DockSite::selected_panel(const StackSlot& slot) const {
    if (!slot.view) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const stxlib::Optional<PageId>& selected = (*slot.view).pages().selected_page();
    if (selected.absent()) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const DockPanelId panel(((*selected.value())).value);
    return stxlib::Optional<DockPanelId>::of(panel);
}

std::shared_ptr<PageView> DockSite::stack_view(DockNodeId stack) const {
    const StackSlot* const slot = slot_for(stack);
    if (slot == nullptr) {
        return {};
    }
    const std::shared_ptr<PageView> view = (*slot).view;
    return view;
}

std::vector<DockNodeId> DockSite::realized_stacks() const {
    std::vector<DockNodeId> order{};
    order.reserve(stacks_.size());
    for (const StackSlot& slot : stacks_) {
        order.push_back(slot.stack);
    }
    return order;
}

std::vector<DockNodeId> DockSite::collapsed_stacks() const {
    const std::vector<DockNodeId> collapsed = collapsed_;
    return collapsed;
}

// The stacks of the main site's tree in tree order: a split's first child
// before its second, the document area's content in place.
namespace {

void append_main_stack(stx::Vector<DockNodeId>& stacks, DockNodeId stack) {
    const stxlib::OperationStatus pushed = stacks.push(std::move(stack));
    if (pushed.failed()) {
        throw std::bad_alloc();
    }
}

// Recurses once per dock node level: a committed tree is at most
// dock_maximum_depth (32) deep, refused beyond by the invariant check;
// a few hundred bytes of stack per level.
// With `frames`, the document area's content is left out: its documents
// show in frames (dock_site_frames.cpp), not in stack views.
// recursion-bound: dock_maximum_depth; stack 112 bytes per level
void collect_main_stacks(const DockLayout& layout, DockNodeId node_id, stx::Vector<DockNodeId>& out, bool frames) {
    const DockNode* const node = layout.find_node(node_id);
    if (node == nullptr) {
        return;
    }
    if ((*node).kind == DockNodeKind::split) {
        collect_main_stacks(layout, (*node).first, out, frames);
        collect_main_stacks(layout, (*node).second, out, frames);
        return;
    }
    if ((*node).kind == DockNodeKind::document_area) {
        if (!frames && !((*node).first == DockNodeId{})) {
            collect_main_stacks(layout, (*node).first, out, frames);
        }
        return;
    }
    append_main_stack(out, node_id);
}

} // namespace

void DockSite::remove_slot(StackSlot& slot) noexcept {
    if (!slot.view) {
        return;
    }
    (*slot.view).release_site();
    try {
        // A view is the site's child, or the flyout's while it is out.
        const Control::Ptr parent = (*slot.view).parent();
        if (parent) {
            static_cast<void>((*parent).remove_child((*slot.view).runtime_id()));
        }
    } catch (...) {
    }
    slot.view.reset();
    slot.in_flyout = false;
}

DockNodeId DockSite::site_root() const {
    if (workspace_ == nullptr) {
        return DockNodeId{};
    }
    const DockLayout& layout = (*workspace_).layout();
    if (!floating()) {
        return layout.state().main_root;
    }
    const DockFloatingSite* const site = layout.find_floating_site(floating_site_);
    if (site == nullptr) {
        return DockNodeId{};
    }
    return (*site).root;
}

namespace {

// Clears DockSite::realize's flags when it leaves (DockSite::realize).
class RealizingReset final {
public:
    RealizingReset(bool* const realizing, bool* const again) noexcept : realizing_(realizing), again_(again) {}
    RealizingReset(const RealizingReset&) = delete;
    RealizingReset& operator=(const RealizingReset&) = delete;
    RealizingReset(RealizingReset&&) = delete;
    RealizingReset& operator=(RealizingReset&&) = delete;
    ~RealizingReset() {
        if (realizing_ == nullptr) {
            return;
        }
        *realizing_ = false;
        *again_ = false;
    }
    // The site is gone: its flags are not touched.
    void abandon() noexcept { realizing_ = nullptr; }

private:
    bool* realizing_;
    bool* again_;
};

} // namespace

// Brings the views in line with the site's tree: one per stack in tree
// order, reused by node identity, each holding its stack's panels.
void DockSite::realize() {
    if (realizing_) {
        realize_again_ = true;
        return;
    }
    realizing_ = true;
    // Cleared at the end, and when a pass throws (the site is then alive),
    // so later realizes are not deferred forever; abandoned when a pass
    // reports the site destroyed.
    RealizingReset reset{&realizing_, &realize_again_};
    do {
        realize_again_ = false;
        if (!realize_pass()) {
            reset.abandon();
            return;
        }
    } while (realize_again_);
}

bool DockSite::realize_pass() {
    if (workspace_ == nullptr || !is_alive()) {
        return true;
    }
    const DockLayout& layout = (*workspace_).layout();
    // Frames give their content back before any stack view takes it.
    const bool frames = document_frames_shown();
    if (!frames && !frames_.empty()) {
        release_frames();
    }
    stx::Vector<DockNodeId> order;
    collect_main_stacks(layout, site_root(), order, frames);
    // In the main site the auto-hidden stacks follow the tree's, in layout
    // order.
    const std::size_t tree_count = order.size();
    if (!floating()) {
        for (const DockAutoHideEntry& entry : layout.state().auto_hidden) {
            append_main_stack(order, entry.stack);
        }
    }
    std::vector<StackSlot> next{};
    next.reserve(order.size());
    std::size_t position = 0U;
    for (const DockNodeId stack : order.view()) {
        const bool auto_hidden = position >= tree_count;
        StackSlot* const existing = slot_for(stack);
        if (existing != nullptr) {
            next.push_back(std::move(*existing));
            (*existing).view.reset();
            next.back().auto_hidden = auto_hidden;
            if (auto_hidden) {
                next.back().collapsed = true;
                next.back().side_tabbed = false;
                next.back().edge = layout.state().auto_hidden[position - tree_count].edge;
            }
            ++position;
            continue;
        }
        const DockNode& node = *layout.find_node(stack);
        StackSlot slot{};
        slot.stack = stack;
        slot.kind = node.kind;
        slot.auto_hidden = auto_hidden;
        if (auto_hidden) {
            slot.collapsed = true;
            slot.edge = layout.state().auto_hidden[position - tree_count].edge;
        }
        slot.item = stack_identity(stack);
        slot.view = make_control<StackView>(StableId(slot.item), *this, node.kind);
        PageView& view = *slot.view;
        PageStrip& strip = *view.strip();
        strip.mnemonics_enabled = false;
        if (node.kind == DockNodeKind::tool_stack) {
            strip.placement = PageStripPlacement::bottom;
        }
        // Documents reorder by dragging along their strip (owner decision
        // DK-39) and tear off when the pointer leaves it; a tool tab's drag
        // is the docking drag at once (phase D3).
        if (node.kind == DockNodeKind::document_stack) {
            strip.reorder_enabled = true;
        }
        // The workspace's navigator takes Ctrl+Tab (owner decision DK-30).
        view.ctrl_tab = PageViewCtrlTab::pass;
        on(view.pages().selected_page_changed(), *this, &DockSite::on_view_selection, stack);
        on(view.content_requested(), *this, &DockSite::on_view_content, stack);
        on(strip.page_close_requested(), *this, &DockSite::on_view_close, stack);
        on(strip.page_drag_started(), *this, &DockSite::on_tab_drag, stack);
        add_child(slot.view);
        // An auto-hidden stack's view waits, collapsed, until its flyout
        // takes it.
        if (auto_hidden) {
            set_child_layout_collapsed(slot.view, true);
        }
        next.push_back(std::move(slot));
        ++position;
    }
    for (StackSlot& slot : stacks_) {
        remove_slot(slot);
    }
    stacks_ = std::move(next);
    std::size_t child_index = 0U;
    stx::Vector<DockNodeId> realized(stacks_.size());
    stx::Vector<DockNodeId>::Write::Iterator realized_slot = realized.mutable_view().begin();
    for (StackSlot& slot : stacks_) {
        if (!slot.in_flyout) {
            static_cast<void>(set_child_index_from_top((*slot.view).runtime_id(), child_index));
            ++child_index;
        }
        *realized_slot = slot.stack;
        ++realized_slot;
    }
    // Each stack by its node: syncing one raises its page set's events,
    // whose handlers are application code (audit M8).
    for (const DockNodeId stack : realized.view()) {
        if (!sync_pages(stack)) {
            return false;
        }
    }
    if (workspace_ == nullptr) {
        return true;
    }
    // The document frames stack below the stack views.
    if (frames) {
        realize_frames(child_index);
    }
    // The drag layer paints over every stack.
    if (drag_layer_) {
        (*drag_layer_).bring_to_front();
    }
    sync_side_strips();
    sync_frame_buttons_on_strip();
    update_focus_regions();
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
    return true;
}

bool DockSite::sync_pages(const DockNodeId stack) {
    if (workspace_ == nullptr) {
        return true;
    }
    const StackSlot* const found_slot = slot_for(stack);
    const DockNode* const found_node = (*workspace_).layout().find_node(stack);
    if (found_slot == nullptr || found_node == nullptr || !(*found_slot).view) {
        return true;
    }
    // The node is copied and the view held: the page set's events run
    // application code, which may change the layout or replace stacks_.
    const DockNode node = *found_node;
    const std::shared_ptr<StackView> held = (*found_slot).view;
    const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
    PageView& view = *held;
    PageSet& pages = view.pages();
    syncing_ = true;
    {
        PageSetBatch batch(pages);
        // Pages whose panels left the stack go first, from the end.
        std::size_t position = pages.count();
        while (position > 0U) {
            --position;
            const PageId page = pages.record_at(PagePosition{position}).id;
            const DockPanelId panel(page.value);
            if (std::find(node.panels.begin(), node.panels.end(), panel) == node.panels.end() ||
                dragged_out(stack, panel)) {
                static_cast<void>(pages.remove(page));
            }
        }
        // While a tab drag holds one panel out of the stack, the pages after
        // it move up one place.
        std::size_t shown = 0U;
        for (std::size_t index = 0; index < node.panels.size(); ++index) {
            const DockPanelId& panel = node.panels[index];
            if (dragged_out(stack, panel)) {
                continue;
            }
            const std::size_t place_index = shown;
            ++shown;
            const PageId page{panel.value};
            const std::string title = (*workspace_).panel_title(panel);
            const stxlib::Optional<PagePosition> found = pages.find(page);
            if (found.absent()) {
                PageRecord record{};
                record.id = page;
                record.title = title;
                record.closable = node.kind == DockNodeKind::document_stack && tab_closable(panel);
                record.status = (*workspace_).panel_status(panel);
                record.modified = (*workspace_).panel_modified(panel);
                static_cast<void>(view.add_page(record, (*workspace_).panel_content(panel),
                                                PagePlacement::at(PagePosition{place_index})));
                continue;
            }
            if ((*found.value()).value != place_index) {
                static_cast<void>(pages.move(page, PagePosition{place_index}));
            }
            if (pages.record_at(PagePosition{place_index}).title != title) {
                static_cast<void>(pages.set_title(page, title));
            }
            // The panel's status hint (gui-study item 30).
            PageStatus status = (*workspace_).panel_status(panel);
            if (!(pages.record_at(PagePosition{place_index}).status == status)) {
                static_cast<void>(pages.set_status(page, std::move(status)));
            }
            const bool modified = (*workspace_).panel_modified(panel);
            if (pages.record_at(PagePosition{place_index}).modified != modified) {
                static_cast<void>(pages.set_modified(page, modified));
            }
            // A descriptor updated after the page was made (update_panel).
            const bool closable = node.kind == DockNodeKind::document_stack && tab_closable(panel);
            if (pages.record_at(PagePosition{place_index}).closable != closable) {
                static_cast<void>(pages.set_closable(page, closable));
            }
        }
        if (!node.panels.empty() && node.selected < node.panels.size() &&
            !dragged_out(stack, node.panels[node.selected])) {
            const PageId selected{node.panels[node.selected].value};
            static_cast<void>(pages.select(selected, PageSelectionCause::programmatic));
        }
        batch.close();
    }
    if (!caller.survived()) {
        return false;
    }
    syncing_ = false;
    // The slot again by its node: the events may have realized the site.
    StackSlot* const again = slot_for(stack);
    if (workspace_ == nullptr || again == nullptr || (*again).view != held) {
        return true;
    }
    StackSlot& slot = *again;
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    set_slot_title(slot, panel.present() ? (*workspace_).panel_title((*panel.value())) : std::string{});
    // A tool stack shows its tabs only with two or more panels; behind side
    // tabs and in the flyout, never (the side tabs choose the panel).
    // A document stack shows its tabs unless the workspace is a single
    // document interface (DockWorkspace::document_tabs_shown).
    const bool document_tabs = node.kind == DockNodeKind::document_stack && (*workspace_).document_tabs_shown();
    const bool strip_shown = (document_tabs || (node.kind == DockNodeKind::tool_stack && pages.count() >= 2U)) &&
                             !slot.auto_hidden && !slot.in_flyout;
    PageStrip& strip = *view.strip();
    if (strip.visible.read() != strip_shown) {
        strip.visible = strip_shown;
        view.invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test);
    }
    return true;
}

// The selected panel of a stack being shown gets its content, created by
// its factory the first time (lazy creation). The stack is named by its
// node, not a slot: the factory is application code, and a layout edit it
// makes (show_panel, activate_panel, hide_panel, add_panels) realizes the
// site again, which replaces stacks_. The view is held across the
// factory, and the content is given only if the stack's slot still holds
// that view (A-gf-controls-03-F2). Whether the site survived the factory.
bool DockSite::supply_content(DockNodeId stack) {
    const StackSlot* const slot = slot_for(stack);
    if (workspace_ == nullptr || slot == nullptr || !(*slot).view || ((*slot).collapsed && !(*slot).in_flyout)) {
        return true;
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(*slot);
    if (panel.absent()) {
        return true;
    }
    const std::shared_ptr<StackView> view = (*slot).view;
    const PageId page{((*panel.value())).value};
    if ((*view).page_content(page)) {
        return true;
    }
    const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
    const Control::Ptr content = (*workspace_).create_panel_content((*panel.value()));
    if (!caller.survived()) {
        return false;
    }
    if (!content || workspace_ == nullptr) {
        return true;
    }
    const StackSlot* const after = slot_for(stack);
    if (after == nullptr || (*after).view != view) {
        return true;
    }
    static_cast<void>((*view).set_page_content(page, content));
    return true;
}

// The stacks are the window's F6 regions in tree order, where the site's
// regions were before (or at the end); the program's other regions keep
// their places.
void DockSite::update_focus_regions() {
    Window* const host = attached_window();
    if (host == nullptr) {
        return;
    }
    std::vector<Control::Ptr> current = (*host).focus_regions();
    std::vector<Control::Ptr> regions{};
    regions.reserve(current.size() + stacks_.size());
    std::optional<std::size_t> insert_at{};
    for (const Control::Ptr& region : current) {
        bool ours = false;
        for (const Control::WeakPtr& registered : registered_regions_) {
            if (registered.lock() == region) {
                ours = true;
            }
        }
        if (ours) {
            if (!insert_at) {
                insert_at = regions.size();
            }
            continue;
        }
        regions.push_back(region);
    }
    const std::size_t at = insert_at.value_or(regions.size());
    stx::Vector<Control::Ptr> ours{};
    ours.reserve_or_throw(stacks_.size() + sides_.size());
    for (const StackSlot& slot : stacks_) {
        if (slot.view && !slot.auto_hidden) {
            ours.append_or_throw(slot.view);
        }
    }
    // Then each document frame, in tree order.
    for (const FrameSlot& slot : frames_) {
        if (slot.frame) {
            ours.append_or_throw(slot.frame);
        }
    }
    // Then each side strip that has tabs.
    for (const SideStrip& entry : sides_) {
        if (entry.strip && !entry.panels.empty()) {
            ours.append_or_throw(entry.strip);
        }
    }
    const stx::Vector<Control::Ptr>::Read ours_view = ours.view();
    regions.insert(regions.begin() + static_cast<std::ptrdiff_t>(at), ours_view.begin(), ours_view.end());
    try {
        (*host).set_focus_regions(std::move(regions));
    } catch (const std::invalid_argument&) {
        // The program made the site (or an ancestor) a region itself; its
        // stacks then stay out of the list.
        return;
    }
    registered_regions_.clear();
    for (const Control::Ptr& view : ours.view()) {
        registered_regions_.push_back(view);
    }
}

namespace {

bool focus_within(const Control& site, Window* host) {
    if (host == nullptr) {
        return false;
    }
    const Control::Ptr focused = (*host).focused_control();
    if (!focused) {
        return false;
    }
    const bool inside = (*focused).runtime_id() == site.runtime_id() || site.contains(*focused);
    return inside;
}

} // namespace

void DockSite::on_layout_changed(const DockLayoutChange&) {
    // The program changed the layout under a drag: the drag ends, never
    // applied to a stale tree (docking study 5.1, invariant 2). A drop's own
    // transaction runs while settling. A drag this site only shows ends
    // with its own site.
    if (drag_.guest) {
        leave_guest_drag();
    } else if (drag_.phase == DockDragPhase::armed || drag_.phase == DockDragPhase::dragging) {
        end_drag(DockDragEnd::layout_changed);
    }
    const bool focus_was_inside = focus_within(*this, attached_window());
    // The flyout stays only while its panel is still in the same stack and
    // that stack is still auto-hidden or docked (a collapsed stack's flyout
    // is checked again by the next layout pass).
    if (flyout_panel().present() && workspace_ != nullptr) {
        const DockPanelLocation location = (*workspace_).layout().locate(flyout_panel().take());
        const StackSlot* const slot = slot_for(flyout_stack_id());
        const bool was_auto_hidden = slot != nullptr && (*slot).auto_hidden;
        const bool still_auto_hidden = location.placement == DockPlacementKind::auto_hidden && was_auto_hidden;
        const bool still_collapsed = location.placement == DockPlacementKind::docked && !was_auto_hidden;
        const bool kept = location.stack == flyout_stack_id() && (still_auto_hidden || still_collapsed);
        if (!kept) {
            close_flyout(DockFlyoutCause::layout);
        }
    }
    realize();
    if (flyout_panel().present()) {
        StackSlot* const slot = slot_for(flyout_stack_id());
        if (slot != nullptr && (*slot).in_flyout) {
            const DockNodeId stack = (*slot).stack;
            const std::shared_ptr<StackView> held = (*slot).view;
            const DockPanelId shown = flyout_panel().take();
            const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
            syncing_ = true;
            static_cast<void>((*held).pages().select(PageId{shown.value}, PageSelectionCause::programmatic));
            // The selection's handlers are application code (audit M8).
            if (!caller.survived()) {
                return;
            }
            syncing_ = false;
            StackSlot* const again = slot_for(stack);
            if (again == nullptr || (*again).view != held || workspace_ == nullptr) {
                return;
            }
            set_slot_title(*again, (*workspace_).panel_title(shown));
            if (!supply_content(stack)) {
                return;
            }
            place_flyout();
        }
    }
    refocus_if_lost(focus_was_inside);
}

// Focus was in the site and left it with a stack (a panel hidden, closed,
// moved or collapsed): it goes to the active panel, else the active
// document, else the first stack shown.
void DockSite::refocus_if_lost(bool focus_was_inside) {
    if (!focus_was_inside || workspace_ == nullptr) {
        return;
    }
    Window* const host = attached_window();
    if (host == nullptr || focus_within(*this, host)) {
        return;
    }
    const stx::Array<stxlib::Optional<DockPanelId>, 2> candidates{(*workspace_).active_panel(),
                                                                  (*workspace_).active_document()};
    for (const stxlib::Optional<DockPanelId>& held : candidates.view()) {
        if (held.absent()) {
            continue;
        }
        const DockPanelId& candidate = (*held.value());
        if (frame_for(candidate) != nullptr) {
            static_cast<void>((*workspace_).activate_panel(candidate, DockActivationCause::fallback));
            return;
        }
        const DockPanelLocation location = (*workspace_).layout().locate(candidate);
        const StackSlot* const slot = slot_for(location.stack);
        if (slot == nullptr || (*slot).collapsed) {
            continue;
        }
        static_cast<void>((*workspace_).activate_panel(candidate, DockActivationCause::fallback));
        return;
    }
    for (const StackSlot& slot : stacks_) {
        if (slot.collapsed) {
            continue;
        }
        const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
        if (panel.absent()) {
            continue;
        }
        static_cast<void>((*workspace_).activate_panel((*panel.value()), DockActivationCause::fallback));
        return;
    }
}

void DockSite::on_view_selection(DockNodeId stack, const PageSelectionChange& change) {
    if (syncing_ || workspace_ == nullptr || change.new_page.absent()) {
        return;
    }
    if (change.cause == PageSelectionCause::programmatic || change.cause == PageSelectionCause::first_page ||
        change.cause == PageSelectionCause::fallback) {
        return;
    }
    // The user chose a tab: the layout records the selection.
    const DockPanelId panel(((*change.new_page.value())).value);
    DockTransaction transaction{};
    transaction.origin = DockEditOrigin::user;
    transaction.edits.push_back(DockEdit::select(panel));
    // Held across the layout change's and activation's handlers, which may
    // release the workspace or edit the layout (A-gf-controls-03-F3).
    const Control::Ptr retained = weak_from_this().lock();
    static_cast<void>((*workspace_).apply(transaction));
    if (workspace_ == nullptr || !is_alive()) {
        return;
    }
    // A stack that held the active panel now shows another: it becomes
    // active (focus, if it moved, says the same).
    const stxlib::Optional<DockPanelId>& active = (*workspace_).active_panel();
    if (change.old_page.present() && active.present() && ((*active.value())).value == ((*change.old_page.value())).value) {
        (*workspace_).note_active(panel, DockActivationCause::keyboard);
        if (workspace_ == nullptr || !is_alive()) {
            return;
        }
    }
    StackSlot* const slot = slot_for(stack);
    if (slot != nullptr) {
        set_slot_title(*slot, (*workspace_).panel_title(panel));
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

void DockSite::on_view_content(DockNodeId stack, const PageContentRequest&) {
    if (syncing_) {
        return;
    }
    // Nothing of the site is used after it.
    static_cast<void>(supply_content(stack));
}

// A document tab's close (the accessibility action until the document
// preset's glyph arrives): the workspace closes the document.
void DockSite::on_view_close(DockNodeId, PageCloseRequest& request) {
    if (workspace_ == nullptr || request.handled) {
        return;
    }
    const DockPanelId panel(request.page.value);
    if (!position_command_enabled(panel, DockPositionCommand::close)) {
        return;
    }
    request.handled = true;
    static_cast<void>(run_position_command(panel, DockPositionCommand::close));
}

void DockSite::on_activation_changed(const DockActivationChange&) {
    invalidate(Dirty::paint | Dirty::semantics);
}

// Focus entered a stack: its selected panel is the active panel, and a
// control in the panel's content is remembered for its next activation.
void DockSite::on_focus_moved(const FocusedControlChange&) {
    if (workspace_ == nullptr) {
        return;
    }
    Window* const host = attached_window();
    if (host == nullptr) {
        return;
    }
    const Control::Ptr focused = (*host).focused_control();
    const bool in_flyout = focus_in_flyout();
    bool on_side_strip = false;
    for (const SideStrip& entry : sides_) {
        if (focused && entry.strip && (*entry.strip).runtime_id() == (*focused).runtime_id()) {
            on_side_strip = true;
        }
    }
    if (focused && !in_flyout && !on_side_strip) {
        focus_outside_ = focused;
    }
    if (flyout_presentation_.is_open()) {
        if (in_flyout) {
            flyout_focused_ = true;
        } else if (on_side_strip && flyout_focus_pending_) {
            // A side tab's press opened the flyout and the strip then took
            // focus (PageStrip's order): focus goes into the flyout.
            flyout_focus_pending_ = false;
            focus_into_flyout();
            return;
        } else if (flyout_focused_ && !on_side_strip && !menu_from_flyout() && !position_menu_open()) {
            // Focus left a flyout that had it (a side strip keeps it out);
            // where it went is noted below as for any focus move.
            close_flyout(DockFlyoutCause::focus_lost);
        }
    }
    if (!focused) {
        return;
    }
    if (note_frame_focus(focused)) {
        return;
    }
    const std::size_t index = slot_index_of(*focused);
    if (index >= stacks_.size()) {
        return;
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(stacks_[index]);
    if (panel.absent()) {
        return;
    }
    // The view and the site held, and both checked again, across
    // activation_changed's handlers: one may hide or close a panel
    // (stacks_ shrinks or is replaced) or release the workspace
    // (A-gf-controls-03-F3).
    const DockNodeId stack = stacks_[index].stack;
    const std::shared_ptr<StackView> view = stacks_[index].view;
    const Control::Ptr retained = weak_from_this().lock();
    (*workspace_).note_active((*panel.value()), DockActivationCause::focus);
    if (workspace_ == nullptr || !is_alive() || !view) {
        return;
    }
    const StackSlot* const slot = slot_for(stack);
    if (slot == nullptr || (*slot).view != view) {
        return;
    }
    // Only a control in the panel's content is remembered (not the stack's
    // tabs), so activation returns into the panel itself.
    const Control::Ptr content = (*view).page_content(PageId{((*panel.value())).value});
    const bool in_content =
        content && ((*content).runtime_id() == (*focused).runtime_id() || (*content).contains(*focused));
    if (!in_content) {
        return;
    }
    bool remembered = false;
    for (RememberedFocus& entry : remembered_focus_) {
        if (!(entry.panel == (*panel.value()))) {
            continue;
        }
        entry.control = focused;
        remembered = true;
    }
    if (!remembered) {
        RememberedFocus entry{};
        entry.panel = (*panel.value());
        entry.control = focused;
        remembered_focus_.push_back(std::move(entry));
    }
}

// Moves focus into a panel's content: the control that last had focus
// there, else its first focusable control, else the stack's tabs.
void DockSite::focus_panel(const DockPanelId& panel) {
    Window* const host = attached_window();
    if (host == nullptr || workspace_ == nullptr) {
        return;
    }
    if (frame_for(panel) != nullptr) {
        focus_frame(panel);
        return;
    }
    const DockPanelLocation location = (*workspace_).layout().locate(panel);
    const StackSlot* slot = slot_for(location.stack);
    if (slot == nullptr) {
        return;
    }
    // A panel behind a side tab opens in its flyout, which takes focus.
    if (!(*slot).in_flyout && ((*slot).auto_hidden || (*slot).side_tabbed)) {
        static_cast<void>(open_flyout(panel, DockFlyoutCause::programmatic));
        return;
    }
    if ((*slot).collapsed && !(*slot).in_flyout) {
        return;
    }
    if (!supply_content(location.stack)) {
        return;
    }
    // The factory may have edited the layout: the slot is found again.
    slot = slot_for(location.stack);
    if (slot == nullptr || !(*slot).view) {
        return;
    }
    // Held, with the remembered controls copied, before any focus request:
    // a focus handler may edit the layout (replacing stacks_) or the
    // remembered list.
    const std::shared_ptr<StackView> view = (*slot).view;
    const PageId page{panel.value};
    stx::Vector<Control::Ptr> remembered;
    for (const RememberedFocus& entry : remembered_focus_) {
        if (!(entry.panel == panel)) {
            continue;
        }
        Control::Ptr control = entry.control.lock();
        if (control) {
            const stxlib::OperationStatus pushed = remembered.push(std::move(control));
            if (pushed.failed()) {
                throw std::bad_alloc();
            }
        }
    }
    for (const Control::Ptr& control : remembered.view()) {
        if (focus_candidate(*control) && (*view).contains(*control) && (*host).request_focus(control)) {
            return;
        }
    }
    const Control::Ptr content = (*view).page_content(page);
    if (content) {
        if (focus_candidate(*content) && (*host).request_focus(content)) {
            return;
        }
        const Control::Ptr inner = first_focusable(content);
        if (inner && (*host).request_focus(inner)) {
            return;
        }
    }
    const std::shared_ptr<PageStrip> strip = (*view).strip();
    if (strip && focus_candidate(*strip)) {
        static_cast<void>((*host).request_focus(strip));
    }
}

stxlib::Optional<DockPanelId> DockSite::focused_panel() const {
    const Window* const host = attached_window();
    if (host == nullptr) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const Control::Ptr focused = (*host).focused_control();
    if (!focused) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const std::size_t framed = frame_index_of(*focused);
    if (framed < frames_.size()) {
        const stxlib::Optional<DockPanelId> panel = stxlib::Optional<DockPanelId>::of(frames_[framed].panel);
        return panel;
    }
    const std::size_t index = slot_index_of(*focused);
    if (index >= stacks_.size()) {
        return stxlib::Optional<DockPanelId>::none();
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(stacks_[index]);
    return panel;
}

bool DockSite::focus_in_tool_stack() const {
    const Window* const host = attached_window();
    if (host == nullptr) {
        return false;
    }
    const Control::Ptr focused = (*host).focused_control();
    if (!focused) {
        return false;
    }
    const std::size_t index = slot_index_of(*focused);
    const bool tool = index < stacks_.size() && stacks_[index].kind == DockNodeKind::tool_stack;
    return tool;
}

// -- attachment ----------------------------------------------------------------

void DockSite::on_attachment_committed() noexcept {
    Control::on_attachment_committed();
    Window* const host = attached_window();
    if (host == nullptr) {
        return;
    }
    try {
        if (followed_window_ != host) {
            focus_token_.disconnect();
            focus_token_ = (*host).focused_control_changed().subscribe(
                *this, Delegate<const FocusedControlChange&>::bind<DockSite, &DockSite::on_focus_moved>(*this));
            capture_token_.disconnect();
            capture_token_ = (*host).pointer_capture_changed().subscribe(
                *this, Delegate<const PointerCaptureChange&>::bind<DockSite, &DockSite::on_capture_changed>(*this));
            active_token_.disconnect();
            active_token_ = (*host).active_changed().subscribe(
                *this, Delegate<bool>::bind<DockSite, &DockSite::on_window_active>(*this));
            followed_window_ = host;
        }
        // The window's root reports every pointer event outside overlays:
        // hover over the side tabs, the pointer leaving a flyout, and presses
        // outside it.
        if (observed_root_window_ != host) {
            root_pointer_.disconnect();
            observed_root_window_ = nullptr;
            if (const Control::Ptr root = (*host).root()) {
                root_pointer_ = (*root).pointer_preview_observed().subscribe(
                    *this, Delegate<const PointerEvent&>::bind<DockSite, &DockSite::on_root_pointer>(*this));
                observed_root_window_ = host;
            }
        }
        update_focus_regions();
        if (workspace_ != nullptr) {
            (*workspace_).publish_command_targets();
        }
        // The main site presents the workspace as its window's document
        // area (the window's MDI calls).
        bind_document_area();
        sync_frame_buttons_on_strip();
    } catch (...) {
    }
}

void DockSite::on_detaching_from_window(SurfaceRoot& former_window) noexcept {
    close_flyout(DockFlyoutCause::programmatic);
    close_navigator();
    close_position_menu();
    capture_token_.disconnect();
    active_token_.disconnect();
    // The stamp's picture is the former window's image. A release that
    // fails (allocation while marking the repaint) leaves the image to the
    // window's end.
    if (drag_.picture.present() && !drag_.guest) {
        try {
            static_cast<void>(former_window.release_control_snapshot((*drag_.picture.value()).image));
        } catch (...) {
        }
    }
    drag_.picture.reset();
    // The guest showing this drag stops too (A-gf-controls-04-F2); the
    // former window ends the capture itself.
    abandon_drag(false);
    // Ending the frame gesture on detach cannot fail on the site's thread:
    // a throw here is a defect, stopped at the gate.
    const bool cancelled = true;
    detail::call_failing_fast("dock_site.detach_frame_gesture", &DockSite::end_frame_gesture, *this, cancelled);
    release_frame_buttons_on_strip();
    unbind_document_area();
    focus_token_.disconnect();
    followed_window_ = nullptr;
    root_pointer_.disconnect();
    observed_root_window_ = nullptr;
    try {
        std::vector<Control::Ptr> regions = former_window.focus_regions();
        std::vector<Control::Ptr> kept{};
        kept.reserve(regions.size());
        for (const Control::Ptr& region : regions) {
            bool ours = false;
            for (const Control::WeakPtr& registered : registered_regions_) {
                if (registered.lock() == region) {
                    ours = true;
                }
            }
            if (!ours) {
                kept.push_back(region);
            }
        }
        former_window.set_focus_regions(std::move(kept));
    } catch (...) {
    }
    registered_regions_.clear();
    // The workspace's targets leave the window with the site.
    const stx::Array<CommandRouteStage, 2> stages{CommandRouteStage::active_panel, CommandRouteStage::active_document};
    for (const CommandRouteStage stage : stages.view()) {
        try {
            former_window.set_command_target(stage, {});
        } catch (...) {
        }
    }
    Control::on_detaching_from_window(former_window);
}

// -- the flyout's view ---------------------------------------------------------

// The flyout takes the stack's view (it needs StackView, defined here); the
// rest of auto-hide is in dock_site_auto_hide.cpp.
void DockSite::move_view_to_flyout(StackSlot& slot) {
    // The slot is named by its node from here: flyout_adopt and the
    // selection raise events whose handlers are application code, and a
    // layout edit they make replaces stacks_ (audit M8).
    const DockNodeId stack = slot.stack;
    const std::shared_ptr<StackView> held = slot.view;
    const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
    static_cast<void>(remove_child((*held).runtime_id()));
    slot.in_flyout = true;
    flyout_adopt(held);
    if (!caller.survived()) {
        return;
    }
    const std::shared_ptr<PageStrip> strip = (*held).strip();
    if (strip && (*strip).visible.read()) {
        (*strip).visible = false;
    }
    if (!flyout_panel().present()) {
        return;
    }
    const DockPanelId shown = flyout_panel().take();
    // The side tab chose the panel: the view shows it without a layout edit.
    syncing_ = true;
    static_cast<void>((*held).pages().select(PageId{shown.value}, PageSelectionCause::programmatic));
    if (!caller.survived()) {
        return;
    }
    syncing_ = false;
    StackSlot* const again = slot_for(stack);
    if (again == nullptr || (*again).view != held || workspace_ == nullptr) {
        return;
    }
    set_slot_title(*again, (*workspace_).panel_title(shown));
    // Nothing of the site is used after it.
    static_cast<void>(supply_content(stack));
}

void DockSite::move_view_to_site(StackSlot& slot) {
    Control* const flyout_root = flyout_root_ptr();
    if (!slot.in_flyout || flyout_root == nullptr || !slot.view) {
        return;
    }
    const DockNodeId stack = slot.stack;
    const Control::Ptr view = (*flyout_root).remove_child((*slot.view).runtime_id());
    slot.in_flyout = false;
    if (view) {
        add_child(view);
        set_child_layout_collapsed(view, true);
    }
    if (workspace_ == nullptr) {
        return;
    }
    if (!sync_pages(stack)) {
        return;
    }
    invalidate(Dirty::arrange | Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// -- layout --------------------------------------------------------------------

double DockSite::caption_height() const {
    const double height = caption_strip_height * effective_text_scale();
    return height;
}

Size DockSite::stack_minimum(const DockNode& node) const {
    double width = 0.0;
    double height = 0.0;
    for (const DockPanelId& panel : node.panels) {
        const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor(panel);
        if (descriptor == nullptr) {
            continue;
        }
        width = std::max(width, (*descriptor).minimum_size.width);
        height = std::max(height, (*descriptor).minimum_size.height);
    }
    if (node.kind == DockNodeKind::tool_stack) {
        height += caption_height();
        if (node.panels.size() >= 2U) {
            height += strip_extent(*this);
        }
    } else if ((*workspace_).document_tabs_shown()) {
        height += strip_extent(*this);
    }
    const Size minimum{width, height};
    return minimum;
}

// A stack's largest size: its largest panel's maximum, unbounded (infinity)
// when any panel bounds nothing, with the caption and strip the minimum
// counts added to a bounded height.
Size DockSite::stack_maximum(const DockNode& node) const {
    const double unbounded = std::numeric_limits<double>::infinity();
    double width = 0.0;
    double height = 0.0;
    for (const DockPanelId& panel : node.panels) {
        const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor(panel);
        const double panel_width = descriptor == nullptr ? 0.0 : (*descriptor).maximum_size.width;
        const double panel_height = descriptor == nullptr ? 0.0 : (*descriptor).maximum_size.height;
        width = std::isfinite(panel_width) && panel_width > 0.0 ? std::max(width, panel_width) : unbounded;
        height = std::isfinite(panel_height) && panel_height > 0.0 ? std::max(height, panel_height) : unbounded;
    }
    if (node.panels.empty() || node.kind != DockNodeKind::tool_stack) {
        const Size none{unbounded, unbounded};
        return none;
    }
    if (std::isfinite(height)) {
        height += caption_height();
        if (node.panels.size() >= 2U) {
            height += strip_extent(*this);
        }
    }
    const Size maximum{width, height};
    return maximum;
}

// Recurses once per dock node level: a committed tree is at most
// dock_maximum_depth (32) deep, refused beyond by the invariant check;
// a few hundred bytes of stack per level.
// recursion-bound: dock_maximum_depth; stack 192 bytes per level
DockSite::Extent DockSite::extent_of(DockNodeId node_id, std::span<const DockNodeId> collapsed) const {
    Extent extent{};
    const DockNode* const node = (*workspace_).layout().find_node(node_id);
    if (node == nullptr) {
        return extent;
    }
    if ((*node).kind == DockNodeKind::tool_stack) {
        if (contains_node(collapsed, node_id) || hidden_by_drag(node_id)) {
            return extent;
        }
        extent.present = true;
        extent.minimum = stack_minimum(*node);
        extent.maximum = stack_maximum(*node);
        return extent;
    }
    const double unbounded = std::numeric_limits<double>::infinity();
    extent.maximum = Size{unbounded, unbounded};
    if ((*node).kind == DockNodeKind::document_stack) {
        if (hidden_by_drag(node_id)) {
            return extent;
        }
        extent.present = true;
        extent.minimum = stack_minimum(*node);
        return extent;
    }
    if ((*node).kind == DockNodeKind::document_area) {
        // The document area is always there, empty or not (decision DK-19).
        // Its frames overlap inside it and ask for no room, and it bounds
        // nothing.
        extent.present = true;
        if (!((*node).first == DockNodeId{}) && !document_frames_shown()) {
            const Extent content = extent_of((*node).first, collapsed);
            if (content.present) {
                extent.minimum = content.minimum;
            }
        }
        return extent;
    }
    const Extent first = extent_of((*node).first, collapsed);
    const Extent second = extent_of((*node).second, collapsed);
    if (!first.present) {
        return second;
    }
    if (!second.present) {
        return first;
    }
    extent.present = true;
    // Along the axis the sizes add (infinity when either is unbounded);
    // across it the larger bounds, so a maximum never squeezes a neighbour.
    if ((*node).axis == DockAxis::horizontal) {
        extent.minimum.width = first.minimum.width + seam_bar_thickness + second.minimum.width;
        extent.minimum.height = std::max(first.minimum.height, second.minimum.height);
        extent.maximum.width = first.maximum.width + seam_bar_thickness + second.maximum.width;
        extent.maximum.height = std::max(first.maximum.height, second.maximum.height);
    } else {
        extent.minimum.width = std::max(first.minimum.width, second.minimum.width);
        extent.minimum.height = first.minimum.height + seam_bar_thickness + second.minimum.height;
        extent.maximum.width = std::max(first.maximum.width, second.maximum.width);
        extent.maximum.height = first.maximum.height + seam_bar_thickness + second.maximum.height;
    }
    return extent;
}

Size DockSite::minimum_size() const {
    if (workspace_ == nullptr) {
        return Size{};
    }
    const std::vector<DockNodeId> none{};
    const Extent extent = extent_of(site_root(), none);
    return extent.minimum;
}

// The tool stacks to collapse at `available` (decision DK-23): every tool
// stack while the document area is maximized; else, while the tree does not
// fit, the next stack in collapse order whose collapse reduces the shortfall.
std::vector<DockNodeId> DockSite::plan_collapse(Size available) const {
    std::vector<DockNodeId> collapsed{};
    // A floating window keeps its minimum size instead (phase D4).
    if (floating()) {
        return collapsed;
    }
    stx::Vector<CollapseCandidate> candidates;
    const stxlib::OperationStatus reserved = candidates.reserve(stacks_.size());
    if (reserved.failed()) {
        throw std::bad_alloc();
    }
    for (std::size_t order = 0; order < stacks_.size(); ++order) {
        const StackSlot& slot = stacks_[order];
        if (slot.kind != DockNodeKind::tool_stack || slot.auto_hidden) {
            continue;
        }
        const DockNode* const node = (*workspace_).layout().find_node(slot.stack);
        if (node == nullptr) {
            continue;
        }
        CollapseCandidate candidate{};
        candidate.stack = slot.stack;
        candidate.order = order;
        candidate.priority = std::numeric_limits<std::int32_t>::min();
        for (const DockPanelId& panel : (*node).panels) {
            const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor(panel);
            const std::int32_t priority = descriptor == nullptr ? 0 : (*descriptor).collapse_priority;
            candidate.priority = std::max(candidate.priority, priority);
        }
        const stxlib::OperationStatus pushed = candidates.push(std::move(candidate));
        if (pushed.failed()) {
            throw std::bad_alloc();
        }
    }
    if (maximized_) {
        for (const StackSlot& slot : stacks_) {
            if (slot.kind == DockNodeKind::tool_stack && !slot.auto_hidden) {
                collapsed.push_back(slot.stack);
            }
        }
        return collapsed;
    }
    const DockNodeId root = (*workspace_).layout().state().main_root;
    Extent extent = extent_of(root, collapsed);
    {
        stx::Vector<CollapseCandidate>::Write candidate_view = candidates.mutable_view();
        std::sort(candidate_view.begin(), candidate_view.end(), CollapsesEarlier{});
    }
    candidates.note_reordered();
    for (const CollapseCandidate& candidate : candidates.view()) {
        const bool wide = extent.minimum.width > available.width + extent_tolerance;
        const bool tall = extent.minimum.height > available.height + extent_tolerance;
        if (!wide && !tall) {
            break;
        }
        collapsed.push_back(candidate.stack);
        const Extent trial = extent_of(root, collapsed);
        const bool narrower = wide && trial.minimum.width < extent.minimum.width - extent_tolerance;
        const bool shorter = tall && trial.minimum.height < extent.minimum.height - extent_tolerance;
        if (!narrower && !shorter) {
            collapsed.pop_back();
            continue;
        }
        extent = trial;
    }
    return collapsed;
}

// Recurses once per dock node level: a committed tree is at most
// dock_maximum_depth (32) deep, refused beyond by the invariant check;
// a few hundred bytes of stack per level.
// recursion-bound: dock_maximum_depth; stack 368 bytes per level
void DockSite::place(DockNodeId node_id, Rect bounds, std::span<const DockNodeId> collapsed) {
    const DockNode* const node = (*workspace_).layout().find_node(node_id);
    if (node == nullptr) {
        return;
    }
    if ((*node).kind == DockNodeKind::tool_stack || (*node).kind == DockNodeKind::document_stack) {
        StackSlot* const slot = slot_for(node_id);
        if (slot == nullptr) {
            return;
        }
        (*slot).bounds = bounds;
        if ((*node).kind == DockNodeKind::tool_stack) {
            (*slot).caption = {bounds.x, bounds.y, bounds.width, std::min(bounds.height, caption_height())};
        }
        return;
    }
    if ((*node).kind == DockNodeKind::document_area) {
        document_area_ = bounds;
        if ((*node).first == DockNodeId{} || document_frames_shown()) {
            return;
        }
        // Content wholly held out by a drag leaves the area empty.
        if (extent_of((*node).first, collapsed).present) {
            place((*node).first, bounds, collapsed);
        }
        return;
    }
    const Extent first = extent_of((*node).first, collapsed);
    const Extent second = extent_of((*node).second, collapsed);
    if (!first.present) {
        place((*node).second, bounds, collapsed);
        return;
    }
    if (!second.present) {
        place((*node).first, bounds, collapsed);
        return;
    }
    const bool horizontal = (*node).axis == DockAxis::horizontal;
    const double extent = horizontal ? bounds.width : bounds.height;
    const double seam = seam_bar_thickness;
    const double span = std::max(0.0, extent - seam);
    const double first_minimum = horizontal ? first.minimum.width : first.minimum.height;
    const double second_minimum = horizontal ? second.minimum.width : second.minimum.height;
    const double first_maximum = horizontal ? first.maximum.width : first.maximum.height;
    const double second_maximum = horizontal ? second.maximum.width : second.maximum.height;
    const DockSplitSizes sizes =
        solve_dock_split_bounded(span, (*node).ratio, first_minimum, second_minimum, first_maximum, second_maximum);
    SeamSlot record{};
    record.split = node_id;
    record.item = seam_identity(node_id);
    record.axis = (*node).axis;
    record.span = span;
    record.first = sizes.first;
    record.first_minimum = first_minimum;
    record.second_minimum = second_minimum;
    record.first_maximum = first_maximum;
    record.second_maximum = second_maximum;
    Rect first_bounds{};
    Rect second_bounds{};
    const bool slop = surface_root() == nullptr || (*surface_root()).hit_slop();
    const double reach = slop ? seam_hit_extension : 0.0;
    if (horizontal) {
        record.span_start = bounds.x;
        first_bounds = {bounds.x, bounds.y, sizes.first, bounds.height};
        record.bar = {bounds.x + sizes.first, bounds.y, seam, bounds.height};
        second_bounds = {bounds.x + sizes.first + seam, bounds.y, sizes.second, bounds.height};
        record.hit = {record.bar.x - reach, bounds.y, seam + reach * 2.0, bounds.height};
    } else {
        record.span_start = bounds.y;
        first_bounds = {bounds.x, bounds.y, bounds.width, sizes.first};
        record.bar = {bounds.x, bounds.y + sizes.first, bounds.width, seam};
        second_bounds = {bounds.x, bounds.y + sizes.first + seam, bounds.width, sizes.second};
        record.hit = {bounds.x, record.bar.y - reach, bounds.width, seam + reach * 2.0};
    }
    seams_.push_back(record);
    place((*node).first, first_bounds, collapsed);
    place((*node).second, second_bounds, collapsed);
}

Size DockSite::measure(Size available) {
    return available;
}

Size DockSite::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Control::measure_intrinsic(constraint);
    const Size least = min_content_within(constraint, measured, Size{});
    return least;
}

// Whether this pass's seams differ from the last pass's.
bool DockSite::seams_moved() const noexcept {
    if (previous_seams_.size() != seams_.size()) {
        return true;
    }
    for (std::size_t index = 0; index < seams_.size(); ++index) {
        const bool same = previous_seams_[index].split == seams_[index].split &&
                          previous_seams_[index].bar == seams_[index].bar;
        if (!same) {
            return true;
        }
    }
    return false;
}

// One layout pass, in stages: remember the last pass and clear its
// rectangles; hold a dragged panel's page out of its view; take the side
// strips' bands and plan the collapse; place the tree; lay out the stack
// views and the side strips; follow the flyout; then publish what moved and
// update what depends on the pass (focusability, content, drag targets,
// focus).
void DockSite::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const PreviousPass previous = begin_layout_pass();
    if (workspace_ == nullptr) {
        collapsed_.clear();
        return;
    }
    const bool focus_was_inside = focus_within(*this, attached_window());
    hold_out_dragged_page();
    const Size surface{final_bounds.width, final_bounds.height};
    std::array<bool, 4> edges{};
    std::array<Rect, 4> bands{};
    tree_area_ = plan_bands_and_collapse(surface, edges, bands);
    place(site_root(), tree_area_, collapsed_);
    arrange_stack_views();
    arrange_frames();
    arrange_side_strips(edges, bands);
    follow_flyout_after_pass();
    for (StackSlot& slot : stacks_) {
        refresh_caption_state(slot);
        refresh_caption_text(slot);
    }
    finish_layout_pass(previous, surface, focus_was_inside);
}

// The last pass's seams, collapse, document area and tree area, kept to tell
// whether the site's own parts moved (the views report their own changes);
// the slots' rectangles are cleared for this pass.
DockSite::PreviousPass DockSite::begin_layout_pass() {
    previous_seams_.swap(seams_);
    seams_.clear();
    previous_collapsed_.swap(collapsed_);
    PreviousPass previous{};
    previous.document_area = document_area_;
    previous.tree_area = tree_area_;
    document_area_ = {};
    for (StackSlot& slot : stacks_) {
        slot.bounds = {};
        slot.caption = {};
    }
    return previous;
}

// A tab drag of one panel holds its page out of its view from the first
// pass of the drag (never inside the strip's own drag event).
void DockSite::hold_out_dragged_page() {
    if (drag_.phase != DockDragPhase::dragging || !drag_.panel_only || drag_.page_held_out) {
        return;
    }
    drag_.page_held_out = true;
    static_cast<void>(sync_pages(drag_.source_stack));
}

// The side strips' bands come off the edges first: those of the auto-hidden
// stacks, then, while collapsing puts stacks behind side tabs on further
// edges, theirs, planning the collapse again each time (at most once per
// edge). Fills `edges` (which edges have a band) and `bands`, sets
// collapsed_, and returns the tree's rectangle.
Rect DockSite::plan_bands_and_collapse(Size surface, std::array<bool, 4>& edges, std::array<Rect, 4>& bands) {
    for (const StackSlot& slot : stacks_) {
        if (slot.auto_hidden) {
            edges[static_cast<std::size_t>(slot.edge)] = true;
        }
    }
    Rect area = tree_area(surface, edges, bands);
    for (std::size_t attempt = 0; attempt <= edges.size(); ++attempt) {
        collapsed_ = plan_collapse(Size{area.width, area.height});
        if (maximized_) {
            break;
        }
        assign_collapsed_edges(area, collapsed_);
        bool added = false;
        for (const StackSlot& slot : stacks_) {
            if (!contains_node(collapsed_, slot.stack)) {
                continue;
            }
            const std::size_t edge = static_cast<std::size_t>(slot.edge);
            if (edges[edge]) {
                continue;
            }
            edges[edge] = true;
            added = true;
        }
        if (!added) {
            break;
        }
        area = tree_area(surface, edges, bands);
    }
    return area;
}

// Each slot's collapse from this pass's plan, and each view not in the
// flyout laid out below its caption (or collapsed).
void DockSite::arrange_stack_views() {
    for (StackSlot& slot : stacks_) {
        if (slot.auto_hidden) {
            slot.collapsed = true;
            slot.side_tabbed = false;
        } else {
            const bool shrunk = contains_node(collapsed_, slot.stack);
            // A stack a drag holds out of the layout is hidden as a collapsed
            // one is (collapsed_stacks does not list it), and not behind side
            // tabs.
            slot.collapsed = shrunk || hidden_by_drag(slot.stack);
            // Collapsed by shrinking, a tool stack goes behind side tabs; the
            // maximized document area hides it in place.
            slot.side_tabbed = shrunk && !maximized_ && slot.kind == DockNodeKind::tool_stack;
        }
        if (slot.in_flyout) {
            continue;
        }
        set_child_layout_collapsed(slot.view, slot.collapsed);
        if (slot.collapsed) {
            continue;
        }
        Rect content = slot.bounds;
        if (slot.kind == DockNodeKind::tool_stack) {
            content.y += slot.caption.height;
            content.height = std::max(0.0, content.height - slot.caption.height);
        }
        set_child_layout(slot.view, content);
    }
}

// Each edge's band, then the strips brought in line with the slots behind
// side tabs and laid out in their bands (collapsed while empty).
void DockSite::arrange_side_strips(const std::array<bool, 4>& edges, const std::array<Rect, 4>& bands) {
    for (std::size_t edge = 0; edge < sides_.size(); ++edge) {
        sides_[edge].band = edges[edge] ? bands[edge] : Rect{};
    }
    sync_side_strips();
    for (const SideStrip& entry : sides_) {
        if (!entry.strip) {
            continue;
        }
        const bool shown = !entry.panels.empty() && !entry.band.empty();
        set_child_layout_collapsed(entry.strip, !shown);
        if (shown) {
            set_child_layout(entry.strip, entry.band);
        }
    }
}

// A collapsed stack's flyout whose stack has room again closes once the pass
// is over (the window's overlays are not edited during layout); one still
// behind side tabs follows the pass.
void DockSite::follow_flyout_after_pass() {
    if (flyout_panel().absent()) {
        return;
    }
    const StackSlot* const slot = slot_for(flyout_stack_id());
    const bool behind_tabs = slot != nullptr && ((*slot).auto_hidden || (*slot).side_tabbed);
    if (!behind_tabs) {
        schedule_stale_check();
    } else {
        place_flyout();
    }
}

void DockSite::finish_layout_pass(const PreviousPass& previous, Size surface, bool focus_was_inside) {
    if (keyboard_seam_ >= seams_.size()) {
        keyboard_seam_ = 0U;
    }
    const bool moved = seams_moved() || previous_collapsed_ != collapsed_ ||
                       !(previous.document_area == document_area_) || !(previous.tree_area == tree_area_);
    if (moved) {
        invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
    }
    // The site takes focus (for its seams) only while it has some, and while
    // a drag runs (for its keys).
    // Its node offers focus only then (semantic_descriptor): the window
    // refuses focus to a site that cannot take it.
    const bool takes_focus = !seams_.empty() || drag_.phase != DockDragPhase::idle;
    if (focusable.read() != takes_focus) {
        focusable = takes_focus;
        invalidate(Dirty::semantics);
    }
    // Over the stacks' node IDs, copied first: a factory's layout edit
    // replaces stacks_ (A-gf-controls-03-F2).
    stx::Vector<DockNodeId> shown_stacks(stacks_.size());
    stx::Vector<DockNodeId>::Write::Iterator shown_stack = shown_stacks.mutable_view().begin();
    for (const StackSlot& slot : stacks_) {
        *shown_stack = slot.stack;
        ++shown_stack;
    }
    for (const DockNodeId stack : shown_stacks.view()) {
        if (!supply_content(stack)) {
            return;
        }
    }
    // The frames' content likewise, over their documents copied first.
    stx::Vector<DockPanelId> framed(frames_.size());
    stx::Vector<DockPanelId>::Write::Iterator framed_panel = framed.mutable_view().begin();
    for (const FrameSlot& slot : frames_) {
        *framed_panel = slot.panel;
        ++framed_panel;
    }
    for (const DockPanelId& panel : framed.view()) {
        if (!supply_frame_content(panel)) {
            return;
        }
    }
    if (drag_layer_) {
        set_child_layout(drag_layer_, Rect{0.0, 0.0, surface.width, surface.height});
    }
    if (drag_.phase == DockDragPhase::dragging) {
        plan_drag_targets();
    }
    if (drag_.phase == DockDragPhase::settling) {
        place_settle_target();
    }
    // During a drag the focus may stay lost; the drag's end puts it back.
    if (drag_.phase == DockDragPhase::idle) {
        refocus_if_lost(focus_was_inside);
    }
}

DockSite::CaptionGeometry DockSite::caption_geometry(Rect caption, bool menu, bool pin, bool close) const {
    const double scale = effective_text_scale();
    CaptionGeometry placed{};
    placed.caption = caption;
    placed.accent = {caption.x, caption.y, caption.width, std::min(caption.height, accent_height * scale)};
    const double key = key_side * scale;
    placed.key = {caption.x + key_inset * scale, caption.y + (caption.height - key) * 0.5, key, key};
    const double button = button_side * scale;
    const double gap = button_gap * scale;
    const double top = caption.y + (caption.height - button) * 0.5;
    const double end = caption.x + caption.width - button_end_inset * scale;
    // A button not shown leaves its rectangle empty, so nothing hits or
    // paints there, and the buttons before it move to the end.
    double next = end;
    // The left edge of the leftmost button shown, where the label ends.
    double buttons_start = end;
    if (close) {
        placed.close = {end - button, top, button, button};
        next = placed.close.x - gap;
        buttons_start = placed.close.x;
    }
    if (pin) {
        placed.pin = {next - button, top, button, button};
        next = placed.pin.x - gap;
        buttons_start = placed.pin.x;
    }
    if (menu) {
        placed.menu = {next - button, top, button, button};
        buttons_start = placed.menu.x;
    }
    const double glyph = glyph_side * scale;
    if (close) {
        placed.close_glyph = centred(placed.close, glyph, glyph);
    }
    if (pin) {
        placed.pin_glyph = centred(placed.pin, glyph, glyph);
    }
    if (menu) {
        placed.menu_glyph = centred(placed.menu, glyph, glyph);
    }
    const double label_start = placed.key.x + key + key_gap * scale;
    const double label_end = buttons_start - label_gap * scale;
    placed.label = {label_start, caption.y, std::max(0.0, label_end - label_start), caption.height};
    return placed;
}

Rect DockSite::caption_grip(const StackSlot& slot, const CaptionGeometry& placed) const {
    const double scale = effective_text_scale();
    const double start = placed.label.x + slot.title_width + label_gap * scale;
    const double end = placed.label.x + placed.label.width;
    if (end - start < caption_grip_minimum * scale) {
        return Rect{};
    }
    const double height = std::min(placed.caption.height, caption_grip_height * scale);
    const Rect grip{start, placed.caption.y + (placed.caption.height - height) * 0.5, end - start, height};
    return grip;
}

void DockSite::set_slot_title(StackSlot& slot, std::string title) {
    if (slot.caption_text_valid && slot.title == title) {
        return;
    }
    slot.title = std::move(title);
    slot.caption_text_valid = false;
    refresh_caption_state(slot);
    refresh_caption_text(slot);
}

void DockSite::refresh_caption_state(StackSlot& slot) {
    if (slot.kind != DockNodeKind::tool_stack) {
        return;
    }
    slot.menu_visible = menu_shown(slot);
    slot.pin_visible = pin_shown(slot);
    slot.close_visible = close_shown(slot);
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    const DockPositionCommand pin_command = slot.auto_hidden ? DockPositionCommand::dock
                                                             : DockPositionCommand::auto_hide;
    slot.pin_available = panel.present() && position_command_enabled((*panel.value()), pin_command);
    slot.close_available = panel.present() && (position_command_enabled((*panel.value()), DockPositionCommand::hide) ||
                                               position_command_enabled((*panel.value()), DockPositionCommand::close));
}

// A title wider than its label ends with an ellipsis, as the navigator's
// rows do, rather than cut mid-letter ("Explo", 1.0.7-pre captures); the
// shortened title is made here, never in paint.
void DockSite::refresh_caption_text(StackSlot& slot) {
    if (slot.kind != DockNodeKind::tool_stack) {
        return;
    }
    const FontSpec font = caption_font();
    const double label = slot.caption.empty()
                             ? 0.0
                             : caption_geometry(slot.caption, slot.menu_visible, slot.pin_visible, slot.close_visible)
                                   .label.width;
    if (slot.caption_text_valid && slot.caption_label_width == label && slot.caption_text_font == font) {
        return;
    }
    slot.caption_text_valid = true;
    slot.caption_label_width = label;
    slot.caption_text_font = font;
    slot.title_width = slot.title.empty() ? 0.0 : measure_text_extent_utf8(slot.title, font).logical_size.width;
    slot.title_cut = label > 0.0 && slot.title_width > label;
    if (slot.title_cut) {
        details_detail::shorten_to_width(*this, slot.title, font, label, slot.shown_title);
    }
}

// -- states --------------------------------------------------------------------

bool DockSite::focus_cue() const noexcept {
    const bool cue = focused_ && surface_focus_cue_visible();
    return cue;
}

bool DockSite::stack_current(const StackSlot& slot) const {
    if (workspace_ == nullptr) {
        return false;
    }
    const stxlib::Optional<DockPanelId>& active = (*workspace_).active_panel();
    if (active.absent() || !slot.view) {
        return false;
    }
    // Compared in place: a PageId made from the panel's would copy its
    // string, and paint asks this for every caption.
    const PageSet& pages = (*slot.view).pages();
    for (std::size_t position = 0; position < pages.count(); ++position) {
        if (pages.record_at(PagePosition{position}).id.value == (*active.value()).value) {
            return true;
        }
    }
    return false;
}

bool DockSite::menu_shown(const StackSlot& slot) const {
    // A locked layout offers no position menu (show_position_menu): its
    // button would open nothing, so the caption has none.
    const bool shown = workspace_ != nullptr && slot.kind == DockNodeKind::tool_stack &&
                       !(*workspace_).layout().user_docking_locked();
    return shown;
}

bool DockSite::pin_shown(const StackSlot& slot) const {
    // A locked layout offers no pin: the user may not move its panels.
    if (workspace_ == nullptr || slot.kind != DockNodeKind::tool_stack ||
        (*workspace_).layout().user_docking_locked()) {
        return false;
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    if (panel.absent()) {
        return false;
    }
    const stxlib::Optional<DockNodeId> owner = (*workspace_).layout().pin_owner((*panel.value()));
    const bool shown = owner.present() && *owner.value() == slot.stack;
    return shown;
}

bool DockSite::close_shown(const StackSlot& slot) const {
    if (workspace_ == nullptr) {
        return true;
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    if (panel.absent()) {
        return true;
    }
    const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor((*panel.value()));
    const bool shown = descriptor == nullptr || (*descriptor).close_button_visible;
    return shown;
}

bool DockSite::tab_closable(const DockPanelId& panel) const {
    if (workspace_ == nullptr) {
        return true;
    }
    const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor(panel);
    const bool closable = descriptor == nullptr || (*descriptor).close_button_visible;
    return closable;
}

AnatomyStateSet DockSite::seam_states(std::size_t seam) const {
    AnatomyStateSet states{};
    if (hot_.zone == Zone::seam && hot_.index == seam) {
        states.insert(AnatomyState::hot);
    }
    if (seam_drag() != nullptr && seam < seams_.size() && (*seam_drag()).split == seams_[seam].split) {
        states.insert(AnatomyState::captured);
    }
    if (focus_cue() && keyboard_seam_ == seam) {
        states.insert(AnatomyState::focus_visible);
    }
    if (!effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

AnatomyStateSet DockSite::stack_states(const StackSlot& slot) const {
    AnatomyStateSet states{};
    if (stack_current(slot)) {
        states.insert(AnatomyState::current);
    }
    if (!effectively_enabled()) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

AnatomyStateSet DockSite::button_states(std::size_t stack, Zone zone) const {
    AnatomyStateSet states{};
    if (hot_.zone == zone && hot_.index == stack) {
        states.insert(AnatomyState::hot);
    }
    if (pressed_.zone == zone && pressed_.index == stack) {
        states.insert(AnatomyState::pressed);
    }
    bool available = effectively_enabled();
    if (zone == Zone::menu && menu_open_on(stack)) {
        states.insert(AnatomyState::open);
    }
    if (zone == Zone::pin && stack < stacks_.size()) {
        // Docked is pinned: pressing the pin auto-hides the stack; an
        // auto-hidden stack's pin docks it back.
        // The commands' answers as the last layout pass or selection left
        // them (refresh_caption_state).
        const StackSlot& slot = stacks_[stack];
        if (!slot.auto_hidden) {
            states.insert(AnatomyState::checked);
        }
        available = available && slot.pin_available;
    }
    if (zone == Zone::close && stack < stacks_.size()) {
        available = available && stacks_[stack].close_available;
    }
    if (!available) {
        states.insert(AnatomyState::disabled);
    }
    return states;
}

FontSpec DockSite::caption_font() const {
    const FontSpec font{FontRole::control, 10.5, 400, false, 0.12};
    return effective_font(font);
}

// -- paint ---------------------------------------------------------------------

// Paints from the last layout pass and what it stored: the seams' and
// stacks' item names, the captions' titles (shortened where cut) and their
// buttons' flags. No string is built and no command asked, so painting
// allocates nothing.
void DockSite::on_paint(Painter& painter, Rect) {
    PartPaint part{};
    part.font = caption_font();
    part.family = ControlVisualRole::panel;
    part.role = PartRole::well;
    part.bounds = parts().document_area.bounds;
    // The workspace's area colour (DockBackColor) is the well's authored
    // background; the theme engine paints it (and withdraws it under high
    // contrast).
    if (workspace_ != nullptr) {
        part.authored_background = (*workspace_).area_background();
    }
    // Every part carries its anatomy name (PartKey), so that a theme's
    // `dock-site::part(...)` rules reach it; a seam item is known by its
    // split's node.
    part.key.set(PartKey{"document_area", {}, {}});
    paint_part(painter, *this, part);
    for (std::size_t seam = 0; seam < seams_.size(); ++seam) {
        const SeamParts parts = seam_parts(seam);
        const std::string& item = seams_[seam].item;
        part.family = ControlVisualRole::panel;
        part.states = parts.seam_bar.drawn_state_set();
        part.role = PartRole::seam;
        part.bounds = parts.seam_bar.bounds;
        part.key.set(PartKey{"seam_bar", item, {}});
        paint_part(painter, *this, part);
        part.role = PartRole::grip;
        part.mark = PartMark::grip_dots;
        part.bounds = parts.seam_grip.bounds;
        part.key.set(PartKey{"seam_grip", item, {}});
        paint_part(painter, *this, part);
        part.mark = PartMark::none;
    }
    part.key.reset();
    for (std::size_t index = 0; index < stacks_.size(); ++index) {
        const StackSlot& slot = stacks_[index];
        if (slot.collapsed || slot.kind != DockNodeKind::tool_stack || slot.caption.empty()) {
            continue;
        }
        PartItemScope scope(painter, *this, PartItemIdentity{index, 0U}, slot.caption);
        paint_caption(painter, *this, slot, index, Point{});
    }
}

// A tool stack's caption, its rectangles in the site's coordinates moved by
// `offset` into the surface's (the site's own, or the flyout's).
void DockSite::paint_caption(Painter& painter, const Control& surface, const StackSlot& slot, std::size_t index,
                             Point offset) const {
    const StackParts declared = stack_parts(slot, index);
    // The stack item's identity: its node's, so that each part carries its
    // anatomy name (the `stack` item system's) and theme rules reach it.
    const std::string& item = slot.item;
    PartPaint part{};
    part.font = caption_font();
    // The caption strip and, while current, its accent line: the pale tint
    // and the line are the default theme's (T4, decision DK-41); today's
    // panel recipe draws its selected face.
    part.family = ControlVisualRole::panel;
    part.states = declared.caption.drawn_state_set();
    part.role = PartRole::face;
    part.bounds = moved(declared.caption.drawn_bounds(), offset);
    part.key.set(PartKey{"caption", item, {}});
    paint_part(painter, surface, part);
    if (declared.caption.drawn_state_set().contains(AnatomyState::current)) {
        part.role = PartRole::keyline;
        part.bounds = moved(declared.caption_accent.drawn_bounds(), offset);
        part.key.set(PartKey{"caption_accent", item, {}});
        part.accent.set(AccentIndex{0U});
        paint_part(painter, surface, part);
        part.accent.reset();
    }
    part.role = PartRole::chip;
    part.bounds = moved(declared.caption_key.drawn_bounds(), offset);
    part.key.set(PartKey{"caption_key", item, {}});
    paint_part(painter, surface, part);
    part.role = PartRole::caption;
    part.bounds = moved(declared.caption_label.drawn_bounds(), offset);
    part.key.set(PartKey{"caption_label", item, {}});
    // The title as refresh_caption_text left it: whole, or shortened with
    // an ellipsis.
    part.text = lend_paint_text(slot.title_cut ? slot.shown_title : slot.title);
    paint_part(painter, surface, part);
    part.text = {};
    // The grip (cp29: SDR#'s dotted caption grip), in every theme: the grip
    // mark in the caption's muted ink. A sheet hides it with a transparent
    // ink, `dock-site::part(caption-grip) { muted-color: transparent; }`
    // (owner, 2026-11-11).
    const Rect grip = declared.caption_grip.drawn_bounds();
    if (!grip.empty()) {
        part.role = PartRole::grip;
        part.bounds = moved(grip, offset);
        part.key.set(PartKey{"caption_grip", item, {}});
        paint_part(painter, surface, part);
    }
    // The buttons: flat at rest with a plate when hot (the menu-item family,
    // as the tool strip's).
    struct CaptionButton final {
        const PartGeometry& button;
        const PartGeometry& glyph;
        PartMark mark;
        std::string_view name;
        std::string_view glyph_name;
    };
    const stx::Array<CaptionButton, 3> buttons{{
        {declared.caption_menu, declared.caption_menu_glyph, PartMark::chevron_down, "caption_menu", "caption_menu_glyph"},
        {declared.caption_pin, declared.caption_pin_glyph, PartMark::pin, "caption_pin", "caption_pin_glyph"},
        {declared.caption_close, declared.caption_close_glyph, PartMark::close, "caption_close", "caption_close_glyph"},
    }};
    part.family = ControlVisualRole::menu_item;
    for (const CaptionButton& entry : buttons.view()) {
        if (entry.button.drawn_bounds().empty()) {
            continue;
        }
        part.states = entry.button.drawn_state_set();
        part.role = PartRole::actuator;
        part.bounds = moved(entry.button.drawn_bounds(), offset);
        part.key.set(PartKey{entry.name, item, {}});
        paint_part(painter, surface, part);
        part.role = PartRole::glyph;
        part.bounds = moved(entry.glyph.drawn_bounds(), offset);
        part.states = entry.glyph.drawn_state_set();
        part.mark = entry.mark;
        part.key.set(PartKey{entry.glyph_name, item, {}});
        paint_part(painter, surface, part);
        part.mark = PartMark::none;
    }
}

void DockSite::append_hit_areas(std::vector<HitArea>& areas) const {
    const ScaleFrame frame = committed_window_frame();
    for (const SeamSlot& seam : seams_) {
        HitArea area{};
        area.runtime_id = runtime_id().value;
        area.part = "seam";
        area.drawn = frame_to_outer(frame, seam.bar);
        area.hit = frame_to_outer(frame, seam.hit);
        areas.push_back(area);
    }
}

// -- input ---------------------------------------------------------------------

DockSite::Hit DockSite::hit_at(Point local) const {
    Hit hit{};
    for (std::size_t seam = 0; seam < seams_.size(); ++seam) {
        if (!seams_[seam].hit.contains(local)) {
            continue;
        }
        hit.zone = Zone::seam;
        hit.index = seam;
        return hit;
    }
    for (std::size_t index = 0; index < stacks_.size(); ++index) {
        const StackSlot& slot = stacks_[index];
        if (slot.collapsed || slot.kind != DockNodeKind::tool_stack || !slot.caption.contains(local)) {
            continue;
        }
        const CaptionGeometry placed =
            caption_geometry(slot.caption, menu_shown(slot), pin_shown(slot), close_shown(slot));
        hit.index = index;
        hit.zone = Zone::caption;
        if (placed.menu.contains(local)) {
            hit.zone = Zone::menu;
        }
        if (placed.pin.contains(local)) {
            hit.zone = Zone::pin;
        }
        if (placed.close.contains(local)) {
            hit.zone = Zone::close;
        }
        return hit;
    }
    return hit;
}

void DockSite::set_hot(Hit hit) {
    if (hot_ == hit) {
        return;
    }
    hot_ = hit;
    CursorKind shape = CursorKind::arrow;
    if (hit.zone == Zone::seam && hit.index < seams_.size()) {
        shape = seams_[hit.index].axis == DockAxis::horizontal ? CursorKind::resize_horizontal
                                                               : CursorKind::resize_vertical;
    }
    cursor = stxlib::Optional<CursorKind>::of(shape);
    invalidate(Dirty::paint);
}

void DockSite::begin_seam_drag(std::size_t seam, Point local) {
    const SeamSlot& slot = seams_[seam];
    const double along = slot.axis == DockAxis::horizontal ? local.x : local.y;
    resize_drag_ = SeamDrag{slot.split, along - (slot.span_start + slot.first)};
    keyboard_seam_ = seam;
    invalidate(Dirty::paint);
}

stxlib::Optional<std::size_t> DockSite::seam_of_split(const DockNodeId split) const noexcept {
    for (std::size_t index = 0; index < seams_.size(); ++index) {
        if (seams_[index].split == split) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>{};
}

void DockSite::continue_seam_drag(Point local) {
    const SeamDrag* const drag = seam_drag();
    if (drag == nullptr) {
        return;
    }
    const SeamDrag held = *drag;
    const stxlib::Optional<std::size_t> found = seam_of_split(held.split);
    if (found.absent()) {
        // The split left the tree during the drag: the drag ends.
        resize_drag_ = std::monostate{};
        invalidate(Dirty::paint);
        return;
    }
    const std::size_t seam = *found.value();
    const SeamSlot& slot = seams_[seam];
    const double along = slot.axis == DockAxis::horizontal ? local.x : local.y;
    const double first = along - held.offset - slot.span_start;
    static_cast<void>(set_seam_first(seam, first));
}

// Sets the first child's extent of a seam's split, clamped to both
// minimums, as one user transaction recording the ratio.
bool DockSite::set_seam_first(std::size_t seam, double first) {
    if (workspace_ == nullptr || seam >= seams_.size() || !std::isfinite(first)) {
        return false;
    }
    SeamSlot& slot = seams_[seam];
    if (slot.span <= 0.0) {
        return false;
    }
    const DockSplitSizes sizes = solve_dock_split_bounded(slot.span, first / slot.span, slot.first_minimum,
                                                          slot.second_minimum, slot.first_maximum, slot.second_maximum);
    const double clamped = sizes.first;
    if (std::abs(clamped - slot.first) < 1e-6) {
        return false;
    }
    // The ratio lies strictly inside (0, 1); a child at zero keeps a
    // vanishing share.
    const double smallest = 1e-6;
    const double ratio = std::clamp(clamped / slot.span, smallest, 1.0 - smallest);
    DockTransaction transaction{};
    transaction.origin = DockEditOrigin::user;
    transaction.edits.push_back(DockEdit::set_ratio(slot.split, ratio));
    const DockTransactionResult result = (*workspace_).apply(transaction);
    if (!result) {
        return false;
    }
    slot.first = clamped;
    return true;
}

bool DockSite::move_seam(std::size_t seam, double delta) {
    if (seam >= seams_.size()) {
        return false;
    }
    const double first = seams_[seam].first + delta;
    const bool moved = set_seam_first(seam, first);
    return moved;
}

bool DockSite::focus_seam(std::size_t seam) {
    require_mutable();
    Window* const host = attached_window();
    if (host == nullptr || seam >= seams_.size()) {
        return false;
    }
    keyboard_seam_ = seam;
    invalidate(Dirty::paint | Dirty::semantics);
    const bool focused = (*host).request_focus(shared_from_this());
    return focused;
}

stxlib::Optional<std::size_t> DockSite::focused_seam() const noexcept {
    if (!focused_ || seams_.empty()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const stxlib::Optional<std::size_t> seam = stxlib::Optional<std::size_t>::of(keyboard_seam_);
    return seam;
}

// A press in a seam's hit band, which reaches past the bar into the stacks
// on both sides, starts dragging the seam (the site captures the pointer).
// A press anywhere else in a stack's content activates its panel before the
// pressed control takes focus, so a click on an unfocusable part of a panel
// still activates it. Presses on a stack's tabs are left to the strip.
void DockSite::on_pointer_preview(PointerEvent& event) {
    // A press outside the flyout closes it before the press activates
    // anything (the window's root observes it too, after this when the site
    // is the root).
    if (event.action == PointerAction::down) {
        close_on_outside_press(event);
    }
    if (workspace_ == nullptr) {
        return;
    }
    // A document tab sliding along its strip tears off when the pointer
    // leaves the strip's band.
    if (event.action == PointerAction::move && drag_.phase == DockDragPhase::idle && tear_off_document_tab(event)) {
        event.handled = true;
        return;
    }
    if (event.action != PointerAction::down || event.button != PointerButton::primary) {
        return;
    }
    document_stepping_ = false;
    if (drag_.phase == DockDragPhase::settling) {
        event.handled = true;
        return;
    }
    const ScaleFrame local_frame = window_frame();
    const Point local = frame_to_inner(local_frame, event.position);
    const Hit hit = hit_at(local);
    Window* const host = attached_window();
    if (hit.zone == Zone::seam && host != nullptr) {
        const std::uint64_t pointer = event.pointer_id == 0U ? 1U : event.pointer_id;
        (*host).capture_pointer(shared_from_this(), pointer);
        begin_seam_drag(hit.index, local);
        event.handled = true;
        return;
    }
    for (const StackSlot& slot : stacks_) {
        if (slot.collapsed || !slot.view) {
            continue;
        }
        if (!(*slot.view).absolute_bounds().contains(event.position)) {
            continue;
        }
        const std::shared_ptr<PageStrip>& strip = (*slot.view).strip();
        if (strip && (*strip).visible.read() && (*strip).absolute_bounds().contains(event.position)) {
            return;
        }
        const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
        const stxlib::Optional<DockPanelId>& active = (*workspace_).active_panel();
        if (panel.present() && !(active.present() && (*active.value()) == (*panel.value()))) {
            static_cast<void>((*workspace_).activate_panel((*panel.value()), DockActivationCause::pointer));
        }
        return;
    }
    // A press anywhere in a document frame activates its document first, its
    // frame coming to the front (WinForms' MDI): the frontmost frame under
    // the pointer.
    const FrameSlot* pressed = nullptr;
    for (const FrameSlot& slot : frames_) {
        if (!slot.frame || !(*slot.frame).absolute_bounds().contains(event.position)) {
            continue;
        }
        if (pressed == nullptr || slot.order >= (*pressed).order) {
            pressed = &slot;
        }
    }
    if (pressed == nullptr) {
        return;
    }
    const DockPanelId panel = (*pressed).panel;
    const stxlib::Optional<DockPanelId>& active = (*workspace_).active_panel();
    if (!(active.present() && (*active.value()) == panel)) {
        static_cast<void>((*workspace_).activate_panel(panel, DockActivationCause::pointer));
    }
}

void DockSite::on_mouse_leave() {
    if (seam_drag() == nullptr) {
        set_hot({});
    }
    Control::on_mouse_leave();
}

void DockSite::on_mouse_down(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_down(arguments);
}

void DockSite::on_mouse_up(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_up(arguments);
}

void DockSite::on_mouse_move(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_move(arguments);
}

void DockSite::on_mouse_wheel(MouseEventArgs& arguments) {
    handle_mouse(arguments);
    Control::on_mouse_wheel(arguments);
}

// The site's press, release and move (by arguments.action); a wheel only
// meets the settling drag.
void DockSite::handle_mouse(MouseEventArgs& arguments) {
    const Point local = arguments.location;
    // A floating window moved by its caption (phase D4).
    if (window_move_.active) {
        const Control::Ptr keep = shared_from_this();
        if (arguments.action == PointerAction::move) {
            continue_window_move(arguments.modifiers);
            arguments.handled = true;
            return;
        }
        if (arguments.action == PointerAction::up && arguments.button == PointerButton::primary) {
            end_window_move(false);
            arguments.handled = true;
            return;
        }
    }
    if ((drag_.phase == DockDragPhase::armed || drag_.phase == DockDragPhase::dragging) && !drag_.guest) {
        const Control::Ptr keep = shared_from_this();
        if (arguments.action == PointerAction::move) {
            update_drag_pointer(local, arguments.modifiers);
            arguments.handled = true;
            return;
        }
        if (arguments.action == PointerAction::up && arguments.button == PointerButton::primary) {
            if (drag_.phase == DockDragPhase::armed) {
                reset_drag();
            } else {
                update_drag_pointer(local, arguments.modifiers);
                // The drop's target may be this site's or another window's;
                // end_drag decides.
                end_drag(DockDragEnd::dropped);
            }
            arguments.handled = true;
            return;
        }
    }
    if (drag_.phase == DockDragPhase::settling) {
        arguments.handled = true;
        return;
    }
    if (arguments.action == PointerAction::move) {
        if (seam_drag() != nullptr) {
            continue_seam_drag(local);
            arguments.handled = true;
            return;
        }
        set_hot(hit_at(local));
        return;
    }
    if (arguments.button != PointerButton::primary || workspace_ == nullptr) {
        return;
    }
    if (arguments.action == PointerAction::up) {
        if (seam_drag() != nullptr) {
            resize_drag_ = std::monostate{};
            invalidate(Dirty::paint);
            arguments.handled = true;
            return;
        }
        const Hit released = hit_at(local);
        const Hit pressed = pressed_;
        pressed_ = {};
        invalidate(Dirty::paint);
        if (pressed.zone == Zone::none) {
            return;
        }
        arguments.handled = true;
        if (pressed != released) {
            return;
        }
        press_caption_button(pressed.index, pressed.zone);
        return;
    }
    if (arguments.action != PointerAction::down) {
        return;
    }
    const Hit hit = hit_at(local);
    if (hit.zone == Zone::none) {
        return;
    }
    const Control::Ptr keep = shared_from_this();
    arguments.handled = true;
    if (hit.zone == Zone::seam) {
        begin_seam_drag(hit.index, local);
        return;
    }
    const stxlib::Optional<DockPanelId> panel = selected_panel(stacks_[hit.index]);
    if (panel.absent()) {
        return;
    }
    if (hit.zone == Zone::caption) {
        // A double-click on a floating caption docks the stack back (phase
        // D4).
        if (arguments.clicks >= 2U && floating() && hit.index < stacks_.size()) {
            static_cast<void>((*workspace_).dock_back(DockSubject::of_stack(stacks_[hit.index].stack)));
            return;
        }
        static_cast<void>((*workspace_).activate_panel((*panel.value()), DockActivationCause::pointer));
        // The press may become a drag of the whole stack (D7-1).
        if (is_alive() && hit.index < stacks_.size()) {
            arm_caption_drag(hit.index, local, arguments.pointer_id);
        }
        return;
    }
    if (hit.zone == Zone::menu) {
        if (menu_open_on(hit.index)) {
            close_position_menu();
            return;
        }
        static_cast<void>((*workspace_).activate_panel((*panel.value()), DockActivationCause::pointer));
        static_cast<void>(show_position_menu((*panel.value()), MenuOpenMode::pointer));
        return;
    }
    // An unavailable button takes no press.
    if (button_states(hit.index, hit.zone).contains(AnatomyState::disabled)) {
        return;
    }
    pressed_ = hit;
    invalidate(Dirty::paint);
}

void DockSite::on_focus_changed(bool focused) {
    focused_ = focused;
    invalidate(Dirty::paint | Dirty::semantics);
}

// A caption's close hides a tool panel (its placeholder stays), or closes
// one that may not be hidden; its pin auto-hides a docked stack or docks an
// auto-hidden one back.
void DockSite::press_caption_button(std::size_t index, Zone zone) {
    if (index >= stacks_.size() || workspace_ == nullptr) {
        return;
    }
    const StackSlot& slot = stacks_[index];
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    if (panel.absent()) {
        return;
    }
    if (zone == Zone::close) {
        const DockPositionCommand command = position_command_enabled((*panel.value()), DockPositionCommand::hide)
                                                ? DockPositionCommand::hide
                                                : DockPositionCommand::close;
        static_cast<void>(run_position_command((*panel.value()), command));
        return;
    }
    if (zone != Zone::pin) {
        return;
    }
    const DockPositionCommand command = slot.auto_hidden ? DockPositionCommand::dock : DockPositionCommand::auto_hide;
    static_cast<void>(run_position_command((*panel.value()), command));
}

// While the site itself has focus, the keyboard is on a seam: Tab and
// Shift+Tab step between seams (leaving the site past either end), the
// arrows along the split's axis move the seam.
bool DockSite::handle_seam_key(KeyEvent& event) {
    if (!focused_ || seams_.empty() || event.action != KeyAction::down) {
        return false;
    }
    if (keyboard_seam_ >= seams_.size()) {
        keyboard_seam_ = 0U;
    }
    const bool plain = event.modifiers == Modifier::none;
    if (event.physical_key == PhysicalKey::tab && (plain || event.modifiers == Modifier::shift)) {
        if (plain && keyboard_seam_ + 1U < seams_.size()) {
            ++keyboard_seam_;
        } else if (!plain && keyboard_seam_ > 0U) {
            --keyboard_seam_;
        } else {
            return false;
        }
        invalidate(Dirty::paint | Dirty::semantics);
        event.handled = true;
        return true;
    }
    if (!plain) {
        return false;
    }
    const bool horizontal = seams_[keyboard_seam_].axis == DockAxis::horizontal;
    double delta = 0.0;
    if (horizontal && event.physical_key == PhysicalKey::left) {
        delta = -keyboard_increment.read();
    }
    if (horizontal && event.physical_key == PhysicalKey::right) {
        delta = keyboard_increment.read();
    }
    if (!horizontal && event.physical_key == PhysicalKey::up) {
        delta = -keyboard_increment.read();
    }
    if (!horizontal && event.physical_key == PhysicalKey::down) {
        delta = keyboard_increment.read();
    }
    if (delta == 0.0) {
        return false;
    }
    static_cast<void>(move_seam(keyboard_seam_, delta));
    event.handled = true;
    return true;
}

namespace {

// The modifier whose release commits the navigator a key command opened: the
// first of Ctrl, Alt and Meta the chord holds (Ctrl after Ctrl+Tab, Alt after
// Alt+F7), or none for a chord rebound to hold none of them.
[[nodiscard]] Modifier navigator_release(Modifier held) noexcept {
    if (has_modifier(held, Modifier::control)) {
        return Modifier::control;
    }
    if (has_modifier(held, Modifier::alt)) {
        return Modifier::alt;
    }
    if (has_modifier(held, Modifier::meta)) {
        return Modifier::meta;
    }
    return Modifier::none;
}

} // namespace

// The docking keys (owner decision DK-30), wherever focus is in the site.
// They are the window's named keyboard commands (G6-1: an application may
// rebind them): cycle_forward and cycle_backward (Ctrl+Tab) open the
// documents' navigator, next_tool_panel and previous_tool_panel (Alt+F7) the
// tools', next_document and previous_document (Ctrl+F6) step the documents,
// maximize_document_area (Ctrl+Shift+F12), return_to_document (Escape in a
// tool stack), hide_tool_panel (Shift+Escape in a tool stack), and
// position_menu (Alt+Hyphen) or context_menu (Shift+F10, the context-menu
// key) open the focused panel's position menu.
bool DockSite::handle_docking_key(KeyEvent& event) {
    if (event.handled || event.action != KeyAction::down || workspace_ == nullptr) {
        return false;
    }
    const KeyMap& keys = effective_key_map();
    const Modifier release = navigator_release(event.modifiers);
    bool handled = false;
    if (keys.matches(KeyCommand::cycle_forward, event)) {
        handled = open_navigator(DockNavigatorList::documents, 1, release);
    } else if (keys.matches(KeyCommand::cycle_backward, event)) {
        handled = open_navigator(DockNavigatorList::documents, -1, release);
    } else if (keys.matches(KeyCommand::next_tool_panel, event)) {
        handled = open_navigator(DockNavigatorList::tools, 1, release);
    } else if (keys.matches(KeyCommand::previous_tool_panel, event)) {
        handled = open_navigator(DockNavigatorList::tools, -1, release);
    } else if (keys.matches(KeyCommand::next_document, event)) {
        handled = step_document(1, release);
    } else if (keys.matches(KeyCommand::previous_document, event)) {
        handled = step_document(-1, release);
    } else if (keys.matches(KeyCommand::maximize_document_area, event) && !floating()) {
        set_document_area_maximized(!maximized_);
        handled = true;
    } else if (keys.matches(KeyCommand::return_to_document, event)) {
        const stxlib::Optional<DockPanelId>& document = (*workspace_).active_document();
        if (focus_in_tool_stack() && document.present()) {
            handled = (*workspace_).activate_panel((*document.value()), DockActivationCause::keyboard);
        }
    } else if (keys.matches(KeyCommand::hide_tool_panel, event)) {
        const stxlib::Optional<DockPanelId> panel = focused_panel();
        if (focus_in_tool_stack() && panel.present()) {
            handled = run_position_command((*panel.value()), DockPositionCommand::hide);
        }
    } else if (keys.matches(KeyCommand::move_panel, event)) {
        stxlib::Optional<DockPanelId> panel = focused_panel();
        if (panel.absent()) {
            panel = (*workspace_).active_panel();
        }
        if (panel.present()) {
            handled = begin_keyboard_move((*panel.value()));
        }
    } else if (keys.matches(KeyCommand::position_menu, event)) {
        stxlib::Optional<DockPanelId> panel = focused_panel();
        if (panel.absent()) {
            panel = (*workspace_).active_panel();
        }
        if (panel.present()) {
            handled = show_position_menu((*panel.value()), MenuOpenMode::keyboard);
        }
    } else if (keys.matches(KeyCommand::close_document, event) && document_frames_shown()) {
        // Ctrl+F4 closes the active frame as its close button does (a
        // document stack's strip takes it in the tabs presentation).
        const stxlib::Optional<DockPanelId> document = (*workspace_).area_active_document();
        if (document.present() && frame_for(*document.value()) != nullptr) {
            const DockPanelId closing = *document.value();
            handled = run_frame_button(closing, FramePart::close);
        }
    }
    if (handled) {
        event.handled = true;
    }
    return handled;
}

// A drag takes its keys (Escape, Ctrl, and the keyboard move mode's)
// before the focused control sees them.
void DockSite::on_key_preview(KeyEvent& event) {
    end_document_steps(event);
    static_cast<void>(handle_drag_key(event));
}

// A keyboard context request (the host's own: Windows' Shift+F10 and Menu
// key, the Linux desktop's, macOS's show-menu action) that nothing inside
// took opens the focused or active panel's position menu (G2-1).
void DockSite::on_context_menu_requested(ContextMenuRequest& request) {
    if (request.origin != ContextRequestOrigin::keyboard || workspace_ == nullptr) {
        return;
    }
    stxlib::Optional<DockPanelId> panel = focused_panel();
    if (panel.absent()) {
        panel = (*workspace_).active_panel();
    }
    if (panel.present() && show_position_menu((*panel.value()), MenuOpenMode::keyboard)) {
        request.handled = true;
    }
}

void DockSite::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    handle_key(arguments, KeyAction::down);
}

void DockSite::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    handle_key(arguments, KeyAction::up);
}

// A key no subscriber handled: the seam's keys, the docking keys, then the
// main window's (a floating site passes keys on).
void DockSite::handle_key(KeyEventArgs& arguments, KeyAction action) {
    if (arguments.handled || arguments.released_by_deactivation) {
        return;
    }
    KeyEvent event = key_event_of(arguments, action);
    if (!handle_seam_key(event)) {
        static_cast<void>(handle_docking_key(event));
        pass_key_to_main_window(event);
    }
    arguments.handled = event.handled;
}

void DockSite::on_key_bubble(KeyEvent& event) {
    static_cast<void>(handle_docking_key(event));
    pass_key_to_main_window(event);
}

// A floating site is its window's root, so a key reaching it here was taken
// by nothing on the route: this window's accelerators are tried, then the
// main window's (owner decision DK-29, F2-1), so its shortcuts work from a
// floating window.
void DockSite::pass_key_to_main_window(KeyEvent& event) {
    if (event.handled || event.action != KeyAction::down || !floating() || workspace_ == nullptr) {
        return;
    }
    Window* const own = attached_window();
    const DockSite* const main_site = (*workspace_).site();
    Window* const main = main_site == nullptr ? nullptr : (*main_site).attached_window();
    if (own == nullptr || main == nullptr || main == own) {
        return;
    }
    const Control::Ptr keep = shared_from_this();
    if ((*own).offer_accelerators(event) || (*main).offer_accelerators(event)) {
        event.handled = true;
    }
}

// The shown documents in most-recently-used order (owner decision DK-46):
// the workspace's document history first (the active document leads it),
// then the documents never active, in tab order.
void DockSite::collect_document_steps(std::vector<DockPanelId>& out) const {
    out.clear();
    std::size_t document_count = frames_.size();
    for (const StackSlot& slot : stacks_) {
        if (slot.kind != DockNodeKind::document_stack || slot.collapsed) {
            continue;
        }
        const DockNode* const node = (*workspace_).layout().find_node(slot.stack);
        if (node == nullptr) {
            continue;
        }
        if ((*node).panels.size() > std::numeric_limits<std::size_t>::max() - document_count) {
            throw std::bad_array_new_length();
        }
        document_count += (*node).panels.size();
    }
    stx::Vector<DockPanelId> documents(document_count);
    stx::Vector<DockPanelId>::Write::Iterator document = documents.mutable_view().begin();
    for (const StackSlot& slot : stacks_) {
        if (slot.kind != DockNodeKind::document_stack || slot.collapsed) {
            continue;
        }
        const DockNode* const node = (*workspace_).layout().find_node(slot.stack);
        if (node == nullptr) {
            continue;
        }
        for (const DockPanelId& panel : (*node).panels) {
            *document = panel;
            ++document;
        }
    }
    for (const FrameSlot& slot : frames_) {
        *document = slot.panel;
        ++document;
    }
    const stx::Vector<DockPanelId>::Read document_view = documents.view();
    for (const DockPanelId& panel : (*workspace_).document_history()) {
        if (std::find(document_view.begin(), document_view.end(), panel) == document_view.end()) {
            continue;
        }
        out.push_back(panel);
    }
    for (const DockPanelId& panel : document_view) {
        if (std::find(out.begin(), out.end(), panel) == out.end()) {
            out.push_back(panel);
        }
    }
}

// One step along the order from the active document, wrapping: +1 is the
// document used before it, -1 the one used longest ago.
bool DockSite::activate_relative_document(std::int32_t direction) {
    if (workspace_ == nullptr) {
        return false;
    }
    collect_document_steps(document_steps_);
    document_stepping_ = false;
    if (document_steps_.empty()) {
        return false;
    }
    const std::size_t count = document_steps_.size();
    std::size_t next = direction >= 0 ? 0U : count - 1U;
    const stxlib::Optional<DockPanelId>& active = (*workspace_).active_document();
    if (active.present() && document_steps_.front() == (*active.value())) {
        next = direction >= 0 ? 1U % count : count - 1U;
    }
    const DockPanelId chosen = document_steps_[next];
    const bool activated = (*workspace_).activate_panel(chosen, DockActivationCause::keyboard);
    return activated;
}

// The keys' steps (Ctrl+F6, Ctrl+Shift+F6): the first press takes the order
// as it stands and each further press, with the chord's modifier still held,
// steps on along that same order, as the navigator's rows do; releasing the
// modifier, any other key or a press ends the run, and the document reached
// is then the most recent.
bool DockSite::step_document(std::int32_t direction, Modifier release) {
    if (workspace_ == nullptr) {
        return false;
    }
    if (!document_stepping_) {
        collect_document_steps(document_steps_);
        if (document_steps_.empty()) {
            return false;
        }
        document_step_ = 0U;
        const stxlib::Optional<DockPanelId>& active = (*workspace_).active_document();
        const bool leads = active.present() && document_steps_.front() == (*active.value());
        if (!leads) {
            document_step_ = direction >= 0 ? document_steps_.size() - 1U : 0U;
        }
        document_stepping_ = true;
        document_step_release_ = release;
    }
    const std::size_t count = document_steps_.size();
    document_step_ = direction >= 0 ? (document_step_ + 1U) % count : (document_step_ + count - 1U) % count;
    const DockPanelId chosen = document_steps_[document_step_];
    const bool activated = (*workspace_).activate_panel(chosen, DockActivationCause::keyboard);
    return activated;
}

// Ends a run of document steps when its modifier is let go, or on any other
// key.
void DockSite::end_document_steps(const KeyEvent& event) noexcept {
    if (!document_stepping_) {
        return;
    }
    if (event.action == KeyAction::up) {
        const bool held = document_step_release_ != Modifier::none &&
                          has_modifier(event.modifiers, document_step_release_);
        if (!held) {
            document_stepping_ = false;
        }
        return;
    }
    if (workspace_ == nullptr) {
        document_stepping_ = false;
        return;
    }
    const KeyMap& keys = effective_key_map();
    const bool stepping = keys.matches(KeyCommand::next_document, event) ||
                          keys.matches(KeyCommand::previous_document, event);
    if (!stepping) {
        document_stepping_ = false;
    }
}

// -- the position menu ---------------------------------------------------------

bool DockSite::position_command_enabled(const DockPanelId& panel, DockPositionCommand command) const {
    if (workspace_ == nullptr) {
        return false;
    }
    const DockLayout& layout = (*workspace_).layout();
    const DockPanelDescriptor* const descriptor = layout.find_descriptor(panel);
    const DockPanelLocation location = layout.locate(panel);
    if (descriptor == nullptr) {
        return false;
    }
    const bool auto_hidden = location.placement == DockPlacementKind::auto_hidden;
    const bool floating_panel = location.placement == DockPlacementKind::floating;
    if (location.placement != DockPlacementKind::docked && !auto_hidden && !floating_panel) {
        return false;
    }
    const DockNode* const stack = layout.find_node(location.stack);
    const bool in_documents = stack != nullptr && (*stack).kind == DockNodeKind::document_stack;
    const bool tool = (*descriptor).kind == DockPanelKind::tool;
    switch (command) {
    case DockPositionCommand::float_panel: {
        // While the workspace has windows and the panel may float (phase D4).
        const bool floats = !floating_panel && (*workspace_).can_float(DockSubject::of_panel(panel));
        return floats;
    }
    case DockPositionCommand::auto_hide: {
        // A root-level tool stack (DK decision 28) that the layout lets go to
        // auto-hide.
        const stxlib::Optional<DockNodeId> owner = layout.pin_owner(panel);
        if (auto_hidden || !tool || owner.absent() || !(*owner.value() == location.stack)) {
            return false;
        }
        DockTransaction transaction{};
        transaction.origin = DockEditOrigin::user;
        transaction.edits.push_back(DockEdit::auto_hide(DockSubject::of_stack(location.stack), DockSide::left));
        const bool admitted = static_cast<bool>(layout.check(transaction));
        return admitted;
    }
    case DockPositionCommand::dock: {
        if (auto_hidden) {
            DockTransaction transaction{};
            transaction.origin = DockEditOrigin::user;
            transaction.edits.push_back(DockEdit::unpin(location.stack));
            const bool admitted = static_cast<bool>(layout.check(transaction));
            return admitted;
        }
        if (floating_panel) {
            const bool returns = (*workspace_).dock_back_edit(DockSubject::of_panel(panel)).present();
            return returns;
        }
        const bool docks = tool && in_documents && (*descriptor).allowed.docked;
        return docks;
    }
    case DockPositionCommand::dock_as_document: {
        const bool documents = tool && !in_documents && !auto_hidden && (*descriptor).dock_as_document &&
                               (*descriptor).allowed.document_area;
        return documents;
    }
    case DockPositionCommand::hide: {
        const bool hides = tool && (*descriptor).allowed.hidden;
        return hides;
    }
    case DockPositionCommand::close:
        return (*descriptor).allowed.closed;
    case DockPositionCommand::move: {
        const bool idle = drag_.phase == DockDragPhase::idle;
        return idle;
    }
    case DockPositionCommand::close_all_documents:
    case DockPositionCommand::close_other_documents: {
        // From a document's menu, while some document (for Close Other
        // Documents, one other than this) may close.
        if (tool || (*workspace_).close_pending()) {
            return false;
        }
        const std::vector<DockPanelId> documents = (*workspace_).closable_documents();
        std::size_t others = 0U;
        for (const DockPanelId& document : documents) {
            if (!(document == panel)) {
                ++others;
            }
        }
        const bool all = command == DockPositionCommand::close_all_documents;
        const bool available = all ? !documents.empty() : others != 0U;
        return available;
    }
    }
    // A command outside the enumeration is never available.
    return false;
}

bool DockSite::run_position_command(const DockPanelId& panel, DockPositionCommand command) {
    if (!position_command_enabled(panel, command)) {
        return false;
    }
    const DockPanelDescriptor& descriptor = *(*workspace_).layout().find_descriptor(panel);
    const DockPanelLocation location = (*workspace_).layout().locate(panel);
    DockTransactionResult result{};
    if (command == DockPositionCommand::move) {
        const bool started = begin_keyboard_move(panel);
        return started;
    }
    if (command == DockPositionCommand::close_all_documents || command == DockPositionCommand::close_other_documents) {
        // The documents are asked about first (phase D6); a prompt that
        // waits for its answer counts as run.
        const DockCloseOutcome outcome = command == DockPositionCommand::close_all_documents
                                             ? (*workspace_).close_all_documents()
                                             : (*workspace_).close_other_documents(panel);
        const bool ran = outcome == DockCloseOutcome::closed || outcome == DockCloseOutcome::pending;
        return ran;
    }
    if (command == DockPositionCommand::float_panel) {
        // Where it floated last, else where it stands now (phase D4).
        Rect frame{100.0, 100.0, 320.0, 240.0};
        bool remembered = false;
        for (const DockPanelRecord& record : (*workspace_).layout().state().panels) {
            if (!(record.id == panel) || record.floating.absent()) {
                continue;
            }
            frame = ((*record.floating.value())).frame;
            remembered = true;
        }
        const StackSlot* const slot = slot_for(location.stack);
        if (!remembered && slot != nullptr && !(*slot).bounds.empty()) {
            const stxlib::Optional<Point> corner = to_desktop(Point{(*slot).bounds.x, (*slot).bounds.y});
            if (corner.present()) {
                frame = {((*corner.value())).x, ((*corner.value())).y, (*slot).bounds.width, (*slot).bounds.height};
            }
        }
        if (flyout_panel().present() && flyout_stack_id() == location.stack) {
            close_flyout(DockFlyoutCause::pointer);
        }
        result = (*workspace_).float_subject(DockSubject::of_panel(panel), frame);
        if (result) {
            static_cast<void>((*workspace_).activate_panel(panel, DockActivationCause::keyboard));
        }
        const bool applied = result.applied;
        return applied;
    }
    if (command == DockPositionCommand::dock && location.placement == DockPlacementKind::floating) {
        result = (*workspace_).dock_back(DockSubject::of_panel(panel));
        const bool applied = result.applied;
        return applied;
    }
    if (command == DockPositionCommand::auto_hide) {
        // The whole stack goes to the window edge nearest it, keeping its
        // extent across that edge (DK decision 27, E4-1). Only the site
        // realizing the stack knows where it stands; any other refuses.
        const StackSlot* const slot = slot_for(location.stack);
        if (slot == nullptr) {
            return false;
        }
        const Rect bounds = (*slot).bounds;
        const DockSide edge = (*slot).side_tabbed ? (*slot).edge : nearest_edge(bounds, tree_area_);
        const bool across = edge == DockSide::left || edge == DockSide::right;
        double extent = across ? bounds.width : bounds.height;
        if (!(extent > 0.0) || (*slot).side_tabbed) {
            extent = flyout_default_extent(*slot);
        }
        if (flyout_panel().present() && flyout_stack_id() == location.stack) {
            close_flyout(DockFlyoutCause::pointer);
        }
        DockTransaction transaction{};
        transaction.origin = DockEditOrigin::user;
        transaction.edits.push_back(DockEdit::auto_hide(DockSubject::of_stack(location.stack), edge, extent));
        result = (*workspace_).apply(transaction);
        const bool applied = result.applied;
        return applied;
    }
    if (command == DockPositionCommand::dock && location.placement == DockPlacementKind::auto_hidden) {
        // Back to where the stack stood; the panel stays active there.
        if (flyout_panel().present() && flyout_stack_id() == location.stack) {
            close_flyout(DockFlyoutCause::pointer);
        }
        DockTransaction transaction{};
        transaction.origin = DockEditOrigin::user;
        transaction.edits.push_back(DockEdit::unpin(location.stack));
        result = (*workspace_).apply(transaction);
        if (result) {
            static_cast<void>((*workspace_).activate_panel(panel, DockActivationCause::keyboard));
        }
        const bool applied = result.applied;
        return applied;
    }
    if (command == DockPositionCommand::hide) {
        result = (*workspace_).hide_panel(panel, DockEditOrigin::user);
    } else if (command == DockPositionCommand::close) {
        // A document is asked about first (DockWorkspace::request_close,
        // phase D6); a prompt that waits for its answer counts as run.
        const DockCloseOutcome outcome = (*workspace_).request_close(panel);
        const bool ran = outcome == DockCloseOutcome::closed || outcome == DockCloseOutcome::pending;
        return ran;
    } else {
        DockTransaction transaction{};
        transaction.origin = DockEditOrigin::user;
        const DockSubject subject = DockSubject::of_panel(panel);
        if (command == DockPositionCommand::dock) {
            const DockDefaultPlacement& placement = descriptor.default_placement;
            transaction.edits.push_back(DockEdit::dock_at_edge(subject, placement.side, placement.ratio));
        } else {
            transaction.edits.push_back(DockEdit::dock_into(subject, (*workspace_).layout().document_area()));
        }
        result = (*workspace_).apply(transaction);
        // The panel moved: it stays the active panel in its new place.
        if (result) {
            static_cast<void>((*workspace_).activate_panel(panel, DockActivationCause::keyboard));
        }
    }
    const bool applied = result.applied;
    return applied;
}

bool DockSite::show_position_menu(const DockPanelId& panel, MenuOpenMode mode) {
    require_mutable();
    if (mode != MenuOpenMode::keyboard && mode != MenuOpenMode::pointer) {
        throw std::invalid_argument("DockSite menu opening mode is invalid");
    }
    // A locked layout offers no position menu (every item would move the
    // panel and be refused).
    if (workspace_ == nullptr || attached_window() == nullptr || (*workspace_).layout().user_docking_locked()) {
        return false;
    }
    const DockPanelLocation location = (*workspace_).layout().locate(panel);
    if (location.placement != DockPlacementKind::docked && location.placement != DockPlacementKind::auto_hidden &&
        location.placement != DockPlacementKind::floating) {
        return false;
    }
    std::size_t index = stacks_.size();
    for (std::size_t candidate = 0; candidate < stacks_.size(); ++candidate) {
        if (stacks_[candidate].stack == location.stack) {
            index = candidate;
        }
    }
    // A stack in the tree, or the stack whose flyout shows this panel.
    if (index == stacks_.size()) {
        return false;
    }
    const bool from_flyout = stacks_[index].in_flyout && flyout_panel().present() && flyout_panel().take() == panel;
    if (stacks_[index].collapsed && !from_flyout) {
        return false;
    }
    const StackSlot& slot = stacks_[index];
    const bool tool_panel = (*(*workspace_).layout().find_descriptor(panel)).kind == DockPanelKind::tool;
    for (std::size_t command = 0; command < menu_commands_.size(); ++command) {
        const bool enabled = position_command_enabled(panel, static_cast<DockPositionCommand>(command));
        (*menu_commands_[command]).set_enabled(enabled);
    }
    // Dock is checked while the panel stands in a docked tool stack, Auto
    // Hide while it is auto-hidden.
    (*menu_commands_[command_index(DockPositionCommand::dock)])
        .set_checked(slot.kind == DockNodeKind::tool_stack && !slot.auto_hidden && !floating());
    (*menu_commands_[command_index(DockPositionCommand::auto_hide)]).set_checked(slot.auto_hidden);
    const std::string prefix(stable_id().value());
    std::vector<MenuItemSpec> items{};
    static constexpr stx::Array<PositionLabel, 4> placing{
        position_label<DockPositionCommand::float_panel>(),
        position_label<DockPositionCommand::dock>(),
        position_label<DockPositionCommand::dock_as_document>(),
        position_label<DockPositionCommand::auto_hide>(),
    };
    for (const PositionLabel& label : placing.view()) {
        const DockPositionCommand command = label.command;
        if (!tool_panel && command != DockPositionCommand::float_panel) {
            continue;
        }
        const std::size_t at = command_index(command);
        const bool checkable = command == DockPositionCommand::dock || command == DockPositionCommand::auto_hide;
        const MenuItemKind kind = checkable ? MenuItemKind::check : MenuItemKind::command;
        items.emplace_back(prefix + ".position." + std::string(label.name), kind, menu_commands_[at],
                           std::string(label.text));
    }
    items.emplace_back(prefix + ".position.separator", MenuItemKind::separator);
    if (tool_panel) {
        const std::size_t hide = command_index(DockPositionCommand::hide);
        items.emplace_back(prefix + ".position.hide", MenuItemKind::command, menu_commands_[hide],
                           std::string(position_label<DockPositionCommand::hide>().text));
    }
    const std::size_t close = command_index(DockPositionCommand::close);
    items.emplace_back(prefix + ".position.close", MenuItemKind::command, menu_commands_[close],
                       std::string(position_label<DockPositionCommand::close>().text));
    if (!tool_panel) {
        static constexpr stx::Array<PositionLabel, 2> closing{
            position_label<DockPositionCommand::close_all_documents>(),
            position_label<DockPositionCommand::close_other_documents>(),
        };
        for (const PositionLabel& label : closing.view()) {
            const DockPositionCommand command = label.command;
            const std::size_t at = command_index(command);
            items.emplace_back(prefix + ".position." + std::string(label.name), MenuItemKind::command,
                               menu_commands_[at], std::string(label.text));
        }
    }
    const std::size_t move = command_index(DockPositionCommand::move);
    items.emplace_back(prefix + ".position.move", MenuItemKind::command, menu_commands_[move],
                       std::string(position_label<DockPositionCommand::move>().text));
    (*menu_).set_items(std::move(items));
    const ScaleFrame local_frame = window_frame();
    Point anchor = frame_to_outer(local_frame, Point{slot.bounds.x, slot.bounds.y});
    PositionMenuTarget target{};
    target.panel = panel;
    target.stack = slot.stack;
    // From the flyout, focus in the menu does not count as leaving it.
    target.from_flyout = from_flyout;
    if (slot.kind == DockNodeKind::tool_stack) {
        const CaptionGeometry placed =
            caption_geometry(slot.caption, menu_shown(slot), pin_shown(slot), close_shown(slot));
        anchor = frame_to_outer(local_frame, Point{placed.menu.x, placed.menu.y + placed.menu.height});
    } else {
        anchor.y += strip_extent(*this);
    }
    // A menu already shown closes first (ContextMenu::show would close it
    // and report the close against this target).
    close_position_menu();
    menu_presentation_ = OverlayPresentation<PositionMenuTarget>::opening(std::move(target));
    (*menu_).show(shared_from_this(), anchor, mode);
    // The menu stayed closed (nothing to show, or a focus handler closed
    // it): the target goes.
    if (menu_presentation_.is_opening()) {
        menu_presentation_.finish_closing();
    }
    invalidate(Dirty::paint | Dirty::semantics);
    return true;
}

void DockSite::close_position_menu() noexcept {
    if (menu_) {
        (*menu_).close();
    }
}

bool DockSite::position_menu_open() const noexcept {
    const bool open = menu_ && (*menu_).is_open();
    return open;
}

void DockSite::on_menu_open_changed(bool open) {
    if (open) {
        static_cast<void>(menu_presentation_.settle_open());
    } else {
        menu_presentation_.finish_closing();
    }
    // Disposing closes the menu with this control no longer alive: the
    // state above is reset, nothing is repainted or raised.
    if (!is_alive()) {
        return;
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

bool DockSite::menu_open_on(const std::size_t index) const noexcept {
    const PositionMenuTarget* const target = menu_presentation_.open_state();
    return target != nullptr && index < stacks_.size() && (*target).stack == stacks_[index].stack;
}

bool DockSite::menu_from_flyout() const noexcept {
    const PositionMenuTarget* const target = menu_presentation_.shown_state();
    return target != nullptr && (*target).from_flyout;
}

void DockSite::on_menu_item_invoked(const MenuItemInvocation& invocation) {
    const std::string prefix = std::string(stable_id().value()) + ".position.";
    for (const PositionLabel& label : position_labels.view()) {
        if (invocation.item_id != prefix + std::string(label.name)) {
            continue;
        }
        const PositionMenuTarget* const target = menu_presentation_.shown_state();
        if (target == nullptr) {
            return;
        }
        const DockPanelId panel = (*target).panel;
        static_cast<void>(run_position_command(panel, label.command));
        return;
    }
}

// -- the navigator -------------------------------------------------------------

std::shared_ptr<DockNavigator> DockSite::navigator() const noexcept {
    const NavigatorOpening* const shown = navigator_presentation_.open_state();
    if (shown == nullptr) {
        return {};
    }
    return (*shown).navigator;
}

bool DockSite::open_navigator(DockNavigatorList list, std::int32_t direction, Modifier release) {
    require_mutable();
    Window* const host = attached_window();
    if (host == nullptr || workspace_ == nullptr) {
        return false;
    }
    // Opening, open or closing: the one navigator there is serves.
    if (!navigator_presentation_.is_closed()) {
        return navigator_presentation_.is_shown();
    }
    close_position_menu();
    // Each list: the panels in most-recently-active order, then the others
    // shown in tree order; panels in collapsed stacks are left out.
    std::vector<DockNavigatorEntry> tools{};
    std::vector<DockNavigatorEntry> documents{};
    std::vector<DockPanelId> shown{};
    for (const StackSlot& slot : stacks_) {
        if (slot.collapsed) {
            continue;
        }
        const DockNode* const node = (*workspace_).layout().find_node(slot.stack);
        if (node != nullptr) {
            shown.insert(shown.end(), (*node).panels.begin(), (*node).panels.end());
        }
    }
    for (const FrameSlot& slot : frames_) {
        shown.push_back(slot.panel);
    }
    struct History final {
        std::span<const DockPanelId> panels;
        std::vector<DockNavigatorEntry>& entries;
        DockPanelKind kind;
    };
    const stx::Array<History, 2> histories{{
        {(*workspace_).tool_history(), tools, DockPanelKind::tool},
        {(*workspace_).document_history(), documents, DockPanelKind::document},
    }};
    for (const History& history : histories.view()) {
        std::vector<DockNavigatorEntry>& entries = history.entries;
        const DockPanelKind wanted = history.kind;
        for (const DockPanelId& panel : history.panels) {
            if (std::find(shown.begin(), shown.end(), panel) == shown.end()) {
                continue;
            }
            entries.push_back(DockNavigatorEntry{panel, (*workspace_).panel_title(panel)});
        }
        for (const DockPanelId& panel : shown) {
            const DockPanelDescriptor* const descriptor = (*workspace_).layout().find_descriptor(panel);
            if (descriptor == nullptr || (*descriptor).kind != wanted) {
                continue;
            }
            bool listed = false;
            for (const DockNavigatorEntry& entry : entries) {
                if (entry.panel == panel) {
                    listed = true;
                }
            }
            if (!listed) {
                entries.push_back(DockNavigatorEntry{panel, (*workspace_).panel_title(panel)});
            }
        }
    }
    if (tools.empty() && documents.empty()) {
        return false;
    }
    const std::string identity = std::string(stable_id().value()) + ".navigator";
    NavigatorOpening opening{};
    opening.navigator = make_control<DockNavigator>(StableId(identity));
    DockNavigator& navigator = *opening.navigator;
    navigator.set_entries(std::move(tools), std::move(documents), list);
    // The row after the active one (the second most recent), or the last.
    const DockNavigatorList shown_list = navigator.current_list();
    const std::size_t count = navigator.entries(shown_list).size();
    const std::size_t row = direction >= 0 ? std::min<std::size_t>(1U, count - 1U) : count - 1U;
    static_cast<void>(navigator.select(shown_list, row));
    navigator.release_modifier = release;
    // Held: the site's own navigator, library-made; its measure runs no
    // application code.
    const Size wanted =
        detail::call_out_held_to(&Control::measure, navigator, Size{absolute_bounds().width, absolute_bounds().height});
    const Rect absolute = absolute_bounds();
    const Rect placed = centred(absolute, wanted.width, wanted.height);
    navigator.set_requested_bounds(placed);
    opening.chosen = navigator.chosen().subscribe(
        *this, Delegate<const DockNavigatorChoice&>::bind<DockSite, &DockSite::on_navigator_chosen>(*this));
    opening.cancelled =
        navigator.cancelled().subscribe(*this, Delegate<>::bind<DockSite, &DockSite::on_navigator_cancelled>(*this));
    opening.lease.overlay = (*host).open_overlay(shared_from_this(), opening.navigator, OverlayOptions{.transient = true});
    if (Event<>* const closed = opening.lease.overlay.closed_event()) {
        opening.lease.overlay_closed =
            (*closed).subscribe(*this, Delegate<>::bind<DockSite, &DockSite::on_navigator_revoked>(*this));
    }
    if (const Control::Ptr root = (*host).root()) {
        opening.window_pointer = (*root).pointer_preview_observed().subscribe(
            *this, Delegate<const PointerEvent&>::bind<DockSite, &DockSite::on_window_pointer>(*this));
    }
    const std::shared_ptr<DockNavigator> navigator_control = opening.navigator;
    navigator_presentation_ = OverlayPresentation<NavigatorOpening>::opening(std::move(opening));
    FocusScopeOptions options{};
    options.contain_focus = true;
    // Beginning the scope runs focus handlers; one may close the navigator,
    // and then the scope begun here is ended here.
    // A refused scope (state hunt, scanner list A: a containing scope, the
    // nesting limit) closes the navigator again before the refusal leaves.
    FocusScopeId scope{};
    try {
        scope = (*host).begin_focus_scope(navigator_control, navigator_control, options);
    } catch (...) {
        close_navigator();
        throw;
    }
    if (!navigator_presentation_.settle_open()) {
        if (scope && attached_window() != nullptr) {
            static_cast<void>((*attached_window()).end_focus_scope(scope));
        }
        return false;
    }
    (*navigator_presentation_.open_state()).lease.scope = scope;
    static_cast<void>((*host).request_focus(navigator_control));
    return true;
}

// Closing order: focus returns (the scope restores it), the window drops the
// overlay, then the site forgets it. A close or open asked meanwhile is
// refused.
void DockSite::close_navigator() noexcept {
    if (!navigator_presentation_.begin_closing()) {
        return;
    }
    NavigatorOpening& closing = *navigator_presentation_.closing_state();
    Window* const host = attached_window();
    if (host != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*host).end_focus_scope(closing.lease.scope));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    closing.window_pointer.disconnect();
    closing.lease.overlay_closed.disconnect();
    closing.chosen.disconnect();
    closing.cancelled.disconnect();
    closing.lease.overlay.disconnect();
    navigator_presentation_.finish_closing();
}

bool DockSite::agrees_with_itself() const noexcept {
    // The navigator held has its control, and while open its overlay is in
    // the window.
    const NavigatorOpening* const navigator = navigator_presentation_.held_state();
    if (navigator != nullptr) {
        if (!(*navigator).navigator) {
            return false;
        }
        if (navigator_presentation_.is_open() && !(*navigator).lease.overlay.connected()) {
            return false;
        }
    }
    // The flyout held has its control and root.
    const FlyoutShown* const flyout = flyout_presentation_.held_state();
    if (flyout != nullptr && (!(*flyout).flyout || !(*flyout).root)) {
        return false;
    }
    // The position menu: open here exactly while the menu says it is open
    // (opening and closing are the moments between).
    const bool menu_shown = menu_ && (*menu_).is_open();
    if (menu_presentation_.is_open() && !menu_shown) {
        return false;
    }
    if (menu_presentation_.is_closed() && menu_shown) {
        return false;
    }
    return true;
}

void DockSite::on_navigator_revoked() {
    if (!navigator_presentation_.begin_closing()) {
        return;
    }
    NavigatorOpening& closing = *navigator_presentation_.closing_state();
    Window* const host = attached_window();
    if (host != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*host).end_focus_scope(closing.lease.scope, FocusScopeCloseReason::owner_unavailable));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    closing.window_pointer.disconnect();
    closing.lease.overlay_closed.disconnect();
    closing.chosen.disconnect();
    closing.cancelled.disconnect();
    closing.lease.overlay.disconnect();
    navigator_presentation_.finish_closing();
}

void DockSite::on_navigator_chosen(const DockNavigatorChoice& choice) {
    const DockPanelId panel = choice.panel;
    close_navigator();
    if (workspace_ != nullptr) {
        static_cast<void>((*workspace_).activate_panel(panel, DockActivationCause::navigator));
    }
}

void DockSite::on_navigator_cancelled() {
    close_navigator();
}

// A press outside the navigator closes it and passes through.
void DockSite::on_window_pointer(const PointerEvent& event) {
    if (!navigator_presentation_.is_open() || event.action != PointerAction::down) {
        return;
    }
    close_navigator();
}

// -- semantics -----------------------------------------------------------------

std::string DockSite::seam_identity(DockNodeId split) const {
    const std::string identity = std::string(stable_id().value()) + ".seam." + std::to_string(split.value);
    return identity;
}

std::string DockSite::stack_identity(DockNodeId stack) const {
    const std::string identity = std::string(stable_id().value()) + ".stack." + std::to_string(stack.value);
    return identity;
}

SemanticDescriptor DockSite::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read().empty() ? "Docking workspace" : accessible_name.read();
    descriptor.description = accessible_description.read();
    // Focus only while the site can take it (finish_layout_pass): a site
    // with no seam has nothing of its own to focus, and the window refuses
    // focus to it, so offering the action would publish one that fails.
    if (focusable.read()) {
        descriptor.actions = {SemanticAction::focus};
    }
    descriptor.exposed = true;
    return descriptor;
}

// Each seam is a split pane whose value is the first side's extent, between
// the two sides' minimums.
std::vector<SemanticNode> DockSite::semantic_virtual_children() const {
    std::vector<SemanticNode> nodes{};
    nodes.reserve(seams_.size() + 1U);
    const Rect absolute = absolute_bounds();
    const bool enabled = effectively_enabled();
    const SemanticState enabled_state = enabled ? SemanticState::enabled : SemanticState::none;
    for (std::size_t seam = 0; seam < seams_.size(); ++seam) {
        const SeamSlot& slot = seams_[seam];
        SemanticNode node{};
        node.stable_id = seam_identity(slot.split);
        node.runtime_id = virtual_semantic_runtime_id(node.stable_id);
        node.role = SemanticRole::split_pane;
        node.name = slot.axis == DockAxis::horizontal ? "Vertical seam" : "Horizontal seam";
        node.numeric_value.set(slot.first);
        node.minimum_value.set(slot.first_minimum);
        const DockSplitSizes largest = solve_dock_split_bounded(slot.span, 1.0 - 1e-6, slot.first_minimum,
                                                                slot.second_minimum, slot.first_maximum,
                                                                slot.second_maximum);
        node.maximum_value.set(std::max(slot.first_minimum, largest.first));
        const std::int64_t first_whole = stxlib::round_to_i64_saturated(slot.first);
        node.value = std::to_string(first_whole);
        node.bounds = to_window(absolute, slot.bar);
        node.states = SemanticState::visible | SemanticState::focusable | enabled_state;
        if (focused_ && keyboard_seam_ == seam) {
            node.states |= SemanticState::focused;
        }
        node.actions = {SemanticAction::focus, SemanticAction::increment, SemanticAction::decrement,
                        SemanticAction::set_value};
        nodes.push_back(std::move(node));
    }
    // The move mode's announcements (DK-51): a live region, always present
    // so that a reader knows it before it changes, named by the latest
    // announcement (empty before the first drag). It covers the site and
    // takes no action.
    SemanticNode announcements{};
    announcements.stable_id = std::string(stable_id().value()) + ".announcements";
    announcements.runtime_id = virtual_semantic_runtime_id(announcements.stable_id);
    announcements.role = SemanticRole::live_region;
    announcements.name = drag_.announcement;
    announcements.bounds = absolute;
    announcements.states = SemanticState::visible;
    if (enabled) {
        announcements.states |= SemanticState::enabled;
    }
    nodes.push_back(std::move(announcements));
    return nodes;
}

bool DockSite::on_semantic_child_action(std::string_view stable_id, SemanticAction action, std::string_view value) {
    for (std::size_t seam = 0; seam < seams_.size(); ++seam) {
        if (seam_identity(seams_[seam].split) != stable_id) {
            continue;
        }
        if (action == SemanticAction::focus) {
            return focus_seam(seam);
        }
        if (action == SemanticAction::increment) {
            return move_seam(seam, keyboard_increment.read());
        }
        if (action == SemanticAction::decrement) {
            return move_seam(seam, -keyboard_increment.read());
        }
        if (action != SemanticAction::set_value) {
            return false;
        }
        double requested = 0.0;
        const char* const begin = value.data();
        const char* const end = value.data() + value.size();
        const std::from_chars_result parsed = std::from_chars(begin, end, requested);
        if (parsed.ec != std::errc{} || parsed.ptr != end) {
            return false;
        }
        const bool set = set_seam_first(seam, requested);
        return set;
    }
    return false;
}

// A tool stack's caption buttons, as children of its pane: the position
// menu, the pin (root-level stacks only; checked while docked) and close.
std::vector<SemanticNode> DockSite::caption_nodes(const StackSlot& slot, std::size_t index) const {
    std::vector<SemanticNode> nodes{};
    const bool shown = !slot.collapsed || slot.in_flyout;
    if (!shown || slot.kind != DockNodeKind::tool_stack || slot.caption.empty() || !slot.view) {
        return nodes;
    }
    const CaptionGeometry placed =
        caption_geometry(slot.caption, menu_shown(slot), pin_shown(slot), close_shown(slot));
    const Rect absolute = absolute_bounds();
    const std::string prefix((*slot.view).stable_id().value());
    nodes.reserve(3U);
    // A locked layout's caption has no menu button (menu_shown).
    if (!placed.menu.empty()) {
        SemanticNode menu{};
        menu.stable_id = prefix + ".menu";
        menu.runtime_id = virtual_semantic_runtime_id(menu.stable_id);
        menu.role = SemanticRole::menu_button;
        menu.name = "Window position";
        menu.has_popup = true;
        menu.bounds = to_window(absolute, placed.menu);
        menu.states = SemanticState::visible;
        if (effectively_enabled()) {
            menu.states |= SemanticState::enabled;
        }
        if (menu_open_on(index)) {
            menu.states |= SemanticState::expanded;
        }
        menu.actions = {SemanticAction::press, SemanticAction::show_menu};
        nodes.push_back(std::move(menu));
    }
    if (!placed.pin.empty()) {
        SemanticNode pin{};
        pin.stable_id = prefix + ".pin";
        pin.runtime_id = virtual_semantic_runtime_id(pin.stable_id);
        pin.role = SemanticRole::check_box;
        pin.name = "Pinned";
        pin.bounds = to_window(absolute, placed.pin);
        const AnatomyStateSet pin_states = button_states(index, Zone::pin);
        pin.states = SemanticState::visible | SemanticState::checkable;
        if (pin_states.contains(AnatomyState::checked)) {
            pin.states |= SemanticState::checked;
        }
        if (!pin_states.contains(AnatomyState::disabled)) {
            pin.states |= SemanticState::enabled;
            pin.actions = {SemanticAction::press};
        }
        nodes.push_back(std::move(pin));
    }
    if (!close_shown(slot)) {
        return nodes;
    }
    SemanticNode close{};
    close.stable_id = prefix + ".close";
    close.runtime_id = virtual_semantic_runtime_id(close.stable_id);
    close.role = SemanticRole::button;
    close.name = "Close";
    close.bounds = to_window(absolute, placed.close);
    close.states = SemanticState::visible;
    if (!button_states(index, Zone::close).contains(AnatomyState::disabled)) {
        close.states |= SemanticState::enabled;
    }
    close.actions = {SemanticAction::press};
    nodes.push_back(std::move(close));
    return nodes;
}

bool DockSite::caption_action(std::size_t index, std::string_view stable_id, SemanticAction action) {
    if (index >= stacks_.size() || !stacks_[index].view) {
        return false;
    }
    const StackSlot& slot = stacks_[index];
    const std::string prefix((*slot.view).stable_id().value());
    const stxlib::Optional<DockPanelId> panel = selected_panel(slot);
    if (panel.absent()) {
        return false;
    }
    if (stable_id == prefix + ".menu" && (action == SemanticAction::press || action == SemanticAction::show_menu)) {
        const bool shown = show_position_menu((*panel.value()), MenuOpenMode::keyboard);
        return shown;
    }
    if (stable_id == prefix + ".close" && action == SemanticAction::press) {
        const DockPositionCommand command = position_command_enabled((*panel.value()), DockPositionCommand::hide)
                                                ? DockPositionCommand::hide
                                                : DockPositionCommand::close;
        const bool ran = run_position_command((*panel.value()), command);
        return ran;
    }
    if (stable_id == prefix + ".pin" && action == SemanticAction::press) {
        const DockPositionCommand command = slot.auto_hidden ? DockPositionCommand::dock : DockPositionCommand::auto_hide;
        const bool ran = run_position_command((*panel.value()), command);
        return ran;
    }
    return false;
}

// -- anatomy -------------------------------------------------------------------

namespace {

constexpr stx::Array<AnatomyState, 1> drop_area_states{AnatomyState::drop_accepted};
constexpr stx::Array<AnatomyState, 1> drop_cue_states{AnatomyState::drop_rejected};
// The flyout grip's own states.
constexpr stx::Array<AnatomyState, 2> flyout_grip_states{AnatomyState::hot, AnatomyState::captured};

constexpr stx::Array<PartField<DockSite::Parts>, 11> site_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::region},
    {.declaration = {.name = "document_area", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::document_area},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::focus},
    // The drag layer (phase D3).
    {.declaration = {.name = "drag_stamp", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::drag_stamp},
    {.declaration = {.name = "drag_stamp_label", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::drag_stamp_label},
    // The panel's picture: an image part; icon is the nearest role.
    {.declaration = {.name = "drag_stamp_image", .role = PartRole::image, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::drag_stamp_image},
    {.declaration = {.name = "drop_area", .role = PartRole::drop, .composed_from = {},
                     .states = drop_area_states},
     .member = &DockSite::Parts::drop_area},
    // Where nothing accepts the drop: the rejected cue (D4-1). No mark says
    // "refused"; it draws the close mark, the nearest atom.
    {.declaration = {.name = "drop_cue", .role = PartRole::indicator, .composed_from = {},
                     .states = drop_cue_states},
     .member = &DockSite::Parts::drop_cue},
    // The flyout's overlay shadow (RB-37, DK-41 T5-1), face and inner-edge
    // grip.
    {.declaration = {.name = "flyout_shadow", .role = PartRole::shadow, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::flyout_shadow},
    {.declaration = {.name = "flyout_face", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DockSite::Parts::flyout_face},
    {.declaration = {.name = "flyout_grip", .role = PartRole::grip, .composed_from = {}, .states = flyout_grip_states},
     .member = &DockSite::Parts::flyout_grip},
}};
constexpr stx::Array<PartDeclaration, 11> site_parts = part_declarations(site_part_fields);
constexpr stx::Array<AnatomyState, 5> site_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
    AnatomyState::focused, AnatomyState::focus_visible,
};

constexpr stx::Array<PartField<DockSite::SeamParts>, 2> seam_part_fields{{
    {.declaration = {.name = "seam_bar", .role = PartRole::seam, .composed_from = {}, .states = {}},
     .member = &DockSite::SeamParts::seam_bar},
    {.declaration = {.name = "seam_grip", .role = PartRole::grip, .composed_from = {}, .states = {}},
     .member = &DockSite::SeamParts::seam_grip},
}};
constexpr stx::Array<PartDeclaration, 2> seam_parts_declared = part_declarations(seam_part_fields);
constexpr stx::Array<StateField<DockSite::SeamStates>, 4> seam_state_fields{{
    {AnatomyState::hot, &DockSite::SeamStates::hot},
    {AnatomyState::captured, &DockSite::SeamStates::captured},
    {AnatomyState::focus_visible, &DockSite::SeamStates::focus_visible},
    {AnatomyState::disabled, &DockSite::SeamStates::disabled},
}};
constexpr stx::Array<AnatomyState, 4> seam_states_declared = state_declarations(seam_state_fields);

// The caption buttons' own states, and their glyphs'.
constexpr stx::Array<AnatomyState, 4> menu_button_states{AnatomyState::hot, AnatomyState::pressed,
                                                         AnatomyState::open, AnatomyState::disabled};
constexpr stx::Array<AnatomyState, 4> pin_button_states{AnatomyState::hot, AnatomyState::pressed,
                                                        AnatomyState::checked, AnatomyState::disabled};
constexpr stx::Array<AnatomyState, 3> close_button_states{AnatomyState::hot, AnatomyState::pressed,
                                                          AnatomyState::disabled};
constexpr stx::Array<AnatomyState, 2> pin_glyph_states{AnatomyState::checked, AnatomyState::disabled};
constexpr stx::Array<AnatomyState, 1> glyph_states{AnatomyState::disabled};

constexpr stx::Array<PartField<DockSite::StackParts>, 12> stack_part_fields{{
    {.declaration = {.name = "stack_area", .role = PartRole::region, .composed_from = "page_view", .states = {}},
     .member = &DockSite::StackParts::stack_area},
    {.declaration = {.name = "caption", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &DockSite::StackParts::caption},
    // The active caption's accent line (DK-41): no accent-line role exists;
    // keyline is the nearest atom.
    {.declaration = {.name = "caption_accent", .role = PartRole::keyline, .composed_from = {}, .states = {}},
     .member = &DockSite::StackParts::caption_accent},
    // The identity key: chip is the nearest atom for a small coloured mark.
    {.declaration = {.name = "caption_key", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &DockSite::StackParts::caption_key},
    {.declaration = {.name = "caption_label", .role = PartRole::caption, .composed_from = {}, .states = {}},
     .member = &DockSite::StackParts::caption_label},
    // The dotted grip after the title (cp29), drawn in every theme; a
    // transparent muted ink hides it.
    {.declaration = {.name = "caption_grip", .role = PartRole::grip, .composed_from = {}, .states = {}},
     .member = &DockSite::StackParts::caption_grip},
    {.declaration = {.name = "caption_menu", .role = PartRole::actuator, .composed_from = "button",
                     .states = menu_button_states},
     .member = &DockSite::StackParts::caption_menu},
    {.declaration = {.name = "caption_menu_glyph", .role = PartRole::glyph, .composed_from = {},
                     .states = glyph_states},
     .member = &DockSite::StackParts::caption_menu_glyph},
    {.declaration = {.name = "caption_pin", .role = PartRole::actuator, .composed_from = "button",
                     .states = pin_button_states},
     .member = &DockSite::StackParts::caption_pin},
    {.declaration = {.name = "caption_pin_glyph", .role = PartRole::glyph, .composed_from = {},
                     .states = pin_glyph_states},
     .member = &DockSite::StackParts::caption_pin_glyph},
    {.declaration = {.name = "caption_close", .role = PartRole::actuator, .composed_from = "button",
                     .states = close_button_states},
     .member = &DockSite::StackParts::caption_close},
    {.declaration = {.name = "caption_close_glyph", .role = PartRole::glyph, .composed_from = {},
                     .states = glyph_states},
     .member = &DockSite::StackParts::caption_close_glyph},
}};
constexpr stx::Array<PartDeclaration, 12> stack_parts_declared = part_declarations(stack_part_fields);
constexpr stx::Array<StateField<DockSite::StackStates>, 2> stack_state_fields{{
    {AnatomyState::current, &DockSite::StackStates::current},
    {AnatomyState::disabled, &DockSite::StackStates::disabled},
}};
constexpr stx::Array<AnatomyState, 2> stack_states_declared = state_declarations(stack_state_fields);

// A drop tile: its plate (lit while selected, disabled where the
// restrictions refuse, expanding while the cross fades in) and its
// dock-shape glyph (PartMark::dock_shape with the zone's region).
constexpr stx::Array<PartField<DockSite::TileParts>, 2> tile_part_fields{{
    {.declaration = {.name = "tile", .role = PartRole::actuator, .composed_from = {}, .states = {}},
     .member = &DockSite::TileParts::tile},
    {.declaration = {.name = "tile_glyph", .role = PartRole::glyph, .composed_from = {}, .states = {}},
     .member = &DockSite::TileParts::tile_glyph},
}};
constexpr stx::Array<PartDeclaration, 2> tile_parts_declared = part_declarations(tile_part_fields);
constexpr stx::Array<StateField<DockSite::TileStates>, 3> tile_state_fields{{
    {AnatomyState::selected, &DockSite::TileStates::selected},
    {AnatomyState::disabled, &DockSite::TileStates::disabled},
    {AnatomyState::expanding, &DockSite::TileStates::expanding},
}};
constexpr stx::Array<AnatomyState, 3> tile_states_declared = state_declarations(tile_state_fields);

constexpr stx::Array<ItemSystemDeclaration, 3> site_item_systems{{
    {.name = "seam", .parts = seam_parts_declared, .states = seam_states_declared, .custom_states = {}},
    {.name = "stack", .parts = stack_parts_declared, .states = stack_states_declared, .custom_states = {}},
    {.name = "drop_tile", .parts = tile_parts_declared, .states = tile_states_declared, .custom_states = {}},
}};

constexpr ControlAnatomy site_anatomy{
    .control_id = "dock_site",
    .parts = site_parts,
    .states = site_states,
    .custom_states = {},
    .item_systems = site_item_systems,
};

// Only the states a part declares are published with it.
AnatomyStateSet declared_only(AnatomyStateSet states, std::span<const AnatomyState> declared) noexcept {
    AnatomyStateSet kept{};
    for (const AnatomyState state : declared) {
        if (states.contains(state)) {
            kept.insert(state);
        }
    }
    return kept;
}

PartGeometry with_states(Rect bounds, AnatomyStateSet states, std::span<const AnatomyState> declared) noexcept {
    PartGeometry geometry = PartGeometry::from_bounds(bounds);
    geometry.states = declared_only(states, declared);
    return geometry;
}

} // namespace

const ControlAnatomy& DockSite::anatomy() const noexcept {
    return site_anatomy;
}

void DockSite::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect surface = client_rectangle();
    Parts record{};
    record.region = PartGeometry::from_bounds(surface);
    record.document_area = PartGeometry::from_bounds(document_area_);
    record.focus = PartGeometry::from_bounds(surface);
    const bool layer = drag_.phase == DockDragPhase::dragging || drag_.phase == DockDragPhase::settling;
    if (layer) {
        record.drag_stamp = PartGeometry::from_bounds(drag_.stamp);
        record.drag_stamp_label = PartGeometry::from_bounds(drag_label_bounds());
        if (drag_.picture.present()) {
            record.drag_stamp_image = PartGeometry::from_bounds(drag_image_bounds());
        }
        // Without a picture the content well stands in, drawn there.
        record.drag_stamp_image.drawn.set(drag_image_bounds());
    }
    const stxlib::Optional<DockDropTarget> target = drag_target();
    if (target.present()) {
        record.drop_area = PartGeometry::from_bounds(((*target.value())).highlight);
        record.drop_area.states.insert(AnatomyState::drop_accepted);
    }
    const Rect cue = drop_cue_bounds();
    if (!cue.empty()) {
        record.drop_cue = PartGeometry::from_bounds(cue);
        record.drop_cue.states.insert(AnatomyState::drop_rejected);
    }
    if (flyout_panel().present()) {
        const FlyoutGeometry placed = flyout_geometry();
        record.flyout_shadow = PartGeometry::from_bounds(placed.full);
        record.flyout_face = PartGeometry::from_bounds(placed.full);
        AnatomyStateSet grip{};
        if (hot_.zone == Zone::grip) {
            grip.insert(AnatomyState::hot);
        }
        if (grip_drag() != nullptr) {
            grip.insert(AnatomyState::captured);
        }
        record.flyout_grip = with_states(placed.grip, grip, flyout_grip_states);
        // Drawn on the flyout, in its coordinates; the grip in all its
        // states.
        const Point offset{-placed.revealed.x, -placed.revealed.y};
        record.flyout_shadow.drawn.set(moved(placed.full, offset));
        record.flyout_face.drawn.set(moved(placed.full, offset));
        record.flyout_grip.drawn.set(moved(placed.grip, offset));
        record.flyout_grip.drawn_states.set(grip);
    }
    write_parts(anatomy(), site_part_fields, record, geometry);
}

DockSite::Parts DockSite::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record{};
    read_parts(anatomy(), site_part_fields, published.parts(), record);
    return record;
}

DockSite::SeamParts DockSite::seam_parts(std::size_t seam) const {
    const SeamSlot& slot = seams_[seam];
    SeamParts record{};
    record.seam_bar = PartGeometry::from_bounds(slot.bar);
    const bool horizontal = slot.axis == DockAxis::horizontal;
    const double length = std::min(seam_grip_length, horizontal ? slot.bar.height : slot.bar.width);
    const Rect grip = horizontal ? centred(slot.bar, slot.bar.width, length) : centred(slot.bar, length, slot.bar.height);
    record.seam_grip = PartGeometry::from_bounds(grip);
    // Drawn in the seam's states.
    const AnatomyStateSet drawn_states = seam_states(seam);
    record.seam_bar.drawn_states.set(drawn_states);
    record.seam_grip.drawn_states.set(drawn_states);
    return record;
}

DockSite::StackParts DockSite::stack_parts(const StackSlot& slot, std::size_t index) const {
    StackParts record{};
    record.stack_area = PartGeometry::from_bounds(slot.bounds);
    if (slot.kind != DockNodeKind::tool_stack || slot.caption.empty()) {
        return record;
    }
    const CaptionGeometry placed =
        caption_geometry(slot.caption, menu_shown(slot), pin_shown(slot), close_shown(slot));
    // Drawn from the caption's last refresh (its cached button flags),
    // which equals the live layout whenever those are current; the buttons
    // in their zones' states unfiltered.
    const CaptionGeometry drawn =
        caption_geometry(slot.caption, slot.menu_visible, slot.pin_visible, slot.close_visible);
    const AnatomyStateSet drawn_states = stack_states(slot);
    record.caption = PartGeometry::from_bounds(placed.caption);
    if (stack_current(slot)) {
        record.caption_accent = PartGeometry::from_bounds(placed.accent);
    }
    record.caption_key = PartGeometry::from_bounds(placed.key);
    record.caption_label = PartGeometry::from_bounds(placed.label);
    record.caption_grip = PartGeometry::from_bounds(caption_grip(slot, placed));
    const AnatomyStateSet menu = button_states(index, Zone::menu);
    const AnatomyStateSet pin = button_states(index, Zone::pin);
    const AnatomyStateSet close = button_states(index, Zone::close);
    record.caption_menu = with_states(placed.menu, menu, menu_button_states);
    record.caption_menu_glyph = with_states(placed.menu_glyph, menu, glyph_states);
    record.caption_pin = with_states(placed.pin, pin, pin_button_states);
    record.caption_pin_glyph = with_states(placed.pin_glyph, pin, pin_glyph_states);
    record.caption_close = with_states(placed.close, close, close_button_states);
    record.caption_close_glyph = with_states(placed.close_glyph, close, glyph_states);
    record.caption.drawn.set(drawn.caption);
    record.caption_accent.drawn.set(drawn.accent);
    record.caption_key.drawn.set(drawn.key);
    record.caption_label.drawn.set(drawn.label);
    record.caption_grip.drawn.set(caption_grip(slot, drawn));
    record.caption_menu.drawn.set(drawn.menu);
    record.caption_menu_glyph.drawn.set(drawn.menu_glyph);
    record.caption_pin.drawn.set(drawn.pin);
    record.caption_pin_glyph.drawn.set(drawn.pin_glyph);
    record.caption_close.drawn.set(drawn.close);
    record.caption_close_glyph.drawn.set(drawn.close_glyph);
    record.caption.drawn_states.set(drawn_states);
    record.caption_accent.drawn_states.set(drawn_states);
    record.caption_key.drawn_states.set(drawn_states);
    record.caption_label.drawn_states.set(drawn_states);
    record.caption_grip.drawn_states.set(drawn_states);
    record.caption_menu.drawn_states.set(menu);
    record.caption_menu_glyph.drawn_states.set(menu);
    record.caption_pin.drawn_states.set(pin);
    record.caption_pin_glyph.drawn_states.set(pin);
    record.caption_close.drawn_states.set(close);
    record.caption_close_glyph.drawn_states.set(close);
    return record;
}

// The stacks shown: those in the tree that are not collapsed, then the
// open flyout's.
std::size_t DockSite::visible_stack_count() const {
    std::size_t count = 0U;
    for (const StackSlot& slot : stacks_) {
        if (!slot.collapsed) {
            ++count;
        }
    }
    if (flyout_slot_index() < stacks_.size()) {
        ++count;
    }
    return count;
}

// The index in stacks_ of the ordinal-th stack shown.
std::size_t DockSite::visible_stack_at(std::size_t ordinal) const {
    std::size_t seen = 0U;
    for (std::size_t index = 0; index < stacks_.size(); ++index) {
        if (stacks_[index].collapsed) {
            continue;
        }
        if (seen == ordinal) {
            return index;
        }
        ++seen;
    }
    const std::size_t flyout = flyout_slot_index();
    if (flyout < stacks_.size() && seen == ordinal) {
        return flyout;
    }
    return stacks_.size();
}

std::size_t DockSite::realized_item_count() const {
    const std::size_t count = seams_.size() + visible_stack_count() + tile_count();
    return count;
}

ItemSystemIndex DockSite::publish_realized_item_system(std::size_t item) const {
    std::uint8_t system = 0U;
    if (item >= seams_.size()) {
        system = 1U;
    }
    if (item >= seams_.size() + visible_stack_count()) {
        system = 2U;
    }
    const ItemSystemIndex index{system};
    return index;
}

std::string DockSite::realized_item_stable_id(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("DockSite item is out of range");
    }
    if (item < seams_.size()) {
        return seam_identity(seams_[item].split);
    }
    const std::size_t first_tile = seams_.size() + visible_stack_count();
    if (item >= first_tile) {
        return tile_identity(tile_at(item - first_tile));
    }
    const std::size_t index = visible_stack_at(item - seams_.size());
    const std::string identity = stack_identity(stacks_[index].stack);
    return identity;
}

AnatomyStateSet DockSite::realized_item_anatomy_states(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("DockSite item is out of range");
    }
    if (item < seams_.size()) {
        return seam_states(item);
    }
    const std::size_t first_tile = seams_.size() + visible_stack_count();
    if (item >= first_tile) {
        return tile_states(tile_at(item - first_tile));
    }
    const std::size_t index = visible_stack_at(item - seams_.size());
    const AnatomyStateSet states = stack_states(stacks_[index]);
    return states;
}

void DockSite::publish_realized_item_geometry(std::size_t item, std::span<PartGeometry> geometry) const {
    if (item < seams_.size()) {
        const SeamParts record = seam_parts(item);
        write_declared_parts(seam_parts_declared, seam_part_fields, record, geometry);
        return;
    }
    const std::size_t first_tile = seams_.size() + visible_stack_count();
    if (item >= first_tile) {
        const TileSlot tile = tile_at(item - first_tile);
        const TileParts record = tile_item_parts(tile);
        write_declared_parts(tile_parts_declared, tile_part_fields, record, geometry);
        return;
    }
    const std::size_t index = visible_stack_at(item - seams_.size());
    const StackParts record = stack_parts(stacks_[index], index);
    write_declared_parts(stack_parts_declared, stack_part_fields, record, geometry);
}

DockSite::TileParts DockSite::tile_item_parts(const TileSlot& tile) const {
    TileParts record{};
    record.tile = PartGeometry::from_bounds(tile.bounds);
    record.tile_glyph = PartGeometry::from_bounds(tile_glyph_bounds(tile.bounds));
    // Drawn in the tile's states.
    const AnatomyStateSet drawn_states = tile_states(tile);
    record.tile.drawn_states.set(drawn_states);
    record.tile_glyph.drawn_states.set(drawn_states);
    return record;
}

std::vector<DockSite::Seam> DockSite::realized_seams() const {
    std::vector<Seam> seams{};
    seams.reserve(seams_.size());
    for (std::size_t seam = 0; seam < seams_.size(); ++seam) {
        Seam record{};
        record.split = seams_[seam].split;
        record.axis = seams_[seam].axis;
        record.stable_id = seam_identity(record.split);
        const PartGeometryBuffer published = published_realized_item_geometry(seam);
        read_declared_parts(seam_parts_declared, seam_part_fields, published.parts(), record.parts);
        read_states(seam_state_fields, seam_states(seam), record.states);
        seams.push_back(std::move(record));
    }
    return seams;
}

std::vector<DockSite::Tile> DockSite::realized_tiles() const {
    std::vector<Tile> tiles{};
    const std::size_t count = tile_count();
    tiles.reserve(count);
    const std::size_t first_tile = seams_.size() + visible_stack_count();
    for (std::size_t index = 0; index < count; ++index) {
        const TileSlot slot = tile_at(index);
        Tile record{};
        record.kind = slot.kind;
        record.pane = slot.pane;
        record.zone = slot.zone;
        record.stable_id = tile_identity(slot);
        const PartGeometryBuffer published = published_realized_item_geometry(first_tile + index);
        read_declared_parts(tile_parts_declared, tile_part_fields, published.parts(), record.parts);
        read_states(tile_state_fields, tile_states(slot), record.states);
        tiles.push_back(std::move(record));
    }
    return tiles;
}

std::vector<DockSite::Stack> DockSite::realized_stack_items() const {
    std::vector<Stack> stacks{};
    const std::size_t count = visible_stack_count();
    stacks.reserve(count);
    for (std::size_t ordinal = 0; ordinal < count; ++ordinal) {
        const std::size_t index = visible_stack_at(ordinal);
        const StackSlot& slot = stacks_[index];
        Stack record{};
        record.stack = slot.stack;
        record.kind = slot.kind;
        record.panel = selected_panel(slot).value_or(DockPanelId{});
        record.stable_id = stack_identity(slot.stack);
        const PartGeometryBuffer published = published_realized_item_geometry(seams_.size() + ordinal);
        read_declared_parts(stack_parts_declared, stack_part_fields, published.parts(), record.parts);
        read_states(stack_state_fields, stack_states(slot), record.states);
        stacks.push_back(std::move(record));
    }
    return stacks;
}

namespace {

// The events DockSite adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> site_interactions{{
    {.name = "drag_ended", .payload = "DockDragOutcome", .mutable_payload = false},
    {.name = "flyout_changed", .payload = "DockFlyoutChange", .mutable_payload = false},
}};

} // namespace

void DockSite::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), site_interactions.begin(), site_interactions.end());
}

// property_codemod begin DockSite (tools/property_families/dock_site.json; generated, do not edit)

void DockSite::prepare_write(const decltype(keyboard_increment)&, double& incoming) {
    require_mutable();
    if (!std::isfinite(incoming) || incoming < 1.0 || incoming > 256.0) {
        throw std::out_of_range("DockSite keyboard increment must lie in 1 to 256");
    }
}

void DockSite::written(const decltype(keyboard_increment)&) {}

void DockSite::prepare_write(const decltype(drag_threshold)&, double& incoming) {
    require_mutable();
    if (!drag_gesture::valid_threshold(incoming)) {
        throw std::out_of_range("DockSite drag threshold must lie in 1 to 64");
    }
}

void DockSite::written(const decltype(drag_threshold)&) {}

// property_codemod end DockSite

} // namespace gui_forms

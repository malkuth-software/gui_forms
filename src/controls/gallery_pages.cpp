#include "../core/collections/array.hpp"
#include "../core/collections/vector.hpp"
#include "gallery_pages.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/binding/binding/binding.hpp"
#include "gui_forms/binding/binding_schema/binding_schema.hpp"
#include "gui_forms/binding/binding_source/binding_source.hpp"
#include "gui_forms/binding/binding_table/binding_table.hpp"
#include "gui_forms/binding/control_bindings_collection/control_bindings_collection.hpp"
#include "gui_forms/binding/types/binding_contract_types.hpp"
#include "gui_forms/components/error_provider/error_provider.hpp"
#include "gui_forms/components/error_provider/error_provider_values/error_provider_values.hpp"
#include "gui_forms/components/help_provider/help_provider.hpp"
#include "gui_forms/components/ribbon_tool_tip/ribbon_tool_tip.hpp"
#include "gui_forms/components/tool_tip/tool_tip.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/choice_group.hpp"
#include "gui_forms/controls/block_panel.hpp"
#include "gui_forms/controls/flex_panel.hpp"
#include "gui_forms/controls/grid_panel.hpp"
#include "gui_forms/controls/label_values.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/controls/list_view_values.hpp"
#include "gui_forms/controls/menu_strip.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/events/key_events/key_events.hpp"
#include "gui_forms/controls/ribbon.hpp"
#include "gui_forms/controls/scaled_panel.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/tool_strip.hpp"
#include "gui_forms/rules/rule_set/rule_set.hpp"
#include "gui_forms/timer/timer/timer.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "gallery.hpp"
#include "gallery/page_sources.hpp"
#include "gallery/pages/pages.hpp"
#include "gallery_page_specs.hpp"

#include <algorithm>
#include <limits>
#include <any>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <stxlib/optional.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::gallery {

using namespace pages;

namespace {

using namespace std::chrono_literals;

struct NavigationEntry final {
    std::string_view group;
    const GalleryPageSpec* page{};
};

// Pages in navigation order: catalog categories in registry order, then the
// Labs group; within a group, gallery_pages order.
std::vector<NavigationEntry> navigation_order() {
    std::vector<NavigationEntry> order;
    order.reserve(gallery_pages.size());
    for (const std::string_view category : catalog_categories) {
        for (const GalleryPageSpec& page : gallery_pages) {
            if (gallery_page_group(page) == category) {
                order.push_back({category, &page});
            }
        }
    }
    for (const GalleryPageSpec& page : gallery_pages) {
        if (gallery_page_group(page) == labs_group) {
            order.push_back({labs_group, &page});
        }
    }
    return order;
}

std::string page_control_line(const CatalogEntry& entry) {
    return std::string(entry.type) + " · " + std::string(entry.header) +
           " · WinForms: " + std::string(entry.winforms);
}

// One of the window form's own pages: its group, moved into the page body
// at its design size.
struct FormPage final {
    std::string_view page{};
    Control::Ptr control;
    Size size{};
};

// Fills one page body: a form page mounts its group; the other pages run
// their builder from the page list.
void populate_page_body(std::string_view page_id,
                        const std::shared_ptr<Surface>& body,
                        const std::shared_ptr<PageContext>& context,
                        const stx::Array<FormPage, 4>& form_pages) {
    for (const FormPage& form_page : form_pages.view()) {
        if (form_page.page == page_id) {
            (*body).add_at(form_page.control, {0.0, 0.0, form_page.size.width, form_page.size.height});
            return;
        }
    }
    for (const PageBuilderEntry& builder : page_builders.view()) {
        if (builder.id == page_id) {
            builder.build(body, context);
            return;
        }
    }
    throw std::logic_error("Gallery page has neither a form page nor a builder");
}

// Arms `rule_action` on `trigger` in `rules`; a refusal is a defect of the
// shell's own wiring.
void arm(RuleSet& rules, const RuleTrigger& trigger, PageContext& context,
         void (*rule_action)(PageContext&, const RuleFiring&)) {
    const RuleAddResult added = on(rules, trigger, context, rule_action);
    if (added.refusal != RuleRefusal::none) {
        throw std::logic_error("a Gallery shell rule was refused: " +
                               std::string(rule_refusal_name(added.refusal)));
    }
}

// The one place the retained page context is recovered from the root Tag.
// The shell's handlers (a Component, the documented handler owner): a
// navigation row's activation opens its page; F6 and Shift+F6 on the
// window's key_down (its KeyPreview) cycle the shell's panes (owner ruling
// 3): the command strip, the navigation, the page area, the status strip,
// then the diagnostics while shown, each entered at its first Tab stop.
// Inside a focus region a page registered (the docking page's panes) F6
// stays the window's, cycling those regions; Tab leaves them. The context
// owns this component; the window outlives it.
class ShellActions final : public Component {
public:
    ShellActions(std::weak_ptr<PageContext> context, GalleryWindow& window) noexcept
        : context_(std::move(context)), window_(&window) {
        panes_ = {window.gallery_command_strip, window.gallery_sidebar, window.gallery_content,
                  window.gallery_status, window.gallery_diagnostics};
    }

    void navigation_activated(const ListViewItemActivation& activation) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        (*context).select_page(activation.index);
    }

    void shell_key_down(KeyEventArgs& arguments) {
        if (arguments.handled || arguments.physical_key != PhysicalKey::f6) {
            return;
        }
        const bool forward = arguments.modifiers == Modifier::none;
        if (!forward && arguments.modifiers != Modifier::shift) {
            return;
        }
        const Control::Ptr focused = (*window_).focused_control();
        if (focused && in_page_region(*focused)) {
            return;
        }
        const std::size_t count = panes_.size();
        std::size_t current = count;
        for (std::size_t index = 0U; index < count && focused; ++index) {
            const Control::Ptr pane = panes_[index].lock();
            if (pane && holds(*pane, *focused)) {
                current = index;
            }
        }
        for (std::size_t step = 1U; step <= count; ++step) {
            std::size_t index = 0U;
            if (current == count) {
                index = forward ? step - 1U : count - step;
            } else {
                index = forward ? (current + step) % count : (current + count - step) % count;
            }
            const Control::Ptr pane = panes_[index].lock();
            if (!pane || !(*pane).eligible_for_input()) {
                continue;
            }
            const Control::Ptr first = first_tab_stop(pane);
            if (first && (*window_).request_focus(first)) {
                arguments.handled = true;
                return;
            }
        }
    }

private:
    // Whether `control` is inside a focus region a page registered that can
    // take input now (a hidden page's regions do not count).
    [[nodiscard]] bool in_page_region(const Control& control) const {
        const std::vector<Control::Ptr> regions = (*window_).focus_regions();
        for (const Control::Ptr& region : regions) {
            if (region && (*region).eligible_for_input() && holds(*region, control)) {
                return true;
            }
        }
        return false;
    }

    // Whether `control` is `pane` or below it.
    [[nodiscard]] static bool holds(const Control& pane, const Control& control) noexcept {
        const Control* walker = &control;
        while (walker != nullptr) {
            if (walker == &pane) {
                return true;
            }
            const Control::Ptr up = (*walker).parent();
            walker = up.get();
        }
        return false;
    }

    // The first focusable Tab stop under `root` in Tab order (siblings by
    // tab_index, then insertion), depth first; null when there is none.
    // Recurses once per control level: bounded by maximum_control_tree_depth.
    // recursion-bound: maximum_control_tree_depth; stack 112 bytes per level
    [[nodiscard]] static Control::Ptr first_tab_stop(const Control::Ptr& root) {
        if (!(*root).eligible_for_input()) {
            return nullptr;
        }
        if ((*root).focusable.read() && (*root).tab_stop.read()) {
            return root;
        }
        stx::Vector<Control::Ptr> children = stx::Vector<Control::Ptr>::snapshot((*root).children());
        {
            const stx::Vector<Control::Ptr>::Write order = children.mutable_view();
            std::stable_sort(order.begin(), order.end(), &ShellActions::tab_order_less);
        }
        for (const Control::Ptr& child : children.view()) {
            Control::Ptr found = first_tab_stop(child);
            if (found) {
                return found;
            }
        }
        return nullptr;
    }

    [[nodiscard]] static bool tab_order_less(const Control::Ptr& left, const Control::Ptr& right) noexcept {
        return (*left).tab_index.read() < (*right).tab_index.read();
    }

    std::weak_ptr<PageContext> context_;
    GalleryWindow* window_{};
    std::array<std::weak_ptr<Control>, 5> panes_{};
};

std::shared_ptr<PageContext> retained_page_context(const Window& window) {
    const std::shared_ptr<gui_forms::Panel> root =
        std::dynamic_pointer_cast<Panel>(window.root());
    if (!root) {
        return nullptr;
    }
    const std::any held = (*root).tag.read();
    const std::shared_ptr<PageContext>* const retained =
        std::any_cast<std::shared_ptr<PageContext>>(&held);
    if (retained == nullptr) {
        return nullptr;
    }
    return *retained;
}

// Plain flex values for the shell's page flow.
LengthPercentage pixels(double value) {
    LengthPercentage length{};
    length.length = LogicalLength{value};
    return length;
}

SizeValue definite(LengthPercentage value) {
    const SizeValue size{SizeKind::length_percentage, value};
    return size;
}

// A flex item that keeps the size it is given on both axes: neither grows
// nor shrinks.
FlexItemLayout fixed_item(SizeValue width, SizeValue height) {
    FlexItemLayout layout{};
    layout.flex.grow = FlexFactor{0.0};
    layout.flex.shrink = FlexFactor{0.0};
    layout.width = width;
    layout.height = height;
    return layout;
}

// The width of a page body's design, which the page flow is laid out to.
constexpr double page_design_width = 1000.0;

// A text line of the page flow: at most as wide as the page's design,
// wrapping there, as tall as its lines.
FlexItemLayout text_line_item() {
    FlexItemLayout layout{};
    layout.flex.shrink = FlexFactor{0.0};
    layout.max_width = definite(pixels(page_design_width));
    return layout;
}

// A flow page (layout study, stage D): a page body whose only child is a
// CSS layout panel. That panel is the page's content and lays itself out;
// it takes the body's place in the page column, at the page's width and
// the height its flow measures, so a larger text scale or a wrap moves
// what follows. Every other page keeps its design surface.
[[nodiscard]] Control::Ptr flow_page_content(const Surface& body) {
    if (body.child_count() != 1U) {
        return Control::Ptr{};
    }
    const Control::Ptr only = body.child_at(0U);
    const bool flows = std::dynamic_pointer_cast<FlexPanel>(only) != nullptr ||
                       std::dynamic_pointer_cast<GridPanel>(only) != nullptr ||
                       std::dynamic_pointer_cast<BlockPanel>(only) != nullptr;
    return flows ? only : Control::Ptr{};
}

// Keep the catalog alongside its example. The long header lists live
// behind one check box so even the first screenful contains controls.
class PageCatalog final : public Component {
public:
    explicit PageCatalog(std::shared_ptr<FlexPanel> lines) : lines_(std::move(lines)) {}

    void disclose(bool shown) {
        (*lines_).visible = shown;
    }

private:
    std::shared_ptr<FlexPanel> lines_;
};

// The page header's Source button: it swaps the page body for a viewer of
// the files that make the page (page_sources.hpp) and back. The viewer is
// made on the first click, so a page nobody inspects carries only the
// button. It takes the body's place in the page's flow, at the body's
// height: its file choice and path are as tall as they measure and the
// text fills the rest, wrapping its lines at the page's width, so nothing
// overlaps and nothing runs off the right.
class PageSourceToggle final : public Component {
public:
    PageSourceToggle(std::string surface_id, std::string_view page_id, std::shared_ptr<FlexPanel> page,
                     Control::Ptr body, std::shared_ptr<Button> button, double body_height)
        : surface_id_(std::move(surface_id)), page_id_(page_id), page_(std::move(page)), body_(std::move(body)),
          button_(std::move(button)), body_height_(body_height) {}

    // Subscribes the button; call once the toggle is shared.
    void connect() { on((*button_).clicked(), *this, &PageSourceToggle::on_clicked); }

private:
    void on_clicked() {
        if (!viewer_) {
            source_action_ = (*button_).accessible_name.read();
            build_viewer();
        }
        showing_ = !showing_;
        (*body_).visible = !showing_;
        (*viewer_).visible = showing_;
        (*button_).text = showing_ ? "Back to page" : "Source";
        (*button_).accessible_name = showing_ ? "Back to page" : source_action_;
    }

    void build_viewer() {
        files_ = page_sources::page_files(page_id_);
        viewer_ = make_control<FlexPanel>(StableId(surface_id_ + ".source-view"));
        (*viewer_).margin = Insets{};
        (*viewer_).flex_direction = FlexDirection::column;
        (*viewer_).row_gap = pixels(4.0);
        static_cast<void>((*viewer_).add_class("shell-canvas"));
        files_choice_ = make_control<ChoiceGroup>(StableId(surface_id_ + ".source-view.files"));
        (*files_choice_).accessible_name = "Source file";
        // Its height as authored; the column stretches it across.
        (*files_choice_).set_requested_bounds({0.0, 0.0, 0.0, 28.0});
        std::vector<ChoiceItem> items{};
        for (std::size_t file = 0; file < files_.size(); ++file) {
            const std::string_view path = (*files_[file]).path;
            const std::size_t slash = path.rfind('/');
            ChoiceItem item{};
            item.id = static_cast<std::int32_t>(file);
            item.label = std::string(slash == std::string_view::npos ? path : path.substr(slash + 1U));
            item.accessible_name = std::string(path);
            items.push_back(std::move(item));
        }
        (*files_choice_).set_items(std::move(items));
        (*viewer_).add_child(files_choice_);
        path_ = label(surface_id_ + ".source-view.path", "", 10.0, 400, "muted");
        (*path_).text_wrapping = TextWrapping::word;
        (*viewer_).add_child(path_);
        (*viewer_).set_item_layout(*path_, text_line_item());
        text_ = make_control<TextBox>(StableId(surface_id_ + ".source-view.text"));
        (*text_).accessible_name = "Page source";
        (*text_).multiline = true;
        (*text_).read_only = true;
        (*text_).word_wrap = true;
        static_cast<void>((*text_).set_inline_style("font-family: monospace; font-size: 12px;"));
        (*viewer_).add_child(text_);
        // The text takes what the choice and the path leave.
        FlexItemLayout text_layout{};
        text_layout.flex.grow = FlexFactor{1.0};
        text_layout.flex.basis = definite(pixels(0.0));
        text_layout.min_height = definite(pixels(0.0));
        (*viewer_).set_item_layout(*text_, text_layout);
        (*viewer_).visible = false;
        (*page_).add_child(viewer_);
        (*page_).set_item_layout(*viewer_, fixed_item(definite(pixels(page_design_width)), definite(pixels(body_height_))));
        on((*files_choice_).changed(), *this, &PageSourceToggle::show_file);
        if (files_.empty()) {
            (*path_).text = "No source is embedded for this page";
            return;
        }
        (*files_choice_).selected_index = 0;
        show_file(0);
    }

    void show_file(std::int32_t index) {
        if (index < 0 || static_cast<std::size_t>(index) >= files_.size()) {
            return;
        }
        const page_sources::EmbeddedSource& file = *files_[static_cast<std::size_t>(index)];
        (*path_).text = std::string(file.path) + " · " + std::to_string(file.size) + " bytes";
        (*text_).text = page_sources::file_text(file);
        // Assigning text leaves the caret at the end. Show the
        // start of each file, including when changing documents.
        (*text_).select(Utf8Offset{0U}, Utf8Offset{0U});
    }

    std::string surface_id_;
    std::string_view page_id_;
    std::shared_ptr<FlexPanel> page_;
    // The design surface, or a flow page's content in its place.
    Control::Ptr body_;
    std::shared_ptr<Button> button_;
    double body_height_{};
    std::string source_action_{};
    std::vector<const page_sources::EmbeddedSource*> files_{};
    std::shared_ptr<FlexPanel> viewer_;
    std::shared_ptr<ChoiceGroup> files_choice_;
    std::shared_ptr<Label> path_;
    std::shared_ptr<TextBox> text_;
    bool showing_{};
};

} // namespace

void build_gallery_shell(GalleryWindow& window, std::shared_ptr<GalleryContext> compiled) {
    std::shared_ptr<PageContext> context = gui_forms::detail::make_library_shared<PageContext>();
    (*context).compiled = std::move(compiled);
    // Pages capture the status line while they are built; the form made it.
    (*context).status = window.gallery_status_text;
    (*(*context).status).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::content, 11.0, 600, false});
    static_cast<void>((*(*context).status).add_class("heading"));
    // The form lays the shell out (demo/gallery.form): nothing scales with
    // the window, so a resize moves or resizes only the docked parts it
    // reaches and repaints only what changed (resize R-8).
    Panel& root = *window.gallery_shell;
    root.tag = context;

    // The Gallery's own pages leave their declared boundary for their
    // bodies; the boundary was never attached, so each group is attached
    // once, in its page body.
    GalleryFormPagesDocument<GalleryModel>& own_pages = (*(*context).compiled).pages;
    const stx::Array<FormPage, 4> form_pages{{
        {"basics", own_pages.gallery_backplane, {660.0, 200.0}},
        {"values", own_pages.gallery_values_group, {660.0, 116.0}},
        {"retained-rows", own_pages.gallery_collection_group, {660.0, 144.0}},
        {"instrument", own_pages.gallery_instrument_group, {660.0, 150.0}},
    }};
    Panel& boundary = *own_pages.gallery_form_pages;
    for (const FormPage& form_page : form_pages.view()) {
        static_cast<void>(boundary.remove_child((*form_page.control).runtime_id()));
    }

    const std::vector<NavigationEntry> order = navigation_order();

    // The page navigation (owner rulings 2026-11-13): one ListView, one Tab
    // stop, a single details column without a header, one group per
    // category. Up, Down, Home and End move between pages without opening
    // one; a click (activation one_click), Enter or the accessible press
    // opens the page (item_activated, ShellActions::navigation_activated).
    // Rows keep the stable IDs gallery.page.<page>. The list fills the
    // sidebar, which runs down to the window's bottom edge beside the status
    // strip (sweep defect D20), and scrolls itself.
    ScrollableControl& sidebar = *window.gallery_sidebar;
    sidebar.auto_scroll = false;
    sidebar.auto_scroll_min_size = Size{};
    std::shared_ptr<ListView> navigation = make_control<ListView>(StableId("gallery.sidebar.pages"));
    (*navigation).accessible_name = "Pages";
    // Shell chrome: the control typography role (gallery.theme.css).
    static_cast<void>((*navigation).add_class("navigation-list"));
    (*navigation).multi_select = false;
    (*navigation).full_row_select = true;
    (*navigation).activation = ListViewActivation::one_click;
    (*navigation).header_style = ListViewHeaderStyle::none;
    (*navigation).set_columns({ListViewColumn{.stable_id = "page", .text = "Page", .width = 206.0}});
    std::vector<ListViewGroup> groups;
    std::vector<ListViewItem> rows;
    rows.reserve(order.size());
    std::string_view current_group;
    for (const NavigationEntry& entry : order) {
        if (entry.group != current_group) {
            current_group = entry.group;
            ListViewGroup group{};
            group.stable_id = "gallery.sidebar.group." + std::to_string(groups.size());
            group.header = std::string(entry.group);
            groups.push_back(std::move(group));
        }
        ListViewItem row{};
        row.stable_id = std::string(navigation_id_prefix) + std::string((*entry.page).id);
        row.text = std::string((*entry.page).title);
        row.group = groups.back().stable_id;
        rows.push_back(std::move(row));
        (*context).page_ids.push_back((*entry.page).id);
        (*context).page_titles.push_back((*entry.page).title);
        if ((*entry.page).id == "timing-and-tooltips") {
            (*context).timing_page = (*context).page_ids.size() - 1U;
        }
    }
    (*navigation).set_groups(std::move(groups));
    (*navigation).set_items(std::move(rows));
    (*navigation).dock = DockStyle::fill;
    sidebar.add_child(navigation);
    (*context).navigation = navigation;

    // Tab order follows reading order across the shell (owner ruling 2):
    // the command strip, the navigation, the page area, then the status
    // strip and the diagnostics. GUI.Forms orders Tab by tab_index, then
    // child order (as Windows Forms); the form puts the status strip before
    // the page area so that it docks first, so the shell sets the indices.
    (*window.gallery_command_strip).tab_index = 0U;
    (*window.gallery_sidebar).tab_index = 1U;
    (*window.gallery_content).tab_index = 2U;
    (*window.gallery_status).tab_index = 3U;
    (*window.gallery_diagnostics).tab_index = 4U;

    // The page area: each page's viewport fills it, after its 12-unit left
    // margin (the area's padding). Docked, the viewport follows the area
    // whatever the command strip above it measures; anchored to all four
    // edges from its design bounds, it kept the design's 742 units when the
    // strip, now as tall as its content, left the area shorter.
    const std::shared_ptr<gui_forms::Panel> content = window.gallery_content;
    (*content).auto_scroll = false;
    (*content).padding = Insets{.left = 12.0, .top = 0.0, .right = 0.0, .bottom = 0.0};
    for (std::size_t index = 0; index < order.size(); ++index) {
        const GalleryPageSpec& spec = *order[index].page;
        const std::string surface_id =
            std::string(surface_id_prefix) + std::string(spec.id);
        std::vector<const CatalogEntry*> demonstrated;
        for (const CatalogEntry& entry : control_catalog) {
            if (entry.gallery_page == spec.id) {
                demonstrated.push_back(&entry);
            }
        }
        // The page is a flow, laid out when its content changes: the header
        // row (title, Source and the optional catalog switch), the
        // catalog when expanded or the page's own summary when no record
        // names it, each line wrapping at the page's width, then the
        // body at its design size, unscaled. Nothing is placed by absolute
        // bounds, so a line that wraps, a larger text scale or a narrow
        // window moves what follows instead of overprinting it (sweep
        // defects D1, D2). The viewport scrolls it: a page taller or wider
        // than the viewport scrolls instead of being squeezed or cut off.
        // The viewport is itself a flow (a column holding the page), so the
        // page is laid out at the height its own flow measures, unbounded
        // by the viewport's (an automatically sized child of a plain
        // scroller is measured against the scroller's client and came out
        // no taller than it, so a page twice the viewport's height showed
        // only its top half), and the viewport's scroll extent is the
        // page's margin box.
        std::shared_ptr<FlexPanel> viewport = make_control<FlexPanel>(StableId(surface_id + ".viewport"));
        (*viewport).flex_direction = FlexDirection::column;
        (*viewport).align_items = LayoutAlignment::flex_start;
        (*viewport).auto_scroll = true;
        (*viewport).margin = Insets{};
        (*viewport).visible = index == 0U;
        (*viewport).dock = DockStyle::fill;
        std::shared_ptr<FlexPanel> page = make_control<FlexPanel>(StableId(surface_id));
        // The shell canvas is a theme class: a familiar theme shows its window face.
        static_cast<void>((*page).add_class("shell-canvas"));
        // Only the viewport scrolls. A page inside it keeps its measured
        // content, including the last line of the status strip.
        (*page).auto_scroll = false;
        (*page).margin = Insets{};
        (*page).flex_direction = FlexDirection::column;
        (*page).align_items = LayoutAlignment::flex_start;
        (*page).row_gap = pixels(4.0);
        (*viewport).add_child(page);
        // As wide as the body's design and as tall as its flow measures,
        // never shrunk to the viewport.
        (*viewport).set_item_layout(*page, fixed_item(definite(pixels(page_design_width)), SizeValue{}));

        std::shared_ptr<FlexPanel> header = make_control<FlexPanel>(StableId(surface_id + ".header"));
        (*header).margin = Insets{};
        (*header).flex_direction = FlexDirection::row;
        (*header).flex_wrap = FlexWrap::wrap;
        (*header).align_items = LayoutAlignment::center;
        (*header).column_gap = pixels(12.0);
        std::shared_ptr<Label> title = label(surface_id + ".title", std::string(spec.title),
                                             15.0, 700, "heading");
        (*title).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::control, 15.0, 700, false});
        (*title).text_wrapping = TextWrapping::word;
        (*header).add_child(title);
        (*header).set_item_layout(*title, text_line_item());
        std::shared_ptr<Button> source = make_control<Button>(StableId(surface_id + ".source"), "Source");
        (*source).accessible_name = "Show the source of " + std::string(spec.title);
        // Fix the width, but measure the height at the user's text scale.
        (*header).add_child(source);
        (*header).set_item_layout(*source, fixed_item(definite(pixels(120.0)), SizeValue{}));
        (*page).add_child(header);
        (*page).set_item_layout(*header, fixed_item(definite(pixels(page_design_width)), SizeValue{}));
        if (demonstrated.empty()) {
            std::shared_ptr<Label> summary = label(surface_id + ".summary",
                                                   std::string(spec.summary), 12.0, 400, "muted");
            (*summary).text_wrapping = TextWrapping::word;
            (*page).add_child(summary);
            (*page).set_item_layout(*summary, text_line_item());
        }
        if (!demonstrated.empty()) {
            const std::size_t count = demonstrated.size();
            const std::string caption = "Control list (" + std::to_string(count) + ")";
            const std::shared_ptr<CheckBox> toggle =
                make_control<CheckBox>(StableId(surface_id + ".show-catalog"), caption);
            (*header).add_child(toggle);
            (*header).set_item_layout(*toggle, fixed_item(SizeValue{}, SizeValue{}));
            const std::shared_ptr<FlexPanel> lines = make_control<FlexPanel>(StableId(surface_id + ".catalog"));
            (*lines).flex_direction = FlexDirection::column;
            (*lines).auto_scroll = false;
            (*lines).visible = false;
            (*lines).margin = Insets{};
            for (std::size_t line = 0U; line < demonstrated.size(); ++line) {
                const std::shared_ptr<Label> control_line = label(
                    surface_id + ".control." + std::to_string(line),
                    page_control_line(*demonstrated[line]), 11.0, 400, "muted");
                (*control_line).text_wrapping = TextWrapping::word;
                (*lines).add_child(control_line);
                (*lines).set_item_layout(*control_line, text_line_item());
            }
            (*page).add_child(lines);
            (*page).set_item_layout(*lines, fixed_item(definite(pixels(page_design_width)), SizeValue{}));
            const std::shared_ptr<PageCatalog> catalog = gui_forms::detail::make_library_shared<PageCatalog>(lines);
            (*context).components.add(catalog);
            on((*toggle).checked_changed(), *catalog, &PageCatalog::disclose);
        }
        std::shared_ptr<gui_forms::ScaledPanel> body = make_control<Surface>(
            StableId(std::string(body_id_prefix) + std::string(spec.id)),
            Size{1000.0, 660.0});
        static_cast<void>((*body).add_class("shell-canvas"));
        (*page).add_child(body);
        populate_page_body(spec.id, body, context, form_pages);
        Control::Ptr shown = body;
        // The source viewer takes the body's height, or the page's design
        // height for a flow page.
        double body_height = 660.0;
        const Control::Ptr flow = flow_page_content(*body);
        if (flow) {
            // The flow takes the body's place: as wide as the page's design,
            // as tall as it measures. The page builder kept no use of the
            // body past its mount, so the body leaves the page.
            Control::Ptr moved = (*body).remove_child((*flow).runtime_id());
            static_cast<void>((*page).remove_child((*body).runtime_id()));
            (*page).add_child(moved);
            // Positioned, so an absolute item in the flow (an inspector
            // overlay) takes the flow's padding box as its containing block.
            FlexItemLayout flow_item = fixed_item(definite(pixels(page_design_width)), SizeValue{});
            flow_item.positioning.position = PositionKind::relative;
            (*page).set_item_layout(*moved, flow_item);
            shown = moved;
        } else {
            // The body is as tall as its content (at least 660): content
            // placed below 660 was cut off with no way to reach it (sweep
            // defect D3).
            for (const Control::Ptr& child : (*body).children()) {
                const stxlib::Optional<Rect> slot = (*body).design_bounds(*child);
                const Rect placed = slot.value_or((*child).requested_bounds());
                body_height = std::max(body_height, placed.y + placed.height + 16.0);
            }
            (*body).design_size = Size{1000.0, body_height};
            (*body).set_requested_bounds({0.0, 0.0, 1000.0, body_height});
            (*page).set_item_layout(*body, fixed_item(definite(pixels(1000.0)), definite(pixels(body_height))));
        }
        // The body and its source viewer occupy the full design
        // width. The viewport owns the outside spacing. A second,
        // default margin here pushed the far edge past the column.
        (*shown).margin = Insets{};
        const std::shared_ptr<PageSourceToggle> source_toggle =
            gui_forms::detail::make_library_shared<PageSourceToggle>(surface_id, spec.id, page, shown, source, body_height);
        (*context).components.add(source_toggle);
        (*source_toggle).connect();
        // The page is built apart and attached complete, so each control
        // attaches once (the window exists before its pages).
        (*content).add_child(viewport);
        (*context).pages.push_back(viewport);
    }

    RuleSet& rules = window.rules();
    const std::shared_ptr<ShellActions> shell = gui_forms::detail::make_library_shared<ShellActions>(context, window);
    (*context).components.add(shell);
    on((*navigation).item_activated(), *shell, &ShellActions::navigation_activated);
    on(window.key_down(), *shell, &ShellActions::shell_key_down);
    arm(rules, trigger::value_changed((*(*context).compiled).model.live_motion), *context,
        &PageContext::live_motion_changed);
    (*context).live_motion = (*(*context).compiled).model.live_motion.get();
    (*context).apply_motion_policy();
    (*context).select_page(0U);
}

bool attach_gallery_window(Window& window, const ApplicationWindowHandle& handle, std::string_view stable_id) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context || !handle.active() || stable_id.empty() || (*context).main_window.active()) {
        return false;
    }
    (*context).main_window = handle;
    (*context).main_window_id = std::string(stable_id);
    gui_forms::detail::call_out_last((*context).window_attached, (*context).main_window, (*context).main_window_id);
    return true;
}

bool select_gallery_page(Window& window, std::string_view page_id) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context) {
        return false;
    }
    for (std::size_t index = 0; index < (*context).page_ids.size(); ++index) {
        if ((*context).page_ids[index] == page_id) {
            (*context).select_page(index);
            return true;
        }
    }
    return false;
}

namespace {

// The control under `control` (itself included) whose stable id is
// `stable_id`, depth first, or null.
// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 80 bytes per level
Control::Ptr find_gallery_control(const Control::Ptr& control, std::string_view stable_id) {
    if ((*control).stable_id().value() == stable_id) {
        return control;
    }
    for (const Control::Ptr& child : (*control).children()) {
        Control::Ptr found = find_gallery_control(child, stable_id);
        if (found) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

bool reveal_gallery_control(Window& window, std::string_view stable_id) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context || (*context).selected_page >= (*context).pages.size()) {
        return false;
    }
    const std::shared_ptr<ScrollableControl> viewport =
        std::dynamic_pointer_cast<ScrollableControl>((*context).pages[(*context).selected_page]);
    if (!viewport) {
        return false;
    }
    const Control::Ptr target = find_gallery_control(viewport, stable_id);
    if (!target || target == viewport) {
        return false;
    }
    // The page is a flow placed by its layout: the target's offset in the
    // viewport's content is where the layout put it in the window, from
    // the viewport's top, plus how far the viewport stands scrolled.
    const double offset = (*target).absolute_bounds().y - (*viewport).absolute_bounds().y +
                          (*viewport).scroll_position().y;
    const double target_y = std::max(0.0, offset - 8.0);
    static_cast<void>((*viewport).scroll_to({0.0, target_y}));
    const double shown_y = (*viewport).scroll_position().y;
    if (shown_y == target_y) {
        return true;
    }
    // A control near the page's end cannot come to the top: the page stops
    // at its furthest position, which still shows it.
    static_cast<void>((*viewport).scroll_to({0.0, std::numeric_limits<double>::max()}));
    const double furthest_y = (*viewport).scroll_position().y;
    static_cast<void>((*viewport).scroll_to({0.0, shown_y}));
    const bool reached = shown_y == std::min(target_y, furthest_y);
    return reached;
}

bool open_gallery_menu(Window& window, std::string_view stable_id, std::string_view item) {
    const Control::Ptr root = window.root();
    if (!root) {
        return false;
    }
    const Control::Ptr target = find_gallery_control(root, stable_id);
    if (!target) {
        return false;
    }
    const std::shared_ptr<MenuStrip> menu = std::dynamic_pointer_cast<MenuStrip>(target);
    if (menu) {
        std::size_t index = 0U;
        for (const char digit : item) {
            if (digit < '0' || digit > '9') {
                return false;
            }
            index = index * 10U + static_cast<std::size_t>(digit - '0');
        }
        const bool opened = (*menu).open(index);
        return opened;
    }
    const std::shared_ptr<ToolStrip> strip = std::dynamic_pointer_cast<ToolStrip>(target);
    if (strip) {
        const bool opened = (*strip).show_drop_down(item);
        return opened;
    }
    const std::shared_ptr<Ribbon> ribbon = std::dynamic_pointer_cast<Ribbon>(target);
    if (ribbon) {
        const bool opened = (*ribbon).show_drop_down(item);
        return opened;
    }
    return false;
}

bool check_gallery_control(Window& window, std::string_view stable_id) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context || (*context).selected_page >= (*context).pages.size()) {
        return false;
    }
    const Control::Ptr target = find_gallery_control((*context).pages[(*context).selected_page], stable_id);
    const std::shared_ptr<CheckBox> box = std::dynamic_pointer_cast<CheckBox>(target);
    if (!box) {
        return false;
    }
    (*box).checked = true;
    window.perform_layout();
    return true;
}

std::string_view selected_gallery_page(const Window& window GUI_FORMS_LIFETIMEBOUND) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context || (*context).selected_page >= (*context).page_ids.size()) {
        return {};
    }
    return (*context).page_ids[(*context).selected_page];
}

namespace {

// Window-bound runtime handlers (binding source, providers, tooltips, the
// shell Timer tick). Created once the Window exists; the page context's
// ComponentContainer owns it, so disposing the context revokes every handler.
class RuntimeActions final : public Component {
public:
    explicit RuntimeActions(std::weak_ptr<PageContext> context) noexcept
        : context_(std::move(context)) {}

    void set_persistent_tooltip_target(std::weak_ptr<Button> target) noexcept {
        persistent_ = std::move(target);
    }

    void validate_profile_name(BindingConvertEvent& event) {
        const std::string* text = std::get_if<std::string>(&event.value);
        if (text == nullptr || (*text).empty()) {
            throw std::invalid_argument("Profile name may not be empty");
        }
    }

    void update_binding_status() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context || !(*context).binding_source || !(*context).binding_status) {
            return;
        }
        const BindingSourceSnapshot snapshot = (*(*context).binding_source).snapshot();
        (*(*context).binding_status).text = "Current " + std::to_string(snapshot.position + 1) + " / " +
            std::to_string(snapshot.count) + " · " + snapshot.current_stable_id +
            " · text commits on validation · revision " + std::to_string(snapshot.revision);
    }

    // Bound value: -1 moves to the previous record, +1 to the next.
    void navigate_binding(const std::int32_t direction) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context || !(*context).binding_source) {
            return;
        }
        if (direction < 0) {
            static_cast<void>((*(*context).binding_source).move_previous());
        } else {
            static_cast<void>((*(*context).binding_source).move_next());
        }
    }

    void help_requested(HelpRequestEvent& request) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        (*(*context).status).text = "Help · " + request.help_string;
        request.handled = true;
    }

    void ribbon_help_requested(const RibbonToolTipHelpRequest& request) {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        (*(*context).status).text = "Help topic · " + request.help_topic;
    }

    void toggle_provider_error() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        if ((*(*context).error_provider).error(*(*context).provider_error_target).empty()) {
            (*(*context).error_provider).set_error(
                (*context).provider_error_target,
                "Endpoint is intentionally marked invalid for provider dogfood.");
            (*(*context).provider_error_toggle).text = "Clear";
        } else {
            (*(*context).error_provider).set_error((*context).provider_error_target, {});
            (*(*context).provider_error_toggle).text = "Restore";
        }
    }

    void timer_tick() {
        const std::shared_ptr<PageContext> context = context_.lock();
        if (!context) {
            return;
        }
        ++(*context).timer_ticks;
        const double cycle = static_cast<double>((*context).timer_ticks % 20U) / 19.0;
        (*(*context).timer_progress).value = cycle * 100.0;
        constexpr double travel = 98.0;
        const double eased = 0.5 - stxlib::math::cos(cycle * 6.283185307179586) * 0.5;
        (*(*context).timer_motion).set_design_bounds(
            *(*context).timer_motion_target, {14.0 + travel * eased, 39.0, 168.0, 34.0});
        (*(*context).timer_status).text = "Running · tick " + std::to_string((*context).timer_ticks) + " · " +
            std::to_string(static_cast<std::int32_t>((*(*context).ui_timer).interval().count())) +
            " ms · UI thread";
    }

    void show_persistent_tooltip() {
        const std::shared_ptr<PageContext> context = context_.lock();
        const std::shared_ptr<Button> target = persistent_.lock();
        if (!context || !target) {
            return;
        }
        (*(*context).tooltips).show(target, 0ms);
    }

    void show_disabled_tooltip() {
        if (const std::shared_ptr<PageContext> context = context_.lock()) {
            (*(*context).tooltips).show((*context).tooltip_disabled_target, 0ms);
        }
    }

private:
    std::weak_ptr<PageContext> context_;
    std::weak_ptr<Button> persistent_;
};

} // namespace

void initialize_gallery_runtime(Window& window) {
    const std::shared_ptr<PageContext> context = retained_page_context(window);
    if (!context) {
        throw std::logic_error("gallery runtime requires a retained context tag");
    }
    if ((*context).ui_timer) {
        return;
    }
    const std::shared_ptr<RuntimeActions> actions = gui_forms::detail::make_library_shared<RuntimeActions>(context);
    (*context).components.add(actions);

    (*context).ui_timer = gui_forms::detail::make_library_shared<Timer>(window, 250ms);
    (*context).tooltips = gui_forms::detail::make_library_shared<ToolTip>(window);
    (*context).ribbon_tooltips = gui_forms::detail::make_library_shared<RibbonToolTip>(window);
    (*context).error_provider = gui_forms::detail::make_library_shared<ErrorProvider>(window);
    (*context).help_provider = gui_forms::detail::make_library_shared<HelpProvider>(window);
    (*context).binding_source = gui_forms::detail::make_library_shared<BindingSource>(window);
    (*context).components.add((*context).ui_timer);
    (*context).components.add((*context).tooltips);
    (*context).components.add((*context).ribbon_tooltips);
    (*context).components.add((*context).error_provider);
    (*context).components.add((*context).help_provider);
    (*context).components.add((*context).binding_source);
    // Three profiles: name is text; enabled and gain take what their
    // check box and track bar write back, so they are untyped.
    const std::shared_ptr<BindingTable> profiles = gui_forms::detail::make_library_shared<BindingTable>(BindingSchema(std::vector<BindingColumn>{
        BindingColumn{"name", BindingValueKind::text},
        BindingColumn{"enabled"},
        BindingColumn{"gain"},
    }));
    (*profiles).assign(std::vector<BindingRow>{
        BindingRow{"profile.local", {std::string("Local index"), true, 28.0}},
        BindingRow{"profile.archive", {std::string("Archive review"), false, 61.0}},
        BindingRow{"profile.plugins", {std::string("Plugin surfaces"), true, 84.0}},
    });
    (*(*context).binding_source).set_provider(profiles);
    if ((*context).binding_navigator) {
        (*(*context).binding_navigator).binding_source = (*context).binding_source;
    }
    BindingOptions validated_binding;
    validated_binding.formatting_enabled = true;
    validated_binding.data_source_update_mode =
        DataSourceUpdateMode::on_validation;
    const std::shared_ptr<Binding> name_binding = (*(*context).binding_editor).data_bindings().add(
        "text", (*context).binding_source, "name", validated_binding);
    on((*name_binding).parse(), *actions, &RuntimeActions::validate_profile_name);
    BindingOptions immediate_binding;
    immediate_binding.data_source_update_mode =
        DataSourceUpdateMode::on_property_changed;
    static_cast<void>((*(*context).binding_enabled).data_bindings().add(
        "checked", (*context).binding_source, "enabled", immediate_binding));
    static_cast<void>((*(*context).binding_gain).data_bindings().add(
        "value", (*context).binding_source, "gain", immediate_binding));
    (*(*context).tooltips).initial_delay = 420ms;
    (*(*context).tooltips).reshow_delay = 90ms;
    (*(*context).tooltips).auto_pop_delay = 4000ms;
    (*(*context).tooltips).show_always = true;
    (*(*context).error_provider).blink_style = ErrorBlinkStyle::never_blink;
    (*(*context).error_provider).bind_to_data_and_errors((*context).binding_source);
    (*(*context).error_provider).set_error(
        (*context).provider_error_target,
        "Endpoint is intentionally marked invalid for provider dogfood.");
    (*(*context).help_provider).set_help_string(
        (*context).provider_error_target,
        "Enter a host and port, then clear validation after the endpoint is accepted.");
    (*(*context).help_provider).set_help_keyword(
        (*context).provider_error_target, "network.endpoint");

    const Control::Ptr hover = window.find("gallery.timing.tooltip.hover");
    const Control::Ptr keyboard = window.find("gallery.timing.tooltip.focus");
    const std::shared_ptr<gui_forms::Button> persistent = std::dynamic_pointer_cast<Button>(
        window.find("gallery.timing.tooltip.persistent"));
    (*(*context).tooltips).set_tool_tip(
        hover, "Retained hover help is delayed, cancellable, clipped to the client, and input-transparent.");
    // Tooltip text belongs to the control; the ToolTip provider is only the
    // Windows Forms way to set it.
    (*keyboard).tool_tip_text = "Keyboard focus shows the same text, below the control, without changing its accessible name.";
    (*(*context).tooltips).set_tool_tip(
        persistent, "Click to hold this tooltip open until another interaction dismisses it.");
    (*(*context).tooltips).set_tool_tip(
        (*context).tooltip_disabled_target,
        "This action is disabled because no compatible device is selected.");
    (*(*context).tooltips).set_tool_tip(
        (*context).timer_motion_target,
        "The overlay re-anchors when this retained target moves on UI Timer ticks.");
    if ((*context).navigation) {
        (*(*context).tooltips).set_tool_tip((*context).navigation, "Open a Gallery page: click it, or press Enter.");
    }

    // Enhanced tooltips on the commands page's ToolStrip items: title,
    // description and shortcut come from each item's Command; Save shows
    // its availability reason while the document is clean.
    const std::shared_ptr<ToolStrip> document_tools =
        std::dynamic_pointer_cast<ToolStrip>(window.find("gallery.commands.tool-strip"));
    if (document_tools) {
        (*(*context).ribbon_tooltips).set_item_tool_tip(document_tools, "strip.new",
                                                        {.help_topic = "gallery.commands.new"});
        (*(*context).ribbon_tooltips).set_item_tool_tip(
            document_tools, "strip.save",
            {.disabled_reason = "Nothing to save: the document has no changes.",
             .help_topic = "gallery.commands.save"});
        (*(*context).ribbon_tooltips).set_item_tool_tip(document_tools, "strip.wrap", {});
    }
    (*actions).set_persistent_tooltip_target(persistent);
    on((*(*context).binding_source).current_changed(), *actions, &RuntimeActions::update_binding_status);
    on((*(*context).binding_source).current_item_changed(), *actions,
       &RuntimeActions::update_binding_status);
    on((*(*context).binding_previous).clicked(), *actions, &RuntimeActions::navigate_binding, -1);
    on((*(*context).binding_next).clicked(), *actions, &RuntimeActions::navigate_binding, 1);
    (*actions).update_binding_status();
    on((*(*context).help_provider).help_requested(), *actions, &RuntimeActions::help_requested);
    on((*(*context).ribbon_tooltips).help_requested(), *actions, &RuntimeActions::ribbon_help_requested);
    on((*(*context).provider_error_toggle).clicked(), *actions, &RuntimeActions::toggle_provider_error);
    // The timing page's own Commands and Value drive start, stop and interval;
    // the shell keeps only the tick, since the Timer needs the Window.
    on((*(*context).ui_timer).tick(), *actions, &RuntimeActions::timer_tick);
    on((*persistent).clicked(), *actions, &RuntimeActions::show_persistent_tooltip);
    on((*(*context).tooltip_show_disabled).clicked(), *actions, &RuntimeActions::show_disabled_tooltip);
    (*context).select_page((*context).selected_page);
}

} // namespace gui_forms::gallery

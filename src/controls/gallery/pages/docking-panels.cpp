#include "pages.hpp"
#include "gui_forms/application/application.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/dock_navigator.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/scaled_group_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/docking/dock_layout/dock_layout.hpp"
#include "gui_forms/docking/types/dock_types.hpp"
#include "gui_forms/events/input_events/input_events.hpp"
#include "gui_forms/host/windowing/host_windowing.hpp"
#include "gui_forms/semantics/types/semantic_types.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "docking-panels_form.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stxlib/optional.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::gallery::pages {

namespace {

// One panel of the page: its identity, the title its caption and tab show,
// the text its row in the page's panel list shows, its kind, the edge it
// docks against when first shown, its collapse priority, and whether the
// side restrictions hold it (the Inspector: docked or auto-hidden on the
// left or the right only, never floating, tabbed or among the documents).
struct DockingPanelSpec final {
    std::string_view id{};
    std::string_view title{};
    std::string_view choice{};
    DockPanelKind kind{DockPanelKind::tool};
    DockSide side{DockSide::right};
    std::int32_t collapse_priority{};
    bool restricted{};
};

// The share of the site the left tool stack (Explorer and Outline) takes.
constexpr double left_ratio = 0.3;

// The tool panels first, then the documents; the page's panel list shows
// them in this order, so a row's index is the panel's index here.
constexpr std::array<DockingPanelSpec, 9> panel_specs{{
    {.id = "explorer", .title = "Explorer", .choice = "Explorer", .kind = DockPanelKind::tool,
     .side = DockSide::left, .collapse_priority = 2, .restricted = false},
    {.id = "outline", .title = "Outline", .choice = "Outline", .kind = DockPanelKind::tool,
     .side = DockSide::left, .collapse_priority = 2, .restricted = false},
    {.id = "properties", .title = "Properties", .choice = "Properties (may dock as a document)",
     .kind = DockPanelKind::tool, .side = DockSide::right, .collapse_priority = 1, .restricted = false},
    {.id = "output", .title = "Output", .choice = "Output", .kind = DockPanelKind::tool,
     .side = DockSide::bottom, .collapse_priority = 0, .restricted = false},
    {.id = "terminal", .title = "Terminal", .choice = "Terminal", .kind = DockPanelKind::tool,
     .side = DockSide::bottom, .collapse_priority = 0, .restricted = false},
    {.id = "timeline", .title = "Timeline", .choice = "Timeline", .kind = DockPanelKind::tool,
     .side = DockSide::top, .collapse_priority = 3, .restricted = false},
    {.id = "inspector", .title = "Inspector", .choice = "Inspector (left or right only, never floats)",
     .kind = DockPanelKind::tool, .side = DockSide::right, .collapse_priority = 4, .restricted = true},
    {.id = "main.cpp", .title = "main.cpp", .choice = "main.cpp (document)", .kind = DockPanelKind::document,
     .side = DockSide::right, .collapse_priority = 0, .restricted = false},
    {.id = "notes.md", .title = "Notes.md", .choice = "Notes.md (document)", .kind = DockPanelKind::document,
     .side = DockSide::right, .collapse_priority = 0, .restricted = false},
}};

std::string_view side_name(DockSide side) noexcept {
    switch (side) {
    case DockSide::left: return "left";
    case DockSide::top: return "top";
    case DockSide::right: return "right";
    case DockSide::bottom: return "bottom";
    }
    // A side outside the enumeration is named as none.
    return "no";
}

std::string_view refusal_layer_name(DockRefusalLayer layer) noexcept {
    switch (layer) {
    case DockRefusalLayer::model: return "model";
    case DockRefusalLayer::panel: return "panel restrictions";
    case DockRefusalLayer::group: return "group restrictions";
    case DockRefusalLayer::site: return "site restrictions";
    case DockRefusalLayer::none: return "layout";
    }
    return "layout";
}

std::string_view refusal_reason_name(DockRefusalReason reason) noexcept {
    switch (reason) {
    case DockRefusalReason::placement_not_allowed: return "placement not allowed";
    case DockRefusalReason::tabbing_not_allowed: return "tabbing not allowed";
    case DockRefusalReason::kind_mismatch: return "kind mismatch";
    case DockRefusalReason::group_not_admitted: return "group not admitted";
    case DockRefusalReason::site_refuses_kind: return "the site refuses its kind";
    case DockRefusalReason::site_refuses_group: return "the site refuses its group";
    case DockRefusalReason::not_root_level: return "not root level";
    case DockRefusalReason::not_placed: return "not placed";
    case DockRefusalReason::already_placed: return "already placed";
    case DockRefusalReason::not_auto_hidden: return "not auto-hidden";
    case DockRefusalReason::target_is_subject: return "target is the subject";
    case DockRefusalReason::unknown_node: return "unknown target";
    case DockRefusalReason::user_docking_locked: return "docking locked";
    case DockRefusalReason::none:
    case DockRefusalReason::unknown_panel:
    case DockRefusalReason::unknown_site:
    case DockRefusalReason::not_a_stack:
    case DockRefusalReason::not_a_split:
    case DockRefusalReason::invalid_ratio:
    case DockRefusalReason::invalid_frame:
    case DockRefusalReason::invalid_extent:
    case DockRefusalReason::floating_site_limit:
    case DockRefusalReason::identities_exhausted:
    case DockRefusalReason::not_in_main_site:
    case DockRefusalReason::invariant_violated: return "refused";
    }
    return "refused";
}

std::string_view close_outcome_name(DockCloseOutcome outcome) noexcept {
    switch (outcome) {
    case DockCloseOutcome::closed: return "closed";
    case DockCloseOutcome::cancelled: return "cancelled";
    case DockCloseOutcome::pending: return "waiting for an answer";
    case DockCloseOutcome::busy: return "busy";
    case DockCloseOutcome::refused: return "refused";
    }
    return "refused";
}

// The first node in `nodes` (depth first) with `stable_id`, or null. The
// result borrows from `nodes`, so the rvalue form is deleted.
const SemanticNode* find_semantic_node(const std::vector<SemanticNode>& nodes, std::string_view stable_id) {
    for (const SemanticNode& node : nodes) {
        if (node.stable_id == stable_id) {
            return &node;
        }
        const SemanticNode* const nested = find_semantic_node(node.children, stable_id);
        if (nested != nullptr) {
            return nested;
        }
    }
    return nullptr;
}
const SemanticNode* find_semantic_node(std::vector<SemanticNode>&& nodes, std::string_view stable_id) = delete;

// The first node in `nodes` with `role` and `name`, or null; borrows as
// above.
const SemanticNode* find_semantic_named(const std::vector<SemanticNode>& nodes, SemanticRole role,
                                        std::string_view name) {
    for (const SemanticNode& node : nodes) {
        if (node.role == role && node.name == name) {
            return &node;
        }
        const SemanticNode* const nested = find_semantic_named(node.children, role, name);
        if (nested != nullptr) {
            return nested;
        }
    }
    return nullptr;
}
const SemanticNode* find_semantic_named(std::vector<SemanticNode>&& nodes, SemanticRole role,
                                        std::string_view name) = delete;

// What the reachability check counted: expected and reached, for the shown
// panels, the stacks' panes and caption parts, and the splitters, with the
// titles or identities it missed.
struct ReachCount final {
    std::size_t expected{};
    std::size_t reached{};
};

struct Reachability final {
    ReachCount panels{};
    ReachCount parts{};
    ReachCount splitters{};
    std::string missing{};
};

void count_node(const SemanticSnapshot& snapshot, const std::string& stable_id, ReachCount& count,
                std::string& missing) {
    ++count.expected;
    if (find_semantic_node(snapshot.roots, stable_id) != nullptr) {
        ++count.reached;
        return;
    }
    missing += stable_id + " ";
}

std::string reach_text(const ReachCount& count) {
    const std::string text = std::to_string(count.reached) + " of " + std::to_string(count.expected);
    return text;
}

} // namespace

// Owner of the Docking panels page (GUI.Forms 1.0.7; owner, 2026-11-28:
// docking panels are a first-order capability and must be driven and
// dogfed as a Gallery item) that demo/pages/docking-panels.form describes:
// one DockWorkspace shown by a DockSite, with tool panels on all four
// sides (two tabbed groups), two documents and a restricted Inspector
// pinned out to the right edge, beside controls that drive every docking
// operation on the panel chosen in the list through the public
// DockWorkspace and DockSite operations, and report each result (a
// refusal names its layer and reason). Floating: when the program runs the
// Gallery as an application and hands over its window
// (attach_gallery_window, PageContext::window_attached), the workspace
// attaches its floating windows (DockWorkspace::attach_windows) and Float
// opens the panel in a floating window of its own, which the user moves,
// docks back (Dock back, or a double-click on its caption) and closes (its
// close button hides its panels). In a single-window run there is no
// window to attach: Float then applies the program's float edit to the
// layout alone, the floating site is saved and restored with it, and Dock
// back returns it. The reachability check walks the window's semantic
// tree, the tree the MCP automation targets by stable identity, for every
// shown panel, every stack's pane and caption parts, and every splitter.
// Every handler is a named member connected with gui_forms::on; the owner
// lives in the Gallery's ComponentContainer for exactly the Gallery
// lifetime, and only sets label text on a change (retained mode: the site
// lays itself out on layout changes).
class DockingPanelsPage final : public gui_forms::Component {
public:
    DockingPanelsPage(const std::shared_ptr<Surface>& body, const std::shared_ptr<PageContext>& context) {
        document_.initialize_component(*this);
        mount_form_children(*document_.gallery_panels_document, *body);
        build_workspace(*document_.gallery_panels_group);
        fill_subjects();
        on((*context).window_attached, *this, &DockingPanelsPage::on_window_attached);
        on((*workspace_).layout_changed(), *this, &DockingPanelsPage::on_layout);
        on((*workspace_).activation_changed(), *this, &DockingPanelsPage::on_activation);
        on((*document_.gallery_panels_subject).selection_changed(), *this, &DockingPanelsPage::on_subject);
        on((*document_.gallery_panels_dock_left).clicked(), *this, &DockingPanelsPage::on_dock_left);
        on((*document_.gallery_panels_dock_top).clicked(), *this, &DockingPanelsPage::on_dock_top);
        on((*document_.gallery_panels_dock_right).clicked(), *this, &DockingPanelsPage::on_dock_right);
        on((*document_.gallery_panels_dock_bottom).clicked(), *this, &DockingPanelsPage::on_dock_bottom);
        on((*document_.gallery_panels_tab).clicked(), *this, &DockingPanelsPage::on_tab);
        on((*document_.gallery_panels_float).clicked(), *this, &DockingPanelsPage::on_float);
        on((*document_.gallery_panels_dock_back).clicked(), *this, &DockingPanelsPage::on_dock_back);
        on((*document_.gallery_panels_as_document).clicked(), *this, &DockingPanelsPage::on_as_document);
        on((*document_.gallery_panels_auto_hide).clicked(), *this, &DockingPanelsPage::on_auto_hide);
        on((*document_.gallery_panels_flyout).clicked(), *this, &DockingPanelsPage::on_flyout);
        on((*document_.gallery_panels_hide).clicked(), *this, &DockingPanelsPage::on_hide);
        on((*document_.gallery_panels_close).clicked(), *this, &DockingPanelsPage::on_close);
        on((*document_.gallery_panels_reopen).clicked(), *this, &DockingPanelsPage::on_reopen);
        on((*document_.gallery_panels_activate).clicked(), *this, &DockingPanelsPage::on_activate);
        on((*document_.gallery_panels_narrow).clicked(), *this, &DockingPanelsPage::on_narrow);
        on((*document_.gallery_panels_widen).clicked(), *this, &DockingPanelsPage::on_widen);
        on((*document_.gallery_panels_save).clicked(), *this, &DockingPanelsPage::on_save);
        on((*document_.gallery_panels_restore).clicked(), *this, &DockingPanelsPage::on_restore);
        on((*document_.gallery_panels_reset).clicked(), *this, &DockingPanelsPage::on_reset);
        on((*document_.gallery_panels_menu).clicked(), *this, &DockingPanelsPage::on_menu);
        on((*document_.gallery_panels_navigator).clicked(), *this, &DockingPanelsPage::on_navigator);
        on((*document_.gallery_panels_reach).clicked(), *this, &DockingPanelsPage::on_reach);
        on((*document_.gallery_panels_maximize).checked_changed(), *this, &DockingPanelsPage::on_maximize);
        show_placement();
    }

private:
    // Registers the panels, then shows them: Explorer with Outline tabbed
    // into it on the left, Properties on the right, Output with Terminal
    // tabbed into it at the bottom, Timeline across the top, the two
    // documents, and the Inspector docked on the right and pinned out to
    // the right edge (its flyout). Each group opens on its first tab. The
    // site is placed first in the group, ahead of the document's controls,
    // and the layout as built is kept for Reset.
    void build_workspace(ScaledGroupBox& group) {
        workspace_ = std::make_unique<DockWorkspace>("gallery.panels.workspace");
        const Delegate<DockPanelCreation&> factory =
            Delegate<DockPanelCreation&>::bind<DockingPanelsPage, &DockingPanelsPage::make_panel>(*this);
        for (const DockingPanelSpec& spec : panel_specs) {
            DockPanelRegistration registration{};
            registration.descriptor.id = DockPanelId(std::string(spec.id));
            registration.descriptor.kind = spec.kind;
            registration.descriptor.default_placement.side = spec.side;
            // The left stack is wide enough for its two tabs: an
            // overflowing strip's scroll and list buttons stand 16 units
            // wide side by side, under the target-size minimum.
            registration.descriptor.default_placement.ratio = spec.side == DockSide::left ? left_ratio : 0.24;
            registration.descriptor.collapse_priority = spec.collapse_priority;
            const bool document = spec.kind == DockPanelKind::document;
            registration.descriptor.minimum_size = document ? Size{150.0, 80.0} : Size{96.0, 56.0};
            registration.descriptor.dock_as_document = spec.id == "properties";
            if (spec.restricted) {
                registration.descriptor.allowed.top = false;
                registration.descriptor.allowed.bottom = false;
                registration.descriptor.allowed.floating = false;
                registration.descriptor.allowed.tabbed = false;
                registration.descriptor.allowed.document_area = false;
            }
            registration.title = std::string(spec.title);
            registration.factory = factory;
            static_cast<void>((*workspace_).register_panel(registration));
        }
        // Each status hint kind on a tab (gui-study item 30): a count on
        // Output, a state on Terminal, attention on the pinned Inspector's
        // side tab and a modified mark on notes.md. The panels' content owns
        // them; the tabs only show them.
        static_cast<void>((*workspace_).set_panel_status(
            DockPanelId("output"), PageStatus{.kind = PageStatusKind::count, .count = 3U, .text = "errors"}));
        static_cast<void>((*workspace_).set_panel_status(
            DockPanelId("terminal"), PageStatus{.kind = PageStatusKind::state, .count = 0U, .text = "Running"}));
        static_cast<void>((*workspace_).set_panel_status(
            DockPanelId("inspector"), PageStatus{.kind = PageStatusKind::attention, .count = 0U, .text = {}}));
        static_cast<void>((*workspace_).set_panel_modified(DockPanelId("notes.md"), true));
        show("main.cpp");
        show("notes.md");
        show("explorer");
        tab_into("outline", "explorer");
        show("properties");
        show("output");
        tab_into("terminal", "output");
        show("timeline");
        show("inspector");
        DockTransaction pinned{};
        const DockNodeId inspector_stack = (*workspace_).layout().locate(DockPanelId("inspector")).stack;
        pinned.edits.push_back(DockEdit::auto_hide(DockSubject::of_stack(inspector_stack), DockSide::right, 180.0));
        static_cast<void>((*workspace_).apply(pinned));
        DockTransaction first_tabs{};
        first_tabs.edits.push_back(DockEdit::select(DockPanelId("explorer")));
        first_tabs.edits.push_back(DockEdit::select(DockPanelId("output")));
        first_tabs.edits.push_back(DockEdit::select(DockPanelId("main.cpp")));
        static_cast<void>((*workspace_).apply(first_tabs));
        site_ = make_control<DockSite>(StableId("gallery.panels.site"), *workspace_);
        (*site_).accessible_name = "Docking panels";
        insert_before(group, site_, {18.0, 36.0, 600.0, 504.0}, *document_.gallery_panels_keys);
        const DockLayoutWriteResult written = (*workspace_).save_layout();
        if (written) {
            initial_ = written.text;
        }
    }

    void show(std::string_view panel) {
        static_cast<void>((*workspace_).show_panel(DockPanelId(std::string(panel))));
    }

    // Shows `panel` and docks it as a tab of the stack holding `beside`.
    void tab_into(std::string_view panel, std::string_view beside) {
        show(panel);
        DockTransaction tabbed{};
        const DockNodeId stack = (*workspace_).layout().locate(DockPanelId(std::string(beside))).stack;
        tabbed.edits.push_back(DockEdit::dock_into(DockSubject::of_panel(DockPanelId(std::string(panel))), stack));
        static_cast<void>((*workspace_).apply(tabbed));
    }

    void fill_subjects() {
        std::vector<std::string> rows{};
        rows.reserve(panel_specs.size());
        for (const DockingPanelSpec& spec : panel_specs) {
            rows.push_back(std::string(spec.choice));
        }
        (*document_.gallery_panels_subject).items = std::move(rows);
        (*document_.gallery_panels_subject).select_index(0U);
    }

    // The page's factory: a panel's control, made the first time it shows:
    // its title and a field named by it, so that every panel holds a
    // focusable control for the keys and the reachability check.
    void make_panel(DockPanelCreation& creation) {
        const std::string title = (*workspace_).panel_title(creation.panel);
        std::shared_ptr<Panel> content =
            make_control<Panel>(StableId("gallery.panels.content." + creation.panel.value));
        std::shared_ptr<Label> copy = label("gallery.panels.copy." + creation.panel.value, title, 11.0, 400, "ink");
        (*copy).set_requested_bounds({8.0, 8.0, 80.0, 20.0});
        (*content).add_child(copy);
        std::shared_ptr<TextBox> field =
            make_control<TextBox>(StableId("gallery.panels.field." + creation.panel.value));
        (*field).accessible_name = title;
        (*field).set_requested_bounds({8.0, 30.0, 80.0, 22.0});
        (*content).add_child(field);
        creation.content = content;
    }

    // The panel chosen in the list, or null when no row is selected.
    [[nodiscard]] const DockingPanelSpec* subject() const {
        const stxlib::Optional<std::size_t> selected = (*document_.gallery_panels_subject).selected_index();
        if (selected.absent() || *selected.value() >= panel_specs.size()) {
            return nullptr;
        }
        const DockingPanelSpec* const spec = &panel_specs[*selected.value()];
        return spec;
    }

    [[nodiscard]] DockPanelId subject_id(const DockingPanelSpec& spec) const {
        DockPanelId panel(std::string(spec.id));
        return panel;
    }

    // Where the chosen panel is, in words.
    [[nodiscard]] std::string placement_text(const DockingPanelSpec& spec) const {
        const DockLayout& layout = (*workspace_).layout();
        const DockPanelLocation location = layout.locate(subject_id(spec));
        std::string text = std::string(spec.title) + ": ";
        if (location.placement == DockPlacementKind::docked) {
            const DockNode* const stack = layout.find_node(location.stack);
            const bool among_documents = stack != nullptr && (*stack).kind == DockNodeKind::document_stack;
            const std::size_t tabs = stack != nullptr ? (*stack).panels.size() : 0U;
            text += among_documents ? "docked among the documents" : "docked";
            if (tabs > 1U) {
                text += ", one of " + std::to_string(tabs) + " tabs";
            }
            return text;
        }
        if (location.placement == DockPlacementKind::auto_hidden) {
            DockSide edge = DockSide::left;
            for (const DockAutoHideEntry& entry : layout.state().auto_hidden) {
                if (entry.stack == location.stack) {
                    edge = entry.edge;
                }
            }
            text += "auto-hidden on the " + std::string(side_name(edge)) + " edge";
            return text;
        }
        if (location.placement == DockPlacementKind::floating) {
            text += "floating in site " + std::to_string(location.site.value);
            text += (*workspace_).floating_window(location.site).active() ? ", in its own window"
                                                                           : " (no window in a single-window run)";
            return text;
        }
        if (location.placement == DockPlacementKind::hidden) {
            text += "hidden, its place kept";
            return text;
        }
        text += "closed";
        return text;
    }

    void show_placement() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        (*document_.gallery_panels_placement).text = placement_text(*spec);
    }

    void report(std::string_view action, const DockingPanelSpec& spec, const DockTransactionResult& result) {
        std::string text = std::string(action) + ": " + std::string(spec.title);
        if (result.applied) {
            text += ", done";
        } else {
            text += " refused (" + std::string(refusal_layer_name(result.refusal.layer)) + ": " +
                    std::string(refusal_reason_name(result.refusal.reason)) + ")";
        }
        (*document_.gallery_panels_result).text = text;
    }

    void report_command(std::string_view action, const DockingPanelSpec& spec, bool ran) {
        std::string text = std::string(action) + ": " + std::string(spec.title);
        text += ran ? ", done" : " is not available here";
        (*document_.gallery_panels_result).text = text;
    }

    // A user edit on the chosen panel, as a drop or the position menu
    // makes it, so that the restrictions and the docking lock apply.
    void apply_user_edit(std::string_view action, const DockingPanelSpec& spec, DockEdit edit) {
        DockTransaction transaction{};
        transaction.origin = DockEditOrigin::user;
        transaction.edits.push_back(std::move(edit));
        const DockTransactionResult result = (*workspace_).apply(transaction);
        report(action, spec, result);
    }

    void dock_to(DockSide side, std::string_view action) {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        apply_user_edit(action, *spec, DockEdit::dock_at_edge(DockSubject::of_panel(subject_id(*spec)), side, 0.24));
    }

    void on_dock_left() { dock_to(DockSide::left, "Dock left"); }
    void on_dock_top() { dock_to(DockSide::top, "Dock top"); }
    void on_dock_right() { dock_to(DockSide::right, "Dock right"); }
    void on_dock_bottom() { dock_to(DockSide::bottom, "Dock bottom"); }

    void on_tab() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const DockPanelLocation explorer = (*workspace_).layout().locate(DockPanelId("explorer"));
        if (explorer.placement != DockPlacementKind::docked) {
            (*document_.gallery_panels_result).text = "Tab into Explorer: Explorer is not docked";
            return;
        }
        apply_user_edit("Tab into Explorer", *spec,
                        DockEdit::dock_into(DockSubject::of_panel(subject_id(*spec)), explorer.stack));
    }

    // With the run's windows attached, the user's Float: the panel opens in
    // a floating window 160 by 140 units into the Gallery window, 320 by
    // 240, as the restrictions allow (DockWorkspace::float_subject). In a
    // single-window run, the program's float edit: the layout alone gains a
    // floating site, saved and restored with it.
    void on_float() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        if ((*workspace_).windows_attached()) {
            const HostWindowFrameResult main = (*workspace_).main_window().frame();
            const Point origin = main.status.accepted() ? Point{main.frame.content.x, main.frame.content.y} : Point{};
            const DockTransactionResult floated = (*workspace_).float_subject(
                DockSubject::of_panel(subject_id(*spec)), Rect{origin.x + 160.0, origin.y + 140.0, 320.0, 240.0});
            report("Float", *spec, floated);
            if (floated.applied) {
                (*document_.gallery_panels_result).text = "Float: " + std::string((*spec).title) +
                                                          " floats in its own window; move it, dock it back or close it";
            }
            return;
        }
        DockTransaction transaction{};
        transaction.edits.push_back(
            DockEdit::float_subject(DockSubject::of_panel(subject_id(*spec)), Rect{160.0, 140.0, 320.0, 240.0},
                                    std::string{}));
        const DockTransactionResult result = (*workspace_).apply(transaction);
        report("Float", *spec, result);
        if (result.applied) {
            (*document_.gallery_panels_result).text =
                "Float: " + std::string((*spec).title) + " floats in the layout; a single-window run opens no window";
        }
    }

    // The position menu's Dock where it applies: an auto-hidden panel's
    // stack returns where it stood, and a tool panel standing among the
    // documents returns to the tool stacks. Any other panel (a floating
    // one) docks back where it was docked last (DockWorkspace::dock_back).
    void on_dock_back() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const DockPanelId panel = subject_id(*spec);
        if ((*site_).position_command_enabled(panel, DockPositionCommand::dock)) {
            const bool ran = (*site_).run_position_command(panel, DockPositionCommand::dock);
            report_command("Dock back", *spec, ran);
            return;
        }
        const DockTransactionResult result = (*workspace_).dock_back(DockSubject::of_panel(panel));
        report("Dock back", *spec, result);
    }

    void run_command(std::string_view action, DockPositionCommand command) {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const DockPanelId panel = subject_id(*spec);
        const bool ran = (*site_).position_command_enabled(panel, command) &&
                         (*site_).run_position_command(panel, command);
        report_command(action, *spec, ran);
    }

    void on_as_document() { run_command("Dock as document", DockPositionCommand::dock_as_document); }
    void on_auto_hide() { run_command("Auto-hide", DockPositionCommand::auto_hide); }

    void on_flyout() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const bool opened = (*site_).open_flyout(subject_id(*spec), DockFlyoutCause::programmatic);
        report_command("Open flyout", *spec, opened);
    }

    void on_hide() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        report("Hide", *spec, (*workspace_).hide_panel(subject_id(*spec)));
    }

    // The user's close: a document is asked about (no handler here, so it
    // closes), a tool panel closes at once and keeps its place.
    void on_close() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const DockCloseOutcome outcome = (*workspace_).request_close(subject_id(*spec));
        (*document_.gallery_panels_result).text =
            "Close: " + std::string((*spec).title) + ", " + std::string(close_outcome_name(outcome));
    }

    void on_reopen() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        report("Reopen", *spec, (*workspace_).show_panel(subject_id(*spec)));
    }

    void on_activate() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const bool activated = (*workspace_).activate_panel(subject_id(*spec));
        report_command("Activate", *spec, activated);
    }

    // The splitter nearest the chosen panel: the seam of the first split
    // above its stack, or none (an auto-hidden, floating or hidden panel).
    [[nodiscard]] stxlib::Optional<std::size_t> splitter_of(const DockingPanelSpec& spec) const {
        const DockLayout& layout = (*workspace_).layout();
        const DockPanelLocation location = layout.locate(subject_id(spec));
        if (location.placement != DockPlacementKind::docked) {
            return stxlib::Optional<std::size_t>::none();
        }
        DockNodeId node = location.stack;
        DockNodeId split{};
        for (std::size_t depth = 0U; depth < dock_maximum_depth; ++depth) {
            const DockNode* const current = layout.find_node(node);
            if (current == nullptr || (*current).parent == DockNodeId{}) {
                break;
            }
            const DockNode* const parent = layout.find_node((*current).parent);
            if (parent == nullptr) {
                break;
            }
            if ((*parent).kind == DockNodeKind::split) {
                split = (*parent).id;
                break;
            }
            node = (*parent).id;
        }
        if (split == DockNodeId{}) {
            return stxlib::Optional<std::size_t>::none();
        }
        const std::vector<DockSite::Seam> seams = (*site_).realized_seams();
        for (std::size_t index = 0U; index < seams.size(); ++index) {
            if (seams[index].split == split) {
                return stxlib::Optional<std::size_t>::of(index);
            }
        }
        return stxlib::Optional<std::size_t>::none();
    }

    void move_splitter(std::string_view action, double delta) {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const stxlib::Optional<std::size_t> seam = splitter_of(*spec);
        if (seam.absent()) {
            (*document_.gallery_panels_result).text =
                std::string(action) + ": " + std::string((*spec).title) + " has no splitter now";
            return;
        }
        const bool moved = (*site_).move_seam(*seam.value(), delta);
        const std::vector<DockSite::Seam> seams = (*site_).realized_seams();
        double ratio = 0.0;
        if (*seam.value() < seams.size()) {
            const DockNode* const split = (*workspace_).layout().find_node(seams[*seam.value()].split);
            if (split != nullptr) {
                ratio = (*split).ratio;
            }
        }
        std::array<char, 16> share{};
        // snprintf terminates the text even when it cuts it; a cut label is harmless here.
        static_cast<void>(std::snprintf(share.data(), share.size(), "%.2f", ratio));
        std::string text = std::string(action) + ": " + std::string((*spec).title) + "'s splitter ";
        text += moved ? "moved, its split at " : "stays, its split at ";
        text += share.data();
        (*document_.gallery_panels_result).text = text;
    }

    void on_narrow() { move_splitter("Splitter -24", -24.0); }
    void on_widen() { move_splitter("Splitter +24", 24.0); }

    void on_save() {
        const DockLayoutWriteResult written = (*workspace_).save_layout();
        if (!written) {
            (*document_.gallery_panels_result).text = "Save layout: the layout could not be written";
            return;
        }
        saved_ = written.text;
        (*document_.gallery_panels_restore).enabled = true;
        (*document_.gallery_panels_result).text =
            "Save layout: " + std::to_string(saved_.size()) + " bytes of layout XML kept";
    }

    void report_restore(std::string_view action, const DockRestoreResult& result) {
        const bool restored = result.status == DockRestoreStatus::restored;
        std::string text = std::string(action) + (restored ? ": layout restored" : ": layout kept");
        text += ", " + std::to_string(result.diagnostics.size()) + " diagnostics";
        (*document_.gallery_panels_result).text = text;
    }

    void on_restore() {
        if (saved_.empty()) {
            return;
        }
        report_restore("Restore layout", (*workspace_).load_layout(saved_));
    }

    void on_reset() {
        if (initial_.empty()) {
            return;
        }
        (*document_.gallery_panels_maximize).checked = false;
        report_restore("Reset layout", (*workspace_).load_layout(initial_));
    }

    void on_menu() {
        const DockingPanelSpec* const spec = subject();
        if (spec == nullptr) {
            return;
        }
        const bool opened = (*site_).show_position_menu(subject_id(*spec), MenuOpenMode::keyboard);
        report_command("Position menu", *spec, opened);
    }

    // The documents' navigator, its next row current; Enter chooses.
    void on_navigator() {
        const bool opened = (*site_).open_navigator(DockNavigatorList::documents, 1, Modifier::none);
        (*document_.gallery_panels_result).text = opened ? "Navigator: open, Enter chooses" : "Navigator: nothing to show";
    }

    void on_maximize(bool maximized) { (*site_).set_document_area_maximized(maximized); }

    // Walks the window's semantic tree, as the MCP automation reads it, for
    // every shown panel (a tab or pane named by its title), every realized
    // stack's pane and the caption parts it shows (menu, pin, close), and
    // every splitter, by the identities the site publishes.
    void on_reach() {
        Window* const window = (*site_).attached_window();
        if (window == nullptr) {
            (*document_.gallery_panels_reachability).text = "Reachability: the site is in no window";
            return;
        }
        const SemanticSnapshot snapshot = (*window).semantic_snapshot();
        Reachability found{};
        const DockLayout& layout = (*workspace_).layout();
        for (const DockingPanelSpec& spec : panel_specs) {
            const DockPlacementKind placement = layout.locate(subject_id(spec)).placement;
            if (placement != DockPlacementKind::docked && placement != DockPlacementKind::auto_hidden) {
                continue;
            }
            ++found.panels.expected;
            const bool tab = find_semantic_named(snapshot.roots, SemanticRole::tab, spec.title) != nullptr;
            const bool pane = find_semantic_named(snapshot.roots, SemanticRole::pane, spec.title) != nullptr;
            if (tab || pane) {
                ++found.panels.reached;
            } else {
                found.missing += std::string(spec.title) + " ";
            }
        }
        for (const DockSite::Stack& stack : (*site_).realized_stack_items()) {
            count_node(snapshot, stack.stable_id, found.parts, found.missing);
            if (stack.parts.caption_menu.present) {
                count_node(snapshot, stack.stable_id + ".menu", found.parts, found.missing);
            }
            if (stack.parts.caption_pin.present) {
                count_node(snapshot, stack.stable_id + ".pin", found.parts, found.missing);
            }
            if (stack.parts.caption_close.present) {
                count_node(snapshot, stack.stable_id + ".close", found.parts, found.missing);
            }
        }
        for (const DockSite::Seam& seam : (*site_).realized_seams()) {
            count_node(snapshot, seam.stable_id, found.splitters, found.missing);
        }
        std::string text = "MCP reaches " + reach_text(found.panels) + " shown panels, " + reach_text(found.parts) +
                           " panes and caption parts, " + reach_text(found.splitters) + " splitters";
        if (!found.missing.empty()) {
            text += "; missing: " + found.missing;
        }
        (*document_.gallery_panels_reachability).text = text;
    }

    // The program runs the Gallery as an application and handed over its
    // window: floating windows open from now on, and any floating site the
    // layout holds opens its window at once.
    void on_window_attached(const ApplicationWindowHandle& window, std::string_view stable_id) {
        if (!(*workspace_).attach_windows(window, std::string(stable_id))) {
            return;
        }
        (*document_.gallery_panels_result).text = "Floating windows attached: Float opens a window";
        show_placement();
    }

    void on_layout(const DockLayoutChange&) { show_placement(); }
    void on_activation(const DockActivationChange&) { show_placement(); }
    void on_subject(const ListSelectionChange&) { show_placement(); }

    // Destroying the workspace unbinds the site, so the control tree may
    // outlive the page owner.
    std::unique_ptr<DockWorkspace> workspace_;
    std::shared_ptr<DockSite> site_;
    DockingPanelsDocument<DockingPanelsPage> document_{};
    // The layout as built (Reset) and as last saved (Restore), as layout
    // XML (DockLayout::write_xml).
    std::string initial_{};
    std::string saved_{};
};

void add_docking_panels(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<DockingPanelsPage>(page, context));
}

} // namespace gui_forms::gallery::pages

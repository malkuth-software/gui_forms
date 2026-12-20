#include "demo_parts.hpp"
#include "pages.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/controls/check_box.hpp"
#include "gui_forms/controls/date_time_picker.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/dock_workspace_values.hpp"
#include "gui_forms/controls/drawing_surface.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/controls/master_detail_view.hpp"
#include "gui_forms/controls/month_calendar.hpp"
#include "gui_forms/controls/numeric_up_down.hpp"
#include "gui_forms/controls/property_list.hpp"
#include "gui_forms/controls/ribbon.hpp"
#include "gui_forms/controls/ribbon_gallery.hpp"
#include "gui_forms/controls/split_container.hpp"
#include "gui_forms/controls/tool_strip.hpp"
#include "gui_forms/controls/tree_list_view.hpp"
#include "gui_forms/controls/tree_view.hpp"
#include "gui_forms/controls/v_scroll_bar.hpp"
#include "gui_forms/diagnostics/hit_areas/hit_areas.hpp"
#include "gui_forms/docking/dock_layout/dock_layout.hpp"
#include "gui_forms/docking/types/dock_types.hpp"
#include "gui_forms/inspection/inspection_types.hpp"
#include "gui_forms/inspection/property_row_spec/property_row_spec.hpp"
#include "gui_forms/semantics/guidelines/window_guidelines.hpp"
#include "gui_forms/window.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The Hit areas page (owner, 2026-12-15): the parts that take presses
// outside what they draw, and the parts too small for a finger, each where a
// person meets it in a mail window, at its default size, so the owner can
// judge them case by case in practical use. The window: a Ribbon (small
// buttons three rows high, and a Quick steps RibbonGallery whose up, down
// and more buttons stack at the theme's pitch, 16 by 22 without a rule) over a
// DockSite whose document area holds eight tabs (its PageStrip overflows and
// shows its scroll and list buttons); the Inbox document is a ToolStrip too
// narrow for its buttons (its overflow chevron shows) over a
// MasterDetailView of a details ListView and the message, with a
// VScrollBar, the list showing its built-in scroll bar and its 16 by 16
// arrows; Folders is a TreeView; Properties a PropertyList with groups
// and an expandable row; Tasks a TreeListView; Calendar a SplitContainer of
// a MonthCalendar and a DateTimePicker with its check box and a
// NumericUpDown. Not shown: window-manager resize grips (the Gallery's page
// lies inside its window, not on a SurfaceDesk) and MDI caption buttons (a
// window's document area cannot sit inside a page; the DockSite's caption
// buttons, the same 16 by 16 a unit apart, stand in).
//
// Three toggles over the window, each a setting the next settle applies:
// - "Hit only what is drawn": the window's hit slop off
//   (SurfaceRoot::set_hit_slop), on again when cleared;
// - "Outline hit areas": each slop part's drawn box (blue) and hit box
//   (orange), from collect_hit_areas;
// - "Outline touch regions": each small target's owned padding, its box
//   grown by max(4, (24 - size) / 2) on each axis (faint violet), and the
//   region the touch selection assigns it (select_touch_target with
//   touch_scorer, laid out by assign_hit_regions through
//   lay_out_touch_targets): violet where it meets the touch minimum, red
//   where the touch_target_size guideline fails it.
// The outlines are drawn on a DrawingSurface opened as the window's overlay,
// input transparent, so drawing them never invalidates the controls. They
// are collected again on a posted turn after any change that moves a part
// (a resize, a seam or column drag, an expansion, a scroll), never per
// pointer event and never inside a layout or paint.
namespace gui_forms::gallery::pages {
namespace {

constexpr Color drawn_outline = Color::rgba(39, 116, 184);
constexpr Color hit_outline = Color::rgba(211, 121, 42);
constexpr Color touch_outline = Color::rgba(116, 82, 153);
constexpr Color touch_padding_outline = Color::rgba(116, 82, 153, 90);
constexpr Color touch_short_outline = Color::rgba(196, 40, 70);
// What the overlay draws, shared with its paint callback.
struct OutlineState final {
    std::vector<HitArea> areas{};
    std::vector<TouchTargetRegion> touch{};
    bool show_hits{};
    bool show_touch{};
};

class OutlinePaint final {
public:
    explicit OutlinePaint(std::shared_ptr<const OutlineState> state) : state_(std::move(state)) {}

    void operator()(Painter& painter, Rect bounds, Rect damage) const {
        static_cast<void>(bounds);
        static_cast<void>(damage);
        const OutlineState& state = *state_;
        if (state.show_hits) {
            for (const HitArea& area : state.areas) {
                painter.stroke_rect(area.hit, hit_outline, 1.0);
                painter.stroke_rect(area.drawn, drawn_outline, 1.0);
            }
        }
        if (state.show_touch) {
            for (const TouchTargetRegion& target : state.touch) {
                painter.stroke_rect(target.region.padded, touch_padding_outline, 1.0);
                const Color assigned = target.meets_minimum ? touch_outline : touch_short_outline;
                painter.stroke_rect(target.region.effective, assigned, 1.5);
            }
        }
    }

private:
    std::shared_ptr<const OutlineState> state_;
};

// The touch regions over `area` (window units): each small pointer
// target of the window's semantic snapshot that `area` shows, as the touch
// selection lays it out (lay_out_touch_targets, the same layout the
// touch_target_size guideline judges).
void collect_touch_regions(Window& window, Rect area, std::vector<TouchTargetRegion>& shown) {
    std::vector<TouchTargetRegion> regions;
    lay_out_touch_targets(window.semantic_snapshot(), regions);
    for (const TouchTargetRegion& region : regions) {
        const Rect overlap = Rect::intersection(region.drawn, area);
        const bool inside = overlap.width > 0.0 && overlap.height > 0.0;
        if (inside && region.region.kind == HitRegionKind::small) {
            shown.push_back(region);
        }
    }
}

// The refresh's state, kept by the page and observed by its posted turn.
struct OutlineRefresh final {
    std::weak_ptr<Control> window_area{};
    std::weak_ptr<Control> page_body{};
    std::shared_ptr<DrawingSurface> overlay{};
    std::shared_ptr<OutlineState> outlines{};
    OverlayToken token{};
    bool pending{};

    // Collects the outlines again and draws the overlay: opened over the
    // window while an outline toggle is on, its outlines cleared while none
    // is.
    void run() {
        pending = false;
        const Control::Ptr area = window_area.lock();
        const Control::Ptr body = page_body.lock();
        if (!area || !body) {
            return;
        }
        const BorrowedPointer<Window> window = (*body).attached_window();
        (*outlines).areas.clear();
        (*outlines).touch.clear();
        const bool shown = (*outlines).show_hits || (*outlines).show_touch;
        if (shown && window != nullptr) {
            if ((*outlines).show_hits) {
                collect_hit_areas(*area, (*outlines).areas);
            }
            if ((*outlines).show_touch) {
                collect_touch_regions(*window, (*area).absolute_bounds(), (*outlines).touch);
            }
            const Size client = (*window).client_size();
            (*overlay).set_requested_bounds({0.0, 0.0, client.width, client.height});
            if (!token.connected()) {
                OverlayOptions options{};
                options.require_enabled_owner = false;
                options.transient = true;
                token = (*window).open_overlay(body, overlay, options);
            }
        }
        (*overlay).invalidate(Dirty::paint);
    }
};

// The posted turn: one refresh, whatever asked for it.
class RunOutlineRefresh final {
public:
    explicit RunOutlineRefresh(std::weak_ptr<OutlineRefresh> refresh) : refresh_(std::move(refresh)) {}

    void operator()() const {
        const std::shared_ptr<OutlineRefresh> live = refresh_.lock();
        if (live) {
            (*live).run();
        }
    }

private:
    std::weak_ptr<OutlineRefresh> refresh_;
};

// The mail fixture.
struct Message final {
    std::string_view from;
    std::string_view subject;
    std::string_view received;
    std::string_view size;
};

constexpr std::array<Message, 20> inbox{{
    {"Priya Raman", "Q1 planning: draft agenda", "Mon 09:12", "18 KB"},
    {"Facilities", "Badge readers offline Tuesday", "Mon 08:40", "6 KB"},
    {"Tomás Ortega", "Re: vendor contract redlines", "Sun 21:03", "142 KB"},
    {"Build bot", "Nightly: 3 tests failed", "Sun 02:15", "9 KB"},
    {"Ana Lindqvist", "Offsite: venue shortlist", "Fri 16:47", "1.2 MB"},
    {"Payroll", "December statement available", "Fri 11:30", "4 KB"},
    {"Kenji Watanabe", "Design review notes", "Fri 10:05", "36 KB"},
    {"Priya Raman", "Budget 2027 v3", "Thu 18:22", "88 KB"},
    {"IT Service Desk", "Ticket 48213 resolved", "Thu 14:09", "5 KB"},
    {"Marta Kowalska", "Travel: Lisbon itinerary", "Thu 09:55", "210 KB"},
    {"Newsletter", "This week in engineering", "Wed 07:00", "64 KB"},
    {"Tomás Ortega", "Signed NDA attached", "Tue 15:31", "312 KB"},
    {"Calendar", "Accepted: 1:1 with Ana", "Tue 12:00", "3 KB"},
    {"Kenji Watanabe", "Prototype build 0.9", "Mon 17:44", "7 KB"},
    {"Ana Lindqvist", "Re: offsite dates", "Mon 16:02", "11 KB"},
    {"Security", "Password expires in 7 days", "Mon 09:00", "4 KB"},
    {"Marta Kowalska", "Receipts for November", "Sun 19:20", "540 KB"},
    {"Build bot", "Release 4.2 tagged", "Sun 03:41", "8 KB"},
    {"Priya Raman", "Fwd: customer escalation", "Sat 12:15", "27 KB"},
    {"HR", "Holiday schedule", "Fri 08:30", "15 KB"},
}};

constexpr std::array<std::string_view, 8> document_ids{"inbox",   "sent",   "drafts",  "report",
                                                       "budget",  "travel", "offsite", "contract"};
constexpr std::array<std::string_view, 8> document_titles{
    "Inbox",          "Sent Items",      "Drafts",           "Quarterly report.docx",
    "Budget 2027.xlsx", "Travel plans", "Team offsite notes", "Vendor contract.pdf"};

class HitAreasPage final : public gui_forms::Component {
public:
    explicit HitAreasPage(const std::shared_ptr<Surface>& body) : body_(body) {}

    void build() {
        Surface& body = *body_;
        add_page_heading(body, "hit-areas", "HIT AREAS",
                         "A mail window whose small parts can be tried as they are and as drawn: seams, column "
                         "dividers, expanders and a date field's check box, and the parts a finger finds small.");
        build_toggles(body);
        build_ribbon(body);
        build_workspace(body);
        build_overlay();
    }

    // Subscribes; call once the page is shared.
    void connect() {
        on((*visible_only_).checked_changed(), *this, &HitAreasPage::on_visible_only);
        on((*show_hits_).checked_changed(), *this, &HitAreasPage::on_show_hits);
        on((*show_touch_).checked_changed(), *this, &HitAreasPage::on_show_touch);
        on((*window_area_).arranged_bounds_changed(), *this, &HitAreasPage::request_refresh);
        for (const Control::Ptr& moving : moving_) {
            on((*moving).arranged_bounds_changed(), *this, &HitAreasPage::request_refresh);
        }
    }

private:
    // -- toggles -------------------------------------------------------------
    void build_toggles(Surface& body) {
        visible_only_ = make_control<CheckBox>(StableId("gallery.hit-areas.visible-only"), "Hit only what is drawn");
        body.add_at(visible_only_, {24.0, 86.0, 200.0, 24.0});
        show_hits_ = make_control<CheckBox>(StableId("gallery.hit-areas.show-hits"), "Outline hit areas");
        body.add_at(show_hits_, {236.0, 86.0, 170.0, 24.0});
        show_touch_ = make_control<CheckBox>(StableId("gallery.hit-areas.show-touch"), "Outline touch regions");
        body.add_at(show_touch_, {418.0, 86.0, 190.0, 24.0});
        legend_ = label("gallery.hit-areas.legend",
                        "Blue drawn · orange takes a click · violet touch region (red: short) · faint: padding", 11.0, 400,
                        "muted");
        body.add_at(legend_, {620.0, 88.0, 356.0, 22.0});
    }

    // -- ribbon --------------------------------------------------------------
    [[nodiscard]] std::shared_ptr<Command> command(std::string_view id, std::string_view text) {
        std::shared_ptr<Command> made =
            gui_forms::detail::make_library_shared<Command>("gallery.hit-areas." + std::string(id), std::string(text));
        commands_.push_back(made);
        return made;
    }

    [[nodiscard]] RibbonCommandSpec large_command(std::string_view id, std::string_view text) {
        RibbonCommandSpec spec{};
        spec.stable_id = "gallery.hit-areas.ribbon." + std::string(id);
        spec.command = command(id, text);
        return spec;
    }

    [[nodiscard]] RibbonCommandSpec compact_command(std::string_view id, std::string_view text) {
        RibbonCommandSpec spec = large_command(id, text);
        spec.size = RibbonCommandSize::compact;
        return spec;
    }

    // Quick steps, two rows of three shown one row at a time, so the
    // gallery's up and down buttons both act.
    [[nodiscard]] std::shared_ptr<RibbonGallery> quick_steps() const {
        std::shared_ptr<RibbonGallery> gallery =
            make_control<RibbonGallery>(StableId("gallery.hit-areas.ribbon.quick-steps.styles"));
        (*gallery).accessible_name = "Quick steps";
        (*gallery).item_size = Size{84.0, 24.0};
        (*gallery).show_labels = true;
        (*gallery).visible_rows = 1U;
        (*gallery).set_column_range(2U, 3U);
        (*gallery).columns = 3U;
        constexpr std::array<std::string_view, 6> names{"Move to Archive", "To manager", "Team email",
                                                        "Reply & delete",  "Done",       "Create new"};
        std::vector<RibbonGalleryItem> items;
        for (std::size_t index = 0U; index < names.size(); ++index) {
            items.push_back({"gallery.hit-areas.quick-step." + std::to_string(index), std::string(names[index]), {}, {}});
        }
        (*gallery).set_items({}, std::move(items));
        return gallery;
    }

    // Home: New (New mail large; New items, Meeting, Contact small, three
    // rows touching), Delete (Delete large; Ignore, Clean up, Junk small),
    // Respond (Reply large; Reply all, Forward, Share small) and Tags
    // (Unread, Flag, Categorize small).
    void build_ribbon(Surface& body) {
        RibbonTabSpec home{.stable_id = "gallery.hit-areas.ribbon.home", .text = "&Home"};
        RibbonGroupSpec create{.stable_id = "gallery.hit-areas.ribbon.new", .caption = "New"};
        create.commands.push_back(large_command("new-mail", "New mail"));
        create.commands.push_back(compact_command("new-items", "New items"));
        create.commands.push_back(compact_command("meeting", "Meeting"));
        create.commands.push_back(compact_command("contact", "Contact"));
        RibbonGroupSpec remove{.stable_id = "gallery.hit-areas.ribbon.remove", .caption = "Delete"};
        remove.commands.push_back(large_command("delete", "Delete"));
        remove.commands.push_back(compact_command("ignore", "Ignore"));
        remove.commands.push_back(compact_command("clean-up", "Clean up"));
        remove.commands.push_back(compact_command("junk", "Junk"));
        RibbonGroupSpec respond{.stable_id = "gallery.hit-areas.ribbon.respond", .caption = "Respond"};
        respond.commands.push_back(large_command("reply", "Reply"));
        respond.commands.push_back(compact_command("reply-all", "Reply all"));
        respond.commands.push_back(compact_command("forward", "Forward"));
        respond.commands.push_back(compact_command("share", "Share"));
        RibbonGroupSpec steps{.stable_id = "gallery.hit-areas.ribbon.quick-steps", .caption = "Quick steps"};
        steps.commands.push_back({.stable_id = "gallery.hit-areas.ribbon.quick-steps.gallery",
                                  .kind = RibbonCommandKind::gallery,
                                  .text = "Quick steps",
                                  .gallery = quick_steps()});
        RibbonGroupSpec tags{.stable_id = "gallery.hit-areas.ribbon.tags", .caption = "Tags"};
        tags.commands.push_back(compact_command("unread", "Unread"));
        tags.commands.push_back(compact_command("flag", "Flag"));
        tags.commands.push_back(compact_command("categorize", "Categorize"));
        home.groups.push_back(std::move(create));
        home.groups.push_back(std::move(remove));
        home.groups.push_back(std::move(respond));
        home.groups.push_back(std::move(steps));
        home.groups.push_back(std::move(tags));
        RibbonTabSpec view{.stable_id = "gallery.hit-areas.ribbon.view", .text = "&View"};
        RibbonGroupSpec layout{.stable_id = "gallery.hit-areas.ribbon.layout", .caption = "Layout"};
        layout.commands.push_back(large_command("reading-pane", "Reading pane"));
        layout.commands.push_back(compact_command("folder-pane", "Folder pane"));
        layout.commands.push_back(compact_command("to-do-bar", "To-do bar"));
        view.groups.push_back(std::move(layout));
        std::vector<RibbonTabSpec> tabs;
        tabs.push_back(std::move(home));
        tabs.push_back(std::move(view));
        ribbon_ = make_control<Ribbon>(StableId("gallery.hit-areas.ribbon"));
        (*ribbon_).accessible_name = "Mail ribbon";
        (*ribbon_).set_tabs(std::move(tabs));
        body.add_at(ribbon_, {24.0, 118.0, 952.0, 118.0});
    }

    // -- workspace -----------------------------------------------------------
    void register_tool(std::string_view id, std::string_view title, DockSide side, double ratio) {
        DockPanelRegistration registration{};
        registration.descriptor.id = DockPanelId(std::string(id));
        registration.descriptor.default_placement.side = side;
        registration.descriptor.default_placement.ratio = ratio;
        registration.descriptor.minimum_size = {140.0, 90.0};
        registration.title = std::string(title);
        registration.factory = factory();
        static_cast<void>((*workspace_).register_panel(registration));
        static_cast<void>((*workspace_).show_panel(registration.descriptor.id));
    }

    [[nodiscard]] Delegate<DockPanelCreation&> factory() {
        const Delegate<DockPanelCreation&> made =
            Delegate<DockPanelCreation&>::bind<HitAreasPage, &HitAreasPage::make_panel>(*this);
        return made;
    }

    // Folders on the left, Properties on the right, Tasks and Calendar
    // tabbed at the bottom, and eight documents, more than the document
    // strip shows at once.
    void build_workspace(Surface& body) {
        workspace_ = std::make_unique<DockWorkspace>("gallery.hit-areas.workspace");
        register_tool("folders", "Folders", DockSide::left, 0.2);
        register_tool("properties", "Properties", DockSide::right, 0.26);
        register_tool("tasks", "Tasks", DockSide::bottom, 0.34);
        static_cast<void>((*workspace_).register_panel(calendar_registration()));
        static_cast<void>((*workspace_).show_panel(DockPanelId("calendar")));
        DockTransaction tabbed{};
        const DockNodeId stack = (*workspace_).layout().locate(DockPanelId("tasks")).stack;
        tabbed.edits.push_back(DockEdit::dock_into(DockSubject::of_panel(DockPanelId("calendar")), stack));
        static_cast<void>((*workspace_).apply(tabbed));
        for (std::size_t index = 0U; index < document_ids.size(); ++index) {
            DockPanelRegistration registration{};
            registration.descriptor.id = DockPanelId(std::string(document_ids[index]));
            registration.descriptor.kind = DockPanelKind::document;
            registration.descriptor.minimum_size = {200.0, 120.0};
            registration.title = std::string(document_titles[index]);
            registration.factory = factory();
            static_cast<void>((*workspace_).register_panel(registration));
            static_cast<void>((*workspace_).show_panel(registration.descriptor.id));
        }
        DockTransaction first_tabs{};
        first_tabs.edits.push_back(DockEdit::select(DockPanelId("tasks")));
        first_tabs.edits.push_back(DockEdit::select(DockPanelId("inbox")));
        static_cast<void>((*workspace_).apply(first_tabs));
        site_ = make_control<DockSite>(StableId("gallery.hit-areas.site"), *workspace_);
        (*site_).accessible_name = "Mail window";
        body.add_at(site_, {24.0, 244.0, 952.0, 520.0});
        window_area_ = body_;
        moving_.push_back(site_);
        moving_.push_back(ribbon_);
    }

    [[nodiscard]] DockPanelRegistration calendar_registration() {
        DockPanelRegistration registration{};
        registration.descriptor.id = DockPanelId("calendar");
        registration.descriptor.default_placement.side = DockSide::bottom;
        registration.descriptor.minimum_size = {140.0, 90.0};
        registration.title = "Calendar";
        registration.factory = factory();
        return registration;
    }

    // The page's factory: each panel's content, made the first time it
    // shows.
    void make_panel(DockPanelCreation& creation) {
        const std::string& id = creation.panel.value;
        Control::Ptr content{};
        if (id == "folders") {
            content = make_folders();
        } else if (id == "properties") {
            content = make_properties();
        } else if (id == "tasks") {
            content = make_tasks();
        } else if (id == "calendar") {
            content = make_calendar();
        } else if (id == "inbox") {
            content = make_inbox();
        } else {
            content = make_document(id, (*workspace_).panel_title(creation.panel));
        }
        on((*content).arranged_bounds_changed(), *this, &HitAreasPage::request_refresh);
        creation.content = content;
    }

    [[nodiscard]] Control::Ptr make_folders() {
        std::shared_ptr<TreeView> tree = make_control<TreeView>(StableId("gallery.hit-areas.folders"));
        (*tree).accessible_name = "Folders";
        struct Folder final {
            std::string_view id;
            std::string_view text;
            std::size_t depth;
            bool expandable;
            bool expanded;
        };
        constexpr std::array<Folder, 13> folders{{
            {"mailbox", "priya.raman@example.com", 0U, true, true},
            {"inbox", "Inbox (20)", 1U, true, true},
            {"inbox.projects", "Projects", 2U, true, false},
            {"inbox.vendors", "Vendors", 2U, false, false},
            {"drafts", "Drafts", 1U, false, false},
            {"sent", "Sent Items", 1U, false, false},
            {"archive", "Archive", 1U, true, true},
            {"archive.2026", "2026", 2U, true, false},
            {"archive.2025", "2025", 2U, true, false},
            {"deleted", "Deleted Items", 1U, false, false},
            {"shared", "Shared: Team", 0U, true, true},
            {"shared.calendar", "Team calendar", 1U, false, false},
            {"shared.files", "Files", 1U, true, false},
        }};
        std::vector<TreeViewItem> items;
        for (const Folder& folder : folders) {
            TreeViewItem item;
            item.stable_id = std::string(folder.id);
            item.text = std::string(folder.text);
            item.depth = folder.depth;
            item.expandable = folder.expandable;
            item.expanded = folder.expanded;
            items.push_back(std::move(item));
        }
        (*tree).set_items(std::move(items));
        (*tree).dock = DockStyle::fill;
        on((*tree).expansion_changed(), *this, &HitAreasPage::request_refresh);
        return tree;
    }

    [[nodiscard]] Control::Ptr make_properties() {
        std::shared_ptr<PropertyList> properties =
            make_control<PropertyList>(StableId("gallery.hit-areas.properties"));
        (*properties).accessible_name = "Message properties";
        PropertyGroupSpec message{.stable_id = "message", .title = "Message", .rows = {}};
        message.rows.emplace_back("from", "From", "Tomás Ortega");
        message.rows.emplace_back("received", "Received", "Sun 21:03");
        message.rows.emplace_back("size", "Size", "142 KB");
        PropertyRowSpec delivery("delivery", "Delivery", "Normal");
        delivery.expandable = true;
        delivery.expanded = false;
        message.rows.push_back(std::move(delivery));
        PropertyRowSpec importance("delivery.importance", "Importance", "Normal");
        importance.parent_id = "delivery";
        importance.depth = 1U;
        message.rows.push_back(std::move(importance));
        PropertyRowSpec receipt("delivery.receipt", "Read receipt", "Not requested");
        receipt.parent_id = "delivery";
        receipt.depth = 1U;
        message.rows.push_back(std::move(receipt));
        PropertyGroupSpec flags{.stable_id = "flags", .title = "Follow up", .rows = {}};
        flags.rows.emplace_back("flag", "Flag", "This week");
        flags.rows.emplace_back("category", "Category", "Contracts");
        PropertyGroupSpec security{.stable_id = "security", .title = "Security", .rows = {}, .expanded = false};
        security.rows.emplace_back("signed", "Signed", "No");
        security.rows.emplace_back("encrypted", "Encrypted", "No");
        std::vector<PropertyGroupSpec> groups;
        groups.push_back(std::move(message));
        groups.push_back(std::move(flags));
        groups.push_back(std::move(security));
        (*properties).set_groups(std::move(groups));
        (*properties).dock = DockStyle::fill;
        on((*properties).group_changed(), *this, &HitAreasPage::request_refresh);
        return properties;
    }

    [[nodiscard]] Control::Ptr make_tasks() {
        std::shared_ptr<TreeListView> tasks = make_control<TreeListView>(StableId("gallery.hit-areas.tasks"));
        (*tasks).accessible_name = "Tasks";
        (*tasks).set_columns({
            {.stable_id = "task", .text = "Task", .width = 240.0},
            {.stable_id = "owner", .text = "Owner", .width = 120.0},
            {.stable_id = "due", .text = "Due", .width = 90.0},
            {.stable_id = "state", .text = "State", .width = 100.0},
        });
        struct Task final {
            std::string_view id;
            std::string_view text;
            std::size_t depth;
            bool expandable;
            std::string_view owner;
            std::string_view due;
            std::string_view state;
        };
        constexpr std::array<Task, 8> rows{{
            {"q1", "Q1 planning", 0U, true, "Priya", "Jan 9", "In progress"},
            {"q1.agenda", "Draft agenda", 1U, false, "Priya", "Dec 18", "Done"},
            {"q1.budget", "Budget review", 1U, false, "Kenji", "Jan 6", "Open"},
            {"offsite", "Team offsite", 0U, true, "Ana", "Feb 12", "Open"},
            {"offsite.venue", "Book the venue", 1U, false, "Ana", "Dec 20", "Waiting"},
            {"offsite.travel", "Travel requests", 1U, false, "Marta", "Jan 15", "Open"},
            {"contract", "Vendor contract", 0U, true, "Tomás", "Dec 22", "In review"},
            {"contract.redlines", "Answer the redlines", 1U, false, "Tomás", "Dec 17", "Open"},
        }};
        std::vector<TreeListNode> nodes;
        for (const Task& row : rows) {
            TreeListNode node;
            node.stable_id = std::string(row.id);
            node.text = std::string(row.text);
            node.depth = row.depth;
            node.expandable = row.expandable;
            node.expanded = row.expandable;
            node.cells = {std::string(row.owner), std::string(row.due), std::string(row.state)};
            nodes.push_back(std::move(node));
        }
        (*tasks).set_nodes(std::move(nodes));
        (*tasks).dock = DockStyle::fill;
        on((*tasks).expansion_changed(), *this, &HitAreasPage::request_refresh);
        on((*tasks).column_width_changed(), *this, &HitAreasPage::request_refresh);
        return tasks;
    }

    // The month on the left of a seam; on the right the reminder's date,
    // its check box clearing it, and the minutes before it.
    [[nodiscard]] Control::Ptr make_calendar() {
        std::shared_ptr<SplitContainer> split = make_control<SplitContainer>(StableId("gallery.hit-areas.calendar"));
        (*split).orientation = Orientation::vertical;
        (*split).splitter_distance = 250.0;
        (*split).dock = DockStyle::fill;
        std::shared_ptr<MonthCalendar> month = make_control<MonthCalendar>(StableId("gallery.hit-areas.calendar.month"));
        (*month).accessible_name = "December";
        (*month).set_requested_bounds({8.0, 8.0, 232.0, 180.0});
        (*(*split).first_panel()).add_child(month);
        std::shared_ptr<Label> reminder_label =
            label("gallery.hit-areas.calendar.reminder.label", "Reminder", 11.0, 400, "ink");
        (*reminder_label).set_requested_bounds({12.0, 10.0, 200.0, 20.0});
        std::shared_ptr<DateTimePicker> reminder =
            make_control<DateTimePicker>(StableId("gallery.hit-areas.calendar.reminder"));
        (*reminder).accessible_name = "Reminder";
        (*reminder).show_check_box = true;
        (*reminder).checked = true;
        (*reminder).value = DateTimeValue{2026, 12U, 17U};
        (*reminder).set_requested_bounds({12.0, 32.0, 200.0, 24.0});
        std::shared_ptr<Label> before_label =
            label("gallery.hit-areas.calendar.before.label", "Minutes before", 11.0, 400, "ink");
        (*before_label).set_requested_bounds({12.0, 66.0, 200.0, 20.0});
        std::shared_ptr<NumericUpDown> before =
            make_control<NumericUpDown>(StableId("gallery.hit-areas.calendar.before"));
        (*before).accessible_name = "Minutes before";
        (*before).set_range(0.0, 120.0);
        (*before).value = 15.0;
        (*before).set_requested_bounds({12.0, 88.0, 90.0, 24.0});
        Control& second = *(*split).second_panel();
        second.add_child(reminder_label);
        second.add_child(reminder);
        second.add_child(before_label);
        second.add_child(before);
        on((*split).splitter_changed(), *this, &HitAreasPage::request_refresh);
        return split;
    }

    // A ToolStrip too narrow for its buttons over the message list and the
    // message.
    [[nodiscard]] Control::Ptr make_inbox() {
        std::shared_ptr<Panel> inbox_panel = make_control<Panel>(StableId("gallery.hit-areas.inbox"));
        std::shared_ptr<ToolStrip> tools = make_control<ToolStrip>(StableId("gallery.hit-areas.inbox.tools"));
        (*tools).accessible_name = "Message actions";
        std::vector<ToolStripItemSpec> items;
        constexpr std::array<std::string_view, 10> actions{"Reply", "Reply all", "Forward", "Delete",
                                                           "Archive", "Move to", "Flag", "Mark unread",
                                                           "Print", "Report junk"};
        for (std::size_t index = 0U; index < actions.size(); ++index) {
            ToolStripItemSpec item{};
            item.stable_id = "gallery.hit-areas.inbox.tools." + std::to_string(index);
            item.text = std::string(actions[index]);
            item.display = ToolStripItemDisplay::text;
            items.push_back(std::move(item));
        }
        (*tools).set_items(std::move(items));
        (*tools).dock = DockStyle::top;
        std::shared_ptr<MasterDetailView> view =
            make_control<MasterDetailView>(StableId("gallery.hit-areas.inbox.view"));
        MasterDetailLayout layout;
        layout.orientation = Orientation::horizontal;
        // Six 24-unit messages, the 26-unit header, the 17-unit
        // horizontal scroll bar and two units of inset on each edge.
        layout.master_extent = 191.0;
        layout.master_minimum = 90.0;
        layout.detail_minimum = 90.0;
        layout.compact_threshold = 200.0;
        (*view).set_master_detail_layout(layout);
        std::shared_ptr<ListView> messages = make_control<ListView>(StableId("gallery.hit-areas.inbox.messages"));
        (*messages).accessible_name = "Messages";
        (*messages).view = ListViewView::details;
        (*messages).full_row_select = true;
        (*messages).set_columns({
            {.stable_id = "from", .text = "From", .width = 150.0},
            {.stable_id = "subject", .text = "Subject", .width = 260.0},
            {.stable_id = "received", .text = "Received", .width = 100.0},
            {.stable_id = "size", .text = "Size", .width = 70.0, .alignment = ListViewAlignment::right},
        });
        std::vector<ListViewItem> rows;
        for (std::size_t index = 0U; index < inbox.size(); ++index) {
            ListViewItem row{};
            row.stable_id = "message." + std::to_string(index);
            row.text = std::string(inbox[index].from);
            row.sub_items = {std::string(inbox[index].subject), std::string(inbox[index].received),
                             std::string(inbox[index].size)};
            rows.push_back(std::move(row));
        }
        (*messages).set_items(std::move(rows));
        on((*messages).column_width_changed(), *this, &HitAreasPage::request_refresh);
        static_cast<void>((*view).set_master(messages));
        std::shared_ptr<Panel> reading = make_control<Panel>(StableId("gallery.hit-areas.inbox.reading"));
        static_cast<void>((*reading).add_class("paper"));
        (*reading).dock = DockStyle::fill;
        std::shared_ptr<Label> body_text = label(
            "gallery.hit-areas.inbox.reading.text",
            "Tomás Ortega · Re: vendor contract redlines\n\nHi Priya, the redlines are attached. Clauses 4.2 and "
            "7.1 still need legal's eyes; everything else matches what we agreed on Thursday. Can we close this "
            "before the 22nd?",
            11.0, 400, "ink");
        (*body_text).text_wrapping = TextWrapping::word;
        (*body_text).padding = {10.0, 8.0, 24.0, 8.0};
        (*body_text).dock = DockStyle::fill;
        std::shared_ptr<VScrollBar> scroll = make_control<VScrollBar>(StableId("gallery.hit-areas.inbox.reading.scroll"));
        (*scroll).accessible_name = "Message scroll";
        (*scroll).set_range(0.0, 100.0);
        (*scroll).large_change = 30.0;
        (*scroll).value = 20.0;
        (*scroll).dock = DockStyle::right;
        (*reading).add_child(body_text);
        (*reading).add_child(scroll);
        on((*scroll).value_changed(), *this, &HitAreasPage::request_refresh);
        static_cast<void>((*view).set_detail(reading));
        (*view).dock = DockStyle::fill;
        (*inbox_panel).add_child(view);
        (*inbox_panel).add_child(tools);
        return inbox_panel;
    }

    [[nodiscard]] Control::Ptr make_document(const std::string& id, const std::string& title) {
        std::shared_ptr<Panel> document = make_control<Panel>(StableId("gallery.hit-areas.document." + id));
        std::shared_ptr<Label> text = label("gallery.hit-areas.document." + id + ".text", title, 12.0, 400, "ink");
        (*text).set_requested_bounds({12.0, 12.0, 320.0, 22.0});
        (*document).add_child(text);
        return document;
    }

    // -- overlay -------------------------------------------------------------
    void build_overlay() {
        refresh_ = gui_forms::detail::make_library_shared<OutlineRefresh>();
        (*refresh_).outlines = gui_forms::detail::make_library_shared<OutlineState>();
        (*refresh_).overlay = make_control<DrawingSurface>(StableId("gallery.hit-areas.outlines"));
        DrawingSurface& overlay = *(*refresh_).overlay;
        overlay.accessible_name = "Hit area outlines";
        overlay.hit_test_visible = false;
        overlay.hit_test_transparent = true;
        overlay.background = Color::rgba(0, 0, 0, 0);
        overlay.set_paint_callback(OutlinePaint((*refresh_).outlines));
        (*refresh_).page_body = body_;
    }

    // Asks for one refresh on the next dispatcher turn; asks made before it
    // runs join it.
    void request_refresh() {
        OutlineRefresh& refresh = *refresh_;
        if (refresh.pending || !((*refresh.outlines).show_hits || (*refresh.outlines).show_touch)) {
            return;
        }
        refresh.pending = true;
        refresh.window_area = window_area_;
        refresh_operation_ = (*body_).begin_invoke(RunOutlineRefresh(refresh_));
    }

    // Each toggle sets what the next settle applies; the outlines follow
    // on the next turn.
    void on_visible_only(bool visible_only) {
        const BorrowedPointer<Window> window = (*body_).attached_window();
        if (window != nullptr) {
            (*window).set_hit_slop(!visible_only);
        }
        force_refresh();
    }

    void on_show_hits(bool shown) {
        (*(*refresh_).outlines).show_hits = shown;
        force_refresh();
    }

    void on_show_touch(bool shown) {
        (*(*refresh_).outlines).show_touch = shown;
        force_refresh();
    }

    void force_refresh() {
        OutlineRefresh& refresh = *refresh_;
        if (refresh.pending) {
            return;
        }
        refresh.pending = true;
        refresh.window_area = window_area_;
        refresh_operation_ = (*body_).begin_invoke(RunOutlineRefresh(refresh_));
    }

    std::shared_ptr<Surface> body_;
    std::shared_ptr<CheckBox> visible_only_;
    std::shared_ptr<CheckBox> show_hits_;
    std::shared_ptr<CheckBox> show_touch_;
    std::shared_ptr<Label> legend_;
    std::vector<std::shared_ptr<Command>> commands_;
    std::shared_ptr<Ribbon> ribbon_;
    // Destroying the workspace unbinds the site, so the control tree may
    // outlive the page owner.
    std::unique_ptr<DockWorkspace> workspace_;
    std::shared_ptr<DockSite> site_;
    Control::Ptr window_area_;
    std::vector<Control::Ptr> moving_;
    std::shared_ptr<OutlineRefresh> refresh_;
    DispatchOperation refresh_operation_{};
};

} // namespace

void add_hit_areas(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    const std::shared_ptr<HitAreasPage> owner = gui_forms::detail::make_library_shared<HitAreasPage>(page);
    (*owner).build();
    (*context).components.add(owner);
    (*owner).connect();
}

} // namespace gui_forms::gallery::pages

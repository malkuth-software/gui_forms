#include "../../../core/collections/array.hpp"
#include "gui_forms/controls/help_book_viewer.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/components/print_dialog/print_dialog.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/help_print.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/controls/dock_site.hpp"
#include "gui_forms/controls/dock_workspace.hpp"
#include "gui_forms/controls/label.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "gui_forms/controls/tree_view.hpp"
#include "gui_forms/help/help_page/help_page.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/window.hpp"

#include <stxlib/numeric_text.hpp>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace detail {

// One navigation panel's content: controls stacked top to bottom with the
// viewer's margins, each a fixed height except one that fills (height 0).
// Hidden rows take no space.
class HelpNavigationColumn final : public Control {
public:
    explicit HelpNavigationColumn(StableId stable_id) : Control(std::move(stable_id)) {}

    void add_row(const Control::Ptr& control, double height) {
        rows_.push_back(Row{control, height});
        add_child(control);
    }

    void arrange(Rect final_bounds) override;

private:
    struct Row final {
        Control::Ptr control{};
        double height{};
    };

    std::vector<Row> rows_{};
};

// The page panel's content: the find bar (while shown) over the book, and
// the status strip under it.
class HelpPageColumn final : public Control {
public:
    struct Parts final {
        Control::Ptr find_field{};
        Control::Ptr find_previous{};
        Control::Ptr find_next{};
        Control::Ptr find_count{};
        Control::Ptr find_close{};
        Control::Ptr book{};
        Control::Ptr status{};
    };

    HelpPageColumn(StableId stable_id, Parts parts) : Control(std::move(stable_id)), parts_(std::move(parts)) {}

    // The children join once a shared owner holds the column: add_child needs
    // one for its cycle checks (make_control calls this after construction).
    static constexpr bool initialize_tree_after_construction = true;
    void initialize_control_tree() {
        add_child(parts_.find_field);
        add_child(parts_.find_previous);
        add_child(parts_.find_next);
        add_child(parts_.find_count);
        add_child(parts_.find_close);
        add_child(parts_.book);
        add_child(parts_.status);
    }

    void arrange(Rect final_bounds) override;

private:
    Parts parts_;
};

// The status strip: a label that becomes a polite live region while it
// carries what Show me says ("Pencil, Home tab"), so that is announced; the
// hover and page texts are not.
class HelpStatusStrip final : public Label {
public:
    explicit HelpStatusStrip(StableId stable_id) : Label(std::move(stable_id)) {}

    void set_announcing(bool announcing) {
        if (announcing_ == announcing) {
            return;
        }
        announcing_ = announcing;
        invalidate(Dirty::semantics);
    }

    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override {
        SemanticDescriptor descriptor = Label::semantic_descriptor();
        if (announcing_) {
            descriptor.role = SemanticRole::live_region;
            descriptor.name = text.read();
            descriptor.exposed = true;
        }
        return descriptor;
    }

private:
    bool announcing_{};
};

} // namespace detail

namespace {

// A count in decimal, as STXlib writes numbers (the C locale's digits,
// no locale state).
[[nodiscard]] std::string decimal(const std::uint64_t value) {
    const stxlib::text::NumberText number = stxlib::text::to_text(value);
    const stxlib::TextView digits = number.view();
    return std::string(digits.data(), digits.count());
}


constexpr double viewer_margin = 4.0;
constexpr double viewer_gap = 4.0;
constexpr double toolbar_height = 34.0;
constexpr double toolbar_button_height = 26.0;
constexpr double toolbar_button_minimum = 32.0;
constexpr double search_field_width = 200.0;
constexpr double field_height = 24.0;
constexpr double chooser_height = 120.0;
constexpr double find_bar_height = 30.0;
constexpr double find_button_width = 72.0;
constexpr double find_count_width = 64.0;
constexpr double status_height = 22.0;
// The navigation stack: its minimum and largest widths, and the strip it
// collapses to (Hide).
constexpr double navigation_minimum_width = 150.0;
constexpr double navigation_minimum_height = 120.0;
constexpr double navigation_maximum_width = 240.0;
constexpr double navigation_strip_extent = 220.0;
constexpr double navigation_ratio = 0.26;
constexpr double page_minimum_width = 300.0;
constexpr double page_minimum_height = 160.0;
constexpr double preferred_width = 760.0;
constexpr double preferred_height = 540.0;
// The most hits a results page lists per group.
constexpr std::size_t results_per_group = 50U;
constexpr std::size_t names_listed = 30U;

// The events HelpBookViewer adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 9> help_book_viewer_interactions{{
    {.name = "navigated", .payload = "std::string", .mutable_payload = false},
    {.name = "external_link", .payload = "HelpLinkActivation", .mutable_payload = true},
    {.name = "popup_requested", .payload = "HelpLinkActivation", .mutable_payload = true},
    {.name = "show_requested", .payload = "HelpLinkActivation", .mutable_payload = true},
    {.name = "print_requested", .payload = "HelpPrintRequest", .mutable_payload = true},
    {.name = "status_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "presentation_requested", .payload = "", .mutable_payload = false},
    {.name = "close_requested", .payload = "", .mutable_payload = false},
    {.name = "built_in_language_requested", .payload = "", .mutable_payload = false},
}};

[[nodiscard]] bool same_index_row(const HelpKeywordEntry& first, const HelpKeywordEntry& second) noexcept {
    return first.keyword == second.keyword && first.subkeyword == second.subkeyword;
}

} // namespace

void detail::HelpNavigationColumn::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const double width = std::max(0.0, final_bounds.width - 2.0 * viewer_margin);
    // The fixed rows' height first, so the fill row takes what remains.
    double fixed = 0.0;
    std::size_t shown = 0U;
    for (const Row& row : rows_) {
        if (!(*row.control).visible.read()) {
            continue;
        }
        fixed += row.height;
        ++shown;
    }
    const double gaps = shown > 1U ? static_cast<double>(shown - 1U) * viewer_gap : 0.0;
    const double fill = std::max(0.0, final_bounds.height - 2.0 * viewer_margin - fixed - gaps);
    double top = viewer_margin;
    for (const Row& row : rows_) {
        if (!(*row.control).visible.read()) {
            continue;
        }
        const double height = row.height > 0.0 ? row.height : fill;
        set_child_layout(row.control, Rect{viewer_margin, top, width, height});
        top += height + viewer_gap;
    }
}

void detail::HelpPageColumn::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    const double width = final_bounds.width;
    double top = 0.0;
    if ((*parts_.find_field).visible.read()) {
        const double row_top = (find_bar_height - field_height) / 2.0;
        const double buttons = 2.0 * find_button_width + find_count_width + field_height + 4.0 * viewer_gap;
        const double field = std::max(0.0, width - 2.0 * viewer_margin - buttons);
        double left = viewer_margin;
        set_child_layout(parts_.find_field, Rect{left, row_top, field, field_height});
        left += field + viewer_gap;
        set_child_layout(parts_.find_previous, Rect{left, row_top, find_button_width, field_height});
        left += find_button_width + viewer_gap;
        set_child_layout(parts_.find_next, Rect{left, row_top, find_button_width, field_height});
        left += find_button_width + viewer_gap;
        set_child_layout(parts_.find_count, Rect{left, row_top, find_count_width, field_height});
        left += find_count_width + viewer_gap;
        set_child_layout(parts_.find_close, Rect{left, row_top, field_height, field_height});
        top = find_bar_height;
    }
    const double book_height = std::max(0.0, final_bounds.height - top - status_height);
    set_child_layout(parts_.book, Rect{0.0, top, width, book_height});
    set_child_layout(parts_.status,
                     Rect{viewer_margin, top + book_height, std::max(0.0, width - 2.0 * viewer_margin), status_height});
}

namespace {

[[nodiscard]] bool utf8(std::string_view text) noexcept {
    const bool valid = validate_utf8(text).valid();
    return valid;
}

// Throws std::invalid_argument naming `what` unless every text a section
// puts in the viewer's lists (record IDs and titles, page titles, keywords)
// is UTF-8: the lists refuse anything else, so the check runs before
// set_section changes anything (state hunt N4), and once a section is in
// place no list fill made from it can refuse.
void require_utf8_section(const HelpBookSection& section) {
    for (const HelpBookRecord& record : section.records) {
        if (!utf8(record.stable_id) || !utf8(record.title)) {
            throw std::invalid_argument("help book section records must be valid UTF-8");
        }
    }
    for (const HelpContentsNode& node : section.contents.nodes) {
        if (!utf8(node.stable_id) || !utf8(node.title)) {
            throw std::invalid_argument("help book section pages must be valid UTF-8");
        }
    }
    for (const HelpKeywordEntry& entry : section.keywords) {
        if (!utf8(entry.keyword) || !utf8(entry.subkeyword)) {
            throw std::invalid_argument("help book section keywords must be valid UTF-8");
        }
    }
}

// Sets a flag for the length of one operation and clears it on every exit,
// an exception included (house style section 2).
class FlagScope final {
public:
    explicit FlagScope(bool& flag) noexcept : flag_(flag) { flag_ = true; }
    ~FlagScope() { flag_ = false; }
    FlagScope(const FlagScope&) = delete;
    FlagScope& operator=(const FlagScope&) = delete;

private:
    bool& flag_;
};

// The rows of the contents tree for `section` (none: no rows).
[[nodiscard]] std::vector<TreeViewItem> contents_items_of(const HelpBookSection* section) {
    std::vector<TreeViewItem> items;
    if (section == nullptr) {
        return items;
    }
    const std::vector<HelpContentsNode>& nodes = (*section).contents.nodes;
    items.reserve(nodes.size());
    for (std::size_t index = 0U; index < nodes.size(); ++index) {
        const HelpContentsNode& node = nodes[index];
        TreeViewItem item{};
        item.stable_id = node.stable_id;
        item.text = node.title.empty() ? node.stable_id : node.title;
        item.depth = node.depth;
        item.expandable = index + 1U < nodes.size() && nodes[index + 1U].parent == index;
        item.expanded = item.expandable && node.depth == 0U;
        items.push_back(std::move(item));
    }
    return items;
}

// The title `section` gives `stable_id`, or the ID itself.
// Where the viewer opens a section of the index: its place's record and
// anchor ("<stable id>" or "<stable id>#<anchor>"). For a section's own
// index this is the section's address; an index of another source (Pocket
// Reference's dotted addresses and C++ names) places its sections on the
// records all the same.
[[nodiscard]] std::string place_target(const HelpIndex& index, std::size_t section) {
    const HelpIndexPlace place = index.place(section);
    std::string target = place.page;
    if (!place.anchor.empty()) {
        target += "#";
        target += place.anchor;
    }
    return target;
}

// A help page's sheets for the host's print facility: the page laid out
// for paper (plan_help_print) when the job starts, and each sheet painted
// on white (paint_help_print_sheet) as the facility asks for it.
class HelpPageSheets final : public HostPrintSource {
public:
    HelpPageSheets(std::shared_ptr<HelpBook> book, HelpPrintOptions options)
        : book_(std::move(book)), options_(std::move(options)) {}

    // Lays the page out; false when the book is not in a window or has
    // nothing to print.
    [[nodiscard]] bool prepare() {
        if ((*book_).attached_surface_root() == nullptr) {
            return false;
        }
        plan_help_print(*book_, options_, plan_);
        return !plan_.sheets.empty();
    }

    [[nodiscard]] std::size_t sheet_count() const override { return plan_.sheets.size(); }

    [[nodiscard]] bool render_sheet(std::size_t sheet, double scale, HostImage& image) override {
        SurfaceRoot* const root = (*book_).attached_surface_root();
        if (root == nullptr || sheet >= plan_.sheets.size()) {
            return false;
        }
        const std::unique_ptr<PaintFramebuffer> framebuffer = (*root).create_framebuffer(options_.sheet, scale);
        if (!framebuffer) {
            return false;
        }
        const Rect whole{0.0, 0.0, options_.sheet.width, options_.sheet.height};
        if (!(*framebuffer).begin((*root).image_resources(), whole)) {
            return false;
        }
        Painter& painter = (*framebuffer).painter();
        paint_help_print_sheet(painter, *book_, plan_, sheet, options_, Point{});
        (*framebuffer).end();
        const std::uint32_t width = (*framebuffer).width();
        const std::uint32_t height = (*framebuffer).height();
        const std::size_t source_row = (*framebuffer).row_bytes();
        const std::size_t row = static_cast<std::size_t>(width) * 4U;
        const std::span<std::byte> pixels = unchecked_view((*framebuffer).pixels());
        if (width == 0U || height == 0U || source_row < row || pixels.size() < source_row * height) {
            return false;
        }
        image.pixels.resize(row * height);
        const std::span<std::byte> sheet_pixels(image.pixels);
        for (std::uint32_t y = 0U; y < height; ++y) {
            const std::span<const std::byte> from = pixels.subspan(static_cast<std::size_t>(y) * source_row, row);
            std::copy(from.begin(), from.end(), sheet_pixels.subspan(static_cast<std::size_t>(y) * row, row).begin());
        }
        image.width = width;
        image.height = height;
        image.row_bytes = row;
        return true;
    }

private:
    std::shared_ptr<HelpBook> book_;
    HelpPrintOptions options_;
    HelpPrintPlan plan_{};
};

[[nodiscard]] std::string record_title_in(const HelpBookSection* section, std::string_view stable_id) {
    if (section == nullptr) {
        return std::string(stable_id);
    }
    const stxlib::Optional<std::size_t> record = (*section).find(stable_id);
    if (record.absent()) {
        return std::string(stable_id);
    }
    const std::string& title = (*section).records[(*record.value())].title;
    return title.empty() ? std::string(stable_id) : title;
}

// The index's rows (the keyword entries each opens) and their texts for
// `section` (none: no rows).
struct IndexListing final {
    struct Row final {
        std::size_t first{};
        std::size_t count{};
    };
    std::vector<Row> rows{};
    std::vector<std::string> texts{};
};

[[nodiscard]] IndexListing index_listing_of(const HelpBookSection* section) {
    IndexListing listing;
    if (section == nullptr) {
        return listing;
    }
    const std::vector<HelpKeywordEntry>& keywords = (*section).keywords;
    std::size_t first = 0U;
    while (first < keywords.size()) {
        std::size_t end = first + 1U;
        while (end < keywords.size() && same_index_row(keywords[first], keywords[end])) {
            ++end;
        }
        const HelpKeywordEntry& entry = keywords[first];
        if (!entry.subkeyword.empty()) {
            // A subkeyword whose keyword has no row of its own gets a
            // heading row, which opens its first subkeyword's topic
            // (open_index_row).
            const bool keyword_shown = first > 0U && keywords[first - 1U].keyword == entry.keyword;
            if (!keyword_shown) {
                listing.rows.push_back(IndexListing::Row{first, 0U});
                listing.texts.push_back(entry.keyword);
            }
            listing.rows.push_back(IndexListing::Row{first, end - first});
            listing.texts.push_back("    " + entry.subkeyword);
        } else {
            listing.rows.push_back(IndexListing::Row{first, end - first});
            listing.texts.push_back(entry.keyword);
        }
        first = end;
    }
    return listing;
}

// `text` with every ASCII punctuation mark escaped and line breaks made
// spaces, so book text read by the engine stays text in a results page.
void append_escaped(std::string& out, std::string_view text) {
    constexpr std::string_view marks = "\\`*_[](){}#+-.!|<>~&\"'";
    for (const char c : text) {
        if (c == '\n' || c == '\r' || c == '\t') {
            out.push_back(' ');
            continue;
        }
        if (marks.find(c) != std::string_view::npos) {
            out.push_back('\\');
        }
        out.push_back(c);
    }
}

// The docking identities of the viewer's panels.
[[nodiscard]] DockPanelId panel_id(std::string_view prefix, std::string_view panel) {
    std::string identity(prefix);
    identity.push_back('.');
    identity.append(panel);
    DockPanelId id(std::move(identity));
    return id;
}

constexpr std::string_view contents_panel_name = "contents";
constexpr std::string_view index_panel_name = "index";
constexpr std::string_view search_panel_name = "search";
constexpr std::string_view page_panel_name = "page";

} // namespace

HelpBookViewer::HelpBookViewer(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = false;
    tab_stop = false;
}

HelpBookViewer::~HelpBookViewer() {
    // The workspace first: it unbinds the site, which the tree outlives.
    workspace_.reset();
}

const DockWorkspace& HelpBookViewer::workspace() const noexcept { return *workspace_; }

// --- Tree ---------------------------------------------------------------------------

void HelpBookViewer::initialize_control_tree() {
    const std::string prefix(stable_id().value());
    hide_button_ = make_control<Button>(StableId(prefix + ".hide"));
    back_button_ = make_control<Button>(StableId(prefix + ".back"));
    forward_button_ = make_control<Button>(StableId(prefix + ".forward"));
    home_button_ = make_control<Button>(StableId(prefix + ".home"));
    print_button_ = make_control<Button>(StableId(prefix + ".print"));
    find_button_ = make_control<Button>(StableId(prefix + ".find"));
    show_me_button_ = make_control<Button>(StableId(prefix + ".show-me"));
    presentation_button_ = make_control<Button>(StableId(prefix + ".presentation"));
    search_field_ = make_control<TextBox>(StableId(prefix + ".search-field"));
    language_button_ = make_control<Button>(StableId(prefix + ".built-in-language"));
    close_button_ = make_control<Button>(StableId(prefix + ".close"));
    (*presentation_button_).visible = false;
    (*close_button_).visible = false;

    contents_tree_ = make_control<TreeView>(StableId(prefix + ".contents-tree"));
    index_field_ = make_control<TextBox>(StableId(prefix + ".index-field"));
    index_list_ = make_control<ListBox>(StableId(prefix + ".index-list"));
    index_chooser_ = make_control<ListBox>(StableId(prefix + ".index-chooser"));
    search_list_ = make_control<ListBox>(StableId(prefix + ".search-list"));
    (*index_chooser_).visible = false;
    find_field_ = make_control<TextBox>(StableId(prefix + ".find-field"));
    find_previous_button_ = make_control<Button>(StableId(prefix + ".find-previous"));
    find_next_button_ = make_control<Button>(StableId(prefix + ".find-next"));
    // The count and the status have the size the page column gives them,
    // whatever they say: a requested size tells the label its text is no
    // input of layout, so a hovered link or a find step repaints them and
    // lays nothing out.
    find_count_ = make_control<Label>(StableId(prefix + ".find-count"));
    (*find_count_).set_requested_bounds(Rect{0.0, 0.0, find_count_width, field_height});
    find_close_button_ = make_control<Button>(StableId(prefix + ".find-close"));
    (*find_close_button_).text = "\xC3\x97";
    (*find_field_).visible = false;
    (*find_previous_button_).visible = false;
    (*find_next_button_).visible = false;
    (*find_count_).visible = false;
    (*find_close_button_).visible = false;
    book_ = make_control<HelpBook>(StableId(prefix + ".book"));
    (*book_).set_close_visible(false);
    status_label_ = make_control<detail::HelpStatusStrip>(StableId(prefix + ".status"));
    (*status_label_).set_requested_bounds(Rect{0.0, 0.0, page_minimum_width, status_height});

    std::shared_ptr<detail::HelpNavigationColumn> contents_column =
        make_control<detail::HelpNavigationColumn>(StableId(prefix + ".contents-column"));
    (*contents_column).add_row(contents_tree_, 0.0);
    std::shared_ptr<detail::HelpNavigationColumn> index_column =
        make_control<detail::HelpNavigationColumn>(StableId(prefix + ".index-column"));
    (*index_column).add_row(index_field_, field_height);
    (*index_column).add_row(index_list_, 0.0);
    (*index_column).add_row(index_chooser_, chooser_height);
    std::shared_ptr<detail::HelpNavigationColumn> search_column =
        make_control<detail::HelpNavigationColumn>(StableId(prefix + ".search-column"));
    (*search_column).add_row(search_list_, 0.0);
    detail::HelpPageColumn::Parts page_parts{};
    page_parts.find_field = find_field_;
    page_parts.find_previous = find_previous_button_;
    page_parts.find_next = find_next_button_;
    page_parts.find_count = find_count_;
    page_parts.find_close = find_close_button_;
    page_parts.book = book_;
    page_parts.status = status_label_;
    contents_panel_ = contents_column;
    index_panel_ = index_column;
    search_panel_ = search_column;
    page_panel_ = make_control<detail::HelpPageColumn>(StableId(prefix + ".page-column"), std::move(page_parts));

    // The docking workspace: one navigation stack (Contents, Index and
    // Search as its tabs) docked left of the page, which stands alone in
    // the document area without a tab. The layout is locked to the user;
    // the viewer's own edits (Hide, the tabs) are the program's.
    workspace_ = std::make_unique<DockWorkspace>(prefix + ".workspace");
    const Delegate<DockPanelCreation&> factory =
        Delegate<DockPanelCreation&>::bind<HelpBookViewer, &HelpBookViewer::create_panel>(*this);
    const stx::Array<std::string_view, 3> tool_names{contents_panel_name, index_panel_name, search_panel_name};
    for (const std::string_view name : tool_names.view()) {
        DockPanelRegistration registration{};
        registration.descriptor.id = panel_id(prefix, name);
        registration.descriptor.kind = DockPanelKind::tool;
        registration.descriptor.group = DockGroupId("help.navigation");
        registration.descriptor.collapse_priority = 1;
        registration.descriptor.minimum_size = Size{navigation_minimum_width, navigation_minimum_height};
        registration.descriptor.maximum_size = Size{navigation_maximum_width, 0.0};
        registration.descriptor.close_button_visible = false;
        registration.descriptor.allowed.document_area = false;
        registration.descriptor.allowed.floating = false;
        registration.descriptor.allowed.closed = false;
        registration.descriptor.allowed.hidden = false;
        registration.descriptor.allowed.right = false;
        registration.descriptor.allowed.top = false;
        registration.descriptor.allowed.bottom = false;
        registration.descriptor.default_placement.kind = DockPlacementKind::docked;
        registration.descriptor.default_placement.side = DockSide::left;
        registration.descriptor.default_placement.ratio = navigation_ratio;
        registration.descriptor.default_placement.extent = navigation_strip_extent;
        registration.title = std::string(name);
        registration.factory = factory;
        static_cast<void>((*workspace_).register_panel(std::move(registration)));
    }
    DockPanelRegistration page{};
    page.descriptor.id = panel_id(prefix, page_panel_name);
    page.descriptor.kind = DockPanelKind::document;
    page.descriptor.minimum_size = Size{page_minimum_width, page_minimum_height};
    page.descriptor.close_button_visible = false;
    page.descriptor.allowed.floating = false;
    page.descriptor.allowed.closed = false;
    page.descriptor.allowed.hidden = false;
    page.descriptor.allowed.tabbed = false;
    page.title = std::string(page_panel_name);
    page.factory = factory;
    static_cast<void>((*workspace_).register_panel(std::move(page)));
    (*workspace_).set_document_tabs_shown(false);
    static_cast<void>((*workspace_).show_panel(panel_id(prefix, page_panel_name)));
    static_cast<void>((*workspace_).show_panel(panel_id(prefix, contents_panel_name)));
    const DockNodeId navigation = (*workspace_).layout().locate(panel_id(prefix, contents_panel_name)).stack;
    DockTransaction tabbed{};
    tabbed.origin = DockEditOrigin::program;
    tabbed.edits.push_back(DockEdit::dock_into(DockSubject::of_panel(panel_id(prefix, index_panel_name)), navigation));
    tabbed.edits.push_back(DockEdit::dock_into(DockSubject::of_panel(panel_id(prefix, search_panel_name)), navigation));
    tabbed.edits.push_back(DockEdit::select(panel_id(prefix, contents_panel_name)));
    static_cast<void>((*workspace_).apply(tabbed));
    (*workspace_).layout().set_user_docking_locked(true);
    dock_site_ = make_control<DockSite>(StableId(prefix + ".dock"), *workspace_);

    add_child(hide_button_);
    add_child(back_button_);
    add_child(forward_button_);
    add_child(home_button_);
    add_child(print_button_);
    add_child(find_button_);
    add_child(show_me_button_);
    add_child(presentation_button_);
    add_child(search_field_);
    add_child(language_button_);
    add_child(close_button_);
    add_child(dock_site_);

    on((*hide_button_).clicked(), *this, &HelpBookViewer::on_hide_clicked);
    on((*back_button_).clicked(), *this, &HelpBookViewer::on_back_clicked);
    on((*forward_button_).clicked(), *this, &HelpBookViewer::on_forward_clicked);
    on((*home_button_).clicked(), *this, &HelpBookViewer::on_home_clicked);
    on((*print_button_).clicked(), *this, &HelpBookViewer::on_print_clicked);
    on((*find_button_).clicked(), *this, &HelpBookViewer::on_find_clicked);
    on((*show_me_button_).clicked(), *this, &HelpBookViewer::on_show_me_clicked);
    on((*presentation_button_).clicked(), *this, &HelpBookViewer::on_presentation_clicked);
    on((*close_button_).clicked(), *this, &HelpBookViewer::on_close_clicked);
    on((*language_button_).clicked(), *this, &HelpBookViewer::on_language_clicked);
    on((*find_previous_button_).clicked(), *this, &HelpBookViewer::on_find_previous_clicked);
    on((*find_next_button_).clicked(), *this, &HelpBookViewer::on_find_next_clicked);
    on((*find_close_button_).clicked(), *this, &HelpBookViewer::on_find_close_clicked);
    on((*contents_tree_).item_activated(), *this, &HelpBookViewer::on_contents_activated);
    on((*contents_tree_).selection_changed(), *this, &HelpBookViewer::on_contents_selected);
    on((*index_field_).text_changed(), *this, &HelpBookViewer::on_index_text);
    on((*index_list_).item_activated(), *this, &HelpBookViewer::on_index_activated);
    on((*index_chooser_).item_activated(), *this, &HelpBookViewer::on_chooser_activated);
    on((*search_field_).text_changed(), *this, &HelpBookViewer::on_search_text);
    on((*search_field_).committed(), *this, &HelpBookViewer::on_search_committed);
    on((*search_list_).item_activated(), *this, &HelpBookViewer::on_search_activated);
    on((*find_field_).text_changed(), *this, &HelpBookViewer::on_find_text);
    on((*find_field_).committed(), *this, &HelpBookViewer::on_find_committed);
    on((*book_).link_activated(), *this, &HelpBookViewer::on_link);
    on((*book_).link_hovered(), *this, &HelpBookViewer::on_link_hovered);
    apply_labels();
}

// The workspace's factory: each panel's content, made with the tree.
void HelpBookViewer::create_panel(DockPanelCreation& creation) {
    const std::string prefix(stable_id().value());
    if (creation.panel == panel_id(prefix, contents_panel_name)) {
        creation.content = contents_panel_;
    } else if (creation.panel == panel_id(prefix, index_panel_name)) {
        creation.content = index_panel_;
    } else if (creation.panel == panel_id(prefix, search_panel_name)) {
        creation.content = search_panel_;
    } else if (creation.panel == panel_id(prefix, page_panel_name)) {
        creation.content = page_panel_;
    }
}

// --- Section and pages ----------------------------------------------------------------

// Commit last (state hunt N4): the section's text is checked and every list
// it fills is built first; the contents tree, which checks its own rows and
// refuses before it changes, is filled next; only then do the members and
// the other lists change, which can no longer refuse.
void HelpBookViewer::set_section(std::shared_ptr<const HelpBookSection> section) {
    require_mutable();
    if (section) {
        require_utf8_section(*section);
    }
    std::vector<TreeViewItem> contents = contents_items_of(section.get());
    IndexListing listing = index_listing_of(section.get());
    std::vector<IndexRow> rows;
    rows.reserve(listing.rows.size());
    for (const IndexListing::Row& row : listing.rows) {
        rows.push_back(IndexRow{row.first, row.count});
    }
    {
        const FlagScope syncing(syncing_contents_);
        (*contents_tree_).set_items(std::move(contents));
    }
    section_ = std::move(section);
    history_.clear();
    history_position_ = 0U;
    search_addresses_.clear();
    last_hit_count_ = 0U;
    last_search_refused_ = false;
    (*search_list_).items = std::vector<std::string>{};
    close_chooser();
    index_rows_ = std::move(rows);
    (*index_list_).items = std::move(listing.texts);
    const std::string start = home_page();
    if (start.empty()) {
        (*book_).show_page(HelpPageModel{});
    } else {
        navigate_to(start, {}, true);
    }
    refresh_buttons();
}

void HelpBookViewer::set_home(std::string stable_id) {
    require_mutable();
    home_ = std::move(stable_id);
    refresh_buttons();
}

std::string HelpBookViewer::home_page() const {
    if (!section_) {
        return {};
    }
    const HelpBookSection& section = *section_;
    if (!home_.empty() && section.find(home_).present()) {
        return home_;
    }
    for (const HelpContentsNode& node : section.contents.nodes) {
        if (section.find(node.stable_id).present()) {
            return node.stable_id;
        }
    }
    if (!section.records.empty()) {
        return section.records.front().stable_id;
    }
    return {};
}

std::string HelpBookViewer::record_title(std::string_view stable_id) const {
    const std::string title = record_title_in(section_.get(), stable_id);
    return title;
}

bool HelpBookViewer::show(std::string_view stable_id, std::string_view anchor) {
    require_mutable();
    // A page is a record with a node in the contents; a control with no
    // body has a record but no page.
    if (!section_ || (*section_).contents.find(stable_id) == help_no_parent) {
        return false;
    }
    navigate_to(stable_id, anchor, true);
    return true;
}

bool HelpBookViewer::show_address(std::string_view address) {
    const std::size_t hash = address.find('#');
    if (hash == std::string_view::npos) {
        return show(address);
    }
    return show(address.substr(0U, hash), address.substr(hash + 1U));
}

void HelpBookViewer::navigate_to(std::string_view entry, std::string_view fragment, bool record_history) {
    const std::string page(entry);
    const bool same_page = !history_.empty() && history_[history_position_] == page;
    const bool results = page.starts_with(search_page_prefix);
    if (!same_page || !record_history) {
        (*book_).set_highlight({});
        if (results) {
            show_results_page(std::string_view(page).substr(search_page_prefix.size()));
        } else {
            (*book_).show_record(*section_, page, fragment);
        }
    } else if (!fragment.empty()) {
        (*book_).scroll_to_anchor(fragment);
    }
    if (record_history && !same_page) {
        if (!history_.empty()) {
            history_.resize(history_position_ + 1U);
        }
        history_.push_back(page);
        if (history_.size() > maximum_history) {
            history_.erase(history_.begin());
        }
        history_position_ = history_.size() - 1U;
    }
    if (!results) {
        locate();
    }
    ++navigations_;
    if (find_bar_visible_) {
        on_find_text((*find_field_).text.read());
    }
    refresh_buttons();
    publish_status(results ? labels_.results : record_title(page) + "   (" + page + ")");
    gui_forms::detail::call_out_last(navigated_, page);
}

void HelpBookViewer::locate() {
    const std::string page = current_page();
    if (!section_ || page.empty()) {
        return;
    }
    // find answers help_no_parent for a page with no node: nothing to locate.
    const std::uint32_t node = (*section_).contents.find(page);
    if (node == help_no_parent || node >= (*section_).contents.nodes.size()) {
        return;
    }
    // Open the books above the page, then select it, without navigating.
    const FlagScope syncing(syncing_contents_);
    std::uint32_t parent = (*section_).contents.nodes[node].parent;
    std::size_t steps = 0U;
    while (parent != help_no_parent && steps < (*section_).contents.nodes.size()) {
        (*contents_tree_).set_expanded((*section_).contents.nodes[parent].stable_id, true);
        parent = (*section_).contents.nodes[parent].parent;
        ++steps;
    }
    (*contents_tree_).selected_id = page;
}

std::string HelpBookViewer::current_page() const {
    if (history_.empty()) {
        return {};
    }
    return history_[history_position_];
}

bool HelpBookViewer::back() {
    require_mutable();
    if (!can_go_back()) {
        return false;
    }
    --history_position_;
    navigate_to(history_[history_position_], {}, false);
    return true;
}

bool HelpBookViewer::forward() {
    require_mutable();
    if (!can_go_forward()) {
        return false;
    }
    ++history_position_;
    navigate_to(history_[history_position_], {}, false);
    return true;
}

bool HelpBookViewer::home() {
    const std::string start = home_page();
    if (start.empty()) {
        return false;
    }
    return show(start);
}

void HelpBookViewer::adopt_history(const HelpBookViewer& other) {
    require_mutable();
    if (&other == this || !section_ || other.history_.empty()) {
        return;
    }
    history_ = other.history_;
    history_position_ = std::min(other.history_position_, history_.size() - 1U);
    set_navigation_visible(other.navigation_visible_);
    navigate_to(history_[history_position_], {}, false);
}

// --- Tabs -------------------------------------------------------------------------------

void HelpBookViewer::select_tab(HelpNavigationTab tab) {
    require_mutable();
    std::string_view name = contents_panel_name;
    if (tab == HelpNavigationTab::index) {
        name = index_panel_name;
    } else if (tab == HelpNavigationTab::search) {
        name = search_panel_name;
    } else if (tab != HelpNavigationTab::contents) {
        throw std::invalid_argument("help navigation tab is outside the viewer's tabs");
    }
    if (!navigation_visible_) {
        set_navigation_visible(true);
    }
    const std::string prefix(stable_id().value());
    DockTransaction selected{};
    selected.origin = DockEditOrigin::program;
    selected.edits.push_back(DockEdit::select(panel_id(prefix, name)));
    static_cast<void>((*workspace_).apply(selected));
}

HelpNavigationTab HelpBookViewer::selected_tab() const {
    const std::string prefix(stable_id().value());
    const DockLayout& layout = (*workspace_).layout();
    const DockNode* const stack = layout.find_node(layout.locate(panel_id(prefix, contents_panel_name)).stack);
    if (stack == nullptr || (*stack).selected >= (*stack).panels.size()) {
        return HelpNavigationTab::contents;
    }
    const DockPanelId& selected = (*stack).panels[(*stack).selected];
    if (selected == panel_id(prefix, index_panel_name)) {
        return HelpNavigationTab::index;
    }
    if (selected == panel_id(prefix, search_panel_name)) {
        return HelpNavigationTab::search;
    }
    return HelpNavigationTab::contents;
}

void HelpBookViewer::show_contents() {
    select_tab(HelpNavigationTab::contents);
    locate();
    focus_child(contents_tree_);
}

// The field refuses text that is not UTF-8; checked before the tab moves
// (state hunt N4).
void HelpBookViewer::show_index(std::string_view keyword) {
    if (!utf8(keyword)) {
        throw std::invalid_argument("help index keyword must be valid UTF-8");
    }
    select_tab(HelpNavigationTab::index);
    const std::string typed(keyword);
    (*index_field_).text = typed;
    on_index_text(typed);
    focus_child(index_field_);
}

void HelpBookViewer::show_search(std::string_view text) {
    if (!utf8(text)) {
        throw std::invalid_argument("help search text must be valid UTF-8");
    }
    const std::string typed(text);
    (*search_field_).text = typed;
    on_search_committed(typed);
}

// --- Contents -----------------------------------------------------------------------------

void HelpBookViewer::on_contents_activated(const std::string& stable_id) {
    if (syncing_contents_) {
        return;
    }
    show(stable_id);
}

void HelpBookViewer::on_contents_selected(const TreeSelectionChange& change) {
    if (syncing_contents_ || change.current_id.empty()) {
        return;
    }
    show(change.current_id);
}

// --- Index ----------------------------------------------------------------------------------

void HelpBookViewer::on_index_text(const std::string& text) {
    close_chooser();
    if (!section_ || index_rows_.empty()) {
        return;
    }
    std::string folded;
    fold_help_text(text, folded);
    const std::size_t position = (*section_).keyword_position(folded);
    std::size_t row = index_rows_.size() - 1U;
    for (std::size_t index = 0U; index < index_rows_.size(); ++index) {
        if (index_rows_[index].first + std::max<std::size_t>(index_rows_[index].count, 1U) > position) {
            row = index;
            break;
        }
    }
    (*index_list_).select_index(row);
}

bool HelpBookViewer::open_index_row(std::size_t row) {
    require_mutable();
    if (!section_ || row >= index_rows_.size()) {
        return false;
    }
    // A heading row (a keyword with only subkeywords) opens the row below
    // it, its first subkeyword, which index_listing_of puts there.
    const std::size_t opened = index_rows_[row].count == 0U && row + 1U < index_rows_.size() ? row + 1U : row;
    const IndexRow index_row = index_rows_[opened];
    if (index_row.count == 0U) {
        return true;
    }
    std::vector<std::uint32_t> records;
    for (std::size_t entry = index_row.first; entry < index_row.first + index_row.count; ++entry) {
        const std::uint32_t record = (*section_).keywords[entry].record;
        if (std::find(records.begin(), records.end(), record) == records.end()) {
            records.push_back(record);
        }
    }
    if (records.size() == 1U) {
        close_chooser();
        return show((*section_).records[records.front()].stable_id);
    }
    // Several topics: the chooser lists them (CHM's Topics Found).
    chooser_ = std::move(records);
    std::vector<std::string> titles;
    titles.reserve(chooser_.size());
    for (const std::uint32_t record : chooser_) {
        titles.push_back(record_title((*section_).records[record].stable_id));
    }
    (*index_chooser_).items = std::move(titles);
    (*index_chooser_).visible = true;
    (*index_panel_).invalidate(Dirty::layout);
    (*index_chooser_).select_index(0U);
    focus_child(index_chooser_);
    return true;
}

void HelpBookViewer::close_chooser() {
    chooser_.clear();
    if (!index_chooser_ || !(*index_chooser_).visible.read()) {
        return;
    }
    (*index_chooser_).items = std::vector<std::string>{};
    (*index_chooser_).visible = false;
    (*index_panel_).invalidate(Dirty::layout);
}

std::vector<std::string> HelpBookViewer::chooser_records() const {
    std::vector<std::string> ids;
    if (!section_) {
        return ids;
    }
    ids.reserve(chooser_.size());
    for (const std::uint32_t record : chooser_) {
        ids.push_back((*section_).records[record].stable_id);
    }
    return ids;
}

bool HelpBookViewer::open_chooser_entry(std::size_t entry) {
    require_mutable();
    if (!section_ || entry >= chooser_.size()) {
        return false;
    }
    const std::string target = (*section_).records[chooser_[entry]].stable_id;
    return show(target);
}

void HelpBookViewer::on_index_activated(std::size_t row) { open_index_row(row); }

void HelpBookViewer::on_chooser_activated(std::size_t entry) { open_chooser_entry(entry); }

// --- Search -----------------------------------------------------------------------------------

// The Search tab's list from a search: the names groups as typed, or every
// group's hits.
void HelpBookViewer::fill_search_list(const HelpSearchFound& found, bool names_only) {
    const HelpIndex& index = *(*section_).index;
    std::vector<std::string> rows;
    std::vector<std::string> addresses;
    const std::size_t groups = names_only ? static_cast<std::size_t>(HelpSearchGroup::name_near) + 1U
                                          : help_search_group_count;
    for (std::size_t group = 0U; group < groups; ++group) {
        for (const HelpSearchHit& hit : found.groups[group]) {
            if (names_only && rows.size() >= names_listed) {
                break;
            }
            const std::string address = place_target(index, hit.section);
            if (std::find(addresses.begin(), addresses.end(), address) != addresses.end()) {
                continue;
            }
            std::string row = index.title(hit.section);
            const std::string crumb = index.crumb(hit.section);
            if (crumb != row) {
                row += "  \xE2\x80\x94 ";
                row += crumb;
            }
            rows.push_back(std::move(row));
            addresses.push_back(address);
        }
    }
    search_addresses_ = std::move(addresses);
    (*search_list_).items = std::move(rows);
}

void HelpBookViewer::list_names(std::string_view text) {
    ++name_lists_;
    if (!section_ || !(*section_).index) {
        search_addresses_.clear();
        (*search_list_).items = std::vector<std::string>{};
        return;
    }
    HelpSearchRequest request{};
    request.query = std::string(text);
    request.names_only = true;
    const HelpSearchOutcome outcome = (*(*section_).index).find(request);
    const HelpSearchFound* const found = outcome.found_result();
    if (found == nullptr) {
        search_addresses_.clear();
        (*search_list_).items = std::vector<std::string>{};
        return;
    }
    fill_search_list(*found, true);
}

// The results page of `query`: every group with its hits, each its
// place, snippet and why, then the notes and what was searched. Made as a
// help page (Markdown), so it lays out, finds and copies as any page.
void HelpBookViewer::show_results_page(std::string_view query) {
    ++searches_;
    last_hit_count_ = 0U;
    last_search_refused_ = false;
    std::string body;
    std::string title = labels_.results;
    if (!query.empty()) {
        title += ": ";
        title += query;
    }
    const HelpIndex* const index = section_ ? (*section_).index.get() : nullptr;
    if (index == nullptr) {
        last_search_refused_ = true;
        append_escaped(body, labels_.nothing_found);
    } else {
        HelpSearchRequest request{};
        request.query = std::string(query);
        const HelpSearchOutcome outcome = (*index).find(request);
        const HelpSearchFound* const found = outcome.found_result();
        const HelpSearchRefusal* const refusal = outcome.refusal();
        if (found == nullptr) {
            last_search_refused_ = true;
            append_escaped(body, refusal != nullptr ? (*refusal).message : labels_.nothing_found);
            body += "\n";
        } else {
            last_hit_count_ = (*found).hit_count();
            fill_search_list(*found, false);
            if (last_hit_count_ == 0U) {
                append_escaped(body, labels_.nothing_found);
                body += "\n\n";
            }
            for (std::size_t group = 0U; group < help_search_group_count; ++group) {
                const std::vector<HelpSearchHit>& hits = (*found).groups[group];
                if (hits.empty()) {
                    continue;
                }
                body += "## ";
                append_escaped(body, help_search_group_label(static_cast<HelpSearchGroup>(group)));
                body += " (" + decimal(hits.size()) + ")\n\n";
                for (std::size_t at = 0U; at < hits.size() && at < results_per_group; ++at) {
                    const HelpSearchHit& hit = hits[at];
                    body += "- [";
                    append_escaped(body, (*index).title(hit.section));
                    body += "](<";
                    body += place_target(*index, hit.section);
                    body += ">)";
                    const std::string crumb = (*index).crumb(hit.section);
                    if (crumb != (*index).title(hit.section)) {
                        body += " \xE2\x80\x94 ";
                        append_escaped(body, crumb);
                    }
                    body += "  \n  ";
                    append_escaped(body, (*index).snippet(hit));
                    body += " *";
                    append_escaped(body, hit.why);
                    body += "*\n";
                }
                body += "\n";
            }
            for (const std::string& note : (*found).notes) {
                body += "*";
                append_escaped(body, note);
                body += "*\n\n";
            }
        }
    }
    HelpPageModel page{};
    const std::string page_id = std::string(search_page_prefix) + std::string(query);
    static_cast<void>(build_help_page(page_id, title, body, page));
    (*book_).show_page(std::move(page));
    std::string folded;
    fold_help_text(query, folded);
    std::vector<std::string_view> words;
    split_help_words(folded, words);
    std::vector<std::string> marked;
    marked.reserve(words.size());
    for (const std::string_view word : words) {
        marked.emplace_back(word);
    }
    (*book_).set_highlight(std::move(marked));
}

std::vector<std::string> HelpBookViewer::search_results() const {
    std::vector<std::string> addresses = search_addresses_;
    return addresses;
}

bool HelpBookViewer::open_search_result(std::size_t result) {
    require_mutable();
    if (result >= search_addresses_.size()) {
        return false;
    }
    const std::string address = search_addresses_[result];
    return show_address(address);
}

// As the user types: the names list, once per keystroke (help plan 2.5).
void HelpBookViewer::on_search_text(const std::string& text) {
    if (selected_tab() != HelpNavigationTab::search && !text.empty()) {
        select_tab(HelpNavigationTab::search);
    }
    list_names(text);
}

void HelpBookViewer::on_search_committed(const std::string& text) {
    if (text.empty()) {
        return;
    }
    select_tab(HelpNavigationTab::search);
    navigate_to(std::string(search_page_prefix) + text, {}, true);
}

void HelpBookViewer::on_search_activated(std::size_t result) { open_search_result(result); }

// --- Find in page ---------------------------------------------------------------------------

void HelpBookViewer::show_find(std::string_view text) {
    require_mutable();
    if (!utf8(text)) {
        throw std::invalid_argument("help find text must be valid UTF-8");
    }
    if (!find_bar_visible_) {
        find_bar_visible_ = true;
        (*find_field_).visible = true;
        (*find_previous_button_).visible = true;
        (*find_next_button_).visible = true;
        (*find_count_).visible = true;
        (*find_close_button_).visible = true;
        (*page_panel_).invalidate(Dirty::layout);
    }
    if (!text.empty()) {
        (*find_field_).text = std::string(text);
    }
    on_find_text((*find_field_).text.read());
    focus_child(find_field_);
}

void HelpBookViewer::hide_find() {
    require_mutable();
    if (!find_bar_visible_) {
        return;
    }
    find_bar_visible_ = false;
    (*find_field_).visible = false;
    (*find_previous_button_).visible = false;
    (*find_next_button_).visible = false;
    (*find_count_).visible = false;
    (*find_close_button_).visible = false;
    (*book_).clear_find();
    (*page_panel_).invalidate(Dirty::layout);
    focus_child(book_);
}

void HelpBookViewer::on_find_text(const std::string& text) {
    const std::size_t count = (*book_).find(text, false);
    (*find_count_).text = text.empty() ? std::string() : decimal((*book_).find_position()) + " / " +
                                                             decimal(count);
}

void HelpBookViewer::on_find_committed(const std::string& text) {
    static_cast<void>(text);
    (*book_).find_next();
    (*find_count_).text = decimal((*book_).find_position()) + " / " + decimal((*book_).find_count());
}

void HelpBookViewer::on_find_previous_clicked(ButtonBase& button) {
    static_cast<void>(button);
    (*book_).find_previous();
    (*find_count_).text = decimal((*book_).find_position()) + " / " + decimal((*book_).find_count());
}

void HelpBookViewer::on_find_next_clicked(ButtonBase& button) {
    static_cast<void>(button);
    on_find_committed((*find_field_).text.read());
}

void HelpBookViewer::on_find_close_clicked(ButtonBase& button) {
    static_cast<void>(button);
    hide_find();
}

// --- Show me ----------------------------------------------------------------------------------

// The control the page shown is about: its own when the page is a part of
// the program's structure, else the first control its body shows.
std::string HelpBookViewer::control_of_page() const {
    const std::string page = current_page();
    if (!section_ || page.empty() || page.starts_with(search_page_prefix)) {
        return {};
    }
    const std::uint32_t node = (*section_).contents.find(page);
    if (node != help_no_parent && node < (*section_).contents.nodes.size() &&
        !(*section_).contents.nodes[node].topic) {
        return page;
    }
    for (const HelpPageLink& link : (*book_).page().links) {
        if (link.kind == HelpLinkKind::show) {
            return link.target;
        }
    }
    return {};
}

bool HelpBookViewer::page_names_control() const { return !control_of_page().empty(); }

bool HelpBookViewer::show_me() {
    require_mutable();
    const std::string control = control_of_page();
    if (control.empty()) {
        return false;
    }
    HelpLinkActivation activation{};
    activation.page = current_page();
    activation.kind = HelpLinkKind::show;
    activation.target = control;
    gui_forms::detail::call_out_last(show_requested_, activation);
    return true;
}

void HelpBookViewer::set_status(std::string text) {
    require_mutable();
    publish_status(std::move(text));
    static_cast<detail::HelpStatusStrip&>(*status_label_).set_announcing(true);
}

void HelpBookViewer::publish_status(std::string text) {
    static_cast<detail::HelpStatusStrip&>(*status_label_).set_announcing(false);
    if (text == status_) {
        return;
    }
    status_ = std::move(text);
    (*status_label_).text = status_;
    const std::string published = status_;
    gui_forms::detail::call_out_last(status_changed_, published);
}

// Hover changes the status text only (help plan 2.5).
void HelpBookViewer::on_link_hovered(const HelpLinkHover& hover) {
    if (hover.link.absent()) {
        const std::string page = current_page();
        publish_status(page.starts_with(search_page_prefix) ? labels_.results
                                                             : record_title(page) + "   (" + page + ")");
        return;
    }
    std::string text;
    switch (hover.kind) {
    case HelpLinkKind::show:
        text = labels_.show_me + ": " + record_title(hover.target) + "   (" + hover.target + ")";
        break;
    case HelpLinkKind::topic:
    case HelpLinkKind::popup:
        text = record_title(hover.target) + "   (" + hover.target +
               (hover.fragment.empty() ? std::string() : "#" + hover.fragment) + ")";
        break;
    case HelpLinkKind::external:
    case HelpLinkKind::image:
    default:
        text = hover.target;
        break;
    }
    publish_status(std::move(text));
}

// --- Top bar --------------------------------------------------------------------------------------

void HelpBookViewer::on_back_clicked(ButtonBase& button) {
    static_cast<void>(button);
    back();
}

void HelpBookViewer::on_forward_clicked(ButtonBase& button) {
    static_cast<void>(button);
    forward();
}

void HelpBookViewer::on_home_clicked(ButtonBase& button) {
    static_cast<void>(button);
    home();
}

void HelpBookViewer::on_print_clicked(ButtonBase& button) {
    static_cast<void>(button);
    static_cast<void>(request_print(current_page()));
}

bool HelpBookViewer::request_print(const std::string& page) {
    if (page.empty() || page.starts_with(search_page_prefix)) {
        return false;
    }
    HelpPrintRequest request{};
    request.page = page;
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), print_requested_, request)) {
        return false;
    }
    if (!request.handled) {
        print_page(request.page);
    }
    return true;
}

// The page shown goes to the host's print facility through the print
// dialog: its sheets are laid out now and rendered as the facility asks.
void HelpBookViewer::print_page(const std::string& page) {
    if (!book_ || page != current_page() || !PrintDialog::available(*this)) {
        return;
    }
    if (!print_dialog_) {
        print_dialog_ =
            gui_forms::detail::make_library_shared<PrintDialog>(StableId(std::string(stable_id().value()) + ".print"));
        on((*print_dialog_).closed(), *this, &HelpBookViewer::on_print_closed);
    }
    if ((*print_dialog_).is_open()) {
        return;
    }
    HelpPrintOptions options{};
    if (!labels_.print_footer.empty()) {
        options.footer_format = labels_.print_footer;
    }
    const std::shared_ptr<HelpPageSheets> sheets =
        gui_forms::detail::make_library_shared<HelpPageSheets>(book_, options);
    if (!(*sheets).prepare()) {
        return;
    }
    const std::string title = record_title_in(section_.get(), page);
    static_cast<void>((*print_dialog_).print(shared_from_this(), title, options.sheet, sheets));
}

void HelpBookViewer::on_print_closed(const PrintDialogResult& result) {
    if (result.outcome == PrintDialogOutcome::failed) {
        publish_status(labels_.print_failed);
    }
}

void HelpBookViewer::on_attached_to_window() {
    Control::on_attached_to_window();
    refresh_buttons();
}

void HelpBookViewer::on_hide_clicked(ButtonBase& button) {
    static_cast<void>(button);
    set_navigation_visible(!navigation_visible_);
}

void HelpBookViewer::on_find_clicked(ButtonBase& button) {
    static_cast<void>(button);
    if (find_bar_visible_) {
        hide_find();
    } else {
        show_find();
    }
}

void HelpBookViewer::on_show_me_clicked(ButtonBase& button) {
    static_cast<void>(button);
    static_cast<void>(show_me());
}

void HelpBookViewer::on_presentation_clicked(ButtonBase& button) {
    static_cast<void>(button);
    gui_forms::detail::call_out_last(presentation_requested_);
}

void HelpBookViewer::on_close_clicked(ButtonBase& button) {
    static_cast<void>(button);
    gui_forms::detail::call_out_last(close_requested_);
}

void HelpBookViewer::on_language_clicked(ButtonBase& button) {
    static_cast<void>(button);
    gui_forms::detail::call_out_last(built_in_language_requested_);
}

void HelpBookViewer::refresh_buttons() {
    if (!back_button_) {
        return;
    }
    const std::string page = current_page();
    const bool has_page = !page.empty() && !page.starts_with(search_page_prefix);
    // Without its bar (set_bar_visible) none of the bar's controls shows.
    const bool bar = bar_visible_;
    (*back_button_).enabled = can_go_back();
    (*forward_button_).enabled = can_go_forward();
    (*home_button_).enabled = !home_page().empty();
    (*print_button_).enabled = has_page;
    (*hide_button_).visible = bar;
    (*back_button_).visible = bar;
    (*forward_button_).visible = bar;
    (*home_button_).visible = bar;
    (*find_button_).visible = bar;
    (*search_field_).visible = bar;
    // Absent, not dead, where the host does not print; a handler of
    // print_requested prints where it does.
    (*print_button_).visible = bar && PrintDialog::available(*this);
    // Absent, not dead, where nothing carries Show me out.
    (*show_me_button_).visible = bar && show_me_visible_;
    (*show_me_button_).enabled = page_names_control();
    (*hide_button_).text = navigation_visible_ ? labels_.hide : labels_.show;
    (*presentation_button_).text =
        presentation_ == HelpViewerPresentation::window ? labels_.dock : labels_.window;
    (*presentation_button_).visible = bar && presentation_switch_visible_;
    (*close_button_).visible = bar && presentation_ == HelpViewerPresentation::docked;
    (*language_button_).visible = bar && !labels_.built_in_language.empty();
}

void HelpBookViewer::apply_labels() {
    if (!back_button_) {
        return;
    }
    (*back_button_).text = labels_.back;
    (*forward_button_).text = labels_.forward;
    (*home_button_).text = labels_.home;
    (*print_button_).text = labels_.print;
    (*find_button_).text = labels_.find;
    (*show_me_button_).text = labels_.show_me;
    (*language_button_).text = labels_.built_in_language;
    (*close_button_).text = "\xC3\x97";
    (*close_button_).accessible_name = labels_.close;
    (*find_previous_button_).text = labels_.find_previous;
    (*find_next_button_).text = labels_.find_next;
    (*find_close_button_).accessible_name = labels_.close;
    (*index_field_).placeholder_text = labels_.index_placeholder;
    (*search_field_).placeholder_text = labels_.search_placeholder;
    (*find_field_).placeholder_text = labels_.find_placeholder;
    (*search_field_).accessible_name = labels_.search;
    (*find_field_).accessible_name = labels_.find;
    (*contents_tree_).accessible_name = labels_.contents;
    (*index_list_).accessible_name = labels_.index;
    (*search_list_).accessible_name = labels_.search;
    const std::string prefix(stable_id().value());
    static_cast<void>((*workspace_).set_panel_title(panel_id(prefix, contents_panel_name), labels_.contents));
    static_cast<void>((*workspace_).set_panel_title(panel_id(prefix, index_panel_name), labels_.index));
    static_cast<void>((*workspace_).set_panel_title(panel_id(prefix, search_panel_name), labels_.search));
    refresh_buttons();
    invalidate(Dirty::layout);
}

void HelpBookViewer::set_labels(HelpBookViewerLabels labels) {
    require_mutable();
    labels_ = std::move(labels);
    apply_labels();
}

void HelpBookViewer::set_images(std::vector<HelpBookImage> images) {
    require_mutable();
    (*book_).set_images(std::move(images));
}

void HelpBookViewer::set_presentation(HelpViewerPresentation presentation) {
    require_mutable();
    if (presentation != HelpViewerPresentation::window && presentation != HelpViewerPresentation::docked) {
        throw std::invalid_argument("help viewer presentation is outside its values");
    }
    if (presentation_ == presentation) {
        return;
    }
    presentation_ = presentation;
    refresh_buttons();
    invalidate(Dirty::layout);
}

void HelpBookViewer::set_presentation_switch_visible(bool shown) {
    require_mutable();
    if (presentation_switch_visible_ == shown) {
        return;
    }
    presentation_switch_visible_ = shown;
    refresh_buttons();
    invalidate(Dirty::layout);
}

void HelpBookViewer::set_bar_visible(bool shown) {
    require_mutable();
    if (bar_visible_ == shown) {
        return;
    }
    bar_visible_ = shown;
    refresh_buttons();
    invalidate(Dirty::layout);
}

void HelpBookViewer::set_show_me_visible(bool shown) {
    require_mutable();
    if (show_me_visible_ == shown) {
        return;
    }
    show_me_visible_ = shown;
    refresh_buttons();
    invalidate(Dirty::layout);
}

// Hide pins the navigation stack out to the left edge as a side strip;
// Show returns it. The program's edits, which the docking lock admits.
void HelpBookViewer::set_navigation_visible(bool visible) {
    require_mutable();
    if (navigation_visible_ == visible) {
        return;
    }
    const std::string prefix(stable_id().value());
    const DockNodeId stack = (*workspace_).layout().locate(panel_id(prefix, contents_panel_name)).stack;
    DockTransaction transaction{};
    transaction.origin = DockEditOrigin::program;
    if (visible) {
        transaction.edits.push_back(DockEdit::unpin(stack));
    } else {
        transaction.edits.push_back(
            DockEdit::auto_hide(DockSubject::of_stack(stack), DockSide::left, navigation_strip_extent));
    }
    const DockTransactionResult result = (*workspace_).apply(transaction);
    if (!result.applied) {
        return;
    }
    navigation_visible_ = visible;
    refresh_buttons();
}

// --- Links ----------------------------------------------------------------------------------------

void HelpBookViewer::on_link(HelpLinkActivation& activation) {
    switch (activation.kind) {
    case HelpLinkKind::topic:
        if (activation.target.empty() || activation.target == current_page()) {
            activation.handled = (*book_).scroll_to_anchor(activation.fragment);
            return;
        }
        (*book_).mark_visited(activation.target);
        activation.handled = show(activation.target, activation.fragment);
        return;
    case HelpLinkKind::popup:
        (*book_).mark_visited(activation.target);
        gui_forms::detail::call_out_last(popup_requested_, activation);
        return;
    case HelpLinkKind::show:
        // Show me reveals and rings the control; it invokes nothing. The
        // link is taken whatever the handler does.
        activation.handled = true;
        gui_forms::detail::call_out_last(show_requested_, activation);
        return;
    case HelpLinkKind::external:
        gui_forms::detail::call_out_last(external_link_, activation);
        return;
    case HelpLinkKind::image:
        return;
    default:
        // An enumerator outside the declared set (a corrupt value) does nothing.
        break;
    }
}

// --- Focus and keys -------------------------------------------------------------------------------

void HelpBookViewer::focus_child(const Control::Ptr& child) {
    SurfaceRoot* const root = surface_root();
    if (root == nullptr || !child) {
        return;
    }
    (*root).request_focus(child);
}

bool HelpBookViewer::page_holds_focus() const {
    SurfaceRoot* const root = surface_root();
    if (root == nullptr) {
        return false;
    }
    Control::Ptr control = (*root).focused_control();
    // The focused control's ancestors, bounded by the tree's depth.
    std::size_t steps = 0U;
    while (control && steps < 256U) {
        if (control.get() == page_panel_.get()) {
            return true;
        }
        control = (*control).parent();
        ++steps;
    }
    return false;
}

void HelpBookViewer::on_key_preview(KeyEvent& event) {
    Control::on_key_preview(event);
    if (event.handled || event.action != KeyAction::down) {
        return;
    }
    const std::uint32_t key = event.physical_key;
    if (event.modifiers == Modifier::alt) {
        if (key == PhysicalKey::c) {
            show_contents();
        } else if (key == PhysicalKey::n) {
            select_tab(HelpNavigationTab::index);
            focus_child(index_field_);
        } else if (key == PhysicalKey::s) {
            select_tab(HelpNavigationTab::search);
            // The field is in the bar; without it the program's own field
            // is the program's to focus.
            if (bar_visible_) {
                focus_child(search_field_);
            }
        } else if (key == PhysicalKey::left) {
            back();
        } else if (key == PhysicalKey::right) {
            forward();
        } else if (key == PhysicalKey::home) {
            home();
        } else {
            return;
        }
        event.handled = true;
        return;
    }
    if ((event.modifiers == Modifier::control || event.modifiers == Modifier::meta) && key == PhysicalKey::f) {
        show_find();
        event.handled = true;
        return;
    }
    if (event.modifiers == Modifier::none && key == PhysicalKey::escape && find_bar_visible_) {
        hide_find();
        event.handled = true;
        return;
    }
    if (event.modifiers == Modifier::control && key == PhysicalKey::p) {
        if (!request_print(current_page())) {
            return;
        }
        event.handled = true;
        return;
    }
    // F6 is the viewer's: between the navigation pane and the page, so a
    // viewer docked inside a program's own DockSite never passes it to the
    // outer site's pane cycle.
    if (event.modifiers == Modifier::none && key == PhysicalKey::f6) {
        if (page_holds_focus() && navigation_visible_) {
            switch (selected_tab()) {
            case HelpNavigationTab::contents:
                focus_child(contents_tree_);
                break;
            case HelpNavigationTab::index:
                focus_child(index_field_);
                break;
            case HelpNavigationTab::search:
                focus_child(search_list_);
                break;
            default:
                // An enumerator outside the declared set (a corrupt value) does nothing.
                break;
            }
        } else {
            focus_child(book_);
        }
        event.handled = true;
    }
}

// --- Layout -----------------------------------------------------------------------------------------

Size HelpBookViewer::measure(Size available) {
    const double width = std::isfinite(available.width) ? std::min(available.width, preferred_width) : preferred_width;
    const double height =
        std::isfinite(available.height) ? std::min(available.height, preferred_height) : preferred_height;
    return Size{width, height};
}

// The top bar's commands from the left; the search field, the way back and
// the close box from the right; the docking site below.
void HelpBookViewer::arrange(Rect final_bounds) {
    arrange_self(final_bounds);
    if (!dock_site_) {
        return;
    }
    const Control::Ptr lifetime = shared_from_this();
    const double unbounded = std::numeric_limits<double>::infinity();
    const double button_top = (toolbar_height - toolbar_button_height) / 2.0;
    double right = final_bounds.width - viewer_margin;
    // Held: the viewer's own top bar buttons, library-made; their measure
    // runs no application code.
    const stx::Array<Control::Ptr, 2> trailing{close_button_, language_button_};
    for (const Control::Ptr& command : trailing.view()) {
        if (!(*command).visible.read()) {
            continue;
        }
        const Size wanted = detail::call_out_held_to(&Control::measure, *command, Size{unbounded, toolbar_button_height});
        const double width = std::max(wanted.width, toolbar_button_minimum);
        right -= width;
        set_child_layout(command, Rect{right, button_top, width, toolbar_button_height});
        right -= viewer_gap;
    }
    const stx::Array<Control::Ptr, 8> commands{hide_button_,  back_button_,     forward_button_, home_button_,
                                               print_button_, find_button_, show_me_button_, presentation_button_};
    double left = viewer_margin;
    for (const Control::Ptr& command : commands.view()) {
        if (!(*command).visible.read()) {
            continue;
        }
        const Size wanted = detail::call_out_held_to(&Control::measure, *command, Size{unbounded, toolbar_button_height});
        const double width = std::max(wanted.width, toolbar_button_minimum);
        set_child_layout(command, Rect{left, button_top, width, toolbar_button_height});
        left += width + viewer_gap;
    }
    if (bar_visible_) {
        const double field = std::clamp(right - left, 0.0, search_field_width);
        set_child_layout(search_field_,
                         Rect{right - field, (toolbar_height - field_height) / 2.0, field, field_height});
    }
    // Without the bar the docking site fills the viewer.
    const double top = bar_visible_ ? toolbar_height : 0.0;
    const double height = std::max(0.0, final_bounds.height - top);
    set_child_layout(dock_site_, Rect{0.0, top, final_bounds.width, height});
}

// --- Description ----------------------------------------------------------------------------------------

HelpBookViewerSnapshot HelpBookViewer::snapshot() const noexcept {
    HelpBookViewerSnapshot snapshot{};
    snapshot.history_size = history_.size();
    snapshot.history_position = history_position_;
    snapshot.navigations = navigations_;
    snapshot.searches = searches_;
    snapshot.name_lists = name_lists_;
    snapshot.last_hit_count = last_hit_count_;
    snapshot.last_search_refused = last_search_refused_;
    return snapshot;
}

SemanticDescriptor HelpBookViewer::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::pane;
    descriptor.name = accessible_name.read().empty() ? std::string("Help") : accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.exposed = true;
    return descriptor;
}

// The base control's parts and states under the viewer's catalog name:
// with the base anatomy the viewer stood in its descendants' ancestor
// chain as "control", and a rule such as GUI.Theme's
// `help-book-viewer help-book::part(paper)` never matched.
const ControlAnatomy& HelpBookViewer::anatomy() const noexcept {
    static const ControlAnatomy viewer{
        .control_id = "help_book_viewer",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = {},
        .item_systems = {},
    };
    return viewer;
}

void HelpBookViewer::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), help_book_viewer_interactions.begin(), help_book_viewer_interactions.end());
}

} // namespace gui_forms

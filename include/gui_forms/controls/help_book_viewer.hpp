#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/controls/help_book.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/help/help_index/help_index.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"
#include "gui_forms/text/localizable/localizable_property.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Button;
class ButtonBase;
class DockSite;
class DockWorkspace;
class Label;
class ListBox;
class TextBox;
class TreeView;
struct DockPanelCreation;
struct TreeSelectionChange;

// The words HelpBookViewer shows: the help system's own text, translated
// with the program's. `built_in_language` is the untranslatable way back
// (translation design): the name of the program's built-in language, which
// the program supplies in that language; empty hides the link.
struct GUI_FORMS_API HelpBookViewerLabels final {
    GUI_FORMS_LOCALIZABLE(text) std::string contents{"Contents"};
    GUI_FORMS_LOCALIZABLE(text) std::string index{"Index"};
    GUI_FORMS_LOCALIZABLE(text) std::string search{"Search"};
    GUI_FORMS_LOCALIZABLE(text) std::string hide{"Hide"};
    GUI_FORMS_LOCALIZABLE(text) std::string show{"Show"};
    GUI_FORMS_LOCALIZABLE(text) std::string back{"Back"};
    GUI_FORMS_LOCALIZABLE(text) std::string forward{"Forward"};
    GUI_FORMS_LOCALIZABLE(text) std::string home{"Home"};
    GUI_FORMS_LOCALIZABLE(text) std::string print{"Print"};
    GUI_FORMS_LOCALIZABLE(text) std::string find{"Find"};
    GUI_FORMS_LOCALIZABLE(text) std::string show_me{"Show me"};
    GUI_FORMS_LOCALIZABLE(text) std::string dock{"Dock"};
    GUI_FORMS_LOCALIZABLE(text) std::string window{"Window"};
    GUI_FORMS_LOCALIZABLE(accessible_name) std::string close{"Close help"};
    GUI_FORMS_LOCALIZABLE(text) std::string find_previous{"Previous"};
    GUI_FORMS_LOCALIZABLE(text) std::string find_next{"Next"};
    GUI_FORMS_LOCALIZABLE(text) std::string results{"Search results"};
    GUI_FORMS_LOCALIZABLE(text) std::string nothing_found{"Nothing found."};
    GUI_FORMS_LOCALIZABLE(placeholder) std::string index_placeholder{"Type a keyword"};
    GUI_FORMS_LOCALIZABLE(placeholder) std::string search_placeholder{"Search help"};
    GUI_FORMS_LOCALIZABLE(placeholder) std::string find_placeholder{"Find in page"};
    // A printed sheet's footer: "{0}" is the sheet number, "{1}" the count.
    GUI_FORMS_LOCALIZABLE(text) std::string print_footer{"Page {0} of {1}"};
    // The status when the host's print facility refused or failed.
    GUI_FORMS_LOCALIZABLE(text) std::string print_failed{"The page could not be printed."};
    std::string built_in_language{};
};

// The navigation tabs, in CHM's order (help system study, section 2).
enum class HelpNavigationTab : std::uint8_t { contents, index, search };

// Where the viewer is shown: in the help window, or docked in a panel of
// the program's window (the docked book shows its own close box).
enum class HelpViewerPresentation : std::uint8_t { window, docked };

// Printing was asked for: the page shown (`page`), or the contents book
// under it when `book` is set. A handler that prints sets `handled`; when
// none does, the viewer prints the page itself through PrintDialog, the
// host's print facility (HostCapability::printing). The Print button is
// shown only where the host prints.
struct GUI_FORMS_API HelpPrintRequest final {
    std::string page{};
    bool book{};
    bool handled{};
};

struct GUI_FORMS_API HelpBookViewerSnapshot final {
    std::size_t history_size{};
    std::size_t history_position{};
    std::size_t navigations{};
    // Full searches (Enter, show_search) and the names lists made as the
    // user typed.
    std::size_t searches{};
    std::size_t name_lists{};
    // The last full search's hits; refused when the engine refused it.
    std::size_t last_hit_count{};
    bool last_search_refused{};
};

// HelpBookViewer: the help viewer (help plan 2.2, Pocket Reference slimmed),
// built on GUI.Forms docking as its dogfood: a top bar (Hide/Show
// navigation, Back, Forward, Home, Print, Find, Show me where the program
// carries it out, Dock or Window, the
// search field, the untranslatable way back and, docked, the close box)
// over a DockSite whose locked layout holds one navigation stack (Contents,
// Index and Search, as tabs) beside the page (a find bar, the HelpBook and a
// status strip). The navigation stack is held between its minimum and its
// largest width (DockPanelDescriptor::maximum_size) and collapses to a side
// strip when the viewer is too narrow, as the docking layout collapses tool
// stacks; Hide pins it out to that strip. The page has no tab.
//
// It shows one compiled language's helpbook section, never opens a file or
// a network resource, and passes external links, popups and Show me links
// on. Searching is the section's HelpIndex, the engine Pocket Reference and
// the help tools a model calls use: typing in the search field lists names
// (the names groups) in the Search tab; Enter opens the results page, every
// group with its hits, places, snippets and why.
//
// Retained (help plan 2.5): the contents and index rows are made once per
// section; a page is laid out when it, the width, the fonts or the text
// metrics change; hover changes paint and the status text only.
//
// Keyboard: Alt+C, Alt+N and Alt+S select Contents, Index and Search; F6
// moves between the navigation pane and the page; Alt+Left and Alt+Right
// move in history and Alt+Home goes home; Ctrl+F finds in the page and
// Escape closes the find bar; Ctrl+P prints.
class PrintDialog;
struct PrintDialogResult;

class GUI_FORMS_API HelpBookViewer final : public Control {
public:
    static constexpr bool initialize_tree_after_construction = true;
    // The most pages history keeps; the oldest goes first.
    static constexpr std::size_t maximum_history = 256U;
    // A history entry that is a results page: the prefix, then the query.
    static constexpr std::string_view search_page_prefix = "search:";

    explicit HelpBookViewer(StableId stable_id);
    ~HelpBookViewer() override;
    HelpBookViewer(const HelpBookViewer&) = delete;
    HelpBookViewer& operator=(const HelpBookViewer&) = delete;
    HelpBookViewer(HelpBookViewer&&) = delete;
    HelpBookViewer& operator=(HelpBookViewer&&) = delete;
    void initialize_control_tree();

    // Shows `section` (shared, read-only): fills the contents and the index
    // and shows the home page. Null shows nothing.
    void set_section(std::shared_ptr<const HelpBookSection> section);
    [[nodiscard]] const std::shared_ptr<const HelpBookSection>& section() const noexcept { return section_; }
    // The home page's stable ID; empty takes the contents' first page.
    void set_home(std::string stable_id);
    [[nodiscard]] std::string home_page() const;

    // Opens record `stable_id` at `anchor`, adding it to history and
    // selecting it in the contents (sync). Returns false, changing nothing,
    // for a record the section does not hold as a page.
    bool show(std::string_view stable_id, std::string_view anchor = {});
    // Opens an index address ("<stable id>" or "<stable id>#<anchor>").
    bool show_address(std::string_view address);
    void show_contents();
    // Selects the Index tab with `keyword` typed.
    void show_index(std::string_view keyword);
    // Types `text` in the search field and opens its results page.
    void show_search(std::string_view text);
    void select_tab(HelpNavigationTab tab);
    [[nodiscard]] HelpNavigationTab selected_tab() const;

    bool back();
    bool forward();
    bool home();
    [[nodiscard]] bool can_go_back() const noexcept { return history_position_ > 0U; }
    [[nodiscard]] bool can_go_forward() const noexcept { return history_position_ + 1U < history_.size(); }
    // The history entry shown: a stable ID, or search_page_prefix and a query.
    [[nodiscard]] std::string current_page() const;
    // Selects the shown page in the contents (CHM's Locate).
    void locate();
    // Takes `other`'s history, its place in it and whether its navigation
    // shows, and shows its page: Dock and Window carry history over.
    void adopt_history(const HelpBookViewer& other);

    void set_navigation_visible(bool visible);
    [[nodiscard]] bool navigation_visible() const noexcept { return navigation_visible_; }
    void set_labels(HelpBookViewerLabels labels);
    [[nodiscard]] const HelpBookViewerLabels& labels() const noexcept { return labels_; }
    void set_images(std::vector<HelpBookImage> images);
    void set_presentation(HelpViewerPresentation presentation);
    [[nodiscard]] HelpViewerPresentation presentation() const noexcept { return presentation_; }
    // Whether the Dock or Window button shows (the help system offers it
    // when the program gave it a docked viewer).
    void set_presentation_switch_visible(bool shown);
    // Whether the Show me button shows (off by default): the help system
    // turns it on, as it carries Show me out (show_requested reveals and
    // rings the control); a viewer whose program carries out no Show me
    // shows no button that does nothing. Show me links and show_me() are
    // unchanged.
    void set_show_me_visible(bool shown);
    // Whether the viewer's own top bar shows (on by default). A program
    // that gives the book a bar of its own (Pocket Reference's browser bar)
    // turns it off: the navigation and the page then fill the viewer, and
    // the program drives back(), forward(), home(), show_search() and the
    // search field's text (search_field(), which lists the names as typed
    // in the Search tab though it is not shown). The keys the viewer answers
    // itself (Alt+Left, Alt+Right, Alt+Home, Ctrl+F, Escape, Ctrl+P, F6)
    // still work; Alt+S selects the Search tab.
    void set_bar_visible(bool shown);
    [[nodiscard]] bool bar_visible() const noexcept { return bar_visible_; }

    // The index tab's rows: one per keyword and subkeyword, in index order.
    [[nodiscard]] std::size_t index_row_count() const noexcept { return index_rows_.size(); }
    // Opens index row `row`: its record, or the chooser when it names
    // several records; a heading row (a keyword with only subkeywords)
    // opens its first subkeyword's. Returns false when the row is out of
    // range.
    bool open_index_row(std::size_t row);
    // The records the chooser offers (stable IDs), empty when it is closed.
    [[nodiscard]] std::vector<std::string> chooser_records() const;
    bool open_chooser_entry(std::size_t entry);
    // The Search tab's list: the places of the names as typed, or of the
    // last full search's hits, in the order shown, each "<stable id>" or
    // "<stable id>#<anchor>" (show_address opens one).
    [[nodiscard]] std::vector<std::string> search_results() const;
    bool open_search_result(std::size_t result);

    // Find in page: shows the find bar with `text` and marks its matches.
    void show_find(std::string_view text = {});
    void hide_find();
    [[nodiscard]] bool find_bar_visible() const noexcept { return find_bar_visible_; }
    // Show me for the page shown: its own control when it is a control's
    // page, else the first control its body shows (show_requested). False
    // when the page names no control.
    bool show_me();
    [[nodiscard]] bool page_names_control() const;
    // The status strip's text: the hovered link's target, else the page.
    [[nodiscard]] const std::string& status_text() const& noexcept { return status_; }
    const std::string& status_text() const&& = delete;

    [[nodiscard]] std::shared_ptr<HelpBook> book() const noexcept { return book_; }
    [[nodiscard]] std::shared_ptr<TreeView> contents_tree() const noexcept { return contents_tree_; }
    [[nodiscard]] std::shared_ptr<TextBox> index_field() const noexcept { return index_field_; }
    [[nodiscard]] std::shared_ptr<TextBox> search_field() const noexcept { return search_field_; }
    [[nodiscard]] std::shared_ptr<TextBox> find_field() const noexcept { return find_field_; }
    [[nodiscard]] std::shared_ptr<DockSite> dock_site() const noexcept { return dock_site_; }
    // The viewer's docking workspace: its layout is locked to the user.
    [[nodiscard]] const DockWorkspace& workspace() const noexcept;
    [[nodiscard]] HelpBookViewerSnapshot snapshot() const noexcept;

    // A page was shown (its history entry).
    [[nodiscard]] Event<const std::string&>& navigated() noexcept { return navigated_; }
    // An external link was followed: the application decides (ruling 6).
    [[nodiscard]] Event<HelpLinkActivation&>& external_link() noexcept { return external_link_; }
    // A popup link was followed: the help system shows the paper popup.
    [[nodiscard]] Event<HelpLinkActivation&>& popup_requested() noexcept { return popup_requested_; }
    // A Show me link, its mark or the Show me button: the help system
    // reveals and rings the control `target` names, invoking nothing.
    [[nodiscard]] Event<HelpLinkActivation&>& show_requested() noexcept { return show_requested_; }
    [[nodiscard]] Event<HelpPrintRequest&>& print_requested() noexcept { return print_requested_; }
    // The status strip's text changed (hover, a page, Show me's place).
    [[nodiscard]] Event<const std::string&>& status_changed() noexcept { return status_changed_; }
    // Dock or Window was pressed: the help system swaps presentation.
    [[nodiscard]] Event<>& presentation_requested() noexcept { return presentation_requested_; }
    // The docked book's close box.
    [[nodiscard]] Event<>& close_requested() noexcept { return close_requested_; }
    // The untranslatable way back was chosen: the help system switches help
    // to the built-in language and gives the viewer the new section.
    [[nodiscard]] Event<>& built_in_language_requested() noexcept { return built_in_language_requested_; }

    // The help system's status for a Show me it carried out.
    void set_status(std::string text);

    void arrange(Rect final_bounds) override;
    [[nodiscard]] Size measure(Size available) override;
    void on_key_preview(KeyEvent& event) override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // The base control's parts under the viewer's own type name, so that a
    // theme selector naming help-book-viewer (a subject or an ancestor
    // compound) matches it.
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    // Shows Print only where the window's host prints.
    void on_attached_to_window() override;

private:
    // One row of the index: the keyword entries it opens
    // (HelpBookSection::keywords from first, count of them).
    struct IndexRow final {
        std::size_t first{};
        std::size_t count{};
    };

    void close_chooser();
    void focus_child(const Control::Ptr& child);
    [[nodiscard]] bool page_holds_focus() const;
    [[nodiscard]] std::string record_title(std::string_view stable_id) const;
    void refresh_buttons();
    void apply_labels();
    void navigate_to(std::string_view entry, std::string_view fragment, bool record_history);
    void show_results_page(std::string_view query);
    void list_names(std::string_view text);
    void fill_search_list(const HelpSearchFound& found, bool names_only);
    [[nodiscard]] std::string control_of_page() const;
    void publish_status(std::string text);
    void create_panel(DockPanelCreation& creation);
    void on_link(HelpLinkActivation& activation);
    void on_link_hovered(const HelpLinkHover& hover);
    void on_hide_clicked(ButtonBase& button);
    void on_back_clicked(ButtonBase& button);
    void on_forward_clicked(ButtonBase& button);
    void on_home_clicked(ButtonBase& button);
    void on_print_clicked(ButtonBase& button);
    // Asks print_requested's handlers, then prints `page` through the print
    // dialog when none handled it. True when either printed or the dialog
    // took the job.
    bool request_print(const std::string& page);
    void print_page(const std::string& page);
    void on_print_closed(const PrintDialogResult& result);
    void on_find_clicked(ButtonBase& button);
    void on_show_me_clicked(ButtonBase& button);
    void on_presentation_clicked(ButtonBase& button);
    void on_close_clicked(ButtonBase& button);
    void on_language_clicked(ButtonBase& button);
    void on_find_previous_clicked(ButtonBase& button);
    void on_find_next_clicked(ButtonBase& button);
    void on_find_close_clicked(ButtonBase& button);
    void on_contents_activated(const std::string& stable_id);
    void on_contents_selected(const TreeSelectionChange& change);
    void on_index_text(const std::string& text);
    void on_index_activated(std::size_t row);
    void on_chooser_activated(std::size_t entry);
    void on_search_text(const std::string& text);
    void on_search_committed(const std::string& text);
    void on_search_activated(std::size_t result);
    void on_find_text(const std::string& text);
    void on_find_committed(const std::string& text);

    std::shared_ptr<const HelpBookSection> section_{};
    std::string home_{};
    HelpBookViewerLabels labels_{};
    std::vector<std::string> history_{};
    std::size_t history_position_{};
    std::vector<IndexRow> index_rows_{};
    std::vector<std::uint32_t> chooser_{};
    // The Search tab's rows: their places, in the order shown.
    std::vector<std::string> search_addresses_{};
    std::string status_{};
    HelpViewerPresentation presentation_{HelpViewerPresentation::window};
    bool presentation_switch_visible_{};
    bool show_me_visible_{};
    bool bar_visible_{true};
    bool navigation_visible_{true};
    bool find_bar_visible_{};
    bool syncing_contents_{};
    std::size_t navigations_{};
    std::size_t searches_{};
    std::size_t name_lists_{};
    std::size_t last_hit_count_{};
    bool last_search_refused_{};

    // The top bar.
    std::shared_ptr<Button> hide_button_;
    std::shared_ptr<Button> back_button_;
    std::shared_ptr<Button> forward_button_;
    std::shared_ptr<Button> home_button_;
    std::shared_ptr<Button> print_button_;
    std::shared_ptr<Button> find_button_;
    std::shared_ptr<Button> show_me_button_;
    std::shared_ptr<Button> presentation_button_;
    std::shared_ptr<TextBox> search_field_;
    std::shared_ptr<Button> language_button_;
    std::shared_ptr<Button> close_button_;
    // The panels' content, made in initialize_control_tree and handed to
    // the workspace by create_panel when each is first shown.
    Control::Ptr contents_panel_;
    Control::Ptr index_panel_;
    Control::Ptr search_panel_;
    Control::Ptr page_panel_;
    std::shared_ptr<TreeView> contents_tree_;
    std::shared_ptr<TextBox> index_field_;
    std::shared_ptr<ListBox> index_list_;
    std::shared_ptr<ListBox> index_chooser_;
    std::shared_ptr<ListBox> search_list_;
    std::shared_ptr<TextBox> find_field_;
    std::shared_ptr<Button> find_previous_button_;
    std::shared_ptr<Button> find_next_button_;
    std::shared_ptr<Label> find_count_;
    std::shared_ptr<Button> find_close_button_;
    std::shared_ptr<HelpBook> book_;
    // Made at the first print; prints through the host's facility.
    std::shared_ptr<PrintDialog> print_dialog_;
    std::shared_ptr<Label> status_label_;
    std::shared_ptr<DockSite> dock_site_;
    // After the site, so it is destroyed before it: destroying the
    // workspace unbinds the site, which the control tree may outlive.
    std::unique_ptr<DockWorkspace> workspace_;

    Event<const std::string&> navigated_;
    Event<HelpLinkActivation&> external_link_;
    Event<HelpLinkActivation&> popup_requested_;
    Event<HelpLinkActivation&> show_requested_;
    Event<HelpPrintRequest&> print_requested_;
    Event<const std::string&> status_changed_;
    Event<> presentation_requested_;
    Event<> close_requested_;
    Event<> built_in_language_requested_;
};

} // namespace gui_forms

#include "pages.hpp"
#include "gui_forms/controls/help_book.hpp"
#include "gui_forms/controls/help_book_system.hpp"
#include "gui_forms/controls/help_book_viewer.hpp"
#include "gui_forms/help/help_contents/help_contents.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "help-book_form.hpp"

namespace gui_forms::gallery::pages {
namespace {

// The page's help: stand-alone topics, written where they are used (help
// system study, section 1). A constant table, so nothing runs before main
// (STXC A6, ERR58-CPP); the page's HelpBookSystem takes it.
constexpr HelpTopicRecord gallery_topics[] = {
    {StableIdLiteral("gallery.help.welcome"), "Welcome to help",
     "Help in GUI.Forms is written on the program's own records: every control's stable ID can carry a "
     "**help line** and a help body, and stand-alone topics like this one fill in the rest.\n\n"
     "{callout=tip}\n"
     "Use the *Index* tab to find a topic by keyword, or *Search* to find words anywhere.\n\n"
     "- [The viewer](gallery.help.viewer) shows the page beside its contents, index and search.\n"
     "- [Popups](gallery.help.popups \"popup\") show a page on paper beside the control.\n"
     "- [Searching](gallery.help.search) explains the query words.\n",
     HelpTopicPlace::top(), "Where help starts.", "help; start; welcome"},
    {StableIdLiteral("gallery.help.viewer"), "The help viewer",
     "The viewer docks the page beside a navigation pane holding Contents, Index and Search; "
     "*Hide* folds the pane to the edge.\n\n"
     "## Keys\n\n"
     "Alt+C, Alt+N and Alt+S choose a tab; F6 moves between the pane and the page; Ctrl+F finds "
     "in the page; Alt+Left and Alt+Right go back and forward.\n\n"
     "{collapsible}\n"
     "## Show me\n\n"
     "A *Show me* link rings the control it names and shows where it is, "
     "selecting the tab it is on; it never presses it.\n\n"
     "{callout=note}\n"
     "Printing lays the page out for paper, with every section open.\n",
     HelpTopicPlace::after("gallery.help.welcome"), "Contents, index and search beside the page.",
     "viewer; keys, keyboard; show me; printing"},
    {StableIdLiteral("gallery.help.search"), "Searching help",
     "Type words: names list as you type, and Enter shows every hit, grouped by where it was found "
     "(names, titles, phrases, paragraphs). Put words in quotes to find them together.\n\n"
     "```\nclipboard \"paste special\"\n```\n\n"
     "{callout=caution}\n"
     "Search compares letters without case and finds the plural forms the language lists.\n\n"
     "More at [the GUI.Forms site](https://example.org/gui-forms).\n",
     HelpTopicPlace::under("gallery.help.viewer"), "Words, prefixes and phrases.",
     "search; words; phrases"},
    {StableIdLiteral("gallery.help.popups"), "Paper popups",
     "A popup shows one page on paper beside the control it explains. Escape or a click elsewhere "
     "closes it; a topic link in it opens the page in the viewer.\n\n"
     "Shift+F1 enters **What's This** mode: the next click shows the clicked control's help line, "
     "with *More...* for its page.\n",
     HelpTopicPlace::after("gallery.help.viewer"), "Help on paper beside a control.",
     "popup; what's this; paper"},
};

} // namespace

// Owns the help-book page: a HelpBookSystem whose viewer is embedded in the
// page, and a popup-style HelpBook showing one topic beside it.
class HelpBookPage final : public gui_forms::Component {
public:
    explicit HelpBookPage(const std::shared_ptr<Surface>& body);

private:
    void mount_document(const std::shared_ptr<Surface>& body);
    void on_external_link(HelpLinkActivation& activation);
    void on_popup_link(HelpLinkActivation& activation);

    // Owns the document's controls; the shell's page body holds them too
    // once mount_document() has moved them there.
    HelpBookPageDocument<HelpBookPage> document_{};
    HelpBookSystem help_{};
    std::shared_ptr<HelpBookViewer> viewer_{};
    std::shared_ptr<HelpBook> paper_{};
};

HelpBookPage::HelpBookPage(const std::shared_ptr<Surface>& body) {
    document_.initialize_component(*this);
    mount_document(body);
    help_.add_topics(gallery_topics);
    viewer_ = make_control<HelpBookViewer>(StableId("gallery.help-book.viewer"));
    (*viewer_).dock = DockStyle::fill;
    (*document_.gallery_help_book_viewer_host).add_child(viewer_);
    help_.set_viewer(viewer_);
    on(help_.external_link(), *this, &HelpBookPage::on_external_link);
    paper_ = make_control<HelpBook>(StableId("gallery.help-book.paper"));
    (*paper_).dock = DockStyle::fill;
    (*paper_).set_close_visible(true);
    (*document_.gallery_help_book_popup_host).add_child(paper_);
    const std::shared_ptr<const HelpBookSection> section = help_.section();
    if (section) {
        static_cast<void>((*paper_).show_record(*section, "gallery.help.popups"));
    }
    on((*paper_).link_activated(), *this, &HelpBookPage::on_popup_link);
}

void HelpBookPage::mount_document(const std::shared_ptr<Surface>& body) {
    // The document's root is a declared boundary only: its children move
    // into the shell's page body. The copy of the child list keeps the
    // iteration valid while the root shrinks.
    Control& root = *document_.gallery_help_book_document;
    mount_form_children(root, *body);
}

void HelpBookPage::on_external_link(HelpLinkActivation& activation) {
    (*document_.gallery_help_book_status).text = "The program was offered " + activation.target;
    activation.handled = true;
}

void HelpBookPage::on_popup_link(HelpLinkActivation& activation) {
    if (activation.kind != HelpLinkKind::topic) {
        return;
    }
    activation.handled = help_.show(activation.target, activation.fragment);
}

void add_help_book(const std::shared_ptr<Surface>& page, const std::shared_ptr<PageContext>& context) {
    (*context).components.add(gui_forms::detail::make_library_shared<HelpBookPage>(page));
}

}  // namespace gui_forms::gallery::pages

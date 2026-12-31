#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/application/application.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/controls/help_book.hpp"
#include "gui_forms/controls/help_book_viewer.hpp"
#include "gui_forms/controls/anchored_overlay_layer.hpp"
#include "gui_forms/controls/overlay_presentation.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/help/help_contents/help_contents.hpp"
#include "gui_forms/help/help_records/help_records.hpp"
#include "gui_forms/help/helpbook_section/helpbook_section.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/text/locale_file/locale_file.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Ribbon;
class RibbonToolTip;
struct RibbonHelpRequest;
class Window;
struct HelpRequestEvent;
struct RibbonToolTipHelpRequest;

namespace detail {
struct HelpBookWindowState;
class HelpPickLayer;
} // namespace detail

// HelpBookWindow: a HelpBookViewer in a window of its own (help system
// study, section 6), owned by one of the program's windows. The window
// hides when the user closes it and is shown again on the next open, so its
// history, tab and pane width carry over; it is destroyed with its owner or
// by close(). Without application windowing (a headless run) open refuses.
class GUI_FORMS_API HelpBookWindow final {
public:
    explicit HelpBookWindow(std::string stable_id);
    ~HelpBookWindow();
    HelpBookWindow(const HelpBookWindow&) = delete;
    HelpBookWindow& operator=(const HelpBookWindow&) = delete;

    // Opens the window, owned by window `owner_id` of the run `owner_handle`
    // belongs to, with `owner`'s resources and key bindings, or shows and
    // raises it when it is open. `title` and `size` apply to a new window.
    // Returns the open's status; on acceptance viewer() is the window's.
    HostServiceStatus open(Window& owner, const ApplicationWindowHandle& owner_handle, std::string_view owner_id,
                           std::string_view title, Size size);
    // Destroys the window (the viewer goes with it).
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    // The window's viewer while the window exists, else null. A new viewer
    // is made for each new window: created() says when.
    [[nodiscard]] std::shared_ptr<HelpBookViewer> viewer() const noexcept;
    [[nodiscard]] Event<HelpBookViewer&>& created() noexcept { return created_; }

private:
    // The system keeps its topic tables in the window's state block, so its
    // own layout stays as released (see HelpBookSystem::add_topics).
    friend class HelpBookSystem;

    std::string stable_id_;
    std::shared_ptr<detail::HelpBookWindowState> state_;
    Event<HelpBookViewer&> created_;
};

struct GUI_FORMS_API HelpBookSystemOptions final {
    // The prefix of every stable ID the system makes (its window, viewer
    // and popups).
    std::string stable_id{"help"};
    // The language tag of the program's built-in locale file; load_built_in
    // refuses a file for another language.
    std::string built_in_language{"en"};
    GUI_FORMS_LOCALIZABLE(text) std::string window_title{"Help"};
    Size window_size{900.0, 640.0};
    // The home page; empty takes the contents' first page.
    std::string home{};
    HelpBookViewerLabels labels{};
    HelpBookLabels book_labels{};
    GUI_FORMS_LOCALIZABLE(text) std::string more{"More..."};
    std::vector<HelpBookImage> images{};
    HelpBookCompileOptions compile{};
    // The paper popup's width; its height follows the page.
    double popup_width{360.0};
    // Whether attach registers F1 and Shift+F1 on the window. False leaves
    // the keys to a program that binds them itself (Plan Paint's F1 opens
    // and closes its docked book) and calls on_help_key and
    // on_help_mode_key from its own handlers.
    bool help_keys{true};
};

// Where help for a control is: the page and the anchor on it.
struct GUI_FORMS_API HelpTarget final {
    std::string page{};
    std::string anchor{};
    // Nothing on the way up had help: `page` is the home page.
    bool home{};
};

// What Show me found (show_control): whether the control is in an attached
// window, its title, where it is ("Home tab"), the announcement made
// ("Pencil, Home tab") and the attached window's stable ID.
struct GUI_FORMS_API HelpShowResult final {
    bool found{};
    std::string stable_id{};
    std::string title{};
    std::string where{};
    std::string announcement{};
    std::string window_id{};
};

struct GUI_FORMS_API HelpBookSystemSnapshot final {
    std::uint64_t compiles{};
    std::size_t rejections{};
    std::uint64_t requests{};
    std::uint64_t pages_shown{};
    std::uint64_t popups{};
    std::uint64_t help_mode_entries{};
    std::uint64_t external_links{};
    std::uint64_t controls_shown{};
    std::size_t attached_windows{};
    bool popup_open{};
    bool help_mode{};
};

// HelpBookSystem: the program's help (help system study, sections 1 to 8).
// It holds the program's language-file catalog (LocaleCatalog: the built-in
// locale file, the help fields the attached windows' controls hold in code,
// a translation and the user's overrides) and its help view (HelpCatalog),
// compiles the helpbook section from that view, the attached windows'
// structure, the declared HelpTopics and the topic tables given to
// add_topics, and presents it:
//
// - F1 shows the focused control's page, walking up to the window's page
//   and then home when the control has none (resolve);
// - Shift+F1 enters What's This mode: the pointer becomes the help cursor
//   (CursorKind::help), the next click shows the clicked control's help in
//   a paper popup, Escape leaves the mode;
// - a window card (show_card): the control's help line and "More..." to
//   its page;
// - the ribbon's "?" and RibbonToolTip's F1 (on_ribbon_help);
// - HelpProvider's requests, routed by the program (on_help_requested).
//
// Pages show in an embedded viewer when one is set (set_viewer), else in a
// HelpBookWindow owned by the first attached window that has a handle: the
// window is the library's default; a program opts into a docked book by
// offering its viewer (offer_docked_viewer), and then the viewers' Dock and
// Window buttons swap presentation, carrying history over.
//
// Show me (help plan 2.4; show_control, the viewers' Show me links and
// button, the helpbook_show tool): finds a control by stable ID in the
// attached windows, a control or a control's virtual item (a ribbon
// command), reveals the path to it (selects the tab page or ribbon tab it
// is on), never invokes it, rings it with the focus ring until the next
// input or a few seconds pass (SurfaceRoot::point_out), announces it with
// where it is and puts that in the viewer's status strip.
//
// The model help tools (helpbook_open, helpbook_show, helpbook_search;
// model_help_tools.hpp) reach the first system made: its built-in-language
// section and its index answer helpbook_search, the same engine and the
// same results people get.
// External links are raised to the program (external_link): the system
// never opens a browser, a file or a network resource. Printing is raised
// too (print_requested); a request no handler marks handled is printed by
// the viewer through the host's print facility (PrintDialog), where the
// host prints, and Print is absent where it does not.
//
// One execution context: the UI thread of the attached windows. Attached
// windows must be detached before they are destroyed.
class GUI_FORMS_API HelpBookSystem final : public Component {
public:
    explicit HelpBookSystem(HelpBookSystemOptions options = {});
    ~HelpBookSystem() override;

    // The help view of locale(). Every load and the way back replace it
    // from locale() (HelpCatalog::adopt_locale), so a direct edit lasts only
    // until the next one.
    [[nodiscard]] HelpCatalog& catalog() noexcept { return catalog_; }
    // The language files' text: every field the loaded files give, and the
    // program layer as of the last compile, section(), export or
    // resolve_field. Declared HelpTopics are not in it; they join the help
    // view at each compile and the template export.
    [[nodiscard]] const LocaleCatalog& locale() const noexcept { return locale_; }
    [[nodiscard]] const HelpBookSystemOptions& options() const noexcept { return options_; }
    // Reads a locale file: merged into the built-in layer (the embedded
    // built-in locale file, which must be for options().built_in_language),
    // or as the translation (user overrides for another language go). A
    // refused file changes nothing; rejected fields are left out and listed.
    LocaleReadResult load_built_in(std::string_view locale_xml);
    LocaleReadResult load_translation(std::string_view locale_xml);
    // The user's own `locales-<tag>.xml` for the language in force: wins
    // over the translation and the built-in text per field. A file for
    // another language is refused (language_mismatch) and changes nothing.
    LocaleReadResult load_user_overrides(std::string_view locale_xml);
    // Drops the user's overrides (one way back: the file is removed).
    void clear_user_overrides();
    // The untranslatable way back: help in the built-in language only,
    // whatever the translation and the user's file say. The viewer's
    // built-in-language link turns it on.
    void use_built_in_language(bool built_in_only);
    // The template export (translation design 7): the declared topics, the
    // built-in file and the attached windows' program values, with the
    // built-in text as values and, when `language` is the translation's,
    // its translations over them; never the user's overrides. `language`
    // empty exports the built-in language. The error is the XML writer's.
    [[nodiscard]] XmlWriteResult export_template(std::string_view language);
    // One field of a record as it shows now, with the layer it came from:
    // the attached windows' program values are read first.
    [[nodiscard]] LocaleResolvedField resolve_field(std::string_view stable_id, LocaleField field);

    // Adds a constant table of stand-alone topics (HelpTopicRecord): they
    // join the contents and the template export after the declared
    // HelpTopics, from the next compile. The table is not copied; it must
    // outlive the system (a constexpr table at namespace scope does).
    void add_topics(std::span<const HelpTopicRecord> topics);

    // Compiles the section from the catalog, the attached windows' structure
    // and the declared topics, and shows it in the viewers. The result keeps
    // the rejections; its section is moved to section(), which holds every
    // record that compiled.
    const HelpBookCompileResult& compile();
    // Uses a section compiled elsewhere (the language-file compiler pass,
    // read_helpbook_section) instead of compiling.
    void set_section(std::shared_ptr<const HelpBookSection> section);
    // The section, compiled first when the catalog changed since.
    [[nodiscard]] std::shared_ptr<const HelpBookSection> section();

    // Attaches a window: F1 and Shift+F1 become help keys in it, and its
    // structure joins the contents. `handle` and `window_id` (the window's
    // ApplicationWindow::stable_id) let the help window be owned by it.
    void attach(Window& window, ApplicationWindowHandle handle = {}, std::string window_id = {});
    void detach(Window& window) noexcept;
    // Shows pages in `viewer` (a viewer in a dock panel, say) instead of the
    // help window; null goes back to the window.
    void set_viewer(std::shared_ptr<HelpBookViewer> viewer);
    [[nodiscard]] std::shared_ptr<HelpBookViewer> active_viewer() const;
    // The program's docked viewer, which Dock moves help into; it is not
    // shown until then (or set_presentation). Null withdraws it.
    void offer_docked_viewer(std::shared_ptr<HelpBookViewer> viewer);
    // A change of the program's language: the labels the options were made
    // with give way to these. Every viewer shown now (the embedded one, the
    // docked one, the help window's) and the open popup's book take them
    // at once, each laying out once for the change; a viewer, popup or card
    // made later is made with them. `window_title` names the next help
    // window opened (an open one keeps its title). UI thread.
    void relabel(HelpBookViewerLabels labels, HelpBookLabels book_labels, std::string more, std::string window_title);
    // Moves help into the docked viewer or back to the window, with the
    // shown viewer's history; false when docked is asked without a docked
    // viewer. presentation_changed says when it changed.
    bool set_presentation(HelpViewerPresentation presentation);
    [[nodiscard]] HelpViewerPresentation presentation() const noexcept;
    // The first page in contents order whose links name `stable_id` (a
    // command or control with no page of its own), at the line that does;
    // false when none does. F1 on a ribbon command goes here after its own
    // page.
    bool show_naming_page(std::string_view stable_id);
    // Show me: see above. The result says whether the control was found.
    HelpShowResult show_control(std::string_view stable_id);
    // The section in the built-in language, whatever translation is in
    // force: what the model help tools read (byte-stable across languages
    // and launches). Compiled with section().
    [[nodiscard]] std::shared_ptr<const HelpBookSection> built_in_section();
    // Counts the changes of the built-in section's bytes (FNV-1a of
    // write_helpbook_section): it moves only when the program's
    // declarations or its built-in text change, never with the language in
    // force or the user's overrides, so the skills it feeds keep their
    // digests across languages and launches.
    [[nodiscard]] std::uint64_t built_in_generation() const noexcept { return built_in_generation_; }
    void attach_ribbon_tool_tip(RibbonToolTip& tool_tip);
    // Answers the ribbon's help button (Ribbon::help_button_clicked) with the
    // window card: the ribbon's window's help line and "More..." to its
    // page, beside the ribbon. The ribbon must sit in an attached window.
    void attach_ribbon(Ribbon& ribbon);

    [[nodiscard]] HelpTarget resolve(const Control& control);
    bool show(std::string_view stable_id, std::string_view anchor = {});
    bool show_help_for(const Control& control);
    bool show_contents();
    bool show_index(std::string_view keyword);
    bool show_search(std::string_view text);
    // The paper popup beside `anchor`: the page of record `stable_id`.
    bool show_popup(std::string_view stable_id, const Control::Ptr& anchor);
    // The window card beside `anchor`: its help line and "More...", which
    // opens its page. Falls back to the page popup when it has no line.
    bool show_card(const Control::Ptr& anchor);
    void close_popup() noexcept;
    [[nodiscard]] bool popup_open() const noexcept;
    [[nodiscard]] std::shared_ptr<HelpBook> popup_book() const noexcept;

    bool enter_help_mode(Window& window);
    void cancel_help_mode() noexcept;
    [[nodiscard]] bool help_mode_active() const noexcept;
    // Whether the system's popup and help-mode state agree with themselves
    // (state hunt, 2026-11-23): help mode held has its layer and window, and
    // while shown its overlay is in that window; the popup held has its
    // layer. For tests and diagnostics.
    [[nodiscard]] bool agrees_with_itself() const noexcept;

    // Program routes: a HelpProvider's request (its target's page unless a
    // handler took it) and the ribbon's "?" or a RibbonToolTip's F1 (the
    // help topic, else the target's page).
    void on_help_requested(HelpRequestEvent& request);
    void on_ribbon_help(const RibbonToolTipHelpRequest& request);
    // The ribbon's help button: the window card of the attached window that
    // holds the ribbon, beside it; nothing when no attached window holds it.
    void on_ribbon_button_help(const RibbonHelpRequest& request);

    [[nodiscard]] HelpBookSystemSnapshot snapshot() const noexcept;
    [[nodiscard]] Event<HelpLinkActivation&>& external_link() noexcept { return external_link_; }
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    [[nodiscard]] Event<HelpPrintRequest&>& print_requested() noexcept { return print_requested_; }
    // Help moved between the window and the docked viewer: the program
    // shows or hides its help panel (presentation() says which).
    [[nodiscard]] Event<>& presentation_changed() noexcept { return presentation_changed_; }
    // The docked book's close box: the program hides its help panel.
    [[nodiscard]] Event<>& docked_close_requested() noexcept { return docked_close_requested_; }
    // A page is going to the docked book (F1, a tooltip's F1, Show me's
    // page, helpbook_open): the program shows its help panel if hidden.
    [[nodiscard]] Event<>& docked_shown() noexcept { return docked_shown_; }

    // The accelerators' targets in an attached window: F1 shows the focused
    // control's help (ending What's This when it is on), Shift+F1 enters
    // What's This. True when the key was used.
    bool on_help_key(Window& window);
    bool on_help_mode_key(Window& window);

private:
    friend class detail::HelpPickLayer;
    struct Attachment final {
        // The window, observed through its lifetime record (audit
        // 2026-12-20 Q30-002): a window closed without detach reads null
        // and matches nothing; its attachment is dropped at the next walk
        // (drop_closed_attachments).
        WindowRef window{};
        ApplicationWindowHandle handle{};
        std::string window_id{};
        AcceleratorToken help_key{};
        AcceleratorToken help_mode_key{};
    };

    void on_pick(Window& window, Point position);
    // Drops the attachments whose window is gone.
    void drop_closed_attachments() noexcept;
    // Sets the viewer's book to the reading direction of the language in
    // force (its locale file's direction).
    void apply_direction(HelpBookViewer& viewer) const;
    void on_pick_revoked();
    void wire_viewer(HelpBookViewer& viewer);
    void on_window_viewer_created(HelpBookViewer& viewer);
    [[nodiscard]] std::shared_ptr<HelpBookViewer> present();
    bool open_popup(HelpPageModel page, const Control::Ptr& anchor);
    // The card of `subject` (its help line, else the nearest above it)
    // beside `anchor`; show_card is the card of the anchor itself.
    bool show_card_for(const Control::Ptr& subject, const Control::Ptr& anchor);
    void on_viewer_external(HelpLinkActivation& activation);
    void on_viewer_popup(HelpLinkActivation& activation);
    void on_viewer_print(HelpPrintRequest& request);
    void on_viewer_show(HelpLinkActivation& activation);
    void on_viewer_presentation();
    void on_viewer_close();
    void on_viewer_built_in_language();
    // The control `stable_id` names in an attached window: a control, or a
    // control publishing it as a virtual item (its bounds in window
    // coordinates then). Null when no attached window holds it.
    struct ShownTarget final {
        Window* window{};
        std::string window_id{};
        Control::Ptr control{};
        // The control's virtual item to ring (a ribbon command's node), or
        // empty for the whole control.
        std::string virtual_item{};
        // For a ribbon item: the tab that holds it and the tab's text.
        stxlib::Optional<std::size_t> ribbon_tab{};
        std::string ribbon_tab_text{};
        std::string title{};
    };
    // The built-in section of the last compile's inputs (compile).
    void compile_built_in();
    // The skeleton and declared topics a compile reads.
    void gather_compile_inputs(std::vector<HelpSkeletonNode>& skeleton, std::vector<HelpTopicPlacement>& topics);
    [[nodiscard]] ShownTarget find_shown_target(std::string_view stable_id) const;
    // Reveals the path to the target (tab pages, ribbon tabs) and says
    // where it is ("Home tab"); invokes nothing.
    [[nodiscard]] std::string reveal_path(const ShownTarget& target, std::string_view stable_id);
    void on_popup_link(HelpLinkActivation& activation);
    void on_popup_close();
    void on_popup_dismissed(OverlayDismissReason reason);
    [[nodiscard]] Attachment* find_attachment(const Window& window) noexcept;
    // Reads the attached windows' program values into locale_ and, when
    // they changed, the help view. Returns whether they changed.
    bool refresh_program_values();
    // The help view from locale_.
    void refresh_catalog();

    HelpBookSystemOptions options_;
    // After options_, whose built_in_language it is made with.
    LocaleCatalog locale_;
    HelpCatalog catalog_{};
    HelpBookCompileResult compiled_{};
    std::shared_ptr<const HelpBookSection> section_{};
    std::uint64_t compiled_revision_{};
    bool external_section_{};
    bool compiled_once_{};
    std::vector<Attachment> attachments_{};
    std::shared_ptr<HelpBookViewer> embedded_viewer_{};
    std::shared_ptr<HelpBookViewer> docked_viewer_{};
    HelpViewerPresentation presentation_{HelpViewerPresentation::window};
    // The built-in-language section (built_in_section) and the catalog
    // revision it was compiled from.
    std::shared_ptr<const HelpBookSection> built_in_section_{};
    std::uint64_t built_in_revision_{};
    std::uint64_t built_in_digest_{};
    // The structure and topic places the last compile read, which the
    // built-in section is compiled from too.
    std::vector<HelpSkeletonNode> compiled_skeleton_{};
    std::vector<HelpTopicPlacement> compiled_topics_{};
    std::uint64_t built_in_generation_{};
    bool built_in_compiled_{};
    HelpBookWindow window_;
    // The paper popup while shown: its layer, its book and the overlay
    // token (no focus scope; the window may revoke the token, and then
    // popup_open reads false until the popup is closed or replaced).
    struct PopupShown final {
        std::shared_ptr<AnchoredOverlayLayer> layer{};
        std::shared_ptr<HelpBook> book{};
        OverlayToken overlay{};
    };
    OverlayPresentation<PopupShown> popup_presentation_{};
    // A popup or pick layer closed, perhaps from inside its own event (whose
    // frames are still on the stack), stays alive until the window's next
    // dispatcher turn (retire posts its release there), never only until the
    // next open: an application handler running inside the popup book's
    // event may open another popup (audit M9). Here only when the release
    // could not be posted (no window); released with the next posted release
    // or at the system's end.
    void retire(Window* window, Control::Ptr first, Control::Ptr second);
    std::vector<Control::Ptr> retired_{};
    // What's This help mode while active: the pick layer, its lease (the
    // scope begun while opening) and the window it covers.
    struct PickShown final {
        std::shared_ptr<detail::HelpPickLayer> layer{};
        OverlayLease lease{};
        Window* window{};
    };
    OverlayPresentation<PickShown> pick_presentation_{};
    HelpBookSystemSnapshot counters_{};

    Event<HelpLinkActivation&> external_link_;
    Event<HelpPrintRequest&> print_requested_;
    Event<> presentation_changed_;
    Event<> docked_close_requested_;
    Event<> docked_shown_;
};

} // namespace gui_forms

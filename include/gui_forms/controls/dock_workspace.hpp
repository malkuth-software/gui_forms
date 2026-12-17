#pragma once

#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/application/application.hpp"
#include "gui_forms/component/component/component.hpp"
#include "gui_forms/controls/dock_workspace_values.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/docking.hpp"
#include "gui_forms/pages/types/page_set_types.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/event/delegate/delegate.hpp"
#include "gui_forms/controls/dock_workspace_capabilities.hpp"
#include "gui_forms/window/document_area/window_document_area.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stxlib/optional.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class DockSite;
class MenuStrip;
class Ribbon;
class ToolStrip;
class WorkspaceTransaction;

// A factory's request: build the content of `panel` and store it in
// `content`. Left null, the panel shows an empty area and the factory is
// asked again the next time the panel is shown selected.
struct GUI_FORMS_API DockPanelCreation final {
    DockPanelId panel{};
    Control::Ptr content{};
};

// What the program registers for one panel: the layout's descriptor, the
// title its caption and tab show, and the factory that builds its content.
// The factory is a named delegate: its object must outlive the workspace's
// use of it (remove the panel or destroy the workspace first).
// A layout saved under a name (stage DK phase D7, owner decision DK-34,
// I6-1: Visual Studio's Window Layouts): the name the program shows and the
// layout's XML as DockLayout::write_xml wrote it. The program keeps and
// saves the list itself.
struct GUI_FORMS_API DockNamedLayout final {
    std::string name{};
    std::string xml{};
};

struct GUI_FORMS_API DockPanelRegistration final {
    DockPanelDescriptor descriptor{};
    std::string title{};
    Delegate<DockPanelCreation&> factory{};
};

// What DockWorkspace::add_panels did: how many panels it registered and how
// many of those the layout then placed.
struct GUI_FORMS_API DockPanelsAdded final {
    std::size_t registered{};
    std::size_t shown{};
};

// Why documents are asked to close (stage DK phase D6, owner decision
// DK-31): one document's own close (its tab, its caption or its position
// menu), Close All Documents, Close Other Documents, or the close button of
// the floating window holding them.
enum class DockCloseCause : std::uint8_t { document, all_documents, other_documents, floating_window };

// Documents about to close at the user's request (DockWorkspace::
// document_closing). `documents` is the one document asked about (each) or
// every document of the request (combined), in the request's order; it is
// a call-scope borrow, valid only while the event is raised (the sanitizer
// tree reports a use after the raise). A handler sets `cancel` to keep
// them, which ends the request with nothing closed, or `defer` to answer
// later with DockWorkspace::answer_close (an asynchronous prompt). With
// neither set, the request goes on.
struct GUI_FORMS_API DockDocumentClosing final {
    BorrowedSpan<DockPanelId> documents{};
    DockCloseCause cause{DockCloseCause::document};
    bool cancel{};
    bool defer{};
};

// What a close request did.
// - closed: every document was allowed, and they closed in one user
//   transaction (a document that left the layout meanwhile is skipped);
// - cancelled: a handler (or answer_close) kept a document; nothing closed
//   and the layout is unchanged;
// - pending: a handler deferred; answer_close goes on with the request;
// - busy: another request waits for its answer; nothing changed;
// - refused: nothing to close, or the layout refused the transaction.
enum class DockCloseOutcome : std::uint8_t { closed, cancelled, pending, busy, refused };

// Why a panel became active.
enum class DockActivationCause : std::uint8_t {
    programmatic,
    pointer,
    keyboard,
    // Focus entered the panel (a click in its content, Tab, F6).
    focus,
    navigator,
    // The active panel or document left the layout and another took its
    // place.
    fallback,
};

// The two activation tracks: the
// active panel is the panel that has, or last had, keyboard focus, tool or
// document; the active document is the document panel last active. A tool
// panel's activation changes only the first.
enum class DockActivationTrack : std::uint8_t { panel, document };

struct GUI_FORMS_API DockActivationChange final {
    DockActivationTrack track{DockActivationTrack::panel};
    stxlib::Optional<DockPanelId> old_panel{};
    stxlib::Optional<DockPanelId> new_panel{};
    DockActivationCause cause{DockActivationCause::programmatic};
};

// The docking workspace: a component
// owning the DockLayout, the panel registrations with their factories, the
// content each created panel holds, and the activation tracks with their
// most-recently-active histories. A DockSite realizes the main site in a
// window, and one DockSite per floating site realizes it in its floating
// window; the workspace names, on every site's window's command routing
// chain, the command targets of the active panel and the active document
// (the targets their content controls carry, Control::set_command_target),
// so a document command such as Save reaches the active document from a
// focused tool panel, floating or not.
//
// Lazy creation: a panel's factory runs the first time the panel is shown
// selected in a realized stack (main or floating) or in a flyout, never for
// a panel that stays behind another tab, hidden, collapsed or behind a side
// tab without its flyout opening. The workspace keeps each created control
// until the panel is closed (close_panel, or a document leaving the layout);
// hiding keeps it.
//
// Edits are model transactions (apply, or the named operations below); the
// layout publishes one change per transaction, after which the workspace
// prunes its histories and moves an active panel or document that left the
// layout to the next in its history (cause fallback), and then the sites
// realize the change: the main site first, then the floating sites in the
// order they were bound. A change whose edits only set floating frames
// (DockLayoutChange::frames_only) moves the floating windows and realizes
// nothing. One main DockSite and one DockSite per floating site may be bound
// at a time.
//
// Docked only (the ImGui-class demonstrator's I1): a workspace whose panels
// all stay docked or auto-hidden needs no host windows. A DockSite bound to
// it and set as a Window's root realizes the main site, headless runs and
// offscreen captures included; attach_windows is needed only once a panel
// floats. add_panels registers and places a list of panels in one call.
//
// Floating windows (stage DK phase D4; owner decisions DK-1, DK-6 to DK-12,
// DK-41, DK-44): once attach_windows binds the run's main window, the
// workspace keeps one owned floating window per floating site of the layout.
// Each change is carried out as one WorkspaceTransaction across the windows
// (decision 9): the sites realize the change with every window's layout
// held, a floating site new to the layout gets a window opened hidden (its
// root a DockSite for the site, `<workspace id>.floating.<site id>`, sharing
// the main window's ApplicationResources and key bindings), and at the
// commit every window lays out once, the new windows are shown, and then the
// windows whose sites left the layout are destroyed, so a panel moving from
// a floating window into another window appears before its old window
// closes. A floating window holding a document is a floating document
// window (it stays visible while the application is inactive); any other is
// a floating tool window, which hides then unless
// set_floats_shown_while_inactive or the site's own setting keeps it shown
// (HostWindowFloating); the
// kind is chosen when the window opens. Its client area is the site's frame,
// moved if needed so its caption is reachable in a work area
// (place_on_monitor, decision 34); its title is the first stack's selected
// panel's. A move or resize of a floating window, by the user or the host,
// is written to the layout as set_floating_frame (a user edit, allowed
// under the docking lock) with the monitor its center is on; a frame the
// program sets is requested from the window. The close button of a floating
// window hides its tool panels and closes its documents (one user
// transaction, after the close request returns), which closes the window;
// with no main site bound, the transaction runs inside the request and the
// host closes the window.
// Keys a floating window's own route and accelerators do not take are
// offered to the main window's accelerators (Window::offer_accelerators),
// so shortcuts such as Ctrl+S work from a floating tool window (F2-1).
//
// Execution: one UI thread, the run's; nothing is synchronized.
class GUI_FORMS_API DockWorkspace final : public Component, public DockWorkspaceCapabilities<DockWorkspace> {
public:
    explicit DockWorkspace(std::string stable_id);
    ~DockWorkspace() override;

    [[nodiscard]] std::string_view stable_id() const& noexcept { return stable_id_; }
    std::string_view stable_id() const&& = delete;
    // The layout. Restrictions, groups, saving and restoring go through it
    // directly; register panels through register_panel, so that their
    // titles and factories are known.
    [[nodiscard]] DockLayout& layout() noexcept { return layout_; }
    [[nodiscard]] const DockLayout& layout() const noexcept { return layout_; }

    // Registers a panel with the layout and keeps its title and factory.
    // Registering places nothing (show_panel does). False, changing
    // nothing, when the layout refuses the descriptor (an empty or repeated
    // identity).
    bool register_panel(DockPanelRegistration registration);
    // Registers each panel, then shows each in the list's order
    // (register_panel, then show_panel with the program origin): a tool
    // panel goes to its descriptor's default placement, a document to the
    // document area, and the last panel shown is active. The list is
    // checked first: an empty identity, one repeated within the list or one
    // already registered refuses the whole list, changing nothing and
    // returning zeroes. A show the layout refuses (a default placement the
    // panel's own restrictions forbid) leaves that panel registered and
    // not placed, and the rest go on.
    DockPanelsAdded add_panels(std::vector<DockPanelRegistration> panels);
    [[nodiscard]] const DockPanelRegistration* find_registration(const DockPanelId& panel) const noexcept;
    // Retitles a registered panel's caption, tab and navigator row. False
    // for an unregistered panel.
    bool set_panel_title(const DockPanelId& panel, std::string title);
    // Sets the status hint a registered panel's tabs show, in its stack and
    // on its side tab (gui-study item 30): the panel's content sets it, the
    // tab only shows it, and the tab's node publishes it as item status.
    // False for an unregistered panel; throws std::invalid_argument for a
    // status PageSet::set_status refuses, changing nothing.
    bool set_panel_status(const DockPanelId& panel, PageStatus status);
    // The status hint set (none for an unregistered panel).
    [[nodiscard]] PageStatus panel_status(const DockPanelId& panel) const;
    // Marks a registered panel's content as modified: its document tab
    // shows the modified dot (PageRecord::modified) and its node the item
    // status "modified". False for an unregistered panel.
    bool set_panel_modified(const DockPanelId& panel, bool modified);
    [[nodiscard]] bool panel_modified(const DockPanelId& panel) const;
    // Replaces a registered panel's descriptor (DockLayout::update_panel):
    // its restrictions, defaults and close button. The sites show the new
    // close button at once; where the panel stands is unchanged. False for
    // an unregistered panel.
    bool update_panel(const DockPanelDescriptor& descriptor);

    // Options a program sets for the whole workspace (a DockPanel Suite
    // DockPanel's). Each takes effect at once.
    //
    // Whether floating tool windows stay shown while the application is
    // inactive, as owned forms do; off, the host's floating policy hides
    // them (HostWindowing). A per-window override stands over it.
    void set_floats_shown_while_inactive(bool shown);
    [[nodiscard]] bool floats_shown_while_inactive() const noexcept { return floats_shown_while_inactive_; }
    // One floating site's override of the option above (none: the
    // workspace's). Kept for the site while it exists, through a window
    // opened again for it.
    void set_floating_window_shown_while_inactive(DockSiteId site, stxlib::Optional<bool> shown);
    // Whether document stacks show their tab strip; off is a single
    // document interface (DockPanel Suite's DocumentStyle.DockingSdi).
    void set_document_tabs_shown(bool shown);
    [[nodiscard]] bool document_tabs_shown() const noexcept { return document_tabs_shown_; }
    // Whether resting the pointer on an auto-hidden panel's side tab opens
    // its flyout; off, a press opens it.
    void set_auto_hide_opens_on_hover(bool opens);
    [[nodiscard]] bool auto_hide_opens_on_hover() const noexcept { return auto_hide_opens_on_hover_; }
    // The color the sites paint their document area with in place of the
    // theme's well (DockPanel Suite's DockBackColor); none: the theme's.
    void set_area_background(stxlib::Optional<Color> colour);
    // A plain color is refused: pass stxlib::Optional<Color>::of(color).
    void set_area_background(Color colour) = delete;
    [[nodiscard]] stxlib::Optional<Color> area_background() const noexcept { return area_background_; }
    // The registered title, or the identity for a panel without one.
    [[nodiscard]] std::string panel_title(const DockPanelId& panel) const;

    // Applies a transaction to the layout (DockLayout::apply).
    DockTransactionResult apply(const DockTransaction& transaction);
    // Shows a hidden or new panel where it was last (DockEdit::show) and
    // activates it. A placed panel is only activated.
    DockTransactionResult show_panel(const DockPanelId& panel, DockEditOrigin origin = DockEditOrigin::program);
    // Hides a panel, keeping its placeholder (DockEdit::hide).
    DockTransactionResult hide_panel(const DockPanelId& panel, DockEditOrigin origin = DockEditOrigin::user);
    // Closes a panel (DockEdit::close) and releases its content; a closed
    // tool panel keeps its placeholder, a closed document leaves.
    DockTransactionResult close_panel(const DockPanelId& panel, DockEditOrigin origin = DockEditOrigin::user);

    // -- closing documents at the user's request --
    // The user's close of one panel. A document is asked about first
    // (document_closing) and closes once allowed; a tool panel closes at
    // once (close_panel), with no event. Refused for a panel that is not
    // placed or may not close.
    DockCloseOutcome request_close(const DockPanelId& panel);
    // Close All Documents: every placed document that may close, the main
    // site's in tree and tab order, then each floating site's.
    DockCloseOutcome close_all_documents();
    // Close Other Documents: as close_all_documents, keeping `kept`.
    DockCloseOutcome close_other_documents(const DockPanelId& kept);
    // The placed documents that may close, main site first, in tree and
    // tab order: the documents Close All Documents asks about.
    [[nodiscard]] std::vector<DockPanelId> closable_documents() const;
    // Answers the deferred prompt of the waiting request: `close` goes on
    // with it (the next document is asked about, or the documents close),
    // false cancels it. Refused when no request waits for an answer.
    DockCloseOutcome answer_close(bool close);
    // Whether a request waits for answer_close, and the documents its
    // prompt asked about (empty when none). Valid until the next request,
    // answer or layout change.
    [[nodiscard]] bool close_pending() const noexcept;
    [[nodiscard]] std::span<const DockPanelId> pending_close() const noexcept;
    // Raised before documents close at the user's request, on the UI
    // thread. A handler may change the layout or close panels itself; a
    // request made from inside it is busy.
    [[nodiscard]] Event<DockDocumentClosing&>& document_closing() noexcept { return document_closing_; }

    // -- saving and restoring layouts --
    // The layout as XML, on the program's request; the
    // workspace never saves on its own.
    [[nodiscard]] DockLayoutWriteResult save_layout() const;
    // Replaces the layout with a saved one, on live windows: floating sites
    // the saved layout holds open their windows and those it drops close,
    // in one window transaction; only the panels then shown selected are
    // created; a saved panel not registered yet
    // stays a placeholder until it registers and is shown. With no monitors
    // in `options`, the attached run's monitors are used. A close request
    // waiting for answer_close ends, closing nothing. An unreadable or
    // rejected layout changes nothing (DockRestoreStatus::kept_current).
    DockRestoreResult load_layout(std::string_view xml, const DockRestoreOptions& options = {});
    // The named layouts, in the order they were first saved.
    [[nodiscard]] std::span<const DockNamedLayout> named_layouts() const& noexcept {
        return std::span<const DockNamedLayout>(named_layouts_.data(), named_layouts_.size());
    }
    std::span<const DockNamedLayout> named_layouts() const&& = delete;
    // The named layout, or null.
    [[nodiscard]] const DockNamedLayout* find_named_layout(std::string_view name) const noexcept;
    // Saves the current layout under `name`, replacing a layout of that
    // name in its place. False, changing nothing, when the layout cannot be
    // written. Throws std::invalid_argument for an empty name or one that
    // is not valid UTF-8.
    bool save_named_layout(std::string name);
    // Loads the named layout as load_layout does; kept_current, with a
    // not_a_layout diagnostic, for a name not saved.
    DockRestoreResult apply_named_layout(std::string_view name, const DockRestoreOptions& options = {});
    // Removes the named layout; false when there is none.
    bool remove_named_layout(std::string_view name);
    // Replaces the list, as the program read it back. Throws
    // std::invalid_argument, changing nothing, for an empty, invalid or
    // repeated name; the XML is read only when a layout is applied.
    void set_named_layouts(std::vector<DockNamedLayout> layouts);

    // The panel's content, or null before its factory ran (or after it was
    // released).
    [[nodiscard]] Control::Ptr panel_content(const DockPanelId& panel) const;
    // Runs the panel's factory if the panel has no content yet, and returns
    // the content (null when there is no factory or it built nothing).
    Control::Ptr create_panel_content(const DockPanelId& panel);
    // The number of factory runs that produced content, for diagnostics
    // and tests.
    [[nodiscard]] std::size_t created_panel_count() const noexcept { return created_count_; }

    [[nodiscard]] const stxlib::Optional<DockPanelId>& active_panel() const noexcept { return active_panel_; }
    [[nodiscard]] const stxlib::Optional<DockPanelId>& active_document() const noexcept { return active_document_; }
    // Most recently active first; only placed panels. Valid until the next
    // activation or layout change.
    [[nodiscard]] std::span<const DockPanelId> tool_history() const& noexcept {
        const std::span<const DockPanelId> history(tool_history_.data(), tool_history_.size());
        return history;
    }
    std::span<const DockPanelId> tool_history() const&& = delete;
    [[nodiscard]] std::span<const DockPanelId> document_history() const& noexcept {
        const std::span<const DockPanelId> history(document_history_.data(), document_history_.size());
        return history;
    }
    std::span<const DockPanelId> document_history() const&& = delete;
    // Makes a placed panel active: selects it in its stack, creates its
    // content, moves focus into it (through the site realizing it, main or
    // floating) and updates the tracks. A panel behind a side tab
    // (auto-hidden, or in a stack collapsed by shrinking) opens in its
    // flyout with focus inside; an auto-hidden stack's selection is not
    // edited. False, changing nothing, for a panel that is not placed, not
    // registered, or floating in a site no DockSite is bound for.
    bool activate_panel(const DockPanelId& panel, DockActivationCause cause = DockActivationCause::programmatic);

    // -- floating windows --
    // Binds the run's main window (`main_window`, whose ApplicationWindow::
    // stable_id is `main_stable_id`, the owner the floating windows name)
    // and opens a floating window for every floating site of the layout. A
    // main DockSite must be bound and attached to that window's model for
    // floating windows to open (they share its resources and key bindings).
    // False, binding nothing, for an inactive handle, an empty identity, a
    // host without runtime windows, or windows already attached.
    bool attach_windows(ApplicationWindowHandle main_window, std::string main_stable_id);
    // Destroys the floating windows (their sites stay in the layout, so a
    // later attach opens them again) and unbinds the main window.
    void detach_windows() noexcept;
    [[nodiscard]] bool windows_attached() const noexcept { return main_window_.active(); }
    // The bound main window, or an inactive handle.
    [[nodiscard]] const ApplicationWindowHandle& main_window() const noexcept { return main_window_; }
    // The window realizing a floating site, or an inactive handle (no
    // window yet, or windows detached).
    [[nodiscard]] ApplicationWindowHandle floating_window(DockSiteId site) const;
    // The live floating windows, in opening order.
    [[nodiscard]] std::size_t floating_window_count() const noexcept;
    // The DockSite bound for a floating site, or null.
    [[nodiscard]] DockSite* floating_site(DockSiteId site) const noexcept;
    // Whether `subject` may float now: windows are attached, the run has
    // room for another window (Application::maximum_windows), and the layout
    // accepts float_subject for it as a user edit (the restrictions, the
    // docking lock and the limit of dock_maximum_floating_sites, DK-6).
    [[nodiscard]] bool can_float(const DockSubject& subject) const;
    // Floats `subject` into a new floating site whose client area is
    // `frame` (desktop logical units), recording the monitor its center is
    // on; the window opens with the transaction. Refused, changing nothing,
    // as the layout refuses, or with placement_not_allowed while
    // can_float is false.
    DockTransactionResult float_subject(const DockSubject& subject, Rect frame,
                                        DockEditOrigin origin = DockEditOrigin::user);
    // The edit that docks `subject` back (a floating panel or stack, or any
    // panel): into the stack its panel was docked in last, else beside the
    // neighbor remembered there, else a document into the document area
    // and a tool panel along its default edge; the first the layout accepts
    // as an edit of `origin`. For a stack, its selected panel's memory
    // decides. None when no such edit is accepted.
    [[nodiscard]] stxlib::Optional<DockEdit> dock_back_edit(const DockSubject& subject,
                                                         DockEditOrigin origin = DockEditOrigin::user) const;
    // Applies dock_back_edit and activates the panel. Refused (not_placed)
    // when there is no edit.
    DockTransactionResult dock_back(const DockSubject& subject, DockEditOrigin origin = DockEditOrigin::user);
    // The generation of the last change that touched a site's tree (a
    // frames-only change does not); drags compare it to tell a stale plan.
    [[nodiscard]] std::uint64_t tree_generation() const noexcept { return tree_generation_; }

    // Raised after a track changed: the panel track first, then the document
    // track when both change. Handlers may activate other panels.
    [[nodiscard]] Event<const DockActivationChange&>& activation_changed() noexcept { return activation_changed_; }
    // The layout's change, once per applied transaction or restore, after
    // the model is committed (DockLayout::changed, offered as the
    // workspace's layout_changed interaction for C ABI programs, which
    // reach the workspace but not its layout).
    [[nodiscard]] Event<const DockLayoutChange&>& layout_changed() noexcept { return layout_.changed(); }

    // The bound main site, or null.
    [[nodiscard]] DockSite* site() const noexcept { return site_; }

    // -- the frames presentation and the multiple document interface (DK
    // decisions 60 to 63) --
    // The document area shows its documents as tabs in document stacks (the
    // default) or as overlapping document frames, each placed by its
    // DockFrameMemory; the layout keeps the presentation and the frames, and
    // saves them. The main site realizes the frames (DockSite's document
    // frames). The workspace is the document area of the window its main
    // site is attached to (document_area, bound by the site), which gives
    // that Window its WinForms MDI calls: an MDI child is a document of the
    // area. UI thread.
    //
    // The presentation, and changing it (one set_document_presentation
    // edit; the documents keep their stacks, and their frame memories wait
    // while tabs show).
    [[nodiscard]] DockDocumentPresentation document_presentation() const noexcept {
        return layout_.state().document_presentation;
    }
    DockTransactionResult set_document_presentation(DockDocumentPresentation presentation,
                                                    DockEditOrigin origin = DockEditOrigin::program);
    // A document frame's state and normal bounds (in the document area's
    // coordinates), as one edit each; refused for a document not in the
    // document area (not_placed, not_in_main_site) and for bounds not finite
    // or empty (invalid_frame). Maximizing one frame restores a maximized
    // other, so at most one is maximized, as in WinForms.
    DockTransactionResult set_frame_state(const DockPanelId& document, DockFrameState state,
                                          DockEditOrigin origin = DockEditOrigin::user);
    DockTransactionResult set_frame_bounds(const DockPanelId& document, Rect bounds,
                                           DockEditOrigin origin = DockEditOrigin::user);
    // Arranges the frames in the main site's document area as last laid out
    // (plan_frame_arrangement with frame_metrics), as one transaction;
    // applied with nothing to change when there is no main site, no frame
    // or no area.
    DockTransactionResult arrange_frames(DockFrameArrangement arrangement,
                                         DockEditOrigin origin = DockEditOrigin::user);
    // A document's frame memory, or none (no such panel, or no frame yet).
    [[nodiscard]] stxlib::Optional<DockFrameMemory> frame_memory(const DockPanelId& document) const;
    // Whether minimized frames line the bottom of the area (the default),
    // else its top; the bound window's mdi_children_minimized_anchor_bottom
    // writes it. Not saved with the layout.
    void set_frame_icons_at_bottom(bool bottom);
    [[nodiscard]] bool frame_icons_at_bottom() const noexcept { return frame_icons_at_bottom_; }
    // What the frames are measured with: the main site's (its caption
    // height scaled with the text), else the defaults, with the icon edge.
    [[nodiscard]] DockFrameMetrics frame_metrics() const;
    // The documents of the main site's document area in tree and tab order
    // (the MDI children), whichever the presentation. Read into storage the
    // workspace keeps: valid until the layout changes.
    [[nodiscard]] BorrowedSpan<DockPanelId> area_documents() const&;
    BorrowedSpan<DockPanelId> area_documents() const&& = delete;
    // The active document of the area: the most recently active document
    // still in the area; else, with frames shown, the frontmost frame; else
    // the selected document of the area's first stack; none when the area
    // is empty.
    [[nodiscard]] stxlib::Optional<DockPanelId> area_active_document() const;
    // The document area the workspace presents to its main window.
    [[nodiscard]] WindowDocumentArea& document_area() noexcept { return area_link_; }
    [[nodiscard]] const WindowDocumentArea& document_area() const noexcept { return area_link_; }

    // A panel's menu strip: while its document is the area's active
    // document, the strip's items merge into the main window's main menu
    // strip (Window::main_menu_strip, when it is a MenuStrip) by the
    // existing merge (merge_strips, the items' MergeAction and
    // MergeIndex), and the merge is reverted when another document becomes
    // active or the panel leaves (WinForms' MDI menu merging). The strip
    // is held by the workspace; it need not be shown. False for an unknown
    // panel. Setting or clearing it merges again.
    bool set_panel_menu_strip(const DockPanelId& panel, MenuStrip& strip);
    bool clear_panel_menu_strip(const DockPanelId& panel);
    [[nodiscard]] Control::Ptr panel_menu_strip(const DockPanelId& panel) const;
    // The document whose menu strip is merged into the main menu strip, or
    // none.
    [[nodiscard]] stxlib::Optional<DockPanelId> merged_document() const;

    // Tool strip merging, as the menu strip's: while a panel's document is
    // the area's active document, its tool strip's items merge into the
    // workspace's merge tool strip (the main window's tool strip, which the
    // application names: Windows Forms leaves tool strips to
    // ToolStripManager.Merge) by the existing merge (merge_strips), and the
    // merge is reverted when another document becomes active or the panel
    // leaves. The strips are held by the workspace; a panel's need not be
    // shown. False for an unknown panel. Setting or clearing either merges
    // again.
    void set_merge_tool_strip(ToolStrip& strip);
    void clear_merge_tool_strip();
    [[nodiscard]] Control::Ptr merge_tool_strip() const;
    bool set_panel_tool_strip(const DockPanelId& panel, ToolStrip& strip);
    bool clear_panel_tool_strip(const DockPanelId& panel);
    [[nodiscard]] Control::Ptr panel_tool_strip(const DockPanelId& panel) const;
    // The document whose tool strip is merged, or none.
    [[nodiscard]] stxlib::Optional<DockPanelId> merged_tool_strip_document() const;

    // Ribbon merging, likewise: the active document's ribbon merges into
    // the workspace's merge ribbon (Ribbon::merge) and is reverted when
    // another document becomes active or the panel leaves. A merge the
    // ribbons refuse leaves both as they were.
    void set_merge_ribbon(Ribbon& ribbon);
    void clear_merge_ribbon();
    [[nodiscard]] Control::Ptr merge_ribbon() const;
    bool set_panel_ribbon(const DockPanelId& panel, Ribbon& ribbon);
    bool clear_panel_ribbon(const DockPanelId& panel);
    [[nodiscard]] Control::Ptr panel_ribbon(const DockPanelId& panel) const;
    // The document whose ribbon is merged, or none.
    [[nodiscard]] stxlib::Optional<DockPanelId> merged_ribbon_document() const;

protected:
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    void on_dispose() noexcept override;

private:
    friend class DockSite;

    struct PanelEntry final {
        DockPanelRegistration registration{};
        Control::Ptr content{};
        // The panel's menu strip (set_panel_menu_strip), a MenuStrip; its
        // tool strip (set_panel_tool_strip) and ribbon (set_panel_ribbon).
        Control::Ptr menu_strip{};
        Control::Ptr tool_strip{};
        Control::Ptr ribbon{};
        // The panel's status hint (set_panel_status) and modified mark
        // (set_panel_modified).
        PageStatus status{};
        bool modified{};
    };
    // The workspace as its main window's document area: the window's MDI
    // calls reach the workspace through it. Its titles are the panels'
    // titles, lent until a title or registration changes; its document list
    // is read again when the layout's generation moves.
    class AreaLink final : public WindowDocumentArea {
    public:
        explicit AreaLink(DockWorkspace& workspace) noexcept : workspace_(&workspace) {}
        [[nodiscard]] bool document_frames_shown() const override;
        void show_document_frames(bool frames) override;
        [[nodiscard]] std::size_t document_count() const override;
        [[nodiscard]] DockPanelId document_at(std::size_t index) const override;
        [[nodiscard]] BorrowedText document_title(const DockPanelId& document) const GUI_FORMS_LIFETIMEBOUND override;
        [[nodiscard]] stxlib::Optional<DockPanelId> active_document() const override;
        bool activate_document(const DockPanelId& document) override;
        bool arrange_documents(MdiLayout layout) override;
        void set_icons_at_bottom(bool bottom) override;
        // Raises the bound window's mdi_child_activate when the area's
        // active document is not the one last reported.
        void follow_active();
        // The panels' titles or their storage changed.
        void titles_changed() noexcept;

    private:
        friend class DockWorkspace;
        void refresh() const;
        DockWorkspace* workspace_{};
        mutable detail::LendingVector<DockPanelId> documents_{};
        mutable std::uint64_t documents_generation_{};
        mutable bool documents_read_{};
        detail::BorrowLender titles_{};
        stxlib::Optional<DockPanelId> reported_{};
    };
    // One floating window the workspace opened. `model` observes the
    // window's Window from its ready callback until it closes; `frame` is
    // the client area last requested or reported; `destroying` once the
    // window is queued for destruction (its site left the layout).
    struct FloatingWindow final {
        DockSiteId site{};
        ApplicationWindowHandle handle{};
        Window* model{};
        HostWindowFloating kind{HostWindowFloating::tool};
        Rect frame{};
        std::string title{};
        bool destroying{};
    };
    // A floating site's override of floats_shown_while_inactive.
    struct FloatingVisibility final {
        DockSiteId site{};
        bool shown{};
    };
    // Whether `site`'s window stays shown while the application is inactive.
    [[nodiscard]] bool window_shown_while_inactive(DockSiteId site) const noexcept;
    // Tells the window's host the option above (best effort before ready).
    void apply_window_visibility(const FloatingWindow& window) const;
    // Every bound site realizes the panels again (titles, buttons, strips).
    void realize_sites();
    // The floating windows' callbacks reach the workspace only through this
    // record, which the workspace clears when it detaches or goes, so a
    // window outliving the workspace calls nothing.
    struct WindowLiaison final {
        DockWorkspace* workspace{};
    };
    struct FloatingReady;
    struct FloatingClosing;
    struct FloatingClosed;
    struct FloatingFrame;
    struct CloseFloatingSite;
    // A user request to close documents, while its prompts run or one
    // waits for answer_close. `asked` is the number of documents, from
    // `next`, the waiting prompt asked about (zero while none waits).
    // `companions` are the edits that close with the documents (a floating
    // window's tool panels), and `closed_tools` the tool panels among them
    // whose content goes when they close.
    struct CloseRequest final {
        DockCloseCause cause{DockCloseCause::document};
        std::vector<DockPanelId> documents{};
        std::size_t next{};
        std::size_t asked{};
        std::vector<DockEdit> companions{};
        std::vector<DockPanelId> closed_tools{};
    };
    // A frame reported while a transaction was open, written after it.
    struct PendingFrame final {
        DockSiteId site{};
        Rect frame{};
    };

    [[nodiscard]] PanelEntry* find_entry(const DockPanelId& panel) noexcept;
    [[nodiscard]] const PanelEntry* find_entry(const DockPanelId& panel) const noexcept;
    [[nodiscard]] bool docked_in_main_site(const DockPanelId& panel) const;
    [[nodiscard]] bool placed(const DockPanelId& panel) const;
    [[nodiscard]] DockPanelKind panel_kind(const DockPanelId& panel) const;
    // The site binds itself on construction and unbinds on destruction.
    void attach_site(DockSite& site);
    void detach_site(DockSite& site) noexcept;
    // The bound sites, main first, as a list a handler may not invalidate.
    [[nodiscard]] std::vector<DockSite*> bound_sites() const;
    [[nodiscard]] bool bound(const DockSite* site) const noexcept;
    // The site realizing a panel's stack, or null.
    [[nodiscard]] DockSite* site_of(const DockPanelLocation& location) const noexcept;
    // -- floating windows --
    [[nodiscard]] FloatingWindow* find_window(DockSiteId site) noexcept;
    [[nodiscard]] const FloatingWindow* find_window(DockSiteId site) const noexcept;
    [[nodiscard]] Window* main_model() const noexcept;
    // Brings the floating windows in line with the layout's floating sites:
    // windows of sites that left are queued for destruction, sites without
    // a window get one, and every window's title follows its site.
    void reconcile_windows(WorkspaceTransaction& transaction);
    void open_window(const DockFloatingSite& site, WorkspaceTransaction& transaction);
    [[nodiscard]] std::string window_title(const DockFloatingSite& site) const;
    [[nodiscard]] HostWindowFloating window_kind(const DockFloatingSite& site) const;
    // Requests the frames the program set (a frames-only change).
    void follow_layout_frames();
    void write_pending_frames();
    [[nodiscard]] std::string monitor_at(Rect frame) const;
    [[nodiscard]] std::vector<DockMonitor> monitors() const;
    void on_window_ready(DockSiteId site, Window& window, const ApplicationWindowHandle& handle);
    void on_window_closing(DockSiteId site, HostCloseRequest& request);
    void on_window_closed(DockSiteId site) noexcept;
    void on_window_frame(DockSiteId site, const HostWindowFrameEvent& event);
    DockCloseOutcome close_floating_site(DockSiteId site);
    void forget_window(DockSiteId site) noexcept;
    void realize_on_sites(const DockLayoutChange& change);
    void release_sites() noexcept;
    // For DockSite's drags across windows: the window realizing a site, the
    // desktop position of the site's origin (none without window frames),
    // and the site topmost at a desktop point, `excluded` skipped (its own
    // window is being moved under the pointer: the next window below it,
    // floating windows before the main one).
    [[nodiscard]] ApplicationWindowHandle window_of(const DockSite& site) const;
    [[nodiscard]] stxlib::Optional<Point> desktop_origin(const DockSite& site) const;
    [[nodiscard]] DockSite* site_at(Point desktop, const DockSite* excluded) const;
    [[nodiscard]] bool site_contains(const DockSite& site, Point desktop) const;
    // Records `panel` as active without moving focus (the site calls it when
    // focus enters a panel).
    void note_active(const DockPanelId& panel, DockActivationCause cause);
    void set_track(DockActivationTrack track, const stxlib::Optional<DockPanelId>& panel, DockActivationCause cause);
    // Names the active panel's and document's command targets on every
    // bound site's window; floating windows also take the main window's
    // main_window target.
    void publish_command_targets();
    void on_layout_changed(const DockLayoutChange& change);
    // The MDI bookkeeping after activation or a layout change: a maximized
    // frame carried to the newly active document, the menu merge following
    // the area's active document, and the window told of a new active
    // child.
    void follow_area_activation();
    void carry_maximized(const DockPanelId& previous, const DockPanelId& current);
    void update_menu_merge();
    void revert_menu_merge() noexcept;
    // Every merge follows the active document: menu, tool strip, ribbon.
    void update_merges();
    void revert_merges() noexcept;
    void update_tool_strip_merge();
    void revert_tool_strip_merge() noexcept;
    void update_ribbon_merge();
    void revert_ribbon_merge() noexcept;
    [[nodiscard]] bool in_document_area(const DockPanelId& panel) const;
    // Starts a request (busy while another runs) and runs its prompts.
    DockCloseOutcome begin_close(CloseRequest request);
    // Asks about the documents from `next` until one is cancelled or
    // deferred, then closes them all.
    DockCloseOutcome run_close();
    void drop_unplaced_close_documents();
    DockCloseOutcome finish_close();

    LibraryString stable_id_;
    DockLayout layout_{};
    // One per registered panel, in registration order.
    std::vector<PanelEntry> panels_{};
    std::size_t created_count_{};
    stxlib::Optional<DockPanelId> active_panel_{};
    stxlib::Optional<DockPanelId> active_document_{};
    std::vector<DockPanelId> tool_history_{};
    std::vector<DockPanelId> document_history_{};
    // Observe the bound sites; each clears itself when it is destroyed.
    DockSite* site_{};
    std::vector<DockSite*> floating_sites_{};
    SubscriptionToken layout_token_{};
    std::uint64_t tree_generation_{};
    // The floating windows (attach_windows).
    ApplicationWindowHandle main_window_{};
    std::string main_window_id_{};
    std::shared_ptr<WindowLiaison> liaison_{};
    std::vector<FloatingWindow> windows_{};
    // The cross-window transaction of the change being carried out, while
    // one is: a nested change joins it.
    WorkspaceTransaction* transaction_{};
    std::vector<PendingFrame> pending_frames_{};
    std::optional<CloseRequest> close_request_{};
    std::vector<DockNamedLayout> named_layouts_{};
    // The workspace options (set_floats_shown_while_inactive and on).
    bool floats_shown_while_inactive_{false};
    // At most one entry per floating site.
    std::vector<FloatingVisibility> floating_visibility_{};
    bool document_tabs_shown_{true};
    bool auto_hide_opens_on_hover_{true};
    stxlib::Optional<Color> area_background_{};
    // The multiple document interface: the frames' icon edge, the area
    // link, the area's active document as last followed (for carrying a
    // maximized frame), and the merge in force (the panel strip, the main
    // strip it merged into, and the document).
    bool frame_icons_at_bottom_{true};
    AreaLink area_link_{*this};
    stxlib::Optional<DockPanelId> followed_active_{};
    Control::WeakPtr merged_source_{};
    Control::WeakPtr merged_target_{};
    stxlib::Optional<DockPanelId> merged_document_{};
    // The tool strip and ribbon merges: the targets the application named,
    // and the merge in force (the panel's strip or ribbon, the target it
    // merged into, and the document).
    Control::Ptr merge_tool_strip_{};
    Control::WeakPtr tool_merged_source_{};
    Control::WeakPtr tool_merged_target_{};
    stxlib::Optional<DockPanelId> tool_merged_document_{};
    Control::Ptr merge_ribbon_{};
    Control::WeakPtr ribbon_merged_source_{};
    Control::WeakPtr ribbon_merged_target_{};
    stxlib::Optional<DockPanelId> ribbon_merged_document_{};
    Event<const DockActivationChange&> activation_changed_{};
    Event<DockDocumentClosing&> document_closing_{};
    // property_codemod begin DockWorkspace (tools/property_families/dock_workspace.json; generated, do not edit)
private:
    friend struct DockWorkspaceClosePromptCapability<DockWorkspace>;
    friend struct DockWorkspaceFlyoutOpeningCapability<DockWorkspace>;
    // The capabilities' hooks, chosen by the cell's type (study section 14).
    void prepare_write(const decltype(close_prompt)& cell, DockClosePrompt& incoming);
    void written(const decltype(close_prompt)& cell);
    void prepare_write(const decltype(flyout_opening)& cell, DockFlyoutOpening& incoming);
    void written(const decltype(flyout_opening)& cell);
    // property_codemod end DockWorkspace
};

} // namespace gui_forms

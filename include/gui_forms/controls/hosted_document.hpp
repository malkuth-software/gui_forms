#pragma once

// A document of a frame program that is another GUI.Forms program, in a
// process of its own (docs/user/frame-programs.md). The frame shows the
// program's primary window as this control's content (a ContentSurface, so
// its status, watchdog, stale veil and termination are a content surface's)
// and the program's other windows as the frame's own: popups, menus and
// tooltips as overlays of the frame's window, placed where the program puts
// them, and modal windows as sheets over the document, which block the
// document only. A crash, a hang or a protocol breach ends only that
// program: the control's status becomes `failed` or `stale`, its layers
// close, and the frame and its other documents go on.
//
// Input follows the sub-surface rule: the frame's accelerator pre-filter
// runs first; then every key and all text go to the program in order, each
// key with a sequence number, Tab and the dialog keys included (the control
// claims them in its preview); a key the program leaves unhandled comes
// back and continues in the frame as if the control had not handled it
// (bubble, accelerators, dialog keys, and Tab, which moves the focus past
// the document). No key is dropped and none is delivered twice: a program
// that stops reading is ended as failed. Pointer events go to the layer
// they land on; a press outside a popup that lies outside the document
// dismisses it.
//
// What only the frame can do, it does for the program (requests): a file,
// folder or colour dialog is shown by the frame and answered to the
// program, the clipboard is written, an alert sounds. A frame that shows
// its own (a model's virtual dialog, a sheet) handles request_raised and
// answers with answer_request. Every outstanding request is revoked, and
// answered `revoked` to the program, when it stops, crashes or the
// document loses the focus. The program's cursor and input method caret
// show on the document, and its unsaved mark is the document's.
//
// The program's semantic trees are stitched under the control (the
// document layer's) and under each layer's overlay, with their stable IDs
// prefixed by the control's (`<id>.<node>`), as a sub-surface's are; an
// action on a stitched node goes back to the program. Its main menu, sent
// as data, is the control's menu_strip(), which the frame merges as a
// document panel's menu (DockWorkspace::set_panel_menu_strip); choosing an
// item runs it in the program.
//
// A model reaches the program only through the frame (the program opens no
// door of its own): the frame's automation routes a call whose dotted path
// names the document (`doc2.main.ok`) to it, and lists the running
// documents with the `documents` tool. The program's own tools are
// registered once per kind in the frame, each with a required `document`.
// A document's name is unique among the running documents.
//
// Lifecycle: a program that hangs is veiled "Not responding" with a
// Terminate button; one that stops (a crash, an exit, a kill) is veiled
// with what stopped it and Reopen and Close buttons. Reopen starts it again
// in the same control under the same name, at the next generation (a
// model's call naming the older generation is refused). Nothing restarts
// by itself. A program given a recovery path writes its recovery copy
// there while it has unsaved changes (hosted_document_state.hpp); the next
// start finds the copy and offers it (recovery_offered), so a crash, or a
// frame that crashed, loses no more than the copy's age. Closing a frame
// asks each document's own save question in turn (HostedCloseSequence).
// Each document keeps a lifecycle log (and appends it to a file when
// given one).
//
// The frame's theme reaches the program by name (HostedEnvironmentRecord):
// the program builds the same theme with its own GUI.Forms, and follows the
// frame's changes. Retained mode throughout: the control lays out when its
// bounds or the program's layers change, never per event.
//
// Placed in a DockWorkspace document panel by a frame (the panel's factory
// returns the control). UI thread.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/content/hosted/hosted_content.hpp"
#include "gui_forms/content/hosted/hosted_program.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/controls/content_surface.hpp"
#include "gui_forms/controls/menu_strip.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/event/subscription_token/subscription_token.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

class Theme;

struct GUI_FORMS_API HostedDocumentOptions final {
    // The program, by absolute path, and its arguments.
    FilePath executable{};
    std::vector<std::string> arguments{};
    // The document's name in the frame's paths (`doc2`): a dotted-path
    // segment, so no '.'; empty takes the last segment of the control's
    // stable ID.
    std::string name{};
    // What kind of document it is (the program's own word: `editor`,
    // `viewer`); the frame's tools for the kind are registered once per
    // kind (docs/user/frame-programs.md).
    std::string kind{};
    // The folders a model's paths may lie in, handed to the program.
    std::vector<std::string> file_roots{};
    // Where the program writes its recovery copy; empty for none. A frame
    // gives each document its own, in the user's application data for the
    // frame, kept across the frame's runs.
    std::string recovery_path{};
    // The document's log: its lifecycle lines and the program's standard
    // output and error are appended to this file; empty for none.
    std::string log_path{};
    std::uint64_t slot_bytes{default_hosted_slot_bytes};
    std::chrono::milliseconds start_timeout{default_hosted_start_timeout};
    std::chrono::milliseconds stop_grace{default_hosted_stop_grace};
};

// What the control counted: every key sent comes back at most once, and a
// returned key either continues in the frame or is discarded because the
// focus moved on meanwhile.
struct GUI_FORMS_API HostedDocumentStatistics final {
    std::uint64_t keys_sent{};
    std::uint64_t keys_returned{};
    std::uint64_t returned_keys_resumed{};
    std::uint64_t returned_keys_discarded{};
    std::uint64_t layers_opened{};
    std::uint64_t layers_closed{};
    std::uint64_t requests_raised{};
    std::uint64_t requests_answered{};
    std::uint64_t requests_revoked{};
    std::uint64_t semantic_trees{};
    // How many times the program was started (start, Reopen).
    std::uint64_t generation{};
};

// A request of the program, before the frame's own handling: a handler
// that shows the request itself sets `handled` and answers later with
// HostedDocument::answer_request.
struct GUI_FORMS_API HostedDocumentRequest final {
    HostedRequestRecord request{};
    bool handled{};
};

// A recovery copy found when the program starts (start, Reopen): left in
// place for the program to read (read_hosted_recovery) unless a handler
// clears `recover`, which deletes it.
struct GUI_FORMS_API HostedRecoveryOffer final {
    std::string path{};
    bool recover{true};
};

class HostedLayerOverlay;
class Button;

class GUI_FORMS_API HostedDocument final : public Control {
public:
    static constexpr bool initialize_tree_after_construction = true;

    explicit HostedDocument(StableId stable_id);
    ~HostedDocument() override;
    HostedDocument(const HostedDocument&) = delete;
    HostedDocument& operator=(const HostedDocument&) = delete;
    HostedDocument(HostedDocument&&) = delete;
    HostedDocument& operator=(HostedDocument&&) = delete;
    void initialize_control_tree();

    // Starts the program, ending one that runs (its layers close first).
    // Throws what make_hosted_content throws (std::invalid_argument,
    // std::runtime_error) and std::invalid_argument for a name holding '.'
    // or one another running document has, std::length_error for file
    // roots or a recovery path over the environment record's limits. The
    // document's name, theme and recovery path reach the program as its
    // greeting, ahead of its size: its first window has them.
    void start(HostedDocumentOptions options);
    // Ends the program (a stop, then a kill after its grace): status
    // `terminating`, then `disconnected`.
    void terminate();
    // Asks the program whether the document may close; the answer comes
    // through close_answered (false meanwhile: the program's own question
    // is up). False when the program is not running. An agreed close
    // deletes the recovery copy (the program asked about its changes).
    bool request_close();
    // Starts the program again with its options, under the same name, at
    // the next generation (the Reopen button). Throws what start throws.
    void reopen();
    // The Close button of a stopped document: the frame closes the panel.
    [[nodiscard]] Event<>& close_requested() noexcept { return close_requested_; }
    // A recovery copy was found at start (HostedRecoveryOffer).
    [[nodiscard]] Event<HostedRecoveryOffer&>& recovery_offered() noexcept { return recovery_offered_; }
    // What happened to the document, oldest first (starts, states, stops
    // and their causes, close answers, recovery offers); the newest
    // lifecycle_log_lines are kept.
    static constexpr std::size_t lifecycle_log_lines = 200U;
    [[nodiscard]] const std::vector<std::string>& lifecycle_log() const& noexcept { return lifecycle_log_; }
    const std::vector<std::string>& lifecycle_log() const&& = delete;

    [[nodiscard]] const HostedDocumentOptions& options() const& noexcept { return options_; }
    const HostedDocumentOptions& options() const&& = delete;
    // The name in the frame's paths.
    [[nodiscard]] const std::string& name() const& noexcept { return name_; }
    const std::string& name() const&& = delete;
    // The program's primary window's title, as it last sent it.
    [[nodiscard]] const std::string& title() const& noexcept { return title_; }
    const std::string& title() const&& = delete;
    [[nodiscard]] Event<>& title_changed() noexcept { return title_changed_; }
    [[nodiscard]] ContentSurfaceStatus status() const noexcept;
    [[nodiscard]] Event<ContentSurfaceStatus>& status_changed() noexcept;
    [[nodiscard]] std::string_view failure() const& noexcept;
    std::string_view failure() const&& = delete;
    [[nodiscard]] Event<bool>& close_answered() noexcept { return close_answered_; }
    // The program's layers open now (the document layer included).
    [[nodiscard]] std::vector<HostedLayerView> layers() const;
    [[nodiscard]] const HostedProgramLink& link() const& noexcept { return link_; }
    const HostedProgramLink& link() const&& = delete;
    [[nodiscard]] const std::shared_ptr<ContentSurface>& surface() const& noexcept { return surface_; }
    const std::shared_ptr<ContentSurface>& surface() const&& = delete;
    [[nodiscard]] HostedDocumentStatistics statistics() const noexcept { return statistics_; }
    // How many times the program was started (a call naming an older
    // generation is refused: the document restarted).
    [[nodiscard]] std::uint64_t generation() const noexcept { return statistics_.generation; }
    // The documents started in this process and not yet destroyed, oldest
    // first: the router's lookup. UI thread.
    [[nodiscard]] static std::vector<std::shared_ptr<HostedDocument>> running();

    // The program's requests (see the class comment).
    [[nodiscard]] Event<HostedDocumentRequest&>& request_raised() noexcept { return request_raised_; }
    // Answers an outstanding request; false when it is not outstanding.
    bool answer_request(const HostedAnswerRecord& answer);
    // Requests withdrawn without an answer (the program ended, or the
    // document lost the focus): the frame takes down what it showed.
    [[nodiscard]] Event<const std::vector<std::uint64_t>&>& requests_revoked() noexcept { return requests_revoked_; }
    // The program's published state: its unsaved mark, and the input
    // method's caret in the control's coordinates (editing: a text control
    // has the keyboard there).
    [[nodiscard]] bool unsaved() const noexcept { return published_.unsaved; }
    [[nodiscard]] Event<bool>& unsaved_changed() noexcept { return unsaved_changed_; }
    [[nodiscard]] Rect caret() const noexcept;
    [[nodiscard]] bool editing() const noexcept { return published_.editing; }
    // The program's main menu, rebuilt whenever the program sends it;
    // empty until then.
    [[nodiscard]] const std::shared_ptr<MenuStrip>& menu_strip() const& noexcept { return menu_strip_; }
    const std::shared_ptr<MenuStrip>& menu_strip() const&& = delete;
    [[nodiscard]] Event<>& menu_changed() noexcept { return menu_changed_; }

    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;
    // The base anatomy (region and focus) under the registry's name.
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;

    // The program's events, on the UI thread (the link's doorbell posts it
    // through the window's dispatcher). Public for the doorbell's functor.
    void take_program_events();

protected:
    void on_preview_key_down(PreviewKeyDownEventArgs& arguments) override;
    void on_key_down(KeyEventArgs& arguments) override;
    void on_key_up(KeyEventArgs& arguments) override;
    void on_text_input(TextInputEvent& event) override;
    void on_focus_changed(bool focused) override;
    void on_attached_to_window() override;
    void on_layout() override;
    void on_detaching_from_window(SurfaceRoot& former_window) noexcept override;

private:
    struct LayerSlot;

    void forward_key(KeyEventArgs& arguments, KeyAction action);
    void surface_mouse(const MouseEventArgs& arguments);
    void surface_mouse_down(const MouseEventArgs& arguments);
    void theme_changed(const Theme& theme);
    [[nodiscard]] HostedEnvironmentRecord environment_record(const std::string& name,
                                                             const HostedDocumentOptions& options);
    void send_environment();
    void connect_wake();
    void place_layer(const HostedLayerPlaced& placed);
    void close_layer(std::uint32_t layer);
    void close_all_layers() noexcept;
    void key_returned(const HostedKeyReturned& returned);
    [[nodiscard]] std::uint32_t document_layer() const;
    void request_raised(const HostedRequestRecord& request);
    // The frame's own handling of a request no handler took.
    void serve_request(const HostedRequestRecord& request);
    // Whether the document survived the handlers of requests_revoked.
    [[nodiscard]] bool revoke_requests();
    void state_published(const HostedPublishedRecord& state);
    void menu_arrived(const HostedMenuRecord& menu);
    void menu_invoked(const MenuStripInvocation& invocation);
    // The program's own tools, asked once per kind when its document first
    // shows, and registered in the frame when they arrive.
    void status_seen(ContentSurfaceStatus status);
    void log(std::string line);
    // Whether the document survived the handlers of recovery_offered.
    [[nodiscard]] bool offer_recovery();
    void reopen_pressed();
    void close_pressed();
    void terminate_pressed();
    void request_kind_tools();
    void register_kind_tools(std::uint64_t call);

    HostedDocumentOptions options_{};
    std::string name_{};
    std::string title_{};
    std::shared_ptr<ContentSurface> surface_{};
    HostedProgramLink link_{};
    // LayerSlot is incomplete here: no brace initializer, which in
    // libstdc++ (Haiku) instantiates the vector's destructor at the
    // declaration.
    std::vector<LayerSlot> slots_;
    std::vector<HostedProgramEvent> events_{};
    std::uint64_t environment_generation_{};
    std::uint64_t pending_close_query_{};
    HostedDocumentStatistics statistics_{};
    Event<> title_changed_{};
    Event<bool> close_answered_{};
    Event<HostedDocumentRequest&> request_raised_{};
    Event<const std::vector<std::uint64_t>&> requests_revoked_{};
    Event<bool> unsaved_changed_{};
    Event<> menu_changed_{};
    HostedPublishedRecord published_{};
    // The document layer as last placed (0 before and after it).
    std::uint32_t document_layer_shown_{};
    // The document layer's newest tree, in the program's coordinates.
    std::shared_ptr<const SemanticSnapshot> semantics_{};
    std::shared_ptr<MenuStrip> menu_strip_{};
    // The routed call that asks the program's tools; 0 for none.
    std::uint64_t kind_tools_call_{};
    // The lifecycle buttons, shown over the veil for the states that offer
    // them.
    std::shared_ptr<Button> reopen_button_{};
    std::shared_ptr<Button> close_button_{};
    std::shared_ptr<Button> terminate_button_{};
    Event<> close_requested_{};
    Event<HostedRecoveryOffer&> recovery_offered_{};
    std::vector<std::string> lifecycle_log_{};
    // The window's theme, followed while attached.
    SubscriptionToken theme_subscription_{};
};

// Closing a frame with documents: each document's own save question in
// turn, each asked when the one before agreed; a refusal stops the
// sequence (the frame stays open). finished(true) when every document
// agreed (or had stopped), finished(false) at the first refusal. The frame
// cancels its own close, runs the sequence, and closes when it finished
// with true. UI thread.
class GUI_FORMS_API HostedCloseSequence final : public Component {
public:
    explicit HostedCloseSequence(std::vector<std::shared_ptr<HostedDocument>> documents);
    ~HostedCloseSequence() override;
    HostedCloseSequence(const HostedCloseSequence&) = delete;
    HostedCloseSequence& operator=(const HostedCloseSequence&) = delete;
    HostedCloseSequence(HostedCloseSequence&&) = delete;
    HostedCloseSequence& operator=(HostedCloseSequence&&) = delete;

    // Asks the first document; a sequence with none to ask finishes at
    // once.
    void begin();
    [[nodiscard]] bool running() const noexcept { return running_; }
    [[nodiscard]] Event<bool>& finished() noexcept { return finished_; }

private:
    void ask_next();
    void answered(bool allowed);

    std::vector<std::shared_ptr<HostedDocument>> documents_{};
    std::size_t next_{};
    bool running_{};
    SubscriptionToken answer_subscription_{};
    Event<bool> finished_{};
};

} // namespace gui_forms

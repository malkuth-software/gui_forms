#pragma once

// A running call's record and the tool functions the core's sources share
// (automation_core.cpp runs calls; automation_reads.cpp answers the
// read-only tools and the conditions of wait and expect).

#include "automation_internal.hpp"
#include "gui_forms/content/hosted/hosted_program.hpp"
#include "../../../core/host/session/session_directory.hpp"
#include "../../../core/host/session/model_dialogs.hpp"
#include "gui_forms/detail/lifetime_attributes.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {
class HostedDocument;
} // namespace gui_forms

namespace gui_forms::automation {

// One document's part of a call the frame asks of every document (the
// dialogs tool): its reply's text once it came.
struct ForwardedPart final {
    std::weak_ptr<HostedDocument> document{};
    HostedProgramLink link{};
    std::uint64_t call{};
    std::string name{};
    bool done{};
    bool succeeded{};
    std::string text{};
};

// A call routed to a frame's document: the document (observed: it may
// close), its link, the call's number on it, and its name for the reply.
struct ForwardedCall final {
    std::weak_ptr<HostedDocument> document{};
    HostedProgramLink link{};
    std::uint64_t call{};
    std::string name{};
    // The `generation` the call named (taken off its arguments before the
    // schema check: it is the router's, not the tool's); none when absent.
    std::optional<double> generation{};
    // Its place in the one order routed calls are sent in (F11 (a)): it is
    // sent when no call with an earlier ticket is still forwarded.
    std::uint64_t ticket{};
    bool sent{};
    // A `wait`: it takes its place in the order when it is sent, then
    // parks; a parked wait holds no later call (the order is the effects',
    // not the blocking's), and its resolution is recorded when it comes.
    bool parks{};
    // The client that sent it (its record entries name it).
    std::string client{};
    // The record sent once its turn comes.
    HostedAutomationCallRecord pending{};
    // The dialogs tool across the documents: one part per document, and the
    // frame's own list to merge them into.
    bool gathering{};
    std::vector<ForwardedPart> parts{};
    std::string own_json{};
};

enum class CallPhase : std::uint8_t {
    // Parsed; its first step runs next.
    starting,
    // An act waits for the user's answer to the take question (the owner's
    // control model, 2026-11-24).
    awaiting_control,
    // A destructive act waits for the user's answer (study 10).
    awaiting_consent,
    // An act was posted; the call waits for it and for idle (study 7.4).
    settling,
    // `wait` waits for its condition.
    waiting,
    // A batch runs its steps.
    batch,
    // reset waits for the dialogs it cancelled to close (round 3: a modal
    // window closes after its nested loop ends, not at the key).
    resetting,
    // The call went to a frame's document (automation_router.hpp) and
    // waits for its reply.
    forwarded,
};

enum class ActKind : std::uint8_t {
    semantic,
    command,
    input,
    selection,
    registry,
    reveal,
    // A program window asked to close (act close on its own ID).
    close_window,
    // Every program window asked to close (disconnect).
    close_windows,
    // dialog_answer's fields, written in order (each as the user's edit is:
    // a set_value, a toggle's press, a choice's select).
    dialog_fill,
    // dialog_answer's answer to a virtual dialog (a host dialog the model
    // answers in place of the native panel).
    virtual_answer,
    // The presentation tool: the window's overrides, the session's layer
    // over the program's own.
    presentation,
};

// One field dialog_answer writes: the node, by its control and virtual
// child, and the action that sets it.
struct FieldWrite final {
    std::string field{};
    std::uint64_t control_runtime_id{};
    std::string virtual_child{};
    SemanticAction action{SemanticAction::set_value};
    std::string value{};
};

// ---- dialogs as forms (automation_dialogs.cpp) ---------------------------------

namespace detail {

using gui_forms::detail::ModelDialogAnswer;

// A field's or button's ID in a form: its stable ID, else "#r<runtime>".
[[nodiscard]] std::string field_id(const FlatNode& node);
// Appends `"form":{fields, buttons, schema}` for the tree dialog
// nodes[first, end): text, number (with range, step and unit), boolean and
// choice fields, password fields as write-only, and buttons with their
// role (accept, cancel, other).
void append_tree_form(std::span<const FlatNode> nodes, std::size_t first, std::size_t end, std::string& json);
// A host dialog's kind ("message", "open_file", "save_file", "folder",
// "color"), its title, and one line saying what it asks.
[[nodiscard]] GUI_FORMS_RETURNS_NONNULL const char* host_dialog_kind(const HostDialogRequest& request) noexcept;
[[nodiscard]] std::string host_dialog_title(const HostDialogRequest& request);
[[nodiscard]] std::string host_dialog_summary(const HostDialogRequest& request);
// Appends a host dialog's form, as append_tree_form does (with its
// message, filters and suggested name).
void append_host_form(const HostDialogRequest& request, std::string& json);
// Why a plan of writes was refused.
struct FieldPlanFailure final {
    ToolError error{ToolError::invalid_arguments};
    std::string message{};
    std::string hint{};
};
// The writes that set the dialog nodes[first, end)'s fields to `fields`
// (an object of field ID to value), in the object's order; a boolean
// already as asked is not written. False with `failure` for a field the
// dialog lacks, a password field, a disabled or read-only one, or a value
// of the wrong kind or out of range: nothing is written then.
[[nodiscard]] bool plan_field_writes(std::span<const FlatNode> nodes, std::size_t first, std::size_t end,
                                     const JsonValue& fields, std::vector<FieldWrite>& writes,
                                     FieldPlanFailure& failure);
// The button `button` names in the dialog ("accept", "cancel", or a
// button's ID), or no_parent; and the buttons, as a hint.
[[nodiscard]] std::size_t find_form_button(std::span<const FlatNode> nodes, std::size_t first, std::size_t end,
                                           std::string_view button);
[[nodiscard]] std::string button_list(std::span<const FlatNode> nodes, std::size_t first, std::size_t end);
// A host dialog's answer: its fields from `fields` (path, paths, folder,
// color, filter, overwrite; null for none) and its button from
// `arguments`' button (accept, cancel, a message's choice). False with
// `error` for a malformed one; whether it fits the dialog is
// check_model_dialog_answer's.
[[nodiscard]] bool read_host_answer(const JsonValue* fields, const JsonValue& arguments, ModelDialogAnswer& answer,
                                    std::string& error);

} // namespace detail

// An act prepared and checked, performed at a later dispatcher turn so that
// a handler's modal loop never holds the call (study 14, "Modal loops").
// How a model's focus act arrives: as the program's own act (unstated: a
// semantic focus, which shows the focus cue), or as the keyboard's or the
// pointer's, whose focus-visible rule it then follows.
enum class FocusOrigin : std::uint8_t { unstated = 0, keyboard = 1, pointer = 2 };

struct PreparedAct final {
    ActKind kind{ActKind::semantic};
    // The reply's first line after "ok: ".
    std::string summary{};
    // semantic: the node, by its control and virtual child (empty for the
    // control's own node).
    std::uint64_t control_runtime_id{};
    std::string virtual_child{};
    SemanticAction action{SemanticAction::press};
    std::string value{};
    // semantic focus: the modality the focus takes (act's origin).
    FocusOrigin focus_origin{FocusOrigin::unstated};
    // presentation: the window's overrides to set.
    PresentationOverrides presentation{};
    // command: the command's stable ID, found again when performed.
    std::string command_id{};
    // input: the events, delivered in order through the window's session;
    // first, focus the target (keyboard with a target).
    std::vector<HostEventPayload> events{};
    bool focus_first{};
    // selection: the text control and its new selection.
    SemanticTextSelection selection{};
    // registry: the tool and its arguments.
    ToolEntry entry{};
    std::string arguments_json{};
    bool destructive{};
    // dialog_fill: the writes; virtual_answer: the dialog and its answer.
    std::vector<FieldWrite> writes{};
    std::uint64_t virtual_dialog{};
    HostDialogResult virtual_result{};
    // close_window: the window's handle.
    ApplicationWindowHandle window_handle{};
    // close_windows: the program's windows.
    std::vector<ApplicationWindowHandle> window_handles{};
    // reveal: scroll the control into view in every scrolling ancestor.
    // The target is a password field: the reply says only "ok" (study 9.1).
    bool protected_target{};
};

// What a posted act did, read by the call that posted it. UI thread only.
struct ActOutcome final {
    bool ran{};
    // The act's call returned. Until then a modal loop it entered (a dialog
    // it opened: a modal window, a virtual dialog) holds it, and the call
    // replies once the dialog is open (the MCP dialogs design).
    bool returned{};
    bool performed{};
    std::string detail{};
    // A registry tool's own reply, when the act was one.
    std::optional<ToolReply> reply{};
    // A close act: the window's close requests were posted to the UI
    // thread, and the program's closing handlers have run since (or the
    // window is gone), so its questions fell inside the call.
    bool closes_delivered{};
};

enum class WaitUntil : std::uint8_t {
    frame,
    idle,
    time,
    node,
    user_step,
};

// A condition on a node, for wait and for a batch's expect steps.
struct NodeCondition final {
    std::string target{};
    std::string within{};
    // "selected" (set), "-selected" (clear); empty: no state condition.
    std::string state{};
    std::optional<bool> exists{};
    std::optional<std::string> value{};
};

struct WaitSpec final {
    WaitUntil until{WaitUntil::idle};
    FrameTime target_time{};
    std::uint64_t paint_passes{};
    NodeCondition condition{};
    std::string user_step{};
};

struct AutomationCore::RunningCall final : public LibraryAllocated {
    CallId id{};
    std::string tool{};
    detail::JsonValue arguments{};
    CallPhase phase{CallPhase::starting};
    FrameTime started{};
    FrameTime deadline{};
    WindowRef window{};
    // The chain whose hold this call's control steps take (a batch's own
    // id, given to its steps); {} outside a batch.
    ChainId chain{};
    PreparedAct act{};
    std::shared_ptr<ActOutcome> outcome{};
    std::vector<FlatNode> before{};
    // forwarded: where the call went.
    ForwardedCall forwarded{};
    // The open dialog and the modal scope before the act (empty: none),
    // to tell what the act opened.
    std::string dialog_before{};
    std::string scope_before{};
    // The reply gives the act's changes as counts.
    bool terse{};
    // act names a row its list does not show: resolve_for_act gave the
    // list's node, and the act goes to the row by its ID through the list.
    bool offscreen{};
    std::vector<std::string> windows_before{};
    std::uint64_t paint_passes_before{};
    WaitSpec wait{};
    // A batch's steps, as tool names and argument objects.
    std::vector<std::string> step_tools{};
    std::vector<std::string> step_arguments{};
    std::vector<bool> step_expects{};
    std::size_t next_step{};
    std::unique_ptr<RunningCall> current{};
    std::string transcript{};
    std::vector<ToolImage> images{};
    // The bytes of `images`, against the batch's image bound.
    std::size_t image_bytes{};
    bool stop_on_error{true};
    // The user's take-backs when the call began: a different count later
    // means the user took control back while it ran.
    std::uint64_t take_backs_at_start{};
    // The act's control: checked (it may act), the take question asked for
    // it (and how many questions were answered before), and whether this
    // act's question gave the model control (its reply then carries a
    // snapshot, saving the model a call).
    bool control_checked{};
    bool asked_control{};
    std::uint64_t takes_answered_before{};
    bool took_control{};
    // The batch's steps' structured transcript (round 2): a JSON array.
    std::string steps_json{};
    // reset's report so far, and the dialogs it cancelled that were still
    // open, as window and dialog IDs.
    std::string reset_done{};
    std::string reset_left{};
    std::vector<std::string> reset_windows{};
    std::vector<std::string> reset_dialogs{};
    // What answers a question the program raises during the call
    // (on_unsaved, on_dialog, and whether a question no pre-answer covers
    // becomes a virtual dialog), and the model's question scope the call
    // holds open (post_act), which ends with the call at the latest, or
    // passes to the core when the call's act opened a virtual dialog.
    gui_forms::detail::ModelQuestionOptions question_options{};
    gui_forms::detail::ModelQuestionScope questions{};
    // dialog_answer on a tree dialog: the button pressed once the fields
    // are written and the window settled with none invalid (pending), and
    // the fields written (their nodes, to read their validity).
    bool press_pending{};
    PreparedAct press{};
    std::vector<FieldWrite> written{};
    // dialog_answer: the dialog answered, for the reply.
    std::string answered_dialog{};
    // disconnect: the hard mode, whose program questions go to the user
    // unless discard_unsaved answers them.
    bool disconnect_hard{};
    bool discard_unsaved{};
};

namespace detail {

// Whether `window` is idle at `now` (study 14): no posted work, no frame
// wanted, no timer due within `horizon`. `busy`, when idle is false, says
// what was still busy.
[[nodiscard]] bool window_idle(Window& window, FrameTime now, std::chrono::milliseconds horizon, std::string& busy);
[[nodiscard]] std::uint64_t paint_passes_of(const Window& window);

// The read-only tools. Each answers from `window` (live, attached).
[[nodiscard]] ToolReply snapshot_tool(AutomationCore& core, Window& window, const JsonValue& arguments);
[[nodiscard]] ToolReply text_read_tool(AutomationCore& core, Window& window, const JsonValue& arguments);
[[nodiscard]] ToolReply capture_tool(AutomationCore& core, Window& window, const JsonValue& arguments);
[[nodiscard]] ToolReply inspect_tool(AutomationCore& core, Window& window, const JsonValue& arguments,
                                     std::string_view arguments_json);
// The window line of an outline: role, title, stable ID, states, size.
void append_window_line(AutomationCore& core, Window& window, std::string& text);

// Reads a condition from a wait's or expect's arguments.
void read_condition(const JsonValue& arguments, NodeCondition& condition);
// Whether `condition` holds in `nodes`; `observed` says what was seen.
[[nodiscard]] bool condition_holds(std::span<const FlatNode> nodes, const NodeCondition& condition,
                                   std::string& observed);

// Registers the core's own inspect sections in `tools`.
void register_core_inspect_sections(ToolRegistry& tools);

// The tool name a command with stable ID `stable_id` is served under
// ("command_" and the ID, the tool alphabet's way), and whether `name` is a
// built-in tool's: for the MCP skills (src/controls/automation/skills).
[[nodiscard]] std::string model_command_tool_name(std::string_view stable_id);
[[nodiscard]] bool model_built_in_tool(std::string_view name) noexcept;

} // namespace detail
} // namespace gui_forms::automation

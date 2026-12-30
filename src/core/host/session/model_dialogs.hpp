#pragma once

// The model's questions and its virtual dialogs (notes: the IPC and MCP
// dialogs study, Part B, decisions M1, M3, M5 and M10, the owner's
// acceptance of 2026-12-11; the owner's rule that dialog tools belong in
// GUI.Forms for every program, never per program).
//
// While a model's call runs, a question the program raises through
// HostServices::show_dialog (a save-changes prompt, an Open or Save As
// dialog, a folder or colour dialog) is the model's, and is never shown as
// the host's own panel:
// - a pre-answer the call carries answers it at once: on_unsaved for a
//   message (save is Yes, or OK where there is no Yes; discard is No), and
//   on_dialog for a file, folder or colour dialog (its paths or colour, put
//   through the request's own checks and the model's file scope);
// - otherwise, when the call takes virtual dialogs (an act, a command, a
//   program tool, dialog_answer), the question becomes a virtual dialog: a
//   record holding the request, which the model reads with `dialogs` and
//   answers with `dialog_answer`, while show_dialog runs the host's nested
//   turns until it is answered or its scope ends;
// - otherwise (close and disconnect, which never leave a question waiting,
//   and a host that cannot run nested turns) it is cancelled, the program
//   stays as it was, and the call's reply gives the question.
//
// Scopes (M10 (a)): every scope belongs to the call that opened it, is held
// by that call's record (or by the automation core for a dialog that
// outlives the act that opened it: the chain rule, M1 (b)), and lives on
// the thread that opened it. Scopes nest: a call answering a dialog opens
// its own scope inside the scope of the call whose act opened the dialog,
// and a question raises into the scope of the call whose path asks it
// (current_model_cause, M6): the call's act run synchronously, work that
// act posted, or a close it asked for. A question a timer, a frame
// callback, a worker's post or any other program work raises while a
// scope is open is the program's, shown to the user. Ending a scope
// cancels the virtual dialogs it holds, so the program sees an ordinary
// cancel; no scope outlives its holder. There is no process-wide current
// call: a question on a thread with no scope of its own is the user's,
// whatever another thread's model is doing.
//
// The file scope (M5 (b)): a path a model gives is accepted only inside a
// root: the request's initial folder and its tree, a document root the
// program declared (add_model_file_root) or the launch's --mcp-files
// folders. A path outside is refused as declined; a path through a symbolic
// link is refused rather than followed. Replacing an existing file needs
// `overwrite`, which is a destructive act (the launch's one question).
//
// Thread: the tables are guarded by one mutex; every entry names the thread
// that made it, and the calls below act on the calling thread's entries
// unless they say otherwise. Nothing is called while the mutex is held.

#include "gui_forms/host/types/host_types.hpp"

#include <cstddef>
#include <cstdint>
#include <stxlib/optional.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::detail {

// on_unsaved: the answer to a save-changes question.
enum class ModelQuestionAnswer : std::uint8_t {
    none,
    save,
    discard,
};

// A model's answer to a host dialog: the pre-answer an act carries
// (on_dialog) and what dialog_answer gives a virtual dialog. Only the
// members the dialog's kind reads count; check_model_dialog_answer refuses
// members of another kind.
struct ModelDialogAnswer final {
    // Cancel the dialog (its Cancel button, Escape).
    bool cancel{};
    // A message: the button pressed.
    HostDialogChoice choice{HostDialogChoice::none};
    // An open dialog: one or more files; a save dialog: one file; a folder
    // dialog: one folder. Absolute, or relative to the request's initial
    // folder.
    std::vector<std::string> paths{};
    // A file dialog's filter, an index into the request's filters.
    stxlib::Optional<std::size_t> filter{};
    // A colour dialog's colour, 0xRRGGBBAA.
    stxlib::Optional<std::uint32_t> rgba{};
    // A save over an existing file is meant (M5: destructive).
    bool overwrite{};
};

// What a call's scope answers and how.
struct ModelQuestionOptions final {
    ModelQuestionAnswer unsaved{ModelQuestionAnswer::none};
    // on_dialog: the pre-answer for the first file, folder or colour dialog
    // the call raises; false for none.
    bool pre_answered{};
    ModelDialogAnswer pre_answer{};
    // A question no pre-answer covers becomes a virtual dialog (M3 (c));
    // false cancels it (close, disconnect).
    bool virtual_dialogs{};
};

struct ModelQuestion final {
    std::string title{};
    std::string message{};
    HostMessageButtons buttons{HostMessageButtons::ok};
    // A file, folder or colour dialog.
    bool path_dialog{};
    // What it was answered: a message's choice; ok for a file, folder or
    // colour dialog its on_dialog answered; none for one cancelled.
    HostDialogChoice choice{HostDialogChoice::none};
    // The virtual dialog it became (0: none): the model answers it; and
    // whether the model answered it (dialog_answer), false while it is open
    // and once cancelled.
    std::uint64_t dialog{};
    bool model_answered{};
    // A pre-answer refused by the request's checks or the file scope: why.
    std::string refusal{};
};

// Owners (guest automation, G1): every automation core numbers its calls
// from 1, so a call's key here carries its core's owner in its high bits:
// owner 0 is the application's core, and each guest's core is dispensed
// its own (next_model_question_owner). A core reads and ends only its own
// owner's scopes and virtual dialogs, so a dialog a guest's act raised is
// that guest's alone, never the embedder's automation's or another
// guest's. A question still goes to the scope of the call whose path asks
// it, whoever owns it.
inline constexpr std::uint32_t model_question_owner_shift = 40U;
[[nodiscard]] constexpr std::uint64_t model_question_owner(std::uint64_t key) noexcept {
    return key >> model_question_owner_shift;
}
// The key of call `call` of `owner`.
[[nodiscard]] constexpr std::uint64_t model_question_key(std::uint64_t owner, std::uint64_t call) noexcept {
    return (owner << model_question_owner_shift) + call;
}
// A new owner, from 1, never reused in the process. Any thread.
[[nodiscard]] std::uint64_t next_model_question_owner() noexcept;
// Ends every scope of `owner`, of every thread, cancelling their virtual
// dialogs: nothing the program asks afterwards is answered for that
// owner's model.
void end_owner_model_questions(std::uint64_t owner) noexcept;

// Starts `call`'s questions on this thread, inside any scope already open
// there. Throws std::bad_alloc, opening nothing.
void begin_model_questions(std::uint64_t call, ModelQuestionAnswer answer);
void begin_model_questions(std::uint64_t call, const ModelQuestionOptions& options);
// Ends `call`'s questions, moving the questions asked into `asked` and
// cancelling the virtual dialogs the scope holds. 0 ends every scope of
// the application's owner (0) on every thread (the last connection
// closing, a disconnect, a take-back): nothing the program asks afterwards
// is answered for its model; `asked` then takes nothing; a guest's scopes
// stay (end_owner_model_questions ends those). A call holding no scope
// changes nothing.
void end_model_questions(std::uint64_t call, std::vector<ModelQuestion>& asked) noexcept;
// Whether the calling thread is on the path of a call whose scope is open.
[[nodiscard]] bool model_questions_open() noexcept;

// The model's question scope, owned by the call that opened it (audit H2)
// or by the core that keeps it for a dialog the call's act opened:
// destroying the owner ends the scope, so no scope outlives its holder.
// Move-only: the moved-from scope holds nothing.
class ModelQuestionScope final {
public:
    ModelQuestionScope() noexcept {}
    ~ModelQuestionScope();
    ModelQuestionScope(const ModelQuestionScope&) = delete;
    ModelQuestionScope& operator=(const ModelQuestionScope&) = delete;
    ModelQuestionScope(ModelQuestionScope&& other) noexcept;
    ModelQuestionScope& operator=(ModelQuestionScope&& other) noexcept;

    // Opens `call`'s questions, ending any this scope held. Throws
    // std::bad_alloc, holding nothing.
    void open(std::uint64_t call, ModelQuestionAnswer answer);
    void open(std::uint64_t call, const ModelQuestionOptions& options);
    // Ends the scope, moving the questions asked into `asked`; nothing when
    // none is held.
    void end(std::vector<ModelQuestion>& asked) noexcept;
    // Forgets the scope without ending it: every scope was already ended
    // (drop_model_work, a take-back).
    void forget() noexcept;
    [[nodiscard]] bool held() const noexcept;
    // The call whose scope it is; 0 when none is held.
    [[nodiscard]] std::uint64_t call() const noexcept { return call_; }

private:
    std::uint64_t call_{};
};

// How show_dialog takes a request.
enum class ModelQuestionTurn : std::uint8_t {
    // No scope on this thread: the user's question, shown as usual.
    not_model,
    // Answered (or cancelled) at once: `result` holds the answer.
    answered,
    // A virtual dialog was opened (`dialog`): run nested turns until it is
    // no longer open, then take its result (finish_virtual_dialog).
    virtual_dialog,
};
// Takes `request` for the model when this thread has a scope. Throws
// std::bad_alloc, recording nothing.
[[nodiscard]] ModelQuestionTurn take_model_question(const HostDialogRequest& request, HostDialogResult& result,
                                                    std::uint64_t& dialog);
// As take_model_question, with no virtual dialog: a question no pre-answer
// covers is cancelled. Whether `request` was the model's.
[[nodiscard]] bool answer_model_question(const HostDialogRequest& request, HostDialogResult& result);

// ---- virtual dialogs ----

enum class VirtualDialogState : std::uint8_t {
    open,
    answered,
    cancelled,
};

// A copy of one virtual dialog, for the core's reads.
struct VirtualDialogView final {
    std::uint64_t dialog{};
    // The call whose scope holds it.
    std::uint64_t call{};
    // Its place among the open virtual dialogs, 0 the outermost.
    std::size_t depth{};
    HostDialogRequest request{};
    VirtualDialogState state{VirtualDialogState::open};
};

// Replaces `dialogs` with copies of the open virtual dialogs of this thread
// that `owner`'s calls hold, newest (the one the model faces) first.
void fill_virtual_dialogs(std::vector<VirtualDialogView>& dialogs, std::uint64_t owner);
// A copy of the open dialog `dialog` of this thread, held by a call of
// `owner`; false for none.
[[nodiscard]] bool find_virtual_dialog(std::uint64_t dialog, std::uint64_t owner, VirtualDialogView& view);
// Answers the open dialog `dialog` with `result` (checked by the caller:
// check_model_dialog_answer); false, changing nothing, when it is not open.
[[nodiscard]] bool answer_virtual_dialog(std::uint64_t dialog, const HostDialogResult& result);
[[nodiscard]] VirtualDialogState virtual_dialog_state(std::uint64_t dialog) noexcept;
// For show_dialog once the dialog is no longer open (or its nested turns
// ended without an answer): the model's answer, or a cancel for a dialog
// cancelled, never answered or unknown, into `result`; the record is
// forgotten.
void finish_virtual_dialog(std::uint64_t dialog, const HostDialogRequest& request, HostDialogResult& result) noexcept;
// Whether the scope of `call` holds an open virtual dialog (any thread).
[[nodiscard]] bool call_holds_open_dialogs(std::uint64_t call) noexcept;
// Changes whenever a virtual dialog opens, is answered or closes.
[[nodiscard]] std::uint64_t virtual_dialog_generation() noexcept;

// ---- the model's answers (M5) ----

enum class ModelAnswerCheck : std::uint8_t {
    accepted,
    // A member of another kind, a missing one, a choice the buttons lack, a
    // filter out of range, more than one path where one is taken.
    invalid,
    // The request's own checks refused it (check_file_exists,
    // check_path_exists, the default extension's filter): `reason` says
    // which. The dialog stays open, as the shell keeps its dialog open.
    refused,
    // Outside the model's file scope, or through a symbolic link.
    outside_scope,
    // The file exists and the answer did not say overwrite.
    needs_overwrite,
};

struct ModelAnswerVerdict final {
    ModelAnswerCheck check{ModelAnswerCheck::invalid};
    std::string reason{};
    // An accepted save replaces an existing file: destructive.
    bool overwrites{};
    // The accepted answer as the dialog's result.
    HostDialogResult result{};
};

// Checks `answer` against `request` as the shell checks the user's answer,
// and against the model's file scope. Reads the file system (whether the
// paths exist, and the links on them). Throws std::bad_alloc.
[[nodiscard]] ModelAnswerVerdict check_model_dialog_answer(const HostDialogRequest& request,
                                                           const ModelDialogAnswer& answer);

// A file a model's tool call writes outside any dialog (capture's path): the
// same boundary as every other path a model names. `path` must be absolute,
// inside the program's document roots or the launch's --mcp-files folders,
// reach no symbolic link below its root, name nothing that exists (a model's
// write never replaces a file) and lie in an existing folder. Empty when
// admitted, else the reason. Reads the file system. Throws std::bad_alloc.
[[nodiscard]] std::string model_new_file_refusal(const std::string& path);

// The program's document roots and the launch's --mcp-files folders: a
// model's path inside one is in scope. An absolute folder path; false,
// adding nothing, for a relative or empty one, or past 64 roots. Any thread.
[[nodiscard]] bool add_model_file_root(std::string_view directory);
void clear_model_file_roots() noexcept;
// Replaces `roots` with the roots, in the order they were added.
void fill_model_file_roots(std::vector<std::string>& roots);
inline constexpr std::size_t maximum_model_file_roots = 64U;

} // namespace gui_forms::detail

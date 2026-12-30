#include "model_dialogs.hpp"

#include "../../../platform/library_files.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "gui_forms/host/services/host_services.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <stxlib/threads.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::detail {
namespace {

// One open scope: its call, the thread it lives on, what it answers, and the
// questions asked in it so far.
struct ScopeEntry final {
    std::uint64_t call{};
    stxlib::ThreadIdentity thread{};
    ModelQuestionOptions options{};
    std::vector<ModelQuestion> asked{};
};

// One virtual dialog, from its opening in show_dialog to finish_virtual_dialog.
struct DialogEntry final {
    std::uint64_t dialog{};
    std::uint64_t call{};
    stxlib::ThreadIdentity thread{};
    HostDialogRequest request{};
    VirtualDialogState state{VirtualDialogState::open};
    HostDialogResult result{};
};

// Scopes and dialogs in opening order: the innermost scope of a thread and
// the newest dialog are its last entries. A thread holds at most a few
// scopes (an act, the dialog_answer inside it, a batch step), and a dialog
// nests at most HostServices::maximum_nested_modal_depth deep, so a linear
// search is the whole cost.
struct ModelQuestionTable final {
    stxlib::Mutex mutex{};
    std::vector<ScopeEntry> scopes{};
    std::vector<DialogEntry> dialogs{};
    std::uint64_t next_dialog{1U};
    std::uint64_t generation{1U};
    std::uint64_t next_owner{1U};
    std::vector<std::string> roots{};
};

// Never destroyed: a question asked as the process exits finds it.
ModelQuestionTable& table() noexcept {
    static ProcessStatic<ModelQuestionTable> questions{};
    return questions.get();
}

// The scope of the model call whose path `thread` is on (M6): the call's
// act, work it posted, or a close it asked for; null off every model's
// path, so a question a timer, a worker's post or the program's own close
// raises is the program's even while a call's scope is open. Under the
// lock.
ScopeEntry* path_scope(ModelQuestionTable& questions, const stxlib::ThreadIdentity thread) noexcept {
    const std::uint64_t cause = current_model_cause();
    if (cause == 0U) {
        return nullptr;
    }
    for (std::vector<ScopeEntry>::reverse_iterator scope = questions.scopes.rbegin(); scope != questions.scopes.rend();
         ++scope) {
        if ((*scope).thread == thread && (*scope).call == cause) {
            return &*scope;
        }
    }
    return nullptr;
}

ScopeEntry* scope_of(ModelQuestionTable& questions, const std::uint64_t call) noexcept {
    for (ScopeEntry& scope : questions.scopes) {
        if (scope.call == call) {
            return &scope;
        }
    }
    return nullptr;
}

DialogEntry* dialog_of(ModelQuestionTable& questions, const std::uint64_t dialog) noexcept {
    for (DialogEntry& entry : questions.dialogs) {
        if (entry.dialog == dialog) {
            return &entry;
        }
    }
    return nullptr;
}

// Cancels the open dialogs `call`'s scope holds; under the lock.
void cancel_dialogs_of(ModelQuestionTable& questions, const std::uint64_t call) noexcept {
    for (DialogEntry& entry : questions.dialogs) {
        if (entry.state != VirtualDialogState::open || entry.call != call) {
            continue;
        }
        entry.state = VirtualDialogState::cancelled;
        ++questions.generation;
    }
}

bool buttons_offer(HostMessageButtons buttons, HostDialogChoice choice) noexcept {
    switch (buttons) {
    case HostMessageButtons::ok: return choice == HostDialogChoice::ok;
    case HostMessageButtons::ok_cancel: return choice == HostDialogChoice::ok || choice == HostDialogChoice::cancel;
    case HostMessageButtons::yes_no: return choice == HostDialogChoice::yes || choice == HostDialogChoice::no;
    case HostMessageButtons::yes_no_cancel:
        return choice == HostDialogChoice::yes || choice == HostDialogChoice::no || choice == HostDialogChoice::cancel;
    case HostMessageButtons::retry_cancel:
        return choice == HostDialogChoice::retry || choice == HostDialogChoice::cancel;
    case HostMessageButtons::abort_retry_ignore:
        return choice == HostDialogChoice::abort || choice == HostDialogChoice::retry ||
               choice == HostDialogChoice::ignore;
    case HostMessageButtons::cancel_try_continue:
        return choice == HostDialogChoice::cancel || choice == HostDialogChoice::try_again ||
               choice == HostDialogChoice::continue_;
    }
    return false;
}

// The pre-answer to a message question: save is Yes (OK where there is no
// Yes), discard is No; a message with only OK is acknowledged; anything
// else is none (no pre-answer covers it).
HostDialogChoice pre_answered_choice(HostMessageButtons buttons, ModelQuestionAnswer answer) noexcept {
    if (buttons == HostMessageButtons::ok) {
        return HostDialogChoice::ok;
    }
    if (answer == ModelQuestionAnswer::save) {
        if (buttons_offer(buttons, HostDialogChoice::yes)) {
            return HostDialogChoice::yes;
        }
        if (buttons_offer(buttons, HostDialogChoice::ok)) {
            return HostDialogChoice::ok;
        }
    }
    if (answer == ModelQuestionAnswer::discard && buttons_offer(buttons, HostDialogChoice::no)) {
        return HostDialogChoice::no;
    }
    return HostDialogChoice::none;
}

// A cancel of `request`'s kind, as the host reports one.
void cancelled_result(const HostDialogRequest& request, HostDialogResult& result) {
    result.status = {};
    result.request_id = request.request_id;
    if (std::holds_alternative<HostMessageDialogRequest>(request.payload)) {
        result.payload = HostMessageDialogResult{};
    } else if (std::holds_alternative<HostColorDialogRequest>(request.payload)) {
        result.payload = HostColorDialogResult{};
    } else {
        result.payload = HostPathDialogResult{};
    }
}

// What the reply calls a dialog of `request`'s kind.
const char* request_kind_text(const HostDialogRequest& request) noexcept {
    if (std::holds_alternative<HostOpenFileDialogRequest>(request.payload)) {
        return "an Open dialog";
    }
    if (std::holds_alternative<HostSaveFileDialogRequest>(request.payload)) {
        return "a Save dialog";
    }
    if (std::holds_alternative<HostFolderDialogRequest>(request.payload)) {
        return "a folder dialog";
    }
    if (std::holds_alternative<HostColorDialogRequest>(request.payload)) {
        return "a colour dialog";
    }
    return "a message";
}

std::string request_title(const HostDialogRequest& request) {
    if (const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        return (*open).title;
    }
    if (const HostSaveFileDialogRequest* const save = std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        return (*save).title;
    }
    if (const HostFolderDialogRequest* const folder = std::get_if<HostFolderDialogRequest>(&request.payload)) {
        return (*folder).title;
    }
    if (const HostColorDialogRequest* const color = std::get_if<HostColorDialogRequest>(&request.payload)) {
        return (*color).title;
    }
    return std::string{};
}

// The opening steps of take_model_question, under the lock: the question's
// record and, for a message, its pre-answered choice.
struct QuestionStart final {
    bool scoped{};
    std::uint64_t call{};
    bool virtual_dialogs{};
    bool pre_answered{};
    ModelDialogAnswer pre_answer{};
    ModelQuestion asked{};
};

QuestionStart start_question(const HostDialogRequest& request) {
    QuestionStart start{};
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    ScopeEntry* const scope = path_scope(questions, stxlib::current_thread());
    if (scope == nullptr) {
        return start;
    }
    start.scoped = true;
    start.call = (*scope).call;
    start.virtual_dialogs = (*scope).options.virtual_dialogs;
    if (const HostMessageDialogRequest* const message = std::get_if<HostMessageDialogRequest>(&request.payload)) {
        start.asked.title = (*message).title;
        start.asked.message = (*message).message;
        start.asked.buttons = (*message).buttons;
        start.asked.choice = pre_answered_choice((*message).buttons, (*scope).options.unsaved);
        return start;
    }
    start.asked.path_dialog = true;
    const std::string title = request_title(request);
    start.asked.title = title.empty() ? std::string(request_kind_text(request)) : title;
    // The pre-answer answers the call's first such dialog only.
    if ((*scope).options.pre_answered) {
        start.pre_answered = true;
        start.pre_answer = std::move((*scope).options.pre_answer);
        (*scope).options.pre_answered = false;
        (*scope).options.pre_answer = ModelDialogAnswer{};
    }
    return start;
}

// Records `asked` in `call`'s scope and, when `open` is set, opens a
// virtual dialog for `request` there; the dialog's number, or 0.
std::uint64_t record_question(std::uint64_t call, const HostDialogRequest& request, ModelQuestion asked,
                              const bool open) {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    ScopeEntry* const scope = scope_of(questions, call);
    if (scope == nullptr) {
        return 0U;
    }
    std::uint64_t dialog = 0U;
    if (open) {
        DialogEntry entry{};
        entry.dialog = questions.next_dialog;
        entry.call = call;
        entry.thread = stxlib::current_thread();
        entry.request = request;
        cancelled_result(request, entry.result);
        questions.dialogs.push_back(std::move(entry));
        dialog = questions.next_dialog;
        ++questions.next_dialog;
        ++questions.generation;
        asked.dialog = dialog;
    }
    // The scope may have moved with the push (the dialogs are apart from it).
    ScopeEntry* const held = scope_of(questions, call);
    if (held != nullptr) {
        (*held).asked.push_back(std::move(asked));
    }
    return dialog;
}

ModelQuestionTurn take_question(const HostDialogRequest& request, HostDialogResult& result, std::uint64_t& dialog,
                                const bool allow_virtual) {
    dialog = 0U;
    QuestionStart start = start_question(request);
    if (!start.scoped) {
        return ModelQuestionTurn::not_model;
    }
    const bool opens_virtual = allow_virtual && start.virtual_dialogs;
    result.status = {};
    result.request_id = request.request_id;
    if (!start.asked.path_dialog) {
        if (start.asked.choice != HostDialogChoice::none) {
            HostMessageDialogResult answer{};
            answer.outcome = HostDialogOutcome::accepted;
            answer.choice = start.asked.choice;
            result.payload = answer;
            static_cast<void>(record_question(start.call, request, std::move(start.asked), false));
            return ModelQuestionTurn::answered;
        }
    } else if (start.pre_answered) {
        // Checked outside the lock: the check reads the file system.
        ModelAnswerVerdict verdict = check_model_dialog_answer(request, start.pre_answer);
        if (verdict.check == ModelAnswerCheck::accepted) {
            result = std::move(verdict.result);
            // Marks it answered for the reply (a path dialog has no choice).
            start.asked.choice = HostDialogChoice::ok;
            static_cast<void>(record_question(start.call, request, std::move(start.asked), false));
            return ModelQuestionTurn::answered;
        }
        start.asked.refusal = std::move(verdict.reason);
    }
    cancelled_result(request, result);
    dialog = record_question(start.call, request, std::move(start.asked), opens_virtual);
    return dialog != 0U ? ModelQuestionTurn::virtual_dialog : ModelQuestionTurn::answered;
}

// ---- the model's file scope ----

// `path` absolute (against `base` when relative and `base` is absolute),
// normalized; empty when it cannot be made absolute.
std::filesystem::path resolved_path(const std::string& path, const std::string& base) {
    std::filesystem::path given(path);
    if (given.empty()) {
        return std::filesystem::path{};
    }
    if (!given.is_absolute()) {
        const std::filesystem::path folder(base);
        if (folder.empty() || !folder.is_absolute()) {
            return std::filesystem::path{};
        }
        given = folder / given;
    }
    std::filesystem::path normal = given.lexically_normal();
    // "dir/" normalizes to "dir/" with an empty last part: drop it.
    if (!normal.has_filename() && normal.has_parent_path() && normal != normal.root_path()) {
        normal = normal.parent_path();
    }
    return normal;
}

// Whether `path` lies in `root` (both normalized and absolute): every part
// of the root begins the path.
bool lies_in(const std::filesystem::path& path, const std::filesystem::path& root) {
    std::filesystem::path::const_iterator part = path.begin();
    for (const std::filesystem::path& root_part : root) {
        if (root_part.empty()) {
            continue;
        }
        if (part == path.end() || *part != root_part) {
            return false;
        }
        ++part;
    }
    return true;
}

// The roots a model's path may lie in for `request`: its initial folder and
// the declared ones.
void scope_roots(const std::string& initial, std::vector<std::filesystem::path>& roots) {
    roots.clear();
    const std::filesystem::path first = resolved_path(initial, std::string{});
    if (!first.empty()) {
        roots.push_back(first);
    }
    std::vector<std::string> declared{};
    fill_model_file_roots(declared);
    for (const std::string& root : declared) {
        const std::filesystem::path made = resolved_path(root, std::string{});
        if (!made.empty()) {
            roots.push_back(made);
        }
    }
}

// Whether `path` is inside a root with no symbolic link below the root on
// the way to it (refused rather than followed: a link may lead out); the
// failure's reason into `reason`.
bool in_file_scope(const std::filesystem::path& path, const std::vector<std::filesystem::path>& roots,
                   std::string& reason) {
    const std::filesystem::path* inside = nullptr;
    for (const std::filesystem::path& root : roots) {
        if (!lies_in(path, root)) {
            continue;
        }
        // The longest root holding the path: the fewest parts to check.
        if (inside == nullptr || std::distance(root.begin(), root.end()) >
                                     std::distance((*inside).begin(), (*inside).end())) {
            inside = &root;
        }
    }
    if (inside == nullptr) {
        reason = "outside the folders a model may use: the dialog's own folder, the program's document folders and "
                 "the launch's --mcp-files folders";
        return false;
    }
    std::filesystem::path walked = *inside;
    std::filesystem::path::const_iterator part = path.begin();
    for (const std::filesystem::path& root_part : *inside) {
        if (!root_part.empty()) {
            ++part;
        }
    }
    for (; part != path.end(); ++part) {
        walked /= *part;
        const std::optional<stxlib::FileInformation> seen =
            platform::file_information(walked, stxlib::LinkMode::no_follow);
        if (!seen.has_value()) {
            break;
        }
        if ((*seen).kind == stxlib::FileKind::symbolic_link) {
            reason = "the path goes through a symbolic link (" + walked.string() + "), which a model's path may not";
            return false;
        }
    }
    return true;
}

// A save name without an extension takes the default one.
std::filesystem::path with_default_extension(std::filesystem::path path, const std::string& extension) {
    if (extension.empty() || path.has_extension()) {
        return path;
    }
    std::string name = path.filename().string();
    if (extension.front() != '.') {
        name += '.';
    }
    name += extension;
    path.replace_filename(name);
    return path;
}

void verdict_refused(ModelAnswerVerdict& verdict, ModelAnswerCheck check, std::string reason) {
    verdict.check = check;
    verdict.reason = std::move(reason);
}

// Checks one path of a file or folder answer: in scope, then the request's
// checks. Returns false with the verdict set.
struct PathRules final {
    bool must_be_file{};
    bool must_be_folder{};
    bool parent_must_exist{};
    bool save{};
    bool confirm_overwrite{};
};

bool check_path(const std::filesystem::path& path, const std::vector<std::filesystem::path>& roots,
                const PathRules& rules, const bool overwrite, ModelAnswerVerdict& verdict) {
    std::string reason{};
    if (!in_file_scope(path, roots, reason)) {
        verdict_refused(verdict, ModelAnswerCheck::outside_scope, path.string() + ": " + reason);
        return false;
    }
    const bool file = platform::names_regular_file(path);
    const bool folder = platform::names_directory(path);
    if (rules.must_be_folder && !folder) {
        verdict_refused(verdict, ModelAnswerCheck::refused, path.string() + " is not a folder");
        return false;
    }
    if (rules.must_be_file && !file) {
        verdict_refused(verdict, ModelAnswerCheck::refused, path.string() + " is not an existing file");
        return false;
    }
    if (rules.save && folder) {
        verdict_refused(verdict, ModelAnswerCheck::refused, path.string() + " is a folder, not a file name");
        return false;
    }
    if (rules.parent_must_exist && !platform::names_directory(path.parent_path())) {
        verdict_refused(verdict, ModelAnswerCheck::refused,
                        "the folder " + path.parent_path().string() + " does not exist");
        return false;
    }
    if (rules.save && file) {
        if (rules.confirm_overwrite && !overwrite) {
            verdict_refused(verdict, ModelAnswerCheck::needs_overwrite,
                            path.string() + " exists: answer with overwrite true to replace it (a destructive act)");
            return false;
        }
        verdict.overwrites = true;
    }
    return true;
}

bool filter_in_range(const stxlib::Optional<std::size_t>& filter, std::size_t count, ModelAnswerVerdict& verdict) {
    const std::size_t* const chosen = filter.value();
    if (chosen == nullptr || *chosen < count) {
        return true;
    }
    verdict_refused(verdict, ModelAnswerCheck::invalid,
                    "filter is an index into the dialog's " + std::to_string(count) + " filters");
    return false;
}

void check_message(const HostMessageDialogRequest& message, const ModelDialogAnswer& answer,
                   ModelAnswerVerdict& verdict) {
    if (!answer.paths.empty() || answer.rgba.present() || answer.filter.present()) {
        verdict_refused(verdict, ModelAnswerCheck::invalid, "a message takes a button (choice), not paths or a colour");
        return;
    }
    HostMessageDialogResult answered{};
    if (answer.cancel || answer.choice == HostDialogChoice::cancel) {
        answered.outcome = HostDialogOutcome::cancelled;
        answered.choice = buttons_offer(message.buttons, HostDialogChoice::cancel) ? HostDialogChoice::cancel
                                                                                   : HostDialogChoice::none;
    } else if (answer.choice != HostDialogChoice::help && buttons_offer(message.buttons, answer.choice)) {
        answered.outcome = HostDialogOutcome::accepted;
        answered.choice = answer.choice;
    } else {
        verdict_refused(verdict, ModelAnswerCheck::invalid, "the message has no such button");
        return;
    }
    verdict.result.payload = answered;
    verdict.check = ModelAnswerCheck::accepted;
}

void check_paths(const HostDialogRequest& request, const ModelDialogAnswer& answer, ModelAnswerVerdict& verdict) {
    std::string initial{};
    std::size_t most = 1U;
    std::size_t filters = 0U;
    PathRules rules{};
    std::string extension{};
    if (const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        initial = (*open).initial_directory;
        if ((*open).allow_multiple) {
            most = HostServices::maximum_dialog_paths;
        }
        filters = (*open).filters.size();
        rules.must_be_file = (*open).check_file_exists;
        rules.parent_must_exist = (*open).check_path_exists;
    } else if (const HostSaveFileDialogRequest* const save =
                   std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        initial = (*save).initial_directory;
        filters = (*save).filters.size();
        rules.save = true;
        rules.must_be_file = (*save).check_file_exists;
        rules.parent_must_exist = (*save).check_path_exists;
        rules.confirm_overwrite = (*save).confirm_overwrite;
        extension = (*save).default_extension;
    } else if (const HostFolderDialogRequest* const folder =
                   std::get_if<HostFolderDialogRequest>(&request.payload)) {
        initial = (*folder).initial_directory;
        rules.must_be_folder = true;
    }
    if (answer.rgba.present() || answer.choice != HostDialogChoice::none) {
        verdict_refused(verdict, ModelAnswerCheck::invalid, "a file or folder dialog takes paths, not a button or a colour");
        return;
    }
    if (rules.must_be_folder && answer.filter.present()) {
        verdict_refused(verdict, ModelAnswerCheck::invalid, "a folder dialog has no filters");
        return;
    }
    if (answer.paths.empty() || answer.paths.size() > most) {
        verdict_refused(verdict, ModelAnswerCheck::invalid,
                        most == 1U ? std::string("the dialog takes one path")
                                   : "the dialog takes 1 to " + std::to_string(most) + " paths");
        return;
    }
    if (!filter_in_range(answer.filter, filters, verdict)) {
        return;
    }
    std::vector<std::filesystem::path> roots{};
    scope_roots(initial, roots);
    HostPathDialogResult chosen{};
    chosen.outcome = HostDialogOutcome::accepted;
    chosen.paths.reserve(answer.paths.size());
    for (const std::string& given : answer.paths) {
        std::filesystem::path path = resolved_path(given, initial);
        if (path.empty()) {
            verdict_refused(verdict, ModelAnswerCheck::invalid,
                            given + " is relative and the dialog names no folder: give an absolute path");
            return;
        }
        if (rules.save) {
            path = with_default_extension(std::move(path), extension);
        }
        if (!check_path(path, roots, rules, answer.overwrite, verdict)) {
            return;
        }
        chosen.paths.push_back(path.string());
    }
    chosen.chosen_filter = answer.filter;
    verdict.result.payload = std::move(chosen);
    verdict.check = ModelAnswerCheck::accepted;
}

void check_color(const HostColorDialogRequest& color, const ModelDialogAnswer& answer, ModelAnswerVerdict& verdict) {
    const std::uint32_t* const rgba = answer.rgba.value();
    if (rgba == nullptr || !answer.paths.empty() || answer.choice != HostDialogChoice::none ||
        answer.filter.present()) {
        verdict_refused(verdict, ModelAnswerCheck::invalid, "a colour dialog takes a colour, #RRGGBB or #RRGGBBAA");
        return;
    }
    HostColorDialogResult chosen{};
    chosen.outcome = HostDialogOutcome::accepted;
    // A dialog without alpha answers an opaque colour, as its picker does.
    chosen.rgba = color.allow_alpha ? *rgba : (*rgba | 0xFFU);
    verdict.result.payload = chosen;
    verdict.check = ModelAnswerCheck::accepted;
}

} // namespace

void begin_model_questions(const std::uint64_t call, const ModelQuestionAnswer answer) {
    ModelQuestionOptions options{};
    options.unsaved = answer;
    begin_model_questions(call, options);
}

void begin_model_questions(const std::uint64_t call, const ModelQuestionOptions& options) {
    ScopeEntry entry{};
    entry.call = call;
    entry.thread = stxlib::current_thread();
    entry.options = options;
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    // A call opens one scope: a second opening replaces the first's options
    // and keeps its place.
    if (ScopeEntry* const open = scope_of(questions, call)) {
        (*open).options = std::move(entry.options);
        (*open).asked.clear();
        return;
    }
    questions.scopes.push_back(std::move(entry));
}

std::uint64_t next_model_question_owner() noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    const std::uint64_t owner = questions.next_owner;
    ++questions.next_owner;
    return owner;
}

void end_owner_model_questions(const std::uint64_t owner) noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    std::size_t index = 0U;
    while (index < questions.scopes.size()) {
        if (model_question_owner(questions.scopes[index].call) != owner) {
            ++index;
            continue;
        }
        questions.scopes.erase(questions.scopes.begin() + static_cast<std::ptrdiff_t>(index));
    }
    for (DialogEntry& entry : questions.dialogs) {
        if (entry.state == VirtualDialogState::open && model_question_owner(entry.call) == owner) {
            entry.state = VirtualDialogState::cancelled;
            ++questions.generation;
        }
    }
}

void end_model_questions(const std::uint64_t call, std::vector<ModelQuestion>& asked) noexcept {
    if (call == 0U) {
        end_owner_model_questions(0U);
        return;
    }
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    for (std::size_t index = 0U; index < questions.scopes.size(); ++index) {
        if (questions.scopes[index].call != call) {
            continue;
        }
        asked = std::move(questions.scopes[index].asked);
        questions.scopes.erase(questions.scopes.begin() + static_cast<std::ptrdiff_t>(index));
        cancel_dialogs_of(questions, call);
        return;
    }
}

bool model_questions_open() noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    const bool open = path_scope(questions, stxlib::current_thread()) != nullptr;
    return open;
}

ModelQuestionScope::~ModelQuestionScope() {
    std::vector<ModelQuestion> dropped{};
    end(dropped);
}

ModelQuestionScope::ModelQuestionScope(ModelQuestionScope&& other) noexcept : call_(other.call_) {
    other.call_ = 0U;
}

ModelQuestionScope& ModelQuestionScope::operator=(ModelQuestionScope&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    std::vector<ModelQuestion> dropped{};
    end(dropped);
    call_ = other.call_;
    other.call_ = 0U;
    return *this;
}

void ModelQuestionScope::open(const std::uint64_t call, const ModelQuestionAnswer answer) {
    ModelQuestionOptions options{};
    options.unsaved = answer;
    open(call, options);
}

void ModelQuestionScope::open(const std::uint64_t call, const ModelQuestionOptions& options) {
    std::vector<ModelQuestion> dropped{};
    end(dropped);
    begin_model_questions(call, options);
    call_ = call;
}

void ModelQuestionScope::end(std::vector<ModelQuestion>& asked) noexcept {
    if (call_ == 0U) {
        return;
    }
    end_model_questions(call_, asked);
    call_ = 0U;
}

void ModelQuestionScope::forget() noexcept {
    call_ = 0U;
}

bool ModelQuestionScope::held() const noexcept {
    const bool holding = call_ != 0U;
    return holding;
}

ModelQuestionTurn take_model_question(const HostDialogRequest& request, HostDialogResult& result,
                                      std::uint64_t& dialog) {
    const ModelQuestionTurn turn = take_question(request, result, dialog, true);
    return turn;
}

bool answer_model_question(const HostDialogRequest& request, HostDialogResult& result) {
    std::uint64_t dialog = 0U;
    const bool model = take_question(request, result, dialog, false) != ModelQuestionTurn::not_model;
    return model;
}

// ---- virtual dialogs ----

void fill_virtual_dialogs(std::vector<VirtualDialogView>& dialogs, const std::uint64_t owner) {
    dialogs.clear();
    ModelQuestionTable& questions = table();
    const stxlib::ThreadIdentity thread = stxlib::current_thread();
    const stxlib::ScopedLock lock(questions.mutex);
    std::size_t depth = 0U;
    for (const DialogEntry& entry : questions.dialogs) {
        if (entry.state != VirtualDialogState::open || entry.thread != thread ||
            model_question_owner(entry.call) != owner) {
            continue;
        }
        VirtualDialogView view{};
        view.dialog = entry.dialog;
        view.call = entry.call;
        view.depth = depth;
        view.request = entry.request;
        view.state = entry.state;
        dialogs.push_back(std::move(view));
        ++depth;
    }
    std::reverse(dialogs.begin(), dialogs.end());
}

bool find_virtual_dialog(const std::uint64_t dialog, const std::uint64_t owner, VirtualDialogView& view) {
    std::vector<VirtualDialogView> open{};
    fill_virtual_dialogs(open, owner);
    for (VirtualDialogView& candidate : open) {
        if (candidate.dialog != dialog) {
            continue;
        }
        view = std::move(candidate);
        return true;
    }
    return false;
}

bool answer_virtual_dialog(const std::uint64_t dialog, const HostDialogResult& result) {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    DialogEntry* const entry = dialog_of(questions, dialog);
    if (entry == nullptr || (*entry).state != VirtualDialogState::open ||
        (*entry).thread != stxlib::current_thread()) {
        return false;
    }
    (*entry).result = result;
    (*entry).result.status = {};
    (*entry).result.request_id = (*entry).request.request_id;
    (*entry).state = VirtualDialogState::answered;
    ++questions.generation;
    return true;
}

VirtualDialogState virtual_dialog_state(const std::uint64_t dialog) noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    const DialogEntry* const entry = dialog_of(questions, dialog);
    const VirtualDialogState state = entry == nullptr ? VirtualDialogState::cancelled : (*entry).state;
    return state;
}

void finish_virtual_dialog(const std::uint64_t dialog, const HostDialogRequest& request,
                           HostDialogResult& result) noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    for (std::size_t index = 0U; index < questions.dialogs.size(); ++index) {
        DialogEntry& entry = questions.dialogs[index];
        if (entry.dialog != dialog) {
            continue;
        }
        // The call's record says how it ended, for the call's reply.
        if (ScopeEntry* const scope = scope_of(questions, entry.call)) {
            for (ModelQuestion& asked : (*scope).asked) {
                if (asked.dialog != dialog) {
                    continue;
                }
                asked.model_answered = entry.state == VirtualDialogState::answered;
                if (const HostMessageDialogResult* const message =
                        std::get_if<HostMessageDialogResult>(&entry.result.payload)) {
                    if (asked.model_answered) {
                        asked.choice = (*message).choice;
                    }
                }
            }
        }
        // Moved, not copied: nothing here may throw.
        if (entry.state == VirtualDialogState::answered) {
            result = std::move(entry.result);
        } else {
            result.status = {};
            result.request_id = request.request_id;
            result.payload = std::move(entry.result.payload);
        }
        questions.dialogs.erase(questions.dialogs.begin() + static_cast<std::ptrdiff_t>(index));
        ++questions.generation;
        return;
    }
    // Unknown (every scope ended and the table was cleared of it): a cancel,
    // built in place. A message's cancel is its empty result.
    result.status = {};
    result.request_id = request.request_id;
    if (std::holds_alternative<HostColorDialogRequest>(request.payload)) {
        result.payload.emplace<HostColorDialogResult>();
    } else if (std::holds_alternative<HostMessageDialogRequest>(request.payload)) {
        result.payload.emplace<HostMessageDialogResult>();
    } else {
        result.payload.emplace<HostPathDialogResult>();
    }
}

bool call_holds_open_dialogs(const std::uint64_t call) noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    for (const DialogEntry& entry : questions.dialogs) {
        if (entry.call == call && entry.state == VirtualDialogState::open) {
            return true;
        }
    }
    return false;
}

std::uint64_t virtual_dialog_generation() noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    const std::uint64_t generation = questions.generation;
    return generation;
}

// ---- the model's answers ----

ModelAnswerVerdict check_model_dialog_answer(const HostDialogRequest& request, const ModelDialogAnswer& answer) {
    ModelAnswerVerdict verdict{};
    verdict.result.request_id = request.request_id;
    if (answer.cancel && !std::holds_alternative<HostMessageDialogRequest>(request.payload)) {
        cancelled_result(request, verdict.result);
        verdict.check = ModelAnswerCheck::accepted;
        return verdict;
    }
    if (const HostMessageDialogRequest* const message = std::get_if<HostMessageDialogRequest>(&request.payload)) {
        check_message(*message, answer, verdict);
    } else if (const HostColorDialogRequest* const color = std::get_if<HostColorDialogRequest>(&request.payload)) {
        check_color(*color, answer, verdict);
    } else {
        check_paths(request, answer, verdict);
    }
    return verdict;
}

std::string model_new_file_refusal(const std::string& path) {
    const std::filesystem::path given(path);
    if (given.empty() || !given.is_absolute()) {
        return "the path must be absolute";
    }
    const std::filesystem::path normal = resolved_path(path, std::string{});
    std::vector<std::filesystem::path> roots{};
    scope_roots(std::string{}, roots);
    std::string reason{};
    if (!in_file_scope(normal, roots, reason)) {
        reason = normal.string() + ": " + reason;
        return reason;
    }
    if (platform::file_information(normal, stxlib::LinkMode::no_follow).has_value()) {
        return "something is already at " + normal.string() + " (a model's write never replaces a file)";
    }
    if (!platform::names_directory(normal.parent_path())) {
        return "the folder " + normal.parent_path().string() + " does not exist";
    }
    return std::string{};
}

bool add_model_file_root(const std::string_view directory) {
    const std::filesystem::path root(directory);
    if (directory.empty() || !root.is_absolute()) {
        return false;
    }
    std::string normal = root.lexically_normal().string();
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    if (std::find(questions.roots.begin(), questions.roots.end(), normal) != questions.roots.end()) {
        return true;
    }
    if (questions.roots.size() >= maximum_model_file_roots) {
        return false;
    }
    questions.roots.push_back(std::move(normal));
    return true;
}

void clear_model_file_roots() noexcept {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    questions.roots.clear();
}

void fill_model_file_roots(std::vector<std::string>& roots) {
    ModelQuestionTable& questions = table();
    const stxlib::ScopedLock lock(questions.mutex);
    roots = questions.roots;
}

} // namespace gui_forms::detail

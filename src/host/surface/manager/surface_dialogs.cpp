// The window manager's dialogs (surface_manager_internal.hpp). A message
// box is drawn by the manager as a modal layer over its owner, as the X11
// host's retained dialog is. The file, folder and colour dialogs are the
// host's own (SurfaceHost::start_dialog): the run's thread runs nested turns
// until the host answers. A folder dialog the host does not offer (the
// browser has none) is the manager's own, drawn like the message box.
#include "surface_manager_internal.hpp"
#include "gui_forms/detail/environment.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "gui_forms/controls/list_box.hpp"
#include "gui_forms/controls/text_box.hpp"
#include "../../../platform/library_files.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <string>
#include <stxlib/ascii.hpp>
#include <stxlib/gate.hpp>
#include <stxlib/optional.hpp>
#include <system_error>
#include <variant>

namespace gui_forms::host::surface_detail {
namespace {

struct MessageState;

struct ChoiceAction final {
    MessageState* state;
    HostDialogChoice choice;
    void operator()(ButtonBase&) const;
};
struct MessageClosed final {
    MessageState* state;
    void operator()() const;
};
struct MessageHelpKey final {
    MessageState* state;
    bool operator()() const;
};

struct MessageState final {
    NativeWindow& owner;
    const HostDialogRequest& request;
    std::shared_ptr<Panel> root;
    std::shared_ptr<Button> accept_button;
    std::shared_ptr<Button> cancel_button;
    std::vector<SubscriptionToken> tokens;
    HostDialogResult result;
    bool done{};

    MessageState(NativeWindow& host, const HostDialogRequest& source) : owner(host), request(source) {
        result.request_id = request.request_id;
        result.payload = HostMessageDialogResult{};
        root = make_control<Panel>(StableId("host.dialog.root"));
        (*root).set_background({244, 246, 249, 255});
    }
    void finish(HostDialogChoice choice) {
        if (choice == HostDialogChoice::help) {
            help(false);
            return;
        }
        const HostDialogOutcome outcome =
            choice == HostDialogChoice::cancel ? HostDialogOutcome::cancelled : HostDialogOutcome::accepted;
        result.payload = HostMessageDialogResult{outcome, choice};
        done = true;
    }
    void help(bool keyboard_initiated) {
        if (!owner.services) {
            return;
        }
        HostDialogHelpEvent event{};
        event.request_id = request.request_id;
        event.keyboard_initiated = keyboard_initiated;
        static_cast<void>((*owner.services).publish_dialog_help(event));
    }
};

void ChoiceAction::operator()(ButtonBase&) const { (*state).finish(choice); }
void MessageClosed::operator()() const { (*state).done = true; }
bool MessageHelpKey::operator()() const {
    (*state).help(true);
    return true;
}

std::string choice_label(HostDialogChoice choice) {
    if (choice == HostDialogChoice::try_again) {
        return "Try Again";
    }
    std::string text = host_dialog_choice_name(choice);
    if (!text.empty()) {
        text[0] = stxlib::ascii_upper(text[0]);
    }
    return text;
}

std::vector<HostDialogChoice> message_choices(const HostMessageDialogRequest& message) {
    std::vector<HostDialogChoice> choices;
    switch (message.buttons) {
    case HostMessageButtons::ok:
        choices = {HostDialogChoice::ok};
        break;
    case HostMessageButtons::ok_cancel:
        choices = {HostDialogChoice::ok, HostDialogChoice::cancel};
        break;
    case HostMessageButtons::yes_no:
        choices = {HostDialogChoice::yes, HostDialogChoice::no};
        break;
    case HostMessageButtons::yes_no_cancel:
        choices = {HostDialogChoice::yes, HostDialogChoice::no, HostDialogChoice::cancel};
        break;
    case HostMessageButtons::retry_cancel:
        choices = {HostDialogChoice::retry, HostDialogChoice::cancel};
        break;
    case HostMessageButtons::abort_retry_ignore:
        choices = {HostDialogChoice::abort, HostDialogChoice::retry, HostDialogChoice::ignore};
        break;
    case HostMessageButtons::cancel_try_continue:
        choices = {HostDialogChoice::cancel, HostDialogChoice::try_again, HostDialogChoice::continue_};
        break;
    default:
        choices = {HostDialogChoice::ok};
        break;
    }
    if (message.help_button) {
        choices.push_back(HostDialogChoice::help);
    }
    return choices;
}

// "#rrggbb" as 0xRRGGBBAA with alpha 255; none for anything else.
std::optional<std::uint32_t> parse_color(std::string_view text) {
    if (text.size() != 7U || text.front() != '#') {
        return std::nullopt;
    }
    std::uint32_t value = 0U;
    for (std::size_t index = 1U; index < text.size(); ++index) {
        const char digit = text[index];
        std::int32_t number = -1;
        if (digit >= '0' && digit <= '9') {
            number = digit - '0';
        }
        if (digit >= 'a' && digit <= 'f') {
            number = digit - 'a' + 10;
        }
        if (digit >= 'A' && digit <= 'F') {
            number = digit - 'A' + 10;
        }
        if (number < 0) {
            return std::nullopt;
        }
        value = (value << 4U) | static_cast<std::uint32_t>(number);
    }
    const std::uint32_t rgba = (value << 8U) | 0xFFU;
    return rgba;
}

HostDialogResult path_result(const HostDialogRequest& request, const PendingDialog& answer) {
    HostDialogResult result;
    result.request_id = request.request_id;
    if (answer.outcome == SurfaceDialogOutcome::failed) {
        result.status.error = HostServiceError::backend_failure;
        result.payload = HostPathDialogResult{};
        return result;
    }
    HostPathDialogResult paths;
    if (answer.outcome == SurfaceDialogOutcome::accepted && !answer.paths.empty()) {
        paths.outcome = HostDialogOutcome::accepted;
        paths.paths = answer.paths;
    }
    result.payload = std::move(paths);
    return result;
}

// The manager's folder chooser: the folder shown (its path in an editable
// line, Enter goes there), its subfolders (a double click or Enter opens
// one), Up, and Choose, which answers the selected subfolder or, with none
// selected, the folder shown.
struct FolderState;
struct FolderAction final {
    FolderState* state;
    std::int32_t action;
    void operator()(ButtonBase&) const;
};
struct FolderActivate final {
    FolderState* state;
    void operator()(std::size_t index) const;
};
struct FolderEnterPath final {
    FolderState* state;
    void operator()(const std::string& text) const;
};
struct FolderClosed final {
    FolderState* state;
    void operator()() const;
};

struct FolderState final {
    const HostDialogRequest& request;
    std::shared_ptr<Panel> root;
    std::shared_ptr<TextBox> location;
    std::shared_ptr<ListBox> list;
    std::shared_ptr<Label> status;
    std::shared_ptr<Button> accept_button;
    std::shared_ptr<Button> cancel_button;
    std::vector<SubscriptionToken> tokens;
    // The subfolders listed, in the list's order.
    std::vector<std::filesystem::path> folders;
    std::filesystem::path directory;
    HostDialogResult result;
    bool done{};

    explicit FolderState(const HostDialogRequest& source) : request(source) {
        result.request_id = request.request_id;
        result.payload = HostPathDialogResult{};
        root = make_control<Panel>(StableId("host.dialog.root"));
        (*root).set_background({244, 246, 249, 255});
    }
    std::shared_ptr<Button> button(std::string id, std::string text, Rect bounds, std::int32_t action) {
        const std::shared_ptr<Button> control = make_control<Button>(StableId(std::move(id)), std::move(text));
        (*control).set_bounds(bounds);
        (*control).font = FontSpec{FontRole::control, 14, 400, false};
        (*root).add_child(control);
        tokens.push_back((*control).clicked().subscribe(FolderAction{this, action}));
        return control;
    }
    // Shows `destination` when it names a folder; otherwise the folder
    // shown stays, with a note.
    void show(const std::filesystem::path& destination) {
        const std::filesystem::path absolute = platform::absolute_path(destination);
        if (absolute.empty() || !platform::names_directory(absolute)) {
            (*status).text = "Choose an existing folder.";
            return;
        }
        directory = absolute.lexically_normal();
        (*location).text = directory.string();
        folders.clear();
        std::vector<platform::ListedEntry> listed;
        const bool listing_read = platform::list_directory_entries(directory, listed);
        for (std::size_t index = 0U; index < listed.size(); ++index) {
            if (listed[index].kind == stxlib::FileKind::directory) {
                folders.push_back(listed[index].path);
            }
        }
        std::vector<std::string> names;
        names.reserve(folders.size());
        for (std::size_t index = 0U; index < folders.size(); ++index) {
            names.push_back(folders[index].filename().string() + "/");
        }
        (*list).items = std::move(names);
        (*status).text = listing_read ? "" : "This folder cannot be listed.";
    }
    void choose() {
        std::filesystem::path chosen = directory;
        const std::span<const std::size_t> selected = (*list).selected_indices();
        if (!selected.empty() && selected[0] < folders.size()) {
            chosen = folders[selected[0]];
        }
        if (chosen.empty() || !platform::names_directory(chosen)) {
            (*status).text = "Choose an existing folder.";
            return;
        }
        HostPathDialogResult accepted{};
        accepted.outcome = HostDialogOutcome::accepted;
        accepted.paths.push_back(chosen.string());
        result.payload = std::move(accepted);
        done = true;
    }
};

void FolderAction::operator()(ButtonBase&) const {
    switch (action) {
    case 1:
        (*state).choose();
        break;
    case 2:
        (*state).show((*state).directory.parent_path());
        break;
    default:
        (*state).done = true;
        break;
    }
}
void FolderActivate::operator()(std::size_t index) const {
    if (index < (*state).folders.size()) {
        (*state).show((*state).folders[index]);
    }
}
void FolderEnterPath::operator()(const std::string& text) const { (*state).show(std::filesystem::path(text)); }
void FolderClosed::operator()() const { (*state).done = true; }

struct OpenFolderWindow final {
    Runtime& runtime;
    SurfaceApplicationWindow& entry;
    HostWindowId id;
    Rect bounds;

    std::shared_ptr<NativeWindow> operator()() {
        return runtime.add(std::move(entry), id, bounds, false);
    }
};

// The closed callback borrows FolderState. Close the modal window before
// that state leaves scope, including when focus or a nested turn throws.
struct FolderModal final {
    Runtime& runtime;
    HostWindowId id;
    NativeWindow& native;

    FolderModal(Runtime& held_runtime, const HostWindowId window, NativeWindow& held_native) noexcept
        : runtime(held_runtime), id(window), native(held_native) {}
    FolderModal(const FolderModal&) = delete;
    FolderModal& operator=(const FolderModal&) = delete;
    FolderModal(FolderModal&&) = delete;
    FolderModal& operator=(FolderModal&&) = delete;
    void close() const {
        runtime.desk.end_modal(id);
        native.close(HostCloseReason::application, true);
    }
    ~FolderModal() {
        if (!finished) {
            const stxlib::OperationStatus result = stxlib::call_as_result("folder.cleanup", *this);
            if (result.failed()) {
                gui_forms::fail_fast("folder.cleanup", "modal window could not release its borrowed state");
            }
        }
    }
    void operator()() const { close(); }
    bool finished{};
};

} // namespace

HostDialogResult message_dialog(NativeWindow& owner, const HostDialogRequest& request,
                                const HostMessageDialogRequest& message) {
    Runtime& runtime = owner.runtime;
    MessageState state(owner, request);
    const Size size{560.0, 250.0};
    const std::shared_ptr<Label> text = make_control<Label>(StableId("host.dialog.message"), message.message);
    (*text).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::content, 15, 400, false});
    (*text).text_wrapping = TextWrapping::word;
    (*text).set_bounds({22.0, 20.0, 516.0, 164.0});
    if (message.right_align || message.rtl_reading) {
        (*text).alignment = HorizontalAlignment::end;
    }
    (*state.root).add_child(text);
    const std::vector<HostDialogChoice> choices = message_choices(message);
    for (std::size_t index = 0U; index < choices.size(); ++index) {
        const HostDialogChoice choice = choices[index];
        // The button's stable ID: the choice's name with '-' for '_', as the
        // X11 host's retained dialog names it (stable IDs are lowercase ASCII
        // segments). The label ("Yes", "Try Again") was used before, and
        // StableId refused its capitals, so every message box threw before
        // it opened: Plan Paint's "Save changes?" failed, and with it File >
        // Open on a modified picture.
        std::string name = host_dialog_choice_name(choice);
        for (std::size_t letter = 0U; letter < name.size(); ++letter) {
            if (name[letter] == '_') {
                name[letter] = '-';
            }
        }
        const std::shared_ptr<Button> button =
            make_control<Button>(StableId("host.dialog.choice." + name), choice_label(choice));
        const double left = 538.0 - static_cast<double>(choices.size() - index) * 110.0;
        (*button).set_bounds({left, 200.0, 100.0, 32.0});
        (*button).font = FontSpec{FontRole::control, 14, 400, false};
        (*state.root).add_child(button);
        state.tokens.push_back((*button).clicked().subscribe(ChoiceAction{&state, choice}));
        if (choice == message.default_choice) {
            state.accept_button = button;
        }
        if (choice == HostDialogChoice::cancel) {
            state.cancel_button = button;
        }
    }
    SurfaceApplicationWindow entry;
    entry.stable_id = "host.dialog";
    entry.owner_id = owner.entry.stable_id;
    entry.tool_window = true;
    entry.options.title = message.title;
    entry.options.initial_size = size;
    entry.options.minimum_size = size;
    entry.options.print_metrics_on_close = false;
    entry.options.closed = MessageClosed{&state};
    entry.model = std::make_unique<Window>(state.root, size);
    if (state.accept_button) {
        (*entry.model).set_accept_button(state.accept_button);
        (*state.accept_button).default_button = true;
    }
    if (state.cancel_button) {
        (*entry.model).set_cancel_button(state.cancel_button);
    }
    AcceleratorToken help_key = (*entry.model).register_accelerator(
        *state.root, KeyGesture{PhysicalKey::f1, Modifier::none}, MessageHelpKey{&state});
    // A layer of its own, owned by the dialog's owner and outside the run's
    // windowing table (a host dialog is no program window).
    const HostWindowId id = runtime.allocate_private_window();
    SurfaceDeskLayerInit layer{};
    layer.id = id;
    layer.owner = owner.window_id;
    layer.kind = HostWindowKind::standard;
    layer.content = runtime.desk.placement(HostWindowKind::standard, owner.window_id, size);
    layer.minimum = size;
    layer.resizable = false;
    if (!runtime.desk.add(layer)) {
        help_key.disconnect();
        HostDialogResult refused;
        refused.request_id = request.request_id;
        refused.status.error = HostServiceError::too_large;
        return refused;
    }
    const std::optional<Rect> placed = runtime.desk.content(id);
    std::shared_ptr<NativeWindow> native;
    try {
        native = runtime.add(std::move(entry), id, placed.has_value() ? *placed : layer.content, false);
    } catch (...) {
        runtime.desk.remove(id);
        help_key.disconnect();
        HostDialogResult failed;
        failed.request_id = request.request_id;
        failed.status.error = HostServiceError::backend_failure;
        return failed;
    }
    runtime.begin_modal_scope(id);
    runtime.activate(id, true);
    // A turn that throws (an allocation in compose or the raster) closes
    // the dialog's window before this frame unwinds: its closed callback
    // points at state, and Runtime's destructor would otherwise call it on
    // the unwound stack (A-gf-host-02-F9).
    try {
        while (!state.done && !owner.closed && !runtime.quitting) {
            runtime.step();
        }
    } catch (...) {
        help_key.disconnect();
        runtime.desk.end_modal(id);
        (*native).close(HostCloseReason::application, true);
        throw;
    }
    help_key.disconnect();
    runtime.desk.end_modal(id);
    // Closed here; Runtime::reclaim releases it.
    (*native).close(HostCloseReason::application, true);
    if (!owner.closed) {
        runtime.activate(owner.window_id, true);
    }
    state.tokens.clear();
    return state.result;
}

HostDialogResult folder_dialog(NativeWindow& owner, const HostDialogRequest& request,
                               const HostFolderDialogRequest& folder) {
    Runtime& runtime = owner.runtime;
    FolderState state(request);
    const Size size{560.0, 420.0};
    state.location = make_control<TextBox>(StableId("host.dialog.location"));
    (*state.location).set_bounds({16.0, 16.0, 456.0, 32.0});
    (*state.location).accepts_enter = true;
    (*state.root).add_child(state.location);
    static_cast<void>(state.button("host.dialog.up", "Up", {484.0, 16.0, 60.0, 32.0}, 2));
    state.list = make_control<ListBox>(StableId("host.dialog.folders"));
    (*state.list).set_bounds({16.0, 60.0, 528.0, 260.0});
    (*state.list).font = FontSpec{FontRole::content, 15, 400, false};
    (*state.root).add_child(state.list);
    state.status = make_control<Label>(StableId("host.dialog.status"), std::string());
    (*state.status).set_bounds({16.0, 330.0, 528.0, 28.0});
    (*state.root).add_child(state.status);
    state.accept_button = state.button("host.dialog.accept", "Choose", {324.0, 372.0, 104.0, 32.0}, 1);
    state.cancel_button = state.button("host.dialog.cancel", "Cancel", {440.0, 372.0, 104.0, 32.0}, 0);
    state.tokens.push_back((*state.list).item_activated().subscribe(FolderActivate{&state}));
    state.tokens.push_back((*state.location).committed().subscribe(FolderEnterPath{&state}));
    // The request's folder, else the home directory, else the root.
    const gui_forms::detail::LiveValue home(gui_forms::detail::LiveVariable::home);
    std::filesystem::path start = folder.initial_directory.empty()
                                      ? std::filesystem::path(home.set() ? std::string(home.view()) : std::string("/"))
                                      : std::filesystem::path(folder.initial_directory);
    if (!platform::names_directory(start)) {
        start = "/";
    }
    state.show(start);
    SurfaceApplicationWindow entry;
    entry.stable_id = "host.dialog";
    entry.owner_id = owner.entry.stable_id;
    entry.tool_window = true;
    entry.options.title = folder.title.empty() ? std::string("Choose a folder") : folder.title;
    entry.options.initial_size = size;
    entry.options.minimum_size = size;
    entry.options.print_metrics_on_close = false;
    entry.options.closed = FolderClosed{&state};
    entry.model = std::make_unique<Window>(state.root, size);
    (*entry.model).set_accept_button(state.accept_button);
    (*state.accept_button).default_button = true;
    (*entry.model).set_cancel_button(state.cancel_button);
    // A layer of its own over the owner, outside the run's windowing table,
    // as the message box's (message_dialog).
    const HostWindowId id = runtime.allocate_private_window();
    SurfaceDeskLayerInit layer{};
    layer.id = id;
    layer.owner = owner.window_id;
    layer.kind = HostWindowKind::standard;
    layer.content = runtime.desk.placement(HostWindowKind::standard, owner.window_id, size);
    layer.minimum = size;
    layer.resizable = false;
    if (!runtime.desk.add(layer)) {
        HostDialogResult refused;
        refused.request_id = request.request_id;
        refused.status.error = HostServiceError::too_large;
        return refused;
    }
    const std::optional<Rect> placed = runtime.desk.content(id);
    OpenFolderWindow open{runtime, entry, id, placed.value_or(layer.content)};
    const stxlib::OperationResult<std::shared_ptr<NativeWindow>> opened =
        stxlib::call_as_result("folder.open", open);
    if (opened.failed()) {
        runtime.desk.remove(id);
        HostDialogResult failed;
        failed.request_id = request.request_id;
        failed.status.error = HostServiceError::backend_failure;
        return failed;
    }
    NativeWindow& native = **opened.value();
    FolderModal modal{runtime, id, native};
    runtime.begin_modal_scope(id);
    runtime.activate(id, true);
    static_cast<void>((*native.entry.model).request_focus(state.list));
    while (!state.done && !owner.closed && !runtime.quitting) {
        runtime.step();
    }
    modal.finished = true;
    modal.close();
    if (!owner.closed) {
        runtime.activate(owner.window_id, true);
    }
    state.tokens.clear();
    return state.result;
}

HostDialogResult host_dialog(NativeWindow& owner, const HostDialogRequest& request) {
    Runtime& runtime = owner.runtime;
    const std::uint64_t ticket = runtime.next_dialog_ticket();
    const HostServiceStatus started = runtime.host.start_dialog(request, ticket);
    const HostFolderDialogRequest* folder = std::get_if<HostFolderDialogRequest>(&request.payload);
    if (!started.accepted() && started.error == HostServiceError::unsupported && folder != nullptr) {
        const HostDialogResult chosen = folder_dialog(owner, request, *folder);
        return chosen;
    }
    if (!started.accepted()) {
        HostDialogResult refused;
        refused.request_id = request.request_id;
        refused.status = started;
        return refused;
    }
    const PendingDialog answer = runtime.wait_for_dialog(ticket);
    if (std::holds_alternative<HostColorDialogRequest>(request.payload)) {
        // The host answers "#rrggbb": an accepted colour is opaque.
        HostDialogResult result;
        result.request_id = request.request_id;
        HostColorDialogResult chosen;
        const std::optional<std::uint32_t> rgba = parse_color(answer.text);
        if (answer.outcome == SurfaceDialogOutcome::accepted && rgba.has_value()) {
            chosen.outcome = HostDialogOutcome::accepted;
            chosen.rgba = *rgba;
        }
        if (answer.outcome == SurfaceDialogOutcome::failed) {
            result.status.error = HostServiceError::backend_failure;
        }
        result.payload = chosen;
        return result;
    }
    const HostDialogResult result = path_result(request, answer);
    return result;
}

} // namespace gui_forms::host::surface_detail

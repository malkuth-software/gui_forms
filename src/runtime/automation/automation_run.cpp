#include "automation_run_internal.hpp"
#include "../../controls/automation/help/automation_help.hpp"
#include "../../controls/automation/guest/guest_providers.hpp"
#include "../../controls/automation/skills/model_skills.hpp"

#include "../../core/application/application_state.hpp"
#include "../../core/application/library_options.hpp"
#include "../../core/host/session/session_directory.hpp"
#include "../../core/failure/fail_fast.hpp"

#include "gui_forms/allocation/library_memory/program_allocator.hpp"
#include "gui_forms/detail/environment.hpp"
#include "gui_forms/automation/marks/automation_marks.hpp"
#include "../../controls/automation/marks/automation_marks_internal.hpp"
#include "gui_forms/components/business_card/business_card.hpp"
#include "gui_forms/dispatcher/operation/dispatch_operation.hpp"
#include "gui_forms/window.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/desktop.hpp>
#include <stxlib/path.hpp>
#include <stxlib/process.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>

#include <algorithm>
#include <iterator>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <string_view>
#include <utility>
#include <vector>
#include <stxlib/threads.hpp>

namespace gui_forms::automation {

CallStop::~CallStop() = default;

namespace {

// The longest a driver sleeps before looking at its stop again.
constexpr std::chrono::milliseconds stop_slice{10};


// Letters and digits of `text`, lowercased.
std::string identity_part(std::string_view text) {
    std::string part{};
    for (const char character : text) {
        if (character >= 'A' && character <= 'Z') {
            part += static_cast<char>(character - 'A' + 'a');
        } else if ((character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')) {
            part += character;
        }
    }
    return part;
}

// ---- the steps a driver runs on the UI thread -----------------------------------

struct BeginWork final {
    AutomationCore* core{};
    std::string_view tool{};
    std::string* arguments{};
    CallStart* start{};
    void operator()() const {
        *start = (*core).begin(tool, std::move(*arguments), FrameClock::now());
    }
};

struct StepWork final {
    AutomationCore* core{};
    CallId id{};
    StepOutcome* outcome{};
    void operator()() const { *outcome = (*core).step(id, FrameClock::now()); }
};

struct CancelWork final {
    AutomationCore* core{};
    CallId id{};
    void operator()() const noexcept { (*core).cancel(id); }
};

struct SyncWork final {
    AutomationRun* run{};
    void operator()() const { (*run).sync_tools(); }
};

// Serving starts at the UI thread's turn after a window joined
// (AutomationRun::window_ready).
// The command folder's start-up text, at the first window's next turn.
struct AnnounceWork final {
    AutomationRun* run{};
    void operator()() const { (*run).announce_door(); }
};

struct ServeWork final {
    AutomationRun* run{};
    void operator()() const {
        (*run).serve_when_ready();
        (*run).sync_tools();
    }
};

struct ClientWork final {
    AutomationRun* run{};
    ClientIdentity client{};
    void operator()() const { (*run).core().set_client(client); }
};

// Standard input ended (mcp_transport.cpp): the stdio session ends there.
struct StdioEndedWork final {
    AutomationRun* run{};
    void operator()() const noexcept { (*run).stdio_ended(); }
};

struct CloseAllWork final {
    AutomationRun* run{};
    void operator()() const noexcept { (*run).close_all(); }
};

// The console takes new lines from the record (MCP 1.0.5).
struct ConsoleWork final {
    StockPresenter* presenter{};
    void operator()() const noexcept {
        try {
            (*presenter).console_changed();
        } catch (...) {
            // The console could not take the lines (no memory): the next
            // record tries again.
        }
    }
};

// A socket connection's command reaches the program (the owner's UCI
// model): the windows join the core if they had not, the model's attachment
// begins if it had ended (a no-op otherwise: control and state are the
// program's, whichever connection a command comes on), and the client is
// named as it named itself.
struct BeginAttachWork final {
    AutomationRun* run{};
    ClientIdentity client{};
    void operator()() const {
        (*run).join_pending();
        (*run).core().begin_session(FrameClock::now());
        (*run).core().set_client(client);
    }
};

// The last connection closed: a question scope a call left open closes,
// so the program's own questions are the user's (MCP round 4's close bug);
// control stays the program's, as the next connection finds it.
struct IdleAttachWork final {
    AutomationRun* run{};
    void operator()() const noexcept { (*run).core().drop_model_work(); }
};

// The skills of a session, made on the UI thread from the specs it binds.
struct FillSkillsWork final {
    const std::vector<ToolSpec>* specs{};
    const std::string* note{};
    std::vector<StaticSkill>* skills{};
    void operator()() const {
        SkillInputs inputs{};
        inputs.tools = *specs;
        inputs.identity = automation_identity();
        inputs.product = program_identity().product;
        inputs.note = *note;
        gather_skill_inputs(inputs);
        make_model_skills(inputs, *skills);
    }
};

struct FillSpecsWork final {
    AutomationRun* run{};
    std::vector<ToolSpec>* specs{};
    std::uint64_t* generation{};
    void operator()() const {
        (*run).core().fill_tool_specs(*specs);
        *generation = (*run).core().tool_generation();
    }
};

} // namespace

namespace {

// One launch argument read into `launch`; `next` is the argument after it
// (null for none). True when it took `next` too.
bool read_launch_argument(std::string_view argument, const std::string* next, AutomationLaunch& launch) {
    // --mcp is the help panel about MCP, not a mode (owner, MCP 1.0.6).
    if (argument == "--mcp") {
        launch.print_mcp_help = true;
        launch.help_panel = true;
    }
    if (argument == "--mcp-shared") {
        launch.shared = true;
    }
    if (argument == "--mcp-fcfs") {
        launch.fcfs = true;
    }
    if (argument == "--mcp-appearance-review") {
        launch.appearance_review = true;
    }
    if (argument == "--mcp-socket") {
        launch.print_socket = true;
    }
    if (argument == "--mcp-diagnostics") {
        launch.diagnostics = true;
    }
    if (argument == "--help") {
        launch.print_help = true;
    }
    if (argument == "--mcp-help") {
        launch.print_mcp_help = true;
        if (next != nullptr && !(*next).empty() && (*next)[0] != '-') {
            launch.help_topic = *next;
            return true;
        }
    }
    if (argument == "--mcp-script" && next != nullptr) {
        launch.script_path = *next;
        return true;
    }
    if (argument == "--mcp-files" && next != nullptr) {
        launch.file_roots.push_back(*next);
        return true;
    }
    return false;
}

// Reads GUI.Forms' options up to `--` (library_options.hpp): nothing at or
// after it is GUI.Forms', and `--` is never an option's value.
void read_launch_arguments(const std::vector<std::string>& arguments, AutomationLaunch& launch) {
    for (std::vector<std::string>::const_iterator argument = arguments.begin(); argument != arguments.end(); ++argument) {
        if (gui_forms::detail::ends_library_options(*argument)) {
            return;
        }
        const std::vector<std::string>::const_iterator following = std::next(argument);
        const bool next_valued = following != arguments.end() && !gui_forms::detail::ends_library_options(*following);
        const std::string* const next = next_valued ? &*following : nullptr;
        if (read_launch_argument(*argument, next, launch)) {
            // The value was this option's: the walk goes on after it.
            if (following == arguments.end()) {
                return;
            }
            argument = following;
        }
    }
}

} // namespace

AutomationLaunch read_automation_launch() {
    AutomationLaunch launch{};
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    const stxlib::OperationResult<stxlib::ProcessArguments> read = stxlib::process_arguments();
    if (read.succeeded()) {
        const stxlib::ProcessArguments& host = *read.value();
        std::vector<std::string> arguments{};
        for (stxlib::usize index = 1; index < host.count(); ++index) {
            const stxlib::View<char> bytes = host.argument(index).bytes();
            arguments.emplace_back(bytes.data(), static_cast<std::size_t>(bytes.count()));
        }
        read_launch_arguments(arguments, launch);
    }
    // What a program took from its argv first (on macOS the process's own
    // arguments are that argv, edited in place).
    read_launch_arguments(detail::taken_mcp_arguments(), launch);
    const std::string_view variable = gui_forms::detail::start_value(gui_forms::detail::StartVariable::mcp);
    if (variable == "shared") {
        launch.shared = true;
    }
    if (variable == "fcfs") {
        launch.fcfs = true;
    }
    if (gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::mcp)) {
        launch.diagnostics = true;
    }
    // Both asked: shared, the launch that asks the user.
    if (launch.shared) {
        launch.fcfs = false;
    }
#endif
    return launch;
}

const char* automation_launch_refusal(const AutomationLaunch& launch, bool test_controls) noexcept {
    if (launch.appearance_review && !test_controls) {
        return "--mcp-appearance-review is not available in this build (debug and test builds only)";
    }
    return nullptr;
}

// What every program tells a model first; the program's own note follows.
constexpr std::string_view base_instructions =
    "A GUI.Forms program. Read it with windows and snapshot; act with act, pointer and keyboard; each act replies "
    "with what changed. Destructive acts ask the user once per launch. A dialog your act opens is yours: dialogs "
    "reads it as a form and dialog_answer fills it and presses its button in one call; a file, folder, colour or "
    "message dialog the program raises under your act is never shown and waits for dialog_answer, or is answered "
    "ahead with on_dialog. Paths stay inside the dialog's folder, the program's document folders and the "
    "launch's --mcp-files folders; replacing a file is destructive. A dialog the program opened by itself is "
    "the user's to answer.";

std::string automation_identity() {
    const std::string_view own(mcp_identity_override());
    if (!own.empty()) {
        return std::string(own);
    }
    const ProgramIdentity& program = program_identity();
    const std::string vendor = identity_part(program.vendor);
    const std::string product = identity_part(program.product);
    if (vendor.empty() || product.empty()) {
        return std::string("app.guiforms.program");
    }
    std::string identity = "app." + vendor + "." + product;
    if (identity.size() > 128U) {
        identity.resize(128U);
    }
    return identity;
}

// The launch's control settings: a script is AI-led (it has no user to
// ask) unless --mcp-shared asks for the user, --mcp-fcfs lets the first act
// take control at once, --mcp-shared is the default control model, and an
// appearance review needs no control.
namespace {

ControlSettings control_settings(const AutomationLaunch& launch) noexcept {
    ControlSettings settings{};
    settings.ai_led = !launch.shared && !launch.script_path.empty();
    settings.first_come = launch.fcfs;
    settings.appearance_review = launch.appearance_review;
    return settings;
}

// The core's settings: the defaults, with the diagnostics sections served
// in a release build when the launch opted in.
AutomationSettings core_settings(const AutomationLaunch& launch) {
    AutomationSettings settings{};
    settings.diagnostics = launch.diagnostics;
    // The identity's last segment (app.<vendor>.<product>: the product).
    const std::string identity = automation_identity();
    const std::size_t dot = identity.rfind('.');
    settings.frame_name = dot == std::string::npos ? identity : identity.substr(dot + 1U);
    return settings;
}

} // namespace

// ---- the run ----------------------------------------------------------------------

namespace {

// Counts a call being driven for as long as it lives.
struct DrivingCall final {
    explicit DrivingCall(std::atomic<std::int32_t>* counted) noexcept : count(counted) { ++(*count); }
    std::atomic<std::int32_t>* count{};
    DrivingCall(const DrivingCall&) = delete;
    DrivingCall& operator=(const DrivingCall&) = delete;
    ~DrivingCall() { --(*count); }
};

// A frame-clock interval as STXlib's Duration, for its sleep.
stxlib::Duration stxlib_interval(const FrameInterval interval) noexcept {
    const stxlib::Duration converted = stxlib::Duration::nanoseconds(
        static_cast<stxlib::i64>(std::chrono::duration_cast<std::chrono::nanoseconds>(interval).count()));
    return converted;
}

} // namespace

AutomationRun::AutomationRun(AutomationLaunch launch)
    : launch_(std::move(launch)), control_(control_settings(launch_), &presenter_),
      core_(control_, core_settings(launch_)) {
    presenter_.bind_control(&control_);
    presenter_.set_unsigned(launch_.appearance_review);
    // M4 (a): a shared launch (the default, and any --mcp-shared) shows the
    // model's host dialogs; first come and scripts do not.
    presenter_.set_shared(!launch_.fcfs && (launch_.shared || launch_.script_path.empty()));
    for (const std::string& root : launch_.file_roots) {
        // A folder refused (relative, not UTF-8, past 64) adds no scope:
        // paths in it are declined with the scope's reason, as any outside.
        static_cast<void>(add_model_file_root(root.c_str()));
    }
    presenter_.set_console_log(&console_log_);
    // A launch that asked for MCP joins its windows as they become ready;
    // one that did not waits for its first attach connection.
    joins_windows_ = launch_.requested();
}

AutomationRun::~AutomationRun() {
    ended_.store(true);
    gui_forms::detail::install_window_ready_hook(nullptr, nullptr);
    detail::clear_guest_provider_hook(this);
    // A call whose window closed under it answers at its next step slice;
    // up to a second for it, then a moment for the transport to write it.
    const FrameTime deadline = FrameClock::now() + std::chrono::seconds(1);
    bool waited = false;
    while (driving_.load() > 0 && FrameClock::now() < deadline) {
        waited = true;
        stxlib::sleep_for(stxlib_interval(stop_slice));
    }
    if (waited) {
        stxlib::sleep_for(stxlib_interval(std::chrono::milliseconds(200)));
    }
    // The attach loop is told to stop first (Loop::stop, sticky): its run
    // closes every stream and listener, discarding, and raises their ended
    // events, so no new accept, refusal or first line starts work while
    // the attach server and the door go (audit R-043). The loop object
    // stays alive inside its LoopThread until both are gone: their
    // destructors still call it (close_listener, close, resume) and wait
    // for their streams' ended events, which that run delivers. Joining it
    // first (LoopThread::stop, which moves the loop out and destroys it at
    // the join) left them an empty loop, a requirement failure that ended
    // the process before the command folder was removed.
    if (attach_loop_) {
        (*attach_loop_).loop().stop();
    }
    // Then the attach server, the script and the transport: their calls end
    // (the windows are gone, so their steps answer window_gone; their
    // streams have ended or end now) and their tasks are joined before the
    // core they drive is destroyed.
    attach_.reset();
    presenter_.set_control_hook(nullptr, nullptr);
    door_server_.reset();
    door_.reset();
    // The loop last: its destructor joins the run, which has returned or
    // returns once the closes above are done, then destroys the loop.
    attach_loop_.reset();
    script_.reset();
    if (transport_) {
        (*transport_).stop();
    }
    transport_.reset();
    control_.disconnect();
    presenter_.bind_control(nullptr);
}

void AutomationRun::start() {
    gui_forms::detail::install_window_ready_hook(&AutomationRun::window_ready, this);
    // A guest provider added or removed (G6) binds the tools again, so the
    // client sees tools/list_changed at once.
    detail::install_guest_provider_hook(&AutomationRun::guest_providers_changed, this);
    // AI-led: the model holds control from the start.
    control_.begin_ai_led(FrameClock::now());
    const char* const refusal = automation_launch_refusal(launch_, test_controls_built());
    if (refusal != nullptr) {
        // Refused outright: a review launch never falls back to a signed
        // one, nor a release build to an unsigned one.
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: %s\n", refusal));
    } else if (launch_.print_mcp_help) {
        // Help only: nothing is served, nothing listens, nobody is asked.
        sync_tools();
        return;
    } else if (launch_.shared || launch_.fcfs || launch_.appearance_review) {
        std::string error{};
        transport_ = McpTransport::claim(*this, error);
        if (!transport_) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: MCP is not available: %s\n", error.c_str()));
            door_failures_.push_back("MCP on standard input and output: " + error);
        }
    }
    if (!launch_.script_path.empty()) {
        std::string error{};
        script_ = ScriptRunner::start(*this, launch_.script_path, error);
        if (!script_) {
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: --mcp-script: %s\n", error.c_str()));
        }
    }
    if (refusal == nullptr && attach_wanted(launch_) && start_attach_loop()) {
        // The command folder first: the discovery entry names it.
        open_door();
        std::string error{};
        attach_ = AttachServer::start(*this, (*attach_loop_).loop(), error);
        if (!attach_) {
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: attach is not available: %s\n", error.c_str()));
            door_failures_.push_back("the socket: " + error);
        }
    }
    if (door_) {
        write_door_info(control_.state());
    }
    sync_tools();
}

void AutomationRun::window_ready(void* context, SurfaceRoot& window, std::string_view stable_id,
                                 const ApplicationWindowHandle& handle) noexcept {
    AutomationRun& run = *static_cast<AutomationRun*>(context);
    // Only application windows reach the hook, and every one is a Window
    // (attach_application_window's callers).
    Window* const model = static_cast<Window*>(&window);
    try {
        const std::shared_ptr<gui_forms::detail::ApplicationWindowState> state =
            gui_forms::detail::ApplicationHandleAccess::state(handle);
        const bool passive_popup = state != nullptr && (*state).passive_popup;
        if (!run.door_announced_ && (run.door_ || !run.door_failures_.empty()) && !passive_popup) {
            static_cast<void>((*model).dispatcher().begin_invoke(AnnounceWork{&run}));
        }
        if (!run.joins_windows_) {
            // No client yet (a program launched without a flag): the window
            // waits for the first attach connection, and only its
            // dispatcher is kept, for posting work to the UI thread.
            if (run.presenter_.presenter_window(*model)) {
                return;
            }
            // The presenter's windows (the connection question) are owned
            // by the first program window.
            if (!passive_popup) {
                run.presenter_.set_windowing(handle, stable_id, (*model).window_ref());
            }
            PendingJoin pending{};
            pending.window = (*model).window_ref();
            pending.stable_id = std::string(stable_id);
            pending.passive_popup = passive_popup;
            pending.handle = handle;
            run.pending_.push_back(std::move(pending));
            const stxlib::ScopedLock lock(run.mutex_);
            run.dispatchers_.push_back((*model).dispatcher());
            return;
        }
        run.join_window(*model, stable_id, passive_popup, handle);
    } catch (const std::exception& failure) {
        // %.*s takes an int; a longer id is cut at INT_MAX bytes.
        const std::size_t shown = std::min(stable_id.size(), static_cast<std::size_t>(INT_MAX));
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: the automation could not join window %.*s: %s\n",
                                       static_cast<std::int32_t>(shown), stable_id.data(), failure.what()));
    }
}

void AutomationRun::join_window(Window& window, std::string_view stable_id, bool passive_popup,
                                const ApplicationWindowHandle& handle) {
    AutomationRun& run = *this;
    Window* const model = &window;
    {
        if (!run.core_.attach_window(*model, std::string(stable_id), passive_popup, handle)) {
            return;
        }
        run.presenter_.set_windowing(handle, stable_id, (*model).window_ref());
        bool closing = false;
        bool client_seen = false;
        ClientIdentity client{};
        {
            const stxlib::ScopedLock lock(run.mutex_);
            run.dispatchers_.push_back((*model).dispatcher());
            closing = run.closing_;
            client_seen = run.client_seen_;
            client = run.client_;
        }
        // A client seen before this window joined (set_client ignores the
        // same client posted again).
        if (client_seen) {
            run.core_.set_client(client);
        }
        // Serving starts at the UI thread's next turn after the first window
        // joined, not here: the hook runs before the window's ready callback,
        // which may register the program's tools, commands and note. Until
        // serving starts nothing reads the client's input, so initialize's
        // answer and the first tools/list carry the built-in set and the
        // first window's tools together (1.0.3 served from launch and bound
        // tools one by one while serving, so a tools/list could see part of
        // the built-in set: macos-arm64, gui_forms_mcp_launch_tests). Each
        // window posts until serving starts, so a window that closes before
        // its turn leaves the next one to start it. A dispatcher that takes
        // no work starts it now.
        if (!run.serving_started()) {
            DispatchOperation posted = (*model).dispatcher().begin_invoke(ServeWork{&run});
            if (!posted.pending()) {
                run.serve_when_ready();
            }
        }
        run.sync_tools();
        // The input closed before this window joined, so no close reached
        // it: it closes at the UI thread's next turn, once it is running.
        if (closing) {
            static_cast<void>((*model).dispatcher().begin_invoke(CloseAllWork{&run}));
        }
    }
}

void AutomationRun::join_pending() {
    if (joins_windows_) {
        return;
    }
    joins_windows_ = true;
    // The dispatchers were kept as the windows became ready; join_window
    // keeps them again, so the list starts over.
    {
        const stxlib::ScopedLock lock(mutex_);
        dispatchers_.clear();
    }
    std::vector<PendingJoin> pending = std::move(pending_);
    pending_.clear();
    for (const PendingJoin& entry : pending) {
        Window* const window = entry.window.get();
        if (window == nullptr) {
            continue;
        }
        try {
            join_window(*window, entry.stable_id, entry.passive_popup, entry.handle);
        } catch (const std::exception& failure) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: the automation could not join window %s: %s\n",
                                           entry.stable_id.c_str(), failure.what()));
        }
    }
}

void AutomationRun::guest_providers_changed(void* context) noexcept {
    AutomationRun& run = *static_cast<AutomationRun*>(context);
    WindowDispatcher dispatcher = run.home_dispatcher();
    if (!dispatcher.window_alive()) {
        // No window yet: the first one's join binds the tools.
        return;
    }
    try {
        static_cast<void>(dispatcher.begin_invoke(SyncWork{&run}));
    } catch (const std::bad_alloc&) {
        // Not posted (no memory): the tools are bound again after the next
        // call.
    }
}

WindowDispatcher AutomationRun::home_dispatcher() const {
    const stxlib::ScopedLock lock(mutex_);
    for (const WindowDispatcher& dispatcher : dispatchers_) {
        if (dispatcher.window_alive()) {
            return dispatcher;
        }
    }
    return WindowDispatcher{};
}


bool AutomationRun::wait_for_window(const CallStop* stop) const {
    while (!ended_.load()) {
        if (stop != nullptr && (*stop).stopped()) {
            return false;
        }
        {
            const stxlib::ScopedLock lock(mutex_);
            if (!dispatchers_.empty()) {
                return true;
            }
        }
        stxlib::sleep_for(stxlib_interval(stop_slice));
    }
    return false;
}

ToolReply AutomationRun::drive(std::string_view tool, std::string arguments_json, const CallStop* stop,
                               std::string_view typed) {
    const DrivingCall driving(&driving_);
    if (typed.empty()) {
        console_log_.record_call(tool, arguments_json);
    } else {
        console_log_.record_typed(typed);
    }
    post_console();
    ToolReply reply{};
    {
        // Commands from every connection (and standard input) run one at a
        // time, in the order they arrive (the owner's UCI model: one
        // chained sequence, whichever connection each line comes on).
        const stxlib::ScopedLock serial(drive_mutex_);
        reply = drive_call(tool, std::move(arguments_json), stop);
    }
    console_log_.record_reply(reply);
    post_console();
    return reply;
}

void AutomationRun::post_console() {
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        return;
    }
    try {
        static_cast<void>(dispatcher.begin_invoke(ConsoleWork{&presenter_}));
    } catch (...) {
        // The window stopped taking work: the console goes with it.
    }
}

void AutomationRun::console_note(std::string_view note) {
    console_log_.record_note(note);
    post_console();
}

ToolReply AutomationRun::drive_call(std::string_view tool, std::string arguments_json, const CallStop* stop) {
    const ToolReply gone = ToolReply::failure(ToolError::window_gone, "no window is open",
                                              "the program has no window, or is closing");
    WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        return gone;
    }
    CallStart start{};
    try {
        if (dispatcher.invoke(BeginWork{&core_, tool, &arguments_json, &start}) != DispatchInvokeResult::completed) {
            return gone;
        }
    } catch (const std::exception& failure) {
        return ToolReply::failure(ToolError::internal, failure.what());
    }
    StepOutcome outcome = std::move(start.outcome);
    while (!outcome.done()) {
        const FrameTime resume = *outcome.resume_time();
        // Sleep until the step's time, looking at the stop every slice.
        while (FrameClock::now() < resume) {
            if (stop != nullptr && (*stop).stopped()) {
                break;
            }
            const FrameInterval left = resume - FrameClock::now();
            stxlib::sleep_for(stxlib_interval(std::min<FrameInterval>(left, stop_slice)));
        }
        if (stop != nullptr && (*stop).stopped()) {
            dispatcher = home_dispatcher();
            if (dispatcher.window_alive()) {
                try {
                    static_cast<void>(dispatcher.invoke(CancelWork{&core_, start.id}));
                } catch (...) {
                    // The window closed while cancelling: the core ends the
                    // call with the run.
                }
            }
            return ToolReply::failure(ToolError::cancelled, "the client cancelled the call");
        }
        // A window gone after the call began closed during it: a model's
        // close of the program's last window ends here (round 3).
        const ToolReply closed = ToolReply::success(
            tool == "disconnect" ? "ok: disconnected; every window closed and the program is ending"
                                 : "ok: the window closed during the call; the program may be ending");
        dispatcher = home_dispatcher();
        if (!dispatcher.window_alive()) {
            return closed;
        }
        try {
            if (dispatcher.invoke(StepWork{&core_, start.id, &outcome}) != DispatchInvokeResult::completed) {
                return closed;
            }
        } catch (const std::exception& failure) {
            return ToolReply::failure(ToolError::internal, failure.what());
        }
    }
    try {
        static_cast<void>(dispatcher.invoke(SyncWork{this}));
    } catch (...) {
        // The tool list is bound again with the next call.
    }
    ToolReply reply = *outcome.reply();
    return reply;
}

void AutomationRun::post_client(const ClientIdentity& client) {
    {
        // Kept before the dispatcher is looked up: a window that joins
        // between the two takes the client as it joins (window_ready).
        const stxlib::ScopedLock lock(mutex_);
        client_seen_ = true;
        client_ = client;
    }
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        return;
    }
    static_cast<void>(dispatcher.begin_invoke(ClientWork{this, client}));
}

void AutomationRun::post_close_all() {
    {
        // Before the dispatcher is looked up: a window that joins between the
        // two sees the flag and closes itself (window_ready).
        const stxlib::ScopedLock lock(mutex_);
        closing_ = true;
    }
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        return;
    }
    static_cast<void>(dispatcher.begin_invoke(CloseAllWork{this}));
}

void AutomationRun::post_stdio_ended() {
    const WindowDispatcher dispatcher = home_dispatcher();
    // No window yet: no session has begun, so none ends.
    if (!dispatcher.window_alive()) {
        return;
    }
    static_cast<void>(dispatcher.begin_invoke(StdioEndedWork{this}));
}

void AutomationRun::stdio_ended() noexcept {
    // A hard disconnect for the stdio client alone (owner, MCP 1.0.6): its
    // session ends and control returns to the user; the program stays up
    // for the command folder and the socket. A connection on either that
    // is live keeps its session: only the stdio client's work is dropped.
    // A client attaching counts as live from its accept (AttachSessionGate).
    if (session_gate_.stdio_end_outcome() == StdioEndOutcome::drop_model_work) {
        core_.drop_model_work();
        return;
    }
    core_.end_session();
}

void AutomationRun::close_all() noexcept {
    // The transport ended with no disconnect call (the client crashed or was
    // killed): a hard disconnect with the program's default, so its save
    // question goes to the user (owner, round 3).
    core_.hard_disconnect();
}

void AutomationRun::serve_when_ready() {
    if (launch_.print_mcp_help) {
        // --mcp-help (from answer_help, before any native host): the
        // windows have joined and the program's tools and note are
        // registered; the help is printed and the program ends.
        std::vector<ToolSpec> specs{};
        core_.fill_tool_specs(specs);
        HelpContext context{};
        context.note = detail::app_note_copy();
        context.access = access_line();
        std::string text = help_text(launch_.help_topic, specs, context);
        if (launch_.help_panel) {
            text += "\n\nThis program isn't shared with a model right now; ask the user to restart it with "
                    "--mcp-shared (they keep control) or --mcp-fcfs.";
        }
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fprintf(stdout, "%s\n", text.c_str()));
        static_cast<void>(std::fflush(stdout));
        std::_Exit(0);
    }
    if (!transport_ || (*transport_).serving()) {
        return;
    }
    std::vector<ToolSpec> specs{};
    core_.fill_tool_specs(specs);
    tool_generation_ = core_.tool_generation();
    const std::string note = detail::app_note_copy();
    HelpContext context{};
    context.note = note;
    context.access = access_line();
    const std::string instructions = session_instructions(base_instructions, context);
    std::vector<StaticSkill> skills{};
    {
        const stxlib::ScopedLock lock(mutex_);
        skill_generation_ = skill_inputs_generation(tool_generation_);
    }
    FillSkillsWork{&specs, &note, &skills}();
    std::string error{};
    if (!(*transport_).serve(automation_identity(), instructions, note, specs, skills, error)) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: MCP is not available: %s\n", error.c_str()));
    }
}

void AutomationRun::answer_help(const std::vector<HelpWindow>& windows) {
    for (const HelpWindow& entry : windows) {
        if (entry.model == nullptr) {
            continue;
        }
        static_cast<void>(core_.attach_window(*entry.model, entry.stable_id));
    }
    serve_when_ready();
    // serve_when_ready ends the process for --mcp-help; this is not reached.
    std::_Exit(0);
}

bool AutomationRun::serving_started() const noexcept {
    // --mcp-help serves nothing: the entry answers it before any native host
    // starts (answer_help), once the windows' ready callbacks have run.
    const bool started = launch_.print_mcp_help || !transport_ || (*transport_).serving();
    return started;
}

void AutomationRun::sync_tools() {
    const bool stdio = transport_ && (*transport_).serving();
    if (attach_ && published_generation_ != core_.tool_generation()) {
        published_generation_ = core_.tool_generation();
        std::vector<ToolSpec> counted{};
        core_.fill_tool_specs(counted);
        (*attach_).publish(counted.size(), detail::app_note_copy());
        if (door_) {
            HelpContext context{};
            context.note = detail::app_note_copy();
            context.access = access_line();
            context.console = true;
            (*door_).write_help(help_tree_text(counted, context));
        }
    }
    const stxlib::ScopedLock lock(mutex_);
    const bool attached = !attached_transports_.empty();
    if (!stdio && !attached) {
        return;
    }
    // Decided here, at the settle that records a change: the tools when
    // their generation moved, the skills when anything they derive from
    // did (a tool, a section, a command, a mark, the note, a help topic, a
    // registered skill). Made again whole and swapped whole; the same
    // inputs make the same bytes, so an unchanged skill is never rebound.
    const std::uint64_t generation = core_.tool_generation();
    const std::uint64_t skill_generation = skill_inputs_generation(generation);
    const bool tools_moved = generation != tool_generation_;
    const bool skills_moved = skill_generation != skill_generation_;
    if (!tools_moved && !skills_moved) {
        return;
    }
    tool_generation_ = generation;
    skill_generation_ = skill_generation;
    std::vector<ToolSpec> specs{};
    core_.fill_tool_specs(specs);
    std::vector<StaticSkill> skills{};
    if (skills_moved) {
        const std::string note = detail::app_note_copy();
        FillSkillsWork{&specs, &note, &skills}();
    }
    if (stdio) {
        if (tools_moved) {
            (*transport_).bind_tools(specs);
        }
        if (skills_moved) {
            (*transport_).bind_skills(skills);
        }
    }
    for (McpTransport* const attached_transport : attached_transports_) {
        if (tools_moved) {
            (*attached_transport).bind_tools(specs);
        }
        if (skills_moved) {
            (*attached_transport).bind_skills(skills);
        }
    }
}

// ---- attach (MCP 1.0.5) ---------------------------------------------------------

namespace {

// The client as it named itself: self-reported, never verified.
ClientIdentity attach_identity(const AttachClient& client) {
    ClientIdentity identity{};
    identity.client_name = client.console ? std::string("console") : client.name;
    identity.client_version = client.version;
    return identity;
}

// The executable's path; empty when the host cannot say or the name is
// not Unicode text.
std::string executable_path() {
    const stxlib::OperationResult<stxlib::Path> found = stxlib::current_executable();
    if (found.failed()) {
        return std::string{};
    }
    const stxlib::PathText text = (*found.value()).text();
    if (!text.is_unicode()) {
        return std::string{};
    }
    const stxlib::TextView view = text.unicode();
    std::string path(view.data(), static_cast<std::size_t>(view.count()));
    return path;
}

} // namespace

std::string AutomationRun::launch_mode() const {
    if (launch_.fcfs) {
        return "--mcp-fcfs: first come, first served: your first act takes control at once (no countdown) and you "
               "keep it until you release it; the user gets it back only by asking";
    }
    if (launch_.shared) {
        return "--mcp-shared: the user keeps control until your first act, which shows them a 10 s countdown "
               "that allows; idle 30 s returns it";
    }
    // Not reached: an unflagged launch has no doors and prints nothing.
    return "no MCP flag: not shared with a model";
}

std::string AutomationRun::access_line() const {
    std::string line(access_summary);
    if (launch_.print_mcp_help) {
        // --mcp-help and the --mcp panel: documentation, so the rule in
        // general, not this launch's state.
        line += " A program is reached this way only when launched with --mcp-shared (the first act shows the user "
                "a 10-second countdown that allows when it ends) or --mcp-fcfs (the first act takes control at once).";
        return line;
    }
    if (launch_.fcfs) {
        line += " Launched with --mcp-fcfs: the first act takes control at once, with no countdown; the user gets "
                "it back only by asking.";
    } else {
        line += " Launched with --mcp-shared: the first act shows the user a 10-second countdown that allows when "
                "it ends; 30 s without a call returns control.";
    }
    return line;
}

AttachProgram AutomationRun::attach_program() {
    AttachProgram program{};
    program.identity = automation_identity();
    program.name = std::string(program_identity().product);
    if (program.name.empty()) {
        program.name = program.identity;
    }
    program.executable = executable_path();
    return program;
}

namespace {

// Releases a connection begin_attached counted when the attach returns
// without serving (a refusal, or an exception through it). Dismissed once
// the attach completed. Owner: begin_attached's frame.
class AttachRefusal final {
public:
    explicit AttachRefusal(AutomationRun& run) noexcept : run_(run) {}
    AttachRefusal(const AttachRefusal&) = delete;
    AttachRefusal& operator=(const AttachRefusal&) = delete;
    AttachRefusal(AttachRefusal&&) = delete;
    AttachRefusal& operator=(AttachRefusal&&) = delete;
    ~AttachRefusal() {
        if (!dismissed_) {
            run_.attach_refused();
        }
    }
    void dismiss() noexcept { dismissed_ = true; }

private:
    AutomationRun& run_;
    bool dismissed_{};
};

} // namespace

bool AutomationRun::begin_attached(const AttachClient& client, const CallStop* stop, std::string& refusal) {
    // Live from here, before its session begins: a stdio end the UI thread
    // runs while it attaches drops the stdio client's work and leaves the
    // session to it (AttachSessionGate). A refusal below releases it.
    session_gate_.attaching();
    AttachRefusal release(*this);
    // A client that connects as soon as the socket appears waits for the
    // first window, as standard input's does (serving starts after the
    // first window's ready callback); the server's stop ends the wait.
    if (!wait_for_window(stop)) {
        refusal = "the program is closing";
        return false;
    }
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        refusal = "the program has no window";
        return false;
    }
    try {
        if (dispatcher.invoke(BeginAttachWork{this, attach_identity(client)}) != DispatchInvokeResult::completed) {
            refusal = "the program's windows are closing";
            return false;
        }
    } catch (const std::exception& failure) {
        refusal = std::string("the program could not take the connection: ") + failure.what();
        return false;
    }
    release.dismiss();
    return true;
}

void AutomationRun::attach_refused() noexcept {
    // The last live client was refused after standard input ended: the
    // stdio end's rule, deferred while it attached, ends the session now.
    if (!session_gate_.refused()) {
        return;
    }
    // post_stdio_ended posts to a live window and returns when there is
    // none; what it throws (an allocation) is a defect, stopped at the gate.
    gui_forms::detail::call_failing_fast("automation.attach_refused", &AutomationRun::post_stdio_ended, *this);
}

bool AutomationRun::serve_attached(McpTransport& transport, std::string& error) {
    std::vector<ToolSpec> specs{};
    std::uint64_t generation = 0U;
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        error = "the program has no window";
        return false;
    }
    if (dispatcher.invoke(FillSpecsWork{this, &specs, &generation}) != DispatchInvokeResult::completed) {
        error = "the program's windows are closing";
        return false;
    }
    HelpContext context{};
    context.note = detail::app_note_copy();
    context.access = access_line();
    const std::string instructions = session_instructions(base_instructions, context);
    std::vector<StaticSkill> skills{};
    if (dispatcher.invoke(FillSkillsWork{&specs, &context.note, &skills}) != DispatchInvokeResult::completed) {
        error = "the program's windows are closing";
        return false;
    }
    if (!transport.serve(automation_identity(), instructions, context.note, specs, skills, error)) {
        return false;
    }
    const stxlib::ScopedLock lock(mutex_);
    attached_transports_.push_back(&transport);
    return true;
}

void AutomationRun::end_attached(const McpTransport* transport) noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        const std::vector<McpTransport*>::iterator found =
            std::find(attached_transports_.begin(), attached_transports_.end(), transport);
        if (found != attached_transports_.end()) {
            attached_transports_.erase(found);
        }
    }
    if (!session_gate_.ended()) {
        return;
    }
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        return;
    }
    try {
        // Posted, never waited on: the connection's thread may be leaving
        // while the UI thread stops the server.
        static_cast<void>(dispatcher.begin_invoke(IdleAttachWork{this}));
    } catch (...) {
        // The window closed meanwhile: nothing is left to answer for.
    }
}

std::vector<ToolSpec> AutomationRun::current_specs(std::string& error) {
    std::vector<ToolSpec> specs{};
    std::uint64_t generation = 0U;
    const WindowDispatcher dispatcher = home_dispatcher();
    if (!dispatcher.window_alive()) {
        error = "the program has no window";
        return specs;
    }
    try {
        if (dispatcher.invoke(FillSpecsWork{this, &specs, &generation}) != DispatchInvokeResult::completed) {
            error = "the program's windows are closing";
        }
    } catch (const std::exception& failure) {
        error = std::string("the tools could not be read: ") + failure.what();
    }
    return specs;
}

namespace {

// A tool's reply as a console shows it: the text MCP's result carries, a
// line for each image (images come through MCP), and a failure's code,
// message, hint and detail.
std::string console_reply(const ToolReply& reply) {
    if (const ToolSuccess* const success = reply.success_value()) {
        std::string text = (*success).text;
        for (const ToolImage& image : (*success).images) {
            if (!text.empty()) {
                text += '\n';
            }
            text += "[image: " + image.mime_type + ", " + std::to_string(image.bytes.size()) +
                    " bytes; capture path=<file.png> saves it to a file, points=[[x,y],...] reads pixels, and "
                    "MCP carries the image]";
        }
        return text;
    }
    const ToolFailure& failure = *reply.failure_value();
    std::string text = "error: " + std::string(tool_error_name(failure.error)) + ": " + failure.message;
    if (!failure.hint.empty()) {
        text += "\nhint: " + failure.hint;
    }
    if (!failure.detail_json.empty()) {
        text += "\n" + failure.detail_json;
    }
    if (!failure.text.empty()) {
        text += "\n" + failure.text;
    }
    return text;
}

// The executable's file name without a directory or ".exe": the program's
// short name in the command folder's line.
std::string program_short_name(const std::string& executable) {
    std::string name = executable.substr(executable.find_last_of("/\\") == std::string::npos
                                             ? 0U
                                             : executable.find_last_of("/\\") + 1U);
    if (name.size() > 4U && name.compare(name.size() - 4U, 4U, ".exe") == 0) {
        name.resize(name.size() - 4U);
    }
    return name;
}

} // namespace

std::string AutomationRun::console_chain(std::string_view line, const CallStop* stop, const std::string& label,
                                         bool& quit, std::size_t& failed_at) {
    quit = false;
    failed_at = 0U;
    const std::vector<ChainPart> parts = split_console_chain(line);
    if (parts.size() == 1U) {
        bool failed = false;
        std::string answer = console_line(line, stop, label, quit, failed);
        if (failed) {
            failed_at = 1U;
        }
        return answer;
    }
    std::string answer{};
    bool run_next = true;
    for (std::size_t index = 0U; index < parts.size(); ++index) {
        const std::string position = "[" + std::to_string(index + 1U) + "] ";
        if (!run_next) {
            answer += position + "not run: an earlier command failed\n";
            continue;
        }
        bool failed = false;
        bool part_quit = false;
        std::string part = console_line(parts[index].command, stop, label, part_quit, failed);
        if (failed && failed_at == 0U) {
            failed_at = index + 1U;
        }
        answer += position + part;
        if (answer.empty() || answer.back() != '\n') {
            answer += '\n';
        }
        if (part_quit) {
            quit = true;
            break;
        }
        if (failed && parts[index].join == ChainJoin::on_success) {
            run_next = false;
        }
    }
    if (!answer.empty() && answer.back() == '\n') {
        answer.pop_back();
    }
    return answer;
}

std::string AutomationRun::console_line(std::string_view line, const CallStop* stop, const std::string& label,
                                        bool& quit, bool& failed) {
    quit = false;
    failed = false;
    ConsoleCommand command = parse_console_command(line);
    if (command.verb == ConsoleVerb::unknown && command.error.rfind("unknown command", 0U) == 0U) {
        // A tool's name or dotted path as the verb: `plan_paint.draw
        // shape=line ...` is `call plan_paint_draw shape=line ...`.
        std::string_view text = line;
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
            text.remove_prefix(1U);
        }
        const std::size_t end = text.find_first_of(" \t");
        const std::string_view word = text.substr(0U, end);
        std::string error{};
        const std::vector<ToolSpec> specs = current_specs(error);
        const std::string tool = tool_for_path(word, specs);
        if (!tool.empty()) {
            const std::string rest = end == std::string_view::npos ? std::string{} : std::string(text.substr(end));
            command = parse_console_command("call " + tool + rest);
        } else {
            // What is accepted, from the console's table and the tools the
            // program serves now, never a list kept by hand.
            command.error += "; and a tool's name or dotted path as the command: " + tool_command_summary(specs);
        }
    }
    std::string answer{};
    switch (command.verb) {
    case ConsoleVerb::none:
        // An empty or blank line (or chained part) is answered, through
        // every door: nobody waits on a reply that never comes.
        answer = "error: empty command";
        failed = true;
        break;
    case ConsoleVerb::help:
        answer = console_help(command.topic);
        break;
    case ConsoleVerb::tools:
        answer = console_help("tools");
        break;
    case ConsoleVerb::call:
        // Another source may have labelled the record since.
        console_log_.set_session(label);
        answer = console_reply(drive(command.tool, command.arguments_json, stop, line));
        failed = answer.rfind("error:", 0U) == 0U;
        break;
    case ConsoleVerb::transcript:
        answer = console_log_.transcript_text();
        break;
    case ConsoleVerb::resume:
        answer = "nothing to resume: there are no sessions; every line acts on the program as the last one did";
        break;
    case ConsoleVerb::quit:
        quit = true;
        break;
    case ConsoleVerb::unknown:
        answer = "error: " + command.error;
        failed = true;
        break;
    default: // A verb outside ConsoleVerb is answered as an unknown one.
        answer = "error: " + command.error;
        failed = true;
        break;
    }
    return answer;
}

std::string AutomationRun::door_id() const {
    if (!door_) {
        return std::string{};
    }
    return (*door_).id();
}

bool AutomationRun::start_attach_loop() {
    stxlib::OperationResult<stxlib::io::LoopThread> started =
        stxlib::io::LoopThread::start(attach_loop_limits(), stxlib::io::UiWake{});
    if (started.failed()) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fputs("GUI.Forms: attach is not available: its I/O loop did not start\n", stderr));
        door_failures_.push_back("the socket and the command folder: their I/O loop did not start");
        return false;
    }
    attach_loop_ = std::make_unique<stxlib::io::LoopThread>(std::move(*started.value()));
    return true;
}

void AutomationRun::open_door() {
    std::string error{};
    door_ = CommandDoor::open((*attach_loop_).loop(), error);
    if (!door_) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: the command folder is not available: %s\n", error.c_str()));
        door_failures_.push_back("the command folder: " + error);
        return;
    }
    door_server_ = DoorServer::start(*this, *door_, error);
    if (!door_server_) {
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: the command folder is not available: %s\n", error.c_str()));
        door_failures_.push_back("the command folder: " + error);
        door_.reset();
        return;
    }
    presenter_.set_control_hook(&AutomationRun::door_control_changed, this);
}

void AutomationRun::announce_door() {
    if (door_announced_ || (!door_ && door_failures_.empty())) {
        return;
    }
    door_announced_ = true;
    // What a model with only a shell needs from the start-up text alone
    // (owner, MCP round 5): what this is, the mode and what it means for
    // control, a door that could not be made (the others carry on, owner,
    // MCP 1.0.6), the exact command with chaining, help, and how to end. On
    // standard output too unless MCP owns it (standard error only then).
    std::string name = program_short_name(attach_program().executable);
    if (name.empty()) {
        name = automation_identity();
    }
    std::vector<ToolSpec> specs{};
    core_.fill_tool_specs(specs);
    std::string example = help_example_path(specs);
    if (example.empty()) {
        example = "<group>.<tool>";
    }
    std::string text = "GUI.Forms: " + name + " is a GUI.Forms program a model drives with MCP or plain commands; ";
    text += door_ ? "its command folder is /tmp/" + (*door_).id() + "\n" : std::string("it has no command folder\n");
    text += "GUI.Forms:   mode: " + launch_mode() + "\n";
    for (const std::string& failure : door_failures_) {
        text += "GUI.Forms:   not available: " + failure + "; the other doors carry on\n";
    }
    if (door_) {
        text += "GUI.Forms:   send: " + (*door_).send_line("<command>") + "\n";
        text += "GUI.Forms:   chain: '<cmd1> && <cmd2> ; <cmd3>' (&& stops at an error, ; goes on); one reply, "
                "ending \". ok\" or \". error at N\"\n";
    }
    text += "GUI.Forms:   help: send help, then help " + example + " (or run " + name +
            " --mcp-help [path]); release_control hands control back, disconnect mode=soft|hard ends it\n";
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fputs(text.c_str(), stderr));
    if (!transport_) {
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fputs(text.c_str(), stdout));
        static_cast<void>(std::fflush(stdout));
    }
}

void AutomationRun::write_door_info(ControlState state) {
    if (!door_) {
        return;
    }
    const AttachProgram program = attach_program();
    std::string text = "name: " + program.name + "\nidentity: " + program.identity +
                       "\nexecutable: " + program.executable + "\ncontrol: " + control_state_name(state) + "\n";
    if (attach_) {
        text += "socket: " + (*attach_).address() + "\n";
    }
    text += "send: " + (*door_).send_line("<command>") + "\n";
    text += "access: " + access_line() + "\n";
    (*door_).write_info(text);
}

void AutomationRun::door_control_changed(void* context, ControlState state) {
    try {
        (*static_cast<AutomationRun*>(context)).write_door_info(state);
    } catch (...) {
        // The info file keeps its last state.
    }
}

std::string AutomationRun::console_help(std::string_view topic) {
    std::string error{};
    const std::vector<ToolSpec> specs = current_specs(error);
    if (!error.empty()) {
        return error;
    }
    HelpContext context{};
    context.note = detail::app_note_copy();
    context.access = access_line();
    context.console = true;
    return help_text(topic, specs, context);
}

bool attach_wanted(const AutomationLaunch& launch) {
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    if (!launch.script_path.empty() || launch.print_mcp_help) {
        return false;
    }
    // No flag, no MCP (owner, MCP 1.0.6: no unintended consequences): an
    // unflagged launch makes no folder, no socket and no discovery entry.
    if (!launch.shared && !launch.fcfs && !launch.appearance_review) {
        return false;
    }
    const bool wanted = gui_forms::detail::start_value(gui_forms::detail::StartVariable::mcp_attach) != "0";
    return wanted;
#else
    static_cast<void>(launch);
    return false;
#endif
}

// ---- the scope ---------------------------------------------------------------------

namespace {

// The AutomationRunScope objects open now (AutomationRunScope).
constinit std::atomic<std::int32_t> open_scopes{0};

// The CI smokes' allocator check (tools/check_allocator_startup.py,
// tools/check_mcp_launch.py --require-library-allocator): with
// GUI_FORMS_DIAGNOSTICS=allocator, the run says on standard error, once,
// before its window opens, whether the program's operator new is STXlib's
// allocator (gui_forms_use_library_allocator,
// gui_forms::detail::program_allocator): "GUI.Forms: allocator: library"
// or "GUI.Forms: allocator: program". It only reports: the check judges
// the line, and no switch in the environment ever ends a program.
void report_allocator_if_asked() noexcept {
#if defined(GUI_FORMS_MCP_BUILT) && !defined(GUI_FORMS_HIGH_INTEGRITY)
    if (!gui_forms::detail::diagnostic_on(gui_forms::detail::Diagnostic::allocator)) {
        return;
    }
    const bool library = gui_forms::detail::program_allocator() == gui_forms::detail::ProgramAllocator::replaced;
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fputs(library ? "GUI.Forms: allocator: library\n"
                                         : "GUI.Forms: allocator: program (operator new is not STXlib's allocator; "
                                           "gui_forms_use_library_allocator)\n",
                                 stderr));
    static_cast<void>(std::fflush(stderr));
#endif
}

// --help: the GUI.Forms options every program takes and how to talk to the
// program over MCP (docs/user/talk-to-a-program.md), on standard output,
// status 0. A tester with nothing but the program finds the socket here.
[[noreturn]] void print_help_and_exit() {
    const std::string identity = automation_identity();
    // Nowhere to report a failed write to standard output; its reader sees the line missing.
    static_cast<void>(std::fprintf(stdout,
                                   "%s: a GUI.Forms program. It speaks MCP (the Model Context Protocol).\n"
                                   "\n"
                                   "Talk to it while it runs: it listens on a local socket only your user can reach\n"
                                   "and prints \"GUI.Forms: MCP socket: <path>\" on standard error when it starts.\n"
                                   "Your own account is the only permission: nothing asks per connection or command,\n"
                                   "and each line acts on the program as the last one did, on this connection or\n"
                                   "another. The socket speaks MCP itself (newline-delimited JSON-RPC); a first line\n"
                                   "that is not JSON opens a plain-text console (help [path], call <tool> ...,\n"
                                   "transcript, quit), one command a line.\n"
                                   "With no client at all: each program also makes /tmp/<id> (8 hex digits; on\n"
                                   "Windows the pipes \\\\.\\pipe\\<id>\\in and out) and prints the exact command:\n"
                                   "  echo '<command>' > /tmp/<id>/in; cat /tmp/<id>/out\n"
                                   "--mcp-socket names each running instance's <id>, and /tmp/<id>/info says whose.\n"
                                   "Each running program has <pid>.sock and <pid>.info in its run directory:\n"
                                   "  macOS    ~/Library/Caches/gui-forms/run\n"
                                   "  Linux    $XDG_RUNTIME_DIR/gui-forms, else /tmp/gui-forms-<uid>\n"
                                   "  Windows  %%LOCALAPPDATA%%\\gui-forms\\run\n"
                                   "\n"
                                   "Options:\n"
                                   "  --mcp-shared    permission-led: the user keeps control until a model's first\n"
                                   "                  act, which shows a 10 s countdown that allows when it ends\n"
                                   "  --mcp-fcfs      first come, first served: the first model to act takes\n"
                                   "                  control at once; the user gets it back only by asking\n"
                                   "                  (a click on the program offers take-back)\n"
                                   "                  Both serve MCP on standard input and output (a client's\n"
                                   "                  .mcp.json command), the command folder and the socket; a\n"
                                   "                  door that fails is reported and the others carry on, and\n"
                                   "                  the end of standard input ends only that session: the\n"
                                   "                  program stays up\n"
                                   "  --mcp-files <folder>\n"
                                   "                  a folder a model's paths in the program's file dialogs may\n"
                                   "                  lie in, besides each dialog's own folder; absolute, and may\n"
                                   "                  repeat (a path elsewhere is declined)\n"
                                   "  --mcp           print the MCP help (modes, doors, commands) and exit\n"
                                   "  --mcp-socket    print the socket and the command folder of each running\n"
                                   "                  instance and exit\n"
                                   "  --mcp-help [path]\n"
                                   "                  print the help tree (the top, a group, one tool by dotted path,\n"
                                   "                  a topic) and exit, connecting to nothing\n"
                                   "  --mcp-diagnostics\n"
                                   "                  serve inspect's diagnostics (versions, frame, parts) in a\n"
                                   "                  release build; a debug build always serves them\n"
                                   "  --help          print this and exit\n"
                                   "  --              end GUI.Forms' options: every argument after it is the\n"
                                   "                  program's (prog -- --help gives it a file named --help)\n"
                                   "GUI_FORMS_MCP_ATTACH=0 turns the socket off; GUI_FORMS_DIAGNOSTICS=mcp is\n"
                                   "--mcp-diagnostics.\n"
                                   "\n"
                                   "More: https://gui-forms.readthedocs.io/user/talk-to-a-program.html\n",
                                   identity.c_str()));
    // Nowhere to report a failed write to standard output; its reader sees the line missing.
    static_cast<void>(std::fflush(stdout));
    std::_Exit(0);
}

// --mcp-socket: the socket of each running instance of this program (by its
// identity), one path a line on standard output, status 0; when none runs,
// the path a launch would listen at, with "<pid>" for its process ID, and
// status 1.
[[noreturn]] void print_socket_and_exit() {
    const std::string identity = automation_identity();
    bool found = false;
    for (const AttachListing& listing : list_attach_endpoints()) {
        if (listing.identity != identity) {
            continue;
        }
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fprintf(stdout, "%s\n", listing.address.c_str()));
        // Who may connect and how control works, before connecting; on
        // standard error, so standard output stays one path a line.
        const std::string access = listing.access.empty() ? std::string(access_summary) : listing.access;
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: %s: %s\n", listing.address.c_str(), access.c_str()));
        if (!listing.door.empty()) {
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: %s (pid %" PRId64 "): command folder %s, %s\n",
                                           listing.name.c_str(),
                                           static_cast<std::int64_t>(listing.process), listing.door.c_str(),
                                           door_folder_path(listing.door).c_str()));
        }
        found = true;
    }
    if (!found) {
        std::string error{};
        std::string path = attach_socket_path(0, error);
        if (path.empty()) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: --mcp-socket: %s\n", error.c_str()));
        } else {
            // <run>/0.sock on POSIX; \\.\pipe\gui-forms-<SID>-0 on Windows.
            const std::size_t name = path.rfind("0.sock");
            if (name != std::string::npos) {
                path.replace(name, 1U, "<pid>");
            } else if (!path.empty() && path.back() == '0') {
                path.replace(path.size() - 1U, 1U, "<pid>");
            }
            // Nowhere to report a failed write to standard output; its reader sees the line missing.
            static_cast<void>(std::fprintf(stdout, "%s\n", path.c_str()));
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: no %s is running; a launch listens at this path, <pid> its process ID\n",
                                           identity.c_str()));
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: %s\n", std::string(access_summary).c_str()));
        }
    }
    // Nowhere to report a failed write to standard output; its reader sees the line missing.
    static_cast<void>(std::fflush(stdout));
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fflush(stderr));
    std::_Exit(found ? 0 : 1);
}

} // namespace

AutomationRunScope::AutomationRunScope() {
    // Scopes open and close on the UI thread, outermost last.
    if (open_scopes.fetch_add(1) != 0) {
        return;
    }
    outermost_ = true;
    report_allocator_if_asked();
    const AutomationLaunch launch = read_automation_launch();
    if (launch.print_help) {
        print_help_and_exit();
    }
    if (launch.print_socket) {
        print_socket_and_exit();
    }
    // No flag, no MCP (owner, MCP 1.0.6): the automation stays dormant,
    // with no thread, no listener and no folder.
    if (!launch.requested()) {
        return;
    }
    try {
        run_ = std::make_unique<AutomationRun>(launch);
        (*run_).start();
    } catch (const std::exception& failure) {
        run_.reset();
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: the automation did not start: %s\n", failure.what()));
    }
}

AutomationRunScope::~AutomationRunScope() {
    run_.reset();
    open_scopes.fetch_sub(1);
}

bool AutomationRunScope::outermost() const noexcept {
    return outermost_;
}

bool AutomationRunScope::help_requested() const noexcept {
    const bool requested = run_ && (*run_).help_only();
    return requested;
}

void AutomationRunScope::answer_help_before_host(const std::vector<HelpWindow>& windows) {
    if (!run_ || !(*run_).help_only()) {
        return;
    }
    (*run_).answer_help(windows);
}

} // namespace gui_forms::automation

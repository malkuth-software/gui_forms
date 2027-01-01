// The attach server of the automation run (automation_run_internal.hpp;
// the owner's attach design, revision 3, reworked to the owner's UCI model
// in MCP round 5: "one connection per command is not how UCI works", and
// "its just a chained sequence"). The attach endpoint listens on the attach
// loop (stxlib::io, the run's LoopThread); every connection is a stream of
// that loop, and its events come here (the router, on the loop's thread):
// 1. the endpoint hands over a connection from the same user (another
//    user's never gets this far: attach_endpoint.hpp). That is the only
//    permission: nothing asks per connection or per command;
// 2. its first line says what it is: a JSON object is MCP
//    (newline-delimited JSON-RPC, MCP's stdio framing), and the line is
//    pushed back (Take::would_block) so MCP's server reads it; anything
//    else is the plain-text console, and the line its first command;
// 3. MCP or the console runs until the connection ends. MCP's server runs
//    on the loop (its events are forwarded to it) with its own handler
//    tasks; the console has a thread of its own that takes its lines from
//    a bounded inbox (LineInbox: a client that outruns it meets
//    backpressure) and sends its answers through the loop's lanes, waiting
//    for room when the client does not read. The thread that begins a
//    connection (begin_attached waits for the UI) is that connection's. There are no
//    sessions and no tokens: control, the console record and any pending
//    state are the program's, so a line acts on the program as the last one
//    did, on this connection or another, and one command per connection
//    costs nothing. The run serialises the calls (AutomationRun::drive), so
//    the lines of every connection form one chained sequence.
// When the last connection closes, a question scope a call left open
// closes (the program's own questions are the user's again); control stays
// as it is, returning on release_control, 30 s without a call (the shared
// model) or the user taking it back.
// The console record (ConsoleLog) is the one transcript: the overlay shows
// it, a console's `transcript` answers it, and each connection's lines
// carry its label (the client's name, else the connecting process's ID).
// Captures are the engine's own, as for every MCP client.
//
// Stopping is stop then join (the wait rule): the listener closes, every
// connection's stream is closed, its inbox interrupted and its MCP server
// stopped, then the connections' threads are joined, each wait ended by
// that stop; then the server waits for each stream's ended event, which
// the loop delivers for the close. No timer and no fail-fast.

#include "../../core/collections/vector.hpp"
#include "automation_run_internal.hpp"
#include "../../controls/automation/help/automation_help.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/clocks.hpp>
#include <stxlib/io.hpp>
#include <stxlib/threads.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::automation {

namespace io = stxlib::io;

namespace {

// The JSON-RPC error code of a connection that cannot be served.
constexpr std::int32_t refused_code = -32001;
constexpr std::string_view console_prompt = "gui-forms> ";
// The longest client name a label shows.
constexpr std::size_t label_name_bytes = 24U;
// The console lines a connection holds before its client meets
// backpressure.
constexpr std::size_t console_inbox_lines = 16U;

// A call stops waiting when the server stops.
class FlagStop final : public CallStop {
public:
    explicit FlagStop(const std::atomic<bool>& flag) noexcept : flag_(flag) {}
    [[nodiscard]] bool stopped() const noexcept override { return flag_.load(); }

private:
    const std::atomic<bool>& flag_;
};

// A connection's label in the console record: the client's name, else
// "console" or "client" with the connecting process's ID.
std::string connection_label(const AttachClient& client, std::int64_t process) {
    if (!client.console && !client.name.empty()) {
        return console_clip(client.name, label_name_bytes);
    }
    std::string label = client.console ? std::string("console") : std::string("client");
    if (process > 0) {
        label += " pid " + std::to_string(process);
    }
    return label;
}

bool same(io::StreamId left, io::StreamId right) noexcept {
    return left.slot == right.slot && left.generation == right.generation;
}

// What the router does with a connection's events.
enum class Phase : std::uint8_t {
    // Waiting for the first line.
    opening,
    // MCP: the first line is held back while the connection's thread
    // begins the session and starts the server.
    starting,
    // MCP's server has the stream: every event is forwarded to it.
    mcp,
    // The console: lines go to the inbox.
    console,
    // Ending: lines are dropped.
    closing,
};

} // namespace

// One accepted connection: its stream, the router's state and the thread
// that serves it.
struct AttachConnection final : public LibraryAllocated {
    AttachServer::State* server{};
    io::StreamId stream{};
    std::int64_t peer_process{};
    // The router's lock for this connection: held while an event is
    // forwarded to MCP's server, so the thread never ends that server while
    // an event is in it.
    stxlib::Mutex forward{};
    // Under forward.
    Phase phase{Phase::opening};
    io::StreamEvents mcp{};
    AttachOpening opening{};
    bool receive_ended{};
    bool ended_seen{};
    // The console's lines, from the router to the thread.
    LineInbox inbox{console_inbox_lines};
    // The console's sends wait for lanes: the writable and ended events and
    // the server's stop end the wait.
    stxlib::Mutex send_mutex{};
    stxlib::ConditionVariable send_changed{};
    bool writable{};     // under send_mutex
    bool send_ended{};   // under send_mutex
    // Under the server's mutex: the transport while it serves.
    McpTransport* live{};
    std::atomic<bool> ended{false};
    std::atomic<bool> done{true};
    stxlib::Thread thread{};
};

struct AttachServer::State final {
    AutomationRun* run{};
    io::Loop* loop{};
    std::unique_ptr<AttachEndpoint> endpoint{};
    std::atomic<bool> stop{false};
    stxlib::Mutex mutex{};
    stxlib::ConditionVariable changed{};
    // Under mutex: every connection whose stream has not ended or whose
    // thread is not joined. Added and removed only on the loop's thread
    // (the destructor once the listener is closed), so an event's
    // connection stays valid while the event runs.
    std::vector<std::unique_ptr<AttachConnection>> connections{};
};

namespace {

void connection_thread_main(const stxlib::StopSignal& signal, void* argument) noexcept;

AttachConnection* find(AttachServer::State& state, io::StreamId stream) {
    const stxlib::ScopedLock lock(state.mutex);
    for (const std::unique_ptr<AttachConnection>& connection : state.connections) {
        if (same((*connection).stream, stream)) {
            return connection.get();
        }
    }
    return nullptr;
}

// Joins the threads of connections that ended (the loop's thread: each
// thread's done is its last store, so the join is prompt).
void reap(AttachServer::State& state) {
    stx::Vector<std::unique_ptr<AttachConnection>> finished{};
    {
        const stxlib::ScopedLock lock(state.mutex);
        // A stopping server's destructor owns the list from here.
        if (state.stop.load()) {
            return;
        }
        for (std::size_t index = 0U; index < state.connections.size();) {
            AttachConnection& connection = *state.connections[index];
            if (!connection.done.load() || !connection.ended.load()) {
                ++index;
                continue;
            }
            finished.append_or_throw(std::move(state.connections[index]));
            state.connections.erase(state.connections.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }
    for (const std::unique_ptr<AttachConnection>& connection : finished.view()) {
        // stxc-wait: join a thread whose done flag, its last store, is already set
        static_cast<void>((*connection).thread.join());
    }
}

// Gives the connection its thread; false (the stream is closed) when none
// starts.
bool start_thread(AttachConnection& connection) {
    AttachServer::State& state = *connection.server;
    // stop is read and the thread started under the server's mutex: the
    // destructor sets stop under it before it walks the list and joins, so a
    // thread is started (and stored) before that, or not at all (audit
    // R-031).
    const stxlib::ScopedLock lock(state.mutex);
    if (state.stop.load()) {
        connection.done.store(true);
        static_cast<void>((*state.loop).close(connection.stream, io::CloseMode::discard));
        return false;
    }
    connection.done.store(false);
    stxlib::OperationResult<stxlib::Thread> thread = stxlib::Thread::start(&connection_thread_main, &connection);
    if (thread.failed()) {
        static_cast<void>(std::fputs("GUI.Forms: attach: a connection's thread did not start\n", stderr));
        connection.done.store(true);
        static_cast<void>((*state.loop).close(connection.stream, io::CloseMode::discard));
        return false;
    }
    connection.thread = std::move(*thread.value());
    return true;
}

// ---- the router: the attach streams' events, on the loop's thread ----

void on_accepted(void* context, io::ListenerId, io::StreamId stream, stxlib::i64 peer_process) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    try {
        reap(state);
        if (state.stop.load()) {
            static_cast<void>((*state.loop).close(stream, io::CloseMode::discard));
            return;
        }
        std::unique_ptr<AttachConnection> connection = std::make_unique<AttachConnection>();
        (*connection).server = &state;
        (*connection).stream = stream;
        (*connection).peer_process = static_cast<std::int64_t>(peer_process);
        bool stopped = false;
        {
            // stop is read again under the mutex: the destructor sets it under
            // the mutex and then owns the list, so nothing is added after.
            const stxlib::ScopedLock lock(state.mutex);
            stopped = state.stop.load();
            if (!stopped) {
                state.connections.push_back(std::move(connection));
            }
        }
        if (stopped) {
            static_cast<void>((*state.loop).close(stream, io::CloseMode::discard));
        }
    } catch (const std::exception&) {
        static_cast<void>(std::fputs("GUI.Forms: attach: a connection could not be taken\n", stderr));
        static_cast<void>((*state.loop).close(stream, io::CloseMode::discard));
    }
}

void on_refused(void* context, io::ListenerId, io::PeerRefusal why) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    const char* const note =
        why == io::PeerRefusal::other_user        ? "a connection from another user was refused"
        : why == io::PeerRefusal::other_privilege ? "a connection from this user at another privilege was refused"
        : why == io::PeerRefusal::unknown_user    ? "a connection whose user could not be read was refused"
                                                  : "a connection was refused: every slot is in use";
    static_cast<void>(std::fprintf(stderr, "GUI.Forms: attach: %s\n", note));
    try {
        (*state.run).console_note(note);
    } catch (const std::exception&) {
        // Out of memory: the note is on standard error only.
    }
}

void on_listener_ended(void*, io::ListenerId, const io::StreamEnd& end) noexcept {
    if (end.reason() != io::StreamEnd::Reason::closed && end.reason() != io::StreamEnd::Reason::stopped) {
        static_cast<void>(std::fputs("GUI.Forms: attach: the endpoint stopped listening\n", stderr));
    }
}

// The first line: MCP (held back for its server) or the console.
io::Take open_connection(AttachConnection& connection, const io::Message& message) {
    io::Loop& loop = *(*connection.server).loop;
    if (message.oversized || (*connection.server).stop.load()) {
        connection.phase = Phase::closing;
        static_cast<void>(loop.close(connection.stream, io::CloseMode::discard));
        return io::Take::taken;
    }
    const std::string_view line(stxlib::byte_view<const char>(message.bytes.data()), message.bytes.count());
    connection.opening = read_attach_opening(line);
    if (connection.opening.json) {
        connection.phase = Phase::starting;
        if (!start_thread(connection)) {
            connection.phase = Phase::closing;
            return io::Take::taken;
        }
        return io::Take::would_block;
    }
    connection.phase = Phase::console;
    static_cast<void>(connection.inbox.push(loop, connection.stream, line));
    if (!start_thread(connection)) {
        connection.phase = Phase::closing;
    }
    return io::Take::taken;
}

io::Take on_message(void* context, const io::Message& message) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    AttachConnection* const found = find(state, message.grant.stream);
    if (found == nullptr) {
        return io::Take::taken;
    }
    AttachConnection& connection = *found;
    try {
        const stxlib::ScopedLock lock(connection.forward);
        switch (connection.phase) {
        case Phase::opening:
            return open_connection(connection, message);
        case Phase::starting:
            return io::Take::would_block;
        case Phase::mcp:
            return connection.mcp.message(connection.mcp.context, message);
        case Phase::console:
            if (message.oversized) {
                // Past maximum_console_line: the console ends, as a line
                // that long always ended it.
                connection.phase = Phase::closing;
                connection.inbox.end();
                return io::Take::taken;
            }
            return connection.inbox.push(*state.loop, connection.stream,
                                         std::string_view(stxlib::byte_view<const char>(message.bytes.data()),
                                                          message.bytes.count()))
                       ? io::Take::taken
                       : io::Take::would_block;
        case Phase::closing:
        default:
            return io::Take::taken;
        }
    } catch (const std::exception&) {
        // Out of memory: the connection ends.
        static_cast<void>((*state.loop).close(connection.stream, io::CloseMode::discard));
        return io::Take::taken;
    }
}

void on_writable(void* context, io::StreamId stream) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    AttachConnection* const found = find(state, stream);
    if (found == nullptr) {
        return;
    }
    AttachConnection& connection = *found;
    {
        const stxlib::ScopedLock lock(connection.forward);
        if (connection.phase == Phase::mcp && connection.mcp.writable != nullptr) {
            connection.mcp.writable(connection.mcp.context, stream);
        }
    }
    {
        const stxlib::ScopedLock lock(connection.send_mutex);
        connection.writable = true;
        connection.send_changed.notify_all();
    }
}

void on_receive_ended(void* context, io::StreamId stream) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    AttachConnection* const found = find(state, stream);
    if (found == nullptr) {
        return;
    }
    AttachConnection& connection = *found;
    const stxlib::ScopedLock lock(connection.forward);
    connection.receive_ended = true;
    switch (connection.phase) {
    case Phase::mcp:
        if (connection.mcp.receive_ended != nullptr) {
            connection.mcp.receive_ended(connection.mcp.context, stream);
        }
        break;
    case Phase::console:
        connection.inbox.end();
        break;
    case Phase::opening:
        // Ended before a first line: nothing to serve.
        connection.phase = Phase::closing;
        static_cast<void>((*state.loop).close(stream, io::CloseMode::discard));
        break;
    case Phase::starting:
    case Phase::closing:
    default:
        // starting: the connection's thread tells the server once it runs.
        break;
    }
}

void on_ended(void* context, io::StreamId stream, const io::StreamEnd& end) noexcept {
    AttachServer::State& state = *static_cast<AttachServer::State*>(context);
    AttachConnection* const found = find(state, stream);
    if (found == nullptr) {
        return;
    }
    AttachConnection& connection = *found;
    {
        const stxlib::ScopedLock lock(connection.forward);
        connection.ended_seen = true;
        if (connection.phase == Phase::mcp && connection.mcp.ended != nullptr) {
            connection.mcp.ended(connection.mcp.context, stream, end);
        }
        connection.inbox.end();
    }
    // Each notify while its mutex is held: a waiter that sees the flag
    // cannot return and free the condition variable before the notify is
    // done with it (audit R-044).
    {
        const stxlib::ScopedLock lock(connection.send_mutex);
        connection.send_ended = true;
        connection.send_changed.notify_all();
    }
    {
        const stxlib::ScopedLock lock(state.mutex);
        connection.ended.store(true);
        state.changed.notify_all();
    }
}

io::ListenerOptions listener_options(AttachServer::State& state) noexcept {
    io::ListenerOptions options{};
    options.stream = attach_stream_options();
    options.stream_events.context = &state;
    options.stream_events.message = &on_message;
    options.stream_events.writable = &on_writable;
    options.stream_events.ended = &on_ended;
    options.stream_events.receive_ended = &on_receive_ended;
    options.events.context = &state;
    options.events.accepted = &on_accepted;
    options.events.ended = &on_listener_ended;
    options.events.refused = &on_refused;
    return options;
}

// ---- a connection's thread ----

bool send_wait_over(const void* context) noexcept {
    const AttachConnection& connection = *static_cast<const AttachConnection*>(context);
    return connection.writable || connection.send_ended || (*connection.server).stop.load();
}

// Sends `text` through the loop in pieces, waiting for lanes when the
// client does not read; false once the stream is gone or the server stops.
bool send_text(AttachConnection& connection, std::string_view text) {
    io::Loop& loop = *(*connection.server).loop;
    std::size_t sent = 0U;
    while (sent < text.size()) {
        const std::size_t piece = std::min(attach_send_piece, text.size() - sent);
        {
            const stxlib::ScopedLock lock(connection.send_mutex);
            connection.writable = false;
        }
        const io::SendResult result = loop.send(
            connection.stream,
            stxlib::View<stxlib::Byte>(stxlib::byte_view<const stxlib::Byte>(text.data() + sent), piece));
        if (result == io::SendResult::accepted) {
            sent += piece;
            continue;
        }
        if (result != io::SendResult::would_block) {
            return false;
        }
        // Ended by the writable event, the stream's end or the stop.
        stxlib::ScopedLock lock(connection.send_mutex);
        connection.send_changed.wait(lock, &send_wait_over, &connection);
        if (connection.send_ended || (*connection.server).stop.load()) {
            return false;
        }
    }
    return true;
}

// Writes `text`, a line break when it lacks one, and the prompt.
bool console_answer(AttachConnection& connection, std::string text) {
    if (!text.empty() && text.back() != '\n') {
        text += '\n';
    }
    text += console_prompt;
    return send_text(connection, text);
}

void set_phase(AttachConnection& connection, Phase phase) {
    const stxlib::ScopedLock lock(connection.forward);
    connection.phase = phase;
    if (phase == Phase::closing) {
        connection.mcp = io::StreamEvents{};
    }
}

// The route McpTransport::serve calls before its server starts.
void route_mcp(void* context, const io::StreamEvents& events) noexcept {
    AttachConnection& connection = *static_cast<AttachConnection*>(context);
    const stxlib::ScopedLock lock(connection.forward);
    connection.mcp = events;
    connection.phase = Phase::mcp;
}

// Tells a server that just started what the router saw before it ran.
void catch_up(AttachConnection& connection) {
    const stxlib::ScopedLock lock(connection.forward);
    if (connection.phase != Phase::mcp) {
        return;
    }
    if (connection.ended_seen && connection.mcp.ended != nullptr) {
        connection.mcp.ended(connection.mcp.context, connection.stream, io::StreamEnd::closed());
    } else if (connection.receive_ended && connection.mcp.receive_ended != nullptr) {
        connection.mcp.receive_ended(connection.mcp.context, connection.stream);
    }
}

// Ends a connection that no server serves: its stream closes (flushing
// what was sent), and its held line is let go.
void close_unserved(AttachConnection& connection) {
    set_phase(connection, Phase::closing);
    io::Loop& loop = *(*connection.server).loop;
    static_cast<void>(loop.close(connection.stream, io::CloseMode::flush));
    loop.resume(connection.stream);
}

// Serves an MCP connection whose first line the router held back.
void serve_mcp(AttachConnection& connection) {
    AttachServer::State& state = *connection.server;
    AutomationRun& run = *state.run;
    AttachClient client{};
    AttachOpening opening{};
    {
        const stxlib::ScopedLock lock(connection.forward);
        opening = connection.opening;
    }
    client.name = opening.client_name;
    client.version = opening.client_version;
    const FlagStop stop(state.stop);
    std::string refusal{};
    if (!run.begin_attached(client, &stop, refusal)) {
        // The initialize is answered with the reason, so the client says
        // why it could not be served.
        static_cast<void>(send_text(connection, json_rpc_error_line(opening.id_json, refused_code, refusal)));
        close_unserved(connection);
        return;
    }
    run.console_log().set_session(connection_label(client, connection.peer_process));
    McpStream stream{};
    stream.loop = state.loop;
    stream.stream = connection.stream;
    stream.route_context = &connection;
    stream.route = &route_mcp;
    std::unique_ptr<McpTransport> transport = McpTransport::over(run, stream);
    if (!transport) {
        static_cast<void>(std::fputs("GUI.Forms: attach: this build has no MCP transport\n", stderr));
        close_unserved(connection);
        run.end_attached(nullptr);
        return;
    }
    std::string error{};
    if (!run.serve_attached(*transport, error)) {
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: attach: MCP did not start: %s\n", error.c_str()));
        close_unserved(connection);
        run.end_attached(nullptr);
        return;
    }
    {
        const stxlib::ScopedLock lock(state.mutex);
        connection.live = transport.get();
    }
    // A stop asked before the transport was published is honoured here.
    if (state.stop.load()) {
        (*transport).request_stop();
    }
    catch_up(connection);
    (*transport).wait();
    // The router forwards nothing more; the server can go.
    set_phase(connection, Phase::closing);
    static_cast<void>((*state.loop).close(connection.stream, io::CloseMode::flush));
    {
        const stxlib::ScopedLock lock(state.mutex);
        connection.live = nullptr;
    }
    run.end_attached(transport.get());
}

// Serves a console connection: one command a line, each answered, until
// the connection ends or quits.
void serve_console(AttachConnection& connection) {
    AttachServer::State& state = *connection.server;
    AutomationRun& run = *state.run;
    std::string line{};
    if (connection.inbox.pop(line, -1) != DoorWait::line) {
        return;
    }
    AttachClient client{};
    client.console = true;
    const FlagStop stop(state.stop);
    std::string refusal{};
    if (!run.begin_attached(client, &stop, refusal)) {
        static_cast<void>(send_text(connection, "refused: " + refusal + "\n"));
        close_unserved(connection);
        return;
    }
    const std::string label = connection_label(client, connection.peer_process);
    run.console_log().set_session(label);
    bool first = true;
    for (;;) {
        if (state.stop.load()) {
            break;
        }
        // Ended by a line, the input's end, or the server's stop
        // (interrupt).
        if (!first && connection.inbox.pop(line, -1) != DoorWait::line) {
            break;
        }
        first = false;
        bool quit = false;
        std::size_t failed_at = 0U;
        const std::string answer = run.console_chain(line, &stop, label, quit, failed_at);
        if (quit) {
            static_cast<void>(send_text(connection, "closed\n"));
            break;
        }
        if (!console_answer(connection, answer)) {
            break;
        }
    }
    run.end_attached(nullptr);
    close_unserved(connection);
}

void connection_thread_main(const stxlib::StopSignal&, void* argument) noexcept {
    AttachConnection& connection = *static_cast<AttachConnection*>(argument);
    try {
        bool mcp = false;
        {
            const stxlib::ScopedLock lock(connection.forward);
            mcp = connection.phase == Phase::starting;
        }
        if (mcp) {
            serve_mcp(connection);
        } else {
            serve_console(connection);
        }
    } catch (const std::exception& failure) {
        static_cast<void>(std::fprintf(stderr, "GUI.Forms: attach: the connection failed: %s\n", failure.what()));
        set_phase(connection, Phase::closing);
        static_cast<void>((*(*connection.server).loop).close(connection.stream, io::CloseMode::discard));
    } catch (...) {
        static_cast<void>(std::fputs("GUI.Forms: attach: the connection failed\n", stderr));
        set_phase(connection, Phase::closing);
        static_cast<void>((*(*connection.server).loop).close(connection.stream, io::CloseMode::discard));
    }
    connection.done.store(true);
}

bool all_ended(const void* context) noexcept {
    const AttachServer::State& state = *static_cast<const AttachServer::State*>(context);
    for (const std::unique_ptr<AttachConnection>& connection : state.connections) {
        if (!(*connection).ended.load()) {
            return false;
        }
    }
    return true;
}

} // namespace

AttachServer::AttachServer(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<AttachServer> AttachServer::start(AutomationRun& run, io::Loop& loop, std::string& error) {
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).run = &run;
    (*state).loop = &loop;
    AttachProgram program = AutomationRun::attach_program();
    program.access = run.access_line();
    program.door = run.door_id();
    (*state).endpoint = AttachEndpoint::listen(loop, program, listener_options(*state), error);
    if (!(*state).endpoint) {
        return nullptr;
    }
    // Where the endpoint is, for a person or an agent reading the program's
    // output (talk-to-a-program.md).
    static_cast<void>(std::fprintf(stderr, "GUI.Forms: MCP socket: %s\n", (*(*state).endpoint).address().c_str()));
    return std::unique_ptr<AttachServer>(new AttachServer(std::move(state)));
}

void AttachServer::publish(std::size_t tools, std::string_view note) {
    State& state = *state_;
    const stxlib::ScopedLock lock(state.mutex);
    (*state.endpoint).publish(tools, note);
}

std::string AttachServer::address() const {
    const std::string path = (*(*state_).endpoint).address();
    return path;
}

AttachServer::~AttachServer() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    {
        // Under the mutex, so a reap on the loop's thread either finished
        // before the list is taken below or does nothing.
        const stxlib::ScopedLock lock(state.mutex);
        state.stop.store(true);
    }
    // Stop: no new connection, and every connection's waits end.
    {
        std::unique_ptr<AttachEndpoint> endpoint{};
        {
            const stxlib::ScopedLock lock(state.mutex);
            endpoint = std::move(state.endpoint);
        }
    }
    // The destructor allocates nothing (a destructor must not throw): with
    // stop set under the mutex, reap and on_accepted leave state.connections
    // alone, so the list is walked in place instead of copied. Other threads
    // only read it (all_ended, find), and reads need no lock between them.
    {
        const stxlib::ScopedLock lock(state.mutex);
        for (const std::unique_ptr<AttachConnection>& connection : state.connections) {
            (*connection).inbox.interrupt();
            if ((*connection).live != nullptr) {
                (*(*connection).live).request_stop();
            }
        }
    }
    for (const std::unique_ptr<AttachConnection>& connection : state.connections) {
        {
            const stxlib::ScopedLock lock((*connection).send_mutex);
            (*connection).send_ended = true;
            (*connection).send_changed.notify_all();
        }
        static_cast<void>((*state.loop).close((*connection).stream, io::CloseMode::discard));
        // A held first line is let go, so the close completes.
        (*state.loop).resume((*connection).stream);
    }
    // Then join: each thread's waits were ended above. The stop reaches each
    // joined thread: stop was set under the mutex before the list was walked,
    // so every connection on it had its inbox interrupted, its MCP server
    // stopped, its send ended and its stream closed above.
    for (const std::unique_ptr<AttachConnection>& connection : state.connections) {
        // stxc-wait: join stop then join: each inbox interrupted, each send ended, each MCP server stopped, each stream closed
        static_cast<void>((*connection).thread.join());
    }
    // And each stream's ended event, which the loop delivers for the close
    // (the listener is closed, so no connection is added meanwhile).
    {
        stxlib::ScopedLock lock(state.mutex);
        state.changed.wait(lock, &all_ended, &state);
        state.connections.clear();
    }
}
// ---- the command folder's reader -----------------------------------------------------

struct DoorServer::State final {
    AutomationRun* run{};
    CommandDoor* door{};
    std::atomic<bool> stop{false};
    stxlib::Thread thread{};
    bool joinable{};
};

namespace {

// Runs one line of the folder as if it came on a connection of its own.
void serve_door_line(DoorServer::State& state, const std::string& line) {
    AutomationRun& run = *state.run;
    CommandDoor& door = *state.door;
    const DoorLine read = read_door_line(line);
    if (read.command.find_first_not_of(" \t\r") == std::string::npos) {
        // An empty or blank line gets a reply of its own, so a reader's
        // `cat out` never waits for one that never comes.
        door.reply(door_reply_frame("error: empty command", read.request, true));
        return;
    }
    AttachClient client{};
    client.name = "pipe " + door.id();
    const FlagStop stop(state.stop);
    std::string refusal{};
    if (!run.begin_attached(client, &stop, refusal)) {
        door.reply(door_reply_frame("refused: " + refusal, read.request, true));
        return;
    }
    bool quit = false;
    std::size_t failed_at = 0U;
    std::string answer = run.console_chain(read.command, &stop, client.name, quit, failed_at);
    if (quit) {
        answer += std::string(answer.empty() ? "" : "\n") + "the folder stays: quit closes only a socket connection";
    }
    run.end_attached(nullptr);
    const bool chained = split_console_chain(read.command).size() > 1U;
    door.reply(door_reply_frame(answer, read.request, failed_at != 0U, chained ? failed_at : 0U));
}

void door_thread_main(const stxlib::StopSignal&, void* argument) noexcept {
    DoorServer::State& state = *static_cast<DoorServer::State*>(argument);
    for (;;) {
        if (state.stop.load()) {
            return;
        }
        std::string line{};
        // Ended by a line or the door's interrupt (the server's stop).
        const DoorWait waited = (*state.door).read_command(line, -1);
        if (waited == DoorWait::timed_out) {
            continue;
        }
        if (waited != DoorWait::line) {
            return;
        }
        try {
            serve_door_line(state, line);
        } catch (const std::exception& failure) {
            // Nowhere to report a failed write to standard error.
            static_cast<void>(std::fprintf(stderr, "GUI.Forms: command folder: a line failed: %s\n", failure.what()));
        } catch (...) {
            static_cast<void>(std::fputs("GUI.Forms: command folder: a line failed\n", stderr));
        }
    }
}

} // namespace

DoorServer::DoorServer(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}

std::unique_ptr<DoorServer> DoorServer::start(AutomationRun& run, CommandDoor& door, std::string& error) {
    std::unique_ptr<State> state = std::make_unique<State>();
    (*state).run = &run;
    (*state).door = &door;
    State* const started_state = state.get();
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&door_thread_main, started_state);
    if (started.failed()) {
        error = "the command folder's thread did not start";
        return nullptr;
    }
    (*state).thread = std::move(*started.value());
    (*state).joinable = true;
    return std::unique_ptr<DoorServer>(new DoorServer(std::move(state)));
}

DoorServer::~DoorServer() {
    if (!state_) {
        return;
    }
    State& state = *state_;
    state.stop.store(true);
    (*state.door).interrupt();
    if (state.joinable) {
        // stxc-wait: join stop then join: the door's interrupt ends read_command
        static_cast<void>(state.thread.join());
    }
}

} // namespace gui_forms::automation

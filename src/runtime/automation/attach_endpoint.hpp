#pragma once

// The automation's attach endpoint (MCP 1.0.5; the owner's attach design,
// revision 3, 2026-11-25): "when the program comes up, its listening on a
// socket. why not just make that a server like ssh, but some other protocol
// like finger? claude then simply starts a console session to the program.
// and that becomes mcp itself."
//
// Every running program listens on a local endpoint that only its own user
// can reach (a Unix domain stream socket on POSIX, a named pipe on
// Windows), and the endpoint speaks MCP itself: newline-delimited
// JSON-RPC, MCP's stdio framing. `nc -U <socket>`, socat or a few lines of
// Python is a complete client, so any agent bootstraps MCP with standard
// tools and no configuration. A first line that is not JSON opens a plain
// text console instead (help, tools, call, transcript, quit), for agents and
// people alike. gui-forms-attach (tools/attach) remains as a stdio bridge
// for clients that insist on standard input and output.
//
// The guard is the operating system's user account: "guarding who connects
// to the app is quite literally the only permission that should matter"
// (owner).
// - The run directory, one per user: $XDG_RUNTIME_DIR/gui-forms (else
//   /tmp/gui-forms-<uid>) on Linux, ~/Library/Caches/gui-forms/run on
//   macOS, %LOCALAPPDATA%\gui-forms\run on Windows. POSIX makes it 0700
//   and refuses one that is not a directory of the user's own with no group
//   or other permission; Windows gives it a protected DACL granting only
//   the user's SID.
// - In it, per running program: <pid>.sock (POSIX mode 0600; not on
//   Windows) and <pid>.info, the discovery entry (name, identity, pid,
//   executable, the endpoint's address, tool count, the first line of the
//   program's note), so `ls` and `cat *.info` show what is running. Entries
//   of ended processes are removed by the next listing.
// - Each accepted peer's user and privilege are read from the kernel and
//   must be the program's own: STXlib's io layer checks them before a
//   connection becomes a stream (docs/dev/io_layer.md section 4, "The
//   user's own": the effective uid and gid from getpeereid on macOS and
//   BSD, SO_PEERCRED on Linux; on Windows the client's process from
//   GetNamedPipeClientProcessId, its token user and its integrity level
//   against the server's). Another user's connection, or this user's at
//   another privilege (an unelevated client of an elevated program, or the
//   reverse), is closed unread.
//
// Windows listens on the named pipe \\.\pipe\gui-forms-<SID>-<pid>, made
// with a protected DACL that grants only the user's SID (the io layer's
// listen_local), and the discovery entry's `socket:` line names that pipe
// (the I/O migration, 2026-11-29: it was an AF_UNIX socket, whose
// synchronous handles serialised their I/O and needed fail-fast timers to
// stop). A Windows client opens the pipe (gui-forms-attach does); POSIX
// clients use the socket as before. The web host has no endpoint.
//
// Every connection, and the command folder, is a stream of one io loop
// (stxlib::io, the attach server's LoopThread): nothing here blocks on a
// peer, and stopping is stop-then-join with no timer.
//
// This file is platform-neutral and holds no gui_forms type, so the bridge
// compiles the platform file and attach_protocol.cpp with nothing else of
// the library.

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <stxlib/io.hpp>
#include <stxlib/threads.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::automation {

// What a program's discovery entry says about it.
struct AttachProgram final {
    // The program's MCP identity (automation_identity).
    std::string identity{};
    // Its name for people (the first window's title, or the identity).
    std::string name{};
    std::string executable{};
    // Who may connect and how control works, said before connecting
    // (AutomationRun::access_line).
    std::string access{};
    // The command folder's ID (CommandDoor), or empty without one.
    std::string door{};
};

// A running program's discovery entry, as list_attach_endpoints reads it.
struct AttachListing final {
    std::string identity{};
    std::string name{};
    std::int64_t process{};
    std::string executable{};
    // The endpoint's address: the socket's path (POSIX) or the pipe's name
    // (Windows), what stxlib::io::Loop::connect_local takes.
    std::string address{};
    std::size_t tools{};
    // The first line of the program's note for a model, or empty.
    std::string note{};
    // Who may connect and how control works (AttachProgram::access), or
    // empty.
    std::string access{};
    // The command folder's ID (AttachProgram::door), or empty.
    std::string door{};
};

class AttachEndpoint final {
public:
    // Listens for this process on `loop`: the endpoint (<pid>.sock in the
    // user's run directory on POSIX, \\.\pipe\gui-forms-<SID>-<pid> on
    // Windows) and <pid>.info. Each connection of the user's own becomes a
    // stream with options.stream and options.stream_events, then
    // options.events.accepted runs on the loop's thread with the peer's
    // process ID; another user's is closed unread and options.events.refused
    // says why. Null, with `error` set, when the directory cannot be made or
    // is not private, or the endpoint cannot listen.
    [[nodiscard]] static std::unique_ptr<AttachEndpoint> listen(stxlib::io::Loop& loop, const AttachProgram& program,
                                                                const stxlib::io::ListenerOptions& options,
                                                                std::string& error);
    // Closes the listener (accepted streams are their owner's) and removes
    // the discovery entry; the loop removes the socket file.
    ~AttachEndpoint();
    AttachEndpoint(const AttachEndpoint&) = delete;
    AttachEndpoint& operator=(const AttachEndpoint&) = delete;

    [[nodiscard]] const std::string& address() const noexcept;
    // Rewrites the discovery entry with the served tool count and the
    // note's first line (written whole, then renamed into place). Any
    // thread; calls are serialised by the caller.
    void publish(std::size_t tools, std::string_view note);

    struct State;

private:
    explicit AttachEndpoint(std::unique_ptr<State> state) noexcept;
    std::unique_ptr<State> state_;
};

// The user's run directory (made when `create` and missing); empty, with
// `error` set, when it cannot be made or is not private.
[[nodiscard]] std::string attach_run_directory(bool create, std::string& error);
// Where process `process`'s endpoint is or would be (the socket's path, or
// the pipe's name on Windows); empty, with `error` set, when it cannot be
// named.
[[nodiscard]] std::string attach_socket_path(std::int64_t process, std::string& error);

// The discovery entries of the user's running programs, oldest process
// first. An entry whose process has ended is removed and left out.
[[nodiscard]] std::vector<AttachListing> list_attach_endpoints();

// The loop every attach stream serves on: room for the connections, the
// command folder's streams and two listeners, each stream's receive window
// one console line and a little more, eight lanes of 32 KiB to send.
[[nodiscard]] stxlib::io::LoopLimits attach_loop_limits() noexcept;
// The stream options of an attach connection: newline framing, in place,
// lines up to maximum_console_line (a longer one is skipped with a note,
// which MCP's server answers), and the input's end kept apart from the
// output's, so replies in flight are still sent.
[[nodiscard]] stxlib::io::StreamOptions attach_stream_options() noexcept;
// The longest piece one send hands the loop: a reply longer than this goes
// in pieces, each waiting for lanes when they are full.
inline constexpr std::size_t attach_send_piece = 64U * 1024U;

// ---- the command folder (MCP round 5, the owner's zero-binary door) ----
//
// "One launches the program, the program returns an ephemeral random string
// like 8 digits hex, and that's the folder name for the session and the
// model" (owner): an agent whose shell resets between commands, with no
// client for a socket, still writes to and reads from a named pipe. Every
// program that listens on the attach socket also makes `/tmp/<id>/` (POSIX;
// <id> is 8 hexadecimal digits), with mkdir mode 0700, failing on a name
// that exists (another ID is drawn) and checked after with lstat: a
// directory of the user's own, not a link, since /tmp is shared. It holds:
// - `in`, a FIFO (0600): each line written is one command, as the socket
//   console takes it;
// - `out`, a FIFO (0600): each command's reply (framed by
//   door_reply_frame), delivered to whoever opens it next;
// - `help`, the help tree as text; `info`, the program's name, pid,
//   executable, ID and control state.
// The folder's mode is the guard. On Windows the pipes are \\.\pipe\<id>\in
// and \out, each a listener of the io layer (a protected DACL granting only
// the user's SID, the client's token user checked): each writer of `in` is
// a connection whose lines are commands, each reader of `out` a connection
// that is sent the waiting replies and then closed, flushing, so a `type`
// of it ends after them. `help` and `info` sit in %TEMP%\<id> (per user).
// On POSIX `in` is a stream of the io loop; `out` is opened by the
// folder's writer thread only while a reply waits, and the open itself
// waits for a reader (the door's stop ends it by opening a reader of its
// own). Replies are flushed while a reader reads, with no timer; the
// program's exit is the escalation that discards what no reader took. The
// folder goes when the program ends;
// the discovery entry names it (`door: <id>`), so the listing that removes
// an ended program's entry removes its folder too (remove_door_folder, only
// a folder whose info names that process). No other folder is touched.

// How one wait for a command ended.
enum class DoorWait : std::uint8_t {
    // A whole line arrived: `line` holds it.
    line,
    timed_out,
    interrupted,
    // The folder's input failed; the door no longer reads.
    failed,
    // The input ended (LineInbox::end): no line follows.
    ended,
};

// Lines that a loop's events hand to one reading thread, at most
// `capacity` held at once (the console of a connection, the command
// folder). A full inbox pushes back: the event returns Take::would_block,
// the stream's line stays in its window, and the stream is resumed when a
// read makes room, so a writer that outruns the reader meets backpressure
// and nothing is lost or grows without bound.
class LineInbox final {
public:
    explicit LineInbox(std::size_t capacity) noexcept : capacity_(capacity) {}
    LineInbox(const LineInbox&) = delete;
    LineInbox& operator=(const LineInbox&) = delete;

    // From a stream's message event: true when taken; false when full (the
    // event returns Take::would_block; `stream` is resumed on `loop` later).
    [[nodiscard]] bool push(stxlib::io::Loop& loop, stxlib::io::StreamId stream, std::string_view line);
    // No line follows: a read returns DoorWait::ended once the held ones are
    // taken. Any thread.
    void end() noexcept;
    // Waits for the next line, at most `timeout_milliseconds` (-1: until a
    // line, the end or interrupt()). One thread reads.
    [[nodiscard]] DoorWait pop(std::string& line, std::int64_t timeout_milliseconds);
    // Ends a wait in pop, and every later one, with interrupted. Any thread.
    void interrupt() noexcept;

private:
    [[nodiscard]] static bool ready(const void* context) noexcept;

    stxlib::Mutex mutex_{};
    stxlib::ConditionVariable changed_{};
    std::size_t capacity_;
    // Under mutex_.
    std::deque<std::string> lines_{};
    std::vector<stxlib::io::StreamId> held_{};
    stxlib::io::Loop* loop_{};
    bool ended_{};
    bool interrupted_{};
};

class CommandDoor final {
public:
    // Makes the folder and its pipes for this process, with a fresh ID, its
    // input served on `loop` (which outlives the door). Null, with `error`
    // set, when it cannot.
    [[nodiscard]] static std::unique_ptr<CommandDoor> open(stxlib::io::Loop& loop, std::string& error);
    // Closes the pipes and removes the folder.
    ~CommandDoor();
    CommandDoor(const CommandDoor&) = delete;
    CommandDoor& operator=(const CommandDoor&) = delete;

    [[nodiscard]] const std::string& id() const noexcept;
    // The folder's absolute path.
    [[nodiscard]] const std::string& folder() const noexcept;
    // The exact command a shell copies to send `command` and read its
    // reply (`echo '<command>' > /tmp/<id>/in; cat /tmp/<id>/out` on
    // POSIX).
    [[nodiscard]] std::string send_line(std::string_view command) const;
    // Waits at most `timeout_milliseconds` for the next whole line written
    // to `in` (the loop's events hold them; a wait never touches a pipe).
    // One thread reads.
    [[nodiscard]] DoorWait read_command(std::string& line, std::int64_t timeout_milliseconds);
    // Ends a wait in read_command, and every later one. Any thread.
    void interrupt() noexcept;
    // Queues a framed reply for `out`, delivered when a reader opens it;
    // never blocks. A reply waits for a reader until the program ends (no
    // timer); past door_reply_limit queued, the oldest is dropped. Any
    // thread.
    void reply(std::string framed);
    // Rewrites `help` or `info` whole. Any thread.
    void write_help(std::string_view text);
    void write_info(std::string_view text);

    struct State;

private:
    explicit CommandDoor(std::unique_ptr<State> state) noexcept;
    std::unique_ptr<State> state_;
};

// How many replies wait for a reader of `out` at once.
inline constexpr std::size_t door_reply_limit = 16U;

// The folder of the command door `id`, which need not exist: /tmp/<id>, or
// %TEMP%\<id> on Windows; empty when none can be named.
[[nodiscard]] std::string door_folder_path(std::string_view id);
// Removes the folder of door `id` if it is the ended process `process`'s:
// `id` is 8 hexadecimal digits, the folder is a directory of the user's own
// (not a link) whose `info` names `process`, and only the door's own files
// are removed before the folder itself.
void remove_door_folder(std::string_view id, std::int64_t process) noexcept;

// A command line as the folder takes it: an optional request ID
// (`#<n> `, 1 to 16 letters, digits, '-' or '_'), echoed by the reply's end
// line, then the command.
struct DoorLine final {
    std::string request{};
    std::string command{};
};
[[nodiscard]] DoorLine read_door_line(std::string_view line);
// A reply as `out` carries it: `text`'s lines, each that begins with '.'
// given another '.', then the end line: a '.', the request ID when given,
// and the status, as `. #7 ok` or `. error`.
// A chain's failure names the command that failed: `. error at 2`
// (`failed_at`, 1-based; 0 for a single command's plain `. error`).
[[nodiscard]] std::string door_reply_frame(std::string_view text, std::string_view request, bool failed,
                                           std::size_t failed_at = 0U);

// One command of a chained line and how it joins the next (owner, MCP
// round 5: "a model chains commands with a chaining symbol, and sends a
// sequence of commands to an address- and gets back a reply").
enum class ChainJoin : std::uint8_t {
    // The last command.
    end,
    // ` && `: the next runs only if this one succeeded.
    on_success,
    // ` ; `: the next always runs.
    always,
};
struct ChainPart final {
    std::string command{};
    ChainJoin join{ChainJoin::end};
};
// Splits a console line at `&&` and `;` outside quoted strings (single or
// double, a backslash escaping inside double quotes) and outside JSON
// objects and arrays; each part trimmed. One part for an unchained line.
[[nodiscard]] std::vector<ChainPart> split_console_chain(std::string_view line);
// Whether `id` is a door ID: exactly 8 lowercase hexadecimal digits.
[[nodiscard]] bool door_id_valid(std::string_view id) noexcept;

// Whether a peer of user `peer` may use an endpoint of user `own`: only
// the same user. The platform files check every peer with it; a test
// checks the rule itself (another user's peer is refused).
[[nodiscard]] constexpr bool attach_peer_allowed(std::uint64_t own, std::uint64_t peer) noexcept {
    return own == peer;
}

// ---- the opening and the console (attach_protocol.cpp) ----

// The longest first line peeked (an MCP initialize is far shorter), and the
// longest console line read.
inline constexpr std::size_t maximum_opening_line = 64U * 1024U;
inline constexpr std::size_t maximum_console_line = 1024U * 1024U;

// What a connection's first line says.
struct AttachOpening final {
    // The line is a JSON object: the connection is MCP. Otherwise it is a
    // console session and the line its first command.
    bool json{};
    // The request's method and id (as JSON text, "null" for none).
    std::string method{};
    std::string id_json{"null"};
    // initialize's clientInfo: self-reported, never verified.
    std::string client_name{};
    std::string client_version{};
};

[[nodiscard]] AttachOpening read_attach_opening(std::string_view line);

enum class ConsoleVerb : std::uint8_t {
    // A blank line: answered "error: empty command" (every door).
    none,
    help,
    tools,
    call,
    transcript,
    // 1.0.5's resume: answered as harmless, there being no sessions.
    resume,
    quit,
    // Anything else, or a call whose arguments could not be read; `error`
    // says why.
    unknown,
};

struct ConsoleCommand final {
    ConsoleVerb verb{ConsoleVerb::none};
    std::string tool{};
    // A call's arguments as one JSON object.
    std::string arguments_json{"{}"};
    // help's topic (a dotted path such as `plan_paint.draw`, a tool's
    // name, `tools`, `mcp`, ...); empty for the overview.
    std::string topic{};
    std::string error{};
};

// One console line: `help [topic]`, `tools`, `call <tool> [<json object> |
// key=value ...]`, `transcript`, `quit` (and 1.0.5's `resume`, ignored). A key=value's value is JSON
// when it reads as a number, true, false, null, an object, an array or a
// quoted string, and a string otherwise.
[[nodiscard]] ConsoleCommand parse_console_command(std::string_view line);
// The console's own commands as the unknown command's error lists them,
// from the table parse_console_command reads.
[[nodiscard]] std::string console_verb_summary();

// A JSON-RPC error response line (newline included) for request `id_json`.
[[nodiscard]] std::string json_rpc_error_line(std::string_view id_json, std::int32_t code, std::string_view message);

// A discovery entry's text ("key: value" lines) and its reading.
[[nodiscard]] std::string attach_info_text(const AttachListing& listing);
[[nodiscard]] bool parse_attach_info(std::string_view text, AttachListing& listing);


} // namespace gui_forms::automation

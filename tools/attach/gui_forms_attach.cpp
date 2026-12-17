// gui-forms-attach: a stdio bridge to a running GUI.Forms program's socket
// (MCP 1.0.5; the owner's attach design, revision 3, 2026-11-25).
//
// Every running GUI.Forms program listens on a socket that speaks MCP itself
// (newline-delimited JSON-RPC), so `nc -U`, socat or a few lines of Python
// reach it directly (docs/user/talk-to-a-program.md). This bridge is only a
// convenience for a client that insists on starting a stdio server from
// .mcp.json:
//
//   { "mcpServers": { "running-program": {
//       "command": "gui-forms-attach", "args": ["--program", "app.vendor.product"] } } }
//
// It reads the client's first message, finds the program among the user's
// running GUI.Forms programs (their discovery entries in the run
// directory), connects to its endpoint (the socket on POSIX, the named
// pipe on Windows), and carries the bytes both ways, first message
// included, until either side ends. The program decides the
// rest: only a program launched with --mcp-shared or --mcp-fcfs listens
// (one launched without either has no socket), and it accepts at once; a
// refusal comes back as the program's JSON-RPC error.
//
//   gui-forms-attach --list             the running programs: pid, identity,
//                                       tools, socket, name
//   gui-forms-attach [--program NAME]   bridge to the program whose MCP
//                                       identity is NAME (or whose pid it
//                                       is); with no --program, the one
//                                       program running
//
// When no program, or more than one, matches, the bridge answers the
// client's initialize with a JSON-RPC error saying so (naming the programs
// it found) and exits with status 1.
//
// The bridge is one io loop (stxlib::io) served on its main thread (the
// I/O migration, 2026-11-29): standard input and output through a blocking
// edge (their handles are the client's, often synchronous pipes), the
// program's endpoint as a stream. A side that cannot take more pushes back:
// the other side's bytes wait in its window, never in a blocked write. When
// either side ends, the other is closed flushing, the loop stops, the edge
// writes the last bytes and stops, and main returns: no thread is left
// blocked or abandoned.

#include "../../src/runtime/automation/attach_endpoint.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/io.hpp>
#include <stxlib/pipes.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <algorithm>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using gui_forms::automation::AttachListing;
using gui_forms::automation::AttachOpening;
namespace io = stxlib::io;

constexpr std::size_t maximum_first_message = 1U << 20U;
constexpr std::string_view bridge_version = "1.0.6";
// The bridge's loop: the edge's two ends and the program's stream.
constexpr std::uint32_t bridge_streams = 4U;
constexpr std::uint32_t bridge_lanes = 8U;
constexpr std::size_t bridge_lane_bytes = 32U * 1024U;
constexpr std::size_t bridge_window_bytes = 64U * 1024U;

std::string describe(const std::vector<AttachListing>& listings) {
    std::string text{};
    for (const AttachListing& listing : listings) {
        if (!text.empty()) {
            text += ", ";
        }
        text += listing.identity + " (pid " + std::to_string(listing.process) + ")";
    }
    return text;
}

// The programs `wanted` names: its pid, else its identity exactly, else the
// identities that contain it.
std::vector<AttachListing> matching(const std::vector<AttachListing>& listings, const std::string& wanted) {
    std::vector<AttachListing> found{};
    if (wanted.empty()) {
        return listings;
    }
    for (const AttachListing& listing : listings) {
        if (std::to_string(listing.process) == wanted || listing.identity == wanted) {
            found.push_back(listing);
        }
    }
    if (!found.empty()) {
        return found;
    }
    for (const AttachListing& listing : listings) {
        if (listing.identity.find(wanted) != std::string::npos) {
            found.push_back(listing);
        }
    }
    return found;
}

bool same(io::StreamId left, io::StreamId right) noexcept {
    return left.slot == right.slot && left.generation == right.generation;
}

// Bytes waiting to go to one stream, sent in pieces as lanes free.
struct Outgoing final {
    io::StreamId stream{};
    std::string bytes{};
    std::size_t sent{};
    // The other side's stream was told would_block: resumed once these are
    // sent.
    bool holding{};
    // Close this stream, flushing, once everything is sent.
    bool close_after{};
    bool closed{};

    [[nodiscard]] bool empty() const noexcept { return sent == bytes.size(); }
};

struct Bridge final {
    io::Loop* loop{};
    io::StreamId client_in{};
    io::StreamId client_out{};
    io::StreamId program{};
    std::string wanted{};
    std::string first{};
    bool connected{};
    bool refused{};
    Outgoing up{};   // toward the program
    Outgoing down{}; // toward the client
    std::int32_t status{};
};

// Sends what `out` holds; true once all of it is sent (or its stream is
// gone, which drops it). Then a held stream resumes and a close waits no
// longer.
bool pump(Bridge& bridge, Outgoing& out, io::StreamId held_stream) {
    io::Loop& loop = *bridge.loop;
    while (!out.empty()) {
        const std::size_t piece = std::min(gui_forms::automation::attach_send_piece, out.bytes.size() - out.sent);
        const io::SendResult result = loop.send(
            out.stream, stxlib::View<stxlib::Byte>(stxlib::byte_view<const stxlib::Byte>(out.bytes.data() + out.sent), piece));
        if (result == io::SendResult::would_block) {
            return false;
        }
        // Accepted, or the stream is gone: either way these bytes are done.
        out.sent = result == io::SendResult::accepted ? out.sent + piece : out.bytes.size();
    }
    out.bytes.clear();
    out.sent = 0U;
    if (out.holding) {
        out.holding = false;
        if (held_stream.present()) {
            loop.resume(held_stream);
        }
    }
    if (out.close_after && !out.closed) {
        out.closed = true;
        static_cast<void>(loop.close(out.stream, io::CloseMode::flush));
    }
    return true;
}

// Takes `bytes` for `out`, or pushes back while earlier ones still wait.
io::Take forward(Bridge& bridge, Outgoing& out, io::StreamId from, stxlib::View<stxlib::Byte> bytes) {
    if (!out.empty() || out.closed) {
        if (out.closed) {
            return io::Take::taken;
        }
        out.holding = true;
        return io::Take::would_block;
    }
    out.bytes.assign(stxlib::byte_view<const char>(bytes.data()), bytes.count());
    out.sent = 0U;
    static_cast<void>(pump(bridge, out, from));
    return io::Take::taken;
}

// The client's initialize answered with an error, so the client says why;
// the bridge then ends with status 1.
void refuse(Bridge& bridge, const std::string& message) {
    const AttachOpening opening = gui_forms::automation::read_attach_opening(bridge.first);
    bridge.refused = true;
    bridge.status = 1;
    bridge.down.bytes = gui_forms::automation::json_rpc_error_line(opening.id_json, -32000, message);
    bridge.down.sent = 0U;
    bridge.down.close_after = true;
    static_cast<void>(pump(bridge, bridge.down, io::StreamId{}));
    static_cast<void>(std::fprintf(stderr, "gui-forms-attach: %s\n", message.c_str()));
}

io::Take program_message(void* context, const io::Message& message) noexcept;
void any_writable(void* context, io::StreamId stream) noexcept;
void any_ended(void* context, io::StreamId stream, const io::StreamEnd& end) noexcept;

io::StreamEvents bridge_events(Bridge& bridge) noexcept {
    io::StreamEvents events{};
    events.context = &bridge;
    events.message = &program_message;
    events.writable = &any_writable;
    events.ended = &any_ended;
    return events;
}

// The first message is whole: find the program and connect.
void open_program(Bridge& bridge, std::string_view rest) {
    const std::vector<AttachListing> listings = gui_forms::automation::list_attach_endpoints();
    const std::vector<AttachListing> found = matching(listings, bridge.wanted);
    if (found.empty()) {
        refuse(bridge, listings.empty() ? std::string("no GUI.Forms program of this user is running")
                                        : "no running GUI.Forms program matches " + bridge.wanted + "; running: " +
                                              describe(listings));
        return;
    }
    if (found.size() > 1U) {
        refuse(bridge, std::to_string(found.size()) + " GUI.Forms programs match (" + describe(found) +
                           "); start gui-forms-attach with --program and an identity or pid");
        return;
    }
    io::StreamOptions options{};
    options.framing = io::Framing::bytes;
    const stxlib::OperationResult<stxlib::TextView> name =
        stxlib::validate_utf8(found.front().address.data(), found.front().address.size());
    if (name.failed()) {
        refuse(bridge, "the program's address is not UTF-8: " + found.front().address);
        return;
    }
    stxlib::OperationResult<io::StreamId> connected =
        (*bridge.loop).connect_local(*name.value(), options, bridge_events(bridge));
    if (connected.failed()) {
        refuse(bridge, "the program at " + found.front().address + " could not be reached");
        return;
    }
    bridge.program = *connected.value();
    bridge.up.stream = bridge.program;
    bridge.connected = true;
    // The first message, then whatever followed it.
    std::string opening = bridge.first + "\n";
    opening.append(rest.data(), rest.size());
    bridge.first.clear();
    bridge.up.bytes = std::move(opening);
    bridge.up.sent = 0U;
    static_cast<void>(pump(bridge, bridge.up, io::StreamId{}));
}

io::Take client_message(Bridge& bridge, const io::Message& message) {
    if (bridge.refused) {
        return io::Take::taken;
    }
    if (bridge.connected) {
        return forward(bridge, bridge.up, bridge.client_in, message.bytes);
    }
    const std::string_view bytes(stxlib::byte_view<const char>(message.bytes.data()), message.bytes.count());
    const std::size_t newline = bytes.find('\n');
    bridge.first.append(bytes.data(), newline == std::string_view::npos ? bytes.size() : newline);
    if (bridge.first.size() > maximum_first_message) {
        refuse(bridge, "the first message is longer than 1 MiB");
        return io::Take::taken;
    }
    if (newline != std::string_view::npos) {
        open_program(bridge, bytes.substr(newline + 1U));
    }
    return io::Take::taken;
}

io::Take program_message(void* context, const io::Message& message) noexcept {
    Bridge& bridge = *static_cast<Bridge*>(context);
    try {
        if (same(message.grant.stream, bridge.client_in)) {
            return client_message(bridge, message);
        }
        return forward(bridge, bridge.down, bridge.program, message.bytes);
    } catch (const std::exception&) {
        // Out of memory: the bridge ends.
        bridge.status = 1;
        (*bridge.loop).stop();
        return io::Take::taken;
    }
}

void any_writable(void* context, io::StreamId stream) noexcept {
    Bridge& bridge = *static_cast<Bridge*>(context);
    if (same(stream, bridge.program)) {
        static_cast<void>(pump(bridge, bridge.up, bridge.client_in));
    }
    if (same(stream, bridge.client_out)) {
        static_cast<void>(pump(bridge, bridge.down, bridge.program));
    }
}

void any_ended(void* context, io::StreamId stream, const io::StreamEnd&) noexcept {
    Bridge& bridge = *static_cast<Bridge*>(context);
    if (same(stream, bridge.client_out)) {
        // Everything for the client is sent (or it stopped reading): done.
        (*bridge.loop).stop();
        return;
    }
    if (same(stream, bridge.client_in)) {
        if (!bridge.connected) {
            // No first message, or a refusal on its way: the client's side
            // ends once it is sent.
            bridge.down.close_after = true;
            static_cast<void>(pump(bridge, bridge.down, io::StreamId{}));
            return;
        }
        // The client is done: the program gets the rest, then the end.
        bridge.up.close_after = true;
        static_cast<void>(pump(bridge, bridge.up, io::StreamId{}));
        return;
    }
    if (same(stream, bridge.program)) {
        // The program ended the connection: the client gets the rest, then
        // the end.
        bridge.up.closed = true;
        bridge.down.close_after = true;
        static_cast<void>(pump(bridge, bridge.down, io::StreamId{}));
    }
}

std::int32_t list_programs() {
    const std::vector<AttachListing> listings = gui_forms::automation::list_attach_endpoints();
    for (const AttachListing& listing : listings) {
        std::printf("%" PRId64 "\t%s\t%zu tools\t%s\t%s\n", static_cast<std::int64_t>(listing.process),
                    listing.identity.c_str(), listing.tools, listing.address.c_str(), listing.name.c_str());
    }
    // Nowhere to report a failed write to standard error.
    if (listings.empty()) {
        static_cast<void>(std::fputs("gui-forms-attach: no GUI.Forms program of this user is running\n", stderr));
    }
    return 0;
}

std::int32_t bridge_main(const std::string& wanted) {
    stxlib::OperationResult<stxlib::ProtocolStreams> claimed = stxlib::claim_protocol_streams();
    if (claimed.failed()) {
        static_cast<void>(std::fputs("gui-forms-attach: standard input and output could not be claimed\n", stderr));
        return 1;
    }
    stxlib::ProtocolStreams streams = std::move(*claimed.value());
    io::LoopLimits limits{};
    limits.streams = bridge_streams;
    limits.listeners = 0U;
    limits.lanes = bridge_lanes;
    limits.lane_bytes = bridge_lane_bytes;
    limits.receive_window_bytes = bridge_window_bytes;
    stxlib::OperationResult<io::Loop> made = io::Loop::create(limits);
    if (made.failed()) {
        static_cast<void>(std::fputs("gui-forms-attach: the bridge's loop could not be made\n", stderr));
        return 1;
    }
    io::Loop loop = std::move(*made.value());
    Bridge bridge{};
    bridge.loop = &loop;
    bridge.wanted = wanted;
    io::StreamOptions input_options{};
    input_options.framing = io::Framing::bytes;
    const io::StreamEvents events = bridge_events(bridge);
    stxlib::OperationResult<io::BlockingEdge> started =
        io::BlockingEdge::start(loop, streams.input.release(), input_options, events, streams.output.release(),
                                io::StreamOptions{}, events);
    if (started.failed()) {
        static_cast<void>(std::fputs("gui-forms-attach: standard input and output could not be served\n", stderr));
        return 1;
    }
    io::BlockingEdge edge = std::move(*started.value());
    bridge.client_in = edge.input();
    bridge.client_out = edge.output();
    bridge.down.stream = bridge.client_out;
    const stxlib::OperationStatus ran = loop.run();
    if (ran.failed()) {
        bridge.status = 1;
    }
    // The loop has stopped: the client's last bytes are written, then the
    // edge's threads end (a client that never reads holds this; see
    // BlockingEdge::finish).
    edge.finish();
    return bridge.status;
}

} // namespace

namespace {

// The program, run by main.
std::int32_t run_program(std::int32_t argc, char** argv) {
    std::string wanted{};
    for (std::int32_t index = 1; index < argc; ++index) {
        const char* const given = argv[index];
        const std::string_view argument = given != nullptr ? std::string_view(given) : std::string_view{};
        if (argument == "--list") {
            return list_programs();
        }
        if (argument == "--program" && index + 1 < argc) {
            const char* const next = argv[index + 1];
            wanted = next != nullptr ? next : "";
            ++index;
            continue;
        }
        if (argument == "--version") {
            std::printf("gui-forms-attach %.*s\n", static_cast<std::int32_t>(bridge_version.size()), bridge_version.data());
            return 0;
        }
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "usage: gui-forms-attach [--list | --program NAME]\n"));
        return 2;
    }
    const std::int32_t status = bridge_main(wanted);
    static_cast<void>(std::fflush(nullptr));
    return status;
}

} // namespace

// The program's entry: a standard exception the run lets out (an
// allocation) is reported and the program exits with failure, never
// std::terminate (STXC A5).
int main(int argc, char** argv) {
    try {
        return run_program(argc, argv);
    } catch (const std::exception& error) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "gui_forms_attach: %s\n", error.what()));
        return EXIT_FAILURE;
    }
}

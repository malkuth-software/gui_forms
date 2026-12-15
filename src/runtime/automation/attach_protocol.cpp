// The attach endpoint's protocol pieces (attach_endpoint.hpp): reading a
// connection's first line (MCP or the console), the console's commands, a
// JSON-RPC error line for a refused initialize, the discovery entry's text,
// the attach loop's limits and stream options, and LineInbox. Compiled into
// the automation and into the gui-forms-attach bridge, so it includes only
// STXlib and the attach header.

#include "attach_endpoint.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/io.hpp>
#include <stxlib/json.hpp>
#include <stxlib/require.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace {

constexpr std::size_t maximum_field = 256U;
constexpr std::size_t maximum_note = 512U;

// `text` with control bytes as spaces, cut to `limit` bytes at the start of
// a UTF-8 sequence.
std::string clean_field(std::string_view text, std::size_t limit) {
    std::string cleaned{};
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        cleaned += byte < 0x20U || byte == 0x7fU ? ' ' : character;
    }
    if (cleaned.size() > limit) {
        std::size_t cut = limit;
        // Back over continuation bytes to a sequence's first byte.
        while (cut > 0U && (static_cast<unsigned char>(cleaned[cut]) & 0xc0U) == 0x80U) {
            --cut;
        }
        cleaned.resize(cut);
    }
    return cleaned;
}

// The `count` bytes of `text` from `offset`, without substr's exception
// (STXC A5, class (a)). Precondition: the range lies in `text` (the caller
// found it by scanning the same text); a broken proof is STXlib's
// requirement failure. This file is compiled into the gui-forms-attach
// bridge too, which links only STXlib, so it uses STXlib's requirement
// rather than GUI.Forms' proven calls.
std::string_view slice_within(const std::string_view text GUI_FORMS_LIFETIMEBOUND, const std::size_t offset,
                              const std::size_t count) noexcept {
    STXLIB_REQUIRE(offset <= text.size() && count <= text.size() - offset,
                   "attach protocol: slice outside the scanned text");
    const std::string_view slice(text.data() + offset, count);
    return slice;
}

bool is_space(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

std::string_view trimmed(std::string_view text GUI_FORMS_LIFETIMEBOUND) noexcept {
    std::size_t start = 0U;
    while (start < text.size() && is_space(text[start])) {
        ++start;
    }
    std::size_t end = text.size();
    while (end > start && is_space(text[end - 1U])) {
        --end;
    }
    return slice_within(text, start, end - start);
}

// `text` as a view for STXlib; false when it is not UTF-8.
bool checked_view(std::string_view text, stxlib::TextView& view) noexcept {
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(text.data(), text.size());
    if (checked.failed()) {
        return false;
    }
    view = *checked.value();
    return true;
}

std::string standard_text(stxlib::TextView text) {
    std::string made(text.data(), static_cast<std::size_t>(text.count()));
    return made;
}

// The member's text, or empty when it is missing or not a string.
std::string member_string(const stxlib::JsonDocument& document, stxlib::JsonRef object, stxlib::TextView name) {
    const stxlib::Optional<stxlib::TextView> text = document.member_text(object, name);
    if (!text.present()) {
        return std::string{};
    }
    return standard_text(*text.value());
}

// The first word of `text` from `start`, which moves past it and the
// spaces after it.
std::string_view next_word(std::string_view text GUI_FORMS_LIFETIMEBOUND, std::size_t& start) noexcept {
    while (start < text.size() && is_space(text[start])) {
        ++start;
    }
    const std::size_t begin = start;
    while (start < text.size() && !is_space(text[start])) {
        ++start;
    }
    const std::string_view word = slice_within(text, begin, start - begin);
    while (start < text.size() && is_space(text[start])) {
        ++start;
    }
    return word;
}

// Splits `text` at spaces outside double quotes and brackets: the
// key=value items of a console call. False when a quote or a bracket is
// left open.
bool split_items(std::string_view text, std::vector<std::string_view>& items) {
    std::size_t begin = 0U;
    std::size_t depth = 0U;
    bool quoted = false;
    bool escaped = false;
    for (std::size_t at = 0U; at <= text.size(); ++at) {
        const bool end = at == text.size();
        const char character = end ? ' ' : text[at];
        if (quoted) {
            if (end) {
                return false;
            }
            if (escaped) {
                escaped = false;
            } else if (character == '\\') {
                escaped = true;
            } else if (character == '"') {
                quoted = false;
            }
            continue;
        }
        if (character == '"') {
            quoted = true;
        } else if (character == '{' || character == '[') {
            ++depth;
        } else if ((character == '}' || character == ']') && depth > 0U) {
            --depth;
        } else if (is_space(character) && depth == 0U) {
            if (at > begin) {
                items.push_back(text.substr(begin, at - begin));
            }
            begin = at + 1U;
        }
    }
    return depth == 0U;
}

// A call's arguments from `text`: one JSON object as it is, or key=value
// items made into one. False, with `error` set, when they cannot be read.
bool call_arguments(std::string_view text, std::string& arguments, std::string& error) {
    if (text.empty()) {
        arguments = "{}";
        return true;
    }
    stxlib::TextView view{};
    if (!checked_view(text, view)) {
        error = "the arguments are not UTF-8";
        return false;
    }
    if (text.front() == '{') {
        stxlib::OperationResult<stxlib::JsonDocument> parsed = stxlib::JsonDocument::parse(view);
        if (parsed.failed() || !(*parsed.value()).is((*parsed.value()).root(), stxlib::JsonKind::object)) {
            error = "the arguments are not one JSON object";
            return false;
        }
        stxlib::Utf8String written{};
        stxlib::JsonWriter writer(written);
        writer.copy(*parsed.value(), (*parsed.value()).root());
        arguments = standard_text(written.view());
        return true;
    }
    std::vector<std::string_view> items{};
    if (!split_items(text, items)) {
        error = "a quote or a bracket in the arguments is not closed";
        return false;
    }
    stxlib::Utf8String written{};
    stxlib::JsonWriter writer(written);
    writer.begin_object();
    for (const std::string_view item : items) {
        const std::size_t equals = item.find('=');
        if (equals == std::string_view::npos || equals == 0U) {
            error = "expected key=value or one JSON object, not \"" + std::string(item) + "\"";
            return false;
        }
        stxlib::TextView key{};
        stxlib::TextView value{};
        static_cast<void>(checked_view(item.substr(0U, equals), key));
        static_cast<void>(checked_view(item.substr(equals + 1U), value));
        writer.key(key);
        stxlib::OperationResult<stxlib::JsonDocument> parsed = stxlib::JsonDocument::parse(value);
        if (parsed.failed()) {
            writer.string(value);
        } else {
            writer.copy(*parsed.value(), (*parsed.value()).root());
        }
    }
    writer.end_object();
    if (writer.failed()) {
        error = "the arguments could not be written as JSON";
        return false;
    }
    arguments = standard_text(written.view());
    return true;
}

} // namespace

AttachOpening read_attach_opening(std::string_view line) {
    AttachOpening opening{};
    const std::string_view text = trimmed(line);
    if (text.empty() || text.front() != '{') {
        return opening;
    }
    // A line that opens an object is MCP's, even one that does not parse:
    // MCP's server answers it with a parse error.
    opening.json = true;
    stxlib::TextView view{};
    if (!checked_view(text, view)) {
        return opening;
    }
    stxlib::OperationResult<stxlib::JsonDocument> parsed = stxlib::JsonDocument::parse(view);
    if (parsed.failed()) {
        return opening;
    }
    const stxlib::JsonDocument& document = *parsed.value();
    const stxlib::JsonRef root = document.root();
    if (!document.is(root, stxlib::JsonKind::object)) {
        return opening;
    }
    opening.method = clean_field(member_string(document, root, "method"), maximum_field);
    const stxlib::Optional<stxlib::JsonRef> id = document.member(root, "id");
    if (id.present()) {
        stxlib::Utf8String written{};
        stxlib::JsonWriter writer(written);
        writer.copy(document, *id.value());
        if (!writer.failed()) {
            opening.id_json = standard_text(written.view());
        }
    }
    const stxlib::Optional<stxlib::JsonRef> params = document.member(root, "params");
    if (!params.present() || !document.is(*params.value(), stxlib::JsonKind::object)) {
        return opening;
    }
    const stxlib::Optional<stxlib::JsonRef> client = document.member(*params.value(), "clientInfo");
    if (client.present() && document.is(*client.value(), stxlib::JsonKind::object)) {
        opening.client_name = clean_field(member_string(document, *client.value(), "name"), maximum_field);
        opening.client_version = clean_field(member_string(document, *client.value(), "version"), maximum_field);
    }
    return opening;
}

namespace {

// The console's own commands: each verb, another name it answers to, and
// how the unknown command's error lists it. parse_console_command reads
// this table, so the list cannot fall behind the parser.
struct ConsoleVerbName final {
    std::string_view name;
    std::string_view other;
    ConsoleVerb verb;
    std::string_view usage;
};

constexpr ConsoleVerbName console_verbs[] = {
    {"help", "?", ConsoleVerb::help, "help [path]"},
    {"tools", "", ConsoleVerb::tools, "tools"},
    {"call", "", ConsoleVerb::call, "call <tool> [<json object> | key=value ...]"},
    {"transcript", "", ConsoleVerb::transcript, "transcript"},
    {"quit", "exit", ConsoleVerb::quit, "quit (or exit; closes a socket connection)"},
    {"resume", "", ConsoleVerb::resume, "resume (1.0.5's, ignored)"},
};

ConsoleVerb console_verb_of(std::string_view word) noexcept {
    for (const ConsoleVerbName& entry : console_verbs) {
        if (word == entry.name || (!entry.other.empty() && word == entry.other)) {
            return entry.verb;
        }
    }
    return ConsoleVerb::unknown;
}

} // namespace

std::string console_verb_summary() {
    std::string text{};
    for (const ConsoleVerbName& entry : console_verbs) {
        if (!text.empty()) {
            text += ", ";
        }
        text += entry.usage;
    }
    return text;
}

ConsoleCommand parse_console_command(std::string_view line) {
    ConsoleCommand command{};
    const std::string_view text = trimmed(line);
    if (text.empty()) {
        return command;
    }
    std::size_t start = 0U;
    const std::string_view verb = next_word(text, start);
    const std::string_view rest = text.substr(start);
    const ConsoleVerb known = console_verb_of(verb);
    if (known == ConsoleVerb::help) {
        command.verb = ConsoleVerb::help;
        command.topic = clean_field(trimmed(rest), maximum_field);
    } else if (known == ConsoleVerb::tools || known == ConsoleVerb::transcript || known == ConsoleVerb::quit) {
        command.verb = known;
    } else if (known == ConsoleVerb::resume) {
        // Kept for the clients of 1.0.5, whose sessions resumed by token:
        // there are no sessions now, so whatever follows is ignored.
        command.verb = ConsoleVerb::resume;
    } else if (known == ConsoleVerb::call) {
        std::size_t after = 0U;
        command.tool = std::string(next_word(rest, after));
        if (command.tool.empty()) {
            command.verb = ConsoleVerb::unknown;
            command.error = "call needs a tool's name: call <tool> [<json object> | key=value ...]";
            return command;
        }
        command.verb = ConsoleVerb::call;
        if (!call_arguments(trimmed(rest.substr(after)), command.arguments_json, command.error)) {
            command.verb = ConsoleVerb::unknown;
        }
    } else {
        command.verb = ConsoleVerb::unknown;
        command.error = "unknown command \"" + clean_field(verb, maximum_field) + "\"; the commands are " +
                        console_verb_summary();
    }
    return command;
}

std::string json_rpc_error_line(std::string_view id_json, std::int32_t code, std::string_view message) {
    stxlib::Utf8String written{};
    stxlib::JsonWriter writer(written);
    writer.begin_object();
    writer.member_string("jsonrpc", "2.0");
    writer.key("id");
    // The id as the opening read it; null when it does not parse.
    stxlib::TextView id_text{};
    if (!checked_view(id_json, id_text)) {
        id_text = "null";
    }
    stxlib::OperationResult<stxlib::JsonDocument> parsed = stxlib::JsonDocument::parse(id_text);
    if (parsed.failed()) {
        writer.null_value();
    } else {
        writer.copy(*parsed.value(), (*parsed.value()).root());
    }
    writer.key("error");
    writer.begin_object();
    writer.member_integer("code", static_cast<stxlib::i64>(code));
    const std::string cleaned = clean_field(message, maximum_console_line);
    stxlib::TextView text{};
    static_cast<void>(checked_view(cleaned, text));
    writer.member_string("message", text);
    writer.end_object();
    writer.end_object();
    std::string line = standard_text(written.view());
    line += '\n';
    return line;
}

std::string attach_info_text(const AttachListing& listing) {
    std::string text{};
    text += "name: " + clean_field(listing.name, maximum_field) + "\n";
    text += "identity: " + clean_field(listing.identity, maximum_field) + "\n";
    text += "pid: " + std::to_string(listing.process) + "\n";
    text += "executable: " + clean_field(listing.executable, 4096U) + "\n";
    text += "socket: " + clean_field(listing.address, 4096U) + "\n";
    text += "tools: " + std::to_string(listing.tools) + "\n";
    text += "note: " + clean_field(listing.note, maximum_note) + "\n";
    if (!listing.access.empty()) {
        text += "access: " + clean_field(listing.access, maximum_note) + "\n";
    }
    if (!listing.door.empty()) {
        text += "door: " + clean_field(listing.door, maximum_field) + "\n";
    }
    return text;
}

bool parse_attach_info(std::string_view text, AttachListing& listing) {
    bool has_process = false;
    std::size_t start = 0U;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        const std::size_t end = newline == std::string_view::npos ? text.size() : newline;
        const std::string_view line = text.substr(start, end - start);
        start = newline == std::string_view::npos ? text.size() : newline + 1U;
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string_view key = line.substr(0U, colon);
        const std::string value(trimmed(line.substr(colon + 1U)));
        if (key == "name") {
            listing.name = value;
        } else if (key == "identity") {
            listing.identity = value;
        } else if (key == "executable") {
            listing.executable = value;
        } else if (key == "socket") {
            listing.address = value;
        } else if (key == "note") {
            listing.note = value;
        } else if (key == "access") {
            listing.access = value;
        } else if (key == "door") {
            listing.door = door_id_valid(value) ? std::string(value) : std::string{};
        } else if (key == "pid" || key == "tools") {
            std::uint64_t number = 0U;
            if (value.empty() || value.size() > 18U) {
                return false;
            }
            for (const char digit : value) {
                if (digit < '0' || digit > '9') {
                    return false;
                }
                number = number * 10U + static_cast<std::uint64_t>(digit - '0');
            }
            if (key == "pid") {
                listing.process = static_cast<std::int64_t>(number);
                has_process = number != 0U;
            } else {
                listing.tools = static_cast<std::size_t>(number);
            }
        }
    }
    return has_process && !listing.address.empty();
}

bool door_id_valid(std::string_view id) noexcept {
    if (id.size() != 8U) {
        return false;
    }
    for (const char digit : id) {
        const bool hexadecimal = (digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f');
        if (!hexadecimal) {
            return false;
        }
    }
    return true;
}

DoorLine read_door_line(std::string_view line) {
    DoorLine read{};
    std::string_view text = trimmed(line);
    if (text.size() > 1U && text.front() == '#') {
        std::size_t end = 1U;
        while (end < text.size() && end <= 16U) {
            const char next = text[end];
            const bool allowed = (next >= '0' && next <= '9') || (next >= 'a' && next <= 'z') ||
                                 (next >= 'A' && next <= 'Z') || next == '-' || next == '_';
            if (!allowed) {
                break;
            }
            ++end;
        }
        if (end > 1U && (end == text.size() || text[end] == ' ' || text[end] == '\t')) {
            read.request = std::string(text.substr(1U, end - 1U));
            text = trimmed(text.substr(end));
        }
    }
    read.command = std::string(text);
    return read;
}

std::vector<ChainPart> split_console_chain(std::string_view line) {
    std::vector<ChainPart> parts{};
    std::string current{};
    char quote = '\0';
    std::int32_t depth = 0;
    for (std::size_t index = 0U; index < line.size(); ++index) {
        const char next = line[index];
        if (quote != '\0') {
            current += next;
            if (next == '\\' && quote == '"' && index + 1U < line.size()) {
                current += line[++index];
            } else if (next == quote) {
                quote = '\0';
            }
            continue;
        }
        if (next == '"' || next == '\'') {
            quote = next;
            current += next;
            continue;
        }
        if (next == '{' || next == '[') {
            ++depth;
        }
        if ((next == '}' || next == ']') && depth > 0) {
            --depth;
        }
        const bool both = next == '&' && index + 1U < line.size() && line[index + 1U] == '&';
        if (depth == 0 && (both || next == ';')) {
            ChainPart part{};
            part.command = std::string(trimmed(current));
            part.join = both ? ChainJoin::on_success : ChainJoin::always;
            parts.push_back(std::move(part));
            current.clear();
            if (both) {
                ++index;
            }
            continue;
        }
        current += next;
    }
    ChainPart last{};
    last.command = std::string(trimmed(current));
    parts.push_back(std::move(last));
    return parts;
}

std::string door_reply_frame(std::string_view text, std::string_view request, bool failed, std::size_t failed_at) {
    std::string framed{};
    std::size_t start = 0U;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.front() == '.') {
            framed += '.';
        }
        framed.append(line.data(), line.size());
        framed += '\n';
        start = end + 1U;
    }
    framed += '.';
    if (!request.empty()) {
        framed += " #" + std::string(request);
    }
    if (!failed) {
        framed += " ok\n";
    } else if (failed_at > 0U) {
        framed += " error at " + std::to_string(failed_at) + "\n";
    } else {
        framed += " error\n";
    }
    return framed;
}

namespace {

// The attach loop's streams: the connections, the folder's (on Windows each
// writer and reader of a door pipe is one) and room to spare.
constexpr std::uint32_t attach_streams = 16U;
// The endpoint and the folder's two pipes (Windows).
constexpr std::uint32_t attach_listeners = 4U;
constexpr std::uint32_t attach_lanes = 8U;
constexpr std::size_t attach_lane_bytes = 32U * 1024U;
// Past the longest line: the framing's newline and a CR.
constexpr std::size_t attach_window_slack = 1024U;

} // namespace

stxlib::io::LoopLimits attach_loop_limits() noexcept {
    stxlib::io::LoopLimits limits{};
    limits.streams = attach_streams;
    limits.listeners = attach_listeners;
    limits.lanes = attach_lanes;
    limits.lane_bytes = attach_lane_bytes;
    limits.receive_window_bytes = maximum_console_line + attach_window_slack;
    return limits;
}

stxlib::io::StreamOptions attach_stream_options() noexcept {
    stxlib::io::StreamOptions options{};
    options.framing = stxlib::io::Framing::newline;
    options.delivery = stxlib::io::Delivery::in_place;
    options.message_limit = maximum_console_line;
    options.oversized = stxlib::io::Oversized::skip;
    options.close_on_peer_end = false;
    return options;
}

bool LineInbox::push(stxlib::io::Loop& loop, stxlib::io::StreamId stream, std::string_view line) {
    {
        const stxlib::ScopedLock lock(mutex_);
        if (lines_.size() >= capacity_) {
            loop_ = &loop;
            bool known = false;
            for (const stxlib::io::StreamId held : held_) {
                if (held.slot == stream.slot && held.generation == stream.generation) {
                    known = true;
                }
            }
            if (!known) {
                held_.push_back(stream);
            }
            return false;
        }
        lines_.emplace_back(line);
    }
    changed_.notify_all();
    return true;
}

void LineInbox::end() noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        ended_ = true;
    }
    changed_.notify_all();
}

void LineInbox::interrupt() noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        interrupted_ = true;
    }
    changed_.notify_all();
}

bool LineInbox::ready(const void* context) noexcept {
    const LineInbox& inbox = *static_cast<const LineInbox*>(context);
    return inbox.interrupted_ || inbox.ended_ || !inbox.lines_.empty();
}

DoorWait LineInbox::pop(std::string& line, std::int64_t timeout_milliseconds) {
    std::vector<stxlib::io::StreamId> resumed{};
    stxlib::io::Loop* loop = nullptr;
    DoorWait result = DoorWait::line;
    {
        stxlib::ScopedLock lock(mutex_);
        if (timeout_milliseconds < 0) {
            changed_.wait(lock, &LineInbox::ready, this);
        } else if (changed_.wait_for(lock, &LineInbox::ready, this,
                                     stxlib::Duration::milliseconds(timeout_milliseconds)) ==
                   stxlib::WaitResult::timed_out) {
            return DoorWait::timed_out;
        }
        if (interrupted_) {
            return DoorWait::interrupted;
        }
        if (lines_.empty()) {
            return DoorWait::ended;
        }
        line = std::move(lines_.front());
        lines_.pop_front();
        // Room again: the streams held back go on.
        resumed.swap(held_);
        loop = loop_;
    }
    for (const stxlib::io::StreamId stream : resumed) {
        (*loop).resume(stream);
    }
    return result;
}

} // namespace gui_forms::automation

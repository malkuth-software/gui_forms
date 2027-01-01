// The fail-fast boundary's reporter and parts. See fail_fast.hpp.

#include "../collections/array.hpp"
#include "fail_fast.hpp"
#include "failure_snapshot.hpp"

#include "../diagnostics/shadow_frames/shadow_frame_records.hpp"
#include "../../platform/stxlib_bridge.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <stxlib/casts.hpp>
#include <stxlib/fail_fast.hpp>
#include <stxlib/images.hpp>
#include <stxlib/result.hpp>
#include <stxlib/shadow.hpp>
#include <stxlib/stack_trace.hpp>
#include <stxlib/text_view.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gui_forms::detail {
namespace {

// At most this many frames of the current stack are printed; the report
// must stay readable. STXlib's walk takes at most 32 on Windows
// (stxlib/stack_trace.hpp).
constexpr std::size_t maximum_stack_frames = 48U;
static_assert(maximum_stack_frames <= stxlib::maximum_stack_trace_addresses);

// The rooms describe_address copies an image's and a symbol's names into.
// A longer name is cut (and ReportLine cuts the line at its 1024 bytes).
constexpr std::size_t image_name_capacity = 512U;
constexpr std::size_t symbol_name_capacity = 256U;

// What a code address in the report is: a return address from a stack walk,
// which points just past its call (so the call's own function and image are
// found at the byte before it), or an exact address, such as the borrow
// report's creation site.
enum class CodeAddressKind : unsigned char {
    return_address,
    exact,
};

// The calling thread's copy of the whole what() of the exception a
// fail-fast gate classified (or of fail_fast's message), which the
// ErrorRecord's 200 bytes could not hold. Written inside the gate's handler
// and read by the reporter, which STXlib calls next on the same thread;
// pending says the copy belongs to the record being reported.
struct FailFastMessage final {
    bool pending = false;
    std::uint32_t size = 0U;
    std::array<char, failure_snapshot_message_capacity> text{};
};

thread_local FailFastMessage fail_fast_message;

// The leading bytes of text that fit in capacity and end on a whole UTF-8
// sequence.
std::size_t whole_prefix(const std::string_view text, const std::size_t capacity) noexcept {
    if (text.size() <= capacity) {
        return text.size();
    }
    std::size_t size = capacity;
    // Back up over continuation bytes to the lead byte of the cut sequence.
    while (size > 0U && (static_cast<unsigned char>(text[size]) & 0xC0U) == 0x80U) {
        --size;
    }
    return size;
}

void keep_fail_fast_message(const std::string_view text) noexcept {
    FailFastMessage& message = fail_fast_message;
    const std::size_t size = whole_prefix(text, message.text.size());
    if (size != 0U) {
        std::memcpy(message.text.data(), text.data(), size);
    }
    message.size = static_cast<std::uint32_t>(size);
    message.pending = true;
}

// The message of the record being reported: the classifier's whole copy
// when pending, else the record's. Borrows the thread's copy or record.
std::string_view take_fail_fast_message(const stxlib::ErrorRecord& record GUI_FORMS_LIFETIMEBOUND) noexcept {
    FailFastMessage& message = fail_fast_message;
    if (message.pending) {
        message.pending = false;
        const std::string_view kept(message.text.data(), message.size);
        return kept;
    }
    const std::string_view view = platform::standard_text(record.message());
    return view;
}

// STXlib's classifier hook: keeps the standard classification (returns
// false) and copies the whole text.
bool classify_fail_fast_exception(void* const context, stxlib::ExceptionClass& decided) noexcept {
    static_cast<void>(context);
    static_cast<void>(decided);
    try {
        throw;
    } catch (const std::exception& error) {
        keep_fail_fast_message(error.what());
    } catch (...) {
        keep_fail_fast_message("an exception not derived from std::exception");
    }
    return false;
}

// One line of the report, built in fixed storage and written whole with one
// raw host write (stxlib::write_fail_fast_report: write(2) on descriptor 2,
// WriteFile on the error handle), so another thread's text never comes
// between its pieces, and no lock is taken: no STXlib console lock, no C
// stream lock or flush, no iostream. The report must finish whatever
// another thread holds. Numbers are formatted here, not by snprintf (which
// may take the locale's lock). Text past the capacity is cut at a whole
// UTF-8 sequence.
class ReportLine final {
public:
    void append(const std::string_view text) noexcept {
        const std::size_t room = line_capacity - size_;
        const std::size_t taken = whole_prefix(text, room);
        if (taken != 0U) {
            std::memcpy(text_.data() + size_, text.data(), taken);
        }
        size_ += taken;
    }

    void append_number(const std::uint64_t value) noexcept {
        std::array<char, 24U> digits{};
        std::size_t first = digits.size();
        std::uint64_t left = value;
        do {
            first = first - 1U;
            digits[first] = static_cast<char>('0' + static_cast<std::int32_t>(left % 10U));
            left = left / 10U;
        } while (left != 0U);
        append(std::string_view(digits.data() + first, digits.size() - first));
    }

    // "0x" and lower-case hexadecimal digits, as "%llx" printed them.
    void append_hex(const std::uint64_t value) noexcept {
        constexpr std::string_view hex_digits = "0123456789abcdef";
        std::array<char, 24U> digits{};
        std::size_t first = digits.size();
        std::uint64_t left = value;
        do {
            first = first - 1U;
            digits[first] = hex_digits[static_cast<std::size_t>(left & 0xFU)];
            left = left >> 4U;
        } while (left != 0U);
        append("0x");
        append(std::string_view(digits.data() + first, digits.size() - first));
    }

    // Writes the line and its newline in one write; a failed write is
    // ignored (the process is ending and has nowhere else to report it).
    void write() noexcept {
        const std::string_view view(text_.data(), size_);
        const stxlib::TextView valid = well_formed_text(view);
        if (valid.count() == size_) {
            text_[size_] = '\n';
            const stxlib::TextView line = well_formed_text(std::string_view(text_.data(), size_ + 1U));
            stxlib::write_fail_fast_report(line);
            return;
        }
        stxlib::write_fail_fast_report(valid);
        stxlib::write_fail_fast_report("\n");
    }

    // Writes the text without a newline.
    void write_partial() const noexcept {
        const std::string_view view(text_.data(), size_);
        stxlib::write_fail_fast_report(well_formed_text(view));
    }

private:
    // The line's text; one byte more holds its newline.
    static constexpr std::size_t line_capacity = 1024U;
    std::array<char, line_capacity + 1U> text_{};
    std::size_t size_ = 0U;
};

// One code address as image+offset (and symbol), appended to line, as
// STXlib's describe_address finds them (dladdr on POSIX hosts, the module
// and its exports on Windows; it allocates nothing, so the reporter may
// call it). The offset printed is the address's own, so a symbolizer reads
// it as before; a return address is looked up one byte back. An address no
// image holds, or a host without address lookup, prints the bare address.
// The address is an integer throughout (a captured frame is one already);
// it is never a pointer again (STXC B1).
void append_code_address(ReportLine& line, const stxlib::uptr value, const CodeAddressKind kind) noexcept {
    if (value == 0U) {
        line.append("unknown");
        return;
    }
    stxlib::uptr looked_up = value;
    if (kind == CodeAddressKind::return_address) {
        looked_up = value - 1U;
    }
    stx::Array<char, image_name_capacity> image_room{};
    stx::Array<char, symbol_name_capacity> symbol_room{};
    const stxlib::MutableView<char> image_view(image_room.data(), image_room.size());
    const stxlib::MutableView<char> symbol_view(symbol_room.data(), symbol_room.size());
    const stxlib::OperationResult<stxlib::AddressDescription> described =
        stxlib::describe_address(looked_up, image_view, symbol_view);
    if (!described.succeeded()) {
        line.append_hex(static_cast<std::uint64_t>(value));
        return;
    }
    const stxlib::AddressDescription& description = *described.value();
    const std::string_view image(description.image_name.data(), description.image_name.count());
    const stxlib::uptr offset = value - description.image_base;
    line.append(image.empty() ? std::string_view("?") : image);
    line.append("+");
    line.append_hex(static_cast<std::uint64_t>(offset));
    if (description.symbol_name.count() != 0U) {
        const std::string_view symbol(description.symbol_name.data(), description.symbol_name.count());
        line.append(" (");
        line.append(symbol);
        line.append(")");
    }
}

// The current stack, one line per frame, through STXlib's walk (the one
// the shadow records use); a host that cannot walk says so in one line.
void write_stack() noexcept {
    std::array<stxlib::uptr, maximum_stack_frames> frames{};
    const stxlib::MutableView<stxlib::uptr> frame_room(frames.data(), frames.size());
    const stxlib::usize count = stxlib::capture_stack_trace(frame_room);
    if (count == 0U) {
        ReportLine line;
        line.append("  (no stack on this platform)");
        line.write();
        return;
    }
    for (stxlib::usize index = 0U; index < count; ++index) {
        ReportLine line;
        line.append("  #");
        line.append_number(static_cast<std::uint64_t>(index));
        line.append(" ");
        append_code_address(line, frames[index], CodeAddressKind::return_address);
        line.write();
    }
}

// The snapshot's shadow frames, outermost first, one line each: the kind's
// number, the C ABI function for a library call, the subject, the name and
// the sequence.
void write_shadow_frames(const FailureSnapshot& snapshot) noexcept {
    ReportLine heading;
    heading.append("GUI.Forms: shadow frames (");
    heading.append_number(snapshot.depth);
    heading.append(" open, ");
    heading.append_number(snapshot.frame_count);
    heading.append(" recorded):");
    heading.write();
    if (snapshot.frames_lost_at_park) {
        ReportLine lost;
        lost.append("GUI.Forms: frames lost at park: the parked failure kept no copy; these are what the thread "
                    "still held");
        lost.write();
    }
    for (std::uint32_t index = 0U; index < snapshot.frame_count; ++index) {
        const ShadowFrame& frame = snapshot.frames[index];
        ReportLine line;
        line.append("  #");
        line.append_number(index);
        line.append(" kind ");
        line.append_number(static_cast<std::uint64_t>(frame.kind));
        if (frame.kind == ShadowFrameKind::library_call) {
            line.append(" table ");
            line.append_number(frame.interface_id);
            line.append(" slot ");
            line.append_number(frame.function_index);
        }
        line.append(" ");
        line.append(frame.subject.view());
        line.append(" ");
        line.append(frame.name.view());
        line.append(" ");
        line.append_number(frame.sequence);
        line.write();
    }
}

// The record's kind, code and foreign code, and in a development build the
// exception's type.
void write_record_facts(const stxlib::ErrorRecord& record) noexcept {
    ReportLine facts;
    facts.append("GUI.Forms: record: ");
    facts.append(platform::standard_text(stxlib::error_kind_name(record.kind())));
    if (record.code() != 0U) {
        facts.append(" code ");
        facts.append_number(record.code());
    }
    const stxlib::ForeignCode foreign = record.foreign();
    if (foreign.present()) {
        facts.append(" foreign ");
        facts.append_number(static_cast<std::uint64_t>(foreign.family()));
        facts.append(" ");
        facts.append_number(static_cast<std::uint64_t>(foreign.value()));
    }
    facts.append(" sequence ");
    facts.append_number(record.sequence());
    facts.write();

    stx::Array<char, stxlib::exception_type_display_capacity> type_storage{};
    const stxlib::MutableView<char> type_output = platform::stxlib_mutable_view(std::span<char>(type_storage));
    const stxlib::TextView type = stxlib::exception_type_for_display(record, type_output);
    if (!type.empty()) {
        ReportLine line;
        line.append("GUI.Forms: exception type: ");
        line.append(platform::standard_text(type));
        line.write();
    }
}

// The native trace at the throw, which STXlib keeps in a development build.
void write_throw_trace(const stxlib::ErrorRecord& record) noexcept {
    if (!record.shadow().present()) {
        return;
    }
    std::array<stxlib::uptr, stxlib::shadow_trace_capacity> trace{};
    const stxlib::MutableView<stxlib::ShadowFrameRecord> no_frames{};
    const stxlib::MutableView<stxlib::uptr> trace_view = platform::stxlib_mutable_view(trace);
    const stxlib::OperationResult<stxlib::ShadowSummary> read = stxlib::read_shadow(record.shadow(), no_frames, trace_view);
    if (!read.succeeded()) {
        return;
    }
    const std::size_t count = (*read.value()).trace_count < trace.size() ? (*read.value()).trace_count : trace.size();
    if (count == 0U) {
        return;
    }
    ReportLine heading;
    heading.append("GUI.Forms: trace at the throw:");
    heading.write();
    for (std::size_t index = 0U; index < count; ++index) {
        ReportLine line;
        line.append("  #");
        line.append_number(static_cast<std::uint64_t>(index));
        line.append(" ");
        append_code_address(line, trace[index], CodeAddressKind::return_address);
        line.write();
    }
}

// GUI.Forms' fail-fast reporter (STXlib calls it, then ends the process):
// the snapshot first, so a dump holds it, then the whole record.
void report_fail_fast(void* const context, const stxlib::ErrorRecord& record) noexcept {
    static_cast<void>(context);
    const std::string_view site = platform::standard_text(record.operation().name());
    const std::string_view message = take_fail_fast_message(record);
    const FailureBoundary boundary{site, failure_native_exception_status, 0U, 0U};
    if (record.shadow().present()) {
        record_failure_snapshot(boundary, message, record);
    } else {
        // No shadow record (fail_fast without an exception, or a build that
        // keeps none): the frames open now.
        record_failure_snapshot(boundary, message);
    }
    ReportLine heading;
    heading.append("GUI.Forms: fatal exception at ");
    heading.append(site);
    heading.append(": ");
    heading.append(message);
    heading.write();
    write_record_facts(record);
    write_shadow_frames(thread_failure_snapshot());
    write_throw_trace(record);
    ReportLine stack_heading;
    stack_heading.append("GUI.Forms: stack:");
    stack_heading.write();
    write_stack();
}

// Installs the reporter; run once, by the static below.
bool install_reporter() noexcept {
    const stxlib::FailFastReporter reporter{&report_fail_fast, nullptr};
    const stxlib::OperationStatus installed = stxlib::install_fail_fast_reporter(reporter);
    // already_exists: another reporter was installed first and stays.
    const bool ours = installed.succeeded();
    return ours;
}

} // namespace

const stxlib::ExceptionClassifier fail_fast_classifier{&classify_fail_fast_exception, nullptr};

void ensure_fail_fast_reporter() noexcept {
    // A function-local static: initialised once, by the first caller, with
    // concurrent callers waiting ([stmt.dcl]).
    static const bool installed = install_reporter();
    static_cast<void>(installed);
}

namespace {

// A gate site as STXlib's operation. stxlib::Operation is made only from a
// string literal (its constructor is consteval), and so is GateSite (its own
// consteval constructor), so the bytes the record keeps live as long as the
// process. Operation is one TextView and nothing else: the site's
// well-formed text (cut at its last whole UTF-8 sequence, never copied) is
// its value bit for bit. This is the one place GateSite becomes an
// Operation; public headers name no STXlib type (fail_fast_gate.hpp).
stxlib::Operation operation_of(const GateSite site) noexcept {
    static_assert(sizeof(stxlib::Operation) == sizeof(stxlib::TextView));
    static_assert(std::is_trivially_copyable_v<stxlib::Operation> && std::is_trivially_copyable_v<stxlib::TextView>);
    const stxlib::TextView name = well_formed_text(site.name());
    const stxlib::Operation operation = std::bit_cast<stxlib::Operation>(name);
    return operation;
}

// A refusal a refusing gate took on this thread and its turn has not yet
// taken (note_memory_refused, take_memory_refused).
thread_local bool memory_refused_on_thread = false;

// Whether this thread runs turns that take refusals: set by its first
// take. Every turn takes before the work it runs (a note made before it is
// not its own, refused_while, HostSession::admit_refusing), so a gate under
// a turn always finds it set. A thread that has never taken (a worker under
// an event's handler or a delegate's target) has no turn to recover in.
thread_local bool takes_refusals_on_thread = false;

// Whether a refusal on a thread without a turn has been said (once per
// process, as the frames a refusal drops are said).
std::atomic<bool> threadless_refusal_said{false};

// Says a refusal no turn will take, once: the work was dropped and nothing
// else recovers, so the line is all that is left of it. Never silent.
void say_threadless_refusal() noexcept {
    if (threadless_refusal_said.exchange(true, std::memory_order_relaxed)) {
        return;
    }
    ReportLine line;
    line.append("GUI.Forms: memory refused (std::bad_alloc) on a thread without a turn; "
                "the call's work was dropped (said once)");
    line.write();
}

} // namespace

void note_memory_refused() noexcept {
    memory_refused_on_thread = true;
    if (!takes_refusals_on_thread) {
        say_threadless_refusal();
    }
}

bool take_memory_refused() noexcept {
    takes_refusals_on_thread = true;
    const bool noted = std::exchange(memory_refused_on_thread, false);
    return noted;
}

void fail_fast_at_gate(const GateSite site) noexcept {
    // Named first, in one raw write, before the record or the reporter can
    // fail: a stop that ends the process with nothing else printed (a
    // Windows __fastfail, STATUS_STACK_BUFFER_OVERRUN) still says where.
    ReportLine named;
    named.append("GUI.Forms: fail-fast at gate ");
    named.append(site.name());
    named.write();
    ensure_fail_fast_reporter();
    // What stxlib::invoke_callback_classified does in its handler: the
    // record (a thread cancellation fails fast inside), then the stop.
    const stxlib::ErrorRecord record =
        stxlib::detail::record_current_exception_classified(operation_of(site), fail_fast_classifier);
    stxlib::fail_fast(record);
}


void fail_fast_nested_emissions() noexcept {
    gui_forms::fail_fast("event.emit",
                         "an event emission nested past maximum_nested_event_emissions on its thread: a handler "
                         "loop, or a chain of handlers raising events that deep; its handlers would not run");
}

void write_fail_fast_stack() noexcept {
    write_stack();
}

void write_fail_fast_text(const std::string_view text) noexcept {
    ReportLine line;
    line.append(text);
    line.write_partial();
}

void write_fail_fast_number(const std::uint64_t value) noexcept {
    ReportLine line;
    line.append_number(value);
    line.write_partial();
}

void write_code_address(const void* address) noexcept {
    ReportLine line;
    append_code_address(line, stxlib::address_value(address), CodeAddressKind::exact);
    line.write_partial();
}

} // namespace gui_forms::detail

namespace gui_forms {

void fail_fast(const stxlib::Operation site, const std::string_view message) noexcept {
    // Named first, as at a gate (fail_fast_at_gate).
    detail::ReportLine named;
    named.append("GUI.Forms: fail-fast: ");
    named.append(message);
    named.write();
    detail::ensure_fail_fast_reporter();
    detail::keep_fail_fast_message(message);
    const stxlib::ErrorDetail failure{.message = detail::well_formed_text(message)};
    const stxlib::ErrorRecord record = stxlib::ErrorRecord::make(stxlib::ErrorKind::internal_failure, site, failure);
    stxlib::fail_fast(record);
}

} // namespace gui_forms

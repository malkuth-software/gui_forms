// A client's failure inside a callback. See abi_callback_failure.hpp.

#include "abi_callback_failure.hpp"

#include "../../../core/allocation/process_scope/process_lock.hpp"
#include "../../../core/diagnostics/shadow_frames/shadow_frame_records.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "../../../platform/stxlib_bridge.hpp"

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <stxlib/fail_fast.hpp>
#include <stxlib/gate.hpp>
#include <stxlib/stack_trace.hpp>
#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>

#include <algorithm>
#include <cstring>
#include <new>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::abi1 {
namespace {

// The 1.13 size of gf_callback_failure: a client passes at least this much.
constexpr std::uint32_t callback_failure_size_1_13 = 72U;
static_assert(sizeof(gf_callback_failure) == callback_failure_size_1_13);
static_assert(std::is_trivially_destructible_v<HeldFailure>);

// What one thread is doing: the library call it is inside, the client
// callback it runs, the home of its failures without a call, and the failure
// its last library call returned. Trivially destructible (owner rule 2).
struct ThreadCalls final {
    WaitingCall* call = nullptr;
    CurrentCallback* callback = nullptr;
    FailureHome* home = nullptr;
    HeldFailure returned{};
    // A client's drop runs: no failure is taken meanwhile.
    bool dropping = false;
};
static_assert(std::is_trivially_destructible_v<ThreadCalls>);

constinit thread_local ThreadCalls thread_calls{};

// ---------------------------------------------------------------------------
// Reports.

constexpr std::size_t report_type_capacity = 256U;
constexpr std::size_t report_address_capacity = 48U;

// A bounded text of a report, cut on a whole UTF-8 sequence.
template <std::size_t Capacity>
struct ReportText final {
    std::uint32_t size = 0U;
    std::array<char, Capacity> bytes{};

    void assign(const std::string_view text) noexcept {
        const std::size_t length = utf8_prefix_length(text, Capacity);
        if (length != 0U) {
            std::memcpy(bytes.data(), text.data(), length);
        }
        size = static_cast<std::uint32_t>(length);
    }
    [[nodiscard]] std::string_view view() const noexcept { return std::string_view(bytes.data(), size); }
};

// What callback_failed recorded of one failure. The strings and addresses
// are stored as they are and formatted only when the report is written.
struct ReportRecord final {
    std::uint64_t number = 0U;
    bool has_call = false;
    SlotIdentity call{};
    // Later failures the same call dropped.
    std::uint32_t dropped = 0U;
    ReportText<report_type_capacity> type{};
    ReportText<failure_message_capacity> message{};
    ReportText<callback_text_capacity> subject{};
    ReportText<callback_text_capacity> name{};
    std::uint32_t address_count = 0U;
    std::array<stxlib::uptr, report_address_capacity> addresses{};
};

// One place of the ring. `busy` is held for a copy in or out, never across a
// call into other code, so nobody waits for long; a writer that finds it
// busy leaves its report unkept rather than wait (an audio thread may be the
// writer).
struct ReportPlace final {
    std::atomic<bool> busy{false};
    ReportRecord record{};
};

// The reports kept: the last eight.
constexpr std::size_t report_places = 8U;
constinit std::array<ReportPlace, report_places> reports{};
constinit std::atomic<std::uint64_t> last_report{0U};

// Holds one place for a copy, when it was free.
class ReportClaim final {
public:
    explicit ReportClaim(ReportPlace& place) noexcept
        : place_(place), held_(!place.busy.exchange(true, std::memory_order_acquire)) {}
    ~ReportClaim() {
        if (held_) {
            place_.busy.store(false, std::memory_order_release);
        }
    }
    ReportClaim(const ReportClaim&) = delete;
    ReportClaim& operator=(const ReportClaim&) = delete;
    [[nodiscard]] bool held() const noexcept { return held_; }

private:
    ReportPlace& place_;
    bool held_;
};

ReportPlace& report_place(const std::uint64_t number) noexcept {
    ReportPlace& place = reports[static_cast<std::size_t>(number % report_places)];
    return place;
}

// Copies report `number` out; false when it was never made, was replaced, or
// is being written.
bool read_report(const std::uint64_t number, ReportRecord& record) noexcept {
    if (number == 0U) {
        return false;
    }
    ReportPlace& place = report_place(number);
    const ReportClaim claim(place);
    if (!claim.held() || place.record.number != number) {
        return false;
    }
    record = place.record;
    return true;
}

bool report_kept(const std::uint64_t number) noexcept {
    if (number == 0U) {
        return false;
    }
    ReportPlace& place = report_place(number);
    const ReportClaim claim(place);
    const bool kept = claim.held() && place.record.number == number;
    return kept;
}

void count_dropped(const std::uint64_t number) noexcept {
    if (number == 0U) {
        return;
    }
    ReportPlace& place = report_place(number);
    const ReportClaim claim(place);
    if (claim.held() && place.record.number == number) {
        place.record.dropped += 1U;
    }
}

std::string_view lent_text(const gf_utf8_view view) noexcept {
    if (view.data == nullptr) {
        return std::string_view{};
    }
    const std::string_view text(view.data, static_cast<std::size_t>(view.size));
    return text;
}

// Records a failure as a new report and returns its number. The stack is the
// callback's: the exception has been caught, so its throw is no longer on it.
std::uint64_t make_report(const gf_callback_failure& failure, const CurrentCallback* const callback,
                          const WaitingCall* const call) noexcept {
    const std::uint64_t number = last_report.fetch_add(1U, std::memory_order_relaxed) + 1U;
    std::array<stxlib::uptr, report_address_capacity> addresses{};
    const stxlib::usize captured = stxlib::capture_stack_trace(platform::stxlib_mutable_view(addresses));
    ReportPlace& place = report_place(number);
    const ReportClaim claim(place);
    if (!claim.held()) {
        return number;
    }
    ReportRecord& record = place.record;
    record.number = number;
    record.has_call = call != nullptr;
    record.call = call != nullptr ? (*call).slot() : SlotIdentity{};
    record.dropped = 0U;
    record.type.assign(lent_text(failure.type));
    record.message.assign(lent_text(failure.message));
    record.subject.assign(callback != nullptr ? (*callback).subject() : std::string_view("audio stream"));
    record.name.assign(callback != nullptr ? (*callback).name() : std::string_view{});
    record.address_count = static_cast<std::uint32_t>(captured);
    record.addresses = addresses;
    return number;
}

// ---------------------------------------------------------------------------
// Homes.

// The homes that keep a failure now.
constinit std::atomic<std::uint32_t> kept_homes{0U};

struct ComponentHome final {
    // The component's address, compared only while `component` is alive, so
    // no reference is taken (its last one could otherwise end under the
    // lock) and a reused address never matches.
    const Component* key = nullptr;
    std::weak_ptr<Component> component;
    std::shared_ptr<FailureHome> home;
};

struct ComponentHomes final {
    stxlib::Mutex mutex;
    std::vector<ComponentHome> homes;
};

using HeldComponentHomes = gui_forms::detail::ProcessStatic<ComponentHomes>;
static_assert(std::is_trivially_destructible_v<HeldComponentHomes>);

ComponentHomes& component_homes() noexcept {
    // Never destroyed: a content thread may outlast the exit's destructors.
    static const HeldComponentHomes held{};
    return held.get();
}

// The streams' places, newest first; pushed, never removed.
constinit std::atomic<StreamHome*> stream_homes{nullptr};

// The place of the audio stream whose callback runs on this thread, or null.
FailureHome* calling_stream_home() noexcept {
    StreamHome* stream = stream_homes.load(std::memory_order_acquire);
    if (stream == nullptr) {
        return nullptr;
    }
    const std::uint64_t thread = stxlib::current_thread().value();
    while (stream != nullptr) {
        if ((*stream).process_thread.load(std::memory_order_acquire) == thread ||
            (*stream).notice_thread.load(std::memory_order_acquire) == thread) {
            return &(*stream).home;
        }
        stream = (*stream).next;
    }
    return nullptr;
}

// Where a failure reported now would go; every member null for nowhere.
struct FailurePlace final {
    CurrentCallback* callback = nullptr;
    WaitingCall* call = nullptr;
    FailureHome* home = nullptr;
};

FailurePlace failure_place() noexcept {
    FailurePlace place{};
    const ThreadCalls& calls = thread_calls;
    if (calls.dropping) {
        return place;
    }
    // The running callback is the caller's only when no library call has
    // been entered since it began: inside one, the client is not running,
    // unless that call's device runs a stream's callback here.
    if (calls.callback != nullptr && (*calls.callback).waiting() == calls.call) {
        place.callback = calls.callback;
        place.call = calls.call;
        place.home = calls.call == nullptr ? calls.home : nullptr;
        return place;
    }
    place.home = calling_stream_home();
    return place;
}

// The callback gate's target for a client's drop.
struct DropCall final {
    void (GF_CALL* drop)(void* exception);

    void operator()(void*& exception) const { drop(exception); }
};

} // namespace

HeldFailure move_failure(HeldFailure& held) noexcept {
    const HeldFailure moved = held;
    held = HeldFailure{};
    return moved;
}

void drop_failure(HeldFailure& held) noexcept {
    if (!held.held()) {
        return;
    }
    const HeldFailure ended = move_failure(held);
    ThreadCalls& calls = thread_calls;
    const bool nested = calls.dropping;
    calls.dropping = true;
    detail::ensure_fail_fast_reporter();
    const DropCall call{ended.drop};
    void* exception = ended.exception;
    const stxlib::GateFrame gate{.operation = "gui_forms.failure_drop"};
    stxlib::invoke_callback_classified(detail::fail_fast_classifier, gate, call, exception);
    calls.dropping = nested;
}

// ---------------------------------------------------------------------------
// Calls and callbacks.

WaitingCall::WaitingCall(const SlotIdentity slot) noexcept : slot_(slot) {
    ThreadCalls& calls = thread_calls;
    if (calls.returned.held()) {
        drop_failure(calls.returned);
    }
    outer_ = calls.call;
    calls.call = this;
}

WaitingCall::~WaitingCall() {
    if (under_way_) {
        leave();
    }
    drop_failure(failure_);
}

void WaitingCall::leave() noexcept {
    under_way_ = false;
    thread_calls.call = outer_;
}

gf_status WaitingCall::finish(const gf_status status) noexcept {
    leave();
    ThreadCalls& calls = thread_calls;
    // A call one of this call's callbacks made may have left a failure its
    // client did not take: that call is no longer the last.
    if (calls.returned.held()) {
        drop_failure(calls.returned);
    }
    if (!failure_.held()) {
        return status;
    }
    calls.returned = move_failure(failure_);
    if (status != GF_STATUS_OK) {
        return status;
    }
    const FailureText text = describe_failure("a callback this call ran reported a failure", calls.returned.report);
    const gf_status reported = fail(GF_STATUS_CALLBACK_FAILED, slot_, text.view());
    return reported;
}

void WaitingCall::keep(HeldFailure failure) noexcept {
    if (failure_.held()) {
        count_dropped(failure_.report);
        drop_failure(failure);
        return;
    }
    failure_ = failure;
}

void WaitingCall::end_with(const End end, void* const context) noexcept {
    end_ = end;
    end_context_ = context;
}

void WaitingCall::end_loop() const noexcept {
    if (end_ != nullptr) {
        end_(end_context_);
    }
}

WaitingCall* waiting_call() noexcept {
    WaitingCall* const call = thread_calls.call;
    return call;
}

bool event_loop_failed() noexcept {
    const WaitingCall* call = thread_calls.call;
    while (call != nullptr) {
        if ((*call).event_loop() && (*call).failed()) {
            return true;
        }
        call = (*call).outer();
    }
    return false;
}

CurrentCallback::CurrentCallback(const std::string_view subject, const std::string_view name) noexcept {
    ThreadCalls& calls = thread_calls;
    outer_ = calls.callback;
    waiting_ = calls.call;
    const std::size_t subject_size = utf8_prefix_length(subject, callback_text_capacity);
    const std::size_t name_size = utf8_prefix_length(name, callback_text_capacity);
    if (subject_size != 0U) {
        std::memcpy(subject_.data(), subject.data(), subject_size);
    }
    if (name_size != 0U) {
        std::memcpy(name_.data(), name.data(), name_size);
    }
    subject_size_ = static_cast<std::uint8_t>(subject_size);
    name_size_ = static_cast<std::uint8_t>(name_size);
    calls.callback = this;
}

CurrentCallback::~CurrentCallback() {
    thread_calls.callback = outer_;
}

std::string_view CurrentCallback::subject() const noexcept {
    const std::string_view text(subject_.data(), subject_size_);
    return text;
}

std::string_view CurrentCallback::name() const noexcept {
    const std::string_view text(name_.data(), name_size_);
    return text;
}

void CurrentCallback::returned() const noexcept {
    if (failed_ && waiting_ != nullptr) {
        (*waiting_).end_loop();
    }
}

// ---------------------------------------------------------------------------
// Homes.

FailureHome::~FailureHome() {
    HeldFailure left = take();
    drop_failure(left);
}

void FailureHome::keep(HeldFailure failure) noexcept {
    State expected = State::empty;
    if (!state_.compare_exchange_strong(expected, State::changing, std::memory_order_acquire)) {
        count_dropped(report());
        drop_failure(failure);
        return;
    }
    failure_ = failure;
    report_.store(failure.report, std::memory_order_release);
    failed_.store(true, std::memory_order_release);
    state_.store(State::kept, std::memory_order_release);
    kept_homes.fetch_add(1U, std::memory_order_release);
}

HeldFailure FailureHome::take() noexcept {
    State expected = State::kept;
    if (!state_.compare_exchange_strong(expected, State::changing, std::memory_order_acquire)) {
        return HeldFailure{};
    }
    const HeldFailure taken = move_failure(failure_);
    state_.store(State::empty, std::memory_order_release);
    kept_homes.fetch_sub(1U, std::memory_order_release);
    return taken;
}

void FailureHome::reset() noexcept {
    HeldFailure left = take();
    drop_failure(left);
    failed_.store(false, std::memory_order_release);
    report_.store(0U, std::memory_order_release);
}

bool FailureHome::kept() const noexcept {
    const bool holds = state_.load(std::memory_order_acquire) == State::kept;
    return holds;
}

ThreadHomeScope::ThreadHomeScope(FailureHome& home) noexcept : previous_(thread_calls.home) {
    thread_calls.home = &home;
}

ThreadHomeScope::~ThreadHomeScope() {
    thread_calls.home = previous_;
}

namespace {

// A home only the list holds, with no failure in it: its content has gone.
bool finished_home(const ComponentHome& entry) noexcept {
    const bool finished = entry.home.use_count() == 1 && !(*entry.home).kept();
    return finished;
}

} // namespace

std::shared_ptr<FailureHome> make_component_home(const std::shared_ptr<Component>& component) {
    ComponentHomes& known = component_homes();
    // The homes outlive any run, so they and their list are the process's.
    const detail::ProcessLock lock(known.mutex);
    std::shared_ptr<FailureHome> made = detail::make_library_shared<FailureHome>();
    // Finished homes leave here, so the list holds the contents alive now
    // and the failures not delivered yet.
    std::erase_if(known.homes, &finished_home);
    known.homes.push_back(ComponentHome{component.get(), component, made});
    return made;
}

bool any_failure_kept() noexcept {
    const bool any = kept_homes.load(std::memory_order_relaxed) != 0U;
    return any;
}

void deliver_failure(FailureHome& home) noexcept {
    WaitingCall* const call = waiting_call();
    if (call == nullptr) {
        return;
    }
    const HeldFailure taken = home.take();
    if (taken.held()) {
        (*call).keep(taken);
    }
}

namespace {

// The next failure kept for `component`, or, with null, for a component that
// is gone. The caller keeps it after the lock is left: keeping may drop one,
// which calls the client.
HeldFailure next_component_failure(const Component* const component) noexcept {
    ComponentHomes& known = component_homes();
    const detail::ProcessLock lock(known.mutex);
    for (const ComponentHome& entry : known.homes) {
        const bool ended = entry.component.expired();
        const bool matches = component == nullptr ? ended : !ended && entry.key == component;
        if (!matches) {
            continue;
        }
        const HeldFailure taken = (*entry.home).take();
        if (taken.held()) {
            return taken;
        }
    }
    return HeldFailure{};
}

void deliver_homes_of(const Component* const component) noexcept {
    WaitingCall* const call = waiting_call();
    if (call == nullptr || !any_failure_kept()) {
        return;
    }
    HeldFailure taken = next_component_failure(component);
    while (taken.held()) {
        (*call).keep(taken);
        taken = next_component_failure(component);
    }
}

} // namespace

void deliver_component_failures(const Component* const component) noexcept {
    if (component != nullptr) {
        deliver_homes_of(component);
    }
}

void deliver_ended_failures() noexcept {
    deliver_homes_of(nullptr);
}

StreamHome* open_stream_home() {
    StreamHome* free = stream_homes.load(std::memory_order_acquire);
    while (free != nullptr) {
        if (!(*free).in_use.exchange(true, std::memory_order_acq_rel)) {
            return free;
        }
        free = (*free).next;
    }
    // The list keeps it for the process: a place is reused, never freed.
    const detail::ProcessMemoryScope process_scope{};
    std::unique_ptr<StreamHome> built = std::make_unique<StreamHome>();
    StreamHome* const made = built.release();
    (*made).in_use.store(true, std::memory_order_relaxed);
    (*made).next = stream_homes.load(std::memory_order_relaxed);
    bool listed = false;
    while (!listed) {
        listed = stream_homes.compare_exchange_weak((*made).next, made, std::memory_order_release,
                                                    std::memory_order_relaxed);
    }
    return made;
}

void close_stream_home(StreamHome& stream) noexcept {
    stream.home.reset();
    stream.in_use.store(false, std::memory_order_release);
}

StreamCallbackScope::StreamCallbackScope(std::atomic<std::uint64_t>& thread) noexcept
    : thread_(thread), previous_(thread.load(std::memory_order_relaxed)) {
    thread_.store(stxlib::current_thread().value(), std::memory_order_release);
}

StreamCallbackScope::~StreamCallbackScope() {
    thread_.store(previous_, std::memory_order_release);
}

// ---------------------------------------------------------------------------
// The report's text.

void FailureText::append(const std::string_view text) noexcept {
    const std::size_t length = utf8_prefix_length(text, bytes.size() - size);
    const std::span<char> left = std::span<char>(bytes).subspan(size);
    std::copy_n(text.begin(), length, left.begin());
    size += static_cast<std::uint32_t>(length);
}

FailureText describe_failure(const std::string_view lead, const std::uint64_t report) noexcept {
    FailureText text{};
    text.append(lead);
    ReportRecord record{};
    if (!read_report(report, record)) {
        return text;
    }
    if (record.type.size != 0U) {
        text.append(": ");
        text.append(record.type.view());
    }
    if (record.message.size != 0U) {
        text.append(": ");
        text.append(record.message.view());
    }
    return text;
}

namespace {

void write_text_part(const std::string_view text) noexcept {
    stxlib::write_fail_fast_report(detail::well_formed_text(text));
}

void write_number_part(const std::uint64_t value) noexcept {
    // The digits of 2^64 - 1, filled from the end.
    std::array<char, 20U> digits{};
    std::size_t first = digits.size();
    std::uint64_t left = value;
    do {
        first = first - 1U;
        digits[first] = static_cast<char>('0' + static_cast<int>(left % 10U));
        left = left / 10U;
    } while (left != 0U);
    std::string_view written(digits.data(), digits.size());
    written.remove_prefix(first);
    write_text_part(written);
}

void write_labelled(const std::string_view label, const std::string_view text) noexcept {
    if (text.empty()) {
        return;
    }
    write_text_part(label);
    write_text_part(text);
    write_text_part("\n");
}

} // namespace

// ---------------------------------------------------------------------------
// The dispatch table's functions.

gf_status keep_callback_failure(gf_callback_failure& failure) noexcept {
    if (failure.struct_size < callback_failure_size_1_13 || failure.reserved != 0U || failure.owner == nullptr ||
        failure.drop == nullptr) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    const FailurePlace place = failure_place();
    if (place.call == nullptr && place.home == nullptr) {
        return GF_STATUS_INVALID_STATE;
    }
    HeldFailure held{};
    held.owner = failure.owner;
    held.exception = failure.exception;
    held.drop = failure.drop;
    held.report =
        report_kept(failure.report) ? failure.report : make_report(failure, place.callback, place.call);
    failure.report = held.report;
    if (place.callback != nullptr) {
        (*place.callback).mark_failed();
    }
    if (place.call != nullptr) {
        (*place.call).keep(held);
    } else {
        (*place.home).keep(held);
    }
    return GF_STATUS_OK;
}

gf_status take_returned_failure(const void* const owner, void** const exception,
                                std::uint64_t* const report) noexcept {
    ThreadCalls& calls = thread_calls;
    if (!calls.returned.held() || calls.returned.owner != owner) {
        return GF_STATUS_NOT_FOUND;
    }
    const HeldFailure taken = move_failure(calls.returned);
    *exception = taken.exception;
    if (report != nullptr) {
        *report = taken.report;
    }
    return GF_STATUS_OK;
}

gf_status write_failure_report(const std::uint64_t report) noexcept {
    ReportRecord record{};
    if (!read_report(report, record)) {
        return GF_STATUS_NOT_FOUND;
    }
    write_text_part("GUI.Forms: a client's callback failed (report ");
    write_number_part(record.number);
    write_text_part(")\n");
    write_labelled("  exception: ", record.type.view());
    write_labelled("  message: ", record.message.view());
    write_labelled("  control: ", record.subject.view());
    write_labelled("  callback: ", record.name.view());
    if (record.has_call) {
        write_text_part("  returned by: table ");
        write_number_part(record.call.table_id);
        write_text_part(", function ");
        write_number_part(record.call.slot_index);
        write_text_part("\n");
    } else {
        write_text_part("  returned by: the next call about the object\n");
    }
    if (record.dropped != 0U) {
        write_text_part("  later failures dropped: ");
        write_number_part(record.dropped);
        write_text_part("\n");
    }
    if (record.address_count != 0U) {
        write_text_part("  stack where the callback reported it:\n");
        const std::span<const stxlib::uptr> addresses(record.addresses.data(), record.address_count);
        stxlib::write_stack_trace(platform::stxlib_view(addresses));
    }
    return GF_STATUS_OK;
}

gf_failure_route failure_route() noexcept {
    const FailurePlace place = failure_place();
    if (place.call != nullptr) {
        const gf_failure_route route =
            (*place.call).event_loop() ? GF_FAILURE_ROUTE_EVENT_LOOP : GF_FAILURE_ROUTE_CALL;
        return route;
    }
    const gf_failure_route route = place.home != nullptr ? GF_FAILURE_ROUTE_OBJECT : GF_FAILURE_ROUTE_NONE;
    return route;
}

} // namespace gui_forms::abi1

#pragma once

// A client's failure inside a callback, carried around the library's frames
// (gf_abi.h, "A callback's failure"; since 1.13). The client's wrapper
// catches its own exception at the callback's edge, gives it to
// callback_failed and returns, so nothing unwinds through the library. The
// failure waits here until the library call the client is inside returns
// GF_STATUS_CALLBACK_FAILED and the client takes it back.
//
// Where a failure waits:
// - in the WaitingCall of the innermost library call on the thread
//   (call_slot makes one per call);
// - in a FailureHome, when no library call is under way there: the content of
//   a sub-surface or a content program, an audio stream or a model tool. The
//   next call about that object moves it into its own WaitingCall;
// - in the thread's returned slot, from the call's return until the client
//   takes it or makes another library call.
//
// The exception is the client's and never looked at: it is an address, the
// function that drops it, and the address that names the module that made it.
// Every failure is given back or dropped exactly once, except one left in
// the returned slot by a thread that ends without another library call.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "abi_failure.hpp"

#include "gui_forms/c/gf_abi.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace gui_forms {
class Component;
} // namespace gui_forms

namespace gui_forms::abi1 {

// One client failure the library holds; empty when owner is null. Trivially
// destructible, since a thread's record holds one (owner rule 2): whoever
// holds it moves it on or calls drop_failure.
struct HeldFailure final {
    const void* owner = nullptr;
    void* exception = nullptr;
    void (GF_CALL* drop)(void* exception) = nullptr;
    std::uint64_t report = 0U;

    [[nodiscard]] bool held() const noexcept { return owner != nullptr; }
};

// Takes the failure out of `held`, leaving it empty.
[[nodiscard]] HeldFailure move_failure(HeldFailure& held) noexcept;

// Empties `held` and calls the client's drop once, behind the callback gate;
// nothing for an empty one. No lock may be held: drop is the client's code.
void drop_failure(HeldFailure& held) noexcept;

// One library call under way on this thread, on its stack (call_slot).
class WaitingCall final {
public:
    // What an event loop does at once when a callback it dispatched failed.
    using End = void (*)(void* context) noexcept;

    // Drops the failure the thread's last call returned, when nobody took it.
    explicit WaitingCall(SlotIdentity slot) noexcept;
    ~WaitingCall();
    WaitingCall(const WaitingCall&) = delete;
    WaitingCall& operator=(const WaitingCall&) = delete;

    // The call returns `status` to the client: its failure moves to the
    // thread's returned slot, and a success becomes
    // GF_STATUS_CALLBACK_FAILED with an error detail naming the exception.
    [[nodiscard]] gf_status finish(gf_status status) noexcept;

    // Keeps the call's first failure; drops a later one and counts it in the
    // first one's report.
    void keep(HeldFailure failure) noexcept;
    [[nodiscard]] bool failed() const noexcept { return failure_.held(); }

    // Makes the call an event loop, which ends on a failure instead of
    // running to its own end. end runs on this thread after the failing
    // callback has returned, once per failing callback; it must not throw.
    void end_with(End end, void* context) noexcept;
    [[nodiscard]] bool event_loop() const noexcept { return end_ != nullptr; }
    void end_loop() const noexcept;

    [[nodiscard]] SlotIdentity slot() const noexcept { return slot_; }
    // The library call this one was made inside; null for none.
    [[nodiscard]] const WaitingCall* outer() const noexcept { return outer_; }

private:
    void leave() noexcept;

    WaitingCall* outer_ = nullptr;
    HeldFailure failure_{};
    End end_ = nullptr;
    void* end_context_ = nullptr;
    SlotIdentity slot_{};
    bool under_way_ = true;
};

// The library call the calling thread is inside; null for none.
[[nodiscard]] WaitingCall* waiting_call() noexcept;

// Whether an event loop the calling thread is inside has a failure and so is
// ending: a closing callback can then not keep a window open.
[[nodiscard]] bool event_loop_failed() noexcept;

// The bytes kept of a callback's subject (the control) and name (the event),
// for the report.
inline constexpr std::size_t callback_text_capacity = 64U;

// One client callback running on this thread, on its stack (call_client).
// The control and event are copied, so the report names them whatever the
// callback destroyed; this small record is made in every build.
class CurrentCallback final {
public:
    CurrentCallback(std::string_view subject, std::string_view name) noexcept;
    ~CurrentCallback();
    CurrentCallback(const CurrentCallback&) = delete;
    CurrentCallback& operator=(const CurrentCallback&) = delete;

    // Whether the callback reported a failure.
    [[nodiscard]] bool failed() const noexcept { return failed_; }
    void mark_failed() noexcept { failed_ = true; }
    // The call whose work runs this callback; null for none.
    [[nodiscard]] WaitingCall* waiting() const noexcept { return waiting_; }
    [[nodiscard]] std::string_view subject() const noexcept;
    [[nodiscard]] std::string_view name() const noexcept;
    // After the callback returned: ends the event loop that ran it, when it
    // failed.
    void returned() const noexcept;

private:
    CurrentCallback* outer_ = nullptr;
    WaitingCall* waiting_ = nullptr;
    std::uint8_t subject_size_ = 0U;
    std::uint8_t name_size_ = 0U;
    bool failed_ = false;
    std::array<char, callback_text_capacity> subject_{};
    std::array<char, callback_text_capacity> name_{};
};

// The place of one failure whose callback had no library call to return it.
// Kept by the callback's thread, taken by the client's: one atomic state
// guards the record, so keeping one takes no lock and allocates nothing (an
// audio thread keeps one).
class FailureHome final {
public:
    FailureHome() noexcept = default;
    ~FailureHome();
    FailureHome(const FailureHome&) = delete;
    FailureHome& operator=(const FailureHome&) = delete;

    // Keeps the first failure; drops one that finds the place taken.
    void keep(HeldFailure failure) noexcept;
    // The failure kept, or an empty one. Any thread.
    [[nodiscard]] HeldFailure take() noexcept;
    [[nodiscard]] bool kept() const noexcept;
    // Lets go of a failure nobody took without calling its drop: its thread's
    // run was killed or crashed, and the exception may have gone with it.
    void forget() noexcept { static_cast<void>(take()); }
    // Drops a failure nobody took and forgets that one was ever kept, for a
    // new owner of the place.
    void reset() noexcept;
    // Whether a failure was ever kept here, taken since or not.
    [[nodiscard]] bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    // The report of the last failure kept here; zero for none.
    [[nodiscard]] std::uint64_t report() const noexcept { return report_.load(std::memory_order_acquire); }

private:
    enum class State : std::uint32_t { empty, changing, kept };
    std::atomic<State> state_{State::empty};
    std::atomic<bool> failed_{false};
    std::atomic<std::uint64_t> report_{0U};
    HeldFailure failure_{};
};

// Makes `home` the place of this thread's failures that have no library call
// to return them, for the scope's life.
class ThreadHomeScope final {
public:
    explicit ThreadHomeScope(FailureHome& home) noexcept;
    ~ThreadHomeScope();
    ThreadHomeScope(const ThreadHomeScope&) = delete;
    ThreadHomeScope& operator=(const ThreadHomeScope&) = delete;

private:
    FailureHome* previous_;
};

// A home of `component`'s content on another thread: the next call that names
// the component moves the failure into that call. The library keeps the home
// until then, past the content's own end. Throws std::bad_alloc.
[[nodiscard]] std::shared_ptr<FailureHome> make_component_home(const std::shared_ptr<Component>& component);

// The number of homes that keep a failure now, so a call that names a
// component pays one relaxed load while there is none.
[[nodiscard]] bool any_failure_kept() noexcept;
// Moves the failures of `component`'s homes into the call under way.
void deliver_component_failures(const Component* component) noexcept;
// Moves the failures whose component is gone, which no later call can name,
// into the call under way: windows.run, as it returns.
void deliver_ended_failures() noexcept;
// Moves `home`'s failure into the call under way; nothing without either.
void deliver_failure(FailureHome& home) noexcept;

// An audio stream's place, found by the thread its callback runs on: the
// device's thread has no library call under way. The places are made as streams
// open, reused as they close and never freed, so callback_failed walks their
// list without a lock.
struct StreamHome final : public gui_forms::LibraryAllocated {
    FailureHome home{};
    // The thread's identity while the stream's process, or its changed, runs;
    // else zero. Apart, since the two may run on two threads at once.
    std::atomic<std::uint64_t> process_thread{0U};
    std::atomic<std::uint64_t> notice_thread{0U};
    std::atomic<bool> in_use{false};
    // Written once, before the place joins the list.
    StreamHome* next = nullptr;
};

// A place for one stream; throws std::bad_alloc.
[[nodiscard]] StreamHome* open_stream_home();
// Gives the place back, after the stream's last callback; a failure nobody
// took is dropped.
void close_stream_home(StreamHome& stream) noexcept;

// One of a stream's callbacks runs on this thread for the scope's life:
// `thread` is the place's process_thread or notice_thread.
class StreamCallbackScope final {
public:
    explicit StreamCallbackScope(std::atomic<std::uint64_t>& thread) noexcept;
    ~StreamCallbackScope();
    StreamCallbackScope(const StreamCallbackScope&) = delete;
    StreamCallbackScope& operator=(const StreamCallbackScope&) = delete;

private:
    std::atomic<std::uint64_t>& thread_;
    std::uint64_t previous_;
};

// A line about a failure, cut at failure_message_capacity bytes on a whole
// UTF-8 sequence.
struct FailureText final {
    std::uint32_t size = 0U;
    std::array<char, failure_message_capacity> bytes{};

    void append(std::string_view text) noexcept;
    [[nodiscard]] std::string_view view() const& noexcept { return std::string_view(bytes.data(), size); }
    std::string_view view() const&& = delete;
};

// `lead`, then the exception's type and message as the report has them; only
// `lead` when the report is no longer kept.
[[nodiscard]] FailureText describe_failure(std::string_view lead, std::uint64_t report) noexcept;

// The dispatch table's four functions, behind its argument checks. None
// changes the thread's error detail or counts as a library call.
[[nodiscard]] gf_status keep_callback_failure(gf_callback_failure& failure) noexcept;
[[nodiscard]] gf_status take_returned_failure(const void* owner, void** exception, std::uint64_t* report) noexcept;
[[nodiscard]] gf_status write_failure_report(std::uint64_t report) noexcept;
[[nodiscard]] gf_failure_route failure_route() noexcept;

} // namespace gui_forms::abi1

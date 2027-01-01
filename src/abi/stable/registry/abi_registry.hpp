#pragma once

// The state behind every table of the C ABI (major 1): object identities,
// subscriptions, posted callbacks, deferred releases and the window run. See
// include/gui_forms/c/gf_abi.h ("Threads", "Callbacks") for the contract this
// implements.

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/c/gf_abi.h"

#include "gui_forms/application.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"

#include "../failure/abi_callback_failure.hpp"
#include "../failure/abi_failure.hpp"

#include "../../../core/diagnostics/shadow_frames/shadow_frame_records.hpp"
#include "../../../core/failure/fail_fast.hpp"

#include <stxlib/error.hpp>
#include <stxlib/gate.hpp>
#include <stxlib/result.hpp>
#include <stxlib/threads.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace gui_forms::abi1 {

// A gf_object or gf_subscription split into its parts: the slot index plus
// one in the low 32 bits (so zero is no identity) and the generation in the
// high 32 bits.
struct Identity {
    std::uint32_t slot = 0U;
    std::uint32_t generation = 0U;
};

[[nodiscard]] Identity decode_identity(std::uint64_t value) noexcept;
[[nodiscard]] std::uint64_t encode_identity(Identity identity) noexcept;

// The most callbacks that wait for one thread at once (gf_abi.h).
inline constexpr std::size_t maximum_posted_callbacks = 4096U;

// The most sub-surface domains at once, and the most object identities: the
// bounds of the let-go tables, which are read without the registry's lock
// and so never move (HandleRegistry::abandon_domain).
inline constexpr std::size_t maximum_domains = 4096U;
inline constexpr std::size_t object_word_chunk = 1024U;
inline constexpr std::size_t object_word_chunks = 4096U;
inline constexpr std::size_t maximum_objects = object_word_chunk * object_word_chunks;

// The thread an object belongs to (gf_abi.h, "Threads"): the library's UI
// thread, or one running sub-surface (GF_TABLE_SUBSURFACES, since 1.1).
// Zero is the UI thread; a sub-surface's domain is its slot index plus one.
struct ThreadDomain {
    std::uint32_t value = 0U;
};
inline constexpr ThreadDomain ui_domain{0U};

// One callback a caller lent the library. The binding owns the loan: its
// destruction calls the callback's release, so each binding is destroyed on
// the UI thread, exactly once, after its last invoke. disarm() is for a call
// that fails after building the binding: the library then never took the
// callback and must not release it.
// The shadow frame a client's callback runs under: an event's
// (event_callback, the sender's stable id and the event's name) or a posted
// callback's (posted_callback, the target's stable id). The texts are copied
// when the frame opens.
struct CallbackFrame final {
    gf_shadow_frame_kind kind = GF_SHADOW_FRAME_KIND_EVENT_CALLBACK;
    std::string_view subject;
    std::string_view name;
};

// The callback gate's target for a client's C function: calls it with the
// gate's arguments.
template <typename Result, typename... Parameters>
struct ClientFunctionCall final {
    Result (GF_CALL* function)(Parameters...);

    template <typename... Given>
    Result operator()(Given&... given) const {
        return (*function)(given...);
    }
};

// What a client's C function answered. When it reported a failure
// (dispatch.callback_failed) its value is not the client's word: the caller
// ignores value and takes the course it takes for a refused or absent
// answer.
template <typename Result>
struct ClientAnswer final {
    Result value{};
    bool failed = false;
};

template <>
struct ClientAnswer<void> final {
    bool failed = false;
};

// Calls a client's C function behind STXlib's callback gate (survey B2,
// S2 = 1) inside frame, the frame's only shadow frame, and says whether it
// reported a failure; the event loop that ran it, if one did, has then been
// told to end. A C client cannot throw; a C++ client that lets an exception
// out breaks the header's rule, and the gate records it with the frames it
// was thrown under and fails fast through GUI.Forms' report
// (fail_fast.hpp). The arguments are lvalues the function takes by value.
template <typename Result, typename... Parameters, typename... Arguments>
ClientAnswer<Result> call_client(const CallbackFrame& frame, Result (GF_CALL* function)(Parameters...),
                                 Arguments&... arguments) noexcept {
    detail::ensure_fail_fast_reporter();
    const ClientFunctionCall<Result, Parameters...> call{function};
    const stxlib::GateFrame gate{
        .operation = "gui_forms.client_callback",
        .kind = frame.kind,
        .subject = detail::well_formed_text(frame.subject),
        .name = detail::well_formed_text(frame.name),
    };
    CurrentCallback current(frame.subject, frame.name);
    ClientAnswer<Result> answer{};
    if constexpr (std::is_void_v<Result>) {
        stxlib::invoke_callback_classified(detail::fail_fast_classifier, gate, call, arguments...);
    } else {
        answer.value = stxlib::invoke_callback_classified(detail::fail_fast_classifier, gate, call, arguments...);
    }
    answer.failed = current.failed();
    current.returned();
    return answer;
}

// The status a client's function answered; GF_STATUS_CALLBACK_FAILED when it
// reported a failure, whatever it returned.
[[nodiscard]] inline gf_status client_status(const ClientAnswer<gf_status>& answer) noexcept {
    const gf_status status = answer.failed ? GF_STATUS_CALLBACK_FAILED : answer.value;
    return status;
}

// Calls a client's release function, when it gave one, through call_client:
// no other place calls a release. What a failed release had to free is the
// client's to lose; the library has let go of the context either way.
void release_client(std::string_view subject, void (GF_CALL* release)(void* context), void* context) noexcept;

class CallbackBinding final : public gui_forms::LibraryAllocated {
public:
    explicit CallbackBinding(const gf_callback& callback) noexcept;
    ~CallbackBinding();
    CallbackBinding(const CallbackBinding&) = delete;
    CallbackBinding& operator=(const CallbackBinding&) = delete;

    // Calls the client's invoke with event through call_client, inside
    // frame. False when it reported a failure: what it wrote to event is then
    // not read.
    bool invoke(const CallbackFrame& frame, gf_event& event) const noexcept;
    // As above, inside an event_callback frame named by the event's name.
    bool invoke(gf_event& event) const noexcept;
    void disarm() noexcept;

private:
    gf_callback callback_{};
};

// Validates a caller's gf_callback (struct_size at least the 1.0 size,
// reserved zero, invoke set) and copies its 1.0 fields into copy.
[[nodiscard]] gf_status read_callback(const gf_callback* callback, SlotIdentity slot,
                                      gf_callback& copy) noexcept;

// The binding of one subscription. The source's event owns it through the
// forwarder it subscribed (events table), so it dies when the subscription is
// disconnected or the source ends; its destructor frees the subscription's
// identity and then releases the callback.
class SubscriptionBinding final {
public:
    SubscriptionBinding(const gf_callback& callback, gf_subscription subscription,
                        const Component* source, std::string name) noexcept;
    ~SubscriptionBinding();
    SubscriptionBinding(const SubscriptionBinding&) = delete;
    SubscriptionBinding& operator=(const SubscriptionBinding&) = delete;

    // Calls the callback with the source's current identity as sender.
    // Only from the binding's forwarder, which is itself a handler of the
    // GUI.Forms event: the C callback runs inside that event's call-out
    // (gui_forms/event/call_out/call_out.hpp), whose caller checks its own
    // survival, and the forwarder uses nothing after it. False when the
    // callback reported a failure.
    bool raise_callback(const gf_value* payload) noexcept;
    // Calls the callback with event, whose payload and fields the caller
    // filled, after setting its sender and name (as above).
    bool raise_callback(gf_event& event) noexcept;
    void disarm() noexcept;

private:
    CallbackBinding callback_;
    gf_subscription subscription_ = 0U;
    // Observed only as a key into the registry's identity map; the source
    // owns this binding, so it outlives every emission.
    const Component* source_ = nullptr;
    std::string name_;
};

// One callback posted with begin_invoke, waiting for its target's thread.
// The target is retained (one internal reference) until the callback has
// run. The poster is the domain whose thread posted it: its callback is that
// client's code, which abandon_domain revokes wherever it waits.
struct PostedCall {
    std::unique_ptr<CallbackBinding> callback;
    gf_object target = 0U;
    ThreadDomain poster{};
};

class HandleRegistry final : public LibraryAllocated {
public:
    HandleRegistry() noexcept = default;
    HandleRegistry(const HandleRegistry&) = delete;
    HandleRegistry& operator=(const HandleRegistry&) = delete;

    // The entry of every UI-thread slot. Returns GF_STATUS_WRONG_THREAD off
    // the UI thread; with bind, an unbound library binds the calling thread.
    // On the UI thread it first completes deferred releases. On the thread
    // of a running sub-surface it admits the tables a sub-surface may use
    // (objects, properties, events, dispatch, schema, controls, text
    // editing and subsurfaces), completes that thread's deferred releases,
    // and never binds the UI thread; every other table is
    // GF_STATUS_WRONG_THREAD there.
    [[nodiscard]] gf_status enter_ui(SlotIdentity slot, bool bind);
    // enter_ui without bind, then find_component, in one critical section
    // when the calling thread has no deferred release waiting (N13): the
    // common call takes the lock once. With deferred releases it completes
    // them first, as enter_ui does.
    [[nodiscard]] gf_status enter_component(gf_object object, SlotIdentity slot, Component::Ptr& component);
    // enter_component, then the component as a control
    // (GF_STATUS_WRONG_HANDLE_KIND for a component that is not one).
    [[nodiscard]] gf_status enter_object(gf_object object, SlotIdentity slot, Control::Ptr& control);
    // Whether a UI-thread slot may run on the calling thread now (the test
    // enter_ui makes), without recording a failure: for a call that succeeds
    // from any thread and only skips its UI-thread work elsewhere.
    [[nodiscard]] bool calling_ui_thread() noexcept;
    // Unbinds the UI thread when nothing holds it: no object, subscription,
    // posted or deferred callback, or run. Ends a call that bound the
    // library for itself alone (a schema read).
    void unbind_if_idle();
    // Keeps the UI thread bound for good: the engine state (themes and host
    // services) is the UI thread's from its first use. The caller has
    // entered the UI thread with bind.
    void hold_binding() noexcept;
    // Whether the library holds an object or a run: an application is made
    // only before either (application.create).
    [[nodiscard]] bool holds_objects() noexcept;
    // No object, subscription, posted or deferred call, or running window:
    // nothing the registry holds would call back (the module's end deletes
    // an idle registry, abi_registry.cpp).
    [[nodiscard]] bool idle_at_module_end() noexcept;

    // The control behind a live identity (GF_STATUS_INVALID_ARGUMENT for
    // zero, GF_STATUS_STALE_HANDLE for an ended one or one whose sub-surface
    // has stopped, GF_STATUS_WRONG_THREAD for one that belongs to another
    // thread than the caller's).
    // The control behind object; GF_STATUS_WRONG_HANDLE_KIND for a
    // component that is not a control.
    [[nodiscard]] gf_status find_object(gf_object object, SlotIdentity slot, Control::Ptr& control);
    // The component (a control among them) behind object. A failure of the
    // component's content on another thread moves into the call under way
    // (deliver_component_failures), as from enter_component.
    [[nodiscard]] gf_status find_component(gf_object object, SlotIdentity slot, Component::Ptr& component);
    // A new reference to component, reusing its identity when it has one.
    // A new identity belongs to the calling thread: the UI thread, or the
    // sub-surface whose thread calls. Throws std::bad_alloc, leaving the
    // registry unchanged. A new identity on a stopping sub-surface
    // throws std::logic_error before any slot or index is changed.
    [[nodiscard]] gf_object add_reference(const Component::Ptr& component);
    [[nodiscard]] gf_status retain(gf_object object, SlotIdentity slot);
    [[nodiscard]] gf_status release(gf_object object, SlotIdentity slot);
    // The identity of component, or zero when it has none. Borrowed.
    [[nodiscard]] gf_object identity_of(const Component* component);
    // A new reference to the component that has the identity of component,
    // or zero when it has none (a component not owned through the
    // registry cannot be lent by address alone).
    [[nodiscard]] gf_object add_reference_if_known(const Component* component);

    // A subscription is reserved before its source is connected, so its
    // binding knows its identity, then completed with the source's token or
    // abandoned. UI thread.
    [[nodiscard]] gf_subscription reserve_subscription(const Component::Ptr& source);
    void complete_subscription(gf_subscription subscription, SubscriptionToken token) noexcept;
    void abandon_subscription(gf_subscription subscription) noexcept;
    [[nodiscard]] gf_status disconnect(gf_subscription subscription, SlotIdentity slot);
    // Frees the identity of a subscription whose binding died. A no-op for
    // one already freed by disconnect.
    void end_subscription(gf_subscription subscription) noexcept;
    // Ends every subscription on one of sources whose source has been
    // disposed or destroyed: the sources a disposal reached (a control and
    // its subtree). Only those sources' subscriptions are visited (N8).
    void end_disposed_subscriptions(std::span<const Component* const> sources);

    // Queues callback for the thread target belongs to and wakes it (a
    // running window, or the sub-surface's loop). Any thread. On failure
    // callback is left with the caller.
    [[nodiscard]] gf_status post(gf_object target, std::unique_ptr<CallbackBinding>& callback,
                                 SlotIdentity slot);
    // Runs the callbacks posted to the calling thread before this call, at
    // most maximum of them, and returns how many were invoked. The UI thread
    // or a sub-surface's thread.
    [[nodiscard]] std::uint64_t run_posted(std::size_t maximum);

    // Sub-surface threads (GF_TABLE_SUBSURFACES). begin_domain, on the
    // sub-surface's thread before it makes any object, makes that thread a
    // domain: objects it creates from then on belong to it. set_domain_wake
    // gives the domain the dispatcher its posted callbacks and deferred
    // releases are run through (until then they wait), and runs what
    // already waits; on the domain's own thread only, so a call made after
    // the domain was abandoned (or its slot taken by another domain) does
    // nothing. end_domain, on the same thread when the sub-surface
    // stops, destroys every object of the domain there (their identities
    // stay until released, and give GF_STATUS_STALE_HANDLE), releases the
    // callbacks posted to it unrun, and ends the domain. begin_domain throws
    // std::bad_alloc, leaving the registry unchanged, and std::length_error
    // past maximum_domains.
    [[nodiscard]] ThreadDomain begin_domain();
    void set_domain_wake(ThreadDomain domain, const WindowDispatcher& dispatcher);
    void end_domain(ThreadDomain domain) noexcept;
    // A domain whose thread was killed or crashed (a ManagedThread's run),
    // or let go unreclaimed and perhaps still running, holding this
    // registry's lock for ever: its objects, and their subscriptions, were
    // made in the run's arena, which is gone or may go at any time, so none
    // is destroyed or touched. It never waits for the lock: the domain is
    // marked let go in a table read without the lock, so from then on every
    // lookup of its objects (find, enter, retain, post) answers
    // GF_STATUS_STALE_HANDLE before it takes the lock, and their release is
    // queued when the lock is busy. The bookkeeping below is done under a
    // try-lock, now when the lock is free, else at the next UI turn
    // (run_posted, complete_deferred) or the next abandon, step by step,
    // never waiting (finish_let_go). The run's GUI.Drawing handles are not
    // the registry's: SubSurfaceThread marked them stale before it told the
    // content (src/core/allocation/process_scope/content_run.hpp). The
    // objects are kept as they are, never released, and their identities
    // give GF_STATUS_STALE_HANDLE; the subscriptions on them are freed (their
    // handles stale); the callbacks posted to the domain are dropped
    // unrun and unreleased (their client went with the run), the
    // references they held let go; and the domain ends. Everything the
    // domain registered on live objects is revoked, so no live object
    // calls into the reclaimed run: the callbacks it posted to the UI
    // thread or another sub-surface go the same way, unrun and unreleased.
    // That is the only registration a domain makes outside itself: its
    // subscriptions (event handlers, property observers) are on its own
    // objects only (find_component refuses another domain's object), and
    // bindings, timers and the other tables refuse a sub-surface's thread
    // (enter_ui). Any thread (the run's reclaimed hook, or the owner's when
    // the run is let go: what it keeps is never destroyed, so a call the
    // run still makes finds stale handles); never waits on the domain's
    // thread. Called once per domain: its slot may serve another domain
    // after.
    void abandon_domain(ThreadDomain domain) noexcept;
    // The let-go bookkeeping abandon_domain left for a free lock: sweeps,
    // dropped calls, ended domains and queued releases, each under a
    // try-lock; what finds the lock busy waits for the next call. Any
    // thread; never waits, never runs twice at once.
    void finish_let_go() noexcept;
    // Whether the let-go tables answer stale for object: its domain was
    // abandoned. No lock.
    [[nodiscard]] bool let_go_object(gf_object object) const noexcept;
    // The registry's lock, for a test that holds it as a stuck run would.
    [[nodiscard]] stxlib::Mutex& lock_for_tests() noexcept;
    // Runs a sub-surface domain's deferred releases and posted callbacks: the
    // work its wake posts. The domain's thread.
    void drain_domain(ThreadDomain domain);

    // The window run. begin_run refuses a second run; the host's callbacks
    // publish its window and wake; end_run forgets both.
    [[nodiscard]] gf_status begin_run(gf_object root, SlotIdentity slot);
    void set_run_window(const ApplicationWindowHandle& window);
    void set_run_wake(std::function<void()> wake);
    void end_run();
    [[nodiscard]] gf_status running_window(gf_object root, SlotIdentity slot,
                                           ApplicationWindowHandle& window);
    // The run under way: its root and its window (inactive until ready).
    // GF_STATUS_INVALID_STATE when no window is running.
    [[nodiscard]] gf_status current_run(SlotIdentity slot, gf_object& root,
                                        ApplicationWindowHandle& window);

private:
    struct ObjectSlot {
        std::uint32_t generation = 1U;
        bool occupied = false;
        // The object's sub-surface stopped: object is gone, the identity
        // stays until its last reference is released.
        bool orphaned = false;
        ThreadDomain domain{};
        std::uint64_t references = 0U;
        Component::Ptr object;
    };
    // One sub-surface thread's domain (domain value = index + 1). Move-only:
    // its posted calls own their callbacks. The copy operations are deleted
    // explicitly because libstdc++'s std::deque move constructor is not
    // noexcept, so std::vector growth would otherwise pick the (implicitly
    // declared, then ill-formed) copy constructor.
    struct SubSurfaceDomain {
        SubSurfaceDomain() = default;
        SubSurfaceDomain(const SubSurfaceDomain&) = delete;
        SubSurfaceDomain& operator=(const SubSurfaceDomain&) = delete;
        SubSurfaceDomain(SubSurfaceDomain&&) = default;
        SubSurfaceDomain& operator=(SubSurfaceDomain&&) = default;

        bool occupied = false;
        // Keep the thread identifiable during callbacks, but seal work
        // admission before releasing the first object.
        bool ending = false;
        stxlib::ThreadIdentity thread{};
        // Objects of the domain released last off its thread.
        std::vector<Component::Ptr> deferred;
        std::deque<PostedCall> posted;
        // Empty until set_domain_wake; posts a DrainDomain.
        WindowDispatcher dispatcher;
        // A DrainDomain is posted and has not run yet.
        bool drain_pending = false;
        // The let-go sweep (finish_let_go) orphaned its objects; its calls
        // are dropped next, then it ends.
        bool let_go_swept = false;
    };
    // One object slot's let-go word: generation in the high 32 bits, domain
    // in the low (zero: the UI's, or no object). Written under the lock,
    // read without it.
    struct ObjectWords : public gui_forms::LibraryAllocated {
        std::array<std::atomic<std::uint64_t>, object_word_chunk> words{};
    };
    // A release abandon_domain or a let-go object's release found the lock
    // busy for: finish_let_go makes it.
    struct QueuedRelease : public gui_forms::LibraryAllocated {
        gf_object object = 0U;
        QueuedRelease* next = nullptr;
    };
    struct SubscriptionSlot {
        std::uint32_t generation = 1U;
        bool occupied = false;
        SubscriptionToken token;
        std::weak_ptr<Component> source;
        // The source's address when reserved: the key of this slot in
        // subscriptions_by_source_. Observes only; never dereferenced.
        const Component* source_key = nullptr;
    };

    [[nodiscard]] bool on_ui_thread_locked() const noexcept;
    // The calling thread's domain: a sub-surface's, else the UI domain
    // (whether or not the caller is the UI thread; enter_ui decides that).
    [[nodiscard]] ThreadDomain calling_domain_locked() const noexcept;
    // Whether the caller runs on the thread of domain.
    [[nodiscard]] bool on_domain_thread_locked(ThreadDomain domain) const noexcept;
    // Whether domain is a sub-surface's that is stopping: it admits nothing
    // new, and its objects are stale.
    [[nodiscard]] bool domain_ending_locked(ThreadDomain domain) const noexcept;
    [[nodiscard]] std::vector<Component::Ptr>& deferred_locked(ThreadDomain domain) noexcept;
    [[nodiscard]] std::deque<PostedCall>& posted_locked(ThreadDomain domain) noexcept;
    // Wakes domain's thread: the UI's run wake, called with the lock held,
    // or, for a sub-surface, the dispatcher to post a DrainDomain through,
    // which the caller posts after leaving the lock (an empty one when a
    // drain is pending or there is no dispatcher yet).
    [[nodiscard]] WindowDispatcher wake_locked(ThreadDomain domain) noexcept;
    // Posts the drain wake_locked asked for, without the lock; clears
    // drain_pending again when the post queued nothing.
    void post_wake(const WindowDispatcher& dispatcher, ThreadDomain domain) noexcept;
    [[nodiscard]] ObjectSlot* object_slot_locked(gf_object object) noexcept;
    [[nodiscard]] SubscriptionSlot* subscription_slot_locked(gf_subscription subscription) noexcept;
    // find_component's search; the caller holds the lock.
    [[nodiscard]] gf_status find_component_locked(gf_object object, SlotIdentity slot, Component::Ptr& component);
    // Frees the subscription slot at index (one-based): moves its token into
    // ended, takes it out of its source's list and onto the free list. The
    // caller holds the lock and disconnects ended without it.
    void free_subscription_locked(std::uint32_t index, SubscriptionToken& ended) noexcept;
    // Drops one reference; at zero frees the identity and moves the control
    // into ended. ended is destroyed by the caller without the lock.
    void drop_reference_locked(gf_object object, ObjectSlot& slot, Component::Ptr& ended);
    // Takes the calling thread's deferred controls and destroys them without
    // the lock.
    void complete_deferred();
    // Room for `objects` more abandoned objects and `subscriptions` more
    // abandoned subscriptions, so abandon_domain's sweep never allocates.
    // The caller holds the lock.
    void reserve_abandoned_locked(std::size_t objects, std::size_t subscriptions);
    // abandon_domain's next call to drop: one waiting on the domain's own
    // thread, else one the domain posted to a live domain's thread (the UI's
    // or another sub-surface's). Moves it into call; false when none is left.
    // The caller holds the lock.
    [[nodiscard]] bool take_abandoned_call_locked(ThreadDomain domain, PostedCall& call) noexcept;
    // release's work, under the lock when wait, else under a try-lock;
    // false when the lock was busy, or the object's domain is let go and
    // not yet swept (the release is then the queue's). status is release's.
    [[nodiscard]] bool release_once(gf_object object, SlotIdentity slot, bool wait, gf_status& status);
    // Queues a release for finish_let_go. Throws std::bad_alloc.
    void queue_release(gf_object object);
    // release_once without waiting, queued when it could not act.
    void release_or_queue(gf_object object);
    // release_once without waiting for release_queued; false when it could
    // not act, or a deferral could not reserve (tried again later).
    [[nodiscard]] bool release_or_retry(gf_object object, SlotIdentity slot, gf_status& status);
    // One let-go domain's sweep (sweep_let_go): its objects orphaned and
    // kept, their subscriptions freed and kept, admission closed. The caller
    // holds the lock.
    void sweep_domain_locked(SubSurfaceDomain& owner, ThreadDomain domain);
    // The let-go word of object slot index (zero-based), its chunk made on
    // first use; the caller holds the lock. Throws std::bad_alloc, and
    // std::length_error past maximum_objects.
    [[nodiscard]] std::atomic<std::uint64_t>& object_word_locked(std::size_t index);
    // Whether domain is marked let go (the table, no lock).
    [[nodiscard]] bool domain_let_go(ThreadDomain domain) const noexcept;
    // finish_let_go's steps, each false when the lock was busy.
    [[nodiscard]] bool sweep_let_go() noexcept;
    [[nodiscard]] bool drop_let_go_calls() noexcept;
    [[nodiscard]] bool release_queued() noexcept;

    stxlib::Mutex mutex_;
    // The let-go tables (abandon_domain): read without the lock, never
    // moved. A domain's flag is set at abandon and cleared when begin_domain
    // gives its slot to a new domain; a chunk, once made, lives for the
    // process.
    std::array<std::atomic<std::uint8_t>, maximum_domains> domain_let_go_{};
    std::array<std::atomic<ObjectWords*>, object_word_chunks> object_words_{};
    std::atomic<QueuedRelease*> queued_releases_{nullptr};
    // Let-go bookkeeping is left (set by abandon and queue_release, cleared
    // by finish_let_go before it looks), and one finish_let_go runs.
    std::atomic<bool> let_go_work_{false};
    std::atomic<bool> finishing_{false};
    // The UI thread, or a default id while unbound.
    stxlib::ThreadIdentity ui_thread_{};
    std::vector<ObjectSlot> objects_;
    std::vector<std::uint32_t> free_objects_;
    std::unordered_map<const Component*, std::uint32_t> object_index_;
    std::size_t live_objects_ = 0U;
    std::vector<SubSurfaceDomain> domains_;
    std::vector<SubscriptionSlot> subscriptions_;
    std::vector<std::uint32_t> free_subscriptions_;
    // The occupied subscription slots (one-based) by source address, in no
    // order: a disposal visits its sources' slots only. A key whose address
    // is reused by a new component may still list the old one's slots; each
    // slot's weak source decides whether it has ended.
    std::unordered_map<const Component*, std::vector<std::uint32_t>> subscriptions_by_source_;
    std::size_t live_subscriptions_ = 0U;
    // UI-thread objects whose last reference was released off the UI thread.
    std::vector<Component::Ptr> deferred_;
    std::deque<PostedCall> posted_;
    // What abandon_domain kept: references into a killed run's arena, never
    // destroyed (the registry lives for the process).
    ProcessVector<Component::Ptr> abandoned_objects_;
    ProcessVector<SubscriptionToken> abandoned_tokens_;
    ProcessVector<std::weak_ptr<Component>> abandoned_sources_;
    bool running_ = false;
    // Set once the engine state exists; the binding then never ends.
    bool binding_held_ = false;
    gf_object run_root_ = 0U;
    ApplicationWindowHandle run_window_{};
    // The running window's wake: called with the lock held, which the host
    // allows (it only schedules), and cleared before the window closes.
    std::function<void()> run_wake_{};
};

// The library's one registry. It is created on first use; the module's end
// (unload or process end) deletes it only when it is idle, so no callback is
// released by a static destructor at exit.
[[nodiscard]] HandleRegistry& registry() noexcept;

// The exception policy of every slot gate (abi_registry.cpp), STXlib's
// classifier hook (survey N6): the core's own failure types and the standard
// ones name the status the header documents. It sets the ErrorRecord's code
// to that gf_status (INVALID_STATE has no ErrorKind of its own, which is why
// the code carries it) and copies the whole what(), up to
// failure_message_capacity bytes, into the calling thread's slot message,
// which the record's 200 bytes could not hold. An exception that is not a
// C++ exception of this runtime is left to STXlib (foreign_exception, code 0).
extern const stxlib::ExceptionClassifier slot_classifier;

// Files a failure a slot gate recorded, on the gate's thread, after the gate
// returned: the status is the record's code (GF_STATUS_INTERNAL when it has
// none, and GF_STATUS_NATIVE_EXCEPTION for that when exception reflection is
// on); the message is the classifier's whole copy (else the record's); the
// failure snapshot (C ABI 1.2) takes the frames of the record's shadow
// record. Returns the status, which is never GF_STATUS_OK.
gf_status fail_with_record(SlotIdentity slot, const stxlib::ErrorRecord& record) noexcept;

// As fail_with_record, for the few slot handlers that must keep the exception
// itself (the class bridge's park): to be called inside the catch block. It
// classifies the exception as the slot gate does and takes the thread's
// pending capture (stxlib::park_shadow) for the snapshot's frames.
gf_status fail_with_current_exception(SlotIdentity slot) noexcept;

// As fail_with_current_exception, with the exception's shadow record already
// parked by the handler (ParkedFailure::park, abi_failure.hpp); takes no
// capture of its own.
gf_status fail_with_current_exception(SlotIdentity slot, stxlib::ShadowReference parked) noexcept;

// Adapts a slot body, which returns its gf_status (fail(...) included), to
// the gate's OperationResult: a status, failed or not, is a success of the gate; only
// an exception is the gate's failure.
template <typename Body, typename... Arguments>
struct SlotCall final {
    Body& body;

    stxlib::OperationResult<gf_status> operator()(Arguments&... arguments) const {
        const gf_status status = body(arguments...);
        stxlib::OperationResult<gf_status> result = stxlib::OperationResult<gf_status>::success(status);
        return result;
    }
};

// Calls body(arguments...) for slot behind STXlib's gate, inside the slot's
// library_call frame (table id and slot index), and returns its status. An
// exception that leaves the body is caught by the gate (survey B1), recorded
// with the frames it was thrown under, and filed by fail_with_record. The
// body is a named function taking the slot's parameters by value; the
// arguments are the slot's own parameters. A failure one of the call's
// callbacks reported (dispatch.callback_failed) turns a success into
// GF_STATUS_CALLBACK_FAILED (WaitingCall::finish).
template <typename Body, typename... Arguments>
gf_status call_slot(const SlotIdentity slot, Body& body, Arguments&... arguments) noexcept {
    SlotCall<Body, Arguments...> call{body};
    const stxlib::GateFrame frame{
        .operation = "gui_forms.c_abi",
        .first = slot.table_id,
        .second = slot.slot_index,
        .kind = GF_SHADOW_FRAME_KIND_LIBRARY_CALL,
    };
    WaitingCall waiting(slot);
    const stxlib::OperationResult<gf_status> outcome = stxlib::call_gate_classified(slot_classifier, frame, call, arguments...);
    const gf_status status = outcome.succeeded() ? *outcome.value() : fail_with_record(slot, *outcome.error());
    const gf_status finished = waiting.finish(status);
    return finished;
}

// The failure message for a stable id that breaks the rule
// (valid_stable_id): what the rule is, with an example.
inline constexpr std::string_view stable_id_rule =
    "a stable id is one or more '.'-separated segments of lowercase ASCII letters and digits joined by single '-' "
    "(such as \"settings.ok-button\"; a Windows Forms name such as \"textBox1\" is spelled \"text-box1\")";

// Validates borrowed UTF-8 text: data may be null only when size is zero,
// and the bytes must be well-formed UTF-8.
[[nodiscard]] gf_status read_text(gf_utf8_view view, SlotIdentity slot, std::string_view& text) noexcept;

// Copies text into a caller's buffer (not terminated). required receives the
// size; a short buffer gives GF_STATUS_BUFFER_TOO_SMALL and writes nothing else.
[[nodiscard]] gf_status write_text(std::string_view text, char* buffer, std::uint64_t capacity,
                                   std::uint64_t* required, SlotIdentity slot) noexcept;

} // namespace gui_forms::abi1

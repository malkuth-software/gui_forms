// The registry behind the C ABI tables. See abi_registry.hpp.

#include "../../../core/collections/vector.hpp"
#include "../../../core/allocation/process_scope/process_lock.hpp"
#include "abi_registry.hpp"
#include "../../caller_buffer.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../../../core/failure/failure_snapshot.hpp"
#include "../../../platform/stxlib_bridge.hpp"

#include "gui_forms/component/failures/component_failures.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/detail/storage_growth.hpp"
#include "gui_forms/diagnostics/shadow_frames/shadow_frames.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "../../../core/failure/proven_calls.hpp"

#include <stxlib/threads.hpp>
#include <stxlib/types.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace gui_forms::abi1 {
namespace {

// The 1.0 size of gf_callback: a caller passes at least this much.
constexpr std::uint32_t callback_size_1_0 = 32U;
static_assert(sizeof(gf_callback) == callback_size_1_0);

// The next generation of a freed slot. Zero is never a generation, so no
// identity of a reused slot equals zero or the slot's previous identity.
std::uint32_t next_generation(std::uint32_t generation) noexcept {
    const std::uint32_t next = generation == std::numeric_limits<std::uint32_t>::max() ? 1U : generation + 1U;
    return next;
}

// A-gf-abi-02-F9: a slot whose generation has reached the last value is
// retired instead of freed, so its generations never wrap and a stale
// identity kept since generation 1 cannot name a later object. The free
// list is a stack, so one busy slot can get there; retiring it costs one
// slot per 2^32 reuses.
bool retires_at(std::uint32_t generation) noexcept {
    const bool retires = generation == std::numeric_limits<std::uint32_t>::max();
    return retires;
}

} // namespace

Identity decode_identity(std::uint64_t value) noexcept {
    Identity identity{};
    identity.slot = static_cast<std::uint32_t>(value & 0xFFFFFFFFU);
    identity.generation = static_cast<std::uint32_t>(value >> 32U);
    return identity;
}

std::uint64_t encode_identity(Identity identity) noexcept {
    const std::uint64_t value = (static_cast<std::uint64_t>(identity.generation) << 32U) | identity.slot;
    return value;
}

// ---------------------------------------------------------------------------
// Callback bindings.

void release_client(const std::string_view subject, void (GF_CALL* const release)(void* context),
                    void* const context) noexcept {
    if (release == nullptr) {
        return;
    }
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, subject, "release"};
    void* released = context;
    static_cast<void>(call_client(frame, release, released));
}

CallbackBinding::CallbackBinding(const gf_callback& callback) noexcept : callback_(callback) {}

CallbackBinding::~CallbackBinding() {
    release_client(std::string_view{}, callback_.release, callback_.context);
}

bool CallbackBinding::invoke(const CallbackFrame& frame, gf_event& event) const noexcept {
    void* context = callback_.context;
    gf_event* delivered = &event;
    const ClientAnswer<void> answer = call_client(frame, callback_.invoke, context, delivered);
    return !answer.failed;
}

bool CallbackBinding::invoke(gf_event& event) const noexcept {
    const std::string_view name = event.name.data == nullptr
        ? std::string_view{} : std::string_view(event.name.data, static_cast<std::size_t>(event.name.size));
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, std::string_view{}, name};
    const bool succeeded = invoke(frame, event);
    return succeeded;
}

void CallbackBinding::disarm() noexcept {
    callback_.release = nullptr;
}

gf_status read_callback(const gf_callback* callback, SlotIdentity slot, gf_callback& copy) noexcept {
    if (callback == nullptr || (*callback).struct_size < callback_size_1_0 || (*callback).reserved != 0U ||
        (*callback).invoke == nullptr) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot,
                    "a gf_callback needs struct_size of at least 32, reserved zero and an invoke function");
    }
    copy = gf_callback{};
    copy.struct_size = callback_size_1_0;
    copy.invoke = (*callback).invoke;
    copy.release = (*callback).release;
    copy.context = (*callback).context;
    return GF_STATUS_OK;
}

SubscriptionBinding::SubscriptionBinding(const gf_callback& callback, gf_subscription subscription,
                                         const Component* source, std::string name) noexcept
    : callback_(callback), subscription_(subscription), source_(source), name_(std::move(name)) {}

SubscriptionBinding::~SubscriptionBinding() {
    registry().end_subscription(subscription_);
}

namespace {

// The subject of a shadow frame about component: a control's stable id,
// nothing for other components.
std::string_view frame_subject(const Component* component) noexcept {
    const Control* control = dynamic_cast<const Control*>(component);
    if (control == nullptr) {
        return std::string_view{};
    }
    return (*control).stable_id().value();
}

} // namespace

bool SubscriptionBinding::raise_callback(const gf_value* payload) noexcept {
    gf_event event{};
    event.struct_size = sizeof(gf_event);
    event.sender = registry().identity_of(source_);
    event.name.data = name_.data();
    event.name.size = name_.size();
    event.payload = payload;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, frame_subject(source_), name_};
    const bool succeeded = callback_.invoke(frame, event);
    return succeeded;
}

bool SubscriptionBinding::raise_callback(gf_event& event) noexcept {
    event.struct_size = sizeof(gf_event);
    event.sender = registry().identity_of(source_);
    event.name.data = name_.data();
    event.name.size = name_.size();
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, frame_subject(source_), name_};
    const bool succeeded = callback_.invoke(frame, event);
    return succeeded;
}

void SubscriptionBinding::disarm() noexcept {
    callback_.disarm();
}

// ---------------------------------------------------------------------------
// Threads and deferred releases.

bool HandleRegistry::on_ui_thread_locked() const noexcept {
    const bool on_ui_thread = ui_thread_ == stxlib::current_thread();
    return on_ui_thread;
}

ThreadDomain HandleRegistry::calling_domain_locked() const noexcept {
    const stxlib::ThreadIdentity caller = stxlib::current_thread();
    std::size_t index = 0U;
    for (index = 0U; index < domains_.size(); ++index) {
        if (domains_[index].occupied && domains_[index].thread == caller) {
            const ThreadDomain domain{static_cast<std::uint32_t>(index + 1U)};
            return domain;
        }
    }
    return ui_domain;
}

bool HandleRegistry::on_domain_thread_locked(ThreadDomain domain) const noexcept {
    if (domain.value == ui_domain.value) {
        return on_ui_thread_locked();
    }
    const SubSurfaceDomain& owner = domains_[domain.value - 1U];
    const bool on_thread = owner.occupied && owner.thread == stxlib::current_thread();
    return on_thread;
}

std::vector<Component::Ptr>& HandleRegistry::deferred_locked(ThreadDomain domain) noexcept {
    if (domain.value == ui_domain.value) {
        return deferred_;
    }
    return domains_[domain.value - 1U].deferred;
}

std::deque<PostedCall>& HandleRegistry::posted_locked(ThreadDomain domain) noexcept {
    if (domain.value == ui_domain.value) {
        return posted_;
    }
    return domains_[domain.value - 1U].posted;
}

namespace {

// The tables a sub-surface's thread may call (enter_ui): the ones that act
// on objects and read the schema. Windows, themes, the host, diagnostics,
// overlays, property grids, custom controls and bindings stay on the UI
// thread.
bool admitted_on_sub_surface(gf_table_id table) noexcept {
    switch (table) {
    case GF_TABLE_OBJECTS:
    case GF_TABLE_PROPERTIES:
    case GF_TABLE_EVENTS:
    case GF_TABLE_DISPATCH:
    case GF_TABLE_SCHEMA:
    case GF_TABLE_CONTROLS:
    case GF_TABLE_TEXT_EDITING:
    case GF_TABLE_SUBSURFACES:
        return true;
    default:
        return false;
    }
}

// Posted to a sub-surface's dispatcher by its domain's wake: runs the
// domain's deferred releases and posted callbacks on its thread.
struct DrainDomain final {
    ThreadDomain domain{};
    void operator()() const {
        registry().drain_domain(domain);
    }
};

} // namespace

gf_status HandleRegistry::enter_ui(SlotIdentity slot, bool bind) {
    bool sub_surface = false;
    bool bound = false;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        const ThreadDomain domain = calling_domain_locked();
        sub_surface = domain.value != ui_domain.value;
        if (sub_surface && ((bind && slot.table_id == GF_TABLE_OBJECTS) || slot.table_id == GF_TABLE_DISPATCH) &&
            domains_[domain.value - 1U].ending) {
            return fail(GF_STATUS_INVALID_STATE, slot, "the sub-surface is stopping");
        }
        if (sub_surface && !admitted_on_sub_surface(slot.table_id)) {
            return fail(GF_STATUS_WRONG_THREAD, slot, "this function runs on the GUI.Forms UI thread only, "
                                                      "not on a sub-surface's thread");
        }
        if (!sub_surface && ui_thread_ != stxlib::ThreadIdentity{} && !on_ui_thread_locked()) {
            return fail(GF_STATUS_WRONG_THREAD, slot, "this function runs on the GUI.Forms UI thread only");
        }
        bound = sub_surface || ui_thread_ != stxlib::ThreadIdentity{};
    }
    if (bound) {
        // The calling thread's deferred releases. On the UI thread this may
        // unbind the library when nothing is left.
        complete_deferred();
    }
    // A sub-surface's thread never binds the UI thread.
    if (bind && !sub_surface) {
        const gui_forms::detail::ProcessLock lock(mutex_);
        if (ui_thread_ == stxlib::ThreadIdentity{}) {
            ui_thread_ = stxlib::current_thread();
        } else if (!on_ui_thread_locked()) {
            return fail(GF_STATUS_WRONG_THREAD, slot, "another thread became the GUI.Forms UI thread first");
        }
    }
    return GF_STATUS_OK;
}

gf_status HandleRegistry::enter_component(gf_object object, SlotIdentity slot, Component::Ptr& component) {
    // A let-go domain's object answers before the lock, which its run may
    // hold for ever.
    if (let_go_object(object)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object's sub-surface was let go");
    }
    bool found_here = false;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        const ThreadDomain domain = calling_domain_locked();
        const bool sub_surface = domain.value != ui_domain.value;
        if (sub_surface && !admitted_on_sub_surface(slot.table_id)) {
            return fail(GF_STATUS_WRONG_THREAD, slot, "this function runs on the GUI.Forms UI thread only, "
                                                      "not on a sub-surface's thread");
        }
        if (!sub_surface && ui_thread_ != stxlib::ThreadIdentity{} && !on_ui_thread_locked()) {
            return fail(GF_STATUS_WRONG_THREAD, slot, "this function runs on the GUI.Forms UI thread only");
        }
        // Nothing deferred: enter_ui would complete nothing and keep the
        // binding (an object identity holds it), so the find runs here.
        if (deferred_locked(domain).empty()) {
            const gf_status found = find_component_locked(object, slot, component);
            if (found != GF_STATUS_OK || !any_failure_kept()) {
                return found;
            }
            found_here = true;
        }
    }
    if (found_here) {
        // Found above, with failures waiting somewhere: outside the lock,
        // since delivering may drop one, which calls the client.
        deliver_component_failures(component.get());
        return GF_STATUS_OK;
    }
    const gf_status entered = enter_ui(slot, false);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    const gf_status found = find_component(object, slot, component);
    return found;
}

gf_status HandleRegistry::enter_object(gf_object object, SlotIdentity slot, Control::Ptr& control) {
    Component::Ptr component;
    const gf_status entered = enter_component(object, slot, component);
    if (entered != GF_STATUS_OK) {
        return entered;
    }
    Control::Ptr typed = std::dynamic_pointer_cast<Control>(component);
    if (!typed) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is a component, not a control");
    }
    control = std::move(typed);
    return GF_STATUS_OK;
}

bool HandleRegistry::calling_ui_thread() noexcept {
    const gui_forms::detail::ProcessLock lock(mutex_);
    const bool sub_surface = calling_domain_locked().value != ui_domain.value;
    const bool admitted = !sub_surface && (ui_thread_ == stxlib::ThreadIdentity{} || on_ui_thread_locked());
    return admitted;
}

void HandleRegistry::complete_deferred() {
    // A UI turn: what a let-go left for a free lock, first.
    if (let_go_work_.load(std::memory_order_acquire)) {
        finish_let_go();
    }
    std::vector<Component::Ptr> ended;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        ended.swap(deferred_locked(calling_domain_locked()));
    }
    // Destroying the controls may end subscriptions, which takes the lock.
    ended.clear();
    unbind_if_idle();
}

void HandleRegistry::unbind_if_idle() {
    const gui_forms::detail::ProcessLock lock(mutex_);
    // Only the UI thread gives up its binding.
    const bool idle = on_ui_thread_locked() && live_objects_ == 0U && live_subscriptions_ == 0U &&
                      posted_.empty() && deferred_.empty() && !running_ && !binding_held_;
    if (idle) {
        ui_thread_ = stxlib::ThreadIdentity{};
    }
}

void HandleRegistry::hold_binding() noexcept {
    const gui_forms::detail::ProcessLock lock(mutex_);
    binding_held_ = true;
}

bool HandleRegistry::idle_at_module_end() noexcept {
    const gui_forms::detail::ProcessLock lock(mutex_);
    for (const SubSurfaceDomain& domain : domains_) {
        if (domain.occupied || !domain.deferred.empty() || !domain.posted.empty()) {
            return false;
        }
    }
    const bool idle = live_objects_ == 0U && live_subscriptions_ == 0U && posted_.empty() && deferred_.empty() &&
                      !running_ && !run_wake_;
    return idle;
}

bool HandleRegistry::holds_objects() noexcept {
    const gui_forms::detail::ProcessLock lock(mutex_);
    const bool holds = live_objects_ != 0U || running_;
    return holds;
}

WindowDispatcher HandleRegistry::wake_locked(ThreadDomain domain) noexcept {
    if (domain.value == ui_domain.value) {
        // The run's wake is the host's callback: its exception is a defect,
        // reported and stopped at the fail-fast gate (STXC A5, class (b)).
        // The registry outlives every run (process-wide): held by its caller.
        if (run_wake_) {
            detail::call_out_held_gated("abi_registry.run_wake", run_wake_);
        }
        return WindowDispatcher{};
    }
    SubSurfaceDomain& owner = domains_[domain.value - 1U];
    if (!owner.occupied || owner.drain_pending || !owner.dispatcher.window_alive()) {
        return WindowDispatcher{};
    }
    owner.drain_pending = true;
    return owner.dispatcher;
}

namespace {

// Posts a domain's drain through the dispatcher wake_locked returned, after
// the registry's lock is left. Returns false when no drain is now queued: the
// window closed between the two steps (the domain's end then covers the
// work) or the post's allocation failed.
bool post_drain(const WindowDispatcher& dispatcher, ThreadDomain domain) noexcept {
    try {
        const DispatchOperation operation = dispatcher.begin_invoke(DrainDomain{domain});
        const bool queued = operation.pending();
        return queued;
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

// A-gf-abi-02-F6: wake_locked set drain_pending before the post; a post that
// queued nothing clears it again, so the next wake tries anew instead of the
// domain waiting until its thread happens to drain. An empty dispatcher
// (wake_locked declined) posts nothing and changes nothing.
void HandleRegistry::post_wake(const WindowDispatcher& dispatcher, ThreadDomain domain) noexcept {
    if (!dispatcher.window_alive()) {
        return;
    }
    if (post_drain(dispatcher, domain)) {
        return;
    }
    const gui_forms::detail::ProcessLock lock(mutex_);
    SubSurfaceDomain& owner = domains_[domain.value - 1U];
    if (owner.occupied) {
        owner.drain_pending = false;
    }
}

ThreadDomain HandleRegistry::begin_domain() {
    const gui_forms::detail::ProcessLock lock(mutex_);
    std::size_t index = 0U;
    for (index = 0U; index < domains_.size(); ++index) {
        if (!domains_[index].occupied) {
            break;
        }
    }
    if (index == domains_.size()) {
        if (index >= maximum_domains) {
            throw std::length_error("the GUI.Forms C ABI runs at most 4096 sub-surface domains at once");
        }
        domains_.emplace_back();
    }
    // Before the slot is taken: a refused allocation changes nothing.
    gui_drawing::abi::DrawingRun& drawing = gui_drawing::abi::DrawingRun::begin();
    drawing_runs_[index].store(&drawing, std::memory_order_seq_cst);
    SubSurfaceDomain& owner = domains_[index];
    owner.occupied = true;
    owner.ending = false;
    owner.thread = stxlib::current_thread();
    owner.drain_pending = false;
    owner.let_go_swept = false;
    // The slot's last domain ended whole: its objects are orphaned, so the
    // locked lookups answer for them from here.
    domain_let_go_[index].store(0U, std::memory_order_seq_cst);
    const ThreadDomain domain{static_cast<std::uint32_t>(index + 1U)};
    return domain;
}

void HandleRegistry::set_domain_wake(ThreadDomain domain, const WindowDispatcher& dispatcher) {
    WindowDispatcher wake;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        SubSurfaceDomain& owner = domains_[domain.value - 1U];
        if (!owner.occupied || owner.thread != stxlib::current_thread()) {
            return;
        }
        owner.dispatcher = dispatcher;
        owner.drain_pending = false;
        if (!owner.posted.empty() || !owner.deferred.empty()) {
            wake = wake_locked(domain);
        }
    }
    post_wake(wake, domain);
}

void HandleRegistry::drain_domain(ThreadDomain domain) {
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        if (!on_domain_thread_locked(domain)) {
            return;
        }
        domains_[domain.value - 1U].drain_pending = false;
    }
    complete_deferred();
    static_cast<void>(run_posted(maximum_posted_callbacks));
}

void HandleRegistry::end_domain(ThreadDomain domain) noexcept {
    // A destructor can reuse an earlier slot. A posted callback's release
    // can even create an object after the object sweep. Close admission
    // under the same lock as post before either call-out. Handle release
    // still works, and a foreign last release can still move an unswept
    // object to deferred. Once every slot is empty or orphaned no further
    // release can enqueue a payload for this domain.
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        domains_[domain.value - 1U].ending = true;
    }
    // One object, deferred release or posted callback at a time, each ended
    // without the lock (their destructors may call back in), so nothing is
    // allocated here.
    std::size_t cursor = 0U;
    for (;;) {
        Component::Ptr ended;
        {
            const gui_forms::detail::ProcessLock lock(mutex_);
            while (cursor < objects_.size()) {
                ObjectSlot& slot = objects_[cursor];
                cursor = cursor + 1U;
                if (slot.occupied && !slot.orphaned && slot.domain.value == domain.value) {
                    object_index_.erase(slot.object.get());
                    ended = std::move(slot.object);
                    slot.object.reset();
                    slot.orphaned = true;
                    break;
                }
            }
            if (!ended) {
                std::vector<Component::Ptr>& deferred = domains_[domain.value - 1U].deferred;
                if (!deferred.empty()) {
                    ended = std::move(deferred.back());
                    deferred.pop_back();
                }
            }
        }
        if (!ended) {
            break;
        }
        ended.reset();
    }
    for (;;) {
        PostedCall call{};
        {
            const gui_forms::detail::ProcessLock lock(mutex_);
            std::deque<PostedCall>& posted = domains_[domain.value - 1U].posted;
            if (posted.empty()) {
                break;
            }
            call = std::move(posted.front());
            posted.pop_front();
        }
        // The callback is released unrun, here; the posted reference goes.
        // Releasing may end the target, whose destruction calls out: from
        // this noexcept teardown an exception is a defect, reported and
        // stopped at the fail-fast gate (STXC A5, class (b)). The status is
        // not needed: a target already ended answers stale, as it should.
        call.callback.reset();
        const SlotIdentity dispatch_slot{GF_TABLE_DISPATCH, 0U};
        static_cast<void>(detail::call_failing_fast("abi_registry.end_domain", &HandleRegistry::release, *this,
                                                    call.target, dispatch_slot));
    }
    // Last on this thread: an object's end or a callback's release above
    // may still have made a drawing handle.
    gui_drawing::abi::DrawingRun* const drawing = take_drawing_run(domain);
    if (drawing != nullptr) {
        (*drawing).end();
    }
    WindowDispatcher gone;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        SubSurfaceDomain& owner = domains_[domain.value - 1U];
        owner.occupied = false;
        owner.thread = stxlib::ThreadIdentity{};
        owner.drain_pending = false;
        gone = std::move(owner.dispatcher);
        owner.dispatcher = WindowDispatcher{};
    }
}

void HandleRegistry::reserve_abandoned_locked(const std::size_t objects, const std::size_t subscriptions) {
    abandoned_objects_.reserve(abandoned_objects_.size() + objects);
    abandoned_tokens_.reserve(abandoned_tokens_.size() + subscriptions);
    abandoned_sources_.reserve(abandoned_sources_.size() + subscriptions);
}

bool HandleRegistry::take_abandoned_call_locked(const ThreadDomain domain, PostedCall& call) noexcept {
    std::deque<PostedCall>& own = domains_[domain.value - 1U].posted;
    if (!own.empty()) {
        call = std::move(own.front());
        own.pop_front();
        return true;
    }
    std::deque<PostedCall>* found_queue = nullptr;
    std::deque<PostedCall>::iterator found_call{};
    for (std::deque<PostedCall>::iterator waiting = posted_.begin(); waiting != posted_.end(); ++waiting) {
        if ((*waiting).poster.value == domain.value) {
            found_queue = &posted_;
            found_call = waiting;
            break;
        }
    }
    for (std::size_t index = 0U; found_queue == nullptr && index < domains_.size(); ++index) {
        SubSurfaceDomain& other = domains_[index];
        if (!other.occupied || index + 1U == domain.value) {
            continue;
        }
        for (std::deque<PostedCall>::iterator waiting = other.posted.begin(); waiting != other.posted.end();
             ++waiting) {
            if ((*waiting).poster.value == domain.value) {
                found_queue = &other.posted;
                found_call = waiting;
                break;
            }
        }
    }
    if (found_queue == nullptr) {
        return false;
    }
    call = std::move(*found_call);
    static_cast<void>((*found_queue).erase(found_call));
    return true;
}

gui_drawing::abi::DrawingRun* HandleRegistry::take_drawing_run(const ThreadDomain domain) noexcept {
    // begin_domain gives no slot past maximum_domains.
    // index: a domain's value is its slot plus one
    std::atomic<gui_drawing::abi::DrawingRun*>& held = drawing_runs_[domain.value - 1U];
    gui_drawing::abi::DrawingRun* const result = held.exchange(nullptr, std::memory_order_seq_cst);
    return result;
}

// The domain is marked let go in the lock-free table first, so its objects
// answer stale at once whoever holds the lock; the bookkeeping follows,
// now if the lock is free, else at a later turn (finish_let_go).
void HandleRegistry::abandon_domain(const ThreadDomain domain) noexcept {
    // Before the domain's slot can be given to another domain.
    gui_drawing::abi::DrawingRun* const drawing = take_drawing_run(domain);
    if (drawing != nullptr) {
        (*drawing).let_go();
    }
    domain_let_go_[domain.value - 1U].store(1U, std::memory_order_seq_cst);
    let_go_work_.store(true, std::memory_order_seq_cst);
    finish_let_go();
}

bool HandleRegistry::domain_let_go(const ThreadDomain domain) const noexcept {
    if (domain.value == ui_domain.value || domain.value > maximum_domains) {
        return false;
    }
    const bool result = domain_let_go_[domain.value - 1U].load(std::memory_order_seq_cst) != 0U;
    return result;
}

bool HandleRegistry::let_go_object(const gf_object object) const noexcept {
    const Identity identity = decode_identity(object);
    if (identity.slot == 0U || identity.slot > maximum_objects) {
        return false;
    }
    const std::size_t index = identity.slot - 1U;
    const ObjectWords* const chunk = object_words_[index / object_word_chunk].load(std::memory_order_acquire);
    if (chunk == nullptr) {
        return false;
    }
    const std::uint64_t word = (*chunk).words[index % object_word_chunk].load(std::memory_order_acquire);
    const std::uint32_t generation = static_cast<std::uint32_t>(word >> 32U);
    const ThreadDomain owner{static_cast<std::uint32_t>(word & 0xffffffffULL)};
    const bool result = generation == identity.generation && domain_let_go(owner);
    return result;
}

std::atomic<std::uint64_t>& HandleRegistry::object_word_locked(const std::size_t index) {
    if (index >= maximum_objects) {
        throw std::length_error("the GUI.Forms C ABI holds at most 4194304 object identities");
    }
    std::atomic<ObjectWords*>& published = object_words_[index / object_word_chunk];
    ObjectWords* chunk = published.load(std::memory_order_acquire);
    if (chunk == nullptr) {
        // Under the lock, in its process scope: made once, never freed.
        std::unique_ptr<ObjectWords> made = std::make_unique<ObjectWords>();
        chunk = made.release();
        published.store(chunk, std::memory_order_release);
    }
    return (*chunk).words[index % object_word_chunk];
}

stxlib::Mutex& HandleRegistry::lock_for_tests() noexcept { return mutex_; }

void HandleRegistry::finish_let_go() noexcept {
    // One at a time; a caller that finds one running leaves the work to
    // it or to the next turn (let_go_work_ stays set).
    if (finishing_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    let_go_work_.store(false, std::memory_order_seq_cst);
    bool whole = sweep_let_go();
    if (whole) {
        whole = drop_let_go_calls();
    }
    if (whole) {
        whole = release_queued();
    }
    if (!whole) {
        let_go_work_.store(true, std::memory_order_seq_cst);
    }
    finishing_.store(false, std::memory_order_release);
}

// The sweep of every let-go domain not swept yet, under one try-lock: its
// objects orphaned and kept, their subscriptions freed and kept, admission
// closed (ending).
bool HandleRegistry::sweep_let_go() noexcept {
    const gui_forms::detail::ProcessTryLock lock(mutex_, false);
    if (!lock.owns()) {
        return false;
    }
    for (std::size_t index = 0U; index < domains_.size(); ++index) {
        SubSurfaceDomain& owner = domains_[index];
        const ThreadDomain domain{static_cast<std::uint32_t>(index + 1U)};
        if (!owner.occupied || owner.let_go_swept || !domain_let_go(domain)) {
            continue;
        }
        owner.ending = true;
        owner.let_go_swept = true;
        // Room first, so the sweep below moves pointers and allocates
        // nothing; refused, the process cannot keep the run's references
        // safely, and stops (STXC A5).
        std::size_t objects = owner.deferred.size();
        std::size_t subscriptions = 0U;
        for (const ObjectSlot& slot : objects_) {
            if (slot.occupied && !slot.orphaned && slot.domain.value == domain.value) {
                objects = objects + 1U;
                const std::unordered_map<const Component*, std::vector<std::uint32_t>>::const_iterator listed =
                    subscriptions_by_source_.find(slot.object.get());
                if (listed != subscriptions_by_source_.end()) {
                    subscriptions = subscriptions + (*listed).second.size();
                }
            }
        }
        detail::call_failing_fast("abi_registry.abandon_domain", &HandleRegistry::reserve_abandoned_locked, *this,
                                  objects, subscriptions);
        for (ObjectSlot& slot : objects_) {
            if (!slot.occupied || slot.orphaned || slot.domain.value != domain.value) {
                continue;
            }
            const Component* const key = slot.object.get();
            object_index_.erase(key);
            const std::unordered_map<const Component*, std::vector<std::uint32_t>>::iterator listed =
                subscriptions_by_source_.find(key);
            if (listed != subscriptions_by_source_.end()) {
                const std::vector<std::uint32_t> indices = std::move((*listed).second);
                subscriptions_by_source_.erase(listed);
                for (const std::uint32_t subscription_index : indices) {
                    SubscriptionSlot& subscription = subscriptions_[subscription_index - 1U];
                    abandoned_tokens_.push_back(std::move(subscription.token));
                    abandoned_sources_.push_back(std::move(subscription.source));
                    subscription.source_key = nullptr;
                    subscription.occupied = false;
                    if (!retires_at(subscription.generation)) {
                        subscription.generation = next_generation(subscription.generation);
                        push_within_capacity(free_subscriptions_, subscription_index, "abi_registry.abandon_domain");
                    }
                    --live_subscriptions_;
                }
            }
            abandoned_objects_.push_back(std::move(slot.object));
            slot.orphaned = true;
        }
        for (Component::Ptr& deferred : owner.deferred) {
            abandoned_objects_.push_back(std::move(deferred));
        }
        owner.deferred.clear();
    }
    return true;
}

// The posted calls of the swept domains, one per try-lock, as end_domain:
// the callback is dropped disarmed (its release is the dead client's), and
// the reference it held on its target goes (queued when the lock is busy).
// Those waiting for the domain's thread first, then those it posted to
// live threads. A swept domain with none left ends.
bool HandleRegistry::drop_let_go_calls() noexcept {
    for (;;) {
        PostedCall call{};
        bool dropped = false;
        bool ended = false;
        WindowDispatcher gone;
        {
            const gui_forms::detail::ProcessTryLock lock(mutex_, false);
            if (!lock.owns()) {
                return false;
            }
            for (std::size_t index = 0U; index < domains_.size() && !dropped && !ended; ++index) {
                SubSurfaceDomain& owner = domains_[index];
                if (!owner.occupied || !owner.let_go_swept) {
                    continue;
                }
                const ThreadDomain domain{static_cast<std::uint32_t>(index + 1U)};
                if (take_abandoned_call_locked(domain, call)) {
                    dropped = true;
                } else {
                    owner.occupied = false;
                    owner.thread = stxlib::ThreadIdentity{};
                    owner.drain_pending = false;
                    owner.let_go_swept = false;
                    gone = std::move(owner.dispatcher);
                    owner.dispatcher = WindowDispatcher{};
                    ended = true;
                }
            }
        }
        if (!dropped && !ended) {
            return true;
        }
        if (dropped) {
            if (call.callback) {
                (*call.callback).disarm();
            }
            call.callback.reset();
            detail::call_failing_fast("abi_registry.abandon_domain", &HandleRegistry::release_or_queue, *this,
                                      call.target);
        }
    }
}

void HandleRegistry::release_or_queue(const gf_object object) {
    const SlotIdentity dispatch_slot{GF_TABLE_DISPATCH, 0U};
    gf_status status = GF_STATUS_OK;
    if (!release_once(object, dispatch_slot, false, status)) {
        queue_release(object);
    }
}

void HandleRegistry::queue_release(const gf_object object) {
    QueuedRelease* node = nullptr;
    {
        const gui_forms::detail::ProcessMemoryScope process;
        std::unique_ptr<QueuedRelease> made = std::make_unique<QueuedRelease>();
        node = made.release();
    }
    (*node).object = object;
    QueuedRelease* head = queued_releases_.load(std::memory_order_acquire);
    do {
        (*node).next = head;
    } while (!queued_releases_.compare_exchange_weak(head, node, std::memory_order_acq_rel,
                                                     std::memory_order_acquire));
    let_go_work_.store(true, std::memory_order_seq_cst);
}

// The queued releases, each under a try-lock; on a busy lock the rest goes
// back on the queue.
bool HandleRegistry::release_queued() noexcept {
    QueuedRelease* node = queued_releases_.exchange(nullptr, std::memory_order_acq_rel);
    while (node != nullptr) {
        const SlotIdentity dispatch_slot{GF_TABLE_DISPATCH, 0U};
        gf_status status = GF_STATUS_OK;
        bool made = false;
        try {
            made = release_once((*node).object, dispatch_slot, false, status);
        } catch (...) {
            // A deferral that could not reserve: tried again later.
            made = false;
        }
        if (!made) {
            QueuedRelease* last = node;
            while ((*last).next != nullptr) {
                last = (*last).next;
            }
            QueuedRelease* head = queued_releases_.load(std::memory_order_acquire);
            do {
                (*last).next = head;
            } while (!queued_releases_.compare_exchange_weak(head, node, std::memory_order_acq_rel,
                                                             std::memory_order_acquire));
            return false;
        }
        QueuedRelease* const next = (*node).next;
        std::unique_ptr<QueuedRelease> done(node);
        done.reset();
        node = next;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Object identities.

HandleRegistry::ObjectSlot* HandleRegistry::object_slot_locked(gf_object object) noexcept {
    const Identity identity = decode_identity(object);
    if (identity.slot == 0U || identity.slot > objects_.size()) {
        return nullptr;
    }
    ObjectSlot& slot = objects_[identity.slot - 1U];
    if (!slot.occupied || slot.generation != identity.generation) {
        return nullptr;
    }
    return &slot;
}

gf_status HandleRegistry::find_component(gf_object object, SlotIdentity slot, Component::Ptr& component) {
    if (let_go_object(object)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object's sub-surface was let go");
    }
    gf_status found = GF_STATUS_OK;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        found = find_component_locked(object, slot, component);
    }
    if (found == GF_STATUS_OK && any_failure_kept()) {
        deliver_component_failures(component.get());
    }
    return found;
}

gf_status HandleRegistry::find_component_locked(gf_object object, SlotIdentity slot, Component::Ptr& component) {
    if (object == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the object is zero");
    }
    if (let_go_object(object)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object's sub-surface was let go");
    }
    const ObjectSlot* found = object_slot_locked(object);
    if (found == nullptr) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object has ended (its last reference was released)");
    }
    if ((*found).orphaned || ((*found).domain.value != ui_domain.value &&
                              domains_[(*found).domain.value - 1U].ending)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object's sub-surface has stopped");
    }
    if ((*found).domain.value != calling_domain_locked().value) {
        return fail(GF_STATUS_WRONG_THREAD, slot,
                    "the object belongs to another thread (a sub-surface's, or the UI thread)");
    }
    component = (*found).object;
    return GF_STATUS_OK;
}

gf_status HandleRegistry::find_object(gf_object object, SlotIdentity slot, Control::Ptr& control) {
    Component::Ptr component;
    const gf_status found = find_component(object, slot, component);
    if (found != GF_STATUS_OK) {
        return found;
    }
    Control::Ptr typed = std::dynamic_pointer_cast<Control>(component);
    if (!typed) {
        return fail(GF_STATUS_WRONG_HANDLE_KIND, slot, "the object is a component, not a control");
    }
    control = std::move(typed);
    return GF_STATUS_OK;
}

gf_object HandleRegistry::add_reference(const Component::Ptr& component) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    const std::unordered_map<const Component*, std::uint32_t>::const_iterator existing =
        object_index_.find(component.get());
    if (existing != object_index_.end()) {
        ObjectSlot& slot = objects_[(*existing).second - 1U];
        ++slot.references;
        const gf_object reused = encode_identity(Identity{(*existing).second, slot.generation});
        return reused;
    }
    // All paths publishing a fresh identity converge here. In particular
    // an object obtained through a relation must not bypass the creation
    // gate during teardown. The ABI boundary translates the refusal.
    const ThreadDomain domain = calling_domain_locked();
    if (domain.value != ui_domain.value && (domains_[domain.value - 1U].ending || domain_let_go(domain))) {
        throw std::logic_error("cannot publish an object on a stopping sub-surface");
    }
    // Reserve every allocation before changing anything, so std::bad_alloc
    // leaves the registry as it was. Growth is geometric (N4), and the free
    // list keeps room for every slot so freeing one never allocates.
    std::uint32_t index = 0U;
    if (free_objects_.empty()) {
        detail::reserve_one_more(objects_);
        detail::reserve_at_least(free_objects_, objects_.capacity());
        index = static_cast<std::uint32_t>(objects_.size() + 1U);
    } else {
        index = free_objects_.back();
    }
    std::atomic<std::uint64_t>& word = object_word_locked(index - 1U);
    detail::reserve_one_more(object_index_);
    object_index_.emplace(component.get(), index);
    if (free_objects_.empty()) {
        objects_.emplace_back();
    } else {
        free_objects_.pop_back();
    }
    ObjectSlot& slot = objects_[index - 1U];
    slot.occupied = true;
    slot.orphaned = false;
    slot.domain = domain;
    slot.references = 1U;
    slot.object = component;
    ++live_objects_;
    word.store((static_cast<std::uint64_t>(slot.generation) << 32U) | domain.value, std::memory_order_release);
    const gf_object created = encode_identity(Identity{index, slot.generation});
    return created;
}

gf_status HandleRegistry::retain(gf_object object, SlotIdentity slot) {
    if (object == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the object is zero");
    }
    if (let_go_object(object)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object's sub-surface was let go");
    }
    const gui_forms::detail::ProcessLock lock(mutex_);
    ObjectSlot* found = object_slot_locked(object);
    if (found == nullptr) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the object has ended (its last reference was released)");
    }
    if ((*found).references == std::numeric_limits<std::uint64_t>::max()) {
        return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "the object's reference count is at its limit");
    }
    ++(*found).references;
    return GF_STATUS_OK;
}

void HandleRegistry::drop_reference_locked(gf_object object, ObjectSlot& slot, Component::Ptr& ended) {
    --slot.references;
    if (slot.references != 0U) {
        return;
    }
    const Identity identity = decode_identity(object);
    if (slot.object) {
        object_index_.erase(slot.object.get());
    }
    ended = std::move(slot.object);
    slot.object.reset();
    slot.occupied = false;
    slot.orphaned = false;
    ObjectWords* const chunk = object_words_[(identity.slot - 1U) / object_word_chunk].load(std::memory_order_acquire);
    if (chunk != nullptr) {
        (*chunk).words[(identity.slot - 1U) % object_word_chunk].store(0U, std::memory_order_release);
    }
    // free_objects_ has capacity for every slot (add_reference reserves it).
    if (!retires_at(slot.generation)) {
        slot.generation = next_generation(slot.generation);
        free_objects_.push_back(identity.slot);
    }
    --live_objects_;
}

// A let-go domain's object is released without waiting: now when the lock
// is free and its domain swept, else queued for finish_let_go.
gf_status HandleRegistry::release(gf_object object, SlotIdentity slot) {
    if (object == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the object is zero");
    }
    const bool let_go = let_go_object(object);
    if (let_go) {
        finish_let_go();
    }
    gf_status status = GF_STATUS_OK;
    if (!release_once(object, slot, !let_go, status)) {
        queue_release(object);
        status = GF_STATUS_OK;
    }
    return status;
}

bool HandleRegistry::release_once(const gf_object object, const SlotIdentity slot, const bool wait,
                                  gf_status& status) {
    Component::Ptr ended;
    bool on_owner_thread = false;
    bool on_ui_thread = false;
    ThreadDomain owner{};
    WindowDispatcher wake;
    {
        const gui_forms::detail::ProcessTryLock lock(mutex_, wait);
        if (!lock.owns()) {
            return false;
        }
        ObjectSlot* found = object_slot_locked(object);
        if (found == nullptr) {
            status = fail(GF_STATUS_STALE_HANDLE, slot, "the object has ended (its last reference was released)");
            return true;
        }
        owner = (*found).domain;
        // A let-go domain not swept yet: its objects are not orphaned, and
        // a deferral would wake its run. The queue makes it after the sweep.
        if (owner.value != ui_domain.value && domain_let_go(owner) && domains_[owner.value - 1U].occupied &&
            !domains_[owner.value - 1U].let_go_swept) {
            return false;
        }
        on_ui_thread = on_ui_thread_locked();
        // An orphaned identity holds no object: nothing to defer.
        on_owner_thread = (*found).orphaned || on_domain_thread_locked(owner);
        std::vector<Component::Ptr>& deferred = deferred_locked(owner);
        if (!on_owner_thread && (*found).references == 1U) {
            // The control is destroyed on its own thread. Reserve before the
            // identity ends, so a failed allocation changes nothing.
            detail::reserve_one_more(deferred);
        }
        drop_reference_locked(object, *found, ended);
        if (ended && !on_owner_thread) {
            deferred.push_back(std::move(ended));
            wake = wake_locked(owner);
        }
    }
    status = GF_STATUS_OK;
    if (!on_owner_thread) {
        post_wake(wake, owner);
        return true;
    }
    // On its own thread the control (and any subtree only it held) ends
    // here, without the lock.
    ended.reset();
    // The unbind waits for the lock: only on a path that may wait.
    if (on_ui_thread && wait) {
        unbind_if_idle();
    }
    return true;
}

gf_object HandleRegistry::identity_of(const Component* component) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    const std::unordered_map<const Component*, std::uint32_t>::const_iterator found = object_index_.find(component);
    if (found == object_index_.end()) {
        return 0U;
    }
    const gf_object identity = encode_identity(Identity{(*found).second, objects_[(*found).second - 1U].generation});
    return identity;
}

gf_object HandleRegistry::add_reference_if_known(const Component* component) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    const std::unordered_map<const Component*, std::uint32_t>::const_iterator found = object_index_.find(component);
    if (found == object_index_.end()) {
        return 0U;
    }
    ObjectSlot& slot = objects_[(*found).second - 1U];
    if (slot.references == std::numeric_limits<std::uint64_t>::max()) {
        return 0U;
    }
    ++slot.references;
    const gf_object identity = encode_identity(Identity{(*found).second, slot.generation});
    return identity;
}

// ---------------------------------------------------------------------------
// Subscriptions.

HandleRegistry::SubscriptionSlot* HandleRegistry::subscription_slot_locked(gf_subscription subscription) noexcept {
    const Identity identity = decode_identity(subscription);
    if (identity.slot == 0U || identity.slot > subscriptions_.size()) {
        return nullptr;
    }
    SubscriptionSlot& slot = subscriptions_[identity.slot - 1U];
    if (!slot.occupied || slot.generation != identity.generation) {
        return nullptr;
    }
    return &slot;
}

gf_subscription HandleRegistry::reserve_subscription(const Component::Ptr& source) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    // Every allocation first (geometric growth, N4), so std::bad_alloc
    // leaves the registry as it was.
    if (free_subscriptions_.empty()) {
        detail::reserve_one_more(subscriptions_);
        detail::reserve_at_least(free_subscriptions_, subscriptions_.capacity());
    }
    detail::reserve_one_more(subscriptions_by_source_);
    std::vector<std::uint32_t>& by_source = subscriptions_by_source_[source.get()];
    detail::reserve_one_more(by_source);
    std::uint32_t index = 0U;
    if (free_subscriptions_.empty()) {
        subscriptions_.emplace_back();
        index = static_cast<std::uint32_t>(subscriptions_.size());
    } else {
        index = free_subscriptions_.back();
        free_subscriptions_.pop_back();
    }
    by_source.push_back(index);
    SubscriptionSlot& slot = subscriptions_[index - 1U];
    slot.occupied = true;
    slot.source = source;
    slot.source_key = source.get();
    ++live_subscriptions_;
    const gf_subscription reserved = encode_identity(Identity{index, slot.generation});
    return reserved;
}

void HandleRegistry::free_subscription_locked(std::uint32_t index, SubscriptionToken& ended) noexcept {
    SubscriptionSlot& slot = subscriptions_[index - 1U];
    ended = std::move(slot.token);
    const std::unordered_map<const Component*, std::vector<std::uint32_t>>::iterator by_source =
        subscriptions_by_source_.find(slot.source_key);
    if (by_source != subscriptions_by_source_.end()) {
        std::vector<std::uint32_t>& indices = (*by_source).second;
        const std::vector<std::uint32_t>::iterator listed = std::find(indices.begin(), indices.end(), index);
        if (listed != indices.end()) {
            *listed = indices.back();
            indices.pop_back();
        }
        if (indices.empty()) {
            subscriptions_by_source_.erase(by_source);
        }
    }
    slot.source.reset();
    slot.source_key = nullptr;
    slot.occupied = false;
    // free_subscriptions_ has room for every slot (reserve_subscription).
    if (!retires_at(slot.generation)) {
        slot.generation = next_generation(slot.generation);
        push_within_capacity(free_subscriptions_, index, "abi_registry.free_subscription");
    }
    --live_subscriptions_;
}

void HandleRegistry::complete_subscription(gf_subscription subscription, SubscriptionToken token) noexcept {
    SubscriptionToken ended;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        SubscriptionSlot* slot = subscription_slot_locked(subscription);
        if (slot != nullptr) {
            (*slot).token = std::move(token);
            return;
        }
        // The subscription ended while it was being connected (its source
        // died in the connection); the token goes without the lock.
        ended = std::move(token);
    }
}

void HandleRegistry::end_subscription(gf_subscription subscription) noexcept {
    SubscriptionToken ended;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        SubscriptionSlot* slot = subscription_slot_locked(subscription);
        if (slot == nullptr) {
            return;
        }
        free_subscription_locked(decode_identity(subscription).slot, ended);
    }
    // Disconnecting a token whose slot is already ending is a no-op; it runs
    // without the lock because a live one would end the binding.
}

void HandleRegistry::abandon_subscription(gf_subscription subscription) noexcept {
    end_subscription(subscription);
}

gf_status HandleRegistry::disconnect(gf_subscription subscription, SlotIdentity slot) {
    if (subscription == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the subscription is zero");
    }
    // Held past the lock: the last reference to a source must not end under it.
    Component::Ptr source;
    SubscriptionToken ended;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        SubscriptionSlot* found = subscription_slot_locked(subscription);
        if (found == nullptr) {
            return fail(GF_STATUS_STALE_HANDLE, slot, "the subscription has already ended");
        }
        // The source's event is touched by its own thread only.
        source = (*found).source.lock();
        if (source) {
            const std::unordered_map<const Component*, std::uint32_t>::const_iterator owner =
                object_index_.find(source.get());
            if (owner != object_index_.end() &&
                objects_[(*owner).second - 1U].domain.value != calling_domain_locked().value) {
                return fail(GF_STATUS_WRONG_THREAD, slot,
                            "the subscription's source belongs to another thread (a sub-surface's, or the UI thread)");
            }
        }
        free_subscription_locked(decode_identity(subscription).slot, ended);
    }
    // Ends the binding (and releases the callback) unless its invoke is
    // running, in which case the release follows that invoke.
    ended.disconnect();
    unbind_if_idle();
    return GF_STATUS_OK;
}

void HandleRegistry::end_disposed_subscriptions(std::span<const Component* const> sources) {
    std::vector<SubscriptionToken> ended;
    // Held past the lock: a source whose last reference is here must not end
    // under it.
    stx::Vector<Component::Ptr> held;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        std::size_t listed = 0U;
        std::size_t source_index = 0U;
        for (source_index = 0U; source_index < sources.size(); ++source_index) {
            const std::unordered_map<const Component*, std::vector<std::uint32_t>>::const_iterator by_source =
                subscriptions_by_source_.find(sources[source_index]);
            if (by_source != subscriptions_by_source_.end()) {
                listed += (*by_source).second.size();
            }
        }
        ended.reserve(listed);
        held.reserve_or_throw(listed);
        for (source_index = 0U; source_index < sources.size(); ++source_index) {
            // Freeing a slot edits this list (and erases it when it empties),
            // so the slot at the back is taken until none ended is left.
            std::size_t kept = 0U;
            for (;;) {
                const std::unordered_map<const Component*, std::vector<std::uint32_t>>::iterator by_source =
                    subscriptions_by_source_.find(sources[source_index]);
                if (by_source == subscriptions_by_source_.end() || (*by_source).second.size() <= kept) {
                    break;
                }
                const std::vector<std::uint32_t>& indices = (*by_source).second;
                const std::uint32_t index = indices[indices.size() - 1U - kept];
                Component::Ptr source = subscriptions_[index - 1U].source.lock();
                if (source && (*source).is_alive()) {
                    kept = kept + 1U;
                    continue;
                }
                SubscriptionToken token;
                free_subscription_locked(index, token);
                ended.push_back(std::move(token));
                if (source) {
                    held.append_or_throw(std::move(source));
                }
            }
        }
    }
    std::size_t index = 0U;
    for (index = 0U; index < ended.size(); ++index) {
        ended[index].disconnect();
    }
}

// ---------------------------------------------------------------------------
// Posted callbacks.

gf_status HandleRegistry::post(gf_object target, std::unique_ptr<CallbackBinding>& callback, SlotIdentity slot) {
    if (target == 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "the target is zero");
    }
    if (let_go_object(target)) {
        return fail(GF_STATUS_STALE_HANDLE, slot, "the target's sub-surface was let go");
    }
    WindowDispatcher wake;
    ThreadDomain owner{};
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        ObjectSlot* found = object_slot_locked(target);
        if (found == nullptr) {
            return fail(GF_STATUS_STALE_HANDLE, slot, "the target has ended (its last reference was released)");
        }
        if ((*found).orphaned || ((*found).domain.value != ui_domain.value &&
                                  domains_[(*found).domain.value - 1U].ending)) {
            return fail(GF_STATUS_STALE_HANDLE, slot, "the target's sub-surface has stopped");
        }
        owner = (*found).domain;
        std::deque<PostedCall>& posted = posted_locked(owner);
        if (posted.size() >= maximum_posted_callbacks) {
            return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "4096 posted callbacks are already waiting");
        }
        if ((*found).references == std::numeric_limits<std::uint64_t>::max()) {
            return fail(GF_STATUS_LIMIT_EXCEEDED, slot, "the target's reference count is at its limit");
        }
        const ThreadDomain poster = calling_domain_locked();
        if (domain_let_go(poster)) {
            return fail(GF_STATUS_INVALID_STATE, slot, "the posting sub-surface was let go");
        }
        PostedCall call{};
        call.target = target;
        call.poster = poster;
        posted.push_back(std::move(call));
        posted.back().callback = std::move(callback);
        ++(*found).references;
        wake = wake_locked(owner);
    }
    post_wake(wake, owner);
    return GF_STATUS_OK;
}

std::uint64_t HandleRegistry::run_posted(std::size_t maximum) {
    complete_deferred();
    std::size_t waiting = 0U;
    ThreadDomain domain{};
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        domain = calling_domain_locked();
        const std::deque<PostedCall>& posted = posted_locked(domain);
        waiting = posted.size() < maximum ? posted.size() : maximum;
    }
    std::uint64_t invoked = 0U;
    std::size_t turn = 0U;
    for (turn = 0U; turn < waiting; ++turn) {
        PostedCall call{};
        Component::Ptr target;
        bool reference_live = false;
        {
            const gui_forms::detail::ProcessLock lock(mutex_);
            std::deque<PostedCall>& posted = posted_locked(domain);
            // A posted callback may run a nested loop (windows.show_modal)
            // whose turns run posted work too, taking calls this pass
            // counted: the pass ends when the queue is empty.
            if (posted.empty()) {
                break;
            }
            call = std::move(posted.front());
            posted.pop_front();
            const ObjectSlot* found = object_slot_locked(call.target);
            // The posted reference keeps the target's identity live. A
            // caller that released once too often took that reference: the
            // call is dropped (its callback still released) and the stale
            // identity never dereferenced (N5).
            reference_live = found != nullptr;
            if (reference_live) {
                target = (*found).object;
            }
        }
        if (target && (*target).is_alive()) {
            gf_event event{};
            event.struct_size = sizeof(gf_event);
            event.sender = call.target;
            event.name.data = "invoke";
            event.name.size = 6U;
            const CallbackFrame frame{GF_SHADOW_FRAME_KIND_POSTED_CALLBACK, frame_subject(target.get()),
                                      std::string_view{}};
            static_cast<void>((*call.callback).invoke(frame, event));
            ++invoked;
        }
        call.callback.reset();
        target.reset();
        // Gives back the posted reference, when it still exists.
        if (reference_live) {
            static_cast<void>(release(call.target, SlotIdentity{GF_TABLE_DISPATCH, 1U}));
        }
    }
    WindowDispatcher wake;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        if (!posted_locked(domain).empty()) {
            wake = wake_locked(domain);
        }
    }
    post_wake(wake, domain);
    unbind_if_idle();
    return invoked;
}

// ---------------------------------------------------------------------------
// The window run.

gf_status HandleRegistry::begin_run(gf_object root, SlotIdentity slot) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    if (running_) {
        return fail(GF_STATUS_INVALID_STATE, slot, "a window is already running");
    }
    running_ = true;
    run_root_ = root;
    return GF_STATUS_OK;
}

void HandleRegistry::set_run_window(const ApplicationWindowHandle& window) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    run_window_ = window;
}

void HandleRegistry::set_run_wake(std::function<void()> wake) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    run_wake_ = std::move(wake);
    if (!posted_.empty() || !deferred_.empty()) {
        static_cast<void>(wake_locked(ui_domain));
    }
}

void HandleRegistry::end_run() {
    std::function<void()> wake;
    {
        const gui_forms::detail::ProcessLock lock(mutex_);
        running_ = false;
        run_root_ = 0U;
        run_window_ = ApplicationWindowHandle{};
        wake.swap(run_wake_);
    }
    // The old wake is destroyed without the lock.
}

gf_status HandleRegistry::running_window(gf_object root, SlotIdentity slot, ApplicationWindowHandle& window) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    if (!running_ || run_root_ != root) {
        return fail(GF_STATUS_INVALID_STATE, slot, "the object is not the root of the running window");
    }
    window = run_window_;
    return GF_STATUS_OK;
}

gf_status HandleRegistry::current_run(SlotIdentity slot, gf_object& root, ApplicationWindowHandle& window) {
    const gui_forms::detail::ProcessLock lock(mutex_);
    if (!running_) {
        return fail(GF_STATUS_INVALID_STATE, slot, "no window is running");
    }
    root = run_root_;
    window = run_window_;
    return GF_STATUS_OK;
}

// ---------------------------------------------------------------------------
// Shared helpers.

namespace {

// The registry, made on first use. A racing first use makes one more and
// deletes it (making one has no effect beyond its storage).
std::atomic<HandleRegistry*> registry_instance{nullptr};

// The module's end (its unload, or the process's end): an idle registry, one
// holding no object, subscription, posted call or running window and so no
// callback, is deleted, so unloading the library leaves nothing of it behind
// (gui_forms_abi_module_unload under LeakSanitizer). A registry still holding
// any of them is left alive, as before, so no callback is released by a
// static destructor at exit. A use after this makes a new registry.
struct RegistryEnd final {
    RegistryEnd() noexcept = default;
    RegistryEnd(const RegistryEnd&) = delete;
    RegistryEnd& operator=(const RegistryEnd&) = delete;
    ~RegistryEnd() {
        HandleRegistry* const found = registry_instance.load(std::memory_order_acquire);
        if (found == nullptr || !(*found).idle_at_module_end()) {
            return;
        }
        HandleRegistry* expected = found;
        if (registry_instance.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) {
            delete found;
        }
    }
};

RegistryEnd registry_end;

} // namespace

namespace {

// A new registry for registry(); only memory can fail, behind its gate.
HandleRegistry* make_registry() {
    HandleRegistry* const made = new HandleRegistry();
    return made;
}

} // namespace

// Not a ProcessStatic: RegistryEnd deletes an idle registry at the module's
// end and a later use makes a new one (gui_forms_abi_module_unload).
HandleRegistry& registry() noexcept {
    HandleRegistry* const found = registry_instance.load(std::memory_order_acquire);
    if (found != nullptr) {
        return *found;
    }
    HandleRegistry* const made = gui_forms::detail::call_failing_fast("abi.registry.make", &make_registry);
    HandleRegistry* expected = nullptr;
    if (registry_instance.compare_exchange_strong(expected, made, std::memory_order_acq_rel)) {
        return *made;
    }
    delete made;
    return *expected;
}

namespace {

// The calling thread's copy of the whole what() of the exception a slot
// classified, which the ErrorRecord's 200 bytes could not hold. Written by
// the classifier inside the gate's handler and read by fail_with_record
// right after the gate returns, on the same thread; pending says the copy
// belongs to the failure being filed (a gate built without exceptions never
// classifies). thread_local in this module: the classifier, the gates and
// fail_with_record are all this library's.
struct SlotMessage final {
    bool pending = false;
    std::uint32_t size = 0U;
    std::array<char, failure_message_capacity> text{};
};

thread_local SlotMessage slot_message;

// Copies text, cut at a whole UTF-8 sequence, into the slot message.
void keep_slot_message(const std::string_view text) noexcept {
    SlotMessage& message = slot_message;
    const std::size_t size = utf8_prefix_length(text, failure_message_capacity);
    if (size != 0U) {
        std::memcpy(message.text.data(), text.data(), size);
    }
    message.size = static_cast<std::uint32_t>(size);
    message.pending = true;
}

// The status the C ABI gives the exception being handled (N6), whichever
// table reached it; its what() goes to the slot message. recognised is
// false for an exception that is not a std::exception (STXlib keeps its own
// foreign_exception classification for it).
struct ExceptionOutcome final {
    gf_status status = GF_STATUS_INTERNAL;
    bool recognised = false;
};

ExceptionOutcome classify_current_exception() noexcept {
    try {
        throw;
    } catch (const std::bad_alloc&) {
        keep_slot_message("out of memory");
        return ExceptionOutcome{GF_STATUS_OUT_OF_MEMORY, true};
    } catch (const WrongThreadError& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_WRONG_THREAD, true};
    } catch (const DisposedError& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_DISPOSED, true};
    } catch (const std::invalid_argument& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_INVALID_ARGUMENT, true};
    } catch (const std::out_of_range& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_INVALID_ARGUMENT, true};
    } catch (const std::length_error& error) {
        // The core reports its size and count limits as length_error.
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_LIMIT_EXCEEDED, true};
    } catch (const std::logic_error& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_INVALID_STATE, true};
    } catch (const std::exception& error) {
        keep_slot_message(error.what());
        return ExceptionOutcome{GF_STATUS_INTERNAL, true};
    } catch (...) {
        keep_slot_message("an unknown exception reached the C ABI");
        return ExceptionOutcome{GF_STATUS_INTERNAL, false};
    }
}

// STXlib's nearest kind for a status the classifier gives.
stxlib::ErrorKind error_kind_of(const gf_status status) noexcept {
    switch (status) {
    case GF_STATUS_OUT_OF_MEMORY:
        return stxlib::ErrorKind::out_of_memory;
    case GF_STATUS_WRONG_THREAD:
        return stxlib::ErrorKind::wrong_thread;
    case GF_STATUS_DISPOSED:
        return stxlib::ErrorKind::disposed;
    case GF_STATUS_INVALID_ARGUMENT:
        return stxlib::ErrorKind::invalid_argument;
    case GF_STATUS_LIMIT_EXCEEDED:
        return stxlib::ErrorKind::limit_exceeded;
    default:
        // INVALID_STATE and INTERNAL: a broken invariant.
        return stxlib::ErrorKind::internal_failure;
    }
}

// STXlib's classifier hook (gate.hpp): runs inside the gate's handler.
bool classify_slot_exception(void* const context, stxlib::ExceptionClass& decided) noexcept {
    static_cast<void>(context);
    const ExceptionOutcome outcome = classify_current_exception();
    if (!outcome.recognised) {
        return false;
    }
    decided.kind = error_kind_of(outcome.status);
    decided.code = static_cast<stxlib::u32>(outcome.status);
    return true;
}

// The message of the failure being filed: the classifier's whole copy when
// it is pending, else fallback. Clears the pending mark. The view borrows
// the thread's slot message or fallback's storage.
std::string_view take_slot_message(const std::string_view fallback GUI_FORMS_LIFETIMEBOUND) noexcept {
    SlotMessage& message = slot_message;
    if (!message.pending) {
        return fallback;
    }
    message.pending = false;
    const std::string_view kept(message.text.data(), message.size);
    return kept;
}

// The status a failure is filed with: an exception with no status of its
// own is the native exception a binding reflects, when reflection is on.
gf_status filed_status(const gf_status status) noexcept {
    if (status == GF_STATUS_INTERNAL && detail::exception_reflection()) {
        return GF_STATUS_NATIVE_EXCEPTION;
    }
    return status;
}

static_assert(GF_STATUS_NATIVE_EXCEPTION == detail::failure_native_exception_status);
static_assert(GF_FAILURE_SITE_CAPACITY == detail::failure_site_capacity);
static_assert(GF_FAILURE_MESSAGE_CAPACITY == detail::failure_snapshot_message_capacity);
static_assert(failure_message_capacity == detail::failure_snapshot_message_capacity);
static_assert(GF_SHADOW_FRAME_KIND_LIBRARY_CALL == static_cast<std::uint32_t>(ShadowFrameKind::library_call));

} // namespace

const stxlib::ExceptionClassifier slot_classifier{&classify_slot_exception, nullptr};

gf_status fail_with_record(const SlotIdentity slot, const stxlib::ErrorRecord& record) noexcept {
    const stxlib::u32 code = record.code();
    const gf_status status = filed_status(code != 0U ? static_cast<gf_status>(code) : GF_STATUS_INTERNAL);
    const std::string_view message = take_slot_message(platform::standard_text(record.message()));
    const detail::FailureBoundary boundary{detail::c_abi_failure_site, status, slot.table_id, slot.slot_index};
    detail::record_failure_snapshot(boundary, message, record);
    const gf_status failed = fail(status, slot, message);
    return failed;
}

gf_status fail_with_current_exception(const SlotIdentity slot) noexcept {
    const ExceptionOutcome outcome = classify_current_exception();
    const gf_status status = filed_status(outcome.status);
    const std::string_view message = take_slot_message("an unknown exception reached the C ABI");
    const detail::FailureBoundary boundary{detail::c_abi_failure_site, status, slot.table_id, slot.slot_index};
    detail::record_failure_snapshot(boundary, message);
    const gf_status failed = fail(status, slot, message);
    return failed;
}

gf_status fail_with_current_exception(const SlotIdentity slot, const stxlib::ShadowReference parked) noexcept {
    const ExceptionOutcome outcome = classify_current_exception();
    const gf_status status = filed_status(outcome.status);
    const std::string_view message = take_slot_message("an unknown exception reached the C ABI");
    const detail::FailureBoundary boundary{detail::c_abi_failure_site, status, slot.table_id, slot.slot_index};
    detail::record_failure_snapshot(boundary, message, parked);
    const gf_status failed = fail(status, slot, message);
    return failed;
}

gf_status read_text(gf_utf8_view view, SlotIdentity slot, std::string_view& text) noexcept {
    if (view.data == nullptr && view.size != 0U) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "text has a size but no data");
    }
    if (view.size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "text is larger than the address space");
    }
    const std::string_view candidate = view.size == 0U
        ? std::string_view{} : std::string_view(view.data, static_cast<std::size_t>(view.size));
    // The text module's strict validator, the library's one (N7).
    const Utf8ValidationResult validation = validate_utf8(candidate);
    if (!validation.valid()) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "text is not well-formed UTF-8");
    }
    text = candidate;
    return GF_STATUS_OK;
}

gf_status write_text(std::string_view text, char* buffer, std::uint64_t capacity, std::uint64_t* required,
                     SlotIdentity slot) noexcept {
    if (required == nullptr || (buffer == nullptr && capacity != 0U)) {
        return fail(GF_STATUS_INVALID_ARGUMENT, slot, "a text output needs a size output, and a buffer "
                                                      "unless its capacity is zero");
    }
    *required = text.size();
    CallerBuffer output(buffer, capacity);
    if (output.append(text).refused) {
        return fail(GF_STATUS_BUFFER_TOO_SMALL, slot, "the buffer is smaller than the text");
    }
    return GF_STATUS_OK;
}

} // namespace gui_forms::abi1

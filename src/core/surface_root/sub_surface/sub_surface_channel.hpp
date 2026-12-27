#pragma once

#include "gui_forms/surface_root/sub_surface/sub_surface.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include "sub_surface_let_go.hpp"

#include "../../allocation/process_scope/content_run.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <stxlib/threads.hpp>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms::detail {

// One queued input event and the sequence post_input gave it.
struct SubSurfaceInputRecord final {
    std::uint64_t sequence{};
    SubSurfaceInput input{};
};

// What a sub-surface's thread and its parent share (design note sections 2
// and 9). Every field is read and written under `mutex`. Lock order: a
// poster's own locks, then the sub-surface dispatcher's, then this one (its
// wake handler takes it); neither side posts or calls into a SurfaceRoot
// while holding it.
struct SubSurfaceChannel final {
    stxlib::Mutex mutex;
    // Signalled on a new configuration, a stop request, and every dispatch
    // or paint wake of the sub-surface.
    stxlib::ConditionVariable wake;
    // The newest configuration not yet applied.
    std::optional<SubSurfaceConfiguration> pending{};
    // Input not yet dispatched, in posting order. The loop swaps the whole
    // vector with its own empty one, so both keep their capacity.
    std::vector<SubSurfaceInputRecord> inputs{};
    std::uint64_t next_input_sequence{1};
    // Where unhandled keys go (SubSurfaceThread::set_key_return): the
    // parent's dispatcher, and the target, held weakly so a released host
    // receives nothing.
    WindowDispatcher key_return_dispatcher{};
    std::weak_ptr<SubSurfaceKeyReturn> key_return{};
    // Where requests go (SubSurfaceThread::set_request_target), held weakly
    // as the key return is, and the id the next request takes.
    WindowDispatcher request_dispatcher{};
    std::weak_ptr<SubSurfaceRequestTarget> request_target{};
    std::uint64_t next_request_id{1};
    // The parent's answers not yet handed to the tree, in posting order;
    // swapped whole into the loop as the input is.
    std::vector<SurfaceRequestOutcome> outcomes{};
    // Where semantic snapshot notices go (SubSurfaceThread::set_semantics_listener),
    // the newest snapshot published, and whether a notice is posted and not
    // yet answered by take_semantics (one notice stands for every
    // publication until then).
    WindowDispatcher semantics_dispatcher{};
    std::weak_ptr<SubSurfaceSemanticsListener> semantics_listener{};
    std::shared_ptr<const SemanticSnapshot> semantics{};
    bool semantics_notice_pending{};
    // Whether the loop builds a snapshot at the next turn whose semantic
    // generation moved (true until the first is built, then set again by
    // take_semantics and a live listener), and whether the generation moved
    // since the newest published one while none was wanted (N44).
    bool semantics_wanted{true};
    bool semantics_stale{};
    // Where the notice of the thread ending on its own goes
    // (SubSurfaceThread::set_end_listener), held weakly.
    WindowDispatcher end_dispatcher{};
    std::weak_ptr<SubSurfaceEndListener> end_listener{};
    // The newest text input caret, in the sub-surface's coordinates.
    stxlib::Optional<Rect> text_input_caret{};
    bool stop_requested{};
    // The sub-surface thread's synchronous invokes, revoked by stop() before
    // it joins (detail::RevocableInvokes). Made with the channel, named by
    // the thread at its start; guarded by its own leaf mutex, not `mutex`.
    std::shared_ptr<RevocableInvokes> revocable_invokes{gui_forms::detail::make_library_shared<RevocableInvokes>()};
    // A dispatch or paint wake arrived since the loop last looked.
    bool signalled{};
    SubSurfaceState state{SubSurfaceState::starting};
    // Set by the thread as its last act on the channel, with `ended`
    // notified under the mutex; stop() waits on it for the termination
    // grace.
    bool thread_ended{};
    stxlib::ConditionVariable ended;
    // Set by stop() when the grace passed first: the thread, at its end,
    // leaves the state as abandoned and only leaves the abandoned count.
    bool abandoned{};
    // Set once the tree is built (state running).
    WindowDispatcher dispatcher{};
    // The content's let-go hook (SubSurfaceContent::let_go_hook), taken and
    // run once by SubSurfaceThread::state when STXlib lets the run go
    // unreclaimed. Null for other content, and once taken.
    std::shared_ptr<SubSurfaceLetGo> let_go{};
    // On a ManagedThread, from the run's start (begin_content_run): marked
    // let go by whatever ends the run but its own return.
    std::shared_ptr<ContentRun> content_run{};
    std::string failure{};
    SubSurfaceStatistics statistics{};
};

// The sub-surface's dispatch and paint wake handler: marks the channel and
// wakes the loop. It runs on whichever thread posted, under the
// dispatcher's lock, and takes only the channel's.
class SignalSubSurfaceChannel final {
public:
    explicit SignalSubSurfaceChannel(std::shared_ptr<SubSurfaceChannel> channel) noexcept
        : channel_(std::move(channel)) {}
    void operator()() const {
        const stxlib::ScopedLock lock((*channel_).mutex);
        (*channel_).signalled = true;
        (*channel_).wake.notify_one();
    }

private:
    std::shared_ptr<SubSurfaceChannel> channel_;
};

} // namespace gui_forms::detail

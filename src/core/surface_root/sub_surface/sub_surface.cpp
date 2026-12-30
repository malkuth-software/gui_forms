#include "gui_forms/surface_root/sub_surface/sub_surface.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/scheduler/display_timing/display_timing.hpp"

#include "published_changes.hpp"
#include "sub_surface_alerts.hpp"
#include "sub_surface_channel.hpp"
#include "sub_surface_tool_tips.hpp"
#include "../../dispatcher/access/dispatcher_access.hpp"
#include "../../dispatcher/state/dispatcher_state.hpp"
#include "../../content/execution/library_thread_key.hpp"
#include "../../content/execution/managed_run.hpp"
#include "../../threading/start_thread.hpp"
#include "../../failure/proven_calls.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <optional>
#include <stxlib/clocks.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/threads.hpp>
#include <system_error>
#include <utility>

namespace gui_forms {

namespace {

// The earliest time at which the loop's display time (LiveSurfacePacer::
// display_time: the vertical blank after now, plus one refresh under
// inventory pacing) reaches `display`, a deadline of the frame schedule,
// which the loop polls at display time. Sleeping until `display` itself
// overslept by that lead: up to two refreshes under inventory pacing, which
// the system timer's grain (15.6 ms on Windows) rounded up further, so a
// timer stepping every display frame was polled about every other one and
// its late polls coalesced steps (COLDSTONE pace run, 2026-12-02: the tile
// sweep at 28.5 live frames a second, the market board at 55 of 60). The
// wake is the vertical blank before the one the deadline's frame is shown
// at: any time from it on, the next blank is that one. Without a
// presenter's timing the display time is now, and the wake is `display`.
[[nodiscard]] FrameTime wake_for_display_time(FrameTime display, const LiveDisplayTiming& timing,
                                              LivePacing pacing) noexcept {
    if (timing.source == LiveTimingSource::none || timing.refresh_period <= FrameInterval::zero()) {
        return display;
    }
    const FrameInterval period = timing.refresh_period;
    const FrameInterval lead = pacing == LivePacing::inventory ? period : FrameInterval::zero();
    // The first vertical blank at or after the one the deadline asks for.
    const FrameTime shown = next_on_grid(timing.last_vblank, period, display - lead - FrameInterval(1));
    const FrameTime wake = shown - period;
    return wake;
}

} // namespace

void SubSurfaceContent::root_started(const WindowDispatcher&) {}

void SubSurfaceContent::apply_update(SubSurfaceContentUpdate&) {}

ContentExecution SubSurfaceContent::execution() const {
    const ContentExecution result = ContentExecution::managed_thread();
    return result;
}

void SubSurfaceContent::abandoned() noexcept {}

const detail::LibraryThreadKey* SubSurfaceContent::library_thread_key() const noexcept { return nullptr; }

std::shared_ptr<detail::SubSurfaceLetGo> SubSurfaceContent::let_go_hook() const {
    const std::shared_ptr<detail::SubSurfaceLetGo> none;
    return none;
}

SubSurface::SubSurface(Control::Ptr root, std::shared_ptr<ApplicationResources> resources)
    : SurfaceRoot(std::move(root), Size{}, std::move(resources)) {
    if (!owned_resources()) {
        throw std::invalid_argument("GUI.Forms sub-surface requires application resources");
    }
    if (!(*owned_resources()).check_access()) {
        throw std::logic_error("GUI.Forms sub-surface resources belong to another thread");
    }
    if (!owned_root()) {
        throw std::invalid_argument("GUI.Forms sub-surface requires a retained root control");
    }
    if ((*owned_root()).parent()) {
        throw std::logic_error("GUI.Forms sub-surface root may not already have a parent");
    }
    if (!(*owned_root()).is_alive()) {
        throw std::logic_error("GUI.Forms sub-surface root may not be disposed");
    }
    // Tooltips are asked of the parent (design note section 15).
    std::unique_ptr<detail::SubSurfaceToolTipRequester> requester =
        std::make_unique<detail::SubSurfaceToolTipRequester>(*this);
    requester_ = requester.get();
    owned_tool_tips() = std::move(requester);
    // So are alerts.
    std::unique_ptr<detail::SubSurfaceAlertRequester> alerts =
        std::make_unique<detail::SubSurfaceAlertRequester>(*this);
    alert_requester_ = alerts.get();
    owned_alerts() = std::move(alerts);
    // Inactive until keyboard focus enters from the host (enter_focus), and
    // no wrap-around: Tab past the last stop goes back to the parent.
    owned_active() = false;
    publish_surface_facts();
    owned_focus_wraps() = false;
    // No damage yet: the root has no size until the first configuration
    // (apply_size damages the whole region then).
    attach_subtree(owned_root(), {});
    // Last: a constructor that throws never leaves itself registered. The
    // resources are this sub-surface's own, so a theme set on them (a
    // configuration's) reaches this root alone.
    (*owned_resources()).attach(*this);
}

SubSurface::~SubSurface() {
    // Nothing is asked of the parent while the tree goes.
    channel_.reset();
    (*owned_tool_tips()).shutdown();
    (*owned_alerts()).shutdown();
    release_tree();
    (*owned_resources()).detach(*this);
}

void SubSurface::apply_size(Size logical_size) {
    require_root_thread("sub-surface size");
    const bool was_empty = owned_client_extent().width() <= 0.0 || owned_client_extent().height() <= 0.0;
    const bool changed = resize_surface(logical_size);
    if (!changed || !was_empty) {
        return;
    }
    // From no size, everything is exposed.
    const Rect whole{0.0, 0.0, owned_client_extent().width(), owned_client_extent().height()};
    add_damage_all_planes(whole);
    owned_metrics().record_dirty_mark(whole.area());
}

void SubSurface::apply_scale(double scale) {
    require_root_thread("sub-surface scale");
    static_cast<void>(set_surface_scale(scale));
}

void SubSurface::enter_focus(SubSurfaceFocusEntry entry) {
    require_root_thread("sub-surface focus");
    set_active(true);
    if (entry == SubSurfaceFocusEntry::restore) {
        const Control::Ptr current = owned_focused().lock();
        if (!current || !eligible(current)) {
            static_cast<void>(move_focus(true));
        }
    } else if (request_focus(Control::Ptr{})) {
        // Traversal from no focus starts at the first or the last stop. A
        // validation that refuses to let the current control go keeps it.
        static_cast<void>(move_focus(entry == SubSurfaceFocusEntry::first));
    }
    // Focus may have stayed where it was: the thing under it is asked for
    // again now that the sub-surface is active.
    (*requester_).key_handled();
}

void SubSurface::leave_focus() {
    require_root_thread("sub-surface focus");
    set_active(false);
    (*requester_).focus_left();
}

namespace {

using detail::clip_pixels;
using detail::PixelRectangle;
using detail::unite_pixels;

// The device pixels `logical` touches at `scale`, rounded outward and
// clipped to a width by height surface.
[[nodiscard]] PixelRectangle device_pixels_of(Rect logical, double scale, std::uint32_t width,
                                              std::uint32_t height) noexcept {
    PixelRectangle result;
    if (logical.empty() || !logical.finite()) {
        return result;
    }
    const double left = std::clamp(std::floor(logical.x * scale), 0.0, static_cast<double>(width));
    const double top = std::clamp(std::floor(logical.y * scale), 0.0, static_cast<double>(height));
    const double right =
        std::clamp(std::ceil((logical.x + logical.width) * scale), 0.0, static_cast<double>(width));
    const double bottom =
        std::clamp(std::ceil((logical.y + logical.height) * scale), 0.0, static_cast<double>(height));
    result.left = gui_forms::detail::saturating_cast<std::uint32_t>(left);
    result.top = gui_forms::detail::saturating_cast<std::uint32_t>(top);
    result.right = gui_forms::detail::saturating_cast<std::uint32_t>(right);
    result.bottom = gui_forms::detail::saturating_cast<std::uint32_t>(bottom);
    return result;
}

// Copies the rows of `area` from one BGRA8 buffer to another. Both buffers
// hold at least area.bottom rows of at least area.right pixels; they do not
// overlap (two distinct allocations).
void copy_pixel_rows(const BorrowedSpan<std::byte> source, std::size_t source_row_bytes,
                     const BorrowedMutableSpan<std::byte> destination, std::size_t destination_row_bytes,
                     PixelRectangle area) noexcept {
    const std::size_t row_offset = static_cast<std::size_t>(area.left) * 4U;
    const std::size_t row_length = static_cast<std::size_t>(area.right - area.left) * 4U;
    for (std::uint32_t row = area.top; row < area.bottom; ++row) {
        const std::byte* const from = source.data() + static_cast<std::size_t>(row) * source_row_bytes + row_offset;
        std::byte* const to =
            destination.data() + static_cast<std::size_t>(row) * destination_row_bytes + row_offset;
        std::memcpy(to, from, row_length);
    }
}

// Posted to the parent's dispatcher with one unhandled key: delivers it to
// the key return target on the parent's thread, unless the parent released
// the target first.
class DeliverReturnedKey final {
public:
    DeliverReturnedKey(std::weak_ptr<SubSurfaceKeyReturn> target, const KeyEvent& event,
                       std::uint64_t sequence) noexcept
        : target_(std::move(target)), event_(event), sequence_(sequence) {}
    void operator()() const {
        const std::shared_ptr<SubSurfaceKeyReturn> target = target_.lock();
        if (!target) {
            return;
        }
        (*target).return_unhandled_key(event_, sequence_);
    }

private:
    std::weak_ptr<SubSurfaceKeyReturn> target_;
    KeyEvent event_{};
    std::uint64_t sequence_{};
};

// Posted to the parent's dispatcher when the sub-surface published a
// semantic snapshot: tells the listener on the parent's thread, unless the
// parent released it first.
class NoticeSemantics final {
public:
    explicit NoticeSemantics(std::weak_ptr<SubSurfaceSemanticsListener> target) noexcept
        : target_(std::move(target)) {}
    void operator()() const {
        const std::shared_ptr<SubSurfaceSemanticsListener> target = target_.lock();
        if (!target) {
            return;
        }
        (*target).sub_surface_semantics_changed();
    }

private:
    std::weak_ptr<SubSurfaceSemanticsListener> target_;
};

// Posted to the parent's dispatcher when the thread ended on its own:
// tells the listener on the parent's thread, unless the parent released it
// first.
class NoticeEnd final {
public:
    explicit NoticeEnd(std::weak_ptr<SubSurfaceEndListener> target) noexcept : target_(std::move(target)) {}
    void operator()() const {
        const std::shared_ptr<SubSurfaceEndListener> target = target_.lock();
        if (!target) {
            return;
        }
        (*target).sub_surface_ended();
    }

private:
    std::weak_ptr<SubSurfaceEndListener> target_;
};

// How long a frame waits before trying again for a LiveSurface buffer when
// the presenter holds every one, under display pacing (rare: three buffers by
// default).
constexpr std::chrono::milliseconds publish_retry_interval{4};
// Under inventory pacing a refused buffer is the normal bound: the
// presenter's tick or report gives one back and its presented wake turns the
// loop. This retry only covers a buffer a reader's lease kept, which no wake
// announces.
constexpr std::chrono::milliseconds inventory_retry_interval{50};

// The loop's wait predicate, under the channel's mutex: a stop, a
// configuration, a wake, input or an outcome is waiting.
bool loop_has_work(const void* const context) noexcept {
    const detail::SubSurfaceChannel& channel = *static_cast<const detail::SubSurfaceChannel*>(context);
    return channel.stop_requested || channel.pending || channel.signalled || !channel.inputs.empty() ||
           !channel.outcomes.empty();
}

} // namespace

namespace detail {

class SubSurfaceLoop;

// What a ManagedThread's run shares with its root (content_execution.hpp):
// made by the parent from the process heap, freed by the root's hook. The
// loop is the run's until run() lets it go (then null); the channel is held
// so the hook can record a kill or a crash.
struct ManagedSubSurfaceRun final : public LibraryAllocated {
    SubSurfaceLoop* loop{};
    std::shared_ptr<SubSurfaceChannel> channel{};
};

// One sub-surface's thread: everything here is that thread's, from the
// moment run() starts until it returns and destroys the loop.
class SubSurfaceLoop final : public LibraryAllocated {
public:
    SubSurfaceLoop(std::shared_ptr<detail::SubSurfaceChannel> channel,
                   std::unique_ptr<SubSurfaceContent> content, std::shared_ptr<LiveSurface> surface,
                   std::shared_ptr<const Theme> theme, std::shared_ptr<const Theme> user_theme,
                   std::unique_ptr<PaintFramebuffer> text_measure, std::chrono::milliseconds beat) noexcept
        : channel_(std::move(channel)), content_(std::move(content)), surface_(std::move(surface)),
          theme_(std::move(theme)), user_theme_(std::move(user_theme)), text_measure_(std::move(text_measure)),
          beat_(beat), pacer_(surface_) {}

    // The thread's entry. Owns the loop and destroys it before returning, so
    // the content, its controls and both framebuffers die on this thread.
    // `managed` is the ManagedThread's record (null on a GUI.Forms thread):
    // its loop is cleared once the loop is gone.
    static void run(std::unique_ptr<SubSurfaceLoop> loop, ManagedSubSurfaceRun* managed) noexcept;
    // The STXlib thread's body: takes the loop (`context`) and runs it.
    static void thread_main(const stxlib::StopSignal& stop, void* context) noexcept;
    // The ManagedThread's body (`context` is the ManagedSubSurfaceRun), and
    // its root's hook: the run ended, was killed or crashed.
    static void managed_main(const stxlib::StopSignal& stop, void* context) noexcept;
    static void managed_reclaimed(void* context, stxlib::ManagedThreadState state) noexcept;
    // The run's abandon notice (stxlib::ManagedThread::set_abandoned): it
    // crashed or was let go before its root, so its root's hook may never
    // run; the end is recorded and told from here.
    static void managed_abandoned(void* context, stxlib::ManagedThreadState state) noexcept;

private:
    // Builds the tree and runs the loop until stopped. Exceptions leave the
    // thread as `failed` through run().
    void run_tree();
    // Waits for a configuration, a stop request, a wake or the root's next
    // frame request. Returns false on a stop request.
    [[nodiscard]] bool wait(const SubSurface& root, std::optional<SubSurfaceConfiguration>& configuration);
    void apply(SubSurface& root, SubSurfaceConfiguration& configuration);
    // Dispatches the input taken by wait(), in posting order, and returns
    // the keys the tree left unhandled to the parent.
    void dispatch_inputs(SubSurface& root);
    // Hands the parent's answers taken by wait() to the root, in order.
    void deliver_outcomes(SubSurface& root);
    void produce(SubSurface& root);
    // Inventory pacing: paints whenever the tree is dirty and a buffer is
    // free; with none free, the dirt waits for a buffer (WOULD_BLOCK).
    void produce_by_inventory(SubSurface& root);
    // Paints the root's damage into the framebuffer and adds it to what is
    // not yet published.
    void paint_frame(SubSurface& root);
    void publish();
    // Publishes the root's text input caret when it changed.
    void publish_caret(SubSurface& root);
    // Publishes a semantic snapshot of the tree when its semantic generation
    // moved since the last one, and tells the parent (design note section 5).
    void publish_semantics(SubSurface& root);
    void record_end(SubSurfaceState state, std::string failure) noexcept;
    // A killed run's loop, at its root: lets go of what it shares with the
    // rest of the process and leaks the rest, its content's and tree's
    // memory with the arena (no destructor of the content runs).
    void orphan() noexcept;

    std::shared_ptr<detail::SubSurfaceChannel> channel_;
    std::unique_ptr<SubSurfaceContent> content_;
    std::shared_ptr<LiveSurface> surface_;
    std::shared_ptr<const Theme> theme_;
    // The parent's layered user theme, or null; immutable and shared.
    std::shared_ptr<const Theme> user_theme_;
    std::unique_ptr<PaintFramebuffer> text_measure_;
    std::unique_ptr<PaintFramebuffer> framebuffer_{};
    // A ManagedThread's heartbeat budget halved (zero on a GUI.Forms thread
    // or without one): the longest the loop waits idle between heartbeats.
    std::chrono::milliseconds beat_{};
    std::uint64_t content_epoch_{};
    double scale_{1.0};
    // The LiveSurface's description, as this thread last set it.
    std::uint32_t surface_width_{};
    std::uint32_t surface_height_{};
    bool surface_opaque_{};
    bool configured_{};
    // A configuration (a new content epoch) applied since the last frame:
    // its frame is produced at once, not at the pacer's next tick, so the
    // parent's frame painted with that epoch finds it at its present.
    bool epoch_due_{};
    // The framebuffer pixels painted but not yet published.
    PixelRectangle unpublished_{};
    // The next publication copies the whole framebuffer (first frame of a
    // LiveSurface epoch).
    bool publish_whole_{};
    stxlib::Optional<FrameTime> retry_at_{};
    // What each recent publication changed, for buffer age: a buffer handed
    // back gets only what it missed, never the whole frame unless its age is
    // unknown. Cleared at each LiveSurface epoch.
    detail::PublishedChanges published_changes_{};
    // The parent's choice (SubSurfaceConfiguration::pacing); inventory until
    // the first configuration says otherwise.
    LivePacingPolicy pacing_{};
    // Under display pacing: at most one frame per display frame, the next
    // paint waiting until the window showed the last one, or one and a half
    // refreshes. Under inventory pacing only its display time is used, for
    // motion.
    LiveSurfacePacer pacer_;
    stxlib::Optional<FrameTime> pacing_wake_{};
    // The display time the frame schedule was last polled at.
    FrameTime motion_time_{};
    // The input wait() took from the channel; empty between turns.
    std::vector<detail::SubSurfaceInputRecord> inputs_{};
    std::vector<SurfaceRequestOutcome> outcomes_{};
    stxlib::Optional<Rect> published_caret_{};
    // The tree's semantic generation at the last published snapshot; zero
    // before the first (generations start at one).
    std::uint64_t published_semantic_generation_{};
};

namespace {

// Sub-surface threads abandoned and still running, process-wide: a
// constant-initialized atomic of a trivial type, so an abandoned thread
// that returns during static destruction may still decrement it.
constinit std::atomic<std::uint64_t> abandoned_sub_surface_count{0U};

// stop()'s wait predicate, under the channel's mutex: the thread is done
// with the channel.
bool sub_surface_thread_ended(const void* const context) noexcept {
    const SubSurfaceChannel& channel = *static_cast<const SubSurfaceChannel*>(context);
    return channel.thread_ended;
}

// The managed run's record, begun on the run's thread before the content
// builds. A run its owner killed or let go first is let go from the start.
void begin_content_run(SubSurfaceChannel& channel) {
    const std::shared_ptr<ContentRun> run = ContentRun::begin();
    const stxlib::ScopedLock lock(channel.mutex);
    channel.content_run = run;
    if (channel.state != SubSurfaceState::starting) {
        (*run).let_go();
    }
}

// The run was killed, crashed or let go: what it made is gone or may go at
// any time. The caller holds the channel's mutex. Nothing before the run
// began, or on a GUI.Forms thread, whose memory is the process heap's.
void let_go_content_run_locked(const SubSurfaceChannel& channel) noexcept {
    if (channel.content_run) {
        (*channel.content_run).let_go();
    }
}

// The loop, its tree and its content are destroyed: the record ends on the
// run's thread. The channel keeps it, for a kill that finds the run before
// its thread has returned (managed_reclaimed).
void end_content_run(SubSurfaceChannel& channel) noexcept {
    std::shared_ptr<ContentRun> run;
    {
        const stxlib::ScopedLock lock(channel.mutex);
        run = channel.content_run;
    }
    if (run) {
        (*run).end();
    }
}

} // namespace

void SubSurfaceLoop::thread_main(const stxlib::StopSignal& stop, void* const context) noexcept {
    // The channel's stop_requested ends the loop; STXlib ends the thread's
    // records after this returns.
    static_cast<void>(stop);
    // The thread keeps the scheduling class it inherits from the program,
    // neither raised nor lowered: when the system demotes the program, its
    // sub-surfaces follow.
    run(std::unique_ptr<SubSurfaceLoop>(static_cast<SubSurfaceLoop*>(context)), nullptr);
}

void SubSurfaceLoop::managed_main(const stxlib::StopSignal& stop, void* const context) noexcept {
    static_cast<void>(stop);
    ManagedSubSurfaceRun& managed = *static_cast<ManagedSubSurfaceRun*>(context);
    run(std::unique_ptr<SubSurfaceLoop>(managed.loop), &managed);
}

void SubSurfaceLoop::orphan() noexcept {
    // Shared with the parent or other threads: let go, so their counts are
    // right (the objects are the process heap's).
    channel_.reset();
    surface_.reset();
    theme_.reset();
    user_theme_.reset();
    // Made by the parent, but possibly half-used when the run was cut:
    // never destroyed. The content is told instead (its registry domain
    // ends there, for C content).
    static_cast<void>(text_measure_.release());
    static_cast<void>(framebuffer_.release());
    SubSurfaceContent* const content = content_.release();
    if (content != nullptr) {
        (*content).abandoned();
    }
}

// The root's hook (stxlib::ManagedThread::set_reclaimed): on the run's
// thread, or the supervisor's once a Worker is ended, with every allocation
// the process heap's. A run whose loop is gone ended by itself (it recorded
// its end); otherwise it was killed or crashed inside the loop: its loop is
// orphaned, its root's dispatcher sealed (a post or a synchronous invoke
// onto it from now on is refused or cancelled), and the end recorded and,
// unless the parent asked for the stop, told.
void SubSurfaceLoop::managed_reclaimed(void* const context, const stxlib::ManagedThreadState state) noexcept {
    std::unique_ptr<ManagedSubSurfaceRun> managed(static_cast<ManagedSubSurfaceRun*>(context));
    const std::shared_ptr<SubSurfaceChannel> channel = (*managed).channel;
    // First: what orphan() tells the content follows from it.
    if (state != stxlib::ManagedThreadState::ended) {
        const stxlib::ScopedLock lock((*channel).mutex);
        let_go_content_run_locked(*channel);
    }
    // Cut inside the loop: orphaned. A loop run() began to destroy is not
    // touched again (its rest goes with the arena).
    if ((*managed).loop != nullptr) {
        (*(*managed).loop).orphan();
        (*managed).loop = nullptr;
    }
    WindowDispatcher dispatcher;
    WindowDispatcher parent;
    std::weak_ptr<SubSurfaceEndListener> target;
    {
        const stxlib::ScopedLock lock((*channel).mutex);
        if (!(*channel).thread_ended) {
            if (state == stxlib::ManagedThreadState::crashed) {
                (*channel).state = SubSurfaceState::crashed;
                keep_failure_message((*channel).failure,
                                     "GUI.Forms sub-surface content crashed (SubSurfaceThread::managed_diagnostics)");
            } else if ((*channel).state != SubSurfaceState::killed) {
                (*channel).state = SubSurfaceState::killed;
            }
            if (!(*channel).stop_requested) {
                parent = (*channel).end_dispatcher;
                target = (*channel).end_listener;
            }
            (*channel).thread_ended = true;
            (*channel).ended.notify_all();
        }
        dispatcher = (*channel).dispatcher;
    }
    const std::shared_ptr<DispatcherState>& sealed = DispatcherHandleAccess::state(dispatcher);
    if (sealed) {
        close_dispatcher_state(*sealed);
    }
    if (target.expired()) {
        return;
    }
    try {
        static_cast<void>(parent.begin_invoke(NoticeEnd(std::move(target))));
    } catch (const std::exception&) {
        return;
    }
}

// On the supervisor's thread, with every allocation the process heap's (the
// supervisor is a plain thread). The run's loop may still be running (a spin
// let go at once) or never run again (a crash), so nothing of it is touched:
// the content run is let go, the end recorded and told, and the root's
// dispatcher sealed, as managed_reclaimed does. When the root runs later its
// hook finds the end recorded and tells nothing again; it alone frees the
// ManagedSubSurfaceRun.
void SubSurfaceLoop::managed_abandoned(void* const context, const stxlib::ManagedThreadState state) noexcept {
    const ManagedSubSurfaceRun& managed = *static_cast<const ManagedSubSurfaceRun*>(context);
    const std::shared_ptr<SubSurfaceChannel> channel = managed.channel;
    WindowDispatcher dispatcher;
    WindowDispatcher parent;
    std::weak_ptr<SubSurfaceEndListener> target;
    std::shared_ptr<SubSurfaceLetGo> hook;
    {
        const stxlib::ScopedLock lock((*channel).mutex);
        let_go_content_run_locked(*channel);
        if ((*channel).thread_ended) {
            return;
        }
        // The content's let-go hook, once, as SubSurfaceThread::state()
        // runs it at a look: outside the mutex below.
        hook.swap((*channel).let_go);
        if (state == stxlib::ManagedThreadState::crashed_abandoned) {
            (*channel).state = SubSurfaceState::crashed;
            keep_failure_message((*channel).failure,
                                 "GUI.Forms sub-surface content crashed (SubSurfaceThread::managed_diagnostics)");
        } else if ((*channel).state != SubSurfaceState::killed) {
            (*channel).state = SubSurfaceState::killed;
        }
        if (!(*channel).stop_requested) {
            parent = (*channel).end_dispatcher;
            target = (*channel).end_listener;
        }
        (*channel).thread_ended = true;
        (*channel).ended.notify_all();
        dispatcher = (*channel).dispatcher;
    }
    const std::shared_ptr<DispatcherState>& sealed = DispatcherHandleAccess::state(dispatcher);
    if (sealed) {
        close_dispatcher_state(*sealed);
    }
    if (hook) {
        (*hook).let_go();
    }
    if (target.expired()) {
        return;
    }
    try {
        static_cast<void>(parent.begin_invoke(NoticeEnd(std::move(target))));
    } catch (const std::exception&) {
        return;
    }
}

void SubSurfaceLoop::run(std::unique_ptr<SubSurfaceLoop> loop, ManagedSubSurfaceRun* const managed) noexcept {
    SubSurfaceState end = SubSurfaceState::stopped;
    std::string failure;
    // This thread's synchronous invokes can be revoked by the parent's stop
    // (SubSurfaceThread::stop), so they never hold its join.
    // The channel owns them; `channel` below keeps it past the clear.
    detail::set_thread_revocable_invokes((*(*loop).channel_).revocable_invokes.get());
    try {
        if (managed != nullptr) {
            begin_content_run(*(*loop).channel_);
        }
        (*loop).run_tree();
    } catch (const std::exception& error) {
        end = SubSurfaceState::failed;
        keep_failure_message(failure, error.what());
    } catch (...) {
        end = SubSurfaceState::failed;
        keep_failure_message(failure, "GUI.Forms sub-surface content threw a non-standard exception");
    }
    // The content and the framebuffers go here, on this thread; the channel
    // stays alive through the copy below.
    const std::shared_ptr<detail::SubSurfaceChannel> channel = (*loop).channel_;
    // The root's hook must not orphan a loop being destroyed.
    if (managed != nullptr) {
        (*managed).loop = nullptr;
    }
    loop.reset();
    // Last of the content's: its destructor may still make something.
    end_content_run(*channel);
    detail::set_thread_revocable_invokes(nullptr);
    // What reaches the parent from here is the process heap's (a
    // ManagedThread's arena goes when it ends; content_execution.hpp).
    const stxlib::ProcessHeapScope process_heap;
    WindowDispatcher parent;
    std::weak_ptr<SubSurfaceEndListener> target;
    bool abandoned = false;
    {
        const stxlib::ScopedLock lock((*channel).mutex);
        abandoned = (*channel).abandoned;
        if (!abandoned) {
            (*channel).state = end;
            // Copied into the process heap; a copy that cannot allocate
            // leaves the failure without its text.
            keep_failure_message((*channel).failure, failure.c_str());
        }
        // Only an end the parent did not ask for is told (a failure while
        // a stop is requested is the stop's: the parent joins and reads it).
        if (end == SubSurfaceState::failed && !(*channel).stop_requested) {
            parent = (*channel).end_dispatcher;
            target = (*channel).end_listener;
        }
        (*channel).thread_ended = true;
        (*channel).ended.notify_all();
    }
    // An abandoned thread's owner reported it already; it only leaves the
    // count. Its channel goes with `channel`, the last reference.
    if (abandoned) {
        abandoned_sub_surface_count.fetch_sub(1U, std::memory_order_acq_rel);
        return;
    }
    if (target.expired()) {
        return;
    }
    // Posted outside the channel's lock (lock order: the parent's dispatcher
    // is never taken under it). A parent that closed refuses the post, and a
    // post that cannot allocate is dropped: this thread has nowhere to
    // report either, and the parent still reads state() and failure().
    try {
        static_cast<void>(parent.begin_invoke(NoticeEnd(std::move(target))));
    } catch (const std::exception&) {
        return;
    }
}

void SubSurfaceLoop::run_tree() {
    std::shared_ptr<ApplicationResources> resources = gui_forms::detail::make_library_shared<ApplicationResources>();
    // A user theme is chosen before the first root shares the resources.
    if (user_theme_) {
        (*resources).set_user_theme(user_theme_);
    }
    (*resources).set_theme(theme_);
    Control::Ptr built = (*content_).build_root();
    if (!built) {
        throw std::invalid_argument("GUI.Forms sub-surface content built no root control");
    }
    // The root's dispatcher and wake handlers, and the presentation's wake,
    // are reached from the parent's thread: on a ManagedThread they are the
    // process heap's, never the arena's (content_execution.hpp). The tree
    // and what the content makes stay the run's.
    std::optional<stxlib::ProcessHeapScope> process_heap{};
    process_heap.emplace();
    const std::unique_ptr<SubSurface> held = std::make_unique<SubSurface>(std::move(built), std::move(resources));
    SubSurface& root = *held;
    root.channel_ = channel_;
    if (text_measure_) {
        root.set_text_metrics_provider(&(*text_measure_).painter());
    }
    root.set_dispatch_wake_handler(detail::SignalSubSurfaceChannel(channel_));
    root.set_paint_wake_handler(detail::SignalSubSurfaceChannel(channel_));
    // The window's presentation reports wake the loop for a paced frame;
    // disconnected when this scope ends, before the channel can go.
    LiveSurfaceWakeConnection presented =
        (*surface_).connect_presented_wake(detail::SignalSubSurfaceChannel(channel_));
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        (*channel_).dispatcher = root.dispatcher();
        (*channel_).state = SubSurfaceState::running;
    }
    process_heap.reset();
    (*content_).root_started(root.dispatcher());
    std::optional<SubSurfaceConfiguration> configuration;
    while (wait(root, configuration)) {
        // A turn is a heartbeat (a ManagedThread's heartbeat budget; nothing
        // on a GUI.Forms thread).
        stxlib::ManagedThread::heartbeat();
        const bool configured = static_cast<bool>(configuration);
        if (configured) {
            apply(root, *configuration);
            if ((*configuration).update) {
                (*content_).apply_update(*(*configuration).update);
                const stxlib::ScopedLock lock((*channel_).mutex);
                ++(*channel_).statistics.updates_applied;
            }
            configuration.reset();
        }
        dispatch_inputs(root);
        deliver_outcomes(root);
        const DispatchDrainResult drained = root.drain_posted_work();
        if (drained.remaining != 0U) {
            const stxlib::ScopedLock lock((*channel_).mutex);
            (*channel_).signalled = true;
        }
        // Motion ticks on display time (design note section 8): the
        // vertical blank the next frame would be shown at, never earlier
        // than the last one used (a host that re-arms its clock may move
        // the phase back).
        const FrameTime shown = pacer_.display_time(FrameClock::now());
        if (shown > motion_time_) {
            motion_time_ = shown;
        }
        static_cast<void>(root.poll_frame_schedule(motion_time_));
        root.flush();
        // After the flush, so the things are measured in the new
        // configuration.
        if (configured) {
            (*root.requester_).content_epoch_changed();
        }
        produce(root);
        publish_caret(root);
        publish_semantics(root);
        (*content_).turn_finished();
    }
    // Leaving the scope releases the tree on this thread (SubSurface's
    // destructor), before run() releases the content.
}

bool SubSurfaceLoop::wait(const SubSurface& root, std::optional<SubSurfaceConfiguration>& configuration) {
    // The schedule is polled at display time (run_tree), so its next wake is
    // a display time; the retry and the pacing wake are clock times.
    stxlib::Optional<FrameTime> deadline = root.next_wake();
    if (deadline.present()) {
        deadline.set(wake_for_display_time(*deadline.value(), (*surface_).presentation_record().timing, pacing_.pacing));
    }
    if (retry_at_.present() && (deadline.absent() || *retry_at_.value() < *deadline.value())) {
        deadline = retry_at_;
    }
    if (pacing_wake_.present() && (deadline.absent() || *pacing_wake_.value() < *deadline.value())) {
        deadline = pacing_wake_;
    }
    stxlib::ScopedLock lock((*channel_).mutex);
    detail::SubSurfaceChannel& channel = *channel_;
    if (deadline.absent() && beat_.count() == 0) {
        channel.wake.wait(lock, &loop_has_work, &channel);
    } else if (beat_.count() == 0) {
        // The frame clock and STXlib's interval clock are both the monotonic
        // clock; the wait takes the interval to the deadline.
        const FrameInterval left = *deadline.value() - FrameClock::now();
        const std::int64_t nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
        static_cast<void>(
            channel.wake.wait_for(lock, &loop_has_work, &channel, stxlib::Duration::nanoseconds(nanoseconds)));
    } else {
        // A ManagedThread with a heartbeat budget: an idle loop is not a
        // hung one, so it beats at least every half budget while it waits.
        const std::int64_t beat = std::chrono::duration_cast<std::chrono::nanoseconds>(beat_).count();
        for (;;) {
            std::int64_t slice = beat;
            if (deadline.present()) {
                const FrameInterval left = *deadline.value() - FrameClock::now();
                const std::int64_t until = std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
                slice = std::min(slice, std::max<std::int64_t>(until, 0));
            }
            const bool ready = channel.wake.wait_for(lock, &loop_has_work, &channel,
                                                     stxlib::Duration::nanoseconds(slice)) ==
                               stxlib::WaitResult::satisfied;
            stxlib::ManagedThread::heartbeat();
            if (ready || (deadline.present() && FrameClock::now() >= *deadline.value())) {
                break;
            }
        }
    }
    if (channel.stop_requested) {
        return false;
    }
    ++channel.statistics.loop_turns;
    configuration.swap(channel.pending);
    if (configuration) {
        ++channel.statistics.configurations_applied;
    }
    inputs_.swap(channel.inputs);
    outcomes_.swap(channel.outcomes);
    channel.signalled = false;
    return true;
}

void SubSurfaceLoop::dispatch_inputs(SubSurface& root) {
    if (inputs_.empty()) {
        return;
    }
    WindowDispatcher parent;
    std::weak_ptr<SubSurfaceKeyReturn> target;
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        parent = (*channel_).key_return_dispatcher;
        target = (*channel_).key_return;
    }
    const bool returns_keys = !target.expired();
    std::uint64_t returned = 0U;
    std::uint64_t performed = 0U;
    std::uint64_t refused = 0U;
    for (const detail::SubSurfaceInputRecord& record : inputs_) {
        const SubSurfaceInput& input = record.input;
        // A request the tree makes now carries this sequence.
        root.input_sequence_ = record.sequence;
        switch (input.kind) {
        case SubSurfaceInputKind::pointer:
            static_cast<void>(root.dispatch_pointer(input.pointer));
            break;
        case SubSurfaceInputKind::key: {
            const bool handled = root.dispatch_key(input.key);
            if (!handled && returns_keys) {
                // Posted outside the channel's lock (lock order: the
                // parent's dispatcher is never taken under it).
                // A parent whose queue is full or that closed drops the
                // key, as a host drops input it cannot take.
                if (post_droppable(parent, DeliverReturnedKey(target, input.key, record.sequence))) {
                    ++returned;
                }
            }
            break;
        }
        case SubSurfaceInputKind::text:
            static_cast<void>(root.dispatch_text(input.text));
            break;
        case SubSurfaceInputKind::focus_enter:
            root.enter_focus(input.focus_entry);
            break;
        case SubSurfaceInputKind::focus_leave:
            root.leave_focus();
            break;
        case SubSurfaceInputKind::semantic_action: {
            const SubSurfaceSemanticAction& semantic = input.semantic;
            const bool done =
                root.perform_semantic_action(semantic.control, semantic.virtual_child, semantic.action, semantic.value);
            if (done) {
                ++performed;
            } else {
                ++refused;
            }
            break;
        }
        default:
            throw std::invalid_argument("GUI.Forms sub-surface input kind is not a defined value");
        }
    }
    const std::uint64_t dispatched = inputs_.size();
    const std::uint64_t last_sequence = inputs_.back().sequence;
    inputs_.clear();
    const stxlib::ScopedLock lock((*channel_).mutex);
    (*channel_).statistics.inputs_dispatched += dispatched;
    (*channel_).statistics.last_input_sequence = last_sequence;
    (*channel_).statistics.keys_returned += returned;
    (*channel_).statistics.semantic_actions_performed += performed;
    (*channel_).statistics.semantic_actions_refused += refused;
}

void SubSurfaceLoop::deliver_outcomes(SubSurface& root) {
    if (outcomes_.empty()) {
        return;
    }
    std::uint64_t stale = 0U;
    const std::uint64_t received = outcomes_.size();
    for (const SurfaceRequestOutcome& outcome : outcomes_) {
        if ((*root.requester_).receive_outcome(outcome)) {
            continue;
        }
        if (!(*root.alert_requester_).receive_outcome(outcome)) {
            ++stale;
        }
    }
    outcomes_.clear();
    const stxlib::ScopedLock lock((*channel_).mutex);
    (*channel_).statistics.outcomes_received += received;
    (*channel_).statistics.outcomes_stale += stale;
}

void SubSurfaceLoop::apply(SubSurface& root, SubSurfaceConfiguration& configuration) {
    root.set_presentation_settings(configuration.presentation);
    const std::shared_ptr<ApplicationResources> resources = root.resources();
    if (configuration.theme && configuration.theme != (*resources).theme_ptr()) {
        (*resources).set_theme(configuration.theme);
    }
    if (configuration.scale != root.scale()) {
        root.apply_scale(configuration.scale);
    }
    root.apply_size(configuration.logical_size);
    content_epoch_ = configuration.content_epoch;
    root.content_epoch_ = configuration.content_epoch;
    if (configuration.text_measure && !text_measure_) {
        // Measurement restarts with the provider (set_text_metrics_provider
        // invalidates it), before this epoch's redraw-all lays out.
        text_measure_ = std::move(configuration.text_measure);
        root.set_text_metrics_provider(&(*text_measure_).painter());
    }
    if (configuration.framebuffer) {
        // The producer carries its content (resize rule 5): at an unchanged
        // scale the pixels both sizes cover stay, so only what the resize
        // exposed is painted again; at a new scale apply_scale marked the
        // whole tree.
        if (framebuffer_ && configuration.scale == scale_) {
            PixelRectangle overlap;
            overlap.right = std::min((*framebuffer_).width(), (*configuration.framebuffer).width());
            overlap.bottom = std::min((*framebuffer_).height(), (*configuration.framebuffer).height());
            copy_pixel_rows((*framebuffer_).pixels(), (*framebuffer_).row_bytes(),
                            (*configuration.framebuffer).pixels(), (*configuration.framebuffer).row_bytes(),
                            overlap);
        }
        framebuffer_ = std::move(configuration.framebuffer);
    }
    scale_ = configuration.scale;
    root.publish_surface_facts();
    const bool repaced = configuration.pacing.pacing != pacing_.pacing ||
                         configuration.pacing.frames_in_flight != pacing_.frames_in_flight;
    pacing_ = configuration.pacing;
    const std::size_t buffers = live_surface_buffers_for(pacing_);
    const bool resized = configuration.pixel_width != surface_width_ ||
                         configuration.pixel_height != surface_height_ ||
                         configuration.opaque != surface_opaque_ || repaced;
    if (resized) {
        const LiveSurfaceSnapshot current = (*surface_).snapshot();
        const bool same_description = current.description.width == configuration.pixel_width &&
                                      current.description.height == configuration.pixel_height &&
                                      current.description.opaque == configuration.opaque &&
                                      current.description.pacing == pacing_.pacing &&
                                      current.description.buffer_count == buffers;
        if (!same_description) {
            LiveSurfaceDescription description = current.description;
            description.width = configuration.pixel_width;
            description.height = configuration.pixel_height;
            description.opaque = configuration.opaque;
            description.pacing = pacing_.pacing;
            description.buffer_count = buffers;
            // No write lease is held between frames, so this only fails for
            // a description LiveSurface refuses; the frames then stay at the
            // old size and the copy below is clipped to it.
            if ((*surface_).reconfigure(description)) {
                const stxlib::ScopedLock lock((*channel_).mutex);
                ++(*channel_).statistics.surface_reconfigures;
            }
        }
        surface_width_ = configuration.pixel_width;
        surface_height_ = configuration.pixel_height;
        surface_opaque_ = configuration.opaque;
        publish_whole_ = true;
    }
    // Every configuration is a redraw-all (design note section 2): its first
    // frame is published whole, so the parent pairs each epoch it sends,
    // whether or not the size, the theme or the content changed. The mark
    // describes the tree again; a description that comes out unchanged
    // collects no region (structure refactor E-3), so the whole publication
    // is asked for here, over the framebuffer as the paint leaves it.
    const Control::Ptr top = root.root();
    if (top) {
        (*top).invalidate(Dirty::paint);
    }
    publish_whole_ = true;
    configured_ = true;
    epoch_due_ = true;
}

void SubSurfaceLoop::produce(SubSurface& root) {
    if (!configured_ || !framebuffer_) {
        return;
    }
    if (pacing_.pacing == LivePacing::inventory) {
        produce_by_inventory(root);
        return;
    }
    // A pacing wake is for dirt that waits: once nothing does (the dirt was
    // painted or withdrawn), a wake left set would be in the past and turn
    // the loop without end.
    if (!root.needs_frame()) {
        pacing_wake_.reset();
    }
    if (root.needs_frame()) {
        const LivePacingResult pace = pacer_.plan(FrameClock::now());
        // A new epoch's frame does not wait for pacing (pairing, design note
        // section 6): the parent painted with it and presents at its next
        // tick. One frame per configuration, so the parent's paint rate
        // bounds it.
        if (pace.outcome == LivePacingOutcome::pending && !epoch_due_) {
            // The dirt stays; a presentation report or the deadline wakes
            // the loop for it.
            pacing_wake_.set(pace.wake_at);
            // Only pixels already painted may go out meanwhile (a lease
            // that failed earlier). A frame of a new LiveSurface epoch waits
            // for its paint: published now it would carry the new content
            // tag over the pixels the resize exposed but nobody painted.
            if (unpublished_.empty() || publish_whole_) {
                return;
            }
            publish();
            return;
        }
        pacing_wake_.reset();
        epoch_due_ = false;
        if (pace.outcome == LivePacingOutcome::deadline) {
            const stxlib::ScopedLock lock((*channel_).mutex);
            ++(*channel_).statistics.deadline_wakes;
            (*channel_).statistics.missed_frames += pace.missed_frames;
        }
        paint_frame(root);
    }
    if (unpublished_.empty() && !publish_whole_) {
        return;
    }
    publish();
}

void SubSurfaceLoop::produce_by_inventory(SubSurface& root) {
    // No pacer and no deadline: the buffers bound the work. A new epoch's
    // frame needs no exemption either; it is painted at once when a buffer
    // is free, and otherwise at the tick that frees one. A retry is set
    // again below while it is still wanted; one left from dirt since
    // withdrawn would be in the past and turn the loop without end.
    pacing_wake_.reset();
    retry_at_.reset();
    if (root.needs_frame()) {
        if ((*surface_).snapshot().free_buffers == 0U) {
            // WOULD_BLOCK: the dirt stays. The presenter's tick or report
            // gives a buffer back and its presented wake turns the loop; the
            // retry covers a buffer a reader's lease kept.
            retry_at_.set(FrameClock::now() + inventory_retry_interval);
            const stxlib::ScopedLock lock((*channel_).mutex);
            ++(*channel_).statistics.inventory_waits;
            return;
        }
        epoch_due_ = false;
        paint_frame(root);
    }
    if (unpublished_.empty() && !publish_whole_) {
        return;
    }
    publish();
}

void SubSurfaceLoop::paint_frame(SubSurface& root) {
    const DamageRegion taken = root.take_damage();
    if (taken.empty() || !(*framebuffer_).begin(root.image_resources(), taken.bounds())) {
        return;
    }
    const stxlib::Optional<PaintReceipt> receipt = root.paint((*framebuffer_).painter(), taken.rectangles());
    (*framebuffer_).end();
    const PixelRectangle painted =
        device_pixels_of(taken.bounds(), scale_, (*framebuffer_).width(), (*framebuffer_).height());
    unpublished_ = unite_pixels(unpublished_, painted);
    // The framebuffer is this root's screen: the paint is presented once it
    // is there, whether or not a LiveSurface buffer is free.
    if (receipt.present()) {
        static_cast<void>(root.notify_presented(*receipt.value()));
    }
}

void SubSurfaceLoop::publish_caret(SubSurface& root) {
    const stxlib::Optional<Rect> caret = root.text_input_caret();
    if (caret == published_caret_) {
        return;
    }
    published_caret_ = caret;
    const stxlib::ScopedLock lock((*channel_).mutex);
    (*channel_).text_input_caret = caret;
}

void SubSurfaceLoop::publish_semantics(SubSurface& root) {
    if (!configured_) {
        return;
    }
    const std::uint64_t generation = root.semantic_generation();
    if (generation == published_semantic_generation_) {
        return;
    }
    // A snapshot walks the whole tree and copies its strings, so it is
    // built only when one is wanted: the first, then one per snapshot taken
    // (or listener set). A change nobody asked for marks the published one
    // stale; taking it wakes this loop to build the newest (take_semantics).
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        detail::SubSurfaceChannel& channel = *channel_;
        if (!channel.semantics_wanted) {
            channel.semantics_stale = true;
            return;
        }
        channel.semantics_wanted = false;
        channel.semantics_stale = false;
    }
    // Built here, on the tree's thread, and never changed after: the parent
    // reads it on its own thread through the shared pointer, so it is the
    // process heap's (content_execution.hpp).
    const stxlib::ProcessHeapScope process_heap;
    std::shared_ptr<const SemanticSnapshot> snapshot = gui_forms::detail::make_library_shared<const SemanticSnapshot>(root.semantic_snapshot());
    published_semantic_generation_ = (*snapshot).generation;
    WindowDispatcher parent;
    std::weak_ptr<SubSurfaceSemanticsListener> target;
    bool notify = false;
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        detail::SubSurfaceChannel& channel = *channel_;
        // The snapshot replaced here is released after the lock.
        std::swap(channel.semantics, snapshot);
        ++channel.statistics.semantic_snapshots_published;
        if (!channel.semantics_notice_pending && !channel.semantics_listener.expired()) {
            channel.semantics_notice_pending = true;
            parent = channel.semantics_dispatcher;
            target = channel.semantics_listener;
            notify = true;
        }
    }
    // Posted outside the channel's lock (lock order: the parent's dispatcher
    // is never taken under it). A parent that closed, or whose queue is
    // full, drops the notice; it is no longer pending then, so the next
    // publication notices again (the snapshot itself is in the channel).
    if (notify && !post_droppable(parent, NoticeSemantics(std::move(target)))) {
        const stxlib::ScopedLock lock((*channel_).mutex);
        (*channel_).semantics_notice_pending = false;
    }
}

void SubSurfaceLoop::publish() {
    // No preserve copy: the buffer's age says what it misses (below).
    LiveSurfaceWriteLease lease = (*surface_).try_acquire_write(false);
    if (!lease) {
        const bool inventory = pacing_.pacing == LivePacing::inventory;
        retry_at_.set(FrameClock::now() + (inventory ? inventory_retry_interval : publish_retry_interval));
        const stxlib::ScopedLock lock((*channel_).mutex);
        ++(*channel_).statistics.publish_retries;
        return;
    }
    retry_at_.reset();
    const std::uint32_t width = std::min(lease.width(), (*framebuffer_).width());
    const std::uint32_t height = std::min(lease.height(), (*framebuffer_).height());
    const PixelRectangle whole{0U, 0U, width, height};
    const PixelRectangle area = clip_pixels(publish_whole_ ? whole : unpublished_, width, height);
    // The pixels copied: this frame's changes and those the buffer missed
    // since it was last current (buffer age), or the whole frame when the
    // buffer holds none, a new epoch starts, or a missed change is no longer
    // kept. Outside them the buffer already equals the framebuffer.
    PixelRectangle copied = whole;
    PixelRectangle missed{};
    if (!publish_whole_ &&
        published_changes_.changes_since(lease.held_generation(), lease.latest_generation(), missed)) {
        copied = clip_pixels(unite_pixels(area, missed), width, height);
    }
    copy_pixel_rows((*framebuffer_).pixels(), (*framebuffer_).row_bytes(), lease.pixels(),
                    static_cast<std::size_t>(lease.row_bytes()), copied);
    const Rect damage{static_cast<double>(area.left), static_cast<double>(area.top),
                      static_cast<double>(area.right - area.left), static_cast<double>(area.bottom - area.top)};
    const std::uint64_t published = lease.publish(damage, content_epoch_);
    // A whole frame starts a LiveSurface epoch (or follows a refused
    // reconfigure): the changes kept from before name none of its frames.
    if (publish_whole_) {
        published_changes_.clear();
    }
    if (published != 0U) {
        published_changes_.record(published, area);
    }
    unpublished_ = PixelRectangle{};
    publish_whole_ = false;
    const stxlib::ScopedLock lock((*channel_).mutex);
    ++(*channel_).statistics.frames_published;
    (*channel_).statistics.published_content_epoch = content_epoch_;
    (*channel_).statistics.pixels_copied +=
        static_cast<std::uint64_t>(copied.right - copied.left) * static_cast<std::uint64_t>(copied.bottom - copied.top);
}

} // namespace detail

SubSurfaceThread::SubSurfaceThread(std::unique_ptr<SubSurfaceContent> content,
                                   std::shared_ptr<LiveSurface> surface,
                                   std::shared_ptr<const Theme> theme,
                                   std::unique_ptr<PaintFramebuffer> text_measure,
                                   std::shared_ptr<const Theme> layered_user_theme)
    : channel_(gui_forms::detail::make_library_shared<detail::SubSurfaceChannel>()) {
    if (!content || !surface || !theme) {
        throw std::invalid_argument("GUI.Forms sub-surface requires content, a LiveSurface and a theme");
    }
    // Checked here, so the thread's set_user_theme cannot refuse it.
    if (layered_user_theme && (*layered_user_theme).definition().rule_set != ThemeRuleSet::user) {
        throw std::invalid_argument("a sub-surface's layered user theme is compiled as a user theme");
    }
    // The content's type chooses its thread (content_execution.hpp), read
    // before the content moves to it.
    const ContentExecution execution = (*content).execution();
    execution_ = detail::chosen_thread(execution, (*content).library_thread_key());
    if (execution_ == ContentThread::managed_thread) {
        (*channel_).let_go = (*content).let_go_hook();
    }
    const std::chrono::milliseconds beat =
        execution_ == ContentThread::managed_thread ? execution.budget().heartbeat / 2 : std::chrono::milliseconds(0);
    std::unique_ptr<detail::SubSurfaceLoop> loop = std::make_unique<detail::SubSurfaceLoop>(
        channel_, std::move(content), std::move(surface), std::move(theme), std::move(layered_user_theme),
        std::move(text_measure), beat);
    if (execution_ == ContentThread::gui_forms_thread) {
        thread_ = detail::start_library_thread(&detail::SubSurfaceLoop::thread_main, loop.get(),
                                               "GUI.Forms sub-surface could not start its thread");
        // The thread owns the loop from here (SubSurfaceLoop::thread_main).
        static_cast<void>(loop.release());
        return;
    }
    std::unique_ptr<detail::ManagedSubSurfaceRun> managed = std::make_unique<detail::ManagedSubSurfaceRun>();
    (*managed).loop = loop.get();
    (*managed).channel = channel_;
    managed_.set_reclaimed(&detail::SubSurfaceLoop::managed_reclaimed);
    managed_.set_abandoned(&detail::SubSurfaceLoop::managed_abandoned);
    const std::string refused =
        detail::start_managed_run(managed_, &detail::SubSurfaceLoop::managed_main, managed.get(),
                                  execution.budget(), "GUI.Forms sub-surface could not start its ManagedThread");
    if (!refused.empty()) {
        // Nothing ran: the sub-surface ends failed at once, as content that
        // failed does, and the loop and its record go here, after the lock.
        // No listener is set yet, so the host posts the end notice
        // (SubSurfaceHost::configure_region).
        const stxlib::ScopedLock lock((*channel_).mutex);
        (*channel_).state = SubSurfaceState::failed;
        (*channel_).failure.assign(refused.data(), refused.size());
        (*channel_).thread_ended = true;
        return;
    }
    // The run owns the loop, and its root's hook the record, from here.
    static_cast<void>(loop.release());
    static_cast<void>(managed.release());
}

SubSurfaceThread::~SubSurfaceThread() {
    stop();
}

void SubSurfaceThread::configure(SubSurfaceConfiguration configuration) {
    if (configuration.content_epoch <= last_content_epoch_) {
        throw std::invalid_argument("GUI.Forms sub-surface content epochs must grow");
    }
    if (!std::isfinite(configuration.scale) || configuration.scale <= 0.0 ||
        !std::isfinite(configuration.logical_size.width) || !std::isfinite(configuration.logical_size.height) ||
        configuration.logical_size.width <= 0.0 || configuration.logical_size.height <= 0.0 ||
        configuration.pixel_width == 0U || configuration.pixel_height == 0U) {
        throw std::invalid_argument("GUI.Forms sub-surface configuration needs a positive size and scale");
    }
    if (!valid_live_pacing_policy(configuration.pacing)) {
        throw std::invalid_argument("GUI.Forms sub-surface pacing needs a defined pacing and 1 or 2 frames in flight");
    }
    last_content_epoch_ = configuration.content_epoch;
    // A configuration replaced here is destroyed after the lock is released,
    // so its framebuffer never dies under the channel's lock.
    std::optional<SubSurfaceConfiguration> replaced;
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        detail::SubSurfaceChannel& channel = *channel_;
        if (channel.stop_requested || channel.state == SubSurfaceState::failed) {
            return;
        }
        ++channel.statistics.configurations_received;
        if (channel.pending) {
            ++channel.statistics.configurations_coalesced;
            replaced.swap(channel.pending);
            // A framebuffer comes with a new device size only, so a newer
            // configuration of the same size has none: it takes the
            // replaced one's, which is of that size. Without it a first
            // configuration replaced before the loop applied it would leave
            // the loop with no framebuffer, and nothing would be produced.
            if (!configuration.framebuffer) {
                configuration.framebuffer = std::move((*replaced).framebuffer);
            }
            if (!configuration.text_measure) {
                configuration.text_measure = std::move((*replaced).text_measure);
            }
            // An update is complete: the newer one wins, and a configuration
            // without one keeps the replaced one's.
            if ((*replaced).update) {
                if (configuration.update) {
                    ++channel.statistics.updates_coalesced;
                } else {
                    configuration.update = std::move((*replaced).update);
                }
            }
        }
        channel.pending.emplace(std::move(configuration));
        channel.wake.notify_one();
    }
}

std::uint64_t SubSurfaceThread::post_input(const SubSurfaceInput& input) {
    const stxlib::ScopedLock lock((*channel_).mutex);
    detail::SubSurfaceChannel& channel = *channel_;
    if (channel.stop_requested || channel.state == SubSurfaceState::failed) {
        return 0U;
    }
    // As the window's deferred input (SurfaceRoot): a pointer move replaces
    // a queued move of the same pointer at the back, taking a new sequence,
    // so a sub-surface stuck in a slow handler replays one move, not every
    // one; and the queue holds at most maximum_deferred_inputs events.
    if (input.kind == SubSurfaceInputKind::pointer && input.pointer.action == PointerAction::move &&
        !channel.inputs.empty()) {
        detail::SubSurfaceInputRecord& previous = channel.inputs.back();
        if (previous.input.kind == SubSurfaceInputKind::pointer &&
            previous.input.pointer.action == PointerAction::move &&
            previous.input.pointer.pointer_id == input.pointer.pointer_id) {
            previous.sequence = channel.next_input_sequence;
            previous.input = input;
            ++channel.next_input_sequence;
            ++channel.statistics.inputs_received;
            ++channel.statistics.inputs_coalesced;
            channel.wake.notify_one();
            return previous.sequence;
        }
    }
    if (channel.inputs.size() >= maximum_deferred_inputs) {
        ++channel.statistics.inputs_rejected;
        return 0U;
    }
    detail::SubSurfaceInputRecord record;
    record.sequence = channel.next_input_sequence;
    record.input = input;
    channel.inputs.push_back(std::move(record));
    ++channel.next_input_sequence;
    ++channel.statistics.inputs_received;
    channel.wake.notify_one();
    const std::uint64_t sequence = channel.inputs.back().sequence;
    return sequence;
}

void SubSurfaceThread::set_key_return(WindowDispatcher parent, std::weak_ptr<SubSurfaceKeyReturn> target) {
    if (!target.expired() && !parent.window_alive()) {
        throw std::invalid_argument("GUI.Forms sub-surface key return needs a live parent dispatcher");
    }
    // The previous dispatcher and target are released after the lock.
    WindowDispatcher previous_parent = std::move(parent);
    std::weak_ptr<SubSurfaceKeyReturn> previous_target = std::move(target);
    const stxlib::ScopedLock lock((*channel_).mutex);
    std::swap((*channel_).key_return_dispatcher, previous_parent);
    std::swap((*channel_).key_return, previous_target);
}

void SubSurfaceThread::set_request_target(WindowDispatcher parent,
                                          std::weak_ptr<SubSurfaceRequestTarget> target) {
    if (!target.expired() && !parent.window_alive()) {
        throw std::invalid_argument("GUI.Forms sub-surface request target needs a live parent dispatcher");
    }
    // The previous dispatcher and target are released after the lock.
    WindowDispatcher previous_parent = std::move(parent);
    std::weak_ptr<SubSurfaceRequestTarget> previous_target = std::move(target);
    const stxlib::ScopedLock lock((*channel_).mutex);
    std::swap((*channel_).request_dispatcher, previous_parent);
    std::swap((*channel_).request_target, previous_target);
}

void SubSurfaceThread::post_request_outcome(const SurfaceRequestOutcome& outcome) {
    const stxlib::ScopedLock lock((*channel_).mutex);
    detail::SubSurfaceChannel& channel = *channel_;
    if (channel.stop_requested || channel.state == SubSurfaceState::failed) {
        return;
    }
    channel.outcomes.push_back(outcome);
    channel.wake.notify_one();
}

namespace {

// Asks the loop for a semantic snapshot (publish_semantics): one is built at
// the next turn whose generation moved, and a turn is woken now when the
// published one is already stale. Called under the channel's mutex.
void want_semantics(detail::SubSurfaceChannel& channel) {
    channel.semantics_wanted = true;
    if (!channel.semantics_stale) {
        return;
    }
    channel.signalled = true;
    channel.wake.notify_one();
}

} // namespace

void SubSurfaceThread::set_semantics_listener(WindowDispatcher parent,
                                              std::weak_ptr<SubSurfaceSemanticsListener> target) {
    if (!target.expired() && !parent.window_alive()) {
        throw std::invalid_argument("GUI.Forms sub-surface semantics listener needs a live parent dispatcher");
    }
    // The previous dispatcher and target are released after the lock.
    WindowDispatcher previous_parent = std::move(parent);
    std::weak_ptr<SubSurfaceSemanticsListener> previous_target = std::move(target);
    const stxlib::ScopedLock lock((*channel_).mutex);
    std::swap((*channel_).semantics_dispatcher, previous_parent);
    std::swap((*channel_).semantics_listener, previous_target);
    // A notice owed to the previous target is owed to this one.
    (*channel_).semantics_notice_pending = false;
    if (!(*channel_).semantics_listener.expired()) {
        want_semantics(*channel_);
    }
}

std::shared_ptr<const SemanticSnapshot> SubSurfaceThread::take_semantics() {
    const stxlib::ScopedLock lock((*channel_).mutex);
    (*channel_).semantics_notice_pending = false;
    want_semantics(*channel_);
    return (*channel_).semantics;
}

void SubSurfaceThread::set_end_listener(WindowDispatcher parent, std::weak_ptr<SubSurfaceEndListener> target) {
    if (!target.expired() && !parent.window_alive()) {
        throw std::invalid_argument("GUI.Forms sub-surface end listener needs a live parent dispatcher");
    }
    // The previous dispatcher and target are released after the lock.
    WindowDispatcher previous_parent = std::move(parent);
    std::weak_ptr<SubSurfaceEndListener> previous_target = std::move(target);
    const stxlib::ScopedLock lock((*channel_).mutex);
    std::swap((*channel_).end_dispatcher, previous_parent);
    std::swap((*channel_).end_listener, previous_target);
}

void SubSurfaceThread::stop() noexcept {
    // A managed run already at an end (crashed, killed, failed, stopped,
    // let go): the stop is a strict no-op, with no state change, no post,
    // no revocation and no second kill. state() records a let-go end first
    // and runs the content's let-go hook, once.
    if (execution_ == ContentThread::managed_thread) {
        const SubSurfaceState seen = state();
        if (seen != SubSurfaceState::starting && seen != SubSurfaceState::running) {
            bool returning = false;
            if (!managed_stopped_ && (seen == SubSurfaceState::stopped || seen == SubSurfaceState::failed)) {
                const stxlib::ScopedLock lock((*channel_).mutex);
                returning = (*channel_).thread_ended;
            }
            if (returning) {
                // The loop is over; the run has only to return (a join).
                managed_.await_end();
            }
            managed_stopped_ = true;
            return;
        }
    }
    std::optional<SubSurfaceConfiguration> abandoned;
    std::vector<detail::SubSurfaceInputRecord> discarded;
    std::vector<SurfaceRequestOutcome> unanswered;
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        (*channel_).stop_requested = true;
        abandoned.swap((*channel_).pending);
        discarded.swap((*channel_).inputs);
        unanswered.swap((*channel_).outcomes);
        (*channel_).wake.notify_one();
    }
    // The loop sees the stop only between turns, so the join lasts as long
    // as the user code the thread is running. Code waiting on this thread (a
    // synchronous invoke onto the parent) would wait for ever: revoke it, and
    // any it makes before it returns, so the join ends.
    detail::revoke_invokes(*(*channel_).revocable_invokes);
    if (execution_ == ContentThread::managed_thread) {
        stop_managed();
        return;
    }
    // Joined or abandoned already: nothing to wait for.
    if (!thread_.identity().present()) {
        return;
    }
    // At most the termination grace (the content surface's path,
    // ContentWorker::stop): user code that hangs never holds the frame.
    bool ended = false;
    {
        stxlib::ScopedLock lock((*channel_).mutex);
        static_cast<void>((*channel_).ended.wait_for(lock, &detail::sub_surface_thread_ended, channel_.get(),
                                                     stxlib::Duration::milliseconds(termination_grace_.count())));
        ended = (*channel_).thread_ended;
        if (!ended) {
            // Decided under the mutex: the thread reads `abandoned` under it
            // when it ends, so exactly one side counts it out.
            (*channel_).abandoned = true;
            (*channel_).state = SubSurfaceState::abandoned;
            detail::abandoned_sub_surface_count.fetch_add(1U, std::memory_order_acq_rel);
        }
    }
    if (ended) {
        // The thread set thread_ended as its last act on the channel, so
        // the join waits only for its return.
        detail::join_library_thread(thread_);
        return;
    }
    // Left to run until its code returns: the thread owns its loop (the
    // tree, the content, the surface it wrote) and holds the channel by
    // shared ownership, so nothing it touches is freed under it.
    static_cast<void>(thread_.abandon());
}

// A ManagedThread's stop: the grace for the loop to end by itself, then the
// kill, decided under the channel's mutex (the root's hook reads the state
// there). Never waits past the grace: the reclaim completes on its own.
void SubSurfaceThread::stop_managed() noexcept {
    if (managed_stopped_ || managed_.state() == stxlib::ManagedThreadState::idle) {
        return;
    }
    managed_stopped_ = true;
    bool ended = false;
    bool returning = false;
    {
        stxlib::ScopedLock lock((*channel_).mutex);
        static_cast<void>((*channel_).ended.wait_for(lock, &detail::sub_surface_thread_ended, channel_.get(),
                                                     stxlib::Duration::milliseconds(termination_grace_.count())));
        ended = (*channel_).thread_ended;
        returning = ended;
        // Only a live run is killed here: one that reached an end meanwhile
        // (a crash, a let-go) keeps it.
        const bool live =
            (*channel_).state == SubSurfaceState::starting || (*channel_).state == SubSurfaceState::running;
        ended = ended || !live;
        if (!ended) {
            (*channel_).state = SubSurfaceState::killed;
            detail::let_go_content_run_locked(*channel_);
        }
    }
    if (!ended) {
        managed_.condemn();
        return;
    }
    // The loop said it is over; the run has only to return: waited for as a
    // join, so letting the ManagedThread go condemns nothing. A run that
    // ended otherwise (let go by state(): abandoned or crashed) is never
    // waited for: it may never reach its root.
    if (returning) {
        managed_.await_end();
    }
}

stxlib::ManagedThreadDiagnostics SubSurfaceThread::managed_diagnostics() const noexcept {
    const stxlib::ManagedThreadDiagnostics result = managed_.diagnostics();
    return result;
}

void SubSurfaceThread::set_termination_grace(std::chrono::milliseconds grace) noexcept {
    termination_grace_ = std::clamp(grace, std::chrono::milliseconds(0), maximum_sub_surface_termination_grace);
}

std::uint64_t abandoned_sub_surface_threads() noexcept {
    const std::uint64_t count = detail::abandoned_sub_surface_count.load(std::memory_order_acquire);
    return count;
}

WindowDispatcher SubSurfaceThread::dispatcher() const {
    const stxlib::ScopedLock lock((*channel_).mutex);
    return (*channel_).dispatcher;
}

// A managed run STXlib let go unreclaimed (abandoned outside a safe point,
// or crashed) is ended by its abandon notice (managed_abandoned), and here
// too when the owner looks first, so nothing waits on it; its root's hook, if it ever runs, finds the end recorded. The
// content's let-go hook runs here too, once, outside the channel's mutex
// (C content: its domain's objects go stale and its posts are dropped
// now, not at a reclaim that may never come), also after a stop that
// already recorded the kill.
SubSurfaceState SubSurfaceThread::state() const noexcept {
    const detail::ManagedLetGo let_go = detail::managed_let_go(managed_);
    std::shared_ptr<detail::SubSurfaceLetGo> hook;
    SubSurfaceState result = SubSurfaceState::starting;
    {
        const stxlib::ScopedLock lock((*channel_).mutex);
        const bool live =
            (*channel_).state == SubSurfaceState::starting || (*channel_).state == SubSurfaceState::running;
        if (let_go != detail::ManagedLetGo::no && !(*channel_).thread_ended) {
            if (live && let_go == detail::ManagedLetGo::crashed) {
                (*channel_).state = SubSurfaceState::crashed;
                keep_failure_message((*channel_).failure,
                                     "GUI.Forms sub-surface content crashed (SubSurfaceThread::managed_diagnostics)");
            } else if (live) {
                (*channel_).state = SubSurfaceState::killed;
            }
            detail::let_go_content_run_locked(*channel_);
            hook.swap((*channel_).let_go);
        }
        result = (*channel_).state;
    }
    if (hook) {
        (*hook).let_go();
    }
    return result;
}

std::string SubSurfaceThread::failure() const {
    const stxlib::ScopedLock lock((*channel_).mutex);
    return (*channel_).failure;
}

SubSurfaceStatistics SubSurfaceThread::statistics() const {
    const stxlib::ScopedLock lock((*channel_).mutex);
    return (*channel_).statistics;
}

stxlib::Optional<Rect> SubSurfaceThread::text_input_caret() const {
    const stxlib::ScopedLock lock((*channel_).mutex);
    return (*channel_).text_input_caret;
}

} // namespace gui_forms

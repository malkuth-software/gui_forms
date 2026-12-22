#pragma once

// The reclaimer: the trees of released windows, destroyed over later turns
// of the UI thread instead of in the turn that closed the window (memory
// model, roadmap item 12(e)).
//
// Closing a window ends its services and detaches its tree in the closing
// turn (SurfaceRoot::release_tree): every control is told, on the window's
// thread, while the window still exists. What is left is destruction: each
// control's destructor and the release of its storage. For a tree of
// reclaim_threshold_controls controls or more that work is handed here
// (SurfaceRoot::~SurfaceRoot, through ApplicationResources::reclaim_tree)
// and done reclaim_turn_controls controls at a time, each turn also stopping
// once reclaim_turn_budget has passed, as posted work on another root of the
// same resources. A smaller tree, or a tree with no other root to carry the
// turns, is destroyed in the closing turn as before.
//
// Why on the UI thread and not a worker: a control's destructor is the
// control's own code (members, owned callbacks, subscriptions) and runs on
// the thread that owned it; only storage with a thread-independent
// destructor could move to a worker, and STXlib's allocator already takes
// a block freed on another thread back without a lock
// (docs/user/reliability-memory.md).
//
// What the deferral changes for a program: a weak reference to a control
// of the closed window may still lock until its turn comes. The control is
// detached and inert: no root indexes it, it presents nothing, and its
// window() is null. It is not disposed; the closing turn never disposed it.
//
// Owner: ApplicationResources (shared, so that a posted turn can find it
// through a weak reference). Thread: the resources' UI thread only.
// Lifetime: a reclaimer destroyed with trees in it releases them first.

#include "gui_forms/control/control/control.hpp"
#include "../../collections/vector.hpp"
#include "../control/control_release_walk.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// A closed window's tree goes to the reclaimer when it holds at least this
// many controls (the window's indexed population at release). Below it the
// closing turn destroys the tree: about one microsecond per control in the
// sanitized build (docs/user/reliability-memory.md), so a few milliseconds.
inline constexpr std::size_t reclaim_threshold_controls = 4096U;
// The controls one turn gives up at most.
inline constexpr std::size_t reclaim_turn_controls = 1024U;
// The time after which a turn stops, checked every reclaim_turn_check
// controls: a quarter of a 60 Hz frame. A single expensive destructor can
// still run past it; the count bounds the rest.
inline constexpr std::chrono::nanoseconds reclaim_turn_budget{4'000'000};
inline constexpr std::size_t reclaim_turn_check = 64U;

// What one turn did.
struct ReclaimTurnResult final {
    // Controls given up (destroyed, or released to another owner).
    std::size_t controls{};
    // Whether trees are still waiting or part-released.
    bool pending{};
};

// The reclaimer's counts since it was made.
struct ReclaimStatistics final {
    std::uint64_t trees_adopted{};
    std::uint64_t controls_released{};
    std::uint64_t turns{};
    // Turns that stopped on the budget rather than the count.
    std::uint64_t turns_stopped_on_time{};
    // The longest turn, in nanoseconds.
    std::uint64_t longest_turn_nanoseconds{};
};

class ControlReclaimer final {
public:
    ControlReclaimer() noexcept = default;
    ~ControlReclaimer();
    ControlReclaimer(const ControlReclaimer&) = delete;
    ControlReclaimer& operator=(const ControlReclaimer&) = delete;
    ControlReclaimer(ControlReclaimer&&) = delete;
    ControlReclaimer& operator=(ControlReclaimer&&) = delete;

    // Takes `root`, a detached tree's root the caller holds last, and
    // leaves it empty. False when the waiting list cannot grow (no memory):
    // `root` is left as it was, and the caller releases it.
    [[nodiscard]] bool adopt(Control::Ptr& root) noexcept;
    // One turn: gives up controls until `quota` were given up, `budget`
    // has passed (read every reclaim_turn_check controls) or nothing is
    // left. A turn inside a running turn (a destructor that asks) does
    // nothing.
    ReclaimTurnResult run_turn(std::size_t quota, std::chrono::nanoseconds budget) noexcept;
    // Releases everything at once, unbounded: the resources are ending, or
    // no root is left to carry turns. Inside a running turn it does
    // nothing; the running turn's owner finishes.
    void release_all() noexcept;

    [[nodiscard]] bool pending() const noexcept { return !walk_.idle() || !waiting_.empty(); }
    [[nodiscard]] const ReclaimStatistics& statistics() const noexcept { return statistics_; }

private:
    // Starts the walk on the next waiting tree when it is idle; false when
    // nothing waits.
    bool start_next() noexcept;

    ReleaseWalk walk_;
    // Adopted trees the walk has not started, last in first out: each tree
    // is independent of the others.
    stx::Vector<Control::Ptr> waiting_{};
    ReclaimStatistics statistics_{};
    bool running_{false};
};

} // namespace gui_forms::detail

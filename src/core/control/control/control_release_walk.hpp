#pragma once

// The release of a dying control tree, without recursion and resumable
// (memory model, roadmap item 12(e)). One walk serves two callers:
//
// - Control's destructor releases its children at once
//   (Control::release_children_iteratively runs the walk unbounded), so
//   destroying a tree never nests a destructor call per level;
// - the reclaimer (control_reclaimer.hpp) gives a released window's tree
//   to a walk it keeps, and runs it a bounded number of controls per turn,
//   so a large tree goes over several turns instead of in one.
//
// A walk keeps one frame per tree level, maximum_control_tree_depth of
// them, in its own storage: it can stop between any two controls, inside a
// branch, and resume there. A control the walk holds last gives its own
// children to the next frame before it is destroyed, so its destructor finds
// none; a grandchild is released when its frame reaches it, by then held by
// nothing but the frame. A child another owner still holds keeps its
// children and outlives the walk. Either way each released child's
// observing parent link is cleared, as its weak parent expires, so an
// ancestor walk (absolute_bounds) stops at it instead of reading freed
// memory.
//
// Order: each list is released in painter order, and a child's own children
// after the child. use_count() is exact here: a control is owned and
// released on its window's root thread. A weak pointer locked on another
// thread at this instant could keep a child the count called last; that
// child is then left without its children, which go with the walk.
//
// Owner: the Control destructor's frame, or the reclaimer. Thread: the
// thread that owned the tree (the root thread). Lifetime: a walk destroyed
// with controls still in it releases them first, unbounded.
//
// Reentrancy: a destructor the walk runs may destroy another window, whose
// tree goes to the reclaimer's waiting list (never into a running walk), or
// may ask the walk's owner to finish (ApplicationResources ending): run()
// called inside run() returns 0 at once, and the outer run carries on.

#include "gui_forms/control/control/control.hpp"
#include "control_tree_access.hpp"

#include <array>
#include <cstddef>

namespace gui_forms::detail {

class ReleaseWalk final {
public:
    ReleaseWalk() noexcept = default;
    ~ReleaseWalk();
    ReleaseWalk(const ReleaseWalk&) = delete;
    ReleaseWalk& operator=(const ReleaseWalk&) = delete;
    ReleaseWalk(ReleaseWalk&&) = delete;
    ReleaseWalk& operator=(ReleaseWalk&&) = delete;

    // Whether the walk holds nothing: every control given to it is released.
    [[nodiscard]] bool idle() const noexcept { return depth_ == 0U && !root_; }

    // Gives the walk `children`, a dying control's child list, which is left
    // empty. Requires idle(); a walk that is not idle changes nothing.
    void start_children(ControlTreeAccess::ChildList& children) noexcept;
    // Gives the walk `root`, which is left empty: released when the walk
    // reaches it, with its tree if the walk holds it last. Requires idle();
    // a walk that is not idle changes nothing and leaves `root` as it was.
    void start_root(Control::Ptr& root) noexcept;

    // Releases controls until the walk is idle or `limit` controls were
    // given up (each released child counts one, whether it was destroyed or
    // kept by another owner). Returns the count. A call inside a running
    // call returns 0 and changes nothing.
    std::size_t run(std::size_t limit) noexcept;

private:
    struct Frame final {
        ControlTreeAccess::ChildList children{};
        std::size_t next_child{0U};
    };

    // Gives up `child`: clears its observing parent link and, when the walk
    // holds it last and it has children, moves them to frames_[depth_] and
    // opens that frame; then drops the walk's reference.
    void give_up(Control::Ptr& child) noexcept;

    // A root given by start_root, not yet given up.
    Control::Ptr root_{};
    // Live frames: frames_[0, depth_).
    std::size_t depth_{0U};
    bool running_{false};
    std::array<Frame, maximum_control_tree_depth> frames_{};
};

} // namespace gui_forms::detail

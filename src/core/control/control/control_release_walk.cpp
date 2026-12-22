#include "control_release_walk.hpp"

#include <cstddef>
#include <limits>
#include <utility>

namespace gui_forms::detail {

ReleaseWalk::~ReleaseWalk() {
    // A walk ends with nothing in it: what is left goes now (the owner's
    // last turn, or a reclaimer ending with its resources).
    static_cast<void>(run(std::numeric_limits<std::size_t>::max()));
}

void ReleaseWalk::start_children(ControlTreeAccess::ChildList& children) noexcept {
    if (!idle() || running_) {
        return;
    }
    Frame& first = frames_[0];
    first.children = std::move(children);
    children.clear();
    first.next_child = 0U;
    depth_ = 1U;
}

void ReleaseWalk::start_root(Control::Ptr& root) noexcept {
    if (!idle() || running_) {
        return;
    }
    root_ = std::move(root);
    root.reset();
}

void ReleaseWalk::give_up(Control::Ptr& child) noexcept {
    ControlTreeAccess::parent_link_(*child) = nullptr;
    const bool last_owner = child.use_count() == 1;
    ControlTreeAccess::ChildList& grandchildren = ControlTreeAccess::children_(*child);
    // A child found at the last frame with children (which attach_child
    // never builds) is released with its children, through its destructor.
    if (last_owner && !grandchildren.empty() && depth_ < frames_.size()) {
        Frame& below = frames_[depth_];
        below.children = std::move(grandchildren);
        grandchildren.clear();
        below.next_child = 0U;
        for (const Control::Ptr& grandchild : below.children) {
            if (grandchild) {
                ControlTreeAccess::parent_link_(*grandchild) = nullptr;
            }
        }
        ++depth_;
    }
    child.reset();
}

std::size_t ReleaseWalk::run(const std::size_t limit) noexcept {
    if (running_) {
        return 0U;
    }
    running_ = true;
    std::size_t given_up = 0U;
    while (given_up < limit) {
        if (root_) {
            // The root opens the first frame with its children, as a child
            // opens the frame below its own.
            Control::Ptr root = std::move(root_);
            root_.reset();
            give_up(root);
            ++given_up;
            continue;
        }
        if (depth_ == 0U) {
            break;
        }
        // index: depth_ counts the live frames and is not zero here.
        Frame& frame = frames_[depth_ - 1U];
        if (frame.next_child == frame.children.size()) {
            // Every element is already empty; the list's storage goes.
            frame.children.clear();
            frame.children.shrink_to_fit();
            frame.next_child = 0U;
            --depth_;
            continue;
        }
        Control::Ptr child = std::move(frame.children[frame.next_child]);
        ++frame.next_child;
        if (!child) {
            continue;
        }
        give_up(child);
        ++given_up;
    }
    running_ = false;
    return given_up;
}

} // namespace gui_forms::detail

#pragma once

// Internal: the describe engine's unwinding guards (SurfaceRoot::DescribeUnwind
// and SurfaceRoot::SnapshotUnwind), shared by the frame sequences of Window
// (src/core/window/frame) and SubSurface (src/core/surface_root/sub_surface).

#include "gui_forms/surface_root/surface_root.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/tracker/segment/segment.hpp"

#include <cstddef>
#include <memory>

namespace gui_forms {

// Restores on unwinding what describe_control's run cleared before the
// routines (decision 7): the control's old description, its paint bit and
// its describe_owed bit, when the control is still the slot's. Dismissed
// once the run returned. Owner: describe_control's frame.
class SurfaceRoot::DescribeUnwind final {
public:
    DescribeUnwind(SurfaceRoot& root, Control& control, const detail::tracker::Slot slot,
                   const std::shared_ptr<const detail::DisplayChunk>& previous) noexcept
        : root_(root), control_(control), slot_(slot), previous_(previous) {}
    DescribeUnwind(const DescribeUnwind&) = delete;
    DescribeUnwind& operator=(const DescribeUnwind&) = delete;
    DescribeUnwind(DescribeUnwind&&) = delete;
    DescribeUnwind& operator=(DescribeUnwind&&) = delete;
    ~DescribeUnwind() {
        if (dismissed_) {
            return;
        }
        if (!detail::ControlTreeAccess::indexed_by(control_, root_.segment_) ||
            !(detail::ControlTreeAccess::link_slot(control_) == slot_)) {
            return;
        }
        detail::ControlTreeAccess::root_display_chunk(control_) = previous_;
        root_.note_frame_plan_picture(control_);
        detail::ControlTreeAccess::root_dirty(control_) |= Dirty::paint;
        root_.segment_.owe_description(slot_, detail::tracker::DescribeTiming::this_frame);
    }
    void dismiss() noexcept { dismissed_ = true; }

private:
    SurfaceRoot& root_;
    Control& control_;
    detail::tracker::Slot slot_;
    const std::shared_ptr<const detail::DisplayChunk>& previous_;
    bool dismissed_{};
};

// Gives the controls after `position` in the frame's snapshot
// (frame_.engine_indices) their owed descriptions back on unwinding (the thrower's
// own came back through DescribeUnwind), and clears the snapshot. Dismissed
// once the loop finished. Owner: run_describe_engine's frame.
class SurfaceRoot::SnapshotUnwind final {
public:
    SnapshotUnwind(SurfaceRoot& root, const std::size_t& position) noexcept : root_(root), position_(position) {}
    SnapshotUnwind(const SnapshotUnwind&) = delete;
    SnapshotUnwind& operator=(const SnapshotUnwind&) = delete;
    SnapshotUnwind(SnapshotUnwind&&) = delete;
    SnapshotUnwind& operator=(SnapshotUnwind&&) = delete;
    ~SnapshotUnwind() {
        if (dismissed_) {
            return;
        }
        for (std::size_t later = position_ + 1U; later < root_.frame_.engine_indices.size(); ++later) {
            detail::tracker::Record* const owing = root_.segment_.record_at_index(root_.frame_.engine_indices[later]);
            if (owing == nullptr) {
                continue;
            }
            root_.segment_.owe_description(
                detail::ControlTreeAccess::link_slot(detail::ControlTreeAccess::control_of(*owing)),
                detail::tracker::DescribeTiming::this_frame);
        }
        root_.frame_.engine_indices.clear();
    }
    void dismiss() noexcept { dismissed_ = true; }

private:
    SurfaceRoot& root_;
    const std::size_t& position_;
    bool dismissed_{};
};

} // namespace gui_forms

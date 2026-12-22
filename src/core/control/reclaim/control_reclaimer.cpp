#include "control_reclaimer.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace gui_forms::detail {

ControlReclaimer::~ControlReclaimer() {
    release_all();
}

bool ControlReclaimer::adopt(Control::Ptr& root) noexcept {
    if (!root) {
        return true;
    }
    // A failed push leaves `root` with the caller (stx::Vector::push moves
    // only into storage it has).
    if (waiting_.push(std::move(root)).failed()) {
        return false;
    }
    root.reset();
    ++statistics_.trees_adopted;
    return true;
}

bool ControlReclaimer::start_next() noexcept {
    if (!walk_.idle()) {
        return true;
    }
    if (waiting_.empty()) {
        return false;
    }
    Control::Ptr next = waiting_.take_last();
    walk_.start_root(next);
    return true;
}

ReclaimTurnResult ControlReclaimer::run_turn(const std::size_t quota,
                                             const std::chrono::nanoseconds budget) noexcept {
    ReclaimTurnResult result{};
    if (running_) {
        result.pending = pending();
        return result;
    }
    running_ = true;
    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point deadline = started + budget;
    bool stopped_on_time = false;
    while (result.controls < quota && start_next()) {
        const std::size_t step = std::min(reclaim_turn_check, quota - result.controls);
        result.controls += walk_.run(step);
        if (std::chrono::steady_clock::now() >= deadline) {
            stopped_on_time = result.controls < quota && pending();
            break;
        }
    }
    const std::chrono::steady_clock::duration spent = std::chrono::steady_clock::now() - started;
    const std::uint64_t nanoseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(spent).count());
    ++statistics_.turns;
    statistics_.controls_released += result.controls;
    statistics_.longest_turn_nanoseconds = std::max(statistics_.longest_turn_nanoseconds, nanoseconds);
    if (stopped_on_time) {
        ++statistics_.turns_stopped_on_time;
    }
    running_ = false;
    result.pending = pending();
    return result;
}

void ControlReclaimer::release_all() noexcept {
    if (running_) {
        return;
    }
    running_ = true;
    while (start_next()) {
        statistics_.controls_released += walk_.run(std::numeric_limits<std::size_t>::max());
    }
    running_ = false;
}

} // namespace gui_forms::detail

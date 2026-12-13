#pragma once

#include "gui_forms/animation/animation_timer/animation_timer.hpp"

#include <optional>
#include <stdexcept>
#include <type_traits>

namespace gui_forms {

// One replaceable value per control operation. All calls are on the UI
// thread. Keep this nonmoving member in its owner, cancel it on detach,
// and call note_painted when the affected content paints. The owner and
// its callback must outlive the member. Values are self-contained snapshots.
//
// submit never invokes application code synchronously. A burst changes
// neither the number of scheduled requests nor the display deadline.
// The display-paced AnimationTimer gates damaging updates on actual paint.
// When input stops, one empty tick disarms the request. No idle polling.
//
// A terminal event with an authoritative value cancels before applying
// that value synchronously. Keep ordered events (ink samples, key presses,
// button transitions) on their ordinary route.
template<class Owner, class Value>
class FrameUpdate final {
    static_assert(std::is_trivially_copyable_v<Value>);
    static_assert(std::is_nothrow_copy_constructible_v<Value>);

public:
    using Apply = AnimationTickResult (Owner::*)(Value, FrameTime);

    explicit FrameUpdate(Owner& owner, Apply apply) : owner_(owner), apply_(apply) {
        if (apply_ == nullptr) {
            throw std::invalid_argument("GUI.Forms FrameUpdate requires an apply member");
        }
    }
    FrameUpdate(const FrameUpdate&) = delete;
    FrameUpdate& operator=(const FrameUpdate&) = delete;
    FrameUpdate(FrameUpdate&&) = delete;
    FrameUpdate& operator=(FrameUpdate&&) = delete;
    ~FrameUpdate() = default;

    // False means this profile supplies no display ticks (for example,
    // motion disabled). The caller still has its value for direct use.
    [[nodiscard]] bool submit(Value value) {
        if (!timer_.started()) {
            latest_.reset();
            timer_.start_every_frame(owner_, Tick{*this});
            if (!timer_.started()) {
                return false;
            }
        }
        latest_.emplace(value);
        return true;
    }

    void cancel() noexcept {
        latest_.reset();
        timer_.stop();
    }

    void note_painted() {
        timer_.note_painted();
    }

    [[nodiscard]] bool pending() const noexcept {
        return latest_.has_value() && timer_.started();
    }

private:
    struct Tick final {
        FrameUpdate& update;
        AnimationTickResult operator()(FrameTime presentation) const {
            return update.consume(presentation);
        }
    };

    AnimationTickResult consume(FrameTime presentation) {
        if (!latest_) {
            timer_.stop();
            return AnimationTickResult::unchanged;
        }
        // Clear before entering the owner. A reentrant submit belongs to
        // the next frame. Cancellation or destruction needs no trailing work.
        const Value value = *latest_;
        latest_.reset();
        return (owner_.*apply_)(value, presentation);
    }

    Owner& owner_;
    Apply apply_;
    std::optional<Value> latest_{};
    AnimationTimer timer_{};
};

} // namespace gui_forms

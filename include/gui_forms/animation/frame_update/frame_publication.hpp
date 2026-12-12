#pragma once

#include "gui_forms/animation/animation_timer/animation_timer.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <type_traits>

namespace gui_forms {

// A single producer and consumer on the owning UI thread. One value can
// wait behind one outstanding publication. No queue and no spin while the
// consumer holds the slot. A new value replaces only the waiting value.
// The ticket identifies the publication, not a display refresh. A delayed
// acknowledgement after cancellation must not retire a newer publication.
template<class Value>
class PublicationSlot final {
    static_assert(std::is_trivially_copyable_v<Value>);
    static_assert(std::is_nothrow_copy_constructible_v<Value>);
public:
    // The selected value and the ticket that completes its publication.
    struct Grant final {
        Value value;
        std::uint64_t ticket;
    };

    void offer(const Value& value) noexcept { waiting_.emplace(value); }
    [[nodiscard]] bool pending() const noexcept { return waiting_.has_value(); }
    [[nodiscard]] bool available() const noexcept { return active_ == 0; }
    [[nodiscard]] std::uint64_t outstanding() const noexcept { return active_; }

    [[nodiscard]] std::optional<Grant> take() noexcept {
        if (!available() || !pending()) {
            return std::nullopt;
        }
        if (++serial_ == 0) {
            ++serial_;
        }
        active_ = serial_;
        const Grant result{*waiting_, active_};
        waiting_.reset();
        return result;
    }

    bool release(std::uint64_t ticket) noexcept {
        if (ticket == 0 || ticket != active_) {
            return false;
        }
        active_ = 0;
        return true;
    }

    void cancel() noexcept {
        waiting_.reset();
        active_ = 0;
    }

private:
    std::optional<Value> waiting_{};
    std::uint64_t serial_{};
    std::uint64_t active_{};
};

// Optional display-driven adapter. The owner may publish, decline by
// releasing immediately, or keep the grant until its consumer is done.
// Release only after the relevant content has been read. This says nothing
// about scanout. Cancel on detach and before applying a terminal event.
template<class Owner, class Value>
class FramePublication final {
public:
    using Grant = typename PublicationSlot<Value>::Grant;
    using Apply = void (Owner::*)(Grant, FrameTime);

    FramePublication(Owner& owner, Apply apply) : owner_(owner), apply_(apply) {
        if (!apply_) {
            throw std::invalid_argument("FramePublication needs an opportunity callback");
        }
    }
    FramePublication(const FramePublication&) = delete;
    FramePublication& operator=(const FramePublication&) = delete;

    [[nodiscard]] bool submit(const Value& value) {
        slot_.offer(value);
        return arm();
    }

    [[nodiscard]] std::uint64_t outstanding() const noexcept { return slot_.outstanding(); }
    [[nodiscard]] bool pending() const noexcept { return slot_.pending(); }

    // A hidden owner's timer rests until the next paint. An unrelated
    // paint can resume that timer but cannot release a held result.
    void note_painted(std::uint64_t ticket) {
        timer_.note_painted();
        if (ticket) {
            release(ticket);
        }
    }

    void release(std::uint64_t ticket) {
        if (slot_.release(ticket) && slot_.pending()) {
            static_cast<void>(arm());
        }
    }

    void cancel() noexcept {
        slot_.cancel();
        timer_.stop();
    }

private:
    bool arm() {
        if (!slot_.available() || timer_.started()) {
            return true;
        }
        timer_.start_every_frame(owner_, Tick{*this});
        if (!timer_.started()) {
            slot_.cancel();
            return false;
        }
        return true;
    }

    struct Tick final {
        FramePublication& request;
        AnimationTickResult operator()(FrameTime presentation) const {
            const std::optional<Grant> grant = request.slot_.take();
            if (!grant) {
                // Either idle or blocked. Only submit or release can
                // enable the next grant, including a final isolated move.
                request.timer_.stop();
            } else {
                (request.owner_.*request.apply_)(*grant, presentation);
            }
            // The slot owns the acknowledgement. No owner access after
            // calling out, even for a reentrant cancel or destruction.
            return AnimationTickResult::unchanged;
        }
    };

    Owner& owner_;
    Apply apply_;
    PublicationSlot<Value> slot_{};
    AnimationTimer timer_{};
};

} // namespace gui_forms

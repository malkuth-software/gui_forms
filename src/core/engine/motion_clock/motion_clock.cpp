// One window's motion clock (T2 plan, phase E3): its records of the moving
// values, its single frame request, the frame, and the named ways motion
// ends.

#include "gui_forms/engine/motion_clock/motion_clock.hpp"

#include "gui_forms/control.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../surface_root/access/surface_schedule_access.hpp"
#include "../../surface_root/access/surface_engine_access.hpp"
#include "../../failure/proven_calls.hpp"
#include "gui_forms/detail/storage_growth.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace gui_forms {
namespace {

} // namespace

MotionClock::MotionClock(SurfaceRoot& root) noexcept : window_(&root) {}

MotionClock::~MotionClock() {
    cancel();
}

FrameTime MotionClock::now() const noexcept {
    if (time_source_ != nullptr) {
        const FrameTime chosen = (*time_source_).now();
        return chosen;
    }
    const FrameTime steady = FrameClock::now();
    return steady;
}

// A high-integrity build has no motion (cmake/HighIntegrity.cmake): every
// move is suppressed, so it reaches its target in the call that starts it and
// the clock is never armed; theme durations are not read, and no ambient
// motion is enlisted.
bool MotionClock::suppressed() const noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return true;
#else
    const bool reduced = (*window_).presentation_settings().reduced_motion;
    const bool hidden = (*window_).occluded();
    return reduced || hidden;
#endif
}

bool MotionClock::ambient_suppressed() const noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    return true;
#else
    const bool switched_off = !(*window_).presentation_settings().ambient_motion;
    const bool stopped = suppressed() || switched_off;
    return stopped;
#endif
}

void MotionClock::enlist_ambient(std::uint32_t part_slot, std::uint32_t part_generation, FrameInterval interval) {
    for (AmbientRecord& existing : ambient_) {
        if (existing.live && existing.control_address == nullptr && existing.part_slot == part_slot &&
            existing.part_generation == part_generation) {
            existing.interval = interval;
            return;
        }
    }
    const std::size_t free = ambient_place();
    AmbientRecord& made = ambient_[free];
    made = AmbientRecord{};
    made.part_slot = part_slot;
    made.part_generation = part_generation;
    made.interval = interval;
    // The first frame one interval after the paint that started it.
    made.next = now() + interval;
    made.seen = none_seen;
    made.live = true;
    ambient_live_ = ambient_live_ + 1U;
    align_to_ambient();
}

std::size_t MotionClock::ambient_place() {
    // Room and the request first, so that nothing after fails.
    std::size_t free = ambient_.size();
    for (std::size_t index = 0; index < ambient_.size(); ++index) {
        if (!ambient_[index].live && !ambient_[index].parked) {
            free = index;
        }
    }
    if (free == ambient_.size()) {
        detail::reserve_one_more(ambient_);
    }
    if (!request_.connected()) {
        request_ = detail::SurfaceScheduleAccess::request_motion_frames(*window_, now() + motion_frame_interval);
    }
    if (free == ambient_.size()) {
        ambient_.emplace_back();
    }
    return free;
}

bool MotionClock::enlist_control_ambient(Control& control, FrameInterval interval) {
    if (ambient_suppressed()) {
        return false;
    }
    std::optional<std::size_t> parked{};
    for (std::size_t index = 0; index < ambient_.size(); ++index) {
        AmbientRecord& existing = ambient_[index];
        if (existing.control_address != &control) {
            continue;
        }
        if (existing.live) {
            existing.interval = interval;
            return false;
        }
        if (existing.parked) {
            parked = index;
        }
    }
    std::weak_ptr<Control> observed = control.weak_from_this();
    if (observed.expired()) {
        throw std::logic_error("GUI.Forms ambient control must be held by a shared pointer");
    }
    // A parked record is reused in place; it is no longer parked.
    const std::size_t place = parked ? *parked : ambient_place();
    if (parked && !request_.connected()) {
        request_ = detail::SurfaceScheduleAccess::request_motion_frames(*window_, now() + motion_frame_interval);
    }
    AmbientRecord& made = ambient_[place];
    made = AmbientRecord{};
    made.control = std::move(observed);
    made.control_address = &control;
    made.interval = interval;
    made.next = now() + interval;
    made.seen = none_seen;
    made.live = true;
    ambient_live_ = ambient_live_ + 1U;
    align_to_ambient();
    return true;
}

void MotionClock::withdraw_control_ambient(const Control& control) noexcept {
    for (AmbientRecord& existing : ambient_) {
        if (existing.control_address != &control) {
            continue;
        }
        if (existing.live) {
            ambient_live_ = ambient_live_ - 1U;
        }
        existing = AmbientRecord{};
    }
    disarm_when_idle();
}

bool MotionClock::control_ambient(const Control& control) const noexcept {
    for (const AmbientRecord& existing : ambient_) {
        if (existing.live && existing.control_address == &control) {
            return true;
        }
    }
    return false;
}

void MotionClock::repaint_parked() {
    for (AmbientRecord& existing : ambient_) {
        if (!existing.parked) {
            continue;
        }
        const std::shared_ptr<Control> control = existing.control.lock();
        existing = AmbientRecord{};
        if (control && (*control).attached_surface_root() == window_) {
            (*control).invalidate(Dirty::paint);
        }
    }
}

bool MotionClock::control_ambient_frame(const std::weak_ptr<Control>& observed, FrameTime now, bool& shown) {
    shown = false;
    const std::shared_ptr<Control> control = observed.lock();
    if (!control || !(*control).is_alive() || (*control).attached_surface_root() != window_) {
        return true;
    }
    // The window owns this clock: a frame that destroys it ends the pass.
    if (!detail::call_out_for(detail::SurfaceEngineAccess::call_out_caller(*window_), shown, &Control::on_ambient_frame,
                              *control, now)) {
        return false;
    }
    if (shown) {
        (*window_).metrics().record_effect_ambient_frame();
    }
    return true;
}

void MotionClock::withdraw_ambient(std::uint32_t part_slot, std::uint32_t part_generation) noexcept {
    for (AmbientRecord& existing : ambient_) {
        if (!existing.live || existing.control_address != nullptr || existing.part_slot != part_slot ||
            existing.part_generation != part_generation) {
            continue;
        }
        existing.live = false;
        ambient_live_ = ambient_live_ - 1U;
    }
    disarm_when_idle();
}

void MotionClock::stop_ambient(bool repaint) {
    for (AmbientRecord& existing : ambient_) {
        if (!existing.live) {
            continue;
        }
        existing.live = false;
        ambient_live_ = ambient_live_ - 1U;
        if (existing.control_address == nullptr) {
            if (repaint) {
                detail::SurfaceEngineAccess::repaint_part(*window_, existing.part_slot, existing.part_generation);
            }
            continue;
        }
        existing.parked = true;
        const std::shared_ptr<Control> control = existing.control.lock();
        if (repaint && control && (*control).attached_surface_root() == window_) {
            (*control).invalidate(Dirty::paint);
        }
    }
    disarm_when_idle();
}

void MotionClock::advance_ambient(FrameTime now) {
    // By index, and with no reference held across a frame: a control's
    // on_ambient_frame is a public virtual that may enlist another effect
    // (growing, perhaps moving, the records) or withdraw its own
    // (A-gf-core-05-F1). The frame works on copies; afterwards the record
    // is taken again and acted on only if it is still live and still this
    // effect. A record a frame withdrew was already counted down there.
    for (std::size_t index = 0; index < ambient_.size(); ++index) {
        const AmbientRecord& due = ambient_[index];
        if (!due.live || due.next > now) {
            continue;
        }
        const Control* const address = due.control_address;
        const std::uint32_t part_slot = due.part_slot;
        const std::uint32_t part_generation = due.part_generation;
        const std::weak_ptr<Control> observed = due.control;
        std::uint64_t seen = due.seen;
        bool shown = false;
        if (address != nullptr) {
            if (!control_ambient_frame(observed, now, shown)) {
                return;
            }
        } else {
            shown = detail::SurfaceEngineAccess::ambient_frame(*window_, part_slot, part_generation, seen);
        }
        if (index >= ambient_.size()) {
            continue;
        }
        AmbientRecord& effect = ambient_[index];
        const bool same = effect.live && effect.control_address == address && effect.part_slot == part_slot &&
                          effect.part_generation == part_generation;
        if (!same) {
            continue;
        }
        if (!shown) {
            effect = AmbientRecord{};
            ambient_live_ = ambient_live_ - 1U;
            continue;
        }
        effect.seen = seen;
        // At least one interval from this frame: the cap holds however late
        // the frame came.
        effect.next = now + effect.interval;
    }
    disarm_when_idle();
    align_to_ambient();
}

void MotionClock::align_to_ambient() noexcept {
    if (moving_ != 0U || ambient_live_ == 0U || !request_.connected()) {
        return;
    }
    // Nothing settles, so the request need not run at the motion cadence:
    // its next frame is the earliest effect's.
    std::optional<FrameTime> earliest{};
    for (const AmbientRecord& effect : ambient_) {
        if (!effect.live) {
            continue;
        }
        if (!earliest || effect.next < *earliest) {
            earliest = effect.next;
        }
    }
    if (earliest) {
        detail::SurfaceScheduleAccess::set_motion_frame_deadline(*window_, *earliest);
    }
}

MotionClock::Record* MotionClock::find(MotionRecordHandle handle) noexcept {
    if (handle.slot >= slots_.size()) {
        return nullptr;
    }
    Record& record = slots_[handle.slot];
    if (!record.live || record.generation != handle.generation) {
        return nullptr;
    }
    return &record;
}

void MotionClock::enlist(MotionValue& value) {
    if (value.enlisted_clock() == this) {
        (*window_).metrics().record_motion_started();
        return;
    }
    // A value enlisted on another clock (its owner moved windows without
    // leaving through release_owner) leaves that clock first.
    if (MotionClock* const other = value.enlisted_clock()) {
        (*other).release(value);
    }
    std::weak_ptr<Control> owner = (*value.owner_).weak_from_this();
    if (owner.expired()) {
        throw std::logic_error("GUI.Forms motion value owner must be held by a shared pointer");
    }
    // Room first, so that nothing below allocates: a new slot (when none is
    // free), the free list's capacity for every slot (release never
    // allocates), and the frame's handle list for every moving value.
    const bool reuse = !free_slots_.empty();
    if (!reuse && slots_.size() >= std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("GUI.Forms motion clock record limit reached");
    }
    const std::size_t slot_count = reuse ? slots_.size() : slots_.size() + 1U;
    free_slots_.reserve(slot_count);
    handles_scratch_.reserve(moving_ + 1U);
    if (!reuse) {
        slots_.emplace_back();
    }
    if (!request_.connected()) {
        try {
            request_ = detail::SurfaceScheduleAccess::request_motion_frames(*window_, now() + motion_frame_interval);
        } catch (...) {
            if (!reuse) {
                slots_.pop_back();
            }
            throw;
        }
    }
    std::uint32_t slot = 0U;
    if (reuse) {
        slot = free_slots_.back();
        free_slots_.pop_back();
    } else {
        slot = static_cast<std::uint32_t>(slots_.size() - 1U);
    }
    Record& record = slots_[slot];
    record.value = &value;
    record.owner = std::move(owner);
    record.owner_address = value.owner_;
    record.live = true;
    value.enlistment_ = MotionValue::Enlistment{this, MotionRecordHandle{slot, record.generation}};
    ++moving_;
    (*window_).metrics().record_motion_started();
    publish_moving();
}

void MotionClock::release(MotionValue& value) noexcept {
    if (value.enlisted_clock() != this) {
        return;
    }
    const MotionRecordHandle handle = (*value.enlistment_).record;
    const Record* const record = find(handle);
    if (record != nullptr && (*record).value == &value) {
        release_slot(handle.slot);
        return;
    }
    value.enlistment_.reset();
}

void MotionClock::release_slot(std::uint32_t slot) noexcept {
    Record& record = slots_[slot];
    MotionValue* const value = record.value;
    record.value = nullptr;
    record.owner.reset();
    record.owner_address = nullptr;
    record.live = false;
    record.generation = record.generation + 1U;
    if (record.generation == 0U) {
        record.generation = 1U;
    }
    // Never allocates: enlist reserved a place for every slot.
    push_within_capacity(free_slots_, slot, "motion_clock.release_slot");
    if (value != nullptr) {
        (*value).enlistment_.reset();
    }
    moving_ = moving_ - 1U;
    publish_moving();
    disarm_when_idle();
}

void MotionClock::collect_handles() {
    handles_scratch_.clear();
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        const Record& record = slots_[index];
        if (!record.live) {
            continue;
        }
        // Never allocates: enlist reserved a place for every moving value.
        handles_scratch_.push_back(MotionRecordHandle{static_cast<std::uint32_t>(index), record.generation});
    }
}

void MotionClock::disarm_when_idle() noexcept {
    if (moving_ == 0U && ambient_live_ == 0U) {
        request_.disconnect();
    }
}

void MotionClock::publish_moving() noexcept {
    (*window_).metrics().set_motion_values_moving(static_cast<std::uint64_t>(moving_));
}

// Runs one value's step: the declared invalidation, then the listener. The
// listener is application code, called through the fail-fast boundary.
bool MotionClock::notify(Control& owner, MotionValue& value, const MotionStep& step) {
    const Dirty invalidation = value.invalidation_;
    const MotionListener listener = value.listener_;
    if (invalidation != Dirty::none) {
        owner.invalidate(invalidation);
    }
    // The window owns this clock: a listener that destroys it ends the pass.
    const bool survived = detail::call_out_to(detail::SurfaceEngineAccess::call_out_caller(*window_), listener, step);
    return survived;
}

void MotionClock::advance(FrameTime now) {
    const double scale = (*window_).scale();
    collect_handles();
    // By index, holding no reference across a listener: a listener may
    // start values (which may grow the list's capacity) or release any.
    const std::size_t count = handles_scratch_.size();
    for (std::size_t index = 0; index < count; ++index) {
        const MotionRecordHandle handle = handles_scratch_[index];
        Record* const record = find(handle);
        if (record == nullptr) {
            continue;
        }
        MotionValue& value = *(*record).value;
        const std::shared_ptr<Control> owner = (*record).owner.lock();
        if (!owner || !(*owner).is_alive() || (*owner).attached_surface_root() != window_) {
            release_slot(handle.slot);
            value.stop();
            continue;
        }
        const double previous = value.current_;
        const bool settled = value.advance(now, scale);
        if (settled) {
            release_slot(handle.slot);
            (*window_).metrics().record_motion_settled();
        }
        MotionStep step{};
        step.value = &value;
        step.previous = previous;
        step.current = value.current_;
        step.settled = settled;
        step.cause = MotionStepCause::advanced;
        // The owner is held for the call, so its members (the value among
        // them) stay alive through the listener.
        if (!notify(*owner, value, step)) {
            return;
        }
    }
    advance_ambient(now);
}

void MotionClock::finish_all(MotionStepCause cause) {
    collect_handles();
    const std::size_t count = handles_scratch_.size();
    for (std::size_t index = 0; index < count; ++index) {
        const MotionRecordHandle handle = handles_scratch_[index];
        Record* const record = find(handle);
        if (record == nullptr) {
            continue;
        }
        MotionValue& value = *(*record).value;
        const std::shared_ptr<Control> owner = (*record).owner.lock();
        const double previous = value.current_;
        release_slot(handle.slot);
        value.stop();
        (*window_).metrics().record_motion_finished();
        if (!owner || !(*owner).is_alive() || (*owner).attached_surface_root() != window_) {
            continue;
        }
        MotionStep step{};
        step.value = &value;
        step.previous = previous;
        step.current = value.current_;
        step.settled = true;
        step.cause = cause;
        if (!notify(*owner, value, step)) {
            return;
        }
    }
    // Ambient effects stop too; each part repaints at its static pose.
    stop_ambient(true);
    request_.disconnect();
}

void MotionClock::release_owner(const Control& owner) noexcept {
    withdraw_control_ambient(owner);
    if (moving_ == 0U) {
        return;
    }
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        Record& record = slots_[index];
        if (!record.live || record.owner_address != &owner) {
            continue;
        }
        MotionValue* const value = record.value;
        release_slot(static_cast<std::uint32_t>(index));
        (*value).stop();
    }
}

void MotionClock::cancel() noexcept {
    // Stopping the ambient request without a repaint cannot fail: a throw
    // here is a defect, stopped at the gate.
    const bool repaint = false;
    detail::call_failing_fast("motion_clock.cancel", &MotionClock::stop_ambient, *this, repaint);
    for (std::size_t index = 0; index < slots_.size(); ++index) {
        Record& record = slots_[index];
        if (!record.live) {
            continue;
        }
        MotionValue* const value = record.value;
        release_slot(static_cast<std::uint32_t>(index));
        (*value).stop();
    }
    request_.disconnect();
}

} // namespace gui_forms

#include "scheduler.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace gui_forms::audio_experiment {
namespace {
constexpr std::uint64_t maximum_frame = std::numeric_limits<std::uint64_t>::max();
// The model counts engine frames at any rate up to 192 kHz: 600 seconds of
// clip, 10 seconds of lead and one second of fade at that rate.
constexpr std::uint64_t maximum_clip_frames = 600ULL * 192000ULL;
constexpr std::uint64_t maximum_lead_frames = 10ULL * 192000ULL;
constexpr std::uint64_t maximum_fade_frames = 192000ULL;
bool terminal(RequestPhase phase) noexcept {
    const bool result = phase != RequestPhase::queued && phase != RequestPhase::admitted;
    return result;
}
bool valid_clip(ClipShape clip) noexcept {
    const bool valid = clip.frames > 0 && clip.frames <= maximum_clip_frames &&
        clip.bar_frames > 0 && clip.bar_frames <= clip.frames;
    return valid;
}
}
BoundaryResult next_boundary(std::uint64_t render_frame, std::uint64_t current_position,
    ClipShape clip, std::uint64_t cutoff, std::uint64_t available) noexcept {
    const bool valid = valid_clip(clip);
    if (!valid || current_position >= clip.frames) { return {ScheduleStatus::invalid, 0}; }
    if (cutoff == maximum_frame) { return {ScheduleStatus::overflow, 0}; }
    const std::uint64_t lower = std::max({render_frame, available, cutoff + 1});
    const std::uint64_t offset = (lower - render_frame) % clip.frames;
    const std::uint64_t position = (current_position + offset) % clip.frames;
    std::uint64_t delta{};
    const std::uint64_t bar_position = position % clip.bar_frames;
    if (bar_position != 0) { delta = std::min(clip.bar_frames - bar_position, clip.frames - position); }
    if (delta > maximum_frame - lower) { return {ScheduleStatus::overflow, 0}; }
    const BoundaryResult result{ScheduleStatus::ok, lower + delta};
    return result;
}
double outgoing_weight(std::uint64_t index, std::uint64_t frames) noexcept {
    if (frames <= 1 || index >= frames) { return 0; }
    const double weight = 1.0 - static_cast<double>(index) / static_cast<double>(frames - 1);
    return weight;
}
LoopScheduler::LoopScheduler(std::uint64_t epoch, std::uint64_t initial_frame,
                             std::uint64_t first_id) noexcept
    : epoch_(epoch), frame_(initial_frame), next_id_(first_id), closed_(epoch == 0 || first_id == 0) {}
RequestResult LoopScheduler::change(ClipShape clip, ChangeTiming timing) noexcept {
    const bool valid = valid_clip(clip);
    if (!valid || timing.lead_frames > maximum_lead_frames || timing.fade_frames > maximum_fade_frames) {
        return {ScheduleStatus::invalid, 0};
    }
    std::size_t payload{};
    while (payload < payload_capacity && payloads_[payload].phase != PayloadPhase::free) { ++payload; }
    if (payload == payload_capacity) { return {ScheduleStatus::full, 0}; }
    const RequestResult result = change_in(payload, clip, timing);
    return result;
}
RequestResult LoopScheduler::change_in(std::size_t payload, ClipShape clip, ChangeTiming timing) noexcept {
    const bool valid = valid_clip(clip);
    if (!valid || timing.lead_frames > maximum_lead_frames || timing.fade_frames > maximum_fade_frames ||
        payload >= payload_capacity || payloads_[payload].phase != PayloadPhase::free) {
        return {ScheduleStatus::invalid, 0};
    }
    Command item{};
    item.kind = CommandKind::change;
    item.payload = payload;
    item.timing = timing;
    RequestResult result = enqueue(item);
    if (result.status == ScheduleStatus::ok) {
        payloads_[payload] = {PayloadPhase::retained, clip};
        result.payload = payload;
    }
    return result;
}
RequestResult LoopScheduler::command(CommandKind kind, double gain, std::uint64_t target) noexcept {
    const bool known = kind == CommandKind::pause || kind == CommandKind::resume ||
        kind == CommandKind::stop || kind == CommandKind::gain || kind == CommandKind::cancel;
    if (!known || !std::isfinite(gain) || gain < 0 || gain > 1) {
        return {ScheduleStatus::invalid, 0};
    }
    Command item{};
    item.kind = kind;
    item.gain = gain;
    item.target = target;
    const RequestResult result = enqueue(item);
    return result;
}
RequestResult LoopScheduler::enqueue(Command item) noexcept {
    if (closed_) { return {ScheduleStatus::closed, 0}; }
    if (next_id_ == 0) { return {ScheduleStatus::overflow, 0}; }
    if (queued_ == command_capacity) { return {ScheduleStatus::full, 0}; }
    std::size_t receipt = receipt_capacity;
    for (std::size_t i = 0; i < receipt_capacity; ++i) {
        const std::size_t candidate = (receipt_cursor_ + i) % receipt_capacity;
        const bool reusable = terminal(receipts_[candidate].phase);
        if (reusable) { receipt = candidate; break; }
    }
    if (receipt == receipt_capacity) { return {ScheduleStatus::full, 0}; }
    item.id = next_id_;
    next_id_ = next_id_ == maximum_frame ? 0 : next_id_ + 1;
    receipts_[receipt] = {ScheduleStatus::ok, item.id, epoch_, 0, 0, RequestPhase::queued};
    receipt_cursor_ = (receipt + 1) % receipt_capacity;
    const std::size_t tail = (head_ + queued_) % command_capacity;
    commands_[tail] = item;
    ++queued_;
    const RequestResult result{ScheduleStatus::ok, item.id};
    return result;
}
Receipt LoopScheduler::poll(std::uint64_t id) const noexcept {
    if (id == 0) { return {}; }
    for (const Receipt& receipt : receipts_) {
        if (receipt.id == id) { return receipt; }
    }
    return {};
}
void LoopScheduler::finish(std::uint64_t id, RequestPhase phase) noexcept {
    for (Receipt& receipt : receipts_) {
        if (receipt.id == id) {
            receipt.phase = phase;
            receipt.application_frame = frame_;
            if (phase == RequestPhase::rejected) { receipt.reason = ScheduleStatus::overflow; }
            return;
        }
    }
}
void LoopScheduler::retire(std::size_t index) noexcept {
    if (index < payload_capacity) { payloads_[index].phase = PayloadPhase::retired; }
}
void LoopScheduler::cancel_pending(RequestPhase phase) noexcept {
    if (!pending_) { return; }
    const Pending cancelled = *pending_;
    pending_.reset();
    retire(cancelled.payload);
    finish(cancelled.id, phase);
}
void LoopScheduler::apply(Command item) noexcept {
    if (item.kind == CommandKind::change) {
        std::uint64_t boundary = frame_;
        if (current_ != SamplePlan::no_payload) {
            const std::uint64_t remaining = outgoing_ ? (*outgoing_).fade_frames - (*outgoing_).fade_index : 0;
            if (item.timing.lead_frames > maximum_frame - frame_ || remaining > maximum_frame - frame_) {
                retire(item.payload); finish(item.id, RequestPhase::rejected); return;
            }
            const BoundaryResult next = next_boundary(frame_, current_position_, payloads_[current_].clip,
                frame_ + item.timing.lead_frames, frame_ + remaining);
            if (next.status != ScheduleStatus::ok || item.timing.fade_frames > maximum_frame - next.frame) {
                retire(item.payload); finish(item.id, RequestPhase::rejected); return;
            }
            boundary = next.frame;
        }
        cancel_pending(RequestPhase::replaced);
        pending_ = Pending{item.payload, item.id, boundary, item.timing.fade_frames};
        return;
    }
    if (item.kind == CommandKind::pause) { paused_ = true; }
    else if (item.kind == CommandKind::resume) { paused_ = false; }
    else if (item.kind == CommandKind::gain) { gain_ = item.gain; }
    else if (item.kind == CommandKind::stop) {
        cancel_pending(RequestPhase::cancelled);
        retire(current_);
        if (outgoing_) { retire((*outgoing_).payload); }
        current_ = SamplePlan::no_payload;
        current_position_ = 0;
        outgoing_.reset();
    } else if (item.kind == CommandKind::cancel) {
        if (pending_ && (*pending_).id == item.target) {
            cancel_pending(RequestPhase::cancelled);
        } else {
            const Receipt target = poll(item.target);
            finish(item.id, target.status == ScheduleStatus::expired ? RequestPhase::expired_target : RequestPhase::too_late);
            return;
        }
    }
    finish(item.id, RequestPhase::applied);
}
void LoopScheduler::ingest() noexcept {
    const std::size_t count = queued_;
    for (std::size_t i = 0; i < count; ++i) {
        const Command item = commands_[head_];
        head_ = (head_ + 1) % command_capacity;
        --queued_;
        for (Receipt& receipt : receipts_) {
            if (receipt.id == item.id) {
                receipt.phase = RequestPhase::admitted;
                receipt.admission_frame = frame_;
                break;
            }
        }
        apply(item);
    }
}
SamplePlan LoopScheduler::next_sample() noexcept {
    SamplePlan result{};
    result.frame = frame_;
    if (closed_ || paused_) { return result; }
    if (frame_ == maximum_frame) { shutdown(); return result; }
    // The previous SamplePlan has been consumed before this next model step.
    if (outgoing_ && (*outgoing_).fade_index == (*outgoing_).fade_frames) {
        retire((*outgoing_).payload);
        outgoing_.reset();
    }
    if (pending_ && frame_ == (*pending_).boundary) {
        const Pending applied = *pending_;
        pending_.reset();
        // The clip playing fades out; with no clip, or a fade of at most one
        // frame, nothing does.
        if (outgoing_) { retire((*outgoing_).payload); }
        outgoing_.reset();
        if (current_ != SamplePlan::no_payload) {
            if (applied.fade_frames <= 1) {
                retire(current_);
            } else {
                outgoing_ = Outgoing{current_, current_position_, 0, applied.fade_frames};
            }
        }
        current_ = applied.payload;
        current_position_ = 0;
        finish(applied.id, RequestPhase::applied);
    }
    if (current_ != SamplePlan::no_payload) {
        result.current = current_;
        result.current_position = current_position_;
        result.current_gain = gain_;
        current_position_ = (current_position_ + 1) % payloads_[current_].clip.frames;
    }
    if (outgoing_) {
        Outgoing& fading = *outgoing_;
        result.outgoing = fading.payload;
        result.outgoing_position = fading.position;
        const double weight = outgoing_weight(fading.fade_index, fading.fade_frames);
        result.outgoing_gain = gain_ * weight;
        fading.position = (fading.position + 1) % payloads_[fading.payload].clip.frames;
        ++fading.fade_index;
    }
    ++frame_;
    return result;
}
std::size_t LoopScheduler::collect_retired() noexcept {
    std::size_t count{};
    for (Payload& payload : payloads_) {
        if (payload.phase == PayloadPhase::retired) { payload = {}; ++count; }
    }
    return count;
}
void LoopScheduler::shutdown() noexcept {
    closed_ = true;
    queued_ = 0;
    current_ = SamplePlan::no_payload;
    outgoing_.reset();
    pending_.reset();
    for (Payload& payload : payloads_) {
        if (payload.phase == PayloadPhase::retained) { payload.phase = PayloadPhase::retired; }
    }
    for (Receipt& receipt : receipts_) {
        const bool complete = terminal(receipt.phase);
        if (!complete) { receipt.phase = RequestPhase::closed; receipt.application_frame = frame_; }
    }
}
PayloadPhase LoopScheduler::payload_phase(std::size_t index) const noexcept {
    if (index >= payload_capacity) { return PayloadPhase::free; }
    return payloads_[index].phase;
}
std::size_t LoopScheduler::retained_payloads() const noexcept {
    std::size_t count{};
    for (const Payload& payload : payloads_) {
        if (payload.phase != PayloadPhase::free) { ++count; }
    }
    return count;
}
}

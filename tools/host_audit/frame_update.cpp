// Deterministic consumer of the display-paced update contract. No native
// event loop, sleep, raster backend or application code is needed.
#include "gui_forms/animation/frame_update/frame_update.hpp"
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/animation/frame_update/frame_publication.hpp"
#include "../../src/core/host/windowing/frame_turn.hpp"

#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
using namespace gui_forms;
using namespace std::chrono_literals;

void check(bool accepted, const char* message) {
    if (!accepted) {
        throw std::runtime_error(message);
    }
}

class Probe final : public Control {
public:
    explicit Probe(StableId id) : Control(std::move(id)) {}

    AnimationTickResult apply(int value, FrameTime when) {
        ++calls;
        last = value;
        presentation = when;
        if (value == 1000) {
            resubmitted = update.submit(1001);
            return AnimationTickResult::damaged;
        }
        return AnimationTickResult::unchanged;
    }

    using Publication = FramePublication<Probe, int>;
    Publication publication{*this, &Probe::publish};
    std::uint64_t held{};
    int delivered{};
    void publish(Publication::Grant grant, FrameTime) {
        held = grant.ticket;
        delivered = grant.value;
    }
    FrameUpdate<Probe, int> update{*this, &Probe::apply};
    FrameTime presentation{};
    int last{};
    int calls{};
    bool resubmitted{};
};

void exercise() {
    const std::shared_ptr<Probe> owner = make_control<Probe>(StableId("update.probe"));
    Probe& probe = *owner;
    Window window(owner, {80.0, 60.0});
    check(window.set_display_timing(DisplayTiming::fixed_rate(8ms)), "initial timing");
    check(probe.publication.submit(1), "first offer");
    const FrameTime first = FrameClock::now() + 100ms;
    static_cast<void>(window.poll_frame_schedule(first));
    const std::uint64_t old_ticket = probe.held;
    check(probe.delivered == 1 && old_ticket != 0, "first grant");
    for (int i = 2; i <= 1000; ++i) {
        check(probe.publication.submit(i), "replace pending");
    }
    static_cast<void>(window.poll_frame_schedule(first + 20ms));
    check(!window.wants_display_frames() && probe.delivered == 1, "busy producer spun");
    probe.publication.release(old_ticket);
    static_cast<void>(window.poll_frame_schedule(first + 60ms));
    check(probe.delivered == 1000 && probe.held != old_ticket, "last isolated offer lost");
    probe.publication.release(old_ticket);
    check(probe.publication.outstanding() == probe.held, "duplicate acknowledgement");
    probe.publication.cancel();
    check(!probe.publication.pending() && !probe.publication.outstanding(), "cancel");
    for (int value = 1; value <= 1000; ++value) {
        check(probe.update.submit(value), "submit");
    }
    check(probe.calls == 0 && probe.update.pending(), "input did work synchronously");
    const FrameTime late = first + 100ms;
    using detail::FrameTurn;
    for (FrameTurn turn : {FrameTurn::input, FrameTurn::repaint}) {
        if (detail::advances_frame_schedule(turn, true)) {
            static_cast<void>(window.poll_frame_schedule(late));
        }
        check(probe.calls == 0 && probe.update.pending(), "incidental poll");
        check(detail::advances_frame_schedule(turn, false), "lost wake fallback");
    }
    check(detail::advances_frame_schedule(FrameTurn::lifecycle, true), "occlusion recovery");
    if (detail::advances_frame_schedule(FrameTurn::schedule, true)) {
        static_cast<void>(window.poll_frame_schedule(late));
    }
    check(probe.calls == 1 && probe.last == 1000 && probe.resubmitted &&
          probe.presentation == next_presentation(window.display_timing(), late), "late or reentrant update");
    static_cast<void>(window.poll_frame_schedule(late + 40ms));
    check(probe.calls == 1 && probe.update.pending(), "unpainted update ran twice");
    check(window.set_display_timing(DisplayTiming::fixed_rate(20ms)), "rate change");
    probe.update.note_painted();
    static_cast<void>(window.poll_frame_schedule(late + 100ms));
    check(probe.calls == 2 && probe.last == 1001 && !probe.update.pending() &&
          probe.presentation == next_presentation(window.display_timing(), late + 100ms), "paint did not resume");
    static_cast<void>(window.poll_frame_schedule(late + 200ms));
    check(!window.wants_display_frames(), "idle clock");
    check(probe.update.submit(2000), "restart");
    probe.update.cancel();
    static_cast<void>(window.poll_frame_schedule(late + 300ms));
    check(probe.calls == 2 && !probe.update.pending(), "cancelled update was delivered");
    check(probe.update.submit(3000), "restart before shutdown");
    window.cancel_frame_requests();
    probe.update.note_painted();
    static_cast<void>(window.poll_frame_schedule(late + 400ms));
    check(probe.calls == 2 && !probe.update.pending(), "revoked update was delivered");
}
}

int main() {
    try {
        exercise();
        std::puts("FrameUpdate checks passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}

#pragma once

#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/live_surface/types/live_surface_types.hpp"

#include "../slots/live_surface_slots.hpp"
#include "live_surface_wake_list.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stxlib/threads.hpp>
#include <vector>

namespace gui_forms::detail {

struct LiveSurfaceBuffer final {
    LiveSurfaceDescription description{};
    std::uint64_t row_bytes{};
    std::vector<std::byte> pixels;
    // Stamps the leases' pixel views (borrow sanitizer, stage 3). A write
    // lease's views end when it publishes or abandons the buffer; a frame's
    // when the producer acquires the buffer again for writing. Readers and
    // the producer are on different threads, so any_thread.
    BorrowLender lender{BorrowThreading::any_thread};
};

// Calls one wake of a list (LiveSurfaceWakeList::for_each) if it is still
// connected, behind the fail-fast gate at its site: a publication's or
// reconfigure's wake, and a presentation's.
struct CallLiveWake final {
    void operator()(const std::shared_ptr<LiveSurfaceWake>& wake) const noexcept {
        if (!wake || !(*wake).connected.load(std::memory_order_acquire) || !(*wake).callback) {
            return;
        }
        call_library_failing_fast("live_surface.wake", (*wake).callback);
    }
};
struct CallPresentedWake final {
    void operator()(const std::shared_ptr<LiveSurfaceWake>& wake) const noexcept {
        if (!wake || !(*wake).connected.load(std::memory_order_acquire) || !(*wake).callback) {
            return;
        }
        // Application code (connect_presented_wake takes any callable): the
        // caller holds the surface's state across the call (held).
        call_out_held_gated("live_surface.presented_wake", (*wake).callback);
    }
};

struct LiveSurfaceState final {
    mutable stxlib::Mutex mutex;
    LiveSurfaceDescription description{};
    std::vector<std::shared_ptr<LiveSurfaceBuffer>> buffers;
    // Who holds each buffer (free, writing, granted, presenting), the
    // generation each holds, and the latest frame; slots.count() equals
    // buffers.size().
    LiveSurfaceSlots slots;
    std::uint64_t epoch{1};
    std::uint64_t generation{};
    // The content tag of the published frame (LiveSurfaceWriteLease::publish).
    std::uint64_t content_tag{};
    std::uint64_t publishes{};
    // Frames retired without the presenter taking them (snapshot's
    // skipped_frames).
    std::uint64_t skipped_frames{};
    std::uint64_t dropped_acquires{};
    std::uint64_t read_acquires{};
    std::uint64_t last_read_generation{};
    std::uint64_t next_wake_sequence{1};
    Rect damage{};
    // Invalid region: everything published since the presenter last took a
    // frame for presentation, like a window's update region. It starts as
    // the whole surface and is cleared only by acquire_for_presentation.
    Rect presentation_region{};
    // The same region for the window's live drain (take_window_damage),
    // which damages what is painted above the surface: everything published
    // since the drain last took it, starting as the whole surface.
    Rect window_region{};
    // The one presenter that consumes presentation_region. Identity only.
    const void* presenter{};
    // The previous epoch's last published frame, presented (scaled to the
    // destination) until the first publication after reconfigure, so a
    // producer that is a frame late shows a stretched picture, not black.
    std::shared_ptr<LiveSurfaceBuffer> carried;
    std::uint64_t carried_epoch{};
    std::uint64_t carried_generation{};
    std::uint64_t carried_content_tag{};
    // The wakes a publication or reconfigure calls, and those a
    // presentation report or a presenter's take calls: atomic snapshots,
    // read without the mutex, written (connect, disconnect) under it.
    LiveSurfaceWakeList wakes;
    // Presentation feedback (design note sections 7 and 8): the presenter's
    // last report, the wakes it signals, and the condition producers'
    // pacers wait on (notified on every report and on LiveSurfacePacer::arm).
    LivePresentationRecord presentation_record{};
    LiveSurfaceWakeList presented_wakes;
    // Signalled after a presentation report, an arm() or a pacer's stop;
    // each signaller first raises wake_sequence under the mutex, which a
    // waiting pacer compares with the value it last planned at.
    stxlib::ConditionVariable presented;
    std::uint64_t wake_sequence{};
};

} // namespace gui_forms::detail

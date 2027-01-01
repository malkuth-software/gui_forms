#pragma once
// The display timing of the monitor a window is on, from that monitor's own
// vertical blanks (design note frame-source, section 3). DWM's composition
// timing describes the primary display only; on any other monitor a thread
// waits for each vertical blank of the DXGI output that drives it
// (IDXGIOutput::WaitForVBlank), stamps it on the frame clock, and measures
// the period and phase from the stamps (DisplayTimingEstimator), which the
// window reads before each frame poll. DXGI is loaded at run time
// (LoadLibraryExW and GetProcAddress, as dwmapi is), so the host's image
// imports no graphics library (cmake/check_windows_boundaries.cmake), and
// it is loaded on the waiting thread, never on the UI thread a window
// starts on. One clock serves every window of a run (Windows start-up):
// each window is a client with its own wish, and the thread times the
// monitor of the first client that wants one.
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/scheduler/display_timing/display_timing.hpp"

#include <windows.h>

#include <array>
#include <cstddef>

#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms::host::windows_detail {

class WindowsVBlankClock final : public LibraryAllocated {
public:
    // The most clients one clock serves: every window a run can hold
    // (HostWindowing::maximum_windows initial and runtime windows, and
    // those closed in the current turn).
    static constexpr std::size_t maximum_clients = 128U;

    WindowsVBlankClock() = default;
    WindowsVBlankClock(const WindowsVBlankClock&) = delete;
    WindowsVBlankClock& operator=(const WindowsVBlankClock&) = delete;
    ~WindowsVBlankClock();

    // Starts the waiting thread, at rest until wanted; the thread loads
    // DXGI and ends at once where it cannot (no timing is ever measured
    // then). True when the thread runs; true again, starting nothing, once
    // started. UI thread.
    bool start();
    // Stops and joins the thread. Called before the windows go; safe when
    // never started.
    void stop() noexcept;
    // `client`'s monitor and whether it wants timing now (frames are paced
    // to the display, and the monitor is not the one DWM times). The
    // thread times the monitor of the first client, in the order clients
    // first asked, that wants timing; it waits for nothing while none
    // does, and finds the output again when that monitor changes. A client
    // beyond maximum_clients is not served (its window keeps the mode
    // rate). UI thread.
    void want(const void* client, HMONITOR monitor, bool wanted) noexcept;
    // Forgets `client`, whose window goes; nothing for an unknown client.
    // UI thread.
    void forget(const void* client) noexcept;
    // The timing measured for `monitor` (DisplayTimingSource::display: the
    // stamps are the display's own vertical blanks); nothing before the
    // stamps agree or for another monitor. UI thread.
    [[nodiscard]] stxlib::Optional<DisplayTiming> timing(HMONITOR monitor) const;

private:
    // One client's wish. Guarded by mutex_.
    struct Want final {
        const void* client{};
        HMONITOR monitor{};
        bool wanted{};
    };

    // The waiting thread's entry (stxlib::Thread) and its wake condition:
    // a stop, or timing wanted for a monitor. The condition reads state
    // mutex_ guards and is called with it held.
    static void thread_main(const stxlib::StopSignal& stop, void* context) noexcept;
    [[nodiscard]] static bool wake_now(const void* context) noexcept;
    // The monitor to time: the first wanting client's; null when none
    // wants one. Called with mutex_ held.
    [[nodiscard]] HMONITOR wanted_monitor() const noexcept;
    // Signals the thread when the monitor to time changed. Called with
    // mutex_ released; `before` is wanted_monitor() before the change.
    void notify_if_changed(HMONITOR before) noexcept;

    void run(const stxlib::StopSignal& stop);

    mutable stxlib::Mutex mutex_;
    stxlib::ConditionVariable changed_;
    // Guarded by mutex_. wants_ holds want_count_ live entries, first
    // asked first; the rest are empty.
    std::array<Want, maximum_clients> wants_{};
    std::size_t want_count_{};
    bool stopping_{};
    HMONITOR measured_monitor_{};
    stxlib::Optional<DisplayTiming> measured_;
    // Last: joined before the state its thread reads goes.
    stxlib::Thread thread_;
};

} // namespace gui_forms::host::windows_detail

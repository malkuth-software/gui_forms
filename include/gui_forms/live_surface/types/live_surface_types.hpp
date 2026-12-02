#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/scheduler/types/scheduler_types.hpp"
#include "gui_forms/types.hpp"

#include <cstddef>
#include <cstdint>

namespace gui_forms {

// Premultiplied sRGB BGRA8, the one pixel format of every surface and raster
// (SK2): blue, green, red and alpha bytes in memory order.
enum class LiveSurfacePixelFormat : std::uint8_t {
    bgra32_premultiplied_srgb,
};

// Valid before attachment: bgra32_premultiplied_srgb on every host. Opaque
// pixels allow a straight copy for pixel-aligned, unscaled presentation at
// full opacity.
[[nodiscard]] GUI_FORMS_API LiveSurfacePixelFormat native_live_surface_pixel_format() noexcept;

inline constexpr std::size_t default_live_surface_buffer_count = 3U;
inline constexpr std::size_t minimum_live_surface_buffer_count = 2U;
inline constexpr std::size_t maximum_live_surface_buffer_count = 8U;

// How a surface's producer is paced (docs/user/animation-and-live-content.md,
// "Choose a pacing"). Inventory is the default, for animation, video and
// every producer that renders as soon as it can (the owner's ruling,
// 2026-12-01).
enum class LivePacing : std::uint8_t {
    // Bounded by the buffers: the producer renders whenever a buffer is
    // free and is refused (an empty write lease: WOULD_BLOCK) when none is.
    // Frames the presenter has not taken stay granted until its next tick,
    // which takes the newest and retires the older ones, so the producer is
    // never more than buffer_count - 1 frames ahead of the screen. Its rate
    // is its own paint rate up to the display's: a frame that costs more
    // than a refresh lowers it to that cost, not to half the display rate.
    inventory,
    // Bounded by the display: one frame in flight. The producer renders its
    // next frame once the presenter showed the last (LiveSurfacePacer), and
    // a new publication replaces a frame the presenter has not taken
    // (latest wins). For surfaces where input-to-photon latency matters
    // most: a text editor, a drawing canvas under the pen.
    display,
};

inline constexpr std::uint32_t default_live_frames_in_flight = 2U;
inline constexpr std::uint32_t maximum_live_frames_in_flight = 2U;

// A producer's pacing and, under inventory pacing, how many frames it may
// have in flight beyond the one on the screen: 1 (two buffers) or 2 (three
// buffers, the default). Display pacing always keeps one in flight.
struct GUI_FORMS_API LivePacingPolicy final {
    LivePacing pacing{LivePacing::inventory};
    std::uint32_t frames_in_flight{default_live_frames_in_flight};
};

// True for a defined pacing with frames_in_flight 1 or 2.
[[nodiscard]] GUI_FORMS_API bool valid_live_pacing_policy(LivePacingPolicy policy) noexcept;
// The LiveSurface buffer count for `policy`: frames_in_flight + 1 under
// inventory pacing, default_live_surface_buffer_count under display pacing.
// Precondition: valid_live_pacing_policy(policy).
[[nodiscard]] GUI_FORMS_API std::size_t live_surface_buffers_for(LivePacingPolicy policy) noexcept;

// Who produces a surface's frames, for diagnostics (the invalidation
// overlay names a frame's presentation by it): a program's producer or a
// sub-surface, or a compatibility paint endpoint presenting external
// double-buffered content (child-window or GDI drawing).
enum class LiveSurfaceOrigin : std::uint8_t { producer, compatibility_paint };

struct GUI_FORMS_API LiveSurfaceDescription final {
    std::uint32_t width{};
    std::uint32_t height{};
    LiveSurfacePixelFormat pixel_format{
        LiveSurfacePixelFormat::bgra32_premultiplied_srgb};
    // A smaller pool favors latency and memory; a larger pool tolerates more
    // compositor-held read leases before a producer must drop a frame.
    std::size_t buffer_count{default_live_surface_buffer_count};
    // The producer promises every pixel has alpha 255; the presenter may copy
    // instead of blend, and need not paint what lies under it.
    bool opaque{};
    LiveSurfaceOrigin origin{LiveSurfaceOrigin::producer};
    // What happens to a frame the presenter has not taken when a newer one
    // is published (LivePacing): inventory keeps it granted until the
    // presenter's next tick, display retires it at once. A surface no
    // presenter has taken a frame from (acquire_for_presentation) retires it
    // at once under either: nothing would ever take it.
    LivePacing pacing{LivePacing::inventory};
};

struct GUI_FORMS_API LiveSurfaceSnapshot final {
    LiveSurfaceDescription description{};
    std::uint64_t epoch{};
    std::uint64_t published_generation{};
    std::uint64_t publishes{};
    std::uint64_t dropped_acquires{};
    std::uint64_t read_acquires{};
    // Newest generation ever sampled by a terminal renderer. This is a
    // sampling diagnostic, not a compositor-present acknowledgement.
    std::uint64_t last_read_generation{};
    bool write_active{};
    bool has_frame{};
    // True between reconfigure and the first publication of the new epoch,
    // while acquire_latest()/acquire_for_presentation() return the previous
    // epoch's last frame (at its own size) instead of nothing.
    bool carries_previous_frame{};
    // The content tag of the frame acquire_latest() returns (the carried
    // frame's while carries_previous_frame); zero when there is none.
    std::uint64_t content_tag{};
    // Frames published but never taken by the presenter: retired at a
    // newer publication (display pacing, or no presenter) or at the
    // presenter's tick that took a newer one (inventory pacing). Their
    // damage is folded into the presenter's region, so nothing is lost.
    std::uint64_t skipped_frames{};
    // Frames granted and not yet taken by the presenter, now.
    std::uint32_t granted_frames{};
    // Buffers a producer could take now: free, and leased to no reader.
    std::uint32_t free_buffers{};
};

// Where a host's present tick takes its phase from (threaded sub-surfaces
// design note sections 7 and 8).
enum class LiveTimingSource : std::uint8_t {
    // No presenter has reported yet.
    none,
    // The display's own vertical blank: the compositor's timing on Windows,
    // the display link on macOS, frame callbacks or Present completions on
    // Linux.
    display_phased,
    // A timer phased from the last presentation the display completed.
    phased_timer,
    // A fixed cadence (60 Hz) without display timing.
    fallback,
};

// The display timing a presenter publishes after each present tick: data
// only, read by producers without the presenter's thread.
struct GUI_FORMS_API LiveDisplayTiming final {
    // The display's refresh period; zero when unknown.
    FrameInterval refresh_period{};
    // The vertical blank the tick was phased to (FrameClock time).
    FrameTime last_vblank{};
    LiveTimingSource source{LiveTimingSource::none};
};

// What the presenter last reported for one surface (LiveSurface::
// notify_presented).
struct GUI_FORMS_API LivePresentationRecord final {
    LiveDisplayTiming timing{};
    // The newest generation the presenter put on the screen.
    std::uint64_t presented_generation{};
    // Reports so far: one per present tick that showed this surface.
    std::uint64_t presents{};
};

} // namespace gui_forms

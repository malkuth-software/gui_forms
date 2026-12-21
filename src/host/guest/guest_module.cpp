// The module's guests (guest_host.hpp): a count of live GuestSurfaces, and
// what the last one releases. A guest module is unloaded while its host
// program keeps running (a plug-in editor closed for good), so what the
// module keeps for all its guests must go with the last of them: nothing
// of it may stay registered with the platform, no thread of it may run,
// and its memory must be free to go back at the unload (owner, 2026-12-21:
// at the last destroy, nothing registered remains).
//
// The order, at the last guest's destruction (its native host already
// destroyed, so no window, timer or run-loop source of it remains):
// 1. the native hosts' registered releases, newest first (Windows: the
//    guest window class);
// 2. the shared worker pool, joined (AtomicThreadPool::shutdown_shared:
//    for the rest of the process; a later guest runs its batches on its
//    own thread);
// 3. the renderer's caches (render::shutdown_skia_library);
// 4. STXlib's release of the module's memory at its unload is permitted
//    (stxlib::permit_module_release); a new guest withholds it again.

#include "guest_host.hpp"

#include "gui_forms/threading.hpp"
#include "../../render/skia/raster/skia_raster.hpp"

#include <stxlib/module_release.hpp>

#include <atomic>
#include <cstddef>

namespace gui_forms::detail {

namespace {

constexpr std::size_t release_capacity = 8;

// UI thread only, as every guest is; the count is atomic so that a check
// from another thread (diagnostics) reads it whole.
constinit std::atomic<std::uint32_t> guest_count{0};
constinit GuestModuleRelease releases[release_capacity]{};
constinit std::size_t release_count{0};

void release_module_shares() noexcept {
    // Let go of each before it runs (rule 1), newest first.
    while (release_count > 0) {
        release_count = release_count - 1;
        const GuestModuleRelease release = releases[release_count];
        releases[release_count] = nullptr;
        if (release != nullptr) {
            release();
        }
    }
    AtomicThreadPool::shutdown_shared();
    render::shutdown_skia_library();
    stxlib::permit_module_release();
}

} // namespace

GuestHost::~GuestHost() {}

void guest_module_on_release(const GuestModuleRelease release) noexcept {
    for (std::size_t index = 0; index < release_count; ++index) {
        if (releases[index] == release) {
            return;
        }
    }
    if (release_count == release_capacity) {
        return;
    }
    releases[release_count] = release;
    release_count = release_count + 1;
}

GuestModuleUse::GuestModuleUse() noexcept {
    if (guest_count.fetch_add(1, std::memory_order_acq_rel) == 0) {
        stxlib::hold_module_release();
    }
}

GuestModuleUse::~GuestModuleUse() {
    if (guest_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        release_module_shares();
    }
}

std::uint32_t live_guests() noexcept {
    const std::uint32_t count = guest_count.load(std::memory_order_acquire);
    return count;
}

} // namespace gui_forms::detail

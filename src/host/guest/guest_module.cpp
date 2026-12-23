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
// 2. the shared worker pool, joined (AtomicThreadPool::shutdown_shared);
// 3. the renderer's caches (render::shutdown_skia_library), and the renderer
//    begun again, empty (render::restart_skia_library);
// 4. STXlib's release of the module's memory at its unload is permitted
//    (stxlib::permit_module_release); a new guest withholds it again.
//
// The module may also stay loaded and be used again: a host that keeps it for
// its next editor, or macOS, which never unmaps an image with Objective-C
// classes. The renderer is begun at the release, not at the next guest: an
// embedder builds its form before the GuestSurface, and a form may use the
// renderer. The pool opens with the first guest (reopen_shared), so that no
// thread can start while no guest exists and the host may unload the module;
// batches before that run on their callers.

#include "guest_host.hpp"

#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/threading.hpp"
#include "../../render/skia/raster/skia_raster.hpp"

#include <stxlib/module_release.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace gui_forms::detail {

namespace {

constexpr std::size_t release_capacity = 8;

// The registered releases, oldest first.
struct ModuleReleases final {
    GuestModuleRelease entries[release_capacity]{};
    std::size_t count{0};
};

// UI thread only, as every guest is; the count is atomic so that a check
// from another thread (diagnostics) reads it whole.
constinit std::atomic<std::uint32_t> guest_count{0};
using HeldReleases = ProcessStatic<ModuleReleases>;
static_assert(std::is_trivially_destructible_v<HeldReleases>);
constinit HeldReleases module_releases{};

void release_module_shares() noexcept {
    ModuleReleases& releases = module_releases.get();
    // Let go of each before it runs (rule 1), newest first.
    while (releases.count > 0) {
        releases.count = releases.count - 1;
        const GuestModuleRelease release = releases.entries[releases.count];
        releases.entries[releases.count] = nullptr;
        if (release != nullptr) {
            release();
        }
    }
    AtomicThreadPool::shutdown_shared();
    render::shutdown_skia_library();
    render::restart_skia_library();
    stxlib::permit_module_release();
}

} // namespace

GuestHost::~GuestHost() {}

void guest_module_on_release(const GuestModuleRelease release) noexcept {
    ModuleReleases& releases = module_releases.get();
    for (std::size_t index = 0; index < releases.count; ++index) {
        if (releases.entries[index] == release) {
            return;
        }
    }
    if (releases.count == release_capacity) {
        return;
    }
    releases.entries[releases.count] = release;
    releases.count = releases.count + 1;
}

GuestModuleUse::GuestModuleUse() noexcept {
    if (guest_count.fetch_add(1, std::memory_order_acq_rel) == 0) {
        stxlib::hold_module_release();
        AtomicThreadPool::reopen_shared();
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

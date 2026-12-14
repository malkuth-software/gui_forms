// Allocations after start-up (include/gui_forms/allocation/allocation_sites/
// allocation_sites.hpp; STXC G2).
//
// The measurement build (GUI_FORMS_ALLOCATION_SITES=1) keeps two fixed
// tables in static storage, so measuring allocates nothing and cannot
// recurse into the seam it measures:
//   live   every library block still live: its address, bytes and site
//          (open addressing, live_capacity slots, tombstones on release);
//   sites  each distinct call site seen after start-up: its return
//          addresses (site_frames, innermost first, from the seam's caller
//          out), how many allocations and bytes, and how many live now.
// One flag lock guards both (allocations come from every thread). Its
// holder calls only stxlib::capture_stack_trace, which allocates nothing
// and takes no lock (STXlib proofs/REPORT.md, A2 P0), before it takes it.
// A table that is full counts the allocation as untracked and goes on.
//
// The report runs at exit (std::atexit, registered at the first
// initialization_finished) and on demand; it writes with std::fprintf and
// stxlib::write_stack_trace, neither of which allocates through the seam.

#include "gui_forms/allocation/allocation_sites/allocation_sites.hpp"

#include "core/allocation/allocation_sites/allocation_sites_seam.hpp"

#include <stxlib/stack_trace.hpp>
#include <stxlib/types.hpp>
#include <stxlib/view.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <span>

namespace gui_forms {

namespace {

constinit std::atomic<bool> start_up_over{false};

} // namespace

bool initialization_has_finished() noexcept {
    const bool over = start_up_over.load(std::memory_order_acquire);
    return over;
}

#if GUI_FORMS_ALLOCATION_SITES_ON

namespace {

constexpr std::size_t live_capacity = std::size_t{1} << 20;
constexpr std::size_t site_capacity = 8192;
constexpr std::size_t site_frames = 12;
// Frames skipped: capture_stack_trace's caller (note_allocation) and the
// seam (library_allocate); the first kept is the seam's caller.
constexpr std::size_t skipped_frames = 2;
constexpr std::uintptr_t tombstone = 1;
constexpr std::uint32_t no_site = 0xFFFFFFFFU;

struct LiveBlock final {
    std::uintptr_t address{0};  // 0 empty, 1 tombstone
    std::uint64_t bytes{0};
    std::uint32_t site{no_site};
};

struct Site final {
    std::uint64_t key{0};
    std::uint32_t frame_count{0};
    stxlib::uptr frames[site_frames]{};
    std::uint64_t count{0};
    std::uint64_t bytes{0};
    std::uint64_t live{0};
};

struct Tables final {
    std::atomic<bool> locked{false};
    LiveBlock live[live_capacity]{};
    Site sites[site_capacity]{};
    std::uint64_t site_count{0};
    std::uint64_t live_bytes{0};
    std::uint64_t peak_live_bytes{0};
    std::uint64_t allocations_before{0};
    std::uint64_t allocations_after{0};
    std::uint64_t bytes_after{0};
    std::uint64_t untracked{0};
};

constinit Tables tables{};
constinit std::atomic<bool> report_registered{false};
// The report's copy of the sites, ordered; one report at a time.
constinit std::atomic<bool> reporting{false};
constinit Site ordered[site_capacity]{};

class TablesLock final {
public:
    TablesLock() noexcept {
        while (tables.locked.exchange(true, std::memory_order_acquire)) {
        }
    }
    ~TablesLock() { tables.locked.store(false, std::memory_order_release); }
    TablesLock(const TablesLock&) = delete;
    TablesLock& operator=(const TablesLock&) = delete;
};

[[nodiscard]] std::uint64_t mixed(std::uint64_t value) noexcept {
    value = value ^ (value >> 33U);
    value = value * 0xFF51AFD7ED558CCDULL;
    value = value ^ (value >> 33U);
    return value;
}

[[nodiscard]] std::size_t live_slot(const std::uintptr_t address) noexcept {
    const std::size_t slot = static_cast<std::size_t>(mixed(address)) & (live_capacity - 1U);
    return slot;
}

// The site of these frames: found, or added; no_site when the table is
// full. Under the lock.
[[nodiscard]] std::uint32_t site_of(const std::span<const stxlib::uptr> frames) noexcept {
    const std::uint32_t count = static_cast<std::uint32_t>(frames.size());
    std::uint64_t key = count;
    for (std::uint32_t index = 0; index < count; ++index) {
        key = mixed(key ^ frames[index]);
    }
    std::size_t slot = static_cast<std::size_t>(key) & (site_capacity - 1U);
    for (std::size_t probe = 0; probe < site_capacity; ++probe) {
        Site& site = tables.sites[slot];
        if (site.frame_count == 0U) {
            site.key = key;
            site.frame_count = count == 0U ? 1U : count;
            for (std::uint32_t index = 0; index < count; ++index) {
                site.frames[index] = frames[index];
            }
            tables.site_count = tables.site_count + 1U;
            return static_cast<std::uint32_t>(slot);
        }
        if (site.key == key) {
            return static_cast<std::uint32_t>(slot);
        }
        slot = (slot + 1U) & (site_capacity - 1U);
    }
    return no_site;
}

void write_report_at_exit() noexcept { write_allocation_report(); }

} // namespace

namespace detail {

void note_allocation(const void* const block, const std::size_t size) noexcept {
    const bool after = start_up_over.load(std::memory_order_acquire);
    stxlib::uptr captured[site_frames + skipped_frames]{};
    std::uint32_t frame_count = 0;
    if (after) {
        const stxlib::usize taken =
            stxlib::capture_stack_trace(stxlib::MutableView<stxlib::uptr>(captured));
        frame_count = taken > skipped_frames ? static_cast<std::uint32_t>(taken - skipped_frames) : 0U;
    }
    const TablesLock scope;
    tables.live_bytes = tables.live_bytes + size;
    if (tables.live_bytes > tables.peak_live_bytes) {
        tables.peak_live_bytes = tables.live_bytes;
    }
    std::uint32_t site = no_site;
    if (after) {
        tables.allocations_after = tables.allocations_after + 1U;
        tables.bytes_after = tables.bytes_after + size;
        site = site_of(std::span<const stxlib::uptr>(captured).subspan(skipped_frames, frame_count));
        if (site != no_site) {
            Site& record = tables.sites[site];
            record.count = record.count + 1U;
            record.bytes = record.bytes + size;
            record.live = record.live + 1U;
        }
    } else {
        tables.allocations_before = tables.allocations_before + 1U;
    }
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(block);
    std::size_t slot = live_slot(address);
    for (std::size_t probe = 0; probe < live_capacity; ++probe) {
        LiveBlock& entry = tables.live[slot];
        if (entry.address == 0U || entry.address == tombstone) {
            entry = LiveBlock{.address = address, .bytes = size, .site = site};
            return;
        }
        slot = (slot + 1U) & (live_capacity - 1U);
    }
    tables.untracked = tables.untracked + 1U;
}

void note_release(const void* const block) noexcept {
    const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(block);
    const TablesLock scope;
    std::size_t slot = live_slot(address);
    for (std::size_t probe = 0; probe < live_capacity; ++probe) {
        LiveBlock& entry = tables.live[slot];
        if (entry.address == 0U) {
            return; // untracked
        }
        if (entry.address == address) {
            tables.live_bytes = tables.live_bytes - entry.bytes;
            if (entry.site != no_site) {
                tables.sites[entry.site].live = tables.sites[entry.site].live - 1U;
            }
            entry = LiveBlock{.address = tombstone, .bytes = 0, .site = no_site};
            return;
        }
        slot = (slot + 1U) & (live_capacity - 1U);
    }
}

} // namespace detail

void initialization_finished() noexcept {
    start_up_over.store(true, std::memory_order_release);
    if (!report_registered.exchange(true, std::memory_order_acq_rel)) {
        static_cast<void>(std::atexit(&write_report_at_exit));
    }
}

AllocationMeasurement allocation_measurement() noexcept {
    const TablesLock scope;
    AllocationMeasurement result{};
    result.allocations_before = tables.allocations_before;
    result.allocations_after = tables.allocations_after;
    result.bytes_after = tables.bytes_after;
    result.peak_live_bytes = tables.peak_live_bytes;
    result.sites = tables.site_count;
    result.untracked = tables.untracked;
    return result;
}

void write_allocation_report() noexcept {
    // A copy of the sites, taken under the lock; the writing happens after
    // it (std::fprintf and the symbol lookups may take the C library's
    // locks). A report asked for while one runs writes nothing.
    if (reporting.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    std::size_t count = 0;
    AllocationMeasurement totals{};
    {
        const TablesLock scope;
        for (std::size_t slot = 0; slot < site_capacity; ++slot) {
            if (tables.sites[slot].frame_count == 0U) {
                continue;
            }
            ordered[count] = tables.sites[slot];
            count = count + 1U;
        }
        totals.allocations_before = tables.allocations_before;
        totals.allocations_after = tables.allocations_after;
        totals.bytes_after = tables.bytes_after;
        totals.peak_live_bytes = tables.peak_live_bytes;
        totals.untracked = tables.untracked;
    }
    // Most frequent first (insertion sort: the report runs once).
    for (std::size_t index = 1; index < count; ++index) {
        const Site moving = ordered[index];
        std::size_t place = index;
        while (place > 0U && ordered[place - 1U].count < moving.count) {
            ordered[place] = ordered[place - 1U];
            place = place - 1U;
        }
        ordered[place] = moving;
    }
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr,
                                   "gui_forms allocation sites: %" PRIu64 " library allocations during start-up, "
                                   "%" PRIu64 " after (%" PRIu64 " bytes) at %zu sites; peak live library bytes "
                                   "%" PRIu64 "; untracked %" PRIu64 "\n",
                                   static_cast<std::uint64_t>(totals.allocations_before),
                                   static_cast<std::uint64_t>(totals.allocations_after),
                                   static_cast<std::uint64_t>(totals.bytes_after), count,
                                   static_cast<std::uint64_t>(totals.peak_live_bytes),
                                   static_cast<std::uint64_t>(totals.untracked)));
    for (std::size_t index = 0; index < count; ++index) {
        const Site& site = ordered[index];
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr,
                                       "site %zu: %" PRIu64 " allocations, %" PRIu64 " bytes, %" PRIu64 " live\n",
                                       index + 1U,
                                       static_cast<std::uint64_t>(site.count), static_cast<std::uint64_t>(site.bytes),
                                       static_cast<std::uint64_t>(site.live)));
        stxlib::write_stack_trace(stxlib::View<stxlib::uptr>(site.frames, site.frame_count));
    }
    reporting.store(false, std::memory_order_release);
}

#else

namespace detail {

void note_allocation(const void* const block, const std::size_t size) noexcept {
    static_cast<void>(block);
    static_cast<void>(size);
}

void note_release(const void* const block) noexcept { static_cast<void>(block); }

} // namespace detail

void initialization_finished() noexcept { start_up_over.store(true, std::memory_order_release); }

AllocationMeasurement allocation_measurement() noexcept {
    const AllocationMeasurement nothing{};
    return nothing;
}

void write_allocation_report() noexcept {}

#endif

} // namespace gui_forms

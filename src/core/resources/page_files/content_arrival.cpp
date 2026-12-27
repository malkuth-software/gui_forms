#include "content_arrival.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "gui_forms/detail/process_static.hpp"

#include "gui_forms/resources/application_resources/application_resources.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stxlib/threads.hpp>
#include <vector>

namespace gui_forms::detail {
namespace {

struct Registered final {
    ApplicationResources* resources{};
    stxlib::ThreadIdentity thread{};
};

struct Registry final {
    stxlib::Mutex mutex;
    std::vector<Registered> entries;
};

Registry& registry() {
    // Never destroyed: an arrival or a lookup may come during exit.
    static gui_forms::detail::ProcessStatic<Registry> kept{};
    return kept.get();
}

std::atomic<std::uint64_t>& arrival_generation() noexcept {
    static std::atomic<std::uint64_t> generation{0U};
    return generation;
}

std::atomic<ArrivalWake>& arrival_wake() noexcept {
    static std::atomic<ArrivalWake> wake{nullptr};
    return wake;
}

} // namespace

void register_content_arrival(ApplicationResources& resources) {
    Registry& kept = registry();
    const gui_forms::detail::ProcessLock lock(kept.mutex);
    kept.entries.push_back(Registered{&resources, stxlib::current_thread()});
}

void unregister_content_arrival(ApplicationResources& resources) noexcept {
    Registry& kept = registry();
    const gui_forms::detail::ProcessLock lock(kept.mutex);
    for (std::size_t index = 0U; index < kept.entries.size(); ++index) {
        if (kept.entries[index].resources != &resources) {
            continue;
        }
        kept.entries.erase(kept.entries.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
}

void announce_content_arrival() {
    // Only this thread's resources are touched, and a resources object is
    // destroyed on its own thread, so none of them can go while this runs;
    // the lock keeps the list itself steady.
    arrival_generation().fetch_add(1U, std::memory_order_acq_rel);
    Registry& kept = registry();
    const stxlib::ThreadIdentity here = stxlib::current_thread();
    const gui_forms::detail::ProcessLock lock(kept.mutex);
    for (const Registered& entry : kept.entries) {
        if (entry.thread != here) {
            continue;
        }
        (*entry.resources).relayout_for_arrived_content();
    }
}

std::uint64_t content_arrival_generation() noexcept {
    const std::uint64_t generation = arrival_generation().load(std::memory_order_acquire);
    return generation;
}

void set_content_arrival_wake(ArrivalWake wake) noexcept {
    arrival_wake().store(wake, std::memory_order_release);
}

void wake_for_arrived_content() noexcept {
    const ArrivalWake wake = arrival_wake().load(std::memory_order_acquire);
    if (wake != nullptr) {
        wake();
    }
}

} // namespace gui_forms::detail

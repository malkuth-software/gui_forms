#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/text_mask.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms::detail {

enum class MaskResource : std::size_t {
    utf8, metadata, coverage, shaping, workspace, fonts,
    masks, keys, cache, slots, banks, count
};

struct MaskUsage final {
    std::size_t live{0};
    std::size_t reserved{0};
    std::size_t peak{0};
    std::size_t limit{0};
};

struct MaskBudgetFailure final : std::exception {
    explicit MaskBudgetFailure(const MaskResource resource) noexcept : resource(resource) {}
    MaskResource resource{};
};

struct MaskLimitFailure final : std::exception {
    explicit MaskLimitFailure(const TextMaskLimit limit) noexcept : limit(limit) {}
    TextMaskLimit limit{TextMaskLimit::none};
};

struct MaskLedger final {
    stxlib::Mutex mutex{};
    std::array<MaskUsage, static_cast<std::size_t>(MaskResource::count)> usage{};
    MaskLedger();
    void reserve(const MaskResource resource, const std::size_t amount);
    void commit(const MaskResource resource, const std::size_t amount) noexcept;
    void abandon(const MaskResource resource, const std::size_t amount) noexcept;
    void release(const MaskResource resource, const std::size_t amount) noexcept;
    [[nodiscard]] TextMaskBudgetSnapshot snapshot();
};

// One private allocator boundary measures the STL's actual allocation request,
// including allocate_shared's rebound control-block type. No allocator header
// or vendor allocation is reported as first-party requested storage.
// The blocks are the library seam's, in process scope: the session's worker, a
// thread of its own, reads the ledger, the session, its keys, cache and font
// banks, so none of them may go with the arena of a ManagedThread run that
// opened the service (docs/user/managed-threads.md, "Process scope").
template<class T> class MaskAllocator {
public:
    using value_type = T;
    std::shared_ptr<MaskLedger> ledger{};
    MaskResource resource{MaskResource::metadata};
    MaskAllocator() = default;
    explicit MaskAllocator(std::shared_ptr<MaskLedger> owner,
        const MaskResource kind = MaskResource::metadata) noexcept
        : ledger(std::move(owner)), resource(kind) {}
    // Explicit: a rebound allocator is made from this one only by a direct
    // construction. The standard library's node containers and
    // std::allocate_shared make theirs so ([allocator.requirements.general],
    // X u(b)), for the node or the control block they allocate.
    // It charges the same ledger and resource.
    template<class U> explicit MaskAllocator(const MaskAllocator<U>& other) noexcept
        : ledger(other.ledger), resource(other.resource) {}
    [[nodiscard]] T* allocate(const std::size_t count) {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_alloc{};
        }
        const std::size_t bytes = count * sizeof(T);
        (*ledger).reserve(resource, bytes);
        void* const block = library_allocate(bytes, library_alignment(alignof(T)), MemoryScope::process);
        if (block == nullptr) {
            (*ledger).abandon(resource, bytes);
            throw std::bad_alloc{};
        }
        (*ledger).commit(resource, bytes);
        T* const storage = static_cast<T*>(block);
        return storage;
    }
    void deallocate(T* const storage, const std::size_t count) noexcept {
        library_release(static_cast<void*>(storage));
        (*ledger).release(resource, count * sizeof(T));
    }
    template<class U> [[nodiscard]] bool operator==(const MaskAllocator<U>& other) const noexcept {
        const bool equal = ledger == other.ledger && resource == other.resource;
        return equal;
    }
};

// Bootstrap has no ledger yet. Its allocator checks the fixed metadata bound
// before allocating and reports the exact control-block request to the factory.
// The borrowed counter is used only by allocate, never by later deallocation.
// The ledger's block is process scope, as every block it counts.
template<class T> class MaskBootstrapAllocator {
public:
    using value_type = T;
    std::size_t* bytes{};
    explicit MaskBootstrapAllocator(std::size_t& output) noexcept : bytes(&output) {}
    // Explicit: a rebound allocator is made from this one only by a direct
    // construction. The standard library's node containers and
    // std::allocate_shared make theirs so ([allocator.requirements.general],
    // X u(b)), for the node or the control block they allocate.
    // It reports to the same counter.
    template<class U> explicit MaskBootstrapAllocator(const MaskBootstrapAllocator<U>& other) noexcept
        : bytes(other.bytes) {}
    [[nodiscard]] T* allocate(const std::size_t count) {
        if (count > (8U * 1024U * 1024U) / sizeof(T)) {
            throw std::bad_alloc{};
        }
        const std::size_t requested = count * sizeof(T);
        void* const block = library_allocate_or_throw(requested, alignof(T), MemoryScope::process);
        *bytes = requested;
        T* const storage = static_cast<T*>(block);
        return storage;
    }
    void deallocate(T* const storage, const std::size_t) noexcept {
        library_release(static_cast<void*>(storage));
    }
    template<class U> [[nodiscard]] bool operator==(const MaskBootstrapAllocator<U>& other) const noexcept {
        const bool equal = bytes == other.bytes;
        return equal;
    }
};

class MaskCharge final {
public:
    MaskCharge() = default;
    ~MaskCharge() { reset(); }
    MaskCharge(const MaskCharge&) = delete;
    MaskCharge& operator=(const MaskCharge&) = delete;
    MaskCharge(MaskCharge&& other) noexcept;
    MaskCharge& operator=(MaskCharge&& other) noexcept;
    void reserve(std::shared_ptr<MaskLedger> ledger, const MaskResource resource, const std::size_t amount);
    void commit() noexcept;
    void acquire(std::shared_ptr<MaskLedger> ledger, const MaskResource resource, const std::size_t amount);
    void reset() noexcept;
private:
    std::shared_ptr<MaskLedger> ledger_{};
    MaskResource resource_{MaskResource::metadata};
    std::size_t amount_{0};
    bool committed_{false};
};

[[nodiscard]] std::shared_ptr<MaskLedger> make_mask_ledger();
[[nodiscard]] TextMaskResult mask_budget_result(const MaskResource resource) noexcept;

} // namespace gui_forms::detail

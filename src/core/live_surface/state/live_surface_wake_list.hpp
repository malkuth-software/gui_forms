#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

// A live surface's wake list as an atomic snapshot pointer (owner,
// 2026-12-05: no copy under the mutex on every publication). Writers
// (connect, disconnect; serialized by the surface's mutex) publish a new
// immutable list; readers (a publication, a reconfigure, a presentation
// report, a presenter's take) take the current one without a lock and call
// its wakes. STXlib has no epoch or hazard-pointer reclamation, so the list
// reclaims its own with two reader counts and an epoch that picks between
// them:
//   read:   r = epoch; readers[r & 1] += 1; epoch read again: if it moved,
//           readers[r & 1] -= 1 and start again; else the list pointer is
//           loaded and read, and then readers[r & 1] -= 1 (release).
//   write:  the new list exchanged in; the old one retired; epoch += 1;
//           then both counts are read, and each retired list notes the
//           counts it has seen at 0. A list that has seen both at 0 since
//           it was retired is freed.
// Every access to the epoch, the counts and the pointer except the leaving
// decrement is seq_cst. A reader holding a list registered before its load
// of the pointer, which came before the exchange that retired the list
// (else it would have loaded the new one); its count stays above 0 until
// it is done, so a 0 read after that exchange, of the reader's count, comes
// after it left. Seeing both counts at 0 covers a reader of either parity
// (a reader can hold a list retired at the next epoch: it loaded the list
// between the exchange that installed it and that write's flip). The epoch
// flip moves new readers to the other count, so the one an old reader holds
// drains. Nothing waits: a reader in its window delays only the freeing,
// which a later write (or the list's end) retries. The proof is
// proofs/genmc/gui_forms_wake_list.c.

namespace gui_forms::detail {

struct LiveSurfaceWake final {
    std::uint64_t sequence{};
    std::atomic<bool> connected{true};
    std::function<void()> callback;
};

// ic: gui_forms::detail::LiveSurfaceWakeList: generated from src/core/live_surface/state/live_surface_wake_list.ic.toml
// ic: by tools/ic_declarations.py; edit the declaration, not these lines. Thread: any, unless a call says otherwise.
class LiveSurfaceWakeList final {
public:
    using Wakes = std::vector<std::shared_ptr<LiveSurfaceWake>>;

    LiveSurfaceWakeList() = default;
    LiveSurfaceWakeList(const LiveSurfaceWakeList&) = delete;
    LiveSurfaceWakeList& operator=(const LiveSurfaceWakeList&) = delete;
    ~LiveSurfaceWakeList() {
        // No reader is left: the list's owner (the surface's state) is going.
        std::unique_ptr<Node> current(current_.exchange(nullptr, std::memory_order_acquire));
        Node* retired = retired_;
        retired_ = nullptr;
        while (retired != nullptr) {
            std::unique_ptr<Node> freed(retired);
            retired = (*freed).next_retired;
        }
    }

    // Calls `visit(wake)` for every wake of the current list, without a
    // lock. Any thread; reentrant (a wake may publish again, or connect).
    template <typename Visit>
    void for_each(Visit&& visit) const {
        const ReadWindow window(*this);
        const Node* const node = window.node();
        if (node == nullptr) return;
        for (const std::shared_ptr<LiveSurfaceWake>& wake : (*node).wakes) visit(wake);
    }

    // Writers, under the surface's mutex: the list with `wake` added, or
    // with every wake whose sequence is `sequence` (and every null one)
    // removed. Allocation failure propagates as std::bad_alloc and changes
    // nothing.
    // ic: Transfers a reference to the wake from caller to list.
    void add(const std::shared_ptr<LiveSurfaceWake>& wake) {
        std::unique_ptr<Node> made = std::make_unique<Node>();
        const Node* const old = current_.load(std::memory_order_relaxed);
        if (old != nullptr) (*made).wakes.reserve((*old).wakes.size() + 1U);
        if (old != nullptr) (*made).wakes = (*old).wakes;
        (*made).wakes.push_back(wake);
        replace(std::move(made));
    }
    void remove(const std::uint64_t sequence) {
        const Node* const old = current_.load(std::memory_order_relaxed);
        if (old == nullptr) return;
        std::unique_ptr<Node> made = std::make_unique<Node>();
        for (const std::shared_ptr<LiveSurfaceWake>& wake : (*old).wakes) {
            if (!wake || (*wake).sequence == sequence) continue;
            (*made).wakes.push_back(wake);
        }
        replace(std::move(made));
    }

private:
    struct Node final {
        Wakes wakes{};
        // The counts (bit 0 for parity 0, bit 1 for parity 1) read at 0
        // since the list was retired.
        unsigned quiet_counts{};
        Node* next_retired{};
    };

    // One reader's registration (the read above), ended when it leaves.
    class ReadWindow final {
    public:
        explicit ReadWindow(const LiveSurfaceWakeList& list) noexcept : list_(&list) {
            for (;;) {
                const std::uint64_t epoch = (*list_).epoch_.load(std::memory_order_seq_cst);
                parity_ = static_cast<std::size_t>(epoch & 1U);
                (*list_).readers_[parity_].fetch_add(1U, std::memory_order_seq_cst);
                if ((*list_).epoch_.load(std::memory_order_seq_cst) == epoch) break;
                (*list_).readers_[parity_].fetch_sub(1U, std::memory_order_release);
            }
            node_ = (*list_).current_.load(std::memory_order_seq_cst);
        }
        ReadWindow(const ReadWindow&) = delete;
        ReadWindow& operator=(const ReadWindow&) = delete;
        ~ReadWindow() { (*list_).readers_[parity_].fetch_sub(1U, std::memory_order_release); }
        [[nodiscard]] const Node* node() const noexcept { return node_; }

    private:
        const LiveSurfaceWakeList* list_;
        std::size_t parity_{};
        const Node* node_{};
    };

    // Publishes `made`, retires the old list, flips the epoch and frees
    // what no reader can hold. Nothing here waits or throws.
    void replace(std::unique_ptr<Node> made) noexcept {
        Node* const old = current_.exchange(made.release(), std::memory_order_seq_cst);
        if (old != nullptr) {
            (*old).next_retired = retired_;
            retired_ = old;
        }
        const std::uint64_t epoch = epoch_.load(std::memory_order_relaxed);
        epoch_.store(epoch + 1U, std::memory_order_seq_cst);
        free_quiet();
    }

    // Notes the counts at 0 now on every retired list, and frees each that
    // has seen both at 0 since it was retired.
    void free_quiet() noexcept {
        unsigned quiet = 0U;
        if (readers_[0].load(std::memory_order_seq_cst) == 0U) quiet |= 1U;
        if (readers_[1].load(std::memory_order_seq_cst) == 0U) quiet |= 2U;
        Node** link = &retired_;
        while (*link != nullptr) {
            Node* const node = *link;
            (*node).quiet_counts |= quiet;
            if ((*node).quiet_counts != 3U) {
                link = &(*node).next_retired;
                continue;
            }
            *link = (*node).next_retired;
            std::unique_ptr<Node> freed(node);
        }
    }

    std::atomic<Node*> current_{nullptr};
    std::atomic<std::uint64_t> epoch_{0U};
    mutable std::array<std::atomic<std::uint64_t>, 2> readers_{};
    // Writers' only (under the surface's mutex).
    Node* retired_{};
};

} // namespace gui_forms::detail

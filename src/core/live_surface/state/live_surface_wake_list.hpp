#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <utility>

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
    LiveSurfaceWakeList() = default;
    LiveSurfaceWakeList(const LiveSurfaceWakeList&) = delete;
    LiveSurfaceWakeList& operator=(const LiveSurfaceWakeList&) = delete;
    // Readers hold the list's address (ReadWindow): it never moves.
    LiveSurfaceWakeList(LiveSurfaceWakeList&&) = delete;
    LiveSurfaceWakeList& operator=(LiveSurfaceWakeList&&) = delete;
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
        if (node == nullptr) {
            return;
        }
        for (std::size_t index = 0; index < (*node).count; ++index) {
            visit((*node).wakes[index]);
        }
    }

    // Writers, under the surface's mutex. add: the list with `wake` added
    // and every disconnected wake left out; allocation failure throws
    // std::bad_alloc (connect's edge) and changes nothing. remove: the list
    // without the wake whose sequence is `sequence`, or any disconnected
    // one; it throws nothing (disconnect is noexcept), and when the new list
    // cannot be allocated it keeps the current one, whose wake the caller
    // has already marked disconnected (readers skip it), until the next add
    // or remove leaves it out.
    // ic: Transfers a reference to the wake from caller to list.
    void add(const std::shared_ptr<LiveSurfaceWake>& wake) {
        const Node* const old = current_.load(std::memory_order_relaxed);
        const std::size_t kept = old != nullptr ? kept_count(*old, 0U) : 0U;
        std::unique_ptr<Node> made = make_node(kept + 1U);
        if (!made) {
            throw std::bad_alloc();
        }
        if (old != nullptr) {
            copy_kept(*old, 0U, *made);
        }
        (*made).wakes[(*made).count] = wake;
        (*made).count = (*made).count + 1U;
        replace(std::move(made));
    }
    void remove(const std::uint64_t sequence) noexcept {
        const Node* const old = current_.load(std::memory_order_relaxed);
        if (old == nullptr) {
            return;
        }
        std::unique_ptr<Node> made = make_node(kept_count(*old, sequence));
        if (!made) {
            return;
        }
        copy_kept(*old, sequence, *made);
        replace(std::move(made));
    }

private:
    struct Node final : LibraryAllocated {
        // count wakes in an array of room for at least that many.
        std::unique_ptr<std::shared_ptr<LiveSurfaceWake>[]> wakes{};
        std::size_t count{};
        // The counts (bit 0 for parity 0, bit 1 for parity 1) read at 0
        // since the list was retired.
        std::uint32_t quiet_counts{};
        Node* next_retired{};
    };

    // A wake the next list keeps: present, connected, and not `sequence`
    // (0, no wake's sequence, keeps every connected one).
    [[nodiscard]] static bool kept(const std::shared_ptr<LiveSurfaceWake>& wake,
                                   const std::uint64_t sequence) noexcept {
        return wake && (*wake).sequence != sequence && (*wake).connected.load(std::memory_order_acquire);
    }
    [[nodiscard]] static std::size_t kept_count(const Node& node, const std::uint64_t sequence) noexcept {
        std::size_t result = 0U;
        for (std::size_t index = 0; index < node.count; ++index) {
            if (kept(node.wakes[index], sequence)) {
                result = result + 1U;
            }
        }
        return result;
    }
    // Appends the kept wakes of `from` to `to`, which has room for them.
    static void copy_kept(const Node& from, const std::uint64_t sequence, Node& to) noexcept {
        for (std::size_t index = 0; index < from.count; ++index) {
            if (!kept(from.wakes[index], sequence)) {
                continue;
            }
            to.wakes[to.count] = from.wakes[index];
            to.count = to.count + 1U;
        }
    }
    // An empty list with room for `room` wakes (at least one), or null when
    // memory refuses; allocates without throwing.
    [[nodiscard]] static std::unique_ptr<Node> make_node(const std::size_t room) noexcept {
        std::unique_ptr<Node> made(new (std::nothrow) Node());
        if (!made) {
            return made;
        }
        (*made).wakes.reset(new (std::nothrow) std::shared_ptr<LiveSurfaceWake>[room == 0U ? 1U : room]);
        if (!(*made).wakes) {
            made.reset();
        }
        return made;
    }

    // One reader's registration (the read above), ended when it leaves.
    class ReadWindow final {
    public:
        explicit ReadWindow(const LiveSurfaceWakeList& list) noexcept : list_(&list) {
            for (;;) {
                const std::uint64_t epoch = (*list_).epoch_.load(std::memory_order_seq_cst);
                parity_ = static_cast<std::size_t>(epoch & 1U);
                (*list_).readers_[parity_].fetch_add(1U, std::memory_order_seq_cst);
                if ((*list_).epoch_.load(std::memory_order_seq_cst) == epoch) {
                    break;
                }
                (*list_).readers_[parity_].fetch_sub(1U, std::memory_order_release);
            }
            node_ = (*list_).current_.load(std::memory_order_seq_cst);
        }
        ReadWindow(const ReadWindow&) = delete;
        ReadWindow& operator=(const ReadWindow&) = delete;
        // One registration, left once: a moved-from window would leave twice.
        ReadWindow(ReadWindow&&) = delete;
        ReadWindow& operator=(ReadWindow&&) = delete;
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
        std::uint32_t quiet = 0U;
        if (readers_[0].load(std::memory_order_seq_cst) == 0U) {
            quiet |= 1U;
        }
        if (readers_[1].load(std::memory_order_seq_cst) == 0U) {
            quiet |= 2U;
        }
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

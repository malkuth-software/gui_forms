#pragma once

#include <stxlib/vector.hpp>
#include <cstddef>
#include <limits>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace stx {

// Single owner or externally serialized. [head_, count) is the FIFO.
// The vector's prefix stays constructed until compaction, hence only
// trivial records that own no resources. No pointer is handed out except
// to a synchronous sink. The sink must neither retain it nor destroy the
// owner. A nested operation cannot move or retire the granted range.
template <typename T>
class StreamWindow final {
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_copy_constructible_v<T>);
    stxlib::Vector<T> storage_{};
    std::size_t head_{};
    bool granted_{};

    void compact() noexcept {
        storage_.erase_range(0, head_);
        head_ = 0;
    }

    // A small retired prefix alone cannot pay for moving a long suffix.
    // In that case grow once to create slack. Otherwise at least a quarter
    // of the allocation has retired and pays for the single compaction.
    // Growth stages only the live suffix. Refusal leaves the FIFO intact.
    [[nodiscard]] bool make_room(std::size_t extra) noexcept {
        const std::size_t capacity = storage_.capacity();
        const std::size_t live = size();
        constexpr std::size_t limit = std::numeric_limits<std::ptrdiff_t>::max() / sizeof(T);
        if (extra > limit - live) {
            return false;
        }
        if (extra <= capacity - storage_.count()) {
            return true;
        }
        const std::size_t wanted = live + extra;
        if (wanted <= capacity && (head_ >= capacity / 4U || capacity >= limit)) {
            compact();
            return true;
        }
        if (head_ == 0U) {
            return storage_.reserve(wanted).succeeded();
        }
        const std::size_t request = wanted > capacity ? wanted : capacity + 1U;
        stxlib::Vector<T> next{};
        if (next.reserve(request).failed()) {
            // Optional slack must never turn a fitting write into a refusal.
            if (wanted > capacity) {
                return false;
            }
            compact();
            return true;
        }
        const stxlib::View<T> remaining(storage_.begin() + head_, live);
        if (next.append_copies(remaining).failed()) {
            return false;
        }
        storage_ = std::move(next);
        head_ = 0;
        return true;
    }

public:
    StreamWindow() = default;
    StreamWindow(const StreamWindow&) = delete;
    StreamWindow& operator=(const StreamWindow&) = delete;
    StreamWindow(StreamWindow&&) = delete;
    StreamWindow& operator=(StreamWindow&&) = delete;
    ~StreamWindow() = default;
    [[nodiscard]] std::size_t size() const noexcept { return storage_.count() - head_; }
    [[nodiscard]] bool empty() const noexcept { return storage_.empty(); }

    // Input belongs to the caller. A successful make_room guarantees
    // append_copies can publish the whole batch without another allocation.
    [[nodiscard]] bool append(std::span<const T> input) noexcept {
        if (granted_) {
            return false;
        }
        if (input.empty()) {
            return true;
        }
        if (!make_room(input.size())) {
            return false;
        }
        const stxlib::View<T> run(input.data(), input.size());
        return storage_.append_copies(run).succeeded();
    }

    // A negative or impossible acknowledgement consumes nothing. Zero
    // means backpressure. A complete drain restores both ends to zero.
    template <typename Sink>
    [[nodiscard]] bool drain(Sink& sink) noexcept {
        static_assert(noexcept(sink.send_some(std::span<const T>{})));
        if (granted_) {
            return false;
        }
        if (empty()) {
            return true;
        }
        const std::size_t available = size();
        const std::span<const T> run(storage_.begin() + head_, available);
        granted_ = true;
        const std::ptrdiff_t taken = sink.send_some(run);
        granted_ = false;
        if (taken < 0 || static_cast<std::size_t>(taken) > available) {
            return false;
        }
        head_ += static_cast<std::size_t>(taken);
        if (head_ == storage_.count()) {
            storage_.clear();
            head_ = 0;
        }
        return true;
    }
    [[nodiscard]] bool clear() noexcept {
        if (granted_) {
            return false;
        }
        storage_.clear();
        head_ = 0;
        return true;
    }
};

} // namespace stx

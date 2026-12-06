#pragma once

// PublishedValue<Value> and PublishedReader<Value>: one immutable value that
// its writers replace whole and that any thread reads (the window-threads
// study, ~/Developer/work/window-threads/STUDY.md section 2: "an immutable
// snapshot replaced on each change, swapped atomically").
//
// The value is a std::shared_ptr<const Value>. A reader that takes it holds
// it for as long as it needs (a frame, a key event) and reads it with no
// lock; a writer that replaces it never touches what readers hold. The
// value replaced is released by its last holder, outside any lock here.
//
// The protocol (proofs/genmc/gui_forms_published_value.c; obligation
// gui_forms.detail.publishedvalue.publication_weak_memory, declared in
// published_value.ic.toml beside this header's implementation notes):
//   publish: under the cell's mutex, the new value and the next generation
//            are stored, then the generation is stored to the atomic hint
//            (release), still under the mutex; the replaced value is
//            released after the mutex.
//   take:    under the mutex, a copy of the value (a shared_ptr increment)
//            and the generation stored with it.
//   refresh (PublishedReader): the hint is loaded (acquire); when it equals
//            the generation of the value the reader holds, the reader keeps
//            it and takes no lock; otherwise it takes. The reader records
//            the generation the take returned, never the hint it loaded, so
//            a hint seen ahead of its value cannot leave a reader holding an
//            older value under a newer generation.
// So the mutex is a leaf held for a pointer copy, never across a frame, and
// a reader whose value is current pays one acquire load. A reader may hold
// a value one publication old for one more refresh; it never keeps one for
// ever.
//
// Thread: PublishedValue: any, every member. PublishedReader: one thread
// (its owner's); it reads a PublishedValue that outlives it.

#include <stxlib/thread_safety.hpp>
#include <stxlib/threads.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace gui_forms::detail {

// A value taken from a PublishedValue and the generation it was published
// with (0: the value the cell was made with).
template <typename Value>
struct PublishedTake final {
    std::shared_ptr<const Value> value{};
    std::uint64_t generation{};
};

// ic: gui_forms::detail::PublishedValue: generated from include/gui_forms/detail/published_value.ic.toml by
// ic: tools/ic_declarations.py; edit the declaration, not these lines. Thread: any, unless a call says otherwise.
template <typename Value>
class PublishedValue final {
public:
    explicit PublishedValue(std::shared_ptr<const Value> initial) noexcept : value_(std::move(initial)) {}
    PublishedValue(const PublishedValue&) = delete;
    PublishedValue& operator=(const PublishedValue&) = delete;
    PublishedValue(PublishedValue&&) = delete;
    PublishedValue& operator=(PublishedValue&&) = delete;
    ~PublishedValue() = default;

    // Replaces the value. Writers on several threads are ordered by the
    // mutex; one that must read, change and replace (a rebinding) orders
    // its read with its own lock around take and publish. The value
    // replaced is released here, after the mutex, unless a reader holds it.
    // ic: Transfers the value from caller to cell.
    void publish(std::shared_ptr<const Value> value) STXLIB_EXCLUDES(mutex_) {
        std::shared_ptr<const Value> replaced{};
        {
            const stxlib::ScopedLock lock(mutex_);
            replaced = std::move(value_);
            value_ = std::move(value);
            stored_generation_ = stored_generation_ + 1U;
            generation_.store(stored_generation_, std::memory_order_release);
        }
    }

    // The value now and its generation.
    // ic: Returns PublishedTake<Value>.
    [[nodiscard]] PublishedTake<Value> take() const STXLIB_EXCLUDES(mutex_) {
        const stxlib::ScopedLock lock(mutex_);
        PublishedTake<Value> taken{value_, stored_generation_};
        return taken;
    }

    // The generation last published: a hint for a reader deciding whether to
    // take, read with no lock. A 64-bit count of publications does not wrap.
    // ic: Returns std::uint64_t.
    [[nodiscard]] std::uint64_t generation() const noexcept {
        const std::uint64_t seen = generation_.load(std::memory_order_acquire);
        return seen;
    }

private:
    // Leaf: held only to copy or swap the pointer and its generation.
    mutable stxlib::Mutex mutex_{};
    std::shared_ptr<const Value> value_ STXLIB_GUARDED_BY(mutex_);
    std::uint64_t stored_generation_ STXLIB_GUARDED_BY(mutex_){};
    std::atomic<std::uint64_t> generation_{0U};
};

// One thread's copy of a PublishedValue's value: refresh() takes the value
// again only when a publication happened since the copy, so a reader that
// refreshes once per frame and finds nothing new takes no lock.
template <typename Value>
class PublishedReader final {
public:
    PublishedReader() = default;
    PublishedReader(const PublishedReader&) = delete;
    PublishedReader& operator=(const PublishedReader&) = delete;
    ~PublishedReader() = default;

    // Brings the copy up to date with `source`; true when it took a new
    // value. The value it held before is released, unless kept elsewhere.
    bool refresh(const PublishedValue<Value>& source) {
        if (held_.value != nullptr && source.generation() == held_.generation) return false;
        held_ = source.take();
        return true;
    }
    // The value as of the last refresh; null before the first.
    [[nodiscard]] const std::shared_ptr<const Value>& value() const noexcept { return held_.value; }
    [[nodiscard]] std::uint64_t generation() const noexcept { return held_.generation; }

private:
    PublishedTake<Value> held_{};
};

} // namespace gui_forms::detail

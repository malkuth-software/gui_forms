// A single-threaded experiment. A presenting slot stands for a reader
// that keeps one snapshot until explicit retirement. No cross-thread
// handoff, escaping write view or change to the production vector ABI.
#include "core/live_surface/slots/live_surface_slots.hpp"
#include "core/collections/array.hpp"
#include <stxlib/vector.hpp>
#include <stxlib/detail/vocabulary_allocation.hpp>
#include <stxlib/memory.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using Word = std::uint32_t;
using Values = std::span<const Word>;
using Owner = stxlib::Vector<Word>;
using Clock = std::chrono::steady_clock;
using gui_forms::detail::LiveSurfaceSlot;
using gui_forms::detail::LiveSlotState;
using gui_forms::detail::LiveSlotStep;
void require(bool valid) {
    if (!valid) {
        std::abort();
    }
}
bool same(Values left, Values right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end());
}
struct Range final {
    std::size_t offset{};
    std::size_t count{};
};
struct Slot final {
    LiveSurfaceSlot gate{};
    Owner words{};
};

// Fixed-extent edits and prefix-preserving extension only. An insert,
// erase or reorder must declare the entire shifted suffix dirty. Refuse
// gaps and overflow before obtaining any grant.
template <std::size_t Slots, bool Repair>
class Publication final {
    stx::Array<Slot, Slots> slots_{};
    stx::Array<Range, 4> history_{};
    Slot* front_{};
    std::uint64_t generation_{};
    std::size_t repaired_{};
    std::size_t relocated_{};

    [[nodiscard]] Slot* acquire() {
        Slot* best = nullptr;
        for (Slot& slot : slots_) {
            if (slot.gate.state() == LiveSlotState::free &&
                (!best || slot.gate.generation() > (*best).gate.generation())) {
                best = &slot;
            }
        }
        if (best) {
            require((*best).gate.reserve() == LiveSlotStep::moved);
        }
        return best;
    }
    // Copy the current contents of changed intervals, never replay old
    // values. Intersect with the old prefix before handling growth.
    void repair(Slot& target, Range range, std::size_t limit) {
        if (range.offset < limit) {
            const std::size_t count = std::min(range.count, limit - range.offset);
            std::memcpy(target.words.begin() + range.offset, (*front_).words.begin() + range.offset,
                        count * sizeof(Word));
            repaired_ += count;
        }
    }
public:
    Publication() = default;
    Publication(const Publication&) = delete;
    Publication& operator=(const Publication&) = delete;
    void reserve(std::size_t n) {
        for (Slot& slot : slots_) {
            require(slot.words.empty() && slot.words.reserve(n).succeeded());
        }
    }
    [[nodiscard]] std::size_t capacity() const {
        std::size_t total = 0;
        for (const Slot& slot : slots_) {
            total += slot.words.capacity();
        }
        return total;
    }
    [[nodiscard]] std::size_t repaired() const { return repaired_; }
    [[nodiscard]] std::size_t relocated() const { return relocated_; }
    [[nodiscard]] std::uint64_t generation() const { return generation_; }
    [[nodiscard]] Values read(std::uint64_t id) const& {
        for (const Slot& slot : slots_) {
            if (slot.gate.state() == LiveSlotState::presenting && slot.gate.generation() == id) {
                return Values(slot.words.begin(), slot.words.count());
            }
        }
        return {};
    }
    [[nodiscard]] bool release(std::uint64_t id) {
        if (id == generation_) {
            return false;
        }
        for (Slot& slot : slots_) {
            if (slot.gate.retire(id) == LiveSlotStep::moved) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool publish(std::size_t offset, Values change, bool cancel = false) {
        const std::size_t old = front_ ? (*front_).words.count() : 0;
        if (generation_ == UINT64_MAX || offset > old || change.empty() ||
            change.size() > SIZE_MAX / sizeof(Word) - offset) {
            return false;
        }
        Slot* const next = acquire();
        if (!next) {
            return false;
        }
        Slot& target = *next;
        const std::size_t end = offset + change.size();
        const std::size_t extent = std::max(old, end);
        const std::size_t held = target.words.count();
        const std::uint64_t version = target.gate.generation();
        const bool fresh = offset == 0 && end >= old;
        const bool rebuild = fresh || !Repair || !version || generation_ - version > history_.size();
        // For a replacement, discard the obsolete prefix before growing.
        // A failed reserve may lose this spare, never the visible front.
        if (rebuild) {
            target.words.clear();
        }
        const std::size_t before = target.words.capacity();
        if (target.words.reserve(extent).failed()) {
            require(target.gate.abandon() == LiveSlotStep::moved);
            return false;
        }
        if (before != target.words.capacity()) {
            relocated_ += target.words.count();
        }
        if (!fresh) {
            if (!rebuild) {
                for (std::uint64_t id = version; id < generation_; ++id) {
                    repair(target, *(history_.data() + (id % history_.size())), held);
                }
            }
            // On pure append the entire missing prefix is a single run.
            const std::size_t start = target.words.count();
            if (start < old) {
                require(target.words.append_copies(stxlib::View<Word>((*front_).words.begin() + start,
                                                                     old - start)).succeeded());
                repaired_ += old - start;
            }
        }
        const std::size_t overlap = std::min(change.size(), target.words.count() - offset);
        if (overlap) {
            std::memcpy(target.words.begin() + offset, change.data(), overlap * sizeof(Word));
        }
        if (overlap < change.size()) {
            require(target.words.append_copies(stxlib::View<Word>(change.data() + overlap,
                                                                 change.size() - overlap)).succeeded());
        }
        if (cancel) {
            require(target.gate.abandon() == LiveSlotStep::moved);
            return false;
        }
        *(history_.data() + (generation_ % history_.size())) = Range{offset, change.size()};
        ++generation_;
        require(target.gate.grant(generation_) == LiveSlotStep::moved);
        require(target.gate.take() == LiveSlotStep::moved);
        front_ = next;
        return true;
    }
};

void check() {
    using namespace stxlib::detail;
    Publication<3, true> model{};
    const Word first[]{1, 2, 3, 4};
    const Word patch[]{8, 9};
    require(model.publish(0, first));
    const Values held = model.read(1);
    require(model.publish(1, patch) && model.publish(3, patch));
    require(!model.publish(0, patch) && !model.release(3));
    require(model.release(2) && !model.release(2));
    require(!model.publish(0, patch, true) && model.generation() == 3);
    require(model.publish(2, patch));
    const Word expected[]{1, 8, 8, 9, 9};
    require(same(model.read(4), expected));
    require(!model.release(2) && !model.publish(SIZE_MAX, patch));
    for (std::size_t index = 0; index < 10; ++index) {
        require(model.release(model.generation() - 1));
        require(model.publish(0, patch));
    }
    require(same(held, first));
    require(model.release(1) && model.publish(1, patch));
    const Word final[]{8, 8, 9, 9, 9};
    require(same(model.read(model.generation()), final));
    Publication<2, true> pair{};
    require(pair.publish(0, first));
    arm_vocabulary_refusals(0);
    require(!pair.publish(4, patch) && same(pair.read(1), first));
    disarm_vocabulary_refusals();
    require(pair.publish(4, patch) && pair.release(1));
    require(pair.publish(6, patch));
    const Word grown[]{1, 2, 3, 4, 8, 9, 8, 9};
    require(same(pair.read(3), grown));
}

// Differential test. Every candidate is checked against the current
// materialized value, including partial overwrite with extension.
void differential() {
    Publication<2, true> model{};
    stx::Array<Word, 1024> reference{};
    stx::Array<Word, 32> patch{};
    std::size_t length = 0;
    for (std::size_t i = 0; i < 4000; ++i) {
        if (model.generation() >= 2) {
            require(model.release(model.generation() - 1));
        }
        const std::size_t start = i % 5 == 0 ? length : (i * 271U) % (length + 1);
        const std::size_t index = std::min(start, reference.size() - 1);
        const std::size_t count = std::min(1 + i % patch.size(), reference.size() - index);
        patch.fill(static_cast<Word>(i + 1));
        const Values values(patch.data(), count);
        if (i % 11 == 0) {
            require(!model.publish(index, values, true));
            require(same(model.read(model.generation()), Values(reference.data(), length)));
        }
        require(model.publish(index, values));
        std::copy_n(patch.data(), count, reference.data() + index);
        length = std::max(length, index + count);
        require(same(model.read(model.generation()), Values(reference.data(), length)));
    }
}

enum class Work { append, sparse, replace };
constexpr std::size_t frames = 256;
// Append-only special case. During each publication exactly one reader
// holds the old prefix. An in-capacity append touches only the suffix.
// At growth the reader pins the old owner until release. The next
// publication must wait for that release. No mutable API is exposed.
class Prefix final {
    // STXlib ends ordinary vector borrows on append and move. Keep
    // the backing owners stationary and fully sized. Only exchange
    // their roles. Extension writes to already-live, unpublished words.
    Owner first_{};
    Owner second_{};
    Owner* front_{&first_};
    Owner* spare_{&second_};
    bool reading_{};
    bool pinned_{};
    std::size_t published_{};
    std::size_t copied_{};
public:
    Prefix() = default;
    Prefix(const Prefix&) = delete;
    Prefix& operator=(const Prefix&) = delete;
    void reserve(std::size_t n) {
        require(!reading_ && !published_ && (*front_).reserve(n).succeeded());
        require((*front_).resize((*front_).capacity()).succeeded());
    }
    [[nodiscard]] Values acquire() & {
        require(!reading_);
        reading_ = true;
        return current();
    }
    void release() {
        require(reading_);
        reading_ = false;
        if (pinned_) {
            *spare_ = Owner{};
            pinned_ = false;
        }
    }
    [[nodiscard]] bool append(Values patch) {
        require(reading_);
        if (pinned_ || patch.size() > SIZE_MAX / sizeof(Word) - published_) {
            return false;
        }
        if (patch.empty()) {
            return true;
        }
        const std::size_t wanted = published_ + patch.size();
        if (wanted > (*front_).count()) {
            if ((*spare_).reserve(wanted).failed()) {
                return false;
            }
            require((*spare_).resize((*spare_).capacity()).succeeded());
            if (published_) {
                std::memcpy((*spare_).begin(), (*front_).begin(), published_ * sizeof(Word));
            }
            std::memcpy((*spare_).begin() + published_, patch.data(), patch.size_bytes());
            copied_ += published_;
            std::swap(front_, spare_);
            pinned_ = true;
        } else {
            std::memcpy((*front_).begin() + published_, patch.data(), patch.size_bytes());
        }
        published_ = wanted;
        return true;
    }
    [[nodiscard]] Values current() const& { return Values((*front_).begin(), published_); }
    [[nodiscard]] std::size_t capacity() const { return (*front_).capacity(); }
    [[nodiscard]] std::size_t copies() const { return copied_; }
};
void prefix_test() {
    const Word initial[]{1, 2, 3, 4};
    Prefix stream{};
    stream.reserve(8);
    require(stream.acquire().empty() && stream.append(initial));
    stream.release();
    const Values first = stream.acquire();
    require(stream.append(first) && same(first, initial) && stream.current().data() == first.data());
    stream.release();
    const Values second = stream.acquire();
    stxlib::detail::arm_vocabulary_refusals(0);
    require(!stream.append(second) && same(stream.current(), second));
    stxlib::detail::disarm_vocabulary_refusals();
    require(stream.append(second) && stream.current().data() != second.data());
    require(!stream.append(initial) && same(second, stream.current().first(8)));
    stream.release();
    require(stream.current().size() == 16 && stream.copies() == 8);
}
void prefixes(Values input, bool reserve) {
    stx::Array<double, 11> timings{};
    std::size_t copies = 0;
    std::size_t allocations = 0;
    std::size_t capacity = 0;
    for (double& elapsed : timings) {
        Prefix owner{};
        if (reserve) {
            owner.reserve(input.size());
        }
        const std::size_t grants = stxlib::detail::vocabulary_allocations_granted();
        const std::size_t batch = input.size() / frames;
        const Clock::time_point begin = Clock::now();
        for (std::size_t i = 0; i < frames; ++i) {
            const Values held = owner.acquire();
            require(owner.append(input.subspan(i * batch, batch)));
            const Values view = owner.current();
            asm volatile("" : : "r"(held.data()), "r"(held.size()), "r"(view.data()), "r"(view.size()) : "memory");
            owner.release();
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / frames;
        allocations = stxlib::detail::vocabulary_allocations_granted() - grants;
        capacity = owner.capacity();
        copies = owner.copies();
        require(same(owner.current(), input));
    }
    std::sort(timings.begin(), timings.end());
    std::printf("prefix,append,%zu,%d,%.2f,%zu,0,%zu,%zu,%u\n", input.size(), int(reserve),
                *(timings.data() + 5), capacity * sizeof(Word), copies * sizeof(Word), allocations,
                unsigned(stxlib::memory::backend()));
}

// Lower bound for a consumer that releases its view before every edit.
// It cannot preserve the previous publication.
void single(Work work, Values input, bool reserve, bool sized = false) {
    stx::Array<double, 11> timings{};
    std::size_t relocated = 0;
    std::size_t allocations = 0;
    std::size_t capacity = 0;
    for (double& elapsed : timings) {
        Owner owner{};
        if (reserve) {
            require(owner.reserve(input.size()).succeeded());
        }
        if (sized) {
            require(owner.resize(input.size()).succeeded());
        } else if (work != Work::append) {
            require(owner.append_copies(stxlib::View<Word>(input.data(), input.size())).succeeded());
        }
        relocated = 0;
        const std::size_t grants = stxlib::detail::vocabulary_allocations_granted();
        const Clock::time_point begin = Clock::now();
        for (std::size_t i = 0; i < frames; ++i) {
            if (sized) {
                const std::size_t batch = input.size() / frames;
                std::memcpy(owner.begin() + i * batch, input.data() + i * batch, batch * sizeof(Word));
            } else if (work == Work::append) {
                const std::size_t batch = input.size() / frames;
                const std::size_t before = owner.capacity();
                require(owner.append_copies(stxlib::View<Word>(input.data() + i * batch, batch)).succeeded());
                if (owner.capacity() != before) {
                    relocated += i * batch;
                }
            } else if (work == Work::sparse) {
                std::memcpy(owner.begin() + (i * 131U) % (input.size() - 16), input.data(), 16 * sizeof(Word));
            } else {
                std::memcpy(owner.begin(), input.data(), input.size_bytes());
            }
            const std::size_t visible = sized ? (i + 1) * (input.size() / frames) : owner.count();
            asm volatile("" : : "r"(owner.begin()), "r"(visible) : "memory");
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / frames;
        allocations = stxlib::detail::vocabulary_allocations_granted() - grants;
        capacity = owner.capacity();
    }
    std::sort(timings.begin(), timings.end());
    const char* const operation = work == Work::append ? "append" : work == Work::sparse ? "patch" : "replace";
    std::printf("%s,%s,%zu,%d,%.2f,%zu,0,%zu,%zu,%u\n", sized ? "sized" : "single", operation, input.size(), int(reserve),
                *(timings.data() + 5), capacity * sizeof(Word), relocated * sizeof(Word), allocations,
                unsigned(stxlib::memory::backend()));
}
template <std::size_t Slots, bool Repair>
void run(const char* name, Work work, Values input, bool reserve) {
    const std::size_t n = input.size();
    const std::size_t batch = n / frames;
    const std::size_t length = work == Work::replace ? n : work == Work::sparse ? 16 : batch;
    stx::Array<double, 11> timings{};
    std::size_t capacity = 0;
    std::size_t repaired = 0;
    std::size_t relocated = 0;
    std::size_t allocations = 0;
    for (double& elapsed : timings) {
        Publication<Slots, Repair> model{};
        if (reserve) {
            model.reserve(n);
        }
        if (work != Work::append) {
            require(model.publish(0, input));
        }
        const std::size_t grants = stxlib::detail::vocabulary_allocations_granted();
        const Clock::time_point begin = Clock::now();
        for (std::size_t i = 0; i < frames; ++i) {
            if (model.generation() >= Slots) {
                require(model.release(model.generation() - Slots + 1));
            }
            const std::size_t offset = work == Work::append ? i * batch :
                work == Work::sparse ? (i * 131U) % (n - length) : 0;
            const Values patch = input.subspan(work == Work::append ? offset : 0, length);
            require(model.publish(offset, patch));
            const Values view = model.read(model.generation());
            asm volatile("" : : "r"(view.data()), "r"(view.size()) : "memory");
        }
        elapsed = std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / frames;
        allocations = stxlib::detail::vocabulary_allocations_granted() - grants;
        capacity = model.capacity();
        repaired = model.repaired();
        relocated = model.relocated();
        const Values result = model.read(model.generation());
        require(result.size() == n);
        if (work != Work::sparse) {
            require(same(result, input));
        }
    }
    std::sort(timings.begin(), timings.end());
    const char* const operation = work == Work::append ? "append" : work == Work::sparse ? "patch" : "replace";
    std::printf("%s,%s,%zu,%d,%.2f,%zu,%zu,%zu,%zu,%u\n", name, operation, n, int(reserve),
                *(timings.data() + 5), capacity * sizeof(Word), repaired * sizeof(Word),
                relocated * sizeof(Word), allocations, unsigned(stxlib::memory::backend()));
}
} // namespace

int main() {
    check();
    differential();
    prefix_test();
    std::puts("policy,operation,words,reserved,ns_per_publish,retained_bytes,repair_bytes,relocated_bytes,allocations,backend");
    for (const std::size_t n : {4096U, 65536U}) {
        Owner source{};
        require(source.resize(n).succeeded());
        Word value = 0;
        for (Word& item : source) {
            item = ++value;
        }
        const Values input(source.begin(), n);
        for (const Work work : {Work::append, Work::sparse, Work::replace}) {
            single(work, input, true);
            run<2, false>("copy2", work, input, true);
            run<2, true>("age2", work, input, true);
            run<3, true>("age3", work, input, true);
        }
        single(Work::append, input, true, true);
        prefixes(input, true);
        prefixes(input, false);
        single(Work::append, input, false);
        run<2, true>("age2", Work::append, input, false);
    }
}

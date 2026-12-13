#pragma once

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <span>

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

namespace stx {

// A walk borrows a contiguous run. Copies and slices retain the lender's
// stamp in checked builds. No operation materialises transformed elements.
// An owner must outlive its walks and remain structurally unchanged.
template <typename T, typename Run = std::span<T>>
class GUI_FORMS_VIEW View final {
    Run run_;

public:
    using Iterator = typename Run::iterator;
    explicit constexpr View(Run run) : run_(std::move(run)) {}

    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return run_.empty(); }
    [[nodiscard]] constexpr Iterator begin() const noexcept { return run_.begin(); }
    [[nodiscard]] constexpr Iterator end() const noexcept { return run_.end(); }

    // The caller names the boundary at which it drops the stamp.
    [[nodiscard]] constexpr std::span<T> unchecked_span() const& noexcept {
        const std::span<T> result(run_.data(), run_.size());
        return result;
    }

    std::span<T> unchecked_span() const&& = delete;

    [[nodiscard]] constexpr T* peek() const noexcept {
        if (empty()) {
            return nullptr;
        }
        return run_.data();
    }

    // Validate before subtracting. A refusal leaves the cursor unchanged.
    // Taking zero succeeds even at the end, distinct from a refusal.
    [[nodiscard]] constexpr std::optional<View> take(std::size_t count) noexcept {
        if (count > size()) {
            return std::nullopt;
        }
        const View prefix(run_.first(count));
        run_ = run_.subspan(count);
        return prefix;
    }

    [[nodiscard]] constexpr std::optional<std::pair<View, View>> split_at(std::size_t count) const noexcept {
        if (count > size()) {
            return std::nullopt;
        }
        const std::pair<View, View> result(View(run_.first(count)), View(run_.subspan(count)));
        return result;
    }

    template <typename Predicate>
    [[nodiscard]] constexpr std::optional<View> rest_after(Predicate& matches) const {
        std::size_t consumed = 0;
        for (T& element : run_) {
            ++consumed;
            if (matches(element)) {
                const View rest(run_.subspan(consumed));
                return rest;
            }
        }
        return std::nullopt;
    }

    // Each target is called once per item, in order. It may update values
    // through a mutable walk. It must not resize or reorder the owner.
    template <typename Target>
    constexpr void enumerate(Target& visit) const {
        std::size_t position = 0;
        for (T& element : run_) {
            visit(position, element);
            ++position;
        }
    }

    template <typename Target>
    constexpr void neighbours(Target& visit) const {
        if (size() < 2) {
            return;
        }
        Iterator previous = begin();
        Iterator current = previous;
        ++current;
        const Iterator finish = end();
        for (; current != finish; ++current) {
            visit(*previous, *current);
            ++previous;
        }
    }

    // Separate the partial block so all interior calls have the same width.
    // offset <= complete <= size, and width divides complete exactly.
    template <std::size_t Width, typename Target>
    constexpr void blocks(Target& visit) const {
        static_assert(Width > 0);
        const std::size_t tail = size() % Width;
        const std::size_t complete = size() - tail;
        for (std::size_t offset = 0; offset < complete; offset += Width) {
            const View block(run_.subspan(offset, Width));
            visit(block);
        }
        if (tail != 0) {
            const View block(run_.subspan(complete));
            visit(block);
        }
    }
};

} // namespace stx

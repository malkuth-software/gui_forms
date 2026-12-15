#pragma once

// Non-throwing forms of standard library calls whose preconditions the
// caller has proved (STXC-CPP-1; STXC A5, class (a)). A noexcept function
// promises that nothing beneath it throws, including a library call that
// throws only when its precondition fails: std::string_view::substr past
// the end, a push into a vector without room, a resize that would grow, a
// visit of a valueless variant. Each helper states that precondition,
// checks it (the check the library call makes itself, nothing more), and
// fails fast at the caller's site when the proof is broken, so the defect is
// reported where it breaks instead of becoming an exception inside a
// noexcept path and std::terminate without a report.
//
// The pushes hold their library call in a typed try block: with the room
// checked first the growth path never runs, and the handler only names the
// broken proof if it somehow did. An element type whose copy or move throws
// is not admitted (static_assert), so nothing else can leave the call.
//
// Private to the library.

#include "fail_fast.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <stxlib/error.hpp>

#include <cstddef>
#include <exception>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms {

// std::string_view::substr without its exception: the bytes of `text` from
// `offset`, at most `count` of them. Precondition: offset <= text.size()
// (the caller found `offset` by scanning the same text). A broken proof
// fails fast at "text_slice".
[[nodiscard]] inline std::string_view text_slice(const std::string_view text GUI_FORMS_LIFETIMEBOUND, const std::size_t offset,
                                                 const std::size_t count = std::string_view::npos) noexcept {
    if (offset > text.size()) {
        detail::fail_fast("text_slice", "slice offset past the end of the text");
    }
    const std::size_t available = text.size() - offset;
    const std::size_t length = count < available ? count : available;
    const std::string_view slice(text.data() + offset, length);
    return slice;
}

// Appends `value` to `list` within the capacity reserved earlier.
// Precondition: list.size() < list.capacity(). A missing reservation fails
// fast at `site`, before anything changes.
template <typename Entry, typename Allocator, typename Given>
void push_within_capacity(std::vector<Entry, Allocator>& list, Given&& value, const stxlib::Operation site) noexcept {
    static_assert(std::is_nothrow_constructible_v<Entry, Given&&>,
                  "push_within_capacity: constructing the entry may throw");
    if (list.size() >= list.capacity()) {
        detail::fail_fast(site, "reserved capacity missing");
    }
    try {
        list.push_back(std::forward<Given>(value));
    } catch (const std::exception&) {
        detail::fail_fast(site, "a push within reserved capacity reallocated");
    }
}

// Inserts `value` at `position` (an index, at most list.size()) within the
// capacity reserved earlier. Precondition: list.size() < list.capacity() and
// position <= list.size(). A broken proof fails fast at `site`.
template <typename Entry, typename Allocator, typename Given>
void insert_within_capacity(std::vector<Entry, Allocator>& list, const std::size_t position, Given&& value,
                            const stxlib::Operation site) noexcept {
    static_assert(std::is_nothrow_constructible_v<Entry, Given&&> && std::is_nothrow_move_assignable_v<Entry>,
                  "insert_within_capacity: moving or constructing the entry may throw");
    if (list.size() >= list.capacity()) {
        detail::fail_fast(site, "reserved capacity missing");
    }
    if (position > list.size()) {
        detail::fail_fast(site, "insert position past the end");
    }
    try {
        const typename std::vector<Entry, Allocator>::iterator at =
            list.begin() + static_cast<typename std::vector<Entry, Allocator>::difference_type>(position);
        list.insert(at, std::forward<Given>(value));
    } catch (const std::exception&) {
        detail::fail_fast(site, "an insert within reserved capacity reallocated");
    }
}

// Shortens `list` (a vector or a string) to its first `count` entries,
// never growing it. Precondition: count <= list.size(). Each removed entry
// is destroyed from the back; the capacity is kept. A broken proof fails
// fast at `site`.
template <typename Sequence>
void shrink_to(Sequence& list, const std::size_t count, const stxlib::Operation site) noexcept {
    if (count > list.size()) {
        detail::fail_fast(site, "shrink would grow the sequence");
    }
    while (list.size() > count) {
        list.pop_back();
    }
}

// Copies `message` into `target` from a handler at a boundary (a thread's
// entry recording why its work failed). Copying allocates; when that fails
// `target` is left empty and the caller's failure outcome stands without
// its text. Never throws.
inline void keep_failure_message(std::string& target, const char* const message) noexcept {
    try {
        target = message != nullptr ? message : "";
    } catch (const std::exception&) {
        target.clear();
    }
}

// std::visit for a variant that is never valueless (nothing GUI.Forms
// stores is assigned through a throwing conversion). Precondition:
// !value.valueless_by_exception(). The visitor's calls must not throw. A
// valueless variant fails fast at `site`.
template <typename Visitor, typename... Alternatives>
std::invoke_result_t<Visitor&&, const std::variant_alternative_t<0U, std::variant<Alternatives...>>&>
visit_held(Visitor&& visitor, const std::variant<Alternatives...>& value, const stxlib::Operation site) noexcept {
    if (value.valueless_by_exception()) {
        detail::fail_fast(site, "visit of a valueless variant");
    }
    try {
        return std::visit(std::forward<Visitor>(visitor), value);
    } catch (const std::bad_variant_access&) {
        detail::fail_fast(site, "visit of a valueless variant");
    }
}

} // namespace gui_forms

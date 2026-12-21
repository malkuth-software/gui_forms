#pragma once

// GUI.Forms caller buffer: a C caller's output bytes as one view, made once
// at the entry from the pointer and capacity the caller passed (the
// canary-free design, notes integrity GUI_FORMS_CANARY_FREE.md, fix 8).
// Every copy into the caller's memory goes through append(), the one door:
// it refuses, writing nothing, when the bytes do not fit after what was
// appended before, so no entry writes a capacity test or an offset of its
// own. The view does not own the bytes; it lives inside the entry's call.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace gui_forms::abi1 {

// Where append() put a copy: its first byte (null for an empty copy) and its
// size; refused when it did not fit.
struct CallerCopy final {
    const char* data{};
    std::uint64_t size{};
    bool refused{};
};

class CallerBuffer final {
public:
    // `data` may be null only with a capacity of zero (the entry's check of
    // its arguments comes first); a null `data` with a capacity holds nothing.
    CallerBuffer(char* const data, const std::uint64_t capacity) noexcept
        : data_(data), capacity_(data == nullptr ? 0U : capacity) {}
    CallerBuffer(std::byte* const data, const std::uint64_t capacity) noexcept
        : CallerBuffer(reinterpret_cast<char*>(data), capacity) {}

    [[nodiscard]] std::uint64_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] std::uint64_t used() const noexcept { return used_; }
    // Whether `size` more bytes fit after those appended.
    [[nodiscard]] bool fits(const std::uint64_t size) const noexcept { return size <= capacity_ - used_; }

    // Copies `text` after the bytes appended so far.
    [[nodiscard]] CallerCopy append(const std::string_view text) noexcept {
        CallerCopy copy{};
        if (!fits(text.size())) {
            copy.refused = true;
            return copy;
        }
        if (text.empty()) {
            return copy;
        }
        // A null buffer has no capacity, so fits refused it above; said
        // again here so the copy below never takes a null destination.
        if (data_ == nullptr) {
            copy.refused = true;
            return copy;
        }
        char* const at = data_ + used_;
        std::memcpy(at, text.data(), text.size());
        used_ = used_ + text.size();
        copy.data = at;
        copy.size = text.size();
        return copy;
    }
    [[nodiscard]] CallerCopy append(const std::span<const std::byte> bytes) noexcept {
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return append(text);
    }

private:
    char* data_;
    std::uint64_t capacity_;
    std::uint64_t used_{0U};
};

} // namespace gui_forms::abi1

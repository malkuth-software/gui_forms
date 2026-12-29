#pragma once

#include "gui_forms/export/application_export.hpp"

#include <cstdint>
#include <memory>

namespace gui_forms {
namespace detail {
struct PreparedFontBank;
struct TextMaskAccess;
}

// A font bank of a TextMaskService, made by its create_font_bank: up to 8
// encoded faces copied into the service's storage and charged to its font
// budget. Copies share the bank; it stays while a copy, or a mask job that
// reads it, holds it. A session's lookup and submit draw with the faces of
// the bank they are given, which must be one of its own service's. A default
// one holds no bank.
class GUI_FORMS_API TextMaskFontBank final {
public:
    TextMaskFontBank() = default;
    // Whether it holds no bank.
    [[nodiscard]] bool empty() const noexcept;
    // The bank's identity, unique in the process; 0 when empty.
    [[nodiscard]] std::uint64_t identity() const noexcept;
    // The bank's generation: 1 for every bank made, 0 when empty.
    [[nodiscard]] std::uint64_t generation() const noexcept;
private:
    friend struct detail::TextMaskAccess;
    std::shared_ptr<const detail::PreparedFontBank> storage_{};
};

} // namespace gui_forms

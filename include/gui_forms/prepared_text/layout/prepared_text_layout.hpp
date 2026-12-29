#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/prepared_text/types/prepared_text_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace gui_forms {
namespace detail {
struct PreparedMaskStorage;
struct PreparedTextAccess;
}

class GUI_FORMS_API GrayTextMask final {
public:
    GrayTextMask();
    ~GrayTextMask();
    GrayTextMask(GrayTextMask&& other) noexcept;
    GrayTextMask& operator=(GrayTextMask&& other) noexcept;
    GrayTextMask(const GrayTextMask&) = delete;
    GrayTextMask& operator=(const GrayTextMask&) = delete;
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    // Device-pixel top-left bearing relative to the prepared baseline origin.
    [[nodiscard]] std::int32_t left() const noexcept;
    [[nodiscard]] std::int32_t top() const noexcept;
    [[nodiscard]] PreparedTextMetrics metrics() const noexcept;
    // Top-left gray8, tightly packed rows; borrow ends at release/replacement
    // (the sanitizer tree reports a later use).
    [[nodiscard]] BorrowedSpan<std::uint8_t> pixels() const noexcept;
private:
    friend struct detail::PreparedTextAccess;
    std::unique_ptr<detail::PreparedMaskStorage> storage_{};
};
} // namespace gui_forms

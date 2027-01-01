#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace gui_forms {
namespace detail {
struct MaskFontBank;
struct TextMaskAccess;
}

// One face of a font bank (TextMaskService::create_font_bank): a role's face
// (`role`), a face of a registered family (`family`, a FontFamilyId the
// family registry has; text whose family order lists the family draws it
// first, its face nearest the weight and slant), or a fallback face
// (neither). A face is never both a role's and a family's. `encoded` is
// borrowed for the call and copied into the bank.
struct GUI_FORMS_API TextMaskFontSource final {
    std::span<const std::byte> encoded{};
    stxlib::Optional<FontRole> role{};
    std::uint16_t weight{400};
    bool italic{};
    std::uint32_t face_index{};
    FontFamilyId family{};
};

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
    std::shared_ptr<const detail::MaskFontBank> storage_{};
};

} // namespace gui_forms

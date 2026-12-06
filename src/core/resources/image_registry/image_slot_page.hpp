#pragma once

// Internal: the storage of an ImageRegistry and of the ImageIndex values it
// publishes (image_registry.hpp). A page is written only by its registry,
// and only while no index holds it; once an index holds it, it never
// changes again, and the registry copies it before its next change.

#include "gui_forms/resources/image_registry/image_registry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace gui_forms::detail {

// Slots per page: a change copies one page (64 slots of about a hundred
// bytes each, the image bytes shared), and a publication copies one pointer
// per page.
inline constexpr std::size_t image_slots_per_page = 64U;

struct ImageSlot final {
    std::uint64_t generation{1};
    bool occupied{};
    ImageResourceEncoding encoding{ImageResourceEncoding::png};
    ImageMetadata metadata{};
    // The encoded file or the pixels; null while the slot holds no image.
    // Shared with every index that shows this image; written in place only
    // while bytes_shared is false.
    std::shared_ptr<ImageBytes> encoded{};
    std::uint64_t row_bytes{};
    std::uint64_t content_hash{};
    // The open patch run (ImagePatchRegion); closed by every other change.
    ImagePatchRegion patched{};
    // Whether `encoded` may also be held by a published page: set on every
    // slot of a page copied from a published one, cleared when the slot
    // takes bytes of its own. Read only by the registry.
    bool bytes_shared{};
};

struct ImageSlotPage final {
    std::array<ImageSlot, image_slots_per_page> slots{};
};

} // namespace gui_forms::detail

#pragma once

#include "gui_forms/allocation/counted_allocator/counted_allocator.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/resources/types/image_resource_types.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/shared.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace gui_forms {

namespace detail {
struct ImageRegistryAccess;
struct ImageRegistryLiveness;
struct ImageSlot;
struct ImageSlotPage;
// An image's bytes, counted under AllocationSubsystem::image_resources.
using ImageBytes = std::vector<std::byte, CountedAllocator<std::byte, AllocationSubsystem::image_resources>>;
} // namespace detail

// The images of a registry as they stood when it published (D4 of the
// window-threads study, ~/Developer/work/window-threads/STUDY.md): an
// immutable value that any thread may read for as long as it holds it.
// A window takes one per frame and paints from it, so a load, replacement,
// patch or removal on the registry's thread never touches what a frame on
// another thread reads. Each image's bytes are shared, never copied, between
// the registry and the indexes that show them; a later change to an image
// writes new bytes (copy on write) and leaves these as they are.
//
// Views it returns live as long as the index does. Thread: any; it changes
// never.
class GUI_FORMS_API ImageIndex final {
public:
    ImageIndex(const ImageIndex&) = delete;
    ImageIndex& operator=(const ImageIndex&) = delete;
    // Moved only into its shared owner as it is published; a moved-from
    // index holds no page.
    ImageIndex(ImageIndex&&) noexcept;
    ImageIndex& operator=(ImageIndex&&) = delete;
    ~ImageIndex();

    // As ImageRegistry::find, at publication: the image's view, or none
    // for an id that named no image then. Bundled images are found from
    // every index (their storage is the process's).
    [[nodiscard]] stxlib::Optional<ImageResourceView> find(ImageId image) const noexcept;
    // The ids of the images held at publication, in slot order.
    [[nodiscard]] std::vector<ImageId> image_ids() const;
    // The registry's counts and revision at publication.
    [[nodiscard]] ImageRegistrySnapshot snapshot() const noexcept { return snapshot_; }
    [[nodiscard]] const ImageRegistryLimits& limits() const noexcept { return limits_; }
    // The registry that published this index: one number per registry for
    // the process's life, never reused, so a consumer that keeps decodes per
    // registry (SkiaRaster) tells registries apart without their addresses.
    [[nodiscard]] std::uint64_t registry_identity() const noexcept { return registry_identity_; }

private:
    friend class ImageRegistry;
    using Pages = std::vector<stxlib::Shared<const detail::ImageSlotPage>>;
    ImageIndex(Pages pages, std::size_t slot_count, ImageRegistrySnapshot snapshot, ImageRegistryLimits limits,
               std::uint64_t registry_identity) noexcept;

    // The registry's pages at publication, each immutable once published.
    Pages pages_;
    std::size_t slot_count_{};
    ImageRegistrySnapshot snapshot_{};
    ImageRegistryLimits limits_{};
    std::uint64_t registry_identity_{};
};

// Renderer-neutral ownership for validated PNG files and premultiplied
// BGRA bytes. ImageId values are generational; views from find expire at
// the next registry mutation. A window paints from the registry's published
// index (publish, ImageIndex), never from the registry itself.
//
// Storage: the slots live in pages of detail::image_slots_per_page. A page
// that an index holds is immutable: the first change to one of its slots
// after a publication copies the page (copy on write), and the first write
// into an image's pixels after a publication copies those bytes, so a patch
// run between two publications copies an image once.
//
// Thread: one, the thread that owns it (for an application's registry, the
// ATC thread, ApplicationResources), for every member; the indexes it
// publishes go to any thread.
class GUI_FORMS_API ImageRegistry final {
public:
    explicit ImageRegistry(ImageRegistryLimits limits = {});
    ~ImageRegistry();
    // A moved-from registry is empty, with zero accounting, and may be
    // reused. Both registries take a new revision, so a consumer synchronized
    // to either one's previous revision resynchronizes.
    ImageRegistry(ImageRegistry&&) noexcept;
    ImageRegistry& operator=(ImageRegistry&&) noexcept;
    ImageRegistry(const ImageRegistry&) = delete;
    ImageRegistry& operator=(const ImageRegistry&) = delete;

    // Admits an encoded image file, its format chosen by its signature:
    // PNG is the only one admitted. Its framing is validated (validate_png)
    // and its dimensions held to the limits; a file of no admitted format is
    // invalid_signature.
    [[nodiscard]] ImageLoadResult load_image(std::span<const std::byte> encoded);
    // As load_image, for PNG files only.
    [[nodiscard]] ImageLoadResult load_png(std::span<const std::byte> encoded);
    [[nodiscard]] ImageLoadResult load_bgra32_premultiplied(
        std::uint32_t width, std::uint32_t height, std::uint64_t row_bytes,
        std::span<const std::byte> pixels);
    // Replaces an image's contents with an encoded file, as load_image
    // admits it; a refusal leaves the image unchanged.
    [[nodiscard]] ImageLoadResult replace_image(
        ImageId image, std::span<const std::byte> encoded);
    // As replace_image, for PNG files only.
    [[nodiscard]] ImageLoadResult replace_png(
        ImageId image, std::span<const std::byte> encoded);
    [[nodiscard]] ImageLoadResult replace_bgra32_premultiplied(
        ImageId image, std::uint32_t width, std::uint32_t height,
        std::uint64_t row_bytes, std::span<const std::byte> pixels);
    [[nodiscard]] ImageLoadResult update_bgra32_premultiplied(
        ImageId image, std::uint32_t width, std::uint32_t height,
        std::uint64_t row_bytes, std::span<const std::byte> pixels);
    // Writes the pixels of a rectangle of a premultiplied BGRA image.
    // Returns the identity that replaces `image`: its generation advanced,
    // so `image` is stale from then on and every later call naming it
    // returns stale_image_id, as the replacements' old identities do. Keep
    // the returned identity. Refusals change nothing.
    [[nodiscard]] ImageLoadResult patch_bgra32_premultiplied(
        ImageId image, std::uint32_t x, std::uint32_t y,
        std::uint32_t width, std::uint32_t height,
        std::uint64_t source_row_bytes, std::span<const std::byte> pixels);
    // As patch_bgra32_premultiplied, but `image` stays valid: its generation
    // does not advance, so a display list that recorded it draws the new
    // pixels at its next replay. The content revision advances and the
    // patch run is recorded as patch_bgra32_premultiplied records it, with
    // base_image the unchanged ImageId, so a renderer copies only the run's
    // rectangle. The caller damages whatever shows the patched rectangle
    // (ImageAtlas damages its slot's users); nothing else need repaint, as
    // every other pixel is unchanged. Returns `image`, or the refusal
    // patch_bgra32_premultiplied would give, changing nothing.
    [[nodiscard]] ImageLoadResult patch_bgra32_premultiplied_in_place(
        ImageId image, std::uint32_t x, std::uint32_t y,
        std::uint32_t width, std::uint32_t height,
        std::uint64_t source_row_bytes, std::span<const std::byte> pixels);
    [[nodiscard]] bool remove(ImageId image) noexcept;
    void clear() noexcept;

    [[nodiscard]] stxlib::Optional<ImageResourceView> find(
        ImageId image) const noexcept;
    [[nodiscard]] std::vector<ImageId> image_ids() const;
    [[nodiscard]] ImageRegistrySnapshot snapshot() const noexcept;
    [[nodiscard]] const ImageRegistryLimits& limits() const noexcept;

    // The registry as it stands now, published: the index made at the last
    // change's first publication, or a new one when the registry changed
    // since (its pages are shared, not copied: a publication costs one
    // pointer per page). The registry keeps the index it returns until the
    // next publication after a change. Throws std::bad_alloc when the index
    // cannot be had, changing nothing.
    [[nodiscard]] std::shared_ptr<const ImageIndex> publish() const;
    // The index publish returns, held by the registry: valid until the
    // registry changes and publishes again (the contract of find's views).
    // For code on the registry's thread that draws from it directly (a
    // splashscreen, a test). Throws as publish does.
    [[nodiscard]] const ImageIndex& index() const&;
    const ImageIndex& index() const&& = delete;
    // The registry's identity (ImageIndex::registry_identity).
    [[nodiscard]] std::uint64_t identity() const noexcept { return identity_; }

private:
    friend struct detail::ImageRegistryAccess;
    using ImageBytes = detail::ImageBytes;
    struct EncodedImage;
    [[nodiscard]] EncodedImage validate_encoded(
        std::span<const std::byte> encoded, bool png_only) const noexcept;
    [[nodiscard]] ImageLoadResult load_encoded(
        std::span<const std::byte> encoded, bool png_only);
    [[nodiscard]] ImageLoadResult replace_encoded(
        ImageId image, std::span<const std::byte> encoded, bool png_only);
    [[nodiscard]] ImageLoadResult store_new(
        ImageResourceEncoding encoding, ImageBytes encoded,
        ImageMetadata metadata, std::uint64_t row_bytes,
        std::uint64_t content_hash);
    [[nodiscard]] ImageResourceError registry_quota_error(
        std::uint64_t encoded_bytes, std::uint64_t decoded_bytes,
        std::uint64_t replaced_encoded = 0,
        std::uint64_t replaced_decoded = 0) const noexcept;
    // The shared body of the two patches: validates, copies the pixels and
    // records the patch run; advances the generation only when
    // `advance_generation`.
    [[nodiscard]] ImageLoadResult patch_pixels(
        ImageId image, std::uint32_t x, std::uint32_t y,
        std::uint32_t width, std::uint32_t height,
        std::uint64_t source_row_bytes, std::span<const std::byte> pixels,
        bool advance_generation);
    // Empties this registry after its contents moved elsewhere.
    void release_moved_contents() noexcept;
    // The slot at `index` (below slot_count_), for reading.
    [[nodiscard]] const detail::ImageSlot& slot_at(std::size_t index) const noexcept;
    // The slot at `index` (below slot_count_), for writing: its page is
    // copied first when an index holds it. Throws std::bad_alloc when the
    // copy cannot be had, changing nothing.
    [[nodiscard]] detail::ImageSlot& writable_slot(std::size_t index);
    // Whether `image` names a slot that holds that image now; its position
    // into `index` when it does.
    [[nodiscard]] bool locate(ImageId image, std::size_t& index) const noexcept;
    // Bytes of `slot` safe to write in place: copied first when an index
    // holds them. Throws std::bad_alloc when the copy cannot be had.
    [[nodiscard]] static ImageBytes& writable_bytes(detail::ImageSlot& slot);

    ImageRegistryLimits limits_;
    // The pages of slots, each image_slots_per_page slots, and how many of
    // those slots exist (the slots past it in the last page are unused).
    std::vector<stxlib::Shared<detail::ImageSlotPage>> pages_;
    std::size_t slot_count_{};
    // Whether an index holds the page at the same position: written only
    // here; a held page is copied before its next change.
    mutable std::vector<std::uint8_t> page_published_;
    // The last index published and the revision it shows. Owner thread.
    mutable std::shared_ptr<const ImageIndex> published_{};
    std::uint64_t identity_{};
    std::uint64_t revision_{};
    std::uint64_t resource_count_{};
    std::uint64_t encoded_bytes_{};
    std::uint64_t decoded_bytes_{};
    // Made when an owner of images first asks (ImageRegistryAccess); it
    // names the registry holding these images.
    std::shared_ptr<detail::ImageRegistryLiveness> liveness_{};
};

} // namespace gui_forms

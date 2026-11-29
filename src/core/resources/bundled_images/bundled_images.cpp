#include "bundled_images.hpp"

#include "gui_forms/resources/image_registry/image_registry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::detail {
namespace {

// One embedded image: its bundle name, its source pixels per logical pixel
// (from its file's `@<n>x`, else 1) and its PNG bytes (static storage).
struct BundledImageRecord final {
    std::string_view name{};
    std::uint32_t scale{};
    std::span<const unsigned char> bytes{};
};

// The embedded images, generated from assets/theme_bundles at build time
// (cmake/embed_theme_bundles.cmake): bundled_image_records, by name.
#include "bundled_images.inc"

// A bundled image's ImageId: both of the top two bits set, and the record's
// index plus one in the low 16 bits; every other bit clear. A registry entry
// never sets bit 63 and a stock icon id leaves bit 62 clear, so neither is
// ever taken for one.
constexpr std::uint64_t bundled_image_tag = (1ULL << 63U) | (1ULL << 62U);
constexpr std::uint64_t bundled_image_index_mask = 0xFFFFULL;

static_assert(bundled_image_records.size() < bundled_image_index_mask, "the index fits the id's low 16 bits");

ImageId bundled_image_id(std::size_t index) noexcept {
    const ImageId made{bundled_image_tag | (static_cast<std::uint64_t>(index) + 1ULL)};
    return made;
}

// The process's bundled images: the registry that holds them, loaded once
// and never changed after, so its views never expire and concurrent
// lookups only read it; and, at each record's position, its loaded image
// (`loaded` false where it could not be loaded) and its id in `registry`.
struct BundleStore final {
    ImageRegistry registry{};
    std::vector<BundledImage> images{};
    std::vector<ImageId> registry_ids{};
    std::vector<bool> loaded{};
};

// Loads every embedded image into a new store. An image the registry
// refuses, or storage that cannot be allocated, leaves that image (or all
// from then on) unloaded: find_bundled_image then answers null for it, and
// the theme naming it reports E413, rather than the program stopping.
BundleStore make_store() noexcept {
    BundleStore store{};
    try {
        store.images.reserve(bundled_image_records.size());
        store.registry_ids.reserve(bundled_image_records.size());
        store.loaded.reserve(bundled_image_records.size());
        for (std::size_t index = 0U; index < bundled_image_records.size(); ++index) {
            const BundledImageRecord& record = bundled_image_records[index];
            BundledImage image{};
            image.name = record.name;
            image.image = bundled_image_id(index);
            image.pixels_per_logical_pixel = static_cast<double>(record.scale);
            ImageId held{};
            bool admitted = false;
            const std::span<const std::byte> encoded = std::as_bytes(record.bytes);
            const ImageLoadResult result = store.registry.load_png(encoded);
            if (result) {
                const stxlib::Optional<ImageResourceView> view = store.registry.find(result.image);
                if (view.present()) {
                    const ImageMetadata& metadata = (*view.value()).metadata;
                    image.pixel_size = Size{static_cast<double>(metadata.width), static_cast<double>(metadata.height)};
                    held = result.image;
                    admitted = true;
                }
            }
            store.images.push_back(image);
            store.registry_ids.push_back(held);
            store.loaded.push_back(admitted);
        }
    } catch (const std::bad_alloc&) {
        // The records loaded so far stand; the rest read as not shipped.
    }
    return store;
}

// The store, made on the first call (thread-safe) and kept for the process.
// It is never destroyed: a theme or a window may still look an image up
// while statics are destroyed at exit, and the registry's counted storage
// must not outlive its accounting.
const BundleStore& bundle_store() noexcept {
    static const BundleStore* const store = new BundleStore(make_store());
    return *store;
}

// The index `image` names, or the record count where it is no bundled
// image's id.
std::size_t bundled_index(ImageId image) noexcept {
    // A bundled id is the tag and an index, and nothing else.
    if ((image.value & ~bundled_image_index_mask) != bundled_image_tag) {
        return bundled_image_records.size();
    }
    const std::uint64_t encoded = image.value & bundled_image_index_mask;
    if (encoded == 0U || encoded > bundled_image_records.size()) return bundled_image_records.size();
    const std::size_t index = static_cast<std::size_t>(encoded - 1ULL);
    return index;
}

} // namespace

const BundledImage* find_bundled_image(std::string_view name) noexcept {
    const BundleStore& store = bundle_store();
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        if (store.images[index].name == name && store.loaded[index]) return &store.images[index];
    }
    return nullptr;
}

bool is_bundled_image(ImageId image) noexcept {
    const bool tagged = (image.value & bundled_image_tag) == bundled_image_tag;
    return tagged;
}

stxlib::Optional<ImageResourceView> bundled_image_view(ImageId image) noexcept {
    const std::size_t index = bundled_index(image);
    const BundleStore& store = bundle_store();
    if (index >= store.images.size() || !store.loaded[index]) return stxlib::Optional<ImageResourceView>::none();
    stxlib::Optional<ImageResourceView> view = store.registry.find(store.registry_ids[index]);
    if (view.absent()) return view;
    // The view names the image by the id the theme holds, not the store's
    // own.
    ImageResourceView named = *view.value();
    named.image = image;
    return stxlib::Optional<ImageResourceView>::of(named);
}

} // namespace gui_forms::detail

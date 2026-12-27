#include "bundled_images.hpp"

#include "../theme_bakes/theme_bakes.hpp"

#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "../../failure/proven_calls.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms::detail {
namespace {

// The embedded images this program carries (theme_bakes.hpp): each one's
// bundle name, its source pixels per logical pixel (from its file's
// `@<n>x`, else 1) and its PNG bytes (static storage), generated from
// assets/theme_bundles at build time (cmake/embed_theme_bakes.cmake). The
// generator refuses more than maximum_bundled_images; the count is bounded
// here as well, so an id's index and a painter's slot always fit.
std::span<const ShippedThemeBake> bundled_image_records() noexcept {
    const std::span<const ShippedThemeBake> images = program_theme_bakes().images;
    const std::span<const ShippedThemeBake> bounded = images.first(std::min(images.size(), maximum_bundled_images));
    return bounded;
}

// A bundled image's ImageId: both of the top two bits set, and the record's
// index plus one in the low 16 bits; every other bit clear. A registry entry
// never sets bit 63 and a stock icon id leaves bit 62 clear, so neither is
// ever taken for one.
constexpr std::uint64_t bundled_image_tag = (1ULL << 63U) | (1ULL << 62U);
constexpr std::uint64_t bundled_image_index_mask = 0xFFFFULL;

static_assert(maximum_bundled_images < bundled_image_index_mask, "the index fits the id's low 16 bits");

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
        const std::span<const ShippedThemeBake> records = bundled_image_records();
        store.images.reserve(records.size());
        store.registry_ids.reserve(records.size());
        store.loaded.reserve(records.size());
        for (std::size_t index = 0U; index < records.size(); ++index) {
            const ShippedThemeBake& record = records[index];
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
    } catch (const std::length_error&) {
        // Not reached: every vector is reserved for the record count, far
        // under its limit. Handled as storage that cannot be allocated.
    }
    return store;
}

// The store's static: built in place, never destroyed (process_static.hpp).
using HeldBundleStore = ProcessStatic<const BundleStore>;
static_assert(std::is_trivially_destructible_v<HeldBundleStore>);

// The store, made on the first call (thread-safe) and kept for the process.
// It is never destroyed: a theme or a window may still look an image up
// while statics are destroyed at exit, and the registry's counted storage
// must not outlive its accounting.
const BundleStore& bundle_store() noexcept {
    static const HeldBundleStore store{make_store};
    return store.get();
}

// The index `image` names, or the record count where it is no bundled
// image's id.
std::size_t bundled_index(ImageId image) noexcept {
    // A bundled id is the tag and an index, and nothing else.
    if ((image.value & ~bundled_image_index_mask) != bundled_image_tag) {
        return bundled_image_records().size();
    }
    const std::uint64_t encoded = image.value & bundled_image_index_mask;
    const std::size_t count = bundled_image_records().size();
    if (encoded == 0U || encoded > count) {
        return count;
    }
    const std::size_t index = static_cast<std::size_t>(encoded - 1ULL);
    return index;
}

// `name`'s stem and variant number, when it ends in "-<digits>"; false for a
// name without one.
bool variant_of(std::string_view name, std::string_view& stem, std::size_t& number) noexcept {
    const std::size_t dash = name.rfind('-');
    if (dash == std::string_view::npos || dash + 1U >= name.size()) {
        return false;
    }
    std::size_t value = 0U;
    for (std::size_t at = dash + 1U; at < name.size(); ++at) {
        const char digit = name[at];
        if (digit < '0' || digit > '9') {
            return false;
        }
        value = value * 10U + static_cast<std::size_t>(digit - '0');
    }
    stem = text_slice(name, 0U, dash);
    number = value;
    return true;
}

// Which records have been named (find_bundled_image), and how many. Set,
// never cleared; any thread. A name is counted after its flag is set, so a
// painter that reads the count and then the flags sees every name counted.
struct NamedBundles final {
    std::array<std::atomic<bool>, maximum_bundled_images> named{};
    std::atomic<std::uint64_t> count{};
};

using HeldNamedBundles = ProcessStatic<NamedBundles>;
static_assert(std::is_trivially_destructible_v<HeldNamedBundles>);

NamedBundles& named_bundles() noexcept {
    static const HeldNamedBundles held{};
    return held.get();
}

// Names record `index` and, when its name is a variant (`window-light-2`),
// every loaded variant of its stem: the theme engine draws one variant per
// part (bundled_image_variants).
void name_bundle(const BundleStore& store, const std::size_t index) noexcept {
    NamedBundles& names = named_bundles();
    std::string_view stem{};
    std::size_t number = 0U;
    const bool varied = variant_of(store.images[index].name, stem, number);
    for (std::size_t other = 0U; other < store.images.size(); ++other) {
        if (!store.loaded[other]) {
            continue;
        }
        bool same = other == index;
        if (!same && varied) {
            std::string_view other_stem{};
            std::size_t other_number = 0U;
            same = variant_of(store.images[other].name, other_stem, other_number) && other_stem == stem;
        }
        if (!same) {
            continue;
        }
        if (!names.named[other].exchange(true, std::memory_order_acq_rel)) {
            static_cast<void>(names.count.fetch_add(1U, std::memory_order_acq_rel));
        }
    }
}

} // namespace

const BundledImage* find_bundled_image(std::string_view name) noexcept {
    const BundleStore& store = bundle_store();
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        if (store.images[index].name == name && store.loaded[index]) {
            name_bundle(store, index);
            return &store.images[index];
        }
    }
    // Shipped only as variants: the stem names variant 0.
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        const std::string_view candidate = store.images[index].name;
        if (store.loaded[index] && candidate.size() == name.size() + 2U && candidate.starts_with(name) &&
            candidate.ends_with("-0")) {
            name_bundle(store, index);
            return &store.images[index];
        }
    }
    // A shipped image this program's build left out (theme_bakes.hpp): a
    // debug build fails fast here, naming the declaration to widen; a
    // release build reports it once and answers as for any name not shipped.
    if (theme_bake_left_out(name)) {
        report_left_out_theme_bake(name);
    }
    return nullptr;
}

std::vector<ImageId> bundled_image_variants(ImageId image) {
    const std::size_t index = bundled_index(image);
    const BundleStore& store = bundle_store();
    std::vector<ImageId> variants{};
    if (index >= store.images.size() || !store.loaded[index]) {
        return variants;
    }
    const BundledImage& named = store.images[index];
    std::string_view stem{};
    std::size_t own = 0U;
    if (!variant_of(named.name, stem, own)) {
        variants.push_back(image);
        return variants;
    }
    // Variants 0, 1, 2, ... while each is shipped, loaded and the same size.
    for (std::size_t number = 0U;; ++number) {
        bool found = false;
        for (std::size_t other = 0U; other < store.images.size(); ++other) {
            std::string_view other_stem{};
            std::size_t other_number = 0U;
            const BundledImage& candidate = store.images[other];
            if (!store.loaded[other] || !variant_of(candidate.name, other_stem, other_number)) {
                continue;
            }
            if (other_stem != stem || other_number != number) {
                continue;
            }
            if (candidate.pixel_size.width != named.pixel_size.width ||
                candidate.pixel_size.height != named.pixel_size.height ||
                candidate.pixels_per_logical_pixel != named.pixels_per_logical_pixel) {
                continue;
            }
            variants.push_back(candidate.image);
            found = true;
            break;
        }
        if (!found) {
            break;
        }
    }
    if (variants.empty()) {
        variants.push_back(image);
    }
    return variants;
}

bool is_bundled_image(ImageId image) noexcept {
    const bool tagged = (image.value & bundled_image_tag) == bundled_image_tag;
    return tagged;
}

std::vector<ImageId> bundled_image_ids() {
    const BundleStore& store = bundle_store();
    std::vector<ImageId> ids{};
    ids.reserve(store.images.size());
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        if (store.loaded[index]) {
            ids.push_back(store.images[index].image);
        }
    }
    return ids;
}

std::size_t bundled_image_slot(const ImageId image) noexcept {
    const std::size_t index = bundled_index(image);
    if (index >= bundled_image_records().size()) {
        return maximum_bundled_images;
    }
    return index;
}

std::string_view bundled_image_name(const ImageId image) noexcept {
    const BundleStore& store = bundle_store();
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        if (store.loaded[index] && store.images[index].image == image) {
            return store.images[index].name;
        }
    }
    return {};
}

std::vector<ImageId> named_bundled_image_ids() {
    const BundleStore& store = bundle_store();
    const NamedBundles& names = named_bundles();
    std::vector<ImageId> ids{};
    for (std::size_t index = 0U; index < store.images.size(); ++index) {
        if (store.loaded[index] && names.named[index].load(std::memory_order_acquire)) {
            ids.push_back(store.images[index].image);
        }
    }
    return ids;
}

std::uint64_t bundled_images_named() noexcept {
    const std::uint64_t count = named_bundles().count.load(std::memory_order_acquire);
    return count;
}

stxlib::Optional<ImageResourceView> bundled_image_view(ImageId image) noexcept {
    const std::size_t index = bundled_index(image);
    const BundleStore& store = bundle_store();
    if (index >= store.images.size() || !store.loaded[index]) {
        return stxlib::Optional<ImageResourceView>::none();
    }
    stxlib::Optional<ImageResourceView> view = store.registry.find(store.registry_ids[index]);
    if (view.absent()) {
        return view;
    }
    // The view names the image by the id the theme holds, not the store's
    // own.
    ImageResourceView named = *view.value();
    named.image = image;
    return stxlib::Optional<ImageResourceView>::of(named);
}

} // namespace gui_forms::detail

#pragma once

#include "gui_forms/resources/types/image_resource_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/optional.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

// Internal: the images that ship with GUI.Forms itself, which a theme names
// as `url("bundle:<name>")` (familiar themes and packaged themes alike).
// They are the PNG files of assets/theme_bundles, compiled into the program
// as byte arrays at build time (cmake/embed_theme_bakes.cmake), as the
// light-plane bakes are (light_planes.hpp, shipped_light_plane_store), so
// no directory or environment variable is needed to find them. A program
// whose windows are fixed at build time carries only those its declared
// themes reach (theme_bakes.hpp); a name its build left out is answered as
// not shipped, after report_left_out_theme_bake.
//
// A built-in theme is compiled once for the process, before and apart from
// any window's ImageRegistry, so a bundled image cannot be an entry of the
// registry a window paints from. Instead each one is loaded once into a
// registry of the process's own, never changed after, and named by an
// ImageId of its own tag (both of the top two bits set): no registry entry
// sets bit 63 (image_registry.cpp's maximum_generation), and a stock icon
// id (stock_icon_image) leaves bits 32 to 62 clear. ImageRegistry::find
// answers a bundled image's id from that registry, so every registry, and
// every painter that looks an image up by id, finds it.
//
// A file named `<name>@<n>x.png` is drawn for n source pixels per logical
// pixel (`window-light@2x.png`: the bundle `window-light` at 2), so its
// natural size, and CSS's `cover`, `contain` and positions, are in logical
// units: half its pixel size at 2.

namespace gui_forms::detail {

// One bundled image as loaded: its name, its ImageId (tagged), its size in
// source pixels and its source pixels per logical pixel.
struct BundledImage final {
    std::string_view name{};
    ImageId image{};
    Size pixel_size{};
    double pixels_per_logical_pixel{1.0};
};

// The bundled image `name` (without its `@<n>x` and `.png`), or null for a
// name not shipped or an image that could not be loaded. A name shipped only
// as numbered variants (`window-light-0`, `window-light-1`, ...) is its
// variant 0. The images are
// loaded on the first call (thread-safe), and the record lives for the
// process. An image answered is named, with its variants
// (named_bundled_image_ids).
[[nodiscard]] const BundledImage* find_bundled_image(std::string_view name) noexcept;

// The name of the loaded bundled image `image` (`window-light-0`), or empty
// where it names none. Names nothing (find_bundled_image names): a theme
// bake writes a theme's bundled images by name, since their ids depend on
// which bakes a program carries, and its reader finds them by name again.
[[nodiscard]] std::string_view bundled_image_name(ImageId image) noexcept;
// Whether `image` carries the bundled-image tag (whether or not it names a
// shipped image).
[[nodiscard]] bool is_bundled_image(ImageId image) noexcept;

// The view of bundled image `image`, from the process's own registry, or
// none where it names none. Its storage is static and never changes, so the
// view does not expire; its `image` is `image`.
[[nodiscard]] stxlib::Optional<ImageResourceView> bundled_image_view(ImageId image) noexcept;

// The variants of bundled image `image`: every loaded bundled image whose
// name is the same stem with a variant number (`window-light-0`, `-1`, ...)
// and whose pixel size and density are `image`'s, in their numbers' order.
// One image (`image` alone) for an image shipped without variants, and none
// for an id that names no bundled image. A theme names the stem; the theme
// engine draws one variant per part (owner 2026-11-29: each well its own
// light, not one repeated fingerprint).
[[nodiscard]] std::vector<ImageId> bundled_image_variants(ImageId image);

// The ids of every bundled image that loaded, in their records' order.
[[nodiscard]] std::vector<ImageId> bundled_image_ids();

// At most this many images ship: a painter that keeps one decode per bundled
// image keeps a slot for each (SkiaRaster's bundled_decoded).
inline constexpr std::size_t maximum_bundled_images = 64U;

// The slot of bundled image `image` (its record's position, below
// maximum_bundled_images), or maximum_bundled_images for an id that names
// no shipped image.
[[nodiscard]] std::size_t bundled_image_slot(ImageId image) noexcept;

// The ids of the bundled images named so far, that loaded, in their records'
// order. An image is named when find_bundled_image answers it (a theme's
// `url("bundle:<name>")` as the theme is compiled, an engine's own lookup),
// together with every variant of its stem, since the theme engine draws one
// variant per part (bundled_image_variants). A painter that decodes ahead of
// time the images a window draws (SkiaRaster::synchronize_images, which
// walks ImageRegistry::image_ids) decodes these and no others: they are in
// no registry's list, but a theme draws them by id (an overlay image, owner
// 2026-11-29), and an image no theme names is never drawn. The first-paint
// audit (2026-12-05) found every program decoding all twelve shipped images
// (37 MB, 125 to 150 ms on the M4) at its first frame, though only the candy
// theme names any.
[[nodiscard]] std::vector<ImageId> named_bundled_image_ids();

// How many bundled images have been named: it grows when an image is first
// named, so a painter that synchronized with a registry before sees an image
// a theme compiled later names, though the registry itself did not change.
[[nodiscard]] std::uint64_t bundled_images_named() noexcept;

} // namespace gui_forms::detail

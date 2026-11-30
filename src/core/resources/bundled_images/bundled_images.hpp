#pragma once

#include "gui_forms/resources/types/image_resource_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <stxlib/optional.hpp>
#include <string_view>
#include <vector>

// Internal: the images that ship with GUI.Forms itself, which a theme names
// as `url("bundle:<name>")` (familiar themes and packaged themes alike).
// They are the PNG files of assets/theme_bundles, compiled into Core as
// byte arrays at build time (cmake/embed_theme_bundles.cmake), as the
// light-plane bakes are (light_planes.hpp, shipped_light_plane_store), so
// no directory or environment variable is needed to find them.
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
// process.
[[nodiscard]] const BundledImage* find_bundled_image(std::string_view name) noexcept;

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

// The ids of every bundled image that loaded, in their records' order. A
// painter that decodes the images it draws ahead of time from a window's
// registry (SkiaRaster::synchronize_images, which walks
// ImageRegistry::image_ids) decodes these too: they are in no registry's
// list, but a theme draws them by id (an overlay image, owner 2026-11-29).
[[nodiscard]] std::vector<ImageId> bundled_image_ids();

} // namespace gui_forms::detail

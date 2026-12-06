#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/binding/type_tag/type_tag.hpp"
#include "gui_forms/types/same_representation/same_representation.hpp"

#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace gui_forms {

struct GUI_FORMS_API Color {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    std::uint8_t alpha{255};
    friend constexpr bool operator==(const Color& left,
                                     const Color& right) noexcept {
        return left.red == right.red && left.green == right.green &&
               left.blue == right.blue && left.alpha == right.alpha;
    }

    [[nodiscard]] static constexpr Color rgba(std::uint8_t red_value,
                                               std::uint8_t green_value,
                                               std::uint8_t blue_value,
                                               std::uint8_t alpha_value = 255) noexcept {
        return {red_value, green_value, blue_value, alpha_value};
    }
};

// A rounded rectangle's four corner radii, in the rectangle's units:
// top-left, top-right, bottom-right and bottom-left. A painter draws each at
// most half the rectangle's shorter side.
struct GUI_FORMS_API PaintCornerRadii final {
    double top_left{};
    double top_right{};
    double bottom_right{};
    double bottom_left{};

    friend constexpr bool operator==(PaintCornerRadii left, PaintCornerRadii right) noexcept {
        return left.top_left == right.top_left && left.top_right == right.top_right &&
               left.bottom_right == right.bottom_right && left.bottom_left == right.bottom_left;
    }
};

// Renderer-neutral retained paint vocabulary.  Stops are deliberately copied
// into display chunks; callers may therefore supply stack-backed spans without
// extending their lifetime through presentation.
struct GUI_FORMS_API GradientStop final {
    double offset{};
    Color color{};
    friend constexpr bool operator==(const GradientStop& left,
                                     const GradientStop& right) noexcept {
        return left.offset == right.offset && left.color == right.color;
    }
};

// Controls how a linear gradient behaves outside its authored start/end
// interval. `repeat` is the retained material primitive behind pinstripes,
// grooves, scanlines, and other scale-independent surface texture; `reflect`
// mirrors alternate intervals so the seam remains continuous.
enum class GradientSpreadMode : std::uint8_t {
    pad,
    repeat,
    reflect,
};

inline constexpr std::size_t maximum_gradient_stops = 32U;

// How a gradient mixes its colours between two stops: CSS Color 4's
// <color-interpolation-method>, which the theme language writes first in a
// gradient's configuration (`linear-gradient(to bottom in srgb, ...)`):
// - linear_light (`in srgb-linear`, the default): premultiplied in linear
//   light, as every GUI.Forms gradient mixes unless told otherwise
//   (interpolate_linear_light, linear_light.hpp);
// - srgb (`in srgb`): premultiplied on the sRGB-encoded values, as CSS
//   mixes by default (interpolate_srgb).
// A material's gradient layer carries its space (MaterialFillLayer), and the
// engine's material kernel mixes the layer's own stops in it, exactly.
// Painter's gradient fills take no space: they mix in linear light.
enum class GradientInterpolation : std::uint8_t { linear_light, srgb };

// The last enumerator of GradientInterpolation, for range checks.
inline constexpr GradientInterpolation gradient_interpolation_last = GradientInterpolation::srgb;

[[nodiscard]] GUI_FORMS_API bool valid_gradient_stops(
    std::span<const GradientStop> stops) noexcept;

enum class FontRole : std::uint8_t {
    control,
    content,
    monospace,
};

enum class CursorKind : std::uint8_t {
    arrow,
    text,
    hand,
    crosshair,
    resize_horizontal,
    resize_vertical,
    wait,
    forbidden,
    resize_diagonal_down,
    resize_diagonal_up,
    // An arrow with a question mark: the pointer while What's This (Shift+F1)
    // waits for a click. A host without one shows the arrow.
    help,
};

namespace types {

inline constexpr TypeTag<CursorKind> cursor_kind{};

} // namespace types

// A font family in the family registry
// (gui_forms/typography/font_families/font_families.hpp; owner decisions of
// 2026-11-13). Zero is none: the role's own faces. Values 1 to 255 are the
// families bundled with the library, fixed for every release; values from
// 256 are application families, loaded by the program from its own bytes
// (gui_forms/typography/app_fonts/app_fonts.hpp) and drawn only inside
// composites and sub-surfaces. A host font never has a number, so a family
// can never reach a font the application did not ship.
struct GUI_FORMS_API FontFamilyId {
    std::uint16_t value{};
    friend constexpr bool operator==(const FontFamilyId& left,
                                     const FontFamilyId& right) noexcept {
        return left.value == right.value;
    }
};

// A registered family stack: an ordered list of families drawn after a
// font's own family and before its role's faces (a theme's
// `font-family: A, B`). Zero is none. The process's stack registry numbers
// stacks in registration order, so a number names the same list for the
// life of the process and is not stable across processes.
struct GUI_FORMS_API FontFamilyStackId {
    std::uint16_t value{};
    friend constexpr bool operator==(const FontFamilyStackId& left,
                                     const FontFamilyStackId& right) noexcept {
        return left.value == right.value;
    }
};

// The language text is written in, as an OpenType language system tag:
// four letters as one number, the first highest ('K','O','R',' ' for
// Korean; text_language makes one). Zero is none. Shaping applies the
// tag's language system where a face has one (Korean forms, Turkish
// dotted i), and fallback prefers the faces registered for the language
// (the Korean CJK face over the Japanese one for Han characters in Korean
// text); none keeps each script's default forms and the registered order.
struct GUI_FORMS_API TextLanguage {
    std::uint32_t tag{};
    friend constexpr bool operator==(const TextLanguage& left,
                                     const TextLanguage& right) noexcept {
        return left.tag == right.tag;
    }
};

[[nodiscard]] constexpr TextLanguage text_language(const char first, const char second, const char third,
                                                   const char fourth) noexcept {
    const std::uint32_t tag = (static_cast<std::uint32_t>(static_cast<unsigned char>(first)) << 24U) |
                              (static_cast<std::uint32_t>(static_cast<unsigned char>(second)) << 16U) |
                              (static_cast<std::uint32_t>(static_cast<unsigned char>(third)) << 8U) |
                              static_cast<std::uint32_t>(static_cast<unsigned char>(fourth));
    const TextLanguage language{tag};
    return language;
}

struct GUI_FORMS_API FontSpec {
    FontRole role{FontRole::control};
    double size{13.0};
    std::uint16_t weight{400};
    bool italic{};
    // Additional logical pixels inserted between shaped grapheme clusters.
    // This is a layout input: painters and measurement must apply the same
    // value. Zero preserves the typeface's native spacing.
    double letter_spacing{};
    // The family whose faces draw first, the face nearest the weight and
    // slant (no synthesis), then the stack's families in order, then the
    // role's faces, which still draw what no family covers. A family whose
    // faces could not be loaded is passed over.
    FontFamilyId family{};
    FontFamilyStackId stack{};
    // The paragraph's language (TextLanguage): it reaches every run shaped
    // in this font. A layout input, as letter_spacing is.
    TextLanguage language{};
    friend constexpr bool operator==(const FontSpec& left,
                                     const FontSpec& right) noexcept {
        return left.role == right.role && left.size == right.size &&
               left.weight == right.weight && left.italic == right.italic &&
               left.letter_spacing == right.letter_spacing &&
               left.family == right.family && left.stack == right.stack &&
               left.language == right.language;
    }
    // Bit-equal sizes (same_representation.hpp): a compare-and-skip test.
    friend constexpr bool same_representation(const FontSpec& left, const FontSpec& right) noexcept {
        return left.role == right.role && same_representation(left.size, right.size) &&
               left.weight == right.weight && left.italic == right.italic &&
               same_representation(left.letter_spacing, right.letter_spacing) &&
               left.family == right.family && left.stack == right.stack &&
               left.language == right.language;
    }
};

[[nodiscard]] inline bool valid_font_spec(FontSpec font) noexcept {
    return std::isfinite(font.size) && font.size > 0.0 &&
           std::isfinite(font.letter_spacing) &&
           font.letter_spacing >= -font.size * 0.25 &&
           font.letter_spacing <= font.size;
}

struct GUI_FORMS_API ImageId {
    std::uint64_t value{};
    friend constexpr bool operator==(const ImageId& left,
                                     const ImageId& right) noexcept {
        return left.value == right.value;
    }
    friend constexpr std::strong_ordering operator<=>(
        const ImageId& left, const ImageId& right) noexcept {
        return left.value <=> right.value;
    }
};

// What an image pattern shows beyond its first tile
// (Painter::fill_image_pattern), along both axes. With a tile of n source
// pixels, source column i of the pattern (counted from the first tile's
// left edge, negative to its left) shows:
// - `tile`: the image repeated, column i mod n (in [0, n));
// - `mirror`: the image and its reflection in turn, so neighbouring tiles
//   join without a seam: with m = i mod 2n, column m when m < n, else
//   column 2n - 1 - m;
// - `clamp`: the image once, its edge columns and rows extended beyond it:
//   column 0 left of the tile, n - 1 right of it, i itself within it.
// Rows map in the same way.
enum class ImagePatternWrap : std::uint8_t {
    tile,
    mirror,
    clamp,
};

enum class ImageSampling : std::uint8_t {
    nearest,
    linear,
};

// The direction a line of text reads in (design language 8.5; owner
// decision DK-35, question J4). The two vertical orientations are the
// horizontal run turned a quarter about its origin: `bottom_to_top` reads
// up the surface with the tops of the glyphs facing left (a left side
// tab), `top_to_bottom` reads down it with the tops facing right.
enum class TextOrientation : std::uint8_t {
    horizontal,
    bottom_to_top,
    top_to_bottom,
};

} // namespace gui_forms

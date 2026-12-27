// The contrast report (stage T4 phase 1): see theme_contrast.hpp.

#include "../../collections/array.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "theme_contrast.hpp"
#include "../../image/resource_pixels.hpp"
#include "../../resources/bundled_images/bundled_images.hpp"
#include "gui_forms/detail/process_static.hpp"
#include <stxlib/inline_vector.hpp>
#include <stxlib/threads.hpp>
#include <type_traits>
#include <new>
#include <stdexcept>

#include "../../engine/primitives/kernel/pixel_kernel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace gui_forms::detail {
namespace {

// Positions sampled along a face's gradients: 0, 1/16, ..., 1.
constexpr std::size_t sample_count = 17U;
using FaceSamples = std::array<Color, sample_count>;

constexpr double text_minimum = 4.5;
constexpr double high_contrast_text_minimum = 7.0;
constexpr double non_text_minimum = 3.0;

double linear_channel(std::uint8_t value) noexcept {
    const double encoded = static_cast<double>(value) / 255.0;
    if (encoded <= 0.04045) {
        return encoded / 12.92;
    }
    const double linear = std::pow((encoded + 0.055) / 1.055, 2.4);
    return linear;
}

std::uint8_t channel_byte(double value) noexcept {
    const double clamped = std::clamp(value, 0.0, 255.0);
    const double rounded = std::floor(clamped + 0.5);
    return static_cast<std::uint8_t>(rounded);
}

// The material mode of a ContrastBlend past screen; normal for the rest.
MaterialBlendMode separable_mode(ContrastBlend blend) noexcept {
    switch (blend) {
    case ContrastBlend::overlay: return MaterialBlendMode::overlay;
    case ContrastBlend::darken: return MaterialBlendMode::darken;
    case ContrastBlend::lighten: return MaterialBlendMode::lighten;
    case ContrastBlend::color_dodge: return MaterialBlendMode::color_dodge;
    case ContrastBlend::color_burn: return MaterialBlendMode::color_burn;
    case ContrastBlend::hard_light: return MaterialBlendMode::hard_light;
    case ContrastBlend::soft_light: return MaterialBlendMode::soft_light;
    case ContrastBlend::difference: return MaterialBlendMode::difference;
    case ContrastBlend::exclusion: return MaterialBlendMode::exclusion;
    case ContrastBlend::normal:
    case ContrastBlend::multiply:
    case ContrastBlend::screen: break;
    default:
        // A value outside the enumeration takes the fallback after the switch.
        break;
    }
    return MaterialBlendMode::normal;
}

// One channel of `top` blended over `ground` (both 0..255) before coverage.
double blended_channel(double top, double ground, ContrastBlend blend) noexcept {
    switch (blend) {
    case ContrastBlend::multiply: return top * ground / 255.0;
    case ContrastBlend::screen: return 255.0 - (255.0 - top) * (255.0 - ground) / 255.0;
    case ContrastBlend::normal: return top;
    case ContrastBlend::overlay:
    case ContrastBlend::darken:
    case ContrastBlend::lighten:
    case ContrastBlend::color_dodge:
    case ContrastBlend::color_burn:
    case ContrastBlend::hard_light:
    case ContrastBlend::soft_light:
    case ContrastBlend::difference:
    case ContrastBlend::exclusion: {
        const double blended =
            engine_primitives::separable_blend_function(ground / 255.0, top / 255.0, separable_mode(blend));
        return blended * 255.0;
    }
    }
    return top;
}

ContrastBlend blend_of(MaterialBlendMode mode) noexcept {
    switch (mode) {
    case MaterialBlendMode::multiply: return ContrastBlend::multiply;
    case MaterialBlendMode::screen: return ContrastBlend::screen;
    case MaterialBlendMode::normal: return ContrastBlend::normal;
    case MaterialBlendMode::overlay: return ContrastBlend::overlay;
    case MaterialBlendMode::darken: return ContrastBlend::darken;
    case MaterialBlendMode::lighten: return ContrastBlend::lighten;
    case MaterialBlendMode::color_dodge: return ContrastBlend::color_dodge;
    case MaterialBlendMode::color_burn: return ContrastBlend::color_burn;
    case MaterialBlendMode::hard_light: return ContrastBlend::hard_light;
    case MaterialBlendMode::soft_light: return ContrastBlend::soft_light;
    case MaterialBlendMode::difference: return ContrastBlend::difference;
    case MaterialBlendMode::exclusion: return ContrastBlend::exclusion;
    }
    return ContrastBlend::normal;
}

double channel_between(std::uint8_t from, std::uint8_t to, double fraction) noexcept {
    const double value = static_cast<double>(from) + (static_cast<double>(to) - static_cast<double>(from)) * fraction;
    return value;
}

// A gradient's colour at `position` in [0, 1] of its stops, held at the end
// stops outside them; channels and alpha interpolated straight. The stops
// are in ascending order (Theme::create refuses others); none gives clear.
Color gradient_colour_at(const std::vector<GradientStop>& stops, double position) noexcept {
    if (stops.empty()) {
        return Color::rgba(0, 0, 0, 0);
    }
    if (position <= stops.front().offset) {
        return stops.front().color;
    }
    if (position >= stops.back().offset) {
        return stops.back().color;
    }
    std::size_t upper = 1U;
    while (upper < stops.size() && stops[upper].offset < position) {
        ++upper;
    }
    const GradientStop& before = stops[upper - 1U];
    const GradientStop& after = stops[upper];
    const double width = after.offset - before.offset;
    if (width <= 0.0) {
        return after.color;
    }
    const double fraction = (position - before.offset) / width;
    const Color result{
        channel_byte(channel_between(before.color.red, after.color.red, fraction)),
        channel_byte(channel_between(before.color.green, after.color.green, fraction)),
        channel_byte(channel_between(before.color.blue, after.color.blue, fraction)),
        channel_byte(channel_between(before.color.alpha, after.color.alpha, fraction)),
    };
    return result;
}

// A stretched bundled image has stable samples in window coordinates.
// The centre and a 4 x 4 grid span the picture. An unknown image never
// stands in for a ground: its contrast remains unmeasured.
struct BundleSwatches final {
    stxlib::Mutex mutex{};
    std::array<std::optional<FaceSamples>, maximum_bundled_images> entries{};
};

using HeldBundleSwatches = ProcessStatic<BundleSwatches>;
static_assert(std::is_trivially_destructible_v<HeldBundleSwatches>);

bool read_swatches(const ImageResourceView& source, FaceSamples& samples) {
    const std::size_t width = source.metadata.width;
    const std::size_t height = source.metadata.height;
    const ImageRegistryLimits limits{};
    if (width == 0U || height == 0U || width > limits.maximum_width || height > limits.maximum_height ||
        height > limits.maximum_decoded_bytes_per_image / (width * 4U)) {
        return false;
    }
    const std::size_t stride = width * 4U;
    std::vector<std::byte> pixels(stride * height);
    image::ResourcePixelDecoder decoder{};
    const image::PixelTarget target{image::PixelOrder::rgba, image::PixelAlpha::straight};
    const image::ResourcePixelResult result = decoder.decode(source, target, pixels, stride);
    if (result.error != image::ResourcePixelError::none) {
        return false;
    }
    constexpr std::array<std::size_t, sample_count> across{1, 3, 5, 7, 1, 3, 5, 7, 1, 3, 5, 7, 1, 3, 5, 7, 4};
    constexpr std::array<std::size_t, sample_count> down{1, 1, 1, 1, 3, 3, 3, 3, 5, 5, 5, 5, 7, 7, 7, 7, 4};
    const std::span<const std::byte> raster(pixels);
    for (std::size_t index = 0U; index < samples.size(); ++index) {
        const std::size_t column = across[index];
        const std::size_t row = down[index];
        const std::size_t y = row * height / 8U;
        const std::size_t x = column * width / 8U;
        const std::size_t offset = y * stride + x * 4U;
        const std::span<const std::byte> pixel = raster.subspan(offset, 4U);
        samples[index] = Color::rgba(std::to_integer<std::uint8_t>(pixel[0]),
                                     std::to_integer<std::uint8_t>(pixel[1]),
                                     std::to_integer<std::uint8_t>(pixel[2]),
                                     std::to_integer<std::uint8_t>(pixel[3]));
    }
    return true;
}

// On success a slot is published once and never rewritten. Concurrent
// compilers can decode independently; the lock guards publication alone.
const FaceSamples* image_samples(const MaterialFillLayer& fill) noexcept {
    if (fill.image_mode != MaterialImageMode::stretch || !is_bundled_image(fill.image)) {
        return nullptr;
    }
    const std::size_t slot = bundled_image_slot(fill.image);
    if (slot >= maximum_bundled_images) {
        return nullptr;
    }
    static const HeldBundleSwatches held{};
    BundleSwatches& cache = held.get();
    std::optional<FaceSamples>& stored = cache.entries[slot];
    {
        const gui_forms::detail::ProcessLock lock(cache.mutex);
        if (stored) {
            return &*stored;
        }
    }
    const stxlib::Optional<ImageResourceView> view = bundled_image_view(fill.image);
    FaceSamples samples{};
    try {
        if (view.absent() || !read_swatches(*view.value(), samples)) {
            return nullptr;
        }
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    }
    const gui_forms::detail::ProcessLock lock(cache.mutex);
    if (!stored) {
        stored.emplace(samples);
    }
    return &*stored;
}

bool sample_material(const SurfaceMaterial& material, const FaceSamples& ground, FaceSamples& samples) noexcept {
    samples = ground;
    for (const MaterialFillLayer& fill : material.fills) {
        const ContrastBlend blend = blend_of(fill.blend);
        const double opacity = std::clamp(fill.opacity, 0.0, 1.0);
        FaceSamples colours{};
        switch (fill.kind) {
        case MaterialFillKind::solid:
            colours.fill(fill.color);
            break;
        case MaterialFillKind::linear_gradient:
        case MaterialFillKind::radial_gradient:
        case MaterialFillKind::conic_gradient:
            for (std::size_t index = 0U; index < sample_count; ++index) {
                const double position = static_cast<double>(index) / static_cast<double>(sample_count - 1U);
                colours[index] = gradient_colour_at(fill.stops, position);
            }
            break;
        case MaterialFillKind::image: {
            const FaceSamples* const read = image_samples(fill);
            if (read == nullptr) {
                return false;
            }
            colours = *read;
            break;
        }
        case MaterialFillKind::procedural:
        case MaterialFillKind::finish:
        default: return false;
        }
        for (std::size_t index = 0U; index < sample_count; ++index) {
            Color layer = colours[index];
            layer.alpha = channel_byte(static_cast<double>(layer.alpha) * opacity);
            samples[index] = composite_over(layer, samples[index], blend);
        }
    }
    return true;
}

// The material's edge colours: its border, else each drawn single edge
// and the keylines of a bevel (the inner ring of edges that differ: a
// sunken well's dark inner line is its boundary as much as its outer
// one), else none (the face is the boundary). `colours` (empty on entry)
// holds at most 4 + SurfaceMaterial::maximum_keylines entries; a push past
// them refuses.
using EdgeColours = stxlib::InlineVector<Color, 4U + SurfaceMaterial::maximum_keylines>;

void edge_colours(const SurfaceMaterial& material, EdgeColours& colours) noexcept {
    if (material.border.present() && (*material.border.value()).width > 0.0) {
        static_cast<void>(colours.push((*material.border.value()).color));
        return;
    }
    const stx::Array<const stxlib::Optional<MaterialBorder>*, 4> edges{
        &material.border_edges.top, &material.border_edges.right,
        &material.border_edges.bottom, &material.border_edges.left,
    };
    for (const stxlib::Optional<MaterialBorder>* edge : edges.view()) {
        const MaterialBorder* const border = (*edge).value();
        if (border != nullptr && (*border).width > 0.0) {
            static_cast<void>(colours.push((*border).color));
        }
    }
    if (colours.empty()) {
        return;
    }
    for (const MaterialKeyline& keyline : material.keylines) {
        if (keyline.width > 0.0 && !colours.push(keyline.color)) {
            break;
        }
    }
}

// The worst pair of `foreground` composited over each of `backgrounds`.
struct WorstPair final {
    Color foreground{};
    Color background{};
    double ratio{};
};

WorstPair worst_over(Color foreground, const FaceSamples& backgrounds) noexcept {
    WorstPair worst{};
    worst.ratio = 22.0;
    for (const Color& background : backgrounds) {
        const Color shown = composite_over(foreground, background, ContrastBlend::normal);
        const double ratio = contrast_ratio(shown, background);
        if (ratio < worst.ratio) {
            worst.foreground = shown;
            worst.background = background;
            worst.ratio = ratio;
        }
    }
    return worst;
}

// The worst pair of a face sample against the surface sample at the same
// position (a borderless control's boundary).
WorstPair worst_between(const FaceSamples& face, const FaceSamples& surround) noexcept {
    WorstPair worst{};
    worst.ratio = 22.0;
    for (std::size_t index = 0U; index < sample_count; ++index) {
        const double ratio = contrast_ratio(face[index], surround[index]);
        if (ratio < worst.ratio) {
            worst.foreground = face[index];
            worst.background = surround[index];
            worst.ratio = ratio;
        }
    }
    return worst;
}

// Which pairs a family gates in a state (see measure_theme_contrast).
bool gates_boundary(ControlVisualRole family, ControlSurfaceState state, bool selected) noexcept {
    if (state == ControlSurfaceState::disabled) {
        return false;
    }
    const bool lit = state == ControlSurfaceState::hot || state == ControlSurfaceState::pressed;
    switch (family) {
    case ControlVisualRole::button:
    case ControlVisualRole::accent_button:
    case ControlVisualRole::choice:
    case ControlVisualRole::editor:
    case ControlVisualRole::card:
    case ControlVisualRole::popup:
    case ControlVisualRole::tool_tip:
    case ControlVisualRole::notice: return true;
    // A row or item is flat until it is selected, hot or pressed.
    case ControlVisualRole::selection: return selected || lit;
    case ControlVisualRole::command_button:
    case ControlVisualRole::menu_item:
        return lit;
    case ControlVisualRole::window:
    case ControlVisualRole::panel:
    case ControlVisualRole::progress:
    case ControlVisualRole::link:
    case ControlVisualRole::visited_link:
    // A badge's chip is carried by its label against the chip, not by an
    // edge against the surroundings.
    case ControlVisualRole::badge:
    case ControlVisualRole::count: return false;
    }
    return false;
}

bool gates_focus(ControlVisualRole family, ControlSurfaceState state) noexcept {
    if (state == ControlSurfaceState::disabled) {
        return false;
    }
    switch (family) {
    case ControlVisualRole::button:
    case ControlVisualRole::accent_button:
    case ControlVisualRole::command_button:
    case ControlVisualRole::choice:
    case ControlVisualRole::editor:
    case ControlVisualRole::menu_item:
    case ControlVisualRole::link:
    case ControlVisualRole::visited_link: return true;
    case ControlVisualRole::window:
    case ControlVisualRole::panel:
    case ControlVisualRole::card:
    case ControlVisualRole::popup:
    case ControlVisualRole::selection:
    case ControlVisualRole::progress:
    case ControlVisualRole::tool_tip:
    case ControlVisualRole::notice:
    case ControlVisualRole::badge:
    case ControlVisualRole::count: return false;
    }
    return false;
}

double text_minimum_for(ControlSurfaceState state, bool high_contrast) noexcept {
    // A disabled control's text is exempt (ContrastVerdict::exempt), in
    // every presentation.
    if (state == ControlSurfaceState::disabled) {
        return 0.0;
    }
    if (high_contrast) {
        return high_contrast_text_minimum;
    }
    return text_minimum;
}

ContrastRow measured_row(const ContrastRow& key, ContrastPair pair, const WorstPair& worst, double minimum) noexcept {
    ContrastRow row = key;
    row.pair = pair;
    row.foreground = worst.foreground;
    row.background = worst.background;
    row.ratio = worst.ratio;
    row.minimum = minimum;
    row.verdict = worst.ratio >= minimum ? ContrastVerdict::pass : ContrastVerdict::fail;
    return row;
}

// `row` as an exempt one (ContrastVerdict::exempt), its measurement kept.
ContrastRow exempt_row(ContrastRow row) noexcept {
    row.verdict = ContrastVerdict::exempt;
    return row;
}

ContrastRow unmeasured_row(const ContrastRow& key, ContrastPair pair, double minimum) noexcept {
    ContrastRow row = key;
    row.pair = pair;
    row.minimum = minimum;
    row.verdict = ContrastVerdict::not_measured;
    return row;
}

// The surface around a control in one presentation: the panel family's
// resting face over the window family's, over white paper. Returns false
// when either cannot be sampled.
bool sample_surround(const Theme& theme, bool high_contrast, bool dark, FaceSamples& surround) noexcept {
    FaceSamples paper{};
    paper.fill(Color::rgba(255, 255, 255));
    ControlVisualContext resting{};
    resting.high_contrast = high_contrast;
    resting.dark = dark;
    const ControlVisualRecipe& window = theme.resolve(ControlVisualRole::window, resting);
    FaceSamples backplane{};
    if (!sample_material(window.material, paper, backplane)) {
        return false;
    }
    const ControlVisualRecipe& panel = theme.resolve(ControlVisualRole::panel, resting);
    const bool sampled = sample_material(panel.material, backplane, surround);
    return sampled;
}

// Appends the rows of one family, state, selection and presentation.
void measure_recipe(const ControlVisualRecipe& recipe, const ContrastRow& key, bool surround_known,
                    const FaceSamples& surround, std::vector<ContrastRow>& rows) {
    const double text_floor = text_minimum_for(key.state, key.high_contrast);
    const bool disabled = key.state == ControlSurfaceState::disabled;
    const bool boundary = gates_boundary(key.family, key.state, key.selected);
    const bool focus = gates_focus(key.family, key.state);
    FaceSamples face{};
    const bool face_known = surround_known && sample_material(recipe.material, surround, face);
    if (!face_known) {
        if (disabled) {
            rows.push_back(exempt_row(unmeasured_row(key, ContrastPair::text, text_floor)));
            rows.push_back(exempt_row(unmeasured_row(key, ContrastPair::muted_text, text_floor)));
            return;
        }
        rows.push_back(unmeasured_row(key, ContrastPair::text, text_floor));
        rows.push_back(unmeasured_row(key, ContrastPair::muted_text, text_floor));
        rows.push_back(unmeasured_row(key, ContrastPair::glyph, non_text_minimum));
        if (boundary) {
            rows.push_back(unmeasured_row(key, ContrastPair::boundary, non_text_minimum));
        }
        if (focus) {
            rows.push_back(unmeasured_row(key, ContrastPair::focus_inner, non_text_minimum));
            rows.push_back(unmeasured_row(key, ContrastPair::focus_outer, non_text_minimum));
        }
        return;
    }
    if (disabled) {
        rows.push_back(exempt_row(measured_row(key, ContrastPair::text, worst_over(recipe.text, face), text_floor)));
        rows.push_back(
            exempt_row(measured_row(key, ContrastPair::muted_text, worst_over(recipe.muted_text, face), text_floor)));
        return;
    }
    rows.push_back(measured_row(key, ContrastPair::text, worst_over(recipe.text, face), text_floor));
    rows.push_back(measured_row(key, ContrastPair::muted_text, worst_over(recipe.muted_text, face), text_floor));
    rows.push_back(measured_row(key, ContrastPair::glyph, worst_over(recipe.glyph, face), non_text_minimum));
    if (boundary) {
        // A bevel (edges that differ, with its inner ring) is seen by its
        // strongest line, its shadow side: the boundary is the best of the
        // lines' worst pairs.
        EdgeColours edges{};
        edge_colours(recipe.material, edges);
        const stxlib::View<Color> edge_list = edges.view();
        const std::size_t edge_count = edge_list.count();
        WorstPair worst{};
        if (edge_count == 0U) {
            worst = worst_between(face, surround);
        }
        for (std::size_t index = 0U; index < edge_count; ++index) {
            const WorstPair pair = worst_over(edge_list[index], surround);
            if (index == 0U || pair.ratio > worst.ratio) {
                worst = pair;
            }
        }
        rows.push_back(measured_row(key, ContrastPair::boundary, worst, non_text_minimum));
    }
    if (focus) {
        // An authored outline lies outside the control, between the face
        // and the surround; the house ring is inset inside the face
        // (paint_focus_ring), so the face is on both its sides.
        const WorstPair inner = worst_over(recipe.focus_ring, face);
        const WorstPair outer =
            recipe.authored_focus_outline ? worst_over(recipe.focus_ring, surround) : inner;
        rows.push_back(measured_row(key, ContrastPair::focus_inner, inner, non_text_minimum));
        rows.push_back(measured_row(key, ContrastPair::focus_outer, outer, non_text_minimum));
    }
}

} // namespace

double relative_luminance(Color colour) noexcept {
    const double red = linear_channel(colour.red);
    const double green = linear_channel(colour.green);
    const double blue = linear_channel(colour.blue);
    const double luminance = 0.2126 * red + 0.7152 * green + 0.0722 * blue;
    return luminance;
}

double contrast_ratio(Color first, Color second) noexcept {
    const double first_luminance = relative_luminance(first);
    const double second_luminance = relative_luminance(second);
    const double lighter = std::max(first_luminance, second_luminance);
    const double darker = std::min(first_luminance, second_luminance);
    const double ratio = (lighter + 0.05) / (darker + 0.05);
    return ratio;
}

Color composite_over(Color top, Color ground, ContrastBlend blend) noexcept {
    const double coverage = static_cast<double>(top.alpha) / 255.0;
    const double red = blended_channel(top.red, ground.red, blend);
    const double green = blended_channel(top.green, ground.green, blend);
    const double blue = blended_channel(top.blue, ground.blue, blend);
    const Color result{
        channel_byte(red * coverage + static_cast<double>(ground.red) * (1.0 - coverage)),
        channel_byte(green * coverage + static_cast<double>(ground.green) * (1.0 - coverage)),
        channel_byte(blue * coverage + static_cast<double>(ground.blue) * (1.0 - coverage)),
        255U,
    };
    return result;
}

bool material_face_colour(const SurfaceMaterial& material, Color ground, Color& face) noexcept {
    FaceSamples flat{};
    flat.fill(ground);
    FaceSamples samples{};
    if (!sample_material(material, flat, samples)) {
        return false;
    }
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    for (const Color colour : samples) {
        red += static_cast<double>(colour.red);
        green += static_cast<double>(colour.green);
        blue += static_cast<double>(colour.blue);
    }
    const double count = static_cast<double>(samples.size());
    face = Color{channel_byte(red / count), channel_byte(green / count), channel_byte(blue / count), 255U};
    return true;
}

double text_contrast_minimum(bool high_contrast) noexcept {
    const double minimum = high_contrast ? high_contrast_text_minimum : text_minimum;
    return minimum;
}

bool worst_text_contrast(const SurfaceMaterial& material, Color ground, std::span<const Color> inks,
                         std::span<double> ratios) noexcept {
    if (inks.size() != ratios.size()) {
        return false;
    }
    FaceSamples flat{};
    flat.fill(ground);
    FaceSamples face{};
    if (!sample_material(material, flat, face)) {
        return false;
    }
    for (std::size_t index = 0U; index < inks.size(); ++index) {
        const WorstPair pair = worst_over(inks[index], face);
        ratios[index] = pair.ratio;
    }
    return true;
}

void measure_theme_contrast(const Theme& theme, std::vector<ContrastRow>& rows) {
    rows.clear();
    // The presentations: ordinary, dark (a derived dark variant only) and
    // high contrast.
    struct Presentation final {
        bool high_contrast{};
        bool dark{};
    };
    const stx::Array<Presentation, 3> presentations{
        Presentation{false, false}, Presentation{false, true}, Presentation{true, false}};
    const bool measures_dark = theme.definition().dark_variant != ThemeDarkVariant::none;
    const stx::Array<bool, 2> selections{false, true};
    for (const Presentation& presentation : presentations.view()) {
        if (presentation.dark && !measures_dark) {
            continue;
        }
        const bool high_contrast = presentation.high_contrast;
        FaceSamples surround{};
        const bool surround_known = sample_surround(theme, high_contrast, presentation.dark, surround);
        for (std::size_t family = 0U; family < control_visual_role_count; ++family) {
            for (std::size_t state = 0U; state < control_surface_state_count; ++state) {
                for (const bool selected : selections.view()) {
                    ContrastRow key{};
                    key.family = static_cast<ControlVisualRole>(family);
                    key.state = static_cast<ControlSurfaceState>(state);
                    key.selected = selected;
                    key.high_contrast = high_contrast;
                    key.dark = presentation.dark;
                    ControlVisualContext context{};
                    context.surface = key.state;
                    context.selected = selected;
                    context.high_contrast = high_contrast;
                    context.dark = presentation.dark;
                    const ControlVisualRecipe& recipe = theme.resolve(key.family, context);
                    measure_recipe(recipe, key, surround_known, surround, rows);
                }
            }
        }
    }
}

FillTextContrast measure_fill_text_contrast(const Theme& theme, ControlVisualContext presentation,
                                            ControlVisualRole family, Color text, const SurfaceMaterial& track,
                                            Color over_fill, const SurfaceMaterial& fill) {
    ContrastRow key{};
    key.family = family;
    key.state = presentation.surface;
    key.selected = presentation.selected;
    key.high_contrast = presentation.high_contrast;
    key.dark = presentation.dark;
    const double floor = presentation.high_contrast ? high_contrast_text_minimum : text_minimum;
    FillTextContrast result{};
    result.over_track = unmeasured_row(key, ContrastPair::text, floor);
    result.over_fill = unmeasured_row(key, ContrastPair::fill_text, floor);
    FaceSamples surround{};
    if (!sample_surround(theme, presentation.high_contrast, presentation.dark, surround)) {
        return result;
    }
    FaceSamples track_face{};
    if (!sample_material(track, surround, track_face)) {
        return result;
    }
    result.over_track = measured_row(key, ContrastPair::text, worst_over(text, track_face), floor);
    FaceSamples fill_face{};
    if (!sample_material(fill, track_face, fill_face)) {
        return result;
    }
    result.over_fill = measured_row(key, ContrastPair::fill_text, worst_over(over_fill, fill_face), floor);
    return result;
}

ContrastCounts count_contrast_verdicts(std::span<const ContrastRow> rows) noexcept {
    ContrastCounts counts{};
    for (const ContrastRow& row : rows) {
        if (row.verdict == ContrastVerdict::pass) {
            ++counts.passed;
        } else if (row.verdict == ContrastVerdict::fail) {
            ++counts.failed;
        } else if (row.verdict == ContrastVerdict::exempt) {
            ++counts.exempt;
        } else {
            ++counts.not_measured;
        }
    }
    return counts;
}

std::string_view contrast_pair_name(ContrastPair pair) noexcept {
    switch (pair) {
    case ContrastPair::text: return "text";
    case ContrastPair::muted_text: return "muted_text";
    case ContrastPair::glyph: return "glyph";
    case ContrastPair::boundary: return "boundary";
    case ContrastPair::focus_inner: return "focus_inner";
    case ContrastPair::focus_outer: return "focus_outer";
    case ContrastPair::fill_text: return "fill_text";
    }
    return "unknown";
}

std::string_view contrast_verdict_name(ContrastVerdict verdict) noexcept {
    switch (verdict) {
    case ContrastVerdict::pass: return "pass";
    case ContrastVerdict::fail: return "fail";
    case ContrastVerdict::not_measured: return "not_measured";
    case ContrastVerdict::exempt: return "exempt";
    }
    return "unknown";
}

std::string_view control_surface_state_name(ControlSurfaceState state) noexcept {
    switch (state) {
    case ControlSurfaceState::normal: return "normal";
    case ControlSurfaceState::hot: return "hot";
    case ControlSurfaceState::pressed: return "pressed";
    case ControlSurfaceState::pending: return "pending";
    case ControlSurfaceState::invalid: return "invalid";
    case ControlSurfaceState::disabled: return "disabled";
    case ControlSurfaceState::deactivated: return "deactivated";
    case ControlSurfaceState::count: return "count";
    }
    return "unknown";
}

} // namespace gui_forms::detail

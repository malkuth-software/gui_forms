// The theme rules' value functions (names, specificity, media conditions,
// declarations and the material they assemble), apart from their compiled
// form (src/core/engine/theme_rules/theme_rules.cpp, CompiledThemeRules):
// theme data below the engine (intended layer order, 2026-12-05).

#include "../../collections/array.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/typography/app_fonts/app_fonts.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"

#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/types/string/string.hpp"
#include "../../failure/proven_calls.hpp"
#include "../../failure/fail_fast.hpp"

#include <exception>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stxlib/optional.hpp>
#include <vector>
#include <utility>

namespace gui_forms {
namespace {

constexpr std::size_t maximum_style_class_length = 64U;

bool lowercase_letter(char character) noexcept {
    const bool letter = character >= 'a' && character <= 'z';
    return letter;
}

bool class_character(char character) noexcept {
    const bool digit = character >= '0' && character <= '9';
    const bool joiner = character == '-' || character == '_';
    return lowercase_letter(character) || digit || joiner;
}

} // namespace

std::string_view cascade_level_name(CascadeLevel level) noexcept {
    switch (level) {
    case CascadeLevel::built_in: return "built_in";
    case CascadeLevel::base_sheet: return "base_sheet";
    case CascadeLevel::user_theme: return "user_theme";
    case CascadeLevel::theme_sheet: return "theme_sheet";
    case CascadeLevel::class_rule: return "class_rule";
    case CascadeLevel::stable_id_rule: return "stable_id_rule";
    case CascadeLevel::inline_style: return "inline_style";
    case CascadeLevel::important_base_sheet: return "important_base_sheet";
    case CascadeLevel::important_user_theme: return "important_user_theme";
    case CascadeLevel::important_theme_sheet: return "important_theme_sheet";
    case CascadeLevel::forced_high_contrast: return "forced_high_contrast";
    case CascadeLevel::important_inline_style: return "important_inline_style";
    case CascadeLevel::count: return {};
    }
    return {};
}

std::string_view theme_layer_name(ThemeLayer layer) noexcept {
    switch (layer) {
    case ThemeLayer::built_in: return "built_in";
    case ThemeLayer::library_pack: return "library_pack";
    case ThemeLayer::project_theme: return "project_theme";
    case ThemeLayer::user_theme: return "user_theme";
    case ThemeLayer::inline_code: return "inline_code";
    case ThemeLayer::forced_high_contrast: return "forced_high_contrast";
    case ThemeLayer::fallback_theme: return "fallback_theme";
    case ThemeLayer::count:
    // A value outside the layers names none: the one fallback.
    default: break;
    }
    return {};
}

bool valid_style_class_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > maximum_style_class_length) {
        return false;
    }
    if (!lowercase_letter(name.front())) {
        return false;
    }
    for (const char character : name) {
        if (!class_character(character)) {
            return false;
        }
    }
    return true;
}

namespace {

// What one `:not()` argument counts, as a compound selector would.
RuleSpecificity exclusion_specificity(const RuleExclusion& exclusion) noexcept {
    RuleSpecificity result{};
    result.ids = exclusion.stable_id.empty() ? 0U : 1U;
    const std::size_t family = exclusion.family.empty() ? 0U : 1U;
    const std::size_t states = exclusion.states.size() + exclusion.custom_states.size();
    result.classes = static_cast<std::uint32_t>(exclusion.classes.size() + states + family);
    result.types = exclusion.control_type.empty() ? 0U : 1U;
    return result;
}

} // namespace

RuleSpecificity rule_specificity(const RuleSelector& selector) noexcept {
    RuleSpecificity result{};
    const std::uint32_t own_id = selector.stable_id.empty() ? 0U : 1U;
    const std::uint32_t item_id = selector.item_id.empty() ? 0U : 1U;
    result.ids = own_id + item_id;
    // Each class, each item class, each state and the family, as CSS
    // counts classes and pseudo-classes.
    const std::size_t family = selector.family.empty() ? 0U : 1U;
    const std::size_t classes = selector.classes.size() + selector.item_classes.size();
    const std::size_t states = selector.states.size() + selector.custom_states.size();
    result.classes = static_cast<std::uint32_t>(classes + states + family);
    // A surface selector counts as a type selector, as CSS's `window` would;
    // the part's name and role each as a pseudo-element.
    const bool typed = !selector.control_type.empty() || selector.surface != SurfaceKind::none;
    const std::uint32_t type = typed ? 1U : 0U;
    const std::uint32_t named = selector.part.empty() ? 0U : 1U;
    const std::uint32_t role = selector.role.present() ? 1U : 0U;
    result.types = type + named + role;
    // CSS: a `:not()` counts as its most specific argument. The selector's
    // exclusions are one `:not()`'s arguments (the lowering merges them).
    RuleSpecificity most{};
    for (const RuleExclusion& exclusion : selector.excluded) {
        const RuleSpecificity counted = exclusion_specificity(exclusion);
        if (most < counted) {
            most = counted;
        }
    }
    result.ids += most.ids;
    result.classes += most.classes;
    result.types += most.types;
    // Each ancestor compound counts as CSS counts every compound.
    for (const RuleAncestor& ancestor : selector.ancestors) {
        result.ids += ancestor.stable_id.empty() ? 0U : 1U;
        result.classes += static_cast<std::uint32_t>(ancestor.classes.size());
        result.types += ancestor.control_type.empty() ? 0U : 1U;
    }
    return result;
}

namespace {

// FNV-1a over a key's prefix and text, for the ancestor Bloom filter.
std::uint64_t ancestor_key_hash(std::string_view prefix, std::string_view key) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char character : prefix) {
        hash ^= static_cast<std::uint8_t>(character);
        hash *= 1099511628211ULL;
    }
    for (const char character : key) {
        hash ^= static_cast<std::uint8_t>(character);
        hash *= 1099511628211ULL;
    }
    return hash;
}

} // namespace

void AncestorBloom::add(std::string_view prefix, std::string_view key) noexcept {
    // Two bits a key, from the hash's two halves: 256 bits in 4 words.
    const std::uint64_t hash = ancestor_key_hash(prefix, key);
    const std::uint64_t first = hash & 255U;
    const std::uint64_t second = (hash >> 32U) & 255U;
    bits[first >> 6U] |= std::uint64_t{1} << (first & 63U);
    bits[second >> 6U] |= std::uint64_t{1} << (second & 63U);
}

bool AncestorBloom::holds(const AncestorBloom& needed) const noexcept {
    for (std::size_t word = 0U; word < bits.size(); ++word) {
        if ((bits[word] & needed.bits[word]) != needed.bits[word]) {
            return false;
        }
    }
    return true;
}

namespace {

bool resolution_bound_valid(const stxlib::Optional<double>& bound) noexcept {
    const double* const value = bound.value();
    if (value == nullptr) {
        return true;
    }
    const bool valid = std::isfinite(*value) && *value > 0.0;
    return valid;
}

bool feature_holds(const stxlib::Optional<bool>& wanted, bool fact) noexcept {
    const bool* const value = wanted.value();
    if (value == nullptr) {
        return true;
    }
    const bool holds = *value == fact;
    return holds;
}

} // namespace

bool media_condition_unconditional(const MediaCondition& condition) noexcept {
    const bool unconditional = condition.dark_scheme.absent() && condition.forced_colours.absent() &&
                               condition.reduced_motion.absent() && condition.minimum_resolution.absent() &&
                               condition.maximum_resolution.absent();
    return unconditional;
}

bool media_condition_valid(const MediaCondition& condition) noexcept {
    const bool valid =
        resolution_bound_valid(condition.minimum_resolution) && resolution_bound_valid(condition.maximum_resolution);
    return valid;
}

bool media_condition_holds(const MediaCondition& condition, const MediaFacts& facts) noexcept {
    if (!feature_holds(condition.dark_scheme, facts.dark_scheme)) {
        return false;
    }
    if (!feature_holds(condition.forced_colours, facts.forced_colours)) {
        return false;
    }
    if (!feature_holds(condition.reduced_motion, facts.reduced_motion)) {
        return false;
    }
    const double* const minimum = condition.minimum_resolution.value();
    const double* const maximum = condition.maximum_resolution.value();
    if (minimum != nullptr && facts.resolution < *minimum) {
        return false;
    }
    if (maximum != nullptr && facts.resolution > *maximum) {
        return false;
    }
    return true;
}

std::string_view rule_diagnostic_name(RuleDiagnosticKind kind) noexcept {
    switch (kind) {
    case RuleDiagnosticKind::needs_newer_engine: return "needs_newer_engine";
    case RuleDiagnosticKind::level_not_authored: return "level_not_authored";
    case RuleDiagnosticKind::selector_missing_level_field: return "selector_missing_level_field";
    case RuleDiagnosticKind::selector_invalid: return "selector_invalid";
    case RuleDiagnosticKind::unknown_primitive: return "unknown_primitive";
    case RuleDiagnosticKind::primitive_role_mismatch: return "primitive_role_mismatch";
    case RuleDiagnosticKind::primitive_over_budget: return "primitive_over_budget";
    case RuleDiagnosticKind::primitive_cost_unbounded: return "primitive_cost_unbounded";
    case RuleDiagnosticKind::primitive_value_not_a_name: return "primitive_value_not_a_name";
    case RuleDiagnosticKind::parameter_without_primitive: return "parameter_without_primitive";
    case RuleDiagnosticKind::unknown_parameter: return "unknown_parameter";
    case RuleDiagnosticKind::parameter_wrong_kind: return "parameter_wrong_kind";
    case RuleDiagnosticKind::parameter_not_finite: return "parameter_not_finite";
    case RuleDiagnosticKind::parameter_out_of_range: return "parameter_out_of_range";
    case RuleDiagnosticKind::duplicate_declaration: return "duplicate_declaration";
    case RuleDiagnosticKind::expression_invalid: return "expression_invalid";
    case RuleDiagnosticKind::expression_reads_colour: return "expression_reads_colour";
    case RuleDiagnosticKind::rule_empty: return "rule_empty";
    case RuleDiagnosticKind::backdrop_invalid: return "backdrop_invalid";
    case RuleDiagnosticKind::band_invalid: return "band_invalid";
    case RuleDiagnosticKind::transition_property_unknown: return "transition_property_unknown";
    case RuleDiagnosticKind::transition_property_not_animated: return "transition_property_not_animated";
    case RuleDiagnosticKind::transition_invalid: return "transition_invalid";
    case RuleDiagnosticKind::ambient_over_frame_cap: return "ambient_over_frame_cap";
    case RuleDiagnosticKind::ambient_invalid: return "ambient_invalid";
    case RuleDiagnosticKind::blend_invalid: return "blend_invalid";
    case RuleDiagnosticKind::font_invalid: return "font_invalid";
    case RuleDiagnosticKind::effect_invalid: return "effect_invalid";
    case RuleDiagnosticKind::effect_colour_invalid: return "effect_colour_invalid";
    case RuleDiagnosticKind::published_value_invalid: return "published_value_invalid";
    case RuleDiagnosticKind::material_field_invalid: return "material_field_invalid";
    case RuleDiagnosticKind::recipe_field_invalid: return "recipe_field_invalid";
    case RuleDiagnosticKind::recipe_field_on_part: return "recipe_field_on_part";
    case RuleDiagnosticKind::media_invalid: return "media_invalid";
    case RuleDiagnosticKind::scoped_property_invalid: return "scoped_property_invalid";
    case RuleDiagnosticKind::user_opacity_raised: return "user_opacity_raised";
    case RuleDiagnosticKind::style_value_invalid: return "style_value_invalid";
    }
    return {};
}

// -- material fields (EC1) ----------------------------------------------------------

namespace {

constexpr stx::Array<std::string_view, material_field_count> material_field_names{
    "background_colour",
    "fills",
    "fill_blend_modes",
    "fill_positions",
    "fill_sizes",
    "fill_repeats",
    "shadows",
    "glows",
    "glow_placements",
    "border_top_style",
    "border_top_width",
    "border_top_colour",
    "border_right_style",
    "border_right_width",
    "border_right_colour",
    "border_bottom_style",
    "border_bottom_width",
    "border_bottom_colour",
    "border_left_style",
    "border_left_width",
    "border_left_colour",
    "border_image",
    "keylines",
    "corner_top_left",
    "corner_top_right",
    "corner_bottom_right",
    "corner_bottom_left",
    "colour_filter",
    "drop_shadow",
    "filter_blur",
    "finish",
    "mask",
    "reflection",
    "seat",
    "gradient_dither",
    "transform",
    "clip_path",
    "mask_modes",
    "mask_composites",
    "mask_positions",
    "mask_sizes",
    "mask_repeats",
    "gradient_stucco",
    "rim_relief",
    "rim_shade",
    "rim_light",
    "overlay_image"};

// The edge fields: four edges of three fields each, from border_top_style.
constexpr std::size_t first_edge_field = static_cast<std::size_t>(MaterialField::border_top_style);
constexpr std::size_t edge_field_count = 12U;
static_assert(static_cast<std::size_t>(MaterialField::border_left_colour) == first_edge_field + edge_field_count - 1U,
              "the edge fields are contiguous: style, width, color per edge");

// The corner fields, in CSS's order: top-left, top-right, bottom-right,
// bottom-left.
constexpr std::size_t first_corner_field = static_cast<std::size_t>(MaterialField::corner_top_left);
constexpr std::size_t corner_field_count = 4U;
static_assert(static_cast<std::size_t>(MaterialField::corner_bottom_left) ==
                  first_corner_field + corner_field_count - 1U,
              "the corner fields are contiguous, in CSS's order");

} // namespace

ColourPosition material_field_colour_position(MaterialField field) noexcept {
    switch (field) {
    case MaterialField::background_colour:
    case MaterialField::fills: return ColourPosition::fill;
    case MaterialField::border_top_colour:
    case MaterialField::border_right_colour:
    case MaterialField::border_bottom_colour:
    case MaterialField::border_left_colour:
    case MaterialField::keylines: return ColourPosition::edge;
    case MaterialField::fill_blend_modes:
    case MaterialField::fill_positions:
    case MaterialField::fill_sizes:
    case MaterialField::fill_repeats:
    case MaterialField::shadows:
    case MaterialField::glows:
    case MaterialField::glow_placements:
    case MaterialField::border_top_style:
    case MaterialField::border_top_width:
    case MaterialField::border_right_style:
    case MaterialField::border_right_width:
    case MaterialField::border_bottom_style:
    case MaterialField::border_bottom_width:
    case MaterialField::border_left_style:
    case MaterialField::border_left_width:
    case MaterialField::border_image:
    case MaterialField::corner_top_left:
    case MaterialField::corner_top_right:
    case MaterialField::corner_bottom_right:
    case MaterialField::corner_bottom_left:
    case MaterialField::colour_filter:
    case MaterialField::drop_shadow:
    case MaterialField::filter_blur:
    case MaterialField::finish:
    case MaterialField::mask:
    case MaterialField::reflection:
    case MaterialField::seat:
    case MaterialField::gradient_dither:
    case MaterialField::transform:
    case MaterialField::clip_path:
    case MaterialField::mask_modes:
    case MaterialField::mask_composites:
    case MaterialField::mask_positions:
    case MaterialField::mask_sizes:
    case MaterialField::mask_repeats:
    case MaterialField::gradient_stucco:
    case MaterialField::rim_relief:
    case MaterialField::rim_shade:
    case MaterialField::rim_light:
    case MaterialField::overlay_image:
    case MaterialField::count:
    default: return ColourPosition::none;
    }
}

std::string_view material_field_name(MaterialField field) noexcept {
    const std::size_t position = static_cast<std::size_t>(field);
    if (position >= material_field_names.size()) {
        return {};
    }
    return *(material_field_names.begin() + static_cast<std::ptrdiff_t>(position));
}

namespace {

double resolved_corner(double value, bool relative, double shorter_side) noexcept {
    const double resolved = relative ? value * shorter_side : value;
    return resolved;
}

// Writes `declaration`'s field into `material`, replacing what was there.
// The fill, edge and corner fields are composed together, not written
// here (compose_fills, assemble_edges, compose_corners).
void apply_material_declaration(const MaterialDeclaration& declaration, SurfaceMaterial& material) {
    switch (declaration.field) {
    case MaterialField::shadows: material.shadows = declaration.shadows; return;
    case MaterialField::glows: material.glows = declaration.glows; return;
    case MaterialField::glow_placements: {
        // Over the glows already in place (assemble_material writes the
        // glows first).
        const std::vector<MaterialGlowPlacement>& placements = declaration.glow_placements;
        if (placements.empty()) {
            return;
        }
        for (std::size_t glow = 0U; glow < material.glows.size(); ++glow) {
            material.glows[glow].placement = placements[glow % placements.size()];
        }
        return;
    }
    case MaterialField::keylines: material.keylines = declaration.keylines; return;
    case MaterialField::colour_filter: material.colour_filter = declaration.colour_filter; return;
    case MaterialField::drop_shadow: material.drop_shadow = declaration.drop_shadow; return;
    case MaterialField::filter_blur: material.filter_blur = declaration.number; return;
    case MaterialField::finish: material.finish = declaration.number; return;
    case MaterialField::mask: {
        // The layers as written, read by alpha and added; their longhands
        // and authored gradients follow (compose_masks).
        material.masks.clear();
        material.masks.reserve(declaration.masks.size());
        for (const MaterialFillLayer& source : declaration.masks) {
            material.masks.push_back(MaterialMaskLayer{.source = source});
        }
        return;
    }
    case MaterialField::reflection: material.reflection = declaration.reflection; return;
    // Appended after the other fields (assemble_material).
    case MaterialField::seat: return;
    case MaterialField::gradient_dither: material.dither = declaration.dither; return;
    case MaterialField::gradient_stucco: material.stucco = declaration.number; return;
    case MaterialField::rim_relief: {
        // The relief's mode, band and strength replace the floor's; its
        // colours, longhands of their own, are kept from the floor's relief
        // and written after it (rim_shade, rim_light).
        if (!declaration.rim_relief.has_value()) {
            material.rim_relief.reset();
            return;
        }
        MaterialRimRelief relief = *declaration.rim_relief;
        relief.shade.reset();
        relief.light.reset();
        if (material.rim_relief.has_value()) {
            relief.shade = (*material.rim_relief).shade;
            relief.light = (*material.rim_relief).light;
        }
        material.rim_relief = relief;
        return;
    }
    // A rim colour colours a relief in place; without one it draws nothing.
    case MaterialField::rim_shade:
        if (material.rim_relief.has_value()) {
            (*material.rim_relief).shade = declaration.colour;
        }
        return;
    case MaterialField::rim_light:
        if (material.rim_relief.has_value()) {
            (*material.rim_relief).light = declaration.colour;
        }
        return;
    case MaterialField::transform: material.transform = declaration.transform; return;
    case MaterialField::clip_path: material.clip_path = declaration.clip_path; return;
    case MaterialField::border_top_style:
    case MaterialField::border_top_width:
    case MaterialField::border_top_colour:
    case MaterialField::border_right_style:
    case MaterialField::border_right_width:
    case MaterialField::border_right_colour:
    case MaterialField::border_bottom_style:
    case MaterialField::border_bottom_width:
    case MaterialField::border_bottom_colour:
    case MaterialField::border_left_style:
    case MaterialField::border_left_width:
    case MaterialField::border_left_colour:
    case MaterialField::background_colour:
    case MaterialField::fills:
    case MaterialField::fill_blend_modes:
    case MaterialField::fill_positions:
    case MaterialField::fill_sizes:
    case MaterialField::fill_repeats:
    case MaterialField::border_image:
    case MaterialField::corner_top_left:
    case MaterialField::corner_top_right:
    case MaterialField::corner_bottom_right:
    case MaterialField::corner_bottom_left:
    case MaterialField::mask_modes:
    case MaterialField::mask_composites:
    case MaterialField::mask_positions:
    case MaterialField::mask_sizes:
    case MaterialField::mask_repeats:
    // Placed for the part's box when the material is assembled
    // (compose_overlay).
    case MaterialField::overlay_image:
    case MaterialField::count: return;
    // A value outside the enumeration names no field: nothing is written,
    // as for the composed fields above.
    default: return;
    }
}

bool fill_field(MaterialField field) noexcept {
    const bool colour_or_layers = field == MaterialField::background_colour || field == MaterialField::fills ||
                                  field == MaterialField::fill_blend_modes;
    const bool placement = field == MaterialField::fill_positions || field == MaterialField::fill_sizes ||
                           field == MaterialField::fill_repeats;
    return colour_or_layers || placement;
}

bool corner_field(MaterialField field) noexcept {
    const std::size_t position = static_cast<std::size_t>(field);
    const bool corner = position >= first_corner_field && position < first_corner_field + corner_field_count;
    return corner;
}

// The declaration of `field` among `fields` that sets a value, or null
// (none, or an `initial` one: the floor's value).
const MaterialDeclaration* set_field(const std::array<const MaterialDeclaration*, material_field_count>& fields,
                                     MaterialField field) noexcept {
    const MaterialDeclaration* const declaration = fields[static_cast<std::size_t>(field)];
    if (declaration == nullptr || (*declaration).initial) {
        return nullptr;
    }
    return declaration;
}
const MaterialDeclaration* set_field(std::array<const MaterialDeclaration*, material_field_count>&& fields,
                                     MaterialField field) = delete;

// The fills composed from the colour layer and the image layers, each the
// declared one, else the floor's: its bottom layer when solid is its
// colour, its others its image layers.
// An image size's length along a side of `side` logical units.
double sized_length(BoxLength length, double side) noexcept {
    const double resolved = length.fraction * side + length.units;
    return resolved;
}

// Sizes image fill `layer` by `size` for `box`, keeping its proportions:
// its image_scale becomes the source pixels per logical unit of the size.
void size_image(const MaterialImageSize& size, Size box, MaterialFillLayer& layer) noexcept {
    const Size pixels = layer.image_pixel_size;
    switch (size.sizing) {
    case MaterialImageSizing::natural: return; // The image's own size: nothing to change.
    case MaterialImageSizing::stretch: layer.image_mode = MaterialImageMode::stretch; return;
    case MaterialImageSizing::width:
        layer.image_scale = pixels.width / sized_length(size.length, box.width);
        break;
    case MaterialImageSizing::height:
        layer.image_scale = pixels.height / sized_length(size.length, box.height);
        break;
    case MaterialImageSizing::cover:
    case MaterialImageSizing::contain: {
        // The factor from the image's own size, its layer's scale as
        // written, to the box's along each side.
        const double across = box.width * layer.image_scale / pixels.width;
        const double down = box.height * layer.image_scale / pixels.height;
        const bool cover = size.sizing == MaterialImageSizing::cover;
        const double factor = cover ? std::max(across, down) : std::min(across, down);
        layer.image_scale = layer.image_scale / factor;
        break;
    }
    // A value outside the enumeration sizes nothing: the scale as written.
    default: break;
    }
    // A sized image is tiled, unless repetition then makes it single.
    if (layer.image_mode == MaterialImageMode::stretch) {
        layer.image_mode = MaterialImageMode::tile;
    }
}

// The image mode a written repetition gives a tiled image.
MaterialImageMode repeated_image_mode(const MaterialImageRepeat repeat) noexcept {
    switch (repeat) {
    case MaterialImageRepeat::repeat: return MaterialImageMode::tile;
    case MaterialImageRepeat::no_repeat: return MaterialImageMode::single;
    case MaterialImageRepeat::mirror: return MaterialImageMode::mirror;
    case MaterialImageRepeat::extend: return MaterialImageMode::extend;
    }
    // A value outside the enumeration tiles, as `repeat` does.
    return MaterialImageMode::tile;
}

// Places image fill `layer`, `from_top` layers from the top of its list,
// by the declared sizes, repetitions and positions, each list in CSS's
// order (the top layer's first) and repeated over the layers. A gradient
// or a nine-patch is not placed.
void place_image_layer(const MaterialDeclaration* sizes, const MaterialDeclaration* repeats,
                       const MaterialDeclaration* positions, std::size_t from_top, Size box,
                       MaterialFillLayer& layer) noexcept {
    if (layer.kind != MaterialFillKind::image || layer.image_mode == MaterialImageMode::nine_patch) {
        return;
    }
    if (sizes != nullptr && !(*sizes).image_sizes.empty()) {
        const std::vector<MaterialImageSize>& written = (*sizes).image_sizes;
        size_image(written[from_top % written.size()], box, layer);
    }
    const bool tiled = layer.image_mode == MaterialImageMode::tile || layer.image_mode == MaterialImageMode::single ||
                       layer.image_mode == MaterialImageMode::mirror || layer.image_mode == MaterialImageMode::extend;
    if (repeats != nullptr && !(*repeats).image_repeats.empty() && tiled) {
        const std::vector<MaterialImageRepeat>& written = (*repeats).image_repeats;
        layer.image_mode = repeated_image_mode(written[from_top % written.size()]);
    }
    if (positions != nullptr && !(*positions).image_positions.empty()) {
        const std::vector<MaterialImagePosition>& written = (*positions).image_positions;
        const MaterialImagePosition& position = written[from_top % written.size()];
        layer.image_anchor = Point{position.across.fraction, position.down.fraction};
        layer.image_offset = Point{position.across.units, position.down.units};
    }
}

// Places the image fills among `material`'s image layers, from
// `images_first` up (place_image_layer).
void place_images(const MaterialDeclaration* sizes, const MaterialDeclaration* repeats,
                  const MaterialDeclaration* positions, std::size_t images_first, Size box,
                  SurfaceMaterial& material) noexcept {
    const std::size_t image_count = material.fills.size() - images_first;
    for (std::size_t from_top = 0U; from_top < image_count; ++from_top) {
        MaterialFillLayer& layer = material.fills[material.fills.size() - 1U - from_top];
        place_image_layer(sizes, repeats, positions, from_top, box, layer);
    }
}

// The overlay image `declaration` sets (MaterialField::overlay_image),
// placed for `box`: its one layer sized as a background layer's is
// (size_image) and anchored by its position, with its blend; none for
// `none`. The anchor stays a fraction of the room the box leaves, so only
// a size that reads the box (cover, contain, a percentage) depends on it.
// A scale that is not a number (from a size the admission refuses) stays
// so, and the material that holds it is not valid.
std::optional<MaterialOverlay> placed_overlay(const MaterialDeclaration& declaration, Size box) noexcept {
    if (declaration.fills.empty()) {
        return std::nullopt;
    }
    // Only the image's fields, which size_image reads and writes: copying the
    // whole layer would copy its gradient stops, an allocation this noexcept
    // function cannot make.
    const MaterialFillLayer& declared = declaration.fills.front();
    MaterialFillLayer layer{};
    layer.image = declared.image;
    layer.image_pixel_size = declared.image_pixel_size;
    layer.image_scale = declared.image_scale;
    layer.image_mode = declared.image_mode;
    if (!declaration.image_sizes.empty()) {
        size_image(declaration.image_sizes.front(), box, layer);
    }
    MaterialOverlay overlay{};
    overlay.image = layer.image;
    overlay.image_pixel_size = layer.image_pixel_size;
    // Held within an image fill's scales (1/8 to 8), so that `cover` on a
    // small part or `contain` on a huge one never makes the face's
    // material invalid: at 8 the image still covers any box it would need
    // more for, and the overlay is ornament, never a reason to refuse it.
    overlay.image_scale = std::clamp(layer.image_scale, 0.125, 8.0);
    overlay.stretch = layer.image_mode == MaterialImageMode::stretch;
    if (!declaration.image_positions.empty()) {
        const MaterialImagePosition& position = declaration.image_positions.front();
        overlay.image_anchor = Point{position.across.fraction, position.down.fraction};
        overlay.image_offset = Point{position.across.units, position.down.units};
    }
    if (!declaration.blend_modes.empty()) {
        overlay.blend = declaration.blend_modes.front();
    }
    return overlay;
}

// The overlay as declared, else the floor's, already in `material`.
void compose_overlay(const std::array<const MaterialDeclaration*, material_field_count>& fields, Size box,
                     SurfaceMaterial& material) noexcept {
    const MaterialDeclaration* const declared = set_field(fields, MaterialField::overlay_image);
    if (declared == nullptr) {
        return;
    }
    material.overlay = placed_overlay(*declared, box);
}

// The mask's layers (E9.6) as declared or the floor's, already in
// `material`: the declared layers' authored gradients resolved for `box`,
// then each layer's mode, composite, size, repetition and position from
// the declared longhands, each list in CSS's order (the top layer's first)
// and repeated over the layers.
void compose_masks(const std::array<const MaterialDeclaration*, material_field_count>& fields, Size box,
                   SurfaceMaterial& material) {
    const MaterialDeclaration* const layers = set_field(fields, MaterialField::mask);
    if (layers != nullptr) {
        const std::vector<AuthoredGradient>& gradients = (*layers).gradients;
        const std::size_t resolved = std::min(gradients.size(), material.masks.size());
        for (std::size_t layer = 0U; layer < resolved; ++layer) {
            if (gradients[layer].kind == MaterialFillKind::solid) {
                continue;
            }
            resolve_authored_gradient(gradients[layer], box, material.masks[layer].source);
        }
    }
    const MaterialDeclaration* const modes = set_field(fields, MaterialField::mask_modes);
    const MaterialDeclaration* const composites = set_field(fields, MaterialField::mask_composites);
    const MaterialDeclaration* const sizes = set_field(fields, MaterialField::mask_sizes);
    const MaterialDeclaration* const repeats = set_field(fields, MaterialField::mask_repeats);
    const MaterialDeclaration* const positions = set_field(fields, MaterialField::mask_positions);
    const std::size_t count = material.masks.size();
    for (std::size_t from_top = 0U; from_top < count; ++from_top) {
        MaterialMaskLayer& layer = material.masks[count - 1U - from_top];
        if (modes != nullptr && !(*modes).mask_modes.empty()) {
            const std::vector<MaterialMaskMode>& written = (*modes).mask_modes;
            layer.mode = written[from_top % written.size()];
        }
        if (composites != nullptr && !(*composites).mask_composites.empty()) {
            const std::vector<MaterialMaskComposite>& written = (*composites).mask_composites;
            layer.composite = written[from_top % written.size()];
        }
        place_image_layer(sizes, repeats, positions, from_top, box, layer.source);
    }
}

void compose_fills(const SurfaceMaterial& floor,
                   const std::array<const MaterialDeclaration*, material_field_count>& fields, Size box,
                   SurfaceMaterial& material) {
    const MaterialDeclaration* const colour = set_field(fields, MaterialField::background_colour);
    const MaterialDeclaration* const images = set_field(fields, MaterialField::fills);
    const MaterialDeclaration* const blends = set_field(fields, MaterialField::fill_blend_modes);
    const bool floor_colour = !floor.fills.empty() && floor.fills.front().kind == MaterialFillKind::solid;
    const std::size_t floor_images_first = floor_colour ? 1U : 0U;
    material.fills.clear();
    if (colour != nullptr) {
        if ((*colour).colour.alpha != 0U) {
            material.fills.push_back(MaterialFillLayer::solid((*colour).colour));
        }
    } else if (floor_colour) {
        material.fills.push_back(floor.fills.front());
    }
    const std::size_t images_first = material.fills.size();
    if (images != nullptr) {
        material.fills.insert(material.fills.end(), (*images).fills.begin(), (*images).fills.end());
        const std::vector<AuthoredGradient>& gradients = (*images).gradients;
        for (std::size_t layer = 0U; layer < gradients.size(); ++layer) {
            if (gradients[layer].kind == MaterialFillKind::solid) {
                continue;
            }
            resolve_authored_gradient(gradients[layer], box, material.fills[images_first + layer]);
        }
    } else {
        const std::vector<MaterialFillLayer>::const_iterator first =
            floor.fills.begin() + static_cast<std::ptrdiff_t>(floor_images_first);
        material.fills.insert(material.fills.end(), first, floor.fills.end());
    }
    if (blends != nullptr) {
        // The modes are in CSS's order, the top layer's first; the layers
        // bottom first.
        const std::vector<MaterialBlendMode>& modes = (*blends).blend_modes;
        const std::size_t image_count = material.fills.size() - images_first;
        for (std::size_t from_top = 0U; from_top < image_count; ++from_top) {
            MaterialFillLayer& layer = material.fills[material.fills.size() - 1U - from_top];
            layer.blend = modes.empty() ? MaterialBlendMode::normal : modes[from_top % modes.size()];
        }
    }
    const MaterialDeclaration* const sizes = set_field(fields, MaterialField::fill_sizes);
    const MaterialDeclaration* const repeats = set_field(fields, MaterialField::fill_repeats);
    const MaterialDeclaration* const positions = set_field(fields, MaterialField::fill_positions);
    if (sizes != nullptr || repeats != nullptr || positions != nullptr) {
        place_images(sizes, repeats, positions, images_first, box, material);
    }
    if (material.fills.empty()) {
        material.fills.push_back(MaterialFillLayer::solid(Color::rgba(0, 0, 0, 0)));
    }
}

// One corner of the floor: its corner_radii's, else its corner_radius.
double floor_corner(const SurfaceMaterial& floor, std::size_t corner) noexcept {
    if (floor.corner_radii.absent()) {
        return floor.corner_radius;
    }
    const MaterialCornerRadii& radii = (*floor.corner_radii.value());
    const std::array<double, corner_field_count> corners{radii.top_left, radii.top_right, radii.bottom_right,
                                                         radii.bottom_left};
    return corners[corner];
}

// The corners, each the declared one (a relative one resolved against
// `shorter_side`), else the floor's; one corner_radius when the four are
// equal.
void compose_corners(const SurfaceMaterial& floor,
                     const std::array<const MaterialDeclaration*, material_field_count>& fields,
                     double shorter_side, SurfaceMaterial& material) {
    std::array<double, corner_field_count> corners{};
    for (std::size_t corner = 0U; corner < corners.size(); ++corner) {
        const MaterialDeclaration* const declaration = fields[first_corner_field + corner];
        if (declaration == nullptr || (*declaration).initial) {
            corners[corner] = floor_corner(floor, corner);
            continue;
        }
        corners[corner] = resolved_corner((*declaration).number, (*declaration).relative, shorter_side);
    }
    const double smallest = *std::min_element(corners.begin(), corners.end());
    material.corner_radius = smallest;
    const bool uniform = corners[0] == corners[1] && corners[0] == corners[2] && corners[0] == corners[3];
    if (uniform) {
        material.corner_radii.reset();
        return;
    }
    material.corner_radii.set(MaterialCornerRadii{corners[0], corners[1], corners[2], corners[3]});
}

bool edge_field(MaterialField field) noexcept {
    const std::size_t position = static_cast<std::size_t>(field);
    const bool edge = position >= first_edge_field && position < first_edge_field + edge_field_count;
    return edge;
}

// An edge as it is assembled: whether it is drawn, and its line.
struct AssembledEdge final {
    bool drawn{};
    MaterialBorder border{};
    MaterialEdgeLines lines{MaterialEdgeLines::single};
};

// Writes an edge field's value into `edge`: a style (none stops the edge
// being drawn), a width or a colour.
void apply_edge_declaration(const MaterialDeclaration& declaration, AssembledEdge& edge) {
    const std::size_t part = (static_cast<std::size_t>(declaration.field) - first_edge_field) % 3U;
    if (part == 0U) {
        edge.drawn = declaration.border_style.present();
        if (declaration.border_style.present()) {
            edge.border.style = *declaration.border_style.value();
        }
        edge.lines = declaration.edge_lines;
        return;
    }
    if (part == 1U) {
        edge.border.width = declaration.number;
        return;
    }
    edge.border.color = declaration.colour;
}

// The edge as a material draws it: none when it is not drawn or has no
// width.
stxlib::Optional<MaterialBorder> drawn_edge(const AssembledEdge& edge) {
    if (!edge.drawn || edge.border.width == 0.0) {
        return stxlib::Optional<MaterialBorder>::none();
    }
    return stxlib::Optional<MaterialBorder>::of(edge.border);
}

// A colour with each channel halved, rounded down: a groove's or ridge's
// shaded half.
Color edge_shade(Color colour) noexcept {
    const Color shade{static_cast<std::uint8_t>(colour.red / 2U), static_cast<std::uint8_t>(colour.green / 2U),
                      static_cast<std::uint8_t>(colour.blue / 2U), colour.alpha};
    return shade;
}

// Appends edge `edge`'s two lines (MaterialEdgeLines) for `border` to
// `keylines`, the outer first.
void append_edge_lines(MaterialEdge edge, const MaterialBorder& border, MaterialEdgeLines lines,
                       std::vector<MaterialKeyline>& keylines) {
    const double width = border.width;
    MaterialKeyline outer{};
    outer.edge = edge;
    outer.color = border.color;
    MaterialKeyline inner = outer;
    if (lines == MaterialEdgeLines::double_line) {
        outer.width = width / 3.0;
        inner.width = width / 3.0;
        inner.inset = width * 2.0 / 3.0;
    } else {
        outer.width = width / 2.0;
        inner.width = width / 2.0;
        inner.inset = width / 2.0;
        const bool lit_side = edge == MaterialEdge::bottom || edge == MaterialEdge::right;
        // A groove's outer half is shaded on the top and left; a ridge's on
        // the bottom and right.
        const bool outer_shaded = (lines == MaterialEdgeLines::groove) != lit_side;
        if (outer_shaded) {
            outer.color = edge_shade(border.color);
        } else {
            inner.color = edge_shade(border.color);
        }
    }
    keylines.push_back(outer);
    keylines.push_back(inner);
}

// Each edge from the floor's, then its declared fields; into `material`,
// as one uniform border when the four are equal, and an edge of two lines
// as its keylines.
void assemble_edges(const SurfaceMaterial& floor,
                    const std::array<const MaterialDeclaration*, material_field_count>& fields,
                    SurfaceMaterial& material) {
    const bool single = !floor.border_edges.empty();
    const std::array<const stxlib::Optional<MaterialBorder>*, 4> floor_edges{
        single ? &floor.border_edges.top : &floor.border, single ? &floor.border_edges.right : &floor.border,
        single ? &floor.border_edges.bottom : &floor.border, single ? &floor.border_edges.left : &floor.border};
    stx::Array<stxlib::Optional<MaterialBorder>, 4> drawn{};
    std::size_t next_drawn_position = 0;
    for (stxlib::Optional<MaterialBorder>& drawn_item : drawn.mutable_view()) {
        const std::size_t edge_index = next_drawn_position;
        ++next_drawn_position;
        const stxlib::Optional<MaterialBorder>& base = *floor_edges[edge_index];
        AssembledEdge edge{};
        edge.drawn = base.present();
        if (base.present()) {
            edge.border = *base.value();
        }
        for (std::size_t part = 0U; part < 3U; ++part) {
            const MaterialDeclaration* const declaration = fields[first_edge_field + 3U * edge_index + part];
            if (declaration != nullptr && !(*declaration).initial) {
                apply_edge_declaration(*declaration, edge);
            }
        }
        drawn_item = drawn_edge(edge);
        if (drawn_item.absent() || edge.lines == MaterialEdgeLines::single) {
            continue;
        }
        append_edge_lines(static_cast<MaterialEdge>(edge_index), *drawn_item.value(), edge.lines,
                          material.keylines);
        drawn_item.reset();
    }
    const bool uniform = drawn.at<0>() == drawn.at<1>() && drawn.at<0>() == drawn.at<2>() && drawn.at<0>() == drawn.at<3>();
    if (uniform) {
        material.border = drawn.at<0>();
        material.border_edges = MaterialBorderEdges{};
        return;
    }
    material.border.reset();
    material.border_edges.top = drawn.at<0>();
    material.border_edges.right = drawn.at<1>();
    material.border_edges.bottom = drawn.at<2>();
    material.border_edges.left = drawn.at<3>();
}

// The box an authored gradient is resolved for when it is checked: a part's
// own box may still refuse its assembly.
constexpr Size sample_box{100.0, 100.0};

// A position the image fills admit: anchors within [0, 1], offsets of at
// most 4096 logical units (valid_surface_material's bounds).
bool image_position_admitted(const MaterialImagePosition& position) noexcept {
    const stx::Array<BoxLength, 2> axes{position.across, position.down};
    for (const BoxLength axis : axes.view()) {
        const bool anchored = std::isfinite(axis.fraction) && axis.fraction >= 0.0 && axis.fraction <= 1.0;
        const bool offset = std::isfinite(axis.units) && std::abs(axis.units) <= 4096.0;
        if (!anchored || !offset) {
            return false;
        }
    }
    return true;
}

// A size of finite parts, a side's not negative and not zero for every box.
// The image scale it makes is checked with the assembled material.
bool image_size_admitted(const MaterialImageSize& size) noexcept {
    const bool sided = size.sizing == MaterialImageSizing::width || size.sizing == MaterialImageSizing::height;
    const BoxLength length = size.length;
    if (!sided) {
        const bool known = size.sizing == MaterialImageSizing::natural || size.sizing == MaterialImageSizing::cover ||
                           size.sizing == MaterialImageSizing::contain || size.sizing == MaterialImageSizing::stretch;
        return known && length == BoxLength{};
    }
    const bool finite_parts = std::isfinite(length.fraction) && std::isfinite(length.units);
    const bool positive = length.fraction >= 0.0 && length.units >= 0.0 && (length.fraction > 0.0 || length.units > 0.0);
    return finite_parts && positive;
}

} // namespace

// Whether `declaration`, alone over the default material, is a material:
// an edge field over a drawn default edge, a relative corner as a fraction
// of a unit side, an authored gradient resolved for sample_box.
bool material_declaration_admitted(const MaterialDeclaration& declaration) {
    SurfaceMaterial checked{};
    if (declaration.initial || declaration.field == MaterialField::background_colour) {
        return true;
    }
    if (declaration.field == MaterialField::border_image) {
        if (!declaration.border_image) {
            return true;
        }
        if ((*declaration.border_image).image_mode != MaterialImageMode::nine_patch) {
            return false;
        }
        checked.fills = {*declaration.border_image};
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    if (declaration.field == MaterialField::fill_positions || declaration.field == MaterialField::mask_positions) {
        for (const MaterialImagePosition& position : declaration.image_positions) {
            if (!image_position_admitted(position)) {
                return false;
            }
        }
        return true;
    }
    if (declaration.field == MaterialField::fill_sizes || declaration.field == MaterialField::mask_sizes) {
        for (const MaterialImageSize& size : declaration.image_sizes) {
            if (!image_size_admitted(size)) {
                return false;
            }
        }
        return true;
    }
    if (declaration.field == MaterialField::fill_repeats || declaration.field == MaterialField::mask_repeats) {
        for (const MaterialImageRepeat repeat : declaration.image_repeats) {
            if (static_cast<std::uint8_t>(repeat) > static_cast<std::uint8_t>(MaterialImageRepeat::extend)) {
                return false;
            }
        }
        return true;
    }
    if (declaration.field == MaterialField::overlay_image) {
        // None, or one image layer with at most one position, size and
        // blend, which the assembled material admits for a sample box.
        if (declaration.fills.empty()) {
            return true;
        }
        const bool single = declaration.fills.size() == 1U && declaration.image_positions.size() <= 1U &&
                            declaration.image_sizes.size() <= 1U && declaration.blend_modes.size() <= 1U;
        if (!single || declaration.fills.front().kind != MaterialFillKind::image) {
            return false;
        }
        for (const MaterialImagePosition& position : declaration.image_positions) {
            if (!image_position_admitted(position)) {
                return false;
            }
        }
        for (const MaterialImageSize& size : declaration.image_sizes) {
            if (!image_size_admitted(size)) {
                return false;
            }
        }
        checked.overlay = placed_overlay(declaration, sample_box);
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    if (declaration.field == MaterialField::fill_blend_modes) {
        for (const MaterialBlendMode mode : declaration.blend_modes) {
            if (static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(material_blend_mode_last)) {
                return false;
            }
        }
        return true;
    }
    if (corner_field(declaration.field)) {
        checked.corner_radius = declaration.number;
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    if (declaration.field == MaterialField::fills) {
        if (declaration.fills.empty()) {
            return true;
        }
        const std::vector<AuthoredGradient>& gradients = declaration.gradients;
        if (!gradients.empty() && gradients.size() != declaration.fills.size()) {
            return false;
        }
        checked.fills = declaration.fills;
        for (std::size_t layer = 0U; layer < gradients.size(); ++layer) {
            if (gradients[layer].kind == MaterialFillKind::solid) {
                continue;
            }
            if (!valid_authored_gradient(gradients[layer])) {
                return false;
            }
            resolve_authored_gradient(gradients[layer], sample_box, checked.fills[layer]);
        }
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    if (declaration.field == MaterialField::mask) {
        const std::vector<AuthoredGradient>& gradients = declaration.gradients;
        if (!gradients.empty() && gradients.size() != declaration.masks.size()) {
            return false;
        }
        if (declaration.masks.size() > SurfaceMaterial::maximum_mask_layers) {
            return false;
        }
        for (const MaterialFillLayer& source : declaration.masks) {
            checked.masks.push_back(MaterialMaskLayer{.source = source});
        }
        for (std::size_t layer = 0U; layer < gradients.size(); ++layer) {
            if (gradients[layer].kind == MaterialFillKind::solid) {
                continue;
            }
            if (!valid_authored_gradient(gradients[layer])) {
                return false;
            }
            resolve_authored_gradient(gradients[layer], sample_box, checked.masks[layer].source);
        }
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    if (declaration.field == MaterialField::mask_modes) {
        for (const MaterialMaskMode mode : declaration.mask_modes) {
            if (static_cast<std::uint8_t>(mode) > static_cast<std::uint8_t>(MaterialMaskMode::inverse_luminance)) {
                return false;
            }
        }
        return true;
    }
    if (declaration.field == MaterialField::mask_composites) {
        for (const MaterialMaskComposite composite : declaration.mask_composites) {
            if (static_cast<std::uint8_t>(composite) > static_cast<std::uint8_t>(MaterialMaskComposite::exclude)) {
                return false;
            }
        }
        return true;
    }
    if (!edge_field(declaration.field)) {
        apply_material_declaration(declaration, checked);
        const bool admitted = valid_surface_material(checked);
        return admitted;
    }
    const bool lines_known =
        static_cast<std::uint8_t>(declaration.edge_lines) <= static_cast<std::uint8_t>(MaterialEdgeLines::ridge);
    if (!lines_known) {
        return false;
    }
    AssembledEdge edge{};
    edge.drawn = true;
    apply_edge_declaration(declaration, edge);
    const bool width_ok = std::isfinite(edge.border.width) && edge.border.width >= 0.0;
    checked.border_edges.top = drawn_edge(edge);
    const bool admitted = width_ok && valid_surface_material(checked);
    return admitted;
}

namespace {


} // namespace

bool material_fields_read_box(
    const std::array<const MaterialDeclaration*, material_field_count>& fields) noexcept {
    for (const MaterialDeclaration* const declaration : fields) {
        if (declaration == nullptr || (*declaration).initial) {
            continue;
        }
        if (corner_field((*declaration).field) && (*declaration).relative) {
            return true;
        }
        if ((*declaration).field == MaterialField::seat && (*declaration).relative) {
            return true;
        }
        const bool sizes = (*declaration).field == MaterialField::fill_sizes ||
                           (*declaration).field == MaterialField::mask_sizes ||
                           (*declaration).field == MaterialField::overlay_image;
        if (sizes) {
            for (const MaterialImageSize& size : (*declaration).image_sizes) {
                const bool proportional = size.sizing == MaterialImageSizing::cover ||
                                          size.sizing == MaterialImageSizing::contain;
                const bool sided = size.sizing == MaterialImageSizing::width ||
                                   size.sizing == MaterialImageSizing::height;
                if (proportional || (sided && size.length.fraction != 0.0)) {
                    return true;
                }
            }
            continue;
        }
        const bool layers = (*declaration).field == MaterialField::fills || (*declaration).field == MaterialField::mask;
        if (!layers) {
            continue;
        }
        for (const AuthoredGradient& gradient : (*declaration).gradients) {
            if (gradient.kind != MaterialFillKind::solid && !authored_gradient_fixed(gradient)) {
                return true;
            }
        }
    }
    return false;
}

// -- em lengths (T3 P8c) ----------------------------------------------------------

namespace {

// The walks over a declaration's lengths, in their fixed order
// (walk_material_lengths, walk_recipe_lengths). One walker per purpose, each
// holding only its own fields (STXC A2): reading allocates, so only
// LengthReader's visit can throw; the writer and the em adder cannot, which
// is what lets their callers be noexcept.
//
// Each walk works on its own copy of the walker it is given: the visits store
// through `double&` lengths, which could alias a walker the caller owns, so
// the em, the values and the index would be loaded again after every store.
// No caller reads its walker after the walk.

// Appends each length to `lengths`.
struct LengthReader final {
    std::vector<double>& lengths;

    void visit(const double& length) { lengths.push_back(length); }
};

// Writes `values` over the lengths, in order; lengths past the end of
// `values` are kept.
struct LengthWriter final {
    std::span<const double> values{};
    std::size_t index{};

    void visit(double& length) noexcept {
        if (index < values.size()) {
            length = values[index];
        }
        index = index + 1U;
    }
};

// Adds `em` times each of `values` to the lengths, in order; lengths past
// the end of `values` are kept.
struct EmAdder final {
    std::span<const double> values{};
    double em{};
    std::size_t index{};

    void visit(double& length) noexcept {
        if (index < values.size()) {
            length = length + em * values[index];
        }
        index = index + 1U;
    }
};

bool width_field(MaterialField field) noexcept {
    const bool width = field == MaterialField::border_top_width || field == MaterialField::border_right_width ||
                       field == MaterialField::border_bottom_width || field == MaterialField::border_left_width;
    return width;
}

template <class Walker>
void walk_material_lengths(MaterialDeclaration& declaration, const Walker& start) {
    Walker walk = start;
    const MaterialField field = declaration.field;
    const bool corner = corner_field(field) && !declaration.relative;
    const bool seat = field == MaterialField::seat && !declaration.relative;
    if (width_field(field) || corner || seat || field == MaterialField::filter_blur ||
        field == MaterialField::gradient_stucco) {
        walk.visit(declaration.number);
    }
    for (AuthoredGradient& gradient : declaration.gradients) {
        walk.visit(gradient.centre_x.units);
        walk.visit(gradient.centre_y.units);
        walk.visit(gradient.radius_x.units);
        walk.visit(gradient.radius_y.units);
        for (AuthoredGradientStop& stop : gradient.stops) {
            walk.visit(stop.position.units);
        }
    }
    for (MaterialImagePosition& position : declaration.image_positions) {
        walk.visit(position.across.units);
        walk.visit(position.down.units);
    }
    for (MaterialImageSize& size : declaration.image_sizes) {
        walk.visit(size.length.units);
    }
    for (MaterialShadow& shadow : declaration.shadows) {
        walk.visit(shadow.offset.x);
        walk.visit(shadow.offset.y);
        walk.visit(shadow.blur_radius);
        walk.visit(shadow.spread);
    }
    for (MaterialGlow& glow : declaration.glows) {
        walk.visit(glow.blur_radius);
        walk.visit(glow.spread);
    }
    for (MaterialKeyline& keyline : declaration.keylines) {
        walk.visit(keyline.width);
        walk.visit(keyline.inset);
    }
    if (declaration.drop_shadow.present()) {
        MaterialDropShadow& shadow = (*declaration.drop_shadow.value());
        walk.visit(shadow.offset.x);
        walk.visit(shadow.offset.y);
        walk.visit(shadow.blur_radius);
    }
    if (declaration.reflection.present()) {
        MaterialReflection& reflection = (*declaration.reflection.value());
        walk.visit(reflection.gap);
        walk.visit(reflection.reach);
    }
    if (declaration.rim_relief.has_value()) {
        walk.visit((*declaration.rim_relief).band);
    }
}

// The part metrics and shape lengths (RecipeField::block_size on).
bool part_length_field(RecipeField field) noexcept {
    const bool length = field == RecipeField::block_size || field == RecipeField::minimum_inline_size ||
                        field == RecipeField::minimum_block_size ||
                        field == RecipeField::padding_inline || field == RecipeField::gap ||
                        field == RecipeField::margin_block_start || field == RecipeField::margin_block_end ||
                        field == RecipeField::taper || field == RecipeField::flare ||
                        field == RecipeField::edge_shadow_width || field == RecipeField::stripe_pitch ||
                        field == RecipeField::stroke_dash || field == RecipeField::stroke_gap ||
                        field == RecipeField::halo_width || field == RecipeField::corner_radius ||
                        field == RecipeField::grid_spacing || field == RecipeField::grid_band ||
                        field == RecipeField::flow_spacing || field == RecipeField::focus_mark_width ||
                        field == RecipeField::focus_mark_inset;
    return length;
}

template <class Walker>
void walk_recipe_lengths(RecipeDeclaration& declaration, const Walker& start) {
    Walker walk = start;
    const RecipeField field = declaration.field;
    if (field == RecipeField::outline_width || field == RecipeField::outline_offset) {
        walk.visit(declaration.number);
    }
    if (field == RecipeField::default_outline_width || field == RecipeField::stroke_width) {
        walk.visit(declaration.number);
    }
    if (part_length_field(field)) {
        walk.visit(declaration.number);
    }
    if (field == RecipeField::font_size || field == RecipeField::letter_spacing) {
        walk.visit(declaration.number);
    }
    if (field != RecipeField::text_shadow) {
        return;
    }
    walk.visit(declaration.shadow_offset.x);
    walk.visit(declaration.shadow_offset.y);
    walk.visit(declaration.shadow_blur);
    double* const spread = declaration.shadow_spread.value();
    if (spread != nullptr) {
        walk.visit(*spread);
    }
}

} // namespace

void material_declaration_lengths(const MaterialDeclaration& declaration, std::vector<double>& lengths) {
    lengths.clear();
    MaterialDeclaration walked = declaration;
    LengthReader walk{.lengths = lengths};
    walk_material_lengths(walked, walk);
}

void set_material_declaration_lengths(MaterialDeclaration& declaration, std::span<const double> lengths) noexcept {
    LengthWriter walk{.values = lengths};
    walk_material_lengths(declaration, walk);
}

void add_material_em(MaterialDeclaration& declaration, double em) noexcept {
    if (declaration.em_lengths.empty()) {
        return;
    }
    EmAdder walk{.values = declaration.em_lengths, .em = em};
    walk_material_lengths(declaration, walk);
}

void add_material_dpx(MaterialDeclaration& declaration, double device_pixel) noexcept {
    if (declaration.dpx_lengths.empty()) {
        return;
    }
    // A count of device pixels times the logical size of one: the adder
    // takes any coefficient.
    const double size = device_pixel > 0.0 ? device_pixel : 1.0;
    EmAdder walk{.values = declaration.dpx_lengths, .em = size};
    walk_material_lengths(declaration, walk);
}

void recipe_declaration_lengths(const RecipeDeclaration& declaration, std::vector<double>& lengths) {
    lengths.clear();
    RecipeDeclaration walked = declaration;
    LengthReader walk{.lengths = lengths};
    walk_recipe_lengths(walked, walk);
}

void set_recipe_declaration_lengths(RecipeDeclaration& declaration, std::span<const double> lengths) noexcept {
    LengthWriter walk{.values = lengths};
    walk_recipe_lengths(declaration, walk);
}

void add_recipe_em(RecipeDeclaration& declaration, double em) noexcept {
    if (declaration.em_lengths.empty()) {
        return;
    }
    EmAdder walk{.values = declaration.em_lengths, .em = em};
    walk_recipe_lengths(declaration, walk);
}

// -- current colours (T3 P8c) ----------------------------------------------------

namespace {

// The walks over a declaration's colours, in their fixed order
// (walk_material_colours), one walker per purpose as for the lengths. No
// walker allocates: the reader pushes within the capacity a counting walk
// reserved, so the setters stay noexcept (STXC A5, class (a)).

// Counts the colours (`count` ends at the number walked).
struct ColourCounter final {
    std::size_t count{};

    void visit(const Color&) noexcept { count = count + 1U; }
};

// Appends each colour to `colours`, within the capacity a ColourCounter walk
// reserved.
struct ColourReader final {
    std::vector<Color>& colours;

    void visit(const Color& visited) noexcept {
        push_within_capacity(colours, visited, "theme_rules.material_colours");
    }
};

// Writes `values` over the colours, in order; colours past the end of
// `values` are kept.
struct ColourWriter final {
    std::span<const Color> values{};
    std::size_t index{};

    void visit(Color& visited) noexcept {
        if (index < values.size()) {
            visited = values[index];
        }
        index = index + 1U;
    }
};

// Sets the colours whose positions `slots` names (ascending) to `colour`.
struct CurrentColourSetter final {
    std::span<const std::uint16_t> slots{};
    Color colour{};
    std::size_t index{};
    std::size_t slot{};

    void visit(Color& visited) noexcept {
        if (slot < slots.size() && slots[slot] == index) {
            visited = colour;
            slot = slot + 1U;
        }
        index = index + 1U;
    }
};

template <class Walker>
void walk_material_colours(MaterialDeclaration& declaration, Walker& walk) noexcept {
    static_assert(noexcept(walk.visit(declaration.colour)), "a color walker's visit is noexcept");
    walk.visit(declaration.colour);
    for (AuthoredGradient& gradient : declaration.gradients) {
        for (AuthoredGradientStop& stop : gradient.stops) {
            walk.visit(stop.colour);
        }
    }
    for (MaterialShadow& shadow : declaration.shadows) {
        walk.visit(shadow.color);
    }
    for (MaterialGlow& glow : declaration.glows) {
        walk.visit(glow.color);
    }
    for (MaterialKeyline& keyline : declaration.keylines) {
        walk.visit(keyline.color);
    }
    if (declaration.drop_shadow.present()) {
        walk.visit((*declaration.drop_shadow.value()).color);
    }
}

} // namespace

void material_declaration_colours(const MaterialDeclaration& declaration, std::vector<Color>& colours) {
    colours.clear();
    MaterialDeclaration walked = declaration;
    ColourCounter counted{};
    walk_material_colours(walked, counted);
    colours.reserve(counted.count);
    ColourReader walk{.colours = colours};
    walk_material_colours(walked, walk);
}

void set_material_declaration_colours(MaterialDeclaration& declaration, std::span<const Color> colours) noexcept {
    ColourWriter walk{.values = colours};
    walk_material_colours(declaration, walk);
}

void set_material_current_colour(MaterialDeclaration& declaration, Color colour) noexcept {
    if (declaration.current_colours.empty()) {
        return;
    }
    CurrentColourSetter walk{.slots = declaration.current_colours, .colour = colour};
    walk_material_colours(declaration, walk);
}

bool current_colours_fit(const MaterialDeclaration& declaration) {
    if (declaration.current_colours.empty()) {
        return true;
    }
    std::vector<Color> colours{};
    material_declaration_colours(declaration, colours);
    for (std::size_t index = 0U; index < declaration.current_colours.size(); ++index) {
        const std::size_t slot = declaration.current_colours[index];
        if (slot >= colours.size()) {
            return false;
        }
        if (index > 0U && slot <= declaration.current_colours[index - 1U]) {
            return false;
        }
    }
    return true;
}

bool material_fields_read_current_colour(
    const std::array<const MaterialDeclaration*, material_field_count>& fields) noexcept {
    for (const MaterialDeclaration* const declaration : fields) {
        if (declaration != nullptr && !(*declaration).initial && !(*declaration).current_colours.empty()) {
            return true;
        }
    }
    return false;
}

bool material_fields_read_em(const std::array<const MaterialDeclaration*, material_field_count>& fields) noexcept {
    for (const MaterialDeclaration* const declaration : fields) {
        if (declaration != nullptr && !(*declaration).initial && !(*declaration).em_lengths.empty()) {
            return true;
        }
    }
    return false;
}

bool material_fields_read_dpx(const std::array<const MaterialDeclaration*, material_field_count>& fields) noexcept {
    for (const MaterialDeclaration* const declaration : fields) {
        if (declaration != nullptr && !(*declaration).initial && !(*declaration).dpx_lengths.empty()) {
            return true;
        }
    }
    return false;
}

void assemble_material(const SurfaceMaterial& floor,
                       const std::array<const MaterialDeclaration*, material_field_count>& fields, Size box,
                       MaterialAssemblyContext context, SurfaceMaterial& material) {
    if (!material_fields_read_em(fields) && !material_fields_read_dpx(fields) &&
        !material_fields_read_current_colour(fields)) {
        assemble_material(floor, fields, box, material);
        return;
    }
    // The declarations with em lengths or current colours, copied and
    // taken at the part's em and text colour.
    std::array<const MaterialDeclaration*, material_field_count> sized = fields;
    std::vector<MaterialDeclaration> scaled{};
    scaled.reserve(material_field_count);
    for (std::size_t position = 0U; position < material_field_count; ++position) {
        const MaterialDeclaration* const declaration = fields[position];
        if (declaration == nullptr) {
            continue;
        }
        if ((*declaration).em_lengths.empty() && (*declaration).dpx_lengths.empty() &&
            (*declaration).current_colours.empty()) {
            continue;
        }
        scaled.push_back(*declaration);
        add_material_em(scaled.back(), context.em);
        add_material_dpx(scaled.back(), context.device_pixel);
        set_material_current_colour(scaled.back(), context.current_colour);
        sized[position] = &scaled.back();
    }
    assemble_material(floor, sized, box, material);
}

void assemble_material(const SurfaceMaterial& floor,
                       const std::array<const MaterialDeclaration*, material_field_count>& fields, Size box,
                       SurfaceMaterial& material) {
    material = floor;
    bool edges = false;
    bool fills = false;
    bool corners = false;
    for (const MaterialDeclaration* const declaration : fields) {
        if (declaration == nullptr || (*declaration).initial) {
            continue;
        }
        if (edge_field((*declaration).field)) {
            edges = true;
            continue;
        }
        if (fill_field((*declaration).field)) {
            fills = true;
            continue;
        }
        if (corner_field((*declaration).field)) {
            corners = true;
            continue;
        }
        // The placements apply to the glows, assembled first.
        if ((*declaration).field == MaterialField::glow_placements) {
            continue;
        }
        apply_material_declaration(*declaration, material);
    }
    const MaterialDeclaration* const placements = set_field(fields, MaterialField::glow_placements);
    if (placements != nullptr) {
        apply_material_declaration(*placements, material);
    }
    compose_masks(fields, box, material);
    if (fills) {
        compose_fills(floor, fields, box, material);
    }
    compose_overlay(fields, box, material);
    if (corners) {
        compose_corners(floor, fields, std::min(box.width, box.height), material);
    }
    // The seat's shadows go after the authored ones, at the part's size.
    const MaterialDeclaration* const seat = set_field(fields, MaterialField::seat);
    if (seat != nullptr) {
        const double shorter = std::min(box.width, box.height);
        const double height = (*seat).relative ? (*seat).number * shorter : (*seat).number;
        seat_shadows(height, (*seat).colour, material.shadows);
    }
    const MaterialDeclaration* const border_image = set_field(fields, MaterialField::border_image);
    const bool framed = border_image != nullptr && (*border_image).border_image.has_value();
    if (edges && !framed) {
        assemble_edges(floor, fields, material);
    }
    if (!framed) {
        return;
    }
    // The border image replaces the border's drawing.
    material.fills.push_back(*(*border_image).border_image);
    material.border.reset();
    material.border_edges = MaterialBorderEdges{};
}

void seat_shadows(double height, Color colour, std::vector<MaterialShadow>& shadows) {
    if (!std::isfinite(height) || height == 0.0) {
        return;
    }
    const double depth = std::min(std::abs(height), maximum_seat_height);
    const bool raised = height > 0.0;
    const double run = depth * seat_light_run;
    // Raised, a contact shadow a little narrower than the part, so it lies
    // close under it; sunk, the lip's shade inside the opening.
    MaterialShadow cast{};
    cast.offset = Point{run, run};
    cast.blur_radius = depth;
    cast.spread = raised ? -0.25 * depth : 0.0;
    cast.color = colour;
    cast.inset = !raised;
    // The crevice: darkening all round the seam, softer than the cast.
    const double crevice_alpha = std::round(static_cast<double>(colour.alpha) * 0.8);
    MaterialShadow crevice{};
    crevice.offset = Point{0.0, 0.0};
    crevice.blur_radius = std::max(1.0, depth * 0.5);
    crevice.spread = 0.0;
    crevice.color = Color::rgba(colour.red, colour.green, colour.blue, static_cast<std::uint8_t>(crevice_alpha));
    crevice.inset = !raised;
    if (shadows.size() < SurfaceMaterial::maximum_shadows) {
        shadows.push_back(cast);
    }
    if (shadows.size() < SurfaceMaterial::maximum_shadows) {
        shadows.push_back(crevice);
    }
}

RuleDeclaration RuleDeclaration::primitive(std::string_view primitive_name) {
    RuleDeclaration result{};
    result.property = std::string(primitive_property);
    result.kind = RuleValueKind::name;
    result.name = std::string(primitive_name);
    return result;
}

RuleDeclaration RuleDeclaration::number_value(std::string_view parameter, double value) {
    RuleDeclaration result{};
    result.property = std::string(parameter);
    result.kind = RuleValueKind::number;
    result.number = value;
    return result;
}

RuleDeclaration RuleDeclaration::colour_value(std::string_view parameter, Color value) {
    RuleDeclaration result{};
    result.property = std::string(parameter);
    result.kind = RuleValueKind::colour;
    result.colour = value;
    return result;
}

RuleDeclaration RuleDeclaration::choice_value(std::string_view parameter, std::string_view choice) {
    RuleDeclaration result{};
    result.property = std::string(parameter);
    result.kind = RuleValueKind::name;
    result.name = std::string(choice);
    return result;
}

RuleDeclaration RuleDeclaration::expression_value(std::string_view parameter,
                                                  std::span<const ExpressionInstruction> program, double fallback) {
    RuleDeclaration result{};
    result.property = std::string(parameter);
    result.kind = RuleValueKind::expression;
    result.number = fallback;
    result.program.assign(program.begin(), program.end());
    return result;
}

} // namespace gui_forms

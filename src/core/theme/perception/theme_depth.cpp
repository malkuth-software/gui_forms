#include "../../collections/array.hpp"
#include "gui_forms/theme/perception/theme_depth.hpp"

#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include "../contrast/theme_contrast.hpp"
#include "../../engine/theme_recipes/theme_recipes.hpp"
#include "stxlib/math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms {

namespace {

constexpr stx::Array<SheetDepthLayer, 4> ground_layers{SheetDepthLayer::back, SheetDepthLayer::surface,
                                                        SheetDepthLayer::raised, SheetDepthLayer::overlay};

// A lightness step below this is "equal" (about one just-noticeable
// difference on the Y^0.55 scale).
constexpr double equal_lightness_step = 0.01;

// The families a state relation applies to when it names none: those a
// user acts on.
constexpr stx::Array<ControlVisualRole, 5> acted_on_families{ControlVisualRole::button, ControlVisualRole::accent_button,
                                                             ControlVisualRole::command_button, ControlVisualRole::choice,
                                                             ControlVisualRole::menu_item};

// The surface states a relation's states are drawn in.
ControlVisualContext state_context(RelationState state, bool dark) noexcept {
    ControlVisualContext context{};
    context.dark = dark;
    switch (state) {
    case RelationState::rest: context.surface = ControlSurfaceState::normal; break;
    case RelationState::hover: context.surface = ControlSurfaceState::hot; break;
    case RelationState::pressed: context.surface = ControlSurfaceState::pressed; break;
    case RelationState::selected:
        context.surface = ControlSurfaceState::normal;
        context.selected = true;
        break;
    case RelationState::disabled: context.surface = ControlSurfaceState::disabled; break;
    default:
        // Not a RelationState (a value cast in from outside the enumeration):
        // the context keeps its defaults.
        break;
    }
    return context;
}

std::string_view relation_state_name(RelationState state) noexcept {
    switch (state) {
    case RelationState::rest: return "rest";
    case RelationState::hover: return "hover";
    case RelationState::pressed: return "pressed";
    case RelationState::selected: return "selected";
    case RelationState::disabled: return "disabled";
    }
    return "rest";
}

std::string_view relation_form_name(RelationForm form) noexcept {
    switch (form) {
    case RelationForm::order: return "order";
    case RelationForm::step: return "step";
    case RelationForm::near: return "near";
    case RelationForm::distinct: return "distinct";
    case RelationForm::contrast: return "contrast";
    case RelationForm::recede: return "recede";
    }
    return "contrast";
}

std::string kebab(std::string_view registered) {
    std::string written(registered);
    std::replace(written.begin(), written.end(), '_', '-');
    return written;
}

// OKLab distance between two colours.
double oklab_distance(Color first, Color second) noexcept {
    const OklchColour one = oklch_of(first);
    const OklchColour two = oklch_of(second);
    double sine_one = 0.0;
    double cosine_one = 1.0;
    double sine_two = 0.0;
    double cosine_two = 1.0;
    stxlib::math::sincosd(one.hue_degrees, sine_one, cosine_one);
    stxlib::math::sincosd(two.hue_degrees, sine_two, cosine_two);
    const double a1 = one.chroma * cosine_one;
    const double b1 = one.chroma * sine_one;
    const double a2 = two.chroma * cosine_two;
    const double b2 = two.chroma * sine_two;
    const double dl = one.lightness - two.lightness;
    const double distance = std::sqrt(dl * dl + (a1 - a2) * (a1 - a2) + (b1 - b2) * (b1 - b2));
    return distance;
}

// One scheme's layers: each family's layer, each ground layer's
// representative and the face colour of each family, all at rest, from
// which the relations read.
struct SchemeFaces final {
    bool dark{};
    std::array<SheetDepthLayer, control_visual_role_count> layer_of{};
    // The ground each layer's faces are drawn over, and each ground layer's
    // representative face.
    std::array<Color, 4> behind{};
    std::array<Color, 4> ground{};
    std::array<bool, 4> ground_sampled{};
    std::array<ControlVisualRole, 4> representative{};
    std::array<bool, 4> represented{};
};

std::size_t ground_index(SheetDepthLayer layer) noexcept {
    switch (layer) {
    case SheetDepthLayer::back: return 0U;
    case SheetDepthLayer::surface: return 1U;
    case SheetDepthLayer::raised: return 2U;
    case SheetDepthLayer::overlay: return 3U;
    case SheetDepthLayer::ink:
    case SheetDepthLayer::accent: return 2U;
    }
    return 2U;
}

// The colour a family's face in `context` makes over the ground behind its
// layer; false when it cannot be sampled.
bool family_face(const Theme& theme, const SchemeFaces& faces, ControlVisualRole family, ControlVisualContext context,
                 Color& face, Color& ink) {
    const ControlVisualRecipe recipe = detail::resolve_family_recipe(theme, family, context);
    const SheetDepthLayer layer = faces.layer_of[static_cast<std::size_t>(family)];
    const Color behind = faces.behind[ground_index(layer)];
    ink = recipe.text;
    const bool sampled = detail::material_face_colour(recipe.material, behind, face);
    return sampled;
}

void read_scheme_faces(const Theme& theme, bool dark, SchemeFaces& faces) {
    faces.dark = dark;
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        faces.layer_of[index] = family_depth_layer(theme, static_cast<ControlVisualRole>(index));
    }
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        const SheetDepthLayer layer = faces.layer_of[index];
        const bool ground = layer != SheetDepthLayer::accent && layer != SheetDepthLayer::ink;
        const std::size_t at = ground_index(layer);
        if (!ground || faces.represented[at]) {
            continue;
        }
        faces.representative[at] = static_cast<ControlVisualRole>(index);
        faces.represented[at] = true;
    }
    // Back over white paper, surface over back, raised and overlay over
    // surface.
    const Color paper = Color::rgba(255, 255, 255);
    ControlVisualContext resting{};
    resting.dark = dark;
    faces.behind[0] = paper;
    for (std::size_t at = 0U; at < ground_layers.size(); ++at) {
        if (at == 1U) {
            faces.behind[1] = faces.ground[0];
        }
        if (at >= 2U) {
            faces.behind[at] = faces.ground[1];
        }
        faces.ground[at] = faces.behind[at];
        if (!faces.represented[at]) {
            continue;
        }
        const ControlVisualRecipe recipe = detail::resolve_family_recipe(theme, faces.representative[at], resting);
        faces.ground_sampled[at] = detail::material_face_colour(recipe.material, faces.behind[at], faces.ground[at]);
    }
}

std::string scheme_subject(std::string subject, bool dark) {
    if (dark) {
        subject.append(" (dark)");
    }
    return subject;
}

ThemeRelationRow row_of(const RelationDeclaration& relation, bool dark, std::string subject) {
    ThemeRelationRow row{};
    row.rule = relation.name;
    row.form = relation.form;
    row.dark = dark;
    row.subject = scheme_subject(std::move(subject), dark);
    row.source_offset = relation.source_offset;
    return row;
}

// The families a relation's terms or `within` name for state relations.
void state_scope(const RelationDeclaration& relation, std::vector<ControlVisualRole>& families) {
    families.clear();
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        const ControlVisualRole family = static_cast<ControlVisualRole>(index);
        const bool named = !relation.within.empty() && control_visual_role_name(family) == relation.within;
        if (named) {
            families.push_back(family);
        }
    }
    if (!relation.within.empty()) {
        return;
    }
    families.assign(acted_on_families.begin(), acted_on_families.end());
}

void check_layer_order(const Theme& theme, const RelationDeclaration& relation, const SchemeFaces& faces,
                       std::vector<ThemeRelationRow>& rows) {
    for (std::size_t index = 1U; index < relation.terms.size(); ++index) {
        const std::size_t lower = ground_index(relation.terms[index - 1U].layer);
        const std::size_t upper = ground_index(relation.terms[index].layer);
        std::string subject(sheet_depth_layer_name(relation.terms[index - 1U].layer));
        subject.append(" < ");
        subject.append(sheet_depth_layer_name(relation.terms[index].layer));
        ThemeRelationRow row = row_of(relation, faces.dark, subject);
        row.known = faces.ground_sampled[lower] && faces.ground_sampled[upper];
        const double step = perceived_lightness(faces.ground[upper]) - perceived_lightness(faces.ground[lower]);
        row.measured = step;
        // In dark, raised is lighter; in light, lighter or equal, and an
        // equal one carries a shadow (ruling 5).
        row.minimum = faces.dark ? equal_lightness_step : -equal_lightness_step * 0.5;
        row.maximum = 1.0;
        bool passed = step >= row.minimum;
        if (!faces.dark && passed && std::abs(step) < equal_lightness_step && faces.represented[upper]) {
            const ControlVisualContext resting{};
            const ControlVisualRecipe recipe =
                detail::resolve_family_recipe(theme, faces.representative[upper], resting);
            passed = !recipe.material.shadows.empty();
            if (!passed) {
                row.subject.append(", equal without a shadow");
            }
        }
        row.passed = !row.known || passed;
        rows.push_back(std::move(row));
    }
}

void check_state_order(const Theme& theme, const RelationDeclaration& relation, const SchemeFaces& faces,
                       std::vector<ThemeRelationRow>& rows) {
    std::vector<ControlVisualRole> families{};
    state_scope(relation, families);
    for (const ControlVisualRole family : families) {
        for (std::size_t index = 1U; index < relation.terms.size(); ++index) {
            const RelationState shallow = relation.terms[index - 1U].state;
            const RelationState deep = relation.terms[index].state;
            Color first{};
            Color second{};
            Color ink{};
            const bool one = family_face(theme, faces, family, state_context(shallow, faces.dark), first, ink);
            const bool two = family_face(theme, faces, family, state_context(deep, faces.dark), second, ink);
            std::string subject = kebab(control_visual_role_name(family));
            subject.append(": ");
            subject.append(relation_state_name(shallow));
            subject.append(" > ");
            subject.append(relation_state_name(deep));
            ThemeRelationRow row = row_of(relation, faces.dark, subject);
            row.known = one && two;
            // Deeper is darker, by at least nothing.
            row.measured = perceived_lightness(first) - perceived_lightness(second);
            row.minimum = -equal_lightness_step * 0.5;
            row.maximum = 1.0;
            row.passed = !row.known || row.measured >= row.minimum;
            rows.push_back(std::move(row));
        }
    }
}

void check_step(const RelationDeclaration& relation, const SchemeFaces& faces, std::vector<ThemeRelationRow>& rows) {
    const std::size_t first = ground_index(relation.terms[0].layer);
    const std::size_t second = ground_index(relation.terms[1].layer);
    std::string subject(sheet_depth_layer_name(relation.terms[0].layer));
    subject.append(" to ");
    subject.append(sheet_depth_layer_name(relation.terms[1].layer));
    ThemeRelationRow row = row_of(relation, faces.dark, subject);
    row.known = faces.ground_sampled[first] && faces.ground_sampled[second];
    row.measured = std::abs(perceived_lightness(faces.ground[second]) - perceived_lightness(faces.ground[first]));
    row.minimum = relation.numbers[0];
    row.maximum = relation.numbers[1];
    row.passed = !row.known || (row.measured >= row.minimum && row.measured <= row.maximum);
    rows.push_back(std::move(row));
}

// Atmospheric order: each layer behind is greyer than the one in front of
// it, its OKLab chroma below the front one's by at least the step.
void check_recede(const RelationDeclaration& relation, const SchemeFaces& faces, std::vector<ThemeRelationRow>& rows) {
    for (std::size_t index = 1U; index < relation.terms.size(); ++index) {
        const std::size_t behind = ground_index(relation.terms[index - 1U].layer);
        const std::size_t front = ground_index(relation.terms[index].layer);
        std::string subject(sheet_depth_layer_name(relation.terms[index - 1U].layer));
        subject.append(" grayer than ");
        subject.append(sheet_depth_layer_name(relation.terms[index].layer));
        ThemeRelationRow row = row_of(relation, faces.dark, subject);
        row.known = faces.ground_sampled[behind] && faces.ground_sampled[front];
        row.measured = oklch_of(faces.ground[front]).chroma - oklch_of(faces.ground[behind]).chroma;
        row.minimum = relation.numbers[0];
        row.maximum = 1.0;
        row.passed = !row.known || row.measured >= row.minimum;
        rows.push_back(std::move(row));
    }
}

void check_near(const Theme& theme, const RelationDeclaration& relation, const SchemeFaces& faces,
                std::vector<ThemeRelationRow>& rows) {
    std::vector<ControlVisualRole> families{};
    state_scope(relation, families);
    for (const ControlVisualRole family : families) {
        Color first{};
        Color second{};
        Color ink{};
        const RelationState one_state = relation.terms[0].state;
        const RelationState two_state = relation.terms[1].state;
        const bool one = family_face(theme, faces, family, state_context(one_state, faces.dark), first, ink);
        const bool two = family_face(theme, faces, family, state_context(two_state, faces.dark), second, ink);
        std::string subject = kebab(control_visual_role_name(family));
        subject.append(": ");
        subject.append(relation_state_name(one_state));
        subject.append(" to ");
        subject.append(relation_state_name(two_state));
        ThemeRelationRow row = row_of(relation, faces.dark, subject);
        row.known = one && two;
        row.measured = std::abs(perceived_lightness(first) - perceived_lightness(second));
        row.minimum = relation.numbers[0];
        row.maximum = relation.numbers[1];
        row.passed = !row.known || (row.measured >= row.minimum && row.measured <= row.maximum);
        rows.push_back(std::move(row));
    }
}

// The colour a layer or family term stands for: a ground layer's face, the
// accent layer's (its first family's), or a family's resting face.
bool term_colour(const Theme& theme, const RelationTerm& term, const SchemeFaces& faces, Color& colour) {
    if (term.kind == RelationTermKind::layer && term.layer != SheetDepthLayer::accent &&
        term.layer != SheetDepthLayer::ink) {
        const std::size_t at = ground_index(term.layer);
        colour = faces.ground[at];
        return faces.ground_sampled[at];
    }
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        const ControlVisualRole family = static_cast<ControlVisualRole>(index);
        const bool accent = term.kind == RelationTermKind::layer && faces.layer_of[index] == SheetDepthLayer::accent;
        const bool named = term.kind == RelationTermKind::family && control_visual_role_name(family) == term.name;
        if (!accent && !named) {
            continue;
        }
        Color ink{};
        ControlVisualContext resting{};
        resting.dark = faces.dark;
        const bool sampled = family_face(theme, faces, family, resting, colour, ink);
        return sampled;
    }
    return false;
}

void check_distinct(const Theme& theme, const RelationDeclaration& relation, const SchemeFaces& faces,
                    std::span<const SheetReservedColour> reserved, std::vector<ThemeRelationRow>& rows) {
    const RelationTerm& subject_term = relation.terms[0];
    const std::string& name = relation.terms[1].name;
    std::string subject = subject_term.kind == RelationTermKind::family ? kebab(subject_term.name)
                                                                         : std::string(sheet_depth_layer_name(subject_term.layer));
    subject.append(" apart from ");
    subject.append(name);
    ThemeRelationRow row = row_of(relation, faces.dark, subject);
    Color colour{};
    const bool sampled = term_colour(theme, subject_term, faces, colour);
    bool found = false;
    Color kept{};
    for (const SheetReservedColour& entry : reserved) {
        if (entry.name != name) {
            continue;
        }
        kept = faces.dark ? entry.dark : entry.light;
        found = true;
    }
    if (!found) {
        row.subject.append(", not reserved by the theme");
    }
    row.known = sampled && found;
    row.measured = oklab_distance(colour, kept);
    row.minimum = relation.numbers[0];
    row.maximum = 2.0;
    row.passed = !row.known || row.measured >= row.minimum;
    rows.push_back(std::move(row));
}

void check_contrast(const Theme& theme, const RelationDeclaration& relation, const SchemeFaces& faces,
                    std::vector<ThemeRelationRow>& rows) {
    const RelationTerm& target = relation.terms[1];
    constexpr stx::Array<RelationState, 4> states{RelationState::rest, RelationState::hover, RelationState::pressed,
                                                  RelationState::selected};
    for (std::size_t index = 0U; index < control_visual_role_count; ++index) {
        const ControlVisualRole family = static_cast<ControlVisualRole>(index);
        const SheetDepthLayer layer = faces.layer_of[index];
        const bool ground = layer != SheetDepthLayer::accent && layer != SheetDepthLayer::ink;
        bool chosen = false;
        if (target.kind == RelationTermKind::every_layer) {
            chosen = ground;
        }
        if (target.kind == RelationTermKind::layer) {
            chosen = layer == target.layer;
        }
        if (target.kind == RelationTermKind::family) {
            chosen = control_visual_role_name(family) == target.name;
        }
        if (!chosen) {
            continue;
        }
        // The family's worst state, one row a family.
        ThemeRelationRow row = row_of(relation, faces.dark, kebab(control_visual_role_name(family)));
        row.minimum = relation.numbers[0];
        row.maximum = 21.0;
        row.measured = 21.0;
        bool any = false;
        RelationState worst = RelationState::rest;
        for (const RelationState state : states.view()) {
            Color face{};
            Color ink{};
            if (!family_face(theme, faces, family, state_context(state, faces.dark), face, ink)) {
                continue;
            }
            const double ratio = detail::contrast_ratio(ink, face);
            any = true;
            if (ratio >= row.measured) {
                continue;
            }
            row.measured = ratio;
            worst = state;
        }
        row.known = any;
        row.subject.insert(0U, "ink on ");
        if (any) {
            const std::string at = std::string(":") + std::string(relation_state_name(worst));
            const std::size_t scheme = row.subject.find(" (dark)");
            row.subject.insert(scheme == std::string::npos ? row.subject.size() : scheme, at);
        }
        row.passed = !row.known || row.measured >= row.minimum;
        rows.push_back(std::move(row));
    }
}

void check_scheme(const Theme& theme, std::span<const RelationDeclaration> relations,
                  std::span<const SheetReservedColour> reserved, const SchemeFaces& faces,
                  std::vector<ThemeRelationRow>& rows) {
    for (const RelationDeclaration& relation : relations) {
        switch (relation.form) {
        case RelationForm::order:
            if (relation.terms[0].kind == RelationTermKind::layer) {
                check_layer_order(theme, relation, faces, rows);
            } else {
                check_state_order(theme, relation, faces, rows);
            }
            break;
        case RelationForm::step: check_step(relation, faces, rows); break;
        case RelationForm::near: check_near(theme, relation, faces, rows); break;
        case RelationForm::distinct: check_distinct(theme, relation, faces, reserved, rows); break;
        case RelationForm::contrast: check_contrast(theme, relation, faces, rows); break;
        case RelationForm::recede: check_recede(relation, faces, rows); break;
        default:
            // Not a RelationForm (the parser makes only the forms above): a
            // relation of no known form checks nothing and adds no row.
            break;
        }
    }
}

void append_layer_rows(const SchemeFaces& faces, const Theme& theme, std::vector<ThemeDepthLayerRow>& rows) {
    std::size_t next_ground_layers_position = 0;
    for (const SheetDepthLayer& ground_layers_item : ground_layers.view()) {
        const std::size_t at = next_ground_layers_position;
        ++next_ground_layers_position;
        ThemeDepthLayerRow row{};
        row.layer = ground_layers_item;
        row.dark = faces.dark;
        row.family = faces.representative[at];
        row.ground = faces.ground[at];
        row.sampled = faces.represented[at] && faces.ground_sampled[at];
        row.lightness = perceived_lightness(row.ground);
        row.chroma = oklch_of(row.ground).chroma;
        row.step = at == 0U ? 0.0 : row.lightness - perceived_lightness(faces.ground[at == 1U ? 0U : 1U]);
        if (faces.represented[at]) {
            ControlVisualContext resting{};
            resting.dark = faces.dark;
            row.ink = detail::resolve_family_recipe(theme, faces.representative[at], resting).text;
            row.contrast = detail::contrast_ratio(row.ink, row.ground);
        }
        rows.push_back(row);
    }
}

void append_number(std::string& text, double value, std::int32_t precision) {
    stx::Array<char, 32> buffer{};
    // A report's number: a cut one is harmless, so the count is not read.
    static_cast<void>(std::snprintf(buffer.data(), buffer.size(), "%.*f", precision, value));
    text.append(buffer.data());
}

void append_padded(std::string& text, std::string_view word, std::size_t width) {
    text.append(word);
    for (std::size_t count = word.size(); count < width; ++count) {
        text.push_back(' ');
    }
}

} // namespace

std::string_view sheet_depth_layer_name(SheetDepthLayer layer) noexcept {
    switch (layer) {
    case SheetDepthLayer::back: return "back";
    case SheetDepthLayer::surface: return "surface";
    case SheetDepthLayer::raised: return "raised";
    case SheetDepthLayer::overlay: return "overlay";
    case SheetDepthLayer::ink: return "ink";
    case SheetDepthLayer::accent: return "accent";
    }
    return "surface";
}

SheetDepthLayer default_family_depth_layer(ControlVisualRole family) noexcept {
    switch (family) {
    case ControlVisualRole::window: return SheetDepthLayer::back;
    case ControlVisualRole::panel: return SheetDepthLayer::surface;
    case ControlVisualRole::card:
    case ControlVisualRole::button:
    case ControlVisualRole::command_button:
    case ControlVisualRole::choice:
    case ControlVisualRole::editor:
    case ControlVisualRole::notice: return SheetDepthLayer::raised;
    case ControlVisualRole::menu_item:
    case ControlVisualRole::popup:
    case ControlVisualRole::tool_tip: return SheetDepthLayer::overlay;
    case ControlVisualRole::accent_button:
    case ControlVisualRole::selection:
    case ControlVisualRole::progress:
    case ControlVisualRole::link:
    case ControlVisualRole::visited_link:
    case ControlVisualRole::badge: return SheetDepthLayer::accent;
    case ControlVisualRole::count: break;
    default:
        // Not a role (a value cast in from outside the enumeration): raised,
        // as count is, below.
        break;
    }
    return SheetDepthLayer::raised;
}

SheetDepthLayer family_depth_layer(const Theme& theme, ControlVisualRole family) noexcept {
    const std::string_view name = control_visual_role_name(family);
    SheetDepthLayer layer = default_family_depth_layer(family);
    for (const SheetLayerTag& tag : theme.definition().rules.depth.family_layers) {
        if (tag.name == name) {
            layer = tag.layer;
        }
    }
    return layer;
}

void read_theme_depth(const Theme& theme, ThemeDepthReading& reading) {
    reading.layers.clear();
    reading.relations.clear();
    const SheetDepth& depth = theme.definition().rules.depth;
    reading.family_layers = depth.family_layers;
    reading.role_layers = depth.role_layers;
    reading.reserved = depth.reserved;
    reading.has_dark = theme.definition().dark_variant != ThemeDarkVariant::none;
    const stx::Array<bool, 2> schemes{false, true};
    for (const bool dark : schemes.view()) {
        if (dark && !reading.has_dark) {
            continue;
        }
        SchemeFaces faces{};
        read_scheme_faces(theme, dark, faces);
        append_layer_rows(faces, theme, reading.layers);
        check_scheme(theme, depth.relations, depth.reserved, faces, reading.relations);
    }
}

std::string theme_depth_report(const ThemeDepthReading& reading) {
    std::string text{};
    const stx::Array<bool, 2> schemes{false, true};
    for (const bool dark : schemes.view()) {
        if (dark && !reading.has_dark) {
            continue;
        }
        text.append(dark ? "dark\n" : "light\n");
        text.append("layer     family          color   L(Y^.55)  step    chroma  ink      contrast\n");
        for (const ThemeDepthLayerRow& row : reading.layers) {
            if (row.dark != dark) {
                continue;
            }
            append_padded(text, sheet_depth_layer_name(row.layer), 10U);
            append_padded(text, row.sampled ? kebab(control_visual_role_name(row.family)) : std::string("(none)"), 16U);
            append_padded(text, colour_hex(row.ground), 9U);
            std::string number{};
            append_number(number, row.lightness, 3);
            append_padded(text, number, 10U);
            number.clear();
            if (row.layer == SheetDepthLayer::back) {
                number = "-";
            } else {
                if (row.step >= 0.0) {
                    number.push_back('+');
                }
                append_number(number, row.step, 3);
            }
            append_padded(text, number, 8U);
            number.clear();
            append_number(number, row.chroma, 4);
            append_padded(text, number, 8U);
            append_padded(text, colour_hex(row.ink), 9U);
            append_number(text, row.contrast, 1);
            text.push_back('\n');
        }
        text.push_back('\n');
    }
    text.append("relations\n");
    if (reading.relations.empty()) {
        text.append("  (the theme states none)\n");
    }
    for (const ThemeRelationRow& row : reading.relations) {
        text.append("  ");
        text.append(row.passed ? "ok    " : (row.form == RelationForm::contrast ? "ERROR " : "warn  "));
        append_padded(text, row.rule, 18U);
        append_padded(text, relation_form_name(row.form), 10U);
        text.append(row.subject);
        text.append("  ");
        if (!row.known) {
            text.append("not measured\n");
            continue;
        }
        append_number(text, row.measured, 3);
        text.append(" in [");
        append_number(text, row.minimum, 3);
        text.append(", ");
        append_number(text, row.maximum, 3);
        text.append("]\n");
    }
    text.append("\nfamilies placed by the sheet\n");
    if (reading.family_layers.empty()) {
        text.append("  (none: every family on its default layer)\n");
    }
    for (const SheetLayerTag& tag : reading.family_layers) {
        text.append("  ");
        append_padded(text, kebab(tag.name), 18U);
        text.append(sheet_depth_layer_name(tag.layer));
        text.push_back('\n');
    }
    text.append("\nroles tagged by the sheet\n");
    if (reading.role_layers.empty()) {
        text.append("  (none)\n");
    }
    for (const SheetLayerTag& tag : reading.role_layers) {
        text.append("  ");
        append_padded(text, tag.name, 28U);
        text.append(sheet_depth_layer_name(tag.layer));
        text.push_back('\n');
    }
    text.append("\nreserved colors\n");
    if (reading.reserved.empty()) {
        text.append("  (none)\n");
    }
    for (const SheetReservedColour& reserved : reading.reserved) {
        text.append("  ");
        append_padded(text, reserved.name, 18U);
        text.append(colour_hex(reserved.light));
        text.append(" light, ");
        text.append(colour_hex(reserved.dark));
        text.append(" dark; nearest layer ");
        double nearest = 10.0;
        std::string_view nearest_layer = "none";
        for (const ThemeDepthLayerRow& row : reading.layers) {
            const double distance = oklab_distance(row.dark ? reserved.dark : reserved.light, row.ground);
            if (distance >= nearest) {
                continue;
            }
            nearest = distance;
            nearest_layer = sheet_depth_layer_name(row.layer);
        }
        text.append(nearest_layer);
        text.append(" at ");
        append_number(text, nearest, 3);
        text.push_back('\n');
    }
    return text;
}

} // namespace gui_forms

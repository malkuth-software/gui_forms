#include "../collections/array.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/theme.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/window/window.hpp"

#include "ancestor_facts.hpp"
#include "../control/control/control_tree_access.hpp"
#include "kept_resolutions.hpp"
#include "style_place.hpp"
#include "../theme/theme/forced_high_contrast.hpp"
#include "../theme/theme/material_layers.hpp"
#include "../engine/theme_recipes/theme_recipes.hpp"
#include "../theme/theme/visual_context_states.hpp"
#include "../theme/contrast/theme_contrast.hpp"
#include "../theme/dark_variant/dark_variant.hpp"
#include "../types/painter/painter_support.hpp"
#include "../failure/fail_fast.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The theme's answers for one control (style resolver): the ancestor facts
// a cascade reads, the recipes and fonts a control resolves to, the
// provenance of its fields, the window's backdrop chain and band, and its
// content effect. Moved from src/core/theme/theme/theme.cpp, whose theme
// tables and floor sheet these answers stand on.

namespace gui_forms {

namespace detail {

void fill_ancestor_facts(const Control& control, std::vector<AncestorFacts>& chain, AncestorBloom& bloom) {
    chain.clear();
    bloom = AncestorBloom{};
    Control::Ptr parent = control.parent();
    while (parent != nullptr && chain.size() < maximum_ancestor_depth) {
        const Control& above = *parent;
        AncestorFacts facts{};
        facts.control_type = above.anatomy().control_id;
        facts.stable_id = above.stable_id().value();
        facts.classes = above.classes.read();
        chain.push_back(facts);
        bloom.add({}, facts.control_type);
        if (!facts.stable_id.empty()) {
            bloom.add("#", facts.stable_id);
        }
        for (const std::string& name : facts.classes) {
            bloom.add(".", name);
        }
        parent = above.parent();
    }
}

void attach_ancestor_facts(const Control& control, const CompiledThemeRules& rules,
                           std::vector<AncestorFacts>& chain, CompiledThemeRules::PartFacts& facts) {
    const bool user = facts.user_rules != nullptr && (*facts.user_rules).uses_ancestors();
    const bool owned = facts.inline_rules != nullptr && (*facts.inline_rules).uses_ancestors();
    const bool look = facts.look_rules != nullptr && (*facts.look_rules).uses_ancestors();
    if (!rules.uses_ancestors() && !user && !owned && !look) {
        return;
    }
    fill_ancestor_facts(control, chain, facts.ancestor_bloom);
    facts.ancestors = chain;
}

// StylePlaceAccess::part and StylePlaceAccess::recipe for a noexcept query
// (Theme::declares_clarity, Theme::resolve_font): a place, a subject, a
// kept row or the ancestor chain may allocate, and a failure to allocate is
// reported at `site` and ends the process (STXC A5; the owner accepts a
// fail-fast stop on exhaustion, MEM52 deviation). The reference is good
// until the next ask of the control's root.
const CompiledThemeRules::Resolution& kept_part_failing_fast(const Control& control, const CompiledThemeRules& rules,
                                                             CompiledThemeRules::PartFacts& facts,
                                                             std::vector<AncestorFacts>& chain,
                                                             CompiledThemeRules::Resolution& scratch,
                                                             const stxlib::Operation site) noexcept {
    try {
        return StylePlaceAccess::part(control, rules, facts, chain, scratch);
    } catch (const std::exception& error) {
        fail_fast(site, error.what());
    }
}

const CompiledThemeRules::RecipeResolution& kept_recipe_failing_fast(const Control& control,
                                                                     const CompiledThemeRules& rules,
                                                                     CompiledThemeRules::PartFacts& facts,
                                                                     std::vector<AncestorFacts>& chain,
                                                                     CompiledThemeRules::RecipeResolution& scratch,
                                                                     const stxlib::Operation site) noexcept {
    try {
        return StylePlaceAccess::recipe(control, rules, facts, chain, scratch);
    } catch (const std::exception& error) {
        fail_fast(site, error.what());
    }
}

} // namespace detail

namespace {

// A preview or a measurement may ask for a dark recipe before the
// control has a window. Its floor and media rules must use the same
// scheme. Once attached, the window supplies all media and user rules.
void set_control_media(const Control& control, const ControlVisualContext& context,
                       CompiledThemeRules::PartFacts& facts) noexcept {
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window == nullptr) {
        facts.media.dark_scheme = context.dark;
        facts.media.forced_colours = context.high_contrast;
        return;
    }
    facts.media = window_media_facts(*window);
    facts.user_rules = (*window).user_theme_rules();
}

// The text colour `control` inherits (T3 P8c, owner decision D7): its
// parent control's cascade result, followed up the tree while that
// inherits too; `fallback` where a control's cascade sets no text colour,
// or sets its initial, or at the root. A step is the ancestor's own kept
// row, through its place (style_place.hpp), in its own facts and states;
// the tree is finite, so the walk ends at the root.
Color inherited_text(const Control& control, const ControlVisualContext& context, Color fallback) {
    Control::Ptr parent = control.parent();
    while (parent != nullptr) {
        const Control& above = *parent;
        CompiledThemeRules::PartFacts facts{};
        facts.control_type = above.anatomy().control_id;
        facts.stable_id = above.stable_id().value();
        facts.classes = above.classes.read();
        facts.inline_rules = above.inline_style_rules();
        facts.look_rules = above.look_rules();
        facts.states = detail::ControlTreeAccess::published_states(above);
        set_control_media(above, context, facts);
        std::vector<AncestorFacts> ancestors{};
        CompiledThemeRules::RecipeResolution fresh{};
        const CompiledThemeRules& rules = above.effective_theme().engine().rules();
        // The row is good until the next ask of the ancestor's root: it is
        // read before the walk takes its next step.
        const CompiledThemeRules::RecipeResolution& fields =
            detail::StylePlaceAccess::recipe(above, rules, facts, ancestors, fresh);
        const RecipeDeclaration* const text = fields.fields[static_cast<std::size_t>(RecipeField::text)];
        if (text == nullptr || (*text).initial) {
            return fallback;
        }
        if (!(*text).inherit) {
            return (*text).colour;
        }
        parent = above.parent();
    }
    return fallback;
}

} // namespace

ResolvedControlRecipe Theme::resolve(const Control& control, ControlVisualRole role,
                                     ControlVisualContext context) const {
    const AnatomyStateSet states = detail::visual_context_states(context);
    ResolvedControlRecipe result = resolve(control, role, context, states);
    return result;
}

void Theme::provenance(const Control& control, ControlVisualRole role, ControlVisualContext context,
                       CompiledThemeRules::PartProvenance& result) const {
    const bool forced = context.high_contrast;
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = control.anatomy().control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.states = detail::ControlGeometryAccess::with_facts(control, detail::visual_context_states(context));
    facts.forced_high_contrast = forced;
    facts.family = control_visual_role_name(role);
    set_control_media(control, context, facts);
    std::vector<AncestorFacts> ancestors{};
    detail::attach_ancestor_facts(control, engine_.rules(), ancestors, facts);
    engine_.rules().resolve_provenance(facts, result);
    result.parameters = {};
    result.parameter_count = 0U;
    if (!forced) {
        return;
    }
    // The pass draws every field no important inline declaration sets, and
    // its colours stand over every declaration's (resolve() above).
    CompiledThemeRules::FieldProvenance pass{};
    pass.level = CascadeLevel::forced_high_contrast;
    pass.layer = ThemeLayer::forced_high_contrast;
    const stx::Array<RecipeField, 12> pass_colours{RecipeField::text,        RecipeField::outline_colour,
                                                   RecipeField::text_shadow, RecipeField::muted_text,
                                                   RecipeField::glyph,       RecipeField::default_outline_colour,
                                                   RecipeField::fill_text,   RecipeField::scrim_colour,
                                                   RecipeField::fill_colour, RecipeField::stroke_colour,
                                                   RecipeField::halo_colour, RecipeField::texture_layers};
    for (const RecipeField field : pass_colours.view()) {
        result.recipe_fields[static_cast<std::size_t>(field)] = pass;
    }
    for (CompiledThemeRules::FieldProvenance& field : result.recipe_fields) {
        if (!field.authored) {
            field = pass;
        }
    }
    for (CompiledThemeRules::FieldProvenance& field : result.materials) {
        if (!field.authored) {
            field = pass;
        }
    }
}

void Theme::part_provenance(const Control& control, const PartQuery& query,
                            CompiledThemeRules::Resolution& resolution,
                            CompiledThemeRules::PartProvenance& provenance) const {
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = query.control_type.empty() ? control.anatomy().control_id : query.control_type;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.part = query.part;
    facts.role = query.role;
    facts.states = detail::ControlGeometryAccess::with_facts(control, query.states);
    facts.family = control_visual_role_name(query.family);
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window != nullptr) {
        facts.media = window_media_facts(*window);
    }
    if (window != nullptr) {
        facts.user_rules = (*window).user_theme_rules();
    }
    std::vector<AncestorFacts> ancestors{};
    detail::attach_ancestor_facts(control, engine_.rules(), ancestors, facts);
    resolution = engine_.rules().resolve(facts);
    engine_.rules().resolve_provenance(facts, provenance);
}

ResolvedFont Theme::resolve_font(const Control& control, FontSpec own) const noexcept {
    // The control's effective theme keeps its answer with the control's
    // place (style_place.hpp); another theme resolves afresh and keeps
    // nothing, since the place's answers are the effective theme's.
    // It keeps it only inside the resolution writing scope; a read outside
    // it that finds none resolves fresh and is counted
    // (kept_resolutions.hpp).
    const bool effective = this == &control.effective_theme();
    ResolvedFont kept{};
    if (effective && detail::StylePlaceAccess::kept_font(control, own, kept)) {
        return kept;
    }
    const AnatomyStateSet states = detail::visual_context_states(ControlVisualContext{});
    const ResolvedFont result = resolve_font(control, own, {}, states);
    if (!effective) {
        return result;
    }
    if (detail::resolution_writing(control)) {
        detail::StylePlaceAccess::keep_font(control, own, result);
    } else {
        detail::StylePlaceAccess::ask_font(control, own);
        detail::note_fresh_resolution(control, "font", std::string_view{}, control.anatomy().control_id, states);
    }
    return result;
}

ResolvedFont Theme::resolve_font(const Control& control, FontSpec own, std::string_view part,
                                 AnatomyStateSet states) const noexcept {
    ResolvedFont result{};
    result.font = own;
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = control.anatomy().control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.part = part;
    facts.states = states;
    const Window* const window = control.attached_window();
    if (window != nullptr) {
        facts.media = window_media_facts(*window);
    }
    if (window != nullptr) {
        facts.user_rules = (*window).user_theme_rules();
    }
    // The control's kept row (style_place.hpp), which attaches the
    // ancestors only where the cascade reads them. Nothing else asks the
    // root while the row is read.
    std::vector<AncestorFacts> ancestors{};
    CompiledThemeRules::RecipeResolution fresh{};
    const CompiledThemeRules::RecipeResolution& fields =
        detail::kept_recipe_failing_fast(control, engine_.rules(), facts, ancestors, fresh, "theme.resolve_font");
    if (!fields.authored) {
        return result;
    }
    ResolvedFont themed = result;
    const std::size_t first = static_cast<std::size_t>(RecipeField::font_family);
    for (std::size_t index = 0U; index < font_field_count; ++index) {
        const RecipeField field = static_cast<RecipeField>(first + index);
        const RecipeDeclaration* const declaration = detail::set_recipe_field(fields, field);
        if (declaration == nullptr) {
            continue;
        }
        themed.themed[index] = true;
        themed.levels[index] = fields.levels[first + index];
    }
    // The size before the spacing, whose em is the resolved size.
    const RecipeDeclaration* const family = detail::set_recipe_field(fields, RecipeField::font_family);
    if (family != nullptr) {
        themed.font.role = (*family).font_role;
        themed.font.family = (*family).font_family;
        themed.font.stack = (*family).font_stack;
    }
    const RecipeDeclaration* const size = detail::set_recipe_field(fields, RecipeField::font_size);
    if (size != nullptr) {
        double resolved = (*size).number;
        if (!(*size).em_lengths.empty()) {
            resolved += (*size).em_lengths[0] * own.size;
        }
        themed.font.size = resolved;
    }
    const RecipeDeclaration* const weight = detail::set_recipe_field(fields, RecipeField::font_weight);
    if (weight != nullptr) {
        themed.font.weight = static_cast<std::uint16_t>((*weight).number);
    }
    const RecipeDeclaration* const style = detail::set_recipe_field(fields, RecipeField::font_style);
    if (style != nullptr) {
        themed.font.italic = (*style).italic;
    }
    const RecipeDeclaration* const spacing = detail::set_recipe_field(fields, RecipeField::letter_spacing);
    if (spacing != nullptr) {
        double resolved = (*spacing).number;
        if (!(*spacing).em_lengths.empty()) {
            resolved += (*spacing).em_lengths[0] * themed.font.size;
        }
        themed.font.letter_spacing = resolved;
    }
    const bool sized =
        themed.font.size >= minimum_rule_font_size && themed.font.size <= maximum_rule_font_size;
    if (!sized || !valid_font_spec(themed.font)) {
        return result;
    }
    return themed;
}

stxlib::Optional<BackdropChain> Theme::window_backdrop_chain(const Window& window) const noexcept {
    const Control::Ptr root = window.root();
    CompiledThemeRules::PartFacts facts{};
    facts.surface = SurfaceKind::window;
    facts.stable_id = (*root).stable_id().value();
    facts.classes = (*root).classes.read();
    facts.media = window_media_facts(window);
    facts.user_rules = window.user_theme_rules();
    const BackdropDeclaration* const declared = engine_.rules().resolve_backdrop(facts);
    if (declared == nullptr || (*declared).length == 0U) {
        return stxlib::Optional<BackdropChain>::none();
    }
    // The compiler and add_backdrop admitted the declaration, and the two
    // chains share their capacity and ranges, so every operation appends.
    static_assert(BackdropDeclaration::maximum_steps == BackdropChain::maximum_operations);
    BackdropChain chain{};
    for (std::size_t index = 0U; index < (*declared).length; ++index) {
        const BackdropStep& step = (*declared).steps[index];
        BackdropOperation operation = BackdropOperation::tint(step.colour);
        if (step.kind == BackdropStepKind::blur) {
            operation = BackdropOperation::blur(step.amount);
        }
        if (step.kind == BackdropStepKind::saturate) {
            operation = BackdropOperation::saturate(step.amount);
        }
        static_cast<void>(chain.append(operation));
    }
    if (!backdrop_chain_valid(chain)) {
        return stxlib::Optional<BackdropChain>::none();
    }
    const stxlib::Optional<BackdropChain> result = stxlib::Optional<BackdropChain>::of(chain);
    return result;
}

BandDeclaration Theme::window_band(const Window& window) const noexcept {
    const Control::Ptr root = window.root();
    CompiledThemeRules::PartFacts facts{};
    facts.surface = SurfaceKind::window;
    facts.stable_id = (*root).stable_id().value();
    facts.classes = (*root).classes.read();
    facts.media = window_media_facts(window);
    facts.user_rules = window.user_theme_rules();
    const BandDeclaration declared = engine_.rules().resolve_band(facts);
    return declared;
}

std::shared_ptr<const PaintGroupEffect> Theme::control_content_effect(const Control& control) const {
    // No rule set the control is styled by declares a content effect: no
    // cascade runs, and the control has none. The window asks this for
    // every control it owes paint damage, so this is the common answer.
    const SurfaceRoot* const root = control.attached_surface_root();
    const CompiledThemeRules* const user = root == nullptr ? nullptr : (*root).user_theme_rules();
    const CompiledThemeRules* const owned = control.inline_style_rules();
    const CompiledThemeRules* const look = control.look_rules();
    const bool declares = engine_.rules().has_content_effects() ||
                          (user != nullptr && (*user).has_content_effects()) ||
                          (owned != nullptr && (*owned).has_content_effects()) ||
                          (look != nullptr && (*look).has_content_effects());
    if (!declares) {
        return nullptr;
    }
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = control.anatomy().control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = owned;
    facts.look_rules = look;
    facts.states = detail::ControlTreeAccess::published_states(control);
    if (root != nullptr) {
        facts.media = window_media_facts(*root);
    }
    facts.user_rules = user;
    const CompiledThemeRules& rules = engine_.rules();
    std::vector<AncestorFacts> ancestors{};
    detail::attach_ancestor_facts(control, rules, ancestors, facts);
    std::array<const MaterialDeclaration*, material_field_count> fields{};
    rules.resolve_content_effect(facts, fields);
    bool declared = false;
    for (const MaterialDeclaration* const field : fields) {
        if (field != nullptr && !(*field).initial) {
            declared = true;
        }
    }
    if (!declared) {
        return nullptr;
    }
    // The masks' gradients are resolved for the control's size, the
    // group's box in its usual case (a subtree overflowing the control
    // widens the group, not the gradients).
    const Rect bounds = control.committed_arranged_bounds();
    SurfaceMaterial material{};
    assemble_material(SurfaceMaterial{}, fields, Size{bounds.width, bounds.height}, material);
    PaintGroupEffect effect{};
    effect.colour_filter = material.colour_filter;
    effect.blur = material.filter_blur;
    effect.masks = material.masks;
    const bool empty = !effect.colour_filter && !(effect.blur > 0.0) && effect.masks.empty();
    if (empty || !valid_paint_group_effect(effect)) {
        return nullptr;
    }
    const std::shared_ptr<const PaintGroupEffect> shared = gui_forms::detail::make_library_shared<const PaintGroupEffect>(std::move(effect));
    return shared;
}

namespace {

// Whether `rules`' cascade for `control` declares the control clear
// (Theme::declares_clarity), from the control's kept row.
bool clarity_declared(const Control& control, const CompiledThemeRules& rules) noexcept {
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = control.anatomy().control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.states = detail::visual_context_states(ControlVisualContext{});
    const Window* const window = control.attached_window();
    if (window != nullptr) {
        facts.media = window_media_facts(*window);
    }
    if (window != nullptr) {
        facts.user_rules = (*window).user_theme_rules();
    }
    // The control's kept row (style_place.hpp), which attaches the
    // ancestors only where the cascade reads them. Nothing else asks the
    // root while the row is read.
    std::vector<AncestorFacts> ancestors{};
    CompiledThemeRules::Resolution fresh{};
    const CompiledThemeRules::Resolution& resolution = detail::kept_part_failing_fast(
        control, rules, facts, ancestors, fresh, "theme.declares_clarity");
    if (!resolution.materials_authored) {
        return false;
    }
    const MaterialDeclaration* const colour =
        resolution.materials[static_cast<std::size_t>(MaterialField::background_colour)];
    const MaterialDeclaration* const layers = resolution.materials[static_cast<std::size_t>(MaterialField::fills)];
    if (colour == nullptr || layers == nullptr || (*colour).initial || (*layers).initial) {
        return false;
    }
    if ((*colour).colour.alpha != 0U) {
        return false;
    }
    // Every declared layer must show nothing: a solid layer of alpha 0.
    for (const MaterialFillLayer& layer : (*layers).fills) {
        const bool invisible = layer.kind == MaterialFillKind::solid && layer.color.alpha == 0U;
        if (!invisible) {
            return false;
        }
    }
    return true;
}

} // namespace

bool Theme::declares_clarity(const Control& control) const noexcept {
    // The control's effective theme keeps its answer with the control's
    // place (style_place.hpp), as resolve_font does; another theme
    // resolves afresh and keeps nothing.
    // It keeps it only inside the resolution writing scope; a read outside
    // it that finds none resolves fresh and is counted.
    const bool effective = this == &control.effective_theme();
    bool kept = false;
    if (effective && detail::StylePlaceAccess::kept_clarity(control, kept)) {
        return kept;
    }
    const bool clear = clarity_declared(control, engine_.rules());
    if (!effective) {
        return clear;
    }
    if (detail::resolution_writing(control)) {
        detail::StylePlaceAccess::keep_clarity(control, clear);
    } else {
        detail::note_fresh_resolution(control, "clarity", std::string_view{}, control.anatomy().control_id,
                                      AnatomyStateSet{});
    }
    return clear;
}

ResolvedControlRecipe Theme::resolve(const Control& control, ControlVisualRole role, ControlVisualContext context,
                                     AnatomyStateSet states) const {
    ResolvedControlRecipe result = resolve(control, role, context, states, std::string_view{});
    return result;
}

ResolvedControlRecipe Theme::resolve(const Control& control, ControlVisualRole role, ControlVisualContext context,
                                     AnatomyStateSet states, std::string_view part) const {
    ResolvedControlRecipe result = resolve(control, role, context, states, part, std::string_view{});
    return result;
}

ResolvedControlRecipe Theme::resolve(const Control& control, ControlVisualRole role, ControlVisualContext context,
                                     AnatomyStateSet states, std::string_view part,
                                     std::string_view control_type) const {
    // The control's kept result in these facts (N90), else the cascade's,
    // kept only inside the resolution writing scope (the settle and the
    // frame); a read outside it resolves fresh, keeps nothing and is
    // counted (kept_resolutions.hpp).
    const bool writing = detail::resolution_writing(control);
    const detail::KeptResolutions* const found =
        writing ? &detail::kept_resolutions_of(control) : detail::current_kept_resolutions(control);
    const detail::KeptPlacement placement = detail::kept_placement_of(control, engine_.rules());
    const std::vector<detail::KeptRecipe> none{};
    const std::vector<detail::KeptRecipe>& entries = found == nullptr ? none : (*found).recipes;
    for (const detail::KeptRecipe& entry : entries) {
        const bool same = entry.resolver == this && entry.placement == placement && entry.role == role &&
                          entry.context == context && entry.states == states && entry.part == part &&
                          entry.control_type == control_type;
        if (!same) {
            continue;
        }
        // What the ancestors pass down: no style change in the root since,
        // and their states as they were.
        if (entry.reads_ancestor_states && (!detail::same_style_generation(entry.placement, placement) ||
                                            !detail::ancestor_states_match(control, entry.ancestor_states))) {
            continue;
        }
        if (detail::published_checking()) {
            bool fresh_reads = false;
            const ResolvedControlRecipe fresh =
                resolve_from_rules(control, role, context, states, part, control_type, ThemeItem{}, fresh_reads);
            detail::check_kept_recipe(control, entry, fresh);
        }
        return entry.recipe;
    }
    bool reads_ancestor_states = false;
    ResolvedControlRecipe resolved =
        resolve_from_rules(control, role, context, states, part, control_type, ThemeItem{}, reads_ancestor_states);
    if (!writing) {
        detail::note_fresh_resolution(control, "recipe", part, control_type, states);
        return resolved;
    }
    detail::KeptResolutions& kept = detail::kept_storage_of(control);
    if (kept.recipes.size() >= detail::maximum_kept_recipes) {
        detail::clear_full_entries(kept, kept.recipes);
    }
    detail::KeptRecipe entry{this,
                             placement,
                             role,
                             context,
                             states,
                             std::string(part),
                             std::string(control_type),
                             reads_ancestor_states,
                             {},
                             resolved};
    if (reads_ancestor_states) {
        detail::fill_ancestor_states(control, entry.ancestor_states);
    }
    // Whether the window's activity enters this recipe (kept_resolutions.hpp):
    // resolved once more under the other activity, in a resting state only.
    if (detail::activity_shows(states) &&
        (context.surface == ControlSurfaceState::normal || context.surface == ControlSurfaceState::deactivated)) {
        ControlVisualContext other_context = context;
        other_context.surface = context.surface == ControlSurfaceState::normal ? ControlSurfaceState::deactivated
                                                                               : ControlSurfaceState::normal;
        bool other_reads = false;
        const ResolvedControlRecipe other = resolve_from_rules(control, role, other_context,
                                                               detail::with_activity_flipped(states), part,
                                                               control_type, ThemeItem{}, other_reads);
        entry.reads_activity = !detail::same_recipe(resolved, other);
    }
    kept.recipes.push_back(std::move(entry));
    detail::publish_activity_reading(control, kept);
    return resolved;
}

ResolvedControlRecipe Theme::resolve(const Control& control, ControlVisualRole role, ControlVisualContext context,
                                     AnatomyStateSet states, std::string_view part, std::string_view control_type,
                                     const ThemeItem& item) const {
    if (item.id.empty() && item.classes.empty()) {
        ResolvedControlRecipe plain = resolve(control, role, context, states, part, control_type);
        return plain;
    }
    bool reads_ancestor_states = false;
    ResolvedControlRecipe resolved =
        resolve_from_rules(control, role, context, states, part, control_type, item, reads_ancestor_states);
    return resolved;
}

namespace {

// Font declarations are consumed by resolve_font. They alone do not
// alter the material, metrics or ink of a resolved paint recipe.
bool paints_recipe_field(const RecipeDeclaration* field) noexcept {
    if (field == nullptr) {
        return false;
    }
    const RecipeField kind = (*field).field;
    const bool paints = kind < RecipeField::font_family || kind > RecipeField::letter_spacing;
    return paints;
}

bool paints_actuator(const RecipeDeclaration* field) noexcept {
    const bool paints = paints_recipe_field(field) && (*field).field != RecipeField::minimum_inline_size &&
                        (*field).field != RecipeField::minimum_block_size;
    return paints;
}

// Layout and paint present identical facts to the cascade. All names
// borrow the caller's control, item or query for the current resolution.
void describe_part(const Control& control, ControlVisualRole role, AnatomyStateSet states,
                   std::string_view part, std::string_view control_type, const ThemeItem& item,
                   const ControlVisualContext& context, CompiledThemeRules::PartFacts& facts) {
    facts.control_type = control_type.empty() ? control.anatomy().control_id : control_type;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.part = part;
    facts.states = detail::ControlGeometryAccess::with_facts(control, states);
    facts.forced_high_contrast = context.high_contrast;
    facts.family = control_visual_role_name(role);
    facts.item_id = item.id;
    facts.item_classes = item.classes;
    set_control_media(control, context, facts);
}

} // namespace

ResolvedControlRecipe detail::actuator_ink(const Control& control, ControlVisualRole role,
                                             ControlVisualContext context, AnatomyStateSet states,
                                             std::string_view part, std::string_view control_type) {
    const Theme& theme = control.effective_theme();
    // The frame's resolution scope already keeps its recipes. Direct
    // paints can borrow the floor for a size-only declaration without
    // allocating a copy of its paint layers.
    if (!resolution_writing(control) && !context.high_contrast) {
        CompiledThemeRules::PartFacts facts{};
        describe_part(control, role, states, part, control_type, {}, context, facts);
        std::vector<AncestorFacts> ancestors{};
        CompiledThemeRules::RecipeResolution fresh{};
        const CompiledThemeRules::RecipeResolution& fields =
            StylePlaceAccess::recipe(control, theme.engine().rules(), facts, ancestors, fresh);
        if (std::none_of(fields.fields.begin(), fields.fields.end(), paints_actuator)) {
            return ResolvedControlRecipe(theme.resolve(role, context));
        }
    }
    ResolvedControlRecipe answer = theme.resolve(control, role, context, states, part, control_type);
    return answer;
}

// Reading a size does not require a paint recipe. In particular PageStrip
// tests the overflow target when checking its cached layout, including on
// each tab's paint path. Do not clone gradient stops or shadow layers there.
Size detail::minimum_part_size(const Control& control, ControlVisualRole role,
                               std::string_view part, ControlVisualContext context) {
    const Theme& theme = control.effective_theme();
    const ControlPartMetrics& floor = theme.resolve(role, context).part_metrics;
    Size result{floor.minimum_inline_size.value_or(0.0), floor.minimum_block_size.value_or(0.0)};
    if (context.high_contrast && control.inline_style_rules() == nullptr) {
        return result;
    }
    CompiledThemeRules::PartFacts facts{};
    describe_part(control, role, {}, part, {}, {}, context, facts);
    std::vector<AncestorFacts> ancestors{};
    CompiledThemeRules::RecipeResolution fresh{};
    const CompiledThemeRules::RecipeResolution& fields =
        StylePlaceAccess::recipe(control, theme.engine().rules(), facts, ancestors, fresh);
    const RecipeDeclaration* const width = set_recipe_field(fields, RecipeField::minimum_inline_size);
    const RecipeDeclaration* const height = set_recipe_field(fields, RecipeField::minimum_block_size);
    if ((width != nullptr && !(*width).em_lengths.empty()) || (height != nullptr && !(*height).em_lengths.empty())) {
        // Relative lengths need the effective font and its inheritance.
        const ResolvedControlRecipe full = theme.resolve(control, role, context, {}, part);
        const ControlPartMetrics& metrics = full.recipe().part_metrics;
        result.width = metrics.minimum_inline_size.value_or(0.0);
        result.height = metrics.minimum_block_size.value_or(0.0);
        return result;
    }
    if (width != nullptr) {
        result.width = (*width).number;
    }
    if (height != nullptr) {
        result.height = (*height).number;
    }
    return result;
}

ResolvedControlRecipe Theme::resolve_from_rules(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context, AnatomyStateSet states,
                                                std::string_view part, std::string_view control_type,
                                                const ThemeItem& item, bool& reads_ancestor_states) const {
    reads_ancestor_states = false;
    const ControlVisualRecipe& floor = resolve(role, context);
    // Forced high contrast is the engine's own pass (E1): the built-in
    // recipe's high-contrast records draw the part, under the non-colour
    // fields of an important inline style alone.
    const bool forced = context.high_contrast;
    if (forced && control.inline_style_rules() == nullptr) {
        return ResolvedControlRecipe(floor);
    }
    CompiledThemeRules::PartFacts facts{};
    describe_part(control, role, states, part, control_type, item, context, facts);
    // The control's kept rows (style_place.hpp), which attach the
    // ancestors only where a cascade reads them.
    std::vector<AncestorFacts> ancestors{};
    CompiledThemeRules::RecipeResolution fresh_fields{};
    CompiledThemeRules::RecipeResolution fields =
        detail::StylePlaceAccess::recipe(control, engine_.rules(), facts, ancestors, fresh_fields);
    if (forced) {
        // The pass's colours stand over every declaration's, and it draws
        // no text shadow.
        fields.fields[static_cast<std::size_t>(RecipeField::text)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::outline_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::text_shadow)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::muted_text)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::glyph)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::fill_text)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::default_outline_colour)] = nullptr;
        // Forced high contrast draws no edge shadow, and the tapered edge and
        // lip in the pass's colours.
        fields.fields[static_cast<std::size_t>(RecipeField::edge_shadow_width)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::edge_shadow_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::taper_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::flare_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::scrim_colour)] = nullptr;
        // The stripes take the pass's colours too: no authored band or
        // ground colour.
        fields.fields[static_cast<std::size_t>(RecipeField::stripe_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::stripe_ground_colour)] = nullptr;
        // A canvas part takes the pass's plate, edge and focus colour, and
        // draws no texture.
        fields.fields[static_cast<std::size_t>(RecipeField::fill_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::stroke_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::halo_colour)] = nullptr;
        fields.fields[static_cast<std::size_t>(RecipeField::texture_layers)] = nullptr;
        bool any = false;
        for (const RecipeDeclaration* field : fields.fields) {
            any = any || field != nullptr;
        }
        fields.authored = any;
    }
    if (!fields.authored || std::none_of(fields.fields.begin(), fields.fields.end(), paints_recipe_field)) {
        return ResolvedControlRecipe(floor);
    }
    // The text colour first (T3 P8c): an inherited one is the parent
    // control's, and currentcolor names the result.
    Color text = floor.text;
    const RecipeDeclaration* const written = detail::set_recipe_field(fields, RecipeField::text);
    if (written != nullptr && (*written).inherit) {
        reads_ancestor_states = true;
    }
    if (written != nullptr) {
        text = (*written).inherit ? inherited_text(control, context, floor.text) : (*written).colour;
    }
    // The fields relative to the control, copied: an inherited text colour,
    // currentcolor, and lengths in em at the control's em.
    // At most two copies per field (darkened, then made relative), and one
    // per part rule's winner (named_part_fields, scaled to em): the reserve
    // keeps every pointer into the copies valid.
    std::vector<RecipeDeclaration> scaled{};
    scaled.reserve(recipe_field_count * 3U);
    // A theme that derives its dark variant writes its rules in light terms:
    // in dark, a dark ink a rule authors for text (a named part's, such as a
    // selected Ribbon tab's label) turns to the dark variant's ink by the
    // primitives' rule, rather than staying light-scheme ink on a dark face.
    // A light text colour (white on the File tab) is kept: the derivation
    // would darken it as a face. An inherited colour and currentcolor are
    // the resolved text already.
    if (context.dark && definition().dark_variant == ThemeDarkVariant::derived) {
        for (const RecipeDeclaration*& field : fields.fields) {
            if (field == nullptr || (*field).initial || (*field).inherit || (*field).current_colour) {
                continue;
            }
            // A part's shape colours (the folder edge's keyline, its shadow
            // and the lip) lie beside the face and darken with it: the
            // keyline as a dark outer edge, the shadow as a shade and the
            // lip as the face. Each keeps its alpha.
            const RecipeField shape_field = (*field).field;
            const bool shape_colour = shape_field == RecipeField::taper_colour ||
                                      shape_field == RecipeField::edge_shadow_colour ||
                                      shape_field == RecipeField::flare_colour;
            if (shape_colour) {
                const Color light = (*field).colour;
                detail::DarkColourClass shape_class = detail::DarkColourClass::shade;
                if (shape_field == RecipeField::taper_colour) {
                    shape_class = detail::DarkColourClass::deep_line;
                }
                Color dark = detail::dark_colour(light, shape_class);
                if (shape_field == RecipeField::flare_colour) {
                    dark = detail::dark_parameter_colour(light, (*field).origin, role);
                }
                scaled.push_back(*field);
                RecipeDeclaration& darkened = scaled.back();
                darkened.colour = Color::rgba(dark.red, dark.green, dark.blue, light.alpha);
                field = &darkened;
                continue;
            }
            if (recipe_field_colour_position((*field).field) != ColourPosition::text) {
                continue;
            }
            const Color light = (*field).colour;
            const Color dark = detail::dark_parameter_colour(light, (*field).origin, role);
            if (!(detail::relative_luminance(dark) > detail::relative_luminance(light))) {
                continue;
            }
            scaled.push_back(*field);
            RecipeDeclaration& darkened = scaled.back();
            darkened.colour = dark;
            field = &darkened;
        }
        const RecipeDeclaration* const ink = detail::set_recipe_field(fields, RecipeField::text);
        if (ink != nullptr && !(*ink).inherit && !(*ink).current_colour) {
            text = (*ink).colour;
        }
    }
    bool reads_em = false;
    for (const RecipeDeclaration*& field : fields.fields) {
        if (field == nullptr || (*field).initial) {
            continue;
        }
        const bool relative = (*field).inherit || (*field).current_colour || !(*field).em_lengths.empty();
        if (!relative) {
            continue;
        }
        scaled.push_back(*field);
        RecipeDeclaration& copy = scaled.back();
        if (copy.inherit || copy.current_colour) {
            copy.colour = text;
        }
        copy.inherit = false;
        copy.current_colour = false;
        if (!copy.em_lengths.empty()) {
            reads_em = true;
        }
        field = &copy;
    }
    // A part rule's winner (a canvas part's stroke width) in em, copied
    // likewise; the copy is a number and darkens with nothing.
    for (const RecipeDeclaration*& field : fields.named_part_fields) {
        if (field == nullptr || (*field).initial || (*field).em_lengths.empty()) {
            continue;
        }
        scaled.push_back(*field);
        field = &scaled.back();
        reads_em = true;
    }
    if (reads_em) {
        CompiledThemeRules::Resolution fresh_part{};
        const FontDeclaration font =
            detail::StylePlaceAccess::part(control, engine_.rules(), facts, ancestors, fresh_part).font;
        if (font.inherit) {
            reads_ancestor_states = true;
        }
        const double em = text_role_em(control, resolved_text_role(control, font));
        for (RecipeDeclaration& field : scaled) {
            add_recipe_em(field, em);
        }
    }
    ControlVisualRecipe authored = floor;
    detail::apply_recipe_fields(fields, authored);
    // A disabled control's text a stateless rule set follows the state
    // rule (gui-study item 27).
    detail::apply_disabled_text(structure().state_layers, fields, authored);
    if (!valid_control_visual_recipe(authored)) {
        return ResolvedControlRecipe(floor);
    }
    const std::size_t text_position = static_cast<std::size_t>(RecipeField::text);
    const bool important_text = fields.fields[text_position] != nullptr &&
                                fields.levels[text_position] >= CascadeLevel::important_user_theme;
    const std::size_t glyph_position = static_cast<std::size_t>(RecipeField::glyph);
    const bool important_glyph = fields.fields[glyph_position] != nullptr &&
                                 fields.levels[glyph_position] >= CascadeLevel::important_user_theme;
    return ResolvedControlRecipe(floor, std::move(authored), important_text, important_glyph);
}

} // namespace gui_forms

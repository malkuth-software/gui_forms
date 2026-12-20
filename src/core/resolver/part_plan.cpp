#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "ancestor_facts.hpp"
#include "../control/control/control_tree_access.hpp"
#include "kept_resolutions.hpp"
#include "style_place.hpp"
#include "../engine/theme_engine/theme_engine_helpers.hpp"
#include "../engine/part_painting/built_in_recipe.hpp"
#include "../theme/dark_variant/dark_variant.hpp"
#include "../theme/theme/forced_high_contrast.hpp"
#include "../failure/fail_fast.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The values a part is drawn with must have the same bits on every host,
// as in theme_engine.cpp: no fused multiply-add in the reference
// arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner 2026-11-16).
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

// A part's plan for one control (style resolver): the text role a
// control's font resolves to, and ThemeEngine::plan, kept per control
// (kept_resolutions.hpp), with the cascade it runs. Moved from
// src/core/engine/theme_engine/theme_engine.cpp, whose painting draws
// what the plan decides.

namespace gui_forms {

TextRole resolved_text_role(const Control& control, FontDeclaration font) {
    // Each step reads one control's own rules; the tree is finite, so the
    // walk ends at the root. A step is the ancestor's own kept row, through
    // its place (style_place.hpp), in its own facts and states.
    Control::Ptr parent = control.parent();
    while (font.inherit) {
        if (parent == nullptr) {
            return TextRole::ui;
        }
        const Control& above = *parent;
        CompiledThemeRules::PartFacts facts{};
        facts.control_type = above.anatomy().control_id;
        facts.stable_id = above.stable_id().value();
        facts.classes = above.classes.read();
        facts.inline_rules = above.inline_style_rules();
        facts.look_rules = above.look_rules();
        facts.states = detail::ControlTreeAccess::published_states(above);
        const SurfaceRoot* const window = above.attached_surface_root();
        if (window != nullptr) {
            facts.media = window_media_facts(*window);
        }
        if (window != nullptr) {
            facts.user_rules = (*window).user_theme_rules();
        }
        std::vector<AncestorFacts> ancestors{};
        CompiledThemeRules::Resolution fresh{};
        // The font is copied out: the row is good until the next ask of
        // the ancestor's root.
        const CompiledThemeRules& rules = above.effective_theme().engine().rules();
        font = detail::StylePlaceAccess::part(above, rules, facts, ancestors, fresh).font;
        parent = above.parent();
    }
    return font.role;
}

ThemeEngine::PartPlan ThemeEngine::plan(const Control& control, const PartPaint& painted) const noexcept {
    // The part's states with the control's relation facts (layout study
    // 9.5), so that a kept plan is told apart by its facts too.
    PartPaint part = painted;
    part.states = detail::ControlGeometryAccess::with_facts(control, painted.states);
    bool reads_ancestor_states = false;
    const SurfaceRoot* const window = control.attached_surface_root();
    if (rules_.empty() || window == nullptr || !part_bounds_paintable(part.bounds)) {
        const PartPlan unkept = plan_from_rules(control, part, reads_ancestor_states);
        return unkept;
    }
    // The control's kept plan in these facts (N1), else the cascade's, kept
    // only inside the resolution writing scope (the settle and the frame):
    // each paint asks for the same part's plan. A read outside it resolves
    // fresh, keeps nothing and is counted (kept_resolutions.hpp). Keeping
    // allocates; where it cannot, the plan is made and not kept.
    try {
        const bool writing = detail::resolution_writing(control);
        const detail::KeptResolutions* const found =
            writing ? &detail::kept_resolutions_of(control) : detail::current_kept_resolutions(control);
        const std::vector<detail::KeptPlan> none{};
        const std::vector<detail::KeptPlan>& entries = found == nullptr ? none : (*found).plans;
        const detail::KeptPlacement placement = detail::kept_placement_of(control, rules_);
        const std::string_view control_type = part.control_type;
        const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
        const ControlVisualContext context = part_visual_context(control, part.states);
        for (const detail::KeptPlan& entry : entries) {
            const bool same = entry.resolver == this && entry.placement == placement && entry.role == part.role &&
                              entry.states == part.states && entry.family == part.family &&
                              entry.context == context && entry.width == part.bounds.width &&
                              entry.height == part.bounds.height && entry.control_type == control_type &&
                              entry.part == part_name;
            if (!same) {
                continue;
            }
            // What the ancestors pass down: no style change in the root
            // since, and their states as they were.
            if (entry.reads_ancestor_states && (!detail::same_style_generation(entry.placement, placement) ||
                                                !detail::ancestor_states_match(control, entry.ancestor_states))) {
                continue;
            }
            if (detail::published_checking()) {
                bool fresh_reads = false;
                const PartPlan fresh = plan_from_rules(control, part, fresh_reads);
                detail::check_kept_plan(control, entry, fresh);
            }
            return entry.plan;
        }
        const PartPlan made = plan_from_rules(control, part, reads_ancestor_states);
        if (!writing) {
            detail::note_fresh_resolution(control, "plan", part_name, control_type, part.states);
            return made;
        }
        detail::KeptResolutions& kept = detail::kept_storage_of(control);
        if (kept.plans.size() >= detail::maximum_kept_plans) {
            detail::clear_full_entries(kept, kept.plans);
        }
        detail::KeptPlan entry{};
        entry.resolver = this;
        entry.placement = placement;
        entry.control_type = std::string(control_type);
        entry.part = std::string(part_name);
        entry.role = part.role;
        entry.states = part.states;
        entry.family = part.family;
        entry.context = context;
        entry.width = part.bounds.width;
        entry.height = part.bounds.height;
        entry.reads_ancestor_states = reads_ancestor_states;
        if (reads_ancestor_states) {
            detail::fill_ancestor_states(control, entry.ancestor_states);
        }
        entry.plan = made;
        // Whether the window's activity enters this plan (kept_resolutions.hpp).
        if (detail::activity_shows(part.states)) {
            PartPaint other_part = part;
            other_part.states = detail::with_activity_flipped(part.states);
            bool other_reads = false;
            const PartPlan other = plan_from_rules(control, other_part, other_reads);
            entry.reads_activity = !detail::same_plan(made, other);
        }
        kept.plans.push_back(std::move(entry));
        detail::publish_activity_reading(control, kept);
        return made;
    } catch (const std::bad_alloc&) {
        const PartPlan unkept = plan_from_rules(control, part, reads_ancestor_states);
        return unkept;
    } catch (const std::length_error&) {
        const PartPlan unkept = plan_from_rules(control, part, reads_ancestor_states);
        return unkept;
    }
}

ThemeEngine::PartPlan ThemeEngine::plan_from_rules(const Control& control, const PartPaint& part,
                                                   bool& reads_ancestor_states) const noexcept {
    // Planning allocates (facts, ancestor lists); failing to allocate on the
    // paint path is exhaustion, reported and stopped (the owner accepts a
    // fail-fast stop on it; STXC A5).
    try {
        reads_ancestor_states = false;
        PartPlan result{};
        if (rules_.empty()) {
            return result;
        }
        const SurfaceRoot* const window = control.attached_surface_root();
        if (window == nullptr || !part_bounds_paintable(part.bounds)) {
            result.drawing = PartDrawing::not_paintable;
            return result;
        }
        CompiledThemeRules::PartFacts facts{};
        facts.control_type = part.control_type.empty() ? control.anatomy().control_id : part.control_type;
        facts.stable_id = control.stable_id().value();
        facts.classes = control.classes.read();
        facts.inline_rules = control.inline_style_rules();
        facts.look_rules = control.look_rules();
        if (part.key.present()) {
            facts.part = (*part.key.value()).part;
        }
        facts.role = part.role;
        // With the control's relation facts (layout study 9.5); plan()
        // merged them already, and the merge is idempotent.
        facts.states = detail::ControlGeometryAccess::with_facts(control, part.states);
        facts.family = control_visual_role_name(part.family);
        facts.media = window_media_facts(*window);
        facts.user_rules = (*window).user_theme_rules();
        // The control's kept rows (style_place.hpp), which attach the
        // ancestors only where a cascade reads them.
        std::vector<AncestorFacts> ancestors{};
        CompiledThemeRules::Resolution fresh{};
        // Forced high contrast's pass (E1): only an important inline style's
        // drawing stands over it.
        const ControlVisualContext context = part_visual_context(control, part.states);
        facts.forced_high_contrast = context.high_contrast;
        result.resolution = detail::StylePlaceAccess::part(control, rules_, facts, ancestors, fresh);
        if (context.high_contrast) {
            // The pass leaves out every theme rule, so the fields a content
            // part shows (show_content_in_high_contrast) are resolved again
            // without it.
            facts.forced_high_contrast = false;
            const CompiledThemeRules::Resolution& unforced =
                detail::StylePlaceAccess::part(control, rules_, facts, ancestors, fresh);
            result.content_materials = unforced.materials;
            result.content_materials_authored = unforced.materials_authored;
        }
        if (result.resolution.outcome == CompiledThemeRules::Outcome::role_mismatch) {
            result.drawing = PartDrawing::role_mismatch;
            return result;
        }
        if (result.resolution.outcome != CompiledThemeRules::Outcome::primitive) {
            if (context.high_contrast) {
                result.drawing = PartDrawing::forced_high_contrast;
            }
            return result;
        }
        if (result.resolution.parameters_read_em) {
            // A number parameter in em, at the part's em within its range (P8c).
            if (result.resolution.font.inherit) {
                reads_ancestor_states = true;
            }
            const double em = text_role_em(control, resolved_text_role(control, result.resolution.font));
            const PrimitiveDescriptor& described = (*result.resolution.primitive).descriptor();
            const PrimitiveParameterIndices positions(result.resolution.parameters.count);
            for (const PrimitiveParameterIndex position : positions) {
                const std::size_t index = position.value();
                const double coefficient = result.resolution.parameter_em[position];
                if (coefficient == 0.0 || index >= described.parameters.size()) {
                    continue;
                }
                const PrimitiveParameterDeclaration& declared = described.parameters[index];
                PrimitiveParameterValue& value = result.resolution.parameters.values[index];
                const double taken = value.number + em * coefficient;
                value.number = std::min(std::max(taken, declared.minimum), declared.maximum);
            }
        }
        if (result.resolution.parameters_read_dpx) {
            // A physical length (gui-study item 25): whole device pixels at
            // the surface's scale, within the parameter's range.
            const double device_pixel = device_pixel_size(control);
            const PrimitiveDescriptor& described = (*result.resolution.primitive).descriptor();
            const PrimitiveParameterIndices positions(result.resolution.parameters.count);
            for (const PrimitiveParameterIndex position : positions) {
                const std::size_t index = position.value();
                const double count = result.resolution.parameter_dpx[position];
                if (count == 0.0 || index >= described.parameters.size()) {
                    continue;
                }
                const PrimitiveParameterDeclaration& declared = described.parameters[index];
                PrimitiveParameterValue& value = result.resolution.parameters.values[index];
                const double taken = count * device_pixel;
                value.number = std::min(std::max(taken, declared.minimum), declared.maximum);
            }
        }
        if (context.high_contrast) {
            // The pass's colours stand over every declaration's: each colour
            // parameter takes the high-contrast colour of its origin, drawn as
            // a fill.
            const PrimitiveDescriptor& described = (*result.resolution.primitive).descriptor();
            const PrimitiveParameterIndices positions(result.resolution.parameters.count);
            for (const PrimitiveParameterIndex position : positions) {
                const std::size_t index = position.value();
                if (index >= described.parameters.size()) {
                    break;
                }
                if (described.parameters[index].kind != PrimitiveParameterKind::colour) {
                    continue;
                }
                result.resolution.parameters.values[index].colour =
                    high_contrast_colour(result.resolution.parameter_origins[position], ColourPosition::fill,
                                         context.surface, context.selected, high_contrast_palette_of(context));
            }
        } else if (context.dark && detail::derives_dark(control.effective_theme())) {
            // The dark variant (T4 phase 5): a theme that derives it writes its
            // rules in light terms, and each colour parameter darkens by rule.
            const PrimitiveDescriptor& described = (*result.resolution.primitive).descriptor();
            const PrimitiveParameterIndices positions(result.resolution.parameters.count);
            for (const PrimitiveParameterIndex position : positions) {
                const std::size_t index = position.value();
                if (index >= described.parameters.size()) {
                    break;
                }
                if (described.parameters[index].kind != PrimitiveParameterKind::colour) {
                    continue;
                }
                PrimitiveParameterValue& value = result.resolution.parameters.values[index];
                value.colour =
                    detail::dark_parameter_colour(value.colour, result.resolution.parameter_origins[position],
                                                  part.family);
            }
        }
        const double scale = (*window).scale();
        result.scale = DeviceScale{scale};
        const PrimitiveDescriptor& descriptor = (*result.resolution.primitive).descriptor();
        const Size logical{part.bounds.width, part.bounds.height};
        result.extent = detail::raster_extent(logical, descriptor.outsets, scale);
        if (result.extent.width == 0U || result.extent.height == 0U) {
            result.drawing = PartDrawing::not_paintable;
            return result;
        }
        if (detail::animated(descriptor)) {
            const std::uint64_t pixels =
                static_cast<std::uint64_t>(result.extent.width) * static_cast<std::uint64_t>(result.extent.height);
            const std::uint64_t operations =
                pixels * static_cast<std::uint64_t>(descriptor.cost.per_device_pixel) + descriptor.cost.fixed;
            if (operations > maximum_animated_operations_per_frame) {
                result.drawing = PartDrawing::over_frame_budget;
                return result;
            }
        }
        result.drawing = PartDrawing::primitive;
        return result;
    } catch (const std::exception& error) {
        detail::fail_fast("theme_engine.plan_from_rules", error.what());
    }
}

} // namespace gui_forms

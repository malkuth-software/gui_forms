#pragma once
// The fields of every type a compiled theme holds (ThemeDefinition, and the
// ThemeRuleSheet an inline style compiles to), listed once and read by both
// halves of a theme bake (theme_bake.hpp): the writer (theme_check --bake, at
// build time) and the reader (at run time, with no theme language). One list
// per type, so the two halves cannot disagree about a field. The class test
// (tests/theme_bake_tests.cpp) writes every built-in theme, reads it back and
// compares it with operator==; its negative control writes one field at a
// time as its default and expects the comparison to fail. A field this file
// leaves out reads back as its default: the round trip finds it wherever a
// built-in theme sets it.
//
// bake_fields(visitor, value) passes each field to visitor.field(member). The
// visitor treats arithmetic values, enums, strings, vectors, arrays, optionals
// and durations itself, and through overloads of its own the types whose state
// is private or holds process-relative ids (image and font ids, the role
// table, the colour filter, a state set, the primitives pointer).
//
// Generated once from the type declarations and kept by hand: a field added
// to one of these types is added here too.
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/host/compositor/window_backdrop.hpp"
#include "gui_forms/presentation/colour_scheme.hpp"
#include "gui_forms/surface_material/finish_fill/finish_fill.hpp"
#include "gui_forms/surface_material/material_fill_layer/material_fill_layer.hpp"
#include "gui_forms/surface_material/procedural_fill/procedural_fill.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/theme/authored_gradient/authored_gradient.hpp"
#include "gui_forms/theme/motion_curve/motion_curve.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

namespace gui_forms::detail::theme_bake {

template <class Visitor> void bake_fields(Visitor& visitor, Color& value);
template <class Visitor> void bake_fields(Visitor& visitor, Point& value);
template <class Visitor> void bake_fields(Visitor& visitor, Size& value);
template <class Visitor> void bake_fields(Visitor& visitor, Insets& value);
template <class Visitor> void bake_fields(Visitor& visitor, GradientStop& value);
template <class Visitor> void bake_fields(Visitor& visitor, TextLanguage& value);
template <class Visitor> void bake_fields(Visitor& visitor, FontSpec& value);
template <class Visitor> void bake_fields(Visitor& visitor, CustomStateIndex& value);
template <class Visitor> void bake_fields(Visitor& visitor, EngineVersion& value);
template <class Visitor> void bake_fields(Visitor& visitor, StateLayerTable& value);
template <class Visitor> void bake_fields(Visitor& visitor, ColourSchemeSet& value);
template <class Visitor> void bake_fields(Visitor& visitor, WindowBackdropRequest& value);
template <class Visitor> void bake_fields(Visitor& visitor, BoxLength& value);
template <class Visitor> void bake_fields(Visitor& visitor, ProceduralFill& value);
template <class Visitor> void bake_fields(Visitor& visitor, FinishFill& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialFillLayer& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialShadow& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialGlow& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialBorder& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialBorderEdges& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialKeyline& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialCornerRadii& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialDropShadow& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialMaskLayer& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialReflection& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialTransform& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialClipPoint& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialClipPath& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialRimRelief& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialOverlay& value);
template <class Visitor> void bake_fields(Visitor& visitor, SurfaceMaterial& value);
template <class Visitor> void bake_fields(Visitor& visitor, CanvasTextureLayer& value);
template <class Visitor> void bake_fields(Visitor& visitor, CanvasTextureLayers& value);
template <class Visitor> void bake_fields(Visitor& visitor, BasicControlStyle& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlTextShadow& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlStripePattern& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlPartMetrics& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlCanvasPaint& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlVisualRecipe& value);
template <class Visitor> void bake_fields(Visitor& visitor, ControlRoleRecipes& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeSpacingTokens& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeGeometryTokens& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeTypographyTokens& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeMotionTokens& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeStructureTokens& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeBackdropBase& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeWindowBackdrop& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeAccentSeeding& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleExclusion& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleAncestor& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleSelector& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleSpecificity& value);
template <class Visitor> void bake_fields(Visitor& visitor, MediaCondition& value);
template <class Visitor> void bake_fields(Visitor& visitor, ApplicationColourRoleVariant& value);
template <class Visitor> void bake_fields(Visitor& visitor, ApplicationColourRole& value);
template <class Visitor> void bake_fields(Visitor& visitor, ColourOrigin& value);
template <class Visitor> void bake_fields(Visitor& visitor, BackdropStep& value);
template <class Visitor> void bake_fields(Visitor& visitor, BackdropDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, BandDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, ExpressionInstruction& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, MotionStop& value);
template <class Visitor> void bake_fields(Visitor& visitor, MotionCurve& value);
template <class Visitor> void bake_fields(Visitor& visitor, PresentationState& value);
template <class Visitor> void bake_fields(Visitor& visitor, PropertyTransition& value);
template <class Visitor> void bake_fields(Visitor& visitor, AmbientEffect& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialImageSize& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialImagePosition& value);
template <class Visitor> void bake_fields(Visitor& visitor, AuthoredGradientStop& value);
template <class Visitor> void bake_fields(Visitor& visitor, AuthoredGradient& value);
template <class Visitor> void bake_fields(Visitor& visitor, MaterialDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, RecipeDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, ScopedDefinition& value);
template <class Visitor> void bake_fields(Visitor& visitor, StyleDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, StyleTransition& value);
template <class Visitor> void bake_fields(Visitor& visitor, ScopedCondition& value);
template <class Visitor> void bake_fields(Visitor& visitor, RuleProvenance& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeRule& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetLayerTag& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetReservedColour& value);
template <class Visitor> void bake_fields(Visitor& visitor, RelationTerm& value);
template <class Visitor> void bake_fields(Visitor& visitor, RelationDeclaration& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetSeed& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetDepth& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetStructure& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetStockIcon& value);
template <class Visitor> void bake_fields(Visitor& visitor, SheetPhysicalLength& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeRuleSheet& value);
template <class Visitor> void bake_fields(Visitor& visitor, ThemeDefinition& value);

template <class Visitor> void bake_fields(Visitor& visitor, Color& value) {
    visitor.field(value.red);
    visitor.field(value.green);
    visitor.field(value.blue);
    visitor.field(value.alpha);
}

template <class Visitor> void bake_fields(Visitor& visitor, Point& value) {
    visitor.field(value.x);
    visitor.field(value.y);
}

template <class Visitor> void bake_fields(Visitor& visitor, Size& value) {
    visitor.field(value.width);
    visitor.field(value.height);
}

template <class Visitor> void bake_fields(Visitor& visitor, Insets& value) {
    visitor.field(value.left);
    visitor.field(value.top);
    visitor.field(value.right);
    visitor.field(value.bottom);
}

template <class Visitor> void bake_fields(Visitor& visitor, GradientStop& value) {
    visitor.field(value.offset);
    visitor.field(value.color);
}

template <class Visitor> void bake_fields(Visitor& visitor, TextLanguage& value) {
    visitor.field(value.tag);
}

template <class Visitor> void bake_fields(Visitor& visitor, FontSpec& value) {
    visitor.field(value.role);
    visitor.field(value.size);
    visitor.field(value.weight);
    visitor.field(value.italic);
    visitor.field(value.letter_spacing);
    visitor.field(value.family);
    visitor.field(value.stack);
    visitor.field(value.language);
}

template <class Visitor> void bake_fields(Visitor& visitor, CustomStateIndex& value) {
    visitor.field(value.value);
}

template <class Visitor> void bake_fields(Visitor& visitor, EngineVersion& value) {
    visitor.field(value.major);
    visitor.field(value.minor);
}

template <class Visitor> void bake_fields(Visitor& visitor, StateLayerTable& value) {
    visitor.field(value.hover);
    visitor.field(value.focus);
    visitor.field(value.pressed);
    visitor.field(value.dragged);
    visitor.field(value.disabled_content);
    visitor.field(value.disabled_ground);
}

template <class Visitor> void bake_fields(Visitor& visitor, ColourSchemeSet& value) {
    visitor.field(value.light);
    visitor.field(value.dark);
}

template <class Visitor> void bake_fields(Visitor& visitor, WindowBackdropRequest& value) {
    visitor.live_prefix(value.entries, value.length);
    visitor.field(value.length);
}

template <class Visitor> void bake_fields(Visitor& visitor, BoxLength& value) {
    visitor.field(value.fraction);
    visitor.field(value.units);
}

template <class Visitor> void bake_fields(Visitor& visitor, ProceduralFill& value) {
    visitor.field(value.pattern);
    visitor.field(value.seed);
    visitor.field(value.tile);
    visitor.field(value.strength);
    visitor.field(value.ground);
    visitor.field(value.figure);
    visitor.field(value.accent);
    visitor.field(value.bloom);
    visitor.field(value.hatch_style);
}

template <class Visitor> void bake_fields(Visitor& visitor, FinishFill& value) {
    visitor.field(value.kind);
    visitor.field(value.seed);
    visitor.field(value.grain);
    visitor.field(value.paint);
    visitor.field(value.secondary);
    visitor.field(value.light_azimuth_degrees);
    visitor.field(value.light_elevation_degrees);
    visitor.field(value.ambient);
    visitor.field(value.relief);
    visitor.field(value.gloss);
    visitor.field(value.glint);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialFillLayer& value) {
    visitor.field(value.kind);
    visitor.field(value.coordinate_space);
    visitor.field(value.linear_geometry);
    visitor.field(value.angle_degrees);
    visitor.field(value.color);
    visitor.field(value.start);
    visitor.field(value.end);
    visitor.field(value.center);
    visitor.field(value.radii);
    visitor.field(value.stops);
    visitor.field(value.spread);
    visitor.field(value.interpolation);
    visitor.field(value.image);
    visitor.field(value.image_pixel_size);
    visitor.field(value.image_slice);
    visitor.field(value.image_scale);
    visitor.field(value.opacity);
    visitor.field(value.image_mode);
    visitor.field(value.image_anchor);
    visitor.field(value.image_offset);
    visitor.field(value.period_degrees);
    visitor.field(value.focused);
    visitor.field(value.focus);
    visitor.field(value.blend);
    visitor.field(value.procedural);
    visitor.field(value.finish);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialShadow& value) {
    visitor.field(value.offset);
    visitor.field(value.blur_radius);
    visitor.field(value.spread);
    visitor.field(value.color);
    visitor.field(value.inset);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialGlow& value) {
    visitor.field(value.color);
    visitor.field(value.blur_radius);
    visitor.field(value.spread);
    visitor.field(value.placement);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialBorder& value) {
    visitor.field(value.color);
    visitor.field(value.width);
    visitor.field(value.style);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialBorderEdges& value) {
    visitor.field(value.top);
    visitor.field(value.right);
    visitor.field(value.bottom);
    visitor.field(value.left);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialKeyline& value) {
    visitor.field(value.edge);
    visitor.field(value.color);
    visitor.field(value.width);
    visitor.field(value.inset);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialCornerRadii& value) {
    visitor.field(value.top_left);
    visitor.field(value.top_right);
    visitor.field(value.bottom_right);
    visitor.field(value.bottom_left);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialDropShadow& value) {
    visitor.field(value.offset);
    visitor.field(value.blur_radius);
    visitor.field(value.color);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialMaskLayer& value) {
    visitor.field(value.source);
    visitor.field(value.mode);
    visitor.field(value.composite);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialReflection& value) {
    visitor.field(value.edge);
    visitor.field(value.gap);
    visitor.field(value.reach);
    visitor.field(value.start_opacity);
    visitor.field(value.end_opacity);
    visitor.field(value.source);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialTransform& value) {
    visitor.field(value.xx);
    visitor.field(value.yx);
    visitor.field(value.xy);
    visitor.field(value.yy);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialClipPoint& value) {
    visitor.field(value.x_units);
    visitor.field(value.x_fraction);
    visitor.field(value.y_units);
    visitor.field(value.y_fraction);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialClipPath& value) {
    visitor.field(value.verbs);
    visitor.field(value.points);
    visitor.field(value.rule);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialRimRelief& value) {
    visitor.field(value.mode);
    visitor.field(value.band);
    visitor.field(value.strength);
    visitor.field(value.shade);
    visitor.field(value.light);
    visitor.field(value.face);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialOverlay& value) {
    visitor.field(value.image);
    visitor.field(value.image_pixel_size);
    visitor.field(value.image_scale);
    visitor.field(value.image_anchor);
    visitor.field(value.image_offset);
    visitor.field(value.stretch);
    visitor.field(value.blend);
}

template <class Visitor> void bake_fields(Visitor& visitor, SurfaceMaterial& value) {
    visitor.field(value.fills);
    visitor.field(value.shadows);
    visitor.field(value.glows);
    visitor.field(value.border);
    visitor.field(value.border_edges);
    visitor.field(value.keylines);
    visitor.field(value.corner_radius);
    visitor.field(value.corner_radii);
    visitor.field(value.colour_filter);
    visitor.field(value.drop_shadow);
    visitor.field(value.filter_blur);
    visitor.field(value.finish);
    visitor.field(value.masks);
    visitor.field(value.reflection);
    visitor.field(value.dither);
    visitor.field(value.transform);
    visitor.field(value.clip_path);
    visitor.field(value.stucco);
    visitor.field(value.rim_relief);
    visitor.field(value.overlay);
}

template <class Visitor> void bake_fields(Visitor& visitor, CanvasTextureLayer& value) {
    visitor.field(value.source);
    visitor.field(value.pattern);
    visitor.field(value.seed);
    visitor.field(value.tile);
    visitor.field(value.strength);
    visitor.field(value.hatch_style);
    visitor.field(value.finish);
    visitor.field(value.contrast);
}

template <class Visitor> void bake_fields(Visitor& visitor, CanvasTextureLayers& value) {
    visitor.live_prefix(value.items, value.count);
    visitor.field(value.count);
}

template <class Visitor> void bake_fields(Visitor& visitor, BasicControlStyle& value) {
    visitor.field(value.face);
    visitor.field(value.face_light);
    visitor.field(value.paper);
    visitor.field(value.highlight);
    visitor.field(value.border);
    visitor.field(value.dark_border);
    visitor.field(value.text);
    visitor.field(value.disabled_text);
    visitor.field(value.accent);
    visitor.field(value.accent_light);
    visitor.field(value.link);
    visitor.field(value.visited_link);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlTextShadow& value) {
    visitor.field(value.offset);
    visitor.field(value.blur_radius);
    visitor.field(value.color);
    visitor.field(value.spread);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlStripePattern& value) {
    visitor.field(value.pitch);
    visitor.field(value.ratio);
    visitor.field(value.angle_degrees);
    visitor.field(value.lean);
    visitor.field(value.direction);
    visitor.field(value.speed);
    visitor.field(value.colour);
    visitor.field(value.ground);
    visitor.field(value.gloss);
    visitor.field(value.reduced_motion);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlPartMetrics& value) {
    visitor.field(value.block_size);
    visitor.field(value.minimum_inline_size);
    visitor.field(value.minimum_block_size);
    visitor.field(value.padding_inline);
    visitor.field(value.gap);
    visitor.field(value.margin_block_start);
    visitor.field(value.margin_block_end);
    visitor.field(value.taper);
    visitor.field(value.taper_colour);
    visitor.field(value.flare);
    visitor.field(value.flare_colour);
    visitor.field(value.edge_shadow_width);
    visitor.field(value.edge_shadow_colour);
    visitor.field(value.stripes);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlCanvasPaint& value) {
    visitor.field(value.fill);
    visitor.field(value.stroke);
    visitor.field(value.stroke_width);
    visitor.field(value.dash);
    visitor.field(value.gap);
    visitor.field(value.halo_width);
    visitor.field(value.halo);
    visitor.field(value.corner_radius);
    visitor.field(value.grid_spacing);
    visitor.field(value.grid_band);
    visitor.field(value.texture);
    visitor.field(value.flow);
    visitor.field(value.flow_speed);
    visitor.field(value.flow_spacing);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlVisualRecipe& value) {
    visitor.field(value.material);
    visitor.field(value.text);
    visitor.field(value.muted_text);
    visitor.field(value.glyph);
    visitor.field(value.focus_ring);
    visitor.field(value.default_ring);
    visitor.field(value.focus_width);
    visitor.field(value.focus_offset);
    visitor.field(value.authored_focus_outline);
    visitor.field(value.dotted_focus);
    visitor.field(value.focus_mark_width);
    visitor.field(value.focus_mark_inset);
    visitor.field(value.focus_mark_share);
    visitor.field(value.default_width);
    visitor.field(value.visual_offset);
    visitor.field(value.pressed_content_offset);
    visitor.field(value.text_shadow);
    visitor.field(value.part_metrics);
    visitor.field(value.fill_text);
    visitor.field(value.stroke_width);
    visitor.field(value.needle_shape);
    visitor.field(value.ring_style);
    visitor.field(value.scrim);
    visitor.field(value.canvas);
}

template <class Visitor> void bake_fields(Visitor& visitor, ControlRoleRecipes& value) {
    visitor.field(value.ordinary);
    visitor.field(value.selected);
    visitor.field(value.high_contrast);
    visitor.field(value.high_contrast_selected);
    visitor.field(value.dark);
    visitor.field(value.dark_selected);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeSpacingTokens& value) {
    visitor.field(value.micro);
    visitor.field(value.xsmall);
    visitor.field(value.small);
    visitor.field(value.medium);
    visitor.field(value.large);
    visitor.field(value.xlarge);
    visitor.field(value.section);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeGeometryTokens& value) {
    visitor.field(value.compact_control_height);
    visitor.field(value.control_height);
    visitor.field(value.large_control_height);
    visitor.field(value.minimum_touch_target);
    visitor.field(value.splitter_width);
    visitor.field(value.splitter_hit_width);
    visitor.field(value.splitter_grip_reach);
    visitor.field(value.navigation_extent);
    visitor.field(value.navigation_minimum);
    visitor.field(value.content_minimum);
    visitor.field(value.compact_breakpoint);
    visitor.field(value.scroll_arrows);
    visitor.field(value.selection_follows_pointer);
    visitor.field(value.focus_ring_width);
    visitor.field(value.focus_ring_offset);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeTypographyTokens& value) {
    visitor.field(value.control);
    visitor.field(value.field);
    visitor.field(value.caption);
    visitor.field(value.heading);
    visitor.field(value.title);
    visitor.field(value.monospace);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeMotionTokens& value) {
    visitor.field(value.quick);
    visitor.field(value.standard);
    visitor.field(value.emphasized);
    visitor.field(value.busy_cycle);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeStructureTokens& value) {
    visitor.field(value.spacing);
    visitor.field(value.geometry);
    visitor.field(value.typography);
    visitor.field(value.motion);
    visitor.field(value.state_layers);
    visitor.field(value.show_diagnostics);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeBackdropBase& value) {
    visitor.field(value.backdrop);
    visitor.field(value.material);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeWindowBackdrop& value) {
    visitor.field(value.request);
    visitor.field(value.bases);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeAccentSeeding& value) {
    visitor.field(value.derivation);
    visitor.field(value.tint_strength);
    visitor.field(value.follows_host);
    visitor.field(value.mode);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleExclusion& value) {
    visitor.field(value.control_type);
    visitor.field(value.stable_id);
    visitor.field(value.classes);
    visitor.field(value.states);
    visitor.field(value.custom_states);
    visitor.field(value.family);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleAncestor& value) {
    visitor.field(value.control_type);
    visitor.field(value.stable_id);
    visitor.field(value.classes);
    visitor.field(value.combinator);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleSelector& value) {
    visitor.field(value.control_type);
    visitor.field(value.stable_id);
    visitor.field(value.classes);
    visitor.field(value.part);
    visitor.field(value.role);
    visitor.field(value.states);
    visitor.field(value.custom_states);
    visitor.field(value.surface);
    visitor.field(value.family);
    visitor.field(value.excluded);
    visitor.field(value.ancestors);
    visitor.field(value.item_id);
    visitor.field(value.item_classes);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleSpecificity& value) {
    visitor.field(value.ids);
    visitor.field(value.classes);
    visitor.field(value.types);
}

template <class Visitor> void bake_fields(Visitor& visitor, MediaCondition& value) {
    visitor.field(value.dark_scheme);
    visitor.field(value.forced_colours);
    visitor.field(value.reduced_motion);
    visitor.field(value.minimum_resolution);
    visitor.field(value.maximum_resolution);
}

template <class Visitor> void bake_fields(Visitor& visitor, ApplicationColourRoleVariant& value) {
    visitor.field(value.media);
    visitor.field(value.foreground);
    visitor.field(value.background);
}

template <class Visitor> void bake_fields(Visitor& visitor, ApplicationColourRole& value) {
    visitor.field(value.name);
    visitor.field(value.fallback);
    visitor.field(value.paired);
    visitor.field(value.variants);
}

template <class Visitor> void bake_fields(Visitor& visitor, ColourOrigin& value) {
    visitor.field(value.source);
    visitor.field(value.role);
    visitor.field(value.side);
}

template <class Visitor> void bake_fields(Visitor& visitor, BackdropStep& value) {
    visitor.field(value.kind);
    visitor.field(value.amount);
    visitor.field(value.colour);
    visitor.field(value.origin);
}

template <class Visitor> void bake_fields(Visitor& visitor, BackdropDeclaration& value) {
    visitor.live_prefix(value.steps, value.length);
    visitor.field(value.length);
}

template <class Visitor> void bake_fields(Visitor& visitor, BandDeclaration& value) {
    visitor.field(value.width);
    visitor.field(value.rest_colour);
    visitor.field(value.lit_colour);
    visitor.field(value.effect);
}

template <class Visitor> void bake_fields(Visitor& visitor, ExpressionInstruction& value) {
    visitor.field(value.operation);
    visitor.field(value.index);
    visitor.field(value.constant);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleDeclaration& value) {
    visitor.field(value.property);
    visitor.field(value.kind);
    visitor.field(value.name);
    visitor.field(value.number);
    visitor.field(value.colour);
    visitor.field(value.program);
    visitor.field(value.origin);
    visitor.field(value.number_em);
    visitor.field(value.number_dpx);
}

template <class Visitor> void bake_fields(Visitor& visitor, MotionStop& value) {
    visitor.field(value.offset);
    visitor.field(value.value);
    visitor.field(value.value_em);
}

template <class Visitor> void bake_fields(Visitor& visitor, MotionCurve& value) {
    visitor.field(value.kind);
    visitor.field(value.duration);
    visitor.field(value.easing);
    visitor.field(value.overshoot);
    visitor.field(value.bezier);
    visitor.field(value.steps);
    visitor.field(value.step_position);
    visitor.field(value.delay);
}

template <class Visitor> void bake_fields(Visitor& visitor, PresentationState& value) {
    visitor.field(value.when);
    visitor.field(value.target);
    visitor.field(value.enter_from);
    visitor.field(value.stops);
    visitor.field(value.target_em);
    visitor.field(value.enter_from_em);
}

template <class Visitor> void bake_fields(Visitor& visitor, PropertyTransition& value) {
    visitor.field(value.property);
    visitor.field(value.states);
    visitor.field(value.curve);
}

template <class Visitor> void bake_fields(Visitor& visitor, AmbientEffect& value) {
    visitor.field(value.period);
    visitor.field(value.frames_per_second);
    visitor.field(value.pose);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialImageSize& value) {
    visitor.field(value.sizing);
    visitor.field(value.length);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialImagePosition& value) {
    visitor.field(value.across);
    visitor.field(value.down);
}

template <class Visitor> void bake_fields(Visitor& visitor, AuthoredGradientStop& value) {
    visitor.field(value.colour);
    visitor.field(value.positioned);
    visitor.field(value.position);
}

template <class Visitor> void bake_fields(Visitor& visitor, AuthoredGradient& value) {
    visitor.field(value.kind);
    visitor.field(value.repeating);
    visitor.field(value.reflecting);
    visitor.field(value.angle_degrees);
    visitor.field(value.corner);
    visitor.field(value.centre_x);
    visitor.field(value.centre_y);
    visitor.field(value.circle);
    visitor.field(value.extent);
    visitor.field(value.radius_x);
    visitor.field(value.radius_y);
    visitor.field(value.focused);
    visitor.field(value.focus_x);
    visitor.field(value.focus_y);
    visitor.field(value.interpolation);
    visitor.field(value.stops);
}

template <class Visitor> void bake_fields(Visitor& visitor, MaterialDeclaration& value) {
    visitor.field(value.field);
    visitor.field(value.initial);
    visitor.field(value.fills);
    visitor.field(value.gradients);
    visitor.field(value.blend_modes);
    visitor.field(value.image_positions);
    visitor.field(value.image_sizes);
    visitor.field(value.image_repeats);
    visitor.field(value.shadows);
    visitor.field(value.glows);
    visitor.field(value.glow_placements);
    visitor.field(value.border_style);
    visitor.field(value.edge_lines);
    visitor.field(value.border_image);
    visitor.field(value.colour);
    visitor.field(value.keylines);
    visitor.field(value.number);
    visitor.field(value.relative);
    visitor.field(value.colour_filter);
    visitor.field(value.drop_shadow);
    visitor.field(value.masks);
    visitor.field(value.mask_modes);
    visitor.field(value.mask_composites);
    visitor.field(value.reflection);
    visitor.field(value.dither);
    visitor.field(value.transform);
    visitor.field(value.clip_path);
    visitor.field(value.rim_relief);
    visitor.field(value.origin);
    visitor.field(value.em_lengths);
    visitor.field(value.dpx_lengths);
    visitor.field(value.current_colours);
}

template <class Visitor> void bake_fields(Visitor& visitor, RecipeDeclaration& value) {
    visitor.field(value.field);
    visitor.field(value.initial);
    visitor.field(value.colour);
    visitor.field(value.number);
    visitor.field(value.outline_style);
    visitor.field(value.needle_shape);
    visitor.field(value.ring_style);
    visitor.field(value.stripe_sense);
    visitor.field(value.stripe_gloss);
    visitor.field(value.stripe_reduced_motion);
    visitor.field(value.flow_style);
    visitor.field(value.texture);
    visitor.field(value.shadowed);
    visitor.field(value.shadow_offset);
    visitor.field(value.shadow_blur);
    visitor.field(value.shadow_spread);
    visitor.field(value.origin);
    visitor.field(value.em_lengths);
    visitor.field(value.inherit);
    visitor.field(value.current_colour);
    visitor.field(value.font_role);
    visitor.field(value.font_family);
    visitor.field(value.font_stack);
    visitor.field(value.italic);
}

template <class Visitor> void bake_fields(Visitor& visitor, ScopedDefinition& value) {
    visitor.field(value.name);
    visitor.field(value.definition);
}

template <class Visitor> void bake_fields(Visitor& visitor, StyleDeclaration& value) {
    visitor.field(value.name);
    visitor.field(value.kind);
    visitor.field(value.number);
    visitor.field(value.em);
    visitor.field(value.dpx);
    visitor.field(value.colour);
    visitor.field(value.origin);
    visitor.field(value.choice);
    visitor.field(value.boolean);
}

template <class Visitor> void bake_fields(Visitor& visitor, StyleTransition& value) {
    visitor.field(value.name);
    visitor.field(value.curve);
}

template <class Visitor> void bake_fields(Visitor& visitor, ScopedCondition& value) {
    visitor.field(value.name);
    visitor.field(value.definition);
}

template <class Visitor> void bake_fields(Visitor& visitor, RuleProvenance& value) {
    visitor.field(value.layer);
    visitor.field(value.pack);
    visitor.field(value.pack_hash);
    visitor.field(value.file);
    visitor.field(value.line);
    visitor.field(value.column);
    visitor.field(value.offset);
    visitor.field(value.setter);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeRule& value) {
    visitor.field(value.label);
    visitor.field(value.level);
    visitor.field(value.selector);
    visitor.field(value.specificity);
    visitor.field(value.declarations);
    visitor.field(value.requires_engine);
    visitor.field(value.transitions);
    visitor.field(value.ambient);
    visitor.field(value.materials);
    visitor.field(value.recipe_fields);
    visitor.field(value.style_values);
    visitor.field(value.style_transitions);
    visitor.field(value.media);
    visitor.field(value.scoped_definitions);
    visitor.field(value.scoped_conditions);
    visitor.field(value.reads);
    visitor.field(value.source_position);
    visitor.field(value.backdrop);
    visitor.field(value.band);
    visitor.field(value.content_effect);
    visitor.uncompared(value.provenance);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetLayerTag& value) {
    visitor.field(value.name);
    visitor.field(value.layer);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetReservedColour& value) {
    visitor.field(value.name);
    visitor.field(value.light);
    visitor.field(value.dark);
}

template <class Visitor> void bake_fields(Visitor& visitor, RelationTerm& value) {
    visitor.field(value.kind);
    visitor.field(value.layer);
    visitor.field(value.state);
    visitor.field(value.name);
}

template <class Visitor> void bake_fields(Visitor& visitor, RelationDeclaration& value) {
    visitor.field(value.name);
    visitor.field(value.form);
    visitor.field(value.terms);
    visitor.field(value.numbers);
    visitor.field(value.within);
    visitor.field(value.source_offset);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetSeed& value) {
    visitor.field(value.accent);
    visitor.field(value.elevation_step);
    visitor.field(value.gold);
    visitor.field(value.gold_margin_degrees);
    visitor.field(value.source_offset);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetDepth& value) {
    visitor.field(value.family_layers);
    visitor.field(value.role_layers);
    visitor.field(value.reserved);
    visitor.field(value.relations);
    visitor.field(value.seed);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetStructure& value) {
    visitor.field(value.dotted_focus);
    visitor.field(value.focus_width);
    visitor.field(value.pressed_content_offset);
    visitor.field(value.scroll_arrows);
    visitor.field(value.selection_follows_pointer);
    visitor.field(value.show_diagnostics);
    visitor.field(value.splitter_grip_reach);
    visitor.field(value.focus_ring_width);
    visitor.field(value.focus_ring_offset);
    visitor.field(value.face);
    visitor.field(value.face_light);
    visitor.field(value.paper);
    visitor.field(value.border);
    visitor.field(value.dark_border);
    visitor.field(value.text);
    visitor.field(value.disabled_text);
    visitor.field(value.accent);
    visitor.field(value.accent_light);
    visitor.field(value.link);
    visitor.field(value.visited_link);
    visitor.field(value.state_layers);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetStockIcon& value) {
    visitor.field(value.grid);
    visitor.field(value.solid);
    visitor.field(value.name);
    visitor.field(value.resource);
    visitor.field(value.source_offset);
}

template <class Visitor> void bake_fields(Visitor& visitor, SheetPhysicalLength& value) {
    visitor.field(value.property);
    visitor.field(value.device_pixels);
    visitor.field(value.source_offset);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeRuleSheet& value) {
    visitor.field(value.requires_engine);
    visitor.field(value.rules);
    visitor.field(value.published_values);
    visitor.field(value.colour_schemes);
    visitor.field(value.application_roles);
    visitor.field(value.depth);
    visitor.field(value.structure);
    visitor.field(value.stock_icons);
    visitor.field(value.physical_lengths);
}

template <class Visitor> void bake_fields(Visitor& visitor, ThemeDefinition& value) {
    visitor.field(value.id);
    visitor.field(value.compatibility);
    visitor.field(value.roles);
    visitor.field(value.structure);
    visitor.field(value.accent_ramp);
    visitor.field(value.overlay_shadow);
    visitor.field(value.high_contrast_overlay_shadow);
    visitor.field(value.rules);
    visitor.field(value.rule_set);
    visitor.field(value.primitives);
    visitor.field(value.window_backdrop);
    visitor.field(value.dark_variant);
    visitor.field(value.colour_schemes);
    visitor.field(value.stock_icons);
    visitor.field(value.model_wash_saturation);
    visitor.field(value.accent_seeding);
}

} // namespace gui_forms::detail::theme_bake

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/engine/motion_value/motion_value.hpp"
#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/optional.hpp>

namespace gui_forms {

// A sheet compiled against a registry: the rules that survived, each
// declaration checked, in the order the cascade visits them. Immutable once
// made; a ThemeEngine owns one. Compiling never fails as a whole: an invalid
// declaration or rule is dropped with a diagnostic and the rest stands, so a
// broken rule cannot take the theme's other rules down with it.
class GUI_FORMS_API CompiledThemeRules final {
public:
    CompiledThemeRules();
    CompiledThemeRules(const CompiledThemeRules& other);
    CompiledThemeRules& operator=(const CompiledThemeRules& other);
    CompiledThemeRules(CompiledThemeRules&& other) noexcept = default;
    CompiledThemeRules& operator=(CompiledThemeRules&& other) noexcept = default;
    ~CompiledThemeRules() = default;

    // Compiles `sheet` against `registry`, which must outlive the result.
    [[nodiscard]] static CompiledThemeRules compile(const ThemeRuleSheet& sheet, const PrimitiveRegistry& registry);
    // Compiles the engine's built-in rules (built_in_theme_rules, at
    // CascadeLevel::built_in, below every authored rule) and then `sheet`.
    // The theme engine's rules are made this way. Diagnostics name the
    // sheet's rules by their positions in `sheet`.
    [[nodiscard]] static CompiledThemeRules compile_with_built_in(const ThemeRuleSheet& sheet,
                                                                  const PrimitiveRegistry& registry);
    // Compiles one control's inline style (T3 P9, R2-10): rules at
    // `inline_style` and `important_inline_style` only, each without a
    // stable ID, since the control owns them and consults them for itself
    // alone (PartFacts::inline_rules). The sheet publishes no values.
    // Compiled against `theme` (P12b), the style also holds copies of the
    // theme's rules that read its custom properties (each with a
    // source_position, at the theme's authored levels): the theme's rules
    // are then passed over wherever the style's definition of a name they
    // read wins, while the style is used with `theme` itself (the same
    // compilation, by serial). `theme` is read during the call only.
    [[nodiscard]] static CompiledThemeRules compile_inline(const ThemeRuleSheet& sheet,
                                                           const PrimitiveRegistry& registry,
                                                           const CompiledThemeRules* theme = nullptr);
    // Compiles a user theme (USER_THEMES.md section 4): rules at
    // `user_theme` and `important_user_theme` only, a set of their own
    // that every part of a program's windows consults beside its theme's
    // (PartFacts::user_rules). Its opacity is at least
    // user_theme_minimum_opacity. It publishes no values, so its
    // expressions read the engine inputs alone, and its custom properties
    // are its own.
    [[nodiscard]] static CompiledThemeRules compile_user(const ThemeRuleSheet& sheet,
                                                         const PrimitiveRegistry& registry);
    // Compiles a composite control's look (its definition's <look> sheet):
    // rules at the sheet levels, a set of their own that the composite and
    // the controls its definition made consult beside their theme's
    // (PartFacts::look_rules), so the look layers over whatever theme is
    // in effect and stands over the theme's rules only where it says
    // something. Without `theme` it publishes no values, so its
    // expressions read the engine inputs alone, and its custom properties
    // are its own: one compilation serves every theme. With `theme` (the
    // theme in effect's rules), the sheet is a look lowered with that
    // theme's text (detail::compile_theme_look: it reads the theme's
    // application roles or custom properties) and holds copies of the
    // theme's definitions of the names it reads; its expressions read the
    // theme's published values at the theme's positions, and it is used
    // with that theme alone (theme_serial). `theme` is read during the call
    // only.
    [[nodiscard]] static CompiledThemeRules compile_look(const ThemeRuleSheet& sheet,
                                                         const PrimitiveRegistry& registry,
                                                         const CompiledThemeRules* theme = nullptr);
    // The serial of the theme an inline style or a look was compiled
    // against, 0 for none (P12b).
    [[nodiscard]] std::uint64_t theme_serial() const noexcept { return theme_serial_; }
    // How many custom property names the rules read (P12b).
    [[nodiscard]] std::size_t read_name_count() const noexcept { return read_names_.size(); }
    // Whether the rules are a control's inline style (compile_inline).
    [[nodiscard]] bool inline_style() const noexcept { return inline_style_; }
    // Whether the rules are a user theme (compile_user).
    [[nodiscard]] bool user_theme() const noexcept { return user_theme_; }
    // Whether the rules are a composite control's look (compile_look).
    [[nodiscard]] bool look() const noexcept { return look_; }
    // How many of the rules are the engine's built-in rules.
    [[nodiscard]] std::size_t built_in_rule_count() const noexcept { return built_in_rules_; }

    // Whether a rule has ancestor compounds (selector step 4): its facts
    // need the control's ancestors, and a change to an ancestor's type, ID
    // or classes, or a move, re-resolves the control's subtree.
    [[nodiscard]] bool uses_ancestors() const noexcept { return uses_ancestors_; }

    // -- Ancestor states (style resolver, step 3) ----------------------------
    // Where a control stands under its ancestors, as these rules' ancestor
    // compounds see it: one byte for each rule that has ancestor compounds
    // (ancestor_rule_count of them, in rule order). Bit n of a rule's byte
    // is set when the rule's n + 1 farthest compounds are matched by the
    // control and the controls above it, in a way a control below it can
    // carry on from. A rule with k compounds matches a part's ancestors
    // exactly when bit k - 1 is set in the byte of the part's control's
    // parent. A control's states come from its parent's alone
    // (step_ancestor_states), so they are found once, going down the tree,
    // and a part's ancestors are not walked when it is resolved.
    // The states follow the selector language at any depth; the walk of
    // PartFacts::ancestors stops at maximum_ancestor_depth.
    static constexpr std::size_t maximum_ancestor_state_bits = 8U;
    [[nodiscard]] std::size_t ancestor_rule_count() const noexcept { return ancestor_rule_count_; }
    // The states of `control` into `below`, from its parent's in `above`.
    // `above` is empty for a control with no parent. `below` holds
    // ancestor_rule_count bytes, and so does `above` when not empty; with
    // other sizes `below` is cleared. The two may be the same bytes.
    void step_ancestor_states(std::span<const std::uint8_t> above, const AncestorFacts& control,
                              std::span<std::uint8_t> below) const noexcept;

    // A part's control's parent's states in each rule set of its facts:
    // the theme's, the user theme's, the look's and the inline style's, in
    // that order. A set that is `given` answers its rules' ancestor
    // compounds from `sets`; another reads PartFacts::ancestors.
    struct GUI_FORMS_API AncestorStates final {
        std::array<std::span<const std::uint8_t>, 4> sets{};
        std::array<bool, 4> given{};
    };

    [[nodiscard]] bool empty() const noexcept { return rules_.empty(); }
    [[nodiscard]] std::size_t rule_count() const noexcept { return rules_.size(); }
    // How many scoped custom property names the rules' conditions read
    // (P12).
    [[nodiscard]] std::size_t scoped_name_count() const noexcept { return scoped_names_.size(); }
    [[nodiscard]] std::span<const RuleDiagnostic> diagnostics() const& noexcept { return diagnostics_; }
    std::span<const RuleDiagnostic> diagnostics() const&& = delete;

    // The published values the sheet's expressions read, in position order
    // (an invalid name is kept empty, so later positions stay).
    [[nodiscard]] std::span<const std::string> published_values() const& noexcept { return published_values_; }
    std::span<const std::string> published_values() const&& = delete;
    // The position of the published value `name`, or none when the sheet
    // does not read it.
    [[nodiscard]] stxlib::Optional<ExpressionInputIndex> published_value_input(std::string_view name) const noexcept;
    // How many inputs the sheet's expressions are evaluated with: the
    // engine inputs and the sheet's published values.
    [[nodiscard]] std::size_t input_count() const noexcept {
        const std::size_t count = engine_input_count + published_values_.size();
        return count;
    }

    // What a part is: the facts its selectors are matched against. The
    // views are borrowed for the call.
    struct GUI_FORMS_API PartFacts final {
        std::string_view control_type{};
        std::string_view stable_id{};
        std::span<const std::string> classes{};
        // Empty for an unkeyed part.
        std::string_view part{};
        PartRole role{PartRole::region};
        AnatomyStateSet states{};
        // The part's window (EC3): a rule matches only where its media
        // condition holds.
        MediaFacts media{};
        // The part's control's inline style (compile_inline), or null: its
        // rules join the cascade at their levels, after the theme's rules
        // of the same level and specificity. Borrowed for the call.
        const CompiledThemeRules* inline_rules{};
        // The program's user theme (compile_user), or null: its rules join
        // the cascade at the user levels. Borrowed for the call.
        const CompiledThemeRules* user_rules{};
        // The look of the part's control's composite (compile_look,
        // Control::look_rules), or null: its rules join the cascade at
        // their sheet levels, ordered by level alone, after the theme's
        // rules of the same level. Borrowed for the call.
        const CompiledThemeRules* look_rules{};
        // Forced high contrast's pass (E1): the part's drawing (its
        // primitive and parameters, its material and recipe fields) comes
        // from the important_inline_style rules alone, every lower level
        // lying under the pass; its presentation (transitions, ambient
        // effect, blend and font) from every matching rule.
        bool forced_high_contrast{};
        // The surface whose rules are resolved, or none for a control's
        // part: a rule matches only facts of its own surface kind.
        SurfaceKind surface{SurfaceKind::none};
        // The control visual family the part is resolved for (RuleSelector::
        // family), or empty where none is known: a `:family()` rule then
        // does not match.
        std::string_view family{};
        // The part's control's ancestors, its parent first, and their keys
        // (fill_ancestor_facts): read only by rules with ancestor compounds
        // (uses_ancestors). Borrowed for the call.
        std::span<const AncestorFacts> ancestors{};
        AncestorBloom ancestor_bloom{};
        // The same, as states (AncestorStates), or null: a set given here
        // does not read `ancestors`. Borrowed for the call.
        const AncestorStates* ancestor_states{};
        // The item the part is resolved for (cp31: a node canvas's node,
        // port or link): its stable ID and classes, empty for a control's
        // own part. Borrowed for the call.
        std::string_view item_id{};
        std::span<const std::string> item_classes{};
    };

    // Why a part resolved as it did.
    enum class Outcome : std::uint8_t {
        // A rule selected a primitive; `primitive` and `parameters` are set.
        primitive,
        // No rule selects a primitive for the part.
        no_rule,
        // The winning rule selects `built_in`.
        built_in_selected,
        // The selected primitive does not paint the part's role.
        role_mismatch,
    };

    // One state of a compiled machine (see PresentationState).
    struct GUI_FORMS_API CompiledPresentationState final {
        AnatomyStateSet when{};
        double target{};
        stxlib::Optional<double> enter_from{};
        std::vector<MotionStop> stops{};
        double target_em{};
        double enter_from_em{};
    };

    // A checked transition: an engine property, or the parameter at
    // `parameter`. `machine` numbers it among the compilation's machines,
    // so that a part can tell one machine from another (PresentationState:
    // a state of another machine is another state).
    struct GUI_FORMS_API CompiledTransition final {
        PresentationProperty property{PresentationProperty::parameter};
        std::size_t parameter{};
        std::vector<CompiledPresentationState> states{};
        MotionCurve curve{};
        std::size_t machine{};
        // Whether a state's value is in em (P8c).
        bool reads_em{};
    };

    struct GUI_FORMS_API Resolution final {
        Outcome outcome{Outcome::no_rule};
        const EnginePrimitive* primitive{};
        PrimitiveParameterBlock parameters{};
        // The level of the declaration that chose the primitive (or
        // built_in); built_in when no rule did.
        CascadeLevel level{CascadeLevel::built_in};
        // The expression whose value a parameter takes, by the parameter's
        // position, where the winning declaration of the parameter is one;
        // null elsewhere. The expressions belong to the compiled rules.
        std::array<const EngineExpression*, maximum_primitive_parameters> expressions{};
        // Each number parameter's em coefficient (P8c), by its position:
        // the engine adds the part's em times it to the value, within the
        // parameter's range. `parameters_read_em` is whether any is not 0.
        std::array<double, maximum_primitive_parameters> parameter_em{};
        bool parameters_read_em{};
        // Each number parameter's physical length in whole device pixels
        // (gui-study item 25), by its position: the engine takes it at the
        // part's surface scale, within the parameter's range, in place of
        // the value. `parameters_read_dpx` is whether any is not 0.
        std::array<double, maximum_primitive_parameters> parameter_dpx{};
        bool parameters_read_dpx{};
        // Where each color parameter's winning declaration took its color
        // (EC4), by the parameter's position; none for a default.
        std::array<ColourOrigin, maximum_primitive_parameters> parameter_origins{};
        // The inputs the part reads (E6): the primitive's declared inputs
        // and every input its expressions read, as expression input bits.
        std::uint64_t inputs_read{};
        // The part's transitions (E7): its opacity's and its scale's,
        // whatever draws it, and its primitive's parameters', when a
        // primitive does. They
        // belong to the compiled rules. `transition_count` are live.
        std::array<const CompiledTransition*, maximum_part_transitions> transitions{};
        std::size_t transition_count{};
        // The part's ambient effect, or null; it belongs to the rules.
        const AmbientEffect* ambient{};
        // The part's blend (blend_property): the last matching rule's.
        PartBlend blend{PartBlend::normal};
        // The part's font (font_property, P8c): the last matching rule's,
        // else the ui role.
        FontDeclaration font{};
        // The part's effect (effect_property): the last matching rule's
        // name, which belongs to the compiled rules, and whether any rule
        // declared one; `none` is declared with an empty name.
        std::string_view effect{};
        bool effect_declared{};
        // The part's effect colors (effect_primary_property,
        // effect_secondary_property): the last matching rule's of each, or
        // none.
        stxlib::Optional<EffectColourDeclaration> effect_primary{};
        stxlib::Optional<EffectColourDeclaration> effect_secondary{};
        // The winning declaration of each material field (EC1), by the
        // field's position, or null where no matching rule sets it; they
        // belong to the compiled rules. `materials_authored` is whether any
        // is set.
        std::array<const MaterialDeclaration*, material_field_count> materials{};
        bool materials_authored{};
        // The state derivation's inputs (gui-study item 27; gui_forms/theme/
        // state_layers): the layer the part's states take where its family
        // is layered (state_layered_family), whether its states are
        // disabled, and, by each material field's position, whether the
        // winning declaration's rule names a derived state (derived_state),
        // which sets the slot as written; every other set slot follows the
        // rule.
        StateLayer state_layer{StateLayer::none};
        bool state_disabled{};
        std::array<bool, material_field_count> materials_state_named{};
        // The serial of the part's inline style (PartFacts::inline_rules),
        // or 0: the declarations above may belong to it.
        std::uint64_t inline_serial{};
        // The serial of the part's user theme (PartFacts::user_rules), or
        // 0, likewise.
        std::uint64_t user_serial{};
        // The serial of the part's look (PartFacts::look_rules), or 0,
        // likewise.
        std::uint64_t look_serial{};
    };

    // The winning declaration of each recipe field (RecipeField) of the
    // rules matching a control, by the field's position, or null where no
    // matching rule sets it; they belong to the compiled rules. `authored`
    // is whether any is set.
    struct GUI_FORMS_API RecipeResolution final {
        std::array<const RecipeDeclaration*, recipe_field_count> fields{};
        // The cascade level of each winning declaration's rule, by the same
        // position; built_in where `fields` holds null. An authored color
        // (PartPaint::authored_foreground) stands under the important ones.
        std::array<CascadeLevel, recipe_field_count> levels{};
        // The winning declaration of each field among the matching rules
        // that name a part (a `::part(...)` rule, not a role or family
        // rule), by the same position, or null where none sets it. A field
        // two consumers share (stroke_width: a dial's arc and a canvas
        // part's line) is a canvas width only from a part rule, and
        // `fields` may hold another rule's: `:family(progress)` counts as a
        // class and outranks `node-canvas::part(lamp)` (two types).
        std::array<const RecipeDeclaration*, recipe_field_count> named_part_fields{};
        bool authored{};
        // As Resolution's (gui-study item 27): whether the control's states
        // are disabled, and, by each field's position, whether the winning
        // declaration's rule names a derived state.
        bool state_disabled{};
        std::array<bool, recipe_field_count> fields_state_named{};
    };

    // The recipe fields' cascade for a control: `facts` name no part and
    // the region role. Linear in the number of rules, and at once when no
    // rule sets a recipe field.
    [[nodiscard]] RecipeResolution resolve_recipe_fields(const PartFacts& facts) const noexcept;


    // Where one resolved field came from (T4 cascade spec, item 5).
    // `authored` is whether a rule set it; where none did, the built-in
    // recipe's value stands, at `built_in` in the built-in layer. `source`
    // and `selector` are the winning rule's provenance and selector, which
    // belong to the compiled rules (this table, or the facts' inline style
    // or user theme) and are null where no rule set the field; `origin` is
    // a color's (ColourOrigin, none for a value that is not a color).
    struct GUI_FORMS_API FieldProvenance final {
        bool authored{};
        CascadeLevel level{CascadeLevel::built_in};
        ThemeLayer layer{ThemeLayer::built_in};
        const RuleProvenance* source{};
        const RuleSelector* selector{};
        RuleSpecificity specificity{};
        ColourOrigin origin{};
    };

    // A registered style property's cascade (StyleDeclaration): the winning
    // declaration of `name` among the rules matching `facts`, the last in
    // ascending precedence, and where it came from (FieldProvenance: its
    // rule's level, layer, provenance and selector, belonging to the
    // compiled rules or to the facts' user theme, look or inline style), or
    // a null declaration, unauthored, where no matching rule defines it.
    // Forced high contrast passes over nothing: a style property is the
    // control's own, as its font is. Linear in the number of rules, and at
    // once when no rule set holds a style declaration.
    struct GUI_FORMS_API StyleResolution final {
        const StyleDeclaration* declaration{};
        FieldProvenance provenance{};
    };
    [[nodiscard]] StyleResolution resolve_style_value(const PartFacts& facts, std::string_view name) const noexcept;
    // The transition of the registered style property `name` among the
    // rules matching `facts` (StyleTransition): the last matching rule's
    // curve in ascending precedence, or none where no matching rule
    // declares one.
    [[nodiscard]] stxlib::Optional<MotionCurve> resolve_style_transition(const PartFacts& facts,
                                                                       std::string_view name) const noexcept;
    // Whether any rule holds a style declaration.
    [[nodiscard]] bool has_style_values() const noexcept { return style_values_set_; }

    // The provenance of every field of the part `facts` name: its
    // primitive parameters (by position; `parameter_count` are the chosen
    // primitive's, none when no rule selects one), its material fields and
    // its recipe fields (by their positions), as resolve(),
    // resolve_recipe_fields() and the primitive's parameters resolve them.
    struct GUI_FORMS_API PartProvenance final {
        std::array<FieldProvenance, maximum_primitive_parameters> parameters{};
        std::size_t parameter_count{};
        std::array<FieldProvenance, material_field_count> materials{};
        std::array<FieldProvenance, recipe_field_count> recipe_fields{};
    };

    // Fills `result` with the provenance of the part `facts` name, for an
    // editor's query: linear in the number of rules, allocating nothing.
    // Paint never calls it. The borrows in `result` stay valid while these
    // rules and the facts' inline style and user theme live.
    void resolve_provenance(const PartFacts& facts, PartProvenance& result) const noexcept;

    // The winning backdrop of the surface `facts` name (PartFacts::surface,
    // its root control's classes and ID): the last matching rule's, which
    // belongs to the compiled rules or to the user theme's, or null where no
    // matching rule declares one. `backdrop: none` wins as a chain of length
    // 0. Linear in the number of rules.
    [[nodiscard]] const BackdropDeclaration* resolve_backdrop(const PartFacts& facts) const noexcept;
    // The band of the window `facts` name (PartFacts::surface window, its
    // root control's classes and ID): each field from the last matching
    // rule that sets it, among the compiled rules and the user theme's.
    // Empty where none does, and for any surface but a window. Linear in
    // the number of rules.
    [[nodiscard]] BandDeclaration resolve_band(const PartFacts& facts) const noexcept;
    // The content effect of the control `facts` name (no part, no
    // surface): each content-effect field (content_effect_field) from the
    // last matching rule that sets it, among the compiled rules and the
    // user theme's, written into `fields` at the field's position; every
    // other position, and every field no rule sets, is null. Linear in the
    // number of rules; returns at once where no rule has a content effect
    // (has_content_effects).
    void resolve_content_effect(const PartFacts& facts,
                                std::array<const MaterialDeclaration*, material_field_count>& fields) const noexcept;
    // Whether any rule, or the user theme's, has a content effect.
    [[nodiscard]] bool has_content_effects() const noexcept { return uses_content_effects_; }

    // The cascade for one part: the winning primitive declaration, then
    // each of that primitive's parameters from the winning declaration of
    // it among the matching rules that select the same primitive, else its
    // declared default; and each material field from its winning
    // declaration among all the matching rules. Linear in the number of
    // rules; tables are small, and a theme with no rules returns at once.
    [[nodiscard]] Resolution resolve(const PartFacts& facts) const noexcept;

    // This compilation's serial number, unique among the compilations of
    // the process: a cache keyed by the addresses of the rules'
    // declarations (an assembled material, EC1) compares it first. A copy
    // takes a new one, since its declarations lie elsewhere; a move keeps
    // it with the declarations.
    [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; }

    // The match index's check (style resolver, step 1). Every cascade
    // above first finds the rules matching `facts`: by the index, which
    // tests only the rules filed under a name the facts hold, or, as the
    // permanent reference, by testing every rule (matches). Whether both
    // find the same rules for `facts`, in these rules and in the facts'
    // user theme, look and inline style. Linear in the number of rules;
    // tests and tools call it, paint never does.
    [[nodiscard]] bool index_agrees(const PartFacts& facts) const noexcept;
    // Whether these rules' names are numbered (the match index was built).
    [[nodiscard]] bool names_numbered() const noexcept { return index_selectors_.size() == rules_.size(); }
    // The number these rules know `name` by, or 0 for the empty name and
    // for a name no selector of theirs writes as a control type, stable
    // ID, class, part, family or item name. Where names_numbered, two
    // parts whose names have the same numbers match the same of these
    // rules' selectors (their ancestor compounds apart, which read the
    // ancestors' own names): a selector compares a name only with one it
    // writes. Meaningless where the names are not numbered.
    [[nodiscard]] std::uint32_t number_of_name(std::string_view name) const noexcept;
    // Whether the facts' ancestor states and their ancestors give every
    // rule with ancestor compounds the same answer, in each given set:
    // the proof of the states against the walk. The facts carry both.
    [[nodiscard]] bool ancestor_states_agree(const PartFacts& facts) const noexcept;
    // The states a part's matching can turn on (style resolver, step 2):
    // every state a rule or one of its `:not()` arguments names, among the
    // rules (these, and the facts' user theme, look and inline style) that
    // match `facts` whatever the facts' states are. Two parts whose facts
    // differ only in states outside these bits match the same rules, so a
    // row kept for one is the other's. `complete` is false where a set
    // could not be indexed for the facts; every state may matter then.
    struct GUI_FORMS_API TestedStates final {
        std::uint64_t standard{};
        std::uint16_t custom{};
        bool complete{true};
    };
    [[nodiscard]] TestedStates tested_states(const PartFacts& facts) const noexcept;

    // Makes every cascade of the process find its rules by the reference
    // (true) or by the index (false, the default): the same binary then
    // measures both, and a test compares their results.
    static void use_reference_matching(bool reference) noexcept;

private:
    // A checked declaration: the primitive a rule selects (null for
    // built_in) or one parameter's value, by its index in the primitive's
    // declarations.
    struct CompiledDeclaration final {
        bool selects_primitive{};
        const EnginePrimitive* primitive{};
        std::size_t parameter{};
        PrimitiveParameterValue value{};
        // An expression declaration: `program` gives the value.
        bool expression{};
        EngineExpression program{};
        // A number value's em coefficient (P8c).
        double em{};
        // A number value's physical length in device pixels (gui-study
        // item 25).
        double dpx{};
        // A color value's origin (EC4).
        ColourOrigin origin{};
    };

    struct CompiledScoped final {
        std::uint32_t name{};
        std::uint32_t definition{custom_property_undefined};
    };

    // A part's winning definition of each scoped name, by its position:
    // the theme's names among the theme's definitions, and an inline
    // style's names among the style's (which holds the theme's
    // definitions of its names too, P12b); and, by the theme's read_names_
    // positions, the names whose inline definition wins, one bit each.
    struct ScopedWinners final {
        std::array<std::uint32_t, maximum_scoped_custom_properties> definitions{};
        std::array<std::uint32_t, maximum_scoped_custom_properties> inline_definitions{};
        std::array<std::uint64_t, maximum_read_custom_properties / 64U> inline_won{};
        // The user theme's names among its own definitions.
        std::array<std::uint32_t, maximum_scoped_custom_properties> user_definitions{};
        // The look's names among its own definitions.
        std::array<std::uint32_t, maximum_scoped_custom_properties> look_definitions{};
    };

    // Which set a rule of a cascade is from: these rules, or the facts'
    // user theme, look or inline style.
    enum class RuleSource : std::uint8_t { theme, user, look, inline_style };
    static constexpr std::size_t rule_source_count = 4U;

    // A selector name as a number (the match index): its position in
    // index_names_ plus one, so 0 is "no name". A name the rules never
    // write has no number, and facts holding it take 0 for it: no rule
    // can ask for it.
    using NameNumber = std::uint32_t;

    // One `:not()` argument with its names as numbers and its states as
    // masks. `never` is an argument naming a custom state the state set
    // cannot hold (AnatomyStateSet::contains is false for it), which
    // therefore excludes nothing.
    struct IndexedExclusion final {
        NameNumber control_type{};
        NameNumber stable_id{};
        NameNumber family{};
        std::uint64_t standard_states{};
        std::uint16_t custom_states{};
        bool never{};
        // Its classes: `class_count` numbers from `classes_begin` in
        // index_classes_.
        std::uint32_t classes_begin{};
        std::uint32_t class_count{};
    };

    // One rule's selector with its names as numbers, by the rule's
    // position in rules_. Its role, surface, states, media condition and
    // ancestors are read from the rule itself.
    struct IndexedSelector final {
        NameNumber control_type{};
        NameNumber stable_id{};
        NameNumber part{};
        NameNumber family{};
        NameNumber item_id{};
        // Its classes, then its item's classes: numbers from
        // `classes_begin` in index_classes_.
        std::uint32_t classes_begin{};
        std::uint32_t class_count{};
        std::uint32_t item_class_count{};
        // Its `:not()` arguments: from `exclusions_begin` in
        // index_exclusions_.
        std::uint32_t exclusions_begin{};
        std::uint32_t exclusion_count{};
    };

    // A part's facts with their names as these rules' numbers. Classes
    // the rules never write are left out, so `maximum_classes` bounds the
    // classes that matter, not the classes a control has.
    struct IndexedFacts final {
        static constexpr std::size_t maximum_classes = 16U;
        NameNumber control_type{};
        NameNumber stable_id{};
        NameNumber part{};
        NameNumber family{};
        NameNumber item_id{};
        std::array<NameNumber, maximum_classes> classes{};
        std::size_t class_count{};
        std::array<NameNumber, maximum_classes> item_classes{};
        std::size_t item_class_count{};
    };

    // The rules of one set that match a part, as positions in the set's
    // rules_ in ascending order. `scan` instead says the walk must test
    // every rule of the set itself: the reference, and the fallback when
    // the facts or the matches exceed a bound here. Either way the walk
    // yields the same rules, so no bound here is a limit on a theme.
    struct SetMatches final {
        static constexpr std::size_t capacity = 64U;
        std::array<std::uint32_t, capacity> picks{};
        std::size_t count{};
        bool scan{};
    };

    // The rules matching a part in each set, by RuleSource. Found once a
    // cascade (match) and read by every walk of it.
    struct Matches final {
        std::array<SetMatches, rule_source_count> sets{};
    };

    struct CompiledRule final {
        CascadeLevel level{CascadeLevel::theme_sheet};
        RuleSpecificity specificity{};
        // Position in the authored sheet; later wins among equals.
        std::size_t order{};
        RuleSelector selector{};
        // The selector's standard and custom states as bits, set when the
        // rule is compiled so that matching compares two masks.
        AnatomyStateSet states{};
        // The keys the selector's ancestor compounds name (selector step 4).
        AncestorBloom ancestor_keys{};
        // Its place among the rules with ancestor compounds (ancestor
        // states), set by index_rules.
        std::uint32_t ancestor_ordinal{};
        // The primitive the rule selects, null when it selects built_in or
        // none; `selects` tells the two apart.
        bool selects{};
        const EnginePrimitive* primitive{};
        std::vector<CompiledDeclaration> parameters{};
        std::vector<CompiledTransition> transitions{};
        stxlib::Optional<AmbientEffect> ambient{};
        stxlib::Optional<PartBlend> blend{};
        stxlib::Optional<FontDeclaration> font{};
        // The rule's effect name (effect_property); empty for `none`.
        stxlib::Optional<gui_forms::String> effect{};
        // The rule's effect colors.
        stxlib::Optional<EffectColourDeclaration> effect_primary{};
        stxlib::Optional<EffectColourDeclaration> effect_secondary{};
        MediaCondition media{};
        // Checked material fields, at most one per field.
        std::vector<MaterialDeclaration> materials{};
        // Checked recipe fields, at most one per field.
        std::vector<RecipeDeclaration> recipe_fields{};
        // Checked style declarations and transitions, at most one per name.
        std::vector<StyleDeclaration> style_values{};
        std::vector<StyleTransition> style_transitions{};
        // A surface rule's checked backdrop.
        stxlib::Optional<BackdropDeclaration> backdrop{};
        // A window rule's checked band.
        stxlib::Optional<BandDeclaration> band{};
        // A control rule's checked content effect.
        std::vector<MaterialDeclaration> content_effect{};
        // Scoped custom properties (P12), by position in scoped_names_.
        std::vector<CompiledScoped> scoped_definitions{};
        std::vector<CompiledScoped> scoped_conditions{};
        // The names it reads, by position in read_names_ (P12b), and its
        // ThemeRule::source_position.
        std::vector<std::uint32_t> reads{};
        std::uint32_t source_position{};
        // ThemeRule::provenance, its layer the built-in one in the
        // engine's own table.
        RuleProvenance provenance{};
    };

    // Compiles `sheet`'s rules into `result` at their authored levels, or,
    // for the engine's own table, at CascadeLevel::built_in.
    static void add_rules(CompiledThemeRules& result, const ThemeRuleSheet& sheet, const PrimitiveRegistry& registry,
                          bool engine_table);
    // Numbers every compiled machine (CompiledTransition::machine), in rule
    // order, once the rules are final.
    void number_machines() noexcept;
    // One field's provenance from the rule whose declaration of it won,
    // drawn in `origin` (FieldProvenance; the borrows are the rule's).
    [[nodiscard]] static FieldProvenance field_provenance(const CompiledRule& rule, ColourOrigin origin) noexcept;
    // The winning rule's primitive and parameters into `result`.
    void resolve_primitive(const PartFacts& facts, const Matches& found, const ScopedWinners& winners,
                           const CompiledRule& chosen, Resolution& result) const noexcept;
    // The resolved transitions, ambient effect and blend of the matching
    // rules into `result`.
    void resolve_transitions(const PartFacts& facts, const Matches& found, const ScopedWinners& winners,
                             Resolution& result) const noexcept;
    // The part's winning definition of each scoped name, the theme's and
    // its inline style's, and the names whose inline definition wins.
    void resolve_scoped(const PartFacts& facts, const Matches& found, ScopedWinners& winners) const noexcept;
    // A rule's read names, mapped to read_names_ (which add_rules collects
    // first); false, with a diagnostic, for a rule to drop.
    static bool add_reads(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                          const CompiledThemeRules& result, CompiledRule& compiled);
    // The position of `name` in read_names_, if it is there.
    [[nodiscard]] stxlib::Optional<std::size_t> read_name_position(std::string_view name) const noexcept;
    // A rule's scoped definitions and conditions, mapped to scoped_names_;
    // false, with a diagnostic, for a rule to drop.
    static bool add_scoped(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                           CompiledThemeRules& result, CompiledRule& compiled);
    // The position of `name` in scoped_names_, if it is there.
    [[nodiscard]] stxlib::Optional<std::size_t> scoped_name_position(std::string_view name) const noexcept;
    // Adds the names `sheet`'s conditions read to scoped_names_.
    void collect_scoped_names(const ThemeRuleSheet& sheet);
    // A rule's transitions and ambient effect, checked; a defect drops the
    // one transition or the effect with a diagnostic.
    static void add_transitions(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                                CompiledRule& compiled);
    static void add_ambient(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                            CompiledRule& compiled);
    // A rule's blend declaration, checked; a defect drops it with a
    // diagnostic.
    static void add_blend(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                          const RuleDeclaration& declaration, CompiledRule& compiled);
    // A rule's effect color declaration, checked likewise.
    static void add_effect_colour(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                                  const RuleDeclaration& declaration, CompiledRule& compiled);
    // A rule's effect declaration, checked likewise.
    static void add_effect(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                           const RuleDeclaration& declaration, CompiledRule& compiled);
    // A rule's font declaration (P8c), checked likewise.
    static void add_font(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                         const RuleDeclaration& declaration, CompiledRule& compiled);
    // A rule's material fields, checked; a defect or a second declaration
    // of one field drops it with a diagnostic.
    static void add_materials(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                              CompiledRule& compiled);
    // The winning material fields of the matching rules into `result`.
    void resolve_materials(const PartFacts& facts, const Matches& found, const ScopedWinners& winners,
                           Resolution& result) const noexcept;
    // A rule's recipe fields, checked; a defect, a second declaration of
    // one field, or a selector naming a part or a role drops it with a
    // diagnostic.
    static void add_style_values(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                                 CompiledRule& compiled);
    static void add_recipe_fields(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                                  CompiledRule& compiled);
    // A rule's backdrop, checked; one on a rule that selects no surface, or
    // an invalid chain, is dropped with a diagnostic.
    static void add_backdrop(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                             CompiledRule& compiled);
    // A rule's band, checked; one on a rule that selects no window, or an
    // invalid one, is dropped with a diagnostic.
    static void add_band(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index, const ThemeRule& rule,
                         CompiledRule& compiled);
    // A rule's content effect, checked whole: one on a rule naming a part,
    // a role or a surface, a field content_effect_field refuses, a field
    // twice, an image mask layer, more than SurfaceMaterial::
    // maximum_mask_layers layers, or a color filter, blur or mask a group
    // effect does not admit (valid_paint_group_effect), is dropped with
    // material_field_invalid.
    static void add_content_effect(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index,
                                   const ThemeRule& rule, CompiledRule& compiled);

    // Whether `rule`, one of the facts' `source` set, matches the part.
    [[nodiscard]] static bool matches(const CompiledRule& rule, const PartFacts& facts, RuleSource source) noexcept;
    // Whether one `:not()` argument matches the part: every field it names
    // holds.
    [[nodiscard]] static bool exclusion_matches(const RuleExclusion& exclusion, const PartFacts& facts) noexcept;
    // Whether the selector's ancestor compounds match the part's ancestors.
    [[nodiscard]] static bool ancestors_match(const CompiledRule& rule, const PartFacts& facts) noexcept;
    // The same from the facts' ancestor states where `source` is given
    // there, else from the ancestors.
    [[nodiscard]] static bool ancestors_hold(const CompiledRule& rule, const PartFacts& facts,
                                             RuleSource source) noexcept;
    // These rules, a part's user theme's, its look's and its inline
    // style's, merged in ascending precedence.
    class RuleWalk;
    // Raises a user theme's opacity to user_theme_minimum_opacity.
    static void raise_user_opacity(LibraryVector<RuleDiagnostic>& diagnostics, std::size_t index,
                                   const ThemeRule& rule, CompiledRule& compiled);

    // -- The match index (rule_match_index.cpp) ------------------------------
    // Builds the index over rules_, once they are sorted and final.
    void index_rules();
    // The number of `name` among these rules' names, or 0.
    [[nodiscard]] NameNumber name_number(std::string_view name) const noexcept;
    // `facts` with their names as numbers; false when more of their
    // classes matter than IndexedFacts holds.
    [[nodiscard]] bool index_facts(const PartFacts& facts, IndexedFacts& indexed) const noexcept;
    // Whether the rule at `position` matches: matches() with the names
    // compared as numbers. With `states` false, whether it could match in
    // some states: its own states and its `:not()` arguments that name
    // states are passed over.
    [[nodiscard]] bool indexed_match(std::size_t position, const IndexedFacts& indexed, const PartFacts& facts,
                                     bool states, RuleSource source) const noexcept;
    // The rules a part with `indexed` names is tested against, sorted
    // (a position may repeat); false when they exceed `candidates`.
    static constexpr std::size_t candidate_capacity = 256U;
    [[nodiscard]] bool gather_candidates(const IndexedFacts& indexed,
                                         std::array<std::uint32_t, candidate_capacity>& candidates,
                                         std::size_t& count) const noexcept;
    // Adds this set's share of tested_states.
    void add_tested_states(const PartFacts& facts, TestedStates& tested, RuleSource source) const noexcept;
    [[nodiscard]] bool indexed_exclusion_matches(const IndexedExclusion& exclusion, const IndexedFacts& indexed,
                                                 const PartFacts& facts) const noexcept;
    // This set's rules matching `facts`, by the index; `scan` where a
    // bound is exceeded.
    void pick_matches(const PartFacts& facts, SetMatches& picked, RuleSource source) const noexcept;
    // The rules matching `facts` in these rules and in the facts' user
    // theme, look and inline style: by the index, or all `scan` under
    // use_reference_matching.
    void match(const PartFacts& facts, Matches& found) const noexcept;

    // Sorted by precedence, lowest first: level, then specificity, then
    // order. The cascade's winner for a property is the last match.
    std::vector<CompiledRule> rules_{};
    LibraryVector<RuleDiagnostic> diagnostics_{};
    // membrane: the elements are the std::string values published_values() lends
    LibraryVector<std::string> published_values_{};
    std::size_t built_in_rules_{};
    std::uint64_t serial_{};
    // Whether any rule sets a recipe field (resolve_recipe_fields).
    bool recipe_fields_set_{};
    // Whether any rule holds a style declaration (resolve_style_value).
    bool style_values_set_{};
    // Whether the rules are a control's inline style.
    bool inline_style_{};
    // Whether the rules are a user theme.
    bool user_theme_{};
    // Whether the rules are a composite control's look.
    bool look_{};
    bool uses_ancestors_{};
    // How many rules have ancestor compounds (ancestor states).
    std::size_t ancestor_rule_count_{};
    // Whether a compiled rule has a content effect (resolve_content_effect).
    bool uses_content_effects_{};
    // The scoped custom property names the rules' conditions read (P12),
    // at most maximum_scoped_custom_properties.
    std::vector<std::string> scoped_names_{};
    // The custom property names the rules read (P12b), at most
    // maximum_read_custom_properties.
    std::vector<std::string> read_names_{};
    // An inline style's (P12b): the serial of the theme compiled against,
    // and for each of its scoped names the position of the name in that
    // theme's read_names_, or no_read_name.
    static constexpr std::uint32_t no_read_name = 0xFFFF'FFFFU;
    std::uint64_t theme_serial_{};
    std::vector<std::uint32_t> theme_read_positions_{};
    // An inline style's (P12b): for each of its scoped names the position
    // of the name in that theme's scoped_names_, or no_read_name. Where
    // none of the style's definitions holds for a part, the theme's winner
    // does, as for a name the style reads but does not define.
    std::vector<std::uint32_t> theme_scoped_positions_{};

    // -- The match index's tables (index_rules) ------------------------------
    // The names the selectors write, sorted and distinct: a name's number
    // is its position here plus one.
    std::vector<std::string> index_names_{};
    // One a rule, by its position in rules_.
    std::vector<IndexedSelector> index_selectors_{};
    std::vector<NameNumber> index_classes_{};
    std::vector<IndexedExclusion> index_exclusions_{};
    // The rules filed under each name number, and under 0 the rules that
    // write no name: the positions of name n's rules are
    // index_filed_[index_filed_begin_[n] .. index_filed_begin_[n + 1]),
    // ascending. A rule is filed once, under its stable ID, else its
    // control type, else its part, else its first class, else its family,
    // else its item's ID, else its item's first class.
    std::vector<std::uint32_t> index_filed_begin_{};
    std::vector<std::uint32_t> index_filed_{};
};

// The engine's built-in rules (E7), compiled below every theme's: the
// docking drop tiles' fade (T2 GIVEN C2-1) and the ribbon's dithered rise
// (D3-1, G4-1). Static storage, made once on first use.
[[nodiscard]] GUI_FORMS_API const ThemeRuleSheet& built_in_theme_rules();

} // namespace gui_forms

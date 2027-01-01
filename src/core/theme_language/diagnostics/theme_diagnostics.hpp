#pragma once

#include "../source_text/theme_source_text.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::theme_language {

// What the theme compiler reports (PLAN.md section 2). An error refuses the
// whole theme, or the whole inline style, and the previously active one
// stays; a warning drops one declaration or rule and the rest applies (T3
// decisions B2 and B3).
enum class DiagnosticSeverity : std::uint8_t { error, warning };

// Each code's number is its stable record; its class is its hundreds digit
// (PLAN.md section 2): E1xx lexical, E2xx structure, E3xx selectors, E4xx
// values, E5xx limits, E7xx reserved names, W1xx unknown names, W5xx icons. Later
// phases add the other classes. An error's enumerator value is its number; a warning's is 1000 plus its number, so W104 and
// E104 stay distinct values.
enum class DiagnosticCode : std::uint16_t {
    // E1xx lexical.
    invalid_utf8 = 101,
    nul_byte = 102,
    unterminated_string = 103,
    unterminated_comment = 104,
    // A backslash outside a string (round 002, item 16).
    escape_not_admitted = 105,
    // `url(` not followed by a quoted string.
    bad_url = 106,
    // `<!--` or `-->`.
    token_not_admitted = 107,
    // A number with more than maximum_significant_digits significant digits.
    number_too_precise = 108,
    // A number that is not zero and lies outside the admitted magnitudes.
    number_out_of_range = 109,
    // E2xx structure: the first one found stops the parse (B2).
    // A token where the sheet's structure admits none of its kind.
    unexpected_token = 201,
    // A `{`, `(`, `[` or function never closed, or a closer with no opener
    // or the wrong one.
    unbalanced_block = 202,
    // A declaration's `;` outside every rule's block.
    declaration_outside_rule = 203,
    // An `@import` after another item.
    import_after_rules = 204,
    important_in_keyframes = 205,
    // A rule or at-rule inside a rule's block, or an at-rule inside an
    // at-rule's block (B1).
    nesting_not_admitted = 206,
    // A `@theme` header (T3 user themes) after another item, or a second
    // one: the header opens the sheet.
    theme_header_misplaced = 207,
    // E3xx selectors (B1).
    // A selector that is not one compound selector of the admitted forms.
    selector_syntax = 301,
    // A `+` or `~` combinator, nesting `&`, or whitespace inside a
    // `:is()`, `:where()` or `:not()` group. The descendant (whitespace)
    // and child (`>`) combinators are admitted between compounds.
    combinator_not_admitted = 302,
    // A CSS pseudo-class or pseudo-element outside the language: `:has()`,
    // the structural ones (`:nth-child()`, `:first-child`, ...), a `:not()`
    // inside a `:not()`, `::before` and the rest. `:is()`, `:where()` and
    // `:not()` are admitted.
    pseudo_class_not_admitted = 303,
    attribute_selector_not_admitted = 304,
    // A rule that tests a size (structure refactor stage B, 2.9; the size
    // rule): an `@container` query, or a media feature of width, height,
    // aspect ratio or orientation. A control's look is chosen by its states
    // and facts, never by its size, so that one resolution serves layout
    // and painting.
    size_test_not_admitted = 305,
    // E4xx values (B2: a bad value fails). 412 and 414
    // (transition_invalid, variable_kind_mismatch) are kept for later
    // phases: the motion lowering reports a transition the engine cannot
    // run as E405 or E403.
    // A value whose tokens are not a component of the admitted forms.
    value_syntax = 401,
    // An operand or argument of the wrong kind: units that do not agree, a
    // colour where a number is needed.
    value_wrong_kind = 402,
    // A number outside the range its position admits.
    value_out_of_range = 403,
    // A unit outside the language: `rem`, `vw`, `ch` and the rest.
    unit_not_admitted = 404,
    // A CSS form outside the language, such as `hwb()`, `sin()`, `attr()`
    // or `color-mix()` in a space other than srgb.
    value_form_not_admitted = 405,
    // A keyword the property's position does not list, such as an unknown
    // choice of a primitive parameter (raised from P5, the lowering).
    keyword_unknown = 406,
    // More layers than a material holds (SurfaceMaterial's
    // maximum_fill_layers), from P6b.
    too_many_layers = 407,
    // An expression the engine's compiler refuses (other than its budget).
    expression_invalid = 408,
    // A var() of a name no rule defines, with no fallback.
    variable_undefined = 409,
    variable_cycle = 410,
    // An `animation` naming keyframes no `@keyframes` rule defines (P7b).
    keyframes_undefined = 411,
    // A `url("resource:<name>")` the theme's resources do not list, or a
    // `url("bundle:<name>")` naming no image that ships with GUI.Forms
    // (the detail is then `bundle:<name>`).
    resource_unknown = 413,
    // role() of a colour role the theme's palette does not declare (P8,
    // owner decision D2 of 2026-10-28).
    colour_role_undefined = 415,
    // A var() of a custom property defined in more than one place, read
    // where it cannot vary (P12): in `@keyframes` or in the palette.
    variable_cannot_vary = 416,
    // An `effect` naming an effect the effect registry the compilation was
    // given does not hold (EP-3); without a registry, only the name's form
    // is checked.
    effect_unknown = 417,
    // A `contrast` relation of `@relations` (perceptual depth, owner
    // 2026-11-29, ruling 4) that the compiled theme breaks: text below its
    // ratio on a layer in some state and scheme. It refuses the theme.
    relation_contrast_broken = 420,
    // A theme package's floor (its manifest's `floor`, runtime themes,
    // owner 2026-11-29) whose evaluated recipes do not make a valid theme.
    // It refuses the package; a runtime theme never stops the program.
    floor_invalid = 421,
    // E5xx limits (T3 decision E2).
    sheet_too_large = 501,
    too_many_rules = 502,
    too_many_declarations = 503,
    nesting_too_deep = 504,
    string_too_long = 505,
    too_many_imports = 506,
    // An expression whose program has more than
    // maximum_expression_operations instructions or needs a deeper stack
    // than maximum_expression_stack.
    expression_over_budget = 507,
    // A rule reading custom properties defined in more than one place whose
    // definitions combine more than maximum_variable_combinations ways
    // (P12, PLAN.md section 1.11), or colour roles whose palette variants
    // combine more than maximum_variable_steps ways (P8b).
    too_many_variable_combinations = 508,
    // The derived limits of PLAN.md section 6:
    // more than maximum_is_arguments arguments in one `:is()`.
    too_many_is_arguments = 509,
    // An expanded selector of more than maximum_simple_selectors simple
    // selectors.
    selector_too_long = 510,
    // More than maximum_custom_properties distinct custom property names.
    too_many_custom_properties = 511,
    // A value of more than maximum_substituted_tokens tokens once its var()s
    // are substituted.
    substitution_too_long = 512,
    // A sheet whose lowered records would take more than
    // maximum_lowered_bytes (the selector lists and their copies of each
    // rule's declarations, PLAN.md P5).
    lowered_sheet_too_large = 513,
    // More than maximum_keyframes_rules `@keyframes` rules in one sheet
    // (R2-14, P7b).
    too_many_keyframes = 514,
    // More than maximum_scoped_custom_properties names that some rule's
    // selector redefines read in one sheet (P12, PLAN.md section 1.11).
    too_many_scoped_variables = 515,
    // A sheet whose lowering would take more than its lowering_budget:
    // its rules lowered over every `@media` query, variable world and
    // palette variant (audit H8).
    compile_work_exceeded = 516,
    // More than maximum_depth_relations `@relations` rules in one sheet
    // (audit M35).
    too_many_relations = 517,
    // E6xx package (P10, owner decisions of 2026-10-28 on theme.json): the
    // theme is refused, and the running one stays.
    // A manifest that is not JSON, or not the schema: a key missing, of
    // the wrong kind, ill-formed or unknown.
    manifest_invalid = 601,
    // A package file, the sheet or a resource, whose bytes do not have the
    // hash the manifest gives them; the detail is its path (owner decision
    // 2a of 2026-10-28).
    file_hash_mismatch = 602,
    // An `@import` of a theme that is not installed, or that the manifest's
    // `imports` does not list.
    import_not_installed = 603,
    // An installed theme whose manifest's hash is not the one the
    // importing manifest pins, or whose own files fail their hashes.
    import_hash_mismatch = 604,
    // A theme that imports itself, through any chain of imports.
    import_cycle = 605,
    // A published value the manifest lists that is ill-formed, listed
    // twice, or that the application does not publish.
    published_value_invalid = 606,
    // A manifest whose engine bound the running engine does not meet; the
    // detail is the version needed (C8).
    engine_too_old = 607,
    // A base the registry does not hold (ThemeCompileOptions::base_theme),
    // or a base chosen both by id and as bare; the detail says which.
    base_not_registered = 608,
    // E7xx reserved names: a theme that defines an engine input or a
    // published value (R2-06).
    reserved_input_set = 701,
    // E8xx form documents (stage FD, phase FD2): the document is refused
    // before anything is built, every defect reported.
    // A form document whose top level is not exactly one object (stage FD).
    form_root_invalid = 801,
    // An object whose type the form schema does not list.
    form_type_unknown = 802,
    // A stable ID written on two objects of one document.
    form_identity_repeated = 803,
    // A property that the object's type does not list, set in an attribute
    // or named by a `bind` element.
    form_property_unknown = 804,
    // A property the object's type does not let a document set.
    form_property_read_only = 805,
    // A property written twice on one object: under two spellings, as an
    // attribute and by a `bind` element, or by two `bind` elements.
    form_member_repeated = 806,
    // A value that is not one of the forms the property's kind admits, or
    // that the property refuses.
    form_value_invalid = 807,
    // 808 is retired: it refused a malformed `on-` handler reference, and
    // handler references are no longer admitted (E816).
    // An object inside an object whose type holds no children, a span
    // where none is admitted, or a `bind` element holding anything.
    form_children_not_admitted = 809,
    // A style block in an object's block: a form is ontological, and its
    // objects' look belongs to the project theme, reached by `classes`
    // (owner, 2026-11-05). The block still parses, so that an editor keeps
    // the document's text.
    form_style_block = 810,
    // A value, a child or an object the run-time types refuse while a form
    // loads (FD3): the detail is the refusal. Nothing loaded is kept.
    form_load_refused = 811,
    // An object, value or binding the C++ generator cannot spell (FD5): a
    // type without a C++ name, a stable ID that is no member name or that
    // spells another's, a binding source with a reserved spelling. Nothing
    // is generated.
    form_generation_refused = 812,
    // A presentation property (a font or a colour) written in a
    // form document: a form is ontological, and its objects' look belongs
    // to the project theme, reached by `classes` (owner, 2026-11-04). A
    // property marked as content (PropertyDescriptor::content_value) is
    // not presentation and stays.
    form_presentation_property = 813,
    // A grid span that conflicts (study 10.9): two spans of one container
    // sharing a cell or a name, a span past the grid's limit or covering a
    // cell a child is placed at other than its anchor, an `area` naming no
    // span of the parent, or a `cell` inside a span. Every conflict is
    // reported.
    form_span_conflict = 814,
    // A string escape the form language does not admit (form_model.hpp,
    // Strings): the detail is the escape as written.
    form_escape_invalid = 815,
    // An `on-<interaction>:` handler reference (owner ruling FD-6 R6,
    // 2026-11-07): a form never names program code; behaviour is attached
    // from program logic. The detail says so.
    form_handler_removed = 816,
    // A binding written wrong (form_model.hpp, Bindings): a `bind` element
    // without its property or its source, a source that is not one C++
    // identifier, an empty field, a field or mode on a Command, a property
    // that is not bindable (a window's, a parent-provided one), or a Value
    // binding of a kind no Value carries.
    form_binding_invalid = 817,
    // A `bind` attribute the language does not know, or one not admitted
    // where it is written (`update` on a value source or a non-text
    // property, `update` with `mode="one-way"`, `mode="two-way"` on a
    // one-way property); the detail names it.
    form_binding_option_invalid = 818,
    // A binding the loader cannot make from the sources it was given: no
    // source of that name, a source of another kind than the property's, or
    // a field source refusing the binding. Nothing loaded is kept.
    form_binding_source_refused = 819,
    // A property a form spells another way (owner ruling of 2026-11-11:
    // layout_direction is written right-to-left): the detail names the
    // spelling to write and how its values map.
    form_property_renamed = 820,
    // A form document that is not XML of GUI.Forms' bounded subset
    // (form_xml.hpp): the detail names the reader's XmlError. Also an
    // object element holding text, and a missing, wrong or extra namespace
    // declaration (form_model.hpp).
    form_xml_invalid = 821,
    // A size or position written on a child of a CSS layout panel
    // (`bounds` on a child of a flex-panel, grid-panel or block-panel,
    // as an attribute or bound): the panel places its children, so a
    // child's size is its item style's `width` and `height`, which the
    // detail names (layout study, decision 2).
    form_bounds_in_flow = 822,
    // `placement` written where it means nothing (layout study, decision
    // 3): on a CSS layout panel, which places its children by flow, or
    // with a value other than `absolute` on a container that places its
    // children by their bounds; the detail says which.
    form_placement_invalid = 823,
    // A geometry element (layout study 9.5) the form cannot hold: an
    // absolute coordinate, a placement its kind or its container does not
    // admit, a reference to anything but a direct child (or an earlier
    // well), an unknown attribute, or content; the detail names which.
    form_geometry_invalid = 824,
    // The form operators (gui-study items 18 to 20; form_model.hpp,
    // Operators): a `pair` without exactly two object children, or holding
    // anything else (a binding, a span, geometry, text) or an attribute.
    form_pair_invalid = 825,
    // A `run` with fewer than two members, an `axis` other than row or
    // column, a `distribute` other than left, center, right, justify or
    // equispaced, anything but objects and pairs inside it, or another
    // attribute.
    form_run_invalid = 826,
    // `bounds` written or bound on a member of a pair or a run: placement
    // inside the operator is the operator's.
    form_operator_bounds = 827,
    // A pair or a run in a container that has no tracks for it: one that
    // places its children absolutely (panel, group-box, any container
    // that is no CSS layout panel) or a block-panel; a run anywhere but a
    // flex-panel. The detail names the container.
    form_operator_placement = 828,
    // An operator inside an operator other than a pair inside a run (a
    // run of pairs): a pair or a run in a pair, a run in a run. One
    // relation per child.
    form_operator_nesting = 829,
    // An operator attribute whose value names an object of the document:
    // no operator names another control.
    form_operator_reference = 830,
    // A `style` or an `item-style` a CSS layout panel refuses, found by the
    // form model with the layout style reader and the panel's admitted set
    // (FormSchemaType::check_style): one per reader diagnostic, detailed
    // `<code name> at <line>:<column> (<property>): <detail>`, or the panel's
    // `does not admit ...`. A style a program sets at run time stays E811.
    form_layout_style_refused = 831,
    // E9xx composite-control documents (cp34, the composite-control language,
    // design note 5.3): the document is refused, every defect reported.
    // A composite-control document (`.control`) that is not XML of the bounded subset: the detail
    // names the reader's XmlError. Also text in an element other than <look>
    // and <description>, and a missing, wrong or extra namespace declaration.
    control_xml_invalid = 900,
    // A root that is not one <control> with a kebab-case `name`, a
    // `version` of the form <major>.<minor> and a known `base`, or a name a
    // registered type already has.
    control_root_invalid = 901,
    // An element the composite namespace does not have, or one written where
    // its parent does not admit it.
    control_element_unknown = 902,
    // An attribute the element does not have.
    control_attribute_unknown = 903,
    // An attribute the element requires, missing: a part's `name`, a drag's
    // `mode`.
    control_attribute_missing = 904,
    // A word outside its closed vocabulary: a role, state, kind, family,
    // mark, shape, semantic role or action, trigger, condition, action,
    // function or key; the detail names the vocabulary.
    control_vocabulary_unknown = 905,
    // A name declared twice in its namespace: two parts, properties, events,
    // commands or custom states of one name, or two children of one local ID.
    control_name_repeated = 906,
    // More than 30 declared parts (the anatomy's 32 with the region and the
    // focus part) or 16 custom states.
    control_limit_exceeded = 907,
    // A custom <state> named as a standard state.
    control_state_shadows_standard = 908,
    // A geometry or state program reading an engine input (the pointer, time
    // or scale): layout is deterministic and the engine's.
    control_geometry_engine_input = 909,
    // Physical `left` or `right` in geometry: positions are logical, start
    // and end, which mirror under right-to-left.
    control_physical_direction = 910,
    // An active part (one that takes the pointer) with nothing to activate:
    // `press` without `activates` and without `drag`.
    control_part_inactive = 911,
    // A command no part, key, rule or semantic action runs.
    control_command_unreachable = 912,
    // A drag written wrong: a part pressing `drag` without a <drag>, a <drag>
    // on a part that does not press `drag`, `preview` in live mode or writing
    // a property that is not presentational, a `maps-to` of the wrong kind
    // for the drag's `kind`, or a result the keyboard cannot reach.
    control_drag_invalid = 913,
    // An active or focusable composite without a semantic role, a name
    // source or a visible focus cue.
    control_semantics_missing = 914,
    // A key on Tab, or on Enter or Escape without `claims="dialog-key"`.
    control_key_not_admitted = 915,
    // A colour or font property other than the admitted authored colours
    // (authored-background, authored-foreground, content-color), declared or
    // written on a child: the look belongs to the theme.
    control_presentation_property = 916,
    // Style outside <look>: an element named `style`.
    control_style_outside_look = 917,
    // A name that refers to nothing declared: a part, property, event,
    // command, state or child the document does not have.
    control_reference_unknown = 918,
    // A cycle among aliases, ranges or derived states.
    control_cycle = 919,
    // A <look> rule whose selector names another type: a composite's look
    // styles only itself and its parts.
    control_look_foreign_type = 920,
    // A child written wrong: a type the schema does not list, a property its
    // type does not have, an ID that is not a local `@name`, a child inside a
    // type that holds no children, or more than one <slot>.
    control_child_invalid = 921,
    // A declaration's value that is not one of the forms it admits: a flag
    // that is not yes or no, a default not of the property's kind, a version
    // or threshold that is not a number.
    control_value_invalid = 922,
    // Within one major version, a name or kind in the lock file
    // (<name>.control.lock) that the document removed, renamed or changed.
    control_lock_violation = 923,
    // An expression that does not parse (control_expression.hpp): the detail
    // says what was found.
    control_expression_invalid = 924,
    // An expression over its budget: more than 64 instructions or nested
    // deeper than 16.
    control_expression_over_budget = 925,
    // E999 is temporary: a form a later phase gives its meaning, refused
    // until then so that no interim meaning ships (PLAN.md P4: a custom
    // property with several definitions, until P12; P5: `!important`, the
    // at-rules, and the properties of P6 to P8).
    not_yet_built = 999,
    // W1xx unknown names (B3): the item is dropped and the rest applies.
    // A property name the language does not know; the declaration is
    // dropped.
    unknown_property = 1101,
    // A `primitive:` the registry does not have; its parameters are dropped
    // with it.
    unknown_primitive = 1102,
    // A function the language does not know, as a property's value.
    unknown_function = 1103,
    // An at-rule the language does not have (it has @import, @media,
    // @keyframes, @theme, @filter, @relations, @seed, @structure and
    // @stock-icons); its block is skipped.
    unknown_at_rule = 1104,
    // An `@media` feature the language does not know (P8): its query is
    // skipped, and with it a block whose only query it is.
    unknown_media_feature = 1105,
    // A control type, part, role, state or pseudo-class the vocabulary does
    // not know; the rule is dropped. A part the selector's control type
    // lacks drops only its own selector from the list.
    unknown_selector_name = 1106,
    // A known CSS property the language leaves out, such as `float`,
    // `grid-template` or `aspect-ratio`; the declaration is dropped, with
    // the property named.
    property_not_admitted = 1107,
    // A registered primitive the engine's budgets refuse (R2-08): one
    // declaring more than maximum_operations_per_device_pixel operations
    // per device pixel, or declaring no bound.
    primitive_over_budget = 1108,
    primitive_cost_unbounded = 1109,
    // A `backdrop:` in a rule whose selector is not a window or popup
    // selector (owner decision 2026-11-04): a backdrop belongs to a surface
    // only. The declaration is dropped.
    backdrop_not_on_window = 1110,
    // A `band-*` declaration in a rule whose selector is not a window
    // selector (owner, 2026-11-08): the outer band belongs to a top-level
    // window only. The declaration is dropped.
    band_not_on_window = 1111,
    // A declaration in a rule naming a part a themed control does not let
    // a rule reach: a surface property on a TextBox's face or edge, drawn
    // only while an application overrides the field's look (its themed
    // ground is its well), and a colour or surface property on its
    // content, whose text runs share no part identity. The declaration is
    // kept; the detail says what to style instead.
    part_not_themed = 1112,
    // A `font-family` entry naming a family the registry does not have (a
    // host font, a generic family, a face only GUI.Drawing ships): the
    // entry is passed over and the next family, or the role, draws (owner
    // decision of 2026-11-13: a fallback with a warning, not a refusal).
    // When no named family is available and no role is written, the
    // declaration is dropped.
    font_family_unavailable = 1113,
    // W3xx versions (R2-07): the sheet declares a newer engine than the
    // running one, reported once; and, in such a sheet, a keyword the
    // running engine lacks, whose declaration is dropped.
    needs_newer_engine = 1301,
    keyword_from_newer_engine = 1302,
    // W2xx colour (P8, A4): a literal colour in a text or edge position
    // (`color`, the border colours, keylines and the outline), which
    // forced high contrast can only replace by its position. The
    // declaration still applies.
    literal_colour_unremappable = 1201,
    // W4xx inline (P9, E1): a window drawing a control's inline style
    // under a theme with rules of its own, reported once per window; the
    // file names the control (`inline:<control>`).
    inline_with_theme = 1401,
    // A sheet with `@media (prefers-color-scheme: dark)` rules that does not
    // declare a dark variant (`:root { color-scheme: light dark }`): a
    // window in the dark scheme shows GUI.Forms' own dark theme instead,
    // so those rules apply nowhere (T4 theme variants). Reported once.
    scheme_rules_without_variant = 1402,
    // A window in a colour scheme its theme has no variant for, shown in
    // GUI.Forms' own theme in that scheme (Window::theme_fallback):
    // reported once per theme and scheme by the application's resources;
    // the file names the theme (`theme:<id>`), the detail the missing
    // scheme and the fallback.
    theme_variant_missing = 1403,
    // A colour set on a control rather than in the theme (back_color,
    // fore_color): applied, but not recommended practice, since a theme's
    // variants cannot adapt it (T4 theme variants, stage A). Reported once
    // per control and property; the file names the control
    // (`inline:<control>`), the property the property.
    inline_colour = 1404,
    // A control the theme declares clear (`background: transparent`, owner
    // decision 2026-11-04) that still painted a full-face fill of its own:
    // its cover is not reported, so the backdrop is drawn beneath a face
    // that hides it. Reported once per control; the file names the control
    // (`inline:<control>`).
    clear_control_paints_face = 1405,
    // A relation of `@relations` other than `contrast` that the compiled
    // theme breaks (order, step, near, distinct; ruling 4): reported, and
    // the theme is kept.
    relation_broken = 1406,
    // W95x composite-control documents (design note 5.3, 8.8): a custom
    // state the document's <look> gives no rule (state completeness).
    control_state_without_cue = 1950,
    // W5xx icons (user themes, USER_THEMES.md section 6): a user theme's
    // `icons/<identifier>.png` naming no program icon, or one the program
    // marks fixed, or an image the rules refuse (not decoding, over 1024 by
    // 1024 pixels or 1 MiB, or fully transparent). The file is ignored and
    // the program's icon stays.
    icon_unknown = 1501,
    icon_not_overridable = 1502,
    icon_refused = 1503,
};

[[nodiscard]] DiagnosticSeverity diagnostic_severity(DiagnosticCode code) noexcept;
// The code's snake_case name, such as `invalid_utf8`.
[[nodiscard]] std::string_view diagnostic_code_name(DiagnosticCode code) noexcept;
// The code as diagnostics print it: its severity letter and number, such as
// `E101`.
[[nodiscard]] std::string diagnostic_code_label(DiagnosticCode code);

// One diagnostic. `file` is the sheet's name (ThemeSource::file); `rule` is
// the rule's label and `property` the declaration's property, each empty
// where there is none (always in lexical diagnostics); `detail` is one
// argument, such as the limit exceeded.
struct ThemeDiagnostic final {
    DiagnosticCode code{DiagnosticCode::invalid_utf8};
    std::string file{};
    SourcePosition position{};
    std::string rule{};
    std::string property{};
    std::string detail{};

    friend bool operator==(const ThemeDiagnostic& left, const ThemeDiagnostic& right) noexcept {
        return left.code == right.code && left.file == right.file && left.position == right.position &&
               left.rule == right.rule && left.property == right.property && left.detail == right.detail;
    }
};

// The most diagnostic records one compilation keeps (a derived limit, T3
// round 002 item 14); the rest are counted.
inline constexpr std::size_t maximum_diagnostic_records = 1000U;

// A compilation's diagnostics, in the order found. Caller-owned and reused:
// clear() ends the records' lifetimes and keeps the capacity.
class ThemeDiagnosticList final {
public:
    // Keeps the record if fewer than maximum_diagnostic_records are kept,
    // and counts it either way. When the records are full, an error takes
    // the place of the latest kept warning (that warning is counted as
    // dropped), so an error is lost only behind maximum_diagnostic_records
    // other errors.
    void add(ThemeDiagnostic diagnostic);
    // Gives each kept record from position `first_record` on the rule and
    // the property, where it names none: the lowering names them for the
    // diagnostics of the stages it calls.
    void name_context(std::size_t first_record, std::string_view rule, std::string_view property);
    // While muted, a warning is neither kept nor counted: the lowering
    // mutes the warnings of a block it lowers again (a second media query,
    // a palette variant's copy of a rule), which its first lowering
    // already reported. Errors are kept as ever. clear() unmutes.
    void mute_warnings(bool muted) noexcept { warnings_muted_ = muted; }
    [[nodiscard]] bool warnings_muted() const noexcept { return warnings_muted_; }
    void clear() noexcept;

    [[nodiscard]] std::span<const ThemeDiagnostic> records() const& noexcept { return records_; }
    std::span<const ThemeDiagnostic> records() const&& = delete;
    [[nodiscard]] std::size_t error_count() const noexcept { return errors_; }
    [[nodiscard]] std::size_t warning_count() const noexcept { return warnings_; }
    // Records counted but not kept.
    [[nodiscard]] std::size_t dropped_count() const noexcept { return dropped_; }

private:
    std::vector<ThemeDiagnostic> records_{};
    std::size_t errors_{};
    std::size_t warnings_{};
    std::size_t dropped_{};
    bool warnings_muted_{};
};

// The diagnostic's log line, without a line break:
//   gui-forms-theme=error|code:E101 invalid_utf8|file:a.theme.css|line:3|column:7|rule:|property:|detail:
// In the file, rule, property and detail fields, '%', '|' and the bytes
// below 0x20 and 0x7F are written as '%' and two uppercase hex digits, so a
// line holds exactly the fields it names.
[[nodiscard]] std::string theme_diagnostic_log_line(const ThemeDiagnostic& diagnostic);

// The longest detail a diagnostic copies from a sheet.
inline constexpr std::size_t maximum_detail_bytes = 64U;

// At most maximum_detail_bytes of `text`, cut before a UTF-8 continuation
// byte so the detail stays whole scalar values.
[[nodiscard]] std::string clipped_theme_detail(std::string_view text);

// Writes each kept record's log line to `stream` (the library passes
// stderr), then, when records were dropped, one line counting them:
//   gui-forms-theme=dropped|count:<n>
void write_theme_diagnostics(const ThemeDiagnosticList& diagnostics, std::FILE* stream);

} // namespace gui_forms::theme_language

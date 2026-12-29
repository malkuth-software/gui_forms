#pragma once

// A form document's model (stage FD, phase FD2): the objects, properties
// and bindings a read `.form` document (XML, form_xml.hpp) describes,
// checked against a form schema before anything is built. Internal until
// stage D (owner decision FD-6).
//
// Spelling: a document writes the registry's names in kebab-case
// (`check-box`, `tab-index`): an object's element is its type, an attribute
// its property. The schema holds them as registered (`check_box`,
// `tab_index`). A written name holding '_' names nothing.
//
// Values are attribute values, decoded by XML. By the property's kind:
// - boolean: `true` or `false`;
// - signed and unsigned integers: one integer number;
// - number: one number;
// - text: the whole attribute value, as XML decodes it (a line feed is
//   `&#10;`: XML turns a literal one into a space). An attribute is always
//   a value, never a binding (Bindings below), so no text needs an escape;
// - point and size: two numbers (x y, width height);
// - rectangle: four numbers (x y width height);
// - insets: one, two or four numbers in CSS order (all; vertical and
//   horizontal; top right bottom left);
// - color: one hash of three, four, six or eight hexadecimal digits;
// - enumeration: one choice, or for a flags enumeration one or more
//   choices separated by whitespace;
// - font (owner decision FD6-3): `<role> <size> <weight> [italic]
//   [spacing <n>]`, the role control, content or monospace, a positive
//   size, a weight from 1 to 1000, a letter spacing in logical pixels
//   (`font="control 12 700 italic"`, `font="control 12 700 spacing 0.24"`);
// - collection (owner decision FD6-4): items separated by whitespace, for
//   a property whose default is a text collection (`items="AM FM"`); an
//   item that holds whitespace or begins with a quote is a string (see
//   Strings below): `items="AM 'Wide FM'"`;
// - image: the name of an image resource of the application
//   (ApplicationResources::icon; icon_identifier_valid: segments of
//   lowercase letters, digits and dashes joined by `.`), held in the model
//   as that text; the loader (FormSources::use_resources, else the current
//   Application's resources) and the generated code
//   (gui_forms::form_image_resource) resolve it when the object is made,
//   and a name no resource holds is E811 at load and a throw from
//   initialize_component;
// - object and other collections: not yet expressible (E999).
// The other kinds' words and numbers are separated by whitespace, as
// before: `bounds="16 16 300 28"`, `anchor="top right"`.
//
// Strings (a collection's quoted items): a string is
// written between double or single quotes on one line (single quotes in a
// double-quoted attribute).
// A backslash begins an escape, and these are the only ones:
// - `\n` a line feed, `\r` a carriage return, `\t` a tab;
// - `\"`, `\'` and `\\` the quote or the backslash itself;
// - `\u{H}` the Unicode scalar of one to six hexadecimal digits H, from
//   U+0001 to U+10FFFF and no surrogate (`"Ω"` is `"\u{3A9}"`).
// Any other escape, a backslash before a line break included, is refused
// (E815 form_escape_invalid, its detail the escape as written).
// quote_form_string writes a text so that reading it gives the text back.
//
// Bindings (owner rulings FD-6 R1 and R2, 2026-11-07; binding elements,
// owner 2026-11-21): a binding is structure, so it is an element of its
// own, a `bind` child of the object whose property it binds:
//
//   <check-box id="settings.auto" text="Save automatically">
//     <bind property="checked" to="autosave"/>
//   </check-box>
//
// The reserved element `bind` is no object and has no `id`. It is admitted
// directly inside any object, a type that holds no children included, and
// holds nothing itself (E809 otherwise). Its attributes:
// - `property` (required): the bound property, in kebab case, as its
//   attribute would be written. One the object's type lacks is E804; one
//   also written as an attribute, or bound by an earlier `bind`, is E806.
// - `to` (required): one C++ identifier, the owner's member the generated
//   code reads (`owner.<to>`), or the name a run-time load's FormSources
//   gives. Without a field it is a scalar Value (a boolean property's
//   Value<bool>, a signed integer's Value<int>, a number's Value<double>).
// - `field`: with it, `to` is a BindingSource and the field is one of its
//   records' fields, for a property of any kind (the whole attribute
//   value; not empty).
// - `mode`: `one-way` narrows a two-way default; `two-way` restates it,
//   and is refused (E818) on a property whose default is one way. The
//   default is the property's (PropertyDescriptor::binding_direction): two
//   way for what the user changes through the control, one way otherwise.
// - `update`: `on-change` or `on-validate` (the default) chooses when a
//   two-way text property bound to a field writes back.
// - `converter`: one C++ identifier naming a FormConverter
//   (form_binding.hpp) that converts the field's value to the property's
//   and back: the owner's member for generated code (`owner.<converter>`),
//   or the name a run-time load's FormConverters gives (E819 when it gives
//   none). It needs `field` (E818 otherwise).
// Any other attribute is E818. `<bind property="command" to="<source>"/>`
// binds a button's Command (a type whose FormSchemaType::bind_command is
// set; commands are state), by its source alone. The form root's window
// properties and the properties a parent provides to its children are not
// bound. An attribute is always a literal value: there is no binding
// written in one.
// The loader and the generated code bind each property at its `bind`
// element's place in document order (after the object's attributes, which
// are read first), the source's value taken and the subscription made in
// one step (form_binding.hpp). A malformed binding is E817, an option not
// admitted E818.
//
// A form never names program code (owner ruling FD-6 R6): an
// `on-<interaction>` attribute is refused (E816); behaviour is attached
// from program logic. A mockup load alone (FormModelOptions::
// admit_handlers, gui_forms/forms/form_mockup) admits one as a declared
// handler, which records itself and runs nothing (FormModel::handlers). An element named `style` is refused (E810): the look
// belongs to the theme, reached by `classes`.
//
// Spans (study 10.9): directly inside an object whose type holds spans
// (FormSchemaType::holds_spans), `<span name="<name>" anchor="<row>
// <column>" rows="<n>" columns="<n>"/>` declares one region of its grid.
// The reserved element `span` is no object: its name is the span's, in the
// container's namespace and not a stable ID, and it may be omitted (an
// anonymous span, placed into by its anchor). `rows` and `columns` default
// to 1; `anchor` is required. The children write `area="<name>"` or
// `cell="<row> <column>"`, the child properties such a type provides.
//
// Placement (layout study, decisions 2 and 3): a CSS layout panel (a type
// that provides its children `item_style`: flex-panel, grid-panel,
// block-panel) places its children by flow, so `bounds` on one of its
// children, written or bound, is refused (E822 form_bounds_in_flow): the
// child's size is its item style's `width` and `height`. A container that
// places its children by their bounds (FormSchemaType::places_by_bounds:
// panel, group-box, their scaled kinds, tab-page, user-control) admits the
// reserved attribute `placement="absolute"`, which states that placement
// and changes nothing: such a container places absolutely whether or not
// it is written (FormObject::placement_marked records it, for the example
// lint). Any other value there, or `placement` on a CSS layout panel, is
// E823 form_placement_invalid. Elsewhere `placement` is an ordinary name:
// a type's own property of that name (an anchored overlay layer's), or
// E804.
//
// The window's size (layout study, decision 4): the form root's
// `client-size` is two numbers, or the word `content`
// (form_client_size_content), which sizes the client area to the root
// control's max-content size and takes the window's minimum size from its
// min-content width (Window::size_client_to_content). The model holds
// `content` as the text "content" in the property's value; two numbers
// are a Size, as for any size property.
//
// Geometry (layout study 9.5): directly inside an object whose type holds
// geometry (FormSchemaType::holds_geometry), an element named for a kind,
// `well`, `seam`, `fold`, `shelf` or `relief`, declares one geometry object
// of its container. Like `span` it is no object: its `name` is in the
// container's geometry namespace and may be omitted, and it holds nothing.
// Each kind takes exactly one placement, every one relative to the layout:
// - well: `fill="content"`, `area="<grid area>"` or `around="<ids>"`;
// - seam: `between="<id> <id>"`, `edge="top|bottom|start|end"` or
//   `gaps="rows|columns|both"`;
// - fold: `from="[<id>:]<point> [<n>%]"` and `to=` the same, a point being
//   a corner (`top-start`), a side (`top`) or `center`;
// - shelf: `line="<n>"` (from 1) or `under="<ids>"`;
// - relief: `for="<id>"`.
// The ids are the container's direct children's (`around` and a fold's
// target may also name an earlier well of the container). Lengths are
// the form's: `width`, `depth` and `outset` in px, em, rem, dpx (whole
// device pixels) or % (a depth in no %), a spacing name (`related`, its fixed
// length) or a bare 0 (read_geometry_length); `classes` gives the theme its
// classes. E824 refuses an absolute
// coordinate (x, y, left, top, right, bottom, bounds, height, points, or a
// fold end written as numbers), a placement the kind or the container does
// not admit, a reference to anything but a child, and an unknown
// attribute; a repeated name is E806.
//
// Operators (gui-study items 18 to 20): two reserved elements relate the
// objects inside them, and are no objects themselves: no `id`, no member
// in a generated class, no node at run time. Their objects are children
// of the operator's container, in document order; the container lowers
// the relation in its own layout (ContainerControl::pair_children,
// run_children):
// - `<pair>` holds exactly two objects, the lead (a caption, a glyph) and
//   the subject (the field), and nothing else (E825). It sits in a
//   grid-panel or a flex-panel, directly or in a run (E828).
// - `<run axis="row|column" distribute="left|center|right|justify|
//   equispaced">` holds two or more members, objects or pairs (E826), in a
//   flex-panel (E828); axis defaults to row and distribute to left.
// Neither takes another attribute; one whose value names an object of the
// document is E830, any other E825 or E826. `bounds` on a member is E827
// (in place of E822). A pair or a run inside a pair, or a run inside a run,
// is E829; a run of pairs is admitted. The reserved attribute
// `lead-scope="yes"` (or "no") on any container makes every pair below it
// share one lead column (FormObject::lead_scope, LeadColumn); another
// value, or the attribute on a component, is E807.
//
// The root declares the vocabulary, `xmlns="urn:gui-forms:form:1"`
// (form_namespace); a missing or other namespace, or any other `xmlns`
// attribute, is E821. Every object has an `id`; one without is E801.

#include "../form_xml/form_xml.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "../../theme_language/source_text/theme_source_text.hpp"

#include "gui_forms/binding/form_binding/form_binding.hpp"
#include "gui_forms/binding/property_table/property_table.hpp"
#include "gui_forms/binding/value/binding_value.hpp"
#include "gui_forms/component.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/grid_span/grid_span.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace gui_forms {
// A composite control's compiled definition (control_language).
struct CompositeDefinition;
// Named converters (gui_forms/binding/form_binding/form_binding.hpp).
class FormConverters;
// A command (gui_forms/commands/command/command.hpp, a control-level
// class): the core binds it by reference only, through the binder each
// type that takes one provides.
class Command;
} // namespace gui_forms

namespace gui_forms::form_language {

// Makes a fresh object of one type for the loader (load_form): a named
// function per type, made from the templates below.
using FormObjectCreator = Component::Ptr (*)(StableId stable_id);
// The same for a composite type whose child bindings name converters (a
// generated class among a composite's children): made with the load's
// FormConverters.
using FormConvertingCreator = Component::Ptr (*)(StableId stable_id, const FormConverters& converters);

// Defines a span on an object of a type that holds spans, for the loader:
// a named function per type, made from the template below.
using FormSpanDefiner = GridSpanOutcome (*)(Component& owner, const GridSpan& span);

// Defines a geometry object on an object of a type that holds geometry,
// for the loader.
using FormGeometryDefiner = GeometryOutcome (*)(Component& owner, const GeometryDeclaration& declaration);

// Binds a Command to an object of a type that takes one (a button's
// bind(Command&)), for the loader: a named function per type, made from
// the template below.
using FormCommandBinder = void (*)(Component& owner, Command& command);

// Binds a Command to a named command property of an object (a composite's
// `<property kind="command">`, CompositeControl::bind_command), for the
// loader.
using FormNamedCommandBinder = void (*)(Component& owner, std::string_view property, Command& command);

// Makes a composite control from a definition loaded at run time (cp34):
// one function for every such type, the definition its context, with the
// load's named converters, which the composite's child bindings take
// before its children are made.
using FormCompositeCreator = Component::Ptr (*)(const std::shared_ptr<const CompositeDefinition>& definition,
                                                StableId stable_id, const FormConverters& converters);

// The control a document's child objects go into, for a type whose
// children go into a slot (FormChildPlacement::slot); null when the object
// has none.
using FormSlotFinder = Control::Ptr (*)(Control& owner);

// Takes a document child into a collection the type keeps of its own (a
// TabControl's pages, which add_child alone does not make pages), for the
// loader: true when it took the child, false to leave it to add_child.
// Throws what the collection refuses.
using FormChildAdopter = bool (*)(Control& owner, const Control::Ptr& child);

// Checks a `style` or an `item_style` (`property`, registered name) written
// in a document on an object of a CSS layout panel's type, or on a child of
// one whose registered type is `child_type`, as the panel's run-time write
// would (E831): the layout style reader's diagnostics go to `diagnostics`;
// with none, the answer is the panel's refusal, empty when it admits the
// style. Makes no control; any thread.
using FormStyleCheck = std::string (*)(std::string_view property, std::string_view text,
                                       std::string_view child_type,
                                       theme_language::ThemeDiagnosticList& diagnostics);

// How the loader lowers the operators (gui-study items 18 to 20) onto an
// object of a type that lays them out (ContainerControl): a pair, a run,
// and a lead column shared through `column`, which the first container of
// a scope makes and the others take. Each throws what the container
// refuses.
using FormPairDefiner = void (*)(Control& owner, const Control::Ptr& lead, const Control::Ptr& subject);
using FormRunDefiner = void (*)(Control& owner, RunAxis axis, RunDistribution distribute,
                                const std::vector<RunMember>& members);
using FormLeadColumnSharer = void (*)(Control& owner, std::shared_ptr<void>& column);

// Where a document's child objects of an object go (cp34).
enum class FormChildPlacement : std::uint8_t {
    // Into the object itself (every control type but a composite's).
    self,
    // Into the control the type's find_slot gives: a composite control's
    // slot, in document order.
    slot,
    // Nowhere: a composite without a slot refuses children (E809).
    refused,
};

// The name of the slot a document binds a type's Command in (Bindings).
inline constexpr std::string_view form_command_slot_name = "command";

// One type a document may name, as the run-time registry describes it.
struct FormSchemaType final {
    // The registered name: `check_box`.
    std::string name{};
    // Whether objects of the type may hold objects: controls do, other
    // components do not.
    bool holds_children{};
    std::vector<PropertyDescriptor> properties{};
    // For each of `properties` by index, the prototype type's property
    // table entry that describes it, or null where the descriptor came from
    // the runtime registry or was added here (the window's properties, the
    // command slot). Static storage, like the tables. Shorter than
    // `properties` when entries were appended after description; a missing
    // index is null. The loader writes through an entry instead of looking
    // the property up by name per object (audit S7).
    std::vector<const PropertyEntry*> property_entries{};
    // The properties the type provides to its direct children, which each
    // child writes in its own block (attached properties: a table cell, a
    // flow break). No name here is also a property of every control.
    std::vector<PropertyDescriptor> child_properties{};
    // Whether objects of the type place their children by their bounds
    // (the Windows Forms model, with Dock and Anchor), and so admit the
    // reserved attribute `placement="absolute"` (Placement above). Set by
    // the catalog for the containers that do.
    bool places_by_bounds{};
    // How the model checks the type's `style` and its children's
    // `item_style` (E831); none for a type that is no CSS layout panel. Set
    // by the catalog.
    FormStyleCheck check_style{};
    // Whether an object of the type opens as an overlay (a popup, a menu,
    // a drop-down): a composite's `<open>` and `<close>` take such a child
    // alone. Set by the catalog (form_opens_as_overlay).
    bool opens_as_overlay{};
    // Whether objects of the type hold `span` blocks (HoldsGridSpans), and
    // how the loader defines one.
    bool holds_spans{};
    FormSpanDefiner define_span{};
    // Whether objects of the type hold geometry elements (HoldsGeometry),
    // the placements their layout gives, and how the loader defines one.
    bool holds_geometry{};
    GeometryPlacements geometry_placements{};
    FormGeometryDefiner define_geometry{};
    // How the loader binds a Command to an object of the type; none for a
    // type that takes no Command. A type that takes one also lists a
    // bindable `command` property of kind object (form_command_slot_name),
    // which a document may only bind.
    FormCommandBinder bind_command{};
    // The type's named command properties (a composite's declared
    // `kind="command"` properties, registered names), each listed as a
    // bindable property of kind object that a document may only bind, and
    // how the loader binds one; the generated code calls bind_command(name,
    // &source) on the object.
    std::vector<std::string> command_properties{};
    FormNamedCommandBinder bind_named_command{};
    // The interactions' registered names: `checked_changed`.
    std::vector<std::string> interactions{};
    // How the loader makes one; none for a type a document may describe
    // but the loader cannot make.
    FormObjectCreator create{};
    // Takes the place of create when set: a composite type made with the
    // load's converters (composite_converters lists the names it needs).
    FormConvertingCreator create_converted{};
    // A composite type loaded at run time (cp34) is made from its
    // definition instead: by create_composite, when both are set.
    std::shared_ptr<const CompositeDefinition> composite{};
    FormCompositeCreator create_composite{};
    // The converter names a composite type's child bindings write
    // (`converter="<name>"`), each once: a load needs each in its
    // FormConverters (E819 otherwise), generated code the owner's member;
    // for create_composite and create_converted alike.
    std::vector<std::string> composite_converters{};
    // Where a document's children of an object of the type go, and, for
    // a slot, how the loader and the generated code find it (the
    // generator writes `slot()`).
    FormChildPlacement child_placement{FormChildPlacement::self};
    FormSlotFinder find_slot{};
    // How the loader adds a child the type keeps in a collection of its
    // own; none adds every child with add_child.
    FormChildAdopter adopt_child{};
    // How the loader lowers the operators onto an object of the type; none
    // for a type that holds no operators (form_holds_operators).
    FormPairDefiner pair_children{};
    FormRunDefiner run_children{};
    FormLeadColumnSharer share_lead_column{};
    // The same for the generator: a child of the C++ class `adopted_type`
    // is added with `adopt_method` (`gui_forms::TabPage`, `add_page`);
    // empty for none.
    std::string adopted_type{};
    std::string adopt_method{};
    // For the generator (FD5): the C++ class, qualified from the global
    // namespace without a leading `::` (`gui_forms::CheckBox`, or an
    // application's `my_app::NoteCard`), and the header that declares it
    // (`gui_forms/controls/check_box.hpp`); empty for
    // a type the generator cannot spell.
    std::string cpp_type{};
    std::string header{};
    // Whether the C++ class is final, so the generator cannot derive from
    // it: a derived class of a control root of this type is composed (it
    // holds the root as a member) instead. The layout panels are final
    // because their measure, arrange and the solver state those keep for
    // inspection are one contract a subclass override would break.
    bool final_type{};
    // An application type's registered style properties (the theme
    // extension), as a control declarations file gave them to the form
    // compiler (--controls); borrowed from those declarations, which
    // outlive the schema. A composite's are its definition's anatomy's.
    std::span<const StylePropertyDeclaration> style_properties{};
};

// The types a document may name. Built by the caller, borrowed by
// build_form_model for its call.
struct FormSchema final {
    std::vector<FormSchemaType> types{};
};

// A type as `prototype`, a fresh instance of it, describes itself: its
// properties and interactions, and whether it is a control.
[[nodiscard]] FormSchemaType describe_form_type(std::string name, const Component& prototype);

// The creators of a control type, made with the document's stable ID, and
// of a component type, made from nothing (a component carries no stable
// ID; the document names it in the model only).
template <typename ControlType>
[[nodiscard]] Component::Ptr create_form_control(StableId stable_id) {
    const std::shared_ptr<ControlType> control = make_control<ControlType>(std::move(stable_id));
    return control;
}

template <typename ComponentType>
[[nodiscard]] Component::Ptr create_form_component(StableId) {
    const std::shared_ptr<ComponentType> component = gui_forms::detail::make_library_shared<ComponentType>();
    return component;
}

// The span definer of a type that holds spans.
template <typename ControlType>
[[nodiscard]] GridSpanOutcome define_form_span(Component& owner, const GridSpan& span) {
    ControlType& control = static_cast<ControlType&>(owner);
    const GridSpanOutcome outcome = control.define_span(span);
    return outcome;
}

// The geometry definer of a type that holds geometry.
template <typename ControlType>
[[nodiscard]] GeometryOutcome define_form_geometry(Component& owner, const GeometryDeclaration& declaration) {
    ControlType& control = static_cast<ControlType&>(owner);
    const GeometryOutcome outcome = control.define_geometry(declaration);
    return outcome;
}

// The Command binder of a type whose objects take a Command.
template <typename ControlType>
void bind_form_command(Component& owner, Command& command) {
    ControlType& control = static_cast<ControlType&>(owner);
    control.bind(command);
}

// Whether objects of a type take a Command: they have bind(Command&).
template <typename ControlType>
inline constexpr bool form_takes_command = requires(ControlType& control, Command& command) {
    control.bind(command);
};

// The slot finder of a type with a slot (a composite control's class).
template <typename ControlType>
[[nodiscard]] Control::Ptr find_form_slot(Control& owner) {
    ControlType& control = static_cast<ControlType&>(owner);
    Control::Ptr found = control.slot();
    return found;
}

// Whether objects of a type have a slot a document's children go into:
// they have `Control::Ptr slot() const` (a composite control's class,
// generated or not). Whether one object has one is its own answer.
template <typename ControlType>
inline constexpr bool form_has_slot = requires(const ControlType& control) {
    requires std::convertible_to<decltype(control.slot()), Control::Ptr>;
};

// Whether objects of a type hold the operators: they have pair_children,
// run_children and share_lead_column (ContainerControl).
template <typename ControlType>
inline constexpr bool form_holds_operators = requires(ControlType& control, const Control::Ptr& member) {
    control.pair_children(member, member);
    control.run_children(RunAxis::row, RunDistribution::left, std::vector<RunMember>{});
    control.lead_column();
};

// The operator definers of a type that holds operators.
template <typename ControlType>
void pair_form_children(Control& owner, const Control::Ptr& lead, const Control::Ptr& subject) {
    ControlType& control = static_cast<ControlType&>(owner);
    control.pair_children(lead, subject);
}

template <typename ControlType>
void run_form_children(Control& owner, RunAxis axis, RunDistribution distribute,
                       const std::vector<RunMember>& members) {
    ControlType& control = static_cast<ControlType&>(owner);
    control.run_children(axis, distribute, members);
}

// The column is the type's own (LeadColumn), held as void so that the
// loader, which knows no control type, can pass it from one container of
// a scope to the next.
template <typename ControlType>
void share_form_lead_column(Control& owner, std::shared_ptr<void>& column) {
    ControlType& control = static_cast<ControlType&>(owner);
    using Column = typename decltype(control.lead_column())::element_type;
    if (!column) {
        column = gui_forms::detail::make_library_shared<Column>();
    }
    control.share_lead_column(std::static_pointer_cast<Column>(column));
}

// Lists the `command` slot of a type that takes a Command, unless the type
// already describes a property of that name.
void add_form_command_slot(FormSchemaType& type);

// Lists the named command property `name` (a registered name) of a type,
// bound only, as the `command` slot is.
void add_form_command_property(FormSchemaType& type, std::string name);

// Whether a document binds `property` of `type` to a Command: the type's
// `command` slot, or one of its named command properties.
[[nodiscard]] bool form_command_bound(const FormSchemaType& type, std::string_view property) noexcept;
// Whether `property` is one of the type's named command properties.
[[nodiscard]] bool form_named_command(const FormSchemaType& type, std::string_view property) noexcept;

// A control or component type described from a fresh prototype, with its
// creator (and its span definer, for a type that holds spans, and its
// Command binder, for a type that takes a Command).
template <typename ControlType>
[[nodiscard]] FormSchemaType form_control_type(std::string name) {
    const std::shared_ptr<ControlType> prototype = make_control<ControlType>(StableId("prototype"));
    FormSchemaType type = describe_form_type(std::move(name), *prototype);
    type.create = &create_form_control<ControlType>;
    type.final_type = std::is_final_v<ControlType>;
    if constexpr (HoldsGridSpans<ControlType>::value) {
        type.holds_spans = true;
        type.define_span = &define_form_span<ControlType>;
    }
    if constexpr (HoldsGeometry<ControlType>::value) {
        type.holds_geometry = true;
        type.geometry_placements = HoldsGeometry<ControlType>::placements;
        type.define_geometry = &define_form_geometry<ControlType>;
    }
    if constexpr (form_takes_command<ControlType>) {
        type.bind_command = &bind_form_command<ControlType>;
        add_form_command_slot(type);
    }
    if constexpr (form_holds_operators<ControlType>) {
        type.pair_children = &pair_form_children<ControlType>;
        type.run_children = &run_form_children<ControlType>;
        type.share_lead_column = &share_form_lead_column<ControlType>;
    }
    // A composite's children go into its slot, or are refused without
    // one; every object of the class has the same definition.
    if constexpr (form_has_slot<ControlType>) {
        const bool slotted = (*prototype).slot() != nullptr;
        type.child_placement = slotted ? FormChildPlacement::slot : FormChildPlacement::refused;
        type.find_slot = &find_form_slot<ControlType>;
    }
    return type;
}

template <typename ComponentType>
[[nodiscard]] FormSchemaType form_component_type(std::string name) {
    const std::shared_ptr<ComponentType> prototype = gui_forms::detail::make_library_shared<ComponentType>();
    FormSchemaType type = describe_form_type(std::move(name), *prototype);
    type.create = &create_form_component<ComponentType>;
    return type;
}

// The reserved root type (owner decision of 2026-11-03, FD option 2): a
// form is the window a document describes. It is only ever the root, holds
// exactly one control (the window's root control) besides any components,
// and has the window's properties: `text` (the title), `client_size`,
// `accept_button` and `cancel_button` (each the stable ID of an object of
// the document). It has no interactions until the window's are
// described; the loader makes no object of it (LoadedForm::window).
inline constexpr std::string_view form_root_type_name = "form";

// The reserved type of a span block, admitted only directly inside an
// object whose type holds spans.
inline constexpr std::string_view form_span_type_name = "span";

// Whether an element's name is a geometry kind's: reserved, admitted only
// directly inside an object whose type holds geometry.
[[nodiscard]] bool form_geometry_element(std::string_view name) noexcept;

// The reserved element of a binding, admitted directly inside any object
// (Bindings above), and its attributes.
inline constexpr std::string_view form_bind_type_name = "bind";
inline constexpr std::string_view form_bind_property_attribute = "property";
inline constexpr std::string_view form_bind_source_attribute = "to";
inline constexpr std::string_view form_bind_field_attribute = "field";
inline constexpr std::string_view form_bind_mode_attribute = "mode";
inline constexpr std::string_view form_bind_update_attribute = "update";
inline constexpr std::string_view form_bind_converter_attribute = "converter";

// The reserved elements of the operators and the lead scope's attribute
// (Operators above).
inline constexpr std::string_view form_pair_type_name = "pair";
inline constexpr std::string_view form_run_type_name = "run";
inline constexpr std::string_view form_lead_scope_attribute = "lead-scope";

// Whether an element's name is an operator's: `pair` or `run`.
[[nodiscard]] bool form_operator_element(std::string_view name) noexcept;

// The reserved placement attribute and its one value (Placement above).
inline constexpr std::string_view form_placement_attribute = "placement";
inline constexpr std::string_view form_placement_absolute = "absolute";

// The word a form root's `client-size` may hold instead of two numbers
// (form_model.hpp, The window's size), and how the model holds it.
inline constexpr std::string_view form_client_size_content = "content";

// Whether objects of `type` place their children by flow: the type provides
// its children `item_style` (a CSS layout panel).
[[nodiscard]] bool form_type_flows_children(const FormSchemaType& type) noexcept;

// Whether `value`, a form root's client_size as the model holds it, is
// `content` rather than a Size.
[[nodiscard]] bool form_client_size_is_content(const BindingValue& value) noexcept;

// The reserved form type's schema, for the caller to list with the
// registry's types.
[[nodiscard]] FormSchemaType form_root_type();

// An object's position in FormModel::objects.
struct ObjectIndex final {
    std::uint32_t value{};

    friend constexpr bool operator==(ObjectIndex left, ObjectIndex right) noexcept {
        return left.value == right.value;
    }
};

struct FormObject final {
    // Its type's position in FormSchema::types.
    std::size_t schema_type{};
    std::string stable_id{};
    // None for the root, object 0.
    std::optional<ObjectIndex> parent{};
    // In document order, which is child order (owner decision FD-2).
    std::vector<ObjectIndex> children{};
    // Its element's node in FormSyntax::document() (document order of the
    // start tags; FormSyntax), and where its start tag begins.
    std::uint32_t element{};
    theme_language::SourcePosition position{};
    // Whether the object writes `placement="absolute"` (Placement above):
    // only an object whose type places its children by their bounds.
    bool placement_marked{};
    // Whether it writes `lead-scope="yes"` (Operators above).
    bool lead_scope{};
    // Whether it is a member of a pair or a run.
    bool operator_member{};
};

// Which type declares a written property.
enum class FormPropertyProvider : std::uint8_t {
    // The object's own type: FormSchemaType::properties.
    object_type,
    // The type of the object's parent, which provides it to its children:
    // FormSchemaType::child_properties.
    parent_type,
};

// A bound property's binding (Bindings above): its `bind` element.
struct FormBinding final {
    // The source's name (`to`): an owner member, or a FormSources name.
    std::string source{};
    // The BindingSource field; empty for a scalar Value or a Command.
    std::string field{};
    // The property's default, narrowed by `mode="one-way"`.
    PropertyBindingDirection direction{PropertyBindingDirection::one_way};
    // When a two-way field binding writes back; on_validate unless written.
    FormUpdateTrigger trigger{FormUpdateTrigger::on_validate};
    // The named converter (`converter`), or empty for none.
    std::string converter{};
    // Its `bind` element's node in FormSyntax::document().
    std::uint32_t element{};
};

struct FormProperty final {
    ObjectIndex object{};
    FormPropertyProvider provider{FormPropertyProvider::object_type};
    // The property's position in its provider's list (see provider).
    std::size_t schema_property{};
    // Where it is written (FormSyntax::document()). A set property: its
    // attribute's position among its object's element's attributes, and
    // where the attribute's name begins. A bound property: the position of
    // the `property` attribute among its `bind` element's attributes
    // (FormBinding::element), and where that element's start tag begins.
    std::uint32_t attribute{};
    theme_language::SourcePosition position{};
    // Of the property's kind, normalized by its descriptor; empty when the
    // property is bound.
    BindingValue value{};
    // The binding, for a bound property.
    std::optional<FormBinding> binding{};
};

// A declared handler a mockup load admits (FormModelOptions::
// admit_handlers): `on-click="save_claim"` on the object `object`. It names
// no code; the mockup records the interaction under `handler` when it is
// raised. Never refused: an interaction the type does not raise is kept
// with `raised` false.
struct FormHandler final {
    ObjectIndex object{};
    // The interaction as registered (`click`, `checked_changed`): the
    // attribute's name after `on-`, kebab case turned into snake case, or
    // as written when it is no kebab-case name.
    std::string interaction{};
    // The attribute's value, or the attribute's name when the value is
    // empty.
    std::string handler{};
    // Whether the object's type declares the interaction
    // (FormSchemaType::interactions).
    bool raised{};
    // Where the attribute's name begins.
    theme_language::SourcePosition position{};
};

// One span block: its container, its value and its node.
struct FormSpan final {
    ObjectIndex owner{};
    GridSpan span{};
    // Its `span` element's node in FormSyntax::document(), and where its
    // start tag begins.
    std::uint32_t element{};
    theme_language::SourcePosition position{};
};

// One geometry element: its container, its declaration and its node.
struct FormGeometry final {
    ObjectIndex owner{};
    GeometryDeclaration declaration{};
    std::uint32_t element{};
    theme_language::SourcePosition position{};
};

// One pair (Operators above): its container, its two objects and its
// element.
struct FormPair final {
    ObjectIndex container{};
    ObjectIndex lead{};
    ObjectIndex subject{};
    std::uint32_t element{};
    theme_language::SourcePosition position{};
};

// One member of a run: an object (first and last the same) or a pair (its
// lead first, its subject last).
struct FormRunMember final {
    ObjectIndex first{};
    ObjectIndex last{};
};

// One run (Operators above): its container, its axis and distribution,
// its members in document order, and its element.
struct FormRun final {
    ObjectIndex container{};
    RunAxis axis{RunAxis::row};
    RunDistribution distribute{RunDistribution::left};
    std::vector<FormRunMember> members{};
    std::uint32_t element{};
    theme_language::SourcePosition position{};
};

// One physical length a document writes (gui-study item 25): a `dpx`
// length, which stays whole device pixels at every scale, is an audited
// exception to lengths following the scale, so the compiler lists each.
// `property` is the property's registered name (`style`, `item_style`),
// or a geometry element's kind and member (`seam width`); `written` the
// length as written (`1dpx`); `position` where the attribute or element
// begins.
struct FormPhysicalLength final {
    ObjectIndex object{};
    std::string property{};
    std::string written{};
    theme_language::SourcePosition position{};
};

// Caller-owned: replaced whole by a build that succeeds, left as it was by
// one that refuses. Objects are in document order, each before its
// children; spans and properties are in document order, an object's
// properties together: its attributes, then its `bind` elements, then the
// properties its parent provides (ProvidedPropertyOrder).
struct FormModel final {
    std::vector<FormObject> objects{};
    std::vector<FormSpan> spans{};
    // In document order.
    std::vector<FormGeometry> geometry{};
    std::vector<FormProperty> properties{};
    // In document order; empty unless the build admitted handlers.
    std::vector<FormHandler> handlers{};
    // Every physical length written, in document order (FormPhysicalLength).
    std::vector<FormPhysicalLength> physical_lengths{};
    // The operators, in document order of their elements.
    std::vector<FormPair> pairs{};
    std::vector<FormRun> runs{};
};

// Appends to `found` each `<number>dpx` length `text` writes, as written,
// in order: a number (with its sign) directly followed by `dpx` (any ASCII
// case) and no further name character. Borrowed from `text`.
void find_physical_lengths(std::string_view text, std::vector<std::string_view>& found);

// How a model is built. The form compiler, the generator, the editor and
// the run-time loader take the defaults.
struct FormModelOptions final {
    // Whether an `on-<interaction>` attribute is a declared handler
    // (FormModel::handlers) instead of a refusal (E816): a mockup's
    // documents only.
    bool admit_handlers{};
};

enum class FormModelOutcome : std::uint8_t {
    model_built,
    // At least one E8xx (or E999) error: every defect found is reported,
    // in document order, and `model` is unchanged.
    refused,
};

// What a string token spells (see Strings above): its quotes removed and
// its escapes read. When an escape is refused, `text` is empty and
// `escape` holds the refused escape as written.
struct FormStringReading final {
    std::string text{};
    std::string escape{};
    bool valid{};
};

// Reads the string token `token`, quotes included. A token without its two
// quotes reads as refused, with an empty `escape`.
[[nodiscard]] FormStringReading read_form_string(std::string_view token);

// `text` as a document writes it: double-quoted, with the quote, the
// backslash, line feed, carriage return and tab escaped, every other
// control byte but NUL as `\u{H}`, and all other UTF-8 as itself; a NUL,
// which no string can hold, is left out. Reading the result with
// read_form_string gives back `text` without its NULs.
[[nodiscard]] std::string quote_form_string(std::string_view text);

// The descriptor of a property `model` records, from its provider's list
// in `schema`, the schema the model was built against. The reference is
// valid while `schema` is unchanged.
[[nodiscard]] const PropertyDescriptor& form_property_descriptor(const FormSchema& schema, const FormModel& model,
                                                                 const FormProperty& property);

// Builds the model of the document `syntax` holds, which read_form_syntax
// read from `source`; both and `schema` are borrowed for the call.
// Diagnostics are appended to `diagnostics`, with the object's stable ID as
// their rule and the property as their property.
[[nodiscard]] FormModelOutcome build_form_model(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                                                const FormSchema& schema, FormModel& model,
                                                theme_language::ThemeDiagnosticList& diagnostics);
// The same, under `options`.
[[nodiscard]] FormModelOutcome build_form_model(const theme_language::ThemeSource& source, const FormSyntax& syntax,
                                                const FormSchema& schema, const FormModelOptions& options,
                                                FormModel& model, theme_language::ThemeDiagnosticList& diagnostics);

// read_form_syntax, then build_form_model: the model of the document
// `source` holds, read into `syntax` (caller-owned, reused). refused when
// either refuses.
[[nodiscard]] FormModelOutcome read_form_model(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                               const FormSchema& schema, FormModel& model,
                                               theme_language::ThemeDiagnosticList& diagnostics);
// The same, under `options`.
[[nodiscard]] FormModelOutcome read_form_model(const theme_language::ThemeSource& source, FormSyntax& syntax,
                                               const FormSchema& schema, const FormModelOptions& options,
                                               FormModel& model, theme_language::ThemeDiagnosticList& diagnostics);

} // namespace gui_forms::form_language

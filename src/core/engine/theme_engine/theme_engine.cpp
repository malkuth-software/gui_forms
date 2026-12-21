#include "../../collections/array.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "../primitive_registry/primitive_registry_choice.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/surface_material/painting/surface_material_painting.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/window/window.hpp"
#include "../part_painting/built_in_recipe.hpp"
#include "../theme_recipes/theme_recipes.hpp"
#include "../../theme/dark_variant/dark_variant.hpp"
#include "../../theme/theme/forced_high_contrast.hpp"
#include "../../surface_root/access/surface_engine_access.hpp"
#include "../primitives/material/material_primitive.hpp"
#include "theme_engine_helpers.hpp"
#include "../../resources/bundled_images/bundled_images.hpp"
#include "../../failure/fail_fast.hpp"

#include <exception>
#include <stdexcept>
#include <stxlib/math.hpp>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

// The values a part is drawn with (expressions, transitions, inputs) must
// have the same bits on every host: no fused multiply-add here either.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms {

// The em of `role` in `control`'s theme and text scale (theme_engine.hpp):
// the theme's typography token for the role, scaled.
double text_role_em(const Control& control, TextRole role) noexcept {
    const ThemeTypographyTokens& tokens = control.effective_theme().structure().typography;
    double size = tokens.control.size;
    // The role's text class (gui-study item 29): its user factor scales it.
    TextClass text_class = TextClass::body;
    switch (role) {
    case TextRole::ui: size = tokens.control.size; break;
    case TextRole::field: size = tokens.field.size; break;
    case TextRole::caption:
        size = tokens.caption.size;
        text_class = TextClass::caption;
        break;
    case TextRole::heading:
        size = tokens.heading.size;
        text_class = TextClass::title;
        break;
    case TextRole::title:
        size = tokens.title.size;
        text_class = TextClass::title;
        break;
    case TextRole::monospace:
        size = tokens.monospace.size;
        text_class = TextClass::monospace;
        break;
    case TextRole::count:
    default: break; // Not a role: the ui role's size.
    }
    const double em = size * control.effective_text_scale(text_class);
    return em;
}

double device_pixel_size(const Control& control) noexcept {
    const BorrowedPointer<SurfaceRoot> surface = control.attached_surface_root();
    if (surface == nullptr) {
        return 1.0;
    }
    const double scale = (*surface).scale();
    const double size = std::isfinite(scale) && scale > 0.0 ? 1.0 / scale : 1.0;
    return size;
}

namespace detail {

// Whether `theme` derives its dark variant (T4 phase 5): its rules are then
// written in light terms and darkened by rule in a dark window.
bool derives_dark(const Theme& theme) noexcept {
    const bool result = theme.definition().dark_variant == ThemeDarkVariant::derived;
    return result;
}

bool animated(const PrimitiveDescriptor& descriptor) noexcept {
    for (const PrimitiveParameterDeclaration& parameter : descriptor.parameters) {
        if (parameter.animated) {
            return true;
        }
    }
    return false;
}

} // namespace detail

namespace {

// One side of a raster: the logical length times the scale, rounded up;
// zero when it does not fit maximum_part_raster_side.
std::uint32_t device_side(double logical, double scale) noexcept {
    const double device = std::ceil(logical * scale);
    if (!(device > 0.0) || device > static_cast<double>(maximum_part_raster_side)) {
        return 0U;
    }
    const std::uint32_t side = static_cast<std::uint32_t>(device);
    return side;
}

} // namespace

namespace detail {

// The device extent of a raster covering a part of `logical` size grown by
// `outsets` (a primitive's), at `scale`: zero sides when it does not fit.
DeviceExtent raster_extent(Size logical, Insets outsets, double scale) noexcept {
    const double width = logical.width + outsets.left + outsets.right;
    const double height = logical.height + outsets.top + outsets.bottom;
    const DeviceExtent extent{device_side(width, scale), device_side(height, scale)};
    return extent;
}

} // namespace detail

namespace {

// A part's extent where it was recorded: its bounds moved by the painter's
// origin and grown by its primitive's outsets.
Rect part_extent(Rect bounds, Point origin, Insets outsets) noexcept {
    const double width = bounds.width + outsets.left + outsets.right;
    const double height = bounds.height + outsets.top + outsets.bottom;
    const Rect extent{bounds.x + origin.x - outsets.left, bounds.y + origin.y - outsets.top, width, height};
    return extent;
}

// An input that is not published reads as NaN, so an expression reading it
// gives its fallback (E6).
constexpr double not_published = std::numeric_limits<double>::quiet_NaN();

// Where a part's inputs come from (E6).
struct PartInputSources final {
    const SurfaceRoot* window{};
    // The part's record, or null for a part painted without a key, which
    // reads only the two scales: it is drawn statically.
    const EnginePartRecord* record{};
    // The pointer in window coordinates, or none outside the window.
    stxlib::Optional<Point> pointer{};
    // The part's top-left corner in window coordinates.
    Point part_origin{};
    AnatomyStateSet states{};
    // time_in_state as an ambient effect gives it (E7), in place of the
    // time since the record's state entry.
    std::optional<double> time_in_state{};
};

// The inputs an expression is evaluated with, by position: a slot is below
// maximum_expression_inputs by type.
using InputSlot = stx::Index<maximum_expression_inputs>;
using ExpressionInputs = stx::Array<double, maximum_expression_inputs>;

InputSlot input_slot(const ExpressionInputIndex position) noexcept {
    return InputSlot::wrapped(position.value());
}
InputSlot input_slot(EngineInput input) noexcept {
    return input_slot(engine_input_position(input));
}

// Fills `inputs`, by expression input position, with every input published
// for the part, and NaN elsewhere. The published values are looked up only
// where `read` names them.
void gather_inputs(const CompiledThemeRules& rules, std::uint64_t read, const PartInputSources& sources,
                   ExpressionInputs& inputs) {
    inputs.fill(not_published);
    const SurfaceRoot& window = *sources.window;
    inputs[input_slot(EngineInput::display_scale)] = window.scale();
    inputs[input_slot(EngineInput::text_scale)] = window.presentation_settings().text_scale;
    if (sources.record == nullptr) {
        return;
    }
    const EnginePartRecord& record = *sources.record;
    const FrameTime now = window.motion_clock().now();
    const double in_state = std::chrono::duration<double>(now - record.state_entered).count();
    inputs[input_slot(EngineInput::time_in_state)] = sources.time_in_state.value_or(in_state);
    // The pointer only while the part is hot (GIVEN B1-1), in part-local
    // logical units (B2-1).
    if (sources.states.contains(AnatomyState::hot) && sources.pointer.present()) {
        const Point pointer = *sources.pointer.value();
        inputs[input_slot(EngineInput::pointer_x)] = pointer.x - sources.part_origin.x;
        inputs[input_slot(EngineInput::pointer_y)] = pointer.y - sources.part_origin.y;
    }
    const std::span<const std::string> names = rules.published_values();
    for (std::size_t value = 0; value < names.size(); ++value) {
        const ExpressionInputIndex position = published_value_position(value);
        if ((read & expression_input_bit(position)) == 0U) {
            continue;
        }
        const stxlib::Optional<double> published = window.published_value(names[value]);
        if (published.present()) {
            inputs[input_slot(position)] = *published.value();
        }
    }
}

// Gives each parameter whose winning declaration is an expression the
// expression's value, clamped to the parameter's range. Every expression
// reads the cascade's values of the parameters, before any expression.
void evaluate_expressions(const CompiledThemeRules::Resolution& resolution, std::span<const double> inputs,
                          AnatomyStateSet states, PrimitiveParameterBlock& parameters) noexcept {
    bool any = false;
    std::array<double, maximum_primitive_parameters> numbers{};
    for (const PrimitiveParameterIndex position : PrimitiveParameterIndices(parameters.count)) {
        const std::size_t index = position.value();
        numbers[index] = parameters.values[index].number;
        if (resolution.expressions[position] != nullptr) {
            any = true;
        }
    }
    if (!any) {
        return;
    }
    const PrimitiveDescriptor& descriptor = (*resolution.primitive).descriptor();
    ExpressionEnvironment environment{};
    environment.inputs = inputs;
    environment.states = states;
    environment.parameters = std::span<const double>(numbers.data(), parameters.count);
    for (const PrimitiveParameterIndex position : PrimitiveParameterIndices(parameters.count)) {
        const std::size_t index = position.value();
        const EngineExpression* const expression = resolution.expressions[position];
        if (expression == nullptr) {
            continue;
        }
        const ExpressionResult result = (*expression).evaluate(environment);
        const PrimitiveParameterDeclaration& declared = descriptor.parameters[index];
        const double raised = std::max(result.value, declared.minimum);
        parameters.values[index].number = std::min(raised, declared.maximum);
    }
}

// -- transitions (E7) ------------------------------------------------------------

// Where a part's transitions run: its window, its record and the record's
// handle (none for a part painted without a key, which is drawn
// statically), the part's control as the owner of its motion values, and
// its published states.
struct PartTransitionSources final {
    SurfaceRoot* window{};
    EnginePartRecord* record{};
    PartRecordHandle handle{};
    std::shared_ptr<Control> owner{};
    AnatomyStateSet states{};
    // The serial of the compiled rules the transitions belong to.
    std::uint64_t rules_serial{};
    // The part's em, where a transition's value is in em (T3 P8c); else 0.
    double em{};
};

// Whether a resolved transition's value is in em (P8c).
bool transitions_read_em(const CompiledThemeRules::Resolution& resolution) noexcept {
    for (std::size_t index = 0; index < resolution.transition_count; ++index) {
        if ((*resolution.transitions[index]).reads_em) {
            return true;
        }
    }
    return false;
}

using CompiledTransition = CompiledThemeRules::CompiledTransition;

// The machine state the part's states select: the first whose `when`
// states they all include, or none.
stxlib::Optional<std::size_t> machine_state(const CompiledTransition& transition, AnatomyStateSet states) noexcept {
    for (std::size_t index = 0; index < transition.states.size(); ++index) {
        const std::uint64_t needed = transition.states[index].when.standard_bits();
        if ((states.standard_bits() & needed) == needed) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

// A property's range: [0, 1] for opacity and face, the presentational
// scale's for scale, ±maximum_presentational_translate for a translation,
// the parameter's declared range otherwise.
struct PropertyRange final {
    double minimum{};
    double maximum{1.0};
};

// Whether `property` is one of the presentational translations (E9.6).
bool translates(PresentationProperty property) noexcept {
    const bool translation =
        property == PresentationProperty::translate_x || property == PresentationProperty::translate_y;
    return translation;
}

PropertyRange property_range(const CompiledTransition& transition, const PrimitiveDescriptor* descriptor) noexcept {
    PropertyRange range{};
    if (transition.property == PresentationProperty::scale) {
        range.minimum = minimum_presentational_scale;
        range.maximum = maximum_presentational_scale;
        return range;
    }
    if (translates(transition.property)) {
        range.minimum = -maximum_presentational_translate;
        range.maximum = maximum_presentational_translate;
        return range;
    }
    if (transition.property == PresentationProperty::opacity || transition.property == PresentationProperty::face ||
        descriptor == nullptr) {
        return range;
    }
    const PrimitiveParameterDeclaration& declared = (*descriptor).parameters[transition.parameter.value()];
    range.minimum = declared.minimum;
    range.maximum = declared.maximum;
    return range;
}

// The value a property rests at when the part's states match no machine
// state: its cascade value, 0 for a translation, or 1 for opacity and
// scale.
double rest_value(const CompiledTransition& transition, const PrimitiveParameterBlock& parameters) noexcept {
    if (translates(transition.property)) {
        return 0.0;
    }
    if (transition.property != PresentationProperty::parameter) {
        return 1.0;
    }
    const double value = parameters[transition.parameter].number;
    return value;
}

// The engine properties a part is shown with this paint, and what its
// transitions did: whether its scale is still moving, and by parameter
// position the bits of the parameters it transitions and of those still
// moving. `translation` is the move its machines want, in logical units,
// before the grant clamps it.
struct PresentedProperties final {
    double opacity{1.0};
    double scale{1.0};
    bool scale_moving{false};
    Point translation{};
    // The part's face cross-fade (E7r form a), when it has one and a
    // record: its value, 1 when settled. The paint starts it.
    MotionValue* face{};
    std::uint32_t transitioned_parameters{};
    std::uint32_t moving_parameters{};
};

std::uint32_t parameter_bit(std::size_t parameter) noexcept {
    const std::uint32_t bit = std::uint32_t{1} << parameter;
    return bit;
}

// Shows a transition's value: the part's opacity, scale or translation,
// or its parameter, clamped to the property's range.
void show_value(const CompiledTransition& transition, double value, PropertyRange range,
                PrimitiveParameterBlock& parameters, PresentedProperties& presented) noexcept {
    const double raised = std::max(value, range.minimum);
    const double shown = std::min(raised, range.maximum);
    if (transition.property == PresentationProperty::opacity) {
        presented.opacity = shown;
        return;
    }
    if (transition.property == PresentationProperty::scale) {
        presented.scale = shown;
        return;
    }
    if (transition.property == PresentationProperty::translate_x) {
        presented.translation.x = shown;
        return;
    }
    if (transition.property == PresentationProperty::translate_y) {
        presented.translation.y = shown;
        return;
    }
    parameters[transition.parameter].number = shown;
}

// The logical extent the settled condition measures a property's value
// against (MotionValue::set_extent): one unit of the value spans 255
// device pixels over the property's range, so that a value settles within
// half an 8-bit step of its range. A translation is a distance in logical
// units, so one unit spans one logical unit: it settles within half a
// device pixel.
double settle_extent(const CompiledTransition& transition, PropertyRange range, double scale) noexcept {
    if (translates(transition.property)) {
        return 1.0;
    }
    const double span = range.maximum - range.minimum;
    const double extent = 255.0 / (span * scale);
    return extent;
}

// Runs the part's presentational state machines for one paint and shows
// their values: a parameter's in `parameters`, opacity and scale returned. A
// part with a record moves each property on its motion value, retargeting
// from the value shown; one without stands each property at its target.
// Parameter transitions run only while a primitive draws the part
// (`descriptor` set). A record's values for properties no longer
// transitioned are released.
PresentedProperties run_transitions(const CompiledThemeRules::Resolution& resolution,
                                    const PartTransitionSources& sources, const PrimitiveDescriptor* descriptor,
                                    PrimitiveParameterBlock& parameters) {
    PresentedProperties presented{};
    EnginePartRecord* const record = sources.owner ? sources.record : nullptr;
    PartMotion* motion = nullptr;
    if (record != nullptr && resolution.transition_count > 0U) {
        if (!(*record).motion) {
            (*record).motion = std::make_unique<PartMotion>(*sources.window, sources.handle);
        }
        motion = (*record).motion.get();
    }
    std::array<bool, maximum_part_transitions> used{};
    for (std::size_t index = 0; index < resolution.transition_count; ++index) {
        const CompiledTransition& transition = *resolution.transitions[index];
        if (transition.property == PresentationProperty::parameter && descriptor == nullptr) {
            continue;
        }
        // Without a record a face has nothing to fade from.
        if (transition.property == PresentationProperty::face && motion == nullptr) {
            continue;
        }
        const PropertyRange range = property_range(transition, descriptor);
        const stxlib::Optional<std::size_t> state = machine_state(transition, sources.states);
        // A value in em is taken at the part's em (P8c).
        double target = rest_value(transition, parameters);
        const std::size_t* const state_index = state.value();
        if (state_index != nullptr) {
            const CompiledThemeRules::CompiledPresentationState& held = transition.states[*state_index];
            target = held.target + sources.em * held.target_em;
        }
        if (motion == nullptr) {
            show_value(transition, target, range, parameters, presented);
            continue;
        }
        // The channel already running this property, else the first free one.
        std::size_t chosen = maximum_part_transitions;
        for (std::size_t channel = 0; channel < maximum_part_transitions; ++channel) {
            const PartTransitionChannel& running = (*motion).channels[channel];
            if (!running.value || used[channel]) {
                continue;
            }
            if (running.property == transition.property && running.parameter == transition.parameter) {
                chosen = channel;
            }
        }
        for (std::size_t channel = 0; chosen == maximum_part_transitions && channel < maximum_part_transitions;
             ++channel) {
            if (!(*motion).channels[channel].value && !used[channel]) {
                chosen = channel;
            }
        }
        if (chosen == maximum_part_transitions) {
            continue;
        }
        used[chosen] = true;
        PartTransitionChannel& channel = (*motion).channels[chosen];
        if (transition.property == PresentationProperty::face) {
            // Settled at 1 until the paint finds a new face.
            if (!channel.value) {
                channel.property = transition.property;
                channel.parameter = PrimitiveParameterIndex{};
                channel.state.reset();
                channel.value.emplace(*sources.owner, transition.curve, 1.0);
                MotionValue& made = *channel.value;
                static_cast<void>(made.set_extent(settle_extent(transition, range, (*sources.window).scale())));
                made.set_listener(MotionListener::bind<PartMotion, &PartMotion::on_step>(*motion));
            } else {
                (*channel.value).set_curve(transition.curve);
            }
            presented.face = &*channel.value;
            continue;
        }
        std::optional<double> entry{};
        std::array<MotionStop, maximum_motion_stops> taken{};
        std::span<const MotionStop> stops{};
        // state_index (above) still names the machine's state.
        if (state_index != nullptr) {
            const CompiledThemeRules::CompiledPresentationState& held = transition.states[*state_index];
            if (held.enter_from.present()) {
                entry = *held.enter_from.value() + sources.em * held.enter_from_em;
            }
            const std::size_t count = std::min(held.stops.size(), maximum_motion_stops);
            for (std::size_t stop = 0; stop < count; ++stop) {
                taken[stop] = held.stops[stop];
                taken[stop].value = held.stops[stop].value + sources.em * held.stops[stop].value_em;
                taken[stop].value_em = 0.0;
            }
            stops = std::span<const MotionStop>(taken.data(), count);
        }
        // Whether the move into the state begins this paint, so that its
        // stops (E9.6) play: on appearing from an entry value, or on a
        // change of state.
        bool entering = false;
        if (!channel.value) {
            // The part appears in its state: at the state's entry value if
            // it has one, else at its target.
            channel.property = transition.property;
            channel.parameter = transition.parameter;
            channel.rules_serial = sources.rules_serial;
            channel.machine = transition.machine;
            channel.state = state;
            const double initial = entry ? *entry : target;
            channel.value.emplace(*sources.owner, transition.curve, initial);
            MotionValue& made = *channel.value;
            static_cast<void>(made.set_extent(settle_extent(transition, range, (*sources.window).scale())));
            made.set_listener(MotionListener::bind<PartMotion, &PartMotion::on_step>(*motion));
            entering = entry.has_value();
        } else {
            (*channel.value).set_curve(transition.curve);
            // Another machine of the same rules (another rule's) is another
            // state, even at the same position.
            const bool other_machine =
                channel.rules_serial == sources.rules_serial && channel.machine != transition.machine;
            if (channel.state != state || other_machine) {
                channel.state = state;
                if (entry) {
                    (*channel.value).jump_to(*entry);
                }
                entering = true;
            }
            channel.rules_serial = sources.rules_serial;
            channel.machine = transition.machine;
        }
        MotionValue& value = *channel.value;
        if (entering && !stops.empty()) {
            static_cast<void>(value.animate_through(stops, target));
        } else {
            static_cast<void>(value.animate_to(target));
        }
        show_value(transition, value.current(), range, parameters, presented);
        if (transition.property == PresentationProperty::scale && !value.settled()) {
            presented.scale_moving = true;
        }
        if (transition.property == PresentationProperty::parameter) {
            const std::uint32_t bit = parameter_bit(transition.parameter.value());
            presented.transitioned_parameters = presented.transitioned_parameters | bit;
            if (!value.settled()) {
                presented.moving_parameters = presented.moving_parameters | bit;
            }
        }
    }
    if (motion != nullptr) {
        for (std::size_t channel = 0; channel < maximum_part_transitions; ++channel) {
            if (used[channel]) {
                continue;
            }
            (*motion).channels[channel].value.reset();
            (*motion).channels[channel].state.reset();
        }
        (*record).motion_unsettled = (*motion).moving();
    } else if (record != nullptr && (*record).motion) {
        (*record).motion.reset();
        (*record).motion_unsettled = false;
    }
    return presented;
}

// -- face cross-fade (E7r) --------------------------------------------------------

// Whether two faces may cross-fade: the same extent at the same scale.
bool fades_between(const PartRaster& from, const PartRaster& to) noexcept {
    const DeviceExtent first = from.extent();
    const DeviceExtent second = to.extent();
    const bool same = first.width == second.width && first.height == second.height &&
                      from.scale().value == to.scale().value;
    return same;
}

// Notes the face a part shows on this paint in `states`, starts its
// cross-fade when its states changed and with them its face, and returns
// the face it fades from (null when none fades). A part without a face
// transition holds no faces.
std::shared_ptr<const PartRaster> note_face(EnginePartRecord& part, MotionValue* face,
                                            const std::shared_ptr<const PartRaster>& raster, AnatomyStateSet states) {
    if (face == nullptr) {
        part.shown_face.reset();
        part.fading_face.reset();
        return nullptr;
    }
    MotionValue& value = *face;
    const bool discrete = part.face_states != states;
    if (discrete && part.shown_face && part.shown_face != raster) {
        if (fades_between(*part.shown_face, *raster)) {
            part.fading_face = part.shown_face;
            value.jump_to(0.0);
            static_cast<void>(value.animate_to(1.0));
            part.motion_unsettled = true;
        } else {
            part.fading_face.reset();
            value.jump_to(1.0);
        }
    }
    part.shown_face = raster;
    part.face_states = states;
    if (value.settled()) {
        part.fading_face.reset();
    }
    std::shared_ptr<const PartRaster> from = part.fading_face;
    return from;
}

// -- keyframes (E7r) ------------------------------------------------------------

// Keyframe level `level` of a parameter's declared range, its ends exact.
double keyframe_value(const PrimitiveParameterDeclaration& declared, std::size_t level) noexcept {
    if (level + 1U >= animated_keyframe_levels) {
        return declared.maximum;
    }
    const double span = declared.maximum - declared.minimum;
    const double steps = static_cast<double>(animated_keyframe_levels - 1U);
    const double value = declared.minimum + span * static_cast<double>(level) / steps;
    return value;
}

// The keyframe level nearest `value`.
std::size_t nearest_keyframe(const PrimitiveParameterDeclaration& declared, double value) noexcept {
    const double span = declared.maximum - declared.minimum;
    if (!(span > 0.0)) {
        return 0U;
    }
    const double steps = static_cast<double>(animated_keyframe_levels - 1U);
    const double position = std::clamp((value - declared.minimum) / span * steps, 0.0, steps);
    const std::size_t level = static_cast<std::size_t>(std::round(position));
    return level;
}

// The pointer inputs: an expression reading them moves its parameter as
// the pointer moves.
constexpr std::uint64_t pointer_inputs() noexcept {
    const std::uint64_t across = expression_input_bit(engine_input_position(EngineInput::pointer_x));
    const std::uint64_t down = expression_input_bit(engine_input_position(EngineInput::pointer_y));
    return across | down;
}

// By parameter position, the animated parameters an expression drives
// from the pointer (owner D, 2026-10-22: they step through the keyframes).
std::uint32_t pointer_driven(const CompiledThemeRules::Resolution& resolution,
                             const PrimitiveDescriptor& descriptor) noexcept {
    std::uint32_t driven = 0U;
    for (const PrimitiveParameterIndex position : PrimitiveParameterIndices(resolution.parameters.count)) {
        const std::size_t index = position.value();
        const EngineExpression* const expression = resolution.expressions[position];
        if (!descriptor.parameters[index].animated || expression == nullptr) {
            continue;
        }
        if (((*expression).dependencies().inputs & pointer_inputs()) == 0U) {
            continue;
        }
        driven = driven | parameter_bit(index);
    }
    return driven;
}

// Steps each animated parameter in `stepped` (bits by parameter position:
// those whose transition runs on this paint, and those the pointer
// drives) to its nearest keyframe level, and returns whether every animated
// parameter now stands at a level (false for a primitive with none), so
// that its raster may be a shared keyframe. A parameter an expression
// drives with the time in state needs no step: an ambient effect's time
// steps through its loop's frames, and nothing else repaints a part as
// time passes.
bool step_to_keyframes(const PrimitiveDescriptor& descriptor, std::uint32_t stepped,
                       PrimitiveParameterBlock& parameters) noexcept {
    bool any = false;
    bool all_at_levels = true;
    for (std::size_t index = 0; index < parameters.count; ++index) {
        const PrimitiveParameterDeclaration& declared = descriptor.parameters[index];
        if (!declared.animated) {
            continue;
        }
        any = true;
        const bool moving = (stepped & parameter_bit(index)) != 0U;
        double& value = parameters.values[index].number;
        const double level = keyframe_value(declared, nearest_keyframe(declared, value));
        if (moving) {
            value = level;
        }
        if (value != level) {
            all_at_levels = false;
        }
    }
    const bool shared = any && all_at_levels;
    return shared;
}

// Whether the part's transitions can draw it into its granted overflow:
// its scale or a translation.
bool draws_in_overflow(const CompiledThemeRules::Resolution& resolution) noexcept {
    for (std::size_t index = 0; index < resolution.transition_count; ++index) {
        const PresentationProperty property = (*resolution.transitions[index]).property;
        if (property == PresentationProperty::scale || translates(property)) {
            return true;
        }
    }
    return false;
}

// The largest scale at which `bounds`, grown about its centre, stays within
// the overflow its control grants: no more than 1 when none is granted.
double granted_scale(Rect bounds, Insets overflow) noexcept {
    double limit = maximum_presentational_scale;
    if (bounds.width > 0.0) {
        const double across = 1.0 + 2.0 * std::min(overflow.left, overflow.right) / bounds.width;
        limit = std::min(limit, across);
    }
    if (bounds.height > 0.0) {
        const double down = 1.0 + 2.0 * std::min(overflow.top, overflow.bottom) / bounds.height;
        limit = std::min(limit, down);
    }
    const double granted = std::max(1.0, limit);
    return granted;
}

// `bounds` at `scale` about its centre.
Rect scaled_about_centre(Rect bounds, double scale) noexcept {
    const double width = bounds.width * scale;
    const double height = bounds.height * scale;
    const Rect scaled{bounds.x + (bounds.width - width) * 0.5, bounds.y + (bounds.height - height) * 0.5, width,
                      height};
    return scaled;
}

// The part as shown at its presentational scale: its bounds grown or
// shrunk about their centre, the growth clamped to the granted overflow.
PartPaint scaled_part(const PartPaint& part, double scale) noexcept {
    PartPaint shown = part;
    const double granted = std::min(scale, granted_scale(part.bounds, part.granted_overflow));
    if (granted != 1.0) {
        shown.bounds = scaled_about_centre(part.bounds, granted);
    }
    return shown;
}

// The presentational translation (E9.6) the part is drawn with: `wanted`,
// clamped on each axis to the overflow its control grants beyond what its
// bounds, at `shown_scale` about their centre, take. The part as drawn so
// stays within its extent; a side granted no overflow, or one the scale
// takes, admits no move toward it.
Point granted_translation(const PartPaint& part, double shown_scale, Point wanted) noexcept {
    const double grown_across = (shown_scale - 1.0) * part.bounds.width * 0.5;
    const double grown_down = (shown_scale - 1.0) * part.bounds.height * 0.5;
    const double left = std::max(0.0, part.granted_overflow.left - grown_across);
    const double right = std::max(0.0, part.granted_overflow.right - grown_across);
    const double up = std::max(0.0, part.granted_overflow.top - grown_down);
    const double down = std::max(0.0, part.granted_overflow.bottom - grown_down);
    const Point granted{std::clamp(wanted.x, -left, right), std::clamp(wanted.y, -up, down)};
    return granted;
}

// `bounds` moved by `offset`.
Rect moved_by(Rect bounds, Point offset) noexcept {
    const Rect moved{bounds.x + offset.x, bounds.y + offset.y, bounds.width, bounds.height};
    return moved;
}

// Whether the part's primitive stands behind the overlay seam (E9-A) and
// follows the pointer: not under reduced motion, where its overlay rests.
bool follows_pointer(const CompiledThemeRules::Resolution& resolution, const PartPaint& part,
                     bool reduced_motion) noexcept {
    if (reduced_motion) {
        return false;
    }
    const Size size{part.bounds.width, part.bounds.height};
    const bool follows = (*resolution.primitive).pointer_overlay(resolution.parameters, size).present();
    return follows;
}

// Where an overlay is composited: over the part as shown (`face`, its
// bounds at the presentational scale `granted`, 1 when unscaled), its
// raster stretched by `granted` while the scale moves, centred at the
// part-local `pointer_x` (NaN while the pointer is not over the part).
struct OverlayPlacement final {
    Rect face{};
    double granted{1.0};
    bool stretched{};
    double pointer_x{};
    bool reduced_motion{};
};

// Composites a primitive's overlay raster (E9-A) over the part as shown:
// its centre across at the pointer, or at its rest across the shown face
// with no pointer or under reduced motion; its top at the face's top;
// clipped to the face's rounded shape (the part's own corner radius, else
// its family recipe's, scaled with the face while it stretches), so that
// it never draws outside the part's extent.
void paint_pointer_overlay(Painter& painter, const Control& control, const PartPaint& part,
                           const PointerOverlay& overlay, const OverlayPlacement& placement,
                           const std::shared_ptr<const PartRaster>& raster, double opacity) {
    const Rect& face = placement.face;
    double centre = face.x + overlay.rest * face.width;
    if (!placement.reduced_motion && std::isfinite(placement.pointer_x)) {
        centre = part.bounds.x + placement.pointer_x;
    }
    const double width = overlay.size.width * placement.granted;
    const ControlVisualContext context = part_visual_context(control, part.states);
    const ControlVisualRecipe& recipe = control.effective_theme().resolve(part.family, context);
    double radius = recipe.material.corner_radius;
    if (part.corner_radius.present()) {
        radius = std::max(0.0, *part.corner_radius.value());
    }
    if (placement.stretched) {
        radius = radius * placement.granted;
    }
    painter.save();
    painter.clip_rounded_rect(face, radius);
    if (placement.stretched) {
        const Rect destination{centre - width * 0.5, face.y, width, face.height};
        painter.draw_part_raster_scaled(raster, destination, opacity);
    } else {
        painter.draw_part_raster(raster, Point{centre - width * 0.5, face.y}, opacity);
    }
    painter.restore();
}

// How far past its bounds the built-in recipe may draw a part that is not
// a shadow: its one-pixel contact shadow, default ring and focus outsets.
constexpr double built_in_group_margin = 4.0;

// Paints a part with the built-in recipe at `opacity`: not at all at 0, and
// between 0 and 1 as one paint group, so that the recipe's overlapping
// commands composite as one image (owner, E7-1). The group covers the
// part's bounds and what the recipe draws around them: the overlay
// shadow's outsets for a shadow part, built_in_group_margin otherwise.
// -- authored materials (T3 EC1) -----------------------------------------------------

// Whether `assembled` was assembled from `floor` and the winning fields of
// `resolution` in the compiled rules numbered `rules_serial`.
// What the state rule derives an assembly with (gui-study item 27): the
// theme's table, and the part's text (the colour laid over its fills), muted
// text and their floor, which cap the layer; no table where the pass
// derives nothing (forced high contrast's content colours).
struct StateRuleInput final {
    const StateLayerTable* table{};
    detail::StateLayerText text{};
};

bool same_assembly(const AssembledPartMaterial& assembled, std::uint64_t rules_serial, const SurfaceMaterial& floor,
                   Size box, MaterialAssemblyContext context, const CompiledThemeRules::Resolution& resolution,
                   const StateRuleInput& state) noexcept {
    if (assembled.rules_serial != rules_serial || assembled.inline_serial != resolution.inline_serial) {
        return false;
    }
    if (assembled.user_serial != resolution.user_serial) {
        return false;
    }
    if (assembled.look_serial != resolution.look_serial) {
        return false;
    }
    if (assembled.fields != resolution.materials) {
        return false;
    }
    if (!(assembled.box == box) || assembled.em != context.em || assembled.device_pixel != context.device_pixel) {
        return false;
    }
    if (!(assembled.current_colour == context.current_colour)) {
        return false;
    }
    const StateLayer layer = state.table != nullptr ? resolution.state_layer : StateLayer::none;
    const bool disabled = state.table != nullptr && resolution.state_disabled;
    if (assembled.state_layer != layer || assembled.state_disabled != disabled ||
        !(assembled.state_content == state.text.text) || !(assembled.state_muted_text == state.text.muted_text) ||
        assembled.state_floor != state.text.floor) {
        return false;
    }
    const bool same_floor = assembled.floor == floor;
    return same_floor;
}

// The assembly of `floor` and `resolution`'s fields into `held`, its
// identity recorded, then the state rule over it where `state` names a
// table.
void assemble_into(AssembledPartMaterial& held, std::uint64_t rules_serial, const SurfaceMaterial& floor, Size size,
                   Size keyed, MaterialAssemblyContext context, const CompiledThemeRules::Resolution& resolution,
                   const StateRuleInput& state) {
    held.rules_serial = rules_serial;
    held.inline_serial = resolution.inline_serial;
    held.user_serial = resolution.user_serial;
    held.look_serial = resolution.look_serial;
    held.fields = resolution.materials;
    held.box = keyed;
    held.em = context.em;
    held.device_pixel = context.device_pixel;
    held.current_colour = context.current_colour;
    held.state_layer = state.table != nullptr ? resolution.state_layer : StateLayer::none;
    held.state_disabled = state.table != nullptr && resolution.state_disabled;
    held.state_content = state.text.text;
    held.state_muted_text = state.text.muted_text;
    held.state_floor = state.text.floor;
    held.floor = floor;
    assemble_material(floor, resolution.materials, size, context, held.material);
    if (state.table != nullptr) {
        detail::apply_state_layers(*state.table, resolution, state.text, held.material);
    }
}

// A window's unkept assemblies, lent by ThemeEngine::paint_planned (which
// SurfaceRoot admits) for one part's paint.
struct UnkeptAssemblies final {
    std::array<UnkeptPartAssembly, unkept_part_assembly_count>& entries;
    std::size_t& next;
    Metrics& metrics;
};

// The material assembled from `floor` and the fields of `resolution` for
// a part that keeps no assembly of its own, from `window`'s unkept
// assemblies: an entry with the same identity (same_assembly, and the same
// `darkened` role) is reused; otherwise the next entry in turn is assembled
// again, and darkened for `darkened`'s role when it is set. Each assembly is
// counted. The result is borrowed from the window within this paint.
const SurfaceMaterial& unkept_assembly(UnkeptAssemblies& window, std::uint64_t rules_serial,
                                       const SurfaceMaterial& floor, Rect box, MaterialAssemblyContext context,
                                       const CompiledThemeRules::Resolution& resolution,
                                       const stxlib::Optional<ControlVisualRole>& darkened,
                                       const StateRuleInput& state) {
    // The box keys the assembly only where a field reads it; so does the em.
    const Size size{box.width, box.height};
    const Size keyed = material_fields_read_box(resolution.materials) ? size : Size{};
    std::array<UnkeptPartAssembly, unkept_part_assembly_count>& entries = window.entries;
    for (UnkeptPartAssembly& entry : entries) {
        if (!entry.filled || entry.darkened != darkened) {
            continue;
        }
        if (same_assembly(entry.assembled, rules_serial, floor, keyed, context, resolution, state)) {
            return entry.assembled.material;
        }
    }
    std::size_t& next = window.next;
    UnkeptPartAssembly& entry = entries[next];
    next = (next + 1U) % unkept_part_assembly_count;
    AssembledPartMaterial& held = entry.assembled;
    assemble_into(held, rules_serial, floor, size, keyed, context, resolution, state);
    const ControlVisualRole* const darkened_role = darkened.value();
    if (darkened_role != nullptr) {
        detail::darken_material(held.material, *darkened_role);
    }
    entry.darkened = darkened;
    entry.filled = true;
    window.metrics.record_engine_material_assembly();
    return held.material;
}

// The material a part with authored material fields draws: its record's
// assembly, made again only when the assembly's identity changed, or, for
// a part without a record, one of the window's unkept assemblies
// (unkept_assembly). Each assembly is counted. The result is borrowed from
// `kept` or the window.
const SurfaceMaterial& authored_material(UnkeptAssemblies& window, EnginePartRecord* kept, std::uint64_t rules_serial,
                                         const SurfaceMaterial& floor, Rect box, MaterialAssemblyContext context,
                                         const CompiledThemeRules::Resolution& resolution, Metrics& metrics,
                                         const StateRuleInput& state) {
    if (kept == nullptr) {
        const stxlib::Optional<ControlVisualRole> light{};
        const SurfaceMaterial& unkept =
            unkept_assembly(window, rules_serial, floor, box, context, resolution, light, state);
        return unkept;
    }
    // The box keys the assembly only where a field reads it, so that a
    // resize assembles nothing new otherwise; so does the em (P8c).
    const Size size{box.width, box.height};
    const Size keyed = material_fields_read_box(resolution.materials) ? size : Size{};
    std::unique_ptr<AssembledPartMaterial>& held = (*kept).assembled_material;
    if (held != nullptr && same_assembly(*held, rules_serial, floor, keyed, context, resolution, state)) {
        return (*held).material;
    }
    if (held == nullptr) {
        held = std::make_unique<AssembledPartMaterial>();
    }
    assemble_into(*held, rules_serial, floor, size, keyed, context, resolution, state);
    metrics.record_engine_material_assembly();
    return (*held).material;
}

// The built-in recipe at `opacity`, with `resolved_material` (the engine's
// material for the part, or null) standing in the recipe's own
// (paint_part_with_built_in_recipe).
void paint_built_in(Painter& painter, const Control& control, const PartPaint& part, double opacity,
                    const SurfaceMaterial* resolved_material) {
    if (opacity <= 0.0) {
        return;
    }
    if (opacity >= 1.0) {
        paint_part_with_built_in_recipe(painter, control, part, resolved_material);
        return;
    }
    Insets reach{built_in_group_margin, built_in_group_margin, built_in_group_margin, built_in_group_margin};
    if (part.role == PartRole::shadow) {
        reach = overlay_shadow_outsets(control);
    }
    PaintGroup group{};
    group.bounds = Rect{part.bounds.x - reach.left, part.bounds.y - reach.top,
                        part.bounds.width + reach.left + reach.right, part.bounds.height + reach.top + reach.bottom};
    group.opacity = opacity;
    painter.begin_group(group);
    paint_part_with_built_in_recipe(painter, control, part, resolved_material);
    painter.end_group();
}

} // namespace

MediaFacts window_media_facts(const SurfaceRoot& window) noexcept {
    const PresentationSettings& settings = window.presentation_settings();
    MediaFacts facts{};
    facts.dark_scheme = settings.colour_scheme == ColourScheme::dark;
    facts.forced_colours = settings.high_contrast;
    facts.reduced_motion = settings.reduced_motion;
    facts.resolution = window.scale();
    return facts;
}

namespace {

// Forced high contrast and a part showing a content colour (design
// language 8.5, owner decision W-7; ruling 9 of claude/cp32-demonstrator-
// gaps): content is data, not chrome, so the part keeps its real colours
// and high contrast frames them. `framed` holds the material high contrast
// would draw for the part; its fills are replaced by the fills the part's
// rules author over its ordinary (not high-contrast) recipe, with CSS
// currentcolor naming the content colour, and its shadows and glows are
// dropped. Its border is kept, so the frame is high contrast's edge; a
// material without one takes a 1-unit border in high contrast's text
// colour, so the colours stay apart from what surrounds them. False,
// leaving `framed` unchanged, for a part without a content colour or
// whose rules author no fills (then there is no content to show).
// The fields are the plan's content materials, resolved without the
// pass (PartPlan::content_materials): the pass admits only an important
// inline style, so the plan's own resolution holds no theme's fills.
bool show_content_in_high_contrast(const Control& control, const PartPaint& part,
                                   const ThemeEngine::PartPlan& plan, std::uint64_t rules_serial,
                                   UnkeptAssemblies& unkept, SurfaceMaterial& framed) {
    if (!part.content_color.present() || !plan.content_materials_authored) {
        return false;
    }
    const bool fills = plan.content_materials[static_cast<std::size_t>(MaterialField::fills)] != nullptr ||
                       plan.content_materials[static_cast<std::size_t>(MaterialField::background_colour)] != nullptr;
    if (!fills) {
        return false;
    }
    // The plan's resolution with the content fields standing in its own,
    // as the assembly's identity reads them (same_assembly).
    CompiledThemeRules::Resolution resolution = plan.resolution;
    resolution.materials = plan.content_materials;
    resolution.materials_authored = true;
    const ControlVisualContext context = part_visual_context(control, part.states);
    ControlVisualContext ordinary = context;
    ordinary.high_contrast = false;
    const Theme& theme = control.effective_theme();
    const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
    const ResolvedControlRecipe recipe =
        theme.resolve(control, part.family, ordinary, part.states, part_name, part.control_type);
    MaterialAssemblyContext relative{};
    relative.device_pixel = device_pixel_size(control);
    if (material_fields_read_em(resolution.materials)) {
        relative.em = text_role_em(control, resolved_text_role(control, resolution.font));
    }
    relative.current_colour = *part.content_color.value();
    // A content colour is data: the state rule does not derive it.
    const StateRuleInput underived{};
    const SurfaceMaterial& content = unkept_assembly(unkept, rules_serial, recipe.recipe().material, part.bounds,
                                                     relative, resolution, stxlib::Optional<ControlVisualRole>::none(),
                                                     underived);
    framed.fills = content.fills;
    framed.shadows.clear();
    framed.glows.clear();
    if (framed.border.absent()) {
        const ResolvedControlRecipe contrast =
            theme.resolve(control, part.family, context, part.states, part_name, part.control_type);
        MaterialBorder frame{};
        frame.color = contrast.recipe().text;
        frame.width = 1.0;
        framed.border.set(frame);
    }
    return true;
}

} // namespace

ThemeEngine::ThemeEngine() : ThemeEngine(ThemeRuleSheet{}) {}

ThemeEngine::ThemeEngine(const ThemeRuleSheet& sheet) : ThemeEngine(sheet, ThemeRuleSet::program) {}

namespace {
// `sheet` compiled as `set`.
CompiledThemeRules compiled_as(const ThemeRuleSheet& sheet, ThemeRuleSet set, const PrimitiveRegistry& registry) {
    if (set == ThemeRuleSet::user) {
        return CompiledThemeRules::compile_user(sheet, registry);
    }
    return CompiledThemeRules::compile_with_built_in(sheet, registry);
}
} // namespace

ThemeEngine::ThemeEngine(const ThemeRuleSheet& sheet, ThemeRuleSet set) : ThemeEngine(sheet, set, nullptr) {}

ThemeEngine::ThemeEngine(const ThemeRuleSheet& sheet, ThemeRuleSet set, const PrimitiveRegistry* const primitives)
    : registry_(&detail::chosen_primitive_registry(primitives)), rules_(compiled_as(sheet, set, *registry_)) {}

void ThemeEngine::paint(Painter& painter, const Control& control, const PartPaint& part) const {
    paint_clipped(painter, control, part, std::span<const Rect>{});
}

void ThemeEngine::paint_clipped(Painter& painter, const Control& control, const PartPaint& part,
                                const std::span<const Rect> clips) const {
    const PartPlan decided = plan(control, part);
    const PartBlend blend = decided.resolution.blend;
    // Forced high contrast draws no blend, whatever draws the part.
    const bool high_contrast = blend != PartBlend::normal && part_visual_context(control, part.states).high_contrast;
    const bool blends = blend != PartBlend::normal && !high_contrast;
    if (!blends) {
        paint_planned(painter, control, part, decided, clips, nullptr);
        return;
    }
    // The part's extent, as its record notes it: its bounds grown by its
    // primitive's outsets and its granted overflow.
    Insets grown = part.granted_overflow;
    if (decided.drawing == PartDrawing::primitive) {
        const Insets outsets = (*decided.resolution.primitive).descriptor().outsets;
        grown.left = grown.left + outsets.left;
        grown.top = grown.top + outsets.top;
        grown.right = grown.right + outsets.right;
        grown.bottom = grown.bottom + outsets.bottom;
    }
    PaintGroup group{};
    group.bounds = Rect{part.bounds.x - grown.left, part.bounds.y - grown.top,
                        part.bounds.width + grown.left + grown.right, part.bounds.height + grown.top + grown.bottom};
    group.composite = part_blend_composite(blend);
    paint_planned(painter, control, part, decided, clips, &group);
}

namespace {

// The most material blocks one paint_material_blocks call draws. A block is
// more than 128 device pixels on a side (whole periods up to
// maximum_material_block_side, or one period past it), so this covers a
// square of at least 8192 device pixels, as maximum_finish_tiles_per_paint
// does. A larger area draws nothing.
constexpr std::uint64_t maximum_material_blocks_per_paint = 4096U;

// The paint group composite that joins an overlay image to the face by its
// blend (MaterialOverlay::blend): CSS's separable modes, which
// PaintGroupComposite composites with the same formulas as the material
// kernel's fill blends.
PaintGroupComposite overlay_composite(MaterialBlendMode blend) noexcept {
    switch (blend) {
    case MaterialBlendMode::normal: return PaintGroupComposite::source_over;
    case MaterialBlendMode::multiply: return PaintGroupComposite::multiply;
    case MaterialBlendMode::screen: return PaintGroupComposite::screen;
    case MaterialBlendMode::overlay: return PaintGroupComposite::overlay;
    case MaterialBlendMode::darken: return PaintGroupComposite::darken;
    case MaterialBlendMode::lighten: return PaintGroupComposite::lighten;
    case MaterialBlendMode::color_dodge: return PaintGroupComposite::color_dodge;
    case MaterialBlendMode::color_burn: return PaintGroupComposite::color_burn;
    case MaterialBlendMode::hard_light: return PaintGroupComposite::hard_light;
    case MaterialBlendMode::soft_light: return PaintGroupComposite::soft_light;
    case MaterialBlendMode::difference: return PaintGroupComposite::difference;
    case MaterialBlendMode::exclusion: return PaintGroupComposite::exclusion;
    }
    // A value outside the enumeration draws as normal.
    return PaintGroupComposite::source_over;
}

// Clips to the part's rounded outline in `box`: `part_radius` when the
// part sets its own, else the material's corners.
void clip_to_outline(Painter& painter, const SurfaceMaterial& material, const Rect box,
                     const stxlib::Optional<double>& part_radius) {
    if (part_radius.present()) {
        painter.clip_rounded_rect(box, std::max(0.0, *part_radius.value()));
    } else if (material.corner_radii.present()) {
        const MaterialCornerRadii& corners = *material.corner_radii.value();
        painter.clip_rounded_rect_corners(
            box, PaintCornerRadii{corners.top_left, corners.top_right, corners.bottom_right, corners.bottom_left});
    } else {
        painter.clip_rounded_rect(box, std::max(0.0, material.corner_radius));
    }
}

// The point at which a CSS angle's gradient line meets the box's corner
// lines, as the material primitive resolves it: the line through the
// box's centre in the angle's direction (0 up, 90 right), long enough that
// its ends' perpendiculars pass through opposite corners. STXlib's sincosd
// takes the angle in degrees and gives exact zeros and ones at the quarter
// turns, so the snap below only catches what is left of other angles.
void css_gradient_line(const double angle_degrees, const Rect box, Point& start, Point& end) {
    double across = 0.0;
    double cosine = 1.0;
    stxlib::math::sincosd(angle_degrees, across, cosine);
    double down = -cosine;
    if (std::abs(across) < 1e-12) {
        across = 0.0;
    }
    if (std::abs(down) < 1e-12) {
        down = 0.0;
    }
    const Point centre{box.x + box.width * 0.5, box.y + box.height * 0.5};
    const double half = (std::abs(across) * box.width + std::abs(down) * box.height) * 0.5;
    start = Point{centre.x - across * half, centre.y - down * half};
    end = Point{centre.x + across * half, centre.y + down * half};
}

// The window slot (SurfaceRoot::engine_run_material) each material a part's
// paint lends in place of its resolved one is written into.
enum class LentMaterial : std::uint8_t { authored_ground, unreflected, ground, undithered, washless, wash, count };
static_assert(static_cast<std::size_t>(LentMaterial::count) == detail::SurfaceEngineAccess::run_material_count,
              "one window slot per lent material");

// `from` copied into the window's slot for `kind`: the slot's vectors keep
// their capacity from the last paint, so a repaint allocates nothing.
SurfaceMaterial& lent_material(SurfaceRoot& window, const LentMaterial kind, const SurfaceMaterial& from) {
    SurfaceMaterial& held = detail::SurfaceEngineAccess::run_material(window, static_cast<std::size_t>(kind));
    held = from;
    return held;
}

// Records a lifted wash (PartPaintRun::wash): the fills of `wash`, solids
// and CSS-angle linear gradients drawn normally (lift_material_wash), bottom
// first over `box`, clipped to the part's outline, at `opacity`, under the
// raster the washless material baked. Nothing without a wash.
void paint_lifted_wash(Painter& painter, const SurfaceMaterial* wash, const Rect box,
                       const stxlib::Optional<double>& part_radius, const double opacity) {
    if (wash == nullptr || !(opacity > 0.0) || !part_bounds_paintable(box)) {
        return;
    }
    const SurfaceMaterial& material = *wash;
    painter.save();
    clip_to_outline(painter, material, box, part_radius);
    const bool grouped = opacity < 1.0;
    if (grouped) {
        PaintGroup group{};
        group.bounds = box;
        group.opacity = opacity;
        group.isolated = true;
        painter.begin_group(group);
    }
    for (const MaterialFillLayer& layer : material.fills) {
        // lift_material_wash lifts only these two kinds.
        if (layer.kind == MaterialFillKind::solid) {
            painter.fill_rect(box, layer.color);
        } else if (layer.kind == MaterialFillKind::linear_gradient &&
                   layer.linear_geometry == MaterialLinearGeometry::css_angle) {
            Point start{};
            Point end{};
            css_gradient_line(layer.angle_degrees, box, start, end);
            painter.fill_linear_gradient_spread(box, start, end, layer.stops, layer.spread);
        }
    }
    if (grouped) {
        painter.end_group();
    }
    painter.restore();
}

// The overlay image a part draws: one of its bundled image's variants
// (bundled_image_variants), chosen by the part's control, so each well has
// its own light and no fingerprint repeats from well to well (owner
// 2026-11-29), and the same well keeps its variant from paint to paint. The
// choice hashes the control's stable ID (the same on every run) or, for a
// control without one, its runtime ID (the same for its life). The image
// itself where it has no variants.
ImageId overlay_variant(const MaterialOverlay& overlay, const Control& control) {
    const std::vector<ImageId> variants = detail::bundled_image_variants(overlay.image);
    if (variants.size() <= 1U) {
        return overlay.image;
    }
    std::uint64_t hash = 14695981039346656037ULL;
    const std::string_view stable = control.stable_id().value();
    if (!stable.empty()) {
        for (const char character : stable) {
            hash = (hash ^ static_cast<std::uint64_t>(static_cast<unsigned char>(character))) * 1099511628211ULL;
        }
    } else {
        const std::uint64_t runtime = control.runtime_id().value;
        for (std::size_t byte = 0U; byte < 8U; ++byte) {
            hash = (hash ^ ((runtime >> (byte * 8U)) & 0xffU)) * 1099511628211ULL;
        }
    }
    return variants[static_cast<std::size_t>(hash % variants.size())];
}

// Where the overlay image of `material` (SurfaceMaterial::overlay, owner
// 2026-11-29) lies over a part's face in `box`: `destination`, the image
// placed as a background layer's single tile is, and `lit`, its part within
// the box. False when there is nothing to draw (no overlay, no opacity, a
// box that cannot be painted, or an image wholly outside the box).
bool overlay_placement(const SurfaceMaterial* const material, const Rect box, const double opacity,
                       Rect& destination, Rect& lit) {
    if (material == nullptr || !(*material).overlay.has_value() || !(opacity > 0.0)) {
        return false;
    }
    if (!part_bounds_paintable(box)) {
        return false;
    }
    const MaterialOverlay& overlay = *(*material).overlay;
    destination = box;
    if (!overlay.stretch) {
        const double width = overlay.image_pixel_size.width / overlay.image_scale;
        const double height = overlay.image_pixel_size.height / overlay.image_scale;
        destination = Rect{box.x + (box.width - width) * overlay.image_anchor.x + overlay.image_offset.x,
                           box.y + (box.height - height) * overlay.image_anchor.y + overlay.image_offset.y, width,
                           height};
    }
    lit = Rect::intersection(destination, box);
    return !lit.empty();
}

// Drawing sub-plan 9: where a raster the engine finished (a part's bake, a
// finish tile, a material block) is written straight to the picture being
// recorded as a pixels item, with no painter call and no recorded command;
// no writer when it must be drawn through `painter` (another painter, a
// specification running, a backplane-plane picture).
detail::DirectPaintTarget part_item_target(SurfaceRoot* window, const Control& control, const Painter& painter) {
    if (window == nullptr) {
        return detail::DirectPaintTarget{};
    }
    const detail::DirectPaintTarget target = detail::SurfaceEngineAccess::direct_target(*window, control, painter);
    return target;
}

// One raster in place at `origin`, as an item when `target` takes one, else
// through the painter. A raster drawn through the painter records a command
// after the target's run was closed, so the target is fetched again for the
// rasters after it.
void draw_raster_or_item(Painter& painter, SurfaceRoot* window, const Control& control,
                         detail::DirectPaintTarget& target, const std::shared_ptr<const PartRaster>& raster,
                         const Point origin) {
    const bool written = target.open() && detail::emit_part_raster(*target.writer, target.placement,
                                                                   detail::PixelSource::part_raster, raster, origin, 1.0);
    if (written) {
        return;
    }
    painter.draw_part_raster(raster, origin, 1.0);
    if (target.open()) {
        target = part_item_target(window, control, painter);
    }
}

// One face of a cross-fade as an item: stretched over `bounds`, or in place
// at its top-left (as draw_part_face draws it through the painter:
// draw_part_raster_scaled or draw_part_raster).
void write_fade_face(detail::PaintListWriter& writer, const detail::PaintPlacement& placement,
                     const std::shared_ptr<const PartRaster>& face, const Rect bounds, const bool stretched,
                     const double opacity) {
    if (stretched) {
        static_cast<void>(detail::emit_part_raster_scaled(writer, placement, detail::PixelSource::part_raster, face,
                                                          bounds, opacity));
        return;
    }
    static_cast<void>(detail::emit_part_raster(writer, placement, detail::PixelSource::part_raster, face,
                                               Point{bounds.x, bounds.y}, opacity));
}

// A cross-fade as items: the old face at 1 - fade and the new one added at
// fade in a plus group, both stretched over `bounds` or in place at its
// top-left, inside one isolated group at the part's opacity, as
// draw_part_face draws it through the painter. False, with nothing written,
// when the outer group is refused (its bounds or opacity are not valid); an
// inner refusal still closes the outer group, so the list stays balanced.
bool write_fade_items(detail::PaintListWriter& writer, const detail::PaintPlacement& placement, const PaintGroup& whole,
                      const PaintGroup& added, const std::shared_ptr<const PartRaster>& old_face,
                      const std::shared_ptr<const PartRaster>& new_face, const Rect bounds, const bool stretched,
                      const double fade) {
    if (!writer.begin_group(placement, detail::paint_group_payload(whole))) {
        return false;
    }
    write_fade_face(writer, placement, old_face, bounds, stretched, 1.0 - fade);
    if (writer.begin_group(placement, detail::paint_group_payload(added))) {
        write_fade_face(writer, placement, new_face, bounds, stretched, 1.0);
        static_cast<void>(writer.end_group());
    }
    static_cast<void>(writer.end_group());
    return true;
}

} // namespace

bool ThemeEngine::paint_material_blocks(Painter& painter, const Control& control,
                                        const MaterialBlocks& blocks) const {
    SurfaceRoot* const window = control.attached_surface_root();
    if (window == nullptr || blocks.material == nullptr) {
        return false;
    }
    const Rect area = blocks.area;
    const bool periodic = std::isfinite(blocks.period) && blocks.period >= minimum_procedural_tile &&
                          blocks.period <= maximum_procedural_tile;
    const bool anchored = std::isfinite(blocks.anchor.x) && std::isfinite(blocks.anchor.y);
    if (!part_bounds_paintable(area) || !periodic || !anchored) {
        return false;
    }
    const EnginePrimitive* const primitive = (*registry_).find("material");
    if (primitive == nullptr) {
        return false;
    }
    // The block: whole periods, as many as fit the side bound, at least one.
    const double scale = (*window).scale();
    const double period_pixels = blocks.period * scale;
    const double fitting = std::floor(maximum_material_block_side / period_pixels);
    const double periods = std::max(1.0, fitting);
    const double side = periods * blocks.period;
    const Size block{side, side};
    const Insets outsets = (*primitive).descriptor().outsets;
    PartRasterRequest request{};
    request.primitive = primitive;
    request.parameters = default_parameters((*primitive).descriptor());
    request.target.logical_size = block;
    request.target.scale = DeviceScale{scale};
    request.target.material = blocks.material;
    request.target.images = &(*window).image_resources();
    request.extent = detail::raster_extent(block, outsets, scale);
    if (request.extent.width == 0U || request.extent.height == 0U) {
        return false;
    }
    if (!(*primitive).admits(request.parameters, request.target)) {
        return false;
    }
    // The record, and where the area was drawn: the window repaints that
    // extent when a pattern the bake awaits is made.
    const stxlib::Optional<PartRecordHandle> record =
        detail::SurfaceEngineAccess::note_part(*window, control, blocks.key, AnatomyStateSet{});
    if (record.absent()) {
        return false;
    }
    const detail::SurfaceEngineAccess::PaintPlace place =
        detail::SurfaceEngineAccess::paint_place(*window, control, painter);
    const Rect extent = part_extent(area, place.origin, Insets{});
    detail::SurfaceEngineAccess::note_paint(*window, *record.value(), 0U, *place.painted_by, extent);
    const PartRasterResult drawn = detail::SurfaceEngineAccess::part_raster(*window, *record.value(), request);
    if (!drawn.raster) {
        return false;
    }
    // The lattice corner at or before the area's, then whole blocks to the
    // area's far edges. The corner comes from the area's offset reduced
    // modulo the side (A-gf-core-13-F1): rebuilt from a far anchor as
    // anchor + floor(...) * side, it rounded to the anchor's unit in the
    // last place and could land millions of blocks before the area. Reduced
    // here it lies within one side of the area, so the count is bounded by
    // the area over the side; a count past the stated bound still draws
    // nothing, as paint_finish_tiles refuses.
    double column_phase = std::fmod(area.x - blocks.anchor.x, side);
    if (column_phase < 0.0) {
        column_phase = column_phase + side;
    }
    double row_phase = std::fmod(area.y - blocks.anchor.y, side);
    if (row_phase < 0.0) {
        row_phase = row_phase + side;
    }
    const double left = area.x - column_phase;
    const double top = area.y - row_phase;
    const double column_span = std::ceil((area.right() - left) / side);
    const double row_span = std::ceil((area.bottom() - top) / side);
    const double most = static_cast<double>(maximum_material_blocks_per_paint);
    if (!(column_span > 0.0 && row_span > 0.0 && column_span * row_span <= most)) {
        return false;
    }
    const std::size_t columns = static_cast<std::size_t>(column_span);
    const std::size_t rows = static_cast<std::size_t>(row_span);
    painter.save();
    painter.clip_rect(area);
    // The blocks as items where the picture takes them (sub-plan 9), the
    // clip just set in their placement.
    detail::DirectPaintTarget target = part_item_target(window, control, painter);
    for (std::size_t row = 0U; row < rows; ++row) {
        const double y = top + static_cast<double>(row) * side - outsets.top;
        for (std::size_t column = 0U; column < columns; ++column) {
            const double x = left + static_cast<double>(column) * side - outsets.left;
            draw_raster_or_item(painter, window, control, target, drawn.raster, Point{x, y});
        }
    }
    painter.restore();
    return true;
}

namespace {

// The most finish tiles one paint_finish_tiles call draws: a square of
// 8192 device pixels. A larger area draws nothing.
constexpr std::uint64_t maximum_finish_tiles_per_paint = 4096U;

// The finish a refused part is painted with from world tiles: the lent
// material's only fill, when that is a finish at full opacity, and the
// part has a record for the tiles to wake; null otherwise.
const FinishFill* tiled_finish_of(const SurfaceMaterial* material, bool recorded) noexcept {
    if (material == nullptr || !recorded) {
        return nullptr;
    }
    if ((*material).fills.size() != 1U) {
        return nullptr;
    }
    const MaterialFillLayer& layer = (*material).fills.front();
    const bool whole = layer.kind == MaterialFillKind::finish && layer.opacity >= 1.0;
    if (!whole) {
        return nullptr;
    }
    return &layer.finish;
}

} // namespace

bool ThemeEngine::paint_finish_tiles(Painter& painter, const Control& control, const FinishTiles& tiles) const {
    SurfaceRoot* const window = control.attached_surface_root();
    if (window == nullptr || tiles.finish == nullptr) {
        return false;
    }
    const Rect area = tiles.area;
    const bool anchored = std::isfinite(tiles.anchor.x) && std::isfinite(tiles.anchor.y);
    const bool zoomed = std::isfinite(tiles.zoom) && tiles.zoom > 0.0;
    if (!part_bounds_paintable(area) || !anchored || !zoomed) {
        return false;
    }
    const double display_scale = (*window).scale();
    const double kernel_scale = display_scale * tiles.zoom;
    if (!(std::isfinite(kernel_scale) && kernel_scale > 0.0)) {
        return false;
    }
    const stxlib::Optional<PartRecordHandle> record =
        detail::SurfaceEngineAccess::note_part(*window, control, tiles.key, AnatomyStateSet{});
    if (record.absent()) {
        return false;
    }
    const detail::SurfaceEngineAccess::PaintPlace place =
        detail::SurfaceEngineAccess::paint_place(*window, control, painter);
    const Rect extent = part_extent(area, place.origin, Insets{});
    detail::SurfaceEngineAccess::note_paint(*window, *record.value(), 0U, *place.painted_by, extent);
    // World (0, 0) on the nearest device pixel of the window, so that every
    // tile lands on whole pixels and none is resampled at its edges.
    const double anchor_x_device = std::floor((place.window_origin.x + tiles.anchor.x) * display_scale + 0.5);
    const double anchor_y_device = std::floor((place.window_origin.y + tiles.anchor.y) * display_scale + 0.5);
    const double anchor_x = anchor_x_device / display_scale - place.window_origin.x;
    const double anchor_y = anchor_y_device / display_scale - place.window_origin.y;
    // The tiles meeting the area: world device pixels from the area's
    // corners, divided into tiles. Their count is bounded by the area over
    // a tile, the area by the window.
    const double side_device = static_cast<double>(finish_tile_side);
    const double side = side_device / display_scale;
    // Each raster starts its apron before its square (finish_tile_apron).
    const double apron = static_cast<double>(finish_tile_apron) / display_scale;
    const double first_column = std::floor((area.x - anchor_x) / side);
    const double first_row = std::floor((area.y - anchor_y) / side);
    const double column_span = std::ceil((area.right() - anchor_x) / side) - first_column;
    const double row_span = std::ceil((area.bottom() - anchor_y) / side) - first_row;
    const double most = static_cast<double>(maximum_finish_tiles_per_paint);
    if (!(column_span > 0.0 && row_span > 0.0 && column_span * row_span <= most)) {
        return false;
    }
    const std::int64_t columns = static_cast<std::int64_t>(column_span);
    const std::int64_t rows = static_cast<std::int64_t>(row_span);
    const std::int64_t column_start = static_cast<std::int64_t>(first_column);
    const std::int64_t row_start = static_cast<std::int64_t>(first_row);
    FinishTileKey key{};
    key.finish = *tiles.finish;
    key.display_scale = display_scale;
    key.scale = kernel_scale;
    bool complete = true;
    painter.save();
    painter.clip_rect(area);
    // The tiles as items where the picture takes them (sub-plan 9): each is
    // solid when its recorded opacity says so, and replaces what lies under
    // it where it covers whole pixels.
    detail::DirectPaintTarget target = part_item_target(window, control, painter);
    for (std::int64_t row = 0; row < rows; ++row) {
        key.row = row_start + row;
        const double y = anchor_y + static_cast<double>(key.row) * side;
        for (std::int64_t column = 0; column < columns; ++column) {
            key.column = column_start + column;
            const std::shared_ptr<const PartRaster> tile =
                detail::SurfaceEngineAccess::finish_tile(*window, *record.value(), key);
            if (!tile) {
                complete = false;
                continue;
            }
            // In order, rows down and columns across: each tile's apron
            // covers the edge of the tile before it with the same pixels.
            const double x = anchor_x + static_cast<double>(key.column) * side;
            draw_raster_or_item(painter, window, control, target, tile, Point{x - apron, y - apron});
        }
    }
    painter.restore();
    return complete;
}

// N39: the state of one part's paint, which each stage of paint_planned
// reads and leaves for the next. The materials made for this paint only
// live here, so the request's material pointer stays valid through the
// draw; nothing in it outlives the paint.
struct ThemeEngine::PartPaintRun final {
    // What the draw stage does: nothing, the built-in recipe at `shown` and
    // `opacity`, or the baked raster.
    enum class Outcome : std::uint8_t { nothing, built_in, raster };

    const PartPlan& decided;
    SurfaceRoot* window{};
    stxlib::Optional<PartRecordHandle> record{};
    EnginePartRecord* kept{};
    bool primitive_draws{};
    bool samples_backplane{};
    bool reduced_motion{};
    detail::SurfaceEngineAccess::PaintPlace place{};
    Rect extent{};
    PartTransitionSources transitions{};
    PartRasterRequest request{};
    std::optional<double> ambient_time{};
    ExpressionInputs inputs{};
    PresentedProperties presented{};
    std::uint32_t movable{};
    double opacity{1.0};
    bool invisible{};
    PartPaint shown{};
    bool stretched{};
    double granted{1.0};
    double shown_scale{1.0};
    Point moved{};
    stxlib::Optional<PointerOverlay> placed{};
    // The materials lent for this paint only (lend_part_material).
    SurfaceMaterial* unkept_material{};
    // The material the rules authored for the part, as lent to its
    // primitive (one of the materials here or the window's or record's
    // assembly) or assembled for a part no primitive draws
    // (built_in_part_material), which the built-in recipe draws in place
    // of the floor's; null while the rules author no material field.
    const SurfaceMaterial* resolved_material{};
    // The materials lent in place of the resolved one, each in its window
    // slot (lent_material), or null: an authored ground, the unreflected,
    // frameless and undithered materials.
    SurfaceMaterial* authored_ground{};
    SurfaceMaterial* unreflected{};
    SurfaceMaterial* ground{};
    SurfaceMaterial* undithered{};
    std::optional<SurfaceMaterial> overlay{};
    // A large part whose wash the painter draws apart from the bake
    // (engine_primitives::lift_material_wash): the material lent without
    // its fills, and the one whose fills draw under the raster.
    SurfaceMaterial* washless{};
    SurfaceMaterial* wash{};
    detail::SurfaceEngineAccess::Backplane backplane{};
    stxlib::Optional<std::uint32_t> margin{};
    std::shared_ptr<const PartRaster> raster{};
    std::shared_ptr<const PartRaster> fading_from{};
    Outcome outcome{Outcome::nothing};
    // A material of one finish the primitive refused, as its bake would
    // pass the budget (a glint on a large panel): drawn over the built-in
    // recipe from the window's world finish tiles, anchored at the part's
    // corner (borrowed from the lent material for this paint); null for
    // any other part.
    const FinishFill* tiled_finish{};
};

// A refused part of one finish (PartPaintRun::tiled_finish): the finish
// from the window's world tiles over the part inside its border, clipped
// to its corners, at its presented opacity, with world (0, 0) at the
// part's corner, so it reads as the part's own surface (an in-room glint
// lights it from its upper left) and the tiles stand for the bake the
// budget refused. Until the tiles are made the built-in recipe shows.
void ThemeEngine::paint_tiled_finish(Painter& painter, const Control& control, const PartPaint& part,
                                     const PartPaintRun& run) const {
    if (run.opacity <= 0.0) {
        return;
    }
    const SurfaceMaterial& material = *run.request.target.material;
    double inset = 0.0;
    if (material.border.present()) {
        inset = std::max(0.0, (*material.border.value()).width);
    }
    const Rect bounds = run.shown.bounds;
    const Rect inside{bounds.x + inset, bounds.y + inset, std::max(0.0, bounds.width - 2.0 * inset),
                      std::max(0.0, bounds.height - 2.0 * inset)};
    if (!part_bounds_paintable(inside)) {
        return;
    }
    FinishTiles tiles{};
    tiles.key = *part.key.value();
    tiles.finish = run.tiled_finish;
    tiles.anchor = Point{bounds.x, bounds.y};
    tiles.zoom = 1.0;
    tiles.area = inside;
    const double radius = std::max(0.0, material.corner_radius - inset);
    PaintGroup group{};
    group.bounds = inside;
    group.opacity = std::min(1.0, run.opacity);
    group.isolated = run.opacity < 1.0;
    painter.begin_group(group);
    painter.save();
    painter.clip_rounded_rect(inside, radius);
    static_cast<void>(paint_finish_tiles(painter, control, tiles));
    painter.restore();
    painter.end_group();
}

void ThemeEngine::paint_planned(Painter& painter, const Control& control, const PartPaint& part,
                                const PartPlan& decided, const std::span<const Rect> clips,
                                const PaintGroup* const group) const {
    PartPaintRun run{decided};
    note_part_paint(painter, control, part, run);
    if (!run.primitive_draws) {
        paint_without_primitive(control, part, run);
    } else if (prepare_part_request(control, part, run) && lend_part_material(control, part, run)) {
        borrow_part_backplane(part, run);
        bake_part(part, run);
    }
    if (run.outcome == PartPaintRun::Outcome::nothing) {
        return;
    }
    // N91: what the stages above resolved and baked once is drawn under
    // each clip, as a paint of the whole part per clip would draw it.
    // A material's transform or clip path (owner 2026-11-16) wraps the
    // part's raster in a transform group and path clip
    // (begin_surface_material_shape). The built-in recipe draws its
    // material through paint_surface_material, which wraps it there.
    const bool rastered = run.outcome != PartPaintRun::Outcome::built_in;
    const bool shape_drawn =
        rastered && run.resolved_material != nullptr && surface_material_shaped(*run.resolved_material);
    const SurfaceMaterial* const shaped = shape_drawn ? run.resolved_material : nullptr;
    PaintPath shape_clip;
    if (clips.empty()) {
        if (group != nullptr) {
            painter.begin_group(*group);
        }
        if (shaped != nullptr) {
            begin_surface_material_shape(painter, part.bounds, *shaped, shape_clip);
        }
        draw_part_paint(painter, control, part, run);
        if (shaped != nullptr) {
            end_surface_material_shape(painter, *shaped);
        }
        if (group != nullptr) {
            painter.end_group();
        }
        return;
    }
    for (const Rect clip : clips) {
        painter.save();
        painter.clip_rect(clip);
        if (group != nullptr) {
            painter.begin_group(*group);
        }
        if (shaped != nullptr) {
            begin_surface_material_shape(painter, part.bounds, *shaped, shape_clip);
        }
        draw_part_paint(painter, control, part, run);
        if (shaped != nullptr) {
            end_surface_material_shape(painter, *shaped);
        }
        if (group != nullptr) {
            painter.end_group();
        }
        painter.restore();
    }
}

// The part's record and where it lands: what the window notes before the
// part draws (E6, E7).
void ThemeEngine::note_part_paint(Painter& painter, const Control& control, const PartPaint& part,
                                  PartPaintRun& run) const {
    SurfaceRoot* const window = control.attached_surface_root();
    run.window = window;
    // A program drawing both a theme and an inline style (E1, W401).
    const bool themed = rules_.rule_count() > rules_.built_in_rule_count();
    if (window != nullptr && themed && control.inline_style_rules() != nullptr) {
        detail::SurfaceEngineAccess::note_inline_with_theme(*window, control);
    }
    if (part.key.present() && part_bounds_paintable(part.bounds) && window != nullptr) {
        run.record = detail::SurfaceEngineAccess::note_part(*window, control, *part.key.value(), part.states);
    }
    const CompiledThemeRules::Resolution& resolution = run.decided.resolution;
    // A frameless part (PartPaint::frame) is its material's ground; a
    // primitive that draws no theme material has no ground apart from its
    // frame, so the built-in recipe draws such a part.
    const bool groundless = run.decided.drawing == PartDrawing::primitive && part.frame == PartFrame::none &&
                            (*resolution.primitive).theme_material(resolution.parameters, part.family).absent();
    run.primitive_draws = run.decided.drawing == PartDrawing::primitive && window != nullptr && !groundless;
    // Where the part lands, and what it reads: the inputs are delivered and
    // damaged only for a part with a record (E6). Both need the window,
    // which the test spells out (STXC F6).
    if (window != nullptr && (run.record.present() || run.primitive_draws)) {
        run.place = detail::SurfaceEngineAccess::paint_place(*window, control, painter);
    }
    run.reduced_motion = window != nullptr && (*window).presentation_settings().reduced_motion;
    // Glass (E9-B) samples the window's backplane, the backplane plane
    // alone; a part recorded in the backplane plane would sample itself, so
    // it samples nothing.
    run.samples_backplane =
        run.primitive_draws && (*resolution.primitive).backplane_margin(resolution.parameters, run.decided.scale).present() &&
        (*run.place.painted_by).paint_plane() != PaintPlane::backplane;
    if (run.record.present()) {
        Insets outsets{};
        std::uint64_t inputs_read = 0U;
        if (run.primitive_draws) {
            outsets = (*resolution.primitive).descriptor().outsets;
            inputs_read = resolution.inputs_read;
            // An overlay that follows the pointer (E9-A) is repainted when
            // the pointer moves within the part, though its raster never
            // reads it.
            if (follows_pointer(resolution, part, run.reduced_motion)) {
                inputs_read = inputs_read | pointer_inputs();
            }
        }
        // A part that scales or translates may draw anywhere in its granted
        // overflow.
        if (draws_in_overflow(resolution)) {
            outsets.left = outsets.left + part.granted_overflow.left;
            outsets.top = outsets.top + part.granted_overflow.top;
            outsets.right = outsets.right + part.granted_overflow.right;
            outsets.bottom = outsets.bottom + part.granted_overflow.bottom;
        }
        run.extent = part_extent(part.bounds, run.place.origin, outsets);
        detail::SurfaceEngineAccess::note_paint(*window, *run.record.value(), inputs_read, *run.place.painted_by, run.extent);
        detail::SurfaceEngineAccess::note_backplane_reader(*window, *run.record.value(), run.samples_backplane);
    }
    // The part's record, for its transitions and its ambient effect (E7).
    run.kept = run.record.present() ? detail::SurfaceEngineAccess::part_record(*window, *run.record.value()) : nullptr;
    if (run.kept != nullptr) {
        // What the part resolved as, for inspection (EnginePartRecord::family).
        (*run.kept).family = part.family;
        (*run.kept).role = part.role;
        if ((*run.kept).control_type != part.control_type) {
            (*run.kept).control_type.assign(part.control_type);
        }
    }
    run.transitions.window = window;
    run.transitions.record = run.kept;
    if (run.record.present()) {
        run.transitions.handle = *run.record.value();
    }
    if (run.kept != nullptr) {
        run.transitions.owner = (*window).find(control.stable_id().value());
    }
    run.transitions.states = part.states;
    run.transitions.rules_serial = rules_.serial();
    if (transitions_read_em(resolution)) {
        run.transitions.em = text_role_em(control, resolved_text_role(control, resolution.font));
    }
}

// A part no primitive draws: its transitions, then the built-in recipe at
// its presented scale, translation and opacity, in the material its rules
// author.
void ThemeEngine::paint_without_primitive(const Control& control, const PartPaint& part, PartPaintRun& run) const {
    if (run.kept != nullptr) {
        stop_ambient(*run.window, *run.kept, *run.record.value());
    }
    // A part whose rule chose a primitive the plan put over the animated
    // frame budget falls back as a refused one does, and is counted so.
    if (run.decided.drawing == PartDrawing::over_frame_budget && run.window != nullptr) {
        (*run.window).metrics().record_engine_built_in_fallback();
    }
    PrimitiveParameterBlock unused{};
    const PresentedProperties presented = run_transitions(run.decided.resolution, run.transitions, nullptr, unused);
    run.shown = scaled_part(part, presented.scale);
    const double shown_scale = std::min(presented.scale, granted_scale(part.bounds, part.granted_overflow));
    run.shown.bounds = moved_by(run.shown.bounds, granted_translation(part, shown_scale, presented.translation));
    run.opacity = presented.opacity;
    run.resolved_material = built_in_part_material(control, part, run);
    run.outcome = PartPaintRun::Outcome::built_in;
}

// A rule of material fields selects the material primitive (owner C7),
// which paints only some roles: a part of another role (a progress fill, a
// selected row) resolves to role_mismatch and the built-in recipe draws
// it, as it draws a part no rule selects a primitive for. The recipe's own
// material is the floor's alone (Theme::resolve), so the fields the rules
// author for the part stand in it here, assembled as lend_part_material
// assembles a primitive's: over the recipe's material, darkened by rule in
// a theme that derives its dark variant. Forced high contrast keeps the
// built-in recipe's own records. Borrowed from the part's record or the
// window's unkept assemblies for this paint.
const SurfaceMaterial* ThemeEngine::built_in_part_material(const Control& control, const PartPaint& part,
                                                           PartPaintRun& run) const {
    const CompiledThemeRules::Resolution& resolution = run.decided.resolution;
    SurfaceRoot* const window = run.window;
    if (window == nullptr) {
        return nullptr;
    }
    const ControlVisualContext context = part_visual_context(control, part.states);
    // Under forced high contrast the pass leaves the plan's own fields
    // empty unless an important inline style sets them; a content part's
    // come from its content materials.
    if (context.high_contrast) {
        // High contrast keeps the built-in recipe's own records, except
        // that a content part shows its colours (W-7, ruling 9).
        if (!part.content_color.present()) {
            return nullptr;
        }
        const Theme& contrast_theme = control.effective_theme();
        const std::string_view contrast_part = part.key.present() ? (*part.key.value()).part : std::string_view{};
        const ResolvedControlRecipe contrast =
            contrast_theme.resolve(control, part.family, context, part.states, contrast_part, part.control_type);
        SurfaceMaterial& framed = detail::SurfaceEngineAccess::paint_material(*window);
        framed = contrast.recipe().material;
        UnkeptAssemblies contrast_unkept{detail::SurfaceEngineAccess::unkept_assemblies(*window),
                                         detail::SurfaceEngineAccess::unkept_next(*window), (*window).metrics()};
        if (!show_content_in_high_contrast(control, part, run.decided, rules_.serial(), contrast_unkept, framed)) {
            return nullptr;
        }
        return &framed;
    }
    if (!resolution.materials_authored) {
        return nullptr;
    }
    const Theme& theme = control.effective_theme();
    // A part showing a content colour (W-7) draws its gradients as written:
    // the dark variant's rule does not darken data.
    const bool darkened = context.dark && detail::derives_dark(theme) && !part.content_color.present();
    ControlVisualContext floor_context = context;
    if (darkened) {
        floor_context.dark = false;
    }
    const std::string_view part_name = part.key.present() ? (*part.key.value()).part : std::string_view{};
    const ResolvedControlRecipe floor =
        theme.resolve(control, part.family, floor_context, part.states, part_name, part.control_type);
    MaterialAssemblyContext relative{};
    relative.device_pixel = device_pixel_size(control);
    if (material_fields_read_em(resolution.materials)) {
        relative.em = text_role_em(control, resolved_text_role(control, resolution.font));
    }
    if (material_fields_read_current_colour(resolution.materials)) {
        relative.current_colour = part.content_color.present() ? *part.content_color.value() : floor.recipe().text;
    }
    UnkeptAssemblies unkept{detail::SurfaceEngineAccess::unkept_assemblies(*window), detail::SurfaceEngineAccess::unkept_next(*window),
                            (*window).metrics()};
    // The state rule lays the part's text over the fills a stateless rule
    // set; a content colour (W-7) is data and derives nothing.
    StateRuleInput state{};
    if (!part.content_color.present()) {
        state.table = &theme.structure().state_layers;
        state.text = detail::state_layer_text(floor.recipe(), context.high_contrast);
    }
    if (darkened) {
        const stxlib::Optional<ControlVisualRole> darkened_role = stxlib::Optional<ControlVisualRole>::of(part.family);
        const SurfaceMaterial& dark = unkept_assembly(unkept, rules_.serial(), floor.recipe().material, part.bounds,
                                                      relative, resolution, darkened_role, state);
        return &dark;
    }
    const SurfaceMaterial& assembled = authored_material(unkept, run.kept, rules_.serial(), floor.recipe().material,
                                                         part.bounds, relative, resolution, (*window).metrics(), state);
    return &assembled;
}

// The raster request: the ambient effect's time, then the inputs, the
// expressions that read them, and the transitions over both; the size the
// part is baked and shown at. False when an overlay's band is empty, which
// draws nothing.
bool ThemeEngine::prepare_part_request(const Control& control, const PartPaint& part, PartPaintRun& run) const {
    SurfaceRoot* const window = run.window;
    const CompiledThemeRules::Resolution& resolution = run.decided.resolution;
    PartRasterRequest& request = run.request;
    request.primitive = resolution.primitive;
    request.parameters = resolution.parameters;
    request.target.logical_size = Size{part.bounds.width, part.bounds.height};
    request.target.scale = run.decided.scale;
    request.target.states = part.states;
    request.target.generator = part.generator;
    request.extent = run.decided.extent;
    if (resolution.ambient != nullptr) {
        const double window_area = (*window).client_size().width * (*window).client_size().height;
        const bool everyday = !control.on_ceremonial_surface();
        const bool area_ok = !everyday || run.extent.area() <= maximum_ambient_window_fraction * window_area;
        run.ambient_time = ambient_seconds(*window, run.kept, run.record, *resolution.ambient, area_ok);
    } else if (run.kept != nullptr) {
        stop_ambient(*window, *run.kept, *run.record.value());
    }
    PartInputSources sources{};
    sources.window = window;
    sources.part_origin =
        Point{run.place.window_origin.x + part.bounds.x, run.place.window_origin.y + part.bounds.y};
    sources.states = part.states;
    sources.pointer = detail::SurfaceEngineAccess::pointer(*window);
    sources.record = run.kept;
    sources.time_in_state = run.ambient_time;
    gather_inputs(rules_, resolution.inputs_read, sources, run.inputs);
    for (const InputSlot index : stx::indices<maximum_expression_inputs>()) {
        if (index.value() >= engine_input_count) {
            break;
        }
        request.target.inputs[index.value()] = run.inputs[index];
    }
    evaluate_expressions(resolution, std::span<const double>(run.inputs.data(), run.inputs.size()), part.states,
                         request.parameters);
    const PrimitiveDescriptor& descriptor = (*request.primitive).descriptor();
    run.presented = run_transitions(resolution, run.transitions, &descriptor, request.parameters);
    const PresentedProperties& presented = run.presented;
    // E7r: nothing bakes per frame. Moving animated parameters step through
    // shared keyframes, and an ambient effect's loop frames are shared.
    // Owner C and D (2026-10-22): a running transition, or the pointer,
    // steps its parameter to the nearest of the keyframes.
    const std::uint32_t driven = pointer_driven(resolution, descriptor);
    const bool at_keyframes =
        step_to_keyframes(descriptor, presented.moving_parameters | driven, request.parameters);
    // The parameters whose keyframes are worth baking ahead: those a
    // transition or the pointer can move.
    run.movable = presented.transitioned_parameters | driven;
    // While its scale moves, the part's raster at its own size is shown
    // stretched (form b), so it is shared too: baked when the move starts.
    // A part with generator inputs is shared only when its control says
    // its inputs fix the raster (texture generators, `shareable`), and only
    // at rest: a moving one draws each step into its own raster.
    const bool keyframed = part.generator == nullptr &&
                           (at_keyframes || run.ambient_time.has_value() || presented.scale_moving);
    const bool generated_at_rest =
        part.generator != nullptr && (*part.generator).shareable && !(*part.generator).moving;
    request.shared = run.kept != nullptr && (keyframed || generated_at_rest);
    run.opacity = presented.opacity;
    // A part at opacity 0, or one its primitive draws as nothing (a flat
    // bulge), composites nothing and needs no raster: it only prepares the
    // keyframes of a transition starting from it (a rise from the plane).
    run.invisible = run.opacity <= 0.0 || (*request.primitive).blank(request.parameters);
    // A scaled part at rest is drawn at its scaled size (D5-1), so that its
    // edges stay sharp; one whose scaled raster would not fit, or would
    // break the animated frame budget, is drawn at its own size. While its
    // scale moves, its raster at its own size is stretched over the scaled
    // bounds (E7r form b), so that the move bakes nothing.
    run.shown = scaled_part(part, presented.scale);
    run.stretched = run.shown.bounds != part.bounds && presented.scale_moving;
    // A primitive behind the overlay seam (E9-A, the sheen) bakes its own
    // size, a band of the part's height, and is placed when composited. It
    // follows the part's presentational scale as a face does: at rest it
    // bakes at the scaled size, and while the scale moves its raster at the
    // part's own size is stretched by the same factor (E7r form b).
    run.granted = std::min(presented.scale, granted_scale(part.bounds, part.granted_overflow));
    run.placed =
        (*request.primitive).pointer_overlay(request.parameters, Size{part.bounds.width, part.bounds.height});
    if (run.placed.present()) {
        const double baked_scale = run.stretched || run.shown.bounds == part.bounds ? 1.0 : run.granted;
        const Size baked{((*run.placed.value())).size.width * baked_scale, ((*run.placed.value())).size.height * baked_scale};
        request.target.logical_size = baked;
        request.extent = detail::raster_extent(baked, Insets{}, run.decided.scale.value);
        if (request.extent.width == 0U || request.extent.height == 0U) {
            return false;
        }
    }
    if (run.placed.absent() && run.shown.bounds != part.bounds && !run.stretched) {
        const double scale = run.decided.scale.value;
        const Size shown_size{run.shown.bounds.width, run.shown.bounds.height};
        const DeviceExtent scaled = detail::raster_extent(shown_size, descriptor.outsets, scale);
        const std::uint64_t pixels =
            static_cast<std::uint64_t>(scaled.width) * static_cast<std::uint64_t>(scaled.height);
        const std::uint64_t operations =
            pixels * static_cast<std::uint64_t>(descriptor.cost.per_device_pixel) + descriptor.cost.fixed;
        const bool within = scaled.width > 0U && scaled.height > 0U &&
                            (!detail::animated(descriptor) || operations <= maximum_animated_operations_per_frame);
        if (within) {
            request.target.logical_size = Size{run.shown.bounds.width, run.shown.bounds.height};
            request.extent = scaled;
        } else {
            run.shown = part;
        }
    }
    // The part as drawn moves by its translation (E9.6), within the overflow
    // its scale as shown leaves; its raster is composited at the offset, so
    // that the move bakes nothing. Its hit region and text slot stay put.
    const bool at_own_size = run.shown.bounds == part.bounds;
    run.shown_scale = at_own_size ? 1.0 : run.granted;
    run.moved = granted_translation(part, run.shown_scale, presented.translation);
    run.shown.bounds = moved_by(run.shown.bounds, run.moved);
    return true;
}

// A primitive that draws a theme material borrows the material of its
// recipe role for the part's state (E8-1), with the material fields the
// rules set in place (EC1), the part's own corner radius and the window's
// images, for this paint only. False when the part borrows the overlay
// shadow and its theme casts none, which draws nothing.
// A material made for this paint only (forced high contrast) is assembled
// into the window's one paint slot, and a part that keeps no assembly
// borrows one of the window's unkept assemblies: paint_planned is not
// reentrant, and nothing below reaches another part's paint while they are
// borrowed, so one slot is enough.
bool ThemeEngine::lend_part_material(const Control& control, const PartPaint& part, PartPaintRun& run) const {
    SurfaceRoot* const window = run.window;
    const CompiledThemeRules::Resolution& resolution = run.decided.resolution;
    PartRasterRequest& request = run.request;
    const stxlib::Optional<ControlVisualRole> material_role =
        (*request.primitive).theme_material(request.parameters, part.family);
    if (material_role.present()) {
        const ControlVisualContext context = part_visual_context(control, part.states);
        const ControlVisualRecipe& recipe = control.effective_theme().resolve((*material_role.value()), context);
        request.target.material = &recipe.material;
        bool content_shown = false;
        if ((resolution.materials_authored || part.content_color.present()) && context.high_contrast) {
            // Forced high contrast's material fields, for this paint only.
            detail::ForcedMaterialFields forced{};
            detail::forced_material_fields(resolution.materials, context.surface, context.selected,
                                           high_contrast_palette_of(context), forced);
            MaterialAssemblyContext relative{};
            relative.device_pixel = device_pixel_size(control);
            if (material_fields_read_em(forced.fields)) {
                relative.em = text_role_em(control, resolved_text_role(control, resolution.font));
            }
            run.unkept_material = &detail::SurfaceEngineAccess::paint_material(*window);
            assemble_material(recipe.material, forced.fields, Size{part.bounds.width, part.bounds.height}, relative,
                              *run.unkept_material);
            (*window).metrics().record_engine_material_assembly();
            // A content part shows its colours inside high contrast's frame
            // (W-7, ruling 9).
            UnkeptAssemblies contrast_unkept{detail::SurfaceEngineAccess::unkept_assemblies(*window),
                                             detail::SurfaceEngineAccess::unkept_next(*window), (*window).metrics()};
            content_shown = show_content_in_high_contrast(control, part, run.decided, rules_.serial(),
                                                          contrast_unkept, *run.unkept_material);
            request.target.material = run.unkept_material;
        } else if (resolution.materials_authored && context.dark && detail::derives_dark(control.effective_theme()) &&
                   !part.content_color.present()) {
            // The dark variant (T4 phase 5): the rules' fields in place on
            // the light recipe's material, then the whole darkened by rule,
            // for this paint only.
            ControlVisualContext light_context = context;
            light_context.dark = false;
            const Theme& theme = control.effective_theme();
            const ControlVisualRecipe& light = theme.resolve((*material_role.value()), light_context);
            MaterialAssemblyContext relative{};
            relative.device_pixel = device_pixel_size(control);
            if (material_fields_read_em(resolution.materials)) {
                relative.em = text_role_em(control, resolved_text_role(control, resolution.font));
            }
            if (material_fields_read_current_colour(resolution.materials)) {
                const ResolvedControlRecipe text = theme.resolve(control, part.family, light_context, part.states);
                relative.current_colour = text.recipe().text;
            }
            UnkeptAssemblies unkept{detail::SurfaceEngineAccess::unkept_assemblies(*window), detail::SurfaceEngineAccess::unkept_next(*window),
                                    (*window).metrics()};
            StateRuleInput state{};
            state.table = &theme.structure().state_layers;
            state.text = detail::state_layer_text(light, light_context.high_contrast);
            request.target.material = &unkept_assembly(unkept, rules_.serial(), light.material, part.bounds,
                                                       relative, resolution,
                                                       stxlib::Optional<ControlVisualRole>::of((*material_role.value())),
                                                       state);
        } else if (resolution.materials_authored) {
            // The part's em and text colour, where a field reads them (P8c).
            MaterialAssemblyContext relative{};
            relative.device_pixel = device_pixel_size(control);
            if (material_fields_read_em(resolution.materials)) {
                relative.em = text_role_em(control, resolved_text_role(control, resolution.font));
            }
            // A content colour (W-7) is what currentcolor names in its part.
            if (material_fields_read_current_colour(resolution.materials) && part.content_color.present()) {
                relative.current_colour = *part.content_color.value();
            } else if (material_fields_read_current_colour(resolution.materials)) {
                const Theme& theme = control.effective_theme();
                const ResolvedControlRecipe text = theme.resolve(control, part.family, context, part.states);
                relative.current_colour = text.recipe().text;
            }
            UnkeptAssemblies unkept{detail::SurfaceEngineAccess::unkept_assemblies(*window), detail::SurfaceEngineAccess::unkept_next(*window),
                                    (*window).metrics()};
            StateRuleInput state{};
            if (!part.content_color.present()) {
                state.table = &control.effective_theme().structure().state_layers;
                state.text = detail::state_layer_text(recipe, context.high_contrast);
            }
            request.target.material = &authored_material(unkept, run.kept, rules_.serial(), recipe.material,
                                                         part.bounds, relative, resolution, (*window).metrics(), state);
        }
        // An authored background (owner decision T4-1) stands as the
        // material's only fill, under an important rule's primitive and
        // never in high contrast.
        const bool important = resolution.level >= CascadeLevel::important_user_theme;
        if (authored_background_applies(part) && !important && !context.high_contrast) {
            run.authored_ground = &lent_material(*window, LentMaterial::authored_ground, *request.target.material);
            (*run.authored_ground).fills.assign(1U, MaterialFillLayer::solid(*part.authored_background.value()));
            // The authored ground replaces the theme's face, so the face's
            // own decoration goes with its fills: the overlay image (a well's
            // window light) always, and the rim relief where the ground is
            // not opaque, a scrim or a popup layer over the whole window
            // rather than a well (owner 2026-11-29: opening a drop-down relit
            // the scene, the light and rim drawn on its clear layer).
            (*run.authored_ground).overlay.reset();
            if ((*part.authored_background.value()).alpha < 255U) {
                (*run.authored_ground).rim_relief.reset();
            }
            request.target.material = run.authored_ground;
        }
        // A reflection is omitted under high contrast and under reduced
        // transparency (stage T5, PLAN.md §4.5, T5-Q16), for this paint only.
        const bool reflections_omitted =
            context.high_contrast || (*window).presentation_settings().reduced_transparency;
        if (reflections_omitted && (*request.target.material).reflection.present()) {
            run.unreflected = &lent_material(*window, LentMaterial::unreflected, *request.target.material);
            (*run.unreflected).reflection.reset();
            request.target.material = run.unreflected;
        }
        // A frameless part draws the material's ground alone, without its
        // borders (PartPaint::frame), for this paint only.
        if (part.frame == PartFrame::none) {
            run.ground = &lent_material(*window, LentMaterial::ground, *request.target.material);
            (*run.ground).border.reset();
            (*run.ground).border_edges = MaterialBorderEdges{};
            request.target.material = run.ground;
        }
        request.target.corner_radius = part.corner_radius;
        request.target.images = &(*window).image_resources();
        // A dither gives way before the material does: where the lent
        // material's bake would pass the budget only for its dither, the
        // part is lent it with the strongest dither within the budget, for
        // this paint only, and each step counted
        // (EnginePrimitive::affordable_dither). Lowered last, after every
        // other change to the lent material, which the bake weighs.
        const MaterialDither lent_dither = (*request.target.material).dither;
        if (lent_dither != MaterialDither::none) {
            const MaterialDither affordable =
                (*request.primitive).affordable_dither(request.parameters, request.target);
            if (affordable != lent_dither) {
                run.undithered = &lent_material(*window, LentMaterial::undithered, *request.target.material);
                (*run.undithered).dither = affordable;
                request.target.material = run.undithered;
                const std::uint64_t steps =
                    static_cast<std::uint64_t>(lent_dither) - static_cast<std::uint64_t>(affordable);
                (*window).metrics().record_engine_dither_degradations(steps);
            }
        }
        // A wash gives way next (owner 2026-11-29): a part the material
        // primitive refuses only for a gradient along its length is lent
        // without its fills, which the painter draws under the raster,
        // for this paint only. Weighed after the dither, which the bake of
        // the washless material no longer needs to give up.
        lend_washless(run);
        // The material the rules authored stands for the part (the built-in
        // recipe's face should the bake fail, inspection, the overlay): with a
        // lifted wash that is the whole material, not the washless one lent.
        if (resolution.materials_authored || content_shown) {
            run.resolved_material = run.wash != nullptr ? run.wash : request.target.material;
        }
    }
    // The overlay shadow (E9, GIVEN E1-1) borrows the theme's layers for the
    // part's presentation, as a material of one transparent fill and those
    // shadows at the part's corner radius (its own, else its family
    // recipe's), for this paint only. A theme that casts none draws nothing.
    // Made only for a part that borrows it: a SurfaceMaterial's default
    // fill is a heap allocation, which every other part would pay.
    if ((*request.primitive).lends_overlay_shadow()) {
        const ControlVisualContext context = part_visual_context(control, part.states);
        const Theme& theme = control.effective_theme();
        const std::span<const MaterialShadow> layers = theme.overlay_shadow(context.high_contrast);
        if (layers.empty()) {
            return false;
        }
        const ControlVisualRecipe& recipe = theme.resolve(part.family, context);
        run.overlay.emplace();
        (*run.overlay).fills.assign(1U, MaterialFillLayer::solid(Color::rgba(0, 0, 0, 0)));
        (*run.overlay).shadows.assign(layers.begin(), layers.end());
        (*run.overlay).corner_radius = recipe.material.corner_radius;
        if (part.corner_radius.present()) {
            (*run.overlay).corner_radius = std::max(0.0, *part.corner_radius.value());
        }
        request.target.material = &*run.overlay;
        request.target.images = &(*window).image_resources();
    }
    return true;
}

// A part the material primitive refuses for its bake's effort, whose wash
// the painter can draw apart (engine_primitives::lift_material_wash), is
// lent the washless material where the primitive accepts that, and its
// fills are kept to draw under the raster (paint_lifted_wash), for this
// paint only. Any other part is left as it was lent.
void ThemeEngine::lend_washless(PartPaintRun& run) const {
    PartRasterRequest& request = run.request;
    if (request.primitive == nullptr || request.target.material == nullptr) {
        return;
    }
    if ((*request.primitive).descriptor().name != std::string_view{"material"}) {
        return;
    }
    if ((*request.primitive).accepts(request.parameters, request.target)) {
        return;
    }
    // Lifted into the window's slot, which keeps its vectors from the last
    // paint; a slot left written by a refused lift is simply not lent.
    SurfaceMaterial& washless = detail::SurfaceEngineAccess::run_material(
        *run.window, static_cast<std::size_t>(LentMaterial::washless));
    if (!engine_primitives::lift_material_wash(*request.target.material, washless)) {
        return;
    }
    PrimitiveTarget lifted = request.target;
    lifted.material = &washless;
    if (!(*request.primitive).accepts(request.parameters, lifted)) {
        return;
    }
    run.wash = &lent_material(*run.window, LentMaterial::wash, *request.target.material);
    run.washless = &washless;
    request.target.material = run.washless;
}

// Glass, and a backplane reflection, borrow the backplane image under the
// raster, grown by the margin they read, for this paint only. Their raster
// depends on where it lies, so it is never shared as a keyframe.
void ThemeEngine::borrow_part_backplane(const PartPaint& part, PartPaintRun& run) const {
    SurfaceRoot* const window = run.window;
    PartRasterRequest& request = run.request;
    const PrimitiveDescriptor& descriptor = (*request.primitive).descriptor();
    // A material that reflects the backplane (stage T5, PLAN.md §4.4)
    // reads it under its own box only, so at a margin of 0; like glass, a
    // part in the backplane plane would read itself, so it reads nothing.
    const SurfaceMaterial* const lent = request.target.material;
    const bool reflects_backplane =
        run.primitive_draws && !run.samples_backplane && lent != nullptr && (*lent).reflection.present() &&
        (*(*lent).reflection.value()).source == MaterialReflectionSource::backplane &&
        (*run.place.painted_by).paint_plane() != PaintPlane::backplane;
    if (run.record.present() && reflects_backplane) {
        detail::SurfaceEngineAccess::note_backplane_reader(*window, *run.record.value(), true);
    }
    if (run.samples_backplane) {
        run.margin = (*request.primitive).backplane_margin(request.parameters, run.decided.scale);
    }
    if (reflects_backplane) {
        run.margin.set(0U);
    }
    if (run.margin.absent()) {
        return;
    }
    const Point raster_origin{run.place.window_origin.x + run.shown.bounds.x - descriptor.outsets.left,
                              run.place.window_origin.y + run.shown.bounds.y - descriptor.outsets.top};
    run.backplane = detail::SurfaceEngineAccess::backplane(*window, raster_origin, request.extent, run.decided.scale,
                                                           (*run.margin.value()));
    request.target.backplane = run.backplane.image.get();
    request.target.backplane_column = run.backplane.column;
    request.target.backplane_row = run.backplane.row;
    request.target.backplane_margin = (*run.margin.value());
    request.target.backplane_generation = run.backplane.generation;
    request.target.backplane_origin = run.backplane.origin;
    request.target.reduced_transparency = (*window).presentation_settings().reduced_transparency;
    request.target.corner_radius = part.corner_radius;
    request.shared = false;
}

// The part's raster: its keyframes queued, then baked or taken from its
// record; the built-in recipe where the primitive refuses the part or no
// raster is made.
void ThemeEngine::bake_part(const PartPaint& part, PartPaintRun& run) const {
    SurfaceRoot* const window = run.window;
    const PartRasterRequest& request = run.request;
    // A primitive that refuses the part leaves it to the built-in recipe;
    // a keyed part's refusal is counted when it begins (E8c).
    const bool accepted = (*request.primitive).admits(request.parameters, request.target);
    // Owner A (2026-10-22): a part that can move its parameters has their
    // keyframes queued for idle frames when it first paints and whenever
    // its states change; one it reaches first is baked on demand.
    const bool requeue =
        run.kept != nullptr && !((*run.kept).keyframe_states == stxlib::Optional<AnatomyStateSet>::of(part.states));
    if (accepted && run.movable != 0U && requeue && run.margin.absent()) {
        (*run.kept).keyframe_states.set(part.states);
        queue_keyframes(*window, request, run.movable);
    }
    if (run.invisible) {
        return;
    }
    const bool newly_refused = run.kept == nullptr || !(*run.kept).primitive_refused;
    if (run.kept != nullptr) {
        (*run.kept).primitive_refused = !accepted;
    }
    if (!accepted) {
        if (newly_refused) {
            (*window).metrics().record_engine_primitive_refusal();
        }
        (*window).metrics().record_engine_built_in_fallback();
        run.outcome = PartPaintRun::Outcome::built_in;
        run.tiled_finish = tiled_finish_of(request.target.material, run.record.present());
        return;
    }
    if (run.record.present()) {
        const PartRasterResult drawn = detail::SurfaceEngineAccess::part_raster(*window, *run.record.value(), request);
        run.raster = drawn.raster;
    } else {
        // A part with no record: a raster of its own, for this paint only
        // (assembled from the window's slice references when it slices).
        const PartRasterResult drawn = detail::SurfaceEngineAccess::unkeyed_raster(*window, request);
        run.raster = drawn.raster;
    }
    if (!run.raster) {
        (*window).metrics().record_engine_raster_failure();
        (*window).metrics().record_engine_built_in_fallback();
        run.outcome = PartPaintRun::Outcome::built_in;
        return;
    }
    // Drawing sub-plan 9: the raster is drawn as a pixels item where the
    // picture takes one (draw_part_face). Whether it is solid is its
    // recorded opacity alone: a glass part's raster holds the backplane
    // image it borrowed (borrow_part_backplane) and is solid only when that
    // made every pixel opaque.
    // A face that changed from one discrete state to another cross-fades
    // (form a); its old face is noted once per paint.
    if (run.placed.absent() && run.kept != nullptr) {
        run.fading_from = note_face(*run.kept, run.presented.face, run.raster, part.states);
    }
    run.outcome = PartPaintRun::Outcome::raster;
}

// Draws what the stages decided: the built-in recipe, or the raster as an
// overlay, a cross-fade, stretched or in place. Reads the run only, so it
// may be repeated under several clips (N91).
void ThemeEngine::draw_part_paint(Painter& painter, const Control& control, const PartPaint& part,
                                  const PartPaintRun& run) const {
    if (run.outcome != PartPaintRun::Outcome::built_in && run.placed.present()) {
        const double pointer_x = run.inputs[input_slot(EngineInput::pointer_x)];
        OverlayPlacement placement{};
        placement.face = run.shown.bounds;
        placement.granted = run.shown_scale;
        placement.stretched = run.stretched;
        placement.pointer_x = pointer_x;
        placement.reduced_motion = run.reduced_motion;
        paint_pointer_overlay(painter, control, part, (*run.placed.value()), placement, run.raster, run.opacity);
        return;
    }
    // An overlay (candy's screened window light) is
    // composited over the face inside a group bounded to its lit rectangle,
    // where the face is drawn too (paint_part_overlay); the face is drawn
    // here everywhere else,
    // through an even-odd clip that leaves that rectangle out, so every pixel
    // of the face is drawn once, as a translucent face needs.
    const SurfaceMaterial* const material = run.outcome == PartPaintRun::Outcome::built_in
                                                ? run.resolved_material
                                                : run.request.target.material;
    Rect destination{};
    Rect lit{};
    // Every overlay, whatever its blend: a translucent image drawn normally
    // over its own result doubles its alpha as a screen doubles its light.
    const bool blended = overlay_placement(material, overlay_box(part, run), run.opacity, destination, lit);
    if (!blended) {
        draw_part_face(painter, control, part, run);
        paint_part_overlay(painter, control, part, run);
        return;
    }
    // The outer rectangle reaches past anything a face draws (its outsets
    // and shadows), the inner one is the lit rectangle.
    constexpr double beyond = 4096.0;
    const Rect box = overlay_box(part, run);
    const stx::Array<Point, 8> corners{{
        Point{box.x - beyond, box.y - beyond},
        Point{box.x + box.width + beyond, box.y - beyond},
        Point{box.x + box.width + beyond, box.y + box.height + beyond},
        Point{box.x - beyond, box.y + box.height + beyond},
        Point{lit.x, lit.y},
        Point{lit.x + lit.width, lit.y},
        Point{lit.x + lit.width, lit.y + lit.height},
        Point{lit.x, lit.y + lit.height},
    }};
    const stx::Array<PaintPathVerb, 10> verbs{{PaintPathVerb::move_to, PaintPathVerb::line_to, PaintPathVerb::line_to,
                                               PaintPathVerb::line_to, PaintPathVerb::close, PaintPathVerb::move_to,
                                               PaintPathVerb::line_to, PaintPathVerb::line_to, PaintPathVerb::line_to,
                                               PaintPathVerb::close}};
    painter.save();
    painter.clip_path(PaintPathView{std::span<const PaintPathVerb>(verbs), std::span<const Point>(corners)},
                      PolygonFillRule::even_odd);
    draw_part_face(painter, control, part, run);
    painter.restore();
    paint_part_overlay(painter, control, part, run);
}

// The box the overlay lies in: the part's shown bounds, or, while its scale
// moves (a press or a pop, stretched), those bounds scaled about the part's
// centre as its raster is, so the light follows the face.
Rect ThemeEngine::overlay_box(const PartPaint& part, const PartPaintRun& run) const {
    if (!run.stretched || run.outcome == PartPaintRun::Outcome::built_in) {
        return run.shown.bounds;
    }
    const double granted = std::min(run.presented.scale, granted_scale(part.bounds, part.granted_overflow));
    const Point centre{part.bounds.x + part.bounds.width * 0.5, part.bounds.y + part.bounds.height * 0.5};
    const Rect stretched{centre.x + (part.bounds.x - centre.x) * granted + run.moved.x,
                         centre.y + (part.bounds.y - centre.y) * granted + run.moved.y, part.bounds.width * granted,
                         part.bounds.height * granted};
    return stretched;
}

// The part's face alone, in whichever form the stages decided: the built-in
// recipe (with a refused finish's tiles over it), or the raster, under its
// lifted wash, cross-fading, stretched or in place. Reads the run only, so
// it may be drawn again (paint_part_overlay redraws it under the light).
void ThemeEngine::draw_part_face(Painter& painter, const Control& control, const PartPaint& part,
                                 const PartPaintRun& run) const {
    if (run.outcome == PartPaintRun::Outcome::built_in) {
        paint_built_in(painter, control, run.shown, run.opacity, run.resolved_material);
        if (run.tiled_finish != nullptr) {
            paint_tiled_finish(painter, control, part, run);
        }
        return;
    }
    const std::shared_ptr<const PartRaster>& raster = run.raster;
    // The old face at 1 - t and the new one added at t, in one isolated
    // group at the part's opacity. The two faces have the same extent
    // (fades_between), so while the scale moves (form b) both are stretched
    // over the same rectangle and the fade composes with the pop.
    // The raster covers the part grown by its primitive's outsets; stretched,
    // that rectangle is scaled about the part's centre as its bounds are.
    const Insets outsets = (*run.request.primitive).descriptor().outsets;
    // A lifted wash under the raster, over the part's own box (a stretched
    // part draws it over the box stretched as the raster is, below).
    if (!run.stretched) {
        paint_lifted_wash(painter, run.wash, run.shown.bounds, part.corner_radius, run.opacity);
    }
    Rect stretched_to{};
    if (run.stretched) {
        const Rect covered{part.bounds.x - outsets.left, part.bounds.y - outsets.top,
                           part.bounds.width + outsets.left + outsets.right,
                           part.bounds.height + outsets.top + outsets.bottom};
        const double granted = std::min(run.presented.scale, granted_scale(part.bounds, part.granted_overflow));
        const Point centre{part.bounds.x + part.bounds.width * 0.5, part.bounds.y + part.bounds.height * 0.5};
        stretched_to = Rect{centre.x + (covered.x - centre.x) * granted + run.moved.x,
                            centre.y + (covered.y - centre.y) * granted + run.moved.y, covered.width * granted,
                            covered.height * granted};
        const Rect stretched_box{stretched_to.x + outsets.left * granted, stretched_to.y + outsets.top * granted,
                                 part.bounds.width * granted, part.bounds.height * granted};
        paint_lifted_wash(painter, run.wash, stretched_box, part.corner_radius, run.opacity);
    }
    if (run.fading_from) {
        const double fade = std::clamp((*run.presented.face).current(), 0.0, 1.0);
        const Point origin{run.shown.bounds.x - outsets.left, run.shown.bounds.y - outsets.top};
        const DeviceExtent covered = (*raster).extent();
        const double device_scale = (*raster).scale().value;
        Rect bounds{origin.x, origin.y, static_cast<double>(covered.width) / device_scale,
                    static_cast<double>(covered.height) / device_scale};
        if (run.stretched) {
            bounds = stretched_to;
        }
        PaintGroup whole{};
        whole.bounds = bounds;
        whole.opacity = run.opacity;
        whole.isolated = true;
        PaintGroup added{};
        added.bounds = bounds;
        added.opacity = fade;
        added.composite = PaintGroupComposite::plus;
        // As items where the picture takes them (sub-plans 8 and 9): the two
        // groups and the two faces, with no painter call.
        const detail::DirectPaintTarget target = part_item_target(run.window, control, painter);
        if (target.open() && write_fade_items(*target.writer, target.placement, whole, added, run.fading_from, raster,
                                              bounds, run.stretched, fade)) {
            return;
        }
        painter.begin_group(whole);
        if (run.stretched) {
            painter.draw_part_raster_scaled(run.fading_from, stretched_to, 1.0 - fade);
        } else {
            painter.draw_part_raster(run.fading_from, origin, 1.0 - fade);
        }
        painter.begin_group(added);
        if (run.stretched) {
            painter.draw_part_raster_scaled(raster, stretched_to, 1.0);
        } else {
            painter.draw_part_raster(raster, origin, 1.0);
        }
        painter.end_group();
        painter.end_group();
        return;
    }
    // The face as a pixels item where the picture takes one (sub-plan 9).
    const detail::DirectPaintTarget target = part_item_target(run.window, control, painter);
    const Point origin{run.shown.bounds.x - outsets.left, run.shown.bounds.y - outsets.top};
    if (target.open()) {
        const bool written =
            run.stretched ? detail::emit_part_raster_scaled(*target.writer, target.placement,
                                                            detail::PixelSource::part_raster, raster, stretched_to,
                                                            run.opacity)
                          : detail::emit_part_raster(*target.writer, target.placement, detail::PixelSource::part_raster,
                                                     raster, origin, run.opacity);
        if (written) {
            return;
        }
    }
    if (run.stretched) {
        painter.draw_part_raster_scaled(raster, stretched_to, run.opacity);
    } else {
        painter.draw_part_raster(raster, origin, run.opacity);
    }
}

// The overlay image over the face just drawn (SurfaceMaterial::overlay,
// owner 2026-11-29): one image draw within the part's box, clipped to its
// rounded outline (`part.corner_radius` when the part sets its own, else
// the material's corners), at the part's opacity. The material primitive
// never rasterises it, so it costs the bake nothing. It must not be
// composited over pixels it has already drawn: draw_part_paint may run
// again over its own result (under several clips, or the parts round a
// popup repainted), and a screen over itself adds the light twice, a
// translucent image drawn normally over itself doubles its alpha. So within the lit rectangle the face is drawn inside an
// isolated group, whatever its form (draw_part_face), the light is
// composited over it there, and the group is laid down normally: a repeat
// writes the same pixels, and the scratch image is no larger than the light.
// draw_part_paint draws the face everywhere else, so each pixel of the face
// is drawn once.
void ThemeEngine::paint_part_overlay(Painter& painter, const Control& control, const PartPaint& part,
                                     const PartPaintRun& run) const {
    const SurfaceMaterial* const material = run.outcome == PartPaintRun::Outcome::built_in
                                                ? run.resolved_material
                                                : run.request.target.material;
    const Rect box = overlay_box(part, run);
    Rect destination{};
    Rect lit{};
    if (!overlay_placement(material, box, run.opacity, destination, lit)) {
        return;
    }
    const MaterialOverlay& overlay = *(*material).overlay;
    const double shown = std::min(1.0, run.opacity);
    painter.save();
    const ImageId image = overlay_variant(overlay, control);
    PaintGroup whole{};
    whole.bounds = lit;
    whole.isolated = true;
    painter.begin_group(whole);
    painter.clip_rect(lit);
    draw_part_face(painter, control, part, run);
    clip_to_outline(painter, *material, box, part.corner_radius);
    PaintGroup light{};
    light.bounds = lit;
    light.opacity = shown;
    light.composite = overlay_composite(overlay.blend);
    light.isolated = true;
    painter.begin_group(light);
    painter.draw_image(image, destination, 1.0);
    painter.end_group();
    painter.end_group();
    painter.restore();
}

// Queues every keyframe level of each animated parameter in `movable`,
// nearest the value `request` shows first, with the part's other
// parameters as `request` has them. Blank keyframes (a flat bulge) need
// none.
void ThemeEngine::queue_keyframes(SurfaceRoot& window, const PartRasterRequest& request, std::uint32_t movable) {
    const EnginePrimitive& primitive = *request.primitive;
    const PrimitiveDescriptor& descriptor = primitive.descriptor();
    for (std::size_t index = 0; index < request.parameters.count; ++index) {
        const PrimitiveParameterDeclaration& declared = descriptor.parameters[index];
        if (!declared.animated || (movable & parameter_bit(index)) == 0U) {
            continue;
        }
        const std::size_t shown = nearest_keyframe(declared, request.parameters.values[index].number);
        PartRasterRequest keyframe = request;
        keyframe.shared = true;
        // Outward from the level shown: shown, shown + 1, shown - 1, ...
        for (std::size_t distance = 0U; distance < animated_keyframe_levels; ++distance) {
            for (std::size_t side = 0U; side < 2U; ++side) {
                if (distance == 0U && side == 1U) {
                    continue;
                }
                if (side == 1U && distance > shown) {
                    continue;
                }
                const std::size_t level = side == 0U ? shown + distance : shown - distance;
                if (level >= animated_keyframe_levels) {
                    continue;
                }
                keyframe.parameters.values[index].number = keyframe_value(declared, level);
                if (primitive.blank(keyframe.parameters)) {
                    continue;
                }
                detail::SurfaceEngineAccess::queue_keyframe(window, keyframe);
            }
        }
    }
}

double ThemeEngine::ambient_seconds(SurfaceRoot& window, EnginePartRecord* record,
                                    const stxlib::Optional<PartRecordHandle>& handle, const AmbientEffect& ambient,
                                    bool area_ok) {
    const double pose = std::chrono::duration<double>(ambient.pose).count();
    // A part without a record is drawn statically, at its pose.
    if (record == nullptr || handle.absent()) {
        return pose;
    }
    EnginePartRecord& part = *record;
    part.ambient = true;
    if (!area_ok && !part.ambient_refused) {
        window.metrics().record_engine_ambient_refusal();
    }
    part.ambient_refused = !area_ok;
    if (!area_ok || window.motion_clock().ambient_suppressed()) {
        detail::SurfaceEngineAccess::stop_ambient(window, *handle.value());
        return pose;
    }
    const std::chrono::duration<double> frame(1.0 / ambient.frames_per_second);
    const FrameInterval interval = std::chrono::ceil<FrameInterval>(frame);
    detail::SurfaceEngineAccess::run_ambient(window, *handle.value(), interval);
    // The time in the part's states, wrapped to the period, so the effect
    // cycles, and stepped to the start of its loop frame (E7r), so that each
    // frame's raster is baked once and shown again every period; exact in
    // the clock's ticks.
    const FrameInterval elapsed = window.motion_clock().now() - part.state_entered;
    const FrameInterval forward = elapsed < FrameInterval::zero() ? FrameInterval::zero() : elapsed;
    const FrameInterval within = forward % ambient.period;
    const double frames_in_period = std::ceil(std::chrono::duration<double>(ambient.period).count() *
                                              ambient.frames_per_second);
    const double frames = std::clamp(frames_in_period, 1.0, static_cast<double>(maximum_ambient_loop_frames));
    const FrameInterval::rep frame_ticks = ambient.period.count() / static_cast<FrameInterval::rep>(frames);
    FrameInterval stepped = within;
    if (frame_ticks > 0) {
        stepped = FrameInterval(within.count() / frame_ticks * frame_ticks);
    }
    const double seconds = std::chrono::duration<double>(stepped).count();
    return seconds;
}

void ThemeEngine::stop_ambient(SurfaceRoot& window, EnginePartRecord& record, PartRecordHandle handle) noexcept {
    if (!record.ambient) {
        return;
    }
    record.ambient = false;
    record.ambient_refused = false;
    detail::SurfaceEngineAccess::stop_ambient(window, handle);
}

} // namespace gui_forms

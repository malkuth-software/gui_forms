#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "gui_forms/schema/types/schema_types.hpp"
#include "../../failure/fail_fast.hpp"
#include "primitive_registry_choice.hpp"
#include "../primitives/bulge/bulge_primitives.hpp"
#include "../primitives/lcd/lcd_primitives.hpp"
#include "../primitives/material/material_primitive.hpp"
#include "../primitives/light/glass_primitive.hpp"
#include "../primitives/light/light_map_primitive.hpp"
#include "../primitives/light/sheen_primitive.hpp"
#include "../primitives/material/overlay_shadow_primitive.hpp"
#include "../primitives/relief/relief_primitives.hpp"

#include <stxlib/optional.hpp>
#include <algorithm>
#include <atomic>
#include <exception>
#include <span>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace gui_forms {
namespace {

bool number_in_range(const PrimitiveParameterDeclaration& declaration, double value) noexcept {
    const bool inside = value >= declaration.minimum && value <= declaration.maximum;
    return inside;
}

// Whether `value` is the position of one of the declaration's choices.
bool choice_in_range(const PrimitiveParameterDeclaration& declaration, double value) noexcept {
    if (!std::isfinite(value) || value < 0.0 || std::floor(value) != value) {
        return false;
    }
    const bool inside = value < static_cast<double>(declaration.choices.size());
    return inside;
}

PrimitiveParameterValue default_value(const PrimitiveParameterDeclaration& declaration) noexcept {
    const PrimitiveParameterValue value{declaration.kind, declaration.default_number, declaration.default_colour};
    return value;
}

bool target_in_range(const PrimitiveTarget& target) noexcept {
    const Size size = target.logical_size;
    const double scale = target.scale.value;
    if (!std::isfinite(size.width) || !std::isfinite(size.height) || !std::isfinite(scale)) {
        return false;
    }
    if (size.width <= 0.0 || size.height <= 0.0) {
        return false;
    }
    // A part's box is bounded like its raster, so no kernel loop runs away.
    const double largest = static_cast<double>(maximum_part_raster_side);
    if (size.width > largest || size.height > largest) {
        return false;
    }
    const bool scale_in_range = scale >= minimum_device_scale && scale <= maximum_device_scale;
    return scale_in_range;
}

RegistrationOutcome check_parameters(const PrimitiveDescriptor& descriptor) noexcept {
    const std::span<const PrimitiveParameterDeclaration> parameters = descriptor.parameters;
    if (parameters.size() > maximum_primitive_parameters) {
        return RegistrationOutcome::too_many_parameters;
    }
    for (std::size_t index = 0U; index < parameters.size(); ++index) {
        const PrimitiveParameterDeclaration& declaration = parameters[index];
        if (!is_registered_name(declaration.name)) {
            return RegistrationOutcome::parameter_name_not_snake_case;
        }
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (parameters[earlier].name == declaration.name) {
                return RegistrationOutcome::duplicate_parameter_name;
            }
        }
        if (declaration.kind == PrimitiveParameterKind::choice) {
            if (declaration.choices.empty()) {
                return RegistrationOutcome::choices_invalid;
            }
            for (std::size_t choice = 0U; choice < declaration.choices.size(); ++choice) {
                if (!is_registered_name(declaration.choices[choice])) {
                    return RegistrationOutcome::choices_invalid;
                }
                for (std::size_t earlier = 0U; earlier < choice; ++earlier) {
                    if (declaration.choices[earlier] == declaration.choices[choice]) {
                        return RegistrationOutcome::choices_invalid;
                    }
                }
            }
            if (!choice_in_range(declaration, declaration.default_number)) {
                return RegistrationOutcome::default_out_of_range;
            }
            continue;
        }
        if (declaration.kind != PrimitiveParameterKind::number) {
            continue;
        }
        const bool finite = std::isfinite(declaration.minimum) && std::isfinite(declaration.maximum);
        if (!finite || declaration.minimum > declaration.maximum) {
            return RegistrationOutcome::parameter_range_invalid;
        }
        if (!number_in_range(declaration, declaration.default_number)) {
            return RegistrationOutcome::default_out_of_range;
        }
    }
    return RegistrationOutcome::registered;
}

RegistrationOutcome check_descriptor(const PrimitiveDescriptor& descriptor) noexcept {
    if (!is_registered_name(descriptor.name)) {
        return RegistrationOutcome::name_not_snake_case;
    }
    if (descriptor.roles.empty()) {
        return RegistrationOutcome::no_roles;
    }
    for (const PartRole role : descriptor.roles) {
        if (static_cast<std::size_t>(role) >= part_role_count) {
            return RegistrationOutcome::role_out_of_range;
        }
    }
    for (const AnatomyState state : descriptor.states_read) {
        if (static_cast<std::size_t>(state) >= anatomy_state_count) {
            return RegistrationOutcome::state_out_of_range;
        }
    }
    for (const EngineInput input : descriptor.inputs_read) {
        if (static_cast<std::size_t>(input) >= engine_input_count) {
            return RegistrationOutcome::input_out_of_range;
        }
    }
    if (current_engine_version < descriptor.introduced) {
        return RegistrationOutcome::introduced_after_engine;
    }
    if (descriptor.prepared_values > maximum_prepared_values) {
        return RegistrationOutcome::too_many_prepared_values;
    }
    const RegistrationOutcome parameters = check_parameters(descriptor);
    return parameters;
}

// The first-party primitives. Static storage: they outlive every registry
// that borrows them.
const engine_primitives::BulgePrimitive bulge_primitive{};
const engine_primitives::DitheredBulgePrimitive dithered_bulge_primitive{};
const engine_primitives::DitheredPlatePrimitive dithered_plate_primitive{};
const engine_primitives::PillPlatePrimitive pill_plate_primitive{};
const engine_primitives::GoldPlatePrimitive gold_plate_primitive{};
const engine_primitives::InsetWellPrimitive inset_well_primitive{};
const engine_primitives::EtchedDividerPrimitive etched_divider_primitive{};
const engine_primitives::SeamPrimitive seam_primitive{};
const engine_primitives::GripPrimitive grip_primitive{};
const engine_primitives::MaterialPrimitive material_primitive{};
const engine_primitives::OverlayShadowPrimitive overlay_shadow_primitive{};
const engine_primitives::SheenPrimitive sheen_primitive{};
const engine_primitives::GlassPrimitive glass_primitive{};
const engine_primitives::LightMapPrimitive light_map_primitive{};
const engine_primitives::LcdFilmPrimitive lcd_film_primitive{};
const engine_primitives::LcdInkPrimitive lcd_ink_primitive{};
const engine_primitives::LcdGlassPrimitive lcd_glass_primitive{};
const engine_primitives::LcdNeedlePrimitive lcd_needle_primitive{};

PrimitiveRegistry make_builtin_registry() {
    const EnginePrimitive* const first_party[] = {
        &bulge_primitive,       &dithered_bulge_primitive, &pill_plate_primitive, &gold_plate_primitive,
        &inset_well_primitive,  &etched_divider_primitive, &seam_primitive,       &grip_primitive,
        &material_primitive,    &overlay_shadow_primitive, &sheen_primitive,        &glass_primitive,
        &light_map_primitive,   &lcd_film_primitive,       &lcd_ink_primitive,    &lcd_glass_primitive,
        &lcd_needle_primitive,  &dithered_plate_primitive,
    };
    PrimitiveRegistry registry{};
    for (const EnginePrimitive* const primitive : first_party) {
        const RegistrationOutcome outcome = registry.register_primitive(*primitive);
        // A first-party descriptor that fails its own checks is a defect of
        // this build, not a runtime condition.
        if (outcome != RegistrationOutcome::registered) {
            detail::fail_fast("engine.primitive_registry", "a first-party primitive failed its own descriptor checks");
        }
    }
    return registry;
}

// The target's states that the descriptor declares it reads; a change to any
// other state never makes a preparation stale.
AnatomyStateSet read_states_of(const PrimitiveDescriptor& descriptor, const PrimitiveTarget& target) noexcept {
    AnatomyStateSet read{};
    for (const AnatomyState state : descriptor.states_read) {
        if (target.states.contains(state)) {
            read.insert(state);
        }
    }
    return read;
}

// Whether `preparation` was derived by `primitive` for this target and these
// parameters. Animated parameters are not compared. `parameters` has
// already been validated against the descriptor.
bool preparation_matches(const EnginePrimitive& primitive, const PrimitiveParameterBlock& parameters,
                         const PrimitiveTarget& target, const PrimitivePreparation& preparation) noexcept {
    const PrimitiveDescriptor& descriptor = primitive.descriptor();
    if (preparation.primitive != &primitive) {
        return false;
    }
    if (preparation.count != descriptor.prepared_values) {
        return false;
    }
    if (!(preparation.logical_size == target.logical_size)) {
        return false;
    }
    if (!(preparation.scale == target.scale)) {
        return false;
    }
    if (!(preparation.states_read == read_states_of(descriptor, target))) {
        return false;
    }
    if (preparation.parameters.count != parameters.count) {
        return false;
    }
    for (std::size_t index = 0U; index < parameters.count; ++index) {
        if (descriptor.parameters[index].animated) {
            continue;
        }
        if (!(preparation.parameters.values[index] == parameters.values[index])) {
            return false;
        }
    }
    return true;
}

} // namespace

PrimitiveParameterBlock default_parameters(const PrimitiveDescriptor& descriptor) noexcept {
    PrimitiveParameterBlock block{};
    const std::size_t count = std::min(descriptor.parameters.size(), maximum_primitive_parameters);
    for (std::size_t index = 0U; index < count; ++index) {
        block.values[index] = default_value(descriptor.parameters[index]);
    }
    block.count = count;
    return block;
}

ParameterValidation validate_parameters(const PrimitiveDescriptor& descriptor,
                                        const PrimitiveParameterBlock& block) noexcept {
    if (block.count != descriptor.parameters.size() || block.count > maximum_primitive_parameters) {
        return ParameterValidation{ParameterDefect::wrong_count, 0U};
    }
    for (std::size_t index = 0U; index < block.count; ++index) {
        const PrimitiveParameterDeclaration& declaration = descriptor.parameters[index];
        const PrimitiveParameterValue& value = block.values[index];
        if (value.kind != declaration.kind) {
            return ParameterValidation{ParameterDefect::wrong_kind, index};
        }
        if (declaration.kind == PrimitiveParameterKind::choice) {
            if (!choice_in_range(declaration, value.number)) {
                return ParameterValidation{ParameterDefect::out_of_range, index};
            }
            continue;
        }
        if (declaration.kind != PrimitiveParameterKind::number) {
            continue;
        }
        if (!std::isfinite(value.number)) {
            return ParameterValidation{ParameterDefect::not_finite, index};
        }
        if (!number_in_range(declaration, value.number)) {
            return ParameterValidation{ParameterDefect::out_of_range, index};
        }
    }
    return ParameterValidation{};
}

stxlib::Optional<PrimitiveParameterIndex> find_parameter(const PrimitiveDescriptor& descriptor,
                                                         std::string_view name) noexcept {
    for (const PrimitiveParameterIndex index : PrimitiveParameterIndices(descriptor.parameters.size())) {
        if (descriptor.parameters[index.value()].name == name) {
            return stxlib::Optional<PrimitiveParameterIndex>::of(index);
        }
    }
    return stxlib::Optional<PrimitiveParameterIndex>::none();
}

stxlib::Optional<PrimitiveParameterIndex> parameter_at(const PrimitiveDescriptor& descriptor,
                                                       std::uint64_t position) noexcept {
    if (position >= descriptor.parameters.size() || position >= maximum_primitive_parameters) {
        return stxlib::Optional<PrimitiveParameterIndex>::none();
    }
    return stxlib::Optional<PrimitiveParameterIndex>::of(PrimitiveParameterIndex(static_cast<std::uint8_t>(position)));
}

ParameterAssignment set_number_parameter(PrimitiveParameterBlock& block, const PrimitiveDescriptor& descriptor,
                                         std::string_view name, double value) noexcept {
    const stxlib::Optional<PrimitiveParameterIndex> index = find_parameter(descriptor, name);
    if (index.absent() || (*index.value()).value() >= block.count) {
        return ParameterAssignment::unknown_name;
    }
    const PrimitiveParameterDeclaration& declaration = descriptor.parameters[(*index.value()).value()];
    if (declaration.kind != PrimitiveParameterKind::number) {
        return ParameterAssignment::wrong_kind;
    }
    if (!std::isfinite(value)) {
        return ParameterAssignment::not_finite;
    }
    if (!number_in_range(declaration, value)) {
        return ParameterAssignment::out_of_range;
    }
    block[(*index.value())].number = value;
    return ParameterAssignment::assigned;
}

ParameterAssignment set_colour_parameter(PrimitiveParameterBlock& block, const PrimitiveDescriptor& descriptor,
                                         std::string_view name, Color value) noexcept {
    const stxlib::Optional<PrimitiveParameterIndex> index = find_parameter(descriptor, name);
    if (index.absent() || (*index.value()).value() >= block.count) {
        return ParameterAssignment::unknown_name;
    }
    const PrimitiveParameterDeclaration& declaration = descriptor.parameters[(*index.value()).value()];
    if (declaration.kind != PrimitiveParameterKind::colour) {
        return ParameterAssignment::wrong_kind;
    }
    block[(*index.value())].colour = value;
    return ParameterAssignment::assigned;
}

stxlib::Optional<std::size_t> find_choice(const PrimitiveParameterDeclaration& declaration,
                                       std::string_view choice) noexcept {
    for (std::size_t index = 0U; index < declaration.choices.size(); ++index) {
        if (declaration.choices[index] == choice) {
            return stxlib::Optional<std::size_t>::of(index);
        }
    }
    return stxlib::Optional<std::size_t>::none();
}

ParameterAssignment set_choice_parameter(PrimitiveParameterBlock& block, const PrimitiveDescriptor& descriptor,
                                         std::string_view name, std::string_view choice) noexcept {
    const stxlib::Optional<PrimitiveParameterIndex> index = find_parameter(descriptor, name);
    if (index.absent() || (*index.value()).value() >= block.count) {
        return ParameterAssignment::unknown_name;
    }
    const PrimitiveParameterDeclaration& declaration = descriptor.parameters[(*index.value()).value()];
    if (declaration.kind != PrimitiveParameterKind::choice) {
        return ParameterAssignment::wrong_kind;
    }
    const stxlib::Optional<std::size_t> position = find_choice(declaration, choice);
    if (position.absent()) {
        return ParameterAssignment::out_of_range;
    }
    block[(*index.value())].number = static_cast<double>((*position.value()));
    return ParameterAssignment::assigned;
}

PartShape EnginePrimitive::shape(const PrimitiveParameterBlock&) const noexcept {
    const PartShape rectangle{};
    return rectangle;
}

Insets EnginePrimitive::content_insets(const PrimitiveParameterBlock&, Size, DeviceScale, double) const noexcept {
    const Insets none{};
    return none;
}

bool EnginePrimitive::blank(const PrimitiveParameterBlock&) const noexcept {
    return false;
}

stxlib::Optional<ControlVisualRole> EnginePrimitive::theme_material(const PrimitiveParameterBlock&,
                                                                 ControlVisualRole) const noexcept {
    return stxlib::Optional<ControlVisualRole>::none();
}

bool EnginePrimitive::lends_overlay_shadow() const noexcept {
    return false;
}

stxlib::Optional<PointerOverlay> EnginePrimitive::pointer_overlay(const PrimitiveParameterBlock&, Size) const noexcept {
    return stxlib::Optional<PointerOverlay>::none();
}

stxlib::Optional<std::uint32_t> EnginePrimitive::backplane_margin(const PrimitiveParameterBlock&,
                                                               DeviceScale) const noexcept {
    return stxlib::Optional<std::uint32_t>::none();
}

std::size_t EnginePrimitive::image_variants(const PrimitiveParameterBlock&, const PrimitiveTarget&,
                                            std::span<ImageVariantRequest>) const noexcept {
    return 0U;
}

bool EnginePrimitive::accepts(const PrimitiveParameterBlock&, const PrimitiveTarget&) const noexcept {
    return true;
}

bool EnginePrimitive::admits(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target) const noexcept {
    if (!target_in_range(target)) {
        return false;
    }
    if (!accepts(parameters, target)) {
        return false;
    }
    // The box that is baked: a part assembled from slices bakes only its
    // reference (EnginePartTable::draw), whose own rasterize asks admits
    // of the reference again; any other part is baked whole.
    const PrimitiveDescriptor& described = descriptor();
    const double scale = target.scale.value;
    const Insets outsets = described.outsets;
    const DeviceExtent extent{
        gui_forms::detail::saturating_cast<std::uint32_t>(
            std::ceil((target.logical_size.width + outsets.left + outsets.right) * scale)),
        gui_forms::detail::saturating_cast<std::uint32_t>(
            std::ceil((target.logical_size.height + outsets.top + outsets.bottom) * scale))};
    Size baked = target.logical_size;
    const PrimitiveSlicePlan plan = slice_plan(parameters, target, extent);
    const bool sliced = plan.slices && (plan.across.outcome == SliceAxisOutcome::sliced ||
                                        plan.down.outcome == SliceAxisOutcome::sliced);
    if (sliced) {
        PrimitiveTarget reference = target;
        reference.logical_size = plan.reference_size;
        if (!target_in_range(reference)) {
            return false;
        }
        baked = plan.reference_size;
    }
    // In range, each side is at most maximum_part_raster_side units at a
    // scale of at most maximum_device_scale, so the pixel count and its
    // product with a 32-bit cost fit 64 bits.
    const PrimitiveCost& cost = described.cost;
    const std::uint64_t width = gui_forms::detail::saturating_cast<std::uint64_t>(std::ceil(baked.width * scale));
    const std::uint64_t height = gui_forms::detail::saturating_cast<std::uint64_t>(std::ceil(baked.height * scale));
    const std::uint64_t operations = width * height * cost.per_device_pixel + cost.fixed;
    const bool bounded = operations <= maximum_bake_operations;
    return bounded;
}

MaterialDither EnginePrimitive::affordable_dither(const PrimitiveParameterBlock&,
                                                  const PrimitiveTarget& target) const noexcept {
    if (target.material == nullptr) {
        return MaterialDither::none;
    }
    return (*target.material).dither;
}

PrimitiveSlicePlan EnginePrimitive::slice_plan(const PrimitiveParameterBlock&, const PrimitiveTarget&,
                                               DeviceExtent) const noexcept {
    const PrimitiveSlicePlan whole{};
    return whole;
}

PreparationOutcome EnginePrimitive::prepare(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                                            PrimitivePreparation& preparation) const noexcept {
    const PrimitiveDescriptor& described = descriptor();
    if (!target_in_range(target)) {
        return PreparationOutcome::invalid_target;
    }
    const ParameterValidation validation = validate_parameters(described, parameters);
    if (validation.defect != ParameterDefect::none) {
        return PreparationOutcome::invalid_parameters;
    }
    // Derive into a local record and publish it whole, so that the caller's
    // preparation is never seen half written.
    PrimitivePreparation prepared{};
    prepared.primitive = this;
    prepared.logical_size = target.logical_size;
    prepared.scale = target.scale;
    prepared.states_read = read_states_of(described, target);
    prepared.parameters = parameters;
    prepared.count = described.prepared_values;
    const std::span<double> values(prepared.values.data(), prepared.count);
    derive(parameters, target, values);
    preparation = prepared;
    return PreparationOutcome::prepared;
}

RasterOutcome EnginePrimitive::rasterize(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                                         const PrimitivePreparation& preparation,
                                         const PartRasterView& destination) const noexcept {
    if (validate_raster_view(destination) != RasterViewDefect::none) {
        return RasterOutcome::invalid_view;
    }
    if (!target_in_range(target)) {
        return RasterOutcome::invalid_target;
    }
    const ParameterValidation validation = validate_parameters(descriptor(), parameters);
    if (validation.defect != ParameterDefect::none) {
        return RasterOutcome::invalid_parameters;
    }
    if (!preparation_matches(*this, parameters, target, preparation)) {
        return RasterOutcome::stale_preparation;
    }
    if (!admits(parameters, target)) {
        return RasterOutcome::invalid_target;
    }
    if (destination.extent.width == 0U || destination.extent.height == 0U) {
        return RasterOutcome::empty;
    }
    const std::span<const double> prepared(preparation.values.data(), preparation.count);
    const FillOutcome filled = fill(parameters, target, prepared, destination);
    return filled == FillOutcome::drawn ? RasterOutcome::painted : RasterOutcome::painted_without_storage;
}

const char* registration_outcome_name(RegistrationOutcome outcome) noexcept {
    switch (outcome) {
    case RegistrationOutcome::registered: return "registered";
    case RegistrationOutcome::registry_full: return "registry_full";
    case RegistrationOutcome::name_not_snake_case: return "name_not_snake_case";
    case RegistrationOutcome::duplicate_name: return "duplicate_name";
    case RegistrationOutcome::no_roles: return "no_roles";
    case RegistrationOutcome::role_out_of_range: return "role_out_of_range";
    case RegistrationOutcome::state_out_of_range: return "state_out_of_range";
    case RegistrationOutcome::too_many_parameters: return "too_many_parameters";
    case RegistrationOutcome::parameter_name_not_snake_case: return "parameter_name_not_snake_case";
    case RegistrationOutcome::duplicate_parameter_name: return "duplicate_parameter_name";
    case RegistrationOutcome::parameter_range_invalid: return "parameter_range_invalid";
    case RegistrationOutcome::default_out_of_range: return "default_out_of_range";
    case RegistrationOutcome::introduced_after_engine: return "introduced_after_engine";
    case RegistrationOutcome::too_many_prepared_values: return "too_many_prepared_values";
    case RegistrationOutcome::input_out_of_range: return "input_out_of_range";
    case RegistrationOutcome::choices_invalid: return "choices_invalid";
    }
    return "unknown";
}

RegistrationOutcome PrimitiveRegistry::register_primitive(const EnginePrimitive& primitive) noexcept {
    const PrimitiveDescriptor& descriptor = primitive.descriptor();
    const RegistrationOutcome checked = check_descriptor(descriptor);
    if (checked != RegistrationOutcome::registered) {
        return checked;
    }
    if (find(descriptor.name) != nullptr) {
        return RegistrationOutcome::duplicate_name;
    }
    if (count_ == maximum_registered_primitives) {
        return RegistrationOutcome::registry_full;
    }
    entries_[count_] = &primitive;
    count_ = count_ + 1U;
    return RegistrationOutcome::registered;
}

const EnginePrimitive* PrimitiveRegistry::find(std::string_view name) const noexcept {
    for (std::size_t index = 0U; index < count_; ++index) {
        const EnginePrimitive* const entry = entries_[index];
        if ((*entry).descriptor().name == name) {
            return entry;
        }
    }
    return nullptr;
}

std::span<const EnginePrimitive* const> PrimitiveRegistry::primitives() const noexcept {
    const std::span<const EnginePrimitive* const> live(entries_.data(), count_);
    return live;
}

const PrimitiveRegistry& builtin_primitive_registry() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static const detail::ProcessStatic<const PrimitiveRegistry> registry{&make_builtin_registry};
    return registry.get();
}

namespace {

// holds_builtin_primitives' comparison, which may build the built-in
// registry on first use.
bool holds_builtins(const PrimitiveRegistry& registry) {
    const std::span<const EnginePrimitive* const> builtin = builtin_primitive_registry().primitives();
    const std::span<const EnginePrimitive* const> held = registry.primitives();
    if (held.size() < builtin.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < builtin.size(); ++index) {
        if (held[index] != builtin[index]) {
            return false;
        }
    }
    return true;
}

// The process's installed registry (install_primitive_registry), owned by
// its installer; null while none is installed.
std::atomic<const PrimitiveRegistry*> installed_primitives{nullptr};

} // namespace

bool holds_builtin_primitives(const PrimitiveRegistry& registry) noexcept {
    try {
        const bool holds = holds_builtins(registry);
        return holds;
    } catch (const std::exception& error) {
        detail::fail_fast("theme.primitives", error.what());
    }
}

void install_primitive_registry(const PrimitiveRegistry* const registry) noexcept {
    if (registry != nullptr && !holds_builtin_primitives(*registry)) {
        detail::fail_fast("theme.primitives", "an installed primitive registry must start from the built-in ones");
    }
    installed_primitives.store(registry, std::memory_order_release);
}

const PrimitiveRegistry* installed_primitive_registry() noexcept {
    const PrimitiveRegistry* const registry = installed_primitives.load(std::memory_order_acquire);
    return registry;
}

namespace detail {

const PrimitiveRegistry& chosen_primitive_registry(const PrimitiveRegistry* const given) {
    if (given == nullptr) {
        return builtin_primitive_registry();
    }
    if (!holds_builtin_primitives(*given)) {
        fail_fast("theme.primitives", "a program's primitive registry must start from the built-in ones");
    }
    return *given;
}

const PrimitiveRegistry& sheet_primitive_registry(const PrimitiveRegistry& theme_registry) {
    const PrimitiveRegistry& builtin = builtin_primitive_registry();
    if (&theme_registry != &builtin) {
        return theme_registry;
    }
    const PrimitiveRegistry& chosen = chosen_primitive_registry(installed_primitive_registry());
    return chosen;
}

} // namespace detail

} // namespace gui_forms

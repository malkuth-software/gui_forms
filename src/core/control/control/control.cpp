#include "../../collections/vector.hpp"
#include "gui_forms/detail/environment.hpp"
#include "../../allocation/process_scope/process_lock.hpp"
#include "../../collections/array.hpp"
#include "../../anatomy/field_tables.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/binding/property_spec/property_spec.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "stxlib/math.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/component/failures/component_failures.hpp"

#include "gui_forms/binding.hpp"
#include "gui_forms/binding/value/property_collection_value/property_collection_value.hpp"
#include "gui_forms/binding/property_link/property_link.hpp"
#include "gui_forms/detail/bound_member_function.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/typography/app_fonts/app_fonts.hpp"
#include "gui_forms/window.hpp"
#include "../../control_language/composite_definition/composite_look.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "control_tree_access.hpp"
#include "gui_forms/engine/recording/recording_services.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "control_tree_walk.hpp"
#include "../active_border/control_active_border.hpp"
#include "../../surface_root/access/surface_mouse_rule_access.hpp"
#include "../../surface_root/access/surface_tree_access.hpp"
#include "inline_restyle.hpp"
#include "../../engine/theme_compiler/control_inline_style.hpp"
#include "../../theme/theme_bake/inline_style_bake.hpp"
#include "style_epoch.hpp"
#include "../../theme_language/diagnostics/theme_diagnostics.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/stock_anatomies/stock_anatomies.hpp"
#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"
#include "gui_forms/theme/theme_overrides/theme_overrides.hpp"
#include "gui_forms/resources/application_resources/application_resources.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "control_ic_checks.hpp"
#include "../../failure/fail_fast.hpp"
#include "arrangement_answers.hpp"
#include "../../engine/primitive_registry/primitive_registry_choice.hpp"
#include "../../theme/theme/theme_access.hpp"
#include "../../theme/theme_compiler/theme_source_record.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/control/product/resolved_product.hpp"

#include <stxlib/inline_vector.hpp>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <functional>
#include <source_location>
#include <map>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>

#include "gui_forms/detail/process_static.hpp"
#include "../../diagnostics/stack_text/stack_text.hpp"
#include <stxlib/threads.hpp>
#include <stxlib/tracing_marks.hpp>

namespace gui_forms {

namespace {

// A debugging aid behind GUI_FORMS_TRACE_DISPOSE=1 in a debug build: each
// control's dispose records its stack, and the DisposedError a later
// mutation raises names the control, that stack and the mutating one.
// Release and high-integrity builds trace nothing (a high-integrity build
// reads no environment variable, cmake/HighIntegrity.cmake).
bool dispose_trace_requested() noexcept {
#if defined(NDEBUG) || defined(GUI_FORMS_HIGH_INTEGRITY)
    return false;
#else
    const char* const value = gui_forms::detail::environment_value("GUI_FORMS_TRACE_DISPOSE");
    const bool requested = value != nullptr && value[0] != '\0' && !(value[0] == '0' && value[1] == '\0');
    return requested;
#endif
}

bool dispose_trace_on() noexcept {
    static const bool on = dispose_trace_requested();
    return on;
}

struct DisposeTraceTable final {
    stxlib::Mutex mutex{};
    std::unordered_map<std::uint64_t, std::string> stacks{};
};

// The traces kept: the most recent disposals, cleared when full.
constexpr std::size_t maximum_dispose_traces = 4096U;

DisposeTraceTable& dispose_traces() noexcept {
    // Never destroyed: a control disposed as the process exits finds it.
    static detail::ProcessStatic<DisposeTraceTable> table{};
    return table.get();
}

void record_dispose_stack(const std::uint64_t runtime_id) {
    std::string stack = detail::current_stack_text();
    DisposeTraceTable& table = dispose_traces();
    const gui_forms::detail::ProcessLock lock(table.mutex);
    if (table.stacks.size() >= maximum_dispose_traces) {
        table.stacks.clear();
    }
    table.stacks[runtime_id] = std::move(stack);
}

std::string disposed_message(const Control& control) {
    std::string message = "GUI.Forms cannot mutate a disposed control";
    if (!dispose_trace_on()) {
        return message;
    }
    message += " (";
    message += control.stable_id().value();
    message += ")\ndisposed at:\n";
    {
        DisposeTraceTable& table = dispose_traces();
        const gui_forms::detail::ProcessLock lock(table.mutex);
        const std::unordered_map<std::uint64_t, std::string>::const_iterator found =
            table.stacks.find(control.runtime_id().value);
        message += found == table.stacks.end() ? std::string("  (not recorded: disposing, or traced out)\n")
                                               : (*found).second;
    }
    message += "mutated at:\n";
    message += detail::current_stack_text();
    return message;
}

} // namespace
namespace ic = detail::ic::control;

namespace {

// Every content region of `control`'s subtree folded (redraw_all), as the
// union of their folded kinds, in pre-order, walked in fixed storage (the
// depth rule): folding a region's pending items changes no child list.
Dirty fold_subtree_regions(Control& control) noexcept {
    Dirty folded = Dirty::none;
    detail::SubtreeWalk walk(control);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        folded |= (*current).fold_content_regions();
    }
    return folded;
}

[[nodiscard]] Rect owner_decoration_box(
    const OwnerDecorationRecipe& decoration, Rect owner) noexcept {
    // set_owned_decorations admitted exactly one offset on each axis.
    const double from_right = owner.width - decoration.right.value_or(0.0) - decoration.size.width;
    const double from_bottom = owner.height - decoration.bottom.value_or(0.0) - decoration.size.height;
    const double x = decoration.left.value_or(from_right);
    const double y = decoration.top.value_or(from_bottom);
    return {x, y, decoration.size.width, decoration.size.height};
}

[[nodiscard]] Point rotate_owner_decoration_point(
    Point point, Rect box, double degrees) noexcept {
    // STXlib's deterministic sine and cosine, exact at quarter turns.
    double sine = 0.0;
    double cosine = 0.0;
    stxlib::math::sincosd(degrees, sine, cosine);
    const Point center{box.x + box.width * 0.5, box.y + box.height * 0.5};
    const double x = point.x - center.x;
    const double y = point.y - center.y;
    return {center.x + x * cosine - y * sine,
            center.y + x * sine + y * cosine};
}

[[nodiscard]] Rect owner_decoration_visual_bounds(
    const OwnerDecorationRecipe& decoration, Rect owner) noexcept {
    const Rect box = owner_decoration_box(decoration, owner);
    // An unrotated decoration is its box: no sine or cosine per decoration
    // on every damage computation (audit B9).
    if (decoration.rotation_degrees == 0.0) {
        return box;
    }
    const Point corners[]{
        rotate_owner_decoration_point({box.x, box.y}, box,
                                      decoration.rotation_degrees),
        rotate_owner_decoration_point({box.x + box.width, box.y}, box,
                                      decoration.rotation_degrees),
        rotate_owner_decoration_point(
            {box.x + box.width, box.y + box.height}, box,
            decoration.rotation_degrees),
        rotate_owner_decoration_point({box.x, box.y + box.height}, box,
                                      decoration.rotation_degrees),
    };
    double minimum_x = corners[0].x;
    double maximum_x = corners[0].x;
    double minimum_y = corners[0].y;
    double maximum_y = corners[0].y;
    for (std::size_t index = 1U; index < 4U; ++index) {
        minimum_x = std::min(minimum_x, corners[index].x);
        maximum_x = std::max(maximum_x, corners[index].x);
        minimum_y = std::min(minimum_y, corners[index].y);
        maximum_y = std::max(maximum_y, corners[index].y);
    }
    return {minimum_x, minimum_y,
            maximum_x - minimum_x, maximum_y - minimum_y};
}

void draw_owner_decoration_edge(
    Painter& painter, Point from, Point to, const MaterialBorder& border,
    Rect box, double rotation_degrees) {
    painter.draw_line(
        rotate_owner_decoration_point(from, box, rotation_degrees),
        rotate_owner_decoration_point(to, box, rotation_degrees),
        border.color, border.width);
}

[[nodiscard]] constexpr bool valid_bounds_specified(
    BoundsSpecified value) noexcept {
    return (static_cast<std::uint8_t>(value) &
            ~static_cast<std::uint8_t>(BoundsSpecified::all)) == 0U;
}

[[nodiscard]] constexpr bool valid_child_skip(
    GetChildAtPointSkip value) noexcept {
    constexpr std::uint8_t all =
        static_cast<std::uint8_t>(GetChildAtPointSkip::invisible) |
        static_cast<std::uint8_t>(GetChildAtPointSkip::disabled) |
        static_cast<std::uint8_t>(GetChildAtPointSkip::transparent);
    return (static_cast<std::uint8_t>(value) & ~all) == 0U;
}

[[nodiscard]] constexpr bool valid_binding_value_kind(
    BindingValueKind value) noexcept {
    return value == BindingValueKind::null ||
        value == BindingValueKind::boolean ||
        value == BindingValueKind::signed_integer ||
        value == BindingValueKind::unsigned_integer ||
        value == BindingValueKind::number ||
        value == BindingValueKind::text ||
        value == BindingValueKind::point ||
        value == BindingValueKind::size ||
        value == BindingValueKind::rectangle ||
        value == BindingValueKind::insets ||
        value == BindingValueKind::color ||
        value == BindingValueKind::font ||
        value == BindingValueKind::image ||
        value == BindingValueKind::enumeration ||
        value == BindingValueKind::object ||
        value == BindingValueKind::collection;
}

constexpr stx::Array<PropertyEnumChoiceSpec, 6U> dock_style_property_enum_impl_choices{{
    {"none", 0}, {"top", 1}, {"bottom", 2}, {"left", 3}, {"right", 4}, {"fill", 5},
}};
constexpr PropertyEnumerationSpec dock_style_property_enum_impl_spec{
    "dock_style", dock_style_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource dock_style_property_enum_impl = &property_enumeration<dock_style_property_enum_impl_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 5U> self_alignment_property_enum_impl_choices{{
    {"automatic", 0}, {"start", 1}, {"center", 2}, {"end", 3}, {"stretch", 4},
}};
constexpr PropertyEnumerationSpec self_alignment_property_enum_impl_spec{
    "self_alignment", self_alignment_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource self_alignment_property_enum_impl = &property_enumeration<self_alignment_property_enum_impl_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 5U> anchor_styles_property_enum_impl_choices{{
    {"none", 0}, {"top", 1}, {"bottom", 2}, {"left", 4}, {"right", 8},
}};
constexpr PropertyEnumerationSpec anchor_styles_property_enum_impl_spec{
    "anchor_styles", anchor_styles_property_enum_impl_choices, true};
constexpr PropertyEnumerationSource anchor_styles_property_enum_impl = &property_enumeration<anchor_styles_property_enum_impl_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 2U> auto_size_mode_property_enum_impl_choices{{
    {"grow_and_shrink", 0}, {"grow_only", 1},
}};
constexpr PropertyEnumerationSpec auto_size_mode_property_enum_impl_spec{
    "auto_size_mode", auto_size_mode_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource auto_size_mode_property_enum_impl = &property_enumeration<auto_size_mode_property_enum_impl_spec>;

constexpr stx::Array<PropertyEnumChoiceSpec, 3U> layout_direction_property_enum_impl_choices{{
    {"inherit", 0}, {"left_to_right", 1}, {"right_to_left", 2},
}};
constexpr PropertyEnumerationSpec layout_direction_property_enum_impl_spec{
    "layout_direction", layout_direction_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource layout_direction_property_enum_impl = &property_enumeration<layout_direction_property_enum_impl_spec>;

// Windows Forms' RightToLeft choices at its own values (RightToLeft).
constexpr stx::Array<PropertyEnumChoiceSpec, 3U> right_to_left_property_enum_impl_choices{{
    {"no", 0}, {"yes", 1}, {"inherit", 2},
}};
constexpr PropertyEnumerationSpec right_to_left_property_enum_impl_spec{
    "right_to_left", right_to_left_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource right_to_left_property_enum_impl = &property_enumeration<right_to_left_property_enum_impl_spec>;

// The landmark property's choices at SemanticLandmark's values.
constexpr stx::Array<PropertyEnumChoiceSpec, 6U> landmark_property_enum_impl_choices{{
    {"none", 0}, {"main", 1}, {"navigation", 2}, {"search", 3}, {"form", 4}, {"region", 5},
}};
constexpr PropertyEnumerationSpec landmark_property_enum_impl_spec{
    "semantic_landmark", landmark_property_enum_impl_choices, false};
constexpr PropertyEnumerationSource landmark_property_enum_impl = &property_enumeration<landmark_property_enum_impl_spec>;

// A container of the control's retained state whose size no write can make
// (its header corrupted): the defect report, naming what was read.
[[noreturn]] void fail_impossible_retained_size(std::string_view what) noexcept {
    stx::Array<char, 192> text{};
    constexpr std::string_view lead = "retained container size is impossible (corrupted storage): ";
    char* cursor = std::copy(lead.begin(), lead.end(), text.data());
    const std::size_t room = static_cast<std::size_t>(text.data() + text.size() - cursor);
    cursor = std::copy_n(what.begin(), std::min(room, what.size()), cursor);
    detail::fail_fast("control.retained_size", std::string_view(text.data(), static_cast<std::size_t>(cursor - text.data())));
}

BindingValue current_enum_property_value_impl(
    std::shared_ptr<const PropertyEnumDescriptor> enumeration,
    std::int64_t value) {
    PropertyDescriptor descriptor;
    descriptor.kind = BindingValueKind::enumeration;
    descriptor.enumeration = std::move(enumeration);
    const std::optional<BindingValue> normalized = convert_property_value(BindingValue{value}, descriptor);
    if (!normalized) {
        detail::fail_retained_enumerator(descriptor);
    }
    return *normalized;
}

[[nodiscard]] Size unconstrained_if_zero(Size proposed) {
    if (!std::isfinite(proposed.width) || !std::isfinite(proposed.height) ||
        proposed.width < 0.0 || proposed.height < 0.0) {
        throw std::invalid_argument(
            "GUI.Forms proposed size must be finite and nonnegative");
    }
    constexpr double practical_unbounded_extent = 1.0e9;
    if (proposed.width == 0.0) {
        proposed.width = practical_unbounded_extent;
    }
    if (proposed.height == 0.0) {
        proposed.height = practical_unbounded_extent;
    }
    return proposed;
}

// A child's size for its parent's own layout (audit N89): through the
// child's measure cache, as the window's measure pass asks it, so the
// answer that pass stored is reused instead of measuring the subtree again.
// An extent the cache cannot key (not finite) is measured uncached.
// recursion-bound: maximum_control_tree_depth; stack 0 bytes per level (inlined into its caller at -O3)
[[nodiscard]] Size measure_child_cached(Control& child, Size available, bool spans_width = false) {
    LayoutConstraint constraint = layout_constraint_at_most(available);
    if (spans_width) {
        constraint.width = definite_extent(constraint.width.extent);
    }
    if (valid_layout_constraint(constraint)) {
        const Size cached = child.measure_for_layout(constraint);
        return cached;
    }
    // Held: a free function holding nothing; the caller holds `child`.
    const Size measured = detail::call_out_held_to(&Control::measure, child, available);
    return measured;
}

[[nodiscard]] constexpr char32_t fold_mnemonic(char32_t value) noexcept {
    return value >= U'A' && value <= U'Z' ? value + (U'a' - U'A') : value;
}

// The slot a child docked at `dock` takes from `remaining`, which loses it:
// an edge takes the child's `width` or `height` (clamped to what remains)
// along that edge, fill takes everything, and none takes nothing.
Rect take_dock_slot(DockStyle dock, double width, double height, Rect& remaining) noexcept {
    Rect slot = remaining;
    switch (dock) {
    case DockStyle::top: {
        const double extent = std::clamp(height, 0.0, remaining.height);
        slot.height = extent;
        remaining.y += extent;
        remaining.height -= extent;
        return slot;
    }
    case DockStyle::bottom: {
        const double extent = std::clamp(height, 0.0, remaining.height);
        slot.y = remaining.y + remaining.height - extent;
        slot.height = extent;
        remaining.height -= extent;
        return slot;
    }
    case DockStyle::left: {
        const double extent = std::clamp(width, 0.0, remaining.width);
        slot.width = extent;
        remaining.x += extent;
        remaining.width -= extent;
        return slot;
    }
    case DockStyle::right: {
        const double extent = std::clamp(width, 0.0, remaining.width);
        slot.x = remaining.x + remaining.width - extent;
        slot.width = extent;
        remaining.width -= extent;
        return slot;
    }
    case DockStyle::fill:
        // Fill takes the whole remaining rectangle, so a docked sibling
        // later in dock order gets a zero slot. Windows Forms overlaps such
        // siblings instead; GUI.Forms keeps its own rule and records the
        // divergence (owner ruling D7, audit A8). A Windows Forms
        // compatibility layer would follow the reflection harness's result.
        remaining = {remaining.x, remaining.y, 0.0, 0.0};
        return slot;
    case DockStyle::none:
        // Undocked children are placed by their anchors, not here.
        return slot;
    }
    // A style outside the enumeration docks nowhere and takes nothing.
    return slot;
}

// `bounds` mirrored about the vertical centre line of `frame`: right to
// left layout is computed left to right and mirrored once, at output.
Rect mirror_horizontally(Rect bounds, Rect frame) noexcept {
    Rect mirrored = bounds;
    mirrored.x = frame.x + frame.width - (bounds.x - frame.x) - bounds.width;
    return mirrored;
}

// The cursor property's choices: inherit, then each CursorKind at its
// underlying value plus one.
constexpr stx::Array<PropertyEnumChoiceSpec, 12U> cursor_kind_property_enum_choices{{
    {"inherit", 0}, {"arrow", 1}, {"text", 2}, {"hand", 3}, {"crosshair", 4}, {"resize_horizontal", 5},
    {"resize_vertical", 6}, {"wait", 7}, {"forbidden", 8}, {"resize_diagonal_down", 9}, {"resize_diagonal_up", 10},
    {"help", 11},
}};
constexpr PropertyEnumerationSpec cursor_kind_property_enum_spec{
    "cursor_kind", cursor_kind_property_enum_choices, false};
constexpr PropertyEnumerationSource cursor_kind_property_enum = &property_enumeration<cursor_kind_property_enum_spec>;

// `descriptor`, marked assignable (PropertyDescriptor::assignable_member)
// when `assignable`.
PropertyDescriptor assignable_descriptor(PropertyDescriptor descriptor, bool assignable) {
    descriptor.assignable_member = assignable;
    return descriptor;
}

// The theme, key map and locale getters are noexcept: what they build once
// (the default and fallback themes, the detached key map and locale) runs
// behind the fail-fast gate, where running out of memory is a defect.
const Theme* fallback_theme() {
    const Theme& fallback = *familiar_theme_build(FamiliarTheme::gui_theme).theme;
    return &fallback;
}

// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldDetachedKeyMap = gui_forms::detail::ProcessStatic<const KeyMap>;
static_assert(std::is_trivially_destructible_v<HeldDetachedKeyMap>);

const KeyMap* make_detached_key_map() {
    static const HeldDetachedKeyMap held{pc_key_map};
    return &held.get();
}

// Built in place on the first call and never destroyed (process_static.hpp);
// the caller's gate covers the build, where only memory can fail.
using HeldDetachedLocale = gui_forms::detail::ProcessStatic<const HostLocale>;
static_assert(std::is_trivially_destructible_v<HeldDetachedLocale>);

const HostLocale* make_detached_locale() {
    static const HeldDetachedLocale held{portable_host_locale};
    return &held.get();
}

} // namespace

PropertyType PropertyValueTraits<DockStyle>::type() {
    return PropertyType{BindingValueKind::enumeration, false, dock_style_property_enum_impl()};
}

BindingValue PropertyValueTraits<DockStyle>::to_binding(DockStyle value) {
    const BindingValue general =
        current_enum_property_value_impl(dock_style_property_enum_impl(), static_cast<std::int64_t>(value));
    return general;
}

PropertyType PropertyValueTraits<SelfAlignment>::type() {
    return PropertyType{BindingValueKind::enumeration, false, self_alignment_property_enum_impl()};
}

BindingValue PropertyValueTraits<SelfAlignment>::to_binding(SelfAlignment value) {
    const BindingValue general =
        current_enum_property_value_impl(self_alignment_property_enum_impl(), static_cast<std::int64_t>(value));
    return general;
}

SelfAlignment PropertyValueTraits<SelfAlignment>::from_binding(const BindingValue& value) {
    const SelfAlignment typed = enumeration_value_from_binding<SelfAlignment>(value);
    return typed;
}

PropertyType PropertyValueTraits<AnchorStyles>::type() {
    return PropertyType{BindingValueKind::enumeration, false, anchor_styles_property_enum_impl()};
}

BindingValue PropertyValueTraits<AnchorStyles>::to_binding(AnchorStyles value) {
    const BindingValue general = current_enum_property_value_impl(anchor_styles_property_enum_impl(),
                                                                  static_cast<std::int64_t>(value));
    return general;
}

PropertyType PropertyValueTraits<AutoSizeMode>::type() {
    return PropertyType{BindingValueKind::enumeration, false, auto_size_mode_property_enum_impl()};
}

BindingValue PropertyValueTraits<AutoSizeMode>::to_binding(AutoSizeMode value) {
    const BindingValue general = current_enum_property_value_impl(auto_size_mode_property_enum_impl(),
                                                                  static_cast<std::int64_t>(value));
    return general;
}

PropertyType PropertyValueTraits<LayoutDirection>::type() {
    return PropertyType{BindingValueKind::enumeration, false, layout_direction_property_enum_impl()};
}

BindingValue PropertyValueTraits<LayoutDirection>::to_binding(LayoutDirection value) {
    const BindingValue general = current_enum_property_value_impl(layout_direction_property_enum_impl(),
                                                                  static_cast<std::int64_t>(value));
    return general;
}

PropertyType PropertyValueTraits<SemanticLandmark>::type() {
    return PropertyType{BindingValueKind::enumeration, false, landmark_property_enum_impl()};
}

BindingValue PropertyValueTraits<SemanticLandmark>::to_binding(SemanticLandmark value) {
    const BindingValue general = current_enum_property_value_impl(landmark_property_enum_impl(),
                                                                  static_cast<std::int64_t>(value));
    return general;
}

SemanticLandmark PropertyValueTraits<SemanticLandmark>::from_binding(const BindingValue& value) {
    const SemanticLandmark typed = enumeration_value_from_binding<SemanticLandmark>(value);
    return typed;
}

PropertyType PropertyValueTraits<stxlib::Optional<CursorKind>>::type() {
    return PropertyType{BindingValueKind::enumeration, false, cursor_kind_property_enum()};
}

BindingValue PropertyValueTraits<stxlib::Optional<CursorKind>>::to_binding(stxlib::Optional<CursorKind> value) {
    std::int64_t encoded = 0;
    const CursorKind* kind = value.value();
    if (kind != nullptr) {
        encoded = static_cast<std::int64_t>(*kind) + 1;
    }
    const BindingValue general = current_enum_property_value_impl(cursor_kind_property_enum(), encoded);
    return general;
}

DockStyle PropertyValueTraits<DockStyle>::from_binding(const BindingValue& value) {
    const DockStyle typed = enumeration_value_from_binding<DockStyle>(value);
    return typed;
}

AnchorStyles PropertyValueTraits<AnchorStyles>::from_binding(const BindingValue& value) {
    const AnchorStyles typed = enumeration_value_from_binding<AnchorStyles>(value);
    return typed;
}

AutoSizeMode PropertyValueTraits<AutoSizeMode>::from_binding(const BindingValue& value) {
    const AutoSizeMode typed = enumeration_value_from_binding<AutoSizeMode>(value);
    return typed;
}

LayoutDirection PropertyValueTraits<LayoutDirection>::from_binding(const BindingValue& value) {
    const LayoutDirection typed = enumeration_value_from_binding<LayoutDirection>(value);
    return typed;
}

stxlib::Optional<CursorKind> PropertyValueTraits<stxlib::Optional<CursorKind>>::from_binding(const BindingValue& value) {
    const PropertyEnumValue& choice = std::get<PropertyEnumValue>(value);
    if (choice.value == 0) {
        return stxlib::Optional<CursorKind>::none();
    }
    const stxlib::Optional<CursorKind> kind = stxlib::Optional<CursorKind>::of(static_cast<CursorKind>(choice.value - 1));
    return kind;
}

BindingValue Control::cursor_property_value() const {
    std::int64_t value = 0;
    const CursorKind* own = cursor.read().value();
    if (own != nullptr) {
        value = static_cast<std::int64_t>(*own) + 1;
    }
    const BindingValue current = current_enum_property_value(cursor_kind_property_enum(), value);
    return current;
}

BindingValue Control::right_to_left_property_value() const {
    const RightToLeft spelled = right_to_left_of(layout_direction.read());
    const BindingValue current = current_enum_property_value(right_to_left_property_enum(),
                                                             static_cast<std::int64_t>(spelled));
    return current;
}

// The table's write has already checked the choice against the enumeration.
void Control::set_right_to_left_property_value(const BindingValue& value) {
    const PropertyEnumValue& choice = std::get<PropertyEnumValue>(value);
    const RightToLeft spelled = static_cast<RightToLeft>(choice.value);
    layout_direction = layout_direction_of(spelled);
}

void Control::set_cursor_property_value(const BindingValue& value) {
    const PropertyEnumValue& choice = std::get<PropertyEnumValue>(value);
    if (choice.value == 0) {
        cursor = stxlib::Optional<CursorKind>::none();
        return;
    }
    cursor = stxlib::Optional<CursorKind>::of(static_cast<CursorKind>(choice.value - 1));
}

BindingValue Control::classes_property_value() const {
    std::vector<BindingValue> names{};
    const std::vector<std::string>& current = classes.read();
    names.reserve(current.size());
    for (const std::string& name : current) {
        names.emplace_back(name);
    }
    BindingValue value{make_property_collection("String", BindingValueKind::text, std::move(names))};
    return value;
}

void Control::set_classes_property_value(const BindingValue& value) {
    const PropertyCollectionValue* collection = std::get_if<PropertyCollectionValue>(&value);
    if (collection == nullptr || !*collection || (*collection).item_kind() != BindingValueKind::text) {
        throw std::invalid_argument("Control.Classes requires a homogeneous text collection");
    }
    const std::span<const BindingValue> items = property_collection_items(*collection);
    std::vector<std::string> names{};
    names.reserve(items.size());
    for (const BindingValue& item : items) {
        names.push_back(std::get<std::string>(item));
    }
    classes = std::move(names);
}

BindingValue Control::back_color_property_value() const {
    const Color* own = back_color.read().value();
    if (own == nullptr) {
        return BindingValue{};
    }
    return BindingValue{*own};
}

void Control::set_back_color_property_value(const BindingValue& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        back_color = stxlib::Optional<Color>::none();
        return;
    }
    back_color = stxlib::Optional<Color>::of(std::get<Color>(value));
}

namespace {

constexpr stx::Array<PropertyEnumChoiceSpec, 3U> active_border_motion_property_enum_choices{{
    {"steady", 0}, {"flashing", 1}, {"cycling", 2},
}};
constexpr PropertyEnumerationSpec active_border_motion_property_enum_spec{
    "active_border_motion", active_border_motion_property_enum_choices, false};

} // namespace

std::shared_ptr<const PropertyEnumDescriptor> Control::active_border_motion_property_enum() {
    std::shared_ptr<const PropertyEnumDescriptor> held = property_enumeration<active_border_motion_property_enum_spec>();
    return held;
}

BindingValue Control::active_border_property_value(RegisteredProperty property) const {
    const stxlib::Optional<ActiveBorder> current = active_border();
    const ActiveBorder border = current.value_or(ActiveBorder{});
    switch (property) {
    case RegisteredProperty::active_border: return BindingValue{current.present()};
    case RegisteredProperty::active_border_color:
        if (border.colour.absent()) {
            return BindingValue{};
        }
        return BindingValue{*border.colour.value()};
    case RegisteredProperty::active_border_alternate_color:
        if (border.alternate.absent()) {
            return BindingValue{};
        }
        return BindingValue{*border.alternate.value()};
    case RegisteredProperty::active_border_width: return BindingValue{border.width};
    case RegisteredProperty::active_border_offset: return BindingValue{border.offset};
    case RegisteredProperty::active_border_corner_radius: return BindingValue{border.corner_radius};
    case RegisteredProperty::active_border_motion:
        return current_enum_property_value(active_border_motion_property_enum(),
                                           static_cast<std::int64_t>(border.motion));
    case RegisteredProperty::active_border_frequency: return BindingValue{border.frequency};
    // Not a border property: the throw after the switch names the failure.
    default: break;
    }
    throw std::logic_error("GUI.Forms property is not a control border property");
}

void Control::set_active_border_property_value(RegisteredProperty property, const BindingValue& value) {
    if (property == RegisteredProperty::active_border) {
        const bool shown = std::get<bool>(value);
        if (!shown) {
            set_active_border(stxlib::Optional<ActiveBorder>::none());
            return;
        }
        set_active_border(stxlib::Optional<ActiveBorder>::of(active_border().value_or(ActiveBorder{})));
        return;
    }
    ActiveBorder border = active_border().value_or(ActiveBorder{});
    const bool cleared = std::holds_alternative<std::monostate>(value);
    switch (property) {
    case RegisteredProperty::active_border_color:
        border.colour = cleared ? stxlib::Optional<Color>::none() : stxlib::Optional<Color>::of(std::get<Color>(value));
        break;
    case RegisteredProperty::active_border_alternate_color:
        border.alternate = cleared ? stxlib::Optional<Color>::none() : stxlib::Optional<Color>::of(std::get<Color>(value));
        break;
    case RegisteredProperty::active_border_width: border.width = std::get<double>(value); break;
    case RegisteredProperty::active_border_offset: border.offset = std::get<double>(value); break;
    case RegisteredProperty::active_border_corner_radius: border.corner_radius = std::get<double>(value); break;
    case RegisteredProperty::active_border_motion: {
        const std::int64_t chosen = std::get<PropertyEnumValue>(value).value;
        if (chosen < 0 || chosen > static_cast<std::int64_t>(ActiveBorderMotion::cycling)) {
            throw std::invalid_argument("GUI.Forms active border motion is not steady, flashing or cycling");
        }
        border.motion = static_cast<ActiveBorderMotion>(chosen);
        break;
    }
    case RegisteredProperty::active_border_frequency: border.frequency = std::get<double>(value); break;
    default: throw std::logic_error("GUI.Forms property is not a control border property");
    }
    // set_active_border validates the whole border before it changes
    // anything.
    set_active_border(stxlib::Optional<ActiveBorder>::of(border));
}

BindingValue Control::fore_color_property_value() const {
    const Color* own = fore_color.read().value();
    if (own == nullptr) {
        return BindingValue{};
    }
    return BindingValue{*own};
}

void Control::set_fore_color_property_value(const BindingValue& value) {
    if (std::holds_alternative<std::monostate>(value)) {
        fore_color = stxlib::Optional<Color>::none();
        return;
    }
    fore_color = stxlib::Optional<Color>::of(std::get<Color>(value));
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::dock_style_property_enum() {
    return dock_style_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::self_alignment_property_enum() {
    return self_alignment_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::anchor_styles_property_enum() {
    return anchor_styles_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::auto_size_mode_property_enum() {
    return auto_size_mode_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::layout_direction_property_enum() {
    return layout_direction_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::right_to_left_property_enum() {
    return right_to_left_property_enum_impl();
}

std::shared_ptr<const PropertyEnumDescriptor>
Control::landmark_property_enum() {
    return landmark_property_enum_impl();
}

BindingValue Control::current_enum_property_value(
    std::shared_ptr<const PropertyEnumDescriptor> enumeration,
    std::int64_t value) {
    return current_enum_property_value_impl(std::move(enumeration), value);
}

namespace {

// Whether a scalar after '&' can be a mnemonic. White space cannot: no key
// types it with Alt that is not taken (Alt+Space opens the window menu), and
// an access key of " " names nothing (Windows field report D6: a caption
// "ARRANGE & INSPECT" reported the access key "Alt+ "). The '&' is still
// dropped from the displayed text, as Windows Forms drops it.
bool mnemonic_target(char32_t scalar) noexcept {
    const bool white = scalar == U' ' || scalar == U'\t' || scalar == U'\n' || scalar == U'\r' ||
                       scalar == U'\u00A0' || scalar == U'\u2007' || scalar == U'\u202F' || scalar == U'\u3000' ||
                       (scalar >= U'\u2000' && scalar <= U'\u200A');
    return !white;
}

} // namespace

MnemonicText parse_mnemonic_text(std::string_view text) {
    MnemonicText result;
    result.display_text.reserve(text.size());
    for (std::size_t offset = 0U; offset < text.size();) {
        if (text[offset] != '&') {
            const std::size_t length = decode_utf8_scalar(text, Utf8Offset(offset)).length;
            result.display_text.append(text.substr(offset, length));
            offset += length;
            continue;
        }
        if (offset + 1U < text.size() && text[offset + 1U] == '&') {
            result.display_text.push_back('&');
            offset += 2U;
            continue;
        }
        ++offset;
        if (offset >= text.size()) {
            // A terminal marker has no target and is retained literally.
            result.display_text.push_back('&');
            break;
        }
        const Utf8ScalarDecode decoded = decode_utf8_scalar(text, Utf8Offset(offset));
        const std::size_t length = decoded.length;
        const char32_t scalar = decoded.scalar;
        if (result.mnemonic.absent() && mnemonic_target(scalar)) {
            result.mnemonic.set(scalar);
        }
        result.display_text.append(text.substr(offset, length));
        offset += length;
    }
    return result;
}

std::string mnemonic_access_key(std::string_view text) {
    for (std::size_t offset = 0U; offset < text.size();) {
        if (text[offset] != '&') {
            const std::size_t length = decode_utf8_scalar(text, Utf8Offset(offset)).length;
            offset += length;
            continue;
        }
        if (offset + 1U < text.size() && text[offset + 1U] == '&') {
            offset += 2U;
            continue;
        }
        ++offset;
        if (offset >= text.size()) {
            break;
        }
        const Utf8ScalarDecode decoded = decode_utf8_scalar(text, Utf8Offset(offset));
        const std::size_t length = decoded.length;
        if (!mnemonic_target(decoded.scalar)) {
            offset += std::max<std::size_t>(length, 1U);
            continue;
        }
        const std::string key(text.substr(offset, length));
        return key;
    }
    return {};
}

bool is_mnemonic(char32_t character, std::string_view text) noexcept {
    if (character == U'&') {
        return false;
    }
    for (std::size_t offset = 0U; offset < text.size();) {
        if (text[offset] != '&') {
            const std::size_t length = decode_utf8_scalar(text, Utf8Offset(offset)).length;
            offset += length;
            continue;
        }
        if (offset + 1U < text.size() && text[offset + 1U] == '&') {
            offset += 2U;
            continue;
        }
        ++offset;
        if (offset >= text.size()) {
            return false;
        }
        const Utf8ScalarDecode decoded = decode_utf8_scalar(text, Utf8Offset(offset));
        const std::size_t length = decoded.length;
        const char32_t scalar = decoded.scalar;
        if (mnemonic_target(scalar) && fold_mnemonic(character) == fold_mnemonic(scalar)) {
            return true;
        }
        offset += std::max<std::size_t>(length, 1U);
    }
    return false;
}

bool is_first_letter(char32_t character, std::string_view text) noexcept {
    if (character == U'&' || text.empty()) {
        return false;
    }
    stxlib::Optional<char32_t> first{};
    for (std::size_t offset = 0U; offset < text.size();) {
        if (text[offset] == '&') {
            if (offset + 1U < text.size() && text[offset + 1U] == '&') {
                if (first.absent()) {
                    first.set(U'&');
                }
                offset += 2U;
                continue;
            }
            // A marked mnemonic: the text answers its mnemonic instead. A
            // mark on white space marks none (mnemonic_target).
            if (offset + 1U < text.size() &&
                mnemonic_target(decode_utf8_scalar(text, Utf8Offset(offset + 1U)).scalar)) {
                return false;
            }
            ++offset;
            continue;
        }
        const Utf8ScalarDecode decoded = decode_utf8_scalar(text, Utf8Offset(offset));
        if (first.absent()) {
            first.set(decoded.scalar);
        }
        offset += std::max<std::size_t>(decoded.length, 1U);
    }
    const bool matches = first.present() && fold_mnemonic(*first.value()) == fold_mnemonic(character);
    return matches;
}

void append_semantic_description(SemanticDescriptor& descriptor,
                                 std::string_view prefix,
                                 std::string_view value) {
    if (value.empty()) {
        return;
    }
    if (!descriptor.description.empty()) {
        descriptor.description += "\n";
    }
    descriptor.description.append(prefix);
    descriptor.description.append(value);
}

std::atomic<std::uint64_t> Control::next_runtime_id_{1};
std::atomic<std::uint64_t> Control::inherited_generation_{1};

void Control::advance_inherited_generation() noexcept {
    inherited_generation_.fetch_add(1U, std::memory_order_relaxed);
}

std::uint64_t Control::current_inherited_generation() noexcept {
    const std::uint64_t generation = inherited_generation_.load(std::memory_order_relaxed);
    return generation;
}

Control::Control(StableId stable_id)
    : runtime_id_{next_runtime_id_.fetch_add(1, std::memory_order_relaxed)},
      stable_id_(std::move(stable_id)) {
    // The name cell is a base, constructed before stable_id_.
    name = std::string(stable_id_.value());
}

// The descriptors of Control's table, as the instance registrations wrote
// them before M2: the structural ones are not bindable.
PropertyDescriptor Control::registered_descriptor(RegisteredProperty property) {
    switch (property) {
    case RegisteredProperty::visible: {
        PropertyDescriptor descriptor{"visible", BindingValueKind::boolean, "Behavior",
             "Whether this control participates in retained presentation and input.",
             BindingValue{true}, invalidation::visibility, true};
        return descriptor;
    }
    case RegisteredProperty::enabled: {
        PropertyDescriptor descriptor{"enabled", BindingValueKind::boolean, "Behavior",
             "Whether this control can receive ordinary user input.",
             BindingValue{true}, invalidation::enabled};
        return descriptor;
    }
    case RegisteredProperty::auto_size: {
        PropertyDescriptor descriptor{"auto_size", BindingValueKind::boolean, "Layout",
             "Whether retained measurement determines this control's size.",
             BindingValue{false}, Dirty::measure | Dirty::arrange |
                 Dirty::hit_test | Dirty::semantics | Dirty::accessibility};
        return descriptor;
    }
    case RegisteredProperty::causes_validation: {
        PropertyDescriptor descriptor{"causes_validation", BindingValueKind::boolean, "Behavior",
             "Whether moving focus from this control initiates validation.",
             BindingValue{true}, Dirty::none};
        return descriptor;
    }
    case RegisteredProperty::tool_tip_text: {
        PropertyDescriptor descriptor{"tool_tip_text", BindingValueKind::text, "Behavior",
             "Plain tooltip text the window's presenter shows; empty never shows.",
             BindingValue{std::string{}}, Dirty::semantics};
        return descriptor;
    }
    case RegisteredProperty::cursor: {
        PropertyDescriptor cursor;
        cursor.name = "cursor";
        cursor.kind = BindingValueKind::enumeration;
        cursor.category = "Appearance";
        cursor.description = "The pointer's cursor over this control; inherit uses the parent's.";
        cursor.invalidation_effects = Dirty::none;
        cursor.bindable = false;
        cursor.enumeration = cursor_kind_property_enum();
        return cursor;
    }
    case RegisteredProperty::classes: {
        // The style classes a theme's class rules select (owner ruling of
        // 2026-11-04): the ontology names a control's role, the project theme
        // gives the role its look.
        PropertyDescriptor classes;
        classes.name = "classes";
        classes.kind = BindingValueKind::collection;
        classes.category = "Appearance";
        classes.description = "The style classes the theme's class rules select, in order; repeated names are dropped.";
        classes.default_value = BindingValue{make_property_collection("String", BindingValueKind::text, {})};
        classes.invalidation_effects = Dirty::paint;
        classes.serialization_visibility = PropertySerializationVisibility::content;
        classes.bindable = false;
        return classes;
    }
    case RegisteredProperty::back_color: {
        PropertyDescriptor back_color;
        back_color.name = "back_color";
        back_color.kind = BindingValueKind::color;
        back_color.category = "Appearance";
        back_color.description = "The control's own background color; null takes its parent's.";
        back_color.invalidation_effects = Dirty::paint;
        back_color.invalidates_subtree = true;
        back_color.nullable = true;
        return back_color;
    }
    case RegisteredProperty::fore_color: {
        PropertyDescriptor fore_color;
        fore_color.name = "fore_color";
        fore_color.kind = BindingValueKind::color;
        fore_color.category = "Appearance";
        fore_color.description = "The control's own text color; null takes its parent's.";
        fore_color.invalidation_effects = Dirty::paint;
        fore_color.invalidates_subtree = true;
        fore_color.nullable = true;
        return fore_color;
    }
    case RegisteredProperty::right_to_left: {
        // Windows Forms' RightToLeft over the one stored direction
        // (layout_direction): the browsable and serialized spelling (owner
        // ruling of 2026-11-11), so a form and the property grid write it.
        PropertyDescriptor right_to_left;
        right_to_left.name = "right_to_left";
        right_to_left.kind = BindingValueKind::enumeration;
        right_to_left.category = "Appearance";
        right_to_left.description =
            "Windows Forms' RightToLeft: no, yes, or inherit the parent's direction.";
        right_to_left.default_value = BindingValue{PropertyEnumValue{
            "right_to_left", "inherit", 2}};
        right_to_left.invalidation_effects = Dirty::arrange | Dirty::paint |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        right_to_left.enumeration = right_to_left_property_enum();
        right_to_left.bindable = false;
        return right_to_left;
    }
    case RegisteredProperty::minimum_size: {
        PropertyDescriptor minimum_size;
        minimum_size.name = "minimum_size";
        minimum_size.kind = BindingValueKind::size;
        minimum_size.category = "Layout";
        minimum_size.description = "Minimum retained layout size.";
        minimum_size.default_value = BindingValue{Size{}};
        minimum_size.invalidation_effects = invalidation::bounds;
        minimum_size.bindable = false;
        return minimum_size;
    }
    case RegisteredProperty::maximum_size: {
        PropertyDescriptor maximum_size;
        maximum_size.name = "maximum_size";
        maximum_size.kind = BindingValueKind::size;
        maximum_size.category = "Layout";
        maximum_size.description =
            "Maximum retained layout size; zero dimensions are unbounded.";
        maximum_size.default_value = BindingValue{Size{}};
        maximum_size.invalidation_effects = invalidation::bounds;
        maximum_size.bindable = false;
        return maximum_size;
    }
    case RegisteredProperty::design_size: {
        PropertyDescriptor design_size;
        design_size.name = "design_size";
        design_size.kind = BindingValueKind::size;
        design_size.category = "Layout";
        design_size.description =
            "The extent the control's content is designed at; zero is the content's own extent.";
        design_size.default_value = BindingValue{Size{}};
        design_size.invalidation_effects = invalidation::bounds;
        design_size.bindable = false;
        return design_size;
    }
    case RegisteredProperty::margin: {
        PropertyDescriptor margin;
        margin.name = "margin";
        margin.kind = BindingValueKind::insets;
        margin.category = "Layout";
        margin.description = "External logical spacing requested from a layout owner.";
        margin.default_value = BindingValue{Insets{3.0, 3.0, 3.0, 3.0}};
        margin.invalidation_effects = Dirty::measure | Dirty::arrange |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        margin.bindable = false;
        return margin;
    }
    case RegisteredProperty::padding: {
        PropertyDescriptor padding;
        padding.name = "padding";
        padding.kind = BindingValueKind::insets;
        padding.category = "Layout";
        padding.description = "Internal logical spacing around child content.";
        padding.default_value = BindingValue{Insets{}};
        padding.invalidation_effects = invalidation::bounds;
        padding.bindable = false;
        return padding;
    }
    case RegisteredProperty::dock: {
        PropertyDescriptor dock;
        dock.name = "dock";
        dock.kind = BindingValueKind::enumeration;
        dock.category = "Layout";
        dock.description = "Edge or fill participation in parent layout.";
        dock.default_value = BindingValue{PropertyEnumValue{
            "dock_style", "none", 0}};
        dock.invalidation_effects = invalidation::bounds;
        dock.enumeration = dock_style_property_enum();
        dock.bindable = false;
        return dock;
    }
    case RegisteredProperty::anchor: {
        PropertyDescriptor anchor;
        anchor.name = "anchor";
        anchor.kind = BindingValueKind::enumeration;
        anchor.category = "Layout";
        anchor.description = "Flags retaining distances to parent client edges.";
        anchor.default_value = BindingValue{PropertyEnumValue{
            "anchor_styles", "top, left", 5}};
        anchor.invalidation_effects = invalidation::bounds;
        anchor.enumeration = anchor_styles_property_enum();
        anchor.bindable = false;
        return anchor;
    }
    case RegisteredProperty::justify_self: {
        PropertyDescriptor justify_self;
        justify_self.name = "justify_self";
        justify_self.kind = BindingValueKind::enumeration;
        justify_self.category = "Layout";
        justify_self.description =
            "Inline-axis placement inside the region a layout owner gives the control.";
        justify_self.default_value = BindingValue{PropertyEnumValue{
            "self_alignment", "automatic", 0}};
        justify_self.invalidation_effects = Dirty::measure | Dirty::arrange |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        justify_self.enumeration = self_alignment_property_enum();
        justify_self.bindable = false;
        return justify_self;
    }
    case RegisteredProperty::align_self: {
        PropertyDescriptor align_self;
        align_self.name = "align_self";
        align_self.kind = BindingValueKind::enumeration;
        align_self.category = "Layout";
        align_self.description =
            "Block-axis placement inside the region a layout owner gives the control.";
        align_self.default_value = BindingValue{PropertyEnumValue{
            "self_alignment", "automatic", 0}};
        align_self.invalidation_effects = Dirty::measure | Dirty::arrange |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        align_self.enumeration = self_alignment_property_enum();
        align_self.bindable = false;
        return align_self;
    }
    case RegisteredProperty::auto_size_mode: {
        PropertyDescriptor auto_size_mode;
        auto_size_mode.name = "auto_size_mode";
        auto_size_mode.kind = BindingValueKind::enumeration;
        auto_size_mode.category = "Layout";
        auto_size_mode.description = "Whether automatic sizing may shrink.";
        auto_size_mode.default_value = BindingValue{PropertyEnumValue{
            "auto_size_mode", "grow_only", 1}};
        auto_size_mode.invalidation_effects = Dirty::measure | Dirty::arrange |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        auto_size_mode.enumeration = auto_size_mode_property_enum();
        auto_size_mode.bindable = false;
        return auto_size_mode;
    }
    case RegisteredProperty::layout_direction: {
        PropertyDescriptor layout_direction;
        layout_direction.name = "layout_direction";
        layout_direction.kind = BindingValueKind::enumeration;
        layout_direction.category = "Layout";
        // Internal storage behind right_to_left (owner ruling of
        // 2026-11-11): hidden from the property grid and serialization, and
        // refused in forms, which write right_to_left (E820).
        layout_direction.description =
            "The stored direction behind right_to_left: inherited, left to right, or mirrored right to left.";
        layout_direction.default_value = BindingValue{PropertyEnumValue{
            "layout_direction", "inherit", 0}};
        layout_direction.invalidation_effects = Dirty::arrange | Dirty::paint |
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        layout_direction.enumeration = layout_direction_property_enum();
        layout_direction.bindable = false;
        layout_direction.browsable = false;
        layout_direction.serialization_visibility = PropertySerializationVisibility::hidden;
        return layout_direction;
    }
    case RegisteredProperty::tab_index: {
        PropertyDescriptor tab_index;
        tab_index.name = "tab_index";
        tab_index.kind = BindingValueKind::unsigned_integer;
        tab_index.category = "Behavior";
        tab_index.description = "Keyboard traversal order within the retained tree.";
        tab_index.default_value = BindingValue{std::uint64_t{0}};
        tab_index.invalidation_effects = Dirty::semantics | Dirty::accessibility;
        tab_index.bindable = false;
        // Any order is a traversal order: every std::uint32_t, the stored
        // type (a binding value's wider unsigned or signed integer beyond it
        // is refused).
        tab_index.range = PropertyRange::between(0.0, 4294967295.0);
        return tab_index;
    }
    case RegisteredProperty::tab_stop: {
        PropertyDescriptor tab_stop;
        tab_stop.name = "tab_stop";
        tab_stop.kind = BindingValueKind::boolean;
        tab_stop.category = "Behavior";
        tab_stop.description = "Whether keyboard traversal may focus this control.";
        tab_stop.default_value = BindingValue{true};
        tab_stop.invalidation_effects = Dirty::semantics | Dirty::accessibility;
        tab_stop.bindable = false;
        return tab_stop;
    }
    case RegisteredProperty::focusable: {
        PropertyDescriptor focusable;
        focusable.name = "focusable";
        focusable.kind = BindingValueKind::boolean;
        focusable.category = "Behavior";
        focusable.description =
            "Whether this control may take keyboard focus at all (tab_stop only keeps traversal from stopping).";
        // Each type sets its own (a Button is focusable, a Panel is not):
        // no shared default, so it is neither reset nor serialized.
        focusable.invalidation_effects = Dirty::semantics | Dirty::accessibility;
        focusable.bindable = false;
        focusable.serialization_visibility = PropertySerializationVisibility::hidden;
        return focusable;
    }
    case RegisteredProperty::show_focus_ring: {
        PropertyDescriptor show_focus_ring;
        show_focus_ring.name = "show_focus_ring";
        show_focus_ring.kind = BindingValueKind::boolean;
        show_focus_ring.category = "Behavior";
        show_focus_ring.description =
            "Whether the window's focus ring marks this control while it shows focus. Focus itself is unchanged.";
        // Each type has its own (a RasterCanvas shows none): no shared
        // default. Reset gives the type's back.
        show_focus_ring.invalidation_effects = Dirty::none;
        show_focus_ring.bindable = false;
        return show_focus_ring;
    }
    case RegisteredProperty::allow_drop: {
        PropertyDescriptor allow_drop;
        allow_drop.name = "allow_drop";
        allow_drop.kind = BindingValueKind::boolean;
        allow_drop.category = "Behavior";
        allow_drop.description = "Whether this control may receive drag data.";
        allow_drop.default_value = BindingValue{false};
        allow_drop.invalidation_effects = Dirty::semantics | Dirty::hit_test;
        allow_drop.bindable = false;
        return allow_drop;
    }
    case RegisteredProperty::hit_test_transparent: {
        PropertyDescriptor hit_test_transparent;
        hit_test_transparent.name = "hit_test_transparent";
        hit_test_transparent.kind = BindingValueKind::boolean;
        hit_test_transparent.category = "Behavior";
        hit_test_transparent.description =
            "Whether ordinary pointer routing passes through this control.";
        hit_test_transparent.default_value = BindingValue{false};
        hit_test_transparent.invalidation_effects =
            Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
        hit_test_transparent.browsable = false;
        hit_test_transparent.bindable = false;
        return hit_test_transparent;
    }
    case RegisteredProperty::accessible_name: {
        PropertyDescriptor accessible_name;
        accessible_name.name = "accessible_name";
        accessible_name.kind = BindingValueKind::text;
        accessible_name.category = "Accessibility";
        accessible_name.description = "Authored assistive name override.";
        accessible_name.default_value = BindingValue{std::string{}};
        accessible_name.invalidation_effects = Dirty::semantics;
        accessible_name.bindable = false;
        return accessible_name;
    }
    case RegisteredProperty::accessible_description: {
        PropertyDescriptor accessible_description;
        accessible_description.name = "accessible_description";
        accessible_description.kind = BindingValueKind::text;
        accessible_description.category = "Accessibility";
        accessible_description.description = "Authored assistive description.";
        accessible_description.default_value = BindingValue{std::string{}};
        accessible_description.invalidation_effects = Dirty::semantics;
        accessible_description.bindable = false;
        return accessible_description;
    }
    case RegisteredProperty::help_line: {
        PropertyDescriptor help_line;
        help_line.name = "help_line";
        help_line.kind = BindingValueKind::text;
        help_line.category = "Help";
        help_line.description = "One sentence of help: What's This, the window help card and the contents line.";
        help_line.default_value = BindingValue{std::string{}};
        help_line.invalidation_effects = Dirty::semantics;
        help_line.bindable = false;
        return help_line;
    }
    case RegisteredProperty::help: {
        PropertyDescriptor help;
        help.name = "help";
        help.kind = BindingValueKind::text;
        help.category = "Help";
        help.description = "The full help body: markdown with stable-ID topic links.";
        help.default_value = BindingValue{std::string{}};
        help.invalidation_effects = Dirty::semantics;
        help.bindable = false;
        return help;
    }
    case RegisteredProperty::keywords: {
        PropertyDescriptor keywords;
        keywords.name = "keywords";
        keywords.kind = BindingValueKind::text;
        keywords.category = "Help";
        keywords.description = "Help index keywords: ';' between keywords, ',' before a subkeyword.";
        keywords.default_value = BindingValue{std::string{}};
        keywords.invalidation_effects = Dirty::semantics;
        keywords.bindable = false;
        return keywords;
    }
    case RegisteredProperty::language: {
        PropertyDescriptor language;
        language.name = "language";
        language.kind = BindingValueKind::text;
        language.category = "Accessibility";
        language.description =
            "The BCP 47 language of this control and the controls below it that set none; empty inherits.";
        language.default_value = BindingValue{std::string{}};
        language.invalidation_effects = Dirty::semantics;
        language.bindable = false;
        return language;
    }
    case RegisteredProperty::required: {
        PropertyDescriptor required;
        required.name = "required";
        required.kind = BindingValueKind::boolean;
        required.category = "Accessibility";
        required.description = "Whether the field must be filled before its form is submitted.";
        required.default_value = BindingValue{false};
        required.invalidation_effects = Dirty::semantics;
        required.bindable = false;
        return required;
    }
    case RegisteredProperty::landmark: {
        PropertyDescriptor landmark;
        landmark.name = "landmark";
        landmark.kind = BindingValueKind::enumeration;
        landmark.category = "Accessibility";
        landmark.description =
            "The page structure the control marks for assistive technology: main, navigation, search, form or region.";
        landmark.default_value = BindingValue{PropertyEnumValue{"semantic_landmark", "none", 0}};
        landmark.invalidation_effects = Dirty::semantics;
        landmark.enumeration = landmark_property_enum();
        landmark.bindable = false;
        return landmark;
    }
    case RegisteredProperty::name: {
        // The default is the stable ID, which differs per control: the
        // entry's should_serialize and origin compare with it
        // (name_serialized, name_origin), so the descriptor states none.
        PropertyDescriptor descriptor{"name", BindingValueKind::text, "Design",
                                      "Stable authoring name used by inspection and generated surfaces.",
                                      std::nullopt, Dirty::semantics | Dirty::accessibility};
        return descriptor;
    }
    case RegisteredProperty::bounds: {
        PropertyDescriptor bounds;
        bounds.name = "bounds";
        bounds.kind = BindingValueKind::rectangle;
        bounds.category = "Layout";
        bounds.description = "Authored logical bounds before parent layout.";
        bounds.default_value = BindingValue{Rect{}};
        bounds.invalidation_effects = invalidation::bounds;
        bounds.bindable = false;
        return bounds;
    }
    case RegisteredProperty::active_border: {
        PropertyDescriptor active_border;
        active_border.name = "active_border";
        active_border.kind = BindingValueKind::boolean;
        active_border.category = "Appearance";
        active_border.description =
            "Whether the control carries a border (the control border): presentation only, outside its box by "
            "default, never laid out or hit.";
        active_border.default_value = BindingValue{false};
        active_border.invalidation_effects = Dirty::paint;
        active_border.bindable = false;
        return active_border;
    }
    case RegisteredProperty::active_border_color: {
        PropertyDescriptor colour;
        colour.name = "active_border_color";
        colour.kind = BindingValueKind::color;
        colour.category = "Appearance";
        colour.description = "The border's lit color; null takes the theme's accent. Writing it shows the border.";
        colour.invalidation_effects = Dirty::paint;
        colour.nullable = true;
        colour.bindable = false;
        return colour;
    }
    case RegisteredProperty::active_border_alternate_color: {
        PropertyDescriptor alternate;
        alternate.name = "active_border_alternate_color";
        alternate.kind = BindingValueKind::color;
        alternate.category = "Appearance";
        alternate.description =
            "The color a flash or cycle moves to; null is the lit color made transparent. Writing it shows the "
            "border.";
        alternate.invalidation_effects = Dirty::paint;
        alternate.nullable = true;
        alternate.bindable = false;
        return alternate;
    }
    case RegisteredProperty::active_border_width: {
        PropertyDescriptor width;
        width.name = "active_border_width";
        width.kind = BindingValueKind::number;
        width.category = "Appearance";
        width.description = "The border's width in logical units, above 0 and at most 8. Writing it shows the border.";
        width.default_value = BindingValue{ActiveBorder{}.width};
        width.invalidation_effects = Dirty::paint;
        width.bindable = false;
        width.range = PropertyRange::above(0.0, 8.0);
        return width;
    }
    case RegisteredProperty::active_border_offset: {
        PropertyDescriptor offset;
        offset.name = "active_border_offset";
        offset.kind = BindingValueKind::number;
        offset.category = "Appearance";
        offset.description =
            "The gap between the box and the border's inner edge, within 8 either way (negative draws inside). "
            "Writing it shows the border.";
        offset.default_value = BindingValue{ActiveBorder{}.offset};
        offset.invalidation_effects = Dirty::paint;
        offset.bindable = false;
        offset.range = PropertyRange::between(-8.0, 8.0);
        return offset;
    }
    case RegisteredProperty::active_border_corner_radius: {
        PropertyDescriptor radius;
        radius.name = "active_border_corner_radius";
        radius.kind = BindingValueKind::number;
        radius.category = "Appearance";
        radius.description = "The box's corner radius the border follows, 0 to 64. Writing it shows the border.";
        radius.default_value = BindingValue{ActiveBorder{}.corner_radius};
        radius.invalidation_effects = Dirty::paint;
        radius.bindable = false;
        radius.range = PropertyRange::between(0.0, 64.0);
        return radius;
    }
    case RegisteredProperty::active_border_motion: {
        PropertyDescriptor motion;
        motion.name = "active_border_motion";
        motion.kind = BindingValueKind::enumeration;
        motion.category = "Appearance";
        motion.description =
            "Steady, flashing or cycling, under the engine's limiter (at most 1.5 cycles a second, no red flash, "
            "still under reduced motion). Writing it shows the border.";
        motion.default_value = BindingValue{PropertyEnumValue{"active_border_motion", "steady", 0}};
        motion.invalidation_effects = Dirty::paint;
        motion.enumeration = active_border_motion_property_enum();
        motion.bindable = false;
        return motion;
    }
    case RegisteredProperty::active_border_frequency: {
        PropertyDescriptor frequency;
        frequency.name = "active_border_frequency";
        frequency.kind = BindingValueKind::number;
        frequency.category = "Appearance";
        frequency.description =
            "Cycles a second of a flash or cycle, at least 0; the limiter lowers it. Writing it shows the border.";
        frequency.default_value = BindingValue{ActiveBorder{}.frequency};
        frequency.invalidation_effects = Dirty::paint;
        frequency.bindable = false;
        frequency.range = PropertyRange::at_least(0.0);
        return frequency;
    }
    case RegisteredProperty::auto_scroll_offset: {
        PropertyDescriptor auto_scroll_offset;
        auto_scroll_offset.name = "auto_scroll_offset";
        auto_scroll_offset.kind = BindingValueKind::point;
        auto_scroll_offset.category = "Layout";
        auto_scroll_offset.description = "Logical offset used when revealing this control in a scroll owner.";
        auto_scroll_offset.default_value = BindingValue{Point{}};
        auto_scroll_offset.invalidation_effects = Dirty::semantics | Dirty::accessibility;
        auto_scroll_offset.bindable = false;
        return auto_scroll_offset;
    }
    }
    throw std::logic_error("GUI.Forms registered property is unknown");
}

template <Control::RegisteredProperty Property>
const PropertyDescriptor& Control::describe_registered() {
    constexpr bool resettable = Property == RegisteredProperty::back_color ||
                                Property == RegisteredProperty::fore_color ||
                                Property == RegisteredProperty::show_focus_ring;
    constexpr bool raises_change = Property == RegisteredProperty::name ||
                                   Property == RegisteredProperty::visible ||
                                   Property == RegisteredProperty::enabled ||
                                   Property == RegisteredProperty::auto_size ||
                                   Property == RegisteredProperty::causes_validation ||
                                   Property == RegisteredProperty::tool_tip_text;
    // Every table property but these is a capability cell of its name whose
    // setter (RegisteredPropertySetter) is the cell's assignment: bounds and
    // auto_scroll_offset are structural slots, four convert through a named
    // setter (presentation values and the cursor), and the control border's
    // go through set_active_border.
    constexpr bool assignable = Property != RegisteredProperty::bounds &&
                                Property != RegisteredProperty::auto_scroll_offset &&
                                Property != RegisteredProperty::cursor &&
                                Property != RegisteredProperty::classes &&
                                Property != RegisteredProperty::back_color &&
                                Property != RegisteredProperty::fore_color &&
                                !active_border_property(Property);
    struct Build final {
        [[nodiscard]] static PropertyDescriptor make(const bool assigns, const bool resets, const bool raises) {
            PropertyDescriptor made = property_table_descriptor(
                assignable_descriptor(registered_descriptor(Property), assigns),
                PropertyOperations{true, true, resets, raises});
            return made;
        }
    };
    static const detail::ProcessStatic<const PropertyDescriptor> descriptor{&Build::make, assignable, resettable,
                                                                            raises_change};
    return descriptor.get();
}

template <Control::RegisteredProperty Property>
BindingValue Control::read_registered(const Component& owner) {
    const Control& control = static_cast<const Control&>(owner);
    const BindingValue value = RegisteredPropertyGetter<Property>{&control}();
    return value;
}

template <Control::RegisteredProperty Property>
void Control::write_registered(Component& owner, const BindingValue& value) {
    Control& control = static_cast<Control&>(owner);
    RegisteredPropertySetter<Property>{&control}(value);
}

template <Control::RegisteredProperty Property>
void Control::reset_registered(Component& owner) {
    Control& control = static_cast<Control&>(owner);
    if constexpr (Property == RegisteredProperty::back_color) {
        control.back_color = stxlib::Optional<Color>::none();
    } else if constexpr (Property == RegisteredProperty::show_focus_ring) {
        control.author_focus_ring(stxlib::Optional<bool>::none());
    } else {
        static_assert(Property == RegisteredProperty::fore_color);
        control.fore_color = stxlib::Optional<Color>::none();
    }
}

template <Control::RegisteredProperty Property>
SubscriptionToken Control::connect_registered(Component& owner, Component& subscriber,
                                              std::function<void()> changed) {
    Control& control = static_cast<Control&>(owner);
    SubscriptionToken token = RegisteredPropertyConnector<Property>{&control}(subscriber, std::move(changed));
    return token;
}

namespace {

// The name's default is the control's stable ID (the cell starts as it):
// it serializes, and is local, only when it differs.
bool name_serialized(const Component& owner) {
    const Control& control = static_cast<const Control&>(owner);
    const bool differs = control.name.read() != control.stable_id().value();
    return differs;
}

PropertyValueOrigin name_origin(const Component& owner) {
    const PropertyValueOrigin origin =
        name_serialized(owner) ? PropertyValueOrigin::local : PropertyValueOrigin::defaulted;
    return origin;
}

} // namespace

bool Control::show_focus_ring_serialized(const Component& owner) {
    const Control& control = static_cast<const Control&>(owner);
    const bool written = control.authored_focus_ring_.present();
    return written;
}

PropertyValueOrigin Control::show_focus_ring_origin(const Component& owner) {
    const PropertyValueOrigin origin =
        show_focus_ring_serialized(owner) ? PropertyValueOrigin::local : PropertyValueOrigin::defaulted;
    return origin;
}

template <Control::RegisteredProperty Property>
bool Control::active_border_serialized(const Component& owner) {
    const Control& control = static_cast<const Control&>(owner);
    const stxlib::Optional<ActiveBorder> border = control.active_border();
    if (border.absent()) {
        return false;
    }
    const ActiveBorder defaults{};
    if constexpr (Property == RegisteredProperty::active_border) {
        return true;
    } else if constexpr (Property == RegisteredProperty::active_border_color) {
        return (*border.value()).colour != defaults.colour;
    } else if constexpr (Property == RegisteredProperty::active_border_alternate_color) {
        return (*border.value()).alternate != defaults.alternate;
    } else if constexpr (Property == RegisteredProperty::active_border_width) {
        return (*border.value()).width != defaults.width;
    } else if constexpr (Property == RegisteredProperty::active_border_offset) {
        return (*border.value()).offset != defaults.offset;
    } else if constexpr (Property == RegisteredProperty::active_border_corner_radius) {
        return (*border.value()).corner_radius != defaults.corner_radius;
    } else if constexpr (Property == RegisteredProperty::active_border_motion) {
        return (*border.value()).motion != defaults.motion;
    } else {
        static_assert(Property == RegisteredProperty::active_border_frequency);
        return (*border.value()).frequency != defaults.frequency;
    }
}

const std::array<PropertyEntry, Control::control_property_count>& Control::control_property_entries() noexcept {
    static constexpr std::array<PropertyEntry, control_property_count> entries{{
        {"name", &describe_registered<RegisteredProperty::name>, &read_registered<RegisteredProperty::name>,
         &write_registered<RegisteredProperty::name>, nullptr, &name_serialized, &name_origin,
         &connect_registered<RegisteredProperty::name>},
        {"bounds", &describe_registered<RegisteredProperty::bounds>, &read_registered<RegisteredProperty::bounds>,
         &write_registered<RegisteredProperty::bounds>, nullptr, nullptr, nullptr, nullptr},
        {"auto_scroll_offset", &describe_registered<RegisteredProperty::auto_scroll_offset>,
         &read_registered<RegisteredProperty::auto_scroll_offset>,
         &write_registered<RegisteredProperty::auto_scroll_offset>, nullptr, nullptr, nullptr, nullptr},
        {"visible", &describe_registered<RegisteredProperty::visible>, &read_registered<RegisteredProperty::visible>,
         &write_registered<RegisteredProperty::visible>, nullptr, nullptr, nullptr, &connect_registered<RegisteredProperty::visible>},
        {"enabled", &describe_registered<RegisteredProperty::enabled>, &read_registered<RegisteredProperty::enabled>,
         &write_registered<RegisteredProperty::enabled>, nullptr, nullptr, nullptr, &connect_registered<RegisteredProperty::enabled>},
        {"auto_size", &describe_registered<RegisteredProperty::auto_size>, &read_registered<RegisteredProperty::auto_size>,
         &write_registered<RegisteredProperty::auto_size>, nullptr, nullptr, nullptr, &connect_registered<RegisteredProperty::auto_size>},
        {"causes_validation", &describe_registered<RegisteredProperty::causes_validation>, &read_registered<RegisteredProperty::causes_validation>,
         &write_registered<RegisteredProperty::causes_validation>, nullptr, nullptr, nullptr, &connect_registered<RegisteredProperty::causes_validation>},
        {"tool_tip_text", &describe_registered<RegisteredProperty::tool_tip_text>, &read_registered<RegisteredProperty::tool_tip_text>,
         &write_registered<RegisteredProperty::tool_tip_text>, nullptr, nullptr, nullptr, &connect_registered<RegisteredProperty::tool_tip_text>},
        {"cursor", &describe_registered<RegisteredProperty::cursor>, &read_registered<RegisteredProperty::cursor>,
         &write_registered<RegisteredProperty::cursor>, nullptr, nullptr, nullptr, nullptr},
        {"classes", &describe_registered<RegisteredProperty::classes>, &read_registered<RegisteredProperty::classes>,
         &write_registered<RegisteredProperty::classes>, nullptr, nullptr, nullptr, nullptr},
        {"back_color", &describe_registered<RegisteredProperty::back_color>, &read_registered<RegisteredProperty::back_color>,
         &write_registered<RegisteredProperty::back_color>, &reset_registered<RegisteredProperty::back_color>, nullptr, nullptr, nullptr},
        {"fore_color", &describe_registered<RegisteredProperty::fore_color>, &read_registered<RegisteredProperty::fore_color>,
         &write_registered<RegisteredProperty::fore_color>, &reset_registered<RegisteredProperty::fore_color>, nullptr, nullptr, nullptr},
        {"minimum_size", &describe_registered<RegisteredProperty::minimum_size>, &read_registered<RegisteredProperty::minimum_size>,
         &write_registered<RegisteredProperty::minimum_size>, nullptr, nullptr, nullptr, nullptr},
        {"maximum_size", &describe_registered<RegisteredProperty::maximum_size>, &read_registered<RegisteredProperty::maximum_size>,
         &write_registered<RegisteredProperty::maximum_size>, nullptr, nullptr, nullptr, nullptr},
        {"design_size", &describe_registered<RegisteredProperty::design_size>, &read_registered<RegisteredProperty::design_size>,
         &write_registered<RegisteredProperty::design_size>, nullptr, nullptr, nullptr, nullptr},
        {"margin", &describe_registered<RegisteredProperty::margin>, &read_registered<RegisteredProperty::margin>,
         &write_registered<RegisteredProperty::margin>, nullptr, nullptr, nullptr, nullptr},
        {"padding", &describe_registered<RegisteredProperty::padding>, &read_registered<RegisteredProperty::padding>,
         &write_registered<RegisteredProperty::padding>, nullptr, nullptr, nullptr, nullptr},
        {"dock", &describe_registered<RegisteredProperty::dock>, &read_registered<RegisteredProperty::dock>,
         &write_registered<RegisteredProperty::dock>, nullptr, nullptr, nullptr, nullptr},
        {"anchor", &describe_registered<RegisteredProperty::anchor>, &read_registered<RegisteredProperty::anchor>,
         &write_registered<RegisteredProperty::anchor>, nullptr, nullptr, nullptr, nullptr},
        {"justify_self", &describe_registered<RegisteredProperty::justify_self>, &read_registered<RegisteredProperty::justify_self>,
         &write_registered<RegisteredProperty::justify_self>, nullptr, nullptr, nullptr, nullptr},
        {"align_self", &describe_registered<RegisteredProperty::align_self>, &read_registered<RegisteredProperty::align_self>,
         &write_registered<RegisteredProperty::align_self>, nullptr, nullptr, nullptr, nullptr},
        {"auto_size_mode", &describe_registered<RegisteredProperty::auto_size_mode>, &read_registered<RegisteredProperty::auto_size_mode>,
         &write_registered<RegisteredProperty::auto_size_mode>, nullptr, nullptr, nullptr, nullptr},
        {"layout_direction", &describe_registered<RegisteredProperty::layout_direction>, &read_registered<RegisteredProperty::layout_direction>,
         &write_registered<RegisteredProperty::layout_direction>, nullptr, nullptr, nullptr, nullptr},
        {"right_to_left", &describe_registered<RegisteredProperty::right_to_left>, &read_registered<RegisteredProperty::right_to_left>,
         &write_registered<RegisteredProperty::right_to_left>, nullptr, nullptr, nullptr, nullptr},
        {"tab_index", &describe_registered<RegisteredProperty::tab_index>, &read_registered<RegisteredProperty::tab_index>,
         &write_registered<RegisteredProperty::tab_index>, nullptr, nullptr, nullptr, nullptr},
        {"tab_stop", &describe_registered<RegisteredProperty::tab_stop>, &read_registered<RegisteredProperty::tab_stop>,
         &write_registered<RegisteredProperty::tab_stop>, nullptr, nullptr, nullptr, nullptr},
        {"focusable", &describe_registered<RegisteredProperty::focusable>, &read_registered<RegisteredProperty::focusable>,
         &write_registered<RegisteredProperty::focusable>, nullptr, nullptr, nullptr, nullptr},
        {"show_focus_ring", &describe_registered<RegisteredProperty::show_focus_ring>, &read_registered<RegisteredProperty::show_focus_ring>,
         &write_registered<RegisteredProperty::show_focus_ring>, &reset_registered<RegisteredProperty::show_focus_ring>,
         &show_focus_ring_serialized, &show_focus_ring_origin, nullptr},
        {"allow_drop", &describe_registered<RegisteredProperty::allow_drop>, &read_registered<RegisteredProperty::allow_drop>,
         &write_registered<RegisteredProperty::allow_drop>, nullptr, nullptr, nullptr, nullptr},
        {"hit_test_transparent", &describe_registered<RegisteredProperty::hit_test_transparent>, &read_registered<RegisteredProperty::hit_test_transparent>,
         &write_registered<RegisteredProperty::hit_test_transparent>, nullptr, nullptr, nullptr, nullptr},
        {"accessible_name", &describe_registered<RegisteredProperty::accessible_name>, &read_registered<RegisteredProperty::accessible_name>,
         &write_registered<RegisteredProperty::accessible_name>, nullptr, nullptr, nullptr, nullptr},
        {"accessible_description", &describe_registered<RegisteredProperty::accessible_description>, &read_registered<RegisteredProperty::accessible_description>,
         &write_registered<RegisteredProperty::accessible_description>, nullptr, nullptr, nullptr, nullptr},
        {"help_line", &describe_registered<RegisteredProperty::help_line>, &read_registered<RegisteredProperty::help_line>,
         &write_registered<RegisteredProperty::help_line>, nullptr, nullptr, nullptr, nullptr},
        {"help", &describe_registered<RegisteredProperty::help>, &read_registered<RegisteredProperty::help>,
         &write_registered<RegisteredProperty::help>, nullptr, nullptr, nullptr, nullptr},
        {"keywords", &describe_registered<RegisteredProperty::keywords>, &read_registered<RegisteredProperty::keywords>,
         &write_registered<RegisteredProperty::keywords>, nullptr, nullptr, nullptr, nullptr},
        {"language", &describe_registered<RegisteredProperty::language>, &read_registered<RegisteredProperty::language>,
         &write_registered<RegisteredProperty::language>, nullptr, nullptr, nullptr, nullptr},
        {"required", &describe_registered<RegisteredProperty::required>, &read_registered<RegisteredProperty::required>,
         &write_registered<RegisteredProperty::required>, nullptr, nullptr, nullptr, nullptr},
        {"landmark", &describe_registered<RegisteredProperty::landmark>, &read_registered<RegisteredProperty::landmark>,
         &write_registered<RegisteredProperty::landmark>, nullptr, nullptr, nullptr, nullptr},
        {"active_border", &describe_registered<RegisteredProperty::active_border>,
         &read_registered<RegisteredProperty::active_border>, &write_registered<RegisteredProperty::active_border>,
         nullptr, &active_border_serialized<RegisteredProperty::active_border>, nullptr, nullptr},
        {"active_border_color", &describe_registered<RegisteredProperty::active_border_color>,
         &read_registered<RegisteredProperty::active_border_color>, &write_registered<RegisteredProperty::active_border_color>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_color>, nullptr, nullptr},
        {"active_border_alternate_color", &describe_registered<RegisteredProperty::active_border_alternate_color>,
         &read_registered<RegisteredProperty::active_border_alternate_color>, &write_registered<RegisteredProperty::active_border_alternate_color>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_alternate_color>, nullptr, nullptr},
        {"active_border_width", &describe_registered<RegisteredProperty::active_border_width>,
         &read_registered<RegisteredProperty::active_border_width>, &write_registered<RegisteredProperty::active_border_width>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_width>, nullptr, nullptr},
        {"active_border_offset", &describe_registered<RegisteredProperty::active_border_offset>,
         &read_registered<RegisteredProperty::active_border_offset>, &write_registered<RegisteredProperty::active_border_offset>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_offset>, nullptr, nullptr},
        {"active_border_corner_radius", &describe_registered<RegisteredProperty::active_border_corner_radius>,
         &read_registered<RegisteredProperty::active_border_corner_radius>, &write_registered<RegisteredProperty::active_border_corner_radius>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_corner_radius>, nullptr, nullptr},
        {"active_border_motion", &describe_registered<RegisteredProperty::active_border_motion>,
         &read_registered<RegisteredProperty::active_border_motion>, &write_registered<RegisteredProperty::active_border_motion>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_motion>, nullptr, nullptr},
        {"active_border_frequency", &describe_registered<RegisteredProperty::active_border_frequency>,
         &read_registered<RegisteredProperty::active_border_frequency>, &write_registered<RegisteredProperty::active_border_frequency>, nullptr,
         &active_border_serialized<RegisteredProperty::active_border_frequency>, nullptr, nullptr},
    }};
    static_assert(property_names_distinct(entries), "Control's property table names a property twice");
    return entries;
}

std::span<const PropertyEntry> Control::property_table() const noexcept {
    const std::array<PropertyEntry, control_property_count>& entries = control_property_entries();
    return std::span<const PropertyEntry>(entries);
}

Control::~Control() {
    // A child that outlives this control keeps inherited values naming this
    // control's theme override, which may die with it: dropping it advances
    // the generation, as clear_theme_override and disposal do.
    if (theme_override_) {
        advance_inherited_generation();
    }
    // The theme compilation this control's look holds becomes evictable.
    release_composite_look();
    // Normally a control leaves its window (detach) before it is destroyed.
    // One destroyed while still attached is forgotten here, so no window
    // registry keeps its address (owner, 2026-11-05).
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::forget_destroyed_subtree(*owning_root, *this);
    }
    // The children go one level at a time, never through a destructor
    // call per level (the depth rule, maximum_control_tree_depth).
    if (!children_.empty()) {
        release_children_iteratively(children_);
    }
}

SurfaceRoot* Control::attached_root() const noexcept {
    const detail::tracker::Segment* const segment = detail::tracker::link_of(*this).segment;
    if (segment == nullptr) {
        return nullptr;
    }
    detail::tracker::SegmentOwner* const owner = (*segment).owner();
    // Every segment that indexes a control's record is a root's.
    if (owner == nullptr) {
        return nullptr;
    }
    SurfaceRoot& root = detail::SurfaceTreeAccess::root_of(*owner);
    return &root;
}

void Control::advance_style_generation() const noexcept {
    detail::tracker::Segment* const segment = detail::tracker::link_of(*this).segment;
    if (segment != nullptr) {
        (*segment).advance_style_generation();
    }
}

const detail::tracker::SurfaceFacts* Control::surface_facts() const noexcept {
    const detail::tracker::Segment* const segment = detail::tracker::link_of(*this).segment;
    if (segment == nullptr) {
        return nullptr;
    }
    const detail::tracker::SurfaceFacts& facts = (*segment).surface_facts();
    // A presentation write not yet composed is composed by this read
    // (outside the root's frame phases, on its thread): pure, no handler
    // runs, so the facts below are the written ones. Its consequences wait
    // for the settle.
    (*segment).compose_owed_facts();
    return &facts;
}

double Control::surface_scale() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    const double scale = facts != nullptr ? (*facts).scale : 1.0;
    return scale;
}

bool Control::surface_active() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    const bool active = facts != nullptr && (*facts).active;
    return active;
}

bool Control::surface_focus_cue_visible() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    const bool visible = facts != nullptr && (*facts).focus_cue_visible;
    return visible;
}

bool Control::pointer_over_in_surface() const noexcept {
    const bool over = detail::ControlTreeAccess::indexed(*this) && detail::ControlTreeAccess::root_pointer_over(*this);
    return over;
}

bool Control::focused_in_surface() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    const detail::tracker::Record* const own = this;
    const bool focused = facts != nullptr && (*facts).focused == own;
    return focused;
}

PresentationSettings Control::surface_presentation() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    if (facts == nullptr) {
        return PresentationSettings{};
    }
    const PresentationSettings settings = (*facts).presentation;
    return settings;
}

detail::tracker::TypeConstants Control::asked_type_constants() const noexcept {
    detail::tracker::TypeConstants asked{};
    asked.paints_content = paints_content();
    asked.shows_media_content = shows_media_content();
    asked.size_depends_on_content = size_depends_on_content();
    asked.sizes_children_from_content = sizes_children_from_content();
    // Held: a const query the asking caller makes of this control, which it holds.
    asked.measures_children_in_arrange = detail::call_out_held_to(&Control::measures_children_in_arrange, *this);
    asked.scales_design_space = scales_design_space();
    asked.clicks_primary_button_only = clicks_primary_button_only();
    asked.supports_dialog_command = supports_dialog_command();
    asked.focus_invalidation = focus_invalidation();
    asked.child_touch_escalation = child_touch_escalation();
    asked.follows_framework_states = following_type_ != nullptr && *following_type_ == typeid(*this);
    asked.outsets_follow_window = window_outsets_type_ != nullptr && *window_outsets_type_ == typeid(*this);
    asked.follows_enablement = asked.follows_framework_states && !enablement_declined_;
    asked.paints_declared_parts = declared_parts_type_ != nullptr && *declared_parts_type_ == typeid(*this);
    asked.anatomy = &anatomy();
    return asked;
}

void Control::sample_type_constants() noexcept {
    detail::tracker::Own& own = detail::tracker::writable_own_facts(*this);
    if (own.sampled) {
        return;
    }
    own.constants = asked_type_constants();
    own.sampled = true;
}

namespace {

// The first type question on which `sampled` and `asked` differ, or null.
const char* differing_type_question(const detail::tracker::TypeConstants& sampled,
                                    const detail::tracker::TypeConstants& asked) noexcept {
    if (sampled.paints_content != asked.paints_content) {
        return "paints_content";
    }
    if (sampled.shows_media_content != asked.shows_media_content) {
        return "shows_media_content";
    }
    if (sampled.size_depends_on_content != asked.size_depends_on_content) {
        return "size_depends_on_content";
    }
    if (sampled.sizes_children_from_content != asked.sizes_children_from_content) {
        return "sizes_children_from_content";
    }
    if (sampled.measures_children_in_arrange != asked.measures_children_in_arrange) {
        return "measures_children_in_arrange";
    }
    if (sampled.scales_design_space != asked.scales_design_space) {
        return "scales_design_space";
    }
    if (sampled.clicks_primary_button_only != asked.clicks_primary_button_only) {
        return "clicks_primary_button_only";
    }
    if (sampled.supports_dialog_command != asked.supports_dialog_command) {
        return "supports_dialog_command";
    }
    if (sampled.focus_invalidation != asked.focus_invalidation) {
        return "focus_invalidation";
    }
    if (sampled.child_touch_escalation != asked.child_touch_escalation) {
        return "child_touch_escalation";
    }
    if (sampled.follows_framework_states != asked.follows_framework_states) {
        return "follows_framework_states";
    }
    if (sampled.outsets_follow_window != asked.outsets_follow_window) {
        return "outsets_follow_window";
    }
    if (sampled.follows_enablement != asked.follows_enablement) {
        return "follows_enablement";
    }
    if (sampled.paints_declared_parts != asked.paints_declared_parts) {
        return "paints_declared_parts";
    }
    if (sampled.anatomy != asked.anatomy) {
        return "anatomy";
    }
    return nullptr;
}

// Writes "published checking: <control> <what>" into `text` and fails fast
// with it (the reference failed). Never returns.
[[noreturn]] void fail_published_check(std::string_view control_id, std::string_view what) noexcept {
    std::array<char, 256> text{};
    std::size_t length = 0U;
    const stx::Array<std::string_view, 3> pieces{std::string_view{"published checking: "}, control_id, what};
    for (const std::string_view piece : pieces.view()) {
        const std::size_t room = text.size() - length;
        const std::size_t taken = piece.size() < room ? piece.size() : room;
        for (std::size_t index = 0U; index < taken; ++index) {
            text[length + index] = piece[index];
        }
        length += taken;
    }
    detail::fail_fast("control.published_checking", std::string_view{text.data(), length});
}

} // namespace

void Control::sample_published_states() {
    detail::tracker::Own& own = detail::tracker::writable_own_facts(*this);
    // Unsampled while the virtual runs: a sample that throws is never read.
    own.states_sampled = false;
    // With the relation facts the parent's geometry wrote (layout study 9.5).
    const AnatomyStateSet states = detail::ControlGeometryAccess::with_facts(*this, anatomy_states());
    own.states = states;
    own.visual_status = visual_status_;
    own.specimen_states = specimen_states_;
    own.application_colours_suspended = application_colours_suspended();
    own.states_sampled = true;
}

void Control::adopt_published_states(const AnatomyStateSet states) noexcept {
    detail::tracker::Own& own = detail::tracker::writable_own_facts(*this);
    own.states = states;
    own.states_sampled = true;
}

AnatomyStateSet Control::published_anatomy_states() const {
    const detail::tracker::Own& own = detail::tracker::own_facts(*this);
    SurfaceRoot* const root = attached_root();
    // Outside the paint pass (control code resolving at any time: measure,
    // a detached control, a read between a write and its settle) and while
    // nothing is sampled, the virtual answers, as before stage B.
    const bool painting = root != nullptr && detail::SurfaceTreeAccess::painting(*root);
    if (!painting || !own.states_sampled) {
        const AnatomyStateSet asked = detail::ControlGeometryAccess::with_facts(*this, anatomy_states());
        return asked;
    }
    if (detail::published_checking()) {
        const AnatomyStateSet asked = detail::ControlGeometryAccess::with_facts(*this, anatomy_states());
        if (!(asked == own.states)) {
            fail_published_check(anatomy().control_id,
                                 std::string_view{" states differ from its published states in the paint pass"});
        }
    }
    return own.states;
}

void Control::sample_geometry_reports() noexcept {
    detail::tracker::Own& own = detail::tracker::writable_own_facts(*this);
    const Insets outsets = effective_visual_outsets();
    const Rect viewport = child_viewport_rectangle();
    own.visual_outsets = outsets;
    own.child_viewport = viewport;
    own.reports_sampled = true;
}

namespace {

// Whether a geometry report read now takes the sample: inside the paint
// pass of the root that indexes the control, with one held.
bool reads_published_reports(const SurfaceRoot* root, const detail::tracker::Own& own) noexcept {
    const bool painting = root != nullptr && detail::SurfaceTreeAccess::painting(*root);
    const bool published = painting && own.reports_sampled;
    return published;
}

} // namespace

void Control::check_published_facts() const {
    const detail::tracker::Own& own = detail::tracker::own_facts(*this);
    if (own.states_sampled && !(anatomy_states() == own.states)) {
        fail_published_check(anatomy().control_id,
                             std::string_view{" states differ from its published states in the paint pass"});
    }
    if (!own.reports_sampled) {
        return;
    }
    if (!(effective_visual_outsets() == own.visual_outsets)) {
        fail_published_check(anatomy().control_id,
                             std::string_view{" visual outsets differ from its published outsets in the paint pass"});
    }
    if (!(child_viewport_rectangle() == own.child_viewport)) {
        fail_published_check(anatomy().control_id,
                             std::string_view{" child viewport differs from its published viewport in the paint pass"});
    }
}

void Control::check_not_presenting(const std::string_view hook) const noexcept {
    const SurfaceRoot* const root = attached_root();
    if (root == nullptr || !detail::SurfaceTreeAccess::presenting(*root)) {
        return;
    }
    fail_published_check(anatomy().control_id, hook);
}

Insets Control::published_visual_outsets() const noexcept {
    const detail::tracker::Own& own = detail::tracker::own_facts(*this);
    if (!reads_published_reports(attached_root(), own)) {
        if (detail::published_checking()) {
            check_not_presenting(" visual outsets asked while presenting");
        }
        const Insets asked = effective_visual_outsets();
        return asked;
    }
    if (detail::published_checking()) {
        const Insets asked = effective_visual_outsets();
        if (!(asked == own.visual_outsets)) {
            fail_published_check(anatomy().control_id,
                                 std::string_view{" visual outsets differ from its published outsets in the paint pass"});
        }
    }
    return own.visual_outsets;
}

Rect Control::published_child_viewport() const noexcept {
    const detail::tracker::Own& own = detail::tracker::own_facts(*this);
    if (!reads_published_reports(attached_root(), own)) {
        if (detail::published_checking()) {
            check_not_presenting(" child viewport asked while presenting");
        }
        const Rect asked = child_viewport_rectangle();
        return asked;
    }
    if (detail::published_checking()) {
        const Rect asked = child_viewport_rectangle();
        if (!(asked == own.child_viewport)) {
            fail_published_check(anatomy().control_id,
                                 std::string_view{" child viewport differs from its published viewport in the paint pass"});
        }
    }
    return own.child_viewport;
}

const detail::tracker::TypeConstants& Control::checked_type_constants() const noexcept {
    const detail::tracker::Own& own = detail::tracker::own_facts(*this);
    if (!own.sampled) {
        // Not yet indexed by a segment: sampled now, as the attach would
        // (the answers are the type's and do not change).
        detail::tracker::Own& sampling = detail::tracker::sampling_own_facts(*this);
        sampling.constants = asked_type_constants();
        sampling.sampled = true;
        return sampling.constants;
    }
    if (detail::published_checking()) {
        const detail::tracker::TypeConstants asked = asked_type_constants();
        const char* const question = differing_type_question(own.constants, asked);
        if (question != nullptr) {
            // The reference failed: the sampled answer is not the
            // virtual's. Named by the control's type and the question.
            std::array<char, 256> text{};
            std::size_t length = 0U;
            const stx::Array<std::string_view, 4> pieces{
                std::string_view{"published checking: "}, anatomy().control_id,
                std::string_view{" answers differently from its sampled answer: "}, std::string_view{question}};
            for (const std::string_view piece : pieces.view()) {
                const std::size_t room = text.size() - length;
                const std::size_t taken = piece.size() < room ? piece.size() : room;
                for (std::size_t index = 0U; index < taken; ++index) {
                    text[length + index] = piece[index];
                }
                length += taken;
            }
            detail::fail_fast("control.published_checking", std::string_view{text.data(), length});
        }
    }
    return own.constants;
}

ScaleFrame Control::content_frame() const noexcept {
    const ScaleFrame frame = detail::ControlTreeAccess::root_content_frame(*this);
    return frame;
}

BorrowedPointer<SurfaceRoot> Control::attached_surface_root() const noexcept {
    SurfaceRoot* const root = attached_root();
    return detail::lend_pointer_through(detail::tracker::link_of(*this).segment, root);
}

BorrowedPointer<SurfaceRoot> Control::surface_root() const noexcept {
    SurfaceRoot* const root = attached_root();
    return detail::lend_pointer_through(detail::tracker::link_of(*this).segment, root);
}

BorrowedPointer<Window> Control::attached_window() const noexcept {
    SurfaceRoot* const root = attached_root();
    Window* const presenting = root == nullptr ? nullptr : detail::SurfaceTreeAccess::presenting_window(*root);
    return detail::lend_pointer_through(detail::tracker::link_of(*this).segment, presenting);
}

BorrowedPointer<Window> Control::window() const noexcept {
    SurfaceRoot* const root = attached_root();
    Window* const presenting = root == nullptr ? nullptr : detail::SurfaceTreeAccess::presenting_window(*root);
    return detail::lend_pointer_through(detail::tracker::link_of(*this).segment, presenting);
}

// A dying control's children, released without recursion. A child this
// list holds last gives its own children to the next frame before it is
// destroyed, so its destructor finds none; a grandchild is released when
// its frame reaches it, by then held by nothing but the frame (the dying
// child's members that also held it have gone with the child). A child
// another owner still holds keeps its children and outlives this parent.
// Either way each released child's observing link is cleared, as its weak
// parent_ expires, so an ancestor walk (absolute_bounds) stops at it
// instead of reading freed memory.
//
// Order: each list is released in painter order, and a child's own
// children after the child, where they used to go inside its destructor,
// before it. A dying control's weak links have expired either way, and no
// Control destructor reads its children, so nothing observes the change.
// use_count() is exact here: a control is owned and released on its
// window's root thread. A weak pointer locked on another thread at this
// instant could keep a child the count called last; that child is then
// left without its children, which go with their dying ancestor.
//
// The storage is one frame per level, maximum_control_tree_depth of them;
// a child found at the last frame with children (which attach_child never
// builds) is released with its children, through its destructor.
void Control::release_children_iteratively(ChildList& children) noexcept {
    struct TeardownFrame final {
        ChildList children;
        std::size_t next_child{0U};
    };
    std::array<TeardownFrame, maximum_control_tree_depth> frames{};
    frames[0].children = std::move(children);
    children.clear();
    std::size_t depth = 1U;
    while (depth > 0U) {
        TeardownFrame& frame = frames[depth - 1U];
        if (frame.next_child == frame.children.size()) {
            // Every element is already empty; the list's storage goes.
            frame.children.clear();
            frame.children.shrink_to_fit();
            frame.next_child = 0U;
            --depth;
            continue;
        }
        Ptr child = std::move(frame.children[frame.next_child]);
        ++frame.next_child;
        if (!child) {
            continue;
        }
        (*child).parent_link_ = nullptr;
        const bool last_owner = child.use_count() == 1;
        if (last_owner && !(*child).children_.empty() && depth < frames.size()) {
            TeardownFrame& below = frames[depth];
            below.children = std::move((*child).children_);
            (*child).children_.clear();
            below.next_child = 0U;
            for (const Ptr& grandchild : below.children) {
                if (grandchild) {
                    (*grandchild).parent_link_ = nullptr;
                }
            }
            ++depth;
        }
        child.reset();
    }
}

double Control::effective_text_scale() const noexcept {
    const double scale = effective_text_scale(TextClass::body);
    return scale;
}

double Control::effective_text_scale(TextClass text_class) const noexcept {
    const std::size_t index = static_cast<std::size_t>(text_class);
    if (index < static_cast<std::size_t>(TextClass::count)) {
        text_classes_read_ = static_cast<std::uint8_t>(text_classes_read_ | (1U << index));
    }
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    if (facts == nullptr) {
        return 1.0;
    }
    const PresentationSettings& presentation = (*facts).presentation;
    // The minimum sizes follow their own factor alone; text follows the
    // text scale and its class's factor.
    if (text_class == TextClass::minimum_size) {
        return presentation.text_classes.minimum_size;
    }
    const double scale = presentation.text_scale * text_class_factor(presentation.text_classes, text_class);
    return scale;
}

double Control::effective_minimum_size_scale() const noexcept {
    const double scale = effective_text_scale(TextClass::minimum_size);
    return scale;
}

bool Control::reads_text_class(TextClass text_class) const noexcept {
    const std::size_t index = static_cast<std::size_t>(text_class);
    if (index >= static_cast<std::size_t>(TextClass::count)) {
        return false;
    }
    const bool read = (text_classes_read_ & (1U << index)) != 0U;
    return read;
}

TextClass Control::text_class_of_font(const FontSpec& font) const noexcept {
    const ThemeTypographyTokens& tokens = product::typography(*this);
    if (font == tokens.caption) {
        return TextClass::caption;
    }
    if (font == tokens.heading || font == tokens.title) {
        return TextClass::title;
    }
    if (font == tokens.monospace) {
        return TextClass::monospace;
    }
    return TextClass::body;
}

namespace {

// Defined below with admit_font's other helpers.
FontContext font_context_of(const Control& control) noexcept;

} // namespace

FontSpec Control::classed_font(FontSpec authored, TextClass text_class) const noexcept {
    authored = admit_font(authored, font_context_of(*this));
    const double scale = effective_text_scale(text_class);
    authored.size *= scale;
    authored.letter_spacing *= scale;
    return authored;
}

namespace {

// Where `control`'s text is drawn, for admit_font: a composite's look and the parts and children
// carrying it are composite; a sub-surface's controls (a root that presents no Window) are the
// program's content; everything else, stock controls and GUI.Forms' own interface, is interface.
FontContext font_context_of(const Control& control) noexcept {
    if (control.look_rules() != nullptr) {
        return FontContext::composite;
    }
    const SurfaceRoot* const root = control.attached_surface_root();
    if (root != nullptr && (*root).presenting_window() == nullptr) {
        return FontContext::content;
    }
    return FontContext::factory_bundle;
}

} // namespace

FontSpec Control::effective_font(FontSpec authored) const noexcept {
    const FontSpec scaled = classed_font(authored, text_class_of_font(authored));
    return scaled;
}

ResolvedFont Control::resolved_text_font(FontSpec own) const noexcept {
    if (font_from_code_) {
        ResolvedFont coded{};
        coded.font = own;
        coded.from_code = true;
        return coded;
    }
    // The theme's answer, whose font fields are the control's kept row; the
    // effective theme keeps the answer with the control's place
    // (Theme::resolve_font).
    const ResolvedFont resolved = product::part_font(*this, own);
    // A style write waiting for the settle keeps the answer from before it.
    // With none from before it (a theme set before the first ask), this
    // answer stands: the settle compares the final state with what the
    // reader was given.
    if (last_text_font_.settle_owed && last_text_font_.answered) {
        return resolved;
    }
    last_text_font_.answered = true;
    last_text_font_.own = own;
    last_text_font_.resolved = resolved;
    return resolved;
}

FontSpec Control::text_font(FontSpec own) const noexcept {
    const ResolvedFont resolved = resolved_text_font(own);
    // The class is the font the control holds, before the theme's fields:
    // a caption stays a caption whatever face the theme gives it.
    const FontSpec scaled = classed_font(resolved.font, text_class_of_font(own));
    return scaled;
}

void Control::set_font_from_code(bool from_code) noexcept {
    font_from_code_ = from_code;
    last_text_font_.answered = false;
}

bool Control::declares_clarity() const noexcept {
    // The theme's answer, from the control's kept row; the effective theme
    // keeps the answer with the control's place (Theme::declares_clarity).
    const bool clear = product::declares_clarity(*this);
    return clear;
}

void Control::refresh_text_font() noexcept {
    // A style fact of the control changed (its classes, inline style, look
    // or theme): its place is made again, and so is every place in its
    // root that is next asked for (style_place.hpp). Nothing resolves
    // here (write, record, settle).
    ++detail::tracker::style_marks(*this).revision;
    advance_style_generation();
    // Whether a layout is owed is the settle's to decide, from the final
    // state (settle_style_layout, called from SurfaceRoot::settle_touch):
    // the write records the mark and keeps the answers from before it.
    last_text_font_.settle_owed = true;
    static_cast<void>(detail::record_arrangement_write(*this));
}

bool Control::record_media_change() noexcept {
    // The window's media changed (a colour scheme switch): a rule under a
    // media query may answer another font or arrangement value. The
    // control's style facts are unchanged, so its place stands and nothing
    // resolves here; the record keeps the answers from before the switch
    // for the settle's decision (settle_style_layout). A control that was
    // given no theme font, or whose font code set, and that holds no
    // arrangement answer owes no decision.
    const bool font_owed = last_text_font_.answered && !font_from_code_;
    const bool arrangement_owed = detail::record_arrangement_write(*this);
    if (!font_owed && !arrangement_owed) {
        return false;
    }
    last_text_font_.settle_owed = true;
    return true;
}

Dirty Control::settle_style_layout() noexcept {
    if (!last_text_font_.settle_owed) {
        return Dirty::none;
    }
    last_text_font_.settle_owed = false;
    // A registered arrangement property whose answer moved owes a layout as
    // a moved font does (product::part_value); one no one has asked for
    // owes nothing.
    const Dirty arrangement = detail::arrangement_answers_moved(*this) ? Dirty::layout : Dirty::none;
    // A font no one has asked the theme for owes nothing.
    if (!last_text_font_.answered) {
        return arrangement;
    }
    const ResolvedFont before = last_text_font_.resolved;
    const ResolvedFont after = resolved_text_font(last_text_font_.own);
    if (after.font == before.font) {
        return arrangement;
    }
    return Dirty::layout;
}

ResolvedTextLayout Control::resolve_text_layout_utf8(
    std::string_view utf8, FontSpec effective) const {
    SurfaceRoot* const owning_root = attached_root();
    return owning_root != nullptr
        ? (*owning_root).resolve_text_layout_utf8(utf8, effective)
        : estimate_text_layout_utf8(utf8, effective);
}

TextExtent Control::measure_text_extent_utf8(
    std::string_view utf8, FontSpec effective) const {
    if (attached_root() == nullptr) {
        return text_extent_of(estimate_text_layout_utf8(utf8, effective));
    }
    const TextExtent extent = (*attached_root()).measure_text_extent_utf8(utf8, effective);
    return extent;
}

TextResolutionStatus Control::fill_line_break_opportunities_utf8(
    std::string_view utf8, std::span<LineBreakOpportunity> opportunities) const {
    if (attached_root() == nullptr) {
        return estimate_line_break_opportunities_utf8(utf8, opportunities);
    }
    const TextResolutionStatus status =
        (*attached_root()).fill_line_break_opportunities_utf8(utf8, opportunities);
    return status;
}

double Control::snap_text_baseline(double logical_baseline) const noexcept {
    return gui_forms::snap_text_baseline(logical_baseline, surface_scale());
}

STXLIB_UNTRACED const Theme& Control::effective_theme() const noexcept {
    const Theme& chosen = chosen_theme();
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    if (facts == nullptr || chosen.supports((*facts).presentation.colour_scheme)) {
        return chosen;
    }
    // GUI.Forms' own theme has both variants; it lives for the program.
    const Theme& fallback = *detail::call_failing_fast("control.fallback_theme", &fallback_theme);
    return fallback;
}

// The nearest override is kept (inherited_values); without one, the
// window's theme override (SurfaceRoot::set_theme_override: the window's
// theme alone), else its application theme, read now, as the topmost
// ancestor shares this control's surface root.
STXLIB_UNTRACED const Theme& Control::chosen_theme() const noexcept {
    const Theme* const nearest = inherited_values().theme_override;
    if (nearest != nullptr) {
        return *nearest;
    }
    // The surface's theme choice, from the segment's header (stage C, 2.8):
    // the window's override, else its resources' application theme.
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    if (facts != nullptr && (*facts).theme_override != nullptr) {
        return *(*facts).theme_override;
    }
    if (facts == nullptr || (*facts).resources == nullptr) {
        return *detail::call_failing_fast("control.default_theme", &default_theme);
    }
    const Theme& application = (*(*facts).resources).theme();
    return application;
}

bool Control::application_colours_suspended() const noexcept {
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    if (facts == nullptr) {
        return false;
    }
    const bool suspended = !chosen_theme().supports((*facts).presentation.colour_scheme);
    return suspended;
}

stxlib::Optional<ThemeRoleColours> Control::theme_role_colours(std::string_view name) const noexcept {
    MediaFacts facts{};
    const detail::tracker::SurfaceFacts* const surface = surface_facts();
    if (surface != nullptr) {
        facts = (*surface).media;
    }
    const Theme& effective = product::theme_of(*this);
    const stxlib::Optional<ThemeRoleColours> from_effective = product::application_role(*this, name, facts);
    if (from_effective.present()) {
        return from_effective;
    }
    const Theme& chosen = chosen_theme();
    if (&chosen == &effective) {
        return stxlib::Optional<ThemeRoleColours>::none();
    }
    const HighContrastPalette palette = high_contrast_palette_of(visual_context());
    const stxlib::Optional<ThemeRoleColours> from_chosen = chosen.application_role(name, facts, palette);
    return from_chosen;
}

void Control::warn_inline_colour(std::string_view property) const {
    theme_language::ThemeDiagnostic warning{};
    warning.code = theme_language::DiagnosticCode::inline_colour;
    warning.file = "inline:" + std::string(stable_id().value());
    warning.property = std::string(property);
    warning.detail = "set the color in the theme, with a light and a dark variant";
    theme_language::ThemeDiagnosticList list{};
    list.add(std::move(warning));
    theme_language::write_theme_diagnostics(list, stderr);
}

const Theme& Control::inherited_theme() const noexcept {
    if (const Ptr visual_parent = parent_.lock()) {
        return (*visual_parent).effective_theme();
    }
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        return (*owning_root).theme();
    }
    return *detail::call_failing_fast("control.default_theme", &default_theme);
}

const KeyMap& Control::effective_key_map() const noexcept {
    // Made once, on first use; never modified.
    // Never destroyed (rule 1: process termination releases none of our state).
    static const KeyMap* const detached_key_map =
        detail::call_failing_fast("control.detached_key_map", &make_detached_key_map);
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        return (*owning_root).key_map();
    }
    return *detached_key_map;
}

const HostLocale& Control::effective_locale() const noexcept {
    // Made once, on first use; never modified.
    // Never destroyed (rule 1: process termination releases none of our state).
    static const HostLocale* const detached_locale =
        detail::call_failing_fast("control.detached_locale", &make_detached_locale);
    if (attached_root() == nullptr) {
        return *detached_locale;
    }
    const std::shared_ptr<ApplicationResources> shared = (*attached_root()).resources();
    // The window holds its resources for as long as the control is
    // attached to it, so the reference outlives this local pointer.
    if (shared) {
        return (*shared).locale();
    }
    return *detached_locale;
}

std::uint64_t Control::effective_locale_generation() const noexcept {
    if (attached_root() == nullptr) {
        return 0U;
    }
    const std::shared_ptr<ApplicationResources> shared = (*attached_root()).resources();
    if (!shared) {
        return 0U;
    }
    const std::uint64_t generation = (*shared).locale_generation();
    return generation;
}

void Control::set_theme_override(std::shared_ptr<const Theme> theme) {
    require_mutable();
    if (!theme) {
        throw std::invalid_argument("control theme override may not be null");
    }
    if ((*theme).definition().rule_set != ThemeRuleSet::program) {
        throw std::invalid_argument("a user theme is not a control theme override");
    }
    if (theme_override_ == theme) {
        return;
    }
    std::vector<detail::InlineRestyle> restyles{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    if (!collect_inline_restyles(*theme, restyles, diagnostics)) {
        throw std::invalid_argument(detail::inline_restyle_refusal("control theme override", diagnostics));
    }
    theme_override_ = std::move(theme);
    advance_inherited_generation();
    commit_inline_restyles(restyles);
    prepare_composite_looks();
    invalidate_subtree(invalidation::conservative_subtree);
}

void Control::clear_theme_override() {
    require_mutable();
    if (!theme_override_) {
        return;
    }
    std::vector<detail::InlineRestyle> restyles{};
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    if (!collect_inline_restyles(inherited_theme(), restyles, diagnostics)) {
        throw std::invalid_argument(detail::inline_restyle_refusal("control theme override removal", diagnostics));
    }
    theme_override_.reset();
    advance_inherited_generation();
    commit_inline_restyles(restyles);
    prepare_composite_looks();
    invalidate_subtree(invalidation::conservative_subtree);
}

bool Control::collect_inline_restyles(const Theme& theme, std::vector<detail::InlineRestyle>& restyles,
                                      std::vector<ThemeCompileDiagnostic>& diagnostics) {
    const std::uint64_t serial = theme.engine().rules().serial();
    // This control and, in pre-order, every descendant that takes the
    // theme (a subtree under its own override is skipped whole), walked in
    // fixed storage (the depth rule); compiling changes no child list.
    detail::SubtreeWalk walk(*this);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        Control& control = *current;
        if (current != this && control.theme_override_) {
            walk.skip_children();
            continue;
        }
        if (control.inline_style_ == nullptr || !(*control.inline_style_).theme_bound ||
            (*control.inline_style_).rules.theme_serial() == serial) {
            continue;
        }
        const std::string file = "inline:" + std::string(control.stable_id().value());
        std::shared_ptr<const detail::ControlInlineStyle> compiled = detail::restyled_inline_style(
            *control.inline_style_, control.anatomy(), control.stable_id().value(), file, theme, diagnostics);
        if (compiled == nullptr) {
            return false;
        }
        restyles.push_back(detail::InlineRestyle{.control = current, .style = std::move(compiled)});
    }
    return true;
}

void Control::commit_inline_restyles(std::vector<detail::InlineRestyle>& restyles) {
    for (detail::InlineRestyle& restyle : restyles) {
        (*restyle.control).inline_style_ = std::move(restyle.style);
        (*restyle.control).inline_style_lender_.invalidate();
        (*restyle.control).refresh_text_font();
        (*restyle.control).invalidate(invalidation::content);
    }
    restyles.clear();
}

void Control::refresh_inline_style() {
    if (inline_style_ == nullptr || !(*inline_style_).theme_bound) {
        return;
    }
    // The theme the inline style compiles against (its own work, not a look).
    const Theme& theme = product::theme_of(*this);
    if ((*inline_style_).rules.theme_serial() == theme.engine().rules().serial()) {
        return;
    }
    const std::string file = "inline:" + std::string(stable_id().value());
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::shared_ptr<const detail::ControlInlineStyle> compiled =
        detail::restyled_inline_style(*inline_style_, anatomy(), stable_id().value(), file, theme, diagnostics);
    if (compiled == nullptr) {
        // Kept as it was, with one log line (owner, 2026-10-31).
        const std::string line = detail::inline_restyle_kept(file, diagnostics);
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "%s\n", line.c_str()));
        return;
    }
    inline_style_ = std::move(compiled);
    inline_style_lender_.invalidate();
    refresh_text_font();
    invalidate(invalidation::content);
}

namespace detail {

struct ControlThemeSheet final : public LibraryAllocated {
    std::string text{};
    std::string name{};
    // Whether the sheet waits for an attachment to compile.
    bool pending{};
    // The override the sheet set (compared with theme_override_ before the
    // sheet removes it), and the resources it was compiled into.
    std::shared_ptr<const Theme> theme{};
    std::weak_ptr<ApplicationResources> compiled_for{};
    Event<const ThemeCompileResult&> compiled{};
};

} // namespace detail

bool Control::set_theme_sheet(std::string_view text, std::string_view name) {
    require_mutable();
    if (text.empty()) {
        if (theme_sheet_ == nullptr) {
            return false;
        }
        const bool sheet_override = (*theme_sheet_).theme != nullptr && theme_override_ == (*theme_sheet_).theme;
        (*theme_sheet_).text.clear();
        (*theme_sheet_).pending = false;
        (*theme_sheet_).theme.reset();
        (*theme_sheet_).compiled_for.reset();
        if (sheet_override) {
            clear_theme_override();
        }
        return false;
    }
    if (theme_sheet_ == nullptr) {
        theme_sheet_ = std::make_unique<detail::ControlThemeSheet>();
    }
    (*theme_sheet_).text.assign(text);
    (*theme_sheet_).name.assign(name);
    const bool applied = compile_theme_sheet();
    return applied;
}

bool Control::set_theme_overrides(const ThemeOverrides& overrides) {
    const std::string sheet = overrides.sheet_text();
    const bool applied = set_theme_sheet(sheet, "overrides");
    return applied;
}

std::string_view Control::theme_sheet() const noexcept {
    if (theme_sheet_ == nullptr) {
        return {};
    }
    const std::string_view text((*theme_sheet_).text);
    return text;
}

bool Control::theme_sheet_pending() const noexcept {
    const bool pending = theme_sheet_ != nullptr && (*theme_sheet_).pending;
    return pending;
}

Event<const ThemeCompileResult&>& Control::theme_sheet_compiled() {
    if (theme_sheet_ == nullptr) {
        theme_sheet_ = std::make_unique<detail::ControlThemeSheet>();
    }
    return (*theme_sheet_).compiled;
}

bool Control::theme_sheet_due() const noexcept {
    if (theme_sheet_ == nullptr || (*theme_sheet_).text.empty()) {
        return false;
    }
    if ((*theme_sheet_).pending) {
        return true;
    }
    const SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr) {
        return false;
    }
    const std::shared_ptr<ApplicationResources> current = (*root).resources();
    const std::shared_ptr<ApplicationResources> compiled = (*theme_sheet_).compiled_for.lock();
    const bool other_resources = current != nullptr && current != compiled;
    return other_resources;
}

bool Control::compile_theme_sheet() {
    detail::ControlThemeSheet& sheet = *theme_sheet_;
    const SurfaceRoot* const root = attached_surface_root();
    const std::shared_ptr<ApplicationResources> resources = root != nullptr ? (*root).resources() : nullptr;
    if (resources == nullptr) {
        sheet.pending = true;
        return false;
    }
    sheet.pending = false;
    const ThemePackage package = theme_sheet_package(sheet.text, sheet.name);
    // The application's control types, effects and primitives: the types
    // its program theme was compiled with (the stock ones and the
    // program's own), the process's installed effects, and the program
    // theme's primitives or else the installed ones. Each outlives the
    // sheet's theme: the record is the program theme's, the registries the
    // process's or the program's.
    const Theme& program = (*resources).program_theme();
    const detail::ThemeSourceRecord& record = detail::ThemeAccess::source(program);
    // And the control's own type, where those lack it, so that its sheet
    // may name it.
    std::vector<ControlAnatomy> controls{};
    if (record.controls.empty()) {
        const std::span<const ControlAnatomy> stock = stock_control_anatomies();
        controls.assign(stock.begin(), stock.end());
    } else {
        controls = record.controls;
    }
    const ControlAnatomy& own = anatomy();
    bool listed = false;
    for (const ControlAnatomy& control : controls) {
        if (control.control_id == own.control_id) {
            listed = true;
        }
    }
    if (!listed) {
        controls.push_back(own);
    }
    ThemeCompileOptions options{};
    options.controls = controls;
    options.effects = installed_effect_registry();
    options.primitives = &detail::sheet_primitive_registry(program.engine().registry());
    // A sheet names no installed package: an empty library.
    const ThemeLibrary library{};
    ThemeCompileResult result = (*resources).compile_theme_package(package, library, options);
    bool applied = false;
    if (result.succeeded()) {
        const std::shared_ptr<const Theme> theme = result.theme();
        try {
            set_theme_override(theme);
            sheet.theme = theme;
            sheet.compiled_for = resources;
            applied = true;
        } catch (const std::invalid_argument& refusal) {
            // An inline style of the subtree does not compile against it.
            ThemeCompileDiagnostic diagnostic{};
            diagnostic.code = "E000";
            diagnostic.name = "inline_style_refused";
            diagnostic.severity = ThemeDiagnosticSeverity::error;
            diagnostic.file = sheet.name;
            diagnostic.detail = refusal.what();
            std::vector<ThemeCompileDiagnostic> diagnostics{};
            diagnostics.push_back(std::move(diagnostic));
            result = ThemeCompileResult::refused(std::move(diagnostics));
        }
    }
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), sheet.compiled, result)) {
        return false;
    }
    return applied;
}

void Control::set_authored_surface_material(SurfaceMaterial material) {
    require_mutable();
    if (!valid_surface_material(material)) {
        throw std::invalid_argument("control authored surface material is invalid");
    }
    validate_authored_surface_material_images(material);
    if (authored_surface_material_ && *authored_surface_material_ == material) {
        return;
    }
    authored_surface_material_ = std::move(material);
    invalidate(Dirty::paint);
}

void Control::clear_authored_surface_material() {
    require_mutable();
    if (!authored_surface_material_) {
        return;
    }
    authored_surface_material_.reset();
    invalidate(Dirty::paint);
}

stxlib::Optional<Color> Control::ambient_back_color() const noexcept {
    const stxlib::Optional<Color> colour = inherited_values().back_color;
    return colour;
}

stxlib::Optional<Color> Control::ambient_fore_color() const noexcept {
    const stxlib::Optional<Color> colour = inherited_values().fore_color;
    return colour;
}

void Control::set_owned_decorations(
    const OwnerDecorationRecipe* decorations, std::size_t decoration_count) {
    require_mutable();
    constexpr std::size_t maximum_owner_decorations = 8U;
    if (decoration_count > maximum_owner_decorations ||
        (decoration_count != 0U && decorations == nullptr)) {
        throw std::invalid_argument(
            "control owned decorations require zero through eight pointer/count recipes");
    }
    std::vector<OwnerDecorationRecipe> candidate;
    if (decoration_count != 0U) {
        candidate.assign(decorations, decorations + decoration_count);
    }
    for (const OwnerDecorationRecipe& decoration : candidate) {
        const bool valid_layer =
            decoration.layer == OwnerDecorationLayer::before_content ||
            decoration.layer == OwnerDecorationLayer::after_content;
        const bool horizontal = decoration.left.present() !=
            decoration.right.present();
        const bool vertical = decoration.top.present() !=
            decoration.bottom.present();
        const stxlib::Optional<double>* offsets[]{
            &decoration.left, &decoration.top,
            &decoration.right, &decoration.bottom,
        };
        bool valid_offsets = true;
        for (const stxlib::Optional<double>* offset : offsets) {
            const double* const given = (*offset).value();
            if (given != nullptr && (!std::isfinite(*given) || std::abs(*given) > 4096.0)) {
                valid_offsets = false;
            }
        }
        const stxlib::Optional<MaterialBorder>* borders[]{
            &decoration.border_edges.top, &decoration.border_edges.right,
            &decoration.border_edges.bottom, &decoration.border_edges.left,
        };
        bool valid_borders = !decoration.border_edges.empty();
        for (const stxlib::Optional<MaterialBorder>* border : borders) {
            const MaterialBorder* const present = (*border).value();
            if (present != nullptr &&
                (!std::isfinite((*present).width) ||
                 (*present).width <= 0.0 ||
                 (*present).width > 64.0)) {
                valid_borders = false;
            }
        }
        if (!valid_layer || !std::isfinite(decoration.size.width) ||
            !std::isfinite(decoration.size.height) ||
            decoration.size.width <= 0.0 || decoration.size.height <= 0.0 ||
            decoration.size.width > 4096.0 ||
            decoration.size.height > 4096.0 || !horizontal || !vertical ||
            !valid_offsets || !std::isfinite(decoration.rotation_degrees) ||
            std::abs(decoration.rotation_degrees) > 360.0 || !valid_borders) {
            throw std::invalid_argument(
                "control owned decoration recipe is outside bounded geometry");
        }
    }
    if (owned_decorations_ == candidate) {
        return;
    }
    owned_decorations_ = std::move(candidate);
    invalidate(Dirty::paint);
}

void Control::clear_owned_decorations() {
    set_owned_decorations(nullptr, 0U);
}

void Control::validate_authored_surface_material_images(
    const SurfaceMaterial& material) const {
    if (attached_root() == nullptr) {
        return;
    }
    for (const MaterialFillLayer& fill : material.fills) {
        if (fill.kind != MaterialFillKind::image) {
            continue;
        }
        const stxlib::Optional<ImageResourceView> resource =
            (*attached_root()).image_resources().find(fill.image);
        if (resource.absent() ||
            static_cast<double>(((*resource.value())).metadata.width) !=
                fill.image_pixel_size.width ||
            static_cast<double>(((*resource.value())).metadata.height) !=
                fill.image_pixel_size.height) {
            throw std::invalid_argument(
                "control authored surface image is missing or has stale pixel geometry");
        }
    }
}

void Control::set_visual_status(ControlVisualStatus status) {
    require_mutable();
    if (status != ControlVisualStatus::normal &&
        status != ControlVisualStatus::pending &&
        status != ControlVisualStatus::invalid) {
        throw std::invalid_argument("control visual status is invalid");
    }
    if (visual_status_ == status) {
        return;
    }
    visual_status_ = status;
    invalidate(Dirty::paint | Dirty::semantics);
}

namespace {

bool anatomy_declares(const ControlAnatomy& anatomy, AnatomyState state) noexcept {
    for (const AnatomyState declared : anatomy.states) {
        if (declared == state) {
            return true;
        }
    }
    return false;
}

// The custom state indices an AnatomyStateSet can hold (its custom bits).
constexpr std::size_t custom_state_capacity = maximum_custom_states;
static_assert(custom_state_capacity <= 16U, "AnatomyStateSet holds 16 custom states");

} // namespace

// Validates the whole set against the declaration before storing it.
void Control::set_specimen_states(AnatomyStateSet shown) {
    require_mutable();
    const ControlAnatomy& declared = anatomy();
    const std::size_t standard_count = static_cast<std::size_t>(AnatomyState::count);
    for (std::size_t index = 0; index < standard_count; ++index) {
        const AnatomyState state = static_cast<AnatomyState>(index);
        if (!shown.contains(state) || anatomy_declares(declared, state)) {
            continue;
        }
        std::string message = "specimen state is not declared by the control: ";
        message += anatomy_state_name(state);
        throw std::invalid_argument(message);
    }
    const std::size_t custom_count = declared.custom_states.size();
    for (std::size_t index = custom_count; index < custom_state_capacity; ++index) {
        const CustomStateIndex state{static_cast<std::uint8_t>(index)};
        if (shown.contains(state)) {
            throw std::invalid_argument("specimen custom state is not declared by the control");
        }
    }
    if (specimen_states_ == shown) {
        return;
    }
    specimen_states_ = shown;
    invalidate(Dirty::paint);
}

ControlVisualContext Control::visual_context(VisualInteraction interaction) const noexcept {
    // Specimen states (set_specimen_states) join the control's own.
    const bool hovered = interaction.hovered || specimen_states_.contains(AnatomyState::hot);
    const bool pressed = interaction.pressed || specimen_states_.contains(AnatomyState::pressed);
    const bool shown_disabled = specimen_states_.contains(AnatomyState::disabled);
    const bool shown_deactivated = specimen_states_.contains(AnatomyState::deactivated);
    ControlVisualContext result;
    result.selected = interaction.selected || specimen_states_.contains(AnatomyState::selected);
    result.focused = interaction.focused || specimen_states_.contains(AnatomyState::focused) ||
                     specimen_states_.contains(AnatomyState::focus_visible);
    result.defaulted = interaction.defaulted;
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    result.high_contrast = facts != nullptr && (*facts).presentation.high_contrast;
    result.dark = facts != nullptr && (*facts).presentation.colour_scheme == ColourScheme::dark;
    // The theme's records in the palette the host reports now, made on
    // first ask: a control attached or created under it takes it at once.
    if (result.high_contrast && (*facts).resources != nullptr) {
        result.host_high_contrast = (*(*facts).resources).host_high_contrast(product::theme_of(*this));
    }
    if (!effectively_enabled() || shown_disabled) {
        result.surface = ControlSurfaceState::disabled;
    } else if (visual_status_ == ControlVisualStatus::invalid) {
        result.surface = ControlSurfaceState::invalid;
    } else if (visual_status_ == ControlVisualStatus::pending) {
        result.surface = ControlSurfaceState::pending;
    } else if (pressed) {
        result.surface = ControlSurfaceState::pressed;
    } else if (hovered) {
        result.surface = ControlSurfaceState::hot;
    } else if (shown_deactivated || (facts != nullptr && !(*facts).active)) {
        result.surface = ControlSurfaceState::deactivated;
    }
    return result;
}

void Control::write_view(const decltype(tag)&, std::any incoming) {
    require_mutable();
    tag_ = std::move(incoming);
}

std::any Control::read_view(const decltype(tag)&) const {
    std::any held = tag_;
    return held;
}

void Control::write_help_field(std::string detail::ControlHelpFields::* slot, LocaleField field,
                               std::string incoming) {
    require_mutable();
    const stxlib::Optional<LocaleRefusal> refusal = check_locale_value(field, incoming);
    if (refusal.present()) {
        throw std::invalid_argument("GUI.Forms " + std::string(locale_field_name(field)) +
                                    " refused: " + std::string(locale_refusal_name((*refusal.value()))));
    }
    if (help_fields_ == nullptr) {
        if (incoming.empty()) {
            return;
        }
        help_fields_ = std::make_unique<detail::ControlHelpFields>();
    }
    std::string& stored = (*help_fields_).*slot;
    if (stored == incoming) {
        return;
    }
    stored = std::move(incoming);
    const detail::ControlHelpFields& fields = *help_fields_;
    if (fields.help_line.empty() && fields.help.empty() && fields.keywords.empty()) {
        help_fields_.reset();
    }
    invalidate(Dirty::semantics);
}

void Control::write_view(const decltype(help_line)&, std::string incoming) {
    write_help_field(&detail::ControlHelpFields::help_line, LocaleField::help_line, std::move(incoming));
}

std::string Control::read_view(const decltype(help_line)&) const {
    std::string held = help_fields_ != nullptr ? (*help_fields_).help_line : std::string{};
    return held;
}

void Control::write_view(const decltype(help)&, std::string incoming) {
    write_help_field(&detail::ControlHelpFields::help, LocaleField::help, std::move(incoming));
}

std::string Control::read_view(const decltype(help)&) const {
    std::string held = help_fields_ != nullptr ? (*help_fields_).help : std::string{};
    return held;
}

void Control::write_view(const decltype(keywords)&, std::string incoming) {
    write_help_field(&detail::ControlHelpFields::keywords, LocaleField::keywords, std::move(incoming));
}

std::string Control::read_view(const decltype(keywords)&) const {
    std::string held = help_fields_ != nullptr ? (*help_fields_).keywords : std::string{};
    return held;
}

void Control::write_view(const decltype(language)&, std::string incoming) {
    set_semantic_language(std::move(incoming));
}

std::string Control::read_view(const decltype(language)&) const {
    std::string held = semantic_facts_ != nullptr ? (*semantic_facts_).language : std::string{};
    return held;
}

void Control::write_view(const decltype(required)&, bool incoming) {
    set_semantic_required(incoming);
}

bool Control::read_view(const decltype(required)&) const {
    const bool held = semantic_facts_ != nullptr && (*semantic_facts_).required;
    return held;
}

void Control::write_view(const decltype(landmark)&, SemanticLandmark incoming) {
    set_semantic_landmark(incoming);
}

SemanticLandmark Control::read_view(const decltype(landmark)&) const {
    const SemanticLandmark held = semantic_facts_ != nullptr ? (*semantic_facts_).landmark : SemanticLandmark::none;
    return held;
}

namespace {

// define_bindable_property's checks, shared with the property tables:
// returns `descriptor` with its registered name, converted default and
// standard values, and resettable and change_notifications derived from
// `operations`. Throws std::invalid_argument on a failed check.
PropertyDescriptor checked_property_descriptor(PropertyDescriptor descriptor, PropertyOperations operations) {
    // Any spelling is accepted; the property is registered under its stored
    // snake_case name.
    const std::string canonical = registered_name(descriptor.name);
    if (!is_registered_name(canonical)) {
        throw std::invalid_argument(
            "GUI.Forms property name must convert to a snake_case registered name");
    }
    descriptor.name = canonical;
    if (!descriptor.readable && !descriptor.writable) {
        throw std::invalid_argument(
            "GUI.Forms property must be readable or writable");
    }
    if (!valid_binding_value_kind(descriptor.kind)) {
        throw std::invalid_argument(
            "GUI.Forms property value kind is invalid");
    }
    if ((descriptor.kind == BindingValueKind::enumeration) !=
        static_cast<bool>(descriptor.enumeration) ||
        (descriptor.enumeration &&
         !valid_property_enum_descriptor(*descriptor.enumeration))) {
        throw std::invalid_argument(
            "GUI.Forms enumeration property requires one valid enum descriptor");
    }
    if (!validate_utf8(descriptor.converter_name).valid() ||
        !validate_utf8(descriptor.editor_name).valid() ||
        !validate_utf8(descriptor.standard_values_provider_name).valid() ||
        descriptor.converter_name.size() > 256U ||
        descriptor.editor_name.size() > 256U ||
        descriptor.standard_values_provider_name.size() > 256U) {
        throw std::invalid_argument(
            "GUI.Forms property service names must be bounded valid UTF-8");
    }
    if (descriptor.standard_values.size() > maximum_property_standard_values ||
        (descriptor.standard_values_exclusive &&
         descriptor.standard_values.empty() &&
         descriptor.standard_values_provider_name.empty())) {
        throw std::invalid_argument(
            "GUI.Forms property standard-value contract is invalid or unbounded");
    }
    std::vector<BindingValue> normalized_standard_values;
    normalized_standard_values.reserve(descriptor.standard_values.size());
    for (const BindingValue& standard : descriptor.standard_values) {
        const std::optional<BindingValue> converted = convert_property_value(standard, descriptor);
        if (!converted ||
            std::find(normalized_standard_values.begin(),
                      normalized_standard_values.end(), *converted) !=
                normalized_standard_values.end()) {
            throw std::invalid_argument(
                "GUI.Forms property standard values must be unique and convertible");
        }
        normalized_standard_values.push_back(*converted);
    }
    descriptor.standard_values = std::move(normalized_standard_values);
    if (descriptor.readable && !operations.read) {
        throw std::invalid_argument(
            "GUI.Forms readable property requires a getter");
    }
    if (descriptor.writable && !operations.write) {
        throw std::invalid_argument(
            "GUI.Forms writable property requires a setter");
    }
    if (descriptor.serialization_visibility !=
            PropertySerializationVisibility::hidden &&
        descriptor.serialization_visibility !=
            PropertySerializationVisibility::visible &&
        descriptor.serialization_visibility !=
            PropertySerializationVisibility::content) {
        throw std::invalid_argument(
            "GUI.Forms property serialization visibility is invalid");
    }
    if (without_dirty(descriptor.invalidation_effects,
                      invalidation::conservative_subtree) != Dirty::none) {
        throw std::invalid_argument(
            "GUI.Forms property declares unknown invalidation effects");
    }
    if (descriptor.default_value) {
        const std::optional<BindingValue> converted = convert_property_value(
            *descriptor.default_value, descriptor);
        if (!converted) {
            throw std::invalid_argument(
                "GUI.Forms property default cannot convert to its declared kind");
        }
        descriptor.default_value = *converted;
    }
    descriptor.resettable = operations.reset ||
        (descriptor.writable && descriptor.default_value.has_value());
    descriptor.change_notifications =
        operations.change_event;
    return descriptor;
}

} // namespace

namespace detail {

void fail_property_override() noexcept {
    fail_fast("property_table.override", "a property entry override names no base entry");
}

} // namespace detail

PropertyDescriptor property_table_descriptor(PropertyDescriptor descriptor, PropertyOperations operations) {
    PropertyDescriptor checked = checked_property_descriptor(std::move(descriptor), operations);
    return checked;
}

void Control::define_bindable_property(BindableProperty property) {
    const PropertyOperations operations{static_cast<bool>(property.get), static_cast<bool>(property.set),
                                        static_cast<bool>(property.reset),
                                        static_cast<bool>(property.connect_changed)};
    property.descriptor = checked_property_descriptor(std::move(property.descriptor), operations);
    const std::string canonical = property.descriptor.name;
    // Derived stock controls may replace a base descriptor when they own a
    // more specific implementation of the same canonical property.
    bindable_properties_.insert_or_assign(canonical, std::move(property));
}

void Control::clear_bindable_properties() {
    require_mutable();
    bindable_properties_.clear();
}

const BindableProperty* Control::find_bindable_property(
    std::string_view name) const {
    const BindablePropertyMap::const_iterator found =
        bindable_properties_.find(registered_name(name));
    return found == bindable_properties_.end() ||
            !(*found).second.descriptor.bindable
        ? nullptr : &(*found).second;
}

bool Control::has_bindable_property(std::string_view name) const {
    if (find_bindable_property(name) != nullptr) {
        return true;
    }
    const std::string canonical = registered_name(name);
    if (bindable_properties_.find(canonical) != bindable_properties_.end()) {
        return false;
    }
    const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
    const bool bindable = entry != nullptr && (*entry).describe().bindable;
    return bindable;
}

std::vector<std::string> Control::bindable_property_names() const {
    const std::vector<PropertyDescriptor> descriptors = property_descriptors();
    std::vector<std::string> result;
    result.reserve(descriptors.size());
    for (const PropertyDescriptor& descriptor : descriptors) {
        if (descriptor.bindable) {
            result.push_back(descriptor.name);
        }
    }
    return result;
}

std::optional<PropertyDescriptor> Control::property_descriptor(
    std::string_view name) const {
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::const_iterator found = bindable_properties_.find(canonical);
    if (found != bindable_properties_.end()) {
        return (*found).second.descriptor;
    }
    const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
    if (entry == nullptr) {
        return std::nullopt;
    }
    return (*entry).describe();
}

namespace {

bool descriptor_name_less(const PropertyDescriptor& left, const PropertyDescriptor& right) {
    return left.name < right.name;
}

} // namespace

std::vector<PropertyDescriptor> Control::property_descriptors() const {
    // The registry's descriptors, then the table's that no registration
    // replaces, in registered-name order (the registry's own order). The
    // registry and the descriptors are the library's own retained state:
    // a length_error while copying them is a size no write can make (a
    // corrupted container or string header), a defect, so it fails fast
    // instead of the whole list throwing on every later call (bit-flip
    // run 7, F2).
    try {
        std::vector<PropertyDescriptor> result = collect_property_descriptors();
        return result;
    } catch (const std::length_error&) {
        fail_impossible_retained_size("the property registry");
    }
}

std::vector<PropertyDescriptor> Control::collect_property_descriptors() const {
    const std::span<const PropertyEntry> table = property_table();
    std::vector<PropertyDescriptor> result;
    result.reserve(bindable_properties_.size() + table.size());
    for (const std::pair<const std::string, BindableProperty>& property_entry :
         bindable_properties_) {
        const BindableProperty& property = property_entry.second;
        result.push_back(property.descriptor);
    }
    if (table.empty()) {
        return result;
    }
    for (const PropertyEntry& entry : table) {
        if (bindable_properties_.find(std::string(entry.name)) != bindable_properties_.end()) {
            continue;
        }
        result.push_back(entry.describe());
    }
    std::sort(result.begin(), result.end(), descriptor_name_less);
    return result;
}

std::span<const ChildPropertyEntry> Control::child_property_table() const noexcept {
    return {};
}

std::vector<PropertyDescriptor> Control::child_property_descriptors() const {
    const std::span<const ChildPropertyEntry> table = child_property_table();
    std::vector<PropertyDescriptor> descriptors{};
    descriptors.reserve(table.size());
    for (const ChildPropertyEntry& entry : table) {
        descriptors.push_back(entry.describe());
    }
    return descriptors;
}

namespace {

// The entry of `table` registered as `name` (either spelling), or null.
[[nodiscard]] const ChildPropertyEntry* find_child_property_entry(std::span<const ChildPropertyEntry> table,
                                                                  std::string_view name) {
    const std::string canonical = registered_name(name);
    for (const ChildPropertyEntry& entry : table) {
        if (entry.name == canonical) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

void Control::require_direct_child(const Control& child) const {
    if (!child.is_alive() || child.parent_.lock().get() != this) {
        throw std::invalid_argument("GUI.Forms child property requires a live direct child");
    }
}

void Control::child_leaving(const Control& child) noexcept {
    static_cast<void>(child);
}

std::optional<BindingValue> Control::child_property_value(const Control& child, std::string_view name) const {
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "child property query");
    }
    require_direct_child(child);
    const ChildPropertyEntry* const entry = find_child_property_entry(child_property_table(), name);
    if (entry == nullptr) {
        return std::nullopt;
    }
    std::optional<BindingValue> value = read_child_property_entry(*this, child, *entry);
    return value;
}

void Control::set_child_property_value(const Control& child, std::string_view name, const BindingValue& value) {
    require_mutable();
    require_direct_child(child);
    const ChildPropertyEntry* const entry = find_child_property_entry(child_property_table(), name);
    if (entry == nullptr) {
        throw std::invalid_argument("GUI.Forms container provides no child property " + std::string(name));
    }
    write_child_property_entry(*this, child, *entry, value);
}

bool Control::reset_child_property(const Control& child, std::string_view name) {
    require_mutable();
    require_direct_child(child);
    const ChildPropertyEntry* const entry = find_child_property_entry(child_property_table(), name);
    if (entry == nullptr) {
        return false;
    }
    const bool reset = reset_child_property_entry(*this, child, *entry);
    return reset;
}

bool Control::should_serialize_child_property(const Control& child, std::string_view name) const {
    require_direct_child(child);
    const ChildPropertyEntry* const entry = find_child_property_entry(child_property_table(), name);
    if (entry == nullptr) {
        return false;
    }
    const bool serialized = child_property_entry_should_serialize(*this, child, *entry);
    return serialized;
}

std::optional<BindingValue> Control::property_value(std::string_view name) const {
    if (!is_alive()) {
        throw std::logic_error("GUI.Forms cannot query a disposed control property");
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "control property query");
    }
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::const_iterator found = bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            return std::nullopt;
        }
        // A table entry reads the library's own retained state. Its read
        // throws length_error only for a stored size no write can make (a
        // container header with a flipped bit): a defect, which fails fast
        // instead of throwing on every later read (bit-flip run 7, F2).
        try {
            std::optional<BindingValue> table_value = read_property_entry(*this, *entry);
            return table_value;
        } catch (const std::length_error&) {
            fail_impossible_retained_size(canonical);
        }
    }
    if (!(*found).second.descriptor.readable || !(*found).second.get) {
        return std::nullopt;
    }
    const PropertyRegistration::Getter getter = (*found).second.get;
    // The getter is application code: its std::exception reaches the caller
    // (the gate relays it); anything else fails fast.
    BindingValue value{};
    if (!detail::call_out_relaying_for(detail::CallOutCaller::of(*this), value, "control.property_get", getter)) {
        return std::nullopt;
    }
    // The getter is application code and may have removed or redefined this
    // registration (A-gf-core-03-F4), so `found` is not read after it: the
    // property is looked up again and the value checked against what is
    // registered now.
    const BindablePropertyMap::const_iterator current = bindable_properties_.find(canonical);
    if (current == bindable_properties_.end()) {
        throw std::logic_error("GUI.Forms property getter removed its own property: " + canonical);
    }
    const PropertyDescriptor* const descriptor = &(*current).second.descriptor;
    const std::optional<BindingValue> normalized = convert_property_value(value, *descriptor);
    if (!normalized || !valid_property_value_tree(*normalized)) {
        throw std::logic_error(
            "GUI.Forms property getter violated its declared schema: " + (*descriptor).name);
    }
    return normalized;
}

void Control::set_property_value(std::string_view name, BindingValue value) {
    require_mutable();
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::iterator found =
        bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            throw std::invalid_argument("GUI.Forms property is not registered: " + canonical);
        }
        write_property_entry(*this, *entry, value);
        return;
    }
    // Audit A2: only the callable that runs is copied (it may remove its
    // own registration); the descriptor is read in place before it runs.
    const PropertyRegistration& registration = (*found).second;
    if (!registration.descriptor.writable || !registration.set) {
        throw std::logic_error("GUI.Forms property is read-only: " +
                               registration.descriptor.name);
    }
    const std::optional<BindingValue> converted = convert_property_value(
        value, registration.descriptor);
    if (!converted) {
        throw std::invalid_argument(
            "GUI.Forms property value cannot convert to its declared kind: " +
            registration.descriptor.name);
    }
    const PropertyRegistration::Setter setter = registration.set;
    // Application code: a setter refusing the value with a std::exception
    // refuses it to the caller (relayed through the gate).
    detail::call_out_last_relaying("control.property_set", setter, *converted);
}

SubscriptionToken Control::subscribe_property_changed(
    std::string_view name, Component& owner, std::function<void()> changed) {
    require_mutable();
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::iterator found =
        bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            throw std::invalid_argument("GUI.Forms property is not registered: " + canonical);
        }
        SubscriptionToken token = connect_property_entry(*this, *entry, owner, std::move(changed));
        return token;
    }
    const PropertyRegistration::ChangeConnector connector =
        (*found).second.connect_changed;
    if (!connector || !changed) {
        return SubscriptionToken{};
    }
    // Application code: its std::exception reaches the caller (relayed).
    SubscriptionToken token = detail::call_out_last_relaying("control.property_connect", connector, owner, changed);
    return token;
}

bool Control::reset_property(std::string_view name) {
    require_mutable();
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::iterator found = bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            return false;
        }
        const bool reset = reset_property_entry(*this, *entry);
        return reset;
    }
    const PropertyRegistration& registration = (*found).second;
    if (registration.reset) {
        const PropertyRegistration::Resetter resetter = registration.reset;
        detail::call_out_last_relaying("control.property_reset", resetter);
        return true;
    }
    if (!registration.descriptor.writable || !registration.set ||
        !registration.descriptor.default_value) {
        return false;
    }
    const PropertyRegistration::Setter setter = registration.set;
    BindingValue default_value = *registration.descriptor.default_value;
    detail::call_out_last_relaying("control.property_set", setter, default_value);
    return true;
}

bool Control::should_serialize_property(std::string_view name) const {
    if (!is_alive()) {
        throw std::logic_error(
            "GUI.Forms cannot inspect a disposed control property");
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "control property inspection");
    }
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::const_iterator found =
        bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            throw std::invalid_argument("GUI.Forms property is not registered: " + canonical);
        }
        const bool serialized = property_entry_should_serialize(*this, *entry);
        return serialized;
    }
    const PropertyRegistration& registration = (*found).second;
    if (registration.descriptor.serialization_visibility ==
        PropertySerializationVisibility::hidden) {
        return false;
    }
    if (registration.should_serialize) {
        const PropertyRegistration::ShouldSerialize decide = registration.should_serialize;
        const bool serialized = detail::call_out_last_relaying("control.property_should_serialize", decide);
        return serialized;
    }
    if (!registration.descriptor.readable || !registration.get) {
        return false;
    }
    if (!registration.descriptor.default_value) {
        return true;
    }
    const BindingValue default_value = *registration.descriptor.default_value;
    const PropertyRegistration::Getter getter = registration.get;
    const bool serialized = detail::call_out_last_relaying("control.property_get", getter) != default_value;
    return serialized;
}

PropertyValueOrigin Control::property_value_origin(
    std::string_view name) const {
    if (!is_alive()) {
        throw std::logic_error(
            "GUI.Forms cannot inspect a disposed control property");
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "control property origin inspection");
    }
    const std::string canonical = registered_name(name);
    const BindablePropertyMap::const_iterator found =
        bindable_properties_.find(canonical);
    if (found == bindable_properties_.end()) {
        const PropertyEntry* const entry = gui_forms::find_property_entry(*this, canonical);
        if (entry == nullptr) {
            throw std::invalid_argument("GUI.Forms property is not registered: " + canonical);
        }
        const PropertyValueOrigin origin = property_entry_origin(*this, *entry);
        return origin;
    }
    const PropertyRegistration& registration = (*found).second;
    if (registration.origin) {
        const PropertyRegistration::OriginProvider provider = registration.origin;
        const PropertyValueOrigin origin = detail::call_out_last_relaying("control.property_origin", provider);
        return origin;
    }
    if (registration.descriptor.readable && registration.get &&
        registration.descriptor.default_value) {
        const BindingValue default_value = *registration.descriptor.default_value;
        const PropertyRegistration::Getter getter = registration.get;
        const PropertyValueOrigin origin = detail::call_out_last_relaying("control.property_get", getter) == default_value
                                               ? PropertyValueOrigin::defaulted
                                               : PropertyValueOrigin::local;
        return origin;
    }
    return PropertyValueOrigin::computed;
}

ControlBindingsCollection& Control::data_bindings() {
    require_mutable();
    if (!data_bindings_) {
        data_bindings_ = std::make_unique<ControlBindingsCollection>(*this);
    }
    return *data_bindings_;
}

void Control::adopt_property_link(std::unique_ptr<PropertyLink> link) {
    require_mutable();
    if (!link) {
        throw std::invalid_argument("GUI.Forms cannot keep a null property link");
    }
    property_links_.push_back(std::move(link));
}

// A read makes nothing (audit A16): a control without bindings reads one
// shared empty collection, which nothing adds to.
const ControlBindingsCollection& Control::data_bindings() const {
    require_mutable();
    if (data_bindings_) {
        return *data_bindings_;
    }
    struct Build final {
        [[nodiscard]] static ControlBindingsCollection make() noexcept { return ControlBindingsCollection(); }
    };
    // Never destroyed (rule 1: process termination releases none of our state).
    static const detail::ProcessStatic<const ControlBindingsCollection> empty{&Build::make};
    return empty.get();
}

void Control::set_style(ControlStyles style, bool enabled) {
    require_mutable();
    const std::uint32_t requested = static_cast<std::uint32_t>(style);
    constexpr std::uint32_t known =
        static_cast<std::uint32_t>(ControlStyles::resize_redraw | ControlStyles::standard_click |
                                   ControlStyles::selectable | ControlStyles::standard_double_click |
                                   ControlStyles::double_buffer | ControlStyles::optimized_double_buffer);
    if ((requested & ~known) != 0U) {
        throw std::invalid_argument("GUI.Forms control style contains unknown bits");
    }
    const std::uint32_t current = static_cast<std::uint32_t>(styles_);
    const std::uint32_t updated = enabled ? current | requested : current & ~requested;
    if (updated == current) {
        return;
    }
    styles_ = static_cast<ControlStyles>(updated);
}

void Control::write_view(const decltype(show_focus_ring)&, bool incoming) {
    author_focus_ring(stxlib::Optional<bool>::of(incoming));
}

bool Control::read_view(const decltype(show_focus_ring)&) const {
    const bool shown = authored_focus_ring_.present() ? *authored_focus_ring_.value() : type_focus_ring_;
    return shown;
}

void Control::author_focus_ring(stxlib::Optional<bool> value) {
    require_mutable();
    if (authored_focus_ring_ == value) {
        return;
    }
    authored_focus_ring_ = value;
    focus_ring_value_changed();
}

void Control::set_type_focus_ring(bool shown) {
    if (type_focus_ring_ == shown) {
        return;
    }
    type_focus_ring_ = shown;
    focus_ring_value_changed();
}

void Control::focus_ring_value_changed() {
    SurfaceRoot* const root = attached_root();
    if (root != nullptr) {
        detail::SurfaceTreeAccess::refresh_focus_ring(*root);
    }
}

void Control::write_view(const decltype(double_buffered)&, bool incoming) {
    require_mutable();
    // Keep the two historical buffering requests synchronized. They are
    // compatibility facts; coherent retained release remains unconditional.
    set_style(ControlStyles::double_buffer | ControlStyles::optimized_double_buffer,
              incoming);
}

bool Control::read_view(const decltype(double_buffered)&) const {
    const bool buffered = has_style(ControlStyles::double_buffer) ||
                          has_style(ControlStyles::optimized_double_buffer);
    return buffered;
}

namespace {

void validate_insets(Insets value, const char* message) {
    if (!std::isfinite(value.left) || !std::isfinite(value.top) ||
        !std::isfinite(value.right) || !std::isfinite(value.bottom) ||
        value.left < 0.0 || value.top < 0.0 || value.right < 0.0 ||
        value.bottom < 0.0) {
        throw std::invalid_argument(message);
    }
}

[[nodiscard]] Rect client_rect(Size size, Insets padding) noexcept {
    return {padding.left, padding.top,
            std::max(0.0, size.width - padding.left - padding.right),
            std::max(0.0, size.height - padding.top - padding.bottom)};
}

[[nodiscard]] bool valid_dock(DockStyle dock) noexcept {
    switch (dock) {
    case DockStyle::none:
    case DockStyle::top:
    case DockStyle::bottom:
    case DockStyle::left:
    case DockStyle::right:
    case DockStyle::fill:
        return true;
    }
    return false;
}

[[nodiscard]] bool valid_self_alignment(SelfAlignment alignment) noexcept {
    switch (alignment) {
    case SelfAlignment::automatic:
    case SelfAlignment::start:
    case SelfAlignment::center:
    case SelfAlignment::end:
    case SelfAlignment::stretch:
        return true;
    }
    return false;
}

[[nodiscard]] bool valid_anchor(AnchorStyles anchor) noexcept {
    constexpr std::uint8_t valid =
        static_cast<std::uint8_t>(AnchorStyles::top) |
        static_cast<std::uint8_t>(AnchorStyles::bottom) |
        static_cast<std::uint8_t>(AnchorStyles::left) |
        static_cast<std::uint8_t>(AnchorStyles::right);
    return (static_cast<std::uint8_t>(anchor) & ~valid) == 0U;
}

[[nodiscard]] Rect anchored_bounds(Rect reference, Rect old_client,
                                   Rect new_client, AnchorStyles anchor) noexcept {
    const double left = reference.x - old_client.x;
    const double right = old_client.x + old_client.width -
                         (reference.x + reference.width);
    const double top = reference.y - old_client.y;
    const double bottom = old_client.y + old_client.height -
                          (reference.y + reference.height);
    const bool anchored_left = has_anchor(anchor, AnchorStyles::left);
    const bool anchored_right = has_anchor(anchor, AnchorStyles::right);
    const bool anchored_top = has_anchor(anchor, AnchorStyles::top);
    const bool anchored_bottom = has_anchor(anchor, AnchorStyles::bottom);

    Rect result = reference;
    if (anchored_left && anchored_right) {
        result.x = new_client.x + left;
        result.width = std::max(0.0, new_client.width - left - right);
    } else if (anchored_right) {
        result.x = new_client.x + new_client.width - right - reference.width;
    } else if (anchored_left) {
        result.x = new_client.x + left;
    } else {
        const double offset = reference.x + reference.width * 0.5 -
                              (old_client.x + old_client.width * 0.5);
        result.x = new_client.x + new_client.width * 0.5 + offset -
                   reference.width * 0.5;
    }

    if (anchored_top && anchored_bottom) {
        result.y = new_client.y + top;
        result.height = std::max(0.0, new_client.height - top - bottom);
    } else if (anchored_bottom) {
        result.y = new_client.y + new_client.height - bottom - reference.height;
    } else if (anchored_top) {
        result.y = new_client.y + top;
    } else {
        const double offset = reference.y + reference.height * 0.5 -
                              (old_client.y + old_client.height * 0.5);
        result.y = new_client.y + new_client.height * 0.5 + offset -
                   reference.height * 0.5;
    }
    return result;
}

} // namespace

void Control::add_child(Ptr child) {
    attach_child(std::move(child), 0U);
}

void Control::insert_child(Ptr child, std::size_t index) {
    if (child && (*child).parent().get() == this) {
        static_cast<void>(set_child_index_from_top((*child).runtime_id(), index));
        return;
    }
    attach_child(std::move(child), index);
}

// The one visual-tree insertion: every check runs before the tree changes,
// and a failed surface attachment takes the child out again, so a failure
// leaves the tree as it was. index counts from the top, as
// set_child_index_from_top does; zero is the topmost child, and an index past the end is the bottom.
void Control::attach_child(Ptr child, std::size_t index) {
    require_mutable();
    // The hooks below run handlers (leave, capture, focus) that may drop
    // the last reference to this control: it holds itself for the call,
    // as on_dispose does (audit 2026-12-20 Q21-004).
    const Ptr held_self = weak_from_this().lock();
    SurfaceRoot* const owning_root = attached_root();
    if (detail::ControlTreeAccess::root_lifecycle_notification(*this) ||
        (owning_root != nullptr && detail::SurfaceTreeAccess::in_lifecycle_notification(*owning_root))) {
        throw std::logic_error("GUI.Forms cannot mutate the visual tree during lifecycle notification");
    }
    if (!child) {
        throw std::invalid_argument("GUI.Forms cannot add a null child");
    }
    if (child.get() == this) {
        throw std::logic_error("GUI.Forms control cannot parent itself");
    }
    if (!(*child).is_alive()) {
        throw DisposedError("GUI.Forms cannot attach a disposed control");
    }
    if ((*child).attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*(*child).attached_root(), "visual-tree mutation");
        if (detail::SurfaceTreeAccess::in_lifecycle_notification(*(*child).attached_root())) {
            throw std::logic_error("GUI.Forms cannot mutate the visual tree during lifecycle notification");
        }
    }
    // The ancestor walk is also this control's depth, in levels, the root
    // being one: the depth check below needs it.
    std::size_t depth = 0U;
    for (std::shared_ptr<gui_forms::Control> ancestor = shared_from_this(); ancestor; ancestor = (*ancestor).parent()) {
        if (ancestor == child) {
            throw std::logic_error("GUI.Forms control tree cannot contain a cycle");
        }
        ++depth;
    }
    if ((*child).parent().get() == this) {
        return;
    }
    SurfaceRoot* const child_root = (*child).attached_root();
    if (child_root != nullptr && child_root != attached_root()) {
        throw std::logic_error("GUI.Forms control belongs to another window");
    }
    require_nesting_room(*child, depth);
    // Audit A9: the stable identities are checked before the child leaves
    // its previous parent, so a clash leaves it where it was. A failure
    // later in the attachment (an attachment hook that throws) returns it
    // to its previous parent at its previous index.
    SurfaceRoot* const root_now = attached_root();
    if (root_now != nullptr) {
        detail::SurfaceTreeAccess::validate_subtree_registration(*root_now, *child);
    }
    const Ptr previous_parent = (*child).parent();
    stxlib::Optional<std::size_t> previous_index{};
    if (previous_parent) {
        previous_index = (*previous_parent).child_index_from_top((*child).runtime_id());
        // The move announces its net direction change once, below: the
        // removal refreshes the moved subtree but announces nothing.
        (*child).holds_direction_announcement_ = true;
        try {
            static_cast<void>((*previous_parent).remove_child((*child).runtime_id()));
        } catch (...) {
            (*child).holds_direction_announcement_ = false;
            throw;
        }
        (*child).holds_direction_announcement_ = false;
    } else if ((*child).attached_root() != nullptr) {
        throw std::logic_error("GUI.Forms cannot reparent another window root");
    }
    if (!(*child).is_alive()) {
        throw DisposedError("GUI.Forms callback disposed control during reparenting");
    }

    (*child).parent_ = weak_from_this();
    (*child).parent_link_ = this;
    // A new parent lays the child out afresh: no longer as contents.
    (*child).laid_out_as_contents_ = false;
    // The child's ancestors changed: every kept resolution may read them,
    // and the places below it are made again.
    detail::advance_style_epoch();
    ++detail::tracker::style_marks(*child).revision;
    advance_style_generation();
    detail::tracker::granted_by_tree(*child).layout_slot.reset();
    (*child).anchor_reference_.reset();
    // WinForms index zero is topmost. GUI.Forms paints from front to back,
    // so the topmost retained child is the final vector element.
    const std::size_t from_top = std::min(index, children_.size());
    children_.insert(children_.end() - static_cast<std::ptrdiff_t>(from_top),
                     child);
    ++children_revision_;
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
    }
    (*child).added_at_revision_ = children_revision_;
    // A rollback below leaves the raised bounds high, which they may be.
    raise_height_bounds((*child).subtree_height_bound_);
    advance_inherited_generation();
    // The whole moved subtree: a held removal above may have left any of
    // it resolved but unannounced.
    std::vector<Ptr> announcements{};
    (*child).refresh_resolved_direction(DirectionWalk::whole_subtree, announcements);
    if (attached_root() != nullptr) {
        try {
            detail::SurfaceTreeAccess::attach_subtree(*attached_root(), child, weak_from_this());
        } catch (...) {
            ChildList::iterator inserted = std::find(
                children_.begin(), children_.end(), child);
            if (inserted != children_.end()) {
                children_.erase(inserted);
            }
            ++children_revision_;
            if (attached_root() != nullptr) {
                detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
            }
            (*child).parent_.reset();
            (*child).parent_link_ = nullptr;
            advance_inherited_generation();
            // Resolved again as a root, unannounced: the restoring
            // attachment announces whatever net change remains.
            announcements.clear();
            (*child).refresh_resolved_direction(DirectionWalk::whole_subtree, announcements);
            restore_to_previous_parent(child, previous_parent, previous_index);
            throw;
        }
    }
    invalidate_declared(invalidation::visual_tree);
    announce_direction_changes(announcements);
}

void Control::require_nesting_room(Control& child, std::size_t depth) {
    // The child's levels start one below this control's. The kept bound
    // answers without a walk while it fits; otherwise the subtree is
    // measured, since the bound may be stale high after a removal.
    if (depth + child.subtree_height_bound_ <= maximum_control_tree_depth) {
        return;
    }
    const std::size_t height = measure_subtree_height(child);
    if (depth + height <= maximum_control_tree_depth) {
        return;
    }
    throw ControlTreeDepthError("GUI.Forms control tree cannot nest deeper than " +
                                std::to_string(maximum_control_tree_depth) + " levels");
}

std::size_t Control::measure_subtree_height(Control& root) noexcept {
    // A post-order walk: a frame's height is complete once its last child
    // has been taken, and then passes one more level to the frame below.
    struct HeightFrame final {
        Control* control{nullptr};
        std::size_t next_child{0U};
        // The frame's subtree height found so far, in levels.
        std::size_t height{1U};
    };
    // A push past the depth limit refuses: deeper than any tree attach_child
    // builds, and the caller refuses on the height returned then.
    stxlib::InlineVector<HeightFrame, maximum_control_tree_depth> frames{};
    static_cast<void>(frames.push(HeightFrame{&root, 0U, 1U}));
    std::size_t result = 1U;
    while (!frames.empty()) {
        HeightFrame& frame = *frames.last();
        const ChildList& children = (*frame.control).children_;
        if (frame.next_child < children.size()) {
            Control* const child = children[frame.next_child].get();
            ++frame.next_child;
            if (child == nullptr) {
                continue;
            }
            if ((*child).children_.empty()) {
                (*child).subtree_height_bound_ = 1U;
                frame.height = std::max(frame.height, std::size_t{2U});
                continue;
            }
            if (!frames.push(HeightFrame{child, 0U, 1U})) {
                return maximum_control_tree_depth + 1U;
            }
            continue;
        }
        const HeightFrame done = frame;
        (*done.control).subtree_height_bound_ = done.height;
        result = done.height;
        frames.remove_last();
        HeightFrame* const below = frames.last();
        if (below != nullptr) {
            (*below).height = std::max((*below).height, done.height + 1U);
        }
    }
    return result;
}

void Control::raise_height_bounds(std::size_t child_height) noexcept {
    // The observing parent links (audit A7): an ancestor walk that runs no
    // callback. Bounded by the depth limit attach_child has just checked.
    std::size_t covered = child_height + 1U;
    for (Control* ancestor = this; ancestor != nullptr; ancestor = (*ancestor).parent_link_) {
        if ((*ancestor).subtree_height_bound_ >= covered) {
            return;
        }
        (*ancestor).subtree_height_bound_ = covered;
        ++covered;
    }
}

// After a failed reparent: the child goes back to the parent it left, at
// the index it had there. A second failure leaves it parentless; the first
// failure is the one reported.
void Control::restore_to_previous_parent(const Ptr& child, const Ptr& previous_parent,
                                         stxlib::Optional<std::size_t> previous_index) noexcept {
    if (!previous_parent || !(*previous_parent).is_alive() || !(*child).is_alive() ||
        (*child).parent()) {
        return;
    }
    try {
        (*previous_parent).add_child(child);
        if (previous_index.present()) {
            static_cast<void>((*previous_parent).set_child_index_from_top((*child).runtime_id(), *previous_index.value()));
        }
    } catch (...) {
        // Left parentless, as before audit A9; the caller rethrows the
        // original failure.
    }
}

Control::Ptr Control::remove_child(RuntimeId child_id) {
    require_mutable();
    // The hooks below run handlers (leave, capture, focus) that may drop
    // the last reference to this control: it holds itself for the call,
    // as on_dispose does (audit 2026-12-20 Q21-004).
    const Ptr held_self = weak_from_this().lock();
    SurfaceRoot* const owning_root = attached_root();
    if (detail::ControlTreeAccess::root_lifecycle_notification(*this) ||
        (owning_root != nullptr && detail::SurfaceTreeAccess::in_lifecycle_notification(*owning_root))) {
        throw std::logic_error("GUI.Forms cannot mutate the visual tree during lifecycle notification");
    }
    ChildList::iterator found = children_.begin();
    while (found != children_.end() &&
           (*(*found)).runtime_id() != child_id) {
        ++found;
    }
    if (found == children_.end()) {
        return {};
    }
    Ptr removed = *found;
    child_leaving(*removed);
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::detach_subtree(*attached_root(), removed);
    }
    ChildList::iterator current = children_.begin();
    while (current != children_.end() &&
           (*(*current)).runtime_id() != child_id) {
        ++current;
    }
    if (current != children_.end()) {
        children_.erase(current);
        ++children_revision_;
        if (attached_root() != nullptr) {
            detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
        }
    }
    if ((*removed).parent_.lock().get() == this) {
        (*removed).parent_.reset();
        (*removed).parent_link_ = nullptr;
    }
    advance_inherited_generation();
    std::vector<Ptr> announcements{};
    (*removed).refresh_resolved_direction(DirectionWalk::changed_branches, announcements);
    detail::advance_style_epoch();
    ++detail::tracker::style_marks(*removed).revision;
    advance_style_generation();
    detail::tracker::granted_by_tree(*removed).layout_slot.reset();
    (*removed).anchor_reference_.reset();
    // Only this control's ancestor chain loses the removed subtree's flags
    // (audit N77).
    SurfaceRoot* const root_now = attached_root();
    if (root_now != nullptr) {
        detail::SurfaceTreeAccess::refresh_ancestor_summaries(*root_now, *this);
    }
    invalidate_declared(invalidation::visual_tree);
    // A reparenting (attach_child) announces the net change itself.
    if (!(*removed).holds_direction_announcement_) {
        announce_direction_changes(announcements);
    }
    return removed;
}

bool Control::set_child_index_from_top(RuntimeId child_id, std::size_t index) {
    require_mutable();
    // Audit A12: the same guard as add_child and remove_child.
    SurfaceRoot* const owning_root = attached_root();
    if (detail::ControlTreeAccess::root_lifecycle_notification(*this) ||
        (owning_root != nullptr && detail::SurfaceTreeAccess::in_lifecycle_notification(*owning_root))) {
        throw std::logic_error("GUI.Forms cannot mutate the visual tree during lifecycle notification");
    }
    ChildList::iterator found = children_.begin();
    while (found != children_.end() &&
           (*(*found)).runtime_id() != child_id) {
        ++found;
    }
    if (found == children_.end()) {
        return false;
    }
    // WinForms index zero is topmost. GUI.Forms paints from front to back, so
    // the topmost retained child is the final vector element: WinForms index
    // i is painter position size - 1 - i, the index bounded to the last.
    const std::size_t current_position = static_cast<std::size_t>(std::distance(children_.begin(), found));
    const std::size_t bounded = std::min(index, children_.size() - 1U);
    const std::size_t target_position = children_.size() - 1U - bounded;
    // Audit A12: a move to where the child already is changes nothing.
    if (target_position == current_position) {
        return true;
    }
    Ptr child = *found;
    children_.erase(found);
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(target_position), std::move(child));
    ++children_revision_;
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
    }
    invalidate_declared(invalidation::visual_tree);
    return true;
}

stxlib::Optional<std::size_t> Control::child_index_from_top(RuntimeId child_id) const noexcept {
    ChildList::const_iterator found = children_.begin();
    while (found != children_.end() &&
           (!*found || (*(*found)).runtime_id() != child_id)) {
        ++found;
    }
    if (found == children_.end()) {
        return stxlib::Optional<std::size_t>::none();
    }
    const std::size_t painter_index = static_cast<std::size_t>(
        std::distance(children_.begin(), found));
    return stxlib::Optional<std::size_t>::of(children_.size() - 1U - painter_index);
}

void Control::clear_children() {
    require_mutable();
    // The hooks below run handlers (leave, capture, focus) that may drop
    // the last reference to this control: it holds itself for the call,
    // as on_dispose does (audit 2026-12-20 Q21-004).
    const Ptr held_self = weak_from_this().lock();
    SurfaceRoot* const owning_root = attached_root();
    if (detail::ControlTreeAccess::root_lifecycle_notification(*this) ||
        (owning_root != nullptr && detail::SurfaceTreeAccess::in_lifecycle_notification(*owning_root))) {
        throw std::logic_error("GUI.Forms cannot mutate the visual tree during lifecycle notification");
    }
    if (children_.empty()) {
        return;
    }
    // Announced once every child has left.
    std::vector<Ptr> announcements{};
    // Each child leaves as remove_child takes it, last first, but without
    // remove_child's search from the front for each one, and with one
    // refresh of the ancestors' flags and one invalidation for the whole
    // list (audit N88: clearing n children was quadratic).
    while (!children_.empty()) {
        Ptr removed = children_.back();
        child_leaving(*removed);
        SurfaceRoot* const root_now = attached_root();
        if (root_now != nullptr) {
            detail::SurfaceTreeAccess::detach_subtree(*root_now, removed);
        }
        // Normally still the last; a hook that reordered the list is
        // followed.
        if (!children_.empty() && children_.back() == removed) {
            children_.pop_back();
        } else {
            const ChildList::iterator found = std::find(children_.begin(), children_.end(), removed);
            if (found != children_.end()) {
                children_.erase(found);
            }
        }
        ++children_revision_;
        if (attached_root() != nullptr) {
            detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
        }
        if ((*removed).parent_.lock().get() == this) {
            (*removed).parent_.reset();
            (*removed).parent_link_ = nullptr;
        }
        (*removed).refresh_resolved_direction(DirectionWalk::changed_branches, announcements);
        detail::tracker::granted_by_tree(*removed).layout_slot.reset();
        (*removed).anchor_reference_.reset();
    }
    advance_inherited_generation();
    SurfaceRoot* const root_later = attached_root();
    if (root_later != nullptr) {
        detail::SurfaceTreeAccess::refresh_ancestor_summaries(*root_later, *this);
    }
    invalidate_declared(invalidation::visual_tree);
    announce_direction_changes(announcements);
}

void Control::set_requested_bounds(Rect bounds) {
    require_mutable();
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width < 0.0 || bounds.height < 0.0) {
        throw std::invalid_argument(
            "GUI.Forms control bounds must be finite with nonnegative size");
    }
    // The size has the bound minimum_size and maximum_size have
    // (control.ic.toml's largest_extent): no retained size is larger than
    // the extent layout uses for "unbounded".
    if (bounds.width > practical_unbounded_extent || bounds.height > practical_unbounded_extent) {
        throw std::invalid_argument("GUI.Forms control bounds are larger than practical_unbounded_extent");
    }
    bounds.width = std::max(bounds.width, minimum_size.read().width);
    bounds.height = std::max(bounds.height, minimum_size.read().height);
    if (maximum_size.read().width > 0.0) {
        bounds.width = std::min(bounds.width, maximum_size.read().width);
    }
    if (maximum_size.read().height > 0.0) {
        bounds.height = std::min(bounds.height, maximum_size.read().height);
    }
    // Finite parts can still sum past the largest double: a control whose
    // right or bottom edge is infinite places menus and children at
    // infinity (the property-range engine found it through
    // QuickAccessToolbar's customize menu).
    if (!std::isfinite(bounds.x + bounds.width) || !std::isfinite(bounds.y + bounds.height)) {
        throw std::invalid_argument("GUI.Forms control bounds must have finite edges");
    }
    if (requested_bounds_ == bounds) {
        return;
    }
    requested_bounds_ = bounds;
    anchor_reference_.reset();
    invalidate_declared(invalidation::bounds);
}

void Control::set_bounds(Rect values, BoundsSpecified specified) {
    require_mutable();
    if (!valid_bounds_specified(specified)) {
        throw std::invalid_argument(
            "GUI.Forms BoundsSpecified contains unknown flags");
    }
    Rect next = requested_bounds_;
    if (has_bounds_specified(specified, BoundsSpecified::x)) {
        next.x = values.x;
    }
    if (has_bounds_specified(specified, BoundsSpecified::y)) {
        next.y = values.y;
    }
    if (has_bounds_specified(specified, BoundsSpecified::width)) {
        next.width = values.width;
    }
    if (has_bounds_specified(specified, BoundsSpecified::height)) {
        next.height = values.height;
    }
    set_requested_bounds(next);
}

void Control::set_child_layout(const Ptr& child, Rect bounds) {
    require_mutable();
    if (!child || !(*child).is_alive() || (*child).parent().get() != this) {
        throw std::invalid_argument(
            "GUI.Forms child layout requires a live direct child");
    }
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width < 0.0 || bounds.height < 0.0) {
        throw std::invalid_argument(
            "GUI.Forms child layout bounds must be finite and nonnegative");
    }
    if (!std::isfinite(bounds.x + bounds.width) || !std::isfinite(bounds.y + bounds.height)) {
        throw std::invalid_argument("GUI.Forms child layout bounds must have finite edges");
    }
    stxlib::Optional<Rect>& slot = detail::tracker::granted_by_tree(*child).layout_slot;
    if (slot == stxlib::Optional<Rect>::of(bounds)) {
        return;
    }
    // A slot of the same size is a move: the child's layout inputs are
    // unchanged, so the pass places it without arranging it again.
    const bool moved_only = slot.present() && (*slot.value()).width == bounds.width &&
                            (*slot.value()).height == bounds.height;
    slot.set(bounds);
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::mark_child_layout_slot(*attached_root(), *child, moved_only);
    } else {
        constexpr Dirty effects = Dirty::arrange | Dirty::hit_test |
                                  Dirty::semantics | Dirty::accessibility;
        detail::ControlTreeAccess::root_dirty(*child) |= effects;
        detail::ControlTreeAccess::root_subtree_dirty(*child) |= effects;
        for (Control* ancestor = (*child).parent_link_; ancestor != nullptr; ancestor = (*ancestor).parent_link_) {
            detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= effects;
        }
    }
}

namespace {

// Whether `item` is a direct child of `container`, or reached from one
// through controls laid out as contents. Bounded by the tree depth.
bool reached_through_contents(const Control& container, const Control& item) noexcept {
    const Control* parent = item.parent().get();
    for (std::size_t depth = 0U; parent != nullptr && depth < maximum_control_tree_depth; ++depth) {
        if (parent == &container) {
            return true;
        }
        if (!(*parent).laid_out_as_contents()) {
            return false;
        }
        parent = (*parent).parent().get();
    }
    return false;
}

} // namespace

void Control::mark_laid_out_as_contents(const Ptr& item, bool contents) {
    require_mutable();
    if (!item || !(*item).is_alive() || !reached_through_contents(*this, *item)) {
        throw std::invalid_argument("GUI.Forms contents layout requires a live item of this container");
    }
    if ((*item).laid_out_as_contents_ == contents) {
        return;
    }
    (*item).laid_out_as_contents_ = contents;
    // Its measure answers change (nothing as contents, its box otherwise):
    // what it cached under the other answer is stale.
    (*item).advance_measure_generation();
    // Its layout inputs change too: the pass arranges it again, even into a
    // slot of the size it had (set_child_layout would read that as a move),
    // so a box again places its own children, which its parent placed as
    // contents.
    constexpr Dirty effects = Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility;
    if ((*item).attached_root() != nullptr) {
        detail::SurfaceTreeAccess::mark_child_layout_slot(*(*item).attached_root(), *item, false);
    } else {
        detail::ControlTreeAccess::root_dirty(*item) |= effects;
        detail::ControlTreeAccess::root_subtree_dirty(*item) |= effects;
        for (Control* ancestor = (*item).parent_link_; ancestor != nullptr; ancestor = (*ancestor).parent_link_) {
            detail::ControlTreeAccess::root_subtree_dirty(*ancestor) |= effects;
        }
    }
}

void Control::set_contents_item_layout(const Ptr& item, Rect bounds) {
    require_mutable();
    if (!item || !(*item).is_alive() || !reached_through_contents(*this, *item)) {
        throw std::invalid_argument("GUI.Forms contents layout requires a live item of this container");
    }
    const Ptr parent = (*item).parent();
    (*parent).set_child_layout(item, bounds);
}

FontSpec Control::layout_font() const noexcept {
    const FontSpec own = last_text_font_.answered ? last_text_font_.own : product::typography(*this).control;
    const FontSpec font = text_font(own);
    return font;
}

bool Control::uses_root_font_units() const noexcept { return false; }

bool Control::uses_device_pixel_units() const noexcept { return false; }

void Control::note_containing_block(const Control& child, const Control& ancestor) {
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::note_containing_block(*owning_root, child, ancestor);
    }
}

void Control::set_containing_block_dependencies(std::span<const RuntimeId> watched) {
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::set_containing_block_dependencies(*attached_root(), *this, watched);
    }
}

void Control::notify_positioning_changed(const Control& child) {
    if (attached_root() == nullptr) {
        return;
    }
    // The child places its own absolute children against a new box, and
    // the containers that resolved through it re-resolve. The window marks
    // below the child, which it needs mutable; the child is found among
    // this control's own children (a positioning change is rare, so the
    // search is not per pass).
    for (const Ptr& candidate : children_) {
        if (candidate.get() != &child) {
            continue;
        }
        (*candidate).invalidate(Dirty::arrange);
        detail::SurfaceTreeAccess::mark_containing_block_dependents(*attached_root(), *candidate);
        return;
    }
}

void Control::arrange_self(Rect final_bounds) noexcept {
    // Refused while the layout pass arranges another control (a custom
    // layout arranging this child directly): nothing changes.
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr && detail::SurfaceTreeAccess::refuse_arrange_outside_slot(*owning_root, *this)) {
        return;
    }
    // Bounds that are not finite reach here only from a client's own call
    // (Control::arrange is public; the layout pass hands out slots
    // set_child_layout checked): a client bug, which fails fast rather than
    // storing NaN (std::max(NaN, minimum) is NaN) or an infinity in
    // arranged_bounds_ (THROW_INVENTORY S9).
    if (!std::isfinite(final_bounds.x) || !std::isfinite(final_bounds.y) || !std::isfinite(final_bounds.width) ||
        !std::isfinite(final_bounds.height)) {
        detail::fail_fast("control.arrange", "GUI.Forms arranged bounds must be finite");
    }
    final_bounds.width = std::max(final_bounds.width, minimum_size.read().width);
    final_bounds.height = std::max(final_bounds.height, minimum_size.read().height);
    if (maximum_size.read().width > 0.0) {
        final_bounds.width = std::min(final_bounds.width, maximum_size.read().width);
    }
    if (maximum_size.read().height > 0.0) {
        final_bounds.height = std::min(final_bounds.height, maximum_size.read().height);
    }
    arranged_bounds_ = final_bounds;
    // The geometry reports follow the committed bounds (stage C, 2.2):
    // outsets that scale with the size, and the default child viewport.
    sample_geometry_reports();
}

void Control::set_auto_scroll_offset(Point offset) {
    require_mutable();
    if (!std::isfinite(offset.x) || !std::isfinite(offset.y)) {
        throw std::invalid_argument(
            "GUI.Forms AutoScrollOffset must be finite");
    }
    if (same_value(auto_scroll_offset_, offset)) {
        return;
    }
    auto_scroll_offset_ = offset;
    invalidate(Dirty::semantics | Dirty::accessibility);
}

// The capabilities' hooks (study section 14), in Control's property order.

void Control::prepare_write(const decltype(name)&, std::string&) {
    require_mutable();
}

void Control::written(const decltype(name)&) {
    invalidate(Dirty::semantics | Dirty::accessibility);
    publish_change(name_changed_, name.read());
}

namespace {

// What a control shown, hidden, collapsed or uncollapsed marks on its
// subtree (invalidation study C9): layout, hit testing and semantics, and
// no paint. Every descendant keeps its picture: the hidden bit's change
// damages the subtree's place and gives back the descriptions deferred
// while hidden (SurfaceRoot::refresh_hidden), and arrange describes again
// only a descendant whose size changed.
constexpr Dirty shown_change = without_dirty(invalidation::visibility, Dirty::paint);

} // namespace

void Control::prepare_write(const decltype(visible)&, bool&) {
    require_mutable();
    // Every write, an equal one too, makes the inherited values be derived
    // again: a write of the value the control holds then repairs a cached
    // copy that disagrees with it (bit-flip run 7, F4), where the equal
    // write itself stops at the compare.
    advance_inherited_generation();
}

void Control::written(const decltype(visible)&) {
    advance_inherited_generation();
    // The control as the hooks' caller (audit 2026-12-20 Q21-004): a
    // handler they run may drop the last reference to it, so survival is
    // the token's to say, before is_alive() (disposed) is read.
    const detail::Survival<Control> self = detail::survival_of(*this);
    if ((attached_root() != nullptr) && !visible.read()) {
        detail::SurfaceTreeAccess::on_eligibility_changed(*attached_root(), shared_from_this());
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    invalidate_subtree(shown_change);
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::publish_control_availability(*owning_root, *this);
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    if (!detail::call_out_to(detail::CallOutCaller::of(*this), &Control::on_visible_changed, *this)) {
        return;
    }
    if (self.survived() && is_alive() && (attached_root() != nullptr) && visible.read()) {
        detail::SurfaceTreeAccess::on_eligibility_restored(*attached_root(), shared_from_this());
    }
}

void Control::on_visible_changed() {
    publish_change(visible_changed_, visible.read());
}

void Control::prepare_write(const decltype(enabled)&, bool&) {
    require_mutable();
    // Every write, an equal one too, makes the inherited values be derived
    // again: a write of the value the control holds then repairs a cached
    // copy that disagrees with it (bit-flip run 7, F4), where the equal
    // write itself stops at the compare.
    advance_inherited_generation();
}

void Control::written(const decltype(enabled)&) {
    advance_inherited_generation();
    // The control as the hooks' caller (audit 2026-12-20 Q21-004): a
    // handler they run may drop the last reference to it, so survival is
    // the token's to say, before is_alive() (disposed) is read.
    const detail::Survival<Control> self = detail::survival_of(*this);
    if ((attached_root() != nullptr) && !enabled.read()) {
        detail::SurfaceTreeAccess::on_enabled_withdrawn(*attached_root(), shared_from_this());
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    // The control and every descendant: a descendant's effective
    // enablement changes with this control's (one subtree mark of the same
    // kinds; a descendant disabled by its own property repaints unchanged).
    // A states-only subtree mark (stage C, 2.6): a following descendant may
    // present a remembered variant written under its new states.
    invalidate_subtree_marked(invalidation::enabled, detail::tracker::StateOnlyMark::enablement);
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::publish_control_availability(*owning_root, *this);
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    if (!detail::call_out_to(detail::CallOutCaller::of(*this), &Control::on_enabled_changed, *this)) {
        return;
    }
    if (self.survived() && is_alive() && (attached_root() != nullptr) && enabled.read()) {
        detail::SurfaceTreeAccess::on_eligibility_restored(*attached_root(), shared_from_this());
    }
}

void Control::on_enabled_changed() {
    publish_change(enabled_changed_, enabled.read());
}

void Control::prepare_write(const decltype(auto_size)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(auto_size)&) {
    anchor_reference_.reset();
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
    detail::call_out_last_to(&Control::on_auto_size_changed, *this);
}

void Control::on_auto_size_changed() {
    publish_change(auto_size_changed_, auto_size.read());
}

void Control::prepare_write(const decltype(causes_validation)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(causes_validation)&) {
    detail::call_out_last_to(&Control::on_causes_validation_changed, *this);
}

void Control::on_causes_validation_changed() {
    publish_change(causes_validation_changed_, causes_validation.read());
}

void Control::prepare_write(const decltype(tool_tip_text)&, std::string& value) {
    require_mutable();
    if (!validate_utf8(value).valid()) {
        throw std::invalid_argument("GUI.Forms tooltip text must be valid UTF-8");
    }
}

void Control::written(const decltype(tool_tip_text)&) {
    // A field hint is painted by the field itself: this control, or the
    // field_hint editors it encloses, which paint its text when they have
    // none of their own.
    const bool hinted = tool_tip_presentation_ == ToolTipPresentation::field_hint;
    const Dirty effects = hinted ? Dirty::semantics | Dirty::paint : Dirty::semantics;
    invalidate(effects);
    if (hinted) {
        for (const Ptr& child : children_) {
            if ((*child).tool_tip_presentation_ == ToolTipPresentation::field_hint) {
                (*child).invalidate(Dirty::paint);
            }
        }
    }
    // The change's handlers may drop the last reference to this control
    // (audit 2026-12-20 Q21-004): the root is read only through the token.
    const detail::Survival<Control> self = detail::survival_of(*this);
    publish_change(tool_tip_text_changed_, tool_tip_text.read());
    if (!self.survived()) {
        return;
    }
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::tool_tip_text_changed(*owning_root, *this);
    }
}

void Control::prepare_write(const decltype(cursor)&, stxlib::Optional<CursorKind>&) {
    require_mutable();
    // A stock cursor replaces a custom image even when the stock value is
    // unchanged; the compare after this hook then skips the rest.
    if (!cursor_images_) {
        return;
    }
    cursor_images_.reset();
    invalidate(Dirty::semantics);
}

void Control::written(const decltype(cursor)&) {
    advance_inherited_generation();
    invalidate(Dirty::semantics);
    detail::call_out_last_to(&Control::on_cursor_changed, *this);
}

void Control::on_cursor_changed() {}

void Control::prepare_write(const decltype(back_color)&, stxlib::Optional<Color>& value) {
    require_mutable();
    if (value.absent() || value == back_color.read() || back_color_warned_) {
        return;
    }
    back_color_warned_ = true;
    warn_inline_colour("back_color");
}

void Control::written(const decltype(back_color)&) {
    advance_inherited_generation();
    invalidate_subtree(invalidation::content);
    detail::call_out_last_to(&Control::on_back_color_changed, *this);
}

void Control::on_back_color_changed() {}

void Control::prepare_write(const decltype(fore_color)&, stxlib::Optional<Color>& value) {
    require_mutable();
    if (value.absent() || value == fore_color.read() || fore_color_warned_) {
        return;
    }
    fore_color_warned_ = true;
    warn_inline_colour("fore_color");
}

void Control::written(const decltype(fore_color)&) {
    advance_inherited_generation();
    invalidate_subtree(invalidation::content);
    detail::call_out_last_to(&Control::on_fore_color_changed, *this);
}

void Control::on_fore_color_changed() {}

void Control::prepare_write(const decltype(minimum_size)&, Size& value) {
    require_mutable();
    if (!ic::admits_minimum_size(value, maximum_size.read())) {
        throw std::invalid_argument("GUI.Forms minimum size is invalid");
    }
}

void Control::written(const decltype(minimum_size)&) {
    const Size size = minimum_size.read();
    Rect next = requested_bounds_;
    next.width = std::max(next.width, size.width);
    next.height = std::max(next.height, size.height);
    if (next != requested_bounds_) {
        set_requested_bounds(next);
    } else {
        invalidate(invalidation::bounds);
    }
}

void Control::prepare_write(const decltype(maximum_size)&, Size& value) {
    require_mutable();
    if (!ic::admits_maximum_size(value, minimum_size.read())) {
        throw std::invalid_argument("GUI.Forms maximum size is invalid");
    }
}

void Control::written(const decltype(maximum_size)&) {
    const Size size = maximum_size.read();
    Rect next = requested_bounds_;
    if (size.width > 0.0) {
        next.width = std::min(next.width, size.width);
    }
    if (size.height > 0.0) {
        next.height = std::min(next.height, size.height);
    }
    if (next != requested_bounds_) {
        set_requested_bounds(next);
    } else {
        invalidate(invalidation::bounds);
    }
}

void Control::prepare_write(const decltype(viewport_fit)&, ViewportFit& value) {
    require_mutable();
    if (!valid_viewport_fit(value)) {
        throw std::invalid_argument("GUI.Forms viewport fit is invalid (valid_viewport_fit)");
    }
}

// A new answer or new bounds change how the window answers an overflow of
// this control's viewport: it is arranged again, and the pass checks it.
void Control::written(const decltype(viewport_fit)&) {
    invalidate(invalidation::bounds);
}

void Control::prepare_write(const decltype(design_size)&, Size& value) {
    require_mutable();
    const bool finite = std::isfinite(value.width) && std::isfinite(value.height);
    const bool both_zero = value.width == 0.0 && value.height == 0.0;
    const bool both_positive = value.width > 0.0 && value.height > 0.0;
    if (!finite || !(both_zero || both_positive)) {
        throw std::invalid_argument("GUI.Forms design size must be finite, and zero or positive on both sides");
    }
}

void Control::written(const decltype(design_size)&) {
    invalidate(invalidation::bounds);
}

void Control::prepare_write(const decltype(margin)&, Insets& value) {
    require_mutable();
    validate_insets(value, "GUI.Forms margin must be finite and nonnegative");
}

void Control::written(const decltype(margin)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
    detail::call_out_last_to(&Control::on_margin_changed, *this);
}

void Control::on_margin_changed() {}

void Control::prepare_write(const decltype(padding)&, Insets& value) {
    require_mutable();
    validate_insets(value, "GUI.Forms padding must be finite and nonnegative");
}

std::shared_ptr<const ChildRelations> Control::child_relations() const {
    return std::shared_ptr<const ChildRelations>{};
}

void Control::set_child_relations(const std::shared_ptr<const ChildRelations>& relations) {
    require_mutable();
    if (relations) {
        throw std::invalid_argument("GUI.Forms child relations: this control keeps none over its children");
    }
}

void Control::written(const decltype(padding)&) {
    invalidate(invalidation::bounds);
    detail::call_out_last_to(&Control::on_padding_changed, *this);
}

void Control::on_padding_changed() {}

void Control::prepare_write(const decltype(dock)&, DockStyle& value) {
    require_mutable();
    if (!valid_dock(value)) {
        throw std::invalid_argument("GUI.Forms DockStyle value is invalid");
    }
}

void Control::written(const decltype(dock)&) {
    recapture_anchor_reference();
    invalidate(invalidation::bounds);
    detail::call_out_last_to(&Control::on_dock_changed, *this);
}

void Control::on_dock_changed() {}

void Control::prepare_write(const decltype(anchor)&, AnchorStyles& value) {
    require_mutable();
    if (!valid_anchor(value)) {
        throw std::invalid_argument("GUI.Forms AnchorStyles contains unknown flags");
    }
}

void Control::written(const decltype(anchor)&) {
    recapture_anchor_reference();
    invalidate(invalidation::bounds);
}

// The self alignments change only where the parent places the control, so
// they dirty it as margin does: its measure and arrange, which reach the
// parent's layout.
void Control::prepare_write(const decltype(justify_self)&, SelfAlignment& value) {
    require_mutable();
    if (!valid_self_alignment(value)) {
        throw std::invalid_argument("GUI.Forms SelfAlignment value is invalid");
    }
}

void Control::written(const decltype(justify_self)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
}

void Control::prepare_write(const decltype(align_self)&, SelfAlignment& value) {
    require_mutable();
    if (!valid_self_alignment(value)) {
        throw std::invalid_argument("GUI.Forms SelfAlignment value is invalid");
    }
}

void Control::written(const decltype(align_self)&) {
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
}

void Control::prepare_write(const decltype(auto_size_mode)&, AutoSizeMode& value) {
    require_mutable();
    if (value != AutoSizeMode::grow_and_shrink && value != AutoSizeMode::grow_only) {
        throw std::invalid_argument("GUI.Forms AutoSizeMode value is invalid");
    }
}

void Control::written(const decltype(auto_size_mode)&) {
    if (!auto_size.read()) {
        return;
    }
    anchor_reference_.reset();
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
}

void Control::prepare_write(const decltype(layout_direction)&, LayoutDirection& value) {
    require_mutable();
    if (value != LayoutDirection::inherit && value != LayoutDirection::left_to_right &&
        value != LayoutDirection::right_to_left) {
        throw std::invalid_argument("GUI.Forms LayoutDirection value is invalid");
    }
}

void Control::written(const decltype(layout_direction)&) {
    // Every control whose resolved direction changes, this one and the
    // descendants that inherit it, is invalidated and announced; a write
    // that leaves the resolved value as it was (inherit to an equal
    // explicit value) moves nothing.
    std::vector<Ptr> announcements{};
    refresh_resolved_direction(DirectionWalk::changed_branches, announcements);
    // An announced handler may destroy this control.
    const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
    announce_direction_changes(announcements);
    if (!caller.survived()) {
        return;
    }
    detail::call_out_last_to(&Control::on_layout_direction_changed, *this);
}

void Control::on_layout_direction_changed() {}

void Control::on_right_to_left_changed() {
    const bool right_to_left = resolved_direction_ == LayoutDirection::right_to_left;
    publish_change(right_to_left_changed_, right_to_left);
}

void Control::refresh_resolved_direction(DirectionWalk walk, std::vector<Ptr>& announcements) {
    // One frame per control still to visit, with the resolved direction of
    // its parent (already refreshed: the walk is preorder). Frames borrow
    // the controls: the walk runs no callbacks, so the tree cannot change
    // under it.
    struct DirectionFrame final {
        Control* control{nullptr};
        LayoutDirection above{LayoutDirection::left_to_right};
    };
    const Ptr visual_parent = parent_.lock();
    const LayoutDirection root_above = visual_parent ? (*visual_parent).resolved_direction_
                                                     : LayoutDirection::left_to_right;
    stx::Vector<DirectionFrame> pending{};
    pending.reserve_or_throw(children_.size() + 1U);
    pending.append_or_throw(DirectionFrame{this, root_above});
    while (!pending.empty()) {
        const DirectionFrame frame = pending.take_last();
        Control& current = *frame.control;
        const LayoutDirection own = current.layout_direction.read();
        const LayoutDirection resolved = own != LayoutDirection::inherit ? own : frame.above;
        const bool changed = resolved != current.resolved_direction_;
        current.resolved_direction_ = resolved;
        if (resolved != current.announced_direction_) {
            const Ptr held = current.weak_from_this().lock();
            // A control not yet owned (inside its constructor) has no
            // subscriber and is not attached: it takes the value silently.
            if (held) {
                announcements.push_back(held);
            } else {
                current.announced_direction_ = resolved;
            }
        }
        if (!changed && walk == DirectionWalk::changed_branches) {
            continue;
        }
        // Pushed last to first, so the first child in painter order is
        // visited (and announced) first.
        for (std::size_t index = current.children_.size(); index > 0U; --index) {
            const Ptr& child = current.children_[index - 1U];
            if (child) {
                pending.append_or_throw(DirectionFrame{child.get(), resolved});
            }
        }
    }
}

void Control::announce_direction_changes(const std::vector<Ptr>& announcements) {
    // Direction mirrors where children, parts and text are placed, never
    // their measured sizes.
    constexpr Dirty effects = Dirty::arrange | Dirty::paint | Dirty::hit_test |
                              Dirty::semantics | Dirty::accessibility;
    for (const Ptr& changed : announcements) {
        Control& control = *changed;
        // A handler earlier in the list may have disposed the control, or
        // announced it through a nested change.
        if (!control.is_alive()) {
            continue;
        }
        if (control.announced_direction_ == control.resolved_direction_) {
            continue;
        }
        control.announced_direction_ = control.resolved_direction_;
        control.invalidate(effects);
        // Held: `announcements` holds each control; nothing of this one is
        // read after (written(layout_direction) checks its own survival).
        detail::call_out_held_to(&Control::on_right_to_left_changed, control);
    }
}

void Control::prepare_write(const decltype(tab_index)&, std::uint32_t&) {
    require_mutable();
}

void Control::written(const decltype(tab_index)&) {
    invalidate(Dirty::semantics | Dirty::accessibility);
    detail::call_out_last_to(&Control::on_tab_index_changed, *this);
}

void Control::on_tab_index_changed() {}

void Control::prepare_write(const decltype(tab_stop)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(tab_stop)&) {
    invalidate(Dirty::semantics | Dirty::accessibility);
    detail::call_out_last_to(&Control::on_tab_stop_changed, *this);
}

void Control::on_tab_stop_changed() {}

void Control::prepare_write(const decltype(allow_drop)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(allow_drop)&) {
    // The control as the hooks' caller (audit 2026-12-20 Q21-004): a
    // handler they run may drop the last reference to it, so survival is
    // the token's to say, before is_alive() (disposed) is read.
    const detail::Survival<Control> self = detail::survival_of(*this);
    if ((attached_root() != nullptr) && !allow_drop.read()) {
        detail::SurfaceTreeAccess::on_eligibility_changed(*attached_root(), shared_from_this());
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    invalidate(Dirty::semantics | Dirty::hit_test);
}

void Control::prepare_write(const decltype(hit_test_transparent)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(hit_test_transparent)&) {
    // The control as the hooks' caller (audit 2026-12-20 Q21-004): a
    // handler they run may drop the last reference to it, so survival is
    // the token's to say, before is_alive() (disposed) is read.
    const detail::Survival<Control> self = detail::survival_of(*this);
    if ((attached_root() != nullptr) && hit_test_transparent.read()) {
        detail::SurfaceTreeAccess::on_hit_test_transparency_changed(*attached_root(), shared_from_this());
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    invalidate(Dirty::hit_test | Dirty::semantics | Dirty::accessibility);
}

void Control::prepare_write(const decltype(accessible_name)&, std::string&) {
    require_mutable();
}

void Control::written(const decltype(accessible_name)&) {
    invalidate(Dirty::semantics);
}

void Control::prepare_write(const decltype(accessible_description)&, std::string&) {
    require_mutable();
}

void Control::written(const decltype(accessible_description)&) {
    invalidate(Dirty::semantics);
}

void Control::recapture_anchor_reference() {
    anchor_reference_.reset();
    if (dock.read() != DockStyle::none) {
        return;
    }
    const Ptr owner = parent();
    if (!owner || (*owner).attached_root() == nullptr) {
        return;
    }
    const Rect& owner_bounds = (*owner).arranged_bounds_;
    const bool owner_arranged = owner_bounds.width > 0.0 || owner_bounds.height > 0.0;
    const bool arranged = arranged_bounds_.width > 0.0 || arranged_bounds_.height > 0.0;
    if (!owner_arranged || !arranged) {
        return;
    }
    const Rect client = client_rect({owner_bounds.width, owner_bounds.height}, (*owner).padding.read());
    anchor_reference_.set(AnchorReference{arranged_bounds_, client});
}

Size Control::get_preferred_size(Size proposed) {
    return detail::call_out_last_to(&Control::measure, *this, unconstrained_if_zero(proposed));
}

Rect Control::arranged_bounds() const {
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*attached_root(), detail::ReadSettle::geometry);
    }
    return arranged_bounds_;
}

void Control::suspend_layout() {
    require_mutable();
    if (detail::ControlTreeAccess::root_layout_suspend_depth(*this) == std::numeric_limits<std::uint32_t>::max()) {
        throw std::overflow_error("GUI.Forms layout suspension depth overflow");
    }
    // The subtree's layout flags are read; touches below settle first.
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    if (detail::ControlTreeAccess::root_layout_suspend_depth(*this) == 0U &&
        has_dirty(detail::ControlTreeAccess::root_subtree_dirty(*this), Dirty::layout)) {
        detail::ControlTreeAccess::root_layout_deferred(*this) = true;
        ++detail::ControlTreeAccess::root_layout_requested_revision(*this);
        if (owning_root != nullptr) {
            detail::SurfaceTreeAccess::list_layout_deferred(*owning_root, *this);
        }
    }
    ++detail::ControlTreeAccess::root_layout_suspend_depth(*this);
}

void Control::resume_layout(bool perform_pending_layout) {
    require_mutable();
    // WinForms tolerates an unmatched ResumeLayout. Keeping that behavior is
    // important for generated/designer code which may unwind conditionally.
    if (detail::ControlTreeAccess::root_layout_suspend_depth(*this) == 0U) {
        return;
    }
    // The pending touches note their requests while this control is still
    // suspended, as they did at their writes.
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    --detail::ControlTreeAccess::root_layout_suspend_depth(*this);
    if (detail::ControlTreeAccess::root_layout_suspend_depth(*this) != 0U || !perform_pending_layout ||
        !detail::ControlTreeAccess::root_layout_deferred(*this)) {
        return;
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*attached_root(), detail::ReadSettle::layout_now);
    }
}

void Control::perform_layout() {
    require_mutable();
    // A suspended request is revisioned by the ordinary invalidation path so
    // every suspended ancestor observes the same mutation exactly once.
    if (detail::ControlTreeAccess::root_layout_suspend_depth(*this) == 0U) {
        ++detail::ControlTreeAccess::root_layout_requested_revision(*this);
    }
    detail::ControlTreeAccess::root_layout_deferred(*this) = true;
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::list_layout_deferred(*owning_root, *this);
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::hit_test |
               Dirty::semantics | Dirty::accessibility);
    if (attached_root() != nullptr && detail::ControlTreeAccess::root_layout_suspend_depth(*this) == 0U) {
        detail::SurfaceTreeAccess::settle_for_read(*attached_root(), detail::ReadSettle::layout_now);
    }
}

LayoutTransactionState Control::layout_transaction_state() const {
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    return {detail::ControlTreeAccess::root_layout_suspend_depth(*this), detail::ControlTreeAccess::root_layout_deferred(*this),
            detail::ControlTreeAccess::root_layout_requested_revision(*this),
            detail::ControlTreeAccess::root_layout_committed_revision(*this)};
}

Dirty Control::child_touch_escalation() const noexcept {
    return Dirty::none;
}

Dirty Control::dirty() const {
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    return detail::ControlTreeAccess::root_dirty(*this);
}

std::uint64_t Control::measure_generation() const {
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    return detail::tracker::layout_generations(*this).measure_generation;
}

Dirty Control::subtree_dirty() const {
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    return detail::ControlTreeAccess::root_subtree_dirty(*this);
}

Rect Control::absolute_bounds() const {
    const ScaleFrame frame = window_frame();
    const Rect local{0.0, 0.0, arranged_bounds_.width, arranged_bounds_.height};
    const Rect result = frame_to_outer(frame, local);
    return result;
}

ScaleFrame Control::window_frame() const {
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*attached_root(), detail::ReadSettle::geometry);
        const ScaleFrame placed = detail::SurfaceTreeAccess::local_frame_of(*attached_root(), *this);
        return placed;
    }
    // Detached: the positions and content frames up the chain, as the
    // window composes them (SurfaceRoot::local_frame_of), with no root
    // frame above.
    ScaleFrame frame{Point{arranged_bounds_.x, arranged_bounds_.y}, 1.0};
    for (const Control* ancestor = parent_link_; ancestor != nullptr; ancestor = (*ancestor).parent_link_) {
        const ScaleFrame placed{Point{(*ancestor).arranged_bounds_.x, (*ancestor).arranged_bounds_.y}, 1.0};
        const ScaleFrame ancestor_frame = compose_frames(placed, detail::ControlTreeAccess::root_content_frame(*ancestor));
        frame = compose_frames(ancestor_frame, frame);
    }
    return frame;
}

MouseEventArgs Control::mouse_event_arguments(const PointerEvent& event) const {
    if (attached_root() != nullptr) {
        const MouseEventArgs routed = (*attached_root()).mouse_event_arguments(*this, event);
        return routed;
    }
    const ScaleFrame frame = window_frame();
    const MouseEventArgs detached = gui_forms::mouse_event_arguments(event, frame, event.click_count);
    return detached;
}

PointerLocation Control::pointer_location() const {
    PointerLocation location{};
    // Detached, or in a window that has seen no pointer event: all zero.
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root == nullptr || !detail::SurfaceTreeAccess::pointer_seen(*owning_root)) {
        return location;
    }
    location = (*attached_root()).pointer_location();
    location.location = point_from_window(location.window_position);
    return location;
}

Point Control::point_to_window(Point local) const {
    const ScaleFrame frame = window_frame();
    const Point placed = frame_to_outer(frame, local);
    return placed;
}

Point Control::point_from_window(Point window_point) const {
    const ScaleFrame frame = window_frame();
    const Point local = frame_to_inner(frame, window_point);
    return local;
}

Rect Control::rectangle_to_window(Rect local) const {
    const ScaleFrame frame = window_frame();
    const Rect placed = frame_to_outer(frame, local);
    return placed;
}

Rect Control::rectangle_from_window(Rect window_rectangle) const {
    const ScaleFrame frame = window_frame();
    const Rect local = frame_to_inner(frame, window_rectangle);
    return local;
}

namespace {

// The window frame read behind the fail-fast gate (Control::hit_frame).
struct WindowFrameRead final {
    const Control* control{};

    ScaleFrame operator()() const {
        return (*control).window_frame();
    }
};

// One invalidation behind the fail-fast gate (Control::invalidate_if_alive).
struct InvalidationCall final {
    Control* control{};
    Dirty dirty{};

    void operator()() const {
        (*control).invalidate(dirty);
    }
};

} // namespace

namespace {

// The committed window frame read behind the fail-fast gate (Control::
// committed_window_frame): no layout.
struct CommittedFrameRead final {
    const Control* control{};
    const SurfaceRoot* root{};

    ScaleFrame operator()() const {
        const ScaleFrame placed = detail::SurfaceTreeAccess::local_frame_of(*root, *control);
        return placed;
    }
};

} // namespace

ScaleFrame Control::committed_window_frame() const noexcept {
    const SurfaceRoot* const root = attached_root();
    if (root != nullptr) {
        const CommittedFrameRead read{this, root};
        const ScaleFrame placed = detail::call_library_failing_fast("control.committed_window_frame", read);
        return placed;
    }
    ScaleFrame frame{Point{arranged_bounds_.x, arranged_bounds_.y}, 1.0};
    for (const Control* ancestor = parent_link_; ancestor != nullptr; ancestor = (*ancestor).parent_link_) {
        const ScaleFrame placed{Point{(*ancestor).arranged_bounds_.x, (*ancestor).arranged_bounds_.y}, 1.0};
        const ScaleFrame ancestor_frame = compose_frames(placed, detail::ControlTreeAccess::root_content_frame(*ancestor));
        frame = compose_frames(ancestor_frame, frame);
    }
    return frame;
}

stxlib::Optional<ScaleFrame> Control::hit_frame() const noexcept {
    if (!is_alive()) {
        return stxlib::Optional<ScaleFrame>::none();
    }
    const WindowFrameRead read{this};
    const ScaleFrame frame = detail::call_library_failing_fast("control.hit_frame", read);
    return stxlib::Optional<ScaleFrame>::of(frame);
}

stxlib::Optional<Rect> Control::hit_absolute_bounds() const noexcept {
    const stxlib::Optional<ScaleFrame> frame = hit_frame();
    if (frame.absent()) {
        return stxlib::Optional<Rect>::none();
    }
    const Rect local{0.0, 0.0, arranged_bounds_.width, arranged_bounds_.height};
    return stxlib::Optional<Rect>::of(frame_to_outer((*frame.value()), local));
}

stxlib::Optional<Point> Control::hit_point_from_window(Point window_point) const noexcept {
    const stxlib::Optional<ScaleFrame> frame = hit_frame();
    if (frame.absent()) {
        return stxlib::Optional<Point>::none();
    }
    return stxlib::Optional<Point>::of(frame_to_inner((*frame.value()), window_point));
}

stxlib::Optional<Rect> Control::hit_rectangle_from_window(Rect window_rectangle) const noexcept {
    const stxlib::Optional<ScaleFrame> frame = hit_frame();
    if (frame.absent()) {
        return stxlib::Optional<Rect>::none();
    }
    return stxlib::Optional<Rect>::of(frame_to_inner((*frame.value()), window_rectangle));
}

bool Control::contains(const Control& candidate) const noexcept {
    for (const Control* current = candidate.parent_link_; current != nullptr; current = (*current).parent_link_) {
        if (current == this) {
            return true;
        }
    }
    return false;
}

Control::Ptr Control::get_child_at_point(
    Point client_point, GetChildAtPointSkip skip) const {
    if (!std::isfinite(client_point.x) || !std::isfinite(client_point.y)) {
        throw std::invalid_argument(
            "GUI.Forms child lookup point must be finite");
    }
    if (!valid_child_skip(skip)) {
        throw std::invalid_argument(
            "GUI.Forms GetChildAtPointSkip contains unknown flags");
    }
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::geometry);
    }
    if (!child_viewport_rectangle().contains(client_point)) {
        return {};
    }
    // The overlay lies over the children where it takes the pointer
    // (overlay_hit_rectangles): no child is found there.
    std::array<Rect, maximum_overlay_hit_rectangles> overlay{};
    const std::size_t overlaid = std::min(overlay_hit_rectangles(overlay), overlay.size());
    for (std::size_t index = 0U; index < overlaid; ++index) {
        if (overlay[index].contains(client_point)) {
            return {};
        }
    }
    for (ChildList::const_reverse_iterator current = children_.rbegin();
         current != children_.rend();
         ++current) {
        const Ptr& child = *current;
        if (!child || !(*child).is_alive()) {
            continue;
        }
        if (has_child_skip(skip, GetChildAtPointSkip::invisible) &&
            !(*child).visible.read()) {
            continue;
        }
        if (has_child_skip(skip, GetChildAtPointSkip::disabled) &&
            !(*child).enabled.read()) {
            continue;
        }
        if (has_child_skip(skip, GetChildAtPointSkip::transparent) &&
            (*child).hit_test_transparent.read()) {
            continue;
        }
        if ((*child).arranged_bounds_.contains(client_point)) {
            return child;
        }
    }
    return {};
}

Control::Ptr Control::get_next_control(const Ptr& control,
                                       bool forward) const {
    std::vector<Ptr> ordered;
    collect_tab_order_controls(*this, ordered);
    if (ordered.empty()) {
        return {};
    }
    if (!control || control.get() == this) {
        return forward ? ordered.front() : ordered.back();
    }
    const ChildList::iterator found =
        std::find(ordered.begin(), ordered.end(), control);
    if (found == ordered.end()) {
        return {};
    }
    if (forward) {
        const ChildList::iterator next = std::next(found);
        return next == ordered.end() ? Ptr{} : *next;
    }
    return found == ordered.begin() ? Ptr{} : *std::prev(found);
}

bool Control::tab_order_less(const Ptr& left, const Ptr& right) noexcept {
    if (!left) {
        return false;
    }
    if (!right) {
        return true;
    }
    return (*left).tab_index.read() < (*right).tab_index.read();
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 160 bytes per level
void Control::collect_tab_order_controls(const Control& owner,
                                         std::vector<Ptr>& ordered) {
    stx::Vector<Ptr> children = stx::Vector<Ptr>::snapshot(owner.children());
    {
        const stx::Vector<Ptr>::Write order = children.mutable_view();
        std::stable_sort(order.begin(), order.end(), &Control::tab_order_less);
    }
    for (const Ptr& child : children.view()) {
        if (!child || !(*child).is_alive() ||
            (*child).parent().get() != &owner) {
            continue;
        }
        ordered.push_back(child);
        collect_tab_order_controls(*child, ordered);
    }
}

void Control::bring_to_front() {
    require_mutable();
    if (Ptr owner = parent()) {
        static_cast<void>((*owner).set_child_index_from_top(runtime_id_, 0U));
    }
}

void Control::send_to_back() {
    require_mutable();
    if (Ptr owner = parent()) {
        const std::size_t index = (*owner).children_.empty()
            ? 0U : (*owner).children_.size() - 1U;
        static_cast<void>((*owner).set_child_index_from_top(runtime_id_, index));
    }
}

void Control::prepare_write(const decltype(focusable)&, bool&) {
    require_mutable();
}

void Control::written(const decltype(focusable)&) {
    // The control as the hooks' caller (audit 2026-12-20 Q21-004): a
    // handler they run may drop the last reference to it, so survival is
    // the token's to say, before is_alive() (disposed) is read.
    const detail::Survival<Control> self = detail::survival_of(*this);
    if ((attached_root() != nullptr) && !focusable.read()) {
        detail::SurfaceTreeAccess::on_eligibility_changed(*attached_root(), shared_from_this());
    }
    if (!self.survived() || !is_alive()) {
        return;
    }
    invalidate_declared(invalidation::focusability);
}

bool Control::perform_validation(Control* destination, bool bulk) {
    require_mutable();
    if (!causes_validation.read()) {
        return true;
    }
    ControlValidationEvent event{this, destination, bulk, false};
    if (!detail::call_out_to(detail::CallOutCaller::of(*this), &Control::on_validating, *this, event)) {
        return !event.cancel;
    }
    if (!is_alive() || event.cancel) {
        return !event.cancel;
    }
    detail::call_out_last_to(&Control::on_validated, *this);
    return true;
}

void Control::prepare_write(const decltype(classes)&, std::vector<std::string>& value) {
    require_mutable();
    std::vector<std::string> unique;
    unique.reserve(value.size());
    for (std::string& name : value) {
        if (!valid_style_class_name(name)) {
            throw std::invalid_argument("GUI.Forms style class names are lowercase letters, digits, '-' and '_'");
        }
        const bool repeated = std::find(unique.begin(), unique.end(), name) != unique.end();
        if (!repeated) {
            unique.push_back(std::move(name));
        }
    }
    value = std::move(unique);
}

void Control::written(const decltype(classes)&) {
    refresh_text_font();
    invalidate(invalidation::content);
    // A rule with ancestor compounds reads these classes from every
    // descendant (selector step 4): they resolve again.
    if (!children_.empty() && reads_ancestors()) {
        restyle_descendants();
    }
}

bool Control::reads_ancestors() const noexcept {
    if (product::rules_use_ancestors(*this)) {
        return true;
    }
    const CompiledThemeRules* const look = look_rules();
    if (look != nullptr && (*look).uses_ancestors()) {
        return true;
    }
    SurfaceRoot* const owning_root = attached_root();
    const CompiledThemeRules* const user = owning_root == nullptr ? nullptr : (*owning_root).user_theme_rules();
    return user != nullptr && (*user).uses_ancestors();
}

void Control::restyle_descendants() {
    // Each descendant's own font is resolved again, as the classes
    // capability does for the control itself, in pre-order, walked in
    // fixed storage (the depth rule): marking changes no child list.
    for (const Ptr& child : children_) {
        if (!child) {
            continue;
        }
        detail::SubtreeWalk walk(*child);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            (*current).refresh_text_font();
            (*current).invalidate(invalidation::content);
        }
    }
}

void Control::prepare_write(const decltype(ceremonial)&, bool&) {
    require_mutable();
}

// The ambient effects' area cap is decided per part over the whole subtree.
void Control::written(const decltype(ceremonial)&) {
    advance_inherited_generation();
    invalidate_subtree(invalidation::content);
}

bool Control::on_ceremonial_surface() const noexcept {
    const bool ceremonial_surface = inherited_values().ceremonial;
    return ceremonial_surface;
}

bool Control::add_class(std::string_view name) {
    require_mutable();
    if (!valid_style_class_name(name)) {
        throw std::invalid_argument("GUI.Forms style class names are lowercase letters, digits, '-' and '_'");
    }
    if (has_class(name)) {
        return false;
    }
    std::vector<std::string> next = classes.read();
    next.emplace_back(name);
    classes = std::move(next);
    return true;
}

bool Control::remove_class(std::string_view name) {
    require_mutable();
    std::vector<std::string> next = classes.read();
    const std::vector<std::string>::iterator found = std::find(next.begin(), next.end(), name);
    if (found == next.end()) {
        return false;
    }
    next.erase(found);
    classes = std::move(next);
    return true;
}

bool Control::has_class(std::string_view name) const noexcept {
    for (const std::string& present : classes.read()) {
        if (present == name) {
            return true;
        }
    }
    return false;
}

InlineStyleResult Control::set_inline_style(std::string_view text) {
    require_mutable();
    if (text.empty()) {
        if (inline_style_ == nullptr) {
            return InlineStyleResult::applied({});
        }
        inline_style_.reset();
        inline_style_lender_.invalidate();
        // The caches keyed by the style's address are dropped: a later
        // style may be allocated where this one was.
        refresh_text_font();
        invalidate(invalidation::content);
        return InlineStyleResult::applied({});
    }
    const std::string file = "inline:" + std::string(stable_id().value());
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::shared_ptr<const detail::ControlInlineStyle> compiled =
        detail::compile_inline_style(text, anatomy(), stable_id().value(), file, product::theme_of(*this), diagnostics);
    // A refused style changes nothing (B2).
    if (compiled == nullptr) {
        return InlineStyleResult::refused(std::move(diagnostics));
    }
    inline_style_ = std::move(compiled);
    inline_style_lender_.invalidate();
    refresh_text_font();
    invalidate(invalidation::content);
    return InlineStyleResult::applied(std::move(diagnostics));
}

InlineStyleResult Control::set_inline_style(const CompiledInlineStyle& style) {
    require_mutable();
    if (style.sheet.empty()) {
        return set_inline_style(std::string_view{});
    }
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    std::shared_ptr<const detail::ControlInlineStyle> baked =
        detail::baked_inline_style(style, product::theme_of(*this), diagnostics);
    if (baked == nullptr) {
        return InlineStyleResult::refused(std::move(diagnostics));
    }
    inline_style_ = std::move(baked);
    inline_style_lender_.invalidate();
    refresh_text_font();
    invalidate(invalidation::content);
    return InlineStyleResult::applied(std::move(diagnostics));
}

BorrowedText Control::inline_style() const noexcept {
    std::string_view text{};
    if (inline_style_ != nullptr) {
        text = (*inline_style_).text;
    }
    return detail::lend_text(text, inline_style_lender_);
}

const CompiledThemeRules* Control::inline_style_rules() const noexcept {
    if (inline_style_ == nullptr) {
        return nullptr;
    }
    return &(*inline_style_).rules;
}

const CompiledThemeRules* Control::look_rules() const noexcept {
    if (composite_look_ == nullptr) {
        return nullptr;
    }
    const CompiledThemeRules* const rules = (*composite_look_).rules_for(product::theme_of(*this));
    return rules;
}

void Control::set_composite_look(std::shared_ptr<detail::CompositeLook> look) {
    require_mutable();
    if (composite_look_ == look) {
        return;
    }
    release_composite_look();
    composite_look_ = std::move(look);
    // Attached, the theme in effect is known now: prepared before any
    // resolution reads the look. Detached, attachment prepares it.
    if (attached_root() != nullptr) {
        prepare_composite_look();
    }
    refresh_text_font();
    invalidate(invalidation::content);
}

void Control::prepare_composite_look() {
    if (composite_look_ == nullptr) {
        return;
    }
    (*composite_look_).prepare(product::theme_of(*this), composite_look_held_);
}

void Control::release_composite_look() noexcept {
    if (composite_look_ == nullptr) {
        return;
    }
    (*composite_look_).release(composite_look_held_);
}

void Control::prepare_composite_looks() {
    // Pre-order, in fixed storage (the depth rule); preparing changes no
    // child list.
    detail::SubtreeWalk walk(*this);
    for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
        (*current).prepare_composite_look();
    }
}

void Control::set_custom_cursor(CursorImagesPtr images, CursorKind fallback) {
    require_mutable();
    if (cursor_images_ == images && cursor.read() == stxlib::Optional<CursorKind>::of(fallback)) {
        return;
    }
    // The stock write drops the old images first (its prepare hook).
    cursor = stxlib::Optional<CursorKind>::of(fallback);
    cursor_images_ = std::move(images);
    invalidate(Dirty::semantics);
}

CursorImagesPtr Control::effective_cursor_images() const noexcept {
    const Control* current = this;
    Ptr owner;
    while (current != nullptr) {
        if ((*current).cursor.read().present()) {
            return (*current).cursor_images_;
        }
        owner = (*current).parent_.lock();
        current = owner.get();
    }
    return {};
}

std::string Control::field_hint_text() const {
    const Control* current = this;
    Ptr owner;
    while (current != nullptr && (*current).tool_tip_presentation_ == ToolTipPresentation::field_hint) {
        if (!(*current).tool_tip_text.read().empty()) {
            return (*current).tool_tip_text.read();
        }
        owner = (*current).parent_.lock();
        current = owner.get();
    }
    return {};
}

CursorKind Control::effective_cursor() const noexcept {
    const CursorKind kind = inherited_values().cursor;
    return kind;
}

// recursion-bound: maximum_control_tree_depth; stack 112 bytes per level
STXLIB_UNTRACED const Control::InheritedValues& Control::inherited_values() const noexcept {
    InheritedValues& kept = detail::tracker::granted_by_tree(*this).values;
    const std::uint64_t now = current_inherited_generation();
    // The kept values are a copy, so they are used only while current and
    // while they claim no more than the control's own facts allow: kept
    // visible or enabled with the control's own fact false is a stale or
    // corrupted copy, and the values are derived again (bit-flip run 7, F4).
    const bool claims_allowed = (!kept.visible || visible.read()) && (!kept.enabled || enabled.read());
    if (kept.generation == now && claims_allowed) {
        return kept;
    }
    InheritedValues computed{};
    computed.theme_override = theme_override_.get();
    computed.back_color = back_color.read();
    computed.fore_color = fore_color.read();
    const bool alive = is_alive();
    computed.visible = visible.read() && !detail::tracker::granted_by_tree(*this).layout_collapsed && alive;
    computed.enabled = enabled.read() && alive;
    computed.ceremonial = ceremonial.read();
    const Ptr visual_parent = parent_.lock();
    if (visual_parent) {
        const InheritedValues& above = (*visual_parent).inherited_values();
        if (computed.theme_override == nullptr) {
            computed.theme_override = above.theme_override;
        }
        if (computed.back_color.absent() && !stops_inherited_colours_) {
            computed.back_color = above.back_color;
        }
        if (computed.fore_color.absent() && !stops_inherited_colours_) {
            computed.fore_color = above.fore_color;
        }
        computed.cursor = cursor.read().value_or(above.cursor);
        computed.visible = computed.visible && above.visible;
        computed.enabled = computed.enabled && above.enabled;
        computed.ceremonial = computed.ceremonial || above.ceremonial;
    } else {
        computed.cursor = cursor.read().value_or(CursorKind::arrow);
    }
    computed.generation = now;
    kept = computed;
    return kept;
}

void Control::stop_inherited_colours() {
    if (stops_inherited_colours_) {
        return;
    }
    stops_inherited_colours_ = true;
    advance_inherited_generation();
    invalidate_subtree(invalidation::content);
}

bool Control::effectively_visible() const noexcept {
    const bool shown = inherited_values().visible;
    return shown;
}

bool Control::effectively_enabled() const noexcept {
    const bool usable = inherited_values().enabled;
    return usable;
}

STXLIB_UNTRACED bool Control::eligible_for_input() const noexcept {
    return attached_root() != nullptr && !initialization_blocked() &&
           effectively_visible() && effectively_enabled();
}

void Control::set_pointer_capture(bool captured) {
    require_mutable();
    if (attached_root() == nullptr) {
        if (!captured) {
            return;
        }
        throw std::logic_error(
            "GUI.Forms pointer capture requires an attached control");
    }
    if (captured) {
        (*attached_root()).capture_pointer(shared_from_this());
    } else if ((*attached_root()).captured_control().get() == this) {
        (*attached_root()).release_pointer();
    }
}

bool Control::has_pointer_capture() const noexcept {
    SurfaceRoot* const owning_root = attached_root();
    return owning_root != nullptr && (*owning_root).captured_control().get() == this;
}

RelativePointerGrant Control::request_relative_pointer(RelativePointerRequest request) {
    require_mutable();
    if (attached_root() == nullptr) {
        RelativePointerGrant refused{};
        refused.result = RelativePointerResult::detached;
        return refused;
    }
    const RelativePointerGrant grant = (*attached_root()).begin_relative_pointer(shared_from_this(), request);
    return grant;
}

bool Control::release_relative_pointer() {
    require_mutable();
    if (!has_relative_pointer()) {
        return false;
    }
    const bool ended = (*attached_root()).end_relative_pointer(RelativePointerEnd::released);
    return ended;
}

bool Control::has_relative_pointer() const noexcept {
    SurfaceRoot* const owning_root = attached_root();
    return owning_root != nullptr && (*owning_root).relative_pointer_owner().get() == this;
}

bool Control::warp_pointer(Point position) {
    require_mutable();
    if (!has_relative_pointer()) {
        return false;
    }
    const Point in_window = point_to_window(position);
    const bool warped = (*attached_root()).warp_pointer(in_window);
    return warped;
}

void Control::set_paint_plane(PaintPlane plane) {
    require_mutable();
    if (!is_valid_paint_plane(plane)) {
        throw std::invalid_argument("invalid paint plane");
    }
    detail::tracker::Own& own = detail::tracker::writable_own_facts(*this);
    if (own.paint_plane == plane) {
        return;
    }
    if (attached_root() != nullptr) {
        // The root places the control first (damage, the kept chunk); the
        // authored plane follows once that succeeded, as the one plane did.
        detail::SurfaceTreeAccess::change_paint_plane(*attached_root(), *this, plane);
        own.paint_plane = plane;
        return;
    }
    own.paint_plane = plane;
    detail::ControlTreeAccess::root_display_chunk(*this).reset();
    invalidate(invalidation::paint_only);
}

void Control::set_content_effect(std::shared_ptr<const PaintGroupEffect> effect) {
    require_mutable();
    if (effect && !valid_paint_group_effect(*effect)) {
        throw std::invalid_argument("invalid content effect");
    }
    if (effect == content_effect_) {
        return;
    }
    content_effect_ = std::move(effect);
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
        // The group is drawn around the subtree's chunks, not in them: its
        // change is damaged here, as no description differs (E-3).
        detail::SurfaceTreeAccess::content_effect_changed(*attached_root(), *this);
    }
    // The whole subtree draws inside the group again; its damage grows by
    // the larger of the new reach and the last painted one
    // (SurfaceRoot::paint_damage_bounds_of).
    redraw_all(invalidation::paint_only);
}

void Control::refresh_theme_content_effect() {
    std::shared_ptr<const PaintGroupEffect> resolved = product::content_effect(*this);
    const bool same = resolved && theme_content_effect_ && *resolved == *theme_content_effect_;
    if (same || (!resolved && !theme_content_effect_)) {
        return;
    }
    theme_content_effect_ = std::move(resolved);
}

stxlib::Optional<DisplayChunkInfo> Control::display_chunk_info() const noexcept {
    if (!detail::ControlTreeAccess::root_display_chunk(*this)) {
        return stxlib::Optional<DisplayChunkInfo>::none();
    }
    return stxlib::Optional<DisplayChunkInfo>::of((*detail::ControlTreeAccess::root_display_chunk(*this)).info());
}

void Control::invalidate(Dirty requested_dirty) {
    require_mutable();
    if (requested_dirty == Dirty::none) {
        return;
    }
    ++detail::tracker::writable_layout_generations(*this).layout_revision;
    if (has_dirty(requested_dirty, Dirty::measure)) {
        requested_dirty |= Dirty::arrange;
    }
    if (has_dirty(requested_dirty, Dirty::style)) {
        requested_dirty |= Dirty::paint;
    }
    if (initialization_depth_ != 0) {
        pending_initialization_dirty_ |= requested_dirty;
        // A resolution read before the deferred mark lands is not kept past it.
        note_paint_and_content_marks(requested_dirty);
        return;
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::mark_dirty(*attached_root(), *this, requested_dirty);
        return;
    }
    add_dirty(requested_dirty);
    // A detached tree marks no ancestor's own flags, but an ancestor's cached
    // measure may read this control, so its generation still advances.
    const bool measure_requested = has_dirty(requested_dirty, Dirty::measure);
    for (Control* current = this; current != nullptr;) {
        detail::ControlTreeAccess::root_subtree_dirty(*current) |= requested_dirty;
        if (measure_requested && current != this) {
            (*current).advance_measure_generation();
        }
        if (has_dirty(requested_dirty, Dirty::layout) &&
            detail::ControlTreeAccess::root_layout_suspend_depth(*current) != 0U) {
            detail::ControlTreeAccess::root_layout_deferred(*current) = true;
            ++detail::ControlTreeAccess::root_layout_requested_revision(*current);
        }
        const std::shared_ptr<gui_forms::Control> visual_parent = (*current).parent_.lock();
        current = visual_parent.get();
    }
}

void Control::invalidate_if_alive(Dirty requested_dirty) noexcept {
    if (!is_alive()) {
        return;
    }
    const InvalidationCall call{this, requested_dirty};
    detail::call_out_last_gated("control.invalidate", call);
}

namespace {

// Names the control whose scroll-copy bands its root is marking, for the
// length of scroll_content's band marks (stage C, 2.9).
class ScrollBands final {
public:
    ScrollBands(SurfaceRoot& root, const Control& control) noexcept : root_(root) {
        detail::SurfaceTreeAccess::set_scroll_bands(root_, &control);
    }
    ScrollBands(const ScrollBands&) = delete;
    ScrollBands& operator=(const ScrollBands&) = delete;
    ScrollBands(ScrollBands&&) = delete;
    ScrollBands& operator=(ScrollBands&&) = delete;
    ~ScrollBands() { detail::SurfaceTreeAccess::set_scroll_bands(root_, nullptr); }

private:
    SurfaceRoot& root_;
};

} // namespace

bool Control::scroll_content(Rect area, Point offset) {
    require_mutable();
    if (!area.finite() || !std::isfinite(offset.x) || !std::isfinite(offset.y)) {
        throw std::invalid_argument("scrolled content area and offset must be finite");
    }
    const Rect visible = Rect::intersection(area, client_rectangle());
    if (visible.empty()) {
        return false;
    }
    SurfaceRoot* const owning_root = attached_root();
    const bool copied = initialization_depth_ == 0 && owning_root != nullptr &&
        (*owning_root).request_content_scroll(*this, visible, offset);
    if (!copied) {
        invalidate(visible);
        return false;
    }
    // Recorded again, its damage only the bands the copy exposed (already
    // damaged by the copy), in this control's coordinates. The bands are
    // the copy's, not a change of any item (stage C, 2.9).
    detail::SurfaceTreeAccess::note_scroll_copied(*owning_root, *this);
    const ScrollBands bands(*owning_root, *this);
    const double band_x = offset.x < 0.0 ? visible.right() + offset.x : visible.x;
    const double band_y = offset.y < 0.0 ? visible.bottom() + offset.y : visible.y;
    if (offset.x != 0.0) {
        invalidate(Rect{band_x, visible.y, std::abs(offset.x), visible.height});
    }
    if (offset.y != 0.0) {
        invalidate(Rect{visible.x, band_y, visible.width, std::abs(offset.y)});
    }
    return true;
}

void Control::invalidate(Rect local_damage) {
    require_mutable();
    ++detail::tracker::writable_layout_generations(*this).layout_revision;
    if (!local_damage.finite()) {
        throw std::invalid_argument("local paint damage must be finite");
    }
    local_damage = Rect::intersection(local_damage, client_rectangle());
    if (local_damage.empty()) {
        return;
    }
    if (initialization_depth_ != 0) {
        pending_initialization_dirty_ |= Dirty::paint;
        return;
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::mark_paint_dirty(*attached_root(), *this, local_damage);
        return;
    }
    detail::ControlTreeAccess::root_dirty(*this) |= Dirty::paint;
    for (Control* current = this; current != nullptr;) {
        detail::ControlTreeAccess::root_subtree_dirty(*current) |= Dirty::paint;
        const std::shared_ptr<gui_forms::Control> visual_parent = (*current).parent_.lock();
        current = visual_parent.get();
    }
}

void Control::redraw_all(Dirty kinds) {
    require_mutable();
    const Dirty folded = fold_subtree_regions(*this);
    invalidate_subtree(kinds | folded);
}

void Control::gather_content_regions() {}

Dirty Control::fold_content_regions() noexcept {
    return Dirty::none;
}

bool Control::request_content_gather() {
    if (attached_root() == nullptr || initialization_depth_ != 0) {
        return false;
    }
    detail::SurfaceTreeAccess::note_content_gather(*attached_root(), *this);
    return true;
}

void Control::invalidate_subtree(Dirty requested_dirty) {
    invalidate_subtree_marked(requested_dirty, detail::tracker::StateOnlyMark::none);
}

void Control::invalidate_states() {
    require_mutable();
    SurfaceRoot* const owning_root = attached_root();
    // Detached or being initialized: the paint mark it stands for.
    if (owning_root == nullptr || initialization_depth_ != 0) {
        invalidate(Dirty::paint);
        return;
    }
    // A state mark: recorded now, decided at the settle (stage C, 2.6).
    detail::SurfaceTreeAccess::mark_states(*owning_root, *this);
}

void Control::mark_items_moved() {
    require_mutable();
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root == nullptr || initialization_depth_ != 0 || !detail::retained_presenting() ||
        !detail::item_pieces()) {
        invalidate(Dirty::paint);
        return;
    }
    detail::SurfaceTreeAccess::mark_items_moved(*owning_root, *this);
}

void Control::invalidate_subtree_marked(Dirty requested_dirty, const detail::tracker::StateOnlyMark states_only) {
    require_mutable();
    if (requested_dirty == Dirty::none) {
        return;
    }
    ++detail::tracker::writable_layout_generations(*this).layout_revision;
    if (has_dirty(requested_dirty, Dirty::measure)) {
        requested_dirty |= Dirty::arrange;
    }
    if (has_dirty(requested_dirty, Dirty::style)) {
        requested_dirty |= Dirty::paint;
    }
    if (initialization_depth_ != 0) {
        pending_initialization_dirty_ |= requested_dirty;
        pending_initialization_subtree_ = true;
        note_paint_and_content_marks(requested_dirty);
        return;
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::mark_subtree_dirty(*attached_root(), *this, requested_dirty, states_only);
        return;
    }
    apply_subtree_dirty(*this, requested_dirty);
    for (Ptr visual_parent = parent(); visual_parent;
         visual_parent = (*visual_parent).parent()) {
        detail::ControlTreeAccess::root_subtree_dirty(*visual_parent) |= requested_dirty;
        if (has_dirty(requested_dirty, Dirty::measure)) {
            (*visual_parent).advance_measure_generation();
        }
        if (has_dirty(requested_dirty, Dirty::layout) &&
            detail::ControlTreeAccess::root_layout_suspend_depth(*visual_parent) != 0U) {
            detail::ControlTreeAccess::root_layout_deferred(*visual_parent) = true;
            ++detail::ControlTreeAccess::root_layout_requested_revision(*visual_parent);
        }
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 48 bytes per level
void Control::apply_subtree_dirty(Control& control, Dirty requested_dirty) {
    control.add_dirty(requested_dirty);
    detail::ControlTreeAccess::root_subtree_dirty(control) |= requested_dirty;
    if (has_dirty(requested_dirty, Dirty::layout) &&
        detail::ControlTreeAccess::root_layout_suspend_depth(control) != 0U) {
        detail::ControlTreeAccess::root_layout_deferred(control) = true;
        ++detail::ControlTreeAccess::root_layout_requested_revision(control);
    }
    for (const std::shared_ptr<gui_forms::Control>& child :
         control.children_) {
        apply_subtree_dirty(*child, requested_dirty);
    }
}

void Control::invalidate_declared(Dirty declared_effects) {
    require_mutable();
    if (declared_effects != Dirty::none) {
        invalidate(declared_effects);
        return;
    }
    // Audit A15: one behaviour in every build. The mutation has already
    // happened, so throwing would leave it applied and unpainted; the
    // conservative invalidation keeps the window correct and the counter
    // (undeclared_mutations) reports the missing declaration to tests.
    if (attached_root() != nullptr) {
        (*attached_root()).metrics().record_undeclared_mutation();
    }
    invalidate_subtree(invalidation::conservative_subtree);
}

void Control::begin_init() {
    require_mutable();
    ++initialization_depth_;
    if (initialization_depth_ == 1U && attached_root() != nullptr) {
        detail::SurfaceTreeAccess::on_eligibility_changed(*attached_root(), shared_from_this());
    }
}

void Control::publish_change(const void* event_key,
                             std::function<void()> publication) {
    if (!publication) {
        return;
    }
    if (initialization_depth_ == 0) {
        // A change publication emits an event; what it throws reaches the
        // caller as before (relayed), anything else fails fast.
        detail::call_out_last_relaying("control.publish_change", publication);
        return;
    }
    DeferredInitializationChangeList::iterator pending =
        pending_initialization_changes_.begin();
    while (pending != pending_initialization_changes_.end() &&
           (*pending).event_key != event_key) {
        ++pending;
    }
    if (pending != pending_initialization_changes_.end()) {
        (*pending).publication = std::move(publication);
        return;
    }
    pending_initialization_changes_.push_back(
        DeferredInitializationChange{event_key, std::move(publication)});
}

void Control::end_init() {
    require_mutable();
    if (initialization_depth_ == 0) {
        throw std::logic_error("GUI.Forms EndInit has no matching BeginInit");
    }
    --initialization_depth_;
    if (initialization_depth_ != 0) {
        return;
    }

    const Dirty pending = std::exchange(pending_initialization_dirty_, Dirty::none);
    const bool subtree = std::exchange(pending_initialization_subtree_, false);
    if (pending != Dirty::none) {
        if (subtree) {
            invalidate_subtree(pending);
        } else {
            invalidate(pending);
        }
    }
    // A description deferred while it was initializing is owed again.
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::end_initialization(*attached_root(), *this);
    }
    std::vector<gui_forms::Control::DeferredInitializationChange> changes = std::exchange(pending_initialization_changes_, {});
    for (std::size_t index = 0; index < changes.size(); ++index) {
        if (!is_alive()) {
            return;
        }
        if (!detail::call_out_relaying(detail::CallOutCaller::of(*this), "control.publish_change",
                                       changes[index].publication)) {
            return;
        }
        // A callback may deliberately begin a new initialization transaction.
        // Do not deliver the previous transaction's remaining observers into
        // that newly partial state; retain them in original order instead.
        if (initialization_depth_ != 0) {
            for (++index; index < changes.size(); ++index) {
                publish_change(changes[index].event_key,
                               std::move(changes[index].publication));
            }
            return;
        }
    }
    if (!is_alive()) {
        return;
    }
    gui_forms::detail::call_out_last(initialization_completed_, pending, subtree);
}

// recursion-bound: maximum_control_tree_depth; stack 256 bytes per level
Size Control::measure(Size available) {
    // A child's measure is application code that may drop the last
    // reference to this control (audit 2026-12-20 Q21-004).
    const detail::Survival<Control> self = detail::survival_of(*this);
    available = {std::max(0.0, available.width),
                 std::max(0.0, available.height)};
    Size desired{requested_bounds_.width, requested_bounds_.height};
    if (auto_size.read()) {
        double content_width = padding.read().left + padding.read().right;
        double content_height = padding.read().top + padding.read().bottom;
        const std::vector<Ptr> retained = snapshot_layout_children();
        for (const Ptr& child : retained) {
            if (!is_current_layout_child(child) || !(*child).visible.read()) {
                continue;
            }
            const Size child_desired = measure_child_cached(*child, unconstrained_if_zero(available));
            if (!self.survived() || !is_alive()) {
                return {};
            }
            if (!is_current_layout_child(child) || !(*child).visible.read()) {
                continue;
            }
            content_width = std::max(
                content_width,
                std::max(0.0, (*child).requested_bounds_.x) +
                    child_desired.width +
                    (*child).margin.read().right + padding.read().right);
            content_height = std::max(
                content_height,
                std::max(0.0, (*child).requested_bounds_.y) +
                    child_desired.height +
                    (*child).margin.read().bottom + padding.read().bottom);
        }
        if (auto_size_mode.read() == AutoSizeMode::grow_only) {
            content_width = std::max(content_width, requested_bounds_.width);
            content_height = std::max(content_height, requested_bounds_.height);
        }
        desired = {content_width, content_height};
    }
    Size result{std::min(desired.width, available.width),
                std::min(desired.height, available.height)};
    result.width = std::max(result.width, minimum_size.read().width);
    result.height = std::max(result.height, minimum_size.read().height);
    if (maximum_size.read().width > 0.0) {
        result.width = std::min(result.width, maximum_size.read().width);
    }
    if (maximum_size.read().height > 0.0) {
        result.height = std::min(result.height, maximum_size.read().height);
    }
    return result;
}

void Control::append_hit_areas(std::vector<HitArea>& areas) const { static_cast<void>(areas); }

// recursion-bound: maximum_control_tree_depth; stack 64 bytes per level
Size Control::measure_for_layout(const LayoutConstraint& constraint) {
    // The cache is UI-thread state, like the tree the answer reads.
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "layout measurement");
    }
    if (!valid_layout_constraint(constraint)) {
        throw std::invalid_argument(
            "GUI.Forms layout constraint extents must be finite and nonnegative");
    }
    // A descendant's pending touch advances this control's generation at
    // the settle (mark_layout_ancestors).
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::settle_for_read(*owning_root, detail::ReadSettle::marks);
    }
    const std::uint64_t generation = detail::tracker::layout_generations(*this).measure_generation;
    for (const MeasureCacheEntry& entry : measure_cache_) {
        if (entry.generation == generation && entry.constraint == constraint) {
            if (owning_root != nullptr) {
                (*owning_root).metrics().record_measure_cache_hit();
            }
            const Size cached = entry.result;
            return cached;
        }
    }
    if (owning_root != nullptr) {
        const std::uint64_t pass = (*owning_root).layout_pass_sequence();
        if (measure_pass_sequence_ != pass) {
            measure_pass_sequence_ = pass;
            measure_pass_callbacks_ = 0U;
        }
        ++measure_pass_callbacks_;
        (*owning_root).metrics().record_measure_cache_miss(measure_pass_callbacks_);
    }
    Size measured{};
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), measured, &Control::measure_intrinsic, *this, constraint)) {
        return measured;
    }
    bool clamped = false;
    if (!std::isfinite(measured.width) || measured.width < 0.0) {
        measured.width = 0.0;
        clamped = true;
    }
    if (!std::isfinite(measured.height) || measured.height < 0.0) {
        measured.height = 0.0;
        clamped = true;
    }
    // Read again: measure_intrinsic runs the control's own code.
    SurfaceRoot* const measured_root = attached_root();
    if (clamped && measured_root != nullptr) {
        (*measured_root).metrics().record_layout_measure_clamp();
    }
    // A callback that invalidated this control made its own answer stale.
    if (detail::tracker::layout_generations(*this).measure_generation != generation || !is_alive()) {
        return measured;
    }
    std::size_t slot = 0U;
    if (constraint.width.kind == AvailableExtentKind::min_content) {
        slot = 0U;
    } else if (constraint.width.kind == AvailableExtentKind::max_content) {
        slot = 1U;
    } else {
        slot = measure_cache_next_general_slot_;
        measure_cache_next_general_slot_ = slot == 2U ? 3U : 2U;
    }
    measure_cache_[slot] = MeasureCacheEntry{constraint, measured, generation};
    return measured;
}

stxlib::Optional<double> Control::first_baseline(double width) {
    static_cast<void>(width);
    return stxlib::Optional<double>::none();
}

stxlib::Optional<double> Control::last_baseline(double width) {
    static_cast<void>(width);
    return stxlib::Optional<double>::none();
}

DisplayKind Control::inline_display() const noexcept { return DisplayKind::inline_block; }

// recursion-bound: maximum_control_tree_depth; stack 32 bytes per level
stxlib::Optional<double> Control::inline_baseline(double width) {
    if (inline_display() == DisplayKind::inline_block) {
        const stxlib::Optional<double> last = last_baseline(width);
        return last;
    }
    const stxlib::Optional<double> first = first_baseline(width);
    return first;
}

bool Control::fills_layout_slot() const noexcept { return false; }

Insets Control::dock_insets() const noexcept { return Insets{}; }

// recursion-bound: maximum_control_tree_depth; stack 32 bytes per level
Size Control::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size available = measure_available_size(constraint);
    Size measured{};
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), measured, &Control::measure, *this, available)) {
        return measured;
    }
    if (constraint.width.kind == AvailableExtentKind::definite) {
        measured.width = constraint.width.extent.value();
    }
    if (constraint.height.kind == AvailableExtentKind::definite) {
        measured.height = constraint.height.extent.value();
    }
    return measured;
}

bool Control::size_depends_on_content() const noexcept { return true; }

bool Control::sizes_children_from_content() const noexcept { return true; }

bool Control::measures_children_in_arrange() const noexcept { return false; }

bool Control::sizes_unrequested_extents_from_content() const noexcept { return false; }

bool Control::content_scrolls() const noexcept { return false; }

bool Control::shows_media_content() const noexcept { return false; }

bool Control::scales_design_space() const noexcept { return false; }

stxlib::Optional<double> Control::applied_viewport_scale() const noexcept {
    return stxlib::Optional<double>::none();
}

Rect Control::content_layout_rectangle() const noexcept {
    const Rect viewport = child_viewport_rectangle();
    const Size design = design_size.read();
    const bool designed = design.width > 0.0 && design.height > 0.0;
    const OverflowAnswer answer = viewport_fit.read().answer;
    const bool scales = answer == OverflowAnswer::contain || answer == OverflowAnswer::cover;
    if (!designed || !scales || content_scrolls() || scales_design_space() || applied_viewport_scale().present()) {
        return viewport;
    }
    const Rect designed_viewport{viewport.x, viewport.y, design.width, design.height};
    return designed_viewport;
}

LayoutDirection Control::effective_layout_direction() const noexcept {
    return resolved_direction_;
}

void Control::arrange(Rect final_bounds) {
    // A child's measure is application code that may drop the last
    // reference to this control (audit 2026-12-20 Q21-004).
    const detail::Survival<Control> self = detail::survival_of(*this);
    // Refused, changing nothing, while the layout pass arranges another
    // control (SurfaceRoot::refuse_arrange_outside_slot).
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr && detail::SurfaceTreeAccess::refuse_arrange_outside_slot(*owning_root, *this)) {
        return;
    }
    detail::tracker::writable_own_facts(*this).dock_arrange_mark = detail::ControlTreeAccess::arrange_calls(*this);
    arrange_self(final_bounds);
    if (children_.empty()) {
        return;
    }

    const std::vector<Ptr> retained = snapshot_layout_children();

    // The children are laid out in the child viewport, or, while this
    // control contains or covers content of a design size, in that size at
    // the viewport's origin: the window's content frame scales it into the
    // viewport (stage VA).
    const Rect viewport = content_layout_rectangle();
    const Rect client{
        viewport.x + padding.read().left,
        viewport.y + padding.read().top,
        std::max(0.0, viewport.width - padding.read().left - padding.read().right),
        std::max(0.0, viewport.height - padding.read().top - padding.read().bottom)};
    const Insets reserved = dock_insets();
    Rect remaining{client.x + reserved.left, client.y + reserved.top,
                   std::max(0.0, client.width - reserved.left - reserved.right),
                   std::max(0.0, client.height - reserved.top - reserved.bottom)};
    // In a right-to-left parent the dock and anchor layout is computed left
    // to right and mirrored about the viewport, padding included: dock
    // left docks right, anchor left anchors right, and a requested x is
    // measured from the right edge (Windows Forms' RightToLeftLayout).
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    // The retained vector is painter order: backmost first, topmost last.
    // Dock consumes that reverse public z-order (backmost to topmost), matching
    // Forms semantics while leaving index zero consistently topmost for public
    // child indexing, hit testing, BringToFront, and SendToBack.
    for (const Ptr& child : retained) {
        if (!is_current_layout_child(child) || !(*child).visible.read() ||
            (*child).dock.read() == DockStyle::none) {
            continue;
        }
        // An auto-sized top or bottom child will be given the remaining
        // width. A fit-content width here could make a wrapping child
        // reserve two rows while the arranged strip needs only one.
        const DockStyle edge = (*child).dock.read();
        const bool spans_width = (*child).auto_size.read() && (edge == DockStyle::top || edge == DockStyle::bottom);
        const Size desired = measure_child_cached(*child, {remaining.width, remaining.height}, spans_width);
        if (!self.survived() || !is_alive()) {
            return;
        }
        if (!is_current_layout_child(child) || !(*child).visible.read() ||
            (*child).dock.read() == DockStyle::none) {
            continue;
        }
        const double width = (*child).auto_size.read()
            ? ((*child).auto_size_mode.read() == AutoSizeMode::grow_only
                   ? std::max((*child).requested_bounds_.width, desired.width)
                   : desired.width)
            : ((*child).requested_bounds_.width > 0.0
                   ? (*child).requested_bounds_.width : desired.width);
        const double height = (*child).auto_size.read()
            ? ((*child).auto_size_mode.read() == AutoSizeMode::grow_only
                   ? std::max((*child).requested_bounds_.height, desired.height)
                   : desired.height)
            : ((*child).requested_bounds_.height > 0.0
                   ? (*child).requested_bounds_.height : desired.height);
        const Rect slot = take_dock_slot((*child).dock.read(), width, height, remaining);
        (*child).anchor_reference_.reset();
        set_child_layout(child, mirrored ? mirror_horizontally(slot, viewport) : slot);
    }

    for (const Ptr& child : retained) {
        if (!is_current_layout_child(child) || (*child).dock.read() != DockStyle::none) {
            continue;
        }
        if (!(*child).visible.read()) {
            // A hidden child keeps the distances its bounds were written
            // with, as in Windows Forms: its reference is taken at the
            // parent's first sized layout, not when the child is first
            // shown. Taken then, against a client the window had since
            // shrunk, a child anchored to both edges kept the shortfall as
            // overhang beyond its parent (a Gallery page first shown in a
            // short window could not scroll its last controls into view).
            // A degenerate client, before the parent has a size, gives no
            // reference; an automatically sized child takes its reference
            // from its preferred size when shown.
            const bool sized_client = client.width > 0.0 && client.height > 0.0;
            if (sized_client && !(*child).auto_size.read() && (*child).anchor_reference_.absent()) {
                (*child).anchor_reference_.set(AnchorReference{(*child).requested_bounds_, client});
            }
            continue;
        }
        Rect authored = (*child).requested_bounds_;
        if ((*child).auto_size.read()) {
            const Size preferred = measure_child_cached(*child, unconstrained_if_zero({client.width, client.height}));
            if (!self.survived() || !is_alive()) {
                return;
            }
            if (!is_current_layout_child(child) || !(*child).visible.read() ||
                (*child).dock.read() != DockStyle::none) {
                continue;
            }
            if ((*child).auto_size_mode.read() == AutoSizeMode::grow_only) {
                authored.width = std::max(authored.width, preferred.width);
                authored.height = std::max(authored.height, preferred.height);
            } else {
                authored.width = preferred.width;
                authored.height = preferred.height;
            }
        }
        // A zero requested extent that the child takes from its content
        // (sizes_unrequested_extents_from_content): one measure at the
        // requested width, else the client's, gives the width and then
        // the height at that width.
        const bool unrequested_extent = !(*child).auto_size.read() &&
                                        (*child).sizes_unrequested_extents_from_content() &&
                                        (authored.width <= 0.0 || authored.height <= 0.0);
        if (unrequested_extent) {
            const double width_limit = authored.width > 0.0 ? authored.width : client.width;
            const Size preferred = measure_child_cached(*child, unconstrained_if_zero({width_limit, client.height}));
            if (!self.survived() || !is_alive()) {
                return;
            }
            if (!is_current_layout_child(child) || !(*child).visible.read() ||
                (*child).dock.read() != DockStyle::none) {
                continue;
            }
            if (authored.width <= 0.0) {
                authored.width = preferred.width;
            }
            if (authored.height <= 0.0) {
                authored.height = preferred.height;
            }
        }
        if ((*child).auto_size.read() || unrequested_extent) {
            // The preferred size follows the content, so the reference is
            // taken again each layout.
            (*child).anchor_reference_.set(AnchorReference{authored, client});
        } else if ((*child).anchor_reference_.absent()) {
            (*child).anchor_reference_.set(AnchorReference{
                authored, client});
        }
        const Rect anchored = anchored_bounds((*(*child).anchor_reference_.value()).bounds,
                                              (*(*child).anchor_reference_.value()).client, client,
                                              (*child).anchor.read());
        set_child_layout(child, mirrored ? mirror_horizontally(anchored, viewport) : anchored);
    }
}

Rect Control::anchored_child_bounds(const Control& child, Rect client) const noexcept {
    if (child.anchor_reference_.absent()) {
        return child.requested_bounds_;
    }
    const AnchorReference& reference = *child.anchor_reference_.value();
    const Rect anchored = anchored_bounds(reference.bounds, reference.client, client, child.anchor.read());
    return anchored;
}

Size Control::anchored_child_reach(const Control& child, Rect client) const noexcept {
    const Rect anchored = anchored_child_bounds(child, client);
    Size reach{std::max(0.0, anchored.x) + anchored.width, std::max(0.0, anchored.y) + anchored.height};
    if (child.anchor_reference_.absent()) {
        return reach;
    }
    const AnchorReference& reference = *child.anchor_reference_.value();
    const Rect written = reference.bounds;
    const Rect taken = reference.client;
    const AnchorStyles anchor = child.anchor.read();
    const double left = written.x - taken.x;
    const double right = taken.x + taken.width - (written.x + written.width);
    const double top = written.y - taken.y;
    const double bottom = taken.y + taken.height - (written.y + written.height);
    // Distances below zero (a child overhanging its client) keep where it
    // lies: such a child overflows whatever the viewport.
    if (has_anchor(anchor, AnchorStyles::right) && right >= 0.0) {
        const bool stretched = has_anchor(anchor, AnchorStyles::left);
        const double near = stretched ? left : written.width;
        if (near >= 0.0) {
            reach.width = client.x + near + right;
        }
    }
    if (has_anchor(anchor, AnchorStyles::bottom) && bottom >= 0.0) {
        const bool stretched = has_anchor(anchor, AnchorStyles::top);
        const double near = stretched ? top : written.height;
        if (near >= 0.0) {
            reach.height = client.y + near + bottom;
        }
    }
    return reach;
}

std::vector<Control::Ptr> Control::snapshot_layout_children() const {
    return children_;
}

bool Control::is_current_layout_child(const Ptr& child) const noexcept {
    return child && (*child).is_alive() && (*child).parent_.lock().get() == this &&
           (*child).attached_root() == attached_root();
}

void Control::set_child_layout_collapsed(const Ptr& child, bool collapsed) {
    if (!is_current_layout_child(child)) {
        throw std::invalid_argument(
            "layout collapse requires a live direct child");
    }
    if (detail::tracker::granted_by_tree(*child).layout_collapsed == collapsed) {
        return;
    }
    detail::tracker::granted_by_tree(*child).layout_collapsed = collapsed;
    advance_inherited_generation();
    if (collapsed && (*child).attached_root() != nullptr) {
        detail::SurfaceTreeAccess::on_eligibility_changed(*(*child).attached_root(), child);
    }
    (*child).invalidate_subtree(shown_change);
    if ((*child).attached_root() != nullptr && (*child).is_alive()) {
        detail::SurfaceTreeAccess::publish_control_availability(*(*child).attached_root(), *child);
    }
}

void Control::on_paint(Painter&, Rect) {}
void Control::on_paint_overlay(Painter&, Rect) {}
bool Control::paints_overlay() const noexcept { return false; }
std::size_t Control::overlay_hit_rectangles(std::span<Rect, maximum_overlay_hit_rectangles>) const noexcept {
    return 0U;
}

void Control::report_opaque_cover(const Painter& painter, const Rect local) const noexcept {
    // Through the presenting services of the root that indexes the control
    // (stage C, 2.7), which part painting reaches the same way.
    detail::RecordingServices* const services = detail::recording_services_of(*this);
    if (services == nullptr) {
        return;
    }
    (*services).recording_report_cover(*this, painter, local);
}

detail::RecordingServices* detail::recording_services_of(const Control& control) noexcept {
    const detail::tracker::Segment* const segment =
        detail::tracker::link_of(detail::ControlTreeAccess::record(control)).segment;
    if (segment == nullptr) {
        return nullptr;
    }
    detail::RecordingServices* const services = (*segment).recording_services();
    return services;
}

void Control::write_clear_face_warning() const noexcept {
    // The warning is advice: one that cannot be built (no memory, or a text
    // past std::string's limits) is not written, and painting goes on.
    try {
        theme_language::ThemeDiagnostic warning{};
        warning.code = theme_language::DiagnosticCode::clear_control_paints_face;
        warning.file = "inline:" + std::string(stable_id().value());
        warning.property = "background";
        warning.detail = "the theme declares the control clear, but it paints a full-face fill of its own";
        theme_language::ThemeDiagnosticList list{};
        list.add(std::move(warning));
        theme_language::write_theme_diagnostics(list, stderr);
    } catch (const std::exception&) {
        return;
    }
}

void Control::paint_back_color(Painter& painter, Rect bounds) const {
    const Color* own = back_color.read().value();
    if (own == nullptr) {
        return;
    }
    const detail::tracker::SurfaceFacts* const facts = surface_facts();
    const bool high_contrast = facts != nullptr && (*facts).presentation.high_contrast;
    if (high_contrast || application_colours_suspended()) {
        return;
    }
    painter.fill_rect(bounds, *own);
}

void Control::paint_authored_surface(Painter& painter, Rect bounds) const {
    if (authored_surface_material_ && !application_colours_suspended()) {
        paint_surface_material(painter, bounds, *authored_surface_material_);
    }
}

void Control::paint_owned_decorations(
    Painter& painter, Rect bounds, OwnerDecorationLayer layer) const {
    for (const OwnerDecorationRecipe& decoration : owned_decorations_) {
        if (decoration.layer != layer) {
            continue;
        }
        const Rect box = owner_decoration_box(decoration, bounds);
        const MaterialBorderEdges& edges = decoration.border_edges;
        if (edges.top.present()) {
            const double y = box.y + (*edges.top.value()).width * 0.5;
            draw_owner_decoration_edge(
                painter, {box.x, y}, {box.x + box.width, y}, (*edges.top.value()),
                box, decoration.rotation_degrees);
        }
        if (edges.right.present()) {
            const double x = box.x + box.width - (*edges.right.value()).width * 0.5;
            draw_owner_decoration_edge(
                painter, {x, box.y}, {x, box.y + box.height}, (*edges.right.value()),
                box, decoration.rotation_degrees);
        }
        if (edges.bottom.present()) {
            const double y = box.y + box.height - (*edges.bottom.value()).width * 0.5;
            draw_owner_decoration_edge(
                painter, {box.x, y}, {box.x + box.width, y}, (*edges.bottom.value()),
                box, decoration.rotation_degrees);
        }
        if (edges.left.present()) {
            const double x = box.x + (*edges.left.value()).width * 0.5;
            draw_owner_decoration_edge(
                painter, {x, box.y}, {x, box.y + box.height}, (*edges.left.value()),
                box, decoration.rotation_degrees);
        }
    }
}

Insets Control::effective_visual_outsets() const noexcept {
    Insets result = visual_outsets();
    if (authored_surface_material_) {
        const Rect arranged = committed_arranged_bounds();
        const Insets surface = surface_material_visual_outsets(*authored_surface_material_,
                                                               Size{arranged.width, arranged.height});
        result.left = std::max(result.left, surface.left);
        result.top = std::max(result.top, surface.top);
        result.right = std::max(result.right, surface.right);
        result.bottom = std::max(result.bottom, surface.bottom);
    }
    if (active_border_) {
        // The border's reach, at the width high contrast may widen it to.
        ActiveBorder widest = (*active_border_).border;
        widest.width = std::max(widest.width, minimum_high_contrast_active_border_width);
        const double reach = active_border_reach(widest);
        result.left = std::max(result.left, reach);
        result.top = std::max(result.top, reach);
        result.right = std::max(result.right, reach);
        result.bottom = std::max(result.bottom, reach);
    }
    const Rect owner{0.0, 0.0, arranged_bounds_.width, arranged_bounds_.height};
    for (const OwnerDecorationRecipe& decoration : owned_decorations_) {
        const Rect visual = owner_decoration_visual_bounds(decoration, owner);
        result.left = std::max(result.left, std::max(0.0, -visual.x));
        result.top = std::max(result.top, std::max(0.0, -visual.y));
        result.right = std::max(
            result.right, std::max(0.0, visual.x + visual.width - owner.width));
        result.bottom = std::max(
            result.bottom, std::max(0.0, visual.y + visual.height - owner.height));
    }
    return result;
}

Insets Control::visual_outsets() const noexcept {
    return {};
}

bool Control::on_ambient_frame(FrameTime) {
    return false;
}

void Control::on_scale_settled(double) {}

bool Control::paint_depends_on_size() const noexcept {
    const bool depends = has_style(ControlStyles::resize_redraw);
    return depends;
}

bool Control::claims_boundary_line(BoundarySide) const noexcept {
    return false;
}

bool Control::draws_boundary_line(BoundarySide) const noexcept {
    return false;
}

namespace {

// What one child's dock and anchor layout asks of its parent's extent
// (Control::layout_resize_response). `mirrored`: the parent lays out right to
// left, which exchanges the left and right anchors.
ResizeAxes child_resize_demand(DockStyle dock, AnchorStyles anchor, bool mirrored) noexcept {
    switch (dock) {
    case DockStyle::fill:
        return ResizeAxes::both;
    case DockStyle::top:
    case DockStyle::bottom:
        return ResizeAxes::horizontal;
    case DockStyle::left:
    case DockStyle::right:
        return ResizeAxes::vertical;
    case DockStyle::none: {
        const bool held_left = has_anchor(anchor, mirrored ? AnchorStyles::right : AnchorStyles::left);
        const bool held_right = has_anchor(anchor, mirrored ? AnchorStyles::left : AnchorStyles::right);
        const bool held_top = has_anchor(anchor, AnchorStyles::top);
        const bool held_bottom = has_anchor(anchor, AnchorStyles::bottom);
        ResizeAxes demand = ResizeAxes::none;
        if (held_right || !held_left) {
            demand |= ResizeAxes::horizontal;
        }
        if (held_bottom || !held_top) {
            demand |= ResizeAxes::vertical;
        }
        return demand;
    }
    }
    // An unknown dock value (set_dock rejects one): every axis, the safe answer.
    return ResizeAxes::both;
}

} // namespace

ResizeAxes Control::layout_resize_response() const noexcept {
    if (children_.empty()) {
        return ResizeAxes::none;
    }
    if (!detail::ControlTreeAccess::arranged_by_dock_layout(*this)) {
        return ResizeAxes::both;
    }
    // Mirrors Control::arrange's dock and anchor layout.
    const bool mirrored = effective_layout_direction() == LayoutDirection::right_to_left;
    ResizeAxes response = ResizeAxes::none;
    for (const Ptr& child : children_) {
        if (!child || !(*child).visible.read()) {
            continue;
        }
        response |= child_resize_demand((*child).dock.read(), (*child).anchor.read(), mirrored);
        if (response == ResizeAxes::both) {
            break;
        }
    }
    return response;
}

bool Control::hit_test_local(Point local_point) const {
    // A control laid out as contents has no box to hit; its children are
    // tested on their own.
    if (laid_out_as_contents_) {
        return false;
    }
    return Rect{0.0, 0.0, arranged_bounds_.width, arranged_bounds_.height}.contains(local_point);
}

void Control::on_pointer_preview(PointerEvent&) {}
void Control::on_pointer_bubble(PointerEvent&) {}
void Control::on_key_preview(KeyEvent&) {}
void Control::on_key_bubble(KeyEvent&) {}
void Control::on_text_input(TextInputEvent&) {}
bool Control::process_mnemonic(char32_t character) {
    if (!is_alive() || initialization_blocked() || !effectively_visible() ||
        !effectively_enabled()) {
        return false;
    }

    // Materialize the arbitration set before invoking application code. A
    // mnemonic may dispose/reparent controls, so recursive callback traversal
    // would otherwise make the winner depend on mutation during dispatch.
    std::vector<Ptr> candidates;
    collect_mnemonic_candidates(shared_from_this(), character, candidates);
    for (const Ptr& candidate : candidates) {
        if (candidate && (*candidate).is_alive() &&
            (*candidate).process_mnemonic_self(character)) {
            return true;
        }
    }
    return false;
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void Control::collect_mnemonic_candidates(const Ptr& control,
                                          char32_t character,
                                          std::vector<Ptr>& candidates) {
    if (!control || !(*control).is_alive() ||
        !(*control).effectively_visible() ||
        !(*control).effectively_enabled()) {
        return;
    }
    if ((*control).mnemonic_matches(character)) {
        candidates.push_back(control);
    }
    stx::Vector<Ptr> retained = stx::Vector<Ptr>::snapshot((*control).children());
    {
        const stx::Vector<Ptr>::Write order = retained.mutable_view();
        std::stable_sort(order.begin(), order.end(), &Control::tab_order_less);
    }
    for (const Ptr& child : retained.view()) {
        if (!child || (*child).parent().get() != control.get() ||
            (*child).attached_root() != (*control).attached_root()) {
            continue;
        }
        collect_mnemonic_candidates(child, character, candidates);
    }
}

bool Control::prepare_command_activation() {
    if (!is_alive() || initialization_blocked() || !effectively_visible() ||
        !effectively_enabled()) {
        return false;
    }
    SurfaceRoot* const owning_root = attached_root();
    return owning_root == nullptr ||
           detail::SurfaceTreeAccess::validate_command_activation(*owning_root, shared_from_this());
}

bool Control::focus_next_after_self() {
    SurfaceRoot* const owning_root = attached_root();
    return owning_root != nullptr &&
           detail::SurfaceTreeAccess::move_focus_after(*owning_root, shared_from_this());
}

Control::Ptr Control::focus_target_after_self() const {
    const SurfaceRoot* const owning_root = attached_root();
    if (owning_root == nullptr) {
        return Ptr{};
    }
    Ptr target = detail::SurfaceTreeAccess::focus_target_after(*owning_root, *this);
    return target;
}

bool Control::perform_dialog_command() { return false; }
bool Control::supports_dialog_command() const noexcept { return false; }
DialogResult Control::command_dialog_result() const noexcept {
    return DialogResult::none;
}
void Control::assign_cancel_dialog_result() {}
bool Control::mnemonic_matches(char32_t) const noexcept { return false; }
bool Control::process_mnemonic_self(char32_t) { return false; }
void Control::notify_default(bool) {}

SemanticDescriptor Control::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    return descriptor;
}

namespace {

// Appends each identity of `added` that `ids` does not hold yet.
void append_identities(std::vector<std::string>& ids, const std::vector<std::string>& added) {
    for (const std::string& id : added) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
            ids.push_back(id);
        }
    }
}

// Adds a control's set facts to its descriptor; a field the descriptor
// already sets wins (Control::set_semantic_language and the rest).
void add_semantic_facts(const detail::ControlSemanticFacts& facts, SemanticDescriptor& descriptor) {
    if (descriptor.language.empty()) {
        descriptor.language = facts.language;
    }
    if (facts.required) {
        descriptor.states |= SemanticState::required;
    }
    if (descriptor.labelled_by.empty()) {
        descriptor.labelled_by = facts.labelled_by;
    }
    append_identities(descriptor.described_by, facts.described_by);
    append_identities(descriptor.controlled_nodes, facts.controlled_nodes);
    if (descriptor.item_status.empty()) {
        descriptor.item_status = facts.item_status;
    }
    if (descriptor.item_type.empty()) {
        descriptor.item_type = facts.item_type;
    }
    if (descriptor.landmark == SemanticLandmark::none) {
        descriptor.landmark = facts.landmark;
    }
    // A landmark is a node a reader jumps to: a control that publishes no
    // node of its own (a plain panel) becomes a group over its children.
    if (facts.landmark != SemanticLandmark::none && !descriptor.exposed) {
        descriptor.exposed = true;
        descriptor.include_descendants = true;
        if (descriptor.role == SemanticRole::generic) {
            descriptor.role = SemanticRole::group;
        }
    }
    if (facts.peripheral) {
        descriptor.peripheral = true;
    }
    for (const SemanticCustomActionBinding& binding : facts.custom_actions) {
        const bool listed = std::find(descriptor.custom_actions.begin(), descriptor.custom_actions.end(),
                                      binding.action) != descriptor.custom_actions.end();
        if (!listed) {
            descriptor.custom_actions.push_back(binding.action);
        }
    }
    if (descriptor.shortcuts.empty() && !facts.command_shortcut.empty()) {
        descriptor.shortcuts.push_back(facts.command_shortcut);
    }
}

// Whether `text` is a language tag a control may set: letters, digits and
// '-', not starting or ending with '-', at most maximum_language_tag_bytes.
// Empty (inherit) passes.
bool valid_semantic_language(std::string_view text) noexcept {
    if (text.empty()) {
        return true;
    }
    if (text.size() > maximum_language_tag_bytes || text.front() == '-' || text.back() == '-') {
        return false;
    }
    for (const char character : text) {
        const bool letter = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        if (!letter && !digit && character != '-') {
            return false;
        }
    }
    return true;
}

void require_semantic_identity(std::string_view id, const char* what) {
    if (!id.empty() && !valid_stable_id(id)) {
        throw std::invalid_argument(std::string("GUI.Forms ") + what +
                                    " names a node by an identity that breaks the stable ID segment rule");
    }
}

void require_semantic_identities(const std::vector<std::string>& ids, const char* what) {
    for (const std::string& id : ids) {
        if (id.empty()) {
            throw std::invalid_argument(std::string("GUI.Forms ") + what + " holds an empty identity");
        }
        require_semantic_identity(id, what);
    }
}

void require_semantic_text(std::string_view text, const char* what) {
    if (!validate_utf8(text).valid()) {
        throw std::invalid_argument(std::string("GUI.Forms ") + what + " must be valid UTF-8");
    }
}

// Every action has an ID by the segment rule, given once, and a UTF-8 label.
void require_custom_actions(const std::vector<SemanticCustomActionBinding>& actions) {
    for (std::size_t index = 0U; index < actions.size(); ++index) {
        const SemanticCustomAction& action = actions[index].action;
        if (!valid_stable_id(action.id)) {
            throw std::invalid_argument("GUI.Forms custom semantic action IDs follow the stable ID segment rule");
        }
        require_semantic_text(action.label, "a custom semantic action's label");
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (actions[earlier].action.id == action.id) {
                throw std::invalid_argument("GUI.Forms custom semantic action IDs are unique within one node");
            }
        }
    }
}

// Whether `nodes` or a node below them has stable identity `id`.
// recursion-bound: maximum_virtual_semantic_depth; stack 64 bytes per level
bool publishes_child(const std::vector<SemanticNode>& nodes, std::string_view id) noexcept {
    for (const SemanticNode& node : nodes) {
        if (node.stable_id == id || publishes_child(node.children, id)) {
            return true;
        }
    }
    return false;
}

// The binding of action `id` among `actions`, or null.
const SemanticCustomActionBinding* find_custom_binding(const std::vector<SemanticCustomActionBinding>& actions,
                                                       std::string_view id) noexcept {
    for (const SemanticCustomActionBinding& binding : actions) {
        if (binding.action.id == id) {
            return &binding;
        }
    }
    return nullptr;
}
// A temporary list's binding would outlive the list.
const SemanticCustomActionBinding* find_custom_binding(std::vector<SemanticCustomActionBinding>&& actions,
                                                       std::string_view id) noexcept = delete;

// Gives each node of `nodes` and below the custom actions `facts` holds for
// its identity, and the custom action itself.
// recursion-bound: maximum_virtual_semantic_depth; stack 96 bytes per level
void add_child_custom_actions(const detail::ControlSemanticFacts& facts, std::vector<SemanticNode>& nodes) {
    for (SemanticNode& node : nodes) {
        const std::map<std::string, std::vector<SemanticCustomActionBinding>>::const_iterator found =
            facts.child_custom_actions.find(node.stable_id);
        if (found != facts.child_custom_actions.end()) {
            for (const SemanticCustomActionBinding& binding : (*found).second) {
                if (find_semantic_custom_action(node, binding.action.id) == nullptr) {
                    node.custom_actions.push_back(binding.action);
                }
            }
        }
        add_child_custom_actions(facts, node.children);
    }
}

} // namespace

void Control::apply_provider_semantics(SemanticDescriptor& descriptor) const {
    if (semantic_facts_ != nullptr) {
        add_semantic_facts(*semantic_facts_, descriptor);
        // The command's reason is spoken while the command disables the
        // control (item 10), and removed when it is enabled again.
        const detail::ControlSemanticFacts& facts = *semantic_facts_;
        if (!facts.command_enabled && !effectively_enabled() && !facts.availability_reason.empty()) {
            append_semantic_description(descriptor, {}, facts.availability_reason);
        }
    }
    if (descriptor.scroll.absent()) {
        descriptor.scroll = semantic_scroll();
    }
    // A named control that scrolls is a pane assistive technology can
    // scroll (gui-study item 13): it publishes its node, which takes the
    // scroll action. An unnamed one stays structure, as it was.
    if (!descriptor.exposed && descriptor.scroll.present() && !descriptor.name.empty()) {
        descriptor.exposed = true;
        if (descriptor.role == SemanticRole::generic) {
            descriptor.role = SemanticRole::pane;
        }
    }
    if ((!provider_errors_.empty() || !provider_help_.empty()) &&
        !descriptor.exposed) {
        descriptor.exposed = true;
        if (descriptor.role == SemanticRole::generic) {
            descriptor.role = SemanticRole::group;
        }
    }
    for (const std::pair<const std::uint64_t, std::string>& provider_error :
         provider_errors_) {
        const std::string& error = provider_error.second;
        append_semantic_description(descriptor, "Error: ", error);
        descriptor.states |= SemanticState::invalid;
        // The first error is why it is invalid (M9: one source for screen
        // readers and models).
        if (descriptor.validation_message.empty()) {
            descriptor.validation_message = error;
        }
        // The node showing the message describes the field and says why it
        // is invalid (item 5); the link goes with the error.
        if (semantic_facts_ != nullptr) {
            const std::map<std::uint64_t, std::string>& nodes = (*semantic_facts_).provider_error_nodes;
            const std::map<std::uint64_t, std::string>::const_iterator shown = nodes.find(provider_error.first);
            if (shown != nodes.end()) {
                if (descriptor.error_by.empty()) {
                    descriptor.error_by = (*shown).second;
                }
                append_identities(descriptor.described_by, std::vector<std::string>{(*shown).second});
            }
        }
    }
    if (semantic_dialog_button_ != SemanticDialogButton::none) {
        descriptor.dialog_button = semantic_dialog_button_;
    }
    for (const std::pair<const std::uint64_t, std::string>& provider_help :
         provider_help_) {
        const std::string& description = provider_help.second;
        append_semantic_description(descriptor, {}, description);
    }
}

void Control::set_semantic_dialog_button(SemanticDialogButton button) noexcept {
    if (semantic_dialog_button_ == button) {
        return;
    }
    semantic_dialog_button_ = button;
    invalidate_if_alive(Dirty::semantics);
}

detail::ControlSemanticFacts& Control::writable_semantic_facts() {
    if (semantic_facts_ == nullptr) {
        semantic_facts_ = std::make_unique<detail::ControlSemanticFacts>();
    }
    return *semantic_facts_;
}

void Control::set_semantic_language(std::string language_tag) {
    if (!valid_semantic_language(language_tag)) {
        throw std::invalid_argument("GUI.Forms semantic language must be a BCP 47 tag: letters, digits and '-'");
    }
    if (semantic_facts_ == nullptr && language_tag.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.language == language_tag) {
        return;
    }
    facts.language = std::move(language_tag);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_required(bool is_required) {
    if (semantic_facts_ == nullptr && !is_required) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.required == is_required) {
        return;
    }
    facts.required = is_required;
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_labelled_by(std::string stable_id) {
    require_semantic_identity(stable_id, "labelled-by");
    if (semantic_facts_ == nullptr && stable_id.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.labelled_by == stable_id) {
        return;
    }
    facts.labelled_by = std::move(stable_id);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_described_by(std::vector<std::string> stable_ids) {
    require_semantic_identities(stable_ids, "described-by");
    if (semantic_facts_ == nullptr && stable_ids.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.described_by == stable_ids) {
        return;
    }
    facts.described_by = std::move(stable_ids);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_controlled_nodes(std::vector<std::string> stable_ids) {
    require_semantic_identities(stable_ids, "controlled nodes");
    if (semantic_facts_ == nullptr && stable_ids.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.controlled_nodes == stable_ids) {
        return;
    }
    facts.controlled_nodes = std::move(stable_ids);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_item_status(std::string status) {
    require_semantic_text(status, "item status");
    if (semantic_facts_ == nullptr && status.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.item_status == status) {
        return;
    }
    facts.item_status = std::move(status);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_item_type(std::string type) {
    require_semantic_text(type, "item type");
    if (semantic_facts_ == nullptr && type.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.item_type == type) {
        return;
    }
    facts.item_type = std::move(type);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_landmark(SemanticLandmark semantic_landmark) {
    if (semantic_facts_ == nullptr && semantic_landmark == SemanticLandmark::none) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.landmark == semantic_landmark) {
        return;
    }
    facts.landmark = semantic_landmark;
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_peripheral(bool peripheral) {
    if (semantic_facts_ == nullptr && !peripheral) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (facts.peripheral == peripheral) {
        return;
    }
    facts.peripheral = peripheral;
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_custom_actions(std::vector<SemanticCustomActionBinding> actions) {
    require_custom_actions(actions);
    if (semantic_facts_ == nullptr && actions.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    facts.custom_actions = std::move(actions);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_child_custom_actions(std::string child_stable_id,
                                                std::vector<SemanticCustomActionBinding> actions) {
    if (!valid_stable_id(child_stable_id)) {
        throw std::invalid_argument("GUI.Forms custom semantic actions name their child by a valid stable ID");
    }
    require_custom_actions(actions);
    if (semantic_facts_ == nullptr && actions.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    if (actions.empty()) {
        if (facts.child_custom_actions.erase(child_stable_id) != 0U) {
            invalidate_if_alive(Dirty::semantics);
        }
        return;
    }
    facts.child_custom_actions[std::move(child_stable_id)] = std::move(actions);
    invalidate_if_alive(Dirty::semantics);
}

void Control::set_semantic_command(const std::shared_ptr<Component>& command, const CommandState& state) {
    if (semantic_facts_ == nullptr && !command) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    const std::shared_ptr<Component> held = facts.command.lock();
    const bool same = held == command && facts.command_shortcut == state.shortcut &&
                      facts.availability_reason == state.availability_reason &&
                      facts.command_enabled == state.enabled;
    if (same) {
        return;
    }
    if (command) {
        facts.command = command;
        facts.command_shortcut = state.shortcut;
        facts.availability_reason = state.availability_reason;
        facts.command_enabled = state.enabled;
    } else {
        facts.command.reset();
        facts.command_shortcut.clear();
        facts.availability_reason.clear();
        facts.command_enabled = true;
    }
    invalidate_if_alive(Dirty::semantics);
}

const char* Control::creation_file() const noexcept {
    if (semantic_facts_ == nullptr) {
        return nullptr;
    }
    return (*semantic_facts_).creation_file;
}

std::uint32_t Control::creation_line() const noexcept {
    if (semantic_facts_ == nullptr) {
        return 0U;
    }
    return (*semantic_facts_).creation_line;
}

void Control::note_creation_site(const std::source_location& site) {
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    facts.creation_file = site.file_name();
    facts.creation_line = static_cast<std::uint32_t>(site.line());
}

stxlib::Optional<SemanticScroll> Control::semantic_scroll() const {
    return stxlib::Optional<SemanticScroll>::none();
}

bool Control::on_semantic_scroll(const SemanticScrollRequest&) { return false; }

bool Control::perform_semantic_custom_action(SurfaceRoot& window, std::string_view id) {
    if (semantic_facts_ == nullptr) {
        return false;
    }
    const SemanticCustomActionBinding* const binding = find_custom_binding((*semantic_facts_).custom_actions, id);
    if (binding == nullptr || !(*binding).perform) {
        return false;
    }
    // A copy: the action may change this control's actions.
    std::function<bool(SurfaceRoot&)> perform = (*binding).perform;
    return detail::call_out_last_gated("control.semantic_custom_action", perform, window);
}

bool Control::perform_semantic_child_custom_action(SurfaceRoot& window, std::string_view child_stable_id,
                                                   std::string_view id) {
    if (semantic_facts_ == nullptr) {
        return false;
    }
    const std::map<std::string, std::vector<SemanticCustomActionBinding>>& children =
        (*semantic_facts_).child_custom_actions;
    const std::map<std::string, std::vector<SemanticCustomActionBinding>>::const_iterator found =
        children.find(std::string(child_stable_id));
    if (found == children.end()) {
        return false;
    }
    const SemanticCustomActionBinding* const binding = find_custom_binding((*found).second, id);
    if (binding == nullptr || !(*binding).perform) {
        return false;
    }
    // Refused once stale: the child must still be published.
    std::function<bool(SurfaceRoot&)> perform = (*binding).perform;
    const std::vector<SemanticNode> published = semantic_virtual_children();
    if (!publishes_child(published, child_stable_id)) {
        return false;
    }
    return detail::call_out_last_gated("control.semantic_child_custom_action", perform, window);
}

void Control::apply_provider_child_semantics(std::vector<SemanticNode>& children) const {
    if (semantic_facts_ == nullptr || (*semantic_facts_).child_custom_actions.empty()) {
        return;
    }
    add_child_custom_actions(*semantic_facts_, children);
}

std::vector<SemanticNode> Control::tool_tip_items() const {
    return semantic_virtual_children();
}

bool Control::begin_keyboard_drag() { return false; }

std::vector<SemanticNode> Control::semantic_virtual_children() const {
    return {};
}

std::string Control::semantic_virtual_parent_of(const Control&) const {
    return {};
}

KeyboardNavigation Control::keyboard_navigation() const noexcept {
    return KeyboardNavigation{};
}

bool Control::on_semantic_action(SemanticAction action, std::string_view) {
    if (action == SemanticAction::focus && attached_root() != nullptr && focusable.read()) {
        return (*attached_root()).request_focus(shared_from_this());
    }
    return false;
}
bool Control::on_semantic_child_action(std::string_view, SemanticAction,
                                       std::string_view) {
    return false;
}
SemanticTextResult Control::on_semantic_text_layout(SemanticTextLayout&) {
    return SemanticTextResult::no_text;
}
SemanticTextResult Control::on_set_semantic_text_selection(SemanticTextSelection) {
    return SemanticTextResult::no_text;
}
void Control::on_drag_preview(DragEvent&) {}
void Control::on_drag(DragEvent&) {}
void Control::on_drag_bubble(DragEvent&) {}
void Control::on_focus_changed(bool) {}
bool Control::reveal_focused_descendant(const Control&) { return false; }
Control::Ptr Control::focus_target() const { return nullptr; }
stxlib::Optional<Rect> Control::text_input_caret() const { return stxlib::Optional<Rect>::none(); }
void Control::on_focus_cue_changed(bool) {}
void Control::on_activate() {}

void Control::on_context_menu_requested(ContextMenuRequest& request) {
    static_cast<void>(request);
}

// The interaction raisers' bases: each raises its event, where the event
// has subscribers (the mouse and key records exist only once something
// subscribed). tools/abi_class_tables.py reads the emitted event from these
// bodies, so each stays one statement without braces.
// MouseDown and MouseUp reach the window's rules before the subscribers;
// a consuming rule keeps them from the subscribers only.
void Control::on_mouse_down(MouseEventArgs& arguments) {
    SurfaceRoot* const owning_root = attached_root();
    const bool consumed = owning_root != nullptr &&
        detail::SurfaceMouseRuleAccess::offer(*owning_root, detail::MouseRuleEvent::mouse_down, *this, arguments);
    if (!consumed && mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_down, arguments);
    }
}

void Control::on_mouse_up(MouseEventArgs& arguments) {
    SurfaceRoot* const owning_root = attached_root();
    const bool consumed = owning_root != nullptr &&
        detail::SurfaceMouseRuleAccess::offer(*owning_root, detail::MouseRuleEvent::mouse_up, *this, arguments);
    if (!consumed && mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_up, arguments);
    }
}

void Control::on_mouse_move(MouseEventArgs& arguments) {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_move, arguments);
    }
}

void Control::on_mouse_wheel(MouseEventArgs& arguments) {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_wheel, arguments);
    }
}

void Control::set_gesture_input(bool requested) noexcept {
    if (gesture_input_ == requested) {
        return;
    }
    gesture_input_ = requested;
    SurfaceRoot* const owning_root = attached_root();
    if (owning_root != nullptr) {
        detail::SurfaceTreeAccess::note_gesture_input_change(*owning_root, *this);
    }
}

TouchDeclaration Control::touch_declaration(Point) const {
    TouchDeclaration declaration{};
    declaration.allows = touch_action_;
    return declaration;
}

void Control::on_gesture(GestureEventArgs& arguments) {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).gesture, arguments);
    }
}

void Control::on_mouse_enter() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_enter);
    }
}

void Control::on_mouse_hover() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_hover);
    }
}

void Control::on_mouse_leave() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_leave);
    }
}

void Control::on_mouse_capture_changed() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_capture_changed);
    }
}

void Control::on_click() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).click);
    }
}

void Control::on_double_click() {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).double_click);
    }
}

void Control::on_mouse_click(MouseEventArgs& arguments) {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_click, arguments);
    }
}

void Control::on_mouse_double_click(MouseEventArgs& arguments) {
    if (mouse_events_) {
        gui_forms::detail::call_out_last((*mouse_events_).mouse_double_click, arguments);
    }
}

void Control::on_preview_key_down(PreviewKeyDownEventArgs& arguments) {
    if (key_events_) {
        gui_forms::detail::call_out_last((*key_events_).preview_key_down, arguments);
    }
}

void Control::on_key_down(KeyEventArgs& arguments) {
    if (key_events_ && !gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                                    (*key_events_).key_down, arguments)) {
        return;
    }
    if (arguments.suppress_key_press) {
        arguments.handled = true;
    }
}

void Control::on_key_press(KeyPressEventArgs& arguments) {
    if (key_events_) {
        gui_forms::detail::call_out_last((*key_events_).key_press, arguments);
    }
}

void Control::on_key_up(KeyEventArgs& arguments) {
    if (key_events_ && !gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                                    (*key_events_).key_up, arguments)) {
        return;
    }
    if (arguments.suppress_key_press) {
        arguments.handled = true;
    }
}

void Control::on_enter() {}

void Control::on_got_focus() {
    gui_forms::detail::call_out_last(focus_observed_, true);
}

void Control::on_lost_focus() {
    gui_forms::detail::call_out_last(focus_observed_, false);
}

void Control::on_leave() {}

void Control::on_validating(ControlValidationEvent& event) {
    gui_forms::detail::call_out_last(validating_, event);
}

void Control::on_validated() {
    gui_forms::detail::call_out_last(validated_);
}

void Control::on_help_requested(HelpRequestEvent& request) {
    gui_forms::detail::call_out_last(help_requested_, request);
}

void Control::on_drag_enter(DragEvent& event) {
    static_cast<void>(event);
}

void Control::on_drag_over(DragEvent& event) {
    static_cast<void>(event);
}

void Control::on_drag_drop(DragEvent& event) {
    static_cast<void>(event);
}

void Control::on_drag_leave(DragEvent& event) {
    static_cast<void>(event);
}

void Control::on_layout() {}

void Control::on_paint_background(PaintEventArgs& arguments) {
    paint_back_color(arguments.painter, arguments.local_damage);
    paint_authored_surface(arguments.painter, arguments.local_damage);
}

void Control::on_change_ui_cues(bool visible) {
    static_cast<void>(visible);
}

Dirty Control::focus_invalidation() const noexcept {
    return invalidation::focus;
}

bool Control::paints_content() const noexcept {
    return true;
}

bool Control::clicks_primary_button_only() const noexcept {
    return false;
}

bool Control::takes_touch_press() const {
    const bool takes = focusable.read();
    return takes;
}

Control::MouseEvents& Control::mouse_events() {
    if (!mouse_events_) {
        mouse_events_ = std::make_unique<MouseEvents>();
    }
    return *mouse_events_;
}

Control::KeyEvents& Control::key_events() {
    if (!key_events_) {
        key_events_ = std::make_unique<KeyEvents>();
    }
    return *key_events_;
}

Control::RelativePointerEvents& Control::relative_pointer_events() {
    if (!relative_pointer_events_) {
        relative_pointer_events_ = std::make_unique<RelativePointerEvents>();
    }
    return *relative_pointer_events_;
}

namespace {

constexpr stx::Array<PartField<Control::Parts>, 2> control_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &Control::Parts::region},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &Control::Parts::focus},
}};

constexpr stx::Array<StateField<Control::States>, 5> control_state_fields{{
    {.state = AnatomyState::normal, .member = &Control::States::normal},
    {.state = AnatomyState::enabled, .member = &Control::States::enabled},
    {.state = AnatomyState::disabled, .member = &Control::States::disabled},
    {.state = AnatomyState::focused, .member = &Control::States::focused},
    {.state = AnatomyState::focus_visible, .member = &Control::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 2> control_parts = part_declarations(control_part_fields);
constexpr stx::Array<AnatomyState, 5> control_states = state_declarations(control_state_fields);

constexpr ControlAnatomy base_anatomy{
    .control_id = "control",
    .parts = control_parts,
    .states = control_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

const ControlAnatomy& base_control_anatomy() noexcept {
    return base_anatomy;
}

const ControlAnatomy& Control::anatomy() const noexcept {
    return base_control_anatomy();
}

void Control::fill_part_geometry(std::span<PartGeometry> geometry) const {
    const ControlAnatomy& declared = anatomy();
    if (geometry.size() != declared.parts.size()) {
        throw std::invalid_argument(
            "part geometry storage must hold one record per declared part");
    }
    const PartGeometryBuffer published = published_part_geometry();
    const std::span<const PartGeometry> parts = published.parts();
    std::copy(parts.begin(), parts.end(), geometry.begin());
    // The drawn facts are the routine's, never an answer (stage C, 2.10).
    for (PartGeometry& handed : geometry) {
        handed.drawn.reset();
        handed.drawn_states.reset();
    }
}

PartGeometryBuffer Control::published_part_geometry() const {
    PartGeometryBuffer buffer;
    const ControlAnatomy& declared = anatomy();
    buffer.count = std::min(declared.parts.size(), maximum_control_parts);
    const std::span<PartGeometry> parts(buffer.geometry.data(), buffer.count);
    publish_part_geometry(parts);
    return buffer;
}

AnatomyStateSet Control::anatomy_states() const {
    return base_anatomy_states();
}

void Control::publish_part_geometry(std::span<PartGeometry> geometry) const {
    // The region and the focus cue cover the client rectangle; any other
    // declared part stays absent until its type publishes it.
    const Rect client = client_rectangle();
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    record.focus = PartGeometry::from_bounds(client);
    write_parts(anatomy(), control_part_fields, record, geometry);
}

Control::Parts Control::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), control_part_fields, published.parts(), record);
    return record;
}

std::size_t Control::realized_item_count() const {
    return 0U;
}

// A control with realized items overrides these; the base has none to name,
// so every item past realized_item_count() is refused, as the overrides
// refuse it.
std::string Control::realized_item_stable_id(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("realized item index is past the realized items");
    }
    return {};
}

ItemSystemIndex Control::realized_item_system(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("realized item index is past the realized items");
    }
    const ItemSystemIndex system = publish_realized_item_system(item);
    return system;
}

ItemSystemIndex Control::publish_realized_item_system(std::size_t) const {
    const ItemSystemIndex first;
    return first;
}

void Control::fill_realized_item_geometry(std::size_t item,
                                          std::span<PartGeometry> geometry) const {
    const ItemSystemIndex system = realized_item_system(item);
    const std::span<const ItemSystemDeclaration> systems = anatomy().item_systems;
    const std::size_t declared_parts =
        system.value < systems.size() ? systems[system.value].parts.size() : 0U;
    if (geometry.size() != declared_parts) {
        throw std::invalid_argument(
            "item geometry storage must hold one record per declared item part");
    }
    const PartGeometryBuffer published = published_realized_item_geometry(item);
    const std::span<const PartGeometry> parts = published.parts();
    std::copy(parts.begin(), parts.end(), geometry.begin());
    // The drawn facts are the routine's, never an answer (stage C, 2.10).
    for (PartGeometry& handed : geometry) {
        handed.drawn.reset();
        handed.drawn_states.reset();
    }
}

AnatomyStateSet Control::realized_item_anatomy_states(std::size_t item) const {
    if (item >= realized_item_count()) {
        throw std::out_of_range("realized item index is past the realized items");
    }
    AnatomyStateSet states;
    return states;
}

void Control::publish_realized_item_geometry(std::size_t, std::span<PartGeometry>) const {}

PartGeometryBuffer Control::published_realized_item_geometry(std::size_t item) const {
    PartGeometryBuffer buffer;
    const ItemSystemIndex system = publish_realized_item_system(item);
    const std::span<const ItemSystemDeclaration> systems = anatomy().item_systems;
    const std::size_t declared_parts =
        system.value < systems.size() ? systems[system.value].parts.size() : 0U;
    buffer.count = std::min(declared_parts, maximum_control_parts);
    const std::span<PartGeometry> parts(buffer.geometry.data(), buffer.count);
    publish_realized_item_geometry(item, parts);
    return buffer;
}

Control::States Control::states() const {
    States record;
    read_states(control_state_fields, anatomy_states(), record);
    return record;
}

AnatomyStateSet Control::base_anatomy_states() const {
    AnatomyStateSet states;
    states.insert(AnatomyState::normal);
    if (effectively_enabled()) {
        states.insert(AnatomyState::enabled);
    } else {
        states.insert(AnatomyState::disabled);
    }
    if (detail::ControlTreeAccess::root_pointer_over(*this)) {
        states.insert(AnatomyState::hot);
    }
    if (focused_in_surface()) {
        states.insert(AnatomyState::focused);
        if (surface_focus_cue_visible()) {
            states.insert(AnatomyState::focus_visible);
        }
    }
    // Specimen states (set_specimen_states), validated against the
    // declaration when they were set.
    const AnatomyStateSet empty_set{};
    if (specimen_states_ == empty_set) {
        return states;
    }
    const std::size_t standard_count = static_cast<std::size_t>(AnatomyState::count);
    for (std::size_t index = 0; index < standard_count; ++index) {
        const AnatomyState state = static_cast<AnatomyState>(index);
        if (specimen_states_.contains(state)) {
            states.insert(state);
        }
    }
    for (std::size_t index = 0; index < custom_state_capacity; ++index) {
        const CustomStateIndex state{static_cast<std::uint8_t>(index)};
        if (specimen_states_.contains(state)) {
            states.insert(state);
        }
    }
    if (specimen_states_.contains(AnatomyState::disabled)) {
        states.erase(AnatomyState::enabled);
    }
    if (specimen_states_.contains(AnatomyState::focus_visible)) {
        states.insert(AnatomyState::focused);
    }
    return states;
}

void Control::on_attached_to_window() {}
void Control::on_attachment_committed() noexcept {}
void Control::on_detaching_from_window(SurfaceRoot&) noexcept {}
void Control::on_detached_from_window() noexcept {}

void Control::clear_dirty(Dirty cleared) noexcept {
    // A style mark rides with paint: it is settled when paint is.
    if (has_dirty(cleared, Dirty::paint)) {
        cleared |= Dirty::style;
    }
    detail::ControlTreeAccess::root_dirty(*this) = without_dirty(detail::ControlTreeAccess::root_dirty(*this), cleared);
}

void Control::add_dirty(Dirty added) noexcept {
    detail::ControlTreeAccess::root_dirty(*this) |= added;
    ++detail::tracker::writable_layout_generations(*this).layout_revision;
    note_paint_and_content_marks(added);
    if (has_dirty(added, Dirty::measure)) {
        advance_measure_generation();
    }
}

void Control::note_paint_and_content_marks(const Dirty added) noexcept {
    if (has_dirty(added, Dirty::paint)) {
        ++detail::tracker::style_marks(*this).paint_marks;
    }
    // Only what the parts are made of moves the kept resolutions' count and
    // the process's epoch (which a detached control's table stands on).
    if (has_dirty(added, Dirty::style)) {
        ++detail::tracker::style_marks(*this).content_marks;
        detail::advance_style_epoch();
    }
}

void Control::advance_measure_generation() noexcept {
    // Zero marks an empty cache entry; the generation starts at 1 and a
    // 64-bit count never wraps back to it (audit A20).
    ++detail::tracker::writable_layout_generations(*this).measure_generation;
}

void Control::set_provider_error(std::uint64_t provider_id, std::string error) {
    require_mutable();
    if (error.empty()) {
        clear_provider_error(provider_id);
        return;
    }
    const ProviderTextMap::iterator found = provider_errors_.find(provider_id);
    if (found != provider_errors_.end() && (*found).second == error) {
        return;
    }
    provider_errors_[provider_id] = std::move(error);
    invalidate(Dirty::semantics | Dirty::accessibility);
}

void Control::clear_provider_error(std::uint64_t provider_id) {
    require_mutable();
    // The message node goes with the error (item 5).
    if (semantic_facts_ != nullptr) {
        static_cast<void>((*semantic_facts_).provider_error_nodes.erase(provider_id));
    }
    if (provider_errors_.erase(provider_id) != 0U) {
        invalidate(Dirty::semantics | Dirty::accessibility);
    }
}

void Control::set_provider_error_node(std::uint64_t provider_id, std::string stable_id) {
    require_mutable();
    require_semantic_identity(stable_id, "a provider's message node");
    if (semantic_facts_ == nullptr && stable_id.empty()) {
        return;
    }
    detail::ControlSemanticFacts& facts = writable_semantic_facts();
    std::map<std::uint64_t, std::string>& nodes = facts.provider_error_nodes;
    const std::map<std::uint64_t, std::string>::iterator found = nodes.find(provider_id);
    if (stable_id.empty()) {
        if (found != nodes.end()) {
            nodes.erase(found);
            invalidate(Dirty::semantics | Dirty::accessibility);
        }
        return;
    }
    if (found != nodes.end() && (*found).second == stable_id) {
        return;
    }
    nodes[provider_id] = std::move(stable_id);
    invalidate(Dirty::semantics | Dirty::accessibility);
}

void Control::set_provider_help(std::uint64_t provider_id, std::string description) {
    require_mutable();
    if (description.empty()) {
        clear_provider_help(provider_id);
        return;
    }
    const ProviderTextMap::iterator found = provider_help_.find(provider_id);
    if (found != provider_help_.end() && (*found).second == description) {
        return;
    }
    provider_help_[provider_id] = std::move(description);
    invalidate(Dirty::semantics | Dirty::accessibility);
}

void Control::clear_provider_help(std::uint64_t provider_id) {
    require_mutable();
    if (provider_help_.erase(provider_id) != 0U) {
        invalidate(Dirty::semantics | Dirty::accessibility);
    }
}

std::uint64_t Control::subtree_size() const noexcept {
    // Each child's subtree is walked in fixed storage (the depth rule);
    // the walks only count.
    std::uint64_t result = 1U;
    for (const Ptr& child : children_) {
        if (!child) {
            continue;
        }
        detail::SubtreeWalk walk(*child);
        for (Control* current = walk.next(); current != nullptr; current = walk.next()) {
            ++result;
        }
    }
    return result;
}

bool Control::initialization_blocked() const noexcept {
    const Control* current = this;
    Ptr retained;
    while (current != nullptr) {
        if ((*current).initialization_depth_ != 0U) {
            return true;
        }
        retained = (*current).parent_.lock();
        current = retained.get();
    }
    return false;
}

void Control::require_mutable() const {
    if (!is_alive()) {
        throw DisposedError(disposed_message(*this));
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "control mutation");
    }
}

void Control::verify_dispose_thread() {
    SurfaceRoot* const owning_root = attached_root();
    if (detail::ControlTreeAccess::root_lifecycle_notification(*this) ||
        (owning_root != nullptr && detail::SurfaceTreeAccess::in_lifecycle_notification(*owning_root))) {
        throw std::logic_error("GUI.Forms cannot dispose a control during lifecycle notification");
    }
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::require_root_thread(*attached_root(), "control disposal");
    }
}

void Control::on_dispose() noexcept {
    // Allocation failure recording the trace ends the process (MEM52
    // deviation, the fail-fast gate), in the debug builds that trace.
    if (dispose_trace_on()) {
        detail::call_failing_fast("control.dispose_trace", &record_dispose_stack, runtime_id().value);
    }
    // The control is no longer alive, and its parent and override go.
    advance_inherited_generation();
    if (data_bindings_) {
        (*data_bindings_).clear();
        data_bindings_.reset();
    }
    initialization_depth_ = 0;
    pending_initialization_dirty_ = Dirty::none;
    pending_initialization_subtree_ = false;
    pending_initialization_changes_.clear();
    tag_.reset();
    theme_override_.reset();
    provider_errors_.clear();
    provider_help_.clear();
    causes_validation_changed_.disconnect_all();
    validating_.disconnect_all();
    validated_.disconnect_all();
    Ptr self = weak_from_this().lock();
    if (std::shared_ptr<gui_forms::Control> leaving_parent = parent_.lock()) {
        (*leaving_parent).child_leaving(*this);
    }
    if ((attached_root() != nullptr) && self) {
        detail::SurfaceTreeAccess::dispose_subtree(*attached_root(), self);
    } else if (std::shared_ptr<gui_forms::Control> visual_parent = parent_.lock()) {
        ChildList::iterator found = (*visual_parent).children_.begin();
        while (found != (*visual_parent).children_.end() &&
               (*found).get() != this) {
            ++found;
        }
        if (found != (*visual_parent).children_.end()) {
            (*visual_parent).children_.erase(found);
            ++(*visual_parent).children_revision_;
        }
        parent_.reset();
        parent_link_ = nullptr;
        advance_inherited_generation();
    }

    std::vector<Ptr> visual_children = std::move(children_);
    children_.clear();
    ++children_revision_;
    if (attached_root() != nullptr) {
        detail::SurfaceTreeAccess::draw_order_changed(*attached_root());
    }
    detail::ControlTreeAccess::root_display_chunk(*this).reset();
    detail::advance_style_epoch();
    advance_style_generation();
    // Disposal recurses once per control level (dispose, on_dispose, the
    // child's dispose): bounded by maximum_control_tree_depth (control.hpp),
    // within its stack budget of 4 KiB per level. It stays recursive
    // because each override of on_dispose runs its own work around this
    // base call, in an order the overrides rely on.
    for (const std::shared_ptr<gui_forms::Control>& child : visual_children) {
        (*child).parent_.reset();
        (*child).parent_link_ = nullptr;
        // A child that cannot be disposed (no memory) is a defect, reported
        // and stopped at the gate; the thread was checked at the top.
        Component& part = *child;
        detail::call_failing_fast("control.dispose_child", &Component::dispose, part);
    }
    // Audit A6: every event lets its subscribers go, last, so that the
    // notifications disposal itself raises (focus and capture leaving, the
    // window's availability change) still reach them. A disposed control
    // raises nothing more, and the callables its subscribers handed over
    // die now rather than with its last pointer.
    disconnect_control_events();
}

void Control::disconnect_control_events() noexcept {
    initialization_completed_.disconnect_all();
    name_changed_.disconnect_all();
    tool_tip_text_changed_.disconnect_all();
    visible_changed_.disconnect_all();
    enabled_changed_.disconnect_all();
    right_to_left_changed_.disconnect_all();
    causes_validation_changed_.disconnect_all();
    auto_size_changed_.disconnect_all();
    validating_.disconnect_all();
    validated_.disconnect_all();
    pointer_observed_.disconnect_all();
    pointer_preview_observed_.disconnect_all();
    focus_observed_.disconnect_all();
    arranged_bounds_changed_.disconnect_all();
    help_requested_.disconnect_all();
    if (mouse_events_) {
        MouseEvents& mouse = *mouse_events_;
        mouse.mouse_down.disconnect_all();
        mouse.mouse_up.disconnect_all();
        mouse.mouse_move.disconnect_all();
        mouse.mouse_wheel.disconnect_all();
        mouse.mouse_enter.disconnect_all();
        mouse.mouse_hover.disconnect_all();
        mouse.mouse_leave.disconnect_all();
        mouse.mouse_capture_changed.disconnect_all();
        mouse.click.disconnect_all();
        mouse.mouse_click.disconnect_all();
        mouse.double_click.disconnect_all();
        mouse.mouse_double_click.disconnect_all();
        mouse.context_menu_requested.disconnect_all();
        mouse.gesture.disconnect_all();
    }
    if (key_events_) {
        KeyEvents& keys = *key_events_;
        keys.preview_key_down.disconnect_all();
        keys.key_down.disconnect_all();
        keys.key_press.disconnect_all();
        keys.key_up.disconnect_all();
    }
    if (relative_pointer_events_) {
        (*relative_pointer_events_).relative_pointer.disconnect_all();
        (*relative_pointer_events_).relative_pointer_ended.disconnect_all();
    }
}

namespace {

// The events Control adds to those of Component, in declaration order.
constexpr stx::Array<InteractionDeclaration, 36> control_interactions{{
    {.name = "name_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "visible_changed", .payload = "bool", .mutable_payload = false},
    {.name = "enabled_changed", .payload = "bool", .mutable_payload = false},
    {.name = "right_to_left_changed", .payload = "bool", .mutable_payload = false},
    {.name = "auto_size_changed", .payload = "bool", .mutable_payload = false},
    {.name = "causes_validation_changed", .payload = "bool", .mutable_payload = false},
    {.name = "validating", .payload = "ControlValidationEvent", .mutable_payload = true},
    {.name = "validated", .payload = "", .mutable_payload = false},
    {.name = "theme_sheet_compiled", .payload = "ThemeCompileResult", .mutable_payload = false},
    {.name = "tool_tip_text_changed", .payload = "std::string", .mutable_payload = false},
    {.name = "initialization_completed", .payload = "Dirty, bool", .mutable_payload = false},
    {.name = "pointer_observed", .payload = "PointerEvent", .mutable_payload = false},
    {.name = "pointer_preview_observed", .payload = "PointerEvent", .mutable_payload = false},
    {.name = "mouse_down", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "mouse_up", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "mouse_move", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "mouse_wheel", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "mouse_enter", .payload = "", .mutable_payload = false},
    {.name = "mouse_hover", .payload = "", .mutable_payload = false},
    {.name = "mouse_leave", .payload = "", .mutable_payload = false},
    {.name = "mouse_capture_changed", .payload = "", .mutable_payload = false},
    {.name = "click", .payload = "", .mutable_payload = false},
    {.name = "mouse_click", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "double_click", .payload = "", .mutable_payload = false},
    {.name = "mouse_double_click", .payload = "MouseEventArgs", .mutable_payload = false},
    {.name = "context_menu_requested", .payload = "ContextMenuRequest", .mutable_payload = true},
    {.name = "focus_observed", .payload = "bool", .mutable_payload = false},
    {.name = "arranged_bounds_changed", .payload = "Rect", .mutable_payload = false},
    {.name = "help_requested", .payload = "HelpRequestEvent", .mutable_payload = true},
    {.name = "preview_key_down", .payload = "PreviewKeyDownEventArgs", .mutable_payload = true},
    {.name = "key_down", .payload = "KeyEventArgs", .mutable_payload = true},
    {.name = "key_press", .payload = "KeyPressEventArgs", .mutable_payload = true},
    {.name = "key_up", .payload = "KeyEventArgs", .mutable_payload = true},
    {.name = "relative_pointer", .payload = "RelativePointerEventArgs", .mutable_payload = true},
    {.name = "relative_pointer_ended", .payload = "RelativePointerEnded", .mutable_payload = false},
    {.name = "gesture", .payload = "GestureEventArgs", .mutable_payload = false},
}};

} // namespace

void Control::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Component::append_interactions(interactions);
    interactions.insert(interactions.end(), control_interactions.begin(), control_interactions.end());
}

namespace {
// detail::set_layout_keeping; with keeping off, each key carries epoch 0
// (never a real epoch) and a revision no key has held before.
std::atomic<bool> layout_keeping{true};
std::atomic<std::uint64_t> unkept_layout_count{};
} // namespace

namespace {
std::atomic<bool> resolution_keeping_flag{true};
} // namespace

void detail::set_resolution_keeping(bool keeping) noexcept {
    resolution_keeping_flag.store(keeping, std::memory_order_relaxed);
}

bool detail::resolution_keeping() noexcept {
    const bool keeping = resolution_keeping_flag.load(std::memory_order_relaxed);
    return keeping;
}

void detail::set_layout_keeping(bool keeping) noexcept {
    layout_keeping.store(keeping, std::memory_order_relaxed);
}

Control::LayoutKey Control::layout_key() const {
    LayoutKey key{};
    key.property_epoch = detail::property_write_epoch();
    key.revision = detail::tracker::layout_generations(*this).layout_revision;
    if (!layout_keeping.load(std::memory_order_relaxed)) {
        key.property_epoch = 0U;
        key.revision = unkept_layout_count.fetch_add(1U, std::memory_order_relaxed);
    }
    key.client = client_rectangle();
    key.text_scale = effective_text_scale();
    return key;
}

namespace detail {

namespace {
// Starts at 1 so that a new table, at epoch 0, is stale.
std::atomic<std::uint64_t> style_epoch_counter{1U};
} // namespace

namespace {
// Starts at 1 so that a kept layout made before any write (epoch 0) is stale.
// Process-wide, also for controls in a segment: a property cell does not
// know its control or segment (some cells are not a control's at all), and
// the kept layouts (ListView, TreeListView, ToolStrip, Ribbon,
// NavigationPane) read their items' and children's properties, which may
// be objects outside the control's segment, so a per-segment counter could
// miss a write a kept layout depends on.
std::atomic<std::uint64_t> property_write_counter{1U};
} // namespace

std::uint64_t property_write_epoch() noexcept {
    const std::uint64_t epoch = property_write_counter.load(std::memory_order_relaxed);
    return epoch;
}

void advance_property_write_epoch() noexcept {
    property_write_counter.fetch_add(1U, std::memory_order_relaxed);
}

std::uint64_t style_epoch() noexcept {
    const std::uint64_t epoch = style_epoch_counter.load(std::memory_order_relaxed);
    return epoch;
}

void advance_style_epoch() noexcept {
    // 2^64 advances do not occur; zero is still skipped for the reason above.
    const std::uint64_t previous = style_epoch_counter.fetch_add(1U, std::memory_order_relaxed);
    if (previous + 1U == 0U) {
        style_epoch_counter.store(1U, std::memory_order_relaxed);
    }
}

} // namespace detail

} // namespace gui_forms

// Registered style properties' resolved values (theme extension;
// product::part_value): the per-part winner of a name a control type
// registered (StylePropertyDeclaration), resolved from the control's theme,
// user theme, look and inline style as a recipe field is, kept with the
// control's other resolutions (kept_resolutions.hpp) and current under the
// same marks; and the arrangement properties' answers a style change
// compares, so that a moved value owes a layout as a moved font does.

#include "gui_forms/control/product/resolved_product.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/motion_value/motion_value.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include "ancestor_facts.hpp"
#include "kept_resolutions.hpp"
#include "../control/control/arrangement_answers.hpp"
#include "../control/control/control_tree_access.hpp"
#include "../failure/fail_fast.hpp"

#include <stxlib/optional.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

// The registration of `name` for `part` in `control`'s anatomy. A name its
// type did not register for that part is the caller's bug: it fails fast,
// as nothing could say which kind the answer has.
const StylePropertyDeclaration& registered_or_fail(const Control& control, const std::string_view part,
                                                   const std::string_view name) {
    const ControlAnatomy& anatomy = control.anatomy();
    const stxlib::Optional<std::size_t> found = find_style_property(anatomy, part, name);
    if (found.absent()) {
        std::string message = "control type '";
        message += anatomy.control_id;
        message += "' registers no style property '";
        message += name;
        message += "' for part '";
        message += part;
        message += "'";
        detail::fail_fast("product.part_value", message);
    }
    const StylePropertyDeclaration& registered = anatomy.style_properties[*found.value()];
    return registered;
}

// The registered initial value, unauthored.
StyleValue initial_value(const StylePropertyDeclaration& registered) noexcept {
    StyleValue value{};
    value.kind = registered.kind;
    switch (registered.kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::length:
    case StylePropertyKind::angle:
    case StylePropertyKind::integer: value.number = registered.initial_number; break;
    case StylePropertyKind::colour: value.colour = registered.initial_colour; break;
    case StylePropertyKind::choice: value.choice = registered.initial_choice; break;
    case StylePropertyKind::boolean: value.boolean = registered.initial_boolean; break;
    default:
        // A kind outside the enumeration: validate_control_anatomy admits none.
        break;
    }
    return value;
}

// The winning declaration's value. An em length adds `em` times the
// control's ui text em (text_role_em), a physical length `dpx` device
// pixels (device_pixel_size), and either is held to the registered range,
// which the compiler could not check without the font; every other number
// was checked when the sheet compiled. A declaration of another kind (a
// sheet compiled against another registration of the name: the type's
// registration changed, or another type shares the name) is not this
// property's, and the initial value stands.
StyleValue declared_value(const Control& control, const StylePropertyDeclaration& registered,
                          const StyleDeclaration& declaration) noexcept {
    if (declaration.kind != registered.kind) {
        return initial_value(registered);
    }
    StyleValue value{};
    value.kind = registered.kind;
    value.authored = true;
    switch (registered.kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::angle:
    case StylePropertyKind::integer: value.number = declaration.number; break;
    case StylePropertyKind::length: {
        double length = declaration.number;
        if (declaration.em != 0.0) {
            length += declaration.em * text_role_em(control, TextRole::ui);
        }
        // A physical length: whole device pixels at the surface's scale
        // (gui-study item 25).
        if (declaration.dpx != 0.0) {
            length += declaration.dpx * device_pixel_size(control);
        }
        value.number = std::clamp(length, registered.minimum, registered.maximum);
        break;
    }
    case StylePropertyKind::colour:
        value.colour = declaration.colour;
        value.origin = declaration.origin;
        break;
    case StylePropertyKind::choice:
        value.choice = declaration.choice < registered.choices.size() ? declaration.choice : registered.initial_choice;
        break;
    case StylePropertyKind::boolean: value.boolean = declaration.boolean; break;
    default:
        // A kind outside the enumeration: validate_control_anatomy admits none, and
        // a declaration of another kind took the initial value above.
        break;
    }
    return value;
}

// The cascade of `registered` for `control` in `states` over the rules of
// `theme`, its ancestors' facts attached into `ancestors` where read.
CompiledThemeRules::StyleResolution style_cascade(const Control& control, const Theme& theme,
                                                  const StylePropertyDeclaration& registered,
                                                  const AnatomyStateSet states, std::vector<AncestorFacts>& ancestors) {
    const ControlAnatomy& anatomy = control.anatomy();
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = anatomy.control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.part = registered.part;
    const stxlib::Optional<PartIndex> part = find_part(anatomy, registered.part);
    if (part.present()) {
        facts.role = anatomy.parts[(*part.value()).value].role;
    }
    facts.states = states;
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window != nullptr) {
        facts.media = window_media_facts(*window);
    }
    if (window != nullptr) {
        facts.user_rules = (*window).user_theme_rules();
    }
    const CompiledThemeRules& rules = theme.engine().rules();
    detail::attach_ancestor_facts(control, rules, ancestors, facts);
    const CompiledThemeRules::StyleResolution resolved = rules.resolve_style_value(facts, registered.name);
    return resolved;
}

// The surface state forced high contrast draws a part in `states` with.
ControlSurfaceState surface_state_of(const AnatomyStateSet states) noexcept {
    if (states.contains(AnatomyState::disabled)) {
        return ControlSurfaceState::disabled;
    }
    if (states.contains(AnatomyState::pressed)) {
        return ControlSurfaceState::pressed;
    }
    if (states.contains(AnatomyState::hot)) {
        return ControlSurfaceState::hot;
    }
    if (states.contains(AnatomyState::invalid)) {
        return ControlSurfaceState::invalid;
    }
    if (states.contains(AnatomyState::pending)) {
        return ControlSurfaceState::pending;
    }
    if (states.contains(AnatomyState::deactivated)) {
        return ControlSurfaceState::deactivated;
    }
    return ControlSurfaceState::normal;
}

// Whether `control`'s window is in forced high contrast (MediaFacts::
// forced_colours).
bool forced_colours_of(const Control& control) noexcept {
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window == nullptr) {
        return false;
    }
    const bool forced = window_media_facts(*window).forced_colours;
    return forced;
}

// The cascade of `registered` for `control` in `states`, run afresh from
// the rules of `theme` (the control's effective theme). Under forced high
// contrast a color (a literal, a role's or the initial value) is the one
// the pass draws for its origin as a fill, as a primitive's color
// parameter is (part_plan): a literal takes the state's plate, a role its
// side's color.
// The value `resolved` gives `registered` in `states`, mapped for forced
// colors.
StyleValue value_of(const Control& control, const StylePropertyDeclaration& registered,
                    const CompiledThemeRules::StyleResolution& resolved, const AnatomyStateSet states) {
    StyleValue value = resolved.declaration == nullptr ? initial_value(registered)
                                                       : declared_value(control, registered, *resolved.declaration);
    if (value.kind == StylePropertyKind::colour && forced_colours_of(control)) {
        value.colour = high_contrast_colour(value.origin, ColourPosition::fill, surface_state_of(states),
                                            states.contains(AnatomyState::selected),
                                            high_contrast_palette_of(control.visual_context()));
    }
    return value;
}

StyleValue resolve_fresh(const Control& control, const Theme& theme, const StylePropertyDeclaration& registered,
                         const AnatomyStateSet states) {
    std::vector<AncestorFacts> ancestors{};
    const CompiledThemeRules::StyleResolution resolved = style_cascade(control, theme, registered, states, ancestors);
    const StyleValue value = value_of(control, registered, resolved, states);
    return value;
}

// One channel of a color cross-fade: premultiplied, as the face
// cross-fade composites (transition: face).
double faded_channel(const std::uint8_t from, const std::uint8_t from_alpha, const std::uint8_t to,
                     const std::uint8_t to_alpha, const double progress) noexcept {
    const double first = static_cast<double>(from) * static_cast<double>(from_alpha) / 255.0;
    const double second = static_cast<double>(to) * static_cast<double>(to_alpha) / 255.0;
    const double faded = first + (second - first) * progress;
    return faded;
}

std::uint8_t channel_byte(const double value) noexcept {
    const double clamped = std::clamp(value, 0.0, 255.0);
    const double rounded = std::floor(clamped + 0.5);
    return static_cast<std::uint8_t>(rounded);
}

// `from` faded to `to` by `progress`, in premultiplied sRGB, unpremultiplied.
Color faded_colour(const Color from, const Color to, const double progress) noexcept {
    const double alpha = static_cast<double>(from.alpha) +
                         (static_cast<double>(to.alpha) - static_cast<double>(from.alpha)) * progress;
    if (alpha <= 0.0) {
        return Color::rgba(0U, 0U, 0U, 0U);
    }
    const double red = faded_channel(from.red, from.alpha, to.red, to.alpha, progress) * 255.0 / alpha;
    const double green = faded_channel(from.green, from.alpha, to.green, to.alpha, progress) * 255.0 / alpha;
    const double blue = faded_channel(from.blue, from.alpha, to.blue, to.alpha, progress) * 255.0 / alpha;
    const Color faded = Color::rgba(channel_byte(red), channel_byte(green), channel_byte(blue), channel_byte(alpha));
    return faded;
}

// The value a motion shows at `progress` (0 to 1): `to` with its number or
// color taken between the ends.
StyleValue motion_value_at(const detail::StyleMotion& motion, const double progress) noexcept {
    StyleValue value = motion.to;
    if (value.kind == StylePropertyKind::colour) {
        value.colour = faded_colour(motion.from.colour, motion.to.colour, progress);
        return value;
    }
    value.number = motion.from.number + (motion.to.number - motion.from.number) * progress;
    return value;
}

// What `motion` shows now: `to` once settled (its motion value released,
// so nothing more is asked of the clock), else the value between its ends.
StyleValue shown_value(detail::StyleMotion& motion) {
    if (!motion.progress) {
        return motion.to;
    }
    const MotionValue& progress = *motion.progress;
    if (progress.settled()) {
        motion.progress.reset();
        return motion.to;
    }
    const StyleValue value = motion_value_at(motion, progress.current());
    return value;
}

// The transition of `registered` the rules give `control` in `states`, or
// none.
stxlib::Optional<MotionCurve> transition_curve(const Control& control, const Theme& theme,
                                               const StylePropertyDeclaration& registered,
                                               const AnatomyStateSet states) {
    const ControlAnatomy& anatomy = control.anatomy();
    CompiledThemeRules::PartFacts facts{};
    facts.control_type = anatomy.control_id;
    facts.stable_id = control.stable_id().value();
    facts.classes = control.classes.read();
    facts.inline_rules = control.inline_style_rules();
    facts.look_rules = control.look_rules();
    facts.part = registered.part;
    const stxlib::Optional<PartIndex> part = find_part(anatomy, registered.part);
    if (part.present()) {
        facts.role = anatomy.parts[(*part.value()).value].role;
    }
    facts.states = states;
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window != nullptr) {
        facts.media = window_media_facts(*window);
    }
    if (window != nullptr) {
        facts.user_rules = (*window).user_theme_rules();
    }
    const CompiledThemeRules& rules = theme.engine().rules();
    std::vector<AncestorFacts> ancestors{};
    detail::attach_ancestor_facts(control, rules, ancestors, facts);
    const stxlib::Optional<MotionCurve> curve = rules.resolve_style_transition(facts, registered.name);
    return curve;
}

// Starts `motion` toward its `to` from its `from`, on the curve the rules
// give, from the control's window clock; with no curve, no window, or a
// move that lands at once (reduced motion, an occluded window, a zero
// duration), it stands at `to`.
void start_motion(const Control& control, const StylePropertyDeclaration& registered, detail::StyleMotion& motion,
                  const AnatomyStateSet states) {
    const stxlib::Optional<MotionCurve> curve = transition_curve(control, control.effective_theme(), registered, states);
    const SurfaceRoot* const window = control.attached_surface_root();
    // The owner a motion value marks, as the engine's part transitions
    // find it (run_transitions): the window's own pointer to the control.
    const Control::Ptr owner = window == nullptr || curve.absent() ? nullptr
                                                                   : (*window).find(control.stable_id().value());
    if (owner == nullptr || owner.get() != &control) {
        motion.progress.reset();
        return;
    }
    if (!motion.progress) {
        motion.progress.emplace(*owner, *curve.value(), 0.0);
        // Each step owes what a change of the value owes: a paint, or for
        // an arrangement property a layout too.
        const Dirty owed = registered.use == StylePropertyUse::arrangement ? Dirty::layout | Dirty::paint : Dirty::paint;
        (*motion.progress).set_invalidation(owed);
    } else {
        (*motion.progress).set_curve(*curve.value());
        (*motion.progress).jump_to(0.0);
    }
    // The progress settles within half an 8-bit step of its span, as an
    // engine property's transition does (settle_extent in the engine): it
    // matters to the physical curves (follow, spring, decay); a timed one
    // settles when its duration has elapsed.
    static_cast<void>((*motion.progress).set_extent(255.0 / (*window).scale()));
    const MotionStart start = (*motion.progress).animate_to(1.0);
    if (start != MotionStart::started) {
        motion.progress.reset();
    }
}

// The value an animatable property shows for the published states, whose
// resolved value is `target`: the motion's, started here where the
// resolved value changed since the last answer. The first answer stands.
StyleValue moving_value(const Control& control, const StylePropertyDeclaration& registered, const StyleValue& target,
                        const AnatomyStateSet states) {
    detail::KeptResolutions& kept = detail::kept_storage_of(control);
    detail::StyleMotion* motion = nullptr;
    for (const std::unique_ptr<detail::StyleMotion>& held : kept.style_motions) {
        if ((*held).part == registered.part && (*held).name == registered.name) {
            motion = held.get();
        }
    }
    if (motion == nullptr) {
        std::unique_ptr<detail::StyleMotion> made = std::make_unique<detail::StyleMotion>();
        (*made).part = std::string(registered.part);
        (*made).name = std::string(registered.name);
        (*made).from = target;
        (*made).to = target;
        kept.style_motions.push_back(std::move(made));
        return target;
    }
    if (!((*motion).to == target)) {
        const StyleValue shown = shown_value(*motion);
        (*motion).from = shown;
        (*motion).to = target;
        start_motion(control, registered, *motion, states);
    }
    const StyleValue value = shown_value(*motion);
    return value;
}

// Records `value`, answered for the control's published states, as the
// arrangement answer of `registered`.
void note_arrangement_answer(detail::KeptResolutions& kept, const StylePropertyDeclaration& registered,
                             const StyleValue& value) {
    for (detail::AnsweredArrangement& answer : kept.arrangement_answers) {
        if (answer.part != registered.part || answer.name != registered.name) {
            continue;
        }
        // A style write waiting for the settle keeps the answer from before
        // it (record_arrangement_write).
        if (!kept.arrangement_write_recorded) {
            answer.value = value;
        }
        return;
    }
    detail::AnsweredArrangement answer{std::string(registered.part), std::string(registered.name), value};
    kept.arrangement_answers.push_back(std::move(answer));
}

// The kept value of `registered` in `states`, else the cascade's, kept for
// the next call.
StyleValue kept_or_resolved(const Control& control, const StylePropertyDeclaration& registered,
                            const AnatomyStateSet states) {
    const Theme& theme = control.effective_theme();
    detail::KeptResolutions& kept = detail::kept_resolutions_of(control);
    const detail::KeptPlacement placement = detail::kept_placement_of(control, theme.engine().rules());
    for (const detail::KeptStyleValue& entry : kept.style_values) {
        const bool same = entry.resolver == &theme && entry.placement == placement && entry.states == states &&
                          entry.part == registered.part && entry.name == registered.name;
        if (!same) {
            continue;
        }
        if (detail::published_checking()) {
            const StyleValue fresh = resolve_fresh(control, theme, registered, states);
            detail::check_kept_style_value(control, entry, fresh);
        }
        return entry.value;
    }
    const StyleValue resolved = resolve_fresh(control, theme, registered, states);
    if (kept.style_values.size() >= detail::maximum_kept_style_values) {
        for (const detail::KeptStyleValue& entry : kept.style_values) {
            if (entry.reads_activity) {
                kept.cleared_reads_activity = true;
            }
        }
        kept.style_values.clear();
    }
    detail::KeptStyleValue entry{&theme,           placement, std::string(registered.part), std::string(registered.name),
                                 states,           resolved,  false};
    // Whether the window's activity enters this value (kept_resolutions.hpp):
    // resolved once more under the other activity, in a resting state only.
    if (detail::activity_shows(states)) {
        const StyleValue other = resolve_fresh(control, theme, registered, detail::with_activity_flipped(states));
        entry.reads_activity = !(other == resolved);
    }
    kept.style_values.push_back(std::move(entry));
    detail::publish_activity_reading(control, kept);
    return resolved;
}

} // namespace

namespace product {

ObservedStyleValue observe_value(const Control& control, const std::string_view part, const std::string_view name) {
    ObservedStyleValue observed{};
    const ControlAnatomy& anatomy = control.anatomy();
    const stxlib::Optional<std::size_t> found = find_style_property(anatomy, part, name);
    if (found.absent()) {
        return observed;
    }
    const StylePropertyDeclaration& registered = anatomy.style_properties[*found.value()];
    // One set of states for the value and its provenance: the published
    // ones part_value reads.
    const AnatomyStateSet states = detail::ControlTreeAccess::published_states(control);
    std::vector<AncestorFacts> ancestors{};
    const CompiledThemeRules::StyleResolution resolved =
        style_cascade(control, control.effective_theme(), registered, states, ancestors);
    observed.destination = value_of(control, registered, resolved, states);
    observed.value = observed.destination;
    observed.provenance = resolved.provenance;
    // The motion as it stands, read and never stepped: a value under way
    // is the one it has reached; a settled one not yet released stands at
    // its end. A change the control has not read yet starts nothing here.
    const detail::KeptResolutions* const kept = detail::existing_kept_storage(control);
    if (kept == nullptr || !registered.animatable) {
        return observed;
    }
    for (const std::unique_ptr<detail::StyleMotion>& held : (*kept).style_motions) {
        const detail::StyleMotion& motion = *held;
        if (motion.part != registered.part || motion.name != registered.name) {
            continue;
        }
        const bool moving = motion.progress && !(*motion.progress).settled();
        StyleValue shown = motion.to;
        if (moving) {
            shown = motion_value_at(motion, (*motion.progress).current());
        }
        observed.moving = moving;
        observed.pending = !(motion.to == observed.destination);
        observed.value = shown;
    }
    return observed;
}

StyleValue part_value(const Control& control, const std::string_view part, const std::string_view name) {
    const StylePropertyDeclaration& registered = registered_or_fail(control, part, name);
    const AnatomyStateSet states = detail::ControlTreeAccess::published_states(control);
    const StyleValue resolved = kept_or_resolved(control, registered, states);
    const StyleValue value = registered.animatable ? moving_value(control, registered, resolved, states) : resolved;
    // An arrangement property is the control's at rest (no rule naming a
    // state defines it), so its answer for the published states is the one
    // a style change compares.
    if (registered.use == StylePropertyUse::arrangement) {
        note_arrangement_answer(detail::kept_storage_of(control), registered, value);
    }
    return value;
}

StyleValue part_value(const Control& control, const std::string_view part, const std::string_view name,
                      const AnatomyStateSet states) {
    const StylePropertyDeclaration& registered = registered_or_fail(control, part, name);
    const StyleValue value = kept_or_resolved(control, registered, states);
    if (registered.use == StylePropertyUse::arrangement) {
        note_arrangement_answer(detail::kept_storage_of(control), registered, value);
    }
    return value;
}

} // namespace product

namespace detail {

namespace {

// arrangement_answers_moved's work, which may allocate.
bool answers_moved(const Control& control) {
    const ControlAnatomy& anatomy = control.anatomy();
    bool registers = false;
    for (const StylePropertyDeclaration& property : anatomy.style_properties) {
        if (property.use == StylePropertyUse::arrangement) {
            registers = true;
        }
    }
    if (!registers) {
        return false;
    }
    KeptResolutions* const existing = writable_existing_kept_storage(control);
    if (existing == nullptr) {
        return false;
    }
    KeptResolutions& kept = *existing;
    kept.arrangement_write_recorded = false;
    if (kept.arrangement_answers.empty()) {
        return false;
    }
    const Theme& theme = control.effective_theme();
    const AnatomyStateSet states = ControlTreeAccess::published_states(control);
    bool moved = false;
    for (AnsweredArrangement& answer : kept.arrangement_answers) {
        const stxlib::Optional<std::size_t> found = find_style_property(anatomy, answer.part, answer.name);
        if (found.absent()) {
            continue;
        }
        const StylePropertyDeclaration& registered = anatomy.style_properties[*found.value()];
        const StyleValue fresh = resolve_fresh(control, theme, registered, states);
        if (fresh == answer.value) {
            continue;
        }
        answer.value = fresh;
        moved = true;
    }
    return moved;
}

} // namespace

bool record_arrangement_write(const Control& control) noexcept {
    KeptResolutions* const kept = writable_existing_kept_storage(control);
    if (kept == nullptr || (*kept).arrangement_answers.empty()) {
        return false;
    }
    (*kept).arrangement_write_recorded = true;
    return true;
}

bool arrangement_answers_moved(const Control& control) noexcept {
    try {
        const bool moved = answers_moved(control);
        return moved;
    } catch (const std::exception& error) {
        fail_fast("resolver.arrangement_answers", error.what());
    }
}

} // namespace detail
} // namespace gui_forms

// Registered style properties' resolved values (theme extension;
// product::part_value): the per-part winner of a name a control type
// registered (StylePropertyDeclaration), resolved from the control's theme,
// user theme, look and inline style as a recipe field is, kept with the
// control's other resolutions (kept_resolutions.hpp) and current under the
// same marks; and the arrangement properties' answers a style change
// compares, so that a moved value owes a layout as a moved font does.

#include "gui_forms/control/product/resolved_product.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include "ancestor_facts.hpp"
#include "kept_resolutions.hpp"
#include "../control/control/arrangement_answers.hpp"
#include "../control/control/control_tree_access.hpp"
#include "../failure/fail_fast.hpp"

#include <stxlib/optional.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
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
    }
    return value;
}

// The winning declaration's value. An em length adds `em` times the
// control's ui text em (text_role_em) and is held to the registered range,
// which the compiler could not check without the font; every other number
// was checked when the sheet compiled. A declaration of another kind (a
// sheet compiled against another registration of the name: the type's
// registration changed, or another type shares the name) is not this
// property's, and the initial value stands.
StyleValue declared_value(const Control& control, const StylePropertyDeclaration& registered,
                          const StyleDeclaration& declaration) noexcept {
    if (declaration.kind != registered.kind) return initial_value(registered);
    StyleValue value{};
    value.kind = registered.kind;
    value.authored = true;
    switch (registered.kind) {
    case StylePropertyKind::number:
    case StylePropertyKind::angle:
    case StylePropertyKind::integer: value.number = declaration.number; break;
    case StylePropertyKind::length: {
        double length = declaration.number;
        if (declaration.em != 0.0) length += declaration.em * text_role_em(control, TextRole::ui);
        value.number = std::clamp(length, registered.minimum, registered.maximum);
        break;
    }
    case StylePropertyKind::colour: value.colour = declaration.colour; break;
    case StylePropertyKind::choice:
        value.choice = declaration.choice < registered.choices.size() ? declaration.choice : registered.initial_choice;
        break;
    case StylePropertyKind::boolean: value.boolean = declaration.boolean; break;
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
    if (part.present()) facts.role = anatomy.parts[(*part.value()).value].role;
    facts.states = states;
    const SurfaceRoot* const window = control.attached_surface_root();
    if (window != nullptr) facts.media = window_media_facts(*window);
    if (window != nullptr) facts.user_rules = (*window).user_theme_rules();
    const CompiledThemeRules& rules = theme.engine().rules();
    detail::attach_ancestor_facts(control, rules, ancestors, facts);
    const CompiledThemeRules::StyleResolution resolved = rules.resolve_style_value(facts, registered.name);
    return resolved;
}

// The cascade of `registered` for `control` in `states`, run afresh from
// the rules of `theme` (the control's effective theme).
StyleValue resolve_fresh(const Control& control, const Theme& theme, const StylePropertyDeclaration& registered,
                         const AnatomyStateSet states) {
    std::vector<AncestorFacts> ancestors{};
    const CompiledThemeRules::StyleResolution resolved = style_cascade(control, theme, registered, states, ancestors);
    if (resolved.declaration == nullptr) return initial_value(registered);
    const StyleValue value = declared_value(control, registered, *resolved.declaration);
    return value;
}

// Records `value`, answered for the control's published states, as the
// arrangement answer of `registered`.
void note_arrangement_answer(detail::KeptResolutions& kept, const StylePropertyDeclaration& registered,
                             const StyleValue& value) {
    for (detail::AnsweredArrangement& answer : kept.arrangement_answers) {
        if (answer.part != registered.part || answer.name != registered.name) continue;
        answer.value = value;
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
        if (!same) continue;
        if (detail::published_checking()) {
            const StyleValue fresh = resolve_fresh(control, theme, registered, states);
            detail::check_kept_style_value(control, entry, fresh);
        }
        return entry.value;
    }
    const StyleValue resolved = resolve_fresh(control, theme, registered, states);
    if (kept.style_values.size() >= detail::maximum_kept_style_values) {
        for (const detail::KeptStyleValue& entry : kept.style_values) {
            if (entry.reads_activity) kept.cleared_reads_activity = true;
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

CompiledThemeRules::FieldProvenance Theme::style_provenance(const Control& control, const std::string_view part,
                                                           const std::string_view name,
                                                           const AnatomyStateSet states) const {
    const stxlib::Optional<std::size_t> found = find_style_property(control.anatomy(), part, name);
    if (found.absent()) return CompiledThemeRules::FieldProvenance{};
    const StylePropertyDeclaration& registered = control.anatomy().style_properties[*found.value()];
    std::vector<AncestorFacts> ancestors{};
    const CompiledThemeRules::StyleResolution resolved = style_cascade(control, *this, registered, states, ancestors);
    return resolved.provenance;
}

namespace product {

StyleValue part_value(const Control& control, const std::string_view part, const std::string_view name) {
    const StylePropertyDeclaration& registered = registered_or_fail(control, part, name);
    const AnatomyStateSet states = detail::ControlTreeAccess::published_states(control);
    const StyleValue value = kept_or_resolved(control, registered, states);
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
        if (property.use == StylePropertyUse::arrangement) registers = true;
    }
    if (!registers) return false;
    KeptResolutions& kept = kept_storage_of(control);
    if (kept.arrangement_answers.empty()) return false;
    const Theme& theme = control.effective_theme();
    const AnatomyStateSet states = ControlTreeAccess::published_states(control);
    bool moved = false;
    for (AnsweredArrangement& answer : kept.arrangement_answers) {
        const stxlib::Optional<std::size_t> found = find_style_property(anatomy, answer.part, answer.name);
        if (found.absent()) continue;
        const StylePropertyDeclaration& registered = anatomy.style_properties[*found.value()];
        const StyleValue fresh = resolve_fresh(control, theme, registered, states);
        if (fresh == answer.value) continue;
        answer.value = fresh;
        moved = true;
    }
    return moved;
}

} // namespace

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

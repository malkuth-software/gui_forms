#include "style_place.hpp"

#include "../control/control/control_tree_access.hpp"
#include "../surface_root/access/surface_lifetime_access.hpp"
#include "../surface_root/access/surface_tree_access.hpp"
#include "ancestor_facts.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme.hpp"
#include "kept_resolutions.hpp"

#include <stxlib/inline_vector.hpp>

#include <array>
#include <exception>
#include <memory>
#include <string>

namespace gui_forms {

void SurfaceRoot::StyleRowsDelete::operator()(detail::StyleRows* const rows) const noexcept {
    delete rows;
}

} // namespace gui_forms

namespace gui_forms::detail {

StyleRows& SurfaceTreeAccess::style_rows(const SurfaceRoot& root) {
    if (root.style_rows_ == nullptr) {
        root.style_rows_ = std::unique_ptr<StyleRows, SurfaceRoot::StyleRowsDelete>(new StyleRows());
    }
    return *root.style_rows_;
}

namespace {

[[nodiscard]] std::uint64_t serial_of(const CompiledThemeRules* const rules) noexcept {
    if (rules == nullptr) {
        return 0U;
    }
    return (*rules).serial();
}

[[nodiscard]] bool reads_ancestors(const CompiledThemeRules* const rules) noexcept {
    return rules != nullptr && (*rules).uses_ancestors();
}

} // namespace

StylePlace& StylePlaceAccess::stored(const Control& control) {
    KeptResolutions& kept = kept_storage_of(control);
    return kept.place;
}

bool StylePlaceAccess::current(const StylePlace& place, const Control& control, const Theme& effective,
                               const SurfaceRoot& root, const std::uint64_t generation) noexcept {
    const std::uint64_t revision = tracker::style_marks(ControlTreeAccess::record(control)).revision;
    return place.root == &root && SurfaceLifetimeAccess::observes(place.root_lifetime, root) &&
           place.generation == generation && place.revision == revision &&
           place.user_serial == serial_of(root.user_theme_rules()) &&
           place.theme_serial == effective.engine().rules().serial();
}

StylePlace* StylePlaceAccess::place_of(const Control& control) {
    return place_of(control, control.effective_theme());
}

StylePlace* StylePlaceAccess::place_of(const Control& control, const Theme& effective) {
    const SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr || !resolution_keeping()) {
        return nullptr;
    }
    StylePlace& own = stored(control);
    if (current(own, control, effective, *root, SurfaceTreeAccess::style_generation(*root))) {
        return &own;
    }
    StyleRows& rows = SurfaceTreeAccess::style_rows(*root);
    // Between asks, where no context is in use: a store that can take no
    // more names or contexts starts again, and every place with it. A
    // current place needs no new name or context, so only the making of
    // one looks.
    if (rows.names_full() || rows.context_count() >= StyleRows::maximum_contexts) {
        rows.clear();
        SurfaceTreeAccess::advance_style_generation(*root);
    }
    const std::uint64_t generation = SurfaceTreeAccess::style_generation(*root);

    // The stale places from this control up to its nearest current
    // ancestor, or to the top.
    // Each stale place's control, the ancestors held alive; a push past
    // maximum_place_depth refuses.
    struct StalePlace final {
        const Control* control{};
        Control::Ptr held{};
    };
    stxlib::InlineVector<StalePlace, maximum_place_depth> path{};
    static_cast<void>(path.push(StalePlace{&control, nullptr}));
    Control::Ptr above = control.parent();
    while (above != nullptr) {
        // A place is of one root's rows.
        if ((*above).attached_surface_root() != root) {
            return nullptr;
        }
        if (current(stored(*above), *above, (*above).effective_theme(), *root, generation)) {
            break;
        }
        if (!path.push(StalePlace{above.get(), above})) {
            return nullptr;
        }
        above = (*above).parent();
    }
    // Made again from the top down, each from the one above it.
    const CompiledThemeRules* const user = (*root).user_theme_rules();
    const Control* parent = above.get();
    const stxlib::View<StalePlace> stale = path.view();
    for (std::size_t index = stale.count(); index > 0U; --index) {
        const Control& here = *stale[index - 1U].control;
        StylePlace& place = stored(here);
        const CompiledThemeRules& rules = here.effective_theme().engine().rules();
        StyleRows::Context over{};
        if (parent == nullptr) {
            over = rows.root_context(rules, user);
        } else {
            over = stored(*parent).below;
        }
        const std::uint64_t revision = tracker::style_marks(ControlTreeAccess::record(here)).revision;
        const bool same = place.root == root && SurfaceLifetimeAccess::observes(place.root_lifetime, *root) &&
                          place.revision == revision &&
                          place.theme_serial == rules.serial() && place.user_serial == serial_of(user) &&
                          place.above.id == over.id && place.above.generation == over.generation &&
                          rows.current(place.above) && rows.current(place.below);
        if (!same) {
            place.root = root;
            place.root_lifetime = SurfaceLifetimeAccess::observe(*root);
            place.revision = revision;
            place.theme_serial = rules.serial();
            place.user_serial = serial_of(user);
            place.above = over;
            AncestorFacts self{};
            self.control_type = here.anatomy().control_id;
            self.stable_id = here.stable_id().value();
            self.classes = here.classes.read();
            place.below = rows.child_context(rules, user, over, self);
            place.above_serves = rows.context_serves(over, rules, user);
            place.subject_made = false;
        }
        // A subject that folds the ancestors themselves is of the old
        // generation's ancestors.
        if (place.subject_by_ancestors) {
            place.subject_made = false;
        }
        place.reads_further = reads_ancestors(here.look_rules()) || reads_ancestors(here.inline_style_rules());
        // The kept answers are cascades of the control's own facts under
        // the context above it. A place that comes out as it was, under a
        // context that serves its rules, leaves them standing; where the
        // ancestors themselves are read, they are of the old generation.
        if (!same || !place.above_serves || place.reads_further) {
            forget_answers(place);
        }
        place.generation = generation;
        parent = &here;
    }
    return &own;
}

KeptPlaceKey StylePlaceAccess::key_of(const Control& control, const Theme& effective,
                                      const CompiledThemeRules& rules) {
    KeptPlaceKey key{};
    const SurfaceRoot* const root = control.attached_surface_root();
    if (root == nullptr) {
        return key;
    }
    const StylePlace* const place = place_of(control, effective);
    // After place_of, which may advance it.
    key.root_generation = SurfaceTreeAccess::style_generation(*root);
    if (place == nullptr) {
        return key;
    }
    // The context serves `rules` where they are the control's own theme's
    // (a place is current only under the root's present user theme).
    const bool serves = (*place).above_serves && (*place).theme_serial == rules.serial();
    if ((*place).reads_further || !serves) {
        return key;
    }
    key.by_context = true;
    key.context = (*place).above.id;
    key.context_generation = (*place).above.generation;
    return key;
}

bool StylePlaceAccess::answers_stand(const StylePlace& place, const Control& control) {
    const MediaFacts media = window_media_facts(*place.root);
    const std::uint64_t look = serial_of(control.look_rules());
    const std::uint64_t owned = serial_of(control.inline_style_rules());
    const bool same = place.answers_media == media && place.answers_look == look && place.answers_inline == owned;
    return same;
}

StylePlace* StylePlaceAccess::answers_of(const Control& control) {
    StylePlace* const place = place_of(control);
    if (place == nullptr) {
        return nullptr;
    }
    if (!answers_stand(*place, control)) {
        const MediaFacts media = window_media_facts(*(*place).root);
        const std::uint64_t look = serial_of(control.look_rules());
        const std::uint64_t owned = serial_of(control.inline_style_rules());
        forget_answers(*place);
        (*place).answers_media = media;
        (*place).answers_look = look;
        (*place).answers_inline = owned;
    }
    return place;
}

bool StylePlaceAccess::kept_clarity(const Control& control, bool& clear) noexcept {
    try {
        const StylePlace* const place = place_of(control);
        if (place == nullptr || !(*place).clarity_known || !answers_stand(*place, control)) {
            return false;
        }
        clear = (*place).clarity;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void StylePlaceAccess::keep_clarity(const Control& control, const bool clear) noexcept {
    try {
        StylePlace* const place = answers_of(control);
        if (place == nullptr) {
            return;
        }
        (*place).clarity = clear;
        (*place).clarity_known = true;
    } catch (const std::exception&) {
        return;
    }
}

void StylePlaceAccess::forget_answers(StylePlace& place) noexcept {
    place.clarity_known = false;
    for (StylePlace::KeptFont& entry : place.fonts) {
        entry.known = false;
    }
}

StylePlace::KeptFont* StylePlaceAccess::font_entry(StylePlace& place, const FontSpec& own) noexcept {
    for (std::size_t index = 0U; index < place.fonts_asked; ++index) {
        if (place.fonts[index].own == own) {
            return &place.fonts[index];
        }
    }
    return nullptr;
}

StylePlace::KeptFont& StylePlaceAccess::font_entry_for(StylePlace& place, const FontSpec& own) noexcept {
    StylePlace::KeptFont* const found = font_entry(place, own);
    if (found != nullptr) {
        return *found;
    }
    std::size_t index = place.fonts_asked;
    if (index < StylePlace::kept_font_capacity) {
        ++place.fonts_asked;
    } else {
        index = place.fonts_next;
        place.fonts_next = static_cast<std::uint8_t>((index + 1U) % StylePlace::kept_font_capacity);
    }
    StylePlace::KeptFont& entry = place.fonts[index];
    entry.own = own;
    entry.font = ResolvedFont{};
    entry.known = false;
    return entry;
}

bool StylePlaceAccess::kept_font(const Control& control, const FontSpec& own, ResolvedFont& resolved) noexcept {
    try {
        StylePlace* const place = place_of(control);
        if (place == nullptr) {
            return false;
        }
        const StylePlace::KeptFont* const entry = font_entry(*place, own);
        if (entry == nullptr || !(*entry).known) {
            return false;
        }
        if (!answers_stand(*place, control)) {
            return false;
        }
        resolved = (*entry).font;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void StylePlaceAccess::keep_font(const Control& control, const FontSpec& own, const ResolvedFont& resolved) noexcept {
    try {
        StylePlace* const place = answers_of(control);
        if (place == nullptr) {
            return;
        }
        StylePlace::KeptFont& entry = font_entry_for(*place, own);
        entry.font = resolved;
        entry.known = true;
    } catch (const std::exception&) {
        return;
    }
}

void StylePlaceAccess::ask_font(const Control& control, const FontSpec& own) noexcept {
    try {
        StylePlace* const place = place_of(control);
        if (place == nullptr) {
            return;
        }
        static_cast<void>(font_entry_for(*place, own));
    } catch (const std::exception&) {
        return;
    }
}

StyleRows::Subject* StylePlaceAccess::subject_for(const Control& control, const CompiledThemeRules& rules,
                                                  CompiledThemeRules::PartFacts& facts,
                                                  std::vector<AncestorFacts>& chain) {
    StylePlace* const place = place_of(control);
    if (place == nullptr) {
        attach_ancestor_facts(control, rules, chain, facts);
        return nullptr;
    }
    StyleRows& rows = SurfaceTreeAccess::style_rows(*(*place).root);
    const bool further = reads_ancestors(facts.look_rules) || reads_ancestors(facts.inline_rules);
    const bool by_ancestors = further || !rows.context_serves((*place).above, rules, facts.user_rules);
    if (by_ancestors) {
        attach_ancestor_facts(control, rules, chain, facts);
    }
    const bool same = (*place).subject_made && (*place).subject_by_ancestors == by_ancestors &&
                      (*place).subject_rules == rules.serial() &&
                      (*place).subject_user == serial_of(facts.user_rules) &&
                      (*place).subject_look == serial_of(facts.look_rules) &&
                      (*place).subject_inline == serial_of(facts.inline_rules) &&
                      (*place).subject_type == facts.control_type &&
                      (*place).subject_media == facts.media;
    if (!same) {
        (*place).subject = rows.subject_of(rules, facts, (*place).above);
        (*place).subject_made = true;
        (*place).subject_by_ancestors = by_ancestors;
        (*place).subject_rules = rules.serial();
        (*place).subject_user = serial_of(facts.user_rules);
        (*place).subject_look = serial_of(facts.look_rules);
        (*place).subject_inline = serial_of(facts.inline_rules);
        (*place).subject_type = std::string(facts.control_type);
        (*place).subject_media = facts.media;
    }
    return &(*place).subject;
}

const CompiledThemeRules::Resolution& StylePlaceAccess::part(const Control& control, const CompiledThemeRules& rules,
                                                             CompiledThemeRules::PartFacts& facts,
                                                             std::vector<AncestorFacts>& chain,
                                                             CompiledThemeRules::Resolution& scratch) {
    StyleRows::Subject* const subject = subject_for(control, rules, facts, chain);
    if (subject == nullptr) {
        scratch = rules.resolve(facts);
        return scratch;
    }
    return SurfaceTreeAccess::style_rows(*control.attached_surface_root()).part(rules, *subject, facts);
}

const CompiledThemeRules::RecipeResolution& StylePlaceAccess::recipe(const Control& control,
                                                                     const CompiledThemeRules& rules,
                                                                     CompiledThemeRules::PartFacts& facts,
                                                                     std::vector<AncestorFacts>& chain,
                                                                     CompiledThemeRules::RecipeResolution& scratch) {
    StyleRows::Subject* const subject = subject_for(control, rules, facts, chain);
    if (subject == nullptr) {
        scratch = rules.resolve_recipe_fields(facts);
        return scratch;
    }
    return SurfaceTreeAccess::style_rows(*control.attached_surface_root()).recipe(rules, *subject, facts);
}

} // namespace gui_forms::detail

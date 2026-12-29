#pragma once

// A control's place in its root's style rows (style resolver, step 4).
//
// The cascade of a part depends on what its control is (type, ID, classes,
// rule sets, media) and on where it stands (its ancestors). StyleRows keeps
// cascades by a subject, which folds the first, under a context, which is
// the second (style_rows.hpp). A place is what one control keeps of both:
// the context above it, the context below it (what its children stand
// under), and its subject.
//
// How a place stays true. A root counts its style changes (its style
// generation, kept in its segment's header): a control's classes, inline style, look or theme changing,
// and a control moving in the tree. A place is current while it was made
// under the root's present generation; otherwise it is made again when it
// is next asked for, after its ancestors' places, each from its parent's.
// A control whose place comes out as it was costs a few comparisons. State
// changes (hover, press, focus) are not style changes: a part's states are
// in its row's key, so nothing is made again for them.
//
// An ask never waits for a place. A control outside any root, an ancestor
// in another root, or a tree deeper than maximum_place_depth has no place,
// and its cascade is run afresh from its ancestors: slower, the same
// answer.
//
// Execution: the control's root's thread only.

#include "../engine/style_rows/style_rows.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/theme/theme/resolved_font.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace gui_forms {
class SurfaceRoot;
class Theme;
} // namespace gui_forms

namespace gui_forms::detail {

struct KeptResolutions;
struct WindowLifetime;

// Stale places between a control and its nearest current ancestor, at
// most; past it the control has no place.
inline constexpr std::size_t maximum_place_depth = 64U;

struct StylePlace final {
    // What the place was made under: the root (read only while the place
    // is current) and its lifetime record, which is what names it. A root
    // made at a freed root's address has another record, so a subtree
    // moved there never keeps the old root's places (audit 2026-12-20
    // Q22-002).
    const SurfaceRoot* root{};
    std::weak_ptr<WindowLifetime> root_lifetime{};
    std::uint64_t generation{};
    std::uint64_t revision{};
    std::uint64_t theme_serial{};
    std::uint64_t user_serial{};
    StyleRows::Context above{};
    StyleRows::Context below{};
    // Whether `above` was made under the control's own theme's rules and
    // the root's user theme (StyleRows::context_serves), found when the
    // place is made so that a kept result's key costs no lookup.
    bool above_serves{};
    // Whether the control's look or inline style has ancestor compounds,
    // which no context answers. Both are changed only through a style
    // change of the control, which makes the place again.
    bool reads_further{};
    // The control's subject, and the facts it was made from: a call that
    // names another control type or other rule sets gets a subject of its
    // own.
    bool subject_made{};
    // Whether the subject folds the ancestors themselves.
    bool subject_by_ancestors{};
    StyleRows::Subject subject{};
    std::uint64_t subject_rules{};
    std::uint64_t subject_user{};
    std::uint64_t subject_look{};
    std::uint64_t subject_inline{};
    std::string subject_type;
    // The control's clarity and text fonts as the theme last gave them
    // under this place. Each is a cascade of the control's own facts under
    // the context above it, so they stand while the place does. They are
    // forgotten when the place is made again, when a new style generation
    // finds no context serving it (its ancestors are then read themselves),
    // and when the window's media or the control's look or inline style are
    // other rules than they were answered under (forget_answers).
    bool clarity_known{};
    bool clarity{};
    // One text font asked for: the own font it was asked with, and the
    // theme's answer where `known`. A control may ask with more than one own
    // font (a banner's bold title and its message): each is kept, so that
    // neither asking replaces the other's answer.
    struct KeptFont final {
        FontSpec own{};
        ResolvedFont font{};
        bool known{};
    };
    static constexpr std::size_t kept_font_capacity = 4U;
    // The own fonts asked for, the first `fonts_asked` entries: the
    // settle's resolve pass writes each again (write_settled_resolutions).
    // Never forgotten with the answers; past the capacity, the oldest entry
    // gives its place to the new own font (fonts_next).
    std::array<KeptFont, kept_font_capacity> fonts{};
    std::uint8_t fonts_asked{};
    std::uint8_t fonts_next{};
    MediaFacts answers_media{};
    std::uint64_t answers_look{};
    std::uint64_t answers_inline{};
    MediaFacts subject_media{};
};

// What a kept recipe or plan stands on beside its own key: the context
// above the control where one serves the resolving rules (`by_context`),
// and the root's style generation, which an entry that reads further (its
// ancestors themselves, or what they pass down) is held to.
struct KeptPlaceKey final {
    bool by_context{};
    std::uint32_t context{};
    std::uint32_t context_generation{};
    std::uint64_t root_generation{};
};

class StylePlaceAccess final {
public:
    StylePlaceAccess() = delete;

    // The control's place, current; null where it has none. `effective` is
    // the control's effective theme, for a caller that has it already.
    [[nodiscard]] static StylePlace* place_of(const Control& control);
    [[nodiscard]] static StylePlace* place_of(const Control& control, const Theme& effective);
    // The key of a result `rules` gave `control`, whose effective theme is
    // `effective`.
    [[nodiscard]] static KeptPlaceKey key_of(const Control& control, const Theme& effective,
                                             const CompiledThemeRules& rules);
    // The control's clarity (Theme::declares_clarity) and text font
    // (Theme::resolve_font for `own`) as kept with its place: false where
    // none is kept, or the control has no place. keep_ records an answer
    // just resolved. None of them fails: where a place cannot be had,
    // nothing is kept. Only the control's effective theme keeps and reads
    // these answers (theme_resolution.cpp). The kept_ reads change nothing
    // (an answer kept under other media, look or inline style is not
    // found); keep_ is called only inside the resolution writing scope
    // (kept_resolutions.hpp).
    // Forgets the clarity and every kept font answer, leaving the own
    // fonts asked for.
    static void forget_answers(StylePlace& place) noexcept;
    // The entry kept for `own`, or null.
    [[nodiscard]] static StylePlace::KeptFont* font_entry(StylePlace& place, const FontSpec& own) noexcept;
    // The entry for `own`, taking a place for it where none is kept.
    [[nodiscard]] static StylePlace::KeptFont& font_entry_for(StylePlace& place, const FontSpec& own) noexcept;
    [[nodiscard]] static bool kept_clarity(const Control& control, bool& clear) noexcept;
    static void keep_clarity(const Control& control, bool clear) noexcept;
    [[nodiscard]] static bool kept_font(const Control& control, const FontSpec& own, ResolvedFont& resolved) noexcept;
    static void keep_font(const Control& control, const FontSpec& own, const ResolvedFont& resolved) noexcept;
    // A read of a text font outside the writing scope: the font it named
    // (`own`) is a key the settle writes from now on (StylePlace::fonts);
    // no answer is kept.
    static void ask_font(const Control& control, const FontSpec& own) noexcept;
    // rules.resolve(facts) and rules.resolve_recipe_fields(facts) for a
    // part of `control`: the kept row where the control has a place, else
    // a fresh cascade into `scratch`. `facts` are the part's without
    // ancestors; they are attached here where they are read, into `chain`.
    // The reference is good until the next call for the same root.
    [[nodiscard]] static const CompiledThemeRules::Resolution& part(const Control& control,
                                                                    const CompiledThemeRules& rules,
                                                                    CompiledThemeRules::PartFacts& facts,
                                                                    std::vector<AncestorFacts>& chain,
                                                                    CompiledThemeRules::Resolution& scratch);
    [[nodiscard]] static const CompiledThemeRules::RecipeResolution& recipe(
        const Control& control, const CompiledThemeRules& rules, CompiledThemeRules::PartFacts& facts,
        std::vector<AncestorFacts>& chain, CompiledThemeRules::RecipeResolution& scratch);
private:
    [[nodiscard]] static StylePlace& stored(const Control& control);
    [[nodiscard]] static bool current(const StylePlace& place, const Control& control, const Theme& effective,
                                      const SurfaceRoot& root, std::uint64_t generation) noexcept;
    // The control's place with its kept answers checked against the
    // window's media and the control's look and inline style; null where
    // it has no place.
    [[nodiscard]] static StylePlace* answers_of(const Control& control);
    // Whether the place's kept answers were made under the window's media
    // and the control's look and inline style as they are now.
    [[nodiscard]] static bool answers_stand(const StylePlace& place, const Control& control);
    // The subject `facts` name under the control's place, with the facts'
    // ancestors attached where the subject or its cascade reads them; null
    // where the control has no place (the ancestors are attached then too).
    [[nodiscard]] static StyleRows::Subject* subject_for(const Control& control, const CompiledThemeRules& rules,
                                                         CompiledThemeRules::PartFacts& facts,
                                                         std::vector<AncestorFacts>& chain);
};

} // namespace gui_forms::detail

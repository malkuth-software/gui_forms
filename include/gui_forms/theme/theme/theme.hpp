#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/anatomy/types/anatomy_types.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/theme/theme/resolved_font.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/presentation/backdrop/backdrop_chain.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <stxlib/optional.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

class Control;
struct PaintGroupEffect;
namespace detail { class ThemeImageLease; struct ThemeAccess; struct ThemeSourceRecord; }

// An application color role's colors where some media facts hold
// (Theme::application_role, Control::theme_role_colours): its foreground,
// its background for a pair (the foreground's plate for a single role),
// the built-in role it falls back to and whether it is a pair.
// The item a part is resolved for (cp31; Theme::resolve's item form): its
// stable ID and classes, as `:item(#id.class)` selects them. Both views
// are borrowed for the call. An empty ID and no classes is no item.
struct GUI_FORMS_API ThemeItem final {
    std::string_view id{};
    std::span<const std::string> classes{};
};

struct GUI_FORMS_API ThemeRoleColours final {
    Color foreground{};
    Color background{};
    ColourRole fallback{ColourRole::ink_on_paper};
    bool paired{};

    friend bool operator==(const ThemeRoleColours& left, const ThemeRoleColours& right) noexcept {
        return left.foreground == right.foreground && left.background == right.background &&
               left.fallback == right.fallback && left.paired == right.paired;
    }
};

class GUI_FORMS_API Theme final : public LibraryAllocated {
public:
    // Validates `definition` and makes a theme holding its own copy, with
    // every family's high-contrast records derived from its ordinary ones.
    // Throws std::invalid_argument and makes nothing when the definition is
    // invalid. The definition is read, never copied onto the stack (see
    // ThemeDefinition).
    [[nodiscard]] static std::shared_ptr<const Theme> create(
        const ThemeDefinition& definition);
    [[nodiscard]] std::string_view id() const& noexcept { return definition_.id; }
    std::string_view id() const&& = delete;
    [[nodiscard]] const BasicControlStyle& basic_style() const noexcept {
        return definition_.compatibility;
    }
    [[nodiscard]] const ThemeStructureTokens& structure() const noexcept {
        return definition_.structure;
    }
    [[nodiscard]] const ControlVisualRecipe& resolve(
        ControlVisualRole role, ControlVisualContext context) const noexcept;
    // `control`'s recipe for `role` in `context` (T3 P6f): the recipe above
    // (the floor) with the recipe fields (RecipeField) of the theme's rules
    // that match the control in `states` in place. The rules are matched
    // with no part and the region role. In forced high contrast, or where
    // the fields make no valid recipe, it is the floor. The first form's
    // states are `context`'s: normal; enabled or disabled; hot, pressed,
    // pending, invalid or deactivated by the surface state; selected;
    // focused and focus_visible when focused; preselect when defaulted.
    // Copies the floor when a field is set (see ResolvedControlRecipe).
    [[nodiscard]] ResolvedControlRecipe resolve(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context) const;
    [[nodiscard]] ResolvedControlRecipe resolve(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context, AnatomyStateSet states) const;
    // As above for the control's part named `part` (a key's part name):
    // rules naming that part also match, so a part's own text colors
    // (`::part(caption) { color }`) stand over the control's. An empty name
    // is the form above.
    [[nodiscard]] ResolvedControlRecipe resolve(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context, AnatomyStateSet states,
                                                std::string_view part) const;
    // As above with the rules of `control_type` (an anatomy control id;
    // PartPaint::control_type) in place of the control's own type; an empty
    // type is the form above.
    [[nodiscard]] ResolvedControlRecipe resolve(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context, AnatomyStateSet states,
                                                std::string_view part, std::string_view control_type) const;
    // As above for a part of `item` (a node canvas's node, port or link):
    // rules with `:item()` match where the item has their ID and classes.
    // No item is the form above; an item's results are not kept with the
    // control's (the caller keeps what it resolves, once per distinct
    // item), so each call runs the cascade.
    [[nodiscard]] ResolvedControlRecipe resolve(const Control& control, ControlVisualRole role,
                                                ControlVisualContext context, AnatomyStateSet states,
                                                std::string_view part, std::string_view control_type,
                                                const ThemeItem& item) const;
    // Where each field of `control`'s recipe in `role` and `context` came
    // from (T4 cascade spec, item 5), for an editor's query: the facts
    // resolve() reads, through CompiledThemeRules::resolve_provenance,
    // into `result`, its parameters left unset (a recipe has no
    // primitive). In forced high contrast the fields the engine's pass
    // draws are at forced_high_contrast in its layer, unauthored. Paint
    // never calls it; the borrows in `result` stay valid while this theme,
    // the control's inline style and its window's user theme live.
    void provenance(const Control& control, ControlVisualRole role, ControlVisualContext context,
                    CompiledThemeRules::PartProvenance& result) const;
    // A painted part as an inspection names it (EnginePartRecord's facts):
    // the control type it named in place of its control's (empty for the
    // control's own), its name, role, family and states.
    struct GUI_FORMS_API PartQuery final {
        std::string_view control_type{};
        std::string_view part{};
        PartRole role{PartRole::region};
        ControlVisualRole family{ControlVisualRole::panel};
        AnatomyStateSet states{};
    };
    // How `control`'s part `query` names resolves, for an inspection: the
    // cascade's outcome and chosen primitive into `resolution`, and where
    // each field came from into `provenance`, as the engine's paint
    // resolves the part in normal contrast. Paint never calls it; the
    // borrows in both stay valid while this theme, the control's inline
    // style and look, and its window's user theme live.
    void part_provenance(const Control& control, const PartQuery& query, CompiledThemeRules::Resolution& resolution,
                         CompiledThemeRules::PartProvenance& provenance) const;
    // `control`'s primary text font (T4 fonts): `own`, the font it holds,
    // with the font fields (RecipeField::font_family to letter_spacing) of
    // the theme's rules matching it at rest in place: no part, the region
    // role, and the states of a default ControlVisualContext. Forced high
    // contrast keeps them: they are not colors. An em size is of `own`'s
    // size, an em spacing of the resolved size. Where the fields make no
    // font valid_font_spec admits, or a size outside minimum_rule_font_size
    // to maximum_rule_font_size, it is `own` with no field themed.
    [[nodiscard]] ResolvedFont resolve_font(const Control& control, FontSpec own) const noexcept;
    // A named part's font in `states` (a tab label's, larger while
    // selected): the control's own font with the font fields of the rules
    // naming the part (and the control's own) in place.
    [[nodiscard]] ResolvedFont resolve_font(const Control& control, FontSpec own, std::string_view part,
                                            AnatomyStateSet states) const noexcept;
    // Whether the rules matching `control` at rest (its type, classes and
    // stable ID, no part or role, the window's media and the control's user
    // theme and inline style) declare it clear:
    // `background: transparent`, a background color of alpha 0 and no
    // visible background layer, so that the surface's backdrop shows through
    // it. A color or layer left to the floor is not clear.
    [[nodiscard]] bool declares_clarity(const Control& control) const noexcept;
    // The backdrop chain the rules selecting `window` declare (`window {
    // backdrop: ... }`, owner decisions 2026-11-05): the winning `backdrop:`
    // among the theme's and the user theme's rules, matched against the
    // window's media and its root control's classes and stable ID, lowered
    // operation by operation. A role color in tint() is the color the
    // matching rules give it under the window's scheme. Nullopt where no rule
    // declares one or the winner is `none`. `popup` rules are not read here:
    // they wait for native popup windows.
    [[nodiscard]] stxlib::Optional<BackdropChain> window_backdrop_chain(const Window& window) const noexcept;
    // The band the rules selecting `window` declare (`window { band-width:
    // ...; band-color: ...; band-lit-color: ...; band-effect: ... }`; owner,
    // 2026-11-08): each field from the last matching rule that sets it,
    // among the theme's and the user theme's rules, matched as
    // window_backdrop_chain matches. Empty where no rule sets one.
    [[nodiscard]] BandDeclaration window_band(const Window& window) const noexcept;
    // The content effect the rules give `control` (a rule with no part
    // writing `filter` or `mask-*`; owner 2026-11-16), among the theme's,
    // the window's user theme's, the control's inline style's and its
    // look's rules (CompiledThemeRules::resolve_content_effect), with its
    // gradient masks resolved for the control's arranged size. Null where
    // no rule sets one, where the fields give no filter, blur or mask, or
    // where the result is not a valid group effect. Allocates the effect.
    [[nodiscard]] std::shared_ptr<const PaintGroupEffect> control_content_effect(const Control& control) const;
    [[nodiscard]] const ThemeDefinition& definition() const noexcept {
        return definition_;
    }
    // Whether the theme has a variant for `scheme` (T4 theme variants):
    // its colour_schemes, which its sheet's `color-scheme` sets.
    [[nodiscard]] bool supports(ColourScheme scheme) const noexcept {
        const bool held = definition_.colour_schemes.contains(scheme);
        return held;
    }
    // The ramp color for an accent index; an index past the end of the
    // ramp wraps around it.
    [[nodiscard]] Color accent(AccentIndex index) const noexcept {
        const std::size_t position = static_cast<std::size_t>(index.value) % definition_.accent_ramp.size();
        return definition_.accent_ramp[position];
    }
    // The overlay shadow's layers for ordinary or
    // high-contrast presentation; empty when the theme casts none.
    [[nodiscard]] std::span<const MaterialShadow> overlay_shadow(bool high_contrast) const& noexcept {
        if (high_contrast) {
            return definition_.high_contrast_overlay_shadow;
        }
        return definition_.overlay_shadow;
    }
    std::span<const MaterialShadow> overlay_shadow(bool high_contrast) const&& = delete;
    // The theme's engine, which paint_part calls for every part. The theme
    // owns it, so every window showing the theme shares it (T2 plan).
    [[nodiscard]] const ThemeEngine& engine() const noexcept { return engine_; }
    // The image a compiled user theme gives the program icon `identifier`
    // (its `icons/<identifier>.png`), held by the theme while it lives;
    // nullopt where it gives none (T3 user themes). Whether the program
    // lets the icon be replaced is the application's (ApplicationResources::
    // icon).
    [[nodiscard]] stxlib::Optional<ImageId> icon_override(std::string_view identifier) const noexcept;
    // The theme's own drawing of the stock icon variant `icon`
    // (ThemeDefinition::stock_icons), shared with the theme; null where the
    // theme keeps the built-in drawing.
    [[nodiscard]] std::shared_ptr<const StockIconVectors> stock_icon_replacement(const StockIcon& icon) const noexcept;
    // The colors of the application color role `name` (lowercase, as the
    // sheet's `color-roles` declares it) where `facts` hold: its last
    // declaration whose condition holds. Under forced colors with no
    // `forced-colors` declaration of its own, its fallback role's
    // high-contrast pair. None where the theme declares no such role.
    [[nodiscard]] stxlib::Optional<ThemeRoleColours> application_role(std::string_view name,
                                                                      const MediaFacts& facts) const noexcept;
    // As above, a forced role's pair read from `palette` (the host's,
    // high_contrast_palette_of) in place of GUI.Forms' own.
    [[nodiscard]] stxlib::Optional<ThemeRoleColours> application_role(std::string_view name, const MediaFacts& facts,
                                                                      const HighContrastPalette& palette) const noexcept;
    // This theme's records in the host's high-contrast `palette`
    // (HostHighContrast), made in it the first time it is asked for and
    // held by the theme for its life, one per distinct palette (bounded by
    // the palettes the host shows), so a context's pointer to one stays
    // valid while the theme lives. Asking makes them the records in force:
    // resolve draws a context carrying a host record in this theme's
    // records in force, never in an older palette's. `make` false (another
    // thread) only answers the records in force when they are `palette`'s,
    // else null. ApplicationResources asks, on the UI thread, with the
    // palette its hints hold (ApplicationResources::host_high_contrast);
    // the records are made and switched there and at a window's settle,
    // outside any paint. Throws std::bad_alloc when a record cannot be
    // made, leaving the records in force as they were.
    [[nodiscard]] const HostHighContrast* host_high_contrast(const HighContrastPalette& palette, bool make) const;
    // The host reports no palette now: no records are in force, and a
    // context still carrying one resolves in GUI.Forms' own palette. Kept
    // records stay held. UI thread only.
    void leave_host_high_contrast() const noexcept;
    // The records in force (host_high_contrast), or null; any thread.
    [[nodiscard]] const HostHighContrast* host_high_contrast_in_force() const noexcept {
        return host_in_force_.load(std::memory_order_acquire);
    }

private:
    // The six-argument resolve() without the control's kept results; sets
    // `reads_ancestor_states` where the cascade read an ancestor's live
    // states (an inherited text color or font).
    [[nodiscard]] ResolvedControlRecipe resolve_from_rules(const Control& control, ControlVisualRole role,
                                                           ControlVisualContext context, AnatomyStateSet states,
                                                           std::string_view part, std::string_view control_type,
                                                           const ThemeItem& item,
                                                           bool& reads_ancestor_states) const;
    // The engine compiles the definition's rules: a theme is made whole or
    // not at all, so the theme it replaces stays in force until it exists.
    // The copy is made straight into the theme's heap storage.
    explicit Theme(const ThemeDefinition& definition)
        : definition_(definition), engine_(definition_.rules, definition_.rule_set, definition_.primitives) {}
    friend struct detail::ThemeAccess;
    // Checks `definition` (throwing as create states) and makes the theme.
    [[nodiscard]] static std::unique_ptr<Theme> validated(const ThemeDefinition& definition);
    ThemeDefinition definition_;
    ThemeEngine engine_;
    // The images a compiled theme package loaded, each removed from its
    // registry when the last theme holding it is released.
    std::vector<std::shared_ptr<const detail::ThemeImageLease>> images_{};
    // The theme's source, kept so that a control's inline style using
    // custom properties can be compiled against it (T3 P12b): a compiled
    // package's, else the empty sheet's (never null once created).
    std::shared_ptr<const detail::ThemeSourceRecord> source_{};
    // The records host_high_contrast made, in the order made, owned here so
    // that no hints change frees what a context of this theme names; and
    // the ones in force (one of them, or null), read by resolve on any
    // thread. Filled and switched on the UI thread only (hence mutable: a
    // theme is shared const).
    mutable std::vector<std::shared_ptr<const HostHighContrast>> host_records_{};
    // The records in force, as an atomic that copies by its value, so that a
    // copied theme (it copies host_records_ too) keeps Theme copyable and names
    // the same record in force.
    class InForce final {
    public:
        InForce() noexcept = default;
        InForce(const InForce& other) noexcept : pointer_(other.load(std::memory_order_acquire)) {}
        InForce& operator=(const InForce& other) noexcept {
            store(other.load(std::memory_order_acquire), std::memory_order_release);
            return *this;
        }
        // A move copies the pointer as a copy does: the record it names is
        // held by host_records_, which moves with it.
        InForce(InForce&& other) noexcept : pointer_(other.load(std::memory_order_acquire)) {}
        InForce& operator=(InForce&& other) noexcept {
            store(other.load(std::memory_order_acquire), std::memory_order_release);
            return *this;
        }
        ~InForce() = default;
        [[nodiscard]] const HostHighContrast* load(std::memory_order order) const noexcept {
            return pointer_.load(order);
        }
        void store(const HostHighContrast* value, std::memory_order order) noexcept { pointer_.store(value, order); }

    private:
        std::atomic<const HostHighContrast*> pointer_{nullptr};
    };
    mutable InForce host_in_force_{};
};

// The Windows-familiar `windows-professional` theme's definition, a copy
// each call.
[[nodiscard]] GUI_FORMS_API ThemeDefinition windows_professional_theme_definition();
// GUI.Theme in Depth, built once on first use. Application resources,
// detached controls and the C ABI reset all start from this build.
[[nodiscard]] GUI_FORMS_API std::shared_ptr<const Theme> default_theme();

} // namespace gui_forms

#pragma once

// A control's kept cascade results (audit N90 and N1): the recipes
// Theme::resolve gave it and the plans ThemeEngine::plan made for its parts,
// so that a part painted, hit-tested and laid out again in the same facts
// resolves once.
//
// What a result depends on, and how a kept one is known to be current:
// - the control's own facts. Every change to what its parts are made of
//   marks Dirty::style on the control (its count of such marks, tracker::
//   StyleMarks::content_marks in its record), and a table filled under
//   another count is cleared before it is read; a paint mark of a state or
//   a value leaves the table (an entry is keyed by states and part size).
//   So are the inherited inputs (visibility, enabling, colours), by the
//   process's inherited generation. Another control's marks clear nothing
//   here. Under published checking every kept answer used is compared with
//   a fresh one (check_kept_recipe, check_kept_plan), which names a write
//   that changed what parts are made of without marking style;
// - where the control stands: the context above it (style_place.hpp),
//   which each entry holds, or, where no context serves the resolving
//   rules, the root's style generation (its segment's);
// - what its ancestors pass down (an inherited text colour or font): such
//   an entry holds the states of every ancestor and the root's style
//   generation, and is current only while they are the same;
// - the window, its media facts, its text scale and the control's effective
//   theme, which each entry also holds;
// - the call's own arguments (role, visual context, states, part, control
//   type; for a plan the part's role, family and size), held per entry.
// A control outside a root has no place: its table stands on the process's
// style epoch.
//
// Whether a kept result reads the window's activity (invalidation study C2):
// each entry made in a resting state (no hover, press, pending or invalid
// surface) is resolved once more with the deactivated state flipped, and
// holds whether the two differ (reads_activity). An entry that reads its
// ancestors' states reads activity through them. publish_activity_reading
// writes the table's answer into the control's record (tracker::
// ActivityReading), which the surface root reads at the settle of an
// activation mark.
//
// When a table is written (settle-time resolutions): only inside its
// root's resolution writing scope (SurfaceTreeAccess::resolution_writing),
// which a frame sequence holds open (detail::FrameState::
// resolution_writing), and which the root's settle and layout flush open
// wherever they run, between frames too: the damage bounds and the layout
// a settle decides read through the resolver, and what they resolve is
// written. In a frame, the settle's resolve pass
// (write_settled_resolutions, from product::make_current for each control
// owing its resolution) writes again every key the control's table held,
// under the facts as they are now, with its clarity and its primary font;
// the frame's describe and paint write what they ask first. A read outside
// the scope never writes: it takes a current entry, or resolves fresh,
// keeps nothing, and is counted in its root's metrics
// (MetricsSnapshot::fresh_resolutions, note_fresh_resolution), which names
// the key the settle is missing when the window's own paint read it (a
// routine an application calls itself between frames reads outside any
// frame, and is counted only). A control outside a root keeps its table on
// the process's style epoch as before: no settle runs for it.
//
// Ownership: the control's tracker record owns its table, in the record's
// resolver slot (tracker::resolver_slot), which ends with the control. Only
// this area makes, reads and converts what the slot holds. The table is
// read and written on the control's root thread only, from const
// resolution calls; the epoch (style_epoch.hpp) is atomic because controls
// on different threads share it.

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/engine/motion_value/motion_value.hpp"
#include "../control/control/style_epoch.hpp"
#include "style_place.hpp"
#include "gui_forms/engine/theme_engine/theme_engine.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms {
class SurfaceRoot;
class Theme;
} // namespace gui_forms

namespace gui_forms::detail {

// The facts both kinds of entry share: where the control is shown.
struct KeptPlacement final {
    const Theme* theme{};
    const SurfaceRoot* window{};
    MediaFacts media{};
    double text_scale{};
    // Where the control stands, as the resolving rules see it.
    KeptPlaceKey place{};
    // Equal placements: the same window and presentation, and the same
    // context, or with none the same style generation.
    friend bool operator==(const KeptPlacement& left, const KeptPlacement& right) noexcept {
        if (!(left.theme == right.theme && left.window == right.window && left.media == right.media &&
              left.text_scale == right.text_scale)) {
            return false;
        }
        if (left.place.by_context != right.place.by_context) {
            return false;
        }
        if (!left.place.by_context) {
            return left.place.root_generation == right.place.root_generation;
        }
        return left.place.context == right.place.context &&
               left.place.context_generation == right.place.context_generation;
    }
};

// Whether an entry that reads what its ancestors pass down, kept under
// `kept`, still stands under `now`: nothing in the root has changed style.
[[nodiscard]] inline bool same_style_generation(const KeptPlacement& kept, const KeptPlacement& now) noexcept {
    return kept.place.root_generation == now.place.root_generation;
}

// The anatomy states of `control`'s ancestors, parent first, into `states`
// (cleared first).
void fill_ancestor_states(const Control& control, std::vector<AnatomyStateSet>& states);
// Whether `control`'s ancestors' states are `states`, parent first.
[[nodiscard]] bool ancestor_states_match(const Control& control, const std::vector<AnatomyStateSet>& states);

struct KeptRecipe final {
    // The theme whose resolve made the entry.
    const Theme* resolver{};
    KeptPlacement placement{};
    ControlVisualRole role{};
    ControlVisualContext context{};
    AnatomyStateSet states{};
    std::string part;
    std::string control_type;
    // Whether the cascade read the ancestors' states (an inherited text
    // colour or font), which ancestor_states then holds.
    bool reads_ancestor_states{};
    std::vector<AnatomyStateSet> ancestor_states;
    ResolvedControlRecipe recipe;
    // The recipe differs with the window's activity (the header).
    bool reads_activity{};
};

struct KeptPlan final {
    // The engine whose plan made the entry.
    const ThemeEngine* resolver{};
    KeptPlacement placement{};
    std::string control_type;
    std::string part;
    PartRole role{};
    AnatomyStateSet states{};
    ControlVisualRole family{};
    ControlVisualContext context{};
    // The part's size: a plan reads its bounds only for the raster extent
    // and the animation budget, and paintable bounds were checked first.
    double width{};
    double height{};
    bool reads_ancestor_states{};
    std::vector<AnatomyStateSet> ancestor_states;
    ThemeEngine::PartPlan plan{};
    // The plan differs with the window's activity (the header).
    bool reads_activity{};
};

// A registered style property's resolved value (product::part_value) for
// one part, name and state set. Its cascade reads only the control's own
// facts and where it stands (no ancestor's live states: a style property
// is not inherited), so the placement and the call's arguments are its
// whole key.
struct KeptStyleValue final {
    const Theme* resolver{};
    KeptPlacement placement{};
    std::string part;
    std::string name;
    AnatomyStateSet states{};
    StyleValue value{};
    // The value differs with the window's activity (the header).
    bool reads_activity{};
};

// An arrangement property's value as product::part_value last answered it
// for the control's published states, kept apart from the entries above:
// they are cleared by a style mark, while these are what the settle of a
// style change of the control (Control::settle_style_layout) compares a
// fresh answer with, to owe a layout when one moved, as a resolved font's
// change does.
struct AnsweredArrangement final {
    std::string part;
    std::string name;
    StyleValue value{};
};

// An animatable registered style property's motion (StyleTransition): the
// value product::part_value last answered for the control's published
// states moves from `from` to `to` on `progress`, a timed 0-to-1 motion
// value on the window's motion clock, owned by the control, which marks the
// control's paint on each step (a mark recorded and settled as any other,
// so the control is described again and reads the moving value). Without
// `progress` the property stands at `to`: settled, nothing on the clock.
// Held by pointer, as a motion value never moves; never cleared by a mark;
// released with the control.
struct StyleMotion final : public LibraryAllocated {
    std::string part;
    std::string name;
    StyleValue from{};
    StyleValue to{};
    std::optional<MotionValue> progress{};
};

// At most this many entries of each kind; a full table is cleared, not
// evicted, before the next insertion.
inline constexpr std::size_t maximum_kept_recipes = 32U;
inline constexpr std::size_t maximum_kept_plans = 32U;
inline constexpr std::size_t maximum_kept_style_values = 32U;

struct KeptResolutions final : public LibraryAllocated {
public:
    // What the entries were made under: the control's root (its serial, 0
    // outside one: a new root at a freed root's address is another root,
    // state-machine audit F1), its content marks, the inherited generation,
    // and outside a root the style epoch.
    std::uint64_t root_serial{};
    std::uint64_t marks{};
    std::uint64_t inherited{};
    std::uint64_t epoch{};
    // The control's style place (style_place.hpp).
    StylePlace place{};
    std::vector<KeptRecipe> recipes;
    std::vector<KeptPlan> plans;
    std::vector<KeptStyleValue> style_values;
    // At most one per registered arrangement property (a type registers at
    // most maximum_style_properties); never cleared by a mark.
    std::vector<AnsweredArrangement> arrangement_answers;
    // A style write of the control waits for the settle's decision
    // (record_arrangement_write): until it, the answers above stay as they
    // were before the write.
    bool arrangement_write_recorded{};
    // At most one per animatable registered property read for the published
    // states.
    std::vector<std::unique_ptr<StyleMotion>> style_motions;
    // A full table was cleared under these facts while an entry read the
    // window's activity (publish_activity_reading): what was painted from
    // it may still show.
    bool cleared_reads_activity{};
};

// Clears `entries` of a full table, remembering in `kept` whether one read
// the window's activity.
template <typename Entries>
void clear_full_entries(KeptResolutions& kept, Entries& entries) noexcept {
    for (const typename Entries::value_type& entry : entries) {
        if (entry.reads_activity || entry.reads_ancestor_states) {
            kept.cleared_reads_activity = true;
        }
    }
    entries.clear();
}

// `control`'s table, made on first use, cleared when what it was filled
// under has moved.
[[nodiscard]] KeptResolutions& kept_resolutions_of(const Control& control);
// `control`'s table as it is, made empty on first use (in the record's
// resolver slot), without the check kept_resolutions_of makes.
[[nodiscard]] KeptResolutions& kept_storage_of(const Control& control);
// `control`'s table if its slot holds one, else null; makes nothing and
// clears nothing (an inspection's read).
[[nodiscard]] const KeptResolutions* existing_kept_storage(const Control& control) noexcept;
// The same table, writable: for the arrangement answers' record and
// decision, which change only what the table already holds.
[[nodiscard]] KeptResolutions* writable_existing_kept_storage(const Control& control) noexcept;

// `control`'s table if it holds one made under the facts that stand now,
// else null; it neither makes nor clears a table (a read outside the
// writing scope).
[[nodiscard]] const KeptResolutions* current_kept_resolutions(const Control& control);
// Whether the resolver keeps what it resolves for `control` now: its root's
// resolution writing scope is open, or it has no root.
[[nodiscard]] bool resolution_writing(const Control& control) noexcept;
// A read of `control` that found no entry the settle wrote and resolved
// fresh: counted in its root's metrics, and at each new power of two the
// key is reported (`kind` is recipe, plan, font or clarity). Nothing for a
// control outside a root.
void note_fresh_resolution(const Control& control, std::string_view kind, std::string_view part,
                           std::string_view control_type, AnatomyStateSet states) noexcept;
// The settle's resolve pass for `control` (product::make_current), inside
// the writing scope: every key its table held (recipes and plans of its
// effective theme) is resolved again under
// the facts now and kept, with its clarity and, once asked, its primary
// text font.
void write_settled_resolutions(const Control& control);

// Under published checking: fails fast, naming `control` and the entry,
// when a kept style value differs from the one resolved fresh.
void check_kept_style_value(const Control& control, const KeptStyleValue& entry, const StyleValue& fresh);

// Under published checking: fails fast, naming `control` and the entry,
// when a kept recipe or plan differs from the one resolved fresh in the
// same facts (a write changed what parts are made of without marking
// Dirty::style). Called only under published checking.
void check_kept_recipe(const Control& control, const KeptRecipe& entry, const ResolvedControlRecipe& fresh);
void check_kept_plan(const Control& control, const KeptPlan& entry, const ThemeEngine::PartPlan& fresh);

// Whether two recipes or two plans are the same result (what the checks
// above compare).
[[nodiscard]] bool same_recipe(const ResolvedControlRecipe& left, const ResolvedControlRecipe& right) noexcept;
[[nodiscard]] bool same_plan(const ThemeEngine::PartPlan& left, const ThemeEngine::PartPlan& right) noexcept;
// Whether the window's activity can enter a result resolved under `states`
// (no hover, press, pending or invalid state shows over it).
[[nodiscard]] bool activity_shows(AnatomyStateSet states) noexcept;
// `states` with the deactivated state flipped.
[[nodiscard]] AnatomyStateSet with_activity_flipped(AnatomyStateSet states) noexcept;
// Writes into `control`'s record whether its table `kept` (current) reads
// the window's activity: free only when it holds at least one entry and no
// entry reads it (KeptRecipe::reads_activity, KeptPlan::reads_activity, or
// an ancestor-reading entry). Root thread.
void publish_activity_reading(const Control& control, const KeptResolutions& kept) noexcept;

// Where `control` is shown and stands, for an entry `rules` resolved.
[[nodiscard]] KeptPlacement kept_placement_of(const Control& control, const CompiledThemeRules& rules);

} // namespace gui_forms::detail

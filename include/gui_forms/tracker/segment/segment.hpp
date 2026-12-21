#pragma once

// The tracker's index of one surface (structure refactor, stage 1; the
// tracker design, option A): a slot for each control record the surface
// indexes, each slot's generation, runtime identity, pending touch and
// resize registration, one pending bitset per kind of dirty work and one
// bitset per scheduling mark (SlotMark).
//
// Owner: the surface root, one segment each (SurfaceRoot::segment),
// which the segment names only as its SegmentOwner. Writer: the surface
// root, while it attaches, detaches, marks and settles its controls.
// Lifetime: the surface root's. A slot lives from the attach that assigns
// it to the detach that releases it; a released slot's generation
// advances, so that a kept copy is refused.
// Threads: the surface root's thread only; nothing here is synchronized.
//
// The tracker names no control, surface root, window or resolver: the
// segment indexes records (gui_forms/tracker/record/record.hpp) and knows
// its owner as an empty base.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/dirty.hpp"
#include "gui_forms/theme/theme_rules/cascade_facts.hpp"
#include "gui_forms/presentation/presentation_types.hpp"
#include "gui_forms/layout/resize_axes/resize_axes.hpp"
#include "gui_forms/types/dirty_bitset/dirty_bitset.hpp"

#include <stxlib/detail/batch_list.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <unordered_map>
#include <vector>

namespace gui_forms {
class ApplicationResources;
class Theme;
} // namespace gui_forms

namespace gui_forms::detail {
class RecordingServices;
} // namespace gui_forms::detail

namespace gui_forms::detail::tracker {

// A control's record (record.hpp). Record is the name everything uses; the
// class is RecordStorage so that classes derived from Control, which has it
// as a base, do not see the common name Record as that base.
class RecordStorage;
using Record = RecordStorage;

// What a segment knows of the surface that owns it: an empty base of
// SurfaceRoot, so that the segment can say whose it is without naming
// SurfaceRoot. Only the root's access class turns an owner back into its
// root, by one named downcast (SurfaceTreeAccess::root_of).
//
// It has no state, no virtual functions and adds nothing to the root's
// size: it is an empty base. Copying, moving and destroying are the derived class's.
class GUI_FORMS_API SegmentOwner {
protected:
    SegmentOwner() = default;
    SegmentOwner(const SegmentOwner&) = default;
    SegmentOwner& operator=(const SegmentOwner&) = default;
    SegmentOwner(SegmentOwner&&) = default;
    SegmentOwner& operator=(SegmentOwner&&) = default;
    ~SegmentOwner() = default;
};

// A record's place in its surface root's segment (property-
// capabilities study, decisions 6 and 11): a dense index, assigned at
// attach and released at detach, and the generation the slot had when it
// was assigned. A released slot's generation advances, so a slot kept past
// its control's detach is rejected (Segment::record_at answers null).
struct GUI_FORMS_API Slot final {
    static constexpr std::uint32_t unassigned = std::numeric_limits<std::uint32_t>::max();

    std::uint32_t index{unassigned};
    std::uint32_t generation{};

    [[nodiscard]] bool assigned() const noexcept { return index != unassigned; }

    friend bool operator==(const Slot& left, const Slot& right) noexcept {
        return left.index == right.index && left.generation == right.generation;
    }
};

// The kinds the segment keeps a bitset for. The exact Dirty bits stay with
// the control; a kind's bit says only that the control has some of them
// pending.
enum class DirtyKind : std::uint8_t {
    // Dirty::measure or Dirty::arrange.
    layout,
    // Dirty::paint.
    paint,
    // Every other kind: hit test, semantics, accessibility, style. Every
    // Dirty bit reaches some kind, so no touch goes untaken.
    other,
    // A subtree mark (M0.3): the control and every descendant are redone
    // for the kinds in its pending touch's `subtree`. Reached by no Dirty
    // value; set by a touch that owes a subtree.
    subtree,
    // A state mark: the control's published states may have
    // changed; the settle decides once, from its final state, whether that
    // needs a paint mark, a remembered variant or nothing. Reached by no
    // Dirty value; set by a touch that owes `states`.
    states,
    count,
};

inline constexpr std::size_t dirty_kind_count = static_cast<std::size_t>(DirtyKind::count);

// The marks the segment keeps one bit of per slot for its surface root's
// scheduling: facts about a control that hold while it is indexed here and
// end with its slot.
enum class SlotMark : std::uint8_t {
    // The control is queued for this layout flush's viewport check
    // (SurfaceRoot::queue_viewport_check), so one flush checks each owner
    // once. The surface root clears every slot's bit at each flush.
    viewport_check_queued,
    // The surface root's deferred-layout list holds the control
    // (SurfaceRoot::list_layout_deferred); reset when its request commits.
    layout_deferred_listed,
    count,
};

inline constexpr std::size_t slot_mark_count = static_cast<std::size_t>(SlotMark::count);

// The work a frame owes a slot (the three engines, E-1), one value per
// slot for each engine, so that no two of a slot's facts can contradict
// each other: a description owed and deferred at once, an explicit and a
// whole presentation at once, a presentation's kind with no presentation
// owed. Each value is written only through the segment's transition
// functions (owe_description, defer_description and the rest), which keep
// the per-state index the engines walk in slot order; a slot's release
// returns every value to its rest.
//
// A slot's description (the describe engine):
// - current: nothing owed.
// - owed: owed this frame. Set wherever the control's record's paint bit
//   is set at the settle, and by the three causes that describe a control
//   with no mark: its committed size changed at arrange, its frame scale
//   changed, it was attached. Taken by the describe engine.
// - deferred: owed, but the control is not shown (it or an ancestor is
//   hidden or out of view): set by the describe and present engines, and
//   owed again when a hidden or out_of_view bit of it or an ancestor
//   clears, or when it ends its initialization (reveal_description).
// - next: owed to the next frame, asked for while the engines describe
//   (a routine's mark that settles at once); owed at the frame boundary
//   (SurfaceRoot::advance_frame_bits: the start of take_damage, or of a
//   paint no take_damage began), so that a routine marking its own control
//   is described once a frame however often the frame is prepared, and a
//   capture between frames does not describe it. A slot already owed this
//   frame stays owed: its description comes after the mark.
enum class DescribeState : std::uint8_t {
    current,
    owed,
    deferred,
    next,
};

// When a description is owed: this frame, or the next (while describing).
enum class DescribeTiming : std::uint8_t {
    this_frame,
    next_frame,
};

// A slot's presentation (the present engine): the control's chunk recorded
// again from its retained specification, its routines not run (a
// transition step, an ambient frame, an engine input a part reads, a
// remembered variant made current). Set by SurfaceRoot::mark_present_again;
// taken, with its kind, by the present engine after describing. The kinds
// are ordered: a second request owes the stronger of the two.
// - none: no presentation owed.
// - explicit_regions: with explicit regions only (engine parts' extents,
//   placed as localized damage at the settle), so the present engine
//   collects nothing more.
// - variant: a remembered variant made current (settle_states), collected
//   only where the new chunk draws differently.
// - whole: whole (an empty region), so the engine collects the old and new
//   chunk's extents.
enum class PresentRequest : std::uint8_t {
    none,
    explicit_regions,
    variant,
    whole,
};

// What the surface keeps of whether a control is shown,
// written where each is known: a control is shown when no hidden bit is set
// on it or on any ancestor and no out_of_view bit on it.
enum class ShownBit : std::uint8_t {
    // Its own visible is false, or its parent collapsed it: written by
    // those writes (SurfaceRoot::refresh_hidden) and at attach.
    hidden,
    // Its visual bounds miss its clip in the kept draw order (every
    // ancestor's child viewport): written by the draw order's build
    // (SurfaceRoot::write_drawn_facts), from the entry the draw tests.
    out_of_view,
    count,
};

inline constexpr std::size_t shown_bit_count = static_cast<std::size_t>(ShownBit::count);

// The surface's facts, held once in its segment's header for every control
// the segment indexes: what a control reads of where it is shown. Written
// by the surface root only, in the functions that change each fact
// (SurfaceRoot::publish_surface_facts after each of them); read by the
// controls through their link (Control's surface helpers).
struct GUI_FORMS_API SurfaceFacts final {
    // The root's presentation settings, and a count of their changes.
    PresentationSettings presentation{};
    std::uint64_t presentation_serial{};
    // The media facts the theme's media queries test (window_media_facts).
    MediaFacts media{};
    // Device pixels per logical unit.
    double scale{1.0};
    // Whether the surface is the active one.
    bool active{true};
    // Whether the focused control shows its focus cue.
    bool focus_cue_visible{};
    // The surface's theme choice: a control's chosen theme is
    // its nearest own override, else the window's theme override, else the
    // application theme of the window's resources (read live), else the
    // default. Both observed: the window's overrides keep the override (the
    // root writes it again at each change), and the resources outlive the
    // window. Null for none.
    const Theme* theme_override{};
    const ApplicationResources* resources{};
    // The record of the surface's focused control, or null. Observed: the
    // root clears it before that control leaves the surface (detach,
    // dispose, forget), so it never names a record the segment does not
    // index.
    const Record* focused{};
};

// Whether a subtree mark changes only published states: the
// window's activity (activity) or a control's enablement (enablement), so
// that a descendant whose type follows the framework's states may present
// a remembered variant instead of running its routine. `none` for every
// other subtree mark.
enum class StateOnlyMark : std::uint8_t {
    none,
    activity,
    enablement,
};

// The settlement a touch owes, kept per slot until the next settle (M0.2):
// SurfaceRoot::settle_dirty does at the settle what mark_dirty once did at
// the write. Touches between two settles merge: the kinds unite and each
// piece of work is owed once.
struct GUI_FORMS_API PendingTouch final {
    // The kinds to add to every ancestor's subtree flags.
    Dirty requested{Dirty::none};
    // Whether the layout ancestors are marked (SurfaceRoot::
    // mark_layout_ancestors) and suspended ancestors note a request.
    bool marks_layout_ancestors{};
    // Whether the control's paint bounds, as they are at the settle, are
    // added to the damage.
    bool damages_bounds{};
    // The kinds the control and every descendant are marked with at the
    // settle (SurfaceRoot::mark_subtree_dirty), with the subtree's damage.
    Dirty subtree{Dirty::none};
    // Whether that subtree mark changes only published states (stage C,
    // 2.6). Touches merge to `none` unless every subtree mark merged was
    // states-only; enablement wins over activity. Ignored without `subtree`.
    StateOnlyMark subtree_states_only{StateOnlyMark::none};
    // A state mark is owed (Control::invalidate_states, the framework's
    // hover, focus and focus cue changes): decided at the settle
    // (SurfaceRoot::settle_states). Touches merge by or.
    bool states{};
};

// The segment of one surface root: one slot per indexed record, the
// per-kind pending bitsets, the scheduling marks and each slot's resize
// registration. It
// observes its records (each control owns its own): a slot is released
// before its control leaves the surface, so a live slot's pointer is valid.
// Used only on the surface root's thread.
class GUI_FORMS_API Segment final {
public:
    // Destroys an object of its maker's type; never throws.
    using ObjectDestroy = void (*)(void* object) noexcept;
    // One owned object of a type the segment does not know: only its maker
    // reads it, converting the pointer back (static_cast from void*).
    using SlotObject = std::unique_ptr<void, ObjectDestroy>;

    // A segment of no surface, for tests of the index alone.
    Segment() noexcept = default;
    // The segment of `owner`, which outlives it (the root holds it as a
    // member).
    explicit Segment(SegmentOwner& owner) noexcept : owner_(&owner) {}
    Segment(const Segment&) = delete;
    Segment& operator=(const Segment&) = delete;
    Segment(Segment&&) = delete;
    Segment& operator=(Segment&&) = delete;
    ~Segment() = default;

    // The header: the surface's facts, held once for every record the
    // segment indexes.
    // The surface that owns this segment; null for a segment of no surface.
    [[nodiscard]] SegmentOwner* owner() const noexcept { return owner_; }
    // The surface's style generation: how many style changes the surface
    // has seen (a control's classes, inline style, look or theme changing,
    // a control moving in the tree, the resolver starting its rows again).
    // What the resolver keeps for a place in the tree stands while the
    // generation does. Never zero.
    [[nodiscard]] std::uint64_t style_generation() const noexcept { return style_generation_; }
    // Advances the style generation. Const: the resolver advances it from
    // const resolution calls, and a control through its link.
    void advance_style_generation() const noexcept { ++style_generation_; }
    // The surface's facts (SurfaceFacts); the owner writes them.
    [[nodiscard]] const SurfaceFacts& surface_facts() const noexcept { return facts_; }
    [[nodiscard]] SurfaceFacts& writable_surface_facts() noexcept { return facts_; }
    // How the owner composes the facts a presentation write changes: pure,
    // no handler runs.
    using ComposeFacts = void (*)(const void* owner) noexcept;
    // While a presentation write waits for its composition, the owner
    // records how to compose it (itself, opaque, and its function), and
    // clears the record as it composes. A reader of the facts composes
    // first (compose_owed_facts, from Control's surface_facts), so no
    // reader sees the settings or the media from before the write.
    void owe_facts(const void* const owner, const ComposeFacts compose) noexcept {
        owed_owner_ = owner;
        owed_compose_ = compose;
    }
    void clear_owed_facts() noexcept {
        owed_owner_ = nullptr;
        owed_compose_ = nullptr;
    }
    // Runs the recorded composition when one is owed.
    void compose_owed_facts() const noexcept {
        if (owed_compose_ != nullptr) {
            owed_compose_(owed_owner_);
        }
    }
    // What part painting reaches of the owner while it records (stage C,
    // 2.7; gui_forms/engine/recording/recording_services.hpp): set by the
    // owner once, null for a segment of no surface.
    [[nodiscard]] RecordingServices* recording_services() const noexcept { return recording_services_; }
    void set_recording_services(RecordingServices* services) noexcept { recording_services_ = services; }

    // Gives `record`, whose control has runtime identity `runtime_id`
    // (RuntimeId::value), a slot: a released one first (most recently
    // released first), else a new one at the end. The slot's bits are
    // clear. std::length_error when every index is taken; a failure leaves
    // the segment as it was.
    [[nodiscard]] Slot assign(Record& record, std::uint64_t runtime_id);
    // Clears the slot's bits and registration, advances its generation and
    // keeps it for reuse. A slot that is not live changes nothing.
    void release(Slot slot) noexcept;
    // The record holding `slot`, or null when the slot was released since.
    [[nodiscard]] Record* record_at(Slot slot) const noexcept;
    // The live record whose control has runtime identity `runtime_id`, or
    // null when none holds a slot (audit N79: a semantic action finds its
    // control without walking the tree).
    [[nodiscard]] Record* record_with_runtime_id(std::uint64_t runtime_id) const noexcept;
    // The runtime identity a live slot was assigned with; zero for others
    // (no control has runtime identity zero).
    [[nodiscard]] std::uint64_t runtime_id_at(Slot slot) const noexcept;
    // Sets, for a live slot, the bit of every kind `dirty` reaches (and the
    // subtree bit when `owed.subtree` is not empty), and merges `owed` into
    // the slot's pending touch.
    void touch(Slot slot, Dirty dirty, PendingTouch owed) noexcept;
    // Returns the pending touch of a live index and clears it (the bits
    // stay; take() clears them). A released index answers an empty touch.
    [[nodiscard]] PendingTouch take_touch(std::uint32_t index) noexcept;
    // Whether any kind has a bit set.
    [[nodiscard]] bool any_pending() const noexcept;
    // The pending touch of a live slot, unchanged (an empty one for others).
    [[nodiscard]] PendingTouch pending_touch(Slot slot) const noexcept;
    // Clears a live slot's bits and pending touch: its work is covered by
    // an enclosing subtree mark.
    void forget(Slot slot) noexcept;
    [[nodiscard]] bool pending(DirtyKind kind) const noexcept;
    [[nodiscard]] bool pending(Slot slot, DirtyKind kind) const noexcept;
    // Appends the indices pending `kind` (see DirtyBitset::take) and clears
    // them.
    std::size_t take(DirtyKind kind, std::vector<std::uint32_t>& indices);
    // The same into a batch list's incoming buffer. Throws std::bad_alloc,
    // with the bits and the list as they were, when the list cannot hold
    // them.
    std::size_t take(DirtyKind kind, stxlib::detail::BatchList<std::uint32_t>& indices);
    // The record at a live index, as take() reports them; null for a
    // released one.
    [[nodiscard]] Record* record_at_index(std::uint32_t index) const noexcept;

    // A live slot's scheduling marks: set, reset and read one; a slot that
    // is not live changes nothing and reads unmarked. A released slot's
    // marks are reset, so no mark survives the control's detach.
    void set_mark(Slot slot, SlotMark mark) noexcept;
    void reset_mark(Slot slot, SlotMark mark) noexcept;
    [[nodiscard]] bool marked(Slot slot, SlotMark mark) const noexcept;
    // Resets `mark` for every slot; the capacity stays.
    void clear_marks(SlotMark mark) noexcept;

    // A live slot's description (DescribeState); a slot that is not live
    // changes nothing and reads current. The transitions:
    // - owe_description: this frame, owed; the next frame, next unless
    //   already owed.
    // - defer_description: deferred (the engines found it not shown).
    // - reveal_description: a deferred slot owed again, at `timing`;
    //   returns whether it was deferred.
    // - description_made: a description was made from an owed or deferred
    //   state (not from next, which a routine of that description asked
    //   for).
    void owe_description(Slot slot, DescribeTiming timing) noexcept;
    void defer_description(Slot slot) noexcept;
    bool reveal_description(Slot slot, DescribeTiming timing) noexcept;
    void description_made(Slot slot) noexcept;
    [[nodiscard]] DescribeState describe_state(Slot slot) const noexcept;
    // Whether any slot is in `state` (not current); one test.
    [[nodiscard]] bool descriptions_pending(DescribeState state) const noexcept;
    // Appends the indices in `state`, in slot order, and returns them to
    // current (DirtyBitset::take).
    std::size_t take_descriptions(DescribeState state, std::vector<std::uint32_t>& indices);

    // A live slot's presentation (PresentRequest): owe_presentation owes
    // the stronger of the slot's kind and `request`; drop_presentation owes
    // none. A slot that is not live changes nothing and reads none.
    void owe_presentation(Slot slot, PresentRequest request) noexcept;
    void drop_presentation(Slot slot) noexcept;
    [[nodiscard]] PresentRequest presentation(Slot slot) const noexcept;
    [[nodiscard]] bool presentations_pending() const noexcept;
    // Appends the owed indices, in slot order, and each one's kind, and
    // owes none for them.
    std::size_t take_presentations(std::vector<std::uint32_t>& indices, std::vector<PresentRequest>& kinds);

    // What the control's parts are made of changed (Dirty::style): owed at
    // the settle of a style mark and at attach; taken by the resolve engine.
    void owe_resolve(Slot slot) noexcept;
    [[nodiscard]] bool resolve_owed(Slot slot) const noexcept;
    [[nodiscard]] bool resolves_pending() const noexcept;
    std::size_t take_resolves(std::vector<std::uint32_t>& indices);
    // A live slot's shown bits (ShownBit); a slot that is not live changes
    // nothing and reads unset.
    void set_shown_bit(Slot slot, ShownBit bit, bool value) noexcept;
    [[nodiscard]] bool shown_bit(Slot slot, ShownBit bit) const noexcept;

    // What the presenter keeps for a live slot (stage C, 2.7; src/core/
    // tracker/presenter/presenter_records.hpp), held sparsely: only slots
    // whose presenter kept something have one. Null for the others and for
    // a slot that is not live. The slot's release destroys it.
    [[nodiscard]] void* presenter_object(Slot slot) const noexcept;
    // Gives a live slot its presenter object, destroying the one it held;
    // a slot that is not live destroys `object` and keeps nothing. Throws
    // std::bad_alloc (with `object` destroyed and the slot as it was) when
    // there is no room for the entry.
    void adopt_presenter_object(Slot slot, SlotObject object);

    // The resize registration of a live slot (ResizeAxes::none for others).
    [[nodiscard]] ResizeAxes resize_response(Slot slot) const noexcept;
    void set_resize_response(Slot slot, ResizeAxes axes) noexcept;

    // Slots in use, and slots ever made (live plus released).
    [[nodiscard]] std::size_t live_count() const noexcept { return live_; }
    [[nodiscard]] std::size_t slot_count() const noexcept { return records_.size(); }

private:
    [[nodiscard]] bool live(Slot slot) const noexcept;
    void refresh_pending_kinds() noexcept;
    // The only writers of describe_ and present_, with their indices.
    void set_describe(std::uint32_t index, DescribeState state) noexcept;
    void set_present(std::uint32_t index, PresentRequest request) noexcept;

    // The surface that owns this segment (observed; it owns the segment).
    SegmentOwner* owner_{};
    // The style generation (style_generation); mutable for the reason at
    // advance_style_generation. 2^64 advances do not occur.
    mutable std::uint64_t style_generation_{1U};
    SurfaceFacts facts_{};
    // The owed composition (owe_facts): the owner, observed (it owns the
    // segment), and its function; both null when none is owed.
    const void* owed_owner_{};
    ComposeFacts owed_compose_{};
    // The owner's presenting services (observed; the owner outlives the
    // segment).
    RecordingServices* recording_services_{};
    // By index: the record (null while released), its current generation,
    // the runtime identity it was assigned with, its resize registration
    // and its pending touch. The five have slot_count() elements.
    std::vector<Record*> records_{};
    std::vector<std::uint32_t> generations_{};
    std::vector<std::uint64_t> runtime_ids_{};
    std::vector<ResizeAxes> responses_{};
    std::vector<PendingTouch> touches_{};
    // Released indices, reused last in, first out.
    std::vector<std::uint32_t> free_{};
    std::array<DirtyBitset, dirty_kind_count> pending_{};
    // One summary bit per kind: bit k is set exactly when pending_[k] has a
    // bit set, so the idle settle check (any_pending) is one load. Kept by
    // touch (sets), take (clears the kind it empties) and release and
    // forget (recomputed, refresh_pending_kinds).
    std::uint8_t pending_kinds_{};
    std::array<DirtyBitset, slot_mark_count> marks_{};
    // Per slot: its description and its presentation, one value each; and
    // the index the engines walk, one bitset per value other than the rest
    // (owed, deferred, next; owed presentations), each bit set exactly when
    // the slot holds that value. Written only by set_describe and
    // set_present.
    std::vector<DescribeState> describe_{};
    std::vector<PresentRequest> present_{};
    std::array<DirtyBitset, 3> describe_index_{};
    DirtyBitset present_index_{};
    DirtyBitset resolve_owed_{};
    std::array<DirtyBitset, shown_bit_count> shown_bits_{};
    // Live index to its presenter object (presenter_object); an entry only
    // for a slot whose presenter kept something, erased at release.
    std::unordered_map<std::uint32_t, SlotObject> presenter_objects_{};
    // Runtime identity to live index; an entry per live slot, made at
    // assign and erased at release.
    std::unordered_map<std::uint64_t, std::uint32_t> runtime_indices_{};
    std::size_t live_{};
};

// The kinds `dirty` reaches. Every Dirty bit reaches one: a touch that
// reached none would never be settled.
[[nodiscard]] GUI_FORMS_API bool dirty_reaches(Dirty dirty, DirtyKind kind) noexcept;

} // namespace gui_forms::detail::tracker

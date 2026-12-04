#pragma once

// A control's retained specification (structure refactor stage B, 2.3): what
// its paint routines wrote in the specification pass, in paint order, kept in
// the control's tracker record (the parts section, tracker::parts_slot) until
// its next specification replaces it.
//
// Entries, in order (SpecifiedEntry):
// - part: a PartPaint as the routine gave it to paint_part, with its borrowed
//   memory made owned: its text, its key's part and item names and its
//   control type are copied into the block's text arena, and its generator
//   inputs into the entry; shared handles (rasters, live surfaces, light
//   planes) are shared; the light-plane composite is the presenter's, kept
//   in the subject's record (stage C, 2.7), so an entry holds no pointer
//   into a control. The subject is the control the part was painted
//   for, by its slot in the segment: the recording control itself, or one
//   painted on its behalf.
// - cover: a rectangle the routine declared opaque (Control::
//   report_opaque_cover), at its place.
// Between and around them lie the commands the routine drew itself, in the
// block's own command list: an entry's `command_index` is how many of those
// commands were recorded before it, so the run before entry k is
// [entry k-1's index, entry k's index).
//
// Storage: the entry array, the text arena and the command list keep their
// capacity from one specification to the next, so that a specification of a
// size seen before allocates nothing for them (the commands' own payloads,
// text strings and shared handles, allocate as a recording's do).
//
// Bound: at most maximum_entries entries. Past it append_part refuses, and
// the caller paints the part at once into the commands (the immediate path),
// so a routine is never run twice; the block notes it (painted_at_once).
//
// Owner: the control's record, through its parts slot. Writer: the surface
// root, during the control's specification run (begin, the appends, then
// finish). Reader: the surface root, presenting. One thread: the root's.

#include "gui_forms/engine/part_generator/part_generator.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"
#include "gui_forms/tracker/record/record.hpp"
#include "gui_forms/tracker/segment/segment.hpp"
#include "../../display/command/display_command.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

namespace gui_forms::detail::tracker {

// A run of the block's text arena: where a copied view starts and how long
// it is. Offsets, not pointers: the arena may grow while entries are added.
struct ArenaText final {
    std::size_t offset{};
    std::size_t length{};
};

// part: a part painted through paint_part; cover: a rectangle declared
// opaque; piece (stage C, 2.9): a list row's item piece, replayed at its
// origin from the block's piece table.
enum class SpecifiedKind : std::uint8_t { part, cover, piece };

struct SpecifiedEntry final {
    SpecifiedKind kind{SpecifiedKind::part};
    // How many of the block's commands were recorded before this entry.
    std::size_t command_index{};
    // part: the PartPaint with every view and the generator pointer cleared
    // (SpecifiedParts::part_at restores them); cover: `part.bounds` is the
    // rectangle, in the recording control's coordinates.
    PartPaint part{};
    Slot subject{};
    ArenaText text{};
    ArenaText key_part{};
    ArenaText key_item{};
    ArenaText control_type{};
    bool has_generator{};
    PartGeneratorInputs generator{};
    // piece: its index in the block's piece table and the origin it is
    // replayed at, in the recording control's coordinates.
    std::uint32_t piece{};
    Point piece_origin{};
    // The state chain in force where the entry was stored (K-1b, in the
    // block's chain table; folded form only): its part is presented, its
    // cover marked and its piece replayed under it.
    std::uint32_t state_chain{no_state_link};
};

class SpecifiedParts final {
public:
    static constexpr std::size_t maximum_entries = 16384U;
    // Remembered variants (stage B, 2.6): specifications kept under the
    // framework states they were written in, for a type that follows them.
    // Stage C, 2.6: eight, the least recently current dropped first.
    static constexpr std::size_t maximum_variants = 8U;

    SpecifiedParts() = default;
    // Held by address in its record's slot and by its variants: never
    // copied or moved (all five special members named: the special-members
    // gate).
    SpecifiedParts(const SpecifiedParts&) = delete;
    SpecifiedParts& operator=(const SpecifiedParts&) = delete;
    SpecifiedParts(SpecifiedParts&&) = delete;
    SpecifiedParts& operator=(SpecifiedParts&&) = delete;
    ~SpecifiedParts() = default;

    // Starts a specification: the entries, the arena and the commands are
    // cleared (their capacity kept) and the notes reset.
    void begin() noexcept;
    // Appends a part entry copied from `part`, painted for the control at
    // `subject`, after `command_index` commands. False, changing nothing but
    // the painted_at_once note, when the block holds maximum_entries.
    // Throws std::bad_alloc only while the storage grows; a failure leaves
    // the entries before it.
    [[nodiscard]] bool append_part(const PartPaint& part, Slot subject, std::size_t command_index);
    // Appends a cover of `rect`; false past the bound, as append_part.
    [[nodiscard]] bool append_cover(Rect rect, std::size_t command_index);
    // The state chain the last entry appended was stored under (K-1b).
    void note_last_entry_state(const std::uint32_t chain) noexcept {
        if (entries_.empty()) return;
        entries_.back().state_chain = chain;
    }

    [[nodiscard]] std::size_t entry_count() const noexcept { return entries_.size(); }
    [[nodiscard]] const SpecifiedEntry& entry(std::size_t index) const noexcept { return entries_[index]; }
    // Entry `index`'s part with its views pointing into this block's arena
    // and its generator into the entry: valid until the next begin or append.
    // Its text is lent through lend_paint_text, so the caller opens a paint
    // scope around its use in the checked build.
    [[nodiscard]] PartPaint part_at(std::size_t index) const;
    [[nodiscard]] std::size_t part_count() const noexcept { return part_count_; }

    // The commands the routine drew itself, the specifying recorder's list
    // (RecordingPainter::adopt_commands, release_commands): lent to it for
    // the run and given back at its end, so its capacity is reused.
    [[nodiscard]] DisplayCommandList& commands() noexcept { return commands_; }
    [[nodiscard]] const DisplayCommandList& commands() const noexcept { return commands_; }
    // Their state chains (K-1b), lent with them.
    [[nodiscard]] DisplayStateLinks& links() noexcept { return links_; }
    [[nodiscard]] const DisplayStateLinks& links() const noexcept { return links_; }
    // The form the commands were recorded in (K-1b, DisplayChunk::folded),
    // noted by the run (RecordingPainter::folding).
    void note_folded(const bool folded) noexcept { folded_ = folded; }
    [[nodiscard]] bool folded() const noexcept { return folded_; }

    // Notes the specification run makes: whether any engine part was painted
    // at once (the overflow tail, a painter that wraps the specifying one, an
    // effect instance), whose transitions an entry cannot advance; whether
    // the commands hold materials kept as calls (RecordingPainter's
    // specifying mode), which only a replay as calls bakes; and whether the
    // block holds a finished specification at all.
    void note_painted_at_once() noexcept { painted_at_once_ = true; }
    [[nodiscard]] bool painted_at_once() const noexcept { return painted_at_once_; }
    void note_deferred_materials() noexcept { deferred_materials_ = true; }
    [[nodiscard]] bool deferred_materials() const noexcept { return deferred_materials_; }
    void finish() noexcept { specified_ = true; }
    void forget() noexcept;
    [[nodiscard]] bool specified() const noexcept { return specified_; }

    // --- Following (stage B, 2.6; stage C, 2.6). A framework key is five
    // bits: pointer over (1), focused (2), focus cue visible (4), effectively
    // enabled (8), window active (16). A variant is found by its framework
    // key and the whole published state set it was written under.
    // What the current specification was written under: its framework key
    // and the published states sampled for it.
    void set_written_under(std::uint8_t framework_key, AnatomyStateSet states) noexcept;
    [[nodiscard]] std::uint8_t framework_key() const noexcept { return framework_key_; }
    [[nodiscard]] AnatomyStateSet written_states() const noexcept { return written_states_; }
    // The control's paint-mark count (tracker::StyleMarks::paint_marks) the
    // block has accounted for: after its last specification, or after the
    // paint mark of a framework change it followed. A specification that
    // finds the count moved past it was asked for by some other mark, and
    // drops every variant.
    void note_marks_seen(std::uint64_t marks) noexcept { marks_seen_ = marks; }
    [[nodiscard]] std::uint64_t marks_seen() const noexcept { return marks_seen_; }
    // The paint mark a state mark's decision made (the count went from
    // `before` to `after` for it alone): accounted for only while the block
    // has asked to be remembered and had accounted for every mark before
    // it, so that no other mark (a structural or a style mark applied at the
    // same settle, a mark written before it) is ever taken for the followed
    // change's.
    void account_state_paint_mark(std::uint64_t before, std::uint64_t after) noexcept {
        if (remember_pending_ && marks_seen_ == before) marks_seen_ = after;
    }
    // The index of the variant written under `framework_key` and `states`,
    // or maximum_variants for none.
    [[nodiscard]] std::size_t find_variant(std::uint8_t framework_key, AnatomyStateSet states) const noexcept;
    // Makes variant `index` current and keeps the current specification as
    // that variant (the two exchange contents, keys and samples); the
    // variant becomes the most recently current.
    void make_variant_current(std::size_t index) noexcept;
    // Keeps the current specification as a variant (in the slot with its
    // key, else an empty one, else the least recently current, never
    // `spared`), leaving the current one empty for the specification that
    // follows. std::bad_alloc only for a variant's first allocation, which
    // then keeps nothing.
    void remember_current(std::size_t spared);
    void drop_variants() noexcept;
    [[nodiscard]] const SpecifiedParts* variant(std::size_t index) const noexcept;
    // Whether the next specification is one a followed framework change
    // asked for, so that the current one is kept as a variant first. Under
    // published checking that specification is compared with the variant
    // held under what it is written under (SurfaceRoot::
    // specify_display_chunk), whatever the states were when it was asked.
    void request_remembering() noexcept { remember_pending_ = true; }
    [[nodiscard]] bool remembering_requested() const noexcept { return remember_pending_; }
    void clear_remembering() noexcept { remember_pending_ = false; }
    // --- Item pieces (stage C, 2.9). A list's routine opens a PartItemScope
    // around each row; what it specifies inside is the row's piece, a block
    // of its own in this block's piece table, and this block holds a piece
    // entry at the place the scope opened. The table lives across
    // specifications: a specification marks its pieces used, and at its
    // finish the unused ones are released (their storage kept for reuse).
    static constexpr std::uint32_t no_piece = std::numeric_limits<std::uint32_t>::max();
    // Appends a piece entry for table entry `piece` at `origin`, after
    // `command_index` commands; false past the bound, as append_part.
    [[nodiscard]] bool append_piece(std::uint32_t piece, Point origin, std::size_t command_index);
    // Piece entries in the current specification.
    [[nodiscard]] std::size_t piece_entries() const noexcept { return piece_entries_; }
    // A specification of the block starts or finishes (the table's
    // bookkeeping; begin() and finish() of the block's contents stay apart,
    // so that a variant or a piece never touches the table).
    void begin_pieces() noexcept;
    void finish_pieces() noexcept;
    // The unused piece written under `identity`, or no_piece.
    [[nodiscard]] std::uint32_t find_piece(const PartItemIdentity& identity) const noexcept;
    // The piece to write for `identity`: its unused one, else a released
    // one, else a new one (std::bad_alloc for a new one's first storage). It
    // is marked used; its content is begun by the caller.
    [[nodiscard]] std::uint32_t claim_piece(const PartItemIdentity& identity);
    // A kept piece, reused unchanged at a new origin, is marked used.
    void use_piece(std::uint32_t piece) noexcept;
    [[nodiscard]] SpecifiedParts& piece_content(std::uint32_t piece) noexcept { return *pieces_[piece].content; }
    [[nodiscard]] const SpecifiedParts& piece_content(std::uint32_t piece) const noexcept {
        return *pieces_[piece].content;
    }
    // Where a piece was specified (the row's origin then), its row's extent,
    // and whether it was specified clipped (a row not wholly inside the
    // clips in force), which is never kept. A row is kept only at the same
    // extent.
    void place_piece(std::uint32_t piece, Point origin, Size extent, bool clip_dependent) noexcept;
    [[nodiscard]] Size piece_extent(std::uint32_t piece) const noexcept { return pieces_[piece].extent; }
    [[nodiscard]] Point piece_specified_origin(std::uint32_t piece) const noexcept {
        return pieces_[piece].specified_origin;
    }
    [[nodiscard]] bool piece_clip_dependent(std::uint32_t piece) const noexcept {
        return pieces_[piece].clip_dependent;
    }
    // Keeping rows (stage C, 2.9): allowed only in the specification an
    // "items moved" mark asked for (Control::mark_items_moved) and no other
    // paint mark: `marks` is the control's paint-mark count after that
    // mark, and a specification keeps rows only while the count is still it.
    void allow_keeping(std::uint64_t marks) noexcept {
        keeping_marks_ = marks;
        keeping_requested_ = true;
    }
    [[nodiscard]] bool keeping_allowed(std::uint64_t marks) const noexcept {
        return keeping_requested_ && keeping_marks_ == marks;
    }
    void clear_keeping() noexcept { keeping_requested_ = false; }
    // Localized paint marks since the last specification began, the bands
    // a scroll copy exposed excepted: any of them, before or after the items
    // moved, means some part's look changed, so no row is kept and no
    // variant survives.
    // `local` is the mark's rectangle in the control's coordinates; the
    // union of them since the last specification is kept (localized_area).
    void note_localized_mark(const Rect local) noexcept {
        localized_area_ = localized_marks_ ? Rect::united(localized_area_, local) : local;
        localized_marks_ = true;
    }
    [[nodiscard]] bool localized_marked() const noexcept { return localized_marks_; }
    [[nodiscard]] Rect localized_area() const noexcept { return localized_area_; }
    // Whether a scroll copy moved the control's pixels since its last
    // specification (Control::scroll_content): its items-moved mark then
    // damages nothing, the copy's bands being damaged already.
    void note_scroll_copied() noexcept { scroll_copied_ = true; }
    [[nodiscard]] bool scroll_copied() const noexcept { return scroll_copied_; }
    // Whether the control's last description drew a stale prepared text
    // (E-3 fix): written after each description, read by the next.
    void note_prepared_text_stale(const bool stale) noexcept { prepared_text_stale_ = stale; }
    [[nodiscard]] bool prepared_text_stale() const noexcept { return prepared_text_stale_; }
    // Read and cleared at the start of each specification of the control.
    void clear_marks_since() noexcept {
        localized_marks_ = false;
        localized_area_ = Rect{};
        scroll_copied_ = false;
    }

    // Whether `other` holds the same entries and commands as this block:
    // the checked build's one compare of specifications (a variant made
    // current against the routine run again). Command payloads are compared
    // by their values, rasters and shared handles by identity.
    [[nodiscard]] bool same_specification(const SpecifiedParts& other) const noexcept;

private:
    [[nodiscard]] ArenaText copy_text(std::string_view text);
    [[nodiscard]] std::string_view arena_view(ArenaText text) const noexcept;

    // Exchanges every specified content (entries, arena, commands, counts,
    // notes, key and sample) with `other`; variants stay where they are.
    void swap_contents(SpecifiedParts& other) noexcept;

    struct Piece final {
        PartItemIdentity identity{};
        Point specified_origin{};
        Size extent{};
        bool clip_dependent{};
        bool used{};
        bool live{};
        std::unique_ptr<SpecifiedParts> content{};
    };

    struct RememberedVariant final {
        std::unique_ptr<SpecifiedParts> parts{};
        bool held{};
        std::uint64_t recency{};
    };

    std::vector<SpecifiedEntry> entries_{};
    // Every copied view's characters, back to back.
    std::vector<char> arena_{};
    DisplayCommandList commands_{};
    DisplayStateLinks links_{};
    bool folded_{true};
    std::size_t part_count_{};
    bool painted_at_once_{};
    bool deferred_materials_{};
    bool specified_{};
    std::uint8_t framework_key_{};
    AnatomyStateSet written_states_{};
    std::uint64_t marks_seen_{};
    bool remember_pending_{};
    std::array<RememberedVariant, maximum_variants> variants_{};
    std::uint64_t variant_clock_{};
    std::size_t piece_entries_{};
    std::vector<Piece> pieces_{};
    std::uint64_t keeping_marks_{};
    bool keeping_requested_{};
    bool localized_marks_{};
    Rect localized_area_{};
    bool prepared_text_stale_{};
    bool scroll_copied_{};
};

// The control's block, or null before its first specification.
[[nodiscard]] SpecifiedParts* specified_parts_of(const Record& record) noexcept;
// The control's block, made on first use (std::bad_alloc when it cannot be).
[[nodiscard]] SpecifiedParts& ensure_specified_parts(const Record& record);

} // namespace gui_forms::detail::tracker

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
//   planes) are shared; light_planes.raster stays a raw pointer into the
//   control (the control keeps that raster while its record keeps the entry;
//   stage C revisits it). The subject is the control the part was painted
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

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace gui_forms::detail::tracker {

// A run of the block's text arena: where a copied view starts and how long
// it is. Offsets, not pointers: the arena may grow while entries are added.
struct ArenaText final {
    std::size_t offset{};
    std::size_t length{};
};

enum class SpecifiedKind : std::uint8_t { part, cover };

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
};

class SpecifiedParts final {
public:
    static constexpr std::size_t maximum_entries = 16384U;

    SpecifiedParts() = default;
    SpecifiedParts(const SpecifiedParts&) = delete;
    SpecifiedParts& operator=(const SpecifiedParts&) = delete;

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

private:
    [[nodiscard]] ArenaText copy_text(std::string_view text);
    [[nodiscard]] std::string_view arena_view(ArenaText text) const noexcept;

    std::vector<SpecifiedEntry> entries_{};
    // Every copied view's characters, back to back.
    std::vector<char> arena_{};
    DisplayCommandList commands_{};
    std::size_t part_count_{};
    bool painted_at_once_{};
    bool deferred_materials_{};
    bool specified_{};
};

// The control's block, or null before its first specification.
[[nodiscard]] SpecifiedParts* specified_parts_of(const Record& record) noexcept;
// The control's block, made on first use (std::bad_alloc when it cannot be).
[[nodiscard]] SpecifiedParts& ensure_specified_parts(const Record& record);

} // namespace gui_forms::detail::tracker

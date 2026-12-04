#pragma once

#include "../chunk/display_chunk.hpp"

#include <array>
#include <span>
#include <cstddef>
#include <cstdint>

namespace gui_forms::detail {

// Whether `operation` opens a scope (begin_group, begin_transform, a shaped
// clip) or closes one (end_group, end_transform, end_clip), in the folded
// form (DisplayCommand, K-1).
[[nodiscard]] bool display_scope_begin(DisplayOperation operation) noexcept;
[[nodiscard]] bool display_scope_end(DisplayOperation operation) noexcept;

// The deepest scopes one folded replay follows; the recorder refuses a
// recording that opens more (RecordingPainter::begin_group and the clips).
inline constexpr std::size_t maximum_folded_scope_depth = 64U;

// The replay of the folded form's state (K-1b): brings `target` to each
// command's state chain (DisplayStateLink), issuing the chain's original
// calls, and opens and closes its scopes. `Target` has save(), restore(),
// translate(Point) and clip_rect(Rect): a Painter, or the blend study's
// walk. Per scope level it keeps the level's base chain (what the painter
// had in force when the level opened), the chain applied on top of it,
// whether that chain's clips were left out, and whether a save of its own
// is open. For a command:
// - nothing when its chain and its clip_cannot_cut bit equal what is
//   applied, or when both leave the clips out and the two chains'
//   translates are equal, argument for argument;
// - when the applied chain is a prefix of the command's and the bits are
//   equal, the calls of the command's chain past it (a save first if none
//   is open);
// - else restore its save, save, and the calls of the command's chain past
//   the base, in order: every translate with its recorded argument, every
//   clip_rect with its recorded rectangle unless the command's bit says no
//   clip of its chain can cut it.
// The painter thus receives the translate arguments it received unfolded,
// in their order, so its matrix is bit for bit the same, and every clip it
// receives has its recorded rectangle under that matrix. A scope's begin is
// brought to its chain with every clip; the caller then draws the begin
// (begin_group, begin_transform, or save and the shaped clip); its end
// closes the level's save and the scope. finish() closes everything it
// opened. Owner: the caller, one per replay of a command list, never shared.
template <typename Target>
class FoldedReplay final {
public:
    FoldedReplay(Target& target, const DisplayStateLinks& links) noexcept : target_(target), links_(links) {
        levels_[0] = Level{};
    }
    FoldedReplay(const FoldedReplay&) = delete;
    FoldedReplay& operator=(const FoldedReplay&) = delete;
    FoldedReplay(FoldedReplay&&) = delete;
    FoldedReplay& operator=(FoldedReplay&&) = delete;
    ~FoldedReplay() = default;

    // Brings the painter to the state a drawing command is drawn in.
    void state_for(const DisplayCommand& command) { apply(command.state_chain, command.clip_cannot_cut); }
    // Brings the painter to a scope's begin chain with every clip and
    // opens its level; `content` for a transform, whose commands' chains
    // start empty in its content coordinates; `extra_restore` for a shaped
    // clip, whose save the caller makes (save_for_shaped_clip).
    void open_scope(const DisplayCommand& command, const bool content, const bool extra_restore) {
        apply(command.state_chain, false);
        if (depth_ + 1U >= levels_.size()) return;
        ++depth_;
        Level& level = levels_[depth_];
        level = Level{};
        level.base = content ? no_state_link : command.state_chain;
        level.applied = level.base;
        level.extra_restore = extra_restore;
    }
    // Closes the innermost level: its save, then a shaped clip's own.
    void close_scope() {
        if (depth_ == 0U) return;
        Level& level = levels_[depth_];
        if (level.saved) issue_restore();
        if (level.extra_restore) issue_restore();
        --depth_;
    }
    // Closes every level and the top level's save.
    void finish() {
        while (depth_ > 0U) close_scope();
        if (levels_[0].saved) {
            issue_restore();
            levels_[0] = Level{};
        }
    }
    // The state calls issued so far (save, restore, translate, clip_rect).
    [[nodiscard]] std::uint64_t state_calls() const noexcept { return state_calls_; }
    // For the caller that opens a shaped clip: the save under it, counted.
    void save_for_shaped_clip() {
        target_.save();
        ++state_calls_;
    }

private:
    struct Level final {
        std::uint32_t base{no_state_link};
        std::uint32_t applied{no_state_link};
        bool omitted{};
        bool saved{};
        bool extra_restore{};
    };
    [[nodiscard]] std::uint32_t depth_of(const std::uint32_t link) const noexcept {
        return link == no_state_link || link >= links_.size() ? 0U : links_[link].depth;
    }
    // Whether `chain` extends `prefix` (or equals it).
    [[nodiscard]] bool extends(std::uint32_t chain, const std::uint32_t prefix) const noexcept {
        const std::uint32_t floor = depth_of(prefix);
        while (chain != no_state_link && chain < links_.size() && links_[chain].depth > floor) {
            chain = links_[chain].parent;
        }
        return chain == prefix;
    }
    // The first translate link at or above `link`.
    [[nodiscard]] std::uint32_t translate_at(const std::uint32_t link) const noexcept {
        if (link == no_state_link || link >= links_.size()) return no_state_link;
        return links_[link].is_clip ? links_[link].translate_parent : link;
    }
    // Whether two chains' translates are equal, argument for argument.
    [[nodiscard]] bool same_translates(const std::uint32_t first, const std::uint32_t second) const noexcept {
        std::uint32_t a = translate_at(first);
        std::uint32_t b = translate_at(second);
        while (a != no_state_link && b != no_state_link) {
            if (a != b && !(links_[a].offset == links_[b].offset)) return false;
            if (a == b) return true;
            a = links_[a].translate_parent;
            b = links_[b].translate_parent;
        }
        return a == b;
    }
    void issue_restore() {
        target_.restore();
        ++state_calls_;
    }
    // One link's call.
    void issue_link(const DisplayStateLink& link, const bool omit) {
        if (!link.is_clip) {
            target_.translate(link.offset);
            ++state_calls_;
        } else if (!omit) {
            target_.clip_rect(link.rect);
            ++state_calls_;
        }
    }
    // The calls of `chain` past `prefix` (which it extends), root first.
    void issue(const std::uint32_t prefix, const std::uint32_t chain, const bool omit) {
        std::array<std::uint32_t, 64> path{};
        std::size_t count = 0U;
        std::uint32_t link = chain;
        const std::uint32_t floor = depth_of(prefix);
        while (link != no_state_link && link < links_.size() && links_[link].depth > floor && count < path.size()) {
            path[count] = link;
            ++count;
            link = links_[link].parent;
        }
        const bool whole = link == prefix || link == no_state_link || link >= links_.size() ||
                           links_[link].depth <= floor;
        if (whole) {
            for (std::size_t index = count; index > 0U; --index) issue_link(links_[path[index - 1U]], omit);
            return;
        }
        // A chain deeper than the path holds: each depth found from the
        // leaf in turn (rare: more than 64 calls in force).
        const std::uint32_t top = depth_of(chain);
        for (std::uint32_t depth = floor + 1U; depth <= top; ++depth) {
            std::uint32_t at = chain;
            while (links_[at].depth > depth) at = links_[at].parent;
            issue_link(links_[at], omit);
        }
    }
    void apply(const std::uint32_t chain, const bool omit) {
        Level& level = levels_[depth_];
        if (chain == level.applied && omit == level.omitted) return;
        if (omit && level.omitted && same_translates(chain, level.applied)) return;
        if (omit == level.omitted && extends(chain, level.applied)) {
            if (!level.saved) {
                target_.save();
                ++state_calls_;
                level.saved = true;
            }
            issue(level.applied, chain, omit);
            level.applied = chain;
            return;
        }
        if (level.saved) {
            issue_restore();
            level.saved = false;
        }
        level.applied = level.base;
        level.omitted = false;
        if (chain == level.base) return;
        target_.save();
        ++state_calls_;
        level.saved = true;
        issue(extends(chain, level.base) ? level.base : no_state_link, chain, omit);
        level.applied = chain;
        level.omitted = omit;
    }

    Target& target_;
    const DisplayStateLinks& links_;
    std::array<Level, maximum_folded_scope_depth> levels_{};
    std::size_t depth_{};
    std::uint64_t state_calls_{};
};

// The state calls a replay of `commands` issues (DisplayChunk::
// state_commands), counted without a painter.
[[nodiscard]] std::uint64_t folded_state_calls(const DisplayCommandList& commands,
                                               const DisplayStateLinks& links) noexcept;

[[nodiscard]] std::uint64_t replay_display_chunk(const DisplayChunk& chunk,
                                                 Painter& painter);
// As replay_display_chunk, for the draw walk (D-1): a prepared text whose
// authority is stale, or that the painter refuses, draws nothing and sets
// `stale` instead of throwing, so that a frame drawn straight into the host
// painter is never left half drawn; the walk then owes the control its
// description. A chunk with no prepared text replays as
// replay_display_chunk does (the choice is made once per chunk).
[[nodiscard]] std::uint64_t replay_display_chunk_drawn(const DisplayChunk& chunk, Painter& painter, bool& stale);
// As replay_display_chunk_drawn, leaving out every drawing command whose
// byte in `skipped` (one per command, from the chunk's first) is 1: a
// command a later opaque item hides whole (K-4). A skipped command issues
// no state call either. Folded chunks only: an unfolded one (never swept)
// replays whole.
[[nodiscard]] std::uint64_t replay_display_chunk_skipping(const DisplayChunk& chunk, Painter& painter, bool& stale,
                                                          std::span<const std::uint8_t> skipped);
// Whether a prepared text `chunk` draws is stale now (its authority no
// longer current), checked when the chunk is made by a description; false
// at once for a chunk that draws none.
[[nodiscard]] bool display_chunk_prepared_text_stale(const DisplayChunk& chunk);
// As replay_display_chunk, for a chunk replayed under `clip` (its own
// coordinates, within the painter's current clip). When the chunk's
// occluder (DisplayChunk::occluder) is a live surface the painter promises
// to cover opaquely, everything before it is replayed only into the parts
// of `clip` it leaves showing, at most four bands, and not at all when it
// covers the clip; then the surface and the rest are replayed, each command
// in its own state. The pixels are those of replay_display_chunk. Returns
// the commands replayed.
[[nodiscard]] std::uint64_t replay_display_chunk_occluded(const DisplayChunk& chunk,
                                                          Painter& painter, Rect clip);

// The occlusion split replay_display_chunk_occluded makes, shared with the
// blend study's walk of the same commands (count_display_blend), so the
// two agree on what was drawn. The rectangle of `clip` the chunk's occluder
// hides, asked of `painter` in its current state, or empty when the chunk
// has no occluder past its first command, the clip is empty or the painter
// promises no cover. Reads only.
[[nodiscard]] Rect display_chunk_hidden_rect(const DisplayChunk& chunk, Painter& painter, Rect clip);
// `clip` less `hidden`: full-width bands above and below it, then the parts
// beside it between them; any may be empty.
[[nodiscard]] std::array<Rect, 4> display_occlusion_bands(Rect clip, Rect hidden) noexcept;
// Whether a command changes only the painter's state, in the unfolded form
// (what a replay of the saves open at an occluder must reproduce without
// drawing; also the blend study's walk's). Paint groups are excluded: none
// is open at an occluder, and a closed one leaves no state behind.
[[nodiscard]] bool display_state_only(DisplayOperation operation) noexcept;
// Commands [begin, end) of a folded list replayed into `painter`, each in
// its own state, every scope they open closed (the range holds whole
// scopes); returns the commands replayed.
[[nodiscard]] std::uint64_t replay_folded_commands(const DisplayCommandList& commands, const DisplayStateLinks& links,
                                                   std::size_t begin, std::size_t end, Painter& painter);

// Replays one command of a control's retained specification (stage B, 2.4)
// as the painter call that recorded it, into the presenting recording:
// horizontal text and box shadows without their caches, so that the
// presenting recording pairs them with the previous chunk's by its own
// ordinals; a material kept as a call (no raster) through
// draw_surface_material; everything else as replay_display_chunk replays it.
void replay_specified_command(const DisplayCommand& command, Painter& painter);
// One command of a folded specification (K-1) through `replay`, as
// replay_specified_command replays it: a scope's begin opened, its end
// closed, a drawing command brought to its state first.
void replay_specified_folded(const DisplayCommand& command, FoldedReplay<Painter>& replay, Painter& painter);

} // namespace gui_forms::detail

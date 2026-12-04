#pragma once

#include "../chunk/display_chunk.hpp"

#include <array>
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

// The replay of the folded form's state (K-1): brings `target` to each
// command's state, issuing state calls only where it changes, and opens and
// closes its scopes. `Target` has save(), restore(), translate(Point) and
// clip_rect(Rect): a Painter, or the blend study's walk. Per scope level it
// keeps what it applied: the level's base translation (where the level's
// coordinates lie in the painter's), the translation and the clip applied
// on top of it, and whether a save of its own is open. For a command it
// brings the level to the command's translation and to its clip, or to no
// clip of its own when the clip cannot cut the command; when that differs
// from what is applied it restores its save, then saves, translates by the
// difference from the base and clips to the clip in the new coordinates
// (none of the three when the target is the base). The scope's begin is
// brought to its state exactly, then opened (the caller draws the begin:
// begin_group, begin_transform, or save and the shaped clip); the end closes
// the level's save and the scope. finish() closes everything it opened.
// Owner: the caller, one per replay of a command list, never shared.
template <typename Target>
class FoldedReplay final {
public:
    explicit FoldedReplay(Target& target) noexcept : target_(target) { levels_[0] = Level{}; }
    FoldedReplay(const FoldedReplay&) = delete;
    FoldedReplay& operator=(const FoldedReplay&) = delete;
    FoldedReplay(FoldedReplay&&) = delete;
    FoldedReplay& operator=(FoldedReplay&&) = delete;
    ~FoldedReplay() = default;

    // Brings the painter to the state a drawing command is drawn in.
    void state_for(const DisplayCommand& command) {
        const bool clipped = command.state_clipped && !command.clip_cannot_cut;
        apply(command.state_offset, clipped, command.state_clip);
    }
    // Brings the painter to a scope's begin state exactly and opens its
    // level; `extra_restore` for a shaped clip, whose save the caller makes
    // (open_shaped_clip), so that the level's close restores it; `content`
    // for a transform, whose commands lie in its content coordinates.
    void open_scope(const DisplayCommand& command, const bool content, const bool extra_restore) {
        apply(command.state_offset, command.state_clipped, command.state_clip);
        if (depth_ + 1U >= levels_.size()) return;
        ++depth_;
        Level& level = levels_[depth_];
        level = Level{};
        level.base = content ? Point{} : command.state_offset;
        level.offset = level.base;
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
        Point base{};
        Point offset{};
        Rect clip{};
        bool clipped{};
        bool saved{};
        bool extra_restore{};
    };
    void issue_restore() {
        target_.restore();
        ++state_calls_;
    }
    void apply(const Point offset, const bool clipped, const Rect clip) {
        Level& level = levels_[depth_];
        const bool same = level.offset == offset && level.clipped == clipped && (!clipped || level.clip == clip);
        if (same) return;
        if (level.saved) {
            issue_restore();
            level.saved = false;
        }
        level.offset = level.base;
        level.clipped = false;
        if (offset == level.base && !clipped) return;
        target_.save();
        ++state_calls_;
        level.saved = true;
        const Point delta{offset.x - level.base.x, offset.y - level.base.y};
        if (!(delta == Point{})) {
            target_.translate(delta);
            ++state_calls_;
        }
        if (clipped) {
            target_.clip_rect(Rect{clip.x - offset.x, clip.y - offset.y, clip.width, clip.height});
            ++state_calls_;
        }
        level.offset = offset;
        level.clipped = clipped;
        level.clip = clip;
    }

    Target& target_;
    std::array<Level, maximum_folded_scope_depth> levels_{};
    std::size_t depth_{};
    std::uint64_t state_calls_{};
};

// The state calls a replay of `commands` issues (DisplayChunk::
// state_commands), counted without a painter.
[[nodiscard]] std::uint64_t folded_state_calls(const DisplayCommandList& commands) noexcept;

[[nodiscard]] std::uint64_t replay_display_chunk(const DisplayChunk& chunk,
                                                 Painter& painter);
// As replay_display_chunk, for the draw walk (D-1): a prepared text whose
// authority is stale, or that the painter refuses, draws nothing and sets
// `stale` instead of throwing, so that a frame drawn straight into the host
// painter is never left half drawn; the walk then owes the control its
// description. A chunk with no prepared text replays as
// replay_display_chunk does (the choice is made once per chunk).
[[nodiscard]] std::uint64_t replay_display_chunk_drawn(const DisplayChunk& chunk, Painter& painter, bool& stale);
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
// Commands [begin, end) of a folded list replayed into `painter`, each in
// its own state, every scope they open closed (the range holds whole
// scopes); returns the commands replayed.
[[nodiscard]] std::uint64_t replay_folded_commands(const DisplayCommandList& commands, std::size_t begin,
                                                   std::size_t end, Painter& painter);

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

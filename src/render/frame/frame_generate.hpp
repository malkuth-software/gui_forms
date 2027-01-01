#pragma once

// Generate on the CPU raster (drawing plan, sub-plan 10): the paint items of
// a frame batch that the kernels draw straight onto the frame's pixels,
// level by level, the level's runs on the thread pool.
//
// - A kernel segment is a stretch of the batch's paint items, at the
//   batch's level (no group of the batch or of a picture open; a shaped
//   clip may be, its coverage then drawn under), each of a
//   kind whose route is its kernel (frame_routes.hpp, the one table of
//   routes) and placed as that kernel draws it (frame_kernel_takes):
//   fills, part rasters at one raster pixel per device pixel, kept
//   coverage on whole pixels, filled and stroked rectangles and rounded
//   rectangles, lines, filled and stroked paths (frame_kernel.hpp).
//   Everything else, the kinds routed to the painter and
//   every group effect, is drawn by Painter::draw_frame's default on the
//   calling thread, in batch order between the segments; inside a shaped
//   clip, under the clips around it (their begin items, the items, their
//   end items: a shaped clip is a save, a clip and a restore).
// - Within a segment the items are taken level by level (items of one
//   level reach no common device pixel), each level's items by their order
//   key, and cut into runs (consecutive items of one kind). A level goes to
//   the pool by its estimated work, not its pixels (frame_level_slots): one
//   slot per frame_work_quantum of work, at most one per task and per
//   processor, each slot a worker with its own scratch, reused across
//   frames; only those slots are published and woken. A level of less than
//   two quanta runs on the calling thread and wakes nobody. A large store or
//   copy item is cut into bands of rows, one task each.
// - While a corpus capture is set (frame_corpus.hpp; tests and tools
//   only), the batch is drawn item by item in batch order instead, each
//   item's old route captured before its route draws it.
//
// Owner: the raster (SkiaRaster's Impl), on its painting thread. The batch,
// its chunks and the target are borrowed for one draw.

#include "frame_kernel.hpp"

#include "gui_forms/live_surface/frame/live_surface_frame.hpp"
#include "gui_forms/threading.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::render::frame {

class FrameCorpusWriter;

// A task's estimated work: its device pixels times its kind's cost per
// pixel, in sixteenths of a translucent fill's pixel (stx_skia's
// blend_colour). Measured with stx_skia's isa_workload --blitters (NUC,
// i7-1165G7, 2026-12-26, medians over alternating frames): an opaque store
// or a solid copy costs half a translucent fill's pixel (8); an
// antialiased rounded rectangle or path, coverage made and blended, about
// two and a half to three (40, 44). The rest are estimated from the same
// kernels' stages, not measured on their own: a coverage mask or glyph run
// blended (24), an image blended (24), a gradient (32), a shadow, its blur
// included (48). One table on every host: the decision is a frame's shape,
// not its machine.
inline constexpr std::uint32_t frame_work_store = 8U;
inline constexpr std::array<std::uint32_t, frame_route_kind_count> frame_kind_cost{
    8U,   // fill_store
    16U,  // fill_blend
    24U,  // pixels_in_place (blended; a solid copy costs frame_work_store)
    24U,  // pixels_other
    24U,  // coverage_mask
    16U,  // rect_fill (an opaque one costs frame_work_store)
    44U,  // rounded_rect_fill
    16U,  // rect_stroke
    44U,  // rounded_rect_stroke
    40U,  // line
    40U,  // path_fill
    40U,  // path_stroke
    32U,  // gradient
    48U,  // shadow
    24U,  // glyphs
};
// One slot's worth of work: a megapixel of translucent fill (about 0.3 ms on
// the NUC, under a millisecond on the web), against which a worker's wake (a
// futex notify, on the web across Web Workers, and a scheduling hop) is
// small. A level of less than two quanta stays on the caller. One value on
// every host, until a measurement of the web's wake shows it needs its own.
inline constexpr std::uint64_t frame_work_quantum = 16ULL * 1024ULL * 1024ULL;
// A store or copy item of more pixels than this is cut into bands of rows.
inline constexpr std::uint64_t minimum_banded_item_pixels = 128U * 1024U;
// The most worker tasks one level is cut into.
inline constexpr std::size_t maximum_frame_tasks = 8U;

struct FrameWorker;
struct FrameTask;

// The slots a level of `tasks` tasks and `work` estimated work (in
// frame_kind_cost's units) is drawn in, with `processors` slots available:
// one per frame_work_quantum, at most `tasks` and `processors`; 1 (the
// calling thread, no worker woken) below two quanta.
[[nodiscard]] std::size_t frame_level_slots(std::uint64_t work, std::size_t tasks, std::size_t processors) noexcept;
// A task's estimated work: `pixels` of `kind`, an opaque fill or a solid
// copy (`stored`) at frame_work_store.
[[nodiscard]] std::uint64_t frame_task_work(FrameRouteKind kind, bool stored, std::uint64_t pixels) noexcept;

// A registered image's pixels (premultiplied BGRA8), borrowed from the
// painter that registered it (FrameGenerator::set_image_source), or its
// reduced copy; `owner` holds them for the frame (a draw the painter replays
// may drop the painter's own reference). `solid`: every alpha is 255.
struct FrameImagePixels final {
    std::span<const std::uint8_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::size_t row_bytes{};
    bool solid{};
    std::shared_ptr<const void> owner{};
};

// Gives `image`'s pixels from the painter's registry (`context`): as they
// are when `reduced_width` and `reduced_height` are zero, else the reduced
// copy of that size the painter prepared at the settle (its draw_image
// draws a shrunk image from it); false where it has none readable.
using FrameImageSource = bool (*)(const void* context, ImageId image, std::uint32_t reduced_width,
                                  std::uint32_t reduced_height, FrameImagePixels& pixels);

class FrameGenerator final : public LibraryAllocated {
public:
    FrameGenerator();
    ~FrameGenerator();
    FrameGenerator(const FrameGenerator&) = delete;
    FrameGenerator& operator=(const FrameGenerator&) = delete;
    FrameGenerator(FrameGenerator&&) = delete;
    FrameGenerator& operator=(FrameGenerator&&) = delete;

    // Draws `batch` into `target`, kernel segments here and the rest
    // through `painter`'s default draw_frame, and returns the commands the
    // default replayed. The painter must stand at the frame's base (no
    // group or transform open) and draw into `target`.
    std::uint64_t draw(const FrameBatch& batch, const FrameTarget& target, Painter& painter);

    // One painter call drawn now by its kernel, outside any batch: the
    // painter's immediate draws (a framebuffer's, a group's layer's, and
    // those a batch's default replays), so every path blends with the one
    // arithmetic (ADR-004). `input` is resolved as a batch item is (its
    // image, live frame or sliced raster, held for this call alone), taken
    // as frame_kernel_takes takes it, and drawn on the calling thread with
    // the first worker's scratch, once per rectangle of the target's clip.
    // False, nothing written, where no kernel takes it: the caller then
    // draws it its own way. The target's clip rectangles are disjoint and
    // the kinds' refusals do not depend on them, so a call drawn into the
    // first is drawn into every one. From the generator's own thread, never
    // while a level runs on the workers; may reserve scratch (throws on
    // exhaustion, the rectangles not yet reached left as they were).
    [[nodiscard]] bool draw_now(FrameKernelInput& input, const FrameTarget& target);
    // The kept clip mask's counts over every worker's scratch
    // (FrameKernelScratch::clip_masks_built, clip_masks_reused). Between
    // draws only.
    [[nodiscard]] std::uint64_t clip_masks_built() const noexcept;
    [[nodiscard]] std::uint64_t clip_masks_reused() const noexcept;

    // Where a pixels item's image is read from (the painter's registry):
    // the image painter then draws it (paint_frame_image). None: no kernel
    // takes an image.
    void set_image_source(FrameImageSource source, const void* context) noexcept;

    // Runs `tasks` on the process's shared pool's workers, waiting its turn
    // behind a batch that holds the pool (AtomicThreadPool::
    // run_shared_in_turn), and returns when every task has: still between
    // frames, at the walk that asked. True when the workers ran them; false
    // when they ran here (no workers). From the generator's own thread,
    // never during draw.
    [[nodiscard]] bool run_between_frames(std::span<const AtomicTask> tasks);

private:
    // An image pixels item's source (FrameKernelInput::image), read from the
    // image source and planned: one to one where its pixels land on whole
    // device pixels, one per pixel; otherwise sampled, from the reduced copy
    // where the draw shrinks it (none prepared: left to the painter); a
    // pattern's image as it is.
    void resolve_image(FrameKernelInput& input);
    // A live surface's pixels item (FrameKernelInput::live_surface): its
    // latest frame leased for the frame and read one to one where it lands
    // on whole device pixels at its own size (the painter's pixel-exact
    // copy); otherwise left to the painter.
    void resolve_live(FrameKernelInput& input);
    // A sliced part raster's pixels item (FrameKernelInput::sliced_raster):
    // its pixels assembled from its reference for the frame (a lease held
    // in held_slices_) and set as the source, then planned as any raster's.
    void resolve_sliced(FrameKernelInput& input);
    // draw without a corpus capture: the items classified, kernel segments
    // drawn, the rest replayed.
    std::uint64_t draw_batch(const FrameBatch& batch, const FrameTarget& target, Painter& painter);
    // The images and frames this draw's inputs read, held until it ends.
    std::vector<std::shared_ptr<const void>> held_images_{};
    std::vector<LiveSurfaceFrame> held_frames_{};
    std::vector<std::shared_ptr<const PartRaster>> held_slices_{};
    FrameImageSource image_source_{};
    const void* image_context_{};
    // Which items the kernels draw (takes_) and their inputs (inputs_,
    // input_of_ by batch index), for one draw.
    void classify(const FrameBatch& batch);
    // A task, or bands of tasks, for inputs_[input_index] (batch item `index`).
    void push_tasks(std::size_t input_index, std::uint32_t level, std::size_t index, const FrameTarget& target);
    void draw_segment(const FrameBatch& batch, std::size_t begin, std::size_t end, const FrameTarget& target);
    void run_level(const FrameTarget& target, std::size_t begin, std::size_t end, std::uint64_t work,
                   FrameGenerateCounts* counts);
    std::uint64_t draw_captured(const FrameBatch& batch, const FrameTarget& target, Painter& painter,
                                FrameCorpusWriter& corpus);
    // The capture of batch item `index`: drawn by the old route (inside
    // the shaped clips open around it when `scoped`), captured, then drawn
    // by its route; the commands the old route replayed.
    std::uint64_t capture_item(const FrameBatch& batch, std::size_t index, const FrameTarget& target, Painter& painter,
                               FrameCorpusWriter& corpus, bool scoped);
    // The capture of the shaped clip scope [begin, end): each item inside
    // it captured, a group inside it drawn whole under its clips.
    std::uint64_t capture_clip_scope(const FrameBatch& batch, std::size_t begin, std::size_t end,
                                     const FrameTarget& target, Painter& painter, FrameCorpusWriter& corpus);
    // Whether batch items [begin, end) hold one a kernel draws.
    [[nodiscard]] bool holds_kernel_item(std::size_t begin, std::size_t end) const noexcept;
    // The shaped clip scope [begin, end) at the batch's level: its kernel
    // items drawn by their kernels (under the clip's coverage), the rest
    // and any group inside it by the default under the clips around them.
    std::uint64_t draw_clip_scope(const FrameBatch& batch, std::size_t begin, std::size_t end,
                                  const FrameTarget& target, Painter& painter);
    // Batch items [first, last) drawn by the default inside the shaped
    // clips open around them (open_clips_): the clips' begin items, the
    // items, the clips' end items.
    std::uint64_t draw_scoped(Painter& painter, const FrameBatch& batch, std::size_t first, std::size_t last);
    // How many slots a level is split into on the shared pool: one per
    // processor, at most maximum_frame_tasks; 1 where no pool can run.
    [[nodiscard]] std::size_t parallel_slots() const noexcept;
    [[nodiscard]] FrameWorker& worker(std::size_t slot);

    // One worker's scratch per task slot, the calling thread's first.
    std::vector<std::unique_ptr<FrameWorker>> workers_{};
    // A segment's tasks, sorted by level and order, reused. FrameTask is
    // incomplete here: no brace initializer, which in libstdc++ (Haiku)
    // instantiates the vector's destructor at the declaration.
    std::vector<FrameTask> tasks_;
    // Per batch item: whether a kernel draws it, and its input's index in
    // inputs_ (frame_no_input otherwise). Reused across draws.
    std::vector<std::uint8_t> takes_{};
    std::vector<std::size_t> input_of_{};
    std::vector<FrameKernelInput> inputs_{};
    // The capture's two copies of an item's area, reused.
    std::vector<std::uint8_t> before_{};
    std::vector<std::uint8_t> after_{};
    // Inside a shaped clip scope (drawn or captured): the batch indices of
    // the clips open around an item, outermost first, and of each one's end
    // item (scope_none where its scope is not closed); the sub-batch
    // draw_scoped draws. Reused.
    std::vector<std::size_t> open_clips_{};
    std::vector<std::size_t> open_clip_ends_{};
    std::vector<FrameBatchItem> scoped_items_{};
};

// Whether the kernels draw `item` (a paint item of a batch at
// `device_scale`): its kind routed to its kernel, and placed as it draws.
[[nodiscard]] bool frame_kernel_item(const FrameBatchItem& item, double device_scale) noexcept;

} // namespace gui_forms::render::frame

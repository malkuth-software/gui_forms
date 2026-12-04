#pragma once

// Generate on the CPU raster (drawing plan, sub-plan 10): the paint items of
// a frame batch that the kernels draw straight onto the frame's pixels,
// level by level, the level's runs on the thread pool.
//
// - A kernel segment is a stretch of the batch's paint items, at the
//   batch's level (no group of the batch or of a picture open), each of a
//   kind whose route is its kernel (frame_routes.hpp, the one table of
//   routes) and placed as that kernel draws it (frame_kernel_takes):
//   fills, part rasters at one raster pixel per device pixel, kept
//   coverage on whole pixels, filled and stroked rectangles and rounded
//   rectangles, lines, filled and stroked paths (frame_kernel.hpp).
//   Everything else, legacy items, the kinds routed to the painter and
//   every group effect, is drawn by Painter::draw_frame's default on the
//   calling thread, in batch order between the segments.
// - Within a segment the items are taken level by level (items of one
//   level reach no common device pixel), each level's items by their order
//   key, and cut into runs (consecutive items of one kind). A level whose
//   items cover at least minimum_parallel_frame_pixels device pixels goes to
//   the pool, one task per worker with its own scratch, reused across
//   frames; a large store or copy item is cut into bands of rows, one task
//   each. A smaller level runs on the calling thread.
// - While a corpus capture is set (frame_corpus.hpp; tests and tools
//   only), the batch is drawn item by item in batch order instead, each
//   item's old route captured before its route draws it.
//
// Owner: the raster (SkiaRaster's Impl), on its painting thread. The batch,
// its chunks and the target are borrowed for one draw.

#include "frame_kernel.hpp"

#include "gui_forms/threading.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gui_forms::render::frame {

class FrameCorpusWriter;

// Below this many device pixels a level stays on the calling thread.
inline constexpr std::uint64_t minimum_parallel_frame_pixels = 256U * 1024U;
// A store or copy item of more pixels than this is cut into bands of rows.
inline constexpr std::uint64_t minimum_banded_item_pixels = 128U * 1024U;
// The most worker tasks one level is cut into.
inline constexpr std::size_t maximum_frame_tasks = 8U;

struct FrameWorker;
struct FrameTask;

class FrameGenerator final {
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

private:
    // Which items the kernels draw (takes_) and their inputs (inputs_,
    // input_of_ by batch index), for one draw.
    void classify(const FrameBatch& batch);
    // A task, or bands of tasks, for inputs_[input_index] (batch item `index`).
    void push_tasks(std::size_t input_index, std::uint32_t level, std::size_t index);
    void draw_segment(const FrameBatch& batch, std::size_t begin, std::size_t end, const FrameTarget& target);
    void run_level(const FrameTarget& target, std::size_t begin, std::size_t end, std::uint64_t pixels,
                   FrameGenerateCounts* counts);
    std::uint64_t draw_captured(const FrameBatch& batch, const FrameTarget& target, Painter& painter,
                                FrameCorpusWriter& corpus);
    [[nodiscard]] AtomicThreadPool* pool();
    [[nodiscard]] FrameWorker& worker(std::size_t slot);

    std::unique_ptr<AtomicThreadPool> pool_{};
    bool pool_tried_{};
    // One worker's scratch per task slot, the calling thread's first.
    std::vector<std::unique_ptr<FrameWorker>> workers_{};
    // A segment's tasks, sorted by level and order, reused.
    std::vector<FrameTask> tasks_{};
    // Per batch item: whether a kernel draws it, and its input's index in
    // inputs_ (frame_no_input otherwise). Reused across draws.
    std::vector<std::uint8_t> takes_{};
    std::vector<std::size_t> input_of_{};
    std::vector<FrameKernelInput> inputs_{};
    // The capture's two copies of an item's area, reused.
    std::vector<std::uint8_t> before_{};
    std::vector<std::uint8_t> after_{};
};

// Whether the kernels draw `item` (a paint item of a batch at
// `device_scale`): its kind routed to its kernel, and placed as it draws.
[[nodiscard]] bool frame_kernel_item(const FrameBatchItem& item, double device_scale) noexcept;

} // namespace gui_forms::render::frame

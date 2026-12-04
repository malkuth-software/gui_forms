#include "frame_generate.hpp"

#include "frame_corpus.hpp"
#include "frame_kernel_scratch.hpp"

#include "../../core/display/chunk/display_chunk.hpp"
#include "../../core/display/paint_list/paint_list.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/threads.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>

// Generate on the CPU raster (frame_generate.hpp).

namespace gui_forms::render::frame {

// One kernel draw: an item's input, or one band of rows of a large one.
// Plain; the input is the generator's (inputs_) for one draw.
struct FrameTask final {
    std::size_t input{};
    // The device rows the task draws, [band_top, band_bottom).
    double band_top{};
    double band_bottom{};
    std::uint64_t pixels{};
    std::uint32_t level{};
    std::uint32_t order{};
    std::uint32_t index{};
    FrameRouteKind kind{FrameRouteKind::fill_store};
};

// One task slot's scratch and its share of a level: tasks first, first +
// stride, ... below end. Owned by the generator, reused across frames.
struct FrameWorker final {
    FrameKernelScratch scratch{};
    const FrameTarget* target{};
    const FrameKernelInput* inputs{};
    const FrameTask* tasks{};
    std::size_t first{};
    std::size_t end{};
    std::size_t stride{1U};
    std::uint64_t dropped{};
};

namespace {

// input_of_ for an item no kernel draws.
constexpr std::size_t frame_no_input = std::numeric_limits<std::size_t>::max();

// What became of one task's item.
enum class TaskOutcome : std::uint8_t {
    drawn,
    // The kernel did not take it as placed.
    not_drawn,
    // Its scratch could not be held (a std exception from its growth).
    failed,
};

// A worker's share of a level, on whichever thread the pool gives it: the
// pool's task entry, a declared thread edge (tools/exception_edges.toml).
// Its outcome is a result: an item not drawn is counted in `dropped`
// (FrameGenerateCounts::dropped), and the frame goes on.
void run_worker(void* const context) noexcept {
    FrameWorker& worker = *static_cast<FrameWorker*>(context);
    for (std::size_t index = worker.first; index < worker.end; index += worker.stride) {
        const FrameTask& task = worker.tasks[index];
        TaskOutcome outcome = TaskOutcome::not_drawn;
        try {
            if (draw_frame_kernel_input(worker.inputs[task.input], *worker.target, task.band_top, task.band_bottom,
                                        worker.scratch)) {
                outcome = TaskOutcome::drawn;
            }
        } catch (...) {
            outcome = TaskOutcome::failed;
        }
        if (outcome != TaskOutcome::drawn) ++worker.dropped;
    }
}

// Level, then order key, then batch order: Generate's order in a segment.
struct TaskBefore final {
    [[nodiscard]] bool operator()(const FrameTask& first, const FrameTask& second) const noexcept {
        if (first.level != second.level) return first.level < second.level;
        if (first.order != second.order) return first.order < second.order;
        return first.index < second.index;
    }
};

[[nodiscard]] bool scope_begin(const FrameBatchItem& item) noexcept {
    if (item.kind == FrameBatchItemKind::group_begin) return true;
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) return false;
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) return false;
    const detail::PaintItemKind kind = list.item(item.paint_index).kind;
    return kind == detail::PaintItemKind::begin_group || kind == detail::PaintItemKind::begin_clip_shape;
}

[[nodiscard]] bool scope_end(const FrameBatchItem& item) noexcept {
    if (item.kind == FrameBatchItemKind::group_end) return true;
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) return false;
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) return false;
    const detail::PaintItemKind kind = list.item(item.paint_index).kind;
    return kind == detail::PaintItemKind::end_group || kind == detail::PaintItemKind::end_clip_shape;
}

// Items [begin, end) of `batch` drawn by the painter's default; the
// commands it replayed.
std::uint64_t draw_default(Painter& painter, const FrameBatch& batch, const std::size_t begin, const std::size_t end) {
    FrameBatch part = batch;
    part.items = batch.items.subspan(begin, end - begin);
    part.stale = batch.stale.size() >= end ? batch.stale.subspan(begin, end - begin) : std::span<std::uint8_t>{};
    return painter.Painter::draw_frame(part);
}

// The rows of `area` (within the target) copied out of the target, or back.
void read_area(const FrameTarget& target, const FramePixelRect area, std::vector<std::uint8_t>& pixels) {
    pixels.clear();
    if (area.empty()) return;
    const std::size_t row_bytes = static_cast<std::size_t>(area.right - area.left) * 4U;
    pixels.resize(row_bytes * static_cast<std::size_t>(area.bottom - area.top));
    for (std::int64_t row = area.top; row < area.bottom; ++row) {
        const std::uint8_t* const from = target.pixels + static_cast<std::size_t>(row) * target.row_bytes +
                                         static_cast<std::size_t>(area.left) * 4U;
        std::memcpy(pixels.data() + static_cast<std::size_t>(row - area.top) * row_bytes, from, row_bytes);
    }
}

void write_area(const FrameTarget& target, const FramePixelRect area, const std::vector<std::uint8_t>& pixels) {
    if (area.empty()) return;
    const std::size_t row_bytes = static_cast<std::size_t>(area.right - area.left) * 4U;
    if (pixels.size() != row_bytes * static_cast<std::size_t>(area.bottom - area.top)) return;
    for (std::int64_t row = area.top; row < area.bottom; ++row) {
        std::uint8_t* const to = target.pixels + static_cast<std::size_t>(row) * target.row_bytes +
                                 static_cast<std::size_t>(area.left) * 4U;
        std::memcpy(to, pixels.data() + static_cast<std::size_t>(row - area.top) * row_bytes, row_bytes);
    }
}

[[nodiscard]] std::uint64_t elapsed_nanoseconds(const std::int64_t started, const std::int64_t finished) noexcept {
    return finished > started ? static_cast<std::uint64_t>(finished - started) : 0U;
}

} // namespace

bool frame_kernel_item(const FrameBatchItem& item, const double device_scale) noexcept {
    FrameKernelInput input{};
    if (!frame_kernel_input(item, device_scale, input)) return false;
    return frame_route(input.kind) == FrameRoute::kernel && frame_kernel_takes(input);
}

FrameGenerator::FrameGenerator() = default;
FrameGenerator::~FrameGenerator() = default;

AtomicThreadPool* FrameGenerator::pool() {
    if (pool_tried_) return pool_.get();
    pool_tried_ = true;
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return nullptr;
#else
    const std::uint32_t threads =
        std::min<std::uint32_t>(stxlib::processor_count(), static_cast<std::uint32_t>(maximum_frame_tasks));
    if (threads < 2U) return nullptr;
    try {
        pool_ = std::make_unique<AtomicThreadPool>(threads);
    } catch (const std::runtime_error&) {
        // The system refused the pool's threads (AtomicThreadPool reports
        // stxlib's failure so): every level runs on the calling thread. Out
        // of memory passes on to the frame's edge.
        pool_.reset();
    }
    return pool_.get();
#endif
}

FrameWorker& FrameGenerator::worker(const std::size_t slot) {
    while (workers_.size() <= slot) workers_.push_back(std::make_unique<FrameWorker>());
    return *workers_[slot];
}

void FrameGenerator::classify(const FrameBatch& batch) {
    const std::size_t count = batch.items.size();
    takes_.assign(count, 0U);
    input_of_.assign(count, frame_no_input);
    inputs_.clear();
    FrameKernelInput input{};
    for (std::size_t index = 0U; index < count; ++index) {
        if (!frame_kernel_input(batch.items[index], batch.scale, input)) continue;
        if (frame_route(input.kind) != FrameRoute::kernel || !frame_kernel_takes(input)) continue;
        takes_[index] = 1U;
        input_of_[index] = inputs_.size();
        inputs_.push_back(input);
    }
}

std::uint64_t FrameGenerator::draw(const FrameBatch& batch, const FrameTarget& target, Painter& painter) {
    FrameCorpusWriter* const corpus = frame_corpus_capture();
    if (corpus != nullptr && (*corpus).good()) return draw_captured(batch, target, painter, *corpus);
    classify(batch);
    std::uint64_t replayed = 0U;
    const std::size_t count = batch.items.size();
    std::size_t index = 0U;
    std::size_t depth = 0U;
    while (index < count) {
        // What the default draws: anything inside a scope, and every item
        // the kernels do not draw, up to the next kernel item at the
        // batch's level.
        const std::size_t start = index;
        while (index < count && !(depth == 0U && takes_[index] != 0U)) {
            if (scope_begin(batch.items[index])) ++depth;
            if (scope_end(batch.items[index]) && depth > 0U) --depth;
            ++index;
        }
        if (index > start) replayed += draw_default(painter, batch, start, index);
        // The kernel items that follow, within one plane: a segment's tasks
        // are ordered by level, and levels are counted per plane's list (an
        // item of a later plane at a lower level is still drawn after).
        const std::size_t kernels = index;
        const PaintPlane plane = index < count ? inputs_[input_of_[index]].plane : PaintPlane::control;
        while (index < count && takes_[index] != 0U && inputs_[input_of_[index]].plane == plane) ++index;
        if (index > kernels) draw_segment(batch, kernels, index, target);
    }
    return replayed;
}

void FrameGenerator::push_tasks(const std::size_t input_index, const std::uint32_t level, const std::size_t index) {
    const FrameKernelInput& input = inputs_[input_index];
    FrameTask task{};
    task.input = input_index;
    task.level = level;
    task.order = (static_cast<std::uint32_t>(input.kind) << 24U);
    task.index = static_cast<std::uint32_t>(index);
    task.kind = input.kind;
    const Rect box = input.box;
    task.pixels = static_cast<std::uint64_t>(std::max(box.area(), 0.0));
    task.band_top = std::floor(box.y);
    task.band_bottom = std::ceil(box.bottom());
    // A large store or copy: bands of rows, one task each.
    const bool bandable = input.kind == FrameRouteKind::fill_store ||
                          (input.kind == FrameRouteKind::pixels_in_place && input.replaces);
    if (bandable && task.pixels > minimum_banded_item_pixels && box.height >= 2.0) {
        const std::size_t bands = std::min<std::size_t>(
            maximum_frame_tasks, static_cast<std::size_t>(task.pixels / minimum_banded_item_pixels) + 1U);
        const double rows = task.band_bottom - task.band_top;
        const double step = std::ceil(rows / static_cast<double>(bands));
        const std::size_t band_count = static_cast<std::size_t>(std::ceil(rows / step));
        for (std::size_t band_index = 0U; band_index < band_count; ++band_index) {
            FrameTask band = task;
            band.band_top = task.band_top + static_cast<double>(band_index) * step;
            band.band_bottom = std::min(band.band_top + step, task.band_bottom);
            band.pixels = static_cast<std::uint64_t>((band.band_bottom - band.band_top) * box.width);
            tasks_.push_back(band);
        }
        return;
    }
    tasks_.push_back(task);
}

void FrameGenerator::draw_segment(const FrameBatch& batch, const std::size_t begin, const std::size_t end,
                                  const FrameTarget& target) {
    tasks_.clear();
    for (std::size_t index = begin; index < end; ++index) {
        const FrameBatchItem& item = batch.items[index];
        const std::size_t input_index = input_of_[index];
        if (!target.clipped) {
            push_tasks(input_index, item.level, index);
            continue;
        }
        // Under a canvas clip of several rectangles: the item once per
        // rectangle it meets, its clip narrowed to it. The rectangles are
        // disjoint, so no pixel is drawn twice, and a level's tasks stay
        // apart as the items' were.
        const FrameKernelInput whole = inputs_[input_index];
        for (const Rect rect : target.clip_rects) {
            FrameKernelInput piece = whole;
            piece.clip = Rect::intersection(whole.clip, rect);
            if (frame_kernel_area(piece, target).empty()) continue;
            inputs_.push_back(piece);
            push_tasks(inputs_.size() - 1U, item.level, index);
        }
    }
    if (batch.generated != nullptr) (*batch.generated).kernel_items += end - begin;
    std::stable_sort(tasks_.begin(), tasks_.end(), TaskBefore{});
    std::size_t level_begin = 0U;
    while (level_begin < tasks_.size()) {
        std::size_t level_end = level_begin + 1U;
        std::uint64_t pixels = tasks_[level_begin].pixels;
        while (level_end < tasks_.size() && tasks_[level_end].level == tasks_[level_begin].level) {
            pixels += tasks_[level_end].pixels;
            ++level_end;
        }
        run_level(target, level_begin, level_end, pixels, batch.generated);
        level_begin = level_end;
    }
}

void FrameGenerator::run_level(const FrameTarget& target, const std::size_t begin, const std::size_t end,
                               const std::uint64_t pixels, FrameGenerateCounts* const counts) {
    // The level's runs: consecutive tasks of one kind (bands of one item
    // stay one run).
    std::uint64_t runs = 0U;
    for (std::size_t index = begin; index < end; ++index) {
        if (index == begin || tasks_[index].kind != tasks_[index - 1U].kind) ++runs;
    }
    AtomicThreadPool* const workers = pixels >= minimum_parallel_frame_pixels && end - begin > 1U ? pool() : nullptr;
    const std::size_t slots =
        workers != nullptr ? std::min<std::size_t>(std::min<std::size_t>((*workers).thread_count(), maximum_frame_tasks),
                                                   end - begin)
                           : 1U;
    std::array<AtomicTask, maximum_frame_tasks> entries{};
    for (std::size_t slot = 0U; slot < slots; ++slot) {
        FrameWorker& share = worker(slot);
        share.target = &target;
        share.inputs = inputs_.data();
        share.tasks = tasks_.data();
        share.first = begin + slot;
        share.end = end;
        share.stride = slots;
        share.dropped = 0U;
        entries[slot] = AtomicTask{&run_worker, &share};
    }
    if (slots > 1U) {
        (*workers).run(std::span<const AtomicTask>(entries.data(), slots));
    } else {
        run_worker(workers_[0].get());
    }
    if (counts == nullptr) return;
    (*counts).runs += runs;
    if (slots > 1U) (*counts).runs_to_workers += runs;
    for (std::size_t slot = 0U; slot < slots; ++slot) (*counts).dropped += (*workers_[slot]).dropped;
}

// The capture (frame_corpus.hpp): batch order, one item at a time; a scope
// at the batch's level drawn whole by the default.
std::uint64_t FrameGenerator::draw_captured(const FrameBatch& batch, const FrameTarget& target, Painter& painter,
                                            FrameCorpusWriter& corpus) {
    std::uint64_t replayed = 0U;
    const std::size_t count = batch.items.size();
    corpus.begin_frame(target.width, target.height, batch.scale, target.opaque);
    FrameKernelInput input{};
    std::size_t index = 0U;
    while (index < count) {
        const FrameBatchItem& item = batch.items[index];
        if (scope_begin(item)) {
            std::size_t end = index;
            std::size_t depth = 0U;
            while (end < count) {
                if (scope_begin(batch.items[end])) ++depth;
                if (scope_end(batch.items[end]) && depth > 0U) --depth;
                ++end;
                if (depth == 0U) break;
            }
            replayed += draw_default(painter, batch, index, end);
            index = end;
            continue;
        }
        if (!frame_kernel_input(item, batch.scale, input)) {
            replayed += draw_default(painter, batch, index, index + 1U);
            ++index;
            continue;
        }
        const FramePixelRect area = frame_kernel_area(input, target);
        read_area(target, area, before_);
        const std::int64_t started = stxlib::IntervalTime::now().count_nanoseconds();
        const std::uint64_t commands = draw_default(painter, batch, index, index + 1U);
        const std::int64_t finished = stxlib::IntervalTime::now().count_nanoseconds();
        replayed += commands;
        read_area(target, area, after_);
        const FrameRoute route = frame_route(input.kind);
        const bool takes = frame_kernel_takes(input);
        if (route == FrameRoute::kernel && takes) {
            // The item's own route: the area as it was, then the kernel.
            write_area(target, area, before_);
            // A capture runs in tests and tools only: out of memory here
            // passes on to the frame's edge.
            bool drawn = true;
            if (!target.clipped) {
                drawn = draw_frame_kernel_input(input, target, 0.0, static_cast<double>(target.height),
                                                worker(0U).scratch);
            } else {
                // Once per clip rectangle it meets, as draw_segment.
                for (const Rect rect : target.clip_rects) {
                    FrameKernelInput piece = input;
                    piece.clip = Rect::intersection(input.clip, rect);
                    if (frame_kernel_area(piece, target).empty()) continue;
                    if (!draw_frame_kernel_input(piece, target, 0.0, static_cast<double>(target.height),
                                                 worker(0U).scratch)) {
                        drawn = false;
                    }
                }
            }
            if (batch.generated != nullptr) {
                ++(*batch.generated).kernel_items;
                if (!drawn) ++(*batch.generated).dropped;
            }
        }
        FrameCorpusItem record{};
        record.input = &input;
        record.route = route;
        record.kernel_takes = takes;
        record.level = item.level;
        record.area = area;
        record.before = std::span<const std::uint8_t>(before_.data(), before_.size());
        record.after = std::span<const std::uint8_t>(after_.data(), after_.size());
        record.old_route_nanoseconds = elapsed_nanoseconds(started, finished);
        record.old_route_commands = commands;
        corpus.write_item(record);
        ++index;
    }
    return replayed;
}

} // namespace gui_forms::render::frame

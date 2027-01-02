#include "frame_generate.hpp"

#include "frame_corpus.hpp"
#include "frame_kernel_scratch.hpp"

#include "../../core/display/chunk/display_chunk.hpp"
#include "../../core/display/paint_list/paint_list.hpp"
#include "gui_forms/live_surface/surface/live_surface.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "stxlib/rounding.hpp"

#include <stxlib/casts.hpp>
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
#include "gui_forms/allocation/library_memory/library_memory.hpp"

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
    // Its estimated work (frame_task_work).
    std::uint64_t work{};
    std::uint32_t level{};
    std::uint32_t order{};
    std::uint32_t index{};
    FrameRouteKind kind{FrameRouteKind::fill_store};
};

// One task slot's scratch and its share of a level: tasks first, first +
// stride, ... below end. Owned by the generator, reused across frames.
struct FrameWorker final : public LibraryAllocated {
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
        if (outcome != TaskOutcome::drawn) {
            ++worker.dropped;
        }
    }
}

// Level, then order key, then batch order: Generate's order in a segment.
struct TaskBefore final {
    [[nodiscard]] bool operator()(const FrameTask& first, const FrameTask& second) const noexcept {
        if (first.level != second.level) {
            return first.level < second.level;
        }
        if (first.order != second.order) {
            return first.order < second.order;
        }
        return first.index < second.index;
    }
};

[[nodiscard]] bool scope_begin(const FrameBatchItem& item) noexcept {
    if (item.kind == FrameBatchItemKind::group_begin) {
        return true;
    }
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) {
        return false;
    }
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) {
        return false;
    }
    const detail::PaintItemKind kind = list.item(item.paint_index).kind;
    return kind == detail::PaintItemKind::begin_group || kind == detail::PaintItemKind::begin_clip_shape;
}

[[nodiscard]] bool scope_end(const FrameBatchItem& item) noexcept {
    if (item.kind == FrameBatchItemKind::group_end) {
        return true;
    }
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) {
        return false;
    }
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) {
        return false;
    }
    const detail::PaintItemKind kind = list.item(item.paint_index).kind;
    return kind == detail::PaintItemKind::end_group || kind == detail::PaintItemKind::end_clip_shape;
}

// Whether `item` opens a shaped clip (a begin_clip_shape paint item).
[[nodiscard]] bool clip_scope_begin(const FrameBatchItem& item) noexcept {
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) {
        return false;
    }
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) {
        return false;
    }
    return list.item(item.paint_index).kind == detail::PaintItemKind::begin_clip_shape;
}

// The batch index past the scope that opens at `begin`: past its end item,
// or the batch's end when it is not closed.
[[nodiscard]] std::size_t scope_after(const FrameBatch& batch, const std::size_t begin) noexcept {
    const std::size_t count = batch.items.size();
    std::size_t end = begin;
    std::size_t depth = 0U;
    while (end < count) {
        if (scope_begin(batch.items[end])) {
            ++depth;
        }
        if (scope_end(batch.items[end]) && depth > 0U) {
            --depth;
        }
        ++end;
        if (depth == 0U) {
            break;
        }
    }
    return end;
}

// open_clip_ends_ for a scope with no end item.
constexpr std::size_t scope_none = std::numeric_limits<std::size_t>::max();

// Items [begin, end) of `batch` drawn by the painter's default; the
// commands it replayed.
std::uint64_t draw_default(Painter& painter, const FrameBatch& batch, const std::size_t begin, const std::size_t end) {
    FrameBatch part = batch;
    part.items = batch.items.subspan(begin, end - begin);
    return painter.Painter::draw_frame(part);
}

// The rows of `area` (within the target) copied out of the target, or back.
void read_area(const FrameTarget& target, const FramePixelRect area, std::vector<std::uint8_t>& pixels) {
    pixels.clear();
    if (area.empty()) {
        return;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(area.right - area.left) * 4U;
    pixels.resize(row_bytes * static_cast<std::size_t>(area.bottom - area.top));
    for (std::int64_t row = area.top; row < area.bottom; ++row) {
        const std::uint8_t* const from = target.pixels + static_cast<std::size_t>(row) * target.row_bytes +
                                         static_cast<std::size_t>(area.left) * 4U;
        std::memcpy(pixels.data() + static_cast<std::size_t>(row - area.top) * row_bytes, from, row_bytes);
    }
}

void write_area(const FrameTarget& target, const FramePixelRect area, const std::vector<std::uint8_t>& pixels) {
    if (area.empty()) {
        return;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(area.right - area.left) * 4U;
    if (pixels.size() != row_bytes * static_cast<std::size_t>(area.bottom - area.top)) {
        return;
    }
    for (std::int64_t row = area.top; row < area.bottom; ++row) {
        std::uint8_t* const to = target.pixels + static_cast<std::size_t>(row) * target.row_bytes +
                                 static_cast<std::size_t>(area.left) * 4U;
        std::memcpy(to, pixels.data() + static_cast<std::size_t>(row - area.top) * row_bytes, row_bytes);
    }
}

// Whether a device edge lies on a whole pixel.
[[nodiscard]] bool whole_device_edge(const double value) noexcept {
    return std::isfinite(value) && std::fabs(value - std::round(value)) <= 1.0e-9;
}

[[nodiscard]] std::uint64_t elapsed_nanoseconds(const std::int64_t started, const std::int64_t finished) noexcept {
    return finished > started ? static_cast<std::uint64_t>(finished - started) : 0U;
}

} // namespace

bool frame_kernel_item(const FrameBatchItem& item, const double device_scale) noexcept {
    FrameKernelInput input{};
    if (!frame_kernel_input(item, device_scale, input)) {
        return false;
    }
    return frame_route(input.kind) == FrameRoute::kernel && frame_kernel_takes(input);
}

FrameGenerator::FrameGenerator() = default;
FrameGenerator::~FrameGenerator() = default;

void FrameGenerator::set_image_source(const FrameImageSource source, const void* const context) noexcept {
    image_source_ = source;
    image_context_ = context;
}

void FrameGenerator::resolve_image(FrameKernelInput& input) {
    const bool pixels = input.kind == FrameRouteKind::pixels_other || input.kind == FrameRouteKind::pixels_in_place;
    const bool image = pixels && input.image.value != 0U && input.source.empty() && input.axis_aligned &&
                       input.map_b == 0.0 && input.map_c == 0.0 && input.map_a > 0.0 && input.map_d > 0.0;
    if (!image || image_source_ == nullptr) {
        return;
    }
    FrameImagePixels whole{};
    if (!image_source_(image_context_, input.image, 0U, 0U, whole) || whole.pixels.empty()) {
        return;
    }
    // A region: only its pixels, a view into the image's rows.
    const FramePixelRect region = input.image_region;
    if (!region.empty()) {
        const bool inside = !input.tiled && region.left >= 0 && region.top >= 0 &&
                            region.right <= static_cast<std::int64_t>(whole.width) &&
                            region.bottom <= static_cast<std::int64_t>(whole.height);
        if (!inside) {
            return;
        }
        const std::size_t first = static_cast<std::size_t>(region.top) * whole.row_bytes +
                                  static_cast<std::size_t>(region.left) * 4U;
        const std::uint32_t region_width = static_cast<std::uint32_t>(region.right - region.left);
        const std::uint32_t region_height = static_cast<std::uint32_t>(region.bottom - region.top);
        const std::size_t extent =
            static_cast<std::size_t>(region_height - 1U) * whole.row_bytes + static_cast<std::size_t>(region_width) * 4U;
        whole.pixels = whole.pixels.subspan(first, extent);
        whole.width = region_width;
        whole.height = region_height;
    }
    FrameImagePixels read = whole;
    if (input.tiled) {
        // A pattern's tile shows the image's pixels as they are (its
        // recorded source size, in shown_width x shown_height).
        if (whole.width != input.shown_width || whole.height != input.shown_height) {
            return;
        }
    } else {
        // Skia's drawImageRect of it, linear: one to one where its
        // rectangle's device edges are whole pixels its own size apart
        // (each pixel's centre then samples one image pixel whole).
        const double left = input.rect.x * input.map_a + input.map_e;
        const double top = input.rect.y * input.map_d + input.map_f;
        const double right = (input.rect.x + input.rect.width) * input.map_a + input.map_e;
        const double bottom = (input.rect.y + input.rect.height) * input.map_d + input.map_f;
        const bool whole_edges = whole_device_edge(left) && whole_device_edge(top) && whole_device_edge(right) &&
                                 whole_device_edge(bottom);
        if (whole_edges && stxlib::round_to_i64_saturated(right - left) == static_cast<std::int64_t>(whole.width) &&
            stxlib::round_to_i64_saturated(bottom - top) == static_cast<std::int64_t>(whole.height)) {
            input.left = stxlib::round_to_i64_saturated(left);
            input.top = stxlib::round_to_i64_saturated(top);
            input.one_to_one = true;
        } else {
            // Below its own size on either axis (and no larger on the
            // other) the painter draws the reduced copy at the device size
            // (SkiaRaster::Impl::downscaled_for), prepared at the settle.
            const double device_width = input.rect.width * static_cast<double>(static_cast<float>(input.map_a));
            const double device_height = input.rect.height * static_cast<double>(static_cast<float>(input.map_d));
            const bool shrinks = device_width >= 0.5 && device_height >= 0.5 &&
                                 device_width <= static_cast<double>(whole.width) &&
                                 device_height <= static_cast<double>(whole.height);
            const std::int64_t reduced_width = stxlib::round_to_i64_saturated(device_width);
            const std::int64_t reduced_height = stxlib::round_to_i64_saturated(device_height);
            const bool reduced = shrinks && (reduced_width != static_cast<std::int64_t>(whole.width) ||
                                             reduced_height != static_cast<std::int64_t>(whole.height));
            // A region shrunk has no reduced copy: Skia draws it.
            if (reduced && !region.empty()) {
                return;
            }
            if (reduced) {
                FrameImagePixels copy{};
                if (!image_source_(image_context_, input.image, static_cast<std::uint32_t>(reduced_width),
                                   static_cast<std::uint32_t>(reduced_height), copy) ||
                    copy.pixels.empty()) {
                    return;
                }
                read = copy;
            }
        }
    }
    input.source = read.pixels;
    input.source_width = read.width;
    input.source_height = read.height;
    input.source_row_bytes = read.row_bytes;
    input.solid = read.solid;
    if (!input.tiled) {
        input.own_size = Size{input.rect.width, input.rect.height};
    }
    held_images_.push_back(read.owner);
    plan_frame_image(input);
}

void FrameGenerator::resolve_sliced(FrameKernelInput& input) {
    if (input.sliced_raster == nullptr || !input.source.empty()) {
        return;
    }
    const PartRasterPixels leased = (*input.sliced_raster).lease();
    if (leased.raster == nullptr || !leased.assembled) {
        return;
    }
    const PartRaster& raster = *leased.raster;
    input.source = unchecked_view(raster.pixels());
    held_slices_.push_back(leased.assembled);
    plan_frame_image(input);
}

void FrameGenerator::resolve_live(FrameKernelInput& input) {
    const bool pixels = input.kind == FrameRouteKind::pixels_other || input.kind == FrameRouteKind::pixels_in_place;
    if (!pixels || input.live_surface == nullptr || !input.source.empty() || !input.axis_aligned ||
        input.map_b != 0.0 || input.map_c != 0.0 || !(input.map_a > 0.0) || !(input.map_d > 0.0)) {
        return;
    }
    LiveSurfaceFrame frame = (*input.live_surface).acquire_latest();
    if (!frame || frame.pixel_format() != LiveSurfacePixelFormat::bgra32_premultiplied_srgb || frame.width() == 0U ||
        frame.height() == 0U || frame.row_bytes() < static_cast<std::uint64_t>(frame.width()) * 4U) {
        return;
    }
    // The painter's pixel-exact test (live_surface_device_rect): the
    // destination mapped in float is the frame's size on whole pixels.
    const float scale_x = static_cast<float>(input.map_a);
    const float scale_y = static_cast<float>(input.map_d);
    const float x = static_cast<float>(input.rect.x);
    const float y = static_cast<float>(input.rect.y);
    const float left = x * scale_x + static_cast<float>(input.map_e);
    const float top = y * scale_y + static_cast<float>(input.map_f);
    const float right = (x + static_cast<float>(input.rect.width)) * scale_x + static_cast<float>(input.map_e);
    const float bottom = (y + static_cast<float>(input.rect.height)) * scale_y + static_cast<float>(input.map_f);
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) ||
        right - left != static_cast<float>(frame.width()) || bottom - top != static_cast<float>(frame.height()) ||
        left != std::floor(left) || top != std::floor(top)) {
        return;
    }
    const BorrowedSpan<std::byte> bytes = frame.pixels();
    const std::uint64_t needed =
        (static_cast<std::uint64_t>(frame.height()) - 1U) * frame.row_bytes() + static_cast<std::uint64_t>(frame.width()) * 4U;
    if (bytes.size() < needed) {
        return;
    }
    input.source = std::span<const std::uint8_t>(stxlib::byte_view<const std::uint8_t>(bytes.data()), bytes.size());
    input.source_width = frame.width();
    input.source_height = frame.height();
    input.source_row_bytes = static_cast<std::size_t>(frame.row_bytes());
    input.solid = frame.opaque();
    // Opaque at full opacity the painter copies the frame (writePixels, or
    // drawImageRect in kSrc); otherwise it blends it.
    input.replaces = frame.opaque() && input.opacity == 255U;
    input.left = static_cast<std::int64_t>(left);
    input.top = static_cast<std::int64_t>(top);
    input.own_size = Size{input.rect.width, input.rect.height};
    input.one_to_one = true;
    held_frames_.push_back(std::move(frame));
    plan_frame_image(input);
}

std::uint64_t frame_task_work(const FrameRouteKind kind, const bool stored, const std::uint64_t pixels) noexcept {
    const std::size_t index = static_cast<std::size_t>(kind);
    std::uint64_t cost = index < frame_route_kind_count ? frame_kind_cost[index] : frame_kind_cost[0];
    if (stored) {
        cost = frame_work_store;
    }
    return pixels * cost;
}

std::size_t frame_level_slots(const std::uint64_t work, const std::size_t tasks, const std::size_t processors) noexcept {
    const std::uint64_t quanta = work / frame_work_quantum;
    if (quanta < 2U || tasks < 2U || processors < 2U) {
        return 1U;
    }
    const std::uint64_t bound = std::min<std::uint64_t>(tasks, processors);
    const std::size_t slots = static_cast<std::size_t>(std::min<std::uint64_t>(quanta, bound));
    return slots;
}

std::size_t FrameGenerator::parallel_slots() const noexcept {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return 1U;
#else
    const std::size_t processors = stxlib::processor_count();
    const std::size_t slots = std::min<std::size_t>(processors, maximum_frame_tasks);
    return slots < 2U ? 1U : slots;
#endif
}

bool FrameGenerator::run_between_frames(const std::span<const AtomicTask> tasks) {
    // On the process's shared pool, its workers however few the tasks,
    // in turn behind a batch that holds it (run_shared_in_turn).
    const bool pooled = AtomicThreadPool::run_shared_in_turn(tasks);
    return pooled;
}

namespace {

// What draw_now's resolution added to the generator's held sources, let go
// when the call ends however it ends (held_images_, held_frames_ and
// held_slices_ hold the batch's during a draw, which the call leaves).
struct HeldSince final {
    std::vector<std::shared_ptr<const void>>& images;
    std::vector<LiveSurfaceFrame>& frames;
    std::vector<std::shared_ptr<const PartRaster>>& slices;
    std::size_t image_count{};
    std::size_t frame_count{};
    std::size_t slice_count{};

    HeldSince(std::vector<std::shared_ptr<const void>>& held_images, std::vector<LiveSurfaceFrame>& held_frames,
              std::vector<std::shared_ptr<const PartRaster>>& held_slices) noexcept
        : images(held_images), frames(held_frames), slices(held_slices), image_count(held_images.size()),
          frame_count(held_frames.size()), slice_count(held_slices.size()) {}
    HeldSince(const HeldSince&) = delete;
    HeldSince& operator=(const HeldSince&) = delete;
    HeldSince(HeldSince&&) = delete;
    HeldSince& operator=(HeldSince&&) = delete;
    // Shrinks only, so nothing allocates: each list back to its length when
    // made.
    ~HeldSince() {
        while (images.size() > image_count) {
            images.pop_back();
        }
        while (frames.size() > frame_count) {
            frames.pop_back();
        }
        while (slices.size() > slice_count) {
            slices.pop_back();
        }
    }
};

// An input's clip, given back when the call ends however it ends.
struct ClipGivenBack final {
    FrameKernelInput& input;
    Rect clip{};

    explicit ClipGivenBack(FrameKernelInput& held) noexcept : input(held), clip(held.clip) {}
    ClipGivenBack(const ClipGivenBack&) = delete;
    ClipGivenBack& operator=(const ClipGivenBack&) = delete;
    ClipGivenBack(ClipGivenBack&&) = delete;
    ClipGivenBack& operator=(ClipGivenBack&&) = delete;
    ~ClipGivenBack() { input.clip = clip; }
};

} // namespace

bool FrameGenerator::draw_now(FrameKernelInput& input, const FrameTarget& target) {
    const HeldSince held(held_images_, held_frames_, held_slices_);
    resolve_image(input);
    resolve_live(input);
    resolve_sliced(input);
    if (frame_route(input.kind) != FrameRoute::kernel || !frame_kernel_takes(input)) {
        return false;
    }
    FrameKernelScratch& scratch = worker(0U).scratch;
    const double band_bottom = static_cast<double>(target.height);
    if (!target.clipped) {
        const bool drawn = draw_frame_kernel_input(input, target, 0.0, band_bottom, scratch);
        return drawn;
    }
    // Each piece is the input under one clip rectangle: its clip set in
    // place and given back after (the input is 1 KB, and a copy per piece
    // per draw showed in the immediate path's profile).
    const ClipGivenBack given_back(input);
    bool first = true;
    for (const Rect rect : target.clip_rects) {
        input.clip = Rect::intersection(given_back.clip, rect);
        if (frame_kernel_area(input, target).empty()) {
            continue;
        }
        const bool drawn = draw_frame_kernel_input(input, target, 0.0, band_bottom, scratch);
        if (!drawn && first) {
            return false;
        }
        first = false;
    }
    return true;
}

std::uint64_t FrameGenerator::clip_masks_built() const noexcept {
    std::uint64_t total = 0U;
    for (const std::unique_ptr<FrameWorker>& entry : workers_) {
        total += (*entry).scratch.clip_masks_built;
    }
    return total;
}

std::uint64_t FrameGenerator::clip_masks_reused() const noexcept {
    std::uint64_t total = 0U;
    for (const std::unique_ptr<FrameWorker>& entry : workers_) {
        total += (*entry).scratch.clip_masks_reused;
    }
    return total;
}

FrameWorker& FrameGenerator::worker(const std::size_t slot) {
    while (workers_.size() <= slot) {
        workers_.push_back(std::make_unique<FrameWorker>());
    }
    return *workers_[slot];
}

void FrameGenerator::classify(const FrameBatch& batch) {
    const std::size_t count = batch.items.size();
    takes_.assign(count, 0U);
    input_of_.assign(count, frame_no_input);
    inputs_.clear();
    FrameKernelInput input{};
    for (std::size_t index = 0U; index < count; ++index) {
        if (!frame_kernel_input(batch.items[index], batch.scale, input)) {
            continue;
        }
        resolve_image(input);
        resolve_live(input);
        resolve_sliced(input);
        if (frame_route(input.kind) != FrameRoute::kernel || !frame_kernel_takes(input)) {
            continue;
        }
        takes_[index] = 1U;
        input_of_[index] = inputs_.size();
        inputs_.push_back(input);
    }
}

std::uint64_t FrameGenerator::draw(const FrameBatch& batch, const FrameTarget& target, Painter& painter) {
    held_images_.clear();
    held_frames_.clear();
    held_slices_.clear();
    FrameCorpusWriter* const corpus = frame_corpus_capture();
    const bool captured = corpus != nullptr && (*corpus).good();
    const std::uint64_t replayed =
        captured ? draw_captured(batch, target, painter, *corpus) : draw_batch(batch, target, painter);
    // The images and live frames the inputs read go back now: a lease held
    // past the frame would keep the producer's buffer.
    held_images_.clear();
    held_frames_.clear();
    held_slices_.clear();
    return replayed;
}

std::uint64_t FrameGenerator::draw_batch(const FrameBatch& batch, const FrameTarget& target, Painter& painter) {
    classify(batch);
    std::uint64_t replayed = 0U;
    const std::size_t count = batch.items.size();
    std::size_t index = 0U;
    std::size_t depth = 0U;
    while (index < count) {
        // What the default draws: anything inside a scope (but a shaped
        // clip at the batch's level that holds a kernel item), and every
        // item the kernels do not draw, up to the next kernel item at the
        // batch's level.
        const std::size_t start = index;
        std::size_t clip_end = index;
        while (index < count && !(depth == 0U && takes_[index] != 0U)) {
            if (depth == 0U && clip_scope_begin(batch.items[index])) {
                clip_end = scope_after(batch, index);
                if (holds_kernel_item(index, clip_end)) {
                    break;
                }
            }
            if (scope_begin(batch.items[index])) {
                ++depth;
            }
            if (scope_end(batch.items[index]) && depth > 0U) {
                --depth;
            }
            ++index;
        }
        if (index > start) {
            replayed += draw_default(painter, batch, start, index);
        }
        if (index < count && depth == 0U && takes_[index] == 0U) {
            // A shaped clip holding kernel items: those drawn by their
            // kernels under its coverage, the rest by the default under it.
            replayed += draw_clip_scope(batch, index, clip_end, target, painter);
            index = clip_end;
            continue;
        }
        // The kernel items that follow, within one plane: a segment's tasks
        // are ordered by level, and levels are counted per plane's list (an
        // item of a later plane at a lower level is still drawn after).
        const std::size_t kernels = index;
        const PaintPlane plane = index < count ? inputs_[input_of_[index]].plane : PaintPlane::control;
        while (index < count && takes_[index] != 0U && inputs_[input_of_[index]].plane == plane) {
            ++index;
        }
        if (index > kernels) {
            draw_segment(batch, kernels, index, target);
        }
    }
    return replayed;
}

void FrameGenerator::push_tasks(const std::size_t input_index, const std::uint32_t level, const std::size_t index,
                                const FrameTarget& target) {
    const FrameKernelInput& input = inputs_[input_index];
    FrameTask task{};
    task.input = input_index;
    task.level = level;
    task.order = (static_cast<std::uint32_t>(input.kind) << 24U);
    task.index = static_cast<std::uint32_t>(index);
    task.kind = input.kind;
    // The pixels it can change on this target (its box within its clip,
    // the damage, and the target), not its whole box: a level's size, which
    // decides whether it goes to the workers, is what it draws.
    const FramePixelRect area = frame_kernel_area(input, target);
    if (area.empty()) {
        return;
    }
    const Rect box{static_cast<double>(area.left), static_cast<double>(area.top),
                   static_cast<double>(area.right - area.left), static_cast<double>(area.bottom - area.top)};
    task.pixels = static_cast<std::uint64_t>(box.area());
    const bool stored = input.kind == FrameRouteKind::fill_store ||
                        (input.kind == FrameRouteKind::rect_fill && input.colour.alpha == 255U) ||
                        ((input.kind == FrameRouteKind::pixels_in_place || input.kind == FrameRouteKind::pixels_other) &&
                         input.solid && input.opacity == 255U);
    task.work = frame_task_work(input.kind, stored, task.pixels);
    task.band_top = box.y;
    task.band_bottom = box.bottom();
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
            band.work = frame_task_work(input.kind, stored, band.pixels);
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
            push_tasks(input_index, item.level, index, target);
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
            if (frame_kernel_area(piece, target).empty()) {
                continue;
            }
            inputs_.push_back(piece);
            push_tasks(inputs_.size() - 1U, item.level, index, target);
        }
    }
    if (batch.generated != nullptr) {
        (*batch.generated).kernel_items += end - begin;
    }
    std::stable_sort(tasks_.begin(), tasks_.end(), TaskBefore{});
    std::size_t level_begin = 0U;
    while (level_begin < tasks_.size()) {
        std::size_t level_end = level_begin + 1U;
        std::uint64_t work = tasks_[level_begin].work;
        while (level_end < tasks_.size() && tasks_[level_end].level == tasks_[level_begin].level) {
            work += tasks_[level_end].work;
            ++level_end;
        }
        run_level(target, level_begin, level_end, work, batch.generated);
        level_begin = level_end;
    }
}

void FrameGenerator::run_level(const FrameTarget& target, const std::size_t begin, const std::size_t end,
                               const std::uint64_t work, FrameGenerateCounts* const counts) {
    // The level's runs: consecutive tasks of one kind (bands of one item
    // stay one run).
    std::uint64_t runs = 0U;
    for (std::size_t index = begin; index < end; ++index) {
        if (index == begin || tasks_[index].kind != tasks_[index - 1U].kind) {
            ++runs;
        }
    }
    const std::size_t slots = frame_level_slots(work, end - begin, parallel_slots());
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
    // On the process's shared pool (owner, 2026-12-05), which runs every
    // slot once, there or here, and never waits for another caller.
    bool pooled = false;
    if (slots > 1U) {
        pooled = AtomicThreadPool::run_shared(std::span<const AtomicTask>(entries.data(), slots));
    } else {
        run_worker(workers_[0].get());
    }
    if (counts == nullptr) {
        return;
    }
    (*counts).runs += runs;
    if (pooled) {
        (*counts).runs_to_workers += runs;
    }
    for (std::size_t slot = 0U; slot < slots; ++slot) {
        (*counts).dropped += (*workers_[slot]).dropped;
    }
}

// The capture (frame_corpus.hpp): batch order, one item at a time; a
// shaped clip scope at the batch's level item by item under its clips, any
// other scope drawn whole by the default.
std::uint64_t FrameGenerator::draw_captured(const FrameBatch& batch, const FrameTarget& target, Painter& painter,
                                            FrameCorpusWriter& corpus) {
    std::uint64_t replayed = 0U;
    const std::size_t count = batch.items.size();
    corpus.begin_frame(target.width, target.height, batch.scale, target.opaque);
    std::size_t index = 0U;
    while (index < count) {
        const FrameBatchItem& item = batch.items[index];
        if (scope_begin(item)) {
            const std::size_t end = scope_after(batch, index);
            if (clip_scope_begin(item)) {
                replayed += capture_clip_scope(batch, index, end, target, painter, corpus);
            } else {
                replayed += draw_default(painter, batch, index, end);
            }
            index = end;
            continue;
        }
        replayed += capture_item(batch, index, target, painter, corpus, false);
        ++index;
    }
    return replayed;
}

std::uint64_t FrameGenerator::capture_clip_scope(const FrameBatch& batch, const std::size_t begin,
                                                 const std::size_t end, const FrameTarget& target, Painter& painter,
                                                 FrameCorpusWriter& corpus) {
    std::uint64_t replayed = 0U;
    open_clips_.clear();
    open_clip_ends_.clear();
    std::size_t index = begin;
    while (index < end) {
        const FrameBatchItem& item = batch.items[index];
        if (clip_scope_begin(item)) {
            const std::size_t after = scope_after(batch, index);
            const std::size_t closing = after - 1U;
            const bool closed = closing > index && scope_end(batch.items[closing]);
            open_clips_.push_back(index);
            open_clip_ends_.push_back(closed ? closing : scope_none);
            ++index;
            continue;
        }
        if (scope_end(item)) {
            if (!open_clips_.empty()) {
                open_clips_.pop_back();
                open_clip_ends_.pop_back();
            }
            ++index;
            continue;
        }
        if (scope_begin(item)) {
            // A group: its effect composites its content together, so it is
            // drawn whole, under the clips around it, and not captured.
            const std::size_t after = scope_after(batch, index);
            replayed += draw_scoped(painter, batch, index, after);
            index = after;
            continue;
        }
        replayed += capture_item(batch, index, target, painter, corpus, true);
        ++index;
    }
    return replayed;
}

bool FrameGenerator::holds_kernel_item(const std::size_t begin, const std::size_t end) const noexcept {
    for (std::size_t index = begin; index < end; ++index) {
        if (takes_[index] != 0U) {
            return true;
        }
    }
    return false;
}

std::uint64_t FrameGenerator::draw_clip_scope(const FrameBatch& batch, const std::size_t begin, const std::size_t end,
                                              const FrameTarget& target, Painter& painter) {
    std::uint64_t replayed = 0U;
    open_clips_.clear();
    open_clip_ends_.clear();
    std::size_t index = begin;
    while (index < end) {
        const FrameBatchItem& item = batch.items[index];
        if (clip_scope_begin(item)) {
            const std::size_t after = scope_after(batch, index);
            const std::size_t closing = after - 1U;
            const bool closed = closing > index && scope_end(batch.items[closing]);
            open_clips_.push_back(index);
            open_clip_ends_.push_back(closed ? closing : scope_none);
            ++index;
            continue;
        }
        if (scope_end(item)) {
            if (!open_clips_.empty()) {
                open_clips_.pop_back();
                open_clip_ends_.pop_back();
            }
            ++index;
            continue;
        }
        if (scope_begin(item)) {
            // A group, drawn whole under the clips around it.
            const std::size_t after = scope_after(batch, index);
            replayed += draw_scoped(painter, batch, index, after);
            index = after;
            continue;
        }
        if (takes_[index] != 0U) {
            // Kernel items of one plane, within one nesting of clips.
            const std::size_t kernels = index;
            const PaintPlane plane = inputs_[input_of_[index]].plane;
            while (index < end && takes_[index] != 0U && inputs_[input_of_[index]].plane == plane) {
                ++index;
            }
            draw_segment(batch, kernels, index, target);
            continue;
        }
        // The default's items, within one nesting of clips.
        const std::size_t start = index;
        while (index < end && takes_[index] == 0U && !scope_begin(batch.items[index]) &&
               !scope_end(batch.items[index])) {
            ++index;
        }
        replayed += draw_scoped(painter, batch, start, index);
    }
    return replayed;
}

std::uint64_t FrameGenerator::draw_scoped(Painter& painter, const FrameBatch& batch, const std::size_t first,
                                          const std::size_t last) {
    scoped_items_.clear();
    for (const std::size_t open : open_clips_) {
        scoped_items_.push_back(batch.items[open]);
    }
    for (std::size_t index = first; index < last; ++index) {
        scoped_items_.push_back(batch.items[index]);
    }
    for (std::size_t open = open_clip_ends_.size(); open > 0U; --open) {
        const std::size_t closing = open_clip_ends_[open - 1U];
        if (closing != scope_none) {
            scoped_items_.push_back(batch.items[closing]);
        }
    }
    FrameBatch part = batch;
    part.items = std::span<const FrameBatchItem>(scoped_items_.data(), scoped_items_.size());
    return painter.Painter::draw_frame(part);
}

std::uint64_t FrameGenerator::capture_item(const FrameBatch& batch, const std::size_t index, const FrameTarget& target,
                                           Painter& painter, FrameCorpusWriter& corpus, const bool scoped) {
    const FrameBatchItem& item = batch.items[index];
    FrameKernelInput input{};
    if (!frame_kernel_input(item, batch.scale, input)) {
        if (scoped) {
            return draw_scoped(painter, batch, index, index + 1U);
        }
        return draw_default(painter, batch, index, index + 1U);
    }
    resolve_image(input);
    resolve_live(input);
    resolve_sliced(input);
    const FramePixelRect area = frame_kernel_area(input, target);
    read_area(target, area, before_);
    const std::int64_t started = stxlib::IntervalTime::now().count_nanoseconds();
    const std::uint64_t commands =
        scoped ? draw_scoped(painter, batch, index, index + 1U) : draw_default(painter, batch, index, index + 1U);
    const std::int64_t finished = stxlib::IntervalTime::now().count_nanoseconds();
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
            drawn = draw_frame_kernel_input(input, target, 0.0, static_cast<double>(target.height), worker(0U).scratch);
        } else {
            // Once per clip rectangle it meets, as draw_segment.
            for (const Rect rect : target.clip_rects) {
                FrameKernelInput piece = input;
                piece.clip = Rect::intersection(input.clip, rect);
                if (frame_kernel_area(piece, target).empty()) {
                    continue;
                }
                if (!draw_frame_kernel_input(piece, target, 0.0, static_cast<double>(target.height),
                                             worker(0U).scratch)) {
                    drawn = false;
                }
            }
        }
        if (batch.generated != nullptr) {
            ++(*batch.generated).kernel_items;
            if (!drawn) {
                ++(*batch.generated).dropped;
            }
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
    return commands;
}

} // namespace gui_forms::render::frame

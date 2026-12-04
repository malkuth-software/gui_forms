#include "frame_generate.hpp"

#include "../../core/damage/device_damage/device_damage.hpp"
#include "../../core/display/chunk/display_chunk.hpp"
#include "../../core/display/paint_list/paint_list.hpp"
#include "gui_forms/engine/part_raster/part_raster.hpp"

#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/generator_kernels.hpp"

#include "include/core/SkPoint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"

#include <stxlib/threads.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

// Generate on the CPU raster (frame_generate.hpp).

namespace gui_forms::render::frame {

// One kernel draw: an item, or one band of rows of a large one. Plain,
// borrowing the batch's item and its chunk's list for one draw.
struct FrameTask final {
    const FrameBatchItem* item{};
    const detail::PaintList* list{};
    const detail::PaintItem* paint{};
    double batch_scale{1.0};
    // The device rows the task draws, [band_top, band_bottom).
    double band_top{};
    double band_bottom{};
    std::uint64_t pixels{};
    std::uint32_t level{};
    std::uint32_t order{};
    std::uint32_t index{};
    detail::PaintItemKind kind{detail::PaintItemKind::fill};
};

// One task slot's scratch and its share of a level: tasks first, first +
// stride, ... below end. Owned by the generator, reused across frames.
struct FrameWorker final {
    stx_skia::kernels::CoverageScratch coverage{};
    const FrameTarget* target{};
    const FrameTask* tasks{};
    std::size_t first{};
    std::size_t end{};
    std::size_t stride{1U};
    std::uint64_t dropped{};
};

namespace {

[[nodiscard]] bool whole_pixel(const double value) noexcept {
    return std::isfinite(value) && std::fabs(value - std::round(value)) <= 1.0e-6;
}

[[nodiscard]] stx_skia::blit::StraightColour straight(const Color color) noexcept {
    const stx_skia::blit::StraightColour colour{color.red, color.green, color.blue, color.alpha};
    return colour;
}

// The device origin of the item's picture.
[[nodiscard]] Point picture_origin(const FrameBatchItem& item, const double batch_scale) noexcept {
    return Point{item.frame.origin.x * batch_scale, item.frame.origin.y * batch_scale};
}

// The task's clip: the item's batch clip in device pixels, within the clip
// the picture drew the item under (PaintItem::clip, in the picture's device
// space, placed at the picture's origin), its band and the target.
[[nodiscard]] std::optional<stx_skia::blit::BlitClip> task_clip(const FrameTask& task, const FrameTarget& target) {
    const Rect clip = (*task.item).clip;
    const double scale = task.batch_scale;
    const Point origin = picture_origin(*task.item, scale);
    const Rect own = (*task.paint).clip;
    const double left = std::max({clip.x * scale, own.x + origin.x, 0.0});
    const double top = std::max({clip.y * scale, own.y + origin.y, task.band_top, 0.0});
    const double right = std::min({clip.right() * scale, own.right() + origin.x, static_cast<double>(target.width)});
    const double bottom = std::min({clip.bottom() * scale, own.bottom() + origin.y, task.band_bottom,
                                    static_cast<double>(target.height)});
    if (!(right > left) || !(bottom > top)) return std::nullopt;
    stx_skia::blit::ClipShape shape{};
    shape.rect = stx_skia::blit::ClipArea{left, top, right - left, bottom - top};
    return stx_skia::blit::clip_of_shape(shape);
}

// Draws one task. False when a kernel refused it (counted dropped).
[[nodiscard]] bool draw_task(const FrameTask& task, FrameWorker& worker) {
    const FrameTarget& frame_target = *worker.target;
    const stx_skia::blit::BlitTarget target{frame_target.pixels, frame_target.row_bytes, frame_target.width,
                                            frame_target.height, frame_target.opaque};
    const std::optional<stx_skia::blit::BlitClip> clip = task_clip(task, frame_target);
    // Nothing of it within the target and its clip: drawn, as nothing.
    if (!clip) return true;
    const detail::PaintItem& paint = *task.paint;
    const detail::PaintList& list = *task.list;
    const Point origin = picture_origin(*task.item, task.batch_scale);
    switch (paint.kind) {
    case detail::PaintItemKind::fill: {
        const Rect box{paint.box.x + origin.x, paint.box.y + origin.y, paint.box.width, paint.box.height};
        stx_skia::blit::ScaledStoreRow row{};
        row.rect = stx_skia::blit::FixedRect{std::llround(box.x * 256.0), std::llround(box.y * 256.0),
                                             std::llround(box.right() * 256.0), std::llround(box.bottom() * 256.0)};
        row.pixel = stx_skia::blit::premultiplied_word(straight(list.fill(paint).color));
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::store_scaled(target, *clip, std::span<const stx_skia::blit::ScaledStoreRow>(&row, 1U));
        return status == stx_skia::blit::BlitStatus::success;
    }
    case detail::PaintItemKind::pixels: {
        const detail::PixelsPayload& pixels = list.pixels(paint);
        const PartRaster& raster = *pixels.part_raster;
        const std::span<const std::uint8_t> bytes = raster.pixels();
        const stx_skia::blit::PixelSource source{bytes, raster.extent().width, raster.extent().height,
                                                 raster.row_bytes()};
        const std::int64_t left = std::llround(pixels.destination.x + paint.map.e + origin.x);
        const std::int64_t top = std::llround(pixels.destination.y + paint.map.f + origin.y);
        stx_skia::blit::BlitStatus status = stx_skia::blit::BlitStatus::invalid_geometry;
        if (paint.replaces()) {
            const stx_skia::blit::CopyRow row{source, left, top};
            status = stx_skia::blit::copy_rows(target, *clip, std::span<const stx_skia::blit::CopyRow>(&row, 1U));
        } else {
            stx_skia::blit::PixelsRow row{};
            row.source = source;
            row.left = left;
            row.top = top;
            row.opacity = stx_skia::blit::opacity_byte(pixels.opacity);
            row.solid = paint.solid() || raster.opaque();
            const PartRasterInterior interior = raster.opaque_interior();
            row.solid_interior = stx_skia::blit::PixelRect{interior.left, interior.top, interior.right,
                                                           interior.bottom};
            status = stx_skia::blit::blend_pixels(target, *clip, std::span<const stx_skia::blit::PixelsRow>(&row, 1U));
        }
        return status == stx_skia::blit::BlitStatus::success;
    }
    case detail::PaintItemKind::coverage: {
        const detail::CoveragePayload& coverage = list.coverage(paint);
        const detail::CoverageMask& mask = *coverage.mask;
        stx_skia::blit::CoverageRow row{};
        row.coverage = stx_skia::blit::CoverageSource{
            std::span<const std::uint8_t>(mask.coverage.data(), mask.coverage.size()),
            static_cast<std::uint32_t>(mask.width), static_cast<std::uint32_t>(mask.height),
            static_cast<std::size_t>(mask.stride), std::llround(coverage.origin.x + paint.map.e + origin.x),
            std::llround(coverage.origin.y + paint.map.f + origin.y)};
        row.colour = straight(coverage.color);
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::blend_coverage(target, *clip, std::span<const stx_skia::blit::CoverageRow>(&row, 1U));
        return status == stx_skia::blit::BlitStatus::success;
    }
    case detail::PaintItemKind::shape: {
        // As the painter draws it (SkiaRaster's fill_rect and
        // fill_rounded_rect_corners): the device edges snapped to whole
        // pixels, halves upward (owner decision L-Q8); a rectangle filled
        // without antialiasing, a rounded rectangle's corners, each held to
        // half the shorter side, antialiased.
        const detail::ShapePayload& shape = list.shape(paint);
        const detail::PaintGeometry& geometry = shape.geometry;
        const Rect own = geometry.rect;
        if (!own.finite()) return true;
        const double scale_x = paint.map.a;
        const double scale_y = paint.map.d;
        const double offset_x = paint.map.e + origin.x;
        const double offset_y = paint.map.f + origin.y;
        SkRect device = SkRect::MakeLTRB(
            static_cast<SkScalar>(detail::snap_device_edge(own.x * scale_x + offset_x)),
            static_cast<SkScalar>(detail::snap_device_edge(own.y * scale_y + offset_y)),
            static_cast<SkScalar>(detail::snap_device_edge((own.x + own.width) * scale_x + offset_x)),
            static_cast<SkScalar>(detail::snap_device_edge((own.y + own.height) * scale_y + offset_y)));
        device.sort();
        if (device.isEmpty()) return true;
        SkRRect rrect{};
        stx_skia::kernels::Edges edges = stx_skia::kernels::Edges::hard;
        if (geometry.outline == detail::PaintOutline::rounded_rect) {
            if (own.empty()) return true;
            const double limit = std::max(0.0, std::min(own.width, own.height) * 0.5);
            const PaintCornerRadii& radii = geometry.radii;
            const std::array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
            const double half_width = static_cast<double>(device.width()) * 0.5;
            const double half_height = static_cast<double>(device.height()) * 0.5;
            std::array<SkVector, 4> corners{};
            for (std::size_t corner = 0U; corner < corners.size(); ++corner) {
                const double bounded = std::clamp(written[corner], 0.0, limit);
                corners[corner] = SkVector::Make(
                    static_cast<SkScalar>(std::clamp(std::fabs(scale_x) * bounded, 0.0, half_width)),
                    static_cast<SkScalar>(std::clamp(std::fabs(scale_y) * bounded, 0.0, half_height)));
            }
            rrect.setRectRadii(device, corners.data());
            edges = stx_skia::kernels::Edges::antialiased;
        } else {
            rrect.setRect(device);
        }
        // The area: the item's box on the target, within its clip, outward
        // to whole pixels.
        const Rect box{paint.box.x + origin.x, paint.box.y + origin.y, paint.box.width, paint.box.height};
        const Rect clip_rect = (*task.item).clip;
        const double left = std::max({std::floor(box.x) - 1.0, std::floor(clip_rect.x * task.batch_scale), 0.0});
        const double top =
            std::max({std::floor(box.y) - 1.0, std::floor(clip_rect.y * task.batch_scale), task.band_top, 0.0});
        const double right = std::min({std::ceil(box.right()) + 1.0, std::ceil(clip_rect.right() * task.batch_scale),
                                       static_cast<double>(frame_target.width)});
        const double bottom = std::min({std::ceil(box.bottom()) + 1.0, std::ceil(clip_rect.bottom() * task.batch_scale),
                                        task.band_bottom, static_cast<double>(frame_target.height)});
        if (!(right > left) || !(bottom > top)) return true;
        const SkIRect area = SkIRect::MakeLTRB(static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                                               static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom));
        const std::size_t area_pixels = static_cast<std::size_t>(area.width()) * static_cast<std::size_t>(area.height());
        if (worker.coverage.area_capacity() < area_pixels) worker.coverage.reserve(area_pixels, 0U);
        const stx_skia::kernels::GeneratorStatus made = stx_skia::kernels::rrect_coverage(
            stx_skia::kernels::identity_map(), rrect, edges, area, worker.coverage);
        if (made == stx_skia::kernels::GeneratorStatus::nothing) return true;
        if (made != stx_skia::kernels::GeneratorStatus::written) return false;
        stx_skia::blit::CoverageRow row{};
        row.coverage = stx_skia::kernels::coverage_source(worker.coverage.view());
        row.colour = straight(shape.color);
        const stx_skia::blit::BlitStatus status =
            stx_skia::blit::blend_coverage(target, *clip, std::span<const stx_skia::blit::CoverageRow>(&row, 1U));
        return status == stx_skia::blit::BlitStatus::success;
    }
    default:
        return false;
    }
}

// A worker's share of a level, on whichever thread the pool gives it.
void run_worker(void* const context) noexcept {
    FrameWorker& worker = *static_cast<FrameWorker*>(context);
    for (std::size_t index = worker.first; index < worker.end; index += worker.stride) {
        bool drawn = false;
        try {
            drawn = draw_task(worker.tasks[index], worker);
        } catch (...) {
            // Out of memory reserving scratch: the item is not drawn.
            drawn = false;
        }
        if (!drawn) ++worker.dropped;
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

// The plane of a kernel item's paint item (frame_kernel_item held).
[[nodiscard]] PaintPlane item_plane(const FrameBatchItem& item) noexcept {
    const detail::PaintList& list = (*item.chunk).paint_list();
    return list.item(item.paint_index).plane;
}

} // namespace

bool frame_kernel_item(const FrameBatchItem& item, const double device_scale) noexcept {
    if (item.kind != FrameBatchItemKind::paint_item || item.chunk == nullptr) return false;
    const detail::PaintList& list = (*item.chunk).paint_list();
    if (item.paint_index >= list.size()) return false;
    const detail::PaintItem& paint = list.item(item.paint_index);
    if (paint.clip_shape != detail::no_paint_index || !paint.map.axis_aligned() || !paint.map.finite()) return false;
    const Point origin = picture_origin(item, device_scale);
    switch (paint.kind) {
    case detail::PaintItemKind::fill:
        // Only a fill that replaces: store writes it.
        return paint.replaces();
    case detail::PaintItemKind::pixels: {
        const detail::PixelsPayload& pixels = list.pixels(paint);
        if (pixels.source != detail::PixelSource::part_raster || !pixels.part_raster) return false;
        if (!pixels.source_region.empty() || paint.map.a != 1.0 || paint.map.d != 1.0) return false;
        // One raster pixel per device pixel, on whole pixels: a raster
        // stretched over another size than its own is resampled, which the
        // kernels do not do.
        const double picture_scale = device_scale * item.frame.scale;
        const PartRaster& raster = *pixels.part_raster;
        if (std::fabs(raster.scale().value - picture_scale) > 1.0e-9) return false;
        if (!pixels.in_place) {
            // The map is the identity's scale here (checked above): the
            // item's own units are device pixels.
            const double width = static_cast<double>(raster.extent().width);
            const double height = static_cast<double>(raster.extent().height);
            if (std::fabs(pixels.destination.width - width) > 1.0e-6 ||
                std::fabs(pixels.destination.height - height) > 1.0e-6) {
                return false;
            }
        }
        return whole_pixel(pixels.destination.x + paint.map.e + origin.x) &&
               whole_pixel(pixels.destination.y + paint.map.f + origin.y);
    }
    case detail::PaintItemKind::coverage: {
        const detail::CoveragePayload& coverage = list.coverage(paint);
        if (!coverage.mask || paint.map.a != 1.0 || paint.map.d != 1.0) return false;
        const detail::CoverageMask& mask = *coverage.mask;
        if (mask.width <= 0 || mask.height <= 0 || mask.stride < mask.width) return false;
        if (mask.coverage.size() < static_cast<std::size_t>(mask.stride) * static_cast<std::size_t>(mask.height)) {
            return false;
        }
        return whole_pixel(coverage.origin.x + paint.map.e + origin.x) &&
               whole_pixel(coverage.origin.y + paint.map.f + origin.y);
    }
    case detail::PaintItemKind::shape: {
        const detail::ShapePayload& shape = list.shape(paint);
        return !shape.stroked && (shape.geometry.outline == detail::PaintOutline::rect ||
                                  shape.geometry.outline == detail::PaintOutline::rounded_rect);
    }
    default:
        return false;
    }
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
    } catch (...) {
        // No pool: every level runs on the calling thread.
        pool_.reset();
    }
    return pool_.get();
#endif
}

std::uint64_t FrameGenerator::draw(const FrameBatch& batch, const FrameTarget& target, Painter& painter) {
    std::uint64_t replayed = 0U;
    const std::size_t count = batch.items.size();
    std::size_t index = 0U;
    std::size_t depth = 0U;
    while (index < count) {
        // What the default draws: anything inside a scope, and every item
        // the kernels do not draw, up to the next kernel item at the
        // batch's level.
        const std::size_t start = index;
        while (index < count && !(depth == 0U && frame_kernel_item(batch.items[index], batch.scale))) {
            if (scope_begin(batch.items[index])) ++depth;
            if (scope_end(batch.items[index]) && depth > 0U) --depth;
            ++index;
        }
        if (index > start) {
            FrameBatch part = batch;
            part.items = batch.items.subspan(start, index - start);
            part.stale = batch.stale.size() >= index ? batch.stale.subspan(start, index - start)
                                                     : std::span<std::uint8_t>{};
            replayed += painter.Painter::draw_frame(part);
        }
        // The kernel items that follow, within one plane: a segment's tasks
        // are ordered by level, and levels are counted per plane's list (an
        // item of a later plane at a lower level is still drawn after).
        const std::size_t kernels = index;
        const PaintPlane plane = index < count ? item_plane(batch.items[index]) : PaintPlane::control;
        while (index < count && frame_kernel_item(batch.items[index], batch.scale) &&
               item_plane(batch.items[index]) == plane) {
            ++index;
        }
        if (index > kernels) draw_segment(batch, kernels, index, target);
    }
    return replayed;
}

void FrameGenerator::draw_segment(const FrameBatch& batch, const std::size_t begin, const std::size_t end,
                                  const FrameTarget& target) {
    tasks_.clear();
    for (std::size_t index = begin; index < end; ++index) {
        const FrameBatchItem& item = batch.items[index];
        const detail::PaintList& list = (*item.chunk).paint_list();
        const detail::PaintItem& paint = list.item(item.paint_index);
        FrameTask task{};
        task.item = &item;
        task.list = &list;
        task.paint = &paint;
        task.batch_scale = batch.scale;
        task.level = item.level;
        task.order = (static_cast<std::uint32_t>(paint.kind) << 24U);
        task.index = static_cast<std::uint32_t>(index);
        task.kind = paint.kind;
        const Point origin = picture_origin(item, batch.scale);
        const Rect box{paint.box.x + origin.x, paint.box.y + origin.y, paint.box.width, paint.box.height};
        task.pixels = static_cast<std::uint64_t>(std::max(box.area(), 0.0));
        task.band_top = std::floor(box.y);
        task.band_bottom = std::ceil(box.bottom());
        // A large store or copy: bands of rows, one task each.
        const bool bandable = paint.kind == detail::PaintItemKind::fill ||
                              (paint.kind == detail::PaintItemKind::pixels && paint.replaces());
        if (bandable && task.pixels > minimum_banded_item_pixels && box.height >= 2.0) {
            const std::size_t bands = std::min<std::size_t>(
                maximum_frame_tasks, static_cast<std::size_t>(task.pixels / minimum_banded_item_pixels) + 1U);
            const double rows = task.band_bottom - task.band_top;
            const double step = std::ceil(rows / static_cast<double>(bands));
            for (double top = task.band_top; top < task.band_bottom; top += step) {
                FrameTask band = task;
                band.band_top = top;
                band.band_bottom = std::min(top + step, task.band_bottom);
                band.pixels = static_cast<std::uint64_t>((band.band_bottom - band.band_top) * box.width);
                tasks_.push_back(band);
            }
            continue;
        }
        tasks_.push_back(task);
    }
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
    while (workers_.size() < std::max<std::size_t>(slots, 1U)) workers_.push_back(std::make_unique<FrameWorker>());
    std::array<AtomicTask, maximum_frame_tasks> entries{};
    for (std::size_t slot = 0U; slot < slots; ++slot) {
        FrameWorker& worker = *workers_[slot];
        worker.target = &target;
        worker.tasks = tasks_.data();
        worker.first = begin + slot;
        worker.end = end;
        worker.stride = slots;
        worker.dropped = 0U;
        entries[slot] = AtomicTask{&run_worker, &worker};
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

} // namespace gui_forms::render::frame

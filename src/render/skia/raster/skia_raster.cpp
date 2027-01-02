#include "../../../core/collections/vector.hpp"
#include "skia_raster.hpp"
#include "../../frame/frame_generate.hpp"
#include "paint_product_maker_skia.hpp"
#include "stxlib/math.hpp"
#include "stxlib/require.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/types/linear_light/linear_light.hpp"
#include "gui_forms/types/linear_light/linear_light_stops.hpp"
#include "gui_forms/paint_framebuffer.hpp"

#include "gui_forms/live_surface.hpp"
#include "skia_map_scale.hpp"
#include "skia_paint_path.hpp"
#include "retained_products.hpp"
#include "../../../core/resources/bundled_images/bundled_images.hpp"
#include "../../../platform/library_files.hpp"

#include "../../text/shaping/bundled_face_loader.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "../../text/shaping/text_shape_engine.hpp"
#include "../../text/shaping/reusable_shape_workspace.hpp"
#include "../../text/glyph_run/glyph_run_raster.hpp"
#include "../../../core/text/composite/text_composite.hpp"
#include "../../../core/text/composite/clip_mask.hpp"
#include "../../../core/display/paint_list/paint_list.hpp"
#include "../../../core/image/resource_pixels.hpp"
#include "../../../core/image/png_writer.hpp"
#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../../core/engine/primitives/material/material_raster.hpp"
#include "../../../core/display/group_effect/group_effect.hpp"
#include "gui_forms/surface_material/paint_group_effect/paint_group_effect.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../../core/host/windowing/screen_extent.hpp"
#include "stxlib/growable_block.hpp"
#include "../../../core/theme/theme/material_layers.hpp"
#include "../../../core/types/painter/text_turn.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRegion.h"
#include "include/core/SkRRect.h"
#include "include/core/SkStream.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkShaderMaskFilter.h"
#include "include/effects/SkGradient.h"
#include "stx_skia/blit_kernels.hpp"
#include "stx_skia/process_scope.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/detail/storage_growth.hpp"
#include "stxlib/rounding.hpp"
#if defined(STXLIB_MINMALLOCPP_FIXED_REGION)
#include "stxlib/fixed_region.hpp"
#endif

#include <stxlib/conv.hpp>
#include <stxlib/files.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/optional.hpp>
#include <stxlib/result.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <cmath>
#include <cstddef>
#include <exception>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gui_forms::render {
namespace {

// Skia's process state (its caches, singletons and SkOnce results, filled
// under its own locks) is kept for the process: stx_skia opens STXlib's
// process scope wherever it fills it (stx_skia/process_scope.hpp), so a
// managed thread's draw never leaves the process holding its arena. The
// same scope spans every SkMutex hold, so it is also a foreign lock
// (stxlib::ForeignLockScope): a ManagedThread is never taken at a safe
// point while it holds one, so no kill strands Skia's locks.
struct SkiaProcessScope final {
    stxlib::ProcessHeapScope heap;
    stxlib::ForeignLockScope foreign;
};
static_assert(sizeof(SkiaProcessScope) <= 8U && alignof(SkiaProcessScope) <= 8U,
              "stx_skia's scope storage holds STXlib's scopes");

void open_skia_process_scope(void* const storage) noexcept {
    static_cast<void>(::new (storage) SkiaProcessScope());
}

void close_skia_process_scope(void* const storage) noexcept {
    SkiaProcessScope& held = *std::launder(static_cast<SkiaProcessScope*>(storage));
    held.~SkiaProcessScope();
}

bool install_skia_process_scope() noexcept {
    stx_skia::ProcessScopeHooks hooks;
    hooks.open = &open_skia_process_scope;
    hooks.close = &close_skia_process_scope;
    stx_skia::set_process_scope_hooks(hooks);
    return true;
}

// The images that ship with GUI.Forms (bundled_images.hpp), decoded once for
// the process and shared by every raster: a raster keeps a reference to the
// decoded image, not a copy of its pixels, so a window light of 1720 x 1080
// is held once however many windows draw it. A record with `decoded` false
// is an image that could not be decoded.
struct BundledDecoded final {
    std::uint64_t content_hash{};
    sk_sp<SkImage> image;
    bool opaque{};
    bool decoded{};
};

// One bundled image, decoded to the rasters' premultiplied BGRA8.
BundledDecoded decode_bundled(const ImageResourceView& resource) {
    BundledDecoded record{};
    const SkImageInfo info = SkImageInfo::Make(static_cast<std::int32_t>(resource.metadata.width),
                                               static_cast<std::int32_t>(resource.metadata.height), kBGRA_8888_SkColorType,
                                               kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    const std::size_t row_bytes = info.minRowBytes();
    const std::optional<std::size_t> bytes = info.checkedByteSize(row_bytes);
    if (bytes && *bytes == resource.metadata.decoded_byte_count &&
        resource.metadata.width <= static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) &&
        resource.metadata.height <= static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        sk_sp<SkData> pixels = SkData::MakeUninitialized(*bytes);
        gui_forms::image::ResourcePixelDecoder decoder{};
        const gui_forms::image::PixelTarget target{gui_forms::image::PixelOrder::bgra,
                                                   gui_forms::image::PixelAlpha::premultiplied};
        const std::span<std::byte> view(static_cast<std::byte*>((*pixels).writable_data()), *bytes);
        const gui_forms::image::ResourcePixelResult result = decoder.decode(resource, target, view, row_bytes);
        if (result.error == gui_forms::image::ResourcePixelError::none && result.width == resource.metadata.width &&
            result.height == resource.metadata.height) {
            record.image = SkImages::RasterFromData(info, pixels, row_bytes);
            record.opaque = result.every_pixel_opaque;
            record.content_hash = resource.content_hash;
            record.decoded = static_cast<bool>(record.image);
        }
    }
    return record;
}

// The decode of bundled image `image`, or a record not decoded for an id
// that names none.
BundledDecoded decode_bundled_image(const ImageId image) {
    const stxlib::Optional<ImageResourceView> resource = gui_forms::detail::bundled_image_view(image);
    if (resource.absent()) {
        return BundledDecoded{};
    }
    BundledDecoded decoded = decode_bundled(*resource.value());
    return decoded;
}

// Each bundled image's decode, in a slot of its own (bundled_image_slot): a
// function-local static per slot, built by the language's once-only
// initialization (process_static.hpp) when a raster first synchronizes with
// the image named (SkiaRaster::synchronize_images walks
// named_bundled_image_ids), and read-only after, so rasters on any thread
// read it without a lock. A slot's id is fixed (the tag and the slot), so
// the first caller's id is every caller's. An image no theme names is never
// decoded: the first-paint audit (2026-12-05) found the table built in full
// at every program's first frame, 125 to 150 ms and 37 MB on the M4, for
// images only the candy theme draws.
using HeldBundledDecoded = gui_forms::detail::ProcessStatic<const BundledDecoded>;
static_assert(std::is_trivially_destructible_v<HeldBundledDecoded>);

template <std::size_t Slot>
const BundledDecoded& bundled_slot(const ImageId image) {
    static const HeldBundledDecoded held{decode_bundled_image, image};
    return held.get();
}

using BundledSlot = const BundledDecoded& (*)(ImageId);

template <std::size_t... Slots>
constexpr std::array<BundledSlot, sizeof...(Slots)> bundled_slot_table(std::index_sequence<Slots...>) noexcept {
    const std::array<BundledSlot, sizeof...(Slots)> table{{&bundled_slot<Slots>...}};
    return table;
}

constexpr std::array<BundledSlot, gui_forms::detail::maximum_bundled_images> bundled_slots =
    bundled_slot_table(std::make_index_sequence<gui_forms::detail::maximum_bundled_images>{});

// The decoded bundled image `image`, or null for one that is not shipped or
// could not be decoded. Never destroyed (rule 1: no static is destroyed at
// exit): a raster may draw during static destruction.
const BundledDecoded* bundled_decoded(const ImageId image) {
    const std::size_t slot = gui_forms::detail::bundled_image_slot(image);
    if (slot >= bundled_slots.size()) {
        return nullptr;
    }
    const BundledDecoded& decoded = bundled_slots[slot](image);
    if (!decoded.decoded) {
        return nullptr;
    }
    return &decoded;
}

// One registry image's decode ahead of the image walk (decode_ahead): the
// resource, the raster's layout for it, and on success its pixels and the
// decoder's result. `done` is false until the decode succeeded; a job not
// done is decoded by the walk as before.
struct DecodeAhead final {
    ImageResourceView resource{};
    SkImageInfo info{};
    std::size_t row_bytes{};
    std::size_t bytes{};
    sk_sp<SkData> pixels{};
    gui_forms::image::ResourcePixelResult result{};
    bool done{};
};

// A registry image's decode as a task of the batch, with an owned decoder
// of its own. A failure (out of memory) leaves the job not done: the walk
// decodes it again and reports the failure at its edge.
void decode_ahead_task(void* context) noexcept {
    DecodeAhead& job = *static_cast<DecodeAhead*>(context);
    try {
        job.pixels = SkData::MakeUninitialized(job.bytes);
        gui_forms::image::ResourcePixelDecoder decoder{};
        const gui_forms::image::PixelTarget target{gui_forms::image::PixelOrder::bgra,
                                                   gui_forms::image::PixelAlpha::premultiplied};
        const std::span<std::byte> view(static_cast<std::byte*>((*job.pixels).writable_data()), job.bytes);
        job.result = decoder.decode(job.resource, target, view, job.row_bytes);
        job.done = true;
    } catch (const std::exception&) {
        job.pixels.reset();
    }
}

// One bundled image's decode as a task of a batch (decode_ahead):
// its slot's once-only initialization runs on the worker. A decode that
// fails there (out of memory) leaves the slot uninitialized, and the
// synchronizing thread's own read decodes it again and reports the failure
// at its edge.
void decode_bundled_task(void* context) noexcept {
    const ImageId image = *static_cast<const ImageId*>(context);
    try {
        static_cast<void>(bundled_decoded(image));
    } catch (const std::exception&) {
        // Decoded again, or failed, on the synchronizing thread.
    }
}

// Every raster is premultiplied BGRA8 (SK2), which stx_skia's build makes
// Skia's native order on every host so that fills take its N32 blitters.
static_assert(kN32_SkColorType == kBGRA_8888_SkColorType, "stx_skia must be built with SK_R32_SHIFT=16");

SkColor to_sk_color(Color color) noexcept {
    return SkColorSetARGB(color.alpha, color.red, color.green, color.blue);
}

// Copies the device pixels two surfaces share, their top-left overlap, from
// `previous` into `replacement` row by row (SkiaRaster::resize at an
// unchanged scale). Both are premultiplied BGRA8 surfaces of distinct
// storage; `replacement` is clear outside the overlap. False, copying
// nothing, when either surface's pixels cannot be addressed.
bool carry_overlap(SkSurface& previous, SkSurface& replacement) noexcept {
    const std::optional<SkPixmap> source = previous.peekPixels();
    const std::optional<SkPixmap> target = replacement.peekPixels();
    if (!source || !target) {
        return false;
    }
    if ((*source).colorType() != (*target).colorType()) {
        return false;
    }
    const std::int32_t columns = std::min((*source).width(), (*target).width());
    const std::int32_t rows = std::min((*source).height(), (*target).height());
    if (columns <= 0 || rows <= 0) {
        return false;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(columns) * 4U;
    const std::byte* const from = static_cast<const std::byte*>((*source).addr());
    std::byte* const to = static_cast<std::byte*>((*target).writable_addr());
    if (from == nullptr || to == nullptr) {
        return false;
    }
    for (std::int32_t row = 0; row < rows; ++row) {
        const std::size_t source_offset = static_cast<std::size_t>(row) * (*source).rowBytes();
        const std::size_t target_offset = static_cast<std::size_t>(row) * (*target).rowBytes();
        std::memcpy(to + target_offset, from + source_offset, row_bytes);
    }
    return true;
}

// The rows a window raster commits or gives back at a time.
constexpr std::size_t raster_band_rows = 16U;

// Clears what a resize in place exposed, of a `width` x `height` BGRA8
// raster whose rows are `row_bytes` apart: the columns past `kept_width` of
// the first `kept_height` rows, and every row from `kept_height` on. The
// bytes there are an earlier, larger extent's, or zero. And the bytes past
// `width`, so that the bytes between a row's end and the next row read zero,
// as a fresh raster's do: whoever reads byte_size() bytes reads the same
// bytes for the same frame. A kept row is clear past the previous extent's
// `previous_width`; a row from `kept_height` on last held an extent up to
// `widest` wide (an earlier, taller one), so it is cleared that far.
void clear_exposed(stxlib::Byte* const pixels, const std::size_t row_bytes, const std::int32_t width,
                   const std::int32_t height, const std::int32_t kept_width, const std::int32_t kept_height,
                   const std::int32_t previous_width, const std::int32_t widest) noexcept {
    const std::int32_t kept_to = std::max(width, previous_width);
    const std::int32_t exposed_to = std::max(width, widest);
    for (std::int32_t row = 0; row < height; ++row) {
        stxlib::Byte* const line = pixels + static_cast<std::size_t>(row) * row_bytes;
        const bool kept = row < kept_height;
        const std::int32_t from = kept ? std::clamp(kept_width, 0, width) : 0;
        const std::int32_t to = kept ? kept_to : exposed_to;
        if (from < to) {
            std::memset(line + static_cast<std::size_t>(from) * 4U, 0, static_cast<std::size_t>(to - from) * 4U);
        }
    }
}

// Reserves a window raster's block for `width` x `height` device pixels or
// the largest screen at scale 2, whichever is larger in each direction,
// committing the bands `height` rows need. A window in a page element (the
// web) reserves for `width` x `height` alone: its element at the page's
// scale is the largest it is, and a larger element takes a new block
// (replace_surface). False, reserving nothing, when the sizes overflow or
// the reservation is refused.
bool reserve_raster_pixels(const std::int32_t width, const std::int32_t height, stxlib::GrowableBlock& block,
                           std::size_t& row_bytes) noexcept {
    std::size_t columns = static_cast<std::size_t>(width);
    std::size_t rows = static_cast<std::size_t>(height);
    if (!gui_forms::detail::windows_in_page_elements()) {
        const Size screen = gui_forms::detail::largest_screen_size();
        constexpr double largest = static_cast<double>(std::numeric_limits<std::int32_t>::max());
        const double screen_width =
            std::min(std::ceil(screen.width * gui_forms::detail::raster_reservation_scale), largest);
        const double screen_height =
            std::min(std::ceil(screen.height * gui_forms::detail::raster_reservation_scale), largest);
        columns = std::max(columns, static_cast<std::size_t>(screen_width));
        rows = std::max(rows, static_cast<std::size_t>(screen_height));
    }
    std::size_t stride = columns * 4U;
    // A screen too large for the address space reserves for the window only.
    if (rows > std::numeric_limits<std::size_t>::max() / stride) {
        stride = static_cast<std::size_t>(width) * 4U;
        rows = static_cast<std::size_t>(height);
    }
    if (rows > std::numeric_limits<std::size_t>::max() / stride ||
        raster_band_rows > std::numeric_limits<std::size_t>::max() / stride) {
        return false;
    }
    stxlib::OperationResult<stxlib::GrowableBlock> reserved = stxlib::GrowableBlock::reserve(
        stride * rows, stride * raster_band_rows, stride * static_cast<std::size_t>(height));
    if (reserved.failed()) {
        return false;
    }
    block = static_cast<stxlib::OperationResult<stxlib::GrowableBlock>&&>(reserved).take_value();
    row_bytes = stride;
    return true;
}

SkRect to_sk_rect(Rect rect) noexcept {
    return SkRect::MakeXYWH(static_cast<SkScalar>(rect.x),
                            static_cast<SkScalar>(rect.y),
                            static_cast<SkScalar>(rect.width),
                            static_cast<SkScalar>(rect.height));
}

// Resolve the complete canvas transform, including device scale and retained
// translations. Exact equality deliberately refuses fractional resampling.
bool live_surface_device_rect(const SkCanvas& canvas, const Rect destination,
                              const LiveSurfaceFrame& frame, SkIRect& result) {
    const SkMatrix matrix = canvas.getTotalMatrix();
    if (!matrix.isScaleTranslate() || matrix.getScaleX() <= 0.0f ||
        matrix.getScaleY() <= 0.0f) {
        return false;
    }
    SkRect device = to_sk_rect(destination);
    matrix.mapRect(&device);
    if (!device.isFinite() || device.width() != static_cast<SkScalar>(frame.width()) ||
        device.height() != static_cast<SkScalar>(frame.height())) {
        return false;
    }
    const double left = device.left();
    const double top = device.top();
    const double right = device.right();
    const double bottom = device.bottom();
    if (left != std::floor(left) || top != std::floor(top) ||
        left < std::numeric_limits<std::int32_t>::min() || top < std::numeric_limits<std::int32_t>::min() ||
        right > std::numeric_limits<std::int32_t>::max() || bottom > std::numeric_limits<std::int32_t>::max()) {
        return false;
    }
    result = SkIRect::MakeLTRB(static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                              static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom));
    return true;
}

SkRRect to_sk_rrect(Rect rect, double radius) noexcept {
    const SkScalar bounded = static_cast<SkScalar>(std::clamp(
        radius, 0.0, std::max(0.0, std::min(rect.width, rect.height) * 0.5)));
    return SkRRect::MakeRectXY(to_sk_rect(rect), bounded, bounded);
}

// Each radius held within half the shorter side, as to_sk_rrect holds one.
SkRRect to_sk_rrect_corners(Rect rect, PaintCornerRadii radii) noexcept {
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    // Skia's order: upper-left, upper-right, lower-right, lower-left.
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        const SkScalar bounded = static_cast<SkScalar>(std::clamp(written[index], 0.0, limit));
        corners[index] = SkVector::Make(bounded, bounded);
    }
    SkRRect result;
    result.setRectRadii(to_sk_rect(rect), corners.data());
    return result;
}

// A gradient's stops in Skia's form, on the stack: capacity
// maximum_linear_light_stops, live length `count` (audit P10: no allocation
// per fill).
struct SkGradientData final {
    std::array<SkColor4f, maximum_linear_light_stops> colors{};
    std::array<float, maximum_linear_light_stops> positions{};
    std::size_t count{};
};

// `stops` passed valid_gradient_stops, so it holds at most
// maximum_gradient_stops. Gradients interpolate in linear light (owner,
// 2026-11-16; gui_forms/types/linear_light/linear_light.hpp): Skia is set to
// interpolate premultiplied sRGB (make_sk_gradient), so the stops are first
// expanded with the linear-light colours between them, computed by the
// engine's integer tables; Skia's own colour-space conversion is not used,
// so the stop colours are the same on every host.
SkGradientData to_sk_gradient(std::span<const GradientStop> stops) {
    std::array<GradientStop, maximum_linear_light_stops> expanded{};
    const stxlib::View<GradientStop> stop_view(stops.data(), stops.size());
    const stxlib::MutableView<GradientStop> expanded_view(expanded.data(), expanded.size());
    const std::size_t count = expand_linear_light_stops(stop_view, expanded_view);
    SkGradientData result{};
    result.count = count;
    for (std::size_t index = 0U; index < count; ++index) {
        result.colors[index] = SkColor4f::FromColor(to_sk_color(expanded[index].color));
        result.positions[index] = static_cast<float>(expanded[index].offset);
    }
    return result;
}

SkTileMode to_sk_tile_mode(GradientSpreadMode spread) noexcept {
    switch (spread) {
    case GradientSpreadMode::pad: return SkTileMode::kClamp;
    case GradientSpreadMode::repeat: return SkTileMode::kRepeat;
    case GradientSpreadMode::reflect: return SkTileMode::kMirror;
    }
    return SkTileMode::kClamp;
}

SkGradient make_sk_gradient(
    const SkGradientData& data,
    GradientSpreadMode spread = GradientSpreadMode::pad) {
    const SkGradient::Colors colors(
        SkSpan<const SkColor4f>(data.colors.data(), data.count),
        SkSpan<const float>(data.positions.data(), data.count),
        to_sk_tile_mode(spread), SkColorSpace::MakeSRGB());
    // Premultiplied sRGB between the expanded stops (to_sk_gradient), which
    // follow the linear-light interpolation within about a step.
    SkGradient::Interpolation interpolation;
    interpolation.fInPremul = SkGradient::Interpolation::InPremul::kYes;
    interpolation.fColorSpace = SkGradient::Interpolation::ColorSpace::kSRGB;
    return SkGradient(colors, interpolation);
}

SkPaint make_paint(Color color) {
    SkPaint paint;
    paint.setColor(to_sk_color(color));
    paint.setAntiAlias(true);
    return paint;
}

// The shader fill_linear_gradient_spread fills with: `stops` (valid) expanded
// to linear light, between the two points, spread as given. Null where
// stx_skia refuses the geometry (points that overflow float, for example).
sk_sp<SkShader> linear_gradient_shader(const Point start, const Point end, const std::span<const GradientStop> stops,
                                       const GradientSpreadMode spread) {
    const SkGradientData data = to_sk_gradient(stops);
    const std::array<SkPoint, 2> points{{{static_cast<SkScalar>(start.x), static_cast<SkScalar>(start.y)},
                                         {static_cast<SkScalar>(end.x), static_cast<SkScalar>(end.y)}}};
    SkGradientShaderResult made = SkShaders::LinearGradient(points.data(), make_sk_gradient(data, spread));
    if (made.rejection != SkGradientRejection::kNone) {
        return nullptr;
    }
    sk_sp<SkShader> shader = std::move(made.shader);
    return shader;
}

// The shader fill_radial_gradient_spread fills with, at unit radius about
// the origin; null where stx_skia refuses it.
sk_sp<SkShader> radial_gradient_shader(const std::span<const GradientStop> stops, const GradientSpreadMode spread) {
    const SkGradientData data = to_sk_gradient(stops);
    SkGradientShaderResult made = SkShaders::RadialGradient({0.0F, 0.0F}, 1.0F, make_sk_gradient(data, spread));
    if (made.rejection != SkGradientRejection::kNone) {
        return nullptr;
    }
    sk_sp<SkShader> shader = std::move(made.shader);
    return shader;
}

// Edge snapping (owner decision L-Q8, detail::snap_device_edge) under the
// canvas transform. `scale_*` and `translate_*` give the device edges that
// are rounded; `canvas_*` are the canvas's own single-precision values, which
// Skia applies to what is drawn. SkMatrix holds the caller's translation in
// single precision, which can carry an edge lying exactly on a half device
// pixel to the wrong side of it (scale 2, a 0.45 translation: 0.9f is below
// 0.9). Where the canvas is the frame's scale with the caller's translation,
// the edges are taken from that translation in double precision instead.
struct SnapTransform final {
    bool axis_aligned{false};
    double scale_x{1.0};
    double scale_y{1.0};
    double translate_x{0.0};
    double translate_y{0.0};
    double canvas_scale_x{1.0};
    double canvas_scale_y{1.0};
    double canvas_translate_x{0.0};
    double canvas_translate_y{0.0};
};

// Whether a single-precision device translation is `exact` rounded: within
// a few parts in a hundred thousand, far below any offset another level of
// the canvas (a group's device origin, whole pixels) would add.
bool rounds_to(const double rounded, const double exact) noexcept {
    const double difference = std::abs(rounded - exact);
    const bool close_enough = difference <= 1.0e-5 * (1.0 + std::abs(exact));
    return close_enough;
}

// Whether a source coordinate falls on a whole pixel.
bool whole_pixel(const double value) noexcept {
    const bool whole = value - std::floor(value) == 0.0;
    return whole;
}

// `frame_scale` is the scale the frame began with and `offset` the logical
// translation the caller has applied since, in double precision.
SnapTransform snap_transform(const SkMatrix& matrix, const double frame_scale, const Point offset) {
    SnapTransform transform{};
    const double scale_x = static_cast<double>(matrix.getScaleX());
    const double scale_y = static_cast<double>(matrix.getScaleY());
    if (!matrix.isScaleTranslate() || scale_x == 0.0 || scale_y == 0.0) {
        return transform;
    }
    transform.axis_aligned = true;
    transform.canvas_scale_x = scale_x;
    transform.canvas_scale_y = scale_y;
    transform.canvas_translate_x = static_cast<double>(matrix.getTranslateX());
    transform.canvas_translate_y = static_cast<double>(matrix.getTranslateY());
    transform.scale_x = transform.canvas_scale_x;
    transform.scale_y = transform.canvas_scale_y;
    transform.translate_x = transform.canvas_translate_x;
    transform.translate_y = transform.canvas_translate_y;
    const SkScalar single_scale = static_cast<SkScalar>(frame_scale);
    const double exact_x = offset.x * frame_scale;
    const double exact_y = offset.y * frame_scale;
    const bool frame_transform = matrix.getScaleX() == single_scale && matrix.getScaleY() == single_scale &&
        rounds_to(transform.canvas_translate_x, exact_x) && rounds_to(transform.canvas_translate_y, exact_y);
    if (frame_transform) {
        transform.scale_x = frame_scale;
        transform.scale_y = frame_scale;
        transform.translate_x = exact_x;
        transform.translate_y = exact_y;
    }
    return transform;
}

// `rect`'s device edges, each rounded to a whole device pixel, in device
// space. Only an axis-aligned transform (scale and translation) snaps; under
// any other, false, and the caller keeps antialiased geometry.
bool snapped_device_rect(const SnapTransform& transform, const Rect rect, SkRect& device) {
    if (!transform.axis_aligned || !rect.finite()) {
        return false;
    }
    const double left = gui_forms::detail::snap_device_edge(rect.x * transform.scale_x + transform.translate_x);
    const double top = gui_forms::detail::snap_device_edge(rect.y * transform.scale_y + transform.translate_y);
    const double right =
        gui_forms::detail::snap_device_edge((rect.x + rect.width) * transform.scale_x + transform.translate_x);
    const double bottom =
        gui_forms::detail::snap_device_edge((rect.y + rect.height) * transform.scale_y + transform.translate_y);
    device = SkRect::MakeLTRB(static_cast<SkScalar>(left), static_cast<SkScalar>(top),
                              static_cast<SkScalar>(right), static_cast<SkScalar>(bottom));
    device.sort();
    return true;
}

// The local rectangle the canvas maps to the snapped device edges. At whole
// device pixels a fill without antialiasing covers exactly the pixels between
// the edges; it samples pixel centres, so the hair of error the mapping back
// leaves cannot change a pixel. An antialiased shape is drawn in device
// space instead (snapped_device_rect, the canvas transform reset), where that
// hair would show as a partly covered edge pixel.
bool snapped_local_rect(const SnapTransform& transform, const Rect rect, SkRect& local) {
    SkRect device{};
    if (!snapped_device_rect(transform, rect, device)) {
        return false;
    }
    const double left = static_cast<double>(device.left());
    const double top = static_cast<double>(device.top());
    const double right = static_cast<double>(device.right());
    const double bottom = static_cast<double>(device.bottom());
    local = SkRect::MakeLTRB(static_cast<SkScalar>((left - transform.canvas_translate_x) / transform.canvas_scale_x),
                             static_cast<SkScalar>((top - transform.canvas_translate_y) / transform.canvas_scale_y),
                             static_cast<SkScalar>((right - transform.canvas_translate_x) / transform.canvas_scale_x),
                             static_cast<SkScalar>((bottom - transform.canvas_translate_y) / transform.canvas_scale_y));
    local.sort();
    return true;
}

// A logical corner radius in device pixels along each axis, no more than
// half of the device box it rounds.
SkVector device_radii(const SnapTransform& transform, const double radius, const SkRect& device) {
    const double across = std::abs(transform.scale_x) * radius;
    const double down = std::abs(transform.scale_y) * radius;
    const double half_width = static_cast<double>(device.width()) * 0.5;
    const double half_height = static_cast<double>(device.height()) * 0.5;
    const SkVector radii = SkVector::Make(static_cast<SkScalar>(std::clamp(across, 0.0, half_width)),
                                          static_cast<SkScalar>(std::clamp(down, 0.0, half_height)));
    return radii;
}

// The rectangle to draw for a box filled with `paint`: snapped, with
// antialiasing off, when the transform allows; otherwise the box as given.
SkRect snapped_box(const SnapTransform& transform, const Rect rect, SkPaint& paint) {
    SkRect local = to_sk_rect(rect);
    if (snapped_local_rect(transform, rect, local)) {
        paint.setAntiAlias(false);
    }
    return local;
}

Rect outset_rect(const Rect rect, const double amount) noexcept {
    const Rect result{rect.x - amount, rect.y - amount, rect.width + amount * 2.0, rect.height + amount * 2.0};
    return result;
}

// An immediate call as the frame kernels take it (SkiaRaster::Impl::
// kernel_draw): its route kind and colour; the caller adds its payload.
frame::FrameKernelInput kernel_input(const frame::FrameRouteKind kind, const Color colour) noexcept {
    frame::FrameKernelInput input{};
    input.kind = kind;
    input.colour = colour;
    return input;
}

// A stroked call's input: `style` is its stroke, its colour the stroke's.
frame::FrameKernelInput stroke_input(const frame::FrameRouteKind kind, const StrokeStyle& style) noexcept {
    frame::FrameKernelInput input = kernel_input(kind, style.color);
    input.stroke = style;
    return input;
}

// How far a stroke in `style` can reach past its geometry, in own units:
// half its width times the larger of its miter limit and a square cap's
// diagonal, and one unit more.
double stroke_reach(const StrokeStyle& style) noexcept {
    const double half = std::fabs(style.width) * 0.5;
    const double reach = half * std::max(style.miter_limit, 1.5) + 1.0;
    return reach;
}

// The own rectangle a call over `bounds` can touch, `reach` outside it.
Rect reach_of(const Rect bounds, const double reach) noexcept {
    const Rect reached = outset_rect(bounds, reach);
    return reached;
}

// The bounds of `points`' finite points; empty when none is.
Rect finite_bounds(const std::span<const Point> points) noexcept {
    bool any = false;
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;
    for (const Point point : points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            continue;
        }
        if (!any) {
            left = point.x;
            right = point.x;
            top = point.y;
            bottom = point.y;
            any = true;
            continue;
        }
        left = std::min(left, point.x);
        right = std::max(right, point.x);
        top = std::min(top, point.y);
        bottom = std::max(bottom, point.y);
    }
    const Rect bounds{left, top, right - left, bottom - top};
    return bounds;
}

// A uniform corner radius as the four a paint list's geometry holds.
PaintCornerRadii uniform_corners(const double radius) noexcept {
    const PaintCornerRadii radii{radius, radius, radius, radius};
    return radii;
}

// The largest font file registration accepts; the registry refuses larger data too.
constexpr std::uintmax_t maximum_font_file_bytes = 64U * 1024U * 1024U;

// Reads a whole font file into new data, or returns null when the path is null, the file
// cannot be opened, is empty or larger than the limit, or reads short. The path is UTF-8 on
// Windows, as the file loader this replaces took it, and the native byte string elsewhere.
sk_sp<SkData> read_font_file(const char* path) {
    if (path == nullptr) {
        return nullptr;
    }
#ifdef _WIN32
    // Copied unit by unit: the path's objects are char, which char8_t may
    // not read in place (STXC B5).
    const std::string_view narrow_path(path);
    const std::u8string utf8_path(narrow_path.begin(), narrow_path.end());
    const std::filesystem::path file_path(utf8_path);
#else
    const std::filesystem::path file_path(path);
#endif
    const std::optional<std::uint64_t> file_bytes = platform::regular_file_bytes(file_path);
    if (!file_bytes.has_value() || *file_bytes == 0 || *file_bytes > maximum_font_file_bytes) {
        return nullptr;
    }
    stxlib::OperationResult<stxlib::File> opened = platform::open_file(file_path, stxlib::FileMode::read);
    if (opened.failed()) {
        return nullptr;
    }
    const std::size_t length = static_cast<std::size_t>(*file_bytes);
    sk_sp<SkData> data = SkData::MakeUninitialized(length);
    void* const destination = (*data).writable_data();
    const bool complete = platform::read_exactly_at(*opened.value(), 0, destination, length);
    if (!complete) {
        return nullptr;
    }
    return data;
}

// N56/S4: shaped runs and resolved layouts kept across measure and draw.
// A result depends on the text, the FontSpec and the faces the engine holds,
// so a table is cleared whenever the engine's face_revision changes (a face
// added, a lazy face opened, as when a fallback face fetched on demand
// arrives), as ShapedTextMemo is. Each table is bounded in entries and in
// the text length it keeps, and is cleared, not evicted, when full: a frame
// asks for the same few hundred strings again, and clearing costs one
// reshape of each.
constexpr std::size_t maximum_kept_text_entries = 2048;
constexpr std::size_t maximum_kept_text_bytes = 256;

struct KeptTextKey final {
    LibraryString text;
    FontSpec font{};
};

// A lookup key that borrows its text for the duration of one find.
struct KeptTextProbe final {
    std::string_view text;
    FontSpec font{};
};

// FontSpec == compares doubles by value, so -0.0 and 0.0 are one key; adding
// 0.0 folds them to one bit pattern before hashing. Only valid specs, whose
// fields are finite, are kept, so NaN never reaches the table.
[[nodiscard]] std::uint64_t kept_double_bits(const double value) noexcept {
    const double folded = value + 0.0;
    const std::uint64_t bits = std::bit_cast<std::uint64_t>(folded);
    return bits;
}

[[nodiscard]] std::size_t kept_text_hash_value(const std::string_view text, const FontSpec font) noexcept {
    std::uint64_t hash = static_cast<std::uint64_t>(std::hash<std::string_view>{}(text));
    const std::uint64_t multiplier = 0x9E3779B97F4A7C15ULL;
    hash = (hash ^ static_cast<std::uint64_t>(font.role)) * multiplier;
    hash = (hash ^ kept_double_bits(font.size)) * multiplier;
    hash = (hash ^ static_cast<std::uint64_t>(font.weight)) * multiplier;
    hash = (hash ^ static_cast<std::uint64_t>(font.italic ? 1U : 0U)) * multiplier;
    hash = (hash ^ kept_double_bits(font.letter_spacing)) * multiplier;
    const std::size_t result = static_cast<std::size_t>(hash ^ (hash >> 32U));
    return result;
}

struct KeptTextHash final {
    using is_transparent = void;
    [[nodiscard]] std::size_t operator()(const KeptTextKey& key) const noexcept {
        return kept_text_hash_value(key.text, key.font);
    }
    [[nodiscard]] std::size_t operator()(const KeptTextProbe& probe) const noexcept {
        return kept_text_hash_value(probe.text, probe.font);
    }
};

struct KeptTextEqual final {
    using is_transparent = void;
    [[nodiscard]] bool operator()(const KeptTextKey& left, const KeptTextKey& right) const noexcept {
        return left.font == right.font && left.text == right.text;
    }
    [[nodiscard]] bool operator()(const KeptTextProbe& left, const KeptTextKey& right) const noexcept {
        return left.font == right.font && left.text == std::string_view(right.text);
    }
    [[nodiscard]] bool operator()(const KeptTextKey& left, const KeptTextProbe& right) const noexcept {
        return left.font == right.font && std::string_view(left.text) == right.text;
    }
};

[[nodiscard]] bool keepable_text(const std::string_view text, const FontSpec font) noexcept {
    return text.size() <= maximum_kept_text_bytes && valid_font_spec(font);
}

// draw_image below 1x (owner, 2026-11-11, audit P11): neither mipmaps nor an
// area filter of Skia's; the image is resampled through stxlib::conv (the
// CONV field and its canon transfer over each pixel's footprint) to the
// device size it is drawn at, and that copy is drawn instead. A source
// larger than this many pixels is drawn directly, as the cost of its field
// would outweigh the draw.
constexpr std::size_t maximum_resampled_source_pixels = 1024U * 1024U;

// The field takes straight alpha and the renderer keeps premultiplied BGRA.
// straight_scale[a] turns a premultiplied channel of alpha a back to
// straight (255 / a), and 0 for a = 0, whose colour the field does not read.
struct StraightScale final {
    double by_alpha[256]{};
};

StraightScale make_straight_scale() noexcept {
    StraightScale scale{};
    for (std::size_t alpha = 1U; alpha < 256U; ++alpha) {
        scale.by_alpha[alpha] = 255.0 / static_cast<double>(alpha);
    }
    return scale;
}

// Premultiplied BGRA rows (`pixels`) to packed straight RGBA: each colour
// c of alpha a becomes round(c 255 / a), at most 255.
void straight_rgba_from_premultiplied_bgra(const SkPixmap& pixels, std::span<stxlib::u8> straight) noexcept {
    const StraightScale scale = make_straight_scale();
    const std::size_t width = static_cast<std::size_t>(pixels.width());
    const std::size_t height = static_cast<std::size_t>(pixels.height());
    for (std::size_t y = 0U; y < height; ++y) {
        const std::uint8_t* const row = static_cast<const std::uint8_t*>(pixels.addr(0, static_cast<std::int32_t>(y)));
        stxlib::u8* const out = straight.data() + y * width * 4U;
        for (std::size_t x = 0U; x < width; ++x) {
            const std::uint8_t* const pixel = row + x * 4U;
            const double by = scale.by_alpha[pixel[3]];
            out[x * 4U] = static_cast<stxlib::u8>(std::min(255.0, std::round(static_cast<double>(pixel[2]) * by)));
            out[x * 4U + 1U] = static_cast<stxlib::u8>(std::min(255.0, std::round(static_cast<double>(pixel[1]) * by)));
            out[x * 4U + 2U] = static_cast<stxlib::u8>(std::min(255.0, std::round(static_cast<double>(pixel[0]) * by)));
            out[x * 4U + 3U] = pixel[3];
        }
    }
}

// Packed straight RGBA (`count` pixels) to premultiplied BGRA: each colour c
// of alpha a becomes round(c a / 255).
void premultiplied_bgra_from_straight_rgba(std::span<const stxlib::u8> straight, std::size_t count,
                                           std::uint8_t* const bytes) noexcept {
    for (std::size_t pixel = 0U; pixel < count; ++pixel) {
        const stxlib::u8* const in = straight.data() + pixel * 4U;
        const double alpha = static_cast<double>(in[3]) / 255.0;
        bytes[pixel * 4U] = static_cast<std::uint8_t>(std::round(static_cast<double>(in[2]) * alpha));
        bytes[pixel * 4U + 1U] = static_cast<std::uint8_t>(std::round(static_cast<double>(in[1]) * alpha));
        bytes[pixel * 4U + 2U] = static_cast<std::uint8_t>(std::round(static_cast<double>(in[0]) * alpha));
        bytes[pixel * 4U + 3U] = in[3];
    }
}

// `source` (premultiplied BGRA, 8 bits a channel) resampled to `width` x
// `height` pixels, each no larger than the source's: null when the source
// has no readable pixels, has a side of one pixel (a field needs two), is
// too large (maximum_resampled_source_pixels), or the engine refuses. The
// field, its workspace and the straight copies are made once here and
// released on return.
sk_sp<SkImage> resample_image_through_conv(const SkImage& source, std::int32_t width, std::int32_t height) {
    // stx_skia's peekPixels returns the pixmap, empty when the pixels are
    // not readable in place.
    const std::optional<SkPixmap> peeked = source.peekPixels();
    // An opaque image (kOpaque, every alpha byte 255) holds the same bytes
    // as its premultiplied form, so it resamples the same.
    const bool premultiplied_bytes =
        peeked && ((*peeked).alphaType() == kPremul_SkAlphaType || (*peeked).alphaType() == kOpaque_SkAlphaType);
    if (!peeked || (*peeked).colorType() != kBGRA_8888_SkColorType || !premultiplied_bytes) {
        return nullptr;
    }
    const SkPixmap& pixels = *peeked;
    const std::size_t source_width = static_cast<std::size_t>(pixels.width());
    const std::size_t source_height = static_cast<std::size_t>(pixels.height());
    const std::size_t target_width = static_cast<std::size_t>(width);
    const std::size_t target_height = static_cast<std::size_t>(height);
    if (source_width < 2U || source_height < 2U || source_width * source_height > maximum_resampled_source_pixels ||
        target_width == 0U || target_height == 0U || target_width > source_width || target_height > source_height) {
        return nullptr;
    }
    constexpr std::size_t channels = stxlib::conv::channels;
    std::vector<stxlib::u8> straight_source(source_width * source_height * channels);
    std::vector<stxlib::u8> straight_target(target_width * target_height * channels);
    straight_rgba_from_premultiplied_bgra(pixels, straight_source);
    stxlib::OperationResult<stxlib::conv::Field> made =
        stxlib::conv::Field::make(source_width, source_height, stxlib::conv::FieldOptions{});
    if (made.failed()) {
        return nullptr;
    }
    stxlib::conv::Field field = std::move(made).take_value();
    const stxlib::conv::Rgba8Image image{stxlib::View<stxlib::u8>(straight_source.data(), straight_source.size()),
                                         source_width, source_height, source_width * channels};
    if (field.compile(image).failed()) {
        return nullptr;
    }
    stxlib::OperationResult<stxlib::conv::Workspace> workspace_made = stxlib::conv::Workspace::make();
    if (workspace_made.failed()) {
        return nullptr;
    }
    stxlib::conv::Workspace workspace = std::move(workspace_made).take_value();
    const stxlib::conv::MutableRgba8Image destination{
        stxlib::MutableView<stxlib::u8>(straight_target.data(), straight_target.size()), target_width, target_height,
        target_width * channels};
    const stxlib::conv::AxisMap map{target_width, target_height};
    const stxlib::conv::Region whole{0U, 0U, target_width, target_height};
    const stxlib::OperationStatus transferred =
        stxlib::conv::transfer(field, map, stxlib::conv::Mode::canon, destination, whole, workspace);
    if (transferred.failed()) {
        return nullptr;
    }
    const std::size_t row_bytes = target_width * channels;
    sk_sp<SkData> data = SkData::MakeUninitialized(row_bytes * target_height);
    std::uint8_t* const bytes = static_cast<std::uint8_t*>((*data).writable_data());
    premultiplied_bgra_from_straight_rgba(straight_target, target_width * target_height, bytes);
    const SkImageInfo info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType,
                                               SkColorSpace::MakeSRGB());
    sk_sp<SkImage> result = SkImages::RasterFromData(info, std::move(data), row_bytes);
    return result;
}

// A paint group's composite as a Skia blend, for the isolated group drawn
// through a turning map (end_group), which Skia composites through the map's
// clip; the other groups go through the shared blend.
SkBlendMode group_blend_mode(const PaintGroupComposite composite) noexcept {
    switch (composite) {
    case PaintGroupComposite::source_over: return SkBlendMode::kSrcOver;
    case PaintGroupComposite::plus: return SkBlendMode::kPlus;
    case PaintGroupComposite::multiply: return SkBlendMode::kMultiply;
    case PaintGroupComposite::screen: return SkBlendMode::kScreen;
    case PaintGroupComposite::copy: return SkBlendMode::kSrc;
    case PaintGroupComposite::overlay: return SkBlendMode::kOverlay;
    case PaintGroupComposite::darken: return SkBlendMode::kDarken;
    case PaintGroupComposite::lighten: return SkBlendMode::kLighten;
    case PaintGroupComposite::color_dodge: return SkBlendMode::kColorDodge;
    case PaintGroupComposite::color_burn: return SkBlendMode::kColorBurn;
    case PaintGroupComposite::hard_light: return SkBlendMode::kHardLight;
    case PaintGroupComposite::soft_light: return SkBlendMode::kSoftLight;
    case PaintGroupComposite::difference: return SkBlendMode::kDifference;
    case PaintGroupComposite::exclusion: return SkBlendMode::kExclusion;
    default:
        // A value outside the enumeration draws source-over.
        break;
    }
    return SkBlendMode::kSrcOver;
}

} // namespace

// Makers of the retained products (retained_products.hpp says who owns,
// writes and reads them).
namespace {

// The mask filter's sigma for `blur_radius` (half of it, in device pixels),
// or empty for a radius no filter takes: zero or negative, NaN, infinite,
// or a sigma past float range, whose conversion to SkScalar would be
// undefined (a program's or theme's blur is unchecked: 1.0e39 reached
// here as 5e38). Such a blur draws no shadow, never a sharp one.
[[nodiscard]] stxlib::Optional<SkScalar> blur_sigma(const double blur_radius) noexcept {
    stxlib::Optional<SkScalar> result{};
    const double sigma = blur_radius * 0.5;
    if (!(sigma > 0.0) || !(sigma <= static_cast<double>(std::numeric_limits<SkScalar>::max()))) {
        return result;
    }
    result.set(static_cast<SkScalar>(sigma));
    return result;
}

// A retained shadow's coverage mask past this extent (device pixels, each
// side) is not kept; the shadow draws directly. The checks against it also
// keep the mask's conversions to int in range.
constexpr double largest_kept_shadow_extent = 16384.0;

// The blur margin of a retained shadow's mask, in device pixels: room for
// every pixel the blur of sigma reaches, and two more. A double: a sigma
// the filter takes can still give a margin past int's range, so the caller
// checks it against largest_kept_shadow_extent before converting.
[[nodiscard]] double shadow_mask_margin(const double sigma) noexcept {
    const double margin = std::ceil(sigma * 3.0) + 2.0;
    return margin;
}

// Whether the shadow `local` would give the same nine-patch bytes drawn
// directly under `matrix` as drawn into its mask under `matrix` moved by
// (margin - floor(device origin)): Skia's rounded-rectangle nine patch
// depends only on the device rectangle rounded out, its width and height and
// its radii (SkBlurMaskFilterImpl::filterRRectToNine), so those must agree
// up to that whole-pixel move. The float translation could in principle
// move an edge lying within rounding of a whole pixel.
[[nodiscard]] bool shadow_nine_patch_congruent(const SkMatrix& matrix, const SkRRect& local, const double sigma) {
    const SkRect device = matrix.mapRect(local.rect());
    const double margin_extent = shadow_mask_margin(sigma);
    // A margin no kept mask has (NaN fails too) is no congruent nine patch.
    if (!(margin_extent <= largest_kept_shadow_extent)) {
        return false;
    }
    const std::int32_t margin = static_cast<std::int32_t>(margin_extent);
    const SkScalar move_x = static_cast<SkScalar>(margin) - std::floor(device.left());
    const SkScalar move_y = static_cast<SkScalar>(margin) - std::floor(device.top());
    SkMatrix moved = matrix;
    moved.postTranslate(move_x, move_y);
    const std::optional<SkRRect> direct = local.transform(matrix);
    const std::optional<SkRRect> masked = local.transform(moved);
    if (!direct || !masked) {
        return false;
    }
    const SkIRect expected = (*direct).rect().roundOut().makeOffset(static_cast<std::int32_t>(move_x),
                                                                    static_cast<std::int32_t>(move_y));
    if ((*masked).rect().roundOut() != expected) {
        return false;
    }
    if ((*masked).rect().width() != (*direct).rect().width() ||
        (*masked).rect().height() != (*direct).rect().height()) {
        return false;
    }
    const SkSpan<const SkVector> direct_radii = (*direct).radii();
    const SkSpan<const SkVector> masked_radii = (*masked).radii();
    for (std::size_t corner = 0U; corner < direct_radii.size(); ++corner) {
        if (direct_radii[corner] != masked_radii[corner]) {
            return false;
        }
    }
    return true;
}

// The kept form of a retained shadow of rounded rectangle `local` (logical)
// blurred by `blur_radius` under `matrix` (a scale and translation with
// positive scales), or null when none is kept and the shadow draws directly:
// a mask past largest_kept_extent, a blur the filter refuses, or a surface
// that cannot be allocated. Same geometry, matrix and blur as
// draw_box_shadow, moved by whole pixels, so every coverage value is the one
// the direct draw produces.
std::unique_ptr<ShadowMaskMemo> make_shadow_memo(const SkMatrix& matrix, const SkRRect& local,
                                                 const double blur_radius) {
    const SkRect device = matrix.mapRect(local.rect());
    const SkScalar origin_x = std::floor(device.left());
    const SkScalar origin_y = std::floor(device.top());
    // The mask filter's sigma is in device pixels (respectCTM is false).
    const double sigma = blur_radius * 0.5;
    const stxlib::Optional<SkScalar> filter_sigma = blur_sigma(blur_radius);
    if (filter_sigma.absent()) {
        return nullptr;
    }
    const double margin_extent = shadow_mask_margin(sigma);
    const double width_extent =
        std::ceil(static_cast<double>(device.right()) - static_cast<double>(origin_x)) + margin_extent * 2.0;
    const double height_extent =
        std::ceil(static_cast<double>(device.bottom()) - static_cast<double>(origin_y)) + margin_extent * 2.0;
    // A coverage mask past largest_kept_shadow_extent is not kept; the
    // shadow draws directly. The checks also keep the conversions to int
    // below in range (NaN fails them too).
    if (!(width_extent <= largest_kept_shadow_extent) || !(height_extent <= largest_kept_shadow_extent)) {
        return nullptr;
    }
    const std::int32_t margin = static_cast<std::int32_t>(margin_extent);
    const std::int32_t width = static_cast<std::int32_t>(width_extent);
    const std::int32_t height = static_cast<std::int32_t>(height_extent);
    SkBlurMaskFilterResult blur = SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, *filter_sigma.value(), false);
    if (!blur.filter) {
        return nullptr;
    }
    sk_sp<SkSurface> coverage = SkSurfaces::Raster(SkImageInfo::MakeA8(width, height));
    if (!coverage) {
        return nullptr;
    }
    SkCanvas& target = *(*coverage).getCanvas();
    target.clear(SK_ColorTRANSPARENT);
    SkMatrix placement = matrix;
    placement.postTranslate(static_cast<SkScalar>(margin) - origin_x, static_cast<SkScalar>(margin) - origin_y);
    target.setMatrix(placement);
    SkPaint opaque{};
    opaque.setAntiAlias(true);
    opaque.setColor(SK_ColorWHITE);
    opaque.setMaskFilter(std::move(blur.filter));
    target.drawRRect(local, opaque);
    std::unique_ptr<ShadowMaskMemo> made = std::make_unique<ShadowMaskMemo>();
    (*made).scale_x = matrix.getScaleX();
    (*made).scale_y = matrix.getScaleY();
    (*made).phase_x = device.left() - origin_x;
    (*made).phase_y = device.top() - origin_y;
    (*made).margin = margin;
    (*made).mask = (*coverage).makeImageSnapshot();
    return made;
}

// An alpha image over `coverage`'s pixels, borrowed: the caller keeps the
// coverage alive and unchanged while the image lives. Null when the coverage
// is empty.
sk_sp<SkImage> borrowed_coverage_image(const text::GlyphRunCoverage& coverage) {
    if (coverage.pixels.empty()) {
        return nullptr;
    }
    const SkPixmap mask(SkImageInfo::MakeA8(static_cast<std::int32_t>(coverage.width),
                                            static_cast<std::int32_t>(coverage.height)),
                        coverage.pixels.data(), static_cast<std::size_t>(coverage.width));
    sk_sp<SkImage> image = SkImages::RasterFromPixmap(mask, nullptr, nullptr);
    return image;
}

// How a turned or rotated run is rasterized under a canvas matrix: the
// call draw_shaped_text (a turned run, under its quarter turn) or
// draw_rotated_run makes, its arguments, and its key (OrientedRunKey).
// `drawable` is false under a perspective matrix (nothing is drawn);
// `keyed` is false where the run would be rasterized by the upright call
// (an even scale with no turn: rasterize at a phase), which keeps no
// oriented coverage.
struct OrientedRunPlan final {
    bool drawable{};
    bool keyed{};
    OrientedRunKey key{};
    text::GlyphRunTransform transform{};
    double device_x{};
    double device_y{};
};

// The 64ths of a pixel past the whole pixel at which both oriented calls
// place a run (glyph_run_raster.cpp: stxlib::round_to_i64_saturated((device - floor(device)) * 64)).
[[nodiscard]] std::int64_t sixty_fourths(const double device) noexcept {
    const std::int64_t part = stxlib::round_to_i64_saturated((device - std::floor(device)) * 64.0);
    return part;
}

// draw_shaped_text's choice for a turned run (the canvas already turned,
// the run at the canvas origin).
[[nodiscard]] OrientedRunPlan turned_run_plan(const SkMatrix& matrix) {
    OrientedRunPlan plan{};
    if (matrix.hasPerspective()) {
        return plan;
    }
    plan.drawable = true;
    if (matrix.isScaleTranslate() && matrix.getScaleX() > 0.0F && matrix.getScaleX() == matrix.getScaleY()) {
        return plan;
    }
    const SkPoint device = matrix.mapPoint(SkPoint::Make(0.0F, 0.0F));
    plan.keyed = true;
    plan.transform = text::GlyphRunTransform{static_cast<double>(matrix.getScaleX()),
                                             static_cast<double>(matrix.getSkewX()),
                                             static_cast<double>(matrix.getSkewY()),
                                             static_cast<double>(matrix.getScaleY())};
    plan.device_x = static_cast<double>(device.x());
    plan.device_y = static_cast<double>(device.y());
    plan.key.turned_call = false;
    plan.key.xx = plan.transform.xx;
    plan.key.xy = plan.transform.xy;
    plan.key.yx = plan.transform.yx;
    plan.key.yy = plan.transform.yy;
    plan.key.offset_x = sixty_fourths(plan.device_x);
    plan.key.offset_y = sixty_fourths(plan.device_y);
    return plan;
}

// draw_rotated_run's choice for a run turned `degrees` about `anchor`.
[[nodiscard]] OrientedRunPlan rotated_run_plan(const SkMatrix& matrix, const Point anchor, const double degrees) {
    OrientedRunPlan plan{};
    if (matrix.hasPerspective()) {
        return plan;
    }
    plan.drawable = true;
    plan.keyed = true;
    const gui_forms::detail::TextTurnEntries turn = gui_forms::detail::text_turn_entries(degrees);
    const double cosine = turn.cosine;
    const double sine = turn.sine;
    const double scale_x = static_cast<double>(matrix.getScaleX());
    const double skew_x = static_cast<double>(matrix.getSkewX());
    const double skew_y = static_cast<double>(matrix.getSkewY());
    const double scale_y = static_cast<double>(matrix.getScaleY());
    plan.transform = text::GlyphRunTransform{scale_x * cosine - skew_x * sine, scale_x * sine + skew_x * cosine,
                                             skew_y * cosine - scale_y * sine, skew_y * sine + scale_y * cosine};
    const SkPoint device =
        matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(anchor.x), static_cast<SkScalar>(anchor.y)));
    plan.device_x = static_cast<double>(device.x());
    plan.device_y = static_cast<double>(device.y());
    plan.key.turned_call =
        matrix.isScaleTranslate() && matrix.getScaleX() > 0.0F && matrix.getScaleX() == matrix.getScaleY();
    if (plan.key.turned_call) {
        plan.key.degrees = degrees;
        plan.key.scale = scale_x;
    } else {
        plan.key.xx = plan.transform.xx;
        plan.key.xy = plan.transform.xy;
        plan.key.yx = plan.transform.yx;
        plan.key.yy = plan.transform.yy;
    }
    plan.key.offset_x = sixty_fourths(plan.device_x);
    plan.key.offset_y = sixty_fourths(plan.device_y);
    return plan;
}

// The canvas turn draw_turned_text_utf8 applies: a positive Skia rotation
// turns clockwise on the y-down surface, so bottom_to_top is a quarter turn
// anticlockwise, top_to_bottom clockwise.
[[nodiscard]] SkScalar turned_run_degrees(const TextOrientation orientation) noexcept {
    const SkScalar degrees = orientation == TextOrientation::bottom_to_top ? -90.0F : 90.0F;
    return degrees;
}

// The raster's one door from logical damage to device pixels: begin_frame
// and clip_damage both build their clip here, and every draw on the canvas
// lands inside that clip. Each rectangle is cut to the surface before it is
// converted, so a damage rectangle laid out at any size (a control up to
// practical_unbounded_extent, at any scale) hands on only edges within
// [0, width] x [0, height], which fit an int32; one outside after the cut
// is a defect.
SkRegion surface_damage_region(const DamageRegion& damage, const double scale, const SkISize surface) {
    SkRegion region;
    if (!(scale > 0.0) || !std::isfinite(scale) || surface.isEmpty()) {
        return region;
    }
    const double width = static_cast<double>(surface.width());
    const double height = static_cast<double>(surface.height());
    for (const Rect rect : damage.rectangles()) {
        if (!rect.finite()) {
            continue;
        }
        const double left = std::clamp(std::floor(rect.x * scale), 0.0, width);
        const double top = std::clamp(std::floor(rect.y * scale), 0.0, height);
        const double right = std::clamp(std::ceil((rect.x + rect.width) * scale), left, width);
        const double bottom = std::clamp(std::ceil((rect.y + rect.height) * scale), top, height);
        STXLIB_REQUIRE(left >= 0.0 && top >= 0.0 && right <= width && bottom <= height,
                       "SkiaRaster: a damage rectangle handed on lies outside the surface");
        if (!(right > left) || !(bottom > top)) {
            continue;
        }
        const SkIRect pixels =
            SkIRect::MakeLTRB(static_cast<std::int32_t>(left), static_cast<std::int32_t>(top),
                              static_cast<std::int32_t>(right), static_cast<std::int32_t>(bottom));
        region.op(pixels, SkRegion::kUnion_Op);
    }
    return region;
}

// The kept clip masks counted by the framebuffers a raster made
// (create_framebuffer): each paints through its own raster and generator,
// and adds what its frame counted when the frame ends. Shared, so a
// framebuffer that outlives its maker writes into nothing that is gone;
// atomic, as a sub-surface's framebuffer ends its frames on its own thread.
struct FramebufferClipMasks final {
    std::atomic<std::uint64_t> built{};
    std::atomic<std::uint64_t> reused{};
};

} // namespace

struct SkiaRaster::Impl : public LibraryAllocated {
public:
    struct DecodedImage final {
        std::uint64_t content_hash{};
        sk_sp<SkImage> image;
        // A premultiplied BGRA image's pixels, which `image` shares, kept so
        // that a patch run updates only its rectangle (D4); null for a
        // decoded file. row_bytes is the image's width times four.
        sk_sp<SkData> pixels;
        std::size_t row_bytes{};
        // The ImagePatchRegion::base_image this record was last patched
        // under, or 0.
        std::uint64_t patch_base_image{};
        // fill_image_pattern's tile, resampled once to the device tile size
        // it was last drawn at; null until a pattern needs it. Replacing the
        // image replaces the record, and the tile with it.
        sk_sp<SkImage> device_tile;
        // Every pixel of device_tile has alpha 255.
        bool device_tile_opaque{};
        // Every decoded pixel has alpha 255 (ResourcePixelResult::
        // every_pixel_opaque); never set for a premultiplied BGRA image,
        // whose pixels a patch may change. And whether `image` is an opaque
        // image, drawn as a copy (Painter::image_draw_opacity).
        bool pixels_opaque{};
        bool drawn_as_copy{};
    };

    using ImageMap = std::unordered_map<std::uint64_t, DecodedImage>;

    // One registered face; `bytes` stay valid while `owner` lives (an SkData, a copy, or a
    // sealed bundled face). A lazy fallback has no bytes yet: its coverage and loader instead. A
    // lazy family face has a loader and its family, and no coverage.
    struct FontSource {
        std::optional<FontRole> role;
        std::uint16_t weight;
        bool italic;
        std::span<const std::byte> bytes;
        std::shared_ptr<const void> owner;
        std::span<const gui_forms::detail::CodepointRange> coverage;
        text::LazyFaceLoader loader;
        FontFamilyId family;
        // The language a fallback face is drawn first for, or none.
        TextLanguage language{};
    };
    std::vector<FontSource> font_sources;
    // The process's bundled font set, held so every window shares it (register_bundled_fonts).
    std::shared_ptr<gui_forms::detail::BundledFontSet> bundled_fonts;
    // The window surface's pixels (owner, 2026-12-29): one growable block,
    // reserved for the largest screen at scale 2 with rows of
    // raster_row_bytes, so a resize commits or gives back whole row bands
    // where the pixels already are and never makes a second raster beside
    // them (replace_surface). Declared before `surface`, which wraps them,
    // so the surface goes first.
    stxlib::GrowableBlock raster_pixels;
    std::size_t raster_row_bytes{};
    // The widest extent, in device pixels, whose rows the block has held
    // since it was made: a row past the current height last held one up to
    // this wide, so a resize that exposes it again clears it that far.
    std::int32_t raster_widest{};
    sk_sp<SkSurface> surface;
    // Whether `surface` holds its predecessor's pixels in their overlap
    // (resize at an unchanged scale); false for a first or rescaled surface.
    bool surface_carried{false};
    ImageMap images;
    // A patch run's base image -> the key its record now has (D4).
    std::unordered_map<std::uint64_t, std::uint64_t> patch_runs;
    // draw_image's resampled copies (resample_image_through_conv), keyed by
    // image, its content (a replaced image misses) and the device size; at
    // most maximum_downscaled_images and maximum_downscaled_bytes, the least
    // recently drawn evicted first.
    struct DownscaledImage final {
        std::uint64_t image{};
        std::uint64_t content_hash{};
        std::int32_t width{};
        std::int32_t height{};
        std::uint64_t last_use{};
        sk_sp<SkImage> pixels;
    };
    static constexpr std::size_t maximum_downscaled_images = 64U;
    static constexpr std::size_t maximum_downscaled_bytes = 16U * 1024U * 1024U;
    std::vector<DownscaledImage> downscaled;
    std::size_t downscaled_bytes{};
    std::uint64_t downscale_clock{};

    // The copy of `decoded` (image `image`) to draw over `destination` under
    // `matrix`: null when the draw is not below 1x on either axis, the
    // matrix is not a scale and translation, or the copy cannot be made, so
    // the image is drawn as it is.
    sk_sp<SkImage> downscaled_for(std::uint64_t image, const DecodedImage& decoded, const SkMatrix& matrix,
                                  Rect destination) {
        if (!matrix.isScaleTranslate()) {
            return nullptr;
        }
        const double device_width = destination.width * std::abs(static_cast<double>(matrix.getScaleX()));
        const double device_height = destination.height * std::abs(static_cast<double>(matrix.getScaleY()));
        const std::int32_t source_width = (*decoded.image).width();
        const std::int32_t source_height = (*decoded.image).height();
        if (!(device_width >= 0.5) || !(device_height >= 0.5) ||
            !(device_width <= static_cast<double>(source_width)) ||
            !(device_height <= static_cast<double>(source_height))) {
            return nullptr;
        }
        const std::int32_t width = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(device_width));
        const std::int32_t height = static_cast<std::int32_t>(stxlib::round_to_i64_saturated(device_height));
        if (width == source_width && height == source_height) {
            return nullptr;
        }
        downscale_clock = downscale_clock + 1U;
        for (DownscaledImage& kept : downscaled) {
            if (kept.image == image && kept.content_hash == decoded.content_hash && kept.width == width &&
                kept.height == height) {
                kept.last_use = downscale_clock;
                return kept.pixels;
            }
        }
        sk_sp<SkImage> made = resample_image_through_conv(*decoded.image, width, height);
        if (!made) {
            return nullptr;
        }
        const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U;
        while (!downscaled.empty() &&
               (downscaled.size() >= maximum_downscaled_images || downscaled_bytes + bytes > maximum_downscaled_bytes)) {
            std::size_t oldest = 0U;
            for (std::size_t index = 1U; index < downscaled.size(); ++index) {
                if (downscaled[index].last_use < downscaled[oldest].last_use) {
                    oldest = index;
                }
            }
            const std::size_t evicted = static_cast<std::size_t>(downscaled[oldest].width) *
                static_cast<std::size_t>(downscaled[oldest].height) * 4U;
            downscaled_bytes = downscaled_bytes - evicted;
            downscaled.erase(downscaled.begin() + static_cast<std::ptrdiff_t>(oldest));
        }
        if (bytes > maximum_downscaled_bytes) {
            return made;
        }
        DownscaledImage entry{};
        entry.image = image;
        entry.content_hash = decoded.content_hash;
        entry.width = width;
        entry.height = height;
        entry.last_use = downscale_clock;
        entry.pixels = made;
        downscaled.push_back(std::move(entry));
        downscaled_bytes = downscaled_bytes + bytes;
        return made;
    }
    // The copy downscaled_for kept of image `image` (its content
    // `content_hash`) at `width` x `height`, or null: read, never made, so a
    // frame reads only what the settle prepared (Preparer::draw_image).
    [[nodiscard]] const DownscaledImage* kept_downscaled(const std::uint64_t image, const std::uint64_t content_hash,
                                                         const std::int32_t width,
                                                         const std::int32_t height) const noexcept {
        for (const DownscaledImage& kept : downscaled) {
            if (kept.image == image && kept.content_hash == content_hash && kept.width == width &&
                kept.height == height) {
                return &kept;
            }
        }
        return nullptr;
    }
    // Makes and keeps the copy draw_image will draw `image` from over
    // `destination` under `matrix` (downscaled_for), at the settle.
    void prepare_image(const ImageId image, const SkMatrix& matrix, const Rect destination) {
        const ImageMap::const_iterator found = images.find(image.value);
        if (found == images.end() || !(*found).second.image || !destination.finite()) {
            return;
        }
        static_cast<void>(downscaled_for(image.value, (*found).second, matrix, destination));
    }
    text::TextShapeEngine text_engine;
    // Identity of text_engine for shaped-text memos. A memo holding an
    // expired or different identity was shaped by another raster.
    std::shared_ptr<const bool> text_engine_identity{gui_forms::detail::make_library_shared<const bool>(true)};
    // Kept shaped runs and resolved layouts (N56/S4), valid while the
    // engine's face_revision is kept_face_revision. References returned by
    // shaped_text and resolved_layout stay valid until the next call to
    // either.
    LibraryUnorderedMap<KeptTextKey, text::ShapedText, KeptTextHash, KeptTextEqual> kept_shapes;
    LibraryUnorderedMap<KeptTextKey, ResolvedTextLayout, KeptTextHash, KeptTextEqual> kept_layouts;
    std::uint64_t kept_face_revision{};
    // measurement_identity's answer and the face revision it was taken at.
    std::uint64_t measured_face_revision{};
    std::uint64_t measured_identity{};
    // Clears both tables when the engine's faces have changed since they were filled.
    void refresh_kept_text();
    [[nodiscard]] const text::ShapedText& shaped_text(std::string_view text, FontSpec font);
    [[nodiscard]] const ResolvedTextLayout& resolved_layout(std::string_view text, FontSpec font);
    // The result for text that is not kept, so shaped_text can return a reference.
    text::ShapedText unkept_shape;
    ResolvedTextLayout unkept_layout;
    // draw_glyph_runs's runs in the rasterizer's form, refilled per call (its
    // vectors keep their capacity while the run count holds).
    text::ShapedText glyph_line;
    // Draws the run's shared-rasterizer coverage through Skia as an alpha
    // mask. Used only when the canvas pixels cannot be composited directly;
    // Skia then blends, so the bytes may differ from the shared rule.
    void draw_shaped_text(SkCanvas& target, const text::ShapedText& shaped, Point origin,
                          FontSpec font_spec, Color color);
    // Coverage placed in device pixels, blended by Skia as an alpha mask in
    // `color` (draw_shaped_text's last step).
    void draw_coverage_mask(SkCanvas& target, const text::GlyphRunCoverage& coverage,
                            const text::GlyphRunOrigin& placement, Color color);
    // A run turned `degrees` anticlockwise as seen about `anchor`: rasterized
    // under the turn and the canvas's linear part, composited with the shared
    // rule, else blended as a mask. Nothing under a perspective canvas.
    void draw_rotated_run(SkCanvas& target, const text::ShapedText& shaped, FontSpec font_spec, Point anchor,
                          Color color, double degrees);
    // draw_glyph_runs's view in the rasterizer's form, in glyph_line; false
    // (glyph_line untouched) for runs of another engine or face table, or
    // naming glyphs outside the view.
    bool fill_glyph_line(const GlyphRunsView& view);

    // A clip_path's coverage in device pixels (clip_mask.hpp): the mask the
    // shared composites multiply into their clip. Made once per clip_path
    // into storage from clip_mask_pool and shared, unchanged, by the save
    // levels that copy the clip state; reused once no level holds it.
    // A store may instead borrow a paint list's kept coverage (`kept`,
    // placed by whole device pixels at `bounds`), which is never pooled.
    struct ClipMaskStore final {
        std::vector<std::uint16_t> coverage;
        detail::ClipMaskBounds bounds{};
        std::shared_ptr<const detail::ClipShapeCoverage> kept{};
        [[nodiscard]] const std::uint16_t* data() const noexcept {
            return kept ? (*kept).coverage.data() : coverage.data();
        }
    };

    // A shaped clip's outline (clip_rounded_rect, clip_rounded_rect_corners,
    // clip_path) in its own coordinates and the device map it was set under,
    // as a paint list's clip shape item holds it (FrameKernelInput's clip_*
    // fields): the frame kernels clip an immediate draw to Skia's
    // antialiased clip of it, as they clip a batch's items (frame_kernel.cpp
    // skia_clip_mask). Made once per clip call and shared, unchanged, by the
    // save levels that copy the clip state.
    struct ShapedClipOutline final {
        detail::PaintOutline outline{detail::PaintOutline::rounded_rect};
        Rect rect{};
        PaintCornerRadii radii{};
        std::vector<PaintPathVerb> verbs{};
        std::vector<Point> points{};
        PolygonFillRule fill_rule{PolygonFillRule::nonzero};
        detail::PaintMap map{};
    };

    // ADR-004 text clipping: the device clip that text compositing honours,
    // one entry per canvas save level from text_clip_base upward. Skia cannot
    // report a clip's fractional edges, so SkiaRaster records them itself.
    struct TextClipState final {
        SkRect rect{};
        bool rounded{};
        SkRect rounded_rect{};
        double radius{};
        // The rounded clip enclosing the innermost one (D6); one further out
        // is kept as its bounds in rect.
        bool outer_rounded{};
        SkRect outer_rounded_rect{};
        double outer_radius{};
        // Moves the innermost rounded clip outward before another is added
        // inside it; the clip that was outer is kept as its bounds.
        void push_rounded_clip() {
            if (!rounded) {
                return;
            }
            if (outer_rounded && !rect.intersect(outer_rounded_rect)) {
                rect.setEmpty();
            }
            outer_rounded = true;
            outer_rounded_rect = rounded_rect;
            outer_radius = radius;
        }
        // Disjoint device rectangles of the frame damage and clip_damage.
        bool region_limited{};
        SkRegion region;
        // The clip_paths in force as one coverage mask (their product), which
        // the shared composites follow; null when none is, or when one could
        // not be made (path_clipped).
        std::shared_ptr<const ClipMaskStore> mask{};
        // A clip_path is in force that no mask describes (a perspective
        // matrix, a path too long to flatten, coordinates beyond the mask's
        // range, or one inside a transform group that turns): `rect` holds
        // its device bounds, and the raster's own composites give way to
        // Skia draws (shared_composite refuses).
        bool path_clipped{};
        // A transform group that does more than translate is in force: the
        // device pixels no longer follow content coordinates as the direct
        // composites assume, so they give way as under a path clip. `rect`
        // holds the clips' device bounds.
        bool transformed{};
        // The shaped clips in force, and the innermost one's outline (null
        // when it could not be described, a clip under a map that is not a
        // scale and translation). Under one with its outline the immediate
        // draws take the frame kernels (kernel_draw); under more than one
        // they give way to Skia's clip, as a batch's items under nested
        // shaped clips give way to the painter (frame_kernel_takes).
        std::uint32_t shaped_clips{};
        std::shared_ptr<const ShapedClipOutline> outline{};
        // The rectangle clips alone (`rect` before any shaped clip's bounds
        // cut it): the clip a batch's item under a shaped clip carries
        // beside the clip's outline (FrameKernelInput::clip), which the
        // kernels' clip of the outline then cuts, antialiased.
        SkRect rect_clips{};
    };
    std::vector<TextClipState> text_clips;
    std::int32_t text_clip_base{};
    // The masks' storage, the rasterizer's workspace and the flattened
    // path, all reused from clip_path to clip_path and grown, never shrunk.
    std::vector<std::shared_ptr<ClipMaskStore>> clip_mask_pool;
    detail::ClipMaskWorkspace clip_mask_workspace;
    std::vector<Point> clip_path_points;
    std::vector<FlattenedContour> clip_path_contours;
    // A pooled mask store no save level holds, or a new one.
    [[nodiscard]] std::shared_ptr<ClipMaskStore> acquire_clip_mask();
    // The 8-bit images of kept clip coverages Skia clips by, one per
    // coverage, dropped once its list lets the coverage go (or the oldest,
    // past maximum_kept_clip_images).
    struct KeptClipImage final {
        const detail::ClipShapeCoverage* key{};
        std::weak_ptr<const detail::ClipShapeCoverage> source{};
        sk_sp<SkImage> image{};
    };
    static constexpr std::size_t maximum_kept_clip_images = 256U;
    std::vector<KeptClipImage> kept_clip_images;
    [[nodiscard]] sk_sp<SkImage> kept_clip_image(const std::shared_ptr<const detail::ClipShapeCoverage>& coverage);
    // Clips by a kept coverage (SkiaRaster::clip_path_with_coverage), placed
    // at the canvas translation taken to the nearest whole pixel, which it
    // writes to `placed`; false, with nothing changed, where it cannot.
    bool clip_by_coverage(SkCanvas& target, const std::shared_ptr<const detail::ClipShapeCoverage>& coverage,
                          double picture_scale, Point& placed);
    // Skia's clip narrowed by a path's own mask (clip_path, with no mask
    // around it), through its 8-bit copy made in clip_alpha_scratch: false
    // where the mask lies beyond Skia's coordinates.
    bool clip_skia_by_mask(SkCanvas& target, const ClipMaskStore& mask);
    // Skia's clip narrowed by an 8-bit coverage image at device pixel
    // (left, top), nothing past it; the canvas's matrix kept.
    static void clip_skia_by_image(SkCanvas& target, const SkImage& image, double left, double top);
    std::vector<std::uint8_t> clip_alpha_scratch;
    // Makes `state`'s mask the product of its mask (if any) and `path`
    // under the canvas's matrix, within the state's rectangle and the path's
    // device bounds `path_device`. False, with `state` unchanged, when no
    // mask can describe the clip (TextClipState::path_clipped).
    bool make_clip_mask(const SkCanvas& target, PaintPathView path, PolygonFillRule rule, const SkRect& path_device,
                        TextClipState& state);
    std::unique_ptr<text::GlyphRunRasterizer> glyph_runs;
    // Text runs whose visible coverage was too large to produce
    // (GlyphRunCoverage::oversized); each drew nothing and painting went on.
    std::uint64_t oversized_text_runs{};

    // The canvas's device clip bounds relative to a run's origin pixel: the
    // glyphs a run renders are limited to those that can show
    // (A-gf-core-10-F1), so a long line costs what is visible.
    [[nodiscard]] static text::GlyphRunWindow run_window(const SkCanvas& target, const std::int64_t pixel_x,
                                                         const std::int64_t pixel_y) {
        const SkIRect bounds = target.getDeviceClipBounds();
        text::GlyphRunWindow window{};
        window.left = static_cast<std::int64_t>(bounds.left()) - pixel_x;
        window.top = static_cast<std::int64_t>(bounds.top()) - pixel_y;
        window.right = static_cast<std::int64_t>(bounds.right()) - pixel_x;
        window.bottom = static_cast<std::int64_t>(bounds.bottom()) - pixel_y;
        return window;
    }

    // Counts a run that drew nothing because it was too large.
    void note_coverage(const text::GlyphRunCoverage& coverage) noexcept {
        if (coverage.oversized) {
            ++oversized_text_runs;
        }
    }

    void reset_text_clips(SkCanvas& target, const SkRegion* region) {
        text_clips.clear();
        TextClipState base{};
        base.rect = SkRect::MakeIWH(target.imageInfo().width(), target.imageInfo().height());
        base.rect_clips = base.rect;
        if (region != nullptr) {
            base.region_limited = true;
            base.region = *region;
        }
        text_clips.push_back(std::move(base));
        text_clip_base = target.getSaveCount();
    }

    // Null when the recorded clips no longer describe the canvas.
    [[nodiscard]] TextClipState* current_text_clip(const SkCanvas& target) noexcept {
        if (text_clips.empty()) {
            return nullptr;
        }
        const std::int32_t expected = text_clip_base + static_cast<std::int32_t>(text_clips.size()) - 1;
        if (target.getSaveCount() != expected) {
            return nullptr;
        }
        return &text_clips.back();
    }

    // Composites the run's coverage with the shared rule into the canvas
    // pixels: `kept` (made at `kept_scale` and `kept_phase`, read only) when
    // it fits this draw, else coverage rasterized now and not kept. False
    // when the canvas cannot be addressed this way; the caller then draws
    // through Skia.
    bool composite_run(SkCanvas& target, const text::ShapedText& shaped, FontSpec font, Point origin, Color color,
                       const text::GlyphRunCoverage* kept, double kept_scale, std::int32_t kept_phase);
    // An alpha image placed with its top-left pixel at device (left, top),
    // blended by Skia in `color` (draw_coverage_mask's draw).
    static void draw_mask_image(SkCanvas& target, const SkImage& image, std::int64_t left, std::int64_t top,
                                Color color);
    // The shared compositing step alone: device coverage into the canvas
    // pixels under the recorded clips. False when the canvas cannot be
    // addressed or its clips are unknown.
    bool composite_coverage(SkCanvas& target, const detail::TextCoverage& source, Color color);

    // The canvas pixels and the recorded clip as the shared blends take
    // them, for text coverage and part rasters alike.
    struct SharedComposite final {
        TextClipState* state{};
        detail::TextCompositeTarget target{};
        detail::TextCompositeClip clip{};
    };
    // None when the canvas cannot be addressed as premultiplied BGRA8, or its
    // clips are unknown.
    [[nodiscard]] std::optional<SharedComposite> shared_composite(SkCanvas& target);

    // A part raster into the canvas pixels under the recorded clips. False
    // when the canvas is not a uniform scale and translation equal to the
    // raster's scale, or cannot be addressed.
    bool composite_part(SkCanvas& target, const PartRaster& raster, Point origin, double opacity);
    // Whether the raster's direct composites give way on `target`: a
    // clip_path or a turning transform group is in force
    // (TextClipState::path_clipped, TextClipState::transformed).
    [[nodiscard]] bool composites_refused(const SkCanvas& target) noexcept;
    // A part raster drawn as a Skia image over its logical `destination`,
    // source-over at `opacity`, sampled linearly: how a part raster draws
    // under a path clip no mask describes, or through a turning transform
    // group, which composite_part cannot follow. Where the canvas map's
    // minimum scale would minify the raster, it is first area-resampled to
    // that scale (rotation tier 1, skia_map_scale.hpp; counted in
    // transformed_resamples); a raster the resampler refuses (too large, or
    // unreadable) is drawn as it is.
    void draw_part_image(SkCanvas& target, const PartRaster& raster, Rect destination, double opacity,
                         const PartImageMemo* kept);
    // The image draw_part_image draws for `raster` over `destination`
    // under `matrix`, and the target extent its key holds: the raster
    // borrowed, or its copy resampled where the map minifies it.
    struct PartImagePlan final {
        bool reduced{};
        DeviceExtent extent{};
    };
    [[nodiscard]] static PartImagePlan part_image_plan(const SkMatrix& matrix, const PartRaster& raster,
                                                       Rect destination) noexcept;
    void prepare_part_image(const SkMatrix& matrix, const std::shared_ptr<const PartRaster>& raster, Rect destination,
                            double opacity, RetainedDrawCache& cache);
    void prepare_material_bake(const SkMatrix& matrix, Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                               RetainedDrawCache& cache);
    bool composite_part_scaled(SkCanvas& target, const PartRaster& raster, Rect destination, double opacity);
    // The shared step alone: premultiplied pixels placed in the canvas's
    // device pixels, composited under the recorded clips. False when the
    // canvas cannot be addressed or its clips are unknown.
    bool composite_source(SkCanvas& target, const detail::PartRasterSource& source, double opacity);

    // Paint groups: one level per open group. An isolated level keeps the
    // parent canvas's recorded clips and save floor while its own surface
    // is drawn.
    struct GroupLevel final {
        // The isolation surface, sized to the group's device rectangle (its
        // bounds within the recorded clip, the damage among them), reused
        // while it holds the next group of this depth, and trimmed at the
        // frame's end (trim_groups).
        sk_sp<SkSurface> surface;
        // The largest device area a group of this depth took this frame.
        std::int64_t frame_area{};
        bool isolated{};
        SkIRect device{};
        double opacity{};
        PaintGroupComposite composite{PaintGroupComposite::source_over};
        // Isolated under a turning transform group: the group's bounds, in
        // the coordinates it began in, clip its composite (end_group).
        bool turned{};
        Rect bounds{};
        std::vector<TextClipState> parent_text_clips;
        std::int32_t parent_text_clip_base{};
        std::int32_t parent_save_floor{};
        // A valid effect (PaintGroup::effect), applied at end_group, with
        // the group's bounds in the surface's device pixels and their
        // logical size at `effect_scale`; null for none.
        std::shared_ptr<const PaintGroupEffect> effect{};
        std::int64_t effect_left{};
        std::int64_t effect_top{};
        Size effect_size{};
        double effect_scale{1.0};
        // The bounds' device rectangle on the group's image (the vector
        // mask's frame, GroupEffectPlacement::device_bounds).
        Rect effect_device{};
    };
    std::array<GroupLevel, maximum_paint_group_depth> groups{};
    // An isolated group drawn under a turning map (begin_group): its image,
    // in the parent's device pixels, composited by Skia under the parent's
    // clip and the group's bounds, at its opacity and composite.
    static void composite_turned_group(SkCanvas& parent, const GroupLevel& level);
    // The effect stage's storage, reused from one group to the next.
    detail::GroupEffectWork effect_work{};
    std::size_t group_depth{};
    std::size_t refused_open{};
    std::uint64_t group_refusals{};
    std::uint64_t clip_rasterizations{};
    // Transform groups: those open and drawn, those open and refused (all
    // inside the drawn ones, since a refused group refuses what it holds),
    // and the refusals counted.
    // Generate's kernels and pool (draw_frame), made at the first batch
    // holding a paint item.
    // The registry images decode_ahead decoded for the walk in progress;
    // emptied when the walk ends.
    std::vector<DecodeAhead> decoded_ahead{};
    std::unique_ptr<frame::FrameGenerator> frame_generator{};
    // What the framebuffers this raster made counted (FramebufferClipMasks).
    std::shared_ptr<FramebufferClipMasks> framebuffer_clip_masks =
        gui_forms::detail::make_library_shared<FramebufferClipMasks>();
    // The frame generator, made on first call: by the first batch, or by
    // the first image walk with bundled images to decode
    // (decode_named_bundled).
    [[nodiscard]] frame::FrameGenerator* generator() {
        if (!frame_generator) {
            frame_generator = std::make_unique<frame::FrameGenerator>();
            (*frame_generator).set_image_source(&Impl::frame_image, this);
        }
        return frame_generator.get();
    }
    // The canvas clip as disjoint device rectangles for the kernels
    // (FrameTarget::clip_rects), reused from batch to batch.
    std::vector<Rect> frame_clip_rects{};
    // One immediate call drawn by the frame kernels (FrameGenerator::
    // draw_now): the arithmetic a frame batch's items take (ADR-004), so a
    // call gives the same pixels on a window's batch and on a framebuffer.
    // `input` holds the call's kind and payload in own coordinates and
    // `reach` the own rectangle it can touch; the map, the clip, the shaped
    // clip and the target are the canvas's, set here. False, nothing drawn,
    // where the canvas cannot be addressed as premultiplied (or opaque)
    // BGRA8, its clips are unknown, a path clip no mask describes, a
    // turning transform group or nested shaped clips are in force, the map
    // is not a scale and translation, or the kernel refuses the call: the
    // caller then draws it through Skia, as a batch's default does.
    bool kernel_draw(SkCanvas& target, frame::FrameKernelInput& input, Rect reach);
    // A shaped clip set on `target`: counted on its clip state, its outline
    // kept there under the canvas's map (none under a map that is not a
    // scale and translation). `placed`, when given, is the translation the
    // clip was placed at instead of the canvas's (a kept coverage's whole
    // pixel), so the kernels clip where the clip's mask lies.
    void note_shaped_clip(SkCanvas& target, ShapedClipOutline outline, const Point* placed = nullptr);
    // A clip_path's outline: a copy of the path (own coordinates) and its rule.
    [[nodiscard]] static ShapedClipOutline path_outline(PaintPathView path, PolygonFillRule rule);
    // kernel_draw's clip rectangles, reused; the outline the kernels' clip
    // mask was last built for, held so that its address (the mask's
    // identity in the scratch) is not reused while the scratch keeps it.
    std::vector<Rect> kernel_clip_rects{};
    std::shared_ptr<const ShapedClipOutline> kernel_clip_held{};
    // A path built for one call (polygons, bands, polylines, segments),
    // and a gradient's ramp sampled for one call; reused, grown, never
    // shrunk.
    PaintPath kernel_path{};
    detail::GradientRamp kernel_ramp{};
    // The stops kernel_ramp was sampled from: a call with the same stops
    // (a list of cells in one gradient) reuses the ramp.
    std::vector<GradientStop> kernel_ramp_stops{};
    // A gradient call by the frame kernels' gradient fill: `input` holds the
    // gradient (kind, points, radii, spread) over own rectangle `rect`; its
    // stops are sampled into a ramp as a paint list samples them
    // (sample_gradient_ramp). False where kernel_draw is.
    bool kernel_gradient(SkCanvas& target, frame::FrameKernelInput& input, Rect rect,
                         std::span<const GradientStop> stops);
    // A box shadow by the frame kernels' shadows (frame_shadow.hpp): false
    // where kernel_draw is.
    bool kernel_shadow(SkCanvas& target, Rect rect, double corner_radius, Point shadow_offset, double blur_radius,
                       double spread, Color color, bool inset);
    std::size_t transform_depth{};
    std::size_t refused_transforms_open{};
    std::uint64_t transform_refusals{};
    // Part rasters area-resampled before a draw through a map
    // (draw_part_image).
    std::uint64_t transformed_resamples{};
    // Retained draws that found their command's product absent or made for
    // another key, and drew as without one (retained_memo_misses).
    std::uint64_t retained_misses{};

    // The preparing painter (prepare_commands), made on first use and
    // reused; it draws nothing and fills the memos of the retained calls it
    // receives.
    class Preparer;
    // A registered image's pixels for the frame route
    // (frame::FrameGenerator::set_image_source; `context` is the Impl).
    static bool frame_image(const void* context, ImageId image, std::uint32_t reduced_width,
                            std::uint32_t reduced_height, frame::FrameImagePixels& pixels);
    std::unique_ptr<Preparer> preparer;
    // The preparer, begun for a frame at `device_scale`.
    [[nodiscard]] Preparer& begin_preparing(double device_scale);
    // Each fills `cache`'s memo for the call under `matrix`, the device
    // matrix the draw will have (the preparer's); `refused` says whether
    // the raster's direct composites will give way there (a turning or
    // scaling transform group). They write only the memo, and leave it as
    // it was when no product is kept.
    void prepare_text(const SkMatrix& matrix, Point origin, std::string_view text, FontSpec font,
                      RetainedDrawCache& cache);
    void prepare_gradient(bool radial, Rect rect, Point start, Point end, std::span<const GradientStop> stops,
                          GradientSpreadMode spread, RetainedDrawCache& cache);
    // `matrix` for a turned run is the canvas's after draw_turned_text_utf8's
    // translate and quarter turn (the run then starts at the origin); for a
    // rotated run it is the canvas's, and the run starts at `origin`.
    void prepare_oriented_text(const SkMatrix& matrix, Point origin, std::string_view text, FontSpec font,
                               TextOrientation orientation, double degrees, RetainedDrawCache& cache);
    // A turned or rotated run's coverage for `plan` (OrientedRunPlan),
    // within `window` when given; the placement it is relative to in
    // `origin`.
    [[nodiscard]] text::GlyphRunCoverage rasterize_oriented(const text::ShapedText& shaped, FontSpec font,
                                                            const OrientedRunPlan& plan,
                                                            std::optional<text::GlyphRunWindow> window,
                                                            text::GlyphRunOrigin& origin);
    // The two gradient draws after their checks, with the shader made or
    // kept: the snapped box (linear), the clipped unit-circle fill (radial).
    void fill_linear_shader(SkCanvas& target, Rect rect, const stx_skia::kernels::PreparedShader& shader);
    void fill_radial_shader(SkCanvas& target, Rect rect, Point center, Size radii,
                            const stx_skia::kernels::PreparedShader& shader);
    void prepare_box_shadow(const SkMatrix& matrix, Rect rect, double corner_radius, Point shadow_offset,
                            double blur_radius, double spread, Color color, RetainedDrawCache& cache);
    void prepare_inset_box_shadow(const SkMatrix& matrix, Rect rect, double corner_radius, Point shadow_offset,
                                  double blur_radius, double spread, Color color, RetainedDrawCache& cache);

    // The canvas of the innermost isolated group, or null.
    [[nodiscard]] SkCanvas* group_canvas() const noexcept {
        for (std::size_t level = group_depth; level > 0U; --level) {
            const GroupLevel& open = groups[level - 1U];
            if (open.isolated) {
                return (*open.surface).getCanvas();
            }
        }
        return nullptr;
    }
    // At a frame's end: a depth no group took this frame lets its surface
    // go, and one whose surface is more than twice the largest group it
    // took lets it go too, so the next frame makes one of the size it
    // needs. A window-sized group therefore holds a window-sized surface
    // only for the frames that draw it, never for the raster's life.
    void trim_groups() noexcept {
        for (GroupLevel& level : groups) {
            if (level.surface) {
                const std::int64_t held = static_cast<std::int64_t>((*level.surface).width()) *
                                          static_cast<std::int64_t>((*level.surface).height());
                if (level.frame_area == 0 || held > 2 * level.frame_area) {
                    level.surface.reset();
                }
            }
            level.frame_area = 0;
        }
    }
    // The bytes the isolation surfaces hold now.
    [[nodiscard]] std::uint64_t group_surface_bytes() const noexcept {
        std::uint64_t bytes = 0U;
        for (const GroupLevel& level : groups) {
            if (level.surface) {
                bytes += static_cast<std::uint64_t>((*level.surface).width()) *
                         static_cast<std::uint64_t>((*level.surface).height()) * 4U;
            }
        }
        return bytes;
    }
    // Ends every open group without compositing (a frame's start or end).
    void close_groups() noexcept {
        for (std::size_t level = group_depth; level > 0U; --level) {
            GroupLevel& open = groups[level - 1U];
            if (!open.isolated) {
                continue;
            }
            (*(*open.surface).getCanvas()).restoreAll();
            text_clips = std::move(open.parent_text_clips);
            text_clip_base = open.parent_text_clip_base;
            save_floor = open.parent_save_floor;
            open.isolated = false;
        }
        group_depth = 0U;
        refused_open = 0U;
        transform_depth = 0U;
        refused_transforms_open = 0U;
    }

    Size logical_size{};
    double scale{1.0};
    std::int32_t save_floor{1};
    // The logical translation the caller has applied since the frame began,
    // in double precision, and one saved value per open save(); see
    // SnapTransform. Reset at each frame's start and end.
    Point offset{};
    std::vector<Point> saved_offsets;

    [[nodiscard]] SnapTransform snap_transform_of(const SkCanvas& target) const {
        const SnapTransform transform = snap_transform(target.getTotalMatrix(), scale, offset);
        return transform;
    }
    const ImageRegistry* image_registry{};
    std::uint64_t image_registry_revision{std::numeric_limits<std::uint64_t>::max()};
    // The bundled images named when the registry was last walked
    // (bundled_images_named).
    std::uint64_t bundled_images_named{};
    // Patch runs applied by copying their rectangle only (D4).
    std::uint64_t image_patches_applied{};
    bool image_registry_synchronized{true};

    // Registers `bytes`, kept alive by `owner`, with the text engine without copying them.
    [[nodiscard]] bool register_font_bytes(std::optional<FontRole> role, std::uint16_t weight,
                                           bool italic, std::span<const std::byte> bytes,
                                           std::shared_ptr<const void> owner) {
        if (!owner || bytes.empty() || bytes.size() > 64U * 1024U * 1024U) {
            return false;
        }
        // Room first, so the record cannot fail after the engine has the face.
        gui_forms::detail::reserve_one_more(font_sources);
        const std::optional<FontFaceId> text_face = text_engine.register_owned_typeface(
            role, weight, italic, bytes, owner);
        if (!text_face) {
            return false;
        }
        font_sources.push_back({role, weight, italic, bytes, std::move(owner), {}, {}, {}});
        last_text_face = *text_face;
        return true;
    }

    // Marks the face register_font_bytes registered last as drawn first for text in
    // `language` (a fallback face only).
    void mark_last_face_language(const TextLanguage language) noexcept {
        if (!text_engine.set_face_language(last_text_face, language)) {
            return;
        }
        font_sources.back().language = language;
    }
    FontFaceId last_text_face{};

    // Registers a fallback face that the text engine loads when text first needs it, drawn
    // first for text in `language` (none: in registration order).
    [[nodiscard]] bool register_lazy_font(std::uint16_t weight, bool italic,
                                          std::span<const gui_forms::detail::CodepointRange> coverage,
                                          const text::LazyFaceLoader& loader, const TextLanguage language) {
        gui_forms::detail::reserve_one_more(font_sources);
        const std::optional<FontFaceId> text_face =
            text_engine.register_lazy_fallback_typeface(weight, italic, coverage, loader);
        if (!text_face) {
            return false;
        }
        if (language.tag != 0U) {
            static_cast<void>(text_engine.set_face_language(*text_face, language));
        }
        font_sources.push_back({std::nullopt, weight, italic, {}, {}, coverage, loader, {}, language});
        return true;
    }

    // Registers a face of a family with faces of its own that the text engine loads when text
    // first names the family.
    [[nodiscard]] bool register_lazy_family_font(FontFamilyId family, std::uint16_t weight, bool italic,
                                                 const text::LazyFaceLoader& loader) {
        gui_forms::detail::reserve_one_more(font_sources);
        const std::optional<FontFaceId> text_face =
            text_engine.register_lazy_family_typeface(family, weight, italic, loader);
        if (!text_face) {
            return false;
        }
        font_sources.push_back({std::nullopt, weight, italic, {}, {}, {}, loader, family});
        return true;
    }

    [[nodiscard]] bool register_font_data(std::optional<FontRole> role,
                                          std::uint16_t weight, bool italic,
                                          sk_sp<SkData> data) {
        if (!data || (*data).isEmpty()) {
            return false;
        }
        const std::span<const std::byte> bytes(
            static_cast<const std::byte*>((*data).data()), (*data).size());
        std::shared_ptr<const void> owner = gui_forms::detail::make_library_shared<const sk_sp<SkData>>(std::move(data));
        const bool registered = register_font_bytes(role, weight, italic, bytes, std::move(owner));
        return registered;
    }

    [[nodiscard]] SkCanvas* canvas() const noexcept {
        SkCanvas* result = group_canvas();
        if (result != nullptr) {
            return result;
        }
        if (surface) {
            result = (*surface).getCanvas();
        }
        return result;
    }

    [[nodiscard]] SkSurface* front_surface() const noexcept {
        SkSurface* result = surface.get();
        return result;
    }
};

// The preparing painter (K-2): handed a chunk's calls as a draw makes them
// (prepare_commands replays a one-item frame batch through Painter's own
// draw_frame), it draws nothing and fills each retained call's memo for the
// device matrix the draw will have. Its SkCanvas, over one pixel, holds that
// matrix: built by the same canvas operations SkiaRaster's calls make on the
// window canvas (begin_frame's scale, translate, the concatenation of a
// transform group), so every memo key it computes is the draw's to the bit.
// Clips are not followed (no product depends on them: coverage is made for
// the whole run). Paint groups are followed as saves: an isolated group's
// surface moves the matrix by whole device pixels, which leaves every key's
// phase as it is. Owned by its raster's Impl and used on the painting
// thread, between frames.
class SkiaRaster::Impl::Preparer final : public Painter, public LibraryAllocated {
public:
    explicit Preparer(Impl& owner) : owner_(owner) {}

    // Starts preparing for a frame at `device_scale`: the matrix begin_frame
    // leaves, no transform group open. False, preparing nothing, when the
    // canvas could not be made.
    bool begin(const double device_scale) {
        if (!surface_) {
            surface_ = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1, 1));
        }
        if (!surface_) {
            return false;
        }
        SkCanvas& canvas = *(*surface_).getCanvas();
        canvas.restoreAll();
        canvas.resetMatrix();
        canvas.scale(static_cast<SkScalar>(device_scale), static_cast<SkScalar>(device_scale));
        canvas.save();
        floor_ = canvas.getSaveCount();
        turned_.clear();
        turned_.push_back(0U);
        transform_depth_ = 0U;
        refused_transforms_ = 0U;
        return true;
    }

    void save() override {
        if (!surface_) {
            return;
        }
        (*(*surface_).getCanvas()).save();
        const std::uint8_t current = turned_.empty() ? 0U : turned_.back();
        turned_.push_back(current);
    }
    void restore() override {
        if (!surface_) {
            return;
        }
        SkCanvas& canvas = *(*surface_).getCanvas();
        if (canvas.getSaveCount() <= floor_) {
            return;
        }
        canvas.restore();
        if (turned_.size() > 1U) {
            turned_.pop_back();
        }
    }
    void translate(const Point step) override {
        if (!surface_) {
            return;
        }
        (*(*surface_).getCanvas()).translate(static_cast<SkScalar>(step.x), static_cast<SkScalar>(step.y));
    }
    // As SkiaRaster::begin_transform and end_transform, for the matrix and
    // the refusals; a refused group draws nothing, so nothing inside it is
    // prepared.
    void begin_transform(const PaintTransformGroup& group) override {
        save();
        const bool refused = refused_transforms_ > 0U || transform_depth_ >= maximum_paint_transform_depth ||
                             !valid_paint_transform(group.transform);
        if (refused) {
            refused_transforms_ = refused_transforms_ + 1U;
            return;
        }
        transform_depth_ = transform_depth_ + 1U;
        const PaintTransform& map = group.transform;
        if (paint_transform_is_translation(map)) {
            translate(Point{map.dx, map.dy});
            return;
        }
        if (!surface_) {
            return;
        }
        const SkMatrix matrix = SkMatrix::MakeAll(static_cast<SkScalar>(map.xx), static_cast<SkScalar>(map.xy),
                                                  static_cast<SkScalar>(map.dx), static_cast<SkScalar>(map.yx),
                                                  static_cast<SkScalar>(map.yy), static_cast<SkScalar>(map.dy), 0.0F,
                                                  0.0F, 1.0F);
        (*(*surface_).getCanvas()).concat(matrix);
        if (!turned_.empty()) {
            turned_.back() = 1U;
        }
    }
    void end_transform() override {
        if (refused_transforms_ > 0U) {
            refused_transforms_ = refused_transforms_ - 1U;
            restore();
            return;
        }
        if (transform_depth_ == 0U) {
            return;
        }
        transform_depth_ = transform_depth_ - 1U;
        restore();
    }
    void begin_group(const PaintGroup&) override { save(); }
    void end_group() override { restore(); }

    // The retained calls: each fills its memo.
    void draw_retained_box_shadow(const Rect rect, const double corner_radius, const Point shadow_offset,
                                  const double blur_radius, const double spread, const Color color,
                                  const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing()) {
            return;
        }
        owner_.prepare_box_shadow(matrix(), rect, corner_radius, shadow_offset, blur_radius, spread, color, *cache);
    }
    void draw_retained_text_utf8(const Point origin, const std::string_view text, const FontSpec font,
                                 const Color, const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing()) {
            return;
        }
        owner_.prepare_text(matrix(), origin, text, font, *cache);
    }

    void fill_retained_linear_gradient(const Rect rect, const Point start, const Point end,
                                       const std::span<const GradientStop> stops, const GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing()) {
            return;
        }
        owner_.prepare_gradient(false, rect, start, end, stops, spread, *cache);
    }
    void fill_retained_radial_gradient(const Rect rect, const Point, const Size radii,
                                       const std::span<const GradientStop> stops, const GradientSpreadMode spread,
                                       const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing() || !(radii.width > 0.0) || !(radii.height > 0.0)) {
            return;
        }
        owner_.prepare_gradient(true, rect, Point{}, Point{}, stops, spread, *cache);
    }

    void draw_retained_inset_box_shadow(const Rect rect, const double corner_radius, const Point shadow_offset,
                                        const double blur_radius, const double spread, const Color color,
                                        const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing()) {
            return;
        }
        owner_.prepare_inset_box_shadow(matrix(), rect, corner_radius, shadow_offset, blur_radius, spread, color,
                                        *cache);
    }

    // A turned run's map is the canvas's after draw_turned_text_utf8's
    // translate and quarter turn, made by the same canvas calls.
    void draw_retained_oriented_text_utf8(const Point origin, const std::string_view text, const FontSpec font,
                                          const Color, const TextOrientation orientation, const double degrees,
                                          const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !drawing()) {
            return;
        }
        if (degrees != 0.0) {
            owner_.prepare_oriented_text(matrix(), origin, text, font, orientation, degrees, *cache);
            return;
        }
        if (orientation == TextOrientation::horizontal) {
            owner_.prepare_text(matrix(), origin, text, font, *cache);
            return;
        }
        SkCanvas& canvas = *(*surface_).getCanvas();
        canvas.save();
        canvas.translate(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y));
        canvas.rotate(turned_run_degrees(orientation));
        const SkMatrix turned_matrix = canvas.getTotalMatrix();
        canvas.restore();
        owner_.prepare_oriented_text(turned_matrix, origin, text, font, orientation, degrees, *cache);
    }

    // A part raster keeps an image only where the composites give way.
    void draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, const Point origin,
                                   const double opacity, const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !raster || !drawing() || !turned() || !((*raster).scale().value > 0.0)) {
            return;
        }
        const double raster_scale = (*raster).scale().value;
        const DeviceExtent extent = (*raster).extent();
        const Rect destination{origin.x, origin.y, static_cast<double>(extent.width) / raster_scale,
                               static_cast<double>(extent.height) / raster_scale};
        owner_.prepare_part_image(matrix(), raster, destination, opacity, *cache);
    }
    void draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, const Rect destination,
                                          const double opacity,
                                          const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !raster || !drawing() || !turned()) {
            return;
        }
        owner_.prepare_part_image(matrix(), raster, destination, opacity, *cache);
    }

    // A material bakes wherever its own raster is not composited as it is:
    // no raster, or one made at another scale than the canvas's, a scaling
    // transform group's included (the frame route blits the bake there; the
    // raster's own draw paints the layers under such a group). A turning
    // group's map is not uniform, and prepare_material_bake refuses it.
    void draw_retained_baked_surface_material(const Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                              const std::shared_ptr<const PartRaster>& raster, const double,
                                              const std::shared_ptr<RetainedDrawCache>& cache) override {
        if (!cache || !material || !drawing()) {
            return;
        }
        // A raster made at the canvas's scale is composited as it is.
        const SkMatrix device = matrix();
        const bool composited = raster && device.isScaleTranslate() && device.getScaleX() == device.getScaleY() &&
                                static_cast<double>(device.getScaleX()) == (*raster).scale().value;
        if (composited) {
            return;
        }
        owner_.prepare_material_bake(device, bounds, material, *cache);
    }

    // An image drawn smaller than its pixels: the reduced copy draw_image
    // draws it from, made now (Impl::prepare_image), so the frame reads it.
    void draw_image(const ImageId image, const Rect destination, const double) override {
        if (!drawing()) {
            return;
        }
        owner_.prepare_image(image, matrix(), destination);
    }

    // Everything else draws nothing here.
    void clip_rect(Rect) override {}
    void clip_rounded_rect(Rect, double) override {}
    void clip_rounded_rect_corners(Rect, PaintCornerRadii) override {}
    void clip_path(PaintPathView, PolygonFillRule) override {}
    void fill_rect(Rect, Color) override {}
    void fill_rounded_rect(Rect, double, Color) override {}
    void stroke_rect(Rect, Color, double) override {}
    void stroke_rounded_rect(Rect, double, Color, double) override {}
    void fill_linear_gradient(Rect, Point, Point, std::span<const GradientStop>) override {}
    void fill_linear_gradient_spread(Rect, Point, Point, std::span<const GradientStop>, GradientSpreadMode) override {}
    void fill_radial_gradient(Rect, Point, Size, std::span<const GradientStop>) override {}
    void fill_radial_gradient_spread(Rect, Point, Size, std::span<const GradientStop>, GradientSpreadMode) override {}
    void fill_focal_radial_gradient(Rect, Point, Size, Point, std::span<const GradientStop>,
                                    GradientSpreadMode) override {}
    void draw_box_shadow(Rect, double, Point, double, double, Color) override {}
    void draw_inset_box_shadow(Rect, double, Point, double, double, Color) override {}
    void draw_line(Point, Point, Color, double) override {}
    void stroke_polyline(std::span<const Point>, const StrokeStyle&) override {}
    void fill_polygon(std::span<const Point>, Color, PolygonFillRule) override {}
    void fill_path(PaintPathView, Color, PolygonFillRule) override {}
    void stroke_path(PaintPathView, const StrokeStyle&) override {}
    void fill_band(std::span<const Point>, std::span<const Point>, Color) override {}
    void fill_rects(std::span<const Rect>, Color) override {}
    void fill_rects_each(std::span<const Rect>, std::span<const Color>) override {}
    void stroke_segments(std::span<const PaintSegment>, const StrokeStyle&) override {}
    void draw_markers(std::span<const Point>, const MarkerStyle&) override {}
    void fill_conic_gradient(Rect, Point, double, std::span<const GradientStop>) override {}
    void fill_checker(Rect, const CheckerPattern&) override {}
    void fill_grid_pattern(Rect, const GridPattern&) override {}
    void fill_hatch(Rect, const HatchPattern&) override {}
    void fill_rounded_rect_corners(Rect, PaintCornerRadii, Color) override {}
    void stroke_rounded_rect_corners(Rect, PaintCornerRadii, Color, double) override {}
    void draw_text_utf8(Point, std::string_view, FontSpec, Color) override {}
    void draw_turned_text_utf8(Point, std::string_view, FontSpec, Color, TextOrientation) override {}
    void draw_glyph_runs(Point, const GlyphRunsView&, FontSpec, Color) override {}
    void draw_text_runs(FontSpec, std::span<const TextRun>) override {}
    void draw_rotated_text_utf8(Point, std::string_view, FontSpec, Color, double) override {}
    void draw_rotated_glyph_runs(Point, const GlyphRunsView&, FontSpec, Color, double) override {}
    void draw_live_surface(std::shared_ptr<LiveSurface>, Rect, double) override {}
    void draw_part_raster(const std::shared_ptr<const PartRaster>&, Point, double) override {}
    void draw_part_raster_scaled(const std::shared_ptr<const PartRaster>&, Rect, double) override {}
    void draw_surface_material(Rect, const SurfaceMaterial&) override {}
    void draw_baked_surface_material(Rect, const std::shared_ptr<const SurfaceMaterial>&,
                                     const std::shared_ptr<const PartRaster>&, double) override {}
    void draw_image_region(ImageId, Rect, Rect, double) override {}
    void draw_image_region_sampled(ImageId, Rect, Rect, ImageSampling, double) override {}
    void draw_image_projected(ImageId, Rect, const PaintQuad&, double) override {}
    void fill_image_pattern(ImageId, Size, Rect, Size, ImagePatternWrap, double) override {}

private:
    // The device matrix a call made now will be drawn under.
    [[nodiscard]] SkMatrix matrix() const {
        const SkMatrix result = (*(*surface_).getCanvas()).getTotalMatrix();
        return result;
    }
    // Whether a call made now is drawn at all: the canvas exists and no
    // refused transform group is open.
    [[nodiscard]] bool drawing() const noexcept {
        const bool result = surface_ && refused_transforms_ == 0U;
        return result;
    }
    // Whether the raster's direct composites give way to a call made now:
    // a transform group that does more than translate is open.
    [[nodiscard]] bool turned() const noexcept {
        const bool result = !turned_.empty() && turned_.back() != 0U;
        return result;
    }

    Impl& owner_;
    sk_sp<SkSurface> surface_;
    std::int32_t floor_{1};
    // One entry per open save from the floor: 1 under a turning transform
    // group (as TextClipState::transformed), cleared not released.
    std::vector<std::uint8_t> turned_;
    std::size_t transform_depth_{};
    std::size_t refused_transforms_{};
};

SkiaRaster::Impl::Preparer& SkiaRaster::Impl::begin_preparing(const double device_scale) {
    if (!preparer) {
        preparer = std::make_unique<Preparer>(*this);
    }
    static_cast<void>((*preparer).begin(device_scale));
    return *preparer;
}

SkiaRaster::SkiaRaster() : impl_(std::make_unique<Impl>()) {
    // Selects stx_skia's SIMD tier for the process (stx_skia/simd.hpp) and installs its
    // kernels before the first draw; thread-safe and idempotent, so every raster calls it.
    // Skia's process scope goes in first, once for the process.
    static const bool skia_process_scope = install_skia_process_scope();
    static_cast<void>(skia_process_scope);
    SkGraphics::Init();
#if defined(STXLIB_MINMALLOCPP_FIXED_REGION)
    // The resource cache's limit, from the block's budget (skia_cache_bytes).
    static_cast<void>(SkGraphics::SetResourceCacheTotalByteLimit(stxlib::fixed_region_usage().budget / 16U));
#endif
    // The keeper's generators (drawing plan sub-plan 11), for keepers made
    // from here on; one stateless maker for the process.
    detail::install_paint_product_maker(&skia_paint_product_maker());
}
SkiaRaster::~SkiaRaster() = default;

bool SkiaRaster::register_typeface(FontRole role, std::uint16_t weight,
                                   bool italic, std::span<const std::byte> encoded) {
    if (encoded.empty() || encoded.size() > 64U * 1024U * 1024U) {
        return false;
    }
    sk_sp<SkData> data = SkData::MakeWithCopy(encoded.data(), encoded.size());
    const bool registered = (*impl_).register_font_data(role, weight, italic, std::move(data));
    return registered;
}

bool SkiaRaster::register_fallback_typeface(
    std::uint16_t weight, bool italic, std::span<const std::byte> encoded) {
    if (encoded.empty() || encoded.size() > 64U * 1024U * 1024U) {
        return false;
    }
    sk_sp<SkData> data = SkData::MakeWithCopy(encoded.data(), encoded.size());
    const bool registered = (*impl_).register_font_data(std::nullopt, weight, italic, std::move(data));
    return registered;
}

bool SkiaRaster::register_typeface_file(FontRole role, std::uint16_t weight,
                                        bool italic, const char* path) {
    sk_sp<SkData> data = read_font_file(path);
    const bool registered = (*impl_).register_font_data(role, weight, italic, std::move(data));
    return registered;
}

bool SkiaRaster::register_fallback_typeface_file(
    std::uint16_t weight, bool italic, const char* path) {
    sk_sp<SkData> data = read_font_file(path);
    const bool registered = (*impl_).register_font_data(std::nullopt, weight, italic, std::move(data));
    return registered;
}

bool SkiaRaster::register_bundled_fonts(std::shared_ptr<gui_forms::detail::BundledFontSet> set) {
    if (!set) {
        return false;
    }
    for (const gui_forms::detail::BundledFaceUse& use : gui_forms::detail::bundled_face_uses()) {
        // A fallback with a compiled coverage table is read only when text needs it.
        const std::optional<std::span<const gui_forms::detail::CodepointRange>> coverage =
            text::lazy_bundled_coverage(use);
        if (coverage) {
            const text::LazyFaceLoader loader = text::BundledFaceLoader{set, use.file_name};
            if (!(*impl_).register_lazy_font(use.weight, use.italic, *coverage, loader, use.language)) {
                return false;
            }
            continue;
        }
        const gui_forms::detail::FontFaceLoad load = (*set).face(use.file_name);
        const std::shared_ptr<const gui_forms::detail::SealedFontFace>* face = load.face();
        bool registered = false;
        if (face != nullptr) {
            const std::span<const std::byte> bytes = (*(*face)).bytes();
            registered = (*impl_).register_font_bytes(use.role, use.weight, use.italic, bytes, *face);
            if (registered && !use.role && use.language.tag != 0U) {
                (*impl_).mark_last_face_language(use.language);
            }
        }
        if (!registered && use.required) {
            return false;
        }
    }
    // The faces of the families with faces of their own (font-family: Selawik), each read the
    // first time text names its family; a role's family draws through the role's faces above.
    for (const FontFamilyRecord& family : bundled_font_families) {
        if (family.role.present()) {
            continue;
        }
        for (const FontFamilyFace& family_face : family.faces) {
            const text::LazyFaceLoader loader = text::BundledFaceLoader{set, family_face.file_name};
            if (!(*impl_).register_lazy_family_font(family.id, family_face.weight, family_face.italic, loader)) {
                return false;
            }
        }
    }
    (*impl_).bundled_fonts = std::move(set);
    return true;
}

struct SkiaFramebuffer final : public PaintFramebuffer, public LibraryAllocated {
public:
    SkiaRaster raster;
    // Stamps pixels(): the raster's buffer keeps its place for the
    // framebuffer's life, so only the framebuffer's death ends the views.
    gui_forms::detail::BorrowLender lender;
#if GUI_FORMS_CHECKED_BORROWS
    // Allocate the record at construction, where failure reaches
    // the factory's caller. A sub-surface can then take ownership
    // of the framebuffer on another thread. Each pixels() call
    // stamps its own borrow on the thread that holds it now.
    SkiaFramebuffer() { static_cast<void>(lender.stamp()); }
#endif
    bool begin(const ImageRegistry& images, Rect damage) override {
        if (!raster.synchronize_images(images)) {
            return false;
        }
        DamageRegion region;
        region.add(damage);
        raster.begin_frame(region);
        return true;
    }
    void end() override {
        raster.end_frame();
        // What this frame counted joins the maker's (FramebufferClipMasks).
        const std::uint64_t built = raster.clip_masks_built();
        const std::uint64_t reused = raster.clip_masks_reused();
        (*clip_masks).built.fetch_add(built - built_seen, std::memory_order_relaxed);
        (*clip_masks).reused.fetch_add(reused - reused_seen, std::memory_order_relaxed);
        built_seen = built;
        reused_seen = reused;
    }
    Painter& painter() noexcept override { return raster; }
    BorrowedMutableSpan<std::byte> pixels() noexcept override {
        std::byte* const bytes = static_cast<std::byte*>(const_cast<void*>(raster.pixels()));
        BorrowedMutableSpan<std::byte> view = gui_forms::detail::lend_mutable_view(bytes, raster.byte_size(), lender);
        return view;
    }
    std::size_t row_bytes() const noexcept override { return raster.row_bytes(); }
    std::uint32_t width() const noexcept override { return raster.pixel_width(); }
    std::uint32_t height() const noexcept override { return raster.pixel_height(); }
    // The maker's tally, and what of this raster's counts it holds already.
    std::shared_ptr<FramebufferClipMasks> clip_masks{};
    std::uint64_t built_seen{};
    std::uint64_t reused_seen{};
};
std::unique_ptr<PaintFramebuffer> SkiaRaster::create_framebuffer(Size logical_size, double scale) {
    if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(logical_size.width) ||
        !std::isfinite(logical_size.height) || logical_size.width <= 0 || logical_size.height <= 0 ||
        std::ceil(logical_size.width * scale) * std::ceil(logical_size.height * scale) > 16777216.0) {
        return {};
    }
    std::unique_ptr<SkiaFramebuffer> result = std::make_unique<SkiaFramebuffer>();
    (*result).clip_masks = (*impl_).framebuffer_clip_masks;
    for (const Impl::FontSource& source : (*impl_).font_sources) {
        bool registered = false;
        if (source.family.value != 0U) {
            registered = (*(*result).raster.impl_).register_lazy_family_font(source.family, source.weight,
                                                                            source.italic, source.loader);
        } else if (source.loader) {
            registered = (*(*result).raster.impl_).register_lazy_font(source.weight, source.italic,
                                                                     source.coverage, source.loader, source.language);
        } else {
            registered = (*(*result).raster.impl_).register_font_bytes(source.role, source.weight, source.italic,
                                                                      source.bytes, source.owner);
            if (registered && source.language.tag != 0U) {
                (*(*result).raster.impl_).mark_last_face_language(source.language);
            }
        }
        if (!registered) {
            return {};
        }
    }
    (*(*result).raster.impl_).bundled_fonts = (*impl_).bundled_fonts;
    // Refused, the raster has no surface (replace_surface): no framebuffer.
    if (!(*result).raster.resize(logical_size, scale) || (*result).raster.pixels() == nullptr) {
        return {};
    }
    return result;
}

bool SkiaRaster::resize(Size logical_size, double scale) {
    if (!std::isfinite(scale) || scale <= 0.0 || logical_size.width <= 0.0 ||
        logical_size.height <= 0.0) {
        return false;
    }
    const double requested_width = std::ceil(logical_size.width * scale);
    const double requested_height = std::ceil(logical_size.height * scale);
    if (requested_width > static_cast<double>(std::numeric_limits<std::int32_t>::max()) ||
        requested_height > static_cast<double>(std::numeric_limits<std::int32_t>::max())) {
        return false;
    }
    const std::int32_t width = std::max(1, static_cast<std::int32_t>(requested_width));
    const std::int32_t height = std::max(1, static_cast<std::int32_t>(requested_height));
    return replace_surface(width, height, logical_size, scale);
}

bool SkiaRaster::resize(const detail::RasterExtent& extent) {
    const DeviceExtent device = extent.device();
    constexpr std::uint32_t largest = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
    if (device.width == 0U || device.height == 0U || device.width > largest || device.height > largest) {
        return false;
    }
    return replace_surface(static_cast<std::int32_t>(device.width), static_cast<std::int32_t>(device.height),
                           extent.logical().size(), extent.scale().value());
}

// Both resize entries end here: the surface replaced at `width` x `height`
// device pixels, or kept (false) when it already has them at `scale`.
bool SkiaRaster::replace_surface(const std::int32_t width, const std::int32_t height, const Size logical_size,
                                 const double scale) {
    if ((*impl_).surface && width == (*(*impl_).surface).width() &&
        height == (*(*impl_).surface).height() && scale == (*impl_).scale) {
        (*impl_).logical_size = logical_size;
        return false;
    }
    // The host-facing surface contract is premultiplied BGRA8 on every target
    // (SK2), named explicitly: Skia's N32 alias follows the build's native
    // channel order, which would make identical renderer commands expose
    // different bytes across hosts.
    const SkImageInfo info = SkImageInfo::Make(
        width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB());
    Impl& impl = *impl_;
    // The window surface and the block under it given back: after a refusal,
    // pixels() is null until the next resize makes a surface.
    struct DropSurface final {
        Impl& impl;
        void operator()() const noexcept {
            impl.surface.reset();
            impl.raster_pixels = stxlib::GrowableBlock{};
            impl.raster_row_bytes = 0U;
            impl.raster_widest = 0;
            impl.surface_carried = false;
        }
    };
    const DropSurface drop_surface{impl};
    // At an unchanged scale the pixels both extents cover stay as they were,
    // so a host need repaint only what the resize exposed; at a new scale
    // nothing lines up and the surface starts clear.
    const bool same_scale = impl.surface && scale == impl.scale;
    if (impl.surface && !same_scale) {
        // At a new scale nothing of the old pixels is carried, so the old
        // surface and its block go before the new ones are made: a resize
        // never holds two rasters it does not need (a fixed block's memory
        // cannot grow).
        drop_surface();
    }
    const std::int32_t kept_width = same_scale ? (*impl.surface).width() : 0;
    const std::int32_t kept_height = same_scale ? (*impl.surface).height() : 0;
    const std::int32_t previous_width = impl.surface ? (*impl.surface).width() : 0;
    if (impl.surface) {
        // Nothing holds a snapshot of the window surface; were one held, it
        // copies now, before its pixels change under it.
        static_cast<void>((*impl.surface).notifyContentWillChange(SkSurface::kRetain_ContentChangeMode));
    }
    const std::size_t row_bytes = static_cast<std::size_t>(width) * 4U;
    const std::size_t rows_bytes = impl.raster_row_bytes * static_cast<std::size_t>(height);
    const bool fits = impl.raster_pixels.data() != nullptr && row_bytes <= impl.raster_row_bytes &&
                      static_cast<std::size_t>(height) <= impl.raster_pixels.reserved() / impl.raster_row_bytes;
    bool carried = false;
    if (!fits) {
        // The first surface, or one wider or taller than the reservation: a
        // new block, whose pixels read zero (transparent), the overlap
        // copied across; the old block goes after the surface that wraps it.
        stxlib::GrowableBlock made;
        std::size_t made_row_bytes = 0U;
        bool reserved = reserve_raster_pixels(width, height, made, made_row_bytes);
        if (!reserved && impl.surface) {
            // Refused while the old surface is held: the old one goes
            // (nothing is carried) and the new block is asked for again in
            // its memory.
            drop_surface();
            reserved = reserve_raster_pixels(width, height, made, made_row_bytes);
        }
        sk_sp<SkSurface> replacement =
            reserved ? SkSurfaces::WrapPixels(info, made.data(), made_row_bytes) : sk_sp<SkSurface>();
        if (!replacement) {
            // Refused: no surface rather than the old one at the old size, so
            // pixels() is null and the host's draw sees the refusal (the
            // window manager's degrade on refusal); the next resize asks again.
            drop_surface();
            impl.logical_size = logical_size;
            impl.scale = scale;
            return true;
        }
        // A refusal above dropped the old surface: nothing is left to carry.
        if (same_scale && impl.surface) {
            carried = carry_overlap(*impl.surface, *replacement);
        }
        impl.surface = std::move(replacement);
        impl.raster_pixels = static_cast<stxlib::GrowableBlock&&>(made);
        impl.raster_row_bytes = made_row_bytes;
        impl.raster_widest = width;
    } else {
        // In place: the rows keep their stride, so the overlap is already
        // where the new extent reads it.
        sk_sp<SkSurface> replacement =
            SkSurfaces::WrapPixels(info, impl.raster_pixels.data(), impl.raster_row_bytes);
        if (!replacement || impl.raster_pixels.grow_to(rows_bytes).failed()) {
            // Refused in place: as a refused new block, no surface, so the
            // host's draw sees the refusal; the next resize asks again.
            drop_surface();
            impl.logical_size = logical_size;
            impl.scale = scale;
            return true;
        }
        impl.surface = std::move(replacement);
        impl.raster_pixels.shrink_to(rows_bytes);
        clear_exposed(impl.raster_pixels.data(), impl.raster_row_bytes, width, height, kept_width, kept_height,
                      previous_width, impl.raster_widest);
        impl.raster_widest = std::max(impl.raster_widest, width);
        carried = same_scale && kept_width > 0 && kept_height > 0;
    }
    impl.surface_carried = carried;
    impl.logical_size = logical_size;
    impl.scale = scale;
    return true;
}

bool SkiaRaster::carried_on_resize() const noexcept {
    const bool carried = (*impl_).surface_carried;
    return carried;
}

void SkiaRaster::begin_frame(const DamageRegion& damage) {
    // A new frame: frames an earlier one drew and nobody took are not this
    // frame's (a capture's framebuffer is never asked).
    painted_live_frames_.clear();
    (*impl_).close_groups();
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr) {
        return;
    }
    (*canvas).restoreAll();
    (*canvas).resetMatrix();
    (*canvas).scale(static_cast<SkScalar>((*impl_).scale),
                  static_cast<SkScalar>((*impl_).scale));
    (*canvas).save();
    (*impl_).save_floor = (*canvas).getSaveCount();
    (*impl_).offset = Point{};
    (*impl_).saved_offsets.clear();

    if (!damage.empty()) {
        const SkRegion region = surface_damage_region(damage, (*impl_).scale, (*canvas).getBaseLayerSize());
        (*canvas).resetMatrix();
        (*canvas).clipRegion(region);
        (*canvas).scale(static_cast<SkScalar>((*impl_).scale),
                      static_cast<SkScalar>((*impl_).scale));
        (*impl_).reset_text_clips(*canvas, &region);
    } else {
        (*impl_).reset_text_clips(*canvas, nullptr);
    }
}

void SkiaRaster::clear_transparent() {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr) {
        return;
    }
    (*canvas).clear(SK_ColorTRANSPARENT);
}

std::uint64_t SkiaRaster::draw_frame(const FrameBatch& batch) {
    bool planned = false;
    for (const FrameBatchItem& item : batch.items) {
        if (item.kind == FrameBatchItemKind::paint_item) {
            planned = true;
            break;
        }
    }
    Impl& impl = *impl_;
    if (!planned || impl.group_depth != 0U || impl.transform_depth != 0U || impl.refused_transforms_open != 0U) {
        return Painter::draw_frame(batch);
    }
    // The frame's own surface, never an open group's layer (as scroll_copy).
    SkCanvas* canvas = nullptr;
    if (impl.surface) {
        canvas = (*impl.surface).getCanvas();
    }
    if (canvas == nullptr) {
        return Painter::draw_frame(batch);
    }
    // The kernels write device pixels at the batch's scale from the frame's
    // origin: a canvas under any other matrix (a raster at another scale
    // than the window's, as an offscreen capture at another scale paints,
    // or a translation the caller left open) draws through the default,
    // which replays under the canvas's own matrix.
    const SkMatrix& matrix = (*canvas).getTotalMatrix();
    const SkScalar batch_scale = static_cast<SkScalar>(batch.scale);
    constexpr SkScalar matrix_tolerance = 1.0e-6F;
    if (!matrix.isScaleTranslate() || std::fabs(matrix.getTranslateX()) > matrix_tolerance ||
        std::fabs(matrix.getTranslateY()) > matrix_tolerance ||
        std::fabs(matrix.getScaleX() - batch_scale) > matrix_tolerance ||
        std::fabs(matrix.getScaleY() - batch_scale) > matrix_tolerance) {
        return Painter::draw_frame(batch);
    }
    const std::optional<SkPixmap> peeked = (*canvas).peekPixels();
    if (!peeked || (*peeked).colorType() != kBGRA_8888_SkColorType || (*peeked).width() <= 0 ||
        (*peeked).height() <= 0) {
        return Painter::draw_frame(batch);
    }
    const SkPixmap& pixels = *peeked;
    frame::FrameTarget target{};
    target.pixels = static_cast<std::uint8_t*>(pixels.writable_addr());
    target.row_bytes = pixels.rowBytes();
    target.width = static_cast<std::uint32_t>(pixels.width());
    target.height = static_cast<std::uint32_t>(pixels.height());
    target.opaque = pixels.alphaType() == kOpaque_SkAlphaType;
    // The kernels write past the canvas clip, so they are handed it: the
    // recorded clip (TextClipState) as disjoint rectangles, the damage
    // region's pieces within the rectangle clips. A clip no rectangles
    // describe (rounded, a path, untracked, under a turn) draws through the
    // default, which Skia clips.
    const Impl::TextClipState* const clip = impl.current_text_clip(*canvas);
    if (clip == nullptr || (*clip).rounded || (*clip).mask || (*clip).path_clipped || (*clip).transformed) {
        return Painter::draw_frame(batch);
    }
    impl.frame_clip_rects.clear();
    const SkRect& clip_rect = (*clip).rect;
    const Rect bounds{static_cast<double>(clip_rect.left()), static_cast<double>(clip_rect.top()),
                      static_cast<double>(clip_rect.width()), static_cast<double>(clip_rect.height())};
    if (!clip_rect.isEmpty()) {
        if ((*clip).region_limited) {
            for (SkRegion::Iterator piece((*clip).region); !piece.done(); piece.next()) {
                const SkIRect area = piece.rect();
                const Rect piece_rect{static_cast<double>(area.left()), static_cast<double>(area.top()),
                                      static_cast<double>(area.width()), static_cast<double>(area.height())};
                const Rect kept = Rect::intersection(bounds, piece_rect);
                if (!kept.empty()) {
                    impl.frame_clip_rects.push_back(kept);
                }
            }
        } else {
            impl.frame_clip_rects.push_back(bounds);
        }
    }
    target.clipped = true;
    target.clip_rects = std::span<const Rect>(impl.frame_clip_rects.data(), impl.frame_clip_rects.size());
    return (*impl.generator()).draw(batch, target, *this);
}

bool SkiaRaster::Impl::kernel_draw(SkCanvas& target, frame::FrameKernelInput& input, const Rect reach) {
    TextClipState* const state = current_text_clip(target);
    if (state == nullptr || (*state).path_clipped || (*state).transformed || (*state).shaped_clips > 1U) {
        return false;
    }
    const bool shaped = (*state).shaped_clips == 1U;
    if (shaped && !(*state).outline) {
        return false;
    }
    // The composites' kinds keep a rounded clip themselves and follow a path
    // clip's mask (the coverage a batch's item follows): under a path clip
    // with no mask they draw as they did.
    const bool composite = input.kind == frame::FrameRouteKind::pixels_in_place ||
                           input.kind == frame::FrameRouteKind::pixels_other ||
                           input.kind == frame::FrameRouteKind::coverage_mask ||
                           input.kind == frame::FrameRouteKind::glyphs;
    const bool path_clip = shaped && (*(*state).outline).outline == detail::PaintOutline::path;
    if (composite && path_clip) {
        if (!(*state).mask) {
            return false;
        }
        const ClipMaskStore& mask = *(*state).mask;
        const std::size_t entries =
            static_cast<std::size_t>(mask.bounds.width) * static_cast<std::size_t>(mask.bounds.height);
        if (entries == 0U) {
            return true;
        }
        input.clip_coverage = std::span<const std::uint16_t>(mask.data(), entries);
        input.clip_left = mask.bounds.left;
        input.clip_top = mask.bounds.top;
        input.clip_width = mask.bounds.width;
        input.clip_height = mask.bounds.height;
    }
    const std::optional<SkPixmap> peeked = target.peekPixels();
    if (!peeked) {
        return false;
    }
    const SkPixmap& pixels = *peeked;
    const bool opaque = pixels.alphaType() == kOpaque_SkAlphaType;
    if (pixels.colorType() != kBGRA_8888_SkColorType || (!opaque && pixels.alphaType() != kPremul_SkAlphaType) ||
        pixels.width() <= 0 || pixels.height() <= 0) {
        return false;
    }
    // The map as a paint list holds an item's (the frame's scale times the
    // caller's translation, in double: snap_transform).
    const SnapTransform transform = snap_transform_of(target);
    if (!transform.axis_aligned) {
        return false;
    }
    input.axis_aligned = true;
    input.map_a = transform.scale_x;
    input.map_d = transform.scale_y;
    input.map_e = transform.translate_x;
    input.map_f = transform.translate_y;
    input.map_b = 0.0;
    input.map_c = 0.0;
    const double left = reach.x * input.map_a + input.map_e;
    const double top = reach.y * input.map_d + input.map_f;
    const double right = reach.right() * input.map_a + input.map_e;
    const double bottom = reach.bottom() * input.map_d + input.map_f;
    input.box = Rect{std::min(left, right), std::min(top, bottom), std::fabs(right - left), std::fabs(bottom - top)};
    // Under a shaped clip, the rectangle clips alone: the kernels cut them
    // by the clip's outline (or by its mask, or the composites' own rounded
    // clip), as they do for a batch's item.
    const SkRect& clip_rect = shaped ? (*state).rect_clips : (*state).rect;
    input.clip = Rect{static_cast<double>(clip_rect.left()), static_cast<double>(clip_rect.top()),
                      static_cast<double>(clip_rect.width()), static_cast<double>(clip_rect.height())};
    if (shaped) {
        const ShapedClipOutline& outline = *(*state).outline;
        input.shaped_clip = true;
        input.clip_geometry = true;
        input.clip_nested = false;
        input.clip_outline = outline.outline;
        input.clip_rect = outline.rect;
        input.clip_radii = outline.radii;
        input.clip_verbs = std::span<const PaintPathVerb>(outline.verbs.data(), outline.verbs.size());
        input.clip_points = std::span<const Point>(outline.points.data(), outline.points.size());
        input.clip_fill_rule = outline.fill_rule;
        input.clip_map = outline.map;
        input.clip_identity = &outline;
        kernel_clip_held = (*state).outline;
    }
    frame::FrameTarget frame_target{};
    frame_target.pixels = static_cast<std::uint8_t*>(pixels.writable_addr());
    frame_target.row_bytes = pixels.rowBytes();
    frame_target.width = static_cast<std::uint32_t>(pixels.width());
    frame_target.height = static_cast<std::uint32_t>(pixels.height());
    frame_target.opaque = opaque;
    if ((*state).region_limited) {
        // Disjoint region rectangles, within the recorded clip (draw_frame's
        // cut): no pixel is blended twice.
        kernel_clip_rects.clear();
        for (SkRegion::Iterator piece((*state).region); !piece.done(); piece.next()) {
            const SkIRect area = piece.rect();
            const Rect piece_rect{static_cast<double>(area.left()), static_cast<double>(area.top()),
                                  static_cast<double>(area.width()), static_cast<double>(area.height())};
            const Rect kept = Rect::intersection(input.clip, piece_rect);
            if (!kept.empty()) {
                kernel_clip_rects.push_back(kept);
            }
        }
        frame_target.clipped = true;
        frame_target.clip_rects = std::span<const Rect>(kernel_clip_rects.data(), kernel_clip_rects.size());
        if (kernel_clip_rects.empty()) {
            return true;
        }
    }
    const bool drawn = (*generator()).draw_now(input, frame_target);
    return drawn;
}

SkiaRaster::Impl::ShapedClipOutline SkiaRaster::Impl::path_outline(const PaintPathView path,
                                                                     const PolygonFillRule rule) {
    ShapedClipOutline outline{};
    outline.outline = detail::PaintOutline::path;
    outline.verbs.assign(path.verbs.begin(), path.verbs.end());
    outline.points.assign(path.points.begin(), path.points.end());
    outline.fill_rule = rule;
    outline.rect = paint_path_bounds(path);
    return outline;
}

bool SkiaRaster::Impl::kernel_gradient(SkCanvas& target, frame::FrameKernelInput& input, const Rect rect,
                                       const std::span<const GradientStop> stops) {
    if (!rect.finite()) {
        return false;
    }
    const bool same_stops = kernel_ramp_stops.size() == stops.size() &&
                            std::equal(stops.begin(), stops.end(), kernel_ramp_stops.begin());
    if (!same_stops) {
        detail::sample_gradient_ramp(stops, kernel_ramp);
        kernel_ramp_stops.assign(stops.begin(), stops.end());
    }
    input.kind = frame::FrameRouteKind::gradient;
    input.rect = rect;
    input.stops = stops;
    input.ramp_offsets = std::span<const float>(kernel_ramp.offsets.data(), kernel_ramp.offsets.size());
    input.ramp_samples = std::span<const std::uint32_t>(kernel_ramp.samples.data(), kernel_ramp.samples.size());
    const bool drawn = kernel_draw(target, input, outset_rect(rect, 1.0));
    return drawn;
}

bool SkiaRaster::Impl::kernel_shadow(SkCanvas& target, const Rect rect, const double corner_radius,
                                     const Point shadow_offset, const double blur_radius, const double spread,
                                     const Color color, const bool inset) {
    if (!rect.finite() || !std::isfinite(corner_radius) || !std::isfinite(shadow_offset.x) ||
        !std::isfinite(shadow_offset.y) || !std::isfinite(blur_radius) || !std::isfinite(spread)) {
        return false;
    }
    frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::shadow, color);
    input.rect = rect;
    input.radii = uniform_corners(corner_radius);
    input.shadow_offset = shadow_offset;
    input.shadow_blur = blur_radius;
    input.shadow_spread = spread;
    input.inset = inset;
    // An outer shadow reaches its blur's three sigmas and more past the
    // rectangle moved and grown; an inset one stays inside the rectangle.
    Rect reach = outset_rect(rect, 1.0);
    if (!inset) {
        const Rect moved{rect.x + shadow_offset.x, rect.y + shadow_offset.y, rect.width, rect.height};
        const double around = std::fabs(spread) + blur_radius * 3.0 + 2.0;
        const Rect grown = outset_rect(moved, around);
        const double left = std::min(reach.x, grown.x);
        const double top = std::min(reach.y, grown.y);
        reach = Rect{left, top, std::max(reach.right(), grown.right()) - left,
                     std::max(reach.bottom(), grown.bottom()) - top};
    }
    const bool drawn = kernel_draw(target, input, reach);
    return drawn;
}

void SkiaRaster::Impl::note_shaped_clip(SkCanvas& target, ShapedClipOutline outline, const Point* const placed) {
    TextClipState* const state = current_text_clip(target);
    if (state == nullptr) {
        return;
    }
    (*state).shaped_clips = (*state).shaped_clips + 1U;
    (*state).outline.reset();
    const SnapTransform transform = snap_transform_of(target);
    if (!transform.axis_aligned) {
        return;
    }
    const double translate_x = placed != nullptr ? (*placed).x : transform.translate_x;
    const double translate_y = placed != nullptr ? (*placed).y : transform.translate_y;
    outline.map = detail::PaintMap{transform.scale_x, 0.0, 0.0, transform.scale_y, translate_x, translate_y};
    (*state).outline = gui_forms::detail::make_library_shared<const ShapedClipOutline>(std::move(outline));
}

namespace {

// Releases the reference an image keep-alive holds (frame_image).
void release_image(const void* const image) noexcept {
    SkSafeUnref(static_cast<const SkImage*>(image));
}

} // namespace

bool SkiaRaster::Impl::frame_image(const void* const context, const ImageId image, const std::uint32_t reduced_width,
                                   const std::uint32_t reduced_height, frame::FrameImagePixels& pixels) {
    const Impl& impl = *static_cast<const Impl*>(context);
    const ImageMap::const_iterator found = impl.images.find(image.value);
    if (found == impl.images.end() || !(*found).second.image) {
        return false;
    }
    const SkImage* read = (*found).second.image.get();
    if (reduced_width != 0U || reduced_height != 0U) {
        const DownscaledImage* const kept =
            impl.kept_downscaled(image.value, (*found).second.content_hash, static_cast<std::int32_t>(reduced_width),
                                 static_cast<std::int32_t>(reduced_height));
        if (kept == nullptr || !(*kept).pixels) {
            return false;
        }
        read = (*kept).pixels.get();
    }
    const std::optional<SkPixmap> peeked = (*read).peekPixels();
    if (!peeked || (*peeked).colorType() != kBGRA_8888_SkColorType || (*peeked).alphaType() != kPremul_SkAlphaType) {
        return false;
    }
    const SkPixmap& view = *peeked;
    pixels.pixels = std::span<const std::uint8_t>(static_cast<const std::uint8_t*>(view.addr()), view.computeByteSize());
    pixels.width = static_cast<std::uint32_t>(view.width());
    pixels.height = static_cast<std::uint32_t>(view.height());
    pixels.row_bytes = view.rowBytes();
    pixels.solid = (*read).isOpaque();
    // Held for the frame: a draw the painter replays in it may evict the
    // copy from the cache.
    SkSafeRef(read);
    pixels.owner = std::shared_ptr<const void>(read, &release_image);
    return true;
}

bool SkiaRaster::scroll_copy(const Rect clip, const Point offset) {
    // The frame's own surface, never an open group's layer.
    SkCanvas* canvas = nullptr;
    if ((*impl_).surface) {
        canvas = (*(*impl_).surface).getCanvas();
    }
    if (canvas == nullptr) {
        return false;
    }
    const std::optional<SkPixmap> peeked = (*canvas).peekPixels();
    if (!peeked || (*peeked).colorType() != kBGRA_8888_SkColorType) {
        return false;
    }
    const SkPixmap& pixels = *peeked;
    const double scale = (*impl_).scale;
    const double values[] = {clip.x * scale, clip.y * scale, clip.width * scale, clip.height * scale,
                             offset.x * scale, offset.y * scale};
    for (const double value : values) {
        if (!std::isfinite(value) || std::abs(value - std::round(value)) > 1.0e-6) {
            return false;
        }
    }
    // Device rectangles: the clip within the surface, and the destination,
    // the clip's pixels that receive a pixel from inside it.
    const std::int64_t width = pixels.width();
    const std::int64_t height = pixels.height();
    const std::int64_t rounded_left = stxlib::round_to_i64_saturated(values[0]);
    const std::int64_t rounded_top = stxlib::round_to_i64_saturated(values[1]);
    const std::int64_t rounded_right = stxlib::round_to_i64_saturated(values[0] + values[2]);
    const std::int64_t rounded_bottom = stxlib::round_to_i64_saturated(values[1] + values[3]);
    const std::int64_t left = std::clamp(rounded_left, std::int64_t{0}, width);
    const std::int64_t top = std::clamp(rounded_top, std::int64_t{0}, height);
    const std::int64_t right = std::clamp(rounded_right, left, width);
    const std::int64_t bottom = std::clamp(rounded_bottom, top, height);
    const std::int64_t dx = stxlib::round_to_i64_saturated(values[4]);
    const std::int64_t dy = stxlib::round_to_i64_saturated(values[5]);
    const std::int64_t destination_left = std::max(left, left + dx);
    const std::int64_t destination_right = std::min(right, right + dx);
    const std::int64_t destination_top = std::max(top, top + dy);
    const std::int64_t destination_bottom = std::min(bottom, bottom + dy);
    if (destination_left >= destination_right || destination_top >= destination_bottom) {
        return true;
    }
    const std::size_t row_bytes = static_cast<std::size_t>(destination_right - destination_left) * 4U;
    const std::int64_t rows = destination_bottom - destination_top;
    // Rows move toward the copy's direction: a row is read before the copy
    // overwrites it. memmove handles the overlap within a row.
    for (std::int64_t step = 0; step < rows; ++step) {
        const std::int64_t row = dy > 0 ? destination_bottom - 1 - step : destination_top + step;
        void* const target = pixels.writable_addr(static_cast<std::int32_t>(destination_left), static_cast<std::int32_t>(row));
        const void* const source = pixels.addr(static_cast<std::int32_t>(destination_left - dx), static_cast<std::int32_t>(row - dy));
        std::memmove(target, source, row_bytes);
    }
    return true;
}

void SkiaRaster::clip_damage(const DamageRegion& damage) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || damage.empty()) {
        return;
    }
    const SkRegion region = surface_damage_region(damage, (*impl_).scale, (*canvas).getBaseLayerSize());
    // Regions are in device pixels; restore the logical matrix afterwards.
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    (*canvas).resetMatrix();
    (*canvas).clipRegion(region);
    (*canvas).setMatrix(matrix);
    if (Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas)) {
        if ((*state).region_limited) {
            (*state).region.op(region, SkRegion::kIntersect_Op);
        } else {
            (*state).region = region;
        }
        (*state).region_limited = true;
    }
}

void SkiaRaster::end_frame() {
    (*impl_).close_groups();
    (*impl_).trim_groups();
    if (SkCanvas* canvas = (*impl_).canvas()) {
        (*canvas).restoreAll();
    }
    (*impl_).text_clips.clear();
    (*impl_).offset = Point{};
    (*impl_).saved_offsets.clear();
}


// D4: brings a kept BGRA image up to date by copying only the rectangle
// of its open patch run. The record found is the one synchronized before
// the run (keyed by the run's base image at its base hash) or during it
// (named by patch_runs). Returns false, changing nothing, when no such
// record exists or its pixels are shared; the caller then copies the whole
// image.
bool SkiaRaster::apply_image_patch(const ImageResourceView& resource) {
    const ImagePatchRegion& region = resource.patched;
    if (region.base_hash == 0U ||
        resource.encoding != ImageResourceEncoding::bgra32_premultiplied) {
        return false;
    }
    std::uint64_t key = region.base_image;
    Impl::ImageMap::iterator found = (*impl_).images.find(key);
    bool current = found != (*impl_).images.end() &&
                   (*found).second.content_hash == region.base_hash;
    if (!current) {
        const std::unordered_map<std::uint64_t, std::uint64_t>::const_iterator run =
            (*impl_).patch_runs.find(region.base_image);
        if (run == (*impl_).patch_runs.end()) {
            return false;
        }
        key = (*run).second;
        found = (*impl_).images.find(key);
        current = found != (*impl_).images.end() &&
                  (*found).second.patch_base_image == region.base_image;
    }
    if (!current) {
        return false;
    }
    Impl::DecodedImage& kept = (*found).second;
    const std::size_t width = static_cast<std::size_t>(resource.metadata.width);
    const std::size_t height = static_cast<std::size_t>(resource.metadata.height);
    const std::size_t row_bytes = width * 4U;
    if (!kept.pixels || !kept.image || kept.row_bytes != row_bytes ||
        static_cast<std::size_t>((*kept.image).width()) != width ||
        static_cast<std::size_t>((*kept.image).height()) != height ||
        resource.row_bytes != row_bytes || resource.encoded.size() != row_bytes * height ||
        static_cast<std::uint64_t>(region.x) + region.width > width ||
        static_cast<std::uint64_t>(region.y) + region.height > height) {
        return false;
    }
    // The image shares the pixels: release it so that they are written
    // with no reader, then make a new image over them.
    const SkImageInfo info = (*kept.image).imageInfo();
    kept.image.reset();
    kept.device_tile.reset();
    if (!(*kept.pixels).unique()) {
        (*impl_).images.erase(found);
        return false;
    }
    std::byte* const destination = static_cast<std::byte*>((*kept.pixels).writable_data());
    const std::size_t origin = static_cast<std::size_t>(region.y) * row_bytes +
                               static_cast<std::size_t>(region.x) * 4U;
    const std::size_t span_bytes = static_cast<std::size_t>(region.width) * 4U;
    for (std::uint32_t row = 0U; row < region.height; ++row) {
        const std::size_t offset = origin + static_cast<std::size_t>(row) * row_bytes;
        std::memcpy(destination + offset, resource.encoded.data() + offset, span_bytes);
    }
    sk_sp<SkImage> image = SkImages::RasterFromData(info, kept.pixels, row_bytes);
    if (!image) {
        (*impl_).images.erase(found);
        return false;
    }
    Impl::DecodedImage record = std::move(kept);
    record.image = std::move(image);
    record.content_hash = resource.content_hash;
    record.patch_base_image = region.base_image;
    record.device_tile_opaque = false;
    (*impl_).images.erase(found);
    (*impl_).images[resource.image.value] = std::move(record);
    (*impl_).patch_runs[region.base_image] = resource.image.value;
    ++(*impl_).image_patches_applied;
    return true;
}

std::uint64_t SkiaRaster::image_patches_applied() const noexcept {
    return (*impl_).image_patches_applied;
}

// The images the walk would decode one after another, decoded together on
// the shared pool's workers, idle at the walk: the registry's encoded
// images this raster does not hold at their content (decoded_ahead), and
// the bundled images a theme has named that it does not hold yet. Each
// decodes on its own; the walk then takes their pixels. Fewer than two
// leaves them to the walk. A pool busy with another batch is waited for in
// turn, not skipped (run_between_frames); without workers they decode here,
// one after another. The decode stays at the same walk.
void SkiaRaster::decode_ahead(const ImageRegistry& registry, const std::vector<ImageId>& ids,
                              const std::vector<ImageId>& bundled) {
    std::vector<DecodeAhead>& jobs = (*impl_).decoded_ahead;
    jobs.clear();
    for (const ImageId id : ids) {
        const stxlib::Optional<ImageResourceView> resource = registry.find(id);
        if (resource.absent()) {
            continue;
        }
        const ImageResourceView& view = *resource.value();
        if (view.encoding == ImageResourceEncoding::bgra32_premultiplied) {
            continue;
        }
        const Impl::ImageMap::const_iterator existing = (*impl_).images.find(id.value);
        if (existing != (*impl_).images.end() && (*existing).second.content_hash == view.content_hash) {
            continue;
        }
        const std::uint32_t largest = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
        if (view.metadata.width > largest || view.metadata.height > largest) {
            continue;
        }
        DecodeAhead job{};
        job.resource = view;
        job.info = SkImageInfo::Make(static_cast<std::int32_t>(view.metadata.width),
                                     static_cast<std::int32_t>(view.metadata.height), kBGRA_8888_SkColorType,
                                     kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
        job.row_bytes = job.info.minRowBytes();
        const std::optional<std::size_t> bytes = job.info.checkedByteSize(job.row_bytes);
        if (!bytes || *bytes != view.metadata.decoded_byte_count) {
            continue;
        }
        job.bytes = *bytes;
        jobs.push_back(std::move(job));
    }
    stx::Vector<ImageId> named{};
    for (const ImageId id : bundled) {
        if (!(*impl_).images.contains(id.value)) {
            named.append_or_throw(id);
        }
    }
    if (jobs.size() + named.size() < 2U) {
        return;
    }
    std::vector<AtomicTask> tasks{};
    tasks.reserve(jobs.size() + named.size());
    for (DecodeAhead& job : jobs) {
        tasks.push_back(AtomicTask{&decode_ahead_task, &job});
    }
    for (ImageId& id : named.mutable_view()) {
        tasks.push_back(AtomicTask{&decode_bundled_task, &id});
    }
    static_cast<void>((*(*impl_).generator()).run_between_frames(tasks));
}

bool SkiaRaster::synchronize_images(const ImageRegistry& registry) {
    const ImageRegistrySnapshot snapshot = registry.snapshot();
    const bool same_registry = &registry == (*impl_).image_registry;
    // A bundled image named since the last walk (a theme compiled later) is
    // walked to, though the registry did not change.
    const std::uint64_t bundled_named = gui_forms::detail::bundled_images_named();
    if (same_registry && snapshot.revision == (*impl_).image_registry_revision &&
        bundled_named == (*impl_).bundled_images_named) {
        return (*impl_).image_registry_synchronized;
    }
    if (!same_registry) {
        (*impl_).images.clear();
        (*impl_).patch_runs.clear();
    }

    bool synchronized = true;
    // One shared owned decoder for the batch (src/core/image/resource_pixels).
    gui_forms::image::ResourcePixelDecoder decoder{};
    std::unordered_set<std::uint64_t> active;
    // The registry's own images, then those that ship with GUI.Forms and a
    // theme has named, which no registry lists but every registry finds by
    // id (bundled_images.hpp): a theme's overlay image draws one by id. A
    // bundled one is decoded once for the process, at the first walk after
    // it is named, and shared (bundled_decoded).
    std::vector<ImageId> ids = registry.image_ids();
    const std::vector<ImageId> bundled = gui_forms::detail::named_bundled_image_ids();
    decode_ahead(registry, ids, bundled);
    ids.insert(ids.end(), bundled.begin(), bundled.end());
    for (const ImageId id : ids) {
        active.insert(id.value);
        const stxlib::Optional<ImageResourceView> resource = registry.find(id);
        if (resource.absent()) {
            synchronized = false;
            continue;
        }
        const Impl::ImageMap::const_iterator existing = (*impl_).images.find(id.value);
        if (existing != (*impl_).images.end() &&
            (*existing).second.content_hash == ((*resource.value())).content_hash) {
            continue;
        }
        // A bundled image: a reference to the process's one decode.
        if (gui_forms::detail::is_bundled_image(id)) {
            const BundledDecoded* const shared = bundled_decoded(id);
            if (shared == nullptr) {
                (*impl_).images.erase(id.value);
                synchronized = false;
                continue;
            }
            Impl::DecodedImage record{};
            record.content_hash = (*shared).content_hash;
            record.image = (*shared).image;
            record.pixels_opaque = (*shared).opaque;
            record.drawn_as_copy = false;
            (*impl_).images[id.value] = std::move(record);
            continue;
        }
        if (apply_image_patch((*resource.value()))) {
            continue;
        }

        if (((*resource.value())).metadata.width >
                static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
            ((*resource.value())).metadata.height >
                static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
            ((*resource.value())).metadata.decoded_byte_count >
                std::numeric_limits<std::size_t>::max()) {
            (*impl_).images.erase(id.value);
            synchronized = false;
            continue;
        }

        const SkImageInfo output_info = SkImageInfo::Make(
            static_cast<std::int32_t>(((*resource.value())).metadata.width),
            static_cast<std::int32_t>(((*resource.value())).metadata.height),
            kBGRA_8888_SkColorType,
            kPremul_SkAlphaType,
            SkColorSpace::MakeSRGB());
        const std::size_t row_bytes = output_info.minRowBytes();
        const std::optional<std::size_t> output_bytes = output_info.checkedByteSize(row_bytes);
        if (row_bytes != static_cast<std::size_t>(((*resource.value())).metadata.width) * 4U ||
            !output_bytes || *output_bytes != ((*resource.value())).metadata.decoded_byte_count) {
            (*impl_).images.erase(id.value);
            synchronized = false;
            continue;
        }
        // D3: a decoded image goes straight into the storage its SkImage
        // keeps, with no intermediate vector and second copy.
        sk_sp<SkData> pixel_data;
        bool pixels_opaque = false;
        const bool patchable =
            ((*resource.value())).encoding == ImageResourceEncoding::bgra32_premultiplied;
        if (patchable) {
            if (((*resource.value())).row_bytes != row_bytes ||
                ((*resource.value())).encoded.size() != ((*resource.value())).metadata.decoded_byte_count) {
                (*impl_).images.erase(id.value);
                synchronized = false;
                continue;
            }
            pixel_data = SkData::MakeWithCopy(
                ((*resource.value())).encoded.data(), ((*resource.value())).encoded.size());
        } else {
            // Decoded ahead on the workers (decode_ahead), or here.
            gui_forms::image::ResourcePixelResult decoded{};
            DecodeAhead* ahead = nullptr;
            for (DecodeAhead& job : (*impl_).decoded_ahead) {
                if (job.done && job.resource.image == id && job.bytes == *output_bytes) {
                    ahead = &job;
                }
            }
            if (ahead != nullptr) {
                pixel_data = std::move((*ahead).pixels);
                decoded = (*ahead).result;
                (*ahead).done = false;
            } else {
                const gui_forms::image::PixelTarget target{gui_forms::image::PixelOrder::bgra,
                                                           gui_forms::image::PixelAlpha::premultiplied};
                pixel_data = SkData::MakeUninitialized(*output_bytes);
                const std::span<std::byte> pixels(
                    static_cast<std::byte*>((*pixel_data).writable_data()), *output_bytes);
                decoded = decoder.decode((*resource.value()), target, pixels, row_bytes);
            }
            if (decoded.error != gui_forms::image::ResourcePixelError::none ||
                decoded.width != ((*resource.value())).metadata.width ||
                decoded.height != ((*resource.value())).metadata.height) {
                (*impl_).images.erase(id.value);
                synchronized = false;
                continue;
            }
            pixels_opaque = decoded.every_pixel_opaque;
        }
        // Every image stays premultiplied, an all-opaque one too. Made a
        // kOpaque image, Skia drew its antialiased edges at fractional
        // device positions through another stage, and its bytes parted from
        // the same pixels drawn premultiplied
        // (gui_forms_skia_image_downscale_tests). The scan is kept: the
        // blend study counts such an image as opaque_images_blended.
        sk_sp<SkImage> image = SkImages::RasterFromData(output_info, pixel_data, row_bytes);
        if (!image) {
            (*impl_).images.erase(id.value);
            synchronized = false;
            continue;
        }
        Impl::DecodedImage record{};
        record.content_hash = ((*resource.value())).content_hash;
        record.image = std::move(image);
        record.pixels_opaque = pixels_opaque;
        record.drawn_as_copy = false;
        if (patchable) {
            record.pixels = std::move(pixel_data);
            record.row_bytes = row_bytes;
        }
        (*impl_).images[id.value] = std::move(record);
    }
    for (Impl::ImageMap::iterator iterator = (*impl_).images.begin();
         iterator != (*impl_).images.end();) {
        if (!active.contains((*iterator).first)) {
            iterator = (*impl_).images.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (std::unordered_map<std::uint64_t, std::uint64_t>::iterator run = (*impl_).patch_runs.begin();
         run != (*impl_).patch_runs.end();) {
        if (!active.contains((*run).second)) {
            run = (*impl_).patch_runs.erase(run);
        } else {
            ++run;
        }
    }
    (*impl_).decoded_ahead.clear();
    (*impl_).image_registry_revision = snapshot.revision;
    (*impl_).bundled_images_named = bundled_named;
    (*impl_).image_registry = &registry;
    (*impl_).image_registry_synchronized = synchronized;
    return synchronized;
}

const void* SkiaRaster::pixels() const noexcept {
    SkSurface* const surface = (*impl_).front_surface();
    if (surface == nullptr) {
        return nullptr;
    }
    const std::optional<SkPixmap> pixmap = (*surface).peekPixels();
    const void* result = pixmap ? (*pixmap).addr() : nullptr;
    return result;
}

std::size_t SkiaRaster::row_bytes() const noexcept {
    SkSurface* const surface = (*impl_).front_surface();
    if (surface == nullptr) {
        return 0;
    }
    const std::optional<SkPixmap> pixmap = (*surface).peekPixels();
    const std::size_t result = pixmap ? (*pixmap).rowBytes() : 0;
    return result;
}

std::uint32_t SkiaRaster::pixel_width() const noexcept {
    SkSurface* const surface = (*impl_).front_surface();
    std::uint32_t result = 0;
    if (surface != nullptr) {
        result = static_cast<std::uint32_t>((*surface).width());
    }
    return result;
}

std::uint32_t SkiaRaster::pixel_height() const noexcept {
    SkSurface* const surface = (*impl_).front_surface();
    std::uint32_t result = 0;
    if (surface != nullptr) {
        result = static_cast<std::uint32_t>((*surface).height());
    }
    return result;
}

std::size_t SkiaRaster::byte_size() const noexcept {
    return row_bytes() * pixel_height();
}

std::vector<std::byte> SkiaRaster::encode_png() const {
    std::vector<std::byte> result;
    SkSurface* const surface = (*impl_).front_surface();
    if (surface == nullptr) {
        return result;
    }
    const std::optional<SkPixmap> peeked = (*surface).peekPixels();
    if (!peeked || (*peeked).width() <= 0 || (*peeked).height() <= 0) {
        return result;
    }
    const SkPixmap& pixmap = *peeked;
    // The front surface is premultiplied BGRA8; the shared owned encoder
    // unpremultiplies so the file carries straight alpha, as on every host.
    if (pixmap.colorType() != kBGRA_8888_SkColorType || pixmap.alphaType() != kPremul_SkAlphaType) {
        return result;
    }
    const std::optional<std::size_t> pixel_bytes = pixmap.checkedByteSize();
    if (!pixel_bytes) {
        return result;
    }
    gui_forms::image::PngEncodeInput input{};
    input.width = static_cast<std::uint32_t>(pixmap.width());
    input.height = static_cast<std::uint32_t>(pixmap.height());
    input.row_bytes = pixmap.rowBytes();
    input.pixels = std::span<const std::byte>(static_cast<const std::byte*>(pixmap.addr()),
                                              *pixel_bytes);
    input.order = gui_forms::image::PngChannelOrder::bgra;
    input.alpha = gui_forms::image::PngSourceAlpha::premultiplied;
    if (!gui_forms::image::encode_png(input, result)) {
        result.clear();
    }
    return result;
}

void SkiaRaster::save() {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        if (Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas)) {
            const Impl::TextClipState copy = *state;
            (*impl_).text_clips.push_back(copy);
        }
        (*impl_).saved_offsets.push_back((*impl_).offset);
        (*canvas).save();
    }
}

void SkiaRaster::restore() {
    if (SkCanvas* canvas = (*impl_).canvas();
        (canvas != nullptr) && (*canvas).getSaveCount() > (*impl_).save_floor) {
        if ((*impl_).current_text_clip(*canvas) != nullptr && (*impl_).text_clips.size() > 1U) {
            (*impl_).text_clips.pop_back();
        }
        if (!(*impl_).saved_offsets.empty()) {
            (*impl_).offset = (*impl_).saved_offsets.back();
            (*impl_).saved_offsets.pop_back();
        }
        (*canvas).restore();
    }
}

void SkiaRaster::translate(Point offset) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        (*canvas).translate(static_cast<SkScalar>(offset.x), static_cast<SkScalar>(offset.y));
        (*impl_).offset.x += offset.x;
        (*impl_).offset.y += offset.y;
    }
}

void SkiaRaster::clip_rect(Rect rect) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        (*canvas).clipRect(to_sk_rect(rect), SkClipOp::kIntersect, false);
        if (Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas)) {
            const SkRect device = (*canvas).getTotalMatrix().mapRect(to_sk_rect(rect));
            if (!(*state).rect.intersect(device)) {
                (*state).rect.setEmpty();
            }
            if (!(*state).rect_clips.intersect(device)) {
                (*state).rect_clips.setEmpty();
            }
        }
    }
}

void SkiaRaster::clip_rounded_rect(Rect rect, double radius) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        (*canvas).clipRRect(to_sk_rrect(rect, radius), SkClipOp::kIntersect, true);
        if (Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas)) {
            const SkMatrix matrix = (*canvas).getTotalMatrix();
            const SkRect device = matrix.mapRect(to_sk_rect(rect));
            // The innermost rounded clip and the one enclosing it are exact
            // (D6); one further out is kept as its bounds.
            (*state).push_rounded_clip();
            (*state).rounded = true;
            (*state).rounded_rect = device;
            (*state).radius = std::max(0.0, radius) * static_cast<double>(matrix.getScaleX());
            if (!(*state).rect.intersect(device)) {
                (*state).rect.setEmpty();
            }
        }
        Impl::ShapedClipOutline outline{};
        outline.outline = detail::PaintOutline::rounded_rect;
        outline.rect = rect;
        outline.radii = PaintCornerRadii{radius, radius, radius, radius};
        (*impl_).note_shaped_clip(*canvas, std::move(outline));
    }
}

void SkiaRaster::clip_rounded_rect_corners(Rect rect, PaintCornerRadii radii) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        (*canvas).clipRRect(to_sk_rrect_corners(rect, radii), SkClipOp::kIntersect, true);
        if (Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas)) {
            // The text clip keeps one radius: the per-corner clip is kept as
            // its bounds rounded by the largest radius, so glyphs never pass
            // outside the exact clip (they may lose pixels at a corner whose
            // radius is smaller).
            const SkMatrix matrix = (*canvas).getTotalMatrix();
            const SkRect device = matrix.mapRect(to_sk_rect(rect));
            const double largest = std::max(std::max(radii.top_left, radii.top_right),
                                            std::max(radii.bottom_right, radii.bottom_left));
            (*state).push_rounded_clip();
            (*state).rounded = true;
            (*state).rounded_rect = device;
            (*state).radius = std::max(0.0, largest) * static_cast<double>(matrix.getScaleX());
            if (!(*state).rect.intersect(device)) {
                (*state).rect.setEmpty();
            }
        }
        Impl::ShapedClipOutline outline{};
        outline.outline = detail::PaintOutline::rounded_rect;
        outline.rect = rect;
        outline.radii = radii;
        (*impl_).note_shaped_clip(*canvas, std::move(outline));
    }
}

void SkiaRaster::fill_rect(Rect rect, Color color) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        // The frame kernels' fill: the snapped edges, without antialiasing.
        if (rect.finite()) {
            frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::rect_fill, color);
            input.rect = rect;
            if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, 1.0))) {
                return;
            }
        }
        SkPaint paint = make_paint(color);
        const SkRect box = snapped_box((*impl_).snap_transform_of(*canvas), rect, paint);
        (*canvas).drawRect(box, paint);
    }
}

void SkiaRaster::fill_rounded_rect(Rect rect, double radius, Color color) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        if (rect.finite() && std::isfinite(radius)) {
            frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::rounded_rect_fill, color);
            input.rect = rect;
            input.radii = uniform_corners(radius);
            if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, 1.0))) {
                return;
            }
        }
        // The bounds snap, in device space; the corners keep their
        // antialiasing.
        const SnapTransform transform = (*impl_).snap_transform_of(*canvas);
        SkRect device{};
        if (snapped_device_rect(transform, rect, device)) {
            const double bounded = std::clamp(radius, 0.0, std::max(0.0, std::min(rect.width, rect.height) * 0.5));
            const SkVector radii = device_radii(transform, bounded, device);
            (*canvas).save();
            (*canvas).resetMatrix();
            (*canvas).drawRRect(SkRRect::MakeRectXY(device, radii.x(), radii.y()), make_paint(color));
            (*canvas).restore();
            return;
        }
        const SkRect bounds = to_sk_rect(rect);
        const SkScalar bounded = static_cast<SkScalar>(std::clamp(
            radius, 0.0, std::max(0.0, static_cast<double>(std::min(bounds.width(), bounds.height())) * 0.5)));
        (*canvas).drawRRect(SkRRect::MakeRectXY(bounds, bounded, bounded), make_paint(color));
    }
}

void SkiaRaster::stroke_rect(Rect rect, Color color, double width) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        if (rect.finite() && std::isfinite(width)) {
            StrokeStyle style{};
            style.color = color;
            style.width = width;
            frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::rect_stroke, style);
            input.rect = rect;
            if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, std::fabs(width) * 0.5 + 1.0))) {
                return;
            }
        }
        SkPaint paint = make_paint(color);
        // The stroke is centred on the edges. Snapped, it is the ring between
        // its snapped outer and inner edges, filled without antialiasing.
        const double half = width * 0.5;
        const SnapTransform transform = (*impl_).snap_transform_of(*canvas);
        SkRect outer{};
        SkRect inner{};
        const bool snapped = std::isfinite(half) && half > 0.0 &&
            snapped_local_rect(transform, outset_rect(rect, half), outer) &&
            snapped_local_rect(transform, outset_rect(rect, -half), inner);
        if (snapped) {
            SkPathBuilder ring(SkPathFillType::kEvenOdd);
            ring.addRect(outer);
            if (!inner.isEmpty()) {
                ring.addRect(inner);
            }
            const SkPath path = ring.detach();
            paint.setAntiAlias(false);
            (*canvas).drawPath(path, paint);
            return;
        }
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<SkScalar>(width));
        (*canvas).drawRect(to_sk_rect(rect), paint);
    }
}

void SkiaRaster::stroke_rounded_rect(Rect rect, double radius, Color color,
                                    double width) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        // A stroke of no width is Skia's hairline, which no kernel draws.
        if (rect.finite() && std::isfinite(radius) && std::isfinite(width) && width > 0.0) {
            StrokeStyle style{};
            style.color = color;
            style.width = width;
            frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::rounded_rect_stroke, style);
            input.rect = rect;
            input.radii = uniform_corners(radius);
            if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, std::fabs(width) * 0.5 + 1.0))) {
                return;
            }
        }
        SkPaint paint = make_paint(color);
        // The stroke is centred on the edges. Snapped, it is the ring between
        // its snapped outer and inner bounds, in device space as a rounded
        // fill snaps its bounds; the corners keep their antialiasing. A
        // square corner stays square outside too, as
        // stroke_rounded_rect_corners draws it: a paint list draws this call
        // through that one, so both give the same pixels.
        const double half = width * 0.5;
        const SnapTransform transform = (*impl_).snap_transform_of(*canvas);
        SkRect outer{};
        SkRect inner{};
        const bool snapped = std::isfinite(half) && half > 0.0 &&
            snapped_device_rect(transform, outset_rect(rect, half), outer) &&
            snapped_device_rect(transform, outset_rect(rect, -half), inner);
        if (snapped) {
            const double bounded = std::clamp(radius, 0.0, std::max(0.0, std::min(rect.width, rect.height) * 0.5));
            const SkVector outer_radii = device_radii(transform, bounded > 0.0 ? bounded + half : 0.0, outer);
            const SkRRect outer_shape = SkRRect::MakeRectXY(outer, outer_radii.x(), outer_radii.y());
            (*canvas).save();
            (*canvas).resetMatrix();
            if (inner.isEmpty()) {
                (*canvas).drawRRect(outer_shape, paint);
            } else {
                const SkVector inner_radii = device_radii(transform, std::max(0.0, bounded - half), inner);
                const SkRRect inner_shape = SkRRect::MakeRectXY(inner, inner_radii.x(), inner_radii.y());
                (*canvas).drawDRRect(outer_shape, inner_shape, paint);
            }
            (*canvas).restore();
            return;
        }
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<SkScalar>(width));
        (*canvas).drawRRect(to_sk_rrect(rect, radius), paint);
    }
}

void SkiaRaster::fill_linear_gradient(
    Rect rect, Point start, Point end,
    std::span<const GradientStop> stops) {
    fill_linear_gradient_spread(rect, start, end, stops,
                                GradientSpreadMode::pad);
}

void SkiaRaster::fill_linear_gradient_spread(
    Rect rect, Point start, Point end,
    std::span<const GradientStop> stops, GradientSpreadMode spread) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || !valid_gradient_stops(stops) ||
        (spread != GradientSpreadMode::pad &&
         spread != GradientSpreadMode::repeat &&
         spread != GradientSpreadMode::reflect)) {
        return;
    }
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::linear;
        input.gradient_start = start;
        input.gradient_end = end;
        input.spread = spread;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    // The painter contract draws nothing for geometry stx_skia refuses (points
    // that overflow float, for example), as for the invalid input checked above.
    stx_skia::kernels::PreparedShader shader{};
    shader.prepare(linear_gradient_shader(start, end, stops, spread));
    if (!shader.prepared()) {
        return;
    }
    (*impl_).fill_linear_shader(*canvas, rect, shader);
}

// The prepared shader's paint is SkPaint() with the shader and the edge kind
// (antialiased, or hard where the box snaps), as snapped_box sets it.
void SkiaRaster::Impl::fill_linear_shader(SkCanvas& target, const Rect rect,
                                          const stx_skia::kernels::PreparedShader& shader) {
    SkRect box = to_sk_rect(rect);
    const bool snapped = snapped_local_rect(snap_transform_of(target), rect, box);
    const stx_skia::kernels::Edges edges = snapped ? stx_skia::kernels::Edges::hard
                                                   : stx_skia::kernels::Edges::antialiased;
    target.drawRect(box, shader.paint(edges));
}

void SkiaRaster::fill_retained_linear_gradient(const Rect rect, const Point start, const Point end,
                                               const std::span<const GradientStop> stops,
                                               const GradientSpreadMode spread,
                                               const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    const bool known_spread = spread == GradientSpreadMode::pad || spread == GradientSpreadMode::repeat ||
                              spread == GradientSpreadMode::reflect;
    if (canvas == nullptr || rect.empty() || !valid_gradient_stops(stops) || !known_spread) {
        return;
    }
    // The memo is read, never written, here: one absent or made for other
    // stops, points or spread draws as fill_linear_gradient_spread (stops
    // expanded and a shader made for this draw) and keeps nothing;
    // prepare_commands makes it.
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::linear;
        input.gradient_start = start;
        input.gradient_end = end;
        input.spread = spread;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    const GradientShaderMemo* const memo =
        cache ? gradient_shader_memo(*cache) : nullptr;
    if (memo == nullptr || !gradient_memo_matches(*memo, false, start, end, stops, spread)) {
        if (cache) {
            (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        }
        fill_linear_gradient_spread(rect, start, end, stops, spread);
        return;
    }
    (*impl_).fill_linear_shader(*canvas, rect, (*memo).shader);
}

void SkiaRaster::fill_radial_gradient(
    Rect rect, Point center, Size radii,
    std::span<const GradientStop> stops) {
    fill_radial_gradient_spread(rect, center, radii, stops, GradientSpreadMode::pad);
}

void SkiaRaster::fill_radial_gradient_spread(
    Rect rect, Point center, Size radii,
    std::span<const GradientStop> stops, GradientSpreadMode spread) {
    SkCanvas* canvas = (*impl_).canvas();
    const bool known_spread = spread == GradientSpreadMode::pad || spread == GradientSpreadMode::repeat ||
                              spread == GradientSpreadMode::reflect;
    if (canvas == nullptr || rect.empty() || radii.width <= 0.0 ||
        radii.height <= 0.0 || !valid_gradient_stops(stops) || !known_spread) {
        return;
    }
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::radial;
        input.gradient_start = center;
        input.gradient_radius = radii.width;
        input.gradient_radii = radii;
        input.spread = spread;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    stx_skia::kernels::PreparedShader shader{};
    shader.prepare(radial_gradient_shader(stops, spread));
    if (!shader.prepared()) {
        return;
    }
    (*impl_).fill_radial_shader(*canvas, rect, center, radii, shader);
}

void SkiaRaster::Impl::fill_radial_shader(SkCanvas& target, const Rect rect, const Point center, const Size radii,
                                          const stx_skia::kernels::PreparedShader& shader) {
    const SkPaint& paint = shader.paint(stx_skia::kernels::Edges::antialiased);
    target.save();
    SkRect box = to_sk_rect(rect);
    const bool snapped = snapped_local_rect(snap_transform_of(target), rect, box);
    target.clipRect(box, SkClipOp::kIntersect, !snapped);
    target.translate(static_cast<SkScalar>(center.x),
                     static_cast<SkScalar>(center.y));
    target.scale(static_cast<SkScalar>(radii.width),
                 static_cast<SkScalar>(radii.height));
    target.drawRect(SkRect::MakeLTRB(
        static_cast<SkScalar>((rect.x - center.x) / radii.width),
        static_cast<SkScalar>((rect.y - center.y) / radii.height),
        static_cast<SkScalar>((rect.x + rect.width - center.x) / radii.width),
        static_cast<SkScalar>((rect.y + rect.height - center.y) / radii.height)),
        paint);
    target.restore();
}

void SkiaRaster::fill_retained_radial_gradient(const Rect rect, const Point center, const Size radii,
                                               const std::span<const GradientStop> stops,
                                               const GradientSpreadMode spread,
                                               const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    const bool known_spread = spread == GradientSpreadMode::pad || spread == GradientSpreadMode::repeat ||
                              spread == GradientSpreadMode::reflect;
    if (canvas == nullptr || rect.empty() || radii.width <= 0.0 || radii.height <= 0.0 ||
        !valid_gradient_stops(stops) || !known_spread) {
        return;
    }
    // The memo is read, never written, here: one absent or made for other
    // stops or spread draws as fill_radial_gradient_spread and keeps
    // nothing; prepare_commands makes it.
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::radial;
        input.gradient_start = center;
        input.gradient_radius = radii.width;
        input.gradient_radii = radii;
        input.spread = spread;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    const GradientShaderMemo* const memo =
        cache ? gradient_shader_memo(*cache) : nullptr;
    if (memo == nullptr || !gradient_memo_matches(*memo, true, Point{}, Point{}, stops, spread)) {
        if (cache) {
            (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        }
        fill_radial_gradient_spread(rect, center, radii, stops, spread);
        return;
    }
    (*impl_).fill_radial_shader(*canvas, rect, center, radii, (*memo).shader);
}

void SkiaRaster::Impl::prepare_gradient(const bool radial, const Rect rect, const Point start, const Point end,
                                        const std::span<const GradientStop> stops, const GradientSpreadMode spread,
                                        RetainedDrawCache& cache) {
    const bool known_spread = spread == GradientSpreadMode::pad || spread == GradientSpreadMode::repeat ||
                              spread == GradientSpreadMode::reflect;
    if (rect.empty() || !valid_gradient_stops(stops) || !known_spread) {
        return;
    }
    const Point first = radial ? Point{} : start;
    const Point second = radial ? Point{} : end;
    const GradientShaderMemo* const kept = gradient_shader_memo(cache);
    if (kept != nullptr && gradient_memo_matches(*kept, radial, first, second, stops, spread)) {
        return;
    }
    sk_sp<SkShader> shader = radial ? radial_gradient_shader(stops, spread)
                                    : linear_gradient_shader(start, end, stops, spread);
    if (!shader) {
        return;
    }
    std::unique_ptr<GradientShaderMemo> made = std::make_unique<GradientShaderMemo>();
    (*made).shader.prepare(std::move(shader));
    (*made).radial = radial;
    std::copy(stops.begin(), stops.end(), (*made).stops.begin());
    (*made).stop_count = stops.size();
    (*made).start = first;
    (*made).end = second;
    (*made).spread = spread;
    cache.memo = std::move(made);
}

void SkiaRaster::draw_box_shadow(Rect rect, double corner_radius, Point offset,
                                 double blur_radius, double spread,
                                 Color color) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || color.alpha == 0U ||
        std::isnan(blur_radius) || blur_radius < 0.0) {
        return;
    }
    Rect shadow{rect.x + offset.x - spread, rect.y + offset.y - spread,
                rect.width + spread * 2.0, rect.height + spread * 2.0};
    if (shadow.empty()) {
        return;
    }
    if ((*impl_).kernel_shadow(*canvas, rect, corner_radius, offset, blur_radius, spread, color, false)) {
        return;
    }
    SkPaint paint = make_paint(color);
    if (blur_radius > 0.0) {
        // A blur the filter refuses (a radius past float range, infinite)
        // draws no shadow, never a sharp one.
        const stxlib::Optional<SkScalar> sigma = blur_sigma(blur_radius);
        if (sigma.absent()) {
            return;
        }
        SkBlurMaskFilterResult blur = SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, *sigma.value(), false);
        if (!blur.filter) {
            return;
        }
        paint.setMaskFilter(std::move(blur.filter));
    }
    (*canvas).drawRRect(to_sk_rrect(
        shadow, std::max(0.0, corner_radius + spread)), paint);
}


void SkiaRaster::draw_retained_box_shadow(const Rect rect, const double corner_radius,
                                          const Point offset, const double blur_radius,
                                          const double spread, const Color color,
                                          const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || color.alpha == 0U ||
        std::isnan(blur_radius) || blur_radius < 0.0) {
        return;
    }
    // The frame kernels' shadow wherever they take it, as a batch's shadow
    // item is drawn; the memo serves Skia's draw.
    if ((*impl_).kernel_shadow(*canvas, rect, corner_radius, offset, blur_radius, spread, color, false)) {
        return;
    }
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    // Unblurred shadows, rotations and reflections draw directly. So do
    // square-cornered ones: Skia blurs a rectangle as nine patches it keeps
    // itself, whatever the rectangle's size, while a kept coverage mask is
    // as large as the shadow and is applied through a shader at every
    // pixel (a panned canvas's sheet shadow, gui_forms_tests
    // benchmarks/canvas_pan_benchmark.cpp).
    const bool square = !(corner_radius + spread > 0.0);
    if (!cache || blur_radius == 0.0 || square || !matrix.isScaleTranslate() ||
        matrix.getScaleX() <= 0.0F || matrix.getScaleY() <= 0.0F) {
        draw_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
        return;
    }
    const Rect shadow{rect.x + offset.x - spread, rect.y + offset.y - spread,
                      rect.width + spread * 2.0, rect.height + spread * 2.0};
    if (shadow.empty()) {
        return;
    }
    const SkRRect local = to_sk_rrect(shadow, std::max(0.0, corner_radius + spread));
    const SkRect device = matrix.mapRect(local.rect());
    const SkScalar origin_x = std::floor(device.left());
    const SkScalar origin_y = std::floor(device.top());
    const SkScalar phase_x = device.left() - origin_x;
    const SkScalar phase_y = device.top() - origin_y;
    // The memo is read, never written, here: one absent or made for another
    // scale or phase draws as it would without one (the mask made for this
    // draw and dropped) and keeps nothing; prepare_commands makes it.
    const ShadowMaskMemo* memo = shadow_mask_memo(*cache);
    std::unique_ptr<ShadowMaskMemo> unkept{};
    if (memo == nullptr || !shadow_memo_matches(*memo, matrix, phase_x, phase_y)) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        unkept = make_shadow_memo(matrix, local, blur_radius);
        if (!unkept) {
            draw_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
            return;
        }
        memo = unkept.get();
    }
    // Skia's own nine patch gives the kept mask's bytes here (item 3 of
    // K2_NOTES.md): the direct draw, which blits the cached nine patch.
    if ((*memo).nine_patch) {
        draw_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
        return;
    }
    // Apply the kept coverage through a mask filter so the color is blended
    // by the same mask blitter as draw_box_shadow; an alpha-image draw rounds
    // differently by one or two levels.
    const SkScalar left = origin_x - static_cast<SkScalar>((*memo).margin);
    const SkScalar top = origin_y - static_cast<SkScalar>((*memo).margin);
    const SkMatrix placement = SkMatrix::Translate(left, top);
    SkPaint paint = make_paint(color);
    paint.setMaskFilter(SkShaderMaskFilter::Make(
        (*(*memo).mask).makeShader(SkSamplingOptions(), &placement)));
    (*canvas).save();
    (*canvas).resetMatrix();
    (*canvas).drawRect(SkRect::MakeXYWH(left, top, static_cast<SkScalar>((*(*memo).mask).width()),
                                        static_cast<SkScalar>((*(*memo).mask).height())), paint);
    (*canvas).restore();
}

void SkiaRaster::Impl::prepare_box_shadow(const SkMatrix& matrix, const Rect rect, const double corner_radius,
                                          const Point shadow_offset, const double blur_radius, const double spread,
                                          const Color color, RetainedDrawCache& cache) {
    // The draw's own tests (draw_retained_box_shadow): only a blurred,
    // rounded shadow under a positive scale and translation keeps a mask.
    const bool square = !(corner_radius + spread > 0.0);
    // A blur the filter refuses keeps nothing (draw_retained_box_shadow
    // then draws no shadow, as draw_box_shadow).
    const stxlib::Optional<SkScalar> filter_sigma = blur_sigma(blur_radius);
    if (rect.empty() || color.alpha == 0U || filter_sigma.absent() || square || !matrix.isScaleTranslate() ||
        matrix.getScaleX() <= 0.0F || matrix.getScaleY() <= 0.0F) {
        return;
    }
    const Rect shadow{rect.x + shadow_offset.x - spread, rect.y + shadow_offset.y - spread, rect.width + spread * 2.0,
                      rect.height + spread * 2.0};
    if (shadow.empty()) {
        return;
    }
    const SkRRect local = to_sk_rrect(shadow, std::max(0.0, corner_radius + spread));
    const SkRect device = matrix.mapRect(local.rect());
    const SkScalar phase_x = device.left() - std::floor(device.left());
    const SkScalar phase_y = device.top() - std::floor(device.top());
    const ShadowMaskMemo* const kept = shadow_mask_memo(cache);
    if (kept != nullptr && shadow_memo_matches(*kept, matrix, phase_x, phase_y)) {
        return;
    }
    // Where Skia blurs this shadow from its nine patch at the draw's map,
    // and the kept mask would hold the same nine patch, the nine patch is
    // kept (fetched now, for the executor's kernel) and no mask is made.
    const double sigma = blur_radius * 0.5;
    const stx_skia::kernels::DeviceMap map{matrix.getScaleX(), matrix.getScaleY(), matrix.getTranslateX(),
                                           matrix.getTranslateY()};
    std::unique_ptr<ShadowMaskMemo> made = std::make_unique<ShadowMaskMemo>();
    const bool blurred = (*made).blur.prepare_rrect(map, local, to_sk_color(color), *filter_sigma.value());
    if (blurred && (*made).blur.route() == stx_skia::kernels::BlurRoute::nine_patch &&
        shadow_nine_patch_congruent(matrix, local, sigma)) {
        (*made).scale_x = matrix.getScaleX();
        (*made).scale_y = matrix.getScaleY();
        (*made).phase_x = phase_x;
        (*made).phase_y = phase_y;
        (*made).nine_patch = true;
        cache.memo = std::move(made);
        return;
    }
    made = make_shadow_memo(matrix, local, blur_radius);
    if (!made) {
        return;
    }
    cache.memo = std::move(made);
}

namespace {

// The source of an inset shadow: the even-odd complement of `rect`'s
// translated, spread-adjusted hole within an outer rectangle wide enough
// that its edge never shows, in the caller's coordinates.
SkPath inset_complement(const Rect rect, const double corner_radius, const Point offset, const double blur_radius,
                        const double spread) {
    const Rect hole{rect.x + offset.x + spread,
                    rect.y + offset.y + spread,
                    rect.width - spread * 2.0,
                    rect.height - spread * 2.0};
    const double reach = std::max(rect.width, rect.height) +
                         std::abs(offset.x) + std::abs(offset.y) +
                         std::abs(spread) + blur_radius * 3.0 + 1.0;
    const Rect outside{rect.x - reach, rect.y - reach,
                       rect.width + reach * 2.0,
                       rect.height + reach * 2.0};
    // The fill type goes to the constructor, as in the executor's builders.
    // Set afterwards with setFillType, it did not reach the built path in
    // the sanitized build, whose toolkit is instrumented while libskia is
    // not: the even-odd hole was filled (#167).
    SkPathBuilder complement_builder(SkPathFillType::kEvenOdd);
    complement_builder.addRect(to_sk_rect(outside));
    if (!hole.empty()) {
        complement_builder.addRRect(to_sk_rrect(
            hole, std::max(0.0, corner_radius - spread)));
    }
    const SkPath complement = complement_builder.detach();
    return complement;
}

// The largest blur margin Skia draws an inset shadow's source with in full:
// past it (SkDraw.cpp compute_mask_bounds, kMaxMargin) the source is cut
// 128 pixels past the clip, so the values depend on the clip.
constexpr double largest_uncut_blur_margin = 128.0;

// Whether an inset shadow keeps its blurred coverage (InsetShadowMemo): it
// is blurred, its hole is not empty and is rounded (a square or empty hole
// is Skia's own kept nine patch), and its blur's margin, never above
// ceil(3 sigma) + 1 for Skia's box blurs, stays within
// largest_uncut_blur_margin. sigma is blur / 2 device pixels whatever the
// scale (the filter ignores the matrix).
[[nodiscard]] bool inset_shadow_keeps_mask(const Rect rect, const double corner_radius, const double blur_radius,
                                           const double spread) noexcept {
    const Rect hole{0.0, 0.0, rect.width - spread * 2.0, rect.height - spread * 2.0};
    const double hole_radius = std::clamp(corner_radius - spread, 0.0,
                                          std::max(0.0, std::min(hole.width, hole.height) * 0.5));
    const double margin_bound = std::ceil(blur_radius * 0.5 * 3.0) + 1.0;
    const bool keeps = blur_radius > 0.0 && !hole.empty() && hole_radius > 0.0 &&
                       margin_bound <= largest_uncut_blur_margin;
    return keeps;
}

// The InsetShadowMemo for these arguments under `matrix` (a scale and
// translation with positive scales), or null when none can be made: a mask
// past 16384 pixels, a blur the filter refuses, a surface not allocated.
std::unique_ptr<InsetShadowMemo> make_inset_memo(const SkMatrix& matrix, const Rect rect, const double corner_radius,
                                                 const Point offset, const double blur_radius, const double spread) {
    const SkRect device = matrix.mapRect(to_sk_rect(rect));
    const SkScalar origin_x = std::floor(device.left());
    const SkScalar origin_y = std::floor(device.top());
    const double width_extent =
        std::ceil(static_cast<double>(device.right()) - static_cast<double>(origin_x)) + 1.0;
    const double height_extent =
        std::ceil(static_cast<double>(device.bottom()) - static_cast<double>(origin_y)) + 1.0;
    constexpr double largest_kept_extent = 16384.0;
    if (!(width_extent >= 1.0) || !(height_extent >= 1.0) || !(width_extent <= largest_kept_extent) ||
        !(height_extent <= largest_kept_extent)) {
        return nullptr;
    }
    const stxlib::Optional<SkScalar> sigma = blur_sigma(blur_radius);
    if (sigma.absent()) {
        return nullptr;
    }
    SkBlurMaskFilterResult blur = SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, *sigma.value(), false);
    if (!blur.filter) {
        return nullptr;
    }
    sk_sp<SkSurface> coverage = SkSurfaces::Raster(
        SkImageInfo::MakeA8(static_cast<std::int32_t>(width_extent), static_cast<std::int32_t>(height_extent)));
    if (!coverage) {
        return nullptr;
    }
    SkCanvas& target = *(*coverage).getCanvas();
    target.clear(SK_ColorTRANSPARENT);
    SkMatrix placement = matrix;
    placement.postTranslate(-origin_x, -origin_y);
    target.setMatrix(placement);
    SkPaint opaque{};
    opaque.setAntiAlias(true);
    opaque.setColor(SK_ColorWHITE);
    opaque.setMaskFilter(std::move(blur.filter));
    target.drawPath(inset_complement(rect, corner_radius, offset, blur_radius, spread), opaque);
    std::unique_ptr<InsetShadowMemo> made = std::make_unique<InsetShadowMemo>();
    (*made).size = Size{rect.width, rect.height};
    (*made).corner_radius = corner_radius;
    (*made).offset = offset;
    (*made).blur_radius = blur_radius;
    (*made).spread = spread;
    (*made).scale_x = matrix.getScaleX();
    (*made).scale_y = matrix.getScaleY();
    (*made).phase_x = device.left() - origin_x;
    (*made).phase_y = device.top() - origin_y;
    (*made).mask = (*coverage).makeImageSnapshot();
    return made;
}

} // namespace

void SkiaRaster::draw_inset_box_shadow(
    Rect rect, double corner_radius, Point offset, double blur_radius,
    double spread, Color color) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || color.alpha == 0U ||
        std::isnan(blur_radius) || blur_radius < 0.0) {
        return;
    }
    if ((*impl_).kernel_shadow(*canvas, rect, corner_radius, offset, blur_radius, spread, color, true)) {
        return;
    }
    const SkPath complement = inset_complement(rect, corner_radius, offset, blur_radius, spread);
    SkPaint paint = make_paint(color);
    if (blur_radius > 0.0) {
        // As for draw_box_shadow: a refused blur draws no shadow, never a sharp one.
        const stxlib::Optional<SkScalar> sigma = blur_sigma(blur_radius);
        if (sigma.absent()) {
            return;
        }
        SkBlurMaskFilterResult blur = SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, *sigma.value(), false);
        if (!blur.filter) {
            return;
        }
        paint.setMaskFilter(std::move(blur.filter));
    }
    (*canvas).save();
    (*canvas).clipRRect(to_sk_rrect(rect, corner_radius),
                       SkClipOp::kIntersect, true);
    (*canvas).drawPath(complement, paint);
    (*canvas).restore();
}

void SkiaRaster::draw_retained_inset_box_shadow(const Rect rect, const double corner_radius, const Point offset,
                                                const double blur_radius, const double spread, const Color color,
                                                const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || color.alpha == 0U || std::isnan(blur_radius) || blur_radius < 0.0) {
        return;
    }
    if ((*impl_).kernel_shadow(*canvas, rect, corner_radius, offset, blur_radius, spread, color, true)) {
        return;
    }
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    if (!cache || !inset_shadow_keeps_mask(rect, corner_radius, blur_radius, spread) || !matrix.isScaleTranslate() ||
        matrix.getScaleX() <= 0.0F || matrix.getScaleY() <= 0.0F) {
        draw_inset_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
        return;
    }
    const SkRect device = matrix.mapRect(to_sk_rect(rect));
    const SkScalar origin_x = std::floor(device.left());
    const SkScalar origin_y = std::floor(device.top());
    // The memo is read, never written, here: one absent or made for another
    // geometry, scale or phase draws as draw_inset_box_shadow (the
    // complement blurred for this draw) and keeps nothing;
    // prepare_commands makes it.
    const InsetShadowMemo* const memo = inset_shadow_memo(*cache);
    if (memo == nullptr || !inset_memo_matches(*memo, rect, corner_radius, offset, blur_radius, spread, matrix,
                                               device.left() - origin_x, device.top() - origin_y)) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        draw_inset_box_shadow(rect, corner_radius, offset, blur_radius, spread, color);
        return;
    }
    // Today's clip, then the kept coverage blitted through a mask filter by
    // the same mask blitter the blurred path's draw uses (see
    // draw_retained_box_shadow).
    const SkMatrix placement = SkMatrix::Translate(origin_x, origin_y);
    SkPaint paint = make_paint(color);
    paint.setMaskFilter(SkShaderMaskFilter::Make((*(*memo).mask).makeShader(SkSamplingOptions(), &placement)));
    (*canvas).save();
    (*canvas).clipRRect(to_sk_rrect(rect, corner_radius), SkClipOp::kIntersect, true);
    (*canvas).resetMatrix();
    (*canvas).drawRect(SkRect::MakeXYWH(origin_x, origin_y, static_cast<SkScalar>((*(*memo).mask).width()),
                                        static_cast<SkScalar>((*(*memo).mask).height())),
                       paint);
    (*canvas).restore();
}

void SkiaRaster::Impl::prepare_inset_box_shadow(const SkMatrix& matrix, const Rect rect, const double corner_radius,
                                                const Point shadow_offset, const double blur_radius,
                                                const double spread, const Color color, RetainedDrawCache& cache) {
    if (rect.empty() || color.alpha == 0U || !inset_shadow_keeps_mask(rect, corner_radius, blur_radius, spread) ||
        !matrix.isScaleTranslate() || matrix.getScaleX() <= 0.0F || matrix.getScaleY() <= 0.0F) {
        return;
    }
    const SkRect device = matrix.mapRect(to_sk_rect(rect));
    const SkScalar phase_x = device.left() - std::floor(device.left());
    const SkScalar phase_y = device.top() - std::floor(device.top());
    const InsetShadowMemo* const kept = inset_shadow_memo(cache);
    if (kept != nullptr &&
        inset_memo_matches(*kept, rect, corner_radius, shadow_offset, blur_radius, spread, matrix, phase_x, phase_y)) {
        return;
    }
    std::unique_ptr<InsetShadowMemo> made =
        make_inset_memo(matrix, rect, corner_radius, shadow_offset, blur_radius, spread);
    if (!made) {
        return;
    }
    cache.memo = std::move(made);
}

void SkiaRaster::draw_line(Point from, Point to, Color color, double width) {
    if (SkCanvas* canvas = (*impl_).canvas()) {
        // Skia's stroked line with butt caps, or its hairline, as the
        // frame kernels draw it.
        const std::array<Point, 2> ends{from, to};
        const Rect span = finite_bounds(std::span<const Point>(ends.data(), ends.size()));
        const bool finite = std::isfinite(from.x) && std::isfinite(from.y) && std::isfinite(to.x) &&
                            std::isfinite(to.y) && std::isfinite(width);
        if (finite) {
            StrokeStyle style{};
            style.color = color;
            style.width = width;
            frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::line, style);
            input.from = from;
            input.to = to;
            if ((*impl_).kernel_draw(*canvas, input, reach_of(span, std::fabs(width) * 0.5 + 2.0))) {
                return;
            }
        }
        SkPaint paint = make_paint(color);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<SkScalar>(width));
        (*canvas).drawLine(static_cast<SkScalar>(from.x), static_cast<SkScalar>(from.y),
                         static_cast<SkScalar>(to.x), static_cast<SkScalar>(to.y), paint);
    }
}

void SkiaRaster::Impl::draw_shaped_text(SkCanvas& target, const text::ShapedText& shaped,
                                        const Point origin, const FontSpec font_spec, const Color color) {
    const SkMatrix matrix = target.getTotalMatrix();
    if (matrix.hasPerspective()) {
        return;
    }
    if (!glyph_runs) {
        glyph_runs = std::make_unique<text::GlyphRunRasterizer>(text_engine);
    }
    const SkPoint device = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y)));
    text::GlyphRunOrigin placement{};
    text::GlyphRunCoverage coverage{};
    if (matrix.isScaleTranslate() && matrix.getScaleX() > 0.0F && matrix.getScaleX() == matrix.getScaleY()) {
        placement = text::glyph_run_origin(static_cast<double>(device.x()), static_cast<double>(device.y()));
        const text::GlyphRunWindow window = run_window(target, placement.pixel_x, placement.pixel_y);
        coverage = (*glyph_runs).rasterize(shaped, font_spec, static_cast<double>(matrix.getScaleX()),
                                           placement.phase_x, {}, window);
    } else {
        const text::GlyphRunTransform transform{static_cast<double>(matrix.getScaleX()),
                                                static_cast<double>(matrix.getSkewX()),
                                                static_cast<double>(matrix.getSkewY()),
                                                static_cast<double>(matrix.getScaleY())};
        const text::GlyphRunWindow window =
            run_window(target, static_cast<std::int64_t>(std::floor(static_cast<double>(device.x()))),
                       static_cast<std::int64_t>(std::floor(static_cast<double>(device.y()))));
        coverage = (*glyph_runs).rasterize_transformed(shaped, font_spec, transform, static_cast<double>(device.x()),
                                                       static_cast<double>(device.y()), {}, placement, window);
    }
    note_coverage(coverage);
    draw_coverage_mask(target, coverage, placement, color);
}

void SkiaRaster::Impl::draw_coverage_mask(SkCanvas& target, const text::GlyphRunCoverage& coverage,
                                          const text::GlyphRunOrigin& placement, const Color color) {
    if (coverage.pixels.empty()) {
        return;
    }
    const SkPixmap mask(SkImageInfo::MakeA8(static_cast<std::int32_t>(coverage.width), static_cast<std::int32_t>(coverage.height)),
                        coverage.pixels.data(), static_cast<std::size_t>(coverage.width));
    const sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(mask);
    if (!image) {
        return;
    }
    draw_mask_image(target, *image, placement.pixel_x + coverage.left, placement.pixel_y + coverage.top, color);
}

void SkiaRaster::Impl::draw_mask_image(SkCanvas& target, const SkImage& image, const std::int64_t left,
                                       const std::int64_t top, const Color color) {
    // An alpha-only image draws in the paint's colour.
    const SkPaint paint = make_paint(color);
    target.save();
    target.resetMatrix();
    target.drawImage(&image, static_cast<SkScalar>(left), static_cast<SkScalar>(top), SkSamplingOptions(), &paint);
    target.restore();
}

void SkiaRaster::Impl::draw_rotated_run(SkCanvas& target, const text::ShapedText& shaped, const FontSpec font_spec,
                                        const Point anchor, const Color color, const double degrees) {
    // STXlib's turn (exact at quarter turns), the one rotated_text_bounds
    // and rotated_text_anchor use: under a canvas that only scales evenly
    // and translates, the run is drawn as STXlib's turned text
    // (rasterize_turned) with exactly this turn; otherwise the turn in
    // logical units, x' = cos x + sin y and y' = -sin x + cos y
    // (anticlockwise as seen on the y-down surface), then the canvas's
    // linear part: device = M * R * logical (rotated_run_plan).
    const OrientedRunPlan plan = rotated_run_plan(target.getTotalMatrix(), anchor, degrees);
    if (!plan.drawable) {
        return;
    }
    const text::GlyphRunWindow window =
        run_window(target, static_cast<std::int64_t>(std::floor(plan.device_x)),
                   static_cast<std::int64_t>(std::floor(plan.device_y)));
    text::GlyphRunOrigin placement{};
    const text::GlyphRunCoverage coverage = rasterize_oriented(shaped, font_spec, plan, window, placement);
    note_coverage(coverage);
    if (coverage.pixels.empty()) {
        return;
    }
    const detail::TextCoverage placed{.pixels = coverage.pixels, .width = coverage.width, .height = coverage.height,
                                      .left = placement.pixel_x + coverage.left,
                                      .top = placement.pixel_y + coverage.top};
    if (composite_coverage(target, placed, color)) {
        return;
    }
    draw_coverage_mask(target, coverage, placement, color);
}

text::GlyphRunCoverage SkiaRaster::Impl::rasterize_oriented(const text::ShapedText& shaped, const FontSpec font,
                                                            const OrientedRunPlan& plan,
                                                            const std::optional<text::GlyphRunWindow> window,
                                                            text::GlyphRunOrigin& origin) {
    if (!glyph_runs) {
        glyph_runs = std::make_unique<text::GlyphRunRasterizer>(text_engine);
    }
    if (plan.key.turned_call) {
        text::GlyphRunCoverage turned = (*glyph_runs).rasterize_turned(shaped, font, plan.key.degrees, plan.key.scale,
                                                                       plan.device_x, plan.device_y, {}, origin,
                                                                       window);
        return turned;
    }
    text::GlyphRunCoverage transformed = (*glyph_runs).rasterize_transformed(shaped, font, plan.transform,
                                                                             plan.device_x, plan.device_y, {},
                                                                             origin, window);
    return transformed;
}

bool SkiaRaster::Impl::fill_glyph_line(const GlyphRunsView& view) {
    if (view.source != text_engine.glyph_source()) {
        return false;
    }
    for (const GlyphRunRecord& run : view.runs) {
        const bool inside =
            run.first_glyph <= view.glyphs.size() && run.glyph_count <= view.glyphs.size() - run.first_glyph;
        if (!inside) {
            return false;
        }
    }
    // The rasterizer reads each run's face and each glyph's id and position,
    // which are the values shape gives for the line; ranges and clusters are
    // carried as they are (in the view's offsets) and not read.
    text::ShapedText& line = glyph_line;
    line.runs.resize(view.runs.size());
    for (std::size_t index = 0U; index < view.runs.size(); ++index) {
        const GlyphRunRecord& record = view.runs[index];
        text::ShapedFontRun& run = line.runs[index];
        run.face = record.face;
        run.source_range = record.source_range;
        run.glyphs.clear();
        const std::span<const PositionedGlyph> glyphs = view.glyphs.subspan(record.first_glyph, record.glyph_count);
        for (const PositionedGlyph& glyph : glyphs) {
            const text::ShapedGlyph shaped{glyph.glyph, glyph.cluster, glyph.x, glyph.y, 0.0F, 0.0F};
            run.glyphs.push_back(shaped);
        }
    }
    return true;
}


void SkiaRaster::Impl::refresh_kept_text() {
    const std::uint64_t revision = text_engine.face_revision();
    if (revision == kept_face_revision) {
        return;
    }
    kept_shapes.clear();
    kept_layouts.clear();
    kept_face_revision = revision;
}

const text::ShapedText& SkiaRaster::Impl::shaped_text(const std::string_view text, const FontSpec font) {
    refresh_kept_text();
    if (!keepable_text(text, font)) {
        unkept_shape = text_engine.shape(text, font);
        return unkept_shape;
    }
    const KeptTextProbe probe{text, font};
    const LibraryUnorderedMap<KeptTextKey, text::ShapedText, KeptTextHash, KeptTextEqual>::const_iterator found =
        kept_shapes.find(probe);
    if (found != kept_shapes.end()) {
        return (*found).second;
    }
    // Shaping may open a lazy face, which advances face_revision: the next
    // call clears the table, and the text is shaped again with every face.
    text::ShapedText shaped = text_engine.shape(text, font);
    if (kept_shapes.size() >= maximum_kept_text_entries) {
        kept_shapes.clear();
    }
    KeptTextKey key{to_library(text), font};
    const std::pair<LibraryUnorderedMap<KeptTextKey, text::ShapedText, KeptTextHash, KeptTextEqual>::iterator, bool>
        inserted = kept_shapes.emplace(std::move(key), std::move(shaped));
    return (*inserted.first).second;
}

const ResolvedTextLayout& SkiaRaster::Impl::resolved_layout(const std::string_view text, const FontSpec font) {
    refresh_kept_text();
    if (!keepable_text(text, font)) {
        unkept_layout = text_engine.resolve(text, font);
        return unkept_layout;
    }
    const KeptTextProbe probe{text, font};
    const LibraryUnorderedMap<KeptTextKey, ResolvedTextLayout, KeptTextHash, KeptTextEqual>::const_iterator found =
        kept_layouts.find(probe);
    if (found != kept_layouts.end()) {
        return (*found).second;
    }
    ResolvedTextLayout layout = text_engine.resolve(text, font);
    if (kept_layouts.size() >= maximum_kept_text_entries) {
        kept_layouts.clear();
    }
    KeptTextKey key{to_library(text), font};
    const std::pair<LibraryUnorderedMap<KeptTextKey, ResolvedTextLayout, KeptTextHash, KeptTextEqual>::iterator, bool>
        inserted = kept_layouts.emplace(std::move(key), std::move(layout));
    return (*inserted.first).second;
}



void SkiaRaster::draw_retained_text_utf8(const Point origin, const std::string_view text,
                                         const FontSpec font_spec, const Color color,
                                         const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || text.empty()) {
        return;
    }
    if (!cache) {
        draw_text_utf8(origin, text, font_spec, color);
        return;
    }
    // The memo is read, never written, here: one absent or of other text
    // draws as draw_text_utf8 (shaped and rasterized for this draw, nothing
    // kept); prepare_commands makes it.
    const std::uint64_t face_revision = (*impl_).text_engine.face_revision();
    const std::size_t text_hash = std::hash<std::string_view>{}(text);
    const ShapedTextMemo* const memo = shaped_text_memo(*cache);
    if (memo == nullptr ||
        !shaping_current(*memo, (*impl_).text_engine_identity, face_revision, font_spec, text, text_hash)) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        draw_text_utf8(origin, text, font_spec, color);
        return;
    }
    // Where the composites give way (a transform group that turns or
    // scales, a path clip no mask describes) composite_run could only
    // rasterize and refuse, so the run goes straight to Skia's blend.
    if (!(*impl_).composites_refused(*canvas) &&
        (*impl_).composite_run(*canvas, (*memo).shaped, font_spec, origin, color, &(*memo).coverage,
                               (*memo).coverage_scale, (*memo).coverage_phase)) {
        return;
    }
    // Skia's blend of the kept coverage where it was made for this scale
    // and phase (the coverage draw_shaped_text would rasterize: the same
    // scale, phase and glyphs), else draw_shaped_text.
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    const bool uniform = matrix.isScaleTranslate() && matrix.getScaleX() > 0.0F &&
                         matrix.getScaleX() == matrix.getScaleY();
    if (uniform && (*memo).coverage_image) {
        const SkPoint device =
            matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y)));
        const text::GlyphRunOrigin placement =
            text::glyph_run_origin(static_cast<double>(device.x()), static_cast<double>(device.y()));
        if (run_coverage_fits((*memo).coverage, (*memo).coverage_scale, (*memo).coverage_phase,
                              static_cast<double>(matrix.getScaleX()), placement.phase_x)) {
            Impl::draw_mask_image(*canvas, *(*memo).coverage_image, placement.pixel_x + (*memo).coverage.left,
                                  placement.pixel_y + (*memo).coverage.top, color);
            return;
        }
    }
    (*impl_).retained_misses = (*impl_).retained_misses + 1U;
    (*impl_).draw_shaped_text(*canvas, (*memo).shaped, origin, font_spec, color);
}

void SkiaRaster::Impl::prepare_text(const SkMatrix& matrix, const Point origin, const std::string_view text,
                                    const FontSpec font, RetainedDrawCache& cache) {
    if (text.empty()) {
        return;
    }
    const std::uint64_t face_revision = text_engine.face_revision();
    const std::size_t text_hash = std::hash<std::string_view>{}(text);
    ShapedTextMemo* memo = dynamic_cast<ShapedTextMemo*>(cache.memo.get());
    if (memo == nullptr || !shaping_current(*memo, text_engine_identity, face_revision, font, text, text_hash)) {
        std::unique_ptr<ShapedTextMemo> replacement = std::make_unique<ShapedTextMemo>();
        (*replacement).engine = text_engine_identity;
        (*replacement).face_revision = face_revision;
        (*replacement).font = font;
        (*replacement).text_bytes = text.size();
        (*replacement).text_hash = text_hash;
        (*replacement).text = std::string(text);
        (*replacement).shaped = shaped_text(text, font);
        memo = replacement.get();
        cache.memo = std::move(replacement);
    }
    // Coverage only where a draw rasterizes at a uniform scale (composite_run,
    // draw_shaped_text's first branch).
    if (!matrix.isScaleTranslate() || matrix.getScaleX() <= 0.0F || matrix.getScaleX() != matrix.getScaleY()) {
        return;
    }
    const double device_scale = static_cast<double>(matrix.getScaleX());
    const SkPoint device =
        matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y)));
    const text::GlyphRunOrigin placement =
        text::glyph_run_origin(static_cast<double>(device.x()), static_cast<double>(device.y()));
    if (run_coverage_fits((*memo).coverage, (*memo).coverage_scale, (*memo).coverage_phase, device_scale,
                          placement.phase_x)) {
        return;
    }
    if (!glyph_runs) {
        glyph_runs = std::make_unique<text::GlyphRunRasterizer>(text_engine);
    }
    // The whole run (no window), so that it serves a draw under any clip.
    text::GlyphRunCoverage made{};
    try {
        made = (*glyph_runs).rasterize((*memo).shaped, font, device_scale, placement.phase_x, {}, std::nullopt);
    } catch (const std::exception&) {
        // A face that will not open, or a run the rasterizer refuses: no
        // coverage is kept, and the draw meets the failure as it would.
        return;
    }
    // A run too large to cover whole keeps none: a draw rasterizes the part
    // its clip shows.
    if (made.oversized) {
        return;
    }
    (*memo).coverage_image.reset();
    (*memo).coverage = std::move(made);
    (*memo).coverage_scale = device_scale;
    (*memo).coverage_phase = placement.phase_x;
    (*memo).coverage_image = borrowed_coverage_image((*memo).coverage);
}

bool SkiaRaster::Impl::composite_run(SkCanvas& target, const text::ShapedText& shaped, const FontSpec font,
                                     const Point origin, const Color color, const text::GlyphRunCoverage* const kept,
                                     const double kept_scale, const std::int32_t kept_phase) {
    TextClipState* const state = current_text_clip(target);
    if (state == nullptr) {
        return false;
    }
    const std::optional<SkPixmap> peeked = target.peekPixels();
    if (!peeked) {
        return false;
    }
    const SkPixmap& pixmap = *peeked;
    if (pixmap.alphaType() != kPremul_SkAlphaType ||
        pixmap.colorType() != kBGRA_8888_SkColorType ||
        pixmap.rowBytes() % 4U != 0U) {
        return false;
    }
    const SkMatrix matrix = target.getTotalMatrix();
    if (!matrix.isScaleTranslate() || matrix.getScaleX() <= 0.0F || matrix.getScaleX() != matrix.getScaleY()) {
        return false;
    }
    const double device_scale = static_cast<double>(matrix.getScaleX());
    const SkPoint device = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y)));
    const text::GlyphRunOrigin placement = text::glyph_run_origin(static_cast<double>(device.x()), static_cast<double>(device.y()));
    text::GlyphRunCoverage fresh{};
    const text::GlyphRunCoverage* coverage = &fresh;
    // Kept coverage is read, never written, here (run_coverage_fits says
    // when it serves); otherwise the run is rasterized for this draw alone.
    if (kept != nullptr && run_coverage_fits(*kept, kept_scale, kept_phase, device_scale, placement.phase_x)) {
        coverage = kept;
    } else {
        if (!glyph_runs) {
            glyph_runs = std::make_unique<text::GlyphRunRasterizer>(text_engine);
        }
        const text::GlyphRunWindow window = run_window(target, placement.pixel_x, placement.pixel_y);
        fresh = (*glyph_runs).rasterize(shaped, font, device_scale, placement.phase_x, {}, window);
        note_coverage(fresh);
        if (kept != nullptr) {
            retained_misses = retained_misses + 1U;
        }
    }
    if ((*coverage).pixels.empty()) {
        return true;
    }
    const detail::TextCoverage source{.pixels = (*coverage).pixels, .width = (*coverage).width,
                                      .height = (*coverage).height,
                                      .left = placement.pixel_x + (*coverage).left,
                                      .top = placement.pixel_y + (*coverage).top};
    const bool composited = composite_coverage(target, source, color);
    return composited;
}

std::optional<SkiaRaster::Impl::SharedComposite> SkiaRaster::Impl::shared_composite(SkCanvas& target) {
    TextClipState* const state = current_text_clip(target);
    if (state == nullptr || (*state).path_clipped || (*state).transformed) {
        return std::nullopt;
    }
    const std::optional<SkPixmap> peeked = target.peekPixels();
    if (!peeked) {
        return std::nullopt;
    }
    const SkPixmap& pixmap = *peeked;
    if (pixmap.alphaType() != kPremul_SkAlphaType ||
        pixmap.colorType() != kBGRA_8888_SkColorType ||
        pixmap.rowBytes() % 4U != 0U) {
        return std::nullopt;
    }
    const std::size_t stride = pixmap.rowBytes() / 4U;
    const std::size_t pixel_count = stride * static_cast<std::size_t>(pixmap.height());
    detail::TextCompositeTarget composite_target{};
    composite_target.pixels = std::span<std::uint32_t>(pixmap.writable_addr32(0, 0), pixel_count);
    composite_target.width = static_cast<std::uint32_t>(pixmap.width());
    composite_target.height = static_cast<std::uint32_t>(pixmap.height());
    composite_target.stride = stride;
    composite_target.opaque = false;
    detail::TextCompositeClip clip{};
    clip.rect = {static_cast<double>((*state).rect.left()), static_cast<double>((*state).rect.top()),
                 static_cast<double>((*state).rect.width()), static_cast<double>((*state).rect.height())};
    if ((*state).rounded) {
        clip.rounded = true;
        clip.rounded_rect = {static_cast<double>((*state).rounded_rect.left()), static_cast<double>((*state).rounded_rect.top()),
                             static_cast<double>((*state).rounded_rect.width()), static_cast<double>((*state).rounded_rect.height())};
        clip.radius = (*state).radius;
        if ((*state).outer_rounded) {
            clip.outer_rounded = true;
            clip.outer_rounded_rect = {static_cast<double>((*state).outer_rounded_rect.left()),
                                       static_cast<double>((*state).outer_rounded_rect.top()),
                                       static_cast<double>((*state).outer_rounded_rect.width()),
                                       static_cast<double>((*state).outer_rounded_rect.height())};
            clip.outer_radius = (*state).outer_radius;
        }
    }
    if ((*state).mask) {
        // Borrowed for the composite: the state holds the store meanwhile.
        const ClipMaskStore& mask = *(*state).mask;
        const std::size_t entries =
            static_cast<std::size_t>(mask.bounds.width) * static_cast<std::size_t>(mask.bounds.height);
        clip.masked = true;
        clip.mask = detail::TextClipMask{.coverage = std::span<const std::uint16_t>(mask.data(), entries),
                                         .width = mask.bounds.width, .height = mask.bounds.height,
                                         .left = mask.bounds.left, .top = mask.bounds.top};
    }
    const SharedComposite shared{state, composite_target, clip};
    return shared;
}

bool SkiaRaster::Impl::composite_coverage(SkCanvas& target, const detail::TextCoverage& source, const Color color) {
    const std::optional<SharedComposite> shared = shared_composite(target);
    if (!shared) {
        return false;
    }
    const TextClipState* const state = (*shared).state;
    if ((*state).rect.isEmpty()) {
        return true;
    }
    const detail::TextCompositeTarget composite_target = (*shared).target;
    const detail::TextCompositeClip clip = (*shared).clip;
    if (!(*state).region_limited) {
        static_cast<void>(detail::composite_text_coverage(source, composite_target, clip, color));
        return true;
    }
    // Disjoint region rectangles: no pixel is blended twice.
    for (SkRegion::Iterator piece((*state).region); !piece.done(); piece.next()) {
        const SkIRect bounds = piece.rect();
        detail::TextCompositeClip piece_clip = clip;
        const Rect piece_rect{static_cast<double>(bounds.left()), static_cast<double>(bounds.top()),
                              static_cast<double>(bounds.width()), static_cast<double>(bounds.height())};
        piece_clip.rect = Rect::intersection(clip.rect, piece_rect);
        if (piece_clip.rect.empty()) {
            continue;
        }
        static_cast<void>(detail::composite_text_coverage(source, composite_target, piece_clip, color));
    }
    return true;
}

bool SkiaRaster::Impl::composite_part(SkCanvas& target, const PartRaster& shown, const Point origin,
                                      const double opacity) {
    // A sliced raster's pixels, assembled for this composite alone.
    const PartRasterPixels leased = shown.lease();
    if (leased.raster == nullptr) {
        return false;
    }
    const PartRaster& raster = *leased.raster;
    const SkMatrix matrix = target.getTotalMatrix();
    const SkScalar raster_scale = static_cast<SkScalar>(raster.scale().value);
    if (!matrix.isScaleTranslate() || raster_scale <= 0.0F) {
        return false;
    }
    const DeviceExtent covered = raster.extent();
    if (matrix.getScaleX() != raster_scale || matrix.getScaleY() != raster_scale) {
        // Baked at another device scale than the target's (a window painted
        // into a framebuffer of another scale, as an offscreen capture
        // does): sampled over its own logical rectangle rather than lost.
        const double logical_scale = static_cast<double>(raster_scale);
        const Rect destination{origin.x, origin.y, static_cast<double>(covered.width) / logical_scale,
                               static_cast<double>(covered.height) / logical_scale};
        const bool resampled = composite_part_scaled(target, raster, destination, opacity);
        return resampled;
    }
    // The raster's first pixel goes on the device pixel nearest its origin.
    const SkPoint device = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y)));
    const DeviceExtent extent = raster.extent();
    // A proved opaque interior is copied at full opacity (blend study).
    const PartRasterInterior interior = raster.opaque_interior();
    const detail::PartRasterSource source{.pixels = unchecked_view(raster.pixels()),
                                          .width = extent.width, .height = extent.height,
                                          .row_bytes = raster.row_bytes(),
                                          .left = stxlib::round_to_i64_saturated(static_cast<double>(device.x())),
                                          .top = stxlib::round_to_i64_saturated(static_cast<double>(device.y())),
                                          .opaque = raster.opaque(),
                                          .opaque_left = interior.left,
                                          .opaque_top = interior.top,
                                          .opaque_right = interior.right,
                                          .opaque_bottom = interior.bottom};
    const bool composited = composite_source(target, source, opacity);
    return composited;
}

// As composite_part, stretched over `destination`: its corners go on the
// device pixels nearest them, and the shared blend samples the raster, at
// the target's scale whatever scale the raster was baked at.
bool SkiaRaster::Impl::composite_part_scaled(SkCanvas& target, const PartRaster& shown, const Rect destination,
                                             const double opacity) {
    // A sliced raster's pixels, assembled for this composite alone.
    const PartRasterPixels leased = shown.lease();
    if (leased.raster == nullptr) {
        return false;
    }
    const PartRaster& raster = *leased.raster;
    const SkMatrix matrix = target.getTotalMatrix();
    if (!matrix.isScaleTranslate()) {
        return false;
    }
    const SkPoint first = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(destination.x),
                                                        static_cast<SkScalar>(destination.y)));
    const SkPoint last = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(destination.x + destination.width),
                                                       static_cast<SkScalar>(destination.y + destination.height)));
    const std::int64_t left = stxlib::round_to_i64_saturated(static_cast<double>(first.x()));
    const std::int64_t top = stxlib::round_to_i64_saturated(static_cast<double>(first.y()));
    const std::int64_t right = stxlib::round_to_i64_saturated(static_cast<double>(last.x()));
    const std::int64_t bottom = stxlib::round_to_i64_saturated(static_cast<double>(last.y()));
    if (right <= left || bottom <= top) {
        return true;
    }
    const DeviceExtent extent = raster.extent();
    const detail::PartRasterSource source{.pixels = unchecked_view(raster.pixels()),
                                          .width = extent.width, .height = extent.height,
                                          .row_bytes = raster.row_bytes(), .left = left, .top = top,
                                          .shown_width = static_cast<std::uint32_t>(right - left),
                                          .shown_height = static_cast<std::uint32_t>(bottom - top)};
    const bool composited = composite_source(target, source, opacity);
    return composited;
}

bool SkiaRaster::Impl::composite_source(SkCanvas& target, const detail::PartRasterSource& source,
                                        const double opacity) {
    const std::optional<SharedComposite> shared = shared_composite(target);
    if (!shared) {
        return false;
    }
    const TextClipState* const state = (*shared).state;
    if ((*state).rect.isEmpty()) {
        return true;
    }
    const std::uint8_t byte = detail::part_composite_opacity(opacity);
    const detail::TextCompositeTarget composite_target = (*shared).target;
    const detail::TextCompositeClip clip = (*shared).clip;
    if (!(*state).region_limited) {
        static_cast<void>(detail::composite_part_raster(source, composite_target, clip, byte));
        return true;
    }
    // Disjoint region rectangles: no pixel is blended twice.
    for (SkRegion::Iterator piece((*state).region); !piece.done(); piece.next()) {
        const SkIRect bounds = piece.rect();
        detail::TextCompositeClip piece_clip = clip;
        const Rect piece_rect{static_cast<double>(bounds.left()), static_cast<double>(bounds.top()),
                              static_cast<double>(bounds.width()), static_cast<double>(bounds.height())};
        piece_clip.rect = Rect::intersection(clip.rect, piece_rect);
        if (piece_clip.rect.empty()) {
            continue;
        }
        static_cast<void>(detail::composite_part_raster(source, composite_target, piece_clip, byte));
    }
    return true;
}

void SkiaRaster::draw_text_utf8(Point origin,
                                std::string_view text,
                                FontSpec font_spec,
                                Color color) {
    if (SkCanvas* canvas = (*impl_).canvas(); (canvas != nullptr) && !text.empty()) {
        const text::ShapedText& shaped = (*impl_).shaped_text(text, font_spec);
        if ((*impl_).composite_run(*canvas, shaped, font_spec, origin, color, nullptr, 0.0, 0)) {
            return;
        }
        (*impl_).draw_shaped_text(*canvas, shaped, origin, font_spec, color);
    }
}

void SkiaRaster::draw_turned_text_utf8(const Point origin, const std::string_view text, const FontSpec font_spec,
                                       const Color color, const TextOrientation orientation) {
    if (orientation == TextOrientation::horizontal) {
        draw_text_utf8(origin, text, font_spec, color);
        return;
    }
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || text.empty()) {
        return;
    }
    const text::ShapedText& shaped = (*impl_).shaped_text(text, font_spec);
    const SkScalar degrees = turned_run_degrees(orientation);
    (*canvas).save();
    (*canvas).translate(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y));
    (*canvas).rotate(degrees);
    const Point run_origin{0.0, 0.0};
    (*impl_).draw_shaped_text(*canvas, shaped, run_origin, font_spec, color);
    (*canvas).restore();
}

void SkiaRaster::draw_rotated_text_utf8(const Point anchor, const std::string_view text, const FontSpec font_spec,
                                        const Color color, const double degrees) {
    if (!std::isfinite(degrees)) {
        return;
    }
    if (degrees == 0.0) {
        draw_text_utf8(anchor, text, font_spec, color);
        return;
    }
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || text.empty()) {
        return;
    }
    const text::ShapedText& shaped = (*impl_).shaped_text(text, font_spec);
    (*impl_).draw_rotated_run(*canvas, shaped, font_spec, anchor, color, degrees);
}

void SkiaRaster::draw_retained_oriented_text_utf8(const Point origin, const std::string_view text,
                                                  const FontSpec font_spec, const Color color,
                                                  const TextOrientation orientation, const double degrees,
                                                  const std::shared_ptr<RetainedDrawCache>& cache) {
    const bool rotated = degrees != 0.0;
    const bool turned = !rotated && orientation != TextOrientation::horizontal;
    if (!rotated && !turned) {
        draw_retained_text_utf8(origin, text, font_spec, color, cache);
        return;
    }
    if (rotated && !std::isfinite(degrees)) {
        return;
    }
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || text.empty()) {
        return;
    }
    // The memo is read, never written, here: one absent or of another run
    // draws as draw_rotated_text_utf8 or draw_turned_text_utf8 (shaped and
    // rasterized for this draw, nothing kept); prepare_commands makes it.
    const std::uint64_t face_revision = (*impl_).text_engine.face_revision();
    const std::size_t text_hash = std::hash<std::string_view>{}(text);
    const OrientedTextMemo* const memo = cache ? oriented_text_memo(*cache) : nullptr;
    if (memo == nullptr || !oriented_shaping_current(*memo, (*impl_).text_engine_identity, face_revision, font_spec,
                                                     text, text_hash, orientation, degrees)) {
        if (cache) {
            (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        }
        if (rotated) {
            draw_rotated_text_utf8(origin, text, font_spec, color, degrees);
        } else {
            draw_turned_text_utf8(origin, text, font_spec, color, orientation);
        }
        return;
    }
    if (rotated) {
        const OrientedRunPlan plan = rotated_run_plan((*canvas).getTotalMatrix(), origin, degrees);
        if (!plan.drawable) {
            return;
        }
        const text::GlyphRunCoverage* const kept = kept_coverage(*memo, plan.key);
        if (kept == nullptr) {
            (*impl_).retained_misses = (*impl_).retained_misses + 1U;
            (*impl_).draw_rotated_run(*canvas, (*memo).shaped, font_spec, origin, color, degrees);
            return;
        }
        // As draw_rotated_run with the kept coverage: composited with the
        // shared rule, else blended by Skia as a mask.
        if ((*kept).pixels.empty()) {
            return;
        }
        const std::int64_t left = static_cast<std::int64_t>(std::floor(plan.device_x)) + (*kept).left;
        const std::int64_t top = static_cast<std::int64_t>(std::floor(plan.device_y)) + (*kept).top;
        const detail::TextCoverage placed{.pixels = (*kept).pixels, .width = (*kept).width,
                                          .height = (*kept).height, .left = left, .top = top};
        if ((*impl_).composite_coverage(*canvas, placed, color)) {
            return;
        }
        Impl::draw_mask_image(*canvas, *(*memo).coverage_image, left, top, color);
        return;
    }
    // As draw_turned_text_utf8 with the kept coverage: the canvas turned a
    // quarter about the origin, the coverage blended by Skia as a mask.
    (*canvas).save();
    (*canvas).translate(static_cast<SkScalar>(origin.x), static_cast<SkScalar>(origin.y));
    (*canvas).rotate(turned_run_degrees(orientation));
    const OrientedRunPlan plan = turned_run_plan((*canvas).getTotalMatrix());
    const text::GlyphRunCoverage* const kept = plan.drawable && plan.keyed ? kept_coverage(*memo, plan.key) : nullptr;
    if (kept != nullptr) {
        if ((*memo).coverage_image) {
            const std::int64_t left = static_cast<std::int64_t>(std::floor(plan.device_x)) + (*kept).left;
            const std::int64_t top = static_cast<std::int64_t>(std::floor(plan.device_y)) + (*kept).top;
            Impl::draw_mask_image(*canvas, *(*memo).coverage_image, left, top, color);
        }
    } else {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        (*impl_).draw_shaped_text(*canvas, (*memo).shaped, Point{0.0, 0.0}, font_spec, color);
    }
    (*canvas).restore();
}

void SkiaRaster::Impl::prepare_oriented_text(const SkMatrix& matrix, const Point origin, const std::string_view text,
                                             const FontSpec font, const TextOrientation orientation,
                                             const double degrees, RetainedDrawCache& cache) {
    const bool rotated = degrees != 0.0;
    if (text.empty() || (rotated && !std::isfinite(degrees)) ||
        (!rotated && orientation == TextOrientation::horizontal)) {
        return;
    }
    const std::uint64_t face_revision = text_engine.face_revision();
    const std::size_t text_hash = std::hash<std::string_view>{}(text);
    OrientedTextMemo* memo = dynamic_cast<OrientedTextMemo*>(cache.memo.get());
    if (memo == nullptr ||
        !oriented_shaping_current(*memo, text_engine_identity, face_revision, font, text, text_hash, orientation, degrees)) {
        std::unique_ptr<OrientedTextMemo> replacement = std::make_unique<OrientedTextMemo>();
        (*replacement).engine = text_engine_identity;
        (*replacement).face_revision = face_revision;
        (*replacement).font = font;
        (*replacement).text_bytes = text.size();
        (*replacement).text_hash = text_hash;
        (*replacement).text = std::string(text);
        (*replacement).orientation = orientation;
        (*replacement).degrees = degrees;
        (*replacement).shaped = shaped_text(text, font);
        memo = replacement.get();
        cache.memo = std::move(replacement);
    }
    const OrientedRunPlan plan = rotated ? rotated_run_plan(matrix, origin, degrees) : turned_run_plan(matrix);
    if (!plan.drawable || !plan.keyed) {
        return;
    }
    if (kept_coverage(*memo, plan.key) != nullptr) {
        return;
    }
    // The whole run (no window), so that it serves a draw under any clip.
    text::GlyphRunOrigin placement{};
    text::GlyphRunCoverage made{};
    try {
        made = rasterize_oriented((*memo).shaped, font, plan, std::nullopt, placement);
    } catch (const std::exception&) {
        // As prepare_text: nothing is kept, and the draw meets the failure.
        return;
    }
    if (made.oversized) {
        return;
    }
    (*memo).coverage_image.reset();
    (*memo).kept = OrientedTextMemo::KeptCoverage{.key = plan.key, .coverage = std::move(made)};
    (*memo).coverage_image = borrowed_coverage_image((*(*memo).kept).coverage);
}

void SkiaRaster::draw_rotated_glyph_runs(const Point anchor, const GlyphRunsView& view, const FontSpec font_spec,
                                         const Color color, const double degrees) {
    if (!std::isfinite(degrees)) {
        return;
    }
    if (degrees == 0.0) {
        draw_glyph_runs(anchor, view, font_spec, color);
        return;
    }
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || view.text.empty()) {
        return;
    }
    if (!(*impl_).fill_glyph_line(view)) {
        draw_rotated_text_utf8(anchor, view.text, font_spec, color, degrees);
        return;
    }
    (*impl_).draw_rotated_run(*canvas, (*impl_).glyph_line, font_spec, anchor, color, degrees);
}

Size SkiaRaster::measure_text_utf8(std::string_view text,
                                   FontSpec font_spec) {
    if (text.empty()) {
        return {0.0, font_spec.size};
    }
    const text::ShapedText& shaped = (*impl_).shaped_text(text, font_spec);
    const Size measured{std::max(0.0, shaped.width), std::max(0.0, shaped.height)};
    return measured;
}

std::uint64_t SkiaRaster::measurement_identity() const noexcept {
    const std::uint64_t revision = (*impl_).text_engine.face_revision();
    if (revision != (*impl_).measured_face_revision || (*impl_).measured_identity == 0U) {
        (*impl_).measured_face_revision = revision;
        (*impl_).measured_identity = fresh_measurement_identity();
    }
    return (*impl_).measured_identity;
}

ResolvedTextLayout SkiaRaster::resolve_text_layout_utf8(
    std::string_view text, FontSpec font_spec) {
    const ResolvedTextLayout& layout = (*impl_).resolved_layout(text, font_spec);
    return layout;
}

TextExtent SkiaRaster::measure_text_extent_utf8(
    std::string_view text, FontSpec font_spec) {
    const ResolvedTextLayout& layout = (*impl_).resolved_layout(text, font_spec);
    const TextExtent extent = text_extent_of(layout);
    return extent;
}

TextResolutionStatus SkiaRaster::fill_line_break_opportunities_utf8(
    std::string_view text, std::span<LineBreakOpportunity> opportunities) {
    const TextResolutionStatus status =
        text::TextShapeEngine::fill_line_break_opportunities_utf8(text, opportunities);
    return status;
}

TextResolutionStatus SkiaRaster::fill_cluster_advances_utf8(
    std::string_view text, FontSpec font_spec, std::span<double> advances) {
    const TextResolutionStatus status = (*impl_).text_engine.fill_cluster_advances_utf8(text, font_spec, advances);
    return status;
}

std::unique_ptr<ShapingWorkspace> SkiaRaster::create_shaping_workspace() {
    std::unique_ptr<ShapingWorkspace> workspace = (*impl_).text_engine.create_reusable_workspace();
    return workspace;
}

TextExtent SkiaRaster::shape_in_workspace_utf8(ShapingWorkspace& workspace, std::string_view text,
                                               FontSpec font_spec) {
    text::ReusableShapeWorkspace* const own = dynamic_cast<text::ReusableShapeWorkspace*>(&workspace);
    if (own == nullptr) {
        const TextExtent refused = Painter::shape_in_workspace_utf8(workspace, text, font_spec);
        return refused;
    }
    const TextExtent extent = (*impl_).text_engine.shape_in_workspace(text, font_spec, *own);
    return extent;
}

void SkiaRaster::draw_glyph_runs(const Point origin, const GlyphRunsView& view, const FontSpec font_spec,
                                 const Color color) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || view.text.empty()) {
        return;
    }
    // Runs of another engine or face table, or naming glyphs outside the
    // view, are drawn as their text.
    if (!(*impl_).fill_glyph_line(view)) {
        draw_text_utf8(origin, view.text, font_spec, color);
        return;
    }
    const text::ShapedText& line = (*impl_).glyph_line;
    if ((*impl_).composite_run(*canvas, line, font_spec, origin, color, nullptr, 0.0, 0)) {
        return;
    }
    (*impl_).draw_shaped_text(*canvas, line, origin, font_spec, color);
}

// Below 1x on either axis (and no larger on the other) the image is drawn
// from its resampled copy at the device size (Impl::downscaled_for); at or
// above 1x it is drawn as it is, so those pixels are unchanged.
void SkiaRaster::draw_image(ImageId image, Rect destination, double opacity) {
    const Impl::ImageMap::const_iterator found = (*impl_).images.find(image.value);
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || found == (*impl_).images.end() || !(opacity > 0.0) || !destination.finite()) {
        return;
    }
    const sk_sp<SkImage> reduced =
        (*impl_).downscaled_for(image.value, (*found).second, (*canvas).getTotalMatrix(), destination);
    // The frame kernels' image painter, as a batch's image item is drawn
    // (FrameGenerator::resolve_image reads the image, or the reduced copy
    // just kept, from this raster's registry).
    {
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::pixels_other, Color{});
        input.pixel_source = detail::PixelSource::image;
        input.image = image;
        input.rect = destination;
        input.opacity = stx_skia::blit::opacity_byte(opacity);
        if ((*impl_).kernel_draw(*canvas, input, outset_rect(destination, 1.0))) {
            return;
        }
    }
    const SkImage* const drawn = reduced ? reduced.get() : (*found).second.image.get();
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    paint.setAntiAlias(true);
    (*canvas).drawImageRect(drawn, to_sk_rect(destination), SkSamplingOptions(SkFilterMode::kLinear), &paint);
}

PaintGroupSupport SkiaRaster::group_support() const {
    Impl& impl = *impl_;
    PaintGroupSupport support{};
    support.raster_scale = impl.scale;
    SkCanvas* const canvas = impl.canvas();
    if (canvas == nullptr || impl.group_depth >= maximum_paint_group_depth) {
        return support;
    }
    // begin_group's own tests: a group under a path clip or unknown clips
    // draws directly, and one under a turning map skips its effect.
    const Impl::TextClipState* const state = impl.current_text_clip(*canvas);
    support.effects = state != nullptr && !(*state).path_clipped && !(*state).transformed;
    return support;
}

void SkiaRaster::begin_group(const PaintGroup& group) {
    Impl& impl = *impl_;
    if (impl.group_depth >= maximum_paint_group_depth) {
        // Refused by name: drawn without isolation, limited to its bounds.
        save();
        clip_rect(group.bounds);
        impl.refused_open = impl.refused_open + 1U;
        impl.group_refusals = impl.group_refusals + 1U;
        return;
    }
    Impl::GroupLevel& level = impl.groups[impl.group_depth];
    level.isolated = false;
    level.opacity = group.opacity;
    level.composite = group.composite;
    level.effect.reset();
    // An invalid effect is ignored, counted as a refusal. A valid one's
    // image reaches past the bounds by its reach: the parent's clip takes
    // the grown bounds, and the group's own commands the bounds alone.
    const bool effective = group.effect && valid_paint_group_effect(*group.effect);
    if (group.effect && !effective) {
        impl.group_refusals = impl.group_refusals + 1U;
    }
    const double reach = effective ? paint_group_effect_reach(*group.effect) : 0.0;
    const Rect reached{group.bounds.x - reach, group.bounds.y - reach, group.bounds.width + 2.0 * reach,
                       group.bounds.height + 2.0 * reach};
    save();
    clip_rect(reached);
    const bool visible = group.opacity > 0.0;
    if (!visible) {
        clip_rect(Rect{});
    }
    impl.group_depth = impl.group_depth + 1U;
    SkCanvas* const parent = impl.canvas();
    const bool isolate =
        group.opacity < 1.0 || group.isolated || group.composite != PaintGroupComposite::source_over || effective;
    if (!visible || !isolate || parent == nullptr) {
        if (effective && visible) {
            impl.group_refusals = impl.group_refusals + 1U;
        }
        return;
    }
    // The group covers the recorded clip, which now includes its bounds, in
    // the parent's device pixels. A parent whose clips or pixels are unknown,
    // or an isolation surface that cannot be allocated, draws the group
    // directly, without its opacity or composite: counted as a refusal
    // (audit P9), as a group past the depth bound is.
    // Under a path clip no mask describes the composite could not follow:
    // the group draws directly too. Under a mask the group's image is
    // composited through it. Under a turning transform group (rotation tier
    // 1) the group is isolated in the parent's device pixels, through the
    // map, and Skia composites its image under the parent's clip
    // (composite_turned_group).
    const Impl::TextClipState* const state = impl.current_text_clip(*parent);
    if (state == nullptr || (*state).path_clipped) {
        impl.group_refusals = impl.group_refusals + 1U;
        return;
    }
    const bool turned = (*state).transformed;
    const std::optional<SkPixmap> parent_view = (*parent).peekPixels();
    if (!parent_view) {
        impl.group_refusals = impl.group_refusals + 1U;
        return;
    }
    const SkPixmap& parent_pixels = *parent_view;
    // What the group can show: the recorded clip within the frame's damage
    // (the region the canvas is clipped to), so a window-sized group over a
    // small damage takes a surface of the damage's size.
    SkRect shown = (*state).rect;
    if ((*state).region_limited && !shown.intersect(SkRect::Make((*state).region.getBounds()))) {
        return;
    }
    SkIRect device = shown.roundOut();
    const SkMatrix parent_matrix = (*parent).getTotalMatrix();
    const SkRect bounds_device = parent_matrix.mapRect(to_sk_rect(group.bounds));
    if (effective) {
        // The blur reads its reach beyond what is shown: the surface covers
        // the shown clip grown by the reach, within the grown bounds, so
        // that the damage clip's edge blurs what lies past it.
        const SkScalar spread = static_cast<SkScalar>(reach) * parent_matrix.getScaleX();
        SkRect around = shown;
        around.outset(spread, spread);
        SkRect grown = parent_matrix.mapRect(to_sk_rect(reached));
        if (!grown.intersect(around)) {
            return;
        }
        device = grown.roundOut();
    }
    if (!device.intersect(SkIRect::MakeWH(parent_pixels.width(), parent_pixels.height()))) {
        return;
    }
    if ((*state).mask) {
        const detail::ClipMaskBounds& reach = (*(*state).mask).bounds;
        const SkIRect masked = SkIRect::MakeXYWH(static_cast<std::int32_t>(reach.left), static_cast<std::int32_t>(reach.top),
                                                 static_cast<std::int32_t>(reach.width), static_cast<std::int32_t>(reach.height));
        if (!device.intersect(masked)) {
            return;
        }
    }
    const std::int32_t width = device.width();
    const std::int32_t height = device.height();
    const std::int64_t area = static_cast<std::int64_t>(width) * static_cast<std::int64_t>(height);
    // The first group of this depth in a frame is not drawn on a surface an
    // earlier frame left more than twice its size: it takes one of its own
    // size, which the frame's later groups reuse and trim_groups keeps.
    const bool oversized = level.surface && level.frame_area == 0 &&
                           static_cast<std::int64_t>((*level.surface).width()) *
                                   static_cast<std::int64_t>((*level.surface).height()) >
                               2 * area;
    level.frame_area = std::max(level.frame_area, area);
    if (!level.surface || oversized || (*level.surface).width() < width || (*level.surface).height() < height) {
        // Made at this group's size: a surface grown to the larger of each
        // side of two groups (a wide one and a tall one) would hold the
        // area of neither.
        level.surface.reset();
        const SkImageInfo info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType,
                                                   kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
        sk_sp<SkSurface> made = SkSurfaces::Raster(info);
        if (!made) {
            impl.group_refusals = impl.group_refusals + 1U;
            return;
        }
        level.surface = std::move(made);
    }
    SkCanvas& canvas = *(*level.surface).getCanvas();
    canvas.restoreAll();
    canvas.resetMatrix();
    canvas.save();
    canvas.clipRect(SkRect::MakeIWH(width, height), SkClipOp::kIntersect, false);
    canvas.clear(SK_ColorTRANSPARENT);
    SkMatrix matrix = (*parent).getTotalMatrix();
    matrix.postTranslate(static_cast<SkScalar>(-device.left()), static_cast<SkScalar>(-device.top()));
    canvas.setMatrix(matrix);
    // The group's own recorded clips: its whole surface region. The
    // parent's rounded clip and damage region apply when it composites.
    level.parent_text_clips = std::move(impl.text_clips);
    level.parent_text_clip_base = impl.text_clip_base;
    level.parent_save_floor = impl.save_floor;
    impl.text_clips.clear();
    Impl::TextClipState base{};
    base.rect = SkRect::MakeIWH(width, height);
    base.rect_clips = base.rect;
    // The surface's matrix still turns: composites inside give way as they
    // do on the parent.
    base.transformed = turned;
    impl.text_clips.push_back(std::move(base));
    impl.text_clip_base = canvas.getSaveCount();
    impl.save_floor = canvas.getSaveCount();
    level.device = device;
    level.turned = turned;
    level.bounds = group.bounds;
    level.isolated = true;
    if (effective) {
        level.effect = group.effect;
        level.effect_left = static_cast<std::int64_t>(std::floor(bounds_device.left())) - device.left();
        level.effect_top = static_cast<std::int64_t>(std::floor(bounds_device.top())) - device.top();
        level.effect_size = Size{group.bounds.width, group.bounds.height};
        level.effect_scale = static_cast<double>(parent_matrix.getScaleX());
        level.effect_device = Rect{static_cast<double>(bounds_device.left()) - static_cast<double>(device.left()),
                                   static_cast<double>(bounds_device.top()) - static_cast<double>(device.top()),
                                   static_cast<double>(bounds_device.width()),
                                   static_cast<double>(bounds_device.height())};
        // The group's own commands stay within its bounds.
        clip_rect(group.bounds);
    }
}

void SkiaRaster::end_group() {
    Impl& impl = *impl_;
    if (impl.refused_open > 0U) {
        impl.refused_open = impl.refused_open - 1U;
        restore();
        return;
    }
    if (impl.group_depth == 0U) {
        return;
    }
    Impl::GroupLevel& level = impl.groups[impl.group_depth - 1U];
    if (!level.isolated) {
        impl.group_depth = impl.group_depth - 1U;
        restore();
        return;
    }
    SkCanvas& canvas = *(*level.surface).getCanvas();
    canvas.restoreAll();
    impl.text_clips = std::move(level.parent_text_clips);
    impl.text_clip_base = level.parent_text_clip_base;
    impl.save_floor = level.parent_save_floor;
    level.isolated = false;
    impl.group_depth = impl.group_depth - 1U;
    // Back on the parent: its clip as the group began, then the composite.
    restore();
    SkCanvas* const parent = impl.canvas();
    if (parent == nullptr) {
        return;
    }
    if (level.turned) {
        Impl::composite_turned_group(*parent, level);
        return;
    }
    const std::optional<SkPixmap> peeked = (*level.surface).peekPixels();
    if (!peeked) {
        return;
    }
    const SkPixmap& pixmap = *peeked;
    const std::size_t width = static_cast<std::size_t>(level.device.width());
    const std::size_t height = static_cast<std::size_t>(level.device.height());
    const std::size_t length = (height - 1U) * pixmap.rowBytes() + width * 4U;
    if (level.effect) {
        // The effect stage, in place on the group's image, before the
        // composite; a refusal composites the image as drawn.
        const std::span<std::uint8_t> writable(static_cast<std::uint8_t*>(pixmap.writable_addr()), length);
        const detail::GroupEffectImage image{.pixels = writable, .width = static_cast<std::uint32_t>(width),
                                             .height = static_cast<std::uint32_t>(height),
                                             .row_bytes = pixmap.rowBytes()};
        const detail::GroupEffectPlacement placement{.bounds_left = level.effect_left,
                                                     .bounds_top = level.effect_top,
                                                     .bounds_size = level.effect_size,
                                                     .scale = DeviceScale{level.effect_scale},
                                                     .device_bounds = level.effect_device};
        const detail::GroupEffectStatus status =
            detail::apply_group_effect(level.effect, image, placement, impl.effect_work);
        if (status == detail::GroupEffectStatus::refused) {
            impl.group_refusals = impl.group_refusals + 1U;
        }
        level.effect.reset();
    }
    const std::span<const std::uint8_t> bytes(static_cast<const std::uint8_t*>(pixmap.addr()), length);
    const detail::PartRasterSource source{.pixels = bytes, .width = static_cast<std::uint32_t>(width),
                                          .height = static_cast<std::uint32_t>(height),
                                          .row_bytes = pixmap.rowBytes(), .left = level.device.left(),
                                          .top = level.device.top(),
                                          .blend = detail::part_composite_blend(level.composite)};
    static_cast<void>(impl.composite_source(*parent, source, level.opacity));
}

std::uint64_t SkiaRaster::group_refusals() const noexcept {
    return (*impl_).group_refusals;
}

std::uint64_t SkiaRaster::group_surface_bytes() const noexcept {
    const std::uint64_t bytes = (*impl_).group_surface_bytes();
    return bytes;
}

std::uint64_t SkiaRaster::clip_rasterizations() const noexcept {
    return (*impl_).clip_rasterizations;
}

void SkiaRaster::Impl::composite_turned_group(SkCanvas& parent, const GroupLevel& level) {
    const std::optional<SkPixmap> peeked = (*level.surface).peekPixels();
    if (!peeked) {
        return;
    }
    const SkPixmap& pixmap = *peeked;
    const SkImageInfo info = SkImageInfo::Make(level.device.width(), level.device.height(), kBGRA_8888_SkColorType,
                                               kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    const SkPixmap shown(info, pixmap.addr(), pixmap.rowBytes());
    // Borrowed for this call only: the level keeps its surface, and the
    // image does not outlive the draw.
    const sk_sp<SkImage> image = SkImages::RasterFromPixmap(shown, nullptr, nullptr);
    if (!image) {
        return;
    }
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(level.opacity, 0.0, 1.0)));
    paint.setBlendMode(group_blend_mode(level.composite));
    // The parent's matrix is the one the group began under: its bounds clip
    // in those coordinates, then the image goes on its device pixels.
    parent.save();
    parent.clipRect(to_sk_rect(level.bounds), SkClipOp::kIntersect, false);
    parent.resetMatrix();
    parent.drawImage(image, static_cast<SkScalar>(level.device.left()), static_cast<SkScalar>(level.device.top()),
                     SkSamplingOptions{}, &paint);
    parent.restore();
}

bool SkiaRaster::Impl::composites_refused(const SkCanvas& target) noexcept {
    const TextClipState* const state = current_text_clip(target);
    const bool refused = state != nullptr && ((*state).path_clipped || (*state).transformed);
    return refused;
}

void SkiaRaster::begin_transform(const PaintTransformGroup& group) {
    Impl& impl = *impl_;
    save();
    const bool refused = impl.refused_transforms_open > 0U ||
                         impl.transform_depth >= maximum_paint_transform_depth ||
                         !valid_paint_transform(group.transform);
    if (refused) {
        clip_rect(Rect{});
        impl.refused_transforms_open = impl.refused_transforms_open + 1U;
        impl.transform_refusals = impl.transform_refusals + 1U;
        return;
    }
    impl.transform_depth = impl.transform_depth + 1U;
    const PaintTransform& map = group.transform;
    if (paint_transform_is_translation(map)) {
        // Every fast path keeps working under a translation.
        translate(Point{map.dx, map.dy});
        clip_rect(group.bounds);
        return;
    }
    SkCanvas* const canvas = impl.canvas();
    if (canvas == nullptr) {
        return;
    }
    // MakeAll takes the rows: x' = xx * x + xy * y + dx, y' = yx * x + yy * y + dy.
    const SkMatrix matrix = SkMatrix::MakeAll(static_cast<SkScalar>(map.xx), static_cast<SkScalar>(map.xy),
                                              static_cast<SkScalar>(map.dx), static_cast<SkScalar>(map.yx),
                                              static_cast<SkScalar>(map.yy), static_cast<SkScalar>(map.dy), 0.0F,
                                              0.0F, 1.0F);
    (*canvas).concat(matrix);
    // Marked on the state the save above pushed, so end_transform's restore
    // drops it; saves inside copy it.
    if (Impl::TextClipState* const state = impl.current_text_clip(*canvas)) {
        (*state).transformed = true;
    }
    clip_rect(group.bounds);
}

void SkiaRaster::end_transform() {
    Impl& impl = *impl_;
    if (impl.refused_transforms_open > 0U) {
        impl.refused_transforms_open = impl.refused_transforms_open - 1U;
        restore();
        return;
    }
    if (impl.transform_depth == 0U) {
        return;
    }
    impl.transform_depth = impl.transform_depth - 1U;
    restore();
}

std::uint64_t SkiaRaster::transform_refusals() const noexcept {
    return (*impl_).transform_refusals;
}

std::uint64_t SkiaRaster::transformed_resamples() const noexcept {
    return (*impl_).transformed_resamples;
}

bool SkiaRaster::prepare_commands(const FrameBatchItem& item, const double device_scale) {
    const bool chunk_item = item.kind == FrameBatchItemKind::chunk || item.kind == FrameBatchItemKind::window_chunk;
    if (!chunk_item || item.chunk == nullptr || !std::isfinite(device_scale) || !(device_scale > 0.0)) {
        return false;
    }
    Impl::Preparer& preparer = (*impl_).begin_preparing(device_scale);
    // The item alone, through Painter's own draw_frame: the calls a draw of
    // it makes, in order.
    FrameBatch batch{};
    batch.items = std::span<const FrameBatchItem>(&item, 1U);
    batch.scale = device_scale;
    static_cast<void>(preparer.draw_frame(batch));
    return true;
}

Painter& SkiaRaster::retained_preparer(const double device_scale) {
    Impl::Preparer& preparer = (*impl_).begin_preparing(device_scale);
    return preparer;
}

std::uint64_t SkiaRaster::retained_memo_misses() const noexcept {
    return (*impl_).retained_misses;
}

std::uint64_t SkiaRaster::clip_masks_built() const noexcept {
    const frame::FrameGenerator* const generator = (*impl_).frame_generator.get();
    const std::uint64_t own = generator == nullptr ? 0U : (*generator).clip_masks_built();
    return own + (*(*impl_).framebuffer_clip_masks).built.load(std::memory_order_relaxed);
}

std::uint64_t SkiaRaster::clip_masks_reused() const noexcept {
    const frame::FrameGenerator* const generator = (*impl_).frame_generator.get();
    const std::uint64_t own = generator == nullptr ? 0U : (*generator).clip_masks_reused();
    return own + (*(*impl_).framebuffer_clip_masks).reused.load(std::memory_order_relaxed);
}

SkiaRaster::Impl::PartImagePlan SkiaRaster::Impl::part_image_plan(const SkMatrix& matrix, const PartRaster& raster,
                                                                   const Rect destination) noexcept {
    PartImagePlan plan{};
    if (matrix.hasPerspective()) {
        return plan;
    }
    const double minimum_scale = skia_map_scale::minimum_map_scale(
        static_cast<double>(matrix.getScaleX()), static_cast<double>(matrix.getSkewX()),
        static_cast<double>(matrix.getSkewY()), static_cast<double>(matrix.getScaleY()));
    const skia_map_scale::ReducedExtent target_extent =
        skia_map_scale::reduced_part_extent(raster.extent(), Size{destination.width, destination.height}, minimum_scale);
    plan.reduced = target_extent.reduced;
    plan.extent = target_extent.extent;
    return plan;
}

namespace {

// A part raster's pixels as an image, borrowed: the caller keeps the raster
// alive while the image lives. A sliced raster's pixels are assembled for
// the image, which then owns them. Null for an empty or unreadable raster.
sk_sp<SkImage> borrowed_part_image(const PartRaster& shown) {
    const PartRasterPixels leased = shown.lease();
    if (leased.raster == nullptr) {
        return nullptr;
    }
    const PartRaster& raster = *leased.raster;
    const DeviceExtent extent = raster.extent();
    const BorrowedSpan<std::uint8_t> pixels = raster.pixels();
    if (extent.width == 0U || extent.height == 0U || pixels.empty()) {
        return nullptr;
    }
    const SkImageInfo info = SkImageInfo::Make(static_cast<std::int32_t>(extent.width),
                                               static_cast<std::int32_t>(extent.height), kBGRA_8888_SkColorType,
                                               kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    if (leased.assembled) {
        sk_sp<SkData> owned = SkData::MakeWithCopy(pixels.data(), pixels.size());
        sk_sp<SkImage> image = SkImages::RasterFromData(info, std::move(owned), raster.row_bytes());
        return image;
    }
    const SkPixmap borrowed(info, pixels.data(), raster.row_bytes());
    sk_sp<SkImage> image = SkImages::RasterFromPixmap(borrowed, nullptr, nullptr);
    return image;
}

} // namespace

void SkiaRaster::Impl::draw_part_image(SkCanvas& target, const PartRaster& raster, const Rect destination,
                                       const double opacity, const PartImageMemo* const kept) {
    // Rotation tier 1: reduced to the map's minimum scale first, so the
    // linear sampling through the map never minifies.
    const PartImagePlan plan = part_image_plan(target.getTotalMatrix(), raster, destination);
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    // The kept image is read, never written, here: one absent or made for
    // another raster, destination, opacity or extent means the image (and
    // its resampled copy) is made for this draw and dropped;
    // prepare_commands makes it.
    if (kept != nullptr &&
        part_image_memo_matches(*kept, raster, destination, opacity, plan.reduced, plan.extent)) {
        target.drawImageRect((*kept).image.get(), to_sk_rect(destination), SkSamplingOptions(SkFilterMode::kLinear),
                             &paint);
        return;
    }
    // Borrowed for this call only: the caller keeps the raster alive, and
    // the image does not outlive the draw.
    const sk_sp<SkImage> image = borrowed_part_image(raster);
    if (!image) {
        return;
    }
    sk_sp<SkImage> reduced{};
    if (plan.reduced) {
        reduced = resample_image_through_conv(*image, static_cast<std::int32_t>(plan.extent.width),
                                              static_cast<std::int32_t>(plan.extent.height));
        if (reduced) {
            transformed_resamples = transformed_resamples + 1U;
        }
    }
    const SkImage* const drawn = reduced ? reduced.get() : image.get();
    target.drawImageRect(drawn, to_sk_rect(destination), SkSamplingOptions(SkFilterMode::kLinear), &paint);
}

void SkiaRaster::Impl::prepare_part_image(const SkMatrix& matrix, const std::shared_ptr<const PartRaster>& raster,
                                          const Rect destination, const double opacity, RetainedDrawCache& cache) {
    if (!raster) {
        return;
    }
    const PartImagePlan plan = part_image_plan(matrix, *raster, destination);
    const PartImageMemo* const kept = part_image_memo(cache);
    if (kept != nullptr && part_image_memo_matches(*kept, *raster, destination, opacity, plan.reduced, plan.extent)) {
        return;
    }
    std::unique_ptr<PartImageMemo> made = std::make_unique<PartImageMemo>();
    (*made).raster = raster;
    (*made).destination = destination;
    (*made).opacity = opacity;
    (*made).reduced = plan.reduced;
    (*made).extent = plan.extent;
    sk_sp<SkImage> image = borrowed_part_image(*raster);
    if (!image) {
        return;
    }
    if (plan.reduced) {
        // As draw_part_image: a raster the resampler refuses is drawn as it
        // is, and so is kept as it is.
        sk_sp<SkImage> resampled = resample_image_through_conv(*image, static_cast<std::int32_t>(plan.extent.width),
                                                               static_cast<std::int32_t>(plan.extent.height));
        if (resampled) {
            transformed_resamples = transformed_resamples + 1U;
            image = std::move(resampled);
        }
    }
    (*made).image = std::move(image);
    const SkRect source = SkRect::MakeIWH((*(*made).image).width(), (*(*made).image).height());
    static_cast<void>((*made).prepared.prepare(*(*made).image, source, to_sk_rect(destination),
                                              SkSamplingOptions(SkFilterMode::kLinear),
                                              static_cast<float>(std::clamp(opacity, 0.0, 1.0)), false, false));
    cache.memo = std::move(made);
}

void SkiaRaster::draw_part_raster(const std::shared_ptr<const PartRaster>& raster, const Point origin,
                                  const double opacity) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !raster) {
        return;
    }
    if ((*impl_).composites_refused(*canvas)) {
        const double scale = (*raster).scale().value;
        if (!(scale > 0.0)) {
            return;
        }
        const DeviceExtent extent = (*raster).extent();
        const Rect destination{origin.x, origin.y, static_cast<double>(extent.width) / scale,
                               static_cast<double>(extent.height) / scale};
        (*impl_).draw_part_image(*canvas, *raster, destination, opacity, nullptr);
        return;
    }
    static_cast<void>((*impl_).composite_part(*canvas, *raster, origin, opacity));
}

void SkiaRaster::draw_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster, const Rect destination,
                                         const double opacity) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !raster) {
        return;
    }
    if ((*impl_).composites_refused(*canvas)) {
        (*impl_).draw_part_image(*canvas, *raster, destination, opacity, nullptr);
        return;
    }
    static_cast<void>((*impl_).composite_part_scaled(*canvas, *raster, destination, opacity));
}

// The destination draw_part_raster gives a raster drawn as an image: its
// extent in logical units at its own scale, from `origin`; empty for a
// raster of no positive scale.
namespace {

[[nodiscard]] Rect part_raster_destination(const PartRaster& raster, const Point origin) noexcept {
    const double scale = raster.scale().value;
    if (!(scale > 0.0)) {
        return Rect{};
    }
    const DeviceExtent extent = raster.extent();
    const Rect destination{origin.x, origin.y, static_cast<double>(extent.width) / scale,
                           static_cast<double>(extent.height) / scale};
    return destination;
}

} // namespace

void SkiaRaster::draw_retained_part_raster(const std::shared_ptr<const PartRaster>& raster, const Point origin,
                                           const double opacity, const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !raster) {
        return;
    }
    if (!(*impl_).composites_refused(*canvas)) {
        static_cast<void>((*impl_).composite_part(*canvas, *raster, origin, opacity));
        return;
    }
    if (!((*raster).scale().value > 0.0)) {
        return;
    }
    const PartImageMemo* const memo = cache ? part_image_memo(*cache) : nullptr;
    if (cache && memo == nullptr) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
    }
    (*impl_).draw_part_image(*canvas, *raster, part_raster_destination(*raster, origin), opacity, memo);
}

void SkiaRaster::draw_retained_part_raster_scaled(const std::shared_ptr<const PartRaster>& raster,
                                                  const Rect destination, const double opacity,
                                                  const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !raster) {
        return;
    }
    if (!(*impl_).composites_refused(*canvas)) {
        static_cast<void>((*impl_).composite_part_scaled(*canvas, *raster, destination, opacity));
        return;
    }
    const PartImageMemo* const memo = cache ? part_image_memo(*cache) : nullptr;
    if (cache && memo == nullptr) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
    }
    (*impl_).draw_part_image(*canvas, *raster, destination, opacity, memo);
}

void SkiaRaster::draw_surface_material(const Rect bounds, const SurfaceMaterial& authored) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr) {
        return;
    }
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    const bool uniform = matrix.isScaleTranslate() && matrix.getScaleX() == matrix.getScaleY();
    // Where the composites give way, composite_part refuses any raster
    // (shared_composite), so a bake could only be made and dropped before
    // the layers are painted: they are painted at once, the same pixels.
    if (!uniform || detail::material_painting(authored) == detail::MaterialPainting::layers ||
        (*impl_).composites_refused(*canvas)) {
        detail::paint_material_layers(*this, bounds, authored);
        return;
    }
    const std::optional<SurfaceMaterial> stripped = detail::material_as_painted(authored);
    const SurfaceMaterial& material = stripped ? *stripped : authored;
    const double outset = detail::material_raster_outset(material);
    const DeviceScale scale{static_cast<double>(matrix.getScaleX())};
    const std::shared_ptr<const PartRaster> raster =
        detail::bake_material_raster(material, Size{bounds.width, bounds.height}, scale, outset);
    const Point origin{bounds.x - outset, bounds.y - outset};
    if (raster && (*impl_).composite_part(*canvas, *raster, origin, 1.0)) {
        return;
    }
    detail::paint_material_layers(*this, bounds, authored);
}

void SkiaRaster::draw_baked_surface_material(const Rect bounds, const std::shared_ptr<const SurfaceMaterial>& material,
                                             const std::shared_ptr<const PartRaster>& raster, const double outset) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !material) {
        return;
    }
    const Point origin{bounds.x - outset, bounds.y - outset};
    if (raster && (*impl_).composite_part(*canvas, *raster, origin, 1.0)) {
        return;
    }
    draw_surface_material(bounds, *material);
}

void SkiaRaster::draw_retained_baked_surface_material(const Rect bounds,
                                                      const std::shared_ptr<const SurfaceMaterial>& material,
                                                      const std::shared_ptr<const PartRaster>& raster,
                                                      const double outset,
                                                      const std::shared_ptr<RetainedDrawCache>& cache) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || !material) {
        return;
    }
    const Point origin{bounds.x - outset, bounds.y - outset};
    if (raster && (*impl_).composite_part(*canvas, *raster, origin, 1.0)) {
        return;
    }
    // From here as draw_surface_material: the layers where it paints them,
    // else its bake, kept or made.
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    const bool uniform = matrix.isScaleTranslate() && matrix.getScaleX() == matrix.getScaleY();
    if (!cache || !uniform || detail::material_painting(*material) == detail::MaterialPainting::layers) {
        draw_surface_material(bounds, *material);
        return;
    }
    // Under a scaling transform group the composites give way: the bake the
    // settle made for this scale is drawn in their place, on the device
    // pixel nearest its origin, as the frame route blits it; the layers are
    // never painted again where a bake is kept.
    if ((*impl_).composites_refused(*canvas)) {
        const MaterialBakeMemo* const kept = material_bake_memo(*cache);
        const bool usable = kept != nullptr && (*kept).raster &&
                            material_bake_memo_matches(*kept, *material, Size{bounds.width, bounds.height},
                                                       static_cast<double>(matrix.getScaleX())) &&
                            (*(*kept).raster).scale().value == (*kept).scale;
        const sk_sp<SkImage> image = usable ? borrowed_part_image(*(*kept).raster) : nullptr;
        if (!image) {
            draw_surface_material(bounds, *material);
            return;
        }
        const SkPoint device = matrix.mapPoint(SkPoint::Make(static_cast<SkScalar>(bounds.x - (*kept).outset),
                                                             static_cast<SkScalar>(bounds.y - (*kept).outset)));
        (*canvas).save();
        (*canvas).resetMatrix();
        (*canvas).drawImage(image,
                            static_cast<SkScalar>(stxlib::round_to_i64_saturated(static_cast<double>(device.x()))),
                            static_cast<SkScalar>(stxlib::round_to_i64_saturated(static_cast<double>(device.y()))));
        (*canvas).restore();
        return;
    }
    // The memo is read, never written, here: one absent or made for another
    // material, box or scale draws as draw_surface_material (the material
    // baked for this draw and dropped); prepare_commands makes it.
    const MaterialBakeMemo* const memo = material_bake_memo(*cache);
    if (memo == nullptr || !material_bake_memo_matches(*memo, *material, Size{bounds.width, bounds.height},
                                                       static_cast<double>(matrix.getScaleX()))) {
        (*impl_).retained_misses = (*impl_).retained_misses + 1U;
        draw_surface_material(bounds, *material);
        return;
    }
    const Point baked_origin{bounds.x - (*memo).outset, bounds.y - (*memo).outset};
    if ((*memo).raster && (*impl_).composite_part(*canvas, *(*memo).raster, baked_origin, 1.0)) {
        return;
    }
    detail::paint_material_layers(*this, bounds, *material);
}

void SkiaRaster::Impl::prepare_material_bake(const SkMatrix& matrix, const Rect bounds,
                                             const std::shared_ptr<const SurfaceMaterial>& material,
                                             RetainedDrawCache& cache) {
    if (!material) {
        return;
    }
    const bool uniform = matrix.isScaleTranslate() && matrix.getScaleX() == matrix.getScaleY();
    if (!uniform || detail::material_painting(*material) == detail::MaterialPainting::layers) {
        return;
    }
    const Size box{bounds.width, bounds.height};
    const double bake_scale = static_cast<double>(matrix.getScaleX());
    const MaterialBakeMemo* const kept = material_bake_memo(cache);
    if (kept != nullptr && material_bake_memo_matches(*kept, *material, box, bake_scale)) {
        return;
    }
    std::unique_ptr<MaterialBakeMemo> made = std::make_unique<MaterialBakeMemo>();
    (*made).material = material;
    (*made).box = box;
    (*made).scale = bake_scale;
    // A kept bake of an equal material (a new recording's copy) serves as
    // it is: the bake is a function of the material's value, the box and
    // the scale.
    if (kept != nullptr && (*kept).box == box && (*kept).scale == bake_scale && *(*kept).material == *material) {
        (*made).outset = (*kept).outset;
        (*made).raster = (*kept).raster;
        cache.memo = std::move(made);
        return;
    }
    const std::optional<SurfaceMaterial> stripped = detail::material_as_painted(*material);
    const SurfaceMaterial& painted = stripped ? *stripped : *material;
    (*made).outset = detail::material_raster_outset(painted);
    (*made).raster = detail::bake_material_raster(painted, box, DeviceScale{bake_scale}, (*made).outset);
    cache.memo = std::move(made);
}

void SkiaRaster::draw_live_surface(const std::shared_ptr<LiveSurface> surface,
                                   const Rect destination, const double opacity) {
    if (!surface) {
        return;
    }
    const LiveSurfaceFrame frame = (*surface).acquire_latest();
    if (!draw_live_surface_frame(frame, destination, opacity)) {
        return;
    }
    // Reported shown when this paint is presented (SurfaceRoot::
    // notify_presented): a frame that reaches the screen only through its
    // control's paint is a presented frame for its producer's pacer too.
    for (const PaintedLiveFrame& drawn : painted_live_frames_) {
        if (drawn.surface == surface && drawn.generation == frame.generation()) {
            return;
        }
    }
    painted_live_frames_.push_back(PaintedLiveFrame{surface, frame.generation()});
}

void SkiaRaster::take_painted_live_frames(std::vector<PaintedLiveFrame>& drawn) {
    drawn.insert(drawn.end(), painted_live_frames_.begin(), painted_live_frames_.end());
    painted_live_frames_.clear();
}

ImageDrawOpacity SkiaRaster::image_draw_opacity(const ImageId image) const noexcept {
    ImageDrawOpacity known{};
    const Impl::ImageMap::const_iterator found = (*impl_).images.find(image.value);
    if (found == (*impl_).images.end()) {
        return known;
    }
    known.pixels_opaque = (*found).second.pixels_opaque;
    known.drawn_as_copy = (*found).second.drawn_as_copy;
    return known;
}

Rect SkiaRaster::live_surface_cover(const std::shared_ptr<LiveSurface>& surface, const Rect destination,
                                   const double opacity) {
    const Rect nothing{};
    SkCanvas* const canvas = (*impl_).canvas();
    if (!surface || canvas == nullptr || destination.empty() || !destination.finite() ||
        !(opacity >= 1.0) || fail_next_live_image_) {
        return nothing;
    }
    const LiveSurfaceFrame frame = (*surface).acquire_latest();
    if (!frame || !frame.opaque() || frame.width() == 0U || frame.height() == 0U ||
        frame.pixel_format() != LiveSurfacePixelFormat::bgra32_premultiplied_srgb ||
        frame.row_bytes() < static_cast<std::uint64_t>(frame.width()) * 4U || frame.pixels().empty()) {
        return nothing;
    }
    // Rectangle clips are hard-edged (clip_rect); a rounded clip blends its
    // edge pixels with what lies beneath, and a path clip hides some of the
    // rectangle. Untracked clips are refused too.
    const Impl::TextClipState* const clip = (*impl_).current_text_clip(*canvas);
    if (clip == nullptr || (*clip).rounded || (*clip).mask || (*clip).path_clipped) {
        return nothing;
    }
    const SkMatrix matrix = (*canvas).getTotalMatrix();
    if (!matrix.isScaleTranslate() || !(matrix.getScaleX() > 0.0F) || !(matrix.getScaleY() > 0.0F)) {
        return nothing;
    }
    const double scale_x = matrix.getScaleX();
    const double scale_y = matrix.getScaleY();
    const double translate_x = matrix.getTranslateX();
    const double translate_y = matrix.getTranslateY();
    // Whole device pixels inside the destination: a hard-edged draw writes
    // every pixel whose centre lies inside, so at least these.
    const double left = std::ceil(destination.x * scale_x + translate_x);
    const double top = std::ceil(destination.y * scale_y + translate_y);
    const double right = std::floor((destination.x + destination.width) * scale_x + translate_x);
    const double bottom = std::floor((destination.y + destination.height) * scale_y + translate_y);
    if (!(right > left) || !(bottom > top)) {
        return nothing;
    }
    const Rect cover{(left - translate_x) / scale_x, (top - translate_y) / scale_y, (right - left) / scale_x,
                     (bottom - top) / scale_y};
    ++covers_promised_;
    return cover;
}

bool SkiaRaster::draw_live_surface_frame(const LiveSurfaceFrame& frame,
                                         const Rect destination, const double opacity) {
    SkCanvas* const canvas = (*impl_).canvas();
    if (canvas == nullptr || destination.empty() ||
        !destination.finite() || !std::isfinite(opacity) || opacity <= 0.0) {
        return false;
    }
    if (!frame || frame.width() == 0U || frame.height() == 0U ||
        frame.row_bytes() < static_cast<std::uint64_t>(frame.width()) * 4U ||
        frame.pixels().empty()) {
        return false;
    }
    const bool copy = frame.opaque() && opacity >= 1.0;
    const SkAlphaType alpha = copy ? kOpaque_SkAlphaType : kPremul_SkAlphaType;
    if (frame.pixel_format() != LiveSurfacePixelFormat::bgra32_premultiplied_srgb) {
        return false;
    }
    if (fail_next_live_image_) {
        fail_next_live_image_ = false;
        return false;
    }
    const SkImageInfo info = SkImageInfo::Make(
        static_cast<std::int32_t>(frame.width()), static_cast<std::int32_t>(frame.height()),
        kBGRA_8888_SkColorType, alpha,
        SkColorSpace::MakeSRGB());
    SkIRect device{};
    const bool pixel_exact = live_surface_device_rect(*canvas, destination, frame, device);
    if (copy && pixel_exact && (*canvas).isClipRect()) {
        // writePixels ignores both matrix and clip. The raster's isClipRect
        // admits only full-coverage rectangular clips; complex/AA clips must
        // go through drawImageRect so retained overlays and edges survive.
        SkIRect clipped = device;
        if (!clipped.intersect((*canvas).getDeviceClipBounds())) {
            return true;
        }
        const std::size_t source_y = static_cast<std::size_t>(clipped.top() - device.top());
        const std::size_t source_x = static_cast<std::size_t>(clipped.left() - device.left());
        const std::size_t stride = static_cast<std::size_t>(frame.row_bytes());
        const std::size_t offset = source_y * stride + source_x * 4U;
        // Alpha is promised 255, so it is also valid premultiplied storage.
        // Match the raster alpha type to retain Skia's byte-copy path.
        const SkImageInfo clipped_info = info.makeWH(clipped.width(), clipped.height());
        const SkImageInfo copy_info = clipped_info.makeAlphaType(kPremul_SkAlphaType);
        const bool written = (*canvas).writePixels(copy_info, frame.pixels().data() + offset,
                                                   stride, clipped.left(), clipped.top());
        return written;
    }
    // The frame's pixels are lent to the image for this draw only. borrowed is
    // declared first so the image is released before it; it stops the program if
    // anything (a cache, say) still holds the pixels when the draw returns.
    const SkBorrowedData borrowed(frame.pixels().data(), frame.pixels().size());
    sk_sp<SkImage> image = SkImages::RasterFromData(
        info, borrowed.data(), static_cast<size_t>(frame.row_bytes()));
    if (!image) {
        return false;
    }

    SkPaint paint{};
    if (copy) {
        paint.setBlendMode(SkBlendMode::kSrc);
    }
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    paint.setAntiAlias(false);
    (*canvas).drawImageRect(
        image.get(),
        SkRect::MakeWH(static_cast<SkScalar>(frame.width()),
                       static_cast<SkScalar>(frame.height())),
        to_sk_rect(destination),
        SkSamplingOptions(copy && pixel_exact ? SkFilterMode::kNearest : SkFilterMode::kLinear), &paint,
        SkCanvas::kStrict_SrcRectConstraint);
    return true;
}

void SkiaRaster::draw_image_region(ImageId image, Rect source,
                                   Rect destination, double opacity) {
    draw_image_region_sampled(image, source, destination,
                              ImageSampling::linear, opacity);
}

void SkiaRaster::draw_image_region_sampled(
    ImageId image, Rect source, Rect destination, ImageSampling sampling,
    double opacity) {
    const Impl::ImageMap::const_iterator found = (*impl_).images.find(image.value);
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || found == (*impl_).images.end() || source.empty() ||
        destination.empty() || !source.finite() || !destination.finite() ||
        !std::isfinite(opacity) || opacity <= 0.0) {
        return;
    }
    const Rect image_bounds{
        0.0, 0.0,
        static_cast<double>((*(*found).second.image).width()),
        static_cast<double>((*(*found).second.image).height())};
    if (!image_bounds.contains(source)) {
        return;
    }
    // Linear from whole source pixels, not shrunk: the frame kernels' image
    // painter, as draw_image is drawn, reading the region's pixels alone
    // (FrameKernelInput::image_region) and filling the destination as an
    // aliased rectangle. The painter gives way where it cannot take it (a
    // region shrunk, a turning map, nested shaped clips) and Skia draws it.
    const bool whole_pixels = whole_pixel(source.x) && whole_pixel(source.y) && whole_pixel(source.right()) &&
                              whole_pixel(source.bottom());
    if (sampling == ImageSampling::linear && whole_pixels) {
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::pixels_other, Color{});
        input.pixel_source = detail::PixelSource::image;
        input.image = image;
        input.image_region = frame::FramePixelRect{static_cast<std::int64_t>(source.x), static_cast<std::int64_t>(source.y),
                                                   static_cast<std::int64_t>(source.right()),
                                                   static_cast<std::int64_t>(source.bottom())};
        input.rect = destination;
        input.opacity = stx_skia::blit::opacity_byte(opacity);
        if ((*impl_).kernel_draw(*canvas, input, outset_rect(destination, 1.0))) {
            return;
        }
    }
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    // Sampling filters pixels; rectangle coverage must stay hard-edged.
    // Coverage AA attenuates a tile edge even through a disjoint hard clip
    // when its one-pixel sampling gutter is subpixel after minification.
    paint.setAntiAlias(false);
    (*canvas).drawImageRect((*found).second.image.get(), to_sk_rect(source),
                          to_sk_rect(destination),
                          SkSamplingOptions(sampling == ImageSampling::nearest
                              ? SkFilterMode::kNearest : SkFilterMode::kLinear),
                          &paint,
                          SkCanvas::kStrict_SrcRectConstraint);
}

void SkiaRaster::draw_image_projected(ImageId image, Rect source, const PaintQuad& corners, double opacity) {
    const Impl::ImageMap::const_iterator found = (*impl_).images.find(image.value);
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || found == (*impl_).images.end() || source.empty() || !source.finite() ||
        !valid_paint_quad(corners) || !std::isfinite(opacity) || opacity <= 0.0) {
        return;
    }
    const Rect image_bounds{0.0, 0.0, static_cast<double>((*(*found).second.image).width()),
                            static_cast<double>((*(*found).second.image).height())};
    if (!image_bounds.contains(source)) {
        return;
    }
    // The region drawn at its own pixel size from the origin, then taken
    // to the quad: the map between the two sets of four corners.
    const std::array<SkPoint, 4U> from{
        SkPoint::Make(0.0F, 0.0F), SkPoint::Make(static_cast<SkScalar>(source.width), 0.0F),
        SkPoint::Make(static_cast<SkScalar>(source.width), static_cast<SkScalar>(source.height)),
        SkPoint::Make(0.0F, static_cast<SkScalar>(source.height))};
    const std::array<SkPoint, 4U> to{
        SkPoint::Make(static_cast<SkScalar>(corners.top_left.x), static_cast<SkScalar>(corners.top_left.y)),
        SkPoint::Make(static_cast<SkScalar>(corners.top_right.x), static_cast<SkScalar>(corners.top_right.y)),
        SkPoint::Make(static_cast<SkScalar>(corners.bottom_right.x), static_cast<SkScalar>(corners.bottom_right.y)),
        SkPoint::Make(static_cast<SkScalar>(corners.bottom_left.x), static_cast<SkScalar>(corners.bottom_left.y))};
    SkMatrix projection{};
    if (!projection.setPolyToPoly(SkSpan<const SkPoint>(from.data(), from.size()),
                                  SkSpan<const SkPoint>(to.data(), to.size()))) {
        return;
    }
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    // A turned picture's edges cross device pixels at any angle: covered
    // with antialiasing, unlike the axis-aligned region draw.
    paint.setAntiAlias(true);
    (*canvas).save();
    (*canvas).concat(projection);
    (*canvas).drawImageRect((*found).second.image.get(), to_sk_rect(source),
                            SkRect::MakeWH(static_cast<SkScalar>(source.width), static_cast<SkScalar>(source.height)),
                            SkSamplingOptions(SkFilterMode::kLinear), &paint, SkCanvas::kStrict_SrcRectConstraint);
    (*canvas).restore();
}

// fill_image_pattern where a tile spans whole device pixels and starts on
// one, under a scale and translation: the tile is resampled once to device
// resolution (linear, wrapping, as the direct draw samples it) and repeated
// without further sampling. Each device pixel then takes the value the
// direct draw would compute there, rounded to a byte before blending rather
// than after (at most one level apart where the pattern is translucent;
// equal where it is opaque, up to the float rounding of sample positions).
// An opaque tile at full opacity under a hard rectangular clip is then
// copied row by row (copy_opaque_tile) rather than shaded. Resampling a
// 128-pixel felt at device scale 2 for every pixel of a 2560 x 1294 canvas
// cost some 230 ms a frame on the Windows test machine (gui_forms_tests
// benchmarks/canvas_pan_benchmark.cpp); the kept tile costs one 256 x 256
// resample.
// False when the conditions do not hold; the caller draws directly.
namespace {

// Whether every pixel of a premultiplied BGRA pixmap has alpha 255.
bool every_pixel_opaque(const SkPixmap& pixels) {
    for (std::int32_t y = 0; y < pixels.height(); ++y) {
        const std::uint8_t* row = static_cast<const std::uint8_t*>(pixels.addr(0, y));
        for (std::int32_t x = 0; x < pixels.width(); ++x) {
            if (row[static_cast<std::size_t>(x) * 4U + 3U] != 255U) {
                return false;
            }
        }
    }
    return true;
}

// Repeats an opaque device tile, whose pixel (0, 0) lies at device
// (origin_x, origin_y), over `target` (device pixels, inside `pixels`) by
// copying rows: what a source-over draw of an opaque tile without sampling
// writes, byte for byte, without a shader per pixel.
void copy_opaque_tile(const SkPixmap& pixels, const SkPixmap& tile, const std::int64_t origin_x,
                      const std::int64_t origin_y, const SkIRect target) {
    const std::int64_t tile_width = tile.width();
    const std::int64_t tile_height = tile.height();
    const std::int64_t first_column = ((target.left() - origin_x) % tile_width + tile_width) % tile_width;
    for (std::int32_t y = target.top(); y < target.bottom(); ++y) {
        const std::int64_t tile_row = ((y - origin_y) % tile_height + tile_height) % tile_height;
        const std::byte* source = static_cast<const std::byte*>(tile.addr(0, static_cast<std::int32_t>(tile_row)));
        std::byte* written = static_cast<std::byte*>(pixels.writable_addr(target.left(), y));
        std::int64_t remaining = target.width();
        std::int64_t column = first_column;
        while (remaining > 0) {
            const std::int64_t run = std::min(remaining, tile_width - column);
            std::memcpy(written, source + column * 4, static_cast<std::size_t>(run) * 4U);
            written += run * 4;
            remaining -= run;
            column = 0;
        }
    }
}

bool fill_device_pattern(SkCanvas& canvas, const SkImage& image, sk_sp<SkImage>& device_tile,
                         bool& device_tile_opaque, const Rect destination, const Size logical_tile_size,
                         const double opacity) {
    const SkMatrix matrix = canvas.getTotalMatrix();
    if (!matrix.isScaleTranslate() || !(matrix.getScaleX() > 0.0F) || !(matrix.getScaleY() > 0.0F)) {
        return false;
    }
    const double tile_width = logical_tile_size.width * matrix.getScaleX();
    const double tile_height = logical_tile_size.height * matrix.getScaleY();
    const double origin_x = destination.x * matrix.getScaleX() + matrix.getTranslateX();
    const double origin_y = destination.y * matrix.getScaleY() + matrix.getTranslateY();
    // A kept tile larger than this (4 MB) is not worth its memory.
    constexpr double largest_device_tile = 1024.0;
    if (tile_width != std::round(tile_width) || tile_height != std::round(tile_height) ||
        origin_x != std::round(origin_x) || origin_y != std::round(origin_y) || !(tile_width >= 1.0) ||
        !(tile_height >= 1.0) || !(tile_width <= largest_device_tile) || !(tile_height <= largest_device_tile) ||
        !(std::abs(origin_x) <= 1.0e9) || !(std::abs(origin_y) <= 1.0e9)) {
        return false;
    }
    const std::int32_t width = static_cast<std::int32_t>(tile_width);
    const std::int32_t height = static_cast<std::int32_t>(tile_height);
    const bool current = device_tile && (*device_tile).width() == width && (*device_tile).height() == height;
    if (!current) {
        const SkImageInfo info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType, kPremul_SkAlphaType,
                                                   SkColorSpace::MakeSRGB());
        sk_sp<SkSurface> tile = SkSurfaces::Raster(info);
        if (!tile) {
            return false;
        }
        const SkMatrix resample = SkMatrix::Scale(
            static_cast<SkScalar>(tile_width / image.width()),
            static_cast<SkScalar>(tile_height / image.height()));
        SkPaint fill;
        fill.setAntiAlias(false);
        fill.setBlendMode(SkBlendMode::kSrc);
        fill.setShader(image.makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
                                        SkSamplingOptions(SkFilterMode::kLinear), resample));
        (*(*tile).getCanvas()).drawRect(SkRect::MakeIWH(width, height), fill);
        device_tile = (*tile).makeImageSnapshot();
        if (!device_tile) {
            return false;
        }
        const std::optional<SkPixmap> kept = (*device_tile).peekPixels();
        device_tile_opaque = kept && every_pixel_opaque(*kept);
    }
    const SkRect device = matrix.mapRect(to_sk_rect(destination));
    // An opaque tile at full opacity under a hard rectangular clip is copied
    // (the non-antialiased rectangle covers the pixels its rounded edges
    // enclose, as Skia rounds them).
    if (device_tile_opaque && opacity >= 1.0 && canvas.isClipRect()) {
        const std::optional<SkPixmap> peeked = canvas.peekPixels();
        const std::optional<SkPixmap> tile_pixels = (*device_tile).peekPixels();
        if (peeked && tile_pixels && (*peeked).colorType() == kBGRA_8888_SkColorType) {
            SkIRect target = device.round();
            const bool inside = target.intersect(canvas.getDeviceClipBounds()) &&
                                target.intersect(SkIRect::MakeWH((*peeked).width(), (*peeked).height()));
            if (inside) {
                copy_opaque_tile(*peeked, *tile_pixels, static_cast<std::int64_t>(origin_x),
                                 static_cast<std::int64_t>(origin_y), target);
            }
            return true;
        }
    }
    const SkMatrix placement = SkMatrix::Translate(static_cast<SkScalar>(origin_x), static_cast<SkScalar>(origin_y));
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    paint.setAntiAlias(false);
    paint.setShader((*device_tile).makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
                                              SkSamplingOptions(SkFilterMode::kNearest), placement));
    canvas.save();
    canvas.resetMatrix();
    canvas.drawRect(device, paint);
    canvas.restore();
    return true;
}

} // namespace

void SkiaRaster::fill_image_pattern(
    ImageId image, Size source_pixel_size, Rect destination,
    Size logical_tile_size, ImagePatternWrap wrap, double opacity) {
    const Impl::ImageMap::iterator found = (*impl_).images.find(image.value);
    SkCanvas* canvas = (*impl_).canvas();
    const bool known_wrap = wrap == ImagePatternWrap::tile || wrap == ImagePatternWrap::mirror ||
                            wrap == ImagePatternWrap::clamp;
    if (canvas == nullptr || found == (*impl_).images.end() ||
        !known_wrap || destination.empty() ||
        !destination.finite() || !std::isfinite(source_pixel_size.width) ||
        !std::isfinite(source_pixel_size.height) ||
        !std::isfinite(logical_tile_size.width) ||
        !std::isfinite(logical_tile_size.height) ||
        source_pixel_size.width != (*(*found).second.image).width() ||
        source_pixel_size.height != (*(*found).second.image).height() ||
        logical_tile_size.width <= 0.0 || logical_tile_size.height <= 0.0 ||
        !std::isfinite(opacity) || opacity <= 0.0) {
        return;
    }
    // The frame kernels' image painter, as a batch's pattern item is drawn.
    {
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::pixels_other, Color{});
        input.pixel_source = detail::PixelSource::image;
        input.tiled = true;
        input.rect = destination;
        input.opacity = stx_skia::blit::opacity_byte(opacity);
        frame::frame_pattern_input(image, logical_tile_size, source_pixel_size, wrap, input);
        if (input.image.value != 0U && (*impl_).kernel_draw(*canvas, input, outset_rect(destination, 1.0))) {
            return;
        }
    }
    // The kept device tile repeats; a mirrored or clamped pattern is
    // sampled directly.
    if (!direct_patterns_ && wrap == ImagePatternWrap::tile &&
        fill_device_pattern(*canvas, *(*found).second.image, (*found).second.device_tile,
                            (*found).second.device_tile_opaque, destination, logical_tile_size, opacity)) {
        return;
    }
    const SkTileMode tiling = wrap == ImagePatternWrap::mirror  ? SkTileMode::kMirror
                              : wrap == ImagePatternWrap::clamp ? SkTileMode::kClamp
                                                                : SkTileMode::kRepeat;
    SkMatrix local;
    local.setScaleTranslate(
        static_cast<SkScalar>(logical_tile_size.width /
                              source_pixel_size.width),
        static_cast<SkScalar>(logical_tile_size.height /
                              source_pixel_size.height),
        static_cast<SkScalar>(destination.x),
        static_cast<SkScalar>(destination.y));
    SkPaint paint;
    paint.setAlphaf(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
    paint.setAntiAlias(false);
    paint.setShader((*(*found).second.image).makeShader(
        tiling, tiling, SkSamplingOptions(SkFilterMode::kLinear), local));
    (*canvas).drawRect(to_sk_rect(destination), paint);
}

namespace {

// A painter coordinate as Skia's float. A finite double past float's range
// has no float (converting it is undefined behaviour), so it is held at
// float's largest; the device admission (stx_skia's DevicePath, within
// device_coordinate_limit) then refuses the shape that reaches that far.
SkScalar to_sk_scalar(double value) noexcept {
    constexpr double largest = static_cast<double>(std::numeric_limits<float>::max());
    const double held = std::clamp(value, -largest, largest);
    return static_cast<SkScalar>(held);
}

SkPoint to_sk_point(Point point) noexcept {
    return SkPoint::Make(to_sk_scalar(point.x), to_sk_scalar(point.y));
}

bool finite_mark_point(Point point) noexcept {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

SkPaint::Join to_sk_join(StrokeJoin join) noexcept {
    switch (join) {
    case StrokeJoin::miter: return SkPaint::kMiter_Join;
    case StrokeJoin::round: return SkPaint::kRound_Join;
    case StrokeJoin::bevel: return SkPaint::kBevel_Join;
    }
    return SkPaint::kMiter_Join;
}

SkPaint::Cap to_sk_cap(StrokeCap cap) noexcept {
    switch (cap) {
    case StrokeCap::butt: return SkPaint::kButt_Cap;
    case StrokeCap::round: return SkPaint::kRound_Cap;
    case StrokeCap::square: return SkPaint::kSquare_Cap;
    }
    return SkPaint::kButt_Cap;
}

// Configures `paint` to stroke as `style` says (validated). False when
// stx_skia refuses the dash pattern; the call then draws nothing rather than
// a solid line.
bool configure_mark_stroke(SkPaint& paint, const StrokeStyle& style) {
    paint = make_paint(style.color);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<SkScalar>(style.width));
    paint.setStrokeJoin(to_sk_join(style.join));
    paint.setStrokeMiter(static_cast<SkScalar>(style.miter_limit));
    paint.setStrokeCap(to_sk_cap(style.cap));
    if (style.dash_count == 0U) {
        return true;
    }
    std::array<SkScalar, maximum_dash_intervals> intervals{};
    for (std::size_t index = 0U; index < style.dash_count; ++index) {
        intervals[index] = static_cast<SkScalar>(style.dashes[index]);
    }
    SkDashPathEffectResult made = SkDashPathEffect::Make(
        SkSpan<const SkScalar>(intervals.data(), style.dash_count), static_cast<SkScalar>(style.dash_phase));
    if (made.rejection != SkDashRejection::kNone) {
        return false;
    }
    paint.setPathEffect(std::move(made.effect));
    return true;
}

// The marker shape at the origin, built once per draw_markers call.
SkPath marker_path(const MarkerStyle& style) {
    SkPathBuilder builder;
    const double half = style.size * 0.5;
    if (style.shape == MarkerShape::circle) {
        builder.addOval(SkRect::MakeLTRB(static_cast<SkScalar>(-half), static_cast<SkScalar>(-half),
                                         static_cast<SkScalar>(half), static_cast<SkScalar>(half)));
        return builder.detach();
    }
    std::array<Point, maximum_marker_vertices> outline{};
    const std::size_t vertex_count = marker_outline(style.shape, Point{}, style.size, outline);
    if (vertex_count != 0U) {
        builder.moveTo(to_sk_point(outline[0]));
        for (std::size_t index = 1U; index < vertex_count; ++index) {
            builder.lineTo(to_sk_point(outline[index]));
        }
        builder.close();
        return builder.detach();
    }
    std::array<PaintSegment, maximum_marker_lines> lines{};
    const std::size_t line_count = marker_lines(style.shape, Point{}, style.size, lines);
    for (std::size_t index = 0U; index < line_count; ++index) {
        builder.moveTo(to_sk_point(lines[index].from));
        builder.lineTo(to_sk_point(lines[index].to));
    }
    return builder.detach();
}

bool marker_is_stroked(MarkerShape shape) noexcept {
    return shape == MarkerShape::cross || shape == MarkerShape::plus || shape == MarkerShape::asterisk;
}

// The point count a path builder reserves for a batch, held within int.
std::int32_t reserved_points(std::size_t count) noexcept {
    constexpr std::size_t limit = std::size_t{1} << 24U;
    const std::size_t bounded = std::min(count, limit);
    return static_cast<std::int32_t>(bounded);
}

} // namespace

void SkiaRaster::stroke_polyline(std::span<const Point> points, const StrokeStyle& style) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || points.size() < 2U || !valid_stroke_style(style)) {
        return;
    }
    for (const Point point : points) {
        if (std::isinf(point.x) || std::isinf(point.y)) {
            return;
        }
    }
    // Each run of finite points is one contour; a NaN starts the next. The
    // whole geometry is stroked, whatever the style's trim.
    {
        PaintPath& path = (*impl_).kernel_path;
        path.clear();
        bool running = false;
        for (const Point point : points) {
            if (!finite_mark_point(point)) {
                running = false;
                continue;
            }
            if (running) {
                path.line_to(point);
            } else {
                path.move_to(point);
            }
            running = true;
        }
        StrokeStyle whole = style;
        whole.trim = StrokeTrim{};
        frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::path_stroke, whole);
        const PaintPathView view = path.view();
        input.verbs = view.verbs;
        input.points = view.points;
        if ((*impl_).kernel_draw(*canvas, input, reach_of(finite_bounds(points), stroke_reach(style)))) {
            return;
        }
    }
    SkPaint paint;
    if (!configure_mark_stroke(paint, style)) {
        return;
    }
    SkPathBuilder builder;
    builder.incReserve(reserved_points(points.size()));
    bool in_run = false;
    for (const Point point : points) {
        if (!finite_mark_point(point)) {
            in_run = false;
            continue;
        }
        if (in_run) {
            builder.lineTo(to_sk_point(point));
        } else {
            builder.moveTo(to_sk_point(point));
        }
        in_run = true;
    }
    (*canvas).drawPath(builder.detach(), paint);
}

void SkiaRaster::fill_polygon(std::span<const Point> points, Color color, PolygonFillRule rule) {
    SkCanvas* canvas = (*impl_).canvas();
    const bool known_rule = rule == PolygonFillRule::nonzero || rule == PolygonFillRule::even_odd;
    if (canvas == nullptr || !known_rule || points.size() < 3U) {
        return;
    }
    for (const Point point : points) {
        if (!finite_mark_point(point)) {
            return;
        }
    }
    {
        PaintPath& path = (*impl_).kernel_path;
        path.clear();
        path.move_to(points[0]);
        for (std::size_t index = 1U; index < points.size(); ++index) {
            path.line_to(points[index]);
        }
        path.close();
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::path_fill, color);
        const PaintPathView view = path.view();
        input.verbs = view.verbs;
        input.points = view.points;
        input.fill_rule = rule;
        if ((*impl_).kernel_draw(*canvas, input, reach_of(finite_bounds(points), 1.0))) {
            return;
        }
    }
    SkPathBuilder builder(rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
    builder.incReserve(reserved_points(points.size()));
    builder.moveTo(to_sk_point(points[0]));
    for (std::size_t index = 1U; index < points.size(); ++index) {
        builder.lineTo(to_sk_point(points[index]));
    }
    builder.close();
    (*canvas).drawPath(builder.detach(), make_paint(color));
}

void SkiaRaster::fill_path(PaintPathView path, Color color, PolygonFillRule rule) {
    SkCanvas* canvas = (*impl_).canvas();
    const bool known_rule = rule == PolygonFillRule::nonzero || rule == PolygonFillRule::even_odd;
    if (canvas == nullptr || !known_rule || !valid_paint_path(path)) {
        return;
    }
    frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::path_fill, color);
    input.verbs = path.verbs;
    input.points = path.points;
    input.fill_rule = rule;
    if ((*impl_).kernel_draw(*canvas, input, reach_of(paint_path_bounds(path), 1.0))) {
        return;
    }
    const SkPathFillType fill = rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
    const SkPath built = skia_paint_path::built_path(path, fill);
    (*canvas).drawPath(built, make_paint(color));
}

void SkiaRaster::clip_path(PaintPathView path, PolygonFillRule rule) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr) {
        return;
    }
    const bool known_rule = rule == PolygonFillRule::nonzero || rule == PolygonFillRule::even_odd;
    if (!known_rule || !valid_paint_path(path)) {
        // Refused: nothing draws until the matching restore (painter.hpp).
        clip_rect(Rect{});
        return;
    }
    const SkPathFillType fill = rule == PolygonFillRule::even_odd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding;
    const SkPath built = skia_paint_path::built_path(path, fill);
    (*impl_).note_shaped_clip(*canvas, Impl::path_outline(path, rule));
    Impl::TextClipState* const state = (*impl_).current_text_clip(*canvas);
    if (state == nullptr) {
        (*canvas).clipPath(built, SkClipOp::kIntersect, true);
        (*impl_).clip_rasterizations = (*impl_).clip_rasterizations + 1U;
        return;
    }
    const SkRect device = (*canvas).getTotalMatrix().mapRect(built.getBounds());
    // The shared composites follow the path through its mask, whose bounds
    // limit them; the rectangle keeps only the clip_rect edges, so that its
    // fractional coverage is not applied twice. The path is rasterised
    // once: with no mask around it, the mask is the path's own coverage,
    // and Skia's draws clip by it too; inside another mask Skia follows the
    // path itself, as its clip already holds the enclosing one.
    const bool followable = !(*state).path_clipped && !(*state).transformed;
    const bool enclosed = static_cast<bool>((*state).mask);
    if (followable && (*impl_).make_clip_mask(*canvas, path, rule, device, *state)) {
        if (enclosed || !(*impl_).clip_skia_by_mask(*canvas, *(*state).mask)) {
            (*canvas).clipPath(built, SkClipOp::kIntersect, true);
            (*impl_).clip_rasterizations = (*impl_).clip_rasterizations + 1U;
        }
        return;
    }
    (*canvas).clipPath(built, SkClipOp::kIntersect, true);
    (*impl_).clip_rasterizations = (*impl_).clip_rasterizations + 1U;
    if (!(*state).rect.intersect(device)) {
        (*state).rect.setEmpty();
    }
    (*state).path_clipped = true;
}

bool SkiaRaster::Impl::clip_skia_by_mask(SkCanvas& target, const ClipMaskStore& mask) {
    const detail::ClipMaskBounds& bounds = mask.bounds;
    const std::size_t entries = static_cast<std::size_t>(bounds.width) * static_cast<std::size_t>(bounds.height);
    if (entries == 0U) {
        // Nothing of the path is within reach: nothing draws.
        target.clipRect(SkRect::MakeEmpty(), SkClipOp::kIntersect, false);
        return true;
    }
    constexpr double reach = static_cast<double>(std::numeric_limits<std::int32_t>::max() / 2);
    if (static_cast<double>(bounds.width) > reach || static_cast<double>(bounds.height) > reach ||
        !(std::fabs(static_cast<double>(bounds.left)) < reach) || !(std::fabs(static_cast<double>(bounds.top)) < reach)) {
        return false;
    }
    if (clip_alpha_scratch.size() < entries) {
        clip_alpha_scratch.resize(entries);
    }
    const std::uint16_t* const coverage = mask.data();
    // The scratch's storage, read once: the byte stores may alias this
    // object, so through the vector every entry would load it again.
    std::uint8_t* const alpha = clip_alpha_scratch.data();
    for (std::size_t at = 0U; at < entries; ++at) {
        const std::uint32_t covered = coverage[at];
        alpha[at] = static_cast<std::uint8_t>((covered * 255U + 128U) >> 8U);
    }
    const SkImageInfo info =
        SkImageInfo::MakeA8(static_cast<std::int32_t>(bounds.width), static_cast<std::int32_t>(bounds.height));
    const SkPixmap pixels(info, clip_alpha_scratch.data(), static_cast<std::size_t>(bounds.width));
    const sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(pixels);
    if (!image) {
        return false;
    }
    clip_skia_by_image(target, *image, static_cast<double>(bounds.left), static_cast<double>(bounds.top));
    return true;
}

void SkiaRaster::Impl::clip_skia_by_image(SkCanvas& target, const SkImage& image, const double left,
                                          const double top) {
    const SkMatrix matrix = target.getTotalMatrix();
    const SkScalar device_left = static_cast<SkScalar>(left);
    const SkScalar device_top = static_cast<SkScalar>(top);
    const SkMatrix placement = SkMatrix::Translate(device_left, device_top);
    target.resetMatrix();
    target.clipRect(SkRect::MakeXYWH(device_left, device_top, static_cast<SkScalar>(image.width()),
                                     static_cast<SkScalar>(image.height())),
                    SkClipOp::kIntersect, false);
    target.clipShader(image.makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(), &placement));
    target.setMatrix(matrix);
}

void SkiaRaster::clip_path_with_coverage(PaintPathView path, PolygonFillRule rule,
                                         const std::shared_ptr<const detail::ClipShapeCoverage>& coverage,
                                         const double picture_scale) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr) {
        return;
    }
    Point placed{};
    if (coverage && (*impl_).clip_by_coverage(*canvas, coverage, picture_scale, placed)) {
        // The outline at the coverage's whole pixel: a kernel draw under it
        // clips where the kept mask and the part rasters it holds land.
        (*impl_).note_shaped_clip(*canvas, Impl::path_outline(path, rule), &placed);
        return;
    }
    clip_path(path, rule);
}

sk_sp<SkImage> SkiaRaster::Impl::kept_clip_image(const std::shared_ptr<const detail::ClipShapeCoverage>& coverage) {
    const detail::ClipShapeCoverage* const key = coverage.get();
    std::size_t kept = 0U;
    sk_sp<SkImage> found;
    for (std::size_t at = 0U; at < kept_clip_images.size(); ++at) {
        KeptClipImage& entry = kept_clip_images[at];
        if (entry.source.expired()) {
            continue;
        }
        if (entry.key == key) {
            found = entry.image;
        }
        if (kept != at) {
            kept_clip_images[kept] = std::move(entry);
        }
        kept = kept + 1U;
    }
    kept_clip_images.resize(kept);
    if (found) {
        return found;
    }
    const detail::ClipShapeCoverage& made = *coverage;
    const SkImageInfo info =
        SkImageInfo::MakeA8(static_cast<std::int32_t>(made.width), static_cast<std::int32_t>(made.height));
    const SkPixmap pixels(info, made.alpha.data(), static_cast<std::size_t>(made.width));
    sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(pixels);
    if (!image) {
        return nullptr;
    }
    if (kept_clip_images.size() >= maximum_kept_clip_images) {
        kept_clip_images.erase(kept_clip_images.begin());
    }
    kept_clip_images.push_back(KeptClipImage{key, coverage, image});
    return image;
}

bool SkiaRaster::Impl::clip_by_coverage(SkCanvas& target,
                                        const std::shared_ptr<const detail::ClipShapeCoverage>& coverage,
                                        const double picture_scale, Point& placed) {
    const detail::ClipShapeCoverage& made = *coverage;
    const std::size_t entries = static_cast<std::size_t>(made.width) * static_cast<std::size_t>(made.height);
    if (entries == 0U || made.coverage.size() != entries || made.alpha.size() != entries) {
        return false;
    }
    if (made.width > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()) ||
        made.height > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        return false;
    }
    // The picture's device pixels land on the canvas's one for one: a scale
    // equal to the picture's, the translation taken to the nearest whole
    // pixel, as a part raster's origin is (composite_part), so the clip
    // lands where the rasters it holds land.
    const SkMatrix matrix = target.getTotalMatrix();
    if (!matrix.isScaleTranslate() || !std::isfinite(picture_scale) || !(picture_scale > 0.0)) {
        return false;
    }
    constexpr double tolerance = 1.0e-6;
    const double scale_x = static_cast<double>(matrix.getScaleX());
    const double scale_y = static_cast<double>(matrix.getScaleY());
    if (std::fabs(scale_x - picture_scale) > tolerance * picture_scale ||
        std::fabs(scale_y - picture_scale) > tolerance * picture_scale) {
        return false;
    }
    const double shift_x = static_cast<double>(matrix.getTranslateX());
    const double shift_y = static_cast<double>(matrix.getTranslateY());
    constexpr double reach = static_cast<double>(std::numeric_limits<std::int32_t>::max() / 2);
    if (!(std::fabs(shift_x) < reach) || !(std::fabs(shift_y) < reach)) {
        return false;
    }
    const double whole_x = static_cast<double>(stxlib::round_to_i64_saturated(shift_x));
    const double whole_y = static_cast<double>(stxlib::round_to_i64_saturated(shift_y));
    const double left = static_cast<double>(made.left) + whole_x;
    const double top = static_cast<double>(made.top) + whole_y;
    if (!(std::fabs(left) < reach) || !(std::fabs(top) < reach)) {
        return false;
    }
    // A clip inside another path clip multiplies their masks: as clip_path.
    TextClipState* const state = current_text_clip(target);
    if (state != nullptr && ((*state).mask || (*state).path_clipped || (*state).transformed)) {
        return false;
    }
    const sk_sp<SkImage> image = kept_clip_image(coverage);
    if (!image) {
        return false;
    }
    std::shared_ptr<ClipMaskStore> store;
    if (state != nullptr) {
        store = gui_forms::detail::make_library_shared<ClipMaskStore>();
        (*store).kept = coverage;
        (*store).bounds = detail::ClipMaskBounds{.left = static_cast<std::int64_t>(left),
                                                 .top = static_cast<std::int64_t>(top),
                                                 .width = made.width, .height = made.height};
    }
    // Skia's draws: the coverage's pixels as a clip shader in device space,
    // nothing past them.
    clip_skia_by_image(target, *image, left, top);
    // The composites follow the mask; the rectangle keeps only the
    // clip_rect edges, as clip_path leaves it.
    if (state != nullptr) {
        (*state).mask = store;
    }
    placed = Point{whole_x, whole_y};
    return true;
}

std::shared_ptr<SkiaRaster::Impl::ClipMaskStore> SkiaRaster::Impl::acquire_clip_mask() {
    for (const std::shared_ptr<ClipMaskStore>& store : clip_mask_pool) {
        // Only the pool holds it: no save level reads it any longer.
        if (store.use_count() == 1) {
            return store;
        }
    }
    clip_mask_pool.push_back(gui_forms::detail::make_library_shared<ClipMaskStore>());
    return clip_mask_pool.back();
}

namespace {

// The farthest a flattened chord of a clip path may lie from the curve, in
// device pixels: well inside the mask's 1/16-pixel rows.
constexpr double clip_mask_device_tolerance = 0.0625;
// The flattened storage a clip path starts with and the most it may grow to;
// a longer path is followed by Skia draws alone (path_clipped).
constexpr std::size_t initial_clip_path_points = 1024U;
constexpr std::size_t initial_clip_path_contours = 32U;
constexpr std::size_t maximum_clip_path_points = 1U << 22U;

} // namespace

bool SkiaRaster::Impl::make_clip_mask(const SkCanvas& target, const PaintPathView path, const PolygonFillRule rule,
                                      const SkRect& path_device, TextClipState& state) {
    const SkMatrix matrix = target.getTotalMatrix();
    if (matrix.hasPerspective()) {
        return false;
    }
    // x' = sx x + kx y + tx, y' = ky x + sy y + ty.
    const double sx = matrix.getScaleX();
    const double kx = matrix.getSkewX();
    const double tx = matrix.getTranslateX();
    const double ky = matrix.getSkewY();
    const double sy = matrix.getScaleY();
    const double ty = matrix.getTranslateY();
    // The longest a unit of content becomes on the device bounds the chord
    // error the device sees. The engine's hypotenuse has the same bits on
    // every host; the stretch decides how many points the flattened clip has.
    const double first_column = stxlib::math::hypot(sx, ky);
    const double second_column = stxlib::math::hypot(kx, sy);
    const double stretch = std::max(first_column, second_column);
    if (!(stretch > 0.0) || !std::isfinite(stretch)) {
        return false;
    }
    const double tolerance = clip_mask_device_tolerance / stretch;
    if (clip_path_points.size() < initial_clip_path_points) {
        clip_path_points.resize(initial_clip_path_points);
    }
    if (clip_path_contours.size() < initial_clip_path_contours) {
        clip_path_contours.resize(initial_clip_path_contours);
    }
    FlattenedPath flattened = flatten_paint_path(path, tolerance, clip_path_points, clip_path_contours);
    while (flattened.truncated && clip_path_points.size() < maximum_clip_path_points) {
        clip_path_points.resize(clip_path_points.size() * 2U);
        clip_path_contours.resize(clip_path_contours.size() * 2U);
        flattened = flatten_paint_path(path, tolerance, clip_path_points, clip_path_contours);
    }
    if (flattened.truncated || flattened.point_count == 0U) {
        return false;
    }
    for (std::size_t index = 0U; index < flattened.point_count; ++index) {
        const Point content = clip_path_points[index];
        const double device_x = sx * content.x + kx * content.y + tx;
        const double device_y = ky * content.x + sy * content.y + ty;
        clip_path_points[index] = Point{device_x, device_y};
    }
    // The mask's pixels: the recorded rectangle's, the path's and the
    // enclosing mask's, on the canvas.
    SkIRect reach = state.rect.roundOut();
    const bool within_path = reach.intersect(path_device.roundOut());
    const bool on_canvas = within_path && reach.intersect(SkIRect::MakeWH(target.imageInfo().width(),
                                                                          target.imageInfo().height()));
    bool within_mask = on_canvas;
    if (on_canvas && state.mask) {
        const detail::ClipMaskBounds& outer = (*state.mask).bounds;
        within_mask = reach.intersect(SkIRect::MakeXYWH(static_cast<std::int32_t>(outer.left), static_cast<std::int32_t>(outer.top),
                                                        static_cast<std::int32_t>(outer.width), static_cast<std::int32_t>(outer.height)));
    }
    detail::ClipMaskBounds bounds{};
    if (within_mask) {
        bounds = detail::ClipMaskBounds{.left = reach.left(), .top = reach.top(),
                                        .width = static_cast<std::uint32_t>(reach.width()),
                                        .height = static_cast<std::uint32_t>(reach.height())};
    }
    const std::shared_ptr<ClipMaskStore> store = acquire_clip_mask();
    const std::size_t entries = static_cast<std::size_t>(bounds.width) * static_cast<std::size_t>(bounds.height);
    if ((*store).coverage.size() < entries) {
        (*store).coverage.resize(entries);
    }
    const std::span<std::uint16_t> coverage((*store).coverage.data(), entries);
    const std::span<const Point> points(clip_path_points.data(), flattened.point_count);
    const std::span<const FlattenedContour> contours(clip_path_contours.data(), flattened.contour_count);
    clip_rasterizations = clip_rasterizations + 1U;
    const detail::ClipMaskStatus status =
        detail::rasterize_clip_mask(points, contours, rule, bounds, clip_mask_workspace, coverage);
    if (status != detail::ClipMaskStatus::success) {
        return false;
    }
    if (state.mask) {
        const ClipMaskStore& outer = *state.mask;
        const std::size_t outer_entries =
            static_cast<std::size_t>(outer.bounds.width) * static_cast<std::size_t>(outer.bounds.height);
        const std::span<const std::uint16_t> enclosing(outer.data(), outer_entries);
        if (!detail::intersect_clip_mask(outer.bounds, enclosing, bounds, coverage)) {
            return false;
        }
    }
    (*store).bounds = bounds;
    state.mask = store;
    return true;
}

// A trimmed stroke draws the sub-path trim_paint_path cuts in the core
// (into trimmed_stroke_, reused across calls), so it is the same sub-path
// every painter strokes.
void SkiaRaster::stroke_path(PaintPathView path, const StrokeStyle& style) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || !valid_stroke_style(style) || !valid_paint_path(path)) {
        return;
    }
    // The kernel cuts a trim as this call does (trim_paint_path).
    {
        frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::path_stroke, style);
        input.verbs = path.verbs;
        input.points = path.points;
        if ((*impl_).kernel_draw(*canvas, input, reach_of(paint_path_bounds(path), stroke_reach(style)))) {
            return;
        }
    }
    SkPaint paint;
    if (!configure_mark_stroke(paint, style)) {
        return;
    }
    PaintPathView drawn = path;
    if (!stroke_trim_keeps_whole(style.trim)) {
        const PaintPathTrimResult trimmed = trim_paint_path(path, style.trim, stroke_trim_tolerance, trimmed_stroke_);
        if (trimmed != PaintPathTrimResult::trimmed) {
            return;
        }
        drawn = trimmed_stroke_.view();
    }
    const SkPath built = skia_paint_path::built_path(drawn, SkPathFillType::kWinding);
    (*canvas).drawPath(built, paint);
}

void SkiaRaster::fill_band(std::span<const Point> upper, std::span<const Point> lower, Color color) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || upper.size() < 2U || upper.size() != lower.size()) {
        return;
    }
    for (std::size_t index = 0U; index < upper.size(); ++index) {
        if (!finite_mark_point(upper[index]) || !finite_mark_point(lower[index])) {
            return;
        }
    }
    {
        PaintPath& path = (*impl_).kernel_path;
        path.clear();
        path.move_to(upper[0]);
        for (std::size_t index = 1U; index < upper.size(); ++index) {
            path.line_to(upper[index]);
        }
        for (std::span<const Point>::reverse_iterator point = lower.rbegin(); point != lower.rend(); ++point) {
            path.line_to(*point);
        }
        path.close();
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::path_fill, color);
        const PaintPathView view = path.view();
        input.verbs = view.verbs;
        input.points = view.points;
        const Rect upper_bounds = finite_bounds(upper);
        const Rect lower_bounds = finite_bounds(lower);
        const double left = std::min(upper_bounds.x, lower_bounds.x);
        const double top = std::min(upper_bounds.y, lower_bounds.y);
        const Rect bounds{left, top, std::max(upper_bounds.right(), lower_bounds.right()) - left,
                          std::max(upper_bounds.bottom(), lower_bounds.bottom()) - top};
        if ((*impl_).kernel_draw(*canvas, input, reach_of(bounds, 1.0))) {
            return;
        }
    }
    SkPathBuilder builder(SkPathFillType::kWinding);
    builder.incReserve(reserved_points(upper.size() * 2U));
    builder.moveTo(to_sk_point(upper[0]));
    for (std::size_t index = 1U; index < upper.size(); ++index) {
        builder.lineTo(to_sk_point(upper[index]));
    }
    for (std::span<const Point>::reverse_iterator point = lower.rbegin(); point != lower.rend(); ++point) {
        builder.lineTo(to_sk_point(*point));
    }
    builder.close();
    (*canvas).drawPath(builder.detach(), make_paint(color));
}

void SkiaRaster::stroke_segments(std::span<const PaintSegment> segments, const StrokeStyle& style) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || segments.empty() || !valid_stroke_style(style)) {
        return;
    }
    // One contour per segment: caps end each, dashes start again on each.
    // The whole geometry is stroked, whatever the style's trim.
    {
        PaintPath& path = (*impl_).kernel_path;
        path.clear();
        bool any = false;
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;
        for (const PaintSegment segment : segments) {
            if (!finite_mark_point(segment.from) || !finite_mark_point(segment.to)) {
                continue;
            }
            path.move_to(segment.from);
            path.line_to(segment.to);
            const double low_x = std::min(segment.from.x, segment.to.x);
            const double low_y = std::min(segment.from.y, segment.to.y);
            const double high_x = std::max(segment.from.x, segment.to.x);
            const double high_y = std::max(segment.from.y, segment.to.y);
            left = any ? std::min(left, low_x) : low_x;
            top = any ? std::min(top, low_y) : low_y;
            right = any ? std::max(right, high_x) : high_x;
            bottom = any ? std::max(bottom, high_y) : high_y;
            any = true;
        }
        if (!any) {
            return;
        }
        StrokeStyle whole = style;
        whole.trim = StrokeTrim{};
        frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::path_stroke, whole);
        const PaintPathView view = path.view();
        input.verbs = view.verbs;
        input.points = view.points;
        const Rect bounds{left, top, right - left, bottom - top};
        if ((*impl_).kernel_draw(*canvas, input, reach_of(bounds, stroke_reach(style)))) {
            return;
        }
    }
    SkPaint paint;
    if (!configure_mark_stroke(paint, style)) {
        return;
    }
    SkPathBuilder builder;
    builder.incReserve(reserved_points(segments.size() * 2U));
    for (const PaintSegment segment : segments) {
        if (!finite_mark_point(segment.from) || !finite_mark_point(segment.to)) {
            continue;
        }
        builder.moveTo(to_sk_point(segment.from));
        builder.lineTo(to_sk_point(segment.to));
    }
    (*canvas).drawPath(builder.detach(), paint);
}

void SkiaRaster::draw_markers(std::span<const Point> centers, const MarkerStyle& style) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || centers.empty() || !valid_marker_style(style)) {
        return;
    }
    const bool stroked = marker_is_stroked(style.shape);
    const bool draw_fill = !stroked && style.fill.alpha != 0U;
    const bool draw_edge = style.edge.alpha != 0U && style.edge_width > 0.0;
    if (!draw_fill && !draw_edge) {
        return;
    }
    const SkPath shape = marker_path(style);
    SkPaint fill = make_paint(style.fill);
    SkPaint edge = make_paint(style.edge);
    edge.setStyle(SkPaint::kStroke_Style);
    edge.setStrokeWidth(static_cast<SkScalar>(style.edge_width));
    StrokeStyle edge_style{};
    edge_style.color = style.edge;
    edge_style.width = style.edge_width;
    const double half = style.size * 0.5;
    const double reach = half + style.edge_width + 1.0;
    std::array<Point, maximum_marker_vertices> outline{};
    std::array<PaintSegment, maximum_marker_lines> lines{};
    // Each marker is its fill then its edge, so a later marker covers an
    // earlier one whole; each part by the frame kernels where they take it,
    // over the marker's own outline as a paint list writes it (a circle as
    // four quarter arcs, the other filled shapes their outline, the stroked
    // ones their lines), else by Skia at the marker's centre.
    for (const Point center : centers) {
        if (!finite_mark_point(center)) {
            continue;
        }
        PaintPath& path = (*impl_).kernel_path;
        path.clear();
        if (style.shape == MarkerShape::circle) {
            for (std::size_t quarter = 0U; quarter < 4U; ++quarter) {
                if (half > 0.0) {
                    path.arc_to(center, Size{half, half}, 90.0 * static_cast<double>(quarter), 90.0);
                }
            }
            path.close();
        } else if (stroked) {
            const std::size_t count = marker_lines(style.shape, center, style.size, lines);
            for (std::size_t at = 0U; at < count; ++at) {
                path.move_to(lines[at].from);
                path.line_to(lines[at].to);
            }
        } else {
            const std::size_t count = marker_outline(style.shape, center, style.size, outline);
            for (std::size_t at = 0U; at < count; ++at) {
                if (at == 0U) {
                    path.move_to(outline[at]);
                } else {
                    path.line_to(outline[at]);
                }
            }
            if (count != 0U) {
                path.close();
            }
        }
        const PaintPathView view = path.view();
        const Rect bounds{center.x - reach, center.y - reach, reach + reach, reach + reach};
        bool fill_drawn = !draw_fill;
        if (draw_fill) {
            frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::path_fill, style.fill);
            input.verbs = view.verbs;
            input.points = view.points;
            fill_drawn = (*impl_).kernel_draw(*canvas, input, bounds);
        }
        bool edge_drawn = !draw_edge;
        if (draw_edge && fill_drawn) {
            frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::path_stroke, edge_style);
            input.verbs = view.verbs;
            input.points = view.points;
            edge_drawn = (*impl_).kernel_draw(*canvas, input, bounds);
        }
        if (fill_drawn && edge_drawn) {
            continue;
        }
        (*canvas).save();
        (*canvas).translate(static_cast<SkScalar>(center.x), static_cast<SkScalar>(center.y));
        if (!fill_drawn) {
            (*canvas).drawPath(shape, fill);
        }
        if (draw_edge && !edge_drawn) {
            (*canvas).drawPath(shape, edge);
        }
        (*canvas).restore();
    }
}

void SkiaRaster::fill_conic_gradient(Rect rect, Point center, double start_degrees,
                                     std::span<const GradientStop> stops) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || !rect.finite() || !finite_mark_point(center) ||
        !std::isfinite(start_degrees) || !valid_gradient_stops(stops)) {
        return;
    }
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::conic;
        input.gradient_start = center;
        input.gradient_radius = start_degrees;
        input.spread = GradientSpreadMode::pad;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    // One full turn from the start angle; the sweep runs clockwise from +x
    // in y-down coordinates, as the painter contract does.
    const double start = std::fmod(start_degrees, 360.0);
    const SkGradientData data = to_sk_gradient(stops);
    SkGradientShaderResult made = SkShaders::SweepGradient(to_sk_point(center), static_cast<SkScalar>(start),
                                                           static_cast<SkScalar>(start + 360.0),
                                                           make_sk_gradient(data));
    if (made.rejection != SkGradientRejection::kNone) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setShader(std::move(made.shader));
    const SkRect box = snapped_box((*impl_).snap_transform_of(*canvas), rect, paint);
    (*canvas).drawRect(box, paint);
}

namespace {

// One premultiplied BGRA pixel of `color`, rounded to the nearest level.
void write_premultiplied(Color color, std::uint8_t* pixel) noexcept {
    const std::uint32_t alpha = color.alpha;
    pixel[0] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(color.blue) * alpha + 127U) / 255U);
    pixel[1] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(color.green) * alpha + 127U) / 255U);
    pixel[2] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(color.red) * alpha + 127U) / 255U);
    pixel[3] = static_cast<std::uint8_t>(alpha);
}

} // namespace

void SkiaRaster::fill_hatch(Rect rect, const HatchPattern& pattern) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || !rect.finite() || !valid_hatch_pattern(pattern)) {
        return;
    }
    constexpr std::size_t side = hatch_cell_squares;
    constexpr std::size_t row_bytes = side * 4U;
    sk_sp<SkData> data = SkData::MakeUninitialized(row_bytes * side);
    std::uint8_t* const bytes = static_cast<std::uint8_t*>((*data).writable_data());
    for (std::uint32_t row = 0U; row < side; ++row) {
        for (std::uint32_t column = 0U; column < side; ++column) {
            const Color color = hatch_square_marked(pattern.style, column, row) ? pattern.fore : pattern.back;
            write_premultiplied(color, bytes + row * row_bytes + column * 4U);
        }
    }
    const SkImageInfo info = SkImageInfo::Make(static_cast<std::int32_t>(side), static_cast<std::int32_t>(side), kBGRA_8888_SkColorType,
                                               kPremul_SkAlphaType, SkColorSpace::MakeSRGB());
    const sk_sp<SkImage> tile = SkImages::RasterFromData(info, std::move(data), row_bytes);
    if (!tile) {
        return;
    }
    const SkScalar scale = static_cast<SkScalar>(pattern.cell / static_cast<double>(side));
    SkMatrix local;
    local.setScaleTranslate(scale, scale, static_cast<SkScalar>(pattern.anchor.x),
                            static_cast<SkScalar>(pattern.anchor.y));
    SkPaint paint;
    paint.setAntiAlias(false);
    paint.setShader((*tile).makeShader(SkTileMode::kRepeat, SkTileMode::kRepeat,
                                       SkSamplingOptions(SkFilterMode::kNearest), local));
    const SkRect box = snapped_box((*impl_).snap_transform_of(*canvas), rect, paint);
    (*canvas).drawRect(box, paint);
}

void SkiaRaster::fill_focal_radial_gradient(Rect rect, Point center, Size radii, Point focus,
                                            std::span<const GradientStop> stops, GradientSpreadMode spread) {
    PreparedGradientFill fill{};
    fill.kind = PreparedGradientKind::focal;
    fill.rect = rect;
    fill.start = center;
    fill.radii = radii;
    fill.focus = focus;
    fill.stops = stops;
    fill.spread = spread;
    fill_focal_circle(fill);
}

void SkiaRaster::fill_prepared_gradient(const PreparedGradientFill& fill) {
    if (fill.kind != PreparedGradientKind::focal) {
        Painter::fill_prepared_gradient(fill);
        return;
    }
    fill_focal_circle(fill);
}

// A focal gradient from the focal circle of `fill.focus_radius` (0: the
// focus point) to the unit circle, in the ellipse's own coordinates.
void SkiaRaster::fill_focal_circle(const PreparedGradientFill& fill) {
    const Rect rect = fill.rect;
    const Point center = fill.start;
    const Size radii = fill.radii;
    const Point focus = fill.focus;
    const std::span<const GradientStop> stops = fill.stops;
    const GradientSpreadMode spread = fill.spread;
    SkCanvas* canvas = (*impl_).canvas();
    const bool known_spread = spread == GradientSpreadMode::pad || spread == GradientSpreadMode::repeat ||
                              spread == GradientSpreadMode::reflect;
    if (canvas == nullptr || rect.empty() || !rect.finite() || !finite_mark_point(center) || !known_spread ||
        !valid_gradient_stops(stops) || !focal_circle_inside_ellipse(center, radii, focus, fill.focus_radius)) {
        return;
    }
    {
        frame::FrameKernelInput input{};
        input.gradient = detail::PaintGradientKind::focal;
        input.gradient_start = center;
        input.gradient_end = focus;
        input.gradient_radius = radii.width;
        input.gradient_radii = radii;
        input.focal_radius = fill.focus_radius;
        input.spread = spread;
        if ((*impl_).kernel_gradient(*canvas, input, rect, stops)) {
            return;
        }
    }
    // The focus in the ellipse's own coordinates, inside the unit circle.
    const SkPoint start = SkPoint::Make(static_cast<SkScalar>((focus.x - center.x) / radii.width),
                                        static_cast<SkScalar>((focus.y - center.y) / radii.height));
    const SkGradientData data = to_sk_gradient(stops);
    SkGradientShaderResult made =
        SkShaders::TwoPointConicalGradient(start, static_cast<SkScalar>(fill.focus_radius), SkPoint::Make(0.0F, 0.0F),
                                           1.0F, make_sk_gradient(data, spread));
    if (made.rejection != SkGradientRejection::kNone) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setShader(std::move(made.shader));
    // As fill_radial_gradient_spread: clipped to the rectangle, then drawn
    // in the ellipse's coordinates over the clip.
    (*canvas).save();
    SkRect box = to_sk_rect(rect);
    const bool snapped = snapped_local_rect((*impl_).snap_transform_of(*canvas), rect, box);
    (*canvas).clipRect(box, SkClipOp::kIntersect, !snapped);
    (*canvas).translate(static_cast<SkScalar>(center.x), static_cast<SkScalar>(center.y));
    (*canvas).scale(static_cast<SkScalar>(radii.width), static_cast<SkScalar>(radii.height));
    (*canvas).drawRect(SkRect::MakeLTRB(static_cast<SkScalar>((rect.x - center.x) / radii.width),
                                        static_cast<SkScalar>((rect.y - center.y) / radii.height),
                                        static_cast<SkScalar>((rect.x + rect.width - center.x) / radii.width),
                                        static_cast<SkScalar>((rect.y + rect.height - center.y) / radii.height)),
                       paint);
    (*canvas).restore();
}

void SkiaRaster::fill_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty()) {
        return;
    }
    const bool finite_radii = std::isfinite(radii.top_left) && std::isfinite(radii.top_right) &&
                              std::isfinite(radii.bottom_right) && std::isfinite(radii.bottom_left);
    if (rect.finite() && finite_radii) {
        frame::FrameKernelInput input = kernel_input(frame::FrameRouteKind::rounded_rect_fill, color);
        input.rect = rect;
        input.radii = radii;
        if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, 1.0))) {
            return;
        }
    }
    // As fill_rounded_rect: the bounds snap in device space and the corners
    // keep their antialiasing.
    const SnapTransform transform = (*impl_).snap_transform_of(*canvas);
    SkRect device{};
    if (!snapped_device_rect(transform, rect, device)) {
        (*canvas).drawRRect(to_sk_rrect_corners(rect, radii), make_paint(color));
        return;
    }
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    std::array<SkVector, 4> corners{};
    for (std::size_t index = 0U; index < corners.size(); ++index) {
        corners[index] = device_radii(transform, std::clamp(written[index], 0.0, limit), device);
    }
    SkRRect shape;
    shape.setRectRadii(device, corners.data());
    (*canvas).save();
    (*canvas).resetMatrix();
    (*canvas).drawRRect(shape, make_paint(color));
    (*canvas).restore();
}

void SkiaRaster::stroke_rounded_rect_corners(Rect rect, PaintCornerRadii radii, Color color, double width) {
    SkCanvas* canvas = (*impl_).canvas();
    if (canvas == nullptr || rect.empty() || !std::isfinite(width) || width <= 0.0) {
        return;
    }
    const bool finite_radii = std::isfinite(radii.top_left) && std::isfinite(radii.top_right) &&
                              std::isfinite(radii.bottom_right) && std::isfinite(radii.bottom_left);
    if (rect.finite() && finite_radii) {
        StrokeStyle style{};
        style.color = color;
        style.width = width;
        frame::FrameKernelInput input = stroke_input(frame::FrameRouteKind::rounded_rect_stroke, style);
        input.rect = rect;
        input.radii = radii;
        if ((*impl_).kernel_draw(*canvas, input, reach_of(rect, width * 0.5 + 1.0))) {
            return;
        }
    }
    // The ring between the snapped outer and inner bounds, as
    // stroke_rounded_rect draws it; a square corner stays square on both
    // sides, a rounded one grows by half the width outside and shrinks by
    // it inside.
    const double half = width * 0.5;
    const SnapTransform transform = (*impl_).snap_transform_of(*canvas);
    SkRect outer{};
    SkRect inner{};
    const bool snapped = snapped_device_rect(transform, outset_rect(rect, half), outer) &&
                         snapped_device_rect(transform, outset_rect(rect, -half), inner);
    SkPaint paint = make_paint(color);
    if (!snapped) {
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(static_cast<SkScalar>(width));
        (*canvas).drawRRect(to_sk_rrect_corners(rect, radii), paint);
        return;
    }
    const double limit = std::max(0.0, std::min(rect.width, rect.height) * 0.5);
    const std::array<double, 4> written{radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left};
    std::array<SkVector, 4> outer_corners{};
    std::array<SkVector, 4> inner_corners{};
    for (std::size_t index = 0U; index < outer_corners.size(); ++index) {
        const double bounded = std::clamp(written[index], 0.0, limit);
        const double outside = bounded > 0.0 ? bounded + half : 0.0;
        outer_corners[index] = device_radii(transform, outside, outer);
        inner_corners[index] = device_radii(transform, std::max(0.0, bounded - half), inner);
    }
    SkRRect outer_shape;
    outer_shape.setRectRadii(outer, outer_corners.data());
    (*canvas).save();
    (*canvas).resetMatrix();
    if (inner.isEmpty()) {
        (*canvas).drawRRect(outer_shape, paint);
    } else {
        SkRRect inner_shape;
        inner_shape.setRectRadii(inner, inner_corners.data());
        (*canvas).drawDRRect(outer_shape, inner_shape, paint);
    }
    (*canvas).restore();
}

void shutdown_skia_library() {
    SkGraphics::Shutdown();
}

void restart_skia_library() {
    SkGraphics::Restart();
}

SkiaCacheBytes skia_cache_bytes() noexcept {
    SkiaCacheBytes bytes{};
    bytes.used = SkGraphics::GetResourceCacheTotalBytesUsed();
    bytes.limit = SkGraphics::GetResourceCacheTotalByteLimit();
    return bytes;
}

void purge_skia_caches() noexcept { SkGraphics::PurgeResourceCache(); }

} // namespace gui_forms::render

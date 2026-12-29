#include "gui_forms/window.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"

#include "../../control/control/control_tree_access.hpp"
#include "../../display/chunk/display_chunk.hpp"
#include "../../display/replay/replay_display_chunk.hpp"
#include "backplane_composite.hpp"

#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "stxlib/rounding.hpp"

#include <stxlib/casts.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

// The window's backplane image (E9-B; owner, 2026-10-22, option 1, and
// stage T5's replay, C6). See backplane_composite.hpp.

namespace gui_forms {
namespace {

// The direction of a copy between a part raster's rows and a framebuffer's,
// both premultiplied BGRA8.
enum class FramebufferCopy : std::uint8_t {
    into_framebuffer,
    from_framebuffer,
};

// Copies `rows` rows of `width` pixels between `image` and `framebuffer`, as
// they are. The caller has checked that both hold at least that many rows of
// that many pixels; the two buffers never overlap.
// `rows` rows of `image`, against the framebuffer's rows from `first_row` on.
void copy_framebuffer_rows(const PartRasterView& image, PaintFramebuffer& framebuffer, std::uint32_t width,
                           std::uint32_t rows, std::uint32_t first_row, FramebufferCopy direction) noexcept {
    const BorrowedMutableSpan<std::byte> pixels = framebuffer.pixels();
    const std::size_t framebuffer_row = framebuffer.row_bytes();
    const std::size_t row_length = static_cast<std::size_t>(width) * 4U;
    // The direction picks which buffer is written, and each buffer's row pitch.
    std::uint8_t* const raster_start = image.pixels.data();
    std::uint8_t* const native_start =
        stxlib::byte_view<std::uint8_t>(pixels.data()) + static_cast<std::size_t>(first_row) * framebuffer_row;
    const bool into_framebuffer = direction == FramebufferCopy::into_framebuffer;
    std::uint8_t* const to_start = into_framebuffer ? native_start : raster_start;
    const std::uint8_t* const from_start = into_framebuffer ? raster_start : native_start;
    const std::size_t to_row_bytes = into_framebuffer ? framebuffer_row : image.row_bytes;
    const std::size_t from_row_bytes = into_framebuffer ? image.row_bytes : framebuffer_row;
    for (std::size_t row = 0U; row < rows; ++row) {
        std::memcpy(to_start + row * to_row_bytes, from_start + row * from_row_bytes, row_length);
    }
}

// The widest margin a backplane reader asks at `scale`, in device pixels,
// with two pixels for rounding. Glass at its widest blur (8 units) reads
// three box half-widths of round(4 × scale) at most, so 12 × scale + 1.5;
// an effect's backdrop reaches maximum_effect_backdrop_margin (8 units).
std::uint32_t backplane_image_pad(const DeviceScale scale) noexcept {
    const double widest = std::ceil(12.0 * scale.value);
    if (!(widest >= 0.0) || widest > 4096.0) {
        return 4096U;
    }
    return gui_forms::detail::saturating_cast<std::uint32_t>(widest) + 2U;
}

} // namespace

SurfaceRoot::EngineBackplane SurfaceRoot::engine_backplane(Point raster_origin, DeviceExtent extent, DeviceScale scale,
                                                           std::uint32_t margin) {
    static_cast<void>(extent);
    EngineBackplane lent{};
    lent.generation = backplane_generation_;
    const double grown = static_cast<double>(margin);
    lent.origin = Point{raster_origin.x * scale.value - grown, raster_origin.y * scale.value - grown};
    // Only borrowed (owner, 2026-12-05): the settle made the image before
    // anything that reads it was described (make_window_backplane). One of
    // another generation or scale is not lent.
    const EnginePartTable::WindowBackplane& held = engine_parts_.window_backplane();
    if (!held.image || held.generation != backplane_generation_ || !(held.region.scale == scale)) {
        // None lent: the settle makes one for this reader before the frame
        // ends (backplane_wanted; FrameSequence::prepare_frame), and the
        // raster made without it is kept under no generation an image
        // has (generations start at 1), so the reader bakes again over it.
        backplane_wanted_ = true;
        lent.generation = 0U;
        return lent;
    }
    lent.image = held.image;
    lent.column = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(lent.origin.x - held.region.origin.x));
    lent.row = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(lent.origin.y - held.region.origin.y));
    engine_parts_.note_backplane_hit();
    return lent;
}

void SurfaceRoot::make_window_backplane(const DeviceScale scale) {
    // Made only while some part reads it (glass, a backplane reflection, an
    // effect's backdrop), or one asked for it and found none this frame: a
    // window with no reader never bakes its backplane.
    const bool wanted = backplane_wanted_;
    backplane_wanted_ = false;
    if (engine_parts_.backplane_reader_slots().empty() && !wanted) {
        return;
    }
    // The client area grown on every side by the widest margin a reader
    // asks (backplane_image_pad), so that no shown pixel's sample falls
    // past the image.
    const std::uint32_t pad = backplane_image_pad(scale);
    const double width = std::ceil(client_extent_.width() * scale.value);
    const double height = std::ceil(client_extent_.height() * scale.value);
    const double side = static_cast<double>(maximum_part_raster_side) - 2.0 * static_cast<double>(pad);
    if (!(width >= 0.0) || !(height >= 0.0) || width > side || height > side) {
        engine_parts_.drop_window_backplane();
        backplane_image_writable_.reset();
        return;
    }
    BackplaneRegion region{};
    region.origin = Point{-static_cast<double>(pad), -static_cast<double>(pad)};
    region.extent = DeviceExtent{gui_forms::detail::saturating_cast<std::uint32_t>(width) + pad * 2U,
                                 gui_forms::detail::saturating_cast<std::uint32_t>(height) + pad * 2U};
    region.scale = scale;
    // What the image is made of: the material's facts, and the backplane
    // plane's chunks and places, whose changes are noted as they happen
    // (backplane_content_changed_: a chunk replaced, the plane's draw
    // entries rewritten). Damage to the plane that changed neither (a
    // control-plane change over it, an animation in another plane) changes
    // no pixel, bakes nothing and moves no generation.
    const std::uint64_t facts = backplane_facts();
    const EnginePartTable::WindowBackplane& held = engine_parts_.window_backplane();
    const bool same_region = held.image && held.region == region;
    if (same_region && !backplane_inputs_changed_ && !backplane_content_changed_ && facts == backplane_facts_) {
        backplane_dirty_ = DamageRegion{};
        if (held.generation == backplane_generation_) {
            return;
        }
        // The generation moved for a reason that changed no pixel.
        engine_parts_.restamp_window_backplane(backplane_generation_);
        return;
    }
    // A new image: a new generation, unless one has moved since it was held.
    if (held.image && held.generation == backplane_generation_) {
        backplane_generation_ = backplane_generation_ + 1U;
    }
    // Readers it damages are presented after it, in this frame
    // (queue_backplane_readers).
    class Making final {
    public:
        explicit Making(bool& flag) noexcept : flag_(flag) { flag_ = true; }
        Making(const Making&) = delete;
        Making& operator=(const Making&) = delete;
        Making(Making&&) = delete;
        Making& operator=(Making&&) = delete;
        ~Making() { flag_ = false; }

    private:
        bool& flag_;
    };
    const Making making(making_backplane_);
    // Only the damaged bands of a held image of this region are made again
    // when its inputs stand; anything else is made whole.
    if (same_region && !backplane_inputs_changed_ && facts == backplane_facts_ && !backplane_dirty_.empty() &&
        remake_backplane_bands(region)) {
        for (const Rect& band : backplane_dirty_.rectangles()) {
            queue_backplane_readers(&band);
        }
    } else {
        // The old image goes first, so that two are never held at once.
        engine_parts_.drop_window_backplane();
        backplane_image_writable_.reset();
        std::uint64_t skipped = 0U;
        bool replayed = false;
        const std::shared_ptr<PartRaster> made = make_backplane_image(region, skipped, replayed);
        if (!made) {
            release_backplane_scratch();
            return;
        }
        backplane_image_writable_ = made;
        engine_parts_.hold_window_backplane(region, backplane_generation_, made, skipped, replayed);
        queue_backplane_readers(nullptr);
    }
    release_backplane_scratch();
    backplane_facts_ = facts;
    backplane_inputs_changed_ = false;
    backplane_content_changed_ = false;
    backplane_dirty_ = DamageRegion{};
}

void SurfaceRoot::release_backplane_scratch() noexcept {
    // The replay's framebuffer (replay_backplane) is scratch: the image
    // holds what it drew, so it is not kept between bakes. A whole window
    // at the drawing scale (at 1100 by 700 and a scale of 2, 12 MB) stays
    // free for the window's other buffers; a later bake makes it again.
    backplane_framebuffer_.reset();
    backplane_framebuffer_scale_ = 0.0;
}

bool SurfaceRoot::remake_backplane_bands(const BackplaneRegion& region) {
    const EnginePartTable::WindowBackplane& held = engine_parts_.window_backplane();
    // Written in place only while nothing but the table and this root holds
    // it; else a copy is written, and the old image stays with its holders.
    const bool alone = backplane_image_writable_ && backplane_image_writable_.get() == held.image.get() &&
                       backplane_image_writable_.use_count() <= 2;
    std::shared_ptr<PartRaster> image = alone ? backplane_image_writable_ : nullptr;
    if (!image) {
        image = PartRaster::create(region.extent, region.scale);
        if (!image || !held.image) {
            return false;
        }
        const PartRasterView to = (*image).view();
        const BorrowedSpan<std::uint8_t> from = (*held.image).pixels();
        const std::size_t from_row = (*held.image).row_bytes();
        const std::size_t length = static_cast<std::size_t>(region.extent.width) * 4U;
        if (to.row_bytes < length || from_row < length) {
            return false;
        }
        for (std::size_t row = 0U; row < region.extent.height; ++row) {
            std::memcpy(to.pixels.data() + row * to.row_bytes, from.data() + row * from_row, length);
        }
    }
    const PartRasterView whole = (*image).view();
    const double scale = region.scale.value;
    std::uint64_t skipped = 0U;
    bool replayed = true;
    for (const Rect& band : backplane_dirty_.rectangles()) {
        // Whole rows of the image, one more pixel above and below for
        // antialiased edges: a band's view is a run of whole rows.
        const double top = std::floor(band.y * scale) - 1.0 - region.origin.y;
        const double bottom = std::ceil(band.bottom() * scale) + 1.0 - region.origin.y;
        const double rows = static_cast<double>(region.extent.height);
        const double first = std::clamp(top, 0.0, rows);
        const double last = std::clamp(bottom, 0.0, rows);
        if (!(last > first)) {
            continue;
        }
        const std::size_t row = static_cast<std::size_t>(first);
        const std::size_t count = static_cast<std::size_t>(last) - row;
        PartRasterView rows_view{};
        rows_view.pixels = whole.pixels.subspan(row * whole.row_bytes, count * whole.row_bytes);
        rows_view.extent = DeviceExtent{region.extent.width, static_cast<std::uint32_t>(count)};
        rows_view.row_bytes = whole.row_bytes;
        BackplaneRegion part{};
        part.origin = Point{region.origin.x, region.origin.y + static_cast<double>(row)};
        part.extent = rows_view.extent;
        part.scale = region.scale;
        std::uint64_t band_skipped = 0U;
        bool band_replayed = false;
        // Replayed through the framebuffer of the whole region, so that a
        // band reuses it (a framebuffer of the band's extent is a new one).
        if (!paint_backplane_into(part, region, rows_view, band_skipped, band_replayed)) {
            return false;
        }
        skipped = skipped + band_skipped;
        replayed = replayed && band_replayed;
    }
    backplane_image_writable_ = image;
    engine_parts_.hold_window_backplane(region, backplane_generation_, image, skipped, replayed);
    return true;
}

std::uint64_t SurfaceRoot::backplane_facts() const {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    // The material's context (paint_backplane_into) and its theme.
    mix_backplane_signature(hash, std::bit_cast<std::uintptr_t>(theme_.get()));
    mix_backplane_signature(hash, active_ ? 1U : 0U);
    mix_backplane_signature(hash, presentation_settings().high_contrast ? 1U : 0U);
    mix_backplane_signature(hash, presentation_settings().colour_scheme == ColourScheme::dark ? 1U : 0U);
    // A material drawing an image sees its loads: the registry's revision
    // moves the facts only for a backplane that reads images, so that an
    // image updated elsewhere (a sprite, a canvas) bakes nothing.
    if (theme_ != nullptr) {
        ControlVisualContext context;
        context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
        context.high_contrast = presentation_settings().high_contrast;
        context.dark = presentation_settings().colour_scheme == ColourScheme::dark;
        context.host_high_contrast = shown_host_high_contrast();
        const SurfaceMaterial material = backplane_base(context);
        bool reads_images = !material.masks.empty();
        for (const MaterialFillLayer& layer : material.fills) {
            if (layer.kind == MaterialFillKind::image) {
                reads_images = true;
            }
        }
        if (reads_images) {
            mix_backplane_signature(hash, image_resources().snapshot().revision);
        }
    }
    return hash;
}

void SurfaceRoot::mix_backplane_signature(std::uint64_t& hash, const std::uint64_t value) noexcept {
    for (std::size_t shift = 0U; shift < 64U; shift += 8U) {
        hash = hash ^ ((value >> shift) & 0xFFU);
        hash = hash * 0x100000001b3ULL;
    }
}

std::shared_ptr<PartRaster> SurfaceRoot::make_backplane_image(const BackplaneRegion& region, std::uint64_t& skipped,
                                                              bool& replayed) {
    std::shared_ptr<PartRaster> made = PartRaster::create(region.extent, region.scale);
    if (!made || theme_ == nullptr) {
        return nullptr;
    }
    if (!paint_backplane_into(region, region, (*made).view(), skipped, replayed)) {
        return nullptr;
    }
    return made;
}

bool SurfaceRoot::paint_backplane_into(const BackplaneRegion& region, const BackplaneRegion& whole,
                                       const PartRasterView& image, std::uint64_t& skipped, bool& replayed) {
    if (theme_ == nullptr) {
        return false;
    }
    const DeviceScale scale = region.scale;
    // The window's backplane base for its grant, as the presentation
    // paints it.
    ControlVisualContext context;
    context.surface = active_ ? ControlSurfaceState::normal : ControlSurfaceState::deactivated;
    context.high_contrast = presentation_settings().high_contrast;
    context.dark = presentation_settings().colour_scheme == ColourScheme::dark;
    context.host_high_contrast = shown_host_high_contrast();
    const SurfaceMaterial material = backplane_base(context);
    const std::uint64_t awaits = engine_parts_.unrecorded_awaits();
    engine_parts_.bake_backplane_material(material, client_extent_.size(), region, &image_resources(), image,
                                          frame_.paint_leases_completed);
    // The backplane drew a ground awaiting a pattern (invalidation study C7).
    if (engine_parts_.unrecorded_awaits() != awaits) {
        backplane_awaits_pattern_ = true;
    }
    if (engine_parts_.patterns_waiting()) {
        arm_engine_idle();
    }
    // Then the backplane plane over it: replayed whole by the window's
    // renderer when it can (C6), else its engine part rasters alone.
    skipped = 0U;
    const double width = static_cast<double>(region.extent.width) / scale.value;
    const double height = static_cast<double>(region.extent.height) / scale.value;
    const Rect covered{region.origin.x / scale.value, region.origin.y / scale.value, width, height};
    replayed = replay_backplane(covered, region, whole, image);
    if (!replayed && root_) {
        composite_backplane_subtree(root_, covered, region, image, skipped);
    }
    metrics_.set_backplane_replay(replayed);
    return true;
}

bool SurfaceRoot::replay_backplane(Rect covered, const BackplaneRegion& region, const BackplaneRegion& whole,
                                   const PartRasterView& image) {
    if (framebuffer_painter_ == nullptr || !root_) {
        return false;
    }
    const DeviceExtent extent = region.extent;
    const DeviceExtent full = whole.extent;
    if (extent.width == 0U || extent.height == 0U || full.width != extent.width || full.height == 0U ||
        region.scale.value != whole.scale.value || region.origin.x != whole.origin.x) {
        return false;
    }
    // The region's rows within the whole region's: a band of whole rows.
    const double offset = region.origin.y - whole.origin.y;
    if (!(offset >= 0.0) || offset != std::floor(offset) ||
        offset + static_cast<double>(extent.height) > static_cast<double>(full.height)) {
        return false;
    }
    const std::uint32_t first_row = static_cast<std::uint32_t>(offset);
    const double scale = region.scale.value;
    // A quarter pixel short of the extent, so that the framebuffer's
    // rounding up to whole pixels gives the extent exactly whatever the
    // scale's binary error.
    const Size logical{(static_cast<double>(full.width) - 0.25) / scale,
                       (static_cast<double>(full.height) - 0.25) / scale};
    PaintFramebuffer* framebuffer = backplane_framebuffer_.get();
    const bool reusable = framebuffer != nullptr && backplane_framebuffer_scale_ == scale &&
                          (*framebuffer).width() == full.width && (*framebuffer).height() == full.height;
    if (!reusable) {
        backplane_framebuffer_.reset();
        backplane_framebuffer_scale_ = 0.0;
        backplane_framebuffer_ = (*framebuffer_painter_).create_framebuffer(logical, scale);
        backplane_framebuffer_scale_ = scale;
        framebuffer = backplane_framebuffer_.get();
    }
    // Validated before anything is drawn: the exact extent, whole rows.
    if (framebuffer == nullptr || (*framebuffer).width() != full.width || (*framebuffer).height() != full.height) {
        return false;
    }
    const std::size_t row_length = static_cast<std::size_t>(extent.width) * 4U;
    const std::size_t rows = static_cast<std::size_t>(extent.height);
    const std::size_t framebuffer_row = (*framebuffer).row_bytes();
    if (framebuffer_row < row_length ||
        (*framebuffer).pixels().size() < framebuffer_row * static_cast<std::size_t>(full.height) ||
        image.row_bytes < row_length || image.pixels.size() < image.row_bytes * rows) {
        return false;
    }
    // The base, then every backplane chunk over it at its place, in the
    // region's rows of the framebuffer; the chunks are clipped to `covered`.
    copy_framebuffer_rows(image, *framebuffer, extent.width, extent.height, first_row,
                          FramebufferCopy::into_framebuffer);
    const Rect band{0.0, offset / scale, logical.width, static_cast<double>(extent.height) / scale};
    if (!(*framebuffer).begin(image_resources(), band)) {
        return false;
    }
    Painter& painter = (*framebuffer).painter();
    painter.save();
    painter.translate(Point{-whole.origin.x / scale, -whole.origin.y / scale});
    replay_backplane_subtree(root_, covered, painter);
    painter.restore();
    (*framebuffer).end();
    keep_offscreen_live_frames(*framebuffer);
    copy_framebuffer_rows(image, *framebuffer, extent.width, extent.height, first_row,
                          FramebufferCopy::from_framebuffer);
    return true;
}

void SurfaceRoot::keep_offscreen_live_frames(PaintFramebuffer& framebuffer) {
    framebuffer.painter().take_painted_live_frames(offscreen_live_frames_);
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 128 bytes per level
void SurfaceRoot::replay_backplane_subtree(const Control::Ptr& control, Rect clip, Painter& painter) const {
    const Control& node = *control;
    if (!node.is_alive() || !detail::ControlTreeAccess::indexed_by(node, segment()) || !node.visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(node)) {
        return;
    }
    const Rect bounds = absolute_bounds_of(node);
    const Rect visual = visual_bounds_of(node, detail::ControlTreeAccess::effective_visual_outsets(node));
    const Rect drawn = Rect::intersection(visual, clip);
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(node);
    if (!drawn.empty() && detail::ControlTreeAccess::placed_plane(node) == PaintPlane::backplane && chunk &&
        (*chunk).plane() == PaintPlane::backplane) {
        // As the window paint replays a chunk: at the control's corner,
        // clipped to what it draws there.
        painter.save();
        painter.translate(Point{bounds.x, bounds.y});
        painter.clip_rect(Rect{drawn.x - bounds.x, drawn.y - bounds.y, drawn.width, drawn.height});
        static_cast<void>(detail::replay_display_chunk(*chunk, painter));
        painter.restore();
    }
    const Rect viewport = detail::ControlTreeAccess::child_viewport_rectangle(node);
    const Rect children_clip =
        Rect::intersection(Rect{bounds.x + viewport.x, bounds.y + viewport.y, viewport.width, viewport.height}, clip);
    if (children_clip.empty()) {
        return;
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(node)) {
        if (!child) {
            continue;
        }
        replay_backplane_subtree(child, children_clip, painter);
    }
}

// Recurses once per control level: bounded by maximum_control_tree_depth
// (control.hpp), within its stack budget of 4 KiB per level.
// recursion-bound: maximum_control_tree_depth; stack 144 bytes per level
void SurfaceRoot::composite_backplane_subtree(const Control::Ptr& control, Rect clip, const BackplaneRegion& region,
                                         const PartRasterView& image, std::uint64_t& skipped) const {
    const Control& node = *control;
    if (!node.is_alive() || !detail::ControlTreeAccess::indexed_by(node, segment()) || !node.visible.read() || detail::ControlTreeAccess::granted_layout_collapsed(node)) {
        return;
    }
    const Rect bounds = absolute_bounds_of(node);
    const Rect visual = visual_bounds_of(node, detail::ControlTreeAccess::effective_visual_outsets(node));
    const Rect drawn = Rect::intersection(visual, clip);
    const std::shared_ptr<const detail::DisplayChunk>& chunk = detail::ControlTreeAccess::root_display_chunk(node);
    if (!drawn.empty() && detail::ControlTreeAccess::placed_plane(node) == PaintPlane::backplane && chunk &&
        (*chunk).plane() == PaintPlane::backplane) {
        skipped = skipped + detail::composite_backplane_chunk(*chunk, Point{bounds.x, bounds.y}, drawn, region, image);
    }
    const Rect viewport = detail::ControlTreeAccess::child_viewport_rectangle(node);
    const Rect children_clip =
        Rect::intersection(Rect{bounds.x + viewport.x, bounds.y + viewport.y, viewport.width, viewport.height}, clip);
    if (children_clip.empty()) {
        return;
    }
    for (const Control::Ptr& child : detail::ControlTreeAccess::children_(node)) {
        if (!child) {
            continue;
        }
        composite_backplane_subtree(child, children_clip, region, image, skipped);
    }
}

} // namespace gui_forms

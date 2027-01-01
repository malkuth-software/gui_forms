#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace gui_forms {

// A rectangle of a part raster's pixels, [left, right) by [top, bottom);
// empty when right <= left or bottom <= top.
struct GUI_FORMS_API PartRasterInterior final {
    std::uint32_t left{};
    std::uint32_t top{};
    std::uint32_t right{};
    std::uint32_t bottom{};
};

// One axis of a sliced part raster (PartRaster::create_sliced, E7r): kept
// as long as the reference along it when `sliced` is false; otherwise its
// first `start` and last `end` pixels are the reference's first and last,
// and between them the run of `period` pixels from `start` repeats (a
// period of 0 is read as 1).
struct GUI_FORMS_API PartRasterSliceAxis final {
    bool sliced{};
    std::uint32_t start{};
    std::uint32_t end{};
    std::uint32_t period{1U};
};

// Both axes of a sliced part raster.
struct GUI_FORMS_API PartRasterSlices final {
    PartRasterSliceAxis across{};
    PartRasterSliceAxis down{};
};

class PartRaster;

// A part raster's pixels for one use (PartRaster::lease): `raster` is the
// raster itself when it holds its pixels, or `assembled`, made from a
// sliced raster's reference for this use. Valid while this value and the
// leased raster live; the assembled pixels go with this value.
struct GUI_FORMS_API PartRasterPixels final {
    std::shared_ptr<const PartRaster> assembled{};
    const PartRaster* raster{};
};

// One part's pixels as the engine keeps them (T2 plan, PartRaster):
// premultiplied BGRA8 in device pixels, in PartRasterView's layout, made for
// one display scale. Rows are tight: row_bytes is width * 4.
//
// Lifetime: create() makes a raster with every pixel transparent; its maker
// fills it through view() and then shares it read-only, as
// std::shared_ptr<const PartRaster>, with every recorded command that
// composites it (Painter::draw_part_raster). Recorded commands keep it
// alive until their display chunk is rebuilt or retired.
//
// A sliced raster (create_sliced) holds no pixels: it is a shared
// reference, its slices and the extent they are assembled to. Every part
// of one material, state and scale shares the one reference, whatever its
// size, and draws it through its slices; its pixels are assembled only
// for a use that reads them (lease), and released with that use. Its
// opacity, opaque interior, digest and the covering() of a reference
// rectangle are read from the reference, with no assembly.
class GUI_FORMS_API PartRaster final : public LibraryAllocated {
public:
    // A transparent raster of `extent` for display scale `scale`, or null
    // when either side exceeds maximum_part_raster_side or the scale is not
    // a finite value in [minimum_device_scale, maximum_device_scale]. An
    // empty extent is allowed and has no pixels.
    [[nodiscard]] static std::shared_ptr<PartRaster> create(DeviceExtent extent, DeviceScale scale);

    // A raster of `extent` drawn as `reference` assembled along `slices`,
    // at the reference's scale; null when the reference is null or itself
    // sliced, a side exceeds maximum_part_raster_side, or the slices do not
    // fit: along a kept axis the extent must be the reference's length;
    // along a sliced one `start` + `end` must fit both lengths and leave
    // the reference at least `period` pixels between them. Its opacity and
    // opaque interior are the reference's, mapped through the slices.
    [[nodiscard]] static std::shared_ptr<PartRaster> create_sliced(std::shared_ptr<const PartRaster> reference,
                                                                   PartRasterSlices slices, DeviceExtent extent);

    // Whether the raster is sliced (create_sliced), and its reference and
    // slices (null and none otherwise).
    [[nodiscard]] bool sliced() const noexcept { return reference_ != nullptr; }
    [[nodiscard]] const std::shared_ptr<const PartRaster>& slice_reference() const noexcept { return reference_; }
    [[nodiscard]] PartRasterSlices slices() const noexcept { return slices_; }

    // The pixel bytes the raster was made with: its extent's for a raster
    // of its own, none for a sliced one (its reference is held, and
    // counted, where it is shared). Fixed at creation, so a cache that adds
    // it when it keeps the raster takes the same away when it drops it.
    [[nodiscard]] std::size_t held_bytes() const noexcept { return held_bytes_; }

    // The raster's pixels for one use: itself when it holds them; for a
    // sliced raster, a raster assembled from the reference for this use
    // (null `raster` when that allocation fails). Root or render thread;
    // the leased value is never shared with another use.
    [[nodiscard]] PartRasterPixels lease() const noexcept;

    // The rectangle of this raster's pixels assembled from the reference
    // pixels in `reference_rect` (a rectangle of the reference): every
    // pixel of this raster read from inside it lies inside the answer.
    // The rectangle itself for a raster that is not sliced.
    [[nodiscard]] PartRasterInterior covering(PartRasterInterior reference_rect) const noexcept;

    PartRaster(const PartRaster&) = delete;
    PartRaster& operator=(const PartRaster&) = delete;

    // The raster as a destination for a primitive: valid while the raster
    // lives and is not shared read-only. Clears the recorded opacity, since
    // the pixels may change through the view, and the opaque interior.
    // A sliced raster has no destination: its view is empty.
    [[nodiscard]] PartRasterView view() noexcept;

    // Records whether every pixel's alpha is 255. The maker calls it after
    // its last write through view(), before sharing the raster; the
    // composite then copies the raster's rows rather than blending them.
    void record_opacity() noexcept;
    // Whether record_opacity found every pixel opaque since the last view().
    [[nodiscard]] bool opaque() const noexcept { return opaque_; }
    // Records `interior` as the raster's opaque interior when it lies inside
    // the raster and every pixel in it has alpha 255 (checked here, one pass
    // that stops at the first row that is not), else records none. The maker
    // calls it after its last write through view(), with the rectangle its
    // geometry promises (a material's box less its corners); the composite
    // then copies those pixels' rows at full opacity instead of blending
    // them, which writes the same bytes (blend study, 2026-11-16).
    void record_opaque_interior(PartRasterInterior interior) noexcept;
    // What record_opaque_interior recorded since the last view(), or empty.
    [[nodiscard]] PartRasterInterior opaque_interior() const noexcept { return opaque_interior_; }
    // A 64-bit digest of the raster's extent, scale and bytes: computed at
    // the first request after the last view() (one pass over the pixels)
    // and kept, so that comparing two rasters' contents costs one compare
    // (DisplayChunk::draws_same_as). Equal digests are taken as equal
    // pixels.
    [[nodiscard]] std::uint64_t content_digest() const noexcept;

    // Borrowed from the raster: the sanitizer tree reports a use after the
    // raster died (the last shared owner let it go). A sliced raster
    // assembles its pixels at the first call and then keeps them for its
    // life: a reader that does not keep them takes a lease() instead. Empty
    // for a sliced raster whose assembly could not allocate (a later call
    // tries again), as lease() answers null then.
    [[nodiscard]] BorrowedSpan<std::uint8_t> pixels() const& noexcept;
    BorrowedSpan<std::uint8_t> pixels() const&& = delete;
    [[nodiscard]] DeviceExtent extent() const noexcept { return extent_; }
    [[nodiscard]] std::size_t row_bytes() const noexcept { return row_bytes_; }
    [[nodiscard]] DeviceScale scale() const noexcept { return scale_; }

private:
    PartRaster(DeviceExtent extent, DeviceScale scale);
    // A sliced raster: no pixels until pixels() is first called.
    PartRaster(std::shared_ptr<const PartRaster> reference, PartRasterSlices slices, DeviceExtent extent);

    // The pixels; for a sliced raster, assembled by the first pixels()
    // call under assembly_mutex_ (assembled_ then set) and kept.
    mutable detail::LendingVector<std::uint8_t> pixels_;
    std::shared_ptr<const PartRaster> reference_{};
    PartRasterSlices slices_{};
    std::size_t held_bytes_{};
    mutable Mutex assembly_mutex_{};
    mutable bool assembled_{};
    DeviceExtent extent_{};
    std::size_t row_bytes_{};
    DeviceScale scale_{};
    bool opaque_{};
    PartRasterInterior opaque_interior_{};
    // The kept content digest and whether it is current (cleared by
    // view(), whose writes may change the pixels). Written by
    // content_digest() on the thread that compares chunks, the window's.
    mutable std::uint64_t content_digest_{};
    mutable bool content_digest_known_{};
};

} // namespace gui_forms

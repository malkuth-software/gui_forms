#pragma once
// Pictures decoded off the thread that wants them (owner decision D4,
// 2026-12-25): a PNG's pixels are made on the process's shared pool, so a
// picture's arrival never stalls a frame, and only what a program asks for
// decodes (SurfaceRoot::load_png_async; a page asks as a picture comes into
// view).
//
// One queue for the process: a thread that waits for decodes, runs them in
// the order they were asked for, one at a time (maximum_decodes_at_once,
// so a page's memory peak is one decode's), on the shared pool
// (AtomicThreadPool::run_shared_in_turn, waiting its turn behind a frame's
// batch instead of taking its workers), and hands each result to its
// delivery on that thread. The delivery posts it to the
// thread that asked (SurfaceRoot's dispatcher), which loads the pixels.
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/resources/types/image_resource_types.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::image {
enum class PngPixelError;
} // namespace gui_forms::image

namespace gui_forms::detail {

// A decoded picture: premultiplied BGRA8 rows of width * 4 bytes, or the
// reason there are none.
struct DecodedPicture final {
    ImageResourceError error{ImageResourceError::none};
    std::uint32_t width{};
    std::uint32_t height{};
    std::vector<std::byte> pixels{};
};

// Where one decode's result goes. deliver runs once, on the queue's thread
// (or the asking thread where there is no queue thread), and must only hand
// the picture on: post it, never touch a window.
class PictureDecodeDelivery : public LibraryAllocated {
public:
    PictureDecodeDelivery() = default;
    PictureDecodeDelivery(const PictureDecodeDelivery&) = default;
    PictureDecodeDelivery& operator=(const PictureDecodeDelivery&) = default;
    PictureDecodeDelivery(PictureDecodeDelivery&&) = default;
    PictureDecodeDelivery& operator=(PictureDecodeDelivery&&) = default;
    virtual ~PictureDecodeDelivery() = default;
    virtual void deliver(DecodedPicture picture) noexcept = 0;
};

// The decode itself, on the calling thread: the file validated against
// `limits` (validate_png), then decoded by the one owned PNG path
// (png_pixels) for a registry resource (iCCP refused, as load_png refuses
// it). Any thread.
[[nodiscard]] DecodedPicture decode_picture(std::span<const std::byte> encoded,
                                            const ImageRegistryLimits& limits) noexcept;

// The registry's error for the owned PNG path's: an image whose chunks
// validated but whose data does not inflate to its rows reads as a file cut
// short (truncated_chunk).
[[nodiscard]] ImageResourceError picture_decode_error(image::PngPixelError error) noexcept;

// One queued decode; `fitted` says whether `fit` applies.
struct PictureJob final {
    std::vector<std::byte> encoded{};
    ImageRegistryLimits limits{};
    PictureFitTarget fit{};
    bool fitted{};
    std::unique_ptr<PictureDecodeDelivery> delivery{};
    DecodedPicture picture{};
};

// The decodes one surface root asked for since its last flush. The root
// owns it (SurfaceRoot's held decodes, made at the first) and only the
// root's thread touches it.
struct PictureDecodeHold final : public LibraryAllocated {
public:
    PictureDecodeHold() = default;
    PictureDecodeHold(const PictureDecodeHold&) = delete;
    PictureDecodeHold& operator=(const PictureDecodeHold&) = delete;

    LibraryVector<PictureJob> jobs{};
};

// Holds a decode of `encoded` in `held` for its next flush, moving it and
// `delivery` in. With `fit`, the picture is decoded to it
// (decode_fitted_picture) instead of at its own size. True when it is the
// first held since the last flush: the caller then arranges a flush (a
// root posts one, a backstop: the end of its dispatcher turn flushes
// first, SurfaceRoot::drain_posted_work), so every picture asked for in one
// turn, such as several files that arrived together, goes to the queue
// together, before that turn's frame, in the order they were asked for.
[[nodiscard]] bool hold_picture_decode(PictureDecodeHold& held, std::vector<std::byte>& encoded,
                                       const ImageRegistryLimits& limits, const PictureFitTarget* fit,
                                       std::unique_ptr<PictureDecodeDelivery>& delivery);
// Queues every decode `held` holds as one batch and returns at once.
// Where the process cannot run the queue's thread (an Emscripten build
// without threads, a host that refuses one), decodes them here instead,
// one after another, each handed to its delivery. On the thread that held
// them.
void flush_picture_decodes(PictureDecodeHold& held) noexcept;

} // namespace gui_forms::detail

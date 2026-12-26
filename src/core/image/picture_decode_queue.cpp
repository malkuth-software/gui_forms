#include "picture_decode_queue.hpp"
#include "picture_fit.hpp"
#include "png_pixels.hpp"
#include "../threading/start_thread.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/threading.hpp"
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <new>
#include <span>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms::detail {

ImageResourceError picture_decode_error(const image::PngPixelError error) noexcept {
    switch (error) {
    case image::PngPixelError::none: return ImageResourceError::none;
    case image::PngPixelError::unsupported_color_profile: return ImageResourceError::unsupported_color_profile;
    case image::PngPixelError::invalid_color_metadata: return ImageResourceError::invalid_color_metadata;
    case image::PngPixelError::allocation_failed: return ImageResourceError::allocation_failed;
    case image::PngPixelError::insufficient_storage: return ImageResourceError::allocation_failed;
    case image::PngPixelError::invalid_argument:
    case image::PngPixelError::decode_failed: break;
    }
    // The chunks validated, so the image data itself does not inflate to
    // its rows: as a file cut short reads.
    return ImageResourceError::truncated_chunk;
}

namespace {

// One queued decode; `fitted` says whether `fit` applies.
struct PictureJob final {
    std::vector<std::byte> encoded{};
    ImageRegistryLimits limits{};
    PictureFitTarget fit{};
    bool fitted{};
    std::unique_ptr<PictureDecodeDelivery> delivery{};
    DecodedPicture picture{};
};

void decode_job(void* const context) noexcept {
    PictureJob& job = *static_cast<PictureJob*>(context);
    job.picture = job.fitted ? decode_fitted_picture(job.encoded, job.limits, job.fit)
                             : decode_picture(job.encoded, job.limits);
    // The file is done with; its bytes go before the delivery posts.
    job.encoded = {};
}

// The process's queue. The mutex guards `waiting`, `started` and
// `refused`; the thread owns each batch it has taken.
class PictureQueue final : public LibraryAllocated {
public:
    PictureQueue() = default;
    PictureQueue(const PictureQueue&) = delete;
    PictureQueue& operator=(const PictureQueue&) = delete;

    // Moves `job` in and returns true, or leaves it as it was.
    bool push(PictureJob& job) {
        {
            const stxlib::ScopedLock lock(mutex_);
            if (refused_) {
                return false;
            }
            if (!started_) {
                try {
                    thread_ = start_library_thread(&PictureQueue::thread_main, this,
                                                   "the picture decode queue could not start its thread");
                } catch (const std::exception&) {
                    refused_ = true;
                    return false;
                }
                started_ = true;
            }
            waiting_.push_back(std::move(job));
        }
        wake_.notify_one();
        return true;
    }

private:
    static bool work_waiting(const void* const context) noexcept {
        const PictureQueue& queue = *static_cast<const PictureQueue*>(context);
        return !queue.waiting_.empty();
    }

    static void thread_main(const stxlib::StopSignal& stop, void* const context) noexcept {
        // The queue lives for the process (rule 1): the thread waits for
        // work until the process ends it.
        static_cast<void>(stop);
        call_failing_fast("picture_decode_queue.thread", &PictureQueue::run, *static_cast<PictureQueue*>(context));
    }

    void run() {
        std::vector<PictureJob> batch{};
        std::vector<AtomicTask> tasks{};
        for (;;) {
            {
                stxlib::ScopedLock lock(mutex_);
                wake_.wait(lock, &PictureQueue::work_waiting, this);
                batch.swap(waiting_);
            }
            tasks.clear();
            tasks.reserve(batch.size());
            for (PictureJob& job : batch) {
                tasks.push_back(AtomicTask{&decode_job, &job});
            }
            // Side by side on the shared pool, in turn behind a frame's
            // batch; here, one after another, where it has no workers.
            static_cast<void>(AtomicThreadPool::run_shared_in_turn(tasks));
            for (PictureJob& job : batch) {
                (*job.delivery).deliver(std::move(job.picture));
            }
            batch.clear();
        }
    }

    stxlib::Mutex mutex_;
    stxlib::ConditionVariable wake_;
    std::vector<PictureJob> waiting_{};
    bool started_{};
    bool refused_{};
    stxlib::Thread thread_{};
};

PictureQueue& picture_queue() {
    // Never destroyed (rule 1: process termination releases none of our state).
    static ProcessStatic<PictureQueue> queue{};
    return queue.get();
}

} // namespace

DecodedPicture decode_picture(const std::span<const std::byte> encoded, const ImageRegistryLimits& limits) noexcept {
    DecodedPicture result{};
    const PngValidationResult valid = validate_png(encoded, limits);
    if (!valid) {
        result.error = valid.error;
        return result;
    }
    const std::uint32_t width = valid.metadata.width;
    const std::uint32_t height = valid.metadata.height;
    try {
        image::PngPixelRequest request{};
        request.limits = image::png_limits_for_image(width, height, encoded.size());
        request.target = {image::PixelOrder::bgra, image::PixelAlpha::premultiplied};
        request.purpose = image::PngPixelPurpose::resource;
        const std::size_t row_bytes = static_cast<std::size_t>(width) * 4U;
        result.pixels.resize(row_bytes * static_cast<std::size_t>(height));
        image::PngPixelDecoder decoder{};
        const image::PngPixelResult decoded = decoder.decode(encoded, request, result.pixels, row_bytes);
        result.error = picture_decode_error(decoded.error);
        if (result.error == ImageResourceError::none && (decoded.width != width || decoded.height != height)) {
            result.error = ImageResourceError::truncated_chunk;
        }
    } catch (const std::bad_alloc&) {
        result.error = ImageResourceError::allocation_failed;
    }
    if (result.error != ImageResourceError::none) {
        result.pixels = {};
        return result;
    }
    result.width = width;
    result.height = height;
    return result;
}

namespace {

bool queue_job(PictureJob& job, std::vector<std::byte>& encoded, std::unique_ptr<PictureDecodeDelivery>& delivery) {
    job.encoded = std::move(encoded);
    job.delivery = std::move(delivery);
    PictureQueue& queue = picture_queue();
    if (!queue.push(job)) {
        // Refused: the file and the delivery go back to the caller.
        encoded = std::move(job.encoded);
        delivery = std::move(job.delivery);
        return false;
    }
    return true;
}

} // namespace

bool queue_picture_decode(std::vector<std::byte>& encoded, const ImageRegistryLimits& limits,
                          std::unique_ptr<PictureDecodeDelivery>& delivery) {
    PictureJob job{};
    job.limits = limits;
    const bool queued = queue_job(job, encoded, delivery);
    return queued;
}

bool queue_picture_decode(std::vector<std::byte>& encoded, const ImageRegistryLimits& limits,
                          const PictureFitTarget& fit, std::unique_ptr<PictureDecodeDelivery>& delivery) {
    PictureJob job{};
    job.limits = limits;
    job.fit = fit;
    job.fitted = true;
    const bool queued = queue_job(job, encoded, delivery);
    return queued;
}

} // namespace gui_forms::detail

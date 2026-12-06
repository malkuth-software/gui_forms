#pragma once

#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <stxlib/detail/batch_queue.hpp>
#include <stxlib/threads.hpp>

#include <memory>

// Internal: a registry's identity for owners of its images that may
// outlive it (a compiled theme, which removes its images when released).

namespace gui_forms::detail {

// Names the registry holding a set of images: it follows the images when
// the registry is moved and is released when the registry is destroyed or
// a move assignment replaces its images.
//
// Threads: `registry` is the owner thread's alone (the thread that made
// this, the registry's). An owner of images released on another thread (a
// theme dropped by a window thread or a sub-surface) cannot remove its
// image there: release queues the removal, and the registry's thread
// applies it before its next publication (ImageRegistry::apply_released,
// called by ApplicationResources::refresh_images).
// One image removal queued from another thread: the node of the
// liveness' batch queue (stxlib::detail::BatchQueue, the security rounds'
// lock-free MPSC queue). Made with the owner of the image (a theme's image
// lease), so queuing it allocates nothing; while queued it holds itself
// (`queued`), and the registry's thread releases it once applied.
struct ReleasedImage final {
    ImageId image{};
    ReleasedImage* batch_next{};
    std::shared_ptr<ReleasedImage> queued{};
};

struct ImageRegistryLiveness final {
    explicit ImageRegistryLiveness(ImageRegistry* const held) noexcept
        : registry(held), owner(stxlib::current_thread()) {}
    ImageRegistryLiveness(const ImageRegistryLiveness&) = delete;
    ImageRegistryLiveness& operator=(const ImageRegistryLiveness&) = delete;
    // Releases what is still queued. The last owner runs it, after every
    // lease that pushed let go of its lock on this, so no push races it.
    ~ImageRegistryLiveness();

    // Removes `removal`'s image from the registry now on the owner thread,
    // else queues it for that thread (lock-free, allocating nothing).
    void release(const std::shared_ptr<ReleasedImage>& removal) noexcept;
    // The removals queued from other threads, applied (owner thread: the
    // queue's one consumer).
    void apply_released() noexcept;

    ImageRegistry* registry{};
    const ThreadId owner;
    stxlib::detail::BatchQueue<ReleasedImage> released{};
};

struct ImageRegistryAccess final {
    // A weak handle that locks to `registry`'s liveness while its images
    // live. Made on, and naming, the registry's thread.
    [[nodiscard]] static std::weak_ptr<ImageRegistryLiveness> liveness(ImageRegistry& registry);
    // Applies the removals queued from other threads (owner thread).
    static void apply_released(ImageRegistry& registry);
};

} // namespace gui_forms::detail

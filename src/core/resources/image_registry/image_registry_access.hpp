#pragma once

#include "gui_forms/resources/image_registry/image_registry.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <stxlib/thread_safety.hpp>
#include <stxlib/threads.hpp>

#include <atomic>
#include <memory>
#include <vector>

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
struct ImageRegistryLiveness final {
    explicit ImageRegistryLiveness(ImageRegistry* const held) noexcept
        : registry(held), owner(stxlib::current_thread()) {}

    // Removes `image` from the registry now on the owner thread, else
    // queues the removal for it. A queue that cannot grow fails fast: the
    // caller is a destructor, and a lost removal would hold the image for
    // the registry's life.
    void release(ImageId image) noexcept;
    // The removals queued from other threads, taken (owner thread).
    [[nodiscard]] std::vector<ImageId> take_released() STXLIB_EXCLUDES(mutex);

    ImageRegistry* registry{};
    const ThreadId owner;
    stxlib::Mutex mutex{};
    std::vector<ImageId> released STXLIB_GUARDED_BY(mutex){};
    // Whether `released` may hold an entry: a hint the owner reads with no
    // lock before it takes.
    std::atomic<bool> released_pending{false};
};

struct ImageRegistryAccess final {
    // A weak handle that locks to `registry`'s liveness while its images
    // live. Made on, and naming, the registry's thread.
    [[nodiscard]] static std::weak_ptr<ImageRegistryLiveness> liveness(ImageRegistry& registry);
    // Applies the removals queued from other threads (owner thread).
    static void apply_released(ImageRegistry& registry);
};

} // namespace gui_forms::detail

// The largest screen the process has seen, and whether windows sit in page
// elements (screen_extent.hpp). Relaxed atomics, each only raised or set: a raster reads them when it first reserves,
// and a stale read reserves for a smaller screen, which costs one move of
// the raster's block if a window ever outgrows it.

#include "screen_extent.hpp"

#include <atomic>

namespace gui_forms::detail {

namespace {

constinit std::atomic<double> largest_width{1920.0};
constinit std::atomic<double> largest_height{1080.0};
constinit std::atomic<bool> in_page_elements{false};

void raise(std::atomic<double>& largest, const double value) noexcept {
    double known = largest.load(std::memory_order_relaxed);
    bool raised = false;
    while (!raised && value > known) {
        // A failed exchange reloads `known`; a larger value noted meanwhile ends the loop.
        raised = largest.compare_exchange_weak(known, value, std::memory_order_relaxed);
    }
}

} // namespace

void note_screen_size(const Size logical) noexcept {
    if (logical.width > 0.0) raise(largest_width, logical.width);
    if (logical.height > 0.0) raise(largest_height, logical.height);
}

void note_windows_in_page_elements() noexcept { in_page_elements.store(true, std::memory_order_relaxed); }

bool windows_in_page_elements() noexcept {
    const bool result = in_page_elements.load(std::memory_order_relaxed);
    return result;
}

Size largest_screen_size() noexcept {
    const Size result{largest_width.load(std::memory_order_relaxed), largest_height.load(std::memory_order_relaxed)};
    return result;
}

} // namespace gui_forms::detail

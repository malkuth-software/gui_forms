// The core fonts' start (core_font_start.hpp).

#include "core_font_start.hpp"

#include <atomic>
#include <memory>
#include <utility>

namespace gui_forms::detail {
namespace {

std::atomic<CoreFontSource>& installed_source() noexcept {
    // Trivially destructible: an atomic function pointer.
    static std::atomic<CoreFontSource> value{nullptr};
    return value;
}

} // namespace

void install_core_font_source(const CoreFontSource source) noexcept {
    installed_source().store(source, std::memory_order_release);
}

std::unique_ptr<CoreFontStart> CoreFontStart::start() {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    // No threads: every face is decoded on its first request.
    std::unique_ptr<CoreFontStart> none{};
    return none;
#else
    std::unique_ptr<CoreFontStart> started{};
    const CoreFontSource source = installed_source().load(std::memory_order_acquire);
    if (source == nullptr) return started;
    std::shared_ptr<BundledFontSet> fonts = (*source)();
    if (!fonts) return started;
    started.reset(new CoreFontStart(std::move(fonts)));
    return started;
#endif
}

CoreFontStart::CoreFontStart(std::shared_ptr<BundledFontSet> fonts) : fonts_(std::move(fonts)) {
    worker_ = std::make_unique<Worker>(&CoreFontStart::decode, static_cast<void*>(fonts_.get()));
}

// The worker's destructor requests its cancellation and joins it.
CoreFontStart::~CoreFontStart() = default;

void CoreFontStart::decode(const CancellationFlag& cancellation, void* const context) {
    BundledFontSet& fonts = *static_cast<BundledFontSet*>(context);
    fonts.decode_core_faces(cancellation);
}

} // namespace gui_forms::detail

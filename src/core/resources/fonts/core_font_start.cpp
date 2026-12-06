// The core fonts' start (core_font_start.hpp).

#include "core_font_start.hpp"

#include "../../failure/fail_fast.hpp"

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
    std::unique_ptr<CoreFontStart> started{};
    const CoreFontSource source = installed_source().load(std::memory_order_acquire);
    if (source == nullptr) return started;
    std::shared_ptr<BundledFontSet> fonts = (*source)();
    if (!fonts) return started;
    started.reset(new CoreFontStart(std::move(fonts)));
    (*started).publish();
    return started;
}

CoreFontStart::CoreFontStart(std::shared_ptr<BundledFontSet> fonts) : fonts_(std::move(fonts)) {}

CoreFontStart::~CoreFontStart() {
    cancellation_.request();
    batch_.finish();
}

void CoreFontStart::finish() noexcept { batch_.finish(); }

// The tasks: one per eager group the start claimed, or one for a directory set's required
// faces; nothing when a request or the start-up check claimed the groups first.
void CoreFontStart::publish() {
    BundledFontSet& fonts = *fonts_;
    const std::uint32_t groups = fonts.core_group_count();
    if (groups == 0U) {
        tasks_.push_back(DecodeTask{.start = this, .ordinal = 0U, .directory = true});
    } else if (fonts.claim_core_groups()) {
        tasks_.reserve(groups);
        for (std::uint32_t ordinal = 0U; ordinal < groups; ++ordinal) {
            tasks_.push_back(DecodeTask{.start = this, .ordinal = ordinal, .directory = false});
        }
    }
    if (tasks_.empty()) return;
    entries_.reserve(tasks_.size());
    for (DecodeTask& task : tasks_) entries_.push_back(AtomicTask{.entry = &CoreFontStart::run_task, .context = &task});
    batch_ = AtomicThreadPool::begin_shared(entries_);
}

// A pool task: its decode behind the fail-fast gate (an exception on a worker ends the
// process), unless the start was cancelled first.
void CoreFontStart::run_task(void* const context) noexcept {
    DecodeTask& task = *static_cast<DecodeTask*>(context);
    if ((*task.start).cancellation_.requested()) return;
    gui_forms::detail::call_failing_fast("core_font_start.decode", &CoreFontStart::decode, task);
}

void CoreFontStart::decode(DecodeTask& task) {
    BundledFontSet& fonts = *(*task.start).fonts_;
    if (task.directory) {
        fonts.decode_core_faces((*task.start).cancellation_);
        return;
    }
    fonts.decode_core_group(task.ordinal);
}

} // namespace gui_forms::detail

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
    if (source == nullptr) {
        return started;
    }
    std::shared_ptr<BundledFontSet> fonts = (*source)();
    if (!fonts) {
        return started;
    }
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

// The batch: one helper per further decode worker, then the leader, last. STXlib's pool claims
// a batch's tasks highest index first, the last task alone and run at once (AtomicPool's
// "Claim order" contract, thread_pool.hpp): the leader starts before any helper can hold a
// worker, so helpers never fill every worker while the leader waits unclaimed, however few
// workers the pool has. A helper that starts after the leader ended the crew returns at once.
// Checked: proofs/genmc/gui_forms_core_decode_crew.c (obligation
// core_decode_crew_never_deadlocks, bundled_font_set.ic.toml).
void CoreFontStart::publish() {
    const std::uint32_t helpers = BundledFontSet::core_decode_helpers();
    entries_.reserve(1U + helpers);
    for (std::uint32_t helper = 0U; helper < helpers; ++helper) {
        entries_.push_back(AtomicTask{.entry = &CoreFontStart::help, .context = &crew_});
    }
    entries_.push_back(AtomicTask{.entry = &CoreFontStart::lead, .context = this});
    batch_ = AtomicThreadPool::begin_shared(entries_);
}

// The leader's task: its decode behind the fail-fast gate (an exception on a worker ends the
// process). A cancelled start still ends the crew (lead_core_decode returns at once).
void CoreFontStart::lead(void* const context) noexcept {
    CoreFontStart& start = *static_cast<CoreFontStart*>(context);
    gui_forms::detail::call_failing_fast("core_font_start.decode", &CoreFontStart::lead_decode, start);
}

void CoreFontStart::lead_decode(CoreFontStart& start) {
    (*start.fonts_).lead_core_decode(start.crew_, start.cancellation_);
}

void CoreFontStart::help(void* const context) noexcept {
    BundledFontSet::help_core_decode(*static_cast<CoreDecodeCrew*>(context));
}

} // namespace gui_forms::detail

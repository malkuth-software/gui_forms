#include "gui_forms/content/frame_sink/content_frame_sink.hpp"

#include "../channel/content_channel.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <stxlib/clocks.hpp>
#include <stxlib/managed_thread.hpp>
#include <stxlib/stop_token.hpp>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms {

namespace {

// What wait_for_request waits for, read under the request mutex: a newer
// request, the revocation or the stop.
struct RequestWait final {
    const detail::ContentChannel* channel{};
    std::uint64_t seen_generation{};
};

bool request_wait_over(const void* const context) noexcept {
    const RequestWait& wait = *static_cast<const RequestWait*>(context);
    const detail::ContentChannel& channel = *wait.channel;
    return channel.request.generation > wait.seen_generation || channel.revoked.load(std::memory_order_acquire) ||
           channel.stop.stop_requested();
}

} // namespace

ContentFrameSink::ContentFrameSink(std::shared_ptr<detail::ContentChannel> channel) noexcept
    : channel_(std::move(channel)) {}

ContentPublishResult ContentFrameSink::publish(const ContentFrame& frame) {
    if (!channel_) {
        return ContentPublishResult::revoked;
    }
    // A frame is a heartbeat (a ManagedThread's heartbeat budget), and what
    // the publication keeps is read by the interface, so it is the process
    // heap's (content_execution.hpp).
    stxlib::ManagedThread::heartbeat();
    const stxlib::ProcessHeapScope process_heap;
    const ContentPublishResult result = detail::publish_content_frame(*channel_, frame);
    return result;
}

void ContentFrameSink::heartbeat() noexcept {
    if (!channel_) {
        return;
    }
    stxlib::ManagedThread::heartbeat();
    detail::record_content_heartbeat(*channel_);
}

ContentSemanticsResult ContentFrameSink::publish_semantics(ContentSemantics semantics) {
    if (!channel_) {
        return ContentSemanticsResult::revoked;
    }
    // Kept for the interface: on a ManagedThread copied to the process heap
    // (content_execution.hpp), the arena's copy released.
    std::optional<stxlib::ProcessHeapScope> process_heap{};
    if (stxlib::ManagedThread::on_managed_thread()) {
        process_heap.emplace();
        ContentSemantics owned(semantics);
        semantics = std::move(owned);
    }
    const ContentSemanticsResult result = detail::publish_content_semantics(*channel_, std::move(semantics));
    return result;
}

ContentRequest ContentFrameSink::request() const noexcept {
    if (!channel_) {
        return ContentRequest{};
    }
    const stxlib::ScopedLock lock((*channel_).request_mutex);
    const ContentRequest result = (*channel_).request;
    return result;
}

ContentRequest ContentFrameSink::wait_for_request(std::uint64_t seen_generation,
                                                  std::chrono::milliseconds timeout) const {
    if (!channel_) {
        return ContentRequest{};
    }
    detail::ContentChannel& channel = *channel_;
    const RequestWait wait{.channel = &channel, .seen_generation = seen_generation};
    stxlib::ScopedLock lock(channel.request_mutex);
    // The revocation and the stop are read under the lock their setters take
    // before they notify (content_channel.cpp), so no wake is lost. A timeout
    // returns the request as it stands.
    static_cast<void>(channel.request_changed.wait_for(lock, &request_wait_over, &wait,
                                                       stxlib::Duration::milliseconds(timeout.count())));
    const ContentRequest result = channel.request;
    return result;
}

bool ContentFrameSink::revoked() const noexcept {
    if (!channel_) {
        return true;
    }
    const bool result = (*channel_).revoked.load(std::memory_order_acquire);
    return result;
}

stxlib::StopToken ContentFrameSink::stop_token() const noexcept {
    if (!channel_) {
        return stxlib::StopToken{};
    }
    stxlib::StopToken token = (*channel_).stop.token();
    return token;
}

bool ContentFrameSink::stop_requested() const noexcept {
    if (!channel_) {
        return false;
    }
    const bool result = (*channel_).stop.stop_requested();
    return result;
}

ContentSurfaceStatistics ContentFrameSink::statistics() const noexcept {
    if (!channel_) {
        return ContentSurfaceStatistics{};
    }
    const ContentSurfaceStatistics result = detail::content_channel_statistics(*channel_);
    return result;
}

} // namespace gui_forms

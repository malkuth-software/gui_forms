#include "function_trace_summary.hpp"

#include <stxlib/images.hpp>
#include <stxlib/tracing.hpp>
#include <stxlib/view.hpp>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_map>

namespace gui_forms::detail {

namespace {

struct OpenCall final {
    std::uintptr_t function{0U};
    std::uint64_t began{0U};
    // Ticks inside the traced functions it called.
    std::uint64_t inner{0U};
    std::uint64_t waited{0U};
};

struct Tally final {
    std::uint64_t calls{0U};
    std::uint64_t total{0U};
    std::uint64_t own{0U};
    std::uint64_t waited{0U};
    std::uint64_t longest{0U};
    bool muted{false};
};

using Tallies = std::unordered_map<std::uintptr_t, Tally>;
using CallCounts = std::unordered_map<std::uintptr_t, std::uint64_t>;

// The most own time first, then by address.
bool more_own_time(const TracedFunction& left, const TracedFunction& right) noexcept {
    return left.own_microseconds != right.own_microseconds ? left.own_microseconds > right.own_microseconds
                                                           : left.address < right.address;
}

// The most calls first, then by address.
bool more_calls(const CountedFunction& left, const CountedFunction& right) noexcept {
    return left.calls != right.calls ? left.calls > right.calls : left.address < right.address;
}

// One thread's events, oldest first. The first may end calls whose entries
// are no longer kept, and the last may leave calls open: neither is timed.
void tally_thread(const stxlib::trace::TraceEvent* const events, const std::size_t count, Tallies& tallies) {
    std::vector<OpenCall> open{};
    std::uint64_t wait_began{0U};
    for (std::size_t index = 0U; index < count; ++index) {
        const stxlib::trace::TraceEvent& event = events[index];
        // Until the wait ends, what runs is the wait itself.
        if (wait_began != 0U && event.kind != stxlib::trace::TraceEventKind::resumed) {
            continue;
        }
        if (event.kind == stxlib::trace::TraceEventKind::entered) {
            open.push_back(OpenCall{event.function, event.ticks, 0U, 0U});
            continue;
        }
        if (event.kind == stxlib::trace::TraceEventKind::muted) {
            tallies[event.function].muted = true;
            continue;
        }
        if (event.kind == stxlib::trace::TraceEventKind::waiting) {
            wait_began = event.ticks;
            continue;
        }
        if (event.kind == stxlib::trace::TraceEventKind::resumed) {
            if (wait_began != 0U && !open.empty()) {
                open.back().waited += event.ticks - wait_began;
            }
            wait_began = 0U;
            continue;
        }
        if (open.empty() || open.back().function != event.function) {
            continue;
        }
        const OpenCall call = open.back();
        open.pop_back();
        const std::uint64_t took = event.ticks - call.began;
        Tally& tally = tallies[call.function];
        ++tally.calls;
        tally.total += took;
        tally.own += took - std::min(took, call.inner + call.waited);
        tally.waited += call.waited;
        tally.longest = std::max(tally.longest, took);
        if (!open.empty()) {
            open.back().inner += took;
        }
    }
}

std::string function_name(const std::uintptr_t address) {
    std::array<char, 512U> image{};
    std::array<char, 1024U> symbol{};
    const stxlib::OperationResult<stxlib::AddressDescription> described =
        stxlib::describe_address(address, stxlib::MutableView<char>(image.data(), image.size()),
                                 stxlib::MutableView<char>(symbol.data(), symbol.size()));
    std::array<char, 32U> offset{};
    if (described.failed()) {
        static_cast<void>(std::snprintf(offset.data(), offset.size(), "0x%" PRIxPTR, address));
        return std::string(offset.data());
    }
    const stxlib::AddressDescription& known = *described.value();
    if (known.symbol_name.count() != 0U) {
        std::array<char, 1024U> shown{};
        const stxlib::View<char> name =
            stxlib::symbol_for_display(known.symbol_name, stxlib::MutableView<char>(shown.data(), shown.size()));
        return std::string(name.data(), static_cast<std::size_t>(name.count()));
    }
    const std::string_view path(known.image_name.data(), static_cast<std::size_t>(known.image_name.count()));
    const std::size_t separator = path.find_last_of("/\\");
    static_cast<void>(std::snprintf(offset.data(), offset.size(), "+0x%" PRIxPTR, address - known.image_base));
    std::string name(separator == std::string_view::npos ? path : path.substr(separator + 1U));
    name += offset.data();
    return name;
}

} // namespace

FunctionTraceSummary summarize_function_trace() {
    FunctionTraceSummary summary{};
    const stxlib::trace::TraceClock clock = stxlib::trace::trace_clock();
    if (clock.now_ticks <= clock.begin_ticks) {
        return summary;
    }
    summary.tracing = true;
    const double microseconds_per_tick = static_cast<double>(clock.now_nanoseconds - clock.begin_nanoseconds) / 1000.0 /
                                         static_cast<double>(clock.now_ticks - clock.begin_ticks);
    const std::size_t capacity = stxlib::trace::trace_event_capacity;
    const std::unique_ptr<stxlib::trace::TraceEvent[]> events = std::make_unique<stxlib::trace::TraceEvent[]>(capacity);
    Tallies tallies{};
    const std::unique_ptr<stxlib::trace::TraceCount[]> counts =
        std::make_unique<stxlib::trace::TraceCount[]>(stxlib::trace::trace_count_capacity);
    CallCounts calls{};
    std::uint64_t oldest = clock.now_ticks;
    std::uint64_t newest = clock.begin_ticks;
    for (std::size_t place = 0U; place < stxlib::trace::trace_thread_capacity; ++place) {
        const stxlib::trace::TraceThreadReading reading = stxlib::trace::read_trace_thread(
            place, stxlib::MutableView<stxlib::trace::TraceEvent>(events.get(), capacity));
        if (reading.recorded == 0U) {
            continue;
        }
        ++summary.threads;
        const std::size_t known = stxlib::trace::read_trace_counts(
            place, stxlib::MutableView<stxlib::trace::TraceCount>(counts.get(), stxlib::trace::trace_count_capacity));
        for (std::size_t index = 0U; index < known; ++index) {
            calls[counts[index].function] += counts[index].calls;
            summary.calls += counts[index].calls;
        }
        summary.events_recorded += reading.recorded;
        summary.events_read += reading.given;
        if (reading.given == 0U) {
            continue;
        }
        const std::span<const stxlib::trace::TraceEvent> given(events.get(), reading.given);
        oldest = std::min<std::uint64_t>(oldest, given.front().ticks);
        newest = std::max<std::uint64_t>(newest, given.back().ticks);
        tally_thread(events.get(), reading.given, tallies);
    }
    if (newest > oldest) {
        summary.span_microseconds = static_cast<double>(newest - oldest) * microseconds_per_tick;
    }
    summary.functions.reserve(tallies.size());
    for (const Tallies::value_type& entry : tallies) {
        const Tally& tally = entry.second;
        summary.functions.push_back(TracedFunction{entry.first, tally.calls,
                                                   static_cast<double>(tally.total) * microseconds_per_tick,
                                                   static_cast<double>(tally.own) * microseconds_per_tick,
                                                   static_cast<double>(tally.waited) * microseconds_per_tick,
                                                   static_cast<double>(tally.longest) * microseconds_per_tick, tally.muted});
    }
    std::sort(summary.functions.begin(), summary.functions.end(), &more_own_time);
    summary.counted.reserve(calls.size());
    for (const CallCounts::value_type& entry : calls) {
        summary.counted.push_back(CountedFunction{entry.first, entry.second});
    }
    std::sort(summary.counted.begin(), summary.counted.end(), &more_calls);
    return summary;
}

std::string function_trace_text(const FunctionTraceSummary& summary, const std::size_t limit) {
    if (!summary.tracing) {
        return "not tracing: launch with GUI_FORMS_DIAGNOSTICS=functions, in a build whose compiler traces\n";
    }
    std::array<char, 200U> line{};
    static_cast<void>(std::snprintf(line.data(), line.size(),
                                    "%" PRIu64 " threads, %" PRIu64 " events recorded, %" PRIu64
                                    " read over %.1f ms, %zu functions\n",
                                    summary.threads, summary.events_recorded, summary.events_read,
                                    summary.span_microseconds / 1000.0, summary.functions.size()));
    std::string text(line.data());
    text += "own ms, waited ms, total ms, longest ms, calls, function\n";
    const std::size_t count = std::min(limit, summary.functions.size());
    for (std::size_t index = 0U; index < count; ++index) {
        const TracedFunction& function = summary.functions[index];
        static_cast<void>(std::snprintf(line.data(), line.size(), "%.3f, %.3f, %.3f, %.3f, %" PRIu64 "%s, ",
                                        function.own_microseconds / 1000.0, function.waited_microseconds / 1000.0,
                                        function.total_microseconds / 1000.0,
                                        function.longest_microseconds / 1000.0, function.calls,
                                        function.muted ? " (muted)" : ""));
        text += line.data();
        text += function_name(function.address);
        text += '\n';
    }
    static_cast<void>(std::snprintf(line.data(), line.size(), "\n%" PRIu64 " calls of %zu functions in the run\ncalls, function\n",
                                    summary.calls, summary.counted.size()));
    text += line.data();
    for (std::size_t index = 0U; index < std::min(limit, summary.counted.size()); ++index) {
        static_cast<void>(std::snprintf(line.data(), line.size(), "%" PRIu64 ", ", summary.counted[index].calls));
        text += line.data();
        text += function_name(summary.counted[index].address);
        text += '\n';
    }
    return text;
}

} // namespace gui_forms::detail

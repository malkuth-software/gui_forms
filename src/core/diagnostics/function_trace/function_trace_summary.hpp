#pragma once

// What a function trace (stxlib/tracing.hpp) says, by function: how often
// each ran and how long it took, on every thread, over the events the trace
// still keeps.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gui_forms::detail {

struct TracedFunction final {
    std::uintptr_t address{0U};
    std::uint64_t calls{0U};
    // From entry to end; a call inside another call of the same function
    // counts in both.
    double total_microseconds{0.0};
    // At work: without the traced functions it called and its waits.
    double own_microseconds{0.0};
    // In waits it made itself.
    double waited_microseconds{0.0};
    double longest_microseconds{0.0};
    // Called more often in one frame than the limit; later calls are missing.
    bool muted{false};
};

struct CountedFunction final {
    std::uintptr_t address{0U};
    std::uint64_t calls{0U};
};

struct FunctionTraceSummary final {
    bool tracing{false};
    std::uint64_t threads{0U};
    std::uint64_t events_recorded{0U};
    std::uint64_t events_read{0U};
    // From the oldest event read to the newest.
    double span_microseconds{0.0};
    // Most own time first.
    std::vector<TracedFunction> functions{};
    // Every call of the run, the muted and overwritten ones too; most first.
    std::uint64_t calls{0U};
    std::vector<CountedFunction> counted{};
};

[[nodiscard]] FunctionTraceSummary summarize_function_trace();

// The summary as lines, at most `limit` functions by
// own time and as many by calls. A function is named by
// its name in the source where the host knows its symbol, else by its image and the offset
// in it, which a debugger resolves.
[[nodiscard]] std::string function_trace_text(const FunctionTraceSummary& summary, std::size_t limit);

} // namespace gui_forms::detail

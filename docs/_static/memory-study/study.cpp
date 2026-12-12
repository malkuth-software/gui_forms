// Time the synchronous portion of closing an attached window without a native host.
// Also compare the same indexed reads with and without a borrow stamp.
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/control/stable_id/stable_id.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/borrow/borrowed_view/borrowed_view.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace {
using namespace gui_forms;
using Clock = std::chrono::steady_clock;
using Element = std::uint32_t;
constexpr std::size_t count = 4096;
constexpr std::size_t sweeps = 256;

template <class Range>
[[gnu::noinline]] std::uint64_t sum(const Range& values, std::size_t start) {
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        total += values[(start + i * 131) % count];
    }
    return total;
}

template <class Range>
double read_cost(const Range& values) {
    std::uint64_t total = 0;
    const Clock::time_point start = Clock::now();
    for (std::size_t i = 0; i < sweeps; ++i) {
        total += sum(values, i);
    }
    const Clock::time_point finish = Clock::now();
    if (total != sweeps * count * (count - 1) / 2) {
        std::abort();
    }
    const std::chrono::duration<double, std::nano> duration = finish - start;
    return duration.count() / (sweeps * count);
}

void teardown(std::size_t groups, bool keep, int run) {
    Control::Ptr root = make_control<Control>(StableId("document"));
    for (std::size_t g = 0; g < groups; ++g) {
        const Control::Ptr group = make_control<Control>(StableId("group" + std::to_string(g)));
        for (std::size_t i = 0; i < 64; ++i) {
            (*group).add_child(make_control<Control>(StableId("item" + std::to_string(64 * g + i))));
        }
        (*root).add_child(group);
    }
    std::unique_ptr<Window> window = std::make_unique<Window>(root, Size{960.0, 640.0});
    std::weak_ptr<Control> observer = root;
    if (!keep) {
        root.reset();
    }
    const Clock::time_point start = Clock::now();
    window.reset();
    const Clock::time_point detached = Clock::now();
    if (observer.expired() == keep) {
        std::abort();
    }
    const Clock::time_point before = Clock::now();
    root.reset();
    const Clock::time_point released = Clock::now();
    if (!observer.expired()) {
        std::abort();
    }
    std::printf("close,%d,%zu,%d,%.6f,%.6f\n", run, 1 + 65 * groups, keep ? 1 : 0,
                std::chrono::duration<double, std::milli>(detached - start).count(),
                std::chrono::duration<double, std::milli>(released - before).count());
}
}

int main() {
    std::printf("size,plain_span,%zu,borrowed_span,%zu,vector,%zu,lending_vector,%zu,control,%zu,window,%zu\n",
        sizeof(std::span<const Element>), sizeof(BorrowedSpan<Element>), sizeof(std::vector<Element>),
        sizeof(detail::LendingVector<Element>), sizeof(Control), sizeof(Window));
#if GUI_FORMS_CHECKED_BORROWS
    std::printf("size,stamp,%zu,state,%zu\n",sizeof(detail::BorrowStamp), sizeof(detail::BorrowOwnerState));
#endif
    detail::LendingVector<Element> values(count);
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<Element>(i);
    }
    const BorrowedSpan<Element> loan = detail::lend_view(values);
    const std::span<const Element> raw = loan;
    for (int i = -2; i < 21; ++i) {
        double a{};
        double b{};
        if (i % 2 == 0) {
            a = read_cost(raw);
            b = read_cost(loan);
        } else {
            b = read_cost(loan);
            a = read_cost(raw);
        }
        std::printf("read,%d,%.5f,%.5f\n", i, a, b);
    }
    for (int i = -2; i < 21; ++i) {
        for (std::size_t groups : {1U, 16U, 64U}) {
            teardown(groups, i % 2 == 0, i);
            teardown(groups, i % 2 != 0, i);
        }
        std::fflush(stdout);
    }
}

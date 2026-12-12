// Proves the post-start-up measurement counts and places library
// allocations (include/gui_forms/allocation/allocation_sites/
// allocation_sites.hpp; STXC G2). Built only when GUI_FORMS_ALLOCATION_SITES
// is on (CMakeLists.txt); run it from the build directory.
//
// Three library blocks before initialization_finished, then five from one
// site and two from another after it: the measurement must show at least
// the three before (start-up of the library itself may add more), exactly
// seven after with their bytes, at least two sites, a peak covering every
// block live at once, and nothing untracked. The report is written once
// on demand (and again at exit) for a reader to see the two sites.
//
// Exit status 0 on success; 1 with a message on stderr otherwise.

#include "gui_forms/allocation/allocation_sites/allocation_sites.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <cstddef>
#include <cstdio>

namespace {

int failures = 0;

void expect(const bool held, const char* const what) {
    if (held) {
        return;
    }
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr, "gui_forms_allocation_sites_probe: %s\n", what));
    failures = failures + 1;
}

[[gnu::noinline]] void* from_first_site(const std::size_t size) { return gui_forms::library_allocate(size, 16); }

[[gnu::noinline]] void* from_second_site(const std::size_t size) { return gui_forms::library_allocate(size, 16); }

} // namespace

int main() {
    void* before[3]{};
    for (void*& block : before) {
        block = gui_forms::library_allocate(64, 16);
    }
    const gui_forms::AllocationMeasurement start = gui_forms::allocation_measurement();
    expect(!gui_forms::initialization_has_finished(), "start-up was over before initialization_finished");
    expect(start.allocations_before >= 3, "start-up allocations were not counted");
    expect(start.allocations_after == 0, "allocations counted after start-up before it ended");

    gui_forms::initialization_finished();
    gui_forms::initialization_finished(); // idempotent
    expect(gui_forms::initialization_has_finished(), "initialization_finished did not mark the end of start-up");
    void* first[5]{};
    for (void*& block : first) {
        block = from_first_site(100);
    }
    void* second[2]{};
    for (void*& block : second) {
        block = from_second_site(1000);
    }

    const gui_forms::AllocationMeasurement after = gui_forms::allocation_measurement();
    expect(after.allocations_before == start.allocations_before, "start-up count moved after start-up");
    expect(after.allocations_after == 7, "the seven post-start-up allocations were not counted exactly");
    expect(after.bytes_after == 5 * 100 + 2 * 1000, "the post-start-up bytes are wrong");
    expect(after.sites >= 2, "the two post-start-up sites were not told apart");
    expect(after.peak_live_bytes >= 3 * 64 + 5 * 100 + 2 * 1000, "the peak does not cover every block live at once");
    expect(after.untracked == 0, "an allocation went untracked");

    for (void* block : before) {
        gui_forms::library_release(block);
    }
    for (void* block : first) {
        gui_forms::library_release(block);
    }
    for (void* block : second) {
        gui_forms::library_release(block);
    }
    gui_forms::write_allocation_report();
    if (failures != 0) {
        return 1;
    }
    std::printf("gui_forms_allocation_sites_probe: passed\n");
    return 0;
}

#pragma once

// Allocations after start-up (STXC G2; ledger B3 F2): the measurement that
// gives the strict-forms work list and sizes the hardened build's fixed
// block (cmake/HighIntegrity.cmake, GUI_FORMS_HIGH_INTEGRITY_MEMORY).
//
// A build configured with GUI_FORMS_ALLOCATION_SITES=ON counts every
// library allocation (library_memory.hpp's routes) and its bytes from the
// start, keeps the peak of the bytes live, and, once initialization_finished
// has been called, records each allocation's call site with a stack trace
// (stxlib/stack_trace.hpp). write_allocation_report writes the sites, most
// frequent first, with their counts and bytes, then the peak, to standard
// error; the measurement build also writes it when the process exits.
//
// In any other build initialization_finished only marks the moment and
// write_allocation_report writes nothing: neither costs a library
// allocation anything.
//
// Application::run calls initialization_finished when its first window is
// ready. A program that runs a window through a host's own run (run_macos
// and its kin) calls it itself once its first window shows.

#include "gui_forms/export/application_export.hpp"

#include <cstdint>

namespace gui_forms {

// Marks the end of start-up: library allocations after this are the
// measurement's subject. Idempotent; any thread.
GUI_FORMS_API void initialization_finished() noexcept;

// Whether initialization_finished has been called.
[[nodiscard]] GUI_FORMS_API bool initialization_has_finished() noexcept;

// What the measurement saw so far (zeros outside the measurement build).
struct GUI_FORMS_API AllocationMeasurement final {
    std::uint64_t allocations_before{0};  // library allocations during start-up
    std::uint64_t allocations_after{0};   // library allocations after initialization_finished
    std::uint64_t bytes_after{0};         // their bytes
    std::uint64_t peak_live_bytes{0};     // the most library bytes live at once, start-up included
    std::uint64_t sites{0};               // distinct call sites after start-up
    std::uint64_t untracked{0};           // allocations the fixed tables had no room for
};
[[nodiscard]] GUI_FORMS_API AllocationMeasurement allocation_measurement() noexcept;

// Writes the post-start-up sites and the peak to standard error (nothing
// outside the measurement build).
GUI_FORMS_API void write_allocation_report() noexcept;

} // namespace gui_forms

#pragma once

#include "gui_forms/export/application_export.hpp"

#include <stxlib/error.hpp>

#include <string_view>

// The fail-fast stop, public (STXC wave 2). A program, a test harness or a
// tool that finds one of its own invariants broken ends the process the way
// GUI.Forms' own fail-fast boundaries do: the whole message and the current
// stack go to standard error through STXlib's console, after the thread's
// failure snapshot, and STXlib then ends the process. Nothing unwinds and
// nothing continues (owner: "I accept fail fast stop").
//
// `site` names the stop as the report prints it, "<area>.<entry>" (for
// example "test.watchdog"): an stxlib::Operation, so it is a string literal,
// checked when it is compiled. The record is internal_failure with the whole
// message (up to the failure snapshot's message capacity; longer text is cut
// at a character boundary). Any thread. Never returns.
//
// The library's private boundary header (src/core/failure/fail_fast.hpp)
// keeps detail::fail_fast, which delegates here, and the fail-fast gates
// (call_failing_fast) for native callback entries.

namespace gui_forms {

[[noreturn]] GUI_FORMS_API void fail_fast(stxlib::Operation site, std::string_view message) noexcept;

} // namespace gui_forms

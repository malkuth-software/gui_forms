#pragma once

// The automation's (MCP's) launch options, the one list both readers of a
// program's arguments use: take_mcp_arguments (automation_marks.cpp),
// which edits a program's argv, and program_arguments (user_themes.cpp),
// which gives a program its arguments without every GUI.Forms option. The
// automation run reads the options themselves (automation_run.cpp,
// read_launch_argument).

#include <cstdint>
#include <string_view>

namespace gui_forms::detail {

enum class LibraryOptionValue : std::uint8_t {
    // Not a GUI.Forms automation option.
    none,
    // The option alone: --mcp, --mcp-shared, --mcp-fcfs,
    // --mcp-appearance-review, --mcp-socket, --mcp-diagnostics.
    flag,
    // The option and the next argument when that is not an option:
    // --mcp-help [topic].
    optional_value,
    // The option and the next argument whatever it is: --mcp-script <file>,
    // --mcp-files <folder>.
    value,
};

[[nodiscard]] constexpr LibraryOptionValue mcp_option(std::string_view argument) noexcept {
    if (argument == "--mcp" || argument == "--mcp-shared" || argument == "--mcp-fcfs" ||
        argument == "--mcp-appearance-review" || argument == "--mcp-socket" || argument == "--mcp-diagnostics") {
        return LibraryOptionValue::flag;
    }
    if (argument == "--mcp-help") {
        return LibraryOptionValue::optional_value;
    }
    if (argument == "--mcp-script" || argument == "--mcp-files") {
        return LibraryOptionValue::value;
    }
    return LibraryOptionValue::none;
}

} // namespace gui_forms::detail

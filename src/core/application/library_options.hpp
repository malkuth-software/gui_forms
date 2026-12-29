#pragma once

// GUI.Forms' launch arguments: the automation's (MCP's) options, the one
// list both readers of a program's arguments use (take_mcp_arguments in
// automation_marks.cpp, which edits a program's argv, and program_arguments
// in user_themes.cpp, which gives a program its arguments without every
// GUI.Forms option), and the rule every reader of the arguments keeps
// (read_launch_arguments in automation_run.cpp, read_theme_command_line
// and program_arguments in user_themes.cpp, take_mcp_arguments,
// locale_rescue_requested in locale_file.cpp):
//
//   GUI.Forms' options end at `--`. Nothing at or after it is GUI.Forms':
//   no reader takes it as an option, and an option that takes a value
//   never takes `--` as its value. `--` and what follows it stay in the
//   program's arguments, so `prog -- --help` gives the program a file
//   named `--help`.
//
// The environment's side of the launch is gui_forms/detail/environment.hpp.
//
// Every GUI.Forms argument (docs/user/debugging.md, "Launch options"):
//   --help                       the GUI.Forms options and how to reach the program
//   --mcp                        the MCP help panel
//   --mcp-shared, --mcp-fcfs     an MCP launch that asks the user, or one that does not
//   --mcp-appearance-review      the appearance review over MCP
//   --mcp-socket                 print the attach endpoint
//   --mcp-diagnostics            the automation's diagnostics section
//   --mcp-help [topic]           MCP help, on a topic
//   --mcp-script <file>          run a script of tool calls
//   --mcp-files <folder>         a folder MCP's file tools may reach
//   --theme <name|path|built-in> the user theme for this run
//   --export-themes [folder]     write the user theme templates
//   --gui-forms-locale builtin   the built-in language (also =builtin)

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

// `--`: the end of GUI.Forms' options.
inline constexpr std::string_view end_of_library_options = "--";

// Whether `argument` ends GUI.Forms' options: it and everything after it
// are the program's.
[[nodiscard]] constexpr bool ends_library_options(std::string_view argument) noexcept {
    return argument == end_of_library_options;
}

// Whether `next` may be an option's value: it exists and is not `--`.
[[nodiscard]] constexpr bool may_be_option_value(const std::string_view* next) noexcept {
    return next != nullptr && !ends_library_options(*next);
}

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

// Gate class: GUI.Forms' options end at `--`.
//
// A program's arguments are its own once `--` is given: a file named
// `--help`, `--theme` or `--mcp-script` after `--` is a file. Every public
// reader of the arguments keeps the rule: read_theme_command_line reads no
// option at or after `--`, program_arguments keeps `--` and everything
// after it in order, locale_rescue_requested sees no rescue after it, and
// no option that takes a value takes `--` as its value (audit R-148).
//
// Each case is checked twice: with `--` before the options, where nothing
// may be taken, and without it, the negative control, where the same
// options must be taken. A reader that stopped reading options at all
// would pass the first half and fail the second.
//
// The automation's own reader (read_automation_launch) and argv's editor
// (take_mcp_arguments) keep the same rule through one predicate,
// ends_library_options (src/core/application/library_options.hpp), which
// these public readers share.

#include <gui_forms/application/user_themes/user_themes.hpp>
#include <gui_forms/text/locale_file/locale_file.hpp>

#include <cstdlib>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace gui_forms;

std::vector<std::string> findings;

void expect(const bool held, const std::string& what) {
    if (!held) {
        findings.push_back(what);
    }
}

// The options GUI.Forms reads, each with the value it takes (empty: none).
struct Option final {
    std::string_view option;
    std::string_view value;
};

constexpr Option options[] = {
    {"--theme", "dusk"},
    {"--export-themes", "themes"},
    {"--mcp-shared", ""},
    {"--mcp-fcfs", ""},
    {"--mcp-script", "script.txt"},
    {"--mcp-files", "folder"},
    {"--mcp-help", "topic"},
    {"--mcp-diagnostics", ""},
    {"--help", ""},
};

std::vector<std::string_view> arguments_of(const bool ended, const Option& option) {
    std::vector<std::string_view> arguments{"document.txt"};
    if (ended) {
        arguments.push_back("--");
    }
    arguments.push_back(option.option);
    if (!option.value.empty()) {
        arguments.push_back(option.value);
    }
    arguments.push_back("last.txt");
    return arguments;
}

// After `--`, nothing is GUI.Forms': every argument stays the program's.
void after_the_end_nothing_is_taken() {
    for (const Option& option : options) {
        const std::vector<std::string_view> arguments = arguments_of(true, option);
        const std::vector<std::string_view> kept = program_arguments(arguments);
        expect(kept == arguments, std::string(option.option) + " after -- was taken from the program's arguments");
        const ThemeCommandLine line = read_theme_command_line(arguments);
        expect(line.theme.kind == ThemeChoiceKind::unspecified && !line.export_themes && line.error.empty(),
               std::string(option.option) + " after -- was read as a theme option");
    }
    const std::vector<std::string_view> rescue{"--", "--gui-forms-locale=builtin"};
    expect(!locale_rescue_requested(rescue, std::string_view{}), "--gui-forms-locale after -- was read");
    const std::vector<std::string_view> split{"--", "--gui-forms-locale", "builtin"};
    expect(!locale_rescue_requested(split, std::string_view{}), "--gui-forms-locale builtin after -- was read");
}

// The negative control: the same options before any `--` are taken.
void before_the_end_options_are_taken() {
    for (const Option& option : options) {
        const std::vector<std::string_view> arguments = arguments_of(false, option);
        const std::vector<std::string_view> kept = program_arguments(arguments);
        const std::vector<std::string_view> expected{"document.txt", "last.txt"};
        // --help is the program's own option to answer: program_arguments keeps it.
        if (option.option != "--help") {
            expect(kept == expected, std::string(option.option) + " was not taken (the control)");
        }
    }
    const std::vector<std::string_view> theme{"--theme", "dusk"};
    expect(read_theme_command_line(theme).theme.kind == ThemeChoiceKind::named, "--theme was not read (the control)");
    const std::vector<std::string_view> rescue{"--gui-forms-locale=builtin"};
    expect(locale_rescue_requested(rescue, std::string_view{}), "--gui-forms-locale was not read (the control)");
}

// `--` is never an option's value: it stays, and still ends the options.
void the_end_is_never_a_value() {
    const std::vector<std::string_view> script{"--mcp-script", "--", "--theme", "dusk"};
    const std::vector<std::string_view> kept = program_arguments(script);
    const std::vector<std::string_view> expected{"--", "--theme", "dusk"};
    expect(kept == expected, "--mcp-script took -- as its value");
    const std::vector<std::string_view> theme{"--theme", "--", "dusk"};
    expect(!read_theme_command_line(theme).error.empty(), "--theme took -- as its value");
}

} // namespace

int main() {
    try {
        after_the_end_nothing_is_taken();
        before_the_end_options_are_taken();
        the_end_is_never_a_value();
    } catch (const std::exception& error) {
        std::cerr << "launch_arguments_gate: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    for (const std::string& finding : findings) {
        std::cerr << "launch_arguments_gate: " << finding << '\n';
    }
    if (!findings.empty()) {
        return EXIT_FAILURE;
    }
    std::cout << "launch_arguments_gate: passed\n";
    return EXIT_SUCCESS;
}

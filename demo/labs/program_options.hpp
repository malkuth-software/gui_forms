#pragma once

// Shared command-line contract for the GUI.Forms demonstration programs
// (Gallery, Correspondence and the labs) on every host:
//
//   --mcp-shared, --mcp-fcfs, --mcp, --mcp-appearance-review, --mcp-script <file>
//                       The library's automation (MCP) arguments: accepted and
//                       left to the library, which reads the process's own
//                       arguments (gui_forms/automation/marks/automation_marks.hpp).
//   --smoke-test        The packaged-program proof, shaped like PlaySuite's:
//                       the program runs normally, a UI timer closes the
//                       window once a frame has been presented, the host
//                       prints its close receipt and main prints
//                       "GUI.Forms window smoke passed" before exiting 0.
//                       When no frame was presented within ten seconds the
//                       window still closes, but main prints a failure line
//                       to stderr and exits 1.
//   --capture <path>    After the first presented frame that covers the whole
//                       window, write the framebuffer as PNG to <path>, print
//                       {"automation":"capture","saved":true|false,"path":"..."}
//                       to stdout and close. Exit code 0 only when saved.
//   --headless          The Gallery draws the window offscreen, with no host
//                       window, and writes --capture's PNG
//                       (gallery_headless_capture.hpp): a still of the
//                       staged page at --size and --scale. The
//                       process-control demonstrator draws its window the
//                       same way (process_control_program.hpp), as does
//                       the touch start demonstrator
//                       (touch_start_program.hpp). Other programs ignore
//                       it.
//   --size <W>x<H>      Create the window at this logical size.
//   --scale <factor>    Recorded as a hint only; hosts take the device scale
//                       from the display.
//   --page <id>         The Gallery opens on this page (its stable id, as in
//                       demo/gallery_page_specs.hpp), as its navigation row
//                       would show it; with --capture, that page is
//                       captured. Other programs ignore it.
//   --backdrop <list>   The compositor lab asks for this window backdrop:
//                       one to three WindowBackdrop names, comma-separated,
//                       preferred first (e.g. window_material,transparent).
//                       Other programs ignore it.
//   --theme-base <id>   The Gallery compiles its project theme onto this
//                       base: gui-forms (the default) or
//                       windows-professional, as its Theme settings page
//                       does. Other programs ignore it.
//   --scheme light|dark The Gallery window's colour-scheme override.
//                       Other programs ignore it.
//   --reveal <id>       The Gallery scrolls its page so the control with
//                       this stable id is at the top (capture staging).
//                       Other programs ignore it.
//   --open-menu <id>[/<item>]
//                       The Gallery opens a menu of the control with this
//                       stable id before showing the window: a MenuStrip's
//                       menu at index <item> (0 by default), or a
//                       ToolStrip's or a Ribbon's drop-down <item>. Other
//                       programs ignore it.
//   --check <id>        The Gallery sets the check box with this stable id
//                       on the shown page before showing the window, as a
//                       click would (capture staging: the industrial-
//                       surfaces page's industrial theme). The
//                       process-control demonstrator sets its own check
//                       boxes the same way; the touch start demonstrator
//                       selects the tile with this id segment (weather,
//                       map, ...). Other programs ignore it.
//   --familiar-theme <id>
//                       The Gallery runs in this stock familiar theme
//                       (familiar_theme_named: classic, xp_style, ...)
//                       in place of its own sheet, as the Theme settings
//                       page's every-window choice does (capture staging:
//                       a familiar theme across the control catalogue).
//                       Other programs ignore it.
//
// Every host's Gallery main applies --page, --reveal, --open-menu, --check,
// --familiar-theme and --scheme through gallery_staging.hpp.
//
// The user-theme options every GUI.Forms program takes (--theme
// <name|built-in|path.css> and --export-themes [folder];
// gui_forms/application/user_themes) are the library's: they are passed
// over here (program_arguments), and the application settles --theme
// itself.
//
// Header-only so every demo executable can include it without a new library.
// It is demo-facing code: no host, renderer or platform type appears here.

#include "gui_forms/application/user_themes/user_themes.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/window.hpp"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <stxlib/optional.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::demo {

struct ProgramOptions final {
    bool smoke_test{};
    // --headless: the Gallery's offscreen capture, with no host window.
    bool headless{};
    std::string capture_path;
    std::optional<Size> capture_size;
    double scale_hint{};
    std::string page;
    std::string backdrop;
    std::string theme_base;
    // --scheme light|dark: the window's colour-scheme override; empty
    // follows the host's setting.
    std::string scheme;
    // --reveal, --open-menu and --check (capture staging); empty when not
    // given.
    std::string reveal;
    std::string open_menu;
    std::string check;
    // --familiar-theme <id> (capture staging); empty when not given.
    std::string familiar_theme;
};

inline void print_program_usage(const char* program) {
    // Nowhere to report a failed write to standard error.
    static_cast<void>(std::fprintf(stderr,
                                   "usage: %s [--mcp-shared|--mcp-fcfs] [--mcp-script <file.jsonl>] [--smoke-test] "
                                   "[--capture <path.png>] [--headless]\n"
                                   "       [--size <W>x<H>] [--scale <factor>] [--page <id>] [--backdrop <list>] [--theme-base <id>]\n"
                                   "       [--scheme light|dark] [--reveal <id>] [--open-menu <id>[/<item>]] [--check <id>]\n"
                                   "       [--familiar-theme <id>]\n"
                                   "       [--theme <name|built-in|path.css>]\n",
                                   program != nullptr && *program != '\0' ? program : "gui-forms-demo"));
}

namespace detail {

inline bool parse_positive_double(std::string_view text, double& value) {
    if (text.empty()) {
        return false;
    }
    const std::string buffer(text);
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(buffer.c_str(), &end);
    if (errno != 0 || end == nullptr || *end != '\0' || !std::isfinite(parsed) || parsed <= 0.0) {
        return false;
    }
    value = parsed;
    return true;
}

// Accepts "<W>x<H>" with positive finite numbers, e.g. 1280x800 or 1280.5x800.
inline bool parse_size(std::string_view text, Size& size) {
    const std::size_t separator = text.find_first_of("xX");
    if (separator == std::string_view::npos) {
        return false;
    }
    double width{};
    double height{};
    if (!parse_positive_double(text.substr(0, separator), width) ||
        !parse_positive_double(text.substr(separator + 1U), height)) {
        return false;
    }
    size = {width, height};
    return true;
}

} // namespace detail

// Returns nullopt after printing usage to stderr when an argument is unknown,
// a value is missing, or a value is malformed.
inline std::optional<ProgramOptions> parse_program_options(std::int32_t argc, char** argv) {
    ProgramOptions options;
    const char* program = argc > 0 && argv != nullptr ? argv[0] : "";
    std::vector<std::string_view> given{};
    for (std::int32_t index = 1; index < argc; ++index) {
        const char* const word = argv[index];
        if (word == nullptr) {
            print_program_usage(program);
            return std::nullopt;
        }
        given.push_back(std::string_view(word));
    }
    // The user-theme options are the library's (see above).
    const std::vector<std::string_view> arguments = program_arguments(given);
    const std::size_t argument_count = arguments.size();
    for (std::size_t index = 0U; index < argument_count; ++index) {
        const std::string_view argument = arguments[index];
        // The automation's arguments are the library's (automation_marks.hpp).
        if (argument == "--mcp-shared" || argument == "--mcp-fcfs" || argument == "--mcp" ||
            argument == "--mcp-appearance-review") {
            continue;
        }
        if (argument == "--mcp-script") {
            ++index;
            continue;
        }
        if (argument == "--smoke-test") {
            options.smoke_test = true;
            continue;
        }
        if (argument == "--headless") {
            options.headless = true;
            continue;
        }
        const bool wants_value = argument == "--capture" || argument == "--size" ||
                                 argument == "--scale" || argument == "--page" ||
                                 argument == "--backdrop" || argument == "--theme-base" ||
                                 argument == "--scheme" || argument == "--reveal" ||
                                 argument == "--open-menu" || argument == "--check" ||
                                 argument == "--familiar-theme";
        if (!wants_value) {
            print_program_usage(program);
            return std::nullopt;
        }
        if (index + 1U >= argument_count) {
            print_program_usage(program);
            return std::nullopt;
        }
        index = index + 1U;
        const std::string_view value = arguments[index];
        if (argument == "--capture") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.capture_path = std::string(value);
        } else if (argument == "--page") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.page = std::string(value);
        } else if (argument == "--backdrop") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.backdrop = std::string(value);
        } else if (argument == "--theme-base") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.theme_base = std::string(value);
        } else if (argument == "--scheme") {
            if (value != "light" && value != "dark") {
                print_program_usage(program);
                return std::nullopt;
            }
            options.scheme = std::string(value);
        } else if (argument == "--familiar-theme") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.familiar_theme = std::string(value);
        } else if (argument == "--reveal" || argument == "--open-menu" || argument == "--check") {
            if (value.empty()) {
                print_program_usage(program);
                return std::nullopt;
            }
            if (argument == "--reveal") {
                options.reveal = std::string(value);
            } else if (argument == "--open-menu") {
                options.open_menu = std::string(value);
            } else {
                options.check = std::string(value);
            }
        } else if (argument == "--size") {
            Size size{};
            if (!detail::parse_size(value, size)) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.capture_size = size;
        } else {
            double scale{};
            if (!detail::parse_positive_double(value, scale)) {
                print_program_usage(program);
                return std::nullopt;
            }
            options.scale_hint = scale;
        }
    }
    return options;
}

// Copies the portable capture fields into any host option struct that carries
// them (MacHostOptions, WindowsHostOptions, LinuxHostOptions). Host-specific
// fields are set by the main that owns them.
// The capture size into a host's options: the macOS and Linux hosts hold an
// stxlib::Optional (D15), the Windows host a std::optional for now.
inline void assign_capture_size(stxlib::Optional<Size>& target, const std::optional<Size>& size) {
    if (size.has_value()) {
        target.set(*size);
    } else {
        target.reset();
    }
}

inline void assign_capture_size(std::optional<Size>& target, const std::optional<Size>& size) {
    target = size;
}

template <class HostOptions>
inline void apply_program_options(const ProgramOptions& program, HostOptions& host) {
    host.capture_path = program.capture_path;
    assign_capture_size(host.capture_size, program.capture_size);
}

// --smoke-test, the way PlaySuite proves its packaged programs: nothing
// special is rendered or captured. The host attaches and shows the window as
// it always does; once it reports ready, a UI timer on the window's root
// control polls the presented-frame count and requests the ordinary close as
// soon as one frame is on screen (or after the deadline, so a program that
// never presents still exits). main then prints the pass line when a frame
// had been presented and the host returned 0, and a failure line otherwise.
struct SmokeTest final {
    Window* window{};
    FrameTime started{};
    bool completed{};
    // Observed when the close was requested. The core declines to paint an
    // occluded window, so a window the host never reported visible closes at
    // the deadline with nothing presented.
    bool presented{};
    bool occluded{};
    std::function<void()> request_close;
    FrameRequestToken timer;
};

inline constexpr std::string_view smoke_test_pass_line = "GUI.Forms window smoke passed";

struct SmokeTestTick final {
    std::weak_ptr<SmokeTest> state;

    void operator()(FrameTime now) const {
        const std::shared_ptr<SmokeTest> live = state.lock();
        if (!live || (*live).completed || !(*live).request_close || (*live).window == nullptr) {
            return;
        }
        const double seconds = std::chrono::duration<double>(now - (*live).started).count();
        const bool presented = (*(*live).window).metrics_snapshot().frames_presented >= 1U;
        if ((presented && seconds >= 1.0) || seconds >= 10.0) {
            (*live).completed = true;
            (*live).presented = presented;
            (*live).occluded = (*(*live).window).occluded();
            // The host's service, called behind the fail-fast gate as every
            // callback is.
            gui_forms::detail::call_object_failing_fast("demo.smoke_close", (*live).request_close);
        }
    }
};

using HostReadyCallback = std::function<void(
    std::function<void()>, std::function<void()>,
    std::function<HostDialogResult(const HostDialogRequest&)>,
    std::function<HostClipboardTextResult()>, std::function<HostServiceStatus(std::string_view)>)>;

struct SmokeTestHostReady final {
    std::shared_ptr<SmokeTest> state;
    HostReadyCallback previous;

    void operator()(std::function<void()> wake, std::function<void()> request_close,
                    std::function<HostDialogResult(const HostDialogRequest&)> show_dialog,
                    std::function<HostClipboardTextResult()> read_clipboard_text,
                    std::function<HostServiceStatus(std::string_view)> write_clipboard_text) const {
        (*state).request_close = request_close;
        (*state).started = FrameClock::now();
        const Control::Ptr root = (*(*state).window).root();
        const FrameInterval interval = std::chrono::milliseconds(50);
        (*state).timer = (*(*state).window).schedule_ui_timer(
            *root, interval, (*state).started + interval, SmokeTestTick{state});
        if (previous) {
            // The previous link, called behind the fail-fast gate as every
            // callback is (the gate passes the services as lvalues: copied).
            gui_forms::detail::call_object_failing_fast("demo.host_ready", previous, wake, request_close, show_dialog,
                                                        read_clipboard_text, write_clipboard_text);
        }
    }
};

// Arms the smoke on a host option struct (MacHostOptions, WindowsHostOptions,
// LinuxHostOptions) for the window the host is about to run. Returns null when
// --smoke-test was not given; pass the result to smoke_test_result.
template <class HostOptions>
[[nodiscard]] inline std::shared_ptr<SmokeTest> arm_smoke_test(const ProgramOptions& program,
                                                               HostOptions& host, Window& window) {
    if (!program.smoke_test) {
        return nullptr;
    }
    std::shared_ptr<SmokeTest> state = std::make_shared<SmokeTest>();
    (*state).window = &window;
    host.print_metrics_on_close = true;
    host.host_ready = SmokeTestHostReady{state, std::move(host.host_ready)};
    return state;
}

// The process exit code after the host returned: unchanged without a smoke;
// 1 when the smoke never reached its scheduled close or closed without a
// presented frame; the host's code otherwise, with the pass line printed on 0.
inline std::int32_t smoke_test_result(const std::shared_ptr<SmokeTest>& state, std::int32_t exit_code) {
    if (!state) {
        return exit_code;
    }
    if (!(*state).completed) {
        // Nowhere to report a failed write to standard error.
        static_cast<void>(std::fprintf(stderr, "GUI.Forms window smoke did not reach its scheduled close\n"));
        return exit_code == 0 ? 1 : exit_code;
    }
    if (!(*state).presented) {
        static_cast<void>(std::fprintf(stderr, "GUI.Forms window smoke failed: no frame was presented%s\n",
                                       (*state).occluded ? " (the window was occluded at the deadline)" : ""));
        return exit_code == 0 ? 1 : exit_code;
    }
    if (exit_code == 0) {
        // Nowhere to report a failed write to standard output; its reader sees the line missing.
        static_cast<void>(std::fprintf(stdout, "%.*s\n", static_cast<std::int32_t>(smoke_test_pass_line.size()),
                                       smoke_test_pass_line.data()));
        static_cast<void>(std::fflush(stdout));
    }
    return exit_code;
}

} // namespace gui_forms::demo

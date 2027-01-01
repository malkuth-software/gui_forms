#pragma once

// The launch configuration: the one intake of what a process's launcher
// tells GUI.Forms through the environment (audit ENV, 2026-12-20). Nothing
// else in GUI.Forms reads an environment variable: no std::getenv, _wgetenv,
// GetEnvironmentVariable or stxlib::read_variable outside this header
// (tools/check_environment_reads.py holds the class).
//
// Every variable is declared once below, with its name, how it is read and
// what it means; the list is the documentation's (docs/user/debugging.md,
// "Environment variables"). A variable is one of two kinds, and its enum
// says which, so a read cannot take the wrong one:
// - StartVariable: read once, the first time any is asked for, into a
//   snapshot that lasts the process. A change to the environment after
//   that is not seen.
// - LiveVariable: read again at each use, through STXlib (bounded, UTF-8,
//   serialized with every other reader): the host's own facts a program or
//   its tests may change while it runs (HOME, TMPDIR, PATH, the locale),
//   and the presentation policy, which tests switch between windows.
//
// Debug and trace switches are not variables of their own: they are words
// of one variable, GUI_FORMS_DIAGNOSTICS, the one spelling of the
// diagnostics system (`GUI_FORMS_DIAGNOSTICS=press,invalidation,blend=depth`).
// Words are separated by commas or spaces; a word may carry a value after
// `=`. An unknown word is named once on standard error and ignored.
//
// Arguments are read by their own readers (library_options.hpp holds their
// one list and the rule that they end at `--`).
//
// A high-integrity build keeps its rule that no unit reads a variable
// (cmake/HighIntegrity.cmake): every variable reads as unset there too.
//
// A guest build (GUI_FORMS_GUEST_BUILD: GUIForms::Guest, docs/user/
// guest-ui.md) reads nothing: the embedder owns the process, and its
// environment says nothing about the guest (owner, 2026-12-21, the guest's
// process citizenship). Every variable then reads as unset and every
// diagnostic as off, so each switch takes its default and each override its
// built-in value.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/detail/lifetime_attributes.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <stxlib/environment.hpp>
#include <stxlib/result.hpp>
#include <stxlib/text.hpp>
#include <stxlib/text_view.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>
#include <type_traits>

namespace gui_forms::detail {

// ---- the declared list -------------------------------------------------------

// Read once, at the first ask, for the whole process.
enum class StartVariable : std::uint8_t {
    diagnostics,             // GUI_FORMS_DIAGNOSTICS
    telemetry,               // GUI_FORMS_TELEMETRY
    font_directory,          // GUI_FORMS_FONT_DIR
    theme_sheet,             // GUI_FORMS_THEME_SHEET
    mcp,                     // GUI_FORMS_MCP
    mcp_attach,              // GUI_FORMS_MCP_ATTACH
    blend_study_log,         // GUI_FORMS_BLEND_STUDY_LOG
    windows_scale,           // GUI_FORMS_WINDOWS_SCALE
    direct_manipulation,     // GUI_FORMS_DIRECT_MANIPULATION
    host,                    // GUI_FORMS_HOST
    framebuffer_order,       // GUI_FORMS_FRAMEBUFFER_ORDER
    framebuffer_page_flip,   // GUI_FORMS_FRAMEBUFFER_PAGE_FLIP
    framebuffer_switch_keys, // GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS
    framebuffer_scale,       // GUI_FORMS_FRAMEBUFFER_SCALE
    app_data,                // APPDATA
    xdg_config_home,         // XDG_CONFIG_HOME
    xdg_runtime_dir,         // XDG_RUNTIME_DIR
    at_spi_bus_address,      // AT_SPI_BUS_ADDRESS
};
inline constexpr std::size_t start_variable_count = 18U;

// Read again at each use.
enum class LiveVariable : std::uint8_t {
    present,             // GUI_FORMS_PRESENT
    home,                // HOME
    temporary_directory, // TMPDIR
    path,                // PATH
    locale_all,          // LC_ALL
    locale_messages,     // LC_MESSAGES
    locale_time,         // LC_TIME
    lang,                // LANG
    language,            // LANGUAGE
};
inline constexpr std::size_t live_variable_count = 9U;

// The words of GUI_FORMS_DIAGNOSTICS.
enum class Diagnostic : std::uint8_t {
    functions,             // STXlib's function tracing (stxlib/tracing.hpp)
    press,                 // each primary press's route on standard error
    dispose,               // each control's disposal
    invalidation,          // each invalidation and layout invalidation
    drop,                  // drag-and-drop formats (Windows)
    win32_input,           // raw Win32 input messages
    gdi_shim,              // the Win32 compatibility shim's calls
    fonts,                 // GUI.Drawing's font resolution
    native_surfaces,       // GUI.Drawing's native surfaces (C ABI and C#)
    image_content,         // GUI.Drawing image content (the C# bridge)
    direct_gdi_ownership,  // direct GDI handle ownership (the C# bridge)
    mcp,                   // the automation's own diagnostics section
    allocator,             // which allocator operator new is, said at run start
    invalidation_overlay,  // the invalidation overlay on every window
    blend,                 // the blend study: blend, blend=depth, blend=blend
    published_checking,    // published values checked against a full rebuild
    no_item_pieces,        // item pieces off (every row drawn whole)
    no_borrow,             // GUI.Drawing never borrows a native surface
    immediate_presenting,  // every window presents immediately
};
inline constexpr std::size_t diagnostic_count = 19U;

struct GUI_FORMS_API VariableDeclaration final {
    std::string_view name{};
    std::string_view meaning{};
};

struct GUI_FORMS_API DiagnosticDeclaration final {
    std::string_view word{};
    std::string_view meaning{};
};

// In StartVariable's order.
inline constexpr std::array<VariableDeclaration, start_variable_count> start_variables{{
    {"GUI_FORMS_DIAGNOSTICS", "debug and trace switches: the words of the diagnostics system"},
    {"GUI_FORMS_TELEMETRY", "counts: keep expectation misses as counts and write no line"},
    {"GUI_FORMS_FONT_DIR", "a directory of bundled faces, in a development build"},
    {"GUI_FORMS_THEME_SHEET", "a user theme for a program started without --theme"},
    {"GUI_FORMS_MCP", "shared or fcfs: the MCP launch, as --mcp-shared or --mcp-fcfs"},
    {"GUI_FORMS_MCP_ATTACH", "0: an MCP launch opens no attach endpoint"},
    {"GUI_FORMS_BLEND_STUDY_LOG", "a file the blend study appends each frame's counters to"},
    {"GUI_FORMS_WINDOWS_SCALE", "1 to 4: a fixed device scale for an application run (Windows)"},
    {"GUI_FORMS_DIRECT_MANIPULATION", "0: no DirectManipulation (Windows)"},
    {"GUI_FORMS_HOST", "the framebuffer host's choice of host"},
    {"GUI_FORMS_FRAMEBUFFER_ORDER", "bgrx or rgbx: the framebuffer's channel order"},
    {"GUI_FORMS_FRAMEBUFFER_PAGE_FLIP", "0: present into the visible page only"},
    {"GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS", "1: Ctrl+Alt+Fn switches terminals"},
    {"GUI_FORMS_FRAMEBUFFER_SCALE", "the framebuffer's device scale"},
    {"APPDATA", "the per-user theme folder's base (Windows)"},
    {"XDG_CONFIG_HOME", "the per-user theme folder's base (Linux, BSD)"},
    {"XDG_RUNTIME_DIR", "the attach endpoint's run directory (Linux, BSD)"},
    {"AT_SPI_BUS_ADDRESS", "the accessibility bus (Linux, BSD)"},
}};

// In LiveVariable's order.
inline constexpr std::array<VariableDeclaration, live_variable_count> live_variables{{
    {"GUI_FORMS_PRESENT", "the presentation policy"},
    {"HOME", "the folder dialogs and theme folders start from"},
    {"TMPDIR", "where printing writes its spool file"},
    {"PATH", "where printing finds lp and lpr"},
    {"LC_ALL", "the locale"},
    {"LC_MESSAGES", "the locale of messages"},
    {"LC_TIME", "the locale of dates and times"},
    {"LANG", "the locale's default"},
    {"LANGUAGE", "the preferred languages"},
}};

// In Diagnostic's order.
inline constexpr std::array<DiagnosticDeclaration, diagnostic_count> diagnostics{{
    {"functions", "STXlib's function tracing"},
    {"press", "each primary press's route, on standard error"},
    {"dispose", "each control's disposal, on standard error"},
    {"invalidation", "each invalidation and layout invalidation, on standard error"},
    {"drop", "the formats of each drag and drop (Windows)"},
    {"win32-input", "raw Win32 input messages (Windows)"},
    {"gdi-shim", "the Win32 compatibility shim's calls (Windows)"},
    {"fonts", "GUI.Drawing's font resolution"},
    {"native-surfaces", "GUI.Drawing's native surfaces"},
    {"image-content", "GUI.Drawing image content (the C# bridge)"},
    {"direct-gdi-ownership", "direct GDI handle ownership (the C# bridge)"},
    {"mcp", "the automation's diagnostics section"},
    {"allocator", "says at run start whether operator new is STXlib's allocator"},
    {"invalidation-overlay", "the invalidation overlay on every window"},
    {"blend", "the blend study: counters; blend=depth or blend=blend shows a heat map"},
    {"published-checking", "published values checked against a full rebuild"},
    {"no-item-pieces", "item pieces off: every row drawn whole"},
    {"no-borrow", "GUI.Drawing never borrows a native surface"},
    {"immediate-presenting", "every window presents immediately"},
}};

// ---- reading -----------------------------------------------------------------

namespace environment_detail {

// One variable's value: set or not, and its UTF-8 text.
struct GUI_FORMS_API ReadValue final {
    stxlib::Utf8String text{};
    bool set{false};
};

// `name`'s value through STXlib; unset when it is not set, unreadable or not
// UTF-8. A guest build reads nothing, and neither does a high-integrity one
// (cmake/HighIntegrity.cmake, manifests/high_integrity/absent_symbols.txt:
// no unit of a high-integrity program reads a variable), as before the
// intake: this keeps that build's rule, it does not add one.
[[nodiscard]] inline ReadValue read_named(const std::string_view name) noexcept {
    ReadValue result;
#if defined(GUI_FORMS_GUEST_BUILD) || defined(GUI_FORMS_HIGH_INTEGRITY)
    static_cast<void>(name);
#else
    const stxlib::OperationResult<stxlib::TextView> checked = stxlib::validate_utf8(name.data(), name.size());
    if (checked.failed()) return result;
    stxlib::OperationResult<stxlib::Utf8String> value =
        stxlib::read_variable(*checked.value(), stxlib::maximum_environment_bytes);
    if (value.failed()) return result;
    result.text = static_cast<stxlib::OperationResult<stxlib::Utf8String>&&>(value).take_value();
    result.set = true;
#endif
    return result;
}

[[nodiscard]] inline std::string_view view_of(const stxlib::Utf8String& text GUI_FORMS_LIFETIMEBOUND) noexcept {
    const stxlib::TextView view = text.view();
    const std::string_view result(view.data(), static_cast<std::size_t>(view.count()));
    return result;
}

// The diagnostics words in force: on, and the value after `=` (a view into
// the snapshot's GUI_FORMS_DIAGNOSTICS text).
struct GUI_FORMS_API DiagnosticWords final {
    std::array<bool, diagnostic_count> on{};
    std::array<std::string_view, diagnostic_count> value{};
};

[[nodiscard]] inline bool separates(const char character) noexcept {
    return character == ',' || character == ' ' || character == '\t';
}

// The words of `text`; an unknown word is named on standard error.
[[nodiscard]] inline DiagnosticWords read_words(const std::string_view text) noexcept {
    DiagnosticWords words;
    // The text still to read, walked by dropping what was read (remove_prefix and
    // remove_suffix do not throw; substr checks its start and may).
    std::string_view rest = text;
    while (!rest.empty()) {
        std::size_t skipped = 0U;
        while (skipped < rest.size() && separates(rest[skipped])) ++skipped;
        rest.remove_prefix(skipped);
        std::size_t length = 0U;
        while (length < rest.size() && !separates(rest[length])) ++length;
        if (length == 0U) break;
        std::string_view word = rest;
        word.remove_suffix(rest.size() - length);
        rest.remove_prefix(length);
        const std::size_t equals = word.find('=');
        std::string_view key = word;
        std::string_view value{};
        if (equals != std::string_view::npos) {
            key.remove_suffix(word.size() - equals);
            value = word;
            value.remove_prefix(equals + 1U);
        }
        bool known = false;
        for (std::size_t index = 0U; index < diagnostic_count; ++index) {
            if (diagnostics[index].word != key) continue;
            words.on[index] = true;
            words.value[index] = value;
            known = true;
            break;
        }
        if (!known) {
            // Nowhere to report a failed write to standard error.
            // The word goes out by its length (fwrite), so no size is narrowed to a precision.
            static_cast<void>(std::fputs("GUI.Forms: GUI_FORMS_DIAGNOSTICS: `", stderr));
            static_cast<void>(std::fwrite(key.data(), 1U, key.size(), stderr));
            static_cast<void>(std::fputs("` is not a diagnostic; ignored\n", stderr));
        }
    }
    return words;
}

// The snapshot of every StartVariable and the diagnostics' words, made once.
struct GUI_FORMS_API Snapshot final {
    std::array<ReadValue, start_variable_count> values{};
    DiagnosticWords words{};
};

[[nodiscard]] inline Snapshot read_snapshot() noexcept {
    Snapshot snapshot;
    for (std::size_t index = 0U; index < start_variable_count; ++index) {
        snapshot.values[index] = read_named(start_variables[index].name);
    }
    const std::size_t diagnostics_index = static_cast<std::size_t>(StartVariable::diagnostics);
    snapshot.words = read_words(view_of(snapshot.values[diagnostics_index].text));
    return snapshot;
}

using HeldSnapshot = ProcessStatic<Snapshot>;
static_assert(std::is_trivially_destructible_v<HeldSnapshot>);

// The process's snapshot: read the first time anything asks, on any thread
// (a function-local static is made once, and never destroyed: rule 1,
// process termination releases none of our state).
[[nodiscard]] inline const Snapshot& snapshot() noexcept {
    static const HeldSnapshot held{&read_snapshot};
    return held.get();
}

} // namespace environment_detail

// The variable's value as the process started; empty when unset.
[[nodiscard]] inline std::string_view start_value(const StartVariable variable) noexcept {
    const environment_detail::ReadValue& value =
        environment_detail::snapshot().values[static_cast<std::size_t>(variable)];
    return environment_detail::view_of(value.text);
}

// Whether the variable was set as the process started (an empty value is
// set).
[[nodiscard]] inline bool start_value_set(const StartVariable variable) noexcept {
    const bool result = environment_detail::snapshot().values[static_cast<std::size_t>(variable)].set;
    return result;
}

// A LiveVariable's value, read now: owns its text.
class GUI_FORMS_API LiveValue final {
public:
    explicit LiveValue(const LiveVariable variable) noexcept
        : read_(environment_detail::read_named(live_variables[static_cast<std::size_t>(variable)].name)) {}

    [[nodiscard]] bool set() const noexcept { return read_.set; }
    // Borrowed from this value.
    [[nodiscard]] std::string_view view() const& noexcept { return environment_detail::view_of(read_.text); }
    std::string_view view() const&& = delete;

private:
    environment_detail::ReadValue read_;
};

// Whether GUI_FORMS_DIAGNOSTICS names the diagnostic.
[[nodiscard]] inline bool diagnostic_on(const Diagnostic diagnostic) noexcept {
    const bool result = environment_detail::snapshot().words.on[static_cast<std::size_t>(diagnostic)];
    return result;
}

// The value after the diagnostic's `=`, empty without one or when it is off.
[[nodiscard]] inline std::string_view diagnostic_value(const Diagnostic diagnostic) noexcept {
    const std::string_view result = environment_detail::snapshot().words.value[static_cast<std::size_t>(diagnostic)];
    return result;
}

} // namespace gui_forms::detail

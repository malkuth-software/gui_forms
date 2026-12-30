// The GUI.Forms theme check (owner request 2026-11-09, the product ports):
// compiles a program's theme packages at build time, as
// ApplicationResources::compile_theme_packages will at run time, so a bad
// sheet fails the build instead of Application::create. Shipped in the SDK
// and run by gui_forms_add_theme_check (cmake/GUIFormsThemes.cmake).
//
//   gui_forms_theme_check [--base gui-theme|gui-forms|windows-professional]
//                         [--warnings-as-errors] [--stamp <file>]
//                         [--library <package directory>]...
//                         [--controls <declarations file>]...
//                         <package directory>...
//   gui_forms_theme_check --depth [--base ...] [--library <directory>]...
//                         [<package directory>...]
//   gui_forms_theme_check --depth --familiar <id>
//   gui_forms_theme_check --bake <file> --familiar <id> [--mode depth|color]
//   gui_forms_theme_check --bake <file> --familiar <id> [--mode depth|color]
//                         --inline-style <css file> --control <control id>
//                         [--stable-id <id>]
//   gui_forms_theme_check --bake <file> --theme-bake <theme bake>
//                         --inline-style <css file> --control <control id>
//                         [--stable-id <id>]
//   gui_forms_theme_check --bake <file> [--base ...] [--mode depth|color]
//                         [--library <directory>]...
//                         [--controls <declarations file>]... <package directory>...
//
// With --bake (a fixed theme, gui_forms_theme_bakes FIXED_THEME) it builds
// the built-in theme named, in the GUI.Theme mode named (depth unless
// Color), at its own accent and not following the host's, and writes the
// theme's definition to <file> as a theme bake
// (src/core/theme/theme_bake/theme_bake.hpp), which the program loads with
// no theme language. The bake is read back and compared before it is
// written: a definition that does not survive the trip refuses (exit 1).
// With --inline-style too (gui_forms_add_inline_styles) it compiles the
// style's text for the stock control type named, against that theme, as
// Control::set_inline_style(text) would at run time, and writes the
// style's rule sheet bake to <file> and, to <file>.bound, 1 where the
// style is compiled against the theme's names (theme bound), else 0.
//
// With --theme-bake in place of --familiar, the inline style is compiled
// against the theme a FIXED_THEME program makes from that theme bake
// (theme_from_bake: its definition and the palette written after it), as
// the program compiles it at run time.
//
// With --bake and package directories in place of --familiar (a program's
// own package, gui_forms_add_theme BASE under FIXED_THEME) it compiles the
// packages onto the base as one cascade, with the --controls declarations
// and the --library packages, as the program would at run time, and writes
// the theme's definition to <file> as a theme bake, read back and compared
// as above (src/core/theme/theme_bake/program_theme_bake.hpp). On the
// gui-theme base, --mode color compiles them over GUI.Theme's Color (its
// `color` variant), at its own accent and not following the host's, as
// ApplicationThemeConfig::mode does at run time; another base takes no
// --mode. The compile's warnings are printed and pass.
//
// --controls <file> (repeatable) reads a control declarations file
// (gui_forms/engine/control_declarations: a program's own control types,
// their parts, states and registered style properties, and its own
// primitives with their parameters, as write_control_declarations writes
// them), so a package naming the program's types, properties and
// primitives is checked as the program would compile it: its types beside
// the stock ones, its primitives (stand-ins of the declared descriptors)
// beside the built-in ones, its effects (stand-ins registered after the
// built-in ones: the compile checks an effect by name, E417; a stand-in is
// unverified, as verification is a record in the program's binary the
// check cannot see, so the first one writes the registry's one line about
// an unverified effect to standard error, which is not a finding) and its
// published values (E606 refuses a package listing a value it does not
// name). --depth takes --controls too.
//
// With --depth (perceptual depth, owner 2026-11-29) it compiles the
// packages (the base alone when none is named), or builds the familiar
// theme named, and prints its depth report to standard output: each
// layer's ground, ink and step per scheme, and every relation measured.
//
// Each directory holds a package's theme.json and the files its manifest
// names (every "path" field); the packages are one cascade in command-line
// order, onto the base (gui-theme unless named), with the stock control
// types and the built-in effects.
//
// An `@import` of another package resolves as it does at run time: against
// the installed packages (ApplicationThemeConfig::library, a ThemeLibrary),
// not against the cascade. Each --library directory is installed into the
// check's library, in command-line order, and is compiled only where a
// package imports it; a package both imported and in the cascade is named
// twice. Checking demo/themes/industrial, which imports gost-paints:
//
//   gui_forms_theme_check --library demo/themes/gost_paints demo/themes/industrial
//
// An import nothing installs is refused (E603 import_not_installed), and
// the check names the option that supplies it. Every finding goes to standard error, one
// per line (format_theme_diagnostic). On success the stamp, when named, is
// written, so a build reruns the check only when a package changes. Exit
// status: 0 valid, 1 refused (or warned, with --warnings-as-errors), 2
// usage or I/O.

#include "gui_forms/engine/control_declarations/control_declarations.hpp"
#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/theme.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/perception/theme_depth.hpp"
#include "gui_forms/theme/stock_anatomies/stock_anatomies.hpp"
#include "../../src/core/engine/theme_compiler/theme_compiler_seam.hpp"
#include "../../src/core/theme/theme_bake/program_theme_bake.hpp"
#include "../../src/core/theme/theme_bake/theme_bake.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using gui_forms::ThemeBase;
using gui_forms::ThemeCompileDiagnostic;
using gui_forms::ThemeCompileOptions;
using gui_forms::ThemeDiagnosticSeverity;
using gui_forms::ThemeLibrary;
using gui_forms::ThemePackage;
using gui_forms::ThemePackageFile;
using gui_forms::ThemeValidation;

constexpr std::int32_t exit_valid = 0;
constexpr std::int32_t exit_refused = 1;
constexpr std::int32_t exit_usage = 2;

struct Arguments final {
    std::vector<std::string> packages{};
    // The packages an `@import` may name: installed, not compiled as roots.
    std::vector<std::string> library{};
    ThemeBase base{gui_forms::default_theme_base};
    bool warnings_as_errors{};
    std::string stamp{};
    bool depth{};
    std::string familiar{};
    // Control declarations files (--controls).
    std::vector<std::string> controls{};
    // --bake: the bake's file; --mode; --inline-style, --control and
    // --stable-id.
    std::string bake{};
    gui_forms::GuiThemeMode mode{gui_forms::GuiThemeMode::depth};
    std::string inline_style{};
    std::string control{};
    std::string stable_id{};
    // --theme-bake: a theme bake the inline style compiles against.
    std::string theme_bake{};
};

// The program's declarations the check compiles with (--controls): each
// file read, the control types (stock, then each file's), and one
// registry of the built-in primitives and every file's declared ones.
// Owns what the options borrow.
struct DeclaredVocabulary final {
    std::vector<std::unique_ptr<const gui_forms::ControlDeclarations>> files{};
    std::vector<gui_forms::ControlAnatomy> controls{};
    gui_forms::PrimitiveRegistry primitives{};
    gui_forms::EffectRegistry effects{};
    std::vector<std::string> published_values{};

    // The options the check compiles with, borrowing this vocabulary.
    [[nodiscard]] ThemeCompileOptions options(ThemeBase base) const {
        ThemeCompileOptions made{};
        made.controls = controls;
        made.base = base;
        made.effects = &effects;
        made.primitives = &primitives;
        made.published_values = published_values;
        return made;
    }
};

void print_usage() {
    std::cerr << "usage: gui_forms_theme_check [--base gui-theme|gui-forms|windows-professional] [--warnings-as-errors]\n"
                 "                             [--stamp <file>] [--library <package directory>]...\n"
                 "                             [--controls <declarations file>]... <package directory>...\n"
                 "       gui_forms_theme_check --depth [--base ...] [--library <package directory>]...\n"
                 "                             [<package directory>...]\n"
                 "       gui_forms_theme_check --depth --familiar <id>\n"
                 "       gui_forms_theme_check --bake <file> --familiar <id> [--mode depth|color]\n"
                 "                             [--inline-style <css file> --control <control id> [--stable-id <id>]]\n"
                 "       gui_forms_theme_check --bake <file> --theme-bake <theme bake>\n"
                 "                             --inline-style <css file> --control <control id> [--stable-id <id>]\n"
                 "       gui_forms_theme_check --bake <file> [--base ...] [--mode depth|color]\n"
                 "                             [--library <package directory>]...\n"
                 "                             [--controls <declarations file>]... <package directory>...\n";
}

// The command line as views. The elements before argc are never null; one
// that were would read as empty.
std::vector<std::string_view> command_words(const std::span<char* const> given) {
    std::vector<std::string_view> words;
    words.reserve(given.size());
    for (const char* const word : given) {
        words.push_back(word != nullptr ? std::string_view(word) : std::string_view{});
    }
    return words;
}

// Reads the command line; none when it is malformed.
std::optional<Arguments> read_arguments(const std::span<const std::string_view> words) {
    Arguments arguments{};
    for (std::size_t index = 1U; index < words.size(); ++index) {
        const std::string_view word = words[index];
        const bool has_value = index + 1U < words.size();
        if (word == "--warnings-as-errors") {
            arguments.warnings_as_errors = true;
        } else if (word == "--depth") {
            arguments.depth = true;
        } else if (word == "--familiar" && has_value) {
            ++index;
            arguments.familiar = words[index];
        } else if (word == "--base" && has_value) {
            ++index;
            const std::string_view base = words[index];
            if (base == "gui-theme") {
                arguments.base = ThemeBase::gui_theme;
            } else if (base == "gui-forms") {
                arguments.base = ThemeBase::gui_forms;
            } else if (base == "windows-professional") {
                arguments.base = ThemeBase::windows_professional;
            } else {
                return std::nullopt;
            }
        } else if (word == "--stamp" && has_value) {
            ++index;
            arguments.stamp = words[index];
        } else if (word == "--library" && has_value) {
            ++index;
            arguments.library.emplace_back(words[index]);
        } else if (word == "--bake" && has_value) {
            ++index;
            arguments.bake = words[index];
        } else if (word == "--mode" && has_value) {
            ++index;
            if (words[index] == "depth") {
                arguments.mode = gui_forms::GuiThemeMode::depth;
            } else if (words[index] == "color") {
                arguments.mode = gui_forms::GuiThemeMode::color;
            } else {
                return std::nullopt;
            }
        } else if (word == "--inline-style" && has_value) {
            ++index;
            arguments.inline_style = words[index];
        } else if (word == "--control" && has_value) {
            ++index;
            arguments.control = words[index];
        } else if (word == "--theme-bake" && has_value) {
            ++index;
            arguments.theme_bake = words[index];
        } else if (word == "--stable-id" && has_value) {
            ++index;
            arguments.stable_id = words[index];
        } else if (word == "--controls" && has_value) {
            ++index;
            arguments.controls.emplace_back(words[index]);
        } else if (!word.starts_with("--")) {
            arguments.packages.emplace_back(word);
        } else {
            return std::nullopt;
        }
    }
    if (!arguments.bake.empty()) {
        const bool styled = !arguments.inline_style.empty();
        if (arguments.depth || styled != !arguments.control.empty()) {
            return std::nullopt;
        }
        // A theme bake takes an inline style, and no built-in theme.
        if (!arguments.theme_bake.empty() && (!styled || !arguments.familiar.empty())) {
            return std::nullopt;
        }
        // A built-in theme (or a theme bake), or the program's packages: one
        // or the other.
        const bool built_in = !arguments.familiar.empty() || !arguments.theme_bake.empty();
        if (built_in == !arguments.packages.empty()) {
            return std::nullopt;
        }
        if (built_in && (!arguments.library.empty() || !arguments.controls.empty())) {
            return std::nullopt;
        }
        if (!built_in && (styled || arguments.warnings_as_errors)) {
            return std::nullopt;
        }
        // Packages take a mode on GUI.Theme only, the one base with a Color.
        if (!built_in && arguments.mode != gui_forms::GuiThemeMode::depth && arguments.base != ThemeBase::gui_theme) {
            return std::nullopt;
        }
        return arguments;
    }
    if (!arguments.inline_style.empty() || !arguments.control.empty() || !arguments.stable_id.empty() ||
        !arguments.theme_bake.empty()) {
        return std::nullopt;
    }
    if (arguments.packages.empty() && !arguments.depth) {
        return std::nullopt;
    }
    if (!arguments.familiar.empty() &&
        (!arguments.depth || !arguments.packages.empty() || !arguments.library.empty() || !arguments.controls.empty())) {
        return std::nullopt;
    }
    return arguments;
}

// The bytes of `path`, or none when it cannot be read.
std::optional<std::string> read_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    std::ostringstream bytes{};
    bytes << stream.rdbuf();
    return bytes.str();
}

// Every "path" field's value in `manifest`, in order: the files the
// package names. The compiler verifies the manifest itself; this only finds
// which files to read, as gui_forms_add_theme's embedding does.
std::vector<std::string> manifest_paths(std::string_view manifest) {
    constexpr std::string_view key = "\"path\"";
    std::vector<std::string> paths{};
    std::size_t at = manifest.find(key);
    while (at != std::string_view::npos) {
        std::size_t cursor = at + key.size();
        while (cursor < manifest.size() && (manifest[cursor] == ' ' || manifest[cursor] == '\t' ||
                                            manifest[cursor] == '\r' || manifest[cursor] == '\n')) {
            ++cursor;
        }
        const bool colon = cursor < manifest.size() && manifest[cursor] == ':';
        std::size_t opening = std::string_view::npos;
        if (colon) {
            opening = manifest.find('"', cursor + 1U);
        }
        std::size_t closing = std::string_view::npos;
        if (opening != std::string_view::npos) {
            closing = manifest.find('"', opening + 1U);
        }
        if (closing != std::string_view::npos) {
            paths.emplace_back(manifest.substr(opening + 1U, closing - opening - 1U));
            at = manifest.find(key, closing + 1U);
        } else {
            at = manifest.find(key, cursor);
        }
    }
    return paths;
}

// The package in `directory`, or none after naming what could not be read.
std::optional<ThemePackage> read_package(const std::string& directory) {
    const std::string manifest_path = directory + "/theme.json";
    std::optional<std::string> manifest = read_file(manifest_path);
    if (!manifest) {
        std::cerr << manifest_path << ": cannot be read\n";
        return std::nullopt;
    }
    ThemePackage package{};
    for (const std::string& path : manifest_paths(*manifest)) {
        const std::string file_path = directory + "/" + path;
        std::optional<std::string> bytes = read_file(file_path);
        if (!bytes) {
            std::cerr << file_path << ": named by theme.json, cannot be read\n";
            return std::nullopt;
        }
        package.files.push_back(ThemePackageFile{.path = path, .bytes = std::move(*bytes)});
    }
    package.manifest = std::move(*manifest);
    return package;
}

// Installs each --library package into `library`, in order; false after
// printing a refused package's findings, or naming what could not be read
// (`status` then says which).
bool install_library(const Arguments& arguments, ThemeLibrary& library, std::int32_t& status) {
    for (const std::string& directory : arguments.library) {
        std::optional<ThemePackage> package = read_package(directory);
        if (!package) {
            status = exit_usage;
            return false;
        }
        const std::vector<ThemeCompileDiagnostic> refused = library.install(*package);
        if (!refused.empty()) {
            std::cerr << directory << ": cannot be installed as a library package\n";
            for (const ThemeCompileDiagnostic& diagnostic : refused) {
                std::cerr << gui_forms::format_theme_diagnostic(diagnostic) << '\n';
            }
            status = exit_refused;
            return false;
        }
    }
    return true;
}

// Reads each --controls file into `vocabulary`; false after naming a file
// that cannot be read or is refused (`status` then says which).
bool read_declarations(const Arguments& arguments, DeclaredVocabulary& vocabulary, std::int32_t& status) {
    const std::span<const gui_forms::ControlAnatomy> stock = gui_forms::stock_control_anatomies();
    vocabulary.controls.assign(stock.begin(), stock.end());
    vocabulary.primitives = gui_forms::builtin_primitive_registry();
    vocabulary.effects = gui_forms::built_in_effect_registry();
    const std::size_t built_in = vocabulary.primitives.primitives().size();
    for (const std::string& path : arguments.controls) {
        const std::optional<std::string> text = read_file(path);
        if (!text) {
            std::cerr << path << ": cannot be read\n";
            status = exit_usage;
            return false;
        }
        gui_forms::ControlDeclarationsRead read = gui_forms::read_control_declarations(*text);
        if (read.declarations == nullptr) {
            std::cerr << path << ":" << read.line << ": " << read.error << '\n';
            status = exit_refused;
            return false;
        }
        const gui_forms::ControlDeclarations& declarations = *read.declarations;
        for (const gui_forms::ControlAnatomy& anatomy : declarations.controls()) {
            vocabulary.controls.push_back(anatomy);
        }
        const std::span<const gui_forms::EnginePrimitive* const> declared = declarations.primitives().primitives();
        for (std::size_t index = built_in; index < declared.size(); ++index) {
            const gui_forms::RegistrationOutcome outcome = vocabulary.primitives.register_primitive(*declared[index]);
            if (outcome != gui_forms::RegistrationOutcome::registered) {
                std::cerr << path << ": primitive " << (*declared[index]).descriptor().name << ": "
                          << gui_forms::registration_outcome_name(outcome) << '\n';
                status = exit_refused;
                return false;
            }
        }
        const gui_forms::EffectRegistry& effects = declarations.effects();
        for (std::size_t index = 0U; index < effects.count(); ++index) {
            const gui_forms::EffectRegistrationOutcome outcome = vocabulary.effects.add(effects.at(index));
            if (outcome != gui_forms::EffectRegistrationOutcome::registered) {
                std::cerr << path << ": effect " << (*effects.at(index).declaration).name
                          << " is not registered beside the built-in effects (a duplicate, or the registry full)\n";
                status = exit_refused;
                return false;
            }
        }
        for (const std::string& value : declarations.published_values()) {
            const bool held = std::find(vocabulary.published_values.begin(), vocabulary.published_values.end(), value) !=
                              vocabulary.published_values.end();
            if (!held) {
                vocabulary.published_values.push_back(value);
            }
        }
        vocabulary.files.push_back(std::move(read.declarations));
    }
    return true;
}

// Prints `diagnostics`, one per line, then how to supply an import nothing
// installs when one is among them; whether any is a warning.
bool print_diagnostics(std::span<const ThemeCompileDiagnostic> diagnostics) {
    bool warned = false;
    bool import_missing = false;
    for (const ThemeCompileDiagnostic& diagnostic : diagnostics) {
        std::cerr << gui_forms::format_theme_diagnostic(diagnostic) << '\n';
        if (diagnostic.severity == ThemeDiagnosticSeverity::warning) {
            warned = true;
        }
        if (diagnostic.name == "import_not_installed") {
            import_missing = true;
        }
    }
    if (import_missing) {
        std::cerr << "note: an @import names an installed package, not one of the cascade; pass the imported "
                     "package's directory with --library <package directory> (gui_forms_add_theme_check LIBRARY)\n";
    }
    return warned;
}

std::int32_t check(const Arguments& arguments) {
    std::vector<ThemePackage> packages{};
    packages.reserve(arguments.packages.size());
    for (const std::string& directory : arguments.packages) {
        std::optional<ThemePackage> package = read_package(directory);
        if (!package) {
            return exit_usage;
        }
        packages.push_back(std::move(*package));
    }
    ThemeLibrary library{};
    std::int32_t status = exit_valid;
    if (!install_library(arguments, library, status)) {
        return status;
    }
    DeclaredVocabulary vocabulary{};
    if (!read_declarations(arguments, vocabulary, status)) {
        return status;
    }
    const ThemeCompileOptions options = vocabulary.options(arguments.base);
    const ThemeValidation validation = gui_forms::validate_theme_packages(packages, library, options);
    const bool warned = print_diagnostics(validation.diagnostics);
    const bool passed = validation.valid && !(arguments.warnings_as_errors && warned);
    if (!passed) {
        return exit_refused;
    }
    if (!arguments.stamp.empty()) {
        std::ofstream stamp(arguments.stamp, std::ios::binary | std::ios::trunc);
        stamp << "checked\n";
        if (!stamp) {
            std::cerr << arguments.stamp << ": cannot be written\n";
            return exit_usage;
        }
    }
    return exit_valid;
}

// Prints the depth report of the packages compiled onto the base, or of the
// familiar theme named.
std::int32_t report_depth(const Arguments& arguments) {
    // The registry outlives the theme, whose images it holds, and the
    // declarations the theme whose primitives it borrows.
    DeclaredVocabulary vocabulary{};
    gui_forms::ImageRegistry images{};
    std::shared_ptr<const gui_forms::Theme> theme{};
    if (!arguments.familiar.empty()) {
        theme = gui_forms::built_in_theme(arguments.familiar);
        if (theme == nullptr) {
            std::cerr << arguments.familiar << ": no built-in theme of that name\n";
            return exit_usage;
        }
    } else {
        std::vector<ThemePackage> packages{};
        for (const std::string& directory : arguments.packages) {
            std::optional<ThemePackage> package = read_package(directory);
            if (!package) {
                return exit_usage;
            }
            packages.push_back(std::move(*package));
        }
        ThemeLibrary library{};
        std::int32_t status = exit_valid;
        if (!install_library(arguments, library, status)) {
            return status;
        }
        if (!read_declarations(arguments, vocabulary, status)) {
            return status;
        }
        const ThemeCompileOptions options = vocabulary.options(arguments.base);
        const gui_forms::ThemeCompileResult result = gui_forms::compile_theme_packages(packages, library, images, options);
        static_cast<void>(print_diagnostics(result.diagnostics()));
        if (!result.succeeded()) {
            return exit_refused;
        }
        theme = result.theme();
    }
    if (theme == nullptr) {
        return exit_refused;
    }
    gui_forms::ThemeDepthReading reading{};
    gui_forms::read_theme_depth(*theme, reading);
    std::cout << gui_forms::theme_depth_report(reading);
    return exit_valid;
}

// Writes `bytes` to `path`; false, with one line, when it cannot.
bool write_bytes(const std::string& path, const std::span<const std::byte> bytes) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    for (const std::byte byte : bytes) {
        stream.put(static_cast<char>(byte));
    }
    stream.close();
    if (!stream) {
        std::cerr << path << ": cannot be written\n";
        return false;
    }
    return true;
}

// The theme a bake is made from: GUI.Theme in the mode named, at its own
// accent, not following the host's; any other built-in theme as it is.
std::shared_ptr<const gui_forms::Theme> bake_source(const Arguments& arguments) {
    if (arguments.familiar == "gui-theme") {
        gui_forms::GuiThemeSeed seed{};
        seed.follows_host = false;
        seed.mode = arguments.mode;
        gui_forms::PerceptualThemeBuild build = gui_forms::build_gui_theme(seed);
        static_cast<void>(print_diagnostics(build.build.diagnostics));
        return build.build.theme;
    }
    if (arguments.mode != gui_forms::GuiThemeMode::depth) {
        std::cerr << arguments.familiar << ": only gui-theme has a Color mode\n";
        return nullptr;
    }
    return gui_forms::built_in_theme(arguments.familiar);
}

// --bake with package directories: the program's packages compiled onto the
// base, their theme's definition written as a bake.
std::int32_t bake_packages(const Arguments& arguments) {
    std::vector<ThemePackage> packages{};
    packages.reserve(arguments.packages.size());
    for (const std::string& directory : arguments.packages) {
        std::optional<ThemePackage> package = read_package(directory);
        if (!package) {
            return exit_usage;
        }
        packages.push_back(std::move(*package));
    }
    ThemeLibrary library{};
    std::int32_t status = exit_valid;
    if (!install_library(arguments, library, status)) {
        return status;
    }
    // The vocabulary outlives the compile, whose options borrow it.
    DeclaredVocabulary vocabulary{};
    if (!read_declarations(arguments, vocabulary, status)) {
        return status;
    }
    ThemeCompileOptions options = vocabulary.options(arguments.base);
    // Color: GUI.Theme's variant, at its own accent (a fixed theme does not
    // follow the host's), as Application::create compiles
    // ApplicationThemeConfig::mode.
    if (arguments.mode == gui_forms::GuiThemeMode::color) {
        options.accent_seeding.derivation = gui_forms::ThemeAccentDerivation::gui_theme;
        options.accent_seeding.mode = gui_forms::GuiThemeMode::color;
        options.accent_seeding.follows_host = false;
    }
    // A bake holds no program primitives, so the vocabulary's registry (a
    // copy of the built-in one, which the theme would hold) gives way to
    // the built-in registry itself when the declarations add none: the
    // program's own registry at run time starts from the same built-ins.
    // Declared primitives stay, and the bake refuses them.
    if ((*options.primitives).primitives().size() == gui_forms::builtin_primitive_registry().primitives().size()) {
        options.primitives = nullptr;
    }
    const gui_forms::detail::ProgramThemeBake made = gui_forms::detail::bake_program_theme(packages, library, options);
    static_cast<void>(print_diagnostics(made.diagnostics));
    const std::string& named = arguments.packages.back();
    if (!made.baked) {
        if (!made.written.refusal.empty()) {
            std::cerr << named << ": cannot be baked: " << made.written.refusal << '\n';
        }
        return exit_refused;
    }
    return write_bytes(arguments.bake, made.written.bytes) ? exit_valid : exit_usage;
}

// The theme a FIXED_THEME program makes from the theme bake at `path`; null,
// with one line, when it cannot be read.
std::shared_ptr<const gui_forms::Theme> baked_theme(const std::string& path) {
    const std::optional<std::string> bytes = read_file(path);
    gui_forms::ThemeDefinition definition{};
    gui_forms::theme_language::KeptPalette palette{};
    const bool read =
        bytes && gui_forms::detail::read_theme_bake(std::as_bytes(std::span<const char>(*bytes)), definition, palette);
    if (!read) {
        std::cerr << path << ": not a theme bake this engine reads\n";
        return nullptr;
    }
    std::shared_ptr<const gui_forms::Theme> theme = gui_forms::detail::theme_from_bake(definition, palette);
    return theme;
}

// --bake --inline-style: the style's rule sheet, compiled against `theme`
// for the stock control named, written as a bake with its .bound flag.
std::int32_t bake_inline_style(const Arguments& arguments, const gui_forms::Theme& theme) {
    const std::optional<std::string> text = read_file(arguments.inline_style);
    if (!text) {
        std::cerr << arguments.inline_style << ": cannot be read\n";
        return exit_usage;
    }
    const gui_forms::ControlAnatomy* anatomy = nullptr;
    for (const gui_forms::ControlAnatomy& candidate : gui_forms::stock_control_anatomies()) {
        if (candidate.control_id == arguments.control) {
            anatomy = &candidate;
        }
    }
    if (anatomy == nullptr) {
        std::cerr << arguments.control << ": no stock control type of that id\n";
        return exit_usage;
    }
    const std::string file = "inline:" + arguments.inline_style;
    std::vector<ThemeCompileDiagnostic> diagnostics{};
    gui_forms::ThemeRuleSheet sheet{};
    bool bound = false;
    const bool compiled = gui_forms::detail::compile_inline_style_sheet(*text, *anatomy, arguments.stable_id, file,
                                                                       theme, diagnostics, sheet, bound);
    const bool warned = print_diagnostics(diagnostics);
    if (!compiled || (arguments.warnings_as_errors && warned)) {
        return exit_refused;
    }
    const gui_forms::detail::ThemeBakeWrite written = gui_forms::detail::write_rule_sheet_bake(sheet);
    if (!written.refusal.empty()) {
        std::cerr << arguments.inline_style << ": cannot be baked: " << written.refusal << '\n';
        return exit_refused;
    }
    gui_forms::ThemeRuleSheet read{};
    if (!gui_forms::detail::read_rule_sheet_bake(written.bytes, read) || !(read == sheet)) {
        std::cerr << arguments.inline_style << ": its bake does not read back as the sheet it was written from\n";
        return exit_refused;
    }
    if (!write_bytes(arguments.bake, written.bytes)) {
        return exit_usage;
    }
    const std::array<std::byte, 1> flag{bound ? std::byte{'1'} : std::byte{'0'}};
    return write_bytes(arguments.bake + ".bound", flag) ? exit_valid : exit_usage;
}

// --bake: the theme's definition, or the inline style's rule sheet, written
// as a bake.
std::int32_t bake(const Arguments& arguments) {
    if (!arguments.packages.empty()) {
        return bake_packages(arguments);
    }
    if (!arguments.theme_bake.empty()) {
        const std::shared_ptr<const gui_forms::Theme> baked = baked_theme(arguments.theme_bake);
        if (baked == nullptr) {
            return exit_usage;
        }
        return bake_inline_style(arguments, *baked);
    }
    const std::shared_ptr<const gui_forms::Theme> theme = bake_source(arguments);
    if (theme == nullptr) {
        std::cerr << arguments.familiar << ": no built-in theme of that name, or it did not build\n";
        return exit_usage;
    }
    if (arguments.inline_style.empty()) {
        gui_forms::ThemeDefinition definition = (*theme).definition();
        // A fixed theme keeps its accent: it does not follow the host's.
        definition.accent_seeding.follows_host = false;
        // With the palette its compilation resolved, which an inline style's
        // role() reads against the baked theme.
        const gui_forms::theme_language::KeptPalette& palette = gui_forms::detail::theme_palette(*theme);
        const gui_forms::detail::ThemeBakeWrite written = gui_forms::detail::write_theme_bake(definition, palette);
        if (!written.refusal.empty()) {
            std::cerr << arguments.familiar << ": cannot be baked: " << written.refusal << '\n';
            return exit_refused;
        }
        gui_forms::ThemeDefinition read{};
        gui_forms::theme_language::KeptPalette read_palette{};
        if (!gui_forms::detail::read_theme_bake(written.bytes, read, read_palette) || !(read == definition) ||
            read_palette != palette) {
            std::cerr << arguments.familiar << ": its bake does not read back as the theme it was written from\n";
            return exit_refused;
        }
        return write_bytes(arguments.bake, written.bytes) ? exit_valid : exit_usage;
    }
    return bake_inline_style(arguments, *theme);
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> words(argv, static_cast<std::size_t>(argc));
    // Reading the arguments allocates too, so it is inside the boundary
    // (STXC A5).
    try {
        const std::vector<std::string_view> views = command_words(words);
        const std::optional<Arguments> arguments = read_arguments(views);
        if (!arguments) {
            print_usage();
            return exit_usage;
        }
        std::int32_t status = exit_valid;
        if (!(*arguments).bake.empty()) {
            status = bake(*arguments);
        } else if ((*arguments).depth) {
            status = report_depth(*arguments);
        } else {
            status = check(*arguments);
        }
        return status;
    } catch (const std::exception& failure) {
        // The program's boundary: an allocation or a stream that failed.
        std::cerr << "gui_forms_theme_check: " << failure.what() << '\n';
        return exit_usage;
    }
}

// The GUI.Forms theme check (owner request 2026-11-09, the product ports):
// compiles a program's theme packages at build time, as
// ApplicationResources::compile_theme_packages will at run time, so a bad
// sheet fails the build instead of Application::create. Shipped in the SDK
// and run by gui_forms_add_theme_check (cmake/GUIFormsThemes.cmake).
//
//   gui_forms_theme_check [--base gui-forms|windows-professional]
//                         [--warnings-as-errors] [--stamp <file>]
//                         [--library <package directory>]...
//                         <package directory>...
//   gui_forms_theme_check --depth [--base ...] [--library <directory>]...
//                         [<package directory>...]
//   gui_forms_theme_check --depth --familiar <id>
//
// With --depth (perceptual depth, owner 2026-11-29) it compiles the
// packages (the base alone when none is named), or builds the familiar
// theme named, and prints its depth report to standard output: each
// layer's ground, ink and step per scheme, and every relation measured.
//
// Each directory holds a package's theme.json and the files its manifest
// names (every "path" field); the packages are one cascade in command-line
// order, onto the base (gui-forms unless named), with the stock control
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

#include "gui_forms/engine/effect_registry/effect_registry.hpp"
#include "gui_forms/theme.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/theme/perception/theme_depth.hpp"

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
};

void print_usage() {
    std::cerr << "usage: gui_forms_theme_check [--base gui-forms|windows-professional] [--warnings-as-errors]\n"
                 "                             [--stamp <file>] [--library <package directory>]...\n"
                 "                             <package directory>...\n"
                 "       gui_forms_theme_check --depth [--base ...] [--library <package directory>]...\n"
                 "                             [<package directory>...]\n"
                 "       gui_forms_theme_check --depth --familiar <id>\n";
}

// Reads the command line; none when it is malformed.
std::optional<Arguments> read_arguments(std::span<char* const> words) {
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
            if (base == "gui-forms") {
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
        } else if (!word.starts_with("--")) {
            arguments.packages.emplace_back(word);
        } else {
            return std::nullopt;
        }
    }
    if (arguments.packages.empty() && !arguments.depth) return std::nullopt;
    if (!arguments.familiar.empty() && (!arguments.depth || !arguments.packages.empty() || !arguments.library.empty())) {
        return std::nullopt;
    }
    return arguments;
}

// The bytes of `path`, or none when it cannot be read.
std::optional<std::string> read_file(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return std::nullopt;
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
        if (colon) opening = manifest.find('"', cursor + 1U);
        std::size_t closing = std::string_view::npos;
        if (opening != std::string_view::npos) closing = manifest.find('"', opening + 1U);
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

// Prints `diagnostics`, one per line, then how to supply an import nothing
// installs when one is among them; whether any is a warning.
bool print_diagnostics(std::span<const ThemeCompileDiagnostic> diagnostics) {
    bool warned = false;
    bool import_missing = false;
    for (const ThemeCompileDiagnostic& diagnostic : diagnostics) {
        std::cerr << gui_forms::format_theme_diagnostic(diagnostic) << '\n';
        if (diagnostic.severity == ThemeDiagnosticSeverity::warning) warned = true;
        if (diagnostic.name == "import_not_installed") import_missing = true;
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
        if (!package) return exit_usage;
        packages.push_back(std::move(*package));
    }
    ThemeLibrary library{};
    std::int32_t status = exit_valid;
    if (!install_library(arguments, library, status)) return status;
    ThemeCompileOptions options{};
    options.controls = gui_forms::stock_control_anatomies();
    options.base = arguments.base;
    options.effects = &gui_forms::built_in_effect_registry();
    const ThemeValidation validation = gui_forms::validate_theme_packages(packages, library, options);
    const bool warned = print_diagnostics(validation.diagnostics);
    const bool passed = validation.valid && !(arguments.warnings_as_errors && warned);
    if (!passed) return exit_refused;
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
    // The registry outlives the theme, whose images it holds.
    gui_forms::ImageRegistry images{};
    std::shared_ptr<const gui_forms::Theme> theme{};
    if (!arguments.familiar.empty()) {
        const stxlib::Optional<gui_forms::FamiliarTheme> named = gui_forms::familiar_theme_named(arguments.familiar);
        if (named.absent()) {
            std::cerr << arguments.familiar << ": no familiar theme of that name\n";
            return exit_usage;
        }
        theme = gui_forms::familiar_theme(*named.value());
    } else {
        std::vector<ThemePackage> packages{};
        for (const std::string& directory : arguments.packages) {
            std::optional<ThemePackage> package = read_package(directory);
            if (!package) return exit_usage;
            packages.push_back(std::move(*package));
        }
        ThemeLibrary library{};
        std::int32_t status = exit_valid;
        if (!install_library(arguments, library, status)) return status;
        ThemeCompileOptions options{};
        options.controls = gui_forms::stock_control_anatomies();
        options.base = arguments.base;
        options.effects = &gui_forms::built_in_effect_registry();
        const gui_forms::ThemeCompileResult result = gui_forms::compile_theme_packages(packages, library, images, options);
        static_cast<void>(print_diagnostics(result.diagnostics()));
        if (!result.succeeded()) return exit_refused;
        theme = result.theme();
    }
    if (theme == nullptr) return exit_refused;
    gui_forms::ThemeDepthReading reading{};
    gui_forms::read_theme_depth(*theme, reading);
    std::cout << gui_forms::theme_depth_report(reading);
    return exit_valid;
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> words(argv, static_cast<std::size_t>(argc));
    // Reading the arguments allocates too, so it is inside the boundary
    // (STXC A5).
    try {
        const std::optional<Arguments> arguments = read_arguments(words);
        if (!arguments) {
            print_usage();
            return exit_usage;
        }
        const std::int32_t status = (*arguments).depth ? report_depth(*arguments) : check(*arguments);
        return status;
    } catch (const std::exception& failure) {
        // The program's boundary: an allocation or a stream that failed.
        std::cerr << "gui_forms_theme_check: " << failure.what() << '\n';
        return exit_usage;
    }
}

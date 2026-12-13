#include "gui_forms/theme/theme_compiler/theme_compiler.hpp"

#include "gui_forms/integrity/sha256/sha256.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The theme compiler's value types: its results, its diagnostics' text and
// the one-sheet package. The compiling itself is in
// src/core/engine/theme_compiler, which builds the engine's compiled rules.

namespace gui_forms {

std::string format_theme_diagnostic(const ThemeCompileDiagnostic& diagnostic) {
    std::string line{};
    if (!diagnostic.file.empty()) {
        line += diagnostic.file;
        if (diagnostic.line != 0U) {
            line += ':' + std::to_string(diagnostic.line) + ':' + std::to_string(diagnostic.column);
        }
        line += ": ";
    }
    line += diagnostic.severity == ThemeDiagnosticSeverity::error ? "error " : "warning ";
    line += diagnostic.code;
    if (!diagnostic.name.empty()) {
        line += ' ' + diagnostic.name;
    }
    if (!diagnostic.detail.empty()) {
        line += ": " + diagnostic.detail;
    }
    if (!diagnostic.rule.empty()) {
        line += " (in " + diagnostic.rule;
    }
    if (!diagnostic.rule.empty() && !diagnostic.property.empty()) {
        line += ", " + diagnostic.property;
    }
    if (!diagnostic.rule.empty()) {
        line += ')';
    }
    return line;
}

namespace {

// `text` as the inside of a JSON string: a quote, a backslash and the
// control characters escaped; every other byte as it is (UTF-8 passes
// through).
std::string json_string_body(std::string_view text) {
    static constexpr char hex_digits[] = "0123456789abcdef";
    std::string escaped;
    escaped.reserve(text.size());
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            escaped.push_back('\\');
            escaped.push_back(character);
        } else if (byte < 0x20U) {
            escaped.append("\\u00");
            escaped.push_back(hex_digits[byte >> 4U]);
            escaped.push_back(hex_digits[byte & 0x0FU]);
        } else {
            escaped.push_back(character);
        }
    }
    return escaped;
}

} // namespace

ThemePackage theme_sheet_package(std::string_view sheet, std::string_view name) {
    std::array<char, sha256_hex_digits> digest{};
    format_sha256_hex(sha256_of_text(sheet), digest);
    const std::string_view digest_text(digest.data(), digest.size());
    ThemePackage package{};
    package.manifest.append("{\"format\": \"gui-forms-theme/1\", \"name\": \"");
    package.manifest.append(json_string_body(name));
    package.manifest.append("\", \"version\": \"1.0.0\", \"engine\": \">=0.3\", "
                            "\"sheet\": {\"path\": \"sheet.theme.css\", \"sha256\": \"");
    package.manifest.append(digest_text);
    package.manifest.append("\"}}");
    ThemePackageFile file{};
    file.path = "sheet.theme.css";
    file.bytes = std::string(sheet);
    package.files.push_back(std::move(file));
    return package;
}

ThemeCompileResult::ThemeCompileResult(std::variant<Compiled, Refused> state) noexcept : state_(std::move(state)) {}

ThemeCompileResult ThemeCompileResult::compiled(std::shared_ptr<const Theme> theme,
                                                std::vector<ThemeCompileDiagnostic> warnings) noexcept {
    return ThemeCompileResult(Compiled{.theme = std::move(theme), .warnings = std::move(warnings)});
}

ThemeCompileResult ThemeCompileResult::refused(std::vector<ThemeCompileDiagnostic> diagnostics) noexcept {
    return ThemeCompileResult(Refused{.diagnostics = std::move(diagnostics)});
}

bool ThemeCompileResult::succeeded() const noexcept { return std::holds_alternative<Compiled>(state_); }

std::shared_ptr<const Theme> ThemeCompileResult::theme() const noexcept {
    const Compiled* const compiled = std::get_if<Compiled>(&state_);
    if (compiled == nullptr) {
        return nullptr;
    }
    return (*compiled).theme;
}

std::span<const ThemeCompileDiagnostic> ThemeCompileResult::diagnostics() const noexcept {
    const Compiled* const compiled = std::get_if<Compiled>(&state_);
    if (compiled != nullptr) {
        return (*compiled).warnings;
    }
    const Refused* const refused = std::get_if<Refused>(&state_);
    if (refused != nullptr) {
        return (*refused).diagnostics;
    }
    return {};
}

InlineStyleResult::InlineStyleResult(std::variant<Applied, Refused> state) noexcept : state_(std::move(state)) {}

InlineStyleResult InlineStyleResult::applied(std::vector<ThemeCompileDiagnostic> warnings) noexcept {
    return InlineStyleResult(Applied{.warnings = std::move(warnings)});
}

InlineStyleResult InlineStyleResult::refused(std::vector<ThemeCompileDiagnostic> diagnostics) noexcept {
    return InlineStyleResult(Refused{.diagnostics = std::move(diagnostics)});
}

bool InlineStyleResult::succeeded() const noexcept { return std::holds_alternative<Applied>(state_); }

std::span<const ThemeCompileDiagnostic> InlineStyleResult::diagnostics() const noexcept {
    const Applied* const applied = std::get_if<Applied>(&state_);
    if (applied != nullptr) {
        return (*applied).warnings;
    }
    const Refused* const refused = std::get_if<Refused>(&state_);
    if (refused != nullptr) {
        return (*refused).diagnostics;
    }
    return {};
}

} // namespace gui_forms

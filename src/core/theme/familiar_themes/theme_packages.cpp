#include "theme_packages.hpp"
#include "gui_forms/types/engine_types/engine_types.hpp"
#include "../../theme_language/package/theme_package.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace gui_forms::detail {
namespace {

#include "theme_packages.inc"

std::string text_of(std::span<const unsigned char> bytes) {
    std::string text(bytes.size(), '\0');
    for (std::size_t index = 0U; index < bytes.size(); ++index) {
        text[index] = static_cast<char>(bytes[index]);
    }
    return text;
}

} // namespace

std::span<const EmbeddedThemePackage> built_in_theme_packages() noexcept {
    return std::span<const EmbeddedThemePackage>(embedded_theme_packages);
}

ThemePackage built_in_theme_package(std::string_view id) {
    ThemePackage package{};
    for (const EmbeddedThemeFile& file : embedded_theme_files) {
        if (file.theme != id) {
            continue;
        }
        if (file.path == "theme.json") {
            package.manifest = text_of(file.bytes);
            continue;
        }
        ThemePackageFile entry{};
        entry.path = std::string(file.path);
        entry.bytes = text_of(file.bytes);
        package.files.push_back(std::move(entry));
    }
    return package;
}

std::string built_in_theme_variant(std::string_view id, std::string_view variant) {
    const ThemePackage package = built_in_theme_package(id);
    theme_language::ThemePackageBytes bytes{};
    bytes.manifest = package.manifest;
    for (const ThemePackageFile& file : package.files) {
        bytes.files.push_back(theme_language::ThemePackageEntry{file.path, file.bytes});
    }
    theme_language::VerifiedThemePack pack{};
    theme_language::ThemeDiagnostic problem{};
    if (theme_language::verify_theme_package(bytes, current_engine_version, pack, problem) !=
        theme_language::ThemePackageOutcome::verified) {
        return {};
    }
    for (std::size_t index = 0U; index < pack.manifest.variants.size(); ++index) {
        if (pack.manifest.variants[index].name == variant) {
            return std::move(pack.variants[index]);
        }
    }
    return {};
}

} // namespace gui_forms::detail

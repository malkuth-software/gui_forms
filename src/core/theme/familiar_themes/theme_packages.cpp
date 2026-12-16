#include "theme_packages.hpp"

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

} // namespace gui_forms::detail

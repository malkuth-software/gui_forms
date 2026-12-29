#pragma once

#include "../../core/collections/vector.hpp"
#include "../../core/failure/proven_calls.hpp"

#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The sources behind each Gallery page, for the page header's Source button.
// cmake/GalleryPageSources.cmake embeds a program's page builders, the shared
// page parts and the page form documents at build time, one include for each
// program; the program's table (program_pages.hpp) carries them, and this
// header names the files that make each page.
namespace gui_forms::gallery::page_sources {

// One embedded file: its path in the source tree and its bytes (UTF-8).
struct EmbeddedSource final {
    std::string_view path{};
    const unsigned char* bytes{};
    std::size_t size{};
};

// The pages declared together in demo/gallery_form_pages.form.
inline constexpr stx::Array<std::string_view, 3> window_form_pages{"basics", "values", "retained-rows"};
// The pages that share demo_parts.hpp.
inline constexpr stx::Array<std::string_view, 3> composition_pages{"lcd-panes", "chart-marks", "hit-areas"};
// The graphics-engine exhibits that share graphics_exhibit.hpp and .cpp.
inline constexpr stx::Array<std::string_view, 7> graphics_pages{"graphics-polygons", "graphics-curves",
                                                                "graphics-paths",    "graphics-stress",
                                                                "graphics-spheres",  "graphics-mesh",
                                                                "graphics-surface"};

// The file name of `path` without its directory and extension.
[[nodiscard]] inline std::string_view path_stem(std::string_view path GUI_FORMS_LIFETIMEBOUND) noexcept {
    // remove_prefix and remove_suffix, not substr: both offsets come from rfind
    // and are in range, and substr's out_of_range path would be a throw site.
    std::string_view name = path;
    const std::size_t slash = name.rfind('/');
    if (slash != std::string_view::npos) {
        name.remove_prefix(slash + 1U);
    }
    const std::size_t dot = name.rfind('.');
    if (dot != std::string_view::npos) {
        name.remove_suffix(name.size() - dot);
    }
    return name;
}

[[nodiscard]] inline bool listed(std::string_view page_id, std::span<const std::string_view> pages) noexcept {
    for (const std::string_view page : pages) {
        if (page == page_id) {
            return true;
        }
    }
    return false;
}

// The files that make page `page_id`, page code first: its builder, its
// form document, and the shared files it is composed with. Empty for an
// unknown page. The answer points into `embedded`, which is static.
[[nodiscard]] inline std::vector<const EmbeddedSource*> page_files(std::span<const EmbeddedSource> embedded,
                                                                   std::string_view page_id) {
    std::vector<const EmbeddedSource*> files{};
    stx::Vector<const EmbeddedSource*> documents{};
    stx::Vector<const EmbeddedSource*> shared{};
    const bool window_page = listed(page_id, window_form_pages);
    const bool composition = listed(page_id, composition_pages);
    const bool graphics = listed(page_id, graphics_pages);
    for (const EmbeddedSource& file : embedded) {
        const std::string_view stem = path_stem(file.path);
        const bool form = file.path.ends_with(".form");
        if (stem == page_id && !form) {
            files.push_back(&file);
        }
        if (stem == page_id && form) {
            documents.append_or_throw(&file);
        }
        if (window_page && file.path == "demo/gallery_form_pages.form") {
            documents.append_or_throw(&file);
        }
        if (composition && stem == "demo_parts") {
            shared.append_or_throw(&file);
        }
        if (graphics && stem == "graphics_exhibit") {
            shared.append_or_throw(&file);
        }
    }
    for (const EmbeddedSource* file : documents.view()) {
        files.push_back(file);
    }
    for (const EmbeddedSource* file : shared.view()) {
        files.push_back(file);
    }
    return files;
}

// The embedded file's text.
[[nodiscard]] inline std::string file_text(const EmbeddedSource& file) {
    std::string text(file.size, '\0');
    for (std::size_t at = 0; at < file.size; ++at) {
        text[at] = static_cast<char>(file.bytes[at]);
    }
    return text;
}

} // namespace gui_forms::gallery::page_sources

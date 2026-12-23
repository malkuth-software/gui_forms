#pragma once

#include "page_sources.hpp"
#include "pages/pages.hpp"
#include "program_part.hpp"

#include "gallery_model.hpp"
#include "gallery_page_specs.hpp"

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

namespace gui_forms::gallery {

// One program's table: static data of the program's own library
// (programs/controls_program.cpp, programs/graphics_program.cpp), which the
// shell reads and which names the page builders the program links.
struct GalleryProgramPages final {
    // gallery_program_name().
    std::string_view name{};
    // The program's pages (demo/gallery_page_specs.hpp) and, for each, its
    // builder. The shell refuses a page without one (std::logic_error).
    std::span<const GalleryPageSpec> pages{};
    std::span<const pages::PageBuilderEntry> builders{};
    // The files the page header's Source button shows.
    std::span<const page_sources::EmbeddedSource> sources{};
    // Makes the program's part over the window's model, which outlives it.
    std::unique_ptr<GalleryProgramPart> (*make_part)(GalleryModel& model){};
};

// Whether `builders` names each page of `pages` exactly once and no other
// page, for the programs' compile-time checks.
[[nodiscard]] consteval bool builders_cover_pages(std::span<const GalleryPageSpec> pages,
                                                  std::span<const pages::PageBuilderEntry> builders) {
    for (const GalleryPageSpec& page : pages) {
        std::size_t found = 0U;
        for (const pages::PageBuilderEntry& builder : builders) {
            if (builder.id == page.id && builder.build != nullptr) {
                ++found;
            }
        }
        if (found != 1U) {
            return false;
        }
    }
    return pages.size() == builders.size();
}

} // namespace gui_forms::gallery

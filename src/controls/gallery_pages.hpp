#pragma once

#include "gallery/context/gallery_context.hpp"
#include "gui_forms/window/window.hpp"

#include <memory>
#include <string_view>

namespace gui_forms::gallery {

// Completes the Gallery window's shell (demo/gallery.form) from the
// program's page table (compiled->program): navigation rows grouped by
// catalog category in gallery.sidebar, and one retained surface per page in
// gallery.content, whose body holds what the page's builder adds. The shell's page context, stored in the root's Tag, owns
// `compiled`; the navigation and the live-motion switch are window rules.
// Call once, after compiled->attach(window). Throws std::logic_error for a
// page without a builder, or a refused rule.
void build_gallery_shell(GalleryWindow& window, std::shared_ptr<GalleryContext> compiled);

// Has the program make what needs the window its pages are in (UI Timer,
// ToolTip, providers, binding source; GalleryProgramPart::start) and shows
// the selected page. Call once, after build_gallery_shell.
void start_gallery_program(Window& window);

} // namespace gui_forms::gallery

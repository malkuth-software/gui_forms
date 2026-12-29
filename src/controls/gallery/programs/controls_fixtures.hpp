#pragma once

#include "gui_forms/window/window.hpp"

namespace gui_forms::gallery {

// Loads the Controls program's images into the window (a test card, folder
// icons, a nine-patch and a tile, all made in memory) and gives them to the
// pages that show them; names the control-spectrum page's default and
// Cancel buttons to the window. Call once, when the pages are attached.
void install_page_fixtures(Window& window);

}  // namespace gui_forms::gallery

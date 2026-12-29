#pragma once

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/window/window.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace gui_forms::gallery {

class GalleryWindow;
struct GalleryContext;

namespace pages {
struct PageContext;
} // namespace pages

// What one program adds to the Gallery's shell beyond its page builders:
// the state its pages share, its window rules, and the components that need
// the window. The Gallery's context owns the part (GalleryContext::part), so
// it lives as long as the window's controls and ends before the model its
// bindings read. Every call comes on the UI thread, from the shell.
class GalleryProgramPart {
public:
    GalleryProgramPart() = default;
    GalleryProgramPart(const GalleryProgramPart&) = delete;
    GalleryProgramPart& operator=(const GalleryProgramPart&) = delete;
    GalleryProgramPart(GalleryProgramPart&&) = delete;
    GalleryProgramPart& operator=(GalleryProgramPart&&) = delete;
    virtual ~GalleryProgramPart() = default;

    // Called once, before the shell builds a page: observes `gallery`, which
    // owns this part, and arms the program's rules on `window`.
    virtual void attach(GalleryContext& gallery, GalleryWindow& window) = 0;

    // Brings the program's pages up to date with the model after the
    // interaction `cause` (GalleryContext::synchronize).
    virtual void synchronize(std::string_view cause) = 0;

    // Adds to `controls` those of the program the relief style and a reset
    // reach.
    virtual void append_styled_controls(std::vector<Control::Ptr>& controls) const = 0;

    // Called once, when every page is in the window: makes what needs one.
    // `pages` owns, through the Gallery's context, this part.
    virtual void start(Window& window, const std::shared_ptr<pages::PageContext>& pages) = 0;
};

} // namespace gui_forms::gallery

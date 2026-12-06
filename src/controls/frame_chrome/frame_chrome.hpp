#pragma once

// The chrome of a frame drawn inside a window (DK decision 61): the in-window
// dialog's (TaskDialog) and an MDI document frame's (DockSite's document
// frames), and the caption buttons a frame shows on its caption or, while
// maximized, on the main menu strip (MenuStrip's document frame buttons).
// Drawn by the theme engine in one set of parts, so a theme styles every
// in-window frame alike: the face is the card family's, the caption band and
// its label the panel family's (the active frame's band `current`, with the
// accent keyline), the buttons the menu-item family's actuators and glyphs.
// Private to the controls' sources.

#include "gui_forms/control.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"

#include <cstdint>
#include <string_view>

namespace gui_forms::frame_chrome {

// One frame's chrome, in the surface's coordinates. An empty caption draws
// no band (a frame whose caption is hidden); `edge` draws the face's edge
// (a document frame's border); `accent` draws the caption's accent keyline
// along its top, `accent_height` tall. `keyed` gives each piece a key
// whose name no anatomy declares (frame_face, frame_edge, frame_caption,
// frame_accent, frame_title), for a surface that paints its declared parts
// (stage C, 2.10); off, the pieces are drawn unkeyed as before.
// `caption_key` names the caption band's key when keyed: a caller whose
// anatomy declares the band passes its part name, so that its theme's
// rule for that part reaches the band.
struct FrameChromePaint final {
    Rect face{};
    bool edge{};
    Rect caption{};
    Rect label{};
    std::string_view title{};
    FontSpec font{};
    AnatomyStateSet caption_states{};
    bool accent{};
    double accent_height{2.0};
    bool keyed{};
    std::string_view caption_key{"frame_caption"};
};

void paint_frame_chrome(Painter& painter, const Control& surface, const FrameChromePaint& chrome);

// A caption button's glyph: the window-state marks (PartMark::minimize,
// maximize and restore) and close.
enum class FrameButtonGlyph : std::uint8_t { minimize, maximize, restore, close };

// One caption button: its plate (flat at rest, a plate when hot or pressed)
// and its glyph, centred. `keyed` keys the plate frame_button and the glyph
// frame_glyph, each indexed by the mark, as FrameChromePaint::keyed.
void paint_frame_button(Painter& painter, const Control& surface, Rect button, Rect glyph, FrameButtonGlyph mark,
                        const AnatomyStateSet& states, bool keyed = false);

} // namespace gui_forms::frame_chrome

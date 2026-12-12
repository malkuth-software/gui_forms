#include "frame_chrome.hpp"

#include <cstddef>

// The in-window frames' shared chrome (frame_chrome.hpp).

namespace gui_forms::frame_chrome {

void paint_frame_chrome(Painter& painter, const Control& surface, const FrameChromePaint& chrome) {
    PartPaint part{};
    part.font = chrome.font;
    part.family = ControlVisualRole::card;
    part.role = PartRole::face;
    part.bounds = chrome.face;
    if (chrome.keyed) {
        part.key.set(PartKey{"frame_face", {}, {}});
    }
    paint_part(painter, surface, part);
    if (chrome.edge) {
        part.role = PartRole::edge;
        if (chrome.keyed) {
            part.key.set(PartKey{"frame_edge", {}, {}});
        }
        paint_part(painter, surface, part);
    }
    if (chrome.caption.empty()) {
        return;
    }
    part.family = ControlVisualRole::panel;
    part.role = PartRole::face;
    part.states = chrome.caption_states;
    part.bounds = chrome.caption;
    if (chrome.keyed) {
        part.key.set(PartKey{chrome.caption_key, {}, {}});
    }
    paint_part(painter, surface, part);
    if (chrome.accent) {
        part.role = PartRole::keyline;
        part.bounds = Rect{chrome.caption.x, chrome.caption.y, chrome.caption.width,
                           chrome.caption.height < chrome.accent_height ? chrome.caption.height : chrome.accent_height};
        part.accent.set(AccentIndex{0U});
        if (chrome.keyed) {
            part.key.set(PartKey{"frame_accent", {}, {}});
        }
        paint_part(painter, surface, part);
        part.accent.reset();
    }
    part.role = PartRole::label;
    part.bounds = chrome.label;
    part.text = lend_paint_text(chrome.title);
    if (chrome.keyed) {
        part.key.set(PartKey{"frame_title", {}, {}});
    }
    paint_part(painter, surface, part);
    part.text = {};
}

void paint_frame_button(Painter& painter, const Control& surface, Rect button, Rect glyph, FrameButtonGlyph mark,
                        const AnatomyStateSet& states, bool keyed) {
    const stxlib::Optional<std::size_t> index = stxlib::Optional<std::size_t>::of(static_cast<std::size_t>(mark));
    PartPaint part{};
    part.family = ControlVisualRole::menu_item;
    part.states = states;
    part.role = PartRole::actuator;
    part.bounds = button;
    if (keyed) {
        part.key.set(PartKey{"frame_button", {}, index});
    }
    paint_part(painter, surface, part);
    part.role = PartRole::glyph;
    part.bounds = glyph;
    if (keyed) {
        part.key.set(PartKey{"frame_glyph", {}, index});
    }
    switch (mark) {
    case FrameButtonGlyph::minimize:
        part.mark = PartMark::minimize;
        break;
    case FrameButtonGlyph::maximize:
        part.mark = PartMark::maximize;
        break;
    case FrameButtonGlyph::restore:
        part.mark = PartMark::restore;
        break;
    case FrameButtonGlyph::close:
        part.mark = PartMark::close;
        break;
    default:
        // A value outside the enumeration paints the button without a mark.
        break;
    }
    paint_part(painter, surface, part);
}

} // namespace gui_forms::frame_chrome

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace gui_forms {

// GUI.Forms SvgItem: a retained SVG picture, from one of two sources.
// - A drawing (set_drawing): the whole picture at its own viewport, its
//   natural size the drawing's intrinsic size, fitted to the client
//   rectangle by its viewBox and preserveAspectRatio. Share a VectorDrawing
//   (a pack's two-tone icon, a read file) across any number of items, each
//   with its own slot colours.
// - One item of a document (set_document): an element of a VectorDocument,
//   by id or element path. Its natural size is the item's own geometry in
//   the document (VectorDrawing::content_bounds of the item read alone),
//   and it paints exactly as it looks there, with the transforms, styles,
//   clips and masks of the elements holding it, through VectorDrawing's
//   painter emitter, cut out at that box. A client rectangle of another
//   size scales it uniformly, centred. Slot colours apply as to a drawing.
//
// A source write records the source and asks for layout. The settle (the
// next measure) reads the item and compares it with the picture shown: the
// control repaints only when the picture, its box or the source's kind
// changed, so a new document whose item reads the same, an edit elsewhere
// in the file, repaints nothing. Paint reads only what the settle kept.
class GUI_FORMS_API SvgItem final : public Control {
public:
    explicit SvgItem(StableId id, std::shared_ptr<const VectorDrawing> drawing = {});
    SvgItem(StableId id, std::shared_ptr<const VectorDocument> document, std::string item);

    // Show `drawing` whole, or nothing for null. Replaces a document.
    void set_drawing(std::shared_ptr<const VectorDrawing> drawing);
    // Show item `item` of `document` (an id without '#', an element path
    // such as "/svg/g[2]/path", or empty for the whole file). Replaces a
    // drawing.
    void set_document(std::shared_ptr<const VectorDocument> document, std::string item);
    // Show another item of the same document.
    void set_item(std::string item);
    // Supply the slot colours for this item without changing the shared drawing.
    void set_colours(VectorColours colours);

    // As of the last settle: the picture shown (null for none), its natural
    // size, and why a document's item shows nothing ("missing_element",
    // empty otherwise).
    [[nodiscard]] const std::shared_ptr<const VectorDrawing>& shown_drawing() const noexcept;
    [[nodiscard]] Size intrinsic_size() const noexcept;
    [[nodiscard]] std::string_view item_error() const noexcept;

    // Region and focus geometry are inherited from Control. The catalog
    // needs a distinct type id even when no drawing is attached.
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    [[nodiscard]] Size measure(Size available) override;
    void on_paint(Painter& painter, Rect local_damage) override;
    [[nodiscard]] bool shows_media_content() const noexcept override;
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;

private:
    // The settle: the source written since the last one, read and compared
    // with the picture shown.
    void settle_picture();

    // The source, as written.
    std::shared_ptr<const VectorDrawing> source_drawing_{};
    std::shared_ptr<const VectorDocument> document_{};
    std::string item_{};
    bool source_pending_{};
    // What the settle kept: the picture, the box it is cut out at in the
    // drawing's intrinsic units (the whole viewport for a drawing), whether
    // it is cut out (a document's item) and the item's refusal.
    std::shared_ptr<const VectorDrawing> shown_{};
    Rect box_{};
    bool cut_out_{};
    std::string error_{};
    VectorColours colours_{};
};

} // namespace gui_forms

// GUI.Forms SvgItem (include/gui_forms/controls/svg_item.hpp): a write
// records the source, the measure settles it, paint reads what was kept.

#include "gui_forms/controls/svg_item.hpp"

#include <algorithm>
#include <utility>

namespace gui_forms {

SvgItem::SvgItem(StableId id, std::shared_ptr<const VectorDrawing> drawing)
    : Control(std::move(id)), source_drawing_(std::move(drawing)), source_pending_(true) {}

SvgItem::SvgItem(StableId id, std::shared_ptr<const VectorDocument> document, std::string item)
    : Control(std::move(id)), document_(std::move(document)), item_(std::move(item)), source_pending_(true) {}

void SvgItem::set_drawing(std::shared_ptr<const VectorDrawing> drawing) {
    require_mutable();
    source_drawing_ = std::move(drawing);
    document_.reset();
    item_.clear();
    source_pending_ = true;
    invalidate(Dirty::layout);
}

void SvgItem::set_document(std::shared_ptr<const VectorDocument> document, std::string item) {
    require_mutable();
    document_ = std::move(document);
    item_ = std::move(item);
    source_drawing_.reset();
    source_pending_ = true;
    invalidate(Dirty::layout);
}

void SvgItem::set_item(std::string item) {
    require_mutable();
    item_ = std::move(item);
    source_pending_ = true;
    invalidate(Dirty::layout);
}

void SvgItem::set_colours(VectorColours colours) {
    require_mutable();
    colours_ = std::move(colours);
    invalidate(Dirty::paint);
}

const std::shared_ptr<const VectorDrawing>& SvgItem::shown_drawing() const noexcept {
    return shown_;
}

Size SvgItem::intrinsic_size() const noexcept {
    const Size size{box_.width, box_.height};
    return size;
}

std::string_view SvgItem::item_error() const noexcept {
    return error_;
}

const ControlAnatomy& SvgItem::anatomy() const noexcept {
    static const ControlAnatomy item{
        .control_id = "svg_item",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = {},
        .item_systems = {},
    };
    return item;
}

void SvgItem::settle_picture() {
    if (!source_pending_) {
        return;
    }
    source_pending_ = false;
    std::shared_ptr<const VectorDrawing> next{};
    Rect box{};
    std::string error{};
    const bool cut_out = document_ != nullptr;
    if (cut_out) {
        VectorReadResult read = (*document_).item(item_);
        next = std::move(read.drawing);
        error = std::move(read.error);
        if (next) {
            box = (*next).content_bounds();
        }
    } else if (source_drawing_) {
        next = source_drawing_;
        const Size size = (*next).intrinsic_size();
        box = Rect{0.0, 0.0, size.width, size.height};
    }
    bool same_picture = next == shown_;
    if (!same_picture && next && shown_) {
        same_picture = (*next).same_picture(*shown_);
    }
    const bool unchanged = same_picture && cut_out == cut_out_ && same_representation(box, box_);
    shown_ = std::move(next);
    box_ = box;
    cut_out_ = cut_out;
    error_ = std::move(error);
    if (!unchanged) {
        // A changed size reaches the parent through this measure's answer.
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

Size SvgItem::measure(Size available) {
    settle_picture();
    const Rect requested = requested_bounds();
    const Size natural = intrinsic_size();
    const double width = requested.width > 0 ? requested.width : natural.width;
    const double height = requested.height > 0 ? requested.height : natural.height;
    const Size measured{std::min(width, std::max(0.0, available.width)),
                        std::min(height, std::max(0.0, available.height))};
    return measured;
}

void SvgItem::on_paint(Painter& painter, Rect) {
    const Rect client = client_rectangle();
    if (!shown_ || client.empty()) {
        return;
    }
    if (!cut_out_) {
        static_cast<void>((*shown_).paint(painter, client, colours_));
        return;
    }
    if (box_.empty()) {
        return;
    }
    // The item's box placed in the client rectangle at one scale, centred:
    // the whole viewport goes where that puts it, so the item's pixels are
    // the document's (at its natural size, the box's origin at the client's).
    const double scale = std::min(client.width / box_.width, client.height / box_.height);
    const Size whole = (*shown_).intrinsic_size();
    const double left = client.x + (client.width - box_.width * scale) * 0.5 - box_.x * scale;
    const double top = client.y + (client.height - box_.height * scale) * 0.5 - box_.y * scale;
    const Rect destination{left, top, whole.width * scale, whole.height * scale};
    static_cast<void>((*shown_).paint(painter, destination, colours_));
}

bool SvgItem::shows_media_content() const noexcept {
    return shown_ != nullptr;
}

SemanticDescriptor SvgItem::semantic_descriptor() const {
    SemanticDescriptor result{};
    result.role = SemanticRole::image;
    result.name = accessible_name.read();
    result.description = accessible_description.read();
    result.exposed = shown_ != nullptr || !result.name.empty() || !result.description.empty();
    return result;
}

} // namespace gui_forms

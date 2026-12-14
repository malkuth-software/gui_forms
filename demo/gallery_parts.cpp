#include "gallery_parts.hpp"
#include "gui_forms/borrow/lifetimebound/lifetimebound.hpp"
#include "gui_forms/controls/label.hpp"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::gallery {
namespace {

constexpr Color accent = Color::rgba(38, 114, 185);
constexpr Color shadow = Color::rgba(148, 162, 175);
constexpr Color drop_wash = Color::rgba(216, 235, 249, 96);

bool same_rect(Rect left, Rect right) noexcept {
    const bool same = left.x == right.x && left.y == right.y && left.width == right.width &&
                      left.height == right.height;
    return same;
}

void request_bounds(const Control::Ptr& child, Rect bounds) {
    if (!same_rect((*child).requested_bounds(), bounds)) {
        (*child).set_requested_bounds(bounds);
    }
}

// Counts a drop's payload items by kind.
class DropDataCounter final {
public:
    DropDataCounter(std::size_t& files, std::size_t& text_items, std::size_t& binary_items) noexcept
        : files_(&files), text_items_(&text_items), binary_items_(&binary_items) {}

    void operator()(const DragFileListData& data) const noexcept { *files_ += data.paths_utf8.size(); }
    void operator()(const DragTextData&) const noexcept { ++*text_items_; }
    void operator()(const DragBinaryData&) const noexcept { ++*binary_items_; }

private:
    std::size_t* files_{};
    std::size_t* text_items_{};
    std::size_t* binary_items_{};
};

// The longest text a dropped row shows, in bytes, before "…".
constexpr std::size_t dropped_text_limit = 48U;

// `text` cut to at most `limit` bytes at a UTF-8 character boundary, with
// "…" when it was cut.
std::string shortened(std::string_view text, std::size_t limit) {
    if (text.size() <= limit) {
        return std::string(text);
    }
    std::size_t end = limit;
    while (end > 0U && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) {
        --end;
    }
    std::string result(text.substr(0U, end));
    result += "…";
    return result;
}

// The last part of a path, after its last '/' or '\\'.
std::string_view file_name(std::string_view path GUI_FORMS_LIFETIMEBOUND) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1U);
    return name.empty() ? path : name;
}

// The rows a drop adds: one for each file, text and data item.
class DroppedRowLabels final {
public:
    explicit DroppedRowLabels(std::vector<std::string>& labels) noexcept : labels_(&labels) {}

    void operator()(const DragFileListData& data) const {
        for (const std::string& path : data.paths_utf8) {
            (*labels_).push_back("File: " + shortened(file_name(path), dropped_text_limit));
        }
    }
    void operator()(const DragTextData& data) const {
        const std::string_view text(data.text_utf8);
        const std::string_view line = text.substr(0U, text.find_first_of("\r\n"));
        (*labels_).push_back(line.empty() ? std::string("Text: (no text on its first line)")
                                          : "Text: " + shortened(line, dropped_text_limit));
    }
    void operator()(const DragBinaryData& data) const {
        std::string label = "Data: " + shortened(data.media_type, dropped_text_limit) + " · ";
        label += std::to_string(data.bytes.size());
        label += data.bytes.size() == 1U ? " byte" : " bytes";
        (*labels_).push_back(std::move(label));
    }

private:
    std::vector<std::string>* labels_{};
};

} // namespace

// ---- LifecycleCard ------------------------------------------------------------

LifecycleCard::LifecycleCard(StableId stable_id) : UserControl(std::move(stable_id)) {
    initialized_ = initialization_completed().subscribe(
        Delegate<Dirty, bool>::bind<LifecycleCard, &LifecycleCard::on_initialization_completed>(*this));
    load_ = loaded().subscribe(Delegate<>::bind<LifecycleCard, &LifecycleCard::on_loaded>(*this));
}

void LifecycleCard::arrange(Rect final_bounds) {
    for (const Control::Ptr& child : children()) {
        if ((*child).stable_id().value() == "gallery.lifecycle-title") {
            request_bounds(child, {9.0, 2.0, 82.0, 20.0});
        } else if ((*child).stable_id().value() == "gallery.lifecycle-status") {
            request_bounds(child, {95.0, 2.0, std::max(0.0, final_bounds.width - 101.0), 20.0});
        }
    }
    UserControl::arrange(final_bounds);
}

void LifecycleCard::on_paint(Painter& painter, Rect local_damage) {
    // The plate is the card's face part, which the Gallery sheet's
    // `.lifecycle-card` rules give in each colour scheme (a literal plate
    // stayed light under the dark scheme's light ink); a theme with no such
    // rule paints none, and the group's face shows through.
    UserControl::on_paint(painter, local_damage);
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width, committed_arranged_bounds().height};
    painter.fill_rect({0.0, 0.0, 4.0, bounds.height}, accent);
    painter.stroke_rect({0.5, 0.5, std::max(0.0, bounds.width - 1.0), std::max(0.0, bounds.height - 1.0)}, shadow,
                        1.0);
}

void LifecycleCard::on_attached_to_window() {
    UserControl::on_attached_to_window();
    for (const Control::Ptr& child : children()) {
        if ((*child).stable_id().value() != "gallery.lifecycle-status") {
            continue;
        }
        const std::shared_ptr<Label> status = std::dynamic_pointer_cast<Label>(child);
        if (!status) {
            continue;
        }
        std::array<char, 96> value{};
        // snprintf terminates the text even when it cuts it; a cut label is harmless here.
        static_cast<void>(std::snprintf(value.data(), value.size(), "Load 1 · attach %" PRIu64 " · init %" PRIu64,
                                        static_cast<std::uint64_t>(attachment_count() + 1),
                                        static_cast<std::uint64_t>(initialization_batches_)));
        (*status).text = value.data();
    }
}

void LifecycleCard::on_initialization_completed(Dirty, bool) {
    ++initialization_batches_;
}

void LifecycleCard::on_loaded() {
    // Two nested initialization scopes complete as one batch.
    begin_init();
    invalidate(Dirty::paint);
    begin_init();
    invalidate(Dirty::semantics | Dirty::accessibility);
    end_init();
    end_init();
}

// ---- CollectionList -----------------------------------------------------------

CollectionList::CollectionList(StableId stable_id) : ListBox(std::move(stable_id)) {
    allow_drop = true;
}

void CollectionList::on_paint(Painter& painter, Rect local_damage) {
    ListBox::on_paint(painter, local_damage);
    if (!drag_hovered_) {
        return;
    }
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width, committed_arranged_bounds().height};
    painter.fill_rect({2.0, 2.0, std::max(0.0, bounds.width - 4.0), std::max(0.0, bounds.height - 4.0)}, drop_wash);
    painter.stroke_rect({1.5, 1.5, std::max(0.0, bounds.width - 3.0), std::max(0.0, bounds.height - 3.0)}, accent,
                        2.0);
}

void CollectionList::on_drag(DragEvent& event) {
    if (event.action == DragAction::leave) {
        drag_hovered_ = false;
        invalidate(Dirty::paint);
        event.handled = true;
        return;
    }
    drag_hovered_ = event.action != DragAction::drop;
    if (has_drag_effect(event.allowed_effects, DragEffect::copy)) {
        event.accepted_effect = DragEffect::copy;
    }
    invalidate(Dirty::paint);
    event.handled = true;
    if (event.action != DragAction::drop) {
        return;
    }
    std::size_t files = 0U;
    std::size_t text_items = 0U;
    std::size_t binary_items = 0U;
    std::vector<std::string> labels;
    for (const DragDataItem& item : event.items) {
        std::visit(DropDataCounter(files, text_items, binary_items), item);
        std::visit(DroppedRowLabels(labels), item);
    }
    add_dropped_rows(std::move(labels));
    std::array<char, 128> status{};
    // snprintf terminates the text even when it cuts it; a cut label is harmless here.
    static_cast<void>(std::snprintf(status.data(), status.size(), "Drop received · %zu file%s · %zu text · %zu data",
                                    files, files == 1U ? "" : "s", text_items, binary_items));
    const std::string summary(status.data());
    dropped_.emit(summary);
}

// Appends the rows after the authored ones, keeping at most
// max_dropped_rows dropped rows (the newest), and gives every row its
// stable ID again: an insertion returns a list to index-derived IDs.
void CollectionList::add_dropped_rows(std::vector<std::string> labels) {
    if (labels.empty()) {
        return;
    }
    if (labels.size() > max_dropped_rows) {
        labels.erase(labels.begin(), labels.end() - static_cast<std::ptrdiff_t>(max_dropped_rows));
    }
    const std::size_t authored = items.read().size() - dropped_ids_.size();
    const std::size_t room = max_dropped_rows - labels.size();
    if (dropped_ids_.size() > room) {
        const std::size_t oldest = dropped_ids_.size() - room;
        items.erase(authored, oldest);
        dropped_ids_.erase(dropped_ids_.begin(), dropped_ids_.begin() + static_cast<std::ptrdiff_t>(oldest));
    }
    std::vector<std::string> ids;
    ids.reserve(authored + dropped_ids_.size() + labels.size());
    for (std::size_t index = 0U; index < authored + dropped_ids_.size(); ++index) {
        ids.push_back(item_stable_id(index));
    }
    for (std::size_t added = 0U; added < labels.size(); ++added) {
        ++drop_serial_;
        dropped_ids_.push_back("gallery.collection.drop." + std::to_string(drop_serial_));
        ids.push_back(dropped_ids_.back());
    }
    items.append(std::move(labels));
    set_item_stable_ids(std::move(ids));
    show_last_row();
}

// Scrolls so the last row shows, from the arranged height (within the
// list's 2-pixel frame) and the row height.
void CollectionList::show_last_row() {
    const std::size_t count = items.read().size();
    const double row_height = item_height.read();
    if (count == 0U || row_height <= 0.0) {
        return;
    }
    const double inner = std::max(0.0, committed_arranged_bounds().height - 4.0);
    const std::size_t rows = std::max<std::size_t>(1U, static_cast<std::size_t>(inner / row_height));
    const std::size_t top = top_index.read();
    if (count - 1U < top + rows) {
        return;
    }
    top_index = count - rows;
}

void CollectionList::clear_dropped_rows() {
    if (dropped_ids_.empty()) {
        return;
    }
    const std::size_t authored = items.read().size() - dropped_ids_.size();
    items.erase(authored, dropped_ids_.size());
    dropped_ids_.clear();
}

} // namespace gui_forms::gallery

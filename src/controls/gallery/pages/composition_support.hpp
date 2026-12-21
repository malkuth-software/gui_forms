#pragma once

#include "gui_forms/controls/button.hpp"
#include "gui_forms/controls/list_view.hpp"
#include "gui_forms/resources/stock_icons/stock_icons.hpp"

#include <cstddef>

namespace gui_forms::gallery::pages {

// While a page copies a saved record into several fields, a field's
// notification must not write a partially displayed record back.
class DisplayRecord final {
public:
    explicit DisplayRecord(bool& active) noexcept : active_(active), previous_(active) { active_ = true; }
    ~DisplayRecord() { active_ = previous_; }
    DisplayRecord(const DisplayRecord&) = delete;
    DisplayRecord& operator=(const DisplayRecord&) = delete;
    DisplayRecord(DisplayRecord&&) = delete;
    DisplayRecord& operator=(DisplayRecord&&) = delete;

private:
    bool& active_;
    bool previous_{};
};

// The location bar and its adjacent arrows share the same square grid.
inline void set_location_arrow(Button& button, bool forward) {
    const char* const name = forward ? "chevron-right" : "chevron-left";
    const StockIcon icon{.name = name, .style = StockIconStyle::solid, .size = StockIconSize::grid_20};
    button.content_padding = Insets{4.0, 4.0, 4.0, 4.0};
    button.image = stock_icon_image(icon);
}

// Both lists are single-choice. Centre the keyboard position and
// selection on the same record after filtering or moving an item.
inline void select_record(ListView& list, std::size_t index) {
    if (index >= list.item_count()) {
        return;
    }
    list.set_focused_index(stxlib::Optional<std::size_t>::of(index));
    list.set_selected(index, true);
    list.ensure_visible(index);
}

} // namespace gui_forms::gallery::pages

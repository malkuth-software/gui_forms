#pragma once

#include "gui_forms/control.hpp"

namespace gui_forms {

class ErrorLayer final : public Control {
public:
    explicit ErrorLayer(StableId stable_id);
    [[nodiscard]] bool hit_test_local(Point point) const override;
    // Over the whole client at each layout (client_spanning_bounds).
    void arrange(Rect final_bounds) override;
};

} // namespace gui_forms

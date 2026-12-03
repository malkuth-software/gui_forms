#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstdint>
#include <string>

namespace gui_forms {

// A request for help (F1, a help button, Window::request_help), raised by a
// control and its window (Control::on_help_requested, help_requested) and
// handled by HelpProvider or the program (help_provider.hpp).
enum class HelpNavigator : std::uint8_t {
    topic,
    table_of_contents,
    index,
    find,
    associate_index,
    keyword_index,
};

struct GUI_FORMS_API HelpRequestEvent final {
    std::string target_stable_id;
    Point position{};
    std::string help_namespace;
    std::string help_string;
    std::string keyword;
    HelpNavigator navigator{HelpNavigator::topic};
    bool keyboard_initiated{};
    bool handled{};
};

} // namespace gui_forms

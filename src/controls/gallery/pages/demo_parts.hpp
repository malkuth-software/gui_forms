#pragma once

#include "pages.hpp"
#include "gui_forms/controls/label.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

// The page part shared by the Gallery pages written without a form document
// (hit-areas, lcd-panes, chart-marks and the graphics exhibits).
namespace gui_forms::gallery::pages {

// The heading and lead line every page body starts with, as the form pages
// write them (demo/pages/*.form): the heading at 24,18 and the lead under it.
inline void add_page_heading(Surface& body, std::string_view stem, std::string title, std::string lead) {
    const std::string heading_id = std::string("gallery.") + std::string(stem) + ".heading";
    const std::shared_ptr<Label> heading = label(heading_id, std::move(title), 18.0, 700, "heading");
    static_cast<void>((*heading).add_class("page-title"));
    body.add_at(heading, {24.0, 18.0, 620.0, 34.0});
    const std::string lead_id = std::string("gallery.") + std::string(stem) + ".lead";
    const std::shared_ptr<Label> line = label(lead_id, std::move(lead), 12.0, 400, "muted");
    static_cast<void>((*line).add_class("body"));
    body.add_at(line, {26.0, 52.0, 940.0, 24.0});
}

} // namespace gui_forms::gallery::pages

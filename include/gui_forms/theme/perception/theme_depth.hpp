#pragma once

#include "gui_forms/engine/theme_rules/theme_rules.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/theme/types/control_visual_types.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gui_forms {

class Theme;

// Perceptual depth read from a compiled theme (owner, 2026-11-29; the
// theme perception study's DESIGN.md, rulings 3 to 5 accepted as
// proposed): each family's layer, each layer's ground and ink as the theme
// resolves them, and the theme's `@relations` measured against them, in
// light and, where the theme has one, dark. The package compiler checks the
// relations when a theme compiles (a broken `contrast` relation refuses it,
// E420; any other is a W406 warning); `gui_forms_theme_check --depth`
// prints the report and the Gallery's depth page draws it.
//
// Read when a theme is compiled or a report is asked for, never per frame.

// The layer a family sits on: the sheet's `layer:` where it writes one,
// else the default (window: back; panel: surface; card, editor, button,
// choice, command-button, notice: raised; menu-item, tool-tip: overlay;
// accent-button, selection, progress, link, visited-link, badge: accent).
[[nodiscard]] GUI_FORMS_API SheetDepthLayer default_family_depth_layer(ControlVisualRole family) noexcept;
[[nodiscard]] GUI_FORMS_API SheetDepthLayer family_depth_layer(const Theme& theme, ControlVisualRole family) noexcept;

// One ground layer in one scheme: its representative family (the first
// family on the layer, in ControlVisualRole order), the colour its resting
// face makes over the layers behind it (back over white paper, surface
// over back, the rest over surface), its ink, the face's perceived
// lightness (Y^0.55), the step from the layer behind it, the face's OKLab
// chroma (atmospheric order: greyer further back), and the ink's
// contrast. `sampled` is false when the face cannot be sampled (an image,
// a pattern or a finish) or no family sits on the layer.
struct GUI_FORMS_API ThemeDepthLayerRow final {
    SheetDepthLayer layer{SheetDepthLayer::back};
    bool dark{};
    ControlVisualRole family{ControlVisualRole::window};
    Color ground{};
    Color ink{};
    double lightness{};
    double step{};
    double chroma{};
    double contrast{};
    bool sampled{};
};

// One relation measured in one scheme on one subject (a pair of layers, a
// family's pair of states, a family's text). `measured` holds the measure
// (a lightness step, a contrast ratio or an OKLab distance) and `minimum`
// and `maximum` its bounds; `known` is false when the subject could not be
// sampled, and the row then passes.
struct GUI_FORMS_API ThemeRelationRow final {
    std::string rule{};
    RelationForm form{RelationForm::contrast};
    bool dark{};
    std::string subject{};
    double measured{};
    double minimum{};
    double maximum{};
    bool known{true};
    bool passed{true};
    std::uint32_t source_offset{};
};

// What read_theme_depth found.
struct GUI_FORMS_API ThemeDepthReading final {
    bool has_dark{};
    std::vector<ThemeDepthLayerRow> layers{};
    std::vector<ThemeRelationRow> relations{};
    // The families the sheet placed on a layer itself, the roles it tagged
    // (`layer()`), and its reserved colours, as the sheet declared them.
    std::vector<SheetLayerTag> family_layers{};
    std::vector<SheetLayerTag> role_layers{};
    std::vector<SheetReservedColour> reserved{};
};

// Reads `theme`'s depth into `reading` (cleared first; caller storage,
// reused from theme to theme).
GUI_FORMS_API void read_theme_depth(const Theme& theme, ThemeDepthReading& reading);

// The reading as text: per scheme a table of the layers, then every
// relation row with its measure, bounds and verdict, then the sheet's tags
// and reserved colours (each with the theme's nearest layer ground).
[[nodiscard]] GUI_FORMS_API std::string theme_depth_report(const ThemeDepthReading& reading);

// The name a sheet writes for a layer.
[[nodiscard]] GUI_FORMS_API std::string_view sheet_depth_layer_name(SheetDepthLayer layer) noexcept;

} // namespace gui_forms

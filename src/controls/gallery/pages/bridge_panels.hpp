#pragma once

// The pieces the four bridge panels share (avionics-panel, naval-panel,
// radio-panel and engine-room-panel): the Lodestar theme on the panel, the
// readouts' number texts, the lamp states the composites declare, and the
// ARINC 661 half each panel imports from its definition file.

#include "gui_forms/a661.hpp"
#include "gui_forms/composites/composite_control/composite_control.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/forms/form_documents/form_documents.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace gui_forms::gallery::pages {

// Sets the Lodestar theme package's sheet (demo/themes/lodestar) as the
// theme sheet of `panel` (Control::set_theme_sheet): it compiles into the
// window's resources when the panel is attached, and the panel's subtree
// draws in it, in the window's colour scheme.
void set_lodestar_theme(Control& panel);

// `value` with `decimals` digits after the point ("8.4"), then `suffix`.
[[nodiscard]] std::string fixed_text(double value, std::size_t decimals, std::string_view suffix);

// The four lamp states the composites' lamp properties declare (off, on,
// error, fault), in their declared order, as IndicatorLamp's.
enum class BridgeLamp : std::uint8_t { off, on, error, fault };

// Writes the lamp property `property` (its registered name, as
// `lamp_state`) of `composite`; nothing when the composite has no such
// enumeration property.
void write_lamp(CompositeControl& composite, std::string_view property, BridgeLamp lamp);

// The ARINC 661 half of a bridge panel: its definition file (DF) read and
// translated by gui_forms.a661 in the flow layout as a control tree,
// mounted on the page, and addressed by a display the page answers as the
// user application would. The loaded tree is declared before the display,
// which ends first.
struct ImportedA661 final {
    FormDocumentControls loaded{};
    std::unique_ptr<a661::Display> display{};
};

// Imports `definition` (a DF in the J661 XML form) and appends its display
// panel (a661.ua<A>.display) to `host`. A refused definition or load
// appends a label naming the first refusal instead and leaves the display
// null: the page shows why, nothing is hidden.
[[nodiscard]] ImportedA661 import_a661(std::string_view definition, Control& host);

[[nodiscard]] a661::Address a661_address(std::uint16_t application, std::uint16_t layer, std::uint16_t widget);

// The event as a panel's event line shows it:
// "A661_EVT_SELECTION a661.ua1.layer1.w20".
[[nodiscard]] std::string a661_event_text(const a661::WidgetEvent& event);

// Sets `parameter` of the widget at `address` through `display`, as the
// panel's user application; whether it applied. A DF and its page are
// written together, so a refusal is a defect the panel tests find.
bool set_a661_parameter(a661::Display& display, const a661::Address& address, std::string_view parameter,
                        const a661::ParameterValue& value);

} // namespace gui_forms::gallery::pages

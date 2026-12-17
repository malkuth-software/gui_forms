#pragma once

// GUI.Forms A661 widget map: every ARINC 661 widget type of the J661 data
// (Supplements 2 to 7, 84 types), its type code, the supplements that have
// it, and what it becomes in GUI.Forms.
//
// The type codes are ARINC 661's, as J661's arincWidgets.xml publishes them
// (its notice: docs/_static/j661-notice.txt). Supplement 9 adds types the
// data does not hold (GpVertexBuffer, GpVertexRender and others); they are
// added here as their definitions become available, and a DF naming one is
// refused as unknown until then.
//
// No GUI.Forms control knows any of these types: the map names the stock
// control or composition each becomes, and translate_definition
// (translation.hpp) writes it.

#include <cstdint>
#include <span>
#include <string_view>

namespace gui_forms::a661 {

// What a widget type becomes.
enum class WidgetStatus : std::uint8_t {
    // A stock GUI.Forms control, written by translate_definition.
    translated,
    // A composition of stock controls, or a stock control with geometry the
    // form must declare: not translated yet, refused.
    composite,
    // Needs a GUI.Forms control or painter that does not exist (transformed
    // containers, ARINC 661 graphics primitives and symbols): refused.
    new_control,
    // No visual of its own (connectors, data scaling, focus links,
    // watchdogs, animations, external sources): an in-process service of
    // the display, not a control. Refused by the form translation.
    service,
    // Map widgets and their items: refused until a map control exists.
    map,
};

[[nodiscard]] std::string_view widget_status_name(WidgetStatus status) noexcept;

// One widget type. first_supplement is 0 when every supplement of the data
// has it, last_supplement 0 when no later supplement of the data drops it.
// basis is the GUI.Forms type (registered name) it becomes or is built on;
// note says what a composite or new control needs, empty for a translated
// type.
struct WidgetType final {
    std::string_view name;
    std::uint16_t code{};
    std::uint8_t first_supplement{};
    std::uint8_t last_supplement{};
    bool container{};
    WidgetStatus status{WidgetStatus::composite};
    std::string_view basis;
    std::string_view note;
};

// Every type, in the data's order. Static storage.
[[nodiscard]] std::span<const WidgetType> widget_types() noexcept;

// The type named `name` (`A661_PUSH_BUTTON`), or null. Static storage.
[[nodiscard]] const WidgetType* find_widget_type(std::string_view name) noexcept;

// The ARINC 661 events a widget of `type` raises (`A661_EVT_SELECTION` and
// the rest), as the J661 data lists them, in its order; empty for a type
// that raises none and for a name not in the map. The contract an imported
// widget is held to: the translation routes each of them for a translated
// type (translation.hpp, AddressEntry::events). Static storage.
// lifetimebound: none, the result is static storage, not a piece of the type name
[[nodiscard]] std::span<const std::string_view> widget_events(std::string_view type) noexcept;

// Whether `supplement` has `type`.
[[nodiscard]] bool widget_type_in_supplement(const WidgetType& type, std::uint8_t supplement) noexcept;

} // namespace gui_forms::a661

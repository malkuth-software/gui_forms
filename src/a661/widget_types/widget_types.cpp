// The widget map (widget_types.hpp): the J661 data's 84 widget types, in its
// order, with what each becomes in GUI.Forms. Codes and supplement ranges
// are the data's; the status, basis and note are GUI.Forms'.

#include "gui_forms/a661/widget_types/widget_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace gui_forms::a661 {

namespace {

constexpr WidgetStatus translated = WidgetStatus::translated;
constexpr WidgetStatus composite = WidgetStatus::composite;
constexpr WidgetStatus new_control = WidgetStatus::new_control;
constexpr WidgetStatus service = WidgetStatus::service;
constexpr WidgetStatus map = WidgetStatus::map;

// name, code, first and last supplement, container, status, basis, note.
constexpr std::array<WidgetType, 84> types{{
    {"A661_PANEL", 0xA1F0U, 0U, 0U, true, translated, "panel", ""},
    {"A661_TABBED_PANEL_GROUP", 0xA330U, 0U, 0U, true, composite, "tab_control",
     "its pages' inset is ARINC 661 geometry: the form must declare the strip extent"},
    {"A661_TABBED_PANEL", 0xA320U, 0U, 0U, true, composite, "tab_page", "with its group"},
    {"A661_BASIC_CONTAINER", 0xA020U, 0U, 0U, true, translated, "panel", ""},
    {"A661_SIZE_TO_FIT_CONTAINER", 0xA4A0U, 3U, 0U, true, composite, "flex_panel",
     "size from the visible children: a flex panel with ARINC 661 spacing"},
    {"A661_SHUFFLE_TO_FIT_CONTAINER", 0xA4B0U, 3U, 0U, true, composite, "flex_panel",
     "packs the visible children: a flex panel with ARINC 661 spacing"},
    {"A661_BLINKING_CONTAINER", 0xA030U, 0U, 0U, true, composite, "panel",
     "blinks on the window's clock (AnimationTimer)"},
    {"A661_MASK_CONTAINER", 0xA1C0U, 0U, 0U, true, composite, "panel", "clips paint and input to a mask"},
    {"A661_TRANSLATION_CONTAINER", 0xA360U, 0U, 0U, true, new_control, "panel",
     "a container that offsets its children's paint and input"},
    {"A661_ROTATION_CONTAINER", 0xA2D0U, 0U, 0U, true, new_control, "panel",
     "a container that rotates its children's paint and input"},
    {"A661_MUTUALLY_EXCLUSIVE_CONTAINER", 0xA400U, 0U, 0U, true, composite, "panel",
     "shows one child, VisibleChild, at a time"},
    {"A661_SCROLL_PANEL", 0xA300U, 0U, 0U, true, composite, "scrollable_control",
     "a sheet larger than its frame, with ARINC 661 frame positions"},
    {"A661_MENU_BAR", 0xA1D0U, 0U, 0U, true, composite, "menu_strip", "buttons placed by ButtonPos and ButtonSize"},
    {"A661_POP_UP_PANEL", 0xA290U, 0U, 0U, true, composite, "popup_container_box", "opened by its button"},
    {"A661_POP_UP_MENU", 0xA270U, 0U, 0U, false, composite, "context_menu", "entries from an entry array"},
    {"A661_POP_UP_MENU_BUTTON", 0xA280U, 0U, 0U, false, composite, "drop_down_button", "opens a pop-up menu"},
    {"A661_POP_UP_PANEL_BUTTON", 0xA4E0U, 4U, 0U, true, composite, "drop_down_button", "opens a pop-up panel"},
    {"A661_COMBO_BOX", 0xA070U, 0U, 0U, false, translated, "combo_box", ""},
    {"A661_COMBO_BOX_EDIT", 0xA0E0U, 0U, 0U, false, composite, "combo_box",
     "an editable combo box with ARINC 661 confirm and abort events"},
    {"A661_SCROLL_LIST", 0xA2F0U, 0U, 0U, false, translated, "list_box", ""},
    {"A661_PUSH_BUTTON", 0xA2A0U, 0U, 0U, false, translated, "button", ""},
    {"A661_PICTURE_PUSH_BUTTON", 0xA240U, 0U, 0U, false, translated, "button", ""},
    {"A661_RADIO_BOX", 0xA2B0U, 0U, 0U, true, composite, "panel", "its toggle buttons as one radio group"},
    {"A661_CHECK_BUTTON", 0xA050U, 0U, 0U, false, translated, "check_box", ""},
    {"A661_TOGGLE_BUTTON", 0xA340U, 0U, 0U, false, translated, "check_box", ""},
    {"A661_PICTURE_TOGGLE_BUTTON", 0xA250U, 0U, 0U, false, composite, "check_box",
     "a picture and an alternate picture per state"},
    {"A661_SLIDER", 0xA440U, 0U, 0U, false, translated, "track_bar", ""},
    {"A661_EDIT_BOX_TEXT", 0xA0D0U, 0U, 0U, false, translated, "text_box", ""},
    {"A661_EDIT_BOX_MASKED", 0xA0A0U, 0U, 0U, false, composite, "masked_text_box",
     "AlphaMask and NumericMask written as a GUI.Forms mask"},
    {"A661_EDIT_BOX_MULTILINE", 0xA0B0U, 0U, 0U, false, composite, "text_box", "a multi-line box with ARINC 661 lines"},
    {"A661_EDIT_BOX_NUMERIC", 0xA0C0U, 0U, 0U, false, translated, "numeric_up_down", ""},
    {"A661_EDIT_BOX_NUMERIC_BCD", 0xA0C2U, 3U, 0U, false, new_control, "text_box",
     "packed decimal digits: an edit box of its own"},
    {"A661_ACTIVE_AREA", 0xA010U, 0U, 0U, false, translated, "panel", ""},
    {"A661_CURSOR_POS_OVERLAY", 0xA090U, 0U, 0U, false, composite, "panel", "reports the cursor position over it"},
    {"A661_CURSOR_OVER", 0xA480U, 3U, 0U, false, composite, "panel", "reports cursor entry and exit"},
    {"A661_SYMBOL", 0xA310U, 0U, 0U, false, new_control, "drawing_surface",
     "the ARINC 661 symbol table, painted by a symbol control"},
    {"A661_SYMBOL_ANIMATED", 0xA450U, 0U, 0U, false, new_control, "drawing_surface",
     "a symbol that animates on the window's clock"},
    {"A661_GP_LINE", 0xA120U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control (line styles, halo, fill index)"},
    {"A661_GP_LINE_POLAR", 0xA130U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_GP_TRIANGLE", 0xA150U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_GP_ARC_CIRCLE", 0xA0F0U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_GP_CROWN", 0xA110U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_GP_ARC_ELLIPSE", 0xA100U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_GP_RECTANGLE", 0xA140U, 0U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_LABEL", 0xA160U, 0U, 0U, false, translated, "label", ""},
    {"A661_LABEL_COMPLEX", 0xA170U, 0U, 0U, false, composite, "text_block", "styled runs within one label"},
    {"A661_PICTURE", 0xA200U, 0U, 0U, false, translated, "picture_box", ""},
    {"A661_PICTURE_ANIMATED", 0xA210U, 0U, 0U, false, composite, "picture_box",
     "frames advanced on the window's clock"},
    {"A661_CONNECTOR", 0xA080U, 0U, 0U, false, service, "", "routes a layer of another application into this one"},
    {"A661_DATA_CONNECTOR", 0xA088U, 6U, 0U, false, service, "", "routes data between applications"},
    {"A661_FOCUS_LINK", 0xA490U, 3U, 0U, false, service, "", "a focus edge across layers"},
    {"A661_BUFFER_FORMAT", 0xA040U, 0U, 0U, false, service, "", "a parameter buffer's layout"},
    {"A661_WATCHDOG_CONTAINER", 0xA460U, 0U, 0U, true, service, "panel", "a missed-update watchdog on the window's clock"},
    {"A661_MAPHORZ", 0xA1B0U, 0U, 0U, true, map, "", "a horizontal map"},
    {"A661_MAPHORZ_SOURCE", 0xA1A0U, 0U, 0U, true, map, "", "a horizontal map's source"},
    {"A661_MAPHORZ_ITEMLIST", 0xA180U, 0U, 0U, false, map, "", "a horizontal map's items"},
    {"A661_MAP_LEGACY", 0xA190U, 2U, 4U, false, map, "", "Supplements 2 to 4 only"},
    {"A661_MAPVERT", 0xA1B2U, 0U, 0U, true, map, "", "a vertical map"},
    {"A661_MAPVERT_SOURCE", 0xA1B4U, 0U, 0U, true, map, "", "a vertical map's source"},
    {"A661_MAPVERT_ITEMLIST", 0xA1B3U, 0U, 0U, false, map, "", "a vertical map's items"},
    {"A661_MAP_GRID", 0xA178U, 0U, 0U, false, map, "", "a map grid"},
    {"A661_NUMERIC_READOUT", 0xA406U, 5U, 0U, false, composite, "label", "a formatted value with a legend"},
    {"A661_GP_POLYLINE", 0xA138U, 5U, 0U, false, new_control, "drawing_surface",
     "an ARINC 661 graphics primitive control"},
    {"A661_BROADCAST_RECEIVER", 0xA032U, 5U, 0U, false, service, "", "receives broadcast data"},
    {"A661_DATA_SCALING_LONG", 0xA2D8U, 5U, 0U, false, service, "", "scales a long value"},
    {"A661_DATA_SCALING_ULONG", 0xA2D9U, 5U, 0U, false, service, "", "scales an unsigned long value"},
    {"A661_DATA_SCALING_FR180", 0xA2E0U, 5U, 0U, false, service, "", "scales an angle"},
    {"A661_MAPHORZ_PANEL", 0xA189U, 5U, 0U, true, map, "", "a panel in horizontal map coordinates"},
    {"A661_MAPHORZ_CONTAINER", 0xA1B8U, 5U, 0U, true, map, "", "a container in horizontal map coordinates"},
    {"A661_NO_SERVICE_MONITOR", 0xA4F0U, 0U, 0U, true, service, "panel", "shows its children when service stops"},
    {"A661_EXTERNAL_SOURCE", 0xA188U, 0U, 0U, false, service, "live_surface", "an external producer's image"},
    {"A661_MULTI_STATE_BUTTON", 0xA348U, 6U, 0U, false, composite, "button", "cycles through a state per legend"},
    {"A661_GESTURE_AREA", 0xA1E0U, 6U, 0U, false, service, "panel", "gesture events from the window's gestures"},
    {"A661_KEYBOARD_AREA", 0xA1E1U, 6U, 0U, false, service, "panel", "key events while it has focus"},
    {"A661_SCROLL_WHEEL_AREA", 0xA1E2U, 6U, 0U, false, composite, "panel", "wheel increments as events"},
    {"A661_ANIMATION_GROUP", 0xA1E3U, 6U, 0U, true, service, "", "animations on the window's clock"},
    {"A661_ANIMATION_ONPARAM", 0xA1E4U, 6U, 0U, false, service, "", "an animation of one parameter"},
    {"A661_ANIMATION_ROTATION", 0xA1E5U, 6U, 0U, false, service, "", "an animated rotation"},
    {"A661_ANIMATION_SCALE", 0xA1E6U, 6U, 0U, false, service, "", "an animated scale"},
    {"A661_ANIMATION_TRANSLATION", 0xA1E7U, 6U, 0U, false, service, "", "an animated translation"},
    {"A661_MAPVERT_PANEL", 0xA1B6U, 6U, 0U, true, map, "", "a panel in vertical map coordinates"},
    {"A661_MAPVERT_CONTAINER", 0xA1B5U, 6U, 0U, true, map, "", "a container in vertical map coordinates"},
    {"A661_MAPHORZ_VERTEXBUFFER", 0xA1A9U, 6U, 0U, false, map, "", "a horizontal map's vertices"},
    {"A661_MAP_BOUNDARY", 0xA1BAU, 6U, 0U, true, map, "", "a map boundary"},
}};

} // namespace

std::string_view widget_status_name(const WidgetStatus status) noexcept {
    switch (status) {
    case WidgetStatus::translated:
        return "translated";
    case WidgetStatus::composite:
        return "composite";
    case WidgetStatus::new_control:
        return "new_control";
    case WidgetStatus::service:
        return "service";
    case WidgetStatus::map:
        return "map";
    }
    return std::string_view{};
}

std::span<const WidgetType> widget_types() noexcept {
    const std::span<const WidgetType> all(types.data(), types.size());
    return all;
}

const WidgetType* find_widget_type(const std::string_view name) noexcept {
    for (const WidgetType& type : types) {
        if (type.name == name) {
            return &type;
        }
    }
    return nullptr;
}

bool widget_type_in_supplement(const WidgetType& type, const std::uint8_t supplement) noexcept {
    const bool from = type.first_supplement == 0U || supplement >= type.first_supplement;
    const bool until = type.last_supplement == 0U || supplement <= type.last_supplement;
    const bool held = from && until;
    return held;
}

} // namespace gui_forms::a661

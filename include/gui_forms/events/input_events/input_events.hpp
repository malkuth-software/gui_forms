#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace gui_forms {

// Where a routed event stands on its route: preview runs from the window
// down to the target before it (Windows Forms' PreviewKeyDown, WPF's
// tunneling events), target at the control the event is for, bubble from its
// parent up. A handler that sets `handled` ends the route.
enum class EventPhase : std::uint8_t {
    preview,
    target,
    bubble,
};

enum class PointerAction : std::uint8_t {
    move,
    down,
    up,
    wheel,
    enter,
    leave,
};

enum class PointerButton : std::uint8_t {
    none,
    primary,
    secondary,
    middle,
};

// What a wheel event's delta counts. A detented wheel reports lines (one
// per notch, or a fraction of one where the host accelerates), which a
// scrolling control turns into its own step; a precise device (a trackpad,
// a smooth-scrolling mouse) reports logical pixels, which it scrolls
// exactly, fractions included.
enum class WheelDeltaUnit : std::uint8_t {
    lines,
    pixels,
};

// Where a wheel event stands in a precise device's scroll gesture, for a
// host that reports it (macOS: the scroll event's phase and momentum phase); none for a
// detented wheel or a host that reports no gestures. A gesture is the
// fingers' contact (began, changed..., then ended, or cancelled) followed,
// when the fingers leave moving, by the system's momentum (momentum...,
// then momentum_ended). The window keeps every event of one gesture, its
// momentum included, on the control the gesture began over (scroll
// latching), so momentum that carries the pointer over a nested scrolling
// control does not start scrolling it.
enum class WheelPhase : std::uint8_t {
    none,
    began,
    changed,
    ended,
    cancelled,
    momentum,
    momentum_ended,
};

enum class KeyAction : std::uint8_t {
    down,
    up,
};

enum class Modifier : std::uint8_t {
    none = 0,
    shift = 1U << 0U,
    control = 1U << 1U,
    alt = 1U << 2U,
    meta = 1U << 3U,
};

[[nodiscard]] constexpr Modifier operator|(Modifier left, Modifier right) noexcept {
    return static_cast<Modifier>(static_cast<std::uint8_t>(left) |
                                 static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr Modifier operator&(Modifier left, Modifier right) noexcept {
    return static_cast<Modifier>(static_cast<std::uint8_t>(left) &
                                 static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr bool has_modifier(Modifier modifiers,
                                          Modifier requested) noexcept {
    return (modifiers & requested) == requested;
}

// What a pointer event came from, read from its pointer_id
// (pointer_source): a mouse (pointer 1, a touchpad, or a program driving
// the window), or a touch screen's finger or a pen, each contact its own
// pointer for as long as it touches (src/host/touch/
// touch_contact_rules.hpp; every host that reads touch contacts gives them
// these identities).
enum class PointerSource : std::uint8_t {
    mouse,
    touch,
    pen,
};

// A touch or pen contact's pointer_id: the platform's contact identity in
// the low 30 bits, contact_pointer_bit set, and pen_pointer_bit set for a
// pen. Every other identity (the mouse's 1 included) has
// contact_pointer_bit clear.
inline constexpr std::uint32_t contact_pointer_bit = 0x8000'0000U;
inline constexpr std::uint32_t pen_pointer_bit = 0x4000'0000U;
inline constexpr std::uint32_t contact_identity_mask = 0x3FFF'FFFFU;

[[nodiscard]] constexpr std::uint32_t contact_pointer_id(std::uint32_t contact_identity, bool pen) noexcept {
    const std::uint32_t kind = pen ? contact_pointer_bit | pen_pointer_bit : contact_pointer_bit;
    return (contact_identity & contact_identity_mask) | kind;
}

[[nodiscard]] constexpr PointerSource pointer_source(std::uint32_t pointer_id) noexcept {
    if ((pointer_id & contact_pointer_bit) == 0U) {
        return PointerSource::mouse;
    }
    return (pointer_id & pen_pointer_bit) != 0U ? PointerSource::pen : PointerSource::touch;
}

// What a touch-screen finger may become over a control (CSS touch-action,
// in GUI.Forms' retained form; Control::set_touch_action). A flag set:
//   automatic: the control declares nothing of its own and inherits what
//     its ancestors allow (the default);
//   none: a declaration that allows nothing: a finger drags as a mouse
//     does, and a second finger is ignored, so the control receives each
//     contact as its own pointer (a drawing surface, a text box's
//     selection);
//   pan_x, pan_y: a one-finger drag on that axis scrolls the nearest
//     ancestor that pans it (Control::touch_declaration) rather than
//     pressing and dragging;
//   pinch_zoom: two fingers pinch and turn (a magnify gesture) and pan
//     together.
// The window settles the set once, when the first contact goes down
// (SurfaceRoot::settle_touch_action): it intersects every declaration from
// the control under the contact to the root, as a browser does, and the
// touch rules read the result for the rest of that contact. Nothing is
// negotiated per event and no handler is asked.
enum class TouchAction : std::uint8_t {
    automatic = 0,
    none = 1U << 0U,
    pan_x = 1U << 1U,
    pan_y = 1U << 2U,
    pinch_zoom = 1U << 3U,
};
[[nodiscard]] constexpr TouchAction operator|(TouchAction left, TouchAction right) noexcept {
    return static_cast<TouchAction>(static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
}
[[nodiscard]] constexpr TouchAction operator&(TouchAction left, TouchAction right) noexcept {
    return static_cast<TouchAction>(static_cast<std::uint8_t>(left) & static_cast<std::uint8_t>(right));
}
// Whether `actions` holds every flag of `requested` (automatic holds
// nothing).
[[nodiscard]] constexpr bool has_touch_action(TouchAction actions, TouchAction requested) noexcept {
    const bool held = requested != TouchAction::automatic && (actions & requested) == requested;
    return held;
}
// The flags a declaration can allow: both pans and the pinch.
inline constexpr TouchAction touch_action_all = TouchAction::pan_x | TouchAction::pan_y | TouchAction::pinch_zoom;
// The pan flags of `actions`.
[[nodiscard]] constexpr TouchAction touch_pan_axes(TouchAction actions) noexcept {
    const TouchAction pans = actions & (TouchAction::pan_x | TouchAction::pan_y);
    return pans;
}

// What one control says of a touch contact landing on it at a window
// position (Control::touch_declaration), read once at the settle:
//   allows: its declared TouchAction (automatic to inherit), which the
//     window intersects with every other on the path to the root;
//   pans: the axes the control itself scrolls when a finger pans it (a
//     scrolling control's axes that can move now; automatic for a control
//     that scrolls nothing). The nearest such control on the path is the
//     pan's target;
//   pan_position: where its scrolling stands on those axes (its scroll
//     offset), which a fling reads to stop at the content's edge;
//   snap_travel: the wheel-signed travel (positive toward the start, as
//     wheel deltas are) that would bring its scrolling to rest on a snap
//     point under its scroll_snap (ScrollSnap), zero when it stands on one
//     or does not snap. The window reads it when any precise scroll (a
//     touchpad's, a smooth mouse's, a pan's or a fling's) comes to rest,
//     not only for touch, and glides that far.
struct GUI_FORMS_API TouchDeclaration final {
    TouchAction allows{TouchAction::automatic};
    TouchAction pans{TouchAction::automatic};
    Point pan_position{};
    Point snap_travel{};
};

// One pointer event as a host hands it to a window (SurfaceRoot::
// dispatch_pointer): a mouse, touch or pen action at a place in the window.
// Controls see it as MouseEventArgs, relative to themselves.
struct GUI_FORMS_API PointerEvent {
    // What happened: a move, a press or release, a wheel turn, or the pointer
    // entering or leaving the window.
    PointerAction action{PointerAction::move};
    // The button a press or release is for; none for the other actions.
    PointerButton button{PointerButton::none};
    // Where the pointer is, in the window's logical coordinates.
    Point position{};
    // A wheel event's movement on each axis, in wheel_unit; zero otherwise.
    Point wheel_delta{};
    // The modifier keys held when the host took the event.
    Modifier modifiers{Modifier::none};
    // Which pointer: 1 for the mouse, a contact_pointer_id for a touch or
    // pen contact (pointer_source reads it).
    std::uint32_t pointer_id{};
    // The event's place on its route.
    EventPhase phase{EventPhase::target};
    // Set by a handler that consumed the event; routing stops there.
    bool handled{};
    // Host-normalized click cardinality. Move/wheel events report zero or one;
    // a second native press in the platform double-click sequence reports two.
    std::uint32_t click_count{1U};
    // The unit of wheel_delta (a wheel event's only): lines (notches, or
    // fractions where the host accelerates a detented wheel) or logical
    // pixels from a precise device, fractions kept.
    WheelDeltaUnit wheel_unit{WheelDeltaUnit::lines};
    // The event's place in a scroll gesture (a wheel event's only).
    WheelPhase wheel_phase{WheelPhase::none};
    // When the host took the event: nanoseconds of FrameClock
    // (std::chrono::steady_clock), the clock every host and the window's
    // scheduler use, monotonic, comparable between events and windows of
    // one process. The host converts its own event time into it
    // (HostEventClock); an event handed in with zero is stamped with the
    // time the window dispatches it. Velocity and flings measure between
    // these, never by when a handler runs.
    std::uint64_t timestamp_nanoseconds{};
};

// One key press or release as a host hands it to a window
// (SurfaceRoot::dispatch_key), routed to the focused control. Text typed
// arrives separately as TextInputEvent.
struct GUI_FORMS_API KeyEvent {
    // Down or up.
    KeyAction action{KeyAction::down};
    // The key's place on the keyboard as a USB HID usage ID (PhysicalKey),
    // the same whatever the keyboard layout.
    std::uint32_t physical_key{};
    // The modifier keys held with it.
    Modifier modifiers{Modifier::none};
    // The event's place on its route.
    EventPhase phase{EventPhase::target};
    // Whether this down is the host's auto-repeat of a held key.
    bool repeat{};
    // Set by a handler that consumed the key; routing stops there.
    bool handled{};
    // The host's own hardware code for the key, carried to KeyEventArgs
    // for applications that want it: a Windows scan code (0xE000 added for
    // an extended key), an X11 keycode, an AppKit keyCode; zero when the
    // host gives none. Portable behavior reads physical_key only.
    std::uint32_t scan_code{};
};

// USB HID usage IDs are the normalized physical-key vocabulary at the host
// boundary. Text remains a separate TextInputEvent.
struct GUI_FORMS_API PhysicalKey final {
    static constexpr std::uint32_t a = 0x04U;
    static constexpr std::uint32_t b = 0x05U;
    static constexpr std::uint32_t c = 0x06U;
    static constexpr std::uint32_t d = 0x07U;
    static constexpr std::uint32_t e = 0x08U;
    static constexpr std::uint32_t f = 0x09U;
    static constexpr std::uint32_t g = 0x0AU;
    static constexpr std::uint32_t h = 0x0BU;
    static constexpr std::uint32_t i = 0x0CU;
    static constexpr std::uint32_t j = 0x0DU;
    static constexpr std::uint32_t k = 0x0EU;
    static constexpr std::uint32_t l = 0x0FU;
    static constexpr std::uint32_t m = 0x10U;
    static constexpr std::uint32_t n = 0x11U;
    static constexpr std::uint32_t o = 0x12U;
    static constexpr std::uint32_t p = 0x13U;
    static constexpr std::uint32_t q = 0x14U;
    static constexpr std::uint32_t r = 0x15U;
    static constexpr std::uint32_t s = 0x16U;
    static constexpr std::uint32_t t = 0x17U;
    static constexpr std::uint32_t u = 0x18U;
    static constexpr std::uint32_t v = 0x19U;
    static constexpr std::uint32_t w = 0x1AU;
    static constexpr std::uint32_t x = 0x1bU;
    static constexpr std::uint32_t y = 0x1cU;
    static constexpr std::uint32_t z = 0x1dU;
    static constexpr std::uint32_t enter = 0x28U;
    static constexpr std::uint32_t escape = 0x29U;
    static constexpr std::uint32_t backspace = 0x2AU;
    static constexpr std::uint32_t tab = 0x2BU;
    static constexpr std::uint32_t space = 0x2CU;
    static constexpr std::uint32_t minus = 0x2DU;
    static constexpr std::uint32_t equal = 0x2EU;
    static constexpr std::uint32_t slash = 0x38U;
    static constexpr std::uint32_t f1 = 0x3AU;
    static constexpr std::uint32_t f2 = 0x3BU;
    static constexpr std::uint32_t f3 = 0x3CU;
    static constexpr std::uint32_t f4 = 0x3DU;
    static constexpr std::uint32_t f5 = 0x3EU;
    static constexpr std::uint32_t f6 = 0x3FU;
    static constexpr std::uint32_t f7 = 0x40U;
    static constexpr std::uint32_t f8 = 0x41U;
    static constexpr std::uint32_t f9 = 0x42U;
    static constexpr std::uint32_t f10 = 0x43U;
    static constexpr std::uint32_t f11 = 0x44U;
    static constexpr std::uint32_t f12 = 0x45U;
    static constexpr std::uint32_t insert = 0x49U;
    static constexpr std::uint32_t home = 0x4AU;
    static constexpr std::uint32_t page_up = 0x4BU;
    static constexpr std::uint32_t end = 0x4DU;
    static constexpr std::uint32_t page_down = 0x4EU;
    static constexpr std::uint32_t delete_forward = 0x4CU;
    static constexpr std::uint32_t right = 0x4FU;
    static constexpr std::uint32_t left = 0x50U;
    static constexpr std::uint32_t down = 0x51U;
    static constexpr std::uint32_t up = 0x52U;
    static constexpr std::uint32_t keypad_minus = 0x56U;
    static constexpr std::uint32_t keypad_plus = 0x57U;
    // The context-menu key (HID "Keyboard Application"): VK_APPS on Windows,
    // the Menu keysym on X11. Apple keyboards have none; the macOS host maps
    // the virtual key code a PC keyboard's key reports there (0x6E).
    static constexpr std::uint32_t context_menu = 0x65U;
    static constexpr std::uint32_t left_control = 0xE0U;
    static constexpr std::uint32_t left_shift = 0xE1U;
    static constexpr std::uint32_t left_alt = 0xE2U;
    static constexpr std::uint32_t left_meta = 0xE3U;
    static constexpr std::uint32_t right_control = 0xE4U;
    static constexpr std::uint32_t right_shift = 0xE5U;
    static constexpr std::uint32_t right_alt = 0xE6U;
    static constexpr std::uint32_t right_meta = 0xE7U;
};

// Text a host's keyboard or input method gives the focused control
// (Windows Forms' KeyPress and the IME's composition messages in one).
struct GUI_FORMS_API TextInputEvent {
    // The text to insert, UTF-8. During a composition it is the marked text
    // so far; empty while composing cancels the composition.
    std::string text_utf8;
    // Whether this is an input method's unfinished composition, which the
    // next event replaces; false for committed text.
    bool composing{};
    // The UTF-16 offset of the range the text replaces, or -1 to replace the
    // selection (or the marked text of a composition in progress).
    std::int32_t replacement_start{-1};
    // The length, in UTF-16 units, of the range the text replaces; read only
    // when replacement_start is 0 or more.
    std::int32_t replacement_length{};
    // Set by the control that took the text.
    bool handled{};
};

enum class DragAction : std::uint8_t {
    enter,
    over,
    leave,
    drop,
};

enum class DragEffect : std::uint8_t {
    none = 0,
    copy = 1U << 0U,
    move = 1U << 1U,
    link = 1U << 2U,
};

// The bounds every drag's data is held to (detail::valid_drag_items): item
// count, path count and size, text size, media-type length and the total.
// Data past them is refused, never truncated.
struct GUI_FORMS_API DragLimits final {
    static constexpr std::size_t maximum_items = 16U;
    static constexpr std::size_t maximum_paths = 4096U;
    static constexpr std::size_t maximum_path_bytes = 64U * 1024U;
    static constexpr std::size_t maximum_text_bytes = 16U * 1024U * 1024U;
    static constexpr std::size_t maximum_media_type_bytes = 255U;
    static constexpr std::size_t maximum_total_bytes = 16U * 1024U * 1024U;
};

[[nodiscard]] constexpr DragEffect operator|(DragEffect left,
                                              DragEffect right) noexcept {
    return static_cast<DragEffect>(static_cast<std::uint8_t>(left) |
                                   static_cast<std::uint8_t>(right));
}

[[nodiscard]] constexpr bool has_drag_effect(DragEffect available,
                                              DragEffect requested) noexcept {
    return (static_cast<std::uint8_t>(available) &
            static_cast<std::uint8_t>(requested)) ==
           static_cast<std::uint8_t>(requested);
}

// Dragged text (Windows Forms' DataFormats.UnicodeText).
struct GUI_FORMS_API DragTextData final {
    // The text, valid UTF-8 without NUL.
    std::string text_utf8;
};

// A dragged file list (DataFormats.FileDrop).
struct GUI_FORMS_API DragFileListData final {
    // 1 to DragLimits::maximum_paths paths, each non-empty UTF-8.
    std::vector<std::string> paths_utf8;
};

// Dragged bytes of a named media type.
struct GUI_FORMS_API DragBinaryData final {
    // The bytes' media type, such as "image/png"; never empty.
    std::string media_type;
    // The data.
    std::vector<std::uint8_t> bytes;
};

using DragDataItem = std::variant<DragTextData, DragFileListData, DragBinaryData>;

// One step of a drag over a window (Windows Forms' DragEnter, DragOver,
// DragLeave and DragDrop).
struct GUI_FORMS_API DragEvent final {
    // Enter, over, leave or drop.
    DragAction action{DragAction::enter};
    // The drag's identity, the same for every event of one drag; never 0.
    std::uint64_t session_id{};
    // Where the pointer is, in the window's logical coordinates.
    Point position{};
    // The modifier keys held, which choose between copy, move and link.
    Modifier modifiers{Modifier::none};
    // The effects the drag's source permits.
    DragEffect allowed_effects{DragEffect::none};
    // The effect the handler accepts, one of allowed_effects or none; the
    // source shows it as the cursor and, on a drop, performs it.
    DragEffect accepted_effect{DragEffect::none};
    // The dragged data, within DragLimits.
    std::vector<DragDataItem> items;
    // The event's place on its route.
    EventPhase phase{EventPhase::target};
    // Set by a handler that answered the drag.
    bool handled{};
};

// What a window's dispatch of a DragEvent answers its host.
struct GUI_FORMS_API DragDispatchResult final {
    // Whether a control handled the event.
    bool handled{};
    // The effect accepted, or none.
    DragEffect accepted_effect{DragEffect::none};
    // Lease-time drag dispatch cannot synchronously enter application code.
    // A deferred result reuses only the last valid effect for the same session;
    // capacity rejection is explicit and never pretends acceptance.
    bool deferred{};
    // Whether the event was refused because the posted-input queue was full.
    bool capacity_rejected{};
};

} // namespace gui_forms

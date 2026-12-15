#pragma once

// The Mac's touch screens and pens, read for every GUIFormsView. macOS has
// no touch screen input of its own: AppKit's NSTouch is a trackpad's
// fingers (a different source, which reaches the views as gestures and
// precise wheels), and a HID touch screen is at most a mouse to the
// system. So the host reads the devices itself, through IOKit's HID
// manager, as the X11 host reads XI2 touch events. GUI.Forms knows no
// particular panel:
//
//   - any device whose report descriptor declares a Touch Screen
//     (Digitizers 0x0D:0x04) or Pen (0x0D:0x02) collection is read by
//     that descriptor (touch_hid_descriptor.hpp), several at once, their
//     contacts given GUI.Forms identities unique across devices
//     (touch_digitizer.hpp), each contact its own pointer
//     (contact_pointer_id), never the mouse's pointer 1;
//   - where a device's glass lies on the desktop is learned from the
//     system's own pointer: the mouse press the system makes for a
//     device's primary contact (its echo) is paired with the report that
//     caused it (touch_glass_mapping.hpp). The primary contact waits for
//     its echo, a few milliseconds at most; each new pair refreshes the
//     transform, so displays rearranged or resized are followed. No
//     display is matched by EDID, resolution or a stored pairing;
//   - the echoes are consumed as that mapping data and never reach a view
//     as mouse input (touch_echoes_mouse_event), so touch stays distinct
//     from the mouse, whichever of a press and its report comes first: a
//     press a device could have made (on its mapped glass, or while an
//     unmapped device is active) waits as long for a report; any other
//     press goes through at once;
//   - a contact belongs to the view it landed on, to its lift, wherever it
//     moves (touch_surface_routes.hpp): its capture, with no mouse grab
//     and no event tap, cursor warp or exclusive claim of the device; a
//     contact that lands on no view of this program (another program's
//     window, a title bar) is left alone to its lift;
//   - each view runs the shared touch rules (touch_contact_rules.hpp) on
//     the contacts routed to it, as the Linux and Windows hosts run them
//     on theirs: the same taps, pans, two-finger pans, pinches only where
//     a control declares them, and the press-and-hold ring.
//
// One source for the process: the HID manager is opened once, lazily, when
// the first window that accepts touch (a registered view's window, visible
// and taking mouse events) is shown, and stays open to the process's end.
// A refusal (or a permission prompt) so happens at most once, and a
// program that never shows such a window never opens it. Every window's
// contacts come from that one source. Main thread only.

#import <AppKit/AppKit.h>

#include "../../../host/touch/touch_surface_routes.hpp"

#include <cstdint>

@class GUIFormsView;

namespace gui_forms::host::macos {

// Registers `view` (in a window) as a touch surface: contacts that land on
// it are routed to it (GUIFormsView's receiveTouchContact:). Returns its
// token, never reused.
[[nodiscard]] touch_detail::TouchSurfaceToken register_touch_surface(GUIFormsView* view);

// The surface `token` names is on screen: the first one in a window that
// accepts touch opens the device (once for the process).
void touch_surface_shown(touch_detail::TouchSurfaceToken token);

// Withdraws the surface `token` names (0: nothing): its contacts' later
// reports go nowhere until they lift. The view ends its own contacts.
void withdraw_touch_surface(touch_detail::TouchSurfaceToken token);

// Whether the mouse event `event`, which `view` received, is not mouse
// input now: the system's echo of a touch or pen contact
// (touch_mapping_echoes_mouse), consumed; or a press no touch report has
// yet explained, held with what follows it for at most
// touch_echo_wait_nanoseconds (TouchPressWait). A held press that a
// primary contact's report then explains is that contact's echo, consumed;
// one that none explains is given back to its view, with the events held
// after it, through replayHeldMouseEvent:. A press that is an echo is taken
// as mapping data (touch_mapping_echo), which may release the contact's
// held samples to their views before this returns.
[[nodiscard]] bool touch_echoes_mouse_event(NSEvent* event, GUIFormsView* view);

// The mouse event a view is handling now, for the AppKit paths that start
// from it (beginDraggingSessionWithItems:event:source:): a held event
// being replayed (the original NSEvent), otherwise [NSApp currentEvent].
// The paths that are handed the event (performWindowDragWithEvent:,
// menuForEvent:) take the replayed original from their argument.
[[nodiscard]] NSEvent* delivering_mouse_event();

// For a replay's length, `event` is the delivering mouse event; nested
// replays restore the outer one. Main thread only.
class ReplayingMouseEvent final {
public:
    explicit ReplayingMouseEvent(NSEvent* event);
    ReplayingMouseEvent(const ReplayingMouseEvent&) = delete;
    ReplayingMouseEvent& operator=(const ReplayingMouseEvent&) = delete;
    ~ReplayingMouseEvent();

private:
    NSEvent* previous_;
};

} // namespace gui_forms::host::macos

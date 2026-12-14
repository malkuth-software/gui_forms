#pragma once

// The Mac's touch screen, read for every GUIFormsView. macOS has no touch
// screen input of its own: AppKit's NSTouch is a trackpad's fingers (a
// different source, which reaches the views as gestures and precise
// wheels), and a USB HID touch screen is at most a mouse to the system. So
// the host reads the panel itself, through IOKit's HID manager
// (Digitizer page 0x0D, Touch Screen usage 0x04), as the X11 host reads
// XI2 touch events:
//
//   - the panel's reports become contacts with GUI.Forms identities of
//     their own (touch_digitizer.hpp), each contact its own pointer
//     (contact_pointer_id), never the mouse's pointer 1;
//   - a contact belongs to the view it landed on, to its lift, wherever it
//     moves (touch_surface_routes.hpp): its capture, with no mouse grab
//     and no event tap, cursor warp or exclusive claim of the device; a
//     contact that lands on no view of this program (another program's
//     window, a title bar) is left alone to its lift;
//   - each view runs the shared touch rules (touch_contact_rules.hpp) on
//     the contacts routed to it, as the Linux and Windows hosts run them
//     on theirs: the same taps, pans, two-finger pans, pinches only where
//     a control declares them, and the press-and-hold ring;
//   - where the system also turns the panel's touch into mouse events,
//     those echoes are dropped (touch_echoes_mouse_event), so touch stays
//     distinct from the mouse.
//
// The device is opened when the first view registers and closed when the
// last one withdraws. Only panels whose report layout is known
// (known_touch_digitizer_layouts) are read, one at a time; the contacts
// land on the display of the panel's size (the only display when there is
// one). Main thread only.

#import <AppKit/AppKit.h>

#include "../../../host/touch/touch_surface_routes.hpp"

#include <cstdint>

@class GUIFormsView;

namespace gui_forms::host::macos {

// Registers `view` (in a window) as a touch surface: contacts that land on
// it are routed to it (GUIFormsView's receiveTouchContact:). Returns its
// token, never reused.
[[nodiscard]] touch_detail::TouchSurfaceToken register_touch_surface(GUIFormsView* view);

// Withdraws the surface `token` names (0: nothing): its contacts' later
// reports go nowhere until they lift. The view ends its own contacts.
void withdraw_touch_surface(touch_detail::TouchSurfaceToken token);

// Whether the mouse event `event` is the system's echo of a contact routed
// to a view (touch_surface_routes.hpp's echoes): such an event is not
// mouse input.
[[nodiscard]] bool touch_echoes_mouse_event(NSEvent* event);

} // namespace gui_forms::host::macos

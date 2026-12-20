(running-on-a-framebuffer)=
# Running on a framebuffer

The GUI.Forms framebuffer host runs a program straight on the framebuffer
of a Linux or FreeBSD machine, with no X server, compositor or desktop: a
kiosk, an instrument panel, a board with a touch screen. GUI.Forms' own
window manager composes the program's windows into one surface, and
STXlib's display surface (`stxlib/surface.hpp`) puts that surface on the
screen and reads the keyboard, mouse and touch screen. The program is the
same GUI.Forms program a desktop host runs.

## The interfaces

| | FreeBSD | Linux |
|---|---|---|
| Display | `/dev/fb0`, fbd(4) under vt(4) | `/dev/fb0`, fbdev (a DRM driver's fbdev emulation included) |
| Pages | one: present copies into the page shown | two where the driver pans (`FBIOPAN_DISPLAY`) |
| Channel order | not reported: `GUI_FORMS_FRAMEBUFFER_ORDER` | reported by the driver |
| Terminal | the vt terminal on the screen | the console terminal on the screen |
| Input | evdev(4), `/dev/input/event*` | evdev, `/dev/input/event*` |

Both systems share one implementation in STXlib's hosted layer
(`src/hosted/posix/surface_framebuffer.cpp`), with the calls that differ in
one thin file per system. The host is fbdev, not DRM dumb buffers: FreeBSD
on a Raspberry Pi 4 has no DRM device, and every Linux has fbdev, so it is
the one interface both share.

## Frames

The window manager composes into the surface's own pixels, opaque, and
presents the rectangles that changed. STXlib copies only the damaged rows
into the framebuffer: whole-width rows in one copy, otherwise the changed
span of each row. Where the device pans between two pages, the copy goes
into the hidden page, which then shows; the hidden page also receives the
rows the previous frame changed, so both pages stay whole.

The first present takes the terminal into graphics mode and writes the
whole first frame. The screen goes from the terminal's text to the painted
windows, never to an empty frame. Layout follows the retained rules of
every host: a window lays out when its size or content changes, never per
input event ([The window loop](the-window-loop.md)).

## Windows

The screen has no chrome of its own around it, so the program's main
window has a frame like any other window: it opens centred at its
initial size, with its title bar and window controls. The title bar
moves it with the mouse or a finger. Closing the main window, by its
close control or by the program, ends the run as SIGTERM does, and the
terminal comes back.

## Input

- **Keyboard.** Keys arrive as USB HID usages, with the modifiers. Text is
  the US layout's character for the key; there is no input method.
- **Mouse.** Relative motion moves a cursor that the window manager draws;
  absolute devices (a tablet, a touchpad without direct touch) place it.
- **Touch screen.** A direct multitouch device (evdev protocol B, with
  `INPUT_PROP_DIRECT`) reports contacts. GUI.Forms' touch rules turn them
  into taps, pans, pinches and the touch-and-hold ring, on the window the
  contact went down on. Touch targeting grows a small control's target by
  the fixed finger size ([Touch and control size](touch-and-control-size.md)).
  The panel's own contact size, shape and pressure are never read, so a
  target does not change with the panel or the finger. A contact that
  lands on a window's frame or tab steers the window manager as a mouse
  press would.

Devices are looked for again every two seconds while the program waits,
so a keyboard plugged in later is taken. A device that goes away cancels
its contacts.

## The terminal

The host takes the keyboard off the terminal, so typing does not reach the
shell underneath, and puts terminal switching under the program:

- A switch to another terminal (another process asking, such as
  `vidcontrol -s` or `chvt`) stops presenting. The switch completes once
  no copy is still writing to the screen. Touch contacts down at that
  moment end cancelled.
- The switch back writes every page whole, and the windows compose again.
- Ctrl+Alt+F1 to F12 switch terminals only when
  `GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS=1`. Off, as on an appliance, no key
  leaves the program.

The terminal and the framebuffer's mode are put back when the program
closes, when it exits, and when it crashes (SIGSEGV, SIGBUS, SIGILL,
SIGFPE, SIGABRT and SIGTRAP restore them, then go on to the handler that
was there before). The first SIGTERM, SIGINT or SIGHUP closes the windows;
a second ends the process after restoring the terminal.

## Failures

When the framebuffer, the terminal or input cannot be opened, the run ends
at once with exit code 5 from the host (`ApplicationError::backend_failure`
from `Application::run`), after one line on the standard error naming
what failed, STXlib's operation, the error kind and the system's error:

```text
GUI.Forms framebuffer host: cannot open the framebuffer (/dev/fb0) (stxlib.surface.open.framebuffer, permission_denied, errno 13: Permission denied)
```

| Operation | What it means |
|---|---|
| `stxlib.surface.open.framebuffer` | `/dev/fb0` did not open, or its depth or layout is not 32-bit or RGB565 |
| `stxlib.surface.open.terminal` | the terminal on the screen did not open or refused graphics mode |
| `stxlib.surface.open.input` | no event device opened (`not_found`), or none was readable (`permission_denied`) |

A machine with no virtual terminals runs without one: there is nothing to
switch or put back.

## Building

The host is a CMake option, off by default, on a Linux or FreeBSD target.
`tools/toolkit_configure.py` turns it on when `GUI_FORMS_FRAMEBUFFER=1` is
set. Configure, build the framebuffer panel and run it from a text console
or over ssh:

```sh
cmake -S . -B build -DGUI_FORMS_ENABLE_FRAMEBUFFER_HOST=ON
cmake --build build --target gui_forms_framebuffer_panel
./build/gui_forms_framebuffer_panel
```

- Without the X11 host, the framebuffer is the Application's only host.
  FreeBSD builds without X11 by default.
- With the X11 host (`GUI_FORMS_ENABLE_LINUX_HOST=ON`), both are in the
  Application and the run chooses: `GUI_FORMS_HOST=framebuffer` takes the
  framebuffer, anything else takes X11.

The framebuffer panel (`examples/framebuffer_panel`, built in the tree as
`gui_forms_framebuffer_panel`) is a first-run check for a board: three
named colour swatches for the channel order, large and small buttons for
touch, and a text box for the keyboard.

## Settings

Read from the environment, except in a high-integrity build, which reads
none and keeps the defaults.

| Variable | Values | Default |
|---|---|---|
| `GUI_FORMS_HOST` | `framebuffer` chooses the framebuffer where the X11 host is built too | X11 |
| `GUI_FORMS_FRAMEBUFFER_ORDER` | `bgrx` or `rgbx`: the 32-bit channel order where the device does not report it (FreeBSD); overrides a reported one | `rgbx` |
| `GUI_FORMS_FRAMEBUFFER_PAGE_FLIP` | `0` presents into the visible page only | two pages where the device pans |
| `GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS` | `1` lets Ctrl+Alt+Fn switch terminals | off |
| `GUI_FORMS_FRAMEBUFFER_SCALE` | device pixels per logical unit, 1 to 4 | 1 |

The Raspberry Pi firmware's framebuffer under FreeBSD reports `fbswap: 1`
in its boot messages: red is in the lowest byte, the default. An x86
machine's UEFI framebuffer under FreeBSD is BGRX and takes
`GUI_FORMS_FRAMEBUFFER_ORDER=bgrx`.

## Permissions

The program opens `/dev/fb0` read-write, the terminal on the screen
(`/dev/ttyv*` on FreeBSD, `/dev/tty0` and `/dev/tty*` on Linux) and
`/dev/input/event*` read-only. On Linux, udev's default rules give the
framebuffer to the `video` group and the event devices to the `input`
group; add the program's user to both. Taking the terminal needs it to be
the program's own or the user to hold `CAP_SYS_TTY_CONFIG`. On the STXlib appliance the
boot device ruleset shows these nodes to the foreground target's group
only.

## Limits

- There are no system dialogs: open, save and colour dialogs report
  unsupported.
- The clipboard holds text within the process only.
- No accessibility tree is published: there is no assistive technology to
  publish it to.
- The surface reports no display timing. While a live surface runs, frames
  are paced at about 60 a second, and the window manager measures the
  display from its presents.
- Keyboard text follows the US layout.
- A high-integrity build reads no environment, so its channel order is
  RGBX where the device does not report one.
- Nothing may read the framebuffer's memory through the kernel. On FreeBSD
  arm64 a `write(2)` from a mapping of `/dev/fb0` into a file, or of 8 KiB
  or more into a pipe, panics the kernel, and so does a debugger reading
  that memory. The host only stores into its mapping, and keeps it out of
  core dumps and child processes.

# Framebuffer panel

A small GUI.Forms program for a touch screen on a Linux or FreeBSD
framebuffer, with no display server
([Running on a framebuffer](../../docs/user/running-on-a-framebuffer.md)).
It shows what a first run on a new board checks:

- **Channel order.** Three swatches, each named red, green or blue. A
  swatch whose colour does not match its name means the host wrote the
  wrong channel order: set `GUI_FORMS_FRAMEBUFFER_ORDER` to the other of
  `bgrx` and `rgbx` (RGBX where the device does not report it).
- **Window.** The panel's window has its own title bar: drag it with the
  mouse or a finger. Its close control ends the program.
- **Touch.** Three large buttons count taps. The small `s` button is
  pressed by a tap just outside it, because touch targeting grows a small
  target by the fixed finger size; a mouse click at the same point misses
  it ([Touch and control size](../../docs/user/touch-and-control-size.md)).
- **Keyboard.** A text box.

Close it with the window's close control (the capsule's right half: three
taps), or stop it with SIGTERM or Ctrl+C. The terminal comes back either
way.

## Build

In the GUI.Forms tree, configure with `-DGUI_FORMS_ENABLE_FRAMEBUFFER_HOST=ON`
(the CI build tools: `GUI_FORMS_FRAMEBUFFER=1`). The program is
`gui_forms_framebuffer_panel`.

Against an installed GUI.Forms that has the framebuffer host:

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/gui_forms/install
cmake --build build
```

## Run

As a user that may open `/dev/fb0`, the terminal on the screen and
`/dev/input/event*`, from a text console or over ssh:

```sh
./gui_forms_framebuffer_panel
```

Where the X11 host is built beside it, ask for the framebuffer with
`GUI_FORMS_HOST=framebuffer`.

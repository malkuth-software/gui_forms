# Helm Dial

A native GUI.Forms bridge simulator for touch and pointer trials. No device
control, network or telemetry service is connected. The cyan reading is
simulated. Amber is an independently editable order. Apply orders copies
the three orders into the simulated readings. Revert abandons pending
changes. Reset recalls the initial scenario and Turn preset proposes a
change through north. Day mode and Dark mode switch the sheet and face
palette together.

Turn the heading card under the fixed amber index. A press away from the
hub grabs the card without jumping the order. The cyan pointer, degree
marks and upright cardinal labels move together. Tap ring switches the
compass to an absolute scale with north up. In that mode any point on
the ring can set the order. Turn dial restores the moving card. Speed and
rudder accept an absolute position on the sweep. Use their large step
buttons for fine adjustment. The speed fill starts at zero, independently
of the minimum. The rudder's port and starboard signs do not depend on text
direction. Arrow keys step an instrument with focus. Escape or capture
loss cancels the current drag, restoring its initial order.

The counter reports toolkit touch presses on instruments. A tap on a
button alone does not increase it. The Mac adapter can report USB ready
when opened but no finger has touched the surface yet. A nonzero Touch
count from a live ring drag, changed order and successful release provide
the physical input check. Mouse input has a separate label. The --check
process uses synthetic pointers and closes. It cannot prove hardware input.

## Build

Use a GUI.Forms Application SDK and its compiler toolchain. The example
uses the public InstrumentArc header from this checkout until published.
The sample's CMake also accepts a copy of that header beside main.cpp.

```sh
cmake -S examples/bridge_touch -B .build/helm -G Ninja -DCMAKE_PREFIX_PATH="$SDK" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"
cmake --build .build/helm
```

Run bridge-touch interactively or use --check in an empty output directory
to write helm.png, turn.png and day.png and exercise the input path. The
stock button sheet is embedded at configure time. The named presets in
faces.hpp supply the colours of the custom instruments. The face drawing
adapts the earlier GUI.Forms navigation study.

The optional macOS host pilot is built with -DHELM_WAVESHARE=ON in the full
checkout. It uses the WaveShare WS170120 USB digitizer on a single 1280 by
800 display, normal orientation. It opens the matching touchscreen
nonexclusively while the simulator runs. Only the active app's client
area takes a new contact. The adapter routes a single finger through
GUI.Forms' existing touch rules. It does not change the system pointer,
install a driver or route contacts to other apps. The Windows build uses
its normal GUI.Forms host. Use the mouse to activate the Mac window if
needed. Close the app to end its listener.

The cross-compiled demonstration uses the installed SDKs. The stock gauge
caption changes in the accompanying toolkit patch are verified separately
against the current checkout. They are independent of the custom dials.

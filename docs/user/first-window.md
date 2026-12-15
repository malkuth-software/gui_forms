# Build your first window

Create a window with a **Run** button and a status label. Each click
updates the label with the number of times the command has run.

Start in the `hello_forms/` directory you created in
[Get started](get-started.md). Keep the template’s greeter files for
its tests. For the application target, use `src/main.cpp` as the only
C++ source.

## Declare the controls

Save the following XML as `forms/greeter.form`.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- forms/greeter.form -->
<form xmlns="urn:gui-forms:form:1" id="greeter.window" text="GUI.Forms - first window"
    client-size="content">
  <flex-panel id="greeter.root" padding="24"
      style="flex-direction: column; align-items: start; row-gap: 0.75rem">
    <label id="greeter.status" text="Ready." classes="status"/>
    <button id="greeter.run" text="Run">
      <bind property="command" to="run"/>
    </button>
  </flex-panel>
</form>
```

The panel, a GUI.Forms FlexPanel, stacks its children, and each takes its
size from its text. No control has a position or a size of its own, so a
longer translation, a larger text scale or right-to-left text needs no
change to the document. `client-size="content"` sizes the window to the
panel, and its minimum size to the panel's narrowest layout. Placing a
control by coordinates is the exception, written on its container
([Layout](layout.md)).

## Define the command

Save the model in `src/greeter_model.hpp`. The binding in the form resolves
`run` against this model.

```cpp
// greeter_model.hpp: the state the form binds, found by name.
#pragma once
#include <gui_forms/binding.hpp>

namespace greeter {

struct GreeterModel final {
    gui_forms::Command run{"greeter.run", "Run"};
};

} // namespace greeter
```

## Style the label

Create the directory `themes/greeter` and save the following stylesheet
as `greeter.theme.css` inside it. The `status` class selects the label.

```css
/* themes/greeter/greeter.theme.css, named with its hash by themes/greeter/theme.json */
:root { ink-on-paper: #1d3557 on #ffffff; }
.status { color: role(ink-on-paper); font-family: content; font-size: 15px; font-weight: 600; }
```

Save the following script as `write_theme.py` in your application directory.
Run `python3 write_theme.py` each time you change the stylesheet. The
[theme manifest](themes.md) identifies the exact bytes of the sheet,
including its line endings.

```python
from hashlib import sha256
import json
from pathlib import Path

sheet = Path("themes/greeter/greeter.theme.css")
manifest = {
    "format": "gui-forms-theme/1",
    "name": "greeter",
    "version": "1.0.0",
    "engine": ">=0.3",
    "sheet": {"path": sheet.name, "sha256": sha256(sheet.read_bytes()).hexdigest()},
}
sheet.with_name("theme.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
```

## Generate the window and theme

In `CMakeLists.txt`, find `if(TARGET GUIForms::Application)`. Change the
application declaration to `add_executable(hello_forms src/main.cpp)`.
Keep the include directory, link settings and test targets. Add the
following calls inside the same conditional after the target settings.

```cmake
# After add_executable(hello_forms src/main.cpp).
gui_forms_add_form(hello_forms forms/greeter.form CLASS GreeterWindow NAMESPACE greeter
                   MODEL greeter::GreeterModel MODEL_HEADER greeter_model.hpp)
gui_forms_add_theme(hello_forms themes/greeter FUNCTION greeter_theme NAMESPACE greeter
                    FORMS forms/greeter.form)
```

## Connect the handler

Replace `src/main.cpp` with the following code. Declare the model before
the window so that it outlives the bindings.

```cpp
// main.cpp
#include "greeter_form.hpp"   // generated: <stem>_form.hpp in the build tree
#include "greeter_theme.hpp"  // generated: <function>.hpp

#include <gui_forms/application.hpp>
#include <gui_forms/component.hpp>
#include <gui_forms/event.hpp>

#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

namespace gf = gui_forms;

// A Component owns the subscriptions it registers. The window owns the
// controls; this object adds behavior without adding visual ownership.
class Greeter final : public gf::Component {
public:
    Greeter(greeter::GreeterWindow& window, greeter::GreeterModel& model) : window_(window) {
        gf::on(model.run.invoked(), *this, &Greeter::on_run);
    }

private:
    void on_run() {
        ++runs_;
        const std::string text = "Clicked " + std::to_string(runs_) + " time(s).";
        (*window_.greeter_status).text = text;
    }

    greeter::GreeterWindow& window_;
    unsigned runs_{};
};

int main() {
    try {
        gf::ApplicationConfig config{};
        config.theme.packages.push_back(greeter::greeter_theme());
        gf::ApplicationCreateResult created = gf::Application::create(std::move(config));
        if (!created) {
            return 1;  // Inspect created.findings for details.
        }
        gf::Application& application = *created.application;
        greeter::GreeterModel model{};   // declared before the window it binds
        std::unique_ptr<greeter::GreeterWindow> window =
            std::make_unique<greeter::GreeterWindow>(application, model);
        Greeter behavior(*window, model);
        gf::ApplicationWindowOptions options{};
        options.title = std::string(greeter::GreeterWindow::window_title);
        // The window sized itself to its content (client-size="content").
        options.initial_size = (*window).client_size();
        options.minimum_size = (*window).minimum_size.read();
        const gf::ApplicationResult result = application.run(std::move(window), options);
        return result.accepted() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
```

## Run the example

Build from the application directory with `python3 build.py --jobs 4`.
[Launch the executable](get-started.md#run) and select **Run** twice.
The label should change from `Ready.` to `Clicked 1 time(s).` and then
`Clicked 2 time(s).`

## What each part does

The form document declares the controls
: Each object is a type, a stable ID and a block of properties
  ([Form documents](forms)). `window.control("greeter.status")` finds a
  control by its ID; what an ID must be and what uses it is in
  [Stable identity](retained-tree.md#stable-identity).

The generated class is the window
: `gui_forms_add_form` turns the document into `greeter::GreeterWindow`, a
  `gui_forms::Window` subclass. Its controls are typed public members named
  after their stable IDs (`greeter.status` becomes `greeter_status`), made in
  document order and owned by the window's tree. A wrong member name does
  not compile.

The theme belongs to the program
: The form names the label's role (`classes="status"`); the theme package
  gives the role its color and font. A form holds no colors or fonts. The
  application compiles the package once, when it is created, and every window
  it makes uses the result ([Themes](themes)).

The model is bound when the window is made
: `<bind property="command" to="run"/>` connects the button to `model.run`: a click invokes
  the command, and the command's enabled state enables the button. The
  binding is made as the button is created, so no control shows a default
  that a binding then overwrites. Declare the model before the window, so the
  window and its bindings end first.

`on(event, owner, &Owner::method)` registers an owned handler
: The connection token is kept by the `Component`. When `Greeter` is
  disposed or destroyed, the subscription is revoked before the command can
  call back into a dead object.

Properties are cells, and a write is synchronous
: `(*window_.greeter_status).text = text;` stores the new text and marks
  paint, semantics and accessibility dirty; `.read()` reads it
  ([Properties](properties)). The text write also marks the label for
  measure: the next settle measures the label once and arranges its panel,
  and nothing else. The host paints on a later frame using the accumulated
  damage bounds. See [Update scopes and dirtiness](update-scopes-and-dirtiness).

`Application::create` makes the application; `run` is the host
: The application owns what every window shares: the resources, the theme
  compiled once at creation and the presentation defaults. `run` hands the
  window to the native host, presents it and returns when it closes. A
  window also works without any native window, which is how the tests run:
  construct `GreeterWindow(model)` and drive its members. Ownership, window
  options, several windows and the result are in
  [Running](application-and-windows.md#running).

## Where to go next

- [Working with controls](controls) covers the conventions every control shares.
- [Custom controls](custom-controls) is the guide to writing a control of
  your own, after checking that none of the stock ones fits.
- [Retained tree](retained-tree) explains ownership, stable
  identity and disposal in detail.
- [Form documents](forms) and [Move a C++ GUI.Forms program onto a form](converting-an-app)
  cover documents, bindings and rules in full.
- [Mockups](mockups) shows a form and a theme without compiling, so you can
  try a layout or a look before it goes in your app.
- [Talk to a running program](talk-to-a-program) lets an agent or a script
  drive this window over MCP while it runs.
- {src}`examples/reference/forms/collection_gallery.form` and its program extend this
  shape with a command bar, shared `Value<T>` state, a choice group and
  expandable sections.

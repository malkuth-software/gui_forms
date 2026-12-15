# Form documents

A `.form` document describes an interface: the controls, their stable IDs,
their places, their property values and their bindings. It holds nothing
else. The build generates a C++ class from it.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- forms/settings.form -->
<form xmlns="urn:gui-forms:form:1" id="settings.window"
    text="Settings"
    client-size="content"
    accept-button="settings.ok">
  <flex-panel id="settings.root" padding="16" style="flex-direction: column; row-gap: 1rem">
    <check-box id="settings.autosave" text="Save automatically">
      <bind property="checked" to="autosave"/>
    </check-box>
    <button id="settings.ok" text="OK" classes="default-action" item-style="align-self: end">
      <bind property="command" to="accept"/>
    </button>
  </flex-panel>
</form>
```

```cmake
gui_forms_add_form(my_app forms/settings.form CLASS SettingsWindow NAMESPACE my_app
                   MODEL my_app::Settings MODEL_HEADER my_app/settings.hpp)
```

- **The window is the form.** A `form` root generates a `gui_forms::Window`
  subclass; a control root (`user-control`, `panel`, ...) a subclass of that
  control, or, for a final layout panel (`flex-panel`, `grid-panel`, ...),
  a class holding the panel as a member (`root_control()` shows it). Its
  controls are typed public members named after their stable
  IDs (`settings.ok` becomes `settings_ok`).
- **Bindings** are `bind` elements, made when each control is created, from
  the model named in CMake: `<bind property="checked" to="autosave"/>` reads
  `settings.autosave`. A property the user edits binds two way, anything
  else one way (`mode="one-way"` narrows it). `field="name"` binds a field
  of a `BindingSource`. An attribute is always a literal value.
- **No look, no code.** Colours and fonts belong to the theme (E813); the
  form names roles with `classes`. Handlers and rules belong to program code
  (E816 for an `on-...` handler attribute).
- **Layout panels place the controls.** A FlexPanel, GridPanel or
  BlockPanel places its children, and each takes its content's size; a
  child of one writes no `bounds` (E822). Placing by coordinates is the
  exception, on a panel or group box that writes `placement="absolute"`.
  `client-size="content"` sizes the window to its control.
- **Grids** declare spans and place children by area or cell:
  `<span name="footer" anchor="2 0" columns="3"/>`, then `area="footer"` or
  `cell="0 2"` on a child.
- **Round trip.** An untouched document round-trips byte for byte, and an
  edit of one property changes only its bytes.

Every defect is reported at build time with its code, file, line and column
(E801 to E823, E999). Full page, with the refusal table:
[Forms](https://gui-forms.readthedocs.io/en/latest/user/forms.html).

# Designing a theme

A GUI.Forms theme changes how controls are drawn and nothing about what they do.
Layout, target sizes, tab order and states belong to the control and the form:
layout properties in a sheet are warnings that drop the declaration, and a change of
illumination never changes a control's size. Every design decision is therefore a
property value on a part in a state. Windows Forms gives a designer owner draw and
WPF a replaceable `ControlTemplate`; a GUI.Forms theme has neither, and works only
through the parts, roles and states the control types publish. This page gives the
rules a theme is designed to and the GUI.Forms mechanism behind each. The syntax is
in [GUI.Forms theme language](theme-language.md); a package's files and build are in
[GUI.Forms themes](themes.md).

## Contrast belongs to information

The highest contrast in a window goes to what the user reads and operates: values,
scales, legends, the position of a thumb or fader, a lamp that reports a fault. The
material behind them recedes.

- **Texture stays low in contrast.** A finish or pattern behind data keeps its
  lightest and darkest points close; the ink over it carries the contrast. A finish's
  `grain` (0.5 to 4) scales its features and its `seed` picks the noise
  ([Surface finishes](theme-fills.md#surface-finishes)). The node canvas enforces the
  rule for its own textures: each layer is at most 3% contrast
  ([Background textures](theme-control-parts.md#background-textures)).
- **Saturated light reports state.** A lit lens, a danger key, a latched tool: color
  at full chroma marks what changed, so the stock body and chrome stay neutral.
- **Finishes go on small parts.** A finish is evaluated for every device pixel when
  the part bakes. A bake costs at most `maximum_bake_operations` (2^30 declared
  operations, {src}`include/gui_forms/engine/primitive_registry/primitive_registry.hpp`);
  a part past it draws the built-in recipe instead of the theme's. A large face takes
  a plain paint or a gradient. A glint costs about eight times a finish.
- **Text is checked over the face it sits on.** A `contrast` relation measures ink
  against a part's resting face, averaged over 17 positions along its gradients
  ([What the checks measure](theme-depth-checks.md#what-the-checks-measure)). A face
  drawn from a pattern or a finish is not measured, and a highlight crossing the
  letters barely moves the average, so both are inspected on screen.

The industrial demo theme ({src}`demo/themes/industrial/industrial.theme.css`) follows
these rules: a plain gray-green body, a satin powder coat on the keys only, a
hammered finish in the wells, and the indicator lamp's lens as the only saturated
light on the panel.

```css
group-box::part(face) { background: var(--industrial-body); seat: 1px; }
button::part(face) {
  background: finish(orange-peel, var(--industrial-key), var(--industrial-key-shade), 7);
  seat: 6%;
}
check-box::part(well), radio-button::part(well) {
  background: finish(hammertone, var(--industrial-well), var(--industrial-flake), 3);
  seat: -10%;
}
```

## A part shows how it is operated

- **One light, from the upper left.** Seats, surface finishes and dithered plates are lit
  from the upper left. A theme's own gradients and
  `box-shadow` agree with that light, or the window shows two light sources.
- **Height by role.** `seat` raises a key above its panel with a contact shadow and
  sinks a well below it ([Seats](theme-fills.md#seats)). Give each role one height:
  keys a share of their shorter side, wells negative, panels a small fixed length.
- **Pressing moves the face, not the layout.** `pressed-offset` in `@structure` moves
  pressed content up to 8 units ([Floors](theme-compilation.md#floors)); a light-map
  key's `press` and `travel` sink it in its box
  ([Light maps](theme-light-maps.md#light-maps)). The legend stays readable in both
  positions.
- **Latched differs from momentary.** A latched control keeps its state after release,
  so it takes a treatment `:active` does not: GUI.Theme draws a latched ribbon tool as
  a gold [dithered plate](theme-fills.md#dithered-plates) in Depth.
- **Lamps report, faces carry.** An indicator lamp lights its lens in `:state(on)`
  and `:state(error)`; a danger key glows over its own face, inside its edge, so no
  light falls on its neighbors
  ([Indicator lamps and danger keys](theme-control-parts.md#indicator-lamps-and-danger-keys)).

```css
ribbon::part(command-face):checked { primitive: dithered-plate; }
button::part(face):state(danger) { glow: #ff6a4a 4px; glow-placement: over; }
```

## What a treatment costs

A still treatment is drawn once and reused; a moving one asks for frames for as long
as it moves.

| Treatment | When GUI.Forms draws it again |
|---|---|
| Fills, finishes, seats, borders, dithered plates | On a change of state, size, display scale or theme; the bake is cached between |
| Texture generator (`lcd-film`, `lcd-ink`) | When a parameter, the size, the scale or the control's inputs change, never per frame |
| `transition` | Each frame of the transition, at most 400 ms |
| `animation` played once on entering a state | Each frame of the keyframes |
| `animation-iteration-count: infinite` | Up to 30 frames a second (`animation-frame-rate`) for as long as it runs |
| A value reading an engine input (`--pointer-x`, `--time-in-state`) | Evaluated per frame; every other value is folded when the sheet compiles |

Reduced motion is applied by the GUI.Forms theme engine; a theme cannot opt out. A
danger key's pulse holds steady and progress stripes hold still
(`stripe-reduced-motion`). Spend frames where a change carries meaning: a still bezel
drawn into a material costs one bake, a reflection that sweeps continuously costs a
frame for as long as it runs.

## Checking a decision

| Question | How to check it in GUI.Forms | Keep the treatment when |
|---|---|---|
| Where does the eye land? | An idle window beside one with a single changed value, at thumbnail size | The change is found at once and the data around it reads at full size |
| Is every text readable? | `gui_forms_theme_check --depth`, and `@relations` with `contrast(ink, every-layer, 4.5)` | Every relation reads `ok`; rows marked `not measured` are inspected on screen |
| What can be pressed? | The window in `@media (forced-colors: active)`, and in grayscale | Shape and focus stay legible without hue |
| What moved? | The first and last frame with reduced motion on | The last frame states the outcome alone |
| What did it cost? | The invalidation overlay (`GUI_FORMS_DIAGNOSTICS=invalidation-overlay`, [Debugging](debugging.md)) and `MetricsSnapshot::engine_dither_degradations` | Repainted areas stay on the changed control and end with the transition |

Check light, night and forced colors, at display scales 1 and 2. Declared relations
catch a regression at compile time; they do not decide whether a look serves its task.

## See also

- [Control-specific theme properties](theme-control-parts.md)
- [Theme fills and gradients](theme-fills.md)
- [Perceptual depth checks](theme-depth-checks.md)

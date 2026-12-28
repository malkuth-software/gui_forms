(theme-light-maps)=
# Theme light maps, generators and effects

Beyond the `material` primitive, a GUI.Forms part can be drawn from a baked light map,
from a texture generator that evaluates every device pixel, or by a registered effect
program. A light map carries light without color, so the lamp's color is chosen when the
part is drawn; a generator's raster is kept until an input changes, never redrawn per
frame. Each is selected in a rule with `primitive: <name>` or `effect: <name>`
([Theme properties](theme-properties.md)).

## Light maps

`primitive: light-map` draws a part from a baked light map that ships with the library:
the room's light, the lamps' light and the key's coverage, baked without color. `bake`
names one:

| Bake | What it is | Baked |
|---|---|---|
| `dialog-ok` | a clear acrylic key over a frosted back, with its OK legend | up and down |
| `dialog-cancel` | white plastic over red lamps, with its CANCEL legend | up and down |
| `key` | the lit acrylic key of `dialog-ok` (body, bezel and internal lamp) with no legend, so the control draws its own text over it | up and down |
| `bezel` | edge lighting alone: a clear edge-lit acrylic slab whose loop lamp runs round inside its rim, brightest at the rim and falling off inward; it carries no room light, so where its lamp's light does not reach it is black, and it is meant for `over-material: 1` | up only |
| `slot` | the scroll thumb's glint: a long narrow well, a clear lens below its lip crowned across its width, and one fine lamp along the floor under it; only the well's opening is its coverage, centered in a frame of a scroll thumb's proportions, laid over a part's face with `over-material: 1` and `inlay: 1` | up only |
| `candy` | the `key` body at half its profile height, so less of its front sidewall shows, made to carry a `cap` as its top, its walls lit | up and down |

The light map draws faces, wells, regions, actuators and thumbs. The bake's coverage is
the part's alpha. The dialog keys stretch over the part whole. `key`, `bezel` and
`candy` are laid in nine slices, so they fit buttons of any proportions: their corners
keep their shape (scaled alike both ways, to the largest size at which the whole bake
fits the part), their top and bottom edges stretch across only, their sides stretch down
only, and the center stretches both ways. A bake that is baked up only does not move
with `press`.

### Parameters

| Parameter | Values | Default | Effect |
|---|---|---|---|
| `lamp-colour` | a color | white | the lamps' color; its alpha scales their power |
| `lamp-power` | 0 to 2 | 0 | the lamps' power; 1 is as baked |
| `press` | 0 to 1 | 0 | how far the key is down, mixing the up bake toward the down one |
| `room` | 0 to 2 | 1 | the room light's gain |
| `filter-colour` | a color | white | the body's own color. The room's light crosses the body twice, in and out, and a lamp's once, so a colored filter makes a pigmented key whose lamp light shows through it |
| `travel` | 0 to 8 logical units | 0 | how far the key's top moves down as it is pressed, beyond the bake's own sinking; at `press` 1 the key is laid that much lower in its box, its foot kept |
| `over-material` | 0 or 1 | 0 | draws the part's own material first, with the bake screened over it (below) |
| `inlay` | 0 or 1 | 0 | with `over-material: 1`, lays the bake over the face by its own coverage, as an object set into it, dark where it is dark; otherwise the bake is screened, adding light only |
| `turn` | 0 or 1 | 0 | lays the bake turned a quarter, its length down the part, so one bake serves a vertical and a horizontal scroll thumb; a turned bake carries no cap |

None of these is animated, so a change of state switches the look at once. A parameter
cascades among the rules that select the same primitive, so each rule names the
primitive. A pressable lit key, its lamps put out by a class:

```css
.lit-ok::part(face) { primitive: light-map; bake: dialog-ok; lamp-colour: #6fff89; lamp-power: 1; }
.lit-ok.lamp-off::part(face) { primitive: light-map; lamp-power: 0; }
.lit-ok:active::part(face) { primitive: light-map; press: 1; }
```

The legend-free bakes take the same parameters:

```css
.lit-button::part(face) { primitive: light-map; bake: key; lamp-colour: #ffb347; lamp-power: 1; }
.edge-lit::part(face) { primitive: light-map; bake: bezel; lamp-colour: #7fd8ff; lamp-power: 1; }
```

### Caps

`cap` lays a surface into a `key` or `candy` bake's flat top, under the control's text,
keeping the bake's chamfers and sidewalls with their lamp light. On another bake `cap`
draws nothing.

| Parameter | Values | Default | Effect |
|---|---|---|---|
| `cap` | `none`, `glass-cloud` | `none` | `none` leaves the bake's own top; `glass-cloud` is a glass key's two bands, the upper falling to a midline step and the lower rising |
| `cap-colour` | a color | white | the cap's color |
| `cap-cloud` | 0 to 1 | 1 | how clouded the cap is |
| `cap-gloss` | 0 to 1 | 0.6 | the gloss over the cap's upper part |
| `cap-gloss-height` | 0 to 1, a share of the cap's height | 0.46 | how far down the gloss reaches |
| `cap-bands` | 0 to 2 | 1 | the strength of the glass bands: 0 none, 1 as measured |
| `cap-cloud-scale` | 4 to 128 logical units | 28 | the cloud's coarsest cell |
| `cap-press-shade` | 0 to 1 | 1 | how far a pressed cap darkens and its bands turn over: 1 fully, 0 not at all |
| `cap-lamp` | 0 to 1 | 0 | the share of the lamps' light that shows through the cap, screened over it; at 0 the cap keeps its own surface and only the key's walls are lit |

`press` sinks the cap with the key, its bands turning over and its gloss dimming.

### Over a material

A part draws one primitive, so a bake cannot be layered over a material primitive's face.
`over-material: 1` draws that face first: the part's own material, as
`primitive: material` would draw it for the part's family (its fills, `surface-finish`,
shadows, glows, border and keylines), with the bake screened over it. Light only adds,
so where the bake is dark the material shows unchanged, and where it is lit the face
brightens toward the lamp's light. With the bezel, whose light falls off from the rim
inward, the edge light lies round the border and fades across the face. The material's
fields come from the rules that set them for the control.

The light map's raster reaches 8 units past the part on every side, as the material's
does, for the material's outer shadows and glows; with `over-material: 0` that margin is
clear. The material's bake and the light map's count together against the one bake
budget, and a part past it is drawn by the built-in recipe. Glossy keys with lit edges:

```css
:family(button) { background: linear-gradient(to bottom, #fbfbff, #e4e2f0); border-radius: 4px; surface-finish: 0.55; }
@media (prefers-color-scheme: dark) { :family(button) { background: linear-gradient(to bottom, #3a3a48, #2a2a36); } }
button:family(button)::part(face) { primitive: light-map; bake: bezel; over-material: 1; lamp-colour: #48aa32; lamp-power: 0.35; }
button:family(button):hover::part(face) { primitive: light-map; lamp-power: 0.9; }
```

## Texture generators

A primitive can be a texture generator. It evaluates every device pixel of a part (a
background, or a layer above it) from the pixel's position, the window's exact display
scale and its parameters, straight into the part's raster, which is then composited as
any part and its shadows are. The control painting the part supplies only what the theme
cannot know (`PartPaint::generator`): a few numbers it moves, a color the application
chose, the content it shows. The window keeps the raster until a parameter, the size,
the scale or those inputs change, never per frame.

A generator's noise is a hash of the pixel's position, or of the cell of a lattice set in
logical units that the pixel covers, never a repeating tile, so nothing repeats however
large the part, and a grain set in logical units keeps its size on every display. A
control whose inputs fix the raster marks them shareable, and at rest every part of an
identical request shares one raster.

The LCD controls are drawn this way, by four generators: `lcd-film` (the backing and its
lamp; `grain-size` in logical units), `lcd-ink` (the lattice, the dots' shadow and the
dots, or a gauge's scale), `lcd-needle` and `lcd-glass`. Each part's rule sets its
generator's numbers, but a pane is drawn in one raster (the film draws the ink and the
glass over itself, by their parts' settings) and a gauge in two (that face, and the
needle as a small sprite under the glass), so the controls hold a raster each and alike
ones share it:

```css
lcd-pane::part(backing), lcd-gauge::part(face) { primitive: lcd-film; grain: 0.05; grain-size: 0.5; lamp-colour: #6bdbd6; }
lcd-pane::part(dots), lcd-gauge::part(scale) { primitive: lcd-ink; pitch: 2; ghost: 0.03; }
lcd-gauge::part(needle) { primitive: lcd-needle; sweep: 58; }
lcd-pane::part(glass) { primitive: lcd-glass; style: window; }
```

A theme that selects no `lcd-film` and `lcd-ink` (and, for the gauge, `lcd-needle`)
leaves the LCD controls drawn plainly.

## Effects

`effect: <name>` names a registered effect program in kebab case, such as
`progress-woven-stripes`, or `none`. `effect-primary` and `effect-secondary` are the
effect's colors, each one color role (`role(<name>)`, never a literal), so effects follow
the palette in each color scheme and under forced high contrast.

- Given the effect registry (`ThemeCompileOptions::effects`,
  `ApplicationThemeConfig::effects`, filled by `built_in_effect_registry()`), a name the
  registry does not hold refuses the theme with E417 at the name.
- A user theme the process is started with (`--theme`, `GUI_FORMS_THEME_SHEET`) is checked
  against the process's installed registry (`install_built_in_effect_registry()`, which a
  program using the stock controls calls while it sets up) and refused the same way, the
  program's own theme staying. With no registry installed, only the names' form is
  checked, and the request's report says so.
- The control also checks the effect when it attaches it; a refused effect leaves the
  part to its primitive.

## See also

- [Theme properties](theme-properties.md)
- [Theme fills and gradients](theme-fills.md)
- [User themes](user-themes.md)

# Custom controls

GUI.Forms is a retained toolkit, and so is every program built on it: the
window keeps the controls, their state and their layout, and works only when
something changed. A control of your own takes part in the same model. This
page is the guide to writing one. Each section points to the page that
covers its subject in full.

The example used throughout is `LinkPage` in
{src}`examples/link_page`:
a scrolling page of wrapped paragraphs with links, painted by the control
itself. Its headless test, `gui_forms_link_page_example_tests`, runs with
the GUI.Forms tests.

## Look for an existing control first

Most programs need no control of their own. Before you write one, search:

- [Controls by function](../controls/generated/by-function) and the
  [API reference](../api/index), by what you want to show or edit;
- the headers, {src}`include/gui_forms/controls/`, for a name or a property
  (`rg -l "word_wrap" include/gui_forms/controls`);
- this guide's other pages, for a mechanism that already does the work
  ([Styled text](styled-text), [Content surfaces](content-surfaces),
  [Text engine](text-engine)).

Some controls that are easy to overlook:

| You want to show | Use |
|---|---|
| Pages of formatted text with links, sections, images and printing | [`HelpBook`](../api/generated/gui_forms.HelpBook.rst) |
| Styled text that wraps, editable or read only | [`RichTextBox`](../api/generated/gui_forms.RichTextBox.rst) |
| Plain text that wraps and scrolls | [`TextBox`](../api/generated/gui_forms.TextBox.rst) with `multiline` and `read_only` |
| A very large number of owner-drawn rows | [`VirtualRowsView`](controls.md#large-row-sets) |
| Drawing in one region, with no input of its own | [`DrawingSurface`](../api/generated/gui_forms.DrawingSurface.rst) |
| An application-owned bitmap with zoom and pan | [`RasterCanvas`](../api/generated/gui_forms.RasterCanvas.rst) |
| Stock controls composed into one unit | `UserControl` ([Extension objects](../dev/architecture.md#extension-objects)) |

Write a control when you can say why none of these fits. If one nearly
fits, extend it in GUI.Forms rather than adding a second control to your
program.

## The model

A control has three layers:

1. **Inputs**: its properties and content, and what the window gives it:
   the size from `arrange`, the font, the text engine, the scale.
2. **Kept layout**: everything derived from the inputs (lines, positions,
   hit rectangles), computed when an input changes and kept until one
   changes again.
3. **Readers**: paint, hit testing, hover, tooltips and accessibility read
   the kept layout. They compute nothing that the layout already holds.

The window follows the same model one level up: a write marks what it
dirties, and the next flush measures, arranges and paints only that
([Retained tree](retained-tree.md#state-is-retained-events-report-change),
[Update scopes and dirtiness](update-scopes-and-dirtiness),
[Painting and damage](painting-and-damage)).

## Keep the layout, keyed by its inputs

Put every input the layout depends on into one key, compare it on entry,
and return when nothing changed. This function is the only place the
control flows its text:

```cpp
void LinkPage::ensure_layout(const double flow_width) {
    const LayoutKey key = current_key(flow_width);
    if (laid_out_ && key == layout_key_) return;
    ++flow_count_;
    // ... flow every paragraph into lines_, pieces_ and links_ ...
    layout_key_ = key;
    laid_out_ = true;
}
```

`LayoutKey` holds the content revision, the flow width, the effective font
(`text_font`), the window's text metrics provider and its scale. A setter
that changes the content increments the revision and invalidates, so the
next arrange flows again; nothing else does. `TextBox::ensure_multiline_layout`
({src}`src/controls/panel/text_box/text_box_scroll.cpp`) and
`RichTextBox::ensure_layout` ({src}`src/controls/panel/rich_text_box/rich_text_box_layout.cpp`)
follow the same pattern.

Paint with the font the layout was made with (the key's), so the painted
text matches the measured text.

## What each hook may change

[Retained layout](layout.md#retained-layout) states the rule and what the
window does with a control that breaks it, and
[Custom layout](layout.md#custom-layout) describes `measure` and `arrange`.
Around those hooks, a control of its own follows two more:

- A setter or command changes its input and marks what that dirties:
  `invalidate`, or `invalidate_declared` for a property.
- A pointer move reads the kept layout at `location` and changes only
  interaction state (the hovered part), and only on a real change.

Repaint as little as you can. `invalidate(Rect)` repaints a rectangle,
`invalidate(Dirty::paint)` the control, and `Dirty::arrange` or
`Dirty::measure` also lay it out again. `LinkPage` repaints the two links a
hover change touches and nothing else.

## Coordinates

`MouseEventArgs::location` is the pointer in the control's own coordinates:
hit-test with it. `window_position` is the same point in window coordinates,
for work at window level such as placing a popup
([Mouse events](mouse-events)). A scrolling control converts `location` to
content coordinates with the viewport's origin and the scroll position:

```cpp
const gui_forms::Point origin{viewport.x - scrolled.x, viewport.y - scrolled.y};
const gui_forms::Point content{local.x - origin.x, local.y - origin.y};
```

`absolute_bounds`, `window_frame` and `point_from_window` read arranged
geometry, which can flush pending layout first
([Layout](layout.md#coordinates-and-units)). Keep them out of handlers that
run on every pointer move.

## Scrolling children you arrange

A `ScrollableControl` with an `arrange` of its own, which places its children
itself, keeps the scroll copy when that arrange:

- calls `arrange_scroll_viewport(client_size, measured_content)` to set the
  viewport, the bars and the scroll range;
- places each child at its unscrolled slot plus
  `scrolled_slot_shift(scroll_position())`.

A scroll step then moves the children's pixels by a copy where the surface
accepts one, and repaints only the exposed band and the bars, as
`ScrollableControl::arrange` does. An arrange that calls neither
`arrange_scroll_viewport` nor `ScrollableControl::arrange` repaints the whole
viewport on every step.

## Scrolling content you paint

Derive from `ScrollableControl` and set `auto_scroll`. Then:

- Return `true` from `paints_scrolled_content`, so a scroll repaints the
  viewport instead of moving children's pixels.
- Return the size of what you paint from `painted_content_extent`, read from
  the kept layout. The base `arrange` scrolls over it, shows the bars and
  keeps the scroll position across arranges; the control never sets the
  position from its own `arrange`.
- In `arrange`, bring the layout up to date first, then call
  `ScrollableControl::arrange`. Text that wraps flows at the viewport's
  width, which the vertical bar narrows: when the viewport width after the
  base arrange differs from the width you flowed at, flow once more and call
  the base again. `LinkPage::arrange` remembers the room the bar took, so a
  steady arrange flows nothing and a resize flows once.
- Paint only what the damage and the viewport cross. Keep lines in content
  order and find the first visible one with a binary search
  (`std::upper_bound`), as hit testing does.

For many separate rows rather than one document, use `VirtualRowsView`: it
measures and paints only the rows near the viewport
([Large row sets](controls.md#large-row-sets)).

## Reading your look

Read a look from the resolved product, not from the theme. The calls are
in {src}`include/gui_forms/control/product/resolved_product.hpp`, namespace
`gui_forms::product`, and take your control:

- `floor_recipe(*this, role, context)`: the family's recipe before rules;
- `part_recipe(*this, role, context[, states[, part[, control_type]]])`: the
  recipe with your control's rules in place;
- `part_font(*this, own[, part, states])` and `typography(*this)`: fonts;
- `part_plan(*this, part)`: what the {term}`theme engine` would draw for a part;
- `structure(*this)`, `scroll_arrows(*this)`, `accent_colour(*this, index)`,
  `accent_ramp_size(*this)` and `basic_style(*this)`: the theme-wide values;
- `declares_clarity`, `content_effect` and `canvas_look`;
- `part_value(*this, part, name[, states])`: a style property your type
  registered ([below](#style-properties-of-your-own)).

They answer what `effective_theme()` would, resolved for your control. No
stock control asks `effective_theme()` for a look.
`product::theme_of(*this)` returns the theme itself. Use it only for the
theme's own work, such as compiling a sheet against it, or as the identity
you key a kept result by.

## Paint parts from the declaration

A control that declares an anatomy publishes its parts from
`publish_part_geometry` and its states from `anatomy_states`. Paint from
the same declaration: read each part's rectangle and states from
`parts()`, through `drawn_bounds()` and `drawn_state_set()`, give each
`PartPaint` its key, and declare it from your constructor:

```cpp
MyControl::MyControl(StableId id) : Control(std::move(id)) {
    paint_declared_parts(typeid(MyControl));
}
```

Where the routine draws a part somewhere other than where it publishes it
(a thumb drawn in a track's coordinates), set `drawn` and `drawn_states` on
the part's record in `publish_part_geometry`; nothing else reads them.
Under `GUI_FORMS_DIAGNOSTICS=published-checking` each part entry your specification
stores is compared with the declaration, and an unkeyed part or a
difference stops the process. The declaration holds for exactly the type
named, as `follow_framework_states` does.

## Style properties of your own

A theme reaches your control through the shared properties of its parts.
For a value only your control understands (a gauge's sweep, a tank's wall
thickness, a tick count), register a style property on the type. It is a
CSS custom property, written with its `--`, registered with a kind, as
CSS's `@property` registers one; the registration is in the anatomy, never
in a sheet. The `--` keeps your names apart from every property GUI.Forms
defines.

```cpp
constexpr std::array<std::string_view, 3> head_shapes{"flat", "dished", "hemispherical"};
constexpr std::array<StylePropertyDeclaration, 4> tank_properties{{
    {.name = "--wall-thickness", .kind = StylePropertyKind::length,
     .minimum = 1.0, .maximum = 12.0, .initial_number = 2.0, .use = StylePropertyUse::arrangement},
    {.name = "--level-marks", .kind = StylePropertyKind::integer,
     .minimum = 0.0, .maximum = 20.0, .initial_number = 4.0},
    {.name = "--head-shape", .kind = StylePropertyKind::choice,
     .choices = head_shapes, .initial_choice = 1U},
    {.name = "--liquid-colour", .part = "liquid", .kind = StylePropertyKind::colour,
     .initial_colour = Color::rgba(0x30, 0x80, 0xc0, 0xff)},
}};
// ControlAnatomy{..., .style_properties = tank_properties}
```

| Kind | Sheet value | `StyleValue` field |
|---|---|---|
| `number` | a number in the range | `number` |
| `length` | `px` or `em` (of the ui text size); held to the range | `number`, logical units |
| `angle` | `deg`, `rad` or `turn` | `number`, degrees |
| `integer` | a whole number in the range | `number` |
| `colour` | any color form, `role()` and application roles included | `colour` |
| `choice` | one of the keywords | `choice`, a position |
| `boolean` | `true` or `false` | `boolean` |

`validate_control_anatomy` refuses a name that is not `--` and a kebab-case
name, an engine input's name, a duplicate for the same part, a part the
anatomy does not declare, an empty or inverted range, an initial value
outside it, a choice with no keywords or a repeated one, `animatable` on an
integer, choice or boolean, and more than 32 properties.

Themes define them as any custom property. A definition in a rule whose
subject is your type, and the registered part, is checked against the kind
when the sheet compiles (after `var()`): a wrong kind is `E402`, out of
range `E403`, a unit the kind does not take `E404`, an unknown keyword
`E406`. The same name in a rule that does not name your type stays an
untyped custom property. Inline styles (`set_inline_style("--level-marks:
3")`), a composite's `<look>`, user themes and `!important` follow the
cascade every property follows.

```css
process-tank { --wall-thickness: 3px; --level-marks: 5; --head-shape: dished; }
process-tank::part(liquid) { --liquid-colour: role(plant-liquid); }
process-tank::part(liquid):state(high-level) { --liquid-colour: role(plant-warning); }
```

Read the winner from your routine:

```cpp
const StyleValue marks = product::part_value(*this, "", "--level-marks");
const StyleValue liquid = product::part_value(*this, "liquid", "--liquid-colour");
```

`part_value` answers for your published states, or for `states` when you
pass them; `authored` is false where no rule defines the name and the
registered initial value stands. The answer is kept with your other
resolutions and is current under the same marks: a theme change, a class
or inline-style change, a state change. A name your type did not register
for that part is your bug and fails fast. Under
`GUI_FORMS_DIAGNOSTICS=published-checking` a kept answer is compared with a fresh one.

`use` says what a change owes. `paint`, the default, repaints. `arrangement`
measures and arranges again, as a change of your resolved font does; such
a property may be defined only by a rule naming no state, because a state
changes without a layout (a definition in a state rule is dropped with
`W107`). Read an arrangement property in `measure` and `arrange` and keep
the layout keyed by it, as you key it by the font.

A property registered `animatable` (number, length, angle, color) may be
moved by a transition, written as any transition is:

```css
process-tank::part(liquid) { transition: --liquid-colour 200ms ease-out; }
```

When the value `part_value` answers for your published states changes
(a state, a class, a theme), it moves from the value last answered to the
new one on the window's motion clock, on the curve of the rule that
matches the new states. Each step marks your control's paint (a layout
too for an `arrangement` property); you are described again and read the
moving value. The move lands exactly on the new value, and its last step
is the last mark: a control at rest has nothing on the clock. Numbers move
along the curve; colors cross-fade in premultiplied sRGB, as
`transition: face` composites. Reduced motion and an occluded window make
it land at once; the application's ambient-motion switch does not stop it,
as it stops no transition. The form taking `states` answers the resolved
value, never a moving one. A transition naming a property the rule's type
does not register for the part, or registers without `animatable`, is
refused (`E405`).

Under forced high contrast a color is the palette's, as a primitive's
color parameter is: a `role()` color (an application role through its
fallback) takes the color of its role's side, and a literal or the
initial value takes the state's plate. `StyleValue::origin` holds the
role it was written with, so a routine drawing the color as an edge or
text can map it itself with `high_contrast_colour(origin, position,
state, selected, high_contrast_palette_of(context))`, which draws in the
host's palette where it reports one.

## Primitives of your own

A program draws a part its own way by deriving `EnginePrimitive` and
registering it. Start the registry from the built-in one, so every
built-in primitive stays available and none of yours takes a built-in's
name (`duplicate_name`):

```cpp
PrimitiveRegistry primitives = builtin_primitive_registry();
static_cast<void>(primitives.register_primitive(scale_arc));
install_primitive_registry(&primitives);       // user themes, own sheets, looks
ApplicationConfig config{};
config.theme.primitives = &primitives;          // the program's packages
```

The registry outlives every theme compiled against it. A registry that
does not start from the built-ins fails fast. Sheets select the primitive
with `primitive:` and set its parameters by name, as the built-in ones.
Descriptor checks, cost bounds and limits are unchanged. A control's own
sheet (`set_theme_sheet`) compiles with the program theme's control types
and your own, the installed effects and these primitives.

## Declarations tools can read

Tools that do not run your program read a control declarations file:
`write_control_declarations(source)`
(`gui_forms/engine/control_declarations/control_declarations.hpp`) writes
your types (parts, states, item systems, style properties), your
primitives' descriptors, your effects (beside the built-in ones) and the
values you publish as text; `read_control_declarations` reads it back. Write it from a small build step and commit or generate it, then:

```cmake
gui_forms_add_theme_check(my_app themes/plant CONTROLS my_app.controls)
gui_forms_add_form_schema(my_app TYPES ... CONTROLS my_app.controls)
```

The theme check then compiles packages naming your types, properties,
primitives, effects and published values as your program will (a declared
primitive is checked by name and parameter, and draws nothing there; an
effect is checked by name, `E417`, as the compile checks it, and is
registered as a stand-in the check cannot verify: verification is a
record in your binary, so the registry counts it unverified and writes its
one line about that to standard error, which is not a finding); the form schema lists each type's
style properties. A composite declares its own with
`<style-property name="--thumb-travel" part="thumb" kind="length"
minimum="0" maximum="64" initial="16"/>` beside `<part>` and `<state>`;
its lock gains `style thumb.--thumb-travel length`, and the kind may not
change within a major version.

A registered value that reads an engine input or a published value
produces `E405`. Use a supported [custom property](theme-language.md#custom-properties)
for the part.

## Following the framework's states

Your paint routine runs in the frame's {term}`describe step <describe>`, when your control owes its
description and is shown
([Painting and damage](painting-and-damage.md#specifying-and-presenting)).
A hover, a focus change, the focus cue and an enablement change record a
state mark. If what your routine draws depends only on your own state and
on those facts, declare it from your constructor:

```cpp
MyControl::MyControl(StableId id) : Control(std::move(id)) {
    follow_framework_states(typeid(MyControl));
}
```

Then the frame presents a specification your control already described
in the new states, and your routine runs only for states it has not
described. The declaration holds for exactly the type named: a class derived from
yours does not follow until it declares so too. A type whose look on an
enablement change is more than its states (a glow that restarts) calls
`decline_enablement_following()` as well.

Declare it when all of these hold:

- your routines, and everything they and `visual_outsets` call, read
  pointer over and focus from the framework's facts
  (`pointer_over_in_surface()`, `focused_in_surface()`,
  `surface_focus_cue_visible()`, `base_anatomy_states()`), never from
  members your own handlers keep;
- your pointer-enter, pointer-leave and focus handlers do not invalidate
  paint (they may invalidate semantics);
- your routines read no clock and run no application code.

A setter that changes only your published states (pressed, checked,
selected) calls `invalidate_states()` instead of `invalidate(Dirty::paint)`.
It records a state mark, decided once at the frame's {term}`settle step <settle>` from your final
states, so a release and a check in one click are one decision. A write
that changes anything else your routine reads (a value, a text, a hover
between your own parts, a motion it starts) is a paint mark. Run your tests
with `GUI_FORMS_DIAGNOSTICS=published-checking`: a remembered specification is then
checked against the routine run again, and a difference stops the process.

## Rows that scroll

A list that paints many rows lets a scroll keep the rows it already
specified. Open a `PartItemScope` around each row in the routine, naming
the row and its rectangle, and ask `keep()` before drawing anything in it:

```cpp
for (std::size_t row = first; row < last; ++row) {
    const gf::Rect bounds = row_bounds(row);
    gf::PartItemScope scope(painter, *this, gf::PartItemIdentity{row, revision_}, bounds);
    if (scope.keep()) continue;
    paint_row(painter, row, bounds);
}
```

A scroll that changes only which rows are shown and where records
`mark_items_moved()`, not `invalidate(Dirty::paint)`. A scroll that also
changes a row (the hot row under the pointer) is a paint mark, and every row
is drawn; `ListBox`'s top-index write shows both. `keep()` decides once: it appends the kept
piece, so ask it before drawing; asked later it answers false, and under
published checking it stops the process. Scopes do not nest. Name a row by
an identity that stays with its content, and give the list's revision when
a row's content can change in place.

A `VirtualRowsView` draws your rows through its `paint` delegate
(`VirtualRowPaint`). Key every part your delegate paints on the view by the
row: `PartKey{part, request.stable_id, row index}`, as the view keys its own
row parts. `request.stable_id` is the row's identity, borrowed for the call.
Under published checking an unkeyed part drawn on a view that paints its
declared parts stops the process.

## When your routines run

Your paint routines (`on_paint_background`, `on_paint`, `on_paint_overlay`)
run in the frame's describe step, never while the window draws. What
`on_paint_overlay` draws lies beneath your control's children unless your
class answers `paints_overlay` with true, for its whole life: it is then
drawn above them, and `overlay_hit_rectangles` names where it takes the
pointer before them. The routines run:

- once a frame at most, and only when your control owes its description
  and is shown;
- in your control's own coordinates, over its whole bounds, at the
  window's scale times its frame's;
- before the region to repaint is known: do not read the damage, and keep
  nothing of the painter you are given;
- with committed geometry: a geometry read from a routine lays nothing out.

A mark your routine makes (an `invalidate`, a `schedule_paint`, a paint you
request) is owed to the next frame. A routine that throws leaves your
control's last description on screen and its debt in place.

Nothing of your control runs while the window draws: not a routine, not a
virtual, not the theme engine on its behalf. The frame draws the chunk your
routines recorded.

## Marks you make

- `invalidate(Dirty::paint)` says your drawing may have changed anywhere.
  Your control is described again, and the region is where the old and the
  new chunk draw.
- `invalidate(Rect)` says the change lies inside the rectangle, in your
  coordinates. The rectangle is the region; nothing outside it is
  repainted. Name every pixel your change can touch, a glyph's ink and an
  antialiased edge included. Under `GUI_FORMS_DIAGNOSTICS=published-checking` the
  window compares your old and new chunks outside the rectangle and stops
  the process when they differ.
- `invalidate_states()` says only your published states changed
  ([Following the framework's states](#following-the-frameworks-states)).
- `mark_items_moved()` says a scroll moved your rows and changed none
  ([Rows that scroll](#rows-that-scroll)).
- A write that changes what your parts are made of (classes, inline style,
  look, fonts, colors) is a style mark: your kept look is resolved again.
  The stock setters make it; your own setter for such a fact calls
  `invalidate(invalidation::content)`.

## What makes a picture new

The window compares your new chunk with the old one. They are equal when
they record the same commands with the same arguments, in the same order,
under the same state, and their shared payloads draw the same:

- a part raster by its content digest (extent, scale and bytes);
- a material, a group effect and batched marks by value;
- a prepared text by its key, its bytes and its layout authority;
- an image by its ID and its revision in the registry (replacing, updating
  or patching an image advances its revision);
- a live surface by identity.

An equal picture damages nothing and paints nothing. A mark whose
description comes out equal costs the routine run and no pixels. Draw from
your state alone, so that equal state gives equal commands.

## Geometry reports

`visual_outsets` and `child_viewport_rectangle` are published: the settle step
samples them at your control's marks, at its arrange and after its routines
run, and the window's {term}`presenter` reads the sample. An override's answer may change
only together with a mark on the control (an `invalidate` of any kind) or
with its arranged size. An answer that changes on a state of your own
without a mark is a bug; under published checking the sample is compared
with the answer while painting and a difference stops the process. A type
whose outsets depend on the window's client size declares
`outsets_follow_window(typeid(MyControl))`, and read your place in the
window from `committed_window_frame()`, which never lays out.

## What costs what

- **Flowing text shapes it.** The cost grows with the text, so flow when an
  input changes and never in paint or a pointer handler.
  `lay_out_paragraph` wraps a paragraph at about two shapings a line into
  storage you own and reuse (`ParagraphBuffers`)
  ([Paragraph layout for owner-drawn rows](text-engine.md#paragraph-layout-for-owner-drawn-rows)).
- **Measuring text in paint shapes it again.** The renderer keeps a bounded
  set of recent text layouts (2,048), which a long page's text does not fit
  in. Measure once, in the layout, and keep the widths.
- **Geometry reads can lay out.** See [Coordinates](#coordinates).
- **Allocation.** Reserve storage for the largest input and reuse it; do not
  allocate per line or per paint.
- **Paint is cheap when it only draws kept geometry** for the visible part.

## Prove it with the counters

Claims about cost are checked with numbers, not by reading code
([Reading the counters](update-scopes-and-dirtiness.md#reading-the-counters)).
`Window::metrics_snapshot()` returns `measure_passes`, `arrange_passes`,
`controls_measured`, `controls_arranged` and `read_barrier_flushes`, among
others. Test the largest content your program ships, with four checks:

- **Pointer motion.** Scroll to the middle and move the pointer 100 times
  over the control. `measure_pointer_motion`
  ({src}`include/gui_forms/layout/diagnostics/pointer_motion_probe.hpp`) does both and
  returns what the moves cost; a retained control answers
  `lays_out_nothing()`.
- **Scroll.** Wheel and `scroll_to` move the view and flow nothing.
- **Resize.** A new width flows once; a second layout at the same size, or a
  new height alone, flows nothing.
- **Hover and click.** They change the hovered part and repaint, and land on
  the right part with the control away from the window's origin.

Each check also asserts that `layout_diagnostics()` is empty. From
`gui_forms_link_page_example_tests`:

```cpp
(*scene).scroll_to_middle();
const std::uint64_t flows = page.flow_count();
const PointerMotionCost cost = measure_pointer_motion(*(*scene).window, (*scene).page_area(), 100U);
require(cost.lays_out_nothing(), "100 pointer moves over the scrolled page lay out nothing");
require(page.flow_count() == flows, "and flow no text");
```

## The example

{src}`examples/link_page` holds the control (`link_page.hpp`, `link_page.cpp`), a
generated document (`sample_document.cpp`) and a program that opens it:

```sh
cmake -S examples/link_page -B build/link-page -DCMAKE_PREFIX_PATH="$PWD/build/install" \
  -DGUI_FORMS_EXAMPLE_NATIVE=ON
cmake --build build/link-page
build/link-page/link_page
```

The headless test, `tests/link_page_example_tests.cpp` in the tests
repository, runs the four checks above over 2,000 paragraphs. The SDK
installs the control's sources at `share/GUIForms/reference/link_page`
(`GUIForms_REFERENCE_DIR`); programs made from the devkit's app template
compile them from there and run the same checks in their own tests.

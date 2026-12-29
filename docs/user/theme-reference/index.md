(theme-reference)=
# GUI.Forms theme reference

This reference is the exact catalog of the GUI.Forms theme language: every form a sheet
may write, every limit, and every diagnostic, each with the code that refuses or drops
what is not admitted. It is taken from the compiler's code, and every example on its
pages is compiled with `gui_forms_theme_check`. [GUI.Forms theme
language](../theme-language.md) and its pages are the guide: they explain what themes
are for and how to write one. Come here for the precise rule.

## Notation

Grammar is written in an EBNF form, in `text` blocks:

| Written | Means |
|---|---|
| `"@media"` | the characters as written; keywords match in any ASCII case where the page says so |
| `name` | a form defined on the same page or named in its table |
| `a b` | `a` then `b`; whitespace and comments may stand between any two tokens |
| `a \| b` | `a` or `b` |
| `[ a ]` | `a` or nothing |
| `{ a }` | `a` any number of times, none included |
| `( a b )` | a group |
| `a \|\| b` | `a`, `b`, or both in either order |
| `number{20}` | exactly 20 of them |
| `color`, `length`, `angle`, `time`, `percentage` | the value forms of [GUI.Forms theme values](values.md) |

Every page uses these terms:

- **Refused**: an error (E). The whole theme is refused and the theme in use stays.
- **Dropped**: a warning (W). One declaration, selector, rule or block is left out and the
  rest applies.
- An output line is what `gui_forms_theme_check` prints for a package whose sheet is
  `sheet.theme.css`, without the package's directory before the file name
  ([The printed line](diagnostics.md#the-printed-line)). A valid example prints nothing.

## Pages

| Page | Holds |
|---|---|
| [Syntax](syntax.md) | source text, tokens, sheet structure, inline styles, the limits, one entry per at-rule |
| [Selectors](selectors.md) | the selector grammar, every simple selector, the refused selectors, specificity and the cascade |
| [Values](values.md) | units, numbers, colors, expressions, images, gradients, timing functions, `var()`, the CSS-wide keywords |
| [Palette](palette.md) | the `:root` palette, the 26 built-in color roles, application roles, color schemes, reserved colors |
| [Properties](properties.md) | every property: its grammar, initial value, where it applies, and its diagnostics |
| [Primitives](primitives.md) | every built-in primitive and its parameters |
| [Not in the language](not-in-the-language.md) | what browser CSS writes that the language refuses or drops, and what to write instead |
| [Diagnostics](diagnostics.md) | every theme diagnostic code |

## A complete sheet

```css
/* 1. The palette: roles and their colors, light, then dark. */
:root {
  color-scheme: light dark;
  ink-on-paper: #1b1b1b on #ffffff;
  ink-on-chrome: #1b1b1b on #f3f3f3;
  chrome: #f3f3f3;
  ordinary-line: #c8c8c8;
  focus: #0067c0;
  color-roles: key-ink from ink-on-chrome;
  key-ink: #003a70 on #e8f1fb;
  --key-radius: 4px;
}
@media (prefers-color-scheme: dark) {
  :root {
    ink-on-paper: #f0f0f0 on #1f1f1f;
    ink-on-chrome: #f0f0f0 on #2b2b2b;
    chrome: #2b2b2b;
    ordinary-line: #5a5a5a;
    key-ink: #cfe3f7 on #12263a;
  }
}

/* 2. A control's parts, read from roles. */
button::part(face) {
  background-color: role(chrome);
  border: 1px solid role(ordinary-line);
  border-radius: var(--key-radius);
  transition: opacity 120ms ease-out, scale 200ms cubic-bezier(0.2, 0, 0, 1);
}
button::part(face):hover { scale: 1.02; }
button::part(face):active { opacity: 0.85; }
button::part(label) { color: role(ink-on-chrome); font: ui; }

/* 3. A class, a custom state and an ancestor. */
tool-strip > button.toolbar-key::part(face) {
  background-image: linear-gradient(to bottom, #ffffff, role(chrome));
}
button:state(danger)::part(label) { color: role(key-ink foreground); }

/* 4. A primitive whose parameter follows the pointer. */
button.toolbar-key::part(face) {
  primitive: bulge;
  amplitude: clamp(0, var(--pointer-x) / 16px, 1);
}

/* 5. Motion that plays once, and a plainer look for reduced motion. */
@keyframes arrive {
  from { opacity: 0; translate: 0 4px; }
  to { opacity: 1; translate: 0 0; }
}
group-box::part(caption) { animation: arrive 180ms ease-out; }
@media (prefers-reduced-motion: reduce) {
  button::part(face) { transition: none; }
  group-box::part(caption) { animation: none; }
}
```

What each part does:

1. **The palette.** One unconditional `:root` block declares the roles; the one under
   `@media (prefers-color-scheme: dark)` gives the dark variant, which
   `color-scheme: light dark` announces. `color-roles` adds an application role,
   `key-ink`, which forced high contrast treats as `ink-on-chrome`. `--key-radius` is a
   custom property ([Palette](palette.md)).
2. **Parts.** `button::part(face)` styles every button's face; a state pseudo-class
   narrows it to a state. Colors are read with `role()`, so forced high contrast can
   replace each by its meaning. A pair role in `color` gives its foreground
   ([Selectors](selectors.md), [Values](values.md#colors)).
3. **Classes, states and ancestors.** `tool-strip > button.toolbar-key` reaches buttons of
   one class inside a tool strip. `:state(danger)` is the button's own custom state.
4. **A primitive.** `primitive: bulge` selects a painter; `amplitude` is one of its number
   parameters, here an expression that reads the pointer, the one place an expression may
   read an input ([Values: expressions](values.md#expressions),
   [Primitives](primitives.md)).
5. **Motion.** Transitions name each property they move; `@keyframes` play once through
   `animation`. Under reduced motion both are switched off.

The sheet compiles with no diagnostic onto the default base, `gui-theme`.

```{toctree}
:maxdepth: 1

syntax
selectors
values
palette
properties
primitives
not-in-the-language
diagnostics
```

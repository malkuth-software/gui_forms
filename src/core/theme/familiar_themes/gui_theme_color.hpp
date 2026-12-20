#pragma once

#include <string_view>

namespace gui_forms::detail {

// The Color treatment is appended after the package has passed its
// integrity checks. Dimensions, hit targets and timing stay in the package.
inline constexpr std::string_view gui_theme_color = R"css(
/* In Color, the accent chart takes over the choice ink. The neutral
   client, group paper and geometry are shared with Depth. */
* { --tint: env(palette-accent, #326cb4); }
:root {
  button-edge: #696f80;
  scroll-hot-edge: oklch(from var(--tint) 0.545 0.093 h);
  accent-input: env(system-accent, #326cb4);
  accent-family: var(--tint);
  choice-mark: oklch(from var(--tint) 0.477 0.141 h);
  choice-shade: oklch(from var(--tint) 0.933 0.035 h);
  text-band: oklch(from var(--tint) 0.590 0.158 h / 0.34);
  rail-start: oklch(from var(--tint) 0.802 0.060 h);
  selection-line: oklch(from var(--tint) 0.505 0.139 h);
  hot-edge: oklch(from var(--tint) 0.531 0.129 h);
  down-edge: oklch(from var(--tint) 0.379 0.107 h);
  tab-active-edge: oklch(from var(--tint) 0.521 0.082 h);
  rating-mark: oklch(from var(--tint) 0.464 0.137 h);
  frame-edge: oklch(from var(--tint) 0.634 0.046 h);
  folder-shadow: oklch(from var(--tint) 0.35 0.073 h / 0.38);
}
@media (prefers-color-scheme: dark) {
  :root {
    button-edge: oklch(from var(--tint) 0.635 0.085 h);
    neutral-edge: oklch(from var(--tint) 0.506 0.049 h);
    choice-mark: oklch(from var(--tint) 0.826 0.107 h);
    choice-shade: oklch(from var(--tint) 0.395 0.072 h);
    text-band: oklch(from var(--tint) 0.681 0.128 h / 0.41);
    rail-start: oklch(from var(--tint) 0.362 0.044 h);
    selection-line: oklch(from var(--tint) 0.735 0.120 h);
    hot-edge: oklch(from var(--tint) 0.835 0.125 h);
    down-edge: oklch(from var(--tint) 0.680 0.104 h);
    tab-active-edge: oklch(from var(--tint) 0.754 0.074 h);
    rating-mark: oklch(from var(--tint) 0.826 0.107 h);
  }
}
@media (prefers-color-scheme: light) {
  ribbon::part(tab-rail) { background: role(rail-start); }
  ribbon::part(command-plane) {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.978 0.013 h),
      oklch(from var(--tint) 0.949 0.025 h) 36%,
      oklch(from var(--tint) 0.907 0.039 h) 72%,
      oklch(from var(--tint) 0.822 0.068 h));
    box-shadow: inset 0 -1px 0 role(frame-edge), 0 1px 1.5px #182b4340, 0 4px 6px #1b27333b;
  }
  ribbon::part(tab) {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.757 0.061 h), oklch(from var(--tint) 0.824 0.051 h) 72%);
    taper: 5px role(frame-edge);
    edge-shadow: 10px role(folder-shadow);
  }
  ribbon::part(tab):hover { background: role(choice-shade); }
  ribbon::part(help-button), button.ribbon-help::part(face) {
    background: linear-gradient(to bottom, #fffefd, oklch(from var(--tint) 0.96 0.015 h) 46%,
        oklch(from var(--tint) 0.917 0.029 h) 51%, oklch(from var(--tint) 0.873 0.048 h));
  }
  ribbon::part(help-button):hover, button.ribbon-help:hover::part(face) {
    background: linear-gradient(to bottom, #ffffff, role(choice-shade) 46%,
        oklch(from var(--tint) 0.887 0.051 h) 51%, oklch(from var(--tint) 0.846 0.064 h));
    border-color: role(choice-mark);
  }
  ribbon::part(help-button):active, button.ribbon-help:active::part(face),
  button.ribbon-help:state(selected)::part(face) {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.813 0.046 h), role(choice-shade));
    border-color: role(choice-mark);
  }
  ribbon:disabled::part(help-button), button.ribbon-help:disabled::part(face) {
    background: #edf0f4;
    border-color: role(disabled-edge);
  }
  ribbon::part(tab):state(selected) {
    background: linear-gradient(to bottom, #ffffff, oklch(from var(--tint) 0.978 0.013 h));
  }
  h-scroll-bar::part(thumb), v-scroll-bar::part(thumb) {
    border-color: role(ordinary-line);
    keylines: role(chrome-highlight) oklch(from role(chrome-highlight) l c h / 0.21) oklch(from role(chrome-highlight) l c h / 0.27) role(chrome-highlight);
  }
  h-scroll-bar::part(thumb) {
    background: linear-gradient(to bottom, #ffffff, #e9eef4 50%, #d8dfe9);
  }
  v-scroll-bar::part(thumb) {
    background: linear-gradient(to right, #ffffff, #e9eef4 50%, #d8dfe9);
  }
  h-scroll-bar::part(thumb):hover {
    background: linear-gradient(to bottom, #ffffff, #e3eaf3);
    border-color: role(tab-active-edge);
  }
  v-scroll-bar::part(thumb):hover {
    background: linear-gradient(to right, #ffffff, #e3eaf3);
    border-color: role(tab-active-edge);
  }
  h-scroll-bar::part(thumb):active, h-scroll-bar::role(actuator):active {
    background: linear-gradient(to bottom, #a9b6c7, #cdd6e4 56%, #e7eef6);
    border-color: role(dark-line);
  }
  v-scroll-bar::part(thumb):active, v-scroll-bar::role(actuator):active {
    background: linear-gradient(to right, #a9b6c7, #cdd6e4 56%, #e7eef6);
    border-color: role(dark-line);
  }
  h-scroll-bar, v-scroll-bar { glyph-color: role(ink-on-chrome foreground); }
  track-bar::part(thumb) {
    background: linear-gradient(to bottom, #ffffff, #e9edf4 47%, #cbd3df 51%, #a5b1c4 69%, #526681);
    border-color: role(tab-active-edge);
  }
  h-scroll-bar::role(actuator):hover, v-scroll-bar::role(actuator):hover {
    background: role(choice-shade);
    border: 1px solid role(choice-mark);
  }
  /* A chalk-white material in the light, a quiet dark face at night.
     The rim light and contact shade reverse on press. There is no
     dotted exterior or metallic waist on the normal key. */
  :family(button)::role(face), button.navigation-key::part(face) {
    background: #fffefd;
    border: 1px solid role(button-edge);
    keylines: none;
    box-shadow: -1px -1px 4px #ffffff9c, 1px 2px 3px #2c365c2b;
  }
  :family(button)::role(face):hover, button.navigation-key::part(face):hover {
    background: role(choice-shade);
    border-color: role(choice-mark);
    box-shadow: -1px -1px 4px #ffffffcd, 1px 2px 3px #26365342;
  }
  :family(button)::role(face):active, button.navigation-key::part(face):active {
    background: oklch(from var(--tint) 0.895 0.031 h);
    border-color: role(choice-mark);
    keylines: none;
    box-shadow: inset 0 2px 3px #13183148, inset 0 -1px 0 #ffffff40, 0 1px 2px #ffffff60;
  }
  :family(accent-button)::role(face) {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.518 0.143 h), oklch(from var(--tint) 0.440 0.131 h));
    border-color: role(down-edge);
    keylines: none;
    box-shadow: -1px -1px 3px #ffffff90, 0 1px 0 #1b2e6190, 0 3px 4px #20305959;
  }
  :family(accent-button)::role(face):hover {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.536 0.151 h), oklch(from var(--tint) 0.464 0.143 h));
    border-color: role(choice-mark);
  }
  :family(accent-button)::role(face):active {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.382 0.114 h), oklch(from var(--tint) 0.498 0.138 h));
    box-shadow: inset 0 2px 3px #08143184, inset 0 -1px 0 #ffffff50;
  }
  :family(button)::role(face):disabled, :family(accent-button)::role(face):disabled,
  button.navigation-key:disabled::part(face) {
    background: #eff0f1;
    border-color: role(disabled-edge);
    box-shadow: none;
  }
}
@media (prefers-color-scheme: dark) {
  ribbon::part(tab-rail) { background: #191a1b; }
  ribbon::part(tab) { background: linear-gradient(to bottom, #212224, #303135 72%); }
  ribbon::part(tab):state(selected) { background: linear-gradient(to bottom, #494a4e, #393a3d); }
  ribbon::part(command-plane) { background: linear-gradient(to bottom, #393a3d, #27282a); }
  h-scroll-bar::part(thumb) {
    background: linear-gradient(to bottom, #616875, #525966 45%, #414755);
  }
  v-scroll-bar::part(thumb) {
    background: linear-gradient(to right, #616875, #525966 45%, #414755);
  }
  /* The action is identified by the luminous rim and contact shadow.
     All three button states use the same pigments for every hue. */
  :family(button)::role(face), :family(accent-button)::role(face) {
    background: #333444;
    border: 1px solid role(button-edge);
    keylines: none;
    box-shadow: -1px -1px 3px #dadafa2b, 1px 2px 3px #00000045;
  }
  :family(button)::role(face):hover, :family(accent-button)::role(face):hover {
    background: #3d3f4e;
    border-color: role(hot-edge);
  }
  :family(button)::role(face):active, :family(accent-button)::role(face):active {
    background: #292b37;
    border-color: role(hot-edge);
    box-shadow: inset 0 2px 3px #0c101c84, inset 0 -1px 0 #ffffff26;
  }
  :family(button)::role(face):disabled, :family(accent-button)::role(face):disabled {
    background: #292a2c;
    border-color: role(disabled-edge);
    box-shadow: none;
  }
  track-bar::part(thumb) {
    background: linear-gradient(to bottom, #c8cede, #abb6cc 55%, #667592 65%, #475775);
    border-color: role(scroll-edge);
  }
  :family(choice)::role(actuator), numeric-up-down::role(actuator), domain-up-down::role(actuator) {
    background: linear-gradient(to bottom, #494f65, #383d50);
  }
}
step-indicator::part(chip):state(selected) {
  background: oklch(from var(--tint) 0.49 0.132 h);
  border-color: role(choice-mark);
  box-shadow: inset 0 1px 0 #ffffff3a;
}
step-indicator::part(chip):checked {
  background: role(choice-shade);
  border-color: role(choice-mark);
}
step-indicator::part(divider):state(selected) { border: 1px solid role(choice-mark); }
step-indicator::part(glyph):checked { glyph-color: role(choice-mark); }
button:default::part(face) {
  box-shadow: 0 1px 0 #162d53ac, 0 3px 4px #152c4e63;
}
button:default:active::part(face) {
  box-shadow: inset 0 2px 3px #0c1e4385, inset 0 -1px 0 #ffffff7d;
}
button:default:disabled::part(face) { box-shadow: none; }
choice-group::part(selection),
:family(button)::role(face):state(selected), :family(command-button)::role(face):state(selected),
check-box::part(face):checked {
  background: role(choice-shade);
  border: 1px solid role(choice-mark);
  keylines: none;
  box-shadow: inset 0 1px 2px #33466138;
}
:family(button)::role(face):state(selected):active, check-box::part(face):checked:active {
  background: role(choice-shade);
  border-color: role(choice-mark);
  box-shadow: inset 0 2px 3px #22354c69;
}
rating::part(item):state(selected), rating::part(item):state(selected):hover {
  glyph-color: role(choice-mark);
}
:family(selection)::role(face):state(selected),
:family(selection)::part(row):state(selected),
:family(selection)::part(property-row):state(selected),
:family(selection)::part(cell):state(selected),
:family(selection)::part(cell-selection):state(selected) {
  primitive: material;
  background: role(choice-shade);
  border: none;
  border-radius: 4px;
  keylines: none;
  box-shadow: inset 2px 0 0 role(choice-mark);
}
:family(selection)::role(face):hover,
:family(selection)::part(row):hover,
:family(selection)::part(property-row):hover,
:family(selection)::part(cell):hover,
:family(selection)::part(cell-selection):hover,
:family(selection)::role(face):state(selected):hover,
:family(selection)::part(row):state(selected):hover,
:family(selection)::part(property-row):state(selected):hover,
:family(selection)::part(cell):state(selected):hover,
:family(selection)::part(cell-selection):state(selected):hover,
:family(menu-item)::role(selection):hover, menu-strip::part(menu-item):hover {
  primitive: material;
  background: transparent;
  border: 1px solid role(choice-mark);
  border-radius: 4px;
  keylines: none;
  box-shadow: none;
}
ribbon::part(command-face), ribbon::part(command-arrow), ribbon::part(group-button),
ribbon::part(tab-hover), ribbon-gallery::part(item-face), menu-strip::part(menu-item) {
  primitive: material;
  background: transparent;
  border: none;
  border-radius: 4px;
  keylines: none;
  transition: none;
}
ribbon::part(command-face):checked, ribbon-gallery::part(item-face):state(selected),
ribbon ribbon-gallery::part(item-face):state(selected),
tool-strip::part(item-face):checked, menu-strip::part(menu-item):open {
  primitive: material;
  background: role(choice-shade);
  border: 1px solid role(choice-mark);
  border-radius: 4px;
  box-shadow: inset 0 1px 1px #25466542;
}
ribbon::part(command-face):hover, ribbon::part(command-arrow):hover,
ribbon::part(command-face):checked:hover, ribbon::part(group-button):hover,
ribbon::part(tab-hover):hover, ribbon-gallery::part(item-face):hover,
tool-strip::part(item-face):hover {
  primitive: material;
  background: role(choice-shade);
  border: 1px solid role(choice-mark);
  border-radius: 4px;
  box-shadow: inset 0 1px 0 #ffffff98;
  transition: none;
}
ribbon::part(command-face):active, ribbon::part(command-arrow):active,
ribbon::part(group-button):active, ribbon::part(tab-hover):active,
ribbon-gallery::part(item-face):active, menu-strip::part(menu-item):active,
tool-strip::part(item-face):active {
  primitive: material;
  background: role(choice-shade);
  border-color: role(choice-mark);
  box-shadow: inset 0 2px 3px #15375c5a;
  transition: none;
}

/* A value carries the accent. Unfilled tracks, document colours,
   status artwork and the movable wedge retain their own materials. */
track-bar::part(fill) {
  background: role(selection-line);
  border: none;
  keylines: none;
  box-shadow: none;
}
ribbon::part(application-button) {
  background: linear-gradient(to bottom, oklch(from var(--tint) 0.509 0.142 h), oklch(from var(--tint) 0.371 0.110 h));
}
check-box:checked::part(well):state(toggle), radio-button:checked::part(well):state(toggle),
toggle-switch::part(track):checked {
  background: linear-gradient(to bottom, oklch(from var(--tint) 0.365 0.104 h),
    oklch(from var(--tint) 0.481 0.132 h) 52%, oklch(from var(--tint) 0.543 0.137 h));
  border-color: role(selection-line);
}
check-box:disabled::part(well):state(toggle), radio-button:disabled::part(well):state(toggle),
toggle-switch:disabled::part(track) {
  background: role(disabled-edge);
  border-color: role(ordinary-line);
}
progress-bar::part(fill), progress-bar::part(activity),
spinner::part(activity), progress-ring::part(fill), progress-ring::part(activity) {
  background: linear-gradient(to bottom, oklch(from var(--tint) 0.584 0.140 h),
    oklch(from var(--tint) 0.488 0.135 h) 54%, oklch(from var(--tint) 0.410 0.109 h));
  border-color: role(down-edge);
}
@media (prefers-color-scheme: dark) {
  progress-bar::part(fill), progress-bar::part(activity),
  spinner::part(activity), progress-ring::part(fill), progress-ring::part(activity) {
    background: linear-gradient(to bottom, oklch(from var(--tint) 0.705 0.132 h),
      oklch(from var(--tint) 0.570 0.155 h) 52%, oklch(from var(--tint) 0.493 0.115 h));
    border-color: role(selection-line);
  }
}
progress-bar:disabled::part(fill), progress-bar:disabled::part(activity),
spinner:disabled::part(activity), progress-ring:disabled::part(fill), progress-ring:disabled::part(activity),
track-bar:disabled::part(fill) {
  background: role(disabled-edge);
  border-color: role(ordinary-line);
}

/* A quiet end key until approached. The housing stays part of the
   editor, while the operating edge takes the chosen colour. */
@media (prefers-color-scheme: light) {
  :family(choice)::role(actuator), numeric-up-down::role(actuator), domain-up-down::role(actuator) {
    background: linear-gradient(to bottom, #ffffff, #eceef2);
    border: 1px solid role(button-edge);
    keylines: none;
  }
  :family(choice)::role(actuator):hover, numeric-up-down::role(actuator):hover, domain-up-down::role(actuator):hover {
    background: role(choice-shade);
    border-color: role(choice-mark);
  }
  :family(choice)::role(actuator):active, :family(choice)::role(actuator):open,
  numeric-up-down::role(actuator):active, domain-up-down::role(actuator):active {
    background: oklch(from var(--tint) 0.874 0.055 h);
    border-color: role(choice-mark);
  }
}

@media (prefers-color-scheme: light) {
  :family(choice)::role(actuator):disabled, numeric-up-down:disabled::role(actuator),
  domain-up-down:disabled::role(actuator) {
    background: #eff0f1;
    border-color: role(disabled-edge);
  }
}
@media (prefers-color-scheme: dark) {
  :family(choice)::role(actuator):hover, numeric-up-down::role(actuator):hover, domain-up-down::role(actuator):hover {
    background: #515664;
    border-color: role(choice-mark);
  }
  :family(choice)::role(actuator):active, :family(choice)::role(actuator):open,
  numeric-up-down::role(actuator):active, domain-up-down::role(actuator):active {
    background: #292b37;
    border-color: role(choice-mark);
    box-shadow: inset 0 1px 2px #090e1566;
  }
}

@media (prefers-color-scheme: light) {
  :family(editor)::role(well), check-box::part(well), radio-button::part(well) {
    border-color: role(button-edge);
  }
  :family(editor)::role(well):hover, check-box::part(well):hover, radio-button::part(well):hover {
    border-color: role(hot-edge);
  }
  :family(editor)::role(well):invalid {
    border-color: role(signal-on-paper foreground);
  }
  :family(editor)::role(well):disabled, check-box:disabled::part(well), radio-button:disabled::part(well) {
    border-color: role(disabled-edge);
  }
}

@media (prefers-color-scheme: dark) {
  button::part(label), button:default::part(label), ribbon::part(help-label),
  ribbon::part(command-label):checked, ribbon ribbon-gallery::part(item-label):state(selected) {
    color: oklch(from role(choice-mark) 0.951 0.038 h);
  }
  button::part(glyph), button.navigation-key::part(glyph), track-bar::part(ticks) {
    glyph-color: oklch(from role(choice-mark) 0.951 0.038 h);
  }
  button.navigation-key, h-scroll-bar, v-scroll-bar, numeric-up-down, domain-up-down {
    glyph-color: oklch(from role(choice-mark) 0.951 0.038 h);
  }
  button:disabled::part(label), button:disabled::part(glyph), button.navigation-key:disabled::part(glyph) {
    color: role(disabled-ink-on-chrome foreground);
    glyph-color: role(disabled-ink-on-chrome foreground);
  }
  list-box::part(well), list-view::part(well), tree-view::part(face),
  :family(editor)::role(well), :family(choice)::role(well),
  group-box::part(face), progress-bar::part(track) { border-color: role(neutral-edge); }
  :family(choice)::role(actuator), numeric-up-down::role(actuator), domain-up-down::role(actuator),
  h-scroll-bar::part(thumb), v-scroll-bar::part(thumb), ribbon::part(help-button),
  track-bar::part(thumb) { border-color: role(button-edge); }
  :family(choice)::role(actuator):hover, :family(editor)::role(well):hover,
  :family(choice)::role(well):hover, ribbon::part(help-button):hover { border-color: role(hot-edge); }
  button:default::part(face), :family(accent-button)::role(face) {
    border-color: role(hot-edge);
    box-shadow: inset 0 -1px 0 role(button-edge), 0 1px 0 #02071894, 0 3px 5px #05091a89;
  }
  button:default:active::part(face) { box-shadow: inset 0 2px 3px #080b1184; }
  button:default:disabled::part(face), :family(choice)::role(actuator):disabled {
    border-color: role(disabled-edge);
    box-shadow: none;
  }
  ribbon::part(application-button) {
    background: linear-gradient(to bottom, #515462, #3a3e4b 48%, #292e38 52%, #343742);
  }
  :family(button)::role(face):state(selected), :family(command-button)::role(face):state(selected),
  ribbon::part(command-face):checked, ribbon-gallery::part(item-face):state(selected),
  ribbon ribbon-gallery::part(item-face):state(selected), tool-strip::part(item-face):checked {
    background: #27292e;
    border-color: role(hot-edge);
  }
  ribbon::part(command-face):hover, ribbon::part(command-arrow):hover,
  ribbon::part(command-face):checked:hover, ribbon::part(group-button):hover,
  ribbon::part(tab-hover):hover, ribbon-gallery::part(item-face):hover, tool-strip::part(item-face):hover {
    background: #3d3f43;
    border-color: role(hot-edge);
  }
  :family(button)::role(face):state(selected):active,
  ribbon::part(command-face):active, ribbon::part(command-arrow):active,
  ribbon::part(command-face):checked:active, ribbon::part(group-button):active,
  ribbon::part(tab-hover):active, ribbon-gallery::part(item-face):active,
  menu-strip::part(menu-item):active, tool-strip::part(item-face):active {
    background: #26282d;
    border-color: role(hot-edge);
  }
}
)css";

} // namespace gui_forms::detail

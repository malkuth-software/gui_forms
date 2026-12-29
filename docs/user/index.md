(user)=
# GUI.Forms user guide

To build an application, [set up the devkit](get-started.md) and
[create your first window](first-window.md). If you have a Windows Forms
application, use the [porting guide](for-windows-forms-developers.md)
to match controls and identify behavior changes.

[Compare desktop toolkits](design-comparison.md) by form design, drawing,
events, ownership and runtime behavior.

For a running application, [inspect the control tree](mcp-reading-state.md)
or [diagnose a problem](debugging.md). Look up individual types in the
[API reference](../api/index).

```{toctree}
:caption: Getting started
:maxdepth: 1

why-gui-forms
about-gui-forms
anywhere-from-anywhere
get-started
first-window
download
consume-the-sdk
```

```{toctree}
:caption: Automation and MCP
:maxdepth: 1

mcp
talk-to-a-program
mcp-reading-state
mcp-tools
mcp-limits-and-failures
mcp-program-tools
mcp-skills
mcp-project-knowledge
ai-mode
```

```{toctree}
:caption: Applications and windows
:maxdepth: 1

application-and-windows
lifecycle
multiple-windows
overlays-popups-and-splash
host-dialogs
application-identity
business-card
window-band
transparency
```

```{toctree}
:caption: Controls and composition
:maxdepth: 1

retained-tree
properties
controls
custom-controls
input-and-focus
mouse-events
touch-and-control-size
relative-pointer
focus-key-and-press-order
host-input-settings
accessibility
```

```{toctree}
:caption: Forms and data binding
:maxdepth: 1

forms
form-language
form-values
form-generated-code
control-language
mockups
converting-an-app
values-commands-and-binding
rules
data-binding
settings-schema
a661-definition-files
```

```{toctree}
:caption: Layout and rendering
:maxdepth: 1

layout
visible-area
retained-layout
marks-and-frame-bits
update-scopes-and-dirtiness
painting-and-damage
layer-order
animation-and-live-content
surfaces
live-surfaces
graphics-engine
sub-surfaces
content-surfaces
```

```{toctree}
:caption: Themes and resources
:maxdepth: 1

themes
design-language
user-themes
theme-language
theme-reference/index
svg
```

```{toctree}
:caption: Text and typography
:maxdepth: 1

text-engine
styled-text
factory-bundle
font-pack
app-fonts
localizable-literals
locale-and-languages
message-packs-tool
```

```{toctree}
:caption: Reliability and diagnostics
:maxdepth: 1

reliability
client-exceptions
debugging
threading
```

```{toctree}
:caption: Porting from Windows Forms
:maxdepth: 1

for-windows-forms-developers
```

```{toctree}
:caption: Advanced integration
:maxdepth: 1

audio
audio-portaudio
c-abi-conformance-kit
hosts-and-capabilities
native-hosts
guest-ui
web-static
the-window-manager
running-in-a-browser
running-on-a-framebuffer
compositor-cooperation
presentation
presentation-shim
effect-verification
```

```{toctree}
:caption: How GUI.Forms works
:maxdepth: 1

how-gui-forms-works
the-window-loop
time-threads-and-first-frame
order-of-events-in-a-window
generation
generation-frame-and-kernels
membrane-string
built-on-stxlib
managed-threads
code-statistics
```

(devindex)=
# Contributor's guide

GUI.Forms takes contributions as pull requests on GitHub, and CI judges each
one against the boundaries, the house style and the tests in
gui_forms_tests. [Contributing](contributing.md) is the page to read first;
[Build from source](../building/index.md) builds the tree.

| Page | Covers |
|---|---|
| [Contributing](contributing.md) | the boundaries the build enforces, the house style, the checks to run before a push, tests and evidence |
| [Repository tools](tools.md) | every script under `tools/`, by task, with its command |
| [Chesterton's fences](chestertons_fences.md) | why the checks exist |
| [GUI.Forms library layers](architecture.md) | the components, the one-module rule and the boundary checks |
| [GUI.Forms frame internals](frame-internals.md) | the parts of a frame, who owns each piece of state, which code runs when |
| [Code map](code-map.md), [Code map statistics](code-map-statistics.md) | every C, C++ and Objective-C++ file of GUI.Forms, stx and STXlib, by size and include graph |
| [GUI.Forms part walkers](parts-walkers.md), [GUI.Forms part differences](part-differences.md) | where a control's parts are written and read |
| [Design decisions](decisions.md) | the rules set by architecture decision records |
| [GUI.Forms roadmap](roadmap.md) | what is planned and what is not |
| [Reproduce a measurement](evidence.md) | where measurements live and how to run them again |

The engineering rules:

| Page | Covers |
|---|---|
| [Style guide](style.md) | the house style for GUI.Forms sources |
| [STXC rules](../user/reliability-stxc.md), [STXC and published standards](../user/reliability-stxc-standards.md) | the checked C++20 subset and the published rules it takes |
| [GUI.Forms bounded memory](strict_forms.md) | the fixed memory region of a high-integrity build |
| [High-integrity software engineering](assurance.md) | how the checks, tests and proofs relate to the code |
| [ARINC 661 and GUI.Forms](arinc-661.md) | what an ARINC 661 display requires and how GUI.Forms A661 meets it |
| [OpenBridge and GUI.Forms](openbridge.md), [OpenBridge controls in GUI.Forms](openbridge-mapping.md) | the OpenBridge comparison and the composites built from it |
| [Controls and theme capabilities](control-capabilities.md) | what a control decides, what the theme decides, and where the theme language stops |

```{toctree}
:maxdepth: 1
:hidden:

contributing
tools
chestertons_fences
architecture
frame-internals
code-map
code-map-statistics
structure-viewer
parts-walkers
part-differences
decisions
roadmap
evidence
```

```{toctree}
:caption: Engineering rules
:maxdepth: 1
:hidden:

style
../user/reliability-stxc
../user/reliability-stxc-standards
strict_forms
assurance
arinc-661
openbridge
openbridge-mapping
control-capabilities
```

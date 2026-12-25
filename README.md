To the Holy One, blessed be He, from whom all good things come. We dedicate this work in gratitude for the nourishment that sustains human life, the energy that powers our tools, and the opportunity to weave information into works of use and beauty.

# GUI.Forms

GUI.Forms is a C++20 toolkit for macOS, Windows, Linux, FreeBSD and the web. It includes a
superset of Windows Forms' model of controls, properties and events, draws
every control on the CPU, and opens to C, C# and Python through a C ABI.

[![CI](https://github.com/malkuth-software/gui_forms/actions/workflows/native.yml/badge.svg)](https://github.com/malkuth-software/gui_forms/actions/workflows/native.yml) [![Docs](https://app.readthedocs.org/projects/gui-forms/badge/?version=latest)](https://gui-forms.readthedocs.io/) [![Release](https://img.shields.io/github/v/release/malkuth-software/gui_forms?display_name=tag)](https://github.com/malkuth-software/gui_forms/releases) [![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE) ![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C.svg) ![Platforms](https://img.shields.io/badge/platforms-macOS%20%7C%20Windows%20%7C%20Linux%20%7C%20FreeBSD%20%7C%20Web-lightgrey.svg)

**[Get started](https://gui-forms.readthedocs.io/en/latest/user/get-started.html)** ·
**[Documentation](https://gui-forms.readthedocs.io/)** ·
**[Why GUI.Forms](https://gui-forms.readthedocs.io/en/latest/user/why-gui-forms.html)** ·
**[Gallery and downloads](https://gui-forms.readthedocs.io/en/latest/user/download.html)** ·
**[Contributing](https://gui-forms.readthedocs.io/en/latest/dev/index.html)** ·
**[Licence](#licence)**

![The GUI.Forms Gallery on its Control spectrum page: buttons in four styles, check boxes, radio buttons and typography roles, with the page list on the left](docs/images/gallery-macos.png)

<!-- numbers:start -->
**Version:** the package version is 1.0 (C ABI 1.10, host protocol 16,
drawing ABI 1.0). See the
[release notes](https://gui-forms.readthedocs.io/en/latest/release/index.html)
and [what 1.0 promises](https://gui-forms.readthedocs.io/en/latest/dev/roadmap.html#conditions-for-10).
<!-- numbers:end -->

## Get started

You build GUI.Forms applications with the devkit,
[gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit).
It fetches a prebuilt GUI.Forms SDK and builds only your code: GUI.Forms
itself is never compiled. On macOS and Linux:

```sh
git clone https://github.com/malkuth-software/gui_forms_devkit
sh gui_forms_devkit/harness/bootstrap.sh new-app hello_forms --license mit
cd hello_forms
python3 build.py --jobs 4
```

On Windows, run the bootstrap in PowerShell with
`powershell -File gui_forms_devkit\harness\bootstrap.ps1 new-app hello_forms --license mit`,
then `python build.py --jobs 4`.
[Get started](https://gui-forms.readthedocs.io/en/latest/user/get-started.html) explains each step, where the
program lands and what the build guard reports.

## Documentation

The documentation is at
[gui-forms.readthedocs.io](https://gui-forms.readthedocs.io/). Good places
to start:

- [Why GUI.Forms](https://gui-forms.readthedocs.io/en/latest/user/why-gui-forms.html): the design in brief.
- [Your first window](https://gui-forms.readthedocs.io/en/latest/user/first-window.html): a form document, a
  model it binds, a theme and an event handler.
- [User guide](https://gui-forms.readthedocs.io/en/latest/user/index.html): the retained tree, layout, painting,
  text, input, threading and hosts.
- [Every stock control, by function](https://gui-forms.readthedocs.io/en/latest/controls/generated/by-function.html)
  and the [API reference](https://gui-forms.readthedocs.io/en/latest/api/index.html).
- [For Windows Forms developers](https://gui-forms.readthedocs.io/en/latest/user/for-windows-forms-developers.html):
  every Forms type mapped to its counterpart.
- [Other languages](https://gui-forms.readthedocs.io/en/latest/user/consume-the-sdk.html#other-languages): C, C#
  and Python.
- [Release notes](https://gui-forms.readthedocs.io/en/latest/release/index.html) and the
  [roadmap](https://gui-forms.readthedocs.io/en/latest/dev/roadmap.html).

## Agents and MCP

Launched with `--mcp-shared` or `--mcp-fcfs`, every GUI.Forms program is a Model Context
Protocol server, on a socket only its user account can reach (a named pipe on Windows).
`nc -U` on that socket is a complete client. An agent reads the control tree, operates
controls by stable ID with the user's permission, and verifies each act from its reply.

- [GUI.Forms MCP server](https://gui-forms.readthedocs.io/en/latest/user/mcp.html): what a client gets.
- [Talk to a running program](https://gui-forms.readthedocs.io/en/latest/user/talk-to-a-program.html): launch, the socket, the console and control.
- [GUI.Forms MCP tools](https://gui-forms.readthedocs.io/en/latest/user/mcp-tools.html) and
  [AI mode](https://gui-forms.readthedocs.io/en/latest/user/ai-mode.html).
- [MCP skills](https://gui-forms.readthedocs.io/en/latest/user/mcp-skills.html): what a program teaches a model about itself.
- [`llms.txt`](https://gui-forms.readthedocs.io/en/latest/llms.txt): the same pages, for an agent.

## Platforms

| Platform | Host | Notes |
|---|---|---|
| macOS 14+ | AppKit | Apple silicon (arm64) |
| Windows 10+ | Win32 | x64 and arm64 (x86_64- and aarch64-pc-windows-msvc); LLVM 23 with STXlib's own runtime, no MinGW |
| Linux | X11 | x64 and arm64; also runs under XWayland. Enable with `-DGUI_FORMS_ENABLE_LINUX_HOST=ON` |
| FreeBSD 15.2 | X11, framebuffer | x64 and arm64, cross-compiled on Linux |
| Web | the browser host | wasm32 through Emscripten |

Native builds target 64-bit processors; the browser host targets wasm32.
Wayland sessions run the X11 host
through XWayland.
[Hosts and capabilities](https://gui-forms.readthedocs.io/en/latest/user/hosts-and-capabilities.html) lists what
each host can do.

## The GUI.Forms family

To build an application, start with the devkit. To read the documentation
or change the toolkit, start here.

| Repository | What it is |
|---|---|
| **GUI.Forms** (this repository) | The toolkit: controls, hosts, the CPU renderer, the C ABI and the SDK. |
| [gui_forms_devkit](https://github.com/malkuth-software/gui_forms_devkit) | Where applications are built: the devkit harness and app template, Pocket Reference, the Gallery and the demonstrators. |
| [STXlib](https://github.com/malkuth-software/stxlib) | The boundary library between GUI.Forms and the host: platform services, algorithms and the allocator. |
| [stx](https://github.com/malkuth-software/stx) | Small self-contained C++20 packages: zlib, PNG, the CPU Skia derivative and others. |
| [template_harness](https://github.com/malkuth-software/template_harness) | The shared build harness: the pinned toolchain, caches, checkers and reusable CI. |
| [gui_forms_tests](https://github.com/malkuth-software/gui_forms_tests) | GUI.Forms' tests, built against the test cache its CI publishes. |
| [PyGUIForms](https://github.com/malkuth-software/pyguiforms) | Python over the C ABI. |

## Contributing

To work on GUI.Forms itself, see
[Build from source](https://gui-forms.readthedocs.io/en/latest/building/index.html) and the
[contributor's guide](https://gui-forms.readthedocs.io/en/latest/dev/index.html). CI must pass on every
platform. C++ follows the
[house style](https://github.com/malkuth-software/notes/blob/main/HOUSE_STYLE.md);
run `python3 tools/preflight.py --all` before you push.

## Licence

[MIT](LICENSE). Third-party notices are in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md); bundled fonts carry
their own in [`assets/fonts/ATTRIBUTION.md`](assets/fonts/ATTRIBUTION.md).

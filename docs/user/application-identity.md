(application-identity)=
# GUI.Forms application identity

A GUI.Forms program declares its icon, display name, version, vendor and
application identifier once, in its build. The build writes each into the
place its OS reads it from. A Windows Forms project spreads the same facts
over `ApplicationIcon`, assembly attributes and an `app.manifest`, and a
macOS project spreads them over an asset catalogue and `Info.plist`.

```cmake
gui_forms_application_identity(ledger
    NAME "Ledger" ID com.example.ledger VERSION 2.1.0 VENDOR "Example Works"
    ICON assets/ledger.svg
    DESCRIPTION "Household accounts" COPYRIGHT "Example Works" WEBSITE https://example.com
    CATEGORIES "Office;Finance;")
```

`ICON` is one source image: an SVG file, drawn at every size by GUI.Forms'
vector drawing, or a PNG of 256 to 4096 pixels, reduced by area averaging.
A build-time tool, `gui_forms_icon_tool`, makes the containers from it.
The tool uses GUI.Forms' own image code, not ImageMagick or `iconutil`, so
a cross build on any host writes the same files. `ICNS <file>` names an
`.icns` made once with Apple's `iconutil` and committed; on macOS the
bundle carries it as it is, and the tool writes none.

| | Windows | macOS | Linux (X11) |
|---|---|---|---|
| Icon | `.ico`, 16 to 256 pixels, as `ICON 1` | `.icns`, 16 to 1024 pixels, in `Resources` | `share/icons/hicolor/<n>x<n>/apps/<ID>.png`, 16 to 512, plus `scalable/` for SVG |
| Name, vendor, version | `VERSIONINFO 1` | `CFBundleName`, `CFBundleShortVersionString`, `CFBundleVersion`, `NSHumanReadableCopyright` | `share/applications/<ID>.desktop` |
| Identifier | manifest `assemblyIdentity` | `CFBundleIdentifier` | `.desktop` file name, `Icon=`, `StartupWMClass=` |
| Manifest | `RT_MANIFEST 1`: per-monitor-v2 DPI, long paths, UTF-8 code page, Common Controls 6, `asInvoker` | none | none |

On Windows the toolchain's resource compiler compiles the resources and the
linker writes them into the image's `.rsrc` section. GUI.Forms' Windows
toolchains use `llvm-rc` and `lld-link`. Explorer, the taskbar and
resource editors read these resources and can change them. Icons, version
information and the manifest are the only resources that stay editable.
The program's other resources keep the mechanism they already have. The
theme, forms, default settings and translations are baked into the
program; a templating command writes an outside copy that a later launch
can load in place of the baked one. Fonts, images and other baked
resources stay sealed in the program.

## At run time

The build also compiles the identity into the program, as
`gui_forms::application_identity()`
(`gui_forms/application/application_identity/application_identity.hpp`).
A window whose program sets no `Window::icon` shows the program's icon:

- **Windows:** the host's window class takes icon group 1 at the system
  icon sizes. Each window takes it again at its monitor's DPI through
  `WM_SETICON`. An image without group 1 shows Windows' generic icon.
- **X11:** `_NET_WM_ICON` at 16 to 256 pixels. `WM_CLASS` takes the
  identifier, so the `.desktop` file's `StartupWMClass` matches the window.
- **macOS:** a bundle's `.icns` gives the dock its icon. A program run
  outside a bundle sets the dock icon from the compiled-in sizes.

The business card shows the declared name, version and vendor until the
program calls `set_program_identity`.

## Rules

- A target declares one identity. `ID` is reverse-DNS, `VERSION` is
  `major[.minor[.patch[.build]]]` with an optional `-suffix` (each number at
  most 65535), and `WEBSITE` is `https://`. Texts are one line of UTF-8.
- A macOS target that names its own `MACOSX_BUNDLE_INFO_PLIST` keeps that
  file. Its template must read the `MACOSX_BUNDLE_*` values the function
  sets. Every other target uses GUI.Forms' template.
- Under CMake's MSVC rules the function passes `/MANIFEST:NO` to the
  linker, so the image holds one manifest, its own.
- Unless `NO_TEST` is given, the function registers the test
  `<target>_application_identity`
  (`tools/check_application_identity.py`). On Windows it checks the image
  for icon group 1, `VERSIONINFO` and the manifest with `llvm-readobj
  --coff-resources`. On macOS it checks that the bundle's `Info.plist`
  names an `.icns` that `Resources` holds. On Linux it checks that the
  staged tree holds the `.desktop` file and the icon sizes. `ci_build.py`
  runs the same checks on the installed reference example `identity_probe`.

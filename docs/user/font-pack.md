# GUI.Forms font pack

Every GUI.Forms program carries its typefaces compiled into the library, as one FPK3
container that stx's `stx_fontpack` tool writes at build time. The container holds up
to 16 groups. Each group is one compressed stream that decodes on its own, marked eager
or lazy: GUI.Forms decodes the eager group the first time text asks for any face, and a
lazy group the first time text needs a face only that group holds. No face file is
installed with a program or read by it at run time. Windows Forms draws with the fonts
installed on the machine (`new Font("Segoe UI", 9)`) and loads a private face from a
file through `PrivateFontCollection`; a GUI.Forms control draws only packed faces, so
the machine's fonts never change what it draws. The faces themselves are listed in
[GUI.Forms factory bundle](factory-bundle.md).

What the pack buys a program, set against the system fonts other toolkits use, is in
[About GUI.Forms](about-gui-forms.md#fonts-that-ship-inside-the-program).

## Groups

{src}`assets/fonts/font-pack.manifest` assigns every face of
{src}`assets/fonts/bundled-fonts.sha256` to a group. A `group <name> eager|lazy` line
opens a group, the file-name patterns under it fill it, and each face goes to the first
group with a matching pattern. A face that matches no group, or a group that matches no
face, fails the build.

```text
group interface eager
Portsmouth*.ttf
Carlito-*.ttf
group monospace lazy
Cousine-*.ttf
group families lazy
Selawik-*.ttf
Arimo-*.ttf
Tinos-*.ttf
```

The shipped pack is 6,072,618 bytes, directory and padding included:

| Group | Decoded | Faces | Font bytes | Packed bytes | Packed share |
|---|---|---:|---:|---:|---:|
| `interface` (Portsmouth, Carlito) | at the first request for any face | 15 | 4,681,212 | 1,104,298 | 23.59% |
| `monospace` (Cousine) | when text needs it | 4 | 1,210,076 | 334,559 | 27.65% |
| `families` (Selawik, Arimo, Tinos) | when text needs it | 11 | 4,371,368 | 1,163,901 | 26.63% |
| `japanese` (Noto Sans CJK JP) | when text needs it | 1 | 1,820,048 | 1,190,353 | 65.40% |
| `korean` (Noto Sans CJK KR) | when text needs it | 1 | 3,027,444 | 1,749,785 | 57.80% |
| `minimal` (Noto Sans CJK SC, Arabic, Hebrew, Devanagari, Bengali, Gurmukhi) | when text needs it | 6 | 468,896 | 284,857 | 60.75% |
| `emoji` | when text needs it | 1 | 418,804 | 243,364 | 58.11% |
| **Whole pack** | | 39 | 15,997,848 | 6,072,618 | 37.96% |

The three principal groups take 2,602,758 of the 6,071,117 bytes of compressed bodies,
the nine fallback faces 3,468,359, and header and padding the other 1,501. A fallback
script therefore changes the size of a program and leaves its first frame alone. To read
the figures from a build:

```sh
python3 tools/factory_bundle_sizes.py --pack build/generated/bundled_fonts/bundled_fonts.fpk
```

A pack holds at most 16 groups and 256 faces, a name of 128 bytes, a face of 64 MiB and
256 MiB of faces in one group (`stx_fontpack/limits.hpp`). The packer refuses to write a
pack its loader would refuse.

## How the build makes it

{src}`cmake/FontPack.cmake` runs two commands of the tool (`stx_fontpack::tool`):

```sh
stx_fontpack_tool pack build/generated/bundled_fonts/bundled_fonts.fpk \
    --manifest assets/fonts/font-pack.manifest assets/fonts/Carlito-Regular.ttf ...
stx_fontpack_tool embed build/generated/bundled_fonts/bundled_fonts.fpk \
    build/generated/bundled_fonts/bundled_font_pack.inc
```

- `pack` compresses each group, then loads its own output and compares every face with
  its input; it writes the pack only when every face is identical. The same faces and
  manifest give the same pack at any worker count.
- `embed` writes the pack as the body of a C++ array initializer, compiled into GUI.Forms
  Core, and rewrites the file only when its content changes.
- `gui_forms_font_pack_round_trip` loads the built pack again and compares it with the
  files.

| Option | Effect on the pack |
|---|---|
| `GUI_FORMS_INSTALL_FALLBACK_FONTS=OFF` | packs from `font-pack-without-fallback.manifest`, without the Noto faces and their licenses |
| `GUI_FORMS_WEB_FALLBACK_FONTS_ON_DEMAND` | browser builds: the fallback faces stay out of the pack; the site carries them as files, fetched the first time text needs one |
| `GUI_FORMS_DEVELOPMENT_FONT_DIRECTORY=ON` | development builds read `GUI_FORMS_FONT_DIR`, else the checkout's `assets/fonts`, before the pack, for work on the faces |

A cross build runs the build host's tool from `GUI_FORMS_HOST_TOOLS_DIR`
({src}`cmake/HostTools.cmake`). The format is little-endian throughout, so the bytes the
host writes are the bytes the target reads.

## How a program opens it

- **Index.** `pack_open` checks every size claim in the container against the limits
  and fills a fixed-capacity `PackIndex`. It allocates nothing. A pack of another
  format version is refused whole (`pack_format` returns `kPackOtherVersion`).
- **Group.** `pack_load_group` decodes one group into storage from the caller's
  `Allocator` and checks every rebuilt face against the CRC-32C the pack stores for it.
  A refusal names its cause (`GroupRefusal`: bad claims, bad streams, bad check value, no
  memory). A refused group is never decoded again.
- **Workers.** GUI.Forms runs a decode on its shared thread pool, one worker per
  processor up to 64 (`kMaxWorkers`), and serially in a browser build without threads.
- **Refusal.** The first refusal in a process is written to standard error and kept
  for `bundled_font_pack_refusal`. A high-integrity build decodes every group when the
  font set is made, before the first window draws, and a refusal ends the process.

The loader works without GUI.Forms. A program of its own lends it an `Allocator` and an
`Executor` (`stx_fontpack/runtime.hpp`); the loader keeps no global state and starts no
threads. `serial_executor()` runs every step on the calling thread. `LoadedSet`
(`set_open`, `set_find_font`, `set_release`) decodes the eager groups when it opens and
each lazy group on first need. The pack's bytes are borrowed throughout, so they stay
valid while an index, a set or a loaded face is in use.

## The codec

Each stream is an LZ77 parse whose literals are coded with static rANS tables. The
table for a literal is chosen by a context: the byte's structural role, derived from
structure already decoded (such as "the first byte of the third argument of an
`rrcurveto`"), and the previous literal. A byte in a glyph program has a far narrower
distribution in its role than across the whole face.

A stream is cut into chunks. Chunks decode their sequences and literals in parallel and
write literals to their final positions; one sequential pass then copies the matches,
because a match can reach into an earlier chunk. That pass bounds the gain from more
workers. `stx_fontpack_bench rounds <pack>` and `stx_fontpack_bench fresh <pack>` time
the shipped loader per group and for the eager groups in a fresh process.

## Choosing groups

A group is decoded whole, so a face shares its group's cost. Faces used together on a
program's first frame belong in one eager group, where they also share matches; a script
most documents never show belongs in a lazy group of its own. Compare two manifests that
differ in one family's group with `tools/factory_bundle_sizes.py --pack` and
`stx_fontpack_bench`, at the same executor and worker count.

| Objective | Measure | Cost of separating a family |
|---|---|---|
| Smaller distribution | stored group sizes and container overhead | groups share no matches |
| Faster start | fresh-process time to the first interface face | none, if the family is not on the first frame |
| Responsive first use | first request for each supported script | the first document that needs the group waits for it |
| Lower memory | peak decode storage and resident bytes after a session | one face brings in its whole group |

## A program's own manifest

A program that draws only a few faces, such as a web page, names its own manifest with
`GUI_FORMS_FONT_PACK_MANIFEST_FILE`, in the same format. Its groups and patterns replace
the stock ones, and a bundled face that no pattern matches is left out of the pack.

Which face draws each role (`FontRole`: `control`, `content`, `monospace`) comes from
{src}`assets/fonts/font-roles.manifest`:

```text
role control PortsmouthRapids.ttf 400
role content Carlito-Regular.ttf 400
role monospace Cousine-Bold.ttf 700 optional
```

A line names the role, the face file and its weight, then `italic` for a sloped face and
`optional` for a face the window can do without. A face without `optional` is required:
a window whose required face does not load has no text. A program's manifest can carry
role lines of its own, and a role it names takes only the program's faces:

```text
group text eager
Selawik-Regular.ttf
Selawik-Semibold.ttf
PortsmouthRapids.ttf
PortsmouthMono.ttf
role control PortsmouthRapids.ttf 400
role content Selawik-Regular.ttf 400
role content Selawik-Semibold.ttf 600 optional
role monospace PortsmouthMono.ttf 400
```

The configure fails, naming the face, in three cases: a required face of a role the
program does not name is not packed; a role has no required upright face; or a program's
role line names a face that its groups leave out. A manifest that would start a window
without its text therefore never builds. The packing tool reads a copy of the manifest
with the role lines taken out.

The host registers every role face when a window starts, so each role face's group is
decoded at start, whether it is marked eager or lazy. Put the role faces in the eager
group.

## Where it lives

- {src}`assets/fonts/font-pack.manifest`, {src}`assets/fonts/font-pack-without-fallback.manifest`:
  the groups.
- {src}`assets/fonts/font-roles.manifest`: the roles' faces.
- {src}`cmake/FontPack.cmake`: the build rules.
- {src}`src/core/resources/fonts/bundled_font_set.cpp`: GUI.Forms' font set over the
  loader.
- `stx_fontpack/include/stx_fontpack/loader.hpp`, `stx_fontpack/src/detail/codec.hpp` in
  the stx repository: the loader and the codec.

## See also

- [GUI.Forms factory bundle](factory-bundle.md)
- [GUI.Forms text engine](text-engine.md)
- [Application font families](app-fonts.md)

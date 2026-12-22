(built-on-stxlib)=
# Built on STXlib

GUI.Forms stands on STXlib, the library that sits between it and the
outside world: the host's C and C++ libraries, the operating system and the
program built on GUI.Forms. STXlib sideloads beside the host C library and
behaves the same over each, so what GUI.Forms takes from it behaves the
same on every host. STXlib is MIT licensed and its own repository is
[malkuth-software/stxlib](https://github.com/malkuth-software/stxlib).

This page lists what GUI.Forms takes from STXlib, with a link to each
module's page in STXlib's documentation. How the membrane treats the
standard types in GUI.Forms' public signatures (it reflects them; it does
not replace them) is stated once, in [The membrane](membrane-string.md).

| GUI.Forms uses | For | STXlib page |
|---|---|---|
| Fonts, shaping, hinting and rasterizing (`stxlib::glyphs`) | every glyph of interface text ([Text engine](text-engine.md)) | [Glyphs][glyphs] |
| Bidirectional levels, line breaking and script runs (`stxlib::textlayout`) | paragraph layout at Unicode 18.0.0; GUI.Forms' own grapheme clusters use Unicode 17.0.0 (`grapheme_unicode_version()`) ([Text engine](text-engine.md)) | [Text processing][text] |
| The Markdown reader (`stxlib::markdown`) | rich text and help pages | [Text processing][text] |
| Syntax highlighting (`stxlib::syntax`) | code highlighting in help pages | [Text processing][text] |
| The XML reader and writer (`stxlib::xml`) | form documents and other XML; GUI.Forms' `read_xml` and `write_xml` are thin adapters over it | [XML reader and writer][xml] |
| CONV (`stxlib::conv`) | image resampling, and the surfaces of 3D plots | [CONV][conv] |
| The row height index | the row engine of virtual lists, tree lists and data grids | [Other algorithms][algorithms] |
| Math (`stxlib::math`) | raster, theme, plot and control arithmetic with the same bits on every architecture ([Math you can reproduce](reliability-math.md)) | [Other algorithms][algorithms] |
| The FFT (`stxlib::fft`) | the audio decoder's inverse MDCT, in the shifted mode ([Audio](audio.md)) | [FFT][fft] |
| Threads, locks, waits and the atomic pool | every thread GUI.Forms starts and every lock it takes ([Threads](reliability-threads.md)) | [Threads][threads] |
| ManagedThread (`stxlib::ManagedThread`) | the thread of every sub-surface's and content program's content GUI.Forms did not write ([STXlib ManagedThread](managed-threads.md)) | [Threads][threads] |
| The allocator | GUI.Forms' own allocations, shared across modules ([Memory and the allocator](reliability-memory.md)) | [Memory][memory] |
| Files and paths | reading and writing files with the same results on every host | [Files and paths][files] |
| The I/O layer and the MCP server | the attach channel and talking to a running program ([Talk to a running program](talk-to-a-program.md)) | [I/O][io], [Platform services][platform] |
| Gates, shadow frames and trampolines | the boundary every failure crosses as a record ([When something goes wrong](reliability-errors.md)) | [The boundary][boundary] |
| `Optional`, `OperationResult` and the owned vocabulary | values and results at the C++ surface ([The membrane](membrane-string.md)) | [Owned vocabulary][vocabulary] |

On Windows (the x86_64-pc-windows-msvc target), STXlib also provides the
C runtime, the startup code, and the C library and Windows API headers that
GUI.Forms builds against, so no MinGW, Visual C++ or Windows SDK file is
used, and its threads are Win32 threads, so no winpthreads library is linked
([Install](install.md#prerequisites)).

The figure below draws the send side of STXlib's I/O layer, under the
attach channel and the MCP server; look at the gate word, where one
compare-exchange claims lanes, and at the ticket ring that keeps messages in
order.

![A stream's send lanes: a 64-bit gate word (accepting, discard, sends, taken, a 32-bit generation and 16 free-lane bits); 16 lanes in one slab, in an example state holding tickets t7, t8, t9 and t10 as published or claimed; a 16-slot ticket ring the waiter walks from send_next. Six steps: claim, ticket, encode in place, publish, gather into one writev or WSASend, retire.](diagrams/stxlib-io-buffering.svg)

The receive side is a window over slack; look at its four offsets and at
which side owns each.

![A receive buffer from base to end with head, scan and tail marking granted bytes not yet retired, the message delivered next, unframed bytes, and room for reads. Four steps: the waiter reads into tail..end, frames by newline, bytes or length prefix, delivers in place or as a grant, and a consumer on any thread retires the grant.](diagrams/stxlib-io-receive.svg)

GUI.Forms' live-surface buffers were derived from the send lanes; compare
the two point by point.

![A table setting STXlib send lanes beside GUI.Forms live-surface buffers: their ownership states, who holds a buffer, refusal as a state (would_block, an empty lease), the free set as a bitmask, order by ticket or by generation, the wake when one frees, and the bound by lanes or buffers rather than by latency or display rate.](diagrams/stxlib-io-and-inventory.svg)

[algorithms]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/algorithms.md
[boundary]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/boundary.md
[conv]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/conv.md
[fft]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/fft.md
[files]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/files-and-paths.md
[glyphs]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/glyphs.md
[io]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/io.md
[memory]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/memory.md
[platform]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/platform.md
[text]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/text.md
[threads]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/threads.md
[vocabulary]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/vocabulary.md
[xml]: https://github.com/malkuth-software/stxlib/blob/main/docs/modules/xml.md

STXlib's [module pages](https://github.com/malkuth-software/stxlib/blob/main/docs/modules/index.md)
cover the modules GUI.Forms does not use directly too: the maps, numeric
text, random numbers and the rest.

# How the font pack works

The best way to compress two related typefaces is often to put them
together. The best way to open one quickly may be to leave the other
one out. With `stx_fontpack` you decide which faces will be used
together. The packer finds common material across those faces and
makes each group independently decodable.

For example, an editor may need regular, bold and italic text on its
first page. Moving bold and italic into their own groups saves little
at startup if the first paragraph needs all three. It also makes
the compressor describe their shared tables three times. A Japanese
fallback that appears in one document in a hundred is a better
candidate for a separate group.

GUI.Forms uses this standalone utility for its
[factory bundle](factory-bundle.md). The same loader works without a
GUI.Forms window or a text engine. A caller supplies storage and can
choose whether to use parallel decoding.

## From font files to a running program

1. **Group by use.** In {src}`assets/fonts/font-pack.manifest` the first
   matching pattern assigns each face to an eager or lazy group. The
   interface group contains Portsmouth and Carlito. Keep a rarely used
   script separate if decoding it delays first paint.
2. **Pack and verify.** The build tool produces an FPK3 container. It
   decodes its output and compares the reconstructed bytes with the input
   files before writing the pack. The `embed` command emits the bytes for
   a C++ initializer. See {src}`cmake/FontPack.cmake`.
3. **Open the index.** `pack_open` checks size claims and fills a
   fixed-capacity index without allocating. Opening a `LoadedSet` decodes
   eager groups. GUI.Forms triggers that work on the first face request.
4. **Request a face.** The first request in a lazy group pays for that
   group. The loader verifies each reconstructed font with CRC-32C.
   A refused group stays refused for the lifetime of the set. Keep the
   storage alive while the text engine refers to its bytes.

## Where the codec saves work

An LZ77 match describes bytes that recur earlier in a stream. For the
remaining literal bytes the codec chooses a probability table using the
byte's structural role and the preceding literal context. A byte at a
known position in a glyph instruction can have a much narrower distribution
than a byte chosen anywhere in the font.

The decoder divides a stream into chunks. Workers decode the sequences
and place literals at their final positions independently. A subsequent
ordered pass copies matches, since a match can refer to an earlier chunk.
This distinction sets a practical limit on the benefit of adding workers.

## Storage by group

The full 39-face pack occupies **6,072,618 bytes** including the
directory and padding. Only the packed data enters the program.
The distribution also carries ten licence and attribution files
totalling 50,042 bytes.

| Pack group | Loaded | Faces | Font bytes | Packed bytes | Packed share |
|---|---|---:|---:|---:|---:|
| interface (Portsmouth, Carlito) | at first use of any face | 15 | 4,681,212 | 1,104,298 | 23.59% |
| monospace (Cousine) | when text needs it | 4 | 1,210,076 | 334,559 | 27.65% |
| families (Selawik, Arimo, Tinos) | when text needs it | 11 | 4,371,368 | 1,163,901 | 26.63% |
| japanese (Noto Sans CJK JP) | when text needs it | 1 | 1,820,048 | 1,190,353 | 65.40% |
| korean (Noto Sans CJK KR) | when text needs it | 1 | 3,027,444 | 1,749,785 | 57.80% |
| minimal (Noto Sans CJK SC, Arabic, Hebrew, Devanagari, Bengali, Gurmukhi) | when text needs it | 6 | 468,896 | 284,857 | 60.75% |
| emoji | when text needs it | 1 | 418,804 | 243,364 | 58.11% |
| **Whole pack** | | 39 | 15,997,848 | 6,072,618 | 37.96% |

The three principal groups account for 2,602,758 of the 6,071,117
bytes in the compressed bodies. The nine fallback faces account for
3,468,359 bytes. The remaining 1,501 bytes of the file are header and
padding. This is why adding a script to the distribution can change
the download size substantially while leaving the first frame alone.

To reproduce the figures, run the following with `build` set to your build directory.
The tool reads the uncompressed sizes from the font files assigned by
{src}`assets/fonts/font-pack.manifest` and the coded sizes from the
container. The same faces and manifest produce the same pack.

```sh
python3 tools/factory_bundle_sizes.py --pack "$build"/generated/bundled_fonts/bundled_fonts.fpk
```

## Choose a grouping by measurement

Start with the same faces in two manifests. Change only the position of
one family. Use {src}`tools/factory_bundle_sizes.py` with `--pack` to read
the group sizes. Run `stx_fontpack_bench` on the two packs with the same
executor and worker count.

| Objective | Measure | Cost to check |
|---|---|---|
| Smaller distribution | Sum of stored group sizes and container overhead | Separate groups lose opportunities to share matches. |
| Faster startup | Fresh-process time to the first usable interface face | A large eager group can dominate first paint. |
| Responsive first use | First request for each supported script | Deferring a group moves work to the first document that needs it. |
| Lower memory use | Peak decode storage and resident bytes after a representative session | A single face can bring in a whole group. |

For another application, the standalone loader accepts an allocator and
a fork-join executor. It starts no threads itself. Begin with the serial
executor to establish a baseline. See `stx_fontpack/include/stx_fontpack/loader.hpp`
and `stx_fontpack/src/detail/codec.hpp` in the stx repository. The
[factory bundle](factory-bundle.md) lists the faces GUI.Forms supplies.

## The same choice in a world map

A program that needs a world map may need the coastlines every time
it opens and national borders only on request. The separate
[stx_map package](https://github.com/malkuth-software/stx/blob/f02cbd9a6ece4de6df60c87805ee0275b237fce9/stx_map/README.md)
embeds coastlines, lakes and borders in 47,937 bytes. A program can
draw the land and lakes without decoding the border layer.

The division into independent resources is the same. What it means
to recover the data is different. The map codec can simplify a line
within a stated geographic tolerance. The font codec must reproduce
every byte of a face, including the instructions that determine how
a stroke falls on a pixel.

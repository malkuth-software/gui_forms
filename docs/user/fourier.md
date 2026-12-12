# The progressively self-sorting Fourier transform

A spectrum display needs a new set of magnitudes every few milliseconds.
An audio decoder needs the inverse transform in time to fill the next
buffer. Both pay for every trip through the samples, including trips
that do nothing but put numbers back in order.

STXlib’s progressively self-sorting Fourier transform (PSFT) arranges
the data as it computes. The last pass can put ordinary frequency bins
straight into their final positions, or deliver magnitudes without
first writing out a complex spectrum. The plan fixes the work and
storage in advance. A program can repeat the calculation with the
same rounding decisions on another processor.

That combination is competitive with a transform chosen by timing
many alternatives on the target machine. In the
[PSFT paper](https://github.com/malkuth-software/papers/blob/main/progressively-self-sorting-fourier-transforms.pdf),
the forward transform took 82% of FFTW’s time and the inverse 73%
across powers of two from 256 through 8,192. Those are geometric
means for double precision on an M4 with fused arithmetic and
FFTW’s patient planner. The advantage to look for in the algorithm
is the work that disappears on every call.

## Where the sort goes

Follow the sixteen sample positions from left to right in each panel.
The first two transforms place a permutation at opposite ends. The
third incorporates the exchanges into the blue butterflies.

![In the first two walks a red dashed column only sorts. In the PSFT the blue butterflies sort while combining.](diagrams/gf-psft.svg)

*Figure 1 from the [PSFT paper](https://github.com/malkuth-software/papers/blob/main/progressively-self-sorting-fourier-transforms.pdf#page=3). The three panels have identical input and output order.*

## Following one address bit

The next figure uses 64 samples so there are six address slots. Each
column is one snapshot of the transform. A white cell holds a time bit
and a shaded cell a frequency bit. The highest time bit disappears
first. Its replacement, the lowest frequency bit, belongs at the
opposite end of the address.

![Six time bits become frequency bits. Three crossed pairs exchange their slots over the final three stages.](diagrams/gf-slots.svg)

*Figure 2 from the PSFT paper. Follow the top row to the last exchange.
Frequency bit 0 can enter slot 0 as soon as the transform consumes time
bit 0.*

The central pair exchanges first, then the next pair out, then the
outermost pair. For any power-of-two size, the later stage in each pair
has exactly the information it needs to choose both destinations.
The diagram separates the
logical stages so the exchanges are visible. The implementation combines
pairs of stages into radix-4 passes. A plain pass can write in place.
A crossed pass uses another buffer because neighboring cells can still
need the values about to be overwritten.

## How much data moves?

For real input, one half of the complex spectrum determines the other
by conjugation. The PSFT stores a row's real part in one run and its
negated imaginary part at the position of the conjugate row. The
mathematical state occupies *N* real numbers at every stage. The plan
also reserves workspace, tables and gaps for cache placement.

A separate out-of-place permutation of *N* doubles would read *N*
values and write *N* values. At 65,536 samples that is one MiB of
logical transfers. The PSFT incorporates those destinations into stores
it already has to make. Actual traffic at each cache level depends on
the layout and the machine.

The layout matters even in a perfectly regular transform. Runs separated
by powers of two can compete for the same cache sets. The plan inserts
cache-line gaps into its work buffers and schedules independent cells
in cache-sized groups. The caller still supplies a dense array.

## Rotations, shuffles and magnitudes

The two child rotations of a radix-4 cell have complementary angles.
One sine and cosine pair supplies both by exchanging the components.
The plan computes its [rotation coefficients in half turns](reliability-math.md)
before processing the signal. Subsequent transforms reuse them.

With two reals per vector the final time bit starts inside a vector.
The normal complex output needs a real-or-imaginary selector there.
One shuffle layer exposes the time bit for its butterfly. Another
interleaves the components on output.

For a spectrum display only the lengths of the complex values may be
needed. The plain transform's `magnitude` path takes the square root
of the sum of squares while the components are still in separate
vectors. It omits the interleave and a second traversal of the complex
spectrum.

## Choosing the transform

| Signal or output | Implementation |
|---|---|
| Real samples, ordinary frequency bins | Plain mode, PSFT from *N* = 16, smaller kernels for 4 and 8 |
| Bins halfway between ordinary frequencies | Shifted mode, roots of zᴺ = −1, from *N* = 2 |
| Magnitudes of ordinary bins | Plain `magnitude` path |
| Concurrent plain transforms sharing a plan | One workspace per concurrent call using the `_with_work` functions |

The [audio decoder](audio.md) uses shifted transforms. The plan knows
its storage requirements before construction, and transforms allocate
nothing. In the exact arithmetic mode the source keeps multiplication
and addition separate. In fused mode it spells out the fused operations
supported by NEON or 128-bit SSE with FMA3. Results are reproducible
within a mode. The modes can round differently.

The [PSFT paper](https://github.com/malkuth-software/papers/blob/main/progressively-self-sorting-fourier-transforms.pdf)
derives the address exchanges and compares the walk with FFTW. The
implementation is in STXlib’s `src/algorithms/fft/walk.inc` and
`walk_plan.cpp`.

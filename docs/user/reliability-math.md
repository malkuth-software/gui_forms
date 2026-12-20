# Reproducible floating point

GUI.Forms replays a drawing on another processor and gets the same
result to the last bit. The core, the controls and the renderer compute
trigonometry with STXlib's own functions, compiled without `-ffast-math`
and without floating-point contraction, instead of the host's `libm`.
Double-precision sine and cosine are bounded to 0.51 ulp, against the
0.5 ulp that rounding alone imposes.

For most of a circle's circumference a difference in the last bit of a
coordinate is invisible. At an edge that falls exactly between two
pixels, that bit decides which pixel belongs to the circle.

The same decision occurs in an animated transition, a gradient and
the choice of the last tick on a plot. Such differences are especially
difficult to diagnose from a screenshot. The data, the program and
the drawing commands can all be identical.

The guarantee applies to the same input bits and kernel under the
specified arithmetic rules. It reaches from the scalar calculation
on the developer's machine to the optimized path on the user's.

## Where the speed comes from

A point on a circle needs two coordinates. Calculating them together
gives the processor much less work to do. Sine and cosine share the
decision about where the point lies, the table entry for the nearest
known point and the powers of the small angle that remains.

The default double-precision radian kernel packs both coordinates,
their low parts and the shortened values used in the products into
**one 64-byte entry**. For the angles a control ordinarily draws,
below 64 radians in magnitude, the index is small enough that two
products in the reduction are exact. Even a point almost on top of
a stored point goes through the same short calculation. Larger angles
use a more finely split constant to preserve the small difference.

There is useful parallel work inside a single rotation. As soon as
the square of the remaining angle is ready, the processor can form
the fourth power while it evaluates the first pair of polynomial
terms. The two coordinates use those same powers. The source chooses
which operations can proceed independently and where to round. That
leaves room for instruction scheduling on different processors while
keeping the value of the expression fixed.

## How two machines can draw different circles

In most C++ programs a call to `sin` leaves the approximation to the host's
mathematical library. Two libraries can both meet a demanding accuracy
target and return different answers. Even two builds of the same
source can disagree if the compiler is free to choose where to round.

Take two numbers immediately to either side of one. Multiply them and
subtract one.

<div style="font-size:1.22em;overflow-x:auto;padding:.45em 0"><math xmlns="http://www.w3.org/1998/Math/MathML" display="block" aria-label="One plus two to the minus 27 times one minus two to the minus 27, less one."><mo stretchy="false">(</mo><mn>1</mn><mo>+</mo><msup><mn>2</mn><mrow><mo>−</mo><mn>27</mn></mrow></msup><mo stretchy="false">)</mo><mo stretchy="false">(</mo><mn>1</mn><mo>−</mo><msup><mn>2</mn><mrow><mo>−</mo><mn>27</mn></mrow></msup><mo stretchy="false">)</mo><mo>−</mo><mn>1</mn></math></div>

On paper the answer is −2⁻⁵⁴. In double precision the product falls
exactly halfway between one and the preceding number. Rounded to the
nearest even result, the product becomes one. Subtracting one then
gives zero. A fused multiply and add keeps the entire product through
the subtraction and gives −2⁻⁵⁴.

Both answers follow from ordinary floating-point arithmetic. To
reproduce a calculation, the place where it rounds is part of the
definition of the calculation.

### The arithmetic GUI.Forms specifies

STXlib supplies the common approximations and the code for exceptional
inputs. It compiles them separately from the application, preserving
the order of operations and disabling implicit fusion with
`-fno-fast-math` and `-ffp-contract=off`. Where a kernel explicitly
needs the error of a product it can recover it with a fused instruction
or by splitting the factors in software. Either route supplies the same
correction.

The functions assume round-to-nearest with ties to even. A subnormal
input is read as zero with its sign preserved. A subnormal result
becomes signed zero by the same rule. STXlib applies the rule to the
bits in software, leaving the calling thread's rounding mode alone.

The core, controls and renderer use the same trigonometric functions.
{src}`tools/host_trig_check.py` examines all three for direct calls to
the host's `sin`, `cos`, `tan`, `atan2` and `hypot`. The
{src}`manifests/host_trig_allowance.json` file contains no exceptions.

## Keep the angle in its original unit

A quarter turn in degrees is exactly 90. In half turns it is exactly
one half. In radians the same angle is π/2, which has no exact binary
floating-point representation. Converting first can introduce the
very displacement a drawing program wants to avoid.

| When the application has… | Use | What the function can retain |
|---|---|---|
| Degrees | `sincosd` | Exact values at every multiple of 90°, including large finite angles. |
| A fraction of a turn | `sincospi` | Pass twice the fraction. Every binary subdivision used by a power-of-two Fourier transform is exact. |
| Radians | `sincos` | One reduction supplies both coordinates. Keep the magnitude at or below 2³² radians. |

For a small change in cosine around zero, use `cosm1`. Computing the
cosine first and subtracting one can turn a small, meaningful difference
into zero.

## How an angle becomes a table index

Draw a circle by marking the ends of a diameter. Bisect
the two arcs and the four points make a square. Bisect them again and
the square becomes an octagon. At every step one decision identifies
which half of an arc contains the point we want.

Follow the red point from the circle to the sine wave. The five
highlighted arcs on the circle narrow the search to the span from
32 to 40 on a scale of 256 equal intervals per turn. Each time the
arc opens out below, its chord becomes horizontal and the selected
half fills the next view. The tree on the left records the same
choices in binary.

![The point at 301/1024 of a half turn projects onto the sine wave. Starting with bits 00100, the right, left and right branches add 101 and locate interval 37. At 37.625 the nearer endpoint is 38. From there the tangent reaches the blue point. The red segment corrects its height to the sine.](diagrams/gf-bisection.svg)

*The lower scale gives the angle in 1/1024 of a half turn. The gap
between the tangent and the sine curve is magnified. Adapted from
[Figure 3 of Progressively Self-Sorting Fourier Transforms](https://github.com/malkuth-software/papers/blob/main/progressively-self-sorting-fourier-transforms.pdf#page=5).*

<a href="../_static/rotation.html">Explore the circle and play the successive enlargements →</a>

The example comes from a [Fourier transform](fourier.md) with 2,048
points. Its coefficient 301 lies 301/2,048 of the way around the circle.
Write the fraction in binary and the path through the tree appears
in the number itself.

<div style="font-size:1.22em;overflow-x:auto;padding:.45em 0"><math xmlns="http://www.w3.org/1998/Math/MathML" display="block" aria-label="The binary expansion of 301 over 2048. The first eight places select interval 37. The next three give five eighths."><mfrac><mn>301</mn><mn>2048</mn></mfrac><mo>=</mo><mn>0.</mn><munder><munder><mrow><mn style="font-family:monospace">00100101</mn></mrow><mo stretchy="true">⏟</mo></munder><mtext>interval 37</mtext></munder><munder><munder><mrow><mn style="font-family:monospace">101</mn></mrow><mo stretchy="true">⏟</mo></munder><mtext>⅝</mtext></munder><msub><mrow/><mn>2</mn></msub></math></div>

Eight decisions place the point in interval 37 of 256. The remaining
three bits put it five eighths of the way across, closer to 38. The
processor already has all eleven bits. It can select the nearest
stored point in one rounding operation.

In half turns the argument is *x* = 301/1024. Multiplying by 128 gives
37.625. The nearest anchor is 38/128, or 304/1024. The remaining
rotation is **−3/1024 of a half turn**. The subtraction is exact.

### Why the curve keeps coming back

A smaller and smaller arc looks straight. Turn its chord horizontal
and magnify the distance above that chord, and the curve reappears.
There is a precise reason the successive views look so much alike.

On a unit circle an arc extending an angle *h* to either side of its
center rises by 1 − cos *h* above its chord. This is twice the square
of sin(*h*/2). Halving a small angle therefore leaves about a quarter
of the height. For small arcs the enlargement nearly doubles the horizontal scale
and increases the vertical scale by almost four.

Look at a point a fraction *t* of the angular distance from the center
toward either end. Its height relative to the height at the center is

<div style="font-size:1.22em;overflow-x:auto;padding:.45em 0"><math xmlns="http://www.w3.org/1998/Math/MathML" display="block" aria-label="One minus sine squared of th over two divided by sine squared of h over two approaches one minus t squared."><mn>1</mn><mo>−</mo><mfrac><mrow><msup><mi mathvariant="normal">sin</mi><mn>2</mn></msup><mo stretchy="false">(</mo><mi>t</mi><mi>h</mi><mo>/</mo><mn>2</mn><mo stretchy="false">)</mo></mrow><mrow><msup><mi mathvariant="normal">sin</mi><mn>2</mn></msup><mo stretchy="false">(</mo><mi>h</mi><mo>/</mo><mn>2</mn><mo stretchy="false">)</mo></mrow></mfrac><mo>→</mo><mn>1</mn><mo>−</mo><msup><mi>t</mi><mn>2</mn></msup></math></div>

As the arc shrinks this approaches **1 − t²**. The figure is converging
on a parabola. The physical distance to be computed falls rapidly
even as the magnified shape settles into a familiar curve.

## How little remains after the lookup

The implementation makes use of this same geometry from the other
direction. Put a tangent through the nearest stored point. Following
that tangent accounts for the first-order motion. The distance back
to the circle begins with the square of the angle.

At the bottom of the figure, follow the blue tangent from anchor 38
back to the vertical through 301. The blue point gives the linear
approximation. The red segment measures the correction to the sine.

Let *S* and *C* be the sine and cosine at the anchor and put *r* = π*d*,
where *d* is the remaining angle in half turns. The angle-addition identity
separates the answer into three parts.

<div style="font-size:1.22em;overflow-x:auto;padding:.45em 0"><math xmlns="http://www.w3.org/1998/Math/MathML" display="block" aria-label="Sine of pi x equals S plus C r, plus S times cosine r minus one, plus C times sine r minus r."><mi mathvariant="normal">sin</mi><mo stretchy="false">(</mo><mi>π</mi><mi>x</mi><mo stretchy="false">)</mo><mo>=</mo><munder><munder><mrow><mi>S</mi><mo>+</mo><mi>C</mi><mi>r</mi></mrow><mo stretchy="true">⏟</mo></munder><mtext>tangent</mtext></munder><mo>+</mo><munder><munder><mrow><mi>S</mi><mo stretchy="false">(</mo><mi mathvariant="normal">cos</mi><mi>r</mi><mo>−</mo><mn>1</mn><mo stretchy="false">)</mo></mrow><mo stretchy="true">⏟</mo></munder><mtext>inward</mtext></munder><mo>+</mo><munder><munder><mrow><mi>C</mi><mo stretchy="false">(</mo><mi mathvariant="normal">sin</mi><mi>r</mi><mo>−</mo><mi>r</mi><mo stretchy="false">)</mo></mrow><mo stretchy="true">⏟</mo></munder><mtext>along the tangent</mtext></munder></math></div>

The inward correction begins with −*r*²/2 before projection onto
the vertical axis. The correction along the tangent begins with
−*r*³/6. Travelling a distance *r* along
the tangent goes a little too far along it. Halve the angle and
that overshoot falls to about an eighth of its former size.

### An exact multiply and add

Without care the rounding of the large leading terms would matter more
than either small correction. STXlib chooses the spacing of those
terms so the processor can represent the leading calculation exactly.

For an ordinary table entry the leading anchor is a multiple of
2⁻⁵². The leading slope π*C* is a multiple of 2⁻²². The leading
part of *d* is a multiple of 2⁻³⁰. Their product lands on the very
same grid as the anchor. Both the product and the sum fit within
the 53 significant bits of a double. The four axis entries use a
separate split to preserve relative accuracy near zero.

**One ordinary multiply and one add produce the leading part without
rounding.** The kernel keeps the low parts of the stored values and
the remainder. It adds their contributions to the short series for
curvature and overshoot, then combines the two parts of the answer.

### What one more bit buys

The nearest of 256 points is at most π/256 radians away. Bisect
each arc once more and the eighth power of the remaining angle
falls by a factor of 256. A single extra bit of index can save eight
bits of error in that term. The design question is where a larger
table stops paying for itself. With 256 points the half-turn kernel
needs terms only through degree eight. For ordinary power-of-two
Fourier transforms through 256 points every rotation is already
a stored point.

## Accuracy and consistency

Even perfect arithmetic before the last rounding can leave an error
of half the distance between adjacent floating-point numbers, or
0.5 ulp. STXlib bounds double-precision sine and cosine to **0.51 ulp**
over the supported normal radian range through 2³². The
[half-turn kernel][proof] reaches **0.5011 ulp** for
2⁻¹⁰⁰ ≤ |x| < 2⁵³. Single-precision sine and cosine are correctly
rounded for supported normal inputs.

Near a midpoint two different answers may both meet a 0.51 ulp
bound. Reproducibility requires the same choice on every host.
The [function reference][math] gives the domains and error bounds
for the other functions. The [verification report][report] describes
how each was established.

### Reproducing a result

Keep the input bits, the unit and the selected kernel fixed. Some
functions have two implementations selected at build time. STXlib
maintains separate reference results for them. For a Fourier transform
also retain the plan and arithmetic mode. The fused and separate modes
specify different places to round. When comparing vector lanes with
the scalar transform, allow for the documented sign of a zero.

The `stxlib_bit_identity` program runs fixed sequences of inputs and
hashes the resulting bits, using one canonical representation for NaNs.
The [comparison tool][compare] compares the hashes across builds and
against frozen results for the selected path. This is a sensitive test
for changes to a calculation even when its accuracy has stayed the same.

[math]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/include/stxlib/math.hpp
[report]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/REPORT.md
[proof]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/proofs/half_turn/PROOF.md
[compare]: https://github.com/malkuth-software/stxlib/blob/6790bc266c0908b6e8cf8905b5a17984e0b81cc6/tools/compare_bit_identity.py

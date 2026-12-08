A color filter as a 4 by 5 matrix on straight color, made from the CSS filter functions or the GUI.Forms theme language's color stages.

A `MaterialColourMatrix` is the first stage of a `MaterialColourFilter`, which
a `SurfaceMaterial` and a paint group's effect (`PaintGroupEffect`) apply to
each pixel. Its rows give red, green, blue and alpha; its columns read red,
green, blue and alpha, and the fifth column is a constant. It works on
straight (not premultiplied) color with each channel from 0 to 1 and clamps
each result to that range. The factories reproduce the CSS `filter`
functions with the matrices of Filter Effects Level 1, and `then` composes a
list of them into one matrix in source order. Windows Forms draws with a
5 by 5 `ColorMatrix` through `ImageAttributes`; this matrix has the same
rows without the unused fifth.

Properties
----------
per_channel
    Whether each row reads only its own channel and the constant, so that a
    per-channel `MaterialColourTable` can take it in
    (`MaterialColourTable::then_matrix`).

Methods
-------
brightness
    CSS `brightness()`: each color channel times `amount`, which is held to
    at least 0. Throws `std::invalid_argument` for an amount that is not
    finite, as every factory taking an amount does.
contrast
    CSS `contrast()`: each color channel times `amount` plus
    0.5 - 0.5 times `amount`, so 1 keeps the color and 0 gives mid gray.
    The amount is held to at least 0.
saturate
    CSS `saturate()`: 0 gives gray, 1 keeps the color, above 1
    oversaturates. The amount is held to at least 0.
grayscale
    CSS `grayscale()`: 1 gives gray, 0 keeps the color. The amount is held
    to 0 to 1.
sepia
    CSS `sepia()`: 1 gives full sepia, 0 keeps the color. The amount is
    held to 0 to 1.
invert
    CSS `invert()`: each color channel becomes `amount` plus (1 - 2 times
    `amount`) times itself, so 1 inverts and 0.5 gives mid gray. The amount
    is held to 0 to 1.
opacity
    CSS `opacity()`: alpha times `amount`, held to 0 to 1.
hue_rotate
    CSS `hue-rotate()` by `degrees`, any finite angle. The sine and cosine
    come from STXlib's deterministic math, so the matrix has the same bits
    on every host.
fill
    Every color channel set to `colour`'s, and alpha the pixel's times the
    color's: a covered pixel recolored with its coverage kept. A theme
    language stage, not a CSS function.
duotone
    With L = 0.2126 R + 0.7152 G + 0.0722 B, each color channel becomes
    dark + L (light - dark), a straight line on the sRGB-encoded values;
    alpha is kept and the two colors' own alpha is not read. The theme
    language's `duotone()` uses `luminance` and
    `MaterialColourTable::duotone` instead, which mix in linear light.
luminance
    Each color channel set to L = 0.2126 R + 0.7152 G + 0.0722 B; alpha is
    kept. The first stage of the theme language's `duotone()` and
    `tritone()`, whose second stage is a `MaterialColourTable`.
then
    One matrix that applies this filter and then `after`. CSS clamps
    between the functions of a list and one matrix does not, which differs
    only where an intermediate color leaves 0 to 1.

See Also
--------
MaterialColourTable : A per-channel lookup table, the second color stage.
MaterialColourFilter : A material's color filter: a matrix and an optional table.
SurfaceMaterial : The material whose color filter holds the stages.

Notes
-----
`valid_colour_matrix` accepts a matrix whose entries are all finite and at
most 256 in magnitude. The default value is the identity.

Examples
--------
Desaturate halfway, then dim, as one matrix:

.. code-block:: cpp

   const gf::MaterialColourMatrix muted =
       gf::MaterialColourMatrix::grayscale(0.5).then(gf::MaterialColourMatrix::brightness(0.8));
   const bool usable = gf::valid_colour_matrix(muted);   // true
   const bool separable = muted.per_channel();           // false: grayscale mixes channels

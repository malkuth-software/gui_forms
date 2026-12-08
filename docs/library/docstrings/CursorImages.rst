An immutable custom mouse cursor: one logical cursor drawn at up to eight device scales, with its hotspot.

A program builds a `CursorImages` with `create` and gives it to a control
with `Control::set_custom_cursor`; the window's host shows it through
`HostServices::set_custom_cursor`, rasterized for the monitor's scale. Each
`CursorImage` is a top-down, straight-alpha sRGB bitmap with its scale; the
images share one logical size. The hotspot is a fraction of the logical
width and height from the top-left corner, so it lands on the same point at
every scale. Counterpart of a Windows Forms `Cursor` made from a `.cur` file
or an icon handle, without native handles or platform byte order.

Properties
----------
images
    The images, in increasing scale. Not available on a temporary.
normalized_x
    The hotspot's horizontal position as a fraction of the logical width,
    0 to below 1.
normalized_y
    The hotspot's vertical position as a fraction of the logical height,
    0 to below 1.

Methods
-------
create
    Validates the images and the hotspot and returns a shared, immutable
    cursor. Throws `std::invalid_argument` unless: there are 1 to 8 images;
    each is 1 to 256 pixels a side with exactly width times height colors;
    scales lie in 0.5 to 8 and strictly increase; every image has the same
    logical size (pixel size divided by scale, within 0.001) of at most 256
    logical units; and the hotspot fractions are finite, at least 0 and
    below 1.
select
    The image to use at `device_scale`: the first whose scale is at least
    the device scale, or the largest. A scale that is not finite or not
    positive counts as 1.
rasterize
    An image made for exactly `device_scale`, clamped to 0.5 to 8 and to a
    result of at most 256 pixels a side. It samples the image `select` picks
    by nearest neighbor, measured from the hotspot so that the hotspot
    stays on its pixel. This is what the hosts show.
hotspot_x
    The hotspot's column in `image`: the fraction times the image's width,
    rounded and clamped to the image.
hotspot_y
    The hotspot's row in `image`: the fraction times the image's height,
    rounded and clamped to the image.

See Also
--------
CursorImage : One bitmap of a cursor at one scale.
HostServices : Shows the cursor, falling back to a standard shape when it cannot.

Notes
-----
A host that cannot show custom images, or whose native call fails, shows
the fallback `CursorKind` given with the cursor instead, and does not try the
same images at the same scale again.

Examples
--------
A 16 by 16 crosshair with a 2x variant, its hotspot in the center:

.. code-block:: cpp

   std::vector<gf::CursorImage> images;
   images.push_back(gf::CursorImage{16, 16, 1.0, std::vector<gf::Color>(16 * 16)});
   images.push_back(gf::CursorImage{32, 32, 2.0, std::vector<gf::Color>(32 * 32)});
   const gf::CursorImagesPtr cursor = gf::CursorImages::create(std::move(images), 0.5, 0.5);
   const gf::CursorImage& chosen = (*cursor).select(1.5);   // the 2x image
   const std::int32_t column = (*cursor).hotspot_x(chosen); // 16

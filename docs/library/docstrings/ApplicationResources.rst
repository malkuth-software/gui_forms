The image registry, theme, icons and locale an application's windows share.

Every `Window` made with the same `ApplicationResources` shares one image
registry and one theme: an `ImageId` names the same image in each, an
`ImageList` belongs to all of them, and a theme set on one is the theme of
all, so a control moved from one window to another keeps its images and its
look. A `Window` made without resources makes its own, so a single-window
program needs none. The resources also hold the program's user-theme
policy, its registered icons, the light-plane bakes and the locale used to
format dates and numbers. Windows Forms has no shared registry: each control
holds its own `Image` objects, and the process-wide visual settings are
`Application.EnableVisualStyles` and `Application.SetColorMode`.

The windows and anyone else holding a `std::shared_ptr` share ownership; the
registry and its images live until the last holder releases it. Every member
runs on the thread that made the resources, which must be the windows' UI
thread.

Parameters
----------
limits
    The image registry's quotas (`ImageRegistryLimits`): by default 32 MiB
    encoded and 4,096 by 4,096 pixels per image, 1,024 images, 64 MiB
    encoded and 256 MiB decoded in all.

Properties
----------
check_access
    Whether the calling thread is the resources' UI thread. Members that
    must run there throw `std::logic_error` elsewhere.
images
    The image registry the windows share.
theme
    The theme every sharing window shows. Setting it (`set_theme`) is the
    same as `Window::set_theme` on any of them: each window lays out,
    repaints and raises its `theme_changed`. A null theme, a user theme,
    and a theme against which some window's inline style with custom
    properties does not compile are `std::invalid_argument`, and nothing
    changes. While a user theme replaces the program's, the program's
    theme is kept as `program_theme` and the windows keep showing the user
    theme.
theme_ptr
    The theme the windows show, shared.
automatic_colour_scheme : default ``false``
    Whether the windows follow the host's light or dark preference. Off,
    each window keeps the scheme its `PresentationSettings::colour_scheme`
    sets. On, each window takes the scheme its host reports (light where
    the host reports none), now and at each later report; a window whose
    theme has no variant for that scheme shows GUI.Forms' own theme.
    Counterpart of `Application.SetColorMode(SystemColorMode.System)`.
system_colour_hints
    The host's color hints (accent and the like) as a window last reported
    them, which theme compilation passes to the sheets' `env()` where the
    options give none. Empty before any report.
user_theme_policy : default ``UserThemePolicy::layered``
    How user themes are admitted: `layered` (a user theme's declarations
    stand where the program's declare nothing, its `!important` ones over
    the program's ordinary ones), `replaces_program_sheet` (a selected user
    theme takes the program theme's place) or `refused`. Set it before the
    first window; afterwards setting it throws `std::logic_error`.
locale
    The locale the windows format dates and numbers with: the portable
    default until the first host session seeds the host's locale, or until
    the program sets one with `set_locale`, which then stays over the
    host's. A change lays out and repaints every sharing window.
    `set_locale` throws `std::invalid_argument` for a locale
    `valid_host_locale` refuses.
locale_generation
    A number that changes with every change of `locale`, 0 while the
    portable default has never changed; controls key their caches by it.

Methods
-------
register_icon
    Registers `image`, an image of these resources, as the program icon
    `identifier`, which a user theme may replace unless `policy` is
    `IconOverride::fixed`. Throws `std::invalid_argument`, changing
    nothing, for an identifier that is not valid (`icon_identifier_valid`)
    or already registered, or an image of other resources.
load_png
    Decodes a PNG file into the registry and returns its `ImageId`, held
    to the registry's limits. Changes no window.
load_bgra32_premultiplied
    Adds an image from premultiplied BGRA8 pixels, `row_bytes` apart, and
    returns its `ImageId`. Changes no window.
replace_png
    Replaces an image's pixels with a PNG file and returns the image's new
    `ImageId`; the old identity becomes stale and is refused from then on
    (`ImageResourceError::stale_image_id`). Every sharing window repaints
    where it showed the image. A refusal leaves the image unchanged.
remove_image
    Removes an image from the registry. Returns false for an identity the
    registry does not hold. Every sharing window repaints where it showed
    the image.

See Also
--------
ImageRegistry : The registry of decoded images.
ImageList : Named images with state and density variants.
ImageAtlas : Many small generated images in one registry image.
Window : A top-level window, made with or without shared resources.

Notes
-----
User themes are chosen before the first window: `set_user_theme_policy`,
`set_user_theme` and `hold_theme_request` throw `std::logic_error` once a
window shares the resources. A theme request from the command line
(`--theme`) or the `GUI_FORMS_THEME_SHEET` variable is held until the first
window and then wins over the program's choice for the run.

When the stock icon set fails to load, the refusal is kept
(`stock_icons_refusal`) and stock icons without a theme replacement draw
nothing; it is not an exception.

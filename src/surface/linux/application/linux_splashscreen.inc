// The X11 splashscreen (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN Part S,
// D5 b): an override-redirect window typed _NET_WM_WINDOW_TYPE_SPLASH with
// an empty input region, centred on the default screen and shown before
// Application::create, on a connection of its own (no run exists yet).
// paint_splashscreen draws each frame into a CPU raster with the bundled
// fonts; present puts it with XPutImage and syncs. Included by
// linux_host.cpp inside gui_forms::host::linux_detail.
//
// The window takes the desktop's density as every run window does (audit
// N66, option a): the scale XSettingsWatch reads from Xft.dpi when the
// splash opens (the settings manager's Xft/DPI, then the root window's
// RESOURCE_MANAGER, else 1), read once, since a splash outlives no density
// change worth following. The window and the raster are the logical size
// times that scale in device pixels; frames are painted in logical units.

namespace {

class X11SplashscreenSurface final : public gui_forms::detail::SplashscreenSurface, public gui_forms::LibraryAllocated {
public:
  X11SplashscreenSurface() = default;
  ~X11SplashscreenSurface() override {
    if (image_ != nullptr) {
      // The pixels are frame_'s; XDestroyImage must not free them.
      (*image_).data = nullptr;
      XDestroyImage(image_);
    }
    if (display_ == nullptr) return;
    if (gc_ != nullptr) XFreeGC(display_, gc_);
    if (window_ != 0) XDestroyWindow(display_, window_);
    if (colormap_ != 0) XFreeColormap(display_, colormap_);
    XSync(display_, False);
    XCloseDisplay(display_);
  }
  X11SplashscreenSurface(const X11SplashscreenSurface &) = delete;
  X11SplashscreenSurface &operator=(const X11SplashscreenSurface &) = delete;
  X11SplashscreenSurface(X11SplashscreenSurface &&) = delete;
  X11SplashscreenSurface &operator=(X11SplashscreenSurface &&) = delete;

  // Connects, registers the fonts and maps the window; false when any of
  // them fails.
  [[nodiscard]] bool open(const Size size) {
    display_ = XOpenDisplay(nullptr);
    if (display_ == nullptr) return false;
    try {
      register_fonts(raster_);
    } catch (const std::exception &) {
      return false;
    }
    const int screen = DefaultScreen(display_);
    {
      // Read once on this connection and destroyed before it closes; it
      // selects the manager's events, which this connection never reads.
      const XSettingsWatch density(display_, screen);
      scale_ = density.scale();
    }
    XVisualInfo visual{};
    if (XMatchVisualInfo(display_, screen, 24, TrueColor, &visual) == 0) return false;
    visual_ = visual.visual;
    depth_ = visual.depth;
    width_ = gui_forms::detail::saturating_cast<unsigned>(std::ceil(size.width * scale_));
    height_ = gui_forms::detail::saturating_cast<unsigned>(std::ceil(size.height * scale_));
    const int x = (DisplayWidth(display_, screen) - static_cast<int>(width_)) / 2;
    const int y = (DisplayHeight(display_, screen) - static_cast<int>(height_)) / 2;
    const ::Window root = RootWindow(display_, screen);
    colormap_ = XCreateColormap(display_, root, visual_, AllocNone);
    XSetWindowAttributes attributes{};
    attributes.override_redirect = True;
    attributes.background_pixel = 0;
    attributes.border_pixel = 0;
    attributes.colormap = colormap_;
    attributes.event_mask = ExposureMask;
    window_ = XCreateWindow(display_, root, x, y, width_, height_, 0, depth_, InputOutput, visual_,
                            CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWColormap | CWEventMask,
                            &attributes);
    if (window_ == 0) return false;
    const Atom type = XInternAtom(display_, "_NET_WM_WINDOW_TYPE", False);
    const Atom splash = XInternAtom(display_, "_NET_WM_WINDOW_TYPE_SPLASH", False);
    XChangeProperty(display_, window_, type, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(&splash), 1);
    // No input: an empty input region passes the pointer to what lies
    // beneath.
    const XserverRegion empty = XFixesCreateRegion(display_, nullptr, 0);
    XFixesSetWindowShapeRegion(display_, window_, ShapeInput, 0, 0, empty);
    XFixesDestroyRegion(display_, empty);
    gc_ = XCreateGC(display_, window_, 0, nullptr);
    if (gc_ == nullptr) return false;
    // Mapped by the first present, with that frame as its background.
    return true;
  }

  bool present(const gui_forms::detail::SplashscreenFrame& frame) override {
    if (display_ == nullptr || window_ == 0) return false;
    if (frame.images != nullptr && !raster_.synchronize_images(*frame.images)) return false;
    // The raster's device pixels cover the window: the logical size times
    // the splash's scale; the damage and the paint stay logical.
    static_cast<void>(raster_.resize(frame.size, scale_));
    DamageRegion whole;
    whole.add(Rect{0.0, 0.0, frame.size.width, frame.size.height});
    raster_.begin_frame(whole);
    gui_forms::detail::paint_splashscreen(raster_, frame);
    raster_.end_frame();
    const std::byte *pixels = static_cast<const std::byte *>(raster_.pixels());
    if (pixels == nullptr || raster_.pixel_width() < width_ || raster_.pixel_height() < height_) return false;
    const std::size_t row_pixels = width_;
    if (frame_.size() != row_pixels * height_) {
      // Made once at the window's size; the image borrows frame_.
      frame_.assign(row_pixels * height_, 0U);
      if (image_ != nullptr) {
        (*image_).data = nullptr;
        XDestroyImage(image_);
      }
      image_ = XCreateImage(display_, visual_, static_cast<unsigned>(depth_), ZPixmap, 0,
                            reinterpret_cast<char *>(frame_.data()), width_, height_, 32,
                            static_cast<int>(row_pixels * 4U));
      if (image_ == nullptr) return false;
      // The raster's BGRA bytes are little-endian 32-bit words.
      (*image_).byte_order = LSBFirst;
    }
    for (unsigned row = 0; row < height_; ++row) {
      std::memcpy(frame_.data() + static_cast<std::size_t>(row) * row_pixels,
                  pixels + static_cast<std::size_t>(row) * raster_.row_bytes(), row_pixels * 4U);
    }
    // Exposures since the last frame are answered by this one.
    XEvent event{};
    bool exposed = XCheckWindowEvent(display_, window_, ExposureMask, &event) == True;
    while (exposed) exposed = XCheckWindowEvent(display_, window_, ExposureMask, &event) == True;
    if (!shown_) {
      // Paint first, then display: the first frame becomes the window's
      // background before the map, so the server shows the window with it
      // (a put before the window is viewable would be lost, and the map
      // alone shows the black background pixel).
      const Pixmap first = XCreatePixmap(display_, window_, width_, height_, static_cast<unsigned>(depth_));
      if (first != 0) {
        XPutImage(display_, first, gc_, image_, 0, 0, 0, 0, width_, height_);
        XSetWindowBackgroundPixmap(display_, window_, first);
        // The window holds the background; the pixmap's id is not needed.
        XFreePixmap(display_, first);
      }
      // first-frame-show: the frame is the window's background first.
      XMapRaised(display_, window_);
      shown_ = true;
    }
    XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0, width_, height_);
    XSync(display_, False);
    return true;
  }

private:
  Display *display_{};
  Visual *visual_{};
  int depth_{};
  // The first present mapped the window.
  bool shown_{};
  Colormap colormap_{};
  ::Window window_{};
  GC gc_{};
  XImage *image_{};
  // The desktop's device scale when the splash opened, in [1, maximum_x11_scale].
  double scale_{1.0};
  // The window's size in device pixels.
  unsigned width_{};
  unsigned height_{};
  std::vector<std::uint32_t> frame_{};
  render::SkiaRaster raster_{};
};

} // namespace

std::unique_ptr<gui_forms::detail::SplashscreenSurface> open_x11_splashscreen(const Size size) {
  std::unique_ptr<gui_forms::detail::SplashscreenSurface> result;
  std::unique_ptr<X11SplashscreenSurface> surface = std::make_unique<X11SplashscreenSurface>();
  if (!(*surface).open(size)) return result;
  result = std::move(surface);
  return result;
}

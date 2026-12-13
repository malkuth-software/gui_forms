#pragma once
// The Wayland host's state (wayland_host.cpp, wayland_window.cpp,
// wayland_input.cpp, wayland_services.cpp, wayland_dialogs.cpp): the run's
// connection and globals, its seat, its windows and their surfaces.
//
// Structure follows the X11 host (../application/linux_host_internal.hpp):
// a Runtime owns the connection, the wake pipe, the action queue and the
// windows; a NativeWindow owns one window's surfaces, raster, damage,
// session and services; a Windowing is the run's HostWindowing. The
// decisions that need no Wayland object are the plain rules in
// src/host/linux/wayland/wayland_rules.hpp.
//
// Execution: one thread, the UI thread. libwayland calls the listeners from
// wl_display_dispatch_pending inside Runtime::step; a listener that reaches
// a window's model goes through the fail-fast gate
// (gui_forms::detail::call_failing_fast), so no exception unwinds into
// libwayland's C frames. The other listeners only record state and are
// noexcept.
//
// Coordinates: Wayland surface coordinates are GUI.Forms logical units, so
// pointer, touch and configure values reach the model unconverted; buffers
// are device pixels (the window's scale times the logical size). Wayland
// has no global coordinates: the run's windowing puts every toplevel's
// window geometry at the desktop origin and each popup where its configure
// put it relative to its parent (HostWindowFrame).
#include "../../../render/skia/raster/skia_raster.hpp"
#include "../../../core/resources/fonts/bundled_font_set.hpp"
#include "../../../host/linux/application/linux_input_rules.hpp"
#include "../../../host/linux/wayland/wayland_rules.hpp"
#include "../../../host/touch/touch_contact_rules.hpp"
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/controls/window_capsule.hpp"
#include "gui_forms/platform/linux_host.hpp"
#include "gui_forms/types/extent/extent.hpp"

#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "pointer-gestures-unstable-v1-client-protocol.h"
#include "presentation-time-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <stxlib/threads.hpp>

#include <time.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::host::wayland_detail {

class Runtime;
class NativeWindow;

// --- Buffers ----------------------------------------------------------------

// One wl_shm buffer: a sealed memfd mapped here and shared with the
// compositor through a pool, XRGB8888 (the raster's premultiplied BGRA rows
// as they are; the compositor ignores the fourth byte, so the buffer goes
// out opaque). Busy from its attach until the compositor's release. Owned
// by its SurfaceBuffers; the listener's data is this object, which never
// moves (held by unique_ptr).
class ShmBuffer final {
public:
  ShmBuffer() = default;
  ShmBuffer(const ShmBuffer &) = delete;
  ShmBuffer &operator=(const ShmBuffer &) = delete;
  ShmBuffer(ShmBuffer &&) = delete;
  ShmBuffer &operator=(ShmBuffer &&) = delete;
  ~ShmBuffer();
  // Makes the buffer for `extent` (each side 1 to 16384); false, holding
  // nothing, when the memory or the pool cannot be made.
  [[nodiscard]] bool create(wl_shm *shm, DeviceExtent extent);
  // Destroys the wl_buffer and pool and unmaps the memory. A busy buffer
  // the compositor still reads is destroyed too: the compositor keeps its
  // own mapping of the pool until it has finished with it.
  void release() noexcept;
  wl_buffer *buffer{};
  // The mapping: stride * extent.height bytes.
  std::byte *pixels{};
  std::size_t bytes{};
  std::size_t stride{};
  DeviceExtent extent{};
  bool busy{};

private:
  wl_shm_pool *pool_{};
};

// The buffers one surface presents through: at most three (triple
// buffering when the compositor holds two), made at the surface's buffer
// extent and remade when it changes, each with the rectangles it still owes
// (wayland_note_present).
class SurfaceBuffers final {
public:
  static constexpr std::size_t capacity = 3U;
  SurfaceBuffers();
  // Picks a free buffer of `extent` (making one where fewer than three
  // exist), copies into it from `pixels` (the raster's rows, `row_bytes`
  // apart, the same extent) what it owes and `presented`, and attaches it
  // to `surface` with `presented` as its buffer damage. False, attaching
  // nothing and leaving every buffer's debt as it was, when all are busy or
  // none can be made: the caller presents again after the next release.
  [[nodiscard]] bool attach(wl_shm *shm, wl_surface *surface, const std::byte *pixels, std::size_t row_bytes,
                            DeviceExtent extent, const std::vector<WaylandPixelRect> &presented);
  // Whether a buffer is free, or a slot empty, so one of `extent` can be
  // attached now.
  [[nodiscard]] bool available(DeviceExtent extent) const noexcept;
  void release() noexcept;

private:
  std::array<std::unique_ptr<ShmBuffer>, capacity> buffers_{};
  std::vector<WaylandBufferOwed> owed_;
  std::vector<WaylandPixelRect> copy_;
};

// --- Outputs and the seat ---------------------------------------------------

// One wl_output (registry name `name`), its geometry's position, its
// current mode and its scale; `done` once the first done event came.
struct Output final {
  Runtime *runtime{};
  wl_output *output{};
  std::uint32_t name{};
  std::int32_t x{};
  std::int32_t y{};
  std::int32_t mode_width{};
  std::int32_t mode_height{};
  std::int32_t refresh_millihertz{};
  std::int32_t scale{1};
  std::int32_t transform{};
  bool done{};
};

// Which part of a window a wl_surface is: its content, or the client-side
// title strip above it (FrameStrip). The surface's user data is the tag;
// a surface without one (the cursor's) is not the run's.
enum class SurfacePart : std::uint8_t { content, strip };
struct SurfaceTag final {
  NativeWindow *window{};
  SurfacePart part{SurfacePart::content};
};

// A touch contact in progress: the window and part its down landed on
// (the protocol sends later events by contact id only).
struct TouchContactTarget final {
  std::int32_t id{};
  std::weak_ptr<NativeWindow> window{};
  SurfacePart part{SurfacePart::content};
  Point position{};
};

// The run's seat (the first the compositor announces): its devices, the
// keyboard's xkbcommon state, the surfaces in focus, the axis frame being
// gathered and the serials later requests need.
struct Seat final {
  Runtime *runtime{};
  wl_seat *seat{};
  std::uint32_t name{};
  wl_pointer *pointer{};
  wl_keyboard *keyboard{};
  wl_touch *touch{};
  wp_cursor_shape_device_v1 *cursor_shape{};
  zwp_pointer_gesture_swipe_v1 *swipe{};
  zwp_pointer_gesture_pinch_v1 *pinch{};
  zwp_pointer_gesture_hold_v1 *hold{};
  wl_data_device *data_device{};
  // xkbcommon: the compositor's keymap and its state, both owned.
  xkb_keymap *keymap{};
  xkb_state *keyboard_state{};
  // The pointer's surface (its window held weakly: a window closing under
  // the pointer gets no leave), part and position, the serial of its enter
  // (wl_pointer.set_cursor needs it) and the buttons held.
  std::weak_ptr<NativeWindow> pointer_window{};
  SurfacePart pointer_part{SurfacePart::content};
  Point pointer_position{};
  std::uint32_t pointer_enter_serial{};
  std::uint32_t buttons_held{};
  // The keyboard's surface's window.
  std::weak_ptr<NativeWindow> keyboard_window{};
  // The serial of the latest press (button, key, touch down): xdg_popup.grab,
  // move, resize and set_selection take it; the press's time too.
  std::uint32_t input_serial{};
  std::uint32_t press_serial{};
  // One wl_pointer frame's axis events, and the precise scroll they make.
  WaylandAxisFrame axis_frame{};
  bool axis_pending{};
  std::uint32_t axis_time{};
  WaylandScrollState scroll{};
  // The touchpad pinch's absolute scale (linux_input_rules' pinch rule)
  // and the window each gesture began over.
  linux_detail::LinuxPinchState pinch_state{};
  std::weak_ptr<NativeWindow> gesture_window{};
  // Key repeat, from wl_keyboard.repeat_info.
  WaylandKeyRepeat repeat{};
  // The time of the key event that armed the repeat.
  std::uint32_t repeat_time{};
  // Touch contacts by protocol id.
  std::vector<TouchContactTarget> contacts{};
  // The cursor the pointer shows now, for set_cursor's change test.
  CursorKind cursor{CursorKind::arrow};
  bool cursor_set{};
};

// --- The client-side title strip ------------------------------------------

// The title strip of a toplevel the compositor does not decorate (Weston
// offers no xdg-decoration): GUI.Forms' own window chrome, as the surface
// window manager draws its frames (src/host/surface/manager, FrameChrome):
// a window-frame panel with the title and the window capsule, styled by
// the program's theme, in a raster of its own on a wl_subsurface above the
// content. The capsule is interactive: its gestures reach the strip as
// commands (WindowCapsuleRequest), which move, maximize, minimize or close
// the toplevel. A press elsewhere on the strip moves the window (a double
// click maximizes or restores).
class FrameStrip final {
public:
  static constexpr double height = 28.0;
  FrameStrip(NativeWindow &window, std::string_view title);
  FrameStrip(const FrameStrip &) = delete;
  FrameStrip &operator=(const FrameStrip &) = delete;
  FrameStrip(FrameStrip &&) = delete;
  FrameStrip &operator=(FrameStrip &&) = delete;
  ~FrameStrip();
  // Makes the strip's surface as a desynchronized subsurface of the
  // window's, at (0, -height); releases it again (hidden, full screen,
  // server-side decorations).
  void create_surface();
  void destroy_surface() noexcept;
  void set_title(std::string_view title);
  void set_active(bool active);
  void set_maximized(bool maximized);
  // The strip's logical width (the content's) and scale.
  void resize(double width, const WaylandSurfaceScale &scale);
  // Paints its damage and commits it to its surface; nothing when nothing
  // changed or every buffer is busy (it tries again on the next update).
  void update();
  // The strip model's next timer or animation frame, while it shows.
  [[nodiscard]] stxlib::Optional<FrameTime> next_wake() const noexcept;
  // Pointer input on the strip, in strip coordinates (the window
  // geometry's: the strip is its top), with the press's serial for a move
  // or resize. A touch on the strip arrives here as the primary button.
  void pointer(const PointerEvent &event, std::uint32_t serial);
  // The capsule's command (WindowCapsuleRequest), for the toplevel.
  void command(const WindowCapsuleRequest &request);
  [[nodiscard]] bool shown() const noexcept { return surface != nullptr; }
  wl_surface *surface{};
  wl_subsurface *subsurface{};
  wp_viewport *viewport{};
  SurfaceTag tag{};
  // The strip's own click count (a double click on the title maximizes).
  linux_detail::LinuxClickHistory click_history{};

private:
  HostDispatchResult dispatch(HostEventPayload payload);
  void layout();
  // Owner of this object (observing): the strip is its member.
  NativeWindow &window_;
  // Each member is declared after what it borrows: the model paints with
  // the raster, the session holds the model.
  render::SkiaRaster raster_;
  std::shared_ptr<Panel> root_;
  std::shared_ptr<Label> title_;
  std::shared_ptr<WindowCapsule> capsule_;
  std::unique_ptr<gui_forms::Window> model_;
  std::unique_ptr<HostSession> session_;
  SubscriptionToken capsule_token_;
  SurfaceBuffers buffers_;
  DamageRegion damage_;
  std::vector<WaylandPixelRect> presented_;
  Size size_{1.0, height};
  Rect capsule_bounds_{};
  WaylandSurfaceScale scale_{};
  bool scale_applied_{};
  bool first_{true};
  bool maximized_{};
  bool active_{};
  std::uint64_t sequence_{};
  std::uint32_t press_serial_{};
};

// --- Services, windows and the run -----------------------------------------

class Services final : public HostServices {
public:
  explicit Services(NativeWindow &window);
  Services(const Services &) = delete;
  Services &operator=(const Services &) = delete;
  Services(Services &&) = delete;
  Services &operator=(Services &&) = delete;
  ~Services() override;

protected:
  HostMonitorResult query_monitors_impl() override;
  // The cursor through wp_cursor_shape_v1 where the compositor offers it,
  // otherwise the cursor theme's image (wl_cursor) on the seat's cursor
  // surface; only while the pointer is over this window (Wayland sets the
  // cursor per pointer enter).
  HostServiceStatus set_cursor_impl(CursorKind cursor) override;
  // Wayland grabs the pointer implicitly while a button is held, which is
  // what capture asks for: accepted, nothing native.
  HostServiceStatus set_pointer_capture_impl(bool captured, std::uint64_t) override;
  // The title (xdg_toplevel.set_title and the strip), the minimum size
  // (set_min_size), the window state (set_maximized, set_minimized and
  // their reverses) and the border style none (no strip). The rest the
  // protocol has no request for.
  [[nodiscard]] WindowChromeFields supported_window_chrome() const noexcept override;
  HostWindowChromeResult apply_window_chrome_impl(const WindowChrome &chrome, WindowChromeFields fields) override;
#if !defined(GUI_FORMS_HIGH_INTEGRITY) || defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
  // Text through wl_data_device's selection (text/plain;charset=utf-8,
  // then UTF8_STRING and text/plain), as the run's Clipboard holds it.
  HostClipboardTextResult read_clipboard_text_impl() override;
  HostServiceStatus write_clipboard_text_impl(std::string_view text) override;
#endif
  // The retained dialogs (../services/retained_dialogs.inc), as on X11.
  HostDialogResult show_dialog_impl(const HostDialogRequest &request) override;
  // Wayland has no bell: unsupported.
  HostServiceStatus play_sound_cue_impl(const HostSoundCueRequest &) override;

private:
  NativeWindow &window_;
};

// The run's wake pipe, as the X11 host's (A-gf-host-01-F8): both ends, closed
// when the last holder goes.
struct WakePipe final {
  int descriptors[2]{-1, -1};
  WakePipe() = default;
  WakePipe(const WakePipe &) = delete;
  WakePipe &operator=(const WakePipe &) = delete;
  WakePipe(WakePipe &&) = delete;
  WakePipe &operator=(WakePipe &&) = delete;
  ~WakePipe();
};
struct Wake final {
  std::shared_ptr<const WakePipe> pipe{};
  void operator()() const noexcept;
};
enum class ActionKind : std::uint8_t { close, show, hide, fullscreen };
struct Action final {
  std::weak_ptr<NativeWindow> window;
  ActionKind kind;
};
struct ActionQueue final {
  stxlib::Mutex mutex;
  std::deque<Action> pending;
  Wake wake;
  void post(Action action);
};
struct WindowAction final {
  std::weak_ptr<NativeWindow> window;
  std::weak_ptr<ActionQueue> queue;
  ActionKind kind;
  void operator()() const;
};

// What a window is to the compositor.
enum class SurfaceRole : std::uint8_t { toplevel, popup };

// One presentation feedback object waiting for its frame's presented or
// discarded event; its window is the listener's context.
struct PresentationFeedback final {
  NativeWindow *window{};
  wp_presentation_feedback *feedback{};
};

class NativeWindow final : public std::enable_shared_from_this<NativeWindow> {
public:
  NativeWindow(Runtime &runtime, LinuxApplicationWindow entry, NativeWindow *owner);
  NativeWindow(const NativeWindow &) = delete;
  NativeWindow &operator=(const NativeWindow &) = delete;
  NativeWindow(NativeWindow &&) = delete;
  NativeWindow &operator=(NativeWindow &&) = delete;
  ~NativeWindow();
  void attach();
  void ready();
  void update();
  void action(ActionKind kind);
  void close(HostCloseReason reason, bool force = false);
  HostDispatchResult dispatch(HostEventPayload payload);
  HostDialogResult dialog(const HostDialogRequest &request);

  // Showing (wayland_window.cpp). The role objects (xdg_surface and
  // xdg_toplevel or xdg_popup) are made by each show and destroyed by each
  // hide: a popup cannot be mapped twice, and a toplevel unmapped starts
  // again from its first commit, so both take the same path. The first
  // commit carries no buffer; the configure that answers it gives the
  // size, and the surface is mapped only by the first complete frame
  // present() commits (paint first, then display: no empty frame shows).
  void create_role();
  void destroy_role() noexcept;
  [[nodiscard]] xdg_positioner *make_positioner() const;

  // Configures. The toplevel's configure is held until its xdg_surface's,
  // which applies it (wayland_apply_configure) and owes the acknowledgement
  // to the next commit.
  void toplevel_configure(const WaylandToplevelConfigure &configure);
  void popup_configure(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height);
  void surface_configure(std::uint32_t serial);
  void decoration_mode(bool server_side);
  // The content's logical size, reported to the session first: a refused
  // resize leaves the window's extent as it was.
  void apply_content(Size next);
  // The scale's inputs changed (an output entered, left or changed, a
  // fractional preference): the scale is computed again and applied.
  void scale_inputs_changed();
  // Frame pacing: the frame callback's done, a presentation feedback's
  // presented or discarded.
  void frame_done(std::uint32_t time);
  void presented(PresentationFeedback *source, std::uint64_t presented_nanoseconds,
                 std::uint32_t refresh_nanoseconds);
  void feedback_finished(PresentationFeedback *source) noexcept;
  // The output's nominal rate as nominal timing (as the X11 host's),
  // unless presentation feedback holds display timing at it.
  void report_nominal_rate();
  // Requests on the toplevel.
  void request_move(std::uint32_t serial);
  void request_resize(WaylandFrameEdge edge, std::uint32_t serial);
  [[nodiscard]] bool resizable() const noexcept;
  void toggle_maximized();
  void minimize();
  // Window chrome (Services::apply_window_chrome_impl).
  void set_title(std::string_view title);
  void apply_window_state(FormWindowState state);
  void set_borderless(bool none);
  void write_size_limits();
  // The client-side strip: allowed while the compositor does not decorate
  // and the border style is not none; shown or hidden by each configure
  // (not in full screen).
  [[nodiscard]] bool strip_allowed() const noexcept;
  void update_strip(bool shown);
  [[nodiscard]] double strip_height() const noexcept;
  // The window geometry: the content and, shown, the strip above it.
  [[nodiscard]] Size geometry_size() const noexcept;
  [[nodiscard]] Point content_in_geometry() const noexcept;
  // The frame in the run's desktop coordinates (see the header comment).
  [[nodiscard]] HostWindowFrame frame() const;
  [[nodiscard]] Point desktop_content_origin() const noexcept;
  HostServiceStatus request_frame(Rect wanted);
  [[nodiscard]] Size minimum_size() const noexcept;
  // The window this window's keys go to: itself, or for a popup the
  // toplevel that owns it (a popup's keys reach its owner, whose model
  // routes them to the popup, as on X11).
  [[nodiscard]] NativeWindow &key_window() noexcept;

  // Input (wayland_input.cpp), in this window's logical coordinates.
  void pointer_event(PointerEvent pointer, std::uint32_t serial, std::uint32_t button);
  void update_cursor(Point position);
  void key_event(std::uint32_t key, bool pressed, bool repeat, std::uint32_t time);
  void touch_event(touch_detail::TouchSampleAction action, std::uint32_t contact, Point position,
                   std::uint32_t time, std::uint32_t serial);
  int touch_hold_service(std::uint64_t now_nanoseconds);
  void gesture_event(GestureEvent gesture);

  // Painting and presenting (wayland_window.cpp), as the X11 host's
  // update: the live frames gathered and composed, the retained damage
  // painted, the rectangles presented once.
  bool gather_live_frames();
  void compose_live_frames();
  void report_live_shown(std::size_t source);
  bool report_presented(const stxlib::Optional<PaintReceipt> &receipt, std::uint64_t elapsed,
                        PresentedArea copied);
  // Copies `rectangles` (logical) of the raster into a free buffer and
  // commits it with a frame callback and presentation feedback; the owed
  // acknowledgement goes first. False when nothing could be attached.
  bool present(std::span<const Rect> rectangles, PresentedArea &copied);
  // The buffer scale or viewport, the window geometry and the opaque
  // region, before a commit.
  void write_surface_state();
  // An owed acknowledgement committed with no new buffer.
  void commit_acknowledgement();
  void frame_capture_if_due(bool covers_window);

  Runtime &runtime;
  LinuxApplicationWindow entry;
  HostWindowId window_id{};
  bool initial{true};
  // The owner (observing): a popup's parent and a dialog's or owned
  // window's parent. It outlives this window: Runtime::reclaim keeps a
  // closed window while a window it owns is open.
  NativeWindow *owner{};
  SurfaceRole role{SurfaceRole::toplevel};
  // A Splash: no input region, no grab.
  bool splash{};
  // A popup menu: it grabs the seat when its parent allows it.
  bool grabs{};
  bool grabbed{};
  SurfaceTag tag{};
  wl_surface *surface{};
  wp_viewport *viewport{};
  wp_fractional_scale_v1 *fractional{};
  xdg_surface *shell_surface{};
  xdg_toplevel *toplevel{};
  xdg_popup *popup{};
  zxdg_toplevel_decoration_v1 *decoration{};
  wl_callback *frame_callback{};
  std::vector<std::unique_ptr<PresentationFeedback>> feedback;
  // The configure in flight: the toplevel's (held until its surface's),
  // the popup's place relative to its parent's geometry and its size, the
  // serial to acknowledge before the next commit.
  WaylandToplevelConfigure pending_toplevel{};
  WaylandToplevelConfigure last_toplevel{};
  bool toplevel_pending{};
  Point popup_position{};
  Size popup_size{};
  std::uint32_t reposition_token{};
  std::optional<std::uint32_t> owed_ack{};
  bool configured{};
  WaylandToplevelState toplevel_state{};
  // The compositor decorates the toplevel (xdg-decoration server side).
  bool server_decorated{};
  // Window's FormBorderStyle none: no strip; a fixed style: no resize.
  bool borderless{};
  bool chrome_border_fixed{};
  std::unique_ptr<FrameStrip> strip;
  // Mapped: a buffer is committed on the role. visible: the program wants
  // it shown (a show not yet followed by a hide).
  bool mapped{};
  bool visible{};
  bool closed{};
  bool modal{};
  bool outside_modality{};
  bool utility{};
  bool suspended{};
  bool activated{};
  // A frame callback is outstanding: the window paints nothing until it
  // comes (never faster than the compositor asks).
  bool frame_pending{};
  // The scale: the outputs the surface is on and the fractional
  // preference, and what they give.
  std::vector<wl_output *> entered_outputs;
  std::uint32_t preferred_120ths{};
  WaylandSurfaceScale surface_scale{};
  bool scale_applied{};
  // The surface state written last (write_surface_state).
  WaylandPixelRect applied_geometry{};
  Size opaque_size{};
  // The content as the model holds it, in device pixels at the window's
  // scale (RasterExtent), and its logical size as last configured or
  // asked for.
  gui_forms::detail::RasterExtent extent;
  Size content{};
  [[nodiscard]] Size size() const noexcept { return extent.logical().size(); }
  [[nodiscard]] double scale() const noexcept { return extent.scale().value(); }
  // The popup's desktop origin as the program asked for it.
  Point popup_origin{};
  // Chrome state kept for later requests.
  Size chrome_minimum_size{};
  FormWindowState chrome_window_state{FormWindowState::normal};
  bool fullscreen_requested{};
  std::optional<NativeWindowState> reported_window_state;
  bool raster_holds_frame{};
  bool frame_capture_completed{};
  bool frame_capture_saved{};
  bool nominal_rate_read{};
  std::unique_ptr<Services> services;
  std::unique_ptr<HostSession> session;
  render::SkiaRaster raster;
  DamageRegion damage;
  SurfaceBuffers buffers;
  std::vector<WaylandPixelRect> present_rects;
  SubscriptionToken closing_token;
  std::uint64_t sequence{};
  linux_detail::LinuxClickHistory click_history{};
  touch_detail::TouchTracker touch_tracker{};
  std::array<bool, 256> pressed_keys{};
  // The live frames of one tick, as the X11 host keeps them.
  std::vector<LiveSurfacePresentation> live_updates;
  std::vector<LiveSurfaceFrame> live_frames;
  std::vector<bool> live_reported;
  std::vector<std::size_t> live_frame_sources;
  std::vector<Rect> live_regions;
  std::vector<std::uint64_t> live_frame_pixels;
  std::vector<std::uint64_t> live_frame_rectangles;
  bool live_region_lost{};
  bool live_idle{};
};

// How long a loop may wait after a turn, and whether any window is open.
struct RunWait final {
  int milliseconds{-1};
  bool active{};
};

// The run's clipboard: the text the program offers through its own
// wl_data_source, and the compositor's current selection offer with the
// types it lists.
struct Clipboard final {
  wl_data_source *source{};
  std::string text;
  std::uint64_t generation{};
  wl_data_offer *offer{};
  std::vector<std::string> offer_types;
  // An offer announced by data_offer, gathering its types until the
  // selection event names it (or another comes).
  wl_data_offer *incoming{};
  std::vector<std::string> incoming_types;
};

class Windowing;

class Runtime final {
public:
  // Takes `display` (connected, or null): owned from here on, and
  // disconnected by the teardown.
  explicit Runtime(wl_display *display);
  // The wake pipe, the registry and its globals, the outputs and the seat
  // (two roundtrips). Throws std::runtime_error when the connection fails.
  void initialize();
  // Whether the required globals were bound (wl_compositor 4, wl_shm,
  // xdg_wm_base) and xkbcommon has a context: a run without them falls
  // back to X11.
  [[nodiscard]] bool usable() const noexcept;
  Runtime(const Runtime &) = delete;
  Runtime &operator=(const Runtime &) = delete;
  Runtime(Runtime &&) = delete;
  Runtime &operator=(Runtime &&) = delete;
  ~Runtime();
  void close_down();
  std::shared_ptr<NativeWindow> add(LinuxApplicationWindow entry, NativeWindow *owner = nullptr,
                                    HostWindowId window_id = {}, bool initial = true);
  // One loop turn: woken work, Wayland events (read from the socket when
  // it is readable), every window's update, then a wait for the socket,
  // the wake pipe or the earliest deadline.
  void step(int maximum_wait = -1);
  bool run_woken_work();
  RunWait service_windows(int maximum_wait);
  // Reads and dispatches what the socket holds, waiting at most
  // `milliseconds` (negative: no bound) for it or the wake pipe.
  void wait_and_dispatch(int milliseconds);
  void reclaim();
  void report_activation();
  void report_displays();
  [[nodiscard]] std::uint64_t event_time_nanoseconds(std::uint32_t milliseconds) noexcept;
  // The monitors in logical units (wl_output: mode over scale, at the
  // geometry's position), or one 1920x1080 monitor before any output.
  void query_monitors(HostMonitorResult &result) const;
  [[nodiscard]] const Output *output(wl_output *output) const noexcept;
  // The largest scale of the outputs (at least 1): a window's scale before
  // its surface entered one.
  [[nodiscard]] std::int32_t largest_output_scale() const noexcept;
  // The seat's cursor for `window` (its pointer focus): set_cursor's work.
  HostServiceStatus set_cursor(NativeWindow &window, CursorKind cursor);
  // Key repeat and touch holds are deadlines on this loop.
  int service_key_repeat(std::uint64_t now_nanoseconds);
  // Clipboard (wayland_services.cpp).
  HostClipboardTextResult read_clipboard_text();
  HostServiceStatus write_clipboard_text(std::string_view text);

  wl_display *display{};
  wl_registry *registry{};
  wl_compositor *compositor{};
  wl_subcompositor *subcompositor{};
  wl_shm *shm{};
  xdg_wm_base *shell{};
  std::uint32_t shell_version{};
  wp_presentation *presentation{};
  clockid_t presentation_clock{CLOCK_MONOTONIC};
  wp_viewporter *viewporter{};
  wp_fractional_scale_manager_v1 *fractional_scale{};
  zxdg_decoration_manager_v1 *decorations{};
  zwp_pointer_gestures_v1 *gestures{};
  std::uint32_t gestures_version{};
  wp_cursor_shape_manager_v1 *cursor_shapes{};
  wl_data_device_manager *data_devices{};
  // wl_cursor fallback: the theme at the largest output scale, and the
  // seat's cursor surface.
  wl_cursor_theme *cursor_theme{};
  std::int32_t cursor_theme_scale{};
  wl_surface *cursor_surface{};
  std::vector<std::unique_ptr<Output>> outputs;
  std::unique_ptr<Seat> seat;
  xkb_context *keyboard_context{};
  Clipboard clipboard;
  HostEventClock event_clock{};
  std::uint32_t last_event_time{};
  std::uint64_t event_time_wraps{};
  bool event_time_seen{};
  int wake_pipe[2]{-1, -1};
  std::shared_ptr<WakePipe> wake_channel{};
  std::shared_ptr<ActionQueue> actions;
  std::vector<std::shared_ptr<NativeWindow>> windows;
  std::unique_ptr<Windowing> windowing;
  // The run's bundled fonts, which every window and strip registers.
  std::shared_ptr<gui_forms::detail::BundledFontSet> fonts;
  bool ever_activated{};
  std::vector<HostMonitor> device_monitors;
};

class Windowing final : public HostWindowing {
public:
  explicit Windowing(Runtime &runtime);
  HostWindowAdmission open(LinuxApplicationWindow entry, bool runtime);
  void report_native_frame(NativeWindow &window);
  [[nodiscard]] bool supports_popup_windows() const noexcept override;
  [[nodiscard]] bool supports_splash_windows() const noexcept override;
  // Buffers go out opaque (XRGB8888): no shadow or fade around popups.
  [[nodiscard]] bool transient_windows_translucent() const noexcept override;
  [[nodiscard]] bool supports_modal_windows() const noexcept override;

protected:
  HostWindowFrameResult frame_impl(HostWindowId window) override;
  HostServiceStatus request_frame_impl(HostWindowId window, Rect content) override;
  HostScreenPointResult pointer_position_impl() override;
  HostWindowAtResult window_at_impl(DesktopLogicalPoint point) override;
  HostServiceStatus bring_to_front_impl(HostWindowId window) override;
  HostServiceStatus destroy_window_impl(HostWindowId window) override;
  HostMonitorResult query_monitors_impl() override;
  void query_monitors_into_impl(HostMonitorResult &result) override;
  HostServiceStatus show_impl(HostWindowId window) override;
  HostServiceStatus hide_impl(HostWindowId window) override;
  HostServiceStatus run_modal_impl(HostWindowId window) override;

private:
  NativeWindow *native(HostWindowId window) noexcept;
  [[nodiscard]] bool owned_by(HostWindowId window, HostWindowId ancestor) const noexcept;
  // Owner of this object (observing).
  Runtime &runtime_;
};

// The open operation the program receives (LinuxOpenWindow), as on X11.
struct RunOpenState final {
  const stxlib::ThreadIdentity thread{stxlib::current_thread()};
  Windowing *windowing{};
};
struct RunOpen final {
  std::weak_ptr<RunOpenState> owner{};
  HostWindowAdmission operator()(LinuxApplicationWindow entry) const;
};
class WindowingEndGuard final {
public:
  WindowingEndGuard(RunOpenState *state, LinuxApplicationOptions *options, Windowing *windowing) noexcept
      : state_(state), options_(options), windowing_(windowing) {}
  WindowingEndGuard(const WindowingEndGuard &) = delete;
  WindowingEndGuard &operator=(const WindowingEndGuard &) = delete;
  WindowingEndGuard(WindowingEndGuard &&) = delete;
  WindowingEndGuard &operator=(WindowingEndGuard &&) = delete;
  ~WindowingEndGuard();

private:
  RunOpenState *state_;
  LinuxApplicationOptions *options_;
  Windowing *windowing_;
};

// The host's capabilities ("linux-wayland").
[[nodiscard]] HostCapabilities wayland_capabilities();
HostDialogResult retained_dialog(NativeWindow &owner, const HostDialogRequest &request);
// The run's seat (wayland_input.cpp): its listeners bind the devices its
// capabilities name; release_seat releases them and it.
void bind_seat(Runtime &runtime, wl_seat *seat, std::uint32_t name);
void release_seat(Seat &seat) noexcept;
// The data device for the seat, once both exist (wayland_services.cpp).
void bind_data_device(Runtime &runtime);
void release_clipboard(Runtime &runtime) noexcept;
// FrameClock nanoseconds now.
[[nodiscard]] std::uint64_t now_nanoseconds() noexcept;
// The surface's tag, or null for a surface that is not the run's.
[[nodiscard]] SurfaceTag *surface_tag(wl_surface *surface) noexcept;
// The window a tag names, shared (null when it is closed or gone).
[[nodiscard]] std::shared_ptr<NativeWindow> tagged_window(Runtime &runtime, const SurfaceTag *tag);

} // namespace gui_forms::host::wayland_detail

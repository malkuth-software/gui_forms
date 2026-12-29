#pragma once
// The single-surface window manager (owner decision, 2026-11-15):
// surface_manager.cpp (the run, its windows and the compositing),
// surface_windowing.cpp, surface_services.cpp and surface_dialogs.cpp. The
// host supplies one surface, its input and a present call
// (surface_host.hpp); everything else is here, in portable C++.
//
// Shape:
// - Every window of the run paints into its own CPU Skia raster, as on the
//   desktop hosts. The desk (desk/surface_desk.hpp) keeps the layers.
// - Each turn the manager composes the damaged part of the scene into the
//   host's surface (compose/surface_compose.hpp): the frames' edges, their
//   title strips (small GUI.Forms windows, FrameChrome), the client
//   rasters, the minimised windows' tabs and, where the host has no cursor,
//   a drawn one. Then it presents the damaged device rectangles.
// - Damage is limited: a window's paint damages its own rectangles, a
//   move or restack the old and new frames, nothing is composed while
//   nothing changed, and nothing animates without a live surface asking
//   for frames.
//
// Threads: every type here lives on the run's thread. Only the wake
// handlers it installs are called from other threads, and they only wake
// the host's input queue.
#include "surface_host.hpp"
#include "../desk/surface_desk.hpp"
#include "../../touch/touch_contact_rules.hpp"
#include "../../../render/skia/raster/skia_raster.hpp"
#include "gui_forms/basic_controls.hpp"
#include "gui_forms/controls/window_capsule.hpp"
#include "gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp"
#include "gui_forms/host/windowing/first_frame_show.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <stxlib/threads.hpp>
#include <vector>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::host::surface_detail {

struct Runtime;
struct NativeWindow;

// The host's surface as the presentation shim's direct path: the manager's
// reference implementation of the contract (docs/user/presentation.md).
// acquire grants the host's surface (asking the host again only for a new
// size, which holds nothing yet: age 0; the surface kept since the last
// present has age 1, since the host keeps what the manager wrote).
// present hands the damage to SurfaceHost::present and maps its result:
// presented, pending (the host reads later; a presented record releases
// it), inactive, failed. release forgets the surface, so that the next
// acquire asks the host again. The host outlives the path; the manager's
// thread only.
class SurfaceHostDirectPath final : public presentation::PresentationDirectPath, public LibraryAllocated {
public:
    explicit SurfaceHostDirectPath(SurfaceHost& host) noexcept : host_(host) {}
    presentation::DirectAcquire acquire(presentation::PresentExtent extent) override;
    presentation::PresentOutcome present(std::span<const presentation::PresentRect> damage) override;
    void release() noexcept override;
    // The moves the next present hands the host with its rectangles (the
    // surface's pixels the compose moved in place, in order); present
    // forgets them.
    void add_move(SurfaceMove move);
    void clear_moves() noexcept { moves_.clear(); }

private:
    SurfaceHost& host_;
    SurfaceView view_{};
    std::uint32_t age_{};
    // The damage in the host's rectangle type, and the moves, reused.
    std::vector<SurfaceDeviceRect> rects_{};
    std::vector<SurfaceMove> moves_{};
};

// The wake every model's handlers call, from any thread. `queue` is the
// host's, which outlives the handlers.
struct Wake final {
    SurfaceInputQueue* queue{};
    void operator()() const noexcept;
};

// A window request published to the program (show, hide, close, full
// screen), callable from any thread: queued, and run by the next turn.
enum class ActionKind : std::uint8_t { close, show, hide, fullscreen };
struct Action final {
    std::weak_ptr<NativeWindow> window{};
    ActionKind kind{ActionKind::close};
};
struct ActionQueue final {
    explicit ActionQueue(SurfaceInputQueue& wakes) : input(&wakes) {}
    SurfaceInputQueue* input;
    stxlib::Mutex mutex;
    std::deque<Action> pending;
    void post(Action action);
};

// The state the manager reports to every window: it composes with alpha,
// so the transparent backdrop is supported and the materials are not.
[[nodiscard]] CompositorState surface_compositor_state();

// Every raster borrows the run's one bundled font set (as on the desktop
// hosts). Throws when the faces cannot be registered.
void register_fonts(render::SkiaRaster& raster, const std::shared_ptr<gui_forms::detail::BundledFontSet>& fonts);

// The run's windowing: the desk's layers behind the portable seam.
class SurfaceWindowing final : public HostWindowing, public LibraryAllocated {
public:
    explicit SurfaceWindowing(Runtime& runtime);
    // Creates one window: admission, the desk layer, attachment and, for a
    // runtime window, its ready callbacks.
    HostWindowAdmission open(SurfaceApplicationWindow entry, bool runtime);
    // Reports the window's frame after a desk change.
    void report_native_frame(NativeWindow& window);
    // Popups and Splash windows are layers; they are translucent, since the
    // manager composes premultiplied alpha.
    [[nodiscard]] bool supports_popup_windows() const noexcept override;
    [[nodiscard]] bool supports_splash_windows() const noexcept override;
    [[nodiscard]] bool transient_windows_translucent() const noexcept override;
    // run_modal's nested loop: Runtime::step turns on the run's thread,
    // which may block, with the desk's modal blocking.
    [[nodiscard]] bool supports_modal_windows() const noexcept override;

protected:
    HostWindowFrameResult frame_impl(HostWindowId window) override;
    HostServiceStatus request_frame_impl(HostWindowId window, Rect content) override;
    HostScreenPointResult pointer_position_impl() override;
    HostWindowAtResult window_at_impl(DesktopLogicalPoint point) override;
    HostServiceStatus bring_to_front_impl(HostWindowId window) override;
    HostServiceStatus destroy_window_impl(HostWindowId window) override;
    HostMonitorResult query_monitors_impl() override;
    HostServiceStatus show_impl(HostWindowId window) override;
    HostServiceStatus hide_impl(HostWindowId window) override;
    HostServiceStatus run_modal_impl(HostWindowId window) override;

private:
    // Owner of this object (observing).
    Runtime& runtime_;
};

class Services final : public HostServices, public LibraryAllocated {
public:
    explicit Services(NativeWindow& window);
    ~Services() override;
    Services(const Services&) = delete;
    Services& operator=(const Services&) = delete;
    Services(Services&&) = delete;
    Services& operator=(Services&&) = delete;
    // The host's locale read again after it reported a change
    // (Runtime::handle_locale): published (host_locale_changed) unless equal
    // to the last. Returns whether it was taken.
    bool report_host_locale(const HostLocale& locale) { return publish_host_locale(locale); }

protected:
    HostMonitorResult query_monitors_impl() override;
    HostServiceStatus set_cursor_impl(CursorKind cursor) override;
    // The transparent backdrop composes the layer's alpha; opaque copies it;
    // the materials are refused (backend_failure, changing nothing).
    HostServiceStatus apply_window_backdrop_impl(WindowBackdrop backdrop) override;
    HostServiceStatus set_pointer_capture_impl(bool captured, std::uint64_t pointer_id) override;
    // The manager's copy of the clipboard: the host posts the text it sees
    // (SurfaceInputKind::clipboard), and the program's own writes are kept.
#if !defined(GUI_FORMS_HIGH_INTEGRITY) || defined(GUI_FORMS_HIGH_INTEGRITY_ALLOW_CLIPBOARD_TEXT)
    HostClipboardTextResult read_clipboard_text_impl() override;
    HostServiceStatus write_clipboard_text_impl(std::string_view text) override;
#endif
    HostDialogResult show_dialog_impl(const HostDialogRequest& request) override;
    // A model's virtual dialog: the run's thread runs nested turns, as a
    // message box's loop does, until it settles, the window closes or the
    // run quits (surface_dialogs.cpp).
    bool run_nested_turns_impl(NestedTurnCondition settled, const void* context) override;
    HostServiceStatus play_sound_cue_impl(const HostSoundCueRequest& request) override;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // The host opens it (SurfaceHost::open_url); open_url_impl is the
    // placed form's new view.
    HostServiceStatus open_url_impl(std::string_view url_utf8) override;
    HostServiceStatus open_url_placed_impl(std::string_view url_utf8, HostUrlPlacement placement) override;
#endif

private:
    NativeWindow& window_;
};

// The capsule section a desk part is, or none.
[[nodiscard]] WindowCapsuleSection capsule_section(SurfaceDeskPart part) noexcept;

// The call point of the capsule's help (WINDOW_MANAGER_SPEC: the business
// card and the diagnostic overlay, unified across GUI.Forms programs).
// `open` is called on the manager's thread with `context` and the window
// whose capsule asked; `context` must outlive the run or be cleared first.
// Without one the manager shows the business card in the hand over the
// window (show_business_card), or, for a window without a model, the
// capsule's own help (window_capsule_help_text) in a message box.
struct SurfaceCapsuleHelpTarget final {
    void* context{};
    void (*open)(void* context, HostWindowId window){};
};

// The title strip of a framed window: its title and the window controls
// (the minimise, maximise or restore and close glyphs, or the window
// capsule), painted by GUI.Forms controls into a raster of its own, in the
// desk theme's colours. The edge is a solid layer. No input reaches it:
// the desk hit-tests the title bar, its boxes and the capsule.
class FrameChrome final : public LibraryAllocated {
public:
    FrameChrome(Runtime& runtime, std::string_view title, double width, double scale);
    ~FrameChrome();
    FrameChrome(const FrameChrome&) = delete;
    FrameChrome& operator=(const FrameChrome&) = delete;
    FrameChrome(FrameChrome&&) = delete;
    FrameChrome& operator=(FrameChrome&&) = delete;
    void set_title(std::string_view title);
    void set_active(bool active);
    // Which boxes the strip shows, and whether the maximise box shows the
    // restore glyph.
    void set_boxes(bool minimize, bool maximize, bool maximized);
    // Whether the strip shows the capsule (then no boxes), its look, and
    // whether the title shows (with the capsule, only while its question
    // mark is hovered).
    void set_capsule(bool shown, const WindowCapsuleLook& look, bool title_shown);
    // The strip's logical width (the client width) and scale.
    void resize(double width, double scale);
    // Paints its damage into the raster, as NativeWindow::paint does, and
    // appends the painted rectangles (strip logical units) to `painted`;
    // returns whether any changed. `resized` reports a new raster.
    bool paint(std::vector<Rect>& painted, bool& resized);
    [[nodiscard]] const render::SkiaRaster& raster() const& noexcept { return raster_; }
    const render::SkiaRaster& raster() const&& = delete;

private:
    HostDispatchResult dispatch(HostEventPayload payload);
    void layout();

    // Owner of this object (observing).
    Runtime& runtime_;
    // Each member is declared after what it borrows: the model paints with
    // the raster, the session holds the model.
    render::SkiaRaster raster_;
    std::shared_ptr<Panel> root_;
    std::shared_ptr<Label> title_;
    std::shared_ptr<Label> minimize_;
    std::shared_ptr<Label> maximize_;
    std::shared_ptr<Label> close_;
    // The window capsule control, not interactive: the desk hit-tests it and
    // the manager's gesture gives it its look.
    std::shared_ptr<WindowCapsule> capsule_;
    std::unique_ptr<Window> model_;
    std::unique_ptr<HostSession> session_;
    DamageRegion damage_;
    Size size_;
    double scale_{1.0};
    std::uint64_t sequence_{};
    bool active_{};
    bool shows_minimize_{};
    bool shows_maximize_{};
    bool maximized_{};
    bool capsule_shown_{};
    bool title_shown_{true};
    std::string title_text_;
    bool raster_resized_{true};
};

struct NativeWindow final : public std::enable_shared_from_this<NativeWindow> {
public:
    NativeWindow(Runtime& runtime, SurfaceApplicationWindow entry, HostWindowId window_id, Rect content,
                 bool initial);
    ~NativeWindow();
    NativeWindow(const NativeWindow&) = delete;
    NativeWindow& operator=(const NativeWindow&) = delete;

    void attach();
    void ready();
    void action(ActionKind kind);
    // Frame sequence, gather and paint (as the X11 host's update): the
    // posted work, the schedule, the live frames and the damage; the raster
    // is painted and `composed` gains the rectangles that changed.
    void update();
    void close(HostCloseReason reason, bool force = false);
    HostDispatchResult dispatch(HostEventPayload payload);
    // The desk moved or sized the client area (a user's drag, a frame
    // request, a state change, the surface's resize for the primary
    // window).
    void apply_content(Rect content);
    // A new surface scale: the whole window re-rasters.
    void apply_scale(double next);
    // Reports the part of the surface's safe insets this window's client
    // area lies in (HostSafeInsetsEvent; stage VA): each edge's inset less
    // the client area's distance from that surface edge, never negative and
    // never more than the client extent. Sent when it changes.
    void report_safe_insets();
    void set_visible(bool shown);
    // The desk shows the window: its first frame since it was asked to
    // show is painted. Composes it, activates it and reports its frame.
    void first_frame_shown();
    void set_active(bool active);
    // The title strip's boxes follow the desk's state.
    void refresh_chrome();
    void pointer(PointerEvent event);
    // One touch contact's sample on the client area (`local` in client
    // logical units), through the touch rules: the taps, pans, pinches,
    // the hold ring and its context request they report go to the
    // window, as the X11 host sends them (linux_host.cpp touch_event).
    // The contact's size is never read: a finger is the rules' fixed
    // size, and the window's touch targeting grows small targets
    // (docs/user/touch-and-control-size.md).
    void touch(touch_detail::TouchSampleAction action, std::uint32_t contact, Point local, Modifier modifiers,
               std::uint64_t time_nanoseconds);
    // A pending hold that has come due: the ring completes and the window
    // is asked for its context menu.
    void touch_hold_service(std::uint64_t now_nanoseconds);
    void update_cursor(Point position);
    // The client area's least size.
    [[nodiscard]] Size minimum_size() const noexcept;
    [[nodiscard]] HostWindowFrame frame() const;
    [[nodiscard]] bool has_compose_work() const noexcept;
    // Whether this window asks for display frames (a live surface whose
    // clock is not resting).
    [[nodiscard]] bool wants_frames() const noexcept;
    // The invalidation overlay (the business card's diagnostic overlay,
    // InvalidationOverlay) at compose time, as the X11 host composes it at
    // present time: the areas its outlines cover now and covered at the
    // last compose are added to `damage` (surface logical units, widened
    // by `slack`), and while outlines show, the raster is copied into
    // overlay_scratch and the outlines composed there; overlay_composed
    // says the layer takes the scratch. The raster is never drawn on, so
    // the overlay damages nothing of the window. UI thread.
    void compose_overlay(DamageRegion& damage, double slack);
    // Whether the overlay still needs frames: an area drawn at the last
    // compose and either an outline still showing (it fades) or the overlay
    // turned off (its areas are composed from the raster once more).
    [[nodiscard]] bool overlay_fading() noexcept;

    Runtime& runtime;
    SurfaceApplicationWindow entry;
    HostWindowId window_id{};
    // Initial windows keep their state until the run returns; runtime
    // windows are released by Runtime::reclaim after they close.
    bool initial{true};
    // The client area in surface logical units, and the surface's scale.
    Rect content{};
    double scale{1.0};
    // The safe insets the session last accepted (report_safe_insets).
    SafeInsets reported_safe_insets{};
    bool safe_insets_reported{};
    bool closed{};
    bool visible{};
    // The session took the attach; a refused attach is owed to the next
    // update (attach_session).
    bool session_attached{};
    bool attach_owed{};
    bool active{};
    bool composing{};
    // The layer composes the raster's alpha (a granted transparent
    // backdrop); popups always do.
    bool present_alpha{};
    std::unique_ptr<Services> services;
    std::unique_ptr<HostSession> session;
    render::SkiaRaster raster;
    // The whole layer changed (a new raster, a new backdrop) since the last
    // compose.
    bool raster_resized{true};
    DamageRegion damage;
    // The rectangles painted since the last compose, client logical units.
    std::vector<Rect> composed;
    // The invalidation overlay's state (compose_overlay): the device areas
    // it draws on now and drew on at the last compose, the copy of the
    // raster the outlines are composed onto, and whether the layer takes
    // that copy.
    std::vector<DevicePixelRect> overlay_regions;
    std::vector<DevicePixelRect> overlay_drawn;
    std::vector<std::byte> overlay_scratch;
    bool overlay_composed{};
    std::unique_ptr<FrameChrome> chrome;
    // The strip's painted rectangles since the last compose, strip units.
    std::vector<Rect> chrome_composed;
    bool chrome_resized{};
    // Scroll copies (SurfaceRoot::take_scroll_copies), as the X11 host keeps
    // them.
    std::vector<ScrollCopy> pending_copies;
    std::vector<ScrollCopy> taken_copies;
    std::vector<Rect> applied_copy_clips;
    // The reference host scroll (Runtime::compose): the copies a paint
    // applied, in order; the update's screen rectangles without the copies'
    // clips; the rectangles painted since the last compose without those
    // clips; the copies those rectangles follow, in client logical units;
    // and whether the compose may move the surface's pixels for them
    // instead of composing their clips (one paint recorded them, with
    // nothing composed-pending before it).
    std::vector<ScrollCopy> applied_copies;
    DamageRegion screen_painted;
    std::vector<Rect> composed_painted;
    std::vector<ScrollCopy> composed_copies;
    bool copies_composable{};
    // The live frames, as the X11 host keeps them (linux_host_internal.hpp).
    std::vector<LiveSurfacePresentation> live_updates;
    std::vector<LiveSurfaceFrame> live_frames;
    // The sources this tick reported shown (report_live_shown).
    std::vector<bool> live_reported;
    std::vector<std::size_t> live_frame_sources;
    std::vector<Rect> live_regions;
    std::vector<std::uint64_t> live_frame_pixels;
    std::vector<std::uint64_t> live_frame_rectangles;
    bool live_region_lost{};
    bool live_idle{};
    SubscriptionToken closing_token;
    std::uint64_t sequence{};
    SurfaceClickHistory click_history{};
    CursorKind current_cursor{CursorKind::arrow};
    // The touch rules' state for the contacts on this window.
    touch_detail::TouchTracker touch_tracker{};
    // The first show's ceiling (first_frame_show.hpp): asked for when the
    // window is shown, answered when its first frame is acknowledged, and
    // past the ceiling the layer is shown without one.
    FirstFrameShowGate first_show{};

    // The frame this window's last draw put in the surface, kept until the
    // host takes the surface (Runtime::acknowledge_presents), as a native
    // host acknowledges after its window system has taken the pixels: the
    // paint's receipt (absent for a draw of live frames only), its time and
    // retained area, the live frames it copied and their share of the
    // time, the rectangles it painted (client logical units), and whether
    // it was the window's first frame.
    struct HeldPresent final {
        bool held{};
        stxlib::Optional<PaintReceipt> receipt{};
        std::uint64_t elapsed{};
        PresentedArea retained{};
        std::uint64_t live_duration{};
        std::vector<PresentedArea> live{};
        std::vector<Rect> painted{};
        bool first_frame{};
    };
    HeldPresent held_present{};
    // The host took the surface holding the held frame: the receipt and the
    // live frames are reported presented, and a first frame shows the
    // window. A receipt the model refuses for a newer state leaves what it
    // painted damaged, so the next draw paints it again.
    void acknowledge_present();
    // The surface is gone with the held frame in it (the host's context
    // lost, the window closed): the receipt is forgotten, and a later
    // draw's receipt stands for it.
    void drop_present() noexcept;
    // The memory for a frame was refused (std::bad_alloc in the draw or
    // the compose): the frame is dropped, its partial draw forgotten, and
    // the whole window is damaged, so the next draw paints all of it.
    void drop_refused_frame() noexcept;
    // The first show's ceiling, each turn before the draw: past it the
    // whole window is damaged for the draw, and a window that still has no
    // frame after that draw is shown without one.
    void poll_first_show(FrameTime now);
    void end_first_show_force();

    // Region hosts (SurfaceHost::presents_windows): the area and shown state
    // last given to place_window, and whether any was.
    Rect host_area{};
    bool host_shown{};
    bool host_placed{};
private:
    bool gather_live_frames();
    void compose_live_frames();
    void report_live_shown(std::size_t source);
    // Keeps the paint's receipt, area and live frames in held_present for
    // acknowledge_present.
    void hold_present(const stxlib::Optional<PaintReceipt>& receipt, std::uint64_t elapsed, PresentedArea copied);
    void paint(DamageRegion& screen, bool regions_taken);
    // update's turn, made again whole when its memory is refused.
    void update_frame();
    // The attach and the reports after it (attach); owed while refused.
    void attach_session();
    // The layer shows its first frame (the desk composes it from this
    // turn); the window's own show follows at the acknowledgement.
    void first_frame_drawn();
    void show_first_frame(const FirstFrameShowStep& step);
    // The first show's ceiling passed and the window is painted whole by
    // this turn's draw (poll_first_show).
    bool first_show_forcing{};
};

// One host dialog under way (open, save, colour): the run's thread runs
// nested turns until the host's dialog record names it.
struct PendingDialog final {
    std::uint64_t ticket{};
    bool done{};
    SurfaceDialogOutcome outcome{SurfaceDialogOutcome::cancelled};
    std::string text{};
    std::vector<std::string> paths{};
};

// A press on a title bar box or a tab, acted on at its release over the
// same part.
struct PressedPart final {
    HostWindowId window{};
    SurfaceDeskPart part{SurfaceDeskPart::none};
};

struct Runtime final {
public:
    Runtime(SurfaceHost& host, std::shared_ptr<gui_forms::detail::BundledFontSet> fonts);
    // Closes the windows behind the fail-fast gate (close_windows).
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // Closes every window, newest first, from a copy of the list (a closed
    // callback may open a replacement window). The destructor's body.
    void close_windows();

    std::shared_ptr<NativeWindow> add(SurfaceApplicationWindow entry, HostWindowId window_id, Rect content,
                                      bool initial);
    // One loop turn: waits for input, a wake or the next deadline (not at
    // all when work is owed), handles every record, updates every window,
    // and composes and presents the surface's damage unless the host still
    // holds the last present.
    void step();
    // Releases closed runtime windows.
    void reclaim();
    // In turns (start_surface_application): how long until the next turn is
    // owed, zero for at once, none when only the queue's hook will say.
    [[nodiscard]] std::optional<std::chrono::milliseconds> turn_wait();
    // The run is made in turns: step never waits, and a nested loop (a
    // modal window, a dialog) fails fast.
    bool turns{};
    [[nodiscard]] NativeWindow* window(HostWindowId window_id) noexcept;
    [[nodiscard]] bool primary_open() const noexcept;
    // The window the keyboard goes to: the desk's active window.
    [[nodiscard]] NativeWindow* keyboard_window() noexcept;
    // Moves the keyboard to `window` (the desk decides what is allowed) and
    // tells the windows that gained and lost it.
    void activate(HostWindowId window, bool takes_focus = true);
    void activate_topmost();
    // Window states through the desk, with the window's content, its
    // strip and the windowing's reports following. Each returns whether
    // the state changed.
    bool minimize_window(HostWindowId window);
    bool maximize_window(HostWindowId window);
    bool restore_window(HostWindowId window);
    bool tile_window(HostWindowId window, SurfaceTileSide side);
    // Maximises a normal or tiled window and restores a maximised one.
    bool toggle_maximized(HostWindowId window);
    // Carries out one of the capsule's commands and shows its look.
    void capsule_outcome(const WindowCapsuleOutcome& outcome);
    // Pushes the capsule's look to the strip of its window, and the resting
    // look to the strip that showed it before.
    void show_capsule_look();
    // The capsule's help (capsule_help; else the business card in the hand
    // over the window, or the capsule's own help in a message box for a
    // window without a model).
    void open_capsule_help(HostWindowId window);
    // `window` closed, was minimised or lost the keyboard: its capsule
    // forgets every gesture.
    void forget_capsule(HostWindowId window);
    // A layer was moved, shown, hidden, restacked or changed state: the
    // next turn composes the difference.
    void scene_changed() noexcept { scene_request_.request(); }
    // Degrade on refusal: a frame whose memory was refused (`what`, the
    // std::bad_alloc's text) is dropped in every window, each window is
    // damaged whole, and a draw is owed at refusal_retry_ (next_deadline),
    // so the run draws again on the next change or at that wake, whichever
    // comes first. The wait doubles while frames keep being refused (from
    // refusal_first_wait to refusal_longest_wait). A refusal is said on the
    // standard error once per distinct refused size (refused_sizes_): with
    // the fixed region (stxlib/fixed_region.hpp) the line carries the
    // refused request's size and the block's in use at that moment; without
    // it, a run of refusals is said once. A frame that is composed ends the
    // run of refusals (note_frame_drawn).
    void drop_refused_frames(const char* what) noexcept;
    // Degrade on a failed turn, as on a refusal: any other exception that
    // leaves a turn (`what`, its text; a layout callback that throws, for
    // one) drops the frame in every window and owes a draw at
    // refusal_retry_, with the same doubling wait, so the run goes on and
    // the windows draw again at the next change. The layout pass keeps its
    // dirty state when a callback throws, so the retry lays out again. Said
    // on the standard error once per distinct text (failed_texts_), never
    // per turn. A turn that fails never ends the run: a page whose turn
    // failed went on showing its last frame and took no input.
    void drop_failed_turn(const char* what) noexcept;
    void note_frame_drawn() noexcept;
    // The pressure hook: a draw or compose whose memory was refused first
    // asks every window's caches to give back what they hold above their
    // floors (SurfaceRoot::yield_caches_to_pressure), then is tried once
    // more; only a second refusal drops the frame (drop_refused_frames).
    void yield_caches_to_pressure() noexcept;
    // Before a compose is tried again: every window's raster shown whole
    // and the surface damaged whole.
    void prepare_compose_retry() noexcept;
    // Times the caches were asked to yield since the run began (a test
    // reads it).
    [[nodiscard]] std::uint64_t pressure_yields() const noexcept { return pressure_yields_; }
    // Frames dropped for refused memory since the run began (a test and a
    // census read it).
    [[nodiscard]] std::uint64_t refused_frames() const noexcept { return refused_frames_; }
    // Turns that failed since the run began (drop_failed_turn; a test reads
    // it).
    [[nodiscard]] std::uint64_t failed_turns() const noexcept { return failed_turns_; }
    // Begins a nested modal loop for `modal`: the desk blocks every window
    // it does not own, and a press held on a window now blocked no longer
    // keeps the pointer, so the modal window takes the release and later
    // presses (A-gf-host-02-F2).
    void begin_modal_scope(HostWindowId modal);
    // The cursor the window under the pointer asks for: the host's, or the
    // drawn one.
    void show_cursor(CursorKind cursor);
    // A desk identity for a host dialog's layer, outside the windowing
    // table's range (its identities count up from 1).
    [[nodiscard]] HostWindowId allocate_private_window() noexcept {
        ++private_windows_;
        const HostWindowId id{private_window_base + private_windows_};
        return id;
    }
    static constexpr std::uint64_t private_window_base = 1ULL << 62U;
    // Waits in nested turns until the host answers `ticket` (a host
    // dialog), or the run ends.
    PendingDialog wait_for_dialog(std::uint64_t ticket);
    [[nodiscard]] std::uint64_t next_dialog_ticket() noexcept { return ++dialog_tickets_; }
    // The surface's whole content is composed on the next turn.
    void damage_surface() noexcept;

    SurfaceHost& host;
    SurfaceInputQueue& queue;
    const std::shared_ptr<gui_forms::detail::BundledFontSet> fonts;
    SurfaceDesk desk;
    std::shared_ptr<ActionQueue> actions;
    std::unique_ptr<SurfaceWindowing> windowing;
    std::vector<std::shared_ptr<NativeWindow>> windows;
    // The surface: its logical size and device scale, and the edges the
    // host hides (stage VA; zero until a host reports any).
    Size extent{1.0, 1.0};
    double scale{1.0};
    SafeInsets safe_insets{};
    bool host_focused{true};
    bool host_hidden{};
    // The clipboard copy (Services::read_clipboard_text_impl).
    std::string clipboard_text;
    std::uint64_t clipboard_generation{};
    // The last pointer position on the surface, and the window it was over.
    Point pointer_position{};
    HostWindowId pointer_window{};
    // The window a press went to: it keeps the pointer until the release.
    HostWindowId pressed_window{};
    PressedPart pressed_part{};
    // The window capsule's gestures (one at a time across the run), and
    // the call point of its help (SurfaceCapsuleHelpTarget), empty until
    // the business card and diagnostic overlay task attaches it.
    WindowCapsuleGesture capsule;
    SurfaceCapsuleHelpTarget capsule_help{};
    bool quitting{};
    // Where each touch contact went down: a window's client area (its
    // touch rules follow the contact), or, for the one contact that
    // steers the pointer, a frame part or tab (pointer set).
    struct TouchRoute final {
        std::uint32_t contact{};
        HostWindowId window{};
        bool pointer{};
    };
    std::vector<TouchRoute> touch_routes{};

    // The host's capabilities with the manager's own presentation bits
    // (reference_presentation and direct_buffers always, host_scroll as the
    // policy turns it on).
    [[nodiscard]] HostCapabilities capabilities() const;
    // Whether the surface can take a frame: none in flight, and the surface
    // on screen. The windows draw only then (NativeWindow::update).
    [[nodiscard]] bool surface_free() const noexcept { return !present_pending_ && !surface_inactive_; }
private:
    void handle(SurfaceInputRecord& record);
    // handle, a refusal handled (degrade on refusal): geometry tried again
    // and owed, input dropped with the frame.
    void handle_refusing(SurfaceInputRecord& record);
    void handle_pointer(const SurfaceInputRecord& record);
    void handle_frame_press(const SurfaceInputRecord& record, const SurfaceDeskHit& hit);
    // Pointer input while a capsule press lasts; returns whether it took
    // the record.
    bool handle_capsule_pointer(const SurfaceInputRecord& record);
    // Moves the capsule's animation on by the time since the last turn.
    void advance_capsule();
    // Whether the capsule's window asks for reduced motion.
    [[nodiscard]] bool capsule_reduced_motion() noexcept;
    // The snap target a capsule move shows, or empty.
    [[nodiscard]] Rect snap_preview_rect() const noexcept;
    void handle_wheel(const SurfaceInputRecord& record);
    // A touch contact (SurfaceInputKind::touch): routed by where it went
    // down (touch_routes).
    void handle_touch(const SurfaceInputRecord& record);
    // The touch hold deadlines of every window, and the holds come due.
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> touch_deadline() const;
    void service_touch_holds();
    void handle_key(const SurfaceInputRecord& record);
    // handle_key's routing: whether the capsule or a window took the key.
    [[nodiscard]] bool route_key(const SurfaceInputRecord& record);
    void handle_text(const SurfaceInputRecord& record, bool composition);
    void handle_resize(const SurfaceInputRecord& record);
    void handle_safe_insets(const SurfaceInputRecord& record);
    void handle_locale();
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
    void handle_drop(const SurfaceInputRecord& record);
#endif
    void leave_pointer_window(Point point);
    // Tells the windows that lost and gained the keyboard after a desk
    // change that moved it.
    void activation_moved(HostWindowId before);
    // The client window and position a surface point reaches for pointer
    // input: the pressed window while a press lasts, else the desk's hit.
    [[nodiscard]] SurfaceDeskHit pointer_target(Point point) const noexcept;
    // What a compose did with the windows' frames: nothing was handed to
    // the host (nothing changed, or nothing reached it), the host took them
    // (presented), it reads them later (pending: a presented record
    // follows), or they wait in the surface for a later present (the
    // present failed, the surface was refused or is inactive).
    enum class ComposeResult : std::uint8_t { nothing, presented, pending, kept };
    // Composes the damage into the host's surface and presents it.
    ComposeResult compose();
    // The host took the surface: every window's held frame is acknowledged
    // (NativeWindow::acknowledge_present).
    void acknowledge_presents();
    // The surface and the frames in it are gone (activation 0).
    void drop_presents() noexcept;
    // The reference host scroll for one window whose copies are composable:
    // moves the surface's pixels for each eligible copy, in order, and adds
    // the clip of every other one to the surface damage. `foreign` is the
    // damage gathered from everything but the scrolling windows, in device
    // pixels.
    void compose_scrolls(NativeWindow& window, std::span<const SurfaceDeviceRect> foreign,
                         presentation::DirectGrant& grant);
    // Where the host shows a window's raster (presents_from_raster) and the
    // one layer is an opaque raster covering the whole surface: shows it
    // with its scroll copies as moves and the damage, writing no surface.
    // Empty when the compose takes the surface as before.
    [[nodiscard]] std::optional<ComposeResult> present_raster(std::uint32_t width, std::uint32_t height);
    // Region hosts: each window's painted rectangles to the host from its
    // own raster, and its placement when it changed; nothing is composed.
    [[nodiscard]] ComposeResult present_windows();
    void handle_region(const SurfaceInputRecord& record);
    void gather_damage();
    void build_layers();
    [[nodiscard]] Rect cursor_rect() const noexcept;
    void place_input();
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_deadline(bool& immediate);

    std::deque<SurfaceInputRecord> records_;
    // Geometry records refused twice (handle_refusing), first next turn.
    std::vector<SurfaceInputRecord> owed_records_;
    // Region hosts: the windows placed with the host, so that a closed one
    // is placed hidden once.
    std::vector<HostWindowId> placed_windows_;
    // How deep step() is: a nested loop's turn runs inside an outer one.
    std::uint32_t step_depth_{};
    // Degrade on refusal (drop_refused_frames): the frames dropped, the
    // owed draw's time while a run of refusals lasts, and its wait.
    std::uint64_t refused_frames_{};
    std::uint64_t pressure_yields_{};
    std::optional<std::chrono::steady_clock::time_point> refusal_retry_{};
    std::chrono::milliseconds refusal_wait_{};
    // The refused sizes already said (drop_refused_frames), with no
    // allocation: once full, further new sizes are counted, not said.
    std::array<std::size_t, 16> refused_sizes_{};
    std::size_t refused_sizes_said_{};
    std::uint64_t refused_sizes_unsaid_{};
    // The failed turns (drop_failed_turn) and the texts already said, by
    // their FNV-1a hash, with no allocation: once full, further new texts
    // are counted, not said.
    std::uint64_t failed_turns_{};
    std::array<std::uint64_t, 16> failed_texts_{};
    std::size_t failed_texts_said_{};
    std::uint64_t failed_texts_unsaid_{};
    // The scene and tabs last composed, and this turn's.
    std::vector<SurfaceDeskQuad> quads_;
    std::vector<SurfaceDeskQuad> composed_quads_;
    std::vector<SurfaceDeskTab> tabs_;
    std::vector<SurfaceDeskTab> composed_tabs_;
    // The surface's damage, logical units, until composed.
    DamageRegion surface_damage_;
    std::vector<SurfaceComposeLayer> layers_;
    std::vector<SurfaceDeviceRect> device_rects_;
    // The presentation shim over the host's surface (made with the first
    // compose; producer mode) and the policy read when it was made.
    std::unique_ptr<presentation::PresentationShim> presenter_;
    // The shim's direct path, which the shim owns: compose gives it the
    // moves of each present.
    SurfaceHostDirectPath* direct_path_{};
    presentation::PresentPolicy policy_{};
    // This compose's scrolling windows (gather_damage), their painted
    // rectangles (surface logical units), the surface areas moved in place
    // (device pixels, given to the host as moves, or composed again when
    // the present fails), and the present's rectangles.
    std::vector<NativeWindow*> scrolling_;
    DamageRegion scrolling_damage_;
    std::vector<SurfaceDeviceRect> moved_areas_;
    std::vector<presentation::PresentRect> present_rects_;
    std::vector<PendingDialog*> dialogs_;
    SurfaceClickHistory title_clicks_{};
    // The drawn cursor (when the host has none): its kind, whether the
    // pointer is over the surface, its sprite, and where it was composed.
    CursorKind cursor_kind_{CursorKind::arrow};
    bool cursor_inside_{};
    SurfaceCursorSprite cursor_sprite_{};
    CursorKind cursor_sprite_kind_{CursorKind::arrow};
    std::uint32_t cursor_sprite_factor_{};
    Rect cursor_composed_{};
    // The capsule: the window whose strip shows its look, its animation's
    // clock while it runs, and the snap preview last composed.
    HostWindowId capsule_shown_window_{};
    std::chrono::steady_clock::time_point capsule_clock_{};
    bool capsule_ticking_{};
    Rect snap_composed_{};
    std::uint64_t dialog_tickets_{};
    std::uint64_t drag_sessions_{};
    std::uint64_t private_windows_{};
    // The compose the scene owes (scattered reads, ordered writes): every
    // change requests it (request), next_deadline reads it, and compose
    // takes it at its settle (take), before it composes, so a request made
    // while composing (a failed acquire or present) stays for the next
    // turn. True at first: the first turn composes.
    class SceneRequest final {
    public:
        void request() noexcept { requested_ = true; }
        [[nodiscard]] bool pending() const noexcept { return requested_; }
        void take() noexcept { requested_ = false; }

    private:
        bool requested_{true};
    };
    SceneRequest scene_request_{};
    bool frames_wanted_{};
    // The host still reads the last present (SurfacePresentResult::pending).
    bool present_pending_{};
    // Another surface holds the screen (SurfacePresentResult::inactive).
    bool surface_inactive_{};
    // The host's presented records carry when it drew (the browser's): the
    // windows' display timing is sampled from them, not from the frame
    // records' arrival.
    bool present_times_{};
    // The caret last given to the host (place_input).
    std::optional<Rect> placed_caret_{};
    bool placed_editing_{};
};

// The message box the manager draws (surface_dialogs.cpp): a modal layer
// over its owner, run with nested turns.
HostDialogResult message_dialog(NativeWindow& owner, const HostDialogRequest& request,
                                const HostMessageDialogRequest& message);
// The manager's own folder chooser, for a host without one (surface_dialogs.cpp).
HostDialogResult folder_dialog(NativeWindow& owner, const HostDialogRequest& request,
                               const HostFolderDialogRequest& folder);
// The host's own file, save and colour choosers (surface_dialogs.cpp); a
// folder dialog the host does not offer goes to folder_dialog.
HostDialogResult host_dialog(NativeWindow& owner, const HostDialogRequest& request);

// The run's open operation (SurfaceOpenWindow), as RunOpen on Linux.
struct RunOpenState final {
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    SurfaceWindowing* windowing{};
};
struct RunOpen final {
    std::weak_ptr<RunOpenState> owner{};
    HostWindowAdmission operator()(SurfaceApplicationWindow entry) const;
};
// Ends the windowing when the run leaves, on every path: revokes the open
// operation, tells the program, shuts the table down.
class WindowingEndGuard final {
public:
    WindowingEndGuard(RunOpenState* state, SurfaceApplicationOptions* options, SurfaceWindowing* windowing) noexcept
        : state_(state), options_(options), windowing_(windowing) {}
    WindowingEndGuard(const WindowingEndGuard&) = delete;
    WindowingEndGuard& operator=(const WindowingEndGuard&) = delete;
    ~WindowingEndGuard();

private:
    RunOpenState* state_;
    SurfaceApplicationOptions* options_;
    SurfaceWindowing* windowing_;
};

} // namespace gui_forms::host::surface_detail

#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/host/types/host_types.hpp"
#include "gui_forms/surface_root/live_surface_pairing/live_surface_pairing.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/window/toasts/toasts.hpp"
#include "gui_forms/window/chrome/window_capabilities.hpp"
#include "gui_forms/window/document_area/window_document_area.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>

#include <stxlib/optional.hpp>

namespace gui_forms {

class Window;

// One window a Window shows over itself (Window::shown_popup_window): its
// model, borrowed for the current UI turn, and where it is in the owner's
// client coordinates.
struct GUI_FORMS_API ShownPopupWindow final {
    Window* model{};
    Rect bounds{};
};

// Native popups (gui_forms/window/native_popup/native_popup.hpp).
class NativePopupToken;
struct NativePopupOptions;

class Application;

namespace detail {
// A window's toasts (src/core/window/toasts/toast_presenter.hpp).
class ToastPresenter;
}

// A top-level window: a SurfaceRoot (its control tree, thread and
// dispatcher) presented through a native host.
//
// A window made on the current application's thread joins that
// application (Application::current; APP_WINDOW_RULES_DESIGN A.2): it
// shares the application's resources unless given its own, starts from its
// presentation defaults and reads its tooltip switch, and leaves it when
// destroyed. With no current application it makes its own resources.
// ic: gui_forms::Window: generated from include/gui_forms/window/window.ic.toml by tools/ic_declarations.py; edit the
// ic: declaration, not these lines. States: constructed (initial), attached, close_authorized, closed, shutdown.
// ic: Observed by host_lifecycle_phase(): constructed HostLifecyclePhase::constructed, attached
// ic: HostLifecyclePhase::attached, close_authorized HostLifecyclePhase::close_authorized, closed
// ic: HostLifecyclePhase::closed, shutdown HostLifecyclePhase::shutdown. Thread: ui, unless a call says otherwise.
class GUI_FORMS_API Window : public SurfaceRoot, public WindowCapabilities<Window> {
public:
    // ic: Returns Window, owned by the caller.
    explicit Window(Control::Ptr root, Size client_size = {});
    // Joins `application` explicitly, for a program that wants the
    // dependency visible: std::logic_error off its thread or once closed.
    // ic: Fails logic_error (off the application's thread, or once the application has closed), unchanged. Returns
    // ic: Window, owned by the caller.
    Window(Application& application, Control::Ptr root, Size client_size = {});
    /// Uses explicit per-window image quotas. The two-argument constructor
    /// retains the normal defaults; large-document consumers choose a budget.
    Window(Control::Ptr root, Size client_size, ImageRegistryLimits image_limits);
    /// Shares an application's image registry and theme with every other
    /// Window constructed with the same resources (stage DK decision 8): an
    /// ImageId, an ImageList and the theme hold in all of them, so a control
    /// subtree moved between them keeps its images. Null resources are
    /// std::invalid_argument; resources made on another thread are
    /// std::logic_error. The window takes the resources' current theme.
    // ic: Fails invalid_argument (null resources), unchanged; logic_error (resources made on another thread),
    // ic: unchanged. Returns Window, owned by the caller.
    Window(Control::Ptr root, Size client_size, std::shared_ptr<ApplicationResources> resources);
    // Virtual: a generated form class derives from Window and holds its
    // controls in members, and is owned through a Window pointer
    // (std::unique_ptr<Window>). A non-virtual destructor skipped the form's
    // members there, so each of their controls, and the whole tree through
    // the root's, outlived the window (an undefined deletion, seen as a
    // leaked Gallery under LeakSanitizer).
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] CursorMetrics cursor_metrics() const noexcept;
    [[nodiscard]] CursorCapabilities cursor_capabilities() const noexcept;
    [[nodiscard]] CursorLeaseResult begin_cursor_hidden();
    // Synchronous client-DIP placement. Success is a native request, not a
    // fabricated motion/click; OS motion may be delivered or coalesced normally.
    [[nodiscard]] CursorStatus warp_cursor(CursorMetrics metrics, Point target);
    // Host-only: a host calls this after its native window's client area
    // changed size. It does not resize the native window; an application
    // asks for a size with ApplicationWindowHandle::request_client_size.
    void resize(Size client_size);
    void set_scale(double scale);

    // The window outer band (owner, 2026-11-08; gui_forms/presentation/band/
    // window_band.hpp). declare_band reserves the band on each side (one
    // width, or one per edge) at once: the root is measured against the client size less the band and
    // arranged inside it, and the window is laid out again. Declaring again
    // lays it out only when the reserved width changes. std::invalid_argument
    // for options window_band_options_valid refuses, changing nothing. UI
    // thread.
    void declare_band(const WindowBandOptions& options);
    // Removes the band and its reservation; the window is laid out again.
    // Does nothing for an undeclared band. UI thread.
    void undeclare_band();
    // What the band shows: paint only, never a layout; only the four strips
    // repaint. Kept while the band is undeclared, and shown once it is
    // declared. std::invalid_argument for an unknown state, changing
    // nothing. UI thread.
    void set_band_appearance(const WindowBandAppearance& appearance);
    [[nodiscard]] WindowBandSnapshot band_snapshot() const noexcept;
    // What the attached host lets the band rely on (WindowShapingReport):
    // its corner and state reports, the corner shapes it may give, and the
    // window's preference, corners and full-screen state now. Without a
    // host, host_attached is false and only the window's own fields are
    // filled. UI thread.
    [[nodiscard]] WindowShapingReport shaping_report() const;
    // Host-only: the native window's state (HostWindowStateEvent). A band
    // declared WindowBandFullScreen::hides gives up its reservation in full
    // screen (a layout each way); a minimized window rests as an occluded
    // one (no motion, resting timers, no paint) whatever the host's
    // occlusion report says. UI thread.
    void report_native_window_state(NativeWindowState state);
    // The corners this window asks its host for (owner, 2026-11-08, answer
    // 4): sent at once while a host is attached, and when one attaches. The
    // band follows what the host reports (band_snapshot().corners), not the
    // preference: a host without HostCapability::window_corners reports
    // unknown corners, and the band draws square. std::invalid_argument for
    // a value outside the enumeration, changing nothing. UI thread.
    void set_corner_preference(WindowCornerPreference preference);
    [[nodiscard]] WindowCornerPreference corner_preference() const noexcept {
        return band_.corner_preference;
    }

    // Records one live-surface frame the host copied to the screen. Live
    // frames carry no paint receipt; this only counts their cost.
    void notify_live_presented(std::uint64_t duration_nanoseconds, PresentedArea presented);
    // Called by a host when it attaches this window (stage DP). Throws
    // std::invalid_argument when the declared contract version is older than
    // paint_contract_version, or claims version 2 or later without partial
    // present: such a host fails attachment rather than presenting in a
    // degraded mode.
    void declare_presentation(PresentationDeclaration declaration);
    // The availability record: the host's declaration and the live lease.
    [[nodiscard]] PresentationAvailability presentation_availability() const noexcept;

    [[nodiscard]] bool queue_live_surface_presentation(
        const Control::Ptr& control, std::shared_ptr<LiveSurface> surface);
    // Withdraws the registration queue_live_surface_presentation made for
    // `control`, while it still holds `surface`: the window stops placing
    // that surface over the control and lets it go. False when there is no
    // such registration. Never throws; does nothing off the root's thread.
    bool withdraw_live_surface_presentation(const Control::Ptr& control,
                                            const std::shared_ptr<LiveSurface>& surface) noexcept;
    // A host presented `presented` (window logical units) of `presentation`'s
    // frame: recorded for the invalidation overlay while it is on, as a live
    // surface's presentation, or external content's for a compatibility
    // paint endpoint's surface, named for the surface's control. Nothing
    // while the overlay is off. UI thread.
    void note_live_surface_presented(const LiveSurfacePresentation& presentation, Rect presented);
    // A host showed `generation` of `surface` in this present tick: reports
    // it to the surface (LiveSurface::notify_presented) with this window's
    // display timing (live_display_timing of display_timing() at now), so
    // the surface's producer paces to the window's frame source. Once per
    // surface per tick, however many fragments showed it. UI thread.
    void report_live_surface_shown(LiveSurface& surface, std::uint64_t generation) const noexcept;
    // Content pairing (stage S2, design note section 6): the surface
    // registered for `control` must next show a frame published with a
    // content tag of at least `content_tag`. Until one is published, the next
    // present tick keeps the previous frame on screen (a pairing wait); the
    // tick after presents the newest frame unpaired. Tags only grow: a lower
    // one is ignored. False when `control` has no registration.
    bool require_live_surface_content(const Control::Ptr& control,
                                      std::uint64_t content_tag);
    // Where the notice of an unpaired presentation of the surface
    // registered for `control` goes, held weakly; replaces any earlier
    // listener (an empty one: none). A new surface for the control drops
    // it. False when `control` has no registration. UI thread.
    bool set_live_surface_pairing_listener(const Control::Ptr& control,
                                           std::weak_ptr<LiveSurfacePairingListener> listener);
    // Returns surfaces with a new generation or a changed placement
    // (destination, clip or crossing overlays). Failed native batches request
    // unchanged generations too, with current visibility and overlay clips;
    // callers must not retry stale placements.
    // Optional publication_changed reports newly observed producer generations,
    // independently of composition-only updates or hidden control sampling.
    [[nodiscard]] std::vector<LiveSurfacePresentation>
        take_live_surface_presentations(bool include_unchanged = false,
                                        bool* publication_changed = nullptr);
    // A registration is retained while its control remains attached. Native
    // display clocks use this to stay armed without polling the control tree or
    // requiring one UI callback per producer publication.
    [[nodiscard]] bool has_live_surface_presentations() const noexcept {
        return !live_surface_registrations_.empty();
    }

    // Native host idle handshake. Install/arm on the UI thread. The handler
    // may run on a producer thread and must only schedule lifetime-safe UI work.
    // One publication wakes each armed idle period; arm also checks generations
    // to cover a publication racing the host's final empty presentation drain.
    void set_live_surface_idle_wake_handler(std::function<void()> wake);
    void set_live_surface_idle_waiting(bool waiting);

    // Opens `content`, a live detached root, in a native popup window owned
    // by this window (owner, 2026-11-04; native_popup.hpp), at `bounds` in
    // this window's client area (logical units; each extent 1 to 32768),
    // kept inside the work area of its monitor. Only a true root window has
    // this capability: a sub-surface is not a Window (owner, 2026-11-05).
    // `owner` is a live, visible control of this window; the popup closes
    // when it is gone. When the run cannot open a popup window (no run, a
    // host without popup windows, a host refusal; the token's refusal()
    // names which) the content opens as an overlay at `bounds` instead, or
    // nothing opens (NativePopupOptions::fallback). std::logic_error for an
    // unavailable owner or content, std::invalid_argument for bounds out of
    // range or an invalid backdrop chain, changing nothing. UI thread.
    [[nodiscard]] NativePopupToken open_native_popup(const Control::Ptr& owner, const Control::Ptr& content,
                                                     Rect bounds, const NativePopupOptions& options);

    // Warm Popup windows (owner, 2026-11-08: APP_WINDOW_RULES_DESIGN Part S;
    // menus are Popups). Slot `slot` (below maximum_popup_windows; a menu
    // uses its depth) is one passive popup-kind host window, opened hidden
    // on the slot's first show and kept, hidden between shows, for this
    // window's life. show_popup_window shows `content` (a live detached
    // root) as its whole client at `bounds` (this window's client
    // coordinates, kept inside the monitor's work area), replacing content
    // already shown there; move_popup_window moves it; hide_popup_window
    // hides it and takes the content out. A Popup never takes the focus:
    // keys reach this window, and the control that opened the popup forwards
    // them to popup_window_model(slot), the model while the slot shows (else
    // null). False when the run cannot (no run, a host without popup
    // windows, a host refusal): the caller opens an overlay instead.
    // popup_window_closed() is raised with the slot when the host closes a
    // slot that shows. std::out_of_range for a slot out of range. UI thread.
    static constexpr std::size_t maximum_popup_windows = 8U;
    [[nodiscard]] bool popup_windows_available() const;
    // Whether this window's popup windows are translucent now: false on a
    // run whose host draws them opaque (X11 without a compositing manager),
    // where content shown in them casts no shadow and does not fade.
    // The answer follows what this run's popup windows were really granted
    // once one has opened: open the slot first (prepare_popup_window) so
    // that content sized for its shadow fits the window that shows it.
    [[nodiscard]] bool popup_windows_translucent() const;
    // Opens `slot`'s Popup window now, hidden, when it is not open yet (it
    // stays warm for the slot's shows). False when the run cannot open one.
    // std::out_of_range for a slot out of range. UI thread.
    bool prepare_popup_window(std::size_t slot);
    [[nodiscard]] bool show_popup_window(std::size_t slot, const Control::Ptr& content, Rect bounds);
    [[nodiscard]] bool move_popup_window(std::size_t slot, Rect bounds);
    void hide_popup_window(std::size_t slot) noexcept;
    [[nodiscard]] Window* popup_window_model(std::size_t slot) const noexcept;
    // The windows of its own this window shows over itself now, in screen
    // order: index i below maximum_popup_windows is Popup slot i (a menu's
    // depths open in turn), and index maximum_popup_windows is its tooltip's
    // Splash window. Each with where it is, in this window's client
    // coordinates (logical units; it may lie partly outside the client area,
    // and the host may have moved it to keep it on its monitor). A null
    // model for an index that shows nothing or whose frame the host does
    // not report. For compositing what the user sees (the automation's
    // capture). UI thread.
    static constexpr std::size_t shown_popup_window_count = maximum_popup_windows + 1U;
    [[nodiscard]] ShownPopupWindow shown_popup_window(std::size_t index) const;
    [[nodiscard]] Event<std::size_t>& popup_window_closed();
    // Why the host closed this window (the accepted HostClosedEvent's
    // reason: the user, the program, the session ending, a quit), once it
    // has; empty until then. Readable from the window's closed callback
    // (ApplicationWindowOptions::closed). Set only by HostSession.
    // ic: Fails empty (before the host session accepts the closed event (states constructed, attached,
    // ic: close_authorized)), unchanged. Returns stxlib::Optional<HostCloseReason>, owned by the caller.
    [[nodiscard]] stxlib::Optional<HostCloseReason> host_close_reason() const noexcept;
    // The phase of the host session that drives this window (IC3, the
    // window's public state query): constructed until a host attaches,
    // then attached, close_authorized, closed and shutdown, as
    // HostSession::snapshot().phase reports it; constructed for a window no
    // host drives. Set only by HostSession; a window outlives its session's
    // last phase write (shutdown is the session's, after which the window
    // stays at the phase it had when its session ended without it).
    [[nodiscard]] HostLifecyclePhase host_lifecycle_phase() const noexcept { return host_phase_; }
    // The slot drop-downs and pickers lift their lists and panels into
    // (PopupLift; owner, 2026-11-08: Part S scope for 0.5). Menus use the
    // slots below it, one per depth.
    static constexpr std::size_t picker_popup_window_slot = maximum_popup_windows - 1U;
    // While `slot` is set, every key and text event this window receives is
    // offered first to `popup_window_model(*slot)`, and routed here only when
    // that leaves it unhandled; none ends the forwarding. The control whose
    // Popup has the keyboard sets it (PopupLift does) and clears it when the
    // Popup hides. std::out_of_range for a slot out of range. UI thread.
    void forward_input_to_popup_window(stxlib::Optional<std::size_t> slot);
    void forward_input_to_popup_window(std::size_t slot) = delete;
    // The work area of the monitor under `client_point` (this window's
    // client coordinates), in client coordinates: the region a Popup window
    // may cover, which reaches past the client area onto the desktop. None
    // when the run cannot say (no run, no frame, no monitors). Reads the
    // monitor table into storage the window keeps. UI thread.
    [[nodiscard]] stxlib::Optional<Rect> popup_work_area(Point client_point);

    // The application this window joined, or null (none was current, or it
    // was destroyed first).
    [[nodiscard]] Application* application() const noexcept { return application_; }
    // Toasts (W-4; coordinator ruling: one presenter per window, on the
    // tooltip presenter's pattern, so that both move to lightweight Splash
    // windows in Part S). Only a true root window shows toasts, as only it
    // opens native popups.
    //
    // show_toast places `content`, a live control subtree with no parent
    // and in no window (the stock content is Toast), in an overlay owned by
    // `owner` (passive, as a tooltip: a disabled owner may show one),
    // centred above the bottom of the client area at the size it
    // measures, for `duration` (zero: until dismissed or hidden). A toast
    // that shows is replaced (dismissed `replaced`). The content takes no
    // focus from the window. When the toast closes, the content leaves the
    // overlay, detached again, so the caller may show it again. Returns the
    // toast's ID: 1 for the first, growing by one. std::invalid_argument for
    // an owner that is not a live, visible control of this window, null or
    // disposed content, content with a parent or in a window, or a negative
    // duration, changing nothing. UI thread.
    std::uint64_t show_toast(const Control::Ptr& owner, const Control::Ptr& content,
                             std::chrono::milliseconds duration = default_toast_duration);
    // Closes the toast that shows when `content` is its content, for
    // `reason` (the content's own close mark or action); false, changing
    // nothing, otherwise. UI thread.
    bool dismiss_toast(const Control& content, ToastDismissReason reason);
    // Closes the toast that shows (dismissed `hidden`). UI thread.
    void hide_toast();
    [[nodiscard]] bool toast_visible() const noexcept;
    // The content of the toast that shows, or null.
    [[nodiscard]] Control::Ptr toast_content() const noexcept;
    // The ID of the toast that shows, or 0.
    [[nodiscard]] std::uint64_t toast_id() const noexcept;
    // Raised after a toast closed, last in the operation that closed it.
    [[nodiscard]] Event<const ToastDismissal&>& toast_dismissed() noexcept { return toast_dismissed_; }

    // The chrome properties (window_capabilities.hpp) the program has
    // written; only these are sent to a host, so an unwritten text keeps the
    // title the window opened with.
    [[nodiscard]] WindowChromeFields written_chrome() const noexcept { return written_chrome_; }
    // The chrome properties the attached host honours (HostServices::
    // supported_window_chrome); none without a host.
    [[nodiscard]] WindowChromeFields supported_chrome() const noexcept;
    // The chrome properties the host applied at the last request; a written
    // property the host could not apply (its platform has no such thing, or
    // it refused) is missing here.
    [[nodiscard]] WindowChromeFields applied_chrome() const noexcept { return applied_chrome_; }
    // The chrome as the host is asked for it: the written properties' values
    // (the icon decoded to premultiplied BGRA8, empty when none or when the
    // image could not be decoded).
    [[nodiscard]] WindowChrome chrome() const;
    // A note the host shows after the window's text in its title bar: the
    // automation's in-use sign (" — Claude Opus 5.5 is using this")
    // while a model is connected. It is not part of `text`, so a program
    // that reads or writes its title never sees it, and clearing it shows
    // the text alone again. NUL-terminated UTF-8 (null clears it), at most
    // 1024 bytes, read during the call; std::invalid_argument for anything
    // else, changing nothing. UI thread.
    void set_title_note(const char* note);
    // The note shown now; empty for none. Valid until the next
    // set_title_note.
    [[nodiscard]] const char* title_note() const noexcept;
    // Draws the window's content with `saturation` of its colour (the
    // automation's wash while a model drives the window, MCP round 1;
    // ThemeDefinition::model_wash_saturation): 1, the default, draws it as
    // it is and costs nothing; below 1 the root's paint group carries a
    // saturate colour filter, after the root's own effect (a root effect
    // with a colour table keeps its own and is not washed). The band, the
    // window's overlays and its popup windows keep their colour; forced
    // high contrast draws no wash. Clamped to [0, 1]; a non-finite value
    // throws std::invalid_argument, changing nothing. The whole window
    // repaints when it changes. UI thread.
    void set_content_wash(double saturation);
    [[nodiscard]] double content_wash() const noexcept;
    // The automation's AI-mode veil (owner, 2026-11-24), shown while a
    // model holds control: grey barber-pole stripes, the progress bar's
    // marching stripes in grey, over the window's control surfaces
    // (buttons, fields, lists, scroll bars, tabs, menus, toolbars), never
    // over content (a canvas, an image, a document); and the X cursor over
    // the whole window (SurfaceRoot::model_cursor). The stripes stand
    // still (MCP round 4: the sign costs no frames), so the window paints
    // them once when they show and once when they go; forced high contrast
    // draws none. Captures leave the veil out unless asked
    // (WindowCaptureOptions::include_model_sign). UI thread.
    void set_model_veil(bool shown);
    [[nodiscard]] bool model_veil() const noexcept;
    // How many frames the veil's stripes have asked for: always 0, since
    // they stand still (kept for the tests that check it).
    [[nodiscard]] std::uint64_t model_veil_frames() const noexcept;
    // The platform's own window border in `colour`, or the system's colour
    // for none (HostServices::apply_system_border_colour: Windows 11 colours
    // its border, other hosts have none to colour). Applied now when a host
    // is attached, and again when one attaches. UI thread.
    void set_system_border_colour(stxlib::Optional<Color> colour);

    // -- the multiple document interface (DK decisions 60 to 63;
    // window_document_area.hpp) --
    // WinForms' Form surface over the window's docking document area: an
    // MDI child is a document of the area, named by its DockPanelId. The
    // area is bound by the docking workspace's main DockSite while it is
    // attached to this window; without one the children are empty and the
    // calls change nothing (activate_mdi_child and layout_mdi answer false).
    //
    // Whether the window is an MDI container: its document area shows its
    // documents as overlapping frames rather than tabs. Bound, it reads and
    // sets the area's presentation; unbound, it is kept and given to the
    // area that binds, once written. UI thread.
    [[nodiscard]] bool is_mdi_container() const;
    void set_is_mdi_container(bool container);
    // The children (the area's documents), in tree and tab order. Read into
    // storage the window keeps: valid until the next call. UI thread.
    [[nodiscard]] BorrowedSpan<DockPanelId> mdi_children() const&;
    BorrowedSpan<DockPanelId> mdi_children() const&& = delete;
    // The active child, or none.
    [[nodiscard]] stxlib::Optional<DockPanelId> active_mdi_child() const;
    // Activates a child; false for one the area does not hold.
    bool activate_mdi_child(const DockPanelId& child);
    // Arranges the children's frames (WinForms' LayoutMdi); false when
    // there is nothing to arrange. std::invalid_argument for a value
    // outside MdiLayout, changing nothing.
    bool layout_mdi(MdiLayout layout);
    // Whether minimized children line the bottom of the area (the default),
    // else its top (WinForms' MdiChildrenMinimizedAnchorBottom).
    [[nodiscard]] bool mdi_children_minimized_anchor_bottom() const noexcept { return mdi_icons_at_bottom_; }
    void set_mdi_children_minimized_anchor_bottom(bool bottom);
    // Raised after the active child changed, on the UI thread.
    [[nodiscard]] Event<const MdiChildActivation&>& mdi_child_activate() noexcept { return mdi_child_activate_; }
    // The window's main menu strip (WinForms' MainMenuStrip): the strip the
    // active child's menus merge into and whose end shows a maximized
    // child's caption buttons. Held weakly; null when none was set or it
    // is gone. A control of this window or not yet attached; the type is
    // checked by its users (gui_forms_controls), so any control is held.
    [[nodiscard]] Control::Ptr main_menu_strip() const noexcept { return main_menu_strip_.lock(); }
    void set_main_menu_strip(const Control::Ptr& strip);
    // Binds the document area (a DockSite calls it when it attaches), or
    // unbinds it (when it leaves; nothing for another area). Binding an
    // area unbinds the window's previous one and the area's previous
    // window, then gives the area the written container and anchor
    // settings. UI thread.
    void bind_document_area(WindowDocumentArea& area);
    void unbind_document_area(const WindowDocumentArea& area) noexcept;
    // The bound area, or null.
    [[nodiscard]] WindowDocumentArea* document_area() const noexcept { return document_area_; }

    // The frame sequence, the window's own (moved from SurfaceRoot by the
    // layer order): painting, damage, captures and the three engines.
    // Native host borrows its painter until shutdown; clear before destroying it.
    // Created framebuffers own their rendering state independently of the host.
    void set_framebuffer_painter(Painter* painter);
    // A picture of a control and its descendants as the window last laid
    // them out (stage DK phase D3: the drag stamp, owner decision D1): the
    // subtree's retained display chunks are replayed, every paint plane in
    // order, into an offscreen framebuffer of the host's own CPU raster at
    // `scale` device pixels per logical unit, and the pixels are registered
    // as one of this window's images (its application's, where it shares
    // ApplicationResources; premultiplied BGRA). The in-surface overlays a
    // control of the subtree owns (an ErrorProvider's icons, an open
    // drop-down; exhibit gap E3) are drawn over it, clipped to its bounds.
    // Areas the subtree does not paint stay transparent; the window's
    // backplane is not drawn.
    // None, changing nothing, while no framebuffer painter is installed (a
    // headless window, a host whose fonts are not ready), during a paint,
    // for a control of another window or not shown, for a scale outside
    // (0, 8], or when the framebuffer or the image registry refuses.
    // Cost: one replay of the subtree into ceil(width * scale) by
    // ceil(height * scale) pixels and one copy of them into the registry;
    // chunks the replay had to rebuild damage the window for its next paint;
    // at another scale than the window's every control is recorded afresh
    // at `scale` (exhibit gap E2) and the retained chunks are untouched.
    // The image lives until release_control_snapshot or the window's end.
    // The window is painting while it records and replays, as
    // capture_window says.
    [[nodiscard]] stxlib::Optional<ControlSnapshot> snapshot_control(const Control::Ptr& control, double scale);
    // The whole window as it presents itself (owner request 2026-11-09):
    // its backplane (the theme's window material, cleared where a
    // non-opaque backdrop is granted), every paint plane of its content,
    // its in-surface overlays unless `options` leaves them out, and its
    // outer band, replayed from the retained display after any pending
    // layout into an offscreen framebuffer of the host's own CPU raster,
    // as snapshot_control does. What the host composites outside the
    // window's pixels (the system backdrop, native frame and shadow) is not
    // drawn. Callable whenever the window is not painting, at any time
    // after the host attached, so a screenshot or a test needs no timer.
    // None, changing nothing, while no framebuffer painter is installed (a
    // headless window, a host whose fonts are not ready), during a paint,
    // for an empty window, for a scale outside (0, 8], or when the
    // framebuffer refuses. Cost: one replay of the window into
    // ceil(width * scale) by ceil(height * scale) pixels and one copy of
    // them; chunks the replay had to rebuild damage the window for its next
    // paint, and at another scale every control is recorded afresh at it,
    // as snapshot_control says. While it records and replays, the window is painting, as in
    // paint: an ImageAtlas fill made by a paint callback is deferred and
    // written when the capture ends (so the capture shows the slot's old
    // pixels and the next paint or capture the new ones), and input
    // dispatched meanwhile is deferred. On the UI thread (std::logic_error
    // elsewhere).
    [[nodiscard]] std::optional<WindowCapture> capture_window(const WindowCaptureOptions& options = {});
    // One control and its descendants as the window presents them (owner
    // request 2026-11-11, the theme palette): after any pending layout, the
    // backplane (unless `options` leaves it out) and every paint plane of
    // the subtree over the control's bounds grown by `options.margin` and
    // clipped to the window, replayed into an offscreen framebuffer of the
    // window's CPU raster, as capture_window does; the capture owns its
    // pixels (no image is registered, unlike snapshot_control). The
    // in-surface overlays a control of the subtree owns are drawn over it
    // unless `options` leaves them out (exhibit gap E3); siblings,
    // ancestors' own paint and other overlays are not drawn. `logical_size` is
    // the area's size. None, changing nothing, while no framebuffer
    // painter is installed (a headless window without an
    // OffscreenAttachment, a host whose fonts are not ready), during a
    // paint, for a control of another window or not shown, for an empty
    // area, for a scale outside (0, 8] or a refused margin, or when the
    // framebuffer refuses. Cost: one replay of the subtree into the area's
    // device pixels and one copy of them; rebuilt chunks and other scales
    // as snapshot_control says. The window is painting while it
    // records and replays, as capture_window says. On the UI thread
    // (std::logic_error elsewhere).
    [[nodiscard]] std::optional<WindowCapture> capture_control(const Control::Ptr& control,
                                                             const ControlCaptureOptions& options = {});
    // Returns an exact presentation receipt only when a complete candidate
    // replay remains current for its surface epoch. Ignoring the result is
    // valid for renderer-neutral inspection; a native host must require it.
    stxlib::Optional<PaintReceipt> paint(
        Painter& painter, Rect requested_damage = {});
    // Damage-preserving paint (stage DP): one lease and one receipt for a
    // bounded set of rectangles, each painted under its own clip so pixels
    // between them are untouched. Rectangles that overlap or nearly touch are
    // merged first; more than DamageRegion::maximum_rectangles collapse to
    // their bounds. An empty set paints the accumulated damage rectangles
    // rather than their bounding box.
    stxlib::Optional<PaintReceipt> paint(
        Painter& painter, std::span<const Rect> requested_damage);
    [[nodiscard]] DamageRegion take_damage();
    [[nodiscard]] DamageRegion take_damage(PaintPlane plane);

private:
    friend struct WindowTextCapability<Window>;
    friend struct WindowIconCapability<Window>;
    friend struct WindowFormBorderStyleCapability<Window>;
    friend struct WindowMinimizeBoxCapability<Window>;
    friend struct WindowMaximizeBoxCapability<Window>;
    friend struct WindowControlBoxCapability<Window>;
    friend struct WindowWindowStateCapability<Window>;
    friend struct WindowTopMostCapability<Window>;
    friend struct WindowOpacityCapability<Window>;
    friend struct WindowStartPositionCapability<Window>;
    friend struct WindowShowInTaskbarCapability<Window>;
    friend struct WindowMinimumSizeCapability<Window>;
    // The capabilities' hooks, chosen by the cell's type.
    void prepare_write(const decltype(text)& cell, std::string& incoming);
    void written(const decltype(text)& cell);
    void prepare_write(const decltype(icon)& cell, ImageId& incoming);
    void written(const decltype(icon)& cell);
    void prepare_write(const decltype(form_border_style)& cell, FormBorderStyle& incoming);
    void written(const decltype(form_border_style)& cell);
    void prepare_write(const decltype(minimize_box)& cell, bool& incoming);
    void written(const decltype(minimize_box)& cell);
    void prepare_write(const decltype(maximize_box)& cell, bool& incoming);
    void written(const decltype(maximize_box)& cell);
    void prepare_write(const decltype(control_box)& cell, bool& incoming);
    void written(const decltype(control_box)& cell);
    void prepare_write(const decltype(window_state)& cell, FormWindowState& incoming);
    void written(const decltype(window_state)& cell);
    void prepare_write(const decltype(top_most)& cell, bool& incoming);
    void written(const decltype(top_most)& cell);
    void prepare_write(const decltype(opacity)& cell, double& incoming);
    void written(const decltype(opacity)& cell);
    void prepare_write(const decltype(start_position)& cell, FormStartPosition& incoming);
    void written(const decltype(start_position)& cell);
    void prepare_write(const decltype(show_in_taskbar)& cell, bool& incoming);
    void written(const decltype(show_in_taskbar)& cell);
    void prepare_write(const decltype(minimum_size)& cell, Size& incoming);
    void written(const decltype(minimum_size)& cell);
    // Sends `fields` (those of them the program has written) to the
    // attached host, recording what it applied. Called by the written hooks
    // and, for every written property, by HostSession when a host attaches.
    void apply_window_chrome(WindowChromeFields fields);
    WindowChromeFields written_chrome_{};
    WindowChromeFields applied_chrome_{};
    // set_system_border_colour's colour, applied on each host attachment.
    stxlib::Optional<Color> system_border_colour_{};

    friend class SurfaceRoot;
    friend class HostSession;
    friend class Application;
    Window(Control::Ptr root, Size client_size, std::shared_ptr<ApplicationResources> resources,
           Application* application);
    // The application joined and the neighbours in its window list
    // (Application::join); observers, cleared when either side goes.
    Application* application_{};
    Window* previous_in_application_{};
    Window* next_in_application_{};
    // The multiple document interface (window_document_area.cpp). The bound
    // area observes this window and this window it; each clears the other
    // when it goes.
    friend class WindowDocumentArea;
    void release_document_area() noexcept;
    WindowDocumentArea* document_area_{};
    bool mdi_container_{};
    bool mdi_container_written_{};
    bool mdi_icons_at_bottom_{true};
    bool mdi_icons_written_{};
    mutable detail::LendingVector<DockPanelId> mdi_children_{};
    Control::WeakPtr main_menu_strip_{};
    Event<const MdiChildActivation&> mdi_child_activate_{};
    // Raises toast_dismissed.
    friend class detail::ToastPresenter;
    void raise_toast_dismissed(const ToastDismissal& dismissal);
    // The window's one toast presenter; made by the constructor and shut
    // down first in the destructor (it holds an overlay and a wake).
    std::unique_ptr<detail::ToastPresenter> toasts_;
    Event<const ToastDismissal&> toast_dismissed_{};
    // Native popups opened by this window, numbering their stable ids.
    std::uint64_t native_popup_serial_{};
    // The warm Popup windows, made on first use (popup_standby()). Shared
    // so that its deleter is bound where it is made.
    std::shared_ptr<detail::PopupStandby> popup_standby_{};
    // host_close_reason(): written by HostSession when it accepts the
    // closed event.
    stxlib::Optional<HostCloseReason> host_close_reason_{};
    // host_lifecycle_phase(): written by HostSession with its snapshot's phase.
    HostLifecyclePhase host_phase_{HostLifecyclePhase::constructed};
    [[nodiscard]] detail::PopupStandby& popup_standby();
    // Sends the corner preference to the attached host, if any, and takes
    // its report; changed corners repaint the band's strips. Called by
    // set_corner_preference and by HostSession when it attaches.
    void apply_corner_preference();
    // Called by HostSession: seeds the window's bindings with the host's
    // defaults unless they are seeded already.
    void install_host_key_map(const KeyMap& defaults);
    // Called by HostSession when the host reports HostCapability::locale:
    // seeds the window's application resources with the host's locale
    // unless the program set one or an earlier session seeded it.
    void install_host_locale(const HostLocale& locale);
    void initialize_cursor_identity() noexcept;
    void invalidate_cursor_interaction(CursorError cause) noexcept;
    std::uint64_t cursor_window_id_{};
    std::uint64_t cursor_metrics_generation_{1};
    struct LiveSurfaceRegistration final {
        Control::WeakPtr control;
        std::shared_ptr<LiveSurface> surface;
        std::uint64_t sampled_epoch{};
        std::uint64_t sampled_generation{};
        // Placement of the last presentation: destination, visible clip
        // before overlay subtraction, and the overlays crossing that clip.
        bool placed{};
        Rect placed_destination{};
        Rect placed_clip{};
        std::vector<Rect> placed_overlays{};
        // The paint bounds of what is drawn above the surface in its own
        // planes (collect_painted_above), kept while the cover key holds.
        std::vector<Rect> above_covers{};
        std::uint64_t above_layout_pass{};
        std::uint64_t above_semantic_generation{};
        std::uint64_t above_mutation_sequence{};
        Size above_client_size{};
        bool above_known{};
        LiveSurfaceWakeConnection idle_wake{};
        std::uint64_t observed_epoch{};
        std::uint64_t observed_generation{};
        // Pairing: the least content tag the next presented frame must
        // carry, and whether the present tick before already waited for it.
        std::uint64_t required_content_tag{};
        bool pairing_waited{};
        // Who hears of unpaired presentations, and the newest required tag
        // already told (one notice per required tag).
        std::weak_ptr<LiveSurfacePairingListener> pairing_listener{};
        std::uint64_t pairing_missed_tag{};
    };
    using LiveSurfaceRegistrationMap =
        std::unordered_map<std::uint64_t, LiveSurfaceRegistration>;
    // A framebuffer painter was attached (set_framebuffer_painter):
    // posts LiveSurfacePairingListener::live_surface_framebuffer_available to
    // every registration's listener.
    void notice_framebuffer_available();
    void collect_visible_overlay_rectangles(
        const Control::Ptr& control, std::vector<Rect>& rectangles) const;
    // The window pixels drawn above `live`'s surface outside the overlay
    // plane: the paint bounds of its descendants and of every control that
    // paints after it (the later siblings of it and of each ancestor, with
    // their subtrees). Overlay-plane controls are left to the overlay
    // rectangles. A live frame's copy leaves these pixels to retained
    // painting, as it leaves an overlay's.
    void collect_painted_above(const Control& live, std::vector<Rect>& rectangles) const;
    void collect_painted_subtree(const Control& control, std::vector<Rect>& rectangles) const;
    // The window pixels an overlay attachment (a menu, a tooltip, a drop-
    // down) covers: its root's paint bounds, shadow included, and any
    // descendant's that leave them (owner ruling D6: the live lane is
    // suspended only there).
    void collect_overlay_attachment_cover(const Control& control, Rect root_cover,
                                          std::vector<Rect>& rectangles) const;
    // The overlay rectangles of the last live drain, kept while nothing
    // they depend on changed (audit C8): the layout pass, the semantic
    // generation (visibility), the non-paint mutation sequence (a paint
    // plane change counts), the overlay attachments and the client size.
    struct OverlayCoverKey final {
        std::uint64_t layout_pass{};
        std::uint64_t semantic_generation{};
        std::uint64_t mutation_sequence{};
        std::size_t overlay_count{};
        Size client_size{};
        bool valid{};
        friend bool operator==(const OverlayCoverKey& left, const OverlayCoverKey& right) noexcept {
            return left.layout_pass == right.layout_pass && left.semantic_generation == right.semantic_generation &&
                   left.mutation_sequence == right.mutation_sequence &&
                   left.overlay_count == right.overlay_count && left.client_size == right.client_size &&
                   left.valid == right.valid;
        }
    };
    OverlayCoverKey overlay_cover_key_{};
    std::vector<Rect> overlay_cover_rectangles_{};
    [[nodiscard]] static std::vector<Rect> subtract_rectangle(
        Rect source, Rect cover);
    LiveSurfaceRegistrationMap live_surface_registrations_;
    std::shared_ptr<detail::LiveSurfaceIdleWake> live_surface_idle_wake_{};
    PresentationDeclaration presentation_declaration_{};
    // The frame sequence's steps (moved from SurfaceRoot by the layer order;
    // window_frame.cpp). A SubSurface keeps its own copy until it folds
    // into ContentSurface.
    // The backplane readers this frame's descriptions damaged, presented again
    // in the same frame, after the plane's descriptions, so glass shows the
    // backplane as drawn (E9-B); `again` runs the engines once more for them.
    void present_backplane_readers(bool again);
    stxlib::Optional<PaintReceipt> paint_rectangles_in_frame(Painter& painter, std::span<const Rect> rectangles,
                                                          bool explicit_request);
    // A capture at the surface's own scale in retained presenting (E-4):
    // every control under `roots` (a subtree and the overlays it owns, or
    // the root and the window's overlays) that is not hidden and owes a
    // description (owed or deferred: shown is forced for what the capture
    // shows), has none, or has one at another size or frame scale, is
    // described through the describe engine's path, its region collected.
    void describe_for_capture(std::span<const Control::Ptr> roots);
    void refresh_frame_plan();
    // The frame's planes and overlays drawn from the kept draw order
    // (retained presenting; the reference path walks the tree instead):
    // the covers decided per rectangle from the lists, the backplane where
    // none covers, each plane's list scanned once (draw_entries), the wash,
    // the veil, then the overlays' segments in order, all into the frame
    // batch (`direct` as the emit_ calls take it). A capture leaves out the
    // wash and the veil unless `with_sign`, and the overlays unless
    // `with_overlays` (WindowCaptureOptions); a frame draws both.
    void draw_from_order(Painter* direct, std::span<const Rect> painted, bool explicit_request,
                         const SurfaceMaterial& backplane, bool starts_clear, Rect paint_bounds,
                         std::uint64_t& scanned, std::uint64_t& painted_controls, bool with_sign,
                         bool with_overlays);
    // prepare_frame inside a paint-pass shadow frame (take_damage's).
    void prepare_frame_in_shadow_frame();
    // The three engines (E-3). prepare_frame runs, in order: the settle; the
    // resolve engine over resolve_owed; layout; and, in retained presenting,
    // the describe engine over describe_owed and the present engine over
    // present_owed, each collecting its controls' regions. take_damage and
    // paint run it first. A frame already being prepared, painted or
    // described returns at once.
    void prepare_frame();
    // Each control owing its resolution: its kept resolutions made current
    // for what its parts are made of now (product::make_current).
    void run_resolve_engine();
    // Each control owing its description, in slot order: not shown or being
    // initialized, it is deferred (describe_deferred); else its routines
    // specify it (specify_display_chunk, inputs from its record) and collect
    // takes its region.
    void run_describe_engine();
    // Each control owing a presentation from its specification, not shown or
    // described this frame: recorded again (present_again), its region
    // collected.
    void run_present_engine();
    // Describes one control (E-3): its previous chunk, committed size,
    // frame scale and plane read from its record, specify_display_chunk,
    // collect_region. A routine that throws leaves its old chunk, its paint
    // bit and describe_owed on `slot` (the slot it held before), then the
    // exception goes on. False when a routine took it from its place. The
    // describe engine and describe_for_capture both describe through here.
    [[nodiscard]] bool describe_control(Control& control, detail::tracker::Slot slot, bool invalidated);
    // Published checking's test of a localized description (E-3 fix): the
    // old and the new chunk draw the same outside `area` (the union of the
    // localized rectangles, in the control's coordinates); a difference
    // fails fast naming the control, whose invalidate(Rect) understated its
    // change.
    void check_localized_claim(const Control& control, const detail::DisplayChunk& previous,
                               const detail::DisplayChunk& current, Rect area);
    // The handover of a capture at the surface's own scale: the subtrees in
    // `roots` described (describe_for_capture), the veil gathered when
    // `with_veil`, the check, presenting. A capture at another scale
    // records as it paints and does not present.
    void settle_capture_for_presenting(std::span<const Control::Ptr> roots, bool with_veil);
    // paint_rectangles timed against the paint budget
    // (HousekeepingExpectation::paint_within_budget).
    stxlib::Optional<PaintReceipt> paint_timed(Painter& painter, std::span<const Rect> rectangles,
                                            bool explicit_request);
    // One paint pass over `rectangles` (window coordinates, disjoint after
    // merging). With `explicit_request`, every plane paints each rectangle;
    // otherwise each plane paints only where it holds damage.
    stxlib::Optional<PaintReceipt> paint_rectangles(
        Painter& painter, std::span<const Rect> rectangles,
        bool explicit_request);
};

} // namespace gui_forms

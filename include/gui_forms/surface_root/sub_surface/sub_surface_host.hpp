#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/control.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <stxlib/managed_thread.hpp>
#include <stxlib/optional.hpp>

namespace gui_forms {

class LiveSurfacePairingListener;

// Counters of a host's side of its sub-surface's requests (design note
// section 15). UI thread.
struct GUI_FORMS_API SubSurfaceRequestStatistics final {
    std::uint64_t received{};
    // Answered shown by the window's tooltip presenter.
    std::uint64_t shown{};
    // Refused by the window's policy (its tooltips off for that origin).
    std::uint64_t declined{};
    // Dropped as out of date: measured in an older content epoch, or older
    // than the pointer or focus leaving the host.
    std::uint64_t stale{};
    // Revoked by the host: the pointer or keyboard focus left it.
    std::uint64_t revoked{};
    // Revoked by the sub-surface.
    std::uint64_t withdrawn{};
    // Alerts raised on the host for the sub-surface (SurfaceRoot::raise_alert).
    std::uint64_t alerts{};
};

// How a host's sub-surface thread ended (SubSurfaceHost::stopped): stopped
// when the host stopped it (new content, leaving the window), failed when
// the content threw or built no root, with what it threw, abandoned when
// the stop's termination grace passed with a GUI.Forms thread's code still
// running, killed when it passed with a ManagedThread's (or its budget ran
// out), crashed when a ManagedThread's content faulted
// (SubSurfaceThread::stop). Only those five: a thread that ended is never
// starting or running, and only a failure or a crash names one
// (state-machine audit E4).
class GUI_FORMS_API SubSurfaceStopped final {
public:
    // Stopped by the host, with no failure.
    SubSurfaceStopped() noexcept = default;
    // Failed, with what the content threw (or why it built no root).
    [[nodiscard]] static SubSurfaceStopped failed(std::string failure) {
        SubSurfaceStopped ended;
        ended.state_ = SubSurfaceState::failed;
        ended.failure_ = std::move(failure);
        return ended;
    }
    // Abandoned by the host's stop: the thread is detached, still running.
    [[nodiscard]] static SubSurfaceStopped abandoned() noexcept {
        SubSurfaceStopped ended;
        ended.state_ = SubSurfaceState::abandoned;
        return ended;
    }
    // Killed by the host's stop or its budget: the ManagedThread's content
    // was preempted and its thread reclaimed.
    [[nodiscard]] static SubSurfaceStopped killed() noexcept {
        SubSurfaceStopped ended;
        ended.state_ = SubSurfaceState::killed;
        return ended;
    }
    // Crashed, with what the fault was.
    [[nodiscard]] static SubSurfaceStopped crashed(std::string failure) {
        SubSurfaceStopped ended;
        ended.state_ = SubSurfaceState::crashed;
        ended.failure_ = std::move(failure);
        return ended;
    }
    [[nodiscard]] SubSurfaceState state() const noexcept { return state_; }
    // Empty unless the state is failed or crashed.
    [[nodiscard]] const std::string& failure() const& noexcept { return failure_; }
    const std::string& failure() const&& = delete;

private:
    SubSurfaceState state_{SubSurfaceState::stopped};
    std::string failure_{};
};

// The parent's control for one threaded sub-surface (stage S2, design note
// section 2): it occupies the region, owns the sub-surface's thread, sizes
// and reconfigures it, and composes its LiveSurface into the window. On the
// window's dirty structure it is one control; the sub-surface's frames never
// mark the window's tree. UI thread, like every control of its window.
//
// Life: the content starts on its own thread the first time the host is
// attached to a Window with a non-empty size (nothing is produced before
// the first agreed size, resize rule 5), and stops when the host leaves
// the window: the thread releases the content and is joined. A host that
// is attached again shows nothing until it is given content again. The
// sub-surface's controls have no Window, so an AnimationTimer there never
// ticks; they animate on SurfaceRoot::schedule_ui_timer of their own root.
//
// Input: the host is a tab stop. Pointer events that
// reach it (the window's capture holds a pressed pointer on it), and key and
// text events while it has keyboard focus, are forwarded in order to the
// sub-surface's thread, which dispatches them to its own tree; the window's
// accelerator pre-filter has already run. Keys the sub-surface leaves
// unhandled come back asynchronously and continue in the window as if the
// host had not handled them: bubble from the host's parent, accelerators,
// dialog keys, and Tab, which moves focus past the host because the
// sub-surface's own traversal does not wrap. Keyboard focus inside the
// sub-surface follows the host's focus and the window's activation.
//
// Requests: the sub-surface shows nothing beyond
// its region, so it asks for its tooltips. The host receives each request on
// the window's thread, drops it as stale when it is out of date, declines it
// when the window's tooltips are off for its origin, and otherwise offers it
// to the window's tooltip presenter as one of its tooltip items
// ("sub-surface-request.<id>", anchored at the host's origin plus the
// request's anchor), which applies every policy and placement; a program
// request is shown at once. Answers go back asynchronously. The host revokes
// the pointer's requests when the pointer leaves it, the keyboard's when its
// keyboard focus leaves, and drops every request when its thread stops.
//
// Notices: `stopped` is raised once for each
// thread that ends, whether the host stopped it or its content failed, and
// `pairing_missed` once for each content epoch whose required frame was not
// published in time, so the window presented an older frame unpaired (the
// epoch is the payload). Both are raised by tasks posted to the window's
// thread, never inside the present path or the stop that found them: a
// handler may set new content or call redraw_all. A host destroyed before
// its task runs raises nothing; one detached raises `stopped` only while
// its former window's dispatcher still runs.
//
// Accessibility: the sub-surface
// publishes an immutable semantic snapshot whenever its tree's semantic
// generation moves, and the host publishes that snapshot's nodes as its own
// virtual children, so every host adapter reads one tree from the window's
// snapshot and names those nodes as it names any virtual child. Each node
// is translated into the window: its stable identity is prefixed with the
// host's ("<host>.<node>"), and so is a controlled panel's; its bounds move
// by the host's position; its runtime identity is
// virtual_semantic_runtime_id of "<host>#<node's runtime identity>", so a
// node of a control the sub-surface replaced, or of a restarted
// sub-surface, is a different node; and it is focused only while the
// sub-surface has keyboard focus. Actions on those nodes are posted to the
// sub-surface's thread with the node's own runtime identity, which refuses
// them there if the control has gone since; a focus action also focuses
// the host. Editable text on those nodes publishes its value and selection
// but no text layout (Window::semantic_text_layout answers only for the
// window's own controls), so hosts offer no text ranges inside a
// sub-surface.
class GUI_FORMS_API SubSurfaceHost final : public Control {
public:
    explicit SubSurfaceHost(StableId stable_id);
    ~SubSurfaceHost() override;

    // Whether the host publishes the sub-surface in the window's semantic
    // tree: its own pane and the sub-surface's nodes as its virtual
    // children (the class comment). On by default. A control that publishes
    // what the sub-surface draws itself (a DataGridView's cell region: the
    // grid publishes its cells) turns it off; the host then publishes no
    // node, takes no snapshot and performs no semantic action, and the
    // sub-surface's own controls are reached only through its owner.
    void set_publishes_semantics(bool publishes);
    [[nodiscard]] bool publishes_semantics() const noexcept { return publishes_semantics_; }
    // The content to show and whether it covers its whole region with
    // opaque pixels (the window then copies its frames instead of blending,
    // resize rule 2). A running sub-surface is stopped and joined first.
    // Null content stops it and leaves the region empty.
    void set_content(std::unique_ptr<SubSurfaceContent> content, bool opaque);
    // As set_content, moving from `content` only once nothing before the
    // take can fail: a throw before it leaves `content` holding the
    // content, so a caller that promised not to take it on failure (the C
    // ABI) can give it back. After the take the host holds it.
    void adopt_content(std::unique_ptr<SubSurfaceContent>& content, bool opaque);
    [[nodiscard]] bool opaque() const noexcept { return opaque_; }
    // How the sub-surface's frames are paced (LivePacingPolicy;
    // docs/user/animation-and-live-content.md, "Choose a pacing"). Inventory
    // pacing, the default, suits animation, video and anything that should
    // render as soon as it can: the sub-surface paints whenever its tree is
    // dirty and a buffer is free, up to frames_in_flight frames ahead of the
    // screen, so a frame that costs more than a refresh lowers the rate to
    // that cost rather than halving it. Display pacing keeps one frame in
    // flight and paints only once the window showed the last, for a
    // latency-critical, input-heavy region. Throws std::invalid_argument for
    // an undefined pacing or frames_in_flight outside 1 to 2. A change
    // reaches a running sub-surface as a configuration (a new content epoch).
    void set_pacing(LivePacingPolicy pacing);
    [[nodiscard]] LivePacingPolicy pacing() const noexcept { return pacing_; }
    // The parent's redraw-all: sends a configuration
    // under a new content epoch carrying `update` (null for none), so that
    // the sub-surface's first frame at that epoch shows it and the window
    // composes no older frame once it pairs (section 6). Call it in the same
    // turn as the chrome change it must agree with (a scroll, a column
    // width). Returns the epoch the update rides: the new content_epoch(),
    // or, while there is no content, no window or no device size yet, 0 and
    // the update waits for the first configuration (a newer one replaces
    // it). New content (set_content) discards a waiting update.
    std::uint64_t redraw_all(std::unique_ptr<SubSurfaceContentUpdate> update);
    // Whether the sub-surface's thread exists (started and not stopped).
    [[nodiscard]] bool started() const noexcept { return running_.has_value(); }
    // The thread's state; while there is none, abandoned or killed when the
    // last stop abandoned or killed its thread (until new content starts),
    // stopped otherwise.
    [[nodiscard]] SubSurfaceState state() const;
    // How long a stop waits for the sub-surface's thread before abandoning
    // it (SubSurfaceThread::stop; default_sub_surface_termination_grace,
    // capped at maximum_sub_surface_termination_grace). Replacing the
    // content, leaving the window (closing it, shutting the application
    // down) and destroying the host all stop the thread this way and never
    // wait longer. An abandoned thread's last frame stays, dimmed, while the
    // host has no new content.
    void set_termination_grace(std::chrono::milliseconds grace);
    [[nodiscard]] std::chrono::milliseconds termination_grace() const noexcept { return termination_grace_; }
    // What the content threw or why it built no root, for state failed;
    // empty otherwise (SubSurfaceThread::failure).
    [[nodiscard]] std::string failure() const;
    [[nodiscard]] SubSurfaceStatistics statistics() const;
    // The thread's ManagedThread diagnostics (SubSurfaceThread::
    // managed_diagnostics); while there is none, the last stopped thread's
    // (state idle before any, and for a GUI.Forms thread).
    [[nodiscard]] stxlib::ManagedThreadDiagnostics managed_diagnostics() const noexcept;
    // Posts to the sub-surface's thread (SubSurfaceThread::dispatcher);
    // empty while it is not running.
    [[nodiscard]] WindowDispatcher dispatcher() const;
    // The content epoch of the newest configuration sent (design note
    // section 6); zero before the first.
    [[nodiscard]] std::uint64_t content_epoch() const noexcept { return content_epoch_; }
    // The surface the sub-surface publishes into; null before it started.
    [[nodiscard]] std::shared_ptr<LiveSurface> live_surface() const noexcept {
        return running_ ? (*running_).surface : std::shared_ptr<LiveSurface>{};
    }
    // Keys the sub-surface returned after the host had lost keyboard focus
    // or left its window; they are not replayed in the window.
    [[nodiscard]] std::uint64_t returned_keys_discarded() const noexcept { return returned_keys_discarded_; }
    [[nodiscard]] const SubSurfaceRequestStatistics& request_statistics() const noexcept {
        return request_statistics_;
    }
    // The sub-surface's open requests as tooltip parts, in window
    // coordinates; a program request has no bounds (it is shown at once,
    // never found under the pointer or focus).
    [[nodiscard]] std::vector<SemanticNode> tool_tip_items() const override;
    // A thread ended (see the class comment). Raised on the window's thread
    // by a posted task.
    [[nodiscard]] Event<const SubSurfaceStopped&>& stopped() noexcept { return stopped_; }
    // The window presented a frame older than the epoch it required (the
    // payload) once the one-frame wait ran out. Raised on the window's
    // thread by a posted task, once per epoch.
    [[nodiscard]] Event<std::uint64_t>& pairing_missed() noexcept { return pairing_missed_; }
    void append_interactions(std::vector<InteractionDeclaration>& interactions) const override;

    // Arranges as any control, then reconfigures the sub-surface when its
    // device size or scale changed. The window's theme and presentation
    // settings travel with every configuration, and a change of either
    // sends one.
    void arrange(Rect final_bounds) override;
    // Composes the newest frame into the region (Painter::draw_live_surface),
    // at the content's placement, clipped to the region.
    void on_paint(Painter& painter, Rect local_damage) override;
    // The visible-area guarantee at a root. With a
    // design size (Control::design_size) the sub-surface's root is laid out
    // at that size and placed in the region by the host's viewport_fit
    // (place_viewport_content): contain and cover render it at the window's
    // scale times the placement's, so text and pictures are drawn at their
    // real pixel size, never stretched; scroll and clip show it at its own
    // size from the region's top left (a sub-surface does not scroll: a
    // scroll is recorded unanswered). Pointer positions, the semantic nodes,
    // the input method's caret and tooltip anchors map through the
    // placement. Without a design size the content fills the region at the
    // window's scale, as before. Reports the placement's scale while it
    // carries out a contain or cover; none otherwise.
    [[nodiscard]] stxlib::Optional<double> applied_viewport_scale() const noexcept override;
    // True: the host places its content itself (content_placement).
    [[nodiscard]] bool scales_design_space() const noexcept override;
    // Media: its contain has no floor but its fit's.
    [[nodiscard]] bool shows_media_content() const noexcept override;
    [[nodiscard]] const ControlAnatomy& anatomy() const noexcept override;
    // A pane of its own, named by the accessible name ("Sub-surface"
    // without one), whose default action focuses it: the host is the tab
    // stop through which focus enters the sub-surface. The sub-surface's
    // tree publishes its nodes in its own root, not under this one.
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    // The sub-surface's newest semantic snapshot taken by the host,
    // translated into the window (see the class comment); empty before the
    // first and while no sub-surface runs.
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    // Posts the action to the sub-surface when `stable_id` names one of the
    // nodes semantic_virtual_children publishes and that node offers it
    // (focus: a focusable node). True when posted; the sub-surface performs
    // or refuses it on its own thread (SubSurfaceStatistics).
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;
    // The parts it publishes, as dot members (see Control::Parts). `content` is
    // the composed sub-surface frame, present once the sub-surface has a
    // LiveSurface; the sub-surface's own controls are parts of its tree,
    // not of the host.
    struct GUI_FORMS_API Parts final {
        PartGeometry region;
        PartGeometry content;
        PartGeometry focus;
    };
    struct GUI_FORMS_API States final {
        bool normal{};
        bool enabled{};
        bool disabled{};
        bool focused{};
        bool focus_visible{};
    };
    [[nodiscard]] Parts parts() const;
    [[nodiscard]] States states() const;

protected:
    void publish_part_geometry(std::span<PartGeometry> geometry) const override;
    void on_attached_to_window() override;
    void on_detaching_from_window(SurfaceRoot& former_window) noexcept override;
    // Forward to the sub-surface while it runs and mark the event handled.
    // Forward the mouse to the sub-surface while it runs and mark it
    // handled, then raise the event. The window's enter is not forwarded:
    // the move that caused it starts the sub-surface's own hover.
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;
    void on_mouse_leave() override;
    // Forward a key no subscriber handled to the sub-surface.
    void on_key_down(KeyEventArgs& arguments) override;
    void on_key_up(KeyEventArgs& arguments) override;
    void on_text_input(TextInputEvent& event) override;
    void on_focus_changed(bool focused) override;
    // The sub-surface's published caret: its coordinates are the host's.
    [[nodiscard]] stxlib::Optional<Rect> text_input_caret() const override;

private:
    // Hands the configured surface to `window`'s live-surface path: queues
    // its presentation, requires the content epoch and sets the pairing
    // listener (sub_surface_host_pairing.cpp, in the window area).
    void pair_with_window(Window& window);
    // Withdraws the window's registration of the surface (the window stops
    // placing it over the host and lets it go); nothing without one.
    void withdraw_from_window(const std::shared_ptr<LiveSurface>& surface) noexcept;
    // Notices as the window's pairing listener (Notices is complete only in
    // sub_surface_host.cpp).
    [[nodiscard]] std::weak_ptr<LiveSurfacePairingListener> pairing_listener() const noexcept;
    // The sub-surface's key return target for one thread. The host owns it
    // and revokes it when that thread stops; a key posted before then finds
    // it revoked or released and is dropped. Parent thread only.
    class KeyReturn;
    // The sub-surface's request target for one thread, revoked the same way.
    class RequestTarget;
    // Where the answers to the alerts raised for one thread go, revoked the
    // same way.
    class AlertRelay;
    // An alert raised on the host's root for the sub-surface: the root's
    // alert ID and the sub-surface's request ID.
    struct RaisedAlert final {
        std::uint64_t raised{};
        std::uint64_t request{};
    };

    // A request the sub-surface posted (RequestTarget).
    void receive_request(const SubSurfaceRequest& request);
    void receive_revoke(std::uint64_t id);
    // Revokes every open request of `origin` and tells the sub-surface.
    void revoke_requests(SubSurfaceToolTipOrigin origin);
    void answer(std::uint64_t id, SurfaceRequestResult result, HostDialogChoice choice = HostDialogChoice::none);
    // An alert the sub-surface raised: raised again on the host's root,
    // whose one answer goes back (relay_alert).
    void receive_alert(const SubSurfaceRequest& request);
    void relay_alert(const SurfaceRequestOutcome& outcome);
    // The window's presenter showed or closed one of this host's items.
    void on_window_tool_tip(const ToolTipEvent& change);
    // The sub-surface's semantics listener for one thread, revoked like
    // KeyReturn. Parent thread only.
    class SemanticsNotice;
    // The host's own notices, alive as long as the host and revoked by its
    // destructor: the window's unpaired-presentation notices, the thread's
    // end notice, and the stop notices the host posts for itself. Parent
    // thread only.
    class Notices;
    // The task a stop posts to raise `stopped` through Notices.
    class PostedStop;
    // The task the host posts when its thread failed before the end
    // listener was set (Notices::sub_surface_ended).
    class PostedEnd;
    // A posted notice ran (Notices): raises the event.
    void notice_thread_ended();
    void notice_stopped(const SubSurfaceStopped& stopped);
    void notice_pairing_missed(std::uint64_t epoch);
    // The window can make framebuffers now (Notices): sends the configuration
    // again when the last one, or the start, went out without one.
    void notice_framebuffer_available();

    // Tells the sub-surface whether it has keyboard focus: the host is the
    // window's focused control in an active window. `entry` is where focus
    // goes when it enters.
    void update_keyboard_focus(SubSurfaceFocusEntry entry);
    void on_window_active_changed(bool active);
    // Takes or releases the window's pointer capture for a forwarded press
    // or release (pressed_buttons_).
    void hold_capture_for(const PointerEvent& event);
    // Posts one pointer event to the sub-surface (`event` in the window's
    // coordinates): the mouse raisers' events and the leave.
    void forward_pointer(const PointerEvent& event);
    // Posts the mouse raiser's event and marks it handled.
    void forward_mouse(MouseEventArgs& arguments);
    // Posts one key event (a key no subscriber handled) and marks it handled.
    void forward_key(KeyEventArgs& arguments, KeyAction action);
    // A key the sub-surface returned (KeyReturn): continues in the window.
    void continue_returned_key(const KeyEvent& event);
    // A semantics notice (SemanticsNotice): takes the newest snapshot and
    // marks the host's semantics.
    void take_sub_surface_semantics();
    // Starts the thread when it can, and sends a configuration when the
    // region's device size or the window scale changed: a new content epoch,
    // a framebuffer at the new size, the pairing requirement, and a paint of
    // the region so the change is presented without waiting for an expose
    // (resize rule 3).
    void configure_region();
    // Stops the thread (bounded: SubSurfaceThread::stop). `keep_last_frame`:
    // an abandoned thread's last frame stays, dimmed, until the next stop
    // or start (a set_content without new content); otherwise it goes.
    void stop_thread(bool keep_last_frame = false) noexcept;
    // Stops drawing an abandoned thread's last frame, if one is kept.
    void drop_abandoned_frame() noexcept;
    // Where the sub-surface's root goes in the region now: its
    // logical size, its scale relative to the window's, its rectangle in
    // the host's local coordinates, and whether that carries out a contain
    // or cover.
    struct ContentPlacement final {
        Size logical{};
        double scale{1.0};
        Rect destination{};
        bool applied{};
    };
    [[nodiscard]] ContentPlacement content_placement() const noexcept;
    // A point of the host's local coordinates in the sub-surface's, and a
    // rectangle of the sub-surface's in the host's, through placement_.
    [[nodiscard]] Point content_point(Point local) const noexcept;
    [[nodiscard]] Rect local_rectangle(Rect content) const noexcept;
    // The window's theme or presentation settings changed: the next
    // configuration carries them under a new content epoch.
    void on_window_theme_changed(const Theme& theme);
    void on_window_presentation_changed(const PresentationSettings& settings);

    // One running sub-surface (state-machine audit E4): its thread, the
    // live surface it writes, and the helpers its notices come back
    // through, made and dropped as one. The thread and the surface are set
    // whenever the optional holds a value; a start that throws part-way
    // leaves later helpers null, and stop_thread tests each.
    struct Running final {
        std::unique_ptr<SubSurfaceThread> thread{};
        std::shared_ptr<LiveSurface> surface{};
        std::shared_ptr<KeyReturn> key_return{};
        std::shared_ptr<RequestTarget> request_target{};
        std::shared_ptr<AlertRelay> alert_relay{};
        // Null while the host does not publish semantics.
        std::shared_ptr<SemanticsNotice> semantics_notice{};
        // The window dispatcher the thread's notices go through, kept so
        // that a stop while detaching still posts to the former window.
        WindowDispatcher notice_dispatcher{};
        // `stopped` is already raised (or posted) for this thread.
        bool end_noticed{};
    };
    [[nodiscard]] SubSurfaceThread& running_thread() const noexcept { return *(*running_).thread; }

    // The content before it starts (the thread owns it once started).
    std::unique_ptr<SubSurfaceContent> content_{};
    std::optional<Running> running_{};
    // How the last stop ended its thread: abandoned or killed (that state
    // until new content starts), stopped otherwise; and the thread's last
    // frame while it is kept.
    SubSurfaceState last_stop_{SubSurfaceState::stopped};
    // The last thread stopped, kept until the next stop for its
    // diagnostics (managed_diagnostics).
    std::unique_ptr<SubSurfaceThread> retired_thread_{};
    std::shared_ptr<LiveSurface> abandoned_frame_{};
    Rect abandoned_destination_{};
    std::chrono::milliseconds termination_grace_{default_sub_surface_termination_grace};
    std::uint64_t content_epoch_{};
    // The device size and scale of the last configuration sent.
    std::uint32_t pixel_width_{};
    std::uint32_t pixel_height_{};
    double configured_scale_{};
    // The placement of the last configuration sent (identity before the
    // first), and its logical size.
    ContentPlacement placement_{};
    Size configured_logical_{};
    bool opaque_{};
    LivePacingPolicy pacing_{};
    // An environment change not yet sent.
    bool environment_changed_{};
    // A redraw-all not yet sent, and its update (redraw_all).
    bool redraw_requested_{};
    // The window had no framebuffer painter when the running thread was
    // started (no text-measuring framebuffer) or last given a device size
    // (no framebuffer): the window's framebuffer notice sends the
    // configuration again with what was missing.
    bool text_measure_missing_{};
    bool framebuffer_missing_{};
    std::unique_ptr<SubSurfaceContentUpdate> pending_update_{};
    SubscriptionToken theme_subscription_{};
    SubscriptionToken presentation_subscription_{};
    SubscriptionToken active_subscription_{};
    SubscriptionToken tool_tip_subscription_{};
    // The sub-surface's open requests, oldest first.
    std::vector<SubSurfaceRequest> requests_{};
    // The alerts raised for the sub-surface and not yet answered.
    std::vector<RaisedAlert> alerts_{};
    // The input sequences of the newest pointer leave and focus leave
    // forwarded: an older request of that origin is stale.
    std::uint64_t pointer_left_sequence_{};
    std::uint64_t focus_left_sequence_{};
    SubSurfaceRequestStatistics request_statistics_{};
    // The newest snapshot taken from the running sub-surface; null before
    // the first and after the thread stopped.
    std::shared_ptr<const SemanticSnapshot> semantics_{};
    // set_publishes_semantics.
    bool publishes_semantics_{true};
    // The sub-surface was last told it has keyboard focus.
    bool keyboard_inside_{};
    // The non-primary pointer buttons forwarded down and not yet up, one bit
    // per PointerButton. While any is down the host holds the window's
    // pointer capture, so a drag that leaves the region still reaches the
    // sub-surface; the window itself captures only
    // for the primary button.
    std::uint8_t pressed_buttons_{};
    // The host, not the window, took the capture pressed_buttons_ holds.
    bool took_capture_{};
    std::uint64_t returned_keys_discarded_{};
    Event<const SubSurfaceStopped&> stopped_;
    Event<std::uint64_t> pairing_missed_;
    std::shared_ptr<Notices> notices_{};
};

} // namespace gui_forms

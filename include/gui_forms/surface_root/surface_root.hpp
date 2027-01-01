#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/allocation/counted_allocator/counted_allocator.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/surface_root/update_scope/update_scope.hpp"
#include "gui_forms/surface_root/frame_phase/frame_phase.hpp"
#include "gui_forms/types/extent/extent.hpp"
#include "gui_forms/engine/recording/recording_services.hpp"
#include "gui_forms/tracker/segment/segment.hpp"

#include "gui_forms/commands/command_route/command_route.hpp"

#include "gui_forms/control.hpp"
#include "gui_forms/theme/types/theme_types.hpp"
#include "gui_forms/display.hpp"
#include "gui_forms/dispatcher.hpp"
#include "gui_forms/diagnostics/blend_study/blend_study.hpp"
#include "gui_forms/diagnostics/invalidation_overlay/invalidation_overlay.hpp"
#include "gui_forms/engine/motion_clock/motion_clock.hpp"
#include "gui_forms/engine/part_shape/part_shape.hpp"
#include "gui_forms/engine/part_table/engine_part_table.hpp"
#include "gui_forms/live_surface/wake_connection/live_surface_wake_connection.hpp"
#include "gui_forms/event.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/metrics.hpp"
#include "gui_forms/paint_framebuffer.hpp"
#include "gui_forms/host/compositor/window_backdrop.hpp"
#include "gui_forms/presentation/backdrop/backdrop_chain.hpp"
#include "gui_forms/presentation/band/window_band.hpp"
#include "gui_forms/types/paint_path/paint_path.hpp"
#include "gui_forms/host/cursor_interaction/cursor_interaction.hpp"
#include "gui_forms/host/types/native_window_state/native_window_state.hpp"
#include "gui_forms/layout/diagnostics/layout_diagnostics.hpp"
#include "gui_forms/layout/viewport_fit/viewport_fit.hpp"
#include "gui_forms/platform/page_files.hpp"
#include "gui_forms/resources.hpp"
#include "gui_forms/scheduler.hpp"
#include "gui_forms/presentation/presentation_types.hpp"
#include "gui_forms/surface_root/interaction/interaction_snapshot.hpp"
#include "gui_forms/surface_root/tool_tips/tool_tips.hpp"
#include "gui_forms/surface_root/requests/surface_requests.hpp"
#include "gui_forms/surface_root/draw_trace/draw_trace.hpp"
#include "gui_forms/visual_inspection/types/visual_inspection_types.hpp"
#include "gui_forms/types/platform_types/platform_types.hpp"

#include <atomic>
#include <chrono>
#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <stxlib/detail/batch_list.hpp>
#include <stxlib/inline_vector.hpp>
#include <stxlib/optional.hpp>
#include <stxlib/thread_safety.hpp>
#include <stxlib/unique.hpp>
#include <stxlib/vector.hpp>
#include <stxlib/view.hpp>

namespace gui_forms {

class STXLIB_CAPABILITY("UI thread") SurfaceRoot;
class UpdateScope;
class Timer;
class BackgroundWorker;
class ImageList;
class HostServices;
class HostSession;
class BindingSource;
class BindingContext;
class LiveSurface;
class PaintFramebuffer;
struct HelpRequestEvent;
struct PartPaint;
class RuleSet;
// The internal drag engine (src/core/drag_engine/drag_engine.hpp).
class DragEngine;
namespace detail {
// tools/layout_probe/surface_root_layout_probe.py: reads the members'
// offsets as two libraries compile them.
struct SurfaceRootLayoutProbe;
struct ModelSignState;
struct LiveSurfaceIdleWake;
class OverlayAttachment;
class AcceleratorAttachment;
class RecordingPainter;
class DisplayChunk;
// The describe engine's two recorders (src/core/surface_root/engines/
// engine_recorders.hpp), made at first use and destroyed by this function.
struct EngineRecorders;
GUI_FORMS_API void destroy_engine_recorders(EngineRecorders* recorders) noexcept;
// The window's plan (drawing plan, sub-plans 2 and 5;
// src/core/display/frame_plan), private to the library: owned by the
// surface root (detail::FrameState::frame_plan), destroyed through this.
struct FramePlan;
struct PlanPicture;
struct PlanGatherCounts;
GUI_FORMS_API void destroy_frame_plan(FramePlan* plan) noexcept;
// The PNG decodes a root asked for since its last flush
// (src/core/image/picture_decode_queue.hpp), made at the first and
// destroyed through this.
struct PictureDecodeHold;
GUI_FORMS_API void destroy_picture_decode_hold(PictureDecodeHold* held) noexcept;
// Drawing sub-plans 9 and 11 (src/core/display/paint_list/): where a
// finished product is written as an item, and the window's keeper.
struct DirectPaintTarget;
class PaintKeeper;
// What an entry of the kept draw order is (DrawEntry).
enum class DrawEntryKind : std::uint8_t {
    control,
    group_begin,
    group_end,
    overlay,
};
// No entry (an index of the kept draw order that names none).
inline constexpr std::uint32_t no_draw_entry = 0xffffffffU;
// The cold row of one entry of the window's kept draw order (the draw
// engine, D-2): fixed size, owning nothing, read only for an entry the
// scan draws (its hot row, DrawHot, at the same index, is what the scan
// tests). Owner: the surface root (frame_.draw_order), which builds the lists in
// prepare_frame. A control entry names the control by slot and holds where
// it is drawn (its local frame in the window, its visual bounds and
// outsets, its clip: the intersection of its ancestors' child viewports)
// and its own content effect's reach. A group's begin and end bracket the
// plane's entries of a control with a content effect: begin holds the
// group's window bounds, its reach and its end's index (other_end); end
// holds its begin's. An overlay entry draws the overlay of a control that
// paints one (Control::paints_overlay) after the control's descendants, in
// the overlay's plane, with the control's frame, visual bounds and clip;
// the control's entry holds the overlay entry's index in the overlay
// plane's list (other_end), when one build placed both.
struct GUI_FORMS_API DrawEntry final {
    DrawEntryKind kind{DrawEntryKind::control};
    PaintPlane plane{PaintPlane::control};
    std::uint32_t slot_index{0xffffffffU};
    std::uint32_t generation{};
    std::uint32_t other_end{no_draw_entry};
    ScaleFrame frame{};
    Rect visual{};
    Rect clip{};
    Insets outsets{};
    double reach{};
    Rect group_bounds{};
};
// The hot row of one entry of the kept draw order (D-2b): what the draw's
// scan tests, in an array of its own beside the cold rows (DrawEntry, same
// index), 24 bytes. `left` to `bottom` is the entry's box in window
// coordinates, as float grown outward by one logical unit (empty: left
// +infinity, right -infinity): for a control entry the area anything in its
// subtree in this list can draw in (its visual bounds within its clip,
// united with its subtree entries' boxes); for a group's begin its owner's
// box grown by the group's reach; a group's end has an empty box. `skip`
// is the index the scan goes on at when its region misses the box: one past
// the entry's subtree (for a group's begin, past its end; for an end, the
// next entry).
struct GUI_FORMS_API DrawHot final {
    float left{};
    float top{};
    float right{};
    float bottom{};
    std::uint32_t skip{};
    DrawEntryKind kind{DrawEntryKind::control};
    std::array<std::uint8_t, 3> reserved{};
};
// The lists append_draw_entries writes, by plane: the cold and the hot rows
// (the root's lists, the overlays' list for every plane, or a rewrite's
// scratch). Borrowed for one build.
struct GUI_FORMS_API DrawListTargets final {
    std::array<std::vector<DrawEntry>*, paint_plane_count> cold{};
    std::array<std::vector<DrawHot>*, paint_plane_count> hot{};
};
// A run of the overlay list (detail::FrameState::overlay_draw_segments): one
// overlay's entries of one plane, [begin, end).
struct GUI_FORMS_API DrawSegment final {
    PaintPlane plane{PaintPlane::control};
    std::uint32_t begin{};
    std::uint32_t end{};
};
namespace tracker {
class SpecifiedParts;
} // namespace tracker
// Retained presenting, process-wide: on,
// every shown control's paint routines run in a specification pass before
// presenting and write its retained specification, and the presenter records
// from it; off, the routines run into an ordinary recording and paint_part
// paints at once (the immediate path). On unless GUI_FORMS_DIAGNOSTICS=immediate-presenting
// is set when the library's statics are made. The reference test holds the
// two to the same commands and pixels. Set it before any surface paints and
// leave it: sub-surfaces read it on their own threads.
GUI_FORMS_API void set_retained_presenting(bool retained) noexcept;
[[nodiscard]] GUI_FORMS_API bool retained_presenting() noexcept;
class ToolTipPresenter;
class ToolTipRoute;
class SubSurfaceToolTipRequester;
class AlertRoute;
class WindowAlerts;
class SubSurfaceAlertRequester;
class MessageBoxHelpRoute;
class InteractionState;
class TouchHoldRing;
// SurfaceRoot's named capabilities (src/core/surface_root/access/).
class SurfaceTreeAccess;
class StyleRows;
class SurfaceLifetimeAccess;
class SurfaceScheduleAccess;
class SurfaceRequestAccess;
class SurfaceForwardingAccess;
class SurfaceApplicationAccess;
class SurfaceHostAccess;
class SurfaceResourceAccess;
class SurfaceEngineAccess;
class SurfaceHandleAccess;
class SurfaceHelpAccess;
class SurfaceMouseRuleAccess;
class SurfaceAutomationAccess;
class SurfaceFrameAccess;

// The WinForms mouse events whose raising offers the window's rules first
// (SurfaceRoot::offer_mouse_rules_): MouseDown and MouseUp from Control's
// base raisers (SurfaceMouseRuleAccess), the clicks from
// raise_mouse_events. The rules library
// maps them to its trigger kinds; events raised elsewhere as well (capture,
// hover, the context menu) reach the rules through their subscriptions.
enum class MouseRuleEvent : std::uint8_t {
    mouse_down = 0,
    mouse_up = 1,
    click = 2,
    mouse_click = 3,
    double_click = 4,
    mouse_double_click = 5,
};

} // namespace detail

namespace detail {
struct ApplicationWindowState;
GUI_FORMS_API void attach_application_window(SurfaceRoot& model, const std::shared_ptr<ApplicationWindowState>& state) noexcept;

// What a window offers the help requests no handler of its own took
// (Window::request_help): each HelpProvider of the window is one, offered in
// the order the providers were created. True when it handled the request.
class GUI_FORMS_API WindowHelpFallback {
public:
    virtual bool offer_window_help(HelpRequestEvent& request) = 0;

protected:
    ~WindowHelpFallback() {}
};

// Where a window forwards its keys and text while a lifted drop-down or
// picker's Popup window holds them (Window::forward_input_to_popup_window):
// the window's popup standby, which offers each event to the forwarded
// slot's model. True when that model handled it; false leaves the event to
// the window's own routes.
class GUI_FORMS_API PopupInputForward {
public:
    virtual bool forward_key(const KeyEvent& event) = 0;
    virtual bool forward_text(const TextInputEvent& event) = 0;

protected:
    // An interface: implementers are not copied or moved through it, and a
    // window holds one by pointer, never deleting it.
    PopupInputForward() = default;
    PopupInputForward(const PopupInputForward&) = delete;
    PopupInputForward& operator=(const PopupInputForward&) = delete;
    PopupInputForward(PopupInputForward&&) = delete;
    PopupInputForward& operator=(PopupInputForward&&) = delete;
    ~PopupInputForward() = default;
};
}

class GUI_FORMS_API OverlayToken final : public LibraryAllocated {
public:
    OverlayToken() = default;
    ~OverlayToken() { disconnect(); }
    OverlayToken(OverlayToken&& other) noexcept
        : attachment_(std::move(other.attachment_)) {}
    OverlayToken& operator=(OverlayToken&& other) noexcept {
        if (this != &other) {
            disconnect();
            attachment_ = std::move(other.attachment_);
        }
        return *this;
    }
    OverlayToken(const OverlayToken&) = delete;
    OverlayToken& operator=(const OverlayToken&) = delete;

    void disconnect() noexcept;
    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] Event<>* closed_event() noexcept;

private:
    friend class Window;
    friend class SurfaceRoot;
    explicit OverlayToken(std::shared_ptr<detail::OverlayAttachment> attachment)
        : attachment_(std::move(attachment)) {}
    std::shared_ptr<detail::OverlayAttachment> attachment_;
};

struct GUI_FORMS_API KeyGesture final {
    std::uint32_t physical_key{};
    Modifier modifiers{Modifier::none};
    friend constexpr bool operator==(const KeyGesture& left,
                                     const KeyGesture& right) noexcept {
        return left.physical_key == right.physical_key &&
               left.modifiers == right.modifiers;
    }
    friend constexpr std::strong_ordering operator<=>(
        const KeyGesture& left, const KeyGesture& right) noexcept {
        const std::strong_ordering key_order =
            left.physical_key <=> right.physical_key;
        return key_order != 0
            ? key_order : left.modifiers <=> right.modifiers;
    }
};

struct GUI_FORMS_API AcceleratorOptions final {
    // Application navigation gestures such as Alt+Left may preempt ordinary
    // editor word-navigation. Active overlay/focus scopes always retain first
    // refusal so menus and modal editors remain contained.
    bool before_focused_route{};
};

inline constexpr std::size_t maximum_deferred_inputs = 1024U;

// Renderer-neutral lease-time input diagnostics. Pointer moves may compact,
// but critical input is either retained in order or counted as capacity
// rejected; no event silently enters application code while paint is active.
struct GUI_FORMS_API DeferredInputSnapshot final {
    std::size_t pending{};
    std::size_t capacity{maximum_deferred_inputs};
    std::uint64_t deferred{};
    std::uint64_t delivered{};
    std::uint64_t coalesced_moves{};
    std::uint64_t coalesced_drag_overs{};
    std::uint64_t rejected_capacity{};
    std::uint64_t abandoned{};
    std::uint64_t faults{};
    std::uint64_t drains{};
    bool drain_queued{};
    bool draining{};
};

class GUI_FORMS_API AcceleratorToken final {
public:
    AcceleratorToken() = default;
    ~AcceleratorToken() { disconnect(); }
    AcceleratorToken(AcceleratorToken&& other) noexcept
        : attachment_(std::move(other.attachment_)) {}
    AcceleratorToken& operator=(AcceleratorToken&& other) noexcept {
        if (this != &other) {
            disconnect();
            attachment_ = std::move(other.attachment_);
        }
        return *this;
    }
    AcceleratorToken(const AcceleratorToken&) = delete;
    AcceleratorToken& operator=(const AcceleratorToken&) = delete;

    void disconnect() noexcept;
    [[nodiscard]] bool connected() const noexcept;

private:
    friend class Window;
    friend class SurfaceRoot;
    explicit AcceleratorToken(
        std::shared_ptr<detail::AcceleratorAttachment> attachment)
        : attachment_(std::move(attachment)) {}
    std::shared_ptr<detail::AcceleratorAttachment> attachment_;
};

struct GUI_FORMS_API PointerCaptureChange final {
    bool captured{};
    RuntimeId control_id{};
    std::string stable_id;
    std::uint64_t pointer_id{};
};

// Focus moved from one control to another (or to or from none) through
// request_focus. `previous_id` and `current_id` are zero for none;
// `stable_id` is the newly focused control's, or empty.
struct GUI_FORMS_API FocusedControlChange final {
    RuntimeId previous_id{};
    RuntimeId current_id{};
    std::string stable_id;
};

// Focus was taken from a control that was disabled, hidden, detached,
// made unfocusable or began initialization, and moves on at the settle
// that follows (SurfaceRoot::focus_successor_proposed). `removed_id` and
// `removed_stable_id` name the control focus left, which may be gone by
// then. `proposed` is the next focusable control in tab order within the
// active focus scope, or the previous one when none follows; null when
// the scope has neither, and focus stays with the window. `successor`
// starts as `proposed`; a handler may set another live, focusable control
// in the same scope. A choice that is not one is ignored and `proposed`
// taken instead.
struct GUI_FORMS_API FocusSuccession final {
    RuntimeId removed_id{};
    std::string removed_stable_id;
    Control::Ptr proposed;
    Control::Ptr successor;
};

struct GUI_FORMS_API ControlAvailabilityChange final {
    RuntimeId control_id{};
    std::string stable_id;
    bool effectively_visible{};
    bool effectively_enabled{};
};

struct GUI_FORMS_API OverlayOptions final {
    // Interactive menus and editors require an enabled owner. Passive
    // providers such as ToolTip may opt out while still requiring a live,
    // attached, effectively visible owner.
    bool require_enabled_owner{true};
    // Whether the overlay is a transient popup (a menu, drop-down, picker,
    // flyout, tool tip or toast) placed against its anchor at the text
    // metrics it opened with. A text scale or text class change dismisses
    // a transient overlay opened under other metrics, since its anchor,
    // rows and screen-edge placement move; it opens again at the new ones.
    // False, the default: a dialog, a modal layer, a page-sized overlay or
    // any overlay a program opens without saying otherwise is never closed
    // by a text-scale change; it is measured and laid out again, as a
    // Windows Forms dialog is, and the user's work in it stays.
    bool transient{false};
};

struct GUI_FORMS_API FocusScopeId final {
    std::uint64_t value{};
    [[nodiscard]] explicit constexpr operator bool() const noexcept {
        return value != 0;
    }
    friend constexpr bool operator==(const FocusScopeId& left,
                                     const FocusScopeId& right) noexcept {
        return left.value == right.value;
    }
    friend constexpr std::strong_ordering operator<=>(
        const FocusScopeId& left, const FocusScopeId& right) noexcept {
        return left.value <=> right.value;
    }
};

inline constexpr std::size_t maximum_focus_scope_depth = 32U;

struct GUI_FORMS_API FocusScopeOptions final {
    // Contained scopes reject attempts to move keyboard focus outside their
    // retained subtree while the scope is active.
    bool contain_focus{true};
    // Closing a scope restores the focus that was active when it opened.
    bool restore_focus{true};
    // If the previous focus is outside the scope, focus the first eligible
    // descendant in stable retained-tree order.
    bool focus_first{true};
};

enum class FocusScopeCloseReason : std::uint8_t {
    explicit_close,
    owner_unavailable,
};

struct GUI_FORMS_API FocusScopeChange final {
    FocusScopeId scope{};
    RuntimeId root_id{};
    std::string stable_id;
    std::size_t depth{};
    FocusScopeCloseReason close_reason{FocusScopeCloseReason::explicit_close};
    bool opened{};
    bool restored_focus{};
};

struct GUI_FORMS_API ValidationSnapshot final {
    std::uint64_t attempts{};
    std::uint64_t succeeded{};
    std::uint64_t cancelled{};
    std::uint64_t focus_moves_blocked{};
    std::uint64_t reentrant_requests_rejected{};
    std::uint64_t bulk_controls_visited{};
    bool validating{};
};

struct GUI_FORMS_API DialogKeySnapshot final {
    std::uint64_t mnemonic_attempts{};
    std::uint64_t mnemonics_handled{};
    std::uint64_t accept_attempts{};
    std::uint64_t accept_handled{};
    std::uint64_t cancel_attempts{};
    std::uint64_t cancel_handled{};
    std::uint64_t command_rejections{};
    std::uint64_t mnemonic_candidates{};
    std::uint64_t mnemonic_collisions{};
    std::uint64_t mnemonic_cycles{};
};

// A control subtree's picture (Window::snapshot_control): the registered
// image, the logical size it covers and its pixels per logical unit.
// Why a lookup by stable ID found no control.
enum class ControlLookupError : std::uint8_t {
    none,
    // The ID is empty: unnamed controls share it, so it names none.
    empty_id,
    // No control attached to the window has the ID.
    not_found,
};

// What one window overrides of what it would otherwise read from its
// owner (APP_WINDOW_RULES_DESIGN K.1): its application, or for a popup or
// floating window the window that opened it, which shares its table. A
// window with no override stores none: SurfaceRoot holds a null pointer
// until the first, which allocates this record; clearing the last releases
// it. A read is one branch: the field when set, else the owner's.
struct GUI_FORMS_API WindowOverrides final : public LibraryAllocated {
    // Presentation fields that win over the window's own settings.
    PresentationOverrides presentation{};
    // A theme for this window alone (immutable, shared by reference); null
    // shows its resources' theme.
    std::shared_ptr<const Theme> theme{};
    // The window's own keyboard-command table, or one it was given to share
    // (set_key_bindings); null reads the owner's.
    std::shared_ptr<KeyBindings> key_bindings{};

    // Whether nothing is overridden.
    [[nodiscard]] bool empty() const noexcept {
        const bool none = presentation.empty() && !theme && !key_bindings;
        return none;
    }
};

// What became of a primary press in the window's route (diagnostics, the
// press trace: SurfaceRoot::last_press_trace).
enum class PressOutcome : std::uint8_t {
    // No primary press has been routed yet.
    none,
    // The point hit no control.
    no_target,
    // A control on the route took the press in its preview phase
    // (on_pointer_preview set handled); `handled_by` names it.
    preview_handled,
    // The target is focusable and refused focus (validation or the active
    // focus scope): the press stops there, and the target sees nothing.
    focus_refused,
    // The target's mouse down was raised.
    delivered,
};

// The last primary press: where it landed and how the route treated it.
// Strings are copied, so the record outlives the controls it names. A
// control without a stable ID is named by its anatomy's control ID alone.
struct GUI_FORMS_API PressTrace final {
    // Primary presses routed by this window so far.
    std::uint64_t presses{};
    // The hit (or captured) control the press was routed to; empty for
    // no_target.
    std::string target_stable_id{};
    std::string target_control_id{};
    // The control whose preview handler took the press (preview_handled).
    std::string handled_by{};
    // The press's window position.
    Point position{};
    PressOutcome outcome{PressOutcome::none};
};

// What SurfaceRoot::control found: the one control with the ID, or why
// there is none (then `control` is null).
struct GUI_FORMS_API ControlLookup final {
    ControlLookupError error{ControlLookupError::none};
    Control::Ptr control{};

    [[nodiscard]] explicit operator bool() const noexcept {
        const bool found = error == ControlLookupError::none;
        return found;
    }
};

struct GUI_FORMS_API ControlSnapshot final {
    ImageId image{};
    Size logical_size{};
    double scale{};
    std::uint32_t pixel_width{};
    std::uint32_t pixel_height{};
};

// What the frame's engines did when the frame was last prepared
// (SurfaceRoot::frame_engine_counts; structure refactor E-5): the controls
// the describe engine visited (each owing a description: described,
// deferred or gone), the controls it described (their routines run), and
// the controls presented again from their specifications. Each prepare_frame
// that runs starts them again, so they are read after take_damage and
// before paint (which prepares the frame again).
struct GUI_FORMS_API FrameEngineCounts final {
    std::uint64_t visited{};
    std::uint64_t described{};
    std::uint64_t presented{};
};

// What the last completed paint pass drew (SurfaceRoot::frame_draw_counts;
// the draw engine's measurement, D-0): the controls the draw walk scanned,
// the chunks it replayed, the commands issued to the host painter, and
// the state calls among them (save, restore, translate and the clips).
// Written by the paint pass that completes, and by a capture at the
// window's own scale (gathered from the plan as a frame is); read by the
// cost benchmarks and the app gates.
struct GUI_FORMS_API FrameDrawCounts final {
    std::uint64_t controls_scanned{};
    std::uint64_t chunks_replayed{};
    std::uint64_t commands{};
    std::uint64_t state_calls{};
    // Whether the frame took the transaction (recorded, then replayed:
    // SurfaceRoot::frame_takes_transaction) rather than handing its batch
    // to the host painter.
    bool through_transaction{};
    // The kept draw order's entries rewritten in place since the paint
    // pass before (D-2b): a scroll or a move rewrites its subtree's range,
    // not the window's lists.
    std::uint64_t entries_rewritten{};
    // The frame batch (D-3): its items and their bytes (items times the
    // item's fixed size).
    std::uint64_t items{};
    std::uint64_t batch_bytes{};
    // The window's plan, Gather and Generate (drawing plan, sub-plans 2, 5,
    // 10 and 12). `through_plan`: the root's planes were gathered from the
    // plan (every frame at the window's own scale); a frame that takes the
    // transaction keeps today's walk and counts none of what follows.
    bool through_plan{};
    // The items Gather handed to Generate, by kind (the index is the
    // private PaintItemKind's value: fill 0, pixels 1, coverage 2, shape 3,
    // gradient 4, shadow 5, glyphs 6, the four scope kinds 7 to 10, live
    // 12). Index 11, the removed legacy kind, and 13 to 15 stay zero.
    std::array<std::uint64_t, 16> items_by_kind{};
    // The plan's items over every plane, and those placed again since the
    // pass before (a picture recorded again, a subtree moved, a build).
    std::uint64_t plan_items{};
    std::uint64_t plan_items_placed{};
    // The items Gather read from the plan's grid (a hover reads only the
    // cells under its region), and those it handed on.
    std::uint64_t gather_touched{};
    std::uint64_t gathered_items{};
    // Runs Generate drew (consecutive items of one kind and level).
    std::uint64_t runs{};
    // Always zero (LEGACY_INVENTORY R1 removed the legacy kind, its
    // command ranges and the whole pictures a frame replayed); kept so the
    // public layout does not change: the legacy items and their commands,
    // and the whole pictures and their commands.
    std::uint64_t legacy_items{};
    std::uint64_t legacy_commands{};
    std::uint64_t whole_items{};
    std::uint64_t whole_commands{};
    // Recorded calls the recorder left out of the lists of the pictures in
    // the window's plan, with no item, because the painter draws nothing
    // for them (refused input: an invalid path, too few points, an empty
    // batch, an invalid pattern or style; a transform group whose map is
    // not valid; a call with no kind). Counted
    // once per picture as placed, over every plane; nothing is drawn for
    // them, by the list or by replay.
    std::uint64_t dropped_calls{};
    // Items Gather met under the region and did not hand on because a later
    // item covers them, and their area in device pixels.
    std::uint64_t hidden_items{};
    double hidden_area{};
    // One more than the highest level among the items handed on.
    std::uint64_t levels{};
    // Runs Generate sent to worker threads, and items it could not draw.
    std::uint64_t runs_to_workers{};
    std::uint64_t dropped_items{};
    // The routes (FrameGenerateCounts), counted on every frame, one that
    // takes the transaction too: items the raster's kernels drew,
    // items drawn by replaying the recorded call they came from and those
    // replays' commands, and window-chunk commands replayed as recorded.
    std::uint64_t kernel_items{};
    std::uint64_t by_call_items{};
    std::uint64_t by_call_commands{};
    std::uint64_t window_chunk_commands{};
    // The chunks prepared for this frame before its draw (K-2,
    // Painter::prepare_commands: a chunk recorded again or placed at a new
    // scale or subpixel phase), and the time that took.
    std::uint64_t chunks_prepared{};
    std::uint64_t prepare_nanoseconds{};
};

// What Window::capture_window draws (owner request 2026-11-09, the product
// ports: screenshots and tests).
struct GUI_FORMS_API WindowCaptureOptions final {
    // The automation's in-use sign (the band, the AI-mode veil): off by
    // default, so a capture shows the program as the user sees it without a
    // model (MCP round 2); on draws it as the screen shows it.
    bool include_model_sign{};
    // The window's in-surface overlays (menus, drop-downs, tooltips and
    // other overlays opened in it), composited over its content as
    // presented. Off, the capture shows the content beneath them. Windows
    // of their own (an owned window, a splash) are captured through their
    // own Window.
    bool include_overlays{true};
    // Device pixels per logical unit; 0 takes the window's own scale.
    double scale{};
};

// What Window::capture_control draws (owner request 2026-11-11, the theme
// palette): one control and its descendants as the window lays them out.
struct GUI_FORMS_API ControlCaptureOptions final {
    // The automation's AI-mode veil over the subtree, as
    // WindowCaptureOptions::include_model_sign: off by default.
    bool include_model_sign{};
    // Device pixels per logical unit; 0 takes the window's own scale.
    double scale{};
    // Logical units added around the control's bounds on every side, for
    // what it draws outside them (focus and default rings, shadows); the
    // area is clipped to the window. Negative or not finite is refused.
    double margin{};
    // The window's backplane (the theme's window material) under the
    // control, as capture_window draws it, so the picture is what the
    // window shows there; off, what the subtree does not paint stays
    // transparent, as snapshot_control leaves it.
    bool include_backplane{true};
    // The in-surface overlays owned by the control or a descendant (an
    // ErrorProvider's icons, an open drop-down or tooltip), composited over
    // the subtree within the area, as capture_window composites every
    // overlay. Off, only the subtree is drawn.
    bool include_overlays{true};
};

// A window's picture (Window::capture_window): its logical size, the scale
// it was drawn at and its pixels, `pixel_height` rows of `pixel_width`
// premultiplied BGRA pixels, tightly packed (pixel_width * 4 bytes a row).
// The capture owns its pixels.
struct GUI_FORMS_API WindowCapture final {
    Size logical_size{};
    double scale{};
    std::uint32_t pixel_width{};
    std::uint32_t pixel_height{};
    std::vector<std::byte> bgra{};
};

// `capture` encoded as a PNG with its alpha (premultiplied pixels made
// straight), into `png`, replacing its contents; false, leaving it empty,
// for a capture without pixels or whose pixels are fewer than its size
// needs. The PNG declares the capture's scale as its density (72 x scale
// pixels an inch, a pHYs chunk), so it opens at its real size: a 2x
// capture shows one image pixel to one device pixel.
[[nodiscard]] GUI_FORMS_API bool encode_window_capture_png(const WindowCapture& capture, std::vector<std::byte>& png);

// The root of one retained control tree and the thread that owns it (the
// threaded sub-surfaces design, stage S1): the segment, the dirty
// structure, update scopes and flushes, layout, paint, focus, input
// routing, the motion clock, the dispatcher queue its thread drains, and
// the counters its work reports into. A Window is a SurfaceRoot with a
// native host (the host cluster: cursor, presentation declaration,
// live-surface composition, host key-map seeding, resize and scale); a
// sub-surface is one whose output is a LiveSurface. The root is
// bound to the thread that constructs it and never changes thread.
// A weak handle on a Window, for a holder that keeps it across callbacks
// (borrow sanitizer study, section 2.5: retention is not a borrow). Built on
// the root's lifetime record (detail::WindowLifetime), which the Window
// clears in its destructor and releases with itself, so a holder never reads
// a freed window. Made by SurfaceRoot::window_ref(); UI thread only.
class GUI_FORMS_API WindowRef final {
public:
    WindowRef() noexcept : lifetime_() {}
    explicit WindowRef(std::weak_ptr<detail::WindowLifetime> lifetime) noexcept : lifetime_(std::move(lifetime)) {}

    // The window while it lives, else null. A borrow for the current call:
    // read it again after any callback rather than keeping the pointer.
    [[nodiscard]] Window* get() const noexcept;
    // Forgets the window.
    void reset() noexcept { lifetime_.reset(); }

private:
    std::weak_ptr<detail::WindowLifetime> lifetime_;
};

// How deep overlays may nest: an overlay whose owner sits inside another
// overlay is one level deeper (a submenu's menu, a tooltip or drop-down
// opened inside a popup). Sized for a full menu chain (maximum_menu_depth)
// with room for the popups opened from its items. open_overlay refuses an
// owner already this deep, so closing an overlay, which closes the overlays
// owned inside it, recurses at most this many levels (STXC E1).
inline constexpr std::size_t maximum_overlay_depth = 16U;

namespace detail {

// A paint pass's checkpoint: a control whose chunk the pass replaced and
// its chunk from before (SurfaceRoot::abandon_paint restores them).
struct GUI_FORMS_API PaintControlCheckpoint final {
    Control::Ptr control;
    std::shared_ptr<const detail::DisplayChunk> chunk;
};
using PaintControlCheckpointList = std::vector<PaintControlCheckpoint>;

// A surface root's frame cycle (scattered reads, ordered writes): the
// paint phase, whether a host frame is open, and the revisions a frame
// moves through, as one state whose only mutators are the named
// transitions below; everything else reads. Write, record, settle,
// present: a change touches the content revision (touch_paint), a frame
// opens (open_frame) and its pass renders a revision (begin_paint,
// rendered), and a receipt presents it (presented). Between transitions:
//   - presented_revision <= rendered_revision <= content_revision: a pass
//     renders at most the content it began with (lease_revision), and a
//     receipt is accepted only for a rendered revision (notify_presented);
//   - a routine's touch while the engines describe is owed to the next
//     frame: the touch revision is present only from that touch until the
//     next frame advances (advance_frame), and a pass begun meanwhile
//     renders the revision before it (lease_revision);
//   - presenting lies inside a pass or a capture (detail::PaintPhase and
//     its helpers fail fast otherwise);
//   - damage handed to the host (damage_handed_out) is presented by that
//     paint's receipt: until a pass renders, the unchanged revision is not
//     presented (may_present_unchanged).
// The generation floor is the display generation when the open frame
// began (never above the current one); it is kept after the frame closes
// (a capture between frames reads the last frame's).
class GUI_FORMS_API FrameCycle final {
public:
    // ---- reads ----
    [[nodiscard]] PaintPhase phase() const noexcept { return phase_; }
    [[nodiscard]] bool in_paint() const noexcept { return paint_phase_in_paint(phase_); }
    [[nodiscard]] bool frame_open() const noexcept { return frame_open_; }
    [[nodiscard]] std::uint64_t generation_floor() const noexcept { return generation_floor_; }
    // The display generation: each chunk recorded for the retained tree
    // takes the next one (next_display_generation); window pieces and
    // transient chunks are recorded at the current one.
    [[nodiscard]] std::uint64_t display_generation() const noexcept { return display_generation_; }
    [[nodiscard]] std::uint64_t content_revision() const noexcept { return content_revision_; }
    [[nodiscard]] std::uint64_t rendered_revision() const noexcept { return rendered_revision_; }
    [[nodiscard]] std::uint64_t presented_revision() const noexcept { return presented_revision_; }
    [[nodiscard]] bool damage_awaiting_paint() const noexcept { return damage_awaiting_paint_; }
    // Content changed while a pass rendered (or a pass was deferred or
    // abandoned): the next pass is owed.
    [[nodiscard]] bool dirty_after_render() const noexcept { return dirty_after_render_; }
    [[nodiscard]] bool routine_touched() const noexcept { return routine_touch_.has_value(); }
    // The revision a pass begun now renders: the one before a routine's
    // touch in this frame's describe, else the content revision.
    [[nodiscard]] std::uint64_t lease_revision() const noexcept {
        return routine_touch_.has_value() ? *routine_touch_ : content_revision_;
    }
    // Whether content moved since the pass that renders `lease` began.
    [[nodiscard]] bool changed_since(const std::uint64_t lease) const noexcept {
        return dirty_after_render_ || content_revision_ != lease;
    }
    // Whether an unchanged revision may be presented without a paint: no
    // damage handed out unpainted, no pass running, content past the
    // rendered revision and that one presented (present_unchanged_revision
    // also asks that no paint be pending).
    [[nodiscard]] bool may_present_unchanged() const noexcept {
        return !damage_awaiting_paint_ && !in_paint() && content_revision_ != rendered_revision_ &&
            rendered_revision_ == presented_revision_;
    }

    // ---- transitions ----
    // Paint was touched (touch_paint): a new content revision; while the
    // engines describe (`describing`) and no pass runs, the first touch
    // keeps the revision before it; in a pass, the pass ends dirty.
    void touch_paint(const bool describing) noexcept {
        if (describing && !in_paint() && !routine_touch_.has_value()) {
            routine_touch_ = content_revision_;
        }
        ++content_revision_;
        if (in_paint()) {
            dirty_after_render_ = true;
        }
    }
    // A new frame's bits advance: a routine's touch in the last describe is
    // this frame's work.
    void advance_frame() noexcept { routine_touch_.reset(); }
    // A host frame opens unless one is open, at the current display
    // generation (its floor).
    void open_frame() noexcept {
        if (!frame_open_) {
            generation_floor_ = display_generation_;
        }
        frame_open_ = true;
    }
    // A retained chunk is recorded: the generation it takes.
    [[nodiscard]] std::uint64_t next_display_generation() noexcept { return ++display_generation_; }
    // An abandoned pass's chunks came back: the generation returns to
    // `before`, the one the pass began at.
    void restore_display_generation(const std::uint64_t before) noexcept { display_generation_ = before; }
    // The damage of the open frame went to the host to paint.
    void damage_handed_out() noexcept { damage_awaiting_paint_ = true; }
    // A pass asked for while routines run: deferred, owed.
    void defer_paint() noexcept { dirty_after_render_ = true; }
    // The window's pass begins (not reentrant: fails fast inside another);
    // it starts dirty when a routine's touch is owed to the next frame.
    void begin_paint() noexcept {
        phase_ = paint_phase_begun(phase_, PaintPhase::painting);
        dirty_after_render_ = routine_touch_.has_value();
    }
    // A capture's lease begins and ends.
    void begin_capture() noexcept { phase_ = paint_phase_begun(phase_, PaintPhase::capturing); }
    void end_capture() noexcept { phase_ = PaintPhase::idle; }
    // The handover: presenting begins inside the pass or capture, and ends
    // with it (or on any other exit).
    void begin_presenting() noexcept { phase_ = paint_phase_presented(phase_); }
    void end_presenting() noexcept { phase_ = paint_phase_unpresented(phase_); }
    // The completed pass ends, and the frame with it.
    void end_paint() noexcept {
        phase_ = PaintPhase::idle;
        frame_open_ = false;
    }
    // The completed pass rendered `lease` (its lease_revision); the damage
    // handed out is painted.
    void rendered(const std::uint64_t lease) noexcept {
        rendered_revision_ = lease;
        damage_awaiting_paint_ = false;
    }
    // The pass was abandoned: it ends, and what it painted is owed again.
    void abandon_paint() noexcept {
        dirty_after_render_ = true;
        phase_ = PaintPhase::idle;
    }
    // A receipt of `revision` was accepted (notify_presented checks it).
    void presented(const std::uint64_t revision) noexcept { presented_revision_ = revision; }
    // Nothing a paint can reach changed: the content revision counts as
    // rendered and presented (after may_present_unchanged).
    void present_unchanged() noexcept {
        rendered_revision_ = content_revision_;
        presented_revision_ = content_revision_;
    }

private:
    PaintPhase phase_{PaintPhase::idle};
    bool frame_open_{};
    std::uint64_t generation_floor_{};
    std::uint64_t display_generation_{};
    std::uint64_t content_revision_{1U};
    std::uint64_t rendered_revision_{};
    std::uint64_t presented_revision_{};
    bool damage_awaiting_paint_{};
    bool dirty_after_render_{};
    std::optional<std::uint64_t> routine_touch_{};
};

// What the current paint pass's frame batches counted, for its
// FrameDrawCounts: written only through the operations below, by the
// batch (begin_batch, the preparation and the state calls), the plan's
// gather (Gather) and the draw (reused, rewritten); the pass reads them
// into its counts and takes the ones that run across batches.
class GUI_FORMS_API FramePassCounts final {
public:
    // ---- reads ----
    [[nodiscard]] const FrameGenerateCounts& generated() const noexcept { return generated_; }
    [[nodiscard]] const std::array<std::uint64_t, 16>& kinds() const noexcept { return kinds_; }
    [[nodiscard]] std::uint64_t plan_placed() const noexcept { return plan_placed_; }
    [[nodiscard]] std::uint64_t gather_touched() const noexcept { return gather_touched_; }
    [[nodiscard]] std::uint64_t gathered() const noexcept { return gathered_; }
    [[nodiscard]] std::uint64_t hidden() const noexcept { return hidden_; }
    [[nodiscard]] double hidden_area() const noexcept { return hidden_area_; }
    [[nodiscard]] std::uint64_t levels() const noexcept { return levels_; }
    [[nodiscard]] bool planned() const noexcept { return planned_; }
    [[nodiscard]] std::uint64_t chunks_prepared() const noexcept { return chunks_prepared_; }
    [[nodiscard]] std::uint64_t prepare_nanoseconds() const noexcept { return prepare_nanoseconds_; }
    [[nodiscard]] std::uint64_t state_calls() const noexcept { return state_calls_; }
    [[nodiscard]] std::uint64_t entries_rewritten() const noexcept { return entries_rewritten_; }

    // ---- operations ----
    // A frame batch begins: Gather's and Generate's counts start again.
    void begin_batch() noexcept {
        generated_ = FrameGenerateCounts{};
        kinds_.fill(0U);
        gather_touched_ = 0U;
        gathered_ = 0U;
        hidden_ = 0U;
        hidden_area_ = 0.0;
        levels_ = 0U;
        planned_ = false;
    }
    // Generate's counts, lent to the painter's draw_frame for one call.
    [[nodiscard]] FrameGenerateCounts* lend_generated() noexcept { return &generated_; }
    // The pass draws through the window's plan.
    void drew_through_plan() noexcept { planned_ = true; }
    // The plan placed `count` items (its lists' settle).
    void placed(const std::uint64_t count) noexcept { plan_placed_ += count; }
    // Gather's walk: what it touched and hid.
    void gather_walked(const std::uint64_t touched, const std::uint64_t hidden, const double hidden_area) noexcept {
        gather_touched_ += touched;
        hidden_ += hidden;
        hidden_area_ += hidden_area;
    }
    // Gather took an item of `kind` (an index below 16) at `level`.
    void gathered_item(const std::size_t kind, const std::uint64_t level) noexcept {
        ++kinds_[kind];
        ++gathered_;
        levels_ = std::max<std::uint64_t>(levels_, level + 1U);
    }
    // A chunk was prepared, and the time the preparation took.
    void chunk_prepared() noexcept { ++chunks_prepared_; }
    void prepared_for(const std::uint64_t nanoseconds) noexcept { prepare_nanoseconds_ += nanoseconds; }
    // The draw's state calls (saves, translations, clips and restores).
    void state_called(const std::uint64_t calls) noexcept { state_calls_ += calls; }
    void begin_state_calls() noexcept { state_calls_ = 0U; }
    // A chunk drawn that no engine recorded in this frame.
    void chunk_reused() noexcept { ++chunks_reused_; }
    // A rewrite wrote `count` draw entries.
    void entries_written(const std::uint64_t count) noexcept { entries_rewritten_ += count; }
    // The pass took its counts: the preparation's, and the plan's placed.
    void take_preparation() noexcept {
        chunks_prepared_ = 0U;
        prepare_nanoseconds_ = 0U;
    }
    void take_placed() noexcept { plan_placed_ = 0U; }
    [[nodiscard]] std::uint64_t take_reused() noexcept { return std::exchange(chunks_reused_, 0U); }
    [[nodiscard]] std::uint64_t take_rewritten() noexcept { return std::exchange(entries_rewritten_, 0U); }

private:
    FrameGenerateCounts generated_{};
    std::array<std::uint64_t, 16> kinds_{};
    std::uint64_t plan_placed_{};
    std::uint64_t gather_touched_{};
    std::uint64_t gathered_{};
    std::uint64_t hidden_{};
    double hidden_area_{};
    std::uint64_t levels_{};
    bool planned_{};
    std::uint64_t chunks_prepared_{};
    std::uint64_t prepare_nanoseconds_{};
    std::uint64_t state_calls_{};
    std::uint64_t chunks_reused_{};
    std::uint64_t entries_rewritten_{};
};

// The painter the chunks were last prepared with and its preparation
// epoch (DisplayChunk::prepared_for): a new epoch for another painter, and
// for each capture's framebuffer painter (a new one may sit where the last
// one was freed). Epochs count up across windows from 1.
class GUI_FORMS_API PreparationEpoch final {
public:
    [[nodiscard]] std::uint64_t epoch() const noexcept { return epoch_; }
    // Whether chunks prepared before are stale for `painter`.
    [[nodiscard]] bool stale_for(const Painter& painter) const noexcept {
        return &painter != painter_ || capture_made_;
    }
    // A capture made its framebuffer: its painter is new.
    void capture_framebuffer_made() noexcept { capture_made_ = true; }
    // The host set another painter (Window::set_framebuffer_painter): new
    // too, wherever it was allocated.
    void painter_replaced() noexcept { capture_made_ = true; }
    // Preparation begins with `painter` at `epoch` (next_preparation_epoch).
    void begin(const Painter& painter, const std::uint64_t epoch) noexcept {
        painter_ = &painter;
        epoch_ = epoch;
        capture_made_ = false;
    }

private:
    const Painter* painter_{};
    std::uint64_t epoch_{};
    bool capture_made_{};
};

// Whether the kept draw order is current (D-2): current, stale in one
// subtree (a geometry change: rewritten in place from its nearest common
// ancestor), or stale whole (a structural change: rebuilt). A subtree has
// its slot only in that state; whole subsumes subtree.
class GUI_FORMS_API DrawOrderValidity final {
public:
    [[nodiscard]] bool current() const noexcept { return state_ == State::current; }
    [[nodiscard]] bool whole_stale() const noexcept { return state_ == State::whole_stale; }
    [[nodiscard]] bool subtree_stale() const noexcept { return state_ == State::subtree_stale; }
    // The stale subtree's root slot (subtree_stale only).
    [[nodiscard]] tracker::Slot subtree_slot() const noexcept { return slot_; }

    // A structural change: rebuild whole.
    void mark_whole() noexcept { state_ = State::whole_stale; }
    // A geometry change under `slot` while current.
    void mark_subtree(const tracker::Slot slot) noexcept {
        state_ = State::subtree_stale;
        slot_ = slot;
    }
    // The stale subtree widens to `ancestor` (both changes under it).
    void widen_subtree(const tracker::Slot ancestor) noexcept { slot_ = ancestor; }
    // The subtree's rewrite ran: current when it rewrote, else stale whole.
    // A whole staleness raised meanwhile stays.
    void subtree_rewritten(const bool rewritten) noexcept {
        if (state_ == State::subtree_stale) {
            state_ = rewritten ? State::current : State::whole_stale;
        }
    }
    // Rebuilt whole.
    void rebuilt() noexcept { state_ = State::current; }

private:
    enum class State : std::uint8_t { current, subtree_stale, whole_stale };
    State state_{State::whole_stale};
    tracker::Slot slot_{};
};

// A surface root's paint and frame state (layer order, ruling C): the
// paint pass's leases and revisions, the kept draw order, the frame batch,
// the window's plan and what the last frame counted. The root holds one
// (SurfaceRoot::frame_) and is its owner; its own frame code and the frame
// sequence the presenting surfaces share (src/core/window/frame/
// frame_sequence.cpp, through SurfaceFrameAccess) read and write it, on
// the root's thread only.
struct GUI_FORMS_API FrameState final {
    // The rectangles a paint requested from inside a routine while the
    // engines described, owed to the next frame (advance_frame_bits drains
    // them into the plane damage). A batch list (audit H1's class): read
    // only by draining, never walked while it is pushed to.
    stxlib::detail::BatchList<Rect> next_frame_damage{};
    // The time take_damage spent preparing frames since the last paint
    // tick (prepare_frame_in_shadow_frame), added to that tick's measure
    // against the paint budget (paint_timed) and zeroed there.
    std::uint64_t prepared_nanoseconds{};
    // The frame cycle (FrameCycle): the paint phase, the open frame and
    // its generation floor, and the revisions. A host frame is open from
    // take_damage (advance_frame_bits) until the completed paint pass that
    // follows; a paint with no frame open begins its own.
    FrameCycle cycle{};
    // What the last completed paint pass drew (frame_draw_counts); written
    // at the end of paint_rectangles_in_frame.
    FrameDrawCounts frame_draw{};
    // The kept draw order (D-2): one list per plane for the root's tree,
    // one list for the overlays (overlay by overlay, plane by plane). Owner:
    // this root; rebuilt by refresh_draw_order when draw_order_stale, the
    // lists cleared and refilled (capacity kept).
    std::array<std::vector<detail::DrawEntry>, paint_plane_count> draw_order{};
    std::vector<detail::DrawEntry> overlay_draw_order{};
    // The hot rows of the same lists (D-2b), index for index.
    std::array<std::vector<detail::DrawHot>, paint_plane_count> draw_hot{};
    std::vector<detail::DrawHot> overlay_draw_hot{};
    // A rewrite's scratch lists, reused (rewrite_draw_subtree).
    std::array<std::vector<detail::DrawEntry>, paint_plane_count> draw_scratch_cold{};
    std::array<std::vector<detail::DrawHot>, paint_plane_count> draw_scratch_hot{};
    // Whether the draw order is current (DrawOrderValidity): rebuilt by
    // refresh_draw_order when stale whole, rewritten when one subtree's
    // geometry is stale (mark_draw_geometry_stale; its slot, checked by
    // generation).
    DrawOrderValidity draw_validity{};
    // What the pass's batches, gather and draw counted (FramePassCounts):
    // the entries the rewrites wrote since the last completed pass
    // (FrameDrawCounts::entries_rewritten), the chunks prepared and the
    // time, the state calls, the chunks reused, and Gather's and
    // Generate's counts.
    FramePassCounts pass{};
    // The painter the chunks were last prepared with, and its epoch.
    PreparationEpoch preparation{};
    // The host painter of the paint pass under way, which Gather asks
    // whether a live surface's newest frame covers
    // (live_surface_window_cover); null outside a pass's draw.
    Painter* frame_host_painter{};
    // The frame batch (D-3). Owner: this root, reused across frames and
    // cleared by begin_frame_batch. Index for index with frame_items: the
    // chunk each item draws, held until end_frame_batch so that the items'
    // borrowed pointers stay valid through the call (a capture's transient
    // chunks have no other holder). Beside them the group effects the
    // items name, the open groups' begin indices, and the first item not
    // yet executed.
    std::vector<FrameBatchItem> frame_items{};
    std::vector<std::shared_ptr<const detail::DisplayChunk>> frame_chunks{};
    std::vector<std::shared_ptr<const PaintGroupEffect>> frame_effects{};
    std::vector<std::uint32_t> frame_open_groups{};
    std::size_t frame_flushed{};
    // What the frame batch's executions replayed, and its high-water item
    // count, in the current pass (FrameDrawCounts::commands, items).
    std::uint64_t frame_batch_commands{};
    std::uint64_t frame_batch_items{};
    // The backplane's window chunks, one per painted rectangle recently
    // drawn, re-recorded only when the rectangle or the key changes (the
    // material, the client size, the recording scale, starting clear).
    struct GUI_FORMS_API BackplaneChunk final {
        Rect rectangle{};
        std::shared_ptr<const detail::DisplayChunk> chunk{};
    };
    std::vector<BackplaneChunk> backplane_chunks{};
    std::optional<SurfaceMaterial> backplane_chunk_material{};
    Size backplane_chunk_size{};
    double backplane_chunk_scale{};
    bool backplane_chunk_clear{};
    // The model veil's and the textured band's last recordings (the
    // fallbacks of veil_items_chunk and band_items_chunk), held only so the
    // next recording takes their material rasters again (inherit_caches);
    // released when the pieces are written as items.
    std::shared_ptr<const detail::DisplayChunk> veil_recorded{};
    std::shared_ptr<const detail::DisplayChunk> band_recorded{};
    // The overlay list's runs of one overlay in one plane, in drawing order.
    std::vector<detail::DrawSegment> overlay_draw_segments{};
    // By slot index: the list (a plane's, or paint_plane_count for the
    // overlays') and the index of the slot's control entry, or
    // no_draw_entry; written with the lists (collect_region reads a
    // control's frame from its entry).
    std::vector<std::uint8_t> draw_entry_list{};
    std::vector<std::uint32_t> draw_entry_index{};
    // The draw's scratch, reused across frames: per rectangle, its
    // first-covering plane, its start in that plane, and a plane's bounds
    // and starts.
    std::vector<std::size_t> draw_first_plane{};
    std::vector<std::uint32_t> draw_first_entry{};
    std::vector<Rect> draw_bounds{};
    std::vector<std::uint32_t> draw_starts{};
    // The engine's presenting recorder is in use (present_from_specification).
    bool presenting_recorder_open{};
    // The engines' indices taken from the segment, reused; and, for the
    // present engine, each taken slot's presentation kind.
    std::vector<std::uint32_t> engine_indices{};
    std::vector<detail::tracker::PresentRequest> engine_requests{};
    std::unique_ptr<detail::EngineRecorders, void (*)(detail::EngineRecorders*) noexcept> engine_recorders{
    nullptr, &detail::destroy_engine_recorders};
    // The window's plan (drawing plan, sub-plans 2 and 5), made at the first
    // frame that gathers from it, kept beside the draw order (its triggers
    // in note_frame_plan_range) and placed in refresh_frame_plan.
    std::unique_ptr<detail::FramePlan, void (*)(detail::FramePlan*) noexcept> frame_plan{
    nullptr, &detail::destroy_frame_plan};
    // What the engines did in the last prepare_frame, for the counters:
    // controls described (routines run), presented again, and visited by
    // the describe loop (described, deferred or skipped).
    std::uint64_t frame_described{};
    std::uint64_t frame_presented{};
    std::uint64_t frame_visited{};
    // The window's paint counters as the engines feed them (MetricsSnapshot
    // display_chunks_rebuilt, paint_invalidations_consumed,
    // display_chunks_reused): chunks the describe and present engines
    // recorded and the marks they consumed since the last completed paint
    // pass (the chunks that pass drew that no engine recorded in its frame
    // are pass.chunk_reused). Recorded by the paint pass and zeroed there.
    std::uint64_t engine_chunks_rebuilt{};
    std::uint64_t engine_invalidations_consumed{};
    // The paint pass is cycle.phase() (PaintPhase): idle, the window's pass
    // or a capture's lease, each before or after the handover. Presenting
    // (structure refactor stage C, 2.3) begins when settle_for_presenting
    // returns, in retained presenting at the surface's own scale, and ends
    // with the frame's (or the capture's) presenting. In it no control code
    // runs and no control memory is written; the pass also covers the
    // specification before it. A chunk of a later display generation than
    // cycle.generation_floor() was recorded in this frame (not reused by
    // its draw). ensure_layout does not lay out while presenting and counts
    // the read (layout_reads_while_presenting).
    std::uint64_t layout_reads_while_presenting{};
    // Zero, except while a capture at another scale than the window's
    // records (CapturePaintLease): paint_recursive then records every
    // control it reaches afresh at this scale into a chunk the capture alone
    // replays, so part rasters and text are drawn at the capture's scale,
    // and leaves the retained chunks, the paint dirt and the cache counts as
    // they were (exhibit gap E2; before, a capture replayed chunks recorded
    // at the window's scale).
    double transient_recording_scale{};
    // Paint-pass scratch, reused by every pass so that a frame allocates
    // nothing once they have grown to the window's size (paint_rectangles
    // is not reentrant: paint_phase guards both). paint_checkpoints holds,
    // only during a pass, each control whose chunk the pass replaced and its
    // chunk from before (audit C1; checkpointing_paint() while the pass
    // records them), and is cleared, keeping its capacity, when the
    // pass completes or is abandoned; painted_rectangles is the pass's
    // merged window-space rectangles.
    PaintControlCheckpointList paint_checkpoints{};
    // The controls the reference path recorded ahead in this pass
    // (record_ahead), sorted by address; cleared when the pass ends or is
    // abandoned.
    std::vector<const Control*> recorded_ahead{};
    std::vector<Rect> painted_rectangles{};
    bool inline_with_theme_reported{};
    std::uint64_t surface_epoch{1U};
    std::uint64_t paint_leases_started{};
    std::uint64_t paint_leases_completed{};
    std::uint64_t paint_leases_abandoned{};
    std::uint64_t reentrant_paint_requests_deferred{};
    std::uint64_t paint_wakes_queued{};
    std::uint64_t paint_wakes_coalesced{};
    std::uint64_t presentation_receipts_accepted{};
    std::uint64_t presentation_receipts_rejected{};
    // The resolution writing scope (settle-time resolutions): above zero
    // while a frame sequence runs on the root (paint, take_damage, a
    // capture). With the root's settle and layout flush (its settling and
    // laying_out frame phases) it is the only time the resolver keeps what
    // it resolves for the root's controls. A read outside both finds what
    // the settle wrote, or resolves fresh, keeps nothing, and is counted
    // (MetricsSnapshot::fresh_resolutions). Root thread only; nested scopes
    // add.
    std::uint32_t resolution_writing{};
};

} // namespace detail

// LibraryAllocated (allocation/library_memory): every window, and every
// class derived from it, takes its storage from GUI.Forms' allocator
// whoever creates it, and its delete releases it there. SegmentOwner
// (gui_forms/tracker/segment/segment.hpp) is how the root's segment names
// its owner; it is empty.
class GUI_FORMS_API SurfaceRoot : public LibraryAllocated, public detail::tracker::SegmentOwner,
                                  private detail::RecordingServices {
public:
    SurfaceRoot(const SurfaceRoot&) = delete;
    SurfaceRoot& operator=(const SurfaceRoot&) = delete;
    // Controls, the host and the segment hold the root's address.
    SurfaceRoot(SurfaceRoot&&) = delete;
    SurfaceRoot& operator=(SurfaceRoot&&) = delete;

    // Whether the calling thread is the root's own.
    [[nodiscard]] bool check_access() const noexcept;
    // std::logic_error naming `operation` off the root's thread.
    void verify_access(std::string_view operation = "window access");
    [[nodiscard]] bool invoke_required() const noexcept { return !check_access(); }
    // The Window this root is, borrowed (null for a root presented some
    // other way). In the sanitizer tree the copy reports a use after the
    // Window died; a table that holds a Window across callbacks keeps this.
    [[nodiscard]] BorrowedPointer<Window> presenting_window() const noexcept {
        return detail::lend_pointer(presenting_window_);
    }
    // A weak handle on the Window this root is (one that answers null for a
    // root presented some other way): what a holder keeps across callbacks.
    [[nodiscard]] WindowRef window_ref() const;

    // Posts `callback` to run on the root's thread at its next dispatcher
    // turn (drain_posted_work). The owned overload cancels the work when
    // `owner` is disposed or has left this root before it runs; a null
    // owner is std::invalid_argument.
    [[nodiscard]] DispatchOperation begin_invoke(std::function<void()> callback);
    [[nodiscard]] DispatchOperation begin_invoke(
        const Control::Ptr& owner, std::function<void()> callback);
    // Synchronous Invoke never starts a nested message pump. Calls on the
    // root's thread run inline; other threads' calls require an installed
    // wake handler (set_dispatch_wake_handler) and wait for the turn.
    void invoke(std::function<void()> callback);
    void invoke(const Control::Ptr& owner, std::function<void()> callback);
    // A handle to this root's dispatcher that any thread may keep and post
    // through after the root has closed (WindowDispatcher).
    [[nodiscard]] WindowDispatcher dispatcher() const;
    // Runs at most `maximum_callbacks` posted callbacks, in posting order.
    // Root thread only.
    [[nodiscard]] DispatchDrainResult drain_posted_work(
        std::size_t maximum_callbacks = maximum_callbacks_per_dispatch_turn);
    [[nodiscard]] DispatcherSnapshot dispatcher_snapshot() const noexcept;
    // The thread-safe wake a host installs, on the root's thread only: a call
    // on any other fails fast (dispatcher.wake_handler_off_root_thread).
    // Installing a handler after work was queued immediately publishes one
    // coalesced wake. The handler runs
    // under the dispatcher's lock, on whichever thread posted: it may only
    // signal (set a flag, post a message, write a pipe) and must never call
    // back into the root. In return, once this call replaces or removes a
    // handler, no wake through the old one is under way or to come, so its
    // target may be destroyed. A thread may post (begin_invoke, invoke)
    // while holding locks of its own, so the lock order is the poster's
    // locks, then the dispatcher's, then any the handler takes: the handler
    // must take no lock that a posting thread may hold. The stock hosts'
    // handlers take none of GUI.Forms' or the application's.
    void set_dispatch_wake_handler(std::function<void()> wake);

    // The metrics after settling the pending touches (settle_dirty), so the
    // requested damage area and layout boundary stops include every write.
    [[nodiscard]] MetricsSnapshot metrics_snapshot();
    // The metrics as of the last settle: a const root cannot settle, so the
    // requested damage area and boundary stops of touches since then are
    // not yet counted. Every other metric is current.
    [[nodiscard]] MetricsSnapshot metrics_snapshot() const { return metrics_.snapshot(); }
    Metrics& metrics() noexcept { return metrics_; }
    // Settles first, so no touch made before the reset is counted after it.
    void reset_activity_metrics();

    [[nodiscard]] Control::Ptr root() const noexcept { return root_; }
    // A number no other root of the process has had or will have (from 1):
    // what a cache keyed on "this root" keys on, since a new root may take a
    // freed one's address.
    [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; }
    // The control attached to the window with `stable_id` (stage B, B.3: a
    // runtime-loaded form's controls, a rule's target), as find() gives it
    // but with the reason when there is none. Stable IDs are unique within a
    // window (attaching a repeated one is refused). Changes nothing.
    [[nodiscard]] ControlLookup control(std::string_view stable_id) const;
    [[nodiscard]] Size client_size() const noexcept { return client_extent_.size(); }
    // The root slot: the client rectangle less, on each
    // edge, the larger of the window's outer band (Window::declare_band) and
    // its safe inset, and, inside that, the chrome
    // insets, in client coordinates. The layout pass measures the root at its size
    // and arranges it there, and a resize marks what it reaches through it;
    // damage and clipping stay in the whole client area. The inset band is
    // the window's own (chrome hit-testing, frame drag): no control is
    // there. Empty on an axis the band and insets cover.
    [[nodiscard]] Rect root_slot() const noexcept;
    // The content rectangle: the client rectangle less the reserved outer
    // band (the whole client area when none is reserved), in client
    // coordinates. Live surfaces are clipped to it; points outside it hit
    // nothing.
    [[nodiscard]] Rect content_rect() const noexcept;
    [[nodiscard]] Insets chrome_insets() const noexcept { return chrome_insets_; }
    // Sets the chrome insets: std::invalid_argument, changing nothing,
    // unless each is finite and not negative; otherwise damages the client
    // area and marks the root to be arranged again, and measured again on
    // an axis whose slot extent changed. Root thread.
    void set_chrome_insets(Insets insets);
    // The visible-area guarantee. The edges of the client area
    // the host or the device hides (SafeInsets), zero until the host reports
    // any. The root slot keeps clear of them; drawing and hit testing still
    // cover the whole client area.
    [[nodiscard]] SafeInsets safe_insets() const noexcept { return safe_insets_; }
    // The host adapter's report of the safe insets (a headless or test host
    // may report its own): std::invalid_argument, changing nothing, unless
    // valid_safe_insets holds; otherwise damages the client area and marks
    // the root to be arranged again, as set_chrome_insets does. Root thread.
    void set_safe_insets(SafeInsets insets);
    // The client rectangle less, on each edge, the larger of the outer band
    // and the safe inset: the part of the client area content may count on
    // being seen, in client coordinates. Empty on an axis they cover.
    [[nodiscard]] Rect visible_client_rectangle() const noexcept;
    // The frame the window places its root through: the
    // identity, or, while the root is larger than its slot and its
    // viewport_fit answers contain or cover, that answer carried out (the
    // root's arranged bounds into the slot). Control::window_frame and every
    // walk compose it above the root.
    [[nodiscard]] ScaleFrame root_frame() const noexcept { return root_frame_; }
    [[nodiscard]] double scale() const noexcept { return scale_; }
    // The settings in force: the window's own (presentation_base), its
    // overrides and a session's layer, composed. A write only records its
    // layer (presentation_base and presentation_overrides read the record at
    // once); this read composes an owed write (pure: no handler runs, nothing
    // is marked or dismissed), so every reader sees the new values at once.
    // The consequences (presentation_changed, remeasure, motion, overlays,
    // backdrop, the scheme's theme, the band) run once at the frame's settle
    // or perform_layout, never inside a read. While the window presents,
    // describes, lays out or settles, the last composition's. Off the UI
    // thread, a copy of the last composition the root published, taken under
    // the lock it publishes under (a value, so no reference into state the
    // root thread rewrites).
    [[nodiscard]] PresentationSettings presentation_settings() const noexcept;
    // Sets the window's own settings; its overrides still win. A joined
    // window's own settings are its application's, and the application's
    // changes (Application::set_presentation_settings) and the host's
    // reports replace them. std::invalid_argument as
    // validate_presentation_settings, changing nothing.
    void set_presentation_settings(PresentationSettings settings);
    void set_text_scale(double text_scale);
    // Records the client size this window's content wants from its native
    // window (a native popup sized by its dialog's layout): nothing is asked
    // of the host here, so a layout pass may record it. The window's next
    // accepted present (notify_presented) asks the host once, keeping the
    // frame's centre, when the size differs from what the host last got.
    // A later record before that present replaces this one. Ignored outside
    // a run's window, or for a size outside 1 to 32768 each way. UI thread.
    void owe_host_client_size(Size client_size) noexcept;
    // Hit slop, a diagnostic switch (owner, 2026-12-15): on, the default,
    // the parts that take presses outside what they draw take them as they
    // always have: a SplitContainer's or MasterDetailView's seam, a
    // DockSite's seam, a ListView's or TreeListView's column divider, a
    // TreeView's or PropertyList's expander, a DateTimePicker's check box.
    // Off, each takes a press only inside what it draws. collect_hit_areas
    // (diagnostics/hit_areas) reports both areas. Recorded here and applied
    // at the next settle, which lays the window out again; reading
    // hit_slop() gives the setting in force. Root thread.
    void set_hit_slop(bool enabled);
    [[nodiscard]] bool hit_slop() const noexcept { return hit_slop_; }
    // The window's own settings, before its overrides.
    [[nodiscard]] const PresentationSettings& presentation_base() const noexcept { return presentation_base_; }
    // Overrides fields of the window's settings, copy on write (the
    // presentation of WindowOverrides): a window without overrides stores
    // none, and an empty record clears them. std::invalid_argument when the
    // result is not valid (validate_presentation_settings), changing nothing.
    void set_presentation_overrides(const PresentationOverrides& overrides);
    // The window's presentation overrides, or null when it has none.
    [[nodiscard]] const PresentationOverrides* presentation_overrides() const noexcept;
    // Everything the window overrides, or null when it overrides nothing
    // (no record is allocated until the first override).
    [[nodiscard]] const WindowOverrides* overrides() const noexcept { return overrides_.get(); }
    // Shows `theme` in this window alone, whatever its resources' theme
    // (ApplicationResources::set_theme no longer reaches it); null returns
    // to the resources' theme. Root thread.
    void set_theme_override(std::shared_ptr<const Theme> theme);
    // The host installs its terminal text engine through this non-owning,
    // renderer-neutral seam. Replacing it invalidates measurement so controls
    // never retain geometry produced by a previous font/raster profile.
    void set_text_metrics_provider(TextMetricsProvider* provider);
    [[nodiscard]] std::unique_ptr<PaintFramebuffer> create_framebuffer(Size logical_size, double scale);

    // The invalidation overlay (owner request 2026-11-09; see
    // invalidation_overlay.hpp). The window's own setting: on, off, or none
    // to follow the process switch (set_invalidation_overlay_default, read
    // from GUI_FORMS_DIAGNOSTICS=invalidation-overlay at first). Turning it off drops
    // the outlines; turning it on records from the next damage. Neither
    // damages the window. UI thread.
    void set_invalidation_overlay(stxlib::Optional<bool> enabled);
    // A plain bool is refused: pass stxlib::Optional<bool>::of(enabled).
    void set_invalidation_overlay(bool enabled) = delete;
    [[nodiscard]] stxlib::Optional<bool> invalidation_overlay_setting() const noexcept {
        return invalidation_overlay_setting_;
    }
    // Whether the overlay is on now, after the process switch's last
    // change. UI thread.
    [[nodiscard]] bool invalidation_overlay_enabled() noexcept;
    // The window's outlines while the overlay is on, for its host to
    // composite at present time (InvalidationOverlay::compose); null while
    // it is off. Valid until the overlay is turned off. UI thread.
    [[nodiscard]] InvalidationOverlay* invalidation_overlay() noexcept;
    // Records an area the host presented without a paint of the window's
    // (a live frame, external content), with its cause and source, while
    // the overlay is on; nothing while it is off. UI thread.
    void record_presented_area(Rect bounds, InvalidationCause cause, std::string_view source);
    // Notes an area the host asked to draw only to present the overlay
    // again (its fade: the areas outlines cover now and covered at the last
    // tick), while the overlay is on. Such a draw is meant to copy, not
    // paint; where it paints anyway, the painted rectangles inside a noted
    // area are not taken for host exposes, so the overlay never records
    // outlines of its own redraws and its fade ends. Kept until the next
    // paint's attribution. Nothing while the overlay is off. UI thread.
    void note_overlay_redraw(Rect bounds);

    // The outer band composed at present time (owner ruling, 2026-12-04):
    // a host that opts in draws the band over a copy of its raster as it
    // presents, the way it draws the invalidation overlay, and the window's
    // paint leaves the band out of the raster. A change of the band alone
    // (a flash's phase, a cycle's or a march's or a sweep's frame, a new
    // color) then paints nothing: its strips are kept for
    // take_band_presentation and a paint wake asks the host to present them
    // again. In force only while a framebuffer painter is installed
    // (set_framebuffer_painter), which renders the strips. A change of
    // whether it is in force damages the strips once, so the raster gains
    // or loses the band. Window::capture_window draws the band either way.
    // UI thread.
    void set_band_presented(bool presented);
    [[nodiscard]] bool band_presented_requested() const noexcept { return band_presented_requested_; }
    // Whether the band is composed at present time now and draws anything.
    // UI thread.
    [[nodiscard]] bool band_presented() const noexcept;
    // Whether a present composes anything over the raster now: the band
    // (band_presented) or the focus ring, which is composed wherever the
    // band would be. The host then composes (compose_band) every present
    // that reaches present_areas. UI thread.
    [[nodiscard]] bool composes_at_present() const noexcept;
    // The areas the band or the focus ring changed in since the last call
    // (window logical units), cleared by the call: the host presents them
    // again from its raster, composed while composes_at_present() (without
    // it, once nothing is drawn there), with the present of the damage it
    // took in the same collection, or alone when it took none. Answers a
    // present wake (request_present_wake). Empty while both are painted
    // into the raster. UI thread.
    [[nodiscard]] DamageRegion take_band_presentation();
    // The draw trace (draw_trace.hpp; the MCP inspect section "draw"):
    // turned on keeping the newest `frames` frames (at most
    // maximum_draw_trace_frames; one already on keeps its newest frames up
    // to the new count), or off with 0, which drops what it kept. While it
    // is on, take_damage and take_band_presentation record what they hand
    // the host, notify_presented closes the frame, and the host's notes
    // (note_draw_invalidation, note_draw) join it. UI thread.
    void set_draw_trace(std::size_t frames);
    // The frames the trace keeps; 0 while it is off.
    [[nodiscard]] std::size_t draw_trace_limit() const noexcept;
    // Whether the trace is on: a host tests this before building a note.
    [[nodiscard]] bool draw_traced() const noexcept { return draw_trace_ != nullptr; }
    // Copies the kept frames into `frames` (cleared first), oldest first;
    // nothing while the trace is off. UI thread.
    void read_draw_trace(std::vector<DrawTraceFrame>& frames) const;
    // What the attached host reports (DrawTraceHostReport); declared when
    // it attaches, kept whether or not the trace is on. UI thread.
    void declare_draw_trace_host(const DrawTraceHostReport& report) noexcept { draw_trace_host_ = report; }
    [[nodiscard]] const DrawTraceHostReport& draw_trace_host() const noexcept { return draw_trace_host_; }
    // A rectangle the host asked the platform to invalidate (window logical
    // units, as asked). Nothing while the trace is off. UI thread.
    void note_draw_invalidation(Rect rect);
    // One draw of the platform or the host (DrawTraceDraw), joining the
    // newest frame. Nothing while the trace is off. UI thread.
    void note_draw(const DrawTraceDraw& draw);
    // The band's strips in whole device pixels at `scale` in a frame of
    // `width` by `height` (the corners' reach included where the host
    // rounds the window), apart from one another: the areas a present
    // composes the band in. All empty while band_presented() is false. UI
    // thread.
    [[nodiscard]] std::array<DevicePixelRect, 4> band_device_strips(double scale, std::uint32_t width,
                                                                    std::uint32_t height) const noexcept;
    // Every area a present composes in, in the same device pixels: the
    // band's strips, then the pieces of the shown focus ring's outline,
    // which may lie over a strip. Empty while composes_at_present() is
    // false. UI thread.
    using PresentAreas = stxlib::InlineVector<DevicePixelRect, 16>;
    [[nodiscard]] PresentAreas present_areas(double scale, std::uint32_t width, std::uint32_t height) const noexcept;
    // Composes the band and then the focus ring source-over onto `target`
    // (a copy of what the window presents, premultiplied BGRA) at `scale`,
    // inside `clip` only. The strips and the ring's pieces are rendered
    // through the framebuffer painter once a change and kept. Nothing while
    // composes_at_present() is false. UI thread.
    void compose_band(const InvalidationOverlayTarget& target, double scale, DevicePixelRect clip);
    // As compose_band, onto `region`: a copy of only the pixels at `placed`
    // (device pixels) of a `frame_width` by `frame_height` frame, `region`'s
    // first row and column being `placed`'s top left. The areas are those
    // of the whole frame; only their part inside `placed` is composed. A
    // host presents its interior straight from its raster and sends only
    // present_areas through a scratch of their size (Windows start-up,
    // no full-frame copy). Nothing when `region` is smaller than `placed`.
    // UI thread.
    void compose_band_region(const InvalidationOverlayTarget& region, DevicePixelRect placed,
                             std::uint32_t frame_width, std::uint32_t frame_height, double scale);

    // The blend and opaque study (2026-11-16; see blend_study.hpp). The
    // window's own setting: a mode, or none to follow the process switch
    // (set_blend_study_default, read from GUI_FORMS_DIAGNOSTICS=blend at first).
    // While the study is on, each paint counts how its frame's device
    // pixels were written (BlendFrameCounters); turning it off keeps the
    // counts and frees the planes. Neither damages the window. UI thread.
    void set_blend_study(stxlib::Optional<BlendStudyMode> mode);
    // A plain mode is refused: pass stxlib::Optional<BlendStudyMode>::of(mode).
    void set_blend_study(BlendStudyMode mode) = delete;
    [[nodiscard]] stxlib::Optional<BlendStudyMode> blend_study_setting() const noexcept { return blend_study_setting_; }
    // The mode in force: the window's setting, else the process switch.
    [[nodiscard]] BlendStudyMode blend_study_mode() const noexcept;
    // The frames counted since the window was made or the last reset, the
    // last of them and their sum. UI thread.
    [[nodiscard]] BlendStudySnapshot blend_study_snapshot() const noexcept;
    // Zeroes the frames, the last frame and the sums. UI thread.
    void reset_blend_study() noexcept;
    // The planes the last counted frames left, while a heat-map mode is in
    // force, for the host to composite at present time
    // (compose_blend_heat_map); a view whose mode is off otherwise.
    // Borrowed until the window's next paint or setting change. UI thread.
    [[nodiscard]] BlendHeatMapView blend_heat_map() const& noexcept;
    BlendHeatMapView blend_heat_map() const&& = delete;
    // Removes a snapshot's image as remove_image does: every window sharing
    // the registry retires its retained paint, so no chunk replays the dead
    // image. False, changing nothing, for an image that is not there.
    // std::logic_error off the UI thread.
    bool release_control_snapshot(ImageId image);
    [[nodiscard]] TextMetricsProvider* text_metrics_provider() const noexcept {
        return text_metrics_provider_;
    }
    [[nodiscard]] ResolvedTextLayout resolve_text_layout_utf8(
        std::string_view utf8, FontSpec effective_font) const;
    // The extent resolve_text_layout_utf8 reports, without the layout (D2).
    [[nodiscard]] TextExtent measure_text_extent_utf8(
        std::string_view utf8, FontSpec effective_font) const;
    // The installed provider's line-break opportunities
    // (TextMetricsProvider::fill_line_break_opportunities_utf8), or the
    // estimate without one.
    [[nodiscard]] TextResolutionStatus fill_line_break_opportunities_utf8(
        std::string_view utf8, std::span<LineBreakOpportunity> opportunities) const;
    [[nodiscard]] Event<const PresentationSettings&>& presentation_changed() noexcept {
        return presentation_changed_;
    }
    // The theme the window shows: its resources' theme (application_theme)
    // when that has a variant for the window's color scheme, else
    // GUI.Forms' own theme in that scheme (theme_fallback; T4 theme
    // variants). A scheme change that changes it raises theme_changed
    // after presentation_changed, at the settle.
    [[nodiscard]] const Theme& theme() const noexcept { return *theme_; }
    // The theme the application chose (ApplicationResources::theme),
    // shown or not; the default theme without resources.
    [[nodiscard]] const Theme& application_theme() const noexcept;
    // The fallback in force, or none while the window shows the
    // application's theme. Each (theme, scheme) is warned once per
    // resources (W403 theme_variant_missing).
    [[nodiscard]] const stxlib::Optional<ThemeFallback>& theme_fallback() const noexcept { return theme_fallback_; }
    // The rules of the user theme layered under every theme of these
    // resources (ApplicationResources::user_theme_rules), or null.
    [[nodiscard]] const CompiledThemeRules* user_theme_rules() const noexcept;
    [[nodiscard]] std::shared_ptr<const Theme> theme_ptr() const noexcept {
        return theme_;
    }
    // Sets the theme of this window and of every window sharing its
    // resources (ApplicationResources::set_theme).
    void set_theme(std::shared_ptr<const Theme> theme);
    // Whether the window has drawn a control's inline style under a theme
    // with rules of its own: the warning W401 `inline_with_theme` (T3, the
    // owner's rule E1), written to the log once per window.
    [[nodiscard]] bool inline_with_theme_reported() const noexcept { return frame_.inline_with_theme_reported; }
    // The image registry and theme this window shares; pass it to another
    // Window's constructor to share them with that window too.
    [[nodiscard]] std::shared_ptr<ApplicationResources> resources() const noexcept {
        return resources_;
    }
    [[nodiscard]] bool shares_resources_with(const SurfaceRoot& other) const noexcept {
        const bool same = resources_ == other.resources_;
        return same;
    }
    [[nodiscard]] Event<const Theme&>& theme_changed() noexcept {
        return theme_changed_;
    }
    [[nodiscard]] bool active() const noexcept { return active_; }
    void set_active(bool active);
    [[nodiscard]] Event<bool>& active_changed() noexcept {
        return active_changed_;
    }
    // Raised when the host reports that the native window moved on the
    // screen or began a native move or size loop: what is placed against
    // the window from outside it (a menu's Popup windows) closes. Host
    // only: report_frame_moved. UI thread.
    [[nodiscard]] Event<>& frame_moved() noexcept { return frame_moved_; }
    void report_frame_moved();
    // Raised before a menu opens on this window: every menu open on it
    // closes first, so the window shows one menu chain at a time (an open
    // chain's focus scope would hold the new menu outside it). Raised by
    // the opening menu through announce_menu_opening, before it subscribes
    // itself. UI thread.
    [[nodiscard]] Event<>& menu_opening() noexcept { return menu_opening_; }
    void announce_menu_opening();
    // Compositor cooperation (stage T5, notes:planning/stages/T5-compositor/
    // PLAN.md §2). Declares, before a host attaches, that this window may
    // be presented non-opaque;
    // ApplicationWindowOptions::non_opaque does it for an application
    // window. False, changing nothing, once a host session has been bound
    // to the window: a host fixes what a native window can show when it
    // creates it. UI thread.
    [[nodiscard]] bool declare_non_opaque();
    [[nodiscard]] bool non_opaque_declared() const noexcept { return non_opaque_declared_; }
    // Declares, before a host attaches, that this window's content draws
    // every surface the window shows, so that over a non-opaque grant its
    // backplane is clear: a Popup or Splash window (APP_WINDOW_RULES_DESIGN
    // Part S) whose content is a menu panel, a drop-down list or a tooltip
    // bubble with the overlay shadow around it. Neither the theme's window
    // material, its base for the grant nor its window backdrop chain is
    // drawn there; over `opaque` the backplane is the theme's window
    // material, as for any window. Declares the window non-opaque too.
    // False, changing nothing, once a host session has been bound. UI
    // thread.
    [[nodiscard]] bool declare_content_surface();
    [[nodiscard]] bool content_surface_declared() const noexcept { return content_surface_declared_; }
    // The host's compositor state as last reported. Before any report:
    // compositing unknown and only `opaque` supported.
    [[nodiscard]] const CompositorState& compositor_state() const noexcept { return compositor_state_; }
    // Host-only: the HostSession passes each accepted compositor report
    // here. With `host_preferences` (capability presentation_preferences) a
    // change in the host's high-contrast or reduced-transparency setting
    // is copied into presentation_settings(); a change in reduced motion or
    // text scale (capability accessibility_preferences) is copied whatever
    // `host_preferences`; a setting the host did not change keeps what the
    // application set. Then the backdrop grant is resolved again.
    void set_compositor_state(const CompositorState& state, bool host_preferences);
    // Asks for a backdrop and returns
    // the grant now in force: the request's first entry this window may be
    // given under the host's state and its presentation settings, else
    // `opaque`, with the reason the preferred entry was or was not given.
    // The request stands: the grant is resolved again whenever the state,
    // the settings or the declaration change. Until the application makes
    // one, the window makes its theme's (ThemeWindowBackdrop::request) and
    // follows each new theme's. std::invalid_argument, changing nothing,
    // for a request window_backdrop_request_valid refuses. UI thread.
    WindowBackdropGrant request_backdrop(const WindowBackdropRequest& request);
    // The request in force: the application's, else the theme's.
    [[nodiscard]] const WindowBackdropRequest& backdrop_request() const noexcept { return backdrop_request_; }
    [[nodiscard]] const WindowBackdropGrant& backdrop_grant() const noexcept { return backdrop_grant_; }
    // Raised on the UI thread after the grant's backdrop, reason or request
    // changes (not for a new generation alone), once per change. When the
    // granted backdrop changes, the backplane's generation has advanced and
    // the window is marked for repaint before it is raised. A handler may
    // call request_backdrop; its change raises its own event within this
    // one, and later handlers of this emission still see this emission's
    // grant.
    [[nodiscard]] Event<const WindowBackdropGrant&>& backdrop_changed() noexcept {
        return backdrop_changed_;
    }
    // The window's backdrop chain (owner, 2026-11-05;
    // gui_forms/presentation/backdrop/backdrop_chain.hpp): set by the theme
    // engine from the theme's `backdrop:` property, or by the application;
    // none removes it. A chain with a blur asks for the system material
    // (implied_backdrop_request); GUI.Forms paints only the chain's tint,
    // as the window's base. A change repaints the window.
    // std::invalid_argument, changing nothing, for a chain
    // backdrop_chain_valid refuses. UI thread. Until the application sets
    // one, the window follows its theme's (Theme::window_backdrop_chain),
    // lowered again when the theme shown, the presentation settings or the
    // scale change; from the first call on, the application's holds.
    void set_backdrop_chain(stxlib::Optional<BackdropChain> chain);
    // A plain chain is refused: pass stxlib::Optional<BackdropChain>::of(chain).
    void set_backdrop_chain(BackdropChain chain) = delete;
    [[nodiscard]] const stxlib::Optional<BackdropChain>& backdrop_chain() const noexcept { return backdrop_chain_; }
    // How the chain is carried under the grant in force: what the material
    // gives, what is dropped and how the tint is drawn; none without a
    // chain.
    [[nodiscard]] stxlib::Optional<BackdropChainResolution> backdrop_chain_resolution() const noexcept;
    // The window's backplane as the theme shown would draw it now, for the
    // window's activation, color scheme and contrast:
    // backplane_material() is the material (backplane_base: the window
    // recipe's, the theme's base for a non-opaque grant, or a backdrop
    // chain's tint; no fill when a declared content surface draws
    // everything over a clear grant); backplane_colour() is its one color
    // (a solid fill's color, a gradient's first stop, a procedural fill's
    // ground, a finish's paint, else the layer's color; transparent with no
    // fill), what a consumer compositing a snapshot taken without the
    // backplane lays under it. A copy; UI thread.
    [[nodiscard]] SurfaceMaterial backplane_material() const;
    [[nodiscard]] Color backplane_colour() const;
    // Non-owning portable service seam, installed for the lifetime of a
    // HostSession. Renderer-free and headless windows may legitimately return
    // null when no host is attached.
    [[nodiscard]] HostServices* host_services() const noexcept {
        return host_services_;
    }
    // The keys of the named keyboard commands (owner decisions DK-30 and
    // DK-44): the window's KeyBindings, which an application shares among all
    // its windows (a joined window reads its application's set, and a
    // floating or popup window shares its opener's). The first HostSession
    // to attach seeds the set with the host's defaults
    // (HostCapabilities::key_map); the PC convention holds until then.
    // Controls ask through Control::effective_key_map.
    //
    // Lazily (APP_WINDOW_RULES_DESIGN K.1): a window makes no table of its
    // own. It reads the table it was given (set_key_bindings), else its
    // application's, else the PC convention; only a window-local rebinding
    // makes a table of its own, copied from the one it read.
    [[nodiscard]] const KeyMap& key_map() const noexcept;
    // The table the window reads: the one it holds, else its application's;
    // null while it reads the PC convention.
    [[nodiscard]] const std::shared_ptr<KeyBindings>& key_bindings() const noexcept;
    // The table the window reads, made now (one allocation) when it reads
    // the PC convention, so that another window can share it. Root thread.
    [[nodiscard]] std::shared_ptr<KeyBindings> share_key_bindings();
    // Shares `bindings` with this window; sharing the table it already
    // reads stores nothing. A null pointer throws std::invalid_argument and
    // changes nothing.
    void set_key_bindings(std::shared_ptr<KeyBindings> bindings);
    // KeyBindings::rebind and restore on the window's table: one it holds
    // is changed for every window sharing it; one it only reads is copied
    // first, so the change is this window's alone. Throw
    // std::invalid_argument as those do, changing nothing.
    void rebind_key_command(KeyCommand command, KeyBinding binding);
    void restore_key_command(KeyCommand command);
    // Drops the table the window holds, so it reads its owner's again.
    void clear_key_bindings();

    [[nodiscard]] UpdateScope begin_update();
    void perform_layout();
    void flush();
    // Preferred host release. Returns false for a duplicate, out-of-order, or
    // replaced-epoch receipt and never advances the presentation revision in
    // that case.
    [[nodiscard]] bool notify_presented(
        PaintReceipt receipt, std::uint64_t duration_nanoseconds = 0U);
    // The same release, also recording the screen area the present copied.
    [[nodiscard]] bool notify_presented(
        PaintReceipt receipt, std::uint64_t duration_nanoseconds, PresentedArea presented);
    // Synchronous compatibility spelling. It acknowledges the latest complete
    // receipt in the current epoch; asynchronous/native hosts must use the
    // exact-receipt overload above.
    void notify_presented(std::uint64_t duration_nanoseconds = 0U);
    [[nodiscard]] PaintLeaseSnapshot paint_lease_snapshot() const noexcept;
    // Scroll copies (ScrollCopy). A host that can move the pixels it holds
    // turns them on; then a scroll that only translates a viewport's children
    // by whole device pixels damages the band it exposed and records a copy
    // instead of damaging the viewport. take_damage commits the layout that
    // records them; take them after it and apply them, in order, before
    // painting that damage: the damage already taken (and any the host
    // still holds) is moved with each copy (damage_after_scroll_copy). A host
    // that cannot apply a copy damages its clip instead. Off by default.
    void set_scroll_copies_supported(bool supported) noexcept { scroll_copies_supported_ = supported; }
    [[nodiscard]] bool scroll_copies_supported() const noexcept { return scroll_copies_supported_; }
    // Appends the copies recorded since the last take to `copies`, in the
    // order recorded, and forgets them.
    void take_scroll_copies(std::vector<ScrollCopy>& copies);
    // Called by `scroller`'s arrange, inside the layout pass, after it moved
    // its scrolling children by `offset` (whole device pixels) and nothing
    // else changed in its child viewport. Returns true when the copy is
    // recorded: the damage already pending in the viewport is moved by
    // `offset`, the exposed band is damaged, and the children's moves by
    // exactly `offset` in this pass damage nothing; controls drawn over the
    // viewport (later siblings, overlays) are damaged where they are and
    // where the copy moved their pixels. False when the pixels beneath the
    // viewport would not move with it (an earlier sibling or a backplane
    // control crosses it, or an ancestor's paint depends on its size, below
    // the first opaque fill covering it), the viewport or offset is not
    // device-aligned, or copies are off; the caller then repaints its
    // viewport.
    [[nodiscard]] bool request_scroll_copy(Control& scroller, Point offset);
    // Called by Control::scroll_content, outside or inside a layout pass:
    // what `owner` painted inside `local_area` (its own coordinates) moved by
    // `offset` (whole device pixels). Returns true when the copy is
    // recorded: the damage already pending (local marks placed first) moves
    // with the pixels, the exposed band is damaged, and what is drawn over
    // the area (the owner's children, later siblings, overlays) is damaged
    // where it is and where the copy moved it. False, recording nothing,
    // when copies are off, the owner or an ancestor is hidden, the visible
    // area or the offset is not device-aligned, the offset is not smaller
    // than the area, or the owner's last recorded paint left no opaque
    // cover over the visible area (Control::report_opaque_cover).
    [[nodiscard]] bool request_content_scroll(Control& owner, Rect local_area, Point offset);
    [[nodiscard]] bool needs_frame() const noexcept;
    [[nodiscard]] stxlib::Optional<FrameTime> next_wake() const noexcept;
    // next_wake without the ambient effects' wakes (the band's march or
    // sweep): when the window's own work next wants a frame, for a caller
    // waiting for it to settle (the automation's idle).
    [[nodiscard]] stxlib::Optional<FrameTime> next_settling_wake() const noexcept;
    // needs_frame without the frames only ambient effects want (the band's
    // glint, any work an ambient wake runs): whether the window's own work
    // still wants a frame, for a caller waiting for it to settle.
    [[nodiscard]] bool needs_settling_frame() const noexcept;
    [[nodiscard]] FrameRequestToken schedule_paint(const Control::Ptr& control,
                                                   FrameTime deadline);
    [[nodiscard]] FrameRequestToken schedule_ui_timer(
        Component& owner, FrameInterval interval, FrameTime first_deadline,
        std::function<void(FrameTime)> callback);
    [[nodiscard]] FramePollResult poll_frame_schedule(FrameTime now);
    void cancel_frame_requests();
    void set_occluded(bool occluded, FrameTime transition_time);
    [[nodiscard]] bool occluded() const noexcept { return occluded_; }
    // The display timing this window's frames are paced to (DisplayTiming;
    // design note frame-source): what its host last reported, or a test's
    // fixed rate; DisplayTiming::assumed() until either.
    [[nodiscard]] DisplayTiming display_timing() const noexcept { return display_timing_; }
    // Called by the host on the window's thread whenever the display's
    // timing is known or changes (a display link's tick, a move to another
    // display), and by tests, benches and offscreen hosts with
    // DisplayTiming::fixed_rate. Returns false, changing nothing, when the
    // timing is not valid (DisplayTiming::valid). Otherwise it is stored
    // (an assumed report as DisplayTiming::assumed() itself; a paced
    // report whose period is within a thousandth of the held paced one
    // keeps the held period, so a display link's per-tick measurement does
    // not re-derive every interval), and each
    // display-paced request (the motion clock's, the animation timers')
    // takes the new refresh period and moves its deadline to the nearest
    // point of the new grid, unless it lies within an eighth of a period of
    // it: a report that restates the phase, with a display link's jitter,
    // moves nothing. A moved deadline calls the schedule wake seam. Throws
    // std::logic_error off the window's thread.
    [[nodiscard]] bool set_display_timing(const DisplayTiming& timing);
    // Whether this window wants frames at its display's rate now: a
    // display-paced request is connected (motion moves, or an animation
    // timer ticks) and the window is not occluded. A host keeps its display
    // link running while this holds and may pause it once it does not; it is
    // false whenever the window is at rest.
    [[nodiscard]] bool wants_display_frames() const noexcept;
    // Called by a host whose system reports no display timing, on the
    // window's thread, with the time each presentation completed (a copy
    // presenter's flush, a vertical-blank waiter's wake). The completions
    // feed a DisplayTimingEstimator; once it reports, the measured timing is
    // set (set_display_timing) while the window's timing is assumed, nominal
    // or measured, so a display or fixed timing is never overridden. Returns
    // whether a timing was set. Throws std::logic_error off the window's
    // thread.
    bool note_presentation_completed(FrameTime completed);
    // Forgets the completions noted so far (the window moved to another
    // display); the timing held stays until the next measured report.
    void reset_presentation_estimate() noexcept;
    // Host adapters also install a paint wake seam. Retained invalidation may
    // originate from another Window's callback, so relying only on the host
    // currently dispatching input can strand valid dirty state indefinitely.
    // Wakes coalesce until the host consumes damage and remain suppressed while
    // the model is explicitly occluded.
    void set_paint_wake_handler(std::function<void()> wake);
    // Host adapters also install a schedule wake seam: a frame request made
    // or moved outside poll_frame_schedule (a Timer started or restarted
    // from posted work or from another window's callback, a paint deadline,
    // motion frames, the engine's idle frames armed while painting) calls
    // it, so that the host polls and re-arms its wake for the new deadline
    // (next_wake). Without it a host re-arms only after its own wakes, and a
    // deadline set elsewhere waited for unrelated activity; inside a modal
    // session there may be none. Wakes coalesce until the next poll; a
    // request made during a poll needs none, since the host arms after it.
    void set_schedule_wake_handler(std::function<void()> wake);
    // Stops accepting posted work and cancels everything pending. A host
    // releases pointer capture first (see HostSession), so that controls
    // that post about the release meet an accepting dispatcher. Root thread
    // only (close_dispatcher fails fast elsewhere).
    void shutdown_dispatcher() noexcept;

    [[nodiscard]] ImageLoadResult load_png(std::span<const std::byte> encoded);
    // What load_png_async calls with its result, on the root's thread.
    using PngLoaded = std::function<void(const ImageLoadResult&)>;
    // Loads a PNG without decoding it on this thread (owner decision D4):
    // the file is validated and decoded on the process's shared pool, so
    // neither the decode nor the picture's arrival stalls a frame, and its
    // pixels are loaded into this root's registry at a later dispatcher turn
    // (as load_bgra32_premultiplied), where `loaded` then runs with the
    // result (an error as load_png reports it). Nothing decodes before it is
    // asked for. The loads asked for during one dispatcher turn go to the
    // decode queue at the turn's end, before its frame (a load outside a
    // turn, at the next turn). The process decodes one picture at a time,
    // in the order asked for, so a page's memory peak is one decode's
    // (WebAssembly memory never shrinks): ask for the nearest picture
    // first. The owned
    // overload loads nothing and calls nothing when `owner` is disposed or
    // has left this root before the result arrives (as the owned
    // begin_invoke); a null owner is std::invalid_argument. A root shut down
    // first drops the result. Where the process can run no decode thread,
    // the decode runs at the next dispatcher turn on this thread. Root
    // thread only.
    void load_png_async(std::vector<std::byte> encoded, PngLoaded loaded);
    void load_png_async(const Control::Ptr& owner, std::vector<std::byte> encoded, PngLoaded loaded);
    // The owned load, decoded to the device-pixel box `fit` names: on the
    // pool, the file is decoded and resampled once (in integers on its
    // premultiplied pixels: halved by pixel pairs while an axis reduces by
    // 2:1 or more, then one bilinear pass with 8-bit weights; it reduces
    // and enlarges alike), so the image arrives at fitted_picture_extent's
    // size and a paint at that size copies it one to one instead of scaling
    // it at every paint. A picture already at that size is not resampled. A
    // box that is empty, wider or taller than 32768 pixels or past the
    // registry's limits answers dimension_limit_exceeded. A new box (a
    // resize, a new display scale) is a new load from the encoded file: the
    // caller keeps the file, which is smaller than the source's pixels, and
    // removes the image it replaces (remove_image) once the new one has
    // arrived. Root thread only.
    void load_png_async(const Control::Ptr& owner, std::vector<std::byte> encoded, const PictureFitTarget& fit,
                        PngLoaded loaded);
    // What request_page_file's owned form calls with its answer, on the
    // root's thread: arrived, with the bytes handed over, or unavailable.
    using PageFileLoaded = std::function<void(PageFileAnswer&)>;
    // request_page_file (gui_forms/platform/page_files.hpp) on behalf of
    // `owner`: the file's arrival is handed to `loaded` at a dispatcher turn
    // of this root and changes nothing else. No window lays out again, so a
    // picture whose box its owner already sized repaints only that box. A
    // file already there, or one that is never available (off the web, an
    // unusable path), is answered at the next turn; `loaded` never runs
    // during this call. Requests from several owners for one file are each
    // answered with their own copy. When `owner` is disposed or leaves this
    // root first, its answer is dropped, as the owned begin_invoke's work
    // is. A null owner is std::invalid_argument. Root thread only.
    void request_page_file(const Control::Ptr& owner, std::string_view path, PageFileLoaded loaded);
    [[nodiscard]] ImageLoadResult load_bgra32_premultiplied(
        std::uint32_t width, std::uint32_t height, std::uint64_t row_bytes,
        std::span<const std::byte> pixels);
    // The replacements, the live update and the patch below take an image
    // identity from this window's registry. A replace returns the identity
    // that replaces `image`: its generation advanced, so `image` is stale
    // from then on, and every later patch, replace, update or draw naming
    // it is refused. patch_bgra32_premultiplied advances the generation the
    // same way; ImageRegistry::patch_bgra32_premultiplied_in_place (used by
    // ImageAtlas) keeps it. update_bgra32_premultiplied keeps the identity.
    // A call given a stale identity returns stale_image_id and changes
    // nothing; the window counts it in MetricsSnapshot::stale_image_refusals
    // and prints a diagnostic line (Metrics::record_stale_image_refusals). A
    // control's paint that draws a stale identity is recorded without the
    // draw and counted there too. Keep the returned identity in place of the
    // one passed in.
    [[nodiscard]] ImageLoadResult replace_png(ImageId image,
                                               std::span<const std::byte> encoded);
    [[nodiscard]] ImageLoadResult replace_png(ImageId image,
                                               std::span<const std::byte> encoded,
                                               Control& consumer);
    [[nodiscard]] ImageLoadResult replace_bgra32_premultiplied(
        ImageId image, std::uint32_t width, std::uint32_t height,
        std::uint64_t row_bytes, std::span<const std::byte> pixels,
        Control& consumer);
    [[nodiscard]] ImageLoadResult update_bgra32_premultiplied(
        ImageId image, std::uint32_t width, std::uint32_t height,
        std::uint64_t row_bytes, std::span<const std::byte> pixels,
        Control& consumer);
    // Writes the pixels of a rectangle of `image` (premultiplied BGRA) and
    // damages `local_damage` of `consumer`, an attached control of this
    // window. Returns the identity that replaces `image`, whose generation
    // advanced: `image` is stale afterwards and refused, counted, if used
    // again. Throws std::invalid_argument for a consumer not attached here.
    [[nodiscard]] ImageLoadResult patch_bgra32_premultiplied(
        ImageId image, std::uint32_t x, std::uint32_t y,
        std::uint32_t width, std::uint32_t height,
        std::uint64_t source_row_bytes, std::span<const std::byte> pixels,
        Control& consumer, Rect local_damage);
    [[nodiscard]] bool remove_image(ImageId image);
    [[nodiscard]] const ImageRegistry& image_resources() const noexcept {
        return (*resources_).images();
    }
    [[nodiscard]] ImageRegistrySnapshot image_resource_snapshot() const noexcept {
        return (*resources_).images().snapshot();
    }

    [[nodiscard]] Control::Ptr find(std::string_view stable_id) const;
    // Show me (help plan 2.4): lends the focus ring to `control` (a control
    // of this window) until the next pointer press or key down here, or
    // until `duration` has passed: the ring is drawn around it whatever has
    // focus and whether or not the focus cue shows. Nothing is focused, invoked or invalidated; the ring is the
    // overlay plane's, as focus's is. `virtual_item`, when not empty, is the
    // stable ID of one of the control's virtual semantic children (a ribbon
    // command) to ring instead of the whole: its bounds are read at each
    // settle, from the layout just committed, so a tab selected to reveal it
    // has laid out first. Null, a dead control or another window's clears
    // it (clear_pointed_out). Root thread.
    void point_out(const Control::Ptr& control, FrameInterval duration, std::string_view virtual_item = {});
    void clear_pointed_out();
    // The control the ring is lent to, or null.
    [[nodiscard]] Control::Ptr pointing_out() const noexcept;
    [[nodiscard]] Control::Ptr hit_test(Point position);
    // The last primary press's trace (PressTrace): the control it landed on
    // and what the route did with it. Written by every primary press, read
    // by tests and diagnostics; GUI_FORMS_DIAGNOSTICS=press also logs each.
    [[nodiscard]] const PressTrace& last_press_trace() const noexcept { return press_trace_; }
    // The invalidation trace (docs/user/debugging.md): on for the whole run
    // when GUI_FORMS_DIAGNOSTICS names invalidation at its first
    // read. Every
    // mark the invalidation overlay would draw (control, layout, expose,
    // scroll copy, live surface, external content) is one line. Never on
    // in a high-integrity build.
    [[nodiscard]] static bool invalidation_traced() noexcept;
    // This window's newest trace lines, oldest first, at most
    // maximum_invalidation_trace_lines; empty while the trace is off.
    [[nodiscard]] std::span<const std::string> invalidation_trace() const& noexcept {
        return std::span<const std::string>(invalidation_trace_.data(), invalidation_trace_.size());
    }
    std::span<const std::string> invalidation_trace() const&& = delete;
    static constexpr std::size_t maximum_invalidation_trace_lines = 256U;
    bool request_focus(const Control::Ptr& control);
    [[nodiscard]] Control::Ptr focused_control() const noexcept { return focused_.lock(); }
    // Gives the window's last focused control its focus back: keeps the
    // focused control when there is one; otherwise refocuses the control
    // whose focus was taken when the window's root was disabled or hidden
    // (a disabled window, Form.Enabled = false), once it can take focus
    // again. Runs when the window becomes active again (after a modal
    // window over it closes, or the platform reactivates it) and when a
    // disabled or hidden control is enabled or shown again; programs may
    // call it too. Returns the focused control afterwards, or null. Root
    // thread only.
    Control::Ptr restore_focus();
    // The control that takes focus when `control` is asked to: its focus
    // target's (Control::focus_target), followed through nested composites
    // (at most focus_target_depth), or `control` itself. A target that is
    // not a descendant is ignored.
    [[nodiscard]] static Control::Ptr focus_target_of(const Control::Ptr& control);
    static constexpr std::size_t focus_target_depth = 8U;
    // The focused control as Windows Forms' ActiveControl names it: the
    // outermost composite whose focus target holds focus (a ComboBox while
    // its edit part has it), else focused_control(). Null without focus.
    [[nodiscard]] Control::Ptr active_control() const;
    // Whether `control` is focused (Control.Focused): it holds focus, or its
    // focus target does.
    [[nodiscard]] bool control_focused(const Control::Ptr& control) const;
    // The box an input method places its windows by, in this root's
    // coordinates: the focused control's Control::text_input_caret, or a
    // one-unit-wide box at its left edge when it names none; none without
    // an eligible focused control. Hosts read it when the input method
    // asks. Root thread only.
    [[nodiscard]] stxlib::Optional<Rect> text_input_caret();
    // Raised by request_focus after focus moved, once the controls' own
    // focus notifications (on_focus_changed, focus_observed) ran; not raised
    // when focus is dropped because the focused control left the window. A
    // docking site follows it to keep its workspace's active panel. A handler
    // may request focus again; that move raises its own event afterwards.
    [[nodiscard]] Event<const FocusedControlChange&>& focused_control_changed() noexcept {
        return focused_control_changed_;
    }
    // A focus successor (gui-study item 14). When the focused control is
    // disabled, hidden, detached, made unfocusable or begins
    // initialization, focus is dropped at once, as before, and the window
    // keeps the control's place in tab order. At the next settle, unless
    // focus was given elsewhere meanwhile, this event names the control and
    // the proposed successor (FocusSuccession); then focus moves to the
    // successor. Nothing runs inside the removal itself. A successor that
    // cannot take focus by then gives way to the next candidate after it,
    // then those before; focus stays with the window only when the scope
    // has none. The window's own root withdrawn keeps restore_focus's rule
    // instead. Root thread; a handler may close the window, which ends the
    // move.
    [[nodiscard]] Event<FocusSuccession&>& focus_successor_proposed() noexcept {
        return focus_successor_proposed_;
    }
    // The window's rules (gui_forms/rules.hpp; notes:planning
    // APP_WINDOW_RULES_DESIGN Part C), made on first use; the window owns
    // them and they end with it. Key rules see each key before the control
    // route. Root thread only. Defined with the rules, in gui_forms_controls.
    [[nodiscard]] RuleSet& rules();
    // Help asked of the window as a whole, as Windows Forms raises
    // HelpRequested on a message box's owner form: the Help button of a
    // message box the window owns, or F1 while it is open
    // (show_message_box). The request names the root control, at the
    // window's center, with no help string, keyword or namespace. When no
    // handler sets `handled`, the window's HelpProviders are offered it in
    // the order they were created, each raising its own help_requested with
    // its namespace and the root's mapping where it has one, until one
    // handles it (the order F1 takes from a control to its provider).
    // Handlers run while the box is open: they may open other windows but
    // cannot close the box.
    [[nodiscard]] Event<HelpRequestEvent&>& help_requested() noexcept { return help_requested_; }
    // The window's key events (key_events.hpp gives the order). key_down,
    // key_up and key_press reach the window before the focused control
    // (Windows Forms' KeyPreview, always on for a subscriber); a handler
    // that sets handled keeps the key or text from the control.
    // key_state_changed is the raw press and release of each physical key,
    // once each (no auto-repeats), before anything can consume the key and
    // whatever has the focus, with the releases the window makes when it
    // loses activation. All run on the UI thread; a handler may close the
    // window, which ends the key's route.
    [[nodiscard]] Event<KeyEventArgs&>& key_down() noexcept { return key_down_; }
    [[nodiscard]] Event<KeyPressEventArgs&>& key_press() noexcept { return key_press_; }
    [[nodiscard]] Event<const KeyStateChange&>& key_state_changed() noexcept { return key_state_changed_; }
    [[nodiscard]] Event<KeyEventArgs&>& key_up() noexcept { return key_up_; }
    // Whether physical key `physical_key` (a USB HID usage, PhysicalKey) is
    // down now, as the window has seen it: pressed and not yet released,
    // nor released by the window losing activation. At most
    // maximum_held_keys keys are tracked at once (InteractionSnapshot
    // counts the presses past that). UI thread.
    [[nodiscard]] bool is_key_down(std::uint32_t physical_key) const noexcept;
    // Where the pointer is, as this window last saw it (PointerLocation):
    // the last pointer event it dispatched, in window coordinates, so
    // location and window_position are equal. A sub-surface's root reports
    // its own coordinates. Readable during on_mouse_enter and
    // on_mouse_leave, which carry no arguments. UI thread.
    [[nodiscard]] PointerLocation pointer_location() const noexcept;
    // The MouseEventArgs a routed pointer event carries on `target`, built
    // as this window builds its mouse raisers' (mouse_event_arguments):
    // location relative to target's absolute bounds, and for a press or
    // release the click count the host reported for the last press. UI
    // thread; the target is in this window.
    [[nodiscard]] MouseEventArgs mouse_event_arguments(const Control& target, const PointerEvent& event) const;
    // The interactions a window raises, by the name of their event accessor,
    // appended in declaration order: the window events the C ABI subscribes
    // by name. Window is not a
    // Component, so this mirrors Component::append_interactions without
    // being virtual. Every window raises the same ones, so it is static and
    // may run on any thread.
    static void append_interactions(std::vector<InteractionDeclaration>& interactions);
    // Raises the window's help request, as a message box's Help button or
    // F1 does: true when a handler or a provider handled it. UI thread. A
    // handler may dispose a provider, which is then not offered the
    // request, or destroy the window, which ends the offers. A handler's
    // std::exception passes on to the caller (show_message_box throws it once
    // the box has closed; the C ABI's request_help returns it as a status);
    // any other exception ends the process.
    bool request_help(bool keyboard_initiated = false);
    // Browser-style focus-visible modality: keyboard and semantic navigation
    // expose a cue; primary-pointer focus suppresses it without losing focus.
    [[nodiscard]] bool focus_cue_visible() const noexcept {
        return focus_cue_visible_;
    }
    bool validate_control(const Control::Ptr& control,
                          Control* destination = nullptr,
                          bool bulk = false);
    bool validate_children(
        const Control::Ptr& container,
        ValidationConstraints constraints = ValidationConstraints::selectable);
    [[nodiscard]] ValidationSnapshot validation_snapshot() const noexcept;
    [[nodiscard]] FocusScopeId begin_focus_scope(
        const Control::Ptr& root,
        const Control::Ptr& preferred_focus = {},
        FocusScopeOptions options = {});
    bool end_focus_scope(
        FocusScopeId scope,
        FocusScopeCloseReason reason = FocusScopeCloseReason::explicit_close);
    [[nodiscard]] std::size_t focus_scope_depth() const noexcept;
    [[nodiscard]] Control::Ptr active_focus_scope_root() const noexcept;
    bool move_focus(bool forward = true);
    // F6 regions: the window's ordered list of focus
    // regions, such as a ribbon, a work pane, side panels and a status bar.
    // F6 moves focus to the next region and Shift+F6 to the previous,
    // wrapping around, when the focused control and its ancestors leave the
    // key unhandled. Entering a region focuses the control that last had
    // focus inside it, or else its first Tab stop. Regions must be attached
    // to this window, distinct and not nested in one another; otherwise this
    // throws std::invalid_argument and keeps the previous list. An empty
    // list turns F6 cycling off. A region that is detached, hidden or
    // disabled, or holds no Tab stop, is skipped.
    void set_focus_regions(std::vector<Control::Ptr> regions);
    [[nodiscard]] std::vector<Control::Ptr> focus_regions() const;
    // Appends one region, for a control that registers itself (a Ribbon).
    // Returns false, changing nothing, for a control that is not attached to
    // this window, is already a region, or nests with one.
    bool add_focus_region(const Control::Ptr& region);
    // Moves focus as F6 (forward) or Shift+F6 does. From outside every
    // region, forward enters the first region and backward the last. Returns
    // false, leaving focus alone, when no other region can take focus or a
    // focus scope (an overlay or dialog) is active.
    bool move_focus_region(bool forward = true);
    void set_accept_button(const Control::Ptr& control);
    void set_cancel_button(const Control::Ptr& control);
    [[nodiscard]] Control::Ptr accept_button() const noexcept {
        return accept_button_.lock();
    }
    [[nodiscard]] Control::Ptr cancel_button() const noexcept {
        return cancel_button_.lock();
    }
    [[nodiscard]] DialogKeySnapshot dialog_key_snapshot() const noexcept;
    [[nodiscard]] DialogResult dialog_result() const noexcept {
        return dialog_result_;
    }
    void set_dialog_result(DialogResult result);
    [[nodiscard]] Event<DialogResult>& dialog_result_changed() noexcept {
        return dialog_result_changed_;
    }
    [[nodiscard]] Event<const FocusScopeChange&>& focus_scope_changed() noexcept {
        return focus_scope_changed_;
    }
    // Captures the pointer `pointer_id` to `control`. Zero (the default)
    // names the pointer the capture is for: the one `control` already
    // holds, or else the one whose primary press came last (the mouse's 1
    // before any press). A control that captures while handling a touch
    // press so keeps that contact's pointer (Control::set_pointer_capture,
    // the drag engine), and the host never takes a mouse grab for it.
    void capture_pointer(const Control::Ptr& control, std::uint64_t pointer_id = 0);
    void release_pointer();
    [[nodiscard]] Control::Ptr captured_control() const noexcept { return captured_.lock(); }
    [[nodiscard]] std::uint64_t captured_pointer_id() const noexcept {
        return captured_pointer_id_;
    }
    [[nodiscard]] Event<const PointerCaptureChange&>& pointer_capture_changed() noexcept {
        return pointer_capture_changed_;
    }
    // Relative pointer mode (gui_forms/events/relative_pointer gives the
    // modes, the release regions, the ends and the order). One owner at a
    // time: a request from another control ends the current owner's mode
    // (superseded) before it is granted. Refused, changing nothing: detached
    // for an owner not attached here, hidden, disabled or disposed;
    // not_active while the window is inactive or a focus scope that does not
    // hold the owner is open; no_press for until_release without a button
    // held on the owner. A granted confined or locked mode ends the pointer
    // sequences in progress (no click derives across it). Root thread.
    [[nodiscard]] RelativePointerGrant begin_relative_pointer(const Control::Ptr& owner,
                                                              RelativePointerRequest request);
    // Ends the mode for `reason` and raises the owner's
    // relative_pointer_ended once (not for an owner already disposed);
    // false, raising nothing, without a mode.
    bool end_relative_pointer(RelativePointerEnd reason = RelativePointerEnd::released);
    [[nodiscard]] Control::Ptr relative_pointer_owner() const noexcept {
        return relative_pointer_.hold ? (*relative_pointer_.hold).owner.lock() : Control::Ptr{};
    }
    // What this window's host can do; a window with no host derives deltas
    // from positions and can do nothing else.
    [[nodiscard]] RelativePointerSupport relative_pointer_support() const;
    // The shell's release regions, window logical units (the capsule and
    // its kin; at most maximum_pointer_release_regions, each finite and
    // not empty, else false changing nothing). Over one, a confined or
    // locked mode is suspended and the ordinary pointer reaches the region;
    // see relative_pointer.hpp. The window keeps them across modes.
    bool set_pointer_release_regions(std::span<const Rect> regions);
    [[nodiscard]] std::span<const Rect> pointer_release_regions() const& noexcept {
        return std::span<const Rect>(relative_pointer_.regions.data(), relative_pointer_.region_count);
    }
    std::span<const Rect> pointer_release_regions() const&& = delete;
    // One host motion sample (HostRelativeMotionEvent, from HostSession or a
    // test): raised on the owner as one relative_pointer, never merged.
    // False when no mode is in force or it is suspended (the sample is not
    // raised: the pointer is ordinary then).
    bool dispatch_relative_motion(const HostRelativeMotionEvent& event);
    // Moves the pointer to `position` (window logical units) through the
    // host where it can warp; a locked mode moves its virtual position.
    // False without a mode, or where the host cannot.
    bool warp_pointer(Point position);
    [[nodiscard]] RelativePointerSnapshot relative_pointer_snapshot() const noexcept;
    [[nodiscard]] Event<const ControlAvailabilityChange&>&
    control_availability_changed() noexcept {
        return control_availability_changed_;
    }
    [[nodiscard]] OverlayToken open_overlay(const Control::Ptr& owner,
                                        const Control::Ptr& overlay,
                                        OverlayOptions options = {});

    // Tooltips. The window has one presenter, which
    // shows the plain tooltip text of its controls and of their authored
    // parts (see ToolTipSettings) in a retained, input-transparent overlay.
    // The window's switch, when set, decides whether its tooltips show;
    // unset, the default, the switch of the application the window joined
    // decides (Application::tool_tips_shown), and with none they show.
    // Turning tooltips off closes one that
    // shows. UI thread.
    [[nodiscard]] stxlib::Optional<bool> tool_tips_shown_setting() const noexcept {
        return tool_tips_shown_;
    }
    void set_tool_tips_shown(stxlib::Optional<bool> shown);
    // A plain bool is refused: pass stxlib::Optional<bool>::of(shown).
    void set_tool_tips_shown(bool shown) = delete;
    // Whether this window's tooltips show now: its own switch, or the
    // program's while it has none; never while a model holds control (the
    // automation holds them).
    [[nodiscard]] bool tool_tips_shown() const noexcept;
    [[nodiscard]] const ToolTipSettings& tool_tip_settings() const noexcept {
        return tool_tip_settings_;
    }
    // Throws std::invalid_argument for a negative delay or a maximum width
    // outside 80 to 2048 (or not finite), changing nothing. A tooltip that
    // shows is laid out again at a new width.
    void set_tool_tip_settings(ToolTipSettings settings);
    // Shows `target`'s own tooltip at once, below it, whatever the switches,
    // for `duration` (none: the settings' auto_pop_delay; zero: until
    // hidden). Throws std::invalid_argument for a target that is not a live
    // control attached to this window or whose tooltip text is empty, and
    // for a negative duration.
    void show_tool_tip(const Control::Ptr& target, stxlib::Optional<std::chrono::milliseconds> duration = stxlib::Optional<std::chrono::milliseconds>::none());
    // A plain duration is refused: pass stxlib::Optional<std::chrono::milliseconds>::of(duration).
    void show_tool_tip(const Control::Ptr& target, std::chrono::milliseconds duration) = delete;
    // Shows `text` at once below `location` (in `target`'s coordinates),
    // whatever the switches, for `duration` (none: the settings'
    // auto_pop_delay; zero: until hidden), as Windows Forms' ToolTip.Show(text,
    // window, point, duration) does: for a part of a control that has no
    // control of its own (a link in a run of text, a "Copied" note). The tip
    // belongs to `target` and closes as its other tooltips do. Throws
    // std::invalid_argument for a target that is not a live control attached
    // to this window, for empty text and for a negative duration.
    void show_tool_tip_at(const Control::Ptr& target, std::string text, Point location,
                          stxlib::Optional<std::chrono::milliseconds> duration = stxlib::Optional<std::chrono::milliseconds>::none());
    // Closes the tooltip that shows, and cancels one waiting to show.
    void hide_tool_tip();
    [[nodiscard]] bool tool_tip_visible() const noexcept;
    // The control whose tooltip shows, the authored part's ID (empty for the
    // control itself) and the shown text; none and empty while none shows.
    [[nodiscard]] Control::Ptr tool_tip_target() const noexcept;
    [[nodiscard]] std::string tool_tip_item_id() const;
    [[nodiscard]] std::string tool_tip_text() const;
    // Raised after a tooltip opened, and after it closed.
    [[nodiscard]] Event<const ToolTipEvent&>& tool_tip_visibility_changed() noexcept {
        return tool_tip_visibility_changed_;
    }
    // Asks for a tooltip about `owner`, its content as data (threaded
    // sub-surfaces design note section 15). A window's presenter shows it
    // at once, whatever the switches, as show_tool_tip does; a sub-surface
    // forwards it to its parent, which decides whether and where it shows.
    // One request is current per root: a newer one, or show_tool_tip,
    // replaces it (answered revoked). Answers go to `answer` through this
    // root's dispatcher (SurfaceRequestAnswer). Returns the request's ID:
    // 1 for the first, growing by one. Throws std::invalid_argument, changing
    // nothing, for an owner that is not a live control attached to this
    // root, empty or invalid UTF-8 text, an anchor that is not finite, or a
    // negative duration. Root thread.
    std::uint64_t request_tool_tip(const Control::Ptr& owner, ToolTipRequest request,
                                   std::weak_ptr<SurfaceRequestAnswer> answer = {});
    // Withdraws the current request `id`, closing it where it shows; it is
    // not answered. Any other ID changes nothing. Root thread.
    void withdraw_tool_tip_request(std::uint64_t id);
    // Raises an alert about `owner`, its content as data (threaded
    // sub-surfaces design note section 15). A window shows it modally
    // through its host's message dialog (HostServices, capability
    // `dialogs`), after the alerts raised before it, from its dispatcher, so
    // this returns at once; a sub-surface forwards it to its parent, which
    // raises it on the sub-surface's host. Answers go to `answer` through
    // this root's dispatcher, once: closed with the chosen button
    // (SurfaceRequestOutcome::choice); declined without a host or when the
    // host refuses the dialog; revoked when it is withdrawn, or its owner
    // (at the parent, the host) leaves the deciding root, before it shows.
    // Returns its ID: 1 for the first, growing by one. Throws
    // std::invalid_argument, changing nothing, for an owner that is not a
    // live control attached to this root, empty text, text or a caption
    // that is not valid UTF-8, holds NUL or is longer than
    // HostServices::maximum_dialog_text_bytes, an unknown button set or
    // icon, or a default choice that is not one of the buttons. Root thread.
    std::uint64_t raise_alert(const Control::Ptr& owner, AlertRequest request,
                              std::weak_ptr<SurfaceRequestAnswer> answer = {});
    // Withdraws alert `id` while it waits to show (answered revoked). One
    // showing stays until the user closes it; any other ID changes nothing.
    // Root thread.
    void withdraw_alert(std::uint64_t id);
    // Window accelerators are tried only after the focused retained route
    // declines a key, preserving editor/menu ownership of their native keys.
    // Registrations are revoked by either the token or owner disposal.
    [[nodiscard]] AcceleratorToken register_accelerator(
        Component& owner, KeyGesture gesture, std::function<bool()> callback,
        AcceleratorOptions options = {});
    // Offers a key press to this window's accelerators that wait for the
    // focused route (those not before_focused_route), as a key the window's
    // own route declined would be: true when one took it. For a window
    // passing on keys it did not use, as a floating docking window passes
    // them to its main window (stage DK phase D4, owner decision DK-29:
    // shortcuts work from a floating tool window). UI thread.
    bool offer_accelerators(const KeyEvent& event);
    // The command routing chain (owner decision DK-29; the order is in
    // gui_forms/commands/command_route). Names the target of the active
    // panel, active document or main window stage, or clears it with null.
    // The window observes the target and never extends its life; a
    // destroyed target drops out of the chain. The focused route has no
    // single target (controls carry its targets): naming it throws
    // std::invalid_argument and changes nothing.
    void set_command_target(CommandRouteStage stage, const std::shared_ptr<CommandTarget>& target);
    [[nodiscard]] std::shared_ptr<CommandTarget> command_target(CommandRouteStage stage) const;
    // Where the chain would run a command with this identity now, from the
    // current focus and targets, without running it: outcome handled with
    // the stage and target, or unhandled.
    [[nodiscard]] CommandRouteResult resolve_command(std::string_view command_id) const;
    // Offers `invocation` to the chain and runs the first handler for
    // `invocation.command_id`, holding its target alive while it runs; the
    // chain is read when the routing starts, so a handler that moves focus
    // or names other targets changes only later routings. Exactly one
    // handler runs, or none (unhandled; refused when nested deeper than
    // maximum_command_route_depth inside handlers, counted per UI thread
    // across windows). A handler may route other commands; an exception
    // from a handler propagates to the caller. Command::execute_routed is
    // the usual caller.
    CommandRouteResult route_command(const CommandInvocation& invocation);
    [[nodiscard]] Control::Ptr pressed_control() const noexcept { return pressed_.lock(); }
    // The control the pointer is over (the hover registry), or null.
    [[nodiscard]] Control::Ptr hovered_control() const noexcept { return hovered_.lock(); }

    // During an active paint lease these return true when the input was
    // retained for posted delivery and false only when the fixed queue bound
    // rejected it. Outside paint the return value remains the routed handled
    // result.
    bool dispatch_pointer(PointerEvent event);
    bool dispatch_key(KeyEvent event);
    // A touchpad gesture (gesture_events.hpp gives the routing): to the
    // captured control, else the control its gesture began over (the
    // latch), else the control under `event.position`; then its ancestors,
    // until one handles it. Returns whether one did. Nothing else is
    // derived from an unhandled gesture. During a paint, as dispatch_pointer.
    bool dispatch_gesture(GestureEvent event);
    // The touch-action settle (TouchAction, input_events.hpp), called by
    // the host when a touch or pen contact goes down with no other contact
    // on the window (touch_detail::touch_contact_settles), before it hands
    // the contact to the touch rules. Walks from the control under
    // `position` to the root once: intersects every declaration
    // (Control::touch_declaration's allows) and records, for each axis the
    // intersection allows, the nearest control that pans it (its pans),
    // which the contact's pan wheel then goes to (scroll latching). The
    // nearest control that takes gestures (Control::gesture_input) and
    // itself allows pinch_zoom owns the contact's manipulation: no control
    // above it is recorded to pan, so on it one finger drags (grabs) its
    // content or pans only what scrolls at or below it. Returns what the
    // contact may become, for TouchContactSample::touch_action: automatic
    // when nothing on the path declares or pans anything, else the allowed
    // pans that have a control to pan, with pinch_zoom only when an owner
    // exists and the intersection kept it (two fingers elsewhere pan), or
    // none. A new
    // contact also ends a running fling, raising nothing: the settle runs
    // no handler.
    TouchAction settle_touch_action(Point position);
    // The press-and-hold ring (touch and pen only; the touch rules ask for
    // it, TouchReport::ring_phase, and touch_hold_ring_dispatch.hpp brings
    // their report here): a ring in the theme's accent (the progress
    // family's arc parts, the value arc selected) around `position`, in
    // window logical units, that grows from nothing to a whole turn over
    // `duration` on the window's display-paced frames and stays where it
    // was shown. An input-transparent overlay of the window, retained:
    // each frame of its growth invalidates only its own square. Showing
    // one closes any ring shown before; a window with no visible root
    // shows none. A mouse never reaches it.
    void show_touch_hold_ring(Point position, FrameInterval duration);
    // The hold time passed with the contact still: the ring stands whole,
    // and lifting now raises the context request. Nothing without a ring.
    void complete_touch_hold_ring();
    // Takes the ring away (the contact lifted, moved past the slop, joined
    // a manipulation or was lost). Never fails; nothing without a ring.
    void close_touch_hold_ring() noexcept;
    // A ring shows, and whether it completed.
    [[nodiscard]] bool touch_hold_ring_shown() const noexcept;
    [[nodiscard]] bool touch_hold_ring_completed() const noexcept;
    // A touch fling is running: the momentum of a touch pan, on the
    // window's display-paced frames (settle_touch_action's notes).
    [[nodiscard]] bool touch_fling_running() const noexcept;
    // A scroll snap is waiting for its scroll to rest or gliding to its
    // snap point (ScrollSnap; touch_pan/window_touch_pan.cpp): the glide of
    // a precise scroll that came to rest off a snap point of a control whose
    // scroll_snap asks for one.
    [[nodiscard]] bool scroll_snap_running() const noexcept;
    // Whether the window wants touchpad gestures: set here (an explicit
    // opt-in), or by a control in its tree that asked with
    // Control::set_gesture_input. A host whose gesture source changes other
    // input engages it only while this holds (the Windows host's
    // DirectManipulation, which also takes the two-finger pan); every other
    // window keeps the platform's plain wheel path. Hosts whose gestures
    // add events without changing others (macOS, X11) report them always.
    void set_gesture_input(bool requested) noexcept;
    [[nodiscard]] bool gesture_input_requested() const noexcept;
    // A context-menu request (owner's mouse-event rule): from the host's
    // HostContextRequestEvent, or a test. A pointer request goes to the
    // control under `position` (window coordinates; the captured control
    // while one is), a keyboard request to the focused control. The window
    // offers the request (ContextMenuRequest) to that control, then to each
    // ancestor until one handles it: each control's on_context_menu_requested
    // and then its ContextMenuRequested subscribers. Returns whether one
    // handled it. The core has no keyboard route of its own: a host whose
    // platform offers no keyboard request sends none.
    bool dispatch_context_request(ContextRequestOrigin origin, Point position);
    // The host's own hover report (HostHoverEvent, with native_hover in the
    // window's PointerSettings): raises MouseHover on the hovered control,
    // once per entry.
    void dispatch_host_hover(Point position);
    // The window's input state (APP_WINDOW_RULES_DESIGN C.2), copied: held
    // keys, modifiers, pointer and buttons, the host's last click count, the
    // focused, captured, pressed and hovered controls and the hover timing.
    // The state is updated as each pointer or key event arrives, before any
    // control sees it.
    [[nodiscard]] InteractionSnapshot interaction_snapshot() const;
    // Borrows `source` (it must outlive its installation) as the clock the
    // input state reads; null restores the steady clock.
    void set_input_time_source(const InputTimeSource* source) noexcept { input_time_source_ = source; }
    bool dispatch_text(TextInputEvent event);
    [[nodiscard]] DeferredInputSnapshot deferred_input_snapshot() const noexcept;
    [[nodiscard]] DragDispatchResult dispatch_drag(DragEvent event);
    void cancel_drag() noexcept;

    // The theme engine's records of this window's keyed parts (T2 plan,
    // EnginePartTable), for inspection. The engine alone changes them.
    [[nodiscard]] const EnginePartTable& engine_parts() const noexcept { return engine_parts_; }
    // The window's motion clock: it advances the motion
    // values of this window's controls on one frame request. A control's
    // MotionValue finds it here; tests install a time source on it.
    [[nodiscard]] MotionClock& motion_clock() noexcept { return motion_clock_; }
    [[nodiscard]] const MotionClock& motion_clock() const noexcept { return motion_clock_; }
    // The window's drag engine (roadmap 2.1; internal, its header is
    // src/core/drag_engine/drag_engine.hpp): one drag session at a time, for
    // this root's controls. Made on first use (drag_engine); null until then
    // (drag_engine_if_made). Root thread.
    [[nodiscard]] DragEngine& drag_engine();
    [[nodiscard]] const DragEngine* drag_engine_if_made() const noexcept { return drag_engine_.get(); }
    // Values the application publishes for the theme engine (T2 E6; GIVEN
    // B1-1): named, numeric and read-only to themes. A theme's expressions
    // read the ones its rule sheet names (ThemeRuleSheet::published_values);
    // nothing in a theme writes them. Publishing a changed value, or
    // withdrawing one, damages only the parts whose expressions read it,
    // within their extents. A name that is not published reads as not
    // published: NaN, so the expression reading it gives its fallback.
    //
    // publish_value returns false and changes nothing for a name that is not
    // 1 to 64 characters of lowercase ASCII letters, digits, '-' and '_'
    // starting with a letter, or for a value that is not finite. UI thread
    // only.
    bool publish_value(std::string_view name, double value);
    void withdraw_value(std::string_view name);
    [[nodiscard]] stxlib::Optional<double> published_value(std::string_view name) const;
    // Nonfatal layout diagnostics, in
    // the order the layout passes recorded them: at most
    // maximum_layout_diagnostics, the later ones counted in
    // dropped_layout_diagnostics(). Clearing empties both. The span is
    // valid until the next layout pass or clear.
    [[nodiscard]] std::span<const LayoutDiagnostic> layout_diagnostics() const& noexcept {
        return std::span<const LayoutDiagnostic>(layout_diagnostics_.data(), layout_diagnostics_.size());
    }
    [[nodiscard]] std::span<const LayoutDiagnostic> layout_diagnostics() const&& = delete;
    [[nodiscard]] std::uint64_t dropped_layout_diagnostics() const noexcept { return dropped_layout_diagnostics_; }
    void clear_layout_diagnostics() noexcept;
    // The layout audit (LayoutAuditRun): while on, each measure and arrange the
    // layout pass calls is recorded, up to maximum_layout_runs between
    // takes. Turning it on or off empties the record. Root thread.
    void set_layout_audit(bool on);
    [[nodiscard]] bool layout_audit() const noexcept { return layout_audit_; }
    // The runs recorded since the last take, oldest first, and empties the
    // record.
    [[nodiscard]] std::vector<LayoutAuditRun> take_layout_runs();
    [[nodiscard]] std::uint64_t dropped_layout_runs() const noexcept { return dropped_layout_runs_; }
    // The overflows this window knows of now, one record per
    // viewport owner and kind of overflow, in the order they appeared: at
    // most maximum_overflow_records, later ones counted in
    // dropped_overflow_records(). Each layout flush checks the owners it
    // arranged and their parents, and the root against its slot: a record
    // is added when an overflow appears (LayoutDiagnosticCode::
    // content_overflow is recorded and MetricsSnapshot::overflow_* count
    // it), replaced when its answer, cause or applied scale changes
    // (recorded and counted again), updated silently when only its extents
    // change, and removed when the content fits again, or its owner is
    // hidden, collapsed or leaves the window. The view is valid until the
    // next layout flush. UI thread.
    [[nodiscard]] stxlib::View<OverflowRecord> overflow_records() const& noexcept {
        const stxlib::View<OverflowRecord> records = overflow_records_.view();
        return records;
    }
    [[nodiscard]] stxlib::View<OverflowRecord> overflow_records() const&& = delete;
    [[nodiscard]] std::uint64_t dropped_overflow_records() const noexcept { return dropped_overflow_records_; }
    // The records whose answer is not carried out. The guarantee's evidence:
    // a window whose every overflow is answered reports zero.
    [[nodiscard]] std::size_t unanswered_overflow_count() const noexcept;
    // The control a record names, while it is attached to this window;
    // empty otherwise.
    [[nodiscard]] Control::Ptr overflow_owner(const OverflowRecord& record) const;
    // The segment, for
    // inspection: each attached control's slot, the controls touched since
    // the last settle and the containers' resize registrations. Borrowed
    // from this root.
    [[nodiscard]] const detail::tracker::Segment& segment() const& noexcept { return segment_; }
    [[nodiscard]] const detail::tracker::Segment& segment() const&& = delete;
    // The kept draw order of `plane` (D-2), for inspection and tests: the
    // root tree's entries in drawing order. Current after a frame was
    // prepared.
    [[nodiscard]] std::span<const detail::DrawEntry> draw_order(PaintPlane plane) const noexcept {
        return std::span<const detail::DrawEntry>(frame_.draw_order[paint_plane_index(plane)]);
    }
    // Its hot rows (D-2b), at the same indices.
    [[nodiscard]] std::span<const detail::DrawHot> draw_order_hot(PaintPlane plane) const noexcept {
        return std::span<const detail::DrawHot>(frame_.draw_hot[paint_plane_index(plane)]);
    }
    // The window's plan (drawing plan, sub-plan 2), for inspection and
    // tests (src/core/display/frame_plan/frame_plan.hpp): null before the
    // first frame that gathered from it. Current after such a frame.
    [[nodiscard]] const detail::FramePlan* frame_plan() const noexcept { return frame_.frame_plan.get(); }
    // What the last completed paint pass drew (FrameDrawCounts).
    [[nodiscard]] FrameDrawCounts frame_draw_counts() const noexcept { return frame_.frame_draw; }
    // What the frame's engines did when the frame was last prepared, for
    // inspection and the cost benchmarks.
    [[nodiscard]] FrameEngineCounts frame_engine_counts() const noexcept {
        const FrameEngineCounts counts{frame_.frame_visited, frame_.frame_described, frame_.frame_presented};
        return counts;
    }
    // Containing-block dependencies (PLAN section 3.3), for inspection: how
    // many containers resolved an absolutely positioned child's containing
    // block through `watched` (the block's control, or one between it and
    // the container), the number of controls watched, and how many times a
    // watched control over maximum_containing_block_dependents marked its
    // whole subtree for arrange instead.
    [[nodiscard]] std::size_t containing_block_dependent_count(RuntimeId watched) const noexcept;
    [[nodiscard]] std::size_t containing_block_watch_count() const noexcept {
        return containing_block_watches_.size();
    }
    [[nodiscard]] std::uint64_t containing_block_subtree_arranges() const noexcept {
        return containing_block_subtree_arranges_;
    }
    // Captures the committed retained visual state without exposing a renderer
    // or native host object. Layout is brought to its ordinary read barrier;
    // painting is never forced, so display_chunk_current truthfully reports
    // whether operation/font inspection describes the current control state.
    [[nodiscard]] VisualInspectionSnapshot visual_inspection_snapshot(
        VisualInspectionOptions options = {});
    [[nodiscard]] SemanticSnapshot semantic_snapshot();
    // The cursor the window shows wherever the pointer is, over every
    // control's own: the automation's X cursor while the AI-mode veil shows
    // (Window::set_model_veil), drawn by GUI.Forms with `fallback` for a
    // host that cannot show an image. False, setting nothing, otherwise.
    // Each host asks it before the hit control's cursor.
    [[nodiscard]] bool model_cursor(CursorImagesPtr& images, CursorKind& fallback) const;
    [[nodiscard]] std::uint64_t semantic_generation() const noexcept {
        return semantic_generation_;
    }
    // Advances with every layout pass (and once after the last of a
    // flush), so a reader keyed on it sees every change of arranged bounds;
    // the native accessibility trees key on it with semantic_generation
    // (audit N95) instead of on every repaint.
    [[nodiscard]] std::uint64_t layout_pass_sequence() const noexcept {
        return layout_pass_sequence_;
    }
    // Focus goes to a focusable control directly. For a control that is not
    // focusable (a composite whose focus belongs to an inner editor or part)
    // the control's own on_semantic_action decides, and the action counts as
    // performed only when focus then lies in the control's subtree.
    bool perform_semantic_action(std::string_view stable_id,
                                 SemanticAction action,
                                 std::string_view value = {});
    // Performs `action` on a semantic node a host published, named by the
    // runtime identity of a control: that control's own node when
    // `virtual_child` is empty, otherwise the virtual child with that stable
    // identity published by the control or by a control inside it (the
    // semantic tree publishes an unexposed control's virtual children at its
    // nearest exposed ancestor, so hosts name that ancestor). Runtime
    // identities are never reused, so a host still holding the node of a
    // disposed or replaced control is refused (false) instead of reaching
    // another control (interview GF017), and a virtual child whose stable
    // identity another control's virtual child repeats is searched for only
    // under the named control. Otherwise the same rules as the overload
    // above: UI thread only, deferred while painting, and refused outside the
    // active focus scope.
    bool perform_semantic_action(RuntimeId control, std::string_view virtual_child,
                                 SemanticAction action, std::string_view value = {});
    // Scrolls the content of each ancestor of the control with runtime
    // identity `control` that scrolls (Control::reveal_focused_descendant,
    // as focus does), innermost first, so the control shows: UI
    // Automation's ScrollItem pattern and AppKit's scroll-to-visible. Focus
    // and selection stay. A virtual child is revealed by naming the control
    // that publishes it. False, changing nothing, for a runtime identity no
    // attached control holds. UI thread only; while painting it is refused.
    bool reveal_semantic_control(RuntimeId control);
    // Replaces `shortcuts` with the chords this window's accelerators bind to
    // the command `control` presents (Control::set_semantic_command), in the
    // platform's text (semantic_shortcut_text), registration order; leaves
    // them when the control presents no command or the window binds it to
    // no key. The semantic snapshot calls it for each control's node.
    void replace_command_shortcuts(const Control& control, std::vector<std::string>& shortcuts) const;
    // The author diagnostics debug builds write (gui-study item 17): once
    // per focus change, at the first snapshot after it, when the focused
    // node publishes the generic role or an empty name, one line on stderr
    // naming the control and where it was made. Counts them since the
    // window was made; 0 in release builds.
    [[nodiscard]] std::uint64_t semantic_author_diagnostic_count() const noexcept {
        return semantic_author_diagnostics_;
    }
    // Fills `layout` (caller-owned storage, emptied first and reused) with
    // the text layout of the control with runtime identity `control`: its
    // visual lines, graphemes and word starts, built only now (owner
    // decision A-T1, 12.13). Text is published on a control's own node,
    // never on a virtual child. UI thread only, and not deferred: during
    // paint it answers during_paint and the host asks again. A runtime
    // identity no attached control holds answers stale_identity (interview
    // GF017). Reading changes no text, selection or scroll position.
    [[nodiscard]] SemanticTextResult semantic_text_layout(RuntimeId control, SemanticTextLayout& layout);
    // Moves the text selection of the control with runtime identity
    // `control` (A-T1); focus does not move. Refused as semantic_text_layout
    // refuses, and also for a control outside the active focus scope
    // (outside_focus_scope) or an offset off a grapheme boundary
    // (off_boundary); a refusal changes nothing. A done change reaches hosts
    // through the next snapshot's text_selection field.
    [[nodiscard]] SemanticTextResult set_semantic_text_selection(RuntimeId control,
                                                                 SemanticTextSelection selection);

protected:
    // Binds the root to the calling thread, with an accepting dispatcher,
    // holding `root` and `resources` (checked by the owner's constructor,
    // which attaches the tree once its own members exist).
    SurfaceRoot(Control::Ptr root, Size client_size, std::shared_ptr<ApplicationResources> resources);
    [[nodiscard]] static detail::ExtentSize checked_client_extent(Size client_size);
    // The root as a call-out's caller (call_out.hpp): survived while the
    // window that presents it now has not been destroyed.
    [[nodiscard]] detail::CallOutCaller call_out_caller() const noexcept {
        return detail::CallOutCaller::of_window(lifetime_, (*lifetime_).window);
    }
    // The native window's state as the host reported it
    // (Window::report_native_window_state): minimized rests the window as
    // occlusion does (occluded_ is derived from both).
    void set_native_window_state(NativeWindowState state);
    // Not virtual: a root is destroyed as what it is, never through this
    // base. The owner's destructor detaches the tree first.
    ~SurfaceRoot();
    // The surface side of a resize (Window::resize, SubSurface::apply_size):
    // validates the size (std::invalid_argument when negative, changing
    // nothing), then stores it, opens a new surface epoch and damages and
    // marks what it touched. False, changing nothing, for the same size.
    // Root thread; the caller checks it.
    bool resize_surface(Size client_size);
    // The surface side of a scale change (Window::set_scale,
    // SubSurface::apply_scale): validates it (std::invalid_argument unless
    // finite and positive), then stores it, opens a new surface epoch and
    // marks the whole tree. False, changing nothing, for the same scale.
    bool set_surface_scale(double scale);
    // Sizes the part raster cache to the client's device area at the
    // window's scale (raster_cache_budget_for); called when either changes.
    void refresh_raster_cache_budget() noexcept;
    // Writes the surface's facts into the segment's header (tracker::
    // SurfaceFacts) from the root's own: called after each function that
    // changes the presentation settings, the scale, the activity or the
    // focus cue, and once at construction. The focused record is written
    // where the focus owner changes (note_focused_record).
    void publish_surface_facts() noexcept;
    // presentation_settings_ into presentation_published_, under its lock.
    void publish_presentation() noexcept;
    void note_focused_record(const Control* focused) noexcept;
    // The owner's teardown of the tree, on the root's thread: stops paint
    // and host wakes, tells the controls everything (popups, accelerators,
    // focus scopes, the motion clock and frame requests go; the tree is
    // detached) while the dispatcher still accepts their posts, then shuts
    // the dispatcher down, cancelling what they posted.
    void release_tree() noexcept;

    // The primitives the derived roots call (layer order, ruling C): Window
    // and SubSurface are not the root's friends; what their own code needs of
    // the root is named here. Their frame code reaches the root through
    // detail::SurfaceFrameAccess instead.
    // std::logic_error naming `operation`, counted as a wrong-thread
    // rejection, off the root's thread.
    // Returning from this identity check proves affinity to this root
    // only. A check on another window cannot authorize these accesses.
    void require_root_thread(std::string_view operation) STXLIB_ASSERT_CAPABILITY(this);
    void add_damage_all_planes(Rect damage);
    // A live surface's new frame damaging the share of a cover above it
    // (Window::take_live_surface_presentations): add_damage_all_planes,
    // with the live surface cause and `source` (the live control) named in
    // the invalidation overlay and trace.
    void add_live_surface_damage(Rect damage, const Control* source);
    void attach_subtree(const Control::Ptr& control, const Control::WeakPtr& parent);
    [[nodiscard]] bool eligible(const Control::Ptr& control) const noexcept;
    // Resolves the band against its declaration and appearance, the
    // theme's `window` rule, the presentation (high contrast, motion), the
    // scale and full screen. A changed reserved width lays the window out
    // again (the whole client area is damaged and the root marked, as for
    // set_chrome_insets); otherwise a changed drawn color or corner
    // damages the four strips only. Arms the flash wake while a flash runs
    // and disconnects it otherwise. Root thread; does nothing on a root
    // with no Window.
    void refresh_band();
    // The focus ring at the settle (gui-study item 26): the part of the
    // focused control its ancestors show now (none when they show none),
    // read from committed geometry after the layout, whether the cue shows
    // and its colours. A ring that moved owes its old and new pieces to the
    // next present (focus_ring_changed_); painted into the raster, it
    // damages its old and new rectangles in the overlay plane. No control
    // is invalidated either way. Root thread.
    void refresh_focus_ring();
    // Show me's deadline (point_out): the ring goes back to focus.
    void point_out_due(FrameTime now);
    // Draws the ring, clipped only to each painted rectangle within
    // `within` (client coordinates): no control's clip or scroll viewport
    // cuts it.
    void paint_focus_ring(Painter& candidate, std::span<const Rect> painted, Rect within);
    // The shown ring's pixels, as the record holds it now, are to be shown
    // again: called with the old ring and with the new one when it moves.
    // Marks the kept pieces stale and asks the host to collect. Nothing
    // while no ring shows.
    void note_focus_ring_changed();
    // The rectangle the shown ring's stroke covers (client coordinates).
    [[nodiscard]] Rect focus_ring_reach() const noexcept;
    // Damages the four strips of a band `widths` wide along the client
    // area's edges, in the overlay plane (the band is drawn after it), and
    // asks for a paint.
    void damage_band_strips(Insets widths);
    // A sweep's step (band_flash_due): damages only the parts of the
    // band's strips its glint covered at `from_phase` and covers at
    // `to_phase` (fractions of the outline), the strips whole when that
    // span reaches round the band.
    void damage_band_glint(double from_phase, double to_phase);
    // damage_band_strips' and damage_band_glint's end: `areas` (each
    // already inside the strips) kept for the host while the band is
    // composed at present time, else damaged in the overlay plane.
    void damage_band_areas(std::span<const Rect> areas);
    // The in-use sign's state, made on first use (out of memory throws
    // std::bad_alloc).
    [[nodiscard]] detail::ModelSignState& model_sign_state();
    // Resolves the grant from the request, the compositor state, the
    // declaration and the presentation settings, applies a changed backdrop
    // through the host services, and raises backdrop_changed when it changed.
    // False when a handler of it destroyed the window (call_out.hpp).
    [[nodiscard]] bool refresh_backdrop();
    // Puts `settings`, valid, in force (presentation_settings_) and runs its
    // consequences now (settle_presentation_effects): the window's
    // construction, which owes no settle. False when a handler it raised
    // destroyed the window (call_out.hpp): nothing of it may be touched then.
    [[nodiscard]] bool apply_presentation(PresentationSettings settings);
    // The settle's half: composes an owed write, then, when the settings in
    // force differ from those the consequences last ran for
    // (presentation_effected_), runs them once (run_presentation_effects):
    // remeasure, motion, overlays, backdrop, the scheme's theme, the band
    // and presentation_changed. Called at the frame's settle and by
    // perform_layout, never by a read. False when a handler destroyed the
    // window.
    [[nodiscard]] bool settle_presentation_effects();
    [[nodiscard]] bool run_presentation_effects(const PresentationSettings& previous);
    // The table the window holds, else the application's it reads; made
    // (one allocation) for a window with neither, which then holds it.
    // Used to seed or share a table.
    [[nodiscard]] KeyBindings& held_key_bindings();
    // The theme's chain for this window (Theme::window_backdrop_chain), put
    // in force unless the application set its own. False when a
    // backdrop_changed handler destroyed the window.
    [[nodiscard]] bool lower_theme_backdrop_chain();
    // The input state, made on first use (a window that sees no input
    // allocates none).
    detail::InteractionState& interaction_state();
    // The AI-mode veil (Window::set_model_veil, model_veil.cpp): gathers
    // the control surfaces it stripes; damages them when it shows or
    // hides; and paints its still stripes over the application's planes,
    // clipped to each painted rectangle.
    void gather_veil_surfaces(detail::ModelSignState& sign);
    void damage_veil(const detail::ModelSignState& sign);
    [[nodiscard]] Rect paint_damage_bounds_of(const Control& control) const;
    // Where `control` was last painted: its arranged bounds grown by the
    // outsets of its last paint (and the effects above), never by its
    // current look, which would be resolved outside a settle. A subtree
    // leaving the tree or its frame is damaged by it (add_subtree_damage).
    [[nodiscard]] Rect last_painted_bounds_of(const Control& control) const;
    // The window rectangle `control`'s current recording leaves opaque
    // whatever lies beneath (DisplayChunk::opaque_cover), or none: no
    // current recording at the control's scale, paint owed, or a seamed
    // cover off whole device pixels. A live frame beneath it changes none
    // of its pixels.
    [[nodiscard]] std::optional<Rect> opaque_cover_of(const Control& control) const;
    // Writes one invalidation trace line (invalidation_traced): the frame,
    // the kind, the control's stable id, the rectangle and the site that
    // marked it, to standard error and to invalidation_trace. Nothing when
    // the trace is off.
    void trace_invalidation(InvalidationCause cause, std::string_view source, Rect bounds, std::string_view site);
    void touch_paint() noexcept;
    [[nodiscard]] Rect absolute_bounds_of(const Control& control) const;
    // `control`'s child viewport in window coordinates.
    [[nodiscard]] Rect absolute_child_viewport_of(const Control& control) const;
    // The root's own state the derived roots read and write with it, one
    // accessor per member (`owned_` and the member's name). Root thread,
    // as the member's own documentation says.
    [[nodiscard]] HostServices*& owned_host_services() noexcept { return host_services_; }
    [[nodiscard]] HostServices* owned_host_services() const noexcept { return host_services_; }
    [[nodiscard]] stxlib::Unique<detail::ModelSignState>& owned_model_sign() noexcept { return model_sign_; }
    [[nodiscard]] const stxlib::Unique<detail::ModelSignState>& owned_model_sign() const noexcept { return model_sign_; }
    [[nodiscard]] std::unique_ptr<detail::ToolTipRoute>& owned_tool_tips() noexcept { return tool_tips_; }
    [[nodiscard]] const std::unique_ptr<detail::ToolTipRoute>& owned_tool_tips() const noexcept { return tool_tips_; }
    [[nodiscard]] detail::ExtentSize& owned_client_extent() noexcept { return client_extent_; }
    [[nodiscard]] const detail::ExtentSize& owned_client_extent() const noexcept { return client_extent_; }
    [[nodiscard]] std::shared_ptr<ApplicationResources>& owned_resources() noexcept { return resources_; }
    [[nodiscard]] const std::shared_ptr<ApplicationResources>& owned_resources() const noexcept { return resources_; }
    [[nodiscard]] std::shared_ptr<detail::WindowLifetime>& owned_lifetime() noexcept { return lifetime_; }
    [[nodiscard]] const std::shared_ptr<detail::WindowLifetime>& owned_lifetime() const noexcept { return lifetime_; }
    [[nodiscard]] WindowBackdropRequest& owned_backdrop_request() noexcept { return backdrop_request_; }
    [[nodiscard]] const WindowBackdropRequest& owned_backdrop_request() const noexcept { return backdrop_request_; }
    [[nodiscard]] PresentationSettings& owned_presentation_settings() noexcept { return presentation_settings_; }
    [[nodiscard]] const PresentationSettings& owned_presentation_settings() const noexcept { return presentation_settings_; }
    [[nodiscard]] Control::Ptr& owned_root() noexcept { return root_; }
    [[nodiscard]] const Control::Ptr& owned_root() const noexcept { return root_; }
    [[nodiscard]] PresentationSettings& owned_presentation_base() noexcept { return presentation_base_; }
    [[nodiscard]] const PresentationSettings& owned_presentation_base() const noexcept { return presentation_base_; }
    [[nodiscard]] std::shared_ptr<KeyBindings>& owned_inherited_key_bindings() noexcept { return inherited_key_bindings_; }
    [[nodiscard]] const std::shared_ptr<KeyBindings>& owned_inherited_key_bindings() const noexcept { return inherited_key_bindings_; }
    [[nodiscard]] detail::LendingPointer<Window>& owned_presenting_window() noexcept { return presenting_window_; }
    [[nodiscard]] const detail::LendingPointer<Window>& owned_presenting_window() const noexcept { return presenting_window_; }
    [[nodiscard]] std::shared_ptr<const std::atomic<bool>>& owned_application_tool_tips_shown() noexcept { return application_tool_tips_shown_; }
    [[nodiscard]] const std::shared_ptr<const std::atomic<bool>>& owned_application_tool_tips_shown() const noexcept { return application_tool_tips_shown_; }
    [[nodiscard]] Metrics& owned_metrics() noexcept { return metrics_; }
    [[nodiscard]] const Metrics& owned_metrics() const noexcept { return metrics_; }
    [[nodiscard]] std::unique_ptr<detail::AlertRoute>& owned_alerts() noexcept { return alerts_; }
    [[nodiscard]] const std::unique_ptr<detail::AlertRoute>& owned_alerts() const noexcept { return alerts_; }
    [[nodiscard]] std::shared_ptr<const Theme>& owned_theme() noexcept { return theme_; }
    [[nodiscard]] const std::shared_ptr<const Theme>& owned_theme() const noexcept { return theme_; }
    [[nodiscard]] std::uint64_t& owned_semantic_generation() noexcept { return semantic_generation_; }
    [[nodiscard]] const std::uint64_t& owned_semantic_generation() const noexcept { return semantic_generation_; }
    [[nodiscard]] std::uint64_t& owned_layout_pass_sequence() noexcept { return layout_pass_sequence_; }
    [[nodiscard]] const std::uint64_t& owned_layout_pass_sequence() const noexcept { return layout_pass_sequence_; }
    [[nodiscard]] std::uint64_t& owned_mutation_sequence() noexcept { return mutation_sequence_; }
    [[nodiscard]] const std::uint64_t& owned_mutation_sequence() const noexcept { return mutation_sequence_; }
    [[nodiscard]] bool& owned_occluded() noexcept { return occluded_; }
    [[nodiscard]] const bool& owned_occluded() const noexcept { return occluded_; }
    [[nodiscard]] double& owned_content_wash() noexcept { return content_wash_; }
    [[nodiscard]] const double& owned_content_wash() const noexcept { return content_wash_; }
    [[nodiscard]] std::weak_ptr<detail::ApplicationWindowState>& owned_application_window() noexcept { return application_window_; }
    [[nodiscard]] const std::weak_ptr<detail::ApplicationWindowState>& owned_application_window() const noexcept { return application_window_; }
    [[nodiscard]] detail::PopupInputForward*& owned_popup_input_forward() noexcept { return popup_input_forward_; }
    [[nodiscard]] detail::PopupInputForward* owned_popup_input_forward() const noexcept { return popup_input_forward_; }
    [[nodiscard]] bool& owned_active() noexcept { return active_; }
    [[nodiscard]] const bool& owned_active() const noexcept { return active_; }
    [[nodiscard]] bool& owned_focus_wraps() noexcept { return focus_wraps_; }
    [[nodiscard]] const bool& owned_focus_wraps() const noexcept { return focus_wraps_; }
    [[nodiscard]] Control::WeakPtr& owned_focused() noexcept { return focused_; }
    [[nodiscard]] const Control::WeakPtr& owned_focused() const noexcept { return focused_; }
    // Whether the layout flush is running, for the derived roots' teardown
    // checks.
    [[nodiscard]] bool layout_flush_running() const noexcept { return laying_out(); }
    // Whether the frame's paint is running: the engines describing, or the
    // frame presenting. Its frames, from the host's paint call down to a
    // paint routine, hold the window as the layout pass's do.
    [[nodiscard]] bool frame_paint_running() const noexcept { return describing_now() || presenting_now(); }

private:
    // Authority over the root's private state (B10). No party is the root's
    // friend by name, the derived roots included (layer order, ruling C):
    // they call the protected primitives above. Every other party, Control
    // and the frame sequence included, reaches the root through one of the
    // named capabilities in src/core/surface_root/access/, each a set of
    // static functions exposing only its group's operations, with its
    // holders and its stale-use rule stated in its header.
    friend class detail::SurfaceTreeAccess;
    friend class detail::SurfaceLifetimeAccess;
    friend class detail::SurfaceScheduleAccess;
    friend class detail::SurfaceRequestAccess;
    friend class detail::SurfaceForwardingAccess;
    friend class detail::SurfaceApplicationAccess;
    friend class detail::SurfaceHostAccess;
    friend class detail::SurfaceResourceAccess;
    friend class detail::SurfaceEngineAccess;
    friend class detail::SurfaceHandleAccess;
    friend class detail::SurfaceHelpAccess;
    friend class detail::SurfaceMouseRuleAccess;
    friend class detail::SurfaceAutomationAccess;
    friend class detail::SurfaceFrameAccess;
    friend struct detail::SurfaceRootLayoutProbe;
    // The root's kept cascades (style resolver; style_rows.hpp,
    // style_place.hpp): made on first use by const resolution calls on the
    // root's thread, hence mutable. The deleter is defined where StyleRows
    // is complete. The style generation they stand on is the segment's
    // (segment_).
    struct StyleRowsDelete final {
        void operator()(detail::StyleRows* rows) const noexcept;
    };
    // Debug poison (callback lifetimes, item 4). The first data member, so
    // destroyed last: its code is the live one until every other member is
    // gone, then the destroyed one. In a debug build require_root_thread and
    // check_access fail fast on a root whose code is not the live one, at
    // the use, instead of reading freed members later. Always present, so
    // the layout does not differ between build types.
    struct RootPoison final {
        static constexpr std::uint32_t alive = 0x5AA5A55AU;
        static constexpr std::uint32_t destroyed = 0x0FF0F00FU;
        std::uint32_t code{alive};
        RootPoison() noexcept = default;
        RootPoison(const RootPoison&) = delete;
        RootPoison& operator=(const RootPoison&) = delete;
        RootPoison(RootPoison&&) = delete;
        RootPoison& operator=(RootPoison&&) = delete;
        ~RootPoison() { code = destroyed; }
    };
    RootPoison root_poison_{};
    // Fails fast when the poison says the root was destroyed (debug only).
    void check_root_poison() const noexcept;
    mutable std::unique_ptr<detail::StyleRows, StyleRowsDelete> style_rows_{};
    // Key and text forwarding to a warm Popup window (Window::
    // forward_input_to_popup_window): while set, dispatch_key and
    // dispatch_text offer each event to it first, and route it here only
    // when the Popup leaves it unhandled. It is the Window's own popup
    // standby, alive as long as the Window, which keeps the forwarded slot.
    detail::PopupInputForward* popup_input_forward_{};
    // How the newest focus change came about, for a control that forwards
    // focus to another tree (SubSurfaceHost): through Tab, Shift+Tab, or
    // anything else (none).
    enum class FocusTraversal : std::uint8_t { none, forward, backward };
    // The first step of the owner's teardown: stops host wakes, so that a
    // post reaching the dispatcher after shutdown is refused by name instead
    // of throwing (DispatcherState::closing).
    void begin_dispatcher_teardown() noexcept;
    // Stops accepting posted work and cancels everything pending: the part
    // of shutdown_dispatcher that concerns the queue. Root thread only: a
    // call on any other fails fast (dispatcher.close_off_root_thread).
    void close_dispatcher() noexcept;

    // The next root's serial; any thread.
    [[nodiscard]] static std::uint64_t next_serial() noexcept;
    std::uint64_t serial_{next_serial()};
    ThreadId root_thread_;
    std::shared_ptr<detail::DispatcherState> dispatcher_state_;
    // The PNG decodes this root asked for in the current turn, sent to the
    // decode queue as one batch at the turn's end (load_png_async_for,
    // drain_posted_work). The root's thread only.
    std::unique_ptr<detail::PictureDecodeHold, void (*)(detail::PictureDecodeHold*) noexcept> held_decodes_{
        nullptr, &detail::destroy_picture_decode_hold};
    // Mutable for the resolver's count of fresh resolutions, made from
    // const reads of a control (SurfaceTreeAccess::note_fresh_resolution):
    // a measure, not a fact of the root.
    mutable Metrics metrics_;
    // Called through detail::CaretBlinkSchedule (the text controls' caret
    // blink): schedule_ui_timer's timer, except that it rests while this
    // window is occluded. It neither ticks nor holds a wake then, so a host
    // that rearms its wake timer on the occlusion transition stops waking
    // at once; when the window is shown again, a deadline already past
    // moves to one interval after that (set_occluded). Throws as
    // schedule_ui_timer does.
    [[nodiscard]] FrameRequestToken schedule_resting_ui_timer(
        Component& owner, FrameInterval interval, FrameTime first_deadline,
        std::function<void(FrameTime)> callback);
    // What a UI timer's request carries from its construction: its marks
    // are written before it is admitted, never through the newest request
    // after the host's schedule wake has run (audit 2026-12-20 Q17-005 d).
    struct UiTimerMarks final {
        bool paced_to_display{};
        FrameInterval requested_interval{};
        bool rests_while_occluded{};
    };
    [[nodiscard]] FrameRequestToken admit_ui_timer(Component& owner, FrameInterval interval, FrameTime first_deadline,
                                                   std::function<void(FrameTime)> callback, UiTimerMarks marks);
    // Called by the motion clock: its single frame request, first due at
    // `first_deadline` and then every motion_frame_interval; with paced
    // display timing, first due at the first refresh after one period before
    // `first_deadline` and then every refresh. Each frame calls the clock's
    // advance with the frame's presentation time; the clock disconnects the
    // request when nothing moves. Throws std::length_error at the request
    // limit.
    [[nodiscard]] FrameRequestToken request_motion_frames(FrameTime first_deadline);
    // Called by the motion clock while only ambient effects run (E7): its
    // request's next frame is due at `deadline`, the earliest effect's
    // (rounded up to the display's grid when the timing is paced), rather
    // than one period after the last.
    void set_motion_frame_deadline(FrameTime deadline) noexcept;
    // Called by AnimationTimer: a UI timer paced to the display. Its period
    // is display_paced_interval(`requested`), its first tick the first point
    // of that period's grid (phased to the display) after now, and its
    // callback receives each frame's presentation time. Throws as
    // schedule_ui_timer does.
    [[nodiscard]] FrameRequestToken schedule_animation_frames(Component& owner, FrameInterval requested,
                                                              std::function<void(FrameTime)> callback);
    // The period a display-paced timer asking for `requested` ticks at: zero
    // asks for every refresh; an interval of at least one refresh rounds to
    // the nearest whole number of refreshes, so that animations of different
    // speeds share frames; a shorter one is one refresh when the timing is
    // paced and is kept, paced by its owner's paints, when it is assumed.
    [[nodiscard]] FrameInterval display_paced_interval(FrameInterval requested) const noexcept;
    // The motion clock's period: the refresh period when paced, else
    // motion_frame_interval.
    [[nodiscard]] FrameInterval motion_frame_period() const noexcept;
    // The time a frame drawn at `now` is shown (next_presentation), never
    // before the last one handed to a frame: `now` while the timing is
    // assumed.
    [[nodiscard]] FrameTime presentation_time_for(FrameTime now) const noexcept;
    // Posts `outcome` to `answer` through this root's dispatcher; a target
    // released by then receives nothing.
    void deliver_request_answer(const std::weak_ptr<SurfaceRequestAnswer>& answer,
                                const SurfaceRequestOutcome& outcome);
    // The current tooltip request (request_tool_tip): its owner, its item
    // ID among the owner's tooltip parts ("request.<id>"), and where its
    // answers go.
    struct ToolTipRequestRecord final {
        std::uint64_t id{};
        std::weak_ptr<Control> owner{};
        std::string item_id{};
        std::weak_ptr<SurfaceRequestAnswer> answer{};
    };
    // Called by the tooltip route: posts `result` for request `id` to its
    // answer target through this root's dispatcher, when `id` is still the
    // current request. Declined, revoked and stale end it.
    void answer_tool_tip_request(std::uint64_t id, SurfaceRequestResult result);
    // Called by the presenter before it raises a visibility change: answers
    // the current request shown or closed when the change is its item.
    void tool_tip_request_changed(const ToolTipEvent& change);
    // The current request is replaced or withdrawn: answers it revoked
    // (unless withdrawn) and forgets it.
    void end_tool_tip_request(bool answer_revoked);
    // Called by Control::set_tool_tip_text: a tooltip that shows the
    // control's text shows the new text, or closes when it is empty.
    void tool_tip_text_changed(Control& control);
    // Called by a control whose part tooltips (Control::tool_tip_items)
    // changed outside a layout: SubSurfaceHost when its sub-surface's
    // requests change.
    void tool_tip_items_changed(Control& control);
    // Called by SubSurfaceHost for a sub-surface's program request: shows
    // `control`'s part `item_id` with `text` below `anchor` (window
    // coordinates), whatever the switches, as show_tool_tip does.
    void show_requested_tool_tip(const Control::Ptr& control, std::string item_id, std::string text, Rect anchor,
                                 stxlib::Optional<std::chrono::milliseconds> duration);
    // Called by RibbonToolTip: while covered, the plain presenter shows no
    // tooltip for `control`'s part `item_id` (empty: the control itself),
    // because the enhanced one describes it. Covers count, so two providers
    // covering one thing both uncover it before it shows again.
    void cover_tool_tip(RuntimeId control, std::string_view item_id, bool covered);
    // Called by the automation's presenter (SurfaceRequestAccess): while a
    // model holds control no tooltip shows, from the pointer, the focus or
    // the program, and one that shows closes at once (MCP round 4: the
    // model's own pointer moves armed them). The text stays readable
    // through the semantics (snapshot, inspect).
    void hold_tool_tips(bool held);
    // dispatch_key's routing, after the paint-lease check.
    bool route_key(KeyEvent event);
    // What the window does with a key no control on `route` handled at the
    // target or bubble phase: accelerators, dialog keys, Tab and F6. With
    // `input_key` (a preview_key_down handler set is_input_key) only the
    // accelerators: the key is the control's, not a dialog key.
    bool finish_unhandled_key(const KeyEvent& event, bool input_key);
    // Raises key_down or key_up (by event.action) on the window, then
    // returns whether a handler handled it; `closed` is set when a handler
    // closed the window. suppress_key_press is remembered for the text.
    bool raise_window_key(const KeyEvent& event, bool& closed);
    // The same on `control`, the focused control.
    bool raise_control_key(Control& control, const KeyEvent& event, bool& closed);
    // The window lost activation: forgets the held keys and raises their
    // releases (key_state_changed, then key_up on the window and on the
    // focused control), each with released_by_deactivation.
    void release_held_keys();
    // A key `from` forwarded elsewhere and got back unhandled (a sub-surface's
    // key return, design note section 4): bubbles from `from`'s parent up,
    // then finish_unhandled_key. False, doing nothing, when `from` is no
    // longer eligible. Root thread only.
    bool resume_unhandled_key(const Control::Ptr& from, KeyEvent event);
    // Called by the tooltip and toast presenters: a one-shot wake at
    // `deadline` on the UI thread, revoked by the token.
    [[nodiscard]] FrameRequestToken request_tool_tip_wake(
        FrameTime deadline, std::function<void(FrameTime)> callback);
    // A one-shot wake at `deadline` on the UI thread, revoked by the token
    // (the tooltip presenter's and the hover wake's common path). With the
    // schedule full it returns an unconnected token and counts
    // MetricsSnapshot::internal_wakes_refused; it does not throw.
    [[nodiscard]] FrameRequestToken request_one_shot_wake(
        FrameTime deadline, std::function<void(FrameTime)> callback);
    // request_one_shot_wake for an ambient effect (ScheduledFrameRequest::
    // ambient): next_settling_wake leaves it out. Ambient wakes share the
    // window's one motion clock: a frame poll runs every one due before the
    // display's next refresh, each at its own deadline, so motions whose
    // steps fall in one refresh share a frame.
    [[nodiscard]] FrameRequestToken request_ambient_wake(FrameTime deadline, std::function<void(FrameTime)> callback);
    // Whether this window has dispatched a pointer event (pointer_location
    // is all zero before one).
    [[nodiscard]] bool pointer_seen() const noexcept;
    [[nodiscard]] FrameTime input_now() const noexcept;
    // Arms or disconnects the hover wake to match the state; the host's own
    // hover (PointerSettings::native_hover) keeps it off.
    void sync_hover_wake();
    void interaction_hover_due(FrameTime now);
    // The hover wake's target (window_interaction.cpp).
    struct InteractionHoverWake;
    // Raises MouseHover on `control` when it is still eligible.
    void raise_mouse_hover(const Control::Ptr& control);
    // One hit test's answer and the state it was taken in (audit N81): one
    // pointer event hit-tests once, and a later step of the same event
    // reuses the answer while nothing that moves a hit has happened since
    // (no layout pass, no dirty mark, no structural change).
    struct PointerHit final {
        Control::Ptr target{};
        Point position{};
        // What the hit was taken for: a touch's hit may differ from a
        // click's at the same point (touch_hit_test).
        PointerSource source{PointerSource::mouse};
        std::uint64_t semantic_generation{};
        std::uint64_t layout_pass{};
        std::uint64_t mutation{};
        bool taken{};
    };
    [[nodiscard]] PointerHit take_pointer_hit(Point position, PointerSource source);
    // `hit`'s target when it was taken at `position` for `source` and is
    // still current; otherwise a new hit test's, kept in `hit`.
    [[nodiscard]] Control::Ptr reuse_pointer_hit(PointerHit& hit, Point position, PointerSource source);
    // The control a touch at `position` selects: the touch target
    // (Control::takes_touch_press) that select_touch_target with
    // touch_scorer (part_shape.hpp, the grown-size law) chooses over the
    // touch index among those whose visible box or owned padding holds the
    // point; hit_test's control where none does. Over a control that is no
    // touch target, a padding reaches only for a target inside it. A click
    // never comes here.
    [[nodiscard]] Control::Ptr touch_hit_test(Point position);
    // The touch index: every touch target in the window, topmost first, its
    // window box cut to what its ancestors show, and its padding
    // (assign_hit_padding). Laid out again only when the layout, the tree or
    // the semantics changed since, and only when a touch asks. A press
    // scores only the targets whose padded box holds it.
    struct TouchIndex final {
        std::vector<HitTarget> targets{};
        std::vector<HitRegion> regions{};
        std::vector<std::weak_ptr<Control>> controls{};
        std::uint64_t semantic_generation{};
        std::uint64_t layout_pass{};
        std::uint64_t mutation{};
        bool built{};
    };
    void lay_out_touch_index();
    // Appends `control`'s touch targets and its descendants', front to
    // back, the boxes cut to `shown` (window units). `parent_frame` as for
    // hit_test_recursive.
    void collect_touch_targets(const Control::Ptr& control, const ScaleFrame& parent_frame, Rect shown);
    // dispatch_pointer's route of one event to its target: preview, target
    // and bubble. Sets `pressed_for_release` to the control a release ends
    // the press of (any button), `target_out` to the event's target, and
    // `click_suppressed` to whether a release's MouseUp (the target phase)
    // set suppress_click, which cancels its clicks (input order rule 3;
    // handled only ends the route). `hit` is
    // the event's hit test so far (the hover's, for a move).
    bool route_pointer(PointerEvent& event, Control::Ptr& pressed_for_release, Control::Ptr& target_out,
                       PointerHit& hit, bool& click_suppressed);
    // Records a primary press in press_trace_ (and on stderr under
    // GUI_FORMS_DIAGNOSTICS=press): `target` null for no_target, `handled_by`
    // the preview handler for preview_handled, else null.
    void trace_press(const PointerEvent& event, const Control* target, const Control* handled_by,
                     PressOutcome outcome);
    // Reports a routed event to the automation's route observer
    // (src/core/host/session/session_directory.hpp), when one is installed.
    void report_route(bool pointer, std::uint8_t action, std::uint32_t code, Point position,
                      const Control* target, bool handled) const noexcept;
    // The latched control for a wheel event of an ongoing scroll gesture,
    // releasing the latch at the gesture's end (wheel_latch_); null to route
    // by hit test.
    [[nodiscard]] Control::Ptr wheel_latch_target(const PointerEvent& event);
    // Touch pans and flings (touch_pan/window_touch_pan.cpp). The target of
    // a touch pan's began wheel: the control settle_touch_action recorded
    // for the pan's dominant axis, else the other axis's, else null (route
    // by hit test).
    [[nodiscard]] Control::Ptr touch_pan_target(const PointerEvent& event) const;
    // A touch-sourced precise wheel was routed: keeps the pan's recent
    // samples and, at its ended, starts the fling from their velocity.
    void note_touch_wheel(const PointerEvent& event);
    // Input that is not the fling's own (a press, a wheel, a touchpad's
    // fingers resting) ends a running fling at once, raising nothing.
    void interrupt_touch_fling(const PointerEvent& event) noexcept;
    // Ends the fling: disconnects its frames, then, when `announce`,
    // dispatches its momentum_ended to the latched control.
    void stop_touch_fling(bool announce);
    // One display-paced frame of the fling (TouchFlingFrame).
    void touch_fling_frame(FrameTime now);
    // The fling's frame target: the window's frame request belongs to the
    // root's schedule, so it never outlives the root it calls.
    struct TouchFlingFrame final {
        SurfaceRoot* root{};
        void operator()(FrameTime now) const;
    };
    // Scroll snap (ScrollSnap). A precise wheel was routed to `target`: at
    // its rest (a momentum_ended, or an ended that no fling follows) asks
    // the controls from `target` to the root for their snap_travel and
    // starts a glide for the first that has one. A touchpad's ended waits
    // scroll_snap_momentum_wait first, since its momentum may follow.
    void note_scroll_rest(const PointerEvent& event, const Control::Ptr& target);
    // Input that is not the glide's own (a press, a wheel) ends a waiting or
    // gliding snap at once, raising nothing.
    void interrupt_scroll_snap(const PointerEvent& event) noexcept;
    // Ends the snap: disconnects its frames, then, when `announce` and the
    // glide moved, dispatches its momentum_ended.
    void stop_scroll_snap(bool announce);
    // One display-paced frame of the snap (ScrollSnapFrame).
    void scroll_snap_frame(FrameTime now);
    struct ScrollSnapFrame final {
        SurfaceRoot* root{};
        void operator()(FrameTime now) const;
    };
    // The target of a gesture event: the captured control, else the latch
    // (a smart_magnify and a began event replace it), else the hit test.
    [[nodiscard]] Control::Ptr gesture_target(const GestureEvent& event);
    // The route's target phase: the raiser of the event's action
    // (on_mouse_down, on_mouse_up, on_mouse_move or on_mouse_wheel) on
    // `target`, whose handled comes back into `event`; returns the
    // arguments' suppress_click. An enter or leave raises nothing here (the
    // hover tracking raises them).
    [[nodiscard]] bool raise_pointer_target(Control& target, PointerEvent& event);
    // Raises the WinForms mouse events that follow one routed pointer
    // event on its target: a release's clicks (Control::on_click and the
    // rest) and the deferred capture change. MouseDown, MouseMove,
    // MouseWheel and MouseUp are the route's target phase (route_pointer).
    //
    // The input order (ADR-003 amendment, 2026-11-12): the clicks come
    // after the MouseUp that completes them, on the control the press
    // began on only (rule 2); none when MouseUp set suppress_click (rule 3); and
    // the rest of them are dropped once a handler disposes or disables the
    // control, opens a modal (the window loses activation or opens a focus
    // scope), loses the capture or closes the window (rule 5).
    // `sequence_breaks` is input_sequence_breaks_ when the dispatch began.
    void raise_mouse_events(const PointerEvent& event, const Control::Ptr& target,
                            const Control::Ptr& pressed_for_release, PointerHit& hit,
                            bool click_suppressed, std::uint64_t sequence_breaks);
    // Whether the derived events of the pointer sequence dispatch_pointer
    // began when input_sequence_breaks_ was `sequence_breaks` may go on to
    // `pressed` (rule 5): the window lives (`presenting` is still the one
    // `lifetime` names), nothing broke a sequence since, and `pressed` is
    // still eligible.
    // raise_mouse_events' part for a release with a target: Click and
    // MouseClick (then on_activate), or DoubleClick and MouseDoubleClick.
    void raise_release_clicks(const PointerEvent& event, Control& target, const Control::Ptr& pressed_for_release,
                              PointerHit& hit, bool click_suppressed, std::uint64_t sequence_breaks);
    // Ends every pointer sequence in progress (rule 5): counts a break and
    // forgets the presses whose release would click.
    void break_pointer_sequences() noexcept;
    [[nodiscard]] bool click_sequence_intact(const Control::Ptr& pressed, std::uint64_t sequence_breaks,
                                             const std::shared_ptr<detail::WindowLifetime>& lifetime,
                                             const Window* presenting) const noexcept;
    // Offers one of those events on `control` to the window's rules before
    // its subscribers (the owner's Q-C5: rules run before the control
    // route). `arguments` is null for Click and DoubleClick. Returns whether
    // a rule consumed it; false without rules.
    bool offer_mouse_rules(detail::MouseRuleEvent event, Control& control, const MouseEventArgs* arguments);
    // Called by HelpProvider: its fallback joins the window's help offers on
    // construction and leaves them on disposal.
    void add_help_fallback(detail::WindowHelpFallback& fallback);
    void remove_help_fallback(const detail::WindowHelpFallback& fallback) noexcept;
    // Called by ApplicationResources for every window sharing it.
    // Shows `theme`, the resources' theme, or the fallback for the window's
    // scheme (scheme_theme).
    void apply_theme(const std::shared_ptr<const Theme>& theme);
    // The theme to show for `application` in the window's color scheme:
    // `application` where it has the variant, else GUI.Forms' own theme,
    // noting theme_fallback_ (and the resources' warning) either way.
    [[nodiscard]] std::shared_ptr<const Theme> scheme_theme(const std::shared_ptr<const Theme>& application);
    // A host's report of the system's settings, as the window's own: for a
    // window joined to an application, the application's, reaching every
    // window joined to it (Application::set_presentation_settings).
    void set_host_presentation(PresentationSettings settings);
    // Makes `shown` the window's theme: no cached raster stands, the
    // backdrop follows it, every control is remeasured, and theme_changed
    // is raised. Nothing where it is already shown. False when a handler
    // it raised destroyed the window.
    [[nodiscard]] bool show_theme(const std::shared_ptr<const Theme>& shown);
    // The shown theme's records in the host's high-contrast palette while
    // high contrast is on and the host reports one, else null
    // (ControlVisualContext::host_high_contrast).
    [[nodiscard]] const HostHighContrast* shown_host_high_contrast() const noexcept;
    // Called by ApplicationResources when the host's high-contrast palette
    // changed: records the change, which the settle applies
    // (apply_host_high_contrast); every part resolves and paints again,
    // taking the records of the new palette as it asks for them (no
    // layout).
    void show_host_high_contrast();
    // At the settle, before any part resolves: after a recorded palette
    // change, the window's theme's records in the resources' palette (or
    // none) are made the ones in force. Nothing otherwise.
    void apply_host_high_contrast();
    // At the settle, before any mark is applied: a hit slop setting recorded
    // by set_hit_slop takes force. Nothing otherwise.
    void apply_hit_slop() noexcept;
    // The application's switch for following the host's color scheme
    // changed (ApplicationResources::set_automatic_colour_scheme): on, the
    // window takes the scheme the host last reported.
    void follow_host_colour_scheme(bool automatic);
    // Called by ApplicationResources before a theme change (P12b): the
    // inline styles of the window's root and overlays compiled again against
    // `theme` (Control::collect_inline_restyles).
    [[nodiscard]] bool collect_inline_restyles(const Theme& theme, std::vector<detail::InlineRestyle>& restyles,
                                               std::vector<ThemeCompileDiagnostic>& diagnostics) const;
    // Installs what collect_inline_restyles collected
    // (Control::commit_inline_restyles).
    static void commit_inline_restyles(std::vector<detail::InlineRestyle>& restyles);
    // An image replaced or removed (invalidation study C7): the controls
    // whose current chunk draws `image` are damaged (replaced: the same
    // commands draw the new pixels) or marked for painting (removed: no
    // chunk replays a dead ImageId), not the whole window.
    void repaint_for_image_replacement(ImageId image);
    void repaint_for_image_removal(ImageId image);
    // Appends to `consumers` every control this root indexes whose current
    // chunk draws `image`.
    void image_consumers(ImageId image, std::vector<Control*>& consumers) const;
    // Resource content every control may show changed: a new light-plane
    // directory (ApplicationResources::set_light_plane_directory: a bake's
    // presence gives a part another aspect and look) or a new locale
    // (ApplicationResources::set_locale: dates and numbers are written
    // anew). Every control of the root and the overlays is measured,
    // arranged and painted again, and the part geometry published after the
    // next layout is the new content's.
    void relayout_for_resource_content();
    // Counts `result` in stale_image_refusals, with its diagnostic line,
    // when it refused `image` as stale_image_id; `operation` names the call.
    void note_image_refusal(std::string_view operation, ImageId image, const ImageLoadResult& result) noexcept;
    // load_png_async's two forms: `owned` says whether `owner` must still
    // be alive and here when the picture arrives.
    void load_png_async_for(std::weak_ptr<const detail::DispatchOwner> owner, bool owned,
                            std::vector<std::byte> encoded, const PictureFitTarget* fit, PngLoaded loaded);
    // Called by ThemeEngine::paint for a part of `control`, which has an
    // inline style, under a theme with rules of its own: the first time,
    // writes W401 to the log and notes it (inline_with_theme_reported).
    void note_inline_with_theme(const Control& control);
    // Called by ThemeEngine::paint for a part painted with a key: makes or
    // updates its record and counts a new record's index fallback. Returns
    // the record's handle, or none when the table has no record for it.
    stxlib::Optional<PartRecordHandle> note_engine_part(const Control& control, const PartKey& key,
                                                     AnatomyStateSet states);
    // Called by Control::report_opaque_cover: marks the cover on the
    // display chunk being recorded, when `control` is recording it into
    // `painter` (RecordingPainter::mark_opaque_cover).
    void note_opaque_cover(const Control& control, const Painter& painter, Rect local) noexcept;
    // Called by paint_part (through detail::specified_part_stored) for a part
    // of `control` painted with `painter`: while the root runs a control's
    // specification and `painter` is its specifying recorder,
    // stores the part as an entry of the recording control's specification
    // and answers true, so that it is not painted now. False otherwise, and
    // past the specification's bound (the part is then painted at once into
    // the recording).
    [[nodiscard]] bool store_specified_part(const Painter& painter, const Control& control, const PartPaint& part);
    // The specification run's notes (specifying_parts_ not null): a cover
    // the routine reported, as an entry at its place (dropped when it cannot
    // be stored: a cover is a saving, never a pixel); and an engine part
    // painted at once. Const and noexcept: called from const and noexcept
    // paint paths; the block they write is the recording control's.
    void note_specified_cover(Rect local) const noexcept;
    void note_specification_painted_at_once() const noexcept;
    // Called by ThemeEngine::paint: the part's raster from its record's
    // cache (EnginePartTable::raster_for), on the paint in progress.
    [[nodiscard]] PartRasterResult engine_part_raster(PartRecordHandle handle, const PartRasterRequest& request);
    // Called by ThemeEngine::paint for a part without a record: a raster
    // for this paint only, assembled from the table's slice references when
    // its primitive slices (EnginePartTable::raster_without_record).
    [[nodiscard]] PartRasterResult engine_unkeyed_raster(const PartRasterRequest& request);
    // Called by ThemeEngine::paint_finish_tiles (cp31): the finish tile held
    // for `key`, or null after queueing it for an idle frame
    // (EnginePartTable::finish_tile) with `waiter`, the part that asked, to
    // be repainted once the queue is painted.
    [[nodiscard]] std::shared_ptr<const PartRaster> engine_finish_tile(PartRecordHandle waiter,
                                                                       const FinishTileKey& key);
    // Called by ThemeEngine::paint (E7r): queues the shared keyframe for
    // `request` to bake in an idle frame (EnginePartTable::
    // queue_idle_keyframe), and keeps an idle frame request while any wait.
    void engine_queue_keyframe(const PartRasterRequest& request);
    // Keeps one engine_idle frame request while the engine has idle work:
    // keyframes, procedural patterns or finish tiles queued (E7r, E10,
    // cp31).
    void arm_engine_idle();
    // Where a part ThemeEngine::paint draws with `painter` lands (E6): the
    // control whose display chunk records it (the control being recorded,
    // which may paint on behalf of `control`, or else `control` itself), the
    // painter's origin in that control's coordinates, and that origin in
    // window coordinates.
    struct EnginePaintPlace final {
        const Control* painted_by{};
        Point origin{};
        Point window_origin{};
    };
    [[nodiscard]] EnginePaintPlace engine_paint_place(const Control& control, const Painter& painter) const;
    // Drawing sub-plan 9 (direct_emission.hpp): where a product the theme
    // engine or the presenter finished, drawn with `painter`, may be written
    // straight to the picture being recorded as an item, with no painter
    // call and no recorded command: the recorder's writer and placement
    // (RecordingPainter::direct_target). No writer when `painter` is not the
    // painter being recorded, while a specification runs (it keeps commands
    // only), or for a picture in the backplane plane (the backplane image's
    // replay, replay_backplane_subtree, draws every backplane-plane chunk
    // from its commands).
    [[nodiscard]] detail::DirectPaintTarget engine_direct_target(const Control& control, const Painter& painter) const;
    // Drawing sub-plan 11 (paint_keeper.hpp): the window's keeper, given to
    // every recorder it makes (RecordingPainter::set_paint_keeper), its
    // budget following the client area and scale (kept_product_budget_for).
    [[nodiscard]] detail::PaintKeeper& paint_keeper();
    // Called by ThemeEngine::paint for a keyed part: what its paint read
    // and where it was drawn (EnginePartTable::note_paint).
    void note_engine_paint(PartRecordHandle handle, std::uint64_t inputs_read, const Control& painted_by,
                           Rect extent);
    // The window's backplane under a part (E9-B): the window's one image,
    // in which the raster of `extent` device pixels whose top-left corner
    // lies at `raster_origin` (window logical units) at `scale`, grown by
    // `margin` device pixels on every side, starts at (`column`, `row`);
    // `origin` is that rectangle's top-left pixel in the window's device
    // pixels and `generation` the backplane's damage generation the image
    // was made at. The paint only borrows: the image is made by the settle
    // (make_window_backplane), never by a paint. `image` is null when none
    // could be made, or at a scale no image was made for.
    struct EngineBackplane final {
        std::shared_ptr<const PartRaster> image{};
        Point origin{};
        std::int64_t column{};
        std::int64_t row{};
        std::uint64_t generation{};
    };
    [[nodiscard]] EngineBackplane engine_backplane(Point raster_origin, DeviceExtent extent, DeviceScale scale,
                                                   std::uint32_t margin);
    // The settle's backplane image (owner, 2026-12-05: paint first, then
    // display; never an empty or partial frame): the window's backplane
    // over the client area grown on every side by the widest margin a reader
    // asks (window_backplane.cpp's backplane_image_pad), at
    // `scale`, made once per backplane generation, extent and scale, after
    // the backplane plane is described (or recorded, on the reference
    // walk) and before anything that reads it is. Its pixels are the
    // window's backplane material and the backplane plane's chunks, and
    // nothing else: no part in the backplane plane reads the backplane
    // (ThemeEngine's samples_backplane, EffectInstance::sample_backdrop),
    // so the order has no cycle. Every reader borrows it at its own place
    // (engine_backplane); none is described twice for it.
    void make_window_backplane(DeviceScale scale);
    // Draws the backplane over `region` into a new image (material, then
    // the backplane plane replayed or composited); null when no raster can
    // hold it or there is no theme.
    [[nodiscard]] std::shared_ptr<PartRaster> make_backplane_image(const BackplaneRegion& region,
                                                                   std::uint64_t& skipped, bool& replayed);
    // Draws the backplane over `region` into `image` (material, then the
    // backplane plane replayed or composited); false without a theme.
    // `whole` is the held image's region, of which `region` is the whole
    // region or a band of its rows: a replay goes through the framebuffer
    // of `whole`, so that a band reuses it.
    bool paint_backplane_into(const BackplaneRegion& region, const BackplaneRegion& whole, const PartRasterView& image,
                              std::uint64_t& skipped, bool& replayed);
    // Makes again, in the held image of `region` (or a copy while another
    // holds it), the whole rows under each damaged rectangle of the
    // backplane plane since it was made (backplane_dirty_), and holds it at
    // the current generation; false, holding nothing new, when it cannot.
    bool remake_backplane_bands(const BackplaneRegion& region);
    // Lets the backplane replay's framebuffer go at the end of a bake: the
    // held image keeps what it drew (window_backplane.cpp).
    void release_backplane_scratch() noexcept;
    // The backplane material's facts as one value: its theme, the context
    // it is drawn in, and, for a material drawing images, the image
    // registry's revision. O(1) but for the material's fills; no tree walk.
    [[nodiscard]] std::uint64_t backplane_facts() const;
    static void mix_backplane_signature(std::uint64_t& hash, std::uint64_t value) noexcept;
    // Whether the backplane plane's draw entries differ between `before`
    // and `after` (refresh_draw_order): a backplane control moved, added,
    // removed, hidden, reordered or clipped anew.
    [[nodiscard]] static bool backplane_entries_differ(std::span<const detail::DrawEntry> before,
                                                       std::span<const detail::DrawEntry> after) noexcept;
    // Damages, or while the engines describe or the image is made keeps
    // for present_backplane_readers, every backplane reader within `damage`
    // (window logical units), or every reader when `damage` is null.
    void queue_backplane_readers(const Rect* damage);
    // Called by ThemeEngine::paint for a keyed part: whether its paint
    // sampled the backplane (EnginePartTable::note_backplane_reader).
    void note_engine_backplane_reader(PartRecordHandle handle, bool reads) noexcept;
    // The backplane's generation (E9-B): advanced when the image's pixels
    // change: its own inputs (theme, activation, transparency, a pattern it
    // drew), or a backplane-plane chunk or its place
    // (make_window_backplane).
    [[nodiscard]] std::uint64_t backplane_generation() const noexcept { return backplane_generation_; }
    // The pointer's window position for the engine's pointer inputs, or
    // none while it is outside the window.
    [[nodiscard]] const stxlib::Optional<Point>& engine_pointer() const noexcept { return engine_pointer_; }
    // Damage by dependency (E6): invalidates the extent of every keyed part
    // reading any of `inputs` (only hot parts when `hot_only`), or reading
    // the published value `name`, on the control that recorded it, and
    // counts it in the metrics.
    void damage_engine_readers(std::uint64_t inputs, bool hot_only);
    void damage_published_readers(std::string_view name);
    // Damage to the backplane plane within `damage` (window logical
    // units) is noted for the settle, which makes again the bands whose
    // pixels changed and damages the readers there (make_window_backplane).
    // With `damage` null the backplane's own inputs changed: the generation
    // advances and every reader is damaged (queue_backplane_readers).
    void damage_backplane_readers(const Rect* damage);
    // After the engine made a procedural pattern (E10): invalidates the
    // extent of every keyed part whose raster drew a fill's ground in its
    // place, or, for made_unrecorded, every control and the backplane.
    void damage_pattern_waiters(PatternGeneration generation);
    // Records `drawer` (the control being recorded, or null) as having drawn
    // a ground awaiting a pattern with no part record.
    void note_pattern_drawer(const Control* drawer);
    // After the engine painted the queued finish tiles (cp31): invalidates
    // the extent of every keyed part that asked for one.
    void damage_finish_tile_waiters();
    // Composites the backplane-plane display chunks of `control` and its
    // subtree, clipped to `clip` (window logical units), into `image`
    // covering `region`; adds the commands skipped to `skipped`.
    void composite_backplane_subtree(const Control::Ptr& control, Rect clip, const BackplaneRegion& region,
                                     const PartRasterView& image, std::uint64_t& skipped) const;
    // The full-fidelity backplane: replays
    // the backplane plane's display chunks, clipped to `covered` (window
    // logical units), over `image`, which covers `region` and already
    // holds the base, through a framebuffer of the window's renderer, with
    // the saves, translations and clips the window paint uses. The
    // framebuffer is of `whole`'s extent, kept between replays; `region` is
    // `whole` or a band of its rows, which alone are written. False,
    // leaving `image` as it was, without a renderer that makes a
    // framebuffer of the exact extent, or for a region that is not such a
    // band.
    [[nodiscard]] bool replay_backplane(Rect covered, const BackplaneRegion& region, const BackplaneRegion& whole,
                                        const PartRasterView& image);
    void replay_backplane_subtree(const Control::Ptr& control, Rect clip, Painter& painter) const;
    struct EngineDamage final {
        std::uint64_t parts{};
        double area{};
    };
    // Invalidates one record's extent on the control that recorded it, if
    // that control is still in this window; returns whether it did.
    bool damage_engine_part(const EnginePartRecord& record, EngineDamage& damage);
    // Follows the pointer for the engine: a move inside the window damages
    // the hot parts reading the pointer.
    void note_engine_pointer(const PointerEvent& event);
    // Called by PartMotion (E7): one of a part's transition values stepped.
    // Its extent repaints on the control that recorded it; when the value
    // settled, the record's motion_unsettled follows its other values.
    void engine_part_moved(PartRecordHandle handle, bool settled);
    // Called by ThemeEngine::paint: the record a handle names, to run its
    // transitions; null when the handle is stale.
    [[nodiscard]] EnginePartRecord* engine_part_record(PartRecordHandle handle) noexcept {
        return engine_parts_.record(handle);
    }
    // Called by ThemeEngine::paint: the window's one assembly slot for a
    // material made for this paint only (forced high contrast). Borrowed
    // within one ThemeEngine::paint_planned call, which is not reentrant,
    // so one slot serves every such part; assembling into it again keeps
    // its vectors' capacity.
    [[nodiscard]] SurfaceMaterial& engine_paint_material() noexcept { return engine_paint_material_; }
    // Called by ThemeEngine::paint: the window's slots for the materials one
    // part's paint lends in place of the one it resolved (an authored
    // ground, the unreflected, frameless and undithered materials, a lifted
    // wash and the washless material), one per kind. Borrowed within one
    // paint_planned call; copying into a slot again keeps its vectors, so a
    // repaint allocates nothing for them (retained mode).
    static constexpr std::size_t engine_run_material_count = 6U;
    [[nodiscard]] SurfaceMaterial& engine_run_material(std::size_t slot) noexcept {
        return engine_run_materials_[slot];
    }
    // Called by the built-in recipe's paint (paint_part_with_built_in_recipe):
    // the window's one slot for a part's recipe with authored colours or the
    // engine's material in place of its own. Copying into it again keeps its
    // materials' vectors, so a repaint allocates nothing for it. Null while
    // lent (a paint within that paint copies into one of its own).
    [[nodiscard]] ControlVisualRecipe* borrow_engine_paint_recipe() const noexcept {
        if (engine_paint_recipe_lent_) {
            return nullptr;
        }
        engine_paint_recipe_lent_ = true;
        return &engine_paint_recipe_;
    }
    void return_engine_paint_recipe() const noexcept { engine_paint_recipe_lent_ = false; }
    // Called by ThemeEngine::paint: the window's assemblies for parts that
    // keep none of their own, reused while their identity holds and
    // replaced in turn (the next index names the entry replaced next). An
    // entry is borrowed within one paint_planned call only.
    [[nodiscard]] std::array<UnkeptPartAssembly, unkept_part_assembly_count>& engine_unkept_assemblies() noexcept {
        return engine_unkept_assemblies_;
    }
    [[nodiscard]] std::size_t& engine_unkept_next() noexcept { return engine_unkept_next_; }
    // Called by ThemeEngine::paint: runs a part's ambient effect on the
    // motion clock, its frames at least `interval` apart, or stops it.
    void run_engine_ambient(PartRecordHandle handle, FrameInterval interval);
    void stop_engine_ambient(PartRecordHandle handle) noexcept;
    // Called by MotionClock: one ambient frame for the record in `slot`
    // with `generation`. Returns false, and repaints nothing, when the
    // record is gone or the part was not repainted since the frame that
    // saw paint `seen`, so that the effect ends; otherwise repaints the
    // part's extent and updates `seen`.
    bool engine_ambient_frame(std::uint32_t slot, std::uint32_t generation, std::uint64_t& seen);
    // Called by MotionClock when ambient effects stop: the part repaints, at
    // its static pose.
    void repaint_engine_part(std::uint32_t slot, std::uint32_t generation);
    // Repaints every part whose last paint had an ambient effect, so that
    // its effect resumes: when the window is shown again, reduced motion
    // ends or the motion switch is turned on.
    void resume_engine_ambient();

    using ControlList = std::vector<Control::Ptr>;
    // Stable identity text to its control: looked up by string_view without
    // building a string (audit N82).
    struct StableIdHash final {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view id) const noexcept {
            const std::size_t result = std::hash<std::string_view>{}(id);
            return result;
        }
    };
    using StableIdMap = std::unordered_map<std::string, Control::WeakPtr, StableIdHash, std::equal_to<>>;
    using OverlayList =
        std::vector<std::shared_ptr<detail::OverlayAttachment>>;
    using AcceleratorList =
        std::vector<std::shared_ptr<detail::AcceleratorAttachment>>;

    struct FocusChangePublication final {
        SurfaceRoot* root{};
        Control::Ptr control;
        bool focused{};
        void operator()() const;
    };
    // After `control` was told it gained focus: each ancestor, innermost
    // first, reveals the innermost control that holds the focus within its
    // content (Control::reveal_focused_descendant). Stops at an ancestor
    // that died or left this root during the walk.
    void reveal_focused(const Control::Ptr& control);
    // Whether the window shows `control` whole: its bounds inside the
    // client area and every ancestor's child viewport. reveal_focused
    // moves nothing for such a control.
    [[nodiscard]] bool shown_whole(const Control& control) const;
    struct FocusScopePublication final {
        SurfaceRoot* root{};
        Control::Ptr owner;
        std::shared_ptr<unsigned char> identity;
        FocusScopeChange change;
        void operator()() const;
    };
    struct PointerCapturePublication final {
        SurfaceRoot* root{};
        Control::Ptr owner;
        PointerCaptureChange change;
        void operator()() const;
    };
    struct ControlAvailabilityPublication final {
        SurfaceRoot* root{};
        Control::Ptr control;
        ControlAvailabilityChange change;
        void operator()() const;
    };
    struct DeferredInputVisitor final {
        SurfaceRoot* root{};
        template <typename InputEvent>
        void operator()(InputEvent&& event) const;
    };

    void attach_subtree_state(const Control::Ptr& control,
                              const Control::WeakPtr& parent,
                              ControlList& attached);
    void detach_subtree(const Control::Ptr& control);
    // False when application code it ran (on_detaching_from_window)
    // destroyed the window: nothing more of it is touched.
    [[nodiscard]] bool detach_subtree_state(const Control::Ptr& control,
                              ControlList& detached);
    // The backstop for a control destroyed while still attached (owner,
    // 2026-11-05), called from ~Control: the window forgets it and every
    // descendant still attached here. That covers its control-table slot,
    // its engine part records, its motion values, its containing-block
    // entries, and its window, root and dispatcher links. No lifecycle
    // notification runs, since the control is being destroyed.
    // Registries that observe weakly (focus, hover, capture, stable IDs)
    // expire on their own. A settle or paint walk in progress stays valid:
    // it reads each slot again by index, and a released slot answers null.
    void forget_destroyed_subtree(Control& control) noexcept;
    void dispose_subtree(const Control::Ptr& control) noexcept;
    // dispose_subtree's steps, which call application code and allocate:
    // dispose_subtree runs them behind the fail-fast gate.
    void dispose_subtree_steps(const Control::Ptr& control);
    void revoke_interaction_for_subtree(const Control::Ptr& control,
                                        bool notify_focus);
    void close_focus_scopes_for_subtree(const Control::Ptr& control);
    bool end_focus_scope(
        FocusScopeId scope, FocusScopeCloseReason reason,
        const Control::Ptr& notification_owner);
    void revoke_focus_scopes_for_subtree(const Control::Ptr& control) noexcept;
    // Builds without NDEBUG: audits each semantic snapshot against the role
    // contracts (gui_forms/semantics/contracts) and writes each defect not
    // yet reported by this window to standard error, once.
    void report_contract_defects(const SemanticSnapshot& snapshot);
    // The candidates a focus successor is taken from (focus_successor_
    // proposed): every Tab stop of the traversal root in tab order, the
    // removed subtree left out, and where it stood.
    struct SuccessionWalk final {
        ControlList candidates{};
        std::size_t removed_at{};
        bool removed_seen{};
    };
    // Focus was revoked from `focused` inside `removed`: keeps its place in
    // tab order for the next settle. Calls no application code.
    void plan_focus_succession(const Control::Ptr& removed, const Control::Ptr& focused);
    void collect_succession_candidates(const Control::Ptr& control, const Control::Ptr& removed,
                                       SuccessionWalk& walk) const;
    // Whether `control` may take focus as a successor now: live, in this
    // window, eligible, focusable and allowed by the active scope.
    [[nodiscard]] bool succession_target(const Control::Ptr& control) const;
    // The settle's focus step: raises focus_successor_proposed and moves
    // focus; false when the window did not survive it.
    [[nodiscard]] bool settle_focus_succession();
    // Whether closing a subtree's overlays keeps the passive ones (opened
    // without an enabled owner): a disabled owner keeps them, a hidden or
    // detached one does not.
    enum class PassiveOverlays : std::uint8_t { close, keep };
    void close_overlays_for_subtree(const Control::Ptr& control, PassiveOverlays passive) noexcept;
    void close_overlay(detail::OverlayAttachment& overlay) noexcept;
    // close_overlay's last step, behind its fail-fast gate: the closed
    // event through the owner's keyed change, or at once.
    [[nodiscard]] bool publish_overlay_closed(const Control::Ptr& owner,
                                const std::shared_ptr<detail::OverlayAttachment>& attachment);
    // The overlays owner sits inside: 0 in the root's tree, one more per
    // overlay; stops counting past maximum_overlay_depth.
    [[nodiscard]] std::size_t overlay_depth_of(const Control::Ptr& owner) const noexcept;
    void close_accelerator(detail::AcceleratorAttachment& accelerator) noexcept;
    [[nodiscard]] bool dispatch_accelerator(const KeyEvent& event,
                                            bool preemptive);
    [[nodiscard]] bool focus_allowed_by_active_scope(
        const Control::Ptr& control) const noexcept;
    [[nodiscard]] std::vector<Control::Ptr> focus_candidates(
        const Control::Ptr& scope_root) const;
    static bool tab_order_less(const Control::Ptr& left,
                               const Control::Ptr& right) noexcept;
    void collect_focus_candidates(const Control::Ptr& control,
                                  ControlList& result,
                                  bool focusable_only) const;
    void collect_mnemonic_candidates(const Control::Ptr& control,
                                     const Control::Ptr& root,
                                     char32_t character,
                                     ControlList& result) const;
    void validate_children_recursive(const Control::Ptr& parent,
                                     const Control::Ptr& container,
                                     ValidationConstraints constraints,
                                     bool& accepted);
    [[nodiscard]] bool validate_focus_transition(
        const Control::Ptr& previous, const Control::Ptr& destination,
        AutoValidate mode);
    void change_pointer_capture(const Control::Ptr& control,
                                std::uint64_t pointer_id,
                                bool revoked);
    // Marks `control` as the pointer's hovered control or not, and repaints
    // it when its anatomy declares a hot state, so that a
    // control drawing hot from its anatomy states needs no hover code.
    void set_pointer_over(Control& control, bool over);
    // Forgets the hovered control, if any, without events or repaint: the
    // pointer left the window, or the control left the interaction.
    void forget_hover();
    void on_eligibility_changed(const Control::Ptr& control);
    // As on_eligibility_changed, for a control just disabled: its passive
    // overlays stay open.
    void on_enabled_withdrawn(const Control::Ptr& control);
    // `control` was just enabled or shown: focus the root's withdrawal took
    // from inside it comes back (restore_focus) if nothing holds focus.
    void on_eligibility_restored(const Control::Ptr& control);
    // Remembers the focused control when the root's withdrawal (disable or
    // hide) is about to take its focus.
    void remember_withdrawn_focus(const Control::Ptr& control);
    void on_hit_test_transparency_changed(const Control::Ptr& control);
    void publish_control_availability(Control& control);
    void register_subtree(const Control::Ptr& control);
    void validate_subtree_registration(const Control& control) const;
    void collect_subtree_registration(
        const Control::Ptr& control, ControlList& controls,
        std::unordered_set<std::string>& local_ids);
    void unregister_subtree(const Control::Ptr& control);
    // `damages` false (stage C, 2.9: an items-moved mark after a scroll
    // copy) marks paint without adding the control's paint bounds to the
    // damage at the settle.
    void mark_dirty(Control& control, Dirty dirty, bool damages = true);
    // A layout requested of `control` (`dirty` holds Dirty::layout): the
    // trace, the window's layout flag and the layout liveness reports.
    void note_layout_request(Control& control, Dirty dirty);
    void mark_paint_dirty(Control& control, Rect local_damage);
    void mark_subtree_dirty(Control& control, Dirty dirty,
                            detail::tracker::StateOnlyMark states_only = detail::tracker::StateOnlyMark::none);
    // A change of the text class factors in `changed` (bit n for TextClass
    // n; gui-study item 29): every control of `control`'s subtree that read
    // a changed class (Control::reads_text_class) is measured again; the
    // others keep their layout.
    void mark_text_class_readers(Control& control, std::uint8_t changed);
    // A change of the window's media that lays nothing out (a colour scheme
    // switch): every control of `control`'s subtree whose font or
    // arrangement answers a rule may change is recorded
    // (Control::record_media_change) and its style marked, so its settle
    // decides from the final state whether it is measured again. The others
    // take only the switch's style mark.
    void record_media_readers(Control& control);
    // A content region of `control` noted its first pending item since its
    // last gather (Control::request_content_gather): the control is
    // gathered after the next layout and a paint is requested. May throw
    // (the pending list's growth) before anything changes.
    void note_content_gather(Control& control);
    // The region gathers (property-capabilities study, flush step 3): after
    // layout, each live control noted since the last gather turns its
    // regions' pending items into damage at their final geometry
    // (Control::gather_content_regions); the damage is then settled. Not
    // reentrant: a gather that notes again is gathered at the next flush.
    void gather_content_regions();
    // Does the bookkeeping owed by the touches since the last settle (M0.2)
    // and clears their table bits: ancestors' subtree flags, layout
    // ancestors and suspended-layout notes, damage at the controls' bounds
    // as they are now, and the requested damage area. A write only touches
    // (mark_dirty, mark_paint_dirty, mark_child_layout_slot); every read of
    // settled state settles first: a layout pass, a paint, taking damage,
    // the metrics, a detach, a resize and a control's dirty, subtree-dirty,
    // layout-transaction and measure reads. Inside a layout pass or a paint
    // a touch settles at once, as the flush is already reading. Reentry
    // (a virtual asked during the settle reading a control's flags) returns
    // at once; the touch it would see is the one being settled.
    void settle_dirty();
    // Clears Dirty::semantics and Dirty::accessibility on every control of
    // `roots`' trees: the window's semantic snapshot reached its stable pass
    // over them.
    void clear_semantic_dirt(const std::vector<Control::Ptr>& roots) noexcept;
    // semantic_author_diagnostic_count's check of a converged snapshot.
    void diagnose_focused_semantics(const SemanticSnapshot& snapshot);
    // The named settle for a control's reads: `marks`
    // settles the pending touches on the root's thread, and off it does
    // nothing but count a wrong-thread rejection (a mark read from another
    // thread returns the stored value, never changing the root's state);
    // `geometry` is the layout read barrier, ensure_layout(true); and
    // `layout_now` lays out now, ensure_layout(false). Reached only through
    // SurfaceTreeAccess::settle_for_read. It writes no resolutions: the
    // controls owing theirs keep resolve_owed until the window area's frame
    // sequence takes the slots (through the frame capability) and writes
    // them; a read before then takes a current entry or resolves fresh
    // (MetricsSnapshot::fresh_resolutions).
    void settle_for_read(detail::ReadSettle kind);
    // Whether a touch is waiting for settle_dirty.
    [[nodiscard]] bool settle_pending() const noexcept;
    // One control's owed bookkeeping (settle_dirty's body).
    void settle_touch(Control& control, detail::tracker::PendingTouch owed);
    // The settle's decision whether the style writes recorded on `control`
    // owe a layout (Control::settle_style_layout); a layout owed is added
    // to `owed` and marked as mark_dirty marks one.
    void settle_style_layout(Control& control, detail::tracker::PendingTouch& owed);
    // Marks for layout every control below `root` whose lengths use `rem`
    // (Control::uses_root_font_units), after the root's font moved.
    void mark_root_font_users(Control& root);
    // Marks for layout every control of `root`'s tree, `root` included,
    // whose lengths use `dpx` (Control::uses_device_pixel_units), after
    // the surface's scale moved: a physical length's logical size is
    // 1 / scale per device pixel.
    void mark_device_pixel_users(Control& root);
    // One control marked for layout as a write marks it (mark_dirty): the
    // control, the subtree flags up to the root, and the ancestors its size
    // reaches.
    void mark_unit_user(Control& control);
    // A subtree mark's settle: every control of the subtree takes `kinds`
    // (apply_subtree_dirty, which also forgets the descendants' touches it
    // covers), the ancestors' flags and suspended notes, the layout
    // ancestors, and the requested damage area.
    void settle_subtree(Control& control, Dirty kinds,
                        detail::tracker::StateOnlyMark states_only = detail::tracker::StateOnlyMark::none);
    // Whether an ancestor of `control` has a pending subtree mark covering
    // `kinds`, so the control's own subtree mark is redundant.
    [[nodiscard]] bool covered_by_pending_subtree(const Control& control, Dirty kinds) const;
    // The damage of a control whose visual bounds changed from `old_bounds`
    // to `new_bounds` (window coordinates) in an arrange: the whole of both
    // when `escalate` (its paint depends on its size) or its origin moved,
    // else the exposed strips. `relaid` holds the resized axes the control
    // registered as moving its children (Control::layout_resize_response);
    // its children damage themselves as they are arranged, so the policy
    // here does not read it yet. The one seam for resize damage policy (the
    // hot-paths worker's strip rules).
    void damage_resized(Control& control, Rect old_bounds, Rect new_bounds, bool escalate,
                        ResizeAxes relaid);
    // Marks for measure the controls a client-size change reaches (see
    // Window::resize): `control`, and below it each child whose parent
    // requests no extent on a changed axis.
    // The surface side of a client resize, called by resize_surface: damages
    // the exposed strips and edge bands (or the whole window when its base
    // depends on its size), marks the root's layout slot and the measure the
    // new size reaches.
    void apply_client_resize(Rect old_bounds, Rect new_bounds, bool width_changed, bool height_changed);
    void mark_resized_measure(Control& control, bool width_reaches, bool height_reaches);
    void apply_subtree_dirty(Control& control, Dirty dirty,
                             double& requested_damage_area, detail::tracker::StateOnlyMark states_only);
    // The decision of a state mark, made once at the settle from the
    // control's final state; `source` is the states-only
    // subtree mark it came with (none for the control's own state mark).
    // For a type that follows (follows_enablement for an enablement mark)
    // with a current, presentable specification no other mark touched: the
    // states and geometry reports are sampled once; unchanged from what the
    // specification was written under, nothing happens (true); a variant
    // remembered for the new framework key and states is made current with
    // a presenting mark (true); else the current specification is to be
    // remembered and false is answered. Any other control: false. On false
    // the caller makes the paint mark. Under published checking a variant
    // is never made current, and unchanged states run the routine too, its
    // specification compared with the current one.
    [[nodiscard]] bool settle_states(Control& control, detail::tracker::StateOnlyMark source);
    // Before a variant is made current: the control's theme content effect
    // is refreshed, and the damage its old reach spread over is added when
    // the reach moved.
    void refresh_presented_effect(Control& control);
    // A new layout slot for `control`. `moved_only`: the slot keeps its
    // size, so the control's layout inputs are unchanged and the pass
    // places it at the new origin without calling its arrange (its subtree
    // is reached, its own arrange mark is not set).
    void mark_child_layout_slot(Control& control, bool moved_only = false);
    // A scroll moved `scroller`'s placed content by `moved` (a translation,
    // ScrollableControl::translate_scrolled_children): the copy of its
    // viewport's pixels is owed to the settle, where the layout pass reaches
    // the scroller and records the copy (request_scroll_copy), or repaints
    // the scroller when the copy is refused or the scroller was arranged in
    // the same pass. Moves before the settle add up.
    void owe_scroll_copy(Control& scroller, Point moved);
    // The owed copy of `scroller`, taken by the layout pass as it reaches it.
    void take_owed_scroll_copy(Control& scroller, bool arranged);
    void change_paint_plane(Control& control, PaintPlane plane);
    void add_damage(Rect damage, PaintPlane plane);
    // Damages, in every plane, what differs between two rectangles with one
    // origin: the strips of the larger extent past the smaller, on each
    // axis that changed, widened inward by `band` logical units on that
    // axis (the reach of a border or corner at the moving edge,
    // surface_material_resize_band). A resize that keeps the pixels both
    // cover, away from the moving edges.
    void add_resize_strip_damage(Rect before, Rect after, double band);
    // Whether `control`'s pixels inside its old extent stay right when its
    // size alone changes: paint_depends_on_size false, no visual outsets, owned
    // decorations or size-dependent authored surface.
    [[nodiscard]] bool keeps_pixels_on_resize(const Control& control) const noexcept;
    void request_paint_wake() noexcept;
    // Asks the host for a present with no frame (a focus ring that moved
    // outside one): the paint wake, marked so that a take_damage before it
    // is answered opens no frame. take_band_presentation, which answers it,
    // clears the mark, and so does any other wake asked before. Nothing when
    // a wake is owed already: its collection takes the ring's pieces. Never
    // throws.
    void request_present_wake() noexcept;
    // Whether the wake owed asked for a present alone, with nothing owed to
    // a frame. Reads the mark only.
    [[nodiscard]] bool present_wake_alone() const noexcept;
    // Calls the schedule wake handler (set_schedule_wake_handler) unless a
    // poll is running or a wake is already owed. Never throws.
    void request_schedule_wake() noexcept;
    void acknowledge_paint_wake_if_damage_drained() noexcept;
    // The paint lease's state, derived from the facts each time (in paint,
    // a change during render, occlusion, what is owed, the revisions), so
    // it can never report a queued paint with nothing to paint.
    [[nodiscard]] PaintLeaseState paint_lease_state() const noexcept;
    // A semantic action that arrived during paint. `owner` is zero for one
    // named by stable identity alone; otherwise it is the publishing
    // control's runtime identity and `stable_id` the virtual child (empty for
    // the control's own node).
    struct DeferredSemanticInput final {
        std::string stable_id;
        SemanticAction action{SemanticAction::focus};
        std::string value;
        RuntimeId owner{};
    };
    // The attached control, in the root tree or an overlay, with runtime
    // identity `control`, or empty.
    [[nodiscard]] Control::Ptr find_runtime_control(RuntimeId control) const;
    // Whether a semantic action may reach `control` under the active focus
    // scope: no scope contains focus, `control` lies inside the scope, or it
    // lies in an overlay whose owner does (the reach of the stable-identity
    // overload's virtual-child search).
    [[nodiscard]] bool semantic_scope_reaches(const Control::Ptr& control) const;
    // The control the semantic tree is restricted to: the root of the
    // innermost active scope that contains focus and does not lie in a
    // transient overlay (OverlayOptions::transient), or empty for the whole
    // tree. A dialog hides what is behind it; a menu, drop-down or picker is
    // not modal, so the window (or the dialog) it opened over stays in the
    // tree beside it. Actions keep to the active scope all the same
    // (semantic_scope_reaches), as the user's keys do.
    [[nodiscard]] Control::Ptr semantic_scope_root() const;
    // Whether `action` collapses `control`, the owner of the overlay that
    // holds the active scope: the one action a control outside the scope
    // takes, since it closes the menu or drop-down it opened.
    [[nodiscard]] bool collapses_active_overlay(const Control::Ptr& control, SemanticAction action) const;
    // Appends the drag engine's live region to a snapshot.
    void append_drag_announcements(SemanticSnapshot& snapshot) const;
    using DeferredInput = std::variant<
        PointerEvent, KeyEvent, TextInputEvent, DragEvent,
        DeferredSemanticInput, HostRelativeMotionEvent, GestureEvent>;
    [[nodiscard]] bool defer_input(DeferredInput input);
    void schedule_deferred_input_drain() noexcept;
    void drain_deferred_input();
    void abandon_deferred_input() noexcept;
    void abandon_deferred_drag() noexcept;
    // Adds the damage of `control` and every descendant whose paint bounds
    // leave the control's (audit N80): the descendants are placed from the
    // control's origin passed down, not by walking each one's ancestors.
    // Each descendant's damage grows by the content-effect reaches above it
    // (effect_reach_above), accumulated down the walk in `parent_reach`,
    // the reach above and at `parent`.
    void add_subtree_damage(const Control::Ptr& control);
    void add_descendant_damage(const Control& parent, const ScaleFrame& parent_frame, Rect covered,
                               double parent_reach);
    void ensure_layout(bool read_barrier);
    // The settle's scale step: Control::on_scale_settled on every control of
    // the tree and its overlays, once per scale change, before layout;
    // false when the window did not survive the application code it ran.
    [[nodiscard]] bool settle_scale_change();
    // The bodies of the frame entries (shadow frames, ShadowFrameCall): each
    // entry opens its frame, calls its body and marks the frame returned.
    bool dispatch_pointer_in_frame(PointerEvent event);
    bool dispatch_key_in_frame(KeyEvent event);
    // Relative pointer mode's part of the pointer and key paths
    // (relative_pointer/window_relative_pointer.cpp): true when the mode
    // took the event (a sample, or Escape), so routing stops.
    bool relative_pointer_takes_pointer(const PointerEvent& event);
    bool relative_pointer_takes_key(const KeyEvent& event);
    // Ends the mode when `control`'s subtree holds its owner (detached), or
    // when focus moved to `focused` outside the owner (focus_lost), or when
    // a focus scope rooted at `scope_root` opens without the owner (modal).
    void end_relative_pointer_for_subtree(const Control::Ptr& control);
    void end_relative_pointer_for_focus(const Control::Ptr& focused);
    // Focus moving to `focused`, outside the open composition's control:
    // the composition ends here (its control keeps the marked text as
    // typed, TextEditingEngine::end_composition) and the host is told to
    // end its own, sending nothing more (HostServices::end_composition).
    void end_composition_for_focus(const Control::Ptr& focused) noexcept;
    void end_relative_pointer_for_scope(const Control::Ptr& scope_root);
    // False when a handler destroyed the window (call_out.hpp).
    [[nodiscard]] bool raise_relative_sample(const Control::Ptr& owner, RelativePointerEventArgs& arguments,
                                             Point window_position);
    // Tells the host the mode (active) or gives the pointer back; false
    // when the host refused an active request.
    bool apply_relative_pointer_to_host(bool active);
    [[nodiscard]] bool over_release_region(Point window_position) const noexcept;
    // Where a confined pointer stays and a locked one's virtual position
    // moves: the owner's bounds grown to cover every release region, within
    // the window, so the shell's regions stay reachable.
    [[nodiscard]] Rect relative_pointer_area(const Control& owner) const;
    void suspend_relative_pointer(Point window_position);
    void resume_relative_pointer();
    bool dispatch_text_in_frame(TextInputEvent event);
    DragDispatchResult dispatch_drag_in_frame(DragEvent event);
    // The overlays' roots now, held: what a walk that runs application code
    // iterates instead of overlays_ (audit M3).
    [[nodiscard]] ControlList overlay_roots_now() const;
    void flush_layout_in_frame();
    void leave_update_scope();
    void flush_if_outermost();
    [[nodiscard]] std::vector<Control::Ptr> route_to(const Control::Ptr& target) const;
    [[nodiscard]] Control::Ptr drop_target_at(Point position);
    [[nodiscard]] DragDispatchResult route_drag(const Control::Ptr& target,
                                                DragEvent event);
    // `parent_frame` is the frame `control`'s parent places its children
    // through (parent_frame_of), passed down the descent so that no level
    // walks its ancestors (audit N83).
    // Whether `window_position` lies on one of `control`'s overlay hit
    // rectangles (Control::overlay_hit_rectangles), placed by `local_frame`.
    [[nodiscard]] bool overlay_hit(const Control& control, const ScaleFrame& local_frame, Point window_position) const;
    [[nodiscard]] Control::Ptr hit_test_recursive(const Control::Ptr& control, const ScaleFrame& parent_frame,
                                                  Point window_position) const;
    TouchIndex touch_index_{};
    // Paints the window's backplane into one painted rectangle of the
    // candidate, in a copy group when the window starts clear.
    void paint_backplane_rectangle(Painter& candidate, Rect rectangle,
                                   const SurfaceMaterial& backplane, bool starts_clear);
    // The frame batch (the draw engine, D-3). The frame's walk appends its
    // items in drawing order (batch_chunk, batch_group_begin and _end); what
    // the window draws itself is emitted by the emit_ calls, each of which
    // either records it into a window chunk and appends that (`direct`
    // null) or, on a frame that takes the transaction (`direct` the
    // frame's recording), executes the items pending into `direct` and
    // draws the piece straight into it, as before the batch. flush_frame_
    // batch executes the pending items through Painter::draw_frame and
    // counts what they replayed.
    void begin_frame_batch() noexcept;
    void batch_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk, const ScaleFrame& frame, Rect clip,
                     Rect local_clip);
    void batch_window_chunk(const std::shared_ptr<const detail::DisplayChunk>& chunk);
    void batch_group_begin(Rect clip, const PaintGroup& group, bool clipped);
    void batch_group_end();
    void flush_frame_batch(Painter& painter);
    // The frame batch's items released (their chunks with them) once the
    // pass or capture is over.
    void end_frame_batch() noexcept;
    void emit_backplane(Painter* direct, Rect rectangle, const SurfaceMaterial& backplane, bool starts_clear);
    [[nodiscard]] bool emit_wash_begin(Painter* direct, Rect bounds);
    void emit_wash_end(Painter* direct);
    void emit_veil(Painter* direct, std::span<const Rect> painted);
    void emit_band(Painter* direct, std::span<const Rect> painted);
    // The focus ring over the overlay plane (gui-study item 26;
    // surface_root_focus_ring.cpp), recorded each frame it draws, as the
    // veil is: nothing while no ring shows. For a capture, and for the
    // paint of a window whose raster holds the band; every other window
    // composes the ring as it presents (compose_focus_ring).
    void emit_focus_ring(Painter* direct, std::span<const Rect> painted);
    // Drawing sub-plan 9: the window's pieces as chunks whose lists the
    // window writes itself, with no recorder, no painter call and no
    // recorded command (surface_root_direct_items.cpp). Null where a piece
    // needs the painter (a backplane material that does not bake, a
    // textured band): the emit_ call then records it as before.
    [[nodiscard]] std::shared_ptr<const detail::DisplayChunk> backplane_items_chunk(Rect rectangle,
                                                                                const SurfaceMaterial& backplane,
                                                                                bool starts_clear);
    [[nodiscard]] std::shared_ptr<const detail::DisplayChunk> veil_items_chunk(std::span<const Rect> painted);
    [[nodiscard]] std::shared_ptr<const detail::DisplayChunk> band_items_chunk(std::span<const Rect> painted);
    // The scale a window chunk is recorded at: a capture's, else the
    // window's.
    [[nodiscard]] double window_recording_scale() const noexcept;
    // Draws the backplane material over the window: its kept kernel raster
    // (baked again when the material, size or scale changed), else its
    // layers (paint_surface_material).
    void paint_backplane_material(Painter& candidate, Rect window_bounds,
                                  const SurfaceMaterial& backplane);
    // Bakes the backplane material over the window (or keeps the bake held
    // for the same material, size and scale): the bake, or null for a
    // material that does not bake (painted as layers). Valid until the next
    // bake.
    struct BakedBackplane;
    [[nodiscard]] const BakedBackplane* bake_backplane(Rect window_bounds, const SurfaceMaterial& backplane);
    // The last plane in which a control covers the whole of `rectangle`
    // (find_paint_cover, `path` its scratch), or paint_plane_count.
    [[nodiscard]] std::size_t covering_plane(Rect rectangle, bool explicit_request,
                                             std::vector<Control::Ptr>& path) const;
    // Paints plane `index` of one painted rectangle (plane_paint_bounds),
    // from the control that covers it there when one does; `path` is
    // scratch.
    void paint_plane_rectangle(std::size_t index, Rect rectangle, bool explicit_request,
                               std::vector<Control::Ptr>& path, std::uint64_t& visited_nodes,
                               std::uint64_t& painted_controls, std::uint64_t& consumed_invalidations,
                               std::uint64_t& chunks_rebuilt, std::uint64_t& chunks_reused);
    // The control painted last in `plane` whose current display chunk
    // leaves every device pixel of `damage` opaque (its opaque cover hint),
    // looking in `control`'s subtree as paint_recursive(control) paints it.
    // When there is one, appends the path to it, `control` first.
    [[nodiscard]] bool find_paint_cover(const Control::Ptr& control, const ScaleFrame& parent_frame, Rect damage,
                                        PaintPlane plane, std::vector<Control::Ptr>& path) const;
    // Paints `damage` in `plane` as paint_recursive(path.front()) would,
    // from path.back() on: what it paints before path.back() lies beneath
    // that control's opaque cover (find_paint_cover).
    void paint_from_cover(std::span<const Control::Ptr> path,
                          Rect damage,
                          PaintPlane plane,
                          std::uint64_t& visited_nodes,
                          std::uint64_t& painted_controls,
                          std::uint64_t& consumed_invalidations,
                          std::uint64_t& chunks_rebuilt,
                          std::uint64_t& chunks_reused);
    // Records `control`'s chunk for `plane` afresh on the reference path
    // (retained presenting off) and for a capture at another scale, as
    // paint_recursive does before replaying it: into its retained chunk,
    // clearing its paint dirt and counting it (chunks_rebuilt,
    // consumed_invalidations), or, when `transient`, into `transient_chunk`
    // alone. False when a callback detached or moved the control.
    [[nodiscard]] bool record_display_chunk(const Control::Ptr& control, Control* retained_parent,
                                            const ScaleFrame& local_frame, PaintPlane plane, Rect logical_bounds,
                                            bool transient, bool invalidated,
                                            std::shared_ptr<const detail::DisplayChunk>& transient_chunk,
                                            std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt);
    // The describe engine's step: runs the
    // control's paint routines in a specification run (its retained
    // specification written, parts stored, not painted), then records its
    // chunk from that specification (present_from_specification), or, when
    // the run stored no part and kept no material as a call, finishes the
    // run's own recording as the chunk. Same contract as
    // record_display_chunk's non-transient path. Its inputs are the
    // control's own: the recording is at the surface's
    // scale times `frame_scale`, in its own coordinates over
    // `logical_bounds`. Whether a routine removed it is one comparison of
    // its slot (index and generation) with the one read before the first
    // routine: a detach or a reparent releases the slot. The recorders are
    // the engine's two (EngineRecorders), reset for each run.
    // Whether a description's regions are explicit ones already placed, so
    // that collect adds nothing: every paint mark since the last description
    // was localized (`area`, the union of their rectangles, in the control's
    // coordinates), or the only change was a scroll copy's (its bands
    // damaged when it was accepted), or the only cause was a new committed
    // size (the arrange damaged the resize: damage_resized's strips for a
    // control that keeps its pixels, its old and new visual bounds
    // otherwise). Set by specify_display_chunk.
    struct ExplicitRegions final {
        bool localized{};
        bool scroll_copied{};
        bool resized{};
        Rect area{};
    };
    [[nodiscard]] bool specify_display_chunk(Control& control, double frame_scale, PaintPlane plane,
                                             Rect logical_bounds, bool invalidated,
                                             std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt,
                                             ExplicitRegions& explicit_regions);
    // Records `control`'s chunk from its retained specification at
    // `local_frame`'s scale, under `generation`: the routine's own commands
    // replayed as painter calls, each part painted through the engine for
    // its subject, each cover reported at its place; caches inherited from
    // the control's current chunk. Runs no control code.
    // The presenting mark: `control` is recorded again from
    // its retained specification at the next frame, its routines not run,
    // and `local_damage` (its coordinates; empty: its paint damage bounds) is
    // damaged now. With retained presenting off, or for a control whose
    // specification cannot be presented again (none yet, no part entry, or
    // an engine part painted at once in it), the paint mark it stands for:
    // invalidate(local_damage), or invalidate(Dirty::paint) for empty damage.
    void mark_present_again(Control& control, Rect local_damage);
    // A state mark: `control`'s published states may have
    // changed (Control::invalidate_states, the framework's pointer over,
    // focus and focus cue). Recorded on its slot's pending touch, the frame
    // woken; nothing is sampled or decided until the settle
    // (settle_states).
    void mark_states(Control& control);
    // After a run of `control`'s routines: its
    // geometry reports are sampled again, and when its outsets moved (a
    // routine that attaches an effect, ProgressBar's) the union of its
    // visual bounds under the old and the new outsets is damaged.
    void resample_reports_after_routine(Control& control);
    // The presenting services,
    // which part painting reaches through the segment's header.
    void recording_report_cover(const Control& control, const Painter& painter, Rect local) noexcept override;
    [[nodiscard]] double recording_surface_scale() const noexcept override;
    [[nodiscard]] engine_light::LightPlaneRaster* recording_light_raster(const Control& control,
                                                                          std::string_view part) override;
    [[nodiscard]] bool specification_open_item_piece(const Painter& painter, const PartItemIdentity& identity, Rect row,
                                                  bool& kept) override;
    [[nodiscard]] bool specification_keep_item_piece(const Painter& painter) noexcept override;
    void specification_close_item_piece(const Painter& painter) noexcept override;
    // Control::mark_items_moved: a paint mark of `control`,
    // in whose specification the rows it specified before may be kept, when
    // no other paint mark comes before it.
    void mark_items_moved(Control& control);
    // Control::scroll_content's copy moved `control`'s pixels (stage C,
    // 2.9), and the bands it exposed are marked while `scroll_bands_`
    // names it (not counted as row changes).
    void note_scroll_copied(Control& control);
    const Control* scroll_bands_{};
    // The three engines' state (E-1; tracker::DescribeState,
    // tracker::ShownBit): `control`'s description owed, this frame or the
    // next (describe_timing; a control this root does not index changes
    // nothing).
    void note_describe_owed(const Control& control) noexcept;
    // The kept draw order (D-2; DrawEntry, DrawHot), brought up to date in
    // prepare_frame after layout (refresh_draw_order) by one of two paths:
    // - mark_draw_order_stale: a change of the lists' structure (a control
    //   attached or detached, children reordered, a shown bit, a plane, a
    //   group gained or lost, a theme or root frame that changes the
    //   window): the lists are built again whole;
    // - mark_draw_geometry_stale(control): `control`'s subtree moved or
    //   resized with the same entries (an arrange that places it anew, its
    //   child viewport or outsets sampled anew, its content frame: a scroll,
    //   a frame scale below it): that subtree's range of its list is
    //   rewritten in place and its ancestors' boxes widened. Marks on two
    //   subtrees take their nearest common ancestor's; a rewrite whose
    //   entries come out different (or that reaches another list) builds
    //   whole instead.
    void mark_draw_order_stale() noexcept { frame_.draw_validity.mark_whole(); }
    void mark_draw_geometry_stale(const Control& control) noexcept;
    void refresh_draw_order();
    // Rewrites the stale subtree's range in place; false when it cannot
    // (the caller builds whole).
    [[nodiscard]] bool rewrite_draw_subtree();
    // The boxes of entries [begin, end) of one list, from their cold rows
    // and the boxes after them (a reverse pass).
    static void compute_draw_boxes(const std::vector<detail::DrawEntry>& cold, std::vector<detail::DrawHot>& hot,
                                   std::size_t begin, std::size_t end) noexcept;
    // `control`'s list (paint_plane_count for the overlays') and the index
    // of its control entry, or no_draw_entry, ignoring staleness.
    [[nodiscard]] std::uint32_t draw_entry_index_of(const Control& control, std::size_t& list) const noexcept;
    // Where the newest frame of the live surface `chunk` draws last covers
    // this frame (window coordinates; empty for none), for `control`'s
    // entry: its LiveSurfacePlacement's destination and clips, placed by
    // the entry's frame and asked of the frame's host painter
    // (Painter::live_surface_cover: promised opaque, opacity one, a scale
    // and translation, no clip cutting holes), within the entry's clip and
    // placed bounds. Asked at Gather, every frame: a producer states its
    // promise per frame, so it is never kept. Only a current chunk (as
    // draw_cover_start takes one) and only while a frame's host painter is
    // set.
    [[nodiscard]] Rect live_surface_window_cover(const detail::DrawEntry& entry, const Control& control,
                                                 const detail::DisplayChunk& chunk) const;
    // The cover sweep for live surfaces over Gather's selection of plane
    // `plane_index` (FramePlan::selected): an item whose box lies wholly
    // inside the cover of a later selected live surface of the same
    // innermost group is dropped, and counted hidden, as the plan's own
    // hidden marks are (its settle cannot know a live cover: it belongs to
    // the newest frame).
    void hide_under_live_covers(std::size_t plane_index, detail::PlanGatherCounts& counts);
    // The window's plan (drawing plan, sub-plans 2 and 5), kept by the draw
    // order's triggers: a whole build of the draw order places the plan
    // whole at the next gathering frame; a subtree's range rewritten, or a
    // control's chunk replaced, places that range of entries again
    // (note_frame_plan_range, note_frame_plan_picture). refresh_frame_plan
    // places what is owed, from the current chunks, and settles the lists
    // (levels, hidden marks, order); plan_pictures_of describes entries
    // [begin, end) of plane `list` for placing.
    void note_frame_plan_range(std::size_t list, std::size_t begin, std::size_t end) noexcept;
    void note_frame_plan_picture(const Control& control) noexcept;
    void plan_pictures_of(std::size_t list, std::size_t begin, std::size_t end,
                          std::vector<detail::PlanPicture>& into) const;
    // Gather (drawing plan, sub-plan 2) of plane `plane_index` over
    // `rectangles` (window coordinates, each starting at its entry in
    // `starts`, as draw_entries takes them): the plan's items under them,
    // hidden ones skipped, appended to the frame batch in drawing order,
    // with the draw order's groups as draw_entries opens them. One pass for
    // all rectangles when the plane has no group, one per rectangle
    // otherwise (gather_pass).
    void gather_plane(std::size_t plane_index, std::span<const Rect> rectangles,
                      std::span<const std::uint32_t> starts, std::uint64_t& scanned, std::uint64_t& painted_controls);
    void gather_pass(std::size_t plane_index, std::span<const Rect> rectangles, std::span<const std::uint32_t> starts,
                     std::uint64_t& scanned, std::uint64_t& painted_controls);
    // One control entry's gathered items (`run`, plan indices of plane
    // `plane_index`) drawn in one window rectangle as paint items of the
    // batch, from the plan the settle placed. A control with no chunk (a
    // hole item) draws nothing, and the hole check repairs it. An entry
    // placed
    // from another chunk fails fast under published checking, and is
    // otherwise drawn nothing, noted and damaged for the next settle.
    void draw_planned(const detail::DrawEntry& entry, Control& control, Rect window_rectangle,
                      std::size_t plane_index, std::span<const std::uint32_t> run, std::uint64_t& painted_controls);
    void batch_paint_item(const std::shared_ptr<const detail::DisplayChunk>& chunk, const ScaleFrame& frame, Rect clip,
                          Rect local_clip, std::uint32_t paint_index, std::uint32_t level);
    // The theme's content effect of `control` refreshed
    // (Control::refresh_theme_content_effect); a group gained or lost marks
    // the draw order stale, and a changed one damages what it spreads over.
    void refresh_content_effect(Control& control);
    // A control's shown content effect changed: its paint damage bounds
    // (grown by the larger of the new and the last painted reach) are
    // damaged in retained presenting, where its unchanged description would
    // collect nothing (E-3; the group is drawn around the chunks, not in
    // them).
    void damage_content_effect(const Control& control);
    // Appends `control`'s entries and its subtree's, in pre-order, to the
    // lists of the planes `planes` names (bit p for plane p): its placed
    // plane's list takes its entry and, with a content effect, the group's
    // begin and end around its plane's descendants. `open_groups` counts
    // the groups open in each plane's list.
    void append_draw_entries(Control& control, const ScaleFrame& parent_frame, Rect clip, std::uint8_t planes,
                             const detail::DrawListTargets& lists);
    // The control an entry names, or null when its slot was released or
    // reused since the list was built.
    [[nodiscard]] Control* draw_entry_control(const detail::DrawEntry& entry) const noexcept;
    // The index of the last entry of `entries` whose chunk's opaque cover,
    // or whose live surface's cover this frame (live_surface_window_cover),
    // spans `rectangle`, or no_draw_entry: the index a plane's draw of
    // `rectangle` starts at. A forward scan with the skips: an entry is a
    // candidate only where its hot box contains the rectangle, and only a
    // candidate's control and chunk are read.
    [[nodiscard]] std::uint32_t draw_cover_start(const std::vector<detail::DrawEntry>& entries,
                                                 const std::vector<detail::DrawHot>& hot, PaintPlane plane,
                                                 Rect rectangle) const;
    // Draws `entries` of `plane` over `rectangles` (window coordinates,
    // each with its first entry in `starts`): one scan when the list holds
    // no group, one scan per rectangle otherwise (a group composites within
    // one rectangle's clip). The scan reads the hot rows, skips a subtree
    // whose box its region misses, and reads an entry's cold row only to
    // draw it. Counts as paint_recursive does.
    void draw_entries(const std::vector<detail::DrawEntry>& entries, const std::vector<detail::DrawHot>& hot,
                      std::size_t begin, std::size_t end, std::span<const Rect> rectangles,
                      std::span<const std::uint32_t> starts, std::uint64_t& scanned, std::uint64_t& painted_controls);
    // One control entry drawn in one window rectangle (already within its
    // clip and visual bounds): the hole check, then its chunk appended to
    // the frame batch clipped to its extent, as paint_recursive appends it.
    void draw_entry(const detail::DrawEntry& entry, Control& control, Rect window_rectangle,
                    std::uint64_t& painted_controls);
    // `control`'s control entry in the kept draw order, or null when the
    // lists are stale or hold none for it.
    [[nodiscard]] const detail::DrawEntry* draw_entry_of(const Control& control) const noexcept;
    // The frame boundary (E-3 fix): what was owed to the next frame
    // (describe_next) becomes owed (describe_owed). At the start of
    // take_damage, and at the start of a paint pass when no take_damage
    // opened the frame (frame_.cycle.frame_open()); never for a capture.
    void advance_frame_bits();
    // Opens the host frame when none is open (frame_.cycle): advances the
    // frame bits and sets the reuse floor. Called by paint before its first
    // preparation, so that a paint with no take_damage before it prepares
    // inside its own frame once, and a mark a routine makes while that
    // preparation describes stays owed to the next frame.
    void open_frame();
    // At the end of take_damage: a content revision whose marks changed
    // nothing drawn (nothing owed, no damage) is reported rendered and
    // presented, when the last render already was and no damage taken is
    // still waiting for its paint, so that revision handshakes complete
    // without a paint.
    void present_unchanged_revision() noexcept;
    // The image atlas fills the frame's routines deferred, written at the
    // frame's end (the paint pass's end, or take_damage's when it returns
    // no damage).
    void apply_frame_end_fills() noexcept;
    void note_resolve_owed(const Control& control) noexcept;
    // Whether `control` hides itself (its own visible is false, or its
    // parent collapsed it).
    [[nodiscard]] bool hidden_now(const Control& control) const noexcept;
    // Writes `control`'s hidden bit from hidden_now; a bit that clears moves
    // its subtree's deferred descriptions back to describe_owed
    // (restore_deferred).
    void refresh_hidden(Control& control);
    // What the draw order shows of `control`, written by the draw order's
    // build (append_draw_entries) from the very entry the draw tests, so
    // that describing and drawing agree by construction: its frame scale
    // (a change owes its description) and its out_of_view bit, set when its
    // visual bounds miss its clip (every ancestor's child viewport). A bit
    // that clears gives back its deferred description.
    void write_drawn_facts(Control& control, double frame_scale, bool out_of_view) noexcept;
    // Moves describe_deferred to describe_owed for `top` and every
    // descendant not under a hidden control of its own, except one whose
    // own out_of_view bit is set.
    void restore_deferred(Control& top) noexcept;
    // Whether `control` is shown: no hidden bit on it or any ancestor (a
    // walk up the parent links) and no out_of_view bit on it (its clip
    // holds every ancestor's viewport already).
    [[nodiscard]] bool shown_for_describe(const Control& control) const noexcept;
    // `control`'s frame scale from its parent's (tracker::RootRecords::
    // frame_scale): the parent's times the parent's content-frame scale;
    // the root frame's for the window's root; 1 for an overlay root.
    [[nodiscard]] double frame_scale_from_parent(const Control& control) const noexcept;
    // Samples `control`'s geometry reports; where its child viewport or its
    // outsets moved, its subtree's draw entries are written again, and with
    // them the out_of_view bits (write_drawn_facts).
    void sample_reports_and_view(Control& control);
    // Writes the frame scale of `top` and its descendants again, in
    // pre-order; a control whose scale changed owes its description.
    void refresh_frame_scale(Control& top) noexcept;
    // The describe engine's unwinding (surface_root_engines.cpp), scope
    // guards with no catch: DescribeUnwind puts a control's description, paint
    // bit and describe_owed bit back when its routines throw;
    // SnapshotUnwind gives the controls after the thrower in the frame's
    // snapshot their describe_owed bits back. Each is dismissed on success.
    class DescribeUnwind;
    class SnapshotUnwind;
    // Collect: the union of `previous`'s and `current`'s
    // extents through `control`'s window frame, each within the visual
    // bounds it was or is drawn with, grown by the content effects above
    // it, on each one's plane; nothing when both draw the same, unless
    // `always`. A control that paints no content, or is not arranged, adds
    // nothing.
    void collect_region(const Control& control, const detail::DisplayChunk* previous,
                        const detail::DisplayChunk* current, bool always);
    // `chunk`'s region in the window: its extent within the visual bounds
    // `placed` grown by `outsets` (at `parent_frame`'s scale), grown by
    // `reach`.
    [[nodiscard]] Rect chunk_region(const detail::DisplayChunk& chunk, Rect placed, const ScaleFrame& parent_frame,
                                    Insets outsets, double reach) const;
    // The draw walk's test check of a control it is about to show (E-4),
    // under published checking only: in retained presenting at the
    // surface's own scale, a control that paints content with no chunk for
    // `plane`, a chunk at another logical size or frame scale, or its
    // description owed or deferred, is one the engines should have
    // described (a missing mark), and it fails fast naming the control and
    // the conditions. The shown test the engines defer by reads the hidden
    // chain from its inputs (shown_for_describe), so no stale bit makes a
    // hole; nothing repairs one at run time. One being initialized is not a
    // hole.
    void check_frame_hole(const Control& control, double frame_scale, Rect logical_bounds, PaintPlane plane) const;
    // Whether this frame takes the transaction (D-1): the one frame-wide
    // recording replayed into the host painter after the draw. Only when
    // the blend study counts the frame (it walks the frame's commands). A
    // live surface has nothing to do with it: its draw
    // is one item of the batch. Every other frame hands its batch to the
    // host painter (Painter::draw_frame). Captures are not paint passes.
    [[nodiscard]] bool frame_takes_transaction() const noexcept;
    // The engine's two recorders, made at first use.
    [[nodiscard]] detail::EngineRecorders& engine_recorders();
    // Memory was refused (a host's pressure hook, between frames,
    // detail::SurfaceFrameAccess): the root's caches give back what they
    // hold above their floors, the part rasters, finish tiles, shared bakes
    // and image variants (EnginePartTable::yield_to_pressure) and the kept
    // paint products (detail::PaintKeeper::yield_to_pressure). Nothing is
    // damaged: what was drawn stays drawn, and a later paint makes again
    // what it asks for. Nothing here allocates.
    void yield_caches_to_pressure() noexcept;
    // Whether control routines may be running: a paint pass (paint, a
    // capture's lease) or the describe engine. What the paint flag guarded for
    // routines (published reads from the samples, marks settling at once and
    // waiting for the next frame, input deferred, semantic calls refused)
    // tests this.
    [[nodiscard]] bool routines_running() const noexcept {
        return in_paint_pass() || frame_phases_.within(detail::FramePhase::describing);
    }
    // The paint phase, read (frame_.cycle.phase()): a pass or a capture is under
    // way; presenting inside one; the window's pass is
    // recording its checkpoints (audit C1).
    [[nodiscard]] bool in_paint_pass() const noexcept { return frame_.cycle.in_paint(); }
    [[nodiscard]] bool presenting_now() const noexcept { return detail::paint_phase_presenting(frame_.cycle.phase()); }
    [[nodiscard]] bool checkpointing_paint() const noexcept {
        return detail::paint_phase_checkpointing(frame_.cycle.phase());
    }
    // The layout flush is running (FramePhase::laying_out).
    [[nodiscard]] bool laying_out() const noexcept { return frame_phases_.within(detail::FramePhase::laying_out); }
    [[nodiscard]] bool describing_now() const noexcept { return frame_phases_.within(detail::FramePhase::describing); }
    // When a description asked for now is owed: the next frame while the
    // engines describe, else this one.
    [[nodiscard]] detail::tracker::DescribeTiming describe_timing() const noexcept {
        return describing_now() ? detail::tracker::DescribeTiming::next_frame
                                : detail::tracker::DescribeTiming::this_frame;
    }
    // Records `block`'s entries and commands into `presenter` as
    // present_from_specification does, its pieces from `table` (the
    // control's block) at their origins.
    void present_entries(detail::RecordingPainter& presenter, const detail::tracker::SpecifiedParts& block,
                         const detail::tracker::SpecifiedParts& table, bool in_piece);
    // The handover: the presenter comes to work through this
    // function. The frame was prepared first (prepare_frame: what is owed
    // described, its regions collected); it settles what arrived since,
    // gathers the model veil when due, and under published checking verifies
    // what the presenter will reach; then, in retained presenting at the
    // surface's own scale, presenting begins (frame_.cycle).
    // The thread check ("paint") and the layout flush (ensure_layout(true))
    // precede it in paint_rectangles, before the pass begins, so that a
    // layout mark made while laying out is not taken for one made in paint.
    // It runs inside the pass (PaintPhase::painting).
    void settle_for_presenting();
    // Published checking's verification at the handover:
    // nothing pending in the segment, and every control the presenter will
    // reach holding published states and geometry reports equal to its
    // virtuals' answers. Fails fast on a difference.
    void check_presenting_validity();
    // The controls whose outsets follow the window (TypeConstants::
    // outsets_follow_window): after a layout flush each is
    // sampled again and marked paint when its outsets moved; on a client
    // resize (`mark_all`) each is marked paint. Nothing while no such
    // control was ever attached (window_following_outsets_).
    void refresh_window_following_outsets(bool mark_all);
    // The three framework states as a variant key: pointer over (1), focused
    // (2), focus cue visible on the focused control (4).
    [[nodiscard]] std::uint8_t framework_key_of(const Control& control) const noexcept;
    // Records `control`'s chunk again from its retained specification (the
    // ahead walk, for a presenting mark): false when it has none to record
    // from. Counted as a chunk rebuilt, never as an invalidation consumed.
    [[nodiscard]] bool present_again(Control& control, double frame_scale, PaintPlane plane, Rect logical_bounds,
                                     std::uint64_t& chunks_rebuilt);
    // The chunk presented from `specification`, carrying `overlay` (what the
    // routine drew above the descendants, Control::paints_overlay, or none).
    [[nodiscard]] std::shared_ptr<const detail::DisplayChunk> present_from_specification(
        const Control& control, const detail::tracker::SpecifiedParts& specification, double frame_scale,
        PaintPlane plane, Rect logical_bounds, std::uint64_t generation,
        std::shared_ptr<const detail::DisplayChunk> overlay);
    // The reference path (retained presenting off) records ahead, before a
    // pass decides its covers, every control of the application root that
    // the pass will reach and that owes a recording, as the describe engine
    // describes ahead of the retained draw: so that both paths decide their
    // covers from the frame's own chunks and issue the same calls. Each is
    // recorded once a frame (frame_.recorded_ahead); paint_recursive then replays
    // it. Culled as paint_recursive culls; nothing is replayed here.
    void record_ahead(std::span<const Rect> painted, bool explicit_request, std::uint64_t& consumed_invalidations,
                      std::uint64_t& chunks_rebuilt);
    void record_ahead_recursive(const Control::Ptr& control, const ScaleFrame& parent_frame, Rect window_damage,
                                PaintPlane plane, std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt);
    // Whether `control` was recorded ahead in this pass (record_ahead).
    [[nodiscard]] bool recorded_ahead(const Control& control) const noexcept;
    void paint_recursive(const Control::Ptr& control,
                         const ScaleFrame& parent_frame,
                         Rect window_damage,
                         PaintPlane plane,
                         std::uint64_t& visited_nodes,
                         std::uint64_t& painted_controls,
                         std::uint64_t& consumed_invalidations,
                         std::uint64_t& chunks_rebuilt,
                         std::uint64_t& chunks_reused);
    // paint_recursive's last step for a control that paints an overlay
    // (Control::paints_overlay), in the overlay's plane: batches the overlay
    // of `source` (the chunk the walk showed, or none when another plane's
    // walk showed it) within `paint_intersection`, after the descendants.
    void paint_overlay_of(const Control::Ptr& control, Control* retained_parent, const ScaleFrame& local_frame,
                          Rect arranged, Rect paint_intersection, std::shared_ptr<const detail::DisplayChunk> source,
                          std::uint64_t& consumed_invalidations, std::uint64_t& chunks_rebuilt);
    void measure_dirty_recursive(const Control::Ptr& control,
                                 Size available,
                                 std::uint64_t& visited_nodes,
                                 std::uint64_t& callbacks);
    void arrange_dirty_recursive(const Control::Ptr& control,
                                 Rect final_bounds,
                                 std::uint64_t& visited_nodes,
                                 std::uint64_t& callbacks);
    [[nodiscard]] bool has_runnable_layout_dirty(
        const Control::Ptr& control) const noexcept;
    [[nodiscard]] bool has_any_runnable_layout_dirty() const noexcept;
    [[nodiscard]] bool has_popup_layout_dirty() const noexcept;
    void note_suspended_layout_request(Control& control) noexcept;
    // Containing blocks of absolutely positioned children (stage L, phase
    // L5; PLAN sections 2.5 and 3.3). A container that placed such children
    // registers the controls whose arrangement moves their containing block
    // relative to it; an empty list withdraws it. When a watched control's
    // arranged bounds change in an arrange pass, or its positioning changes
    // (mark_containing_block_dependents), each container watching it is
    // marked for arrange: it is below the watched control, so the same
    // top-down pass arranges it. Entries go when their control leaves the
    // window.
    void set_containing_block_dependencies(Control& dependent, std::span<const RuntimeId> watched);
    void mark_containing_block_dependents(Control& watched);
    void mark_subtree_arrange(Control& control) noexcept;
    // Removes `dependent` from the watch of `watched`; a watch left with no
    // dependent, and not overflowed, goes.
    void withdraw_containing_block_dependent(RuntimeId watched, RuntimeId dependent) noexcept;
    void erase_containing_block_entries(RuntimeId control) noexcept;
    // Records containing_block_not_parent when `child`'s containing block
    // resolved to `ancestor` and that is not its last resolution; a
    // resolution to its parent is remembered and not recorded.
    void note_containing_block(const Control& child, const Control& ancestor);
    void record_layout_diagnostic(LayoutDiagnostic diagnostic);
    // Records one layout run while the audit is on; a run that cannot be
    // stored is counted in dropped_layout_runs.
    void note_layout_run(const Control& control, LayoutAuditKind kind, Size before) noexcept;
    // Records `code` (one of the layout liveness codes, layout_loop to
    // scroll_in_own_arrange) against `control`, and writes its one
    // line to the standard error stream, the first time this window meets
    // that pair; later calls do nothing. A record that cannot be stored
    // for want of memory is counted in dropped_layout_diagnostics.
    void report_layout_liveness(const Control& control, LayoutDiagnosticCode code) noexcept;
    // Whether the layout pass is arranging `control` now (its arrange or
    // on_layout).
    [[nodiscard]] bool arranging_in_layout_pass(const Control& control) const noexcept {
        return layout_arranging_ == &control;
    }
    // Whether `control`, which has just invalidated its own layout from
    // its arrange in `bounds`, did so before in this flush in the same
    // bounds (layout_loop); lists it otherwise.
    [[nodiscard]] bool repeats_self_dirtied_arrange(const Control& control, Rect bounds);
    // After the flush's last pass: reports each control below `control`
    // whose layout is still dirty (layout_not_converged) and drops its
    // request, then summarizes the subtree flags again. Suspended
    // subtrees keep theirs, as the passes did.
    void drop_unconverged_layout(const Control::Ptr& control) noexcept;
    // The visible-area guarantee's checks.
    // queue_viewport_check lists `owner` for this flush's check, once per
    // flush (the segment's viewport_check_queued mark); an owner the list has no room
    // for is not checked this flush. check_viewports runs after the
    // layout passes: it checks each listed owner still attached here, the
    // root against its slot when the root was arranged, then drops the
    // records of owners that left. check_viewport_owner compares one
    // owner's children and design size with its viewport and updates its
    // records. None calls application code but the owners' const noexcept
    // queries (child_viewport_rectangle, content_scrolls,
    // applied_viewport_scale). A record that cannot be stored for want of
    // memory is counted in dropped_overflow_records.
    enum class OverflowScope : std::uint8_t {
        // The owner's children against its child viewport.
        children,
        // The owner's design size against its child viewport.
        design,
        // The root control against the window's root slot.
        root_slot,
    };
    void queue_viewport_check(Control& owner);
    void check_viewports();
    void check_viewport_owner(const Control::Ptr& owner);
    void check_root_slot();
    // Carry out a contain or cover (window_viewport.cpp): set `owner`'s
    // content frame, or the root frame, to `frame` (the identity ends one).
    // A change damages where the children were and settles paint, hit
    // testing, semantics and accessibility on the subtree, so each control
    // records again at its new scale, and lists the framed owners below for
    // this flush's check again (requeue_framed_descendants), their floors
    // being measured against the scale above them.
    void set_content_frame(const Control::Ptr& owner, const ScaleFrame& frame);
    void set_root_frame(const ScaleFrame& frame);
    void requeue_framed_descendants(Control& owner);
    // The rectangle the root is laid out in: the root slot, or, for a root
    // with a design size whose answer is a contain or cover, that size at
    // the slot's origin: the root frame then scales it into the
    // slot.
    [[nodiscard]] Rect root_layout_rectangle() const;
    // Adds, replaces or updates the record of (`owner`, `scope`) with
    // `record` (overflowing), or removes it (`overflowing` false).
    void update_overflow_record(const Control::Ptr& owner, OverflowScope scope, bool overflowing,
                                const OverflowRecord& record);
    void remove_overflow_record(std::size_t index) noexcept;
    void prune_overflow_records() noexcept;
    // Whether `control` may not be arranged now: true while the layout pass
    // is arranging (arrange and on_layout) a control other than `control`,
    // after recording arrange_outside_slot and counting it in
    // layout_arrange_refusals. A diagnostic that cannot be stored for want
    // of memory is counted in dropped_layout_diagnostics.
    [[nodiscard]] bool refuse_arrange_outside_slot(const Control& control) noexcept;
    // Marks the ancestors of a control whose layout became dirty, up to and
    // including the first layout boundary (Control::size_depends_on_content):
    // measure and arrange below the boundary, arrange only at it.
    void mark_layout_ancestors(Control& control) noexcept;
    void commit_layout_requests_recursive(const Control::Ptr& control) noexcept;
    // Lists `control`, whose RootRecords::layout_deferred was just set, for
    // commit_layout_requests (audit N85); once per root while listed. A
    // list that cannot grow marks the next commit to walk the trees.
    void list_layout_deferred(Control& control) noexcept;
    // Commits the listed requests whose control is under no suspended
    // control and has no layout pending below it, as
    // commit_layout_requests_recursive does over the whole tree; keeps the
    // others listed.
    void commit_layout_requests() noexcept;
    // The frame `control`'s parent places its children through, into
    // window coordinates, which a descent from the root passes down to
    // `control` (audit N83): each ancestor's position and content frame
    // (stage VA), and root_frame_ above the root. For an overlay root or a
    // control without a parent, the identity.
    [[nodiscard]] ScaleFrame parent_frame_of(const Control& control) const;
    // `control`'s window frame (Control::window_frame): parent_frame_of and
    // its position.
    [[nodiscard]] ScaleFrame local_frame_of(const Control& control) const;
    [[nodiscard]] Dirty recompute_subtree_dirty(const Control::Ptr& control) noexcept;
    // Recomputes `first`'s subtree flags from its own flags and its
    // children's subtree flags, then each ancestor's, stopping at the first
    // that does not change (audit N77): a structural change refreshes its
    // ancestor chain instead of the whole tree.
    void refresh_ancestor_summaries(Control& first) noexcept;
    void clear_layout_dirty_subtree(const Control::Ptr& control) noexcept;
    void clear_paint_dirty_subtree(const Control::Ptr& control) noexcept;
    [[nodiscard]] std::uint64_t display_cache_entries(
        const Control::Ptr& control) const noexcept;
    // Publishes display_cache_entries_ to the metrics.
    void update_display_cache_metrics() noexcept;
    // Counts the chunks again by walking the tree; only for abandon_paint,
    // which restores chunks wholesale.
    void recount_display_cache() noexcept;
    // Keeps display_cache_entries_ as `control`'s chunk changes from
    // `had_chunk` to what it holds now.
    void note_display_chunk_change(Control& control, bool had_chunk) noexcept;
    // Keeps gesture_input_controls_ as `control`'s gesture_input_ changes.
    void note_gesture_input_change(const Control& control) noexcept;
    void compact_frame_requests() noexcept;
    // Whether `control` and every ancestor have been arranged (non-empty
    // arranged bounds): before that a control has painted nothing and its
    // window position is not known, so its invalidation damages nothing;
    // the layout that arranges it damages where it lands.
    [[nodiscard]] bool arranged_in_window(const Control& control) const;
    [[nodiscard]] Rect visual_bounds_of(const Control& control,
                                        Insets outsets) const;
    // The sum of the content-effect reaches (paint_group_effect_reach) of
    // `control` and its ancestors, each the larger of its shown effect's and
    // its last painted one's: how far a damage inside the control spreads
    // through their blurs. 0 when none has an effect.
    [[nodiscard]] static double effect_reach_above(const Control& control) noexcept;
    // The larger of the shown and the last painted content-effect reach of
    // `control` alone.
    [[nodiscard]] static double own_effect_reach(const Control& control) noexcept;
    // The content effect `control` paints with: its shown one, or, under
    // forced high contrast (PresentationSettings::high_contrast), a copy
    // without the color stages, so that the user's contrast colors are
    // not recoloured; the blur and masks stay, and an effect left with
    // neither is null. The copy is kept on the control while the shown
    // effect is the same.
    [[nodiscard]] std::shared_ptr<const PaintGroupEffect> painted_content_effect(Control& control);
    // Begins the content wash's group over `bounds` (Window::set_content_wash):
    // the application's planes are drawn inside it, the overlays and the
    // band after it. False, beginning nothing, without a wash, in high
    // contrast, or for a window that starts each frame clear (a non-opaque
    // backdrop, whose cleared pixels a source-over group would not clear).
    [[nodiscard]] bool begin_content_wash(Painter& candidate, Rect bounds);
    // The wash's group over `bounds`, written to `group`, or false when no
    // wash is drawn (begin_content_wash's decision).
    [[nodiscard]] bool content_wash_group(Rect bounds, PaintGroup& group);
    [[nodiscard]] bool move_focus_after(const Control::Ptr& origin);
    // The control move_focus_after(origin) would focus first: the first Tab
    // stop after `origin` in focus order within the active focus scope, or
    // null. Reads only; a Label names it as the control it labels.
    [[nodiscard]] Control::Ptr focus_target_after(const Control& origin) const;
    void set_focus_cue_visible(bool visible);
    [[nodiscard]] bool validate_command_activation(
        const Control::Ptr& destination);
    [[nodiscard]] bool dispatch_mnemonic(char32_t character);
    [[nodiscard]] bool dispatch_dialog_button(bool accept);
    [[nodiscard]] bool dispatch_dialog_key(const KeyEvent& event);
    void merge_drag_route(DragDispatchResult& aggregate,
                          const Control::Ptr& target, DragEvent event);
    void leave_drag_target(const DragEvent& event,
                           DragDispatchResult& aggregate);
    void clear_dialog_targets_for_subtree(const Control::Ptr& control) noexcept;

    Control::Ptr root_;
    // The client area: finite and not negative by its type, so no resize,
    // public or host, can store NaN or an infinity (THROW_INVENTORY S1).
    detail::ExtentSize client_extent_{};
    // Zero unless the window's chrome takes a band of the client area
    // (root_slot).
    Insets chrome_insets_{};
    // The host's safe insets; zero until reported.
    SafeInsets safe_insets_{};
    // The frame the window places its root through: the
    // identity, or the contain or cover of a root larger than its slot
    // (check_root_slot). parent_frame_of composes it above the root.
    ScaleFrame root_frame_{};
    // The window outer band (Window::declare_band; gui_forms/presentation/band/
    // window_band.hpp). Only a Window declares one, so a sub-surface's
    // stays undeclared and reserves nothing.
    // The content wash (Window::set_content_wash): 1 for none.
    double content_wash_{1.0};
    // The in-use sign's title note and composed wash; empty until a model
    // first signs the window (src/core/window/model_sign/).
    stxlib::Unique<detail::ModelSignState> model_sign_{};
    struct BandRecord final {
        bool declared{};
        WindowBandOptions options{};
        WindowBandAppearance appearance{};
        // The width reserved on each side (snapped, logical units): all 0
        // while undeclared or hidden in full screen. root_slot and
        // content_rect read it; only refresh_band changes it.
        Insets reserved{};
        // The colors resolved by the last refresh, and the one the strips
        // draw now.
        Color rest{Color::rgba(0, 0, 0, 0)};
        Color lit{Color::rgba(0, 0, 0, 0)};
        Color drawn{Color::rgba(0, 0, 0, 0)};
        // Which motion runs now (state-machine audit E6: one of the flash,
        // the cycle and the march or sweep, never two). The flash's phase:
        // true while it shows the lit color.
        detail::BandMotion motion{detail::BandMotion::still};
        [[nodiscard]] bool flashing() const noexcept { return motion == detail::BandMotion::flashing; }
        [[nodiscard]] bool cycling() const noexcept { return motion == detail::BandMotion::cycling; }
        [[nodiscard]] bool moving() const noexcept { return motion == detail::BandMotion::moving; }
        bool lit_phase{true};
        std::uint64_t flash_changes{};
        // When a cycle started (lit), and the frames it has damaged the
        // strips for.
        FrameTime cycle_start{};
        std::uint64_t cycle_frames{};
        // When a march or a sweep started, how far round it is (a fraction
        // of a cycle) and the frames it has damaged the strips for.
        // What the strips draw: rest or lit (plain), or marching or
        // sweeping (the pattern along the outline), resolved by
        // refresh_band (high contrast, a texture or differing edges draw
        // plain).
        WindowBandState drawn_state{WindowBandState::rest};
        FrameTime motion_start{};
        double motion_phase{};
        std::uint64_t motion_frames{};
        // The limited frequency of the running flash, cycle, march or
        // sweep (cycles a second); 0 when none runs.
        double frequency{};
        // Whether the strips draw appearance.texture (declared, reserved
        // and not high contrast).
        bool textured{};
        // The one-shot wake of the next phase change or cycle frame, armed
        // only while a flash or a cycle runs.
        FrameRequestToken flash_wake{};
        // Reported by the host (Window::report_native_window_state).
        bool full_screen{};
        WindowCornerPreference corner_preference{WindowCornerPreference::system};
        WindowCornerReport corners{};
    };
    BandRecord band_{};
    // The focus ring composed at present time (compose_focus_ring): one
    // piece of its outline (frame device pixels), the whole ring or one of
    // its four runs; and a piece's rendered pixels, where they lie and the
    // ring's generation they were rendered at.
    struct FocusRingPiece final {
        DevicePixelRect device{};
    };
    static constexpr std::size_t maximum_focus_ring_pieces = 4U;
    using FocusRingPieces = stxlib::InlineVector<FocusRingPiece, maximum_focus_ring_pieces>;
    struct FocusRingSplashPiece final {
        std::unique_ptr<PaintFramebuffer> pixels{};
        DevicePixelRect device{};
        std::uint64_t generation{};
    };
    // The focus ring (gui-study item 26): the MCP band's sweep made small,
    // blue with gold, drawn around the focused control over everything
    // the window shows. Set only by refresh_focus_ring and
    // repaint_band_strips.
    struct FocusRingRecord final {
        // Whether the window draws focus rings at all: the controls' own
        // `focus` parts stand down while it does.
        bool enabled{true};
        // Whether a ring shows now, and its centre line in client
        // coordinates, corner radius and width (logical units, the width a
        // whole number of device pixels).
        bool shown{};
        Rect line{};
        double radius{};
        double width{};
        // The gold glints' width, in logical units: the stroke's own, so
        // they cover the ring where they run (owner, 2026-12-17).
        double glint_width{};
        // The blue ground (#0088FF) and the gold that runs over it, fixed;
        // one solid colour (high contrast's focus colour) when `solid`.
        Color blue{};
        Color gold{};
        bool solid{};
    };
    FocusRingRecord focus_ring_{};
    // The pieces of a ring that moved, owed to the next present
    // (note_focus_ring_changed): taken by take_band_presentation.
    DamageRegion focus_ring_changed_{};
    // Show me (point_out): the control the ring is lent to, observed, and
    // the wake that gives the ring back to focus at its deadline.
    std::weak_ptr<Control> pointed_out_{};
    std::string pointed_out_item_{};
    FrameRequestToken point_out_wake_{};
    // Whether the ring is lent now, so the next input's clear costs nothing
    // when it is not.
    bool pointing_out_{};
    double scale_{1.0};
    PresentationSettings presentation_settings_{};
    // presentation_settings_ as other threads read it: written by the root
    // thread after each composition, under presentation_mutex_.
    PresentationSettings presentation_published_{};
    mutable stxlib::Mutex presentation_mutex_{};
    // The window's own settings (from its application, its host or the
    // program) and its overrides, null until the first (copy on write).
    PresentationSettings presentation_base_{};
    // What the window overrides (K.1): null until the first override.
    std::unique_ptr<WindowOverrides> overrides_{};
    // The last primary press (last_press_trace).
    PressTrace press_trace_{};
    // The record, made on the first override.
    WindowOverrides& edit_overrides();
    // Releases the record once nothing is overridden.
    void release_empty_overrides() noexcept;
    // A model session's presentation layer (the MCP presentation tool,
    // through SurfaceAutomationAccess): its own record over the program's
    // overrides, so neither ever writes the other and clearing it drops it
    // alone. presentation_overrides() never shows it.
    PresentationOverrides session_presentation_{};
    void set_session_presentation(const PresentationOverrides& overrides);
    // The presentation is decided after the write, never at it: a write to
    // any layer (the window's settings, the program's overrides, the
    // session's) records it and asks for a frame (owe_presentation). The
    // first read or layout composes the layers once
    // (compose_owed_presentation: pure, noexcept, the values and the
    // surface facts only); the frame's settle runs the consequences once
    // (settle_presentation_effects), for the settings they last ran for
    // (presentation_effected_) against those in force.
    bool presentation_owed_{};
    std::uint64_t presentation_compositions_{};
    PresentationSettings presentation_effected_{};
    void owe_presentation() noexcept;
    void compose_owed_presentation() const noexcept;
    // `base` with the program's overrides (`program`, null for none), then
    // the session's layer.
    [[nodiscard]] PresentationSettings composed_presentation(const PresentationSettings& base,
                                                             const PresentationOverrides* program) const noexcept;
    // The theme the window follows: its override, else its resources'.
    [[nodiscard]] std::shared_ptr<const Theme> followed_theme() const;
    TextMetricsProvider* text_metrics_provider_{};
    Painter* framebuffer_painter_{};
    // The backplane replay's framebuffer (C6), made from the framebuffer
    // painter for one bake (its bands reuse it) and released at the bake's
    // end (release_backplane_scratch) and when the painter changes.
    std::unique_ptr<PaintFramebuffer> backplane_framebuffer_{};
    double backplane_framebuffer_scale_{};
    // The band composed at present time (set_band_presented): asked for by
    // the host; the strips' areas changed since the host last took them;
    // a count of the band's changes; and the strips rendered for
    // compose_band, with the generation, scale and device rectangles they
    // were rendered at. The framebuffers are released when the painter
    // changes or the band leaves present time.
    bool band_presented_requested_{};
    DamageRegion band_presentation_{};
    std::uint64_t band_generation_{1};
    std::array<std::unique_ptr<PaintFramebuffer>, 4> band_strip_framebuffers_{};
    std::array<DevicePixelRect, 4> band_strip_devices_{};
    std::uint64_t band_strips_generation_{};
    double band_strips_scale_{};
    // The focus ring composed at present time (compose_focus_ring): its
    // outline's pieces as rendered, and the ring's generation, raised when
    // it moves or changes colour.
    std::array<FocusRingSplashPiece, maximum_focus_ring_pieces> focus_ring_splash_pieces_{};
    std::uint64_t focus_ring_generation_{1};
    // Whether pieces are kept, and the scale and painter they were rendered
    // with. Released when the painter changes or the band leaves present
    // time.
    bool focus_ring_splash_{};
    double focus_ring_splash_scale_{};
    const Painter* focus_ring_splash_painter_{};
    // Automatic opaque covers (owner, 2026-12-01: do not paint what is
    // covered): a control's recording turns them on (RecordingPainter::
    // set_automatic_cover) unless its theme declares it clear. A cover is
    // taken only from a current chunk, as an explicit one is
    // (find_paint_cover); the frame describes every owed control before the
    // pass decides (prepare_frame), so a control repainting this frame covers
    // with this frame's recording. Off only for the tests and the benchmark
    // that compare against painting without them (SurfaceTreeAccess).
    bool automatic_covers_{true};
    // Whether a control whose outsets follow the window was ever attached
    // (refresh_window_following_outsets walks the segment only then).
    bool window_following_outsets_{};
    // The backplane material's kernel raster,
    // kept from paint to paint: the window bakes it once for its material,
    // client size and scale, and every painted rectangle composites it
    // under its clip. Null until a backplane is baked, and while the
    // material is drawn as layers (material_raster.hpp). One value, so a
    // raster never stands without its material, size and outset.
    struct BakedBackplane final {
        std::shared_ptr<const SurfaceMaterial> material{};
        std::shared_ptr<const PartRaster> raster{};
        Size size{};
        double outset{};
    };
    std::optional<BakedBackplane> backplane_baked_{};
    Event<const PresentationSettings&> presentation_changed_;
    std::shared_ptr<const Theme> theme_;
    // Set while theme_ is GUI.Forms' own in place of the application's.
    stxlib::Optional<ThemeFallback> theme_fallback_{};
    // The color scheme the host last reported (CompositorState::
    // dark_scheme, capability presentation_preferences); light before any
    // report and where the host reports none.
    ColourScheme host_colour_scheme_{ColourScheme::light};
    Event<const Theme&> theme_changed_;
    Event<bool> active_changed_;
    Event<> frame_moved_;
    Event<> menu_opening_;
    bool active_{true};
    StableIdMap stable_ids_;
    Control::WeakPtr focused_;
    // The control whose focus a disable or hide took (restore_focus); empty
    // once focus moves elsewhere or it is given back. Observes only.
    Control::WeakPtr withdrawn_focus_;
    // A focus successor owed at the next settle (focus_successor_proposed):
    // the control focus left and, observed weakly, the Tab stops to try in
    // order: those after it, nearest first, then those before it, nearest
    // first. `owed` false holds no candidates.
    // Present while a succession is owed (the sweep: no owed bool beside
    // the fields it governs).
    struct PendingSuccession final {
        RuntimeId removed_id{};
        std::string removed_stable_id{};
        std::vector<Control::WeakPtr> candidates{};
    };
    std::optional<PendingSuccession> focus_succession_{};
    // The role-contract defects report_contract_defects wrote: rule, runtime
    // and stable ID. Bounded by maximum_reported_contract_defects; past it
    // nothing more is written.
    std::unordered_set<std::string> reported_contract_defects_{};
    static constexpr std::size_t maximum_reported_contract_defects = 4096U;
    // Whether Tab past the last tab stop (or Shift+Tab before the first)
    // wraps around. A sub-surface does not wrap: the key goes back to its
    // parent, whose traversal moves focus past the host (design note
    // section 4).
    bool focus_wraps_{true};
    // Set by move_focus around its request_focus; copied to
    // last_focus_traversal_ when that request moves focus.
    FocusTraversal pending_focus_traversal_{FocusTraversal::none};
    FocusTraversal last_focus_traversal_{FocusTraversal::none};
    // One F6 region and the control that last had focus inside it. Both are
    // observed, never owned.
    struct FocusRegion final {
        Control::WeakPtr region;
        Control::WeakPtr remembered;
    };
    std::vector<FocusRegion> focus_regions_;
    void remember_region_focus(const Control::Ptr& control);
    [[nodiscard]] bool focus_into_region(const FocusRegion& region);
    // The window's toast (Window::show_toast) as a transient F6 region: the
    // focus F6 left outside it, which F6 from inside returns to when no
    // regions are declared.
    Control::WeakPtr toast_return_focus_;
    // Tells the Window this root presents what holds its toast (pointer,
    // focus, activation); nothing for a root that is not a Window's.
    void note_window_toast_inputs(bool focus_moved);
    // The layer of the window's toast that shows, or null.
    [[nodiscard]] Control::Ptr window_toast_region() const noexcept;
    bool focus_cue_visible_{};
    Control::WeakPtr accept_button_;
    Control::WeakPtr cancel_button_;
    std::uint64_t mnemonic_attempts_{};
    std::uint64_t mnemonics_handled_{};
    std::uint64_t accept_attempts_{};
    std::uint64_t accept_handled_{};
    std::uint64_t cancel_attempts_{};
    std::uint64_t cancel_handled_{};
    std::uint64_t dialog_command_rejections_{};
    std::uint64_t mnemonic_candidates_{};
    std::uint64_t mnemonic_collisions_{};
    std::uint64_t mnemonic_cycles_{};
    Control::WeakPtr mnemonic_cursor_;
    char32_t mnemonic_cursor_character_{};
    DialogResult dialog_result_{DialogResult::none};
    Event<DialogResult> dialog_result_changed_;
    std::uint64_t validation_attempts_{};
    std::uint64_t validation_succeeded_{};
    std::uint64_t validation_cancelled_{};
    std::uint64_t validation_focus_moves_blocked_{};
    std::uint64_t validation_reentrant_requests_rejected_{};
    std::uint64_t validation_bulk_controls_visited_{};
    bool validating_{};
    struct FocusScopeState final {
        FocusScopeId id{};
        Control::WeakPtr root;
        Control::WeakPtr previous_focus;
        std::string stable_id;
        RuntimeId root_id{};
        FocusScopeOptions options{};
        bool active{true};
    };
    using FocusScopeList = std::vector<FocusScopeState>;
    FocusScopeList focus_scopes_;
    Event<const FocusScopeChange&> focus_scope_changed_;
    std::uint64_t next_focus_scope_id_{1U};
    Control::WeakPtr captured_;
    std::uint64_t captured_pointer_id_{};
    // The pointer whose primary press came last (capture_pointer's default).
    std::uint64_t pressed_pointer_id_{1U};
    // Relative pointer mode (begin_relative_pointer). The mode in force is
    // `hold`, present only while one is (state-machine audit C3: suspended
    // and the mode's fields cannot outlive it). owner: observed, the mode
    // ends with it. virtual_position: a locked pointer's position in
    // window units, moved by deltas and clamped to the window (the release
    // regions read it). press_button: an until_release mode's button.
    // Across modes: last_position, the last absolute pointer position, for
    // deltas derived from positions (no host deltas); escape_taken, the
    // Escape that ended a mode, whose release is taken too; regions, the
    // shell's release regions (shape maximum_pointer_release_regions;
    // region_count live); the counters.
    struct RelativePointerHold final {
        Control::WeakPtr owner{};
        RelativePointerRequest request{};
        RelativePointerGrant grant{};
        bool suspended{};
        Point virtual_position{};
        PointerButton press_button{PointerButton::none};
    };
    struct RelativePointerRecord final {
        std::optional<RelativePointerHold> hold{};
        bool escape_taken{};
        stxlib::Optional<Point> last_position{};
        std::array<Rect, maximum_pointer_release_regions> regions{};
        std::size_t region_count{};
        std::uint64_t grants{};
        std::uint64_t samples{};
        std::uint64_t suspensions{};
        std::uint64_t resumptions{};
        std::uint64_t ends{};
        RelativePointerEnd last_end{RelativePointerEnd::released};
    };
    RelativePointerRecord relative_pointer_{};
    Event<const PointerCaptureChange&> pointer_capture_changed_;
    Event<const FocusedControlChange&> focused_control_changed_;
    Event<FocusSuccession&> focus_successor_proposed_;
    Event<HelpRequestEvent&> help_requested_;
    Event<KeyEventArgs&> key_down_;
    Event<KeyPressEventArgs&> key_press_;
    Event<const KeyStateChange&> key_state_changed_;
    Event<KeyEventArgs&> key_up_;
    // A key_down handler set suppress_key_press: the next committed text
    // is dropped. Cleared by that text and by the next key down.
    bool suppress_key_text_{};
    // The window's HelpProviders' fallbacks, in creation order; each
    // provider removes its own on disposal.
    std::vector<detail::WindowHelpFallback*> help_fallbacks_;
    Event<const ControlAvailabilityChange&> control_availability_changed_;
    OverlayList overlays_;
    AcceleratorList accelerators_;
    // Where this root's tooltips go (detail::ToolTipRoute): a window's one
    // presenter, or a sub-surface's requester. Made by the derived root's
    // constructor and shut down first in its destructor (a presenter holds an
    // overlay); never null once that constructor finished.
    std::unique_ptr<detail::ToolTipRoute> tool_tips_;
    ToolTipSettings tool_tip_settings_{};
    stxlib::Optional<bool> tool_tips_shown_{};
    // hold_tool_tips: a model holds control.
    bool tool_tips_held_{};
    // The joined application's switch (Application::tool_tips_shown), shared
    // so it outlives the application; null for a window that joined none.
    std::shared_ptr<const std::atomic<bool>> application_tool_tips_shown_{};
    std::optional<ToolTipRequestRecord> tool_tip_request_{};
    std::uint64_t next_tool_tip_request_{1};
    // Where this root's alerts go (detail::AlertRoute): a window shows them,
    // a sub-surface forwards them. Made by the derived root's constructor
    // and shut down first in its destructor; never null once that
    // constructor finished.
    std::unique_ptr<detail::AlertRoute> alerts_;
    std::uint64_t next_alert_{1};
    Event<const ToolTipEvent&> tool_tip_visibility_changed_;
    // The active panel's, active document's and main window's command
    // targets, in that order; observed, never owned.
    std::array<std::weak_ptr<CommandTarget>, 3> command_targets_{};
    Control::WeakPtr pressed_;
    // The control the secondary and the middle button were last pressed
    // over (index 0 and 1), for WinForms' Click on any button. These presses
    // take no focus and no capture.
    std::array<Control::WeakPtr, 2> pressed_other_{};
    Control::WeakPtr hovered_;
    // The control the current scroll gesture began over (scroll latching,
    // WheelPhase): its later events, momentum included, go to it while it
    // is eligible. Observed; empty between gestures.
    Control::WeakPtr wheel_latch_;
    // The control the current touchpad gesture began over (dispatch_gesture),
    // as wheel_latch_ for scrolling. Observed; empty between gestures.
    Control::WeakPtr gesture_latch_;
    // The touch pan and its fling (settle_touch_action, note_touch_wheel):
    // the controls the last settle found to pan each axis (observed), the
    // pan's recent wheel samples (a ring of touch_pan_sample_capacity, the
    // newest at next_sample - 1), and the fling in progress.
    static constexpr std::size_t touch_pan_sample_capacity = 16U;
    struct TouchPanSample final {
        std::uint64_t timestamp_nanoseconds{};
        Point delta{};
    };
    struct TouchPanRecord final {
        Control::WeakPtr pans_x{};
        Control::WeakPtr pans_y{};
        std::array<TouchPanSample, touch_pan_sample_capacity> samples{};
        std::size_t sample_count{};
        std::size_t next_sample{};
        // The fling in progress, present only while one is (state-machine
        // audit C5): its target (the latched control), the pointer and
        // position its wheels carry, its velocity (logical units per second,
        // as wheel deltas: content follows the finger), the time of the
        // last frame (none before the first), and its frames.
        struct Fling final {
            Control::WeakPtr target{};
            std::uint32_t pointer_id{};
            Point position{};
            Point velocity{};
            std::optional<FrameTime> last_frame{};
            FrameRequestToken frames{};
        };
        std::optional<Fling> fling{};
        // Set while the fling dispatches its own wheel, so that wheel does
        // not interrupt it.
        bool dispatching{};
        std::uint64_t flings{};
        std::uint64_t fling_frames{};
    };
    TouchPanRecord touch_pan_{};
    // The press-and-hold ring (show_touch_hold_ring): its control, and the
    // overlay that shows it (declared after it, so it closes first); both
    // empty while no ring shows.
    std::shared_ptr<detail::TouchHoldRing> touch_hold_ring_{};
    OverlayToken touch_hold_ring_overlay_{};
    // The scroll snap in progress (note_scroll_rest): the control that
    // snaps (observed), the pointer and position its wheels carry, the
    // travel still to go (wheel-signed), the earliest frame it may start
    // (a touchpad's momentum may follow its ended), and its frames.
    // The snap is present only while one runs (state-machine audit C5): it
    // waits for not_before, then glides.
    enum class SnapPhase : std::uint8_t { waiting, gliding };
    struct ScrollSnap final {
        SnapPhase phase{SnapPhase::waiting};
        Control::WeakPtr target{};
        std::uint32_t pointer_id{};
        Point position{};
        Point remaining{};
        FrameTime not_before{};
        std::optional<FrameTime> last_frame{};
        FrameRequestToken frames{};
    };
    struct ScrollSnapRecord final {
        std::optional<ScrollSnap> snap{};
        // Set while the snap dispatches its own wheel, so that wheel does
        // not interrupt it or start another snap.
        bool dispatching{};
        std::uint64_t snaps{};
    };
    ScrollSnapRecord scroll_snap_{};
    // The window's own gesture opt-in, and how many attached controls asked
    // (gesture_input_requested).
    bool gesture_input_{};
    std::uint64_t gesture_input_controls_{};
    // The input state (detail::InteractionState), made by the first pointer
    // or key event; the clock it reads, borrowed (null for the steady
    // clock); and the wake for a pending hover.
    std::unique_ptr<detail::InteractionState> interaction_{};
    // The drag engine, made on first use; it borrows this root and observes
    // the controls of its session. dispatch_key offers it keys first,
    // change_pointer_capture reports a lost capture, set_active(false)
    // cancels its session.
    std::unique_ptr<DragEngine> drag_engine_{};
    const InputTimeSource* input_time_source_{};
    FrameRequestToken hover_wake_{};
    // While dispatch_pointer releases the capture for a primary release,
    // the control losing it, whose MouseCaptureChanged is raised after its
    // MouseUp, as WinForms raises it.
    bool defer_capture_changed_{};
    Control::WeakPtr deferred_capture_changed_{};
    // Counts the events that end every pointer sequence in progress (input
    // order rule 5): a capture lost other than by a primary release, the
    // window's deactivation (a modal window over it) and a focus scope
    // opened (a modal layer, a menu). A press's pending click is forgotten
    // with them; raise_mouse_events compares the count with the one its
    // dispatch began with.
    std::uint64_t input_sequence_breaks_{};
    // The input method's open composition, one per window (state-machine
    // audit C7): present from the first marked text until the commit or
    // cancel that ends it, or until focus leaves its control. Its control
    // receives every marked text, the commit and the cancel, whichever
    // control has focus when they arrive. While present a handled KeyDown
    // keeps the commit's text (rule 3 applies to keys outside a
    // composition).
    struct Composition final {
        Control::WeakPtr owner;
    };
    stxlib::Optional<Composition> composition_{};
    Control::WeakPtr drag_target_;
    std::uint64_t drag_session_id_{};
    DragEffect drag_last_accepted_effect_{DragEffect::none};
    std::array<DamageRegion, paint_plane_count> plane_damage_;
    // Scroll copies recorded and not yet taken; the scroller whose copy this
    // layout pass recorded, whose children's moves by `scroll_translation_`
    // damage nothing, until its arrange descent ends.
    bool scroll_copies_supported_{};
    std::vector<ScrollCopy> scroll_copies_;

    // The invalidation overlay (set_invalidation_overlay). While it is on,
    // each damage rectangle the window records is noted with the cause in
    // force (damage_cause_, set by a DamageCauseScope around the damage) and
    // the control that caused it, until a paint attributes the rectangles
    // it painted to them (attribute_painted_damage); a painted rectangle no
    // damage asked for is the host's expose.
    struct InvalidationCauseRecord final {
        Rect bounds{};
        InvalidationCause cause{InvalidationCause::control};
        std::string source{};
        // Presented whole whatever is painted: a scroll copy's moved area.
        bool presented_whole{};
    };
    static constexpr std::size_t maximum_invalidation_causes = 256U;
    class DamageCauseScope final {
    public:
        // Puts `cause`, `source` and `site` (the marking function, named in
        // the invalidation trace) in force until the scope ends, which
        // restores those it found (surface_root.cpp).
        DamageCauseScope(SurfaceRoot& root, InvalidationCause cause, const Control* source,
                         const char* site = nullptr) noexcept;
        ~DamageCauseScope();
        DamageCauseScope(const DamageCauseScope&) = delete;
        DamageCauseScope& operator=(const DamageCauseScope&) = delete;

    private:
        SurfaceRoot* root_;
        InvalidationCause cause_;
        const Control* source_;
        const char* site_;
    };
    // Follows a change of the process switch: one relaxed load when there
    // is none.
    void sync_invalidation_overlay();
    void note_damage_cause(Rect damage, bool presented_whole);
    void attribute_painted_damage(std::span<const Rect> painted);
    // Writes the counters card's lines (the diagnostic overlay's figures,
    // from metrics_) into the overlay; called with attribute_painted_damage
    // while the overlay is on, so the card shows the figures as of the last
    // paint. The line storage is the overlay's and is reused.
    void fill_overlay_counters();
    // Writes the overflow outlines into the overlay
    // from the overflow records, as fill_overlay_counters does the card:
    // each unanswered overflow's owner in red, each clipped one in amber,
    // at its child viewport (the root slot for the root's). The outline
    // storage is reused (overflow_outline_scratch_).
    void fill_overlay_overflows();
    stxlib::Vector<OverflowOutline> overflow_outline_scratch_{};
    std::unique_ptr<InvalidationOverlay> invalidation_overlay_{};
    stxlib::Optional<bool> invalidation_overlay_setting_{};
    std::uint64_t invalidation_overlay_generation_{};
    std::vector<InvalidationCauseRecord> invalidation_causes_{};
    // The areas the host asked to draw for the overlay's fade since the
    // last paint (note_overlay_redraw), at most maximum_invalidation_causes.
    std::vector<Rect> overlay_redraws_{};
    InvalidationCause damage_cause_{InvalidationCause::control};
    // Borrowed for the scope that set it; the damage reads only its id.
    const Control* damage_source_{};
    // The function that put the cause in force (DamageCauseScope), or null.
    const char* damage_site_{};
    // The invalidation trace's newest lines, oldest first, kept only while
    // the trace is on (invalidation_trace).
    std::vector<std::string> invalidation_trace_{};
    // The draw trace (set_draw_trace), made when it is turned on and
    // dropped when it is turned off: the kept frames, newest last, at most
    // `limit`; `next_sequence` numbers the next frame opened.
    struct DrawTraceState final : public LibraryAllocated {
        std::deque<DrawTraceFrame> frames{};
        std::size_t limit{};
        std::uint64_t next_sequence{1};
    };
    std::unique_ptr<DrawTraceState> draw_trace_{};
    DrawTraceHostReport draw_trace_host_{};
    // The frame the window's own notes join: the newest, or a new one when
    // the newest was drawn or presented. Only while the trace is on.
    DrawTraceFrame& open_draw_frame();
    // Records damage taken from plane `plane_index` (take_damage) or the
    // band's strips (take_band_presentation); nothing while the trace is
    // off or the region is empty.
    void note_draw_damage(std::size_t plane_index, const DamageRegion& damage);
    void note_draw_band(const DamageRegion& band);
    // notify_presented: the newest frame is on the screen.
    void note_draw_presented() noexcept;
    // While release_tree detaches the tree for the window's destruction:
    // nothing will be presented again, so the detach places no damage
    // (whose bounds would resolve the controls' looks outside any settle).
    bool releasing_tree_{};
    const Control* scroll_translating_{};
    Point scroll_translation_{};
    // The control the layout pass is arranging (its arrange and on_layout),
    // null outside them. Observing: the pass holds the control's strong
    // reference for the call.
    const Control* layout_arranging_{};
    // Layout liveness. The control the layout pass is measuring
    // (measure_dirty_recursive's measure call), null outside it, observed
    // as layout_arranging_ is; whether the control being arranged
    // invalidated its own layout from that arrange or its on_layout (set
    // by mark_dirty, cleared before each arrange); the controls that did
    // so in this flush with the bounds they were arranged in (observing,
    // cleared at each flush, capacity kept); and the codes already
    // reported, by control (a bit per code from layout_loop).
    const Control* layout_measuring_{};
    bool arranging_dirtied_itself_{};
    struct SelfDirtiedArrange final {
        const Control* control{};
        Rect bounds{};
    };
    std::vector<SelfDirtiedArrange> self_dirtied_arranges_{};
    std::unordered_map<std::uint64_t, std::uint32_t> layout_liveness_reported_{};
    // Whether `control`'s current recorded paint draws nothing (a layer
    // that only holds other controls). False when it has no current record.
    [[nodiscard]] bool records_no_paint(const Control& control) const noexcept;
    // Appends the visual bounds of `control` and the controls below it, in
    // an overlay attachment, that draw into `clip`.
    void collect_overlay_paint(const Control::Ptr& control, Rect clip, std::vector<Rect>& crossing) const;
    // Whether `control`'s last recorded paint left an opaque solid fill
    // over `clip` (window coordinates; DisplayChunk::opaque_cover).
    [[nodiscard]] bool opaque_fill_covers(const Control& control, Rect clip) const;
    // Whether a control outside `scroller`'s subtree paints into `clip` from
    // the backplane where no opaque fill covers the clip beneath the
    // scroller (`beneath_covered`). Appends the visual bounds of those that
    // paint into it from the overlay plane to `crossing`.
    [[nodiscard]] bool other_plane_crosses(const Control::Ptr& control, const Control& scroller,
                                           Rect clip, bool beneath_covered, std::vector<Rect>& crossing) const;
    // The shared tail of request_scroll_copy and request_content_scroll,
    // over the visible `clip` (window coordinates) of `source`'s moved
    // pixels: checks what lies beneath (unless `covered`, an opaque fill of
    // the source or an ancestor already covers the clip) and collects what
    // is drawn above into scroll_overlay_crossings_ (which the caller
    // cleared, and may have begun), then records the copy and its damage.
    // `translating`: the source's children moved with the copy in this
    // layout pass, so their moves damage nothing.
    [[nodiscard]] bool accept_scroll_copy(Control& source, Rect clip, Point offset, bool covered, bool translating);
    // Scratch for request_scroll_copy's overlay crossings.
    std::vector<Rect> scroll_overlay_crossings_;
    using PaintControlCheckpoint = detail::PaintControlCheckpoint;
    using PaintControlCheckpointList = detail::PaintControlCheckpointList;
    // Restores the paint pass's checkpoints, re-damages its rectangles and
    // releases the checkpoints (frame_.paint_checkpoints is left empty).
    void abandon_paint(std::uint64_t generation_before);
    // The blend study's count of the frame just replayed into `painter`
    // (count_display_blend): the frame's painted rectangles (window
    // coordinates) and the window's bounds as the replay's clip. Never
    // throws: a frame it cannot count is counted as refused. paint_timed
    // adds the paint's duration and folds the frame into the sums.
    void count_blend_frame(const detail::DisplayChunk& transaction, Painter& painter,
                           std::span<const Rect> painted, Rect window_bounds) noexcept;
    // The study's planes while it is on (null while off), the painted
    // rectangles in device pixels (reused each frame), the window's
    // setting, and the counts: frames, the last frame (pending until
    // paint_timed adds its duration) and the sums.
    std::unique_ptr<BlendStudyPlanes> blend_planes_{};
    std::vector<DevicePixelRect> blend_painted_{};
    stxlib::Optional<BlendStudyMode> blend_study_setting_{};
    std::uint64_t blend_frames_{};
    BlendFrameCounters blend_last_{};
    BlendFrameCounters blend_totals_{};
    bool blend_frame_pending_{};
    [[nodiscard]] Rect plane_paint_bounds(std::size_t index, Rect rectangle,
                                          bool explicit_request) const;
    [[nodiscard]] bool has_plane_damage() const noexcept;
    // Whether a paint is owed: a change during the last render, damage on
    // any plane, or a paint touch not yet settled (counted as owed until the
    // settle places it; a const root cannot settle). Damage is clipped to the client area and recorded for every
    // visible change, so it is what a paint can discharge. A control's own
    // paint-dirty mark is not owed: it only rebuilds the control's chunk when
    // a paint next reaches it, and a control outside the client area or a
    // viewport is never reached. Derived each time, so no overload of
    // take_damage, paint or a dirty mark can leave it stale.
    [[nodiscard]] bool paint_pending() const noexcept;
    // The theme engine's records of this window's keyed parts. A control's
    // records are released when it leaves the window.
    EnginePartTable engine_parts_;
    // engine_paint_material's slot: valid only during one paint_planned call.
    SurfaceMaterial engine_paint_material_{};
    // engine_run_material's slots: valid only during one paint_planned call.
    std::array<SurfaceMaterial, engine_run_material_count> engine_run_materials_{};
    // borrow_engine_paint_recipe's slot and whether it is lent: storage
    // reused by every paint, not state of the window.
    mutable ControlVisualRecipe engine_paint_recipe_{};
    mutable bool engine_paint_recipe_lent_{};
    // engine_unkept_assemblies' entries, made with the window, and the
    // entry replaced next.
    std::array<UnkeptPartAssembly, unkept_part_assembly_count> engine_unkept_assemblies_{};
    std::size_t engine_unkept_next_{};
    // One slot per attached control (property-capabilities study, decisions
    // 6 and 11): the controls touched since the last settle, by kind, and the
    // containers' resize registrations. A slot is assigned at attach and
    // released at detach.
    detail::tracker::Segment segment_{*this};
    // settle_dirty's index storage, reused across settles: each kind's
    // touched indices are taken into it and handed over as one batch. Its
    // incoming buffer is reserved to the table's slot count at attach
    // (reserve_incoming, which never moves a batch being read, so an attach
    // during a settle is safe), so a settle seldom grows it.
    stxlib::detail::BatchList<std::uint32_t> settle_indices_;
    // The attached controls (root and overlays) holding a display chunk,
    // kept where chunks are recorded, dropped, attached and detached (audit
    // N86) so the metric needs no tree walk.
    std::uint64_t display_cache_entries_{};
    // Advances at every dirty mark beyond paint (mark_dirty), so a kept
    // PointerHit can tell that nothing a hit reads was invalidated since.
    std::uint64_t mutation_sequence_{};
    // The controls whose layout request waits to be committed
    // (list_layout_deferred), and whether one could not be listed. A batch
    // list: commit_layout_requests takes it and lists again the controls
    // still waiting.
    stxlib::detail::BatchList<Control::WeakPtr> layout_deferred_controls_;
    bool layout_deferred_list_failed_{};
    // A localized paint mark's damage (mark_paint_dirty), in the control's
    // client coordinates, placed in the window at the settle. In mark order.
    // A batch list (audit H1: the settle walked this list while the damage
    // it placed appended to it): the settle drains it in rounds until empty,
    // so the regions the backplane readers append are placed in the same
    // settle, and an entry whose placement failed stays to be placed next.
    struct PendingLocalDamage final {
        detail::tracker::Slot slot{};
        Rect local_damage{};
    };
    stxlib::detail::BatchList<PendingLocalDamage> pending_local_damage_;
    // How a presentation (present_owed) was asked for is kept in the
    // segment's frame bits: present_explicit (explicit regions only),
    // present_whole and present_variant, cleared by the present engine.
    // Set while settle_states asks for a variant's presentation.
    bool presenting_variant_{};
    // The controls whose content regions await a gather (note_content_gather),
    // in note order; a control may appear more than once. A batch list: a
    // gather takes the batch, and a gather that notes again lists for the
    // next one.
    stxlib::detail::BatchList<detail::tracker::Slot> pending_content_gathers_;
    // gather_content_regions is running (its reentry guard).
    bool gathering_regions_{};
    // The frame phases running now, innermost last (FramePhase: settling,
    // the frame poll, the layout flush, prepare_frame, the engines, the
    // semantic snapshot, lifecycle notifications). Each is held by a
    // FramePhaseScope, so an exception leaves them as it found them; the
    // paint pass is frame_.cycle.phase().
    detail::FramePhaseStack frame_phases_{};
    // Reports into the base's metrics, which outlive it.
    MotionClock motion_clock_{*this};
    // The values the application publishes for the engine, in publication
    // order (E6).
    struct PublishedValue final {
        std::string name;
        double value{};
    };
    std::vector<PublishedValue> published_values_;
    stxlib::Optional<Point> engine_pointer_{};
    // The control whose display chunk is being recorded and its recorder,
    // while one is (E6); null otherwise. Observing: both live on the stack
    // of the paint that records.
    const Control* recording_control_{};
    // Who drew a ground awaiting a pattern with no part record (invalidation
    // study C7): the controls being recorded at the time, by stable ID, at
    // most maximum_pattern_drawers; whether one could not be recorded (none
    // being recorded, or too many), which repaints every control; and
    // whether the backplane drew one. Taken by damage_pattern_waiters.
    static constexpr std::size_t maximum_pattern_drawers = 64U;
    std::vector<std::string> pattern_drawers_{};
    bool pattern_drawers_unknown_{};
    bool backplane_awaits_pattern_{};
    detail::RecordingPainter* recording_painter_{};
    // While a control's specification runs: the recording
    // control's retained specification, which store_specified_part and
    // note_opaque_cover write; null otherwise. Observing: the block is the
    // recording control's, alive for the run.
    detail::tracker::SpecifiedParts* specifying_parts_{};
    // The specification run's item scope (PartItemScope), one value: none;
    // an open piece (the control's block that holds the table, the piece and
    // the row's origin in the recording control's coordinates); or a
    // keepable scope (the block, the row's piece and its new origin, and the
    // commands and entries recorded when it opened: keep() refuses once
    // anything was specified inside). Observing: the block is the recording
    // control's, alive for the run. A specification run saves the scope it
    // finds and restores it whole as it ends, so a run inside another
    // leaves the outer run's open piece as it was.
    struct NoItemScope final {};
    struct OpenItemPiece final {
        detail::tracker::SpecifiedParts* table{};
        std::uint32_t piece{};
        Point origin{};
    };
    struct KeepableItemPiece final {
        detail::tracker::SpecifiedParts* table{};
        std::uint32_t piece{};
        Point origin{};
        std::size_t commands{};
        std::size_t entries{};
    };
    using ItemScope = std::variant<NoItemScope, OpenItemPiece, KeepableItemPiece>;
    ItemScope item_scope_{};
    // Light-plane composites by ordinal (recording_light_raster): a count
    // of the recordings begun (present_from_specification and the immediate
    // path's record_display_chunk advance it), and the recording and
    // control whose light-plane parts are being counted.
    std::uint64_t recording_serial_{};
    std::uint64_t light_ordinal_serial_{};
    const Control* light_ordinal_control_{};
    std::uint32_t light_ordinal_{};
    // Published checking's part comparison: the subject
    // whose declaration is held for this specification run (null for none)
    // and the declaration.
    const Control* checked_declaration_control_{};
    PartGeometryBuffer checked_declaration_{};
    // Published checking: a part entry compared with its subject's class's
    // declaration (check_part_against_declaration in the specification
    // pass's source).
    void check_part_against_declaration(const Control& control, const PartPaint& part) noexcept;
    // Shared with every window constructed with the same resources; this
    // window is registered with them from construction to destruction.
    std::shared_ptr<ApplicationResources> resources_;
    // The display generation is frame_.cycle's (FrameCycle::display_generation).
    // The backplane's damage generation (E9-B); starts at 1.
    std::uint64_t backplane_generation_{1U};
    // Engine-part slots of backplane readers damaged while the engines
    // described: presented again once those descriptions are done.
    std::vector<std::size_t> backplane_readers_owed_{};
    // Damage to the backplane plane since the image was made: the bands
    // made again when the plane's signature changed (remake_backplane_bands).
    DamageRegion backplane_dirty_{};
    // The material's facts (backplane_facts) the held image was made from.
    std::uint64_t backplane_facts_{};
    // A backplane-plane chunk was replaced, or the plane's draw entries
    // changed, since the image was made: noted where it happens
    // (note_display_chunk_change, refresh_draw_order), never found by a walk.
    bool backplane_content_changed_{true};
    // The backplane plane's draw entries before a rebuild, compared after
    // it (backplane_entries_differ); capacity kept.
    std::vector<detail::DrawEntry> backplane_entries_before_{};
    // The backplane's own inputs changed since the image was made: it is
    // made whole.
    bool backplane_inputs_changed_{true};
    // A reader asked for the image and none was lent (engine_backplane):
    // the settle makes it before the frame ends.
    bool backplane_wanted_{};
    // While make_window_backplane runs: readers it damages are kept for
    // present_backplane_readers.
    bool making_backplane_{};
    // The held image, writable for remake_backplane_bands.
    std::shared_ptr<PartRaster> backplane_image_writable_{};
    using FrameRequestList =
        std::vector<std::shared_ptr<detail::ScheduledFrameRequest>>;
    // The window's frame schedule (scattered reads, ordered writes): read
    // as a sequence; its list changes only by admit (a new request, after
    // full()), cancel_all (every request disconnected and forgotten) and
    // forget_disconnected (compact_frame_requests). A request's own state
    // (its deadline, flags, connection) is the request's.
    class FrameRequestSchedule final {
    public:
        using const_iterator = FrameRequestList::const_iterator;
        [[nodiscard]] const_iterator begin() const noexcept { return list_.begin(); }
        [[nodiscard]] const_iterator end() const noexcept { return list_.end(); }
        [[nodiscard]] std::size_t size() const noexcept { return list_.size(); }
        [[nodiscard]] bool empty() const noexcept { return list_.empty(); }
        // No room for another request (maximum_scheduled_frame_requests).
        [[nodiscard]] bool full() const noexcept { return list_.size() >= maximum_scheduled_frame_requests; }
        // The newest request (after an admit).
        [[nodiscard]] detail::ScheduledFrameRequest& newest() const noexcept;
        // `request` joins as the newest (the list may grow).
        void admit(std::shared_ptr<detail::ScheduledFrameRequest> request);
        // Every request is disconnected and forgotten. These four are out
        // of line: ScheduledFrameRequest is complete only in the library's
        // sources (window_scheduler.cpp).
        void cancel_all() noexcept;
        // The disconnected requests are forgotten, the rest kept in order.
        void forget_disconnected() noexcept;

    private:
        FrameRequestList list_;
    };
    FrameRequestSchedule frame_requests_;
    // poll_frame's scratch (audit C10): the requests it walks, copied so a
    // callback may add or end requests, and the controls it invalidated.
    // Owned here so a poll allocates nothing once warm; both are emptied
    // when the poll ends (the copy's shared pointers are released), and
    // FramePhase::frame_poll keeps a nested poll from reusing them.
    FrameRequestList frame_poll_requests_ STXLIB_GUARDED_BY(this);
    std::unordered_set<std::uint64_t> frame_poll_invalidated_ STXLIB_GUARDED_BY(this);
    // Counts cancel_frame_requests calls, so that work which holds no
    // request while it waits (AnimationTimer) can tell it was cancelled.
    std::uint64_t frame_request_cancellations_{};
    std::shared_ptr<detail::WindowLifetime> lifetime_;
    // The Window this root is, set first by Window's constructor; null for a
    // root presented some other way. An attached
    // control's window() reads it through its segment's owner.
    detail::LendingPointer<Window> presenting_window_{};
    std::uint64_t update_depth_{};
    bool layout_dirty_{true};
    bool hit_test_dirty_{true};
    // Advances at the start of each bounded layout pass and once after the
    // last, so Control::measure_for_layout counts one control's measure
    // callbacks per pass, and calls between passes apart from either.
    std::uint64_t layout_pass_sequence_{1U};
    // Layout diagnostics and containing-block dependencies (stage L, phase
    // L5). A watch's dependents are the containers that registered it, by
    // identity with an observing reference (find_runtime_control walks the
    // tree); a container's path is the watches it registered, for removing
    // it. An overflowed watch keeps no further dependents and marks its
    // subtree for arrange instead, until it leaves the window.
    struct ContainingBlockDependent final {
        RuntimeId id{};
        Control::WeakPtr control{};
    };
    struct ContainingBlockWatch final {
        std::vector<ContainingBlockDependent> dependents{};
        bool overflowed{};
    };
    std::unordered_map<std::uint64_t, ContainingBlockWatch> containing_block_watches_{};
    std::unordered_map<std::uint64_t, std::vector<RuntimeId>> containing_block_paths_{};
    // Each absolutely positioned child's last containing block resolution.
    std::unordered_map<std::uint64_t, RuntimeId> containing_block_resolutions_{};
    std::uint64_t containing_block_subtree_arranges_{};
    std::vector<LayoutDiagnostic> layout_diagnostics_{};
    std::uint64_t dropped_layout_diagnostics_{};
    // The scroll copies owed to the settle (owe_scroll_copy), by the
    // scroller's runtime id; few at once.
    struct OwedScrollCopy final {
        std::uint64_t scroller{};
        Point moved{};
    };
    std::vector<OwedScrollCopy> owed_scroll_copies_{};
    // The layout audit (set_layout_audit).
    bool layout_audit_{};
    std::vector<LayoutAuditRun> layout_runs_{};
    std::uint64_t dropped_layout_runs_{};
    // The exact text extents the provider measured, kept per window and
    // keyed on its measurement identity, the text and the font
    // (measure_text_extent_utf8), so text measured again with nothing it
    // depends on changed is not shaped again; emptied when it holds
    // maximum_kept_text_extents entries or maximum_kept_text_bytes of text.
    struct KeptTextExtent final {
        std::uint64_t identity{};
        std::string text{};
        FontSpec font{};
        TextExtent extent{};
    };
    mutable std::unordered_multimap<std::uint64_t, KeptTextExtent> kept_text_extents_{};
    mutable std::size_t kept_text_bytes_{};
    // The visible-area guarantee. The owners queued for this
    // flush's check (observing references, cleared after it, capacity
    // kept; each queued owner's slot carries the segment's
    // viewport_check_queued mark, cleared at each flush); the records now
    // and, at the same index, whose and which kind each is.
    struct OverflowRecordKey final {
        Control::WeakPtr owner{};
        OverflowScope scope{OverflowScope::children};
    };
    stxlib::Vector<Control::WeakPtr> viewport_checks_{};
    stxlib::Vector<OverflowRecord> overflow_records_{};
    stxlib::Vector<OverflowRecordKey> overflow_record_keys_{};
    std::uint64_t dropped_overflow_records_{};
    // Holds PaintPhase::capturing for an offscreen capture's recording and
    // replay (capture_window, capture_control, snapshot_control), as paint
    // holds PaintPhase::painting for its pass. Begun only while no pass
    // runs. Its end returns the phase to idle, writes the image atlas fills deferred meanwhile and
    // schedules the input deferred meanwhile, as paint's end does; it never
    // throws. A capture at another scale than the window's sets
    // frame_.transient_recording_scale to it for the lease.
    class CapturePaintLease final {
    public:
        CapturePaintLease(SurfaceRoot& root, double capture_scale) noexcept;
        ~CapturePaintLease();
        CapturePaintLease(const CapturePaintLease&) = delete;
        CapturePaintLease& operator=(const CapturePaintLease&) = delete;
        CapturePaintLease(CapturePaintLease&&) = delete;
        CapturePaintLease& operator=(CapturePaintLease&&) = delete;

    private:
        SurfaceRoot& root_;
    };
    // The roots of the in-surface overlays whose owner is `subtree` or one
    // of its descendants, in the window's overlay order, into `roots`
    // (cleared first): what snapshot_control and capture_control draw over
    // the subtree.
    void gather_owned_overlays(const Control& subtree, std::vector<Control::Ptr>& roots) const;
    std::deque<DeferredInput> deferred_inputs_;
    std::uint64_t deferred_inputs_received_{};
    std::uint64_t deferred_inputs_delivered_{};
    // A scale change waits for the settle's scale step (settle_scale_change,
    // run by ensure_layout before the layout pass).
    bool scale_settle_owed_{};
    std::uint64_t deferred_input_moves_coalesced_{};
    std::uint64_t deferred_drag_overs_coalesced_{};
    std::uint64_t deferred_inputs_rejected_{};
    std::uint64_t deferred_inputs_abandoned_{};
    std::uint64_t deferred_input_faults_{};
    std::uint64_t deferred_input_drains_{};
    // The posted drain: queued exactly while its operation is pending, so
    // a post the dispatcher refused (in teardown) reads as not queued and
    // the next deferral posts again (state-machine audit A5).
    DispatchOperation deferred_input_drain_operation_;
    [[nodiscard]] bool deferred_input_drain_queued() const noexcept {
        return deferred_input_drain_operation_.pending();
    }
    bool draining_deferred_input_{};
    // close_overlay calls under way: the overlays it closes inside the one
    // it closes nest at most maximum_overlay_depth deep.
    std::size_t overlay_close_depth_{};
    bool second_layout_pass_requested_{};
    // What the host reported (set_occluded) and the native window's state
    // (set_native_window_state); occluded_ is derived from the two
    // (apply_occlusion) and written nowhere else, so the window rests while
    // minimized on every host, whether or not its OS also reports occlusion
    // (THROW_INVENTORY I.3).
    bool host_occluded_{};
    NativeWindowState native_window_state_{NativeWindowState::normal};
    bool occluded_{};
    // The paint wake owed asks for a present alone (request_present_wake).
    bool present_wake_alone_{};
    // A host high-contrast palette change was recorded and the settle has
    // not applied it yet (show_host_high_contrast, apply_host_high_contrast).
    bool host_high_contrast_changed_{};
    // The hit slop in force (hit_slop) and the one set_hit_slop recorded for
    // the next settle.
    bool hit_slop_{true};
    bool hit_slop_requested_{true};
    void apply_occlusion();
    // The display timing frames are paced to (set_display_timing), and the
    // latest presentation time a poll handed to its frames, which the next
    // never precedes.
    DisplayTiming display_timing_{};
    // Measures the timing from noted presentation completions
    // (note_presentation_completed).
    DisplayTimingEstimator presentation_estimator_{};
    FrameTime last_presentation_time_{};
    // A host wake (the paint wake, the schedule wake): the host's handler
    // and whether a wake was handed to it and not yet answered. Written
    // only by install (the host's handler, nothing owed), release (none),
    // arm (handed, before the handler runs), acknowledge (the host
    // answered) and cancel (the handler threw: not handed, a later request
    // retries).
    class HostWake final {
    public:
        [[nodiscard]] bool installed() const noexcept { return static_cast<bool>(handler_); }
        [[nodiscard]] bool pending() const noexcept { return pending_; }
        void install(std::function<void()> handler) {
            handler_ = std::move(handler);
            pending_ = false;
        }
        void release() noexcept {
            handler_ = nullptr;
            pending_ = false;
        }
        void arm() noexcept { pending_ = true; }
        // Runs the host's handler; false when it threw. The wake is
        // advisory: a throw is the host's, and a later request retries.
        [[nodiscard]] bool call() const noexcept {
            try {
                handler_();
            } catch (...) {
                return false;
            }
            return true;
        }
        void acknowledge() noexcept { pending_ = false; }
        void cancel() noexcept { pending_ = false; }

    private:
        std::function<void()> handler_;
        bool pending_{};
    };
    HostWake paint_wake_;
    // Ambient wakes running now (their invalidations do not hold settling).
    std::uint32_t ambient_wake_depth_{};
    // Paint not made by an ambient wake: counted as it is asked for, and
    // the count the last completed paint had drawn (or the damage drained).
    // A paint completes the settling work it started with even while an
    // ambient effect (AI mode's stripes, the band) keeps damage coming, so
    // the window settles without the damage ever draining (MCP round 3: an
    // act waited out its 5 s with the stripes moving).
    std::uint64_t settling_revision_{1U};
    std::uint64_t painted_settling_revision_{};
    std::uint64_t lease_settling_revision_{};
    // Pending: a schedule wake was handed to the host and its poll has not
    // run yet.
    HostWake schedule_wake_;
    std::uint64_t semantic_generation_{1U};
    // The focused node the author diagnostic last looked at (0: none), and
    // the diagnostics written (semantic_author_diagnostic_count).
    std::uint64_t diagnosed_focus_{};
    std::uint64_t semantic_author_diagnostics_{};
    HostServices* host_services_{};
    // Compositor cooperation. `host_session_bound_` is set by the
    // first HostSession and never cleared; it ends declare_non_opaque.
    bool host_session_bound_{};
    bool non_opaque_declared_{};
    // declare_content_surface: the backplane is clear over a non-opaque
    // grant and follows no theme backdrop chain.
    bool content_surface_declared_{};
    CompositorState compositor_state_{};
    WindowBackdropRequest backdrop_request_{};
    // Whether backdrop_request_ is the application's (request_backdrop)
    // rather than the theme's.
    bool application_backdrop_request_{};
    WindowBackdropGrant backdrop_grant_{};
    Event<const WindowBackdropGrant&> backdrop_changed_;
    // The chain in force (set_backdrop_chain); none by default.
    stxlib::Optional<BackdropChain> backdrop_chain_{};
    // This window's state in its application run, while it is a ready
    // window of one (detail::attach_application_window); observed, never
    // owned. Empty for a window outside a run.
    std::weak_ptr<detail::ApplicationWindowState> application_window_{};
    // The client size recorded for the next present (owe_host_client_size),
    // and the last one the host was asked for.
    stxlib::Optional<Size> owed_host_client_size_{};
    stxlib::Optional<Size> asked_host_client_size_{};
    // Asks the host for the owed client size, at an accepted present.
    void apply_owed_host_client_size();
    // Whether backdrop_chain_ is the application's (set_backdrop_chain)
    // rather than the theme's.
    bool application_backdrop_chain_{};
    // Puts `chain`, valid or none, in force: the implied request, the
    // backplane and the repaint (set_backdrop_chain's effects). False when
    // a backdrop_changed handler destroyed the window.
    [[nodiscard]] bool apply_backdrop_chain(const stxlib::Optional<BackdropChain>& chain);
    // Whether the band is composed at present time (asked for, and a
    // framebuffer painter installed).
    [[nodiscard]] bool band_composed_at_present() const noexcept;
    // The band's strips `widths` wide, widened to the corners' reach where
    // the host rounds the window (what damage_band_strips damages).
    [[nodiscard]] std::array<Rect, 4> band_reach_strips(Insets widths) const noexcept;
    // Damages the strips in the paint and releases the rendered ones: the
    // band moved into or out of the raster.
    void repaint_band_strips();
    // Renders the strips at `devices` and `scale` into their framebuffers
    // unless they are current; false when the painter gives none.
    bool render_band_strips(const std::array<DevicePixelRect, 4>& devices, double scale);
    // compose_band and compose_band_region's kernel: the band source-over
    // onto `target`, whose pixel (0, 0) is the frame's (`origin_x`,
    // `origin_y`), inside `clip` (frame device pixels, already within
    // `target`), with the strips of a `frame_width` by `frame_height` frame;
    // then the focus ring over both (compose_focus_ring).
    void compose_band_onto(const InvalidationOverlayTarget& target, std::int32_t origin_x, std::int32_t origin_y,
                           std::uint32_t frame_width, std::uint32_t frame_height, double scale,
                           DevicePixelRect clip);
    // The shown focus ring composed at present time, after the band (owner
    // ruling, 2026-12-15: the ring is a splash on top, never under the
    // band): its pieces inside `clip`, source-over onto `target` as
    // compose_band_onto places it.
    void compose_focus_ring(const InvalidationOverlayTarget& target, std::int32_t origin_x, std::int32_t origin_y,
                            DevicePixelRect frame, double scale, DevicePixelRect clip);
    // The device rectangles that cover the shown ring's stroke in `frame`
    // at `scale`, apart from one another: the whole reach for a small ring,
    // else its four runs. Empty while no ring is composed at present time.
    [[nodiscard]] FocusRingPieces focus_ring_pieces(DevicePixelRect frame, double scale) const noexcept;
    // Adds the ring's pieces to `areas`, in window logical units.
    void add_focus_ring_areas(DamageRegion& areas) const;
    // Renders `piece` into `kept` unless it is current; false when the
    // painter gives no framebuffer.
    bool render_focus_ring_piece(FocusRingSplashPiece& kept, const FocusRingPiece& piece, double scale);
    void release_focus_ring_splash() noexcept;
    // Whether `position` (client coordinates) lies in the reserved band.
    [[nodiscard]] bool band_contains(Point position) const noexcept;
    // Draws the band over every plane, clipped to each painted rectangle
    // (paint_rectangles' last step).
    void paint_band(Painter& candidate, std::span<const Rect> painted);
    // Draws a march's or a sweep's pattern along `outline` (the band's
    // center line), `width` wide, inside paint_band's clip.
    void paint_band_pattern(Painter& candidate, PaintPathView outline, double width);
    // next_wake's search, leaving out ambient wakes when `settling`.
    [[nodiscard]] stxlib::Optional<FrameTime> earliest_wake(bool settling) const noexcept;
    // The motion wake: a flash changes phase, or a cycle moves a frame;
    // the strips are damaged, and the next wake is armed while the motion
    // still runs.
    void band_flash_due(FrameTime now);
    // The flash wake's target (window_band.cpp).
    struct BandFlashWake;
    // Show me's deadline target (surface_root_focus_ring.cpp).
    struct PointOutWake;
    // Draws what the last gather found; gathers nothing (stage C, 2.3: the
    // gather runs in settle_for_presenting, before presenting).
    void paint_model_veil(Painter& candidate, std::span<const Rect> painted);
    // The veil's gather when it is due (shown, not under high contrast, and
    // the semantic generation or the layout pass count moved since the last
    // one): called by the handover, never while presenting.
    void gather_model_veil_if_due();
    // The material the window's backplane is drawn from (PLAN.md §4.1), by
    // the presentation and the engine's backplane image alike: the theme's
    // base for the granted backdrop when it has one, else the window
    // recipe's material for `context`. With a backdrop chain that has a
    // tint (and no high contrast) the tint takes the base's place: with its
    // alpha over a non-opaque grant (what lies behind is the system's
    // material: the CPU side adds only the tint), opaque over `opaque` (the
    // chain's fallback, BackdropChainResolution::solid). A copy: the
    // chain's tint is not held by the theme.
    [[nodiscard]] SurfaceMaterial backplane_base(const ControlVisualContext& context) const;
    // The request the window makes while its application has made none: a
    // chain with a blur asks for the main window's material, falling back to
    // transparent; otherwise the theme's request.
    [[nodiscard]] WindowBackdropRequest implied_backdrop_request() const;
    // The application's keyboard-command table, read while the window holds
    // none of its own (key_map): taken by reference when the window joins
    // (no allocation), and kept if the application goes first, as its
    // resources are. Null for a window that joined none.
    std::shared_ptr<KeyBindings> inherited_key_bindings_{};
    // The window's rules (rules()), null until first used. Made by the
    // rules library (gui_forms_controls), whose deleter the pointer carries,
    // so the core never names RuleSet's members. offer_key_rules_ is the key
    // route's entry into them, set with them: route_key calls it first, and
    // a true result (a consuming rule) ends the key. offer_mouse_rules_ is
    // offer_mouse_rules' entry, with the same result.
    // Both null without rules.
    std::shared_ptr<RuleSet> rules_{};
    bool (*offer_key_rules_)(RuleSet& rules, KeyEvent& event){};
    bool (*offer_mouse_rules_)(RuleSet& rules, detail::MouseRuleEvent event, Control& control,
                               const MouseEventArgs* arguments){};
    // The paint and frame state (detail::FrameState).
    detail::FrameState frame_{};
    // The live-surface frames the last paint drew from controls' paint
    // (Painter::take_painted_live_frames) and that paint's revision: reported
    // shown to their surfaces when a receipt of that revision is presented
    // (notify_presented), newer than the presented revision or repeating it
    // (a paint that drew only live frames leaves the revision unchanged). A
    // newer paint replaces them unreported, as its frames supersede theirs.
    std::vector<PaintedLiveFrame> painted_live_frames_{};
    std::uint64_t painted_live_revision_{};
    // Reports painted_live_frames_ shown when `receipt` is of their paint.
    void report_painted_live_frames(PaintReceipt receipt);
    // Live frames drawn into the window's own framebuffers (the backplane
    // replay, the band strips), which the next paint's receipt carries to
    // the screen with its own (keep_offscreen_live_frames).
    std::vector<PaintedLiveFrame> offscreen_live_frames_{};
    // Takes the live frames `framebuffer`'s painter drew into
    // offscreen_live_frames_.
    void keep_offscreen_live_frames(PaintFramebuffer& framebuffer);

protected:
    // The owned_ accessors of the two members whose types are declared
    // with them above (as the protected primitives' owned_ accessors).
    [[nodiscard]] BandRecord& owned_band() noexcept { return band_; }
    [[nodiscard]] const BandRecord& owned_band() const noexcept { return band_; }
    [[nodiscard]] OverlayList& owned_overlays() noexcept { return overlays_; }
    [[nodiscard]] const OverlayList& owned_overlays() const noexcept { return overlays_; }
};

namespace detail {

// One layout of SurfaceRoot per program (an ODR guard, #483). Every unit
// that includes this header refers to the marker named by the size and
// alignment it sees; the core library defines the marker of its own layout
// only (surface_root.cpp). A unit that compiles SurfaceRoot otherwise (other
// definitions, another header) names a marker nothing defines, and the link
// fails, instead of two libraries reading each other's members at the wrong
// offsets: the surface host's inline set_scroll_copies_supported wrote its
// bool where core read scroll_copies_. A layout that keeps its size while
// moving members passes this guard; tools/layout_probe compares offsets.
template <std::size_t Size, std::size_t Alignment>
struct SurfaceRootLayout final {
    static const std::int32_t marker;
};

#if defined(__GNUC__) || defined(__clang__)
[[gnu::used]] static const std::int32_t* const surface_root_layout_marker =
    &SurfaceRootLayout<sizeof(SurfaceRoot), alignof(SurfaceRoot)>::marker;
#endif

} // namespace detail

} // namespace gui_forms

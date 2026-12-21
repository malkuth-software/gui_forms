#include "../../anatomy/field_tables.hpp"
#include "gui_forms/surface_root/sub_surface/sub_surface_host.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/theme/theme/theme.hpp"

#include "gui_forms/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../../failure/proven_calls.hpp"
#include "../access/surface_request_access.hpp"
#include "../access/surface_forwarding_access.hpp"
#include "sub_surface_nodes.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace gui_forms {

namespace {

// The device extent of a logical one at `scale`, rounded outward (resize
// rule 2); zero when it is empty or does not fit.
[[nodiscard]] std::uint32_t device_extent(double logical, double scale) noexcept {
    const double extent = std::ceil(logical * scale);
    if (!std::isfinite(extent) || extent < 1.0) {
        return 0U;
    }
    if (extent > static_cast<double>(std::numeric_limits<std::int32_t>::max())) {
        return 0U;
    }
    return gui_forms::detail::saturating_cast<std::uint32_t>(extent);
}

// A request's tooltip item ID among the host's items.
constexpr std::string_view request_item_prefix = "sub-surface-request.";
// An abandoned thread's last frame is drawn at this opacity: veiled, so it
// reads as a frame nothing will replace.
constexpr double abandoned_frame_opacity = 0.5;

[[nodiscard]] std::string request_item_id(std::uint64_t id) {
    std::string item(request_item_prefix);
    item += std::to_string(id);
    return item;
}

// The request ID an item ID names; zero for an ID that is not a request's.
[[nodiscard]] std::uint64_t request_id_of(std::string_view item_id) noexcept {
    if (text_slice(item_id, 0, request_item_prefix.size()) != request_item_prefix) {
        return 0U;
    }
    const std::string_view digits = text_slice(item_id, request_item_prefix.size());
    std::uint64_t id = 0U;
    const std::from_chars_result parsed = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size()) {
        return 0U;
    }
    return id;
}

// The node helpers (sub_surface_nodes.hpp).
using detail::find_sub_surface_node;
using detail::SubSurfaceNodeTarget;
using detail::translate_sub_surface_nodes;

} // namespace

class SubSurfaceHost::RequestTarget final : public SubSurfaceRequestTarget {
public:
    explicit RequestTarget(SubSurfaceHost& host) noexcept : host_(&host) {}
    void receive_request(const SubSurfaceRequest& request) override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).receive_request(request);
    }
    void receive_revoke(std::uint64_t id) override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).receive_revoke(id);
    }
    // The host stopped this target's thread or is going away.
    void revoke() noexcept { host_ = nullptr; }

private:
    // Observes the host that owns this object; null once revoked.
    SubSurfaceHost* host_{};
};

class SubSurfaceHost::AlertRelay final : public SurfaceRequestAnswer {
public:
    explicit AlertRelay(SubSurfaceHost& host) noexcept : host_(&host) {}
    void request_answered(const SurfaceRequestOutcome& outcome) override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).relay_alert(outcome);
    }
    // The host stopped the thread these alerts were raised for.
    void revoke() noexcept { host_ = nullptr; }

private:
    // Observes the host that owns this object; null once revoked.
    SubSurfaceHost* host_{};
};

class SubSurfaceHost::KeyReturn final : public SubSurfaceKeyReturn {
public:
    explicit KeyReturn(SubSurfaceHost& host) noexcept : host_(&host) {}
    void return_unhandled_key(const KeyEvent& event, std::uint64_t) override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).continue_returned_key(event);
    }
    // The host stopped this target's thread or is going away.
    void revoke() noexcept { host_ = nullptr; }

private:
    // Observes the host that owns this object; null once revoked.
    SubSurfaceHost* host_{};
};

class SubSurfaceHost::SemanticsNotice final : public SubSurfaceSemanticsListener {
public:
    explicit SemanticsNotice(SubSurfaceHost& host) noexcept : host_(&host) {}
    void sub_surface_semantics_changed() override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).take_sub_surface_semantics();
    }
    // The host stopped this target's thread or is going away.
    void revoke() noexcept { host_ = nullptr; }

private:
    // Observes the host that owns this object; null once revoked.
    SubSurfaceHost* host_{};
};

class SubSurfaceHost::Notices final : public SubSurfaceEndListener, public LiveSurfacePairingListener {
public:
    explicit Notices(SubSurfaceHost& host) noexcept : host_(&host) {}
    void sub_surface_ended() override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).notice_thread_ended();
    }
    void live_surface_pairing_missed(std::uint64_t content_tag) override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).notice_pairing_missed(content_tag);
    }
    void live_surface_framebuffer_available() override {
        if (host_ == nullptr) {
            return;
        }
        (*host_).notice_framebuffer_available();
    }
    void stopped(const SubSurfaceStopped& stopped) {
        if (host_ == nullptr) {
            return;
        }
        (*host_).notice_stopped(stopped);
    }
    // The host is going away.
    void revoke() noexcept { host_ = nullptr; }

private:
    // Observes the host that owns this object; null once revoked.
    SubSurfaceHost* host_{};
};

std::weak_ptr<LiveSurfacePairingListener> SubSurfaceHost::pairing_listener() const noexcept {
    const std::shared_ptr<LiveSurfacePairingListener> listener = notices_;
    return listener;
}

// Posted by the host to the window's dispatcher when it stopped its
// thread: raises `stopped` after the stop, unless the host went first.
class SubSurfaceHost::PostedStop final {
public:
    PostedStop(std::weak_ptr<Notices> notices, SubSurfaceStopped stopped) noexcept
        : notices_(std::move(notices)), stopped_(std::move(stopped)) {}
    void operator()() const {
        const std::shared_ptr<Notices> notices = notices_.lock();
        if (!notices) {
            return;
        }
        (*notices).stopped(stopped_);
    }

private:
    std::weak_ptr<Notices> notices_;
    SubSurfaceStopped stopped_{};
};

class SubSurfaceHost::PostedEnd final {
public:
    explicit PostedEnd(std::weak_ptr<Notices> notices) noexcept : notices_(std::move(notices)) {}
    void operator()() const {
        const std::shared_ptr<Notices> notices = notices_.lock();
        if (!notices) {
            return;
        }
        (*notices).sub_surface_ended();
    }

private:
    std::weak_ptr<Notices> notices_;
};

namespace {

// The events SubSurfaceHost adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> sub_surface_host_interactions{{
    {.name = "stopped", .payload = "SubSurfaceStopped", .mutable_payload = false},
    {.name = "pairing_missed", .payload = "std::uint64_t", .mutable_payload = false},
}};

} // namespace

SubSurfaceHost::SubSurfaceHost(StableId stable_id)
    : Control(std::move(stable_id)), notices_(gui_forms::detail::make_library_shared<Notices>(*this)) {
    focusable = true;
    // The sub-surface's tooltip requests are this host's tooltip parts.
    set_publishes_item_tool_tips(true);
    // Media: a design size is contained with no floor and enlarged up to
    // maximum_viewport_scale (stage VA, section 8).
    viewport_fit = media_viewport_fit;
}

bool SubSurfaceHost::shows_media_content() const noexcept { return true; }

SubSurfaceHost::~SubSurfaceHost() {
    // Notices already posted find the host gone; the stop below posts one
    // that finds the same.
    (*notices_).revoke();
    stop_thread();
}

void SubSurfaceHost::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), sub_surface_host_interactions.begin(),
                        sub_surface_host_interactions.end());
}

void SubSurfaceHost::notice_thread_ended() {
    // A notice of a thread the host has stopped since, or already noticed,
    // or of an earlier thread while a newer one runs, raises nothing.
    if (!running_ || (*running_).end_noticed) {
        return;
    }
    const SubSurfaceState state = running_thread().state();
    if (state != SubSurfaceState::failed && state != SubSurfaceState::crashed && state != SubSurfaceState::killed) {
        return;
    }
    (*running_).end_noticed = true;
    // A ManagedThread's own end: a crash, or a budget that ran out (a kill
    // the host did not ask for).
    const SubSurfaceStopped ended = state == SubSurfaceState::failed    ? SubSurfaceStopped::failed(running_thread().failure())
                                    : state == SubSurfaceState::crashed ? SubSurfaceStopped::crashed(running_thread().failure())
                                                                        : SubSurfaceStopped::killed();
    gui_forms::detail::call_out_last(stopped_, ended);
}

void SubSurfaceHost::notice_stopped(const SubSurfaceStopped& stopped) {
    gui_forms::detail::call_out_last(stopped_, stopped);
}

void SubSurfaceHost::notice_pairing_missed(std::uint64_t epoch) {
    gui_forms::detail::call_out_last(pairing_missed_, epoch);
}

void SubSurfaceHost::notice_framebuffer_available() {
    if (!running_ || (!framebuffer_missing_ && !text_measure_missing_)) {
        return;
    }
    // Sent like an environment change: same size, a new epoch, and the
    // framebuffers configure_region makes for what is missing. A window
    // still without a painter sends nothing until this notice.
    environment_changed_ = true;
    configure_region();
}

void SubSurfaceHost::set_content(std::unique_ptr<SubSurfaceContent> content, bool opaque) {
    adopt_content(content, opaque);
}

void SubSurfaceHost::adopt_content(std::unique_ptr<SubSurfaceContent>& content, bool opaque) {
    require_mutable();
    const bool had_requests = !requests_.empty();
    const bool had_semantics = static_cast<bool>(semantics_);
    // Without new content an abandoned thread's last frame stays, dimmed
    // (repainted by the invalidate below).
    stop_thread(!content);
    // A tooltip the old content asked for closes.
    SurfaceRoot* const root = attached_surface_root();
    if (had_requests && root != nullptr) {
        detail::SurfaceRequestAccess::tool_tip_items_changed(*root, *this);
    }
    content_ = std::move(content);
    opaque_ = opaque;
    redraw_requested_ = false;
    pending_update_.reset();
    configure_region();
    invalidate(had_semantics ? Dirty::paint | Dirty::semantics : Dirty::paint);
}

std::uint64_t SubSurfaceHost::redraw_all(std::unique_ptr<SubSurfaceContentUpdate> update) {
    require_mutable();
    redraw_requested_ = true;
    pending_update_ = std::move(update);
    const std::uint64_t before = content_epoch_;
    configure_region();
    // Not sent: the update waits for the first configuration.
    if (redraw_requested_ || content_epoch_ == before) {
        return 0U;
    }
    return content_epoch_;
}

SubSurfaceState SubSurfaceHost::state() const {
    if (!running_) {
        return last_stop_;
    }
    const SubSurfaceState state = running_thread().state();
    return state;
}

std::string SubSurfaceHost::failure() const {
    if (!running_) {
        return std::string{};
    }
    std::string failure = running_thread().failure();
    return failure;
}

stxlib::ManagedThreadDiagnostics SubSurfaceHost::managed_diagnostics() const noexcept {
    if (running_) {
        const stxlib::ManagedThreadDiagnostics result = running_thread().managed_diagnostics();
        return result;
    }
    if (retired_thread_) {
        const stxlib::ManagedThreadDiagnostics result = (*retired_thread_).managed_diagnostics();
        return result;
    }
    const stxlib::ManagedThreadDiagnostics none{};
    return none;
}

SubSurfaceStatistics SubSurfaceHost::statistics() const {
    if (!running_) {
        return SubSurfaceStatistics{};
    }
    const SubSurfaceStatistics statistics = running_thread().statistics();
    return statistics;
}

WindowDispatcher SubSurfaceHost::dispatcher() const {
    if (!running_) {
        return WindowDispatcher{};
    }
    const WindowDispatcher dispatcher = running_thread().dispatcher();
    return dispatcher;
}

void SubSurfaceHost::arrange(Rect final_bounds) {
    Control::arrange(final_bounds);
    configure_region();
}

void SubSurfaceHost::set_termination_grace(std::chrono::milliseconds grace) {
    require_mutable();
    termination_grace_ = std::clamp(grace, std::chrono::milliseconds(0), maximum_sub_surface_termination_grace);
    if (running_) {
        running_thread().set_termination_grace(termination_grace_);
    }
}

void SubSurfaceHost::on_paint(Painter& painter, Rect) {
    if (!running_ && !abandoned_frame_) {
        return;
    }
    const Rect bounds{0.0, 0.0, committed_arranged_bounds().width, committed_arranged_bounds().height};
    if (!running_) {
        // An abandoned thread's last frame, veiled by drawing it dimmed:
        // nothing newer will come.
        painter.save();
        painter.clip_rect(bounds);
        painter.draw_live_surface(abandoned_frame_, abandoned_destination_, abandoned_frame_opacity);
        painter.restore();
        return;
    }
    // A cover reaches past the region; the region cuts it.
    painter.save();
    painter.clip_rect(bounds);
    painter.draw_live_surface((*running_).surface, placement_.destination, 1.0);
    painter.restore();
}

bool SubSurfaceHost::scales_design_space() const noexcept { return true; }

stxlib::Optional<double> SubSurfaceHost::applied_viewport_scale() const noexcept {
    if (!placement_.applied) {
        return stxlib::Optional<double>::none();
    }
    const stxlib::Optional<double> scale = stxlib::Optional<double>::of(placement_.scale);
    return scale;
}

SubSurfaceHost::ContentPlacement SubSurfaceHost::content_placement() const noexcept {
    const Rect bounds = committed_arranged_bounds();
    const Rect region{0.0, 0.0, bounds.width, bounds.height};
    const Size design = design_size.read();
    ContentPlacement placement{};
    if (design.width <= 0.0 || design.height <= 0.0) {
        placement.logical = Size{bounds.width, bounds.height};
        placement.scale = 1.0;
        placement.destination = region;
        placement.applied = false;
        return placement;
    }
    const ViewportPlacement placed = place_viewport_content(design, region, viewport_fit.read());
    placement.logical = design;
    placement.scale = placed.scale;
    placement.destination = placed.destination;
    placement.applied = placed.applied == OverflowAnswer::contain || placed.applied == OverflowAnswer::cover;
    return placement;
}

Point SubSurfaceHost::content_point(Point local) const noexcept {
    const Point content{(local.x - placement_.destination.x) / placement_.scale,
                        (local.y - placement_.destination.y) / placement_.scale};
    return content;
}

Rect SubSurfaceHost::local_rectangle(Rect content) const noexcept {
    const Rect local{placement_.destination.x + content.x * placement_.scale,
                     placement_.destination.y + content.y * placement_.scale, content.width * placement_.scale,
                     content.height * placement_.scale};
    return local;
}

namespace {

constexpr stx::Array<PartField<SubSurfaceHost::Parts>, 3> sub_surface_host_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &SubSurfaceHost::Parts::region},
    {.declaration = {.name = "content", .role = PartRole::content, .composed_from = {}, .states = {}},
     .member = &SubSurfaceHost::Parts::content},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &SubSurfaceHost::Parts::focus},
}};

constexpr stx::Array<StateField<SubSurfaceHost::States>, 5> sub_surface_host_state_fields{{
    {.state = AnatomyState::normal, .member = &SubSurfaceHost::States::normal},
    {.state = AnatomyState::enabled, .member = &SubSurfaceHost::States::enabled},
    {.state = AnatomyState::disabled, .member = &SubSurfaceHost::States::disabled},
    {.state = AnatomyState::focused, .member = &SubSurfaceHost::States::focused},
    {.state = AnatomyState::focus_visible, .member = &SubSurfaceHost::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 3> sub_surface_host_parts = part_declarations(sub_surface_host_part_fields);
constexpr stx::Array<AnatomyState, 5> sub_surface_host_states = state_declarations(sub_surface_host_state_fields);

constexpr ControlAnatomy sub_surface_host_anatomy{
    .control_id = "sub_surface_host",
    .parts = sub_surface_host_parts,
    .states = sub_surface_host_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

void SubSurfaceHost::set_publishes_semantics(bool publishes) {
    require_mutable();
    if (publishes == publishes_semantics_) {
        return;
    }
    publishes_semantics_ = publishes;
    Window* const window = attached_window();
    if (!publishes && running_ && (*running_).semantics_notice) {
        // Notices already posted find the listener revoked; the thread posts
        // no more.
        (*(*running_).semantics_notice).revoke();
        (*running_).semantics_notice.reset();
        running_thread().set_semantics_listener(WindowDispatcher{}, std::weak_ptr<SubSurfaceSemanticsListener>{});
    } else if (publishes && running_ && window != nullptr) {
        (*running_).semantics_notice = gui_forms::detail::make_library_shared<SemanticsNotice>(*this);
        running_thread().set_semantics_listener((*window).dispatcher(), (*running_).semantics_notice);
    }
    semantics_.reset();
    // The newest snapshot the running sub-surface published, if any.
    if (publishes) {
        take_sub_surface_semantics();
    }
    invalidate(Dirty::semantics);
}

void SubSurfaceHost::set_pacing(const LivePacingPolicy pacing) {
    require_mutable();
    if (!valid_live_pacing_policy(pacing)) {
        throw std::invalid_argument("a sub-surface's pacing needs a defined pacing and 1 or 2 frames in flight");
    }
    if (pacing.pacing == pacing_.pacing && pacing.frames_in_flight == pacing_.frames_in_flight) {
        return;
    }
    pacing_ = pacing;
    // Sent as an environment change: a running sub-surface reconfigures its
    // LiveSurface under a new content epoch; one not yet started takes it
    // with its first configuration.
    environment_changed_ = true;
    configure_region();
}

SemanticDescriptor SubSurfaceHost::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    if (!publishes_semantics_) {
        // Neither a node nor descendants: the virtual children are empty too.
        descriptor.exposed = false;
        return descriptor;
    }
    descriptor.role = SemanticRole::pane;
    descriptor.name = accessible_name.read().empty() ? "Sub-surface" : accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> SubSurfaceHost::semantic_virtual_children() const {
    if (!publishes_semantics_ || !semantics_) {
        return {};
    }
    std::vector<SemanticNode> nodes = (*semantics_).roots;
    std::string prefix(stable_id().value());
    prefix += '.';
    // Through the host's window frame too (stage VA): a host inside a
    // contained subtree publishes its nodes where they are seen.
    const ScaleFrame frame = window_frame();
    const Point origin = frame_to_outer(frame, Point{placement_.destination.x, placement_.destination.y});
    translate_sub_surface_nodes(nodes, prefix, origin, placement_.scale * frame.scale, keyboard_inside_);
    return nodes;
}

bool SubSurfaceHost::on_semantic_child_action(std::string_view stable_id_text, SemanticAction action,
                                              std::string_view value) {
    if (!publishes_semantics_ || !semantics_ || !running_) {
        return false;
    }
    const std::string_view own = stable_id().value();
    const bool prefixed = stable_id_text.size() > own.size() + 1U && stable_id_text.substr(0U, own.size()) == own &&
                          stable_id_text[own.size()] == '.';
    if (!prefixed) {
        return false;
    }
    const std::string_view inner = stable_id_text.substr(own.size() + 1U);
    SubSurfaceNodeTarget target;
    if (!find_sub_surface_node((*semantics_).roots, inner, RuntimeId{}, target) || target.control.value == 0U) {
        return false;
    }
    const SemanticNode& node = *target.node;
    const bool offered = std::find(node.actions.begin(), node.actions.end(), action) != node.actions.end();
    const bool focus_offered = action == SemanticAction::focus && has_semantic_state(node.states, SemanticState::focusable);
    if (!offered && !focus_offered) {
        return false;
    }
    SubSurfaceInput input;
    input.kind = SubSurfaceInputKind::semantic_action;
    input.semantic.control = target.control;
    input.semantic.virtual_child = std::string(target.virtual_child);
    input.semantic.action = action;
    input.semantic.value = std::string(value);
    const std::uint64_t sequence = running_thread().post_input(input);
    if (sequence == 0U) {
        return false;
    }
    // Keyboard focus enters the sub-surface through the host. The entry is
    // posted after the action and restores the control focused then, which
    // is the one the action focused.
    if (action == SemanticAction::focus) {
        SurfaceRoot* const root = attached_surface_root();
        if (root != nullptr) {
            static_cast<void>((*root).request_focus(shared_from_this()));
        }
    }
    return true;
}

void SubSurfaceHost::take_sub_surface_semantics() {
    if (!running_) {
        return;
    }
    std::shared_ptr<const SemanticSnapshot> taken = running_thread().take_semantics();
    if (taken == semantics_) {
        return;
    }
    semantics_ = std::move(taken);
    invalidate(Dirty::semantics);
}

const ControlAnatomy& SubSurfaceHost::anatomy() const noexcept {
    return sub_surface_host_anatomy;
}

void SubSurfaceHost::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect bounds = client_rectangle();
    Parts record;
    record.region = PartGeometry::from_bounds(bounds);
    // The composed frame covers the region once there is a surface to show.
    if (running_) {
        record.content = PartGeometry::from_bounds(bounds);
    }
    record.focus = PartGeometry::from_bounds(bounds);
    write_parts(anatomy(), sub_surface_host_part_fields, record, geometry);
}

SubSurfaceHost::Parts SubSurfaceHost::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), sub_surface_host_part_fields, published.parts(), record);
    return record;
}

SubSurfaceHost::States SubSurfaceHost::states() const {
    States record;
    read_states(sub_surface_host_state_fields, anatomy_states(), record);
    return record;
}

void SubSurfaceHost::on_attached_to_window() {
    Control::on_attached_to_window();
    Window* const window = attached_window();
    if (window != nullptr) {
        theme_subscription_ = (*window).theme_changed().subscribe(
            *this, Delegate<const Theme&>::bind<SubSurfaceHost, &SubSurfaceHost::on_window_theme_changed>(*this));
        presentation_subscription_ = (*window).presentation_changed().subscribe(
            *this, Delegate<const PresentationSettings&>::bind<
                       SubSurfaceHost, &SubSurfaceHost::on_window_presentation_changed>(*this));
        active_subscription_ = (*window).active_changed().subscribe(
            *this, Delegate<bool>::bind<SubSurfaceHost, &SubSurfaceHost::on_window_active_changed>(*this));
        tool_tip_subscription_ = (*window).tool_tip_visibility_changed().subscribe(
            *this, Delegate<const ToolTipEvent&>::bind<SubSurfaceHost, &SubSurfaceHost::on_window_tool_tip>(*this));
    }
    configure_region();
}

void SubSurfaceHost::on_window_theme_changed(const Theme&) {
    environment_changed_ = true;
    configure_region();
}

void SubSurfaceHost::on_window_presentation_changed(const PresentationSettings&) {
    environment_changed_ = true;
    configure_region();
}

void SubSurfaceHost::on_window_active_changed(bool) {
    update_keyboard_focus(SubSurfaceFocusEntry::restore);
}

void SubSurfaceHost::forward_pointer(const PointerEvent& event) {
    SubSurfaceInput input;
    input.kind = SubSurfaceInputKind::pointer;
    input.pointer = event;
    input.pointer.position = content_point(point_from_window(event.position));
    input.pointer.phase = EventPhase::target;
    input.pointer.handled = false;
    const std::uint64_t sequence = running_thread().post_input(input);
    if (input.pointer.action != PointerAction::leave) {
        return;
    }
    // Requests the sub-surface made before it sees this leave are stale.
    pointer_left_sequence_ = sequence;
    revoke_requests(SubSurfaceToolTipOrigin::pointer);
}

void SubSurfaceHost::forward_mouse(MouseEventArgs& arguments) {
    if (!running_) {
        return;
    }
    const PointerEvent event = pointer_event_of(arguments);
    hold_capture_for(event);
    forward_pointer(event);
    arguments.handled = true;
}

void SubSurfaceHost::on_mouse_down(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_down(arguments);
}

void SubSurfaceHost::on_mouse_up(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_up(arguments);
}

void SubSurfaceHost::on_mouse_move(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_move(arguments);
}

void SubSurfaceHost::on_mouse_wheel(MouseEventArgs& arguments) {
    forward_mouse(arguments);
    Control::on_mouse_wheel(arguments);
}

// The leave is posted where the window last saw the pointer: the move that
// left the host, or the point where it left the window.
void SubSurfaceHost::on_mouse_leave() {
    SurfaceRoot* const root = attached_surface_root();
    if (running_ && root != nullptr) {
        const InteractionSnapshot pointer = (*root).interaction_snapshot();
        PointerEvent leave{};
        leave.action = PointerAction::leave;
        leave.position = pointer.pointer_position;
        leave.modifiers = pointer.modifiers;
        leave.pointer_id = 1U;
        leave.click_count = 0U;
        forward_pointer(leave);
    }
    Control::on_mouse_leave();
}

void SubSurfaceHost::hold_capture_for(const PointerEvent& event) {
    // The primary button is the window's: it captures on the press and
    // releases before routing the release.
    SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr || event.button == PointerButton::none || event.button == PointerButton::primary) {
        return;
    }
    const std::uint8_t bit = static_cast<std::uint8_t>(1U << static_cast<std::uint8_t>(event.button));
    const Control::Ptr captured = (*root).captured_control();
    const bool holding = captured.get() == this;
    if (event.action == PointerAction::down) {
        if (holding) {
            pressed_buttons_ = static_cast<std::uint8_t>(pressed_buttons_ | bit);
            return;
        }
        // Not holding: any buttons recorded before lost their capture
        // (revoked, or released by the window) and send no release here.
        pressed_buttons_ = bit;
        (*root).capture_pointer(shared_from_this(), event.pointer_id == 0U ? 1U : event.pointer_id);
        took_capture_ = true;
        return;
    }
    if (event.action != PointerAction::up) {
        return;
    }
    pressed_buttons_ = static_cast<std::uint8_t>(pressed_buttons_ & static_cast<std::uint8_t>(~bit));
    if (pressed_buttons_ != 0U) {
        return;
    }
    // Only a capture this host took is released here; one the window took
    // for a primary press is the window's to release.
    if (holding && took_capture_) {
        (*root).release_pointer();
    }
    took_capture_ = false;
}

stxlib::Optional<Rect> SubSurfaceHost::text_input_caret() const {
    if (!running_) {
        return stxlib::Optional<Rect>::none();
    }
    const stxlib::Optional<Rect> caret = running_thread().text_input_caret();
    if (!caret.present()) {
        return caret;
    }
    const stxlib::Optional<Rect> local = stxlib::Optional<Rect>::of(local_rectangle(*caret.value()));
    return local;
}

void SubSurfaceHost::forward_key(KeyEventArgs& arguments, KeyAction action) {
    if (!running_ || arguments.handled || arguments.released_by_deactivation) {
        return;
    }
    SubSurfaceInput input;
    input.kind = SubSurfaceInputKind::key;
    input.key = key_event_of(arguments, action);
    input.key.handled = false;
    static_cast<void>(running_thread().post_input(input));
    arguments.handled = true;
}

void SubSurfaceHost::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    forward_key(arguments, KeyAction::down);
}

void SubSurfaceHost::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    forward_key(arguments, KeyAction::up);
}

void SubSurfaceHost::on_text_input(TextInputEvent& event) {
    if (!running_) {
        return;
    }
    SubSurfaceInput input;
    input.kind = SubSurfaceInputKind::text;
    input.text = event;
    input.text.handled = false;
    static_cast<void>(running_thread().post_input(input));
    event.handled = true;
}

void SubSurfaceHost::on_focus_changed(bool focused) {
    Control::on_focus_changed(focused);
    SubSurfaceFocusEntry entry = SubSurfaceFocusEntry::restore;
    SurfaceRoot* const root = attached_surface_root();
    if (focused && root != nullptr) {
        const detail::SurfaceForwardingAccess::FocusTraversal traversal =
            detail::SurfaceForwardingAccess::last_focus_traversal(*root);
        if (traversal == detail::SurfaceForwardingAccess::FocusTraversal::forward) {
            entry = SubSurfaceFocusEntry::first;
        } else if (traversal == detail::SurfaceForwardingAccess::FocusTraversal::backward) {
            entry = SubSurfaceFocusEntry::last;
        }
    }
    update_keyboard_focus(entry);
}

void SubSurfaceHost::update_keyboard_focus(SubSurfaceFocusEntry entry) {
    SurfaceRoot* const root = attached_surface_root();
    bool inside = false;
    if (running_ && root != nullptr && (*root).active()) {
        const Control::Ptr focused = (*root).focused_control();
        inside = focused.get() == this;
    }
    if (inside == keyboard_inside_) {
        return;
    }
    keyboard_inside_ = inside;
    // The sub-surface's nodes are focused only while it has keyboard focus.
    if (semantics_) {
        invalidate(Dirty::semantics);
    }
    SubSurfaceInput input;
    input.kind = inside ? SubSurfaceInputKind::focus_enter : SubSurfaceInputKind::focus_leave;
    input.focus_entry = entry;
    const std::uint64_t sequence = running_thread().post_input(input);
    if (inside) {
        return;
    }
    focus_left_sequence_ = sequence;
    revoke_requests(SubSurfaceToolTipOrigin::keyboard);
}

std::vector<SemanticNode> SubSurfaceHost::tool_tip_items() const {
    std::vector<SemanticNode> items;
    if (requests_.empty()) {
        return items;
    }
    items.reserve(requests_.size());
    for (const SubSurfaceRequest& request : requests_) {
        SemanticNode item;
        item.runtime_id = runtime_id().value;
        item.stable_id = request_item_id(request.id);
        item.role = SemanticRole::generic;
        item.description = request.description;
        item.tool_tip = request.text;
        item.states = SemanticState::enabled;
        if (request.origin != SubSurfaceToolTipOrigin::program) {
            const Rect anchor = local_rectangle(request.anchor);
            item.bounds = rectangle_to_window(anchor);
        }
        if (request.origin == SubSurfaceToolTipOrigin::keyboard) {
            item.states |= SemanticState::focused;
        }
        items.push_back(std::move(item));
    }
    return items;
}

void SubSurfaceHost::receive_request(const SubSurfaceRequest& request) {
    ++request_statistics_.received;
    if (request.kind == SubSurfaceRequestKind::alert) {
        receive_alert(request);
        return;
    }
    Window* const window = attached_window();
    const bool stale = request.content_epoch != content_epoch_ ||
                       (request.origin == SubSurfaceToolTipOrigin::pointer &&
                        request.input_sequence < pointer_left_sequence_) ||
                       (request.origin == SubSurfaceToolTipOrigin::keyboard &&
                        request.input_sequence < focus_left_sequence_);
    if (stale) {
        ++request_statistics_.stale;
        answer(request.id, SurfaceRequestResult::stale);
        return;
    }
    bool allowed = window != nullptr;
    if (allowed && request.origin == SubSurfaceToolTipOrigin::pointer) {
        allowed = (*window).tool_tips_shown() && (*window).tool_tip_settings().show_on_hover;
    } else if (allowed && request.origin == SubSurfaceToolTipOrigin::keyboard) {
        allowed = (*window).tool_tips_shown() && (*window).tool_tip_settings().show_on_focus;
    }
    if (!allowed) {
        ++request_statistics_.declined;
        answer(request.id, SurfaceRequestResult::declined);
        return;
    }
    // The sub-surface revoked any earlier request of this origin first;
    // one left over is replaced.
    std::vector<SubSurfaceRequest>::iterator kept = requests_.begin();
    for (std::vector<SubSurfaceRequest>::iterator current = requests_.begin(); current != requests_.end();
         ++current) {
        if ((*current).origin == request.origin) {
            continue;
        }
        if (kept != current) {
            *kept = std::move(*current);
        }
        ++kept;
    }
    requests_.erase(kept, requests_.end());
    requests_.push_back(request);
    if (request.origin == SubSurfaceToolTipOrigin::program) {
        const Rect anchor = rectangle_to_window(local_rectangle(request.anchor));
        detail::SurfaceRequestAccess::show_requested_tool_tip(*window, shared_from_this(), request_item_id(request.id),
                                                              request.text, anchor, request.duration);
        return;
    }
    detail::SurfaceRequestAccess::tool_tip_items_changed(*window, *this);
}

void SubSurfaceHost::receive_alert(const SubSurfaceRequest& request) {
    // The host's root decides: a window shows it, a sub-surface (a nested
    // host) forwards it again.
    SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr || !running_ || !(*running_).alert_relay) {
        ++request_statistics_.declined;
        answer(request.id, SurfaceRequestResult::declined);
        return;
    }
    AlertRequest content;
    content.text = request.text;
    content.caption = request.caption;
    content.buttons = request.buttons;
    content.icon = request.icon;
    content.default_choice = request.default_choice;
    // The sub-surface validated the content as raise_alert does here.
    const std::uint64_t raised = (*root).raise_alert(shared_from_this(), std::move(content), (*running_).alert_relay);
    RaisedAlert record;
    record.raised = raised;
    record.request = request.id;
    alerts_.push_back(record);
    ++request_statistics_.alerts;
}

void SubSurfaceHost::relay_alert(const SurfaceRequestOutcome& outcome) {
    std::vector<RaisedAlert>::iterator found = alerts_.begin();
    while (found != alerts_.end() && (*found).raised != outcome.id) {
        ++found;
    }
    if (found == alerts_.end()) {
        return;
    }
    const std::uint64_t request = (*found).request;
    alerts_.erase(found);
    answer(request, outcome.result, outcome.choice);
}

void SubSurfaceHost::receive_revoke(std::uint64_t id) {
    for (std::vector<RaisedAlert>::iterator alert = alerts_.begin(); alert != alerts_.end(); ++alert) {
        if ((*alert).request != id) {
            continue;
        }
        const std::uint64_t raised = (*alert).raised;
        alerts_.erase(alert);
        ++request_statistics_.withdrawn;
        SurfaceRoot* const root = attached_surface_root();
        if (root != nullptr) {
            (*root).withdraw_alert(raised);
        }
        return;
    }
    std::vector<SubSurfaceRequest>::iterator found = requests_.begin();
    while (found != requests_.end() && (*found).id != id) {
        ++found;
    }
    if (found == requests_.end()) {
        return;
    }
    requests_.erase(found);
    ++request_statistics_.withdrawn;
    SurfaceRoot* const root = attached_surface_root();
    if (root != nullptr) {
        detail::SurfaceRequestAccess::tool_tip_items_changed(*root, *this);
    }
}

void SubSurfaceHost::revoke_requests(SubSurfaceToolTipOrigin origin) {
    bool revoked = false;
    std::vector<SubSurfaceRequest>::iterator kept = requests_.begin();
    for (std::vector<SubSurfaceRequest>::iterator current = requests_.begin(); current != requests_.end();
         ++current) {
        if ((*current).origin == origin) {
            ++request_statistics_.revoked;
            answer((*current).id, SurfaceRequestResult::revoked);
            revoked = true;
            continue;
        }
        if (kept != current) {
            *kept = std::move(*current);
        }
        ++kept;
    }
    requests_.erase(kept, requests_.end());
    SurfaceRoot* const root = attached_surface_root();
    if (revoked && root != nullptr) {
        detail::SurfaceRequestAccess::tool_tip_items_changed(*root, *this);
    }
}

void SubSurfaceHost::answer(std::uint64_t id, SurfaceRequestResult result, HostDialogChoice choice) {
    if (!running_) {
        return;
    }
    SurfaceRequestOutcome outcome;
    outcome.id = id;
    outcome.result = result;
    outcome.choice = choice;
    running_thread().post_request_outcome(outcome);
}

void SubSurfaceHost::on_window_tool_tip(const ToolTipEvent& change) {
    if (change.target_stable_id != stable_id().value()) {
        return;
    }
    const std::uint64_t id = request_id_of(change.item_id);
    if (id == 0U) {
        return;
    }
    std::vector<SubSurfaceRequest>::const_iterator found = requests_.cbegin();
    while (found != requests_.cend() && (*found).id != id) {
        ++found;
    }
    if (found == requests_.cend()) {
        return;
    }
    if (change.shown) {
        ++request_statistics_.shown;
    }
    answer(id, change.shown ? SurfaceRequestResult::shown : SurfaceRequestResult::closed);
}

void SubSurfaceHost::continue_returned_key(const KeyEvent& event) {
    SurfaceRoot* const root = attached_surface_root();
    const Control::Ptr focused = root != nullptr ? (*root).focused_control() : Control::Ptr{};
    if (focused.get() != this) {
        ++returned_keys_discarded_;
        return;
    }
    static_cast<void>(detail::SurfaceForwardingAccess::resume_unhandled_key(*root, focused, event));
}

void SubSurfaceHost::on_detaching_from_window(SurfaceRoot& former_window) noexcept {
    theme_subscription_.disconnect();
    presentation_subscription_.disconnect();
    active_subscription_.disconnect();
    tool_tip_subscription_.disconnect();
    // The window drops the LiveSurface registration with the control; the
    // thread is revoked and joined here, while the window still exists.
    stop_thread();
    Control::on_detaching_from_window(former_window);
}

void SubSurfaceHost::configure_region() {
    // A host inside a sub-surface has no window to compose into; it shows
    // nothing (nesting is not part of stage S2).
    Window* const window = attached_window();
    if (window == nullptr) {
        return;
    }
    if (!running_ && !content_) {
        return;
    }
    // The root's placement in the region (stage VA): its logical size and
    // scale are the design size and the window's scale times the
    // placement's when the host has a design size, the region's otherwise.
    const ContentPlacement placement = content_placement();
    const double scale = (*window).scale() * placement.scale;
    const Size logical = placement.logical;
    const std::uint32_t pixel_width = device_extent(logical.width, scale);
    const std::uint32_t pixel_height = device_extent(logical.height, scale);
    if (pixel_width == 0U || pixel_height == 0U) {
        return;
    }
    // A placement that only moved repaints the region, signalling nothing
    // to the sub-surface.
    const bool moved = placement.destination != placement_.destination;
    placement_ = placement;
    // Per axis (resize rules): only a changed device size or scale
    // reconfigures; a new arrangement at the same size signals nothing.
    const bool unchanged = running_ && !environment_changed_ && !redraw_requested_ && pixel_width == pixel_width_ &&
                           pixel_height == pixel_height_ && scale == configured_scale_ &&
                           logical == configured_logical_;
    if (unchanged) {
        if (moved) {
            invalidate(Dirty::paint);
        }
        return;
    }
    const bool started_now = !running_;
    if (!running_) {
        LiveSurfaceDescription description;
        description.width = pixel_width;
        description.height = pixel_height;
        description.opaque = opaque_;
        description.pacing = pacing_.pacing;
        description.buffer_count = live_surface_buffers_for(pacing_);
        std::shared_ptr<LiveSurface> surface = LiveSurface::create(description);
        if (!surface) {
            return;
        }
        std::unique_ptr<PaintFramebuffer> text_measure = (*window).create_framebuffer(Size{1.0, 1.0}, scale);
        // Null while the window has no painter; a later configuration
        // carries one (notice_framebuffer_available).
        const bool text_measure_missing = !text_measure;
        const std::shared_ptr<ApplicationResources> start_resources = (*window).resources();
        // The parent's user theme: layered, it is layered there too; replacing,
        // it is theme_ptr() already.
        std::shared_ptr<const Theme> layered_user_theme{};
        if ((*start_resources).user_theme_policy() == UserThemePolicy::layered) {
            layered_user_theme = (*start_resources).user_theme_ptr();
        }
        std::unique_ptr<SubSurfaceThread> thread =
            std::make_unique<SubSurfaceThread>(std::move(content_), surface, (*start_resources).theme_ptr(),
                                               std::move(text_measure), std::move(layered_user_theme));
        (*thread).set_termination_grace(termination_grace_);
        // New content: an earlier abandonment is history.
        drop_abandoned_frame();
        last_stop_ = SubSurfaceState::stopped;
        // The thread and its surface go in together; neither move throws.
        running_.emplace();
        (*running_).thread = std::move(thread);
        (*running_).surface = std::move(surface);
        // From here the start is all or nothing: a helper that fails to be
        // made or handed over (an allocation, a dispatcher refused by a
        // set_* call) stops the thread again, so started() never answers
        // true for a sub-surface without its key return, request target,
        // alert relay and end listener, which a later configure_region
        // would never add (it starts only while nothing runs).
        try {
            text_measure_missing_ = text_measure_missing;
            framebuffer_missing_ = false;
            (*running_).key_return = gui_forms::detail::make_library_shared<KeyReturn>(*this);
            running_thread().set_key_return((*window).dispatcher(), (*running_).key_return);
            (*running_).request_target = gui_forms::detail::make_library_shared<RequestTarget>(*this);
            (*running_).alert_relay = gui_forms::detail::make_library_shared<AlertRelay>(*this);
            running_thread().set_request_target((*window).dispatcher(), (*running_).request_target);
            pointer_left_sequence_ = 0U;
            focus_left_sequence_ = 0U;
            if (publishes_semantics_) {
                (*running_).semantics_notice = gui_forms::detail::make_library_shared<SemanticsNotice>(*this);
                running_thread().set_semantics_listener((*window).dispatcher(), (*running_).semantics_notice);
            }
            (*running_).notice_dispatcher = (*window).dispatcher();
            (*running_).end_noticed = false;
            running_thread().set_end_listener((*running_).notice_dispatcher, notices_);
            // A content that failed before the listener was set posted nothing;
            // a failure after it posts its own notice, and the second of two
            // finds end_noticed set.
            const SubSurfaceState started_state = running_thread().state();
            if (started_state == SubSurfaceState::failed || started_state == SubSurfaceState::crashed) {
                static_cast<void>((*running_).notice_dispatcher.begin_invoke(PostedEnd(notices_)));
            }
            keyboard_inside_ = false;
            update_keyboard_focus(SubSurfaceFocusEntry::restore);
        } catch (...) {
            stop_thread();
            throw;
        }
    }
    ++content_epoch_;
    SubSurfaceConfiguration configuration;
    configuration.content_epoch = content_epoch_;
    configuration.logical_size = logical;
    configuration.scale = scale;
    configuration.pixel_width = pixel_width;
    configuration.pixel_height = pixel_height;
    configuration.opaque = opaque_;
    configuration.pacing = pacing_;
    // A framebuffer only for a new device size, or when the last one asked
    // for could not be made (the window had no painter yet): an environment
    // change repaints into the one the sub-surface has.
    const bool resized = pixel_width != pixel_width_ || pixel_height != pixel_height_ || scale != configured_scale_ ||
                         logical != configured_logical_;
    if (resized || framebuffer_missing_) {
        configuration.framebuffer = (*window).create_framebuffer(logical, scale);
        framebuffer_missing_ = !configuration.framebuffer;
    }
    if (text_measure_missing_) {
        configuration.text_measure = (*window).create_framebuffer(Size{1.0, 1.0}, scale);
        text_measure_missing_ = !configuration.text_measure;
    }
    const std::shared_ptr<ApplicationResources> resources = (*window).resources();
    configuration.theme = (*resources).theme_ptr();
    configuration.presentation = (*window).presentation_settings();
    configuration.update = std::move(pending_update_);
    environment_changed_ = false;
    redraw_requested_ = false;
    running_thread().configure(std::move(configuration));
    pixel_width_ = pixel_width;
    pixel_height_ = pixel_height;
    configured_scale_ = scale;
    configured_logical_ = logical;
    pair_with_window(*window);
    // Only a new surface or device size repaints the host: the window
    // composes each new frame through the live surface path, and a
    // redraw-all sent while its owner paints (a DataGridView's cell region)
    // must not damage that owner again.
    if (resized || started_now || moved) {
        invalidate(Dirty::paint);
    }
}

void SubSurfaceHost::drop_abandoned_frame() noexcept {
    if (!abandoned_frame_) {
        return;
    }
    // Withdrawn from the window at its stop; only the drawing goes.
    abandoned_frame_.reset();
    abandoned_destination_ = Rect{};
}

void SubSurfaceHost::stop_thread(bool keep_last_frame) noexcept {
    // A frame kept from an earlier abandonment goes with any later stop.
    drop_abandoned_frame();
    if (!running_) {
        return;
    }
    text_measure_missing_ = false;
    framebuffer_missing_ = false;
    // A start that threw part-way (an allocation, or a dispatcher refused
    // by a set_* call, after the thread was started) leaves the later helpers
    // null, so each is tested before it is revoked (A-gf-core-12-F3).
    // Keys already posted back find the target revoked.
    if ((*running_).key_return) {
        (*(*running_).key_return).revoke();
    }
    (*running_).key_return.reset();
    // Requests already posted find the target revoked; the open ones go
    // (a tooltip showing one closes with the host's overlay or at the next
    // items change).
    if ((*running_).request_target) {
        (*(*running_).request_target).revoke();
    }
    (*running_).request_target.reset();
    requests_.clear();
    // Alerts still waiting are withdrawn; one showing closes into the
    // revoked relay, unanswered.
    if ((*running_).alert_relay) {
        (*(*running_).alert_relay).revoke();
    }
    (*running_).alert_relay.reset();
    SurfaceRoot* const root = attached_surface_root();
    // Withdrawing an alert on the window's thread cannot fail: a throw
    // here is a defect, stopped at the gate.
    for (const RaisedAlert& alert : alerts_) {
        if (root != nullptr) {
            detail::call_failing_fast("sub_surface.withdraw_alert", &SurfaceRoot::withdraw_alert, *root, alert.raised);
        }
    }
    alerts_.clear();
    // Snapshot notices already posted find the target revoked; the nodes go
    // with the thread.
    if ((*running_).semantics_notice) {
        (*(*running_).semantics_notice).revoke();
    }
    (*running_).semantics_notice.reset();
    semantics_.reset();
    keyboard_inside_ = false;
    pressed_buttons_ = 0U;
    took_capture_ = false;
    // Bounded: a thread whose code hangs past the termination grace is
    // abandoned, never waited for.
    running_thread().stop();
    const SubSurfaceState stopped_state = running_thread().state();
    // A GUI.Forms thread abandoned, or a ManagedThread killed: either way
    // its last frame may stay (a killed run publishes nothing more).
    const bool abandoned = stopped_state == SubSurfaceState::abandoned || stopped_state == SubSurfaceState::killed;
    // `stopped` for this thread, unless its failure was noticed already:
    // posted, so that it is raised after this stop (which may run inside a
    // detach or a set_content), never within it. A post that is refused (the
    // window closed) or cannot allocate raises nothing.
    if (!(*running_).end_noticed) {
        (*running_).end_noticed = true;
        try {
            SubSurfaceStopped ended = stopped_state == SubSurfaceState::abandoned ? SubSurfaceStopped::abandoned()
                                      : stopped_state == SubSurfaceState::killed ? SubSurfaceStopped::killed()
                                      : stopped_state == SubSurfaceState::failed
                                          ? SubSurfaceStopped::failed(running_thread().failure())
                                      : stopped_state == SubSurfaceState::crashed
                                          ? SubSurfaceStopped::crashed(running_thread().failure())
                                          : SubSurfaceStopped{};
            static_cast<void>((*running_).notice_dispatcher.begin_invoke(PostedStop(notices_, std::move(ended))));
        } catch (const std::exception&) {
            // Dropped, as the comment above says.
        }
    }
    // The surface goes with its thread and helpers, as one (state-machine
    // audit E4): the host paints nothing and the window no longer places
    // the last frame over it, as "null content stops it and leaves the
    // region empty" says.
    std::shared_ptr<LiveSurface> surface = std::move((*running_).surface);
    // Kept (stopped, never waited for) until the next stop, so what the
    // run's supervisor records stays readable through its reclaim.
    retired_thread_ = std::move((*running_).thread);
    running_.reset();
    withdraw_from_window(surface);
    last_stop_ = abandoned ? stopped_state : SubSurfaceState::stopped;
    if (abandoned && keep_last_frame) {
        // The window no longer paces or pairs it (the stop revoked it, so it
        // publishes nothing more); the host draws its newest frame dimmed
        // (on_paint) until the next stop or start.
        abandoned_frame_ = std::move(surface);
        abandoned_destination_ = placement_.destination;
    }
    pixel_width_ = 0U;
    pixel_height_ = 0U;
    configured_scale_ = 0.0;
    configured_logical_ = Size{};
    placement_ = ContentPlacement{};
}

} // namespace gui_forms

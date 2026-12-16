#include "../client_spanning_bounds.hpp"
#include "../../core/binding/property_table/local_entries.hpp"
#include "gui_forms/layout/types/layout_types.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/modal_layer.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../dialog_presentation/provisional_child.hpp"

#include "gui_forms/delegate.hpp"
#include "gui_forms/window.hpp"
#include "gui_forms/engine/motion_clock/motion_clock.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/types/painter/painter.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <typeinfo>
#include <utility>

namespace gui_forms {
namespace {

// The margin the content keeps from the client edges, in logical units.
constexpr double window_margin = 16.0;

constexpr stx::Array<PartField<ModalLayer::Parts>, 3> modal_layer_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &ModalLayer::Parts::region},
    {.declaration = {.name = "scrim", .role = PartRole::scrim, .composed_from = {}, .states = {}},
     .member = &ModalLayer::Parts::scrim},
    {.declaration = {.name = "shadow", .role = PartRole::shadow, .composed_from = {}, .states = {}},
     .member = &ModalLayer::Parts::shadow},
}};

constexpr stx::Array<PartDeclaration, 3> modal_layer_parts = part_declarations(modal_layer_part_fields);

constexpr stx::Array<AnatomyState, 3> modal_layer_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
};

constexpr ControlAnatomy modal_layer_anatomy{
    .control_id = "modal_layer",
    .parts = modal_layer_parts,
    .states = modal_layer_states,
    .custom_states = {},
    .item_systems = {},
};

} // namespace

ModalLayer::ModalLayer(StableId stable_id) : Control(std::move(stable_id)) {
    // The control plane, as its content's: the layer is a window overlay
    // (open_overlay), drawn after the window's planes anyway, and an
    // overlay's subtree is drawn one plane after another
    // (SurfaceRoot::refresh_draw_order). On the overlay plane the scrim was
    // drawn after the content, which stays on the control plane, darkening
    // it (the business card in the hand, Plan Paint's About).
    focusable = false;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::arrow);
    paint_declared_parts(typeid(ModalLayer));
}

ModalLayer::~ModalLayer() {
    // Released without raising closed: there is no one left to tell.
    Shown* const shown = presentation_.shown_state();
    if (shown != nullptr) {
        (*shown).lease.overlay_closed.disconnect();
        (*shown).lease.overlay.disconnect();
    }
    presentation_.finish_closing();
}

Control::Ptr ModalLayer::content() const noexcept {
    const Shown* const shown = presentation_.shown_state();
    if (shown == nullptr) {
        return Control::Ptr{};
    }
    return (*shown).content;
}

Size ModalLayer::measure(Size available) {
    return available;
}

Size ModalLayer::measure_intrinsic(const LayoutConstraint& constraint) {
    const Size measured = Control::measure_intrinsic(constraint);
    const Size least = min_content_within(constraint, measured, Size{});
    return least;
}

void ModalLayer::arrange(Rect handed) {
    // Over the whole client at each layout (client_spanning_bounds).
    const Rect final_bounds = detail::client_spanning_bounds(*this, handed);
    arrange_self(final_bounds);
    content_bounds_ = Rect{};
    const Control::Ptr content_shown = content();
    if (!content_shown || !is_current_layout_child(content_shown)) {
        return;
    }
    const double margin = window_margin * effective_text_scale();
    const Size available{std::max(0.0, final_bounds.width - margin * 2.0),
                         std::max(0.0, final_bounds.height - margin * 2.0)};
    Size wanted{};
    if (!detail::call_out_for(detail::CallOutCaller::of(*this), wanted, &Control::measure, *content_shown, available)) {
        return;
    }
    const double width = std::min(wanted.width, available.width);
    const double height = std::min(wanted.height, available.height);
    content_bounds_ = Rect{std::floor((final_bounds.width - width) * 0.5),
                           std::floor((final_bounds.height - height) * 0.5), width, height};
    set_child_layout(content_shown, content_bounds_);
}

Rect ModalLayer::content_slot() const noexcept {
    return content_bounds_;
}

void ModalLayer::on_paint(Painter& painter, Rect) {
    // The fade's timer waits for this paint after each damaging tick.
    scrim_fade_frames_.note_painted();
    const ModalLayer::Parts declared = parts();
    const Rect slot = declared.shadow.bounds;
    if (slot.empty()) {
        return;
    }
    PartPaint scrim{.role = PartRole::scrim,
                    .bounds = declared.scrim.bounds,
                    .states = declared.scrim.drawn_state_set(),
                    .family = ControlVisualRole::window};
    scrim.key.set(PartKey{"scrim", {}, {}});
    // While it fades in, the scrim draws in a group at the fade's opacity.
    const bool fading = scrim_opacity_ < 1.0;
    if (fading) {
        painter.begin_group(PaintGroup{.bounds = client_rectangle(), .opacity = scrim_opacity_});
    }
    paint_part(painter, *this, scrim);
    if (fading) {
        painter.end_group();
    }
    PartPaint shadow{.role = PartRole::shadow,
                     .bounds = declared.shadow.bounds,
                     .states = declared.shadow.drawn_state_set(),
                     .family = ControlVisualRole::tool_tip};
    shadow.key.set(PartKey{"shadow", {}, {}});
    paint_part(painter, *this, shadow);
}

bool ModalLayer::hit_test_local(Point) const {
    return true;
}

// The layer takes the press, release and wheel, so nothing beneath it sees
// them.
void ModalLayer::on_mouse_down(MouseEventArgs& arguments) {
    const ScaleFrame origin_frame = window_frame();
    const Point local = frame_to_inner(origin_frame, arguments.window_position);
    const bool button = arguments.button == PointerButton::primary || arguments.button == PointerButton::secondary;
    const bool beside = presentation_.is_shown() && button && !content_bounds_.contains(local);
    arguments.handled = true;
    Control::on_mouse_down(arguments);
    // Last: a handler may close the layer.
    if (beside) {
        gui_forms::detail::call_out_last(outside_pressed_);
    }
}

void ModalLayer::on_mouse_up(MouseEventArgs& arguments) {
    arguments.handled = true;
    Control::on_mouse_up(arguments);
}

void ModalLayer::on_mouse_wheel(MouseEventArgs& arguments) {
    arguments.handled = true;
    Control::on_mouse_wheel(arguments);
}

void ModalLayer::on_key_bubble(KeyEvent& event) {
    if (event.action != KeyAction::down || event.physical_key != PhysicalKey::escape) {
        return;
    }
    if (!presentation_.is_shown() || !close_on_escape.read()) {
        return;
    }
    event.handled = true;
    static_cast<void>(close(DialogResult::cancel));
}

SemanticDescriptor ModalLayer::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::dialog;
    descriptor.name = accessible_name.read();
    descriptor.description = accessible_description.read();
    descriptor.modal = true;
    if (close_on_escape.read()) {
        descriptor.actions = {SemanticAction::close};
    }
    descriptor.exposed = presentation_.is_shown();
    return descriptor;
}

bool ModalLayer::on_semantic_action(SemanticAction action, std::string_view value) {
    if (action == SemanticAction::close && presentation_.is_shown() && close_on_escape.read()) {
        const bool closed = close(DialogResult::cancel);
        return closed;
    }
    const bool handled = Control::on_semantic_action(action, value);
    return handled;
}

const ControlAnatomy& ModalLayer::anatomy() const noexcept {
    return modal_layer_anatomy;
}

void ModalLayer::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    record.region = PartGeometry::from_bounds(client_rectangle());
    const Rect slot = content_slot();
    if (!slot.empty()) {
        record.scrim = PartGeometry::from_bounds(client_rectangle());
    }
    record.shadow = PartGeometry::from_bounds(slot);
    record.scrim.drawn_states.set(anatomy_states());
    record.shadow.drawn_states.set(anatomy_states());
    write_parts(anatomy(), modal_layer_part_fields, record, geometry);
}

ModalLayer::Parts ModalLayer::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), modal_layer_part_fields, published.parts(), record);
    return record;
}

bool ModalLayer::show(const Control::Ptr& owner, Control::Ptr content) {
    require_mutable();
    Window* const window = owner ? (*owner).attached_window() : nullptr;
    if (!presentation_.is_closed() || window == nullptr || parent() || !content || (*content).parent()) {
        return false;
    }
    Window& host = *window;
    const Size client = host.client_size();
    // Held across the focus handlers begin_focus_scope runs.
    const Control::Ptr self = shared_from_this();
    set_requested_bounds({0.0, 0.0, client.width, client.height});
    // Until the presentation is installed, a step that throws takes the
    // content out again, and the lease ends with `shown`.
    ProvisionalChild in_layer(self, content);
    Shown shown{};
    shown.content = std::move(content);
    // Modal: a text-scale change lays it out again, never closes it.
    shown.lease.overlay = host.open_overlay(owner, self, OverlayOptions{.transient = false});
    if (Event<>* revoked = shown.lease.overlay.closed_event()) {
        shown.lease.overlay_closed =
            (*revoked).subscribe(*this, Delegate<>::bind<ModalLayer, &ModalLayer::on_overlay_revoked>(*this));
    }
    const Control::Ptr scope_root = shown.content;
    in_layer.commit();
    presentation_ = OverlayPresentation<Shown>::opening(std::move(shown));
    // Beginning the scope runs focus and validation handlers; one may close
    // the layer, and then the scope begun here is ended here. A refused
    // scope (state hunt C20: content with nothing to focus, a containing
    // scope, the nesting limit) takes the layer down again before the
    // refusal leaves: the content returns to the caller and nothing is
    // shown or reported.
    FocusScopeId started{};
    try {
        started = host.begin_focus_scope(scope_root);
    } catch (...) {
        abandon_opening();
        throw;
    }
    if (!presentation_.settle_open()) {
        if (started) {
            static_cast<void>(host.end_focus_scope(started));
        }
        return true;
    }
    (*presentation_.open_state()).lease.scope = started;
    // The scrim fades in, unless motion is suppressed.
    scrim_opacity_ = 1.0;
    if (!host.motion_clock().suppressed()) {
        AnimationSpec specification{};
        specification.duration = modal_scrim_fade;
        specification.easing = EasingCurve::ease_out;
        scrim_fade_.set_specification(specification);
        scrim_fade_.start(FrameClock::now());
        scrim_opacity_ = 0.0;
        const std::shared_ptr<ModalLayer> layer = std::static_pointer_cast<ModalLayer>(self);
        scrim_fade_frames_.start_every_frame(*this, ScrimFadeTick{layer});
    }
    invalidate(Dirty::measure | Dirty::arrange | Dirty::paint | Dirty::semantics);
    return true;
}

AnimationTickResult ModalLayer::ScrimFadeTick::operator()(FrameTime now) const {
    const std::shared_ptr<ModalLayer> live = layer.lock();
    const AnimationTickResult result = live ? (*live).on_scrim_fade_tick(now) : AnimationTickResult::unchanged;
    return result;
}

AnimationTickResult ModalLayer::on_scrim_fade_tick(FrameTime now) {
    // Motion suppressed since the layer opened: the scrim is full at once.
    const SurfaceRoot* const root = attached_surface_root();
    const bool suppressed = root == nullptr || (*root).motion_clock().suppressed();
    const AnimationSample sample = scrim_fade_.sample(now);
    if (suppressed || sample.finished || !scrim_fade_.running()) {
        complete_scrim_fade();
    } else {
        scrim_opacity_ = std::clamp(sample.eased_progress, 0.0, 1.0);
    }
    invalidate(Dirty::paint);
    return AnimationTickResult::damaged;
}

void ModalLayer::complete_scrim_fade() noexcept {
    scrim_fade_frames_.stop();
    scrim_fade_.stop();
    scrim_opacity_ = 1.0;
}

bool ModalLayer::close(DialogResult result) {
    require_mutable();
    if (!presentation_.is_shown()) {
        return false;
    }
    ModalLayerClosingEvent request{result, false};
    if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this), closing_, request)) {
        return false;
    }
    // A handler may have closed the layer itself.
    if (!presentation_.is_shown()) {
        return true;
    }
    if (request.cancel) {
        return false;
    }
    finish(result);
    return true;
}

void ModalLayer::on_overlay_revoked() {
    finish(DialogResult::cancel);
}

void ModalLayer::finish(DialogResult result) {
    // Closing from here on: a handler the steps run can neither close nor
    // show the layer again until it is closed.
    if (!presentation_.begin_closing()) {
        return;
    }
    Shown& closing = *presentation_.closing_state();
    complete_scrim_fade();
    Window* const host = attached_window();
    // A refused end (state hunt C20) must not leave the layer closing with
    // its overlay up: the window ends the scope with the overlay.
    if (host != nullptr && closing.lease.scope) {
        try {
            static_cast<void>((*host).end_focus_scope(closing.lease.scope));
        } catch (...) {
        }
    }
    closing.lease.scope = {};
    closing.lease.overlay_closed.disconnect();
    const Control::Ptr content = std::move(closing.content);
    content_bounds_ = Rect{};
    if (content) {
        static_cast<void>(remove_child((*content).runtime_id()));
    }
    // Closing the overlay detaches the layer; the caller keeps it.
    closing.lease.overlay.disconnect();
    presentation_.finish_closing();
    result_.set(result);
    gui_forms::detail::call_out_last(closed_, result);
}

// An opening whose scope was refused: the content leaves the layer and the
// overlay closes, with nothing raised (no show was reported either).
void ModalLayer::abandon_opening() noexcept {
    if (!presentation_.begin_closing()) {
        return;
    }
    Shown& closing = *presentation_.closing_state();
    closing.lease.overlay_closed.disconnect();
    const Control::Ptr content = std::move(closing.content);
    if (content) {
        try {
            static_cast<void>(remove_child((*content).runtime_id()));
        } catch (...) {
        }
    }
    closing.lease.overlay.disconnect();
    presentation_.finish_closing();
}

bool ModalLayer::agrees_with_itself() const noexcept {
    // Closed: no content child and no fade. Shown: the content is the
    // layer's child and the lease's overlay is in the window; open, its
    // scope is begun (unless the window had none to give).
    const Shown* const held = presentation_.held_state();
    if (held == nullptr) {
        return children().empty() && !scrim_fade_frames_.started();
    }
    if (!(*held).content || (*(*held).content).parent().get() != this) {
        return presentation_.is_closing();
    }
    if (!presentation_.is_closing() && !(*held).lease.overlay.connected()) {
        return false;
    }
    return true;
}

void ModalLayer::on_dispose() noexcept {
    // A disposed layer closes without raising closing or closed.
    complete_scrim_fade();
    if (presentation_.begin_closing()) {
        Shown& closing = *presentation_.closing_state();
        closing.lease.overlay_closed.disconnect();
        Window* const host = attached_window();
        if (closing.lease.scope && host != nullptr) {
            try {
                static_cast<void>((*host).end_focus_scope(closing.lease.scope));
            } catch (...) {
                // Disposal must not throw; the window ends the scope with the overlay.
            }
        }
        closing.lease.scope = {};
        closing.content.reset();
        closing.lease.overlay.disconnect();
    }
    presentation_.finish_closing();
    Control::on_dispose();
}

// property_codemod begin ModalLayer (tools/property_families/modal_layer.json; generated, do not edit)

namespace {

constexpr PropertySpec modal_layer_close_on_escape_spec{
    .name = "close_on_escape",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether Escape asks to close the layer.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, ModalLayer::modal_layer_property_count>& ModalLayer::modal_layer_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 1U> own{{
        {"close_on_escape", &describe_property<modal_layer_close_on_escape_spec>,
         &read_cell_entry<ModalLayer, decltype(&ModalLayer::close_on_escape), &ModalLayer::close_on_escape>,
         &write_cell_entry<ModalLayer, decltype(&ModalLayer::close_on_escape), &ModalLayer::close_on_escape>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ModalLayer's property table names a property twice");
    static const std::array<PropertyEntry, modal_layer_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ModalLayer::property_table() const noexcept {
    const std::array<PropertyEntry, modal_layer_property_count>& entries = modal_layer_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ModalLayer::prepare_write(const decltype(close_on_escape)&, bool&) {
    require_mutable();
}

void ModalLayer::written(const decltype(close_on_escape)&) {
    invalidate(Dirty::semantics);
}

// property_codemod end ModalLayer

namespace {

// The events ModalLayer adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 3> modal_layer_interactions{{
    {.name = "closing", .payload = "ModalLayerClosingEvent", .mutable_payload = true},
    {.name = "closed", .payload = "DialogResult", .mutable_payload = false},
    {.name = "outside_pressed", .payload = "", .mutable_payload = false},
}};

} // namespace

void ModalLayer::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), modal_layer_interactions.begin(), modal_layer_interactions.end());
}

} // namespace gui_forms

// A custom control of the C ABI. See abi_custom_control.hpp and gf_abi.h.

#include "abi_custom_control.hpp"

#include "../registry/abi_registry.hpp"
#include "../schema/abi_schema.hpp"
#include "../values/abi_values.hpp"

#include "gui_forms/detail/property_binding_adapters.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include "gui_forms/window/window.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace gui_forms::abi1 {
namespace {

// Where a failure inside a callback's conversion is recorded; the calling
// slot's own failure replaces it when the exception reaches that slot.
constexpr SlotIdentity callback_slot{GF_TABLE_CUSTOM_CONTROLS, 0U};

// The widest and tallest surface a custom control paints, in device pixels;
// a larger control paints only its base.
constexpr double maximum_surface_side = 16384.0;

constexpr std::string_view paint_frame_name = "paint";
constexpr std::string_view grant_frame_name = "publication grant";
constexpr std::string_view publication_release_frame_name = "publication release";

// The 1.9 publication record: two sizes, the context and two callbacks.
constexpr std::uint32_t publication_spec_size_1_9 = 32U;
static_assert(sizeof(gf_publication_spec) == publication_spec_size_1_9);

// The grant target of a custom control's publication: the control is
// observed, and its state lives in it, so a gone control is never granted.
class CustomPublicationGrant final {
public:
    CustomPublicationGrant(std::weak_ptr<Control> control, CustomControlState& state) noexcept
        : control_(std::move(control)), state_(&state) {}

    void operator()(PublicationGrant grant) const {
        const std::shared_ptr<Control> control = control_.lock();
        if (!control) {
            return;
        }
        (*state_).grant_publication(*control, grant);
    }

private:
    std::weak_ptr<Control> control_;
    CustomControlState* state_;
};

class CustomPropertyGetter final {
public:
    CustomPropertyGetter(const Control& control, const CustomControlState& state, std::size_t index) noexcept
        : control_(&control), state_(&state), index_(index) {}

    BindingValue operator()() const {
        return (*state_).get(*control_, index_);
    }

private:
    const Control* control_;
    const CustomControlState* state_;
    std::size_t index_;
};

class CustomPropertySetter final {
public:
    CustomPropertySetter(const Control& control, const CustomControlState& state, std::size_t index) noexcept
        : control_(&control), state_(&state), index_(index) {}

    void operator()(const BindingValue& value) const {
        (*state_).set(*control_, index_, value);
    }

private:
    const Control* control_;
    const CustomControlState* state_;
    std::size_t index_;
};

// Posted by a bound surface's wake: repaints the control on the UI thread.
// The paint that samples the surface rearms the wake.
class BoundSurfaceRepaint final {
public:
    BoundSurfaceRepaint(std::weak_ptr<Control> target, std::weak_ptr<BoundSurfaceWake> wake) noexcept
        : target_(std::move(target)), wake_(std::move(wake)) {}

    void operator()() const {
        const std::shared_ptr<BoundSurfaceWake> wake = wake_.lock();
        if (!wake || !(*wake).connected.load(std::memory_order_acquire)) {
            return;
        }
        const std::shared_ptr<Control> target = target_.lock();
        if (!target) {
            return;
        }
        (*target).invalidate(invalidation::paint_only);
    }

private:
    std::weak_ptr<Control> target_;
    std::weak_ptr<BoundSurfaceWake> wake_;
};

// Posted when a paint found no free write lease (N17): the paint consumed
// the control's paint dirt and showed the last frame, so the control asks
// again on the next turn, until a reader gives a buffer back.
class RefusedLeaseRepaint final {
public:
    explicit RefusedLeaseRepaint(std::weak_ptr<Control> target) noexcept : target_(std::move(target)) {}

    void operator()() const {
        const std::shared_ptr<Control> target = target_.lock();
        if (!target || !(*target).is_alive()) {
            return;
        }
        (*target).invalidate(invalidation::paint_only);
    }

private:
    std::weak_ptr<Control> target_;
};

// A bound surface's wake, called on the producer's thread when it
// publishes: posts one repaint unless one is pending. It posts through the
// window's dispatcher handle and never takes a strong reference to the
// control: a producer that held the last reference would otherwise run the
// control's destructor, and the client's release, on its own thread
// (A-gf-abi-02-F2). The posted repaint holds only weak references.
class BoundSurfaceWakeCallback final {
public:
    BoundSurfaceWakeCallback(WindowDispatcher dispatcher, std::weak_ptr<Control> target,
                             std::weak_ptr<BoundSurfaceWake> wake) noexcept
        : dispatcher_(std::move(dispatcher)), target_(std::move(target)), wake_(std::move(wake)) {}

    void operator()() const noexcept {
        const std::shared_ptr<BoundSurfaceWake> wake = wake_.lock();
        if (!wake || !(*wake).connected.load(std::memory_order_acquire) ||
            (*wake).queued.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        try {
            // A window that is gone answers with a cancelled operation and
            // releases the repaint; nothing else is touched.
            static_cast<void>(dispatcher_.begin_invoke(BoundSurfaceRepaint(target_, wake_)));
        } catch (...) {
            (*wake).queued.store(false, std::memory_order_release);
        }
    }

private:
    WindowDispatcher dispatcher_;
    std::weak_ptr<Control> target_;
    std::weak_ptr<BoundSurfaceWake> wake_;
};

} // namespace

CustomControlState::CustomControlState(const gf_custom_control_callbacks& callbacks,
                                       const gf_custom_layout_callbacks& layout, std::size_t property_count)
    : callbacks_(callbacks), layout_(layout) {
    definitions_.reserve(property_count);
    changed_events_.reserve(property_count);
}

CustomControlState::~CustomControlState() {
    revoke();
}

std::vector<PropertyRegistration> CustomControlState::registrations(
    const Control& control, const std::vector<CustomPropertyDefinition>& definitions) {
    // Every name is checked against the base before any is defined, so a
    // clash leaves the base's properties as they were.
    for (const CustomPropertyDefinition& definition : definitions) {
        if (control.property_descriptor(definition.descriptor.name).has_value()) {
            throw std::invalid_argument("a custom property's name is one its base already defines");
        }
    }
    definitions_ = definitions;
    changed_events_.clear();
    for (std::size_t index = 0U; index < definitions_.size(); ++index) {
        std::unique_ptr<Event<>> changed;
        if (definitions_[index].change_notifications) {
            changed = std::make_unique<Event<>>();
        }
        changed_events_.push_back(std::move(changed));
    }
    std::vector<PropertyRegistration> made;
    made.reserve(definitions_.size());
    for (std::size_t index = 0U; index < definitions_.size(); ++index) {
        const PropertyDescriptor& descriptor = definitions_[index].descriptor;
        PropertyRegistration registration{};
        registration.descriptor = descriptor;
        registration.get = CustomPropertyGetter(control, *this, index);
        if (descriptor.writable) {
            registration.set = CustomPropertySetter(control, *this, index);
        }
        if (changed_events_[index]) {
            registration.connect_changed = detail::EventChangeConnector<>(*changed_events_[index]);
        }
        made.push_back(std::move(registration));
    }
    return made;
}

BindingValue CustomControlState::get(const Control& control, std::size_t index) const {
    if (revoked_) {
        throw std::logic_error("the custom control has been disposed");
    }
    const PropertyDescriptor& descriptor = definitions_[index].descriptor;
    gf_value record{};
    record.struct_size = value_size_1_0;
    void* context = callbacks_.context;
    gf_object self = registry().identity_of(&control);
    std::uint64_t property = static_cast<std::uint64_t>(index);
    gf_value* answer = &record;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), descriptor.name};
    const gf_status status = client_status(
        call_client(frame, callbacks_.get_property, context, self, property, answer));
    if (status != GF_STATUS_OK) {
        throw std::logic_error("the custom control's get_property failed");
    }
    if (record.kind != value_kind_of(descriptor.kind)) {
        throw std::logic_error("the custom control's get_property gave a value of another kind");
    }
    // Restores the size the library set, in case the callback wrote over it.
    record.struct_size = value_size_1_0;
    BindingValue read;
    if (read_value(&record, callback_slot, read) != GF_STATUS_OK) {
        throw std::logic_error("the custom control's get_property gave a malformed value");
    }
    const std::optional<BindingValue> converted = convert_property_value(read, descriptor);
    if (!converted) {
        throw std::logic_error("the custom control's get_property gave a value its property does not hold");
    }
    return *converted;
}

void CustomControlState::set(const Control& control, std::size_t index, const BindingValue& value) const {
    if (revoked_) {
        throw std::logic_error("the custom control has been disposed");
    }
    const PropertyDescriptor& descriptor = definitions_[index].descriptor;
    gf_value record{};
    record.struct_size = value_size_1_0;
    std::string_view text;
    if (!record_binding_value(value, record, text)) {
        throw std::invalid_argument("the value has no gf_value form");
    }
    // The value's text is valid only during the callback: the checked build
    // lends a scratch copy that is poisoned when set_property returns.
    const LentCallText lent(lent_texts_, text);
    record.text.data = lent.text().data();
    record.text.size = lent.text().size();
    void* context = callbacks_.context;
    gf_object self = registry().identity_of(&control);
    std::uint64_t property = static_cast<std::uint64_t>(index);
    const gf_value* given = &record;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), descriptor.name};
    const gf_status status = client_status(call_client(frame, callbacks_.set_property, context, self, property, given));
    if (status != GF_STATUS_OK) {
        throw std::invalid_argument("the custom control's set_property refused the value");
    }
}

void CustomControlState::paint(Control& control, Painter& painter, Rect local_damage) {
    if (revoked_) {
        return;
    }
    const Rect client = control.client_rectangle();
    if (bound_surface_) {
        const std::uint64_t sampled = (*bound_surface_).snapshot().published_generation;
        painter.draw_live_surface(bound_surface_, client);
        // This paint consumed the newest frame: the wake may post again. A
        // frame published while it ran asks for exactly one more repaint.
        if (wake_state_) {
            (*wake_state_).queued.store(false, std::memory_order_release);
            // The wake posts through the window's dispatcher, as the one
            // connected to the surface does (A-gf-abi-02-F2); a control no
            // longer in a window has nothing to repaint.
            const Window* window = control.attached_window();
            if ((*bound_surface_).snapshot().published_generation != sampled && window != nullptr) {
                const BoundSurfaceWakeCallback wake((*window).dispatcher(), control.weak_from_this(), wake_state_);
                wake();
            }
        }
        return;
    }
    const Window* window = control.attached_window();
    const double scale = window != nullptr ? (*window).scale() : 1.0;
    const double pixel_width = std::ceil(client.width * scale);
    const double pixel_height = std::ceil(client.height * scale);
    if (!std::isfinite(scale) || !(scale > 0.0) || !(pixel_width >= 1.0) || !(pixel_height >= 1.0) ||
        pixel_width > maximum_surface_side || pixel_height > maximum_surface_side) {
        return;
    }
    LiveSurfaceDescription description{};
    description.width = gui_forms::detail::saturating_cast<std::uint32_t>(pixel_width);
    description.height = gui_forms::detail::saturating_cast<std::uint32_t>(pixel_height);
    // One logical unit is scale pixels: the surface is drawn device-aligned,
    // one pixel per device pixel, over a destination at least the client.
    const Rect destination{0.0, 0.0, pixel_width / scale, pixel_height / scale};
    if (!surface_) {
        surface_ = LiveSurface::create(description);
        stale_surface_ = true;
    } else {
        const LiveSurfaceSnapshot snapshot = (*surface_).snapshot();
        if (snapshot.description.width != description.width || snapshot.description.height != description.height) {
            if (!(*surface_).reconfigure(description)) {
                painter.draw_live_surface(surface_, destination);
                return;
            }
            stale_surface_ = true;
        }
    }
    LiveSurfaceWriteLease lease = (*surface_).try_acquire_write(!stale_surface_);
    if (!lease) {
        // Every buffer is held by a reader: this paint shows the last frame,
        // and asks for another (N17). The surface is repainted whole then.
        painter.draw_live_surface(surface_, destination);
        stale_surface_ = true;
        try {
            static_cast<void>(control.begin_invoke(RefusedLeaseRepaint(control.weak_from_this())));
        } catch (const std::exception&) {
            // The repaint could not be posted (out of memory, or the
            // dispatcher has closed): stale_surface_ stays set, so the next
            // paint, whatever asks for it, repaints the surface whole.
        }
        return;
    }
    const Rect damage = stale_surface_ ? client : Rect::intersection(local_damage, client);
    std::span<std::byte> pixels = unchecked_view(lease.pixels());
    gf_paint_target target{};
    target.struct_size = sizeof(gf_paint_target);
    target.width = lease.width();
    target.height = lease.height();
    target.row_bytes = lease.row_bytes();
    target.pixels = reinterpret_cast<std::uint8_t*>(pixels.data());
    target.scale = scale;
    target.damage = gf_logical_rect{damage.x, damage.y, damage.width, damage.height};
    bool paint_failed = false;
    {
        void* context = callbacks_.context;
        gf_object self = registry().identity_of(&control);
        gf_paint_target* painted = &target;
        const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), paint_frame_name};
        const ClientAnswer<void> answer = call_client(frame, callbacks_.paint, context, self, painted);
        paint_failed = answer.failed;
    }
    if (revoked_) {
        // The callback disposed the control.
        lease.abandon();
        return;
    }
    if (paint_failed) {
        // The frame is not whole: the last one stays on screen, and the next
        // paint, whatever asks for it, repaints the surface. Nothing asks
        // for one here, or a callback that always fails would be painted
        // for ever.
        lease.abandon();
        stale_surface_ = true;
        painter.draw_live_surface(surface_, destination);
        return;
    }
    Rect pixel_damage{};
    if (!stale_surface_) {
        const double left = std::floor(damage.x * scale);
        const double top = std::floor(damage.y * scale);
        const double right = std::ceil((damage.x + damage.width) * scale);
        const double bottom = std::ceil((damage.y + damage.height) * scale);
        pixel_damage = Rect{left, top, right - left, bottom - top};
    }
    static_cast<void>(lease.publish(pixel_damage));
    stale_surface_ = false;
    painter.draw_live_surface(surface_, destination);
}

Event<>* CustomControlState::changed_event(std::size_t index) noexcept {
    if (index >= changed_events_.size()) {
        return nullptr;
    }
    return changed_events_[index].get();
}

void CustomControlState::bind_surface(Control& control, std::shared_ptr<LiveSurface> surface) {
    disconnect_wake();
    bound_surface_ = std::move(surface);
    connect_wake(control);
    control.invalidate(invalidation::paint_only);
}

void CustomControlState::unbind_surface(Control& control, const std::shared_ptr<LiveSurface>& surface) {
    if (!bound_surface_ || bound_surface_ != surface) {
        return;
    }
    disconnect_wake();
    bound_surface_.reset();
    // The callback's own surface no longer matches what was shown.
    stale_surface_ = true;
    control.invalidate(invalidation::paint_only);
}

void CustomControlState::connect_wake(Control& control) {
    disconnect_wake();
    Window* window = control.attached_window();
    if (!bound_surface_ || window == nullptr || revoked_) {
        return;
    }
    const Control::Ptr self = control.shared_from_this();
    if ((*window).queue_live_surface_presentation(self, bound_surface_)) {
        // The window's host samples the newest frames itself; a publication
        // posts nothing.
        direct_presentation_ = true;
        presented_in_ = (*window).window_ref();
        presented_control_ = self;
        return;
    }
    wake_state_ = gui_forms::detail::make_library_shared<BoundSurfaceWake>();
    wake_ = (*bound_surface_).connect_presentation_wake(
        BoundSurfaceWakeCallback((*window).dispatcher(), std::weak_ptr<Control>(self),
                                 std::weak_ptr<BoundSurfaceWake>(wake_state_)));
}

void CustomControlState::disconnect_wake() noexcept {
    if (direct_presentation_) {
        // The window would otherwise keep presenting the surface's last
        // frame over the control, and keep the surface alive, until the
        // control left it (A-gf-abi-02-F3). A window or control already
        // gone holds nothing; off the window's thread nothing is touched
        // (the registration then lapses when the control leaves).
        Window* const window = presented_in_.get();
        const std::shared_ptr<Control> control = presented_control_.lock();
        if (window != nullptr && control && (*window).check_access()) {
            static_cast<void>((*window).withdraw_live_surface_presentation(control, bound_surface_));
        }
    }
    presented_in_.reset();
    presented_control_.reset();
    direct_presentation_ = false;
    if (wake_state_) {
        (*wake_state_).connected.store(false, std::memory_order_release);
    }
    wake_.disconnect();
    wake_state_.reset();
}

void CustomControlState::revoke() noexcept {
    if (revoked_) {
        return;
    }
    // The publication closes first: its release runs before the control's,
    // and no grant runs after either.
    static_cast<void>(close_publication());
    revoked_ = true;
    disconnect_wake();
    if (armed_) {
        release_client(std::string_view{}, callbacks_.release, callbacks_.context);
    }
}

std::optional<Size> CustomControlState::measure(const Control& control, Size available) const {
    if (revoked_ || layout_.measure == nullptr) {
        return std::nullopt;
    }
    gf_logical_size given{};
    given.width = available.width;
    given.height = available.height;
    gf_logical_size preferred{};
    void* context = callbacks_.context;
    gf_object self = registry().identity_of(&control);
    gf_logical_size* answer = &preferred;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), "measure"};
    const gf_status status = client_status(call_client(frame, layout_.measure, context, self, given, answer));
    if (status != GF_STATUS_OK || !std::isfinite(preferred.width) || !std::isfinite(preferred.height) ||
        preferred.width < 0.0 || preferred.height < 0.0) {
        return std::nullopt;
    }
    const Size answered{preferred.width, preferred.height};
    return answered;
}

std::optional<bool> CustomControlState::hit_test(const Control& control, Point local_point) const {
    if (revoked_ || layout_.hit_test == nullptr) {
        return std::nullopt;
    }
    gf_logical_point point{};
    point.x = local_point.x;
    point.y = local_point.y;
    std::uint32_t hit = 2U;
    void* context = callbacks_.context;
    gf_object self = registry().identity_of(&control);
    std::uint32_t* answer = &hit;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), "hit_test"};
    const gf_status status = client_status(call_client(frame, layout_.hit_test, context, self, point, answer));
    if (status != GF_STATUS_OK || hit > 1U) {
        return std::nullopt;
    }
    const bool on_control = hit == 1U;
    return on_control;
}

void CustomControlState::describe(const Control& control, SemanticDescriptor& descriptor) const {
    if (revoked_ || layout_.semantics == nullptr) {
        return;
    }
    gf_custom_semantics record{};
    record.struct_size = static_cast<std::uint32_t>(sizeof(gf_custom_semantics));
    record.role = static_cast<std::uint32_t>(descriptor.role);
    record.name.data = descriptor.name.data();
    record.name.size = descriptor.name.size();
    record.value.data = descriptor.value.data();
    record.value.size = descriptor.value.size();
    record.description.data = descriptor.description.data();
    record.description.size = descriptor.description.size();
    void* context = callbacks_.context;
    gf_object self = registry().identity_of(&control);
    gf_custom_semantics* answer = &record;
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), "semantics"};
    const gf_status status = client_status(call_client(frame, layout_.semantics, context, self, answer));
    if (status != GF_STATUS_OK || record.role >= semantic_role_count) {
        return;
    }
    // Every text is checked before any is taken, so a malformed answer
    // leaves the base's description whole.
    std::string_view name;
    std::string_view value;
    std::string_view description;
    if (read_text(record.name, callback_slot, name) != GF_STATUS_OK ||
        read_text(record.value, callback_slot, value) != GF_STATUS_OK ||
        read_text(record.description, callback_slot, description) != GF_STATUS_OK) {
        return;
    }
    std::string named(name);
    std::string valued(value);
    std::string described(description);
    descriptor.role = static_cast<SemanticRole>(record.role);
    descriptor.name = std::move(named);
    descriptor.value = std::move(valued);
    descriptor.description = std::move(described);
}

void PublicationAttachment::record(const Control& control) {
    const SurfaceRoot* const root = control.attached_surface_root();
    root_ = root;
    window_ = root != nullptr ? (*root).window_ref() : WindowRef{};
    slot_ = control.surface_slot();
}

void PublicationAttachment::clear() noexcept {
    root_ = nullptr;
    window_.reset();
    slot_ = detail::tracker::Slot{};
}

bool PublicationAttachment::current(const Control& control) const noexcept {
    if (root_ == nullptr || !slot_.assigned() || !control.is_alive()) {
        return false;
    }
    const Window* const window = window_.get();
    if (window == nullptr) {
        return false;
    }
    const HostLifecyclePhase phase = (*window).host_lifecycle_phase();
    if (phase == HostLifecyclePhase::close_authorized || phase == HostLifecyclePhase::closed ||
        phase == HostLifecyclePhase::shutdown) {
        return false;
    }
    const SurfaceRoot* const root = control.attached_surface_root();
    const bool result = root == root_ && control.surface_slot() == slot_;
    return result;
}

gf_status CustomControlState::open_publication(Control& control, const gf_publication_spec& spec) {
    if (revoked_) {
        return GF_STATUS_DISPOSED;
    }
    static_cast<void>(close_publication());
    gf_publication_spec copied{};
    std::memcpy(&copied, &spec, sizeof(gf_publication_spec));
    copied.struct_size = publication_spec_size_1_9;
    const PublicationMode mode =
        copied.mode == GF_PUBLICATION_MODE_CONTINUAL ? PublicationMode::continual : PublicationMode::retained;
    publication_.bind(control, mode,
                      PublicationHandle::Grant(CustomPublicationGrant(control.weak_from_this(), *this)));
    publication_spec_ = copied;
    publication_open_ = true;
    return GF_STATUS_OK;
}

gf_status CustomControlState::need_publication(Control& control) {
    if (revoked_ || !publication_open_) {
        return GF_STATUS_INVALID_STATE;
    }
    const Window* const window = control.attached_window();
    if (window == nullptr) {
        publication_attachment_.clear();
        publication_.revoke();
        return GF_STATUS_INVALID_STATE;
    }
    if (!publication_attachment_.current(control)) {
        // A first need, or the control's attachment changed: what was
        // granted under the old one ends before the new one is recorded.
        publication_.revoke();
        publication_attachment_.record(control);
    }
    const bool held = publication_.need();
    if (!held) {
        publication_attachment_.clear();
        return GF_STATUS_INVALID_STATE;
    }
    return GF_STATUS_OK;
}

gf_status CustomControlState::withdraw_publication() noexcept {
    if (revoked_ || !publication_open_) {
        return GF_STATUS_INVALID_STATE;
    }
    publication_.withdraw();
    return GF_STATUS_OK;
}

gf_status CustomControlState::decline_publication(std::uint64_t ticket) {
    if (revoked_ || !publication_open_) {
        return GF_STATUS_INVALID_STATE;
    }
    const bool released = publication_.release(PublicationTicket{ticket});
    if (!released) {
        return GF_STATUS_INVALID_ARGUMENT;
    }
    return GF_STATUS_OK;
}

gf_status CustomControlState::close_publication() noexcept {
    if (!publication_open_) {
        return GF_STATUS_INVALID_STATE;
    }
    publication_.revoke();
    publication_attachment_.clear();
    publication_open_ = false;
    const gf_publication_spec closed = publication_spec_;
    publication_spec_ = gf_publication_spec{};
    if (closed.release != nullptr) {
        void* context = closed.context;
        const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, std::string_view{},
                                  publication_release_frame_name};
        static_cast<void>(call_client(frame, closed.release, context));
    }
    return GF_STATUS_OK;
}

void CustomControlState::note_publication_painted(PublicationTicket seen) {
    if (revoked_ || !publication_open_) {
        return;
    }
    publication_.note_painted(seen);
}

void CustomControlState::revoke_publication() noexcept {
    publication_.revoke();
    publication_attachment_.clear();
}

void CustomControlState::grant_publication(Control& control, PublicationGrant grant) {
    if (revoked_ || !publication_open_) {
        static_cast<void>(publication_.release(grant.ticket));
        return;
    }
    if (!publication_attachment_.current(control)) {
        // The window granted, but the control is no longer where its need
        // was opened (or the window is closing): never hand it out.
        revoke_publication();
        return;
    }
    void* context = publication_spec_.context;
    gf_object self = registry().identity_of(&control);
    std::uint64_t ticket = grant.ticket.value;
    std::int64_t frame_time_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(grant.frame_time.time_since_epoch()).count();
    const CallbackFrame frame{GF_SHADOW_FRAME_KIND_EVENT_CALLBACK, control.stable_id().value(), grant_frame_name};
    const ClientAnswer<void> answer =
        call_client(frame, publication_spec_.grant, context, self, ticket, frame_time_ns);
    // The caller may close the publication or dispose the control in the
    // grant (its state lives in the control, which the grant's target
    // holds). A failed grant publishes nothing: its ticket is given back, so
    // the window does not wait for it. A ticket of a closed publication is
    // unknown to the handle, which refuses it.
    if (answer.failed && !revoked_ && publication_open_) {
        static_cast<void>(publication_.release(grant.ticket));
    }
}

template <typename Base>
CustomControl<Base>::CustomControl(StableId stable_id, const gf_custom_control_callbacks& callbacks,
                                   const gf_custom_layout_callbacks& layout,
                                   const std::vector<CustomPropertyDefinition>& definitions, bool focusable)
    : Base(std::move(stable_id)), state_(callbacks, layout, definitions.size()) {
    std::vector<PropertyRegistration> registrations = state_.registrations(*this, definitions);
    for (PropertyRegistration& registration : registrations) {
        (*this).define_bindable_property(std::move(registration));
    }
    if (focusable) {
        (*this).focusable = true;
    }
}

template <typename Base>
void CustomControl<Base>::arm_release() noexcept {
    state_.arm();
}

template <typename Base>
bool CustomControl<Base>::notify_changed(std::size_t index) {
    Event<>* changed = state_.changed_event(index);
    if (changed == nullptr) {
        return false;
    }
    (*this).publish_change(*changed);
    return true;
}

template <typename Base>
Size CustomControl<Base>::measure(Size available) {
    const std::optional<Size> answered = state_.measure(*this, available);
    if (answered) {
        return *answered;
    }
    const Size measured = Base::measure(available);
    return measured;
}

template <typename Base>
bool CustomControl<Base>::hit_test_local(Point local_point) const {
    // The caller decides only inside the control's own bounds; outside them
    // the base's answer (a miss) stands.
    const bool inside = Base::hit_test_local(local_point);
    if (!inside) {
        return false;
    }
    const std::optional<bool> answered = state_.hit_test(*this, local_point);
    if (answered) {
        return *answered;
    }
    return inside;
}

template <typename Base>
SemanticDescriptor CustomControl<Base>::semantic_descriptor() const {
    SemanticDescriptor descriptor = Base::semantic_descriptor();
    state_.describe(*this, descriptor);
    return descriptor;
}

template <typename Base>
void CustomControl<Base>::on_paint(Painter& painter, Rect local_damage) {
    // A grant issued before this paint began is released by it: the paint
    // callback reads what the grant brought in.
    const PublicationTicket seen = state_.publication_outstanding();
    Base::on_paint(painter, local_damage);
    state_.paint(*this, painter, local_damage);
    state_.note_publication_painted(seen);
}

template <typename Base>
void CustomControl<Base>::bind_surface(std::shared_ptr<LiveSurface> surface) {
    state_.bind_surface(*this, std::move(surface));
}

template <typename Base>
void CustomControl<Base>::unbind_surface(const std::shared_ptr<LiveSurface>& surface) {
    state_.unbind_surface(*this, surface);
}

template <typename Base>
void CustomControl<Base>::on_attached_to_window() {
    Base::on_attached_to_window();
    state_.connect_wake(*this);
}

template <typename Base>
void CustomControl<Base>::on_detached_from_window() noexcept {
    state_.revoke_publication();
    state_.disconnect_wake();
    Base::on_detached_from_window();
}

template <typename Base>
void CustomControl<Base>::on_dispose() noexcept {
    Base::on_dispose();
    state_.revoke();
}

template class CustomControl<ScrollableControl>;
template class CustomControl<UserControl>;

CustomNotifyResult notify_custom_changed(Control& control, std::size_t index) {
    CustomControl<ScrollableControl>* scrollable = dynamic_cast<CustomControl<ScrollableControl>*>(&control);
    if (scrollable != nullptr) {
        return (*scrollable).notify_changed(index) ? CustomNotifyResult::notified : CustomNotifyResult::not_notifying;
    }
    CustomControl<UserControl>* user = dynamic_cast<CustomControl<UserControl>*>(&control);
    if (user != nullptr) {
        return (*user).notify_changed(index) ? CustomNotifyResult::notified : CustomNotifyResult::not_notifying;
    }
    return CustomNotifyResult::not_custom;
}

CustomControlState* custom_state(Control& control) noexcept {
    CustomControl<ScrollableControl>* scrollable = dynamic_cast<CustomControl<ScrollableControl>*>(&control);
    if (scrollable != nullptr) {
        return &(*scrollable).state();
    }
    CustomControl<UserControl>* user = dynamic_cast<CustomControl<UserControl>*>(&control);
    if (user != nullptr) {
        return &(*user).state();
    }
    return nullptr;
}

bool bind_custom_surface(Control& control, std::shared_ptr<LiveSurface> surface) {
    CustomControl<ScrollableControl>* scrollable = dynamic_cast<CustomControl<ScrollableControl>*>(&control);
    if (scrollable != nullptr) {
        (*scrollable).bind_surface(std::move(surface));
        return true;
    }
    CustomControl<UserControl>* user = dynamic_cast<CustomControl<UserControl>*>(&control);
    if (user != nullptr) {
        (*user).bind_surface(std::move(surface));
        return true;
    }
    return false;
}

bool unbind_custom_surface(Control& control, const std::shared_ptr<LiveSurface>& surface) {
    CustomControl<ScrollableControl>* scrollable = dynamic_cast<CustomControl<ScrollableControl>*>(&control);
    if (scrollable != nullptr) {
        (*scrollable).unbind_surface(surface);
        return true;
    }
    CustomControl<UserControl>* user = dynamic_cast<CustomControl<UserControl>*>(&control);
    if (user != nullptr) {
        (*user).unbind_surface(surface);
        return true;
    }
    return false;
}

} // namespace gui_forms::abi1

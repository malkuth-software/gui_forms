// HostedDocument (hosted_document.hpp): a frame program's document that is
// another GUI.Forms program.
#include "gui_forms/controls/hosted_document.hpp"

#include "../../core/surface_root/access/surface_forwarding_access.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace gui_forms {

// One layer of the program other than its document, shown as an overlay of
// the frame's window. Its local coordinates are the window's (an overlay
// spans the client area); it draws the layer's surface where the layer
// record places it, relative to the document's origin, and sends the
// pointer events that land on it to the layer.
class HostedLayerOverlay final : public Control {
public:
    HostedLayerOverlay(StableId stable_id, HostedProgramLink link, std::weak_ptr<Control> document)
        : Control(std::move(stable_id)), link_(std::move(link)), document_(std::move(document)) {}

    void set_view(HostedLayerView view) {
        view_ = std::move(view);
        invalidate(Dirty::paint | Dirty::hit_test);
    }
    [[nodiscard]] const HostedLayerView& view() const& noexcept { return view_; }
    const HostedLayerView& view() const&& = delete;

    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    void on_paint(Painter& painter, Rect local_damage) override;

protected:
    void on_mouse_down(MouseEventArgs& arguments) override;
    void on_mouse_up(MouseEventArgs& arguments) override;
    void on_mouse_move(MouseEventArgs& arguments) override;
    void on_mouse_wheel(MouseEventArgs& arguments) override;

private:
    // The layer's rectangle and the document's, in the window's units.
    [[nodiscard]] Rect layer_rect() const;
    [[nodiscard]] Rect document_rect() const;
    void forward(MouseEventArgs& arguments);

    HostedProgramLink link_;
    std::weak_ptr<Control> document_;
    HostedLayerView view_{};
};

Rect HostedLayerOverlay::document_rect() const {
    const Control::Ptr document = document_.lock();
    if (!document) {
        return Rect{};
    }
    const Rect bounds = (*document).absolute_bounds();
    return bounds;
}

Rect HostedLayerOverlay::layer_rect() const {
    const Rect document = document_rect();
    const Rect bounds{document.x + view_.bounds.x, document.y + view_.bounds.y, view_.bounds.width,
                      view_.bounds.height};
    return bounds;
}

bool HostedLayerOverlay::hit_test_local(Point local_point) const {
    const Rect layer = layer_rect();
    const bool inside = local_point.x >= layer.x && local_point.y >= layer.y &&
                        local_point.x < layer.x + layer.width && local_point.y < layer.y + layer.height;
    switch (view_.kind) {
    case HostedLayerKind::tooltip:
        // A Splash takes no input.
        return false;
    case HostedLayerKind::popup:
    case HostedLayerKind::menu:
        // The whole client: a press outside the popup dismisses it (or, on
        // the document, reaches the program, which closes it itself).
        return true;
    case HostedLayerKind::dialog: {
        // A sheet blocks its document and nothing else.
        const Rect document = document_rect();
        const bool over_document = local_point.x >= document.x && local_point.y >= document.y &&
                                   local_point.x < document.x + document.width &&
                                   local_point.y < document.y + document.height;
        return inside || over_document;
    }
    case HostedLayerKind::window:
    case HostedLayerKind::document:
        return inside;
    }
    return inside;
}

void HostedLayerOverlay::on_paint(Painter& painter, Rect local_damage) {
    static_cast<void>(local_damage);
    if (!view_.surface) {
        return;
    }
    painter.draw_live_surface(view_.surface, layer_rect());
}

void HostedLayerOverlay::forward(MouseEventArgs& arguments) {
    if (arguments.handled) {
        return;
    }
    // In the window's units: the overlay spans the client area, and the
    // layer and the document are placed by absolute bounds.
    const Point at = arguments.window_position;
    const Rect layer = layer_rect();
    const bool inside = at.x >= layer.x && at.y >= layer.y && at.x < layer.x + layer.width &&
                        at.y < layer.y + layer.height;
    const Rect document = document_rect();
    const bool over_document = at.x >= document.x && at.y >= document.y && at.x < document.x + document.width &&
                               at.y < document.y + document.height;
    const PointerEvent event = pointer_event_of(arguments);
    const double scale = view_.scale > 0.0 ? view_.scale : 1.0;
    if (inside || view_.kind == HostedLayerKind::dialog) {
        const Point device{(at.x - layer.x) * scale, (at.y - layer.y) * scale};
        static_cast<void>(link_.send_pointer(view_.layer, event, device));
    } else if (over_document && (view_.kind == HostedLayerKind::popup || view_.kind == HostedLayerKind::menu)) {
        // On the document: the program closes its own popup, as a press
        // outside it in its own surface would.
        const std::vector<HostedLayerView> layers = link_.layers();
        for (const HostedLayerView& candidate : layers) {
            if (candidate.kind == HostedLayerKind::document) {
                const Point device{(at.x - document.x) * scale, (at.y - document.y) * scale};
                static_cast<void>(link_.send_pointer(candidate.layer, event, device));
            }
        }
    } else if (arguments.action == PointerAction::down) {
        // Outside the document: the frame dismisses the popup.
        static_cast<void>(link_.send_dismiss(view_.layer));
    }
    arguments.handled = true;
}

void HostedLayerOverlay::on_mouse_down(MouseEventArgs& arguments) {
    Control::on_mouse_down(arguments);
    forward(arguments);
}

void HostedLayerOverlay::on_mouse_up(MouseEventArgs& arguments) {
    Control::on_mouse_up(arguments);
    forward(arguments);
}

void HostedLayerOverlay::on_mouse_move(MouseEventArgs& arguments) {
    Control::on_mouse_move(arguments);
    forward(arguments);
}

void HostedLayerOverlay::on_mouse_wheel(MouseEventArgs& arguments) {
    Control::on_mouse_wheel(arguments);
    forward(arguments);
}

// ---- HostedDocument -----------------------------------------------------------

struct HostedDocument::LayerSlot final {
    std::uint32_t layer{};
    std::shared_ptr<HostedLayerOverlay> overlay{};
    OverlayToken token{};
};

namespace {

// Runs the document's program events on the UI thread.
struct TakeProgramEvents final {
    std::weak_ptr<Control> document{};
    void operator()() const {
        const Control::Ptr held = document.lock();
        if (held) {
            (*static_cast<HostedDocument*>(held.get())).take_program_events();
        }
    }
};

// The link's doorbell: posts TakeProgramEvents through the window's
// dispatcher, from the content worker's thread.
struct PostProgramEvents final {
    WindowDispatcher dispatcher;
    std::weak_ptr<Control> document{};
    void operator()() const {
        static_cast<void>(dispatcher.begin_invoke(TakeProgramEvents{document}));
    }
};

// A document's name is one dotted-path segment.
void check_name(const std::string& name) {
    if (name.find('.') != std::string::npos) {
        throw std::invalid_argument("a hosted document's name is one path segment: it may not hold '.'");
    }
}

} // namespace

HostedDocument::HostedDocument(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = true;
}

HostedDocument::~HostedDocument() {
    link_.set_wake({});
    close_all_layers();
}

void HostedDocument::initialize_control_tree() {
    const std::string prefix(stable_id().value());
    surface_ = make_control<ContentSurface>(StableId(prefix + ".surface"));
    // The document takes the keyboard; the surface shows the program.
    (*surface_).focusable = false;
    (*surface_).dock = DockStyle::fill;
    add_child(surface_);
    on((*surface_).mouse_down(), *this, &HostedDocument::surface_mouse_down);
    on((*surface_).mouse_up(), *this, &HostedDocument::surface_mouse);
    on((*surface_).mouse_move(), *this, &HostedDocument::surface_mouse);
    on((*surface_).mouse_wheel(), *this, &HostedDocument::surface_mouse);
}

void HostedDocument::start(HostedDocumentOptions options) {
    std::string name = options.name.empty() ? std::string(stable_id().value()) : options.name;
    check_name(name);
    HostedContentOptions content{};
    content.executable = options.executable;
    content.arguments = options.arguments;
    content.slot_bytes = options.slot_bytes;
    content.start_timeout = options.start_timeout;
    content.stop_grace = options.stop_grace;
    content.role = HostedRole::program;
    HostedContent made = make_hosted_content(std::move(content));
    // The old program's layers go with it.
    link_.set_wake({});
    close_all_layers();
    options_ = std::move(options);
    name_ = std::move(name);
    link_ = made.link;
    ++statistics_.generation;
    connect_wake();
    (*surface_).start_program(std::move(made.program), true);
    send_environment();
    invalidate(Dirty::semantics);
}

void HostedDocument::terminate() {
    (*surface_).terminate();
}

bool HostedDocument::request_close() {
    const std::uint64_t query = link_.send_close_query();
    pending_close_query_ = query;
    const bool asked = query != 0U;
    return asked;
}

ContentSurfaceStatus HostedDocument::status() const noexcept {
    const ContentSurfaceStatus result = (*surface_).status();
    return result;
}

Event<ContentSurfaceStatus>& HostedDocument::status_changed() noexcept {
    return (*surface_).status_changed();
}

const std::string& HostedDocument::failure() const& noexcept {
    return (*surface_).failure();
}

std::vector<HostedLayerView> HostedDocument::layers() const {
    std::vector<HostedLayerView> result = link_.layers();
    return result;
}

std::uint32_t HostedDocument::document_layer() const {
    const std::vector<HostedLayerView> open = link_.layers();
    for (const HostedLayerView& view : open) {
        if (view.kind == HostedLayerKind::document) {
            return view.layer;
        }
    }
    return 0U;
}

void HostedDocument::connect_wake() {
    SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr || !link_) {
        return;
    }
    PostProgramEvents post{(*root).dispatcher(), weak_from_this()};
    link_.set_wake(std::function<void()>(post));
}

void HostedDocument::send_environment() {
    SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr || !link_) {
        return;
    }
    HostedEnvironmentRecord record{};
    ++environment_generation_;
    record.generation = environment_generation_;
    record.theme = std::string((*root).theme().id());
    record.document = name_;
    record.file_roots = options_.file_roots;
    record.recovery_path = options_.recovery_path;
    static_cast<void>(link_.send_environment(record));
}

void HostedDocument::theme_changed(const Theme& theme) {
    static_cast<void>(theme);
    send_environment();
}

void HostedDocument::on_attached_to_window() {
    Control::on_attached_to_window();
    SurfaceRoot* const root = attached_surface_root();
    if (root != nullptr) {
        theme_subscription_ = (*root).theme_changed().subscribe(
            *this, Delegate<const Theme&>::bind<HostedDocument, &HostedDocument::theme_changed>(*this));
    }
    connect_wake();
    send_environment();
}

void HostedDocument::on_detaching_from_window(SurfaceRoot& former_window) noexcept {
    theme_subscription_.disconnect();
    link_.set_wake({});
    close_all_layers();
    Control::on_detaching_from_window(former_window);
}

void HostedDocument::on_preview_key_down(PreviewKeyDownEventArgs& arguments) {
    Control::on_preview_key_down(arguments);
    // Every key goes to the program, Tab and the dialog keys included; the
    // ones it leaves unhandled come back and continue here.
    if (link_.connected()) {
        arguments.is_input_key = true;
    }
}

void HostedDocument::forward_key(KeyEventArgs& arguments, KeyAction action) {
    if (arguments.handled || arguments.released_by_deactivation || !link_.connected()) {
        return;
    }
    const KeyEvent event = key_event_of(arguments, action);
    const std::uint64_t sequence = link_.next_key_sequence();
    if (link_.send_key(sequence, event) == HostedSendResult::sent) {
        ++statistics_.keys_sent;
        arguments.handled = true;
    }
}

void HostedDocument::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    forward_key(arguments, KeyAction::down);
}

void HostedDocument::on_key_up(KeyEventArgs& arguments) {
    Control::on_key_up(arguments);
    forward_key(arguments, KeyAction::up);
}

void HostedDocument::on_text_input(TextInputEvent& event) {
    Control::on_text_input(event);
    if (event.handled || !link_.connected()) {
        return;
    }
    if (link_.send_text(event.text_utf8, event.composing) == HostedSendResult::sent) {
        event.handled = true;
    }
}

void HostedDocument::on_focus_changed(bool focused) {
    Control::on_focus_changed(focused);
    const std::uint32_t layer = document_layer();
    if (layer != 0U) {
        static_cast<void>(link_.send_focus(layer, focused));
    }
}

void HostedDocument::surface_mouse_down(const MouseEventArgs& arguments) {
    // The document takes the keyboard when its program is pressed on.
    SurfaceRoot* const root = attached_surface_root();
    if (root != nullptr) {
        static_cast<void>((*root).request_focus(shared_from_this()));
    }
    surface_mouse(arguments);
}

void HostedDocument::surface_mouse(const MouseEventArgs& arguments) {
    const std::uint32_t layer = document_layer();
    SurfaceRoot* const root = attached_surface_root();
    if (layer == 0U || root == nullptr) {
        return;
    }
    const double scale = (*root).scale();
    const PointerEvent event = pointer_event_of(arguments);
    const Point device{arguments.location.x * scale, arguments.location.y * scale};
    static_cast<void>(link_.send_pointer(layer, event, device));
}

void HostedDocument::take_program_events() {
    events_.clear();
    link_.take_events(events_);
    for (const HostedProgramEvent& event : events_) {
        if (const HostedLayerPlaced* const placed = std::get_if<HostedLayerPlaced>(&event)) {
            place_layer(*placed);
        } else if (const HostedLayerClosed* const closed = std::get_if<HostedLayerClosed>(&event)) {
            close_layer((*closed).layer);
        } else if (const HostedLayerPainted* const painted = std::get_if<HostedLayerPainted>(&event)) {
            for (LayerSlot& slot : slots_) {
                if (slot.layer == (*painted).layer && slot.overlay) {
                    (*slot.overlay).invalidate(Dirty::paint);
                }
            }
        } else if (const HostedKeyReturned* const returned = std::get_if<HostedKeyReturned>(&event)) {
            key_returned(*returned);
        } else if (const HostedCloseAnswered* const answered = std::get_if<HostedCloseAnswered>(&event)) {
            if ((*answered).query == pending_close_query_) {
                pending_close_query_ = 0U;
                close_answered_.emit((*answered).allowed);
            }
        }
    }
}

void HostedDocument::place_layer(const HostedLayerPlaced& placed) {
    const HostedLayerView& view = placed.view;
    if (view.kind == HostedLayerKind::document) {
        if (view.title != title_) {
            title_ = view.title;
            invalidate(Dirty::semantics);
            title_changed_.emit();
        }
        return;
    }
    for (LayerSlot& slot : slots_) {
        if (slot.layer == view.layer) {
            (*slot.overlay).set_view(view);
            return;
        }
    }
    SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr) {
        return;
    }
    LayerSlot slot{};
    slot.layer = view.layer;
    const std::string id = std::string(stable_id().value()) + ".layer" + std::to_string(view.layer);
    slot.overlay = make_control<HostedLayerOverlay>(StableId(id), link_, weak_from_this());
    (*slot.overlay).set_view(view);
    OverlayOptions overlay_options{};
    // A tooltip shows over a disabled document too.
    overlay_options.require_enabled_owner = view.kind != HostedLayerKind::tooltip;
    slot.token = (*root).open_overlay(shared_from_this(), slot.overlay, overlay_options);
    ++statistics_.layers_opened;
    slots_.push_back(std::move(slot));
}

void HostedDocument::close_layer(std::uint32_t layer) {
    std::vector<LayerSlot> kept{};
    for (LayerSlot& slot : slots_) {
        if (slot.layer == layer) {
            slot.token.disconnect();
            ++statistics_.layers_closed;
        } else {
            kept.push_back(std::move(slot));
        }
    }
    slots_ = std::move(kept);
}

void HostedDocument::close_all_layers() noexcept {
    for (LayerSlot& slot : slots_) {
        slot.token.disconnect();
    }
    statistics_.layers_closed += slots_.size();
    slots_.clear();
}

void HostedDocument::key_returned(const HostedKeyReturned& returned) {
    ++statistics_.keys_returned;
    SurfaceRoot* const root = attached_surface_root();
    const Control::Ptr focused = root != nullptr ? (*root).focused_control() : Control::Ptr{};
    // The focus moved on while the key was away: it is not replayed where
    // it was not typed.
    if (root == nullptr || focused.get() != this) {
        ++statistics_.returned_keys_discarded;
        return;
    }
    ++statistics_.returned_keys_resumed;
    static_cast<void>(detail::SurfaceForwardingAccess::resume_unhandled_key(*root, focused, returned.key));
}

} // namespace gui_forms

// HostedDocument (hosted_document.hpp): a frame program's document that is
// another GUI.Forms program.
#include "../client_spanning_bounds.hpp"
#include "gui_forms/controls/hosted_document.hpp"

#include "../../core/collections/array.hpp"
#include "../../core/surface_root/access/surface_forwarding_access.hpp"
#include "../../core/surface_root/sub_surface/sub_surface_nodes.hpp"
#include "../../core/content/hosted/hosted_automation_hook.hpp"
#include "../../core/content/hosted/hosted_wire_codec.hpp"
#include "../../core/json/json_reader/json_reader.hpp"
#include "../../platform/library_files.hpp"
#include "gui_forms/automation/tools/model_tools.hpp"
#include "gui_forms/components/context_menu/context_menu.hpp"
#include "gui_forms/controls/button.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/host/services/host_services.hpp"
#include "gui_forms/dispatcher/window_dispatcher/window_dispatcher.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/events/mouse_events/mouse_events.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <type_traits>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

#include <stxlib/casts.hpp>
#include <stxlib/files.hpp>

namespace gui_forms {

using automation::ModelToolAccess;
using automation::ModelToolCall;
using automation::ModelToolError;
using automation::ModelToolRegistration;
using automation::ModelToolReply;
using automation::ModelToolSpec;

// The wire's bounds of the controls' enumerations (hosted_wire_codec.hpp),
// which the core reads as numbers: each follows its enumeration.
static_assert(detail::hosted_wire::menu_item_kind_last == static_cast<std::uint32_t>(MenuItemKind::submenu));
static_assert(maximum_hosted_menu_depth == maximum_menu_depth);
static_assert(detail::hosted_wire::model_tool_error_last ==
              static_cast<std::uint32_t>(automation::ModelToolError::expectation_failed));
static_assert(detail::hosted_wire::model_tool_error_unknown_tool ==
              static_cast<std::uint32_t>(automation::ModelToolError::unknown_tool));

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

    // The overlay spans the client area, as Callout's layer does: it asks
    // for the size it is offered (the window measures an overlay root with
    // its client), and it is placed over the whole client at each layout,
    // so a window resize, which marks the overlays' bounds, carries it to
    // the new client.
    [[nodiscard]] Size measure(Size available) override { return available; }
    void arrange(Rect final_bounds) override;
    [[nodiscard]] bool hit_test_local(Point local_point) const override;
    void on_paint(Painter& painter, Rect local_damage) override;
    // The layer's tree, stitched under the overlay's own node.
    [[nodiscard]] SemanticDescriptor semantic_descriptor() const override;
    [[nodiscard]] std::vector<SemanticNode> semantic_virtual_children() const override;
    bool on_semantic_child_action(std::string_view stable_id, SemanticAction action,
                                  std::string_view value) override;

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

void HostedLayerOverlay::arrange(Rect final_bounds) {
    Control::arrange(detail::client_spanning_bounds(*this, final_bounds));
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

namespace {

SemanticRole layer_role(HostedLayerKind kind) noexcept {
    switch (kind) {
    case HostedLayerKind::menu:
        return SemanticRole::menu;
    case HostedLayerKind::tooltip:
        return SemanticRole::tool_tip;
    case HostedLayerKind::dialog:
        return SemanticRole::dialog;
    case HostedLayerKind::document:
        return SemanticRole::document;
    case HostedLayerKind::popup:
    case HostedLayerKind::window:
        return SemanticRole::pane;
    }
    return SemanticRole::pane;
}

// How many nodes lie below `node`.
std::size_t descendant_count(const SemanticNode& node) {
    std::size_t count = 0U;
    std::vector<const SemanticNode*> work{&node};
    while (!work.empty()) {
        const SemanticNode& next = *work.back();
        work.pop_back();
        count += next.children.size();
        for (const SemanticNode& child : next.children) {
            work.push_back(&child);
        }
    }
    return count;
}

// Where the depth cap stands in one node list.
struct CapLevel final {
    std::vector<SemanticNode>* nodes{};
    std::size_t next{};
};

// A program's tree may nest deeper (its controls' depth and its virtual
// children's) than a window publishes virtual children
// (maximum_virtual_semantic_depth, the bound that keeps every snapshot
// walk's stack small): a node at the last level keeps no children here and
// says how many it left out (SemanticNode::omitted_descendants). The
// document's own snapshot, which a path through the document reaches
// (`doc2.main`), has them all, and a call naming a deeper node by path
// goes to the program, which finds it in its own tree.
void cap_virtual_depth(std::vector<SemanticNode>& roots) {
    std::vector<CapLevel> stack{};
    stack.push_back(CapLevel{&roots, 0U});
    while (!stack.empty()) {
        // invalidation: taken again each pass of the walk; not used after the pop or push below changes the stack
        CapLevel& level = stack.back();
        if (level.next == (*level.nodes).size()) {
            stack.pop_back();
            continue;
        }
        SemanticNode& node = (*level.nodes)[level.next];
        ++level.next;
        if (node.children.empty()) {
            continue;
        }
        if (stack.size() == maximum_virtual_semantic_depth) {
            node.omitted_descendants += descendant_count(node);
            node.children.clear();
            continue;
        }
        // `level` and `node` are not used after the push.
        stack.push_back(CapLevel{&node.children, 0U});
    }
}

// The program's `snapshot` as virtual children of the control `prefix`
// names (its stable ID and a '.'), placed at `origin` in the window.
std::vector<SemanticNode> stitched_nodes(const SemanticSnapshot& snapshot, const std::string& prefix, Point origin,
                                         bool focused) {
    std::vector<SemanticNode> nodes = snapshot.roots;
    detail::translate_sub_surface_nodes(nodes, prefix, origin, 1.0, focused);
    cap_virtual_depth(nodes);
    return nodes;
}

// The action a stitched node `stable_id` names, for the program: the
// node's control and virtual child in the program's tree. False when the
// node is not one of `snapshot`'s or does not offer the action.
bool stitched_action(const SemanticSnapshot& snapshot, std::string_view own, std::string_view stable_id,
                     SemanticAction action, std::uint32_t layer, std::string_view value,
                     HostedSemanticActionRecord& record) {
    const bool prefixed = stable_id.size() > own.size() + 1U && stable_id.substr(0U, own.size()) == own &&
                          stable_id[own.size()] == '.';
    if (!prefixed) {
        return false;
    }
    const std::string_view inner = stable_id.substr(own.size() + 1U);
    detail::SubSurfaceNodeTarget target{};
    if (!detail::find_sub_surface_node(snapshot.roots, inner, RuntimeId{}, target) || target.control.value == 0U) {
        return false;
    }
    const SemanticNode& node = *target.node;
    const bool offered = std::find(node.actions.begin(), node.actions.end(), action) != node.actions.end();
    const bool focus_offered =
        action == SemanticAction::focus && has_semantic_state(node.states, SemanticState::focusable);
    if (!offered && !focus_offered) {
        return false;
    }
    record.layer = layer;
    record.control = target.control.value;
    record.virtual_child = std::string(target.virtual_child);
    record.action = action;
    record.value = std::string(value);
    return true;
}

} // namespace

SemanticDescriptor HostedLayerOverlay::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = layer_role(view_.kind);
    descriptor.name = view_.title;
    descriptor.modal = view_.kind == HostedLayerKind::dialog;
    descriptor.exposed = view_.kind != HostedLayerKind::tooltip || !view_.title.empty();
    return descriptor;
}

std::vector<SemanticNode> HostedLayerOverlay::semantic_virtual_children() const {
    if (!view_.semantics) {
        return {};
    }
    const Rect layer = layer_rect();
    std::string prefix(stable_id().value());
    prefix += '.';
    std::vector<SemanticNode> nodes = stitched_nodes(*view_.semantics, prefix, Point{layer.x, layer.y}, true);
    return nodes;
}

bool HostedLayerOverlay::on_semantic_child_action(std::string_view stable_id_text, SemanticAction action,
                                                  std::string_view value) {
    if (!view_.semantics) {
        return false;
    }
    HostedSemanticActionRecord record{};
    if (!stitched_action(*view_.semantics, stable_id().value(), stable_id_text, action, view_.layer, value, record)) {
        return false;
    }
    const bool sent = link_.send_semantic_action(record) == HostedSendResult::sent;
    return sent;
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

// The documents started and not destroyed (HostedDocument::running), and
// the kinds whose tools were asked for. UI thread: a frame's documents
// live on its UI thread.
// Built once and never destroyed, so nothing runs for them at exit.
using HeldDocuments = detail::ProcessStatic<std::vector<std::weak_ptr<HostedDocument>>>;
using HeldKinds = detail::ProcessStatic<std::vector<std::string>>;
using HeldFlag = detail::ProcessStatic<bool>;
static_assert(std::is_trivially_destructible_v<HeldDocuments>);
static_assert(std::is_trivially_destructible_v<HeldKinds>);
static_assert(std::is_trivially_destructible_v<HeldFlag>);

std::vector<std::weak_ptr<HostedDocument>>& document_registry() {
    static const HeldDocuments documents{};
    return documents.get();
}

std::vector<std::string>& asked_kinds() {
    static const HeldKinds kinds{};
    return kinds.get();
}

// A path given as UTF-8 text (the options' texts), and a path as UTF-8.
std::filesystem::path utf8_path(const std::string& text) {
    const std::u8string spelled(text.begin(), text.end());
    std::filesystem::path path(spelled);
    return path;
}

std::string utf8_text(const FilePath& path) {
    const std::u8string spelled = path.u8string();
    std::string text(spelled.begin(), spelled.end());
    return text;
}

const char* content_status_word(ContentSurfaceStatus status) noexcept {
    switch (status) {
    case ContentSurfaceStatus::live:
        return "live";
    case ContentSurfaceStatus::stale:
        return "stale";
    case ContentSurfaceStatus::failed:
        return "failed";
    case ContentSurfaceStatus::ended:
        return "ended";
    case ContentSurfaceStatus::terminating:
        return "terminating";
    case ContentSurfaceStatus::abandoned:
        return "abandoned";
    case ContentSurfaceStatus::disconnected:
        return "not started";
    case ContentSurfaceStatus::waiting:
        return "starting";
    }
    return "starting";
}

// The frame's `documents` tool: each running document's name, kind,
// state, generation, title and unsaved mark.
void documents_tool(void* context, const ModelToolCall& call, ModelToolReply& reply) {
    static_cast<void>(context);
    static_cast<void>(call);
    const std::vector<std::shared_ptr<HostedDocument>> documents = HostedDocument::running();
    std::string text{};
    for (const std::shared_ptr<HostedDocument>& document : documents) {
        const HostedDocument& shown = *document;
        text += shown.name();
        if (!shown.options().kind.empty()) {
            text += " [" + shown.options().kind + "]";
        }
        text += " ";
        text += content_status_word(shown.status());
        text += " generation " + std::to_string(shown.generation());
        if (!shown.title().empty()) {
            text += " \"" + shown.title() + "\"";
        }
        if (shown.unsaved()) {
            text += " unsaved";
        }
        text += "\n";
    }
    if (text.empty()) {
        text = "no documents are open\n";
    } else {
        text += "address a document's windows and nodes as <document>.<window>.<node>\n";
    }
    static_cast<void>(reply.text(text.data(), text.size()));
}

// A kind tool reached without a document (the router forwards every call
// that names one).
void kind_tool_unrouted(void* context, const ModelToolCall& call, ModelToolReply& reply) {
    static_cast<void>(context);
    static_cast<void>(call);
    reply.fail(ModelToolError::invalid_arguments, "name the document this tool runs in", "documents lists them");
}

void register_documents_tool() {
    static const HeldFlag held_registered{};
    bool& registered = held_registered.get();
    if (registered) {
        return;
    }
    registered = true;
    ModelToolSpec spec{};
    spec.name = "documents";
    spec.title = "Documents";
    spec.description = "The frame's documents, each a program of its own: name, kind, state (live, stale, failed, "
                       "ended), generation, title and unsaved mark. Address one's windows and nodes by dotted path, "
                       "<document>.<window>.<node>.";
    spec.input_schema = "{\"type\":\"object\",\"properties\":{},\"additionalProperties\":false}";
    const ModelToolRegistration registration = register_model_tool(spec, &documents_tool, nullptr);
    // A refusal is recorded and the windows tool reports it.
    static_cast<void>(registration);
}

} // namespace

HostedDocument::HostedDocument(StableId stable_id) : Control(std::move(stable_id)) {
    focusable = true;
}

HostedDocument::~HostedDocument() {
    link_.clear_wake();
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
    on((*surface_).status_changed(), *this, &HostedDocument::status_seen);
    (*surface_).set_status_caption(ContentSurfaceStatus::failed, "This document stopped");
    (*surface_).set_status_caption(ContentSurfaceStatus::ended, "This document closed");
    // The lifecycle buttons, over the veil; shown by status_seen.
    reopen_button_ = make_control<Button>(StableId(prefix + ".reopen"), "Reopen");
    close_button_ = make_control<Button>(StableId(prefix + ".close"), "Close");
    terminate_button_ = make_control<Button>(StableId(prefix + ".terminate"), "Terminate");
    (*reopen_button_).visible = false;
    (*close_button_).visible = false;
    (*terminate_button_).visible = false;
    add_child(reopen_button_);
    add_child(close_button_);
    add_child(terminate_button_);
    on((*reopen_button_).clicked(), *this, &HostedDocument::reopen_pressed);
    on((*close_button_).clicked(), *this, &HostedDocument::close_pressed);
    on((*terminate_button_).clicked(), *this, &HostedDocument::terminate_pressed);
    // The program's menu, merged by the frame; never shown by the control.
    menu_strip_ = make_control<MenuStrip>(StableId(prefix + ".menu"));
    on((*menu_strip_).item_invoked(), *this, &HostedDocument::menu_invoked);
}

void HostedDocument::start(HostedDocumentOptions options) {
    std::string name = options.name;
    if (name.empty()) {
        const std::string_view own = stable_id().value();
        const std::size_t dot = own.rfind('.');
        name = std::string(dot == std::string_view::npos ? own : own.substr(dot + 1U));
    }
    check_name(name);
    for (const std::shared_ptr<HostedDocument>& other : running()) {
        if (other.get() != this && (*other).name() == name) {
            throw std::invalid_argument("another running document is named " + name);
        }
    }
    HostedContentOptions content{};
    content.executable = options.executable;
    content.arguments = options.arguments;
    content.slot_bytes = options.slot_bytes;
    content.start_timeout = options.start_timeout;
    content.stop_grace = options.stop_grace;
    content.role = HostedRole::program;
    // The program's output and error go to the document's log.
    if (!options.log_path.empty()) {
        content.output_path = utf8_path(options.log_path);
    }
    // The environment is the program's greeting: it has the document's
    // name, theme and recovery path before its first window.
    {
        const HostedEnvironmentRecord record = environment_record(name, options);
        std::vector<std::byte> payload{};
        encode_hosted_environment(payload, record);
        append_hosted_message(content.greeting, HostedMessageKind::environment, payload);
    }
    HostedContent made = make_hosted_content(std::move(content));
    // The old program's layers and requests go with it.
    if (!revoke_requests()) {
        return;
    }
    link_.clear_wake();
    close_all_layers();
    semantics_.reset();
    document_layer_shown_ = 0U;
    published_ = HostedPublishedRecord{};
    options_ = std::move(options);
    name_ = std::move(name);
    link_ = made.link;
    ++statistics_.generation;
    connect_wake();
    kind_tools_call_ = 0U;
    log("started generation " + std::to_string(statistics_.generation) + ": " +
        utf8_text(options_.executable));
    if (!offer_recovery()) {
        return;
    }
    std::vector<std::weak_ptr<HostedDocument>>& registry = document_registry();
    bool listed = false;
    for (const std::weak_ptr<HostedDocument>& entry : registry) {
        listed = listed || entry.lock().get() == this;
    }
    if (!listed) {
        registry.push_back(std::static_pointer_cast<HostedDocument>(shared_from_this()));
    }
    register_documents_tool();
    (*surface_).start_program(std::move(made.program), true);
    invalidate(Dirty::semantics);
}

void HostedDocument::terminate() {
    if (!revoke_requests()) {
        return;
    }
    log("terminated by the frame");
    (*surface_).terminate();
}

bool HostedDocument::request_close() {
    const std::uint64_t query = link_.send_close_query();
    pending_close_query_ = query;
    const bool asked = query != 0U;
    return asked;
}

void HostedDocument::reopen() {
    // A copy: start takes its options, and the stored ones are replaced.
    HostedDocumentOptions options = options_;
    options.name = name_;
    log("reopened");
    start(std::move(options));
}

void HostedDocument::reopen_pressed() {
    // The frame's input's edge: a program that cannot start again stays
    // stopped, its cause in the log and on the veil.
    try {
        reopen();
    } catch (const std::exception& error) {
        log(std::string("reopen failed: ") + error.what());
    }
}

void HostedDocument::close_pressed() {
    detail::call_out_last(close_requested_);
}

void HostedDocument::terminate_pressed() {
    terminate();
}

void HostedDocument::log(std::string line) {
    if (lifecycle_log_.size() >= lifecycle_log_lines) {
        lifecycle_log_.erase(lifecycle_log_.begin());
    }
    if (!options_.log_path.empty()) {
        // A log that cannot be written leaves the kept lines.
        stxlib::OperationResult<stxlib::File> opened =
            platform::open_file(utf8_path(options_.log_path), stxlib::FileMode::append);
        if (opened.succeeded()) {
            const std::string entry = name_ + ": " + line + '\n';
            const stxlib::View<stxlib::Byte> bytes(stxlib::byte_view<const stxlib::Byte>(entry.data()),
                                                   static_cast<stxlib::usize>(entry.size()));
            static_cast<void>((*opened.value()).write_all(bytes));
        }
    }
    lifecycle_log_.push_back(std::move(line));
}

bool HostedDocument::offer_recovery() {
    const std::string& path = options_.recovery_path;
    if (path.empty() || !platform::names_regular_file(utf8_path(path))) {
        return true;
    }
    HostedRecoveryOffer offer{};
    offer.path = path;
    if (!detail::call_out(detail::CallOutCaller::of(*this), recovery_offered_, offer)) {
        return false;
    }
    if (offer.recover) {
        log("recovery copy offered to the program");
        return true;
    }
    static_cast<void>(platform::remove_file(utf8_path(path)));
    log("recovery copy declined and deleted");
    return true;
}

void HostedDocument::status_seen(ContentSurfaceStatus status) {
    const bool stopped = status == ContentSurfaceStatus::failed || status == ContentSurfaceStatus::ended ||
                         status == ContentSurfaceStatus::abandoned;
    std::string line = std::string("state ") + content_status_word(status);
    if (stopped) {
        if (!revoke_requests()) {
            return;
        }
        const std::string_view cause = (*surface_).failure();
        if (!cause.empty()) {
            line += ": ";
            line += cause;
        }
        std::string caption = status == ContentSurfaceStatus::ended ? "This document closed" : "This document stopped";
        if (!cause.empty()) {
            caption += ": ";
            caption += cause;
        }
        (*surface_).set_status_caption(status, std::move(caption));
    }
    log(std::move(line));
    (*reopen_button_).visible = stopped;
    (*close_button_).visible = stopped;
    (*terminate_button_).visible = status == ContentSurfaceStatus::stale;
    invalidate(Dirty::layout | Dirty::semantics);
}

void HostedDocument::on_layout() {
    Control::on_layout();
    // The buttons under the veil's caption, centred: laid out when the
    // status or the bounds change, never per event.
    const Rect area = client_rectangle();
    constexpr double width = 96.0;
    constexpr double height = 28.0;
    constexpr double gap = 8.0;
    const double top = area.y + area.height / 2.0 + 24.0;
    const double middle = area.x + area.width / 2.0;
    (*terminate_button_).set_bounds(Rect{middle - width / 2.0, top, width, height});
    (*reopen_button_).set_bounds(Rect{middle - width - gap / 2.0, top, width, height});
    (*close_button_).set_bounds(Rect{middle + gap / 2.0, top, width, height});
}

ContentSurfaceStatus HostedDocument::status() const noexcept {
    const ContentSurfaceStatus result = (*surface_).status();
    return result;
}

Event<ContentSurfaceStatus>& HostedDocument::status_changed() noexcept {
    return (*surface_).status_changed();
}

std::string_view HostedDocument::failure() const& noexcept {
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

HostedEnvironmentRecord HostedDocument::environment_record(const std::string& document_name,
                                                           const HostedDocumentOptions& options) {
    HostedEnvironmentRecord record{};
    ++environment_generation_;
    record.generation = environment_generation_;
    SurfaceRoot* const root = attached_surface_root();
    if (root != nullptr) {
        record.theme = std::string((*root).theme().id());
    }
    record.document = document_name;
    record.file_roots = options.file_roots;
    record.recovery_path = options.recovery_path;
    return record;
}

void HostedDocument::send_environment() {
    if (attached_surface_root() == nullptr || !link_) {
        return;
    }
    const HostedEnvironmentRecord record = environment_record(name_, options_);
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
    link_.clear_wake();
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
    if (!focused && !revoke_requests()) {
        return;
    }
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
    // A handler of an event raised below may destroy the document: each
    // pass ends when it did not survive.
    const detail::CallOutCaller caller = detail::CallOutCaller::of(*this);
    for (const HostedProgramEvent& event : events_) {
        if (!caller.survived()) {
            return;
        }
        if (const HostedLayerPlaced* const placed = std::get_if<HostedLayerPlaced>(&event)) {
            place_layer(*placed);
        } else if (const HostedLayerClosed* const closed = std::get_if<HostedLayerClosed>(&event)) {
            if ((*closed).layer == document_layer_shown_) {
                document_layer_shown_ = 0U;
                semantics_.reset();
                invalidate(Dirty::semantics);
            }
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
                log((*answered).allowed ? "close agreed" : "close refused");
                if ((*answered).allowed && !options_.recovery_path.empty()) {
                    // The program asked about its changes: no copy remains.
                    static_cast<void>(platform::remove_file(utf8_path(options_.recovery_path)));
                }
                if (!detail::call_out(detail::CallOutCaller::of(*this), close_answered_, (*answered).allowed)) {
                    return;
                }
            }
        } else if (const HostedRequestRaised* const raised = std::get_if<HostedRequestRaised>(&event)) {
            request_raised((*raised).request);
        } else if (const HostedRequestsRevoked* const revoked = std::get_if<HostedRequestsRevoked>(&event)) {
            statistics_.requests_revoked += (*revoked).requests.size();
            if (!detail::call_out(detail::CallOutCaller::of(*this), requests_revoked_, (*revoked).requests)) {
                return;
            }
        } else if (const HostedStatePublished* const published = std::get_if<HostedStatePublished>(&event)) {
            state_published((*published).state);
        } else if (const HostedSemanticsArrived* const arrived = std::get_if<HostedSemanticsArrived>(&event)) {
            ++statistics_.semantic_trees;
            if ((*arrived).layer == document_layer_shown_) {
                semantics_ = (*arrived).semantics;
                invalidate(Dirty::semantics);
            }
            for (LayerSlot& slot : slots_) {
                if (slot.layer == (*arrived).layer && slot.overlay) {
                    HostedLayerView view = (*slot.overlay).view();
                    view.semantics = (*arrived).semantics;
                    (*slot.overlay).set_view(std::move(view));
                    (*slot.overlay).invalidate(Dirty::semantics);
                }
            }
        } else if (const HostedMenuArrived* const menu = std::get_if<HostedMenuArrived>(&event)) {
            menu_arrived((*menu).menu);
        } else if (const HostedAutomationReplied* const replied = std::get_if<HostedAutomationReplied>(&event)) {
            if ((*replied).call == kind_tools_call_ && kind_tools_call_ != 0U) {
                register_kind_tools(kind_tools_call_);
            }
        }
    }
}

void HostedDocument::place_layer(const HostedLayerPlaced& placed) {
    const HostedLayerView& view = placed.view;
    if (view.kind == HostedLayerKind::document) {
        if (document_layer_shown_ == 0U) {
            request_kind_tools();
        }
        document_layer_shown_ = view.layer;
        if (view.title != title_) {
            title_ = view.title;
            invalidate(Dirty::semantics);
            if (!detail::call_out(detail::CallOutCaller::of(*this), title_changed_)) {
                return;
            }
        }
        return;
    }
    SurfaceRoot* const root = attached_surface_root();
    // The overlay spans the client area (its local coordinates are the
    // window's, and a popup's press outside it lands on it). It places
    // itself over the client at each layout (HostedLayerOverlay::arrange);
    // its requested bounds say the same, for readers of them.
    const Size client = root != nullptr ? (*root).client_size() : Size{};
    const Rect spanned{0.0, 0.0, client.width, client.height};
    for (LayerSlot& slot : slots_) {
        if (slot.layer == view.layer) {
            if (root != nullptr && (*slot.overlay).requested_bounds() != spanned) {
                (*slot.overlay).set_requested_bounds(spanned);
            }
            (*slot.overlay).set_view(view);
            return;
        }
    }
    if (root == nullptr) {
        return;
    }
    LayerSlot slot{};
    slot.layer = view.layer;
    const std::string id = std::string(stable_id().value()) + ".layer" + std::to_string(view.layer);
    slot.overlay = make_control<HostedLayerOverlay>(StableId(id), link_, weak_from_this());
    (*slot.overlay).set_requested_bounds(spanned);
    (*slot.overlay).set_view(view);
    OverlayOptions overlay_options{};
    // A tooltip shows over a disabled document too.
    overlay_options.require_enabled_owner = view.kind != HostedLayerKind::tooltip;
    // Popups, menus and tool tips are transient; a hosted window is not.
    overlay_options.transient = view.kind == HostedLayerKind::popup || view.kind == HostedLayerKind::menu ||
                                view.kind == HostedLayerKind::tooltip;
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

std::vector<std::shared_ptr<HostedDocument>> HostedDocument::running() {
    std::vector<std::weak_ptr<HostedDocument>>& registry = document_registry();
    std::vector<std::shared_ptr<HostedDocument>> documents{};
    std::vector<std::weak_ptr<HostedDocument>> kept{};
    for (const std::weak_ptr<HostedDocument>& entry : registry) {
        std::shared_ptr<HostedDocument> document = entry.lock();
        if (document) {
            kept.push_back(entry);
            documents.push_back(std::move(document));
        }
    }
    registry = std::move(kept);
    return documents;
}

void HostedDocument::request_kind_tools() {
    const std::string& kind = options_.kind;
    if (kind.empty()) {
        return;
    }
    std::vector<std::string>& kinds = asked_kinds();
    if (std::find(kinds.begin(), kinds.end(), kind) != kinds.end()) {
        return;
    }
    HostedAutomationCallRecord call{};
    call.model_cause = false;
    call.tool = gui_forms::detail::hosted_tool_specs_call;
    call.arguments_json = "{}";
    kind_tools_call_ = link_.send_automation_call(std::move(call));
    if (kind_tools_call_ != 0U) {
        kinds.push_back(kind);
    }
}

void HostedDocument::register_kind_tools(std::uint64_t call) {
    kind_tools_call_ = 0U;
    HostedAutomationReplyRecord reply{};
    if (!link_.take_automation_reply(call, reply) || !reply.succeeded) {
        return;
    }
    const gui_forms::detail::JsonReadResult read = gui_forms::detail::read_json(reply.structured_json);
    const gui_forms::detail::JsonValue* const tools = read ? read.root.find("tools") : nullptr;
    if (tools == nullptr || (*tools).kind != gui_forms::detail::JsonKind::array) {
        return;
    }
    for (const gui_forms::detail::JsonValue& tool : (*tools).items) {
        const gui_forms::detail::JsonValue* const name = tool.find("name");
        const gui_forms::detail::JsonValue* const title = tool.find("title");
        const gui_forms::detail::JsonValue* const description = tool.find("description");
        const gui_forms::detail::JsonValue* const schema = tool.find("input_schema");
        const gui_forms::detail::JsonValue* const acting = tool.find("acting");
        const gui_forms::detail::JsonValue* const destructive = tool.find("destructive");
        const gui_forms::detail::JsonValue* const settles = tool.find("settles");
        if (name == nullptr || (*name).kind != gui_forms::detail::JsonKind::string) {
            continue;
        }
        ModelToolSpec spec{};
        spec.name = (*name).text.c_str();
        spec.title = title != nullptr ? (*title).text.c_str() : nullptr;
        spec.description = description != nullptr ? (*description).text.c_str() : "";
        spec.input_schema = schema != nullptr ? (*schema).text.c_str() : nullptr;
        spec.access = acting != nullptr && (*acting).boolean ? ModelToolAccess::acting : ModelToolAccess::read_only;
        spec.destructive = destructive != nullptr && (*destructive).boolean;
        spec.settles = settles != nullptr && (*settles).boolean;
        // A name the frame has already (its own tool, another kind's) is
        // refused and recorded; the windows tool reports it.
        const ModelToolRegistration registration = register_model_tool(spec, &kind_tool_unrouted, nullptr);
        static_cast<void>(registration);
    }
}

Rect HostedDocument::caret() const noexcept {
    const Rect caret{published_.caret_x, published_.caret_y, published_.caret_width, published_.caret_height};
    return caret;
}

namespace {

// The document's own events, in the registry's order (manifests/
// control-schema.json, hosted_document), after Control's.
constexpr stx::Array<InteractionDeclaration, 9> hosted_document_interactions{{
    {.name = "close_requested", .payload = "", .mutable_payload = false},
    {.name = "recovery_offered", .payload = "HostedRecoveryOffer", .mutable_payload = true},
    {.name = "title_changed", .payload = "", .mutable_payload = false},
    {.name = "status_changed", .payload = "ContentSurfaceStatus", .mutable_payload = false},
    {.name = "close_answered", .payload = "bool", .mutable_payload = false},
    {.name = "request_raised", .payload = "HostedDocumentRequest", .mutable_payload = true},
    {.name = "requests_revoked", .payload = "std::vector<std::uint64_t>", .mutable_payload = false},
    {.name = "unsaved_changed", .payload = "bool", .mutable_payload = false},
    {.name = "menu_changed", .payload = "", .mutable_payload = false},
}};

} // namespace

void HostedDocument::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), hosted_document_interactions.begin(), hosted_document_interactions.end());
}

const ControlAnatomy& HostedDocument::anatomy() const noexcept {
    static const ControlAnatomy document{
        .control_id = "hosted_document",
        .parts = base_control_anatomy().parts,
        .states = base_control_anatomy().states,
        .custom_states = {},
        .item_systems = {},
    };
    return document;
}

SemanticDescriptor HostedDocument::semantic_descriptor() const {
    SemanticDescriptor descriptor{};
    descriptor.role = SemanticRole::document;
    // Named as every control is, by its accessible name; else by the
    // program's title, then its name.
    if (!accessible_name.read().empty()) {
        descriptor.name = accessible_name.read();
    } else {
        descriptor.name = title_.empty() ? name_ : title_;
    }
    descriptor.description = accessible_description.read();
    descriptor.actions = {SemanticAction::focus};
    descriptor.exposed = true;
    return descriptor;
}

std::vector<SemanticNode> HostedDocument::semantic_virtual_children() const {
    if (!semantics_) {
        return {};
    }
    const Rect bounds = absolute_bounds();
    std::string prefix(stable_id().value());
    prefix += '.';
    SurfaceRoot* const root = attached_surface_root();
    const bool focused = root != nullptr && (*root).focused_control().get() == this;
    std::vector<SemanticNode> nodes = stitched_nodes(*semantics_, prefix, Point{bounds.x, bounds.y}, focused);
    return nodes;
}

bool HostedDocument::on_semantic_child_action(std::string_view stable_id_text, SemanticAction action,
                                              std::string_view value) {
    if (!semantics_) {
        return false;
    }
    HostedSemanticActionRecord record{};
    if (!stitched_action(*semantics_, stable_id().value(), stable_id_text, action, document_layer(), value, record)) {
        return false;
    }
    const bool sent = link_.send_semantic_action(record) == HostedSendResult::sent;
    // Keyboard focus enters the program through the document.
    if (sent && action == SemanticAction::focus) {
        SurfaceRoot* const root = attached_surface_root();
        if (root != nullptr) {
            static_cast<void>((*root).request_focus(shared_from_this()));
        }
    }
    return sent;
}

void HostedDocument::request_raised(const HostedRequestRecord& request) {
    ++statistics_.requests_raised;
    HostedDocumentRequest raised{};
    raised.request = request;
    if (!detail::call_out(detail::CallOutCaller::of(*this), request_raised_, raised)) {
        return;
    }
    if (!raised.handled) {
        serve_request(raised.request);
    }
}

bool HostedDocument::answer_request(const HostedAnswerRecord& answer) {
    const bool sent = link_.send_answer(answer) == HostedSendResult::sent;
    if (sent) {
        ++statistics_.requests_answered;
    }
    return sent;
}

namespace {

std::vector<HostFileDialogFilter> dialog_filters(const std::vector<std::string>& lines) {
    std::vector<HostFileDialogFilter> filters{};
    for (const std::string& line : lines) {
        HostFileDialogFilter filter{};
        const std::size_t tab = line.find('\t');
        filter.label = line.substr(0U, tab);
        std::size_t at = tab == std::string::npos ? line.size() : tab + 1U;
        while (at < line.size()) {
            const std::size_t end = std::min(line.find(';', at), line.size());
            if (end > at) {
                filter.extensions.push_back(line.substr(at, end - at));
            }
            at = end + 1U;
        }
        filters.push_back(std::move(filter));
    }
    return filters;
}

// The host dialog a request asks for; false for a request that is not a
// dialog.
bool host_dialog_of(const HostedRequestRecord& request, HostDialogRequest& dialog) {
    dialog.request_id = request.request;
    switch (request.kind) {
    case HostedRequestKind::open_file: {
        HostOpenFileDialogRequest open{};
        open.title = request.title;
        open.initial_directory = request.text;
        open.suggested_name = request.name;
        open.allow_multiple = request.value == 1U;
        open.filters = dialog_filters(request.filters);
        dialog.payload = std::move(open);
        return true;
    }
    case HostedRequestKind::save_file: {
        HostSaveFileDialogRequest save{};
        save.title = request.title;
        save.initial_directory = request.text;
        save.suggested_name = request.name;
        save.filters = dialog_filters(request.filters);
        dialog.payload = std::move(save);
        return true;
    }
    case HostedRequestKind::folder: {
        HostFolderDialogRequest folder{};
        folder.title = request.title;
        folder.initial_directory = request.text;
        dialog.payload = std::move(folder);
        return true;
    }
    case HostedRequestKind::color: {
        HostColorDialogRequest color{};
        color.title = request.title;
        color.initial_rgba = request.value;
        dialog.payload = color;
        return true;
    }
    case HostedRequestKind::clipboard_write:
    case HostedRequestKind::alert:
        break;
    default:
        // A value outside the enumeration: the fallback after the switch.
        break;
    }
    return false;
}

HostedAnswerOutcome answer_outcome(HostDialogOutcome outcome) noexcept {
    const HostedAnswerOutcome result =
        outcome == HostDialogOutcome::accepted ? HostedAnswerOutcome::accepted : HostedAnswerOutcome::cancelled;
    return result;
}

} // namespace

void HostedDocument::serve_request(const HostedRequestRecord& request) {
    SurfaceRoot* const root = attached_surface_root();
    HostServices* const services = root != nullptr ? (*root).host_services() : nullptr;
    if (request.kind == HostedRequestKind::clipboard_write) {
        if (services != nullptr) {
            static_cast<void>((*services).write_clipboard_text(request.text));
        }
        return;
    }
    if (request.kind == HostedRequestKind::alert) {
        if (services != nullptr) {
            HostSoundCueRequest cue{};
            cue.cue = HostSoundCue::warning;
            static_cast<void>((*services).play_sound_cue(cue));
        }
        return;
    }
    HostedAnswerRecord answer{};
    answer.request = request.request;
    answer.outcome = HostedAnswerOutcome::failed;
    HostDialogRequest dialog{};
    if (services != nullptr && host_dialog_of(request, dialog)) {
        // The frame's own dialog, shown now: the request stays outstanding
        // until it returns.
        const HostDialogResult result = (*services).show_dialog(dialog);
        if (!result.status.accepted()) {
            answer.outcome = HostedAnswerOutcome::failed;
        } else if (const HostPathDialogResult* const paths = std::get_if<HostPathDialogResult>(&result.payload)) {
            answer.outcome = answer_outcome((*paths).outcome);
            answer.paths = (*paths).paths;
        } else if (const HostColorDialogResult* const color = std::get_if<HostColorDialogResult>(&result.payload)) {
            answer.outcome = answer_outcome((*color).outcome);
            answer.value = (*color).rgba;
        }
    }
    // Revoked meanwhile (the program ended, the focus left): the answer is
    // refused and nothing is sent.
    static_cast<void>(answer_request(answer));
}

bool HostedDocument::revoke_requests() {
    const std::vector<std::uint64_t> revoked = link_.revoke_requests();
    if (revoked.empty()) {
        return true;
    }
    statistics_.requests_revoked += revoked.size();
    const bool survived = detail::call_out(detail::CallOutCaller::of(*this), requests_revoked_, revoked);
    return survived;
}

void HostedDocument::state_published(const HostedPublishedRecord& state) {
    const bool unsaved_changed = state.unsaved != published_.unsaved;
    const bool cursor_changed = state.cursor != published_.cursor;
    published_ = state;
    // A cursor kind this release does not know shows the arrow.
    if (cursor_changed) {
        const CursorKind kind = state.cursor <= static_cast<std::uint32_t>(CursorKind::help)
                                    ? static_cast<CursorKind>(state.cursor)
                                    : CursorKind::arrow;
        (*surface_).cursor = stxlib::Optional<CursorKind>::of(kind);
    }
    if (unsaved_changed) {
        invalidate(Dirty::semantics);
        detail::call_out_last(unsaved_changed_, published_.unsaved);
    }
}

namespace {

// Where a menu's items are being built: the spec list and the id of its
// owning item.
struct MenuBuild final {
    std::string id{};
    std::vector<MenuItemSpec>* items{};
};

} // namespace

void HostedDocument::menu_arrived(const HostedMenuRecord& menu) {
    // The record lists every item after its parent (the decoder checked),
    // so each finds its parent built already. Pointers into the specs are
    // taken only after every level is complete: the tree is built level by
    // level from the flat list, top-level menus first.
    std::vector<MenuStripItemSpec> tops{};
    for (const HostedMenuItemRecord& item : menu.items) {
        if (item.parent.empty()) {
            MenuStripItemSpec top{};
            top.stable_id = item.id;
            top.text = item.text;
            top.enabled = item.enabled;
            tops.push_back(std::move(top));
        }
    }
    // Items are attached by walking the flat list once per depth level; the
    // depth is bounded by maximum_menu_depth.
    std::vector<MenuBuild> level{};
    for (MenuStripItemSpec& top : tops) {
        level.push_back(MenuBuild{top.stable_id, &top.items});
    }
    for (std::size_t depth = 0U; depth <= maximum_menu_depth && !level.empty(); ++depth) {
        // First every item of this level is appended to its parent's list,
        // then the next level's pointers are taken (no list grows after).
        for (const HostedMenuItemRecord& item : menu.items) {
            for (MenuBuild& parent : level) {
                if (!item.parent.empty() && item.parent == parent.id) {
                    MenuItemSpec spec{};
                    spec.stable_id = item.id;
                    spec.kind = static_cast<MenuItemKind>(item.kind);
                    spec.text = item.text;
                    spec.enabled = item.enabled;
                    spec.checked = item.checked;
                    (*parent.items).push_back(std::move(spec));
                }
            }
        }
        std::vector<MenuBuild> next{};
        for (MenuBuild& parent : level) {
            for (MenuItemSpec& child : *parent.items) {
                next.push_back(MenuBuild{child.stable_id, &child.children});
            }
        }
        level = std::move(next);
    }
    (*menu_strip_).set_items(std::move(tops));
    detail::call_out_last(menu_changed_);
}

void HostedDocument::menu_invoked(const MenuStripInvocation& invocation) {
    HostedSemanticActionRecord record{};
    record.layer = 0U;
    record.virtual_child = invocation.item.item_id;
    record.action = SemanticAction::press;
    static_cast<void>(link_.send_semantic_action(record));
}

} // namespace gui_forms

namespace gui_forms {

HostedCloseSequence::HostedCloseSequence(std::vector<std::shared_ptr<HostedDocument>> documents)
    : documents_(std::move(documents)) {}

HostedCloseSequence::~HostedCloseSequence() = default;

void HostedCloseSequence::begin() {
    running_ = true;
    next_ = 0U;
    ask_next();
}

void HostedCloseSequence::ask_next() {
    while (next_ < documents_.size()) {
        HostedDocument& document = *documents_[next_];
        ++next_;
        // A stopped document has nothing to ask: it agrees.
        if (document.request_close()) {
            on(document.close_answered(), *this, &HostedCloseSequence::answered);
            return;
        }
    }
    running_ = false;
    detail::call_out_last(finished_, true);
}

void HostedCloseSequence::answered(bool allowed) {
    if (!running_) {
        return;
    }
    if (!allowed) {
        running_ = false;
        detail::call_out_last(finished_, false);
        return;
    }
    ask_next();
}

} // namespace gui_forms

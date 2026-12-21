// The hosted program host (hosted_host.hpp): the window manager's layered
// mode over a HostedClient.
#include "hosted_host.hpp"

#include "../../core/collections/vector.hpp"
#include "../offscreen_font_lookup.hpp"
#include "../../render/skia/executor/sealed_pages.hpp"
#include "../../core/content/hosted/hosted_automation_hook.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/automation/tools/model_tools.hpp"
#include "gui_forms/content/hosted/hosted_client.hpp"
#include "gui_forms/content/hosted/hosted_document_state.hpp"
#include "gui_forms/controls/menu_strip.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"
#include "gui_forms/window/window.hpp"

#include <stxlib/threads.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace gui_forms::host {

namespace hosted_detail {

namespace {

// While the program asks for display frames (a live surface animates), the
// pump ticks at this interval; otherwise it waits for the frame's messages
// alone.
inline constexpr std::chrono::milliseconds frame_interval{16};
inline constexpr std::chrono::milliseconds idle_wait{std::chrono::hours(24)};

// One window's layer: its id on the wire, what was last sent for it, and
// where it lies in the manager's surface (for the frame's pointer events).
struct LayerEntry final {
    HostWindowId window{};
    std::uint32_t layer{};
    HostedLayerRecord sent{};
    bool document{};
    Rect content{};
    double scale{1.0};
    std::string stable_id{};
    // The semantic generation and layout pass last sent (none yet: the
    // maximum), so a tree is sent only when it changed.
    std::uint64_t semantic_generation{~std::uint64_t{0}};
    std::uint64_t layout_sequence{~std::uint64_t{0}};
};

// A layer's window, for the manager's thread only (host_work's semantic
// actions): refreshed at each present_layers, valid until the next.
struct UiLayer final {
    std::uint32_t layer{};
    Window* model{};
    bool document{};
};

struct PendingSemantics final {
    std::uint32_t layer{};
    std::shared_ptr<SemanticSnapshot> snapshot{};
};

// A host dialog the frame was asked to show: its request on the wire and
// the manager's ticket the answer goes back with.
struct DialogTicket final {
    std::uint64_t request{};
    std::uint64_t ticket{};
    bool color{};
};

// A layer's newest frame, copied from the manager's raster; a newer one
// replaces it before it is sent.
struct PendingFrame final {
    std::uint32_t layer{};
    bool document{};
    std::uint32_t width{};
    std::uint32_t height{};
    bool opaque{};
    std::vector<std::byte> pixels{};
};

struct ReturnedKey final {
    std::uint64_t sequence{};
    HostedKeyRecord key{};
};

struct CloseAnswer final {
    std::uint64_t query{};
    bool allowed{};
};

// `text` cut to at most `limit` bytes at a UTF-8 boundary.
std::string bounded_utf8(std::string_view text, std::size_t limit) {
    std::size_t length = std::min(text.size(), limit);
    while (length > 0U && length < text.size() &&
           (static_cast<unsigned char>(text[length]) & 0xC0U) == 0x80U) {
        --length;
    }
    std::string result(text.substr(0U, length));
    return result;
}

// What the manager handed the pump, in the order it is sent: layer records,
// then frames, then closed layers, then keys and answers.
struct Outbox final {
    stx::Vector<HostedLayerRecord> layers{};
    stx::Vector<PendingFrame> frames{};
    stx::Vector<PendingSemantics> semantics{};
    stx::Vector<std::uint32_t> closed{};
    stx::Vector<ReturnedKey> keys{};
    stx::Vector<CloseAnswer> answers{};
    stx::Vector<HostedRequestRecord> requests{};
    stxlib::Optional<HostedPublishedRecord> state{};
    stxlib::Optional<HostedMenuRecord> menu{};
    stx::Vector<HostedAutomationReplyRecord> replies{};
    // The manager's thread ran its host work after a ping: the document
    // responds, which the pong tells the frame.
    bool pong{};
};

bool same_menu(const HostedMenuRecord& left, const HostedMenuRecord& right) noexcept {
    if (left.items.size() != right.items.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < left.items.size(); ++index) {
        const HostedMenuItemRecord& a = left.items[index];
        const HostedMenuItemRecord& b = right.items[index];
        const bool same = a.id == b.id && a.parent == b.parent && a.kind == b.kind && a.text == b.text &&
                          a.shortcut == b.shortcut && a.enabled == b.enabled && a.checked == b.checked;
        if (!same) {
            return false;
        }
    }
    return true;
}

// Where a flattening stands in one item list.
struct MenuLevel final {
    const std::vector<MenuItemSpec>* items{};
    std::size_t next{};
    std::string parent{};
};

// The primary window's main menu as data, depth first (MenuStrip's items:
// a top-level menu, then its items, each under its parent).
HostedMenuRecord menu_record(const MenuStrip& strip) {
    HostedMenuRecord record{};
    for (const MenuStripItemSpec& top : strip.items()) {
        if (!top.visible || record.items.size() >= maximum_hosted_menu_items) {
            continue;
        }
        HostedMenuItemRecord menu{};
        menu.id = top.stable_id;
        menu.kind = static_cast<std::uint32_t>(MenuItemKind::submenu);
        menu.text = top.text;
        menu.enabled = top.enabled;
        record.items.push_back(std::move(menu));
        std::vector<MenuLevel> stack{};
        stack.push_back(MenuLevel{&top.items, 0U, top.stable_id});
        while (!stack.empty() && record.items.size() < maximum_hosted_menu_items) {
            // invalidation: taken again each pass of the walk; not used after the pop or push below changes the stack
            MenuLevel& level = stack.back();
            if (level.next == (*level.items).size()) {
                stack.pop_back();
                continue;
            }
            const MenuItemSpec& item = (*level.items)[level.next];
            ++level.next;
            HostedMenuItemRecord entry{};
            entry.id = item.stable_id;
            entry.parent = level.parent;
            entry.kind = static_cast<std::uint32_t>(item.kind);
            entry.text = item.text;
            entry.enabled = item.enabled;
            entry.checked = item.checked;
            if (item.command) {
                const CommandState& state = (*item.command).state();
                if (!state.visible) {
                    continue;
                }
                if (entry.text.empty()) {
                    entry.text = state.text;
                }
                entry.enabled = state.enabled;
                entry.checked = state.checked;
                entry.shortcut = state.shortcut;
            }
            // An item without an id cannot be named back; it is left out.
            if (entry.id.empty()) {
                continue;
            }
            entry.text = bounded_utf8(entry.text, maximum_hosted_menu_text_bytes);
            record.items.push_back(std::move(entry));
            if (!item.children.empty() && stack.size() < maximum_menu_depth) {
                const std::string parent = item.stable_id;
                // `level` is not used after the push.
                stack.push_back(MenuLevel{&item.children, 0U, parent});
            }
        }
    }
    return record;
}

// The item `id` of the strip's menus, or null.
const MenuItemSpec* find_menu_item(const MenuStrip& strip, std::string_view id, std::string& top_level) {
    for (const MenuStripItemSpec& top : strip.items()) {
        std::vector<MenuLevel> stack{};
        stack.push_back(MenuLevel{&top.items, 0U, std::string{}});
        while (!stack.empty()) {
            // invalidation: taken again each pass of the walk; not used after the pop or push below changes the stack
            MenuLevel& level = stack.back();
            if (level.next == (*level.items).size()) {
                stack.pop_back();
                continue;
            }
            const MenuItemSpec& item = (*level.items)[level.next];
            ++level.next;
            if (item.stable_id == id) {
                top_level = top.stable_id;
                return &item;
            }
            if (!item.children.empty() && stack.size() < maximum_menu_depth) {
                stack.push_back(MenuLevel{&item.children, 0U, std::string{}});
            }
        }
    }
    return nullptr;
}

// "#rrggbb", as the manager's colour dialog reads an answer (an answer's
// value is RGBA, red in the high byte).
std::string color_text(std::uint32_t rgba) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text(7U, '#');
    for (std::size_t index = 0U; index < 6U; ++index) {
        const std::uint32_t shift = 28U - 4U * static_cast<std::uint32_t>(index);
        // index: index < 6 and text holds 7 characters.
        text[index + 1U] = digits[(rgba >> shift) & 0xFU];
    }
    return text;
}

// A file dialog's filters on the wire: "label<TAB>ext;ext".
std::vector<std::string> filter_lines(const std::vector<HostFileDialogFilter>& filters) {
    std::vector<std::string> lines{};
    for (const HostFileDialogFilter& filter : filters) {
        if (lines.size() >= maximum_hosted_request_filters) {
            break;
        }
        std::string line = filter.label;
        line.push_back('\t');
        for (std::size_t index = 0U; index < filter.extensions.size(); ++index) {
            if (index != 0U) {
                line.push_back(';');
            }
            line += filter.extensions[index];
        }
        lines.push_back(bounded_utf8(line, maximum_hosted_request_line_bytes));
    }
    return lines;
}

HostedLayerKind layer_kind(const surface_detail::SurfaceHostLayer& layer) noexcept {
    switch (layer.role) {
    case surface_detail::SurfaceHostLayerRole::primary:
        return HostedLayerKind::document;
    case surface_detail::SurfaceHostLayerRole::popup:
        return layer.splash ? HostedLayerKind::tooltip : HostedLayerKind::popup;
    case surface_detail::SurfaceHostLayerRole::modal:
        return HostedLayerKind::dialog;
    case surface_detail::SurfaceHostLayerRole::window:
        return HostedLayerKind::window;
    }
    return HostedLayerKind::window;
}

bool same_layer_record(const HostedLayerRecord& left, const HostedLayerRecord& right) noexcept {
    const bool same = left.layer == right.layer && left.owner == right.owner && left.kind == right.kind &&
                      left.modality == right.modality && left.x == right.x && left.y == right.y &&
                      left.width == right.width && left.height == right.height && left.scale == right.scale &&
                      left.title == right.title;
    return same;
}

std::shared_ptr<const Theme> theme_named(std::string_view name) {
    if (name == "default") {
        std::shared_ptr<const Theme> theme = default_theme();
        return theme;
    }
    // Every built-in theme by its id, the packages in assets/themes among
    // them (built_in_themes).
    std::shared_ptr<const Theme> theme = built_in_theme(name);
    return theme;
}

} // namespace

namespace {

// A configure's device scale (1 when it names none that is usable) and
// its logical extent (at least one unit each way).
double configured_scale(const HostedConfigureRecord& request) noexcept {
    const double scale = std::isfinite(request.scale) && request.scale > 0.0 ? request.scale : 1.0;
    return scale;
}

Size configured_extent(const HostedConfigureRecord& request) noexcept {
    const double scale = configured_scale(request);
    const Size extent{std::max(1.0, static_cast<double>(request.width) / scale),
                      std::max(1.0, static_cast<double>(request.height) / scale)};
    return extent;
}

} // namespace

class HostedSurfaceHost final : public surface_detail::SurfaceHost {
public:
    explicit HostedSurfaceHost(std::unique_ptr<HostedClient> client) noexcept : client_(std::move(client)) {
        // The manager's thread answers the frame's pings (host_work), so a
        // hung document goes stale though its pump still runs.
        (*client_).set_answers_pings(false);
    }
    HostedSurfaceHost(const HostedSurfaceHost&) = delete;
    HostedSurfaceHost& operator=(const HostedSurfaceHost&) = delete;
    HostedSurfaceHost(HostedSurfaceHost&&) = delete;
    HostedSurfaceHost& operator=(HostedSurfaceHost&&) = delete;
    ~HostedSurfaceHost() override {
        // The pump first: it is the only thread that starts the automation
        // thread (queue_automation), so once it is joined none can start,
        // and its join orders automation_started_ for the read below
        // (audit R-025).
        stop_pump();
        stop_automation();
    }

    // ---- SurfaceHost -----------------------------------------------------
    [[nodiscard]] HostCapabilities capabilities() const override;
    [[nodiscard]] bool draws_cursor() const noexcept override { return true; }
    [[nodiscard]] std::string_view monitor_id() const noexcept override { return "hosted"; }
    [[nodiscard]] std::filesystem::path fonts_directory() const override;
    [[nodiscard]] gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept override;
    surface_detail::SurfaceHostStart start() override;
    [[nodiscard]] surface_detail::SurfaceInputQueue& input() noexcept override { return queue_; }
    surface_detail::SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) override;
    surface_detail::SurfacePresentResult present(std::span<const surface_detail::SurfaceDeviceRect> damage) override;
    void want_frames(bool wanted) override;
    void set_title(std::string_view title) override;
    void set_cursor(CursorKind cursor) override;
    void pointer_capture(bool captured) override;
    void write_clipboard(std::string_view text) override;
    void place_text_input(Rect caret, bool editing) override;
    void toggle_full_screen() override;
    HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) override;
    [[nodiscard]] bool layered() const noexcept override { return true; }
    void present_layers(std::span<const surface_detail::SurfaceHostLayer> layers) override;
    void key_unhandled(const surface_detail::SurfaceInputRecord& record) override;
    void close_answered(std::uint64_t query, bool allowed) override;
    void host_work() override;

    // The pump thread's body (hosted_pump_main).
    void pump_loop(const stxlib::StopSignal& stop);
    // The automation thread's body (hosted_automation_main): the frame's
    // routed calls, one at a time, in their order.
    void automation_loop(const stxlib::StopSignal& stop);
    // Whether the automation thread has a call to run, or must stop
    // (`context` an AutomationWait).
    static bool automation_wake(const void* context) noexcept;

private:
    // Manager's thread: what present_layers reads of each window beyond its
    // pixels (its semantic tree, the main menu, the published state).
    void read_layer_state(std::span<const surface_detail::SurfaceHostLayer> layers);
    void queue_state();
    void run_semantic_action(const HostedSemanticActionRecord& action);
    void run_menu_command(std::string_view id);
    // Pump thread: an answer to a dialog the frame showed.
    void take_answer(const HostedAnswerRecord& answer);
    void start_pump();
    void stop_pump() noexcept;
    // Pump thread: a routed call queued for the automation thread, which
    // starts at the first.
    void queue_automation(HostedAutomationCallRecord call);
    void stop_automation() noexcept;
    // Pump thread: one message of the frame, as the manager's input.
    void take_input(HostedClientInput& input);
    void take_pointer(const HostedClientInput& input);
    // Pump thread: a configure with a new size or scale since the last one
    // applied becomes the manager's resize record, so the document lays
    // out again once per change (the frame's resize), never per message.
    void apply_configure();
    // Pump thread: sends what the outbox holds.
    void flush_outbox();
    void send_frame(const PendingFrame& frame);
    void post_close() noexcept;

    std::unique_ptr<HostedClient> client_;
    surface_detail::SurfaceInputQueue queue_{};
    // The configure the manager runs at: start's, then apply_configure's
    // (the pump thread's after start).
    HostedConfigureRecord applied_{};
    stxlib::Thread pump_{};
    // The routed calls' thread: it blocks while a call runs on the UI
    // thread, which neither the pump nor the UI thread may.
    stxlib::Thread automation_{};
    bool automation_started_{};
    stxlib::ConditionVariable calls_changed_{};
    bool pump_started_{};
    // The frame went away without asking the program to stop (the pump's
    // thread sets it, host_work reads it).
    std::atomic<bool> frame_lost_{false};

    // Guards everything below.
    mutable stxlib::Mutex mutex_{};
    stx::Vector<LayerEntry> layers_{};
    std::uint32_t next_layer_{1U};
    Outbox outbox_{};
    bool frames_wanted_{};
    // The frame pinged and the manager's thread has not answered yet:
    // the next host_work marks the outbox's pong. Liveness is the frame's
    // question; the document never asks itself on a timer.
    bool pinged_{};
    // The frame's environment, newest first applied at the next host_work.
    stxlib::Optional<HostedEnvironmentRecord> environment_{};
    std::string applied_theme_{};
    // The document layer has the frame's keyboard focus.
    bool focused_{};
    // The frame's semantic actions and menu commands for the manager's
    // thread, run at its next host_work.
    stx::Vector<HostedSemanticActionRecord> actions_{};
    // The dialogs the frame shows for the program.
    stx::Vector<DialogTicket> dialogs_{};
    std::uint64_t next_request_{1U};
    // The frame's routed calls not yet run (calls_changed_ tells of one).
    stx::Vector<HostedAutomationCallRecord> calls_{};
    bool automation_stopping_{};

    // The manager's thread only.
    std::vector<UiLayer> ui_layers_{};
    HostedPublishedRecord published_{};
    bool published_sent_{};
    std::uint64_t published_generation_{~std::uint64_t{0}};
    stxlib::Optional<HostedMenuRecord> menu_sent_{};
};

namespace {

void hosted_pump_main(const stxlib::StopSignal& stop, void* context) noexcept {
    HostedSurfaceHost& host = *static_cast<HostedSurfaceHost*>(context);
    // The thread's edge (STXC-EXC): a failure here ends the program's run,
    // never the frame; the frame sees the process end as `failed`.
    // The process ends at once (the fail-fast rule): its windows cannot go
    // on without their channel.
    try {
        host.pump_loop(stop);
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("hosted.pump", error.what());
    }
}

void hosted_automation_main(const stxlib::StopSignal& stop, void* context) noexcept {
    HostedSurfaceHost& host = *static_cast<HostedSurfaceHost*>(context);
    // The thread's edge (STXC-EXC), as the pump's.
    try {
        host.automation_loop(stop);
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("hosted.automation", error.what());
    }
}

} // namespace

HostCapabilities HostedSurfaceHost::capabilities() const {
    // The keys and the locale are the platform's (the frame's keyboard is
    // this machine's); the rest is what a layered host offers today.
    const HostCapabilities platform = Application::capabilities();
    HostCapabilities offered{HostCapabilities::current_protocol_version, "hosted",
                             HostCapability::lifecycle | HostCapability::scale_notifications |
                                 HostCapability::scheduled_wake | HostCapability::pointer_input |
                                 HostCapability::keyboard_input | HostCapability::text_composition |
                                 HostCapability::runtime_windows | HostCapability::window_frames |
                                 HostCapability::transparent_windows | HostCapability::transient_surfaces,
                             platform.key_map};
    if (platform.supports(HostCapability::locale)) {
        offered.locale = platform.locale;
        offered.available = offered.available | HostCapability::locale;
    }
    return offered;
}

std::filesystem::path HostedSurfaceHost::fonts_directory() const {
    const gui_forms::detail::BundledFontLocation location = offscreen_bundled_font_location();
    return location.directory;
}

gui_forms::detail::SealedPageFunctions HostedSurfaceHost::sealed_pages() const noexcept {
#if defined(_WIN32)
    const gui_forms::detail::SealedPageFunctions pages = windows_sealed_pages();
#else
    const gui_forms::detail::SealedPageFunctions pages = posix_sealed_pages();
#endif
    return pages;
}

surface_detail::SurfaceHostStart HostedSurfaceHost::start() {
    // The frame configures the document right after the hello; the first
    // layout waits for that size, so the first frame is painted at it
    // (paint first, then display). A frame's environment (the document's
    // name, theme and recovery path) is its greeting, ahead of the size on
    // the channel (HostedContentOptions::greeting), so it is taken here
    // before the first window, without a wait of its own.
    HostedClient& client = *client_;
    while (client.request().width == 0U && client.pump(idle_wait)) {
        std::vector<HostedClientInput> early{};
        client.take_input(early);
        for (HostedClientInput& input : early) {
            take_input(input);
        }
    }
    // What came with the size (the greeting, when connect read both).
    std::vector<HostedClientInput> arrived{};
    client.take_input(arrived);
    for (HostedClientInput& input : arrived) {
        take_input(input);
    }
    const HostedConfigureRecord request = client.request();
    applied_ = request;
    surface_detail::SurfaceHostStart started{};
    started.scale = configured_scale(request);
    started.extent = configured_extent(request);
    if (!client.connected() || client.stop_requested()) {
        post_close();
    }
    start_pump();
    return started;
}

surface_detail::SurfaceView HostedSurfaceHost::acquire_surface(std::uint32_t width, std::uint32_t height) {
    // Never called in the layered mode (SurfaceHost::layered).
    static_cast<void>(width);
    static_cast<void>(height);
    return surface_detail::SurfaceView{};
}

surface_detail::SurfacePresentResult HostedSurfaceHost::present(
    std::span<const surface_detail::SurfaceDeviceRect> damage) {
    static_cast<void>(damage);
    return surface_detail::SurfacePresentResult::failed;
}

void HostedSurfaceHost::want_frames(bool wanted) {
    {
        const stxlib::ScopedLock lock(mutex_);
        frames_wanted_ = wanted;
    }
    (*client_).wake();
}

// The title travels with the document layer (its record's title); the
// cursor and the caret are published state, sent with the next turn's
// layers; the clipboard and the dialogs are requests.
void HostedSurfaceHost::set_title(std::string_view title) { static_cast<void>(title); }

void HostedSurfaceHost::set_cursor(CursorKind cursor) {
    published_.cursor = static_cast<std::uint32_t>(cursor);
    queue_state();
}

void HostedSurfaceHost::pointer_capture(bool captured) {
    // The frame keeps a press on the layer it began on (the sub-surface
    // input rule), so capture is already the frame's.
    static_cast<void>(captured);
}

void HostedSurfaceHost::write_clipboard(std::string_view text) {
    HostedRequestRecord request{};
    request.kind = HostedRequestKind::clipboard_write;
    request.text = bounded_utf8(text, maximum_hosted_request_text_bytes);
    {
        const stxlib::ScopedLock lock(mutex_);
        for (const LayerEntry& entry : layers_.view()) {
            if (entry.document) {
                request.layer = entry.layer;
            }
        }
        // Before the document layer is shown there is nothing to own it.
        if (request.layer == 0U) {
            return;
        }
        request.request = next_request_;
        ++next_request_;
        outbox_.requests.append_or_throw(std::move(request));
    }
    (*client_).wake();
}

void HostedSurfaceHost::place_text_input(Rect caret, bool editing) {
    // In the document layer's units: the manager's are the desk's, whose
    // origin is the document layer's.
    Point origin{};
    {
        const stxlib::ScopedLock lock(mutex_);
        for (const LayerEntry& entry : layers_.view()) {
            if (entry.document) {
                origin = Point{entry.content.x, entry.content.y};
            }
        }
    }
    published_.caret_x = caret.x - origin.x;
    published_.caret_y = caret.y - origin.y;
    published_.caret_width = std::max(0.0, caret.width);
    published_.caret_height = std::max(0.0, caret.height);
    published_.editing = editing;
    queue_state();
}

void HostedSurfaceHost::queue_state() {
    published_.unsaved = hosted_document_unsaved();
    published_generation_ = gui_forms::detail::hosted_document_state_generation();
    published_sent_ = true;
    {
        const stxlib::ScopedLock lock(mutex_);
        outbox_.state = stxlib::Optional<HostedPublishedRecord>::of(HostedPublishedRecord(published_));
    }
    (*client_).wake();
}

void HostedSurfaceHost::toggle_full_screen() {}

HostServiceStatus HostedSurfaceHost::start_dialog(const HostDialogRequest& request, std::uint64_t ticket) {
    HostedRequestRecord record{};
    bool color = false;
    if (const HostOpenFileDialogRequest* const open = std::get_if<HostOpenFileDialogRequest>(&request.payload)) {
        record.kind = HostedRequestKind::open_file;
        record.title = (*open).title;
        record.text = (*open).initial_directory;
        record.name = (*open).suggested_name;
        record.value = (*open).allow_multiple ? 1U : 0U;
        record.filters = filter_lines((*open).filters);
    } else if (const HostSaveFileDialogRequest* const save = std::get_if<HostSaveFileDialogRequest>(&request.payload)) {
        record.kind = HostedRequestKind::save_file;
        record.title = (*save).title;
        record.text = (*save).initial_directory;
        record.name = (*save).suggested_name;
        record.filters = filter_lines((*save).filters);
    } else if (const HostFolderDialogRequest* const folder = std::get_if<HostFolderDialogRequest>(&request.payload)) {
        record.kind = HostedRequestKind::folder;
        record.title = (*folder).title;
        record.text = (*folder).initial_directory;
    } else if (const HostColorDialogRequest* const chooser = std::get_if<HostColorDialogRequest>(&request.payload)) {
        record.kind = HostedRequestKind::color;
        record.title = (*chooser).title;
        record.value = (*chooser).initial_rgba;
        color = true;
    } else {
        // Message boxes are drawn by the manager (a dialog layer).
        return {HostServiceError::unsupported};
    }
    record.title = bounded_utf8(record.title, maximum_hosted_request_line_bytes);
    record.text = bounded_utf8(record.text, maximum_hosted_request_line_bytes);
    record.name = bounded_utf8(record.name, maximum_hosted_request_line_bytes);
    {
        const stxlib::ScopedLock lock(mutex_);
        // The owner's layer, else the document's.
        for (const LayerEntry& entry : layers_.view()) {
            if ((entry.document && record.layer == 0U) ||
                (!request.owner_id.empty() && entry.stable_id == request.owner_id)) {
                record.layer = entry.layer;
            }
        }
        if (record.layer == 0U) {
            return {HostServiceError::unsupported};
        }
        record.request = next_request_;
        ++next_request_;
        dialogs_.append_or_throw(DialogTicket{record.request, ticket, color});
        outbox_.requests.append_or_throw(std::move(record));
    }
    (*client_).wake();
    return {};
}

void HostedSurfaceHost::take_answer(const HostedAnswerRecord& answer) {
    DialogTicket found{};
    {
        const stxlib::ScopedLock lock(mutex_);
        stx::Vector<DialogTicket> kept{};
        for (const DialogTicket& dialog : dialogs_.view()) {
            if (dialog.request == answer.request) {
                found = dialog;
            } else {
                kept.append_or_throw(DialogTicket(dialog));
            }
        }
        dialogs_ = std::move(kept);
    }
    // An answer to no dialog of ours (the frame's mistake) changes nothing.
    if (found.request == 0U) {
        return;
    }
    surface_detail::SurfaceInputRecord record{};
    record.kind = surface_detail::SurfaceInputKind::dialog;
    record.request = found.ticket;
    switch (answer.outcome) {
    case HostedAnswerOutcome::accepted:
        record.outcome = surface_detail::SurfaceDialogOutcome::accepted;
        break;
    case HostedAnswerOutcome::failed:
        record.outcome = surface_detail::SurfaceDialogOutcome::failed;
        break;
    case HostedAnswerOutcome::cancelled:
    case HostedAnswerOutcome::revoked:
        // A revoked request is cancelled for the program: its dialog call
        // returns as if the user had closed the dialog.
        record.outcome = surface_detail::SurfaceDialogOutcome::cancelled;
        break;
    }
    if (found.color) {
        record.text = color_text(answer.value);
    }
    record.paths = answer.paths;
    static_cast<void>(queue_.post(std::move(record)));
}

void HostedSurfaceHost::present_layers(std::span<const surface_detail::SurfaceHostLayer> layers) {
    // The document layer's origin is every layer's origin on the wire.
    Point origin{};
    for (const surface_detail::SurfaceHostLayer& layer : layers) {
        if (layer.role == surface_detail::SurfaceHostLayerRole::primary) {
            origin = Point{layer.content.x, layer.content.y};
        }
    }
    {
        const stxlib::ScopedLock lock(mutex_);
        stx::Vector<LayerEntry> kept{};
        // Layers shown now, in the manager's back-to-front order.
        for (const surface_detail::SurfaceHostLayer& layer : layers) {
            LayerEntry entry{};
            bool known = false;
            for (LayerEntry& existing : layers_.mutable_view()) {
                if (existing.window == layer.window) {
                    entry = std::move(existing);
                    existing.window = HostWindowId{};
                    known = true;
                }
            }
            if (!known) {
                entry.window = layer.window;
                entry.layer = next_layer_;
                ++next_layer_;
            }
            entry.document = layer.role == surface_detail::SurfaceHostLayerRole::primary;
            entry.content = layer.content;
            entry.scale = layer.scale;
            entry.stable_id = std::string(layer.stable_id);
            HostedLayerRecord record{};
            record.layer = entry.layer;
            record.kind = layer_kind(layer);
            record.modality = record.kind == HostedLayerKind::dialog ? HostedLayerModality::document
                                                                    : HostedLayerModality::none;
            record.x = entry.document ? 0.0 : layer.content.x - origin.x;
            record.y = entry.document ? 0.0 : layer.content.y - origin.y;
            record.width = layer.content.width;
            record.height = layer.content.height;
            record.scale = layer.scale;
            record.title = bounded_utf8(layer.title, maximum_hosted_layer_title_bytes);
            // The owner's layer id; the owner is shown before what it owns.
            for (const LayerEntry& shown : kept.view()) {
                if (layer.owner.valid() && shown.window == layer.owner) {
                    record.owner = shown.layer;
                }
            }
            if (!known || !same_layer_record(entry.sent, record)) {
                entry.sent = record;
                outbox_.layers.append_or_throw(HostedLayerRecord(record));
            }
            if (layer.repainted || !known) {
                const std::uint64_t row = static_cast<std::uint64_t>(layer.width) * 4U;
                const std::uint64_t bytes = row * layer.height;
                PendingFrame frame{};
                frame.layer = entry.layer;
                frame.document = entry.document;
                frame.width = layer.width;
                frame.height = layer.height;
                frame.opaque = !layer.blended;
                if (layer.pixels != nullptr && bytes > 0U && bytes <= (*client_).slot_bytes()) {
                    frame.pixels.resize(static_cast<std::size_t>(bytes));
                    for (std::uint32_t line = 0U; line < layer.height; ++line) {
                        // index: line < height and frame.pixels holds row * height bytes.
                        std::memcpy(frame.pixels.data() + static_cast<std::size_t>(row * line),
                                    layer.pixels + static_cast<std::size_t>(line) * layer.row_bytes,
                                    static_cast<std::size_t>(row));
                    }
                    // A newer frame of the layer replaces one not yet sent.
                    stx::Vector<PendingFrame> frames{};
                    for (PendingFrame& waiting : outbox_.frames.mutable_view()) {
                        if (waiting.layer != frame.layer) {
                            frames.append_or_throw(std::move(waiting));
                        }
                    }
                    frames.append_or_throw(std::move(frame));
                    outbox_.frames = std::move(frames);
                }
            }
            kept.append_or_throw(std::move(entry));
        }
        // Layers no longer shown are closed.
        for (const LayerEntry& gone : layers_.view()) {
            if (gone.window.valid()) {
                outbox_.closed.append_or_throw(gone.layer);
            }
        }
        layers_ = std::move(kept);
    }
    read_layer_state(layers);
    (*client_).wake();
}

void HostedSurfaceHost::read_layer_state(std::span<const surface_detail::SurfaceHostLayer> layers) {
    ui_layers_.clear();
    stx::Vector<PendingSemantics> trees{};
    stxlib::Optional<HostedMenuRecord> menu{};
    {
        const stxlib::ScopedLock lock(mutex_);
        for (const surface_detail::SurfaceHostLayer& layer : layers) {
            for (const LayerEntry& entry : layers_.view()) {
                if (entry.window == layer.window && layer.model != nullptr) {
                    ui_layers_.push_back(UiLayer{entry.layer, layer.model, entry.document});
                }
            }
        }
    }
    // Read outside the lock: a snapshot walks the window's tree.
    for (const UiLayer& shown : ui_layers_) {
        Window& window = *shown.model;
        const std::uint64_t generation = window.semantic_generation();
        const std::uint64_t sequence = window.layout_pass_sequence();
        bool changed = false;
        {
            const stxlib::ScopedLock lock(mutex_);
            for (LayerEntry& entry : layers_.mutable_view()) {
                if (entry.layer == shown.layer &&
                    (entry.semantic_generation != generation || entry.layout_sequence != sequence)) {
                    entry.semantic_generation = generation;
                    entry.layout_sequence = sequence;
                    changed = true;
                }
            }
        }
        if (changed) {
            std::shared_ptr<SemanticSnapshot> snapshot =
                gui_forms::detail::make_library_shared<SemanticSnapshot>(window.semantic_snapshot());
            trees.append_or_throw(PendingSemantics{shown.layer, std::move(snapshot)});
        }
        if (shown.document) {
            const std::shared_ptr<MenuStrip> strip = std::dynamic_pointer_cast<MenuStrip>(window.main_menu_strip());
            if (strip) {
                HostedMenuRecord record = menu_record(*strip);
                if (menu_sent_.absent() || !same_menu(*menu_sent_.value(), record)) {
                    menu_sent_ = stxlib::Optional<HostedMenuRecord>::of(HostedMenuRecord(record));
                    menu = stxlib::Optional<HostedMenuRecord>::of(std::move(record));
                }
            }
        }
    }
    {
        const stxlib::ScopedLock lock(mutex_);
        for (PendingSemantics& tree : trees.mutable_view()) {
            // The newest tree of a layer replaces one not yet sent.
            stx::Vector<PendingSemantics> waiting{};
            for (PendingSemantics& queued : outbox_.semantics.mutable_view()) {
                if (queued.layer != tree.layer) {
                    waiting.append_or_throw(std::move(queued));
                }
            }
            waiting.append_or_throw(std::move(tree));
            outbox_.semantics = std::move(waiting);
        }
        if (menu.present()) {
            outbox_.menu = std::move(menu);
        }
    }
    // The unsaved mark changed since it was last sent.
    if (!published_sent_ || published_generation_ != gui_forms::detail::hosted_document_state_generation()) {
        queue_state();
    }
    // A settle: the recovery copy, when one is due.
    gui_forms::detail::settle_hosted_recovery(false);
}

void HostedSurfaceHost::run_semantic_action(const HostedSemanticActionRecord& action) {
    if (action.layer == 0U) {
        run_menu_command(action.virtual_child);
        return;
    }
    for (const UiLayer& shown : ui_layers_) {
        if (shown.layer == action.layer) {
            // A node gone since the frame saw it is refused by the window
            // (runtime identities are never reused): nothing happens.
            static_cast<void>((*shown.model).perform_semantic_action(RuntimeId{action.control}, action.virtual_child,
                                                                     action.action, action.value));
            return;
        }
    }
}

void HostedSurfaceHost::run_menu_command(std::string_view id) {
    for (const UiLayer& shown : ui_layers_) {
        if (!shown.document) {
            continue;
        }
        Window& window = *shown.model;
        const std::shared_ptr<MenuStrip> strip = std::dynamic_pointer_cast<MenuStrip>(window.main_menu_strip());
        if (!strip) {
            return;
        }
        std::string top_level{};
        const MenuItemSpec* const item = find_menu_item(*strip, id, top_level);
        if (item == nullptr) {
            return;
        }
        if ((*item).command) {
            static_cast<void>((*(*item).command).execute_routed(window, "frame"));
            return;
        }
        // An item without a command is the application's, through the
        // strip's item_invoked, as a click on it would raise.
        MenuStripInvocation invocation{};
        invocation.menu_strip_id = std::string((*strip).stable_id().value());
        invocation.top_level_id = top_level;
        invocation.item.menu_id = top_level;
        invocation.item.item_id = std::string(id);
        invocation.item.source_id = "frame";
        gui_forms::detail::call_out_last((*strip).item_invoked(), invocation);
        return;
    }
}

void HostedSurfaceHost::key_unhandled(const surface_detail::SurfaceInputRecord& record) {
    ReturnedKey returned{};
    returned.sequence = record.sequence;
    returned.key.action = static_cast<std::uint32_t>(record.down ? KeyAction::down : KeyAction::up);
    returned.key.physical_key = record.physical_key;
    returned.key.modifiers = static_cast<std::uint32_t>(record.modifiers);
    returned.key.repeat = record.repeat;
    {
        const stxlib::ScopedLock lock(mutex_);
        outbox_.keys.append_or_throw(ReturnedKey(returned));
    }
    (*client_).wake();
}

void HostedSurfaceHost::close_answered(std::uint64_t query, bool allowed) {
    CloseAnswer answer{};
    answer.query = query;
    answer.allowed = allowed;
    {
        const stxlib::ScopedLock lock(mutex_);
        outbox_.answers.append_or_throw(CloseAnswer(answer));
    }
    (*client_).wake();
}

void HostedSurfaceHost::host_work() {
    if (frame_lost_.load(std::memory_order_acquire)) {
        gui_forms::detail::settle_hosted_recovery(true);
    }
    stxlib::Optional<HostedEnvironmentRecord> environment{};
    stx::Vector<HostedSemanticActionRecord> actions{};
    {
        const stxlib::ScopedLock lock(mutex_);
        // The manager's thread is here, so the document responds; a ping
        // waiting for it is answered at the next flush.
        if (pinged_) {
            pinged_ = false;
            outbox_.pong = true;
        }
        environment = std::move(environment_);
        environment_ = stxlib::Optional<HostedEnvironmentRecord>::none();
        actions = std::move(actions_);
        actions_ = stx::Vector<HostedSemanticActionRecord>{};
    }
    (*client_).wake();
    for (const HostedSemanticActionRecord& action : actions.view()) {
        run_semantic_action(action);
    }
    if (environment.absent()) {
        return;
    }
    const HostedEnvironmentRecord& record = *environment.value();
    gui_forms::detail::note_hosted_document(record.document, record.recovery_path);
    Application* const application = Application::current();
    if (application == nullptr || record.theme.empty() || record.theme == applied_theme_) {
        return;
    }
    // A theme the program's GUI.Forms does not know leaves its theme as it
    // is (the frame and the program are one release, so it is rare).
    std::shared_ptr<const Theme> theme = theme_named(record.theme);
    if (!theme) {
        return;
    }
    // The frame's input's edge: a refusal keeps the program's theme.
    try {
        (*application).set_theme(std::move(theme));
        applied_theme_ = record.theme;
    } catch (const std::invalid_argument&) {
        return;
    }
}

void HostedSurfaceHost::start_pump() {
    if (pump_started_) {
        return;
    }
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&hosted_pump_main, this);
    if (started.failed()) {
        throw std::runtime_error("the hosted program could not start its channel's thread");
    }
    pump_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    pump_started_ = true;
}

void HostedSurfaceHost::queue_automation(HostedAutomationCallRecord call) {
    {
        const stxlib::ScopedLock lock(mutex_);
        calls_.append_or_throw(std::move(call));
    }
    calls_changed_.notify_all();
    if (automation_started_) {
        return;
    }
    stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&hosted_automation_main, this);
    if (started.failed()) {
        throw std::runtime_error("the hosted program could not start its automation thread");
    }
    automation_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
    automation_started_ = true;
}

namespace {

// What the automation thread waits on.
struct AutomationWait final {
    const HostedSurfaceHost* host{};
};

} // namespace

bool HostedSurfaceHost::automation_wake(const void* context) noexcept {
    const HostedSurfaceHost& host = *(*static_cast<const AutomationWait*>(context)).host;
    const bool wake = host.automation_stopping_ || !host.calls_.empty();
    return wake;
}

void HostedSurfaceHost::automation_loop(const stxlib::StopSignal& stop) {
    const AutomationWait wait{this};
    while (!stop.requested()) {
        HostedAutomationCallRecord call{};
        {
            stxlib::ScopedLock lock(mutex_);
            calls_changed_.wait(lock, &HostedSurfaceHost::automation_wake, &wait);
            if (automation_stopping_) {
                return;
            }
            stx::Vector<HostedAutomationCallRecord> rest{};
            bool first = true;
            for (HostedAutomationCallRecord& queued : calls_.mutable_view()) {
                if (first) {
                    call = std::move(queued);
                    first = false;
                } else {
                    rest.append_or_throw(std::move(queued));
                }
            }
            calls_ = std::move(rest);
        }
        HostedAutomationReplyRecord reply{};
        gui_forms::detail::run_hosted_automation(call, reply);
        {
            const stxlib::ScopedLock lock(mutex_);
            outbox_.replies.append_or_throw(std::move(reply));
        }
        (*client_).wake();
    }
}

void HostedSurfaceHost::stop_automation() noexcept {
    if (!automation_started_) {
        return;
    }
    {
        const stxlib::ScopedLock lock(mutex_);
        automation_stopping_ = true;
    }
    calls_changed_.notify_all();
    automation_.request_stop();
    // A call running finishes first: its window is gone by now, so its
    // steps answer window_gone at once (AutomationRun::drive).
    // stxc-wait: join stopped above: automation_stopping_ under the mutex, calls_changed_ notified, request_stop
    static_cast<void>(automation_.join());
    automation_started_ = false;
}

void HostedSurfaceHost::stop_pump() noexcept {
    if (!pump_started_) {
        return;
    }
    pump_.request_stop();
    (*client_).wake();
    // stxc-wait: join stopped above: request_stop, and the client's wake ends the pump's wait for the program
    static_cast<void>(pump_.join());
    pump_started_ = false;
}

void HostedSurfaceHost::post_close() noexcept {
    surface_detail::SurfaceInputRecord record{};
    record.kind = surface_detail::SurfaceInputKind::close;
    // The queue's append may allocate: behind the fail-fast gate, as a
    // noexcept caller has nowhere to send bad_alloc.
    static_cast<void>(gui_forms::detail::call_failing_fast("hosted.post_close", &surface_detail::SurfaceInputQueue::post,
                                                           queue_, record));
}

void HostedSurfaceHost::pump_loop(const stxlib::StopSignal& stop) {
    HostedClient& client = *client_;
    std::vector<HostedClientInput> inputs{};
    std::chrono::steady_clock::time_point next_frame = std::chrono::steady_clock::now() + frame_interval;
    for (;;) {
        bool frames = false;
        {
            const stxlib::ScopedLock lock(mutex_);
            frames = frames_wanted_;
        }
        // Until the next display frame while frames are wanted, rounded up
        // so the wait never ends early; otherwise until the frame speaks.
        // An idle document has no timer: it wakes for the frame's
        // messages (a ping among them) alone.
        std::chrono::milliseconds wait = idle_wait;
        if (frames) {
            const std::chrono::steady_clock::duration left = next_frame - std::chrono::steady_clock::now();
            wait = std::max(std::chrono::milliseconds(0), std::chrono::ceil<std::chrono::milliseconds>(left));
        }
        const bool running = client.pump(wait);
        inputs.clear();
        client.take_input(inputs);
        for (HostedClientInput& input : inputs) {
            take_input(input);
        }
        apply_configure();
        if (frames && std::chrono::steady_clock::now() >= next_frame) {
            surface_detail::SurfaceInputRecord tick{};
            tick.kind = surface_detail::SurfaceInputKind::frame;
            static_cast<void>(queue_.post(std::move(tick)));
            next_frame = std::chrono::steady_clock::now() + frame_interval;
        }
        if (stop.requested()) {
            // The run ended (its last window closed): what the UI thread
            // queued before it, the answer to the close query that closed
            // the window among it, still goes to the frame, which waits for
            // that answer; the program exits once the pump has returned.
            flush_outbox();
            return;
        }
        if (!running) {
            // The frame asked the program to stop, or went away: every
            // window closes and the run ends. A frame that went away gets
            // the last recovery copy first (host_work runs before the
            // close, in queue order).
            if (!client.stop_requested()) {
                frame_lost_.store(true, std::memory_order_release);
                surface_detail::SurfaceInputRecord work{};
                work.kind = surface_detail::SurfaceInputKind::host_work;
                static_cast<void>(queue_.post(std::move(work)));
            }
            post_close();
            return;
        }
        flush_outbox();
    }
}

void HostedSurfaceHost::apply_configure() {
    // HostedClient::pump keeps only the newest configure (request()), so
    // configures that came together are one resize.
    const HostedConfigureRecord request = (*client_).request();
    if (request.width == 0U || request.height == 0U) {
        return;
    }
    if (request.width == applied_.width && request.height == applied_.height && request.scale == applied_.scale) {
        return;
    }
    applied_ = request;
    surface_detail::SurfaceInputRecord record{};
    record.kind = surface_detail::SurfaceInputKind::resize;
    record.scale = configured_scale(request);
    record.extent = configured_extent(request);
    static_cast<void>(queue_.post(std::move(record)));
}

void HostedSurfaceHost::take_input(HostedClientInput& input) {
    surface_detail::SurfaceInputRecord record{};
    switch (input.kind) {
    case HostedMessageKind::configure:
        // Never queued as input: the client keeps the newest configure
        // (request()), which apply_configure turns into a resize.
        break;
    case HostedMessageKind::layer_key: {
        record.kind = surface_detail::SurfaceInputKind::key;
        record.down = input.key.action == static_cast<std::uint32_t>(KeyAction::down);
        record.repeat = input.key.repeat;
        record.physical_key = input.key.physical_key;
        record.modifiers = static_cast<Modifier>(input.key.modifiers & 0xFFU);
        record.sequence = input.sequence;
        // A key the queue cannot take goes back to the frame at once, never
        // lost: the frame resumes it as unhandled.
        if (!queue_.post(record)) {
            key_unhandled(record);
        }
        return;
    }
    case HostedMessageKind::layer_text:
        record.kind = input.composing ? surface_detail::SurfaceInputKind::composition
                                      : surface_detail::SurfaceInputKind::text;
        record.text = std::move(input.text);
        static_cast<void>(queue_.post(std::move(record)));
        return;
    case HostedMessageKind::layer_pointer:
        take_pointer(input);
        return;
    case HostedMessageKind::layer_focus: {
        bool document = false;
        {
            const stxlib::ScopedLock lock(mutex_);
            for (const LayerEntry& entry : layers_.view()) {
                if (entry.layer == input.layer && entry.document) {
                    document = true;
                }
            }
            if (document) {
                focused_ = input.focused;
            }
        }
        if (document) {
            record.kind = surface_detail::SurfaceInputKind::focus;
            record.down = input.focused;
            static_cast<void>(queue_.post(std::move(record)));
        }
        return;
    }
    case HostedMessageKind::layer_dismiss: {
        std::uint64_t window = 0U;
        {
            const stxlib::ScopedLock lock(mutex_);
            for (const LayerEntry& entry : layers_.view()) {
                if (entry.layer == input.layer && !entry.document) {
                    window = entry.window.value;
                }
            }
        }
        if (window != 0U) {
            record.kind = surface_detail::SurfaceInputKind::dismiss;
            record.window = window;
            static_cast<void>(queue_.post(std::move(record)));
        }
        return;
    }
    case HostedMessageKind::environment: {
        // Noted at once too, so a program's first window finds its name and
        // recovery path (read_hosted_recovery) before the next host_work.
        gui_forms::detail::note_hosted_document(input.environment.document, input.environment.recovery_path);
        {
            const stxlib::ScopedLock lock(mutex_);
            environment_ = stxlib::Optional<HostedEnvironmentRecord>::of(std::move(input.environment));
        }
        record.kind = surface_detail::SurfaceInputKind::host_work;
        static_cast<void>(queue_.post(std::move(record)));
        return;
    }
    case HostedMessageKind::close_query:
        record.kind = surface_detail::SurfaceInputKind::close_query;
        record.sequence = input.query;
        static_cast<void>(queue_.post(std::move(record)));
        return;
    case HostedMessageKind::answer: {
        HostedAnswerRecord answer{};
        if (decode_hosted_answer(input.payload, answer)) {
            take_answer(answer);
        }
        return;
    }
    case HostedMessageKind::automation_call: {
        HostedAutomationCallRecord call{};
        if (decode_hosted_automation_call(input.payload, call)) {
            queue_automation(std::move(call));
        }
        return;
    }
    case HostedMessageKind::ping: {
        // Answered by the manager's thread, not here: a pump that runs
        // while the document's interface thread hangs must not say it
        // lives. host_work is a level record, so pings that come together
        // are one answer.
        {
            const stxlib::ScopedLock lock(mutex_);
            pinged_ = true;
        }
        record.kind = surface_detail::SurfaceInputKind::host_work;
        static_cast<void>(queue_.post(std::move(record)));
        return;
    }
    case HostedMessageKind::semantic_action: {
        HostedSemanticActionRecord action{};
        if (!decode_hosted_semantic_action(input.payload, action)) {
            return;
        }
        {
            const stxlib::ScopedLock lock(mutex_);
            actions_.append_or_throw(std::move(action));
        }
        record.kind = surface_detail::SurfaceInputKind::host_work;
        static_cast<void>(queue_.post(std::move(record)));
        return;
    }
    default:
        // The model calls are the router's (the automation run's hosted
        // door); physical content input (key, text, pointer, focus) is a
        // hosted content session's, never a program's, and is ignored.
        break;
    }
}

void HostedSurfaceHost::take_pointer(const HostedClientInput& input) {
    Rect content{};
    double scale = 1.0;
    bool found = false;
    {
        const stxlib::ScopedLock lock(mutex_);
        for (const LayerEntry& entry : layers_.view()) {
            if (entry.layer == input.layer) {
                content = entry.content;
                scale = entry.scale > 0.0 ? entry.scale : 1.0;
                found = true;
            }
        }
    }
    // A layer that closed while the event was on its way.
    if (!found) {
        return;
    }
    const HostedPointerRecord& pointer = input.pointer;
    surface_detail::SurfaceInputRecord record{};
    record.position = Point{content.x + pointer.x / scale, content.y + pointer.y / scale};
    record.modifiers = static_cast<Modifier>(pointer.modifiers & 0xFFU);
    record.time = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
    const PointerAction action = static_cast<PointerAction>(std::min<std::uint32_t>(pointer.action, 5U));
    switch (action) {
    case PointerAction::wheel:
        record.kind = surface_detail::SurfaceInputKind::wheel;
        record.wheel_delta = Point{pointer.wheel_x, pointer.wheel_y};
        record.wheel_unit = surface_detail::SurfaceWheelUnit::lines;
        break;
    case PointerAction::down:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = surface_detail::SurfacePointerAction::down;
        break;
    case PointerAction::up:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = surface_detail::SurfacePointerAction::up;
        break;
    case PointerAction::enter:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = surface_detail::SurfacePointerAction::enter;
        break;
    case PointerAction::leave:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = surface_detail::SurfacePointerAction::leave;
        break;
    case PointerAction::move:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = surface_detail::SurfacePointerAction::move;
        break;
    }
    record.button = static_cast<PointerButton>(std::min<std::uint32_t>(pointer.button, 7U));
    static_cast<void>(queue_.post(std::move(record)));
}

void HostedSurfaceHost::send_frame(const PendingFrame& frame) {
    HostedClient& client = *client_;
    // The parent releases a slot as soon as it has copied it out.
    const stxlib::Optional<std::uint32_t> slot = client.acquire_slot(std::chrono::seconds(5));
    if (slot.absent()) {
        return;
    }
    const std::uint32_t index = *slot.value();
    const std::span<std::byte> pixels = client.slot_pixels(index);
    if (pixels.size() < frame.pixels.size()) {
        return;
    }
    std::memcpy(pixels.data(), frame.pixels.data(), frame.pixels.size());
    HostedFrameRecord record{};
    record.slot = index;
    record.width = frame.width;
    record.height = frame.height;
    record.opaque = frame.opaque;
    record.row_bytes = static_cast<std::uint64_t>(frame.width) * 4U;
    if (frame.document) {
        static_cast<void>(client.publish(record));
    } else {
        static_cast<void>(client.publish_layer_frame(frame.layer, record));
    }
}

void HostedSurfaceHost::flush_outbox() {
    Outbox taken{};
    {
        const stxlib::ScopedLock lock(mutex_);
        taken = std::move(outbox_);
        outbox_ = Outbox{};
    }
    HostedClient& client = *client_;
    for (const HostedLayerRecord& record : taken.layers.view()) {
        static_cast<void>(client.publish_layer(record));
    }
    for (const PendingFrame& frame : taken.frames.view()) {
        bool closing = false;
        for (const std::uint32_t closed : taken.closed.view()) {
            closing = closing || closed == frame.layer;
        }
        if (!closing) {
            send_frame(frame);
        }
    }
    for (const PendingSemantics& tree : taken.semantics.view()) {
        bool closing = false;
        for (const std::uint32_t closed : taken.closed.view()) {
            closing = closing || closed == tree.layer;
        }
        if (closing) {
            continue;
        }
        // A tree over the wire's limits is not sent: the frame keeps the
        // last one (a program's edge, never the frame's failure).
        try {
            static_cast<void>(client.publish_semantic_tree(tree.layer, *tree.snapshot));
        } catch (const std::length_error&) {
            continue;
        } catch (const std::invalid_argument&) {
            continue;
        }
    }
    if (taken.menu.present()) {
        try {
            static_cast<void>(client.publish_menu(*taken.menu.value()));
        } catch (const std::length_error&) {
            // Likewise: the frame keeps the last menu (also for a menu the
            // wire refuses, such as two items with one id).
        } catch (const std::invalid_argument&) {
        }
    }
    if (taken.state.present()) {
        static_cast<void>(client.publish_state(*taken.state.value()));
    }
    for (const HostedAutomationReplyRecord& reply : taken.replies.view()) {
        try {
            static_cast<void>(client.publish_automation_reply(reply));
        } catch (const std::exception&) {
            // Over the wire's limits (a huge capture): the call fails, so the
            // frame's call ends instead of waiting for ever.
            HostedAutomationReplyRecord refused{};
            refused.call = reply.call;
            refused.error = static_cast<std::uint32_t>(automation::ModelToolError::internal);
            refused.message = "the document's reply was over the channel's limits";
            static_cast<void>(client.publish_automation_reply(refused));
        }
    }
    for (const HostedRequestRecord& request : taken.requests.view()) {
        bool closing = false;
        for (const std::uint32_t closed : taken.closed.view()) {
            closing = closing || closed == request.layer;
        }
        if (!closing) {
            static_cast<void>(client.publish_request(request));
        }
    }
    for (const std::uint32_t closed : taken.closed.view()) {
        static_cast<void>(client.close_layer(closed));
    }
    for (const ReturnedKey& key : taken.keys.view()) {
        static_cast<void>(client.return_key(key.sequence, key.key));
    }
    for (const CloseAnswer& answer : taken.answers.view()) {
        static_cast<void>(client.answer_close(answer.query, answer.allowed));
    }
    if (taken.pong) {
        static_cast<void>(client.pong());
    }
}

} // namespace hosted_detail

namespace {

bool read_hosted_program_request() noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    // A high-integrity build reads no environment variable
    // (cmake/HighIntegrity.cmake), so it is never a hosted program.
    return false;
#else
    // The names are views of string literals (hosted_protocol.hpp), so
    // their bytes end in the literal's terminator: no copy (which could
    // throw here) is needed to pass them to getenv.
    const char* const role = std::getenv(hosted_environment_role.data());
    const char* const channel = std::getenv(hosted_environment_channel.data());
    const bool requested = role != nullptr && channel != nullptr && std::string_view(role) == hosted_role_program_value;
    return requested;
#endif
}

} // namespace

bool hosted_program_requested() noexcept {
    static const bool requested = read_hosted_program_request();
    return requested;
}

std::int32_t run_hosted_application(std::vector<SurfaceApplicationWindow> windows,
                                    SurfaceApplicationOptions application) {
    std::unique_ptr<HostedClient> client = HostedClient::connect();
    if (!client || (*client).role() != HostedRole::program) {
        return 4;
    }
    hosted_detail::HostedSurfaceHost host(std::move(client));
    const std::int32_t code =
        surface_detail::run_surface_application(host, std::move(windows), std::move(application));
    return code;
}

} // namespace gui_forms::host

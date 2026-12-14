// The hosted program host (hosted_host.hpp): the window manager's layered
// mode over a HostedClient.
#include "hosted_host.hpp"

#include "../../core/collections/vector.hpp"
#include "../offscreen_font_lookup.hpp"
#include "../../render/skia/executor/sealed_pages.hpp"
#include "gui_forms/application.hpp"
#include "gui_forms/content/hosted/hosted_client.hpp"
#include "gui_forms/theme/familiar_themes/familiar_themes.hpp"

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

// What the manager handed the pump, in the order it is sent: layer records,
// then frames, then closed layers, then keys and answers.
struct Outbox final {
    stx::Vector<HostedLayerRecord> layers{};
    stx::Vector<PendingFrame> frames{};
    stx::Vector<std::uint32_t> closed{};
    stx::Vector<ReturnedKey> keys{};
    stx::Vector<CloseAnswer> answers{};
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
    const stxlib::Optional<FamiliarTheme> familiar = familiar_theme_named(name);
    if (familiar.absent()) {
        return nullptr;
    }
    std::shared_ptr<const Theme> theme = familiar_theme(*familiar.value());
    return theme;
}

} // namespace

class HostedSurfaceHost final : public surface_detail::SurfaceHost {
public:
    explicit HostedSurfaceHost(std::unique_ptr<HostedClient> client) noexcept : client_(std::move(client)) {}
    ~HostedSurfaceHost() override { stop_pump(); }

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

private:
    void start_pump();
    void stop_pump() noexcept;
    // Pump thread: one message of the frame, as the manager's input.
    void take_input(HostedClientInput& input);
    void take_pointer(const HostedClientInput& input);
    // Pump thread: sends what the outbox holds.
    void flush_outbox();
    void send_frame(const PendingFrame& frame);
    void post_close() noexcept;

    std::unique_ptr<HostedClient> client_;
    surface_detail::SurfaceInputQueue queue_{};
    stxlib::Thread pump_{};
    bool pump_started_{};

    // Guards everything below.
    mutable stxlib::Mutex mutex_{};
    stx::Vector<LayerEntry> layers_{};
    std::uint32_t next_layer_{1U};
    Outbox outbox_{};
    bool frames_wanted_{};
    // The frame's environment, newest first applied at the next host_work.
    stxlib::Optional<HostedEnvironmentRecord> environment_{};
    std::string applied_theme_{};
    // The document layer has the frame's keyboard focus.
    bool focused_{};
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
    } catch (const std::exception&) {
        std::_Exit(1);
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
    // (paint first, then display).
    HostedClient& client = *client_;
    while ((*client_).request().width == 0U && client.pump(idle_wait)) {
        std::vector<HostedClientInput> early{};
        client.take_input(early);
        for (HostedClientInput& input : early) {
            take_input(input);
        }
    }
    const HostedConfigureRecord request = client.request();
    surface_detail::SurfaceHostStart started{};
    const double scale = std::isfinite(request.scale) && request.scale > 0.0 ? request.scale : 1.0;
    started.scale = scale;
    started.extent = Size{std::max(1.0, static_cast<double>(request.width) / scale),
                          std::max(1.0, static_cast<double>(request.height) / scale)};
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

// The title, cursor, caret and clipboard are the frame's to show; they are
// published to it with the program's requests (hosted_program_requests).
void HostedSurfaceHost::set_title(std::string_view title) { static_cast<void>(title); }

void HostedSurfaceHost::set_cursor(CursorKind cursor) { static_cast<void>(cursor); }

void HostedSurfaceHost::pointer_capture(bool captured) {
    // The frame keeps a press on the layer it began on (the sub-surface
    // input rule), so capture is already the frame's.
    static_cast<void>(captured);
}

void HostedSurfaceHost::write_clipboard(std::string_view text) { static_cast<void>(text); }

void HostedSurfaceHost::place_text_input(Rect caret, bool editing) {
    static_cast<void>(caret);
    static_cast<void>(editing);
}

void HostedSurfaceHost::toggle_full_screen() {}

HostServiceStatus HostedSurfaceHost::start_dialog(const HostDialogRequest& request, std::uint64_t ticket) {
    static_cast<void>(request);
    static_cast<void>(ticket);
    return {HostServiceError::unsupported};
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
                outbox_.closed.append_or_throw(std::uint32_t(gone.layer));
            }
        }
        layers_ = std::move(kept);
    }
    (*client_).wake();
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
    stxlib::Optional<HostedEnvironmentRecord> environment{};
    {
        const stxlib::ScopedLock lock(mutex_);
        environment = std::move(environment_);
        environment_ = stxlib::Optional<HostedEnvironmentRecord>::none();
    }
    if (environment.absent()) {
        return;
    }
    const HostedEnvironmentRecord& record = *environment.value();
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

void HostedSurfaceHost::stop_pump() noexcept {
    if (!pump_started_) {
        return;
    }
    pump_.request_stop();
    (*client_).wake();
    static_cast<void>(pump_.join());
    pump_started_ = false;
}

void HostedSurfaceHost::post_close() noexcept {
    surface_detail::SurfaceInputRecord record{};
    record.kind = surface_detail::SurfaceInputKind::close;
    static_cast<void>(queue_.post(std::move(record)));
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
        std::chrono::milliseconds wait = idle_wait;
        if (frames) {
            const std::chrono::steady_clock::duration left = next_frame - std::chrono::steady_clock::now();
            wait = std::max(std::chrono::milliseconds(0),
                            std::chrono::duration_cast<std::chrono::milliseconds>(left));
        }
        const bool running = client.pump(wait);
        inputs.clear();
        client.take_input(inputs);
        for (HostedClientInput& input : inputs) {
            take_input(input);
        }
        if (frames && std::chrono::steady_clock::now() >= next_frame) {
            surface_detail::SurfaceInputRecord tick{};
            tick.kind = surface_detail::SurfaceInputKind::frame;
            static_cast<void>(queue_.post(std::move(tick)));
            next_frame = std::chrono::steady_clock::now() + frame_interval;
        }
        if (stop.requested()) {
            return;
        }
        if (!running) {
            // The frame asked the program to stop, or went away: every
            // window closes and the run ends.
            post_close();
            return;
        }
        flush_outbox();
    }
}

void HostedSurfaceHost::take_input(HostedClientInput& input) {
    surface_detail::SurfaceInputRecord record{};
    switch (input.kind) {
    case HostedMessageKind::configure:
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
    default:
        // The frame's requests' answers, semantic actions and model calls
        // are taken by the later parts of the link; physical content input
        // (key, text, pointer, focus) is a hosted content session's, never
        // a program's, and is ignored.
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
    for (const std::uint32_t closed : taken.closed.view()) {
        static_cast<void>(client.close_layer(closed));
    }
    for (const ReturnedKey& key : taken.keys.view()) {
        static_cast<void>(client.return_key(key.sequence, key.key));
    }
    for (const CloseAnswer& answer : taken.answers.view()) {
        static_cast<void>(client.answer_close(answer.query, answer.allowed));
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
    const std::string role_name(hosted_environment_role);
    const std::string channel_name(hosted_environment_channel);
    const char* const role = std::getenv(role_name.c_str());
    const char* const channel = std::getenv(channel_name.c_str());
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

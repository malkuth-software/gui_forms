// The single-surface window manager's run (surface_manager_internal.hpp):
// its windows as desk layers, input from the host's records, and the scene
// composed into the host's surface.
#include "surface_manager_internal.hpp"
#include "../../touch/touch_hold_ring_dispatch.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "../../../core/failure/fail_fast.hpp"
#include "../../../core/host/windowing/first_frame_show_log.hpp"
#include "../../../core/resources/page_files/content_arrival.hpp"
#include "gui_forms/detail/fail_fast_gate.hpp"
#include "gui_forms/detail/lifetime_attributes.hpp"
#include "../../../core/damage/device_damage/device_damage.hpp"
#include "../../../core/surface_root/access/surface_frame_access.hpp"
#include "../../../render/skia/raster/skia_raster.hpp"
#include "../../../render/skia/raster/skia_splash_bake.hpp"
#include "gui_forms/live_surface.hpp"
#include "gui_forms/metrics/font_sources/bundled_font_sources.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "stxlib/rounding.hpp"
#include "../../../platform/stxlib_bridge.hpp"
#include "gui_forms/detail/process_static.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <stxlib/casts.hpp>
#include <stxlib/console.hpp>
#include <stxlib/fixed_region.hpp>
#include <stxlib/numeric_text.hpp>
#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>
#include <utility>
#include <vector>

namespace gui_forms::host::surface_detail {
namespace {

// `text` and a line end on standard error; a console that cannot take it
// loses the line, which only reports.
void report_line(const std::string& text) noexcept {
    const stxlib::OperationResult<stxlib::TextView> valid = platform::validated_text(text);
    if (valid.failed()) {
        return;
    }
    static_cast<void>(stxlib::write_console_line(stxlib::ConsoleStream::error, *valid.value()));
}

// `value` appended in decimal.
void append_count(std::string& text, const std::uint64_t value) {
    const stxlib::text::NumberText number = stxlib::text::to_text(value);
    const stxlib::TextView digits = number.view();
    text.append(digits.data(), digits.count());
}

#if defined(STXLIB_MINMALLOCPP_FIXED_REGION)
// `value` appended with six significant digits, as printf's %g writes it:
// the sizes a fixed-region allocator records.
void append_real(std::string& text, const double value) {
    std::array<char, 32U> digits{};
    stxlib::text::RealFormat format{};
    format.notation = stxlib::text::Notation::general;
    const stxlib::text::Formatted written =
        stxlib::text::format_real(stxlib::MutableView<char>(digits.data(), digits.size()), value, format);
    const stxlib::TextView* const view = written.text();
    if (view != nullptr) {
        text.append((*view).data(), (*view).count());
    }
}
#endif

// A delivery the session refused for memory and recovered itself (the event
// dropped): the level it carried is not the model's.
[[nodiscard]] bool refused(const HostDispatchResult& result) noexcept {
    return result.error == HostDispatchError::memory_refused;
}

// The window manager that is running (surface_cache_bytes): set by Runtime's
// constructor, cleared by its destructor.
constinit std::atomic<Runtime*> running_runtime{nullptr};

// Device rectangles one compose or one window's paint counts at most: the
// program's DamageLimits::present_rectangles (32 unless set), more united
// into their bounds (surface_device_rects). The arrays are sized once for
// the ceiling the setting is clamped to, so a present allocates nothing.
constexpr std::size_t compose_rect_room = damage_rectangle_ceiling;
using ComposeRects = std::array<SurfaceDeviceRect, compose_rect_room>;

std::span<SurfaceDeviceRect> compose_rects(ComposeRects& storage GUI_FORMS_LIFETIMEBOUND) noexcept {
    const std::size_t limit = std::min(damage_limits().present_rectangles, compose_rect_room);
    const std::span<SurfaceDeviceRect> result(storage.data(), limit);
    return result;
}
// The capsule animation's frame interval while it runs (about 60 per
// second).
constexpr std::chrono::milliseconds capsule_frame_interval{16};

std::uint64_t now_ns() {
    const std::chrono::steady_clock::duration since = std::chrono::steady_clock::now().time_since_epoch();
    const std::uint64_t nanoseconds =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(since).count());
    return nanoseconds;
}

// The schedule-wake seam (SurfaceRoot::set_schedule_wake_handler) arrives
// with the macOS modal-wake change; until this branch is rebased onto it the
// handler is installed only where the model has it. Remove the test after
// the rebase.
template <typename Model>
void install_schedule_wake(Model& model, const std::shared_ptr<WakeLine>& queue) {
    if constexpr (requires(Model& candidate) { candidate.set_schedule_wake_handler(std::function<void()>{}); }) {
        if (queue != nullptr) {
            model.set_schedule_wake_handler(Wake{queue});
        } else {
            model.set_schedule_wake_handler(std::function<void()>{});
        }
    } else {
        static_cast<void>(model);
        static_cast<void>(queue);
    }
}

// The device pixels of a logical extent at `scale`, at least 1.
std::uint32_t device_extent(double logical, double scale) noexcept {
    const double device = std::round(logical * scale);
    if (!(device >= 1.0)) {
        return 1U;
    }
    if (device > 32768.0) {
        return 32768U;
    }
    const std::uint32_t pixels = gui_forms::detail::saturating_cast<std::uint32_t>(device);
    return pixels;
}

// A logical coordinate on the surface's device pixel grid.
std::int32_t device_coordinate(double logical, double scale) noexcept {
    const double device = std::round(logical * scale);
    if (!(device > -32768.0)) {
        return -32768;
    }
    if (device > 32768.0) {
        return 32768;
    }
    const std::int32_t pixel = gui_forms::detail::saturating_cast<std::int32_t>(device);
    return pixel;
}

SurfaceDeviceRect device_rect(Rect logical, double scale) noexcept {
    const SurfaceDeviceRect rect{device_coordinate(logical.x, scale), device_coordinate(logical.y, scale),
                                 device_coordinate(logical.right(), scale),
                                 device_coordinate(logical.bottom(), scale)};
    return rect;
}

// A raster's pixels as an image layer at device position left, top.
SurfaceComposeLayer image_layer(const render::SkiaRaster& raster, std::int32_t left, std::int32_t top,
                                bool blended) noexcept {
    SurfaceComposeLayer layer{};
    layer.kind = blended ? SurfaceLayerKind::blended_image : SurfaceLayerKind::opaque_image;
    layer.pixels = static_cast<const std::uint8_t*>(raster.pixels());
    layer.row_bytes = raster.row_bytes();
    layer.width = raster.pixel_width();
    layer.height = raster.pixel_height();
    layer.bounds = SurfaceDeviceRect{left, top, left + static_cast<std::int32_t>(layer.width),
                                     top + static_cast<std::int32_t>(layer.height)};
    return layer;
}

SurfaceComposeLayer solid_layer(SurfaceDeviceRect bounds, std::uint32_t rgb) noexcept {
    SurfaceComposeLayer layer{};
    layer.kind = SurfaceLayerKind::solid;
    layer.bounds = bounds;
    layer.color = surface_opaque_pixel(rgb);
    return layer;
}

// The cursor a frame part shows.
CursorKind frame_part_cursor(SurfaceDeskPart part) noexcept {
    switch (part) {
    case SurfaceDeskPart::edge_left:
    case SurfaceDeskPart::edge_right:
        return CursorKind::resize_horizontal;
    case SurfaceDeskPart::edge_top:
    case SurfaceDeskPart::edge_bottom:
        return CursorKind::resize_vertical;
    case SurfaceDeskPart::corner_top_left:
    case SurfaceDeskPart::corner_bottom_right:
        return CursorKind::resize_diagonal_down;
    case SurfaceDeskPart::corner_top_right:
    case SurfaceDeskPart::corner_bottom_left:
        return CursorKind::resize_diagonal_up;
    // Parts that do not resize (none, client, title_bar, the boxes, tabs, ...) show the arrow.
    default:
        return CursorKind::arrow;
    }
}

// The parts acted on at their release (a click), not dragged.
bool frame_part_clicks(SurfaceDeskPart part) noexcept {
    const bool clicks = part == SurfaceDeskPart::close_box || part == SurfaceDeskPart::minimize_box ||
                        part == SurfaceDeskPart::maximize_box || part == SurfaceDeskPart::minimized_tab;
    return clicks;
}

struct Closing final {
    NativeWindow* window;
    void operator()(HostCloseRequest& request) const {
        if ((*window).entry.options.close_request) {
            gui_forms::detail::call_out_last_relaying("surface.close_request", (*window).entry.options.close_request, request);
        }
    }
};
// The dialog and clipboard functions the program keeps (host_ready): like
// WindowTitle they observe their window weakly and answer after_shutdown
// once it has closed or been reclaimed, and wrong_thread off the thread
// that made them (A-gf-host-02-F12).
struct Dialog final {
    std::weak_ptr<NativeWindow> owner{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    HostDialogResult operator()(const HostDialogRequest& request) const {
        HostDialogResult refused{};
        refused.request_id = request.request_id;
        if (thread != stxlib::current_thread()) {
            refused.status.error = HostServiceError::wrong_thread;
            return refused;
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
        if (!window || (*window).closed) {
            refused.status.error = HostServiceError::after_shutdown;
            return refused;
        }
        const HostDialogResult result = (*(*window).services).show_dialog(request);
        return result;
    }
};
struct ReadText final {
    std::weak_ptr<NativeWindow> owner{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    HostClipboardTextResult operator()() const {
        HostClipboardTextResult refused{};
        if (thread != stxlib::current_thread()) {
            refused.status.error = HostServiceError::wrong_thread;
            return refused;
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
        if (!window || (*window).closed) {
            refused.status.error = HostServiceError::after_shutdown;
            return refused;
        }
        const HostClipboardTextResult result = (*(*window).services).read_clipboard_text();
        return result;
    }
};
struct WriteText final {
    std::weak_ptr<NativeWindow> owner{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    HostServiceStatus operator()(std::string_view text) const {
        if (thread != stxlib::current_thread()) {
            return {HostServiceError::wrong_thread};
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
        if (!window || (*window).closed) {
            return {HostServiceError::after_shutdown};
        }
        const HostServiceStatus status = (*(*window).services).write_clipboard_text(text);
        return status;
    }
};

bool is_primary(const SurfaceApplicationWindow& entry) noexcept {
    const bool primary = entry.owner_id.empty() && !entry.tool_window && entry.popup.absent();
    return primary;
}

// The primary window's title is the host's; another window's is its
// frame's.
struct WindowTitle final {
    std::weak_ptr<NativeWindow> owner{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    HostServiceStatus operator()(const std::string_view text) const {
        if (thread != stxlib::current_thread()) {
            return {HostServiceError::wrong_thread};
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
        if (!window || (*window).closed) {
            return {HostServiceError::after_shutdown};
        }
        try {
            if (text.size() > 65536U || text.find('\0') != std::string_view::npos || !validate_utf8(text).valid()) {
                return {HostServiceError::invalid_argument};
            }
            const std::string title(text);
            NativeWindow& native = *window;
            native.entry.options.title = title;
            if (native.chrome) {
                (*native.chrome).set_title(title);
            }
            if (is_primary(native.entry)) {
                native.runtime.host.set_title(title);
            }
            return {};
        } catch (...) {
            return {HostServiceError::backend_failure};
        }
    }
};

// A framed window's client size is changed in the surface; an unframed
// primary window's is the surface's, decided by the host.
struct WindowClientSize final {
    std::weak_ptr<NativeWindow> owner{};
    const stxlib::ThreadIdentity thread{stxlib::current_thread()};
    HostServiceStatus operator()(const Size client_size) const {
        if (thread != stxlib::current_thread()) {
            return {HostServiceError::wrong_thread};
        }
        const std::shared_ptr<NativeWindow> window = owner.lock();
        if (!window || (*window).closed) {
            return {HostServiceError::after_shutdown};
        }
        NativeWindow& native = *window;
        const Size minimum = native.minimum_size();
        if (!std::isfinite(client_size.width) || !std::isfinite(client_size.height) || client_size.width > 32768.0 ||
            client_size.height > 32768.0 || client_size.width < std::max(1.0, minimum.width) ||
            client_size.height < std::max(1.0, minimum.height)) {
            return {HostServiceError::invalid_argument};
        }
        if (!native.runtime.desk.framed(native.window_id)) {
            return {HostServiceError::unsupported};
        }
        const Rect wanted{native.content.x, native.content.y, client_size.width, client_size.height};
        const std::optional<Rect> placed = native.runtime.desk.set_content(native.window_id, wanted);
        if (!placed.has_value()) {
            return {HostServiceError::backend_failure};
        }
        native.apply_content(*placed);
        native.refresh_chrome();
        return {};
    }
};

// A show, hide, close or full-screen request from any thread, queued for
// the run's next turn.
struct WindowAction final {
    std::weak_ptr<NativeWindow> window{};
    std::weak_ptr<ActionQueue> queue{};
    ActionKind kind{ActionKind::close};
    void operator()() const {
        const std::shared_ptr<ActionQueue> actions = queue.lock();
        if (!actions) {
            return;
        }
        (*actions).post(Action{window, kind});
    }
};

// Takes the host's handlers off a window model as the host lets it go
// (FrameChrome's and NativeWindow's destructors, behind the fail-fast gate:
// on the window's thread a throw here is a defect).
void release_frame_model(Window& model) {
    model.set_text_metrics_provider(nullptr);
    model.set_framebuffer_painter(nullptr);
}

// The dispatch wake stays until the session is shut down: the shutdown
// ends the dispatcher and cancels every waiting Invoke, after which
// release_dispatch_wake cannot meet one (audit R-147; the order the Windows
// and macOS hosts keep).
void release_window_model(Window& model) {
    model.set_live_surface_idle_wake_handler({});
    model.set_paint_wake_handler({});
    install_schedule_wake(model, nullptr);
    release_frame_model(model);
}

void release_dispatch_wake(Window& model) {
    model.set_dispatch_wake_handler({});
}

} // namespace

SurfaceHost::~SurfaceHost() = default;

presentation::PresentTrace* SurfaceHost::presentation_trace() noexcept { return nullptr; }

void SurfaceHost::close_answered(std::uint64_t query, bool allowed) {
    static_cast<void>(query);
    static_cast<void>(allowed);
}

HostServiceStatus SurfaceHost::open_url(std::string_view url, HostUrlPlacement placement) {
    static_cast<void>(url);
    static_cast<void>(placement);
    const HostServiceStatus refused{HostServiceError::unsupported};
    return refused;
}

bool SurfaceHost::presents_from_raster() const noexcept { return false; }

bool SurfaceHost::presents_windows() const noexcept { return false; }

std::optional<Rect> SurfaceHost::bind_window(std::string_view stable_id, HostWindowId window) {
    static_cast<void>(stable_id);
    static_cast<void>(window);
    return std::nullopt;
}

SurfacePresentResult SurfaceHost::present_window(HostWindowId window, const SurfaceView& raster,
                                                 std::span<const SurfaceDeviceRect> damage, bool blended) {
    static_cast<void>(window);
    static_cast<void>(raster);
    static_cast<void>(damage);
    static_cast<void>(blended);
    return SurfacePresentResult::failed;
}

void SurfaceHost::place_window(HostWindowId window, Rect area, bool shown) {
    static_cast<void>(window);
    static_cast<void>(area);
    static_cast<void>(shown);
}

SurfacePresentResult SurfaceHost::present_from(const SurfaceView& source, std::span<const SurfaceDeviceRect> damage,
                                               std::span<const SurfaceMove> moves) {
    static_cast<void>(source);
    static_cast<void>(damage);
    static_cast<void>(moves);
    return SurfacePresentResult::failed;
}

presentation::PresentPolicy SurfaceHost::presentation_policy() const {
    const presentation::PresentPolicy policy = presentation::present_policy_from_environment();
    return policy;
}

presentation::DirectAcquire SurfaceHostDirectPath::acquire(presentation::PresentExtent extent) {
    if (view_.pixels == nullptr || view_.width != extent.width || view_.height != extent.height) {
        view_ = host_.acquire_surface(extent.width, extent.height);
        const bool usable = view_.pixels != nullptr && view_.width == extent.width &&
                            view_.height == extent.height &&
                            view_.row_bytes >= static_cast<std::size_t>(extent.width) * 4U;
        if (!usable) {
            view_ = SurfaceView{};
            return presentation::DirectAcquire::refused(presentation::DirectRefusal::resources);
        }
        // A new surface holds nothing yet.
        age_ = 0U;
    }
    presentation::DirectBuffer buffer{};
    // The surface's bytes, row_bytes by height of them (std::byte views
    // through the standard's span functions, STXC B1).
    const std::span<std::uint8_t> surface_bytes(view_.pixels, view_.row_bytes * view_.height);
    buffer.pixels = std::as_writable_bytes(surface_bytes).data();
    buffer.row_bytes = view_.row_bytes;
    buffer.extent = extent;
    buffer.age = age_;
    return presentation::DirectAcquire::granted(buffer);
}

presentation::PresentOutcome SurfaceHostDirectPath::present(std::span<const presentation::PresentRect> damage) {
    rects_.clear();
    for (std::size_t index = 0U; index < damage.size(); ++index) {
        const presentation::PresentRect rect = damage[index];
        rects_.push_back(SurfaceDeviceRect{rect.left, rect.top, rect.right, rect.bottom});
    }
    // The surface keeps what the manager wrote whatever the host did with
    // it: it holds the frame composed last.
    age_ = 1U;
    const SurfacePresentResult result = host_.present(rects_, moves_);
    moves_.clear();
    switch (result) {
    case SurfacePresentResult::presented:
        return presentation::PresentOutcome::presented;
    case SurfacePresentResult::pending:
        return presentation::PresentOutcome::pending;
    case SurfacePresentResult::inactive:
        return presentation::PresentOutcome::inactive;
    case SurfacePresentResult::failed:
    default:
        break;
    }
    return presentation::PresentOutcome::failed;
}

void SurfaceHostDirectPath::release() noexcept {
    view_ = SurfaceView{};
    age_ = 0U;
    moves_.clear();
}

void SurfaceHostDirectPath::add_move(SurfaceMove move) { moves_.push_back(move); }

void WakeLine::wake() noexcept {
    const stxlib::ScopedLock guard(mutex);
    if (queue != nullptr) {
        (*queue).wake();
    }
}

void WakeLine::revoke() noexcept {
    const stxlib::ScopedLock guard(mutex);
    queue = nullptr;
}

void Wake::operator()() const noexcept {
    if (line != nullptr) {
        (*line).wake();
    }
}

void ActionQueue::post(Action action) {
    {
        const stxlib::ScopedLock guard(mutex);
        pending.push_back(std::move(action));
    }
    (*line).wake();
}

void register_fonts(render::SkiaRaster& raster, const std::shared_ptr<gui_forms::detail::BundledFontSet>& fonts) {
    if (!fonts || !raster.register_bundled_fonts(fonts)) {
        throw std::runtime_error("Cannot load the bundled GUI.Forms fonts for the surface window manager");
    }
}

// ---------------------------------------------------------------------------
// FrameChrome

FrameChrome::FrameChrome(Runtime& runtime, std::string_view title, double width, double scale)
    : runtime_(runtime),
      size_{std::max(1.0, width), runtime.desk.theme().title_bar_height - runtime.desk.theme().border_width},
      scale_(scale) {
    // The strip takes the program's theme (its Window joins the running
    // application, and with it the theme): the classes window-frame,
    // window-frame.active and the labels in it are styled by the theme
    // (GUI.Forms' light sheet: the chrome role and its ink, as the command
    // plane), not by colours written here.
    root_ = make_control<Panel>(StableId("host.frame.root"));
    static_cast<void>((*root_).add_class("window-frame"));
    title_ = make_control<Label>(StableId("host.frame.title"), std::string(title));
    (*title_).font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::control, 13, 400, false});
    (*title_).vertical_alignment = VerticalAlignment::center;
    (*root_).add_child(title_);
    // U+2013, U+25A1 and U+00D7: minimise, maximise and close.
    minimize_ = make_control<Label>(StableId("host.frame.minimize"), std::string("\xE2\x80\x93"));
    maximize_ = make_control<Label>(StableId("host.frame.maximize"), std::string("\xE2\x96\xA1"));
    close_ = make_control<Label>(StableId("host.frame.close"), std::string("\xC3\x97"));
    const std::array<Label*, 3> boxes{minimize_.get(), maximize_.get(), close_.get()};
    for (std::size_t index = 0U; index < boxes.size(); ++index) {
        Label& box = *boxes[index];
        box.font = stxlib::Optional<FontSpec>::of(FontSpec{FontRole::control, 15, 400, false});
        box.alignment = HorizontalAlignment::center;
        box.vertical_alignment = VerticalAlignment::center;
    }
    (*root_).add_child(minimize_);
    (*root_).add_child(maximize_);
    (*root_).add_child(close_);
    capsule_ = make_control<WindowCapsule>(StableId("host.frame.capsule"));
    (*capsule_).set_interactive(false);
    (*root_).add_child(capsule_);
    title_text_ = std::string(title);
    register_fonts(raster_, runtime_.fonts);
    model_ = std::make_unique<Window>(root_, size_);
    (*model_).set_text_metrics_provider(&raster_);
    (*model_).set_framebuffer_painter(&raster_);
    session_ = std::make_unique<HostSession>(*model_, runtime_.capabilities(), nullptr);
    if (!dispatch(HostAttachEvent{size_, scale_}).accepted()) {
        throw std::runtime_error("Frame strip attach rejected");
    }
    resize(width, scale);
}

FrameChrome::~FrameChrome() {
    if (model_) {
        gui_forms::detail::call_failing_fast("surface.release_frame", &release_frame_model, *model_);
    }
    if (session_) {
        (*session_).shutdown();
    }
}

HostDispatchResult FrameChrome::dispatch(HostEventPayload payload) {
    ++sequence_;
    const HostDispatchResult result = (*session_).dispatch({sequence_, now_ns(), std::move(payload)});
    return result;
}

void FrameChrome::set_title(std::string_view title) {
    title_text_ = std::string(title);
    (*title_).text = title_shown_ ? title_text_ : std::string();
}

void FrameChrome::set_active(bool active) {
    if (active == active_) {
        return;
    }
    active_ = active;
    if (active) {
        static_cast<void>((*root_).add_class("active"));
    } else {
        static_cast<void>((*root_).remove_class("active"));
    }
}

void FrameChrome::set_boxes(bool minimize, bool maximize, bool maximized) {
    if (minimize == shows_minimize_ && maximize == shows_maximize_ && maximized == maximized_) {
        return;
    }
    shows_minimize_ = minimize;
    shows_maximize_ = maximize;
    maximized_ = maximized;
    // U+2750 restores a maximised window; U+25A1 maximises.
    (*maximize_).text = maximized ? std::string("\xE2\x9D\x90") : std::string("\xE2\x96\xA1");
    layout();
}

// The boxes in the desk's order (SurfaceDesk::box): close outermost at the
// theme's controls end, then maximise, then minimise; the title fills the
// rest. With the capsule, the capsule where the desk places it
// (SurfaceDesk::capsule, in strip units: the strip starts at the client
// area's left and below the frame's top edge) and the title beside it.
void FrameChrome::layout() {
    const SurfaceFrameTheme& theme = runtime_.desk.theme();
    if (capsule_shown_) {
        (*minimize_).set_bounds({0.0, 0.0, 0.0, 0.0});
        (*maximize_).set_bounds({0.0, 0.0, 0.0, 0.0});
        (*close_).set_bounds({0.0, 0.0, 0.0, 0.0});
        const double height = std::min(theme.capsule_height, size_.height);
        const double width = std::min(theme.capsule_width, size_.width);
        const double left = theme.controls == SurfaceControlsSide::left
                                ? theme.capsule_margin
                                : size_.width - theme.capsule_margin - width;
        (*capsule_).set_bounds({left, (size_.height - height) * 0.5, width, height});
        const double used = theme.capsule_margin + width;
        const double title_left = theme.controls == SurfaceControlsSide::left ? used + 10.0 : 10.0;
        (*title_).set_bounds({title_left, 0.0, std::max(0.0, size_.width - used - 20.0), size_.height});
        return;
    }
    (*capsule_).set_bounds({0.0, 0.0, 0.0, 0.0});
    const double box_width = std::min(theme.title_box_width, size_.width);
    const std::array<Label*, 3> order{close_.get(), maximize_.get(), minimize_.get()};
    const std::array<bool, 3> shown{true, shows_maximize_, shows_minimize_};
    double used = 0.0;
    for (std::size_t index = 0U; index < order.size(); ++index) {
        if (!shown[index]) {
            (*order[index]).set_bounds({0.0, 0.0, 0.0, 0.0});
            continue;
        }
        const double left =
            theme.controls == SurfaceControlsSide::left ? used : size_.width - used - box_width;
        (*order[index]).set_bounds({left, 0.0, box_width, size_.height});
        used += box_width;
    }
    const double title_left = theme.controls == SurfaceControlsSide::left ? used + 10.0 : 10.0;
    (*title_).set_bounds({title_left, 0.0, std::max(0.0, size_.width - used - 20.0), size_.height});
}

void FrameChrome::resize(double width, double scale) {
    const SurfaceFrameTheme& theme = runtime_.desk.theme();
    const Size next{std::max(1.0, width), std::max(1.0, theme.title_bar_height - theme.border_width)};
    // A level is the chrome's once its session took it: refused, the old
    // one stays, so the resize tried again (Runtime::handle_refusing) sends
    // it again.
    if (scale != scale_) {
        const double previous = scale_;
        scale_ = scale;
        if (refused(dispatch(HostScaleEvent{scale_}))) {
            scale_ = previous;
        }
    }
    if (next != size_) {
        const Size previous = size_;
        size_ = next;
        if (refused(dispatch(HostResizeEvent{size_}))) {
            size_ = previous;
        }
    }
    layout();
    damage_.add({0.0, 0.0, size_.width, size_.height});
}

bool FrameChrome::paint(std::vector<Rect>& painted, bool& resized) {
    resized = false;
    static_cast<void>((*model_).drain_posted_work());
    const DamageRegion fresh = (*model_).take_damage();
    for (std::size_t index = 0U; index < fresh.rectangles().size(); ++index) {
        damage_.add(fresh.rectangles()[index]);
    }
    if (damage_.empty()) {
        return false;
    }
    const void* before = raster_.pixels();
    const std::uint32_t before_width = raster_.pixel_width();
    const std::uint32_t before_height = raster_.pixel_height();
    raster_.resize(size_, scale_);
    // A raster whose memory was refused has no surface: the refusal is the
    // window's update's to handle (NativeWindow::update), damage kept.
    if (raster_.pixels() == nullptr && size_.width > 0.0 && size_.height > 0.0) {
        throw std::bad_alloc();
    }
    raster_resized_ = raster_resized_ || before != raster_.pixels() || before_width != raster_.pixel_width() ||
                      before_height != raster_.pixel_height();
    static_cast<void>(raster_.synchronize_images((*model_).image_resources()));
    DamageRegion screen = damage_;
    raster_.begin_frame(screen);
    const stxlib::Optional<PaintReceipt> receipt = (*model_).paint(raster_, damage_.rectangles());
    raster_.end_frame();
    if (receipt.absent()) {
        return false;
    }
    const std::span<const Rect> changed = damage_.rectangles();
    PresentedArea area;
    for (std::size_t index = 0U; index < changed.size(); ++index) {
        painted.push_back(changed[index]);
    }
    area.rectangles = changed.size();
    static_cast<void>((*model_).notify_presented(*receipt.value(), 0U, area));
    damage_.clear();
    resized = raster_resized_;
    raster_resized_ = false;
    return true;
}

// ---------------------------------------------------------------------------
// NativeWindow

NativeWindow::NativeWindow(Runtime& host, SurfaceApplicationWindow source, HostWindowId id, Rect area, bool kept)
    : runtime(host), entry(std::move(source)), window_id(id), initial(kept), content(area), scale(host.scale) {
    register_fonts(raster, runtime.fonts);
    (*entry.model).set_text_metrics_provider(&raster);
    (*entry.model).set_framebuffer_painter(&raster);
    (*entry.model).metrics().set_renderer("Skia CPU / STXlib text / surface window manager", true);
    services = std::make_unique<Services>(*this);
    // The availability record (stage DP): the manager composes each damage
    // rectangle.
    PresentationDeclaration presentation;
    presentation.contract_version = paint_contract_version;
    presentation.extensions.partial_present = true;
    (*entry.model).declare_presentation(presentation);
    session = std::make_unique<HostSession>(*entry.model, runtime.capabilities(), services.get());
    closing_token = (*session).closing().subscribe(Closing{this});
    if (runtime.desk.framed(window_id)) {
        chrome = std::make_unique<FrameChrome>(runtime, entry.options.title, content.width, scale);
        refresh_chrome();
    }
}

NativeWindow::~NativeWindow() {
    gui_forms::detail::call_failing_fast("surface.release_window", &release_window_model, *entry.model);
    if (session) {
        (*session).shutdown();
    }
    gui_forms::detail::call_failing_fast("surface.release_dispatch_wake", &release_dispatch_wake, *entry.model);
}

namespace {

// The text a refusal is said with (Runtime::drop_refused_frames).
constexpr const char refusal_text[] = "std::bad_alloc";

// Whether a call's memory was refused, once it returned: `thrown` (a
// std::bad_alloc reached the caller), or a refusal a refusing gate under it
// noted (gui_forms::detail::note_memory_refused: an event's handler, the
// host session's delivery). A refusal noted before the call (noted_before)
// is not the call's: it is kept for the turn that noted it.
bool settle_refusal(const bool noted_before, const bool thrown) noexcept {
    const bool refused = gui_forms::detail::take_memory_refused() || thrown;
    if (noted_before) {
        gui_forms::detail::note_memory_refused();
    }
    return refused;
}

// Calls `(owner.*work)(arguments...)` and answers whether its memory was
// refused (settle_refusal).
template <typename Owner, typename... Parameters, typename... Arguments>
bool refused_while(Owner& owner, void (Owner::*work)(Parameters...), Arguments&... arguments) {
    const bool noted_before = gui_forms::detail::take_memory_refused();
    bool thrown = false;
    try {
        (owner.*work)(arguments...);
    } catch (const std::bad_alloc&) {
        thrown = true;
    }
    const bool refused = settle_refusal(noted_before, thrown);
    return refused;
}

// As refused_while for a member, for a function.
template <typename... Parameters, typename... Arguments>
bool refused_while(void (*work)(Parameters...), Arguments&... arguments) {
    const bool noted_before = gui_forms::detail::take_memory_refused();
    bool thrown = false;
    try {
        work(arguments...);
    } catch (const std::bad_alloc&) {
        thrown = true;
    }
    const bool refused = settle_refusal(noted_before, thrown);
    return refused;
}

} // namespace

HostDispatchResult NativeWindow::dispatch(HostEventPayload payload) {
    ++sequence;
    const HostDispatchResult result = (*session).dispatch({sequence, now_ns(), std::move(payload)});
    // The session recovered a refused delivery in place (the event dropped,
    // the window's caches yielded); the turn that made the dispatch drops
    // the frame and retries a geometry record (refused_while).
    if (result.error == HostDispatchError::memory_refused) {
        gui_forms::detail::note_memory_refused();
    }
    return result;
}

void NativeWindow::attach() {
    const std::shared_ptr<WakeLine>& queue = runtime.wake_line;
    (*entry.model).set_dispatch_wake_handler(Wake{queue});
    (*entry.model).set_paint_wake_handler(Wake{queue});
    (*entry.model).set_live_surface_idle_wake_handler(Wake{queue});
    install_schedule_wake(*entry.model, queue);
    // The raster keeps its pixels between frames, so a scroll's pixels move
    // instead of repainting.
    (*entry.model).set_scroll_copies_supported(true);
    // A refused attach (std::bad_alloc in the window's first layout, thrown
    // or recovered by the session's delivery and noted) is tried once more
    // after the caches gave back, and else owed: the window opens, its next
    // update attaches it, and it draws then. A refusal never ends the run
    // (degrade on refusal).
    if (refused_while(*this, &NativeWindow::attach_session)) {
        runtime.yield_caches_to_pressure();
        if (refused_while(*this, &NativeWindow::attach_session)) {
            attach_owed = true;
            runtime.drop_refused_frames(refusal_text);
        }
    }
    if (entry.options.initially_visible) {
        set_visible(true);
    }
}

void NativeWindow::attach_session() {
    // The attach at the window's present size and scale (a resize while it
    // was owed is in them); taken once, the reports after it may be tried
    // again on their own.
    if (!session_attached) {
        const HostDispatchResult attached = dispatch(HostAttachEvent{Size{content.width, content.height}, scale});
        // A refused attach was noted by dispatch; it stays owed.
        if (attached.error == HostDispatchError::memory_refused) {
            return;
        }
        if (!attached.accepted()) {
            throw std::runtime_error("Surface window attach rejected");
        }
        session_attached = true;
    }
    static_cast<void>(dispatch(HostCompositorEvent{surface_compositor_state()}));
    report_safe_insets();
    attach_owed = false;
    damage.add({0.0, 0.0, content.width, content.height});
}

void NativeWindow::ready() {
    const WindowAction show{weak_from_this(), runtime.actions, ActionKind::show};
    const WindowAction hide{weak_from_this(), runtime.actions, ActionKind::hide};
    const WindowAction close_window{weak_from_this(), runtime.actions, ActionKind::close};
    // The window options' callbacks are the application's: a std::exception
    // reaches the caller as before (relayed through the gate). The native
    // window is held by the runtime across them (held).
    if (entry.options.host_ready) {
        Wake wake{runtime.wake_line};
        Dialog dialog{weak_from_this()};
        ReadText read_text{weak_from_this()};
        WriteText write_text{weak_from_this()};
        gui_forms::detail::call_out_held_relaying("surface.host_ready", entry.options.host_ready, wake, close_window,
                                                  dialog, read_text, write_text);
    }
    if (entry.options.full_screen_ready) {
        WindowAction full_screen{weak_from_this(), runtime.actions, ActionKind::fullscreen};
        gui_forms::detail::call_out_held_relaying("surface.full_screen_ready", entry.options.full_screen_ready, full_screen);
    }
    if (entry.options.title_ready) {
        WindowTitle title{weak_from_this()};
        gui_forms::detail::call_out_held_relaying("surface.title_ready", entry.options.title_ready, title);
    }
    if (entry.options.client_size_ready) {
        WindowClientSize client_size{weak_from_this()};
        gui_forms::detail::call_out_held_relaying("surface.client_size_ready", entry.options.client_size_ready,
                                                  client_size);
    }
    if (entry.options.visibility_ready) {
        gui_forms::detail::call_out_held_relaying("surface.visibility_ready", entry.options.visibility_ready, show, hide);
    }
    if (is_primary(entry)) {
        runtime.host.set_title(entry.options.title);
    }
}

void NativeWindow::action(ActionKind kind) {
    if (closed) {
        return;
    }
    switch (kind) {
    case ActionKind::close:
        close(HostCloseReason::application);
        break;
    case ActionKind::show:
        set_visible(true);
        break;
    case ActionKind::hide:
        set_visible(false);
        break;
    case ActionKind::fullscreen:
        // Only the primary window fills the surface the host can enlarge.
        if (is_primary(entry)) {
            runtime.host.toggle_full_screen();
        }
        break;
    default:
        break;
    }
}

Size NativeWindow::minimum_size() const noexcept {
    const Size minimum = entry.options.minimum_size;
    return minimum;
}

void NativeWindow::close(HostCloseReason reason, bool force) {
    if (closed) {
        return;
    }
    // A closing handler may destroy this very window (destroy_window_impl
    // closes it, forced, inside the request): that close ran whole, so
    // this one tests `closed` again after the request and ends (audit
    // 2026-12-20 L03-002: the closed event, the session's shutdown and the
    // program's closed callback ran twice).
    if (force && reason == HostCloseReason::session_end) {
        static_cast<void>(dispatch(HostCloseRequest{reason, false, false}));
        if (closed) {
            return;
        }
    }
    if (!force) {
        const HostDispatchResult result = dispatch(HostCloseRequest{reason, false, entry.options.hide_on_close});
        if (closed || !result.accepted() || !result.close_allowed) {
            return;
        }
        if (entry.options.hide_on_close) {
            set_visible(false);
            if (runtime.windowing && (*runtime.windowing).live(window_id)) {
                (*runtime.windowing).report_hidden_on_close(window_id);
            }
            return;
        }
    }
    closed = true;
    // The frame it put in the surface goes with it.
    drop_present();
    static_cast<void>(first_show.cancel());
    first_show_forcing = false;
    const bool was_active = runtime.desk.active() == window_id;
    if (visible) {
        runtime.desk.set_visible(window_id, false);
    }
    visible = false;
    static_cast<void>(dispatch(HostClosedEvent{reason}));
    (*entry.model).set_live_surface_idle_wake_handler({});
    (*entry.model).set_paint_wake_handler({});
    install_schedule_wake(*entry.model, nullptr);
    // The session's shutdown ends the dispatcher and cancels what waits;
    // the dispatch wake goes after it (release_window_model).
    (*session).shutdown();
    (*entry.model).set_dispatch_wake_handler({});
    runtime.desk.remove(window_id);
    runtime.scene_changed();
    if (runtime.pressed_window == window_id) {
        runtime.pressed_window = {};
    }
    if (runtime.pointer_window == window_id) {
        runtime.pointer_window = {};
    }
    if (runtime.pressed_part.window == window_id) {
        runtime.pressed_part = {};
    }
    runtime.forget_capsule(window_id);
    if (entry.options.print_metrics_on_close) {
        std::cout << "{\"window\":" << (*entry.model).metrics_snapshot().to_json()
                  << ",\"host\":" << (*session).snapshot().to_json() << "}\n";
    }
    // Retired before the closed callback, so the callback may open a
    // replacement under the same stable id. A host dialog has no identity
    // in the windowing table.
    if (runtime.windowing && (*runtime.windowing).live(window_id)) {
        (*runtime.windowing).retire(window_id);
    }
    if (was_active) {
        runtime.activate_topmost();
    }
    if (entry.options.closed) {
        gui_forms::detail::call_out_last_relaying("surface.closed", entry.options.closed);
    }
}

void NativeWindow::apply_content(Rect next) {
    if (closed) {
        return;
    }
    const Size before{content.width, content.height};
    const Rect previous = content;
    content = next;
    const Size after{content.width, content.height};
    if (after != before) {
        // Refused (std::bad_alloc), the window keeps its old area, so the
        // resize tried again (Runtime::handle_refusing) still differs and
        // is made whole.
        try {
            // The same for a delivery the session refused and recovered
            // itself (HostDispatchError::memory_refused): the turn retries
            // the record, which must still differ.
            if (refused(dispatch(HostResizeEvent{after}))) {
                content = previous;
                return;
            }
            damage.add({0.0, 0.0, after.width, after.height});
            if (chrome) {
                (*chrome).resize(after.width, scale);
            }
        } catch (const std::bad_alloc&) {
            content = previous;
            throw;
        }
    }
    report_safe_insets();
    runtime.scene_changed();
    if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::report_safe_insets() {
    if (closed) {
        return;
    }
    const SafeInsets& surface = runtime.safe_insets;
    const Size extent = runtime.extent;
    // How far each hidden band reaches into the client area.
    const double left = std::clamp(surface.left - content.x, 0.0, content.width);
    const double top = std::clamp(surface.top - content.y, 0.0, content.height);
    const double right = std::clamp(content.x + content.width - (extent.width - surface.right), 0.0, content.width);
    const double bottom =
        std::clamp(content.y + content.height - (extent.height - surface.bottom), 0.0, content.height);
    const SafeInsets insets{left, top, right, bottom};
    if (safe_insets_reported && reported_safe_insets == insets) {
        return;
    }
    if (!dispatch(HostSafeInsetsEvent{insets}).accepted()) {
        return;
    }
    safe_insets_reported = true;
    reported_safe_insets = insets;
}

void NativeWindow::apply_scale(double next) {
    if (closed || !std::isfinite(next) || next <= 0.0 || next == scale) {
        return;
    }
    // Refused (std::bad_alloc), the window keeps its old scale, so the
    // change tried again still applies.
    const double previous = scale;
    scale = next;
    try {
        if (refused(dispatch(HostScaleEvent{scale}))) {
            scale = previous;
            return;
        }
        if (closed) {
            return;
        }
        if (chrome) {
            (*chrome).resize(content.width, scale);
        }
    } catch (const std::bad_alloc&) {
        scale = previous;
        throw;
    }
    // The whole window re-rasters at the new scale on the next frame.
    damage.add({0.0, 0.0, content.width, content.height});
    runtime.scene_changed();
}

void NativeWindow::set_visible(bool shown) {
    if (closed || shown == visible) {
        return;
    }
    visible = shown;
    runtime.desk.set_visible(window_id, shown);
    // The host state: this adapter showed or hid the layer (a dialog's
    // layer has no record, and changes nothing there).
    if (runtime.windowing) {
        (*runtime.windowing).report_shown(window_id, shown);
    }
    // Refused, the occlusion is owed to the next turn (settle_owed_reports).
    occlusion_owed = refused(dispatch(HostOcclusionEvent{!shown || runtime.host_hidden}));
    if (closed) {
        return;
    }
    runtime.scene_changed();
    if (shown) {
        // Paint first, then display: the desk composes the layer once its
        // first frame is drawn, and the window takes the keyboard once the
        // host has taken that frame (first_frame_shown), at most the
        // ceiling after this request (poll_first_show).
        // The default ceiling: SurfaceHostOptions carries no program's own.
        first_show.set_ceiling(std::chrono::duration_cast<FrameInterval>(first_frame_show_ceiling));
        static_cast<void>(first_show.request_show(FrameClock::now()));
        damage.add({0.0, 0.0, content.width, content.height});
        return;
    }
    // A wait under way ends: the window was never shown by it.
    static_cast<void>(first_show.cancel());
    first_show_forcing = false;
    if (runtime.desk.active() == window_id || active) {
        runtime.activate_topmost();
    }
    if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::first_frame_shown() {
    runtime.scene_changed();
    const bool takes_focus = entry.popup.absent() || ((*entry.popup.value())).focus == HostPopupFocus::takes_focus;
    if (takes_focus) {
        runtime.activate(window_id, true);
    }
    if (closed) {
        return;
    }
    if (runtime.windowing) {
        (*runtime.windowing).report_native_frame(*this);
    }
}

void NativeWindow::set_active(bool next) {
    if (closed) {
        return;
    }
    const bool keyed = next && runtime.host_focused;
    if (chrome) {
        (*chrome).set_active(next);
    }
    if (keyed == active) {
        return;
    }
    active = keyed;
    if (!active && composing) {
        composing = false;
        TextInputEvent cancel;
        cancel.composing = true;
        static_cast<void>(dispatch(std::move(cancel)));
    }
    // Refused, the activation is owed to the next turn (settle_owed_reports).
    activation_owed = refused(dispatch(HostActivationEvent{active}));
}

void NativeWindow::settle_owed_reports() {
    if (closed) {
        return;
    }
    // The levels as they are now (a later change may have sent them since:
    // sending a level again is harmless).
    if (occlusion_owed) {
        occlusion_owed = refused(dispatch(HostOcclusionEvent{!visible || runtime.host_hidden}));
    }
    if (activation_owed && !closed) {
        activation_owed = refused(dispatch(HostActivationEvent{active}));
    }
}

void NativeWindow::refresh_chrome() {
    if (!chrome) {
        return;
    }
    const SurfaceWindowState state = runtime.desk.state(window_id);
    const bool minimize = runtime.desk.box(window_id, SurfaceDeskPart::minimize_box).width > 0.0;
    const bool maximize = runtime.desk.box(window_id, SurfaceDeskPart::maximize_box).width > 0.0;
    (*chrome).set_boxes(minimize, maximize, state == SurfaceWindowState::maximized);
    const bool capsule = runtime.desk.capsule(window_id).width > 0.0;
    const bool title = runtime.capsule.window() == window_id && runtime.capsule.title_shown();
    (*chrome).set_capsule(capsule, window_capsule_look(runtime.capsule, window_id), title);
}

void NativeWindow::update_cursor(Point position) {
    // The automation's X cursor over every control while a model holds
    // control (SurfaceRoot::model_cursor).
    CursorImagesPtr model_images{};
    CursorKind model_fallback = CursorKind::arrow;
    if ((*entry.model).model_cursor(model_images, model_fallback)) {
        static_cast<void>((*services).set_custom_cursor(model_images, scale, model_fallback));
        return;
    }
    const Control::Ptr captured = (*entry.model).captured_control();
    const Control::Ptr target = captured ? captured : (*entry.model).hit_test(position);
    static_cast<void>((*services).set_custom_cursor(target ? (*target).effective_cursor_images() : CursorImagesPtr{},
                                                    scale, target ? (*target).effective_cursor() : CursorKind::arrow));
}

void NativeWindow::pointer(PointerEvent event) {
    if (closed) {
        return;
    }
    const Point position = event.position;
    const PointerAction action = event.action;
    const PointerButton button = event.button;
    static_cast<void>(dispatch(std::move(event)));
    if (closed) {
        return;
    }
    if (action == PointerAction::down && button == PointerButton::secondary) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, position}));
    }
    if (closed) {
        return;
    }
    update_cursor(position);
}

void NativeWindow::touch(const touch_detail::TouchSampleAction action, const std::uint32_t contact, const Point local,
                         const Modifier modifiers, const std::uint64_t time_nanoseconds) {
    if (closed) {
        return;
    }
    touch_detail::TouchContactSample sample{};
    sample.pointer_id = contact;
    sample.kind = touch_detail::TouchContactKind::touch;
    sample.in_contact = action != touch_detail::TouchSampleAction::up;
    sample.position = local;
    sample.timestamp_nanoseconds = time_nanoseconds;
    // The rules' own measures: the surface has no desktop settings to
    // widen them.
    touch_detail::TouchSettings settings{};
    settings.gestures_requested = (*entry.model).gesture_input_requested();
    // A window a modal blocks settles nothing and gets none of the
    // contact's events; the rules still follow the contact.
    const bool blocked = runtime.desk.blocked(window_id);
    if (!blocked && touch_detail::touch_contact_settles(touch_tracker, action, sample)) {
        sample.touch_action = (*entry.model).settle_touch_action(local);
    }
    const touch_detail::TouchReport report =
        touch_detail::touch_sample(touch_tracker, settings, action, sample, modifiers);
    if (blocked) {
        if (report.ring_phase == touch_detail::TouchRingPhase::closed) {
            (*entry.model).close_touch_hold_ring();
        }
        return;
    }
    for (std::size_t index = 0U; index < report.pointer_count; ++index) {
        static_cast<void>(dispatch(report.pointers[index]));
        if (closed) {
            return;
        }
    }
    if (report.has_gesture) {
        static_cast<void>(dispatch(report.gesture));
        if (closed) {
            return;
        }
    }
    touch_detail::dispatch_touch_hold_ring(*entry.model, report);
    if (report.has_context) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
}

void NativeWindow::touch_hold_service(const std::uint64_t now_nanoseconds) {
    if (closed || !touch_tracker.hold.has_value() || now_nanoseconds < (*touch_tracker.hold).deadline_nanoseconds) {
        return;
    }
    const touch_detail::TouchReport report = touch_detail::touch_hold_elapsed(touch_tracker, now_nanoseconds);
    if (runtime.desk.blocked(window_id)) {
        return;
    }
    touch_detail::dispatch_touch_hold_ring(*entry.model, report);
    if (report.has_context && !closed) {
        static_cast<void>(dispatch(HostContextRequestEvent{ContextRequestOrigin::pointer, report.context_position}));
    }
}

HostWindowFrame NativeWindow::frame() const {
    HostWindowFrame result;
    result.content = content;
    const std::optional<Rect> outer = runtime.desk.outer(window_id);
    result.outer = outer.has_value() ? *outer : content;
    result.outer_measured = runtime.desk.framed(window_id);
    return result;
}

bool NativeWindow::has_compose_work() const noexcept {
    const bool work = !composed.empty() || !chrome_composed.empty() || raster_resized || chrome_resized;
    return work;
}

bool NativeWindow::wants_frames() const noexcept {
    // Live surfaces that are not resting, or display-paced motion and
    // animation timers (Window::wants_display_frames): either wants the
    // host's display frames, which also time the window (handle's frame
    // record). A fading invalidation overlay asks for them too.
    const bool live = (*entry.model).has_live_surface_presentations() && !live_idle;
    const bool fading = !overlay_drawn.empty();
    const bool wanted = !closed && (live || fading || (*entry.model).wants_display_frames());
    return wanted;
}

bool NativeWindow::overlay_fading() noexcept {
    if (overlay_drawn.empty()) {
        return false;
    }
    InvalidationOverlay* const overlay = (*entry.model).invalidation_overlay();
    const bool fading = overlay == nullptr || !(*overlay).empty();
    return fading;
}

void NativeWindow::compose_overlay(DamageRegion& screen, double slack) {
    overlay_composed = false;
    InvalidationOverlay* const overlay = (*entry.model).invalidation_overlay();
    if (overlay == nullptr && overlay_drawn.empty()) {
        return;
    }
    const std::uint32_t width = raster.pixel_width();
    const std::uint32_t height = raster.pixel_height();
    const void* const source = raster.pixels();
    if (source == nullptr || width == 0U || height == 0U) {
        return;
    }
    const InvalidationClock::time_point now = InvalidationClock::now();
    overlay_regions.clear();
    if (overlay != nullptr) {
        (*overlay).expire(now);
        (*overlay).fill_regions(scale, width, height, overlay_regions);
    }
    // The areas drawn now and at the last compose, in surface units.
    for (std::size_t pass = 0U; pass < 2U; ++pass) {
        const std::vector<DevicePixelRect>& regions = pass == 0U ? overlay_regions : overlay_drawn;
        for (std::size_t index = 0U; index < regions.size(); ++index) {
            const DevicePixelRect& region = regions[index];
            screen.add(Rect{content.x + static_cast<double>(region.left) / scale - slack,
                            content.y + static_cast<double>(region.top) / scale - slack,
                            static_cast<double>(region.right - region.left) / scale + 2.0 * slack,
                            static_cast<double>(region.bottom - region.top) / scale + 2.0 * slack});
        }
    }
    overlay_drawn.swap(overlay_regions);
    if (overlay == nullptr || overlay_drawn.empty()) {
        return;
    }
    // The whole raster into the scratch, then the outlines over it: the
    // overlay is a diagnostic, and a whole copy keeps every rectangle the
    // compose reads from the scratch consistent with the raster.
    const std::size_t row_bytes = raster.row_bytes();
    const std::size_t frame_bytes = row_bytes * static_cast<std::size_t>(height);
    if (overlay_scratch.size() != frame_bytes) {
        overlay_scratch.assign(frame_bytes, std::byte{0});
    }
    std::memcpy(overlay_scratch.data(), source, frame_bytes);
    InvalidationOverlayTarget target{};
    target.pixels = std::span<std::byte>(overlay_scratch);
    target.width = width;
    target.height = height;
    target.row_bytes = row_bytes;
    const DevicePixelRect whole{0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
    (*overlay).compose(target, scale, now, whole);
    overlay_composed = true;
}

// Every part of a window's turn may have its memory refused (the posted
// work, a layout, a bake's framebuffer, the raster's resize, the draw, a
// handler the posted work calls): a refused update first takes what the
// caches give back (Runtime::yield_caches_to_pressure) and is made again
// once, the whole window owed; refused again, its frame is dropped, not the
// run (degrade on refusal), and the window draws again at the next change.
void NativeWindow::update() {
    if (closed) {
        return;
    }
    if (!refused_while(*this, &NativeWindow::update_frame)) {
        return;
    }
    runtime.yield_caches_to_pressure();
    drop_refused_frame();
    if (closed) {
        return;
    }
    if (refused_while(*this, &NativeWindow::update_frame)) {
        drop_refused_frame();
        runtime.drop_refused_frames(refusal_text);
    }
}

void NativeWindow::update_frame() {
    if (attach_owed) {
        attach_session();
    }
    if (entry.options.dispatch_pending) {
        gui_forms::detail::call_out_held_relaying("surface.dispatch_pending", entry.options.dispatch_pending);
    }
    if (closed) {
        return;
    }
    static_cast<void>((*entry.model).drain_posted_work());
    static_cast<void>((*entry.model).poll_frame_schedule(std::chrono::steady_clock::now()));
    if (closed) {
        return;
    }
    // Step 3, collect, every turn: posted work and the frame schedule ran
    // above (a due timer fires and marks its control), and the live frames
    // are gathered. The collect leaves the Dirty marks and their stated
    // rectangles in the model; the draw records the marked controls and
    // takes the exact region, narrowing whole-control marks by comparison.
    // Gathered before the draw takes damage: a new frame beneath
    // an overlay damages the overlay's share, taken with the rest.
    const bool regions_taken = gather_live_frames();
    if (regions_taken) {
        live_region_lost = true;
    }
    // Step 4, draw, only while the surface can take a frame (no present
    // pending, the surface not inactive), as a native window system calls
    // WM_PAINT or drawRect: only when it can. Otherwise the marks wait in the
    // model, and the live frames taken this turn are not copied: their
    // areas are owed to the next draw, which paints them from the window.
    if (!runtime.surface_free()) {
        owe_live_regions();
        return;
    }
    if (chrome && visible) {
        bool resized = false;
        if ((*chrome).paint(chrome_composed, resized)) {
            chrome_resized = chrome_resized || resized;
        }
    }
    // The exact region: the take prepares the frame, recording each changed
    // control once over every mark since the last frame; then the scroll
    // copies the preparation made.
    const DamageRegion fresh = (*entry.model).take_damage();
    live_idle = (*entry.model).has_live_surface_presentations() && live_updates.empty() && fresh.empty();
    if (live_idle) {
        (*entry.model).set_live_surface_idle_waiting(true);
    }
    taken_copies.clear();
    (*entry.model).take_scroll_copies(taken_copies);
    for (std::size_t index = 0U; index < taken_copies.size(); ++index) {
        const ScrollCopy& copy = taken_copies[index];
        if (!damage.empty()) {
            damage = damage_after_scroll_copy(damage, copy.clip, copy.offset);
        }
        pending_copies.push_back(copy);
    }
    taken_copies.clear();
    for (std::size_t index = 0U; index < fresh.rectangles().size(); ++index) {
        damage.add(fresh.rectangles()[index]);
    }
    if (!pending_copies.empty()) {
        for (std::size_t index = 0U; index < live_regions.size(); ++index) {
            if (!live_regions[index].empty()) {
                live_regions[index] = live_updates[index].clip;
            }
        }
    }
    DamageRegion screen = damage;
    for (std::size_t index = 0U; index < live_regions.size(); ++index) {
        if (!live_regions[index].empty()) {
            screen.add(live_regions[index]);
        }
    }
    // The screen without the copies' clips, for the reference host scroll.
    screen_painted = screen;
    for (std::size_t index = 0U; index < pending_copies.size(); ++index) {
        screen.add(pending_copies[index].clip);
    }
    // A hidden or minimised window keeps its damage until it is shown, its
    // live frames' areas owed. A window waiting for its first frame draws;
    // the desk shows it after.
    if (!visible || !runtime.desk.paints(window_id) || screen.empty()) {
        owe_live_regions();
        return;
    }
    // A refused draw is update's to handle: tried again whole, else dropped.
    paint(screen, regions_taken);
}

void NativeWindow::owe_live_regions() {
    for (std::size_t index = 0U; index < live_regions.size(); ++index) {
        if (!live_regions[index].empty()) {
            damage.add(live_regions[index]);
        }
    }
    live_frames.clear();
}

void NativeWindow::drop_refused_frame() noexcept {
    // The raster's frame, if one was begun, is ended (its canvas state
    // restored; the next begin_frame resets it whole in any case).
    try {
        raster.end_frame();
    } catch (const std::exception&) {
    }
    live_frames.clear();
    pending_copies.clear();
    applied_copies.clear();
    applied_copy_clips.clear();
    copies_composable = false;
    // Nothing of the dropped frame is composed: the whole window is drawn
    // again first (so a refused compose does not retry at every frame).
    composed.clear();
    composed_painted.clear();
    composed_copies.clear();
    live_region_lost = true;
    // The whole window owed; a damage region that cannot grow now (memory
    // refused again) keeps what it holds, and the next draw that has memory
    // paints at least that.
    try {
        damage.add(Rect{0.0, 0.0, content.width, content.height});
    } catch (const std::exception&) {
    }
    drop_present();
}

void NativeWindow::paint(DamageRegion& screen, bool regions_taken) {
    const Size logical{content.width, content.height};
    const void* before = raster.pixels();
    const std::uint32_t before_width = raster.pixel_width();
    const std::uint32_t before_height = raster.pixel_height();
    raster.resize(logical, scale);
    // The raster's memory refused (SkiaRaster::replace_surface leaves no
    // surface rather than the old one at the old size): update handles it,
    // and the window draws again at the next change.
    if (raster.pixels() == nullptr && logical.width > 0.0 && logical.height > 0.0) {
        throw std::bad_alloc();
    }
    raster_resized = raster_resized || before != raster.pixels() || before_width != raster.pixel_width() ||
                     before_height != raster.pixel_height();
    static_cast<void>(raster.synchronize_images((*entry.model).image_resources()));
    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    raster.begin_frame(screen);
    applied_copy_clips.clear();
    applied_copies.clear();
    bool copies_applied = true;
    for (std::size_t index = 0U; index < pending_copies.size(); ++index) {
        const ScrollCopy& copy = pending_copies[index];
        if (copies_applied) {
            copies_applied = raster.scroll_copy(copy.clip, copy.offset);
        }
        applied_copy_clips.push_back(copy.clip);
        applied_copies.push_back(copy);
    }
    pending_copies.clear();
    if (!copies_applied) {
        for (std::size_t index = 0U; index < applied_copy_clips.size(); ++index) {
            damage.add(applied_copy_clips[index]);
        }
    }
    compose_live_frames();
    stxlib::Optional<PaintReceipt> receipt{};
    if (!damage.empty()) {
        receipt = (*entry.model).paint(raster, damage.rectangles());
        const std::span<const Rect> painted = damage.rectangles();
        for (std::size_t index = 0U; index < painted.size(); ++index) {
            screen.add(painted[index]);
            screen_painted.add(painted[index]);
        }
    }
    raster.end_frame();
    live_frames.clear();
    if (!damage.empty() && receipt.absent()) {
        for (std::size_t index = 0U; index < applied_copy_clips.size(); ++index) {
            damage.add(applied_copy_clips[index]);
        }
        return;
    }
    // The rectangles the next compose copies: the screen's, on whole device
    // pixels for the count.
    ComposeRects device{};
    const std::size_t count = surface_device_rects(screen.rectangles(), scale, raster.pixel_width(),
                                                   raster.pixel_height(), compose_rects(device));
    PresentedArea copied;
    for (std::size_t index = 0U; index < count; ++index) {
        const std::uint64_t columns = static_cast<std::uint64_t>(device[index].right - device[index].left);
        const std::uint64_t rows = static_cast<std::uint64_t>(device[index].bottom - device[index].top);
        copied.device_pixels += columns * rows;
    }
    copied.rectangles = count;
    // The copies this paint applied may be composed by moving the surface's
    // pixels only when nothing painted before them waits to be composed
    // (those rectangles are where the pixels were before the copies) and no
    // earlier copies wait either.
    const bool copied_now = copies_applied && !applied_copies.empty();
    if (copied_now) {
        copies_composable = composed.empty() && composed_copies.empty() && !raster_resized;
        composed_copies = applied_copies;
    } else if (!applied_copies.empty()) {
        copies_composable = false;
    }
    const std::span<const Rect> changed = screen.rectangles();
    for (std::size_t index = 0U; index < changed.size(); ++index) {
        composed.push_back(changed[index]);
    }
    const std::span<const Rect> painted_only = screen_painted.rectangles();
    for (std::size_t index = 0U; index < painted_only.size(); ++index) {
        composed_painted.push_back(painted_only[index]);
    }
    const std::uint64_t elapsed = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
    if (regions_taken) {
        live_region_lost = false;
    }
    // Held until the host takes the surface this frame is composed into
    // (Runtime::acknowledge_presents), as a native host acknowledges after
    // its window system has taken the pixels.
    hold_present(receipt, elapsed, copied);
    if (receipt.absent()) {
        return;
    }
    const std::span<const Rect> held_rects = damage.rectangles();
    for (std::size_t index = 0U; index < held_rects.size(); ++index) {
        held_present.painted.push_back(held_rects[index]);
    }
    // The raster holds the frame: what it painted is no longer owed.
    damage.clear();
    first_frame_drawn();
}

void NativeWindow::first_frame_drawn() {
    // The desk composes the layer from this turn's compose on; the window
    // is shown once the host has taken that compose.
    if (runtime.desk.frame_painted(window_id)) {
        held_present.first_frame = true;
    }
}

void NativeWindow::show_first_frame(const FirstFrameShowStep& step) {
    gui_forms::detail::log_first_frame_show("surface", step, first_show.snapshot());
    first_frame_shown();
}

void NativeWindow::poll_first_show(FrameTime now) {
    if (closed || !first_show.waiting()) {
        return;
    }
    const FirstFrameShowStep step = first_show.poll(now);
    if (!step.force_paint) {
        return;
    }
    // The ceiling passed without a first frame: the whole window is
    // damaged for this turn's draw (end_first_show_force).
    first_show_forcing = true;
    damage.add({0.0, 0.0, content.width, content.height});
}

void NativeWindow::end_first_show_force() {
    if (!first_show_forcing) {
        return;
    }
    first_show_forcing = false;
    if (closed || held_present.first_frame) {
        // Drawn: it shows at the acknowledgement, logged as slow.
        return;
    }
    // Still no frame (the paint failed, or the surface could not take one):
    // the layer is shown with its backdrop, and the window with it.
    const FirstFrameShowStep step = first_show.report_forced_paint_failed(FrameClock::now());
    static_cast<void>(runtime.desk.frame_painted(window_id));
    runtime.scene_changed();
    if (step.show) {
        show_first_frame(step);
    }
}

bool NativeWindow::gather_live_frames() {
    live_updates.clear();
    live_frames.clear();
    live_frame_sources.clear();
    live_regions.clear();
    live_frame_pixels.clear();
    live_frame_rectangles.clear();
    if (!(*entry.model).has_live_surface_presentations()) {
        return false;
    }
    live_updates = (*entry.model).take_live_surface_presentations();
    const bool regions_usable = !live_region_lost;
    bool regions_taken = false;
    std::vector<Rect> changed_regions;
    changed_regions.reserve(live_updates.size());
    for (std::size_t index = 0U; index < live_updates.size(); ++index) {
        const LiveSurfacePresentation& presentation = live_updates[index];
        std::size_t source = live_frames.size();
        for (std::size_t earlier = 0U; earlier < index; ++earlier) {
            if (live_updates[earlier].surface == presentation.surface) {
                source = live_frame_sources[earlier];
                break;
            }
        }
        if (source == live_frames.size()) {
            LiveSurfaceFrame taken{};
            if (presentation.surface) {
                taken = (*presentation.surface).acquire_for_presentation(this);
            }
            if (taken) {
                regions_taken = true;
            }
            Rect changed = presentation.clip;
            if (!taken) {
                changed = {};
            } else if (presentation.damage_limited && regions_usable) {
                changed = gui_forms::detail::live_damage_in_window(taken.damage(), presentation.destination,
                                                                   taken.width(), taken.height(), scale);
            }
            live_frames.push_back(std::move(taken));
            changed_regions.push_back(changed);
            live_frame_pixels.push_back(0U);
            live_frame_rectangles.push_back(0U);
        }
        live_frame_sources.push_back(source);
        live_regions.push_back(Rect{});
        const Rect changed = changed_regions[source];
        const bool framed = static_cast<bool>(live_frames[source]);
        const Rect region = presentation.damage_limited && regions_usable
                                ? (framed ? presentation.copy_region(changed) : Rect{})
                                : (changed.empty() ? Rect{} : presentation.clip);
        if (region.empty()) {
            continue;
        }
        if (live_frames[source].opaque()) {
            live_regions[index] = region;
        } else {
            damage.add(region);
        }
        const Rect aligned = gui_forms::detail::align_damage_outward(region, scale);
        const std::uint64_t columns =
            static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(aligned.width * scale));
        const std::uint64_t rows =
            static_cast<std::uint64_t>(stxlib::round_to_i64_saturated(aligned.height * scale));
        live_frame_pixels[source] += columns * rows;
        ++live_frame_rectangles[source];
    }
    return regions_taken;
}

void NativeWindow::compose_live_frames() {
    live_reported.clear();
    for (std::size_t index = 0U; index < live_regions.size(); ++index) {
        const Rect region = live_regions[index];
        if (region.empty()) {
            continue;
        }
        raster.save();
        raster.clip_rect(region);
        const bool drawn = raster.draw_live_surface_frame(live_frames[live_frame_sources[index]],
                                                          live_updates[index].destination, scale);
        raster.restore();
        if (drawn) {
            (*entry.model).note_live_surface_presented(live_updates[index], region);
            report_live_shown(live_frame_sources[index]);
            continue;
        }
        live_regions[index] = {};
        damage.add(region);
    }
}

// Reports a live frame the compose showed to its surface, once per source
// per tick, with the window's display timing (Window::
// report_live_surface_shown): the surface's producer paces to the window's
// frame source.
void NativeWindow::report_live_shown(std::size_t source) {
    if (source >= live_frames.size() || !live_frames[source]) {
        return;
    }
    if (live_reported.size() < live_frames.size()) {
        live_reported.resize(live_frames.size(), false);
    }
    if (live_reported[source]) {
        return;
    }
    live_reported[source] = true;
    for (std::size_t index = 0U; index < live_updates.size(); ++index) {
        if (live_frame_sources[index] != source || !live_updates[index].surface) {
            continue;
        }
        (*entry.model).report_live_surface_shown(*live_updates[index].surface, live_frames[source].generation());
        return;
    }
}

void NativeWindow::hold_present(const stxlib::Optional<PaintReceipt>& receipt, std::uint64_t elapsed,
                                PresentedArea copied) {
    std::uint64_t live_pixels = 0U;
    std::uint64_t live_frames_copied = 0U;
    for (std::size_t index = 0U; index < live_frame_rectangles.size(); ++index) {
        if (live_frame_rectangles[index] == 0U) {
            continue;
        }
        live_pixels += live_frame_pixels[index];
        ++live_frames_copied;
    }
    if (live_pixels > copied.device_pixels) {
        live_pixels = copied.device_pixels;
    }
    // A frame still held (its present failed, or the surface was refused)
    // is superseded: this paint's receipt is newer, and the live frames
    // both copied reach the screen with this one.
    held_present.held = true;
    std::uint64_t live_elapsed = elapsed;
    if (receipt.present()) {
        PresentedArea retained;
        retained.device_pixels = copied.device_pixels - live_pixels;
        retained.rectangles = copied.rectangles;
        retained.copy_nanoseconds = copied.copy_nanoseconds;
        live_elapsed = copied.device_pixels == 0U
                           ? 0U
                           : static_cast<std::uint64_t>(static_cast<double>(elapsed) *
                                                        static_cast<double>(live_pixels) /
                                                        static_cast<double>(copied.device_pixels));
        held_present.receipt = receipt;
        held_present.elapsed = elapsed - live_elapsed;
        held_present.retained = retained;
    }
    held_present.live_duration = live_frames_copied == 0U ? 0U : live_elapsed / live_frames_copied;
    for (std::size_t index = 0U; index < live_frame_rectangles.size(); ++index) {
        if (live_frame_rectangles[index] == 0U) {
            continue;
        }
        PresentedArea live;
        live.device_pixels = live_frame_pixels[index];
        live.rectangles = live_frame_rectangles[index];
        held_present.live.push_back(live);
    }
    live_frame_rectangles.clear();
}

void NativeWindow::acknowledge_present() {
    if (closed || !held_present.held) {
        return;
    }
    HeldPresent held = std::move(held_present);
    held_present = HeldPresent{};
    bool acknowledged = false;
    if (held.receipt.present()) {
        acknowledged = (*entry.model).notify_presented(*held.receipt.value(), held.elapsed, held.retained);
    }
    for (std::size_t index = 0U; index < held.live.size(); ++index) {
        (*entry.model).notify_live_presented(held.live_duration, held.live[index]);
    }
    if (held.receipt.present() && !acknowledged) {
        // Refused: a receipt the model already counts as presented is
        // shown; any other (a new surface epoch since the draw) leaves what
        // it painted to the next draw.
        const PaintLeaseSnapshot lease = (*entry.model).paint_lease_snapshot();
        const bool shown = lease.surface_epoch == (*held.receipt.value()).surface_epoch &&
                           lease.presented_revision == (*held.receipt.value()).rendered_revision;
        if (!shown) {
            for (std::size_t index = 0U; index < held.painted.size(); ++index) {
                damage.add(held.painted[index]);
            }
        }
    }
    if (held.first_frame && !closed) {
        const FirstFrameShowStep step = first_show.report_frame_presented(FrameClock::now());
        show_first_frame(step);
    }
}

void NativeWindow::drop_present() noexcept {
    // A first frame stays owed: the desk shows the layer already, and the
    // window is shown at the next acknowledgement.
    const bool first_frame = held_present.first_frame;
    held_present = HeldPresent{};
    held_present.held = first_frame;
    held_present.first_frame = first_frame;
}

// ---------------------------------------------------------------------------
// Runtime

Runtime::Runtime(SurfaceHost& surface_host, std::shared_ptr<gui_forms::detail::BundledFontSet> run_fonts)
    : host(surface_host), queue(surface_host.input()), fonts(std::move(run_fonts)),
      wake_line(gui_forms::detail::make_library_shared<WakeLine>(surface_host.input())),
      actions(gui_forms::detail::make_library_shared<ActionQueue>(wake_line)) {
    const SurfaceHostStart start = host.start();
    extent = Size{std::max(1.0, start.extent.width), std::max(1.0, start.extent.height)};
    scale = std::isfinite(start.scale) && start.scale > 0.0 ? start.scale : 1.0;
    desk.set_extent(extent);
    desk.set_primary_framed(start.primary_framed);
    layers_.reserve(4U * HostWindowing::maximum_windows + 1U);
    device_rects_.reserve(compose_rect_room);
    present_rects_.reserve(compose_rect_room);
    policy_ = host.presentation_policy();
    running_runtime.store(this, std::memory_order_release);
}

SurfaceCacheBytes surface_cache_bytes() noexcept {
    SurfaceCacheBytes bytes{};
    Runtime* const running = running_runtime.load(std::memory_order_acquire);
    if (running == nullptr) {
        return bytes;
    }
    const std::vector<std::shared_ptr<NativeWindow>>& windows = (*running).windows;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        const NativeWindow& window = *windows[index];
        if (!window.entry.model) {
            continue;
        }
        const RasterCacheStatistics held = (*window.entry.model).engine_parts().cache_statistics();
        bytes.part_rasters = bytes.part_rasters + held.bytes;
        bytes.finish_tiles = bytes.finish_tiles + held.finish_tile_bytes;
        bytes.shared_bakes = bytes.shared_bakes + held.shared_bytes;
    }
    return bytes;
}

HostCapabilities Runtime::capabilities() const {
    HostCapabilities report = host.capabilities();
    report.available = report.available | HostCapability::reference_presentation | HostCapability::direct_buffers;
    if (policy_.host_scroll) {
        report.available = report.available | HostCapability::host_scroll;
    }
    return report;
}

// Closing calls application code (closed callbacks) and copies the list:
// from the destructor it goes through the fail-fast gate, so an exception is
// reported and ends the process (STXC A5, class (b)).
Runtime::~Runtime() {
    Runtime* expected = this;
    static_cast<void>(running_runtime.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel));
    gui_forms::detail::call_failing_fast("surface_manager.runtime_end", &Runtime::close_windows, *this);
    // The host's surface is its own, so nothing it may still read goes with
    // the windows.
    windows.clear();
    // Every wake handed out ends here, before the host's queue can go.
    (*wake_line).revoke();
}

void Runtime::close_windows() {
    // A copy: a closed callback may open a replacement window.
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    // Newest first.
    for (std::vector<std::shared_ptr<NativeWindow>>::const_reverse_iterator at = snapshot.rbegin();
         at != snapshot.rend(); ++at) {
        (**at).close(HostCloseReason::application, true);
    }
}

std::shared_ptr<NativeWindow> Runtime::add(SurfaceApplicationWindow entry, HostWindowId window_id, Rect content,
                                           bool initial) {
    const std::shared_ptr<NativeWindow> window =
        gui_forms::detail::make_library_shared<NativeWindow>(*this, std::move(entry), window_id, content, initial);
    windows.push_back(window);
    try {
        (*window).attach();
    } catch (const std::exception&) {
        // A window whose attach failed is not the run's: open retires its
        // id and layer, and nothing turns over it.
        (*window).closed = true;
        windows.pop_back();
        throw;
    }
    scene_request_.request();
    return window;
}

NativeWindow* Runtime::window(HostWindowId window_id) noexcept {
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        NativeWindow& candidate = *windows[index];
        if (!candidate.closed && candidate.window_id == window_id) {
            return &candidate;
        }
    }
    return nullptr;
}

bool Runtime::primary_open() const noexcept {
    bool open = false;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        const NativeWindow& candidate = *windows[index];
        if (!candidate.closed && candidate.initial && is_primary(candidate.entry)) {
            open = true;
        }
    }
    return open;
}

NativeWindow* Runtime::keyboard_window() noexcept {
    NativeWindow* found = window(desk.active());
    if (found != nullptr && desk.blocked((*found).window_id)) {
        found = nullptr;
    }
    return found;
}

void Runtime::activation_moved(HostWindowId before) {
    const HostWindowId after = desk.active();
    scene_request_.request();
    if (before == after) {
        return;
    }
    // A capsule the keyboard held, or one armed, belongs to the window that
    // lost the keyboard.
    const HostWindowId held = capsule.window();
    if (held.valid() && held != after && (capsule.keyboard() || capsule.arm() != WindowCapsuleArm::idle)) {
        forget_capsule(held);
    }
    NativeWindow* lost = window(before);
    if (lost != nullptr) {
        (*lost).set_active(false);
    }
    NativeWindow* gained = window(after);
    if (gained != nullptr) {
        (*gained).set_active(true);
    }
}

void Runtime::activate(HostWindowId target, bool takes_focus) {
    const HostWindowId before = desk.active();
    const HostWindowId after = desk.activate(target, takes_focus);
    scene_request_.request();
    if (before == after) {
        NativeWindow* same = window(after);
        if (same != nullptr) {
            (*same).set_active(true);
        }
        return;
    }
    activation_moved(before);
}

void Runtime::activate_topmost() {
    const HostWindowId before = desk.active();
    static_cast<void>(desk.activate_topmost());
    activation_moved(before);
}

bool Runtime::minimize_window(HostWindowId target) {
    NativeWindow* found = window(target);
    if (found == nullptr) {
        return false;
    }
    const HostWindowId before = desk.active();
    if (!desk.minimize(target)) {
        return false;
    }
    if (pressed_window.valid() && !desk.shown(pressed_window)) {
        pressed_window = {};
    }
    forget_capsule(target);
    activation_moved(before);
    static_cast<void>((*found).dispatch(HostOcclusionEvent{true}));
    if (windowing && (*windowing).live(target)) {
        (*windowing).report_minimized(target, true);
    }
    return true;
}

bool Runtime::maximize_window(HostWindowId target) {
    NativeWindow* found = window(target);
    if (found == nullptr || !desk.maximize(target)) {
        return false;
    }
    const std::optional<Rect> placed = desk.content(target);
    if (placed.has_value()) {
        (*found).apply_content(*placed);
    }
    (*found).refresh_chrome();
    scene_request_.request();
    return true;
}

bool Runtime::restore_window(HostWindowId target) {
    NativeWindow* found = window(target);
    if (found == nullptr) {
        return false;
    }
    const bool was_minimized = desk.state(target) == SurfaceWindowState::minimized;
    if (!desk.restore(target)) {
        return false;
    }
    const std::optional<Rect> placed = desk.content(target);
    if (placed.has_value()) {
        (*found).apply_content(*placed);
    }
    (*found).refresh_chrome();
    scene_request_.request();
    if (was_minimized) {
        static_cast<void>((*found).dispatch(HostOcclusionEvent{host_hidden}));
        if (windowing && (*windowing).live(target)) {
            (*windowing).report_minimized(target, false);
        }
        activate(target, true);
    }
    return true;
}

bool Runtime::toggle_maximized(HostWindowId target) {
    // A tiled window maximises; a maximised one restores.
    const SurfaceWindowState state = desk.state(target);
    const bool changed = state == SurfaceWindowState::maximized ? restore_window(target) : maximize_window(target);
    return changed;
}

void Runtime::show_cursor(CursorKind cursor) {
    if (host.draws_cursor()) {
        host.set_cursor(cursor);
        return;
    }
    if (cursor == cursor_kind_) {
        return;
    }
    cursor_kind_ = cursor;
    scene_request_.request();
}

void Runtime::damage_surface() noexcept {
    // Growing the damage list can only run out of memory: a refusal, noted
    // for the turn (which drops the frames and draws the whole surface
    // again); anything else is a defect, stopped at the gate.
    const Rect whole{0.0, 0.0, extent.width, extent.height};
    gui_forms::detail::call_refusing_fast("surface.damage_surface", &DamageRegion::add, surface_damage_, whole);
    scene_request_.request();
}

namespace {

// A closed runtime window: one reclaim lets go of.
struct ClosedRuntimeWindow final {
    bool operator()(const std::shared_ptr<NativeWindow>& window) const noexcept {
        return !(*window).initial && (*window).closed;
    }
};

// A window placed with the host and gone since.
struct GonePlacement final {
    Runtime& runtime;

    bool operator()(const HostWindowId placed) const noexcept { return runtime.window(placed) == nullptr; }
};

} // namespace

void Runtime::reclaim() {
    // The host never reads a window's raster (the surface holds copies), so
    // a closed runtime window goes at once.
    // Newest first, one at a time. Each window leaves the list before it is
    // let go of, so its destructor finds the list whole; the search starts
    // again from the newest, since that destructor may change the list.
    while (true) {
        const std::vector<std::shared_ptr<NativeWindow>>::reverse_iterator found =
            std::find_if(windows.rbegin(), windows.rend(), ClosedRuntimeWindow{});
        if (found == windows.rend()) {
            break;
        }
        const std::shared_ptr<NativeWindow> closing = std::move(*found);
        windows.erase(std::next(found).base());
        scene_request_.request();
    }
}

std::optional<std::chrono::steady_clock::time_point> Runtime::next_deadline(bool& immediate) {
    bool work = scene_request_.pending();
    for (std::size_t index = 0U; index < windows.size() && !work; ++index) {
        if ((*windows[index]).has_compose_work()) {
            work = true;
        }
    }
    immediate = work && !present_pending_ && !surface_inactive_;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    // The windows' wakes are armed whether or not a present is pending, as
    // a native host's timers run between its draws: a due timer fires and
    // its damage waits for the next draw.
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        const NativeWindow& candidate = *windows[index];
        if (candidate.closed) {
            continue;
        }
        // A waiting first show's ceiling is one more wake.
        const stxlib::Optional<FrameTime> ceiling = candidate.first_show.deadline();
        if (ceiling.present() && (!deadline.has_value() || *ceiling.value() < *deadline)) {
            deadline = *ceiling.value();
        }
        const stxlib::Optional<FrameTime> wake = (*candidate.entry.model).next_wake();
        if (wake.absent()) {
            continue;
        }
        const FrameTime armed = *wake.value();
        if (!deadline.has_value() || armed < *deadline) {
            deadline = armed;
        }
    }
    // A touch hold coming due (the ring completes, the context menu opens).
    const std::optional<std::chrono::steady_clock::time_point> hold = touch_deadline();
    if (hold.has_value() && (!deadline.has_value() || *hold < *deadline)) {
        deadline = hold;
    }
    // A draw owed after a refused frame (drop_refused_frames).
    if (refusal_retry_.has_value() && (!deadline.has_value() || *refusal_retry_ < *deadline)) {
        deadline = refusal_retry_;
    }
    // The capsule's animation, only while it runs.
    if (capsule.animating()) {
        const std::chrono::steady_clock::time_point frame = std::chrono::steady_clock::now() + capsule_frame_interval;
        if (!deadline.has_value() || frame < *deadline) {
            deadline = frame;
        }
    }
    return deadline;
}

namespace {

// Takes a pending answer off the runtime's list on every exit from its
// wait, a nested turn that throws included: the list never keeps the
// address of a frame that is gone (audit R-026). The erase allocates
// nothing.
class PendingDialogEntry final {
public:
    PendingDialogEntry(std::vector<PendingDialog*>& dialogs, PendingDialog& pending)
        : dialogs_(dialogs), pending_(pending) {
        dialogs_.push_back(&pending_);
    }
    PendingDialogEntry(const PendingDialogEntry&) = delete;
    PendingDialogEntry& operator=(const PendingDialogEntry&) = delete;
    PendingDialogEntry(PendingDialogEntry&&) = delete;
    PendingDialogEntry& operator=(PendingDialogEntry&&) = delete;
    ~PendingDialogEntry() {
        // The newest entry for this dialog.
        const std::vector<PendingDialog*>::reverse_iterator found =
            std::find(dialogs_.rbegin(), dialogs_.rend(), &pending_);
        if (found != dialogs_.rend()) {
            dialogs_.erase(std::next(found).base());
        }
    }

private:
    std::vector<PendingDialog*>& dialogs_;
    PendingDialog& pending_;
};

} // namespace

PendingDialog Runtime::wait_for_dialog(std::uint64_t ticket) {
    PendingDialog pending{};
    pending.ticket = ticket;
    {
        const PendingDialogEntry entry(dialogs_, pending);
        while (!pending.done && !quitting && primary_open()) {
            step();
        }
    }
    if (!pending.done) {
        pending.outcome = SurfaceDialogOutcome::cancelled;
    }
    return pending;
}

void Runtime::step() {
    // In turns no turn may begin inside another: a nested loop (a modal
    // window's, a dialog's) would never return to the host that makes them.
    if (turns && step_depth_ > 0U) {
        gui_forms::detail::fail_fast("surface.nested_loop",
                                     "a modal window or dialog runs a nested loop, which a host that runs the window "
                                     "manager in turns (the static web build) cannot run");
    }
    ++step_depth_;
    struct DepthEnd final {
        std::uint32_t& depth;
        explicit DepthEnd(std::uint32_t& counted) noexcept : depth(counted) {}
        DepthEnd(const DepthEnd&) = delete;
        DepthEnd& operator=(const DepthEnd&) = delete;
        DepthEnd(DepthEnd&&) = delete;
        DepthEnd& operator=(DepthEnd&&) = delete;
        ~DepthEnd() { --depth; }
    } depth_end{step_depth_};
    bool immediate = false;
    const std::optional<std::chrono::steady_clock::time_point> deadline = next_deadline(immediate);
    std::optional<std::chrono::steady_clock::time_point> wait = deadline;
    // Records an outer turn took and has not handled yet (a nested loop
    // began under one of them) are handled now, so nothing waits for them.
    // In turns nothing waits: the host makes the next turn when it is owed.
    if (immediate || !records_.empty() || turns) {
        wait = std::chrono::steady_clock::now();
    }
    static_cast<void>(queue.take(records_, wait));
    // The geometry records a refusal left owed go first, before the newer
    // records (handle_refusing).
    while (!owed_records_.empty()) {
        records_.push_front(std::move(owed_records_.back()));
        owed_records_.pop_back();
    }
    // The queued show, hide, close and full-screen requests.
    std::deque<Action> queued;
    {
        const stxlib::ScopedLock guard((*actions).mutex);
        queued.swap((*actions).pending);
    }
    for (std::size_t index = 0U; index < queued.size(); ++index) {
        const std::shared_ptr<NativeWindow> target = queued[index].window.lock();
        if (target) {
            (*target).action(queued[index].kind);
        }
    }
    // One record is the native callback of this loop: application code runs
    // under it, so it goes through the fail-fast boundary. Records are taken
    // off the member queue one at a time: a nested turn (a modal loop, a
    // dialog) begun under one continues with the records behind it, in
    // order, and its newer records join behind those. Taking the batch into
    // a local once left them waiting, a presented record among them, until
    // the nested loop ended (A-gf-host-02-F3).
    while (!records_.empty()) {
        SurfaceInputRecord record = std::move(records_.front());
        records_.pop_front();
        gui_forms::detail::call_failing_fast("surface.input_record", &Runtime::handle_refusing, *this, record);
    }
    // A touch hold's work may have its memory refused: noted for the turn.
    gui_forms::detail::call_refusing_fast("surface.touch_hold", &Runtime::service_touch_holds, *this);
    advance_capsule();
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    const FrameTime now = FrameClock::now();
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        (*snapshot[index]).poll_first_show(now);
    }
    // Levels a refused delivery left owed (set_visible, set_active): sent
    // again, behind the fail-fast boundary, as a record's are.
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        NativeWindow& candidate = *snapshot[index];
        if (candidate.occlusion_owed || candidate.activation_owed) {
            gui_forms::detail::call_refusing_fast("surface.owed_reports", &NativeWindow::settle_owed_reports,
                                                  candidate);
        }
    }
    // Collect every window, and draw those with damage while the surface
    // can take a frame (NativeWindow::update).
    bool wanted = false;
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        NativeWindow& candidate = *snapshot[index];
        candidate.update();
        if (candidate.wants_frames()) {
            wanted = true;
        }
    }
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        (*snapshot[index]).end_first_show_force();
    }
    if (wanted != frames_wanted_) {
        frames_wanted_ = wanted;
        host.want_frames(wanted);
    }
    // Compose and present, then acknowledge: a host that took the surface
    // at once (or a compose that handed it nothing) shows the drawn frames
    // now; a pending present waits for the presented record; a kept frame
    // waits for a later present.
    // A compose whose memory is refused drops the frame in every window
    // (degrade on refusal); the run goes on and draws again.
    // Refused, the caches give back what they hold first and the compose is
    // tried once more, over every window whole (prepare_compose_retry).
    ComposeResult composed = ComposeResult::nothing;
    bool refused = false;
    try {
        composed = compose();
    } catch (const std::bad_alloc&) {
        yield_caches_to_pressure();
        prepare_compose_retry();
        try {
            composed = compose();
        } catch (const std::bad_alloc& error) {
            refused = true;
            drop_refused_frames(error.what());
        }
    }
    if (!refused && (composed == ComposeResult::presented || composed == ComposeResult::nothing)) {
        acknowledge_presents();
    }
    // A frame handed to the host ends a run of refusals.
    if (!refused && (composed == ComposeResult::presented || composed == ComposeResult::pending)) {
        note_frame_drawn();
    }
    place_input();
}

void Runtime::yield_caches_to_pressure() noexcept {
    ++pressure_yields_;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        NativeWindow& window = *windows[index];
        if (window.entry.model) {
            gui_forms::detail::SurfaceFrameAccess::yield_caches_to_pressure(*window.entry.model);
        }
    }
    // stx_skia's resource cache (decoded images, mipmaps, masks) is made
    // again from what the windows draw.
    gui_forms::render::purge_skia_caches();
}

void Runtime::prepare_compose_retry() noexcept {
    // Every window's raster is shown whole again, so nothing a refused
    // compose took from the windows (their rectangles, their copies) is
    // owed by name; the rasters hold what was drawn.
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        NativeWindow& window = *windows[index];
        window.composed_copies.clear();
        window.copies_composable = false;
        window.raster_resized = true;
    }
    try {
        surface_damage_.add(Rect{0.0, 0.0, extent.width, extent.height});
    } catch (const std::exception&) {
    }
    scene_request_.request();
}

void Runtime::drop_refused_frames(const char* const what) noexcept {
    constexpr std::chrono::milliseconds refusal_first_wait{100};
    constexpr std::chrono::milliseconds refusal_longest_wait{3200};
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        (*windows[index]).drop_refused_frame();
    }
    scene_request_.request();
    ++refused_frames_;
    const bool first = !refusal_retry_.has_value();
    if (first) {
        refusal_wait_ = refusal_first_wait;
    } else if (refusal_wait_ < refusal_longest_wait) {
        refusal_wait_ = refusal_wait_ * 2;
    }
    refusal_retry_ = std::chrono::steady_clock::now() + refusal_wait_;
    // Said once per distinct refused size (with the fixed region), or once
    // per run of refusals (without it, where the size is not known).
    std::size_t refused = 0U;
    bool say = first;
#if defined(STXLIB_MINMALLOCPP_FIXED_REGION)
    const stxlib::FixedRegionUsage usage = stxlib::fixed_region_usage();
    refused = usage.refused_last;
    // The sizes said so far: refused_sizes_said_ never passes the table.
    const std::span<const std::size_t> said = std::span<const std::size_t>(refused_sizes_).first(refused_sizes_said_);
    say = std::find(said.begin(), said.end(), refused) == said.end();
    if (say && refused_sizes_said_ == refused_sizes_.size()) {
        ++refused_sizes_unsaid_;
        say = false;
    } else if (say) {
        refused_sizes_[refused_sizes_said_] = refused;
        ++refused_sizes_said_;
    }
#endif
    if (!say) {
        return;
    }
    try {
        std::string text = "GUI.Forms surface window manager: a frame was dropped, its memory refused (";
        text += what == nullptr ? std::string_view{} : std::string_view(what);
        text += ")";
#if defined(STXLIB_MINMALLOCPP_FIXED_REGION)
        constexpr double mebibyte = 1024.0 * 1024.0;
        // The allocator records the size it refused; a refused reservation
        // (a window raster's growable block) records none, and no size is
        // said for it.
        text += ": ";
        if (refused != 0U) {
            text += "a request of ";
            append_real(text, static_cast<double>(refused) / mebibyte);
            text += " MiB, ";
        }
        text += "with ";
        append_real(text, static_cast<double>(usage.in_use) / mebibyte);
        text += " MiB of the block's ";
        append_real(text, static_cast<double>(usage.budget) / mebibyte);
        text += " MiB in use (peak ";
        append_real(text, static_cast<double>(usage.in_use_peak) / mebibyte);
        text += " MiB)";
#endif
        text += "; the windows are drawn again in ";
        append_count(text, static_cast<std::uint64_t>(refusal_wait_.count()));
        text += " ms, then at longer waits while memory stays refused";
        report_line(text);
    } catch (const std::exception&) {
    }
    static_cast<void>(refused);
}

void Runtime::note_frame_drawn() noexcept {
    refusal_retry_.reset();
    refusal_wait_ = std::chrono::milliseconds{0};
}

std::optional<std::chrono::milliseconds> Runtime::turn_wait() {
    bool immediate = false;
    const std::optional<std::chrono::steady_clock::time_point> deadline = next_deadline(immediate);
    if (immediate || !records_.empty()) {
        return std::chrono::milliseconds{0};
    }
    if (!deadline.has_value()) {
        return std::nullopt;
    }
    const std::chrono::steady_clock::duration left = *deadline - std::chrono::steady_clock::now();
    if (left <= std::chrono::steady_clock::duration::zero()) {
        return std::chrono::milliseconds{0};
    }
    // Rounded up, so the turn never comes before its deadline.
    const std::chrono::milliseconds wait = std::chrono::ceil<std::chrono::milliseconds>(left);
    return wait;
}

void Runtime::acknowledge_presents() {
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        (*snapshot[index]).acknowledge_present();
    }
}

void Runtime::drop_presents() noexcept {
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        (*windows[index]).drop_present();
    }
}

Rect Runtime::cursor_rect() const noexcept {
    if (host.draws_cursor() || !cursor_inside_ || cursor_sprite_.width == 0U) {
        return Rect{};
    }
    const Rect rect{pointer_position.x - static_cast<double>(cursor_sprite_.hotspot_x) / scale,
                    pointer_position.y - static_cast<double>(cursor_sprite_.hotspot_y) / scale,
                    static_cast<double>(cursor_sprite_.width) / scale,
                    static_cast<double>(cursor_sprite_.height) / scale};
    return rect;
}

// The surface's damage since the last compose: the scene's differences
// (layers moved, sized, restacked, shown, hidden or changed state; tabs
// changed), each shown window's painted rectangles, its strip's, and the
// drawn cursor's old and new places.
void Runtime::gather_damage() {
    desk.scene(quads_);
    desk.tabs(tabs_);
    const std::size_t count = std::max(quads_.size(), composed_quads_.size());
    for (std::size_t index = 0U; index < count; ++index) {
        const bool before = index < composed_quads_.size();
        const bool now = index < quads_.size();
        if (before && now && composed_quads_[index] == quads_[index]) {
            continue;
        }
        if (before) {
            surface_damage_.add(composed_quads_[index].outer);
        }
        if (now) {
            surface_damage_.add(quads_[index].outer);
        }
    }
    bool tabs_changed = tabs_.size() != composed_tabs_.size();
    for (std::size_t index = 0U; index < tabs_.size() && !tabs_changed; ++index) {
        tabs_changed = tabs_[index].window != composed_tabs_[index].window ||
                       tabs_[index].bounds != composed_tabs_[index].bounds;
    }
    const SurfaceFrameTheme& theme = desk.theme();
    const Rect tab_band{0.0, extent.height - theme.tab_height - 2.0 * theme.tab_gap, extent.width,
                        theme.tab_height + 2.0 * theme.tab_gap};
    if (tabs_changed) {
        surface_damage_.add(tab_band);
    }
    // A window's rectangles land a device pixel either way of where its
    // logical origin rounds, so they are widened by one.
    const double slack = 1.0 / scale;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        NativeWindow& candidate = *windows[index];
        if (candidate.closed || !desk.shown(candidate.window_id)) {
            if (candidate.chrome && !candidate.chrome_composed.empty() && !candidate.closed &&
                desk.state(candidate.window_id) == SurfaceWindowState::minimized) {
                surface_damage_.add(tab_band);
            }
            candidate.chrome_composed.clear();
            continue;
        }
        const Rect client = candidate.content;
        // A window whose scroll copies may move the surface's pixels
        // (reference host scroll) gives its painted rectangles without the
        // copies' clips, apart from the rest, for compose to decide.
        const bool scrolling = policy_.host_scroll && candidate.copies_composable &&
                               !candidate.composed_copies.empty() && !candidate.raster_resized;
        if (candidate.raster_resized) {
            surface_damage_.add(client);
        } else if (scrolling) {
            scrolling_.push_back(&candidate);
            for (std::size_t rect = 0U; rect < candidate.composed_painted.size(); ++rect) {
                const Rect local = candidate.composed_painted[rect];
                scrolling_damage_.add(Rect{client.x + local.x - slack, client.y + local.y - slack,
                                           local.width + 2.0 * slack, local.height + 2.0 * slack});
            }
        } else {
            for (std::size_t rect = 0U; rect < candidate.composed.size(); ++rect) {
                const Rect local = candidate.composed[rect];
                surface_damage_.add(Rect{client.x + local.x - slack, client.y + local.y - slack,
                                         local.width + 2.0 * slack, local.height + 2.0 * slack});
            }
        }
        candidate.compose_overlay(surface_damage_, slack);
        candidate.composed.clear();
        candidate.composed_painted.clear();
        if (!scrolling) {
            candidate.composed_copies.clear();
            candidate.copies_composable = false;
        }
        candidate.raster_resized = false;
        if (candidate.chrome) {
            const std::optional<Rect> outer = desk.outer(candidate.window_id);
            const double strip_top = outer.has_value() ? (*outer).y + theme.border_width : client.y;
            if (candidate.chrome_resized) {
                surface_damage_.add(Rect{client.x, strip_top, client.width, client.y - strip_top});
            } else {
                for (std::size_t rect = 0U; rect < candidate.chrome_composed.size(); ++rect) {
                    const Rect local = candidate.chrome_composed[rect];
                    surface_damage_.add(Rect{client.x + local.x - slack, strip_top + local.y - slack,
                                             local.width + 2.0 * slack, local.height + 2.0 * slack});
                }
            }
            candidate.chrome_composed.clear();
            candidate.chrome_resized = false;
        }
    }
    // The capsule's snap preview.
    const Rect snap = snap_preview_rect();
    if (snap != snap_composed_) {
        if (!snap_composed_.empty()) {
            surface_damage_.add(snap_composed_);
        }
        if (!snap.empty()) {
            surface_damage_.add(snap);
        }
    }
    // The drawn cursor: a new sprite when its kind or the scale changed.
    if (!host.draws_cursor()) {
        const std::uint32_t factor = static_cast<std::uint32_t>(std::max(1.0, std::round(scale)));
        if (cursor_sprite_.width == 0U || cursor_sprite_kind_ != cursor_kind_ || cursor_sprite_factor_ != factor) {
            surface_cursor_sprite(cursor_kind_, factor, cursor_sprite_);
            cursor_sprite_kind_ = cursor_kind_;
            cursor_sprite_factor_ = factor;
        }
        const Rect now = cursor_rect();
        if (now != cursor_composed_) {
            if (!cursor_composed_.empty()) {
                surface_damage_.add(cursor_composed_);
            }
            if (!now.empty()) {
                surface_damage_.add(now);
            }
        }
    }
}

// The scene back to front, in device pixels: each layer's edge, title strip
// and client raster, then the tabs, then the drawn cursor.
void Runtime::build_layers() {
    layers_.clear();
    const SurfaceFrameTheme& theme = desk.theme();
    for (std::size_t index = 0U; index < quads_.size(); ++index) {
        const SurfaceDeskQuad& quad = quads_[index];
        NativeWindow* found = window(quad.window);
        if (found == nullptr || (*found).raster.pixels() == nullptr) {
            continue;
        }
        const NativeWindow& target = *found;
        if (quad.framed) {
            layers_.push_back(
                solid_layer(device_rect(quad.outer, scale), quad.active ? theme.border_active : theme.border_inactive));
            if (target.chrome && (*target.chrome).raster().pixels() != nullptr) {
                const std::int32_t left = device_coordinate(quad.content.x, scale);
                const std::int32_t top = device_coordinate(quad.outer.y + theme.border_width, scale);
                SurfaceComposeLayer strip = image_layer((*target.chrome).raster(), left, top, false);
                // The strip never covers the client area beneath it.
                strip.bounds.bottom = std::min(strip.bounds.bottom, device_coordinate(quad.content.y, scale));
                layers_.push_back(strip);
            }
        }
        const bool blended = target.entry.popup.present() || target.present_alpha;
        SurfaceComposeLayer client_layer = image_layer(target.raster, device_coordinate(quad.content.x, scale),
                                                       device_coordinate(quad.content.y, scale), blended);
        // The invalidation overlay's copy of the raster, outlines composed
        // (NativeWindow::compose_overlay), in the raster's place.
        if (target.overlay_composed) {
            client_layer.pixels = stxlib::byte_view<const std::uint8_t>(target.overlay_scratch.data());
        }
        layers_.push_back(client_layer);
    }
    // A tab is an edge around the left part of the window's title strip,
    // until the theme engine supplies a tab part (an owner choice of
    // 2026-11-15).
    for (std::size_t index = 0U; index < tabs_.size(); ++index) {
        const SurfaceDeskTab& tab = tabs_[index];
        NativeWindow* found = window(tab.window);
        if (found == nullptr) {
            continue;
        }
        const SurfaceDeviceRect bounds = device_rect(tab.bounds, scale);
        layers_.push_back(solid_layer(bounds, theme.border_inactive));
        if ((*found).chrome && (*(*found).chrome).raster().pixels() != nullptr) {
            const std::int32_t inset = std::max<std::int32_t>(1, device_coordinate(theme.border_width, scale));
            SurfaceComposeLayer strip = image_layer((*(*found).chrome).raster(), bounds.left + inset,
                                                    bounds.top + inset, false);
            strip.bounds.right = std::min(strip.bounds.right, bounds.right - inset);
            strip.bounds.bottom = std::min(strip.bounds.bottom, bounds.bottom - inset);
            layers_.push_back(strip);
        }
    }
    const Rect snap = snap_preview_rect();
    if (!snap.empty()) {
        SurfaceComposeLayer preview{};
        preview.kind = SurfaceLayerKind::tint;
        preview.bounds = device_rect(snap, scale);
        preview.color = surface_tint_pixel(theme.snap_preview, theme.snap_preview_alpha);
        layers_.push_back(preview);
    }
    const Rect cursor = cursor_rect();
    if (!cursor.empty()) {
        SurfaceComposeLayer sprite{};
        sprite.kind = SurfaceLayerKind::blended_image;
        sprite.pixels = cursor_sprite_.pixels.data();
        sprite.row_bytes = static_cast<std::size_t>(cursor_sprite_.width) * 4U;
        sprite.width = cursor_sprite_.width;
        sprite.height = cursor_sprite_.height;
        const std::int32_t left = device_coordinate(pointer_position.x, scale) - cursor_sprite_.hotspot_x;
        const std::int32_t top = device_coordinate(pointer_position.y, scale) - cursor_sprite_.hotspot_y;
        sprite.bounds = SurfaceDeviceRect{left, top, left + static_cast<std::int32_t>(sprite.width),
                                          top + static_cast<std::int32_t>(sprite.height)};
        layers_.push_back(sprite);
    }
}

Runtime::ComposeResult Runtime::compose() {
    // While the host reads the last present, or another surface holds the
    // screen, the surface is left alone; the damage waits.
    if (present_pending_ || surface_inactive_) {
        return ComposeResult::kept;
    }
    if (host.presents_windows()) {
        scene_request_.take();
        return present_windows();
    }
    scrolling_.clear();
    scrolling_damage_.clear();
    moved_areas_.clear();
    gather_damage();
    scene_request_.take();
    if (surface_damage_.empty() && scrolling_.empty()) {
        composed_quads_ = quads_;
        composed_tabs_ = tabs_;
        snap_composed_ = snap_preview_rect();
        return ComposeResult::nothing;
    }
    const std::uint32_t width = device_extent(extent.width, scale);
    const std::uint32_t height = device_extent(extent.height, scale);
    build_layers();
    // One opaque window over the whole surface: the host shows its raster,
    // and the surface, which would hold a copy of it, is not written.
    const std::optional<ComposeResult> borrowed = present_raster(width, height);
    if (borrowed.has_value()) {
        return *borrowed;
    }
    // The surface is the shim's direct path (the reference): acquired and
    // presented through it, so that its trace is the reference trace.
    if (!presenter_) {
        std::unique_ptr<SurfaceHostDirectPath> path = std::make_unique<SurfaceHostDirectPath>(host);
        direct_path_ = path.get();
        presenter_ = std::make_unique<presentation::PresentationShim>(nullptr, std::move(path),
                                                                      host.presentation_trace());
    }
    presentation::DirectWrite acquired =
        (*presenter_).acquire_for_writing(presentation::PresentExtent{width, height});
    if (acquired.grant() == nullptr) {
        // Tried again on the next turn; the scrolling windows' rectangles and
        // clips wait with the rest.
        for (std::size_t index = 0U; index < scrolling_.size(); ++index) {
            NativeWindow& window = *scrolling_[index];
            for (std::size_t copy = 0U; copy < window.composed_copies.size(); ++copy) {
                const Rect clip = window.composed_copies[copy].clip;
                surface_damage_.add(Rect{window.content.x + clip.x, window.content.y + clip.y, clip.width,
                                         clip.height});
            }
            window.composed_copies.clear();
            window.copies_composable = false;
        }
        const std::span<const Rect> waiting = scrolling_damage_.rectangles();
        for (std::size_t index = 0U; index < waiting.size(); ++index) {
            surface_damage_.add(waiting[index]);
        }
        scene_request_.request();
        return ComposeResult::kept;
    }
    // The grant is the only name of the buffer's pixels: compose writes
    // through it, and present_written consumes it (state-machine audit B7).
    presentation::DirectGrant grant(std::move(*acquired.grant()));
    const presentation::DirectBuffer& granted = grant.buffer();
    // A new surface holds nothing yet.
    if (granted.age == 0U) {
        surface_damage_.add({0.0, 0.0, extent.width, extent.height});
    }
    // The reference host scroll: what everything but the scrolling windows
    // damaged, then each scrolling window's copies moved or composed.
    if (!scrolling_.empty()) {
        ComposeRects foreign{};
        const std::size_t foreign_count =
            surface_device_rects(surface_damage_.rectangles(), scale, width, height, compose_rects(foreign));
        const std::span<const SurfaceDeviceRect> foreign_rects(foreign.data(), foreign_count);
        for (std::size_t index = 0U; index < scrolling_.size(); ++index) {
            compose_scrolls(*scrolling_[index], foreign_rects, grant);
        }
        const std::span<const Rect> painted = scrolling_damage_.rectangles();
        for (std::size_t index = 0U; index < painted.size(); ++index) {
            surface_damage_.add(painted[index]);
        }
    }
    ComposeRects device{};
    const std::size_t count =
        surface_device_rects(surface_damage_.rectangles(), scale, width, height, compose_rects(device));
    composed_quads_ = quads_;
    composed_tabs_ = tabs_;
    cursor_composed_ = cursor_rect();
    snap_composed_ = snap_preview_rect();
    const std::span<const SurfaceDeviceRect> written(device.data(), count);
    device_rects_.assign(written.begin(), written.end());
    const SurfaceTarget target{stxlib::byte_view<std::uint8_t>(granted.pixels), granted.row_bytes, width, height};
    const SurfacePixel background = surface_opaque_pixel(desk.theme().background);
    for (std::size_t index = 0U; index < device_rects_.size(); ++index) {
        surface_compose(target, device_rects_[index], background, layers_);
    }
    // The present: what was composed, with the moves made in place
    // (compose_scrolls gave them to the direct path), which the host
    // applies first; the exposed bands are among the composed rectangles.
    present_rects_.clear();
    for (std::size_t index = 0U; index < device_rects_.size(); ++index) {
        const SurfaceDeviceRect rect = device_rects_[index];
        present_rects_.push_back(presentation::PresentRect{rect.left, rect.top, rect.right, rect.bottom});
    }
    if (present_rects_.empty()) {
        // A present reaches the host only with a rectangle: moves that
        // exposed nothing are shown as their areas.
        for (std::size_t index = 0U; index < moved_areas_.size(); ++index) {
            const SurfaceDeviceRect rect = moved_areas_[index];
            present_rects_.push_back(presentation::PresentRect{rect.left, rect.top, rect.right, rect.bottom});
        }
    }
    // Nothing to show ends the grant unpresented (present_written with no
    // rectangle does not reach the host).
    const presentation::PresentOutcome outcome = (*presenter_).present_written(std::move(grant), present_rects_);
    if (direct_path_ != nullptr) {
        (*direct_path_).clear_moves();
    }
    if (present_rects_.empty()) {
        surface_damage_.clear();
        return ComposeResult::nothing;
    }
    ComposeResult result = ComposeResult::kept;
    switch (outcome) {
    case presentation::PresentOutcome::presented:
        surface_damage_.clear();
        result = ComposeResult::presented;
        break;
    case presentation::PresentOutcome::pending:
        surface_damage_.clear();
        present_pending_ = true;
        result = ComposeResult::pending;
        break;
    case presentation::PresentOutcome::inactive:
        surface_inactive_ = true;
        // What was composed waits, with the areas moved in place, for the
        // activation record's whole compose.
        break;
    case presentation::PresentOutcome::failed:
    case presentation::PresentOutcome::lost:
    default:
        // Kept for the next turn, with the areas moved in place: the host
        // never showed them, so they are composed again from the rasters.
        for (std::size_t index = 0U; index < moved_areas_.size(); ++index) {
            const SurfaceDeviceRect area = moved_areas_[index];
            surface_damage_.add(Rect{static_cast<double>(area.left) / scale, static_cast<double>(area.top) / scale,
                                     static_cast<double>(area.right - area.left) / scale,
                                     static_cast<double>(area.bottom - area.top) / scale});
        }
        scene_request_.request();
        break;
    }
    return result;
}

std::optional<Runtime::ComposeResult> Runtime::present_raster(std::uint32_t width, std::uint32_t height) {
    if (!host.presents_from_raster() || layers_.size() != 1U) {
        return std::nullopt;
    }
    const SurfaceComposeLayer& layer = layers_[0];
    const SurfaceDeviceRect whole{0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
    const bool covers = layer.kind == SurfaceLayerKind::opaque_image && layer.pixels != nullptr &&
                        layer.bounds.left == whole.left && layer.bounds.top == whole.top &&
                        layer.bounds.right == whole.right && layer.bounds.bottom == whole.bottom &&
                        layer.width == width && layer.height == height &&
                        layer.row_bytes >= static_cast<std::size_t>(width) * 4U;
    if (!covers) {
        return std::nullopt;
    }
    // The window's raster already holds its scroll copies: the host moves
    // what it shows the same way (a copy that cannot be a move, and every
    // one after it, is shown as its area), then shows the damage.
    std::vector<SurfaceMove> moves{};
    DamageRegion shown = surface_damage_;
    const presentation::PresentExtent full{width, height};
    for (std::size_t index = 0U; index < scrolling_.size(); ++index) {
        NativeWindow& window = *scrolling_[index];
        bool movable = window.raster.pixels() == static_cast<const void*>(layer.pixels);
        for (std::size_t copy_index = 0U; copy_index < window.composed_copies.size(); ++copy_index) {
            const ScrollCopy& copy = window.composed_copies[copy_index];
            const SurfaceDeviceRect area{device_coordinate(copy.clip.x, scale), device_coordinate(copy.clip.y, scale),
                                         device_coordinate(copy.clip.right(), scale),
                                         device_coordinate(copy.clip.bottom(), scale)};
            const presentation::PresentRect scrolled{area.left, area.top, area.right, area.bottom};
            const presentation::PresentScroll scroll{scrolled, device_coordinate(copy.offset.x, scale),
                                                     device_coordinate(copy.offset.y, scale)};
            const presentation::PresentScrollPlan plan = presentation::plan_present_scroll(scroll, full);
            if (movable && plan.moves()) {
                SurfaceMove move{};
                move.source =
                    SurfaceDeviceRect{plan.source.left, plan.source.top, plan.source.right, plan.source.bottom};
                move.dx = plan.destination.left - plan.source.left;
                move.dy = plan.destination.top - plan.source.top;
                moves.push_back(move);
                for (const presentation::PresentRect exposed : plan.exposed) {
                    shown.add(Rect{static_cast<double>(exposed.left) / scale, static_cast<double>(exposed.top) / scale,
                                   static_cast<double>(exposed.right - exposed.left) / scale,
                                   static_cast<double>(exposed.bottom - exposed.top) / scale});
                }
                continue;
            }
            movable = false;
            shown.add(Rect{window.content.x + copy.clip.x, window.content.y + copy.clip.y, copy.clip.width,
                           copy.clip.height});
        }
    }
    const std::span<const Rect> painted = scrolling_damage_.rectangles();
    for (std::size_t index = 0U; index < painted.size(); ++index) {
        shown.add(painted[index]);
    }
    ComposeRects device{};
    const std::size_t count = surface_device_rects(shown.rectangles(), scale, width, height, compose_rects(device));
    const std::span<const SurfaceDeviceRect> written(device.data(), count);
    device_rects_.assign(written.begin(), written.end());
    if (device_rects_.empty() && moves.empty()) {
        // Nothing within the surface changed.
        surface_damage_.clear();
        return ComposeResult::nothing;
    }
    if (device_rects_.empty()) {
        // A present reaches the host only with a rectangle: moves that
        // exposed nothing are shown as their destinations.
        for (const SurfaceMove& move : moves) {
            device_rects_.push_back(SurfaceDeviceRect{move.source.left + move.dx, move.source.top + move.dy,
                                                      move.source.right + move.dx, move.source.bottom + move.dy});
        }
    }
    for (std::size_t index = 0U; index < scrolling_.size(); ++index) {
        (*scrolling_[index]).composed_copies.clear();
        (*scrolling_[index]).copies_composable = false;
    }
    // The surface no longer holds the frame the host shows: the next
    // compose acquires it anew and composes it whole.
    if (direct_path_ != nullptr) {
        (*direct_path_).release();
    }
    composed_quads_ = quads_;
    composed_tabs_ = tabs_;
    cursor_composed_ = cursor_rect();
    snap_composed_ = snap_preview_rect();
    SurfaceView source{};
    source.pixels = const_cast<std::uint8_t*>(layer.pixels);
    source.row_bytes = layer.row_bytes;
    source.width = width;
    source.height = height;
    const SurfacePresentResult outcome = host.present_from(source, device_rects_, moves);
    ComposeResult result = ComposeResult::kept;
    switch (outcome) {
    case SurfacePresentResult::presented:
        surface_damage_.clear();
        result = ComposeResult::presented;
        break;
    case SurfacePresentResult::pending:
        surface_damage_.clear();
        present_pending_ = true;
        result = ComposeResult::pending;
        break;
    case SurfacePresentResult::inactive:
    case SurfacePresentResult::failed:
    default:
        // Not shown: everything shown here is shown again, moved areas
        // included, from the raster.
        surface_damage_ = shown;
        if (outcome == SurfacePresentResult::inactive) {
            surface_inactive_ = true;
        } else {
            scene_request_.request();
        }
        break;
    }
    return result;
}

Runtime::ComposeResult Runtime::present_windows() {
    ComposeResult result = ComposeResult::nothing;
    // A window placed with the host and gone since is placed hidden, once.
    // Newest first, each placed hidden once, then dropped from the list.
    while (true) {
        const std::vector<HostWindowId>::reverse_iterator found =
            std::find_if(placed_windows_.rbegin(), placed_windows_.rend(), GonePlacement{*this});
        if (found == placed_windows_.rend()) {
            break;
        }
        host.place_window(*found, Rect{}, false);
        placed_windows_.erase(std::next(found).base());
    }
    const double slack = 1.0 / scale;
    for (std::size_t index = 0U; index < windows.size(); ++index) {
        NativeWindow& candidate = *windows[index];
        if (candidate.closed) {
            continue;
        }
        const bool shown = desk.shown(candidate.window_id) && candidate.raster.pixels() != nullptr;
        if (!candidate.host_placed || candidate.host_shown != shown || candidate.host_area != candidate.content) {
            if (!candidate.host_placed) {
                placed_windows_.push_back(candidate.window_id);
            }
            candidate.host_placed = true;
            candidate.host_shown = shown;
            candidate.host_area = candidate.content;
            host.place_window(candidate.window_id, candidate.content, shown);
        }
        if (!shown) {
            continue;
        }
        // What changed in the window's own raster: painted rectangles and
        // the clips its scroll copies moved (the raster holds them already),
        // or all of it after a new size.
        const Size logical{candidate.content.width, candidate.content.height};
        DamageRegion shown_damage;
        if (candidate.raster_resized) {
            shown_damage.add(Rect{0.0, 0.0, logical.width, logical.height});
        } else {
            for (std::size_t rect = 0U; rect < candidate.composed.size(); ++rect) {
                const Rect local = candidate.composed[rect];
                shown_damage.add(Rect{local.x - slack, local.y - slack, local.width + 2.0 * slack,
                                      local.height + 2.0 * slack});
            }
            for (std::size_t copy = 0U; copy < candidate.composed_copies.size(); ++copy) {
                shown_damage.add(candidate.composed_copies[copy].clip);
            }
        }
        candidate.composed.clear();
        candidate.composed_painted.clear();
        candidate.composed_copies.clear();
        candidate.copies_composable = false;
        candidate.raster_resized = false;
        if (shown_damage.empty()) {
            continue;
        }
        const render::SkiaRaster& raster = candidate.raster;
        ComposeRects device{};
        const std::size_t count = surface_device_rects(shown_damage.rectangles(), scale, raster.pixel_width(),
                                                       raster.pixel_height(), compose_rects(device));
        if (count == 0U) {
            continue;
        }
        SurfaceView view{};
        view.pixels = const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(raster.pixels()));
        view.row_bytes = raster.row_bytes();
        view.width = raster.pixel_width();
        view.height = raster.pixel_height();
        const bool blended = candidate.entry.popup.present() || candidate.present_alpha;
        const SurfacePresentResult outcome = host.present_window(
            candidate.window_id, view, std::span<const SurfaceDeviceRect>(device.data(), count), blended);
        if (outcome == SurfacePresentResult::presented) {
            result = ComposeResult::presented;
            continue;
        }
        // Not shown: shown again from the raster on a later turn.
        const std::span<const Rect> kept = shown_damage.rectangles();
        for (std::size_t rect = 0U; rect < kept.size(); ++rect) {
            candidate.composed.push_back(kept[rect]);
        }
        scene_request_.request();
    }
    return result;
}

void Runtime::handle_region(const SurfaceInputRecord& record) {
    const HostWindowId target{record.request};
    NativeWindow* found = window(target);
    if (found == nullptr) {
        return;
    }
    const Rect area{record.position.x, record.position.y, record.extent.width, record.extent.height};
    const std::optional<Rect> placed = desk.set_content(target, area);
    if (placed.has_value() && *placed != (*found).content) {
        (*found).apply_content(*placed);
    }
    scene_request_.request();
}

void Runtime::compose_scrolls(NativeWindow& window, std::span<const SurfaceDeviceRect> foreign,
                              presentation::DirectGrant& grant) {
    const presentation::PresentExtent granted = grant.buffer().extent;
    const SurfaceDeviceRect surface{0, 0, static_cast<std::int32_t>(granted.width),
                                    static_cast<std::int32_t>(granted.height)};
    // The window's client layer: an opaque copy of its raster, and the
    // layers composed after it (which may cover the copies' areas).
    std::size_t client_layer = layers_.size();
    for (std::size_t index = 0U; index < layers_.size(); ++index) {
        const SurfaceComposeLayer& layer = layers_[index];
        if (layer.pixels == static_cast<const std::uint8_t*>(window.raster.pixels())) {
            client_layer = index;
        }
    }
    const bool opaque = client_layer < layers_.size() &&
                        layers_[client_layer].kind == SurfaceLayerKind::opaque_image;
    const std::int32_t origin_left = opaque ? layers_[client_layer].bounds.left : 0;
    const std::int32_t origin_top = opaque ? layers_[client_layer].bounds.top : 0;
    // Once one copy cannot move, the later ones cannot either: their source
    // pixels would be the ones that copy should have moved.
    bool movable = opaque;
    for (std::size_t copy_index = 0U; copy_index < window.composed_copies.size(); ++copy_index) {
        const ScrollCopy& copy = window.composed_copies[copy_index];
        // The copy in surface device pixels: request_scroll_copy admits
        // only clips and offsets on whole device pixels.
        const SurfaceDeviceRect area{origin_left + device_coordinate(copy.clip.x, scale),
                                     origin_top + device_coordinate(copy.clip.y, scale),
                                     origin_left + device_coordinate(copy.clip.right(), scale),
                                     origin_top + device_coordinate(copy.clip.bottom(), scale)};
        const presentation::PresentScroll scroll{
            presentation::PresentRect{area.left, area.top, area.right, area.bottom},
            device_coordinate(copy.offset.x, scale), device_coordinate(copy.offset.y, scale)};
        bool eligible = movable && !area.empty();
        if (eligible) {
            const presentation::PresentRect whole{surface.left, surface.top, surface.right, surface.bottom};
            const presentation::PresentRect layer_bounds{
                layers_[client_layer].bounds.left, layers_[client_layer].bounds.top,
                layers_[client_layer].bounds.right, layers_[client_layer].bounds.bottom};
            eligible = presentation::present_rect_contains(whole, scroll.area) &&
                       presentation::present_rect_contains(layer_bounds, scroll.area);
        }
        for (std::size_t index = client_layer + 1U; eligible && index < layers_.size(); ++index) {
            const SurfaceDeviceRect bounds = layers_[index].bounds;
            const presentation::PresentRect above{bounds.left, bounds.top, bounds.right, bounds.bottom};
            if (!presentation::present_rect_intersection(above, scroll.area).empty()) {
                eligible = false;
            }
        }
        for (std::size_t index = 0U; eligible && index < foreign.size(); ++index) {
            const presentation::PresentRect damaged{foreign[index].left, foreign[index].top, foreign[index].right,
                                                    foreign[index].bottom};
            if (!presentation::present_rect_intersection(damaged, scroll.area).empty()) {
                eligible = false;
            }
        }
        bool moved = false;
        if (eligible) {
            const presentation::PresentScrollResult result = (*presenter_).scroll_written(grant, scroll);
            moved = result.moved;
            if (moved) {
                moved_areas_.push_back(area);
                // The host moves what it shows the same way, before the
                // present's rectangles.
                if (direct_path_ != nullptr && result.plan.moves()) {
                    const presentation::PresentRect from = result.plan.source;
                    SurfaceMove move{};
                    move.source = SurfaceDeviceRect{from.left, from.top, from.right, from.bottom};
                    move.dx = result.plan.destination.left - from.left;
                    move.dy = result.plan.destination.top - from.top;
                    (*direct_path_).add_move(move);
                }
                for (const presentation::PresentRect exposed : result.plan.exposed) {
                    surface_damage_.add(Rect{static_cast<double>(exposed.left) / scale,
                                             static_cast<double>(exposed.top) / scale,
                                             static_cast<double>(exposed.right - exposed.left) / scale,
                                             static_cast<double>(exposed.bottom - exposed.top) / scale});
                }
            }
        } else {
            (*presenter_).decline_scroll(grant, scroll);
        }
        if (!moved) {
            movable = false;
            surface_damage_.add(Rect{window.content.x + copy.clip.x, window.content.y + copy.clip.y, copy.clip.width,
                                     copy.clip.height});
        }
    }
    window.composed_copies.clear();
    window.copies_composable = false;
}

void Runtime::place_input() {
    NativeWindow* target = keyboard_window();
    std::optional<Rect> caret{};
    if (target != nullptr && !(*target).closed) {
        const stxlib::Optional<Rect> local = (*(*target).entry.model).text_input_caret();
        if (local.present()) {
            const Rect& own = *local.value();
            caret = Rect{own.x + (*target).content.x, own.y + (*target).content.y, own.width, own.height};
        }
    }
    const bool editing = caret.has_value();
    if (caret == placed_caret_ && editing == placed_editing_) {
        return;
    }
    placed_caret_ = caret;
    placed_editing_ = editing;
    const Rect box = caret.has_value() ? *caret : Rect{};
    host.place_text_input(box, editing);
}

void Runtime::begin_modal_scope(HostWindowId modal) {
    desk.begin_modal(modal);
    if (pressed_window.valid() && desk.blocked(pressed_window)) {
        pressed_window = {};
    }
    if (pressed_part.window.valid() && desk.blocked(pressed_part.window)) {
        pressed_part = {};
    }
}

SurfaceDeskHit Runtime::pointer_target(Point point) const noexcept {
    SurfaceDeskHit hit = desk.hit(point);
    // A pressed window a modal loop blocked keeps nothing (A-gf-host-02-F2).
    if (!pressed_window.valid() || desk.blocked(pressed_window)) {
        return hit;
    }
    const std::optional<Rect> content = desk.content(pressed_window);
    if (!content.has_value()) {
        return hit;
    }
    hit.window = pressed_window;
    hit.part = SurfaceDeskPart::client;
    hit.local = Point{point.x - (*content).x, point.y - (*content).y};
    return hit;
}

// A record whose memory is refused never ends the run, whether the refusal
// is thrown here (std::bad_alloc) or the session's delivery was refused
// (HostDispatchError::memory_refused, noted by NativeWindow::dispatch): the
// caches give back what they hold and a geometry record (a resize, a
// region's area, the safe insets), which is made the same however often it
// is applied, is handled once more; refused again it is owed to the next
// turn, and the frame is dropped and drawn later. Input (a press, a key,
// text) is not handled twice, since its first try may have reached the
// window; refused, it is dropped with the frame.
void Runtime::handle_refusing(SurfaceInputRecord& record) {
    const bool geometry = record.kind == SurfaceInputKind::resize || record.kind == SurfaceInputKind::region ||
                          record.kind == SurfaceInputKind::safe_insets;
    if (!refused_while(*this, &Runtime::handle, record)) {
        return;
    }
    yield_caches_to_pressure();
    if (!geometry) {
        drop_refused_frames(refusal_text);
        return;
    }
    if (!refused_while(*this, &Runtime::handle, record)) {
        return;
    }
    try {
        owed_records_.push_back(std::move(record));
    } catch (const std::bad_alloc&) {
        // Not even the record's place: a later one of its kind carries the
        // geometry again.
    }
    drop_refused_frames(refusal_text);
}

void Runtime::handle(SurfaceInputRecord& record) {
    switch (record.kind) {
    case SurfaceInputKind::pointer:
        handle_pointer(record);
        break;
    case SurfaceInputKind::region:
        handle_region(record);
        break;
    case SurfaceInputKind::wheel:
        handle_wheel(record);
        break;
    case SurfaceInputKind::touch:
        handle_touch(record);
        break;
    case SurfaceInputKind::key:
        handle_key(record);
        break;
    case SurfaceInputKind::text:
        handle_text(record, false);
        break;
    case SurfaceInputKind::composition:
        handle_text(record, true);
        break;
    case SurfaceInputKind::clipboard:
        clipboard_text = std::move(record.text);
        ++clipboard_generation;
        break;
    case SurfaceInputKind::resize:
        handle_resize(record);
        break;
    case SurfaceInputKind::safe_insets:
        handle_safe_insets(record);
        break;
    case SurfaceInputKind::focus: {
        host_focused = record.down;
        NativeWindow* active_window = window(desk.active());
        if (active_window != nullptr) {
            (*active_window).set_active(true);
        }
        if (windowing) {
            (*windowing).report_application_active(host_focused);
        }
        break;
    }
    case SurfaceInputKind::visibility: {
        host_hidden = record.down;
        const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
        for (std::size_t index = 0U; index < snapshot.size(); ++index) {
            NativeWindow& candidate = *snapshot[index];
            if (candidate.closed || !candidate.visible) {
                continue;
            }
            static_cast<void>(candidate.dispatch(HostOcclusionEvent{host_hidden}));
        }
        break;
    }
    case SurfaceInputKind::presented: {
        // The host took the surface: the frames drawn into it are shown
        // (their receipts are acknowledged), and this turn draws and
        // composes the next one (records are handled before the draw).
        const bool pending = present_pending_;
        present_pending_ = false;
        if (presenter_) {
            (*presenter_).notify_released();
        }
        if (pending) {
            acknowledge_presents();
        }
        // When the host drew it is each window's presentation completion:
        // the estimator measures the display's period and phase from them
        // (SurfaceRoot::note_presentation_completed), so easing follows the
        // frames the host showed.
        if (record.presented_at != std::chrono::steady_clock::time_point{}) {
            present_times_ = true;
            const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
            for (std::size_t index = 0U; index < snapshot.size(); ++index) {
                NativeWindow& candidate = *snapshot[index];
                if (candidate.closed || !candidate.entry.model) {
                    continue;
                }
                static_cast<void>((*candidate.entry.model).note_presentation_completed(record.presented_at));
            }
        }
        break;
    }
    case SurfaceInputKind::activation:
        surface_inactive_ = !record.down;
        if (record.down) {
            damage_surface();
            break;
        }
        // The surface is given up (another surface holds the screen, the
        // browser lost its context): no present it held comes back, so
        // none is waited for, and the frames in it are forgotten. The
        // windows' damage collects until the activation record composes
        // everything again.
        present_pending_ = false;
        if (presenter_) {
            (*presenter_).notify_released();
        }
        drop_presents();
        break;
    case SurfaceInputKind::frame: {
        // The turn's update follows: live surfaces sample. A host whose
        // presented records say when it drew is timed by those (presented);
        // otherwise the frames' arrival times are each window's
        // presentation completions: the estimator measures the display's
        // period and phase from them (SurfaceRoot::
        // note_presentation_completed), on its own thread.
        if (present_times_) {
            break;
        }
        const FrameTime arrived = FrameClock::now();
        const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
        for (std::size_t index = 0U; index < snapshot.size(); ++index) {
            NativeWindow& candidate = *snapshot[index];
            if (candidate.closed || !candidate.entry.model) {
                continue;
            }
            static_cast<void>((*candidate.entry.model).note_presentation_completed(arrived));
        }
        break;
    }
    case SurfaceInputKind::dialog:
        for (std::size_t index = 0U; index < dialogs_.size(); ++index) {
            PendingDialog& pending = *dialogs_[index];
            if (pending.ticket != record.request) {
                continue;
            }
            pending.done = true;
            pending.outcome = record.outcome;
            pending.text = std::move(record.text);
            pending.paths = std::move(record.paths);
            break;
        }
        break;
#if !defined(GUI_FORMS_HIGH_INTEGRITY)
    // Drops from other programs: not compiled in a high-integrity build
    // (cmake/HighIntegrity.cmake), where a drop record takes the default.
    case SurfaceInputKind::drop:
        handle_drop(record);
        break;
#endif
    case SurfaceInputKind::fonts: {
        // Content arrived (a font group, a page file such as a fallback face
        // fetched on demand): a change, so every window lays out again and
        // text that fell back is shaped with the face it may now find.
        gui_forms::detail::announce_content_arrival();
        const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
        for (std::size_t index = 0U; index < snapshot.size(); ++index) {
            NativeWindow& candidate = *snapshot[index];
            if (candidate.closed) {
                continue;
            }
            candidate.damage.add({0.0, 0.0, candidate.content.width, candidate.content.height});
        }
        break;
    }
    case SurfaceInputKind::locale:
        handle_locale();
        break;
    case SurfaceInputKind::close_query: {
        // The primary window is asked as a user's close: its closing
        // handlers (a save question) may refuse.
        bool allowed = true;
        const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
        for (std::size_t index = 0U; index < snapshot.size(); ++index) {
            NativeWindow& candidate = *snapshot[index];
            if (!candidate.closed && candidate.initial && is_primary(candidate.entry)) {
                candidate.close(HostCloseReason::user);
                allowed = candidate.closed || !candidate.visible;
            }
        }
        host.close_answered(record.sequence, allowed);
        break;
    }
    case SurfaceInputKind::close: {
        quitting = true;
        const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
        // Newest first.
        for (std::vector<std::shared_ptr<NativeWindow>>::const_reverse_iterator at = snapshot.rbegin();
             at != snapshot.rend(); ++at) {
            (**at).close(HostCloseReason::session_end, true);
        }
        break;
    }
    default:
        break;
    }
}

void Runtime::leave_pointer_window(Point point) {
    NativeWindow* left = window(pointer_window);
    if (left == nullptr || pressed_window.valid()) {
        return;
    }
    PointerEvent event;
    event.action = PointerAction::leave;
    event.pointer_id = 1U;
    event.position = Point{point.x - (*left).content.x, point.y - (*left).content.y};
    pointer_window = {};
    (*left).pointer(std::move(event));
}

// A press on a frame: a box or tab is acted on at its release over the same
// part; a capsule section goes to the capsule's gestures; a double click on
// the title bar maximises or restores (the desk refuses a window that
// cannot); the title bar and the grips start a frame drag.
void Runtime::handle_frame_press(const SurfaceInputRecord& record, const SurfaceDeskHit& hit) {
    if (record.button != PointerButton::primary) {
        return;
    }
    if (frame_part_clicks(hit.part)) {
        pressed_part = PressedPart{hit.window, hit.part};
        return;
    }
    const WindowCapsuleSection section = capsule_section(hit.part);
    if (section != WindowCapsuleSection::none) {
        const std::uint32_t clicks =
            next_surface_click_count(title_clicks_, record.button, record.time, record.position,
                                     default_double_click_milliseconds, default_double_click_distance);
        const WindowCapsuleOutcome outcome = capsule.press(hit.window, section, record.position, clicks);
        if (capsule.pressing()) {
            host.pointer_capture(true);
        }
        capsule_outcome(outcome);
        return;
    }
    if (hit.part == SurfaceDeskPart::title_bar) {
        const std::uint32_t clicks =
            next_surface_click_count(title_clicks_, record.button, record.time, record.position,
                                     default_double_click_milliseconds, default_double_click_distance);
        if (clicks == 2U) {
            static_cast<void>(toggle_maximized(hit.window));
            return;
        }
    }
    if (desk.begin_frame_drag(hit.window, hit.part, record.position)) {
        host.pointer_capture(true);
    }
}

void Runtime::handle_pointer(const SurfaceInputRecord& record) {
    const Point point = record.position;
    const SurfacePointerAction action = record.action;
    pointer_position = point;
    if (!host.draws_cursor()) {
        cursor_inside_ = action != SurfacePointerAction::leave;
        scene_request_.request();
    }
    // A capsule press owns the pointer until its release, a capsule move
    // included (it is a frame drag the capsule steers).
    if (handle_capsule_pointer(record)) {
        return;
    }
    // A frame drag owns the pointer until its release.
    if (desk.frame_dragging()) {
        if (action == SurfacePointerAction::move) {
            const HostWindowId dragged = desk.frame_drag_window();
            const std::optional<Rect> moved = desk.frame_drag_to(point);
            NativeWindow* target = window(dragged);
            if (moved.has_value() && target != nullptr) {
                (*target).apply_content(*moved);
            }
            return;
        }
        if (action == SurfacePointerAction::up || action == SurfacePointerAction::cancel) {
            desk.end_frame_drag();
            host.pointer_capture(false);
        }
        return;
    }
    if (action == SurfacePointerAction::leave) {
        if (capsule.hovered() != WindowCapsuleSection::none) {
            capsule_outcome(capsule.hover(HostWindowId{}, WindowCapsuleSection::none));
        }
        leave_pointer_window(point);
        return;
    }
    const SurfaceDeskHit hit = pointer_target(point);
    if (action == SurfacePointerAction::move || action == SurfacePointerAction::enter) {
        // The capsule under the pointer, if any: hovering its question mark
        // shows the title, and leaving it disarms it.
        const WindowCapsuleSection hovered =
            desk.blocked(hit.window) ? WindowCapsuleSection::none : capsule_section(hit.part);
        const bool changed = hovered != capsule.hovered() ||
                             (hovered != WindowCapsuleSection::none && hit.window != capsule.window());
        if (changed) {
            capsule_outcome(capsule.hover(hit.window, hovered));
        }
    }
    if (action == SurfacePointerAction::down) {
        if (!hit.window.valid()) {
            return;
        }
        if (hit.part == SurfaceDeskPart::minimized_tab) {
            pressed_part = PressedPart{hit.window, hit.part};
            return;
        }
        // A passive popup never takes the keyboard from its owner.
        const NativeWindow* pressed = window(hit.window);
        const bool passive = pressed != nullptr && (*pressed).entry.popup.present() &&
                             ((*(*pressed).entry.popup.value())).focus != HostPopupFocus::takes_focus;
        activate(hit.window, !passive);
        if (desk.blocked(hit.window)) {
            return;
        }
        if (hit.part != SurfaceDeskPart::client) {
            handle_frame_press(record, hit);
            return;
        }
    }
    if ((action == SurfacePointerAction::up || action == SurfacePointerAction::cancel) && pressed_part.window.valid()) {
        const PressedPart pressed = pressed_part;
        pressed_part = {};
        const bool over = action == SurfacePointerAction::up && hit.window == pressed.window &&
                          hit.part == pressed.part;
        if (!over) {
            return;
        }
        switch (pressed.part) {
        case SurfaceDeskPart::close_box: {
            NativeWindow* target = window(pressed.window);
            if (target != nullptr) {
                (*target).close(HostCloseReason::user);
            }
            break;
        }
        case SurfaceDeskPart::minimize_box:
            static_cast<void>(minimize_window(pressed.window));
            break;
        case SurfaceDeskPart::maximize_box:
            static_cast<void>(toggle_maximized(pressed.window));
            break;
        case SurfaceDeskPart::minimized_tab:
            static_cast<void>(restore_window(pressed.window));
            break;
        // The parts not acted on at their release (frame_part_clicks): their release does nothing.
        default:
            break;
        }
        return;
    }
    // Frame parts and tabs: their cursor, and the client window under the
    // pointer left.
    if (hit.part != SurfaceDeskPart::client || desk.blocked(hit.window)) {
        leave_pointer_window(point);
        show_cursor(frame_part_cursor(hit.part));
        return;
    }
    NativeWindow* target = window(hit.window);
    if (target == nullptr) {
        return;
    }
    if (pointer_window != hit.window) {
        leave_pointer_window(point);
        pointer_window = hit.window;
        PointerEvent enter;
        enter.action = PointerAction::enter;
        enter.pointer_id = 1U;
        enter.position = hit.local;
        enter.modifiers = record.modifiers;
        (*target).pointer(std::move(enter));
        if ((*target).closed) {
            return;
        }
        show_cursor((*target).current_cursor);
    }
    PointerEvent event;
    event.pointer_id = 1U;
    event.position = hit.local;
    event.modifiers = record.modifiers;
    switch (action) {
    case SurfacePointerAction::down:
        event.action = PointerAction::down;
        event.button = record.button;
        static_cast<void>(next_surface_click_count((*target).click_history, event.button, record.time, hit.local,
                                                   default_double_click_milliseconds,
                                                   default_double_click_distance));
        event.click_count = (*target).click_history.count;
        pressed_window = hit.window;
        break;
    case SurfacePointerAction::up:
    case SurfacePointerAction::cancel:
        event.action = PointerAction::up;
        event.button = record.button;
        event.click_count = (*target).click_history.count;
        pressed_window = {};
        break;
    case SurfacePointerAction::enter:
    case SurfacePointerAction::move:
        event.action = PointerAction::move;
        event.click_count = 0U;
        break;
    // leave returned above (leave_pointer_window); it and an out-of-range action send the window nothing.
    default:
        return;
    }
    (*target).pointer(std::move(event));
}

namespace {

// A touch contact's record as the pointer's (the one contact that steers
// the pointer on a frame part or a tab): the primary button.
SurfaceInputRecord touch_as_pointer(const SurfaceInputRecord& record, const SurfacePointerAction action) {
    SurfaceInputRecord pointer{};
    pointer.kind = SurfaceInputKind::pointer;
    pointer.action = action;
    pointer.button = PointerButton::primary;
    pointer.modifiers = record.modifiers;
    pointer.position = record.position;
    pointer.time = record.time;
    return pointer;
}

touch_detail::TouchSampleAction touch_sample_action(const SurfacePointerAction action) noexcept {
    switch (action) {
    case SurfacePointerAction::down:
        return touch_detail::TouchSampleAction::down;
    case SurfacePointerAction::up:
        return touch_detail::TouchSampleAction::up;
    case SurfacePointerAction::cancel:
        return touch_detail::TouchSampleAction::capture_lost;
    // move, and the actions a host never sends for a contact.
    default:
        return touch_detail::TouchSampleAction::update;
    }
}

} // namespace

void Runtime::handle_touch(const SurfaceInputRecord& record) {
    const SurfacePointerAction action = record.action;
    // The contact's route; a down below may change the routes, and returns
    // before `found` is read again.
    std::vector<TouchRoute>::iterator found = touch_routes.end();
    for (std::vector<TouchRoute>::iterator at = touch_routes.begin(); at != touch_routes.end(); ++at) {
        if ((*at).contact == record.contact) {
            found = at;
        }
    }
    if (action == SurfacePointerAction::down) {
        if (found != touch_routes.end()) {
            // A down for a contact still followed: the one before ended
            // unreported, so it ends here as cancelled.
            SurfaceInputRecord ended = record;
            ended.action = SurfacePointerAction::cancel;
            handle_touch(ended);
        }
        const SurfaceDeskHit hit = desk.hit(record.position);
        if (!hit.window.valid()) {
            return;
        }
        if (hit.part != SurfaceDeskPart::client || desk.blocked(hit.window)) {
            // Frame parts, tabs and a blocked window: the pointer's
            // handling, for one contact at a time.
            for (const TouchRoute& route : touch_routes) {
                if (route.pointer) {
                    return;
                }
            }
            touch_routes.push_back(TouchRoute{record.contact, hit.window, true});
            handle_pointer(touch_as_pointer(record, SurfacePointerAction::move));
            handle_pointer(touch_as_pointer(record, SurfacePointerAction::down));
            return;
        }
        // A passive popup never takes the keyboard from its owner.
        const NativeWindow* pressed = window(hit.window);
        if (pressed == nullptr) {
            return;
        }
        const bool passive = (*pressed).entry.popup.present() &&
                             ((*(*pressed).entry.popup.value())).focus != HostPopupFocus::takes_focus;
        activate(hit.window, !passive);
        NativeWindow* target = window(hit.window);
        if (target == nullptr || (*target).closed) {
            return;
        }
        touch_routes.push_back(TouchRoute{record.contact, hit.window, false});
        (*target).touch(touch_detail::TouchSampleAction::down, record.contact, hit.local, record.modifiers, now_ns());
        return;
    }
    if (found == touch_routes.end()) {
        return;
    }
    const TouchRoute route = *found;
    if (action == SurfacePointerAction::up || action == SurfacePointerAction::cancel) {
        touch_routes.erase(found);
    }
    if (route.pointer) {
        handle_pointer(touch_as_pointer(record, action));
        if (action == SurfacePointerAction::up || action == SurfacePointerAction::cancel) {
            // A finger does not hover once lifted, except over the window
            // capsule: its close is a sequence of presses that leaving it
            // disarms, so a lift there stays until the next press or move.
            const SurfaceDeskPart lifted = desk.hit(record.position).part;
            const bool on_capsule = action == SurfacePointerAction::up &&
                                    (lifted == SurfaceDeskPart::capsule_left || lifted == SurfaceDeskPart::capsule_help ||
                                     lifted == SurfaceDeskPart::capsule_right);
            if (!on_capsule) {
                handle_pointer(touch_as_pointer(record, SurfacePointerAction::leave));
            }
        }
        return;
    }
    NativeWindow* target = window(route.window);
    const std::optional<Rect> content = desk.content(route.window);
    if (target == nullptr || !content.has_value()) {
        return;
    }
    const Point local{record.position.x - (*content).x, record.position.y - (*content).y};
    (*target).touch(touch_sample_action(action), record.contact, local, record.modifiers, now_ns());
}

std::optional<std::chrono::steady_clock::time_point> Runtime::touch_deadline() const {
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    const std::uint64_t now = now_ns();
    for (const std::shared_ptr<NativeWindow>& candidate : windows) {
        const touch_detail::TouchTracker& tracker = (*candidate).touch_tracker;
        if ((*candidate).closed || !tracker.hold.has_value()) {
            continue;
        }
        const std::uint64_t left =
            (*tracker.hold).deadline_nanoseconds > now ? (*tracker.hold).deadline_nanoseconds - now : 0U;
        const std::chrono::steady_clock::time_point due =
            std::chrono::steady_clock::now() + std::chrono::nanoseconds(static_cast<std::int64_t>(left));
        if (!deadline.has_value() || due < *deadline) {
            deadline = due;
        }
    }
    return deadline;
}

void Runtime::service_touch_holds() {
    const std::uint64_t now = now_ns();
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    for (const std::shared_ptr<NativeWindow>& candidate : snapshot) {
        (*candidate).touch_hold_service(now);
    }
}

void Runtime::handle_wheel(const SurfaceInputRecord& record) {
    const SurfaceDeskHit hit = desk.hit(record.position);
    if (!hit.window.valid() || hit.part != SurfaceDeskPart::client || desk.blocked(hit.window)) {
        return;
    }
    NativeWindow* target = window(hit.window);
    if (target == nullptr) {
        return;
    }
    const SurfaceWheel wheel = surface_wheel(record.wheel_delta, record.wheel_unit, (*target).content.height);
    PointerEvent event;
    event.action = PointerAction::wheel;
    event.pointer_id = 1U;
    event.position = hit.local;
    event.modifiers = record.modifiers;
    event.wheel_delta = wheel.delta;
    event.wheel_unit = wheel.unit;
    event.click_count = 0U;
    (*target).pointer(std::move(event));
}

void Runtime::handle_key(const SurfaceInputRecord& record) {
    static_cast<void>(route_key(record));
}

// The key to the capsule or the keyboard window; true when one took it.
bool Runtime::route_key(const SurfaceInputRecord& record) {
    NativeWindow* target = keyboard_window();
    if (target == nullptr) {
        return false;
    }
    // The capsule's keyboard: Alt+Space focuses the active window's capsule;
    // while it has the keyboard it takes each press it knows, and the
    // releases.
    if (capsule.keyboard() && capsule.window() == (*target).window_id) {
        if (!record.down) {
            return false;
        }
        const WindowCapsuleOutcome outcome = capsule.key(record.physical_key, record.modifiers);
        capsule_outcome(outcome);
        if (outcome.handled) {
            return true;
        }
        target = keyboard_window();
        if (target == nullptr) {
            return false;
        }
    }
    const bool capsule_key = record.down && !record.repeat && record.physical_key == PhysicalKey::space &&
                             record.modifiers == Modifier::alt &&
                             desk.capsule((*target).window_id).width > 0.0;
    if (capsule_key) {
        capsule_outcome(capsule.focus((*target).window_id));
        return true;
    }
    KeyEvent key;
    key.action = record.down ? KeyAction::down : KeyAction::up;
    key.physical_key = record.physical_key;
    key.modifiers = record.modifiers;
    key.repeat = record.repeat;
    const HostDispatchResult result = (*target).dispatch(key);
    if ((*target).closed) {
        return result.handled;
    }
    const bool context_key = record.down && !result.handled && !key.repeat &&
                             surface_requests_keyboard_context(key.physical_key, key.modifiers);
    if (context_key) {
        static_cast<void>((*target).dispatch(HostContextRequestEvent{ContextRequestOrigin::keyboard, Point{}}));
        return true;
    }
    return result.handled;
}

void Runtime::handle_text(const SurfaceInputRecord& record, bool composition) {
    NativeWindow* target = keyboard_window();
    if (target == nullptr) {
        return;
    }
    if (!validate_utf8(record.text).valid()) {
        return;
    }
    TextInputEvent text;
    text.text_utf8 = record.text;
    text.composing = composition;
    if (composition) {
        (*target).composing = !record.text.empty();
    } else {
        (*target).composing = false;
        if (text.text_utf8.empty()) {
            return;
        }
    }
    static_cast<void>((*target).dispatch(std::move(text)));
}

void Runtime::handle_resize(const SurfaceInputRecord& record) {
    const Size next{std::max(1.0, record.extent.width), std::max(1.0, record.extent.height)};
    const double ratio = std::isfinite(record.scale) && record.scale > 0.0 ? record.scale : scale;
    extent = next;
    scale = ratio;
    desk.set_extent(extent);
    damage_surface();
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        NativeWindow& candidate = *snapshot[index];
        if (candidate.closed) {
            continue;
        }
        // A window already at the scale is left as it is (apply_scale), so
        // a resize tried again after a refusal rescales only the windows
        // the refused one did not reach.
        candidate.apply_scale(scale);
        if (candidate.closed) {
            continue;
        }
        // The desk keeps every layer's frame top reachable; an unframed
        // primary window fills the surface, a maximised one all of it.
        const std::optional<Rect> placed = desk.content(candidate.window_id);
        if (placed.has_value() && *placed != candidate.content) {
            candidate.apply_content(*placed);
        } else if (windowing) {
            (*windowing).report_native_frame(candidate);
        }
    }
}

// The host said the user's locale changed: it is read once and each open
// window's services publish it; the first to take it raises the change,
// and the resources the windows share take it once.
void Runtime::handle_locale() {
    const HostCapabilities current = capabilities();
    if (!current.supports(HostCapability::locale)) {
        return;
    }
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        NativeWindow& candidate = *snapshot[index];
        if (candidate.closed || candidate.services == nullptr) {
            continue;
        }
        static_cast<void>((*candidate.services).report_host_locale(current.locale));
    }
}

void Runtime::handle_safe_insets(const SurfaceInputRecord& record) {
    // A report that is not valid_safe_insets is dropped: the last one stands.
    if (!valid_safe_insets(record.insets)) {
        return;
    }
    safe_insets = record.insets;
    const std::vector<std::shared_ptr<NativeWindow>> snapshot = windows;
    for (std::size_t index = 0U; index < snapshot.size(); ++index) {
        NativeWindow& candidate = *snapshot[index];
        if (candidate.closed) {
            continue;
        }
        candidate.report_safe_insets();
    }
}

#if !defined(GUI_FORMS_HIGH_INTEGRITY)
// Not compiled in a high-integrity build (cmake/HighIntegrity.cmake).
void Runtime::handle_drop(const SurfaceInputRecord& record) {
    const SurfaceDeskHit hit = desk.hit(record.position);
    if (!hit.window.valid() || hit.part != SurfaceDeskPart::client || desk.blocked(hit.window)) {
        return;
    }
    NativeWindow* target = window(hit.window);
    if (target == nullptr || record.paths.empty()) {
        return;
    }
    DragFileListData files;
    for (std::size_t index = 0U; index < record.paths.size() && index < DragLimits::maximum_paths; ++index) {
        files.paths_utf8.push_back(record.paths[index]);
    }
    // The host delivers the files after the drop, so the program sees the
    // whole gesture at once: an enter, then the drop or a leave.
    DragEvent drag;
    drag.session_id = ++drag_sessions_;
    drag.allowed_effects = DragEffect::copy;
    drag.items.push_back(std::move(files));
    drag.position = hit.local;
    drag.modifiers = record.modifiers;
    drag.action = DragAction::enter;
    const bool accepted = (*target).dispatch(drag).drag_effect == DragEffect::copy;
    if ((*target).closed) {
        return;
    }
    drag.handled = false;
    drag.accepted_effect = DragEffect::none;
    drag.action = accepted ? DragAction::drop : DragAction::leave;
    static_cast<void>((*target).dispatch(drag));
}
#endif

// ---------------------------------------------------------------------------
// The run

HostWindowAdmission RunOpen::operator()(SurfaceApplicationWindow entry) const {
    HostWindowAdmission refused;
    const std::shared_ptr<RunOpenState> state = owner.lock();
    if (!state || (*state).windowing == nullptr) {
        refused.status.error = HostServiceError::after_shutdown;
        return refused;
    }
    if ((*state).thread != stxlib::current_thread()) {
        refused.status.error = HostServiceError::wrong_thread;
        return refused;
    }
    const HostWindowAdmission admission = (*(*state).windowing).open(std::move(entry), true);
    return admission;
}

WindowingEndGuard::~WindowingEndGuard() {
    (*state_).windowing = nullptr;
    // The program's callback, from a destructor: its exception ends the
    // process at the fail-fast gate (STXC-EXC). The run holds the manager
    // across it (held form).
    if ((*options_).windowing_ended) {
        gui_forms::detail::call_out_held_gated("surface_manager.windowing_ended", (*options_).windowing_ended);
    }
    (*windowing_).shutdown();
}

CompositorState surface_compositor_state() {
    // The manager composes every layer with premultiplied alpha. A window's
    // layer is transparent when its backdrop is granted; the materials are
    // not offered.
    CompositorState state{};
    state.generation = CompositorGeneration{1U};
    state.compositing = CompositorPresence::present;
    state.support[static_cast<std::size_t>(WindowBackdrop::transparent)] = WindowBackdropSupport::supported;
    state.support[static_cast<std::size_t>(WindowBackdrop::window_material)] = WindowBackdropSupport::host_unsupported;
    state.support[static_cast<std::size_t>(WindowBackdrop::transient_material)] =
        WindowBackdropSupport::host_unsupported;
    state.transparency_enabled = true;
    state.reduced_transparency = false;
    state.high_contrast = false;
    return state;
}

// The run's parts, in the order they are made and the reverse of their
// end: the font set the run holds (windows opened and closed during it
// share one copy of each face), the Splash baker after the fonts it paints
// with and before every window, so it outlives each tooltip that reads it,
// the manager, and the guard that ends the windowing first.
struct SurfaceTurnRun final : public LibraryAllocated {
    std::shared_ptr<RunOpenState> open_state{gui_forms::detail::make_library_shared<RunOpenState>()};
    SurfaceApplicationOptions application{};
    std::shared_ptr<gui_forms::detail::BundledFontSet> fonts{};
    std::optional<gui_forms::render::SkiaSplashBakeRun> splash_baking{};
    std::optional<Runtime> runtime{};
    std::optional<WindowingEndGuard> end_guard{};
};

namespace {

// Makes the run's parts and opens its first windows: 0, or 2 when a window
// could not be opened. Throws what the parts throw.
std::int32_t begin_surface_run(SurfaceTurnRun& run, SurfaceHost& host, std::vector<SurfaceApplicationWindow> windows,
                               bool turns) {
    // The faces come from the embedded font pack, as on the other hosts,
    // or in a development build from the host's directory when it holds
    // them (locate_bundled_fonts); an empty directory is skipped. None only
    // when the pack does not open either.
    std::array<gui_forms::detail::BundledFontCandidate, 1> font_candidates{};
    font_candidates[0].source = gui_forms::BundledFontSource::environment;
    font_candidates[0].directory = host.fonts_directory();
    const gui_forms::detail::BundledFontLocation font_location =
        gui_forms::detail::locate_bundled_fonts(font_candidates);
    if (font_location.source == gui_forms::BundledFontSource::none) {
        throw std::runtime_error(gui_forms::bundled_font_refusal());
    }
    run.fonts = gui_forms::detail::shared_bundled_font_set(font_location, host.sealed_pages());
    run.splash_baking.emplace(run.fonts);
    Runtime& runtime = run.runtime.emplace(host, run.fonts);
    runtime.turns = turns;
    runtime.windowing = std::make_unique<SurfaceWindowing>(runtime);
    run.end_guard.emplace(run.open_state.get(), &run.application, runtime.windowing.get());
    (*run.open_state).windowing = runtime.windowing.get();
    if (run.application.windowing_ready) {
        run.application.windowing_ready(*runtime.windowing, RunOpen{run.open_state});
    }
    // Owners first; a cycle or an unknown owner leaves windows unopened.
    std::vector<bool> opened(windows.size(), false);
    std::size_t remaining = windows.size();
    bool progress = true;
    while (remaining > 0U && progress) {
        progress = false;
        for (std::size_t index = 0U; index < windows.size(); ++index) {
            if (opened[index]) {
                continue;
            }
            if (!windows[index].owner_id.empty() && (*runtime.windowing).find(windows[index].owner_id).absent()) {
                continue;
            }
            const HostWindowAdmission admission = (*runtime.windowing).open(std::move(windows[index]), false);
            if (!admission.status.accepted()) {
                return 2;
            }
            opened[index] = true;
            --remaining;
            progress = true;
        }
    }
    if (remaining > 0U) {
        return 2;
    }
    (*runtime.windowing).mark_started();
    // The initial windows only: a ready callback may open a runtime
    // window, which open made ready itself and appended; reaching it
    // here would make it ready twice (A-gf-host-02-F11).
    const std::size_t initial_windows = runtime.windows.size();
    for (std::size_t index = 0U; index < initial_windows; ++index) {
        (*runtime.windows[index]).ready();
    }
    return 0;
}

// A turn's work: the step, then the closed windows reclaimed.
void step_and_reclaim(Runtime& runtime) {
    runtime.step();
    runtime.reclaim();
}

// One turn of the run. A refusal that reaches the turn from any path the
// windows and step do not handle themselves (a std::bad_alloc thrown to
// here, or one a refusing gate noted) never ends the run: the caches give
// back, the frames are dropped, and the windows draw again at the next
// change. Every other exception ends the run (owner, 2026-12-29).
void step_refusing(Runtime& runtime) {
    if (refused_while(&step_and_reclaim, runtime)) {
        runtime.yield_caches_to_pressure();
        runtime.drop_refused_frames(refusal_text);
    }
}

// The run made in turns (start_surface_application), static storage: it
// lives until end_surface_application, past the call that started it.
std::unique_ptr<SurfaceTurnRun>& turn_run() noexcept {
    static gui_forms::detail::ProcessStatic<std::unique_ptr<SurfaceTurnRun>> run{};
    return run.get();
}

} // namespace

std::int32_t run_surface_application(SurfaceHost& host, std::vector<SurfaceApplicationWindow> windows,
                            SurfaceApplicationOptions application) {
    try {
        SurfaceTurnRun run{};
        run.application = std::move(application);
        const std::int32_t begun = begin_surface_run(run, host, std::move(windows), false);
        if (begun != 0) {
            return begun;
        }
        Runtime& runtime = *run.runtime;
        while (runtime.primary_open() && !runtime.quitting) {
            step_refusing(runtime);
        }
        return 0;
    } catch (const std::exception& error) {
        report_line(std::string("GUI.Forms surface window manager: ") + error.what());
        return 1;
    }
}

std::int32_t start_surface_application(SurfaceHost& host, std::vector<SurfaceApplicationWindow> windows,
                                       SurfaceApplicationOptions application) {
    std::unique_ptr<SurfaceTurnRun>& run = turn_run();
    if (run) {
        report_line("GUI.Forms surface window manager: a run in turns is already under way");
        return 1;
    }
    try {
        run = std::make_unique<SurfaceTurnRun>();
        (*run).application = std::move(application);
        const std::int32_t begun = begin_surface_run(*run, host, std::move(windows), true);
        if (begun != 0) {
            run.reset();
        }
        return begun;
    } catch (const std::exception& error) {
        report_line(std::string("GUI.Forms surface window manager: ") + error.what());
        run.reset();
        return 1;
    }
}

bool turn_surface_application(std::optional<std::chrono::milliseconds>& next_turn) {
    next_turn.reset();
    std::unique_ptr<SurfaceTurnRun>& run = turn_run();
    if (!run || !(*run).runtime.has_value()) {
        return false;
    }
    Runtime& runtime = *(*run).runtime;
    try {
        if (!runtime.primary_open() || runtime.quitting) {
            return false;
        }
        step_refusing(runtime);
        if (!runtime.primary_open() || runtime.quitting) {
            return false;
        }
        next_turn = runtime.turn_wait();
        return true;
    } catch (const std::exception& error) {
        report_line(std::string("GUI.Forms surface window manager: ") + error.what());
        return false;
    }
}

void end_surface_application() noexcept {
    std::unique_ptr<SurfaceTurnRun>& run = turn_run();
    run.reset();
}

} // namespace gui_forms::host::surface_detail

// The framebuffer host (framebuffer_host.hpp): STXlib's display surface as
// the window manager's surface.
#include "framebuffer_host.hpp"
#include "gui_forms/detail/environment.hpp"

#include "../../core/collections/array.hpp"
#include "../../core/failure/fail_fast.hpp"
#include "../../render/skia/executor/sealed_pages.hpp"
#include "../offscreen_font_lookup.hpp"
#include "../surface/manager/surface_host.hpp"
#include "../../platform/stxlib_bridge.hpp"

#include <stxlib/clocks.hpp>
#include <stxlib/console.hpp>
#include <stxlib/error.hpp>
#include <stxlib/numeric_text.hpp>
#include <stxlib/surface.hpp>
#include <stxlib/threads.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::host::framebuffer_detail {

namespace {

// run_framebuffer_application's answer when the surface does not open.
constexpr std::int32_t open_failed_code = 5;
// How long one read of the surface's input waits: the input thread's stop
// is seen within it.
constexpr stxlib::i64 input_wait_ms = 250;
constexpr std::size_t events_per_read = 64U;
// The pacer's frame interval while the manager wants frames (the surface
// reports no display timing; the manager's estimator measures the period
// from the presents).
constexpr stxlib::i64 frame_interval_ms = 16;
// The manager composes at most 32 rectangles a frame (surface_manager.cpp);
// more are presented as their bounds.
constexpr std::size_t present_rects_max = 64U;
// The touch contacts the input thread follows, to cancel them when the
// surface loses the screen.
constexpr std::size_t contacts_max = 32U;
constexpr double scale_least = 1.0;
constexpr double scale_most = 4.0;

// The environment's value for `name`, empty when unset; a high-integrity
// build reads none (cmake/HighIntegrity.cmake).
std::string_view environment_text(const gui_forms::detail::StartVariable variable) noexcept {
#if defined(GUI_FORMS_HIGH_INTEGRITY)
    static_cast<void>(variable);
    return std::string_view{};
#else
    const std::string_view value = gui_forms::detail::start_value(variable);
    return value;
#endif
}

// GUI_FORMS_FRAMEBUFFER_ORDER (bgrx or rgbx: the channel order where the
// device does not report it, FreeBSD's fbd; RGBX unset), GUI_FORMS_FRAMEBUFFER_PAGE_FLIP
// (0: present into the visible page only) and
// GUI_FORMS_FRAMEBUFFER_SWITCH_KEYS (1: Ctrl+Alt+Fn switches terminals).
stxlib::SurfaceOptions read_surface_options() {
    stxlib::SurfaceOptions options{};
    const std::string_view order = environment_text(gui_forms::detail::StartVariable::framebuffer_order);
    if (order == "rgbx") {
        options.pixel_order = stxlib::SurfacePixelOrder::rgbx;
    } else if (order == "bgrx") {
        options.pixel_order = stxlib::SurfacePixelOrder::bgrx;
    }
    options.page_flip = environment_text(gui_forms::detail::StartVariable::framebuffer_page_flip) != "0";
    options.switch_keys = environment_text(gui_forms::detail::StartVariable::framebuffer_switch_keys) == "1";
    return options;
}

// GUI_FORMS_FRAMEBUFFER_SCALE: device pixels per logical unit, 1 to 4
// (1 when unset or out of range). A framebuffer reports no physical size.
double read_scale() {
    const std::string text(environment_text(gui_forms::detail::StartVariable::framebuffer_scale));
    if (text.empty()) {
        return scale_least;
    }
    char* end = nullptr;
    const double value = std::strtod(text.c_str(), &end);
    const bool whole = end != nullptr && *end == '\0';
    if (!whole || !std::isfinite(value) || value < scale_least || value > scale_most) {
        return scale_least;
    }
    return value;
}

// The named reason the surface did not open: what (from STXlib's operation
// name), the operation, the kind, and the system's error number and the
// record's message where there are.
std::string open_failure_text(const stxlib::ErrorRecord& record) {
    const std::string_view operation = platform::standard_text(record.operation().name());
    std::string_view what = "the display surface";
    if (operation == "stxlib.surface.open.framebuffer") {
        what = "the framebuffer (/dev/fb0)";
    } else if (operation == "stxlib.surface.open.terminal") {
        what = "the virtual terminal on the screen";
    } else if (operation == "stxlib.surface.open.input") {
        what = "an input device (/dev/input/event*)";
    }
    std::string text = "GUI.Forms framebuffer host: cannot open ";
    text += what;
    text += " (";
    text += operation;
    text += ", ";
    text += platform::standard_text(stxlib::error_kind_name(record.kind()));
    const stxlib::ForeignCode foreign = record.foreign();
    if (foreign.family() == stxlib::ForeignFamily::posix_errno) {
        std::array<char, 32> digits{};
        const stxlib::text::Formatted number =
            stxlib::text::format_signed(stxlib::MutableView<char>(digits.data(), digits.size()), foreign.value());
        const stxlib::TextView* const written = number.text();
        if (written != nullptr) {
            text += ", errno ";
            text += platform::standard_text(*written);
        }
    }
    const std::string_view message = platform::standard_text(record.message());
    if (!message.empty()) {
        text += ": ";
        text += message;
    }
    text += ")";
    return text;
}

// `text` and a line end on standard error; a console that cannot take it
// loses the line, which only reports.
void report_line(const std::string& text) noexcept {
    const stxlib::OperationResult<stxlib::TextView> valid = platform::validated_text(text);
    if (valid.failed()) {
        return;
    }
    static_cast<void>(stxlib::write_console_line(stxlib::ConsoleStream::error, *valid.value()));
}

surface_detail::SurfacePointerAction pointer_action(const stxlib::SurfacePointerAction action) noexcept {
    switch (action) {
    case stxlib::SurfacePointerAction::down:
        return surface_detail::SurfacePointerAction::down;
    case stxlib::SurfacePointerAction::up:
        return surface_detail::SurfacePointerAction::up;
    case stxlib::SurfacePointerAction::cancel:
        return surface_detail::SurfacePointerAction::cancel;
    // move, and a value outside the set.
    default:
        return surface_detail::SurfacePointerAction::move;
    }
}

PointerButton pointer_button(const stxlib::SurfaceButton button) noexcept {
    switch (button) {
    case stxlib::SurfaceButton::primary:
        return PointerButton::primary;
    case stxlib::SurfaceButton::secondary:
        return PointerButton::secondary;
    case stxlib::SurfaceButton::middle:
        return PointerButton::middle;
    // none, and a value outside the set.
    default:
        return PointerButton::none;
    }
}

void input_main(const stxlib::StopSignal& stop, void* context) noexcept;
void pacer_main(const stxlib::StopSignal& stop, void* context) noexcept;

} // namespace

class FramebufferSurfaceHost final : public surface_detail::SurfaceHost {
public:
    FramebufferSurfaceHost(stxlib::Surface surface, const double scale) noexcept
        : surface_(std::move(surface)), scale_(scale), width_(surface_.width()), height_(surface_.height()) {}
    FramebufferSurfaceHost(const FramebufferSurfaceHost&) = delete;
    FramebufferSurfaceHost& operator=(const FramebufferSurfaceHost&) = delete;
    FramebufferSurfaceHost(FramebufferSurfaceHost&&) = delete;
    FramebufferSurfaceHost& operator=(FramebufferSurfaceHost&&) = delete;
    ~FramebufferSurfaceHost() override {
        stop_threads();
        // The terminal goes back to text here (and at exit or on a crash
        // otherwise: STXlib's surface).
        surface_.close();
    }

    // ---- SurfaceHost -----------------------------------------------------
    [[nodiscard]] HostCapabilities capabilities() const override {
        const HostCapabilities offered = framebuffer_capabilities();
        return offered;
    }
    // The manager draws the cursor: the framebuffer has none.
    [[nodiscard]] bool draws_cursor() const noexcept override { return false; }
    [[nodiscard]] std::string_view monitor_id() const noexcept override { return "framebuffer"; }
    [[nodiscard]] std::filesystem::path fonts_directory() const override {
        const gui_forms::detail::BundledFontLocation location = offscreen_bundled_font_location();
        return location.directory;
    }
    [[nodiscard]] gui_forms::detail::SealedPageFunctions sealed_pages() const noexcept override {
        const gui_forms::detail::SealedPageFunctions pages = posix_sealed_pages();
        return pages;
    }
    surface_detail::SurfaceHostStart start() override;
    [[nodiscard]] surface_detail::SurfaceInputQueue& input() noexcept override { return queue_; }
    surface_detail::SurfaceView acquire_surface(std::uint32_t width, std::uint32_t height) override;
    surface_detail::SurfacePresentResult present(std::span<const surface_detail::SurfaceDeviceRect> damage,
                                                 std::span<const surface_detail::SurfaceMove> moves) override;
    void want_frames(bool wanted) override;
    void set_title(std::string_view title) override { static_cast<void>(title); }
    void set_cursor(CursorKind cursor) override { static_cast<void>(cursor); }
    void pointer_capture(bool captured) override { static_cast<void>(captured); }
    void write_clipboard(std::string_view text) override { static_cast<void>(text); }
    void place_text_input(Rect caret, bool editing) override {
        static_cast<void>(caret);
        static_cast<void>(editing);
    }
    // The surface is always the whole screen.
    void toggle_full_screen() override {}
    HostServiceStatus start_dialog(const HostDialogRequest& request, std::uint64_t ticket) override {
        static_cast<void>(request);
        static_cast<void>(ticket);
        return {HostServiceError::unsupported};
    }

    // The input thread's body (input_main): the surface's events as the
    // manager's records, until stopped.
    void input_loop(const stxlib::StopSignal& stop);
    // The pacer thread's body (pacer_main): frame records while wanted.
    void pacer_loop();
    // Whether the pacer has frames to post or must stop; whether it must
    // stop (`context` the host).
    static bool pacer_wake(const void* context) noexcept;
    static bool pacer_stopping(const void* context) noexcept;

private:
    void start_threads();
    void stop_threads() noexcept;
    // Input thread: one surface event as the manager's record(s).
    void post_event(const stxlib::SurfaceEvent& event);
    void follow_contact(std::uint32_t contact, bool down) noexcept;
    // Input thread: every contact down ends cancelled (the surface lost the
    // screen, so their lifts will not be seen).
    void cancel_contacts(double time);
    [[nodiscard]] Point logical(stxlib::i32 x, stxlib::i32 y) const noexcept;

    stxlib::Surface surface_;
    double scale_{1.0};
    std::uint32_t width_{};
    std::uint32_t height_{};
    surface_detail::SurfaceInputQueue queue_{};
    stxlib::Thread input_{};
    bool input_started_{};
    stxlib::Thread pacer_{};
    bool pacer_started_{};

    // Guards frames_wanted_ and stopping_.
    mutable stxlib::Mutex mutex_{};
    stxlib::ConditionVariable frames_changed_{};
    bool frames_wanted_{};
    bool stopping_{};

    // The manager's thread only: the size it acquired, the rectangles of a
    // present, and whether a failed present was reported.
    std::uint32_t view_width_{};
    std::uint32_t view_height_{};
    stx::Array<stxlib::SurfaceRect, present_rects_max> rects_{};
    // A present's rectangles with its moves' destinations (reused).
    std::vector<surface_detail::SurfaceDeviceRect> joined_{};
    bool present_failure_reported_{};

    // The input thread only: the touch contacts down.
    stx::Array<std::uint32_t, contacts_max> contacts_{};
    std::size_t contact_count_{};
};

namespace {

void input_main(const stxlib::StopSignal& stop, void* context) noexcept {
    FramebufferSurfaceHost& host = *static_cast<FramebufferSurfaceHost*>(context);
    // The thread's edge (STXC-EXC): a failure here ends the program, whose
    // windows cannot go on without their input.
    try {
        host.input_loop(stop);
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("framebuffer.input", error.what());
    }
}

void pacer_main(const stxlib::StopSignal& stop, void* context) noexcept {
    static_cast<void>(stop);
    FramebufferSurfaceHost& host = *static_cast<FramebufferSurfaceHost*>(context);
    // The thread's edge (STXC-EXC), as the input thread's.
    try {
        host.pacer_loop();
    } catch (const std::exception& error) {
        gui_forms::detail::fail_fast("framebuffer.pacer", error.what());
    }
}

} // namespace

surface_detail::SurfaceHostStart FramebufferSurfaceHost::start() {
    start_threads();
    surface_detail::SurfaceHostStart started{};
    started.scale = scale_;
    started.extent = Size{static_cast<double>(width_) / scale_, static_cast<double>(height_) / scale_};
    // The screen is the whole display: no chrome around it, so the primary
    // window has its own title bar and window controls, and closing it ends
    // the run as SIGTERM does.
    started.primary_framed = true;
    return started;
}

surface_detail::SurfaceView FramebufferSurfaceHost::acquire_surface(const std::uint32_t width,
                                                                    const std::uint32_t height) {
    // The manager composes straight into the surface's shadow pixels; a
    // size the scale rounded below the screen's takes its top-left part.
    surface_detail::SurfaceView view{};
    const stxlib::SurfacePixels pixels = surface_.pixels();
    if (pixels.pixels == nullptr || width == 0U || height == 0U || width > pixels.width || height > pixels.height) {
        return view;
    }
    view.pixels = pixels.pixels;
    view.row_bytes = pixels.row_bytes;
    view.width = width;
    view.height = height;
    view_width_ = width;
    view_height_ = height;
    return view;
}

surface_detail::SurfacePresentResult FramebufferSurfaceHost::present(
    const std::span<const surface_detail::SurfaceDeviceRect> damage,
    const std::span<const surface_detail::SurfaceMove> moves) {
    // A framebuffer has no move (reading video memory back costs more than
    // writing it): the surface in memory already holds the moved pixels, so
    // each move's destination is copied as one more rectangle.
    joined_.assign(damage.begin(), damage.end());
    for (const surface_detail::SurfaceMove& move : moves) {
        joined_.push_back(surface_detail::SurfaceDeviceRect{move.source.left + move.dx, move.source.top + move.dy,
                                                            move.source.right + move.dx,
                                                            move.source.bottom + move.dy});
    }
    // Each rectangle clipped to the acquired view; past the room, the
    // bounds of them all.
    const std::span<stxlib::SurfaceRect> rects(rects_.data(), rects_.size());
    std::size_t count = 0U;
    stxlib::u32 left = view_width_;
    stxlib::u32 top = view_height_;
    stxlib::u32 right = 0U;
    stxlib::u32 bottom = 0U;
    for (const surface_detail::SurfaceDeviceRect& rect : joined_) {
        const std::int32_t clipped_left = std::max(rect.left, 0);
        const std::int32_t clipped_top = std::max(rect.top, 0);
        const std::int32_t clipped_right = std::min(rect.right, static_cast<std::int32_t>(view_width_));
        const std::int32_t clipped_bottom = std::min(rect.bottom, static_cast<std::int32_t>(view_height_));
        if (clipped_right <= clipped_left || clipped_bottom <= clipped_top) {
            continue;
        }
        const stxlib::SurfaceRect shown{static_cast<stxlib::u32>(clipped_left), static_cast<stxlib::u32>(clipped_top),
                                        static_cast<stxlib::u32>(clipped_right - clipped_left),
                                        static_cast<stxlib::u32>(clipped_bottom - clipped_top)};
        left = std::min(left, shown.x);
        top = std::min(top, shown.y);
        right = std::max(right, shown.x + shown.width);
        bottom = std::max(bottom, shown.y + shown.height);
        if (count < rects.size()) {
            rects[count] = shown;
        }
        count += 1U;
    }
    if (count > rects.size()) {
        rects[0] = stxlib::SurfaceRect{left, top, right - left, bottom - top};
        count = 1U;
    }
    const stxlib::OperationResult<stxlib::SurfacePresent> shown = surface_.present(rects.data(), count);
    if (shown.failed()) {
        if (!present_failure_reported_) {
            present_failure_reported_ = true;
            const stxlib::ErrorRecord& record = *shown.error();
            std::string line = "GUI.Forms framebuffer host: present failed (";
            line += platform::standard_text(record.operation().name());
            line += ", ";
            line += platform::standard_text(stxlib::error_kind_name(record.kind()));
            line += ")";
            report_line(line);
        }
        return surface_detail::SurfacePresentResult::failed;
    }
    if (*shown.value() == stxlib::SurfacePresent::inactive) {
        return surface_detail::SurfacePresentResult::inactive;
    }
    return surface_detail::SurfacePresentResult::presented;
}

void FramebufferSurfaceHost::want_frames(const bool wanted) {
    {
        const stxlib::ScopedLock lock(mutex_);
        frames_wanted_ = wanted;
    }
    frames_changed_.notify_all();
}

void FramebufferSurfaceHost::start_threads() {
    if (!input_started_) {
        stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&input_main, this);
        if (started.failed()) {
            throw std::runtime_error("the framebuffer host could not start its input thread");
        }
        input_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
        input_started_ = true;
    }
    if (!pacer_started_) {
        stxlib::OperationResult<stxlib::Thread> started = stxlib::Thread::start(&pacer_main, this);
        if (started.failed()) {
            throw std::runtime_error("the framebuffer host could not start its frame thread");
        }
        pacer_ = static_cast<stxlib::OperationResult<stxlib::Thread>&&>(started).take_value();
        pacer_started_ = true;
    }
}

void FramebufferSurfaceHost::stop_threads() noexcept {
    {
        const stxlib::ScopedLock lock(mutex_);
        stopping_ = true;
    }
    frames_changed_.notify_all();
    if (pacer_started_) {
        pacer_.request_stop();
        // stxc-wait: join stopped above: stopping_ under the mutex, frames_changed_ notified, request_stop
        static_cast<void>(pacer_.join());
        pacer_started_ = false;
    }
    if (input_started_) {
        input_.request_stop();
        // stxc-wait: join stopped above: request_stop, seen after the input thread's bounded read (input_wait_ms)
        static_cast<void>(input_.join());
        input_started_ = false;
    }
}

void FramebufferSurfaceHost::input_loop(const stxlib::StopSignal& stop) {
    stx::Array<stxlib::SurfaceEvent, events_per_read> storage{};
    const std::span<stxlib::SurfaceEvent> events(storage.data(), storage.size());
    while (!stop.requested()) {
        const stxlib::OperationResult<stxlib::usize> read =
            surface_.read_events(events.data(), events.size(), input_wait_ms);
        if (read.failed()) {
            // The surface closed under the thread; nothing more comes.
            return;
        }
        const stxlib::usize count = *read.value();
        for (stxlib::usize index = 0U; index < count; ++index) {
            post_event(events[index]);
        }
    }
}

bool FramebufferSurfaceHost::pacer_wake(const void* const context) noexcept {
    const FramebufferSurfaceHost& host = *static_cast<const FramebufferSurfaceHost*>(context);
    return host.frames_wanted_ || host.stopping_;
}

bool FramebufferSurfaceHost::pacer_stopping(const void* const context) noexcept {
    const FramebufferSurfaceHost& host = *static_cast<const FramebufferSurfaceHost*>(context);
    return host.stopping_;
}

void FramebufferSurfaceHost::pacer_loop() {
    for (;;) {
        {
            stxlib::ScopedLock lock(mutex_);
            // stxc-wait: worker-idle frames wanted or stopping_, both under mutex_; stop_threads sets stopping_ and notifies
            frames_changed_.wait(lock, &FramebufferSurfaceHost::pacer_wake, this);
            if (stopping_) {
                return;
            }
        }
        surface_detail::SurfaceInputRecord frame{};
        frame.kind = surface_detail::SurfaceInputKind::frame;
        static_cast<void>(queue_.post(std::move(frame)));
        {
            stxlib::ScopedLock lock(mutex_);
            // stxc-wait: worker-idle the frame interval, ended early by stopping_ under mutex_
            static_cast<void>(frames_changed_.wait_for(lock, &FramebufferSurfaceHost::pacer_stopping, this,
                                                       stxlib::Duration::milliseconds(frame_interval_ms)));
            if (stopping_) {
                return;
            }
        }
    }
}

Point FramebufferSurfaceHost::logical(const stxlib::i32 x, const stxlib::i32 y) const noexcept {
    const Point point{static_cast<double>(x) / scale_, static_cast<double>(y) / scale_};
    return point;
}

void FramebufferSurfaceHost::follow_contact(const std::uint32_t contact, const bool down) noexcept {
    const std::span<std::uint32_t> contacts(contacts_.data(), contacts_.size());
    std::size_t found = contact_count_;
    for (std::size_t index = 0U; index < contact_count_; ++index) {
        if (contacts[index] == contact) {
            found = index;
        }
    }
    if (down) {
        if (found == contact_count_ && contact_count_ < contacts.size()) {
            contacts[contact_count_] = contact;
            contact_count_ += 1U;
        }
        return;
    }
    if (found < contact_count_) {
        // The last contact takes the lifted one's place.
        contact_count_ -= 1U;
        contacts[found] = contacts[contact_count_];
    }
}

void FramebufferSurfaceHost::cancel_contacts(const double time) {
    const std::span<const std::uint32_t> contacts(contacts_.data(), contacts_.size());
    for (std::size_t index = 0U; index < contact_count_; ++index) {
        surface_detail::SurfaceInputRecord cancelled{};
        cancelled.kind = surface_detail::SurfaceInputKind::touch;
        cancelled.action = surface_detail::SurfacePointerAction::cancel;
        cancelled.contact = contacts[index];
        cancelled.time = time;
        static_cast<void>(queue_.post(std::move(cancelled)));
    }
    contact_count_ = 0U;
}

void FramebufferSurfaceHost::post_event(const stxlib::SurfaceEvent& event) {
    surface_detail::SurfaceInputRecord record{};
    record.modifiers = static_cast<Modifier>(event.modifiers);
    record.time = static_cast<double>(event.time_ms);
    switch (event.kind) {
    case stxlib::SurfaceEventKind::pointer:
        record.kind = surface_detail::SurfaceInputKind::pointer;
        record.action = pointer_action(event.action);
        record.button = pointer_button(event.button);
        record.position = logical(event.x, event.y);
        break;
    case stxlib::SurfaceEventKind::wheel:
        record.kind = surface_detail::SurfaceInputKind::wheel;
        record.position = logical(event.x, event.y);
        record.wheel_delta = Point{static_cast<double>(event.wheel_x), static_cast<double>(event.wheel_y)};
        record.wheel_unit = surface_detail::SurfaceWheelUnit::lines;
        break;
    case stxlib::SurfaceEventKind::key:
        record.kind = surface_detail::SurfaceInputKind::key;
        record.down = event.down != 0U;
        record.repeat = event.repeat != 0U;
        record.physical_key = event.physical_key;
        record.scan_code = event.scan_code;
        break;
    case stxlib::SurfaceEventKind::text: {
        const std::size_t length = std::min<std::size_t>(event.text_length, sizeof(event.text));
        record.kind = surface_detail::SurfaceInputKind::text;
        for (std::size_t index = 0U; index < length; ++index) {
            record.text.push_back(static_cast<char>(event.text[index]));
        }
        break;
    }
    case stxlib::SurfaceEventKind::activation:
        if (event.down == 0U) {
            cancel_contacts(record.time);
        }
        record.kind = surface_detail::SurfaceInputKind::activation;
        record.down = event.down != 0U;
        break;
    case stxlib::SurfaceEventKind::touch:
        record.kind = surface_detail::SurfaceInputKind::touch;
        record.action = pointer_action(event.action);
        record.contact = event.contact;
        record.position = logical(event.x, event.y);
        follow_contact(event.contact, record.action == surface_detail::SurfacePointerAction::down);
        break;
    case stxlib::SurfaceEventKind::close:
        record.kind = surface_detail::SurfaceInputKind::close;
        break;
    // A kind this host does not know: nothing for the manager.
    default:
        return;
    }
    static_cast<void>(queue_.post(std::move(record)));
}

} // namespace gui_forms::host::framebuffer_detail

namespace gui_forms::host {

bool framebuffer_requested() noexcept {
    const std::string_view host = framebuffer_detail::environment_text(gui_forms::detail::StartVariable::host);
    return host == "framebuffer";
}

HostCapabilities framebuffer_capabilities() {
    const HostCapabilities capabilities{
        HostCapabilities::current_protocol_version, "framebuffer",
        HostCapability::lifecycle | HostCapability::scheduled_wake | HostCapability::pointer_input |
            HostCapability::keyboard_input | HostCapability::cursor | HostCapability::runtime_windows |
            HostCapability::window_frames | HostCapability::transient_surfaces,
        pc_key_map()};
    return capabilities;
}

std::int32_t run_framebuffer_application(std::vector<SurfaceApplicationWindow> windows,
                                         SurfaceApplicationOptions application) {
    const stxlib::SurfaceOptions options = framebuffer_detail::read_surface_options();
    stxlib::OperationResult<stxlib::Surface> opened = stxlib::open_surface(options);
    if (opened.failed()) {
        framebuffer_detail::report_line(framebuffer_detail::open_failure_text(*opened.error()));
        return framebuffer_detail::open_failed_code;
    }
    framebuffer_detail::FramebufferSurfaceHost host(
        static_cast<stxlib::OperationResult<stxlib::Surface>&&>(opened).take_value(), framebuffer_detail::read_scale());
    const std::int32_t code =
        surface_detail::run_surface_application(host, std::move(windows), std::move(application));
    return code;
}

} // namespace gui_forms::host

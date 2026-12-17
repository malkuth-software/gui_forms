#include "toast_presenter.hpp"
#include "gui_forms/event/call_out/call_out.hpp"
#include "../../failure/fail_fast.hpp"
#include "../../surface_root/access/surface_schedule_access.hpp"
#include "../../surface_root/access/surface_engine_access.hpp"
#include "gui_forms/types/scale_frame/scale_frame.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace gui_forms::detail {

namespace {

// The space kept between the toast and the client area's edges, in
// logical units: below it, and on each side when the window is narrow.
constexpr double toast_margin = 16.0;

} // namespace

ToastLayer::ToastLayer(StableId stable_id) : Control(std::move(stable_id)) {
    set_paint_plane(PaintPlane::overlay);
    focusable = false;
}

bool ToastLayer::hit_test_local(Point) const {
    return false;
}

ToastPresenter::Overlay::Overlay(std::shared_ptr<ToastLayer> layer_control, Control::Ptr content_control,
                                 OverlayToken overlay_token) noexcept
    : layer(std::move(layer_control)), content(std::move(content_control)), token(std::move(overlay_token)) {}

ToastPresenter::Overlay::~Overlay() {
    closed.disconnect();
    token.disconnect();
    // The caller owns the content: it leaves the layer detached, so that it
    // may be shown again.
    // Taking the content out of the layer cannot fail on the window's
    // thread: a throw here is a defect, stopped at the gate.
    if (layer && content && (*content).parent() == layer) {
        Control& host = *layer;
        const RuntimeId child = (*content).runtime_id();
        static_cast<void>(call_failing_fast("toast_presenter.release", &Control::remove_child, host, child));
    }
    content.reset();
    layer.reset();
}

void ToastPresenter::Wake::operator()(FrameTime) const {
    (*presenter).wake_.disconnect();
    (*presenter).raise((*presenter).close(ToastDismissReason::timed_out));
}

void ToastPresenter::OverlayClosed::operator()() const {
    (*presenter).raise((*presenter).close(ToastDismissReason::owner_gone));
}

ToastPresenter::ToastPresenter(Window& window) noexcept : window_(window) {}

ToastPresenter::~ToastPresenter() {
    shutdown();
}

void ToastPresenter::shutdown() noexcept {
    wake_.disconnect();
    // The overlay's destructor disconnects its overlay before the state goes.
    showing_.reset();
}

std::uint64_t ToastPresenter::show(const Control::Ptr& owner, const Control::Ptr& content,
                                   std::chrono::milliseconds duration) {
    // The toast that shows closes first; its dismissal is raised last, once
    // the new toast shows.
    const std::optional<ToastDismissal> replaced = close(ToastDismissReason::replaced);
    const std::uint64_t id = next_id_;
    ++next_id_;
    const std::string prefix = "toast." + std::to_string(id);
    std::shared_ptr<ToastLayer> layer = make_control<ToastLayer>(StableId(prefix + ".layer"));
    const Size client = window_.client_size();
    (*layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    (*layer).add_child(content);
    // A toast is passive, as a tooltip is: a disabled owner may show one.
    OverlayOptions options{};
    options.require_enabled_owner = false;
    options.transient = true;
    OverlayToken token{};
    try {
        token = window_.open_overlay(owner, layer, options);
    } catch (...) {
        // The caller's content leaves the unopened layer, detached again.
        static_cast<void>((*layer).remove_child((*content).runtime_id()));
        raise(replaced);
        throw;
    }
    std::unique_ptr<Overlay> overlay = std::make_unique<Overlay>(std::move(layer), content, std::move(token));
    if (Event<>* closed = (*overlay).token.closed_event()) {
        (*overlay).closed = (*closed).subscribe(OverlayClosed{this});
    }
    Showing showing{};
    showing.id = id;
    showing.overlay = std::move(overlay);
    showing.timed = duration.count() > 0;
    showing.remaining = duration;
    showing_ = std::move(showing);
    position();
    const FrameTime now = FrameClock::now();
    (*showing_).held = hold_stands();
    if (!(*showing_).held) {
        arm(now);
    }
    raise(replaced);
    return id;
}

void ToastPresenter::arm(FrameTime now) {
    wake_.disconnect();
    if (!showing_ || !(*showing_).timed) {
        return;
    }
    (*showing_).resumed = now;
    wake_ = SurfaceScheduleAccess::request_tool_tip_wake(window_, now + (*showing_).remaining, Wake{this});
}

bool ToastPresenter::hold_stands() const {
    if (!showing_) {
        return false;
    }
    if (!window_.active()) {
        return true;
    }
    // A screen reader reads at its user's pace, not the toast's: no timer
    // runs while one is attached.
    if (window_.presentation_settings().assistive_technology_active) {
        return true;
    }
    const Control::Ptr content = (*(*showing_).overlay).content;
    if (!content) {
        return false;
    }
    const Control::Ptr hovered = window_.hovered_control();
    const Control::Ptr focused = window_.focused_control();
    const bool hovered_inside = hovered && (hovered == content || (*content).contains(*hovered));
    const bool focused_inside = focused && (focused == content || (*content).contains(*focused));
    const bool holds = hovered_inside || focused_inside;
    return holds;
}

void ToastPresenter::update_hold(FrameTime now) {
    if (!showing_) {
        return;
    }
    const bool holds = hold_stands();
    if (holds == (*showing_).held) {
        return;
    }
    (*showing_).held = holds;
    if (!(*showing_).timed) {
        return;
    }
    if (holds) {
        // The time spent since the duration last resumed is taken off.
        wake_.disconnect();
        const std::chrono::milliseconds spent =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - (*showing_).resumed);
        (*showing_).remaining = std::max(std::chrono::milliseconds{0}, (*showing_).remaining - spent);
        return;
    }
    // A toast held to its last moment still shows for a moment after.
    constexpr std::chrono::milliseconds least_after_hold{1000};
    (*showing_).remaining = std::max(least_after_hold, (*showing_).remaining);
    arm(now);
}

void ToastPresenter::note_inputs(bool focus_moved) {
    if (!showing_) {
        return;
    }
    update_hold(FrameClock::now());
    // Placed again only when focus moved: pointer motion never lays out.
    if (focus_moved) {
        position();
    }
}

Control::Ptr ToastPresenter::focus_region() const noexcept {
    if (!showing_) {
        return Control::Ptr{};
    }
    Control::Ptr layer = (*(*showing_).overlay).layer;
    return layer;
}

bool ToastPresenter::dismiss(const Control& content, ToastDismissReason reason) {
    if (!showing_ || (*(*showing_).overlay).content.get() != &content) {
        return false;
    }
    raise(close(reason));
    return true;
}

void ToastPresenter::hide() {
    raise(close(ToastDismissReason::hidden));
}

void ToastPresenter::client_resized() {
    if (!showing_) {
        return;
    }
    const Size client = window_.client_size();
    (*(*(*showing_).overlay).layer).set_requested_bounds({0.0, 0.0, client.width, client.height});
    position();
}

std::optional<ToastDismissal> ToastPresenter::close(ToastDismissReason reason) {
    wake_.disconnect();
    if (!showing_) {
        return std::nullopt;
    }
    const ToastDismissal dismissal{(*showing_).id, reason};
    // Moving the state out first leaves the presenter consistent while the
    // overlay's destructor detaches the overlay.
    std::optional<Showing> previous = std::move(showing_);
    showing_.reset();
    previous.reset();
    return dismissal;
}

// Centred across the client area, its bottom toast_margin above the
// client area's; as wide as the content measures within the margins. When
// that would cover the focused control (outside the toast), its top is
// toast_margin below the client area's instead.
void ToastPresenter::position() {
    if (!showing_) {
        return;
    }
    const Control::Ptr content = (*(*showing_).overlay).content;
    const Size client = window_.client_size();
    const Size room{std::max(0.0, client.width - 2.0 * toast_margin),
                    std::max(0.0, client.height - 2.0 * toast_margin)};
    // The window owns this presenter; the content is the application's.
    Size measured{};
    if (!call_out_for(SurfaceEngineAccess::call_out_caller(window_), measured, &Control::measure, *content, room)) {
        return;
    }
    const double width = std::min(measured.width, room.width);
    const double height = std::min(measured.height, room.height);
    const double x = std::floor((client.width - width) * 0.5);
    double y = std::max(toast_margin, client.height - toast_margin - height);
    const Control::Ptr focused = window_.focused_control();
    if (focused && focused != content && !(*content).contains(*focused)) {
        const ScaleFrame seen = (*focused).window_frame();
        const Rect focus_bounds = frame_to_outer(seen, (*focused).client_rectangle());
        const Rect below{x, y, width, height};
        if (!Rect::intersection(focus_bounds, below).empty()) {
            y = toast_margin;
        }
    }
    (*content).set_requested_bounds({x, y, width, height});
}

void ToastPresenter::raise(const std::optional<ToastDismissal>& dismissal) {
    if (!dismissal) {
        return;
    }
    window_.raise_toast_dismissed(*dismissal);
}

bool ToastPresenter::visible() const noexcept {
    return showing_.has_value();
}

Control::Ptr ToastPresenter::content() const noexcept {
    if (!showing_) {
        return Control::Ptr{};
    }
    return (*(*showing_).overlay).content;
}

std::uint64_t ToastPresenter::id() const noexcept {
    if (!showing_) {
        return 0U;
    }
    return (*showing_).id;
}

} // namespace gui_forms::detail

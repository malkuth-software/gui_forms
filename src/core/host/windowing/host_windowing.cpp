#include "gui_forms/host/windowing/host_windowing.hpp"
#include "screen_extent.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "../../failure/fail_fast.hpp"
#include "../../json/json_text/json_text.hpp"
#include "gui_forms/host/windowing/desktop_coordinates.hpp"
#include "gui_forms/text/types/text_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <sstream>
#include <stxlib/inline_vector.hpp>
#include <stxlib/threads.hpp>

namespace gui_forms {
namespace {
bool valid_stable_id(std::string_view value) noexcept {
    const bool valid = !value.empty() &&
        value.size() <= HostWindowing::maximum_stable_id_bytes &&
        value.find('\0') == std::string_view::npos && validate_utf8(value).valid();
    return valid;
}

bool valid_frame_request(Rect content) noexcept {
    const double bound = HostWindowing::maximum_desktop_coordinate;
    const bool valid = content.finite() && content.width >= 1.0 && content.height >= 1.0 &&
        content.width <= 32768.0 && content.height <= 32768.0 &&
        std::fabs(content.x) <= bound && std::fabs(content.y) <= bound;
    return valid;
}

bool valid_desktop_point(DesktopLogicalPoint point) noexcept {
    const double bound = HostWindowing::maximum_desktop_coordinate;
    const bool valid = std::isfinite(point.x) && std::isfinite(point.y) &&
        std::fabs(point.x) <= bound && std::fabs(point.y) <= bound;
    return valid;
}

bool valid_frame(const HostWindowFrame& frame) noexcept {
    const bool valid = frame.content.finite() && frame.outer.finite() &&
        frame.content.width >= 0.0 && frame.content.height >= 0.0 &&
        frame.outer.width >= 0.0 && frame.outer.height >= 0.0;
    return valid;
}

// Positions closer than half a logical unit are the same position: hosts
// round to device pixels.
bool same_point(Point left, Point right) noexcept {
    const bool same = std::fabs(left.x - right.x) < 0.5 && std::fabs(left.y - right.y) < 0.5;
    return same;
}

Point rect_center(Rect rect) noexcept {
    const Point center{rect.x + rect.width / 2.0, rect.y + rect.height / 2.0};
    return center;
}

// The work area a follow move is clamped to: the screen the window lands
// on (holding its centre), else the primary window's screen, else the
// screen nearest to the window's centre. `monitors` must not be empty.
Rect follow_work_area(const std::vector<HostMonitor>& monitors, Rect target_outer,
                      Rect primary_outer) noexcept {
    const Point target_center = rect_center(target_outer);
    for (std::size_t index = 0U; index < monitors.size(); ++index) {
        if (monitors[index].work_area.contains(target_center)) {
            return monitors[index].work_area;
        }
    }
    const Point primary_center = rect_center(primary_outer);
    for (std::size_t index = 0U; index < monitors.size(); ++index) {
        if (monitors[index].work_area.contains(primary_center)) {
            return monitors[index].work_area;
        }
    }
    const DesktopLogicalPoint target_desktop{target_center.x, target_center.y};
    const std::size_t nearest = nearest_logical_monitor(monitors, target_desktop);
    return monitors[nearest].work_area;
}

// Where the follow policy puts one following window.
struct FollowPlacement final {
    // The client rectangle to request.
    Rect content{};
    // Whether keeping the window on its screen's work area moved it.
    bool clamped{};
};

// The placement of a follower whose frame is `frame` when the primary
// window's client origin is `main_origin`: its client area keeps `offset`
// from that origin, its decorations stay as `frame` has them and its size
// does not change. With monitors (`monitors` not empty), the outer frame is
// then moved the least distance into the work area of the screen it lands
// on (follow_work_area, from `main_outer` for the primary window's screen).
FollowPlacement follow_placement(const HostWindowFrame& frame, Point main_origin, Point offset,
                                 const std::vector<HostMonitor>& monitors, Rect main_outer) noexcept {
    // The decorations left of and above the client area.
    const double left = frame.content.x - frame.outer.x;
    const double top = frame.content.y - frame.outer.y;
    const Point target{main_origin.x + offset.x, main_origin.y + offset.y};
    const Rect target_outer{target.x - left, target.y - top, frame.outer.width, frame.outer.height};
    Rect placed_outer = target_outer;
    if (!monitors.empty()) {
        const Rect work = follow_work_area(monitors, target_outer, main_outer);
        placed_outer = clamp_to_work_area(target_outer, work);
    }
    FollowPlacement placement;
    placement.content = {placed_outer.x + left, placed_outer.y + top, frame.content.width,
                         frame.content.height};
    placement.clamped = !(placed_outer == target_outer);
    return placement;
}

// The first popup-kind window `owner` owns, or none (destroy_window). A
// template so it reads HostWindowing's private records without naming them.
template <typename Records>
HostWindowId first_popup_of(const Records& records, const HostWindowId owner) noexcept {
    for (std::size_t index = 0U; index < records.size(); ++index) {
        if (records[index].owner == owner && records[index].kind == HostWindowKind::popup) {
            return records[index].id;
        }
    }
    return HostWindowId{};
}

// Whether `owner` owns a window that is not a popup (destroy_window).
template <typename Records>
bool owns_other_than_popups(const Records& records, const HostWindowId owner) noexcept {
    for (std::size_t index = 0U; index < records.size(); ++index) {
        if (records[index].owner == owner && records[index].kind != HostWindowKind::popup) {
            return true;
        }
    }
    return false;
}
} // namespace

HostWindowKindTraits host_window_kind_traits(HostWindowKind kind) noexcept {
    HostWindowKindTraits traits;
    if (kind == HostWindowKind::floating_tool || kind == HostWindowKind::floating_document) {
        traits.floating = true;
        traits.follows_main_window = true;
        traits.joins_main_full_screen = true;
        traits.hides_when_application_inactive = kind == HostWindowKind::floating_tool;
    }
    traits.popup = kind == HostWindowKind::popup;
    return traits;
}

const char* host_popup_focus_name(HostPopupFocus focus) noexcept {
    if (focus == HostPopupFocus::takes_focus) {
        return "takes_focus";
    }
    return "passive";
}

const char* host_transient_kind_name(HostTransientKind kind) noexcept {
    switch (kind) {
    case HostTransientKind::popup: return "popup";
    case HostTransientKind::tool_tip: return "tool_tip";
    case HostTransientKind::splashscreen: return "splashscreen";
    }
    return "popup";
}

bool host_transient_is_splash(HostTransientKind kind) noexcept {
    const bool splash = kind == HostTransientKind::tool_tip || kind == HostTransientKind::splashscreen;
    return splash;
}

HostWindowKind host_window_kind(bool has_owner, bool tool_window,
                                HostWindowFloating floating, bool popup) noexcept {
    if (popup) {
        return HostWindowKind::popup;
    }
    if (floating == HostWindowFloating::tool) {
        return HostWindowKind::floating_tool;
    }
    if (floating == HostWindowFloating::document) {
        return HostWindowKind::floating_document;
    }
    if (tool_window) {
        return HostWindowKind::tool;
    }
    if (has_owner) {
        return HostWindowKind::standard;
    }
    return HostWindowKind::primary;
}

Rect clamp_to_work_area(Rect outer, Rect work_area) noexcept {
    Rect result = outer;
    if (outer.width >= work_area.width) {
        result.x = work_area.x;
    } else {
        result.x = std::clamp(outer.x, work_area.x, work_area.x + work_area.width - outer.width);
    }
    if (outer.height >= work_area.height) {
        result.y = work_area.y;
    } else {
        result.y = std::clamp(outer.y, work_area.y, work_area.y + work_area.height - outer.height);
    }
    return result;
}

Rect fit_to_work_area(Rect outer, Rect work_area) noexcept {
    Rect fitted = outer;
    fitted.width = std::min(outer.width, work_area.width);
    fitted.height = std::min(outer.height, work_area.height);
    const Rect placed = clamp_to_work_area(fitted, work_area);
    return placed;
}

const char* host_window_kind_name(HostWindowKind kind) noexcept {
    switch (kind) {
    case HostWindowKind::primary: return "primary";
    case HostWindowKind::standard: return "standard";
    case HostWindowKind::tool: return "tool";
    case HostWindowKind::floating_tool: return "floating_tool";
    case HostWindowKind::floating_document: return "floating_document";
    case HostWindowKind::popup: return "popup";
    }
    return "unknown";
}

std::string HostWindowingSnapshot::to_json() const {
    std::ostringstream output;
    // Numbers in the classic locale whatever the global one (the pattern of
    // A-gf-core-11-F1).
    detail::prepare_json_stream(output);
    output << "{\"capabilities\":" << capabilities.to_json()
           << ",\"live_windows\":" << live_windows
           << ",\"admitted\":" << admitted
           << ",\"retired\":" << retired
           << ",\"frame_requests\":" << frame_requests
           << ",\"frame_reports\":" << frame_reports
           << ",\"rejected_requests\":" << rejected_requests
           << ",\"policy_hides\":" << policy_hides
           << ",\"policy_shows\":" << policy_shows
           << ",\"follow_moves\":" << follow_moves
           << ",\"clamped_follow_moves\":" << clamped_follow_moves
           << ",\"size_clamped_frames\":" << size_clamped_frames
           << ",\"unfit_frames\":" << unfit_frames
           << ",\"application_active\":" << (application_active ? "true" : "false")
           << ",\"started\":" << (started ? "true" : "false")
           << ",\"shutdown\":" << (shutdown ? "true" : "false") << '}';
    return output.str();
}

HostWindowing::HostWindowing(HostCapabilities capabilities)
    : ui_thread_(stxlib::current_thread()) {
    snapshot_.capabilities = std::move(capabilities);
    windows_.reserve(maximum_windows);
}

HostWindowing::~HostWindowing() = default;

HostServiceStatus HostWindowing::reject(HostServiceError error) noexcept {
    ++snapshot_.rejected_requests;
    const HostServiceStatus status{error};
    return status;
}

HostServiceStatus HostWindowing::validate_request(HostCapability capability) noexcept {
    if (stxlib::current_thread() != ui_thread_) {
        return reject(HostServiceError::wrong_thread);
    }
    if (snapshot_.shutdown) {
        return reject(HostServiceError::after_shutdown);
    }
    if (!snapshot_.capabilities.supports(capability)) {
        return reject(HostServiceError::unsupported);
    }
    return {};
}

HostServiceStatus HostWindowing::validate_window_request(HostCapability capability,
                                                         HostWindowId window) noexcept {
    const HostServiceStatus status = validate_request(capability);
    if (!status.accepted()) {
        return status;
    }
    if (record(window) == nullptr) {
        return reject(HostServiceError::invalid_argument);
    }
    return {};
}

HostWindowing::WindowRecord* HostWindowing::record(HostWindowId window) noexcept {
    if (!window.valid()) {
        return nullptr;
    }
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].id == window) {
            return &windows_[index];
        }
    }
    return nullptr;
}

const HostWindowing::WindowRecord* HostWindowing::record(HostWindowId window) const noexcept {
    if (!window.valid()) {
        return nullptr;
    }
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].id == window) {
            return &windows_[index];
        }
    }
    return nullptr;
}

HostWindowFrameResult HostWindowing::frame(HostWindowId window) {
    HostWindowFrameResult result;
    result.status = validate_window_request(HostCapability::window_frames, window);
    if (!result.status.accepted()) {
        return result;
    }
    result = frame_impl(window);
    if (result.status.accepted() && !valid_frame(result.frame)) {
        result.status = reject(HostServiceError::backend_failure);
        result.frame = {};
    } else if (!result.status.accepted()) {
        ++snapshot_.rejected_requests;
    }
    return result;
}

HostServiceStatus HostWindowing::request_frame(HostWindowId window, Rect content) {
    HostServiceStatus status = validate_window_request(HostCapability::window_frames, window);
    if (!status.accepted()) {
        return status;
    }
    if (!valid_frame_request(content)) {
        return reject(HostServiceError::invalid_argument);
    }
    ++snapshot_.frame_requests;
    status = request_frame_impl(window, content);
    if (!status.accepted()) {
        ++snapshot_.rejected_requests;
    }
    return status;
}

HostScreenPointResult HostWindowing::pointer_position() {
    HostScreenPointResult result;
    result.status = validate_request(HostCapability::screen_pointer);
    if (!result.status.accepted()) {
        return result;
    }
    result = pointer_position_impl();
    if (result.status.accepted() && !valid_desktop_point(result.position)) {
        result.status = reject(HostServiceError::backend_failure);
        result.position = {};
    } else if (!result.status.accepted()) {
        ++snapshot_.rejected_requests;
    }
    return result;
}

HostWindowAtResult HostWindowing::window_at(DesktopLogicalPoint point) {
    HostWindowAtResult result;
    result.status = validate_request(HostCapability::window_at_point);
    if (!result.status.accepted()) {
        return result;
    }
    if (!valid_desktop_point(point)) {
        result.status = reject(HostServiceError::invalid_argument);
        return result;
    }
    result = window_at_impl(point);
    if (!result.status.accepted()) {
        ++snapshot_.rejected_requests;
        result.window = {};
        return result;
    }
    // A native answer naming a window the table no longer holds (one being
    // destroyed in this turn) is reported as no window.
    if (result.window.valid() && record(result.window) == nullptr) {
        result.window = {};
    }
    return result;
}

HostServiceStatus HostWindowing::bring_to_front(HostWindowId window) {
    HostServiceStatus status = validate_window_request(HostCapability::window_ordering, window);
    if (!status.accepted()) {
        return status;
    }
    status = bring_to_front_impl(window);
    if (!status.accepted()) {
        ++snapshot_.rejected_requests;
    }
    return status;
}

HostServiceStatus HostWindowing::destroy_window(HostWindowId window) {
    HostServiceStatus status = validate_window_request(HostCapability::runtime_windows, window);
    if (!status.accepted()) {
        return status;
    }
    if (window == primary_) {
        return reject(HostServiceError::invalid_argument);
    }
    // A window the program opened over this one refuses the destroy. The
    // popup-kind windows the run keeps for it do not: a Window's warm Popup
    // slots (PopupStandby: a drop-down's list, a menu) and its tooltip
    // (TransientWindow) stay open, hidden, for the window's whole life, and
    // the program never opened them, so it cannot close them first. Before
    // this they made every window that had once shown a drop-down
    // undestroyable: Plan Paint's Settings dialog, after a choice from its
    // Canvas surround list, refused OK, Cancel and Escape, all of which
    // destroy its window.
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        const WindowRecord& owned = windows_[index];
        if (owned.owner == window && owned.kind != HostWindowKind::popup) {
            return reject(HostServiceError::invalid_argument);
        }
    }
    // The popups go first, each through this function, so a popup's own
    // popups go before it and each closed callback runs. Each accepted
    // destroy retires one record, so the loop ends. A refusal is returned
    // with this window open and the popups already destroyed gone.
    // The next to go is found by descending from this window's first popup
    // through each popup's first popup, to one with no popup of its own (or
    // one owning a window that is not a popup, whose destroy refuses): the
    // order a recursive destroy takes, while this function recurses one
    // level only, however long a chain of popups is (STXC E1).
    for (;;) {
        HostWindowId popup = first_popup_of(windows_, window);
        if (!popup.valid()) {
            break;
        }
        while (!owns_other_than_popups(windows_, popup)) {
            const HostWindowId below = first_popup_of(windows_, popup);
            if (!below.valid()) {
                break;
            }
            popup = below;
        }
        status = destroy_window(popup);
        if (!status.accepted()) {
            return status;
        }
    }
    // A closed callback may have opened another window over this one.
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].owner == window) {
            return reject(HostServiceError::invalid_argument);
        }
    }
    if (record(window) == nullptr) {
        return reject(HostServiceError::after_shutdown);
    }
    status = destroy_window_impl(window);
    if (!status.accepted()) {
        ++snapshot_.rejected_requests;
        return status;
    }
    // The adapter retires the window as its native close completes; make
    // sure no stale record survives an adapter that did not.
    retire(window);
    return status;
}

namespace {
// Counts one run_modal call for the length of its nested loop, whatever
// way the loop ends (an exception from a callback included).
struct ModalDepthScope final {
    std::size_t* depth{};
    explicit ModalDepthScope(std::size_t& counted) noexcept : depth(&counted) { ++(*depth); }
    ~ModalDepthScope() { --(*depth); }
    ModalDepthScope(const ModalDepthScope&) = delete;
    ModalDepthScope& operator=(const ModalDepthScope&) = delete;
};
} // namespace

HostServiceStatus HostWindowing::run_modal(HostWindowId window) {
    const HostServiceStatus status = validate_window_request(HostCapability::runtime_windows, window);
    if (!status.accepted()) {
        return status;
    }
    if (!supports_modal_windows()) {
        return reject(HostServiceError::unsupported);
    }
    const WindowRecord& entry = *record(window);
    const bool popup = entry.kind == HostWindowKind::popup;
    const bool floating = host_window_kind_traits(entry.kind).floating;
    if (!entry.owner.valid() || popup || floating) {
        return reject(HostServiceError::invalid_argument);
    }
    if (modal_depth_ >= maximum_modal_depth) {
        return reject(HostServiceError::modal_limit);
    }
    const ModalDepthScope depth{modal_depth_};
    const HostServiceStatus ran = run_modal_impl(window);
    if (!ran.accepted()) {
        ++snapshot_.rejected_requests;
    }
    return ran;
}

HostServiceStatus HostWindowing::run_modal_impl(HostWindowId) {
    const HostServiceStatus status{HostServiceError::unsupported};
    return status;
}

namespace {

// Every monitor a query reports raises the largest screen, which a window's
// raster reserves for (screen_extent.hpp); a refused query reports none.
void note_monitor_sizes(const HostMonitorResult& result) noexcept {
    for (const HostMonitor& monitor : result.monitors) {
        detail::note_screen_size(Size{monitor.frame.width, monitor.frame.height});
    }
}

} // namespace

HostMonitorResult HostWindowing::query_monitors() {
    HostMonitorResult result;
    result.status = validate_request(HostCapability::monitor_geometry);
    if (!result.status.accepted()) {
        return result;
    }
    result = query_monitors_impl();
    if (result.status.accepted() && result.monitors.empty()) {
        result.status = reject(HostServiceError::backend_failure);
    } else if (!result.status.accepted()) {
        ++snapshot_.rejected_requests;
        result.monitors.clear();
    }
    note_monitor_sizes(result);
    return result;
}

HostServiceStatus HostWindowing::query_monitors(HostMonitorResult& result) {
    result.status = validate_request(HostCapability::monitor_geometry);
    if (!result.status.accepted()) {
        result.monitors.clear();
        return result.status;
    }
    query_monitors_into_impl(result);
    if (result.status.accepted() && result.monitors.empty()) {
        result.status = reject(HostServiceError::backend_failure);
    } else if (!result.status.accepted()) {
        ++snapshot_.rejected_requests;
        result.monitors.clear();
    }
    note_monitor_sizes(result);
    return result.status;
}

void HostWindowing::query_monitors_into_impl(HostMonitorResult& result) {
    result = query_monitors_impl();
}

stxlib::Optional<HostWindowId> HostWindowing::find(std::string_view stable_id) const noexcept {
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].stable_id == stable_id) {
            return stxlib::Optional<HostWindowId>::of(windows_[index].id);
        }
    }
    return stxlib::Optional<HostWindowId>::none();
}

bool HostWindowing::live(HostWindowId window) const noexcept {
    const bool result = record(window) != nullptr;
    return result;
}

stxlib::Optional<HostWindowKind> HostWindowing::kind(HostWindowId window) const noexcept {
    const WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return stxlib::Optional<HostWindowKind>::none();
    }
    return stxlib::Optional<HostWindowKind>::of((*entry).kind);
}

stxlib::Optional<HostWindowId> HostWindowing::owner(HostWindowId window) const noexcept {
    const WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return stxlib::Optional<HostWindowId>::none();
    }
    return stxlib::Optional<HostWindowId>::of((*entry).owner);
}

HostWindowingSnapshot HostWindowing::snapshot() const {
    HostWindowingSnapshot result = snapshot_;
    result.live_windows = windows_.size();
    return result;
}

void HostWindowing::shutdown() noexcept {
    snapshot_.shutdown = true;
    windows_.clear();
}

bool HostWindowing::admission_valid(const HostWindowDescription& description) const noexcept {
    if (!valid_stable_id(description.stable_id) || find(description.stable_id).present()) {
        return false;
    }
    const bool has_owner = description.owner.valid();
    if (has_owner && record(description.owner) == nullptr) {
        return false;
    }
    if (description.kind == HostWindowKind::primary) {
        // One primary window, admitted first, without an owner.
        const bool first_primary = !has_owner && !primary_.valid() && !snapshot_.started;
        return first_primary;
    }
    if (!primary_.valid()) {
        return false;
    }
    if (description.kind == HostWindowKind::standard && !has_owner) {
        return false;
    }
    if (description.kind == HostWindowKind::popup && !has_owner) {
        return false;
    }
    // A floating window is owned by the primary window itself.
    const bool floating = host_window_kind_traits(description.kind).floating;
    if (floating && description.owner != primary_) {
        return false;
    }
    return true;
}

bool HostWindowing::supports_popup_windows() const noexcept {
    return false;
}

bool HostWindowing::supports_splash_windows() const noexcept {
    return false;
}

bool HostWindowing::transient_windows_translucent() const noexcept {
    return true;
}

bool HostWindowing::supports_modal_windows() const noexcept {
    return false;
}

HostWindowAdmission HostWindowing::admit(const HostWindowDescription& description) {
    HostWindowAdmission result;
    if (stxlib::current_thread() != ui_thread_) {
        result.status = reject(HostServiceError::wrong_thread);
        return result;
    }
    if (snapshot_.shutdown) {
        result.status = reject(HostServiceError::after_shutdown);
        return result;
    }
    if (snapshot_.started && !snapshot_.capabilities.supports(HostCapability::runtime_windows)) {
        result.status = reject(HostServiceError::unsupported);
        return result;
    }
    if (description.kind == HostWindowKind::popup && !supports_popup_windows()) {
        result.status = reject(HostServiceError::unsupported);
        return result;
    }
    if (description.kind == HostWindowKind::popup && host_transient_is_splash(description.transient) &&
        !supports_splash_windows()) {
        result.status = reject(HostServiceError::unsupported);
        return result;
    }
    if (!admission_valid(description)) {
        result.status = reject(HostServiceError::invalid_argument);
        return result;
    }
    const bool primary = description.kind == HostWindowKind::primary;
    const bool floating = host_window_kind_traits(description.kind).floating;
    const bool floating_full = floating && floating_window_count() >= maximum_floating_windows;
    if (windows_.size() >= maximum_windows || floating_full) {
        result.status = reject(HostServiceError::too_large);
        return result;
    }
    WindowRecord entry;
    entry.id = HostWindowId{next_window_};
    entry.stable_id.assign(description.stable_id);
    entry.owner = description.owner;
    entry.kind = description.kind;
    ++next_window_;
    windows_.push_back(std::move(entry));
    if (primary) {
        primary_ = windows_.back().id;
    }
    ++snapshot_.admitted;
    result.window = windows_.back().id;
    return result;
}

void HostWindowing::mark_started() noexcept {
    snapshot_.started = true;
}

void HostWindowing::retire(HostWindowId window) noexcept {
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (windows_[index].id != window) {
            continue;
        }
        windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(index));
        ++snapshot_.retired;
        return;
    }
}

void HostWindowing::report_frame(HostWindowId window, const HostWindowFrame& frame) {
    if (stxlib::current_thread() != ui_thread_ || snapshot_.shutdown) {
        return;
    }
    WindowRecord* entry = record(window);
    if (entry == nullptr || !valid_frame(frame)) {
        return;
    }
    (*entry).frame.set(frame);
    ++snapshot_.frame_reports;
    const HostWindowFrameEvent event{window, frame};
    // The host's windowing outlives its windows (held); a handler may have
    // destroyed the window, which is looked up again below.
    detail::call_out_held(frame_changed_, event);
    // A handler may have destroyed the window; look it up again.
    WindowRecord* reported = record(window);
    if (reported == nullptr || snapshot_.shutdown) {
        return;
    }
    const HostWindowKindTraits traits = host_window_kind_traits((*reported).kind);
    if (window == primary_) {
        if (!(*reported).minimized()) {
            follow_primary(*reported);
        }
    } else if (traits.follows_main_window) {
        learn_offset(*reported);
    }
    // Floating windows follow the primary window and are clamped by that
    // policy; popups are placed by their owners. The rest keep their size
    // within the work area (stage VA). Looked up again: following may have
    // reached handlers.
    WindowRecord* placed = record(window);
    // Only a window the adapter has finished creating (window_created): its
    // first frame is reported before its model can hear of a change.
    if (placed == nullptr || snapshot_.shutdown || !(*placed).created() || traits.floating || traits.popup ||
        (*placed).minimized()) {
        return;
    }
    fit_frame_to_work_area(window);
}

namespace {

// A full-screen window covers its monitor's whole frame, which is larger
// than the work area wherever a taskbar, dock or menu bar takes part of it:
// that is not an oversized window.
constexpr double frame_tolerance = 0.5;

bool covers_frame(Rect outer, Rect frame) noexcept {
    const bool covers = std::abs(outer.x - frame.x) <= frame_tolerance &&
                        std::abs(outer.y - frame.y) <= frame_tolerance &&
                        std::abs(outer.width - frame.width) <= frame_tolerance &&
                        std::abs(outer.height - frame.height) <= frame_tolerance;
    return covers;
}

} // namespace

void HostWindowing::fit_frame_to_work_area(HostWindowId window) {
    // Without monitor geometry or frame requests there is nothing to fit
    // against or with; asking would count a refusal at every report.
    const bool able = snapshot_.capabilities.supports(HostCapability::monitor_geometry) &&
                      snapshot_.capabilities.supports(HostCapability::window_frames);
    if (!able) {
        return;
    }
    const WindowRecord* entry = record(window);
    if (entry == nullptr || !(*entry).frame.present()) {
        return;
    }
    const HostWindowFrame frame = *(*entry).frame.value();
    if (!query_monitors(fit_monitors_).accepted() || fit_monitors_.monitors.empty()) {
        return;
    }
    const Rect outer = frame.outer;
    const DesktopLogicalPoint centre{outer.x + outer.width * 0.5, outer.y + outer.height * 0.5};
    const std::span<const HostMonitor> monitors(fit_monitors_.monitors.data(), fit_monitors_.monitors.size());
    const HostMonitor& monitor = monitors[nearest_logical_monitor(monitors, centre)];
    const Rect work = monitor.work_area;
    const bool oversized = outer.width > work.width + frame_tolerance || outer.height > work.height + frame_tolerance;
    // query_monitors is a call-out: the window may be gone after it.
    WindowRecord* writable = record(window);
    if (writable == nullptr) {
        return;
    }
    if (!oversized || covers_frame(outer, monitor.frame)) {
        (*writable).size_clamp_request.reset();
        return;
    }
    // The decorations keep their size: the client area gives up what the
    // outer rectangle does.
    const Rect fitted = fit_to_work_area(outer, work);
    const Rect content{frame.content.x + (fitted.x - outer.x), frame.content.y + (fitted.y - outer.y),
                       frame.content.width - (outer.width - fitted.width),
                       frame.content.height - (outer.height - fitted.height)};
    if ((*writable).size_clamp_request.present() && *(*writable).size_clamp_request.value() == content) {
        // Asked for before, and the frame kept its size.
        ++snapshot_.unfit_frames;
        return;
    }
    (*writable).size_clamp_request.set(content);
    // The request may report the new frame before it returns (report_frame
    // runs again and finds it fits), or reach handlers that destroy the
    // window: nothing of the record is read after it.
    const HostServiceStatus status = request_frame(window, content);
    if (status.accepted()) {
        ++snapshot_.size_clamped_frames;
    } else {
        ++snapshot_.unfit_frames;
    }
}

std::size_t HostWindowing::floating_window_count() const noexcept {
    std::size_t count = 0U;
    for (std::size_t index = 0U; index < windows_.size(); ++index) {
        if (host_window_kind_traits(windows_[index].kind).floating) {
            ++count;
        }
    }
    return count;
}

bool HostWindowing::policy_visible(HostWindowId window) const noexcept {
    const WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return false;
    }
    const HostWindowKindTraits traits = host_window_kind_traits((*entry).kind);
    if (!traits.floating) {
        return (*entry).requested_visible;
    }
    const WindowRecord* primary = record(primary_);
    const bool primary_minimized = primary != nullptr && (*primary).minimized();
    const bool hidden_by_inactivity = traits.hides_when_application_inactive &&
                                      !(*entry).shown_while_inactive && !snapshot_.application_active;
    const bool visible = (*entry).requested_visible && !hidden_by_inactivity && !primary_minimized;
    return visible;
}

HostServiceStatus HostWindowing::settle_visibility(WindowRecord& entry) {
    if (!entry.created()) {
        return {};
    }
    const HostWindowId window = entry.id;
    const bool floating = host_window_kind_traits(entry.kind).floating;
    const bool wanted = policy_visible(window);
    if (wanted == entry.shown()) {
        // An opposite ask still outstanding stays: its answer settles the
        // wish again (report_shown).
        if (entry.asked_host == std::optional<bool>(wanted)) {
            entry.asked_host.reset();
        }
        return {};
    }
    if (entry.asked_host == std::optional<bool>(wanted)) {
        // Asked already; the adapter's confirmation settles it.
        return {};
    }
    // Recorded before the call: an adapter may confirm within it.
    entry.asked_host = wanted;
    const HostServiceStatus status = wanted ? show_impl(window) : hide_impl(window);
    WindowRecord* current = record(window);
    if (current == nullptr) {
        return status;
    }
    if (!status.accepted()) {
        if ((*current).asked_host == std::optional<bool>(wanted)) {
            (*current).asked_host.reset();
        }
        if (!floating) {
            ++snapshot_.rejected_requests;
        }
        return status;
    }
    if (floating && wanted) {
        ++snapshot_.policy_shows;
    } else if (floating) {
        ++snapshot_.policy_hides;
    }
    return status;
}

void HostWindowing::apply_floating_visibility() {
    // A native show or hide may reach handlers that open or destroy windows;
    // walk a copy of the identities (at most maximum_windows).
    stxlib::InlineVector<HostWindowId, maximum_windows> identities{};
    for (const WindowRecord& window : windows_) {
        if (host_window_kind_traits(window.kind).floating && !identities.push(window.id)) {
            break;
        }
    }
    for (const HostWindowId identity : identities) {
        WindowRecord* entry = record(identity);
        if (entry != nullptr) {
            static_cast<void>(settle_visibility(*entry));
        }
    }
}

bool HostWindowing::window_created(HostWindowId window, bool initially_visible) noexcept {
    WindowRecord* entry = record(window);
    if (entry == nullptr || (*entry).created()) {
        return false;
    }
    // A wish the program voiced before creation stands; otherwise the
    // description's visibility is the wish.
    if (!(*entry).wish_voiced) {
        (*entry).requested_visible = initially_visible;
    }
    // The host state: shown if the adapter confirmed a show before
    // creation, else hidden.
    (*entry).apply(WindowRecordEvent::created);
    const HostWindowKindTraits traits = host_window_kind_traits((*entry).kind);
    // The wish read now, after the window's ready callbacks.
    const bool adapter_shows = !traits.floating && (*entry).requested_visible && !(*entry).shown() &&
                               (*entry).asked_host != std::optional<bool>(true);
    if (adapter_shows) {
        // Asked of the adapter by this answer; its confirmation settles it.
        (*entry).asked_host = true;
    } else {
        try {
            static_cast<void>(settle_visibility(*entry));
        } catch (...) {
            // The adapter's show or hide failed; the host state stays and the
            // next change settles again.
        }
    }
    // The first frame was reported before the window was wired to its
    // model; now it is, an oversized frame can be fitted (stage VA).
    if (traits.floating || traits.popup) {
        return adapter_shows;
    }
    try {
        fit_frame_to_work_area(window);
    } catch (...) {
        // The adapter's frame request failed; the window keeps its frame and
        // its next report tries again.
    }
    return adapter_shows;
}

void HostWindowing::report_shown(HostWindowId window, bool shown) noexcept {
    if (stxlib::current_thread() != ui_thread_) {
        return;
    }
    WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return;
    }
    (*entry).apply(shown ? WindowRecordEvent::shown : WindowRecordEvent::hidden);
    // Only the answer to our own ask settles. A change the host made unasked
    // (the user's close hiding a hide_on_close window before
    // report_hidden_on_close, a direct native show or hide) is recorded and
    // not fought: the next change of the wish settles it.
    const bool answered = (*entry).asked_host == std::optional<bool>(shown);
    if (!answered || snapshot_.shutdown) {
        return;
    }
    (*entry).asked_host.reset();
    // A wish that changed while the ask was outstanding is asked now. An
    // adapter reports a failed show or hide in its status; one that throws
    // from inside its own report has nowhere to send it, so it fails fast
    // (STXC-EXC: the fail-fast gate is the declared edge).
    static_cast<void>(detail::call_failing_fast("host_windowing.report_shown", &HostWindowing::settle_visibility,
                                                *this, *entry));
}

void HostWindowing::report_program_visibility(HostWindowId window, bool visible) noexcept {
    if (stxlib::current_thread() != ui_thread_ || snapshot_.shutdown) {
        return;
    }
    WindowRecord* entry = record(window);
    if (entry == nullptr || host_window_kind_traits((*entry).kind).floating) {
        return;
    }
    (*entry).requested_visible = visible;
    if (!(*entry).created()) {
        (*entry).wish_voiced = true;
    }
    // The handle asks the host now, unless the host is there already.
    if ((*entry).shown() == visible) {
        // An opposite ask still outstanding stays (settle_visibility).
        if ((*entry).asked_host == std::optional<bool>(visible)) {
            (*entry).asked_host.reset();
        }
    } else {
        (*entry).asked_host = visible;
    }
}

HostServiceStatus HostWindowing::set_visible(HostWindowId window, bool visible) {
    if (stxlib::current_thread() != ui_thread_) {
        return reject(HostServiceError::wrong_thread);
    }
    if (snapshot_.shutdown) {
        return reject(HostServiceError::after_shutdown);
    }
    WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return reject(HostServiceError::invalid_argument);
    }
    (*entry).requested_visible = visible;
    if (!(*entry).created()) {
        // The wish waits for window_created, which acts on it.
        (*entry).wish_voiced = true;
        return {};
    }
    const bool floating = host_window_kind_traits((*entry).kind).floating;
    const HostServiceStatus status = settle_visibility(*entry);
    return floating ? HostServiceStatus{} : status;
}

HostServiceStatus HostWindowing::set_shown_while_inactive(HostWindowId window, bool shown) {
    if (stxlib::current_thread() != ui_thread_) {
        return reject(HostServiceError::wrong_thread);
    }
    if (snapshot_.shutdown) {
        return reject(HostServiceError::after_shutdown);
    }
    WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return reject(HostServiceError::invalid_argument);
    }
    (*entry).shown_while_inactive = shown;
    static_cast<void>(settle_visibility(*entry));
    return {};
}

void HostWindowing::report_application_active(bool active) {
    if (stxlib::current_thread() != ui_thread_ || snapshot_.shutdown) {
        return;
    }
    if (snapshot_.application_active == active) {
        return;
    }
    snapshot_.application_active = active;
    apply_floating_visibility();
}

void HostWindowing::report_minimized(HostWindowId window, bool minimized) {
    if (stxlib::current_thread() != ui_thread_ || snapshot_.shutdown) {
        return;
    }
    WindowRecord* entry = record(window);
    // Only a created window has a native window the OS can minimise; a
    // window shown again after a minimise becomes shown.
    if (entry == nullptr || !(*entry).created() || (*entry).minimized() == minimized) {
        return;
    }
    // A hidden window is not minimised (next() keeps it hidden).
    (*entry).apply(minimized ? WindowRecordEvent::minimized : WindowRecordEvent::restored);
    if (window == primary_) {
        apply_floating_visibility();
    }
}

void HostWindowing::report_hidden_on_close(HostWindowId window) noexcept {
    WindowRecord* entry = record(window);
    if (entry == nullptr) {
        return;
    }
    (*entry).requested_visible = false;
    // The adapter hid it (the host state), minimised or not (THROW_INVENTORY
    // W8: minimized stayed set); nothing is asked of the host any more.
    (*entry).apply(WindowRecordEvent::hidden);
    (*entry).asked_host.reset();
}

void HostWindowing::follow_primary(WindowRecord& primary) {
    const HostWindowId primary_id = primary.id;
    // The primary window's frame now, from the platform: a report may be
    // older than the native state (macOS posts move notifications late).
    const HostWindowFrameResult current = frame_impl(primary_id);
    WindowRecord* main = record(primary_id);
    if (main == nullptr) {
        return;
    }
    // Without a report from either, the primary window is taken to be at
    // the origin with no size.
    HostWindowFrame main_frame = (*main).frame.value_or(HostWindowFrame{});
    if (current.status.accepted()) {
        main_frame = current.frame;
    }
    const Point main_origin{main_frame.content.x, main_frame.content.y};
    (*main).followed_origin.set(main_origin);

    // At most maximum_floating_windows: a push past them refuses.
    stxlib::InlineVector<HostWindowId, maximum_floating_windows> followers{};
    for (const WindowRecord& candidate : windows_) {
        if (followers.full()) {
            break;
        }
        if (candidate.owner != primary_id || candidate.frame.absent() || candidate.offset.absent()) {
            continue;
        }
        if (!host_window_kind_traits(candidate.kind).follows_main_window) {
            continue;
        }
        static_cast<void>(followers.push(candidate.id));
    }
    if (followers.empty()) {
        return;
    }
    // The work areas to clamp to: none, so no clamping, when the platform
    // cannot list its monitors.
    HostMonitorResult monitors = query_monitors_impl();
    if (!monitors.status.accepted()) {
        monitors.monitors.clear();
    }
    for (const HostWindowId follower_id : followers) {
        if (record(follower_id) == nullptr) {
            continue;
        }
        // The follower's frame now; the native call may reach handlers that
        // destroy it, so its record is looked up again afterwards.
        const HostWindowFrameResult fresh = frame_impl(follower_id);
        WindowRecord* follower = record(follower_id);
        if (follower == nullptr) {
            continue;
        }
        // Both were known when the follower was chosen and are never
        // forgotten; the empty values only answer a record that was replaced.
        HostWindowFrame frame = (*follower).frame.value_or(HostWindowFrame{});
        if (fresh.status.accepted()) {
            frame = fresh.frame;
        }
        const Point offset = (*follower).offset.value_or(Point{});
        const FollowPlacement placement =
            follow_placement(frame, main_origin, offset, monitors.monitors, main_frame.outer);
        const Point placed_origin{placement.content.x, placement.content.y};
        if (same_point(placed_origin, {frame.content.x, frame.content.y})) {
            continue;
        }
        // Remember the placement before asking for it: Win32 reports the
        // move before request_frame_impl returns.
        remember_policy_target(*follower, placed_origin);
        ++snapshot_.follow_moves;
        if (placement.clamped) {
            ++snapshot_.clamped_follow_moves;
        }
        static_cast<void>(request_frame_impl(follower_id, placement.content));
    }
}

void HostWindowing::remember_policy_target(WindowRecord& follower, Point origin) noexcept {
    // Most recent first: every target moves one place back and the oldest of
    // the recent_targets.size() falls out.
    for (std::size_t slot = follower.recent_targets.size() - 1U; slot > 0U; --slot) {
        follower.recent_targets[slot] = follower.recent_targets[slot - 1U];
    }
    follower.recent_targets[0] = origin;
    if (follower.recent_target_count < follower.recent_targets.size()) {
        ++follower.recent_target_count;
    }
}

void HostWindowing::learn_offset(WindowRecord& follower) {
    const HostWindowId follower_id = follower.id;
    const WindowRecord* main = record(follower.owner);
    if (main == nullptr || (*main).frame.absent() || (*main).minimized()) {
        return;
    }
    const HostWindowId primary_id = (*main).id;
    const HostWindowFrameResult main_now = frame_impl(primary_id);
    main = record(primary_id);
    if (main == nullptr) {
        return;
    }
    Rect main_content = (*main).frame.value_or(HostWindowFrame{}).content;
    if (main_now.status.accepted()) {
        main_content = main_now.frame.content;
    }
    const Point main_origin{main_content.x, main_content.y};
    // The primary window has moved since its followers were placed: this
    // move is the platform carrying the follower (macOS child windows), and
    // the primary window's own report places it.
    const Point* const followed = (*main).followed_origin.value();
    if (followed != nullptr && !same_point(main_origin, *followed)) {
        return;
    }
    const HostWindowFrameResult follower_now = frame_impl(follower_id);
    WindowRecord* entry = record(follower_id);
    if (entry == nullptr) {
        return;
    }
    // Without a report from either, the follower is taken to be at the
    // origin.
    Rect content = (*entry).frame.value_or(HostWindowFrame{}).content;
    if (follower_now.status.accepted()) {
        content = follower_now.frame.content;
    }
    const Point origin{content.x, content.y};
    for (std::size_t slot = 0U; slot < (*entry).recent_target_count; ++slot) {
        if (same_point(origin, (*entry).recent_targets[slot])) {
            return;
        }
    }
    const Point offset{origin.x - main_origin.x, origin.y - main_origin.y};
    const Point* const known_offset = (*entry).offset.value();
    if (known_offset != nullptr && same_point(offset, *known_offset)) {
        return;
    }
    (*entry).offset.set(offset);
    (*entry).recent_target_count = 0U;
}

} // namespace gui_forms

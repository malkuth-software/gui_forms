#include "../../../core/collections/vector.hpp"
#include "automation_calls.hpp"

#include "../../../core/host/session/model_dialogs.hpp"
#include "../../../core/host/session/session_directory.hpp"
#include "../marks/automation_marks_internal.hpp"

#include "gui_forms/automation/marks/automation_marks.hpp"
#include "gui_forms/controls/layout_audit.hpp"
#include "gui_forms/host/session/host_session.hpp"
#include "gui_forms/semantics/contracts/semantic_contracts.hpp"
#include "gui_forms/semantics/guidelines/window_guidelines.hpp"
#include "gui_forms/visual_inspection/types/visual_inspection_types.hpp"
#include "gui_forms/window.hpp"
#include "../../../platform/stxlib_bridge.hpp"
#include "stxlib/rounding.hpp"

#include <stxlib/files.hpp>
#include <stxlib/path.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms::automation::detail {
namespace {

// The most visual records and paint operations one inspect reads.
constexpr std::size_t inspect_control_limit = 4096U;
constexpr std::size_t inspect_operation_limit = 64U;
// The most bytes one inspect section may append before it is cut.
constexpr std::size_t inspect_section_limit = 64U * 1024U;

std::string number_text(double value) {
    std::string text = std::to_string(value);
    // to_string writes six decimals: trim the zeros it pads with.
    const std::size_t dot = text.find('.');
    if (dot != std::string::npos) {
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
    }
    return text;
}

std::string rect_text(Rect rect) {
    std::string text = number_text(rect.x) + "," + number_text(rect.y) + " " + number_text(rect.width) + "x" +
                       number_text(rect.height);
    return text;
}

const char* yes_no(bool value) noexcept { return value ? "yes" : "no"; }

// Resolves the optional "target" of a read; on a failure fills `reply`.
bool resolve_optional_target(std::span<const FlatNode> nodes, const JsonValue& arguments, std::size_t& index,
                             ToolReply& reply) {
    index = no_parent;
    const std::optional<std::string> target = text_member(arguments, "target");
    if (!target.has_value()) {
        return true;
    }
    const std::optional<std::string> within = text_member(arguments, "within");
    const ResolvedTarget resolved = resolve_target(nodes, *target, within.has_value() ? *within : std::string{});
    if (resolved.resolution == Resolution::found) {
        index = resolved.index;
        return true;
    }
    if (resolved.resolution == Resolution::ambiguous) {
        reply = ToolReply::failure(ToolError::ambiguous, "[" + *target + "] names more than one node", resolved.hint);
        return false;
    }
    reply = ToolReply::failure(ToolError::not_found, "no node [" + *target + "]", resolved.hint);
    return false;
}

const VisualControlInspection* find_record(const VisualInspectionSnapshot&& snapshot, std::uint64_t runtime) = delete;

const VisualControlInspection* find_record(const VisualInspectionSnapshot& snapshot, std::uint64_t runtime) {
    for (const VisualControlInspection& record : snapshot.controls) {
        if (record.runtime_id.value == runtime) {
            return &record;
        }
    }
    return nullptr;
}

// ---- the core's inspect sections -------------------------------------------

void state_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.node == nullptr) {
        text += "window: active " + std::string(yes_no((*request.window).active())) + ", occluded " +
                yes_no((*request.window).occluded()) + "\n";
        return;
    }
    VisualInspectionOptions options{};
    options.maximum_controls = inspect_control_limit;
    options.include_display_operations = false;
    const VisualInspectionSnapshot snapshot = (*request.window).visual_inspection_snapshot(options);
    const VisualControlInspection* const record =
        request.control == nullptr ? nullptr : find_record(snapshot, (*request.control).runtime_id().value);
    if (record == nullptr) {
        text += "no visual record for the node's control (outside the first " + std::to_string(inspect_control_limit) +
                " controls)\n";
        return;
    }
    const VisualControlStateSnapshot& state = (*record).state;
    // The snapshot's node may take focus through a part the control hides
    // (a search field's inner editor): said so, so the two reads agree
    // (MCP round 1).
    const bool node_focusable = has_semantic_state((*request.node).states, SemanticState::focusable);
    std::string focusable = yes_no(state.focusable || node_focusable);
    if (node_focusable && !state.focusable) {
        focusable += " (through an inner part; the control itself is not)";
    }
    if (!node_focusable && state.focusable) {
        focusable += " (the control; its node does not take focus)";
    }
    text += "visible " + std::string(yes_no(state.effectively_visible)) + ", enabled " +
            yes_no(state.effectively_enabled) + ", focusable " + focusable + ", hovered " +
            yes_no(state.hovered) + ", pressed " + yes_no(state.pressed) + ", captured " +
            yes_no(state.pointer_captured) + ", status " + visual_status_name(state.visual_status) + "\n";
    text += "theme " + (*record).theme_id + ((*record).theme_override ? " (overridden)" : "") + ", plane " +
            paint_plane_name((*record).paint_plane) + "\n";
}

void layout_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.control == nullptr) {
        const Size size = (*request.window).client_size();
        text += "client " + number_text(size.width) + "x" + number_text(size.height) + " at scale " +
                number_text((*request.window).scale()) + "\n";
        return;
    }
    VisualInspectionOptions options{};
    options.maximum_controls = inspect_control_limit;
    options.include_display_operations = false;
    const VisualInspectionSnapshot snapshot = (*request.window).visual_inspection_snapshot(options);
    const VisualControlInspection* const record = find_record(snapshot, (*request.control).runtime_id().value);
    if (record == nullptr) {
        text += "no layout record for the node's control\n";
        return;
    }
    const VisualControlLayoutSnapshot& layout = (*record).layout;
    text += "requested " + rect_text(layout.requested_bounds) + "; arranged " + rect_text(layout.arranged_bounds) +
            "; absolute " + rect_text(layout.absolute_bounds) + "\n";
    text += "client " + rect_text(layout.client_rectangle) + "; visual " + rect_text(layout.visual_bounds) +
            "; clip " + rect_text(layout.effective_clip) + "\n";
    text += "dock " + std::string(dock_style_name(layout.dock)) + ", auto size " + yes_no(layout.auto_size) +
            ", clipped by ancestor " + yes_no(layout.clipped_by_ancestor) + ", fully clipped " +
            yes_no(layout.fully_clipped) + "\n";
}

// The layout audit (gui-study items 23 and 24) over the window: siblings
// meant to share an edge that differ by a device pixel or more, one gap
// resolving to different spacing, doubled insets and doubled lines, each
// naming the two controls and the owner that sets the value.
void alignment_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const Control::Ptr root = (*request.window).root();
    if (!root) {
        text += "no root control\n";
        return;
    }
    LayoutAuditOptions options{};
    options.scale = (*request.window).scale();
    const std::vector<LayoutFinding> findings = audit_layout(*root, options);
    if (findings.empty()) {
        text += "no findings\n";
        return;
    }
    for (const LayoutFinding& finding : findings) {
        text += describe_layout_finding(finding) + "\n";
    }
    if (findings.size() >= options.maximum_findings) {
        text += "... stopped at " + std::to_string(options.maximum_findings) + " findings\n";
    }
}

void paint_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.control == nullptr) {
        text += "paint names a target\n";
        return;
    }
    VisualInspectionOptions options{};
    options.maximum_controls = inspect_control_limit;
    options.maximum_operations_per_control = inspect_operation_limit;
    options.include_display_operations = true;
    const VisualInspectionSnapshot snapshot = (*request.window).visual_inspection_snapshot(options);
    const VisualControlInspection* const record = find_record(snapshot, (*request.control).runtime_id().value);
    if (record == nullptr) {
        text += "no paint record for the node's control\n";
        return;
    }
    if (!(*record).display_chunk.present()) {
        // No recording at all is not "0 operations" (MCP round 1).
        text += "no paint recorded for this control: it draws nothing of its own (its look may come from its "
                "children or its parent), or it has not been painted yet\n";
        return;
    }
    text += std::to_string((*record).total_display_operations) + " paint operations" +
            ((*record).display_chunk_current ? "" : " (not current: the control changed since it was painted)") +
            "\n";
    for (const VisualPaintOperationSnapshot& operation : (*record).display_operations) {
        text += "  " + std::to_string(operation.command_index) + " " +
                visual_paint_operation_name(operation.operation) + " " + rect_text(operation.rect) + "\n";
    }
    if ((*record).display_operations_truncated) {
        text += "  ... cut at " + std::to_string(inspect_operation_limit) + "\n";
    }
}

void metrics_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const Window& window = *request.window;
    text += window.metrics_snapshot().to_json();
    text += '\n';
}

void dispatcher_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const DispatcherSnapshot snapshot = (*request.window).dispatcher_snapshot();
    text += "pending " + std::to_string(snapshot.pending) + " (most " + std::to_string(snapshot.maximum_pending) +
            "), posted " + std::to_string(snapshot.posted) + ", invoked " + std::to_string(snapshot.invoked) +
            ", cancelled " + std::to_string(snapshot.cancelled) + ", faulted " + std::to_string(snapshot.faulted) +
            ", accepting " + yes_no(snapshot.accepting) + "\n";
}

// The invalidation trace's newest lines (SurfaceRoot::invalidation_trace),
// oldest first; a note when the trace is off for this run.
void invalidation_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (!SurfaceRoot::invalidation_traced()) {
        text += "the invalidation trace is off: start the program with GUI_FORMS_DIAGNOSTICS=invalidation\n";
        return;
    }
    for (const std::string& line : (*request.window).invalidation_trace()) {
        text += line + "\n";
    }
}

// The draw trace's rectangles as "x,y wxh; ...", "none" for an empty list.
std::string rect_list_text(std::span<const Rect> rectangles) {
    if (rectangles.empty()) {
        return std::string("none");
    }
    std::string text{};
    for (std::size_t index = 0U; index < rectangles.size(); ++index) {
        if (index != 0U) {
            text += "; ";
        }
        text += rect_text(rectangles[index]);
    }
    return text;
}

// Milliseconds from `origin` to `time`, as text.
std::string trace_offset_text(FrameTime origin, FrameTime time) {
    const std::chrono::nanoseconds since = std::chrono::duration_cast<std::chrono::nanoseconds>(time - origin);
    const double milliseconds = static_cast<double>(since.count()) / 1'000'000.0;
    std::string text = "+" + number_text(milliseconds) + " ms";
    return text;
}

const char* draw_kind_text(DrawTraceDrawKind kind) noexcept {
    switch (kind) {
    case DrawTraceDrawKind::platform_paint:
        return "platform paint";
    case DrawTraceDrawKind::host_present:
        return "host present";
    case DrawTraceDrawKind::platform_expose:
        return "platform expose";
    default:
        return "unknown";
    }
}

// One kept frame of the draw trace, its times from `origin`, the parts the
// host does not report as n/a (`host`).
void draw_frame_text(const DrawTraceFrame& frame, const DrawTraceHostReport& host, FrameTime origin,
                     std::string& text) {
    text += "frame " + std::to_string(frame.sequence) + " " + trace_offset_text(origin, frame.opened) +
            (frame.presented ? ", presented" : ", not presented") + "\n";
    text += "  overlay: " + rect_list_text(frame.overlay) + "\n";
    text += "  content: " + rect_list_text(frame.content) + "\n";
    text += "  band: " + rect_list_text(frame.band) + "\n";
    text += "  invalidated: " + (host.invalidations ? rect_list_text(frame.invalidated) : std::string("n/a")) + "\n";
    if (!host.draws) {
        text += "  drawn: n/a\n";
    } else if (frame.draws.empty()) {
        text += "  drawn: none\n";
    }
    for (const DrawTraceDraw& draw : frame.draws) {
        text += "  drawn: " + std::string(draw_kind_text(draw.kind)) + " " + trace_offset_text(origin, draw.started) +
                ", bounds " + rect_text(draw.bounds) + ", rects " +
                (host.draw_rectangles ? rect_list_text(draw.rectangles) : std::string("n/a")) + ", " +
                (host.draw_durations
                     ? number_text(static_cast<double>(draw.duration_nanoseconds) / 1'000'000.0) + " ms"
                     : std::string("duration n/a")) +
                "\n";
    }
    if (frame.rectangles_dropped != 0U) {
        text += "  dropped: " + std::to_string(frame.rectangles_dropped) + " past " +
                std::to_string(maximum_draw_trace_rectangles) + " a list\n";
    }
}

// The draw trace (SurfaceRoot::set_draw_trace), turned on and off with
// inspect's draw argument: the host and what it reports, then the newest
// kept frames that fit the section, oldest first.
void draw_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const Window& window = *request.window;
    const DrawTraceHostReport& host = window.draw_trace_host();
    const std::size_t limit = window.draw_trace_limit();
    const char* const host_name = host.host;
    text += "host " + std::string(host_name == nullptr ? "unreported" : host_name) + ": invalidations " +
            (host.invalidations ? "reported" : "n/a") + ", draws " + (host.draws ? "reported" : "n/a") +
            ", draw rects " + (host.draw_rectangles ? "reported" : "n/a") + ", durations " +
            (host.draw_durations ? "reported" : "n/a") + "\n";
    if (limit == 0U) {
        text += "the draw trace is off: inspect with draw \"on\" or a number of frames turns it on for this "
                "session\n";
        return;
    }
    std::vector<DrawTraceFrame> frames{};
    window.read_draw_trace(frames);
    text += "the draw trace keeps the last " + std::to_string(limit) + " frames; " + std::to_string(frames.size()) +
            " kept\n";
    if (frames.empty()) {
        return;
    }
    // Newest first into the budget, then written oldest first.
    const FrameTime origin = frames.front().opened;
    const std::size_t budget = inspect_section_limit - 1024U;
    std::vector<std::string> blocks{};
    std::size_t used = text.size();
    std::size_t index = frames.size();
    while (index > 0U) {
        --index;
        std::string block{};
        draw_frame_text(frames[index], host, origin, block);
        if (used + block.size() > budget) {
            ++index;
            break;
        }
        used += block.size();
        blocks.push_back(std::move(block));
    }
    if (index != 0U) {
        text += "... " + std::to_string(index) + " older frames left out\n";
    }
    for (std::vector<std::string>::const_reverse_iterator block = blocks.crbegin(); block != blocks.crend(); ++block) {
        text += *block;
    }
}

void interaction_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const InteractionSnapshot snapshot = (*request.window).interaction_snapshot();
    text += "pointer " + number_text(snapshot.pointer_position.x) + "," + number_text(snapshot.pointer_position.y) +
            (snapshot.pointer_inside ? " inside" : " outside") + "; buttons primary " + yes_no(snapshot.primary_down) +
            ", secondary " + yes_no(snapshot.secondary_down) + "; held keys " +
            std::to_string(snapshot.held_keys.size()) + "\n";
    text += "hovered #r" + std::to_string(snapshot.hovered.value) + ", pressed #r" +
            std::to_string(snapshot.pressed.value) + ", captured #r" + std::to_string(snapshot.captured.value) +
            "; hover raised " + yes_no(snapshot.hover_raised) + ", pending " + yes_no(snapshot.hover_pending) + "\n";
}

void session_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const HostSession* const session = gui_forms::detail::window_session(*request.window);
    if (session == nullptr) {
        text += "no host session\n";
        return;
    }
    text += (*session).snapshot().to_json();
    text += '\n';
}

void schema_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    if (request.node == nullptr) {
        text += "schema names a target\n";
        return;
    }
    const SemanticNode& node = *request.node;
    text += "role " + std::string(semantic_role_name(node.role));
    if (semantic_role_fallback(node.role) != node.role) {
        text += " (falls back to " + std::string(semantic_role_name(semantic_role_fallback(node.role))) + ")";
    }
    text += "; actions";
    if (node.actions.empty()) {
        text += " none";
    }
    for (const SemanticAction action : node.actions) {
        text += ' ';
        text += semantic_action_name(action);
        if (automation::detail::action_destructive_mark(node.stable_id, action)) {
            text += "(destructive)";
        }
    }
    text += '\n';
    if (!node.description.empty()) {
        text += "description: " + node.description + "\n";
    }
    if (!node.tool_tip.empty()) {
        text += "tooltip: " + node.tool_tip + "\n";
    }
}

// The window's semantic role-contract findings (gui-study item 15), one
// line each, over the whole window whatever the target.
void contracts_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    const SemanticSnapshot snapshot = whole_window_snapshot(*request.window);
    std::vector<SemanticContractFinding> findings{};
    audit_semantic_contracts(snapshot, findings);
    if (findings.empty()) {
        text += "every node keeps its role's contract (" + std::to_string(snapshot.node_count) + " nodes)\n";
        return;
    }
    text += std::to_string(findings.size()) + " contract findings over " + std::to_string(snapshot.node_count) +
            " nodes\n";
    for (const SemanticContractFinding& finding : findings) {
        text += semantic_contract_finding_text(finding);
        text += '\n';
    }
}

// The window's guideline findings (gui-study item 16): target size, named
// actions and rendered text contrast, over the whole window.
void guidelines_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    std::vector<WindowGuidelineFinding> findings{};
    bool rendered = audit_window_guidelines(*request.window, findings);
    // What its Popup slots show is part of it, in its own coordinates.
    for (std::size_t slot = 0U; slot < Window::maximum_popup_windows; ++slot) {
        const ShownPopupWindow shown = (*request.window).shown_popup_window(slot);
        if (shown.model == nullptr) {
            continue;
        }
        std::vector<WindowGuidelineFinding> inside{};
        rendered = audit_window_guidelines(*shown.model, inside) && rendered;
        for (WindowGuidelineFinding& finding : inside) {
            finding.bounds.x += shown.bounds.x;
            finding.bounds.y += shown.bounds.y;
            findings.push_back(std::move(finding));
        }
    }
    if (!rendered) {
        text += "no capture of the window: text contrast not read\n";
    }
    if (findings.empty()) {
        text += "every target, action and text keeps the guidelines\n";
        return;
    }
    const std::size_t found = findings.size();
    text += std::to_string(found) + " guideline findings\n";
    for (const WindowGuidelineFinding& finding : findings) {
        text += window_guideline_finding_text(finding);
        text += '\n';
    }
}

void clipboard_section(void* context, const InspectRequest& request, std::string& text) {
    static_cast<void>(context);
    // Ruling 24: readable only when the program allows it.
    if (!clipboard_readable_by_model()) {
        text += "the program does not let a model read the clipboard\n";
        return;
    }
    HostServices* const services = (*request.window).host_services();
    if (services == nullptr) {
        text += "no host clipboard\n";
        return;
    }
    const HostClipboardTextResult read = (*services).read_clipboard_text();
    if (!read.status.accepted() || !read.has_text) {
        text += "no text on the clipboard\n";
        return;
    }
    text += "clipboard: " + read.text_utf8 + "\n";
}

// Paints protected nodes' bounds out of a capture (study 9.1): opaque grey
// over each, in the capture's pixels. `origin` is the capture's top left in
// window coordinates.
void paint_out_protected(std::span<const FlatNode> nodes, std::size_t popup_slot, Point origin,
                         WindowCapture& capture) {
    const double scale = capture.scale > 0.0 ? capture.scale : 1.0;
    for (const FlatNode& node : nodes) {
        if (!node.protected_content() || node.popup_slot != popup_slot) {
            continue;
        }
        const double left = std::floor((node.bounds.x - origin.x) * scale);
        const double top = std::floor((node.bounds.y - origin.y) * scale);
        const double right = std::ceil((node.bounds.x + node.bounds.width - origin.x) * scale);
        const double bottom = std::ceil((node.bounds.y + node.bounds.height - origin.y) * scale);
        const double width = static_cast<double>(capture.pixel_width);
        const double height = static_cast<double>(capture.pixel_height);
        const std::uint32_t x0 = static_cast<std::uint32_t>(std::clamp(left, 0.0, width));
        const std::uint32_t y0 = static_cast<std::uint32_t>(std::clamp(top, 0.0, height));
        const std::uint32_t x1 = static_cast<std::uint32_t>(std::clamp(right, 0.0, width));
        const std::uint32_t y1 = static_cast<std::uint32_t>(std::clamp(bottom, 0.0, height));
        for (std::uint32_t y = y0; y < y1; ++y) {
            std::byte* const row = capture.bgra.data() + static_cast<std::size_t>(y) * capture.pixel_width * 4U;
            for (std::uint32_t x = x0; x < x1; ++x) {
                std::byte* const pixel = row + static_cast<std::size_t>(x) * 4U;
                pixel[0] = std::byte{0x80};
                pixel[1] = std::byte{0x80};
                pixel[2] = std::byte{0x80};
                pixel[3] = std::byte{0xFF};
            }
        }
    }
}

// Premultiplied source over: `layer` onto `canvas` with its top left at
// pixel (left, top) of the canvas, clipped to it.
void compose_over(WindowCapture& canvas, const WindowCapture& layer, std::int64_t left, std::int64_t top) noexcept {
    const std::int64_t canvas_width = static_cast<std::int64_t>(canvas.pixel_width);
    const std::int64_t canvas_height = static_cast<std::int64_t>(canvas.pixel_height);
    const std::size_t needed = static_cast<std::size_t>(layer.pixel_width) * layer.pixel_height * 4U;
    if (layer.bgra.size() < needed) {
        return;
    }
    for (std::uint32_t row = 0U; row < layer.pixel_height; ++row) {
        const std::int64_t target_row = top + static_cast<std::int64_t>(row);
        if (target_row < 0 || target_row >= canvas_height) {
            continue;
        }
        for (std::uint32_t column = 0U; column < layer.pixel_width; ++column) {
            const std::int64_t target_column = left + static_cast<std::int64_t>(column);
            if (target_column < 0 || target_column >= canvas_width) {
                continue;
            }
            const std::byte* const source =
                layer.bgra.data() + (static_cast<std::size_t>(row) * layer.pixel_width + column) * 4U;
            std::byte* const target =
                canvas.bgra.data() +
                (static_cast<std::size_t>(target_row) * canvas.pixel_width + static_cast<std::size_t>(target_column)) *
                    4U;
            const std::uint32_t alpha = std::to_integer<std::uint32_t>(source[3]);
            const std::uint32_t keep = 255U - alpha;
            for (std::size_t channel = 0U; channel < 4U; ++channel) {
                const std::uint32_t over = std::to_integer<std::uint32_t>(source[channel]);
                const std::uint32_t under = std::to_integer<std::uint32_t>(target[channel]);
                const std::uint32_t mixed = std::min<std::uint32_t>(255U, over + (under * keep + 127U) / 255U);
                target[channel] = static_cast<std::byte>(mixed);
            }
        }
    }
}

// One Popup window's pixels and where its top left lies, in the owner's
// client coordinates (logical units).
struct PopupLayer final {
    WindowCapture capture{};
    Point origin{};
    std::size_t slot{};
};

// The largest composite side, in pixels.
constexpr std::int64_t maximum_composite_pixels = 16384;
// The most device pixels one capture draws, the composite included (audit
// M23): 16 Mi pixels, 64 MiB of BGRA. A side bound alone admitted a 1 GiB
// canvas, and a window at scale 8 is 64 times its logical area.
constexpr double maximum_capture_area = 16777216.0;

// Whether a capture of `logical` at `scale` stays within
// maximum_capture_area. Checked before anything is drawn.
bool capture_area_admitted(Size logical, double scale) {
    const double width = std::ceil(std::max(logical.width, 0.0) * scale);
    const double height = std::ceil(std::max(logical.height, 0.0) * scale);
    const double area = width * height;
    const bool admitted = std::isfinite(area) && area <= maximum_capture_area;
    return admitted;
}

// `capture` (the owner's) with its showing Popup windows and its tooltip's
// Splash window over it, in screen order (a menu's depths open in turn,
// the tooltip on top), as the user sees them: the canvas
// grows to take in each popup, clear where nothing draws, and each popup's
// password fields are painted out first. Appends the slots composited to
// `names`; returns how many were. The owner's pixels move right or down
// when a popup lies left of or above its client area.
std::size_t composite_popups(AutomationCore& core, Window& window, WindowCapture& capture, std::string& names) {
    const double scale = capture.scale > 0.0 ? capture.scale : 1.0;
    std::vector<PopupLayer> layers{};
    for (std::size_t slot = 0U; slot < Window::shown_popup_window_count; ++slot) {
        const ShownPopupWindow shown = window.shown_popup_window(slot);
        Window* const model = shown.model;
        if (model == nullptr) {
            continue;
        }
        const Rect* const placed = &shown.bounds;
        WindowCaptureOptions options{};
        options.include_overlays = true;
        options.scale = scale;
        std::optional<WindowCapture> popup = (*model).capture_window(options);
        if (!popup.has_value()) {
            continue;
        }
        std::vector<FlatNode> nodes{};
        core.flatten_window(*model, nodes);
        paint_out_protected(nodes, no_popup_slot, Point{}, *popup);
        PopupLayer layer{};
        layer.capture = std::move(*popup);
        layer.origin = Point{(*placed).x, (*placed).y};
        layer.slot = slot;
        layers.push_back(std::move(layer));
    }
    if (layers.empty()) {
        return 0U;
    }
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::int64_t right = static_cast<std::int64_t>(capture.pixel_width);
    std::int64_t bottom = static_cast<std::int64_t>(capture.pixel_height);
    for (const PopupLayer& layer : layers) {
        const std::int64_t x = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(layer.origin.x * scale));
        const std::int64_t y = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(layer.origin.y * scale));
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x + static_cast<std::int64_t>(layer.capture.pixel_width));
        bottom = std::max(bottom, y + static_cast<std::int64_t>(layer.capture.pixel_height));
    }
    if (right - left > maximum_composite_pixels || bottom - top > maximum_composite_pixels) {
        return 0U;
    }
    const double composite_area = static_cast<double>(right - left) * static_cast<double>(bottom - top);
    if (composite_area > maximum_capture_area) {
        return 0U;
    }
    WindowCapture canvas{};
    canvas.scale = capture.scale;
    canvas.pixel_width = static_cast<std::uint32_t>(right - left);
    canvas.pixel_height = static_cast<std::uint32_t>(bottom - top);
    canvas.logical_size = Size{static_cast<double>(canvas.pixel_width) / scale,
                               static_cast<double>(canvas.pixel_height) / scale};
    canvas.bgra.assign(static_cast<std::size_t>(canvas.pixel_width) * canvas.pixel_height * 4U, std::byte{0});
    compose_over(canvas, capture, -left, -top);
    for (const PopupLayer& layer : layers) {
        const std::int64_t x = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(layer.origin.x * scale));
        const std::int64_t y = static_cast<std::int64_t>(stxlib::round_to_i64_saturated(layer.origin.y * scale));
        compose_over(canvas, layer.capture, x - left, y - top);
        names += names.empty() ? "" : ", ";
        names += layer.slot == Window::maximum_popup_windows ? std::string("tooltip") : "popup " + std::to_string(layer.slot);
        names += " at " + number_text(layer.origin.x) + "," +
                 number_text(layer.origin.y);
    }
    capture = std::move(canvas);
    return layers.size();
}

const SemanticNode* find_semantic_node(const SemanticSnapshot&& snapshot, std::uint64_t runtime) = delete;

// The SemanticNode a flat node came from, by runtime ID, in `snapshot`
// (an explicit work list).
const SemanticNode* find_semantic_node(const SemanticSnapshot& snapshot, std::uint64_t runtime) {
    stx::Vector<const SemanticNode*> work{};
    for (const SemanticNode& root : snapshot.roots) {
        work.append_or_throw(&root);
    }
    while (!work.empty()) {
        const SemanticNode* const node = work.take_last();
        if ((*node).runtime_id == runtime) {
            return node;
        }
        for (const SemanticNode& child : (*node).children) {
            work.append_or_throw(&child);
        }
    }
    return nullptr;
}

} // namespace

namespace {

// Whether `window` alone is idle (window_idle), its Popup slots apart.
bool window_itself_idle(Window& window, FrameTime now, std::chrono::milliseconds horizon, std::string& busy) {
    const DispatcherSnapshot dispatcher = window.dispatcher_snapshot();
    if (dispatcher.pending != 0U) {
        busy = std::to_string(dispatcher.pending) + " posted callbacks waiting";
        return false;
    }
    // The band's motion (the in-use sign itself) and any ambient animation
    // never hold idle: neither their frames nor their wakes.
    if (window.needs_settling_frame()) {
        busy = "a frame is wanted (layout, paint or animation)";
        return false;
    }
    const stxlib::Optional<FrameTime> wake = window.next_settling_wake();
    if (const FrameTime* const due = wake.value()) {
        if (*due < now + horizon) {
            const std::int64_t milliseconds =
                std::chrono::duration_cast<std::chrono::milliseconds>(*due - now).count();
            const std::int64_t shown = milliseconds < 0 ? 0 : milliseconds;
            busy = "a timer is due in " + std::to_string(shown) + " ms";
            return false;
        }
    }
    return true;
}

} // namespace

bool window_idle(Window& window, FrameTime now, std::chrono::milliseconds horizon, std::string& busy) {
    if (!window_itself_idle(window, now, horizon, busy)) {
        return false;
    }
    for (std::size_t slot = 0U; slot < Window::maximum_popup_windows; ++slot) {
        Window* const popup = window.popup_window_model(slot);
        if (popup != nullptr && !window_itself_idle(*popup, now, horizon, busy)) {
            return false;
        }
    }
    return true;
}

std::uint64_t paint_passes_of(const Window& window) {
    const std::uint64_t passes = window.metrics_snapshot().paint_passes;
    return passes;
}

void append_window_line(AutomationCore& core, Window& window, std::string& text) {
    const Size size = window.client_size();
    // A window run modally reads as the dialog it is (round 2), its
    // controls under it.
    text += gui_forms::detail::shown_modally(window) ? "dialog (modal window) " : "window ";
    const std::string title = window.text.read();
    if (title.empty()) {
        // An empty title reads as one, not as a missing value (MCP round 1).
        text += "(untitled)";
    } else {
        append_json_string(title, text);
    }
    text += " [" + core.window_stable_id(window) + "]";
    if (core.window_active(window)) {
        text += " active";
    }
    text += " " + number_text(size.width) + "x" + number_text(size.height) + "\n";
}

ToolReply snapshot_tool(AutomationCore& core, Window& window, const JsonValue& arguments) {
    std::vector<FlatNode> nodes{};
    core.flatten_window(window, nodes);
    std::size_t root = no_parent;
    std::optional<std::string> target = text_member(arguments, "root");
    if (target.has_value()) {
        const ResolvedTarget resolved = resolve_target(nodes, *target, std::string_view{});
        if (resolved.resolution != Resolution::found) {
            const ToolError error =
                resolved.resolution == Resolution::ambiguous ? ToolError::ambiguous : ToolError::not_found;
            return ToolReply::failure(error, "no single node [" + *target + "]", resolved.hint);
        }
        root = resolved.index;
    }
    OutlineOptions options{};
    options.root = root;
    const std::optional<std::string> filter = text_member(arguments, "filter");
    if (filter.has_value()) {
        options.filter = *filter;
    }
    const std::optional<double> limit = number_member(arguments, "limit");
    const AutomationSettings& settings = core.settings();
    options.node_limit = settings.default_node_limit;
    if (limit.has_value() && *limit >= 1.0) {
        options.node_limit = std::min(static_cast<std::size_t>(*limit), settings.maximum_node_limit);
    }
    const std::optional<bool> bounds = boolean_member(arguments, "bounds");
    options.with_bounds = bounds.has_value() && *bounds;
    const std::optional<bool> actions = boolean_member(arguments, "actions");
    options.with_actions = !actions.has_value() || *actions;
    std::string text{};
    append_window_line(core, window, text);
    append_outline(nodes, options, text);
    ToolReply reply = ToolReply::success(std::move(text));
    return reply;
}

ToolReply text_read_tool(AutomationCore& core, Window& window, const JsonValue& arguments) {
    std::vector<FlatNode> nodes{};
    core.flatten_window(window, nodes);
    ToolReply refusal{};
    std::size_t index = no_parent;
    if (!resolve_optional_target(nodes, arguments, index, refusal)) {
        return refusal;
    }
    if (index == no_parent) {
        return ToolReply::failure(ToolError::invalid_arguments, "text names a target");
    }
    const FlatNode& node = nodes[index];
    if (node.protected_content()) {
        return ToolReply::failure(ToolError::protected_content, node_reference(node) + " is a password field",
                                  "its value is never read; type into it with keyboard if told to fill it");
    }
    Window* const holder = window_of_slot(window, node.popup_slot);
    if (holder == nullptr) {
        return ToolReply::failure(ToolError::stale_identity, node_reference(node) + " is gone", "take a new snapshot");
    }
    Window& shown_in = *holder;
    SemanticTextLayout layout{};
    const SemanticTextResult result =
        node.is_virtual ? SemanticTextResult::no_text
                        : shown_in.semantic_text_layout(RuntimeId{node.runtime_id}, layout);
    if (result == SemanticTextResult::stale_identity) {
        return ToolReply::failure(ToolError::stale_identity, node_reference(node) + " is gone", "take a new snapshot");
    }
    if (result != SemanticTextResult::done) {
        // Not editable text: the node's whole name, value and description
        // (MCP round 1: a label cut in the outline, static text).
        const SemanticSnapshot snapshot = shown_in.semantic_snapshot();
        const SemanticNode* const source = find_semantic_node(snapshot, node.runtime_id);
        std::string text = node_reference(node) + " " + semantic_role_name(node.role) + "\nname ";
        append_json_string(node.name, text);
        text += "\nvalue ";
        append_json_string(node.value, text);
        if (source != nullptr && !(*source).description.empty()) {
            text += "\ndescription ";
            append_json_string((*source).description, text);
        }
        text += '\n';
        return ToolReply::success(std::move(text));
    }
    std::string text = node_reference(node) + " value ";
    append_json_string(node.value, text);
    text += '\n';
    // The selection is published on the snapshot's node.
    const SemanticSnapshot snapshot = shown_in.semantic_snapshot();
    const SemanticNode* const source = find_semantic_node(snapshot, node.runtime_id);
    if (source != nullptr) {
        if (const SemanticTextSelection* const selection = (*source).text_selection.value()) {
            text += "selection anchor " + std::to_string((*selection).anchor.value()) + ", caret " +
                    std::to_string((*selection).caret.value()) + " (UTF-8 bytes)\n";
        }
    }
    constexpr std::size_t maximum_lines = 200U;
    for (std::size_t line = 0U; line < layout.lines.size() && line < maximum_lines; ++line) {
        const TextRange<Utf8Offset> range = layout.lines[line].range;
        const std::size_t start = std::min(static_cast<std::size_t>(range.start.value()), node.value.size());
        const std::size_t end = std::min(static_cast<std::size_t>(range.end.value()), node.value.size());
        text += "line " + std::to_string(line + 1U) + " [" + std::to_string(start) + ".." + std::to_string(end) + "] ";
        append_json_string(std::string_view(node.value).substr(start, end - start), text);
        text += '\n';
    }
    if (layout.lines.size() > maximum_lines) {
        const std::size_t more = layout.lines.size() - maximum_lines;
        text += "... " + std::to_string(more) + " more lines\n";
    }
    ToolReply reply = ToolReply::success(std::move(text));
    return reply;
}

namespace {

constexpr std::size_t maximum_sampled_points = 1024U;

void append_hex_byte(std::uint32_t value, std::string& text) {
    static const char digits[] = "0123456789ABCDEF";
    text += digits[(value >> 4U) & 0x0fU];
    text += digits[value & 0x0fU];
}

// The capture's colour at each point {x, y} (or [x, y]) of `points` (logical units from the
// capture's top left), one line each: "x,y #RRGGBB" (straight colour),
// with the alpha when it is not opaque, or "outside".
ToolReply sample_capture(const WindowCapture& capture, const JsonValue& points, const std::string& what) {
    if (points.items.empty() || points.items.size() > maximum_sampled_points) {
        return ToolReply::failure(ToolError::invalid_arguments,
                                  "points holds 1 to " + std::to_string(maximum_sampled_points) + " points {x, y}");
    }
    std::string text = "colors of " + what + " (logical units from its top left, scale " +
                       number_text(capture.scale) + "):\n";
    for (const JsonValue& point : points.items) {
        double x = 0.0;
        double y = 0.0;
        if (!point_value(point, x, y)) {
            return ToolReply::failure(ToolError::invalid_arguments, "each point is {x, y} (or an [x, y] pair)");
        }
        text += number_text(x) + "," + number_text(y) + " ";
        const double pixel_x = std::floor(x * capture.scale);
        const double pixel_y = std::floor(y * capture.scale);
        if (!(pixel_x >= 0.0) || !(pixel_y >= 0.0) || pixel_x >= static_cast<double>(capture.pixel_width) ||
            pixel_y >= static_cast<double>(capture.pixel_height)) {
            text += "outside\n";
            continue;
        }
        const std::size_t offset =
            (static_cast<std::size_t>(pixel_y) * capture.pixel_width + static_cast<std::size_t>(pixel_x)) * 4U;
        if (offset + 4U > capture.bgra.size()) {
            text += "outside\n";
            continue;
        }
        const std::uint32_t alpha = std::to_integer<std::uint32_t>(capture.bgra[offset + 3U]);
        std::uint32_t channels[3] = {std::to_integer<std::uint32_t>(capture.bgra[offset + 2U]),
                                std::to_integer<std::uint32_t>(capture.bgra[offset + 1U]),
                                std::to_integer<std::uint32_t>(capture.bgra[offset])};
        // The capture is premultiplied; the colour named is straight.
        if (alpha != 0U && alpha != 255U) {
            for (std::uint32_t& channel : channels) {
                channel = std::min(255U, (channel * 255U + alpha / 2U) / alpha);
            }
        }
        text += '#';
        for (const std::uint32_t channel : channels) {
            append_hex_byte(channel, text);
        }
        if (alpha != 255U) {
            text += " alpha " + std::to_string(alpha);
        }
        text += '\n';
    }
    return ToolReply::success(std::move(text));
}

// Where capture's path argument may write: a model's path, so it passes
// the one boundary every path a model names passes (model_dialogs.hpp,
// model_new_file_refusal: the program's document folders and the launch's
// --mcp-files folders, no symbolic link on the way, never over a file),
// and it names a .png file; the reason when not.
std::string capture_path_refusal(const std::string& path) {
    if (path.empty()) {
        return "path is empty";
    }
    std::string ending = path.size() >= 4U ? path.substr(path.size() - 4U) : std::string{};
    for (char& letter : ending) {
        if (letter >= 'A' && letter <= 'Z') {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
    }
    if (ending != ".png") {
        return "path must name a .png file";
    }
    std::string refused = ::gui_forms::detail::model_new_file_refusal(path);
    return refused;
}

// Writes `bytes` to `path` (UTF-8) as a new file through STXlib: the open
// is create_new, so a file or link that appeared since the check is never
// replaced or followed. The reason when it could not.
std::string write_capture_file(const std::string& path, const std::vector<std::byte>& bytes) {
    const stxlib::OperationResult<stxlib::Path> target = stxlib::Path::parse_bytes(path.data(), path.size());
    if (target.failed()) {
        return path + " is not a path this host can name";
    }
    stxlib::OperationResult<stxlib::File> opened = stxlib::File::open(*target.value(), stxlib::FileMode::create_new);
    if (opened.failed()) {
        return path + " could not be created (a model's write never replaces a file)";
    }
    stxlib::File file = static_cast<stxlib::OperationResult<stxlib::File>&&>(opened).take_value();
    const stxlib::OperationStatus written = file.write_all(platform::stxlib_bytes(bytes));
    const stxlib::OperationStatus closed = file.close();
    if (written.failed() || closed.failed()) {
        return path + " could not be written";
    }
    return std::string{};
}

} // namespace

ToolReply capture_tool(AutomationCore& core, Window& window, const JsonValue& arguments) {
    const std::optional<std::string> mode = text_member(arguments, "mode");
    if (mode.has_value() && *mode == "presented") {
        return ToolReply::failure(ToolError::unsupported_action,
                                  "the presented pixels are not reachable through the portable host seam yet",
                                  "capture mode rendered draws the current state afresh");
    }
    std::vector<FlatNode> nodes{};
    core.flatten_window(window, nodes);
    ToolReply refusal{};
    std::size_t index = no_parent;
    if (!resolve_optional_target(nodes, arguments, index, refusal)) {
        return refusal;
    }
    const std::optional<double> scale = number_member(arguments, "scale");
    const std::optional<bool> overlays = boolean_member(arguments, "include_overlays");
    // The in-use sign (the band, AI mode's stripes) only when asked: by
    // default the model sees the program as the user does without a model
    // (round 2: captures were near-greyscale while a model was connected).
    const std::optional<bool> with_sign = boolean_member(arguments, "include_sign");
    const bool sign = with_sign.has_value() && *with_sign;
    std::optional<WindowCapture> capture{};
    Point origin{};
    std::size_t captured_slot = no_popup_slot;
    std::string what{};
    if (index == no_parent) {
        WindowCaptureOptions options{};
        options.include_overlays = !overlays.has_value() || *overlays;
        options.include_model_sign = sign;
        if (scale.has_value() && *scale > 0.0 && *scale <= 8.0) {
            options.scale = *scale;
        }
        const double drawn_scale = options.scale > 0.0 ? options.scale : window.scale();
        if (!capture_area_admitted(window.client_size(), drawn_scale)) {
            return ToolReply::failure(ToolError::invalid_arguments,
                                      "the capture would be larger than 16 Mi pixels at scale " +
                                          number_text(drawn_scale),
                                      "capture at a smaller scale, or capture one control");
        }
        capture = window.capture_window(options);
        what = "window [" + core.window_stable_id(window) + "]";
    } else {
        // A virtual child is captured through the control that publishes it.
        const FlatNode& node = nodes[index];
        captured_slot = node.popup_slot;
        Window* const holder = window_of_slot(window, captured_slot);
        Control::Ptr control{};
        for (const FlatNode& candidate : nodes) {
            if (candidate.runtime_id == node.control_runtime_id && !candidate.stable_id.empty()) {
                control = holder == nullptr ? Control::Ptr{} : (*holder).find(candidate.stable_id);
                break;
            }
        }
        if (control == nullptr) {
            return ToolReply::failure(ToolError::unsupported_action,
                                      node_reference(node) + "'s control has no stable ID to capture it by",
                                      "capture the window instead");
        }
        ControlCaptureOptions options{};
        options.include_overlays = !overlays.has_value() || *overlays;
        options.include_model_sign = sign;
        if (scale.has_value() && *scale > 0.0 && *scale <= 8.0) {
            options.scale = *scale;
        }
        const std::optional<double> margin = number_member(arguments, "margin");
        if (margin.has_value() && *margin >= 0.0 && *margin <= 64.0) {
            options.margin = *margin;
        }
        Window& shown_in = *holder;
        const double drawn_scale = options.scale > 0.0 ? options.scale : shown_in.scale();
        const Size drawn{node.bounds.width + 2.0 * options.margin, node.bounds.height + 2.0 * options.margin};
        if (!capture_area_admitted(drawn, drawn_scale)) {
            return ToolReply::failure(ToolError::invalid_arguments,
                                      node_reference(node) + "'s capture would be larger than 16 Mi pixels at scale " +
                                          number_text(drawn_scale),
                                      "capture at a smaller scale");
        }
        capture = shown_in.capture_control(control, options);
        // The capture starts inside the window that shows the control, whose
        // top left is a Popup's place in the owner's client area.
        Point corner{};
        if (captured_slot != no_popup_slot) {
            const Rect shown = window.shown_popup_window(captured_slot).bounds;
            corner = Point{shown.x, shown.y};
        }
        origin = Point{node.bounds.x - options.margin, node.bounds.y - options.margin};
        origin.x = std::max(origin.x, corner.x);
        origin.y = std::max(origin.y, corner.y);
        what = node_reference(node);
    }
    if (!capture.has_value()) {
        return ToolReply::failure(ToolError::unsupported_action, "the window could not be captured now",
                                  "wait until idle and try again");
    }
    paint_out_protected(nodes, captured_slot, origin, *capture);
    // The owner alone would miss what the user sees in its Popup windows
    // (menus, drop-downs): a window capture composites them over it.
    std::string popups{};
    const std::optional<bool> with_popups = boolean_member(arguments, "popups");
    std::size_t composited = 0U;
    if (index == no_parent && (!with_popups.has_value() || *with_popups)) {
        composited = composite_popups(core, window, *capture, popups);
    }
    // The colours at given points instead of the image (round 3: a model
    // checking its drawing needs a few pixels, not a PNG).
    const JsonValue* const points = kind_member(arguments, "points", JsonKind::array);
    if (points != nullptr) {
        return sample_capture(*capture, *points, what);
    }
    // A path is checked before the capture is encoded.
    const std::optional<std::string> path = text_member(arguments, "path");
    if (path.has_value()) {
        const std::string refused = capture_path_refusal(*path);
        if (!refused.empty()) {
            return ToolReply::failure(ToolError::invalid_arguments, refused,
                                      "a new .png in a folder the launch gave (--mcp-files), or leave path out "
                                      "for the image itself");
        }
    }
    ToolImage image{};
    if (!encode_window_capture_png(*capture, image.bytes)) {
        return ToolReply::failure(ToolError::internal, "the capture could not be encoded");
    }
    ToolSuccess success{};
    success.text = "capture of " + what + ": " + std::to_string((*capture).pixel_width) + "x" +
                   std::to_string((*capture).pixel_height) + " px at scale " + number_text((*capture).scale) +
                   (sign ? " (rendered, with the in-use sign)" : " (rendered, without the in-use sign)");
    if (composited != 0U) {
        success.text += " with its popup windows over it: " + popups;
    }
    if (path.has_value()) {
        // The PNG goes to the file and the reply names it, with no image:
        // a plain-text door carries no image bytes. A write is an act
        // (needs_control), so it came here past the control gate.
        const std::string unwritten = write_capture_file(*path, image.bytes);
        if (!unwritten.empty()) {
            return ToolReply::failure(ToolError::unsupported_action, unwritten);
        }
        success.text += "\nsaved: " + *path + " (" + std::to_string(static_cast<std::uint64_t>(image.bytes.size())) + " bytes, " +
                        std::to_string((*capture).pixel_width) + " x " + std::to_string((*capture).pixel_height) +
                        " px)";
        return ToolReply::success(std::move(success));
    }
    success.images.push_back(std::move(image));
    ToolReply reply = ToolReply::success(std::move(success));
    return reply;
}

// Reads inspect's draw argument: "on" (the trace's frames kept as they
// are, or default_draw_trace_frames when it is off), "off", or a number of
// frames (0 for off). False, with `reply` filled, for any other value;
// `frames` is left alone when there is no argument (`given` false).
bool read_draw_argument(const Window& window, const JsonValue& arguments, bool& given, std::size_t& frames,
                        ToolReply& reply) {
    given = false;
    const std::optional<std::string> word = text_member(arguments, "draw");
    if (word.has_value()) {
        given = true;
        if (*word == "off") {
            frames = 0U;
            return true;
        }
        if (*word == "on") {
            const std::size_t kept = window.draw_trace_limit();
            frames = kept == 0U ? default_draw_trace_frames : kept;
            return true;
        }
        reply = ToolReply::failure(ToolError::invalid_arguments, "draw is \"on\", \"off\" or a number of frames",
                                   "draw: \"on\", \"off\", or 1 to " + std::to_string(maximum_draw_trace_frames));
        return false;
    }
    const std::optional<double> count = number_member(arguments, "draw");
    if (!count.has_value()) {
        return true;
    }
    const double wanted = *count;
    const bool whole = std::isfinite(wanted) && wanted >= 0.0 &&
                       wanted <= static_cast<double>(maximum_draw_trace_frames) && std::floor(wanted) == wanted;
    if (!whole) {
        reply = ToolReply::failure(ToolError::invalid_arguments,
                                   "draw's frames are a whole number from 0 to " +
                                       std::to_string(maximum_draw_trace_frames));
        return false;
    }
    given = true;
    frames = static_cast<std::size_t>(wanted);
    return true;
}

ToolReply inspect_tool(AutomationCore& core, Window& window, const JsonValue& arguments,
                       std::string_view arguments_json) {
    bool draw_given = false;
    std::size_t draw_frames = 0U;
    ToolReply draw_refusal{};
    if (!read_draw_argument(window, arguments, draw_given, draw_frames, draw_refusal)) {
        return draw_refusal;
    }
    // The trace changes before the sections are read, so a draw section in
    // the same call reports the new state.
    if (draw_given) {
        window.set_draw_trace(draw_frames);
    }
    std::vector<FlatNode> nodes{};
    core.flatten_window(window, nodes);
    ToolReply refusal{};
    std::size_t index = no_parent;
    if (!resolve_optional_target(nodes, arguments, index, refusal)) {
        return refusal;
    }
    std::vector<std::string> sections{};
    const JsonValue* const what = kind_member(arguments, "what", JsonKind::array);
    if (what != nullptr) {
        // Each section once, however often `what` names it: the distinct
        // names that run are at most the registry's, since an unknown one
        // refuses the call.
        for (const JsonValue& item : (*what).items) {
            if (item.kind == JsonKind::string &&
                std::find(sections.begin(), sections.end(), item.text) == sections.end()) {
                sections.push_back(item.text);
            }
        }
    }
    if (sections.empty() && draw_given) {
        sections = {"draw"};
    }
    if (sections.empty()) {
        if (index == no_parent) {
            sections = {"metrics", "dispatcher", "interaction"};
        } else {
            sections = {"state", "layout", "schema"};
        }
    }
    // A node a Popup shows is inspected in its own window; the node itself
    // keeps the bounds the snapshot gives, in this window's coordinates.
    std::vector<WindowTree> trees{};
    read_window_trees(window, trees);
    const std::size_t slot = index == no_parent ? no_popup_slot : nodes[index].popup_slot;
    Window* const holder = window_of_slot(window, slot);
    if (holder == nullptr) {
        return ToolReply::failure(ToolError::stale_identity, node_reference(nodes[index]) + " is gone",
                                  "take a new snapshot");
    }
    InspectRequest request{};
    request.window = holder;
    request.arguments_json = arguments_json.data();
    request.arguments_bytes = arguments_json.size();
    Control::Ptr control{};
    if (index != no_parent) {
        for (const WindowTree& tree : trees) {
            if (tree.popup_slot == slot) {
                request.node = find_semantic_node(tree.snapshot, nodes[index].runtime_id);
            }
        }
        for (const FlatNode& candidate : nodes) {
            if (candidate.runtime_id == nodes[index].control_runtime_id && !candidate.stable_id.empty()) {
                control = (*holder).find(candidate.stable_id);
                break;
            }
        }
        request.control = control.get();
    }
    std::string text{};
    if (slot != no_popup_slot) {
        const Rect shown = window.shown_popup_window(slot).bounds;
        text += "in popup window " + std::to_string(slot) + ", at " + number_text(shown.x) + "," +
                number_text(shown.y) + " of [" + core.window_stable_id(window) +
                "]; the sections' coordinates are the popup's own\n";
    }
    for (const std::string& name : sections) {
        InspectSectionEntry entry{};
        if (!core.tools().find_inspect_section(name, entry)) {
            std::vector<InspectSectionEntry> known{};
            core.tools().fill_inspect_sections(known);
            std::string hint = "sections:";
            for (const InspectSectionEntry& section : known) {
                hint += " " + section.name;
            }
            return ToolReply::failure(ToolError::invalid_arguments, "no inspect section " + name, hint);
        }
        text += "== " + name + "\n";
        std::string section = call_inspect_section(entry, request);
        if (section.size() > inspect_section_limit) {
            section.resize(inspect_section_limit);
            section += "\n... cut at " + std::to_string(inspect_section_limit) + " bytes\n";
        }
        text += section;
    }
    ToolReply reply = ToolReply::success(std::move(text));
    return reply;
}

void read_condition(const JsonValue& arguments, NodeCondition& condition) {
    const std::optional<std::string> target = text_member(arguments, "target");
    if (target.has_value()) {
        condition.target = *target;
    }
    const std::optional<std::string> within = text_member(arguments, "within");
    if (within.has_value()) {
        condition.within = *within;
    }
    const std::optional<std::string> state = text_member(arguments, "state");
    if (state.has_value()) {
        condition.state = *state;
    }
    condition.exists = boolean_member(arguments, "exists");
    condition.value = text_member(arguments, "value");
}

bool condition_holds(std::span<const FlatNode> nodes, const NodeCondition& condition, std::string& observed) {
    const ResolvedTarget resolved = resolve_target(nodes, condition.target, condition.within);
    const bool exists = resolved.resolution == Resolution::found;
    if (condition.exists.has_value() && *condition.exists != exists) {
        observed = exists ? "[" + condition.target + "] exists" : "[" + condition.target + "] does not exist";
        return false;
    }
    if (!exists) {
        observed = "[" + condition.target + "] does not exist";
        const bool absent_wanted = condition.exists.has_value() && !*condition.exists;
        return absent_wanted;
    }
    const FlatNode& node = nodes[resolved.index];
    if (!condition.state.empty()) {
        const bool clear = condition.state[0] == '-';
        const std::string name = clear ? condition.state.substr(1U) : condition.state;
        bool has = false;
        bool known = false;
        if (name == "hovered") {
            has = node.hovered;
            known = true;
        } else if (name == "pressed") {
            has = node.pressed;
            known = true;
        } else {
            for (const SemanticState state : semantic_states) {
                const std::string state_name = state == SemanticState::protected_content
                                                   ? std::string("protected")
                                                   : std::string(semantic_state_name(state));
                if (state_name != name) {
                    continue;
                }
                known = true;
                // Focus on a password field is never exposed (study 9.1).
                has = !(state == SemanticState::focused && node.protected_content()) &&
                      has_semantic_state(node.states, state);
            }
        }
        if (!known || has == clear) {
            observed = node_reference(node) + (known ? (has ? " is " : " is not ") + name : " has no state " + name);
            return false;
        }
    }
    if (condition.value.has_value() && !node.protected_content() && node.value != *condition.value) {
        observed = node_reference(node) + " value \"" + node.value + "\"";
        return false;
    }
    observed = node_reference(node) + " as expected";
    return true;
}

void register_core_inspect_sections(ToolRegistry& tools) {
    static_cast<void>(tools.add_inspect_section("state", "the control's visual state: visible, enabled, hovered, pressed",
                                                &string_section<&state_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("layout", "the control's requested, arranged and clipped bounds",
                                                &string_section<&layout_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("paint", "the control's recorded paint operations", &string_section<&paint_section>,
                                                nullptr));
    static_cast<void>(tools.add_inspect_section("alignment",
                                                "the window's layout audit: misaligned edges, mismatched gaps, "
                                                "doubled insets and doubled lines, each with the owner that sets it",
                                                &string_section<&alignment_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("metrics", "the window's counters", &string_section<&metrics_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("dispatcher", "the window's posted work", &string_section<&dispatcher_section>,
                                                nullptr));
    static_cast<void>(tools.add_inspect_section("interaction", "pointer, buttons, keys, hover and capture",
                                                &string_section<&interaction_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("invalidation", "the window's newest invalidation trace lines",
                                                &string_section<&invalidation_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("draw",
                                                "per presented frame: the damage handed to the host (overlay, "
                                                "content, band), what the host asked the platform to invalidate "
                                                "and what the platform drew; on and off with draw",
                                                &string_section<&draw_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("session", "the host session's counters", &string_section<&session_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("schema", "the node's role, actions and descriptions",
                                                &string_section<&schema_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("clipboard", "the clipboard's text, when the program allows it",
                                                &string_section<&clipboard_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("contracts",
                                                "the window's semantic nodes that break their role's contract",
                                                &string_section<&contracts_section>, nullptr));
    static_cast<void>(tools.add_inspect_section("guidelines",
                                                "the window's undersized targets, unnamed actions and low-contrast text",
                                                &string_section<&guidelines_section>, nullptr));
}

} // namespace gui_forms::automation::detail

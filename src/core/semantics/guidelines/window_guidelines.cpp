#include "gui_forms/semantics/guidelines/window_guidelines.hpp"

#include "../../json/json_text/json_text.hpp"
#include "../../theme/contrast/theme_contrast.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/types/paint_recipes/paint_recipes.hpp"
#include "gui_forms/visual_inspection/types/visual_inspection_types.hpp"
#include "gui_forms/window/window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <stxlib/math.hpp>

namespace gui_forms {
namespace {

constexpr std::string_view target_size_check = "target_size";
constexpr std::string_view named_action_check = "named_action";
constexpr std::string_view text_contrast_check = "text_contrast";

// Text at least this size (window units) is large; or at least
// large_bold_text_size at bold_text_weight and above.
constexpr double large_text_size = 18.0;
constexpr double large_bold_text_size = 14.0;
constexpr std::uint16_t bold_text_weight = 700U;
constexpr double normal_text_contrast = 4.5;
constexpr double large_text_contrast = 3.0;

// A text run's box when the paint list gives no resolved layout for it
// (prepared text, or a window with no text metrics): per UTF-8 byte this
// fraction of the font size across, and the font size above the baseline
// and this fraction below. Only where the region lies depends on them, not
// what it reads; a box past the node is cut to the node.
constexpr double estimated_advance_per_byte = 0.6;
constexpr double estimated_descent = 0.3;
// The frame a node's region leaves out when its control's paint list
// places no text (text in a part raster, a turned run, no chunk yet): the
// border, a default ring and their fringe, in window units at scale 1,
// with the control's padding inside it. At most a quarter of each side is
// left out, so the middle half, where the text is, stays.
constexpr double fallback_frame_inset = 3.0;
constexpr double fallback_inset_limit = 0.25;
// The edge every region leaves out, run hulls included: a border is at
// least this wide, and a run's box can reach the node's edge.
constexpr double edge_inset = 1.0;
// How far a transform's linear part may be from the identity and still be
// followed as a plain move.
constexpr double translation_tolerance = 1e-9;

std::string number_text(double number) {
    std::string text{};
    detail::append_json_number(text, detail::JsonNumber{number});
    return text;
}

void add_finding(std::string_view check, const SemanticNode& node, std::string detail,
                 std::vector<WindowGuidelineFinding>& findings) {
    WindowGuidelineFinding finding{};
    finding.check = check;
    finding.detail = std::move(detail);
    finding.runtime_id = node.runtime_id;
    finding.stable_id = node.stable_id;
    finding.role = node.role;
    finding.bounds = node.bounds;
    findings.push_back(std::move(finding));
}

bool enabled_and_shown(const SemanticNode& node) noexcept {
    const bool shown = !node.clipped && node.bounds.width > 0.0 && node.bounds.height > 0.0 &&
                       has_semantic_state(node.states, SemanticState::enabled);
    return shown;
}

bool pointer_target(const SemanticNode& node) noexcept {
    for (const SemanticAction action : node.actions) {
        if (action == SemanticAction::press || action == SemanticAction::select) {
            return true;
        }
    }
    return false;
}

// Recurses once per snapshot level.
void collect_targets(const std::vector<SemanticNode>& nodes, std::vector<const SemanticNode*>& targets) {
    for (const SemanticNode& node : nodes) {
        if (enabled_and_shown(node) && pointer_target(node)) {
            targets.push_back(&node);
        }
        collect_targets(node.children, targets);
    }
}
void collect_targets(std::vector<SemanticNode>&& nodes, std::vector<const SemanticNode*>& targets) = delete;

bool undersized(const Rect& box) noexcept {
    const bool small = box.width < minimum_target_extent || box.height < minimum_target_extent;
    return small;
}

// Whether any of `other` lies inside the circle of minimum_target_extent
// diameter on `box`'s centre.
bool inside_circle(const Rect& box, const Rect& other) noexcept {
    const double x = box.x + box.width * 0.5;
    const double y = box.y + box.height * 0.5;
    const double nearest_x = std::clamp(x, other.x, other.x + other.width);
    const double nearest_y = std::clamp(y, other.y, other.y + other.height);
    const double distance = stxlib::math::hypot(x - nearest_x, y - nearest_y);
    const bool inside = distance < minimum_target_extent * 0.5;
    return inside;
}

bool contains_box(const Rect& outer, const Rect& inner) noexcept {
    const bool inside = inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.width <= outer.x + outer.width &&
                        inner.y + inner.height <= outer.y + outer.height;
    return inside;
}

std::string node_name(const SemanticNode& node) {
    std::string name = node.stable_id.empty() ? "#r" + std::to_string(node.runtime_id) : node.stable_id;
    return name;
}

// Recurses once per snapshot level.
void check_names(const std::vector<SemanticNode>& nodes, std::vector<WindowGuidelineFinding>& findings) {
    for (const SemanticNode& node : nodes) {
        if (!node.actions.empty() && node.name.empty()) {
            std::string actions{};
            for (const SemanticAction action : node.actions) {
                actions += actions.empty() ? "" : ", ";
                actions += semantic_action_name(action);
            }
            add_finding(named_action_check, node, "publishes " + actions + " without a name", findings);
        }
        check_names(node.children, findings);
    }
}
void check_names(std::vector<SemanticNode>&& nodes, std::vector<WindowGuidelineFinding>& findings) = delete;

// The roles whose node shows its name or value as text.
bool text_role(SemanticRole role) noexcept {
    switch (semantic_role_fallback(role)) {
    case SemanticRole::static_text:
    case SemanticRole::button:
    case SemanticRole::check_box:
    case SemanticRole::radio_button:
    case SemanticRole::link:
    case SemanticRole::text_box:
    case SemanticRole::list_item:
    case SemanticRole::check_list_item:
    case SemanticRole::combo_box:
    case SemanticRole::tab:
    case SemanticRole::menu_item:
    case SemanticRole::menu_bar_item:
    case SemanticRole::split_button:
    case SemanticRole::menu_button:
    case SemanticRole::tree_item:
    case SemanticRole::cell:
    case SemanticRole::column_header:
    case SemanticRole::row_header:
    case SemanticRole::property_row:
    case SemanticRole::numeric_field:
    case SemanticRole::date_cell:
    case SemanticRole::tool_tip:
        return true;
    default:
        return false;
    }
}

bool shows_text(const SemanticNode& node) noexcept {
    const bool text = text_role(node.role) && (!node.name.empty() || !node.value.empty());
    return text;
}

// A straight colour from one premultiplied BGRA pixel packed as
// blue | green << 8 | red << 16 | alpha << 24.
Color straight_colour(std::uint32_t packed) noexcept {
    const std::uint32_t alpha = packed >> 24U;
    const std::uint32_t red = (packed >> 16U) & 0xFFU;
    const std::uint32_t green = (packed >> 8U) & 0xFFU;
    const std::uint32_t blue = packed & 0xFFU;
    if (alpha == 0U || alpha == 255U) {
        const Color colour = Color::rgba(static_cast<std::uint8_t>(red), static_cast<std::uint8_t>(green),
                                         static_cast<std::uint8_t>(blue), static_cast<std::uint8_t>(alpha));
        return colour;
    }
    const std::uint32_t half = alpha / 2U;
    const Color colour = Color::rgba(static_cast<std::uint8_t>(std::min(std::uint32_t{255U}, (red * 255U + half) / alpha)),
                                     static_cast<std::uint8_t>(std::min(std::uint32_t{255U}, (green * 255U + half) / alpha)),
                                     static_cast<std::uint8_t>(std::min(std::uint32_t{255U}, (blue * 255U + half) / alpha)),
                                     static_cast<std::uint8_t>(alpha));
    return colour;
}

std::string colour_text(Color colour) {
    constexpr std::array<char, 16> digits{'0', '1', '2', '3', '4', '5', '6', '7',
                                          '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string text("#");
    const std::array<std::uint8_t, 3> channels{colour.red, colour.green, colour.blue};
    for (const std::uint8_t channel : channels) {
        text.push_back(digits[channel >> 4U]);
        text.push_back(digits[channel & 0x0FU]);
    }
    return text;
}

// The pixel span of [start, start + length) at `scale`, clipped to
// [0, limit).
void pixel_span(double start, double length, double scale, std::uint32_t limit, std::uint32_t& first,
                std::uint32_t& end) noexcept {
    const double top = static_cast<double>(limit);
    const double low = std::clamp(std::floor(start * scale), 0.0, top);
    const double high = std::clamp(std::ceil((start + length) * scale), 0.0, top);
    first = static_cast<std::uint32_t>(low);
    end = static_cast<std::uint32_t>(high);
}

// The control that paints a node: its runtime ID (the nearest control
// node's, for a virtual child), its font and its padding.
struct TextPainter final {
    std::uint64_t runtime_id{};
    FontSpec font{};
    Insets padding{};
};

// A node and the control that shows it.
struct TextSubject final {
    const SemanticNode* node{};
    TextPainter painter{};
};

// Recurses once per snapshot level. `painter` is the nearest control's
// above.
void collect_text_subjects(const Window& window, const std::vector<SemanticNode>& nodes, const TextPainter& painter,
                           std::vector<TextSubject>& subjects) {
    for (const SemanticNode& node : nodes) {
        TextPainter own = painter;
        if (!is_virtual_semantic_runtime_id(node.runtime_id)) {
            own.runtime_id = node.runtime_id;
            if (!node.stable_id.empty()) {
                const Control::Ptr control = window.find(node.stable_id);
                if (control) {
                    own.font = (*control).layout_font();
                    own.padding = (*control).padding.read();
                }
            }
        }
        if (enabled_and_shown(node) && shows_text(node)) {
            subjects.push_back(TextSubject{&node, own});
        }
        collect_text_subjects(window, node.children, own, subjects);
    }
}
void collect_text_subjects(const Window& window, std::vector<SemanticNode>&& nodes, const TextPainter& painter,
                           std::vector<TextSubject>& subjects) = delete;

// Where the text a control's paint list draws lies (the contrast check's
// regions): its text runs, in window units, are runs[first, end) of the
// caller's run list; `clip` is the control's
// effective clip, what its ancestors let it show.
struct ControlText final {
    std::uint64_t runtime_id{};
    Rect clip{};
    std::size_t first{};
    std::size_t end{};
    // The picture is the control's present one (display_chunk_current), so
    // its runs' colours are what the capture drew.
    bool current{};
};

// One text run a paint list draws: its box in window units and the colour
// its operation names.
struct PlacedRun final {
    Rect box{};
    Color color{};
};

struct ControlTextOrder final {
    bool operator()(const ControlText& left, const ControlText& right) const noexcept {
        const bool before = left.runtime_id < right.runtime_id;
        return before;
    }
};

struct ControlTextBefore final {
    bool operator()(const ControlText& entry, std::uint64_t runtime_id) const noexcept {
        const bool before = entry.runtime_id < runtime_id;
        return before;
    }
};

// The replay state of a control's paint list that places its text: the
// origin its translations moved to, the clip so far (in the control's
// units) and how many transforms that are more than a move are open (text
// inside one is not placed).
struct RunPlacement final {
    Point origin{};
    Rect clip{};
    bool clipped{};
    std::size_t turned_transforms{};
};

// Storage place_text_runs reuses from control to control.
struct RunPlacementStacks final {
    std::vector<RunPlacement> saved{};
    std::vector<RunPlacement> transforms{};
};

void narrow_clip(RunPlacement& state, const Rect& rect) noexcept {
    const Rect placed{rect.x + state.origin.x, rect.y + state.origin.y, rect.width, rect.height};
    state.clip = state.clipped ? Rect::intersection(state.clip, placed) : placed;
    state.clipped = true;
}

bool plain_move(const VisualPaintOperationSnapshot& operation) noexcept {
    // A begin_transform's linear part: first (xx, yx), second (xy, yy).
    const bool identity = std::abs(operation.first.x - 1.0) <= translation_tolerance &&
                          std::abs(operation.first.y) <= translation_tolerance &&
                          std::abs(operation.second.x) <= translation_tolerance &&
                          std::abs(operation.second.y - 1.0) <= translation_tolerance;
    return identity;
}

// A draw_text or draw_prepared_text operation's box in the paint list's
// units before its origin: from the baseline start (`first`), the resolved
// layout's width, ascent and descent, or the estimate without one. False
// for a run it cannot place: turned or rotated, empty, or with no size.
bool text_run_box(const VisualPaintOperationSnapshot& operation, Rect& box) noexcept {
    const double size = operation.font.size;
    const bool turned = operation.text_orientation != TextOrientation::horizontal || operation.text_degrees != 0.0;
    if (turned || !(size > 0.0) || operation.text_byte_count == 0U) {
        return false;
    }
    double width = static_cast<double>(operation.text_byte_count) * size * estimated_advance_per_byte;
    double ascent = size;
    double descent = size * estimated_descent;
    if (operation.resolved_text) {
        const ResolvedTextLayout& layout = *operation.resolved_text;
        width = layout.logical_size.width;
        ascent = layout.ascent;
        descent = layout.descent;
    }
    box = Rect{operation.first.x, operation.first.y - ascent, width, ascent + descent};
    const bool placed = box.finite() && !box.empty();
    return placed;
}

// Appends to `runs` the window-unit box and colour of each text run `control`'s
// listed operations draw, replaying their saves, moves and clips. Nothing
// when its picture was drawn at another size than the control has now
// (stale, so its runs may lie elsewhere) or it has none.
void place_text_runs(const VisualControlInspection& control, RunPlacementStacks& stacks, std::vector<PlacedRun>& runs) {
    // The control's units to the window's: its arranged box is its paint
    // list's, its absolute box where the window shows it.
    const Rect& absolute = control.layout.absolute_bounds;
    const Rect& arranged = control.layout.arranged_bounds;
    if (!control.display_chunk.present()) {
        return;
    }
    const Rect& drawn = (*control.display_chunk.value()).logical_bounds;
    if (!same_representation(Size{drawn.width, drawn.height}, Size{arranged.width, arranged.height})) {
        return;
    }
    const double scale_x = arranged.width > 0.0 ? absolute.width / arranged.width : 1.0;
    const double scale_y = arranged.height > 0.0 ? absolute.height / arranged.height : 1.0;
    stacks.saved.clear();
    stacks.transforms.clear();
    RunPlacement state{};
    for (const VisualPaintOperationSnapshot& operation : control.display_operations) {
        switch (operation.operation) {
        case VisualPaintOperation::save:
            stacks.saved.push_back(state);
            break;
        case VisualPaintOperation::restore:
            if (!stacks.saved.empty()) {
                state = stacks.saved.back();
                stacks.saved.pop_back();
            }
            break;
        case VisualPaintOperation::translate:
            state.origin = Point{state.origin.x + operation.first.x, state.origin.y + operation.first.y};
            break;
        case VisualPaintOperation::clip_rect:
        case VisualPaintOperation::clip_rounded_rect:
        case VisualPaintOperation::clip_path:
            narrow_clip(state, operation.rect);
            break;
        case VisualPaintOperation::begin_transform:
            stacks.transforms.push_back(state);
            if (plain_move(operation)) {
                // dx in scalar, dy in secondary_scalar.
                state.origin = Point{state.origin.x + operation.scalar, state.origin.y + operation.secondary_scalar};
            } else {
                ++state.turned_transforms;
            }
            break;
        case VisualPaintOperation::end_transform:
            if (!stacks.transforms.empty()) {
                state = stacks.transforms.back();
                stacks.transforms.pop_back();
            }
            break;
        case VisualPaintOperation::draw_text:
        case VisualPaintOperation::draw_prepared_text: {
            Rect local{};
            if (state.turned_transforms != 0U || !text_run_box(operation, local)) {
                break;
            }
            Rect placed{local.x + state.origin.x, local.y + state.origin.y, local.width, local.height};
            if (state.clipped) {
                placed = Rect::intersection(placed, state.clip);
            }
            if (placed.empty()) {
                break;
            }
            const Rect seen{absolute.x + placed.x * scale_x, absolute.y + placed.y * scale_y, placed.width * scale_x,
                            placed.height * scale_y};
            runs.push_back(PlacedRun{seen, operation.color});
            break;
        }
        // Every other operation draws without moving or clipping what follows.
        default:
            break;
        }
    }
}

// Fills `texts` (sorted by runtime ID) and `runs` from `inspection`'s
// controls, replacing what they held.
void collect_control_text(const VisualInspectionSnapshot& inspection, std::vector<ControlText>& texts,
                          std::vector<PlacedRun>& runs) {
    texts.clear();
    runs.clear();
    texts.reserve(inspection.controls.size());
    RunPlacementStacks stacks{};
    for (const VisualControlInspection& control : inspection.controls) {
        ControlText text{};
        text.runtime_id = control.runtime_id.value;
        text.clip = control.layout.effective_clip;
        text.current = control.display_chunk_current;
        text.first = runs.size();
        place_text_runs(control, stacks, runs);
        text.end = runs.size();
        texts.push_back(text);
    }
    std::sort(texts.begin(), texts.end(), ControlTextOrder{});
}

const ControlText* find_control_text(const std::vector<ControlText>& texts, std::uint64_t runtime_id) noexcept {
    const std::vector<ControlText>::const_iterator found =
        std::lower_bound(texts.begin(), texts.end(), runtime_id, ControlTextBefore{});
    const ControlText* text = found != texts.end() && (*found).runtime_id == runtime_id ? &*found : nullptr;
    return text;
}
const ControlText* find_control_text(std::vector<ControlText>&& texts, std::uint64_t runtime_id) noexcept = delete;

// `node`'s bounds less `frame` and `padding`, both at the node's scale,
// each side at most fallback_inset_limit of its extent.
Rect inset_bounds(const SemanticNode& node, double frame, const Insets& padding) noexcept {
    const double scale = node.effective_scale > 0.0 ? node.effective_scale : 1.0;
    const Rect& bounds = node.bounds;
    const double most_x = bounds.width * fallback_inset_limit;
    const double most_y = bounds.height * fallback_inset_limit;
    const double left = std::min((frame + std::max(0.0, padding.left)) * scale, most_x);
    const double right = std::min((frame + std::max(0.0, padding.right)) * scale, most_x);
    const double top = std::min((frame + std::max(0.0, padding.top)) * scale, most_y);
    const double bottom = std::min((frame + std::max(0.0, padding.bottom)) * scale, most_y);
    const Rect inside{bounds.x + left, bounds.y + top, bounds.width - left - right, bounds.height - top - bottom};
    return inside;
}

// The part of `subject`'s node whose pixels the check reads: the hull of
// its control's text runs inside the node's bounds less edge_inset, or,
// where the paint list places none there, the bounds less
// fallback_frame_inset and the control's padding; then what the control's
// ancestors let it show. A border, an indicator or a part beside the text
// is left out, so it is not read as the text. `colours` is filled with the
// colours of the runs the hull took when the control's picture is current,
// and left empty otherwise (the raster pair is read instead).
Rect text_region(const TextSubject& subject, const std::vector<ControlText>& texts,
                 const std::vector<PlacedRun>& runs, std::vector<Color>& colours) {
    colours.clear();
    const SemanticNode& node = *subject.node;
    const ControlText* const text = find_control_text(texts, subject.painter.runtime_id);
    const Rect inner = inset_bounds(node, edge_inset, Insets{});
    Rect hull{};
    if (text != nullptr) {
        for (std::size_t index = (*text).first; index < (*text).end; ++index) {
            const Rect inside = Rect::intersection(runs[index].box, inner);
            if (inside.empty()) {
                continue;
            }
            hull = Rect::united(hull, inside);
            if ((*text).current) {
                colours.push_back(runs[index].color);
            }
        }
    }
    Rect region = hull.empty() ? inset_bounds(node, fallback_frame_inset, subject.painter.padding) : hull;
    if (text != nullptr) {
        region = Rect::intersection(region, (*text).clip);
    }
    return region;
}

} // namespace

void check_target_sizes(const SemanticSnapshot& snapshot, std::vector<WindowGuidelineFinding>& findings) {
    std::vector<const SemanticNode*> targets{};
    collect_targets(snapshot.roots, targets);
    for (const SemanticNode* target : targets) {
        const Rect& box = (*target).bounds;
        if (!undersized(box)) {
            continue;
        }
        for (const SemanticNode* other : targets) {
            if (other == target) {
                continue;
            }
            const Rect& near = (*other).bounds;
            // A target inside another is the other's part.
            if (contains_box(near, box) || contains_box(box, near)) {
                continue;
            }
            if (inside_circle(box, near)) {
                add_finding(target_size_check, *target,
                            number_text(box.width) + " by " + number_text(box.height) + ", and " +
                                node_name(*other) + " lies inside the " + number_text(minimum_target_extent) +
                                "-unit circle on its centre",
                            findings);
                break;
            }
        }
    }
}

void check_named_actions(const SemanticSnapshot& snapshot, std::vector<WindowGuidelineFinding>& findings) {
    check_names(snapshot.roots, findings);
}

namespace {

// Fills `scratch` with the pixels of `capture` inside `bounds` (window
// units, clipped to the capture), packed as straight_colour reads them and
// sorted so each colour is one run. False, `scratch` empty, when the
// capture is short or the region holds no pixel.
bool gather_region(const WindowCapture& capture, Rect bounds, std::vector<std::uint32_t>& scratch) {
    scratch.clear();
    const std::size_t needed = static_cast<std::size_t>(capture.pixel_width) * capture.pixel_height * 4U;
    if (capture.bgra.size() < needed || !bounds.finite()) {
        return false;
    }
    const double scale = capture.scale > 0.0 ? capture.scale : 1.0;
    std::uint32_t left = 0U;
    std::uint32_t right = 0U;
    std::uint32_t top = 0U;
    std::uint32_t bottom = 0U;
    pixel_span(bounds.x, bounds.width, scale, capture.pixel_width, left, right);
    pixel_span(bounds.y, bounds.height, scale, capture.pixel_height, top, bottom);
    if (right <= left || bottom <= top) {
        return false;
    }
    scratch.reserve(static_cast<std::size_t>(right - left) * (bottom - top));
    const std::size_t row_bytes = static_cast<std::size_t>(capture.pixel_width) * 4U;
    for (std::uint32_t y = top; y < bottom; ++y) {
        // index: y < bottom <= pixel_height (pixel_span clips to the capture); bgra holds pixel_height rows.
        const std::byte* const row = capture.bgra.data() + static_cast<std::size_t>(y) * row_bytes;
        for (std::uint32_t x = left; x < right; ++x) {
            const std::byte* const pixel = row + static_cast<std::size_t>(x) * 4U;
            const std::uint32_t packed = static_cast<std::uint32_t>(pixel[0]) |
                                         (static_cast<std::uint32_t>(pixel[1]) << 8U) |
                                         (static_cast<std::uint32_t>(pixel[2]) << 16U) |
                                         (static_cast<std::uint32_t>(pixel[3]) << 24U);
            scratch.push_back(packed);
        }
    }
    std::sort(scratch.begin(), scratch.end());
    return true;
}

// `run` composited over the opaque `ground` (source over, straight
// colours, rounded to the nearest level): what a translucent run's glyph
// cores show.
Color composite_over(Color run, Color ground) noexcept {
    const std::uint32_t alpha = run.alpha;
    const std::uint32_t rest = 255U - alpha;
    const Color shown = Color::rgba(static_cast<std::uint8_t>((run.red * alpha + ground.red * rest + 127U) / 255U),
                                    static_cast<std::uint8_t>((run.green * alpha + ground.green * rest + 127U) / 255U),
                                    static_cast<std::uint8_t>((run.blue * alpha + ground.blue * rest + 127U) / 255U));
    return shown;
}

bool same_rgb(Color left, Color right) noexcept {
    const bool same = left.red == right.red && left.green == right.green && left.blue == right.blue;
    return same;
}

// Whether `colour` is the colour an opaque run of `runs` paints.
bool painted_by_opaque_run(Color colour, std::span<const Color> runs) noexcept {
    for (const Color run : runs) {
        if (run.alpha == 255U && same_rgb(run, colour)) {
            return true;
        }
    }
    return false;
}

} // namespace

TextContrastReading read_text_contrast(const WindowCapture& capture, Rect bounds,
                                       std::vector<std::uint32_t>& scratch) {
    TextContrastReading reading{};
    if (!gather_region(capture, bounds, scratch)) {
        return reading;
    }
    reading.pixels = scratch.size();
    // First pass: the luminance range of the colours present.
    double darkest = 2.0;
    double lightest = -1.0;
    std::size_t run = 0U;
    while (run < scratch.size()) {
        std::size_t next = run + 1U;
        while (next < scratch.size() && scratch[next] == scratch[run]) {
            ++next;
        }
        const double luminance = detail::relative_luminance(straight_colour(scratch[run]));
        darkest = std::min(darkest, luminance);
        lightest = std::max(lightest, luminance);
        run = next;
    }
    if (!(darkest < lightest)) {
        return reading;
    }
    // Second pass: each group's most frequent colour.
    const double middle = (darkest + lightest) * 0.5;
    std::size_t light_count = 0U;
    std::size_t dark_count = 0U;
    run = 0U;
    while (run < scratch.size()) {
        std::size_t next = run + 1U;
        while (next < scratch.size() && scratch[next] == scratch[run]) {
            ++next;
        }
        const std::size_t count = next - run;
        const Color colour = straight_colour(scratch[run]);
        const bool light = detail::relative_luminance(colour) >= middle;
        if (light && count > light_count) {
            light_count = count;
            reading.light = colour;
        } else if (!light && count > dark_count) {
            dark_count = count;
            reading.dark = colour;
        }
        run = next;
    }
    reading.judged = light_count != 0U && dark_count != 0U;
    reading.ratio = wcag_contrast_ratio(reading.light, reading.dark);
    return reading;
}

TextContrastReading read_painted_text_contrast(const WindowCapture& capture, Rect bounds,
                                               std::span<const Color> runs, std::vector<std::uint32_t>& scratch) {
    TextContrastReading reading{};
    if (!gather_region(capture, bounds, scratch)) {
        return reading;
    }
    reading.pixels = scratch.size();
    // The ground: the most frequent pixel not of an opaque run's colour
    // (a heavy run can outnumber its ground).
    std::size_t ground_count = 0U;
    Color ground{};
    std::size_t run = 0U;
    while (run < scratch.size()) {
        std::size_t next = run + 1U;
        while (next < scratch.size() && scratch[next] == scratch[run]) {
            ++next;
        }
        const std::size_t count = next - run;
        const Color colour = straight_colour(scratch[run]);
        if (count > ground_count && !painted_by_opaque_run(colour, runs)) {
            ground_count = count;
            ground = colour;
        }
        run = next;
    }
    if (ground_count == 0U) {
        return reading;
    }
    ground.alpha = 255U;
    // The text: each visible run's colour over the ground; the worst pair
    // is the reading.
    bool measured = false;
    for (const Color paint : runs) {
        if (paint.alpha == 0U) {
            continue;
        }
        const Color text = composite_over(paint, ground);
        const double ratio = wcag_contrast_ratio(text, ground);
        if (measured && ratio >= reading.ratio) {
            continue;
        }
        const bool text_darker = detail::relative_luminance(text) < detail::relative_luminance(ground);
        reading.dark = text_darker ? text : ground;
        reading.light = text_darker ? ground : text;
        reading.ratio = ratio;
        measured = true;
    }
    reading.judged = measured;
    return reading;
}

double required_text_contrast(double size, std::uint16_t weight) noexcept {
    const bool large = size >= large_text_size || (size >= large_bold_text_size && weight >= bold_text_weight);
    const double required = large ? large_text_contrast : normal_text_contrast;
    return required;
}

void check_text_contrast(Window& window, const SemanticSnapshot& snapshot, const WindowCapture& capture,
                         std::vector<WindowGuidelineFinding>& findings) {
    std::vector<TextSubject> subjects{};
    collect_text_subjects(window, snapshot.roots, TextPainter{}, subjects);
    // Where each control's paint list draws its text.
    VisualInspectionOptions options{};
    options.maximum_controls = VisualInspectionOptions::maximum_allowed_controls;
    options.maximum_operations_per_control = VisualInspectionOptions::maximum_allowed_operations_per_control;
    options.include_display_operations = true;
    options.include_text = false;
    options.include_resolved_text = true;
    const VisualInspectionSnapshot inspection = window.visual_inspection_snapshot(options);
    std::vector<ControlText> texts{};
    std::vector<PlacedRun> runs{};
    collect_control_text(inspection, texts, runs);
    std::vector<std::uint32_t> scratch{};
    std::vector<Color> colours{};
    for (const TextSubject& subject : subjects) {
        const SemanticNode& node = *subject.node;
        const Rect region = text_region(subject, texts, runs, colours);
        // The runs' own colours where the paint list gives them (anti-
        // aliased glyphs have few pixels of their nominal colour), the
        // raster's two groups where it does not.
        const TextContrastReading reading = colours.empty()
                                                ? read_text_contrast(capture, region, scratch)
                                                : read_painted_text_contrast(capture, region, colours, scratch);
        if (!reading.judged) {
            continue;
        }
        const double size = subject.painter.font.size * node.effective_scale;
        const double required = required_text_contrast(size, subject.painter.font.weight);
        if (reading.ratio >= required) {
            continue;
        }
        add_finding(text_contrast_check, node,
                    "contrast " + number_text(std::round(reading.ratio * 100.0) / 100.0) + ":1 (" +
                        colour_text(reading.dark) + " on " + colour_text(reading.light) + "), needs " +
                        number_text(required) + ":1 for " + number_text(size) + "-unit text at weight " +
                        std::to_string(subject.painter.font.weight),
                    findings);
    }
}

bool audit_window_guidelines(Window& window, std::vector<WindowGuidelineFinding>& findings) {
    findings.clear();
    const SemanticSnapshot snapshot = window.semantic_snapshot();
    check_target_sizes(snapshot, findings);
    check_named_actions(snapshot, findings);
    const std::optional<WindowCapture> capture = window.capture_window();
    if (!capture) {
        return false;
    }
    check_text_contrast(window, snapshot, *capture, findings);
    return true;
}

std::string window_guideline_finding_text(const WindowGuidelineFinding& finding) {
    std::string text(finding.check);
    text += ' ';
    text += semantic_role_name(finding.role);
    text += finding.stable_id.empty() ? " #r" + std::to_string(finding.runtime_id) : " [" + finding.stable_id + "]";
    text += " at " + number_text(finding.bounds.x) + "," + number_text(finding.bounds.y) + " " +
            number_text(finding.bounds.width) + "x" + number_text(finding.bounds.height);
    text += ": " + finding.detail;
    return text;
}

} // namespace gui_forms

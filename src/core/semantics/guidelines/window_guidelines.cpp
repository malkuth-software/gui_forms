#include "gui_forms/semantics/guidelines/window_guidelines.hpp"

#include "../../json/json_text/json_text.hpp"
#include "../../theme/contrast/theme_contrast.hpp"
#include "gui_forms/control/control/control.hpp"
#include "gui_forms/types/paint_recipes/paint_recipes.hpp"
#include "gui_forms/window/window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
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

// A node and the font of the control that shows it.
struct TextSubject final {
    const SemanticNode* node{};
    FontSpec font{};
};

// Recurses once per snapshot level. `font` is the nearest control's above.
void collect_text_subjects(const Window& window, const std::vector<SemanticNode>& nodes, const FontSpec& font,
                           std::vector<TextSubject>& subjects) {
    for (const SemanticNode& node : nodes) {
        FontSpec own = font;
        if (!is_virtual_semantic_runtime_id(node.runtime_id) && !node.stable_id.empty()) {
            const Control::Ptr control = window.find(node.stable_id);
            if (control) {
                own = (*control).layout_font();
            }
        }
        if (enabled_and_shown(node) && shows_text(node)) {
            subjects.push_back(TextSubject{&node, own});
        }
        collect_text_subjects(window, node.children, own, subjects);
    }
}
void collect_text_subjects(const Window& window, std::vector<SemanticNode>&& nodes, const FontSpec& font,
                           std::vector<TextSubject>& subjects) = delete;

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

TextContrastReading read_text_contrast(const WindowCapture& capture, Rect bounds,
                                       std::vector<std::uint32_t>& scratch) {
    TextContrastReading reading{};
    const std::size_t needed = static_cast<std::size_t>(capture.pixel_width) * capture.pixel_height * 4U;
    if (capture.bgra.size() < needed || !bounds.finite()) {
        return reading;
    }
    const double scale = capture.scale > 0.0 ? capture.scale : 1.0;
    std::uint32_t left = 0U;
    std::uint32_t right = 0U;
    std::uint32_t top = 0U;
    std::uint32_t bottom = 0U;
    pixel_span(bounds.x, bounds.width, scale, capture.pixel_width, left, right);
    pixel_span(bounds.y, bounds.height, scale, capture.pixel_height, top, bottom);
    if (right <= left || bottom <= top) {
        return reading;
    }
    // The region's pixels, packed, then sorted so each colour is one run.
    scratch.clear();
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

double required_text_contrast(double size, std::uint16_t weight) noexcept {
    const bool large = size >= large_text_size || (size >= large_bold_text_size && weight >= bold_text_weight);
    const double required = large ? large_text_contrast : normal_text_contrast;
    return required;
}

void check_text_contrast(const Window& window, const SemanticSnapshot& snapshot, const WindowCapture& capture,
                         std::vector<WindowGuidelineFinding>& findings) {
    std::vector<TextSubject> subjects{};
    collect_text_subjects(window, snapshot.roots, FontSpec{}, subjects);
    std::vector<std::uint32_t> scratch{};
    for (const TextSubject& subject : subjects) {
        const SemanticNode& node = *subject.node;
        const TextContrastReading reading = read_text_contrast(capture, node.bounds, scratch);
        if (!reading.judged) {
            continue;
        }
        const double size = subject.font.size * node.effective_scale;
        const double required = required_text_contrast(size, subject.font.weight);
        if (reading.ratio >= required) {
            continue;
        }
        add_finding(text_contrast_check, node,
                    "contrast " + number_text(std::round(reading.ratio * 100.0) / 100.0) + ":1 (" +
                        colour_text(reading.dark) + " on " + colour_text(reading.light) + "), needs " +
                        number_text(required) + ":1 for " + number_text(size) + "-unit text at weight " +
                        std::to_string(subject.font.weight),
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

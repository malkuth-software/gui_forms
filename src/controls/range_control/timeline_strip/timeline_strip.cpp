#include "../../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/timeline_strip.hpp"

#include "gui_forms/control/product/resolved_product.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/layout/types/layout_types.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <typeinfo>

namespace gui_forms {
namespace {

// A tick's length across the strip, the gap between a tick and its text,
// the least space between two kept labels, and the thumb label's padding,
// in logical units.
constexpr double tick_length = 6.0;
constexpr double tick_gap = 4.0;
constexpr double label_spacing = 4.0;
constexpr double thumb_padding = 4.0;
// The strip's breadth when nothing sizes it: across a vertical strip, and
// down a horizontal one.
constexpr double preferred_vertical_breadth = 96.0;
constexpr double preferred_horizontal_breadth = 28.0;
// The length along the axis where the container leaves it unbounded
// (a max-content query): a natural size, not the query's extent.
constexpr double preferred_length = 200.0;

constexpr stx::Array<PartField<TimelineStrip::Parts>, 5> strip_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &TimelineStrip::Parts::region},
    {.declaration = {.name = "label", .role = PartRole::tick_label, .composed_from = {}, .states = {}},
     .member = &TimelineStrip::Parts::label},
    {.declaration = {.name = "tick", .role = PartRole::tick, .composed_from = {}, .states = {}},
     .member = &TimelineStrip::Parts::tick},
    {.declaration = {.name = "thumb_label", .role = PartRole::face, .composed_from = {}, .states = {}},
     .member = &TimelineStrip::Parts::thumb_label},
    {.declaration = {.name = "thumb_text", .role = PartRole::label, .composed_from = {}, .states = {}},
     .member = &TimelineStrip::Parts::thumb_text},
}};

constexpr stx::Array<PartDeclaration, 5> strip_parts = part_declarations(strip_part_fields);

constexpr stx::Array<AnatomyState, 4> strip_states{
    AnatomyState::normal,
    AnatomyState::enabled,
    AnatomyState::disabled,
    AnatomyState::selected,
};

constexpr ControlAnatomy strip_anatomy{
    .control_id = "timeline_strip",
    .parts = strip_parts,
    .states = strip_states,
    .custom_states = {},
    .item_systems = {},
};

struct ByPosition final {
    [[nodiscard]] bool operator()(const TimelineLabel& left, const TimelineLabel& right) const noexcept {
        return left.position < right.position;
    }
};

Rect joined(Rect left, Rect right) noexcept {
    if (left.empty()) {
        return right;
    }
    if (right.empty()) {
        return left;
    }
    const double x = std::min(left.x, right.x);
    const double y = std::min(left.y, right.y);
    const double right_edge = std::max(left.x + left.width, right.x + right.width);
    const double bottom = std::max(left.y + left.height, right.y + right.height);
    const Rect result{x, y, right_edge - x, bottom - y};
    return result;
}

} // namespace

TimelineStrip::TimelineStrip(StableId stable_id) : Control(std::move(stable_id)) {
    follow_framework_states(typeid(TimelineStrip));
    focusable = false;
    tab_stop = false;
}

void TimelineStrip::follow(const std::shared_ptr<ScrollBar>& bar) {
    require_mutable();
    ++generation_;
    bar_ = bar;
    dragging_ = false;
    if (!bar) {
        minimum_ = 0.0;
        maximum_ = 0.0;
        value_ = 0.0;
        lay_out();
        invalidate(Dirty::paint);
        return;
    }
    ScrollBar& followed = *bar;
    orientation_ = followed.orientation.read();
    minimum_ = followed.minimum.read();
    maximum_ = followed.maximum.read();
    value_ = followed.value.read();
    on(followed.range_changed(), *this, &TimelineStrip::on_range, generation_);
    on(followed.value_changed(), *this, &TimelineStrip::on_value, generation_);
    on(followed.scroll(), *this, &TimelineStrip::on_scroll, generation_);
    lay_out();
    invalidate(Dirty::measure | Dirty::paint);
}

void TimelineStrip::set_labels(const std::span<const TimelineLabel> labels) {
    require_mutable();
    for (const TimelineLabel& label : labels) {
        if (!std::isfinite(label.position)) {
            throw std::invalid_argument("a timeline label's position must be finite");
        }
    }
    std::vector<TimelineLabel> sorted(labels.begin(), labels.end());
    std::stable_sort(sorted.begin(), sorted.end(), ByPosition{});
    labels_ = std::move(sorted);
    thumb_section_present_ = false;
    lay_out();
    invalidate(Dirty::paint | Dirty::semantics);
}

std::span<const TimelineLabel> TimelineStrip::labels() const& noexcept {
    const std::span<const TimelineLabel> result(labels_);
    return result;
}

std::span<const std::size_t> TimelineStrip::shown_labels() const& noexcept {
    const std::span<const std::size_t> result(shown_);
    return result;
}

Rect TimelineStrip::label_bounds(const std::size_t shown) const noexcept {
    if (shown >= placed_.size()) {
        return Rect{};
    }
    const Rect result = placed_[shown].text;
    return result;
}

stxlib::Optional<double> TimelineStrip::offset_of(const double position) const noexcept {
    const double span = maximum_ - minimum_;
    if (bar_.expired() || !(span > 0.0)) {
        return stxlib::Optional<double>();
    }
    const Rect client = client_rectangle();
    const double extent = vertical() ? client.height : client.width;
    const double ratio = std::clamp((position - minimum_) / span, 0.0, 1.0);
    const bool mirrored = !vertical() && effective_layout_direction() == LayoutDirection::right_to_left;
    const double along = extent * (mirrored ? 1.0 - ratio : ratio);
    return stxlib::Optional<double>::of(along);
}

std::string_view TimelineStrip::thumb_text() const& noexcept {
    if (!thumb_section_present_ || thumb_section_ >= labels_.size()) {
        return {};
    }
    const std::string_view result = labels_[thumb_section_].text;
    return result;
}

FontSpec TimelineStrip::label_font() const noexcept {
    const FontSpec font = text_font(product::typography(*this).caption);
    return font;
}

void TimelineStrip::on_range(const std::uint32_t generation, const double minimum_value,
                             const double maximum_value) {
    if (generation != generation_) {
        return;
    }
    minimum_ = minimum_value;
    maximum_ = maximum_value;
    // A new range moves every label: lay out again.
    lay_out();
    invalidate(Dirty::paint);
}

void TimelineStrip::on_value(const std::uint32_t generation, const double value) {
    if (generation != generation_) {
        return;
    }
    value_ = value;
    // The section at the value: the last label at or before it. Its text
    // is measured only when the section changes during a drag.
    const std::vector<TimelineLabel>::const_iterator after =
        std::upper_bound(labels_.begin(), labels_.end(), TimelineLabel{.position = value, .text = {}}, ByPosition{});
    const bool present = after != labels_.begin();
    const std::size_t section = present ? static_cast<std::size_t>(after - labels_.begin()) - 1U : 0U;
    if (present != thumb_section_present_ || section != thumb_section_) {
        thumb_section_present_ = present;
        thumb_section_ = section;
        const TextExtent extent =
            present ? measure_text_extent_utf8(labels_[section].text, label_font()) : TextExtent{};
        thumb_text_size_ = extent.logical_size;
        // The node's value is the section's text.
        invalidate(Dirty::semantics);
    }
    if (dragging_) {
        invalidate(Dirty::paint);
    }
}

void TimelineStrip::on_scroll(const std::uint32_t generation, const RangeScrollEvent& event) {
    if (generation != generation_) {
        return;
    }
    const bool dragging = event.action == RangeAction::thumb_track;
    if (dragging == dragging_) {
        return;
    }
    dragging_ = dragging;
    on_value(generation, event.new_value);
    invalidate(Dirty::paint);
}

void TimelineStrip::lay_out() {
    placed_.clear();
    shown_.clear();
    const FontSpec font = label_font();
    if (thumb_section_present_ && !same_representation(font, placed_font_)) {
        thumb_text_size_ = measure_text_extent_utf8(thumb_text(), font).logical_size;
    }
    placed_font_ = font;
    const Rect client = client_rectangle();
    const double span = maximum_ - minimum_;
    if (bar_.expired() || !(span > 0.0) || client.empty()) {
        return;
    }
    const double extent = vertical() ? client.height : client.width;
    // The far edge of the last kept label along the axis.
    double reached = -label_spacing;
    for (std::size_t index = 0U; index < labels_.size(); ++index) {
        const TimelineLabel& label = labels_[index];
        if (label.position < minimum_ || label.position > maximum_ || label.text.empty()) {
            continue;
        }
        const stxlib::Optional<double> at = offset_of(label.position);
        const double offset = *at.value();
        const Size size = measure_text_extent_utf8(label.text, font).logical_size;
        const double length = vertical() ? size.height : size.width;
        const double start = std::clamp(offset - length * 0.5, 0.0, std::max(0.0, extent - length));
        if (start < reached + label_spacing) {
            continue;
        }
        reached = start + length;
        const double across = tick_length + tick_gap;
        const Rect text = vertical() ? Rect{client.x + across, client.y + start, size.width, size.height}
                                     : Rect{client.x + start, client.y + across, size.width, size.height};
        placed_.push_back(Placed{.index = index, .offset = offset, .text = text});
        shown_.push_back(index);
    }
}

Rect TimelineStrip::thumb_face() const noexcept {
    const stxlib::Optional<double> at = offset_of(value_);
    if (at.absent() || !thumb_section_present_) {
        return Rect{};
    }
    const Rect client = client_rectangle();
    const double width = thumb_text_size_.width + thumb_padding * 2.0;
    const double height = thumb_text_size_.height + thumb_padding * 2.0;
    const double extent = vertical() ? client.height : client.width;
    const double length = vertical() ? height : width;
    const double start = std::clamp(*at.value(), 0.0, std::max(0.0, extent - length));
    const double across = tick_length + tick_gap;
    const Rect face = vertical() ? Rect{client.x + across, client.y + start, width, height}
                                 : Rect{client.x + start, client.y + across, width, height};
    return face;
}

Size TimelineStrip::measure(const Size available) {
    const Rect requested = requested_bounds();
    const bool upright = vertical();
    const double along_width = available.width >= practical_unbounded_extent ? preferred_length : available.width;
    const double along_height = available.height >= practical_unbounded_extent ? preferred_length : available.height;
    const double width = requested.width > 0.0 ? requested.width
                                               : (upright ? preferred_vertical_breadth : along_width);
    const double height = requested.height > 0.0 ? requested.height
                                                 : (upright ? along_height : preferred_horizontal_breadth);
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void TimelineStrip::arrange(const Rect final_bounds) {
    const Rect before = client_rectangle();
    arrange_self(final_bounds);
    const Rect after = client_rectangle();
    // A different caption face can change both the retained set and its
    // clipping rectangles even if the strip keeps its size.
    if (before != after || !same_representation(placed_font_, label_font())) {
        lay_out();
        invalidate(Dirty::paint);
    }
}

void TimelineStrip::on_paint(Painter& painter, Rect) {
    const Parts declared = parts();
    const Rect client = client_rectangle();
    const FontSpec font = label_font();
    PartPaint tick{.role = PartRole::tick, .states = declared.tick.drawn_state_set(),
                   .family = ControlVisualRole::panel};
    PartPaint label{.role = PartRole::tick_label, .states = declared.label.drawn_state_set(),
                    .family = ControlVisualRole::panel};
    label.font = font;
    label.tone = PartTextTone::secondary;
    for (std::size_t shown = 0U; shown < placed_.size(); ++shown) {
        const Placed& placed = placed_[shown];
        tick.bounds = vertical() ? Rect{client.x, client.y + std::floor(placed.offset), tick_length, 1.0}
                                 : Rect{client.x + std::floor(placed.offset), client.y, 1.0, tick_length};
        tick.key.set(PartKey{"tick", {}, stxlib::Optional<std::size_t>::of(shown)});
        paint_part(painter, *this, tick);
        label.bounds = placed.text;
        label.text = lend_paint_text(labels_[placed.index].text);
        label.key.set(PartKey{"label", {}, stxlib::Optional<std::size_t>::of(shown)});
        paint_part(painter, *this, label);
    }
    if (!dragging_ || declared.thumb_label.bounds.empty()) {
        return;
    }
    PartPaint face{.role = PartRole::face, .bounds = declared.thumb_label.bounds,
                   .states = declared.thumb_label.drawn_state_set(), .family = ControlVisualRole::tool_tip};
    face.key.set(PartKey{"thumb_label", {}, {}});
    paint_part(painter, *this, face);
    PartPaint text{.role = PartRole::label, .bounds = declared.thumb_text.bounds,
                   .states = declared.thumb_text.drawn_state_set(), .family = ControlVisualRole::tool_tip};
    text.text = lend_paint_text(thumb_text());
    text.font = font;
    text.key.set(PartKey{"thumb_text", {}, {}});
    paint_part(painter, *this, text);
}

// A group, as the read-only strips beside a control publish (a status
// strip, a ribbon group): named, its value the section at the bar's value,
// no actions, since the strip takes no input.
SemanticDescriptor TimelineStrip::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::group;
    descriptor.name = accessible_name.read().empty() ? std::string("Timeline") : accessible_name.read();
    descriptor.value = std::string(thumb_text());
    descriptor.description = accessible_description.read();
    descriptor.orientation.set(vertical() ? SemanticOrientation::vertical : SemanticOrientation::horizontal);
    descriptor.exposed = true;
    return descriptor;
}

const ControlAnatomy& TimelineStrip::anatomy() const noexcept {
    return strip_anatomy;
}

void TimelineStrip::publish_part_geometry(std::span<PartGeometry> geometry) const {
    Parts record;
    const Rect client = client_rectangle();
    record.region = PartGeometry::from_bounds(client);
    Rect labels_extent{};
    Rect ticks_extent{};
    for (const Placed& placed : placed_) {
        labels_extent = joined(labels_extent, placed.text);
        const Rect tick = vertical() ? Rect{client.x, client.y + std::floor(placed.offset), tick_length, 1.0}
                                     : Rect{client.x + std::floor(placed.offset), client.y, 1.0, tick_length};
        ticks_extent = joined(ticks_extent, tick);
    }
    const AnatomyStateSet drawn_states = anatomy_states();
    if (!labels_extent.empty()) {
        record.label = PartGeometry::from_bounds(labels_extent);
        record.tick = PartGeometry::from_bounds(ticks_extent);
        record.label.drawn_states.set(drawn_states);
        record.tick.drawn_states.set(drawn_states);
    }
    if (dragging_) {
        const Rect face = thumb_face();
        if (!face.empty()) {
            record.thumb_label = PartGeometry::from_bounds(face);
            record.thumb_text = PartGeometry::from_bounds(Rect{face.x + thumb_padding, face.y + thumb_padding,
                                                               thumb_text_size_.width, thumb_text_size_.height});
            AnatomyStateSet lit = drawn_states;
            lit.insert(AnatomyState::selected);
            record.thumb_label.drawn_states.set(lit);
            record.thumb_text.drawn_states.set(lit);
        }
    }
    write_parts(anatomy(), strip_part_fields, record, geometry);
}

TimelineStrip::Parts TimelineStrip::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), strip_part_fields, published.parts(), record);
    return record;
}

} // namespace gui_forms

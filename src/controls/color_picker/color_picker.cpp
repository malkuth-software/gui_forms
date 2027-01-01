#include "../../core/binding/property_table/local_entries.hpp"
#include "../../core/anatomy/field_tables.hpp"
#include "gui_forms/controls/color_picker.hpp"
#include "gui_forms/types/saturating_cast/saturating_cast.hpp"
#include "gui_forms/event/call_out/call_out.hpp"

#include "gui_forms/controls/color_value_editor.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "gui_forms/types/part_raster/part_raster.hpp"
#include "gui_forms/surface_root/surface_root.hpp"
#include "stxlib/rounding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <memory>
#include <typeinfo>
#include <utility>

#include <stxlib/result.hpp>
#include <stxlib/unique.hpp>

namespace gui_forms {

namespace {

// The picker in its own coordinates: its committed arranged size at the
// origin (as Panel::local_bounds and ButtonBase::local_bounds give it).
Rect picker_local_bounds(const Control& control) noexcept {
    const Rect arranged = control.committed_arranged_bounds();
    const Rect local{0.0, 0.0, arranged.width, arranged.height};
    return local;
}

// The field thumb's side, and the track thumbs' height beyond the track.
constexpr double field_thumb_extent = 10.0;
constexpr double track_thumb_height = 6.0;
constexpr double track_thumb_overhang = 2.0;
// The keyboard steps.
constexpr double fine_step = 0.01;
constexpr double coarse_step = 0.1;
constexpr double hue_step = 5.0;
constexpr double hue_coarse_step = 30.0;
constexpr std::int32_t alpha_step = 16;

double clamp_unit(double value) noexcept {
    const double result = std::clamp(value, 0.0, 1.0);
    return result;
}

// A hue in [0, 360): 360 is 0, and steps past either end wrap.
double wrap_hue(double hue) noexcept {
    double wrapped = std::fmod(hue, 360.0);
    if (wrapped < 0.0) {
        wrapped += 360.0;
    }
    if (wrapped >= 360.0) {
        wrapped = 0.0;
    }
    return wrapped;
}

// A part's device extent at `scale`: its logical size, rounded up.
DeviceExtent device_extent_of(Rect area, double scale) noexcept {
    const double width = std::ceil(std::max(0.0, area.width) * scale);
    const double height = std::ceil(std::max(0.0, area.height) * scale);
    const DeviceExtent extent{gui_forms::detail::saturating_cast<std::uint32_t>(width),
                              gui_forms::detail::saturating_cast<std::uint32_t>(height)};
    return extent;
}

// `kept` when it can be written again (the picker holds its last reference
// and it has this extent and scale), else a new raster, null when none of
// that extent can be made.
std::shared_ptr<PartRaster> writable_raster(const std::shared_ptr<PartRaster>& kept, DeviceExtent extent,
                                            DeviceScale scale) {
    const bool reusable = kept && kept.use_count() == 1 && (*kept).extent() == extent && (*kept).scale() == scale;
    if (reusable) {
        return kept;
    }
    std::shared_ptr<PartRaster> made = PartRaster::create(extent, scale);
    return made;
}

// One opaque pixel of a part raster (premultiplied BGRA8) at byte `at`.
void write_opaque_pixel(std::span<std::uint8_t> pixels, std::size_t at, Color colour) noexcept {
    pixels[at] = colour.blue;
    pixels[at + 1U] = colour.green;
    pixels[at + 2U] = colour.red;
    pixels[at + 3U] = 255U;
}

std::uint8_t channel(double unit) noexcept {
    const double scaled = clamp_unit(unit) * 255.0;
    const std::uint8_t result = static_cast<std::uint8_t>(stxlib::round_to_i64_saturated(scaled));
    return result;
}

constexpr stx::Array<AnatomyState, 2> color_picker_thumb_states{{
    AnatomyState::pressed, AnatomyState::captured}};

constexpr stx::Array<PartField<ColorPicker::Parts>, 9> color_picker_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::region},
    {.declaration = {.name = "field", .role = PartRole::well, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::field},
    {.declaration = {.name = "field_thumb", .role = PartRole::thumb, .composed_from = {},
                     .states = color_picker_thumb_states},
     .member = &ColorPicker::Parts::field_thumb},
    {.declaration = {.name = "hue_track", .role = PartRole::track, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::hue_track},
    {.declaration = {.name = "hue_thumb", .role = PartRole::thumb, .composed_from = {},
                     .states = color_picker_thumb_states},
     .member = &ColorPicker::Parts::hue_thumb},
    {.declaration = {.name = "alpha_track", .role = PartRole::track, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::alpha_track},
    {.declaration = {.name = "alpha_thumb", .role = PartRole::thumb, .composed_from = {},
                     .states = color_picker_thumb_states},
     .member = &ColorPicker::Parts::alpha_thumb},
    {.declaration = {.name = "swatch", .role = PartRole::chip, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::swatch},
    {.declaration = {.name = "focus", .role = PartRole::focus, .composed_from = {}, .states = {}},
     .member = &ColorPicker::Parts::focus},
}};

constexpr stx::Array<StateField<ColorPicker::States>, 7> color_picker_state_fields{{
    {.state = AnatomyState::normal, .member = &ColorPicker::States::normal},
    {.state = AnatomyState::pressed, .member = &ColorPicker::States::pressed},
    {.state = AnatomyState::captured, .member = &ColorPicker::States::captured},
    {.state = AnatomyState::enabled, .member = &ColorPicker::States::enabled},
    {.state = AnatomyState::disabled, .member = &ColorPicker::States::disabled},
    {.state = AnatomyState::focused, .member = &ColorPicker::States::focused},
    {.state = AnatomyState::focus_visible, .member = &ColorPicker::States::focus_visible},
}};

constexpr stx::Array<PartDeclaration, 9> color_picker_parts = part_declarations(color_picker_part_fields);
constexpr stx::Array<AnatomyState, 7> color_picker_states = state_declarations(color_picker_state_fields);

constexpr ControlAnatomy color_picker_anatomy{
    .control_id = "color_picker",
    .parts = color_picker_parts,
    .states = color_picker_states,
    .custom_states = {},
    .item_systems = {},
};

// The events ColorPicker adds to those of Control, in declaration order.
constexpr stx::Array<InteractionDeclaration, 2> color_picker_interactions{{
    {.name = "value_changed", .payload = "Color", .mutable_payload = false},
    {.name = "value_committed", .payload = "Color", .mutable_payload = false},
}};

} // namespace

ColorPicker::ColorPicker(StableId stable_id, Color initial_value) : Control(std::move(stable_id)) {
    focusable = true;
    cursor = stxlib::Optional<CursorKind>::of(CursorKind::hand);
    value = initial_value;
    // The write above runs written only when the colour differs from the
    // cell's initial white; place the thumbs either way.
    hsv_ = hsv_of(value.read(), ColorPickerHsv{});
    paint_declared_parts(typeid(ColorPicker));
}

// -- colour model ---------------------------------------------------------------

Color ColorPicker::color_of(ColorPickerHsv hsv, std::uint8_t alpha) noexcept {
    const double hue = wrap_hue(hsv.hue);
    const double saturation = clamp_unit(hsv.saturation);
    const double brightness = clamp_unit(hsv.brightness);
    const double chroma = brightness * saturation;
    const double sector = hue / 60.0;
    const double second = chroma * (1.0 - std::fabs(std::fmod(sector, 2.0) - 1.0));
    const double base = brightness - chroma;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    // wrap_hue gives [0, 360) for a finite hue; a sector outside 0 to 5
    // (a non-finite hue from a broken host) is sector 0, never a cast of
    // a value no integer holds (audit 2026-12-20 Q28-007).
    const double floored = std::floor(sector);
    const std::int32_t sector_index = floored >= 0.0 && floored < 6.0 ? static_cast<std::int32_t>(floored) : 0;
    switch (sector_index) {
    case 0: red = chroma; green = second; break;
    case 1: red = second; green = chroma; break;
    case 2: green = chroma; blue = second; break;
    case 3: green = second; blue = chroma; break;
    case 4: red = second; blue = chroma; break;
    default: red = chroma; blue = second; break;
    }
    const Color result = Color::rgba(channel(red + base), channel(green + base), channel(blue + base), alpha);
    return result;
}

ColorPickerHsv ColorPicker::hsv_of(Color colour, ColorPickerHsv previous) noexcept {
    const double red = static_cast<double>(colour.red) / 255.0;
    const double green = static_cast<double>(colour.green) / 255.0;
    const double blue = static_cast<double>(colour.blue) / 255.0;
    const double largest = std::max({red, green, blue});
    const double smallest = std::min({red, green, blue});
    const double chroma = largest - smallest;
    ColorPickerHsv result = previous;
    result.brightness = largest;
    // Black keeps the saturation and the hue; a grey keeps the hue.
    if (largest <= 0.0) {
        return result;
    }
    result.saturation = chroma / largest;
    if (chroma <= 0.0) {
        return result;
    }
    double hue = 0.0;
    if (largest == red) {
        hue = 60.0 * std::fmod((green - blue) / chroma, 6.0);
    } else if (largest == green) {
        hue = 60.0 * ((blue - red) / chroma + 2.0);
    } else {
        hue = 60.0 * ((red - green) / chroma + 4.0);
    }
    result.hue = wrap_hue(hue);
    return result;
}

void ColorPicker::set_hsv(ColorPickerHsv incoming) {
    require_mutable();
    if (!std::isfinite(incoming.hue) || !std::isfinite(incoming.saturation) ||
        !std::isfinite(incoming.brightness)) {
        throw std::invalid_argument("ColorPicker HSV components must be finite");
    }
    if (incoming.hue < 0.0 || incoming.hue > 360.0 || incoming.saturation < 0.0 || incoming.saturation > 1.0 ||
        incoming.brightness < 0.0 || incoming.brightness > 1.0) {
        throw std::invalid_argument("ColorPicker HSV components are out of range");
    }
    incoming.hue = wrap_hue(incoming.hue);
    apply(incoming, value.read().alpha);
}

void ColorPicker::apply(ColorPickerHsv next, std::uint8_t alpha) {
    const bool moved = !(next == hsv_);
    hsv_ = next;
    picking_ = true;
    try {
        value = color_of(next, alpha);
    } catch (...) {
        picking_ = false;
        throw;
    }
    picking_ = false;
    // An HSV move that lands on the same colour (a hue change of a grey)
    // still moves a thumb.
    if (moved) {
        invalidate(Dirty::paint | Dirty::semantics);
    }
}

// -- layout ---------------------------------------------------------------------

Size ColorPicker::measure(Size available) {
    const Rect requested = requested_bounds();
    const Size preferred{requested.width > 0.0 ? requested.width : 220.0,
                         requested.height > 0.0 ? requested.height : 180.0};
    const Size result{std::min(std::max(0.0, available.width), preferred.width),
                      std::min(std::max(0.0, available.height), preferred.height)};
    return result;
}

ColorPicker::Layout ColorPicker::layout_parts() const noexcept {
    const Rect bounds = picker_local_bounds(*this);
    const double tracks = alpha_enabled.read() ? 2.0 : 1.0;
    const double inner_width = std::max(0.0, bounds.width - inset * 2.0);
    const double inner_height = std::max(0.0, bounds.height - inset * 2.0);
    const double top_height = std::max(0.0, inner_height - swatch_height - part_gap);
    const double field_width = std::max(0.0, inner_width - tracks * (track_width + part_gap));
    Layout layout{};
    layout.field = Rect{inset, inset, field_width, top_height};
    layout.hue_track = Rect{inset + field_width + part_gap, inset, track_width, top_height};
    if (alpha_enabled.read()) {
        layout.alpha_track = Rect{layout.hue_track.x + track_width + part_gap, inset, track_width, top_height};
    }
    layout.swatch = Rect{inset, inset + top_height + part_gap, inner_width, std::min(swatch_height, inner_height)};
    return layout;
}

Rect ColorPicker::field_thumb_bounds(const Layout& layout) const noexcept {
    const double x = layout.field.x + hsv_.saturation * layout.field.width;
    const double y = layout.field.y + (1.0 - hsv_.brightness) * layout.field.height;
    const double half = field_thumb_extent * 0.5;
    const Rect result{x - half, y - half, field_thumb_extent, field_thumb_extent};
    return result;
}

Rect ColorPicker::hue_thumb_bounds(const Layout& layout) const noexcept {
    const double y = layout.hue_track.y + hsv_.hue / 360.0 * layout.hue_track.height;
    const Rect result{layout.hue_track.x - track_thumb_overhang, y - track_thumb_height * 0.5,
                      layout.hue_track.width + track_thumb_overhang * 2.0, track_thumb_height};
    return result;
}

Rect ColorPicker::alpha_thumb_bounds(const Layout& layout) const noexcept {
    if (!alpha_enabled.read()) {
        return {};
    }
    const double opacity = static_cast<double>(value.read().alpha) / 255.0;
    const double y = layout.alpha_track.y + (1.0 - opacity) * layout.alpha_track.height;
    const Rect result{layout.alpha_track.x - track_thumb_overhang, y - track_thumb_height * 0.5,
                      layout.alpha_track.width + track_thumb_overhang * 2.0, track_thumb_height};
    return result;
}

ColorPickerPart ColorPicker::part_at(const Layout& layout, Point local) const noexcept {
    if (layout.field.contains(local)) {
        return ColorPickerPart::field;
    }
    if (layout.hue_track.contains(local)) {
        return ColorPickerPart::hue;
    }
    if (alpha_enabled.read() && layout.alpha_track.contains(local)) {
        return ColorPickerPart::alpha;
    }
    return ColorPickerPart::none;
}

// -- input ----------------------------------------------------------------------

void ColorPicker::pick(ColorPickerPart part, Point local) {
    const Layout layout = layout_parts();
    ColorPickerHsv next = hsv_;
    std::uint8_t alpha = value.read().alpha;
    switch (part) {
    case ColorPickerPart::field: {
        const double width = std::max(1.0, layout.field.width);
        const double height = std::max(1.0, layout.field.height);
        next.saturation = clamp_unit((local.x - layout.field.x) / width);
        next.brightness = 1.0 - clamp_unit((local.y - layout.field.y) / height);
        break;
    }
    case ColorPickerPart::hue: {
        const double height = std::max(1.0, layout.hue_track.height);
        // The bottom end is 360, which is the top's red; keep it just below.
        next.hue = std::min(clamp_unit((local.y - layout.hue_track.y) / height) * 360.0, 359.999);
        break;
    }
    case ColorPickerPart::alpha: {
        const double height = std::max(1.0, layout.alpha_track.height);
        alpha = channel(1.0 - (local.y - layout.alpha_track.y) / height);
        break;
    }
    case ColorPickerPart::none:
        // A press outside the field and tracks picks nothing.
        return;
    default:
        // No other part exists; a value outside the enumeration picks nothing.
        return;
    }
    apply(next, alpha);
}

void ColorPicker::on_mouse_down(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && effectively_enabled()) {
        const ColorPickerPart part = part_at(layout_parts(), arguments.location);
        if (part != ColorPickerPart::none) {
            dragged_ = part;
            invalidate(Dirty::paint);
            pick(part, arguments.location);
            arguments.handled = true;
        }
    }
    Control::on_mouse_down(arguments);
}

void ColorPicker::on_mouse_move(MouseEventArgs& arguments) {
    if (dragged_ != ColorPickerPart::none) {
        pick(dragged_, arguments.location);
        arguments.handled = true;
    }
    Control::on_mouse_move(arguments);
}

void ColorPicker::on_mouse_up(MouseEventArgs& arguments) {
    if (arguments.button == PointerButton::primary && dragged_ != ColorPickerPart::none) {
        const ColorPickerPart part = dragged_;
        dragged_ = ColorPickerPart::none;
        pick(part, arguments.location);
        invalidate(Dirty::paint);
        arguments.handled = true;
        if (!gui_forms::detail::call_out(gui_forms::detail::CallOutCaller::of(*this),
                                         value_committed_, value.read())) {
            return;
        }
    }
    Control::on_mouse_up(arguments);
}

void ColorPicker::on_key_down(KeyEventArgs& arguments) {
    Control::on_key_down(arguments);
    if (arguments.handled || !effectively_enabled()) {
        return;
    }
    const bool shift = has_modifier(arguments.modifiers, Modifier::shift);
    const double step = shift ? coarse_step : fine_step;
    ColorPickerHsv next = hsv_;
    std::int32_t alpha = static_cast<std::int32_t>(value.read().alpha);
    bool recognized = true;
    switch (arguments.physical_key) {
    case PhysicalKey::left:
        next.saturation = clamp_unit(next.saturation - step);
        break;
    case PhysicalKey::right:
        next.saturation = clamp_unit(next.saturation + step);
        break;
    case PhysicalKey::up:
        next.brightness = clamp_unit(next.brightness + step);
        break;
    case PhysicalKey::down:
        next.brightness = clamp_unit(next.brightness - step);
        break;
    case PhysicalKey::page_up:
        next.hue = wrap_hue(next.hue + (shift ? hue_coarse_step : hue_step));
        break;
    case PhysicalKey::page_down:
        next.hue = wrap_hue(next.hue - (shift ? hue_coarse_step : hue_step));
        break;
    case PhysicalKey::home:
        recognized = alpha_enabled.read();
        alpha = shift ? 0 : std::max(0, alpha - alpha_step);
        break;
    case PhysicalKey::end:
        recognized = alpha_enabled.read();
        alpha = shift ? 255 : std::min(255, alpha + alpha_step);
        break;
    default:
        recognized = false;
        break;
    }
    if (!recognized) {
        return;
    }
    apply(next, static_cast<std::uint8_t>(alpha));
    arguments.handled = true;
    gui_forms::detail::call_out_last(value_committed_, value.read());
}

void ColorPicker::on_focus_changed(bool focused) {
    focused_ = focused;
    if (!focused) {
        dragged_ = ColorPickerPart::none;
    }
    invalidate(Dirty::paint | Dirty::semantics);
}

// -- paint ----------------------------------------------------------------------

// The field's pixels for field_hue, and the hue strip's. Each raster is
// written again only while this picker holds its last reference (a
// recording of an earlier paint may still show it); null until it is first
// drawn. PartPaint and Painter take rasters as shared owners, so they are
// shared here, inside the source.
struct ColorPicker::HsvPixels final {
    std::shared_ptr<PartRaster> field{};
    double field_hue{-1.0};
    std::shared_ptr<PartRaster> hue{};
};

// The saturation-brightness field and the hue strip are drawn pixel by
// pixel from HSV, never as gradients: a picker must show the exact colour it
// picks under the pointer, and every gradient mixes in linear light (owner,
// 2026-11-16), which HSV does not. Each device pixel is color_of at the
// pixel's centre as pick() maps it: across the field saturation 0 to 1,
// down it brightness 1 to 0; down the strip hue 0 to 360. They are content
// (W-7), drawn exactly as given by an image part under the theme's well
// part, whose content rule leaves its background transparent and draws the
// frame and edges over them.
void ColorPicker::paint_hsv_areas(Painter& painter, const Layout& layout, const AnatomyStateSet& states) {
    const double scale = surface_scale();
    const DeviceScale device{scale};
    PartPaint pixels{.role = PartRole::image, .states = states, .family = ControlVisualRole::editor};
    // Made at the first paint; when it cannot be, neither area is drawn and
    // the well shows its transparent background until a later paint.
    if (hsv_pixels_.empty()) {
        stxlib::OperationResult<stxlib::Unique<HsvPixels>> made = stxlib::Unique<HsvPixels>::make();
        if (made.failed()) {
            return;
        }
        hsv_pixels_ = std::move(made).take_value();
    }
    HsvPixels& areas = *hsv_pixels_;

    const DeviceExtent field_extent = device_extent_of(layout.field, scale);
    const bool field_kept = areas.field && areas.field_hue == hsv_.hue && (*areas.field).extent() == field_extent &&
                            (*areas.field).scale() == device;
    if (!field_kept && field_extent.width > 0U && field_extent.height > 0U) {
        std::shared_ptr<PartRaster> target = writable_raster(areas.field, field_extent, device);
        if (target) {
            const PartRasterView view = (*target).view();
            const double width = static_cast<double>(field_extent.width);
            const double height = static_cast<double>(field_extent.height);
            for (std::uint32_t row = 0U; row < field_extent.height; ++row) {
                const double brightness = 1.0 - (static_cast<double>(row) + 0.5) / height;
                const std::size_t row_start = static_cast<std::size_t>(row) * view.row_bytes;
                for (std::uint32_t column = 0U; column < field_extent.width; ++column) {
                    const double saturation = (static_cast<double>(column) + 0.5) / width;
                    const Color colour = color_of(ColorPickerHsv{hsv_.hue, saturation, brightness}, 255U);
                    write_opaque_pixel(view.pixels, row_start + static_cast<std::size_t>(column) * 4U, colour);
                }
            }
            (*target).record_opacity();
            areas.field = std::move(target);
            areas.field_hue = hsv_.hue;
        }
    }
    if (areas.field && (*areas.field).extent() == field_extent && (*areas.field).scale() == device) {
        pixels.bounds = layout.field;
        pixels.raster = areas.field;
        // No anatomy part: keyed outside the anatomy (stage C, 2.10), the
        // field's pixels index 0 and the strip's index 1.
        pixels.key.set(PartKey{"hsv_pixels", {}, stxlib::Optional<std::size_t>::of(0U)});
        paint_part(painter, *this, pixels);
    }

    const DeviceExtent hue_extent = device_extent_of(layout.hue_track, scale);
    const bool hue_kept = areas.hue && (*areas.hue).extent() == hue_extent && (*areas.hue).scale() == device;
    if (!hue_kept && hue_extent.width > 0U && hue_extent.height > 0U) {
        std::shared_ptr<PartRaster> target = writable_raster(areas.hue, hue_extent, device);
        if (target) {
            const PartRasterView view = (*target).view();
            const double height = static_cast<double>(hue_extent.height);
            for (std::uint32_t row = 0U; row < hue_extent.height; ++row) {
                const double hue = (static_cast<double>(row) + 0.5) / height * 360.0;
                const Color colour = color_of(ColorPickerHsv{hue, 1.0, 1.0}, 255U);
                const std::size_t row_start = static_cast<std::size_t>(row) * view.row_bytes;
                for (std::uint32_t column = 0U; column < hue_extent.width; ++column) {
                    write_opaque_pixel(view.pixels, row_start + static_cast<std::size_t>(column) * 4U, colour);
                }
            }
            (*target).record_opacity();
            areas.hue = std::move(target);
        }
    }
    if (areas.hue && (*areas.hue).extent() == hue_extent && (*areas.hue).scale() == device) {
        pixels.bounds = layout.hue_track;
        pixels.raster = areas.hue;
        pixels.key.set(PartKey{"hsv_pixels", {}, stxlib::Optional<std::size_t>::of(1U)});
        paint_part(painter, *this, pixels);
    }
}

// Every area is a theme part in the control's states; the colour areas
// carry their content colours for the themes' content rules.
void ColorPicker::on_paint(Painter& painter, Rect) {
    const Layout layout = layout_parts();
    const ColorPicker::Parts declared = parts();
    const AnatomyStateSet states = anatomy_states();
    // The region gives the gaps between the strips an opaque ground
    // when the picker is over text. Its own content is always above it.
    PartPaint plate{};
    plate.family = ControlVisualRole::popup;
    plate.role = PartRole::region;
    plate.bounds = declared.region.bounds;
    plate.states = states;
    plate.key.set(PartKey{"region", {}, {}});
    paint_part(painter, *this, plate);
    // The field and the hue strip as pixels (paint_hsv_areas).
    paint_hsv_areas(painter, layout, states);
    // The colour areas are well parts carrying content colours (W-7): the
    // field's pure hue, the alpha ramp's colour made opaque and the
    // swatch's value. The theme's content rules draw the alpha ramp and the
    // swatch as gradients over a checkerboard, and leave the field's and
    // the strip's backgrounds transparent over their pixels.
    PartPaint well;
    well.family = ControlVisualRole::editor;
    well.role = PartRole::well;
    well.states = declared.field.drawn_state_set();
    well.corner_radius.set(0.0);
    well.bounds = declared.field.bounds;
    well.key.set(PartKey{"field", {}, {}});
    const Color pure_hue = color_of(ColorPickerHsv{hsv_.hue, 1.0, 1.0}, 255U);
    well.content_color.set(pure_hue);
    paint_part(painter, *this, well);
    // The spectrum is content as well (its rule names its colours and reads
    // no currentcolor): marked so, forced high contrast frames it rather
    // than replacing it, and a derived dark variant does not darken it.
    well.bounds = declared.hue_track.bounds;
    well.key.set(PartKey{"hue_track", {}, {}});
    well.content_color.set(pure_hue);
    paint_part(painter, *this, well);
    const Color shown = value.read();
    if (alpha_enabled.read()) {
        well.bounds = declared.alpha_track.bounds;
        well.key.set(PartKey{"alpha_track", {}, {}});
        Color opaque = shown;
        opaque.alpha = 255U;
        well.content_color.set(opaque);
        paint_part(painter, *this, well);
    }
    well.bounds = declared.swatch.bounds;
    well.key.set(PartKey{"swatch", {}, {}});
    well.content_color.set(shown);
    paint_part(painter, *this, well);

    // Only the dragged thumb is pressed (stage C, 2.11 fix 3): the
    // declaration's drawn states say which.
    PartPaint thumb;
    thumb.family = ControlVisualRole::button;
    thumb.role = PartRole::thumb;
    thumb.states = declared.field_thumb.drawn_state_set();
    thumb.bounds = declared.field_thumb.bounds;
    thumb.key.set(PartKey{"field_thumb", {}, {}});
    paint_part(painter, *this, thumb);
    thumb.states = declared.hue_thumb.drawn_state_set();
    thumb.bounds = declared.hue_thumb.bounds;
    thumb.key.set(PartKey{"hue_thumb", {}, {}});
    paint_part(painter, *this, thumb);
    if (alpha_enabled.read()) {
        thumb.states = declared.alpha_thumb.drawn_state_set();
        thumb.bounds = declared.alpha_thumb.bounds;
        thumb.key.set(PartKey{"alpha_thumb", {}, {}});
        paint_part(painter, *this, thumb);
    }
    if (focused_) {
        PartPaint focus;
        focus.family = ControlVisualRole::editor;
        focus.role = PartRole::focus;
        focus.states = declared.focus.drawn_state_set();
        focus.bounds = declared.focus.bounds;
        focus.corner_radius.set(0.0);
        focus.key.set(PartKey{"focus", {}, {}});
        paint_part(painter, *this, focus);
    }
}

// -- semantics and anatomy -------------------------------------------------------

SemanticDescriptor ColorPicker::semantic_descriptor() const {
    SemanticDescriptor result;
    result.role = SemanticRole::group;
    result.name = accessible_name.read();
    result.description = accessible_description.read();
    result.value = ColorValueEditor::format_value(value.read());
    result.actions = {SemanticAction::focus};
    result.exposed = true;
    return result;
}

const ControlAnatomy& ColorPicker::anatomy() const noexcept {
    return color_picker_anatomy;
}

AnatomyStateSet ColorPicker::anatomy_states() const {
    AnatomyStateSet states = base_anatomy_states();
    if (dragged_ != ColorPickerPart::none) {
        states.erase(AnatomyState::normal);
        states.insert(AnatomyState::pressed);
        states.insert(AnatomyState::captured);
    }
    return states;
}

void ColorPicker::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Layout layout = layout_parts();
    Parts record;
    record.region = PartGeometry::from_bounds(picker_local_bounds(*this));
    record.field = PartGeometry::from_bounds(layout.field);
    record.field_thumb = PartGeometry::from_bounds(field_thumb_bounds(layout));
    record.hue_track = PartGeometry::from_bounds(layout.hue_track);
    record.hue_thumb = PartGeometry::from_bounds(hue_thumb_bounds(layout));
    record.alpha_track = PartGeometry::from_bounds(layout.alpha_track);
    record.alpha_thumb = PartGeometry::from_bounds(alpha_thumb_bounds(layout));
    record.swatch = PartGeometry::from_bounds(layout.swatch);
    PartGeometry* dragged_thumb = nullptr;
    switch (dragged_) {
    case ColorPickerPart::field: dragged_thumb = &record.field_thumb; break;
    case ColorPickerPart::hue: dragged_thumb = &record.hue_thumb; break;
    case ColorPickerPart::alpha: dragged_thumb = &record.alpha_thumb; break;
    case ColorPickerPart::none:
        // No drag: no thumb is pressed.
        break;
    default:
        // No other part exists; no thumb is pressed.
        break;
    }
    if (dragged_thumb != nullptr) {
        (*dragged_thumb).states.insert(AnatomyState::pressed);
        (*dragged_thumb).states.insert(AnatomyState::captured);
    }
    // The picker shows focus around its field.
    record.focus = PartGeometry::from_bounds(layout.field);
    // Drawn states (stage C, 2.10): every well with the picker's states, the
    // dragged thumb with them and the others with the base states (no
    // drag's), the focus with the cue.
    const AnatomyStateSet drawn_states = anatomy_states();
    const AnatomyStateSet resting = base_anatomy_states();
    record.field.drawn_states.set(drawn_states);
    record.hue_track.drawn_states.set(drawn_states);
    record.alpha_track.drawn_states.set(drawn_states);
    record.swatch.drawn_states.set(drawn_states);
    record.field_thumb.drawn_states.set(dragged_ == ColorPickerPart::field ? drawn_states : resting);
    record.hue_thumb.drawn_states.set(dragged_ == ColorPickerPart::hue ? drawn_states : resting);
    record.alpha_thumb.drawn_states.set(dragged_ == ColorPickerPart::alpha ? drawn_states : resting);
    AnatomyStateSet focus_states = drawn_states;
    focus_states.insert(AnatomyState::focus_visible);
    record.focus.drawn_states.set(focus_states);
    write_parts(anatomy(), color_picker_part_fields, record, geometry);
}

ColorPicker::Parts ColorPicker::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), color_picker_part_fields, published.parts(), record);
    return record;
}

ColorPicker::States ColorPicker::states() const {
    States record;
    read_states(color_picker_state_fields, anatomy_states(), record);
    return record;
}

void ColorPicker::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), color_picker_interactions.begin(), color_picker_interactions.end());
}

// -- properties -----------------------------------------------------------------

void ColorPicker::prepare_write(const decltype(value)&, Color&) {
    require_mutable();
}

void ColorPicker::written(const decltype(value)&) {
    if (!picking_) {
        hsv_ = hsv_of(value.read(), hsv_);
    }
    invalidate(Dirty::paint | Dirty::semantics);
    publish_change(value_changed_, value.read());
}

// property_codemod begin ColorPicker (tools/property_families/color_picker.json; generated, do not edit)

namespace {

constexpr PropertySpec color_picker_value_spec{
    .name = "value",
    .kind = BindingValueKind::color,
    .category = "Data",
    .description = "The picked color.",
    .default_value = PropertyDefault::color(Color::rgba(255, 255, 255)),
    .effects = Dirty::paint | Dirty::semantics,
    .operations = {true, true, false, true},
    .assignable_member = true,
    .binding_direction = PropertyBindingDirection::two_way,
};

constexpr PropertySpec color_picker_alpha_enabled_spec{
    .name = "alpha_enabled",
    .kind = BindingValueKind::boolean,
    .category = "Behavior",
    .description = "Whether the alpha track is shown and the alpha can be picked.",
    .default_value = PropertyDefault::boolean(true),
    .effects = Dirty::paint | Dirty::hit_test | Dirty::semantics,
    .bindable = false,
    .assignable_member = true,
};

} // namespace

const std::array<PropertyEntry, ColorPicker::color_picker_property_count>& ColorPicker::color_picker_property_entries() noexcept {
    static constexpr stx::Array<PropertyEntry, 2U> own{{
        {"value", &describe_property<color_picker_value_spec>,
         &read_cell_entry<ColorPicker, decltype(&ColorPicker::value), &ColorPicker::value>,
         &write_cell_entry<ColorPicker, decltype(&ColorPicker::value), &ColorPicker::value>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<ColorPicker, decltype(&ColorPicker::value_changed_), &ColorPicker::value_changed_>},
        {"alpha_enabled", &describe_property<color_picker_alpha_enabled_spec>,
         &read_cell_entry<ColorPicker, decltype(&ColorPicker::alpha_enabled), &ColorPicker::alpha_enabled>,
         &write_cell_entry<ColorPicker, decltype(&ColorPicker::alpha_enabled), &ColorPicker::alpha_enabled>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "ColorPicker's property table names a property twice");
    static const std::array<PropertyEntry, color_picker_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> ColorPicker::property_table() const noexcept {
    const std::array<PropertyEntry, color_picker_property_count>& entries = color_picker_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void ColorPicker::prepare_write(const decltype(alpha_enabled)&, bool&) {
    require_mutable();
}

void ColorPicker::written(const decltype(alpha_enabled)&) {
    invalidate(Dirty::paint | Dirty::hit_test | Dirty::semantics);
}

// property_codemod end ColorPicker

} // namespace gui_forms

#include "gui_forms/controls/lcd_gauge.hpp"

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "lcd_backlight_property.hpp"
#include "lcd_ink_coverage.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <memory>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gui_forms {
namespace {

// The study's face: 560 x 330, which a gauge outside any layout keeps.
constexpr double natural_width = 280.0;
constexpr double natural_height = 165.0;
// Eleven or fewer marks are all labelled majors.
constexpr std::size_t labelled_marks = 11U;
// With tick_frequency zero: ten divisions, a minor tick between.
constexpr std::size_t default_divisions = 20U;
// The hub's box, in the study's pixels (the boss's radius and a margin).
constexpr double hub_half = 30.0;

constexpr std::array<PartField<LcdGauge::Parts>, 5> lcd_gauge_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &LcdGauge::Parts::region},
    {.declaration = {.name = "face", .role = PartRole::plot, .composed_from = {}, .states = {}},
     .member = &LcdGauge::Parts::face},
    {.declaration = {.name = "scale", .role = PartRole::trace, .composed_from = {}, .states = {}},
     .member = &LcdGauge::Parts::scale},
    {.declaration = {.name = "needle", .role = PartRole::indicator, .composed_from = {}, .states = {}},
     .member = &LcdGauge::Parts::needle},
    {.declaration = {.name = "glass", .role = PartRole::sheen, .composed_from = {}, .states = {}},
     .member = &LcdGauge::Parts::glass},
}};

constexpr std::array<PartDeclaration, 5> lcd_gauge_parts = part_declarations(lcd_gauge_part_fields);

constexpr std::array<AnatomyState, 4> lcd_gauge_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled, AnatomyState::invalid,
};

constexpr ControlAnatomy lcd_gauge_anatomy{
    .control_id = "lcd_gauge",
    .parts = lcd_gauge_parts,
    .states = lcd_gauge_states,
    .custom_states = {},
    .item_systems = {},
};

// `value` with `places` digits after the point, in the classic locale.
std::string numeral(double value, std::uint32_t places) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::fixed << std::setprecision(static_cast<int>(places)) << value;
    return text.str();
}

// The scale's marks from `ratios` (GaugeBase::tick_ratios): see the class
// comment for which are majors and which carry numerals.
std::vector<detail::LcdScaleMark> scale_marks(std::vector<double> ratios, double minimum, double maximum,
                                              std::uint32_t places) {
    const bool defaulted = ratios.empty();
    if (defaulted) {
        for (std::size_t index = 0U; index <= default_divisions; ++index) {
            ratios.push_back(static_cast<double>(index) / static_cast<double>(default_divisions));
        }
    }
    std::vector<detail::LcdScaleMark> marks{};
    marks.reserve(ratios.size());
    const std::size_t last = ratios.size() - 1U;
    for (std::size_t index = 0U; index < ratios.size(); ++index) {
        detail::LcdScaleMark mark{};
        mark.ratio = ratios[index];
        bool major = index == last;
        if (defaulted) {
            major = major || index % 2U == 0U;
        } else if (ratios.size() <= labelled_marks) {
            major = true;
        } else {
            major = major || index % 10U == 0U;
            if (!major && index % 5U == 0U) mark.weight = detail::LcdMarkWeight::middle;
        }
        if (major) {
            mark.weight = detail::LcdMarkWeight::major;
            mark.label = numeral(minimum + (maximum - minimum) * mark.ratio, places);
        }
        marks.push_back(std::move(mark));
    }
    return marks;
}

} // namespace

LcdGauge::LcdGauge(StableId stable_id) : GaugeBase(std::move(stable_id)) {}

bool LcdGauge::same_face(const FaceKey& left, const FaceKey& right) noexcept {
    const bool same = left.extent == right.extent && left.scale == right.scale && left.ratios == right.ratios &&
                      left.weights == right.weights && left.labels == right.labels && left.unit == right.unit &&
                      left.settings.film == right.settings.film && left.settings.ink == right.settings.ink &&
                      left.settings.needle == right.settings.needle && left.settings.glass == right.settings.glass;
    return same;
}

LcdGauge::Settings LcdGauge::resolve_settings() const {
    Settings settings{};
    const Rect client = client_rectangle();
    const detail::LcdPartTheme film = detail::lcd_part_theme(*this, PartRole::plot, "face", client);
    const detail::LcdPartTheme ink = detail::lcd_part_theme(*this, PartRole::trace, "scale", client);
    const detail::LcdPartTheme needle = detail::lcd_part_theme(*this, PartRole::indicator, "needle", client);
    const detail::LcdPartTheme glass = detail::lcd_part_theme(*this, PartRole::sheen, "glass", client);
    static_cast<void>(engine_lcd::read_lcd_film_settings(film.primitive, film.parameters, settings.film));
    static_cast<void>(engine_lcd::read_lcd_ink_settings(ink.primitive, ink.parameters, settings.ink));
    static_cast<void>(engine_lcd::read_lcd_needle_settings(needle.primitive, needle.parameters, settings.needle));
    static_cast<void>(engine_lcd::read_lcd_glass_settings(glass.primitive, glass.parameters, settings.glass));
    return settings;
}

LcdGauge::FaceKey LcdGauge::face_key(DeviceExtent extent, double scale, const Settings& settings) const {
    FaceKey key{};
    key.extent = extent;
    key.scale = scale;
    const std::vector<detail::LcdScaleMark> marks =
        scale_marks(tick_ratios(), minimum.read(), maximum.read(), decimal_places.read());
    for (const detail::LcdScaleMark& mark : marks) {
        key.ratios.push_back(mark.ratio);
        key.weights.push_back(static_cast<std::uint8_t>(mark.weight));
        key.labels.push_back(mark.label);
    }
    key.unit = units.read();
    key.settings = settings;
    return key;
}

double LcdGauge::shown_backlight() const {
    const Settings settings = resolve_settings();
    const double shown = engine_lcd::lcd_backlight(level_, settings.film.lamp_ceiling);
    return shown;
}

bool LcdGauge::animating() const noexcept {
    const bool running = lamp_timer_.started();
    return running;
}

double LcdGauge::needle_angle() const {
    const Rect client = client_rectangle();
    const Settings settings = resolve_settings();
    const engine_lcd::LcdGaugeGeometry geometry = engine_lcd::lcd_gauge_geometry(
        detail::lcd_device_extent(Size{client.width, client.height}, 1.0), settings.needle.sweep);
    const double angle = engine_lcd::lcd_gauge_angle(geometry, ratio_of(value.read()));
    return angle;
}

void LcdGauge::note_activity() {
    if (backlight.read() != LcdBacklight::timed) return;
    restart_lamp();
}

void LcdGauge::on_value_changed() {
    GaugeBase::on_value_changed();
    invalidate(Dirty::paint);
    note_activity();
}

void LcdGauge::restart_lamp() {
    lamp_timer_.stop();
    lamp_since_.reset();
    const LcdBacklight mode = backlight.read();
    const bool reduced = detail::lcd_reduced_motion(*this);
    const double was = level_;
    level_ = lcd_lamp_level(mode, 0.0, reduced, timing_);
    const bool runs = attached_window() != nullptr && lcd_lamp_changes(mode, 0.0, reduced, timing_);
    if (runs) {
        const std::shared_ptr<LcdGauge> self = std::dynamic_pointer_cast<LcdGauge>(shared_from_this());
        if (self) lamp_timer_.start(*this, lamp_interval, LampTick{self});
    }
    if (level_ != was) invalidate(Dirty::paint);
}

AnimationTickResult LcdGauge::advance(FrameTime now) {
    if (lamp_since_.absent()) lamp_since_.set(now);
    const FrameTime started = lamp_since_.value_or(now);
    const double seconds = std::chrono::duration<double>(now - started).count();
    const LcdBacklight mode = backlight.read();
    const bool reduced = detail::lcd_reduced_motion(*this);
    const double level = lcd_lamp_level(mode, seconds, reduced, timing_);
    if (!lcd_lamp_changes(mode, seconds, reduced, timing_)) lamp_timer_.stop();
    if (level == level_) return AnimationTickResult::unchanged;
    level_ = level;
    invalidate(Dirty::paint);
    return AnimationTickResult::damaged;
}

AnimationTickResult LcdGauge::LampTick::operator()(FrameTime now) const {
    const std::shared_ptr<LcdGauge> live = gauge.lock();
    if (!live) return AnimationTickResult::unchanged;
    const AnimationTickResult result = (*live).advance(now);
    return result;
}

void LcdGauge::release_bake() noexcept {
    face_baked_ = false;
    face_key_ = FaceKey{};
    film_planes_ = engine_lcd::LcdFilmPlanes{};
    ink_planes_ = engine_lcd::LcdInkPlanes{};
    glass_planes_ = engine_lcd::LcdGlassPlanes{};
    needle_baked_ = false;
    needle_planes_ = engine_lcd::LcdNeedlePlanes{};
    composed_.reset();
    composed_backlight_ = -1.0;
}

bool LcdGauge::bake_face(const FaceKey& key) {
    release_bake();
    try {
        const engine_lcd::LcdGaugeGeometry geometry = engine_lcd::lcd_gauge_geometry(key.extent, key.settings.needle.sweep);
        std::vector<detail::LcdScaleMark> marks{};
        marks.reserve(key.ratios.size());
        for (std::size_t index = 0U; index < key.ratios.size(); ++index) {
            detail::LcdScaleMark mark{};
            mark.ratio = key.ratios[index];
            mark.weight = static_cast<detail::LcdMarkWeight>(key.weights[index]);
            mark.label = key.labels[index];
            marks.push_back(std::move(mark));
        }
        std::vector<float> mask{};
        if (!detail::lcd_scale_coverage(*this, key.extent, key.scale, geometry, marks, key.unit, mask)) return false;
        const std::uint32_t film_seed = detail::lcd_seed(*this);
        engine_lcd::bake_lcd_film(key.settings.film, key.extent, key.scale, film_seed, film_planes_);
        engine_lcd::bake_lcd_ink(key.settings.ink, mask, key.extent, key.scale, ink_planes_);
        engine_lcd::bake_lcd_glass(key.settings.glass, key.extent, key.scale, film_seed, glass_planes_);
    } catch (const std::bad_alloc&) {
        release_bake();
        return false;
    } catch (const std::invalid_argument&) {
        release_bake();
        return false;
    }
    face_key_ = key;
    face_baked_ = true;
    return true;
}

bool LcdGauge::bake_needle(double ratio) {
    needle_baked_ = false;
    composed_.reset();
    try {
        const engine_lcd::LcdGaugeGeometry geometry =
            engine_lcd::lcd_gauge_geometry(face_key_.extent, face_key_.settings.needle.sweep);
        engine_lcd::bake_lcd_needle(face_key_.settings.needle, geometry, ratio, face_key_.extent, needle_planes_);
    } catch (const std::bad_alloc&) {
        needle_planes_ = engine_lcd::LcdNeedlePlanes{};
        return false;
    } catch (const std::invalid_argument&) {
        needle_planes_ = engine_lcd::LcdNeedlePlanes{};
        return false;
    }
    needle_ratio_ = ratio;
    needle_baked_ = true;
    return true;
}

std::shared_ptr<const PartRaster> LcdGauge::compose(double backlight_level, Color lamp) const {
    const Settings& settings = face_key_.settings;
    std::shared_ptr<PartRaster> made = PartRaster::create(face_key_.extent, DeviceScale{face_key_.scale});
    if (!made) return nullptr;
    const bool wrote = engine_lcd::compose_lcd_gauge(film_planes_, ink_planes_, needle_planes_, glass_planes_,
                                                     settings.film, settings.ink, settings.needle, lamp,
                                                     backlight_level, (*made).view());
    if (!wrote) return nullptr;
    (*made).record_opacity();
    std::shared_ptr<const PartRaster> raster = std::move(made);
    return raster;
}

void LcdGauge::paint_plain(Painter& painter, Rect client) {
    const AnatomyStateSet states = anatomy_states();
    PartPaint plot{.role = PartRole::plot, .bounds = client, .states = states, .family = ControlVisualRole::progress};
    plot.key.set(PartKey{"face", {}, {}});
    paint_part(painter, *this, plot);
    const std::string shown = value_text();
    PartPaint caption{.role = PartRole::caption, .bounds = client, .states = reading_states(),
                      .family = ControlVisualRole::panel};
    caption.text = lend_paint_text(shown);
    caption.font = value_font(std::max(8.0, std::min(client.height * 0.25, 18.0)));
    caption.alignment = PartTextAlignment::center;
    paint_part(painter, *this, caption);
}

Size LcdGauge::measure(Size available) {
    const Rect requested = requested_bounds();
    const double width = requested.width > 0.0 ? requested.width : natural_width;
    const double height = requested.height > 0.0 ? requested.height : natural_height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void LcdGauge::on_paint(Painter& painter, Rect) {
    lamp_timer_.note_painted();
    const Rect client = client_rectangle();
    if (client.empty()) return;
    const SurfaceRoot* const root = attached_surface_root();
    if (root == nullptr) return;
    if (part_visual_context(*this, base_anatomy_states()).high_contrast) {
        paint_plain(painter, client);
        return;
    }
    const Settings settings = resolve_settings();
    timing_ = detail::lcd_lamp_timing(settings.film);
    // A blink or a flash whose frames stopped (reduced motion, since turned
    // off) starts them again; a timed lamp waits for activity.
    const LcdBacklight mode = backlight.read();
    const bool steady_now = !lamp_timer_.started() && mode != LcdBacklight::timed;
    if (steady_now && lcd_lamp_changes(mode, 0.0, detail::lcd_reduced_motion(*this), timing_)) restart_lamp();
    const double scale = (*root).scale();
    const DeviceExtent extent = detail::lcd_device_extent(Size{client.width, client.height}, scale);
    if (extent.width == 0U || extent.height == 0U) return;
    const FaceKey key = face_key(extent, scale, settings);
    if (!face_baked_ || !same_face(key, face_key_)) {
        if (!bake_face(key)) {
            paint_plain(painter, client);
            return;
        }
    }
    const double ratio = ratio_of(value.read());
    if (!needle_baked_ || ratio != needle_ratio_) {
        if (!bake_needle(ratio)) {
            paint_plain(painter, client);
            return;
        }
    }
    const double shown = engine_lcd::lcd_backlight(level_, settings.film.lamp_ceiling);
    const Color* const chosen = lamp_color.read().value();
    const Color lamp = chosen != nullptr ? *chosen : settings.film.lamp_colour;
    if (!composed_ || shown != composed_backlight_ || !(lamp == composed_lamp_)) {
        composed_ = compose(shown, lamp);
        composed_backlight_ = shown;
        composed_lamp_ = lamp;
    }
    if (!composed_) {
        paint_plain(painter, client);
        return;
    }
    painter.draw_part_raster(composed_, Point{client.x, client.y}, 1.0);
}

// A gauge takes no input: the pointer reaches whatever lies beneath it.
bool LcdGauge::hit_test_local(Point) const {
    return false;
}

const ControlAnatomy& LcdGauge::anatomy() const noexcept {
    return lcd_gauge_anatomy;
}

void LcdGauge::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const engine_lcd::LcdGaugeGeometry placed = engine_lcd::lcd_gauge_geometry(
        detail::lcd_device_extent(Size{client.width, client.height}, 1.0), engine_lcd::LcdNeedleSettings{}.sweep);
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    record.face = PartGeometry::from_bounds(client);
    const double reach = placed.radius * std::sin(placed.sweep);
    record.scale = PartGeometry::from_bounds(Rect{client.x + placed.pivot_x - reach,
                                                  client.y + placed.pivot_y - placed.radius, reach * 2.0,
                                                  placed.radius * (1.0 - std::cos(placed.sweep))});
    const double hub = hub_half * placed.unit;
    record.needle = PartGeometry::from_bounds(
        Rect{client.x + placed.pivot_x - hub, client.y + placed.pivot_y - hub, hub * 2.0, hub * 2.0});
    record.glass = PartGeometry::from_bounds(client);
    write_parts(anatomy(), lcd_gauge_part_fields, record, geometry);
}

LcdGauge::Parts LcdGauge::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), lcd_gauge_part_fields, published.parts(), record);
    return record;
}

void LcdGauge::on_attached_to_window() {
    GaugeBase::on_attached_to_window();
    restart_lamp();
}

void LcdGauge::on_detached_from_window() noexcept {
    GaugeBase::on_detached_from_window();
    lamp_timer_.stop();
    lamp_since_.reset();
    release_bake();
}

void LcdGauge::prepare_write(const decltype(backlight)&, LcdBacklight& incoming) {
    require_mutable();
    if (!lcd_detail::lcd_backlight_known(incoming)) throw std::invalid_argument("LcdGauge backlight is outside LcdBacklight");
}

void LcdGauge::written(const decltype(backlight)&) {
    restart_lamp();
    invalidate(Dirty::paint);
}

// property_codemod begin LcdGauge (tools/property_families/lcd_gauge.json; generated, do not edit)

namespace {

PropertyDescriptor lcd_gauge_backlight_descriptor() {
    PropertyDescriptor descriptor;
    descriptor.name = "backlight";
    descriptor.kind = BindingValueKind::enumeration;
    descriptor.category = "Appearance";
    descriptor.description = "How the lamp behaves: off, on, timed, slow blink or flash.";
    descriptor.default_value = BindingValue{PropertyEnumValue{"lcd_backlight", "off", 0}};
    descriptor.invalidation_effects = Dirty::paint;
    descriptor.enumeration = lcd_detail::lcd_backlight_enum();
    descriptor.assignable_member = true;
    return descriptor;
}

const PropertyDescriptor& describe_lcd_gauge_backlight() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        lcd_gauge_backlight_descriptor(), PropertyOperations{true, true, false, false});
    return descriptor;
}

PropertyDescriptor lcd_gauge_lamp_color_descriptor() {
    PropertyDescriptor descriptor;
    descriptor.name = "lamp_color";
    descriptor.kind = BindingValueKind::color;
    descriptor.category = "Appearance";
    descriptor.description = "The colour the lamp lights in.";
    descriptor.default_value = BindingValue{};
    descriptor.invalidation_effects = Dirty::paint;
    descriptor.nullable = true;
    descriptor.assignable_member = true;
    return descriptor;
}

const PropertyDescriptor& describe_lcd_gauge_lamp_color() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        lcd_gauge_lamp_color_descriptor(), PropertyOperations{true, true, false, false});
    return descriptor;
}

} // namespace

const std::array<PropertyEntry, LcdGauge::lcd_gauge_property_count>& LcdGauge::lcd_gauge_property_entries() noexcept {
    static constexpr std::array<PropertyEntry, 2U> own{{
        {"backlight", &describe_lcd_gauge_backlight,
         &read_cell_entry<LcdGauge, decltype(&LcdGauge::backlight), &LcdGauge::backlight>,
         &write_cell_entry<LcdGauge, decltype(&LcdGauge::backlight), &LcdGauge::backlight>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"lamp_color", &describe_lcd_gauge_lamp_color,
         &read_cell_entry<LcdGauge, decltype(&LcdGauge::lamp_color), &LcdGauge::lamp_color>,
         &write_cell_entry<LcdGauge, decltype(&LcdGauge::lamp_color), &LcdGauge::lamp_color>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "LcdGauge's property table names a property twice");
    static const std::array<PropertyEntry, lcd_gauge_property_count> entries =
        join_property_tables(GaugeBase::gauge_base_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> LcdGauge::property_table() const noexcept {
    const std::array<PropertyEntry, lcd_gauge_property_count>& entries = lcd_gauge_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void LcdGauge::prepare_write(const decltype(lamp_color)&, stxlib::Optional<Color>&) {
    require_mutable();
}

void LcdGauge::written(const decltype(lamp_color)&) {
    invalidate(Dirty::paint);
}

// property_codemod end LcdGauge

} // namespace gui_forms

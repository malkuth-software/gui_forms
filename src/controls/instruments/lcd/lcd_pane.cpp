#include "gui_forms/controls/lcd_pane.hpp"

#include "gui_forms/surface_root/surface_root.hpp"
#include "gui_forms/text.hpp"
#include "gui_forms/theme/part_painting/part_painting.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "gui_forms/binding/property_cell_entry/property_cell_entry.hpp"
#include "lcd_backlight_property.hpp"
#include "lcd_ink_coverage.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace gui_forms {
namespace {

// A pane outside any layout: wide enough for sixteen characters of the
// default grid, one line high.
constexpr double natural_columns = 16.0;
// A Portsmouth Mono cell is this share of its font size wide.
constexpr double glyph_advance_share = 0.6;

constexpr std::array<PartField<LcdPane::Parts>, 4> lcd_pane_part_fields{{
    {.declaration = {.name = "region", .role = PartRole::region, .composed_from = {}, .states = {}},
     .member = &LcdPane::Parts::region},
    {.declaration = {.name = "backing", .role = PartRole::plot, .composed_from = {}, .states = {}},
     .member = &LcdPane::Parts::backing},
    {.declaration = {.name = "dots", .role = PartRole::trace, .composed_from = {}, .states = {}},
     .member = &LcdPane::Parts::dots},
    {.declaration = {.name = "glass", .role = PartRole::sheen, .composed_from = {}, .states = {}},
     .member = &LcdPane::Parts::glass},
}};

constexpr std::array<PartDeclaration, 4> lcd_pane_parts = part_declarations(lcd_pane_part_fields);

constexpr std::array<AnatomyState, 3> lcd_pane_states{
    AnatomyState::normal, AnatomyState::enabled, AnatomyState::disabled,
};

constexpr ControlAnatomy lcd_pane_anatomy{
    .control_id = "lcd_pane",
    .parts = lcd_pane_parts,
    .states = lcd_pane_states,
    .custom_states = {},
    .item_systems = {},
};

// The longest line of `text`, in bytes (Portsmouth Mono is monospaced; a
// multi-byte character overcounts, which only widens the natural size).
std::size_t longest_line(std::string_view text) noexcept {
    std::size_t longest = 0U;
    std::size_t start = 0U;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        const std::size_t stop = end == std::string_view::npos ? text.size() : end;
        longest = std::max(longest, stop - start);
        if (end == std::string_view::npos) break;
        start = end + 1U;
    }
    return longest;
}

std::size_t line_count(std::string_view text) noexcept {
    const std::size_t breaks = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
    return breaks + 1U;
}

} // namespace

LcdPane::LcdPane(StableId stable_id) : Control(std::move(stable_id)) {}

bool LcdPane::same_bake(const BakeKey& left, const BakeKey& right) noexcept {
    const bool same = left.extent == right.extent && left.scale == right.scale && left.text == right.text &&
                      left.icons == right.icons && left.settings.film == right.settings.film &&
                      left.settings.ink == right.settings.ink && left.settings.glass == right.settings.glass;
    return same;
}

LcdPane::Settings LcdPane::resolve_settings() const {
    Settings settings{};
    const Rect client = client_rectangle();
    const detail::LcdPartTheme film = detail::lcd_part_theme(*this, PartRole::plot, "backing", client);
    const detail::LcdPartTheme ink = detail::lcd_part_theme(*this, PartRole::trace, "dots", client);
    const detail::LcdPartTheme glass = detail::lcd_part_theme(*this, PartRole::sheen, "glass", client);
    static_cast<void>(engine_lcd::read_lcd_film_settings(film.primitive, film.parameters, settings.film));
    static_cast<void>(engine_lcd::read_lcd_ink_settings(ink.primitive, ink.parameters, settings.ink));
    static_cast<void>(engine_lcd::read_lcd_glass_settings(glass.primitive, glass.parameters, settings.glass));
    return settings;
}

bool LcdPane::reduced_motion() const noexcept {
    const bool reduced = detail::lcd_reduced_motion(*this);
    return reduced;
}

std::uint32_t LcdPane::seed() const noexcept {
    const std::uint32_t value = detail::lcd_seed(*this);
    return value;
}

engine_lcd::LcdGridShape LcdPane::grid() const {
    const Rect client = client_rectangle();
    const Settings settings = resolve_settings();
    const engine_lcd::LcdGridShape shape = engine_lcd::lcd_grid_shape(client.width, client.height, settings.ink);
    return shape;
}

double LcdPane::shown_backlight() const {
    const Settings settings = resolve_settings();
    const double shown = engine_lcd::lcd_backlight(level_, settings.film.lamp_ceiling);
    return shown;
}

bool LcdPane::animating() const noexcept {
    const bool running = lamp_timer_.started();
    return running;
}

void LcdPane::set_icon_dots(engine_lcd::DotBuffer dots) {
    require_mutable();
    if (dots == icon_dots_) return;
    icon_dots_ = std::move(dots);
    invalidate(Dirty::paint);
}

void LcdPane::note_activity() {
    if (backlight.read() != LcdBacklight::timed) return;
    restart_lamp();
}

void LcdPane::restart_lamp() {
    lamp_timer_.stop();
    lamp_since_.reset();
    const LcdBacklight mode = backlight.read();
    const bool reduced = reduced_motion();
    const double was = level_;
    level_ = lcd_lamp_level(mode, 0.0, reduced, timing_);
    const bool runs = attached_window() != nullptr && lcd_lamp_changes(mode, 0.0, reduced, timing_);
    if (runs) {
        const std::shared_ptr<LcdPane> self = std::dynamic_pointer_cast<LcdPane>(shared_from_this());
        if (self) lamp_timer_.start(*this, lamp_interval, LampTick{self});
    }
    if (level_ != was) invalidate(Dirty::paint);
}

AnimationTickResult LcdPane::advance(FrameTime now) {
    if (lamp_since_.absent()) lamp_since_.set(now);
    const FrameTime started = lamp_since_.value_or(now);
    const double seconds = std::chrono::duration<double>(now - started).count();
    const LcdBacklight mode = backlight.read();
    const bool reduced = reduced_motion();
    const double level = lcd_lamp_level(mode, seconds, reduced, timing_);
    // The frames stop once the level holds (a timed lamp gone dark, or
    // reduced motion turned on mid-blink).
    if (!lcd_lamp_changes(mode, seconds, reduced, timing_)) lamp_timer_.stop();
    if (level == level_) return AnimationTickResult::unchanged;
    level_ = level;
    invalidate(Dirty::paint);
    return AnimationTickResult::damaged;
}

AnimationTickResult LcdPane::LampTick::operator()(FrameTime now) const {
    const std::shared_ptr<LcdPane> live = pane.lock();
    if (!live) return AnimationTickResult::unchanged;
    const AnimationTickResult result = (*live).advance(now);
    return result;
}

void LcdPane::release_bake() noexcept {
    baked_ = false;
    baked_key_ = BakeKey{};
    film_planes_ = engine_lcd::LcdFilmPlanes{};
    ink_planes_ = engine_lcd::LcdInkPlanes{};
    glass_planes_ = engine_lcd::LcdGlassPlanes{};
    lit_dots_ = engine_lcd::DotBuffer{};
    composed_.reset();
    composed_backlight_ = -1.0;
}

bool LcdPane::bake(const BakeKey& key) {
    release_bake();
    try {
        const engine_lcd::LcdGridShape shape = engine_lcd::lcd_grid_shape(
            static_cast<double>(key.extent.width) / key.scale, static_cast<double>(key.extent.height) / key.scale,
            key.settings.ink);
        engine_lcd::DotBuffer dots(shape.columns, shape.rows);
        const bool drawn =
            shape.columns == 0U || shape.rows == 0U ||
            detail::lcd_text_dots(*this, key.text, key.settings.ink, shape.columns, shape.rows, dots);
        if (!drawn) return false;
        dots.merge(key.icons);
        const std::uint32_t film_seed = seed();
        engine_lcd::bake_lcd_film(key.settings.film, key.extent, key.scale, film_seed, film_planes_);
        engine_lcd::bake_lcd_dots(key.settings.ink, dots, shape.left, shape.top, key.extent, key.scale,
                                  key.settings.film.lamp_ceiling, ink_planes_);
        engine_lcd::bake_lcd_glass(key.settings.glass, key.extent, key.scale, film_seed, glass_planes_);
        lit_dots_ = std::move(dots);
    } catch (const std::bad_alloc&) {
        release_bake();
        return false;
    } catch (const std::invalid_argument&) {
        release_bake();
        return false;
    }
    baked_key_ = key;
    baked_ = true;
    return true;
}

std::shared_ptr<const PartRaster> LcdPane::compose(double backlight_level, Color lamp) const {
    const Settings& settings = baked_key_.settings;
    std::shared_ptr<PartRaster> made = PartRaster::create(baked_key_.extent, DeviceScale{baked_key_.scale});
    if (!made) return nullptr;
    const bool wrote = engine_lcd::compose_lcd_pane(film_planes_, ink_planes_, glass_planes_, settings.film,
                                                    settings.ink, lamp, backlight_level, (*made).view());
    if (!wrote) return nullptr;
    (*made).record_opacity();
    std::shared_ptr<const PartRaster> raster = std::move(made);
    return raster;
}

void LcdPane::paint_plain(Painter& painter, Rect client) {
    const AnatomyStateSet states = anatomy_states();
    PartPaint plot{.role = PartRole::plot, .bounds = client, .states = states, .family = ControlVisualRole::editor};
    plot.key.set(PartKey{"backing", {}, {}});
    paint_part(painter, *this, plot);
    const std::string& shown = text.read();
    if (shown.empty()) return;
    PartPaint label{.role = PartRole::label, .bounds = client, .states = states, .family = ControlVisualRole::editor};
    label.text = lend_paint_text(shown);
    FontSpec font{};
    font.family = portsmouth_mono_font_family;
    font.role = FontRole::monospace;
    font.size = std::max(8.0, std::min(client.height * 0.5, 16.0));
    label.font = font;
    label.alignment = PartTextAlignment::center;
    paint_part(painter, *this, label);
}

Size LcdPane::measure(Size available) {
    const Rect requested = requested_bounds();
    const Settings settings = resolve_settings();
    const engine_lcd::LcdInkSettings& ink = settings.ink;
    const std::string& shown = text.read();
    const double characters = std::max(natural_columns, static_cast<double>(longest_line(shown)));
    const double lines = static_cast<double>(line_count(shown));
    const double frame = ink.glass_margin * 2.0;
    const double natural_width =
        frame + ink.pitch * (ink.margin_x * 2.0 + std::ceil(characters * ink.font_dots * glyph_advance_share));
    const double natural_height = frame + ink.pitch * (ink.margin_y * 2.0 + lines * ink.line_dots);
    const double width = requested.width > 0.0 ? requested.width : natural_width;
    const double height = requested.height > 0.0 ? requested.height : natural_height;
    const Size measured{std::min(available.width, width), std::min(available.height, height)};
    return measured;
}

void LcdPane::on_paint(Painter& painter, Rect) {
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
    BakeKey key{};
    key.extent = detail::lcd_device_extent(Size{client.width, client.height}, scale);
    key.scale = scale;
    if (key.extent.width == 0U || key.extent.height == 0U) return;
    key.text = text.read();
    key.icons = icon_dots_;
    key.settings = settings;
    if (!baked_ || !same_bake(key, baked_key_)) {
        if (!bake(key)) {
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

// A pane takes no input: the pointer reaches whatever lies beneath it.
bool LcdPane::hit_test_local(Point) const {
    return false;
}

SemanticDescriptor LcdPane::semantic_descriptor() const {
    SemanticDescriptor descriptor;
    descriptor.role = SemanticRole::static_text;
    descriptor.name = accessible_name.read().empty() ? text.read() : accessible_name.read();
    descriptor.value = text.read();
    descriptor.description = accessible_description.read();
    descriptor.states |= SemanticState::read_only;
    descriptor.exposed = true;
    return descriptor;
}

const ControlAnatomy& LcdPane::anatomy() const noexcept {
    return lcd_pane_anatomy;
}

void LcdPane::publish_part_geometry(std::span<PartGeometry> geometry) const {
    const Rect client = client_rectangle();
    const engine_lcd::LcdGridShape shape = grid();
    const double pitch = baked_ ? baked_key_.settings.ink.pitch : engine_lcd::LcdInkSettings{}.pitch;
    Parts record;
    record.region = PartGeometry::from_bounds(client);
    record.backing = PartGeometry::from_bounds(client);
    record.dots = PartGeometry::from_bounds(Rect{client.x + shape.left, client.y + shape.top,
                                                 static_cast<double>(shape.columns) * pitch,
                                                 static_cast<double>(shape.rows) * pitch});
    record.glass = PartGeometry::from_bounds(client);
    write_parts(anatomy(), lcd_pane_part_fields, record, geometry);
}

LcdPane::Parts LcdPane::parts() const {
    const PartGeometryBuffer published = published_part_geometry();
    Parts record;
    read_parts(anatomy(), lcd_pane_part_fields, published.parts(), record);
    return record;
}

void LcdPane::on_attached_to_window() {
    Control::on_attached_to_window();
    restart_lamp();
}

void LcdPane::on_detached_from_window() noexcept {
    Control::on_detached_from_window();
    lamp_timer_.stop();
    lamp_since_.reset();
    release_bake();
}

void LcdPane::prepare_write(const decltype(text)&, std::string& incoming) {
    require_mutable();
    if (!validate_utf8(incoming).valid()) throw std::invalid_argument("LcdPane text must be valid UTF-8");
}

void LcdPane::written(const decltype(text)&) {
    invalidate(Dirty::measure | Dirty::paint | Dirty::semantics);
    publish_change(text_changed_, text.read());
    note_activity();
}

void LcdPane::prepare_write(const decltype(backlight)&, LcdBacklight& incoming) {
    require_mutable();
    if (!lcd_detail::lcd_backlight_known(incoming)) throw std::invalid_argument("LcdPane backlight is outside LcdBacklight");
}

void LcdPane::written(const decltype(backlight)&) {
    restart_lamp();
    invalidate(Dirty::paint);
}

namespace {

// The events LcdPane adds to those of Control, in declaration order.
constexpr std::array<InteractionDeclaration, 1> lcd_pane_interactions{{
    {.name = "text_changed", .payload = "std::string", .mutable_payload = false},
}};

} // namespace

void LcdPane::append_interactions(std::vector<InteractionDeclaration>& interactions) const {
    Control::append_interactions(interactions);
    interactions.insert(interactions.end(), lcd_pane_interactions.begin(), lcd_pane_interactions.end());
}

// property_codemod begin LcdPane (tools/property_families/lcd_pane.json; generated, do not edit)

namespace {

PropertyDescriptor lcd_pane_text_descriptor() {
    PropertyDescriptor descriptor;
    descriptor.name = "text";
    descriptor.kind = BindingValueKind::text;
    descriptor.category = "Behavior";
    descriptor.description = "The text the dots show.";
    descriptor.default_value = BindingValue{std::string{}};
    descriptor.invalidation_effects = Dirty::measure | Dirty::paint | Dirty::semantics;
    descriptor.assignable_member = true;
    return descriptor;
}

const PropertyDescriptor& describe_lcd_pane_text() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        lcd_pane_text_descriptor(), PropertyOperations{true, true, false, true});
    return descriptor;
}

PropertyDescriptor lcd_pane_backlight_descriptor() {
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

const PropertyDescriptor& describe_lcd_pane_backlight() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        lcd_pane_backlight_descriptor(), PropertyOperations{true, true, false, false});
    return descriptor;
}

PropertyDescriptor lcd_pane_lamp_color_descriptor() {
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

const PropertyDescriptor& describe_lcd_pane_lamp_color() {
    static const PropertyDescriptor descriptor = property_table_descriptor(
        lcd_pane_lamp_color_descriptor(), PropertyOperations{true, true, false, false});
    return descriptor;
}

} // namespace

const std::array<PropertyEntry, LcdPane::lcd_pane_property_count>& LcdPane::lcd_pane_property_entries() noexcept {
    static constexpr std::array<PropertyEntry, 3U> own{{
        {"text", &describe_lcd_pane_text,
         &read_cell_entry<LcdPane, decltype(&LcdPane::text), &LcdPane::text>,
         &write_cell_entry<LcdPane, decltype(&LcdPane::text), &LcdPane::text>,
         nullptr, nullptr, nullptr,
         &connect_event_entry<LcdPane, decltype(&LcdPane::text_changed_), &LcdPane::text_changed_>},
        {"backlight", &describe_lcd_pane_backlight,
         &read_cell_entry<LcdPane, decltype(&LcdPane::backlight), &LcdPane::backlight>,
         &write_cell_entry<LcdPane, decltype(&LcdPane::backlight), &LcdPane::backlight>,
         nullptr, nullptr, nullptr,
         nullptr},
        {"lamp_color", &describe_lcd_pane_lamp_color,
         &read_cell_entry<LcdPane, decltype(&LcdPane::lamp_color), &LcdPane::lamp_color>,
         &write_cell_entry<LcdPane, decltype(&LcdPane::lamp_color), &LcdPane::lamp_color>,
         nullptr, nullptr, nullptr,
         nullptr},
    }};
    static_assert(property_names_distinct(own), "LcdPane's property table names a property twice");
    static const std::array<PropertyEntry, lcd_pane_property_count> entries =
        join_property_tables(Control::control_property_entries(), own);
    return entries;
}

std::span<const PropertyEntry> LcdPane::property_table() const noexcept {
    const std::array<PropertyEntry, lcd_pane_property_count>& entries = lcd_pane_property_entries();
    return std::span<const PropertyEntry>(entries);
}

void LcdPane::prepare_write(const decltype(lamp_color)&, stxlib::Optional<Color>&) {
    require_mutable();
}

void LcdPane::written(const decltype(lamp_color)&) {
    invalidate(Dirty::paint);
}

// property_codemod end LcdPane

} // namespace gui_forms

#include "../../../collections/array.hpp"
#include "../../../collections/buffer.hpp"
#include "../../../collections/vector.hpp"
#include "light_map_primitive.hpp"

#include "../material/material_bake_policy.hpp"
#include "../material/material_primitive.hpp"
#include "../../../resources/theme_bakes/theme_bakes.hpp"

#include <stdexcept>
#include "gui_forms/engine/light_planes/light_planes.hpp"
#include "gui_forms/detail/process_static.hpp"
#include "gui_forms/surface_material/types/surface_material_types.hpp"
#include "gui_forms/theme/perception/perception.hpp"
#include "gui_forms/theme/types/theme_types.hpp"

#include <stxlib/math.hpp>
#include <stxlib/optional.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Identical bytes on every host: no fused multiply-add.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms::engine_primitives {
namespace {

// A thumb too (owner 2026-11-29, the scroll bar's lit inset): a scroll thumb
// is a part a lamp can sit in, as a face or an actuator is.
constexpr PartRole light_map_roles[] = {PartRole::region, PartRole::face, PartRole::well, PartRole::actuator,
                                    PartRole::thumb};

constexpr std::size_t light_map_bake = 0U;
constexpr std::size_t light_map_lamp_colour = 1U;
constexpr std::size_t light_map_lamp_power = 2U;
constexpr std::size_t light_map_press = 3U;
constexpr std::size_t light_map_room = 4U;
constexpr std::size_t light_map_over_material = 5U;
constexpr std::size_t light_map_filter_colour = 6U;
constexpr std::size_t light_map_cap = 7U;
constexpr std::size_t light_map_cap_colour = 8U;
constexpr std::size_t light_map_cap_cloud = 9U;
constexpr std::size_t light_map_cap_gloss = 10U;
constexpr std::size_t light_map_cap_lamp = 11U;
constexpr std::size_t light_map_travel = 12U;
constexpr std::size_t light_map_cap_bands = 13U;
constexpr std::size_t light_map_cap_gloss_height = 14U;
constexpr std::size_t light_map_cap_cloud_scale = 15U;
constexpr std::size_t light_map_cap_press_shade = 16U;
constexpr std::size_t light_map_inlay = 17U;
constexpr std::size_t light_map_turn = 18U;

// The caps a key's top may carry (owner 2026-11-29): none, the bake's own
// top; or candy's glass-cloud surface.
constexpr stx::Array<std::string_view, 2> light_map_cap_names{"none", "glass_cloud"};
constexpr std::size_t light_map_cap_glass_cloud = 1U;

// The shipped key bakes by stem, in the choice's order. New bakes are
// appended, so a stored choice keeps its bake.
constexpr std::array<std::string_view, 6> light_map_bake_names{"dialog_ok", "dialog_cancel", "key",
                                                               "bezel",     "candy",         "slot"};
constexpr std::size_t light_map_key = 2U;
constexpr std::size_t light_map_bezel = 3U;
constexpr std::size_t light_map_candy = 4U;
constexpr std::size_t light_map_slot = 5U;

// A 3 x 3 grid's cells, row by row from the top left.
constexpr std::size_t slice_cells = 9U;

constexpr PrimitiveParameterDeclaration light_map_parameters[] = {
    {"bake", PrimitiveParameterKind::choice, 0.0, 0.0, 0.0, {}, false, light_map_bake_names},
    {"lamp_colour", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {255, 255, 255, 255}},
    {"lamp_power", PrimitiveParameterKind::number, 0.0, 2.0, 0.0, {}},
    {"press", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
    {"room", PrimitiveParameterKind::number, 0.0, 2.0, 1.0, {}},
    // Appended, so the earlier parameters keep their positions.
    {"over_material", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
    // The body's own colour (engine_light::LightComposite::filter): the
    // room's light crosses it twice, in and out, a lamp's once. White, the
    // default, is the bake's own clear or white medium.
    {"filter_colour", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {255, 255, 255, 255}},
    // The cap (owner 2026-11-29: the candy surface "as a top. only as a top.
    // the sides, use what exists so we get the illumination"): a surface
    // laid into the bake's flat top, under the control's text, the bake's
    // chamfers and sidewalls kept with their lamp light. `glass_cloud` is a
    // glass key's two bands (the upper falling to a midline step, the lower
    // rising) in `cap_colour`, clouded through by `cap_cloud` (0 to 1) and
    // glossed over its upper half by `cap_gloss` (0 to 1); `press` sinks it
    // with the key, its bands turning over and its gloss dimming.
    // `cap_lamp` (0 to 1, 0 by default) is the share of the lamps' light
    // that shows through it, screened over it: at 0 the cap keeps its own
    // surface, the walls alone lit (owner 2026-11-29: "the *top* of the
    // buttons comes from the OTHER type"). Only a bake with a declared top
    // (key, candy) carries one.
    {"cap", PrimitiveParameterKind::choice, 0.0, 0.0, 0.0, {}, false, light_map_cap_names},
    {"cap_colour", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {255, 255, 255, 255}},
    {"cap_cloud", PrimitiveParameterKind::number, 0.0, 1.0, 1.0, {}},
    {"cap_gloss", PrimitiveParameterKind::number, 0.0, 1.0, 0.6, {}},
    {"cap_lamp", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
    // Theme settings (owner 2026-11-29: "make it a theme setting", of a
    // key's travel, "and then go make everything else a theme setting that
    // you think should be"): what the bake and the cap fixed, a theme now
    // sets.
    // `travel`: how far the key's top moves down as it is pressed, in
    // logical units, beyond the bake's own sinking: at `press` 1 the key is
    // laid `travel` lower in its box (its top edge moved down, its foot
    // kept), the rows above it left clear. 0 by default.
    {"travel", PrimitiveParameterKind::number, 0.0, 8.0, 0.0, {}},
    // `cap_bands`: the strength of the cap's glass bands (0 none, 1 as
    // measured, to 2).
    {"cap_bands", PrimitiveParameterKind::number, 0.0, 2.0, 1.0, {}},
    // `cap_gloss_height`: how far down the cap its gloss reaches, as a
    // share of the cap's height.
    {"cap_gloss_height", PrimitiveParameterKind::number, 0.0, 1.0, 0.46, {}},
    // `cap_cloud_scale`: the cloud's coarsest cell, in logical units.
    {"cap_cloud_scale", PrimitiveParameterKind::number, 4.0, 128.0, 28.0, {}},
    // `cap_press_shade`: how far a pressed cap darkens and its bands turn
    // over (0 not at all, 1 fully).
    {"cap_press_shade", PrimitiveParameterKind::number, 0.0, 1.0, 1.0, {}},
    // `inlay` (with over_material): the bake is laid over the part's face
    // by its own coverage, as an object set into it, where the default
    // screens it (light only). A recess darkens the face where its walls and
    // floor are dark, which a screen cannot; the slot is laid this way. Not
    // `inset`: a sheet's `inset` is CSS's layout shorthand, which the theme
    // language refuses (W107) before a primitive's parameters are read.
    {"inlay", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
    // `turn`: 1 lays the bake turned a quarter, its length down the part: a
    // vertical scroll thumb's slot from the one bake a horizontal one uses.
    // A turned bake carries no cap.
    {"turn", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
};

// The cost. The bake alone: two bakes (up and down), each sampled
// bilinearly (four reads of the room and of each lamp, about 60
// operations), mixed and toned (three exponentials), some 320 operations a
// device pixel; the fixed part is the drive's set-up, and the stores are
// decoded once per process, not per bake. Over its material the material
// primitive's work is added, whose own declared cost is already the load
// check's cap, so the light map declares the cap too
// (maximum_operations_per_device_pixel, 512) and is bounded, as the
// material is, by the bake budget its accepts() checks (see "Effort" in
// light_map_primitive.hpp). The outsets are the material's, for its outer
// shadows and glows.
constexpr PrimitiveDescriptor light_map_descriptor{
    "light_map",
    EngineVersion{0, 3},
    light_map_roles,
    {},
    light_map_parameters,
    PrimitiveCost{512U, 256U, 0U},
    Insets{material_outset, material_outset, material_outset, material_outset},
    0U};

// The light map's bake effort per device pixel of the box, in the bake
// policy's effort units (material_bake_policy.hpp): the composite's
// bilinear reads of the room, the lamps and the coverage, its mix and its
// tone (three exponentials and the sRGB encoding), estimated at about an
// inset shadow's weight (245), whose Gaussian integrals are of a like
// size. An estimate, not yet a measurement, as rim_relief's was: time the
// bezel's composite against a solid layer's bake, as the material's
// weights were measured, when the integrator next builds. Laying the bake over the face is charged a solid layer's
// blend per pixel of the raster (material_effort_weights.solid).
constexpr std::uint64_t light_map_effort_per_pixel = 245U;
// A cap's effort per device pixel of the box: five octaves of value noise
// read from cached lattice rows (two interpolations each), a table lookup
// and the gloss's blend, about 60 operations; estimated, as the bake's is.
// With it, the bake is composited a second time with the room off (the
// lamps' light through the cap), at the bake's own weight.
constexpr std::uint64_t light_map_cap_effort_per_pixel = 60U + 245U;

// The material primitive, whose public interface draws the face under the
// bake (over_material). One immutable instance, as the engine's backplane
// keeps its own (engine_part_table.cpp): a primitive holds no per-part
// state, so any instance draws alike.
const MaterialPrimitive face_material{};

// One shipped key, its up and down bakes decoded. A bake laid whole keeps
// its planes in `up` and `down`; a nine-slice bake keeps only its cells'
// crops (`up_cells`, `down_cells`), which together hold the same pixels.
// A bake that does not press (the bezel) has no down bake: its up bake
// serves for both.
struct DecodedKey final {
    engine_light::LightPlanes up{};
    engine_light::LightPlanes down{};
    std::array<engine_light::LightPlanes, slice_cells> up_cells{};
    std::array<engine_light::LightPlanes, slice_cells> down_cells{};
    // The bake's size and its margins in bake pixels (left, top, right,
    // bottom), for a nine-slice bake.
    std::uint32_t width{};
    std::uint32_t height{};
    std::array<std::uint32_t, 4> margins{};
    bool sliced{};
    bool presses{true};
    bool read{};
};

// The planes of `source` in the `width` x `height` pixels from (x, y), the
// rectangle inside it: each plane's rows copied, so the crop is a bake of
// its own that composite_light_planes stretches over one cell. Throws
// std::bad_alloc when its storage cannot be had.
engine_light::LightPlanes crop_planes(const engine_light::LightPlanes& source, std::uint32_t x, std::uint32_t y,
                                      std::uint32_t width, std::uint32_t height) {
    engine_light::LightPlanes crop{};
    crop.width = width;
    crop.height = height;
    crop.lamp_count = source.lamp_count;
    crop.aperture = source.aperture;
    const std::size_t pixels = static_cast<std::size_t>(width) * height;
    const std::size_t source_plane = static_cast<std::size_t>(source.width) * source.height * 3U;
    crop.room.resize(pixels * 3U);
    crop.lamps.resize(pixels * 3U * source.lamp_count);
    crop.coverage.resize(pixels);
    for (std::uint32_t row = 0U; row < height; ++row) {
        const std::size_t from = (static_cast<std::size_t>(y + row) * source.width + x);
        const std::size_t to = static_cast<std::size_t>(row) * width;
        std::copy_n(source.room.begin() + static_cast<std::ptrdiff_t>(from * 3U), width * 3U,
                    crop.room.begin() + static_cast<std::ptrdiff_t>(to * 3U));
        for (std::uint32_t lamp = 0U; lamp < source.lamp_count; ++lamp) {
            const std::size_t source_start = lamp * source_plane + from * 3U;
            const std::size_t crop_start = lamp * pixels * 3U + to * 3U;
            std::copy_n(source.lamps.begin() + static_cast<std::ptrdiff_t>(source_start), width * 3U,
                        crop.lamps.begin() + static_cast<std::ptrdiff_t>(crop_start));
        }
        std::copy_n(source.coverage.begin() + static_cast<std::ptrdiff_t>(from), width,
                    crop.coverage.begin() + static_cast<std::ptrdiff_t>(to));
    }
    return crop;
}

// A margin as whole bake pixels: `share` of `side`, at least one pixel.
std::uint32_t margin_pixels(double share, std::uint32_t side) noexcept {
    const double pixels = std::floor(share * static_cast<double>(side) + 0.5);
    const std::uint32_t whole = pixels < 1.0 ? 1U : static_cast<std::uint32_t>(pixels);
    return whole;
}

// Cuts `key`'s planes into its nine cells by `shares` (left, top, right,
// bottom; light_planes.hpp), keeping at least one bake pixel in the centre
// column and row, then releases the whole planes. False, the key left
// unread, for a bake too small to cut (under three pixels a side).
bool slice_key(DecodedKey& key, const std::array<double, 4>& shares) {
    const std::uint32_t width = key.up.width;
    const std::uint32_t height = key.up.height;
    if (width < 3U || height < 3U) {
        return false;
    }
    std::uint32_t left = margin_pixels(shares[engine_light::light_slice_left], width);
    std::uint32_t right = margin_pixels(shares[engine_light::light_slice_right], width);
    std::uint32_t top = margin_pixels(shares[engine_light::light_slice_top], height);
    std::uint32_t bottom = margin_pixels(shares[engine_light::light_slice_bottom], height);
    // Margins that would meet are shrunk alike from the far side first.
    while (left + right > width - 1U) {
        if (right >= left) {
            --right;
        } else {
            --left;
        }
    }
    while (top + bottom > height - 1U) {
        if (bottom >= top) {
            --bottom;
        } else {
            --top;
        }
    }
    const std::array<std::uint32_t, 3> column_start{0U, left, width - right};
    const std::array<std::uint32_t, 3> column_width{left, width - left - right, right};
    const std::array<std::uint32_t, 3> row_start{0U, top, height - bottom};
    const std::array<std::uint32_t, 3> row_height{top, height - top - bottom, bottom};
    for (std::size_t row = 0U; row < 3U; ++row) {
        for (std::size_t column = 0U; column < 3U; ++column) {
            const std::size_t cell = row * 3U + column;
            key.up_cells[cell] =
                crop_planes(key.up, column_start[column], row_start[row], column_width[column], row_height[row]);
            if (key.presses) {
                key.down_cells[cell] = crop_planes(key.down, column_start[column], row_start[row],
                                                   column_width[column], row_height[row]);
            }
        }
    }
    key.width = width;
    key.height = height;
    key.margins = std::array<std::uint32_t, 4>{left, top, right, bottom};
    key.sliced = true;
    key.up = engine_light::LightPlanes{};
    key.down = engine_light::LightPlanes{};
    return true;
}

// The shipped bake chosen `index`: its stem's up bake, its down bake when
// it presses, and its nine cells when it is laid in slices.
DecodedKey decode_key(std::size_t index) noexcept {
    DecodedKey key{};
    try {
        const std::string_view stem = light_map_bake_names[index];
        key.presses = index != light_map_bezel && index != light_map_slot;
        const std::string up_name = std::string(stem) + "_up";
        const engine_light::LightPlanesDefect up =
            engine_light::read_light_plane_store(engine_light::shipped_light_plane_store(up_name), key.up);
        engine_light::LightPlanesDefect down = engine_light::LightPlanesDefect::none;
        if (key.presses) {
            const std::string down_name = std::string(stem) + "_down";
            down = engine_light::read_light_plane_store(engine_light::shipped_light_plane_store(down_name), key.down);
        }
        bool read = up == engine_light::LightPlanesDefect::none && down == engine_light::LightPlanesDefect::none;
        // The up and down bakes are cut by the same grid, so they must agree.
        if (read && key.presses &&
            (key.up.width != key.down.width || key.up.height != key.down.height ||
             key.up.lamp_count != key.down.lamp_count)) {
            read = false;
        }
        if (read && index == light_map_key) {
            read = slice_key(key, engine_light::key_bake_slices);
        }
        if (read && index == light_map_bezel) {
            read = slice_key(key, engine_light::bezel_bake_slices);
        }
        if (read && index == light_map_candy) {
            read = slice_key(key, engine_light::candy_bake_slices);
        }
        if (read && index == light_map_slot) {
            read = slice_key(key, engine_light::slot_bake_slices);
        }
        key.read = read;
    } catch (const std::bad_alloc&) {
        key = DecodedKey{};
    } catch (const std::length_error&) {
        key = DecodedKey{};
    }
    return key;
}

using DecodedKeys = std::array<DecodedKey, light_map_bake_names.size()>;

DecodedKeys decode_keys() noexcept {
    return DecodedKeys{decode_key(0U),
                       decode_key(1U),
                       decode_key(light_map_key),
                       decode_key(light_map_bezel),
                       decode_key(light_map_candy),
                       decode_key(light_map_slot)};
}

// Every shipped key, decoded on first use and kept for the process: the
// stores are static, so their planes never change. Never destroyed (rule 1:
// process termination releases none of our state).
const DecodedKeys& decoded_keys() noexcept {
    static const gui_forms::detail::ProcessStatic<const DecodedKeys> keys{&decode_keys};
    return keys.get();
}

// One axis of the part's grid: where each of its three spans starts and how
// long it is, in device pixels. The margins are the bake's `low` and `high`
// pixels at `scale`, rounded; the centre takes what is left of `length`.
// The scale fits the whole bake inside the part (fill), so the margins
// never pass the part; should rounding make them, they are shrunk to fit.
struct SliceSpans final {
    std::array<std::int64_t, 3> start{};
    std::array<std::int64_t, 3> length{};
};

SliceSpans slice_spans(std::uint32_t low, std::uint32_t high, double scale, std::int64_t length) noexcept {
    std::int64_t near = static_cast<std::int64_t>(std::floor(static_cast<double>(low) * scale + 0.5));
    std::int64_t far = static_cast<std::int64_t>(std::floor(static_cast<double>(high) * scale + 0.5));
    if (near + far > length) {
        near = std::min(near, length / 2);
        far = length - near;
    }
    SliceSpans spans{};
    spans.start = std::array<std::int64_t, 3>{0, near, length - far};
    spans.length = std::array<std::int64_t, 3>{near, length - near - far, far};
    return spans;
}

// Whether `parameters` draw the part's material under the bake.
bool over_material(const PrimitiveParameterBlock& parameters) noexcept {
    const bool over = parameters.values[light_map_over_material].number >= 0.5;
    return over;
}

// The material primitive's parameters for the face under the bake: its
// defaults, the part's family's recipe and the material's rounded
// rectangle.
const PrimitiveParameterBlock& face_parameters() noexcept {
    static const PrimitiveParameterBlock parameters = default_parameters(face_material.descriptor());
    return parameters;
}

// One device side: `logical` units at `scale`, rounded up, as the engine
// sizes a raster (theme_engine.cpp, raster_extent).
std::int64_t device_length(double logical, double scale) noexcept {
    const double pixels = std::ceil(logical * scale);
    const std::int64_t length = pixels > 0.0 ? static_cast<std::int64_t>(pixels) : 0;
    return length;
}

// The box inside a destination grown by the outsets: it starts
// material_outset x scale device pixels in, rounded to a whole pixel, so
// that the bake's pixels keep the grid they had when the light map had no
// outsets, and it is the box's own device size, clipped to the
// destination.
engine_light::LightPlaneRect box_rect(const PrimitiveTarget& target, DeviceExtent extent) noexcept {
    const double scale = target.scale.value;
    const std::int64_t inset = static_cast<std::int64_t>(std::floor(material_outset * scale + 0.5));
    const std::int64_t extent_width = static_cast<std::int64_t>(extent.width);
    const std::int64_t extent_height = static_cast<std::int64_t>(extent.height);
    const std::int64_t left = std::min(inset, extent_width);
    const std::int64_t top = std::min(inset, extent_height);
    const std::int64_t width = std::min(device_length(target.logical_size.width, scale), extent_width - left);
    const std::int64_t height = std::min(device_length(target.logical_size.height, scale), extent_height - top);
    const engine_light::LightPlaneRect box{left, top, width, height};
    return box;
}

// The raster the engine draws a target into: the box grown by the
// outsets, at the target's scale (as material_primitive.cpp's
// destination_extent).
DeviceExtent outset_extent(const PrimitiveTarget& target) noexcept {
    const double scale = target.scale.value;
    const std::int64_t width = device_length(target.logical_size.width + material_outset * 2.0, scale);
    const std::int64_t height = device_length(target.logical_size.height + material_outset * 2.0, scale);
    const DeviceExtent extent{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    return extent;
}

// The effort of a bake over `material` (with its own dither) for `target`:
// the material's as the material primitive counts it (its slice
// reference's where an axis slices, else the whole raster's), the light
// map's over the box, one blend per raster pixel laying it over, and the
// cap's over the box `with_cap`.
BakeEffort combined_effort(const SurfaceMaterial& material, const PrimitiveTarget& target, bool with_cap) noexcept {
    const DeviceExtent extent = outset_extent(target);
    const PrimitiveSlicePlan plan = material_slice_plan(material, target, extent);
    const bool sliced =
        plan.across.outcome == SliceAxisOutcome::sliced || plan.down.outcome == SliceAxisOutcome::sliced;
    PrimitiveTarget baked = target;
    if (sliced) {
        baked.logical_size = plan.reference_size;
    }
    const BakeEffort face = material_bake_effort(material, baked);
    const engine_light::LightPlaneRect box = box_rect(target, extent);
    const std::uint64_t box_pixels = static_cast<std::uint64_t>(std::max<std::int64_t>(box.width, 0)) *
                                     static_cast<std::uint64_t>(std::max<std::int64_t>(box.height, 0));
    const std::uint64_t raster_pixels =
        static_cast<std::uint64_t>(extent.width) * static_cast<std::uint64_t>(extent.height);
    const std::uint64_t light = box_pixels * light_map_effort_per_pixel +
                                raster_pixels * static_cast<std::uint64_t>(material_effort_weights.solid) +
                                (with_cap ? box_pixels * light_map_cap_effort_per_pixel : 0U);
    const BakeEffort combined{face.units + light};
    return combined;
}

// The next weaker dither (as the material primitive steps): blue noise to
// the ordered table, the ordered table to none.
MaterialDither weaker_dither(MaterialDither dither) noexcept {
    MaterialDither weaker = MaterialDither::none;
    if (dither == MaterialDither::blue_noise) {
        weaker = MaterialDither::ordered;
    }
    return weaker;
}

// One premultiplied channel of `light` screened over `under`: light only
// adds (1 − (1 − l)(1 − u)), so a dark bake pixel leaves the face exactly
// and a lit one brightens it; it never darkens a face, as a painted tint
// would.
std::uint8_t screen_channel(std::uint8_t light, std::uint8_t under) noexcept {
    const std::uint32_t product = (static_cast<std::uint32_t>(light) * under + 127U) / 255U;
    const std::uint32_t sum = static_cast<std::uint32_t>(light) + under - product;
    return static_cast<std::uint8_t>(std::min<std::uint32_t>(sum, 255U));
}

// Lays `layer` (premultiplied BGRA8, the destination's extent) over
// `destination`, screened: the bake's light added to the face.
void lay_over(const PartRasterView& layer, const PartRasterView& destination) noexcept {
    const std::size_t width = destination.extent.width;
    const std::size_t height = destination.extent.height;
    // Both views' storage and row strides, read once: the byte stores below
    // may alias the views, so read through them every lane would load them
    // again.
    const std::span<const std::uint8_t> layer_pixels = layer.pixels;
    const std::span<std::uint8_t> destination_pixels = destination.pixels;
    const std::size_t layer_row_bytes = layer.row_bytes;
    const std::size_t destination_row_bytes = destination.row_bytes;
    for (std::size_t row = 0U; row < height; ++row) {
        const std::size_t layer_row = row * layer_row_bytes;
        const std::size_t destination_row = row * destination_row_bytes;
        for (std::size_t column = 0U; column < width; ++column) {
            const std::size_t from = layer_row + column * part_raster_bytes_per_pixel;
            const std::size_t to = destination_row + column * part_raster_bytes_per_pixel;
            for (std::size_t lane = 0U; lane < part_raster_bytes_per_pixel; ++lane) {
                destination_pixels[to + lane] = screen_channel(layer_pixels[from + lane], destination_pixels[to + lane]);
            }
        }
    }
}

// Lays `layer` (premultiplied BGRA8, the destination's extent) over
// `destination` by its own coverage (source over): the bake as an object set
// into the face (`inlay`), dark where it is dark.
void lay_inset(const PartRasterView& layer, const PartRasterView& destination) noexcept {
    const std::size_t width = destination.extent.width;
    const std::size_t height = destination.extent.height;
    // Both views' storage and row strides, read once: the byte stores below
    // may alias the views, so read through them every lane would load them
    // again.
    const std::span<const std::uint8_t> layer_pixels = layer.pixels;
    const std::span<std::uint8_t> destination_pixels = destination.pixels;
    const std::size_t layer_row_bytes = layer.row_bytes;
    const std::size_t destination_row_bytes = destination.row_bytes;
    for (std::size_t row = 0U; row < height; ++row) {
        const std::size_t layer_row = row * layer_row_bytes;
        const std::size_t destination_row = row * destination_row_bytes;
        for (std::size_t column = 0U; column < width; ++column) {
            const std::size_t from = layer_row + column * part_raster_bytes_per_pixel;
            const std::size_t to = destination_row + column * part_raster_bytes_per_pixel;
            const std::uint32_t keep = 255U - layer_pixels[from + 3U];
            for (std::size_t lane = 0U; lane < part_raster_bytes_per_pixel; ++lane) {
                const std::uint32_t under = (static_cast<std::uint32_t>(destination_pixels[to + lane]) * keep + 127U) / 255U;
                const std::uint32_t sum = static_cast<std::uint32_t>(layer_pixels[from + lane]) + under;
                destination_pixels[to + lane] = static_cast<std::uint8_t>(std::min<std::uint32_t>(sum, 255U));
            }
        }
    }
}

// Every pixel of `destination` transparent.
void clear_raster(const PartRasterView& destination) noexcept {
    const std::size_t row_length = static_cast<std::size_t>(destination.extent.width) * part_raster_bytes_per_pixel;
    for (std::size_t row = 0U; row < destination.extent.height; ++row) {
        const std::size_t start = row * destination.row_bytes;
        std::fill_n(destination.pixels.begin() + static_cast<std::ptrdiff_t>(start), row_length, std::uint8_t{0});
    }
}

// Composites `key` with `parameters`' lamps, press and room over `box`
// in `destination`, writing every pixel of the box: stretched whole, or in
// nine slices (light_map_primitive.hpp), the largest scale at which the
// whole bake fits the box sizing its margins and each bake cell stretched
// over its box cell.
void composite_bake(const PrimitiveParameterBlock& parameters, const DecodedKey& key,
                    const engine_light::LightPlaneRect& box, const PartRasterView& destination) noexcept {
    const Color colour = parameters.values[light_map_lamp_colour].colour;
    const double alpha = static_cast<double>(colour.alpha) / 255.0;
    const engine_light::LampDrive drive{engine_light::lamp_colour_from_srgb(colour),
                                        parameters.values[light_map_lamp_power].number * alpha};
    // Every lamp of the bake at the one drive (a key's lamps light together).
    stx::Array<engine_light::LampDrive, engine_light::maximum_light_plane_lamps> drives{};
    drives.fill(drive);
    engine_light::LightComposite settings{};
    settings.room = parameters.values[light_map_room].number;
    settings.filter = engine_light::lamp_colour_from_srgb(parameters.values[light_map_filter_colour].colour);
    // A bake that does not press is mixed with itself: the press is 0.
    settings.press_mix = key.presses ? parameters.values[light_map_press].number : 0.0;
    if (!key.sliced) {
        const std::size_t lamps = key.up.lamp_count;
        const engine_light::LightPlanes& down = key.presses ? key.down : key.up;
        static_cast<void>(engine_light::composite_light_planes(key.up, down, std::span(drives).first(lamps), settings,
                                                               box, destination));
        return;
    }
    const double across = static_cast<double>(box.width) / static_cast<double>(key.width);
    const double down_scale = static_cast<double>(box.height) / static_cast<double>(key.height);
    const double scale = std::min(across, down_scale);
    const SliceSpans columns = slice_spans(key.margins[engine_light::light_slice_left],
                                           key.margins[engine_light::light_slice_right], scale, box.width);
    const SliceSpans rows = slice_spans(key.margins[engine_light::light_slice_top],
                                        key.margins[engine_light::light_slice_bottom], scale, box.height);
    const std::size_t lamps = key.up_cells[0].lamp_count;
    for (std::size_t row = 0U; row < 3U; ++row) {
        for (std::size_t column = 0U; column < 3U; ++column) {
            const engine_light::LightPlaneRect cell_rect{box.x + columns.start[column], box.y + rows.start[row],
                                                         columns.length[column], rows.length[row]};
            if (cell_rect.width <= 0 || cell_rect.height <= 0) {
                continue;
            }
            const std::size_t cell = row * 3U + column;
            const engine_light::LightPlanes& up = key.up_cells[cell];
            const engine_light::LightPlanes& down = key.presses ? key.down_cells[cell] : up;
            static_cast<void>(engine_light::composite_light_planes(up, down, std::span(drives).first(lamps), settings,
                                                                   cell_rect, destination));
        }
    }
}


// Whether `parameters` lay the bake turned a quarter.
bool turned(const PrimitiveParameterBlock& parameters) noexcept {
    const bool turn = parameters.values[light_map_turn].number >= 0.5;
    return turn;
}

// composite_bake, or the same turned a quarter (`turn`): the bake composited
// into a raster of the box's sides exchanged and copied across with its rows
// as columns, so its length runs down the box. The bakes laid turned are
// symmetric, so which way it is turned does not show. Without the turned
// raster's storage the bake is laid unturned.
void draw_bake(const PrimitiveParameterBlock& parameters, const DecodedKey& key,
               const engine_light::LightPlaneRect& box, const PartRasterView& destination) noexcept {
    if (!turned(parameters)) {
        composite_bake(parameters, key, box, destination);
        return;
    }
    try {
        const std::uint32_t turned_width = static_cast<std::uint32_t>(box.height);
        const std::uint32_t turned_height = static_cast<std::uint32_t>(box.width);
        const std::size_t row_bytes = static_cast<std::size_t>(turned_width) * part_raster_bytes_per_pixel;
        stx::Buffer<std::uint8_t> turned_pixels = stx::Buffer<std::uint8_t>::rectangle(turned_height, row_bytes);
        const stx::Buffer<std::uint8_t>::Write turned_pixels_loan = turned_pixels.mutable_view();
        const PartRasterView view{turned_pixels_loan.unchecked_span(), DeviceExtent{turned_width, turned_height},
                                  row_bytes};
        const engine_light::LightPlaneRect turned_box{0, 0, box.height, box.width};
        composite_bake(parameters, key, turned_box, view);
        // Both storages and the destination's row stride, read once: the
        // byte stores below may alias the view and the vector, so read
        // through them every lane would load them again.
        const std::uint8_t* const turned_bytes = view.pixels.data();
        const std::span<std::uint8_t> destination_pixels = destination.pixels;
        const std::size_t destination_row_bytes = destination.row_bytes;
        // The box's place, read once for the same reason.
        const std::int64_t box_x = box.x;
        const std::int64_t box_y = box.y;
        const std::int64_t box_width = box.width;
        const std::int64_t box_height = box.height;
        for (std::int64_t row = 0; row < box_height; ++row) {
            const std::size_t to_row = static_cast<std::size_t>(box_y + row) * destination_row_bytes;
            for (std::int64_t column = 0; column < box_width; ++column) {
                // The turned raster's column is this row; its row, this column.
                const std::size_t from = static_cast<std::size_t>(column) * row_bytes +
                                         static_cast<std::size_t>(row) * part_raster_bytes_per_pixel;
                const std::size_t to = to_row + static_cast<std::size_t>(box_x + column) * part_raster_bytes_per_pixel;
                for (std::size_t lane = 0U; lane < part_raster_bytes_per_pixel; ++lane) {
                    destination_pixels[to + lane] = turned_bytes[from + lane];
                }
            }
        }
    } catch (const std::exception&) {
        composite_bake(parameters, key, box, destination);
    }
}

// -- the cap ---------------------------------------------------------------------------------

// Whether `parameters` lay a cap into a bake that has a top for one.
bool capped(const PrimitiveParameterBlock& parameters) noexcept {
    const std::size_t cap = static_cast<std::size_t>(parameters.values[light_map_cap].number);
    const std::size_t bake = static_cast<std::size_t>(parameters.values[light_map_bake].number);
    const bool laid = cap == light_map_cap_glass_cloud && (bake == light_map_candy || bake == light_map_key) &&
                      parameters.values[light_map_turn].number < 0.5;
    return laid;
}

// A bake's declared top (light_planes.hpp): its edges up and pressed, and its
// corner radius, as shares of the bake.
struct KeyTop final {
    const std::array<double, 4>* up{};
    const std::array<double, 4>* down{};
    double radius{};
};

KeyTop key_top(std::size_t bake) noexcept {
    if (bake == light_map_key) {
        return KeyTop{&engine_light::key_top_up, &engine_light::key_top_down, engine_light::key_top_radius};
    }
    return KeyTop{&engine_light::candy_top_up, &engine_light::candy_top_down, engine_light::candy_top_radius};
}

// lowbias32 (C. Wellons): a 32-bit integer hash, as the procedural fills'.
std::uint32_t cap_hash(std::uint32_t value) noexcept {
    value ^= value >> 16U;
    value *= 0x7feb352dU;
    value ^= value >> 15U;
    value *= 0x846ca68bU;
    value ^= value >> 16U;
    return value;
}

// The lattice value at (across, down) under `key`, in [-1, 1].
double cap_lattice(std::uint32_t key, std::int64_t across, std::int64_t down) noexcept {
    const std::uint32_t x = static_cast<std::uint32_t>(across) * 0x9e3779b1U;
    const std::uint32_t y = static_cast<std::uint32_t>(down) * 0x85ebca77U;
    const std::uint32_t h = cap_hash(key ^ x ^ cap_hash(y));
    return static_cast<double>(h) / 2147483647.5 - 1.0;
}

// 3f^2 - 2f^3.
double cap_smooth(double fraction) noexcept {
    return fraction * fraction * (3.0 - 2.0 * fraction);
}

// The glass bands' lightness offset at `v` down the cap (0 top, 1 bottom),
// as wash2's accent button measured: the upper band falling gently to the
// midline, a step down, the lower band rising to the edge; pressed, turned
// over and a little darker. `press` mixes them.
double cap_band(double v, double press, double strength) noexcept {
    const double up = strength * (v < 0.5 ? 0.060 - 0.080 * v : -0.030 + 0.170 * (v - 0.5));
    const double down = -up * 0.8 - 0.05;
    return up + (down - up) * press;
}

// A rounded rectangle's coverage of the pixel centred at (x, y): its signed
// distance turned to a one-pixel ramp.
double rounded_coverage(double x, double y, double left, double top, double right, double bottom,
                        double radius) noexcept {
    const double half_x = 0.5 * (right - left);
    const double half_y = 0.5 * (bottom - top);
    const double r = std::max(0.0, std::min({radius, half_x, half_y}));
    const double qx = std::abs(x - 0.5 * (left + right)) - (half_x - r);
    const double qy = std::abs(y - 0.5 * (top + bottom)) - (half_y - r);
    const double outside = stxlib::math::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
    const double distance = outside + std::min(std::max(qx, qy), 0.0) - r;
    return std::clamp(0.5 - distance, 0.0, 1.0);
}

// The cap's lightness table: `cap_colour` at each lightness offset in
// [-cap_reach, cap_reach], its chroma and hue kept.
constexpr std::size_t cap_steps = 241U;
constexpr double cap_reach = 0.30;

// One octave of the cloud: its cell in device pixels, its key and weight.
struct CapOctave final {
    double cell{};
    std::uint32_t key{};
    double weight{};
};

// Lays the glass-cloud cap into `key`'s top over `box` in `destination`
// (premultiplied BGRA8), for a nine-slice bake laid as composite_bake lays
// it. `lamp_light`, where given, is the bake's lamps' light alone (the room
// off), the destination's extent: `cap_lamp` of it shines through the cap,
// screened over it. Its storage is allocated: should that fail, the bake's
// own top stays, and the answer is false (true: laid as asked).
bool lay_cap(const PrimitiveParameterBlock& parameters, const DecodedKey& key, const engine_light::LightPlaneRect& box,
             double device_scale, const PartRasterView* lamp_light, const PartRasterView& destination) noexcept {
    if (!key.sliced) {
        return true;
    }
    const double across = static_cast<double>(box.width) / static_cast<double>(key.width);
    const double down_scale = static_cast<double>(box.height) / static_cast<double>(key.height);
    const double scale = std::min(across, down_scale);
    const SliceSpans columns = slice_spans(key.margins[engine_light::light_slice_left],
                                           key.margins[engine_light::light_slice_right], scale, box.width);
    const SliceSpans rows = slice_spans(key.margins[engine_light::light_slice_top],
                                        key.margins[engine_light::light_slice_bottom], scale, box.height);
    const double press = std::clamp(parameters.values[light_map_press].number, 0.0, 1.0);
    const KeyTop declared = key_top(static_cast<std::size_t>(parameters.values[light_map_bake].number));
    std::array<double, 4> shares{};
    for (std::size_t side = 0U; side < shares.size(); ++side) {
        shares[side] = (*declared.up)[side] + ((*declared.down)[side] - (*declared.up)[side]) * press;
    }
    // Each edge lies inside its margin cell, which is laid at its own
    // rounded length: the edge's place in the cell's bake pixels, scaled to
    // the cell's device length.
    const double width = static_cast<double>(key.width);
    const double height = static_cast<double>(key.height);
    const double left_cell = static_cast<double>(columns.length[0]) /
                             static_cast<double>(key.margins[engine_light::light_slice_left]);
    const double right_cell = static_cast<double>(columns.length[2]) /
                              static_cast<double>(key.margins[engine_light::light_slice_right]);
    const double top_cell = static_cast<double>(rows.length[0]) /
                            static_cast<double>(key.margins[engine_light::light_slice_top]);
    const double bottom_cell = static_cast<double>(rows.length[2]) /
                               static_cast<double>(key.margins[engine_light::light_slice_bottom]);
    const double left = static_cast<double>(box.x) + shares[engine_light::light_slice_left] * width * left_cell;
    const double right = static_cast<double>(box.x + box.width) -
                         shares[engine_light::light_slice_right] * width * right_cell;
    const double top = static_cast<double>(box.y) + shares[engine_light::light_slice_top] * height * top_cell;
    const double bottom = static_cast<double>(box.y + box.height) -
                          shares[engine_light::light_slice_bottom] * height * bottom_cell;
    const double radius = declared.radius * width * left_cell;
    if (!(right - left > 2.0) || !(bottom - top > 2.0)) {
        return true;
    }
    const Color colour = parameters.values[light_map_cap_colour].colour;
    const double cloud = parameters.values[light_map_cap_cloud].number;
    // The pressed look's share (cap_press_shade): the bands' turning over,
    // the darkening and the gloss's dimming all follow it.
    const double shade = press * std::clamp(parameters.values[light_map_cap_press_shade].number, 0.0, 1.0);
    const double band_strength = parameters.values[light_map_cap_bands].number;
    const double gloss_reach = std::clamp(parameters.values[light_map_cap_gloss_height].number, 0.0, 1.0);
    const double cloud_cell = std::clamp(parameters.values[light_map_cap_cloud_scale].number, 4.0, 128.0);
    const double gloss_strength = parameters.values[light_map_cap_gloss].number * (1.0 - 0.65 * shade);
    const double through = std::clamp(parameters.values[light_map_cap_lamp].number, 0.0, 1.0);
    // The gloss: the upper part of the cap (cap_gloss_height), inset, fading
    // downward.
    const double gloss_inset = 0.034 * (right - left);
    const double gloss_left = left + gloss_inset;
    const double gloss_right = right - gloss_inset;
    const double gloss_top = top + 0.057 * (bottom - top);
    const double gloss_bottom = top + std::max(0.06, gloss_reach) * (bottom - top);
    const double gloss_radius = std::max(0.0, radius - 0.4 * gloss_inset);
    const std::int64_t first_column = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(left)));
    const std::int64_t last_column = std::min<std::int64_t>(static_cast<std::int64_t>(destination.extent.width),
                                                            static_cast<std::int64_t>(std::ceil(right)));
    const std::int64_t first_row = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::floor(top)));
    const std::int64_t last_row = std::min<std::int64_t>(static_cast<std::int64_t>(destination.extent.height),
                                                         static_cast<std::int64_t>(std::ceil(bottom)));
    if (first_column >= last_column || first_row >= last_row) {
        return true;
    }
    try {
        // The lightness table.
        const OklchColour base = oklch_of(colour);
        stx::Array<Color, cap_steps> table{};
        std::size_t tone_index = 0;
        for (Color& entry : table.mutable_view()) {
            OklchColour toned = base;
            const double offset = cap_reach * (2.0 * static_cast<double>(tone_index) / static_cast<double>(cap_steps - 1U) - 1.0);
            toned.lightness = std::clamp(base.lightness + offset, 0.0, 1.0);
            entry = colour_from_oklch(toned);
            ++tone_index;
        }
        // The cloud: five octaves of value noise, cells from 28 logical
        // units halving, each weighing 0.55 of the last, keyed by the cap's
        // device size so that keys of different sizes differ.
        stx::Array<CapOctave, 5> octaves{};
        const std::uint32_t seed = cap_hash(static_cast<std::uint32_t>(box.width) * 7919U ^
                                            cap_hash(static_cast<std::uint32_t>(box.height) + 0x51ed27U));
        double weight = 1.0;
        double total = 0.0;
        std::size_t next_octaves_position = 0;
        for (CapOctave& octaves_item : octaves.mutable_view()) {
            const std::size_t octave = next_octaves_position;
            ++next_octaves_position;
            octaves_item.cell = std::max(1.0, cloud_cell * device_scale / static_cast<double>(1U << octave));
            octaves_item.key = cap_hash(seed + static_cast<std::uint32_t>(octave) * 0x632be5abU);
            octaves_item.weight = weight;
            total += weight;
            weight *= 0.55;
        }
        // At unit strength the cloud swings the lightness as the mock's did
        // (a standard deviation of about 0.035).
        const double swing = cloud * 0.1167 / total;
        const std::size_t span = static_cast<std::size_t>(last_column - first_column);
        // Per octave, each column's lattice cell and smoothed fraction.
        stx::Buffer<std::int64_t> cells = stx::Buffer<std::int64_t>::rectangle(octaves.size(), span);
        stx::Buffer<double> fractions = stx::Buffer<double>::rectangle(octaves.size(), span);
        const stx::Buffer<std::int64_t>::Write cell_values = cells.mutable_view();
        const stx::Buffer<double>::Write fraction_values = fractions.mutable_view();
        stx::Buffer<std::int64_t>::Write::Iterator cell_output = cell_values.begin();
        stx::Buffer<double>::Write::Iterator fraction_output = fraction_values.begin();
        for (CapOctave& octaves_item : octaves.mutable_view()) {
            for (std::size_t index = 0U; index < span; ++index) {
                const double position = (static_cast<double>(first_column + static_cast<std::int64_t>(index)) + 0.5 -
                                         left) / octaves_item.cell;
                const double whole = std::floor(position);
                *cell_output = static_cast<std::int64_t>(whole);
                ++cell_output;
                *fraction_output = cap_smooth(position - whole);
                ++fraction_output;
            }
        }
        stx::Vector<double> lattice_low{};
        stx::Vector<double> lattice_high{};
        stx::Buffer<double> noise(span);
        // The fixed tables' and both rasters' storage and strides, read once:
        // the double and byte stores below may alias the vectors and views,
        // so read through them every cell and pixel would load them again.
        const std::int64_t* const cell_of = cell_values.unchecked_span().data();
        const double* const fraction_of = fraction_values.unchecked_span().data();
        const stx::Buffer<double>::Write noise_loan = noise.mutable_view();
        double* const noise_at = noise_loan.unchecked_span().data();
        const Color* const shades = table.data();
        const std::span<std::uint8_t> destination_pixels = destination.pixels;
        const std::size_t destination_row_bytes = destination.row_bytes;
        std::span<const std::uint8_t> light_pixels{};
        std::size_t light_row_bytes = 0U;
        if (lamp_light != nullptr) {
            light_pixels = (*lamp_light).pixels;
            light_row_bytes = (*lamp_light).row_bytes;
        }
        for (std::int64_t row = first_row; row < last_row; ++row) {
            const double y = static_cast<double>(row) + 0.5;
            noise.zero();
            std::size_t next_octaves_position_octave = 0;
            for (CapOctave& octaves_item : octaves.mutable_view()) {
                const std::size_t octave = next_octaves_position_octave;
                ++next_octaves_position_octave;
                const double position = (y - top) / octaves_item.cell;
                const double whole = std::floor(position);
                const std::int64_t cell_row = static_cast<std::int64_t>(whole);
                const double wy = cap_smooth(position - whole);
                const std::int64_t first_cell = cell_of[octave * span];
                const std::int64_t count = cell_of[octave * span + span - 1U] - first_cell + 2;
                lattice_low.resize_or_throw(static_cast<std::size_t>(count));
                lattice_high.resize_or_throw(static_cast<std::size_t>(count));
                // Read after the resizes, which may move them.
                const stx::Vector<double>::Write lattice_low_loan = lattice_low.mutable_view();
                double* const low = lattice_low_loan.unchecked_span().data();
                const stx::Vector<double>::Write lattice_high_loan = lattice_high.mutable_view();
                double* const high = lattice_high_loan.unchecked_span().data();
                const std::uint32_t octave_key = octaves_item.key;
                const double octave_weight = octaves_item.weight;
                for (std::int64_t cell = 0; cell < count; ++cell) {
                    low[static_cast<std::size_t>(cell)] = cap_lattice(octave_key, first_cell + cell, cell_row);
                    high[static_cast<std::size_t>(cell)] = cap_lattice(octave_key, first_cell + cell, cell_row + 1);
                }
                for (std::size_t index = 0U; index < span; ++index) {
                    const std::size_t at = static_cast<std::size_t>(cell_of[octave * span + index] - first_cell);
                    const double wx = fraction_of[octave * span + index];
                    const double upper = low[at] + (low[at + 1U] - low[at]) * wx;
                    const double lower = high[at] + (high[at + 1U] - high[at]) * wx;
                    noise_at[index] += octave_weight * (upper + (lower - upper) * wy);
                }
            }
            const double v = std::clamp((y - top) / (bottom - top), 0.0, 1.0);
            const double band = cap_band(v, shade, band_strength);
            const double gloss_v = (y - gloss_top) / (gloss_bottom - gloss_top);
            const double gloss_fall = gloss_v < 0.0 || gloss_v > 1.0 ? 0.0 : std::pow(1.0 - gloss_v, 1.6);
            const std::size_t row_start = static_cast<std::size_t>(row) * destination_row_bytes;
            for (std::size_t index = 0U; index < span; ++index) {
                const std::int64_t column = first_column + static_cast<std::int64_t>(index);
                const double x = static_cast<double>(column) + 0.5;
                const double coverage = rounded_coverage(x, y, left, top, right, bottom, radius);
                if (!(coverage > 0.0)) {
                    continue;
                }
                const double offset = std::clamp(band + swing * noise_at[index], -cap_reach, cap_reach);
                const std::size_t step = static_cast<std::size_t>(
                    std::floor((offset + cap_reach) / (2.0 * cap_reach) * static_cast<double>(cap_steps - 1U) + 0.5));
                const Color stepped = shades[std::min(step, cap_steps - 1U)];
                double gloss = 0.0;
                if (gloss_fall > 0.0 && gloss_strength > 0.0 && gloss_reach > 0.0) {
                    const double inside =
                        rounded_coverage(x, y, gloss_left, gloss_top, gloss_right, gloss_bottom, gloss_radius);
                    gloss = inside * (0.10 + 0.50 * gloss_fall) * gloss_strength / 0.6;
                    gloss = std::clamp(gloss, 0.0, 1.0);
                }
                const std::array<double, 3> rgb{static_cast<double>(stepped.blue), static_cast<double>(stepped.green),
                                                static_cast<double>(stepped.red)};
                const std::size_t at = row_start + static_cast<std::size_t>(column) * part_raster_bytes_per_pixel;
                const std::size_t light_at =
                    lamp_light == nullptr
                        ? 0U
                        : static_cast<std::size_t>(row) * light_row_bytes +
                              static_cast<std::size_t>(column) * part_raster_bytes_per_pixel;
                for (std::size_t lane = 0U; lane < 3U; ++lane) {
                    double glossed = rgb[lane] + (255.0 - rgb[lane]) * gloss;
                    // The lamp's light through the cap, screened: light only adds.
                    if (lamp_light != nullptr) {
                        const double light = through * static_cast<double>(light_pixels[light_at + lane]);
                        glossed = glossed + light - glossed * light / 255.0;
                    }
                    const double under = static_cast<double>(destination_pixels[at + lane]);
                    const double mixed = under + (glossed - under) * coverage;
                    destination_pixels[at + lane] = static_cast<std::uint8_t>(std::clamp(std::floor(mixed + 0.5), 0.0, 255.0));
                }
                const double under_alpha = static_cast<double>(destination_pixels[at + 3U]);
                const double alpha = under_alpha + (255.0 - under_alpha) * coverage;
                destination_pixels[at + 3U] = static_cast<std::uint8_t>(std::clamp(std::floor(alpha + 0.5), 0.0, 255.0));
            }
        }
    } catch (const std::exception&) {
        // std::bad_alloc or std::length_error: the bake's own top.
        return false;
    }
    return true;
}

// The cap, with `cap_lamp` of the lamps' light through it: for that, the
// bake composited again with the room off into a clear layer of its own (the
// lamps' light alone), then the cap laid with it. With no light through, or
// without the layer's storage, the cap alone.
bool cap_with_lamps(const PrimitiveParameterBlock& parameters, const DecodedKey& key,
                    const engine_light::LightPlaneRect& box, double device_scale,
                    const PartRasterView& destination) noexcept {
    if (!(parameters.values[light_map_cap_lamp].number > 0.0)) {
        return lay_cap(parameters, key, box, device_scale, nullptr, destination);
    }
    try {
        const std::size_t row_bytes = static_cast<std::size_t>(destination.extent.width) * part_raster_bytes_per_pixel;
        stx::Buffer<std::uint8_t> light_pixels = stx::Buffer<std::uint8_t>::rectangle(destination.extent.height, row_bytes);
        const stx::Buffer<std::uint8_t>::Write light_pixels_loan = light_pixels.mutable_view();
        const PartRasterView light{light_pixels_loan.unchecked_span(), destination.extent, row_bytes};
        PrimitiveParameterBlock lamps_only = parameters;
        lamps_only.values[light_map_room].number = 0.0;
        composite_bake(lamps_only, key, box, light);
        return lay_cap(parameters, key, box, device_scale, &light, destination);
    } catch (const std::exception&) {
        // Without the lamps' layer: the cap alone, short of its storage.
        static_cast<void>(lay_cap(parameters, key, box, device_scale, nullptr, destination));
        return false;
    }
}

} // namespace

const PrimitiveDescriptor& LightMapPrimitive::descriptor() const noexcept {
    return light_map_descriptor;
}

stxlib::Optional<ControlVisualRole> LightMapPrimitive::theme_material(const PrimitiveParameterBlock& parameters,
                                                                   ControlVisualRole family) const noexcept {
    if (!over_material(parameters)) {
        return stxlib::Optional<ControlVisualRole>::none();
    }
    const stxlib::Optional<ControlVisualRole> role = face_material.theme_material(face_parameters(), family);
    return role;
}

bool LightMapPrimitive::accepts(const PrimitiveParameterBlock& parameters,
                                const PrimitiveTarget& target) const noexcept {
    if (!over_material(parameters)) {
        return true;
    }
    // The material's own refusals: none lent, not valid, an image not in
    // the resources, a pattern past its bound, its own effort past the
    // budget.
    if (!face_material.accepts(face_parameters(), target)) {
        return false;
    }
    // The engine lends the material at the dither affordable_dither chose,
    // so its own dither is the one counted.
    const BakeEffort effort = combined_effort(*target.material, target, capped(parameters));
    const bool within = effort <= maximum_material_bake_effort;
    return within;
}

MaterialDither LightMapPrimitive::affordable_dither(const PrimitiveParameterBlock& parameters,
                                                    const PrimitiveTarget& target) const noexcept {
    if (!over_material(parameters)) {
        return EnginePrimitive::affordable_dither(parameters, target);
    }
    if (target.material == nullptr) {
        return MaterialDither::none;
    }
    // The material primitive's choice for the face alone, then weaker while
    // the bake over it would pass the budget.
    MaterialDither dither = face_material.affordable_dither(face_parameters(), target);
    if (dither == MaterialDither::none) {
        return dither;
    }
    try {
        SurfaceMaterial dithered = *target.material;
        while (dither != MaterialDither::none) {
            dithered.dither = dither;
            const BakeEffort effort = combined_effort(dithered, target, capped(parameters));
            if (effort <= maximum_material_bake_effort) {
                return dither;
            }
            dither = weaker_dither(dither);
        }
    } catch (const std::exception&) {
        // std::bad_alloc copying the material: no dither, the cheapest.
        dither = MaterialDither::none;
    }
    return dither;
}

std::size_t LightMapPrimitive::image_variants(const PrimitiveParameterBlock& parameters,
                                              const PrimitiveTarget& target,
                                              std::span<ImageVariantRequest> requests) const noexcept {
    if (!over_material(parameters)) {
        return 0U;
    }
    const std::size_t count = face_material.image_variants(face_parameters(), target, requests);
    return count;
}

void LightMapPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&,
                               std::span<double>) const noexcept {}

FillOutcome LightMapPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                             std::span<const double>, const PartRasterView& destination) const noexcept {
    // The margin round the box is transparent unless the material draws
    // there (its outer shadows and glows).
    clear_raster(destination);
    const bool over = over_material(parameters);
    if (over) {
        // The face, as the material primitive draws it; accepts() has
        // checked that it accepts the target. Should it not paint, the
        // raster stays clear under the bake.
        PrimitivePreparation face_preparation{};
        if (face_material.prepare(face_parameters(), target, face_preparation) == PreparationOutcome::prepared) {
            static_cast<void>(face_material.rasterize(face_parameters(), target, face_preparation, destination));
        }
    }
    const std::size_t chosen = static_cast<std::size_t>(parameters.values[light_map_bake].number);
    if (chosen >= light_map_bake_names.size()) {
        return FillOutcome::drawn;
    }
    const DecodedKey& key = decoded_keys()[chosen];
    if (!key.read) {
        // A bake this program's build left out (theme_bakes.hpp): a debug
        // build fails fast naming it, a release build reports it once and
        // draws the part without its bake. Reported here, where a part
        // draws it, not as decoded_keys reads every stem at once.
        const std::string_view stem = light_map_bake_names[chosen];
        if (gui_forms::detail::theme_bake_left_out(stem)) {
            gui_forms::detail::report_left_out_theme_bake(stem);
        }
        return FillOutcome::drawn;
    }
    engine_light::LightPlaneRect box = box_rect(target, destination.extent);
    if (box.width <= 0 || box.height <= 0) {
        return FillOutcome::drawn;
    }
    // `travel`: pressed, the key's top edge moves down by it (at most a third
    // of the box), its foot kept; the rows above stay clear.
    const double pressed_by = std::clamp(parameters.values[light_map_press].number, 0.0, 1.0);
    const double travel_pixels =
        std::floor(parameters.values[light_map_travel].number * pressed_by * target.scale.value + 0.5);
    const std::int64_t sink = std::clamp<std::int64_t>(static_cast<std::int64_t>(travel_pixels), 0, box.height / 3);
    box.y += sink;
    box.height -= sink;
    if (!over) {
        draw_bake(parameters, key, box, destination);
        if (capped(parameters) && !cap_with_lamps(parameters, key, box, target.scale.value, destination)) {
            return FillOutcome::drawn_without_storage;
        }
        return FillOutcome::drawn;
    }
    // Over the material: the bake into a clear raster of its own, laid over
    // the face. Without the storage, the face alone is drawn.
    try {
        const std::size_t row_bytes = static_cast<std::size_t>(destination.extent.width) * part_raster_bytes_per_pixel;
        stx::Buffer<std::uint8_t> layer_pixels = stx::Buffer<std::uint8_t>::rectangle(destination.extent.height, row_bytes);
        const stx::Buffer<std::uint8_t>::Write layer_pixels_loan = layer_pixels.mutable_view();
        const PartRasterView layer{layer_pixels_loan.unchecked_span(), destination.extent, row_bytes};
        draw_bake(parameters, key, box, layer);
        if (parameters.values[light_map_inlay].number >= 0.5) {
            lay_inset(layer, destination);
        } else {
            lay_over(layer, destination);
        }
        if (capped(parameters) && !cap_with_lamps(parameters, key, box, target.scale.value, destination)) {
            return FillOutcome::drawn_without_storage;
        }
    } catch (const std::exception&) {
        // std::bad_alloc or std::length_error: the face alone, shown for this
        // paint and not kept (FillOutcome).
        return FillOutcome::drawn_without_storage;
    }
    return FillOutcome::drawn;
}

} // namespace gui_forms::engine_primitives

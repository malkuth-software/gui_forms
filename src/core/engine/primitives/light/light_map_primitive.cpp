#include "light_map_primitive.hpp"

#include "gui_forms/engine/light_planes/light_planes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <string_view>

// Identical bytes on every host: no fused multiply-add.
// Only in the reference arithmetic (GUI_FORMS_REFERENCE_ARITHMETIC, owner
// 2026-11-16): deployment builds leave contraction on (CMakeLists.txt,
// "Floating-point contraction").
#if defined(__clang__) && defined(GUI_FORMS_REFERENCE_ARITHMETIC)
#pragma clang fp contract(off)
#endif

namespace gui_forms::engine_primitives {
namespace {

const PartRole light_map_roles[] = {PartRole::region, PartRole::face, PartRole::well, PartRole::actuator};

constexpr std::size_t light_map_bake = 0U;
constexpr std::size_t light_map_lamp_colour = 1U;
constexpr std::size_t light_map_lamp_power = 2U;
constexpr std::size_t light_map_press = 3U;
constexpr std::size_t light_map_room = 4U;

// The shipped key bakes by stem, in the choice's order. New bakes are
// appended, so a stored choice keeps its bake.
constexpr std::array<std::string_view, 4> light_map_bake_names{"dialog_ok", "dialog_cancel", "key", "bezel"};
constexpr std::size_t light_map_key = 2U;
constexpr std::size_t light_map_bezel = 3U;

// A 3 x 3 grid's cells, row by row from the top left.
constexpr std::size_t slice_cells = 9U;

const PrimitiveParameterDeclaration light_map_parameters[] = {
    {"bake", PrimitiveParameterKind::choice, 0.0, 0.0, 0.0, {}, false, light_map_bake_names},
    {"lamp_colour", PrimitiveParameterKind::colour, 0.0, 0.0, 0.0, {255, 255, 255, 255}},
    {"lamp_power", PrimitiveParameterKind::number, 0.0, 2.0, 0.0, {}},
    {"press", PrimitiveParameterKind::number, 0.0, 1.0, 0.0, {}},
    {"room", PrimitiveParameterKind::number, 0.0, 2.0, 1.0, {}},
};

// The cost: two bakes (up and down), each sampled bilinearly (four reads of
// the room and of each lamp, about 60 operations), mixed and toned (three
// exponentials). The fixed part is the drive's set-up; the stores are
// decoded once per process, not per bake.
const PrimitiveDescriptor light_map_descriptor{
    "light_map", EngineVersion{0, 3}, light_map_roles, {}, light_map_parameters, PrimitiveCost{320U, 256U, 0U},
    Insets{}, 0U};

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
    if (width < 3U || height < 3U) return false;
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
        key.presses = index != light_map_bezel;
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
        if (read && index == light_map_key) read = slice_key(key, engine_light::key_bake_slices);
        if (read && index == light_map_bezel) read = slice_key(key, engine_light::bezel_bake_slices);
        key.read = read;
    } catch (const std::bad_alloc&) {
        key = DecodedKey{};
    }
    return key;
}

// Every shipped key, decoded on first use and kept for the process: the
// stores are static, so their planes never change.
const std::array<DecodedKey, light_map_bake_names.size()>& decoded_keys() noexcept {
    static const std::array<DecodedKey, light_map_bake_names.size()> keys{decode_key(0U), decode_key(1U),
                                                                         decode_key(light_map_key),
                                                                         decode_key(light_map_bezel)};
    return keys;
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

} // namespace

const PrimitiveDescriptor& LightMapPrimitive::descriptor() const noexcept {
    return light_map_descriptor;
}

void LightMapPrimitive::derive(const PrimitiveParameterBlock&, const PrimitiveTarget&,
                               std::span<double>) const noexcept {}

void LightMapPrimitive::fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget&,
                             std::span<const double>, const PartRasterView& destination) const noexcept {
    const std::size_t chosen = static_cast<std::size_t>(parameters.values[light_map_bake].number);
    if (chosen >= light_map_bake_names.size()) return;
    const DecodedKey& key = decoded_keys()[chosen];
    if (!key.read) return;
    if (destination.extent.width == 0U || destination.extent.height == 0U) return;
    const Color colour = parameters.values[light_map_lamp_colour].colour;
    const double alpha = static_cast<double>(colour.alpha) / 255.0;
    const engine_light::LampDrive drive{engine_light::lamp_colour_from_srgb(colour),
                                        parameters.values[light_map_lamp_power].number * alpha};
    // Every lamp of the bake at the one drive (a key's lamps light together).
    std::array<engine_light::LampDrive, engine_light::maximum_light_plane_lamps> drives{};
    drives.fill(drive);
    engine_light::LightComposite settings{};
    settings.room = parameters.values[light_map_room].number;
    // A bake that does not press is mixed with itself: the press is 0.
    settings.press_mix = key.presses ? parameters.values[light_map_press].number : 0.0;
    const std::int64_t part_width = static_cast<std::int64_t>(destination.extent.width);
    const std::int64_t part_height = static_cast<std::int64_t>(destination.extent.height);
    if (!key.sliced) {
        const std::size_t lamps = key.up.lamp_count;
        const engine_light::LightPlanes& down = key.presses ? key.down : key.up;
        const engine_light::LightPlaneRect whole{0, 0, part_width, part_height};
        static_cast<void>(engine_light::composite_light_planes(key.up, down, std::span(drives).first(lamps), settings,
                                                               whole, destination));
        return;
    }
    // Nine slices (light_map_primitive.hpp): the largest scale at which the
    // whole bake fits the part sizes its margins, and each bake cell is
    // stretched over its part cell.
    const double across = static_cast<double>(part_width) / static_cast<double>(key.width);
    const double down_scale = static_cast<double>(part_height) / static_cast<double>(key.height);
    const double scale = std::min(across, down_scale);
    const SliceSpans columns = slice_spans(key.margins[engine_light::light_slice_left],
                                           key.margins[engine_light::light_slice_right], scale, part_width);
    const SliceSpans rows = slice_spans(key.margins[engine_light::light_slice_top],
                                        key.margins[engine_light::light_slice_bottom], scale, part_height);
    const std::size_t lamps = key.up_cells[0].lamp_count;
    for (std::size_t row = 0U; row < 3U; ++row) {
        for (std::size_t column = 0U; column < 3U; ++column) {
            const engine_light::LightPlaneRect cell_rect{columns.start[column], rows.start[row], columns.length[column],
                                                         rows.length[row]};
            if (cell_rect.width <= 0 || cell_rect.height <= 0) continue;
            const std::size_t cell = row * 3U + column;
            const engine_light::LightPlanes& up = key.up_cells[cell];
            const engine_light::LightPlanes& down = key.presses ? key.down_cells[cell] : up;
            static_cast<void>(engine_light::composite_light_planes(up, down, std::span(drives).first(lamps), settings,
                                                                   cell_rect, destination));
        }
    }
}

} // namespace gui_forms::engine_primitives

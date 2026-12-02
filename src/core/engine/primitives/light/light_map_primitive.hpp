#pragma once

#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <stxlib/optional.hpp>
#include <cstddef>
#include <span>

namespace gui_forms::engine_primitives {

// The light map (owner, 2026-11-22; skeudoindustrial surfaces, phase 2): a
// part drawn from a baked light map, as any program's theme can ask for
// it (`primitive: light-map; bake: dialog-ok`). The bake is one of the
// stores the library ships (engine_light::shipped_light_plane_store): grey
// planes of the room's light, of each lamp's and of the key's coverage,
// baked without colour. The lamp's colour is set when the part is drawn,
// so one bake serves every colour, and the room's light and the lamps'
// are composited as engine_light::composite_light_planes does, toned, the
// key's coverage as alpha.
//
// How a bake is laid over the part:
// - the dialog keys are stretched over it whole: their legends are part
//   of the bake, and they are drawn at the dialog's own proportions;
// - the legend-free key and bezel are laid in nine slices, because buttons
//   vary widely in aspect and a bake stretched whole distorts its corners
//   and the width of its sides. The bake's margins
//   (engine_light::key_bake_slices, bezel_bake_slices: shares of its width
//   and height, rounded to whole bake pixels) cut it into a 3 x 3 grid.
//   The part is cut alike: its margins are the bake's at one scale on
//   both axes, the largest at which the whole bake fits the part
//   (min(part width / bake width, part height / bake height), rounded to
//   whole device pixels), so the corners keep their shape, and the centre
//   column and row take the rest. Each cell of the bake is composited over
//   its cell of the part (composite_light_planes over a crop of the planes,
//   cropped once when the bake is decoded): the corners scaled alike on
//   both axes, the top and bottom edges stretched across only, the left
//   and right edges down only, the centre both ways. A part at the bake's
//   own proportions is the bake stretched whole. The store has no slice
//   field, so the margins live in light_planes.hpp, and the baker refuses
//   to write a bake whose geometry needs wider ones.
//
// Parameters:
// - `bake`: which shipped bake, by its stem: dialog_ok (clear over a
//   frosted back) or dialog_cancel (white plastic over red lamps), each
//   shipped up and down (<stem>_up, <stem>_down), both with their legends;
//   key (the OK key's acrylic body, bezel and coil with no legend, up and
//   down: gui.material's illuminated buttons, which draw their own text);
//   bezel (edge lighting alone: clear edge-lit acrylic, brightest at the
//   rim and falling off inward, black where its light does not reach, so
//   it is laid over a face with over_material, which screens it on; shipped
//   up only, so `press` does not move it);
//   candy (candy's acrylic key: opal acrylic with a polished top, its loop
//   lamp round inside its sidewalls, seen a little from the front; up and
//   down: candy's buttons, which draw their own text);
// - `lamp_colour` (default white): the lamps' colour, as sRGB; its alpha
//   scales their power;
// - `lamp_power` (0 to 2, default 0): the lamps' power, 1 the baked unit;
// - `press` (0 to 1, default 0): how far the key is down, mixing the up
//   bake toward the down one;
// - `room` (0 to 2, default 1): the room light's gain;
// - `over_material` (0 or 1, default 0): 1 draws the part's own material
//   first, the face the material primitive would draw for the part's
//   family (its fills, gloss, shadows, glows, border and keylines), and
//   screens the bake over it: light only adds, so where the bake is dark
//   the face is unchanged and where it is lit the face brightens toward the
//   lamp's light. See "Over the material" below.
// A theme sets the lit and pressed looks per state, naming the primitive
// in each rule (a parameter cascades among the rules that select it):
//   .lit-ok::part(face) { primitive: light-map; bake: dialog-ok;
//                         lamp-colour: #6fff89; lamp-power: 1; }
//   .lit-ok.lamp-off::part(face) { primitive: light-map; lamp-power: 0; }
//   .lit-ok:active::part(face) { primitive: light-map; press: 1; }
//
// None of its parameters is animated: a change of state switches the
// look at once. A key 180 units wide composited every frame at scale 2
// would cost past the frame budget (maximum_animated_operations_per_frame),
// so the press and the strike are not transitions here; a control that
// animates its lamp (IndicatorLamp) draws its own bake.
//
// Only the whole layout (engine_light::LightShape::whole): the jewel and
// the pinpoint read 3 x 3 toned samples a pixel, past the
// 512-operations-a-pixel budget, so they stay with the controls that
// draw them (IndicatorLamp, RadioButton's lamp look).
//
// Over the material (owner, 2026-11-29: candy's keys glossy, with the
// edge light round their borders). A part draws one primitive, so the
// bezel cannot be a second layer over a material primitive's face; the
// light map draws that face itself instead. With `over_material` 1 it
// lends the material primitive's interface its own target: it names the
// part's family as its theme material (theme_material), so the engine
// lends the family's recipe material with the rules' fields in place,
// asks the material primitive for its image variants, its affordable
// dither and whether it accepts the target, and has it rasterize the
// face (MaterialPrimitive, through EnginePrimitive's public calls, with
// its default parameters: the part's family's recipe, the material's
// rounded rectangle). The bake is composited into a raster of its own and
// laid over the face. Nothing of the material kernel is repeated here.
//
// Outsets. The material draws its outer shadows and glows up to
// material_outset (8 logical units) past the box, so the light map's
// raster covers the box grown by the same outsets on every side, whatever
// `over_material` is (a descriptor's outsets are fixed). The bake is laid
// over the box alone, which starts material_outset x scale device pixels
// in (rounded to a whole pixel), at the box's own device size, so with
// `over_material` 0 the box holds the bytes it held before and the margin
// round it is transparent.
//
// Effort. With `over_material` 1 a bake does the material's work and the
// light map's, and both count against the one bake budget
// (maximum_material_bake_effort, material_bake_policy.hpp): the
// material's effort as the material primitive counts it (its slice
// reference, material_slice_plan and material_bake_effort), plus the
// light map's per device pixel of the box (light_map_effort_per_pixel),
// plus one blend per pixel of the raster for laying the bake over the
// face. A part past the budget is refused and drawn by the built-in
// recipe, and a dither gives way first, as for the material primitive
// (affordable_dither). The declared cost per device pixel is the load
// check's cap (512), as the material primitive's is: the bake budget is
// the real bound, and no light-map parameter is animated, so the frame
// budget never composites it per frame.
//
// It reads no states and no inputs. Where the shipped store cannot be
// read (memory exhausted), it draws nothing (over its material, the
// material alone).
class LightMapPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;
    // The part's family with `over_material` 1, else none.
    [[nodiscard]] stxlib::Optional<ControlVisualRole> theme_material(const PrimitiveParameterBlock& parameters,
                                                                  ControlVisualRole family) const noexcept override;
    // Over its material: the material primitive accepts the target and the
    // combined effort is within the bake budget. Otherwise always.
    [[nodiscard]] bool accepts(const PrimitiveParameterBlock& parameters,
                               const PrimitiveTarget& target) const noexcept override;
    // Over its material: the strongest dither, no stronger than the
    // material primitive's own choice, at which the combined effort fits.
    [[nodiscard]] MaterialDither affordable_dither(const PrimitiveParameterBlock& parameters,
                                                   const PrimitiveTarget& target) const noexcept override;
    // Over its material: the material primitive's variants.
    [[nodiscard]] std::size_t image_variants(const PrimitiveParameterBlock& parameters,
                                             const PrimitiveTarget& target,
                                             std::span<ImageVariantRequest> requests) const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    void fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

} // namespace gui_forms::engine_primitives

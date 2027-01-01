#pragma once

#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <span>

namespace gui_forms::engine_primitives {

// The liquid crystal film's layers as texture generators (owner,
// 2026-11-29 and 2026-11-30; gui_forms/engine/lcd_film/lcd_film.hpp states
// the stack, part_generator.hpp the capability). Their parameters are the
// LCD controls' theme settings, one record each (engine_lcd::
// LcdFilmSettings and the others, field for field, the same names and
// defaults): a theme dresses LcdPane and LcdGauge by selecting them on the
// controls' parts, as GUI.Theme does,
//   lcd-pane::part(backing) { primitive: lcd-film; lamp-colour: #6bdbd6; }
// and the controls paint each part with paint_part, passing what a theme
// cannot know as the part's generator inputs (lcd_film.hpp, "what the
// controls give the generators"): the backlight now and the film's
// ceiling, the needle's value, the lamp's colour, a seed, and the content
// (the pane's dots, the gauge's scale ink). Each writes its layer as
// premultiplied colour over what lies beneath:
// - lcd_film: the backing, lit by the lamp; opaque.
// - lcd_ink: the ghost lattice of the part's grid, the dots' (or the
//   scale's) shadow and the dots (or the ink) passing a little lamp.
// - lcd_glass: the glass, as light and shade over what lies beneath.
// - lcd_needle: the needle at its value with its shadows, over the part's
//   box as the gauge lays it out.
// None reads a state or an engine input, and none animates a parameter.
// The part table keeps each layer until a parameter, the size, the scale or
// an input changes; while the control moves the lamp, the film, the ink
// and the needle keep their planes in the part's memo, so a step of the
// lamp only combines them again. Where storage cannot be had the layer is
// drawn transparent.
class LcdFilmPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    FillOutcome fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdInkPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    FillOutcome fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdGlassPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    FillOutcome fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdNeedlePrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    FillOutcome fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

} // namespace gui_forms::engine_primitives

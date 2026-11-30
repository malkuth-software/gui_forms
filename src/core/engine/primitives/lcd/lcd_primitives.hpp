#pragma once

#include "gui_forms/engine/primitive_registry/primitive_registry.hpp"

#include <span>

namespace gui_forms::engine_primitives {

// The liquid crystal film's layers as engine primitives (owner,
// 2026-11-29; gui_forms/engine/lcd_film/lcd_film.hpp states the stack).
// Their parameters are the LCD controls' theme settings, one record each
// (engine_lcd::LcdFilmSettings and the others, field for field, the same
// names and defaults): a theme dresses LcdPane and LcdGauge by selecting
// them on the controls' parts, as gui.material does,
//   lcd-pane::part(backing) { primitive: lcd-film; lamp-colour: #6bdbd6; }
// and the controls read them back (engine_lcd::read_lcd_*_settings) to bake
// their stack, which needs the content (the dots, the needle) in the
// middle of it. Each primitive also draws its own layer on any part it is
// selected for, so a theme may use the film or the glass elsewhere:
// - lcd_film: the backing, lit by the lamp at its `lamp` level (0 to 1,
//   times the ceiling); opaque.
// - lcd_ink: the ghost lattice of an empty grid at the `lamp` level; the
//   dots themselves are content, drawn by the pane.
// - lcd_glass: the glass alone, as premultiplied light and shade over what
//   lies beneath.
// - lcd_needle: the needle at its `value` (0 to 1 of the sweep) with its
//   shadows, over the part's box as the gauge lays it out.
// None reads a state or an input, and none animates a parameter: the
// controls drive the lamp themselves (LcdBacklight) and compose their kept
// layers, so no frame bakes. Each bake allocates its planes; where storage
// cannot be had the layer is drawn transparent.
class LcdFilmPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    void fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdInkPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    void fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdGlassPrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    void fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

class LcdNeedlePrimitive final : public EnginePrimitive {
public:
    [[nodiscard]] const PrimitiveDescriptor& descriptor() const noexcept override;

private:
    void derive(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
                std::span<double> values) const noexcept override;
    void fill(const PrimitiveParameterBlock& parameters, const PrimitiveTarget& target,
              std::span<const double> prepared, const PartRasterView& destination) const noexcept override;
};

} // namespace gui_forms::engine_primitives

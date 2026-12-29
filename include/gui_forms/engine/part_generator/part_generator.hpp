#pragma once

#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/paint_types/paint_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stxlib/optional.hpp>

// Texture generators (owner, 2026-11-30: "lightweight, directly blitting
// ... its really compositionally no different than generating shadows or
// anything else, as long as it is fast and efficient"). A part's
// background, and each layer above it, may be drawn by a generator: an
// engine primitive that evaluates every device pixel of the part from its
// position, the surface's exact device scale and its parameters, straight
// into the part's raster, which the compositor then lays down as it lays
// any part and its shadows. The theme names the generator and sets its
// parameters (the `primitive:` property on the part's rule, as GUI.Theme
// does for the LCD controls); the control paints the part with paint_part
// and supplies only what a theme cannot know, in PartPaint::generator:
// - a few numbers that move (an LCD's lamp level, a needle's value);
// - a color the application chose (the lamp's), standing in for the
//   generator's own color parameter of that meaning;
// - its content (the dots a pane shows, the ink of a gauge's scale), which
//   the generator draws through.
//
// Retained (the retained-mode discipline): the window's part table caches
// a generator's raster per generator, parameters, device scale, size and
// these inputs, so it runs again only when one of them changes, never
// because a frame passed. While a control moves a number (`moving`, as a
// lamp fades), the generator may keep what it derived that does not depend
// on the moving numbers in the part's memo (PartGeneratorMemo), so each
// step only combines kept planes into the raster's own storage, allocating
// nothing; at rest it keeps nothing but the raster. A memo keeps its planes
// compact (bytes where a byte holds the value, the moving terms' small
// factors computed per step), so a moving control holds about a raster's
// bytes more, never a float plane per term.
//
// Shared (`shareable`): a control whose inputs, with the part's
// parameters, size and scale, fix the raster says so, and at rest the part
// table then keeps one raster for every part of an identical request (its
// shared bakes), as identical LCD panes or gauges share their face. A
// moving part draws into its own raster, so a step allocates nothing.
//
// No periodicity by construction: a generator's noise is a hash of the
// device pixel's position, or of the cell of a lattice set in logical
// units that the pixel covers (box filtered over the pixel), never a
// repeating tile, so no pattern repeats however large the part; and a grain
// set in logical units and evaluated at the exact device scale keeps its
// physical size on every display (engine_noise.hpp, the LCD film).
//
// Execution: the UI thread that paints.

namespace gui_forms {

// What a control's part shows, for its generator to draw through (an LCD
// pane's dots, a gauge's scale as ink coverage). Shared and immutable once
// made: a control makes a new one when what it shows changes and keeps
// passing the same one otherwise, so the part table's comparison is a
// pointer comparison in the common case. `kind` names the content's type,
// which a generator checks before reading it as its own (a content of
// another kind is ignored); same_content compares two contents of one kind
// by value.
class GUI_FORMS_API PartGeneratorContent {
public:
    virtual ~PartGeneratorContent();
    PartGeneratorContent(const PartGeneratorContent&) = delete;
    PartGeneratorContent& operator=(const PartGeneratorContent&) = delete;

    [[nodiscard]] virtual std::uint32_t kind() const noexcept = 0;
    [[nodiscard]] virtual bool same_content(const PartGeneratorContent& other) const noexcept = 0;

protected:
    PartGeneratorContent() noexcept = default;
};

// What a generator keeps between rasters of one part while a control moves
// one of its numbers (PartGeneratorInputs::moving): planes derived from
// everything but the moving numbers, with the key they were derived for.
// Each generator defines its own; the part's record owns it and drops it
// with the record. A generator recognizes its own by its `kind`.
class GUI_FORMS_API PartGeneratorMemo : public LibraryAllocated {
public:
    virtual ~PartGeneratorMemo();
    PartGeneratorMemo(const PartGeneratorMemo&) = delete;
    PartGeneratorMemo& operator=(const PartGeneratorMemo&) = delete;

    [[nodiscard]] virtual std::uint32_t kind() const noexcept = 0;
    // The bytes its planes hold now (their capacity), for instrumentation.
    [[nodiscard]] virtual std::size_t held_bytes() const noexcept = 0;

protected:
    PartGeneratorMemo() noexcept = default;
};

inline constexpr std::size_t maximum_part_generator_numbers = 4;

// A control's inputs to the generator a theme selects for one of its parts.
// Each generator documents what its numbers mean by position; a number past
// `number_count` reads as the generator's default. `moving` says the
// control is moving a number frame by frame; it changes nothing drawn and
// is not compared. `shareable` says these inputs, with the part's
// parameters, size and scale, fix the raster, so a part at rest may share
// one with every identical request (the part table's shared bakes); it is
// compared.
struct GUI_FORMS_API PartGeneratorInputs final {
    std::array<double, maximum_part_generator_numbers> numbers{};
    std::size_t number_count{};
    stxlib::Optional<Color> colour{};
    std::shared_ptr<const PartGeneratorContent> content{};
    bool moving{};
    bool shareable{};

    // The number at `index`, or `fallback` past number_count or when it is
    // not finite.
    [[nodiscard]] double number_or(std::size_t index, double fallback) const noexcept;
};

// Whether a raster drawn for `left` is a raster for `right`: the same
// numbers, color, sharing and content (the same object, or contents of
// one kind equal by value). `moving` is not compared.
[[nodiscard]] GUI_FORMS_API bool same_generator_inputs(const PartGeneratorInputs& left,
                                                       const PartGeneratorInputs& right) noexcept;

} // namespace gui_forms

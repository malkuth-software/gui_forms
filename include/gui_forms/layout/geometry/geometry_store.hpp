#pragma once
// A container's registered geometry (layout study, section 9.5): the
// declarations, and the shapes its last arrange resolved them to. Held by
// value by FlexPanel, GridPanel and BlockPanel; not an application type.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/style/layout_style.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace gui_forms {

class Control;
class Painter;

namespace detail {

// No line: a block-level item of a block container.
inline constexpr std::uint32_t geometry_no_line = 0xFFFF'FFFFU;

// One laid-out item, in the container's solver content coordinates (the
// content box's top left is the origin, before scrolling): its stable ID,
// border and margin boxes, and its line (0-based), if any. `control` is
// the item, written to by the relation facts; borrowed for the resolve.
struct GUI_FORMS_API GeometryItemView final {
    std::string_view id{};
    Rect border{};
    Rect margin{};
    std::uint32_t line{geometry_no_line};
    Control* control{};
};

// A named grid area, in the same coordinates.
struct GUI_FORMS_API GeometryAreaView final {
    std::string_view name{};
    Rect bounds{};
};

// A gap between two rows (`row`: a horizontal band) or two columns.
struct GUI_FORMS_API GeometryGutter final {
    Rect bounds{};
    bool row{};
};

// What a container's kept layout gives its geometry. Borrowed for the
// resolve.
struct GUI_FORMS_API GeometryLayoutView final {
    Size content{};
    bool right_to_left{};
    // The container's font basis, for em and rem lengths.
    FontRelativeBasis font{};
    std::span<const GeometryItemView> items{};
    // The lines (flex lines, grid rows, block line boxes), in order.
    std::span<const Rect> lines{};
    std::span<const GeometryGutter> gutters{};
    std::span<const GeometryAreaView> areas{};
};

class GUI_FORMS_API GeometryStore final {
public:
    explicit GeometryStore(GeometryPlacements admitted) noexcept : admitted_(admitted) {}
    GeometryStore(const GeometryStore&) = delete;
    GeometryStore& operator=(const GeometryStore&) = delete;
    GeometryStore(GeometryStore&&) = delete;
    GeometryStore& operator=(GeometryStore&&) = delete;
    ~GeometryStore() = default;

    // Appends an object; a refusal changes nothing (GeometryOutcome).
    [[nodiscard]] GeometryOutcome define(GeometryDeclaration declaration);
    // Removes the named object.
    [[nodiscard]] GeometryOutcome remove(std::string_view name);
    [[nodiscard]] std::span<const GeometryDeclaration> declarations() const& noexcept {
        return std::span<const GeometryDeclaration>(declarations_.data(), declarations_.size());
    }
    std::span<const GeometryDeclaration> declarations() const&& = delete;
    [[nodiscard]] bool empty() const noexcept { return declarations_.empty(); }
    [[nodiscard]] GeometryPlacements admitted() const noexcept { return admitted_; }
    // Whether the last resolve placed anything to paint.
    [[nodiscard]] bool paints() const noexcept { return painted_; }
    // The font-relative units the declarations' lengths use: what the
    // container resolves into the view's font basis before a resolve.
    [[nodiscard]] FontUnitUse font_units() const noexcept;

    // Resolves the shapes from the container's kept layout, an O(objects)
    // pass (O(objects + items) for the relation facts), unless the view and
    // the declarations are exactly those of the last resolve. Called only
    // from the container's final arrange, with or without declarations: the
    // relation facts need none. Returns whether the shapes changed, which
    // owes the container a repaint (never, for a store that held none).
    bool resolve(const GeometryLayoutView& view);
    // Forgets the shapes (the container laid out as contents, or its solve
    // refused) and the facts written on
    // `container`'s children; returns whether there were shapes.
    bool clear_shapes(Control& container);

    // Describes the objects as the container's own parts, behind its
    // children: `offset` takes solver content coordinates to the
    // container's client coordinates.
    void paint(Painter& painter, const Control& container, Point offset) const;

    [[nodiscard]] std::vector<GeometryReading> readings(Point offset) const;
    [[nodiscard]] std::uint64_t resolutions() const noexcept { return resolutions_; }
    // The name of the object at `index`, empty past the declarations.
    [[nodiscard]] std::string_view name_at(std::size_t index) const noexcept;

private:
    struct Shape final {
        bool placed{};
        Rect bounds{};
        std::uint32_t first_segment{};
        std::uint32_t segment_count{};
        Point from{};
        Point to{};
        double width{};
        double depth{};
    };

    void resolve_shape(std::size_t index, const GeometryLayoutView& view);
    // Writes each item's relation facts (GeometryFacts) from the shapes,
    // marking a child whose record changed for paint only.
    void write_facts(const GeometryLayoutView& view);
    [[nodiscard]] bool every_child_holds_facts(const GeometryLayoutView& view) const noexcept;

    GeometryPlacements admitted_{};
    std::vector<GeometryDeclaration> declarations_{};
    std::vector<Shape> shapes_{};
    std::vector<Rect> segments_{};
    // The last resolve's inputs, folded (the view and the declarations'
    // edit count), so that an identical arrange resolves nothing.
    std::uint64_t fingerprint_{};
    std::uint64_t edits_{};
    std::uint64_t resolutions_{};
    bool resolved_{};
    bool painted_{};
};

} // namespace detail

} // namespace gui_forms

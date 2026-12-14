// Registered geometry (layout study, section 9.5): the kinds, the checks
// the containers and the form model share, the resolve from a container's
// kept layout, and the description behind the container's children.

#include "gui_forms/layout/geometry/geometry.hpp"
#include "gui_forms/layout/geometry/geometry_access.hpp"
#include "gui_forms/layout/geometry/geometry_store.hpp"

#include "gui_forms/control/control/control.hpp"
#include "gui_forms/engine/part_painting/part_painting.hpp"
#include "gui_forms/theme/theme/theme.hpp"
#include "gui_forms/theme/theme_rules/theme_rules.hpp"
#include "gui_forms/types/painter/painter.hpp"

#include "../../collections/array.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms {

namespace {

constexpr stx::Array<std::string_view, geometry_kind_count> geometry_kind_names{
    {"well", "seam", "fold", "shelf", "relief"}};

// A name in a container's geometry namespace: lowercase letters, digits and
// single '-', starting with a letter and not ending in '-' (as a span's).
[[nodiscard]] bool geometry_name_valid(std::string_view name) noexcept {
    if (name.empty()) {
        return true;
    }
    if (name.front() < 'a' || name.front() > 'z' || name.back() == '-') {
        return false;
    }
    char previous = '\0';
    for (const char character : name) {
        const bool letter = character >= 'a' && character <= 'z';
        const bool digit = character >= '0' && character <= '9';
        if (!letter && !digit && character != '-') {
            return false;
        }
        if (character == '-' && previous == '-') {
            return false;
        }
        previous = character;
    }
    return true;
}

[[nodiscard]] bool references_nonempty(const std::vector<std::string>& references) noexcept {
    for (const std::string& reference : references) {
        if (reference.empty()) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool along_valid(const GeometryPoint& point) noexcept {
    return std::isfinite(point.along) && point.along >= 0.0 && point.along <= 100.0;
}

[[nodiscard]] Rect outset_rect(Rect rect, double outset) noexcept {
    const double width = std::max(0.0, rect.width + 2.0 * outset);
    const double height = std::max(0.0, rect.height + 2.0 * outset);
    const Rect result{rect.x - outset, rect.y - outset, width, height};
    return result;
}

[[nodiscard]] Rect hull(Rect left, Rect right) noexcept {
    const double x = std::min(left.x, right.x);
    const double y = std::min(left.y, right.y);
    const double right_edge = std::max(left.x + left.width, right.x + right.width);
    const double bottom = std::max(left.y + left.height, right.y + right.height);
    const Rect result{x, y, right_edge - x, bottom - y};
    return result;
}

// The part role a kind is described in.
[[nodiscard]] PartRole geometry_role(GeometryKind kind) noexcept {
    switch (kind) {
    case GeometryKind::well: return PartRole::well;
    case GeometryKind::seam: return PartRole::seam;
    case GeometryKind::fold: return PartRole::seam;
    case GeometryKind::shelf: return PartRole::face;
    case GeometryKind::relief: return PartRole::face;
    }
    return PartRole::face;
}

// FNV-1a over 64-bit words: the resolve's inputs, folded so that an
// identical arrange is told from a changed one without keeping a copy.
struct Fold final {
    std::uint64_t value{0xcbf2'9ce4'8422'2325ULL};

    void word(std::uint64_t word) noexcept {
        for (unsigned shift = 0U; shift < 64U; shift += 8U) {
            value ^= (word >> shift) & 0xFFU;
            value *= 0x0000'0100'0000'01B3ULL;
        }
    }
    void number(double number) noexcept { word(std::bit_cast<std::uint64_t>(number)); }
    void rect(Rect rect) noexcept {
        number(rect.x);
        number(rect.y);
        number(rect.width);
        number(rect.height);
    }
    void text(std::string_view text) noexcept {
        word(text.size());
        for (const char character : text) {
            value ^= static_cast<unsigned char>(character);
            value *= 0x0000'0100'0000'01B3ULL;
        }
    }
};

[[nodiscard]] std::uint64_t fold_view(const GeometryLayoutView& view, std::uint64_t edits) noexcept {
    Fold fold{};
    fold.word(edits);
    fold.number(view.content.width);
    fold.number(view.content.height);
    fold.word(view.right_to_left ? 1U : 0U);
    fold.number(view.font.em);
    fold.number(view.font.rem);
    fold.number(view.font.ch);
    fold.word(view.items.size());
    for (const detail::GeometryItemView& item : view.items) {
        fold.text(item.id);
        fold.rect(item.border);
        fold.rect(item.margin);
        fold.word(item.line);
    }
    fold.word(view.lines.size());
    for (const Rect& line : view.lines) {
        fold.rect(line);
    }
    fold.word(view.gutters.size());
    for (const detail::GeometryGutter& gutter : view.gutters) {
        fold.rect(gutter.bounds);
        fold.word(gutter.row ? 1U : 0U);
    }
    fold.word(view.areas.size());
    for (const detail::GeometryAreaView& area : view.areas) {
        fold.text(area.name);
        fold.rect(area.bounds);
    }
    return fold.value;
}

[[nodiscard]] const detail::GeometryItemView* find_item(const detail::GeometryLayoutView& view,
                                                        std::string_view id) noexcept {
    for (const detail::GeometryItemView& item : view.items) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

// The physical x of a flow-relative position `along` (0 to 1) of a span
// from `start` of `extent`.
[[nodiscard]] double inline_position(double start, double extent, double along, bool right_to_left) noexcept {
    const double result = right_to_left ? start + extent - along * extent : start + along * extent;
    return result;
}

[[nodiscard]] Point box_point(Rect box, GeometryCorner corner, double along_percent, bool right_to_left) noexcept {
    const double along = along_percent / 100.0;
    const double start_x = right_to_left ? box.x + box.width : box.x;
    const double end_x = right_to_left ? box.x : box.x + box.width;
    const double middle_y = box.y + box.height * 0.5;
    switch (corner) {
    case GeometryCorner::top_start: return Point{start_x, box.y};
    case GeometryCorner::top: return Point{inline_position(box.x, box.width, along, right_to_left), box.y};
    case GeometryCorner::top_end: return Point{end_x, box.y};
    case GeometryCorner::end: return Point{end_x, box.y + along * box.height};
    case GeometryCorner::bottom_end: return Point{end_x, box.y + box.height};
    case GeometryCorner::bottom:
        return Point{inline_position(box.x, box.width, along, right_to_left), box.y + box.height};
    case GeometryCorner::bottom_start: return Point{start_x, box.y + box.height};
    case GeometryCorner::start: return Point{start_x, box.y + along * box.height};
    case GeometryCorner::center: return Point{box.x + box.width * 0.5, middle_y};
    }
    return Point{box.x, box.y};
}

} // namespace

std::string_view geometry_kind_name(GeometryKind kind) noexcept {
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index >= geometry_kind_names.size()) {
        return std::string_view{};
    }
    // index: checked against the table's size above.
    return *(geometry_kind_names.begin() + static_cast<std::ptrdiff_t>(index));
}

std::optional<GeometryKind> geometry_kind_named(std::string_view name) noexcept {
    std::size_t index = 0U;
    for (const std::string_view kind : geometry_kind_names.view()) {
        if (kind == name) {
            return static_cast<GeometryKind>(index);
        }
        index = index + 1U;
    }
    return std::nullopt;
}

GeometryPlacements geometry_kind_placements(GeometryKind kind) noexcept {
    switch (kind) {
    case GeometryKind::well:
        return static_cast<GeometryPlacements>(geometry_placement_bit(GeometryPlacement::fill) |
                                               geometry_placement_bit(GeometryPlacement::area) |
                                               geometry_placement_bit(GeometryPlacement::around));
    case GeometryKind::seam:
        return static_cast<GeometryPlacements>(geometry_placement_bit(GeometryPlacement::between) |
                                               geometry_placement_bit(GeometryPlacement::edge) |
                                               geometry_placement_bit(GeometryPlacement::gaps));
    case GeometryKind::fold: return geometry_placement_bit(GeometryPlacement::points);
    case GeometryKind::shelf:
        return static_cast<GeometryPlacements>(geometry_placement_bit(GeometryPlacement::line) |
                                               geometry_placement_bit(GeometryPlacement::under));
    case GeometryKind::relief: return geometry_placement_bit(GeometryPlacement::control);
    }
    return 0U;
}

GeometryOutcome check_geometry_declaration(const GeometryDeclaration& declaration, GeometryPlacements admitted) {
    const GeometryPlacements bit = geometry_placement_bit(declaration.placement);
    if ((geometry_kind_placements(declaration.kind) & bit) == 0U) {
        return GeometryOutcome::placement_not_admitted;
    }
    if ((admitted & bit) == 0U) {
        return GeometryOutcome::container_refuses;
    }
    if (!geometry_name_valid(declaration.name)) {
        return GeometryOutcome::name_invalid;
    }
    for (const std::string& name : declaration.classes) {
        if (!valid_style_class_name(name)) {
            return GeometryOutcome::name_invalid;
        }
    }
    const std::size_t count = declaration.references.size();
    bool references = references_nonempty(declaration.references);
    switch (declaration.placement) {
    case GeometryPlacement::around:
    case GeometryPlacement::under: references = references && count >= 1U; break;
    case GeometryPlacement::between:
        references = references && count == 2U && declaration.references[0] != declaration.references[1];
        break;
    case GeometryPlacement::control: references = references && count == 1U; break;
    case GeometryPlacement::area: references = count == 0U && !declaration.area.empty(); break;
    case GeometryPlacement::line: references = count == 0U && declaration.line >= 1U; break;
    case GeometryPlacement::points:
        references = count == 0U && along_valid(declaration.from) && along_valid(declaration.to);
        break;
    case GeometryPlacement::fill:
    case GeometryPlacement::edge:
    case GeometryPlacement::gaps: references = count == 0U; break;
    }
    if (!references) {
        return GeometryOutcome::references_invalid;
    }
    const bool lengths = finite_length(declaration.width) && nonnegative_length(declaration.width) &&
                         finite_length(declaration.depth) && !depends_on_percent(declaration.depth) &&
                         finite_length(declaration.outset);
    if (!lengths) {
        return GeometryOutcome::length_invalid;
    }
    return GeometryOutcome::applied;
}

std::vector<GeometryReading> read_geometry(const Control& container) {
    const detail::GeometryStore* const store = detail::ControlGeometryAccess::held(container);
    if (store == nullptr) {
        return {};
    }
    std::vector<GeometryReading> readings =
        (*store).readings(detail::ControlGeometryAccess::client_offset(container));
    return readings;
}

std::optional<GeometryReading> read_geometry(const Control& container, std::string_view name) {
    std::vector<GeometryReading> readings = read_geometry(container);
    for (GeometryReading& reading : readings) {
        if (!name.empty() && reading.name == name) {
            return std::optional<GeometryReading>(std::move(reading));
        }
    }
    return std::nullopt;
}

std::uint64_t geometry_resolutions(const Control& container) noexcept {
    const detail::GeometryStore* const store = detail::ControlGeometryAccess::held(container);
    if (store == nullptr) {
        return 0U;
    }
    return (*store).resolutions();
}

namespace detail {

GeometryOutcome GeometryStore::define(GeometryDeclaration declaration) {
    const GeometryOutcome checked = check_geometry_declaration(declaration, admitted_);
    if (checked != GeometryOutcome::applied) {
        return checked;
    }
    if (!declaration.name.empty()) {
        for (const GeometryDeclaration& earlier : declarations_) {
            if (earlier.name == declaration.name) {
                return GeometryOutcome::name_repeated;
            }
        }
    }
    declarations_.push_back(std::move(declaration));
    edits_ = edits_ + 1U;
    return GeometryOutcome::applied;
}

GeometryOutcome GeometryStore::remove(std::string_view name) {
    if (name.empty()) {
        return GeometryOutcome::not_found;
    }
    for (std::vector<GeometryDeclaration>::iterator found = declarations_.begin(); found != declarations_.end();
         ++found) {
        if ((*found).name != name) {
            continue;
        }
        declarations_.erase(found);
        edits_ = edits_ + 1U;
        return GeometryOutcome::applied;
    }
    return GeometryOutcome::not_found;
}

FontUnitUse GeometryStore::font_units() const noexcept {
    FontUnitUse use{};
    for (const GeometryDeclaration& declaration : declarations_) {
        add_font_units(use, declaration.width);
        add_font_units(use, declaration.depth);
        add_font_units(use, declaration.outset);
    }
    return use;
}

std::string_view GeometryStore::name_at(std::size_t index) const noexcept {
    if (index >= declarations_.size()) {
        return std::string_view{};
    }
    return declarations_[index].name;
}

bool GeometryStore::clear_shapes() noexcept {
    const bool had = painted_;
    shapes_.clear();
    segments_.clear();
    painted_ = false;
    resolved_ = false;
    return had;
}

bool GeometryStore::resolve(const GeometryLayoutView& view) {
    const std::uint64_t fingerprint = fold_view(view, edits_);
    if (resolved_ && fingerprint == fingerprint_) {
        return false;
    }
    fingerprint_ = fingerprint;
    resolved_ = true;
    resolutions_ = resolutions_ + 1U;
    shapes_.assign(declarations_.size(), Shape{});
    segments_.clear();
    painted_ = false;
    for (std::size_t index = 0U; index < declarations_.size(); ++index) {
        resolve_shape(index, view);
        painted_ = painted_ || shapes_[index].placed;
    }
    return true;
}

void GeometryStore::resolve_shape(std::size_t index, const GeometryLayoutView& view) {
    const GeometryDeclaration& declaration = declarations_[index];
    Shape& shape = shapes_[index];
    const double basis = view.content.width;
    shape.width = std::max(0.0, resolve_length(declaration.width, basis, view.font));
    shape.depth = resolve_length(declaration.depth, 0.0, view.font);
    const double outset = resolve_length(declaration.outset, basis, view.font);
    const Rect content{0.0, 0.0, view.content.width, view.content.height};
    const double width = shape.width;
    Rect bounds{};
    bool placed = true;
    switch (declaration.placement) {
    case GeometryPlacement::fill: bounds = outset_rect(content, outset); break;
    case GeometryPlacement::area: {
        placed = false;
        for (const GeometryAreaView& area : view.areas) {
            if (area.name == declaration.area) {
                bounds = outset_rect(area.bounds, outset);
                placed = true;
            }
        }
        break;
    }
    case GeometryPlacement::around:
    case GeometryPlacement::under: {
        bool first = true;
        for (const std::string& reference : declaration.references) {
            Rect box{};
            const GeometryItemView* const item = find_item(view, reference);
            if (item != nullptr) {
                box = (*item).border;
            } else {
                // An earlier well of the container, for `around`.
                bool found = false;
                for (std::size_t earlier = 0U; earlier < index; ++earlier) {
                    const GeometryDeclaration& other = declarations_[earlier];
                    if (declaration.placement == GeometryPlacement::around && other.kind == GeometryKind::well &&
                        other.name == reference && shapes_[earlier].placed) {
                        box = shapes_[earlier].bounds;
                        found = true;
                    }
                }
                if (!found) {
                    placed = false;
                    break;
                }
            }
            bounds = first ? box : hull(bounds, box);
            first = false;
        }
        if (placed && declaration.placement == GeometryPlacement::around) {
            bounds = outset_rect(bounds, outset);
        } else if (placed) {
            // The ledge under the group's base, as wide as the group.
            bounds = Rect{bounds.x - outset, bounds.y + bounds.height, std::max(0.0, bounds.width + 2.0 * outset),
                          width};
        }
        break;
    }
    case GeometryPlacement::between: {
        const GeometryItemView* const first = find_item(view, declaration.references[0]);
        const GeometryItemView* const second = find_item(view, declaration.references[1]);
        if (first == nullptr || second == nullptr) {
            placed = false;
            break;
        }
        const Rect a = (*first).margin;
        const Rect b = (*second).margin;
        const bool across = a.x + a.width <= b.x || b.x + b.width <= a.x;
        if (across) {
            // Side by side: a vertical seam in the gap, over the extent the
            // two share (their union where they share none).
            const double low = std::min(a.x + a.width, b.x + b.width);
            const double high = std::max(a.x, b.x);
            const double gap = high - low;
            const double thickness = std::min(width, gap);
            double top = std::max(a.y, b.y);
            double bottom = std::min(a.y + a.height, b.y + b.height);
            if (bottom <= top) {
                top = std::min(a.y, b.y);
                bottom = std::max(a.y + a.height, b.y + b.height);
            }
            bounds = Rect{low + (gap - thickness) * 0.5, top, thickness, bottom - top};
        } else {
            const double low = std::min(a.y + a.height, b.y + b.height);
            const double high = std::max(a.y, b.y);
            const double gap = std::max(0.0, high - low);
            const double thickness = std::min(width, gap);
            double left = std::max(a.x, b.x);
            double right = std::min(a.x + a.width, b.x + b.width);
            if (right <= left) {
                left = std::min(a.x, b.x);
                right = std::max(a.x + a.width, b.x + b.width);
            }
            bounds = Rect{left, low + (gap - thickness) * 0.5, right - left, thickness};
        }
        break;
    }
    case GeometryPlacement::edge: {
        const double thickness = std::min(width, std::min(content.width, content.height));
        const bool left_side = (declaration.side == GeometrySide::start) != view.right_to_left;
        switch (declaration.side) {
        case GeometrySide::top: bounds = Rect{0.0, 0.0, content.width, thickness}; break;
        case GeometrySide::bottom:
            bounds = Rect{0.0, content.height - thickness, content.width, thickness};
            break;
        case GeometrySide::start:
        case GeometrySide::end:
            bounds = left_side ? Rect{0.0, 0.0, thickness, content.height}
                               : Rect{content.width - thickness, 0.0, thickness, content.height};
            break;
        }
        break;
    }
    case GeometryPlacement::gaps: {
        shape.first_segment = static_cast<std::uint32_t>(segments_.size());
        bool first = true;
        for (const GeometryGutter& gutter : view.gutters) {
            const bool wanted = declaration.gaps == GeometryGaps::both ||
                                (declaration.gaps == GeometryGaps::rows) == gutter.row;
            if (!wanted) {
                continue;
            }
            const Rect gap = gutter.bounds;
            Rect segment{};
            if (gutter.row) {
                const double thickness = std::min(width, gap.height);
                segment = Rect{gap.x, gap.y + (gap.height - thickness) * 0.5, gap.width, thickness};
            } else {
                const double thickness = std::min(width, gap.width);
                segment = Rect{gap.x + (gap.width - thickness) * 0.5, gap.y, thickness, gap.height};
            }
            if (segment.width <= 0.0 || segment.height <= 0.0) {
                continue;
            }
            segments_.push_back(segment);
            bounds = first ? segment : hull(bounds, segment);
            first = false;
        }
        shape.segment_count = static_cast<std::uint32_t>(segments_.size()) - shape.first_segment;
        placed = shape.segment_count != 0U;
        break;
    }
    case GeometryPlacement::line: {
        const std::size_t line = static_cast<std::size_t>(declaration.line) - 1U;
        if (line >= view.lines.size()) {
            placed = false;
            break;
        }
        const Rect under = view.lines[line];
        bounds = Rect{under.x - outset, under.y + under.height, std::max(0.0, under.width + 2.0 * outset), width};
        break;
    }
    case GeometryPlacement::control: {
        const GeometryItemView* const item = find_item(view, declaration.references[0]);
        if (item == nullptr) {
            placed = false;
            break;
        }
        bounds = outset_rect((*item).border, outset);
        break;
    }
    case GeometryPlacement::points: {
        std::array<Rect, 2U> ends{{content, content}};
        const std::array<const GeometryPoint*, 2U> points{{&declaration.from, &declaration.to}};
        for (std::size_t end = 0U; end < 2U; ++end) {
            const std::string& target = (*points[end]).target;
            if (target.empty()) {
                continue;
            }
            const GeometryItemView* const item = find_item(view, target);
            if (item != nullptr) {
                ends[end] = (*item).border;
                continue;
            }
            bool found = false;
            for (std::size_t earlier = 0U; earlier < index; ++earlier) {
                const GeometryDeclaration& other = declarations_[earlier];
                if (other.kind == GeometryKind::well && other.name == target && shapes_[earlier].placed) {
                    ends[end] = shapes_[earlier].bounds;
                    found = true;
                }
            }
            if (!found) {
                placed = false;
            }
        }
        if (!placed) {
            break;
        }
        shape.from = box_point(ends[0], declaration.from.corner, declaration.from.along, view.right_to_left);
        shape.to = box_point(ends[1], declaration.to.corner, declaration.to.along, view.right_to_left);
        const double half = width * 0.5;
        const double left = std::min(shape.from.x, shape.to.x) - half;
        const double top = std::min(shape.from.y, shape.to.y) - half;
        bounds = Rect{left, top, std::abs(shape.to.x - shape.from.x) + width,
                      std::abs(shape.to.y - shape.from.y) + width};
        break;
    }
    }
    shape.placed = placed;
    shape.bounds = placed ? bounds : Rect{};
    if (placed && declaration.placement != GeometryPlacement::gaps) {
        shape.first_segment = static_cast<std::uint32_t>(segments_.size());
        shape.segment_count = declaration.placement == GeometryPlacement::points ? 0U : 1U;
        if (shape.segment_count != 0U) {
            segments_.push_back(shape.bounds);
        }
    }
}

void GeometryStore::paint(Painter& painter, const Control& container, Point offset) const {
    if (!painted_) {
        return;
    }
    const Theme& theme = container.effective_theme();
    const ControlVisualContext context = container.visual_context();
    AnatomyStateSet states{};
    states.insert(AnatomyState::normal);
    states.insert(container.effectively_enabled() ? AnatomyState::enabled : AnatomyState::disabled);
    for (std::size_t index = 0U; index < declarations_.size() && index < shapes_.size(); ++index) {
        const Shape& shape = shapes_[index];
        if (!shape.placed) {
            continue;
        }
        const GeometryDeclaration& declaration = declarations_[index];
        const ThemeItem item{declaration.name, std::span<const std::string>(declaration.classes.data(),
                                                                            declaration.classes.size())};
        const ResolvedControlRecipe resolved =
            theme.resolve(container, ControlVisualRole::panel, context, states, std::string_view{},
                          geometry_kind_name(declaration.kind), item);
        // A seam or fold is a line in its ink: the theme's `color`, the
        // container's ForeColor standing over an ordinary one (as a
        // separator's ink always did).
        const bool line = declaration.kind == GeometryKind::seam || declaration.kind == GeometryKind::fold;
        Color ink = resolved.recipe().text;
        if (line && !context.high_contrast && !resolved.important_text()) {
            ink = container.ambient_fore_color().value_or(ink);
        }
        if (declaration.kind == GeometryKind::fold) {
            const Point from{shape.from.x + offset.x, shape.from.y + offset.y};
            const Point to{shape.to.x + offset.x, shape.to.y + offset.y};
            if (shape.width > 0.0) {
                painter.draw_line(from, to, ink, shape.width);
            }
            continue;
        }
        PartPaint part{};
        part.role = line ? PartRole::fill : geometry_role(declaration.kind);
        part.family = ControlVisualRole::panel;
        part.states = states;
        if (line) {
            part.content_color.set(ink);
        }
        const double seat = std::clamp(shape.depth, -maximum_seat_height, maximum_seat_height);
        const bool seated = seat != 0.0 && !context.high_contrast;
        // A depth is the form's (decision 7): drawn as the seat the theme
        // would give a part of that height, over the theme's material.
        ControlVisualRecipe seated_recipe{};
        if (seated) {
            seated_recipe = resolved.recipe();
            seat_shadows(seat, default_seat_colour, seated_recipe.material.shadows);
        }
        const ControlVisualRecipe& recipe = seated ? seated_recipe : resolved.recipe();
        const std::size_t end = static_cast<std::size_t>(shape.first_segment) + shape.segment_count;
        for (std::size_t segment = shape.first_segment; segment < end && segment < segments_.size(); ++segment) {
            const Rect bounds = segments_[segment];
            part.bounds = Rect{bounds.x + offset.x, bounds.y + offset.y, bounds.width, bounds.height};
            paint_part_from_recipe(painter, part, recipe, context);
        }
    }
}

std::vector<GeometryReading> GeometryStore::readings(Point offset) const {
    std::vector<GeometryReading> result{};
    result.reserve(declarations_.size());
    for (std::size_t index = 0U; index < declarations_.size(); ++index) {
        const GeometryDeclaration& declaration = declarations_[index];
        GeometryReading reading{};
        reading.kind = declaration.kind;
        reading.name = declaration.name;
        reading.classes = declaration.classes;
        reading.index = index;
        if (index < shapes_.size() && shapes_[index].placed) {
            const Shape& shape = shapes_[index];
            reading.placed = true;
            reading.bounds = Rect{shape.bounds.x + offset.x, shape.bounds.y + offset.y, shape.bounds.width,
                                  shape.bounds.height};
            const std::size_t end = static_cast<std::size_t>(shape.first_segment) + shape.segment_count;
            for (std::size_t segment = shape.first_segment; segment < end && segment < segments_.size();
                 ++segment) {
                const Rect bounds = segments_[segment];
                reading.segments.push_back(
                    Rect{bounds.x + offset.x, bounds.y + offset.y, bounds.width, bounds.height});
            }
            reading.from = Point{shape.from.x + offset.x, shape.from.y + offset.y};
            reading.to = Point{shape.to.x + offset.x, shape.to.y + offset.y};
            reading.width = shape.width;
            reading.depth = shape.depth;
        }
        result.push_back(std::move(reading));
    }
    return result;
}

} // namespace detail

} // namespace gui_forms

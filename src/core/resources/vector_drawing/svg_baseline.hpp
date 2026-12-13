#pragma once

#include "gui_forms/types/paint_path/paint_path.hpp"
#include "stx_svg/reader.hpp"
#include "stxlib/math.hpp"
#include "stxlib/path_data.hpp"
#include "stxlib/vector.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace gui_forms::detail {

// Flatten once per run. Arc length is monotone, so a glyph can find
// its midpoint without scanning all earlier chords or resampling curves.
class SvgBaseline final {
public:
    bool prepare(const stx_svg::TextStyle& style) noexcept {
        const stxlib::View<char> source(style.baseline.data(), style.baseline.size());
        const stxlib::path_data::Result size = stxlib::path_data::measure(source);
        if (!size.succeeded() || size.verb_count > maximum_paint_path_verbs ||
            size.point_count > maximum_paint_path_points || size.point_count == 0) { return false; }
        if (commands_.resize(size.verb_count).failed() || input_.resize(size.point_count).failed() ||
            verbs_.resize(size.verb_count).failed() || points_.resize(size.point_count).failed()) { return false; }
        const stxlib::path_data::Result parsed = stxlib::path_data::read(source, commands_.mutable_view(),
                                                                       input_.mutable_view());
        if (!parsed.succeeded()) { return false; }
        for (std::size_t i = 0; i < commands_.count(); ++i) {
            verbs_[i] = static_cast<PaintPathVerb>(commands_[i]);
        }
        // The map's single-precision terms, widened once.
        const stx_svg::Map& m = style.baseline_map;
        const double a = static_cast<double>(m.a);
        const double b = static_cast<double>(m.b);
        const double c = static_cast<double>(m.c);
        const double d = static_cast<double>(m.d);
        const double e = static_cast<double>(m.e);
        const double f = static_cast<double>(m.f);
        for (std::size_t i = 0; i < points_.count(); ++i) {
            const stxlib::path_data::Point p = input_[i];
            points_[i] = {a * p.x + c * p.y + e, b * p.x + d * p.y + f};
        }
        const PaintPathView view{{verbs_.view().data(), verbs_.count()}, {points_.view().data(), points_.count()}};
        constexpr std::size_t limit = 262144;
        std::array<FlattenedContour, 1> contour{};
        std::size_t capacity = std::min(limit, std::max<std::size_t>(64, points_.count()));
        for (;;) {
            if (flat_.resize(capacity).failed()) { return false; }
            const FlattenedPath written = flatten_paint_path(view, 0.015625, {flat_.mutable_view().data(), capacity},
                                                              contour);
            if (written.truncated) {
                if (capacity == limit) { return false; }
                capacity = std::min(limit, capacity * 2);
                continue;
            }
            if (written.point_count < 2 || written.contour_count != 1 ||
                distances_.resize(written.point_count).failed()) { return false; }
            break;
        }
        distances_[0] = 0;
        for (std::size_t i = 1; i < distances_.count(); ++i) {
            distances_[i] = distances_[i - 1] +
                stxlib::math::hypot(flat_[i].x - flat_[i - 1].x, flat_[i].y - flat_[i - 1].y);
        }
        length_ = distances_[distances_.count() - 1];
        return length_ > 0 && std::isfinite(length_);
    }

    [[nodiscard]] double length() const noexcept { return length_; }

    bool sample(double distance, Point& position, Point& tangent) const noexcept {
        if (!(distance >= 0 && distance <= length_)) { return false; }
        const double* const begin = distances_.view().data();
        const double* const end = begin + distances_.count();
        const double* const found = distance == length_ ? std::lower_bound(begin, end, distance) :
                                                           std::upper_bound(begin, end, distance);
        const std::size_t i = static_cast<std::size_t>(found - begin);
        const double extent = distances_[i] - distances_[i - 1];
        const Point from = flat_[i - 1];
        tangent = {(flat_[i].x - from.x) / extent, (flat_[i].y - from.y) / extent};
        const double step = distance - distances_[i - 1];
        position = {from.x + tangent.x * step, from.y + tangent.y * step};
        return true;
    }
private:
    stxlib::Vector<stxlib::path_data::Verb> commands_{};
    stxlib::Vector<stxlib::path_data::Point> input_{};
    stxlib::Vector<PaintPathVerb> verbs_{};
    stxlib::Vector<Point> points_{};
    stxlib::Vector<Point> flat_{};
    stxlib::Vector<double> distances_{};
    double length_{};
};

} // namespace gui_forms::detail

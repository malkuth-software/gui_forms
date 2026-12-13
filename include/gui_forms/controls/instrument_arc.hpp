#pragma once

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/plots/scale/scale.hpp"
#include "gui_forms/types/geometry/geometry.hpp"
#include <stxlib/math.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace gui_forms {

// The origin of a fill is independent of the domain minimum. Device
// coordinates here are clockwise degrees from twelve. Convert to radians
// only at a trigonometric or PartArc boundary. Direction is physical.
class GUI_FORMS_API InstrumentArc final {
public:
    // The start bearing and signed sweep of a filled interval in degrees.
    struct GUI_FORMS_API Band final {
        double start;
        double sweep;
    };

    [[nodiscard]] static std::optional<InstrumentArc> make(plots::Scale scale, double start,
                                                           double sweep, double reference) noexcept {
        if (!std::isfinite(start) || !std::isfinite(sweep) || std::abs(sweep) > 360.0 ||
            sweep == 0 || !std::isfinite(reference) || reference < scale.domain.minimum ||
            reference > scale.domain.maximum) { return std::nullopt; }
        scale.device_start = bearing(start);
        scale.device_end = scale.device_start + sweep;
        const plots::ScaleMappingResult result = plots::ScaleMapping::make(scale);
        if (result.check != plots::ScaleCheck::valid) { return std::nullopt; }
        const double origin = result.mapping.forward(reference);
        if (!std::isfinite(origin)) { return std::nullopt; }
        return InstrumentArc(result.mapping, origin, sweep);
    }

    [[nodiscard]] static double bearing(double degrees) noexcept {
        const double remainder = std::fmod(degrees, 360.0);
        return remainder < 0 ? remainder + 360.0 : remainder;
    }
    [[nodiscard]] static double shortest_turn(double from, double to) noexcept {
        const double clockwise = bearing(bearing(to) - bearing(from));
        return clockwise > 180.0 ? clockwise - 360.0 : clockwise;
    }

    [[nodiscard]] double angle(double value) const noexcept {
        const plots::PlotRange& range = mapping_.scale().domain;
        return mapping_.forward(std::clamp(value, range.minimum, range.maximum));
    }
    [[nodiscard]] Band fill(double value) const noexcept { return {origin_, angle(value) - origin_}; }

    // Input is relative to the pivot. The caller decides how wide the
    // interactive ring is. Preserve the last reading outside the sweep.
    // A full circle owns its seam at the domain minimum.
    [[nodiscard]] std::optional<double> pick(Point delta, double inner, double outer) const noexcept {
        const double r = stxlib::math::hypot(delta.x, delta.y);
        if (!(inner >= 0 && outer > inner && r > 0 && r >= inner && r <= outer)) { return std::nullopt; }
        const double degrees = stxlib::math::atan2(delta.x, -delta.y) * 57.29577951308232;
        const plots::Scale& scale = mapping_.scale();
        const double sign = sweep_ < 0 ? -1.0 : 1.0;
        double distance = bearing(sign * (degrees - scale.device_start));
        if (distance >= 360.0 - 1e-10) { distance = 0; }
        if (distance > std::abs(sweep_) + 1e-10) { return std::nullopt; }
        const double value = mapping_.inverse(scale.device_start + sign * distance);
        return std::clamp(value, scale.domain.minimum, scale.domain.maximum);
    }
private:
    InstrumentArc(plots::ScaleMapping mapping, double origin, double sweep) noexcept
        : mapping_(mapping), origin_(origin), sweep_(sweep) {}
    plots::ScaleMapping mapping_;
    double origin_;
    double sweep_;
};

} // namespace gui_forms

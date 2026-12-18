#pragma once

#include "prepared_brush.hpp"

namespace gui_forms::graphics::detail {

// The field is immutable during painting. Every address is derived from
// the absolute destination pixel centre, never from the repair origin.
class BrushRows final : public CoverageSink {
    const PreparedBrush& brush_;
    const GraphicsTarget& target_;
    const DevicePaint& paint_;
    PaintSink plain_;
    double width_{};
    double light_x_{};
    double light_y_{};
    double light_z_{};

    [[nodiscard]] static std::size_t wrapped(double value, std::size_t extent) noexcept {
        if (!std::isfinite(value)) {
            return 0U;
        }
        const double range = static_cast<double>(extent);
        double offset = std::fmod(std::floor(value), range);
        if (offset < 0.0) {
            offset += range;
        }
        return static_cast<std::size_t>(offset);
    }

    [[nodiscard]] static std::uint32_t scaled(std::uint32_t value, std::uint32_t weight) noexcept {
        return (value * weight + 127U) / 255U;
    }

    static void deposit(std::byte* pixel, PremultipliedPixel color, std::uint32_t weight) noexcept {
        const std::uint32_t keep = 255U - scaled(color[3], weight);
        for (std::size_t channel = 0U; channel < 4U; ++channel) {
            const std::uint32_t old = std::to_integer<std::uint32_t>(pixel[channel]);
            const std::uint32_t result = scaled(color[channel], weight) + scaled(old, keep);
            pixel[channel] = static_cast<std::byte>(result);
        }
    }

    void light(PremultipliedPixel& color, const EdgeSample& at) const noexcept {
        const double x = -brush_.settings.edge.height * static_cast<double>(at.slope_x);
        const double y = -brush_.settings.edge.height * static_cast<double>(at.slope_y);
        const double diffuse = (x * light_x_ + y * light_y_ + light_z_) / std::sqrt(1.0 + x * x + y * y);
        const double change = (diffuse - light_z_) * 0.55 * static_cast<double>(color[3]);
        for (std::size_t channel = 0U; channel < 3U; ++channel) {
            const double level = static_cast<double>(color[channel]) + change + 0.5;
            color[channel] = static_cast<std::uint8_t>(std::clamp(level, 0.0, static_cast<double>(color[3])));
        }
    }

    // Identity-oriented repeat: one modulus at the span boundary. Split
    // at period ends. The inner loop walks the source and destination in
    // the same order even for negative brush origins.
    void repeat_row(std::byte* row, std::span<const float> coverage, Point first) const noexcept {
        const BrushSettings& settings = brush_.settings;
        const InkCell& cell = *settings.cell;
        const std::size_t y = wrapped(first.y, cell.height);
        std::size_t x = wrapped(first.x, cell.width);
        std::size_t written = 0U;
        while (written < coverage.size()) {
            const std::size_t count = std::min(coverage.size() - written, cell.width - x);
            // index: y < cell.height and x < cell.width (wrapped), samples holds width * height, count <= width - x.
            const InkSample* const samples = cell.samples.begin() + y * cell.width + x;
            for (std::size_t i = 0U; i < count; ++i) {
                const InkSample ink = samples[i];
                // index: written + i < written + count <= coverage.size().
                const std::uint32_t weight = static_cast<std::uint32_t>(coverage[written + i] * 255.0F + 0.5F);
                deposit(row + (written + i) * 4U, settings.colors[ink.index], scaled(weight, ink.coverage));
            }
            written += count;
            x = 0U;
        }
    }

public:
    BrushRows(const PreparedBrush& brush, const DevicePaint& paint, const GraphicsTarget& target, double width) noexcept
        : brush_(brush), target_(target), paint_(paint), plain_(paint, target), width_(width) {
        const Point light = brush.settings.edge.light;
        const double inverse = 1.0 / std::sqrt(1.0 + light.x * light.x + light.y * light.y);
        light_x_ = light.x * inverse;
        light_y_ = light.y * inverse;
        light_z_ = inverse;
    }

    void row(std::int32_t y, std::int32_t x, std::span<const float> coverage) noexcept override {
        const BrushSettings& settings = brush_.settings;
        const double centre_y = static_cast<double>(y) + 0.5;
        // index: y is a row of the band the raster covers, inside the clip box, which lies inside the target.
        std::byte* const pixel_row = target_.pixels.data() + static_cast<std::size_t>(y) * target_.row_bytes;
        std::byte* const line = pixel_row + static_cast<std::size_t>(x) * 4U;
        const GraphicsTransform& coordinates = brush_.coordinates;
        if (!brush_.have_strip && settings.cell && settings.color_count != 0U && coordinates.xx == 1.0 &&
            coordinates.xy == 0.0 && coordinates.yx == 0.0 && coordinates.yy == 1.0) {
            repeat_row(line, coverage, coordinates.apply({static_cast<double>(x) + 0.5, centre_y}));
            return;
        }
        for (std::size_t i = 0U; i < coverage.size(); ++i) {
            const std::int32_t column = x + static_cast<std::int32_t>(i);
            const Point position{static_cast<double>(column) + 0.5, centre_y};
            const EdgeSample* const edge = brush_.have_strip ? brush_.strip.find(column, y) : nullptr;
            const bool follows = settings.placement.space == BrushSpace::stroke;
            if (follows && edge == nullptr) {
                continue;
            }
            const Point sample_at =
                follows ? Point{static_cast<double>((*edge).along), static_cast<double>((*edge).across)} : position;
            PremultipliedPixel color =
                paint_.kind == GraphicsPaintKind::solid ? paint_.solid : plain_.colour_at(sample_at.x, sample_at.y);
            std::uint32_t weight = static_cast<std::uint32_t>(coverage[i] * 255.0F + 0.5F);
            if (settings.cell) {
                const InkCell& cell = *settings.cell;
                const Point uv = coordinates.apply(sample_at);
                const std::size_t index = wrapped(uv.y, cell.height) * cell.width + wrapped(uv.x, cell.width);
                const InkSample sample = cell.samples[index];
                weight = scaled(weight, sample.coverage);
                if (settings.color_count != 0U) {
                    color = settings.colors[sample.index];
                }
            }
            if (settings.pen.band_count != 0U) {
                if (edge == nullptr || !(width_ > 0.0)) {
                    continue;
                }
                const double fraction = std::clamp(0.5 + static_cast<double>((*edge).across) / width_, 0.0, 1.0);
                color = {};
                for (std::size_t band = 0; band < settings.pen.band_count; ++band) {
                    const PenBand& ink = settings.pen.bands[band];
                    if (fraction >= ink.from && (fraction < ink.to || ink.to == 1.0)) {
                        color = premultiply(ink.color);
                        break;
                    }
                }
            }
            if (edge != nullptr && settings.edge.width > 0.0) {
                light(color, *edge);
            }
            deposit(line + i * 4U, color, weight);
        }
    }
};
} // namespace gui_forms::graphics::detail

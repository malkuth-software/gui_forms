#pragma once

// GUI.Forms' internal extents and scales (THROW_INVENTORY I.1 and I.5): a
// size or scale that can only hold a valid value. Each is made by one
// function that refuses what it cannot hold (std::nullopt), so the check is
// made once, where a value enters, and nothing downstream sees NaN, an
// infinity, a negative extent or a non-positive scale. A client value that
// fails it is the client's bug: the public entry throws, as it did.

#include "gui_forms/export/application_export.hpp"
#include "gui_forms/types/geometry/geometry.hpp"

#include <cmath>
#include <cstdint>
#include <optional>

namespace gui_forms::detail {

// A length that is finite and not negative.
class GUI_FORMS_API Extent final {
public:
    constexpr Extent() noexcept = default;

    [[nodiscard]] static std::optional<Extent> of(const double value) noexcept {
        if (!std::isfinite(value) || value < 0.0) return std::nullopt;
        return Extent(value);
    }
    // The extent of `value`, or 0 where it has none (negative or NaN); an
    // infinity is refused as `of` refuses it, by 0 (what is left of a slot
    // narrower than its insets, root_slot).
    [[nodiscard]] static Extent saturating(const double value) noexcept {
        if (!std::isfinite(value) || !(value > 0.0)) return Extent();
        return Extent(value);
    }

    [[nodiscard]] constexpr double value() const noexcept { return value_; }

    friend constexpr bool operator==(const Extent left, const Extent right) noexcept {
        return left.value_ == right.value_;
    }

private:
    constexpr explicit Extent(const double value) noexcept : value_(value) {}

    double value_{};
};

// A width and a height, each an Extent: a client area, a slot.
class GUI_FORMS_API ExtentSize final {
public:
    constexpr ExtentSize() noexcept = default;
    constexpr ExtentSize(const Extent width, const Extent height) noexcept : width_(width), height_(height) {}

    [[nodiscard]] static std::optional<ExtentSize> of(const Size size) noexcept {
        const std::optional<Extent> width = Extent::of(size.width);
        const std::optional<Extent> height = Extent::of(size.height);
        if (!width || !height) return std::nullopt;
        return ExtentSize(*width, *height);
    }

    [[nodiscard]] constexpr double width() const noexcept { return width_.value(); }
    [[nodiscard]] constexpr double height() const noexcept { return height_.value(); }
    [[nodiscard]] constexpr Size size() const noexcept { return Size{width_.value(), height_.value()}; }
    [[nodiscard]] constexpr bool empty() const noexcept { return width_.value() == 0.0 || height_.value() == 0.0; }

    friend constexpr bool operator==(const ExtentSize& left, const ExtentSize& right) noexcept {
        return left.width_ == right.width_ && left.height_ == right.height_;
    }

private:
    Extent width_{};
    Extent height_{};
};

// A scale that is finite and above 0: device pixels per logical unit.
class GUI_FORMS_API PositiveFiniteScale final {
public:
    constexpr PositiveFiniteScale() noexcept = default;

    [[nodiscard]] static std::optional<PositiveFiniteScale> of(const double value) noexcept {
        if (!std::isfinite(value) || !(value > 0.0)) return std::nullopt;
        return PositiveFiniteScale(value);
    }

    [[nodiscard]] constexpr double value() const noexcept { return value_; }

    friend constexpr bool operator==(const PositiveFiniteScale left, const PositiveFiniteScale right) noexcept {
        return left.value_ == right.value_;
    }

private:
    constexpr explicit PositiveFiniteScale(const double value) noexcept : value_(value) {}

    double value_{1.0};
};

// A client area in whole device pixels, each side 0 or more (an OS may
// report 0: a window shrunk to its caption).
class GUI_FORMS_API DeviceExtent final {
public:
    constexpr DeviceExtent() noexcept = default;

    [[nodiscard]] static std::optional<DeviceExtent> of(const std::int64_t width, const std::int64_t height) noexcept {
        if (width < 0 || height < 0 || width > INT32_MAX || height > INT32_MAX) return std::nullopt;
        return DeviceExtent(static_cast<std::int32_t>(width), static_cast<std::int32_t>(height));
    }

    [[nodiscard]] constexpr std::int32_t width() const noexcept { return width_; }
    [[nodiscard]] constexpr std::int32_t height() const noexcept { return height_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return width_ == 0 || height_ == 0; }

    friend constexpr bool operator==(const DeviceExtent left, const DeviceExtent right) noexcept {
        return left.width_ == right.width_ && left.height_ == right.height_;
    }

private:
    constexpr DeviceExtent(const std::int32_t width, const std::int32_t height) noexcept
        : width_(width), height_(height) {}

    std::int32_t width_{};
    std::int32_t height_{};
};

// The stored fact of a raster: its device extent and its scale. The logical
// size is derived from them, never stored beside them, so the three cannot
// disagree (THROW_INVENTORY S5, S6).
class GUI_FORMS_API RasterExtent final {
public:
    constexpr RasterExtent() noexcept = default;
    constexpr RasterExtent(const DeviceExtent device, const PositiveFiniteScale scale) noexcept
        : device_(device), scale_(scale) {}

    [[nodiscard]] constexpr DeviceExtent device() const noexcept { return device_; }
    [[nodiscard]] constexpr PositiveFiniteScale scale() const noexcept { return scale_; }
    [[nodiscard]] ExtentSize logical() const noexcept {
        // A non-negative finite width over a positive finite scale is
        // non-negative and finite.
        return ExtentSize(Extent::saturating(static_cast<double>(device_.width()) / scale_.value()),
                          Extent::saturating(static_cast<double>(device_.height()) / scale_.value()));
    }

    friend constexpr bool operator==(const RasterExtent left, const RasterExtent right) noexcept {
        return left.device_ == right.device_ && left.scale_ == right.scale_;
    }

private:
    DeviceExtent device_{};
    PositiveFiniteScale scale_{};
};

} // namespace gui_forms::detail

#include "gui_forms/surface_root/surface_root.hpp"

#include <cstring>
#include <functional>
#include <new>
#include <stdexcept>

namespace gui_forms {

namespace {

// The kept text extents' bounds (SurfaceRoot::kept_text_extents_).
constexpr std::size_t maximum_kept_text_extents = 16384U;
constexpr std::size_t maximum_kept_text_bytes = std::size_t{4} * 1024U * 1024U;

// The kept extents' key: the identity, the text and the font's size and
// weight mixed (the bucket's entries compare the whole font).
std::uint64_t kept_text_key(const std::uint64_t identity, const std::string_view utf8, const FontSpec font) noexcept {
    std::uint64_t size_bits{};
    static_assert(sizeof(size_bits) == sizeof(font.size));
    std::memcpy(&size_bits, &font.size, sizeof(size_bits));
    std::uint64_t key = std::hash<std::string_view>{}(utf8);
    key ^= identity + 0x9E3779B97F4A7C15ULL + (key << 6U) + (key >> 2U);
    key ^= size_bits + 0x9E3779B97F4A7C15ULL + (key << 6U) + (key >> 2U);
    key ^= static_cast<std::uint64_t>(font.weight) + (key << 6U) + (key >> 2U);
    return key;
}

} // namespace

void SurfaceRoot::set_text_metrics_provider(TextMetricsProvider* provider) {
    require_root_thread("set_text_metrics_provider");
    if (text_metrics_provider_ == provider) {
        return;
    }
    text_metrics_provider_ = provider;
    kept_text_extents_.clear();
    kept_text_bytes_ = 0U;
    if (root_ && (*root_).is_alive()) {
        (*root_).invalidate(Dirty::measure | Dirty::arrange | Dirty::paint |
                            Dirty::semantics | Dirty::accessibility);
    }
}

ResolvedTextLayout SurfaceRoot::resolve_text_layout_utf8(
    std::string_view utf8, FontSpec effective_font) const {
    if (!valid_font_spec(effective_font)) {
        return estimate_text_layout_utf8(utf8, effective_font);
    }
    return text_metrics_provider_ != nullptr
        ? (*text_metrics_provider_).resolve_text_layout_utf8(
              utf8, effective_font)
        : estimate_text_layout_utf8(utf8, effective_font);
}

TextExtent SurfaceRoot::measure_text_extent_utf8(
    std::string_view utf8, FontSpec effective_font) const {
    if (!valid_font_spec(effective_font) || text_metrics_provider_ == nullptr) {
        return text_extent_of(estimate_text_layout_utf8(utf8, effective_font));
    }
    // Keyed reuse: the same text in the same font, measured by a provider
    // of the same measurement identity, has the same extent.
    const std::uint64_t identity = (*text_metrics_provider_).measurement_identity();
    const std::uint64_t key = kept_text_key(identity, utf8, effective_font);
    using KeptExtents = std::unordered_multimap<std::uint64_t, KeptTextExtent>;
    const std::pair<KeptExtents::iterator, KeptExtents::iterator> range = kept_text_extents_.equal_range(key);
    for (KeptExtents::iterator entry = range.first; entry != range.second; ++entry) {
        const KeptTextExtent& kept = (*entry).second;
        if (kept.identity == identity && kept.font == effective_font && kept.text == utf8) {
            return kept.extent;
        }
    }
    const TextExtent extent = (*text_metrics_provider_).measure_text_extent_utf8(utf8, effective_font);
    if (extent.status != TextResolutionStatus::exact) {
        return extent;
    }
    try {
        if (kept_text_extents_.size() >= maximum_kept_text_extents ||
            kept_text_bytes_ + utf8.size() > maximum_kept_text_bytes) {
            kept_text_extents_.clear();
            kept_text_bytes_ = 0U;
        }
        if (utf8.size() <= maximum_kept_text_bytes) {
            kept_text_extents_.emplace(key, KeptTextExtent{identity, std::string(utf8), effective_font, extent});
            kept_text_bytes_ += utf8.size();
        }
    } catch (const std::bad_alloc&) {
        // Not kept (the text's copy or the table's growth): the next measure
        // of this text asks the provider again.
    } catch (const std::length_error&) {
        // Not kept, as above.
    }
    return extent;
}

TextResolutionStatus SurfaceRoot::fill_line_break_opportunities_utf8(
    std::string_view utf8, std::span<LineBreakOpportunity> opportunities) const {
    if (text_metrics_provider_ == nullptr) {
        return estimate_line_break_opportunities_utf8(utf8, opportunities);
    }
    const TextResolutionStatus status =
        (*text_metrics_provider_).fill_line_break_opportunities_utf8(utf8, opportunities);
    return status;
}

} // namespace gui_forms

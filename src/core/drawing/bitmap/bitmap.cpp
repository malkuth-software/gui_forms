// Before drawing_support.hpp, which leaves namespace gui_drawing open for
// the rest of this file.
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "../support/drawing_support.hpp"
#include "../support/remap_lookup.hpp"
#include <stxlib/inline_vector.hpp>
#include <cstddef>
#include <cstdint>

namespace gui_drawing {

Bitmap::Bitmap(std::uint32_t width, std::uint32_t height,
               PixelFormat pixel_format) {
    require_enum(pixel_format, 0U, "bitmap pixel format");
    if (width == 0U || height == 0U || width > maximum_dimension ||
        height > maximum_dimension) {
        throw std::invalid_argument("bitmap dimensions must be nonzero and bounded");
    }
    const std::uint64_t row_bytes = static_cast<std::uint64_t>(width) * 4ULL;
    const std::uint64_t byte_count = row_bytes * height;
    if (byte_count > maximum_bytes ||
        byte_count > std::numeric_limits<std::size_t>::max()) {
        throw std::length_error("bitmap byte limit exceeded");
    }
    storage_ = gui_forms::detail::make_library_shared<PixelStorage>();
    (*storage_).width = width;
    (*storage_).height = height;
    (*storage_).pixel_format = pixel_format;
    (*storage_).row_bytes = static_cast<std::size_t>(row_bytes);
    (*storage_).bytes.resize(static_cast<std::size_t>(byte_count));
    damage_history_.reserve(maximum_damage_history);
    stable_id_ = next_bitmap_id.fetch_add(1U, std::memory_order_relaxed);
    if (stable_id_ == 0U) {
        throw std::overflow_error("bitmap identity space exhausted");
    }
}

std::unique_ptr<Bitmap> Bitmap::borrow(std::uint32_t width, std::uint32_t height,
                                       std::size_t row_bytes, std::byte* memory) {
    if (memory == nullptr) {
        throw std::invalid_argument("a borrowing bitmap needs memory");
    }
    if (width == 0U || height == 0U || width > maximum_dimension ||
        height > maximum_dimension) {
        throw std::invalid_argument("bitmap dimensions must be nonzero and bounded");
    }
    if (row_bytes < static_cast<std::size_t>(width) * 4U || row_bytes % 4U != 0U ||
        row_bytes > std::numeric_limits<std::size_t>::max() / height) {
        throw std::invalid_argument("a borrowing bitmap's row bytes must hold its row");
    }
    // Made at 1 x 1 (a one-pixel owned buffer, released below), then
    // pointed at the borrowed pixels: the constructor keeps the identity and
    // damage bookkeeping in one place.
    std::unique_ptr<Bitmap> result = std::make_unique<Bitmap>(1U, 1U, PixelFormat::bgra32_premultiplied);
    PixelStorage& storage = *(*result).storage_;
    storage.bytes.clear();
    storage.bytes.shrink_to_fit();
    storage.width = width;
    storage.height = height;
    storage.row_bytes = row_bytes;
    storage.borrowed = memory;
    return result;
}

bool Bitmap::borrows_memory() const {
    require_alive();
    return (*storage_).borrowed != nullptr;
}

const std::byte* Bitmap::borrowed_memory() const {
    require_alive();
    return (*storage_).borrowed;
}

std::uint32_t Bitmap::width() const {
    require_alive();
    return (*storage_).width;
}

std::uint32_t Bitmap::height() const {
    require_alive();
    return (*storage_).height;
}

PixelFormat Bitmap::pixel_format() const {
    require_alive();
    return (*storage_).pixel_format;
}

std::uint64_t Bitmap::generation() const {
    require_alive();
    return generation_;
}

Color Bitmap::get_pixel(std::uint32_t x, std::uint32_t y) const {
    require_alive();
    require_unlocked();
    require_coordinate(x, y);
    return load_color(*storage_, x, y);
}

void Bitmap::set_pixel(std::uint32_t x, std::uint32_t y, Color color) {
    require_alive();
    require_unlocked();
    require_coordinate(x, y);
    if (stored_color_equals(*storage_, x, y, color)) {
        return;
    }
    prepare_write();
    store_color(*storage_, x, y, color);
    publish_mutation({RectI{static_cast<std::int32_t>(x),
                            static_cast<std::int32_t>(y), 1, 1}});
}

void Bitmap::make_transparent(Color key) {
    require_alive();
    require_unlocked();
    bool found = false;
    for (std::uint32_t y = 0; y < (*storage_).height && !found; ++y) {
        for (std::uint32_t x = 0; x < (*storage_).width; ++x) {
            const Color value = load_color(*storage_, x, y);
            if (value.alpha() != 0U && value.red() == key.red() &&
                value.green() == key.green() &&
                value.blue() == key.blue()) {
                found = true;
                break;
            }
        }
    }
    if (!found) {
        return;
    }

    prepare_write();
    std::vector<RectI> damage;
    for (std::uint32_t y = 0; y < (*storage_).height; ++y) {
        std::optional<std::uint32_t> run_start;
        for (std::uint32_t x = 0; x < (*storage_).width; ++x) {
            const Color value = load_color(*storage_, x, y);
            if (value.alpha() != 0U && value.red() == key.red() &&
                value.green() == key.green() &&
                value.blue() == key.blue()) {
                store_color(*storage_, x, y, Color::from_argb(0U, 0U, 0U, 0U));
                if (!run_start) {
                    run_start = x;
                }
            } else if (run_start) {
                damage.push_back({static_cast<std::int32_t>(*run_start),
                                  static_cast<std::int32_t>(y),
                                  static_cast<std::int32_t>(x - *run_start), 1});
                run_start.reset();
            }
        }
        if (run_start) {
            damage.push_back({static_cast<std::int32_t>(*run_start),
                              static_cast<std::int32_t>(y),
                              static_cast<std::int32_t>((*storage_).width - *run_start),
                              1});
        }
        if (damage.size() > maximum_damage_rectangles) {
            damage.assign(1U, RectI{0, 0,
                static_cast<std::int32_t>((*storage_).width),
                static_cast<std::int32_t>((*storage_).height)});
            for (++y; y < (*storage_).height; ++y) {
                for (std::uint32_t x = 0; x < (*storage_).width; ++x) {
                    const Color value = load_color(*storage_, x, y);
                    if (value.alpha() != 0U && value.red() == key.red() &&
                        value.green() == key.green() &&
                        value.blue() == key.blue()) {
                        store_color(*storage_, x, y,
                                    Color::from_argb(0U, 0U, 0U, 0U));
                    }
                }
            }
            break;
        }
    }
    publish_mutation(std::move(damage));
}

std::unique_ptr<Bitmap> Bitmap::clone(RectI source) const {
    require_alive();
    require_unlocked();
    if (source.width <= 0 || source.height <= 0 || source.x < 0 || source.y < 0 ||
        source.right() > (*storage_).width || source.bottom() > (*storage_).height) {
        throw std::invalid_argument("bitmap clone rectangle is outside the image");
    }
    std::unique_ptr<gui_drawing::Bitmap> result = std::make_unique<Bitmap>(static_cast<std::uint32_t>(source.width),
                                           static_cast<std::uint32_t>(source.height),
                                           (*storage_).pixel_format);
    for (std::int32_t y = 0; y < source.height; ++y) {
        const std::size_t input = pixel_offset(
            *storage_, static_cast<std::uint32_t>(source.x),
            static_cast<std::uint32_t>(source.y + y));
        const std::size_t output = static_cast<std::size_t>(y) * (*(*result).storage_).row_bytes;
        std::copy_n((*storage_).data() + input,
                    (*(*result).storage_).row_bytes,
                    (*(*result).storage_).data() + output);
    }
    return result;
}

std::unique_ptr<Bitmap> Bitmap::thumbnail(std::uint32_t width,
                                          std::uint32_t height) const {
    require_alive();
    require_unlocked();
    std::unique_ptr<gui_drawing::Bitmap> result = std::make_unique<Bitmap>(width, height, (*storage_).pixel_format);
    const PixelStorage& source = *storage_;
    PixelStorage& target = *(*result).storage_;
    // Nearest-neighbour samples share their x map across every row.
    // Work a strip at a time to keep that map small and allocation free.
    // For alpha a, unpremultiplication rounds by at most 1/2. Scaling
    // back by a/255 recovers every channel <= a exactly (a=255 is
    // identity). Larger channels saturate at a, including zero alpha.
    if (width == source.width) {
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::size_t source_y = static_cast<std::size_t>(
                (static_cast<std::uint64_t>(y) * source.height) / height);
            const std::byte* const row = source.data() + source_y * source.row_bytes;
            std::byte* const output = target.data() + y * target.row_bytes;
            for (std::size_t i = 0; i < target.row_bytes; i += 4U) {
                const std::byte alpha = row[i + 3U];
                output[i] = std::min(row[i], alpha);
                output[i + 1U] = std::min(row[i + 1U], alpha);
                output[i + 2U] = std::min(row[i + 2U], alpha);
                output[i + 3U] = alpha;
            }
        }
        return result;
    }
    constexpr std::uint32_t strip = 256;
    // The strip's source byte offsets: a push past the strip refuses, so
    // the map never passes its storage.
    stxlib::InlineVector<std::uint32_t, strip> offsets{};
    for (std::uint32_t first = 0; first < width; first += strip) {
        const std::uint32_t count = std::min(strip, width - first);
        offsets.clear();
        for (std::uint32_t x = 0; x < count; ++x) {
            const std::uint64_t position = static_cast<std::uint64_t>(first + x) * source.width;
            static_cast<void>(offsets.push(4U * static_cast<std::uint32_t>(position / width)));
        }
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::size_t source_y = static_cast<std::size_t>(
                (static_cast<std::uint64_t>(y) * source.height) / height);
            const std::byte* const row = source.data() + source_y * source.row_bytes;
            std::byte* const output = target.data() + y * target.row_bytes + 4U * first;
            std::byte* written = output;
            for (const std::uint32_t offset : offsets) {
                const std::byte* const pixel = row + offset;
                const std::byte alpha = pixel[3];
                written[0] = std::min(pixel[0], alpha);
                written[1] = std::min(pixel[1], alpha);
                written[2] = std::min(pixel[2], alpha);
                written[3] = alpha;
                written += 4U;
            }
        }
    }
    return result;
}

std::unique_ptr<Bitmap> Bitmap::adjusted(
    const ImageAttributes& attributes) const {
    require_alive();
    require_unlocked();
    const ImageAttributesSnapshot adjustment = attributes.snapshot();
    if (adjustment.remap_table.empty() && adjustment.color_matrix.absent()) {
        // Identity has the same channel normalization as a 1:1 thumbnail.
        return thumbnail((*storage_).width, (*storage_).height);
    }
    const detail::RemapLookup lookup(adjustment.remap_table,
                                     static_cast<std::size_t>((*storage_).width) * (*storage_).height);
    std::unique_ptr<gui_drawing::Bitmap> result = std::make_unique<Bitmap>((*storage_).width, (*storage_).height,
                                           (*storage_).pixel_format);
    // Without a colour matrix the adjustment is the remap alone.
    if (adjustment.color_matrix.absent()) {
        if (adjustment.remap_table.size() == 1U) {
            // Convert the comparison once. The source key is reachable
            // only if its premultiplied channels decode back to it.
            const ImageAttributesSnapshot::ColorRemap& pair = adjustment.remap_table.front();
            const Color key = pair.old_color;
            const std::uint8_t alpha = key.alpha();
            const std::uint8_t r = premultiply(key.red(), alpha);
            const std::uint8_t g = premultiply(key.green(), alpha);
            const std::uint8_t b = premultiply(key.blue(), alpha);
            const bool reachable = unpremultiply(r, alpha) == key.red() &&
                                   unpremultiply(g, alpha) == key.green() &&
                                   unpremultiply(b, alpha) == key.blue();
            const Color replacement = pair.new_color;
            const std::uint8_t a = replacement.alpha();
            const std::byte nb{premultiply(replacement.blue(), a)};
            const std::byte ng{premultiply(replacement.green(), a)};
            const std::byte nr{premultiply(replacement.red(), a)};
            const PixelStorage& source = *storage_;
            PixelStorage& target = *(*result).storage_;
            for (std::size_t y = 0; y < source.height; ++y) {
                const std::byte* const row = source.data() + y * source.row_bytes;
                std::byte* const output = target.data() + y * target.row_bytes;
                for (std::size_t i = 0; i < target.row_bytes; i += 4U) {
                    const std::byte opacity = row[i + 3U];
                    const std::byte blue = std::min(row[i], opacity);
                    const std::byte green = std::min(row[i + 1U], opacity);
                    const std::byte red = std::min(row[i + 2U], opacity);
                    const std::byte delta = (blue ^ std::byte{b}) | (green ^ std::byte{g}) |
                                            (red ^ std::byte{r}) | (opacity ^ std::byte{alpha});
                    const bool match = reachable && delta == std::byte{};
                    output[i] = match ? nb : blue;
                    output[i + 1U] = match ? ng : green;
                    output[i + 2U] = match ? nr : red;
                    output[i + 3U] = match ? std::byte{a} : opacity;
                }
            }
            return result;
        }
        for (std::uint32_t y = 0; y < (*storage_).height; ++y) {
            for (std::uint32_t x = 0; x < (*storage_).width; ++x) {
                const Color remapped = lookup.apply(load_color(*storage_, x, y));
                store_color(*(*result).storage_, x, y, remapped);
            }
        }
        return result;
    }
    const std::array<double, 25>& matrix = (*adjustment.color_matrix.value());
    for (std::uint32_t y = 0; y < (*storage_).height; ++y) {
        for (std::uint32_t x = 0; x < (*storage_).width; ++x) {
            const Color input = lookup.apply(load_color(*storage_, x, y));
            const double values[5] = {
                input.red() / 255.0, input.green() / 255.0,
                input.blue() / 255.0, input.alpha() / 255.0, 1.0};
            double output[4]{};
            for (std::size_t column = 0; column < 4U; ++column) {
                for (std::size_t row = 0; row < 5U; ++row) {
                    output[column] += values[row] * matrix[row * 5U + column];
                }
            }
            store_color(*(*result).storage_, x, y,
                        Color::from_argb(normalized_channel(output[3]),
                                         normalized_channel(output[0]),
                                         normalized_channel(output[1]),
                                         normalized_channel(output[2])));
        }
    }
    return result;
}

BitmapLockView Bitmap::lock(BitmapLockMode mode) {
    require_alive();
    require_enum(mode, 2U, "bitmap lock mode");
    require_unlocked();
    if (mode != BitmapLockMode::read) {
        prepare_write();
    }
    active_lock_token_ = next_lock_token_++;
    if (active_lock_token_ == 0U) {
        throw std::overflow_error("bitmap lock token space exhausted");
    }
    lock_mode_ = mode;
    return {(*storage_).data(),
            mode == BitmapLockMode::read ? nullptr : (*storage_).data(),
            (*storage_).row_bytes, (*storage_).width, (*storage_).height,
            (*storage_).pixel_format, active_lock_token_};
}

void Bitmap::unlock(std::uint64_t token) {
    require_alive();
    if (active_lock_token_ == 0U || token == 0U || token != active_lock_token_) {
        throw std::invalid_argument("bitmap lock token is invalid or already released");
    }
    if (active_edit_) {
        throw std::logic_error(
            "a bounded bitmap edit must be committed or cancelled explicitly");
    }
    const bool wrote = lock_mode_ != BitmapLockMode::read;
    active_lock_token_ = 0U;
    lock_mode_ = BitmapLockMode::read;
    if (wrote) {
        publish_mutation({RectI{0, 0,
            static_cast<std::int32_t>((*storage_).width),
            static_cast<std::int32_t>((*storage_).height)}});
    }
}

bool Bitmap::locked() const {
    require_alive();
    return active_lock_token_ != 0U;
}

bool Bitmap::editing() const {
    require_alive();
    return active_edit_;
}

BitmapEditView Bitmap::begin_edit(RectI bounds) {
    require_alive();
    require_unlocked();
    if (bounds.x < 0 || bounds.y < 0 || bounds.width <= 0 ||
        bounds.height <= 0 || bounds.right() > (*storage_).width ||
        bounds.bottom() > (*storage_).height) {
        throw std::invalid_argument(
            "bitmap edit rectangle must be nonempty and inside the image");
    }
    prepare_write();

    const std::size_t edit_row_bytes =
        static_cast<std::size_t>(bounds.width) * 4U;
    active_edit_backup_.resize(
        edit_row_bytes * static_cast<std::size_t>(bounds.height));
    for (std::int32_t row = 0; row < bounds.height; ++row) {
        const std::size_t source = pixel_offset(
            *storage_, static_cast<std::uint32_t>(bounds.x),
            static_cast<std::uint32_t>(bounds.y + row));
        std::copy_n((*storage_).data() + source, edit_row_bytes,
                    active_edit_backup_.data() +
                        static_cast<std::size_t>(row) * edit_row_bytes);
    }

    active_lock_token_ = next_lock_token_++;
    if (active_lock_token_ == 0U) {
        active_edit_backup_.clear();
        throw std::overflow_error("bitmap lock token space exhausted");
    }
    active_edit_ = true;
    active_edit_bounds_ = bounds;
    lock_mode_ = BitmapLockMode::read_write;
    const std::size_t origin = pixel_offset(
        *storage_, static_cast<std::uint32_t>(bounds.x),
        static_cast<std::uint32_t>(bounds.y));
    return {(*storage_).data() + origin, (*storage_).data() + origin,
            (*storage_).row_bytes, bounds, (*storage_).pixel_format,
            active_lock_token_};
}

std::uint64_t Bitmap::commit_edit(std::uint64_t token) {
    require_alive();
    require_edit_token(token);
    const std::size_t edit_row_bytes =
        static_cast<std::size_t>(active_edit_bounds_.width) * 4U;
    std::vector<RectI> damage;
    bool compacted = false;

    for (std::int32_t row = 0; row < active_edit_bounds_.height; ++row) {
        const std::size_t storage_row = pixel_offset(
            *storage_, static_cast<std::uint32_t>(active_edit_bounds_.x),
            static_cast<std::uint32_t>(active_edit_bounds_.y + row));
        const std::byte* current = (*storage_).data() + storage_row;
        const std::byte* original = active_edit_backup_.data() +
            static_cast<std::size_t>(row) * edit_row_bytes;
        std::optional<std::int32_t> run_start;
        for (std::int32_t column = 0; column < active_edit_bounds_.width;
             ++column) {
            const std::size_t pixel = static_cast<std::size_t>(column) * 4U;
            const bool changed = !std::equal(current + pixel,
                                             current + pixel + 4U,
                                             original + pixel);
            if (changed && !run_start) {
                run_start = column;
            } else if (!changed && run_start) {
                const RectI span{active_edit_bounds_.x + *run_start,
                                 active_edit_bounds_.y + row,
                                 column - *run_start, 1};
                if (!damage.empty() && damage.back().x == span.x &&
                    damage.back().width == span.width &&
                    damage.back().bottom() == span.y) {
                    ++damage.back().height;
                } else {
                    damage.push_back(span);
                }
                run_start.reset();
            }
        }
        if (run_start) {
            const RectI span{active_edit_bounds_.x + *run_start,
                             active_edit_bounds_.y + row,
                             active_edit_bounds_.width - *run_start, 1};
            if (!damage.empty() && damage.back().x == span.x &&
                damage.back().width == span.width &&
                damage.back().bottom() == span.y) {
                ++damage.back().height;
            } else {
                damage.push_back(span);
            }
        }
        if (damage.size() > maximum_damage_rectangles) {
            compacted = true;
            break;
        }
    }

    if (compacted) {
        damage.assign(1U, active_edit_bounds_);
    }
    finish_edit();
    if (!damage.empty()) {
        publish_mutation(std::move(damage));
    }
    return generation_;
}

void Bitmap::cancel_edit(std::uint64_t token) {
    require_alive();
    require_edit_token(token);
    const std::size_t edit_row_bytes =
        static_cast<std::size_t>(active_edit_bounds_.width) * 4U;
    for (std::int32_t row = 0; row < active_edit_bounds_.height; ++row) {
        const std::size_t destination = pixel_offset(
            *storage_, static_cast<std::uint32_t>(active_edit_bounds_.x),
            static_cast<std::uint32_t>(active_edit_bounds_.y + row));
        std::copy_n(active_edit_backup_.data() +
                        static_cast<std::size_t>(row) * edit_row_bytes,
                    edit_row_bytes, (*storage_).data() + destination);
    }
    finish_edit();
}

BitmapDamageSnapshot Bitmap::changes_since(std::uint64_t generation) const {
    require_alive();
    require_unlocked();
    if (generation > generation_) {
        throw std::invalid_argument(
            "bitmap damage generation is newer than the bitmap");
    }
    BitmapDamageSnapshot result{generation, generation_, true, {}};
    if (generation == generation_) {
        return result;
    }

    if (damage_history_.empty() ||
        generation < damage_history_.front().generation - 1U) {
        result.history_complete = false;
        result.rectangles.push_back({0, 0,
            static_cast<std::int32_t>((*storage_).width),
            static_cast<std::int32_t>((*storage_).height)});
        return result;
    }

    for (const DamageRecord& record : damage_history_) {
        if (record.generation <= generation) {
            continue;
        }
        if (result.rectangles.size() + record.rectangles.size() >
            maximum_damage_rectangles) {
            result.rectangles.assign(1U, RectI{0, 0,
                static_cast<std::int32_t>((*storage_).width),
                static_cast<std::int32_t>((*storage_).height)});
            return result;
        }
        result.rectangles.insert(result.rectangles.end(),
                                 record.rectangles.begin(),
                                 record.rectangles.end());
    }
    return result;
}

ImageSnapshot Bitmap::snapshot() const {
    require_alive();
    require_unlocked();
    ImageSnapshot result;
    result.stable_id = stable_id_;
    result.width = (*storage_).width;
    result.height = (*storage_).height;
    result.pixel_format = (*storage_).pixel_format;
    result.generation = generation_;
    if ((*storage_).borrowed == nullptr) {
        result.storage_ = storage_;
        return result;
    }
    // Borrowed pixels change under the native object's own drawing, so an
    // immutable snapshot of them is a copy (packed rows, owned).
    std::shared_ptr<PixelStorage> copy = gui_forms::detail::make_library_shared<PixelStorage>();
    (*copy).width = (*storage_).width;
    (*copy).height = (*storage_).height;
    (*copy).pixel_format = (*storage_).pixel_format;
    (*copy).row_bytes = static_cast<std::size_t>((*storage_).width) * 4U;
    (*copy).bytes.resize((*copy).size());
    for (std::uint32_t y = 0; y < (*storage_).height; ++y) {
        std::copy_n((*storage_).data() + static_cast<std::size_t>(y) * (*storage_).row_bytes,
                    (*copy).row_bytes,
                    (*copy).bytes.data() + static_cast<std::size_t>(y) * (*copy).row_bytes);
    }
    result.storage_ = std::move(copy);
    return result;
}

void Bitmap::on_dispose() noexcept {
    active_lock_token_ = 0U;
    active_edit_ = false;
    active_edit_backup_.clear();
    damage_history_.clear();
    storage_.reset();
}

void Bitmap::require_unlocked() const {
    if (active_lock_token_ != 0U) {
        throw std::logic_error("bitmap operation is unavailable during a pixel lock");
    }
}

void Bitmap::require_coordinate(std::uint32_t x, std::uint32_t y) const {
    if (x >= (*storage_).width || y >= (*storage_).height) {
        throw std::out_of_range("bitmap pixel coordinate is outside the image");
    }
}

void Bitmap::require_edit_token(std::uint64_t token) const {
    if (!active_edit_ || active_lock_token_ == 0U || token == 0U ||
        token != active_lock_token_) {
        throw std::invalid_argument(
            "bitmap edit token is invalid or already released");
    }
}

void Bitmap::prepare_write() {
    if (generation_ == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("bitmap generation space exhausted");
    }
    // Copy on write for owned pixels a snapshot shares. Borrowed pixels are
    // never shared (snapshot copies them), so they are written in place.
    if (storage_.use_count() != 1 && (*storage_).borrowed == nullptr) {
        storage_ = gui_forms::detail::make_library_shared<PixelStorage>(*storage_);
    }
}

void Bitmap::publish_mutation(std::vector<RectI> damage) {
    if (damage.empty()) {
        return;
    }
    if (damage_history_.size() == maximum_damage_history) {
        damage_history_.erase(damage_history_.begin());
    }
    const std::uint64_t next_generation = generation_ + 1U;
    damage_history_.push_back({next_generation, std::move(damage)});
    generation_ = next_generation;
}

void Bitmap::finish_edit() noexcept {
    active_lock_token_ = 0U;
    lock_mode_ = BitmapLockMode::read;
    active_edit_ = false;
    active_edit_bounds_ = {};
    active_edit_backup_.clear();
}


} // namespace gui_drawing

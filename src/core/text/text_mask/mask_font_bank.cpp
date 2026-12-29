#include "mask_font_bank.hpp"
#include "../../failure/proven_calls.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <span>
#include <stxlib/threads.hpp>
#include <utility>

namespace gui_forms::detail {

namespace {

// The most glyphs a bank's face may have (as the FreeType check before it).
constexpr std::uint32_t maximum_bank_glyphs = 1'000'000U;

// Whether every rasterizer can draw from `font`: outlines STXlib reads, a
// glyph count in range and a Unicode character map.
[[nodiscard]] bool drawable_bank_font(const stxlib::glyphs::Font& font) noexcept {
    const bool drawable = font.outlines != stxlib::glyphs::OutlineKind::none && font.glyph_count != 0U &&
        font.glyph_count <= maximum_bank_glyphs && font.units_per_em != 0U && font.character_map.length != 0U;
    return drawable;
}

} // namespace

namespace {

// Empties the bank's pool and typefaces, the pool first (its faces read the
// typefaces).
void clear_bank_typefaces(MaskFontBank& bank) noexcept {
    bank.face_pool.reset();
    for (std::shared_ptr<const ProgramTypeface>& opened : bank.typefaces) {
        opened.reset();
    }
}

} // namespace

bool open_mask_bank_typefaces(MaskFontBank& bank) {
    TypefaceByteLimits limits{};
    limits.recent_glyph_bytes = mask_glyph_store_bytes;
    // The typefaces and their glyph stores are STXlib's allocations, which
    // take the calling thread's scope.
    const ProcessMemoryScope process;
    try {
        for (std::size_t index = 0; index < bank.face_count; ++index) {
            const MaskFontFace& source = bank.faces[index];
            const std::span<const std::byte> bytes(source.bytes.get(), source.size);
            // The bank's own: it owns the bytes, and every other holder of
            // the typeface holds the bank (a mask key).
            std::unique_ptr<ProgramTypeface> opened = open_program_typeface(bytes, source.index, limits);
            std::shared_ptr<const ProgramTypeface> typeface = adopt_process_shared(opened);
            const stxlib::glyphs::Font* const font = typeface ? (*(*typeface).typeface()).font() : nullptr;
            if (font == nullptr || !drawable_bank_font(*font)) {
                clear_bank_typefaces(bank);
                return false;
            }
            bank.typefaces[index] = std::move(typeface);
        }
        bank.face_pool = gui_forms::detail::make_library_shared<MaskFacePool>();
    } catch (const std::bad_alloc&) {
        clear_bank_typefaces(bank);
        throw;
    }
    return true;
}

std::unique_ptr<MaskRasterFaces> MaskFacePool::lease() {
    std::unique_ptr<MaskRasterFaces> result{};
    {
        const stxlib::ScopedLock lock(mutex_);
        if (!idle_.empty()) {
            result = std::move(idle_.back());
            idle_.pop_back();
            return result;
        }
        idle_.reserve(kept_sets);
    }
    result = std::make_unique<MaskRasterFaces>();
    return result;
}

void MaskFacePool::restore(std::unique_ptr<MaskRasterFaces> faces) noexcept {
    if (!faces) {
        return;
    }
    const stxlib::ScopedLock lock(mutex_);
    // lease reserved kept_sets before any set existed, so this never
    // allocates; a set beyond them is released as `faces` goes.
    if (idle_.size() < kept_sets && idle_.capacity() >= kept_sets) {
        push_within_capacity(idle_, std::move(faces), "mask_font_bank.restore");
    }
}

std::size_t MaskFacePool::idle_face_bytes() const noexcept {
    std::size_t held = 0U;
    const stxlib::ScopedLock lock(mutex_);
    for (const std::unique_ptr<MaskRasterFaces>& set : idle_) {
        for (const ExecutorFace& face : (*set).faces) {
            held += face.face_bytes_held();
        }
    }
    return held;
}

} // namespace gui_forms::detail

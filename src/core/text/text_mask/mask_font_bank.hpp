#pragma once

// A text-mask font bank's storage (TextMaskFontBank holds it): the encoded
// faces TextMaskService::create_font_bank copied, the STXlib typeface opened
// over each, and the pool of faces its rasterizations draw with.
//
// The pool (house style: allocate before repeated processing and reuse): a
// rasterization leases one set, one ExecutorFace per bank face, each opened
// over the bank's typeface the first time that set draws it and kept open,
// with the outlines it has fitted. Sets are made as concurrent
// rasterizations need them; a returned set is kept for the next lease while
// fewer than kept_sets are idle and released otherwise. So rasterizing a
// bank again and again opens its faces once per concurrent rasterizer, not
// once per call, and allocates its working storage likewise. The pool
// belongs to its bank (MaskFontBank::face_pool) and is destroyed before the
// bank's typefaces. Any thread: the idle sets are kept under the pool's
// mutex, and a leased set is used by its one rasterization only.
//
// Scope (gui_forms/allocation/library_memory/library_memory.hpp): everything
// here is the process heap's. The session's worker reads the bank on its own
// thread, so none of it may go with the ManagedThread run that made it: the
// arrays name that scope, a set is filled on one thread and drawn with later
// on another, and a lease holds that scope open on its thread.

#include "gui_forms/text_mask/font_bank/text_mask_font_bank.hpp"
#include "gui_forms/types.hpp"
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"
#include "gui_forms/threading/process_memory_scope.hpp"
#include "../../allocation/library_memory/library_arrays.hpp"
#include "../../resources/fonts/program_typefaces.hpp"

#include <stxlib/optional.hpp>
#include <stxlib/threads.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace gui_forms::detail {

// The most faces a bank holds.
inline constexpr std::size_t mask_font_faces = 8U;
// Each face's glyph store, in bytes: its glyphs in font units, read once for
// every size. STXlib takes storage as it is needed and never more.
inline constexpr std::size_t mask_glyph_store_bytes = 1U * 1024U * 1024U;

struct MaskFontFace final {
    LibraryArray<std::byte> bytes{};
    std::size_t size{};
    stxlib::Optional<FontRole> role{};
    std::uint16_t weight{400};
    bool italic{};
    std::uint32_t index{};
    // A registered family's face (TextMaskFontSource::family), or zero.
    FontFamilyId family{};
};

class MaskFacePool;

struct MaskFontBank final {
    std::uint64_t identity{};
    std::uint64_t generation{1};
    std::array<MaskFontFace, mask_font_faces> faces{};
    std::size_t face_count{};
    std::size_t encoded_bytes{};
    // The STXlib typeface of each face (program_typefaces.hpp), opened over
    // `faces`' bytes by open_mask_bank_typefaces before the bank is shared,
    // then read only. The bank is their only holder (shared pointers only so
    // that this header needs no STXlib type); every face over them borrows
    // them with no keeper, and the bank outlives those faces: its own pool's
    // are destroyed first, and the others belong to a job that holds the
    // bank. Declared after `faces`, destroyed before them: the typefaces read
    // those bytes.
    std::array<std::shared_ptr<const ProgramTypeface>, mask_font_faces> typefaces{};
    // The faces rasterizations draw these typefaces with, opened on first use
    // and reused; made with the typefaces. Declared after them, destroyed
    // before them.
    std::shared_ptr<MaskFacePool> face_pool{};
};

// Opens the STXlib typeface of each of the bank's faces
// (mask_glyph_store_bytes each) into bank.typefaces, makes the bank's face
// pool, and checks what every rasterizer needs of a face: outlines STXlib
// reads, one to 1,000,000 glyphs and a Unicode character map. False, with
// bank.typefaces and the pool emptied, when a face fails any of them;
// std::bad_alloc, leaving them emptied, when memory runs out. What it opens
// is process scope, whichever thread or run calls it.
[[nodiscard]] bool open_mask_bank_typefaces(MaskFontBank& bank);


// One rasterization's faces, in the bank's face order, and its working
// storage, kept with them from lease to lease: the placed glyphs of one run
// and STXlib's mask of one run.
struct MaskRasterFaces final : public LibraryAllocated {
    std::array<ExecutorFace, mask_font_faces> faces{};
    ProcessVector<stxlib::glyphs::RunGlyph> placed{};
    stxlib::glyphs::RunCoverage coverage{};
};

class MaskFacePool final {
public:
    // The most idle sets kept between rasterizations.
    static constexpr std::size_t kept_sets = 4U;

    MaskFacePool() = default;
    MaskFacePool(const MaskFacePool&) = delete;
    MaskFacePool& operator=(const MaskFacePool&) = delete;

    // An idle set, or a new one with no face open. std::bad_alloc when a new
    // one cannot be made. A caller on a ManagedThread holds a
    // ProcessMemoryScope (MaskFaceLease does).
    [[nodiscard]] std::unique_ptr<MaskRasterFaces> lease();

    // Takes back a set lease gave: kept while fewer than kept_sets are idle,
    // released otherwise. Null is ignored.
    void restore(std::unique_ptr<MaskRasterFaces> faces) noexcept;

    // The fitted bytes the idle sets' faces hold (their typefaces' are the
    // bank's).
    [[nodiscard]] std::size_t idle_face_bytes() const noexcept;

private:
    mutable stxlib::Mutex mutex_{};
    // Capacity kept_sets from the first lease, so restore never allocates.
    ProcessVector<std::unique_ptr<MaskRasterFaces>> idle_{};
};

// One rasterization's lease of a set of a pool's faces, returned to the pool
// when the lease goes, on every path. The pool must outlive the lease: hold
// what holds the bank for longer. It opens and closes on one thread, and
// while it lives that thread's allocations are the process heap's: what the
// faces fit, STXlib's mask of a run and the typefaces' glyph stores all
// outlive the lease.
class MaskFaceLease final {
public:
    // std::bad_alloc when no set can be made.
    explicit MaskFaceLease(MaskFacePool& pool) : pool_(pool), set_(pool.lease()) {}
    ~MaskFaceLease() { pool_.restore(std::move(set_)); }
    MaskFaceLease(const MaskFaceLease&) = delete;
    MaskFaceLease& operator=(const MaskFaceLease&) = delete;

    [[nodiscard]] MaskRasterFaces& set() noexcept { return *set_; }

private:
    // First, so the set is made and given back inside it.
    ProcessMemoryScope scope_{};
    MaskFacePool& pool_;
    std::unique_ptr<MaskRasterFaces> set_;
};

} // namespace gui_forms::detail

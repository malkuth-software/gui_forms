#pragma once

#include "gui_forms/prepared_text.hpp"
#include "../../allocation/library_memory/library_arrays.hpp"
#include "../shaping/shaped_text_geometry.hpp"

#include <stxlib/optional.hpp>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <stxlib/threads.hpp>
#include <utility>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

// Scope (gui_forms/allocation/library_memory/library_memory.hpp): everything
// here is the process heap's. The session's worker reads the bank, the input
// and the session's state on its own thread, and layouts and masks are read
// wherever the program keeps them, so none of it may go with the ManagedThread
// run that made it. The arrays name that scope; the objects are made shared by
// make_process_shared, or inside a ProcessMemoryScope.
namespace gui_forms::detail {

class ProgramTypeface;
class PreparedFacePool;

// Private monotonic identity sources. Zero and the terminal maximum are never
// issued; refusal preserves output. The counter helper admits a local source
// for exhaustion fixtures, without resetting either process-wide source.
[[nodiscard]] PreparedTextStatus acquire_prepared_identity(std::atomic<std::uint64_t>& next,
    std::uint64_t& output) noexcept;
[[nodiscard]] PreparedTextStatus acquire_prepared_session_instance(std::uint64_t& output) noexcept;
[[nodiscard]] PreparedTextStatus acquire_prepared_controller_instance(std::uint64_t& output) noexcept;

struct PreparedFontFace final {
    LibraryArray<std::byte> bytes{};
    std::size_t size{};
    stxlib::Optional<FontRole> role{};
    std::uint16_t weight{400};
    bool italic{};
    std::uint32_t index{};
    // A registered family's face (PreparedFontSource::family), or zero.
    FontFamilyId family{};
};

struct PreparedFontBank final {
    std::uint64_t identity{};
    std::uint64_t generation{1};
    std::array<PreparedFontFace, PreparedTextLimits::font_faces> faces{};
    std::size_t face_count{};
    std::size_t encoded_bytes{};
    // The STXlib typeface of each face (program_typefaces.hpp), opened over
    // `faces`' bytes by open_bank_typefaces before the bank is shared, then
    // read only. The bank is their only holder (shared pointers only so that
    // this header needs no STXlib type); every face over them borrows them
    // with no keeper, and the bank outlives those faces: its own pool's are
    // destroyed first, and a text mask's belong to a job that holds the bank.
    // Declared after `faces`, destroyed before them: the typefaces read those
    // bytes.
    std::array<std::shared_ptr<const ProgramTypeface>, PreparedTextLimits::font_faces> typefaces{};
    // The faces prepared rasterizations draw these typefaces with, opened on
    // first use and reused (prepared_face_pool.hpp); made with the
    // typefaces. Declared after them, destroyed before them.
    std::shared_ptr<PreparedFacePool> face_pool{};
};

// Opens the STXlib typeface of each of the bank's faces
// (PreparedTextLimits::glyph_store_bytes each) into bank.typefaces, makes
// the bank's face pool, and checks what every rasterizer needs of a face:
// outlines STXlib reads, one to 1,000,000 glyphs and a Unicode character
// map. False, with bank.typefaces and the pool emptied, when a face fails
// any of them; std::bad_alloc, leaving them emptied, when memory runs out.
// What it opens is process scope, whichever thread or run calls it.
[[nodiscard]] bool open_bank_typefaces(PreparedFontBank& bank);

struct PreparedInputStorage final : public LibraryAllocated {
    PreparedTextKey key{};
    PreparedParagraphProof proof{};
    LibraryArray<char> text{};
    std::size_t text_bytes{};
    LibraryArray<DocumentMapSpan> mapping{};
    std::size_t mapping_count{};
    LibraryArray<PreparedSourceEndpoint> endpoints{};
    std::size_t endpoint_count{};
    std::size_t requested_bytes{};
};

struct PreparedAuthorityState final {
    stxlib::Mutex mutex{};
    stxlib::ThreadIdentity executor{};
    LayoutAuthority current{};
    std::optional<PreparedTextKey> key{};
    bool closing{};
};

struct PreparedTextStorage final : public LibraryAllocated {
    std::shared_ptr<PreparedAuthorityState> authority_state{};
    std::shared_ptr<const PreparedFontBank> fonts{};
    LayoutAuthority authority{};
    PreparedTextMetrics metrics{};
    std::unique_ptr<PreparedInputStorage> input{};
    std::unique_ptr<render::text::BoundedShapedText> geometry{};
    std::array<FontFaceId, PreparedTextLimits::font_faces> face_ids{};
    std::size_t requested_bytes{};
    std::size_t workspace_peak_bytes{};
};

struct PreparedMaskStorage final : public LibraryAllocated {
    PreparedTextMetrics metrics{};
    LibraryArray<std::uint8_t> pixels{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int32_t left{};
    std::int32_t top{};
    std::size_t pixel_count{};
    // Stamps GrayTextMask::pixels(): the mask's release or replacement
    // destroys this storage and ends the views (borrow sanitizer, stage 3).
    // Masks are made on the session's worker and read elsewhere: any_thread.
    BorrowLender lender{BorrowThreading::any_thread};
};

// Private typed access for the provider and retained integration; no native
// handle, void payload or mutable prepared-storage alias crosses public headers.
struct PreparedTextAccess final {
    static std::unique_ptr<PreparedMaskStorage>& mask(GrayTextMask& value) noexcept { return value.storage_; }
};

[[nodiscard]] PreparedTextStatus validate_prepared_key(const PreparedTextKey& key) noexcept;
[[nodiscard]] PreparedTextStatus validate_prepared_input(const PreparedTextKey& key, const std::string_view text,
    const std::span<const DocumentMapSpan> mapping, const std::span<const PreparedSourceEndpoint> endpoints,
    const PreparedParagraphProof proof, std::size_t& bytes) noexcept;
[[nodiscard]] bool prepared_authority_current(const PreparedTextStorage& storage, const LayoutAuthority expected);
// Caller holds the mutex of storage.authority_state through the complete
// operation whose authority is being checked, including publication if any.
[[nodiscard]] bool prepared_authority_current_locked(const PreparedTextStorage& storage, const LayoutAuthority expected) noexcept;
[[nodiscard]] PreparedTextMetrics prepared_device_metrics(const FontSpec font, const double scale);
// Opens and checks the bank's typefaces (open_bank_typefaces):
// incompatible_font when a face fails, resource_failure when memory runs out.
[[nodiscard]] PreparedTextStatus validate_prepared_fonts(PreparedFontBank& bank);

} // namespace gui_forms::detail

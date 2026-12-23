#pragma once

#include "../../../core/resources/fonts/codepoint_coverage.hpp"
#include "../../../core/text/shaping/shaped_text_geometry.hpp"
#include "gui_forms/typography.hpp"
#include "gui_forms/types.hpp"

#if defined(GUI_FORMS_TEXT_LAYOUT_DIAGNOSTICS)
#include "text_layout_diagnostics.hpp"
#endif

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include "gui_forms/allocation/library_memory/library_containers.hpp"
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::render::text {

class BoundedShapeWorkspace;
class ReusableShapeWorkspace;

// One shaping, in run scope: its arrays go with the executor that shaped it,
// which is the only one that reads it.
struct ShapedFontRun final {
    FontFaceId face{};
    Utf8Range source_range{};
#if defined(GUI_FORMS_TEXT_LAYOUT_GEOMETRY_TRACE)
    bool diagnostic_rtl{};
#endif
    LibraryVector<ShapedGlyph> glyphs{};
};

struct ShapedText final {
    LibraryVector<ShapedFontRun> runs{};
    double width{};
    double height{};
    double ascent{};
    double descent{};
    std::size_t missing_clusters{};
    bool missing_primary_face{};
};

// The encoded font a registered face was opened from. A rasterizer draws it
// through the program's typeface of these bytes (program_typeface), at its
// own size, while owner lives.
struct FontFaceSource final {
    std::span<const std::byte> bytes{};
    std::shared_ptr<const void> owner{};
    std::uint32_t face_index{};
    // The family the face was registered for (zero for a role or fallback
    // face): a rasterizer quarantines an application family whose glyphs it
    // cannot draw.
    FontFamilyId family{};
};

// The encoded font a lazily registered face opens from; `owner` keeps `bytes` alive. Empty
// bytes mean the face could not be loaded.
struct LazyFaceBytes final {
    std::span<const std::byte> bytes{};
    std::shared_ptr<const void> owner{};
    // With no bytes: the face may arrive later (a page fetch that failed for
    // now), so the engine keeps the loader and asks again the next time text
    // needs the face. Without it, empty bytes mean the face never opens.
    bool retry_later{};
};
using LazyFaceLoader = std::function<LazyFaceBytes()>;

struct ShapeStorageLimits final {
    std::size_t input_bytes{16'384};
    std::size_t runs{16'384};
    std::size_t glyphs{65'536};
    std::size_t output_bytes{8U * 1024U * 1024U};
    std::size_t workspace_bytes{16U * 1024U * 1024U};
};

struct PrimaryLineMetrics final {
    FontFaceId face{};
    double ascent_device{};
    double descent_device{};
    double line_gap_device{};
};

// Private portable text engine over STXlib's shaper (stxlib::glyphs). It owns
// every encoded face and never consults a host font catalog. The renderer
// maps returned face IDs to its own private raster objects; STXlib objects
// never cross this boundary. Shaping matches HarfBuzz 14.6 for a FreeType
// font at the same size, unhinted, for the scripts STXlib shapes; Arabic and
// the Indic scripts are drawn unshaped (stxlib/glyph_shape.hpp).
//
// Memory. An engine belongs to one executor and no two threads share one, so
// it and its tables are run scope: a sub-surface's engine is made on the
// window's thread, handed to the run and never read after the run is killed.
// What outlives an engine is the encoded copy of a font it was given as a
// span: the program's table of typefaces finds a font by its bytes' address
// (program_typeface), so the copy is the process heap's.
class TextShapeEngine final : public LibraryAllocated {
public:
    TextShapeEngine();
    ~TextShapeEngine();
    TextShapeEngine(const TextShapeEngine&) = delete;
    TextShapeEngine& operator=(const TextShapeEngine&) = delete;
    TextShapeEngine(TextShapeEngine&&) = delete;
    TextShapeEngine& operator=(TextShapeEngine&&) = delete;
    // Before registering faces, preallocate a finite record table and omit
    // copied family labels (prepared glyph consumers do not use them). Returns
    // requested first-party persistent bytes, excluding shared encoded owners
    // and opaque FT/HB allocations. No subsequent table growth is admitted.
    [[nodiscard]] std::size_t configure_bounded_registration(std::size_t face_limit, std::size_t byte_limit);

    // An independent copy of `encoded`, kept by the face and its typeface.
    [[nodiscard]] std::optional<FontFaceId> register_typeface(
        FontRole role, std::uint16_t weight, bool italic,
        std::span<const std::byte> encoded, std::uint32_t face_index = 0U);
    // A fallback face participates after all faces registered for the
    // requested role, without duplicating its encoded bytes per role.
    [[nodiscard]] std::optional<FontFaceId> register_fallback_typeface(
        std::uint16_t weight, bool italic,
        std::span<const std::byte> encoded, std::uint32_t face_index = 0U);
    // Copies nothing: the owner keeps the immutable span alive, a file
    // mapping included, so the shaper, the rasterizer and every window share
    // one font.
    [[nodiscard]] std::optional<FontFaceId> register_owned_typeface(
        std::optional<FontRole> role, std::uint16_t weight, bool italic,
        std::span<const std::byte> encoded, std::shared_ptr<const void> owner,
        std::uint32_t face_index = 0U);
    // A fallback face that is loaded and opened only when a cluster first needs it: when no
    // face before it covers the cluster and `coverage` does. `coverage` must be exactly the
    // scalars the face's Unicode charmap maps to a glyph, as the bundled coverage tables are,
    // so selection is the same as with the face opened at registration; it must outlive the
    // engine. `load` runs on the shaping thread, at most once unless it throws; a face whose
    // bytes are empty or do not open covers nothing from then on.
    [[nodiscard]] std::optional<FontFaceId> register_lazy_fallback_typeface(
        std::uint16_t weight, bool italic, std::span<const gui_forms::detail::CodepointRange> coverage,
        LazyFaceLoader load);
    // A face of the family `family` (a FontFamilyId the registry has, never zero), loaded and
    // opened the first time text whose family order (font_family_order: FontSpec::family, then
    // its stack's) lists the family. Such text prefers it over every role face, its family's
    // face nearest the weight and slant first; it takes no part in other text. Fallback
    // through the role's faces and the fallback faces still covers what it lacks. `load` runs
    // on the shaping thread, at most once unless it throws; a face that does not open is left
    // out from then on. Refused by a bounded engine (configure_bounded_registration).
    [[nodiscard]] std::optional<FontFaceId> register_lazy_family_typeface(
        FontFamilyId family, std::uint16_t weight, bool italic, LazyFaceLoader load);
    // An open face of `family`, as register_owned_typeface takes bytes and their owner, taking
    // part as register_lazy_family_typeface's faces do. Admitted by a bounded engine: prepared
    // text's font banks register their family faces this way.
    [[nodiscard]] std::optional<FontFaceId> register_owned_family_typeface(
        FontFamilyId family, std::uint16_t weight, bool italic, std::span<const std::byte> encoded,
        std::shared_ptr<const void> owner, std::uint32_t face_index = 0U);
    // Marks the fallback face `id` as drawn first for text in `language`
    // (FontSpec::language): such text tries it before the other fallback
    // faces. False, changing nothing, for an unknown ID or a role or family
    // face. Confined to the engine's executor, as registration is.
    [[nodiscard]] bool set_face_language(FontFaceId id, TextLanguage language) noexcept;
    // Faces opened so far: eager faces and lazy faces that have been needed.
    [[nodiscard]] std::size_t opened_face_count() const noexcept;
    // Native setup/allocation failures throw; a call-owned partial result never
    // becomes a successful return. Callers retain old state until return succeeds.
    [[nodiscard]] ShapedText shape(std::string_view utf8, FontSpec font);
    // The first family of the font's order with a face: its face nearest the
    // weight and slant. Otherwise exact role/weight/italic only, first registered matching primary. No
    // fallback or text shaping. The face's sized line metrics at the same
    // 26.6 size as shape; the caller confines the engine to its executor.
    // Nullopt means no exact primary. An invalid font throws.
    [[nodiscard]] std::optional<PrimaryLineMetrics> primary_line_metrics(const FontSpec font);
    // Throws length_error before a controlled allocation would exceed limits;
    // invalid input and native/resource failures also throw. The caller's old
    // owner survives until it explicitly adopts the complete returned owner.
    [[nodiscard]] std::unique_ptr<BoundedShapedText> shape_bounded(
        std::string_view utf8, FontSpec font, ShapeStorageLimits limits);
    // Private experiment: requires bounded font registration. Prepare explicitly
    // before repeated calls; includes engine records and simultaneous replacement.
    void prepare_workspace(BoundedShapeWorkspace& workspace, const ShapeStorageLimits& limits);
    // No scratch growth. Input is borrowed only until return and must not alias
    // workspace arrays. Returned arrays own exact active counts independently.
    // output_bytes is remaining aggregate allowance, already excluding retained
    // old outputs/input/row metadata. Failures preserve caller-owned old output.
    [[nodiscard]] std::unique_ptr<BoundedShapedText> shape_with_workspace(
        std::string_view utf8, FontSpec font, const ShapeStorageLimits& limits,
        BoundedShapeWorkspace& workspace);
    [[nodiscard]] ResolvedTextLayout resolve(std::string_view utf8,
                                             FontSpec font);
    // A reusable workspace for shape_in_workspace, of no capacity until
    // reserved (gui_forms::ShapingWorkspace::reserve). It answers to this
    // engine only. Needs no bounded registration.
    [[nodiscard]] std::unique_ptr<ReusableShapeWorkspace> create_reusable_workspace() const;
    // TextMetricsProvider::shape_in_workspace_utf8's contract: one shaping
    // of `utf8` into `workspace`, the shaping shape() does (the same faces,
    // grapheme clusters, bidi runs and glyph positions), answered with the
    // extent resolve() reports. It allocates nothing once the workspace
    // holds utf8.size() bytes, except what STXlib does on its own (a face's
    // shaper, its plans and its working buffer are made at its first use and
    // kept), the first loading of a lazy face, and the growth of the
    // workspace's bidi analysis to the largest paragraph it has held (counted
    // in bytes under text_layout; it is reused, so a text it has held before,
    // or a smaller one of the same form, grows nothing). The status is
    // invalid_request, with no shaping kept, for a workspace of another
    // engine or too small, invalid UTF-8, an invalid font, or more runs or
    // glyphs than the workspace stages. Native
    // failures throw, as shape() does, with no shaping kept.
    [[nodiscard]] TextExtent shape_in_workspace(std::string_view utf8, FontSpec font,
                                                ReusableShapeWorkspace& workspace);
    // This engine's identity and current face table (GlyphSource): the
    // source of what shape_in_workspace shapes now.
    [[nodiscard]] GlyphSource glyph_source() const noexcept;
    // UAX #14 line-break opportunities (stxlib::textlayout, Unicode 18.0.0,
    // no tailoring; CJ is NS), one per input byte, under
    // TextMetricsProvider::fill_line_break_opportunities_utf8's contract.
    // Returns exact, or invalid_request with `opportunities` unchanged. It
    // reads no face and allocates nothing.
    [[nodiscard]] static TextResolutionStatus fill_line_break_opportunities_utf8(
        std::string_view utf8, std::span<LineBreakOpportunity> opportunities) noexcept;
    // TextMetricsProvider::fill_cluster_advances_utf8's contract, from one
    // shape(): each glyph's advance (letter spacing included, as shape
    // places it) added at its cluster's first byte. Returns exact, the
    // resolution's missing-face status, or invalid_request with `advances`
    // unchanged. Shaping allocates its glyph records, as shape() does.
    [[nodiscard]] TextResolutionStatus fill_cluster_advances_utf8(
        std::string_view utf8, FontSpec font, std::span<double> advances);
    [[nodiscard]] std::size_t face_count() const noexcept;
    // Advances whenever the faces text may shape with change: a face added,
    // a lazy face opened or given up, a face given a language. A cache of
    // shaped text or of its layout holds while this is unchanged (a lazy
    // face that opens leaves face_count as it was).
    [[nodiscard]] std::uint64_t face_revision() const noexcept;
    // Nullopt for an unknown ID. Registered faces are never removed, so the
    // span stays valid while the returned owner is held.
    [[nodiscard]] std::optional<FontFaceSource> face_source(FontFaceId id) const;
#if defined(GUI_FORMS_TEXT_LAYOUT_DIAGNOSTICS)
    [[nodiscard]] TextLayoutDiagnostics diagnostics() const noexcept;
    // Executor-confined, consumed at the named point/run. An unreached point
    // remains armed until replaced; none explicitly disarms it.
    void set_diagnostic_failure(TextLayoutFailure failure, std::uint64_t run);
#endif

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace gui_forms::render::text

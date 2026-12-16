#pragma once

#include "svg_baseline.hpp"
#include "../../failure/proven_calls.hpp"
#include "stx_fontpack/loader.hpp"
#include "../fonts/bundled_font_set.hpp"
#include "../fonts/program_typefaces.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "stx_svg/reader.hpp"
#include "stxlib/casts.hpp"
#include "stxlib/glyph_shape.hpp"
#include "stxlib/math.hpp"
#include "stxlib/pages.hpp"
#include <cstring>
#include <cmath>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

// A reader's workspace. The temporary vectors are STX-owned, reused across
// spans and both walks. The drawing retains only ordinary path geometry.
// Font bytes outlive the face, which outlives every borrowed fitted glyph.
//
// The font input is the read's (VectorText), and its outcome does not
// depend on process state: `supplied` opens the one face it is given;
// `bundled` takes a face from the active host's sealed set when it holds
// that face and from the embedded pack otherwise. Both are the compiled
// manifest's faces (the sealed set checks each face's SHA-256 against the
// manifest, the pack its size and CRC-32C), so a read gives the same
// outlines before and after a host opens its fonts.
class SvgOutliner final : public stx_svg::TextSource {
public:
    // `supplied` is borrowed for the outliner's life; read for
    // VectorText::supplied only.
    SvgOutliner(VectorText text, std::span<const std::byte> supplied) noexcept
        : text_(text), supplied_(supplied) {}
    [[nodiscard]] bool seen() const noexcept { return seen_; }

    // stx_svg calls this noexcept: the declared exception edge
    // (tools/exception_edges.toml, svg_text_source) where a font's
    // allocation refusal ends as this run's failure, the run then counted
    // as skipped text.
    bool outline(std::string_view utf8, const stx_svg::TextStyle& style,
                 stx_svg::TextOutline& result) noexcept override {
        seen_ = true;
        if (utf8.size() > 1048576U || !decode(utf8, style)) { return false; }
        try {
            if (!select(style)) { return false; }
        } catch (const std::exception&) {
            return false;
        }
        // The style's single-precision values, widened once.
        const double font_size = static_cast<double>(style.size);
        const double spacing = static_cast<double>(style.spacing);
        const double word_spacing = static_cast<double>(style.word_spacing);
        const double target_length = static_cast<double>(style.target_length);
        const double start_offset = static_cast<double>(style.start_offset);
        const double text_anchor = static_cast<double>(style.anchor);
        const std::int64_t size = std::max<std::int64_t>(1, std::llround(font_size * 64.0));
        stxlib::glyphs::TextRun run{};
        run.characters = characters_.view();
        run.size = size;
        run.direction = style.rtl ? stxlib::glyphs::TextDirection::right_to_left :
                                    stxlib::glyphs::TextDirection::left_to_right;
        // Explicit per-character positions suppress optional ligatures.
        const stxlib::glyphs::TextFeature separate{stxlib::glyphs::text_tag('l','i','g','a'), 0};
        if (!style.positions.empty()) { run.features = stxlib::View<stxlib::glyphs::TextFeature>(&separate, 1); }
        if (shaper_.shape(run, glyphs_).failed()) { return false; }
        verbs_.clear();
        points_.clear();
        double scale = 1;
        double extra = 0;
        const bool curved = !style.baseline.empty();
        double path_start = 0;
        if (curved && !baseline_.prepare(style)) { return false; }
        if ((target_length > 0 || curved) && !glyphs_.empty()) {
            double natural = 0;
            std::uint32_t clusters = 0;
            // A cluster starts at the first glyph and wherever the cluster
            // differs from the glyph before.
            bool first = true;
            std::uint32_t before = 0;
            for (const stxlib::glyphs::ShapedGlyph& glyph : glyphs_) {
                natural += glyph.x_advance / 64.0;
                if (first || glyph.cluster != before) {
                    if (glyph.cluster >= characters_.count()) { return false; }
                    if (characters_[glyph.cluster] == 32) { natural += word_spacing; }
                    ++clusters;
                }
                first = false;
                before = glyph.cluster;
            }
            natural += (clusters - 1U) * spacing;
            if (target_length > 0 && style.stretch && natural > 0) {
                scale = target_length / natural;
            } else if (target_length > 0 && clusters > 1) {
                extra = (target_length - natural) / (clusters - 1U);
            }
            const double anchor = style.rtl ? 1.0 - text_anchor : text_anchor;
            path_start = start_offset * (style.offset_fraction ? baseline_.length() : 1.0) -
                         anchor * (natural + extra * (clusters - 1U)) * scale;
        }
        double cosine = 1;
        double sine = 0;
        if (style.rotation != 0.0F) {
            stxlib::math::sincosd(static_cast<double>(style.rotation), sine, cosine);
        }
        double advance = 0;
        double baseline = 0;
        std::uint32_t prior = 0;
        bool leading = true;
        for (const stxlib::glyphs::ShapedGlyph& glyph : glyphs_) {
            if (glyph.glyph == 0 || glyph.cluster >= characters_.count()) { return false; }
            const bool starts_cluster = leading || glyph.cluster != prior;
            if (!leading && starts_cluster) { advance += spacing + extra; }
            if (glyph.cluster < style.positions.size() && starts_cluster) {
                const stx_svg::TextPosition& place = style.positions[glyph.cluster];
                const double place_x = static_cast<double>(place.x);
                const double place_y = static_cast<double>(place.y);
                advance = place.absolute_x ? place_x : advance + place_x;
                baseline = place.absolute_y ? place_y : baseline + place_y;
                if (place.rotated) {
                    stxlib::math::sincosd(static_cast<double>(place.rotation), sine, cosine);
                }
            }
            stxlib::glyphs::FittedGlyph fitted{};
            if (face_.fitted(glyph.glyph, size, stxlib::glyphs::Fit::none, fitted).failed()) { return false; }
            const double dx = scale * glyph.x_offset / 64.0;
            const double dy = baseline - glyph.y_offset / 64.0;
            if (curved) {
                Point middle{};
                Point tangent{};
                const double half = scale * glyph.x_advance / 128.0;
                if (baseline_.sample(path_start + scale * advance + half, middle, tangent)) {
                    const double x = middle.x + tangent.x * (dx - half) - tangent.y * dy;
                    const double y = middle.y + tangent.y * (dx - half) + tangent.x * dy;
                    if (!append(fitted.outline, x, y, scale, tangent.x * cosine - tangent.y * sine,
                                tangent.y * cosine + tangent.x * sine)) { return false; }
                }
            } else if (!append(fitted.outline, scale * advance + dx, dy, scale, cosine, sine)) {
                return false;
            }
            advance += glyph.x_advance / 64.0;
            if (characters_[glyph.cluster] == 32 && starts_cluster) {
                advance += word_spacing;
            }
            prior = glyph.cluster;
            leading = false;
        }
        result.verbs = {verbs_.view().data(), verbs_.count()};
        result.points = {points_.view().data(), points_.count()};
        result.advance = static_cast<float>(advance * scale);
        return true;
    }

private:
    bool decode(std::string_view utf8, const stx_svg::TextStyle& style) noexcept {
        characters_.clear();
        if (characters_.reserve(utf8.size() + 1U).failed()) { return false; }
        bool space = style.leading_space;
        for (std::size_t at = 0; at < utf8.size();) {
            const Utf8ScalarDecode decoded = decode_utf8_scalar(utf8, Utf8Offset(at));
            if (!decoded.valid || decoded.length == 0) { return false; }
            at += decoded.length;
            std::uint32_t scalar = static_cast<std::uint32_t>(decoded.scalar);
            if (scalar == 9 || scalar == 10 || scalar == 13 || scalar == 32) {
                if (!style.preserve) {
                    space = true;
                    continue;
                }
                scalar = 32;
            }
            if (space && characters_.push(32U).failed()) { return false; }
            space = false;
            if (characters_.push_copy(scalar).failed()) { return false; }
        }
        return true;
    }

    // lifetimebound: none, the file names are the static font records
    static std::string_view file_for(const stx_svg::TextStyle& style) noexcept {
        std::string_view names = style.family;
        const FontFamilyRecord* record = nullptr;
        while (!names.empty() && record == nullptr) {
            const std::size_t comma = names.find(',');
            std::string_view name = text_slice(names, 0U, comma);
            names = comma == std::string_view::npos ? std::string_view{} : text_slice(names, comma + 1U);
            const std::size_t first = name.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) { continue; }
            name = text_slice(name, first, name.find_last_not_of(" \t\r\n") - first + 1U);
            if (name.size() >= 2 && (name.front() == '\'' || name.front() == '"') && name.back() == name.front()) {
                name = text_slice(name, 1U, name.size() - 2U);
            } else if (const GenericFontFamily* generic = generic_font_family(name); generic != nullptr) {
                record = font_family_record((*generic).family);
                continue;
            }
            record = font_family_named(name);
        }
        if (record == nullptr) { record = font_family_record(carlito_font_family); }
        std::int32_t best = 3000;
        std::string_view file{};
        for (const FontFamilyFace& face : (*record).faces) {
            const std::int32_t distance =
                std::abs(static_cast<std::int32_t>(face.weight) - static_cast<std::int32_t>(style.weight)) +
                (style.italic == face.italic ? 0 : 1000);
            if (distance < best) {
                best = distance;
                file = face.file_name;
            }
        }
        return file;
    }

    // Where the host's sealed set lacks a face, or no host has opened
    // one, the immutable embedded pack supplies it. Keep decoded bytes on
    // the import, never in a global font registry.
    struct ImportFonts final : public LibraryAllocated {
        stx_fontpack::LoadedSet set{};
        ImportFonts() = default;
        ImportFonts(const ImportFonts&) = delete;
        ImportFonts& operator=(const ImportFonts&) = delete;
        ImportFonts(ImportFonts&&) = delete;
        ImportFonts& operator=(ImportFonts&&) = delete;
        ~ImportFonts() { stx_fontpack::set_release(set); }
    };

    bool embedded_face(std::string_view file, stxlib::glyphs::Face& next, stxlib::PageBlock& pages) {
        if (!import_) {
            std::unique_ptr<ImportFonts> fonts = std::make_unique<ImportFonts>();
            if (!stx_fontpack::set_open(bundled_font_pack(), stx_fontpack::standard_allocator(),
                                        stx_fontpack::serial_executor(), (*fonts).set)) { return false; }
            import_ = std::move(fonts);
        }
        const stx_fontpack::LoadedFont* const found = stx_fontpack::set_find_font((*import_).set, file);
        if (found == nullptr) { return false; }
        // The pack verified CRC-32C. Match the same manifest and sealing
        // requirements as BundledFontSet::seal_copy before parsing a face.
        bool verified = false;
        for (const BundledFaceRecord& entry : bundled_face_manifest()) {
            if (entry.file_name == file && entry.size_bytes == (*found).size) {
                verified = true;
                break;
            }
        }
        if (!verified || (*found).size == 0U || (*found).size > maximum_bundled_face_bytes) { return false; }
        stxlib::OperationResult<stxlib::PageBlock> made = stxlib::PageBlock::map((*found).size);
        if (made.failed()) { return false; }
        pages = std::move(made).take_value();
        std::memcpy(pages.writable().data(), (*found).data, pages.count());
        if (pages.seal().failed()) { return false; }
        const stxlib::View<std::uint8_t> bytes(stxlib::byte_view<const std::uint8_t>(pages.bytes().data()), pages.count());
        return !next.open(bytes, 0).failed();
    }

    // A face from the active host's sealed set, when it holds `file`.
    bool sealed_face(std::string_view file, stxlib::glyphs::Face& next) {
        if (!fonts_checked_) {
            fonts_ = active_svg_fonts();
            fonts_checked_ = true;
        }
        if (!fonts_) { return false; }
        const FontFaceLoad loaded = (*fonts_).face(file);
        const std::shared_ptr<const SealedFontFace>* const kept = loaded.face();
        if (kept == nullptr || !*kept) { return false; }
        const ProgramTypeface* const program = (**kept).typeface();
        return program != nullptr && !next.open((*program).typeface()).failed();
    }

    bool select(const stx_svg::TextStyle& style) {
        const bool supplied = text_ == VectorText::supplied;
        if (!supplied && text_ != VectorText::bundled) { return false; }
        const std::string_view file = supplied ? "supplied" : file_for(style);
        if (file == selected_ && !file.empty()) { return true; }
        stxlib::PageBlock pages{};
        stxlib::glyphs::Face next{};
        if (supplied) {
            if (supplied_.empty()) { return false; }
            const stxlib::View<std::uint8_t> bytes(stxlib::byte_view<const std::uint8_t>(supplied_.data()),
                                                   supplied_.size());
            if (next.open(bytes, 0).failed()) { return false; }
        } else if (!sealed_face(file, next) && !embedded_face(file, next, pages)) {
            return false;
        }
        stxlib::glyphs::Shaper shaping{};
        if (shaping.open(next.typeface()).failed()) { return false; }
        shaper_ = std::move(shaping);
        face_ = std::move(next);
        pages_ = std::move(pages);
        selected_ = file;
        return true;
    }

    // Outline points use 26.6 with positive y up. SVG uses positive y
    // down. Close every contour explicitly for strokes as well as fills.
    bool append(const stxlib::glyphs::Outline& outline, double x, double y, double scale,
                double cosine, double sine) noexcept {
        if (outline.segments.count() == 0) { return true; }
        if (outline.segments.count() > (4000000U - verbs_.count()) / 2U ||
            outline.points.count() > 12000000U - points_.count()) { return false; }
        bool opening = true;
        for (std::size_t segment_index = 0; segment_index < outline.segments.count(); ++segment_index) {
            const stxlib::glyphs::Segment segment = outline.segments[segment_index];
            if (!opening && segment == stxlib::glyphs::Segment::move &&
                verbs_.push(stx_svg::Verb::close).failed()) { return false; }
            if (verbs_.push(static_cast<stx_svg::Verb>(segment)).failed()) { return false; }
            opening = false;
        }
        if (verbs_.push(stx_svg::Verb::close).failed()) { return false; }
        const std::size_t start = points_.count();
        if (points_.resize(start + outline.points.count()).failed()) { return false; }
        stx_svg::Point* const output = points_.mutable_view().data() + start;
        const stxlib::glyphs::Point* const input = outline.points.data();
        const double xx = scale * cosine / 64.0;
        const double xy = sine / 64.0;
        const double yx = scale * sine / 64.0;
        const double yy = -cosine / 64.0;
        for (std::size_t point_index = 0; point_index < outline.points.count(); ++point_index) {
            const stxlib::glyphs::Point& source = input[point_index];
            output[point_index] = {static_cast<float>(x + xx * source.x + xy * source.y),
                                   static_cast<float>(y + yx * source.x + yy * source.y)};
        }
        return true;
    }

    VectorText text_{VectorText::bundled};
    std::span<const std::byte> supplied_;
    std::unique_ptr<ImportFonts> import_{};
    std::shared_ptr<BundledFontSet> fonts_{};
    bool fonts_checked_{};
    stxlib::PageBlock pages_{};
    stxlib::glyphs::Face face_{};
    stxlib::glyphs::Shaper shaper_{};
    stxlib::Vector<std::uint32_t> characters_{};
    stxlib::Vector<stxlib::glyphs::ShapedGlyph> glyphs_{};
    stxlib::Vector<stx_svg::Verb> verbs_{};
    stxlib::Vector<stx_svg::Point> points_{};
    std::string_view selected_{};
    SvgBaseline baseline_{};
    bool seen_{};
};

} // namespace gui_forms::detail

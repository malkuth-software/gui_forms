#pragma once

#include "svg_baseline.hpp"
#include "../../failure/proven_calls.hpp"
#include "stx_fontpack/loader.hpp"
#include "../fonts/bundled_font_set.hpp"
#include "../fonts/program_typefaces.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "stx_svg/reader.hpp"
#include "stxlib/casts.hpp"
#include "stxlib/glyph_shape.hpp"
#include "stxlib/math.hpp"
#include "stxlib/pages.hpp"
#include <cstring>
#include <cmath>

namespace gui_forms::detail {

// A reader's workspace. The temporary vectors are STX-owned, reused across
// spans and both walks. The drawing retains only ordinary path geometry.
// Font bytes outlive the face, which outlives every borrowed fitted glyph.
class SvgOutliner final : public stx_svg::TextSource {
public:
    explicit SvgOutliner(std::span<const std::byte> supplied, bool embedded) noexcept
        : supplied_(supplied), embedded_(embedded) {}
    [[nodiscard]] bool seen() const noexcept { return seen_; }

    bool outline(std::string_view utf8, const stx_svg::TextStyle& style,
                 stx_svg::TextOutline& result) noexcept override {
        seen_ = true;
        if (utf8.size() > 1048576U || !decode(utf8, style)) { return false; }
        try {
            if (!select(style)) { return false; }
        } catch (const std::exception&) {
            return false;
        }
        const std::int64_t size = std::max<std::int64_t>(1, std::llround(style.size * 64.0));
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
        if ((style.target_length > 0 || curved) && !glyphs_.empty()) {
            double natural = 0;
            unsigned clusters = 0;
            for (std::size_t i = 0; i < glyphs_.count(); ++i) {
                const stxlib::glyphs::ShapedGlyph& glyph = glyphs_[i];
                natural += glyph.x_advance / 64.0;
                if (i == 0 || glyph.cluster != glyphs_[i - 1].cluster) {
                    if (glyph.cluster >= characters_.count()) { return false; }
                    if (characters_[glyph.cluster] == 32) { natural += style.word_spacing; }
                    ++clusters;
                }
            }
            natural += (clusters - 1U) * static_cast<double>(style.spacing);
            if (style.target_length > 0 && style.stretch && natural > 0) {
                scale = style.target_length / natural;
            } else if (style.target_length > 0 && clusters > 1) {
                extra = (style.target_length - natural) / (clusters - 1U);
            }
            const double anchor = style.rtl ? 1.0 - style.anchor : style.anchor;
            path_start = style.start_offset * (style.offset_fraction ? baseline_.length() : 1.0) -
                         anchor * (natural + extra * (clusters - 1U)) * scale;
        }
        double cosine = 1, sine = 0;
        if (style.rotation != 0.0F) {
            stxlib::math::sincos(style.rotation * (3.141592653589793 / 180.0), sine, cosine);
        }
        double advance = 0;
        double baseline = 0;
        std::uint32_t prior = 0;
        for (std::size_t i = 0; i < glyphs_.count(); ++i) {
            const stxlib::glyphs::ShapedGlyph& glyph = glyphs_[i];
            if (glyph.glyph == 0 || glyph.cluster >= characters_.count()) { return false; }
            if (i != 0 && glyph.cluster != prior) { advance += style.spacing + extra; }
            if (glyph.cluster < style.positions.size() && (i == 0 || glyph.cluster != prior)) {
                const stx_svg::TextPosition& place = style.positions[glyph.cluster];
                advance = place.absolute_x ? place.x : advance + place.x;
                baseline = place.absolute_y ? place.y : baseline + place.y;
                if (place.rotated) {
                    stxlib::math::sincos(place.rotation * (3.141592653589793 / 180.0), sine, cosine);
                }
            }
            stxlib::glyphs::FittedGlyph fitted{};
            if (face_.fitted(glyph.glyph, size, stxlib::glyphs::Fit::none, fitted).failed()) { return false; }
            const double dx = scale * glyph.x_offset / 64.0;
            const double dy = baseline - glyph.y_offset / 64.0;
            if (curved) {
                Point middle{}, tangent{};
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
            if (characters_[glyph.cluster] == 32 && (i == 0 || glyph.cluster != prior)) {
                advance += style.word_spacing;
            }
            prior = glyph.cluster;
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

    static std::string_view file_for(const stx_svg::TextStyle& style) noexcept {
        std::string_view names = style.family;
        const FontFamilyRecord* record = nullptr;
        while (!names.empty() && !record) {
            const std::size_t comma = names.find(',');
            std::string_view name = text_slice(names, 0U, comma);
            names = comma == std::string_view::npos ? std::string_view{} : text_slice(names, comma + 1U);
            const std::size_t first = name.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) { continue; }
            name = text_slice(name, first, name.find_last_not_of(" \t\r\n") - first + 1U);
            if (name.size() >= 2 && (name.front() == '\'' || name.front() == '"') && name.back() == name.front()) {
                name = text_slice(name, 1U, name.size() - 2U);
            } else if (const GenericFontFamily* generic = generic_font_family(name)) {
                record = font_family_record((*generic).family);
                continue;
            }
            record = font_family_named(name);
        }
        if (!record) { record = font_family_record(carlito_font_family); }
        int best = 3000;
        std::string_view file{};
        for (const FontFamilyFace& face : (*record).faces) {
            const int distance = std::abs(static_cast<int>(face.weight) - style.weight) +
                                 (style.italic == face.italic ? 0 : 1000);
            if (distance < best) {
                best = distance;
                file = face.file_name;
            }
        }
        return file;
    }

    // Before host startup there is no sealed font set. The immutable
    // embedded pack can still supply a face to an explicit item import.
    // Keep decoded bytes on the import, never in a global font registry.
    struct ImportFonts final {
        stx_fontpack::LoadedSet set{};
        ImportFonts() = default;
        ImportFonts(const ImportFonts&) = delete;
        ImportFonts& operator=(const ImportFonts&) = delete;
        ~ImportFonts() { stx_fontpack::set_release(set); }
    };

    bool embedded_face(std::string_view file, stxlib::glyphs::Face& next, stxlib::PageBlock& pages) {
        if (!embedded_) { return false; }
        if (!import_) {
            std::unique_ptr<ImportFonts> fonts = std::make_unique<ImportFonts>();
            if (!stx_fontpack::set_open(bundled_font_pack(), stx_fontpack::standard_allocator(),
                                        stx_fontpack::serial_executor(), (*fonts).set)) { return false; }
            import_ = std::move(fonts);
        }
        const stx_fontpack::LoadedFont* const found = stx_fontpack::set_find_font((*import_).set, file);
        if (!found) { return false; }
        // The pack verified CRC-32C. Match the same manifest and sealing
        // requirements as BundledFontSet::seal_copy before parsing a face.
        bool verified = false;
        for (const BundledFaceRecord& entry : bundled_face_manifest()) {
            if (entry.file_name == file && entry.size_bytes == (*found).size) {
                verified = true;
                break;
            }
        }
        if (!verified || !(*found).size || (*found).size > maximum_bundled_face_bytes) { return false; }
        stxlib::OperationResult<stxlib::PageBlock> made = stxlib::PageBlock::map((*found).size);
        if (made.failed()) { return false; }
        pages = std::move(made).take_value();
        std::memcpy(pages.writable().data(), (*found).data, pages.count());
        if (pages.seal().failed()) { return false; }
        const stxlib::View<std::uint8_t> bytes(stxlib::byte_view<const std::uint8_t>(pages.bytes().data()), pages.count());
        return !next.open(bytes, 0).failed();
    }

    bool select(const stx_svg::TextStyle& style) {
        const std::string_view file = supplied_.empty() ? file_for(style) : "supplied";
        if (file == selected_ && !file.empty()) { return true; }
        stxlib::PageBlock pages{};
        stxlib::glyphs::Face next{};
        if (!supplied_.empty()) {
            const stxlib::View<std::uint8_t> bytes(stxlib::byte_view<const std::uint8_t>(supplied_.data()),
                                                   supplied_.size());
            if (next.open(bytes, 0).failed()) { return false; }
        } else {
            if (!fonts_) { fonts_ = active_svg_fonts(); }
            if (!fonts_) {
                if (!embedded_face(file, next, pages)) { return false; }
            } else {
                const FontFaceLoad loaded = (*fonts_).face(file);
                const std::shared_ptr<const SealedFontFace>* kept = loaded.face();
                if (!kept || !*kept) { return false; }
                const ProgramTypeface* program = (**kept).typeface();
                if (!program || next.open((*program).typeface()).failed()) { return false; }
            }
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
        for (std::size_t i = 0; i < outline.segments.count(); ++i) {
            const stxlib::glyphs::Segment segment = outline.segments[i];
            if (i != 0 && segment == stxlib::glyphs::Segment::move &&
                verbs_.push(stx_svg::Verb::close).failed()) { return false; }
            if (verbs_.push(static_cast<stx_svg::Verb>(segment)).failed()) { return false; }
        }
        if (verbs_.push(stx_svg::Verb::close).failed()) { return false; }
        const std::size_t start = points_.count();
        if (points_.resize(start + outline.points.count()).failed()) { return false; }
        stx_svg::Point* const output = points_.mutable_view().data() + start;
        const stxlib::glyphs::Point* const input = outline.points.data();
        const double xx = scale * cosine / 64.0, xy = sine / 64.0;
        const double yx = scale * sine / 64.0, yy = -cosine / 64.0;
        for (std::size_t i = 0; i < outline.points.count(); ++i) {
            output[i] = {static_cast<float>(x + xx * input[i].x + xy * input[i].y),
                         static_cast<float>(y + yx * input[i].x + yy * input[i].y)};
        }
        return true;
    }

    std::span<const std::byte> supplied_;
    bool embedded_{};
    std::unique_ptr<ImportFonts> import_{};
    std::shared_ptr<BundledFontSet> fonts_{};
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

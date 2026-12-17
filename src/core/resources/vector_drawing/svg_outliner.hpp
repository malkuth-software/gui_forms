#pragma once

#include "svg_baseline.hpp"
#include "../../failure/proven_calls.hpp"
#include "stx_fontpack/loader.hpp"
#include "../fonts/bundled_font_set.hpp"
#include "../fonts/program_typefaces.hpp"
#include "gui_forms/resources/vector_drawing/vector_drawing.hpp"
#include "gui_forms/text/types/text_types.hpp"
#include "gui_forms/typography/font_families/font_families.hpp"
#include "stxlib/rounding.hpp"
#include "stx_svg/reader.hpp"
#include "stxlib/casts.hpp"
#include "stxlib/font_file.hpp"
#include "stxlib/glyph_shape.hpp"
#include "stxlib/math.hpp"
#include "stxlib/pages.hpp"
#include "stxlib/text.hpp"
#include "stxlib/textlayout.hpp"
#include "../fonts/codepoint_coverage.hpp"
#include <array>
#include <cstring>
#include <cmath>
#include <optional>
#include "gui_forms/allocation/library_memory/library_memory.hpp"

namespace gui_forms::detail {

// A reader's workspace. The temporary vectors are STX-owned, reused across
// runs and every walk. The drawing retains only ordinary path geometry.
// Font bytes outlive the face, which outlives every borrowed fitted glyph.
//
// The font input is the read's (VectorText), and its outcome does not
// depend on process state: `supplied` opens the one face it is given;
// `bundled` takes a face from the active host's sealed set when it holds
// that face and from the embedded pack otherwise. Both are the compiled
// manifest's faces (the sealed set checks each face's SHA-256 against the
// manifest, the pack its size and CRC-32C), so a read gives the same
// outlines before and after a host opens its fonts.
//
// A run is shaped as the GUI.Forms text engine shapes a line, with the
// same STXlib pieces: the run's bidi levels and visual runs from
// stxlib::textlayout (UAX #9, the base direction from the style), then,
// inside each visual run, runs of one face, each shaped by STXlib's
// shaper in its direction. A character takes the primary face (the
// family, weight and slant the style names) when that face maps it, else
// the first bundled fallback face in the engine's fallback order that
// covers it (bundled_face_coverage, the engine's own test); a joiner,
// variation selector or combining mark stays with the face before it, and
// a character no face covers draws the primary face's missing glyph. A
// supplied face is the only face: it has no fallback. The text's language
// (xml:lang) is the shaper's language system and puts the faces drawn
// for it first in fallback. A run the reader has ordered (its bidi
// resolved over the whole chunk or line, TextStyle::ordered) is shaped
// as one run in its direction; levels() gives the reader those levels.
// Vertical text and glyph orientations turn each glyph about its em box's
// centre on the line.
class SvgOutliner final : public stx_svg::TextSource {
public:
    // `supplied` is borrowed for the outliner's life; read for
    // VectorText::supplied only.
    SvgOutliner(VectorText text, std::span<const std::byte> supplied) noexcept
        : text_(text), supplied_(supplied) {}
    [[nodiscard]] bool seen() const noexcept { return seen_; }

    // A run stx_svg draws in one of the drawing's SVG fonts: the drawing
    // has text though no run reached outline().
    void font_run(std::string_view utf8) noexcept override {
        static_cast<void>(utf8);
        seen_ = true;
    }

    // stx_svg calls this noexcept: the declared exception edge
    // (tools/exception_edges.toml, svg_text_source) where a font's
    // allocation refusal ends as this run's failure, the run then counted
    // as skipped text.
    bool outline(std::string_view utf8, const stx_svg::TextStyle& style,
                 stx_svg::TextOutline& result) noexcept override {
        seen_ = true;
        if (utf8.size() > 1048576U || !decode(utf8)) { return false; }
        const std::uint32_t language = language_tag(style.language);
        std::size_t primary = no_slot;
        try {
            primary = text_ == VectorText::supplied ? face_slot("supplied") : face_slot(file_for(style));
            if (primary == no_slot || !assign_faces(primary, language)) { return false; }
        } catch (const std::exception&) {
            return false;
        }
        // The style's single-precision values, widened once.
        const double font_size = static_cast<double>(style.size);
        const double spacing = static_cast<double>(style.spacing);
        const double word_spacing = static_cast<double>(style.word_spacing);
        const double scale = style.scale > 0.0F ? static_cast<double>(style.scale) : 1.0;
        const double raised = static_cast<double>(style.baseline_shift);
        const std::int64_t size = std::max<std::int64_t>(1, stxlib::round_to_i64_saturated(font_size * 64.0));
        const Metrics metrics = metrics_of(primary, font_size);
        // Down is positive. Across a horizontal line, the chosen baseline
        // meets the run's origin, raised by baseline-shift; a vertical
        // line's glyphs centre on the origin's x, moved right by it.
        const double shift = style.vertical ? 0.0 : metrics.baseline_height(style.alignment) - raised;
        result = stx_svg::TextOutline{};
        result.ascent = static_cast<float>(metrics.ascent);
        result.descent = static_cast<float>(metrics.descent);
        if (characters_.count() == 0U) { return true; }
        if (!shape_visual_runs(style, size, language)) { return false; }
        verbs_.clear();
        points_.clear();
        lines_.clear();
        const bool curved = !style.path.empty();
        double path_start = 0;
        if (curved) {
            if (!baseline_.prepare(style)) { return false; }
            const double start_offset = static_cast<double>(style.start_offset);
            path_start = start_offset * (style.offset_fraction ? baseline_.length() : 1.0) +
                         static_cast<double>(style.path_advance);
        }
        // The em box's centre below the baseline: a turned glyph turns
        // about it.
        const double box_middle = (metrics.descent - metrics.ascent) * 0.5;
        double cosine = 1;
        double sine = 0;
        // Along the line and across it.
        double advance = 0;
        double baseline = 0;
        std::uint32_t prior = 0;
        bool leading = true;
        for (const PlacedGlyph& placed : placed_) {
            const stxlib::glyphs::ShapedGlyph& glyph = placed.glyph;
            if (glyph.cluster >= characters_.count()) { return false; }
            const bool starts_cluster = leading || glyph.cluster != prior;
            if (!leading && starts_cluster) { advance += spacing; }
            if (glyph.cluster < style.positions.size() && starts_cluster) {
                const stx_svg::TextPosition& place = style.positions[glyph.cluster];
                advance += static_cast<double>(style.vertical ? place.y : place.x);
                baseline += static_cast<double>(style.vertical ? place.x : place.y);
                if (place.rotated) {
                    stxlib::math::sincosd(static_cast<double>(place.rotation), sine, cosine);
                }
            }
            FaceSlot& slot = slots_[placed.face];
            stxlib::glyphs::FittedGlyph fitted{};
            if (slot.face.fitted(glyph.glyph, size, stxlib::glyphs::Fit::none, fitted).failed()) { return false; }
            const double width = glyph.x_advance / 64.0;
            const std::int32_t turn = turn_of(style, characters_[glyph.cluster]);
            double extent = width;
            if (curved && (style.vertical || turn != 0)) {
                // Turned or vertical on a path: the em box's centre on the
                // path at its distance along it, moved across it (down, or
                // in vertical text right), the glyph turned with the path's
                // direction (in vertical text a quarter turn back from it).
                const bool sideways = turn == 90 || turn == 270;
                extent = (style.vertical != sideways) ? font_size : width;
                Point middle{};
                Point tangent{};
                if (baseline_.sample(path_start + scale * (advance + extent * 0.5), middle, tangent)) {
                    const double across = style.vertical ? baseline + raised : baseline + shift + box_middle;
                    const double normal_x = style.vertical ? tangent.y : -tangent.y;
                    const double normal_y = style.vertical ? -tangent.x : tangent.x;
                    const double centre_x = middle.x + normal_x * across;
                    const double centre_y = middle.y + normal_y * across;
                    const double path_cosine = style.vertical ? tangent.y : tangent.x;
                    const double path_sine = style.vertical ? -tangent.x : tangent.y;
                    double turn_sine = 0;
                    double turn_cosine = 1;
                    stxlib::math::sincosd(static_cast<double>(turn), turn_sine, turn_cosine);
                    const double own_cosine = turn_cosine * cosine - turn_sine * sine;
                    const double own_sine = turn_sine * cosine + turn_cosine * sine;
                    const double total_cosine = path_cosine * own_cosine - path_sine * own_sine;
                    const double total_sine = path_sine * own_cosine + path_cosine * own_sine;
                    const double glyph_x = width * 0.5;
                    const double glyph_y = box_middle;
                    const double origin_x = centre_x - (glyph_x * total_cosine - glyph_y * total_sine);
                    const double origin_y = centre_y - (glyph_x * total_sine + glyph_y * total_cosine);
                    if (!append(fitted.outline, origin_x, origin_y, 1.0, total_cosine, total_sine)) { return false; }
                }
            } else if (curved) {
                const double dx = scale * glyph.x_offset / 64.0;
                const double dy = baseline + shift - glyph.y_offset / 64.0;
                Point middle{};
                Point tangent{};
                const double half = scale * glyph.x_advance / 128.0;
                if (baseline_.sample(path_start + scale * advance + half, middle, tangent)) {
                    const double x = middle.x + tangent.x * (dx - half) - tangent.y * dy;
                    const double y = middle.y + tangent.y * (dx - half) + tangent.x * dy;
                    if (!append(fitted.outline, x, y, scale, tangent.x * cosine - tangent.y * sine,
                                tangent.y * cosine + tangent.x * sine)) { return false; }
                }
            } else if (!style.vertical && turn == 0) {
                const double dx = scale * glyph.x_offset / 64.0;
                const double dy = baseline + shift - glyph.y_offset / 64.0;
                if (!append(fitted.outline, scale * advance + dx, dy, scale, cosine, sine)) { return false; }
            } else {
                // A turned glyph (glyph orientation, or upright or turned in
                // vertical text): its em box's centre on the line's centre,
                // the box as long along the line as the glyph's advance or,
                // across its own line, the em.
                const bool sideways = turn == 90 || turn == 270;
                extent = (style.vertical != sideways) ? font_size : width;
                double turn_sine = 0;
                double turn_cosine = 1;
                stxlib::math::sincosd(static_cast<double>(turn), turn_sine, turn_cosine);
                const double along = scale * (advance + extent * 0.5);
                const double centre_x = style.vertical ? baseline + raised : along;
                const double centre_y = style.vertical ? along : baseline + shift + box_middle;
                const double glyph_x = width * 0.5;
                const double glyph_y = box_middle;
                const double origin_x = centre_x - (glyph_x * turn_cosine - glyph_y * turn_sine);
                const double origin_y = centre_y - (glyph_x * turn_sine + glyph_y * turn_cosine);
                const double total_cosine = turn_cosine * cosine - turn_sine * sine;
                const double total_sine = turn_sine * cosine + turn_cosine * sine;
                if (!append(fitted.outline, origin_x, origin_y, 1.0, total_cosine, total_sine)) { return false; }
            }
            advance += extent;
            if (characters_[glyph.cluster] == 32 && starts_cluster) {
                advance += word_spacing;
            }
            prior = glyph.cluster;
            leading = false;
        }
        // letter-spacing follows every character, the last as well.
        if (!leading) { advance += spacing; }
        if (!curved && style.decoration != 0U) {
            const bool decorated = style.vertical ? decorate_vertical(style.decoration, metrics, raised, advance * scale)
                                                  : decorate(style.decoration, metrics, shift, advance * scale);
            if (!decorated) { return false; }
        }
        result.verbs = {verbs_.view().data(), verbs_.count()};
        result.points = {points_.view().data(), points_.count()};
        result.lines = {lines_.view().data(), lines_.count()};
        result.advance = static_cast<float>(advance * scale);
        result.rise = static_cast<float>(baseline);
        return true;
    }

    // The bidi levels of a chunk's or a textArea's text (UAX #9 through
    // stxlib::textlayout, as the engine's lines), paragraph by paragraph.
    bool levels(std::string_view utf8, bool rtl, std::span<std::uint8_t> levels) noexcept override {
        seen_ = true;
        if (levels.size() != utf8.size()) { return false; }
        if (utf8.empty()) { return true; }
        const stxlib::OperationResult<stxlib::TextView> validated = stxlib::validate_utf8(utf8.data(), utf8.size());
        const stxlib::TextView* const view = validated.value();
        if (view == nullptr) { return false; }
        const stxlib::textlayout::BaseDirection direction =
            rtl ? stxlib::textlayout::BaseDirection::right_to_left : stxlib::textlayout::BaseDirection::left_to_right;
        std::size_t offset = 0;
        while (offset < utf8.size()) {
            if (stxlib::textlayout::analyse_paragraph(*view, offset, direction, paragraph_).failed()) { return false; }
            const std::size_t length = paragraph_.length();
            if (length == 0U || length > utf8.size() - offset) { return false; }
            const stxlib::View<std::uint8_t> found = paragraph_.levels();
            // index: length <= utf8.size() - offset, checked above; levels holds utf8.size().
            for (std::size_t index = 0; index < length; ++index) { levels[offset + index] = found[index]; }
            offset += length;
        }
        return true;
    }

private:
    static constexpr std::size_t no_slot = static_cast<std::size_t>(-1);

    // One shaped glyph and the slot of the face that drew it.
    struct PlacedGlyph final {
        stxlib::glyphs::ShapedGlyph glyph{};
        std::size_t face{0};
    };

    // An opened face: the bytes it reads (embedded faces only; a sealed
    // face's bytes are the host set's), the face and its shaper.
    // Destruction reverses declaration: the shaper, the face, the bytes.
    struct FaceSlot final {
        std::string_view file{};
        bool opened{};
        stxlib::PageBlock pages{};
        stxlib::glyphs::Face face{};
        stxlib::glyphs::Shaper shaper{};
    };

    // The primary face's numbers at the run's size, in user units (down
    // positive below the baseline, both positive).
    struct Metrics final {
        double size{16.0};
        double ascent{12.8};
        double descent{3.2};
        double x_height{8.0};
        // How far above the alphabetic baseline `baseline` lies.
        [[nodiscard]] double baseline_height(const stx_svg::TextBaseline baseline) const noexcept {
            double height = 0.0;
            switch (baseline) {
            case stx_svg::TextBaseline::alphabetic: height = 0.0; break;
            case stx_svg::TextBaseline::middle: height = x_height * 0.5; break;
            case stx_svg::TextBaseline::central: height = (ascent - descent) * 0.5; break;
            case stx_svg::TextBaseline::hanging: height = ascent * 0.8; break;
            case stx_svg::TextBaseline::mathematical: height = ascent * 0.5; break;
            case stx_svg::TextBaseline::ideographic: height = -descent; break;
            case stx_svg::TextBaseline::text_top: height = ascent; break;
            case stx_svg::TextBaseline::text_bottom: height = -descent; break;
            default: height = 0.0; break;
            }
            return height;
        }
    };

    bool decode(std::string_view utf8) noexcept {
        characters_.clear();
        if (characters_.reserve(utf8.size() + 1U).failed()) { return false; }
        for (std::size_t at = 0; at < utf8.size();) {
            const Utf8ScalarDecode decoded = decode_utf8_scalar(utf8, Utf8Offset(at));
            if (!decoded.valid || decoded.length == 0) { return false; }
            at += decoded.length;
            if (characters_.push_copy(static_cast<std::uint32_t>(decoded.scalar)).failed()) { return false; }
        }
        return true;
    }

    Metrics metrics_of(const std::size_t primary, const double font_size) const noexcept {
        Metrics metrics{};
        metrics.size = font_size;
        metrics.ascent = font_size * 0.8;
        metrics.descent = font_size * 0.2;
        metrics.x_height = font_size * 0.5;
        const stxlib::glyphs::Font* const font = slots_[primary].face.font();
        if (font == nullptr || (*font).units_per_em == 0U) { return metrics; }
        const double em = font_size / static_cast<double>((*font).units_per_em);
        metrics.ascent = static_cast<double>((*font).ascender) * em;
        metrics.descent = -static_cast<double>((*font).descender) * em;
        if ((*font).x_height > 0) { metrics.x_height = static_cast<double>((*font).x_height) * em; }
        return metrics;
    }

    // A character that joins the one before it (a joiner, a variation
    // selector, a combining mark) is drawn by that one's face.
    static bool joins_previous(const std::uint32_t scalar) noexcept {
        const bool joins = scalar == 0x200CU || scalar == 0x200DU || (scalar >= 0xFE00U && scalar <= 0xFE0FU) ||
                           (scalar >= 0xE0100U && scalar <= 0xE01EFU) || (scalar >= 0x0300U && scalar <= 0x036FU) ||
                           (scalar >= 0x1AB0U && scalar <= 0x1AFFU) || (scalar >= 0x20D0U && scalar <= 0x20FFU) ||
                           (scalar >= 0xFE20U && scalar <= 0xFE2FU);
        return joins;
    }

    // The OpenType language system of a BCP 47 tag (xml:lang), by its
    // language subtag (and for Chinese its script or region); 0 for none
    // or one not listed.
    static std::uint32_t language_tag(const std::string_view tag) noexcept {
        struct LanguageEntry final {
            std::string_view subtag;
            std::array<char, 4> system;
        };
        static constexpr std::array<LanguageEntry, 30> entries{{
            {"ja", {'J', 'A', 'N', ' '}}, {"ko", {'K', 'O', 'R', ' '}}, {"ar", {'A', 'R', 'A', ' '}},
            {"he", {'I', 'W', 'R', ' '}}, {"iw", {'I', 'W', 'R', ' '}}, {"fa", {'F', 'A', 'R', ' '}},
            {"ur", {'U', 'R', 'D', ' '}}, {"hi", {'H', 'I', 'N', ' '}}, {"bn", {'B', 'E', 'N', ' '}},
            {"pa", {'P', 'A', 'N', ' '}}, {"tr", {'T', 'R', 'K', ' '}}, {"az", {'A', 'Z', 'E', ' '}},
            {"ru", {'R', 'U', 'S', ' '}}, {"uk", {'U', 'K', 'R', ' '}}, {"el", {'E', 'L', 'L', ' '}},
            {"de", {'D', 'E', 'U', ' '}}, {"fr", {'F', 'R', 'A', ' '}}, {"es", {'E', 'S', 'P', ' '}},
            {"it", {'I', 'T', 'A', ' '}}, {"pt", {'P', 'T', 'G', ' '}}, {"nl", {'N', 'L', 'D', ' '}},
            {"pl", {'P', 'L', 'K', ' '}}, {"ro", {'R', 'O', 'M', ' '}}, {"sr", {'S', 'R', 'B', ' '}},
            {"mk", {'M', 'K', 'D', ' '}}, {"bg", {'B', 'G', 'R', ' '}}, {"vi", {'V', 'I', 'T', ' '}},
            {"th", {'T', 'H', 'A', ' '}}, {"ca", {'C', 'A', 'T', ' '}}, {"sv", {'S', 'V', 'E', ' '}},
        }};
        std::array<char, 16> lower{};
        std::size_t used = 0;
        for (const char character : tag) {
            if (used == lower.size()) { break; }
            const bool upper = character >= 'A' && character <= 'Z';
            lower[used] = upper ? static_cast<char>(character - 'A' + 'a') : (character == '_' ? '-' : character);
            ++used;
        }
        const std::string_view folded(lower.data(), used);
        const std::string_view subtag = text_slice(folded, 0U, folded.find('-'));
        if (subtag == "zh") {
            const bool hong_kong = folded.find("-hk") != std::string_view::npos ||
                                   folded.find("-mo") != std::string_view::npos;
            const bool traditional = folded.find("-hant") != std::string_view::npos ||
                                     folded.find("-tw") != std::string_view::npos;
            const TextLanguage chinese = hong_kong ? text_language('Z', 'H', 'H', ' ') :
                                         traditional ? text_language('Z', 'H', 'T', ' ') :
                                                       text_language('Z', 'H', 'S', ' ');
            return chinese.tag;
        }
        for (const LanguageEntry& entry : entries) {
            if (entry.subtag != subtag) { continue; }
            const TextLanguage language = text_language(entry.system[0], entry.system[1], entry.system[2],
                                                        entry.system[3]);
            return language.tag;
        }
        return 0U;
    }

    // A glyph's turn in degrees, clockwise: glyph-orientation-horizontal
    // on a horizontal line; on a vertical one glyph-orientation-vertical,
    // or for auto upright (0) for full-width and ideographic characters and
    // turned (90) for the rest (SVG 1.1 10.7.3).
    static std::int32_t turn_of(const stx_svg::TextStyle& style, const std::uint32_t scalar) noexcept {
        if (!style.vertical) { return style.horizontal_orientation; }
        if (style.vertical_orientation >= 0) { return style.vertical_orientation; }
        const bool wide = (scalar >= 0x1100U && scalar <= 0x115FU) || (scalar >= 0x2E80U && scalar <= 0xA4CFU) ||
                          (scalar >= 0xAC00U && scalar <= 0xD7A3U) || (scalar >= 0xF900U && scalar <= 0xFAFFU) ||
                          (scalar >= 0xFE30U && scalar <= 0xFE4FU) || (scalar >= 0xFF00U && scalar <= 0xFF60U) ||
                          (scalar >= 0xFFE0U && scalar <= 0xFFE6U) || (scalar >= 0x20000U && scalar <= 0x3FFFDU);
        return wide ? 0 : 90;
    }

    // The fallback face for `scalar`: the first bundled fallback face
    // drawn for the text's language whose coverage holds it, else the
    // first in the engine's order; no_slot for none.
    std::size_t fallback_for(const std::uint32_t scalar, const std::uint32_t language) {
        if (language != 0U) {
            for (const BundledFaceUse& use : bundled_face_uses()) {
                if (use.role.has_value() || use.required || use.language.tag != language) { continue; }
                const std::size_t slot = covering_slot(use, scalar);
                if (slot != no_slot) { return slot; }
            }
        }
        for (const BundledFaceUse& use : bundled_face_uses()) {
            if (use.role.has_value() || use.required) { continue; }
            const std::size_t slot = covering_slot(use, scalar);
            if (slot != no_slot) { return slot; }
        }
        return no_slot;
    }

    // `use`'s slot when its face maps `scalar`; no_slot otherwise.
    std::size_t covering_slot(const BundledFaceUse& use, const std::uint32_t scalar) {
        const std::optional<std::span<const CodepointRange>> coverage = bundled_face_coverage(use.file_name);
        if (coverage.has_value() && !coverage_contains(*coverage, static_cast<char32_t>(scalar))) { return no_slot; }
        const std::size_t slot = face_slot(use.file_name);
        if (slot == no_slot) { return no_slot; }
        const stxlib::glyphs::Font* const font = slots_[slot].face.font();
        if (font != nullptr && stxlib::glyphs::glyph_of(*font, scalar) != 0U) { return slot; }
        return no_slot;
    }

    // Each character's face (faces_).
    bool assign_faces(const std::size_t primary, const std::uint32_t language) {
        faces_.clear();
        if (faces_.reserve(characters_.count()).failed()) { return false; }
        const stxlib::glyphs::Font* const font = slots_[primary].face.font();
        std::size_t previous = primary;
        for (std::size_t index = 0; index < characters_.count(); ++index) {
            const std::uint32_t scalar = characters_[index];
            std::size_t face = primary;
            if (index != 0U && joins_previous(scalar)) {
                face = previous;
            } else if (text_ != VectorText::supplied && font != nullptr &&
                       stxlib::glyphs::glyph_of(*font, scalar) == 0U && scalar != 32U) {
                const std::size_t fallback = fallback_for(scalar, language);
                face = fallback == no_slot ? primary : fallback;
            }
            if (faces_.push_copy(face).failed()) { return false; }
            previous = face;
        }
        return true;
    }

    // The run's glyphs in visual order (placed_): the bidi analysis's
    // runs left to right (or, for a run the reader ordered, the run as one
    // in its direction), each cut into runs of one face, in visual order
    // too (an odd level's face runs from its logical end).
    bool shape_visual_runs(const stx_svg::TextStyle& style, const std::int64_t size,
                           const std::uint32_t language) noexcept {
        placed_.clear();
        clusters_.clear();
        if (clusters_.reserve(characters_.count()).failed()) { return false; }
        for (std::size_t index = 0; index < characters_.count(); ++index) {
            if (clusters_.push_copy(static_cast<std::uint32_t>(index)).failed()) { return false; }
        }
        const stxlib::View<std::uint32_t> characters(characters_.view().data(), characters_.count());
        const stxlib::textlayout::BaseDirection direction =
            style.rtl ? stxlib::textlayout::BaseDirection::right_to_left
                      : stxlib::textlayout::BaseDirection::left_to_right;
        stxlib::textlayout::BidiRun single{};
        single.offset = 0U;
        single.length = static_cast<std::uint32_t>(characters_.count());
        single.level = static_cast<std::uint8_t>(style.rtl ? 1U : 0U);
        if (!style.ordered) {
            if (stxlib::textlayout::analyse_paragraph(characters, 0U, direction, paragraph_).failed()) { return false; }
            // A paragraph separator inside a run ends the analysis early.
            if (static_cast<std::size_t>(paragraph_.length()) != characters_.count()) { return false; }
            if (stxlib::textlayout::analyse_line(paragraph_, 0U, characters_.count(), line_).failed()) { return false; }
        }
        // Explicit per-character positions suppress optional ligatures;
        // kerning: a length turns the face's kerning off.
        std::array<stxlib::glyphs::TextFeature, 2> features{};
        std::size_t feature_count = 0;
        if (!style.positions.empty()) {
            features[feature_count] = stxlib::glyphs::TextFeature{stxlib::glyphs::text_tag('l','i','g','a'), 0};
            ++feature_count;
        }
        if (!style.kerning) {
            features[feature_count] = stxlib::glyphs::TextFeature{stxlib::glyphs::text_tag('k','e','r','n'), 0};
            ++feature_count;
        }
        const stxlib::View<stxlib::textlayout::BidiRun> runs =
            style.ordered ? stxlib::View<stxlib::textlayout::BidiRun>(&single, 1) : line_.runs();
        for (std::size_t run_index = 0; run_index < runs.count(); ++run_index) {
            const stxlib::textlayout::BidiRun& run = runs[run_index];
            const bool rtl = (run.level & 1U) != 0U;
            const std::size_t begin = run.offset;
            const std::size_t end = static_cast<std::size_t>(run.offset) + run.length;
            if (end > characters_.count()) { return false; }
            // The face runs of [begin, end), visited in visual order.
            std::size_t cut = rtl ? end : begin;
            while (rtl ? cut > begin : cut < end) {
                std::size_t from = cut;
                std::size_t to = cut;
                if (rtl) {
                    from = cut - 1U;
                    // index: from > begin >= 0 and from < cut <= end, inside the run.
                    while (from > begin && faces_[from - 1U] == faces_[cut - 1U]) { --from; }
                    cut = from;
                } else {
                    while (to < end && faces_[to] == faces_[cut]) { ++to; }
                    cut = to;
                }
                const std::size_t face = faces_[from];
                stxlib::glyphs::TextRun shaped{};
                // index: begin <= from < to <= end <= characters_.count(), checked above.
                shaped.characters = stxlib::View<std::uint32_t>(characters_.view().data() + from, to - from);
                // index: as the line above: clusters_ parallels characters_.
                shaped.clusters = stxlib::View<std::uint32_t>(clusters_.view().data() + from, to - from);
                shaped.size = size;
                shaped.direction = rtl ? stxlib::glyphs::TextDirection::right_to_left :
                                         stxlib::glyphs::TextDirection::left_to_right;
                shaped.language = language;
                if (feature_count != 0U) {
                    shaped.features = stxlib::View<stxlib::glyphs::TextFeature>(features.data(), feature_count);
                }
                if (slots_[face].shaper.shape(shaped, glyphs_).failed()) { return false; }
                for (const stxlib::glyphs::ShapedGlyph& glyph : glyphs_) {
                    PlacedGlyph placed{};
                    placed.glyph = glyph;
                    placed.face = face;
                    if (placed_.push_copy(placed).failed()) { return false; }
                }
            }
        }
        return true;
    }

    // The run's decoration lines, from 0 to its advance: underline below
    // the baseline, overline at the ascent, line-through at half the
    // x-height, each a fourteenth of the size thick.
    bool decorate(const std::uint8_t decoration, const Metrics& metrics, const double shift, const double right) noexcept {
        const double thickness = metrics.size / 14.0;
        const double half = thickness * 0.5;
        if ((decoration & stx_svg::text_underline) != 0U) {
            const double middle = shift + metrics.size * 0.1;
            if (!push_line(right, middle - half, middle + half)) { return false; }
        }
        if ((decoration & stx_svg::text_overline) != 0U) {
            const double middle = shift - metrics.ascent;
            if (!push_line(right, middle - half, middle + half)) { return false; }
        }
        if ((decoration & stx_svg::text_line_through) != 0U) {
            const double middle = shift - metrics.x_height * 0.5;
            if (!push_line(right, middle - half, middle + half)) { return false; }
        }
        return true;
    }

    // The decoration lines of a vertical run, from 0 down to its advance:
    // underline left of the central baseline, overline right of it,
    // line-through on it (moved right by baseline-shift).
    bool decorate_vertical(const std::uint8_t decoration, const Metrics& metrics, const double raised,
                           const double bottom) noexcept {
        const double thickness = metrics.size / 14.0;
        const double half = thickness * 0.5;
        const double edge = metrics.size * 0.5;
        const std::array<std::uint8_t, 3> bits{stx_svg::text_underline, stx_svg::text_overline,
                                               stx_svg::text_line_through};
        const std::array<double, 3> middles{raised - edge, raised + edge, raised};
        for (std::size_t index = 0; index < bits.size(); ++index) {
            if ((decoration & bits[index]) == 0U) { continue; }
            stx_svg::Box line{};
            line.left = static_cast<float>(middles[index] - half);
            line.top = 0.0F;
            line.right = static_cast<float>(middles[index] + half);
            line.bottom = static_cast<float>(bottom);
            if (lines_.push_copy(line).failed()) { return false; }
        }
        return true;
    }

    bool push_line(const double right, const double top, const double bottom) noexcept {
        stx_svg::Box line{};
        line.left = 0.0F;
        line.top = static_cast<float>(top);
        line.right = static_cast<float>(right);
        line.bottom = static_cast<float>(bottom);
        return !lines_.push_copy(line).failed();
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

    // Whether the embedded pack holds `file`. A bundled read uses only
    // faces the pack holds, so a face a host's directory set holds and the
    // pack lacks cannot make a read differ by process state.
    bool packed(std::string_view file) {
        if (!pack_checked_) {
            pack_checked_ = true;
            std::unique_ptr<stx_fontpack::PackIndex> index = std::make_unique<stx_fontpack::PackIndex>();
            if (stx_fontpack::pack_open(bundled_font_pack(), *index)) { pack_index_ = std::move(index); }
        }
        if (!pack_index_) { return false; }
        for (std::uint32_t font = 0U; font < (*pack_index_).font_count; ++font) {
            const stx_fontpack::PackFont& entry = (*pack_index_).fonts[font];
            if (std::string_view(entry.name, entry.name_length) == file) { return true; }
        }
        return false;
    }

    // The slot holding `file`'s face, opened on first use ("supplied" for
    // the supplied face); no_slot when it does not open.
    std::size_t face_slot(std::string_view file) {
        for (std::size_t index = 0; index < slot_count_; ++index) {
            if (slots_[index].file == file) { return slots_[index].opened ? index : no_slot; }
        }
        if (file.empty() || slot_count_ == slots_.size()) { return no_slot; }
        FaceSlot& slot = slots_[slot_count_];
        slot.file = file;
        ++slot_count_;
        stxlib::PageBlock pages{};
        stxlib::glyphs::Face next{};
        if (text_ == VectorText::supplied) {
            if (supplied_.empty()) { return no_slot; }
            const stxlib::View<std::uint8_t> bytes(stxlib::byte_view<const std::uint8_t>(supplied_.data()),
                                                   supplied_.size());
            if (next.open(bytes, 0).failed()) { return no_slot; }
        } else if (text_ != VectorText::bundled || !packed(file) ||
                   (!sealed_face(file, next) && !embedded_face(file, next, pages))) {
            return no_slot;
        }
        stxlib::glyphs::Shaper shaping{};
        if (shaping.open(next.typeface()).failed()) { return no_slot; }
        slot.pages = std::move(pages);
        slot.face = std::move(next);
        slot.shaper = std::move(shaping);
        slot.opened = true;
        return slot_count_ - 1U;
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
    std::unique_ptr<stx_fontpack::PackIndex> pack_index_{};
    bool pack_checked_{};
    std::shared_ptr<BundledFontSet> fonts_{};
    bool fonts_checked_{};
    // Every face this read opened: the bundled set's faces (nineteen) or
    // the supplied one.
    std::array<FaceSlot, 24> slots_{};
    std::size_t slot_count_{};
    stxlib::Vector<std::uint32_t> characters_{};
    stxlib::Vector<std::uint32_t> clusters_{};
    stxlib::Vector<std::size_t> faces_{};
    stxlib::textlayout::Paragraph paragraph_{};
    stxlib::textlayout::Line line_{};
    stxlib::Vector<stxlib::glyphs::ShapedGlyph> glyphs_{};
    stxlib::Vector<PlacedGlyph> placed_{};
    stxlib::Vector<stx_svg::Verb> verbs_{};
    stxlib::Vector<stx_svg::Point> points_{};
    stxlib::Vector<stx_svg::Box> lines_{};
    SvgBaseline baseline_{};
    bool seen_{};
};

} // namespace gui_forms::detail

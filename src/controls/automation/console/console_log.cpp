#include "console_log.hpp"
#include "../../../core/failure/proven_calls.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gui_forms::automation {

namespace {

constexpr std::string_view call_mark = "call ";
constexpr std::string_view reply_mark = "‹ ";
constexpr std::string_view ellipsis = "…";
// A counters line (one JSON object, inspect's metrics) shows this much.
constexpr std::size_t maximum_counter_bytes = 96U;

// A timing line the console leaves out: the window settled, or a program
// tool replied without waiting on it.
bool quiet_timing(std::string_view line) noexcept {
    if (text_slice(line, 0U, 8U) != "frames: ") {
        return false;
    }
    const bool quiet = line.find("; idle after ") != std::string_view::npos ||
                       line.find("; replied after ") != std::string_view::npos;
    return quiet;
}


// One step of SplitMix64: a well-mixed 64-bit hash of `value`.
std::uint64_t mix(std::uint64_t value) noexcept {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

// A number in [0, 1) from 24 bits of `hash` at bit `shift`.
double unit(std::uint64_t hash, std::uint32_t shift) noexcept {
    const double fraction = static_cast<double>((hash >> shift) & 0xffffffULL) / 16777216.0;
    return fraction;
}

// `text` on one line: line breaks and tabs as spaces.
std::string one_line(std::string_view text) {
    std::string line{};
    for (const char character : text) {
        line += character == '\n' || character == '\r' || character == '\t' ? ' ' : character;
    }
    return line;
}

// The text's leading word ("drew", "ok:", "colours:"), up to its first
// space, as the instruction; the rest as the value. A first word longer
// than 48 bytes is not a word but a value, and so is all the text.
void split_lead(std::string_view text, std::vector<ConsoleSpan>& spans) {
    std::size_t space = text.find(' ');
    if (space == std::string_view::npos) {
        space = text.size();
    }
    if (space == 0U || space > 48U) {
        spans.push_back(ConsoleSpan{console_clip(text, ConsoleLog::maximum_value_bytes), ConsoleTone::value});
        return;
    }
    spans.push_back(ConsoleSpan{std::string(text.substr(0U, space)), ConsoleTone::instruction});
    if (space == text.size()) {
        return;
    }
    spans.push_back(
        ConsoleSpan{console_clip(text.substr(space), ConsoleLog::maximum_value_bytes), ConsoleTone::value});
}

// Whether `character` is one the console shows as the instruction wherever
// it stands: a bracket, brace, parenthesis or quote.
bool console_structural(char character) noexcept {
    const std::string_view marks = "[](){}'\"";
    const bool structural = marks.find(character) != std::string_view::npos;
    return structural;
}

// Whether `byte` begins a code point (it is not a UTF-8 continuation byte).
bool starts_code_point(char byte) noexcept {
    const bool starts = (static_cast<unsigned char>(byte) & 0xc0U) != 0x80U;
    return starts;
}

} // namespace

std::string console_clip(std::string_view text, std::size_t limit) {
    if (text.size() <= limit) {
        return std::string(text);
    }
    std::size_t cut = limit;
    while (cut > 0U && (static_cast<unsigned char>(text[cut]) & 0xc0U) == 0x80U) {
        --cut;
    }
    std::string clipped(text.substr(0U, cut));
    clipped += ellipsis;
    return clipped;
}

void ConsoleLog::append(std::vector<ConsoleSpan> spans) {
    const stxlib::ScopedLock lock(mutex_);
    if (serial_ == UINT64_MAX) {
        throw std::overflow_error("console line serial exhausted");
    }
    ConsoleLine line{};
    line.serial = serial_ + 1U;
    line.session = session_;
    line.spans = std::move(spans);
    lines_.append_or_throw(std::move(line));
    ++serial_;
}

void ConsoleLog::set_session(std::string label) {
    const stxlib::ScopedLock lock(mutex_);
    session_ = std::move(label);
}

// The "[label] " a labelled session's call line begins with, or nothing.
void ConsoleLog::label_span(std::vector<ConsoleSpan>& spans) const {
    const stxlib::ScopedLock lock(mutex_);
    if (session_.empty()) {
        return;
    }
    spans.push_back(ConsoleSpan{"[" + session_ + "] ", ConsoleTone::label});
}

void ConsoleLog::record_call(std::string_view tool, std::string_view arguments_json) {
    std::vector<ConsoleSpan> spans{};
    label_span(spans);
    spans.push_back(ConsoleSpan{std::string(call_mark) + std::string(tool), ConsoleTone::instruction});
    if (!arguments_json.empty() && arguments_json != "{}") {
        spans.push_back(ConsoleSpan{" " + console_clip(one_line(arguments_json), maximum_value_bytes),
                                    ConsoleTone::value});
    }
    append(std::move(spans));
}

void ConsoleLog::record_typed(std::string_view line) {
    std::vector<ConsoleSpan> spans{};
    label_span(spans);
    const std::string flat = one_line(line);
    const std::size_t space = flat.find(' ');
    if (space == std::string::npos) {
        spans.push_back(ConsoleSpan{console_clip(flat, maximum_value_bytes), ConsoleTone::instruction});
    } else {
        spans.push_back(ConsoleSpan{flat.substr(0U, space), ConsoleTone::instruction});
        spans.push_back(
            ConsoleSpan{console_clip(std::string_view(flat).substr(space), maximum_value_bytes), ConsoleTone::value});
    }
    append(std::move(spans));
}

void ConsoleLog::record_reply(const ToolReply& reply) {
    if (const ToolFailure* const failure = reply.failure_value()) {
        std::vector<ConsoleSpan> spans{};
        spans.push_back(
            ConsoleSpan{std::string(reply_mark) + tool_error_name((*failure).error) + ":", ConsoleTone::instruction});
        spans.push_back(ConsoleSpan{" " + console_clip(one_line((*failure).message), maximum_value_bytes),
                                    ConsoleTone::value});
        append(std::move(spans));
        if (!(*failure).hint.empty()) {
            std::vector<ConsoleSpan> hint{};
            hint.push_back(ConsoleSpan{"  " + console_clip(one_line((*failure).hint), maximum_value_bytes),
                                       ConsoleTone::value});
            append(std::move(hint));
        }
        return;
    }
    const ToolSuccess& success = *reply.success_value();
    const std::string_view text(success.text);
    // The console shows the window's timing only when it is news (MCP
    // round 4): "still busy" stays, a settled act's "frames: ...; idle
    // after" and a program tool's "replied after" lines go, and a counters
    // line (inspect's metrics) shows its start.
    std::size_t start = 0U;
    std::size_t shown = 0U;
    std::size_t total = 0U;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string_view line = text.substr(start, end - start);
        if (quiet_timing(line)) {
            line = std::string_view{};
        }
        if (line.size() > maximum_counter_bytes && line.front() == '{') {
            line = line.substr(0U, maximum_counter_bytes);
        }
        if (!line.empty()) {
            ++total;
            if (shown < maximum_reply_lines) {
                std::vector<ConsoleSpan> spans{};
                if (shown == 0U) {
                    spans.push_back(ConsoleSpan{std::string(reply_mark), ConsoleTone::instruction});
                    split_lead(line, spans);
                } else {
                    spans.push_back(ConsoleSpan{"  " + console_clip(line, maximum_value_bytes), ConsoleTone::value});
                }
                append(std::move(spans));
                ++shown;
            }
        }
        if (end == text.size()) {
            break;
        }
        start = end + 1U;
    }
    if (total == 0U) {
        std::vector<ConsoleSpan> spans{};
        spans.push_back(ConsoleSpan{std::string(reply_mark) + "ok", ConsoleTone::instruction});
        append(std::move(spans));
    }
    if (total > shown) {
        std::vector<ConsoleSpan> spans{};
        spans.push_back(ConsoleSpan{"  (" + std::to_string(total - shown) + " more lines)", ConsoleTone::value});
        append(std::move(spans));
    }
    for (const ToolImage& image : success.images) {
        std::vector<ConsoleSpan> spans{};
        spans.push_back(ConsoleSpan{"  [" + image.mime_type + ", " + std::to_string(image.bytes.size()) + " bytes]",
                                    ConsoleTone::value});
        append(std::move(spans));
    }
}

void ConsoleLog::record_note(std::string_view note) {
    std::vector<ConsoleSpan> spans{};
    spans.push_back(ConsoleSpan{"# ", ConsoleTone::instruction});
    split_lead(one_line(note), spans);
    append(std::move(spans));
}

std::uint64_t ConsoleLog::serial() const {
    const stxlib::ScopedLock lock(mutex_);
    return serial_;
}

void ConsoleLog::copy_since(std::uint64_t after, std::vector<ConsoleLine>& lines) const {
    const stxlib::ScopedLock lock(mutex_);
    for (const History::Read& run : lines_.runs()) {
        for (const ConsoleLine& line : run) {
            if (line.serial > after) {
                lines.push_back(line);
            }
        }
    }
}

std::string ConsoleLog::transcript_text() const {
    const stxlib::ScopedLock lock(mutex_);
    std::string text{};
    std::string session{};
    for (const History::Read& run : lines_.runs()) {
        for (const ConsoleLine& line : run) {
            if (line.session != session && !line.session.empty()) {
                text += "== session " + line.session + "\n";
            }
            session = line.session;
            for (const ConsoleSpan& span : line.spans) {
                text += span.text;
            }
            text += '\n';
        }
    }
    return text;
}

std::uint64_t console_glyph_hash(std::uint64_t serial, std::size_t glyph) noexcept {
    const std::uint64_t hash = mix(mix(serial) ^ (static_cast<std::uint64_t>(glyph) * 0x2545f4914f6cdd1dULL));
    return hash;
}

ConsoleShade console_shade(ConsoleTone tone, std::uint64_t serial, std::size_t glyph) noexcept {
    const std::uint64_t hash = console_glyph_hash(serial, glyph);
    ConsoleShade shade{};
    shade.c = tone == ConsoleTone::value ? 1.0 : 0.0;
    // conf around 0.9 (a label's around 0.62, as dim against it as 0.55
    // against 0.8), plus or minus 0.12, the spread weighted toward the
    // centre (the sum of two uniforms less 1); v is max(50, conf * 255) /
    // 255, at most 1 (owner, 2026-11-25: "brighter, a bit more variation").
    const double centre = tone == ConsoleTone::label ? 0.62 : 0.9;
    const double spread = unit(hash, 0U) + unit(hash, 24U) - 1.0;
    shade.v = std::clamp(centre + 0.12 * spread, 50.0 / 255.0, 1.0);
    return shade;
}

ConsoleRgb console_formula(ConsoleShade shade) noexcept {
    const double c = std::clamp(shade.c, 0.0, 1.0);
    const double v = std::clamp(shade.v, 0.0, 1.0);
    ConsoleRgb rgb{};
    rgb.r = c * 0.5 * v + (1.0 - c) * v;
    rgb.g = c * v + (1.0 - c) * 0.5 * v;
    rgb.b = c * 0.25 * v;
    return rgb;
}

ConsoleRgb console_glow(ConsoleShade shade, double glow) noexcept {
    const ConsoleRgb settled = console_formula(shade);
    const double amount = std::clamp(glow, 0.0, 1.0);
    if (amount <= 0.0) {
        return settled;
    }
    const ConsoleRgb full = console_formula(ConsoleShade{shade.c, 1.0});
    // Lit: the hue at full brightness, lightened 45% of the way to white.
    const double lighten = 0.45;
    const ConsoleRgb lit{full.r + (1.0 - full.r) * lighten, full.g + (1.0 - full.g) * lighten,
                         full.b + (1.0 - full.b) * lighten};
    ConsoleRgb rgb{};
    rgb.r = settled.r + (lit.r - settled.r) * amount;
    rgb.g = settled.g + (lit.g - settled.g) * amount;
    rgb.b = settled.b + (lit.b - settled.b) * amount;
    return rgb;
}

Color console_colour(ConsoleShade shade, std::uint64_t seed) noexcept {
    const ConsoleRgb rgb = console_formula(shade);
    const std::uint64_t noise = mix(seed ^ 0x5851f42d4c957f2dULL);
    // A triangular dither of one 8-bit step: the sum of two uniforms in
    // [0, 1) less 1, before rounding.
    const double channels[3] = {rgb.r, rgb.g, rgb.b};
    std::uint8_t levels[3] = {};
    for (std::uint32_t index = 0U; index < 3U; ++index) {
        const double dither = unit(noise, index * 16U) + unit(mix(noise + index), 8U) - 1.0;
        const double level = std::floor(channels[index] * 255.0 + 0.5 + dither);
        levels[index] = static_cast<std::uint8_t>(std::clamp(level, 0.0, 255.0));
    }
    const Color colour{levels[0], levels[1], levels[2], 255U};
    return colour;
}

void console_wrap(const ConsoleLine& line, std::size_t columns, std::vector<ConsoleGlyphRow>& rows) {
    const std::size_t width = std::max<std::size_t>(columns, 1U);
    ConsoleGlyphRow row{};
    std::size_t column = 0U;
    std::size_t glyph = 0U;
    bool wrapped = false;
    for (const ConsoleSpan& span : line.spans) {
        const std::string_view text(span.text);
        std::size_t index = 0U;
        while (index < text.size()) {
            std::size_t end = index + 1U;
            while (end < text.size() && !starts_code_point(text[end])) {
                ++end;
            }
            if (column == width) {
                rows.push_back(std::move(row));
                row = ConsoleGlyphRow{};
                column = 0U;
                wrapped = true;
            }
            if (text[index] != ' ') {
                ConsoleTone tone = wrapped ? ConsoleTone::value : span.tone;
                // Brackets, braces, parentheses and quotes are the
                // instruction wherever they stand (owner, 2026-11-25), inside
                // arguments and replies too; a label keeps its own tone.
                if (tone == ConsoleTone::value && end - index == 1U && console_structural(text[index])) {
                    tone = ConsoleTone::instruction;
                }
                ConsoleGlyph entry{};
                entry.text = std::string(text.substr(index, end - index));
                entry.column = column;
                entry.tone = tone;
                entry.shade = console_shade(tone, line.serial, glyph);
                row.glyphs.push_back(std::move(entry));
            }
            ++column;
            ++glyph;
            index = end;
        }
    }
    rows.push_back(std::move(row));
}

} // namespace gui_forms::automation

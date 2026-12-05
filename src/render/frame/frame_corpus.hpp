#pragma once

// The kernel lab's corpus (part b): a frame's paint items as Generate's
// kernels take them, each with the pixels its old painter route made and
// that route's time, written while a capture is set (tests and tools only:
// the library never sets one) and read by the lab's proofs
// (gui_forms_tests/lab).
//
// Format, version 6 (frame_corpus_version), every number little-endian;
// a reader reads versions 1 to 6 (version 1 records have no gradient
// radii, read as zero: the circle of gradient_radius; versions 1 and 2
// number the kinds with coverage_kept after coverage_mask, kept text and
// shadows whose coverage only the painter held, read as a coverage_mask
// with no source, which no kernel takes, the later kinds one lower;
// versions 1 to 3 have no transform flag, read as whether the item's map
// over its frame's device scale is more than a translation, coverage
// never; versions 1 to 4 have none of version 5's fields, read as an
// axis-aligned map, no shaped clip coverage or outline, a part raster's
// source with no own size, and a glyph run whose state is current where the record
// carries its coverage and not kept otherwise, with no text; versions 1 to 5
// have no image plan, planned on reading as the route plans it,
// plan_frame_image, with a clamped wrap):
// - a header: the eight bytes "GFCORPUS", the version (u32), 0 (u32);
// - then records, each a tag (u8), its body's length in bytes (u32) and
//   the body, so a reader skips a tag it does not know:
//   - tag 1, a frame: width, height (u32), device scale (f64), opaque (u8),
//     its label's length (u32) and UTF-8 bytes (the workload or page the
//     tool named with set_label);
//   - tag 2, an item of the last frame: FrameKernelInput field by field
//     (frame_corpus.cpp, encode_item, is the one statement of the order),
//     its route, whether the kernel takes it as placed, its level, the
//     device area captured (frame_kernel_area), the area's pixels before
//     the item and after the old route drew it (premultiplied BGRA8, rows
//     of width * 4 bytes), and the old route's time in nanoseconds and the
//     recorded commands it replayed.
//
// Capture (FrameGenerator::draw while frame_corpus_capture() is set): the
// batch is drawn in batch order, one item at a time; each paint item of a
// route kind at the batch's level is drawn by the old route between two
// reads of its area, then, where its route is the kernel, the area is put
// back and the kernel draws it, so the frame's pixels are the routes'.
// Items inside a shaped clip are captured one at a time too, each drawn by
// the old route under the clip scopes around it (their begin items, the
// item, their end items: the same pixels, since a shaped clip is a save,
// a clip and a restore), with the innermost clip's coverage and outline in
// the record.
// Items inside a group (whose effect composites its content together) are
// drawn with their group and not captured. The capture runs on the
// painting thread only.

#include "frame_kernel.hpp"
#include "frame_routes.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gui_forms::render::frame {

inline constexpr std::uint32_t frame_corpus_version = 6U;
inline constexpr std::uint32_t frame_corpus_oldest_version = 1U;

// Where encoded bytes go: `write` is called with each record (the header
// first) on the painting thread; it returns false when it could not keep
// them, and the writer then stops writing. `context` is the sink's own.
using FrameCorpusWrite = bool (*)(void* context, std::span<const std::uint8_t> bytes) noexcept;
struct FrameCorpusSink final {
    FrameCorpusWrite write{};
    void* context{};
};

// Where a reader's bytes come from: `read` fills `into` from the start and
// returns how many bytes it gave (fewer only at the end).
using FrameCorpusReadBytes = std::size_t (*)(void* context, std::span<std::uint8_t> into) noexcept;
struct FrameCorpusSource final {
    FrameCorpusReadBytes read{};
    void* context{};
};

struct FrameCorpusFrame final {
    std::string label;
    std::uint32_t width{};
    std::uint32_t height{};
    double scale{1.0};
    bool opaque{};
};

// One captured item, borrowed by write_item for the call.
struct FrameCorpusItem final {
    const FrameKernelInput* input{};
    FrameRoute route{FrameRoute::painter};
    bool kernel_takes{};
    std::uint32_t level{};
    FramePixelRect area{};
    std::span<const std::uint8_t> before{};
    std::span<const std::uint8_t> after{};
    std::uint64_t old_route_nanoseconds{};
    std::uint64_t old_route_commands{};
};

class FrameCorpusWriter final {
public:
    explicit FrameCorpusWriter(FrameCorpusSink sink);
    FrameCorpusWriter(const FrameCorpusWriter&) = delete;
    FrameCorpusWriter& operator=(const FrameCorpusWriter&) = delete;
    FrameCorpusWriter(FrameCorpusWriter&&) = delete;
    FrameCorpusWriter& operator=(FrameCorpusWriter&&) = delete;
    ~FrameCorpusWriter() = default;

    // The label the next frames carry (a workload's or a page's name).
    void set_label(std::string_view label);
    // Writes the header before the first record; then the record.
    void begin_frame(std::uint32_t width, std::uint32_t height, double scale, bool opaque);
    void write_item(const FrameCorpusItem& item);

    // False once the sink refused bytes (nothing more is written).
    [[nodiscard]] bool good() const noexcept { return good_; }
    [[nodiscard]] std::uint64_t frames() const noexcept { return frames_; }
    [[nodiscard]] std::uint64_t items() const noexcept { return items_; }

private:
    void emit(std::uint8_t tag);

    FrameCorpusSink sink_{};
    std::string label_;
    // One record's bytes, reused.
    std::vector<std::uint8_t> body_;
    std::vector<std::uint8_t> record_;
    std::uint64_t frames_{};
    std::uint64_t items_{};
    bool header_written_{};
    bool good_{true};
};

// One item as read: the input, whose spans borrow the record's own arrays
// until the next read, and what was captured with it.
struct FrameCorpusRecord final {
    FrameKernelInput input{};
    FrameRoute route{FrameRoute::painter};
    bool kernel_takes{};
    std::uint32_t level{};
    FramePixelRect area{};
    std::vector<std::uint8_t> before;
    std::vector<std::uint8_t> after;
    std::uint64_t old_route_nanoseconds{};
    std::uint64_t old_route_commands{};
    // The arrays the input's spans borrow.
    std::vector<PaintPathVerb> verbs;
    std::vector<Point> points;
    std::vector<std::uint8_t> source;
    std::vector<GradientStop> stops;
    std::vector<std::uint16_t> clip_coverage;
    std::vector<PaintPathVerb> clip_verbs;
    std::vector<Point> clip_points;
    std::string text;
    // A gradient's ramp, sampled from its stops on reading as the writer
    // samples it (sample_gradient_ramp): the corpus records the stops only.
    detail::GradientRamp ramp;
};

enum class FrameCorpusRead : std::uint8_t {
    frame,
    item,
    end,
    // Not a corpus, another version, or a record cut short or out of range;
    // nothing more is read.
    malformed,
};

class FrameCorpusReader final {
public:
    explicit FrameCorpusReader(FrameCorpusSource source);
    FrameCorpusReader(const FrameCorpusReader&) = delete;
    FrameCorpusReader& operator=(const FrameCorpusReader&) = delete;
    FrameCorpusReader(FrameCorpusReader&&) = delete;
    FrameCorpusReader& operator=(FrameCorpusReader&&) = delete;
    ~FrameCorpusReader() = default;

    // Reads the header first, then the next record: a frame (frame() holds
    // it) or an item (record() holds it, of the last frame read).
    [[nodiscard]] FrameCorpusRead next();
    [[nodiscard]] const FrameCorpusFrame& frame() const& noexcept { return frame_; }
    const FrameCorpusFrame& frame() const&& = delete;
    [[nodiscard]] const FrameCorpusRecord& record() const& noexcept { return record_; }
    const FrameCorpusRecord& record() const&& = delete;
    [[nodiscard]] std::uint32_t version() const noexcept { return version_; }

private:
    [[nodiscard]] bool fill(std::size_t bytes);

    FrameCorpusSource source_{};
    std::vector<std::uint8_t> body_;
    FrameCorpusFrame frame_{};
    FrameCorpusRecord record_{};
    std::uint32_t version_{};
    bool header_read_{};
    bool failed_{};
};

// The capture Generate writes to, or null (the default). Set and cleared
// by a test or tool on the painting thread between frames; the writer is
// the caller's and must outlive the capture.
void set_frame_corpus_capture(FrameCorpusWriter* writer) noexcept;
[[nodiscard]] FrameCorpusWriter* frame_corpus_capture() noexcept;

} // namespace gui_forms::render::frame
